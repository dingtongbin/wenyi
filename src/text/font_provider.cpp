// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "text/font_provider.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <sstream>
#include <system_error>

namespace wenyi {
namespace {

bool HasFontExtension(const std::filesystem::path& path) {
  std::string extension = path.extension().string();
  std::transform(extension.begin(), extension.end(), extension.begin(),
                 [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
  return extension == ".ttf" || extension == ".otf" || extension == ".ttc";
}

bool IsRegularFile(const std::string& path) {
  std::error_code error;
  return std::filesystem::is_regular_file(std::filesystem::path(path), error) && !error;
}

void AppendUnique(std::vector<std::string>* paths, std::string path) {
  if (path.empty() || !IsRegularFile(path)) {
    return;
  }
  if (std::find(paths->begin(), paths->end(), path) == paths->end()) {
    paths->push_back(std::move(path));
  }
}

std::string EscapeJson(const std::string& input) {
  std::string out;
  out.reserve(input.size() + 8);
  for (const unsigned char ch : input) {
    switch (ch) {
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
        if (ch < 0x20) {
          static const char kHex[] = "0123456789abcdef";
          out += "\\u00";
          out += kHex[(ch >> 4) & 0x0f];
          out += kHex[ch & 0x0f];
        } else {
          out += static_cast<char>(ch);
        }
        break;
    }
  }
  return out;
}

void AppendStringArray(std::ostringstream& out, const std::vector<std::string>& values) {
  out << "[";
  for (size_t index = 0; index < values.size(); ++index) {
    if (index != 0) {
      out << ",";
    }
    out << "\"" << EscapeJson(values[index]) << "\"";
  }
  out << "]";
}

}  // namespace

FontProvider DiscoverFontProvider(std::string_view font_dir,
                                  const std::vector<std::string>& system_candidates) {
  FontProvider provider;
  provider.font_dir = std::string(font_dir);
  provider.font_dir_configured = !font_dir.empty();
  provider.system_candidates = system_candidates;

  if (provider.font_dir_configured) {
    std::error_code error;
    const std::filesystem::path directory(provider.font_dir);
    if (!std::filesystem::is_directory(directory, error) || error) {
      provider.font_dir_error = error ? error.message() : "font_dir is not a directory";
    } else {
      std::vector<std::string> discovered;
      std::filesystem::directory_iterator iterator(directory, error);
      if (error) {
        provider.font_dir_error = error.message();
      } else {
        for (const std::filesystem::directory_entry& entry : iterator) {
          if (!entry.is_regular_file(error) || error) {
            error.clear();
            continue;
          }
          if (HasFontExtension(entry.path())) {
            discovered.push_back(entry.path().generic_string());
          }
        }
        std::sort(discovered.begin(), discovered.end());
        for (std::string& path : discovered) {
          AppendUnique(&provider.font_dir_paths, std::move(path));
        }
        provider.font_dir_available = true;
      }
    }
  }

  for (const std::string& candidate : system_candidates) {
    AppendUnique(&provider.system_paths, candidate);
  }
  for (const std::string& path : provider.font_dir_paths) {
    AppendUnique(&provider.fallback_paths, path);
  }
  for (const std::string& path : provider.system_paths) {
    AppendUnique(&provider.fallback_paths, path);
  }
  return provider;
}

std::string FontProviderJson(const FontProvider& provider) {
  std::ostringstream out;
  out << "{\n";
  out << "  \"font_dir\":\"" << EscapeJson(provider.font_dir) << "\",\n";
  out << "  \"font_dir_configured\":" << (provider.font_dir_configured ? "true" : "false")
      << ",\n";
  out << "  \"font_dir_available\":" << (provider.font_dir_available ? "true" : "false") << ",\n";
  out << "  \"font_dir_error\":\"" << EscapeJson(provider.font_dir_error) << "\",\n";
  out << "  \"font_dir_paths\":";
  AppendStringArray(out, provider.font_dir_paths);
  out << ",\n  \"system_candidates\":";
  AppendStringArray(out, provider.system_candidates);
  out << ",\n  \"system_paths\":";
  AppendStringArray(out, provider.system_paths);
  out << ",\n  \"fallback_paths\":";
  AppendStringArray(out, provider.fallback_paths);
  out << ",\n  \"color_emoji\":{\"wired\":" << (provider.color_emoji ? "true" : "false")
      << ",\"status\":\"" << EscapeJson(provider.color_emoji_status) << "\"},\n";
  out << "  \"capabilities\":{\"font_dir\":" << (provider.font_dir_available ? "true" : "false")
      << ",\"system_fallback\":" << (!provider.system_paths.empty() ? "true" : "false")
      << ",\"color_emoji\":" << (provider.color_emoji ? "true" : "false") << "}\n";
  out << "}\n";
  return out.str();
}

}  // namespace wenyi
