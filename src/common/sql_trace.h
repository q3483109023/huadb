#pragma once

#include <cstdlib>
#include <fstream>
#include <string>

namespace huadb::sql_trace {

// The plain-shell demo sets this once, before main. Normal runs open no file.
inline std::ofstream &Stream() {
  static std::ofstream out = [] {
    const char *path = std::getenv("HUADB_SQL_TRACE");
    return path && *path ? std::ofstream(path) : std::ofstream{};
  }();
  return out;
}

inline thread_local unsigned depth = 0;

inline void Field(std::ostream &out, const std::string &value) {
  out.put('"');
  for (char ch : value) {
    if (ch == '"') out.put('"');
    out.put(ch);
  }
  out.put('"');
}

inline void Write(const char *file, int line, const char *function, const char *action,
                  const std::string &input, const std::string &output) {
  auto &out = Stream();
  out << depth << ',' << line;
  for (const auto &field : {std::string(file), std::string(function), std::string(action), input, output}) {
    out.put(',');
    Field(out, field);
  }
  out.put('\n');
}

struct Nest {
  Nest() { ++depth; }
  ~Nest() { --depth; }
};

}  // namespace huadb::sql_trace

// Keep formatting lazy: tracing must never evaluate a SQL expression a second time.
#define HUADB_TRACE(action, input, output) \
  do { \
    if (::huadb::sql_trace::Stream().is_open()) \
      ::huadb::sql_trace::Write(__FILE__, __LINE__, __func__, action, input, output); \
  } while (false)
