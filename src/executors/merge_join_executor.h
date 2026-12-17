#pragma once

#include <vector>

#include "executors/join_support.h"
#include "operators/merge_join_operator.h"

namespace huadb {

class MergeJoinExecutor : public Executor {
 public:
  MergeJoinExecutor(ExecutorContext &context, std::shared_ptr<const MergeJoinOperator> plan,
                    std::shared_ptr<Executor> left, std::shared_ptr<Executor> right);
  void Init() override;
  std::shared_ptr<Record> Next() override;

 private:
  std::shared_ptr<const MergeJoinOperator> plan_;
  std::shared_ptr<Record> left_, right_;
  std::vector<std::shared_ptr<Record>> group_;
  std::optional<JoinKey> group_key_;
  size_t match_pos_ = 0;
  bool started_ = false;
};

}  // namespace huadb
