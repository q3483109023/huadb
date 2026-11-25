#include "common/sql_trace.h"

#include "executors/nested_loop_join_executor.h"

namespace huadb {

NestedLoopJoinExecutor::NestedLoopJoinExecutor(ExecutorContext &context,
                                               std::shared_ptr<const NestedLoopJoinOperator> plan,
                                               std::shared_ptr<Executor> left, std::shared_ptr<Executor> right)
    : Executor(context, {std::move(left), std::move(right)}), plan_(std::move(plan)) {}

void NestedLoopJoinExecutor::Init() {
  HUADB_TRACE("初始化", "Operator", plan_->OutputColumns().ToString());
  children_[0]->Init();
  children_[1]->Init();
  results_.clear();
  next_result_ = 0;
  materialized_ = false;
}

std::shared_ptr<Record> NestedLoopJoinExecutor::Next() {
  HUADB_TRACE("请求一行", "Next()", "");
  sql_trace::Nest trace_depth;
  if (!materialized_) {
    std::vector<std::shared_ptr<Record>> left_records;
    while (auto record = children_[0]->Next()) {
      left_records.push_back(std::move(record));
    }

    for (const auto &left_record : left_records) {
      children_[1]->Init();
      while (auto right_record = children_[1]->Next()) {
        if (plan_->join_condition_) {
          const Value predicate = plan_->join_condition_->EvaluateJoin(left_record, right_record);
          HUADB_TRACE("连接判断", left_record->ToString() + " | " + right_record->ToString(), predicate.ToString());
          if (predicate.IsNull() || predicate.GetType() != Type::BOOL || !predicate.GetValue<bool>()) {
            continue;
          }
        }
        auto joined = std::make_shared<Record>(*left_record);
        joined->Append(*right_record);
        results_.push_back(std::move(joined));
      }
    }
    materialized_ = true;
  }

  if (next_result_ >= results_.size()) {
    HUADB_TRACE("流结束", "", "nullptr");
    return nullptr;
  }
  auto result = results_[next_result_++];
  HUADB_TRACE("返回", "Record 或 nullptr", result->ToString());
  return result;
}

}  // namespace huadb
