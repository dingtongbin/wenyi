// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Deterministic JSON writer shared by the core and application-runtime snapshot
// implementations. It sanitizes UTF-8, escapes JSON, bounds text and never
// emits pointers. Not installed; not part of any public ABI.
#pragma once

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "wenyi/wenyi_components.h"

namespace wenyi::diag {

constexpr uint32_t kSnapshotSchemaVersion = 1;
constexpr size_t kSnapshotItemLimit = 1024;
constexpr size_t kSnapshotTextLimit = 512;

// Appends an escaped JSON string body (without the surrounding quotes). Invalid
// UTF-8, overlong sequences, UTF-16 surrogate code points and code points above
// U+10FFFF are replaced with U+FFFD. The limit counts input bytes; truncation
// never splits a valid code point and sets `truncated`.
inline void AppendJsonEscaped(std::string& out, std::string_view text, size_t limit,
                              bool* truncated) {
  static const char kHex[] = "0123456789abcdef";
  const unsigned char* bytes = reinterpret_cast<const unsigned char*>(text.data());
  size_t index = 0;
  size_t used = 0;
  while (index < text.size()) {
    const unsigned char first = bytes[index];
    if (first < 0x80u) {
      if (used >= limit) {
        *truncated = true;
        break;
      }
      ++used;
      ++index;
      switch (first) {
        case '"':
          out += "\\\"";
          break;
        case '\\':
          out += "\\\\";
          break;
        case '\b':
          out += "\\b";
          break;
        case '\f':
          out += "\\f";
          break;
        case '\n':
          out += "\\n";
          break;
        case '\r':
          out += "\\r";
          break;
        case '\t':
          out += "\\t";
          break;
        default:
          if (first < 0x20u) {
            out += "\\u00";
            out += kHex[(first >> 4) & 0x0fu];
            out += kHex[first & 0x0fu];
          } else {
            out += static_cast<char>(first);
          }
          break;
      }
      continue;
    }

    size_t length = 0;
    if (first >= 0xC2u && first <= 0xDFu) {
      length = 2;
    } else if (first >= 0xE0u && first <= 0xEFu) {
      length = 3;
    } else if (first >= 0xF0u && first <= 0xF4u) {
      length = 4;
    }
    bool valid = length != 0 && index + length <= text.size();
    if (valid) {
      for (size_t offset = 1; offset < length; ++offset) {
        if ((bytes[index + offset] & 0xC0u) != 0x80u) {
          valid = false;
          break;
        }
      }
    }
    if (valid) {
      // Reject overlong encodings and UTF-16 surrogate code points.
      const unsigned char second = bytes[index + 1];
      if ((first == 0xE0u && second < 0xA0u) || (first == 0xEDu && second >= 0xA0u) ||
          (first == 0xF0u && second < 0x90u) || (first == 0xF4u && second >= 0x90u)) {
        valid = false;
      }
    }
    if (!valid) {
      if (used >= limit) {
        *truncated = true;
        break;
      }
      out += "\xEF\xBF\xBD";
      ++used;
      ++index;
      continue;
    }
    if (used + length > limit) {
      *truncated = true;
      break;
    }
    out.append(text.data() + index, length);
    used += length;
    index += length;
  }
}

class JsonWriter {
 public:
  void BeginObject() {
    Prefix();
    out_ += '{';
    first_.push_back(true);
  }

  void EndObject() {
    out_ += '}';
    if (!first_.empty()) {
      first_.pop_back();
    }
  }

  void BeginArray() {
    Prefix();
    out_ += '[';
    first_.push_back(true);
  }

  void EndArray() {
    out_ += ']';
    if (!first_.empty()) {
      first_.pop_back();
    }
  }

  void Key(std::string_view key) {
    if (!first_.empty()) {
      if (first_.back()) {
        first_.back() = false;
      } else {
        out_ += ',';
      }
    }
    out_ += '"';
    AppendJsonEscaped(out_, key, 256, &truncated_);
    out_ += "\":";
    after_key_ = true;
  }

  void String(std::string_view text, size_t limit = kSnapshotTextLimit) {
    Prefix();
    out_ += '"';
    AppendJsonEscaped(out_, text, limit, &truncated_);
    out_ += '"';
  }

  void Literal(std::string_view value) {
    Prefix();
    out_.append(value.data(), value.size());
  }

  void Int(int64_t value) {
    Prefix();
    char buffer[32] = {};
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (result.ec == std::errc()) {
      out_.append(buffer, result.ptr);
    } else {
      out_ += '0';
    }
  }

  void UInt(uint64_t value) {
    Prefix();
    char buffer[32] = {};
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (result.ec == std::errc()) {
      out_.append(buffer, result.ptr);
    } else {
      out_ += '0';
    }
  }

  void Double(double value) {
    Prefix();
    if (!std::isfinite(value)) {
      out_ += "null";
      return;
    }
    char buffer[64] = {};
    const auto result =
        std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general);
    if (result.ec == std::errc()) {
      out_.append(buffer, result.ptr);
    } else {
      out_ += "null";
    }
  }

  void Bool(bool value) {
    Prefix();
    out_ += value ? "true" : "false";
  }

  void Null() {
    Prefix();
    out_ += "null";
  }

  void MarkTruncated() { truncated_ = true; }
  bool truncated() const { return truncated_; }
  const std::string& str() const { return out_; }
  std::string Take() { return std::move(out_); }

 private:
  void Prefix() {
    if (after_key_) {
      after_key_ = false;
      return;
    }
    if (!first_.empty()) {
      if (first_.back()) {
        first_.back() = false;
      } else {
        out_ += ',';
      }
    }
  }

  std::string out_;
  std::vector<bool> first_;
  bool after_key_ = false;
  bool truncated_ = false;
};

