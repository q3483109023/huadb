#include "table/table.h"

#include "common/constants.h"
#include "common/exceptions.h"
#include "table/table_page.h"

namespace huadb {

Table::Table(BufferPool &buffer_pool, LogManager &log_manager,
             oid_t oid, oid_t db_oid, ColumnList column_list,
             bool new_table, bool is_empty)
    : buffer_pool_(buffer_pool),
      log_manager_(log_manager),
      oid_(oid),
      db_oid_(db_oid),
      column_list_(std::move(column_list)) {

  if (new_table || is_empty) {
    first_page_id_ = NULL_PAGE_ID;
  } else {
    first_page_id_ = 0;
  }
}

Rid Table::InsertRecord(std::shared_ptr<Record> record,
                        xid_t xid, cid_t cid, bool write_log) {

  if (record->GetSize() > MAX_RECORD_SIZE) {
    throw DbException(
        "Record size too large: " + std::to_string(record->GetSize()));
  }

  // 实验 1 不需要写日志，write_log 留给实验 2 使用
  (void)write_log;

  pageid_t page_id;

  std::unique_ptr<TablePage> table_page;

  // 情况一：表中还没有页面
  if (first_page_id_ == NULL_PAGE_ID) {

    // 创建第一个页面，页面编号从 0 开始
    page_id = 0;
    first_page_id_ = page_id;

    // 在 BufferPool 中创建新页面
    auto page = buffer_pool_.NewPage(db_oid_, oid_, page_id);

    // 使用 TablePage 初始化页面
    table_page = std::make_unique<TablePage>(page);
    table_page->Init();

  } else {

    // 情况二：表中已经存在页面

    // 从第一个页面开始遍历
    page_id = first_page_id_;

    while (true) {

      // 获取当前页面
      auto page = buffer_pool_.GetPage(db_oid_, oid_, page_id);

      table_page = std::make_unique<TablePage>(page);

      // 判断当前页面是否有足够的空间
      if (table_page->GetFreeSpaceSize() >= record->GetSize()) {
        break;
      }

      // 当前页面空间不足，获取下一个页面编号
      pageid_t next_page_id = table_page->GetNextPageId();

      // 如果存在下一个页面，则继续遍历
      if (next_page_id != NULL_PAGE_ID) {
        page_id = next_page_id;
        continue;
      }

      // 当前页面是最后一个页面，并且空间不足
      // 创建新的页面，页面编号为当前页面编号 + 1
      pageid_t new_page_id = page_id + 1;

      auto new_page = buffer_pool_.NewPage(
          db_oid_, oid_, new_page_id);

      // 将新页面追加到原页面链表末尾
      table_page->SetNextPageId(new_page_id);

      // 更新当前页面编号
      page_id = new_page_id;

      // 初始化新页面
      table_page = std::make_unique<TablePage>(new_page);
      table_page->Init();

      break;
    }
  }

  // 在找到的页面中插入记录
  slotid_t slot_id = table_page->InsertRecord(record, xid, cid);

  // 返回记录的位置
  return {page_id, slot_id};
}

void Table::DeleteRecord(const Rid &rid, xid_t xid, bool write_log) {

  // 实验 1 不需要写删除日志，write_log 留给实验 2 使用
  (void)write_log;

  // 根据 RID 获取记录所在的页面
  auto page = buffer_pool_.GetPage(
      db_oid_,
      oid_,
      rid.page_id_);

  // 使用 TablePage 操作页面
  TablePage table_page(page);

  // 删除指定 Slot 中的记录
  table_page.DeleteRecord(rid.slot_id_, xid);
}

Rid Table::UpdateRecord(const Rid &rid, xid_t xid, cid_t cid,
                        std::shared_ptr<Record> record, bool write_log) {

  // 更新操作采用删除旧记录 + 插入新记录的方式
  DeleteRecord(rid, xid, write_log);

  return InsertRecord(record, xid, cid, write_log);
}

void Table::UpdateRecordInPlace(const Record &record) {

  auto rid = record.GetRid();

  auto table_page = std::make_unique<TablePage>(
      buffer_pool_.GetPage(db_oid_, oid_, rid.page_id_));

  table_page->UpdateRecordInPlace(record, rid.slot_id_);
}

pageid_t Table::GetFirstPageId() const {
  return first_page_id_;
}

oid_t Table::GetOid() const {
  return oid_;
}

oid_t Table::GetDbOid() const {
  return db_oid_;
}

const ColumnList &Table::GetColumnList() const {
  return column_list_;
}

}  // namespace huadb