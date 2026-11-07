#include "storage/lru_buffer_strategy.h"

#include "common/exceptions.h"

namespace huadb {

void LRUBufferStrategy::Access(size_t frame_no) {
  auto it = positions_.find(frame_no);
  if (it != positions_.end()) {
    lru_.erase(it->second);
  }
  lru_.push_back(frame_no);
  positions_[frame_no] = std::prev(lru_.end());
}

size_t LRUBufferStrategy::Evict() {
  if (lru_.empty()) {
    throw DbException("LRU buffer strategy has no frame to evict");
  }
  // Keep the victim in the list. BufferPool calls Access(victim) immediately
  // after flushing it, which moves that frame to the MRU end.
  return lru_.front();
}

}  // namespace huadb
