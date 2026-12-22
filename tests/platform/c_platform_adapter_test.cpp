// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "adapters/c_adapter_registry.h"
#include "adapters/c_platform_adapter.h"
#include "adapters/platform_adapter.h"
#include "adapters/platform_registry.h"
#include "adapters/sdl3/sdl3_platform_adapter.h"
#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_platform.h"

#if defined(WY_HAVE_SDL3)
#include <SDL3/SDL.h>
#endif

namespace {

struct FakeCalls {
  int create = 0;
  int destroy = 0;
  int create_window = 0;
  int destroy_window = 0;
  int set_title = 0;
  int show = 0;
  int minimize = 0;
  int restore = 0;
  int maximize = 0;
  int window_minimized = 0;
  int fullscreen = 0;
  int resize = 0;
  int software_present = 0;
  int last_resize_width = 0;
  int last_resize_height = 0;
  int last_present_width = 0;
  int last_present_height = 0;
  int last_present_stride = 0;
  int last_present_first_pixel = -1;
  int create_surface = 0;
  int destroy_surface = 0;
  int window_count = 0;
  int window_at = 0;
  int display_count = 0;
  int display_info = 0;
  int window_display = 0;
  int window_dpi = 0;
  int poll = 0;
  int start_text = 0;
  int stop_text = 0;
  int text_active = 0;
  int set_area = 0;
  int last_show = -1;
  int last_fullscreen = -1;
  int last_cursor = -1;
  int last_input_scope = -1;
  uint32_t last_input_flags = 0;
  int window_minimized_result = 1;
  int last_poll_window = 0;
  wy_platform_window_desc last_desc = {};
  std::string last_title;
  wy_rect last_area = {};
};

alignas(8) unsigned char g_window_token[8] = {};
alignas(8) unsigned char g_display_token[8] = {};
alignas(8) unsigned char g_native_token[8] = {};
FakeCalls g_calls;

wy_platform_window* WindowToken() { return reinterpret_cast<wy_platform_window*>(g_window_token); }

wy_platform_display* DisplayToken() {
  return reinterpret_cast<wy_platform_display*>(g_display_token);
}

extern "C" {

void* FakeCreate(const wy_platform_config* config) {
  (void)config;
  ++g_calls.create;
  return &g_calls;
}

void FakeDestroy(void* handle) {
  (void)handle;
  ++g_calls.destroy;
}

int FakeCreateWindow(void* handle, const wy_platform_window_desc* desc, wy_platform_window** out) {
  if (handle == nullptr || desc == nullptr || out == nullptr) {
    return 1;
  }
  ++g_calls.create_window;
  g_calls.last_desc = *desc;
  g_calls.last_desc.title = nullptr;
  if (desc->title != nullptr) {
    g_calls.last_title = desc->title;
  }
  *out = WindowToken();
  return 0;
}

void FakeDestroyWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  if (window == WindowToken()) {
    ++g_calls.destroy_window;
  }
}

void FakeSetTitle(void* handle, wy_platform_window* window, const char* title) {
  (void)handle;
  if (window == WindowToken()) {
    ++g_calls.set_title;
    g_calls.last_title = title != nullptr ? title : "";
  }
}

void FakeShowWindow(void* handle, wy_platform_window* window, int show) {
  (void)handle;
  if (window == WindowToken()) {
    ++g_calls.show;
    g_calls.last_show = show;
  }
}

void FakeMinimizeWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  if (window == WindowToken()) {
    ++g_calls.minimize;
  }
}

void FakeRestoreWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  if (window == WindowToken()) {
    ++g_calls.restore;
  }
}

void FakeMaximizeWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  if (window == WindowToken()) {
    ++g_calls.maximize;
  }
}

int FakeWindowMinimized(void* handle, wy_platform_window* window) {
  (void)handle;
  if (window == WindowToken()) {
    ++g_calls.window_minimized;
  }
  return g_calls.window_minimized_result;
}

