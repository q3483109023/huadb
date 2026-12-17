#pragma once

#include <optional>
#include <unordered_map>
#include <variant>
#include <vector>

#include "executors/executor.h"
#include "operators/hash_join_operator.h"

namespace huadb {

class HashJoinExecutor : public Executor {
 public:
  HashJoinExecutor(ExecutorContext &context, std::shared_ptr<const HashJoinOperator> plan,
                   std::shared_ptr<Executor> left, std::shared_ptr<Executor> right);
  void Init() override;
  std::shared_ptr<Record> Next() override;

 private:
  // INT/DOUBLE compare numerically; CHAR/VARCHAR compare as strings, as in Comparison.
  using Key = std::variant<double, std::string>;
  using Bucket = std::vector<std::shared_ptr<Record>>;
  static std::optional<Key> MakeKey(const Value &value);
  std::shared_ptr<const HashJoinOperator> plan_;
  struct CountHash {
    ExecutorContext *context;
    size_t operator()(const Key &key) const {
      ++context->join_metrics.hash_calls;
      return std::hash<Key>{}(key);
    }
  };
  struct CountEqual {
    ExecutorContext *context;
    bool operator()(const Key &a, const Key &b) const {
      ++context->join_metrics.hash_key_comparisons;
      return a == b;
    }
  };
  std::unordered_map<Key, Bucket, CountHash, CountEqual> buckets_;
  std::shared_ptr<Record> current_left_;
  const Bucket *matches_ = nullptr;
  size_t match_pos_ = 0;
};

}  // namespace huadb
