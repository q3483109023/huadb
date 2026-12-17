#pragma once
#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <variant>
#include <vector>
#include "executors/executor.h"
#include "table/table_page.h"

namespace huadb {
using JoinKey = std::variant<double, std::string>;
inline std::optional<JoinKey> NormalizeJoinKey(const Value &v) {
  if (v.IsNull()) return std::nullopt;
  switch (v.GetType()) {
    case Type::INT: return JoinKey{static_cast<double>(v.GetValue<int32_t>())};
    case Type::DOUBLE: {
      const double n = v.GetValue<double>();
      if (std::isnan(n)) return std::nullopt;
      return JoinKey{n};
    }
    case Type::CHAR:
    case Type::VARCHAR: return JoinKey{v.GetValue<std::string>()};
    default: throw DbException("Unsupported join key type");
  }
}
// Estimated accounting, not allocator/RSS measurement.
inline size_t RecordWorkBytes(const Record &r) {
  return sizeof(Record) + sizeof(std::shared_ptr<Record>) +
         r.GetValues().size() * sizeof(Value) + r.GetSize();
}
inline size_t KeyWorkBytes(const JoinKey &k) {
  return sizeof(JoinKey) + (std::holds_alternative<std::string>(k) ? std::get<std::string>(k).size() : 0);
}
inline std::shared_ptr<Record> JoinRecords(const Record &l, const Record &r) {
  if (static_cast<size_t>(l.GetSize()) + r.GetSize() > std::numeric_limits<db_size_t>::max())
    throw DbException("Joined record exceeds intermediate representation");
  auto out = std::make_shared<Record>(l);
  out->Append(r);
  return out;
}
// Private anonymous file: no persistent catalog/WAL state. Counters measure
// logical file operations and bytes, not physical storage accesses.
class JoinTempFile {
 public:
  explicit JoinTempFile(ExecutorContext &ctx) : ctx_(ctx), file_(std::tmpfile()) {
    if (!file_) throw DbException("Cannot create join temporary file");
  }
  ~JoinTempFile() { if (file_) std::fclose(file_); }
  JoinTempFile(const JoinTempFile &) = delete;
  JoinTempFile &operator=(const JoinTempFile &) = delete;
  long Append(const Record &r) {
    if (std::fseek(file_, 0, SEEK_END) != 0) throw DbException("Temporary file seek failed");
    const long off = std::ftell(file_);
    if (off < 0) throw DbException("Temporary file tell failed");
    const db_size_t n = r.GetSize();
    std::vector<char> bytes(n);
    r.SerializeTo(bytes.data());
    if (std::fwrite(&n, sizeof(n), 1, file_) != 1 ||
        std::fwrite(bytes.data(), 1, n, file_) != n)
      throw DbException("Temporary file write failed");
    ++ctx_.join_metrics.temp_writes;
    ctx_.join_metrics.temp_write_bytes += sizeof(n) + n;
    return off;
  }
  void FinishWrites() {
    if (std::fflush(file_) != 0) throw DbException("Temporary file flush failed");
  }
  std::shared_ptr<Record> Read(long off, const ColumnList &columns) {
    if (off < 0 || std::fseek(file_, off, SEEK_SET) != 0) throw DbException("Temporary file seek failed");
    db_size_t n = 0;
    if (std::fread(&n, sizeof(n), 1, file_) != 1 || n < RECORD_HEADER_SIZE)
      throw DbException("Temporary file header read failed");
    std::vector<char> bytes(n);
    if (std::fread(bytes.data(), 1, n, file_) != n) throw DbException("Temporary file read failed");
    auto r = std::make_shared<Record>();
    if (r->DeserializeFrom(bytes.data(), columns) != n) throw DbException("Temporary record length mismatch");
    ++ctx_.join_metrics.temp_reads;
    ctx_.join_metrics.temp_read_bytes += sizeof(n) + n;
    return r;
  }
 private:
  ExecutorContext &ctx_;
  std::FILE *file_;
};
}  // namespace huadb
