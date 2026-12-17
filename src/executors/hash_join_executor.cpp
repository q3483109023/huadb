#include "executors/hash_join_executor.h"

#include <cmath>
#include "executors/join_support.h"

#include "common/exceptions.h"

namespace huadb {

HashJoinExecutor::HashJoinExecutor(ExecutorContext &context, std::shared_ptr<const HashJoinOperator> plan,
                                   std::shared_ptr<Executor> left, std::shared_ptr<Executor> right)
    : Executor(context, {std::move(left), std::move(right)}), plan_(std::move(plan)),
      buckets_(0, CountHash{&context}, CountEqual{&context}) {}

std::optional<HashJoinExecutor::Key> HashJoinExecutor::MakeKey(const Value &value) {
  if (value.IsNull()) return std::nullopt;
  switch (value.GetType()) {
    case Type::INT: return Key{static_cast<double>(value.GetValue<int32_t>())};
    case Type::DOUBLE: {
      const double number = value.GetValue<double>();
      if (std::isnan(number)) return std::nullopt;  // NaN does not equal any key.
      return Key{number};
    }
    case Type::CHAR:
    case Type::VARCHAR: return Key{value.GetValue<std::string>()};
    default: throw DbException("Unsupported hash join key type");
  }
}

void HashJoinExecutor::Init() {
  if (plan_->join_type_ != JoinType::INNER) throw DbException("HashJoin supports INNER JOIN only");
  matches_ = nullptr;
  current_left_.reset();
  match_pos_ = 0;
  buckets_.clear();
  children_[0]->Init();
  children_[1]->Init();
  ++context_.join_metrics.inner_scans;
  size_t work = 0;
  while (auto record = children_[1]->Next()) {
    auto key = MakeKey(plan_->right_key_->Evaluate(record));
    if (key) {
      work += RecordWorkBytes(*record) + KeyWorkBytes(*key) + 4 * sizeof(void *);
      context_.CheckWork(work);
      buckets_[*key].push_back(std::move(record));
      ++context_.join_metrics.build_rows;
    }
  }
}

std::shared_ptr<Record> HashJoinExecutor::Next() {
  // Probe the left input lazily. The build table is immutable until the next Init.
  while (true) {
    if (matches_ && match_pos_ < matches_->size()) {
      ++context_.join_metrics.matches;
      return JoinRecords(*current_left_, *(*matches_)[match_pos_++]);
    }
    matches_ = nullptr;
    match_pos_ = 0;
    current_left_ = children_[0]->Next();
    if (!current_left_) return nullptr;
    const auto key = MakeKey(plan_->left_key_->Evaluate(current_left_));
    if (!key) continue;
    ++context_.join_metrics.probes;
    const auto it = buckets_.find(*key);
    if (it != buckets_.end()) matches_ = &it->second;
  }
}

}  // namespace huadb
