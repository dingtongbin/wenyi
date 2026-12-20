// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cctype>
#include <string>
#include <string_view>

namespace wenyi {

// Translates the public wenyi dialog filter syntax (platform wildcard patterns
// such as "*.zip;*.tar" or "*.*") into SDL3's SDL_DialogFileFilter pattern
// syntax (bare extensions such as "zip;tar", or a single "*" for all files).
// SDL3 rejects '*' inside patterns, so passing the documented wenyi syntax
// through verbatim makes every filtered native dialog fail with filelist=null.
inline std::string Sdl3DialogFilterPattern(std::string_view pattern) {
  std::string result;
  size_t start = 0;
  while (start <= pattern.size()) {
    size_t end = pattern.find(';', start);
    if (end == std::string_view::npos) {
      end = pattern.size();
    }
    std::string token(pattern.substr(start, end - start));
    size_t begin = 0;
    while (begin < token.size() && std::isspace(static_cast<unsigned char>(token[begin])) != 0) {
      ++begin;
    }
    size_t finish = token.size();
    while (finish > begin &&
           std::isspace(static_cast<unsigned char>(token[finish - 1])) != 0) {
      --finish;
    }
    token = token.substr(begin, finish - begin);
    if (!token.empty()) {
      if (token == "*" || token == "*.*") {
        return "*";
      }
      if (token.size() >= 2 && token[0] == '*' && token[1] == '.') {
        token.erase(0, 2);
      }
      std::string cleaned;
      cleaned.reserve(token.size());
      for (char ch : token) {
        const unsigned char uch = static_cast<unsigned char>(ch);
        if (std::isalnum(uch) != 0 || ch == '-' || ch == '_' || ch == '.') {
          cleaned.push_back(ch);
        }
      }
      if (!cleaned.empty()) {
        if (!result.empty()) {
          result.push_back(';');
        }
        result += cleaned;
      }
    }
    if (end == pattern.size()) {
      break;
    }
    start = end + 1;
  }
  return result.empty() ? "*" : result;
}

}  // namespace wenyi