void FakeSetFullscreen(void* handle, wy_platform_window* window, int fullscreen) {
  (void)handle;
  if (window == WindowToken()) {
    ++g_calls.fullscreen;
    g_calls.last_fullscreen = fullscreen;
  }
}

void FakeResizeWindow(void* handle, wy_platform_window* window, int32_t width, int32_t height) {
  (void)handle;
  if (window == WindowToken()) {
    ++g_calls.resize;
    g_calls.last_resize_width = width;
    g_calls.last_resize_height = height;
  }
}

int FakePresentSoftware(void* handle, wy_platform_window* window, const uint8_t* pixels,
                        int32_t width, int32_t height, int32_t stride) {
  (void)handle;
  if (window != WindowToken() || pixels == nullptr || width <= 0 || height <= 0 || stride <= 0) {
    return 0;
  }
  ++g_calls.software_present;
  g_calls.last_present_width = width;
  g_calls.last_present_height = height;
  g_calls.last_present_stride = stride;
  g_calls.last_present_first_pixel = pixels[0];
  return 1;
}

int FakeQueryPresentMode(void* handle, wy_platform_window* window, int32_t present_mode) {
  (void)handle;
  if (window != WindowToken()) {
    return 0;
  }
  return present_mode == WY_PRESENT_MODE_DEFAULT || present_mode == WY_PRESENT_MODE_VSYNC ? 1 : 0;
}

int FakeCreateSurface(void* handle, wy_platform_window* window, wy_native_surface* out) {
  if (handle == nullptr || window != WindowToken() || out == nullptr) {
    return 1;
  }
  ++g_calls.create_surface;
  out->struct_size = sizeof(*out);
  out->window = g_native_token;
  out->display = g_display_token;
  out->width = 640;
  out->height = 480;
  out->scale = 1.5f;
  out->present_mode = WY_PRESENT_MODE_VSYNC;
  return 0;
}

void FakeDestroySurface(void* handle, wy_platform_window* window) {
  (void)handle;
  if (window == WindowToken()) {
    ++g_calls.destroy_surface;
  }
}

uint32_t FakeWindowCount(void* handle) {
  (void)handle;
  ++g_calls.window_count;
  return 1;
}

wy_platform_window* FakeWindowAt(void* handle, uint32_t index) {
  (void)handle;
  ++g_calls.window_at;
  return index == 0 ? WindowToken() : nullptr;
}

uint32_t FakeDisplayCount(void* handle) {
  (void)handle;
  ++g_calls.display_count;
  return 1;
}

int FakeDisplayInfo(void* handle, uint32_t index, wy_platform_display_info* out) {
  if (handle == nullptr || index != 0 || out == nullptr) {
    return 1;
  }
  ++g_calls.display_info;
  out->struct_size = sizeof(*out);
  out->display = DisplayToken();
  out->bounds = wy_rect{0.0f, 0.0f, 2560.0f, 1440.0f};
  out->work_area = wy_rect{0.0f, 0.0f, 2560.0f, 1400.0f};
  out->scale = 1.5f;
  out->primary = 1;
  return 0;
}

int FakeWindowDisplay(void* handle, wy_platform_window* window, wy_platform_display_info* out) {
  if (window != WindowToken()) {
    return 1;
  }
  ++g_calls.window_display;
  return FakeDisplayInfo(handle, 0, out);
}

int FakeWindowDpi(void* handle, wy_platform_window* window, wy_platform_dpi* out) {
  if (handle == nullptr || window != WindowToken() || out == nullptr) {
    return 1;
  }
  ++g_calls.window_dpi;
  out->struct_size = sizeof(*out);
  out->scale = 1.5f;
  out->pixel_width = 960;
  out->pixel_height = 720;
  out->logical_width = 640;
  out->logical_height = 480;
  return 0;
}

int FakePoll(void* handle, wy_platform_window* window, wy_platform_event* out) {
  if (handle == nullptr || out == nullptr) {
    return 0;
  }
  ++g_calls.poll;
  g_calls.last_poll_window = window == WindowToken() ? 1 : 0;
  out->struct_size = sizeof(*out);
  out->type = WY_PLATFORM_EVENT_TEXT_INPUT;
  out->timestamp = 2.5;
  out->window_width = 640;
  out->window_height = 480;
  out->scale = 1.75f;
  out->text = "adapter";
  out->text_len = 7;
  return 1;
}

