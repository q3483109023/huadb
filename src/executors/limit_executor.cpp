#include "executors/limit_executor.h"

namespace huadb {

LimitExecutor::LimitExecutor(ExecutorContext &context, std::shared_ptr<const LimitOperator> plan,
                             std::shared_ptr<Executor> child)
    : Executor(context, {std::move(child)}), plan_(std::move(plan)) {}

void LimitExecutor::Init() {
  children_[0]->Init();
  skipped_ = 0;
  emitted_ = 0;
}

std::shared_ptr<Record> LimitExecutor::Next() {
  const uint32_t offset = plan_->limit_offset_.value_or(0);
  while (skipped_ < offset) {
    if (!children_[0]->Next()) {
      skipped_ = offset;
      return nullptr;
    }
    ++skipped_;
  }

  if (plan_->limit_count_.has_value() && emitted_ >= *plan_->limit_count_) {
    return nullptr;
  }
  auto record = children_[0]->Next();
  if (record) {
    ++emitted_;
  }
  return record;
}

}  // namespace huadb
