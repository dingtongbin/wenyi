// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Small bounded JSON DOM and deterministic serializer used by the optional
// MCP frontend. It is tooling-only: no MCP type or state is part of a wenyi C
// ABI. The parser accepts RFC 8259 JSON within explicit byte/value/depth
// limits, rejects duplicate object keys and preserves number spellings.
#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace wenyi::mcp {

struct JsonMember;

struct JsonValue {
  enum class Type : uint32_t {
    kNull = 0,
    kBool,
    kNumber,
    kString,
    kArray,
    kObject,
  };

  Type type = Type::kNull;
  bool boolean = false;
  double number = 0.0;
  std::string number_text;
  std::string string;
  std::vector<JsonValue> array;
  std::vector<JsonMember> object;

  JsonValue() = default;
  JsonValue(std::nullptr_t);
  JsonValue(bool value);
  JsonValue(int32_t value);
  JsonValue(int64_t value);
  JsonValue(uint32_t value);
  JsonValue(uint64_t value);
  JsonValue(double value);
  JsonValue(const char* value);
  JsonValue(std::string value);
  JsonValue(std::string_view value);

  static JsonValue Array(std::initializer_list<JsonValue> values);
  static JsonValue Object(
      std::initializer_list<std::pair<std::string, JsonValue>> members);

  bool IsNull() const { return type == Type::kNull; }
  bool IsBool() const { return type == Type::kBool; }
  bool IsNumber() const { return type == Type::kNumber; }
  bool IsString() const { return type == Type::kString; }
  bool IsArray() const { return type == Type::kArray; }
  bool IsObject() const { return type == Type::kObject; }

  const JsonValue* Find(std::string_view key) const;
  JsonValue* FindMutable(std::string_view key);

  // Appends `key` or replaces the existing member with the same key.
  void Set(std::string key, JsonValue value);
};

struct JsonMember {
  std::string key;
  JsonValue value;
};

struct JsonParseLimits {
  size_t max_bytes = 16u * 1024u * 1024u;
  size_t max_values = 500000u;
  uint32_t max_depth = 64u;
};

// Parses one complete JSON value. On failure `error` contains a short
// machine-readable location hint and `out` is left as null.
bool ParseJson(std::string_view text, JsonValue* out, std::string* error,
               const JsonParseLimits& limits = JsonParseLimits{});

// Serializes deterministically: object members keep insertion order, arrays
// keep index order and strings/numbers are emitted as compact JSON.
std::string SerializeJson(const JsonValue& value);

const JsonValue* FindMember(const JsonValue& object, std::string_view key);
bool GetString(const JsonValue& object, std::string_view key, std::string* out);
bool GetBool(const JsonValue& object, std::string_view key, bool* out);
bool GetInt64(const JsonValue& object, std::string_view key, int64_t* out);
bool GetUInt64(const JsonValue& object, std::string_view key, uint64_t* out);

}  // namespace wenyi::mcp