int FakeStartText(void* handle, wy_platform_window* window, int32_t input_scope, uint32_t flags) {
  (void)handle;
  if (window == WindowToken()) {
    ++g_calls.start_text;
    g_calls.last_input_scope = input_scope;
    g_calls.last_input_flags = flags;
    return 1;
  }
  return 0;
}

void FakeStopText(void* handle, wy_platform_window* window) {
  (void)handle;
  if (window == WindowToken()) {
    ++g_calls.stop_text;
  }
}

int FakeTextActive(void* handle, wy_platform_window* window) {
  (void)handle;
  if (window == WindowToken()) {
    ++g_calls.text_active;
    return 1;
  }
  return 0;
}

int FakeSetArea(void* handle, wy_platform_window* window, const wy_rect* area, int32_t cursor) {
  (void)handle;
  if (window != WindowToken() || area == nullptr) {
    return 0;
  }
  ++g_calls.set_area;
  g_calls.last_area = *area;
  g_calls.last_cursor = cursor;
  return 1;
}

}  // extern "C"

wy_platform_adapter MakeFakeAdapter() {
  wy_platform_adapter adapter = {};
  adapter.struct_size = sizeof(adapter);
  adapter.abi_version = WY_VERSION_PACKED;
  adapter.id = "fake-c-contract";
  adapter.capabilities = WY_PLATFORM_CAPABILITY_WINDOW | WY_PLATFORM_CAPABILITY_WINDOW_ENUMERATION |
                         WY_PLATFORM_CAPABILITY_SURFACE | WY_PLATFORM_CAPABILITY_DISPLAY |
                         WY_PLATFORM_CAPABILITY_IME | WY_PLATFORM_CAPABILITY_EVENTS |
                         WY_PLATFORM_CAPABILITY_SOFTWARE_PRESENT |
                         WY_PLATFORM_CAPABILITY_PRESENT_MODE;
  adapter.create = &FakeCreate;
  adapter.destroy = &FakeDestroy;
  adapter.create_window = &FakeCreateWindow;
  adapter.destroy_window = &FakeDestroyWindow;
  adapter.set_window_title = &FakeSetTitle;
  adapter.show_window = &FakeShowWindow;
  adapter.minimize_window = &FakeMinimizeWindow;
  adapter.restore_window = &FakeRestoreWindow;
  adapter.maximize_window = &FakeMaximizeWindow;
  adapter.window_minimized = &FakeWindowMinimized;
  adapter.set_fullscreen = &FakeSetFullscreen;
  adapter.resize_window = &FakeResizeWindow;
  adapter.create_surface = &FakeCreateSurface;
  adapter.destroy_surface = &FakeDestroySurface;
  adapter.window_count = &FakeWindowCount;
  adapter.window_at = &FakeWindowAt;
  adapter.display_count = &FakeDisplayCount;
  adapter.display_info = &FakeDisplayInfo;
  adapter.window_display = &FakeWindowDisplay;
  adapter.window_dpi = &FakeWindowDpi;
  adapter.poll_event = &FakePoll;
  adapter.start_text_input = &FakeStartText;
  adapter.stop_text_input = &FakeStopText;
  adapter.text_input_active = &FakeTextActive;
  adapter.set_text_input_area = &FakeSetArea;
  adapter.present_software = &FakePresentSoftware;
  adapter.query_present_mode = &FakeQueryPresentMode;
  return adapter;
}

int FakeBackdropCaps(void*, wy_platform_window*, uint32_t* out) {
  *out = WY_WINDOW_BACKDROP_BLUR;
  return 1;
}

int FakeSetBackdrop(void*, wy_platform_window*, const wy_window_backdrop_desc*, uint32_t* out) {
  *out = WY_WINDOW_BACKDROP_BLUR;
  return 1;
}

