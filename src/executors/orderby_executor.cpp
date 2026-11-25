#include "common/sql_trace.h"

#include "executors/orderby_executor.h"

#include <algorithm>

namespace huadb {

OrderByExecutor::OrderByExecutor(ExecutorContext &context, std::shared_ptr<const OrderByOperator> plan,
                                 std::shared_ptr<Executor> child)
    : Executor(context, {std::move(child)}), plan_(std::move(plan)) {}

void OrderByExecutor::Init() {
  HUADB_TRACE("初始化", "Operator", plan_->OutputColumns().ToString());
  children_[0]->Init();
  records_.clear();
  next_record_ = 0;
  materialized_ = false;
}

std::shared_ptr<Record> OrderByExecutor::Next() {
  HUADB_TRACE("请求一行", "Next()", "");
  sql_trace::Nest trace_depth;
  if (!materialized_) {
    while (auto record = children_[0]->Next()) {
      records_.push_back(std::move(record));
    }
    std::stable_sort(records_.begin(), records_.end(), [this](const auto &lhs, const auto &rhs) {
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
    if (sql_trace::Stream().is_open()) {
      for (const auto &row : records_) {
        HUADB_TRACE("排序后", "有序缓冲区", row->ToString());
      }
    }
    materialized_ = true;
  }

  if (next_record_ >= records_.size()) {
    HUADB_TRACE("流结束", "", "nullptr");
    return nullptr;
  }
  auto result = records_[next_record_++];
  HUADB_TRACE("返回", "Record 或 nullptr", result->ToString());
  return result;
}

}  // namespace huadb
