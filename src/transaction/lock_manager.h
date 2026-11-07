#pragma once

#include <map>
#include <tuple>
#include <unordered_map>

#include "common/types.h"

namespace huadb {

enum class LockType {
  IS,   // 意向共享锁
  IX,   // 意向互斥锁
  S,    // 共享锁
  SIX,  // 共享意向互斥锁
  X,    // 互斥锁
};

enum class LockGranularity { TABLE, ROW };
enum class DeadlockType { NONE, WAIT_DIE, WOUND_WAIT, DETECTION };

class LockManager {
 public:
  bool LockTable(xid_t xid, LockType lock_type, oid_t oid);
  bool LockRow(xid_t xid, LockType lock_type, oid_t oid, Rid rid);
  void ReleaseLocks(xid_t xid);
  void SetDeadLockType(DeadlockType deadlock_type);

 private:
  bool Compatible(LockType type_a, LockType type_b) const;
  LockType Upgrade(LockType self, LockType other) const;

  DeadlockType deadlock_type_ = DeadlockType::NONE;
  std::unordered_map<oid_t, std::unordered_map<xid_t, LockType>> table_locks_;
  std::map<std::tuple<oid_t, pageid_t, slotid_t>, std::unordered_map<xid_t, LockType>> row_locks_;
};

}  // namespace huadb
