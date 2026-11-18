#include "log/log_records/insert_log.h"

#include <cstring>

#include "catalog/catalog.h"
#include "common/exceptions.h"
#include "log/log_manager.h"
#include "storage/buffer_pool.h"
#include "table/table.h"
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
  std::memcpy(record_, record, record_size_);
  size_ += sizeof(oid_) + sizeof(page_id_) + sizeof(slot_id_) + sizeof(page_offset_) + sizeof(record_size_) +
           record_size_;
}

InsertLog::~InsertLog() { delete[] record_; }

size_t InsertLog::SerializeTo(char *data) const {
  size_t offset = LogRecord::SerializeTo(data);
  std::memcpy(data + offset, &oid_, sizeof(oid_));
  offset += sizeof(oid_);
  std::memcpy(data + offset, &page_id_, sizeof(page_id_));
  offset += sizeof(page_id_);
  std::memcpy(data + offset, &slot_id_, sizeof(slot_id_));
  offset += sizeof(slot_id_);
  std::memcpy(data + offset, &page_offset_, sizeof(page_offset_));
  offset += sizeof(page_offset_);
  std::memcpy(data + offset, &record_size_, sizeof(record_size_));
  offset += sizeof(record_size_);
  std::memcpy(data + offset, record_, record_size_);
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
  offset += sizeof(slot_id);
  std::memcpy(&page_offset, data + offset, sizeof(page_offset));
  offset += sizeof(page_offset);
  std::memcpy(&record_size, data + offset, sizeof(record_size));
  offset += sizeof(record_size);
  auto record = std::make_unique<char[]>(record_size);
  std::memcpy(record.get(), data + offset, record_size);
  auto log = std::make_shared<InsertLog>(lsn, xid, prev_lsn, oid, page_id, slot_id, page_offset, record_size,
                                         record.get());
  return log;
}

void InsertLog::Undo(BufferPool &buffer_pool, Catalog &catalog, LogManager &log_manager, lsn_t undo_next_lsn) {
  (void)log_manager;
  (void)undo_next_lsn;
  if (!catalog.TableExists(oid_)) {
    return;
  }
  auto table = catalog.GetTable(oid_);
  auto page = buffer_pool.GetPage(table->GetDbOid(), oid_, page_id_);
  TablePage table_page(page);
  auto record = table_page.GetRecord({page_id_, slot_id_}, table->GetColumnList());
  if (record) {
    // An aborted insert must remain permanently invisible. deleted_ is reserved
    // for this purpose after Lab 3; normal deletes are represented by xmax_.
    record->SetDeleted(true);
    table_page.UpdateRecordInPlace(*record, slot_id_);
  }
}

void InsertLog::Redo(BufferPool &buffer_pool, Catalog &catalog, LogManager &log_manager) {
  if (!catalog.TableExists(oid_)) {
    return;
  }
  auto table = catalog.GetTable(oid_);
  auto page = buffer_pool.GetPage(table->GetDbOid(), oid_, page_id_);
  TablePage table_page(page);
  if (table_page.GetPageLSN() >= lsn_) {
    return;
  }
  table_page.RedoInsertRecord(slot_id_, record_, page_offset_, record_size_);
  table_page.SetPageLSN(lsn_);
  log_manager.IncrementRedoCount();
}

oid_t InsertLog::GetOid() const { return oid_; }
pageid_t InsertLog::GetPageId() const { return page_id_; }

std::string InsertLog::ToString() const {
  return fmt::format("InsertLog\t\t[{}\toid: {}\tpage_id: {}\tslot_id: {}\tpage_offset: {}\trecord_size: {}]",
                     LogRecord::ToString(), oid_, page_id_, slot_id_, page_offset_, record_size_);
}

}  // namespace huadb
