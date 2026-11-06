#include "log/log_manager.h"

#include <algorithm>
#include <fstream>
#include <memory>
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
  lsn_t lsn = next_lsn_.fetch_add(log->GetSize(), std::memory_order_relaxed);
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
  lsn_t lsn = next_lsn_.fetch_add(log->GetSize(), std::memory_order_relaxed);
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

  xid_t log_xid;
  if (xid == DDL_XID) {
    log_xid = NULL_XID;
  } else {
    log_xid = att_.at(xid);
  }

  auto log = std::make_shared<NewPageLog>(NULL_LSN, xid, log_xid, oid, prev_page_id, page_id);
  lsn_t lsn = next_lsn_.fetch_add(log->GetSize(), std::memory_order_relaxed);
  log->SetLSN(lsn);
  if (xid != DDL_XID) {
    att_[xid] = lsn;
  }
  {
    std::unique_lock lock(log_buffer_mutex_);
    log_buffer_.push_back(std::move(log));
  }

  // 新页面和被修改 next_page_id_ 的前驱页面都属于脏页。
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
  lsn_t lsn = next_lsn_.fetch_add(log->GetSize(), std::memory_order_relaxed);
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
  lsn_t lsn = next_lsn_.fetch_add(log->GetSize(), std::memory_order_relaxed);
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
  lsn_t lsn = next_lsn_.fetch_add(log->GetSize(), std::memory_order_relaxed);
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
  (void)async;  // 非阻塞检查点属于实验二高级功能；基础功能仍采用同步检查点。

  auto begin_checkpoint_log = std::make_shared<BeginCheckpointLog>(NULL_LSN, NULL_XID, NULL_LSN);
  lsn_t begin_lsn = next_lsn_.fetch_add(begin_checkpoint_log->GetSize(), std::memory_order_relaxed);
  begin_checkpoint_log->SetLSN(begin_lsn);
  {
    std::unique_lock lock(log_buffer_mutex_);
    log_buffer_.push_back(std::move(begin_checkpoint_log));
  }

  auto end_checkpoint_log = std::make_shared<EndCheckpointLog>(NULL_LSN, NULL_XID, NULL_LSN, att_, dpt_);
  lsn_t end_lsn = next_lsn_.fetch_add(end_checkpoint_log->GetSize(), std::memory_order_relaxed);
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
  auto att_iter = att_.find(xid);
  if (att_iter == att_.end()) {
    return;
  }

  // 从事务最后一条日志开始，沿 prev_lsn_ 链逆序撤销。
  lsn_t lsn = att_iter->second;
  while (lsn != NULL_LSN) {
    std::shared_ptr<LogRecord> log_record;

    if (flushed_lsn_ == NULL_LSN || lsn > flushed_lsn_) {
      // 尚未刷盘的日志位于 log_buffer_。
      std::shared_lock lock(log_buffer_mutex_);
      for (const auto &buffered_log : log_buffer_) {
        if (buffered_log->GetLSN() == lsn) {
          log_record = buffered_log;
          break;
        }
      }
    } else {
      // 已刷盘的日志根据 LSN（日志文件偏移）直接读取。
      auto log_data = std::make_unique<char[]>(MAX_LOG_SIZE);
      disk_.ReadLog(static_cast<uint32_t>(lsn), static_cast<uint32_t>(MAX_LOG_SIZE), log_data.get());
      log_record = LogRecord::DeserializeFrom(lsn, log_data.get());
    }

    if (log_record == nullptr) {
      throw DbException("Cannot find log record at LSN " + std::to_string(lsn) + " in Rollback");
    }

    const lsn_t prev_lsn = log_record->GetPrevLSN();
    log_record->Undo(*buffer_pool_, *catalog_, *this, prev_lsn);
    lsn = prev_lsn;
  }

  // 这里只负责按 prev_lsn 链撤销事务操作。
  // ROLLBACK 日志由调用方追加：普通事务由 DatabaseEngine::Rollback 追加，
  // 崩溃恢复中的 loser transaction 由 LogManager::Undo 追加。
}

