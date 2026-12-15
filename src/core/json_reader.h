// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Small bounded JSON DOM used by the W5B debug protocol, checkpoints and
// structured diffs. It is not a general document library: it accepts valid
// RFC 8259 JSON up to explicit byte/value/depth limits, preserves number
// spellings for deterministic output, rejects duplicate object keys and never
// reads past the supplied view.
#pragma once

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/json_writer.h"

namespace wenyi::diag {

struct JsonMember;

struct JsonValue {
  enum class Type : uint32_t {
    kNull = 0,
    kBool,
    kNumber,
    kString,
    kArray,
    kObject
  };

  Type type = Type::kNull;
  bool boolean = false;
  double number = 0.0;
  std::string number_text;
  std::string string;
  std::vector<JsonValue> array;
  std::vector<JsonMember> object;

  bool IsNull() const { return type == Type::kNull; }
  bool IsBool() const { return type == Type::kBool; }
  bool IsNumber() const { return type == Type::kNumber; }
  bool IsString() const { return type == Type::kString; }
  bool IsArray() const { return type == Type::kArray; }
  bool IsObject() const { return type == Type::kObject; }

  const JsonValue* Find(std::string_view key) const;
  JsonValue* FindMutable(std::string_view key);
};

struct JsonMember {
  std::string key;
  JsonValue value;
};

inline const JsonValue* JsonValue::Find(std::string_view key) const {
  for (const JsonMember& member : object) {
    if (member.key == key) {
      return &member.value;
    }
  }
  return nullptr;
}

inline JsonValue* JsonValue::FindMutable(std::string_view key) {
  for (JsonMember& member : object) {
    if (member.key == key) {
      return &member.value;
    }
  }
  return nullptr;
}

struct JsonParseLimits {
  size_t max_bytes = 16u * 1024u * 1024u;
  size_t max_values = 2000000u;
  uint32_t max_depth = 64u;
};

namespace json_detail {

inline bool IsDigit(char character) { return character >= '0' && character <= '9'; }

inline int HexValue(char character) {
  if (character >= '0' && character <= '9') {
    return character - '0';
  }
  if (character >= 'a' && character <= 'f') {
    return character - 'a' + 10;
  }
  if (character >= 'A' && character <= 'F') {
    return character - 'A' + 10;
  }
  return -1;
}

inline void AppendUtf8(std::string& out, uint32_t code_point) {
  if (code_point < 0x80u) {
    out.push_back(static_cast<char>(code_point));
  } else if (code_point < 0x800u) {
    out.push_back(static_cast<char>(0xC0u | (code_point >> 6u)));
    out.push_back(static_cast<char>(0x80u | (code_point & 0x3Fu)));
  } else if (code_point < 0x10000u) {
    out.push_back(static_cast<char>(0xE0u | (code_point >> 12u)));
    out.push_back(static_cast<char>(0x80u | ((code_point >> 6u) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (code_point & 0x3Fu)));
  } else {
    out.push_back(static_cast<char>(0xF0u | (code_point >> 18u)));
    out.push_back(static_cast<char>(0x80u | ((code_point >> 12u) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | ((code_point >> 6u) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (code_point & 0x3Fu)));
  }
}

class Parser {
 public:
  Parser(std::string_view text, JsonParseLimits limits) : text_(text), limits_(limits) {}

  bool Parse(JsonValue* out, std::string* error);

 private:
  bool ParseValue(JsonValue* out, uint32_t depth);
  bool ParseObject(JsonValue* out, uint32_t depth);
  bool ParseArray(JsonValue* out, uint32_t depth);
  bool ParseString(std::string* out);
  bool ParseNumber(JsonValue* out);
  bool ParseLiteral(std::string_view literal);
  void SkipWhitespace();
  bool Fail(const char* message);
  bool Consume(char character);
  bool AtEnd() const { return position_ >= text_.size(); }
  char Peek() const { return position_ < text_.size() ? text_[position_] : '\0'; }
  bool CountValue();

  std::string_view text_;
  JsonParseLimits limits_;
  size_t position_ = 0;
  size_t values_ = 0;
  std::string* error_ = nullptr;
};

inline bool Parser::Fail(const char* message) {
  if (error_ != nullptr && error_->empty()) {
    *error_ = std::string(message) + " at byte " + std::to_string(position_);
  }
  return false;
}

inline bool Parser::CountValue() {
  ++values_;
  if (values_ > limits_.max_values) {
    return Fail("too many JSON values");
  }
  return true;
}

inline void Parser::SkipWhitespace() {
  while (position_ < text_.size()) {
    const char character = text_[position_];
    if (character == ' ' || character == '\t' || character == '\n' || character == '\r') {
      ++position_;
    } else {
      break;
    }
  }
}

inline bool Parser::Consume(char character) {
  if (position_ < text_.size() && text_[position_] == character) {
    ++position_;
    return true;
  }
  return false;
}

inline bool Parser::ParseLiteral(std::string_view literal) {
  if (text_.substr(position_, literal.size()) != literal) {
    return Fail("invalid JSON literal");
  }
  position_ += literal.size();
  return true;
}

inline bool Parser::ParseString(std::string* out) {
  if (!Consume('"')) {
    return Fail("expected a string");
  }
  out->clear();
  while (!AtEnd()) {
    const unsigned char character = static_cast<unsigned char>(text_[position_++]);
    if (character == '"') {
      return true;
    }
    if (character < 0x20u) {
      return Fail("unescaped control character in string");
    }
    if (character != '\\') {
      out->push_back(static_cast<char>(character));
      continue;
    }
    if (AtEnd()) {
      return Fail("truncated escape sequence");
    }
    const char escaped = text_[position_++];
    switch (escaped) {
      case '"':
        out->push_back('"');
        break;
      case '\\':
        out->push_back('\\');
        break;
      case '/':
        out->push_back('/');
        break;
      case 'b':
        out->push_back('\b');
        break;
      case 'f':
        out->push_back('\f');
        break;
      case 'n':
        out->push_back('\n');
        break;
      case 'r':
        out->push_back('\r');
        break;
      case 't':
        out->push_back('\t');
        break;
      case 'u': {
        uint32_t code_point = 0;
        for (uint32_t index = 0; index < 4; ++index) {
          if (AtEnd()) {
            return Fail("truncated unicode escape");
          }
          const int value = HexValue(text_[position_++]);
          if (value < 0) {
            return Fail("invalid unicode escape");
          }
          code_point = (code_point << 4u) | static_cast<uint32_t>(value);
        }
        if (code_point >= 0xD800u && code_point <= 0xDBFFu) {
          if (text_.substr(position_, 2) != "\\u") {
            return Fail("missing low surrogate");
          }
          position_ += 2;
          uint32_t low = 0;
          for (uint32_t index = 0; index < 4; ++index) {
            if (AtEnd()) {
              return Fail("truncated low surrogate");
            }
            const int value = HexValue(text_[position_++]);
            if (value < 0) {
              return Fail("invalid low surrogate");
            }
            low = (low << 4u) | static_cast<uint32_t>(value);
          }
          if (low < 0xDC00u || low > 0xDFFFu) {
            return Fail("invalid low surrogate");
          }
          code_point = 0x10000u + ((code_point - 0xD800u) << 10u) + (low - 0xDC00u);
        } else if (code_point >= 0xDC00u && code_point <= 0xDFFFu) {
          return Fail("unpaired low surrogate");
        }
        AppendUtf8(*out, code_point);
        break;
      }
      default:
        return Fail("invalid escape sequence");
    }
  }
  return Fail("unterminated string");
}

inline bool Parser::ParseNumber(JsonValue* out) {
  const size_t begin = position_;
  if (Peek() == '-') {
    ++position_;
  }
  if (AtEnd()) {
    return Fail("truncated number");
  }
  if (Peek() == '0') {
    ++position_;
    if (IsDigit(Peek())) {
      return Fail("leading zero in number");
    }
  } else if (Peek() >= '1' && Peek() <= '9') {
    while (IsDigit(Peek())) {
      ++position_;
    }
  } else {
    return Fail("invalid number");
  }
  if (Peek() == '.') {
    ++position_;
    if (!IsDigit(Peek())) {
      return Fail("missing fraction digits");
    }
    while (IsDigit(Peek())) {
      ++position_;
    }
  }
  if (Peek() == 'e' || Peek() == 'E') {
    ++position_;
    if (Peek() == '+' || Peek() == '-') {
      ++position_;
    }
    if (!IsDigit(Peek())) {
      return Fail("missing exponent digits");
    }
    while (IsDigit(Peek())) {
      ++position_;
    }
  }
  const std::string_view spelling = text_.substr(begin, position_ - begin);
  std::string owned(spelling);
  char* end = nullptr;
  const double value = std::strtod(owned.c_str(), &end);
  if (end == nullptr || *end != '\0' || !std::isfinite(value)) {
    return Fail("number is not finite");
  }
  out->type = JsonValue::Type::kNumber;
  out->number = value;
  out->number_text = std::move(owned);
  return true;
}

inline bool Parser::ParseObject(JsonValue* out, uint32_t depth) {
  if (!Consume('{')) {
    return Fail("expected an object");
  }
  out->type = JsonValue::Type::kObject;
  SkipWhitespace();
  if (Consume('}')) {
    return true;
  }
  for (;;) {
    SkipWhitespace();
    JsonMember member;
    if (!ParseString(&member.key)) {
      return false;
    }
    if (out->Find(member.key) != nullptr) {
      return Fail("duplicate object key");
    }
    SkipWhitespace();
    if (!Consume(':')) {
      return Fail("expected ':' after object key");
    }
    SkipWhitespace();
    if (!ParseValue(&member.value, depth + 1)) {
      return false;
    }
    out->object.push_back(std::move(member));
    SkipWhitespace();
    if (Consume('}')) {
      return true;
    }
    if (!Consume(',')) {
      return Fail("expected ',' or '}' in object");
    }
  }
}

inline bool Parser::ParseArray(JsonValue* out, uint32_t depth) {
  if (!Consume('[')) {
    return Fail("expected an array");
  }
  out->type = JsonValue::Type::kArray;
  SkipWhitespace();
  if (Consume(']')) {
    return true;
  }
  for (;;) {
    SkipWhitespace();
    JsonValue value;
    if (!ParseValue(&value, depth + 1)) {
      return false;
    }
    out->array.push_back(std::move(value));
    SkipWhitespace();
    if (Consume(']')) {
      return true;
    }
    if (!Consume(',')) {
      return Fail("expected ',' or ']' in array");
    }
  }
}

inline bool Parser::ParseValue(JsonValue* out, uint32_t depth) {
  if (depth > limits_.max_depth) {
    return Fail("JSON nesting is too deep");
  }
  if (!CountValue()) {
    return false;
  }
  SkipWhitespace();
  if (AtEnd()) {
    return Fail("unexpected end of JSON");
  }
  switch (Peek()) {
    case '{':
      return ParseObject(out, depth);
    case '[':
      return ParseArray(out, depth);
    case '"':
      out->type = JsonValue::Type::kString;
      return ParseString(&out->string);
    case 't':
      out->type = JsonValue::Type::kBool;
      out->boolean = true;
      return ParseLiteral("true");
    case 'f':
      out->type = JsonValue::Type::kBool;
      out->boolean = false;
      return ParseLiteral("false");
    case 'n':
      out->type = JsonValue::Type::kNull;
      return ParseLiteral("null");
    default:
      return ParseNumber(out);
  }
}

inline bool Parser::Parse(JsonValue* out, std::string* error) {
  if (error != nullptr) {
    error->clear();
  }
  error_ = error;
  if (text_.size() > limits_.max_bytes) {
    return Fail("JSON document is too large");
  }
  *out = JsonValue{};
  if (!ParseValue(out, 0)) {
    return false;
  }
  SkipWhitespace();
  if (!AtEnd()) {
    return Fail("trailing data after JSON document");
  }
  return true;
}

}  // namespace json_detail

inline bool ParseJson(std::string_view text, JsonValue* out,
                      std::string* error = nullptr,
                      JsonParseLimits limits = JsonParseLimits{}) {
  if (out == nullptr) {
    if (error != nullptr) {
      *error = "null JSON output";
    }
    return false;
  }
  json_detail::Parser parser(text, limits);
  return parser.Parse(out, error);
}

inline void AppendJson(JsonWriter& out, const JsonValue& value,
                       size_t text_limit = 4096) {
  switch (value.type) {
    case JsonValue::Type::kNull:
      out.Null();
      break;
    case JsonValue::Type::kBool:
      out.Bool(value.boolean);
      break;
    case JsonValue::Type::kNumber: {
      const std::string_view spelling =
          value.number_text.empty() ? std::string_view("0") : std::string_view(value.number_text);
      out.Literal(spelling);
      break;
    }
    case JsonValue::Type::kString:
      out.String(value.string, text_limit);
      break;
    case JsonValue::Type::kArray:
      out.BeginArray();
      for (const JsonValue& item : value.array) {
        AppendJson(out, item, text_limit);
      }
      out.EndArray();
      break;
    case JsonValue::Type::kObject:
      out.BeginObject();
      for (const JsonMember& member : value.object) {
        out.Key(member.key);
        AppendJson(out, member.value, text_limit);
      }
      out.EndObject();
      break;
  }
}

// Compares two JSON values for structured equality. Object member ordering is
// not significant; array order is significant. Numbers compare by value, so
// 1 and 1.0 are equal.
inline bool JsonEqual(const JsonValue& first, const JsonValue& second) {
  if (first.type != second.type) {
    return false;
  }
  switch (first.type) {
    case JsonValue::Type::kNull:
      return true;
    case JsonValue::Type::kBool:
      return first.boolean == second.boolean;
    case JsonValue::Type::kNumber:
      return first.number == second.number;
    case JsonValue::Type::kString:
      return first.string == second.string;
    case JsonValue::Type::kArray:
      if (first.array.size() != second.array.size()) {
        return false;
      }
      for (size_t index = 0; index < first.array.size(); ++index) {
        if (!JsonEqual(first.array[index], second.array[index])) {
          return false;
        }
      }
      return true;
    case JsonValue::Type::kObject:
      if (first.object.size() != second.object.size()) {
        return false;
      }
      for (const JsonMember& member : first.object) {
        const JsonValue* other = second.Find(member.key);
        if (other == nullptr || !JsonEqual(member.value, *other)) {
          return false;
        }
      }
      return true;
  }
  return false;
}

inline std::string JsonPointerEscape(std::string_view text) {
  std::string escaped;
  escaped.reserve(text.size());
  for (char character : text) {
    if (character == '~') {
      escaped += "~0";
    } else if (character == '/') {
      escaped += "~1";
    } else {
      escaped.push_back(character);
    }
  }
  return escaped;
}

}  // namespace wenyi::diag
