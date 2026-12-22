// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "test_harness.h"
#include "wenyi/wenyi.h"

#include "../../src/core/internal.h"
#include "../../src/text/font.h"
#include "../../src/text/font_style.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

void PutU16(std::vector<uint8_t>* data, size_t offset, uint16_t value) {
  (*data)[offset] = static_cast<uint8_t>(value >> 8);
  (*data)[offset + 1] = static_cast<uint8_t>(value & 0xffu);
}

void PutU32(std::vector<uint8_t>* data, size_t offset, uint32_t value) {
  (*data)[offset] = static_cast<uint8_t>(value >> 24);
  (*data)[offset + 1] = static_cast<uint8_t>((value >> 16) & 0xffu);
  (*data)[offset + 2] = static_cast<uint8_t>((value >> 8) & 0xffu);
  (*data)[offset + 3] = static_cast<uint8_t>(value & 0xffu);
}

std::vector<uint8_t> MakeStyleFont(uint16_t weight, uint16_t fs_selection, uint16_t mac_style,
                                   int32_t italic_angle_fixed) {
  constexpr uint16_t kTableCount = 3;
  constexpr size_t kOs2Offset = 12 + kTableCount * 16;
  constexpr size_t kOs2Length = 78;
  constexpr size_t kHeadOffset = kOs2Offset + kOs2Length;
  constexpr size_t kHeadLength = 54;
  constexpr size_t kPostOffset = kHeadOffset + kHeadLength;
  constexpr size_t kPostLength = 32;
  std::vector<uint8_t> data(kPostOffset + kPostLength, 0);
  PutU32(&data, 0, 0x00010000u);
  PutU16(&data, 4, kTableCount);
  PutU32(&data, 12, 0x4F532F32u);  // OS/2
  PutU32(&data, 12 + 8, static_cast<uint32_t>(kOs2Offset));
  PutU32(&data, 12 + 12, static_cast<uint32_t>(kOs2Length));
  PutU32(&data, 28, 0x68656164u);  // head
  PutU32(&data, 28 + 8, static_cast<uint32_t>(kHeadOffset));
  PutU32(&data, 28 + 12, static_cast<uint32_t>(kHeadLength));
  PutU32(&data, 44, 0x706F7374u);  // post
  PutU32(&data, 44 + 8, static_cast<uint32_t>(kPostOffset));
  PutU32(&data, 44 + 12, static_cast<uint32_t>(kPostLength));
  PutU16(&data, kOs2Offset + 4, weight);
  PutU16(&data, kOs2Offset + 62, fs_selection);
  PutU16(&data, kHeadOffset + 44, mac_style);
  PutU32(&data, kPostOffset + 4, static_cast<uint32_t>(italic_angle_fixed));
  return data;
}

void TestFontStyleParsingAndScoring() {
  wenyi::FontStyleInfo style;
  const std::vector<uint8_t> semibold_italic = MakeStyleFont(600, 0x0001u, 0x0002u, -12 * 65536);
  WY_TEST_CHECK(wenyi::ReadSfntStyleInfo(semibold_italic.data(), semibold_italic.size(), &style));
  WY_TEST_CHECK_EQ(style.weight, 600u);
  WY_TEST_CHECK(style.italic);
  WY_TEST_CHECK(!style.oblique);

  const std::vector<uint8_t> bold = MakeStyleFont(700, 0x0020u, 0x0001u, 0);
  WY_TEST_CHECK(wenyi::ReadSfntStyleInfo(bold.data(), bold.size(), &style));
  WY_TEST_CHECK_EQ(style.weight, 700u);
  WY_TEST_CHECK(!style.italic);
  WY_TEST_CHECK(!style.oblique);

  const std::vector<uint8_t> oblique = MakeStyleFont(500, 0x0200u, 0, 0);
  WY_TEST_CHECK(wenyi::ReadSfntStyleInfo(oblique.data(), oblique.size(), &style));
  WY_TEST_CHECK_EQ(style.weight, 500u);
  WY_TEST_CHECK(!style.italic);
  WY_TEST_CHECK(style.oblique);

  // Missing OS/2 weight falls back to the bold flags, and malformed input
  // resets the result to the safe 400 upright default.
  const std::vector<uint8_t> flag_bold = MakeStyleFont(0, 0x0020u, 0, 0);
  WY_TEST_CHECK(wenyi::ReadSfntStyleInfo(flag_bold.data(), flag_bold.size(), &style));
  WY_TEST_CHECK_EQ(style.weight, 700u);
  WY_TEST_CHECK(!wenyi::ReadSfntStyleInfo(nullptr, 0, &style));
  WY_TEST_CHECK_EQ(style.weight, 400u);
  WY_TEST_CHECK(!style.italic && !style.oblique);
  WY_TEST_CHECK(!wenyi::ReadSfntStyleInfo(bold.data(), 8, &style));
  WY_TEST_CHECK_EQ(style.weight, 400u);
  std::vector<uint8_t> bad_table = bold;
  PutU32(&bad_table, 12 + 8, 0xfffffff0u);
  WY_TEST_CHECK(!wenyi::ReadSfntStyleInfo(bad_table.data(), bad_table.size(), &style));

  const wenyi::FontStyleInfo regular;
  const wenyi::FontStyleInfo semibold{600, false, false, {}};
  const wenyi::FontStyleInfo bold_style{700, false, false, {}};
  const wenyi::FontStyleInfo italic{400, true, false, {}};
  const wenyi::FontStyleInfo oblique_style{400, false, true, {}};
  WY_TEST_CHECK(wenyi::FontStyleMatchScore(semibold, bold_style) <
                wenyi::FontStyleMatchScore(semibold, regular));
  WY_TEST_CHECK(wenyi::FontStyleMatchScore(regular, regular) <
                wenyi::FontStyleMatchScore(regular, bold_style));
  WY_TEST_CHECK(wenyi::FontStyleMatchScore(regular, regular) <
                wenyi::FontStyleMatchScore(regular, italic));
  WY_TEST_CHECK(wenyi::FontStyleMatchScore(italic, italic) <
                wenyi::FontStyleMatchScore(italic, regular));
  WY_TEST_CHECK(wenyi::FontStyleMatchScore(italic, italic) <
                wenyi::FontStyleMatchScore(italic, bold_style));
  WY_TEST_CHECK(wenyi::FontStyleMatchScore(italic, oblique_style) <
                wenyi::FontStyleMatchScore(italic, regular));
}

