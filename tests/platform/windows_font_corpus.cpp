// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Windows font/shaping corpus gate. The default mode uses the checked-in,
// open-licensed Noto fonts under assets/fonts through the public wy_font_load
// API, so the output does not depend on fonts installed on the host. `--installed`
// is the optional fallback mode that exercises the platform fallback chain and
// installed Windows fonts; it skips 77 when those fonts are missing.
//
// Each region must contain real ink, the corpus writes frame.bmp and corpus.json
// (font file names, SHA-256, per-region ink/bbox/hash), and two runs must produce
// the same region hashes. The gate skips 77 when the shaping stack (FreeType,
// HarfBuzz, ICU) is unavailable.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <bcrypt.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <string>
#include <vector>

#include "wenyi/wenyi.h"

namespace {

constexpr int kWidth = 960;
constexpr int kHeight = 720;
constexpr size_t kMaxFontBytes = 64u << 20;
constexpr wy_color kBackground{8, 12, 20, 255};
constexpr int kInkThreshold = 12;

struct Draw {
  const char* text;
  float x;
  float baseline;
  wy_font font;
};

struct Region {
  const char* label;
  std::vector<Draw> draws;
  float baseline;
  size_t min_ink;
  int min_width;
};

struct Metrics {
  size_t ink = 0;
  int min_x = 0;
  int min_y = 0;
  int max_x = -1;
  int max_y = -1;
  uint64_t hash = 1469598103934665603ull;
};

struct FontAsset {
  std::string name;
  std::string path;
  std::vector<uint8_t> data;
  std::string sha256;
  const char* expected_sha256 = nullptr;
  wy_font handle = 0;
};

std::string WindowsFontPath(const char* file) {
  char directory[MAX_PATH] = {};
  const UINT length = GetWindowsDirectoryA(directory, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) {
    return std::string();
  }
  return std::string(directory) + "\\Fonts\\" + file;
}

bool FileExists(const std::string& path) {
  return !path.empty() && GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::string FirstFont(const char* const* names, size_t count) {
  for (size_t index = 0; index < count; ++index) {
    const std::string path = WindowsFontPath(names[index]);
    if (FileExists(path)) {
      return path;
    }
  }
  return std::string();
}

bool ReadFontFile(const std::string& path, std::vector<uint8_t>* out) {
  FILE* file = std::fopen(path.c_str(), "rb");
  if (file == nullptr) {
    return false;
  }
  if (std::fseek(file, 0, SEEK_END) != 0) {
    std::fclose(file);
    return false;
  }
  const long length = std::ftell(file);
  if (length <= 0 || static_cast<unsigned long>(length) > kMaxFontBytes) {
    std::fclose(file);
    return false;
  }
  if (std::fseek(file, 0, SEEK_SET) != 0) {
    std::fclose(file);
    return false;
  }
  out->resize(static_cast<size_t>(length));
  const size_t read = std::fread(out->data(), 1, out->size(), file);
  std::fclose(file);
  return read == out->size();
}

bool CanLoadAny(const char* const* names, size_t count) {
  for (size_t index = 0; index < count; ++index) {
    // Keep the module loaded: the core text layer loads the same runtime
    // lazily while shaping. Loading and immediately freeing it here can race
    // the loader and make shaping availability nondeterministic.
    HMODULE module = LoadLibraryA(names[index]);
    if (module != nullptr) {
      return true;
    }
  }
  return false;
}

bool Sha256Hex(const std::vector<uint8_t>& data, std::string* hex) {
  BCRYPT_ALG_HANDLE algorithm = nullptr;
  if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) {
    return false;
  }
  uint8_t digest[32] = {};
  const NTSTATUS status =
      BCryptHash(algorithm, nullptr, 0, const_cast<PUCHAR>(data.data()),
                 static_cast<ULONG>(data.size()), digest, static_cast<ULONG>(sizeof(digest)));
  BCryptCloseAlgorithmProvider(algorithm, 0);
  if (status < 0) {
    return false;
  }
  static const char kHex[] = "0123456789abcdef";
  hex->clear();
  hex->reserve(64);
  for (const uint8_t byte : digest) {
    hex->push_back(kHex[(byte >> 4) & 0x0f]);
    hex->push_back(kHex[byte & 0x0f]);
  }
  return true;
}

Metrics Analyze(const uint8_t* pixels, uint32_t width, uint32_t height, uint32_t stride, int x0,
                int y0, int x1, int y1) {
  Metrics metrics;
  x0 = std::max(0, x0);
  y0 = std::max(0, y0);
  x1 = std::min(static_cast<int>(width), x1);
  y1 = std::min(static_cast<int>(height), y1);
  metrics.min_x = x1;
  metrics.min_y = y1;
  for (int y = y0; y < y1; ++y) {
    const uint8_t* row = pixels + static_cast<size_t>(y) * stride;
    for (int x = x0; x < x1; ++x) {
      const uint8_t* pixel = row + static_cast<size_t>(x) * 4;
      metrics.hash ^= pixel[0];
      metrics.hash *= 1099511628211ull;
      metrics.hash ^= pixel[1];
      metrics.hash *= 1099511628211ull;
      metrics.hash ^= pixel[2];
      metrics.hash *= 1099511628211ull;
      metrics.hash ^= pixel[3];
      metrics.hash *= 1099511628211ull;
      const int dr = std::abs(static_cast<int>(pixel[0]) - kBackground.r);
      const int dg = std::abs(static_cast<int>(pixel[1]) - kBackground.g);
      const int db = std::abs(static_cast<int>(pixel[2]) - kBackground.b);
      if (dr > kInkThreshold || dg > kInkThreshold || db > kInkThreshold) {
        ++metrics.ink;
        metrics.min_x = std::min(metrics.min_x, x);
        metrics.min_y = std::min(metrics.min_y, y);
        metrics.max_x = std::max(metrics.max_x, x);
        metrics.max_y = std::max(metrics.max_y, y);
      }
    }
  }
  return metrics;
}

int Skip(const char* reason) {
  std::printf("font corpus skipped: %s\n", reason);
  std::fflush(stdout);
  return 77;
}

std::string JsonEscape(const std::string& text) {
  std::string out;
  out.reserve(text.size() + 8);
  for (const char ch : text) {
    if (ch == '\\' || ch == '"') {
      out.push_back('\\');
    }
    out.push_back(ch);
  }
  return out;
}

bool LoadFont(wy_context* ctx, FontAsset* asset) {
  if (!FileExists(asset->path)) {
    std::fprintf(stderr, "font corpus: missing font %s\n", asset->path.c_str());
    return false;
  }
  if (!ReadFontFile(asset->path, &asset->data)) {
    std::fprintf(stderr, "font corpus: cannot read font %s\n", asset->path.c_str());
    return false;
  }
  if (!Sha256Hex(asset->data, &asset->sha256)) {
    std::fprintf(stderr, "font corpus: cannot hash font %s\n", asset->path.c_str());
    return false;
  }
  if (asset->expected_sha256 != nullptr && asset->sha256 != asset->expected_sha256) {
    std::fprintf(stderr, "font corpus: %s sha256 mismatch: %s\n", asset->path.c_str(),
                 asset->sha256.c_str());
    return false;
  }
  asset->handle = wy_font_load(ctx, asset->data.data(), asset->data.size());
  if (asset->handle == 0) {
    std::fprintf(stderr, "font corpus: wy_font_load failed for %s: %s\n", asset->path.c_str(),
                 wy_context_last_error(ctx));
    return false;
  }
  return true;
}

std::string FontJson(const FontAsset& asset, bool bundled) {
  const std::string file = bundled ? asset.name : asset.path;
  const std::string path = bundled ? "assets/fonts/" + asset.name : asset.path;
  return "{\"file\": \"" + JsonEscape(file) + "\", \"path\": \"" + JsonEscape(path) +
         "\", \"bytes\": " + std::to_string(asset.data.size()) + ", \"sha256\": \"" + asset.sha256 +
         "\"}";
}

}  // namespace

