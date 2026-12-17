#pragma once

#include <string>
#include <cstddef>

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
  mutable size_t work_mem_pages_ = 65536;
  mutable size_t join_block_pages_ = 5;
  mutable bool trace_enabled_ = false;
  DatabaseEngine &database_;
};

}  // namespace huadb
