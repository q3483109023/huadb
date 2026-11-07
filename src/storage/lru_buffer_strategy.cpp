#include "storage/lru_buffer_strategy.h"

#include "common/exceptions.h"

namespace huadb {

void LRUBufferStrategy::Access(size_t frame_no) {
  auto it = positions_.find(frame_no);
  if (it != positions_.end()) {
    recency_.erase(it->second);
    positions_.erase(it);
  }
  recency_.push_front(frame_no);
  positions_[frame_no] = recency_.begin();
}

size_t LRUBufferStrategy::Evict() {
  if (recency_.empty()) {
    throw DbException("Cannot evict from an empty LRU buffer strategy");
  }
  const size_t victim = recency_.back();
  recency_.pop_back();
  positions_.erase(victim);
  return victim;
}

}  // namespace huadb
