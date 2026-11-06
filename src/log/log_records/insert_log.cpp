#include "log/log_records/insert_log.h"

#include "table/table_page.h"

namespace huadb {

InsertLog::InsertLog(lsn_t lsn, xid_t xid, lsn_t prev_lsn, oid_t oid, pageid_t page_id, slotid_t slot_id,
                     db_size_t page_offset, db_size_t record_size, char *record)
    : LogRecord(LogType::INSERT, lsn, xid, prev_lsn),
      oid_(oid),
      page_id_(page_id),
      slot_id_(slot_id),
      page_offset_(page_offset),
      record_size_(record_size),
      record_(nullptr) {
  record_ = new char[record_size_];
  memcpy(record_, record, record_size_);
  size_ +=
      sizeof(oid_) + sizeof(page_id_) + sizeof(slot_id_) + sizeof(page_offset_) + sizeof(record_size_) + record_size_;
}

InsertLog::~InsertLog() { delete[] record_; }

size_t InsertLog::SerializeTo(char *data) const {
  size_t offset = LogRecord::SerializeTo(data);
  memcpy(data + offset, &oid_, sizeof(oid_));
  offset += sizeof(oid_);
  memcpy(data + offset, &page_id_, sizeof(page_id_));
  offset += sizeof(page_id_);
  memcpy(data + offset, &slot_id_, sizeof(slot_id_));
  offset += sizeof(slot_id_);
  memcpy(data + offset, &page_offset_, sizeof(page_offset_));
  offset += sizeof(page_offset_);
  memcpy(data + offset, &record_size_, sizeof(record_size_));
  offset += sizeof(record_size_);
  memcpy(data + offset, record_, record_size_);
  offset += record_size_;
  assert(offset == size_);
  return offset;
}

std::shared_ptr<InsertLog> InsertLog::DeserializeFrom(lsn_t lsn, const char *data) {
  xid_t xid;
  lsn_t prev_lsn;
  oid_t oid;
  pageid_t page_id;
  slotid_t slot_id;
  db_size_t page_offset, record_size;
  char *record;
  size_t offset = 0;

  memcpy(&xid, data + offset, sizeof(xid));
  offset += sizeof(xid);
  memcpy(&prev_lsn, data + offset, sizeof(prev_lsn));
  offset += sizeof(prev_lsn);
  memcpy(&oid, data + offset, sizeof(oid));
  offset += sizeof(oid);
  memcpy(&page_id, data + offset, sizeof(page_id));
  offset += sizeof(page_id);
  memcpy(&slot_id, data + offset, sizeof(slot_id));
  offset += sizeof(slot_id);
  memcpy(&page_offset, data + offset, sizeof(page_offset));
  offset += sizeof(page_offset);
  memcpy(&record_size, data + offset, sizeof(record_size));
  offset += sizeof(record_size);
  record = new char[record_size];
  memcpy(record, data + offset, record_size);
  offset += record_size;

  auto log = std::make_shared<InsertLog>(lsn, xid, prev_lsn, oid, page_id, slot_id, page_offset, record_size, record);
  delete[] record;
  return log;
}

void InsertLog::Undo(BufferPool &buffer_pool, Catalog &catalog, LogManager &log_manager, lsn_t undo_next_lsn) {
  (void)log_manager;
  (void)undo_next_lsn;
  if (!catalog.TableExists(oid_)) {
    return;
  }

  // 插入操作的逆操作是将对应槽位标记为删除。
  const oid_t db_oid = catalog.GetDatabaseOid(oid_);
  auto page = buffer_pool.GetPage(db_oid, oid_, page_id_);
  TablePage table_page(page);
  table_page.DeleteRecord(slot_id_, xid_);
}

void InsertLog::Redo(BufferPool &buffer_pool, Catalog &catalog, LogManager &log_manager) {
  if (!catalog.TableExists(oid_)) {
    return;
  }

  const oid_t db_oid = catalog.GetDatabaseOid(oid_);
  auto page = buffer_pool.GetPage(db_oid, oid_, page_id_);
  TablePage table_page(page);

  // PageLSN >= 当前日志 LSN 表示该日志对应的页面修改已经完成，无需重复执行。
  if (table_page.GetPageLSN() < lsn_) {
    table_page.RedoInsertRecord(slot_id_, record_, page_offset_, record_size_);
    table_page.SetPageLSN(lsn_);
    log_manager.IncrementRedoCount();
  }
}

oid_t InsertLog::GetOid() const { return oid_; }

pageid_t InsertLog::GetPageId() const { return page_id_; }

std::string InsertLog::ToString() const {
  return fmt::format("InsertLog\t\t[{}\toid: {}\tpage_id: {}\tslot_id: {}\tpage_offset: {}\trecord_size: {}]",
                     LogRecord::ToString(), oid_, page_id_, slot_id_, page_offset_, record_size_);
}

}  // namespace huadb
