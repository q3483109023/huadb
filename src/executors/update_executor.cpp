#include "executors/update_executor.h"

#include "common/exceptions.h"

namespace huadb {

UpdateExecutor::UpdateExecutor(ExecutorContext &context, std::shared_ptr<const UpdateOperator> plan,
                               std::shared_ptr<Executor> child)
    : Executor(context, {std::move(child)}), plan_(std::move(plan)) {}

void UpdateExecutor::Init() {
  children_[0]->Init();
  table_ = context_.GetCatalog().GetTable(plan_->GetTableOid());
}

std::shared_ptr<Record> UpdateExecutor::Next() {
  if (finished_) {
    return nullptr;
  }
  uint32_t count = 0;
  while (auto record = children_[0]->Next()) {
    std::vector<Value> values;
    for (const auto &expr : plan_->update_exprs_) {
      values.push_back(expr->Evaluate(record));
    }
    auto new_record = std::make_shared<Record>(std::move(values));

    if (context_.GetIsolationLevel() == IsolationLevel::SERIALIZABLE) {
      auto &lock_manager = context_.GetLockManager();
      if (!lock_manager.LockTable(context_.GetXid(), LockType::IX, table_->GetOid()) ||
          !lock_manager.LockRow(context_.GetXid(), LockType::X, table_->GetOid(), record->GetRid())) {
        throw DbException("Cannot acquire lock for UPDATE");
      }
    }
    table_->UpdateRecord(record->GetRid(), context_.GetXid(), context_.GetCid(), std::move(new_record), true);
    ++count;
  }
  finished_ = true;
  return std::make_shared<Record>(std::vector{Value(count)});
}

}  // namespace huadb
