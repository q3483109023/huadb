#include "executors/merge_join_executor.h"
namespace huadb {
MergeJoinExecutor::MergeJoinExecutor(ExecutorContext &context,
    std::shared_ptr<const MergeJoinOperator> plan,
    std::shared_ptr<Executor> left, std::shared_ptr<Executor> right)
    : Executor(context, {std::move(left), std::move(right)}), plan_(std::move(plan)) {}
void MergeJoinExecutor::Init() {
  if (plan_->join_type_ != JoinType::INNER) throw DbException("MergeJoin supports INNER JOIN only");
  children_[0]->Init(); children_[1]->Init();
  left_.reset(); right_.reset(); group_.clear(); group_key_.reset();
  match_pos_ = 0; started_ = false; ++context_.join_metrics.inner_scans;
}
std::shared_ptr<Record> MergeJoinExecutor::Next() {
  if (!started_) { left_ = children_[0]->Next(); right_ = children_[1]->Next(); started_ = true; }
  while (left_) {
    auto lk = NormalizeJoinKey(plan_->left_key_->Evaluate(left_));
    if (!lk) { left_ = children_[0]->Next(); continue; }
    if (group_key_) {
      ++context_.join_metrics.comparisons;
      if (*lk == *group_key_) {
        if (match_pos_ < group_.size()) {
          ++context_.join_metrics.matches;
          return JoinRecords(*left_, *group_[match_pos_++]);
        }
        match_pos_ = 0; left_ = children_[0]->Next(); continue;
      }
      group_.clear(); group_key_.reset(); match_pos_ = 0;
    }
    if (!right_) return nullptr;
    auto rk = NormalizeJoinKey(plan_->right_key_->Evaluate(right_));
    if (!rk) { right_ = children_[1]->Next(); continue; }
    ++context_.join_metrics.comparisons;
    if (*lk < *rk) { left_ = children_[0]->Next(); continue; }
    ++context_.join_metrics.comparisons;
    if (*rk < *lk) { right_ = children_[1]->Next(); continue; }
    group_key_ = *rk;
    size_t work = KeyWorkBytes(*rk);
    while (right_) {
      rk = NormalizeJoinKey(plan_->right_key_->Evaluate(right_));
      ++context_.join_metrics.comparisons;
      if (!rk || *rk != *group_key_) break;
      work += RecordWorkBytes(*right_);
      context_.CheckWork(work);
      group_.push_back(std::move(right_));
      right_ = children_[1]->Next();
    }
  }
  return nullptr;
}
}  // namespace huadb
