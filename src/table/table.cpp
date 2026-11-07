#include "table/table.h"

#include "common/constants.h"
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
  first_page_id_ = (new_table || is_empty) ? NULL_PAGE_ID : 0;
}

Rid Table::InsertRecord(std::shared_ptr<Record> record, xid_t xid, cid_t cid, bool write_log) {
  if (!record) {
    throw DbException("Cannot insert a null record");
  }
  const db_size_t record_size = record->GetSize();
  if (record_size > MAX_RECORD_SIZE) {
    throw DbException("Record size too large: " + std::to_string(record_size));
  }

  pageid_t page_id = first_page_id_;
  std::shared_ptr<Page> page;
  std::unique_ptr<TablePage> table_page;

  // A newly created table has no page. Page ids form a forward chain beginning at 0.
  if (page_id == NULL_PAGE_ID) {
    page_id = 0;
    page = buffer_pool_.NewPage(db_oid_, oid_, page_id);
    table_page = std::make_unique<TablePage>(page);
    table_page->Init();
    first_page_id_ = page_id;

    if (write_log) {
      const lsn_t lsn = log_manager_.AppendNewPageLog(xid, oid_, NULL_PAGE_ID, page_id);
      table_page->SetPageLSN(lsn);
    }
  } else {
    // Find the first page with enough contiguous space; otherwise append a page.
    while (true) {
      page = buffer_pool_.GetPage(db_oid_, oid_, page_id);
      table_page = std::make_unique<TablePage>(page);
      if (table_page->GetFreeSpaceSize() >= record_size) {
        break;
      }

      const pageid_t next_page_id = table_page->GetNextPageId();
      if (next_page_id != NULL_PAGE_ID) {
        page_id = next_page_id;
        continue;
      }

      const pageid_t new_page_id = page_id + 1;
      auto new_page = buffer_pool_.NewPage(db_oid_, oid_, new_page_id);
      auto new_table_page = std::make_unique<TablePage>(new_page);
      new_table_page->Init();

      lsn_t new_page_lsn = NULL_LSN;
      if (write_log) {
        new_page_lsn = log_manager_.AppendNewPageLog(xid, oid_, page_id, new_page_id);
      }
      table_page->SetNextPageId(new_page_id);
      if (write_log) {
        table_page->SetPageLSN(new_page_lsn);
        new_table_page->SetPageLSN(new_page_lsn);
      }

      page_id = new_page_id;
      page = std::move(new_page);
      table_page = std::move(new_table_page);
      break;
    }
  }

  const slotid_t slot_id = table_page->InsertRecord(record, xid, cid);
  const db_size_t page_offset = table_page->GetUpper();
  if (write_log) {
    const lsn_t lsn = log_manager_.AppendInsertLog(xid, oid_, page_id, slot_id, page_offset, record_size,
                                                  page->GetData() + page_offset);
    table_page->SetPageLSN(lsn);
  }
  return {page_id, slot_id};
}

void Table::DeleteRecord(const Rid &rid, xid_t xid, bool write_log) {
  if (rid.page_id_ == NULL_PAGE_ID) {
    throw DbException("Cannot delete a record with an invalid page id");
  }
  auto page = buffer_pool_.GetPage(db_oid_, oid_, rid.page_id_);
  auto table_page = std::make_unique<TablePage>(page);
  if (write_log) {
    const lsn_t lsn = log_manager_.AppendDeleteLog(xid, oid_, rid.page_id_, rid.slot_id_);
    table_page->DeleteRecord(rid.slot_id_, xid);
    table_page->SetPageLSN(lsn);
  } else {
    table_page->DeleteRecord(rid.slot_id_, xid);
  }
}

Rid Table::UpdateRecord(const Rid &rid, xid_t xid, cid_t cid, std::shared_ptr<Record> record, bool write_log) {
  DeleteRecord(rid, xid, write_log);
  return InsertRecord(std::move(record), xid, cid, write_log);
}

void Table::UpdateRecordInPlace(const Record &record) {
  auto rid = record.GetRid();
  auto table_page = std::make_unique<TablePage>(buffer_pool_.GetPage(db_oid_, oid_, rid.page_id_));
  table_page->UpdateRecordInPlace(record, rid.slot_id_);
}

pageid_t Table::GetFirstPageId() const { return first_page_id_; }

void Table::SetFirstPageId(pageid_t page_id) { first_page_id_ = page_id; }

oid_t Table::GetOid() const { return oid_; }

oid_t Table::GetDbOid() const { return db_oid_; }

const ColumnList &Table::GetColumnList() const { return column_list_; }

}  // namespace huadb
