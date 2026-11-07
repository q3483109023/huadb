#include "table/table_page.h"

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
  if (record == nullptr) {
    throw DbException("Cannot insert a null record into a table page");
  }
  const db_size_t record_size = record->GetSize();
  if (record_size + sizeof(Slot) > GetFreeSpaceSize() + sizeof(Slot)) {
    throw DbException("Insufficient free space in table page");
  }

  // MVCC version metadata is stored in the fixed-size record header.
  record->SetDeleted(false);
  record->SetXmin(xid);
  record->SetXmax(NULL_XID);
  record->SetCid(cid);

  const slotid_t slot_id = static_cast<slotid_t>(GetRecordCount());
  const db_size_t record_offset = *upper_ - record_size;
  if (record_offset < *lower_ + sizeof(Slot)) {
    throw DbException("Insufficient free space for slot and record");
  }

  slots_[slot_id] = {record_offset, record_size};
  record->SerializeTo(page_data_ + record_offset);
  *lower_ += sizeof(Slot);
  *upper_ = record_offset;
  page_->SetDirty();
  return slot_id;
}

void TablePage::DeleteRecord(slotid_t slot_id, xid_t xid) {
  if (slot_id >= GetRecordCount()) {
    throw DbException("Invalid slot id in TablePage::DeleteRecord");
  }
  Record header;
  header.DeserializeHeaderFrom(page_data_ + slots_[slot_id].offset_);
  header.SetXmax(xid);
  header.SerializeHeaderTo(page_data_ + slots_[slot_id].offset_);
  page_->SetDirty();
}

void TablePage::UpdateRecordInPlace(const Record &record, slotid_t slot_id) {
  if (slot_id >= GetRecordCount()) {
    throw DbException("Invalid slot id in TablePage::UpdateRecordInPlace");
  }
  record.SerializeTo(page_data_ + slots_[slot_id].offset_);
  page_->SetDirty();
}

std::shared_ptr<Record> TablePage::GetRecord(Rid rid, const ColumnList &column_list) {
  if (rid.slot_id_ >= GetRecordCount()) {
    return nullptr;
  }
  const auto &slot = slots_[rid.slot_id_];
  if (slot.offset_ + slot.size_ > DB_PAGE_SIZE || slot.size_ < RECORD_HEADER_SIZE) {
    throw DbException("Corrupted slot metadata in TablePage::GetRecord");
  }
  auto record = std::make_shared<Record>();
  const auto bytes_read = record->DeserializeFrom(page_data_ + slot.offset_, column_list);
  if (bytes_read != slot.size_) {
    throw DbException("Record size does not match slot size");
  }
  record->SetRid(rid);
  return record;
}

void TablePage::UndoDeleteRecord(slotid_t slot_id) {
  if (slot_id >= GetRecordCount()) {
    throw DbException("Invalid slot id in TablePage::UndoDeleteRecord");
  }
  Record header;
  header.DeserializeHeaderFrom(page_data_ + slots_[slot_id].offset_);
  header.SetXmax(NULL_XID);
  header.SetDeleted(false);
  header.SerializeHeaderTo(page_data_ + slots_[slot_id].offset_);
  page_->SetDirty();
}

void TablePage::UndoInsertRecord(slotid_t slot_id, xid_t xid) {
  if (slot_id >= GetRecordCount()) {
    throw DbException("Invalid slot id in TablePage::UndoInsertRecord");
  }
  // The basic lab has no transaction-status table or compensation log record.
  // Invalidate an aborted insert by clearing xmin; deleted_ is deprecated by
  // Lab 3 and is not used for normal MVCC visibility.
  Record header;
  header.DeserializeHeaderFrom(page_data_ + slots_[slot_id].offset_);
  header.SetXmin(NULL_XID);
  header.SetXmax(NULL_XID);
  header.SetDeleted(false);
  (void)xid;
  header.SerializeHeaderTo(page_data_ + slots_[slot_id].offset_);
  page_->SetDirty();
}

void TablePage::RedoInsertRecord(slotid_t slot_id, char *raw_record, db_size_t page_offset, db_size_t record_size) {
  if (raw_record == nullptr || page_offset + record_size > DB_PAGE_SIZE || record_size < RECORD_HEADER_SIZE) {
    throw DbException("Invalid raw record in TablePage::RedoInsertRecord");
  }
  slots_[slot_id] = {page_offset, record_size};
  const db_size_t expected_lower = PAGE_HEADER_SIZE + (slot_id + 1) * sizeof(Slot);
  if (*lower_ < expected_lower) {
    *lower_ = expected_lower;
  }
  if (*upper_ > page_offset) {
    *upper_ = page_offset;
  }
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
  return *upper_ - *lower_ - sizeof(Slot);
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
    } else if (slots_[i].offset_ + RECORD_HEADER_SIZE >= DB_PAGE_SIZE) {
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
