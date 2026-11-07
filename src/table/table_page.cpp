#include "table/table_page.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <limits>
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
    throw DbException("Cannot insert a null record into a table page");
  }
  const db_size_t record_size = record->GetSize();
  if (record_size > GetFreeSpaceSize()) {
    throw DbException("Not enough free space in table page");
  }

  const db_size_t slot_count = GetRecordCount();
  if (slot_count > std::numeric_limits<slotid_t>::max()) {
    throw DbException("Table page slot id overflow");
  }

  // Lab 3 version metadata. deleted_ remains false; xmax_ is the delete marker.
  record->SetDeleted(false);
  record->SetXmin(xid);
  record->SetXmax(NULL_XID);
  record->SetCid(cid);

  *upper_ = static_cast<db_size_t>(*upper_ - record_size);
  slots_[slot_count] = Slot{*upper_, record_size};
  record->SerializeTo(page_data_ + *upper_);
  *lower_ = static_cast<db_size_t>(*lower_ + sizeof(Slot));
  page_->SetDirty();
  return static_cast<slotid_t>(slot_count);
}

void TablePage::DeleteRecord(slotid_t slot_id, xid_t xid) {
  if (slot_id >= GetRecordCount()) {
    throw DbException("Slot id out of range in TablePage::DeleteRecord");
  }
  Record header;
  header.DeserializeHeaderFrom(page_data_ + slots_[slot_id].offset_);
  header.SetXmax(xid);
  header.SerializeHeaderTo(page_data_ + slots_[slot_id].offset_);
  page_->SetDirty();
}

void TablePage::UpdateRecordInPlace(const Record &record, slotid_t slot_id) {
  if (slot_id >= GetRecordCount()) {
    throw DbException("Slot id out of range in TablePage::UpdateRecordInPlace");
  }
  record.SerializeTo(page_data_ + slots_[slot_id].offset_);
  page_->SetDirty();
}

std::shared_ptr<Record> TablePage::GetRecord(Rid rid, const ColumnList &column_list) {
  if (rid.slot_id_ >= GetRecordCount()) {
    throw DbException("Slot id out of range in TablePage::GetRecord");
  }
  auto record = std::make_shared<Record>();
  record->DeserializeFrom(page_data_ + slots_[rid.slot_id_].offset_, column_list);
  record->SetRid(rid);
  return record;
}

void TablePage::UndoDeleteRecord(slotid_t slot_id) {
  if (slot_id >= GetRecordCount()) {
    throw DbException("Slot id out of range in TablePage::UndoDeleteRecord");
  }
  Record header;
  header.DeserializeHeaderFrom(page_data_ + slots_[slot_id].offset_);
  header.SetDeleted(false);
  header.SetXmax(NULL_XID);
  header.SerializeHeaderTo(page_data_ + slots_[slot_id].offset_);
  page_->SetDirty();
}

void TablePage::RedoInsertRecord(slotid_t slot_id, char *raw_record, db_size_t page_offset, db_size_t record_size) {
  if (raw_record == nullptr || page_offset < PAGE_HEADER_SIZE ||
      static_cast<size_t>(page_offset) + record_size > DB_PAGE_SIZE ||
      PAGE_HEADER_SIZE + (static_cast<size_t>(slot_id) + 1) * sizeof(Slot) > DB_PAGE_SIZE) {
    throw DbException("Invalid record location in TablePage::RedoInsertRecord");
  }
  std::memcpy(page_data_ + page_offset, raw_record, record_size);
  slots_[slot_id] = Slot{page_offset, record_size};
  const db_size_t new_lower = static_cast<db_size_t>(PAGE_HEADER_SIZE +
                                                      (static_cast<size_t>(slot_id) + 1) * sizeof(Slot));
  *lower_ = std::max(*lower_, new_lower);
  *upper_ = std::min(*upper_, page_offset);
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
    } else if (slots_[i].offset_ + RECORD_HEADER_SIZE >= DB_PAGE_SIZE) {
      oss << "***Error: record offset out of page boundary***" << std::endl;
    } else {
      Record header;
      header.DeserializeHeaderFrom(page_data_ + slots_[i].offset_);
      oss << "[deleted: " << header.IsDeleted() << ", xmin: " << header.GetXmin() << ", xmax: " << header.GetXmax()
          << ", cid: " << header.GetCid() << "]" << std::endl;
    }
  }
  oss << "]\n";
  return oss.str();
}

}  // namespace huadb