void TestLegacyPlatformAdapterDescriptors() {
  alignas(wy_platform_adapter) unsigned char storage[392 + 32];
  std::memset(storage, 0xAB, sizeof(storage));
  std::memset(storage, 0, 392);
  auto* legacy = reinterpret_cast<wy_platform_adapter*>(storage);
  legacy->struct_size = 0;
  legacy->abi_version = WY_VERSION_PACKED;
  legacy->id = "legacy-zero-392";
  legacy->capabilities = WY_PLATFORM_CAPABILITY_EVENTS;
  legacy->poll_event = &FakePoll;
  WY_TEST_CHECK(wy_register_platform_adapter(legacy) == WY_OK);
  const wy_platform_adapter* stored = wenyi::FindCPlatformAdapter("legacy-zero-392");
  WY_TEST_CHECK(stored != nullptr);
  if (stored != nullptr) {
    WY_TEST_CHECK_EQ(stored->struct_size, sizeof(wy_platform_adapter));
    WY_TEST_CHECK(stored->id != nullptr && std::string(stored->id) == "legacy-zero-392");
    WY_TEST_CHECK(stored->window_backdrop_capabilities == nullptr);
    WY_TEST_CHECK(stored->set_window_backdrop == nullptr);
  }
  for (size_t index = 392; index < sizeof(storage); ++index) {
    WY_TEST_CHECK_EQ(storage[index], static_cast<unsigned char>(0xAB));
  }

  wy_platform_adapter full = MakeFakeAdapter();
  full.id = "legacy-full-408";
  full.capabilities |= WY_PLATFORM_CAPABILITY_WINDOW_BACKDROP;
  full.window_backdrop_capabilities = &FakeBackdropCaps;
  full.set_window_backdrop = &FakeSetBackdrop;
  WY_TEST_CHECK(wy_register_platform_adapter(&full) == WY_OK);
  const wy_platform_adapter* stored_full = wenyi::FindCPlatformAdapter("legacy-full-408");
  WY_TEST_CHECK(stored_full != nullptr);
  if (stored_full != nullptr) {
    WY_TEST_CHECK_EQ(stored_full->struct_size, sizeof(wy_platform_adapter));
    WY_TEST_CHECK(stored_full->window_backdrop_capabilities == &FakeBackdropCaps);
    WY_TEST_CHECK(stored_full->set_window_backdrop == &FakeSetBackdrop);
  }
}

