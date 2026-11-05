#include "storage/lru_buffer_strategy.h"
#include<cassert>

namespace huadb {

void LRUBufferStrategy::Access(size_t frame_no) {
  // 缓存页面访问
  // LAB 1 BEGIN
 //查找该帧编号是否在LRU量表当中
 auto iter = frame_position_.find(frame_no);
 //如果已经存在，先从原位置删除
 if(iter!=frame_position_.end()){
    lru_list_.erase(iter->second);
 }
 //将当前访问的frame放到列表的头部
 //链表头部表示最近访问
 lru_list_.push_front(frame_no);
 //更新frame对应的链表迭代器
 frame_position_[frame_no]=lru_list_.begin();
  return;
};

size_t LRUBufferStrategy::Evict() {
  // 缓存页面淘汰，返回淘汰的页面在 buffer pool 中的下标
  // LAB 1 BEGIN
  //删除的时候必须存在帧
  assert(!lru_list_.empty());
  //链表尾部是最近最少用的
  size_t victim =lru_list_.back();

  lru_list_.pop_back();
  frame_position_.erase(victim);
  return victim;
}

}  // namespace huadb
