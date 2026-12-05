// A deliberately tiny test harness (no third-party framework).
//
//   TEST(name) { CHECK(cond); CHECK_EQ(a, b); }
//
// Link with check_main.cpp. Each test binary runs every TEST in it and exits
// non-zero if any CHECK failed.
#pragma once

#include <cstdio>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

namespace check {

struct Case {
  const char* name;
  std::function<void()> fn;
};

inline std::vector<Case>& registry() {
  static std::vector<Case> cases;
  return cases;
}

inline int& failures() {
  static int n = 0;
  return n;
}

struct Registrar {
  Registrar(const char* name, std::function<void()> fn) { registry().push_back({name, fn}); }
};

template <typename T>
std::string show(const T& v) {
  std::ostringstream os;
  os << v;
  return os.str();
}

}  // namespace check

#define CHECK_CAT2(a, b) a##b
#define CHECK_CAT(a, b) CHECK_CAT2(a, b)

#define TEST(name)                                                     \
  static void name();                                                  \
  static ::check::Registrar CHECK_CAT(check_reg_, name)(#name, &name); \
  static void name()

#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
      ++::check::failures();                                                        \
    }                                                                               \
  } while (0)

#define CHECK_EQ(a, b)                                                                           \
  do {                                                                                           \
    const auto& check_a_ = (a);                                                                  \
    const auto& check_b_ = (b);                                                                  \
    if (!(check_a_ == check_b_)) {                                                               \
      std::fprintf(stderr, "%s:%d: CHECK_EQ(%s, %s) failed: %s vs %s\n", __FILE__, __LINE__, #a, \
                   #b, ::check::show(check_a_).c_str(), ::check::show(check_b_).c_str());        \
      ++::check::failures();                                                                     \
    }                                                                                            \
  } while (0)
