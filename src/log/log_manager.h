#pragma once

#include <atomic>
#include <list>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>

#include "catalog/catalog.h"
#include "common/constants.h"
#include "log/log_record.h"
#include "storage/buffer_pool.h"
#include "storage/disk.h"
#include "transaction/transaction_manager.h"

namespace huadb {

class LogManager {
 public:
  LogManager(Disk &disk, TransactionManager &transaction_manager, lsn_t next_lsn);

  void SetBufferPool(std::shared_ptr<BufferPool> buffer_pool);
  void SetCatalog(std::shared_ptr<Catalog> catalog);

  lsn_t GetNextLSN() const;

  // Clear the log buffer to simulate a database crash.
  void Clear();
  // Flush buffered log records to disk.
  void Flush();
  // Add a page to the dirty page table.
  void SetDirty(oid_t oid, pageid_t page_id, lsn_t lsn);

  // Append log records.
  lsn_t AppendInsertLog(xid_t xid, oid_t oid, pageid_t page_id, slotid_t slot_id, db_size_t offset, db_size_t size,
                        char *new_record);
  lsn_t AppendDeleteLog(xid_t xid, oid_t oid, pageid_t page_id, slotid_t slot_id);
  lsn_t AppendNewPageLog(xid_t xid, oid_t oid, pageid_t prev_page_id, pageid_t page_id);
  lsn_t AppendBeginLog(xid_t xid);
  lsn_t AppendCommitLog(xid_t xid);
  lsn_t AppendRollbackLog(xid_t xid);

  // async is an advanced option; the basic implementation checkpoints synchronously.
  lsn_t Checkpoint(bool async = false);

  // Enforce WAL before flushing a data page, then remove it from the DPT.
  void FlushPage(oid_t table_oid, pageid_t page_id, lsn_t page_lsn);

  // Roll back one active transaction.
  void Rollback(xid_t xid);
  // Re-apply the logical undo encoded by a durable ROLLBACK record during recovery.
  void RedoRollback(xid_t xid, lsn_t last_lsn, lsn_t rollback_lsn);

  // Crash recovery.
  void Recover();

  void IncrementRedoCount();
  uint32_t GetRedoCount() const;

 private:
  // Flush buffered records up to and including lsn. NULL_LSN means all records.
  void Flush(lsn_t lsn);

  // ARIES phases.
  void Analyze();
  void Redo();
  void Undo();

  Disk &disk_;
  TransactionManager &transaction_manager_;
  std::shared_ptr<BufferPool> buffer_pool_;
  std::shared_ptr<Catalog> catalog_;

  std::unordered_map<xid_t, lsn_t> att_;
  std::unordered_map<TablePageid, lsn_t> dpt_;

  std::atomic<lsn_t> next_lsn_;
  lsn_t flushed_lsn_;

  std::list<std::shared_ptr<LogRecord>> log_buffer_;
  std::shared_mutex log_buffer_mutex_;

  uint32_t redo_count_ = 0;
};

}  // namespace huadb