inline const char* ValueKindName(uint32_t kind) {
  switch (kind) {
    case WY_VALUE_NONE:
      return "none";
    case WY_VALUE_I64:
      return "i64";
    case WY_VALUE_U64:
      return "u64";
    case WY_VALUE_F64:
      return "f64";
    case WY_VALUE_BOOL:
      return "bool";
    case WY_VALUE_STR:
      return "str";
    case WY_VALUE_COLOR:
      return "color";
    case WY_VALUE_RECT:
      return "rect";
    case WY_VALUE_INSETS:
      return "insets";
    case WY_VALUE_SIZE:
      return "size";
    case WY_VALUE_CORNERS:
      return "corners";
    case WY_VALUE_HANDLE:
      return "handle";
    case WY_VALUE_POINTER:
      return "pointer";
    case WY_VALUE_DURATION_MS:
      return "duration_ms";
    case WY_VALUE_INDEX:
      return "index";
    case WY_VALUE_OPAQUE:
      return "opaque";
    default:
      return "unknown";
  }
}

inline std::string EncodeHex(std::string_view bytes) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(bytes.size() * 2);
  for (unsigned char byte : bytes) {
    out.push_back(kHex[byte >> 4]);
    out.push_back(kHex[byte & 0x0Fu]);
  }
  return out;
}

inline bool DecodeHex(std::string_view hex, std::string* out) {
  if (out == nullptr || (hex.size() % 2) != 0 || hex.size() > WY_VALUE_OPAQUE_MAX_BYTES * 2) {
    return false;
  }
  auto nibble = [](char ch) -> int {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
  };
  std::string decoded;
  decoded.resize(hex.size() / 2);
  for (size_t index = 0; index < decoded.size(); ++index) {
    const int high = nibble(hex[index * 2]);
    const int low = nibble(hex[index * 2 + 1]);
    if (high < 0 || low < 0) {
      return false;
    }
    decoded[index] = static_cast<char>((high << 4) | low);
  }
  *out = std::move(decoded);
  return true;
}

inline void AppendColorJson(JsonWriter& out, const wy_color& color) {
  out.BeginArray();
  out.Int(color.r);
  out.Int(color.g);
  out.Int(color.b);
  out.Int(color.a);
  out.EndArray();
}

inline void AppendRectJson(JsonWriter& out, const wy_rect& rect) {
  out.BeginArray();
  out.Double(rect.x);
  out.Double(rect.y);
  out.Double(rect.w);
  out.Double(rect.h);
  out.EndArray();
}

// Tagged redaction marker for a sensitive value. The value payload is omitted
// entirely; only the kind and redaction reason remain so schema consumers can
// still distinguish value kinds without leaking content.
inline void AppendRedactedValueJson(JsonWriter& out, const wy_value& value,
                                    std::string_view reason) {
  out.BeginObject();
  out.Key("kind");
  out.String(ValueKindName(value.kind));
  out.Key("redacted");
  out.Bool(true);
  out.Key("sensitivity");
  out.String(reason);
  out.EndObject();
}

// Tagged value representation shared by store/selector/binding snapshots and
// automation results. Pointer values never expose the pointer itself.
inline void AppendValueJson(JsonWriter& out, const wy_value& value) {
  out.BeginObject();
  out.Key("kind");
  out.String(ValueKindName(value.kind));
  switch (value.kind) {
    case WY_VALUE_NONE:
      break;
    case WY_VALUE_I64:
    case WY_VALUE_INDEX:
    case WY_VALUE_DURATION_MS:
      out.Key("number");
      out.Int(value.i64);
      break;
    case WY_VALUE_U64:
      out.Key("number");
      out.UInt(value.u64);
      break;
    case WY_VALUE_F64:
      out.Key("number");
      out.Double(value.f64);
      break;
    case WY_VALUE_BOOL:
      out.Key("boolean");
      out.Bool(value.u64 != 0);
      break;
    case WY_VALUE_STR:
      out.Key("text");
      out.String(std::string_view(value.str.data == nullptr ? "" : value.str.data,
                                  value.str.data == nullptr ? 0 : value.str.len));
      break;
    case WY_VALUE_COLOR:
      out.Key("rgba");
      AppendColorJson(out, value.color);
      break;
    case WY_VALUE_RECT:
      out.Key("rect");
      AppendRectJson(out, value.rect);
      break;
    case WY_VALUE_INSETS:
      out.Key("insets");
      out.BeginArray();
      out.Double(value.insets.top);
      out.Double(value.insets.right);
      out.Double(value.insets.bottom);
      out.Double(value.insets.left);
      out.EndArray();
      break;
    case WY_VALUE_HANDLE:
      out.Key("handle");
      out.UInt(value.handle);
      break;
    case WY_VALUE_POINTER:
      out.Key("present");
      out.Bool(value.ptr != nullptr);
      break;
    case WY_VALUE_OPAQUE: {
      out.Key("type_id");
      out.String(std::to_string(value.handle), 32);
      out.Key("size");
      out.UInt(value.u64);
      out.Key("data");
      std::string hex;
      if (value.ptr != nullptr && value.u64 != 0 && value.u64 <= WY_VALUE_OPAQUE_MAX_BYTES) {
        hex = EncodeHex(
            std::string_view(static_cast<const char*>(value.ptr), static_cast<size_t>(value.u64)));
      }
      out.String(hex, hex.size());
      break;
    }
    default:
      out.Key("kind_id");
      out.UInt(value.kind);
      out.Key("i64");
      out.Int(value.i64);
      out.Key("u64");
      out.UInt(value.u64);
      out.Key("f64");
      out.Double(value.f64);
      break;
  }
  out.EndObject();
}

}  // namespace wenyi::diag
