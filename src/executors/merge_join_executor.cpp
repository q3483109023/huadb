#include "common/sql_trace.h"

#include "executors/merge_join_executor.h"

namespace huadb {

MergeJoinExecutor::MergeJoinExecutor(ExecutorContext &context, std::shared_ptr<const MergeJoinOperator> plan,
                                     std::shared_ptr<Executor> left, std::shared_ptr<Executor> right)
    : Executor(context, {std::move(left), std::move(right)}), plan_(std::move(plan)) {}

void MergeJoinExecutor::Init() {
  HUADB_TRACE("初始化", "Operator", plan_->OutputColumns().ToString());
  children_[0]->Init();
  children_[1]->Init();
  results_.clear();
  next_result_ = 0;
  materialized_ = false;
}

std::shared_ptr<Record> MergeJoinExecutor::Next() {
  HUADB_TRACE("请求一行", "Next()", "");
  sql_trace::Nest trace_depth;
  if (!materialized_) {
    std::vector<std::shared_ptr<Record>> left_records;
    std::vector<std::shared_ptr<Record>> right_records;
    while (auto record = children_[0]->Next()) {
      left_records.push_back(std::move(record));
    }
    while (auto record = children_[1]->Next()) {
      right_records.push_back(std::move(record));
    }

    // Merge the two sorted streams. For a duplicate key, collect the complete
    // run on both sides and emit its Cartesian product (many-to-many matches).
    size_t left_pos = 0;
    size_t right_pos = 0;
    while (left_pos < left_records.size() && right_pos < right_records.size()) {
      const Value left_key = plan_->left_key_->Evaluate(left_records[left_pos]);
      const Value right_key = plan_->right_key_->Evaluate(right_records[right_pos]);
      if (left_key.IsNull()) {
        ++left_pos;
        continue;
      }
      if (right_key.IsNull()) {
        ++right_pos;
        continue;
      }
      if (left_key.Less(right_key)) {
        ++left_pos;
        continue;
      }
      if (right_key.Less(left_key)) {
        ++right_pos;
        continue;
      }

      const size_t left_begin = left_pos;
      const size_t right_begin = right_pos;
      while (left_pos < left_records.size()) {
        const Value key = plan_->left_key_->Evaluate(left_records[left_pos]);
        if (key.IsNull() || !key.Equal(left_key)) {
          break;
        }
        ++left_pos;
      }
      while (right_pos < right_records.size()) {
        const Value key = plan_->right_key_->Evaluate(right_records[right_pos]);
        if (key.IsNull() || !key.Equal(right_key)) {
          break;
        }
        ++right_pos;
      }

      for (size_t i = left_begin; i < left_pos; ++i) {
        for (size_t j = right_begin; j < right_pos; ++j) {
          auto joined = std::make_shared<Record>(*left_records[i]);
          joined->Append(*right_records[j]);
          results_.push_back(std::move(joined));
        }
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
