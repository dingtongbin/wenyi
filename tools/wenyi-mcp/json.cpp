// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "json.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <system_error>

namespace wenyi::mcp {
namespace {

constexpr char kHexDigits[] = "0123456789abcdef";

void AppendUtf8(std::string* out, uint32_t code_point) {
  if (code_point < 0x80u) {
    out->push_back(static_cast<char>(code_point));
  } else if (code_point < 0x800u) {
    out->push_back(static_cast<char>(0xC0u | (code_point >> 6u)));
    out->push_back(static_cast<char>(0x80u | (code_point & 0x3Fu)));
  } else if (code_point < 0x10000u) {
    out->push_back(static_cast<char>(0xE0u | (code_point >> 12u)));
    out->push_back(static_cast<char>(0x80u | ((code_point >> 6u) & 0x3Fu)));
    out->push_back(static_cast<char>(0x80u | (code_point & 0x3Fu)));
  } else {
    out->push_back(static_cast<char>(0xF0u | (code_point >> 18u)));
    out->push_back(static_cast<char>(0x80u | ((code_point >> 12u) & 0x3Fu)));
    out->push_back(static_cast<char>(0x80u | ((code_point >> 6u) & 0x3Fu)));
    out->push_back(static_cast<char>(0x80u | (code_point & 0x3Fu)));
  }
}

class Parser {
 public:
  Parser(std::string_view text, const JsonParseLimits& limits)
      : text_(text), limits_(limits) {
    if (text_.size() > limits_.max_bytes) {
      error_ = "json exceeds max_bytes";
    }
  }

  bool Parse(JsonValue* out, std::string* error) {
    if (!error_.empty()) {
      if (error != nullptr) {
        *error = error_;
      }
      return false;
    }
    SkipWhitespace();
    if (!ParseValue(out, 0)) {
      if (error != nullptr) {
        *error = error_;
      }
      return false;
    }
    SkipWhitespace();
    if (index_ != text_.size()) {
      if (error != nullptr) {
        *error = "trailing bytes at byte " + std::to_string(index_);
      }
      return false;
    }
    return true;
  }

 private:
  bool Fail(std::string message) {
    error_ = std::move(message) + " at byte " + std::to_string(index_);
    return false;
  }

  void SkipWhitespace() {
    while (index_ < text_.size()) {
      const char character = text_[index_];
      if (character != ' ' && character != '\t' && character != '\n' &&
          character != '\r') {
        break;
      }
      ++index_;
    }
  }

  bool Consume(char expected) {
    if (index_ >= text_.size() || text_[index_] != expected) {
      return Fail(std::string("expected '") + expected + "'");
    }
    ++index_;
    return true;
  }

  bool ParseValue(JsonValue* out, uint32_t depth) {
    if (depth > limits_.max_depth) {
      return Fail("max depth exceeded");
    }
    if (++value_count_ > limits_.max_values) {
      return Fail("max values exceeded");
    }
    if (index_ >= text_.size()) {
      return Fail("unexpected end of input");
    }
    const char character = text_[index_];
    if (character == '{') {
      return ParseObject(out, depth);
    }
    if (character == '[') {
      return ParseArray(out, depth);
    }
    if (character == '"') {
      out->type = JsonValue::Type::kString;
      return ParseString(&out->string);
    }
    if (character == 't') {
      return ParseLiteral("true", out, true);
    }
    if (character == 'f') {
      return ParseLiteral("false", out, false);
    }
    if (character == 'n') {
      return ParseLiteral("null", out);
    }
    return ParseNumber(out);
  }

  bool ParseLiteral(std::string_view literal, JsonValue* out,
                    bool boolean) {
    if (text_.substr(index_, literal.size()) != literal) {
      return Fail("invalid literal");
    }
    index_ += literal.size();
    out->type = JsonValue::Type::kBool;
    out->boolean = boolean;
    return true;
  }

  bool ParseLiteral(std::string_view literal, JsonValue* out) {
    if (text_.substr(index_, literal.size()) != literal) {
      return Fail("invalid literal");
    }
    index_ += literal.size();
    out->type = JsonValue::Type::kNull;
    return true;
  }

