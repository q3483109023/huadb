#include "executors/lock_rows_executor.h"

#include "common/exceptions.h"

namespace huadb {

LockRowsExecutor::LockRowsExecutor(ExecutorContext &context, std::shared_ptr<const LockRowsOperator> plan,
                                   std::shared_ptr<Executor> child)
    : Executor(context, {std::move(child)}), plan_(std::move(plan)) {}

void LockRowsExecutor::Init() { children_[0]->Init(); }

std::shared_ptr<Record> LockRowsExecutor::Next() {
  auto record = children_[0]->Next();
  if (record == nullptr || plan_->GetLockType() == SelectLockType::NOLOCK) {
    return record;
  }

  const auto xid = context_.GetXid();
  const auto oid = plan_->GetOid();
  auto &lock_manager = context_.GetLockManager();
  LockType table_lock;
  LockType row_lock;
  if (plan_->GetLockType() == SelectLockType::SHARE) {
    table_lock = LockType::IS;
    row_lock = LockType::S;
  } else if (plan_->GetLockType() == SelectLockType::UPDATE) {
    table_lock = LockType::IX;
    row_lock = LockType::X;
  } else {
    throw DbException("Unknown row lock type");
  }

  if (!lock_manager.LockTable(xid, table_lock, oid) || !lock_manager.LockRow(xid, row_lock, oid, record->GetRid())) {
    throw DbException("Cannot acquire row lock");
  }
  return record;
}

}  // namespace huadb
