#include "common/sql_trace.h"

#include "table/table_scan.h"

#include "common/constants.h"

#include "table/table_page.h"

namespace huadb {

TableScan::TableScan(BufferPool &buffer_pool, std::shared_ptr<Table> table, Rid rid)
    : buffer_pool_(buffer_pool), table_(std::move(table)), rid_(rid) {}

std::shared_ptr<Record> TableScan::GetNextRecord(xid_t xid, IsolationLevel isolation_level, cid_t cid,
                                                 const std::unordered_set<xid_t> &active_xids) {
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
    if (!record || record->IsDeleted()) {
      continue;
    }

    // A NULL/DDL xmin denotes a catalog/bootstrap row. For a user transaction,
    // versions created by its current statement (cid >= current cid) are hidden;
    // this is what prevents Halloween re-visits during UPDATE.
    const xid_t xmin = record->GetXmin();
    const xid_t xmax = record->GetXmax();
    bool insert_visible = false;
    if (xmin == DDL_XID || xmin == NULL_XID) {
      insert_visible = true;
    } else if (xmin == xid) {
      insert_visible = record->GetCid() < cid;
    } else if (active_xids.find(xmin) == active_xids.end()) {
      // READ COMMITTED uses a fresh active set for each statement, so a
      // transaction with a numerically larger xid may already have committed
      // and must be visible. REPEATABLE READ / SERIALIZABLE use the snapshot
      // captured at BEGIN; transactions started after this xid remain
      // invisible even if they have since committed.
      insert_visible = isolation_level == IsolationLevel::READ_COMMITTED || xmin < xid;
    }

    if (!insert_visible) {
      continue;
    }

    bool delete_visible = false;
    if (xmax == NULL_XID) {
      delete_visible = false;
    } else if (xmax == xid || xmax == DDL_XID) {
      delete_visible = true;
    } else if (active_xids.find(xmax) != active_xids.end()) {
      delete_visible = false;
    } else {
      // As with xmin, READ COMMITTED consults the statement snapshot and can
      // observe a committed delete from a transaction with a larger xid.
      // A repeatable-read snapshot must ignore every transaction that started
      // after the current transaction, regardless of its later commit state.
      delete_visible = isolation_level == IsolationLevel::READ_COMMITTED || xmax < xid;
    }
    if (!delete_visible) {
      HUADB_TRACE("可见堆记录", "RID " + std::to_string(current_rid.page_id_) + "/" + std::to_string(current_rid.slot_id_), record->ToString());
      return record;
    }
  }
  return nullptr;
}

}  // namespace huadb
