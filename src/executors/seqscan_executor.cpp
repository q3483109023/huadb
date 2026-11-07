#include "executors/seqscan_executor.h"

#include "common/exceptions.h"

namespace huadb {

SeqScanExecutor::SeqScanExecutor(ExecutorContext &context, std::shared_ptr<const SeqScanOperator> plan)
    : Executor(context, {}), plan_(std::move(plan)) {}

void SeqScanExecutor::Init() {
  auto table = context_.GetCatalog().GetTable(plan_->GetTableOid());
  scan_ = std::make_unique<TableScan>(context_.GetBufferPool(), table, Rid{table->GetFirstPageId(), 0});

  auto &transaction_manager = context_.GetTransactionManager();
  const auto xid = context_.GetXid();
  switch (context_.GetIsolationLevel()) {
    case IsolationLevel::READ_COMMITTED:
      // One active-transaction set and high-water mark per statement.
      active_xids_ = transaction_manager.GetActiveTransactions();
      snapshot_max_ = transaction_manager.GetNextXid();
      break;
    case IsolationLevel::REPEATABLE_READ:
    case IsolationLevel::SERIALIZABLE:
      // The transaction-start snapshot is stable for the whole transaction.
      active_xids_ = transaction_manager.GetSnapshot(xid);
      snapshot_max_ = xid + 1;
      break;
  }

  // Serializable reads hold an intention-shared table lock until transaction
  // completion. DML upgrades it to IX; SELECT FOR UPDATE upgrades it to IX.
  if (context_.GetIsolationLevel() == IsolationLevel::SERIALIZABLE &&
      !context_.GetLockManager().LockTable(xid, LockType::IS, table->GetOid())) {
    throw DbException("Cannot acquire intention-shared table lock for scan");
  }
}

std::shared_ptr<Record> SeqScanExecutor::Next() {
  return scan_->GetNextRecord(context_.GetXid(), context_.GetIsolationLevel(), context_.GetCid(), active_xids_,
                              snapshot_max_);
}

}  // namespace huadb
