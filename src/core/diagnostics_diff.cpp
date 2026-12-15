// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Structured snapshot diff and in-memory image diff. Both are pure functions:
// they never read live framework state and never write files.
#include "wenyi/wenyi_diagnostics.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/internal.h"
#include "core/json_reader.h"
#include "core/json_writer.h"
#include "core/sha256.h"

namespace wenyi {
namespace {

using diag::JsonValue;
using diag::JsonWriter;

constexpr size_t kMaxDiffChanges = 4096;
constexpr uint32_t kMaxImageDifferences = 64;

struct DiffEntry {
  std::string path;
  std::string kind;
  std::string before;
  std::string after;
};

bool IgnoredPath(std::string_view path, const std::vector<std::string>& ignores) {
  for (const std::string& ignore : ignores) {
    if (ignore == path) {
      return true;
    }
    if (ignore.size() > 3 && ignore.compare(ignore.size() - 3, 3, "/**") == 0) {
      const std::string_view prefix(ignore.data(), ignore.size() - 3);
      if (path.size() >= prefix.size() && path.substr(0, prefix.size()) == prefix &&
          (path.size() == prefix.size() || path[prefix.size()] == '/')) {
        return true;
      }
    }
  }
  return false;
}

std::string SerializeValue(const JsonValue& value) {
  JsonWriter out;
  diag::AppendJson(out, value, 1u << 20);
  return out.Take();
}

void AddChange(std::vector<DiffEntry>* changes, size_t* total, std::string path, const char* kind,
               std::string before, std::string after) {
  ++*total;
  if (changes->size() >= kMaxDiffChanges) {
    return;
  }
  DiffEntry entry;
  entry.path = std::move(path);
  entry.kind = kind;
  entry.before = std::move(before);
  entry.after = std::move(after);
  changes->push_back(std::move(entry));
}

void DiffValues(const JsonValue& before, const JsonValue& after, const std::string& path,
                const std::vector<std::string>& ignores, std::vector<DiffEntry>* changes,
                size_t* total) {
  if (IgnoredPath(path, ignores)) {
    return;
  }
  if (before.type != after.type) {
    AddChange(changes, total, path, "changed", SerializeValue(before), SerializeValue(after));
    return;
  }
  switch (before.type) {
    case JsonValue::Type::kNull:
    case JsonValue::Type::kBool:
    case JsonValue::Type::kNumber:
    case JsonValue::Type::kString:
      if (!diag::JsonEqual(before, after)) {
        AddChange(changes, total, path, "changed", SerializeValue(before), SerializeValue(after));
      }
      return;
    case JsonValue::Type::kArray: {
      if (before.array.size() != after.array.size()) {
        AddChange(changes, total, path, "length", std::to_string(before.array.size()),
                  std::to_string(after.array.size()));
      }
      const size_t count = std::min(before.array.size(), after.array.size());
      for (size_t index = 0; index < count; ++index) {
        DiffValues(before.array[index], after.array[index],
                   path + "/" + std::to_string(index), ignores, changes, total);
      }
      return;
    }
    case JsonValue::Type::kObject: {
      std::vector<std::string> keys;
      keys.reserve(before.object.size() + after.object.size());
      for (const diag::JsonMember& member : before.object) {
        keys.push_back(member.key);
      }
      for (const diag::JsonMember& member : after.object) {
        if (std::find(keys.begin(), keys.end(), member.key) == keys.end()) {
          keys.push_back(member.key);
        }
      }
      std::sort(keys.begin(), keys.end());
      for (const std::string& key : keys) {
        const JsonValue* before_value = before.Find(key);
        const JsonValue* after_value = after.Find(key);
        const std::string child = path + "/" + diag::JsonPointerEscape(key);
        if (before_value == nullptr) {
          AddChange(changes, total, child, "added", "null", SerializeValue(*after_value));
        } else if (after_value == nullptr) {
          AddChange(changes, total, child, "removed", SerializeValue(*before_value), "null");
        } else {
          DiffValues(*before_value, *after_value, child, ignores, changes, total);
        }
      }
      return;
    }
  }
}

uint32_t ReadLe16(const std::vector<uint8_t>& data, size_t offset) {
  return static_cast<uint32_t>(data[offset]) |
         (static_cast<uint32_t>(data[offset + 1]) << 8u);
}

uint32_t ReadLe32(const std::vector<uint8_t>& data, size_t offset) {
  return static_cast<uint32_t>(data[offset]) |
         (static_cast<uint32_t>(data[offset + 1]) << 8u) |
         (static_cast<uint32_t>(data[offset + 2]) << 16u) |
         (static_cast<uint32_t>(data[offset + 3]) << 24u);
}

struct RawImage {
  std::vector<uint8_t> rgba;
  uint32_t width = 0;
  uint32_t height = 0;
};

bool LoadBmp(const char* path, RawImage* out) {
  if (path == nullptr || out == nullptr) {
    return false;
  }
  std::ifstream file(path, std::ios::binary);
  if (!file.good()) {
    return false;
  }
  std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)),
                            std::istreambuf_iterator<char>());
  if (data.size() < 54 || data[0] != 'B' || data[1] != 'M') {
    return false;
  }
  const uint32_t data_offset = ReadLe32(data, 10);
  const uint32_t header_size = ReadLe32(data, 14);
  if (header_size < 40 || data.size() < 14u + header_size) {
    return false;
  }
  const int32_t signed_width = static_cast<int32_t>(ReadLe32(data, 18));
  const int32_t signed_height = static_cast<int32_t>(ReadLe32(data, 22));
  const uint32_t planes = ReadLe16(data, 26);
  const uint32_t bits = ReadLe16(data, 28);
  const uint32_t compression = ReadLe32(data, 30);
  if (signed_width <= 0 || signed_height == 0 || signed_width > 16384 ||
      signed_height < -16384 || signed_height > 16384 ||
      planes != 1 || (bits != 24 && bits != 32) || compression != 0) {
    return false;
  }
  const uint32_t width = static_cast<uint32_t>(signed_width);
  const uint32_t rows = static_cast<uint32_t>(signed_height > 0 ? signed_height : -signed_height);
  const bool top_down = signed_height < 0;
  const uint64_t row_stride = ((static_cast<uint64_t>(width) * bits + 31u) / 32u) * 4u;
  if (data_offset > data.size() ||
      row_stride * rows > static_cast<uint64_t>(data.size()) - data_offset) {
    return false;
  }
  out->width = width;
  out->height = rows;
  try {
    out->rgba.assign(static_cast<size_t>(width) * rows * 4u, 255);
  } catch (...) {
    return false;
  }
  for (uint32_t y = 0; y < rows; ++y) {
    const uint32_t source_y = top_down ? y : rows - 1u - y;
    const uint8_t* row = data.data() + data_offset + static_cast<size_t>(source_y) * row_stride;
    uint8_t* target = out->rgba.data() + static_cast<size_t>(y) * width * 4u;
    for (uint32_t x = 0; x < width; ++x) {
      const uint8_t* pixel = row + static_cast<size_t>(x) * (bits / 8u);
      target[x * 4u] = pixel[2];
      target[x * 4u + 1] = pixel[1];
      target[x * 4u + 2] = pixel[0];
      target[x * 4u + 3] = bits == 32 ? pixel[3] : 255;
    }
  }
  return true;
}

