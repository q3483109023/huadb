#pragma once

#include <mutex>
#include <unordered_map>

#include "common/types.h"

namespace huadb {

enum class LockType {
  IS,   // intention shared
  IX,   // intention exclusive
  S,    // shared
  SIX,  // shared and intention exclusive
  X,    // exclusive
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
  struct RowLockKey {
    oid_t oid_;
    pageid_t page_id_;
    slotid_t slot_id_;

    bool operator==(const RowLockKey &other) const {
      return oid_ == other.oid_ && page_id_ == other.page_id_ && slot_id_ == other.slot_id_;
    }
  };
  struct RowLockKeyHash {
    size_t operator()(const RowLockKey &key) const {
      size_t value = std::hash<oid_t>{}(key.oid_);
      value ^= std::hash<pageid_t>{}(key.page_id_) + 0x9e3779b9 + (value << 6) + (value >> 2);
      value ^= std::hash<slotid_t>{}(key.slot_id_) + 0x9e3779b9 + (value << 6) + (value >> 2);
      return value;
    }
  };

  bool Compatible(LockType type_a, LockType type_b) const;
  LockType Upgrade(LockType self, LockType other) const;

  std::mutex mutex_;
  std::unordered_map<oid_t, std::unordered_map<xid_t, LockType>> table_locks_;
  std::unordered_map<RowLockKey, std::unordered_map<xid_t, LockType>, RowLockKeyHash> row_locks_;
  DeadlockType deadlock_type_ = DeadlockType::NONE;
};

}  // namespace huadb
