#include "executors/orderby_executor.h"

#include <algorithm>
#include "executors/join_support.h"

namespace huadb {

OrderByExecutor::OrderByExecutor(ExecutorContext &context, std::shared_ptr<const OrderByOperator> plan,
                                 std::shared_ptr<Executor> child)
    : Executor(context, {std::move(child)}), plan_(std::move(plan)) {}

void OrderByExecutor::Init() {
  children_[0]->Init();
  records_.clear();
  next_record_ = 0;
  materialized_ = false;
}

std::shared_ptr<Record> OrderByExecutor::Next() {
  if (!materialized_) {
    size_t work = 0;
    while (auto record = children_[0]->Next()) {
      work += RecordWorkBytes(*record);
      context_.CheckWork(work);
      records_.push_back(std::move(record));
    }
    std::stable_sort(records_.begin(), records_.end(), [this](const auto &lhs, const auto &rhs) {
      ++context_.join_metrics.sort_comparisons;
      for (const auto &[direction, expression] : plan_->order_bys_) {
        const Value left = expression->Evaluate(lhs);
        const Value right = expression->Evaluate(rhs);
        if (left.IsNull() || right.IsNull()) {
          if (left.IsNull() && right.IsNull()) {
            continue;
          }
          const bool null_first = direction == OrderByType::DESC;
          return left.IsNull() ? null_first : !null_first;
        }
        const bool ln = left.GetType() == Type::DOUBLE && std::isnan(left.GetValue<double>());
        const bool rn = right.GetType() == Type::DOUBLE && std::isnan(right.GetValue<double>());
        if (ln || rn) {
          if (ln && rn) continue;
          return direction == OrderByType::DESC ? ln : rn;
        }
        if (left.Equal(right)) {
          continue;
        }
        if (direction == OrderByType::DESC) {
          return left.Greater(right);
        }
        return left.Less(right);  // DEFAULT is ascending.
      }
      return false;
    });
    materialized_ = true;
  }

  if (next_record_ >= records_.size()) {
    return nullptr;
  }
  return records_[next_record_++];
}

}  // namespace huadb
