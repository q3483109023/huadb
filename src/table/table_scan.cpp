#include "table/table_scan.h"

#include "table/table_page.h"

namespace huadb {

TableScan::TableScan(BufferPool &buffer_pool, std::shared_ptr<Table> table, Rid rid)
    : buffer_pool_(buffer_pool), table_(std::move(table)), rid_(rid) {}

std::shared_ptr<Record> TableScan::GetNextRecord(xid_t xid, IsolationLevel isolation_level, cid_t cid,
                                                 const std::unordered_set<xid_t> &active_xids) {
  // READ COMMITTED uses a statement snapshot. REPEATABLE READ and SERIALIZABLE use the
  // transaction-start snapshot supplied by the caller.
  while (rid_.page_id_ != NULL_PAGE_ID) {
    auto page = buffer_pool_.GetPage(table_->GetDbOid(), table_->GetOid(), rid_.page_id_);
    TablePage table_page(page);

    if (rid_.slot_id_ >= table_page.GetRecordCount()) {
      rid_.page_id_ = table_page.GetNextPageId();
      rid_.slot_id_ = 0;
      continue;
    }

    const Rid current_rid = rid_;
    ++rid_.slot_id_;
    auto record = table_page.GetRecord(current_rid, table_->GetColumnList());

    // deleted_ is retained for compatibility with pages produced by the Lab 1 format.
    if (record->IsDeleted() || record->GetXmin() == NULL_XID) {
      continue;
    }

    bool insert_visible = false;
    if (record->GetXmin() == xid) {
      // Do not read versions created by the current SQL command (Halloween protection).
      insert_visible = record->GetCid() < cid;
    } else if (isolation_level == IsolationLevel::READ_COMMITTED) {
      insert_visible = active_xids.find(record->GetXmin()) == active_xids.end();
    } else {
      insert_visible = record->GetXmin() < xid && active_xids.find(record->GetXmin()) == active_xids.end();
    }
    if (!insert_visible) {
      continue;
    }

    bool deleted_visible = false;
    const xid_t xmax = record->GetXmax();
    if (xmax != NULL_XID) {
      if (xmax == xid) {
        deleted_visible = true;
      } else if (isolation_level == IsolationLevel::READ_COMMITTED) {
        deleted_visible = active_xids.find(xmax) == active_xids.end();
      } else {
        deleted_visible = xmax < xid && active_xids.find(xmax) == active_xids.end();
      }
    }
    if (!deleted_visible) {
      return record;
    }
  }
  return nullptr;
}

}  // namespace huadb