void TestFakeContract() {
  wy_platform_adapter descriptor = MakeFakeAdapter();
  WY_TEST_CHECK(wy_register_platform_adapter(&descriptor) == WY_OK);

  auto adapter = wenyi::CreatePlatformAdapterById("fake-c-contract");
  WY_TEST_CHECK(adapter != nullptr);
  if (adapter == nullptr) {
    return;
  }
  WY_TEST_CHECK(std::string(adapter->id()) == "fake-c-contract");
  WY_TEST_CHECK(adapter->initialize());
  WY_TEST_CHECK(adapter->initialize());
  WY_TEST_CHECK(g_calls.create == 1);

  wenyi::PlatformWindowDesc desc;
  desc.title = "contract";
  desc.width = 640;
  desc.height = 480;
  desc.resizable = true;
  desc.high_dpi = true;
  desc.hidden = false;
  desc.fullscreen = true;
  desc.present_mode = WY_PRESENT_MODE_MAILBOX;
  desc.x = 120;
  desc.y = 80;
  desc.positioned = true;
  void* window = adapter->create_window(desc);
  WY_TEST_CHECK(window == reinterpret_cast<void*>(g_window_token));
  WY_TEST_CHECK(g_calls.create_window == 1);
  WY_TEST_CHECK(g_calls.last_desc.width == 640 && g_calls.last_desc.height == 480);
  WY_TEST_CHECK(g_calls.last_desc.resizable == 1 && g_calls.last_desc.high_dpi == 1);
  WY_TEST_CHECK(g_calls.last_desc.fullscreen == 1 &&
                g_calls.last_desc.present_mode == WY_PRESENT_MODE_MAILBOX);
  WY_TEST_CHECK(g_calls.last_desc.positioned == 1);
  WY_TEST_CHECK(g_calls.last_desc.x == 120 && g_calls.last_desc.y == 80);
  WY_TEST_CHECK(g_calls.last_title == "contract");

  adapter->set_window_title(window, "renamed");
  WY_TEST_CHECK(g_calls.set_title == 1 && g_calls.last_title == "renamed");
  adapter->show_window(window, false);
  WY_TEST_CHECK(g_calls.last_show == 0);
  adapter->show_window(window, true);
  WY_TEST_CHECK(g_calls.last_show == 1);
  adapter->minimize_window(window);
  WY_TEST_CHECK(g_calls.minimize == 1);
  WY_TEST_CHECK(adapter->window_minimized(window));
  adapter->restore_window(window);
  WY_TEST_CHECK(g_calls.restore == 1);
  adapter->maximize_window(window);
  WY_TEST_CHECK(g_calls.maximize == 1);
  adapter->set_fullscreen(window, true);
  WY_TEST_CHECK(g_calls.last_fullscreen == 1);
  adapter->set_fullscreen(window, false);
  WY_TEST_CHECK(g_calls.last_fullscreen == 0);
  WY_TEST_CHECK(adapter->resize_window(window, 320, 200));
  WY_TEST_CHECK(g_calls.resize == 1);
  WY_TEST_CHECK(g_calls.last_resize_width == 320 && g_calls.last_resize_height == 200);

  wenyi::PlatformSurface surface;
  WY_TEST_CHECK(adapter->window_surface(window, &surface));
  WY_TEST_CHECK(surface.window == g_native_token && surface.display == g_display_token);
  WY_TEST_CHECK(surface.width == 640 && surface.height == 480);
  WY_TEST_CHECK(surface.scale == 1.5f && surface.present_mode == WY_PRESENT_MODE_VSYNC);
  WY_TEST_CHECK(adapter->present_mode_supported(surface.window, WY_PRESENT_MODE_VSYNC));
  WY_TEST_CHECK(!adapter->present_mode_supported(surface.window, WY_PRESENT_MODE_MAILBOX));
  WY_TEST_CHECK(adapter->software_present_available());
  const uint8_t pixel[4] = {9, 8, 7, 255};
  WY_TEST_CHECK(adapter->present_software(surface.window, pixel, 1, 1, 4));
  WY_TEST_CHECK(g_calls.software_present == 1 && g_calls.last_present_first_pixel == 9);
  WY_TEST_CHECK(g_calls.last_present_width == 1 && g_calls.last_present_height == 1);
  adapter->destroy_surface(surface.window);
  WY_TEST_CHECK(g_calls.destroy_surface == 1);

  wenyi::PlatformDpi dpi;
  WY_TEST_CHECK(adapter->window_dpi(window, &dpi));
  WY_TEST_CHECK(dpi.scale == 1.5f && dpi.pixel_width == 960 && dpi.pixel_height == 720);
  WY_TEST_CHECK(dpi.logical_width == 640 && dpi.logical_height == 480);

  WY_TEST_CHECK(adapter->window_count() == 1);
  WY_TEST_CHECK(adapter->window_at(0) == window);
  WY_TEST_CHECK(adapter->window_at(1) == nullptr);

  WY_TEST_CHECK(adapter->display_count() == 1);
  wenyi::PlatformDisplayInfo display;
  WY_TEST_CHECK(adapter->display_info(0, &display));
  WY_TEST_CHECK(display.display == reinterpret_cast<void*>(g_display_token));
  WY_TEST_CHECK(display.bounds.width == 2560.0f && display.bounds.height == 1440.0f);
  WY_TEST_CHECK(display.work_area.height == 1400.0f);
  WY_TEST_CHECK(display.scale == 1.5f && display.primary);
  WY_TEST_CHECK(!adapter->display_info(1, &display));
  WY_TEST_CHECK(adapter->window_display(window, &display));
  WY_TEST_CHECK(display.display == reinterpret_cast<void*>(g_display_token));

  WY_TEST_CHECK(adapter->start_text_input(window, WY_INPUT_SCOPE_PASSWORD, true));
  WY_TEST_CHECK(g_calls.last_input_scope == WY_INPUT_SCOPE_PASSWORD);
  WY_TEST_CHECK((g_calls.last_input_flags & WY_PLATFORM_IME_FLAG_SECURE) != 0);
  WY_TEST_CHECK(adapter->text_input_active(window));
  wenyi::PlatformImeRect area;
  area.x = 10.0f;
  area.y = 20.0f;
  area.width = 4.0f;
  area.height = 24.0f;
  WY_TEST_CHECK(adapter->set_text_input_area(window, area, 3));
  WY_TEST_CHECK(g_calls.last_area.x == 10.0f && g_calls.last_area.w == 4.0f);
  WY_TEST_CHECK(g_calls.last_cursor == 3);
  adapter->stop_text_input(window);
  WY_TEST_CHECK(g_calls.start_text == 1 && g_calls.text_active == 1);
  WY_TEST_CHECK(g_calls.set_area == 1 && g_calls.stop_text == 1);

  wenyi::PlatformEvent event;
  WY_TEST_CHECK(adapter->poll_event(window, &event));
  WY_TEST_CHECK(g_calls.last_poll_window == 1);
  WY_TEST_CHECK(event.type == wenyi::PlatformEventType::kTextInput);
  WY_TEST_CHECK(event.text == "adapter");
  WY_TEST_CHECK(event.timestamp_ns == 2500000000ull);
  WY_TEST_CHECK(event.window_width == 640 && event.window_height == 480);
  WY_TEST_CHECK(event.scale == 1.75f);

  WY_TEST_CHECK(!adapter->window_surface(nullptr, &surface));
  WY_TEST_CHECK(!adapter->window_dpi(nullptr, &dpi));

  adapter->destroy_window(window);
  WY_TEST_CHECK(g_calls.destroy_window == 1);
  adapter->shutdown();
  WY_TEST_CHECK(g_calls.destroy == 1);
}

