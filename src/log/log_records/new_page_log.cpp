#include "log/log_records/new_page_log.h"

#include <cstring>

#include "catalog/catalog.h"
#include "common/exceptions.h"
#include "log/log_manager.h"
#include "storage/buffer_pool.h"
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
  // Page allocation is structural and may have been reused by a later
  // committed transaction. Keep the page in the chain; the INSERT records
  // belonging to the loser are undone separately and leave it logically empty.
  (void)buffer_pool;
  (void)catalog;
  (void)log_manager;
  (void)undo_next_lsn;
}

void NewPageLog::Redo(BufferPool &buffer_pool, Catalog &catalog, LogManager &log_manager) {
  if (!catalog.TableExists(oid_)) {
    return;
  }
  auto table = catalog.GetTable(oid_);
  std::shared_ptr<Page> page;
  bool newly_allocated = false;
  try {
    page = buffer_pool.GetPage(table->GetDbOid(), oid_, page_id_);
  } catch (const DbException &) {
    // The page may not have reached disk before the crash. A fresh Page has
    // uninitialized bytes, so it must be initialized without first consulting
    // its indeterminate pageLSN.
    page = buffer_pool.NewPage(table->GetDbOid(), oid_, page_id_);
    newly_allocated = true;
  }
  TablePage table_page(page);
  if (newly_allocated || table_page.GetPageLSN() < lsn_) {
    table_page.Init();
    table_page.SetPageLSN(lsn_);

    if (prev_page_id_ == NULL_PAGE_ID) {
      table->SetFirstPageId(page_id_);
    }
    if (prev_page_id_ != NULL_PAGE_ID) {
      auto prev_page = buffer_pool.GetPage(table->GetDbOid(), oid_, prev_page_id_);
      TablePage prev_table_page(prev_page);
      if (prev_table_page.GetPageLSN() < lsn_) {
        prev_table_page.SetNextPageId(page_id_);
        prev_table_page.SetPageLSN(lsn_);
      }
    }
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