bool ReadFileBytes(const std::string& path, std::vector<uint8_t>* out) {
  std::ifstream stream(std::filesystem::path(path), std::ios::binary);
  if (!stream) {
    return false;
  }
  stream.seekg(0, std::ios::end);
  const std::streamoff length = stream.tellg();
  if (length <= 0 || length > static_cast<std::streamoff>(64u << 20)) {
    return false;
  }
  stream.seekg(0, std::ios::beg);
  out->resize(static_cast<size_t>(length));
  stream.read(reinterpret_cast<char*>(out->data()), static_cast<std::streamsize>(length));
  return stream.good() || stream.gcount() == static_cast<std::streamsize>(length);
}

bool WriteFileBytes(const std::filesystem::path& path, const std::vector<uint8_t>& data) {
  std::ofstream stream(path, std::ios::binary);
  if (!stream) {
    return false;
  }
  stream.write(reinterpret_cast<const char*>(data.data()),
               static_cast<std::streamsize>(data.size()));
  return stream.good();
}

uint16_t ReadU16At(const std::vector<uint8_t>& data, size_t offset) {
  return static_cast<uint16_t>((static_cast<uint16_t>(data[offset]) << 8) | data[offset + 1]);
}

bool FindSfntTable(const std::vector<uint8_t>& data, uint32_t tag, size_t* out_offset,
                   size_t* out_length) {
  if (data.size() < 12 || out_offset == nullptr || out_length == nullptr) {
    return false;
  }
  const uint16_t table_count = ReadU16At(data, 4);
  if (data.size() < 12 + static_cast<size_t>(table_count) * 16) {
    return false;
  }
  for (uint16_t index = 0; index < table_count; ++index) {
    const size_t record = 12 + static_cast<size_t>(index) * 16;
    const uint32_t table_tag = (static_cast<uint32_t>(data[record]) << 24) |
                               (static_cast<uint32_t>(data[record + 1]) << 16) |
                               (static_cast<uint32_t>(data[record + 2]) << 8) | data[record + 3];
    if (table_tag != tag) {
      continue;
    }
    const uint32_t offset = (static_cast<uint32_t>(data[record + 8]) << 24) |
                            (static_cast<uint32_t>(data[record + 9]) << 16) |
                            (static_cast<uint32_t>(data[record + 10]) << 8) | data[record + 11];
    const uint32_t length = (static_cast<uint32_t>(data[record + 12]) << 24) |
                            (static_cast<uint32_t>(data[record + 13]) << 16) |
                            (static_cast<uint32_t>(data[record + 14]) << 8) | data[record + 15];
    if (offset > data.size() || length > data.size() - offset) {
      return false;
    }
    *out_offset = offset;
    *out_length = length;
    return true;
  }
  return false;
}

void ReplacePattern(std::vector<uint8_t>* data, size_t begin, size_t end,
                    const std::vector<uint8_t>& old_pattern,
                    const std::vector<uint8_t>& new_pattern) {
  if (data == nullptr || old_pattern.empty() || old_pattern.size() != new_pattern.size() ||
      begin > end || end > data->size()) {
    return;
  }
  size_t index = begin;
  while (index + old_pattern.size() <= end) {
    if (std::memcmp(data->data() + index, old_pattern.data(), old_pattern.size()) == 0) {
      std::memcpy(data->data() + index, new_pattern.data(), new_pattern.size());
      index += old_pattern.size();
    } else {
      ++index;
    }
  }
}

