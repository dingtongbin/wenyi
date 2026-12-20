// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "test_harness.h"
#include "wenyi/wenyi.h"

#include "../../src/core/internal.h"
#include "../../src/text/font.h"
#include "../../src/text/font_style.h"

#include <algorithm>
#include <cctype>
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

#if defined(_WIN32)

std::string WindowsFontPath(const char* file) {
  char directory[MAX_PATH] = {};
  const UINT length = GetWindowsDirectoryA(directory, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) {
    return std::string();
  }
  return std::string(directory) + "\\Fonts\\" + file;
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
  wy_style_init(&root_style);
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

#endif

}  // namespace

int main() {
  TestFontStyleParsingAndScoring();
#if defined(_WIN32)
  TestHostWindowsFontStyles();
  TestWeightAwareCjkFallback();
#endif
  if (wenyi_test::Failures() != 0) {
    return 1;
  }
  return 0;
}
