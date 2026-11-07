#include "executors/insert_executor.h"

#include "common/exceptions.h"

namespace huadb {

InsertExecutor::InsertExecutor(ExecutorContext &context, std::shared_ptr<const InsertOperator> plan,
                               std::shared_ptr<Executor> child)
    : Executor(context, {std::move(child)}), plan_(std::move(plan)) {}

void InsertExecutor::Init() {
  children_[0]->Init();
  table_ = context_.GetCatalog().GetTable(plan_->GetTableOid());
  column_list_ = context_.GetCatalog().GetTableColumnList(plan_->GetTableOid());
  if (context_.GetIsolationLevel() == IsolationLevel::SERIALIZABLE &&
      !context_.GetLockManager().LockTable(context_.GetXid(), LockType::IX, plan_->GetTableOid())) {
    throw DbException("Cannot acquire table lock for INSERT");
  }
}

std::shared_ptr<Record> InsertExecutor::Next() {
  if (finished_) {
    return nullptr;
  }
  uint32_t count = 0;
  while (auto record = children_[0]->Next()) {
    std::vector<Value> values(column_list_.Length());
    const auto &insert_columns = plan_->GetInsertColumns().GetColumns();
    for (size_t i = 0; i < insert_columns.size(); i++) {
      const auto column_index = column_list_.GetColumnIndex(insert_columns[i].GetName());
      values[column_index] = record->GetValue(i);
    }
    auto table_record = std::make_shared<Record>(std::move(values));
    const auto rid = table_->InsertRecord(std::move(table_record), context_.GetXid(), context_.GetCid(), true);
    if (context_.GetIsolationLevel() == IsolationLevel::SERIALIZABLE &&
        !context_.GetLockManager().LockRow(context_.GetXid(), LockType::X, plan_->GetTableOid(), rid)) {
      throw DbException("Cannot acquire row lock for INSERT");
    }
    ++count;
  }
  finished_ = true;
  return std::make_shared<Record>(std::vector{Value(count)});
}

}  // namespace huadb
