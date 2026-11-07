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
  // Front is the most recently used frame; back is the eviction candidate.
  std::list<size_t> recency_;
  std::unordered_map<size_t, std::list<size_t>::iterator> positions_;
};

}  // namespace huadb
