#include "common/sql_trace.h"

#include "executors/insert_executor.h"

#include "common/exceptions.h"

namespace huadb {

InsertExecutor::InsertExecutor(ExecutorContext &context, std::shared_ptr<const InsertOperator> plan,
                               std::shared_ptr<Executor> child)
    : Executor(context, {std::move(child)}), plan_(std::move(plan)) {}

void InsertExecutor::Init() {
  HUADB_TRACE("初始化", "Operator", plan_->OutputColumns().ToString());
  finished_ = false;
  children_[0]->Init();
  table_ = context_.GetCatalog().GetTable(plan_->GetTableOid());
  column_list_ = context_.GetCatalog().GetTableColumnList(plan_->GetTableOid());
}

std::shared_ptr<Record> InsertExecutor::Next() {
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
    std::vector<Value> values(column_list_.Length());
    const auto &insert_columns = plan_->GetInsertColumns().GetColumns();
    for (size_t i = 0; i < insert_columns.size(); i++) {
      auto column_index = column_list_.GetColumnIndex(insert_columns[i].GetName());
      values[column_index] = record->GetValue(i);
    }
    auto table_record = std::make_shared<Record>(std::move(values));
    table_->InsertRecord(std::move(table_record), context_.GetXid(), context_.GetCid(), true);
    count++;
  }
  finished_ = true;
  auto result = std::make_shared<Record>(std::vector{Value(count)});
  HUADB_TRACE("返回", "Record 或 nullptr", result->ToString());
  return result;
}

}  // namespace huadb
