// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Windows x64 compatibility capability matrix gate. It creates a real hidden
// framework window through the SDL3 adapter, measures the public capability
// groups, presents one software frame and writes a machine-readable matrix.
// A host without an interactive desktop returns 77; it never reports a pass
// for an untested desktop adapter.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "test_harness.h"
#include "wenyi/wenyi.h"

namespace {

constexpr uint32_t kSoftware2DCaps =
    WY_RENDER_CAP_2D | WY_RENDER_CAP_PATH_FILL | WY_RENDER_CAP_PATH_STROKE |
    WY_RENDER_CAP_GRADIENT | WY_RENDER_CAP_CLIP | WY_RENDER_CAP_LAYER | WY_RENDER_CAP_BLUR |
    WY_RENDER_CAP_SHADOW | WY_RENDER_CAP_IMAGE | WY_RENDER_CAP_TEXT | WY_RENDER_CAP_VIEW3D;

constexpr uint32_t kExpectedInputCaps =
    WY_INPUT_CAP_POINTER | WY_INPUT_CAP_MULTI_POINTER | WY_INPUT_CAP_PRESSURE | WY_INPUT_CAP_TOUCH |
    WY_INPUT_CAP_PEN | WY_INPUT_CAP_GESTURE | WY_INPUT_CAP_CURSOR | WY_INPUT_CAP_POINTER_CAPTURE;

constexpr uint32_t kExpectedServiceCaps =
    WY_SERVICE_CAP_CLIPBOARD_TEXT | WY_SERVICE_CAP_DRAG_DROP | WY_SERVICE_CAP_DIALOG_OPEN |
    WY_SERVICE_CAP_DIALOG_SAVE | WY_SERVICE_CAP_DIALOG_MESSAGE | WY_SERVICE_CAP_SYSTEM_THEME;

constexpr uint32_t kExpectedFontCaps = WY_FONT_CAP_FONT_DIR | WY_FONT_CAP_SYSTEM_FALLBACK;

const char* BoolText(bool value) { return value ? "true" : "false"; }

bool HasAll(uint32_t value, uint32_t mask) { return (value & mask) == mask; }

int QueryMode(wy_window* window, int32_t mode) {
  uint8_t supported = 0;
  if (wy_window_query_present_mode(window, mode, &supported) != WY_OK) {
    return -1;
  }
  return supported != 0 ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
  std::string out_path = "windows_compat_matrix.json";
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--out") == 0 && index + 1 < argc) {
      out_path = argv[++index];
    }
  }

  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 420;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.headless = 0;
  config.allow_software_fallback = 1;
  config.platform_id = "sdl3";
  config.backend_id = "software";
  config.font_dir = WY_FONT_DIR;

  wy_context* ctx = nullptr;
  const wy_status context_status = wy_context_create_ex(&config, &ctx);
  if (context_status != WY_OK || ctx == nullptr) {
    std::printf("windows compat matrix skipped: context unavailable (%s)\n",
                context_status == WY_OK ? "null" : "create failed");
    return 77;
  }

  wy_window_desc window_desc = {};
  wy_window_desc_init(&window_desc, sizeof(window_desc));
  window_desc.title = "wenyi Windows compatibility matrix";
  window_desc.width = 640;
  window_desc.height = 420;
  window_desc.hidden = 1;
  window_desc.high_dpi = 1;
  wy_window* window = nullptr;
  if (wy_window_create(ctx, &window_desc, &window) != WY_OK || window == nullptr) {
    std::printf("windows compat matrix skipped: window unavailable (%s)\n",
                wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return 77;
  }
  wy_window_show(window, 1);

  wy_info info = {};
  WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
  WY_TEST_CHECK(info.platform_id != nullptr && std::strcmp(info.platform_id, "sdl3") == 0);
  WY_TEST_CHECK(info.backend_id != nullptr && std::strcmp(info.backend_id, "software") == 0);
  WY_TEST_CHECK(HasAll(info.capabilities, kSoftware2DCaps));
  WY_TEST_CHECK(HasAll(info.input_capabilities, kExpectedInputCaps));
  WY_TEST_CHECK(HasAll(info.service_capabilities, kExpectedServiceCaps));
  WY_TEST_CHECK(HasAll(info.font_capabilities, kExpectedFontCaps));
  WY_TEST_CHECK((info.font_capabilities & WY_FONT_CAP_COLOR_EMOJI) == 0);
  WY_TEST_CHECK(info.display_scale > 0.0f);

  const uint32_t display_count = wy_context_get_display_count(ctx);
  WY_TEST_CHECK(display_count >= 1);
  wy_display_info primary = {};
  wy_display_info_init(&primary);
  bool found_primary = false;
  for (uint32_t index = 0; index < display_count; ++index) {
    wy_display_info display = {};
    wy_display_info_init(&display);
    if (wy_context_get_display_info(ctx, index, &display) != WY_OK) {
      continue;
    }
    WY_TEST_CHECK(display.scale > 0.0f);
    WY_TEST_CHECK(display.bounds.w > 0.0f && display.bounds.h > 0.0f);
    WY_TEST_CHECK(display.work_area.w > 0.0f && display.work_area.h > 0.0f);
    if (!found_primary && display.primary != 0) {
      primary = display;
      found_primary = true;
    }
  }
  WY_TEST_CHECK(found_primary);

  wy_window_metrics metrics = {};
  WY_TEST_CHECK(wy_window_get_metrics(window, &metrics, sizeof(metrics)) == WY_OK);
  WY_TEST_CHECK(metrics.logical_width > 0 && metrics.logical_height > 0);
  WY_TEST_CHECK(metrics.pixel_width > 0 && metrics.pixel_height > 0);
  WY_TEST_CHECK(metrics.display_scale > 0.0f && metrics.scale > 0.0f);
  WY_TEST_CHECK(std::fabs(metrics.scale - metrics.display_scale) < 0.02f);
  WY_TEST_CHECK(
      std::llabs(static_cast<long long>(metrics.pixel_width) -
                 static_cast<long long>(std::llround(static_cast<double>(metrics.logical_width) *
                                                     metrics.display_scale))) <= 1);
  WY_TEST_CHECK(
      std::llabs(static_cast<long long>(metrics.pixel_height) -
                 static_cast<long long>(std::llround(static_cast<double>(metrics.logical_height) *
                                                     metrics.display_scale))) <= 1);

  wy_display_info window_display = {};
  wy_display_info_init(&window_display);
  WY_TEST_CHECK(wy_window_get_display(window, &window_display) == WY_OK);
  WY_TEST_CHECK(window_display.primary == primary.primary);
  WY_TEST_CHECK(std::fabs(window_display.scale - primary.scale) < 0.01f);

  wy_system_theme theme = {};
  wy_system_theme_init(&theme);
  WY_TEST_CHECK(wy_context_get_system_theme(ctx, &theme) == WY_OK);
  WY_TEST_CHECK(theme.color_scheme != WY_COLOR_SCHEME_UNKNOWN ||
                (theme.flags & WY_SYSTEM_THEME_HIGH_CONTRAST) != 0);
  wy_info themed_info = {};
  WY_TEST_CHECK(wy_context_get_info(ctx, &themed_info, sizeof(themed_info)) == WY_OK);
  WY_TEST_CHECK(themed_info.system_theme.color_scheme == theme.color_scheme);
  WY_TEST_CHECK(themed_info.system_theme.flags == theme.flags);

  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{18, 52, 86, 255};
  WY_TEST_CHECK(wy_node_set_style(ctx, wy_context_root(ctx), &root_style) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_context_present(ctx) == WY_OK);
  wy_present_stats present = {};
  wy_present_stats_init(&present);
  WY_TEST_CHECK(wy_context_get_present_stats(ctx, &present) == WY_OK);
  WY_TEST_CHECK(present.software_presents >= 1);
  WY_TEST_CHECK(present.present_readbacks == 0 && present.present_downloads == 0);

  int32_t selected_mode = -1;
  WY_TEST_CHECK(wy_window_get_present_mode(window, &selected_mode) == WY_OK);
  WY_TEST_CHECK(selected_mode >= WY_PRESENT_MODE_DEFAULT &&
                selected_mode <= WY_PRESENT_MODE_IMMEDIATE);
  const int vsync_supported = QueryMode(window, WY_PRESENT_MODE_VSYNC);
  const int mailbox_supported = QueryMode(window, WY_PRESENT_MODE_MAILBOX);
  const int immediate_supported = QueryMode(window, WY_PRESENT_MODE_IMMEDIATE);
  WY_TEST_CHECK(vsync_supported >= 0);
  WY_TEST_CHECK(mailbox_supported >= 0);
  WY_TEST_CHECK(immediate_supported >= 0);

  std::filesystem::path path(out_path);
  if (path.has_parent_path()) {
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
  }
  std::ofstream out(path);
  if (!out) {
    std::fprintf(stderr, "windows compat matrix failed: cannot write %s\n", out_path.c_str());
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }
  out << "{\n"
      << "  \"platform\": \"windows-x64\",\n"
      << "  \"platform_id\": \"" << (info.platform_id != nullptr ? info.platform_id : "") << "\",\n"
      << "  \"backend_id\": \"" << (info.backend_id != nullptr ? info.backend_id : "") << "\",\n"
      << "  \"display_scale\": " << info.display_scale << ",\n"
      << "  \"display_count\": " << display_count << ",\n"
      << "  \"display\": {\"primary_scale\": " << primary.scale << ", \"bounds\": ["
      << primary.bounds.w << ", " << primary.bounds.h << "]"
      << ", \"work_area\": [" << primary.work_area.w << ", " << primary.work_area.h << "]},\n"
      << "  \"window\": {\"logical\": [" << metrics.logical_width << ", " << metrics.logical_height
      << "], \"pixel\": [" << metrics.pixel_width << ", " << metrics.pixel_height
      << "], \"scale\": " << metrics.scale << ", \"display_scale\": " << metrics.display_scale
      << "},\n"
      << "  \"capabilities\": {\n"
      << "    \"render\": " << info.capabilities << ",\n"
      << "    \"render_2d\": " << BoolText(HasAll(info.capabilities, kSoftware2DCaps)) << ",\n"
      << "    \"input\": " << info.input_capabilities << ",\n"
      << "    \"input_pointer_touch_pen_gesture\": "
      << BoolText(HasAll(info.input_capabilities, kExpectedInputCaps)) << ",\n"
      << "    \"services\": " << info.service_capabilities << ",\n"
      << "    \"services_clipboard_drop_dialog_theme\": "
      << BoolText(HasAll(info.service_capabilities, kExpectedServiceCaps)) << ",\n"
      << "    \"fonts\": " << info.font_capabilities << ",\n"
      << "    \"font_dir_and_fallback\": "
      << BoolText(HasAll(info.font_capabilities, kExpectedFontCaps)) << ",\n"
      << "    \"color_emoji\": "
      << BoolText((info.font_capabilities & WY_FONT_CAP_COLOR_EMOJI) != 0) << "\n"
      << "  },\n"
      << "  \"theme\": {\"color_scheme\": " << theme.color_scheme << ", \"flags\": " << theme.flags
      << ", \"high_contrast\": " << BoolText((theme.flags & WY_SYSTEM_THEME_HIGH_CONTRAST) != 0)
      << ", \"reduced_motion\": " << BoolText((theme.flags & WY_SYSTEM_THEME_REDUCED_MOTION) != 0)
      << ", \"system_colors\": " << BoolText((theme.flags & WY_SYSTEM_THEME_SYSTEM_COLORS) != 0)
      << "},\n"
      << "  \"present\": {\"selected_mode\": " << selected_mode
      << ", \"vsync_supported\": " << vsync_supported
      << ", \"mailbox_supported\": " << mailbox_supported
      << ", \"immediate_supported\": " << immediate_supported
      << ", \"software_presents\": " << present.software_presents
      << ", \"readbacks\": " << present.present_readbacks
      << ", \"downloads\": " << present.present_downloads << "}\n"
      << "}\n";
  out.close();

  std::printf(
      "windows compat matrix ok: platform=%s backend=%s displays=%u scale=%.2f "
      "render=0x%x input=0x%x services=0x%x fonts=0x%x software_presents=%u\n",
      info.platform_id != nullptr ? info.platform_id : "?",
      info.backend_id != nullptr ? info.backend_id : "?", display_count,
      static_cast<double>(info.display_scale), info.capabilities, info.input_capabilities,
      info.service_capabilities, info.font_capabilities, present.software_presents);

  wy_window_destroy(window);
  wy_context_destroy(ctx);
  return wenyi_test::Failures() == 0 ? 0 : 1;
}
