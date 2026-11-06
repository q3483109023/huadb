#include "table/table.h"

#include <cassert>
#include <memory>
#include <utility>

#include "common/exceptions.h"
#include "table/table_page.h"

namespace huadb {

Table::Table(BufferPool &buffer_pool, LogManager &log_manager, oid_t oid, oid_t db_oid, ColumnList column_list,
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

Rid Table::InsertRecord(std::shared_ptr<Record> record, xid_t xid, cid_t cid, bool write_log) {
  if (record->GetSize() > MAX_RECORD_SIZE) {
    throw DbException("Record size too large: " + std::to_string(record->GetSize()));
  }

  // 从 first_page_id_ 开始沿页面链表寻找有足够空闲空间的页面。
  pageid_t page_id = first_page_id_;
  pageid_t prev_page_id = NULL_PAGE_ID;
  std::shared_ptr<Page> page;
  std::unique_ptr<TablePage> table_page;

  while (page_id != NULL_PAGE_ID) {
    page = buffer_pool_.GetPage(db_oid_, oid_, page_id);
    table_page = std::make_unique<TablePage>(page);
    if (table_page->GetFreeSpaceSize() >= record->GetSize()) {
      break;
    }

    prev_page_id = page_id;
    page_id = table_page->GetNextPageId();
  }

  // 没有可用页面时，在链表尾部追加一个新页面。
  if (page_id == NULL_PAGE_ID) {
    page_id = (prev_page_id == NULL_PAGE_ID) ? 0 : prev_page_id + 1;

    // 先追加 NewPageLog，再修改新页面和前驱页面，满足 WAL 顺序。
    lsn_t new_page_lsn = NULL_LSN;
    if (write_log) {
      new_page_lsn = log_manager_.AppendNewPageLog(xid, oid_, prev_page_id, page_id);
    }

    // 新分配的页面不需要先从磁盘读取。
    // BufferPool::NewPage 会复用缓存中同一 (table_oid, page_id) 的帧，
    // 避免回滚后重新分配页号时产生重复缓存项。
    page = buffer_pool_.NewPage(db_oid_, oid_, page_id);
    table_page = std::make_unique<TablePage>(page);
    table_page->Init();
    if (write_log) {
      table_page->SetPageLSN(new_page_lsn);
    }

    if (prev_page_id == NULL_PAGE_ID) {
      // 空表的第一个页面固定为 0 号页面。
      first_page_id_ = page_id;
    } else {
      auto prev_page = buffer_pool_.GetPage(db_oid_, oid_, prev_page_id);
      TablePage prev_table_page(prev_page);
      prev_table_page.SetNextPageId(page_id);
      if (write_log) {
        prev_table_page.SetPageLSN(new_page_lsn);
      }
    }
  }

  // 插入日志需要保存插入槽号、记录在页面中的偏移量及完整物理记录。
  const slotid_t slot_id = table_page->GetRecordCount();
  const db_size_t record_size = record->GetSize();
  const db_size_t page_offset = static_cast<db_size_t>(table_page->GetUpper() - record_size);

  lsn_t insert_lsn = NULL_LSN;
  std::unique_ptr<char[]> raw_record;
  if (write_log) {
    raw_record = std::make_unique<char[]>(record_size);
    record->SerializeTo(raw_record.get());
    insert_lsn = log_manager_.AppendInsertLog(xid, oid_, page_id, slot_id, page_offset, record_size,
                                              raw_record.get());
  }

  const slotid_t inserted_slot_id = table_page->InsertRecord(record, xid, cid);
  assert(inserted_slot_id == slot_id);
  if (write_log) {
    table_page->SetPageLSN(insert_lsn);
  }

  return {page_id, slot_id};
}

void Table::DeleteRecord(const Rid &rid, xid_t xid, bool write_log) {
  auto page = buffer_pool_.GetPage(db_oid_, oid_, rid.page_id_);
  TablePage table_page(page);

  // 删除日志必须先于页面修改写入日志缓存。
  lsn_t delete_lsn = NULL_LSN;
  if (write_log) {
    delete_lsn = log_manager_.AppendDeleteLog(xid, oid_, rid.page_id_, rid.slot_id_);
  }

  table_page.DeleteRecord(rid.slot_id_, xid);
  if (write_log) {
    table_page.SetPageLSN(delete_lsn);
  }
}

Rid Table::UpdateRecord(const Rid &rid, xid_t xid, cid_t cid, std::shared_ptr<Record> record, bool write_log) {
  DeleteRecord(rid, xid, write_log);
  return InsertRecord(record, xid, cid, write_log);
}

void Table::UpdateRecordInPlace(const Record &record) {
  auto rid = record.GetRid();
  auto table_page = std::make_unique<TablePage>(buffer_pool_.GetPage(db_oid_, oid_, rid.page_id_));
  table_page->UpdateRecordInPlace(record, rid.slot_id_);
}

pageid_t Table::GetFirstPageId() const { return first_page_id_; }

oid_t Table::GetOid() const { return oid_; }

oid_t Table::GetDbOid() const { return db_oid_; }

const ColumnList &Table::GetColumnList() const { return column_list_; }

}  // namespace huadb
