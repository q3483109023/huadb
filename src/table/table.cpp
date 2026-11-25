#include "common/sql_trace.h"

#include "table/table.h"

#include <memory>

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
  if (record->GetSize() > MAX_RECORD_SIZE) {
    throw DbException("Record size too large: " + std::to_string(record->GetSize()));
  }

  record->SetDeleted(false);
  record->SetXmin(xid);
  record->SetXmax(NULL_XID);
  record->SetCid(cid);

  pageid_t page_id = first_page_id_;
  pageid_t prev_page_id = NULL_PAGE_ID;
  std::shared_ptr<Page> page;
  std::unique_ptr<TablePage> table_page;

  // Heap-file scan: pages are linked in increasing page-id order. Records are
  // appended to an existing page whenever a slot plus the record will fit.
  while (page_id != NULL_PAGE_ID) {
    page = buffer_pool_.GetPage(db_oid_, oid_, page_id);
    table_page = std::make_unique<TablePage>(page);
    if (table_page->GetFreeSpaceSize() >= record->GetSize()) {
      break;
    }
    prev_page_id = page_id;
    page_id = table_page->GetNextPageId();
  }

  if (page_id == NULL_PAGE_ID) {
    page_id = (prev_page_id == NULL_PAGE_ID) ? 0 : prev_page_id + 1;
    lsn_t new_page_lsn = NULL_LSN;
    if (write_log) {
      new_page_lsn = log_manager_.AppendNewPageLog(xid, oid_, prev_page_id, page_id);
    }

    page = buffer_pool_.NewPage(db_oid_, oid_, page_id);
    table_page = std::make_unique<TablePage>(page);
    table_page->Init();
    if (new_page_lsn != NULL_LSN) {
      table_page->SetPageLSN(new_page_lsn);
    }

    if (prev_page_id == NULL_PAGE_ID) {
      first_page_id_ = page_id;
    } else {
      auto prev_page = buffer_pool_.GetPage(db_oid_, oid_, prev_page_id);
      TablePage prev_table_page(prev_page);
      prev_table_page.SetNextPageId(page_id);
      if (new_page_lsn != NULL_LSN) {
        prev_table_page.SetPageLSN(new_page_lsn);
      }
    }
  }

  const slotid_t slot_id = static_cast<slotid_t>(table_page->GetRecordCount());
  lsn_t insert_lsn = NULL_LSN;
  if (write_log) {
    const db_size_t record_size = record->GetSize();
    const db_size_t page_offset = static_cast<db_size_t>(table_page->GetUpper() - record_size);
    auto raw_record = std::make_unique<char[]>(record_size);
    record->SerializeTo(raw_record.get());
    insert_lsn = log_manager_.AppendInsertLog(xid, oid_, page_id, slot_id, page_offset, record_size, raw_record.get());
  }

  const auto inserted_slot = table_page->InsertRecord(record, xid, cid);
  if (insert_lsn != NULL_LSN) {
    table_page->SetPageLSN(insert_lsn);
  }
  HUADB_TRACE("写入堆表", record->ToString(), "RID " + std::to_string(page_id) + "/" + std::to_string(inserted_slot));
  return {page_id, inserted_slot};
}

void Table::DeleteRecord(const Rid &rid, xid_t xid, bool write_log) {
  auto page = buffer_pool_.GetPage(db_oid_, oid_, rid.page_id_);
  TablePage table_page(page);
  if (rid.slot_id_ >= table_page.GetRecordCount()) {
    throw DbException("Invalid record RID in Table::DeleteRecord");
  }

  lsn_t delete_lsn = NULL_LSN;
  if (write_log) {
    delete_lsn = log_manager_.AppendDeleteLog(xid, oid_, rid.page_id_, rid.slot_id_);
  }
  table_page.DeleteRecord(rid.slot_id_, xid);
  if (delete_lsn != NULL_LSN) {
    table_page.SetPageLSN(delete_lsn);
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
