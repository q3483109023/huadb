#pragma once

#include "catalog/column_list.h"
#include "common/types.h"
#include "log/log_manager.h"
#include "storage/buffer_pool.h"
#include "table/record.h"

namespace huadb {

class Table {
 public:
  Table(BufferPool &buffer_pool, LogManager &log_manager, oid_t oid, oid_t db_oid, ColumnList column_list,
        bool new_table, bool is_empty);

  // Insert a record and return its physical record identifier.
  // write_log is false for system-catalog operations and true for user data.
  Rid InsertRecord(std::shared_ptr<Record> record, xid_t xid, cid_t cid, bool write_log);
  void DeleteRecord(const Rid &rid, xid_t xid, bool write_log);
  Rid UpdateRecord(const Rid &rid, xid_t xid, cid_t cid, std::shared_ptr<Record> record, bool write_log);

  // In-place update is reserved for system-catalog metadata.
  void UpdateRecordInPlace(const Record &record);

  pageid_t GetFirstPageId() const;
  void SetFirstPageId(pageid_t page_id);

  oid_t GetOid() const;
  oid_t GetDbOid() const;
  const ColumnList &GetColumnList() const;

 private:
  BufferPool &buffer_pool_;
  LogManager &log_manager_;
  oid_t oid_;
  oid_t db_oid_;
  pageid_t first_page_id_;
  ColumnList column_list_;
};

}  // namespace huadb
