#pragma once

#include <string>

namespace huadb {

class ResultWriter;
class DatabaseEngine;

class Connection {
 public:
  explicit Connection(DatabaseEngine &database);
  void SendQuery(const std::string &sql, ResultWriter &writer) const;
  std::string GetCurrentDatabase() const;
  bool InTransaction() const;
  void Rollback() const;

 private:
  friend class DatabaseEngine;
  mutable bool profile_enabled_ = false;
  mutable bool trace_enabled_ = false;
  DatabaseEngine &database_;
};

}  // namespace huadb
