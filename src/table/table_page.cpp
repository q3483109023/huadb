#include "table/table_page.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <sstream>

#include "common/exceptions.h"

namespace huadb {

TablePage::TablePage(std::shared_ptr<Page> page) : page_(std::move(page)) {
  page_data_ = page_->GetData();
  db_size_t offset = 0;
  page_lsn_ = reinterpret_cast<lsn_t *>(page_data_);
  offset += sizeof(lsn_t);
  next_page_id_ = reinterpret_cast<pageid_t *>(page_data_ + offset);
  offset += sizeof(pageid_t);
  lower_ = reinterpret_cast<db_size_t *>(page_data_ + offset);
  offset += sizeof(db_size_t);
  upper_ = reinterpret_cast<db_size_t *>(page_data_ + offset);
  offset += sizeof(db_size_t);
  assert(offset == PAGE_HEADER_SIZE);
  slots_ = reinterpret_cast<Slot *>(page_data_ + PAGE_HEADER_SIZE);
}

void TablePage::Init() {
  *page_lsn_ = 0;
  *next_page_id_ = NULL_PAGE_ID;
  *lower_ = PAGE_HEADER_SIZE;
  *upper_ = DB_PAGE_SIZE;
  page_->SetDirty();
}

slotid_t TablePage::InsertRecord(std::shared_ptr<Record> record, xid_t xid, cid_t cid) {
  if (!record) {
    throw DbException("Cannot insert a null record");
  }
  record->SetDeleted(false);
  record->SetXmin(xid);
  record->SetXmax(NULL_XID);
  record->SetCid(cid);

  const db_size_t record_size = record->GetSize();
  if (record_size > MAX_RECORD_SIZE || GetFreeSpaceSize() < record_size) {
    throw DbException("Not enough free space in table page");
  }
  const slotid_t slot_id = static_cast<slotid_t>(GetRecordCount());
  *upper_ = static_cast<db_size_t>(*upper_ - record_size);
  slots_[slot_id].offset_ = *upper_;
  slots_[slot_id].size_ = record_size;
  *lower_ = static_cast<db_size_t>(*lower_ + sizeof(Slot));
  record->SerializeTo(page_data_ + slots_[slot_id].offset_);
  page_->SetDirty();
  return slot_id;
}

void TablePage::DeleteRecord(slotid_t slot_id, xid_t xid) {
  if (slot_id >= GetRecordCount()) {
    throw DbException("Invalid slot id in TablePage::DeleteRecord");
  }
  Record record;
  record.DeserializeHeaderFrom(page_data_ + slots_[slot_id].offset_);
  record.SetXmax(xid);
  // deleted_ is reserved for permanently invalidated (aborted-insert) versions.
  // Ordinary MVCC deletes are represented by xmax_, so older snapshots can still see them.
  record.SetDeleted(false);
  record.SerializeHeaderTo(page_data_ + slots_[slot_id].offset_);
  page_->SetDirty();
}

void TablePage::UpdateRecordInPlace(const Record &record, slotid_t slot_id) {
  if (slot_id >= GetRecordCount() || record.GetSize() != slots_[slot_id].size_) {
    throw DbException("Invalid in-place record update");
  }
  record.SerializeTo(page_data_ + slots_[slot_id].offset_);
  page_->SetDirty();
}

std::shared_ptr<Record> TablePage::GetRecord(Rid rid, const ColumnList &column_list) {
  if (rid.slot_id_ >= GetRecordCount()) {
    return nullptr;
  }
  auto record = std::make_shared<Record>();
  record->DeserializeFrom(page_data_ + slots_[rid.slot_id_].offset_, column_list);
  record->SetRid(rid);
  return record;
}

void TablePage::UndoDeleteRecord(slotid_t slot_id) {
  if (slot_id >= GetRecordCount()) {
    throw DbException("Invalid slot id in TablePage::UndoDeleteRecord");
  }
  Record record;
  record.DeserializeHeaderFrom(page_data_ + slots_[slot_id].offset_);
  record.SetXmax(NULL_XID);
  record.SetDeleted(false);
  record.SerializeHeaderTo(page_data_ + slots_[slot_id].offset_);
  page_->SetDirty();
}

void TablePage::RedoInsertRecord(slotid_t slot_id, char *raw_record, db_size_t page_offset, db_size_t record_size) {
  if (raw_record == nullptr || record_size == 0 || page_offset < PAGE_HEADER_SIZE ||
      static_cast<size_t>(page_offset) + record_size > DB_PAGE_SIZE ||
      static_cast<size_t>(PAGE_HEADER_SIZE) + (static_cast<size_t>(slot_id) + 1) * sizeof(Slot) > DB_PAGE_SIZE) {
    throw DbException("Invalid insert log record in TablePage::RedoInsertRecord");
  }

  const db_size_t count = GetRecordCount();
  if (slot_id > count) {
    throw DbException("Non-contiguous slot id in TablePage::RedoInsertRecord");
  }
  if (slot_id == count) {
    *lower_ = static_cast<db_size_t>(*lower_ + sizeof(Slot));
  }
  slots_[slot_id].offset_ = page_offset;
  slots_[slot_id].size_ = record_size;
  *upper_ = std::min(*upper_, page_offset);
  std::memcpy(page_data_ + page_offset, raw_record, record_size);
  page_->SetDirty();
}

db_size_t TablePage::GetRecordCount() const { return (*lower_ - PAGE_HEADER_SIZE) / sizeof(Slot); }
lsn_t TablePage::GetPageLSN() const { return *page_lsn_; }
pageid_t TablePage::GetNextPageId() const { return *next_page_id_; }
db_size_t TablePage::GetLower() const { return *lower_; }
db_size_t TablePage::GetUpper() const { return *upper_; }

db_size_t TablePage::GetFreeSpaceSize() const {
  if (*upper_ < *lower_ + sizeof(Slot)) {
    return 0;
  }
  return static_cast<db_size_t>(*upper_ - *lower_ - sizeof(Slot));
}

void TablePage::SetNextPageId(pageid_t page_id) {
  *next_page_id_ = page_id;
  page_->SetDirty();
}

void TablePage::SetPageLSN(lsn_t page_lsn) {
  *page_lsn_ = page_lsn;
  page_->SetDirty();
}

std::string TablePage::ToString() const {
  std::ostringstream oss;
  oss << "TablePage[" << std::endl;
  oss << "  page_lsn: " << *page_lsn_ << std::endl;
  oss << "  next_page_id: " << *next_page_id_ << std::endl;
  oss << "  lower: " << *lower_ << std::endl;
  oss << "  upper: " << *upper_ << std::endl;
  if (*lower_ > *upper_) {
    oss << "\n***Error: lower > upper***" << std::endl;
  }
  oss << "  slots: " << std::endl;
  for (size_t i = 0; i < GetRecordCount(); i++) {
    oss << "    " << i << ": offset " << slots_[i].offset_ << ", size " << slots_[i].size_ << " ";
    if (slots_[i].size_ <= RECORD_HEADER_SIZE) {
      oss << "***Error: record size smaller than header size***" << std::endl;
    } else if (slots_[i].offset_ + slots_[i].size_ > DB_PAGE_SIZE) {
      oss << "***Error: record offset out of page boundary***" << std::endl;
    } else {
      RecordHeader header;
      header.DeserializeFrom(page_data_ + slots_[i].offset_);
      oss << header.ToString() << std::endl;
    }
  }
  oss << "]\n";
  return oss.str();
}

}  // namespace huadb
