#include "table/table_page.h"

#include <cassert>
#include <sstream>

namespace huadb {

TablePage::TablePage(std::shared_ptr<Page> page) : page_(page) {
  page_data_ = page->GetData();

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
  // 实验 1 不处理事务信息，xid 和 cid 留给实验 3 使用
  (void)xid;
  (void)cid;

  // 获取记录大小
  db_size_t record_size = record->GetSize();

  // 确保页面有足够空间容纳记录和一个 Slot
  assert(GetFreeSpaceSize() >= record_size);

  // 获取新记录的 slot_id
  slotid_t slot_id = GetRecordCount();

  // 从页面尾部向前分配空间
  *upper_ -= record_size;

  // 设置 Slot 中的记录偏移量和记录长度
  slots_[slot_id].offset_ = *upper_;
  slots_[slot_id].size_ = record_size;

  // 将记录序列化并写入页面
  record->SerializeTo(page_data_ + *upper_);

  // 更新 lower，表示 Slot 数组新增一个元素
  *lower_ += sizeof(Slot);

  // 将页面标记为脏页
  page_->SetDirty();

  // 返回新记录的 slot_id
  return slot_id;
}

void TablePage::DeleteRecord(slotid_t slot_id, xid_t xid) {
  // 实验 1 不处理事务删除信息
  (void)xid;

  // 获取该记录在页面中的起始地址
  char *record_data = page_data_ + slots_[slot_id].offset_;

  // 读取记录头
  Record record;
  record.DeserializeHeaderFrom(record_data);

  // 设置删除标记
  record.SetDeleted(true);

  // 将修改后的记录头重新写回页面
  record.SerializeHeaderTo(record_data);

  // 将页面标记为脏页
  page_->SetDirty();
}

void TablePage::UpdateRecordInPlace(const Record &record, slotid_t slot_id) {
  record.SerializeTo(page_data_ + slots_[slot_id].offset_);
  page_->SetDirty();
}

std::shared_ptr<Record> TablePage::GetRecord(Rid rid, const ColumnList &column_list) {
  // 根据 slot_id 获取记录在页面中的偏移量
  slotid_t slot_id = rid.slot_id_;

  assert(slot_id < GetRecordCount());

  char *record_data = page_data_ + slots_[slot_id].offset_;

  // 创建一个新的 Record 对象
  auto record = std::make_shared<Record>();

  // 根据表结构反序列化记录
  record->DeserializeFrom(record_data, column_list);

  // 设置记录的 RID
  record->SetRid(rid);

  return record;
}

void TablePage::UndoDeleteRecord(slotid_t slot_id) {
  // LAB 2：实验 2 实现
}

void TablePage::RedoInsertRecord(slotid_t slot_id, char *raw_record,
                                 db_size_t page_offset, db_size_t record_size) {
  // LAB 2：实验 2 实现
}

db_size_t TablePage::GetRecordCount() const {
  return (*lower_ - PAGE_HEADER_SIZE) / sizeof(Slot);
}

lsn_t TablePage::GetPageLSN() const {
  return *page_lsn_;
}

pageid_t TablePage::GetNextPageId() const {
  return *next_page_id_;
}

db_size_t TablePage::GetLower() const {
  return *lower_;
}

db_size_t TablePage::GetUpper() const {
  return *upper_;
}

db_size_t TablePage::GetFreeSpaceSize() const {
  if (*upper_ < *lower_ + sizeof(Slot)) {
    return 0;
  } else {
    return *upper_ - *lower_ - sizeof(Slot);
  }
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
    oss << "    " << i << ": offset " << slots_[i].offset_
        << ", size " << slots_[i].size_ << " ";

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