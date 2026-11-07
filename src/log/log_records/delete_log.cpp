#include "log/log_records/delete_log.h"

#include <cstring>

#include "catalog/catalog.h"
#include "log/log_manager.h"
#include "table/table.h"
#include "table/table_page.h"

namespace huadb {

DeleteLog::DeleteLog(lsn_t lsn, xid_t xid, lsn_t prev_lsn, oid_t oid, pageid_t page_id, slotid_t slot_id)
    : LogRecord(LogType::DELETE, lsn, xid, prev_lsn), oid_(oid), page_id_(page_id), slot_id_(slot_id) {
  size_ += sizeof(oid_) + sizeof(page_id_) + sizeof(slot_id_);
}

size_t DeleteLog::SerializeTo(char *data) const {
  size_t offset = LogRecord::SerializeTo(data);
  std::memcpy(data + offset, &oid_, sizeof(oid_));
  offset += sizeof(oid_);
  std::memcpy(data + offset, &page_id_, sizeof(page_id_));
  offset += sizeof(page_id_);
  std::memcpy(data + offset, &slot_id_, sizeof(slot_id_));
  offset += sizeof(slot_id_);
  assert(offset == size_);
  return offset;
}

std::shared_ptr<DeleteLog> DeleteLog::DeserializeFrom(lsn_t lsn, const char *data) {
  xid_t xid;
  lsn_t prev_lsn;
  oid_t oid;
  pageid_t page_id;
  slotid_t slot_id;
  size_t offset = 0;
  std::memcpy(&xid, data + offset, sizeof(xid));
  offset += sizeof(xid);
  std::memcpy(&prev_lsn, data + offset, sizeof(prev_lsn));
  offset += sizeof(prev_lsn);
  std::memcpy(&oid, data + offset, sizeof(oid));
  offset += sizeof(oid);
  std::memcpy(&page_id, data + offset, sizeof(page_id));
  offset += sizeof(page_id);
  std::memcpy(&slot_id, data + offset, sizeof(slot_id));
  return std::make_shared<DeleteLog>(lsn, xid, prev_lsn, oid, page_id, slot_id);
}

void DeleteLog::Undo(BufferPool &buffer_pool, Catalog &catalog, LogManager &log_manager, lsn_t undo_next_lsn) {
  (void)log_manager;
  (void)undo_next_lsn;
  if (!catalog.TableExists(oid_)) {
    return;
  }
  auto table = catalog.GetTable(oid_);
  auto page = buffer_pool.GetPage(table->GetDbOid(), oid_, page_id_);
  TablePage table_page(page);
  // LogManager advances the pageLSN after the entire transaction chain is undone.
  table_page.UndoDeleteRecord(slot_id_);
}

void DeleteLog::Redo(BufferPool &buffer_pool, Catalog &catalog, LogManager &log_manager) {
  if (!catalog.TableExists(oid_)) {
    return;
  }
  auto table = catalog.GetTable(oid_);
  auto page = buffer_pool.GetPage(table->GetDbOid(), oid_, page_id_);
  TablePage table_page(page);
  if (table_page.GetPageLSN() >= lsn_) {
    return;
  }
  table_page.DeleteRecord(slot_id_, xid_);
  table_page.SetPageLSN(lsn_);
  log_manager.IncrementRedoCount();
}

oid_t DeleteLog::GetOid() const { return oid_; }

pageid_t DeleteLog::GetPageId() const { return page_id_; }

std::string DeleteLog::ToString() const {
  return fmt::format("DeleteLog\t\t[{} oid: {}\tpage_id: {}\tslot_id: {}]", LogRecord::ToString(), oid_, page_id_,
                     slot_id_);
}

}  // namespace huadb
