#include "log/log_manager.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <vector>
#include <unordered_set>

#include "common/exceptions.h"
#include "log/log_records/log_records.h"
#include "table/table.h"
#include "table/table_page.h"

namespace huadb {
namespace {

constexpr size_t kLogHeaderSize = sizeof(enum_t) + sizeof(xid_t) + sizeof(lsn_t);

std::vector<char> ReadLogBytes(Disk &disk, lsn_t start_lsn, size_t size) {
  std::vector<char> bytes(size);
  size_t copied = 0;
  while (copied < size) {
    const uint64_t absolute = start_lsn + copied;
    const size_t segment_offset = static_cast<size_t>(absolute % LOG_SEGMENT_SIZE);
    const size_t chunk = std::min(size - copied, LOG_SEGMENT_SIZE - segment_offset);
    disk.ReadLog(static_cast<uint32_t>(absolute), static_cast<uint32_t>(chunk), bytes.data() + copied);
    copied += chunk;
  }
  return bytes;
}

// Read exactly one serialized record. This avoids reading past the persisted end of
// the log file, and also handles variable-sized INSERT and checkpoint records.
std::shared_ptr<LogRecord> ReadLogRecord(Disk &disk, lsn_t lsn, lsn_t end_lsn) {
  if (lsn >= end_lsn || end_lsn - lsn < kLogHeaderSize) {
    throw DbException("Incomplete log record at LSN " + std::to_string(lsn));
  }

  auto header = ReadLogBytes(disk, lsn, kLogHeaderSize);
  LogType type;
  std::memcpy(&type, header.data(), sizeof(type));
  size_t record_size = kLogHeaderSize;

  switch (type) {
    case LogType::BEGIN:
    case LogType::COMMIT:
    case LogType::ROLLBACK:
    case LogType::BEGIN_CHECKPOINT:
      break;
    case LogType::DELETE:
      record_size += sizeof(oid_t) + sizeof(pageid_t) + sizeof(slotid_t);
      break;
    case LogType::NEW_PAGE:
      record_size += sizeof(oid_t) + sizeof(pageid_t) * 2;
      break;
    case LogType::INSERT: {
      constexpr size_t kInsertFieldsSize = sizeof(oid_t) + sizeof(pageid_t) + sizeof(slotid_t) +
                                           sizeof(db_size_t) + sizeof(db_size_t);
      auto prefix = ReadLogBytes(disk, lsn, kLogHeaderSize + kInsertFieldsSize);
      db_size_t raw_record_size;
      std::memcpy(&raw_record_size, prefix.data() + kLogHeaderSize + kInsertFieldsSize - sizeof(db_size_t),
                  sizeof(raw_record_size));
      record_size += kInsertFieldsSize + raw_record_size;
      break;
    }
    case LogType::END_CHECKPOINT: {
      // Common header + ATT count and entries + DPT count and entries.
      auto att_prefix = ReadLogBytes(disk, lsn, kLogHeaderSize + sizeof(size_t));
      size_t att_count;
      std::memcpy(&att_count, att_prefix.data() + kLogHeaderSize, sizeof(att_count));
      record_size += sizeof(size_t) + att_count * (sizeof(xid_t) + sizeof(lsn_t));
      auto dpt_count_bytes = ReadLogBytes(disk, lsn + record_size, sizeof(size_t));
      size_t dpt_count;
      std::memcpy(&dpt_count, dpt_count_bytes.data(), sizeof(dpt_count));
      record_size += sizeof(size_t) + dpt_count * (sizeof(TablePageid) + sizeof(lsn_t));
      break;
    }
    default:
      throw DbException("Unknown log type while reading LSN " + std::to_string(lsn));
  }

  if (record_size > end_lsn - lsn) {
    throw DbException("Log record extends beyond persisted log at LSN " + std::to_string(lsn));
  }
  auto bytes = ReadLogBytes(disk, lsn, record_size);
  return LogRecord::DeserializeFrom(lsn, bytes.data());
}

bool IsTransactionXid(xid_t xid) { return xid != NULL_XID && xid != DDL_XID; }

}  // namespace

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
  auto active = att_.find(xid);
  if (active == att_.end()) {
    return;
  }

