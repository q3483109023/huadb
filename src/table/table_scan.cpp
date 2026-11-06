#include "table/table_scan.h"

#include <utility>

#include "table/table_page.h"

namespace huadb {

TableScan::TableScan(BufferPool &buffer_pool, std::shared_ptr<Table> table, Rid rid)
    : buffer_pool_(buffer_pool), table_(std::move(table)), rid_(rid) {}

std::shared_ptr<Record> TableScan::GetNextRecord(xid_t xid, IsolationLevel isolation_level, cid_t cid,
                                                 const std::unordered_set<xid_t> &active_xids) {
  // 事务可见性判断属于实验 3；实验 1、2 只需按槽号顺序读取并跳过已删除记录。
  (void)xid;
  (void)isolation_level;
  (void)cid;
  (void)active_xids;

  while (rid_.page_id_ != NULL_PAGE_ID) {
    auto page = buffer_pool_.GetPage(table_->GetDbOid(), table_->GetOid(), rid_.page_id_);
    TablePage table_page(page);

    // 当前页已经扫描完毕，沿 next_page_id_ 转到下一页。
    if (rid_.slot_id_ >= table_page.GetRecordCount()) {
      rid_.page_id_ = table_page.GetNextPageId();
      rid_.slot_id_ = 0;
      continue;
    }

    const Rid current_rid = rid_;
    ++rid_.slot_id_;

    auto record = table_page.GetRecord(current_rid, table_->GetColumnList());
    if (!record->IsDeleted()) {
      return record;
    }
  }

  return nullptr;
}

}  // namespace huadb