void LogManager::Recover() {
  Analyze();
  Redo();
  Undo();
}

void LogManager::IncrementRedoCount() { redo_count_++; }

uint32_t LogManager::GetRedoCount() const { return redo_count_; }

void LogManager::Flush(lsn_t lsn) {
  size_t max_log_size = 0;
  lsn_t max_lsn = NULL_LSN;
  {
    std::unique_lock lock(log_buffer_mutex_);
    for (auto iterator = log_buffer_.cbegin(); iterator != log_buffer_.cend();) {
      const auto &log_record = *iterator;
      // 如果 lsn 为 NULL_LSN，表示 log_buffer_ 中所有日志都需要刷盘。
      if (lsn != NULL_LSN && log_record->GetLSN() > lsn) {
        iterator++;
        continue;
      }

      const auto log_size = log_record->GetSize();
      auto log = std::make_unique<char[]>(log_size);
      log_record->SerializeTo(log.get());
      disk_.WriteLog(static_cast<uint32_t>(log_record->GetLSN()), static_cast<uint32_t>(log_size), log.get());

      if (max_lsn == NULL_LSN || log_record->GetLSN() > max_lsn) {
        max_lsn = log_record->GetLSN();
        max_log_size = log_size;
      }
      iterator = log_buffer_.erase(iterator);
    }
  }

  // max_lsn 为 NULL_LSN 表示本次没有刷盘日志。
  if (max_lsn != NULL_LSN && (flushed_lsn_ == NULL_LSN || max_lsn > flushed_lsn_)) {
    flushed_lsn_ = max_lsn;
    lsn_t next_lsn = FIRST_LSN;
    if (disk_.FileExists(NEXT_LSN_NAME)) {
      std::ifstream in(NEXT_LSN_NAME);
      in >> next_lsn;
    }
    if (flushed_lsn_ + max_log_size > next_lsn) {
      std::ofstream out(NEXT_LSN_NAME);
      out << (flushed_lsn_ + max_log_size);
    }
  }
}

void LogManager::Analyze() {
  // 读取持久化的 next_lsn，丢弃崩溃前仅存在于内存日志缓存中的日志。
  if (disk_.FileExists(NEXT_LSN_NAME)) {
    std::ifstream in(NEXT_LSN_NAME);
    lsn_t next_lsn;
    in >> next_lsn;
    next_lsn_ = next_lsn;
  } else {
    next_lsn_ = FIRST_LSN;
  }
  flushed_lsn_ = next_lsn_.load() - 1;

  lsn_t checkpoint_lsn = FIRST_LSN;
  if (disk_.FileExists(MASTER_RECORD_NAME)) {
    std::ifstream in(MASTER_RECORD_NAME);
    in >> checkpoint_lsn;
  }

  att_.clear();
  dpt_.clear();
  redo_count_ = 0;

  xid_t max_xid = 0;
  const lsn_t end_lsn = next_lsn_.load();
  lsn_t lsn = checkpoint_lsn;

  // 从 Master Record 指向的 BEGIN_CHECKPOINT 开始正序分析日志。
  while (lsn < end_lsn) {
    auto log_data = std::make_unique<char[]>(MAX_LOG_SIZE);
    disk_.ReadLog(static_cast<uint32_t>(lsn), static_cast<uint32_t>(MAX_LOG_SIZE), log_data.get());
    auto log_record = LogRecord::DeserializeFrom(lsn, log_data.get());

    const xid_t xid = log_record->GetXid();
    if (xid != NULL_XID && xid != DDL_XID) {
      max_xid = std::max(max_xid, xid);
    }

    switch (log_record->GetType()) {
      case LogType::BEGIN: {
        att_[xid] = lsn;
        break;
      }
      case LogType::COMMIT:
      case LogType::ROLLBACK: {
        att_.erase(xid);
        break;
      }
      case LogType::INSERT: {
        if (xid != NULL_XID && xid != DDL_XID) {
          att_[xid] = lsn;
        }
        auto insert_log = std::static_pointer_cast<InsertLog>(log_record);
        const TablePageid page_key{insert_log->GetOid(), insert_log->GetPageId()};
        if (dpt_.find(page_key) == dpt_.end()) {
          dpt_[page_key] = lsn;
        }
        break;
      }
      case LogType::DELETE: {
        if (xid != NULL_XID && xid != DDL_XID) {
          att_[xid] = lsn;
        }
        auto delete_log = std::static_pointer_cast<DeleteLog>(log_record);
        const TablePageid page_key{delete_log->GetOid(), delete_log->GetPageId()};
        if (dpt_.find(page_key) == dpt_.end()) {
          dpt_[page_key] = lsn;
        }
        break;
      }
      case LogType::NEW_PAGE: {
        if (xid != NULL_XID && xid != DDL_XID) {
          att_[xid] = lsn;
        }
        auto new_page_log = std::static_pointer_cast<NewPageLog>(log_record);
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
        auto end_checkpoint_log = std::static_pointer_cast<EndCheckpointLog>(log_record);
        for (const auto &[active_xid, last_lsn] : end_checkpoint_log->GetATT()) {
          att_[active_xid] = last_lsn;
          if (active_xid != NULL_XID && active_xid != DDL_XID) {
            max_xid = std::max(max_xid, active_xid);
          }
        }
        for (const auto &[page_key, rec_lsn] : end_checkpoint_log->GetDPT()) {
          auto iter = dpt_.find(page_key);
          if (iter == dpt_.end() || rec_lsn < iter->second) {
            dpt_[page_key] = rec_lsn;
          }
        }
        break;
      }
      case LogType::BEGIN_CHECKPOINT:
      default:
        // 检查点起始日志及其他不涉及 ATT/DPT 更新的日志无需处理。
        break;
    }

    lsn += log_record->GetSize();
  }

  // 恢复事务 id 分配器，避免重启后复用已经出现过的 xid。
  if (max_xid < static_cast<xid_t>(-1)) {
    transaction_manager_.SetNextXid(max_xid + 1);
  }
}

