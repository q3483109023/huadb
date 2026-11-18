#pragma once

#include <vector>
#include "storage/buffer_strategy.h"
#include "common/exceptions.h"

namespace huadb {
// Second-chance CLOCK: Access sets a reference bit; the hand clears referenced
// frames until it reaches an unreferenced victim, then advances past it.
class ClockBufferStrategy : public BufferStrategy {
 public:
  void Access(size_t frame) override {
    if (frame >= referenced_.size()) referenced_.resize(frame + 1, false);
    referenced_[frame] = true;
  }
  size_t Evict() override {
    if (referenced_.empty()) throw DbException("Cannot evict from empty CLOCK");
    while (referenced_[hand_]) {
      referenced_[hand_] = false;
      hand_ = (hand_ + 1) % referenced_.size();
    }
    const auto victim = hand_;
    hand_ = (hand_ + 1) % referenced_.size();
    return victim;
  }
 private:
  std::vector<bool> referenced_;
  size_t hand_ = 0;
};
}  // namespace huadb
