#include "common/sql_trace.h"

#include "executors/filter_executor.h"

namespace huadb {

FilterExecutor::FilterExecutor(ExecutorContext &context, std::shared_ptr<const FilterOperator> plan,
                               std::shared_ptr<Executor> child)
    : Executor(context, {std::move(child)}), plan_(std::move(plan)) {}

void FilterExecutor::Init() {
  HUADB_TRACE("初始化", "Operator", plan_->OutputColumns().ToString());
  children_[0]->Init();
}

std::shared_ptr<Record> FilterExecutor::Next() {
  HUADB_TRACE("请求一行", "Next()", "");
  sql_trace::Nest trace_depth;
  while (auto record = children_[0]->Next()) {
    auto value = plan_->predicate_->Evaluate(record);
    HUADB_TRACE("过滤判断", record->ToString(), value.ToString());
    if (!value.IsNull() && value.GetValue<bool>()) {
      HUADB_TRACE("返回", "Record 或 nullptr", record ? record->ToString() : "nullptr");
      return record;
    }
  }
  HUADB_TRACE("流结束", "", "nullptr");
  return nullptr;
}

}  // namespace huadb
