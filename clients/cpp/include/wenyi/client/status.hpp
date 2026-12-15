// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Status and error values for the thin C ABI wrapper.
//
// The wrapper never lets a C++ exception cross the C boundary. Calls return a
// Status or Result; the detailed per-context error snapshot is available from
// Context::error(). Nothing in this layer is part of the C ABI.

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace wenyi::client {

class Status {
 public:
  constexpr Status() = default;
  constexpr explicit Status(wy_status code) : code_(code) {}

  constexpr bool ok() const { return code_ == WY_OK; }
  constexpr explicit operator bool() const { return ok(); }
  constexpr wy_status code() const { return code_; }
  constexpr bool is(wy_status code) const { return code_ == code; }

  friend constexpr bool operator==(Status left, Status right) {
    return left.code_ == right.code_;
  }
  friend constexpr bool operator!=(Status left, Status right) {
    return left.code_ != right.code_;
  }

 private:
  wy_status code_ = WY_OK;
};

// Human-readable stable status name. wy_status_name() owns the returned bytes,
// so the string is copied before returning.
inline std::string status_name(wy_status code) {
  wy_str text{};
  if (wy_status_name(code, &text) == WY_OK && text.data != nullptr) {
    return std::string(text.data, text.len);
  }
  return "wy_status(" + std::to_string(static_cast<int>(code)) + ")";
}

inline std::string status_name(Status status) { return status_name(status.code()); }

struct Error {
  Status status;
  int32_t domain = 0;
  int32_t code = 0;
  int32_t severity = 0;
  uint64_t detail = 0;
  std::string message;
  std::string operation;
  std::string status_text;

  bool ok() const { return status.ok(); }
};

template <typename T>
class Result {
 public:
  Result(T value) : value_(std::move(value)) {}
  Result(Status status) : status_(status) {}
  Result(Status status, Error error) : status_(status), error_(std::move(error)) {}
  Result(Error error) : status_(error.status), error_(std::move(error)) {}

  Result(const Result&) = delete;
  Result& operator=(const Result&) = delete;
  Result(Result&&) noexcept = default;
  Result& operator=(Result&&) noexcept = default;

  bool ok() const { return status_.ok() && value_.has_value(); }
  explicit operator bool() const { return ok(); }
  Status status() const { return status_; }

  T& value() & { return *value_; }
  const T& value() const& { return *value_; }
  T&& value() && { return std::move(*value_); }
  T* operator->() { return &*value_; }
  const T* operator->() const { return &*value_; }
  T& operator*() & { return *value_; }
  const T& operator*() const& { return *value_; }

  const Error& error() const { return error_; }
  Error& error() { return error_; }

  T value_or(T fallback) const& {
    return value_.has_value() ? *value_ : std::move(fallback);
  }

 private:
  Status status_;
  std::optional<T> value_;
  Error error_;
};

template <>
class Result<void> {
 public:
  Result() = default;
  Result(Status status) : status_(status) {}
  Result(Status status, Error error) : status_(status), error_(std::move(error)) {}
  Result(Error error) : status_(error.status), error_(std::move(error)) {}

  bool ok() const { return status_.ok(); }
  explicit operator bool() const { return ok(); }
  Status status() const { return status_; }
  const Error& error() const { return error_; }
  Error& error() { return error_; }

 private:
  Status status_;
  Error error_;
};

inline Result<void> success() { return Result<void>{}; }
inline Result<void> failure(Status status) { return Result<void>{status}; }

}  // namespace wenyi::client
