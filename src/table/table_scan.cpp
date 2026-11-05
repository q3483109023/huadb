#include "table/table_scan.h"

#include "common/constants.h"
#include "table/table_page.h"

namespace huadb {

TableScan::TableScan(BufferPool &buffer_pool, std::shared_ptr<Table> table, Rid rid)
    : buffer_pool_(buffer_pool),
      table_(std::move(table)),
      rid_(rid) {}

std::shared_ptr<Record> TableScan::GetNextRecord(
    xid_t xid,
    IsolationLevel isolation_level,
    cid_t cid,
    const std::unordered_set<xid_t> &active_xids) {

  // 实验 1 不涉及事务可见性判断，以下参数留给实验 3
  (void)xid;
  (void)isolation_level;
  (void)cid;
  (void)active_xids;

  // NULL_PAGE_ID 表示表中没有页面，或者已经扫描结束
  while (rid_.page_id_ != NULL_PAGE_ID) {

    // 获取当前页面
    auto page = buffer_pool_.GetPage(
        table_->GetDbOid(),
        table_->GetOid(),
        rid_.page_id_);

    // 使用 TablePage 操作当前页面
    TablePage table_page(page);

    // 判断当前页面是否已经扫描完毕
    if (rid_.slot_id_ >= table_page.GetRecordCount()) {

      // 移动到下一个页面
      rid_.page_id_ = table_page.GetNextPageId();

      // 新页面从 slot 0 开始扫描
      rid_.slot_id_ = 0;

      continue;
    }

    // 保存当前记录的位置
    Rid current_rid = rid_;

    // 更新扫描位置，指向下一条记录
    rid_.slot_id_++;

    // 获取当前记录
    auto record = table_page.GetRecord(
        current_rid,
        table_->GetColumnList());

    // 如果记录没有被删除，则返回记录
    if (!record->IsDeleted()) {
      return record;
    }

    // 如果记录已经被删除，则跳过，继续扫描
  }

  // 所有页面均扫描结束
  return nullptr;
}

}  // namespace huadb