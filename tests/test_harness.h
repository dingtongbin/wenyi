// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <iostream>
#include <string>

namespace wenyi_test {

inline int& Failures() {
  static int failures = 0;
  return failures;
}

inline void Report(bool condition, const char* expression, const char* file, int line) {
  if (condition) {
    return;
  }
  ++Failures();
  std::cerr << file << ":" << line << ": CHECK failed: " << expression << "\n";
}

}  // namespace wenyi_test

#define WY_TEST_CHECK(expression) \
  ::wenyi_test::Report(static_cast<bool>(expression), #expression, __FILE__, __LINE__)

#define WY_TEST_CHECK_EQ(a, b) WY_TEST_CHECK((a) == (b))