  // The caller appends ROLLBACK immediately after this routine. Reserve its LSN
  // as the pageLSN for the completed undo so WAL can make the undo durable.
  const lsn_t rollback_lsn = next_lsn_;
  std::unordered_set<TablePageid> undo_pages;
  lsn_t current_lsn = active->second;
  while (current_lsn != NULL_LSN) {
    std::shared_ptr<LogRecord> record;
    if (flushed_lsn_ != NULL_LSN && current_lsn <= flushed_lsn_) {
      record = ReadLogRecord(disk_, current_lsn, next_lsn_);
    } else {
      std::shared_lock lock(log_buffer_mutex_);
      auto it = std::find_if(log_buffer_.begin(), log_buffer_.end(), [current_lsn](const auto &candidate) {
        return candidate->GetLSN() == current_lsn;
      });
      if (it == log_buffer_.end()) {
        throw DbException("Cannot find unflushed log at LSN " + std::to_string(current_lsn));
      }
      record = *it;
    }

    const lsn_t previous_lsn = record->GetPrevLSN();
    if (record->GetType() == LogType::INSERT) {
      auto insert_log = std::static_pointer_cast<InsertLog>(record);
      undo_pages.insert({insert_log->GetOid(), insert_log->GetPageId()});
    } else if (record->GetType() == LogType::DELETE) {
      auto delete_log = std::static_pointer_cast<DeleteLog>(record);
      undo_pages.insert({delete_log->GetOid(), delete_log->GetPageId()});
    }

    if (!buffer_pool_ || !catalog_) {
      throw DbException("LogManager is not connected to BufferPool/Catalog during rollback");
    }
    record->Undo(*buffer_pool_, *catalog_, *this, NULL_LSN);
    current_lsn = previous_lsn;
  }

  // Mark each modified page with the LSN of the terminal ROLLBACK record.
  // The pageLSN is advanced only after all operations on that page are undone.
  for (const auto &page_id : undo_pages) {
    if (!catalog_->TableExists(page_id.table_oid_)) {
      continue;
    }
    auto table = catalog_->GetTable(page_id.table_oid_);
    auto page = buffer_pool_->GetPage(table->GetDbOid(), page_id.table_oid_, page_id.page_id_);
    TablePage table_page(page);
    if (table_page.GetPageLSN() < rollback_lsn) {
      table_page.SetPageLSN(rollback_lsn);
    }
  }
}

