// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Real Windows framework-window lifecycle/DPI/display gate. It runs only on an
// interactive desktop; a headless CI host returns 77 instead of pretending the
// adapter was exercised.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "test_harness.h"
#include "wenyi/wenyi.h"

namespace {

struct EventProbe {
  bool resized = false;
  bool maximized = false;
  bool restored = false;
  bool focused = false;
  int events = 0;
};

int RecordEvent(void* user, const wy_window_event* event) {
  auto* probe = static_cast<EventProbe*>(user);
  if (probe == nullptr || event == nullptr) {
    return 1;
  }
  ++probe->events;
  switch (event->type) {
    case WY_WINDOW_EVENT_RESIZED:
      probe->resized = true;
      break;
    case WY_WINDOW_EVENT_MAXIMIZED:
      probe->maximized = true;
      break;
    case WY_WINDOW_EVENT_RESTORED:
      probe->restored = true;
      break;
    case WY_WINDOW_EVENT_FOCUS_GAINED:
      probe->focused = true;
      break;
    case WY_WINDOW_EVENT_QUIT:
    case WY_WINDOW_EVENT_CLOSE_REQUESTED:
      return 1;
    default:
      break;
  }
  return 0;
}

bool PumpUntil(wy_window* window, EventProbe* probe, bool EventProbe::* flag, int timeout_ms) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (std::chrono::steady_clock::now() < deadline) {
    if (wy_window_pump_events(window, &RecordEvent, probe) != WY_OK) {
      return false;
    }
    if (flag == nullptr || probe->*flag) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return flag == nullptr || probe->*flag;
}

bool ProcessIsPerMonitorDpiAware() {
  const DPI_AWARENESS_CONTEXT context = GetThreadDpiAwarenessContext();
  return GetAwarenessFromDpiAwarenessContext(context) == DPI_AWARENESS_PER_MONITOR_AWARE;
}

bool LayoutMatchesWindow(wy_context* ctx, const wy_window_metrics& metrics) {
  wy_scale_info scale = {};
  if (wy_context_get_scale_info(ctx, &scale) != WY_OK) {
    return false;
  }
  return scale.layout_width == metrics.logical_width &&
         scale.layout_height == metrics.logical_height &&
         scale.physical_width == metrics.pixel_width &&
         scale.physical_height == metrics.pixel_height;
}

// A percent-sized child proves scene geometry reflowed with the real client
// area, not only that the context counters changed.
bool ProbeTracksLayout(wy_context* ctx, wy_node probe) {
  wy_scale_info scale = {};
  if (wy_context_get_scale_info(ctx, &scale) != WY_OK) {
    return false;
  }
  const wy_rect layout = wy_node_get_layout(ctx, probe);
  return std::fabs(layout.w - static_cast<float>(scale.layout_width)) <= 1.0f &&
         std::fabs(layout.h - static_cast<float>(scale.layout_height)) <= 1.0f;
}

bool PumpUntilLayout(wy_window* window, wy_context* ctx, wy_window_metrics* metrics,
                     int timeout_ms) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (std::chrono::steady_clock::now() < deadline) {
    if (wy_window_pump_events(window, nullptr, nullptr) != WY_OK) {
      return false;
    }
    if (wy_window_get_metrics(window, metrics, sizeof(*metrics)) == WY_OK &&
        LayoutMatchesWindow(ctx, *metrics)) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return wy_window_get_metrics(window, metrics, sizeof(*metrics)) == WY_OK &&
         LayoutMatchesWindow(ctx, *metrics);
}

bool FrameHasCornerColor(wy_context* ctx, const wy_window_metrics& metrics, wy_color color,
                         const char* label) {
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    std::fprintf(stderr, "responsive reflow: %s capture failed: %s\n", label,
                 wy_context_last_error(ctx));
    return false;
  }
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
  bool ok = pixels != nullptr && width == static_cast<uint32_t>(metrics.pixel_width) &&
            height == static_cast<uint32_t>(metrics.pixel_height);
  if (ok) {
    const int x = static_cast<int>(width) - 3;
    const int y = static_cast<int>(height) - 3;
    const uint8_t* pixel = pixels + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4;
    ok = std::abs(static_cast<int>(pixel[0]) - color.r) <= 2 &&
         std::abs(static_cast<int>(pixel[1]) - color.g) <= 2 &&
         std::abs(static_cast<int>(pixel[2]) - color.b) <= 2;
    if (!ok) {
      std::fprintf(stderr, "responsive reflow: %s pixel=(%u,%u,%u) expected=(%u,%u,%u) at %dx%d\n",
                   label, pixel[0], pixel[1], pixel[2], color.r, color.g, color.b, x, y);
    }
  }
  wy_image_release(image);
  return ok;
}

