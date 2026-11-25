#include "common/sql_trace.h"

#include "executors/values_executor.h"

namespace huadb {

ValuesExecutor::ValuesExecutor(ExecutorContext &context, std::shared_ptr<const ValuesOperator> plan)
    : Executor(context, {}), plan_(std::move(plan)) {}

void ValuesExecutor::Init() {
  HUADB_TRACE("初始化", "Operator", plan_->OutputColumns().ToString());
}

std::shared_ptr<Record> ValuesExecutor::Next() {
  HUADB_TRACE("请求一行", "Next()", "");
  sql_trace::Nest trace_depth;
  if (cursor_ >= plan_->values_.size()) {
    HUADB_TRACE("流结束", "", "nullptr");
    return nullptr;
  }
  std::vector<Value> values;
  for (const auto &expr : plan_->values_[cursor_]) {
    values.push_back(expr->Evaluate(nullptr));
  }
  cursor_++;
  auto result = std::make_unique<Record>(std::move(values));
  HUADB_TRACE("返回", "Record 或 nullptr", result->ToString());
  return result;
}

}  // namespace huadb
