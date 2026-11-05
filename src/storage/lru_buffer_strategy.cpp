#include "storage/lru_buffer_strategy.h"

#include <cassert>

namespace huadb {

void LRUBufferStrategy::Access(size_t frame_no) {
  // 缓存页面访问

  // 查找该 frame 是否已经在 LRU 链表中
  auto iter = frame_positions_.find(frame_no);

  // 如果已经存在，先从原位置删除
  if (iter != frame_positions_.end()) {
    lru_list_.erase(iter->second);
  }

  // 将当前访问的 frame 放到链表头部
  // 链表头部表示最近访问
  lru_list_.push_front(frame_no);

  // 更新 frame 对应的链表迭代器
  frame_positions_[frame_no] = lru_list_.begin();
}

size_t LRUBufferStrategy::Evict() {
  // 缓存页面淘汰，返回淘汰的页面在 buffer pool 中的下标

  // 缓存替换时，链表中必须存在 frame
  assert(!lru_list_.empty());

  // 链表尾部是最近最少使用的 frame
  size_t victim = lru_list_.back();

  // 从链表和映射表中删除该 frame
  lru_list_.pop_back();
  frame_positions_.erase(victim);

  return victim;
}

}  // namespace huadb