#include "executors/orderby_executor.h"

#include <algorithm>

#include "common/exceptions.h"
#include "common/type_util.h"

namespace huadb {
namespace {

int CompareValues(const Value &left, const Value &right) {
  if (left.IsNull()) {
    return right.IsNull() ? 0 : 1;
  }
  if (right.IsNull()) {
    return -1;
  }
  const Type left_type = left.GetType();
  const Type right_type = right.GetType();
  if (left_type != right_type && !(TypeUtil::IsString(left_type) && TypeUtil::IsString(right_type))) {
    throw DbException("ORDER BY values have incompatible types");
  }
  if (TypeUtil::IsString(left_type) && TypeUtil::IsString(right_type)) {
    const auto &a = left.GetValue<std::string>();
    const auto &b = right.GetValue<std::string>();
    return a < b ? -1 : (a > b ? 1 : 0);
  }
  switch (left_type) {
    case Type::BOOL: {
      const bool a = left.GetValue<bool>();
      const bool b = right.GetValue<bool>();
      return a == b ? 0 : (a ? 1 : -1);
    }
    case Type::INT: {
      const auto a = left.GetValue<int32_t>();
      const auto b = right.GetValue<int32_t>();
      return a < b ? -1 : (a > b ? 1 : 0);
    }
    case Type::UINT: {
      const auto a = left.GetValue<uint32_t>();
      const auto b = right.GetValue<uint32_t>();
      return a < b ? -1 : (a > b ? 1 : 0);
    }
    case Type::DOUBLE: {
      const auto a = left.GetValue<double>();
      const auto b = right.GetValue<double>();
      return a < b ? -1 : (a > b ? 1 : 0);
    }
    default:
      throw DbException("Unsupported value type in ORDER BY");
  }
}

int CompareForOrderBy(const Value &left, const Value &right, bool descending) {
  if (left.IsNull() || right.IsNull()) {
    if (left.IsNull() && right.IsNull()) {
      return 0;
    }
    // Match the usual SQL default: ASC puts NULL last, DESC puts NULL first.
    return left.IsNull() ? (descending ? -1 : 1) : (descending ? 1 : -1);
  }
  const int comparison = CompareValues(left, right);
  return descending ? -comparison : comparison;
}

}  // namespace

OrderByExecutor::OrderByExecutor(ExecutorContext &context, std::shared_ptr<const OrderByOperator> plan,
                                 std::shared_ptr<Executor> child)
    : Executor(context, {std::move(child)}), plan_(std::move(plan)) {}

void OrderByExecutor::Init() {
  children_[0]->Init();
  records_.clear();
  next_record_ = 0;
  sorted_ = false;
}

std::shared_ptr<Record> OrderByExecutor::Next() {
  if (!sorted_) {
    while (auto record = children_[0]->Next()) {
      records_.push_back(std::move(record));
    }

    const auto &order_bys = plan_->order_bys_;
    std::stable_sort(records_.begin(), records_.end(), [&order_bys](const auto &left, const auto &right) {
      for (const auto &[order_type, expression] : order_bys) {
        const bool descending = order_type == OrderByType::DESC;
        const Value left_value = expression->Evaluate(left);
        const Value right_value = expression->Evaluate(right);
        const int comparison = CompareForOrderBy(left_value, right_value, descending);
        if (comparison != 0) {
          return comparison < 0;
        }
      }
      return false;
    });
    sorted_ = true;
  }

  if (next_record_ >= records_.size()) {
    return nullptr;
  }
  return records_[next_record_++];
}

}  // namespace huadb
