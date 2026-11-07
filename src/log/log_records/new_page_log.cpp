#include "log/log_records/new_page_log.h"

#include <cstring>
#include <filesystem>

#include "catalog/catalog.h"
#include "common/constants.h"
#include "log/log_manager.h"
#include "table/table.h"
#include "table/table_page.h"

namespace huadb {

NewPageLog::NewPageLog(lsn_t lsn, xid_t xid, lsn_t prev_lsn, oid_t oid, pageid_t prev_page_id, pageid_t page_id)
    : LogRecord(LogType::NEW_PAGE, lsn, xid, prev_lsn),
      oid_(oid),
      prev_page_id_(prev_page_id),
      page_id_(page_id) {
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
  // Page allocation is not reclaimed by the basic heap-file format. The corresponding
  // INSERT records are undone separately, leaving an empty/tombstoned page in the chain.
}

void NewPageLog::Redo(BufferPool &buffer_pool, Catalog &catalog, LogManager &log_manager) {
  if (!catalog.TableExists(oid_)) {
    return;
  }
  auto table = catalog.GetTable(oid_);
  const std::string path = Disk::GetFilePath(table->GetDbOid(), oid_);
  const uint64_t required_bytes = (static_cast<uint64_t>(page_id_) + 1) * DB_PAGE_SIZE;

  std::shared_ptr<Page> page;
  bool page_created = false;
  // Avoid a failed short read (which leaves the Disk fstream in fail state): use file
  // length to decide whether this page has reached disk. GetPage also finds a cached page.
  if (std::filesystem::exists(path) && std::filesystem::file_size(path) >= required_bytes) {
    page = buffer_pool.GetPage(table->GetDbOid(), oid_, page_id_);
  } else {
    page = buffer_pool.NewPage(table->GetDbOid(), oid_, page_id_);
    TablePage new_page(page);
    new_page.Init();
    page_created = true;
  }

  TablePage table_page(page);
  bool changed = page_created;
  if (table_page.GetPageLSN() < lsn_) {
    table_page.SetPageLSN(lsn_);
    changed = true;
  }

  if (prev_page_id_ == NULL_PAGE_ID) {
    if (table->GetFirstPageId() == NULL_PAGE_ID) {
      table->SetFirstPageId(page_id_);
      changed = true;
    }
  } else {
    auto prev_page = buffer_pool.GetPage(table->GetDbOid(), oid_, prev_page_id_);
    TablePage prev_table_page(prev_page);
    if (prev_table_page.GetPageLSN() < lsn_) {
      if (prev_table_page.GetNextPageId() != page_id_) {
        prev_table_page.SetNextPageId(page_id_);
      }
      prev_table_page.SetPageLSN(lsn_);
      changed = true;
    }
  }

  if (changed) {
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
