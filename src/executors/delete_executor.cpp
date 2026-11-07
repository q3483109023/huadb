#include "executors/delete_executor.h"

#include "common/exceptions.h"

namespace huadb {

DeleteExecutor::DeleteExecutor(ExecutorContext &context, std::shared_ptr<const DeleteOperator> plan,
                               std::shared_ptr<Executor> child)
    : Executor(context, {std::move(child)}), plan_(std::move(plan)) {
  table_ = context_.GetCatalog().GetTable(plan_->GetTableOid());
}

void DeleteExecutor::Init() { children_[0]->Init(); }

std::shared_ptr<Record> DeleteExecutor::Next() {
  if (finished_) {
    return nullptr;
  }
  uint32_t count = 0;
  while (auto record = children_[0]->Next()) {
    if (context_.GetIsolationLevel() == IsolationLevel::SERIALIZABLE) {
      auto &lock_manager = context_.GetLockManager();
      if (!lock_manager.LockTable(context_.GetXid(), LockType::IX, table_->GetOid()) ||
          !lock_manager.LockRow(context_.GetXid(), LockType::X, table_->GetOid(), record->GetRid())) {
        throw DbException("Cannot acquire lock for DELETE");
      }
    }
    table_->DeleteRecord(record->GetRid(), context_.GetXid(), true);
    ++count;
  }
  finished_ = true;
  return std::make_shared<Record>(std::vector{Value(count)});
}

}  // namespace huadb
