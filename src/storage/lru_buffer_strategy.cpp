#include "storage/lru_buffer_strategy.h"

namespace huadb {

void LRUBufferStrategy::Access(size_t frame_no) {
  // 已存在则先从旧位置移除，再插入链表头部，表示最近刚被访问。
  auto position = position_.find(frame_no);
  if (position != position_.end()) {
    list_.erase(position->second);
    position_.erase(position);
  }

  list_.push_front(frame_no);
  position_[frame_no] = list_.begin();
}

size_t LRUBufferStrategy::Evict() {
  // BufferPool 仅在缓存已满时调用 Evict；正常情况下链表不可能为空。
  if (list_.empty()) {
    return 0;
  }

  const size_t victim = list_.back();
  list_.pop_back();
  position_.erase(victim);
  return victim;
}

}  // namespace huadb
