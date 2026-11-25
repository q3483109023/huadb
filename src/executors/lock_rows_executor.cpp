#include "common/sql_trace.h"

#include "executors/lock_rows_executor.h"

#include "binder/statements/select_statement.h"
#include "common/exceptions.h"

namespace huadb {

LockRowsExecutor::LockRowsExecutor(ExecutorContext &context, std::shared_ptr<const LockRowsOperator> plan,
                                   std::shared_ptr<Executor> child)
    : Executor(context, {std::move(child)}), plan_(std::move(plan)) {}

void LockRowsExecutor::Init() {
  HUADB_TRACE("初始化", "Operator", plan_->OutputColumns().ToString());
  children_[0]->Init();
}

std::shared_ptr<Record> LockRowsExecutor::Next() {
  HUADB_TRACE("请求一行", "Next()", "");
  sql_trace::Nest trace_depth;
  auto record = children_[0]->Next();
  if (!record || plan_->GetLockType() == SelectLockType::NOLOCK) {
    HUADB_TRACE("返回", "Record 或 nullptr", record ? record->ToString() : "nullptr");
    return record;
  }

  const bool update_lock = plan_->GetLockType() == SelectLockType::UPDATE;
  const LockType table_lock = update_lock ? LockType::IX : LockType::IS;
  const LockType row_lock = update_lock ? LockType::X : LockType::S;
  if (!context_.GetLockManager().LockTable(context_.GetXid(), table_lock, plan_->GetOid())) {
    throw DbException("Cannot acquire table lock");
  }
  if (!context_.GetLockManager().LockRow(context_.GetXid(), row_lock, plan_->GetOid(), record->GetRid())) {
    throw DbException("Cannot acquire row lock");
  }
  HUADB_TRACE("行锁已授予", record->ToString(), update_lock ? "X" : "S");
  return record;
}

}  // namespace huadb
