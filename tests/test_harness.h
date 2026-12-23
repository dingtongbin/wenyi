// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <iostream>
#include <string>
#include <string_view>

namespace wenyi_test {

struct JsonSummary {
  bool valid = false;
  bool root_object = false;
  bool has_data_object = false;
  bool has_truncated = false;
  bool truncated = false;
};

namespace detail {

class JsonParser {
 public:
  explicit JsonParser(std::string_view text) : text_(text) {}

  bool ParseRoot(JsonSummary* out) {
    SkipWhitespace();
    if (pos_ >= text_.size() || text_[pos_] != '{') {
      return false;
    }
    JsonSummary summary;
    summary.root_object = true;
    ++pos_;
    SkipWhitespace();
    if (Consume('}')) {
      SkipWhitespace();
      if (pos_ != text_.size()) {
        return false;
      }
      summary.valid = true;
      *out = summary;
      return true;
    }
    for (;;) {
      SkipWhitespace();
      std::string key;
      if (!ParseString(&key)) {
        return false;
      }
      SkipWhitespace();
      if (!Consume(':')) {
        return false;
      }
      JsonKind kind = JsonKind::kNull;
      bool bool_value = false;
      if (!ParseValue(1, &kind, &bool_value)) {
        return false;
      }
      if (key == "truncated") {
        if (kind != JsonKind::kBool) {
          return false;
        }
        summary.has_truncated = true;
        summary.truncated = bool_value;
      } else if (key == "data") {
        summary.has_data_object = kind == JsonKind::kObject;
      }
      SkipWhitespace();
      if (Consume('}')) {
        SkipWhitespace();
        if (pos_ != text_.size()) {
          return false;
        }
        summary.valid = true;
        *out = summary;
        return true;
      }
      if (!Consume(',')) {
        return false;
      }
    }
  }

 private:
  enum class JsonKind { kNull, kBool, kNumber, kString, kArray, kObject };

  void SkipWhitespace() {
    while (pos_ < text_.size()) {
      const char character = text_[pos_];
      if (character != ' ' && character != '\t' && character != '\n' && character != '\r') {
        break;
      }
      ++pos_;
    }
  }

  bool Consume(char expected) {
    if (pos_ < text_.size() && text_[pos_] == expected) {
      ++pos_;
      return true;
    }
    return false;
  }

  bool ParseLiteral(std::string_view literal) {
    if (text_.substr(pos_, literal.size()) != literal) {
      return false;
    }
    pos_ += literal.size();
    return true;
  }

  static int HexDigit(char character) {
    if (character >= '0' && character <= '9') {
      return character - '0';
    }
    if (character >= 'a' && character <= 'f') {
      return 10 + (character - 'a');
    }
    if (character >= 'A' && character <= 'F') {
      return 10 + (character - 'A');
    }
    return -1;
  }

  bool ParseString(std::string* out) {
    if (!Consume('"')) {
      return false;
    }
    if (out != nullptr) {
      out->clear();
    }
    for (;;) {
      if (pos_ >= text_.size()) {
        return false;
      }
      const unsigned char character = static_cast<unsigned char>(text_[pos_++]);
      if (character == '"') {
        return true;
      }
      if (character < 0x20u) {
        return false;
      }
      if (character != '\\') {
        if (out != nullptr) {
          out->push_back(static_cast<char>(character));
        }
        continue;
      }
      if (pos_ >= text_.size()) {
        return false;
      }
      const char escape = text_[pos_++];
      char decoded = 0;
      switch (escape) {
        case '"':
        case '\\':
        case '/':
          decoded = escape;
          break;
        case 'b':
          decoded = '\b';
          break;
        case 'f':
          decoded = '\f';
          break;
        case 'n':
          decoded = '\n';
          break;
        case 'r':
          decoded = '\r';
          break;
        case 't':
          decoded = '\t';
          break;
        case 'u': {
          if (pos_ + 4 > text_.size()) {
            return false;
          }
          int value = 0;
          for (int index = 0; index < 4; ++index) {
            const int digit = HexDigit(text_[pos_ + static_cast<size_t>(index)]);
            if (digit < 0) {
              return false;
            }
            value = value * 16 + digit;
          }
          pos_ += 4;
          decoded = value < 0x80 ? static_cast<char>(value) : '?';
          break;
        }
        default:
          return false;
      }
      if (out != nullptr) {
        out->push_back(decoded);
      }
    }
  }

