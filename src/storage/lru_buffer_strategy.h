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
  // list front is least-recently-used; list back is most-recently-used.
  std::list<size_t> lru_;
  std::unordered_map<size_t, std::list<size_t>::iterator> positions_;
};

}  // namespace huadb