#if defined(WY_HAVE_SDL3)
int TestSdl3CAdapter() {
  auto adapter = wenyi::CreateCPlatformAdapter(wenyi::BuiltinSdl3CPlatformAdapter());
  if (adapter == nullptr || !adapter->initialize()) {
    std::printf("sdl3 C adapter test skipped: SDL video unavailable\n");
    return 77;
  }

  wenyi::PlatformWindowDesc desc;
  desc.title = "wenyi C platform adapter test";
  desc.width = 320;
  desc.height = 200;
  desc.resizable = true;
  desc.high_dpi = true;
  void* window = adapter->create_window(desc);
  if (window == nullptr) {
    adapter->shutdown();
    std::printf("sdl3 C adapter test skipped: window unavailable\n");
    return 77;
  }

  bool ok = true;
  const char* failed_step = nullptr;
  auto check = [&](bool condition, const char* step) {
    if (!condition && failed_step == nullptr) {
      failed_step = step;
    }
    ok = ok && condition;
    return condition;
  };

  check(adapter->window_count() == 1 && adapter->window_at(0) == window, "window_enumeration");
  check((adapter->service_capabilities() & WY_SERVICE_CAP_CLIPBOARD_TEXT) != 0,
        "service_clipboard");
  check((adapter->service_capabilities() & WY_SERVICE_CAP_DRAG_DROP) != 0, "service_drag_drop");
  check(
      (adapter->service_capabilities() &
       (WY_SERVICE_CAP_DIALOG_OPEN | WY_SERVICE_CAP_DIALOG_SAVE | WY_SERVICE_CAP_DIALOG_MESSAGE)) ==
          (WY_SERVICE_CAP_DIALOG_OPEN | WY_SERVICE_CAP_DIALOG_SAVE | WY_SERVICE_CAP_DIALOG_MESSAGE),
      "service_dialogs");
  check((adapter->service_capabilities() & WY_SERVICE_CAP_SYSTEM_THEME) != 0,
        "service_system_theme");
  wenyi::PlatformSystemTheme system_theme;
  check(adapter->system_theme(&system_theme) &&
            (system_theme.color_scheme != WY_COLOR_SCHEME_UNKNOWN ||
             (system_theme.flags & WY_SYSTEM_THEME_HIGH_CONTRAST) != 0),
        "system_theme");
  check(!adapter->discover_fonts().fallback_paths.empty(), "font_discovery");
  check(adapter->display_count() >= 1, "display_count");
  wenyi::PlatformDisplayInfo display;
  check(adapter->display_info(0, &display) && display.work_area.width > 0.0f &&
            display.work_area.height > 0.0f && display.scale > 0.0f,
        "display_info");
  check(adapter->window_display(window, &display) && display.scale > 0.0f, "window_display");

  wenyi::PlatformSurface surface;
  check(adapter->window_surface(window, &surface) && surface.window != nullptr &&
            surface.width > 0 && surface.height > 0 && surface.scale > 0.0f,
        "window_surface");
  wenyi::PlatformDpi dpi;
  check(adapter->window_dpi(window, &dpi) && dpi.scale > 0.0f && dpi.pixel_width > 0 &&
            dpi.pixel_height > 0,
        "window_dpi");

  adapter->set_window_title(window, "wenyi C adapter renamed");
  adapter->show_window(window, false);
  adapter->show_window(window, true);
  adapter->minimize_window(window);
  check(adapter->window_minimized(window), "window_minimized");
  adapter->restore_window(window);
  adapter->maximize_window(window);
  adapter->restore_window(window);
  adapter->set_fullscreen(window, false);

  check(adapter->start_text_input(window, WY_INPUT_SCOPE_PASSWORD, true), "start_text_input");
  check(adapter->text_input_active(window), "text_input_active");
  wenyi::PlatformImeRect caret;
  caret.x = 12.0f;
  caret.y = 24.0f;
  caret.width = 4.0f;
  caret.height = 24.0f;
  check(adapter->set_text_input_area(window, caret, 0), "set_text_input_area");
  adapter->stop_text_input(window);

  SDL_Window* sdl_window = static_cast<SDL_Window*>(surface.window);
  wenyi::PlatformEvent pending;
  while (adapter->poll_event(window, &pending)) {
  }
  SDL_Event text_event = {};
  text_event.type = SDL_EVENT_TEXT_INPUT;
  text_event.text.windowID = SDL_GetWindowID(sdl_window);
  text_event.text.text = "c-abi";
  check(SDL_PushEvent(&text_event) != 0, "push_text_event");
  bool saw_text = false;
  wenyi::PlatformEvent event;
  while (adapter->poll_event(window, &event)) {
    if (event.type == wenyi::PlatformEventType::kTextInput && event.text == "c-abi") {
      saw_text = true;
      break;
    }
  }
  check(saw_text, "poll_text_event");

  adapter->destroy_surface(surface.window);
  adapter->destroy_window(window);
  adapter->shutdown();
  if (!ok) {
    std::fprintf(stderr, "sdl3 C adapter failed at: %s\n",
                 failed_step != nullptr ? failed_step : "unknown");
  }
  return ok ? 0 : 1;
}
#endif

}  // namespace

int main(int argc, char** argv) {
  const bool fake_only = argc > 1 && std::strcmp(argv[1], "--fake-only") == 0;
  TestLegacyPlatformAdapterDescriptors();
  TestFakeContract();
  if (wenyi_test::Failures() != 0) {
    return 1;
  }
  if (fake_only) {
    return 0;
  }

#if defined(WY_HAVE_SDL3)
  const int sdl_status = TestSdl3CAdapter();
  if (sdl_status != 0) {
    return sdl_status;
  }
#endif

  return wenyi_test::Failures() == 0 ? 0 : 1;
}
