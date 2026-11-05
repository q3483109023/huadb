#pragma once
// 标记「这个头文件本身，最多只被展开一次」,放在.h/.hpp文件中

#include "storage/buffer_strategy.h"
#include<list>
#include<unordered_map>
namespace huadb {

class LRUBufferStrategy : public BufferStrategy {
 public:
  void Access(size_t frame_no) override;
  size_t Evict() override;

 private:
 std::list<size_t> lru_list_;

 std::unordered_map<size_t,std::list<size_t>::itertor> frame_position_;
};

}  // namespace huadb
