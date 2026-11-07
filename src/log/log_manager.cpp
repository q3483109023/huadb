#include "log/log_manager.h"

#include <algorithm>
#include <limits>
#include <vector>

#include "common/exceptions.h"
#include "log/log_records/log_records.h"

namespace huadb {

LogManager::LogManager(Disk &disk, TransactionManager &transaction_manager, lsn_t next_lsn)
    : disk_(disk), transaction_manager_(transaction_manager), next_lsn_(next_lsn), flushed_lsn_(next_lsn - 1) {}

void LogManager::SetBufferPool(std::shared_ptr<BufferPool> buffer_pool) { buffer_pool_ = std::move(buffer_pool); }

void LogManager::SetCatalog(std::shared_ptr<Catalog> catalog) { catalog_ = std::move(catalog); }

lsn_t LogManager::GetNextLSN() const { return next_lsn_; }

void LogManager::Clear() {
  std::unique_lock lock(log_buffer_mutex_);
  log_buffer_.clear();
}

void LogManager::Flush() { Flush(NULL_LSN); }

void LogManager::SetDirty(oid_t oid, pageid_t page_id, lsn_t lsn) {
  if (dpt_.find({oid, page_id}) == dpt_.end()) {
    dpt_[{oid, page_id}] = lsn;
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
  if (dpt_.find({oid, page_id}) == dpt_.end()) {
    dpt_[{oid, page_id}] = lsn;
  }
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
  if (dpt_.find({oid, page_id}) == dpt_.end()) {
    dpt_[{oid, page_id}] = lsn;
  }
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
  if (dpt_.find({oid, page_id}) == dpt_.end()) {
    dpt_[{oid, page_id}] = lsn;
  }
  if (prev_page_id != NULL_PAGE_ID && dpt_.find({oid, prev_page_id}) == dpt_.end()) {
    dpt_[{oid, prev_page_id}] = lsn;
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

  lsn_t lsn = att_it->second;
  while (lsn != NULL_LSN) {
    std::shared_ptr<LogRecord> log_record;
    const bool may_be_buffered = (flushed_lsn_ == NULL_LSN || lsn > flushed_lsn_);
    if (may_be_buffered) {
      std::shared_lock lock(log_buffer_mutex_);
      for (const auto &candidate : log_buffer_) {
        if (candidate->GetLSN() == lsn) {
          log_record = candidate;
          break;
        }
      }
    }

    if (log_record == nullptr) {
      auto raw = std::make_unique<char[]>(MAX_LOG_SIZE);
      disk_.ReadLog(static_cast<uint32_t>(lsn), static_cast<uint32_t>(MAX_LOG_SIZE), raw.get());
      log_record = LogRecord::DeserializeFrom(lsn, raw.get());
    }

    const lsn_t prev_lsn = log_record->GetPrevLSN();
    log_record->Undo(*buffer_pool_, *catalog_, *this, NULL_LSN);
    lsn = prev_lsn;
  }

  // This lab does not generate compensation log records. Force the physical
  // undo to disk before the rollback/end marker is flushed by the caller; the
  // unchanged PageLSN then makes subsequent redo skip the undone page image.
  // BufferPool::Flush enforces WAL by flushing each page's PageLSN first.
  buffer_pool_->Flush();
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
    for (auto iterator = log_buffer_.cbegin(); iterator != log_buffer_.cend();) {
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
    if (flushed_lsn_ + max_log_size > persisted_next_lsn) {
      std::ofstream out(NEXT_LSN_NAME);
      out << (flushed_lsn_ + max_log_size);
    }
  }
}

void LogManager::Analyze() {
  att_.clear();
  dpt_.clear();
  redo_count_ = 0;

  // The durable next-LSN file marks the end of the log that survived a crash.
  if (disk_.FileExists(NEXT_LSN_NAME)) {
    std::ifstream in(NEXT_LSN_NAME);
    lsn_t next_lsn = FIRST_LSN;
    in >> next_lsn;
    next_lsn_ = next_lsn;
  } else {
    next_lsn_ = FIRST_LSN;
  }
  flushed_lsn_ = next_lsn_ - 1;

  lsn_t checkpoint_lsn = FIRST_LSN;
  if (disk_.FileExists(MASTER_RECORD_NAME)) {
    std::ifstream in(MASTER_RECORD_NAME);
    in >> checkpoint_lsn;
  }
  if (checkpoint_lsn >= next_lsn_) {
    checkpoint_lsn = FIRST_LSN;
  }

  xid_t max_xid = FIRST_XID - 1;

  // XIDs are allocated monotonically, but the control file is only refreshed
  // on a clean shutdown. A transaction may have committed before the latest
  // checkpoint and therefore be absent from that checkpoint's ATT. Scan the
  // prefix as well so a crash cannot cause an already-used XID to be reused.
  lsn_t prefix_lsn = FIRST_LSN;
  while (prefix_lsn < checkpoint_lsn) {
    auto raw = std::make_unique<char[]>(MAX_LOG_SIZE);
    disk_.ReadLog(static_cast<uint32_t>(prefix_lsn), static_cast<uint32_t>(MAX_LOG_SIZE), raw.get());
    auto log_record = LogRecord::DeserializeFrom(prefix_lsn, raw.get());
    const xid_t xid = log_record->GetXid();
    if (xid != NULL_XID && xid != DDL_XID) {
      max_xid = std::max(max_xid, xid);
    }
    prefix_lsn += log_record->GetSize();
  }

  lsn_t lsn = checkpoint_lsn;
  while (lsn < next_lsn_) {
    auto raw = std::make_unique<char[]>(MAX_LOG_SIZE);
    disk_.ReadLog(static_cast<uint32_t>(lsn), static_cast<uint32_t>(MAX_LOG_SIZE), raw.get());
    auto log_record = LogRecord::DeserializeFrom(lsn, raw.get());
    const lsn_t next_record_lsn = lsn + log_record->GetSize();

    const xid_t xid = log_record->GetXid();
    if (xid != NULL_XID && xid != DDL_XID) {
      max_xid = std::max(max_xid, xid);
    }

    switch (log_record->GetType()) {
      case LogType::BEGIN:
        att_[xid] = lsn;
        break;
      case LogType::COMMIT:
      case LogType::ROLLBACK:
        att_.erase(xid);
        break;
      case LogType::INSERT: {
        auto insert_log = std::dynamic_pointer_cast<InsertLog>(log_record);
        att_[xid] = lsn;
        const TablePageid key{insert_log->GetOid(), insert_log->GetPageId()};
        if (dpt_.find(key) == dpt_.end()) {
          dpt_[key] = lsn;
        }
        break;
      }
      case LogType::DELETE: {
        auto delete_log = std::dynamic_pointer_cast<DeleteLog>(log_record);
        att_[xid] = lsn;
        const TablePageid key{delete_log->GetOid(), delete_log->GetPageId()};
        if (dpt_.find(key) == dpt_.end()) {
          dpt_[key] = lsn;
        }
        break;
      }
      case LogType::NEW_PAGE: {
        auto new_page_log = std::dynamic_pointer_cast<NewPageLog>(log_record);
        if (xid != DDL_XID) {
          att_[xid] = lsn;
        }
        const TablePageid new_page_key{new_page_log->GetOid(), new_page_log->GetPageId()};
        if (dpt_.find(new_page_key) == dpt_.end()) {
          dpt_[new_page_key] = lsn;
        }
        if (new_page_log->GetPrevPageId() != NULL_PAGE_ID) {
          const TablePageid prev_page_key{new_page_log->GetOid(), new_page_log->GetPrevPageId()};
          if (dpt_.find(prev_page_key) == dpt_.end()) {
            dpt_[prev_page_key] = lsn;
          }
        }
        break;
      }
      case LogType::END_CHECKPOINT: {
        auto checkpoint = std::dynamic_pointer_cast<EndCheckpointLog>(log_record);
        // Checkpoint entries describe state at checkpoint time. Preserve later
        // records already seen while scanning from the begin-checkpoint LSN.
        for (const auto &[checkpoint_xid, last_lsn] : checkpoint->GetATT()) {
          auto it = att_.find(checkpoint_xid);
          if (it == att_.end() || it->second < last_lsn) {
            att_[checkpoint_xid] = last_lsn;
          }
          if (checkpoint_xid != NULL_XID && checkpoint_xid != DDL_XID) {
            max_xid = std::max(max_xid, checkpoint_xid);
          }
        }
        for (const auto &[page_key, rec_lsn] : checkpoint->GetDPT()) {
          auto it = dpt_.find(page_key);
          if (it == dpt_.end() || rec_lsn < it->second) {
            dpt_[page_key] = rec_lsn;
          }
        }
        break;
      }
      case LogType::BEGIN_CHECKPOINT:
        break;
    }
    lsn = next_record_lsn;
  }

  if (max_xid >= FIRST_XID) {
    transaction_manager_.SetNextXid(max_xid + 1);
  }
}

void LogManager::Redo() {
  if (dpt_.empty()) {
    return;
  }
  lsn_t redo_lsn = std::numeric_limits<lsn_t>::max();
  for (const auto &[page_key, rec_lsn] : dpt_) {
    (void)page_key;
    redo_lsn = std::min(redo_lsn, rec_lsn);
  }

  lsn_t lsn = redo_lsn;
  const lsn_t end_lsn = next_lsn_.load(std::memory_order_relaxed);
  while (lsn < end_lsn) {
    auto raw = std::make_unique<char[]>(MAX_LOG_SIZE);
    disk_.ReadLog(static_cast<uint32_t>(lsn), static_cast<uint32_t>(MAX_LOG_SIZE), raw.get());
    auto log_record = LogRecord::DeserializeFrom(lsn, raw.get());
    log_record->Redo(*buffer_pool_, *catalog_, *this);
    lsn += log_record->GetSize();
  }
}

void LogManager::Undo() {
  // Undo each transaction that remained in the ATT after analysis. Rollback()
  // walks that transaction's prev-LSN chain and forces the undo to disk;
  // AppendRollbackLog then makes the completion durable and removes the ATT.
  while (!att_.empty()) {
    auto it = std::max_element(att_.begin(), att_.end(), [](const auto &a, const auto &b) {
      return a.second < b.second;
    });
    const xid_t xid = it->first;
    Rollback(xid);
    AppendRollbackLog(xid);
  }
}

}  // namespace huadb
