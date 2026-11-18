#include "storage/lru_buffer_strategy.h"

namespace huadb {

void LRUBufferStrategy::Access(size_t frame_no) {
  auto it = positions_.find(frame_no);
  if (it != positions_.end()) {
    lru_.erase(it->second);
    positions_.erase(it);
  }
  lru_.push_front(frame_no);
  positions_[frame_no] = lru_.begin();
}

size_t LRUBufferStrategy::Evict() {
  if (lru_.empty()) {
    return 0;
  }
  const size_t victim = lru_.back();
  lru_.pop_back();
  positions_.erase(victim);
  return victim;
}

}  // namespace huadb
