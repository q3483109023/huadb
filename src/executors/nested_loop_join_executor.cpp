#include "executors/nested_loop_join_executor.h"

#include "common/exceptions.h"

namespace huadb {

NestedLoopJoinExecutor::NestedLoopJoinExecutor(ExecutorContext &context,
                                               std::shared_ptr<const NestedLoopJoinOperator> plan,
                                               std::shared_ptr<Executor> left, std::shared_ptr<Executor> right)
    : Executor(context, {std::move(left), std::move(right)}), plan_(std::move(plan)) {}

void NestedLoopJoinExecutor::Init() {
  children_[0]->Init();
  children_[1]->Init();
  right_records_.clear();
  current_left_.reset();
  next_right_ = 0;
  if (plan_->join_type_ != JoinType::INNER) {
    throw DbException("Basic NestedLoopJoin supports INNER JOIN only");
  }
  while (auto record = children_[1]->Next()) {
    right_records_.push_back(std::move(record));
  }
}

std::shared_ptr<Record> NestedLoopJoinExecutor::Next() {
  while (true) {
    if (!current_left_) {
      current_left_ = children_[0]->Next();
      next_right_ = 0;
      if (!current_left_) {
        return nullptr;
      }
    }

    while (next_right_ < right_records_.size()) {
      const auto &right = right_records_[next_right_++];
      if (plan_->join_condition_) {
        const Value predicate = plan_->join_condition_->EvaluateJoin(current_left_, right);
        if (predicate.IsNull() || !predicate.GetValue<bool>()) {
          continue;
        }
      }
      auto joined = std::make_shared<Record>(*current_left_);
      joined->Append(*right);
      return joined;
    }
    current_left_.reset();
  }
}

}  // namespace huadb
