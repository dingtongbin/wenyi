// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Real Windows system theme + font-provider gate. It creates a hidden
// framework window on the interactive desktop and cross-checks the adapter
// snapshot against Win32 high-contrast/animation policy. It also verifies that
// the context font provider honors WY_FONT_DIR, reports system fallbacks
// deterministically and renders mixed-script text through the default face.
// A host without an interactive desktop returns 77 (not a pass).

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

#include "wenyi/wenyi.h"

namespace {

int Skip(const char* reason) {
  std::printf("windows theme/font gate skipped: %s\n", reason);
  return 77;
}

bool HasInk(const wy_image* image, int threshold) {
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  const uint8_t* pixels = wy_image_data(const_cast<wy_image*>(image), &width, &height, &stride);
  if (pixels == nullptr) {
    return false;
  }
  int ink = 0;
  for (uint32_t y = 0; y < height; ++y) {
    for (uint32_t x = 0; x < width; ++x) {
      const uint8_t* pixel = pixels + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4;
      if (pixel[0] > threshold || pixel[1] > threshold || pixel[2] > threshold) {
        ++ink;
      }
    }
  }
  return ink > 256;
}

}  // namespace

int main() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 420;
  config.height = 220;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.headless = 0;
  config.allow_software_fallback = 1;
  config.font_dir = WY_FONT_DIR;
  wy_context* ctx = nullptr;
  const wy_status context_status = wy_context_create_ex(&config, &ctx);
  if (context_status != WY_OK || ctx == nullptr) {
    return Skip("context unavailable (no interactive desktop)");
  }

  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = "wenyi theme/font gate";
  desc.width = 420;
  desc.height = 220;
  desc.hidden = 1;
  wy_window* window = nullptr;
  if (wy_window_create(ctx, &desc, &window) != WY_OK || window == nullptr) {
    std::printf("windows theme/font gate skipped: window unavailable (%s)\n",
                wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return 77;
  }

  wy_system_theme theme = {};
  wy_system_theme_init(&theme);
  if (wy_context_get_system_theme(ctx, &theme) != WY_OK) {
    std::printf("windows theme/font gate failed: %s\n", wy_context_last_error(ctx));
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }
  if (theme.color_scheme == WY_COLOR_SCHEME_UNKNOWN &&
      (theme.flags & WY_SYSTEM_THEME_HIGH_CONTRAST) == 0) {
    std::printf("windows theme/font gate failed: adapter reported no light/dark/contrast state\n");
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }

  HIGHCONTRASTW high_contrast = {};
  high_contrast.cbSize = sizeof(high_contrast);
  const bool expected_high_contrast =
      SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(high_contrast), &high_contrast, 0) &&
      (high_contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
  BOOL animations_enabled = TRUE;
  const bool expected_reduced_motion =
      SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations_enabled, 0) &&
      animations_enabled == FALSE;
  const bool reported_high_contrast = (theme.flags & WY_SYSTEM_THEME_HIGH_CONTRAST) != 0;
  const bool reported_reduced_motion = (theme.flags & WY_SYSTEM_THEME_REDUCED_MOTION) != 0;
  if (reported_high_contrast != expected_high_contrast ||
      reported_reduced_motion != expected_reduced_motion) {
    std::printf(
        "windows theme/font gate failed: contrast adapter=%d win32=%d motion adapter=%d win32=%d\n",
        reported_high_contrast ? 1 : 0, expected_high_contrast ? 1 : 0,
        reported_reduced_motion ? 1 : 0, expected_reduced_motion ? 1 : 0);
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }
  if (reported_high_contrast) {
    const COLORREF background = GetSysColor(COLOR_WINDOW);
    if ((theme.flags & WY_SYSTEM_THEME_SYSTEM_COLORS) == 0 ||
        theme.background.r != GetRValue(background) ||
        theme.background.g != GetGValue(background) ||
        theme.background.b != GetBValue(background)) {
      std::printf("windows theme/font gate failed: high-contrast system colors not forwarded\n");
      wy_window_destroy(window);
      wy_context_destroy(ctx);
      return 1;
    }
  }

  wy_info info = {};
  if (wy_context_get_info(ctx, &info, sizeof(info)) != WY_OK ||
      (info.service_capabilities & WY_SERVICE_CAP_SYSTEM_THEME) == 0 ||
      info.system_theme.color_scheme != theme.color_scheme ||
      info.system_theme.flags != theme.flags) {
    std::printf("windows theme/font gate failed: wy_info theme contract mismatch\n");
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }
  if ((info.font_capabilities & WY_FONT_CAP_FONT_DIR) == 0 ||
      (info.font_capabilities & WY_FONT_CAP_SYSTEM_FALLBACK) == 0) {
    std::printf("windows theme/font gate failed: font capabilities missing (0x%x)\n",
                info.font_capabilities);
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }

  wy_buffer* font_report = nullptr;
  if (wy_context_dump_font_provider(ctx, &font_report) != WY_OK || font_report == nullptr) {
    std::printf("windows theme/font gate failed: font report unavailable\n");
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }
  uint32_t report_size = 0;
  const char* report_data = wy_buffer_data(font_report, &report_size);
  const std::string report(report_data != nullptr ? report_data : "", report_size);
  wy_buffer_release(font_report);
  if (report.find("\"font_dir_available\":true") == std::string::npos ||
      report.find("Inter-Regular.ttf") == std::string::npos ||
      report.find("\"status\":\"not-wired\"") == std::string::npos) {
    std::printf("windows theme/font gate failed: font_dir/color-emoji report mismatch\n%s\n",
                report.c_str());
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }

  // Default font must be provider-backed and render mixed Latin/CJK text with
  // real ink. The gate does not assert a specific glyph shape; it asserts the
  // provider path, fallback setup and mixed-script rasterization stay alive.
  const wy_font font = wy_font_default(ctx);
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{10, 12, 16, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.font = font;
  text_style.size = 28.0f;
  text_style.color = wy_color{245, 245, 245, 255};
  constexpr const char kMixedText[] = "wenyi theme 字体 日本語";
  wy_text_create(ctx, wy_context_root(ctx), kMixedText,
                 static_cast<uint32_t>(sizeof(kMixedText) - 1), &text_style);
  if (wy_context_commit(ctx, WY_COMMIT_FORCE) == 0) {
    std::printf("windows theme/font gate failed: commit failed\n");
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr || !HasInk(image, 40)) {
    std::printf("windows theme/font gate failed: mixed-script text produced no ink\n");
    if (image != nullptr) {
      wy_image_release(image);
    }
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }
  wy_image_release(image);

  std::ofstream evidence("windows_theme_font_gate.json");
  if (evidence) {
    evidence << "{\n  \"color_scheme\":" << theme.color_scheme << ",\n  \"flags\":" << theme.flags
             << ",\n  \"high_contrast\":" << (reported_high_contrast ? "true" : "false")
             << ",\n  \"reduced_motion\":" << (reported_reduced_motion ? "true" : "false")
             << ",\n  \"font_capabilities\":" << info.font_capabilities
             << ",\n  \"font_report\":" << report << "}\n";
  }
  if (wy_context_capture_bmp(ctx, "windows_theme_font_gate.bmp") != WY_OK) {
    std::printf("windows theme/font gate failed: evidence BMP write failed\n");
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }

  std::printf(
      "windows theme/font gate ok: scheme=%d flags=0x%x font_caps=0x%x evidence=theme_font_gate\n",
      theme.color_scheme, theme.flags, info.font_capabilities);
  wy_window_destroy(window);
  wy_context_destroy(ctx);
  return 0;
}
