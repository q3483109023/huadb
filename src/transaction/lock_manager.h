#pragma once

#include <vector>

#include "common/types.h"

namespace huadb {

enum class LockType { IS, IX, S, SIX, X };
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

  struct HeldLock {
    xid_t xid_;
    LockType type_;
    LockGranularity granularity_;
    oid_t oid_;
    Rid rid_;
  };

  std::vector<HeldLock> locks_;
  DeadlockType deadlock_type_ = DeadlockType::NONE;
};

}  // namespace huadb