  bool ParseNumber() {
    if (Consume('-') && pos_ >= text_.size()) {
      return false;
    }
    if (pos_ >= text_.size()) {
      return false;
    }
    if (text_[pos_] == '0') {
      ++pos_;
    } else if (text_[pos_] >= '1' && text_[pos_] <= '9') {
      while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
        ++pos_;
      }
    } else {
      return false;
    }
    if (pos_ < text_.size() && text_[pos_] == '.') {
      ++pos_;
      if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9') {
        return false;
      }
      while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
        ++pos_;
      }
    }
    if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
      ++pos_;
      if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) {
        ++pos_;
      }
      if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9') {
        return false;
      }
      while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
        ++pos_;
      }
    }
    return true;
  }

  bool ParseObject(int depth) {
    if (depth > 256 || !Consume('{')) {
      return false;
    }
    SkipWhitespace();
    if (Consume('}')) {
      return true;
    }
    for (;;) {
      SkipWhitespace();
      if (!ParseString(nullptr)) {
        return false;
      }
      SkipWhitespace();
      if (!Consume(':')) {
        return false;
      }
      JsonKind kind = JsonKind::kNull;
      if (!ParseValue(depth + 1, &kind, nullptr)) {
        return false;
      }
      SkipWhitespace();
      if (Consume('}')) {
        return true;
      }
      if (!Consume(',')) {
        return false;
      }
    }
  }

  bool ParseArray(int depth) {
    if (depth > 256 || !Consume('[')) {
      return false;
    }
    SkipWhitespace();
    if (Consume(']')) {
      return true;
    }
    for (;;) {
      JsonKind kind = JsonKind::kNull;
      if (!ParseValue(depth + 1, &kind, nullptr)) {
        return false;
      }
      SkipWhitespace();
      if (Consume(']')) {
        return true;
      }
      if (!Consume(',')) {
        return false;
      }
    }
  }

  bool ParseValue(int depth, JsonKind* out_kind, bool* out_bool) {
    SkipWhitespace();
    if (pos_ >= text_.size()) {
      return false;
    }
    const char character = text_[pos_];
    switch (character) {
      case '{':
        if (!ParseObject(depth)) {
          return false;
        }
        *out_kind = JsonKind::kObject;
        return true;
      case '[':
        if (!ParseArray(depth)) {
          return false;
        }
        *out_kind = JsonKind::kArray;
        return true;
      case '"':
        if (!ParseString(nullptr)) {
          return false;
        }
        *out_kind = JsonKind::kString;
        return true;
      case 't':
        if (!ParseLiteral("true")) {
          return false;
        }
        if (out_bool != nullptr) {
          *out_bool = true;
        }
        *out_kind = JsonKind::kBool;
        return true;
      case 'f':
        if (!ParseLiteral("false")) {
          return false;
        }
        if (out_bool != nullptr) {
          *out_bool = false;
        }
        *out_kind = JsonKind::kBool;
        return true;
      case 'n':
        if (!ParseLiteral("null")) {
          return false;
        }
        *out_kind = JsonKind::kNull;
        return true;
      default:
        if (character != '-' && (character < '0' || character > '9')) {
          return false;
        }
        if (!ParseNumber()) {
          return false;
        }
        *out_kind = JsonKind::kNumber;
        return true;
    }
  }

  std::string_view text_;
  size_t pos_ = 0;
};

}  // namespace detail

inline JsonSummary ParseJsonSummary(std::string_view text) {
  JsonSummary summary;
  detail::JsonParser parser(text);
  parser.ParseRoot(&summary);
  return summary;
}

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
