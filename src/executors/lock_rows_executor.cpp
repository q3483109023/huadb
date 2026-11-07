#include "executors/lock_rows_executor.h"

#include "common/exceptions.h"

namespace huadb {

LockRowsExecutor::LockRowsExecutor(ExecutorContext &context, std::shared_ptr<const LockRowsOperator> plan,
                                   std::shared_ptr<Executor> child)
    : Executor(context, {std::move(child)}), plan_(std::move(plan)) {}

void LockRowsExecutor::Init() {
  if (context_.GetIsolationLevel() == IsolationLevel::SERIALIZABLE) {
    const bool for_update = plan_->GetLockType() == SelectLockType::UPDATE;
    const LockType table_lock = for_update ? LockType::IX : LockType::IS;
    if (!context_.GetLockManager().LockTable(context_.GetXid(), table_lock, plan_->GetOid())) {
      throw DbException("Cannot acquire intention lock for SELECT FOR SHARE/UPDATE");
    }
  }
  children_[0]->Init();
}

std::shared_ptr<Record> LockRowsExecutor::Next() {
  auto record = children_[0]->Next();
  if (!record) {
    return nullptr;
  }
  if (context_.GetIsolationLevel() == IsolationLevel::SERIALIZABLE) {
    const bool for_update = plan_->GetLockType() == SelectLockType::UPDATE;
    const LockType row_lock = for_update ? LockType::X : LockType::S;
    if (!context_.GetLockManager().LockRow(context_.GetXid(), row_lock, plan_->GetOid(), record->GetRid())) {
      throw DbException("Cannot acquire row lock for SELECT FOR SHARE/UPDATE");
    }
  }
  return record;
}

}  // namespace huadb