  bool ParseNumber(JsonValue* out) {
    const size_t begin = index_;
    if (index_ < text_.size() && text_[index_] == '-') {
      ++index_;
    }
    if (index_ >= text_.size()) {
      return Fail("invalid number");
    }
    if (text_[index_] == '0') {
      ++index_;
    } else if (text_[index_] >= '1' && text_[index_] <= '9') {
      while (index_ < text_.size() && text_[index_] >= '0' &&
             text_[index_] <= '9') {
        ++index_;
      }
    } else {
      return Fail("invalid number");
    }
    if (index_ < text_.size() && text_[index_] == '.') {
      ++index_;
      if (index_ >= text_.size() || text_[index_] < '0' ||
          text_[index_] > '9') {
        return Fail("invalid fraction");
      }
      while (index_ < text_.size() && text_[index_] >= '0' &&
             text_[index_] <= '9') {
        ++index_;
      }
    }
    if (index_ < text_.size() &&
        (text_[index_] == 'e' || text_[index_] == 'E')) {
      ++index_;
      if (index_ < text_.size() &&
          (text_[index_] == '+' || text_[index_] == '-')) {
        ++index_;
      }
      if (index_ >= text_.size() || text_[index_] < '0' ||
          text_[index_] > '9') {
        return Fail("invalid exponent");
      }
      while (index_ < text_.size() && text_[index_] >= '0' &&
             text_[index_] <= '9') {
        ++index_;
      }
    }
    out->type = JsonValue::Type::kNumber;
    out->number_text.assign(text_.substr(begin, index_ - begin));
    char* end = nullptr;
    const double parsed = std::strtod(out->number_text.c_str(), &end);
    out->number = parsed;
    return true;
  }

  bool ParseHex4(uint32_t* out) {
    if (index_ + 4 > text_.size()) {
      return Fail("truncated unicode escape");
    }
    uint32_t value = 0;
    for (int offset = 0; offset < 4; ++offset) {
      const char character = text_[index_++];
      uint32_t digit = 0;
      if (character >= '0' && character <= '9') {
        digit = static_cast<uint32_t>(character - '0');
      } else if (character >= 'a' && character <= 'f') {
        digit = static_cast<uint32_t>(character - 'a' + 10);
      } else if (character >= 'A' && character <= 'F') {
        digit = static_cast<uint32_t>(character - 'A' + 10);
      } else {
        return Fail("invalid unicode escape");
      }
      value = (value << 4u) | digit;
    }
    *out = value;
    return true;
  }

  bool ParseString(std::string* out) {
    if (!Consume('"')) {
      return false;
    }
    out->clear();
    while (index_ < text_.size()) {
      const unsigned char character =
          static_cast<unsigned char>(text_[index_++]);
      if (character == '"') {
        return true;
      }
      if (character < 0x20u) {
        return Fail("control character in string");
      }
      if (character >= 0x80u) {
        const size_t start = index_ - 1;
        size_t extra = 0;
        uint32_t code_point = 0;
        if ((character & 0xE0u) == 0xC0u) {
          extra = 1;
          code_point = character & 0x1Fu;
        } else if ((character & 0xF0u) == 0xE0u) {
          extra = 2;
          code_point = character & 0x0Fu;
        } else if ((character & 0xF8u) == 0xF0u) {
          extra = 3;
          code_point = character & 0x07u;
        } else {
          return Fail("invalid UTF-8 lead byte");
        }
        if (index_ + extra > text_.size()) {
          return Fail("truncated UTF-8 sequence");
        }
        for (size_t offset = 0; offset < extra; ++offset) {
          const unsigned char next =
              static_cast<unsigned char>(text_[index_++]);
          if ((next & 0xC0u) != 0x80u) {
            return Fail("invalid UTF-8 continuation");
          }
          code_point = (code_point << 6u) | (next & 0x3Fu);
        }
        if ((extra == 1 && code_point < 0x80u) ||
            (extra == 2 && code_point < 0x800u) ||
            (extra == 3 && code_point < 0x10000u) ||
            code_point > 0x10FFFFu ||
            (code_point >= 0xD800u && code_point <= 0xDFFFu)) {
          return Fail("invalid UTF-8 code point");
        }
        out->append(text_.substr(start, index_ - start));
        continue;
      }
      if (character != '\\') {
        out->push_back(static_cast<char>(character));
        continue;
      }
      if (index_ >= text_.size()) {
        return Fail("truncated escape");
      }
      const char escape = text_[index_++];
      switch (escape) {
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
          if (!ParseHex4(&code_point)) {
            return false;
          }
          if (code_point >= 0xD800u && code_point <= 0xDBFFu) {
            if (index_ + 2 > text_.size() || text_[index_] != '\\' ||
                text_[index_ + 1] != 'u') {
              return Fail("missing low surrogate");
            }
            index_ += 2;
            uint32_t low = 0;
            if (!ParseHex4(&low)) {
              return false;
            }
            if (low < 0xDC00u || low > 0xDFFFu) {
              return Fail("invalid low surrogate");
            }
            code_point =
                0x10000u + ((code_point - 0xD800u) << 10u) + (low - 0xDC00u);
          } else if (code_point >= 0xDC00u && code_point <= 0xDFFFu) {
            return Fail("unpaired low surrogate");
          }
          AppendUtf8(out, code_point);
          break;
        }
        default:
          return Fail("invalid escape");
      }
    }
    return Fail("unterminated string");
  }

