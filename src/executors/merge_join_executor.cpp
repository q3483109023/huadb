#include "executors/merge_join_executor.h"

#include "common/exceptions.h"
#include "common/type_util.h"

namespace huadb {
namespace {

int CompareKeys(const Value &left, const Value &right) {
  if (left.IsNull()) {
    return right.IsNull() ? 0 : 1;
  }
  if (right.IsNull()) {
    return -1;
  }
  const Type left_type = left.GetType();
  const Type right_type = right.GetType();
  if (left_type != right_type && !(TypeUtil::IsString(left_type) && TypeUtil::IsString(right_type))) {
    throw DbException("Merge join keys have incompatible types");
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
      throw DbException("Unsupported merge join key type");
  }
}

bool KeysEqual(const Value &left, const Value &right) {
  return !left.IsNull() && !right.IsNull() && CompareKeys(left, right) == 0;
}

}  // namespace

MergeJoinExecutor::MergeJoinExecutor(ExecutorContext &context, std::shared_ptr<const MergeJoinOperator> plan,
                                     std::shared_ptr<Executor> left, std::shared_ptr<Executor> right)
    : Executor(context, {std::move(left), std::move(right)}), plan_(std::move(plan)) {}

void MergeJoinExecutor::Init() {
  children_[0]->Init();
  children_[1]->Init();
  left_record_.reset();
  right_record_.reset();
  left_group_.clear();
  right_group_.clear();
  left_group_index_ = 0;
  right_group_index_ = 0;
  initialized_ = false;
  if (plan_->join_type_ != JoinType::INNER) {
    throw DbException("Basic MergeJoin supports INNER JOIN only");
  }
}

std::shared_ptr<Record> MergeJoinExecutor::Next() {
  if (!initialized_) {
    left_record_ = children_[0]->Next();
    right_record_ = children_[1]->Next();
    initialized_ = true;
  }

  while (true) {
    // Emit the Cartesian product of the current equal-key groups before advancing.
    if (left_group_index_ < left_group_.size()) {
      auto joined = std::make_shared<Record>(*left_group_[left_group_index_]);
      joined->Append(*right_group_[right_group_index_]);
      ++right_group_index_;
      if (right_group_index_ >= right_group_.size()) {
        right_group_index_ = 0;
        ++left_group_index_;
      }
      return joined;
    }
    left_group_.clear();
    right_group_.clear();
    left_group_index_ = 0;
    right_group_index_ = 0;

    if (!left_record_ || !right_record_) {
      return nullptr;
    }

    const Value left_key = plan_->left_key_->Evaluate(left_record_);
    const Value right_key = plan_->right_key_->Evaluate(right_record_);

    // SQL equality joins never match NULL keys. Advance a NULL key independently.
    if (left_key.IsNull()) {
      left_record_ = children_[0]->Next();
      continue;
    }
    if (right_key.IsNull()) {
      right_record_ = children_[1]->Next();
      continue;
    }

    const int comparison = CompareKeys(left_key, right_key);
    if (comparison < 0) {
      left_record_ = children_[0]->Next();
      continue;
    }
    if (comparison > 0) {
      right_record_ = children_[1]->Next();
      continue;
    }

    // Capture all duplicates on both sides. This is required to return every
    // matching pair when either input contains repeated join-key values.
    while (left_record_) {
      const Value key = plan_->left_key_->Evaluate(left_record_);
      if (!KeysEqual(left_key, key)) {
        break;
      }
      left_group_.push_back(left_record_);
      left_record_ = children_[0]->Next();
    }
    while (right_record_) {
      const Value key = plan_->right_key_->Evaluate(right_record_);
      if (!KeysEqual(right_key, key)) {
        break;
      }
      right_group_.push_back(right_record_);
      right_record_ = children_[1]->Next();
    }
    // Equal current keys guarantee non-empty groups on both sides.
  }
}

}  // namespace huadb