int main(int argc, char** argv) {
  bool installed_mode = false;
  std::string output_dir = "build/debug/font_corpus";
  std::string asset_dir = WY_FONT_DIR;
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--installed") == 0) {
      installed_mode = true;
    } else if (std::strcmp(argv[index], "--out") == 0 && index + 1 < argc) {
      output_dir = argv[++index];
    } else if (std::strcmp(argv[index], "--fonts") == 0 && index + 1 < argc) {
      asset_dir = argv[++index];
    } else if (argv[index][0] != '-') {
      output_dir = argv[index];
    }
  }

  const char* const freetype_names[] = {"libfreetype-6.dll", "freetype.dll"};
  const char* const harfbuzz_names[] = {"libharfbuzz-0.dll", "harfbuzz.dll"};
  const char* const icu_names[] = {"icu.dll",     "icuuc.dll",   "icuuc78.dll",
                                   "icuuc76.dll", "icuuc74.dll", "icuuc72.dll",
                                   "icuuc70.dll", "icuuc68.dll", "icuuc66.dll"};
  if (!CanLoadAny(freetype_names, std::size(freetype_names))) {
    return Skip("FreeType runtime not available");
  }
  if (!CanLoadAny(harfbuzz_names, std::size(harfbuzz_names))) {
    return Skip("HarfBuzz runtime not available");
  }
  if (!CanLoadAny(icu_names, std::size(icu_names))) {
    return Skip("ICU runtime not available");
  }

  FontAsset cjk{"", "", {}, "", nullptr, 0};
  FontAsset arabic{"", "", {}, "", nullptr, 0};
  FontAsset emoji{"", "", {}, "", nullptr, 0};
  if (installed_mode) {
    const char* const cjk_names[] = {"simhei.ttf", "msyhbd.ttc", "msyh.ttc"};
    const char* const arabic_names[] = {"tahoma.ttf", "arial.ttf"};
    const char* const emoji_names[] = {"seguiemj.ttf", "seguisym.ttf"};
    cjk.path = FirstFont(cjk_names, std::size(cjk_names));
    arabic.path = FirstFont(arabic_names, std::size(arabic_names));
    emoji.path = FirstFont(emoji_names, std::size(emoji_names));
    if (cjk.path.empty()) {
      return Skip("no installed CJK font");
    }
    if (arabic.path.empty()) {
      return Skip("no installed Arabic-capable font");
    }
    if (emoji.path.empty()) {
      return Skip("no installed symbol/emoji font");
    }
  } else {
    cjk.name = "NotoSansSC-Corpus.ttf";
    arabic.name = "NotoSansArabic-Corpus.ttf";
    emoji.name = "NotoEmoji-Corpus.ttf";
    cjk.expected_sha256 = "516dd68adfb9bd25d06be3b335610bb210d0c7226fbc45bd9b8348f686bfb8d5";
    arabic.expected_sha256 = "a941560597f3ae3f16ce1ff6e05ef2d7d1497929ad7b270e739f2e45202e8efc";
    emoji.expected_sha256 = "5ace3d2345bf1744f0901ef1bd829b5aec1c21072c0c88dcd2d3ad312858c40d";
    cjk.path = asset_dir + "/" + cjk.name;
    arabic.path = asset_dir + "/" + arabic.name;
    emoji.path = asset_dir + "/" + emoji.name;
    if (!FileExists(cjk.path) || !FileExists(arabic.path) || !FileExists(emoji.path)) {
      std::fprintf(stderr, "font corpus: bundled font assets are missing under %s\n",
                   asset_dir.c_str());
      return 1;
    }
  }

  std::error_code directory_error;
  std::filesystem::create_directories(output_dir, directory_error);
  if (directory_error) {
    std::fprintf(stderr, "font corpus: cannot create %s\n", output_dir.c_str());
    return 1;
  }

  wy_config config = {};
  wy_config_init(&config);
  config.width = kWidth;
  config.height = kHeight;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::fprintf(stderr, "font corpus: context creation failed\n");
    return 1;
  }

  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = kBackground;
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  if (!LoadFont(ctx, &cjk) || !LoadFont(ctx, &arabic)) {
    wy_context_destroy(ctx);
    return 1;
  }
  if (!installed_mode && !LoadFont(ctx, &emoji)) {
    wy_context_destroy(ctx);
    return 1;
  }

  std::vector<Region> regions;
  if (installed_mode) {
    regions = {
        {"cjk-default", {{"中文渲染 漢字", 40.0f, 110.0f, 0}}, 110.0f, 400, 100},
        {"cjk-installed", {{"中文渲染 漢字", 40.0f, 205.0f, cjk.handle}}, 205.0f, 400, 100},
        {"rtl-default", {{"العربية مرحبا بالعالم", 40.0f, 300.0f, 0}}, 300.0f, 500, 120},
        {"rtl-installed",
         {{"العربية مرحبا بالعالم", 40.0f, 395.0f, arabic.handle}},
         395.0f,
         500,
         120},
        {"symbols", {{"☺ ✓ ♥ ★ ♪", 40.0f, 490.0f, 0}}, 490.0f, 200, 60},
        {"emoji", {{"😀 🚀 🎉", 40.0f, 585.0f, 0}}, 585.0f, 120, 40},
        {"mixed", {{"Latin 中文 العربية 😀", 40.0f, 680.0f, 0}}, 680.0f, 500, 120},
    };
  } else {
    regions = {
        {"cjk", {{"中文渲染 漢字", 40.0f, 100.0f, cjk.handle}}, 100.0f, 1200, 100},
        {"arabic", {{"العربية مرحبا بالعالم", 40.0f, 220.0f, arabic.handle}}, 220.0f, 800, 120},
        {"symbols", {{"☺ ✔ ♥ ⭐ 🎵", 40.0f, 340.0f, emoji.handle}}, 340.0f, 300, 60},
        {"emoji", {{"😀 🚀 🎉", 40.0f, 460.0f, emoji.handle}}, 460.0f, 1000, 100},
        {"mixed",
         {{"中文", 40.0f, 580.0f, cjk.handle},
          {"العربية", 170.0f, 580.0f, arabic.handle},
          {"😀", 460.0f, 580.0f, emoji.handle}},
         580.0f,
         700,
         300},
    };
  }

  wy_canvas_desc canvas_desc = {};
  wy_canvas_desc_init(&canvas_desc, sizeof(canvas_desc));
  canvas_desc.style.width.kind = WY_LENGTH_PX;
  canvas_desc.style.width.value = static_cast<float>(kWidth);
  canvas_desc.style.height.kind = WY_LENGTH_PX;
  canvas_desc.style.height.value = static_cast<float>(kHeight);
  const wy_node canvas_node = wy_canvas_create(ctx, wy_context_root(ctx), &canvas_desc);
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  if (canvas == nullptr) {
    std::fprintf(stderr, "font corpus: canvas creation failed: %s\n", wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return 1;
  }
  wy_text_style style = {};
  wy_text_style_init(&style);
  style.size = 38.0f;
  style.line_height = 46.0f;
  style.color = wy_color{236, 240, 248, 255};
  style.wrap = 0;
  for (const Region& region : regions) {
    for (const Draw& draw : region.draws) {
      style.font = draw.font;
      wy_canvas_draw_text(canvas, draw.text, static_cast<uint32_t>(std::strlen(draw.text)),
                          wy_point{draw.x, draw.baseline}, &style);
    }
  }
  wy_canvas_end(canvas);
  wy_context_commit(ctx, WY_COMMIT_FORCE);

  const std::string frame_path = output_dir + "/frame.bmp";
  if (wy_context_capture_bmp(ctx, frame_path.c_str()) != WY_OK) {
    std::fprintf(stderr, "font corpus: frame capture failed: %s\n", wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return 1;
  }

  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    std::fprintf(stderr, "font corpus: pixel capture failed: %s\n", wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return 1;
  }
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
  if (pixels == nullptr || width != static_cast<uint32_t>(kWidth) ||
      height != static_cast<uint32_t>(kHeight)) {
    std::fprintf(stderr, "font corpus: unexpected capture size %ux%u\n", width, height);
    wy_image_release(image);
    wy_context_destroy(ctx);
    return 1;
  }

  bool ok = true;
  std::vector<Metrics> metrics;
  metrics.reserve(regions.size());
  for (const Region& region : regions) {
    const int y0 = static_cast<int>(region.baseline) - 42;
    const int y1 = static_cast<int>(region.baseline) + 12;
    Metrics result = Analyze(pixels, width, height, stride, 30, y0, 930, y1);
    metrics.push_back(result);
    const int ink_width = result.max_x >= result.min_x ? result.max_x - result.min_x + 1 : 0;
    const int ink_height = result.max_y >= result.min_y ? result.max_y - result.min_y + 1 : 0;
    if (result.ink < region.min_ink) {
      ok = false;
      std::fprintf(stderr, "font corpus: %s ink=%zu below %zu\n", region.label, result.ink,
                   region.min_ink);
    }
    if (ink_width < region.min_width || ink_height < 20) {
      ok = false;
      std::fprintf(stderr, "font corpus: %s bbox=%dx%d below %dx20\n", region.label, ink_width,
                   ink_height, region.min_width);
    }
    std::printf("font corpus region=%s ink=%zu bbox=%dx%d hash=%016llx\n", region.label, result.ink,
                ink_width, ink_height, static_cast<unsigned long long>(result.hash));
  }
  for (size_t left = 0; left < metrics.size(); ++left) {
    for (size_t right = left + 1; right < metrics.size(); ++right) {
      if (metrics[left].hash == metrics[right].hash) {
        ok = false;
        std::fprintf(stderr, "font corpus: regions %s and %s render identically\n",
                     regions[left].label, regions[right].label);
      }
    }
  }

  std::string document = "{\n";
  document +=
      "  \"mode\": \"" + std::string(installed_mode ? "installed-fallback" : "bundled") + "\",\n";
  document += "  \"width\": " + std::to_string(kWidth) + ",\n";
  document += "  \"height\": " + std::to_string(kHeight) + ",\n";
  document += "  \"fonts\": {\"cjk\": " + FontJson(cjk, !installed_mode) +
              ", \"arabic\": " + FontJson(arabic, !installed_mode) + ", \"emoji\": " +
              (emoji.handle != 0 ? FontJson(emoji, !installed_mode) : std::string("null")) + "},\n";
  document += "  \"frame\": \"frame.bmp\",\n";
  document += "  \"regions\": [\n";
  for (size_t index = 0; index < std::size(regions); ++index) {
    const Region& region = regions[index];
    const Metrics& result = metrics[index];
    char buffer[512] = {};
    std::snprintf(buffer, sizeof(buffer),
                  "    {\"label\": \"%s\", \"baseline\": %.1f, \"ink\": %zu, "
                  "\"bbox\": [%d, %d, %d, %d], \"hash\": \"%016llx\"}%s\n",
                  region.label, static_cast<double>(region.baseline), result.ink, result.min_x,
                  result.min_y, result.max_x, result.max_y,
                  static_cast<unsigned long long>(result.hash),
                  index + 1 == std::size(regions) ? "" : ",");
    document += buffer;
  }
  document += "  ]\n}\n";
  const std::string metrics_path = output_dir + "/corpus.json";
  if (FILE* file = std::fopen(metrics_path.c_str(), "wb")) {
    std::fwrite(document.data(), 1, document.size(), file);
    std::fclose(file);
  } else {
    ok = false;
    std::fprintf(stderr, "font corpus: cannot write %s\n", metrics_path.c_str());
  }

  wy_image_release(image);
  if (cjk.handle != 0) {
    wy_font_release(ctx, cjk.handle);
  }
  if (arabic.handle != 0) {
    wy_font_release(ctx, arabic.handle);
  }
  if (emoji.handle != 0) {
    wy_font_release(ctx, emoji.handle);
  }
  wy_context_destroy(ctx);
  if (!ok) {
    return 1;
  }
  std::printf("font corpus ok: mode=%s regions=%zu frame=%s metrics=%s\n",
              installed_mode ? "installed-fallback" : "bundled", std::size(regions),
              frame_path.c_str(), metrics_path.c_str());
  std::fflush(stdout);
  return 0;
}
