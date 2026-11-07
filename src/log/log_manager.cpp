#include "log/log_manager.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <vector>

#include "catalog/catalog.h"
#include "common/constants.h"
#include "common/exceptions.h"
#include "log/log_records/log_records.h"
#include "storage/buffer_pool.h"
#include "table/table_page.h"

namespace huadb {

LogManager::LogManager(Disk &disk, TransactionManager &transaction_manager, lsn_t next_lsn)
    : disk_(disk),
      transaction_manager_(transaction_manager),
      next_lsn_(next_lsn),
      flushed_lsn_(next_lsn == FIRST_LSN ? NULL_LSN : next_lsn - 1) {}

void LogManager::SetBufferPool(std::shared_ptr<BufferPool> buffer_pool) { buffer_pool_ = std::move(buffer_pool); }
void LogManager::SetCatalog(std::shared_ptr<Catalog> catalog) { catalog_ = std::move(catalog); }
lsn_t LogManager::GetNextLSN() const { return next_lsn_; }

void LogManager::Clear() {
  std::unique_lock lock(log_buffer_mutex_);
  log_buffer_.clear();
}

void LogManager::Flush() { Flush(NULL_LSN); }

void LogManager::SetDirty(oid_t oid, pageid_t page_id, lsn_t lsn) {
  const TablePageid key{oid, page_id};
  auto it = dpt_.find(key);
  if (it == dpt_.end() || lsn < it->second) {
    dpt_[key] = lsn;
  }
}

lsn_t LogManager::AppendInsertLog(xid_t xid, oid_t oid, pageid_t page_id, slotid_t slot_id, db_size_t offset,
                                  db_size_t size, char *new_record) {
  if (att_.find(xid) == att_.end()) {
    throw DbException(std::to_string(xid) + " does not exist in att (in AppendInsertLog)");
  }
  auto log = std::make_shared<InsertLog>(NULL_LSN, xid, att_.at(xid), oid, page_id, slot_id, offset, size, new_record);
  const lsn_t lsn = next_lsn_.fetch_add(log->GetSize(), std::memory_order_relaxed);
  log->SetLSN(lsn);
  att_[xid] = lsn;
  {
    std::unique_lock lock(log_buffer_mutex_);
    log_buffer_.push_back(std::move(log));
  }
  SetDirty(oid, page_id, lsn);
  return lsn;
}

lsn_t LogManager::AppendDeleteLog(xid_t xid, oid_t oid, pageid_t page_id, slotid_t slot_id) {
  if (att_.find(xid) == att_.end()) {
    throw DbException(std::to_string(xid) + " does not exist in att (in AppendDeleteLog)");
  }
  auto log = std::make_shared<DeleteLog>(NULL_LSN, xid, att_.at(xid), oid, page_id, slot_id);
  const lsn_t lsn = next_lsn_.fetch_add(log->GetSize(), std::memory_order_relaxed);
  log->SetLSN(lsn);
  att_[xid] = lsn;
  {
    std::unique_lock lock(log_buffer_mutex_);
    log_buffer_.push_back(std::move(log));
  }
  SetDirty(oid, page_id, lsn);
  return lsn;
}

lsn_t LogManager::AppendNewPageLog(xid_t xid, oid_t oid, pageid_t prev_page_id, pageid_t page_id) {
  if (xid != DDL_XID && att_.find(xid) == att_.end()) {
    throw DbException(std::to_string(xid) + " does not exist in att (in AppendNewPageLog)");
  }
  const lsn_t prev_lsn = (xid == DDL_XID) ? NULL_LSN : att_.at(xid);
  auto log = std::make_shared<NewPageLog>(NULL_LSN, xid, prev_lsn, oid, prev_page_id, page_id);
  const lsn_t lsn = next_lsn_.fetch_add(log->GetSize(), std::memory_order_relaxed);
  log->SetLSN(lsn);
  if (xid != DDL_XID) {
    att_[xid] = lsn;
  }
  {
    std::unique_lock lock(log_buffer_mutex_);
    log_buffer_.push_back(std::move(log));
  }
  SetDirty(oid, page_id, lsn);
  if (prev_page_id != NULL_PAGE_ID) {
    SetDirty(oid, prev_page_id, lsn);
  }
  return lsn;
}

lsn_t LogManager::AppendBeginLog(xid_t xid) {
  if (att_.find(xid) != att_.end()) {
    throw DbException(std::to_string(xid) + " already exists in att");
  }
  auto log = std::make_shared<BeginLog>(NULL_LSN, xid, NULL_LSN);
  const lsn_t lsn = next_lsn_.fetch_add(log->GetSize(), std::memory_order_relaxed);
  log->SetLSN(lsn);
  att_[xid] = lsn;
  {
    std::unique_lock lock(log_buffer_mutex_);
    log_buffer_.push_back(std::move(log));
  }
  return lsn;
}

lsn_t LogManager::AppendCommitLog(xid_t xid) {
  if (att_.find(xid) == att_.end()) {
    throw DbException(std::to_string(xid) + " does not exist in att (in AppendCommitLog)");
  }
  auto log = std::make_shared<CommitLog>(NULL_LSN, xid, att_.at(xid));
  const lsn_t lsn = next_lsn_.fetch_add(log->GetSize(), std::memory_order_relaxed);
  log->SetLSN(lsn);
  {
    std::unique_lock lock(log_buffer_mutex_);
    log_buffer_.push_back(std::move(log));
  }
  Flush(lsn);
  att_.erase(xid);
  return lsn;
}

lsn_t LogManager::AppendRollbackLog(xid_t xid) {
  if (att_.find(xid) == att_.end()) {
    throw DbException(std::to_string(xid) + " does not exist in att (in AppendRollbackLog)");
  }
  auto log = std::make_shared<RollbackLog>(NULL_LSN, xid, att_.at(xid));
  const lsn_t lsn = next_lsn_.fetch_add(log->GetSize(), std::memory_order_relaxed);
  log->SetLSN(lsn);
  {
    std::unique_lock lock(log_buffer_mutex_);
    log_buffer_.push_back(std::move(log));
  }
  Flush(lsn);
  att_.erase(xid);
  return lsn;
}

lsn_t LogManager::Checkpoint(bool async) {
  (void)async;
  auto begin_checkpoint_log = std::make_shared<BeginCheckpointLog>(NULL_LSN, NULL_XID, NULL_LSN);
  const lsn_t begin_lsn = next_lsn_.fetch_add(begin_checkpoint_log->GetSize(), std::memory_order_relaxed);
  begin_checkpoint_log->SetLSN(begin_lsn);
  {
    std::unique_lock lock(log_buffer_mutex_);
    log_buffer_.push_back(std::move(begin_checkpoint_log));
  }

  auto end_checkpoint_log = std::make_shared<EndCheckpointLog>(NULL_LSN, NULL_XID, NULL_LSN, att_, dpt_);
  const lsn_t end_lsn = next_lsn_.fetch_add(end_checkpoint_log->GetSize(), std::memory_order_relaxed);
  end_checkpoint_log->SetLSN(end_lsn);
  {
    std::unique_lock lock(log_buffer_mutex_);
    log_buffer_.push_back(std::move(end_checkpoint_log));
  }
  Flush(end_lsn);
  std::ofstream out(MASTER_RECORD_NAME);
  out << begin_lsn;
  return end_lsn;
}

void LogManager::FlushPage(oid_t table_oid, pageid_t page_id, lsn_t page_lsn) {
  Flush(page_lsn);
  dpt_.erase({table_oid, page_id});
}

void LogManager::Rollback(xid_t xid) {
  auto att_it = att_.find(xid);
  if (att_it == att_.end()) {
    throw DbException(std::to_string(xid) + " does not exist in att (in Rollback)");
  }

  lsn_t current_lsn = att_it->second;
  while (current_lsn != NULL_LSN) {
    std::shared_ptr<LogRecord> log_record;
    const bool on_disk = (flushed_lsn_ != NULL_LSN && current_lsn <= flushed_lsn_);
    if (on_disk) {
      std::vector<char> raw(MAX_LOG_SIZE);
      disk_.ReadLog(static_cast<uint32_t>(current_lsn), static_cast<uint32_t>(raw.size()), raw.data());
      log_record = LogRecord::DeserializeFrom(current_lsn, raw.data());
    } else {
      std::shared_lock lock(log_buffer_mutex_);
      auto it = std::find_if(log_buffer_.begin(), log_buffer_.end(),
                             [current_lsn](const auto &record) { return record->GetLSN() == current_lsn; });
      if (it == log_buffer_.end()) {
        throw DbException("Cannot find log record at LSN " + std::to_string(current_lsn));
      }
      log_record = *it;
    }
    const lsn_t prev_lsn = log_record->GetPrevLSN();
    log_record->Undo(*buffer_pool_, *catalog_, *this, prev_lsn);
    current_lsn = prev_lsn;
  }

  // User rollback is represented by direct inverse page updates in this lab
  // (rather than CLRs). Persist those updates before AppendRollbackLog writes
  // the durable transaction-end marker; otherwise a crash could redo the old
  // updates after the rollback record had removed the transaction from ATT.
  if (buffer_pool_) {
    buffer_pool_->Flush(true);
  }
}

void LogManager::Recover() {
  Analyze();
  Redo();
  Undo();
}

void LogManager::IncrementRedoCount() { ++redo_count_; }
uint32_t LogManager::GetRedoCount() const { return redo_count_; }

void LogManager::Flush(lsn_t lsn) {
  size_t max_log_size = 0;
  lsn_t max_lsn = NULL_LSN;
  {
    std::unique_lock lock(log_buffer_mutex_);
    for (auto iterator = log_buffer_.begin(); iterator != log_buffer_.end();) {
      const auto &log_record = *iterator;
      if (lsn != NULL_LSN && log_record->GetLSN() > lsn) {
        ++iterator;
        continue;
      }
      const auto log_size = log_record->GetSize();
      auto raw = std::make_unique<char[]>(log_size);
      log_record->SerializeTo(raw.get());
      disk_.WriteLog(static_cast<uint32_t>(log_record->GetLSN()), static_cast<uint32_t>(log_size), raw.get());
      if (max_lsn == NULL_LSN || log_record->GetLSN() > max_lsn) {
        max_lsn = log_record->GetLSN();
        max_log_size = log_size;
      }
      iterator = log_buffer_.erase(iterator);
    }
  }

  if (max_lsn != NULL_LSN && (flushed_lsn_ == NULL_LSN || max_lsn > flushed_lsn_)) {
    flushed_lsn_ = max_lsn;
    lsn_t persisted_next_lsn = FIRST_LSN;
    if (disk_.FileExists(NEXT_LSN_NAME)) {
      std::ifstream in(NEXT_LSN_NAME);
      in >> persisted_next_lsn;
    }
    const lsn_t after_last_flushed = flushed_lsn_ + max_log_size;
    if (after_last_flushed > persisted_next_lsn) {
      std::ofstream out(NEXT_LSN_NAME);
      out << after_last_flushed;
    }
  }
}

void LogManager::Analyze() {
  att_.clear();
  dpt_.clear();

  if (disk_.FileExists(NEXT_LSN_NAME)) {
    std::ifstream in(NEXT_LSN_NAME);
    lsn_t next_lsn = FIRST_LSN;
    in >> next_lsn;
    next_lsn_ = next_lsn;
  } else {
    next_lsn_ = FIRST_LSN;
  }
  flushed_lsn_ = (next_lsn_ == FIRST_LSN) ? NULL_LSN : next_lsn_ - 1;

  lsn_t checkpoint_lsn = FIRST_LSN;
  if (disk_.FileExists(MASTER_RECORD_NAME)) {
    std::ifstream in(MASTER_RECORD_NAME);
    in >> checkpoint_lsn;
  }
  if (checkpoint_lsn > next_lsn_) {
    checkpoint_lsn = FIRST_LSN;
  }

  xid_t max_xid = transaction_manager_.GetNextXid();
  std::vector<char> raw(MAX_LOG_SIZE);
  for (lsn_t scan_lsn = checkpoint_lsn; scan_lsn < next_lsn_;) {
    disk_.ReadLog(static_cast<uint32_t>(scan_lsn), static_cast<uint32_t>(raw.size()), raw.data());
    auto log_record = LogRecord::DeserializeFrom(scan_lsn, raw.data());
    const size_t log_size = log_record->GetSize();
    if (log_size == 0 || scan_lsn + log_size > next_lsn_) {
      break;
    }

    const xid_t xid = log_record->GetXid();
    if (xid != NULL_XID && xid != DDL_XID && xid + 1 > max_xid) {
      max_xid = xid + 1;
    }

    switch (log_record->GetType()) {
      case LogType::BEGIN:
        att_[xid] = scan_lsn;
        break;
      case LogType::COMMIT:
      case LogType::ROLLBACK:
        att_.erase(xid);
        break;
      case LogType::END_CHECKPOINT: {
        auto checkpoint = std::dynamic_pointer_cast<EndCheckpointLog>(log_record);
        if (checkpoint) {
          att_ = checkpoint->GetATT();
          dpt_ = checkpoint->GetDPT();
          for (const auto &[active_xid, _] : att_) {
            if (active_xid != NULL_XID && active_xid != DDL_XID && active_xid + 1 > max_xid) {
              max_xid = active_xid + 1;
            }
          }
        }
        break;
      }
      case LogType::INSERT: {
        auto insert_log = std::dynamic_pointer_cast<InsertLog>(log_record);
        if (insert_log) {
          const TablePageid key{insert_log->GetOid(), insert_log->GetPageId()};
          auto it = dpt_.find(key);
          if (it == dpt_.end() || scan_lsn < it->second) dpt_[key] = scan_lsn;
        }
        if (xid != NULL_XID && xid != DDL_XID) att_[xid] = scan_lsn;
        break;
      }
      case LogType::DELETE: {
        auto delete_log = std::dynamic_pointer_cast<DeleteLog>(log_record);
        if (delete_log) {
          const TablePageid key{delete_log->GetOid(), delete_log->GetPageId()};
          auto it = dpt_.find(key);
          if (it == dpt_.end() || scan_lsn < it->second) dpt_[key] = scan_lsn;
        }
        if (xid != NULL_XID && xid != DDL_XID) att_[xid] = scan_lsn;
        break;
      }
      case LogType::NEW_PAGE: {
        auto new_page_log = std::dynamic_pointer_cast<NewPageLog>(log_record);
        if (new_page_log) {
          const TablePageid new_key{new_page_log->GetOid(), new_page_log->GetPageId()};
          auto new_it = dpt_.find(new_key);
          if (new_it == dpt_.end() || scan_lsn < new_it->second) dpt_[new_key] = scan_lsn;
          if (new_page_log->GetPrevPageId() != NULL_PAGE_ID) {
            const TablePageid prev_key{new_page_log->GetOid(), new_page_log->GetPrevPageId()};
            auto prev_it = dpt_.find(prev_key);
            if (prev_it == dpt_.end() || scan_lsn < prev_it->second) dpt_[prev_key] = scan_lsn;
          }
        }
        if (xid != NULL_XID && xid != DDL_XID) att_[xid] = scan_lsn;
        break;
      }
      default:
        if (xid != NULL_XID && xid != DDL_XID && log_record->GetType() != LogType::END_CHECKPOINT) {
          att_[xid] = scan_lsn;
        }
        break;
    }
    scan_lsn += log_size;
  }

  transaction_manager_.SetNextXid(max_xid);
}

void LogManager::Redo() {
  if (dpt_.empty()) {
    return;
  }
  lsn_t redo_lsn = std::numeric_limits<lsn_t>::max();
  for (const auto &[page_id, rec_lsn] : dpt_) {
    (void)page_id;
    redo_lsn = std::min(redo_lsn, rec_lsn);
  }

  std::vector<char> raw(MAX_LOG_SIZE);
  for (lsn_t scan_lsn = redo_lsn; scan_lsn < next_lsn_;) {
    disk_.ReadLog(static_cast<uint32_t>(scan_lsn), static_cast<uint32_t>(raw.size()), raw.data());
    auto log_record = LogRecord::DeserializeFrom(scan_lsn, raw.data());
    const size_t log_size = log_record->GetSize();
    if (log_size == 0 || scan_lsn + log_size > next_lsn_) {
      break;
    }

    bool should_redo = false;
    if (auto insert_log = std::dynamic_pointer_cast<InsertLog>(log_record)) {
      auto it = dpt_.find({insert_log->GetOid(), insert_log->GetPageId()});
      should_redo = it != dpt_.end() && scan_lsn >= it->second;
    } else if (auto delete_log = std::dynamic_pointer_cast<DeleteLog>(log_record)) {
      auto it = dpt_.find({delete_log->GetOid(), delete_log->GetPageId()});
      should_redo = it != dpt_.end() && scan_lsn >= it->second;
    } else if (auto new_page_log = std::dynamic_pointer_cast<NewPageLog>(log_record)) {
      auto new_it = dpt_.find({new_page_log->GetOid(), new_page_log->GetPageId()});
      should_redo = new_it != dpt_.end() && scan_lsn >= new_it->second;
      if (!should_redo && new_page_log->GetPrevPageId() != NULL_PAGE_ID) {
        auto prev_it = dpt_.find({new_page_log->GetOid(), new_page_log->GetPrevPageId()});
        should_redo = prev_it != dpt_.end() && scan_lsn >= prev_it->second;
      }
    }
    if (should_redo) {
      log_record->Redo(*buffer_pool_, *catalog_, *this);
    }
    scan_lsn += log_size;
  }
}

void LogManager::Undo() {
  std::vector<std::pair<xid_t, lsn_t>> losers(att_.begin(), att_.end());
  std::sort(losers.begin(), losers.end(), [](const auto &lhs, const auto &rhs) { return lhs.second > rhs.second; });
  for (const auto &[xid, _] : losers) {
    if (att_.find(xid) == att_.end()) {
      continue;
    }
    Rollback(xid);
    AppendRollbackLog(xid);
  }
}

}  // namespace huadb
