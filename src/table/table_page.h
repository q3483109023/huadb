#pragma once

#include <string>

#include "common/types.h"
#include "log/log_manager.h"
#include "storage/page.h"
#include "table/record.h"

namespace huadb {

// page_lsn(8) + next_page(4) + page_lower(2) + page_upper(2) = 16
static constexpr db_size_t PAGE_HEADER_SIZE = sizeof(lsn_t) + sizeof(pageid_t) + sizeof(db_size_t) + sizeof(db_size_t);

class ColumnList;

class TablePage {
 public:
  explicit TablePage(std::shared_ptr<Page> page);

  void Init();
  slotid_t InsertRecord(std::shared_ptr<Record> record, xid_t xid, cid_t cid);
  void DeleteRecord(slotid_t slot_id, xid_t xid);
  void UpdateRecordInPlace(const Record &record, slotid_t slot_id);
  std::shared_ptr<Record> GetRecord(Rid rid, const ColumnList &column_list);

  // Lab 2 rollback and redo helpers.
  void UndoDeleteRecord(slotid_t slot_id);
  void UndoInsertRecord(slotid_t slot_id, xid_t xid);
  void RedoInsertRecord(slotid_t slot_id, char *raw_record, db_size_t page_offset, db_size_t record_size);

  db_size_t GetRecordCount() const;
  lsn_t GetPageLSN() const;
  pageid_t GetNextPageId() const;
  db_size_t GetLower() const;
  db_size_t GetUpper() const;
  db_size_t GetFreeSpaceSize() const;

  void SetNextPageId(pageid_t page_id);
  void SetPageLSN(lsn_t page_lsn);
  std::string ToString() const;

 private:
  std::shared_ptr<Page> page_;
  char *page_data_;
  lsn_t *page_lsn_;
  pageid_t *next_page_id_;
  db_size_t *lower_;
  db_size_t *upper_;
  Slot *slots_;
};

}  // namespace huadb
