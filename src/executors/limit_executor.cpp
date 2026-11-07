#include "executors/limit_executor.h"

namespace huadb {

LimitExecutor::LimitExecutor(ExecutorContext &context, std::shared_ptr<const LimitOperator> plan,
                             std::shared_ptr<Executor> child)
    : Executor(context, {std::move(child)}), plan_(std::move(plan)) {}

void LimitExecutor::Init() {
  children_[0]->Init();
  offset_remaining_ = plan_->limit_offset_.value_or(0);
  returned_count_ = 0;
}

std::shared_ptr<Record> LimitExecutor::Next() {
  while (offset_remaining_ > 0) {
    if (!children_[0]->Next()) {
      return nullptr;
    }
    --offset_remaining_;
  }

  if (plan_->limit_count_.has_value() && returned_count_ >= *plan_->limit_count_) {
    return nullptr;
  }
  auto record = children_[0]->Next();
  if (record) {
    ++returned_count_;
  }
  return record;
}

}  // namespace huadb
