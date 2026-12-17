#pragma once
#include "executors/join_support.h"
#include "operators/nested_loop_join_operator.h"

namespace huadb {
// Group base-scan outer records by RID page into B-2 pages; pack derived rows
// into logical pages. Record copies, not physical buffer-frame pinning.
class BlockNestedLoopJoinExecutor : public Executor {
 public:
  BlockNestedLoopJoinExecutor(ExecutorContext &ctx, std::shared_ptr<const NestedLoopJoinOperator> plan,
                              std::shared_ptr<Executor> left, std::shared_ptr<Executor> right)
      : Executor(ctx, {std::move(left), std::move(right)}), plan_(std::move(plan)) {}
  void Init() override {
    children_[0]->Init(); block_.clear(); pending_.reset(); right_.reset(); index_ = 0; outer_done_ = false;
  }
  std::shared_ptr<Record> Next() override {
    while (true) {
      if (block_.empty()) {
        if (!LoadBlock()) return nullptr;
        children_[1]->Init(); ++context_.join_metrics.inner_scans;
        right_ = children_[1]->Next(); index_ = 0;
      }
      if (!right_) { block_.clear(); continue; }
      if (index_ == block_.size()) {
        right_ = children_[1]->Next(); index_ = 0; continue;
      }
      const auto &left = block_[index_++];
      ++context_.join_metrics.comparisons;
      auto p = plan_->join_condition_->EvaluateJoin(left, right_);
      if (!p.IsNull() && p.GetType() == Type::BOOL && p.GetValue<bool>()) {
        ++context_.join_metrics.matches;
        return JoinRecords(*left, *right_);
      }
    }
  }
 private:
  bool LoadBlock() {
    const size_t pages = context_.join_block_pages - 2;
    size_t used_pages = 0, page_bytes = 0, work = 0;
    pageid_t last_page = NULL_PAGE_ID;
    const bool base_scan = plan_->GetChildren()[0]->GetType() == OperatorType::SEQSCAN;
    while (true) {
      if (!pending_ && !outer_done_) {
        pending_ = children_[0]->Next();
        if (!pending_) outer_done_ = true;
      }
      if (!pending_) break;
      const size_t bytes = static_cast<size_t>(pending_->GetSize()) + sizeof(Slot);
      if (bytes > DB_PAGE_SIZE - PAGE_HEADER_SIZE)
        throw DbException("Block join outer row exceeds one logical page");
      const bool new_page = !used_pages || (base_scan ? pending_->GetRid().page_id_ != last_page :
          page_bytes + bytes > DB_PAGE_SIZE - PAGE_HEADER_SIZE);
      if (new_page && used_pages == pages) break;
      const auto charge = RecordWorkBytes(*pending_);
      if (!block_.empty() && work + charge > context_.work_mem_pages * DB_PAGE_SIZE) break;
      context_.CheckWork(work + charge); work += charge;
      if (new_page) { ++used_pages; page_bytes = 0; }
      page_bytes += bytes;
      last_page = pending_->GetRid().page_id_;
      block_.push_back(std::move(pending_));
    }
    if (!block_.empty()) ++context_.join_metrics.blocks;
    return !block_.empty();
  }
  std::shared_ptr<const NestedLoopJoinOperator> plan_;
  std::vector<std::shared_ptr<Record>> block_;
  std::shared_ptr<Record> pending_, right_;
  size_t index_ = 0;
  bool outer_done_ = false;
};
}  // namespace huadb
