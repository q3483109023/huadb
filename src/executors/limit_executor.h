#pragma once

#include "executors/executor.h"
#include "operators/limit_operator.h"

namespace huadb {

class LimitExecutor : public Executor {
 public:
  LimitExecutor(ExecutorContext &context, std::shared_ptr<const LimitOperator> plan, std::shared_ptr<Executor> child);
  void Init() override;
  std::shared_ptr<Record> Next() override;

 private:
  std::shared_ptr<const LimitOperator> plan_;
  uint32_t offset_remaining_ = 0;
  uint32_t returned_count_ = 0;
};

}  // namespace huadb
