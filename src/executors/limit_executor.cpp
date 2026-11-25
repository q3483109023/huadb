#include "common/sql_trace.h"

#include "executors/limit_executor.h"

namespace huadb {

LimitExecutor::LimitExecutor(ExecutorContext &context, std::shared_ptr<const LimitOperator> plan,
                             std::shared_ptr<Executor> child)
    : Executor(context, {std::move(child)}), plan_(std::move(plan)) {}

void LimitExecutor::Init() {
  HUADB_TRACE("初始化", "Operator", plan_->OutputColumns().ToString());
  children_[0]->Init();
  skipped_ = 0;
  emitted_ = 0;
}

std::shared_ptr<Record> LimitExecutor::Next() {
  HUADB_TRACE("请求一行", "Next()", "");
  sql_trace::Nest trace_depth;
  const uint32_t offset = plan_->limit_offset_.value_or(0);
  while (skipped_ < offset) {
    auto skipped = children_[0]->Next();
    if (!skipped) {
      skipped_ = offset;
      HUADB_TRACE("流结束", "", "nullptr");
      return nullptr;
    }
    HUADB_TRACE("OFFSET 跳过", skipped->ToString(), std::to_string(skipped_ + 1));
    ++skipped_;
  }

  if (plan_->limit_count_.has_value() && emitted_ >= *plan_->limit_count_) {
    HUADB_TRACE("流结束", "", "nullptr");
    return nullptr;
  }
  auto record = children_[0]->Next();
  if (record) {
    ++emitted_;
  }
  HUADB_TRACE("返回", "Record 或 nullptr", record ? record->ToString() : "nullptr");
  return record;
}

}  // namespace huadb