bool PatchInterFace(const std::vector<uint8_t>& base, uint16_t weight, bool italic,
                    std::vector<uint8_t>* out) {
  if (out == nullptr) {
    return false;
  }
  *out = base;
  size_t os2_offset = 0;
  size_t os2_length = 0;
  if (!FindSfntTable(*out, 0x4F532F32u, &os2_offset, &os2_length) || os2_length < 64) {
    return false;
  }
  PutU16(out, os2_offset + 4, weight);
  uint16_t selection = ReadU16At(*out, os2_offset + 62);
  selection = static_cast<uint16_t>(selection & ~static_cast<uint16_t>(0x0001u | 0x0200u));
  if (italic) {
    selection = static_cast<uint16_t>(selection | 0x0001u);
  }
  PutU16(out, os2_offset + 62, selection);
  size_t name_offset = 0;
  size_t name_length = 0;
  if (FindSfntTable(*out, 0x6E616D65u, &name_offset, &name_length)) {
    const std::vector<uint8_t> utf16_old = {0x00, 'I', 0x00, 'n', 0x00, 't', 0x00, 'e', 0x00, 'r'};
    const std::vector<uint8_t> utf16_new = {0x00, 'W', 0x00, 'e', 0x00, 'n', 0x00, 'y', 0x00, 'i'};
    const std::vector<uint8_t> ascii_old = {'I', 'n', 't', 'e', 'r'};
    const std::vector<uint8_t> ascii_new = {'W', 'e', 'n', 'y', 'i'};
    ReplacePattern(out, name_offset, name_offset + name_length, utf16_old, utf16_new);
    ReplacePattern(out, name_offset, name_offset + name_length, ascii_old, ascii_new);
  }
  return true;
}

std::filesystem::path CreateTempFontDir() {
  std::error_code error;
  std::filesystem::path base = std::filesystem::temp_directory_path(error);
  if (error) {
    base = std::filesystem::current_path(error);
  }
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  for (int attempt = 0; attempt < 100; ++attempt) {
    const std::filesystem::path candidate =
        base / ("wenyi_font_selection_" + std::to_string(stamp) + "_" + std::to_string(attempt));
    if (std::filesystem::create_directories(candidate, error) && !error) {
      return candidate;
    }
    error.clear();
  }
  return {};
}

void SetFontFamily(wy_text_style* style, const char* family) {
  if (style == nullptr) {
    return;
  }
  std::memset(style->font_family, 0, sizeof(style->font_family));
  if (family == nullptr) {
    return;
  }
  const size_t length = std::min<size_t>(std::strlen(family), WY_FONT_FAMILY_MAX - 1);
  std::memcpy(style->font_family, family, length);
}