std::string ImageDiffDocument(const uint8_t* first, uint32_t first_width, uint32_t first_height,
                              uint32_t first_stride, const uint8_t* second,
                              uint32_t second_width, uint32_t second_height,
                              uint32_t second_stride, uint32_t tolerance,
                              const char* source) {
  const bool same_size = first_width == second_width && first_height == second_height;
  const bool valid = same_size && first != nullptr && second != nullptr && first_width > 0 &&
                     first_height > 0 && first_stride >= first_width * 4u &&
                     second_stride >= second_width * 4u;
  uint64_t diff_pixels = 0;
  uint64_t large_pixels = 0;
  uint64_t total_error = 0;
  uint32_t max_error = 0;
  uint64_t compared = 0;
  std::vector<std::string> differences;
  if (valid) {
    const uint64_t pixels = static_cast<uint64_t>(first_width) * first_height;
    for (uint64_t index = 0; index < pixels; ++index) {
      const uint32_t x = static_cast<uint32_t>(index % first_width);
      const uint32_t y = static_cast<uint32_t>(index / first_width);
      const uint8_t* a = first + static_cast<size_t>(y) * first_stride + x * 4u;
      const uint8_t* b = second + static_cast<size_t>(y) * second_stride + x * 4u;
      uint32_t pixel_error = 0;
      for (uint32_t channel = 0; channel < 4; ++channel) {
        const uint32_t delta = a[channel] > b[channel]
                                   ? static_cast<uint32_t>(a[channel] - b[channel])
                                   : static_cast<uint32_t>(b[channel] - a[channel]);
        pixel_error = std::max(pixel_error, delta);
        total_error += delta;
      }
      max_error = std::max(max_error, pixel_error);
      ++compared;
      if (pixel_error != 0) {
        ++diff_pixels;
      }
      if (pixel_error > tolerance) {
        ++large_pixels;
      }
      if (pixel_error != 0 && differences.size() < kMaxImageDifferences) {
        JsonWriter item;
        item.BeginObject();
        item.Key("x");
        item.UInt(x);
        item.Key("y");
        item.UInt(y);
        item.Key("before");
        item.BeginArray();
        for (uint32_t channel = 0; channel < 4; ++channel) {
          item.UInt(a[channel]);
        }
        item.EndArray();
        item.Key("after");
        item.BeginArray();
        for (uint32_t channel = 0; channel < 4; ++channel) {
          item.UInt(b[channel]);
        }
        item.EndArray();
        item.Key("max_channel_error");
        item.UInt(pixel_error);
        item.EndObject();
        differences.push_back(item.Take());
      }
    }
  }
  const double mean_error =
      compared == 0 ? 0.0 : static_cast<double>(total_error) / static_cast<double>(compared * 4u);
  const size_t first_bytes =
      first == nullptr ? 0 : static_cast<size_t>(first_stride) * first_height;
  const size_t second_bytes =
      second == nullptr ? 0 : static_cast<size_t>(second_stride) * second_height;
  JsonWriter writer;
  writer.BeginObject();
  writer.Key("schema");
  writer.String("wenyi.image.diff");
  writer.Key("schema_version");
  writer.UInt(WY_DEBUG_PROTOCOL_VERSION);
  writer.Key("kind");
  writer.String("image");
  writer.Key("source");
  writer.String(source);
  writer.Key("available");
  writer.Bool(valid);
  if (!valid) {
    writer.Key("unavailable_reason");
    writer.String(same_size ? "invalid-image" : "size-mismatch");
  }
  writer.Key("width");
  if (valid) {
    writer.UInt(first_width);
  } else {
    writer.Null();
  }
  writer.Key("height");
  if (valid) {
    writer.UInt(first_height);
  } else {
    writer.Null();
  }
  writer.Key("tolerance");
  writer.UInt(tolerance);
  writer.Key("equal");
  writer.Bool(valid && large_pixels == 0 && diff_pixels == 0);
  writer.Key("max_error");
  writer.UInt(max_error);
  writer.Key("mean_error");
  writer.Double(mean_error);
  writer.Key("diff_pixels");
  writer.UInt(diff_pixels);
  writer.Key("large_error_pixels");
  writer.UInt(large_pixels);
  writer.Key("before_sha256");
  writer.String(diag::Sha256Hex(std::string_view(
      reinterpret_cast<const char*>(first == nullptr ? "" : reinterpret_cast<const char*>(first)),
      first_bytes)));
  writer.Key("after_sha256");
  writer.String(diag::Sha256Hex(std::string_view(
      reinterpret_cast<const char*>(second == nullptr ? "" : reinterpret_cast<const char*>(second)),
      second_bytes)));
  writer.Key("differences");
  writer.BeginArray();
  for (const std::string& difference : differences) {
    writer.Literal(difference);
  }
  writer.EndArray();
  writer.Key("truncated");
  writer.Bool(diff_pixels > differences.size());
  writer.EndObject();
  return writer.Take();
}

}  // namespace
}  // namespace wenyi