constexpr wy_color kResponsiveFill{18, 52, 86, 255};

}  // namespace

int main() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 960;
  config.height = 640;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.headless = 0;
  config.allow_software_fallback = 1;
  wy_context* ctx = nullptr;
  if (wy_context_create_ex(&config, &ctx) != WY_OK || ctx == nullptr) {
    std::printf("windows window lifecycle skipped: context unavailable\n");
    return 77;
  }

  const uint32_t display_count = wy_context_get_display_count(ctx);
  if (display_count == 0) {
    std::printf("windows window lifecycle skipped: no display adapter\n");
    wy_context_destroy(ctx);
    return 77;
  }
  uint32_t primary_index = 0;
  wy_display_info primary = {};
  wy_display_info_init(&primary);
  bool found_primary = false;
  for (uint32_t index = 0; index < display_count; ++index) {
    wy_display_info info = {};
    wy_display_info_init(&info);
    if (wy_context_get_display_info(ctx, index, &info) != WY_OK) {
      continue;
    }
    if (info.primary != 0) {
      primary = info;
      primary_index = index;
      found_primary = true;
      break;
    }
  }
  if (!found_primary) {
    wy_display_info_init(&primary);
    if (wy_context_get_display_info(ctx, 0, &primary) != WY_OK) {
      std::printf("windows window lifecycle skipped: display query failed\n");
      wy_context_destroy(ctx);
      return 77;
    }
  }
  WY_TEST_CHECK(primary.scale > 0.0f);
  WY_TEST_CHECK(primary.bounds.w > 0.0f && primary.bounds.h > 0.0f);
  WY_TEST_CHECK(primary.work_area.w > 0.0f && primary.work_area.h > 0.0f);
  WY_TEST_CHECK(primary.work_area.w <= primary.bounds.w);
  WY_TEST_CHECK(primary.work_area.h <= primary.bounds.h);

  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = "wenyi Windows lifecycle gate";
  desc.width = 960;
  desc.height = 640;
  desc.resizable = 1;
  desc.high_dpi = 1;
  desc.display_index = primary_index;
  desc.centered = 1;
  desc.fit_to_work_area = 1;
  wy_window* window = nullptr;
  const wy_status create_status = wy_window_create(ctx, &desc, &window);
  if (create_status != WY_OK || window == nullptr) {
    std::printf("windows window lifecycle skipped: window unavailable (%s)\n",
                wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return 77;
  }

  WY_TEST_CHECK(ProcessIsPerMonitorDpiAware());

  // The root fills the framework-owned layout viewport. Its painted extent is
  // the pixel evidence that the layout reflowed with the real client area.
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.width.kind = WY_LENGTH_PERCENT;
  root_style.width.value = 100.0f;
  root_style.height.kind = WY_LENGTH_PERCENT;
  root_style.height.value = 100.0f;
  root_style.background = kResponsiveFill;
  WY_TEST_CHECK(wy_node_set_style(ctx, wy_context_root(ctx), &root_style) == WY_OK);

  wy_style probe_style = {};
  wy_style_init(&probe_style, sizeof(probe_style));
  probe_style.position = WY_POSITION_ABSOLUTE;
  probe_style.left.kind = WY_LENGTH_PX;
  probe_style.left.value = 0.0f;
  probe_style.top.kind = WY_LENGTH_PX;
  probe_style.top.value = 0.0f;
  probe_style.width.kind = WY_LENGTH_PERCENT;
  probe_style.width.value = 100.0f;
  probe_style.height.kind = WY_LENGTH_PERCENT;
  probe_style.height.value = 100.0f;
  const wy_node reflow_probe = wy_box_create(ctx, wy_context_root(ctx), &probe_style);
  WY_TEST_CHECK(reflow_probe != 0);

  wy_window_metrics metrics = {};
  WY_TEST_CHECK(wy_window_get_metrics(window, &metrics, sizeof(metrics)) == WY_OK);
  WY_TEST_CHECK(metrics.logical_width > 0 && metrics.logical_height > 0);
  WY_TEST_CHECK(metrics.pixel_width > 0 && metrics.pixel_height > 0);
  WY_TEST_CHECK(metrics.display_scale > 0.0f);
  WY_TEST_CHECK(metrics.visible == 1);
  WY_TEST_CHECK(LayoutMatchesWindow(ctx, metrics));
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(LayoutMatchesWindow(ctx, metrics));
  WY_TEST_CHECK(ProbeTracksLayout(ctx, reflow_probe));
  const bool initial_pixels = FrameHasCornerColor(ctx, metrics, kResponsiveFill, "initial");
  WY_TEST_CHECK(initial_pixels);
  wy_scale_info initial_scale = {};
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &initial_scale) == WY_OK);
  // high_dpi=1 must preserve the logical client size and scale the native
  // surface by the monitor's content scale (1:1 on a 100% display).
  WY_TEST_CHECK(std::fabs(metrics.scale - metrics.display_scale) < 0.02f);
  WY_TEST_CHECK(
      std::llabs(static_cast<long long>(metrics.pixel_width) -
                 static_cast<long long>(std::llround(static_cast<double>(metrics.logical_width) *
                                                     metrics.display_scale))) <= 1);
  WY_TEST_CHECK(
      std::llabs(static_cast<long long>(metrics.pixel_height) -
                 static_cast<long long>(std::llround(static_cast<double>(metrics.logical_height) *
                                                     metrics.display_scale))) <= 1);
  const float logical_work_width = primary.work_area.w / primary.scale;
  const float logical_work_height = primary.work_area.h / primary.scale;
  WY_TEST_CHECK(static_cast<float>(metrics.logical_width) <= logical_work_width + 1.0f);
  WY_TEST_CHECK(static_cast<float>(metrics.logical_height) <= logical_work_height + 1.0f);

  wy_display_info window_display = {};
  wy_display_info_init(&window_display);
  WY_TEST_CHECK(wy_window_get_display(window, &window_display) == WY_OK);
  WY_TEST_CHECK(window_display.index == primary_index);
  WY_TEST_CHECK(window_display.primary == primary.primary);
  WY_TEST_CHECK(std::fabs(window_display.scale - primary.scale) < 0.01f);

  EventProbe probe;
  WY_TEST_CHECK(wy_window_pump_events(window, &RecordEvent, &probe) == WY_OK);

  wy_present_stats present_before_resize = {};
  wy_present_stats_init(&present_before_resize);
  WY_TEST_CHECK(wy_context_get_present_stats(ctx, &present_before_resize) == WY_OK);
  wy_frame_stats frame_before_resize = {};
  WY_TEST_CHECK(wy_context_get_frame_stats(ctx, &frame_before_resize) == WY_OK);
  wy_scale_info scale_before_resize = {};
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &scale_before_resize) == WY_OK);
  const int32_t resize_width = 720;
  const int32_t resize_height = 480;
  WY_TEST_CHECK(wy_window_resize(window, resize_width, resize_height) == WY_OK);
  // Programmatic resize must also reflow, commit and present immediately
  // instead of waiting for the next caller-driven frame iteration.
  WY_TEST_CHECK(wy_window_get_metrics(window, &metrics, sizeof(metrics)) == WY_OK);
  WY_TEST_CHECK(LayoutMatchesWindow(ctx, metrics));
  WY_TEST_CHECK(ProbeTracksLayout(ctx, reflow_probe));
  wy_scale_info immediate_resize_scale = {};
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &immediate_resize_scale) == WY_OK);
  WY_TEST_CHECK(immediate_resize_scale.layout_passes > scale_before_resize.layout_passes);
  wy_frame_stats immediate_resize_frame = {};
  WY_TEST_CHECK(wy_context_get_frame_stats(ctx, &immediate_resize_frame) == WY_OK);
  WY_TEST_CHECK(immediate_resize_frame.frame_index > frame_before_resize.frame_index);
  wy_present_stats immediate_resize_present = {};
  WY_TEST_CHECK(wy_context_get_present_stats(ctx, &immediate_resize_present) == WY_OK);
  WY_TEST_CHECK(immediate_resize_present.present_frames > present_before_resize.present_frames);
  WY_TEST_CHECK(immediate_resize_present.software_presents >
                present_before_resize.software_presents);
  WY_TEST_CHECK(FrameHasCornerColor(ctx, metrics, kResponsiveFill, "programmatic live resize"));
  WY_TEST_CHECK(PumpUntil(window, &probe, &EventProbe::resized, 2000));
  WY_TEST_CHECK(wy_window_get_metrics(window, &metrics, sizeof(metrics)) == WY_OK);
  WY_TEST_CHECK(metrics.logical_width > 0 && metrics.logical_height > 0);
  WY_TEST_CHECK(metrics.pixel_width >= resize_width && metrics.pixel_height >= resize_height);
  WY_TEST_CHECK(std::fabs(metrics.scale - metrics.display_scale) < 0.02f);
  WY_TEST_CHECK(
      std::llabs(static_cast<long long>(metrics.pixel_width) -
                 static_cast<long long>(std::llround(static_cast<double>(metrics.logical_width) *
                                                     metrics.display_scale))) <= 1);
  WY_TEST_CHECK(
      std::llabs(static_cast<long long>(metrics.pixel_height) -
                 static_cast<long long>(std::llround(static_cast<double>(metrics.logical_height) *
                                                     metrics.display_scale))) <= 1);

  // The real resize must reflow the layout viewport and repaint the newly
  // available area; a fixed letterboxed scene would fail these checks.
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(LayoutMatchesWindow(ctx, metrics));
  WY_TEST_CHECK(ProbeTracksLayout(ctx, reflow_probe));
  wy_scale_info resized_scale = {};
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &resized_scale) == WY_OK);
  WY_TEST_CHECK(resized_scale.layout_passes > initial_scale.layout_passes);
  const bool resize_pixels = FrameHasCornerColor(ctx, metrics, kResponsiveFill, "resize");
  WY_TEST_CHECK(resize_pixels);

  // External native resize uses the same WM_WINDOWPOSCHANGED/SDL event path as
  // the Windows modal drag loop. The live handler must reflow, commit and
  // present immediately without polling events or calling commit/present.
  HWND native_hwnd = FindWindowW(nullptr, L"wenyi Windows lifecycle gate");
  WY_TEST_CHECK(native_hwnd != nullptr);
  if (native_hwnd != nullptr) {
    RECT window_rect = {};
    WY_TEST_CHECK(GetWindowRect(native_hwnd, &window_rect) != 0);
    wy_frame_stats native_frame_before = {};
    WY_TEST_CHECK(wy_context_get_frame_stats(ctx, &native_frame_before) == WY_OK);
    wy_present_stats native_present_before = {};
    wy_present_stats_init(&native_present_before);
    WY_TEST_CHECK(wy_context_get_present_stats(ctx, &native_present_before) == WY_OK);
    const int32_t before_native_width = metrics.pixel_width;
    const int32_t before_native_height = metrics.pixel_height;
    const int outer_width = (window_rect.right - window_rect.left) + 64;
    const int outer_height = (window_rect.bottom - window_rect.top) + 48;
    WY_TEST_CHECK(SetWindowPos(native_hwnd, nullptr, 0, 0, outer_width, outer_height,
                               SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
    WY_TEST_CHECK(wy_window_get_metrics(window, &metrics, sizeof(metrics)) == WY_OK);
    WY_TEST_CHECK(metrics.pixel_width > before_native_width &&
                  metrics.pixel_height > before_native_height);
    WY_TEST_CHECK(LayoutMatchesWindow(ctx, metrics));
    WY_TEST_CHECK(ProbeTracksLayout(ctx, reflow_probe));
    wy_frame_stats native_frame_after = {};
    WY_TEST_CHECK(wy_context_get_frame_stats(ctx, &native_frame_after) == WY_OK);
    WY_TEST_CHECK(native_frame_after.frame_index > native_frame_before.frame_index);
    wy_present_stats native_present_after = {};
    WY_TEST_CHECK(wy_context_get_present_stats(ctx, &native_present_after) == WY_OK);
    WY_TEST_CHECK(native_present_after.present_frames > native_present_before.present_frames);
    WY_TEST_CHECK(native_present_after.software_presents > native_present_before.software_presents);
    WY_TEST_CHECK(FrameHasCornerColor(ctx, metrics, kResponsiveFill, "native live resize"));
  }

  // Real-window scale contract: page zoom reflows inside the unchanged physical
  // client area; pinch zoom is transform-only. DPI is unchanged on this host.
  wy_scale_info base_scale = {};
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &base_scale) == WY_OK);
  const int32_t real_logical_width = metrics.logical_width;
  const int32_t real_logical_height = metrics.logical_height;
  WY_TEST_CHECK(wy_window_set_page_zoom(window, 1.5f) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_scale_info page_scale = {};
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &page_scale) == WY_OK);
  WY_TEST_CHECK(page_scale.layout_width ==
                std::max(1, static_cast<int32_t>(std::lround(real_logical_width / 1.5))));
  WY_TEST_CHECK(page_scale.layout_height ==
                std::max(1, static_cast<int32_t>(std::lround(real_logical_height / 1.5))));
  WY_TEST_CHECK(page_scale.physical_width == metrics.pixel_width);
  WY_TEST_CHECK(page_scale.layout_passes > base_scale.layout_passes);
  const uint64_t passes_before_pinch = page_scale.layout_passes;
  WY_TEST_CHECK(wy_window_set_pinch_zoom(window, 2.0f) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_scale_info pinch_scale = {};
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &pinch_scale) == WY_OK);
  WY_TEST_CHECK(pinch_scale.layout_width == page_scale.layout_width &&
                pinch_scale.layout_height == page_scale.layout_height);
  WY_TEST_CHECK(pinch_scale.layout_passes == passes_before_pinch);
  WY_TEST_CHECK(std::fabs(pinch_scale.render_scale -
                          pinch_scale.device_scale * pinch_scale.page_zoom * 2.0f) < 0.02f);
  WY_TEST_CHECK(wy_window_set_pinch_zoom(window, 1.0f) == WY_OK);
  WY_TEST_CHECK(wy_window_set_page_zoom(window, 1.0f) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  const int32_t before_max_width = metrics.pixel_width;
  const int32_t before_max_logical_width = metrics.logical_width;
  WY_TEST_CHECK(wy_window_maximize(window) == WY_OK);
  WY_TEST_CHECK(PumpUntil(window, &probe, &EventProbe::maximized, 3000));
  WY_TEST_CHECK(PumpUntilLayout(window, ctx, &metrics, 3000));
  WY_TEST_CHECK(metrics.maximized == 1);
  WY_TEST_CHECK(metrics.pixel_width >= before_max_width);
  WY_TEST_CHECK(metrics.logical_width >= before_max_logical_width);
  WY_TEST_CHECK(LayoutMatchesWindow(ctx, metrics));
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(ProbeTracksLayout(ctx, reflow_probe));
  const bool maximize_pixels = FrameHasCornerColor(ctx, metrics, kResponsiveFill, "maximize");
  WY_TEST_CHECK(maximize_pixels);
  const int32_t maximized_logical_width = metrics.logical_width;
  const int32_t maximized_logical_height = metrics.logical_height;
  const int32_t maximized_pixel_width = metrics.pixel_width;
  const int32_t maximized_pixel_height = metrics.pixel_height;

  WY_TEST_CHECK(wy_window_restore(window) == WY_OK);
  WY_TEST_CHECK(PumpUntil(window, &probe, &EventProbe::restored, 3000));
  WY_TEST_CHECK(PumpUntilLayout(window, ctx, &metrics, 3000));
  WY_TEST_CHECK(metrics.maximized == 0);
  WY_TEST_CHECK(LayoutMatchesWindow(ctx, metrics));
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(ProbeTracksLayout(ctx, reflow_probe));
  const bool restore_pixels = FrameHasCornerColor(ctx, metrics, kResponsiveFill, "restore");
  WY_TEST_CHECK(restore_pixels);

  WY_TEST_CHECK(wy_context_present(ctx) == WY_OK);
  wy_present_stats present = {};
  wy_present_stats_init(&present);
  WY_TEST_CHECK(wy_context_get_present_stats(ctx, &present) == WY_OK);
  WY_TEST_CHECK(present.present_frames >= 1);
  WY_TEST_CHECK(present.software_presents >= 1);
  WY_TEST_CHECK(present.present_readbacks == 0 && present.present_downloads == 0);

  wy_scale_info final_scale = {};
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &final_scale) == WY_OK);
  std::printf(
      "windows window lifecycle ok: displays=%u primary=%u bounds=%.0fx%.0f work=%.0fx%.0f "
      "scale=%.2f window=%dx%d pixel=%dx%d layout=%dx%d max=%dx%d/%dx%d pixels=%d/%d/%d/%d "
      "events=%d\n",
      display_count, primary_index, static_cast<double>(primary.bounds.w),
      static_cast<double>(primary.bounds.h), static_cast<double>(primary.work_area.w),
      static_cast<double>(primary.work_area.h), static_cast<double>(primary.scale),
      metrics.logical_width, metrics.logical_height, metrics.pixel_width, metrics.pixel_height,
      final_scale.layout_width, final_scale.layout_height, maximized_logical_width,
      maximized_logical_height, maximized_pixel_width, maximized_pixel_height,
      initial_pixels ? 1 : 0, resize_pixels ? 1 : 0, maximize_pixels ? 1 : 0,
      restore_pixels ? 1 : 0, probe.events);

  wy_window_destroy(window);
  wy_context_destroy(ctx);
  return wenyi_test::Failures() == 0 ? 0 : 1;
}