void TestFamilyWeightStyleSelection() {
  std::vector<uint8_t> base;
  WY_TEST_CHECK(ReadFileBytes(std::string(WY_TEST_FONT_DIR) + "/Inter-Regular.ttf", &base));
  if (base.empty()) {
    return;
  }
  const std::filesystem::path directory = CreateTempFontDir();
  WY_TEST_CHECK(!directory.empty());
  if (directory.empty()) {
    return;
  }
  struct FaceFile {
    const char* name;
    uint16_t weight;
    bool italic;
  };
  const FaceFile faces[] = {
      {"m-face.ttf", 600, false},
      {"z-face.ttf", 700, false},
      {"a-face.ttf", 400, false},
      {"q-face.ttf", 400, true},
  };
  for (const FaceFile& face : faces) {
    std::vector<uint8_t> patched;
    WY_TEST_CHECK(PatchInterFace(base, face.weight, face.italic, &patched));
    wenyi::FontStyleInfo parsed;
    WY_TEST_CHECK(wenyi::ReadSfntStyleInfo(patched.data(), patched.size(), &parsed));
    WY_TEST_CHECK_EQ(parsed.family, std::string("Wenyi"));
    WY_TEST_CHECK_EQ(parsed.weight, face.weight);
    WY_TEST_CHECK_EQ(parsed.italic, face.italic);
    WY_TEST_CHECK(WriteFileBytes(directory / face.name, patched));
  }

  wy_config config = {};
  wy_config_init(&config);
  config.width = 240;
  config.height = 96;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  const std::string directory_string = directory.generic_string();
  config.font_dir = directory_string.c_str();
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    std::error_code cleanup_error;
    std::filesystem::remove_all(directory, cleanup_error);
    return;
  }
  auto style_for = [](const char* family, int32_t weight, int32_t font_style) {
    wy_text_style style = {};
    wy_text_style_init(&style);
    style.size = 24.0f;
    style.wrap = 0;
    style.font_weight = weight;
    style.font_style = font_style;
    SetFontFamily(&style, family);
    return style;
  };
  auto expect_selected = [&](const wy_text_style& style, uint16_t weight, bool italic) {
    wy_text_metrics metrics = {};
    metrics.struct_size = sizeof(metrics);
    WY_TEST_CHECK_EQ(wy_text_measure(ctx, "Wenyi face", 10, &style, 0.0f, 0, &metrics), WY_OK);
    WY_TEST_CHECK(metrics.width > 0.0f && metrics.line_count == 1);
    const wenyi::Font* selected = wenyi::ResolveTextStyleFont(ctx, style);
    WY_TEST_CHECK(selected != nullptr && selected->valid());
    if (selected != nullptr) {
      const wenyi::FontStyleInfo& info = selected->style_info();
      WY_TEST_CHECK_EQ(info.family, std::string("Wenyi"));
      WY_TEST_CHECK_EQ(info.weight, weight);
      WY_TEST_CHECK_EQ(info.italic, italic);
      WY_TEST_CHECK_EQ(info.oblique, false);
    }
  };
  expect_selected(style_for("Wenyi", 400, WY_FONT_STYLE_NORMAL), 400, false);
  expect_selected(style_for("Wenyi", 600, WY_FONT_STYLE_NORMAL), 600, false);
  expect_selected(style_for("Wenyi", 700, WY_FONT_STYLE_NORMAL), 700, false);
  expect_selected(style_for("wenyi", 600, WY_FONT_STYLE_NORMAL), 600, false);
  expect_selected(style_for("Wenyi", 400, WY_FONT_STYLE_ITALIC), 400, true);

  // A missing family degrades deterministically to the default face with a
  // valid text layout.
  wy_text_style default_style = {};
  wy_text_style_init(&default_style);
  default_style.size = 24.0f;
  default_style.wrap = 0;
  wy_text_style missing_style = style_for("Missing Family 0x57", 700, WY_FONT_STYLE_NORMAL);
  const wenyi::Font* default_font = wenyi::ResolveTextStyleFont(ctx, default_style);
  const wenyi::Font* missing_font = wenyi::ResolveTextStyleFont(ctx, missing_style);
  WY_TEST_CHECK(default_font != nullptr && default_font == missing_font);
  wy_text_metrics default_metrics = {};
  default_metrics.struct_size = sizeof(default_metrics);
  wy_text_metrics missing_metrics = {};
  missing_metrics.struct_size = sizeof(missing_metrics);
  WY_TEST_CHECK_EQ(
      wy_text_measure(ctx, "Missing face", 12, &default_style, 0.0f, 0, &default_metrics), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_text_measure(ctx, "Missing face", 12, &missing_style, 0.0f, 0, &missing_metrics), WY_OK);
  WY_TEST_CHECK_EQ(missing_metrics.width, default_metrics.width);
  WY_TEST_CHECK_EQ(missing_metrics.height, default_metrics.height);
  WY_TEST_CHECK_EQ(missing_metrics.line_count, default_metrics.line_count);

  // An explicit handle stays authoritative even when metadata requests another
  // face.
  std::vector<uint8_t> regular_bytes;
  WY_TEST_CHECK(ReadFileBytes((directory / "a-face.ttf").generic_string(), &regular_bytes));
  const wy_font regular_handle = wy_font_load(ctx, regular_bytes.data(), regular_bytes.size());
  WY_TEST_CHECK(regular_handle != 0);
  if (regular_handle != 0) {
    wy_text_style explicit_style = style_for("Wenyi", 700, WY_FONT_STYLE_ITALIC);
    explicit_style.font = regular_handle;
    const wenyi::Font* explicit_font = wenyi::ResolveTextStyleFont(ctx, explicit_style);
    WY_TEST_CHECK(explicit_font != nullptr && explicit_font->style_info().weight == 400);
    WY_TEST_CHECK(!explicit_font->style_info().italic);
    wy_font_release(ctx, regular_handle);
  }

  // Validation rejects malformed family metadata and out-of-range weight/slant
  // before any node is created.
  wy_text_style invalid = {};
  wy_text_style_init(&invalid);
  std::memset(invalid.font_family, 'A', sizeof(invalid.font_family));
  WY_TEST_CHECK_EQ(wy_text_create(ctx, wy_context_root(ctx), "x", 1, &invalid), 0u);
  wy_text_style_init(&invalid);
  invalid.font_weight = 1001;
  WY_TEST_CHECK_EQ(wy_text_create(ctx, wy_context_root(ctx), "x", 1, &invalid), 0u);
  wy_text_style_init(&invalid);
  invalid.font_weight = -1;
  WY_TEST_CHECK_EQ(wy_text_create(ctx, wy_context_root(ctx), "x", 1, &invalid), 0u);
  wy_text_style_init(&invalid);
  invalid.font_style = 3;
  WY_TEST_CHECK_EQ(wy_text_create(ctx, wy_context_root(ctx), "x", 1, &invalid), 0u);

  // Node layout and paint resolve the selected family face through the public
  // retained-node path.
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 0, 255};
  WY_TEST_CHECK_EQ(wy_node_set_style(ctx, wy_context_root(ctx), &root_style), WY_OK);
  wy_text_style selected_style = style_for("Wenyi", 600, WY_FONT_STYLE_NORMAL);
  selected_style.color = wy_color{255, 255, 255, 255};
  const wy_node node = wy_text_create(ctx, wy_context_root(ctx), "Wenyi face", 10, &selected_style);
  WY_TEST_CHECK(node != 0);
  if (node != 0) {
    (void)wy_context_commit(ctx, WY_COMMIT_FORCE);
    const wy_rect layout = wy_node_get_layout(ctx, node);
    WY_TEST_CHECK(layout.w > 0.0f && layout.h > 0.0f);
    wy_image* image = nullptr;
    if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
      uint32_t width = 0;
      uint32_t height = 0;
      uint32_t stride = 0;
      const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
      uint64_t ink = 0;
      if (pixels != nullptr) {
        for (uint32_t y = 0; y < height; ++y) {
          const uint8_t* row = pixels + static_cast<size_t>(y) * stride;
          for (uint32_t x = 0; x < width; ++x) {
            ink += row[static_cast<size_t>(x) * 4];
          }
        }
      }
      WY_TEST_CHECK(ink > 0);
      wy_image_release(image);
    }
  }
  wy_context_destroy(ctx);
  std::error_code cleanup_error;
  std::filesystem::remove_all(directory, cleanup_error);
}

#if defined(_WIN32)

std::string WindowsFontPath(const char* file) {
  char directory[MAX_PATH] = {};
  const UINT length = GetWindowsDirectoryA(directory, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) {
    return std::string();
  }
  return std::string(directory) + "\\Fonts\\" + file;
}