extern "C" {

wy_status wy_diagnostics_diff_json(const wy_diff_desc* desc, wy_buffer** out) {
  if (out != nullptr) {
    *out = nullptr;
  }
  if (desc == nullptr || out == nullptr || desc->struct_size < WY_DIFF_DESC_MIN_SIZE ||
      desc->flags != 0 || desc->reserved != 0 || desc->before_json == nullptr ||
      desc->after_json == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (desc->ignore_count > 64 || (desc->ignore_count != 0 && desc->ignore_paths == nullptr)) {
    return WY_ERR_LIMIT;
  }
  const size_t before_size =
      desc->before_size == 0 ? wenyi::BoundedCStringLength(desc->before_json)
                             : static_cast<size_t>(desc->before_size);
  const size_t after_size = desc->after_size == 0 ? wenyi::BoundedCStringLength(desc->after_json)
                                                  : static_cast<size_t>(desc->after_size);
  if (before_size > (16u << 20) || after_size > (16u << 20)) {
    return WY_ERR_LIMIT;
  }
  const std::string_view before_text(desc->before_json, before_size);
  const std::string_view after_text(desc->after_json, after_size);
  wenyi::diag::JsonValue before;
  wenyi::diag::JsonValue after;
  std::string parse_error;
  if (!wenyi::diag::ParseJson(before_text, &before, &parse_error) ||
      !wenyi::diag::ParseJson(after_text, &after, &parse_error)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  std::vector<std::string> ignores;
  ignores.reserve(desc->ignore_count);
  for (uint32_t index = 0; index < desc->ignore_count; ++index) {
    const char* ignore = desc->ignore_paths[index];
    if (ignore == nullptr) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    ignores.emplace_back(ignore);
  }
  std::vector<wenyi::DiffEntry> changes;
  size_t total = 0;
  wenyi::DiffValues(before, after, "", ignores, &changes, &total);
  wenyi::diag::JsonWriter writer;
  writer.BeginObject();
  writer.Key("schema");
  writer.String("wenyi.diff");
  writer.Key("schema_version");
  writer.UInt(WY_DEBUG_PROTOCOL_VERSION);
  writer.Key("kind");
  writer.String("structured");
  writer.Key("equal");
  writer.Bool(total == 0);
  writer.Key("change_count");
  writer.UInt(total);
  writer.Key("emitted_changes");
  writer.UInt(changes.size());
  writer.Key("truncated");
  writer.Bool(total > changes.size());
  writer.Key("before_sha256");
  writer.String(wenyi::diag::Sha256Hex(before_text));
  writer.Key("after_sha256");
  writer.String(wenyi::diag::Sha256Hex(after_text));
  writer.Key("changes");
  writer.BeginArray();
  for (const wenyi::DiffEntry& entry : changes) {
    writer.BeginObject();
    writer.Key("path");
    writer.String(entry.path);
    writer.Key("kind");
    writer.String(entry.kind);
    writer.Key("before");
    writer.Literal(entry.before);
    writer.Key("after");
    writer.Literal(entry.after);
    writer.EndObject();
  }
  writer.EndArray();
  writer.EndObject();
  return wenyi::MakeDiagnosticBuffer(writer.Take(), out);
}

wy_status wy_image_diff_json(wy_image* before, wy_image* after, uint32_t tolerance,
                             wy_buffer** out) {
  if (out != nullptr) {
    *out = nullptr;
  }
  if (before == nullptr || after == nullptr || out == nullptr || tolerance > 255) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wenyi::Image& first = before->impl;
  const wenyi::Image& second = after->impl;
  return wenyi::MakeDiagnosticBuffer(
      wenyi::ImageDiffDocument(first.rgba.data(), first.width, first.height, first.stride,
                               second.rgba.data(), second.width, second.height, second.stride,
                               tolerance, "memory"),
      out);
}

wy_status wy_diagnostics_bmp_diff_json(const char* before_path, const char* after_path,
                                       uint32_t tolerance, wy_buffer** out) {
  if (out != nullptr) {
    *out = nullptr;
  }
  if (before_path == nullptr || after_path == nullptr || out == nullptr || tolerance > 255) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wenyi::RawImage first;
  wenyi::RawImage second;
  if (!wenyi::LoadBmp(before_path, &first) || !wenyi::LoadBmp(after_path, &second)) {
    return WY_ERR_IO;
  }
  return wenyi::MakeDiagnosticBuffer(
      wenyi::ImageDiffDocument(first.rgba.data(), first.width, first.height, first.width * 4u,
                               second.rgba.data(), second.width, second.height,
                               second.width * 4u, tolerance, "bmp"),
      out);
}

}  // extern "C"
