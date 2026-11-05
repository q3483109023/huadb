#include "table/table_scan.h"

#include "table/table_page.h"
#include "common/constants.h"
namespace huadb {

TableScan::TableScan(BufferPool &buffer_pool, std::shared_ptr<Table> table, Rid rid)
    : buffer_pool_(buffer_pool), table_(std::move(table)), rid_(rid) {}

std::shared_ptr<Record> TableScan::GetNextRecord(xid_t xid, IsolationLevel isolation_level, cid_t cid,
                                                 const std::unordered_set<xid_t> &active_xids) {
  // 根据事务隔离级别及活跃事务集合，判断记录是否可见
  // LAB 3 BEGIN

  // 每次调用读取一条记录
  // 读取时更新 rid_ 变量，避免重复读取
  // 扫描结束时，返回空指针
  // 注意处理扫描空表的情况（rid_.page_id_ 为 NULL_PAGE_ID）
  // LAB 1 BEGIN
  //NULL_PAGE_ID表示表中没有页面，或者已经扫描结束,结束标记
  //只要当前不是结束标记，循环继续扫描。
  //初始状态：`rid_` 存着当前扫描位置 `(page_id_, slot_id_)`
  //`rid_` 保存的是**下次扫描的起始位置**。进入函数从 rid_ 指向的位置开始检查；找到一条可用记录返回，并且 rid_ 已经提前更新好了。
  //返回的记录位置 = `current_rid`,下一轮扫描起点 = `rid_`
  //获取当前页面
  auto page = buffer_pool_.GetPage(
    table_->GetDbOid(),
    table_->GetOid(),
    rid_.page_id_
  );
  //使用table_page操作当前页面
  TablePage table_page(page);
  //判断当前页面是否扫描完毕
  if(rid_.slot_id_>=table_page.GetRecordCount()){
    //移动到下一个页面
    rid_.page_id_=table_page.GetNextPageId();
    //新页面从slot0 开始扫描
    rid_.slot_id_=0;
    continue;
  }
  //保存当前记录的位置
  Rid current_rid=rid_;
  //更新记录扫描位置，指向下一条记录
  rid_.slot_id_++;

  //获取当前记录
  auto record = table_page.GetRecord(
    current_rid,
    table_->GetColumnList()
  );
  //如果记录没有被删除，则返回记录
  if(!record->IsDeleted()){
    return record;
  }

  //所有页面均扫描结束
  return nullptr;
}

}  // namespace huadb