std::string LowercaseFileName(const std::string& path) {
  std::string name = std::filesystem::path(path).filename().string();
  std::transform(name.begin(), name.end(), name.begin(),
                 [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
  return name;
}

int FallbackIndex(const std::vector<std::string>& paths, const char* file) {
  const std::string wanted = LowercaseFileName(file);
  for (size_t index = 0; index < paths.size(); ++index) {
    if (LowercaseFileName(paths[index]) == wanted) {
      return static_cast<int>(index);
    }
  }
  return -1;
}

int64_t GlyphCoverageSum(const wenyi::Font& font) {
  const wenyi::GlyphBitmap bitmap =
      font.Rasterize(0x4E2Du, 40.0f, 0.0f, 0.0f, wenyi::GlyphRasterMode::kGrayscale);
  int64_t sum = 0;
  for (const uint8_t sample : bitmap.pixels) {
    sum += sample;
  }
  return sum;
}

struct RenderResult {
  int64_t ink = 0;
  uint64_t hash = 0;
  float width = 0.0f;
  float height = 0.0f;
  bool ok = false;
};

RenderResult RenderCjk(const std::vector<uint8_t>& font_bytes, const char* text, float size) {
  RenderResult result;
  wy_config config = {};
  wy_config_init(&config);
  config.width = 200;
  config.height = 96;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return result;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 0, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  const wy_font font = wy_font_load(ctx, font_bytes.data(), font_bytes.size());
  if (font == 0) {
    wy_context_destroy(ctx);
    return result;
  }
  wy_text_style style = {};
  wy_text_style_init(&style);
  style.font = font;
  style.size = size;
  style.color = wy_color{255, 255, 255, 255};
  const wy_node text_node = wy_text_create(ctx, wy_context_root(ctx), text,
                                           static_cast<uint32_t>(std::strlen(text)), &style);
  if (text_node == 0) {
    wy_context_destroy(ctx);
    return result;
  }
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    wy_context_destroy(ctx);
    return result;
  }
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
  if (pixels != nullptr) {
    result.ok = true;
    result.hash = 1469598103934665603ull;
    for (uint32_t y = 0; y < height; ++y) {
      const uint8_t* row = pixels + static_cast<size_t>(y) * stride;
      for (uint32_t x = 0; x < width; ++x) {
        const uint8_t* pixel = row + static_cast<size_t>(x) * 4;
        result.ink += pixel[0];
        for (int channel = 0; channel < 4; ++channel) {
          result.hash ^= pixel[channel];
          result.hash *= 1099511628211ull;
        }
      }
    }
  }
  wy_image_release(image);
  wy_context_destroy(ctx);
  return result;
}

RenderResult RenderStyleScenario(const std::vector<uint8_t>* load_bytes, bool release_loaded,
                                 const char* family, int32_t weight, int32_t font_style,
                                 bool explicit_font, const char* text, float size) {
  RenderResult result;
  wy_config config = {};
  wy_config_init(&config);
  config.width = 240;
  config.height = 120;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return result;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 0, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_font loaded = 0;
  if (load_bytes != nullptr) {
    loaded = wy_font_load(ctx, load_bytes->data(), load_bytes->size());
    if (loaded == 0) {
      wy_context_destroy(ctx);
      return result;
    }
  }
  if (explicit_font && loaded == 0) {
    wy_context_destroy(ctx);
    return result;
  }
  wy_text_style style = {};
  wy_text_style_init(&style);
  style.size = size;
  style.line_height = size;
  style.color = wy_color{255, 255, 255, 255};
  style.wrap = 0;
  if (explicit_font) {
    style.font = loaded;
  } else if (family != nullptr) {
    SetFontFamily(&style, family);
    style.font_weight = weight;
    style.font_style = font_style;
  }
  if (release_loaded && loaded != 0) {
    wy_font_release(ctx, loaded);
    loaded = 0;
  }
  const uint32_t length = static_cast<uint32_t>(std::strlen(text));
  wy_text_metrics metrics = {};
  metrics.struct_size = sizeof(metrics);
  if (wy_text_measure(ctx, text, length, &style, 0.0f, 0, &metrics) == WY_OK) {
    result.width = metrics.width;
    result.height = metrics.height;
  }
  const wy_node node = wy_text_create(ctx, wy_context_root(ctx), text, length, &style);
  if (node == 0) {
    wy_context_destroy(ctx);
    return result;
  }
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    wy_context_destroy(ctx);
    return result;
  }
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
  if (pixels != nullptr) {
    result.ok = true;
    result.hash = 1469598103934665603ull;
    for (uint32_t y = 0; y < height; ++y) {
      const uint8_t* row = pixels + static_cast<size_t>(y) * stride;
      for (uint32_t x = 0; x < width; ++x) {
        const uint8_t* pixel = row + static_cast<size_t>(x) * 4;
        result.ink += pixel[0];
        for (int channel = 0; channel < 4; ++channel) {
          result.hash ^= pixel[channel];
          result.hash *= 1099511628211ull;
        }
      }
    }
  }
  wy_image_release(image);
  wy_context_destroy(ctx);
  return result;
}

