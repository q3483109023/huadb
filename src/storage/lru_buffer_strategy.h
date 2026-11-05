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
  // 双向链表：头部是最近访问的 frame，尾部是最久未访问的 frame
  std::list<size_t> lru_list_;

  // frame 编号到链表迭代器的映射，方便快速更新访问顺序
  std::unordered_map<size_t, std::list<size_t>::iterator> frame_positions_;
};

}  // namespace huadb