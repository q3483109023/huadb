#include "log/log_records/new_page_log.h"

#include "common/exceptions.h"
#include "table/table_page.h"

namespace huadb {

NewPageLog::NewPageLog(lsn_t lsn, xid_t xid, lsn_t prev_lsn, oid_t oid, pageid_t prev_page_id, pageid_t page_id)
    : LogRecord(LogType::NEW_PAGE, lsn, xid, prev_lsn), oid_(oid), prev_page_id_(prev_page_id), page_id_(page_id) {
  size_ += sizeof(oid_) + sizeof(page_id_) + sizeof(prev_page_id_);
}

size_t NewPageLog::SerializeTo(char *data) const {
  size_t offset = LogRecord::SerializeTo(data);
  memcpy(data + offset, &oid_, sizeof(oid_));
  offset += sizeof(oid_);
  memcpy(data + offset, &prev_page_id_, sizeof(prev_page_id_));
  offset += sizeof(prev_page_id_);
  memcpy(data + offset, &page_id_, sizeof(page_id_));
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

  memcpy(&xid, data + offset, sizeof(xid));
  offset += sizeof(xid);
  memcpy(&prev_lsn, data + offset, sizeof(prev_lsn));
  offset += sizeof(prev_lsn);
  memcpy(&oid, data + offset, sizeof(oid));
  offset += sizeof(oid);
  memcpy(&prev_page_id, data + offset, sizeof(prev_page_id));
  offset += sizeof(prev_page_id);
  memcpy(&page_id, data + offset, sizeof(page_id));
  offset += sizeof(page_id);

  return std::make_shared<NewPageLog>(lsn, xid, prev_lsn, oid, prev_page_id, page_id);
}

void NewPageLog::Undo(BufferPool &buffer_pool, Catalog &catalog, LogManager &log_manager, lsn_t undo_next_lsn) {
  (void)log_manager;
  (void)undo_next_lsn;
  if (!catalog.TableExists(oid_) || prev_page_id_ == NULL_PAGE_ID) {
    // 首页面没有前驱页面；框架没有物理回收页面的接口，保留空的 0 号页面即可。
    return;
  }

  const oid_t db_oid = catalog.GetDatabaseOid(oid_);
  auto new_page = buffer_pool.GetPage(db_oid, oid_, page_id_);
  TablePage new_table_page(new_page);
  const pageid_t next_page_id = new_table_page.GetNextPageId();

  auto prev_page = buffer_pool.GetPage(db_oid, oid_, prev_page_id_);
  TablePage prev_table_page(prev_page);

  // 将新页面从单向链表中摘除；若它后面又追加了页面，则直接连接后继页面。
  if (prev_table_page.GetNextPageId() == page_id_) {
    prev_table_page.SetNextPageId(next_page_id);
  }
}

void NewPageLog::Redo(BufferPool &buffer_pool, Catalog &catalog, LogManager &log_manager) {
  if (!catalog.TableExists(oid_)) {
    return;
  }

  const oid_t db_oid = catalog.GetDatabaseOid(oid_);

  // 优先读取磁盘上的页面：它可能已经在崩溃前刷盘，不能无条件 NewPage 覆盖。
  // 如果该页尚未写入文件（ReadPage 越界），再在 BufferPool 中创建新页。
  std::shared_ptr<Page> page;
  try {
    page = buffer_pool.GetPage(db_oid, oid_, page_id_);
  } catch (const DbException &) {
    page = buffer_pool.NewPage(db_oid, oid_, page_id_);
  }

  bool redone = false;
  TablePage table_page(page);
  // 新页面可能尚未落盘，磁盘读出的全零页不是合法的 TablePage。
  const bool invalid_page = table_page.GetLower() < PAGE_HEADER_SIZE || table_page.GetUpper() > DB_PAGE_SIZE ||
                            table_page.GetLower() > table_page.GetUpper();
  if (invalid_page || table_page.GetPageLSN() < lsn_) {
    table_page.Init();
    table_page.SetPageLSN(lsn_);
    redone = true;
  }

  if (prev_page_id_ != NULL_PAGE_ID) {
    auto prev_page = buffer_pool.GetPage(db_oid, oid_, prev_page_id_);
    TablePage prev_table_page(prev_page);
    if (prev_table_page.GetPageLSN() < lsn_) {
      prev_table_page.SetNextPageId(page_id_);
      prev_table_page.SetPageLSN(lsn_);
      redone = true;
    }
  }

  if (redone) {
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
