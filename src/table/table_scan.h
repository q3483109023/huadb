#pragma once

#include <unordered_map>
#include <unordered_set>

#include "common/types.h"
#include "storage/buffer_pool.h"
#include "table/record.h"
#include "table/table.h"

namespace huadb {

class TableScan {
 public:
  TableScan(BufferPool &buffer_pool, std::shared_ptr<Table> table, Rid rid);

  // snapshot_max is the first xid not included in the statement/transaction
  // snapshot. NULL_XID requests an unrestricted current scan (used by catalog
  // maintenance paths that call this method without an executor context).
  std::shared_ptr<Record> GetNextRecord(xid_t xid = NULL_XID, IsolationLevel isolation_level = DEFAULT_ISOLATION_LEVEL,
                                        cid_t cid = NULL_CID, const std::unordered_set<xid_t> &active_xids = {},
                                        xid_t snapshot_max = NULL_XID);

 private:
  BufferPool &buffer_pool_;
  std::shared_ptr<Table> table_;
  Rid rid_;
};

}  // namespace huadb