void TestHostWindowsFontStyles() {
  struct Case {
    const char* file;
    uint16_t weight;
    bool italic;
    const char* family;
  };
  const Case cases[] = {
      {"msyh.ttc", 400, false, "Microsoft YaHei"}, {"msyhbd.ttc", 700, false, "Microsoft YaHei"},
      {"seguisb.ttf", 600, false, "Segoe UI"},     {"segoeuib.ttf", 700, false, "Segoe UI"},
      {"segoeuii.ttf", 400, true, "Segoe UI"},     {"ariali.ttf", 400, true, "Arial"},
      {"arialbi.ttf", 700, true, "Arial"},         {"tahomabd.ttf", 700, false, "Tahoma"},
  };
  for (const Case& item : cases) {
    const std::string path = WindowsFontPath(item.file);
    std::vector<uint8_t> data;
    if (!ReadFileBytes(path, &data)) {
      continue;
    }
    wenyi::FontStyleInfo style;
    WY_TEST_CHECK(wenyi::ReadSfntStyleInfo(data.data(), data.size(), &style));
    WY_TEST_CHECK_EQ(style.weight, item.weight);
    WY_TEST_CHECK_EQ(style.italic, item.italic);
    WY_TEST_CHECK(!style.oblique);
    WY_TEST_CHECK_EQ(style.family, std::string(item.family));
  }
  WY_TEST_CHECK(wenyi::SameFontFamily("Microsoft YaHei", "microsoft yahei"));
  WY_TEST_CHECK(!wenyi::SameFontFamily("Microsoft YaHei", "Malgun Gothic"));
}

