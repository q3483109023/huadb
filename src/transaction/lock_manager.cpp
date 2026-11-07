#include "transaction/lock_manager.h"

namespace huadb {

bool LockManager::LockTable(xid_t xid, LockType lock_type, oid_t oid) {
  auto &locks = table_locks_[oid];
  auto self = locks.find(xid);
  const LockType requested = (self == locks.end()) ? lock_type : Upgrade(self->second, lock_type);

  for (const auto &[other_xid, other_type] : locks) {
    if (other_xid != xid && !Compatible(requested, other_type)) {
      return false;
    }
  }
  locks[xid] = requested;
  return true;
}

bool LockManager::LockRow(xid_t xid, LockType lock_type, oid_t oid, Rid rid) {
  const auto key = std::make_tuple(oid, rid.page_id_, rid.slot_id_);
  auto &locks = row_locks_[key];
  auto self = locks.find(xid);
  const LockType requested = (self == locks.end()) ? lock_type : Upgrade(self->second, lock_type);

  for (const auto &[other_xid, other_type] : locks) {
    if (other_xid != xid && !Compatible(requested, other_type)) {
      return false;
    }
  }
  locks[xid] = requested;
  return true;
}

void LockManager::ReleaseLocks(xid_t xid) {
  for (auto table_it = table_locks_.begin(); table_it != table_locks_.end();) {
    table_it->second.erase(xid);
    if (table_it->second.empty()) {
      table_it = table_locks_.erase(table_it);
    } else {
      ++table_it;
    }
  }
  for (auto row_it = row_locks_.begin(); row_it != row_locks_.end();) {
    row_it->second.erase(xid);
    if (row_it->second.empty()) {
      row_it = row_locks_.erase(row_it);
    } else {
      ++row_it;
    }
  }
}

void LockManager::SetDeadLockType(DeadlockType deadlock_type) { deadlock_type_ = deadlock_type; }

bool LockManager::Compatible(LockType type_a, LockType type_b) const {
  // Multiple-granularity lock compatibility matrix (symmetric).
  switch (type_a) {
    case LockType::IS:
      return type_b != LockType::X;
    case LockType::IX:
      return type_b == LockType::IS || type_b == LockType::IX;
    case LockType::S:
      return type_b == LockType::IS || type_b == LockType::S;
    case LockType::SIX:
      return type_b == LockType::IS;
    case LockType::X:
      return false;
  }
  return false;
}

LockType LockManager::Upgrade(LockType self, LockType other) const {
  if (self == other || other == LockType::IS) {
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
  if (self == LockType::IS) {
    return other;
  }
  if (other == LockType::IS) {
    return self;
  }
  if (self == LockType::S || other == LockType::S) {
    return LockType::S;
  }
  if (self == LockType::IX || other == LockType::IX) {
    return LockType::IX;
  }
  return self;
}

}  // namespace huadb
