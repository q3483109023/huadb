#pragma once

#include <unordered_set>

#include "executors/executor.h"
#include "operators/seqscan_operator.h"

namespace huadb {

class SeqScanExecutor : public Executor {
 public:
  SeqScanExecutor(ExecutorContext &context, std::shared_ptr<const SeqScanOperator> plan);

  void Init() override;
  std::shared_ptr<Record> Next() override;

 private:
  std::shared_ptr<const SeqScanOperator> plan_;
  std::unique_ptr<TableScan> scan_;
  std::unordered_set<xid_t> active_xids_;
  xid_t snapshot_max_ = NULL_XID;
};

}  // namespace huadb
