#pragma once

#include <string>
#include <algorithm>
#include "common/constants.h"
#include "common/exceptions.h"
#include <vector>
#include <unordered_map>

#include "catalog/catalog.h"
#include "transaction/lock_manager.h"
#include "transaction/transaction_manager.h"

namespace huadb {

struct JoinMetrics {
  size_t comparisons = 0, blocks = 0, inner_scans = 0, build_rows = 0, probes = 0;
  size_t matches = 0, sort_comparisons = 0, work_peak_bytes = 0;
  size_t index_key_comparisons = 0, hash_calls = 0, hash_key_comparisons = 0;
  size_t temp_reads = 0, temp_writes = 0, temp_read_bytes = 0, temp_write_bytes = 0;
};
struct ExecutionStat {
  std::string name;
  size_t init_calls = 0, next_calls = 0, output_rows = 0;
  std::vector<size_t> children;
};

class ExecutorContext {
 public:
  ExecutorContext(BufferPool &buffer_pool, Catalog &catalog, TransactionManager &transaction_manager,
                  LockManager &lock_manager, xid_t xid, IsolationLevel isolation_level, cid_t cid,
                  bool is_modification_sql)
      : buffer_pool_(buffer_pool),
        catalog_(catalog),
        transaction_manager_(transaction_manager),
        lock_manager_(lock_manager),
        xid_(xid),
        isolation_level_(isolation_level),
        cid_(cid),
        is_modification_sql_(is_modification_sql) {}

  BufferPool &GetBufferPool() const { return buffer_pool_; }
  Catalog &GetCatalog() const { return catalog_; }
  TransactionManager &GetTransactionManager() const { return transaction_manager_; }
  LockManager &GetLockManager() const { return lock_manager_; }
  xid_t GetXid() const { return xid_; }
  IsolationLevel GetIsolationLevel() const { return isolation_level_; }
  cid_t GetCid() const { return cid_; }
  bool IsModificationSql() const { return is_modification_sql_; }

  // Per-operator accounting budget, not process RSS. B-2 block pages hold outer rows.
  size_t work_mem_pages = 65536, join_block_pages = 5;
  JoinMetrics join_metrics;
  void CheckWork(size_t bytes) {
    if (bytes > work_mem_pages * DB_PAGE_SIZE)
      throw DbException("join/sort work memory exceeded (no external spill for this algorithm)");
    join_metrics.work_peak_bytes = std::max(join_metrics.work_peak_bytes, bytes);
  }
  bool profile_enabled = false;
  std::vector<ExecutionStat> profile;
  std::unordered_map<const void *, size_t> profile_ids;

 private:
  BufferPool &buffer_pool_;
  Catalog &catalog_;
  TransactionManager &transaction_manager_;
  LockManager &lock_manager_;
  xid_t xid_;
  IsolationLevel isolation_level_;
  cid_t cid_;
  bool is_modification_sql_;
};

}  // namespace huadb
