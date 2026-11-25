#include "common/sql_trace.h"

#include "executors/projection_executor.h"

namespace huadb {

ProjectionExecutor::ProjectionExecutor(ExecutorContext &context, std::shared_ptr<const ProjectionOperator> plan,
                                       std::shared_ptr<Executor> child)
    : Executor(context, {std::move(child)}), plan_(std::move(plan)) {}

void ProjectionExecutor::Init() {
  HUADB_TRACE("初始化", "Operator", plan_->OutputColumns().ToString());
  children_[0]->Init();
}

std::shared_ptr<Record> ProjectionExecutor::Next() {
  HUADB_TRACE("请求一行", "Next()", "");
  sql_trace::Nest trace_depth;
  auto record = children_[0]->Next();
  if (!record) {
    HUADB_TRACE("流结束", "", "nullptr");
    return nullptr;
  }
  std::vector<Value> values;
  for (const auto &expr : plan_->exprs_) {
    values.push_back(expr->Evaluate(record));
  }
  auto result = std::make_unique<Record>(std::move(values), record->GetRid());
  HUADB_TRACE("投影", record->ToString(), result->ToString());
  return result;
}

}  // namespace huadb