void TestWeightAwareCjkFallback() {
  const std::string regular_path = WindowsFontPath("msyh.ttc");
  const std::string bold_path = WindowsFontPath("msyhbd.ttc");
  const std::string primary_regular_path = WindowsFontPath("segoeui.ttf");
  const std::string primary_semibold_path = WindowsFontPath("seguisb.ttf");
  const std::string primary_bold_path = WindowsFontPath("segoeuib.ttf");
  const std::string primary_italic_path = WindowsFontPath("segoeuii.ttf");
  std::vector<uint8_t> regular_face;
  std::vector<uint8_t> bold_face;
  std::vector<uint8_t> primary_regular;
  std::vector<uint8_t> primary_semibold;
  std::vector<uint8_t> primary_bold;
  std::vector<uint8_t> primary_italic;
  if (!ReadFileBytes(regular_path, &regular_face) || !ReadFileBytes(bold_path, &bold_face) ||
      !ReadFileBytes(primary_regular_path, &primary_regular) ||
      !ReadFileBytes(primary_semibold_path, &primary_semibold) ||
      !ReadFileBytes(primary_bold_path, &primary_bold) ||
      !ReadFileBytes(primary_italic_path, &primary_italic)) {
    std::printf("font weight fallback test skipped: required Windows fonts missing\n");
    return;
  }

  wy_config config = {};
  wy_config_init(&config);
  config.width = 64;
  config.height = 64;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const std::vector<std::string> fallback_paths = ctx->font_provider.fallback_paths;
  const int regular_index = FallbackIndex(fallback_paths, "msyh.ttc");
  const int bold_index = FallbackIndex(fallback_paths, "msyhbd.ttc");
  wy_context_destroy(ctx);
  if (regular_index < 0 || bold_index < 0) {
    std::printf("font weight fallback test skipped: CJK fallback faces not discovered\n");
    return;
  }
  const uint8_t expected_regular_face = static_cast<uint8_t>(regular_index + 1);
  const uint8_t expected_bold_face = static_cast<uint8_t>(bold_index + 1);
  WY_TEST_CHECK(expected_regular_face != expected_bold_face);

  const std::shared_ptr<wenyi::Font> regular_font =
      wenyi::Font::FromMemory(primary_regular.data(), primary_regular.size(), fallback_paths);
  const std::shared_ptr<wenyi::Font> semibold_font =
      wenyi::Font::FromMemory(primary_semibold.data(), primary_semibold.size(), fallback_paths);
  const std::shared_ptr<wenyi::Font> bold_font =
      wenyi::Font::FromMemory(primary_bold.data(), primary_bold.size(), fallback_paths);
  const std::shared_ptr<wenyi::Font> italic_font =
      wenyi::Font::FromMemory(primary_italic.data(), primary_italic.size(), fallback_paths);
  WY_TEST_CHECK(regular_font != nullptr && semibold_font != nullptr && bold_font != nullptr &&
                italic_font != nullptr);
  if (regular_font == nullptr || semibold_font == nullptr || bold_font == nullptr ||
      italic_font == nullptr) {
    return;
  }

  wenyi::TextLayoutOptions options;
  options.size = 40.0f;
  const wenyi::TextLayout regular_layout =
      regular_font->LayoutText("\xe4\xb8\xad\xe6\x96\x87", options);
  const wenyi::TextLayout semibold_layout =
      semibold_font->LayoutText("\xe4\xb8\xad\xe6\x96\x87", options);
  const wenyi::TextLayout bold_layout = bold_font->LayoutText("\xe4\xb8\xad\xe6\x96\x87", options);
  const wenyi::TextLayout italic_layout =
      italic_font->LayoutText("\xe4\xb8\xad\xe6\x96\x87", options);
  auto expect_face = [](const wenyi::TextLayout& layout, uint8_t expected) {
    WY_TEST_CHECK_EQ(layout.lines.size(), size_t{1});
    if (layout.lines.size() != 1 || layout.lines[0].glyphs.empty()) {
      return;
    }
    for (const wenyi::TextGlyph& glyph : layout.lines[0].glyphs) {
      WY_TEST_CHECK_EQ(glyph.face, expected);
    }
  };
  expect_face(regular_layout, expected_regular_face);
  expect_face(semibold_layout, expected_bold_face);
  expect_face(bold_layout, expected_bold_face);
  expect_face(italic_layout, expected_regular_face);

  WY_TEST_CHECK(regular_layout.lines.size() == 1 && bold_layout.lines.size() == 1);
  if (regular_layout.lines.size() == 1 && semibold_layout.lines.size() == 1 &&
      bold_layout.lines.size() == 1) {
    WY_TEST_CHECK(std::fabs(semibold_layout.width - bold_layout.width) < 1e-4f);
    WY_TEST_CHECK(std::fabs(semibold_font->MeasureText("\xe4\xb8\xad\xe6\x96\x87", options).width -
                            bold_font->MeasureText("\xe4\xb8\xad\xe6\x96\x87", options).width) <
                  1e-4f);
    WY_TEST_CHECK(regular_layout.width > 0.0f);
  }

  const int64_t regular_coverage = GlyphCoverageSum(*regular_font);
  const int64_t semibold_coverage = GlyphCoverageSum(*semibold_font);
  const int64_t bold_coverage = GlyphCoverageSum(*bold_font);
  WY_TEST_CHECK(regular_coverage > 0);
  WY_TEST_CHECK_EQ(semibold_coverage, bold_coverage);
  // Microsoft YaHei Bold is substantially heavier than the regular face.
  WY_TEST_CHECK(bold_coverage > regular_coverage * 5 / 4);

  const RenderResult regular_render = RenderCjk(primary_regular, "\xe4\xb8\xad\xe6\x96\x87", 44.0f);
  const RenderResult semibold_render =
      RenderCjk(primary_semibold, "\xe4\xb8\xad\xe6\x96\x87", 44.0f);
  const RenderResult bold_render = RenderCjk(primary_bold, "\xe4\xb8\xad\xe6\x96\x87", 44.0f);
  WY_TEST_CHECK(regular_render.ok && semibold_render.ok && bold_render.ok);
  WY_TEST_CHECK(regular_render.ink > 0);
  WY_TEST_CHECK_EQ(semibold_render.ink, bold_render.ink);
  WY_TEST_CHECK_EQ(semibold_render.hash, bold_render.hash);
  WY_TEST_CHECK(bold_render.ink > regular_render.ink * 5 / 4);
  WY_TEST_CHECK(bold_render.hash != regular_render.hash);

  // Selection is driven by face metadata, not provider order or file names:
  // reversing the two CJK faces must still pick the matching weight.
  const std::vector<std::string> reversed{fallback_paths[static_cast<size_t>(bold_index)],
                                          fallback_paths[static_cast<size_t>(regular_index)]};
  const std::shared_ptr<wenyi::Font> reversed_regular =
      wenyi::Font::FromMemory(primary_regular.data(), primary_regular.size(), reversed);
  const std::shared_ptr<wenyi::Font> reversed_bold =
      wenyi::Font::FromMemory(primary_bold.data(), primary_bold.size(), reversed);
  WY_TEST_CHECK(reversed_regular != nullptr && reversed_bold != nullptr);
  if (reversed_regular != nullptr && reversed_bold != nullptr) {
    const wenyi::TextLayout regular_reversed =
        reversed_regular->LayoutText("\xe4\xb8\xad\xe6\x96\x87", options);
    const wenyi::TextLayout bold_reversed =
        reversed_bold->LayoutText("\xe4\xb8\xad\xe6\x96\x87", options);
    expect_face(regular_reversed, 2);
    expect_face(bold_reversed, 1);
  }

  // Missing bold candidate: bold primary must still fall back to the covering
  // regular face instead of dropping to tofu.
  std::vector<std::string> without_bold = fallback_paths;
  without_bold.erase(without_bold.begin() + bold_index);
  const uint8_t expected_regular_without_bold =
      static_cast<uint8_t>(regular_index + (bold_index < regular_index ? 0 : 1));
  const std::shared_ptr<wenyi::Font> fallback_only_regular =
      wenyi::Font::FromMemory(primary_bold.data(), primary_bold.size(), without_bold);
  WY_TEST_CHECK(fallback_only_regular != nullptr);
  if (fallback_only_regular != nullptr) {
    const wenyi::TextLayout layout =
        fallback_only_regular->LayoutText("\xe4\xb8\xad\xe6\x96\x87", options);
    expect_face(layout, expected_regular_without_bold);
    WY_TEST_CHECK(GlyphCoverageSum(*fallback_only_regular) > 0);
  }
}

