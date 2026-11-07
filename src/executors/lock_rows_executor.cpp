#include "executors/lock_rows_executor.h"

#include "binder/statements/select_statement.h"
#include "common/exceptions.h"

namespace huadb {

LockRowsExecutor::LockRowsExecutor(ExecutorContext &context, std::shared_ptr<const LockRowsOperator> plan,
                                   std::shared_ptr<Executor> child)
    : Executor(context, {std::move(child)}), plan_(std::move(plan)) {}

void LockRowsExecutor::Init() { children_[0]->Init(); }

std::shared_ptr<Record> LockRowsExecutor::Next() {
  auto record = children_[0]->Next();
  if (!record || plan_->GetLockType() == SelectLockType::NOLOCK) {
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
  return record;
}

}  // namespace huadb
