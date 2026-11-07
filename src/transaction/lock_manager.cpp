#include "transaction/lock_manager.h"

namespace huadb {

bool LockManager::LockTable(xid_t xid, LockType lock_type, oid_t oid) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto &holders = table_locks_[oid];
  auto self = holders.find(xid);
  const LockType requested = (self == holders.end()) ? lock_type : Upgrade(self->second, lock_type);

  for (const auto &[holder_xid, holder_type] : holders) {
    if (holder_xid != xid && !Compatible(requested, holder_type)) {
      if (holders.empty()) {
        table_locks_.erase(oid);
      }
      return false;
    }
  }
  holders[xid] = requested;
  return true;
}

bool LockManager::LockRow(xid_t xid, LockType lock_type, oid_t oid, Rid rid) {
  const RowLockKey key{oid, rid.page_id_, rid.slot_id_};
  std::lock_guard<std::mutex> lock(mutex_);
  auto &holders = row_locks_[key];
  auto self = holders.find(xid);
  const LockType requested = (self == holders.end()) ? lock_type : Upgrade(self->second, lock_type);

  for (const auto &[holder_xid, holder_type] : holders) {
    if (holder_xid != xid && !Compatible(requested, holder_type)) {
      if (holders.empty()) {
        row_locks_.erase(key);
      }
      return false;
    }
  }
  holders[xid] = requested;
  return true;
}

void LockManager::ReleaseLocks(xid_t xid) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (auto it = table_locks_.begin(); it != table_locks_.end();) {
    it->second.erase(xid);
    if (it->second.empty()) {
      it = table_locks_.erase(it);
    } else {
      ++it;
    }
  }
  for (auto it = row_locks_.begin(); it != row_locks_.end();) {
    it->second.erase(xid);
    if (it->second.empty()) {
      it = row_locks_.erase(it);
    } else {
      ++it;
    }
  }
}

void LockManager::SetDeadLockType(DeadlockType deadlock_type) {
  std::lock_guard<std::mutex> lock(mutex_);
  deadlock_type_ = deadlock_type;
}

bool LockManager::Compatible(LockType type_a, LockType type_b) const {
  // Multigranularity lock compatibility matrix (IS, IX, S, SIX, X).
  static constexpr bool compatible[5][5] = {
      {true, true, true, true, false},   // IS
      {true, true, false, false, false}, // IX
      {true, false, true, false, false}, // S
      {true, false, false, false, false},// SIX
      {false, false, false, false, false}// X
  };
  return compatible[static_cast<size_t>(type_a)][static_cast<size_t>(type_b)];
}

LockType LockManager::Upgrade(LockType self, LockType other) const {
  if (self == other) {
    return self;
  }
  if (self == LockType::X || other == LockType::X) {
    return LockType::X;
  }
  if (self == LockType::SIX || other == LockType::SIX) {
    return LockType::SIX;
  }
  if ((self == LockType::S && other == LockType::IX) ||
      (self == LockType::IX && other == LockType::S)) {
    return LockType::SIX;
  }
  if (self == LockType::S || other == LockType::S) {
    return LockType::S;
  }
  if (self == LockType::IX || other == LockType::IX) {
    return LockType::IX;
  }
  return LockType::IS;
}

}  // namespace huadb
