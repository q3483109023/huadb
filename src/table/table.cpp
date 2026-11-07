#include "table/table.h"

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
  if (record == nullptr) {
    throw DbException("Cannot insert a null record");
  }
  if (record->GetSize() > MAX_RECORD_SIZE) {
    throw DbException("Record size too large: " + std::to_string(record->GetSize()));
  }

  pageid_t page_id = first_page_id_;
  pageid_t prev_page_id = NULL_PAGE_ID;
  std::shared_ptr<Page> page;
  std::unique_ptr<TablePage> table_page;

  // Find the first page with enough room. Pages form a forward-linked list.
  while (page_id != NULL_PAGE_ID) {
    page = buffer_pool_.GetPage(db_oid_, oid_, page_id);
    table_page = std::make_unique<TablePage>(page);
    if (table_page->GetFreeSpaceSize() >= record->GetSize()) {
      break;
    }
    prev_page_id = page_id;
    page_id = table_page->GetNextPageId();
  }

  // No existing page can hold this record. Allocate the first page as page 0,
  // otherwise allocate the page immediately following the current tail.
  if (page_id == NULL_PAGE_ID) {
    page_id = (prev_page_id == NULL_PAGE_ID) ? 0 : prev_page_id + 1;
    lsn_t new_page_lsn = NULL_LSN;
    if (write_log) {
      new_page_lsn = log_manager_.AppendNewPageLog(xid, oid_, prev_page_id, page_id);
    }

    page = buffer_pool_.NewPage(db_oid_, oid_, page_id);
    table_page = std::make_unique<TablePage>(page);
    table_page->Init();
    if (write_log) {
      table_page->SetPageLSN(new_page_lsn);
    }

    if (prev_page_id == NULL_PAGE_ID) {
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

  const db_size_t record_size = record->GetSize();
  const db_size_t page_offset = table_page->GetUpper() - record_size;
  const slotid_t slot_id = table_page->InsertRecord(std::move(record), xid, cid);

  // The inserted bytes are copied into the log record before the page can be
  // evicted. PageLSN is advanced only after the corresponding log is appended.
  if (write_log) {
    const lsn_t lsn = log_manager_.AppendInsertLog(xid, oid_, page_id, slot_id, page_offset, record_size,
                                                  page->GetData() + page_offset);
    table_page->SetPageLSN(lsn);
  }
  return {page_id, slot_id};
}

void Table::DeleteRecord(const Rid &rid, xid_t xid, bool write_log) {
  auto page = buffer_pool_.GetPage(db_oid_, oid_, rid.page_id_);
  TablePage table_page(page);
  lsn_t lsn = NULL_LSN;
  if (write_log) {
    lsn = log_manager_.AppendDeleteLog(xid, oid_, rid.page_id_, rid.slot_id_);
  }
  table_page.DeleteRecord(rid.slot_id_, xid);
  if (write_log) {
    table_page.SetPageLSN(lsn);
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
