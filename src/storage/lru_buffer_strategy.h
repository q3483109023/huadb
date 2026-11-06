#pragma once

#include <list>
#include <unordered_map>

#include "storage/buffer_strategy.h"

namespace huadb {

class LRUBufferStrategy : public BufferStrategy {
 public:
  void Access(size_t frame_no) override;
  size_t Evict() override;

 private:
  // list_ 前端为最近访问的帧，后端为最久未访问的帧。
  std::list<size_t> list_;
  // position_ 根据帧号 O(1) 定位其在 LRU 链表中的迭代器。
  std::unordered_map<size_t, std::list<size_t>::iterator> position_;
};

}  // namespace huadb
