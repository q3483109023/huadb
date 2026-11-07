#include "executors/seqscan_executor.h"

#include "common/exceptions.h"

namespace huadb {

SeqScanExecutor::SeqScanExecutor(ExecutorContext &context, std::shared_ptr<const SeqScanOperator> plan)
    : Executor(context, {}), plan_(std::move(plan)) {}

void SeqScanExecutor::Init() {
  auto table = context_.GetCatalog().GetTable(plan_->GetTableOid());
  scan_ = std::make_unique<TableScan>(context_.GetBufferPool(), table, Rid{table->GetFirstPageId(), 0});

  if (context_.GetIsolationLevel() == IsolationLevel::READ_COMMITTED) {
    // Freeze the set of active transactions at statement start.
    active_xids_ = context_.GetTransactionManager().GetActiveTransactions();
  } else {
    // REPEATABLE READ and SERIALIZABLE share the transaction-start snapshot.
    active_xids_ = context_.GetTransactionManager().GetSnapshot(context_.GetXid());
  }

  if (context_.GetIsolationLevel() == IsolationLevel::SERIALIZABLE &&
      !context_.GetLockManager().LockTable(context_.GetXid(), LockType::IS, plan_->GetTableOid())) {
    throw DbException("Cannot acquire intention-shared table lock for SELECT");
  }
}

std::shared_ptr<Record> SeqScanExecutor::Next() {
  return scan_->GetNextRecord(context_.GetXid(), context_.GetIsolationLevel(), context_.GetCid(), active_xids_);
}

}  // namespace huadb
