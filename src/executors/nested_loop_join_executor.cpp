#include "executors/nested_loop_join_executor.h"
#include "executors/join_support.h"
namespace huadb {
NestedLoopJoinExecutor::NestedLoopJoinExecutor(ExecutorContext &context,
    std::shared_ptr<const NestedLoopJoinOperator> plan,
    std::shared_ptr<Executor> left, std::shared_ptr<Executor> right)
    : Executor(context, {std::move(left), std::move(right)}), plan_(std::move(plan)) {}
void NestedLoopJoinExecutor::Init() {
  if (plan_->join_type_ != JoinType::INNER) throw DbException("NestedLoop supports INNER JOIN only");
  children_[0]->Init(); current_left_.reset();
}
std::shared_ptr<Record> NestedLoopJoinExecutor::Next() {
  while (true) {
    if (!current_left_) {
      current_left_ = children_[0]->Next();
      if (!current_left_) return nullptr;
      children_[1]->Init(); ++context_.join_metrics.inner_scans;
    }
    auto right = children_[1]->Next();
    if (!right) { current_left_.reset(); continue; }
    ++context_.join_metrics.comparisons;
    if (plan_->join_condition_) {
      const auto p = plan_->join_condition_->EvaluateJoin(current_left_, right);
      if (p.IsNull() || p.GetType() != Type::BOOL || !p.GetValue<bool>()) continue;
    }
    ++context_.join_metrics.matches;
    return JoinRecords(*current_left_, *right);
  }
}
}  // namespace huadb