void TestFamilyWeightRenderSelection() {
  std::vector<uint8_t> regular;
  std::vector<uint8_t> semibold;
  std::vector<uint8_t> bold;
  if (!ReadFileBytes(WindowsFontPath("segoeui.ttf"), &regular) ||
      !ReadFileBytes(WindowsFontPath("seguisb.ttf"), &semibold) ||
      !ReadFileBytes(WindowsFontPath("segoeuib.ttf"), &bold)) {
    std::printf("font selection render test skipped: Segoe UI faces missing\n");
    return;
  }
  std::vector<uint8_t> cjk_regular;
  std::vector<uint8_t> cjk_bold;
  if (!ReadFileBytes(WindowsFontPath("msyh.ttc"), &cjk_regular) ||
      !ReadFileBytes(WindowsFontPath("msyhbd.ttc"), &cjk_bold)) {
    std::printf("font selection render test skipped: CJK fallback faces missing\n");
    return;
  }

  const RenderResult explicit_regular =
      RenderStyleScenario(&regular, false, nullptr, 0, 0, true, "Hello", 44.0f);
  const RenderResult requested_regular =
      RenderStyleScenario(nullptr, false, "Segoe UI", 400, 0, false, "Hello", 44.0f);
  const RenderResult explicit_semibold =
      RenderStyleScenario(&semibold, false, nullptr, 0, 0, true, "Hello", 44.0f);
  const RenderResult requested_semibold =
      RenderStyleScenario(&semibold, false, "Segoe UI", 600, 0, false, "Hello", 44.0f);
  const RenderResult explicit_bold =
      RenderStyleScenario(&bold, false, nullptr, 0, 0, true, "Hello", 44.0f);
  const RenderResult requested_bold =
      RenderStyleScenario(nullptr, false, "Segoe UI", 700, 0, false, "Hello", 44.0f);
  WY_TEST_CHECK(explicit_regular.ok && requested_regular.ok);
  WY_TEST_CHECK(explicit_semibold.ok && requested_semibold.ok);
  WY_TEST_CHECK(explicit_bold.ok && requested_bold.ok);
  WY_TEST_CHECK(explicit_regular.ink > 0 && explicit_semibold.ink > 0 && explicit_bold.ink > 0);
  WY_TEST_CHECK_EQ(requested_regular.hash, explicit_regular.hash);
  WY_TEST_CHECK_EQ(requested_semibold.hash, explicit_semibold.hash);
  WY_TEST_CHECK_EQ(requested_bold.hash, explicit_bold.hash);
  WY_TEST_CHECK(requested_regular.hash != requested_semibold.hash);
  WY_TEST_CHECK(requested_semibold.hash != requested_bold.hash);
  WY_TEST_CHECK(requested_regular.hash != requested_bold.hash);

  const char* cjk = "\xe4\xb8\xad\xe6\x96\x87";
  const RenderResult requested_regular_cjk =
      RenderStyleScenario(&regular, false, "Segoe UI", 400, 0, false, cjk, 44.0f);
  const RenderResult explicit_regular_cjk =
      RenderStyleScenario(&regular, false, nullptr, 0, 0, true, cjk, 44.0f);
  const RenderResult requested_bold_cjk =
      RenderStyleScenario(nullptr, false, "Segoe UI", 700, 0, false, cjk, 44.0f);
  const RenderResult explicit_bold_cjk =
      RenderStyleScenario(&bold, false, nullptr, 0, 0, true, cjk, 44.0f);
  const RenderResult requested_semibold_cjk =
      RenderStyleScenario(&semibold, false, "Segoe UI", 600, 0, false, cjk, 44.0f);
  const RenderResult explicit_semibold_cjk =
      RenderStyleScenario(&semibold, false, nullptr, 0, 0, true, cjk, 44.0f);
  WY_TEST_CHECK(requested_regular_cjk.ok && requested_semibold_cjk.ok && requested_bold_cjk.ok);
  WY_TEST_CHECK_EQ(requested_regular_cjk.hash, explicit_regular_cjk.hash);
  WY_TEST_CHECK_EQ(requested_semibold_cjk.hash, explicit_semibold_cjk.hash);
  WY_TEST_CHECK_EQ(requested_bold_cjk.hash, explicit_bold_cjk.hash);
  WY_TEST_CHECK(requested_bold_cjk.ink > requested_regular_cjk.ink * 5 / 4);

  // Explicit font handles stay authoritative over conflicting metadata.
  const RenderResult authoritative =
      RenderStyleScenario(&regular, false, "Segoe UI", 700, 0, true, "Hello", 44.0f);
  WY_TEST_CHECK(authoritative.ok);
  WY_TEST_CHECK_EQ(authoritative.hash, explicit_regular.hash);
  WY_TEST_CHECK(authoritative.hash != explicit_bold.hash);

  // Releasing the loaded semibold face invalidates cached selection and falls
  // back to the closest remaining provider face (bold 700 for a 600 request).
  const RenderResult released_semibold =
      RenderStyleScenario(&semibold, true, "Segoe UI", 600, 0, false, "Hello", 44.0f);
  WY_TEST_CHECK(released_semibold.ok);
  WY_TEST_CHECK_EQ(released_semibold.hash, explicit_bold.hash);

  // A missing family falls back to the default face with identical layout.
  const RenderResult default_render =
      RenderStyleScenario(nullptr, false, nullptr, 0, 0, false, "Hello", 44.0f);
  const RenderResult missing_render =
      RenderStyleScenario(nullptr, false, "Wenyi Missing Family", 700, 0, false, "Hello", 44.0f);
  WY_TEST_CHECK(default_render.ok && missing_render.ok);
  WY_TEST_CHECK_EQ(missing_render.hash, default_render.hash);
  WY_TEST_CHECK_EQ(missing_render.width, default_render.width);
  WY_TEST_CHECK_EQ(missing_render.height, default_render.height);
}

#endif

}  // namespace

int main() {
  TestFontStyleParsingAndScoring();
  TestFamilyWeightStyleSelection();
#if defined(_WIN32)
  TestHostWindowsFontStyles();
  TestWeightAwareCjkFallback();
  TestFamilyWeightRenderSelection();
#endif
  if (wenyi_test::Failures() != 0) {
    return 1;
  }
  return 0;
}
