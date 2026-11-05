#pragma once
// 标记「这个头文件本身，最多只被展开一次」,放在.h/.hpp文件中

#include "storage/buffer_strategy.h"

namespace huadb {

class LRUBufferStrategy : public BufferStrategy {
 public:
  void Access(size_t frame_no) override;
  size_t Evict() override;
};

}  // namespace huadb