void LogManager::RedoRollback(xid_t xid, lsn_t last_lsn, lsn_t rollback_lsn) {
  (void)xid;
  if (!buffer_pool_ || !catalog_) {
    throw DbException("LogManager is not connected to BufferPool/Catalog during rollback redo");
  }

  // Gather the transaction's log chain in reverse order. ROLLBACK records are
  // flushed together with all preceding transaction records by AppendRollbackLog.
  std::vector<std::shared_ptr<LogRecord>> chain;
  std::unordered_set<TablePageid> candidate_pages;
  for (lsn_t current_lsn = last_lsn; current_lsn != NULL_LSN;) {
    auto record = ReadLogRecord(disk_, current_lsn, next_lsn_);
    if (record->GetType() == LogType::INSERT) {
      auto insert_log = std::static_pointer_cast<InsertLog>(record);
      candidate_pages.insert({insert_log->GetOid(), insert_log->GetPageId()});
    } else if (record->GetType() == LogType::DELETE) {
      auto delete_log = std::static_pointer_cast<DeleteLog>(record);
      candidate_pages.insert({delete_log->GetOid(), delete_log->GetPageId()});
    }
    current_lsn = record->GetPrevLSN();
    chain.push_back(std::move(record));
  }

  // A page whose persisted image already includes this or a later LSN also
  // includes the corresponding undo (page writes are atomic at page granularity).
  std::unordered_set<TablePageid> pages_to_undo;
  for (const auto &page_id : candidate_pages) {
    if (!catalog_->TableExists(page_id.table_oid_)) {
      continue;
    }
    auto table = catalog_->GetTable(page_id.table_oid_);
    auto page = buffer_pool_->GetPage(table->GetDbOid(), page_id.table_oid_, page_id.page_id_);
    TablePage table_page(page);
    if (table_page.GetPageLSN() < rollback_lsn) {
      pages_to_undo.insert(page_id);
    }
  }

  for (const auto &record : chain) {
    if (record->GetType() == LogType::INSERT) {
      auto insert_log = std::static_pointer_cast<InsertLog>(record);
      if (pages_to_undo.find({insert_log->GetOid(), insert_log->GetPageId()}) != pages_to_undo.end()) {
        record->Undo(*buffer_pool_, *catalog_, *this, NULL_LSN);
      }
    } else if (record->GetType() == LogType::DELETE) {
      auto delete_log = std::static_pointer_cast<DeleteLog>(record);
      if (pages_to_undo.find({delete_log->GetOid(), delete_log->GetPageId()}) != pages_to_undo.end()) {
        record->Undo(*buffer_pool_, *catalog_, *this, NULL_LSN);
      }
    } else if (record->GetType() == LogType::NEW_PAGE) {
      record->Undo(*buffer_pool_, *catalog_, *this, NULL_LSN);
    }
  }

  bool applied_undo = false;
  for (const auto &page_id : pages_to_undo) {
    if (!catalog_->TableExists(page_id.table_oid_)) {
      continue;
    }
    auto table = catalog_->GetTable(page_id.table_oid_);
    auto page = buffer_pool_->GetPage(table->GetDbOid(), page_id.table_oid_, page_id.page_id_);
    TablePage table_page(page);
    table_page.SetPageLSN(rollback_lsn);
    applied_undo = true;
  }
  if (applied_undo) {
    IncrementRedoCount();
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
    for (auto iterator = log_buffer_.cbegin(); iterator != log_buffer_.cend();) {
      const auto &log_record = *iterator;
      if (lsn != NULL_LSN && log_record->GetLSN() > lsn) {
        ++iterator;
        continue;
      }
      const auto log_size = log_record->GetSize();
      auto bytes = std::make_unique<char[]>(log_size);
      log_record->SerializeTo(bytes.get());
      disk_.WriteLog(static_cast<uint32_t>(log_record->GetLSN()), static_cast<uint32_t>(log_size), bytes.get());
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
  if (disk_.FileExists(NEXT_LSN_NAME)) {
    std::ifstream in(NEXT_LSN_NAME);
    lsn_t persisted_next_lsn = FIRST_LSN;
    in >> persisted_next_lsn;
    next_lsn_ = persisted_next_lsn;
  } else {
    next_lsn_ = FIRST_LSN;
  }
  flushed_lsn_ = next_lsn_ - 1;

  lsn_t checkpoint_lsn = FIRST_LSN;
  if (disk_.FileExists(MASTER_RECORD_NAME)) {
    std::ifstream in(MASTER_RECORD_NAME);
    in >> checkpoint_lsn;
  }

  att_.clear();
  dpt_.clear();
  xid_t max_xid = FIRST_XID - 1;

  // Scan from the beginning to recover the largest xid as well as the post-checkpoint
  // ATT/DPT state. The log is not truncated by the basic Lab 2 implementation.
  for (lsn_t lsn = FIRST_LSN; lsn < next_lsn_;) {
    auto record = ReadLogRecord(disk_, lsn, next_lsn_);
    const xid_t xid = record->GetXid();
    if (IsTransactionXid(xid)) {
      max_xid = std::max(max_xid, xid);
    }

    if (lsn >= checkpoint_lsn) {
      switch (record->GetType()) {
        case LogType::BEGIN:
        case LogType::INSERT:
        case LogType::DELETE:
          if (IsTransactionXid(xid)) {
            att_[xid] = lsn;
          }
          if (record->GetType() == LogType::INSERT || record->GetType() == LogType::DELETE) {
            auto page_record = record;
            if (record->GetType() == LogType::INSERT) {
              auto insert_log = std::static_pointer_cast<InsertLog>(page_record);
              TablePageid key{insert_log->GetOid(), insert_log->GetPageId()};
              dpt_.try_emplace(key, lsn);
            } else {
              auto delete_log = std::static_pointer_cast<DeleteLog>(page_record);
              TablePageid key{delete_log->GetOid(), delete_log->GetPageId()};
              dpt_.try_emplace(key, lsn);
            }
          }
          break;
        case LogType::NEW_PAGE: {
          auto new_page_log = std::static_pointer_cast<NewPageLog>(record);
          if (IsTransactionXid(xid)) {
            att_[xid] = lsn;
          }
          dpt_.try_emplace(TablePageid{new_page_log->GetOid(), new_page_log->GetPageId()}, lsn);
          if (new_page_log->GetPrevPageId() != NULL_PAGE_ID) {
            dpt_.try_emplace(TablePageid{new_page_log->GetOid(), new_page_log->GetPrevPageId()}, lsn);
          }
          break;
        }
        case LogType::COMMIT:
        case LogType::ROLLBACK:
          if (IsTransactionXid(xid)) {
            att_.erase(xid);
          }
          break;
        case LogType::END_CHECKPOINT: {
          auto checkpoint = std::static_pointer_cast<EndCheckpointLog>(record);
          att_ = checkpoint->GetATT();
          dpt_ = checkpoint->GetDPT();
          break;
        }
        case LogType::BEGIN_CHECKPOINT:
          break;
      }
    }
    lsn += record->GetSize();
  }

  for (const auto &[xid, _] : att_) {
    if (IsTransactionXid(xid)) {
      max_xid = std::max(max_xid, xid);
    }
  }
  if (max_xid < std::numeric_limits<xid_t>::max() - 1) {
    transaction_manager_.SetNextXid(max_xid + 1);
  }
}

void LogManager::Redo() {
  if (dpt_.empty()) {
    return;
  }
  lsn_t redo_start = std::numeric_limits<lsn_t>::max();
  for (const auto &[_, rec_lsn] : dpt_) {
    redo_start = std::min(redo_start, rec_lsn);
  }

  for (lsn_t lsn = redo_start; lsn < next_lsn_;) {
    auto record = ReadLogRecord(disk_, lsn, next_lsn_);
    bool relevant = false;
    switch (record->GetType()) {
      case LogType::INSERT: {
        auto log = std::static_pointer_cast<InsertLog>(record);
        auto it = dpt_.find({log->GetOid(), log->GetPageId()});
        relevant = it != dpt_.end() && lsn >= it->second;
        break;
      }
      case LogType::DELETE: {
        auto log = std::static_pointer_cast<DeleteLog>(record);
        auto it = dpt_.find({log->GetOid(), log->GetPageId()});
        relevant = it != dpt_.end() && lsn >= it->second;
        break;
      }
      case LogType::NEW_PAGE: {
        auto log = std::static_pointer_cast<NewPageLog>(record);
        auto new_it = dpt_.find({log->GetOid(), log->GetPageId()});
        relevant = new_it != dpt_.end() && lsn >= new_it->second;
        if (log->GetPrevPageId() != NULL_PAGE_ID) {
          auto prev_it = dpt_.find({log->GetOid(), log->GetPrevPageId()});
          relevant = relevant || (prev_it != dpt_.end() && lsn >= prev_it->second);
        }
        break;
      }
      default:
        break;
    }
    if (record->GetType() == LogType::ROLLBACK) {
      if (buffer_pool_ && catalog_) {
        record->Redo(*buffer_pool_, *catalog_, *this);
      }
    } else if (relevant && buffer_pool_ && catalog_) {
      record->Redo(*buffer_pool_, *catalog_, *this);
    }
    lsn += record->GetSize();
  }
}

void LogManager::Undo() {
  std::vector<xid_t> losers;
  losers.reserve(att_.size());
  for (const auto &[xid, _] : att_) {
    if (IsTransactionXid(xid)) {
      losers.push_back(xid);
    }
  }
  for (xid_t xid : losers) {
    Rollback(xid);
    if (att_.find(xid) != att_.end()) {
      AppendRollbackLog(xid);
    }
  }
}

}  // namespace huadb