  bool ParseObject(JsonValue* out, uint32_t depth) {
    if (!Consume('{')) {
      return false;
    }
    out->type = JsonValue::Type::kObject;
    out->object.clear();
    SkipWhitespace();
    if (index_ < text_.size() && text_[index_] == '}') {
      ++index_;
      return true;
    }
    for (;;) {
      SkipWhitespace();
      JsonMember member;
      member.value.type = JsonValue::Type::kString;
      if (!ParseString(&member.key)) {
        return false;
      }
      for (const JsonMember& existing : out->object) {
        if (existing.key == member.key) {
          return Fail("duplicate object key");
        }
      }
      SkipWhitespace();
      if (!Consume(':')) {
        return false;
      }
      SkipWhitespace();
      if (!ParseValue(&member.value, depth + 1)) {
        return false;
      }
      out->object.push_back(std::move(member));
      SkipWhitespace();
      if (index_ < text_.size() && text_[index_] == ',') {
        ++index_;
        continue;
      }
      return Consume('}');
    }
  }

  bool ParseArray(JsonValue* out, uint32_t depth) {
    if (!Consume('[')) {
      return false;
    }
    out->type = JsonValue::Type::kArray;
    out->array.clear();
    SkipWhitespace();
    if (index_ < text_.size() && text_[index_] == ']') {
      ++index_;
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
      if (index_ < text_.size() && text_[index_] == ',') {
        ++index_;
        continue;
      }
      return Consume(']');
    }
  }

  std::string_view text_;
  JsonParseLimits limits_;
  size_t index_ = 0;
  size_t value_count_ = 0;
  std::string error_;
};

void AppendJsonString(std::string_view value, std::string* out) {
  out->push_back('"');
  for (const unsigned char character : value) {
    switch (character) {
      case '"':
        out->append("\\\"");
        break;
      case '\\':
        out->append("\\\\");
        break;
      case '\b':
        out->append("\\b");
        break;
      case '\f':
        out->append("\\f");
        break;
      case '\n':
        out->append("\\n");
        break;
      case '\r':
        out->append("\\r");
        break;
      case '\t':
        out->append("\\t");
        break;
      default:
        if (character < 0x20u) {
          out->append("\\u00");
          out->push_back(kHexDigits[(character >> 4u) & 0x0Fu]);
          out->push_back(kHexDigits[character & 0x0Fu]);
        } else {
          out->push_back(static_cast<char>(character));
        }
        break;
    }
  }
  out->push_back('"');
}

void AppendJson(const JsonValue& value, std::string* out) {
  switch (value.type) {
    case JsonValue::Type::kNull:
      out->append("null");
      return;
    case JsonValue::Type::kBool:
      out->append(value.boolean ? "true" : "false");
      return;
    case JsonValue::Type::kNumber:
      if (!value.number_text.empty()) {
        out->append(value.number_text);
      } else if (!std::isfinite(value.number)) {
        out->append("null");
      } else {
        char buffer[64] = {};
        std::snprintf(buffer, sizeof(buffer), "%.17g", value.number);
        out->append(buffer);
      }
      return;
    case JsonValue::Type::kString:
      AppendJsonString(value.string, out);
      return;
    case JsonValue::Type::kArray:
      out->push_back('[');
      for (size_t index = 0; index < value.array.size(); ++index) {
        if (index != 0) {
          out->push_back(',');
        }
        AppendJson(value.array[index], out);
      }
      out->push_back(']');
      return;
    case JsonValue::Type::kObject:
      out->push_back('{');
      for (size_t index = 0; index < value.object.size(); ++index) {
        if (index != 0) {
          out->push_back(',');
        }
        AppendJsonString(value.object[index].key, out);
        out->push_back(':');
        AppendJson(value.object[index].value, out);
      }
      out->push_back('}');
      return;
  }
}

bool ParseIntegerText(std::string_view text, int64_t* out) {
  if (text.empty()) {
    return false;
  }
  int64_t value = 0;
  const char* begin = text.data();
  const char* end = text.data() + text.size();
  const std::from_chars_result result = std::from_chars(begin, end, value);
  if (result.ec != std::errc() || result.ptr != end) {
    return false;
  }
  *out = value;
  return true;
}

}  // namespace

JsonValue::JsonValue(std::nullptr_t) { type = Type::kNull; }

JsonValue::JsonValue(bool value) : type(Type::kBool), boolean(value) {}

JsonValue::JsonValue(int32_t value)
    : type(Type::kNumber),
      number(static_cast<double>(value)),
      number_text(std::to_string(value)) {}

JsonValue::JsonValue(int64_t value)
    : type(Type::kNumber),
      number(static_cast<double>(value)),
      number_text(std::to_string(value)) {}

