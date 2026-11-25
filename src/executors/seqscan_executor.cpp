#include "common/sql_trace.h"

#include "executors/seqscan_executor.h"

#include "common/exceptions.h"

namespace huadb {

SeqScanExecutor::SeqScanExecutor(ExecutorContext &context, std::shared_ptr<const SeqScanOperator> plan)
    : Executor(context, {}), plan_(std::move(plan)) {}

void SeqScanExecutor::Init() {
  HUADB_TRACE("初始化", "Operator", plan_->OutputColumns().ToString());
  auto table = context_.GetCatalog().GetTable(plan_->GetTableOid());

  // Shared table intention for a read; exclusive intention for a modifying scan.
  const LockType table_lock = context_.IsModificationSql() ? LockType::IX : LockType::IS;
  if (!context_.GetLockManager().LockTable(context_.GetXid(), table_lock, plan_->GetTableOid())) {
    throw DbException("Cannot acquire table lock");
  }

  if (context_.GetIsolationLevel() == IsolationLevel::READ_COMMITTED) {
    active_xids_ = context_.GetTransactionManager().GetActiveTransactions();
  } else {
    active_xids_ = context_.GetTransactionManager().GetSnapshot(context_.GetXid());
  }
  scan_ = std::make_unique<TableScan>(context_.GetBufferPool(), table, Rid{table->GetFirstPageId(), 0});
}

std::shared_ptr<Record> SeqScanExecutor::Next() {
  HUADB_TRACE("请求一行", "Next()", "");
  sql_trace::Nest trace_depth;
  auto result = scan_->GetNextRecord(context_.GetXid(), context_.GetIsolationLevel(), context_.GetCid(), active_xids_);
  HUADB_TRACE("返回", "Record 或 nullptr", result ? result->ToString() : "nullptr");
  return result;
}

}  // namespace huadb
