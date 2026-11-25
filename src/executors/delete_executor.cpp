#include "common/sql_trace.h"

#include "executors/delete_executor.h"

#include "common/exceptions.h"

namespace huadb {

DeleteExecutor::DeleteExecutor(ExecutorContext &context, std::shared_ptr<const DeleteOperator> plan,
                               std::shared_ptr<Executor> child)
    : Executor(context, {std::move(child)}), plan_(std::move(plan)) {
  table_ = context_.GetCatalog().GetTable(plan_->GetTableOid());
}

void DeleteExecutor::Init() {
  HUADB_TRACE("初始化", "Operator", plan_->OutputColumns().ToString());
  finished_ = false;
  children_[0]->Init();
}

std::shared_ptr<Record> DeleteExecutor::Next() {
  HUADB_TRACE("请求一行", "Next()", "");
  sql_trace::Nest trace_depth;
  if (finished_) {
    HUADB_TRACE("流结束", "", "nullptr");
    return nullptr;
  }
  if (!context_.GetLockManager().LockTable(context_.GetXid(), LockType::IX, plan_->GetTableOid())) {
    throw DbException("Cannot acquire table lock");
  }
  uint32_t count = 0;
  while (auto record = children_[0]->Next()) {
    if (!context_.GetLockManager().LockRow(context_.GetXid(), LockType::X, plan_->GetTableOid(), record->GetRid())) {
      throw DbException("Cannot acquire row lock");
    }
    table_->DeleteRecord(record->GetRid(), context_.GetXid(), true);
    HUADB_TRACE("删除记录", record->ToString(), "标记删除");
    count++;
  }
  finished_ = true;
  auto result = std::make_shared<Record>(std::vector{Value(count)});
  HUADB_TRACE("返回", "Record 或 nullptr", result->ToString());
  return result;
}

}  // namespace huadb