JsonValue::JsonValue(uint32_t value)
    : type(Type::kNumber),
      number(static_cast<double>(value)),
      number_text(std::to_string(value)) {}

JsonValue::JsonValue(uint64_t value)
    : type(Type::kNumber),
      number(static_cast<double>(value)),
      number_text(std::to_string(value)) {}

JsonValue::JsonValue(double value)
    : type(Type::kNumber), number(value) {}

JsonValue::JsonValue(const char* value)
    : type(Type::kString), string(value == nullptr ? "" : value) {}

JsonValue::JsonValue(std::string value)
    : type(Type::kString), string(std::move(value)) {}

JsonValue::JsonValue(std::string_view value)
    : type(Type::kString), string(value) {}

JsonValue JsonValue::Array(std::initializer_list<JsonValue> values) {
  JsonValue result;
  result.type = Type::kArray;
  result.array.assign(values.begin(), values.end());
  return result;
}

JsonValue JsonValue::Object(
    std::initializer_list<std::pair<std::string, JsonValue>> members) {
  JsonValue result;
  result.type = Type::kObject;
  result.object.reserve(members.size());
  for (const auto& member : members) {
    JsonMember item;
    item.key = member.first;
    item.value = member.second;
    result.object.push_back(std::move(item));
  }
  return result;
}

const JsonValue* JsonValue::Find(std::string_view key) const {
  for (const JsonMember& member : object) {
    if (member.key == key) {
      return &member.value;
    }
  }
  return nullptr;
}

JsonValue* JsonValue::FindMutable(std::string_view key) {
  for (JsonMember& member : object) {
    if (member.key == key) {
      return &member.value;
    }
  }
  return nullptr;
}

void JsonValue::Set(std::string key, JsonValue value) {
  for (JsonMember& member : object) {
    if (member.key == key) {
      member.value = std::move(value);
      return;
    }
  }
  JsonMember member;
  member.key = std::move(key);
  member.value = std::move(value);
  object.push_back(std::move(member));
}

bool ParseJson(std::string_view text, JsonValue* out, std::string* error,
               const JsonParseLimits& limits) {
  if (out == nullptr) {
    if (error != nullptr) {
      *error = "missing output";
    }
    return false;
  }
  *out = JsonValue{};
  if (error != nullptr) {
    error->clear();
  }
  Parser parser(text, limits);
  return parser.Parse(out, error);
}

std::string SerializeJson(const JsonValue& value) {
  std::string out;
  AppendJson(value, &out);
  return out;
}

const JsonValue* FindMember(const JsonValue& object, std::string_view key) {
  return object.Find(key);
}

bool GetString(const JsonValue& object, std::string_view key,
               std::string* out) {
  const JsonValue* value = object.Find(key);
  if (value == nullptr || !value->IsString()) {
    return false;
  }
  *out = value->string;
  return true;
}

bool GetBool(const JsonValue& object, std::string_view key, bool* out) {
  const JsonValue* value = object.Find(key);
  if (value == nullptr || !value->IsBool()) {
    return false;
  }
  *out = value->boolean;
  return true;
}

bool GetInt64(const JsonValue& object, std::string_view key, int64_t* out) {
  const JsonValue* value = object.Find(key);
  if (value == nullptr || !value->IsNumber()) {
    return false;
  }
  if (!value->number_text.empty()) {
    return ParseIntegerText(value->number_text, out);
  }
  if (!std::isfinite(value->number) ||
      value->number < static_cast<double>(std::numeric_limits<int64_t>::min()) ||
      value->number > static_cast<double>(std::numeric_limits<int64_t>::max()) ||
      std::floor(value->number) != value->number) {
    return false;
  }
  *out = static_cast<int64_t>(value->number);
  return true;
}

bool GetUInt64(const JsonValue& object, std::string_view key, uint64_t* out) {
  const JsonValue* value = object.Find(key);
  if (value == nullptr || !value->IsNumber()) {
    return false;
  }
  if (!value->number_text.empty()) {
    if (value->number_text.size() > 1 && value->number_text[0] == '-') {
      return false;
    }
    uint64_t parsed = 0;
    const char* begin = value->number_text.data();
    const char* end = begin + value->number_text.size();
    const std::from_chars_result result = std::from_chars(begin, end, parsed);
    if (result.ec != std::errc() || result.ptr != end) {
      return false;
    }
    *out = parsed;
    return true;
  }
  if (!std::isfinite(value->number) || value->number < 0.0 ||
      value->number > static_cast<double>(std::numeric_limits<uint64_t>::max()) ||
      std::floor(value->number) != value->number) {
    return false;
  }
  *out = static_cast<uint64_t>(value->number);
  return true;
}

}  // namespace wenyi::mcp
