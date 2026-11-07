#include "table/table_scan.h"

#include "table/table_page.h"

namespace huadb {

TableScan::TableScan(BufferPool &buffer_pool, std::shared_ptr<Table> table, Rid rid)
    : buffer_pool_(buffer_pool), table_(std::move(table)), rid_(rid) {}

std::shared_ptr<Record> TableScan::GetNextRecord(xid_t xid, IsolationLevel isolation_level, cid_t cid,
                                                 const std::unordered_set<xid_t> &active_xids,
                                                 xid_t snapshot_max) {
  (void)isolation_level;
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
    if (record == nullptr) {
      continue;
    }

    const xid_t xmin = record->GetXmin();
    const xid_t xmax = record->GetXmax();

    // Visibility of the inserting transaction. The xid high-water mark is
    // needed in addition to active_xids: transactions started after a RR
    // snapshot are not in that snapshot's active set, but their versions must
    // still remain invisible even if they commit before the next read.
    bool insert_visible = false;
    if (xmin == DDL_XID) {
      insert_visible = true;
    } else if (xmin == xid && xid != NULL_XID) {
      // A transaction sees its own prior commands, but not rows produced by
      // the same command (the latter also prevents the Halloween problem).
      insert_visible = record->GetCid() < cid;
    } else if (xmin != NULL_XID && active_xids.find(xmin) == active_xids.end()) {
      insert_visible = (snapshot_max == NULL_XID || xmin < snapshot_max);
    }
    if (!insert_visible) {
      continue;
    }

    // A delete is visible to this snapshot only if its transaction committed
    // before the snapshot. The current transaction always sees its own delete.
    bool delete_visible = false;
    if (xmax == DDL_XID) {
      delete_visible = true;
    } else if (xmax == xid && xid != NULL_XID) {
      delete_visible = true;
    } else if (xmax != NULL_XID && active_xids.find(xmax) == active_xids.end()) {
      delete_visible = (snapshot_max == NULL_XID || xmax < snapshot_max);
    }
    if (delete_visible) {
      continue;
    }
    return record;
  }
  return nullptr;
}

}  // namespace huadb
