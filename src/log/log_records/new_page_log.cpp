#include "log/log_records/new_page_log.h"

#include "common/exceptions.h"
#include "table/table.h"
#include "table/table_page.h"

namespace huadb {

NewPageLog::NewPageLog(lsn_t lsn, xid_t xid, lsn_t prev_lsn, oid_t oid, pageid_t prev_page_id, pageid_t page_id)
    : LogRecord(LogType::NEW_PAGE, lsn, xid, prev_lsn), oid_(oid), prev_page_id_(prev_page_id), page_id_(page_id) {
  size_ += sizeof(oid_) + sizeof(pageid_t) + sizeof(prev_page_id_);
}

size_t NewPageLog::SerializeTo(char *data) const {
  size_t offset = LogRecord::SerializeTo(data);
  std::memcpy(data + offset, &oid_, sizeof(oid_));
  offset += sizeof(oid_);
  std::memcpy(data + offset, &prev_page_id_, sizeof(prev_page_id_));
  offset += sizeof(prev_page_id_);
  std::memcpy(data + offset, &page_id_, sizeof(page_id_));
  offset += sizeof(page_id_);
  assert(offset == size_);
  return offset;
}

std::shared_ptr<NewPageLog> NewPageLog::DeserializeFrom(lsn_t lsn, const char *data) {
  xid_t xid;
  lsn_t prev_lsn;
  oid_t oid;
  pageid_t page_id, prev_page_id;
  size_t offset = 0;
  std::memcpy(&xid, data + offset, sizeof(xid));
  offset += sizeof(xid);
  std::memcpy(&prev_lsn, data + offset, sizeof(prev_lsn));
  offset += sizeof(prev_lsn);
  std::memcpy(&oid, data + offset, sizeof(oid));
  offset += sizeof(oid);
  std::memcpy(&prev_page_id, data + offset, sizeof(prev_page_id));
  offset += sizeof(prev_page_id);
  std::memcpy(&page_id, data + offset, sizeof(page_id));
  return std::make_shared<NewPageLog>(lsn, xid, prev_lsn, oid, prev_page_id, page_id);
}

void NewPageLog::Undo(BufferPool &buffer_pool, Catalog &catalog, LogManager &log_manager, lsn_t undo_next_lsn) {
  (void)buffer_pool;
  (void)catalog;
  (void)log_manager;
  (void)undo_next_lsn;
  // The lab storage layer has no page-deallocation primitive. Keep the page
  // linked and let the preceding InsertLog undo records turn its tuples into
  // invisible tombstones. Reusing the physical page id would otherwise leave
  // duplicate buffer-pool keys and break the page-LSN chain.
}

void NewPageLog::Redo(BufferPool &buffer_pool, Catalog &catalog, LogManager &log_manager) {
  if (!catalog.TableExists(oid_)) {
    return;
  }

  const oid_t db_oid = catalog.GetDatabaseOid(oid_);
  auto table = catalog.GetTable(oid_);

  // A page can be absent from the data file when its allocation log was
  // durable but the page itself had not yet been flushed at crash time.
  std::shared_ptr<Page> page;
  bool page_was_created = false;
  try {
    page = buffer_pool.GetPage(db_oid, oid_, page_id_);
  } catch (const DbException &) {
    page = buffer_pool.NewPage(db_oid, oid_, page_id_);
    page_was_created = true;
  }
  TablePage table_page(page);
  if (page_was_created || table_page.GetPageLSN() < lsn_) {
    table_page.Init();
    table_page.SetPageLSN(lsn_);
    log_manager.IncrementRedoCount();
  }

  if (prev_page_id_ == NULL_PAGE_ID) {
    table->SetFirstPageId(page_id_);
    return;
  }

  auto prev_page = buffer_pool.GetPage(db_oid, oid_, prev_page_id_);
  TablePage prev_table_page(prev_page);
  if (prev_table_page.GetPageLSN() < lsn_) {
    prev_table_page.SetNextPageId(page_id_);
    prev_table_page.SetPageLSN(lsn_);
    log_manager.IncrementRedoCount();
  }
}

oid_t NewPageLog::GetOid() const { return oid_; }

pageid_t NewPageLog::GetPageId() const { return page_id_; }

pageid_t NewPageLog::GetPrevPageId() const { return prev_page_id_; }

std::string NewPageLog::ToString() const {
  return fmt::format("NewPageLog\t\t[{}\toid: {}\tprev_page_id: {}\tpage_id: {}]", LogRecord::ToString(), oid_,
                     prev_page_id_, page_id_);
}

}  // namespace huadb
