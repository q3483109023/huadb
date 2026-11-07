#include "transaction/lock_manager.h"

#include <algorithm>

namespace huadb {

bool LockManager::LockTable(xid_t xid, LockType lock_type, oid_t oid) {
  auto existing = std::find_if(locks_.begin(), locks_.end(), [=](const HeldLock &lock) {
    return lock.xid_ == xid && lock.granularity_ == LockGranularity::TABLE && lock.oid_ == oid;
  });
  const LockType requested = existing == locks_.end() ? lock_type : Upgrade(existing->type_, lock_type);

  for (const auto &lock : locks_) {
    if (lock.granularity_ == LockGranularity::TABLE && lock.oid_ == oid && lock.xid_ != xid &&
        !Compatible(requested, lock.type_)) {
      return false;
    }
  }

  if (existing == locks_.end()) {
    locks_.push_back(HeldLock{xid, requested, LockGranularity::TABLE, oid, Rid{0, 0}});
  } else {
    existing->type_ = requested;
  }
  return true;
}

bool LockManager::LockRow(xid_t xid, LockType lock_type, oid_t oid, Rid rid) {
  auto same_row = [=](const HeldLock &lock) {
    return lock.xid_ == xid && lock.granularity_ == LockGranularity::ROW && lock.oid_ == oid &&
           lock.rid_.page_id_ == rid.page_id_ && lock.rid_.slot_id_ == rid.slot_id_;
  };
  auto existing = std::find_if(locks_.begin(), locks_.end(), same_row);
  const LockType requested = existing == locks_.end() ? lock_type : Upgrade(existing->type_, lock_type);

  for (const auto &lock : locks_) {
    if (lock.granularity_ == LockGranularity::ROW && lock.oid_ == oid &&
        lock.rid_.page_id_ == rid.page_id_ && lock.rid_.slot_id_ == rid.slot_id_ && lock.xid_ != xid &&
        !Compatible(requested, lock.type_)) {
      return false;
    }
  }

  if (existing == locks_.end()) {
    locks_.push_back(HeldLock{xid, requested, LockGranularity::ROW, oid, rid});
  } else {
    existing->type_ = requested;
  }
  return true;
}

void LockManager::ReleaseLocks(xid_t xid) {
  locks_.erase(std::remove_if(locks_.begin(), locks_.end(), [xid](const HeldLock &lock) {
                 return lock.xid_ == xid;
               }),
               locks_.end());
}

void LockManager::SetDeadLockType(DeadlockType deadlock_type) { deadlock_type_ = deadlock_type; }

bool LockManager::Compatible(LockType type_a, LockType type_b) const {
  if (type_a == LockType::X || type_b == LockType::X) {
    return false;
  }
  if (type_a == LockType::IS || type_b == LockType::IS) {
    return true;
  }
  if (type_a == LockType::IX && type_b == LockType::IX) {
    return true;
  }
  if (type_a == LockType::S && type_b == LockType::S) {
    return true;
  }
  return false;
}

LockType LockManager::Upgrade(LockType self, LockType other) const {
  if (self == LockType::X || other == LockType::X) {
    return LockType::X;
  }
  const bool has_shared = self == LockType::S || self == LockType::SIX || other == LockType::S || other == LockType::SIX;
  const bool has_intent_exclusive = self == LockType::IX || self == LockType::SIX || other == LockType::IX ||
                                   other == LockType::SIX;
  if (has_shared && has_intent_exclusive) {
    return LockType::SIX;
  }
  if (has_shared) {
    return LockType::S;
  }
  if (has_intent_exclusive) {
    return LockType::IX;
  }
  return LockType::IS;
}

}  // namespace huadb