void LogManager::Redo() {
  if (dpt_.empty()) {
    return;
  }

  // ARIES 从 DPT 中最小的 recLSN 开始扫描，而不是无条件从日志头开始。
  auto first_dirty_page = std::min_element(
      dpt_.begin(), dpt_.end(), [](const auto &lhs, const auto &rhs) { return lhs.second < rhs.second; });
  lsn_t lsn = first_dirty_page->second;
  const lsn_t end_lsn = next_lsn_.load();

  while (lsn < end_lsn) {
    auto log_data = std::make_unique<char[]>(MAX_LOG_SIZE);
    disk_.ReadLog(static_cast<uint32_t>(lsn), static_cast<uint32_t>(MAX_LOG_SIZE), log_data.get());
    auto log_record = LogRecord::DeserializeFrom(lsn, log_data.get());

    // 非页面更新日志的 Redo 为基类空操作；物理页面日志内部会检查 PageLSN。
    log_record->Redo(*buffer_pool_, *catalog_, *this);
    lsn += log_record->GetSize();
  }
}

void LogManager::Undo() {
  // 基础实验要求回滚 Analyze 阶段识别出的所有 loser transactions。
  // 先按 lastLSN 从大到小排序，尽量遵循 ARIES 的逆序撤销原则。
  std::vector<std::pair<lsn_t, xid_t>> active_transactions;
  active_transactions.reserve(att_.size());
  for (const auto &[xid, last_lsn] : att_) {
    active_transactions.emplace_back(last_lsn, xid);
  }
  std::sort(active_transactions.begin(), active_transactions.end(),
            [](const auto &lhs, const auto &rhs) { return lhs.first > rhs.first; });

  for (const auto &[last_lsn, xid] : active_transactions) {
    (void)last_lsn;
    if (att_.find(xid) != att_.end()) {
      Rollback(xid);
      // 恢复阶段没有 DatabaseEngine::Rollback 调用链，因此由这里追加结束日志。
      AppendRollbackLog(xid);
    }
  }
}

}  // namespace huadb
