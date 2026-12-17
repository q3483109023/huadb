#pragma once
#include <map>
#include "executors/join_support.h"
#include "operators/hash_join_operator.h"

namespace huadb {
// Query-local ordered index: key -> private row-file offsets. Build from
// statement-visible rows; no persistent B+ tree or base-table RID claim.
class IndexedNestedLoopJoinExecutor : public Executor {
 public:
  IndexedNestedLoopJoinExecutor(ExecutorContext &ctx, std::shared_ptr<const HashJoinOperator> plan,
                                std::shared_ptr<Executor> left, std::shared_ptr<Executor> right)
      : Executor(ctx, {std::move(left), std::move(right)}), plan_(std::move(plan)), index_(IndexLess{&ctx}) {}
  void Init() override {
    index_.clear(); current_.reset(); file_.reset();
    it_ = end_ = index_.end();
    children_[0]->Init(); children_[1]->Init();
    ++context_.join_metrics.inner_scans;
    file_ = std::make_unique<JoinTempFile>(context_);
    size_t work = 0;
    while (auto r = children_[1]->Next()) {
      auto k = NormalizeJoinKey(plan_->right_key_->Evaluate(r));
      if (!k) continue;
      work += KeyWorkBytes(*k) + sizeof(long) + 4 * sizeof(void *);
      context_.CheckWork(work);
      index_.emplace(std::move(*k), file_->Append(*r));
      ++context_.join_metrics.build_rows;
    }
    file_->FinishWrites();
  }
  std::shared_ptr<Record> Next() override {
    while (true) {
      if (it_ != end_) {
        auto r = file_->Read((it_++)->second, plan_->GetChildren()[1]->OutputColumns());
        ++context_.join_metrics.matches;
        return JoinRecords(*current_, *r);
      }
      current_ = children_[0]->Next();
      if (!current_) return nullptr;
      auto k = NormalizeJoinKey(plan_->left_key_->Evaluate(current_));
      if (!k) continue;
      ++context_.join_metrics.probes;
      const auto range = index_.equal_range(*k);
      it_ = range.first; end_ = range.second;
    }
  }
 private:
  std::shared_ptr<const HashJoinOperator> plan_;
  struct IndexLess {
    ExecutorContext *context;
    bool operator()(const JoinKey &a, const JoinKey &b) const {
      ++context->join_metrics.index_key_comparisons;
      return a < b;
    }
  };
  using Index = std::multimap<JoinKey, long, IndexLess>;
  Index index_;
  Index::const_iterator it_, end_;
  std::unique_ptr<JoinTempFile> file_;
  std::shared_ptr<Record> current_;
};
}  // namespace huadb
