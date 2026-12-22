// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Real Windows custom-chrome lifecycle gate. It verifies that a frameless
// framework window keeps native resize/drag hit-testing, receives a work-area
// clamped maximize, presents two independent windows, and reports unsupported
// custom chrome honestly when the window kept its native titlebar.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <dwmapi.h>
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

#include "test_harness.h"
#include "wenyi/wenyi.h"

namespace {

constexpr wchar_t kMainTitle[] = L"wenyi custom chrome gate A";
constexpr wchar_t kSecondaryTitle[] = L"wenyi custom chrome gate B";

bool PumpUntil(wy_window* window, int32_t event_type, wy_window_event* result, int timeout_ms) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (std::chrono::steady_clock::now() < deadline) {
    wy_window_event event = {};
    wy_window_event_init(&event);
    if (wy_window_poll_event(window, &event) == WY_OK && event.type != WY_WINDOW_EVENT_NONE) {
      if (result != nullptr) {
        *result = event;
      }
      if (event.type == event_type) {
        return true;
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return false;
}

bool PumpFrames(wy_window* window, int frames) {
  for (int index = 0; index < frames; ++index) {
    wy_window_pump_events(window, nullptr, nullptr);
    if (wy_window_commit(window, WY_COMMIT_NONE) == 0) {
      wy_window_commit(window, WY_COMMIT_FORCE);
    }
    if (wy_window_present(window) != WY_OK) {
      return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return true;
}

LRESULT HitTestClient(HWND hwnd, int x, int y) {
  POINT point = {x, y};
  ClientToScreen(hwnd, &point);
  return SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(point.x, point.y));
}

bool RectNear(const RECT& left, const RECT& right, int tolerance) {
  return std::abs(left.left - right.left) <= tolerance &&
         std::abs(left.top - right.top) <= tolerance &&
         std::abs(left.right - right.right) <= tolerance &&
         std::abs(left.bottom - right.bottom) <= tolerance;
}

}  // namespace

int main() {
  const HDESK desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
  if (desktop == nullptr) {
    std::printf("windows custom chrome skipped: no interactive desktop (%lu)\n",
                static_cast<unsigned long>(GetLastError()));
    return 77;
  }
  CloseDesktop(desktop);

  wy_config config = {};
  wy_config_init(&config);
  config.width = 520;
  config.height = 360;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.headless = 0;
  config.allow_software_fallback = 1;
  wy_context* ctx = nullptr;
  if (wy_context_create_ex(&config, &ctx) != WY_OK || ctx == nullptr) {
    std::printf("windows custom chrome skipped: context unavailable\n");
    return 77;
  }

  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = "wenyi custom chrome gate A";
  desc.width = 520;
  desc.height = 360;
  desc.hidden = 1;
  desc.custom_chrome = 1;
  desc.centered = 1;
  wy_window* main = nullptr;
  if (wy_window_create(ctx, &desc, &main) != WY_OK || main == nullptr) {
    std::printf("windows custom chrome skipped: custom window unavailable (%s)\n",
                wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return 77;
  }
  WY_TEST_CHECK(wy_window_get_custom_chrome(main) == 1);
  WY_TEST_CHECK(wy_window_show(main, 1) == WY_OK);

  wy_window_chrome_metrics metrics = {};
  wy_window_chrome_metrics_init(&metrics);
  WY_TEST_CHECK(wy_window_set_chrome_metrics(main, &metrics) == WY_OK);
  int32_t region = -1;
  WY_TEST_CHECK(wy_window_hit_test_chrome(main, 20.0f, 12.0f, &region) == WY_OK &&
                region == WY_WINDOW_CHROME_DRAG);

  HWND hwnd = FindWindowW(nullptr, kMainTitle);
  if (hwnd == nullptr) {
    std::printf("windows custom chrome skipped: native window not found\n");
    wy_window_destroy(main);
    wy_context_destroy(ctx);
    return 77;
  }
  // Frameless means the client area covers the whole native window: the
  // titlebar is drawn by the framework, not by Windows non-client chrome.
  wy_window_metrics window_metrics = {};
  WY_TEST_CHECK(wy_window_get_metrics(main, &window_metrics, sizeof(window_metrics)) == WY_OK);
  const int width = window_metrics.pixel_width;
  const int height = window_metrics.pixel_height;
  WY_TEST_CHECK(width > 0 && height > 0);
  RECT client_rect = {};
  GetClientRect(hwnd, &client_rect);
  WY_TEST_CHECK(client_rect.right - client_rect.left == width);
  WY_TEST_CHECK(client_rect.bottom - client_rect.top == height);
  // Native hit tests use physical client pixels. The drag strip maps to
  // HTCAPTION, the rightmost caption button stays client (the framework widget
  // receives the click) and the edges remain resize borders.
  WY_TEST_CHECK(HitTestClient(hwnd, 20, 12) == HTCAPTION);
  WY_TEST_CHECK(HitTestClient(hwnd, width - 23, 12) == HTCLIENT);
  WY_TEST_CHECK(HitTestClient(hwnd, 2, height / 2) == HTLEFT);
  WY_TEST_CHECK(HitTestClient(hwnd, width - 2, height / 2) == HTRIGHT);
  WY_TEST_CHECK(HitTestClient(hwnd, width / 2, height - 2) == HTBOTTOM);

  WY_TEST_CHECK(PumpFrames(main, 2));
  wy_window_metrics presented = {};
  WY_TEST_CHECK(wy_window_get_metrics(main, &presented, sizeof(presented)) == WY_OK);
  WY_TEST_CHECK(presented.visible == 1);

  // Maximize uses the monitor work area, not the full monitor bounds.
  WY_TEST_CHECK(wy_window_maximize(main) == WY_OK);
  wy_window_event event = {};
  PumpUntil(main, WY_WINDOW_EVENT_MAXIMIZED, &event, 2000);
  WY_TEST_CHECK(wy_window_get_metrics(main, &presented, sizeof(presented)) == WY_OK);
  RECT window_rect = {};
  // DWM's extended frame bounds describe the visible window and exclude the
  // invisible resize border that GetWindowRect includes for a maximized window.
  if (DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &window_rect, sizeof(window_rect)) !=
      S_OK) {
    GetWindowRect(hwnd, &window_rect);
  }
  MONITORINFO monitor = {};
  monitor.cbSize = sizeof(monitor);
  GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor);
  const int tolerance = 2;
  const RECT expected = monitor.rcWork;
  WY_TEST_CHECK(RectNear(window_rect, expected, tolerance));
  WY_TEST_CHECK(presented.maximized == 1);
  WY_TEST_CHECK(wy_window_restore(main) == WY_OK);

  // Fullscreen must not strand the custom-chrome hit-test state or the scene.
  WY_TEST_CHECK(wy_window_set_fullscreen(main, 1) == WY_OK);
  WY_TEST_CHECK(wy_window_get_metrics(main, &presented, sizeof(presented)) == WY_OK);
  WY_TEST_CHECK(presented.fullscreen == 1);
  WY_TEST_CHECK(PumpFrames(main, 1));
  WY_TEST_CHECK(wy_window_set_fullscreen(main, 0) == WY_OK);
  WY_TEST_CHECK(wy_window_get_metrics(main, &presented, sizeof(presented)) == WY_OK);
  WY_TEST_CHECK(presented.fullscreen == 0);

  // A second independent custom window keeps its own scene and present target.
  desc.title = "wenyi custom chrome gate B";
  desc.width = 360;
  desc.height = 240;
  wy_window* secondary = nullptr;
  WY_TEST_CHECK(wy_window_create(ctx, &desc, &secondary) == WY_OK && secondary != nullptr);
  if (secondary != nullptr) {
    WY_TEST_CHECK(wy_window_context(secondary) != wy_window_context(main));
    WY_TEST_CHECK(wy_window_show(secondary, 1) == WY_OK);
    WY_TEST_CHECK(PumpFrames(secondary, 2));
    wy_style root_style = {};
    wy_style_init(&root_style, sizeof(root_style));
    root_style.background = wy_color{30, 140, 80, 255};
    WY_TEST_CHECK(wy_node_set_style(wy_window_context(secondary), wy_window_root(secondary),
                                    &root_style) == WY_OK);
    WY_TEST_CHECK(wy_window_commit(secondary, WY_COMMIT_FORCE) != 0);
    WY_TEST_CHECK(wy_window_present(secondary) == WY_OK);
    wy_window_destroy(main);
    WY_TEST_CHECK(wy_window_present(secondary) == WY_OK);
    WY_TEST_CHECK(wy_context_get_window_count(ctx) == 1);
    wy_window_destroy(secondary);
  } else {
    wy_window_destroy(main);
  }

  // Native-chrome fallback remains intact: custom-only requests report
  // unsupported instead of silently changing to a frameless window.
  wy_window_desc native_desc = {};
  wy_window_desc_init(&native_desc, sizeof(native_desc));
  native_desc.title = "wenyi native chrome gate";
  native_desc.width = 240;
  native_desc.height = 160;
  native_desc.hidden = 1;
  wy_window* native = nullptr;
  WY_TEST_CHECK(wy_window_create(ctx, &native_desc, &native) == WY_OK && native != nullptr);
  if (native != nullptr) {
    WY_TEST_CHECK(wy_window_get_custom_chrome(native) == 0);
    WY_TEST_CHECK(wy_window_hit_test_chrome(native, 10.0f, 10.0f, &region) == WY_ERR_INVALID_STATE);
    WY_TEST_CHECK(wy_window_set_chrome_metrics(native, &metrics) == WY_ERR_UNSUPPORTED);
    wy_window_destroy(native);
  }

  WY_TEST_CHECK(wy_context_get_window_count(ctx) == 0);
  wy_context_destroy(ctx);
  std::printf("windows custom chrome ok: hit-test, maximize work area, two windows, fallback\n");
  return wenyi_test::Failures() == 0 ? 0 : 1;
}
