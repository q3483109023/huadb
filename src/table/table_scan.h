#pragma once

#include <unordered_set>

#include "common/types.h"
#include "storage/buffer_pool.h"
#include "table/record.h"
#include "table/table.h"
#include "transaction/transaction_manager.h"

namespace huadb {

class TableScan {
 public:
  TableScan(BufferPool &buffer_pool, std::shared_ptr<Table> table, Rid rid);
  std::shared_ptr<Record> GetNextRecord(xid_t xid = NULL_XID, IsolationLevel isolation_level = DEFAULT_ISOLATION_LEVEL,
                                        cid_t cid = NULL_CID,
                                        const std::unordered_set<xid_t> &active_xids = {});

 private:
  BufferPool &buffer_pool_;
  std::shared_ptr<Table> table_;
  Rid rid_;
};

}  // namespace huadb
