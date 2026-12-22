// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
// clang-format off
#include <windows.h>
#include <imm.h>
// clang-format on
#endif

#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"
#include "wenyi/wenyi_platform.h"

namespace {

#if defined(__GNUC__) || defined(__clang__)
#define WY_TEST_NOINLINE __attribute__((noinline))
#elif defined(_MSC_VER)
#define WY_TEST_NOINLINE __declspec(noinline)
#else
#define WY_TEST_NOINLINE
#endif

WY_TEST_NOINLINE void InitWindowDescThroughPointer(wy_window_desc* desc, uint32_t bytes) {
  wy_window_desc_init(desc, bytes);
}

WY_TEST_NOINLINE wy_status GetInfoThroughPointer(wy_context* ctx, wy_info* out, uint32_t bytes) {
  return wy_context_get_info(ctx, out, bytes);
}

WY_TEST_NOINLINE wy_status GetMetricsThroughPointer(wy_window* window, wy_window_metrics* out,
                                                    uint32_t bytes) {
  return wy_window_get_metrics(window, out, bytes);
}

struct FakeWindowState {
  int32_t logical_width = 0;
  int32_t logical_height = 0;
  int32_t pixel_width = 0;
  int32_t pixel_height = 0;
  float scale = 1.0f;
  int display_index = 0;
  bool minimized = false;
  bool visible = false;
  bool fullscreen = false;
  bool focused = true;
  int presents = 0;
  int first_pixel = -1;
  int last_width = 0;
  int last_height = 0;
};

struct FakeEvent {
  int window_index = 0;
  int32_t type = 0;
  double timestamp = 0.0;
  int32_t width = 0;
  int32_t height = 0;
  float x = 0.0f;
  float y = 0.0f;
  float dx = 0.0f;
  float dy = 0.0f;
  int32_t button = 0;
  int32_t key = 0;
  uint32_t modifiers = 0;
  int32_t pointer_id = 0;
  float pressure = 0.0f;
  int32_t pointer_type = WY_POINTER_TYPE_UNKNOWN;
  int32_t gesture = WY_GESTURE_PINCH;
  float gesture_scale = 1.0f;
  uint8_t repeat = 0;
};

alignas(8) unsigned char g_window_tokens[4][8] = {};
alignas(8) unsigned char g_display_tokens[2][8] = {};
FakeWindowState g_windows[4];
std::deque<FakeEvent> g_events;
int g_next_window = 0;
int g_create_window_calls = 0;
int g_destroy_window_calls = 0;
int g_resize_calls = 0;
int g_present_calls = 0;
int g_title_calls = 0;
int g_show_calls = 0;
int g_minimize_calls = 0;
int g_restore_calls = 0;
int g_maximize_calls = 0;
int g_fullscreen_calls = 0;
int g_start_text_calls = 0;
int g_stop_text_calls = 0;
int g_set_area_calls = 0;
int32_t g_last_input_scope = -1;
uint32_t g_last_input_flags = 0;
int g_next_window_display = 0;
int g_last_presented_width = 0;
int g_last_presented_height = 0;
int g_set_cursor_calls = 0;
int32_t g_last_cursor_shape = WY_CURSOR_AUTO;
int g_capture_calls = 0;
int g_last_capture = -1;
wy_rect g_last_area = {};
int32_t g_last_cursor = 0;
wy_platform_window_desc g_last_create_desc = {};
std::string g_last_title;
int g_last_show = -1;
int g_last_fullscreen = -1;
wy_system_theme g_fake_system_theme = {};
int g_system_theme_calls = 0;
int g_fallback_font_calls = 0;
uint32_t g_fake_backdrop_supported = 0;
uint32_t g_fake_backdrop_active = 0;
uint32_t g_fake_backdrop_requested = 0;
int g_fake_backdrop_set_calls = 0;
int g_fake_backdrop_disable_calls = 0;
bool g_fake_backdrop_fail = false;

int FakeWindowBackdropCapabilities(void* handle, wy_platform_window* window, uint32_t* out_flags) {
  (void)handle;
  (void)window;
  if (out_flags == nullptr) {
    return 0;
  }
  *out_flags = g_fake_backdrop_supported;
  return 1;
}

int FakeSetWindowBackdrop(void* handle, wy_platform_window* window,
                          const wy_window_backdrop_desc* desc, uint32_t* out_active_flags) {
  (void)handle;
  (void)window;
  if (desc == nullptr || out_active_flags == nullptr || g_fake_backdrop_fail) {
    return 0;
  }
  ++g_fake_backdrop_set_calls;
  if (desc->flags == 0) {
    ++g_fake_backdrop_disable_calls;
  }
  g_fake_backdrop_requested = desc->flags;
  g_fake_backdrop_active = desc->flags & g_fake_backdrop_supported;
  *out_active_flags = g_fake_backdrop_active;
  return 1;
}
int g_theme_events = 0;

int CaptureThemeEvent(void* user, const wy_event* event) {
  auto* log = static_cast<int*>(user);
  if (log != nullptr && event != nullptr && event->type == WY_EVENT_THEME_CHANGED) {
    ++*log;
    ++g_theme_events;
  }
  return 0;
}

struct ImeEventLog {
  int count = 0;
  int32_t last_type = -1;
  std::string last_text;
  int32_t last_candidate_count = -1;
  int32_t last_selected_candidate = -2;
  int text_editing = 0;
  int candidates = 0;
};

int CaptureImeEvent(void* user, const wy_event* event) {
  auto* log = static_cast<ImeEventLog*>(user);
  if (log == nullptr || event == nullptr) {
    return 0;
  }
  ++log->count;
  log->last_type = event->type;
  log->last_text.assign(event->text == nullptr ? "" : event->text, event->text_len);
  log->last_candidate_count = event->candidate_count;
  log->last_selected_candidate = event->selected_candidate;
  if (event->type == WY_EVENT_TEXT_EDITING) {
    ++log->text_editing;
  } else if (event->type == WY_EVENT_TEXT_CANDIDATES) {
    ++log->candidates;
  }
  return 0;
}

wy_platform_window* WindowToken(int index) {
  return reinterpret_cast<wy_platform_window*>(g_window_tokens[index]);
}

wy_platform_display* DisplayToken(int index) {
  return reinterpret_cast<wy_platform_display*>(g_display_tokens[index]);
}

int WindowIndex(wy_platform_window* window) {
  for (int index = 0; index < 4; ++index) {
    if (window == WindowToken(index)) {
      return index;
    }
  }
  return -1;
}

extern "C" {

void* FakeCreate(const wy_platform_config* config) {
  (void)config;
  return g_windows;
}

void FakeDestroy(void* handle) { (void)handle; }

int FakeCreateWindow(void* handle, const wy_platform_window_desc* desc, wy_platform_window** out) {
  if (handle == nullptr || desc == nullptr || out == nullptr || g_next_window >= 4) {
    return 1;
  }
  const int index = g_next_window++;
  ++g_create_window_calls;
  g_last_create_desc = *desc;
  g_last_create_desc.title = nullptr;
  FakeWindowState& state = g_windows[index];
  state = FakeWindowState{};
  state.logical_width = desc->width;
  state.logical_height = desc->height;
  state.display_index = g_next_window_display;
  state.scale = g_next_window_display == 1 ? 2.0f : 2.0f;
  state.pixel_width = static_cast<int32_t>(std::lround(desc->width * state.scale));
  state.pixel_height = static_cast<int32_t>(std::lround(desc->height * state.scale));
  state.visible = desc->hidden == 0;
  state.fullscreen = desc->fullscreen != 0;
  *out = WindowToken(index);
  return 0;
}

void FakeDestroyWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  const int index = WindowIndex(window);
  if (index >= 0) {
    ++g_destroy_window_calls;
    g_windows[index] = FakeWindowState{};
  }
}

void FakeSetTitle(void* handle, wy_platform_window* window, const char* title) {
  (void)handle;
  if (WindowIndex(window) >= 0) {
    ++g_title_calls;
    g_last_title = title != nullptr ? title : "";
  }
}

void FakeShowWindow(void* handle, wy_platform_window* window, int show) {
  (void)handle;
  const int index = WindowIndex(window);
  if (index >= 0) {
    ++g_show_calls;
    g_last_show = show;
    g_windows[index].visible = show != 0;
  }
}

void FakeMinimizeWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  const int index = WindowIndex(window);
  if (index >= 0) {
    ++g_minimize_calls;
    g_windows[index].minimized = true;
  }
}

void FakeRestoreWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  const int index = WindowIndex(window);
  if (index >= 0) {
    ++g_restore_calls;
    g_windows[index].minimized = false;
  }
}

void FakeMaximizeWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  if (WindowIndex(window) >= 0) {
    ++g_maximize_calls;
  }
}

int FakeWindowMinimized(void* handle, wy_platform_window* window) {
  (void)handle;
  const int index = WindowIndex(window);
  return index >= 0 && g_windows[index].minimized ? 1 : 0;
}

void FakeSetFullscreen(void* handle, wy_platform_window* window, int fullscreen) {
  (void)handle;
  const int index = WindowIndex(window);
  if (index >= 0) {
    ++g_fullscreen_calls;
    g_last_fullscreen = fullscreen;
    g_windows[index].fullscreen = fullscreen != 0;
  }
}

void FakeResizeWindow(void* handle, wy_platform_window* window, int32_t width, int32_t height) {
  (void)handle;
  const int index = WindowIndex(window);
  if (index >= 0) {
    ++g_resize_calls;
    g_windows[index].logical_width = width;
    g_windows[index].logical_height = height;
    g_windows[index].pixel_width = width;
    g_windows[index].pixel_height = height;
    g_windows[index].scale = 1.0f;
  }
}

int FakeCreateSurface(void* handle, wy_platform_window* window, wy_native_surface* out) {
  if (handle == nullptr || out == nullptr) {
    return 1;
  }
  const int index = WindowIndex(window);
  if (index < 0) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->window = window;
  out->display = reinterpret_cast<void*>(DisplayToken(0));
  out->width = g_windows[index].pixel_width;
  out->height = g_windows[index].pixel_height;
  out->scale = g_windows[index].scale;
  out->present_mode = WY_PRESENT_MODE_VSYNC;
  return 0;
}

void FakeDestroySurface(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
}

uint32_t FakeWindowCount(void* handle) {
  (void)handle;
  return static_cast<uint32_t>(g_next_window);
}

wy_platform_window* FakeWindowAt(void* handle, uint32_t index) {
  (void)handle;
  return index < static_cast<uint32_t>(g_next_window) ? WindowToken(static_cast<int>(index))
                                                      : nullptr;
}

uint32_t FakeDisplayCount(void* handle) {
  (void)handle;
  return 2;
}

int FakeDisplayInfo(void* handle, uint32_t index, wy_platform_display_info* out) {
  if (handle == nullptr || index > 1 || out == nullptr) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->display = DisplayToken(static_cast<int>(index));
  if (index == 0) {
    out->bounds = wy_rect{0.0f, 0.0f, 1920.0f, 1080.0f};
    out->work_area = wy_rect{0.0f, 0.0f, 1920.0f, 1040.0f};
    out->scale = 2.0f;
    out->primary = 1;
  } else {
    out->bounds = wy_rect{1920.0f, 0.0f, 2560.0f, 1440.0f};
    out->work_area = wy_rect{1920.0f, 0.0f, 2560.0f, 1400.0f};
    out->scale = 2.0f;
    out->primary = 0;
  }
  return 0;
}

int FakeWindowDisplay(void* handle, wy_platform_window* window, wy_platform_display_info* out) {
  const int index = WindowIndex(window);
  if (index < 0) {
    return 1;
  }
  return FakeDisplayInfo(handle, static_cast<uint32_t>(g_windows[index].display_index), out);
}

int FakeWindowDpi(void* handle, wy_platform_window* window, wy_platform_dpi* out) {
  (void)handle;
  const int index = WindowIndex(window);
  if (index < 0 || out == nullptr) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->scale = g_windows[index].scale;
  out->pixel_width = g_windows[index].pixel_width;
  out->pixel_height = g_windows[index].pixel_height;
  out->logical_width = g_windows[index].logical_width;
  out->logical_height = g_windows[index].logical_height;
  return 0;
}

int FakePollEvent(void* handle, wy_platform_window* window, wy_platform_event* out) {
  (void)handle;
  if (out == nullptr) {
    return 0;
  }
  const int index = WindowIndex(window);
  for (auto it = g_events.begin(); it != g_events.end(); ++it) {
    if (index >= 0 && it->window_index != 0 && it->window_index - 1 != index) {
      continue;
    }
    *out = {};
    out->struct_size = sizeof(*out);
    out->type = it->type;
    out->timestamp = it->timestamp;
    out->window_width = it->width;
    out->window_height = it->height;
    out->x = it->x;
    out->y = it->y;
    out->dx = it->dx;
    out->dy = it->dy;
    out->button = it->button;
    out->key = it->key;
    out->modifiers = it->modifiers;
    out->pointer_id = it->pointer_id;
    out->pressure = it->pressure;
    out->pointer_type = it->pointer_type;
    out->gesture = it->gesture;
    out->gesture_scale = it->gesture_scale;
    out->repeat = it->repeat;
    g_events.erase(it);
    return 1;
  }
  return 0;
}

int FakeStartTextInput(void* handle, wy_platform_window* window, int32_t input_scope,
                       uint32_t input_flags) {
  (void)handle;
  if (WindowIndex(window) < 0) {
    return 0;
  }
  ++g_start_text_calls;
  g_last_input_scope = input_scope;
  g_last_input_flags = input_flags;
  return 1;
}

void FakeStopTextInput(void* handle, wy_platform_window* window) {
  (void)handle;
  if (WindowIndex(window) >= 0) {
    ++g_stop_text_calls;
  }
}

int FakeTextInputActive(void* handle, wy_platform_window* window) {
  (void)handle;
  return WindowIndex(window) >= 0 ? 1 : 0;
}

int FakeSetTextInputArea(void* handle, wy_platform_window* window, const wy_rect* area,
                         int32_t cursor) {
  (void)handle;
  if (WindowIndex(window) < 0 || area == nullptr) {
    return 0;
  }
  ++g_set_area_calls;
  g_last_area = *area;
  g_last_cursor = cursor;
  return 1;
}

int FakePresentSoftware(void* handle, wy_platform_window* window, const uint8_t* pixels,
                        int32_t width, int32_t height, int32_t stride) {
  (void)handle;
  const int index = WindowIndex(window);
  if (index < 0 || pixels == nullptr || width <= 0 || height <= 0 || stride <= 0) {
    return 0;
  }
  ++g_present_calls;
  g_windows[index].presents += 1;
  g_windows[index].first_pixel = pixels[0];
  g_windows[index].last_width = width;
  g_windows[index].last_height = height;
  g_last_presented_width = width;
  g_last_presented_height = height;
  return 1;
}

int FakeSetCursor(void* handle, wy_platform_window* window, int32_t shape) {
  (void)handle;
  if (WindowIndex(window) < 0 || shape < WY_CURSOR_AUTO || shape > WY_CURSOR_HIDDEN) {
    return 0;
  }
  ++g_set_cursor_calls;
  g_last_cursor_shape = shape;
  return 1;
}

int FakeSetPointerCapture(void* handle, wy_platform_window* window, int capture) {
  (void)handle;
  if (WindowIndex(window) < 0) {
    return 0;
  }
  ++g_capture_calls;
  g_last_capture = capture != 0 ? 1 : 0;
  return 1;
}

int FakeGetSystemTheme(void* handle, wy_system_theme* out) {
  (void)handle;
  if (out == nullptr) {
    return 0;
  }
  ++g_system_theme_calls;
  *out = g_fake_system_theme;
  out->struct_size = sizeof(*out);
  return 1;
}

int FakeGetFallbackFonts(void* handle, wy_platform_font_discovery* out) {
  (void)handle;
  static const char* paths[] = {WY_TEST_SYSTEM_FONT};
  if (out == nullptr) {
    return 0;
  }
  ++g_fallback_font_calls;
  out->struct_size = sizeof(*out);
  out->paths = paths;
  out->path_count = 1;
  return 1;
}

}  // extern "C"

wy_platform_adapter MakeFakeAdapter() {
  wy_platform_adapter adapter = {};
  adapter.struct_size = sizeof(adapter);
  adapter.abi_version = WY_VERSION_PACKED;
  adapter.id = "window-test-platform";
  adapter.capabilities =
      WY_PLATFORM_CAPABILITY_WINDOW | WY_PLATFORM_CAPABILITY_WINDOW_ENUMERATION |
      WY_PLATFORM_CAPABILITY_SURFACE | WY_PLATFORM_CAPABILITY_DISPLAY | WY_PLATFORM_CAPABILITY_IME |
      WY_PLATFORM_CAPABILITY_EVENTS | WY_PLATFORM_CAPABILITY_SOFTWARE_PRESENT |
      WY_PLATFORM_CAPABILITY_CURSOR | WY_PLATFORM_CAPABILITY_POINTER_CAPTURE |
      WY_PLATFORM_CAPABILITY_TOUCH | WY_PLATFORM_CAPABILITY_STYLUS |
      WY_PLATFORM_CAPABILITY_GESTURES | WY_PLATFORM_CAPABILITY_PRESSURE |
      WY_PLATFORM_CAPABILITY_MULTI_POINTER | WY_PLATFORM_CAPABILITY_SYSTEM_THEME |
      WY_PLATFORM_CAPABILITY_FONT_DISCOVERY | WY_PLATFORM_CAPABILITY_WINDOW_BACKDROP;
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
  adapter.poll_event = &FakePollEvent;
  adapter.start_text_input = &FakeStartTextInput;
  adapter.stop_text_input = &FakeStopTextInput;
  adapter.text_input_active = &FakeTextInputActive;
  adapter.set_text_input_area = &FakeSetTextInputArea;
  adapter.present_software = &FakePresentSoftware;
  adapter.set_cursor = &FakeSetCursor;
  adapter.set_pointer_capture = &FakeSetPointerCapture;
  adapter.get_system_theme = &FakeGetSystemTheme;
  adapter.get_fallback_fonts = &FakeGetFallbackFonts;
  adapter.window_backdrop_capabilities = &FakeWindowBackdropCapabilities;
  adapter.set_window_backdrop = &FakeSetWindowBackdrop;
  wy_system_theme_init(&g_fake_system_theme);
  g_fake_system_theme.color_scheme = WY_COLOR_SCHEME_DARK;
  g_fake_system_theme.flags = WY_SYSTEM_THEME_HIGH_CONTRAST | WY_SYSTEM_THEME_REDUCED_MOTION |
                              WY_SYSTEM_THEME_SYSTEM_COLORS;
  g_fake_system_theme.accent = wy_color{1, 2, 3, 255};
  g_fake_system_theme.background = wy_color{4, 5, 6, 255};
  g_fake_system_theme.surface = wy_color{7, 8, 9, 255};
  g_fake_system_theme.text = wy_color{10, 11, 12, 255};
  return adapter;
}

FakeEvent& PushEvent(int window_index, int32_t type, double timestamp) {
  g_events.push_back(FakeEvent{});
  FakeEvent& event = g_events.back();
  event.window_index = window_index;
  event.type = type;
  event.timestamp = timestamp;
  return event;
}

void PushResizeEvent(int window_index, int32_t width, int32_t height, double timestamp) {
  FakeEvent& event = PushEvent(window_index, WY_PLATFORM_EVENT_WINDOW_RESIZED, timestamp);
  event.width = width;
  event.height = height;
}

wy_style AbsoluteComponentStyle(float x, float y, float w, float h) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = x;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = y;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = w;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = h;
  return style;
}

wy_component CreateComponent(wy_context* ctx, uint32_t type, wy_component parent,
                             const wy_style* style, const wy_text_style* text_style = nullptr) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = type;
  desc.parent = parent;
  desc.style = style;
  desc.text_style = text_style;
  wy_component component = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
  return component;
}

wy_rect ComponentRect(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.kind, static_cast<uint32_t>(WY_VALUE_RECT));
  return value.rect;
}

bool NearValue(float actual, float expected, float epsilon = 0.05f) {
  return std::fabs(actual - expected) <= epsilon;
}

bool NearRect(const wy_rect& actual, const wy_rect& expected, float epsilon = 0.05f) {
  return NearValue(actual.x, expected.x, epsilon) && NearValue(actual.y, expected.y, epsilon) &&
         NearValue(actual.w, expected.w, epsilon) && NearValue(actual.h, expected.h, epsilon);
}

struct ExpectedIme {
  wy_rect area = {};
  int32_t cursor = 0;
};

// Mirrors the public IME mapping contract for a fake adapter that reports
// logical window coordinates (no PIXEL_COORDINATES capability).
ExpectedIme ExpectedComponentIme(wy_context* ctx, wy_window* window, wy_component component) {
  const wy_rect area = ComponentRect(ctx, component, WY_PROP_IME_AREA);
  const wy_rect caret = ComponentRect(ctx, component, WY_PROP_CARET_RECT);
  wy_scale_info scale = {};
  WY_TEST_CHECK_EQ(wy_context_get_scale_info(ctx, &scale), WY_OK);
  wy_window_metrics metrics = {};
  WY_TEST_CHECK_EQ(wy_window_get_metrics(window, &metrics, sizeof(metrics)), WY_OK);
  const float window_scale_x =
      static_cast<float>(metrics.logical_width) / static_cast<float>(metrics.pixel_width);
  const float window_scale_y =
      static_cast<float>(metrics.logical_height) / static_cast<float>(metrics.pixel_height);
  ExpectedIme expected;
  expected.area.x = (area.x * scale.render_scale + scale.content_offset_x) * window_scale_x;
  expected.area.y = (area.y * scale.render_scale + scale.content_offset_y) * window_scale_y;
  expected.area.w = area.w * scale.render_scale * window_scale_x;
  expected.area.h = area.h * scale.render_scale * window_scale_y;
  expected.cursor =
      static_cast<int32_t>(std::lround((caret.x - area.x) * scale.render_scale * window_scale_x));
  return expected;
}

void CheckPlatformImeMatches(wy_context* ctx, wy_window* window, wy_component component) {
  const ExpectedIme expected = ExpectedComponentIme(ctx, window, component);
  WY_TEST_CHECK(NearRect(g_last_area, expected.area));
  WY_TEST_CHECK_EQ(g_last_cursor, expected.cursor);
}

struct PumpEventLog {
  int events = 0;
  int exposed = 0;
  int resized = 0;
  bool stop_on_exposed = false;
};

int RecordPumpEvent(void* user, const wy_window_event* event) {
  auto* log = static_cast<PumpEventLog*>(user);
  if (log == nullptr || event == nullptr) {
    return 1;
  }
  ++log->events;
  if (event->type == WY_WINDOW_EVENT_EXPOSED) {
    ++log->exposed;
    return log->stop_on_exposed ? 1 : 0;
  }
  if (event->type == WY_WINDOW_EVENT_RESIZED) {
    ++log->resized;
  }
  return 0;
}

void SetRootColor(wy_context* ctx, wy_color color) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.background = color;
  WY_TEST_CHECK(wy_node_set_style(ctx, wy_context_root(ctx), &style) == WY_OK);
}

// A percent-sized child proves the scene geometry followed the responsive
// layout viewport, not only the context/window counters.
bool ProbeTracksLayout(wy_context* ctx, wy_node probe) {
  wy_scale_info scale = {};
  if (wy_context_get_scale_info(ctx, &scale) != WY_OK) {
    return false;
  }
  const wy_rect layout = wy_node_get_layout(ctx, probe);
  return std::fabs(layout.w - static_cast<float>(scale.layout_width)) <= 1.0f &&
         std::fabs(layout.h - static_cast<float>(scale.layout_height)) <= 1.0f;
}

void TestFakeWindowContract() {
  wy_platform_adapter adapter = MakeFakeAdapter();
  WY_TEST_CHECK(wy_register_platform_adapter(&adapter) == WY_OK);

  wy_config config = {};
  wy_config_init(&config);
  config.width = 40;
  config.height = 30;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.platform_id = "window-test-platform";
  config.backend_id = "software";
  config.font_dir = WY_TEST_FONT_DIR;
  wy_context* ctx = nullptr;
  WY_TEST_CHECK(wy_context_create_ex(&config, &ctx) == WY_OK && ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }

  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = "fake window";
  desc.width = 40;
  desc.height = 30;
  desc.hidden = 1;
  wy_window* window = nullptr;
  WY_TEST_CHECK(wy_window_create(ctx, &desc, &window) == WY_OK && window != nullptr);
  if (window == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK(g_create_window_calls == 1);
  // The first window binds to the application context's default scene, so the
  // legacy context-level API remains the window's scene.
  WY_TEST_CHECK(wy_context_get_window_count(ctx) == 1);
  WY_TEST_CHECK(wy_window_context(window) == ctx);
  WY_TEST_CHECK(wy_window_root(window) == wy_context_root(ctx));
  WY_TEST_CHECK(g_last_title.empty());
  WY_TEST_CHECK(wy_window_set_title(window, "renamed") == WY_OK);
  WY_TEST_CHECK(g_title_calls == 1 && g_last_title == "renamed");
  WY_TEST_CHECK(wy_window_show(window, 1) == WY_OK);
  WY_TEST_CHECK(g_last_show == 1);

  // Window tree dumps share the context tree dump options path.
  wy_buffer* window_tree = nullptr;
  WY_TEST_CHECK(wy_window_dump_tree(window, &window_tree) == WY_OK && window_tree != nullptr);
  if (window_tree != nullptr) {
    uint32_t tree_size = 0;
    const char* tree_data = wy_buffer_data(window_tree, &tree_size);
    const std::string tree(tree_data != nullptr ? tree_data : "", tree_size);
    WY_TEST_CHECK(tree.find('\n') == std::string::npos);
    wy_buffer_release(window_tree);
  }
  wy_tree_dump_desc window_dump = {};
  wy_tree_dump_desc_init(&window_dump);
  window_dump.flags = WY_TREE_DUMP_PRETTY | WY_TREE_DUMP_SUMMARY;
  window_tree = nullptr;
  WY_TEST_CHECK(wy_window_dump_tree_ex(window, &window_dump, &window_tree) == WY_OK &&
                window_tree != nullptr);
  if (window_tree != nullptr) {
    uint32_t tree_size = 0;
    const char* tree_data = wy_buffer_data(window_tree, &tree_size);
    const std::string tree(tree_data != nullptr ? tree_data : "", tree_size);
    WY_TEST_CHECK(tree.find('\n') != std::string::npos);
    WY_TEST_CHECK(tree.find("\"mode\": \"summary\"") != std::string::npos);
    wy_buffer_release(window_tree);
  }

  wy_window_metrics metrics = {};
  WY_TEST_CHECK(wy_window_get_metrics(window, &metrics, sizeof(metrics)) == WY_OK);
  WY_TEST_CHECK(metrics.logical_width == 40 && metrics.logical_height == 30);
  WY_TEST_CHECK(metrics.pixel_width == 80 && metrics.pixel_height == 60);
  WY_TEST_CHECK(metrics.display_scale == 2.0f && metrics.scale == 2.0f);
  WY_TEST_CHECK(metrics.visible == 1);
  WY_TEST_CHECK(g_last_create_desc.positioned != 0);
  WY_TEST_CHECK(g_last_create_desc.x == 460 && g_last_create_desc.y == 245);

  // System-theme route: fake adapter snapshot flows through the app contract,
  // including a change event and the cached wy_info value.
  wy_system_theme theme = {};
  wy_system_theme_init(&theme);
  WY_TEST_CHECK(wy_context_get_system_theme(ctx, &theme) == WY_OK);
  WY_TEST_CHECK(theme.color_scheme == WY_COLOR_SCHEME_DARK);
  WY_TEST_CHECK((theme.flags & WY_SYSTEM_THEME_HIGH_CONTRAST) != 0);
  WY_TEST_CHECK((theme.flags & WY_SYSTEM_THEME_REDUCED_MOTION) != 0);
  WY_TEST_CHECK(theme.accent.r == 1 && theme.accent.g == 2 && theme.accent.b == 3);
  WY_TEST_CHECK(theme.background.r == 4 && theme.surface.g == 8 && theme.text.b == 12);
  wy_info theme_info = {};
  WY_TEST_CHECK(wy_context_get_info(ctx, &theme_info, sizeof(theme_info)) == WY_OK);
  WY_TEST_CHECK((theme_info.service_capabilities & WY_SERVICE_CAP_SYSTEM_THEME) != 0);
  WY_TEST_CHECK(theme_info.system_theme.color_scheme == WY_COLOR_SCHEME_DARK);
  WY_TEST_CHECK((theme_info.system_theme.flags & WY_SYSTEM_THEME_HIGH_CONTRAST) != 0);
  WY_TEST_CHECK((theme_info.font_capabilities & WY_FONT_CAP_FONT_DIR) != 0);
  WY_TEST_CHECK((theme_info.font_capabilities & WY_FONT_CAP_SYSTEM_FALLBACK) != 0);
  WY_TEST_CHECK((theme_info.font_capabilities & WY_FONT_CAP_COLOR_EMOJI) == 0);

  int theme_events = 0;
  WY_TEST_CHECK(wy_node_on_event(ctx, wy_context_root(ctx), WY_EVENT_MASK(WY_EVENT_THEME_CHANGED),
                                 &CaptureThemeEvent, &theme_events) == WY_OK);
  wy_buffer* font_report = nullptr;
  WY_TEST_CHECK(wy_context_dump_font_provider(ctx, &font_report) == WY_OK &&
                font_report != nullptr);
  if (font_report != nullptr) {
    uint32_t report_size = 0;
    const char* report_data = wy_buffer_data(font_report, &report_size);
    const std::string report(report_data != nullptr ? report_data : "", report_size);
    WY_TEST_CHECK(report.find("\"font_dir_configured\":true") != std::string::npos);
    WY_TEST_CHECK(report.find("\"font_dir_available\":true") != std::string::npos);
    WY_TEST_CHECK(report.find("Inter-Regular.ttf") != std::string::npos);
    WY_TEST_CHECK(report.find(WY_TEST_SYSTEM_FONT) != std::string::npos);
    WY_TEST_CHECK(report.find("\"color_emoji\":{\"wired\":false,\"status\":\"not-wired\"}") !=
                  std::string::npos);
    wy_buffer_release(font_report);
  }

  g_fake_system_theme = {};
  wy_system_theme_init(&g_fake_system_theme);
  g_fake_system_theme.color_scheme = WY_COLOR_SCHEME_LIGHT;
  g_fake_system_theme.accent = wy_color{20, 21, 22, 255};
  PushEvent(1, WY_PLATFORM_EVENT_SYSTEM_THEME_CHANGED, 0.3);
  wy_window_event theme_window_event = {};
  wy_window_event_init(&theme_window_event);
  WY_TEST_CHECK(wy_window_poll_event(window, &theme_window_event) == WY_OK &&
                theme_window_event.type == WY_WINDOW_EVENT_THEME_CHANGED);
  WY_TEST_CHECK(theme_events == 1);
  WY_TEST_CHECK(wy_context_get_system_theme(ctx, &theme) == WY_OK);
  WY_TEST_CHECK(theme.color_scheme == WY_COLOR_SCHEME_LIGHT && theme.flags == 0);
  WY_TEST_CHECK(theme.accent.r == 20 && theme.accent.g == 21 && theme.accent.b == 22);

  WY_TEST_CHECK(wy_context_get_display_count(ctx) == 2);
  wy_display_info display = {};
  wy_display_info_init(&display);
  WY_TEST_CHECK(wy_context_get_display_info(ctx, 0, &display) == WY_OK);
  WY_TEST_CHECK(display.primary == 1 && display.scale == 2.0f);
  WY_TEST_CHECK(display.bounds.w == 1920.0f && display.work_area.h == 1040.0f);
  WY_TEST_CHECK(wy_context_get_display_info(ctx, 1, &display) == WY_OK);
  WY_TEST_CHECK(display.primary == 0 && display.bounds.x == 1920.0f);
  WY_TEST_CHECK(wy_context_get_display_info(ctx, 2, &display) == WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(wy_window_get_display(window, &display) == WY_OK && display.index == 0);

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  const wy_node input = wy_text_create(ctx, wy_context_root(ctx), "ime", 3, &text_style);
  WY_TEST_CHECK(input != 0);
  wy_a11y_info a11y = {};
  wy_a11y_info_init(&a11y);
  a11y.role = WY_A11Y_ROLE_TEXT_INPUT;
  a11y.flags = WY_A11Y_FOCUSABLE;
  a11y.name = "ime field";
  WY_TEST_CHECK(wy_node_set_a11y(ctx, input, &a11y) == WY_OK);
  WY_TEST_CHECK(wy_node_set_focus(ctx, input, 1) == WY_OK);
  WY_TEST_CHECK(g_start_text_calls == 1);
  WY_TEST_CHECK(wy_context_set_ime_area(ctx, wy_rect{4.0f, 6.0f, 2.0f, 20.0f}, 1.0f) == WY_OK);
  WY_TEST_CHECK(g_set_area_calls == 1);
  WY_TEST_CHECK(g_last_input_scope == WY_INPUT_SCOPE_TEXT);
  WY_TEST_CHECK(g_last_input_flags == 0);
  WY_TEST_CHECK(std::fabs(g_last_area.x - 4.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(g_last_area.y - 6.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(g_last_area.w - 2.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(g_last_area.h - 20.0f) < 1e-4f);
  WY_TEST_CHECK(g_last_cursor == 1);

  // Secure fields restart text input with the password scope and suppress
  // composition/candidate payloads before they reach the event surface.
  const wy_node secure_input = wy_text_create(ctx, wy_context_root(ctx), "secret", 6, &text_style);
  WY_TEST_CHECK(secure_input != 0);
  wy_a11y_info secure_a11y = {};
  wy_a11y_info_init(&secure_a11y);
  secure_a11y.role = WY_A11Y_ROLE_TEXT_INPUT;
  secure_a11y.flags = WY_A11Y_FOCUSABLE | WY_A11Y_SECURE;
  secure_a11y.input_scope = WY_INPUT_SCOPE_PASSWORD;
  secure_a11y.name = "secure field";
  WY_TEST_CHECK(wy_node_set_a11y(ctx, secure_input, &secure_a11y) == WY_OK);
  const int secure_start = g_start_text_calls;
  WY_TEST_CHECK(wy_node_set_focus(ctx, secure_input, 1) == WY_OK);
  WY_TEST_CHECK(g_start_text_calls == secure_start + 1);
  WY_TEST_CHECK(g_last_input_scope == WY_INPUT_SCOPE_PASSWORD);
  WY_TEST_CHECK((g_last_input_flags & WY_PLATFORM_IME_FLAG_SECURE) != 0);
  ImeEventLog secure_log;
  WY_TEST_CHECK(wy_node_on_event(
                    ctx, secure_input,
                    WY_EVENT_MASK(WY_EVENT_TEXT_EDITING) | WY_EVENT_MASK(WY_EVENT_TEXT_CANDIDATES),
                    &CaptureImeEvent, &secure_log) == WY_OK);
  const char* secure_candidates[] = {"secret", "hidden"};
  WY_TEST_CHECK(wy_context_inject_text_editing(ctx, "sec", 3, 3, 3, 0, 3) == WY_OK);
  WY_TEST_CHECK(wy_context_inject_text_candidates(ctx, secure_candidates, 2, 0) == WY_OK);
  WY_TEST_CHECK(secure_log.count == 0);

  const int normal_start = g_start_text_calls;
  WY_TEST_CHECK(wy_node_set_focus(ctx, input, 1) == WY_OK);
  WY_TEST_CHECK(g_start_text_calls == normal_start + 1);
  WY_TEST_CHECK(g_last_input_scope == WY_INPUT_SCOPE_TEXT);
  WY_TEST_CHECK(g_last_input_flags == 0);

  // Letterbox and mixed monitor/window scale: scene (4,6) maps into a
  // 100x60 pixel window after a 1.5x scene scale. The letterbox origin is
  // snapped to a physical pixel to avoid half-pixel text blur.
  WY_TEST_CHECK(wy_context_resize(ctx, 40, 30, 100, 60, 1.5f) == WY_OK);
  const int transformed_area_calls = g_set_area_calls;
  WY_TEST_CHECK(wy_context_set_ime_area(ctx, wy_rect{4.0f, 6.0f, 2.0f, 20.0f}, 3.0f) == WY_OK);
  WY_TEST_CHECK(g_set_area_calls == transformed_area_calls + 1);
  WY_TEST_CHECK(std::fabs(g_last_area.x - 10.4f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(g_last_area.y - 8.5f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(g_last_area.w - 1.2f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(g_last_area.h - 15.0f) < 1e-4f);
  WY_TEST_CHECK(g_last_cursor == 2);

  // Focus loss stops text input, clears composition/candidate state and focus
  // regain restarts input and reapplies the cached caret area.
  wy_window_event ime_event = {};
  ImeEventLog transition_log;
  WY_TEST_CHECK(wy_node_on_event(
                    ctx, input,
                    WY_EVENT_MASK(WY_EVENT_TEXT_EDITING) | WY_EVENT_MASK(WY_EVENT_TEXT_CANDIDATES),
                    &CaptureImeEvent, &transition_log) == WY_OK);
  const char* candidates[] = {"ni", "你"};
  WY_TEST_CHECK(wy_context_inject_text_editing(ctx, "ni", 2, 2, 2, 0, 2) == WY_OK);
  WY_TEST_CHECK(wy_context_inject_text_candidates(ctx, candidates, 2, 1) == WY_OK);
  WY_TEST_CHECK(transition_log.text_editing == 1 && transition_log.candidates == 1);
  wy_context_clear_events(ctx);
  const int stop_before_transition = g_stop_text_calls;
  const int start_before_transition = g_start_text_calls;
  PushEvent(1, WY_PLATFORM_EVENT_WINDOW_FOCUS_LOST, 1.1);
  WY_TEST_CHECK(wy_window_poll_event(window, &ime_event) == WY_OK &&
                ime_event.type == WY_WINDOW_EVENT_FOCUS_LOST);
  WY_TEST_CHECK(g_stop_text_calls == stop_before_transition + 1);
  WY_TEST_CHECK(transition_log.text_editing == 2);
  WY_TEST_CHECK(transition_log.candidates == 2);
  WY_TEST_CHECK_EQ(transition_log.last_type, WY_EVENT_TEXT_CANDIDATES);
  WY_TEST_CHECK_EQ(transition_log.last_candidate_count, 0);
  WY_TEST_CHECK_EQ(transition_log.last_selected_candidate, -1);
  PushEvent(1, WY_PLATFORM_EVENT_WINDOW_FOCUS_GAINED, 1.2);
  WY_TEST_CHECK(wy_window_poll_event(window, &ime_event) == WY_OK &&
                ime_event.type == WY_WINDOW_EVENT_FOCUS_GAINED);
  WY_TEST_CHECK(g_start_text_calls == start_before_transition + 1);
  WY_TEST_CHECK(std::fabs(g_last_area.x - 10.4f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(g_last_area.h - 15.0f) < 1e-4f);

  PushEvent(1, WY_PLATFORM_EVENT_WINDOW_CLOSE_REQUESTED, 1.25);
  PushEvent(1, WY_PLATFORM_EVENT_WINDOW_MINIMIZED, 1.5);
  PushEvent(1, WY_PLATFORM_EVENT_WINDOW_FOCUS_GAINED, 1.75);
  PushEvent(1, WY_PLATFORM_EVENT_WINDOW_RESTORED, 2.0);
  wy_window_event event = {};
  WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK &&
                event.type == WY_WINDOW_EVENT_CLOSE_REQUESTED);
  WY_TEST_CHECK(event.timestamp > 1.2 && event.width == 80 && event.height == 60);
  WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK &&
                event.type == WY_WINDOW_EVENT_MINIMIZED);
  WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK &&
                event.type == WY_WINDOW_EVENT_FOCUS_GAINED);
  WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK &&
                event.type == WY_WINDOW_EVENT_RESTORED);
  WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK &&
                event.type == WY_WINDOW_EVENT_NONE);

  // Restored and exposed surfaces must schedule a repaint even when the
  // window metrics did not change (Android recreates the ANativeWindow after
  // backgrounding while keeping the same size).
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  PushEvent(1, WY_PLATFORM_EVENT_WINDOW_RESTORED, 2.1);
  WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK &&
                event.type == WY_WINDOW_EVENT_RESTORED);
  WY_TEST_CHECK(wy_window_needs_frame(window) != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) != 0);
  PushEvent(1, WY_PLATFORM_EVENT_WINDOW_EXPOSED, 2.2);
  WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK &&
                event.type == WY_WINDOW_EVENT_EXPOSED);
  WY_TEST_CHECK(wy_window_needs_frame(window) != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) != 0);

  WY_TEST_CHECK(wy_window_resize(window, 50, 40) == WY_OK);
  WY_TEST_CHECK(g_resize_calls == 1);
  WY_TEST_CHECK(wy_window_get_metrics(window, &metrics, sizeof(metrics)) == WY_OK);
  WY_TEST_CHECK(metrics.logical_width == 50 && metrics.logical_height == 40);
  WY_TEST_CHECK(metrics.pixel_width == 50 && metrics.pixel_height == 40);
  WY_TEST_CHECK(metrics.scale == 1.0f);
  // A framework-window resize feeds the current logical client size into the
  // context layout: the fixed scene must not survive as a letterboxed layout.
  wy_scale_info window_scale = {};
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &window_scale) == WY_OK);
  WY_TEST_CHECK(window_scale.layout_width == 50 && window_scale.layout_height == 40);
  WY_TEST_CHECK(window_scale.physical_width == 50 && window_scale.physical_height == 40);

  WY_TEST_CHECK(wy_window_minimize(window) == WY_OK && g_minimize_calls == 1);
  WY_TEST_CHECK(wy_window_restore(window) == WY_OK && g_restore_calls == 1);
  WY_TEST_CHECK(wy_window_maximize(window) == WY_OK && g_maximize_calls == 1);
  WY_TEST_CHECK(wy_window_set_fullscreen(window, 1) == WY_OK && g_last_fullscreen == 1);
  WY_TEST_CHECK(wy_window_set_fullscreen(window, 0) == WY_OK && g_last_fullscreen == 0);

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

  SetRootColor(ctx, wy_color{12, 34, 56, 255});
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(ProbeTracksLayout(ctx, reflow_probe));
  WY_TEST_CHECK(wy_context_present(ctx) == WY_OK);
  WY_TEST_CHECK(g_present_calls == 1);
  WY_TEST_CHECK(g_windows[0].presents == 1);
  WY_TEST_CHECK(g_windows[0].first_pixel == 12);
  WY_TEST_CHECK(g_windows[0].last_width == 50 && g_windows[0].last_height == 40);

  wy_present_stats stats = {};
  wy_present_stats_init(&stats);
  WY_TEST_CHECK(wy_context_get_present_stats(ctx, &stats) == WY_OK);
  WY_TEST_CHECK(stats.present_attempts == 1 && stats.present_frames == 1);
  WY_TEST_CHECK(stats.software_presents == 1);
  WY_TEST_CHECK(stats.present_readbacks == 0 && stats.present_downloads == 0);
  wy_info info = {};
  WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
  WY_TEST_CHECK(info.software_fallback == 0);

  wy_config second_config = config;
  wy_context* second = nullptr;
  WY_TEST_CHECK(wy_context_create_ex(&second_config, &second) == WY_OK && second != nullptr);
  if (second != nullptr) {
    wy_window_desc second_desc = desc;
    second_desc.width = 800;
    second_desc.height = 600;
    second_desc.display_index = 1;
    second_desc.centered = 1;
    second_desc.fit_to_work_area = 1;
    g_next_window_display = 1;
    wy_window* second_window = nullptr;
    WY_TEST_CHECK(wy_window_create(second, &second_desc, &second_window) == WY_OK &&
                  second_window != nullptr);
    if (second_window != nullptr) {
      WY_TEST_CHECK(g_last_create_desc.positioned != 0);
      WY_TEST_CHECK(g_last_create_desc.width == 800 && g_last_create_desc.height == 600);
      WY_TEST_CHECK(g_last_create_desc.x == 1200 && g_last_create_desc.y == 50);
      wy_window_metrics second_metrics = {};
      WY_TEST_CHECK(wy_window_get_metrics(second_window, &second_metrics, sizeof(second_metrics)) ==
                    WY_OK);
      WY_TEST_CHECK(second_metrics.logical_width == 800 && second_metrics.pixel_width == 1600);
      WY_TEST_CHECK(second_metrics.display_scale == 2.0f);
      wy_scale_info second_scale = {};
      WY_TEST_CHECK(wy_context_get_scale_info(second, &second_scale) == WY_OK);
      WY_TEST_CHECK(second_scale.layout_width == 800 && second_scale.layout_height == 600);
      WY_TEST_CHECK(second_scale.physical_width == 1600 && second_scale.physical_height == 1200);
      WY_TEST_CHECK(wy_window_get_display(second_window, &display) == WY_OK && display.index == 1 &&
                    display.bounds.x == 1920.0f);

      wy_text_style second_text_style = {};
      wy_text_style_init(&second_text_style);
      const wy_node second_input =
          wy_text_create(second, wy_context_root(second), "ime", 3, &second_text_style);
      WY_TEST_CHECK(second_input != 0);
      wy_a11y_info second_a11y = {};
      wy_a11y_info_init(&second_a11y);
      second_a11y.role = WY_A11Y_ROLE_TEXT_INPUT;
      second_a11y.flags = WY_A11Y_FOCUSABLE;
      second_a11y.name = "multi-monitor ime";
      WY_TEST_CHECK(wy_node_set_a11y(second, second_input, &second_a11y) == WY_OK);
      const int start_before = g_start_text_calls;
      WY_TEST_CHECK(wy_node_set_focus(second, second_input, 1) == WY_OK);
      WY_TEST_CHECK(g_start_text_calls == start_before + 1);
      WY_TEST_CHECK(wy_context_set_ime_area(second, wy_rect{10.0f, 20.0f, 100.0f, 20.0f}, 5.0f) ==
                    WY_OK);
      WY_TEST_CHECK(g_last_area.x == 10.0f && g_last_area.y == 20.0f);
      WY_TEST_CHECK(g_last_area.w == 100.0f && g_last_area.h == 20.0f);
      WY_TEST_CHECK(g_last_cursor == 5);

      g_windows[1].scale = 1.5f;
      g_windows[1].pixel_width = 1200;
      g_windows[1].pixel_height = 900;
      PushEvent(2, WY_PLATFORM_EVENT_DPI_CHANGED, 3.0);
      WY_TEST_CHECK(wy_window_poll_event(second_window, &event) == WY_OK &&
                    event.type == WY_WINDOW_EVENT_DPI_CHANGED);
      WY_TEST_CHECK(event.scale == 1.5f);
      WY_TEST_CHECK(wy_window_get_metrics(second_window, &second_metrics, sizeof(second_metrics)) ==
                    WY_OK);
      WY_TEST_CHECK(second_metrics.pixel_width == 1200 && second_metrics.pixel_height == 900);
      WY_TEST_CHECK(second_metrics.display_scale == 1.5f);
      WY_TEST_CHECK(g_last_area.x == 10.0f && g_last_area.y == 20.0f);
      WY_TEST_CHECK(g_last_area.w == 100.0f && g_last_area.h == 20.0f);
      WY_TEST_CHECK(g_last_cursor == 5);
      wy_info second_info = {};
      WY_TEST_CHECK(wy_context_get_info(second, &second_info, sizeof(second_info)) == WY_OK);
      WY_TEST_CHECK(second_info.pixel_width == 1200 && second_info.pixel_height == 900);

      const int stop_before = g_stop_text_calls;
      PushEvent(2, WY_PLATFORM_EVENT_WINDOW_FOCUS_LOST, 3.1);
      WY_TEST_CHECK(wy_window_poll_event(second_window, &event) == WY_OK &&
                    event.type == WY_WINDOW_EVENT_FOCUS_LOST);
      WY_TEST_CHECK(g_stop_text_calls == stop_before + 1);
      const int start_after_focus = g_start_text_calls;
      PushEvent(2, WY_PLATFORM_EVENT_WINDOW_FOCUS_GAINED, 3.2);
      WY_TEST_CHECK(wy_window_poll_event(second_window, &event) == WY_OK &&
                    event.type == WY_WINDOW_EVENT_FOCUS_GAINED);
      WY_TEST_CHECK(g_start_text_calls == start_after_focus + 1);
      WY_TEST_CHECK(g_last_area.x == 10.0f && g_last_area.w == 100.0f);

      g_windows[1].logical_width = 1000;
      g_windows[1].logical_height = 700;
      g_windows[1].pixel_width = 1500;
      g_windows[1].pixel_height = 1050;
      PushResizeEvent(2, 1000, 700, 3.3);
      WY_TEST_CHECK(wy_window_poll_event(second_window, &event) == WY_OK &&
                    event.type == WY_WINDOW_EVENT_RESIZED);
      WY_TEST_CHECK(wy_window_get_metrics(second_window, &second_metrics, sizeof(second_metrics)) ==
                    WY_OK);
      WY_TEST_CHECK(second_metrics.logical_width == 1000 && second_metrics.pixel_width == 1500);
      WY_TEST_CHECK(second_metrics.display_scale == 1.5f);
      WY_TEST_CHECK(wy_context_get_scale_info(second, &second_scale) == WY_OK);
      WY_TEST_CHECK(second_scale.layout_width == 1000 && second_scale.layout_height == 700);
      WY_TEST_CHECK(g_last_area.x == 10.0f && g_last_area.w == 100.0f);

      // A native maximize changes the client area; the framework must reflow
      // the context layout to the new logical size, not letterbox the old one.
      const uint64_t passes_before_maximize = second_scale.layout_passes;
      g_windows[1].logical_width = 1200;
      g_windows[1].logical_height = 800;
      g_windows[1].pixel_width = 1800;
      g_windows[1].pixel_height = 1200;
      const int maximize_before = g_maximize_calls;
      WY_TEST_CHECK(wy_window_maximize(second_window) == WY_OK);
      WY_TEST_CHECK(g_maximize_calls == maximize_before + 1);
      WY_TEST_CHECK(wy_context_get_scale_info(second, &second_scale) == WY_OK);
      WY_TEST_CHECK(second_scale.layout_width == 1200 && second_scale.layout_height == 800);
      WY_TEST_CHECK(second_scale.physical_width == 1800 && second_scale.physical_height == 1200);
      PushEvent(2, WY_PLATFORM_EVENT_WINDOW_MAXIMIZED, 3.4);
      WY_TEST_CHECK(wy_window_poll_event(second_window, &event) == WY_OK &&
                    event.type == WY_WINDOW_EVENT_MAXIMIZED);
      WY_TEST_CHECK(wy_window_get_metrics(second_window, &second_metrics, sizeof(second_metrics)) ==
                    WY_OK);
      WY_TEST_CHECK(second_metrics.maximized == 1);
      WY_TEST_CHECK(second_metrics.logical_width == 1200 && second_metrics.pixel_width == 1800);

      g_windows[1].logical_width = 1000;
      g_windows[1].logical_height = 700;
      g_windows[1].pixel_width = 1500;
      g_windows[1].pixel_height = 1050;
      PushEvent(2, WY_PLATFORM_EVENT_WINDOW_RESTORED, 3.5);
      WY_TEST_CHECK(wy_window_poll_event(second_window, &event) == WY_OK &&
                    event.type == WY_WINDOW_EVENT_RESTORED);
      WY_TEST_CHECK(wy_window_get_metrics(second_window, &second_metrics, sizeof(second_metrics)) ==
                    WY_OK);
      WY_TEST_CHECK(second_metrics.maximized == 0);
      WY_TEST_CHECK(wy_context_get_scale_info(second, &second_scale) == WY_OK);
      WY_TEST_CHECK(second_scale.layout_width == 1000 && second_scale.layout_height == 700);
      WY_TEST_CHECK(second_scale.layout_passes == passes_before_maximize);

      PushEvent(2, WY_PLATFORM_EVENT_WINDOW_FOCUS_LOST, 3.6);
      WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK &&
                    event.type == WY_WINDOW_EVENT_NONE);
      WY_TEST_CHECK(wy_window_poll_event(second_window, &event) == WY_OK &&
                    event.type == WY_WINDOW_EVENT_FOCUS_LOST);
      SetRootColor(second, wy_color{90, 80, 70, 255});
      WY_TEST_CHECK(wy_context_commit(second, WY_COMMIT_FORCE) != 0);
      WY_TEST_CHECK(wy_context_get_scale_info(second, &second_scale) == WY_OK);
      WY_TEST_CHECK(second_scale.layout_width == 1000 && second_scale.layout_height == 700);
      WY_TEST_CHECK(second_scale.physical_width == 1500 && second_scale.physical_height == 1050);
      WY_TEST_CHECK(second_scale.layout_passes > passes_before_maximize);
      WY_TEST_CHECK(wy_context_present(second) == WY_OK);
      WY_TEST_CHECK(g_present_calls == 2);
      WY_TEST_CHECK(g_windows[1].first_pixel == 90);
      WY_TEST_CHECK(g_last_presented_width == 1500 && g_last_presented_height == 1050);
      wy_window_destroy(second_window);
    }
    wy_context_destroy(second);
  }
  g_next_window_display = 0;
  WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK &&
                event.type == WY_WINDOW_EVENT_NONE);

  // The preferred framework loop drains every lifecycle event through one
  // callback, and returning nonzero stops the pump after the current event.
  PumpEventLog pump;
  PushEvent(1, WY_PLATFORM_EVENT_WINDOW_EXPOSED, 7.0);
  PushResizeEvent(1, 50, 40, 7.1);
  PushEvent(1, WY_PLATFORM_EVENT_WINDOW_CLOSE_REQUESTED, 7.2);
  WY_TEST_CHECK(wy_window_pump_events(window, &RecordPumpEvent, &pump) == WY_OK);
  WY_TEST_CHECK(pump.events == 3 && pump.exposed == 1 && pump.resized == 1);
  WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK &&
                event.type == WY_WINDOW_EVENT_NONE);

  PumpEventLog stop_pump;
  stop_pump.stop_on_exposed = true;
  PushEvent(1, WY_PLATFORM_EVENT_WINDOW_EXPOSED, 7.3);
  PushEvent(1, WY_PLATFORM_EVENT_WINDOW_CLOSE_REQUESTED, 7.4);
  WY_TEST_CHECK(wy_window_pump_events(window, &RecordPumpEvent, &stop_pump) == WY_OK);
  WY_TEST_CHECK(stop_pump.events == 1 && stop_pump.exposed == 1);
  WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK &&
                event.type == WY_WINDOW_EVENT_CLOSE_REQUESTED);

  wy_window_destroy(window);
  WY_TEST_CHECK(g_destroy_window_calls == 2);
  wy_context_destroy(ctx);
}

struct EventLog {
  int count = 0;
  int enters = 0;
  int leaves = 0;
  int focus_ins = 0;
  int keys = 0;
  wy_node enter_target = 0;
  wy_node leave_target = 0;
  wy_node focus_target = 0;
  wy_node last_target = 0;
  int32_t last_type = -1;
  int32_t last_key = 0;
  uint32_t last_modifiers = 0;
  uint8_t last_repeat = 0;
  int32_t last_pointer_id = 0;
  float last_pressure = 0.0f;
  int32_t last_pointer_type = WY_POINTER_TYPE_UNKNOWN;
  int32_t last_gesture = -1;
  float last_gesture_scale = 0.0f;
  float last_x = 0.0f;
  float last_y = 0.0f;
};

int RecordInputEvent(void* user, const wy_event* event) {
  if (user == nullptr || event == nullptr) {
    return 0;
  }
  auto* log = static_cast<EventLog*>(user);
  ++log->count;
  log->last_type = event->type;
  log->last_target = event->target;
  log->last_key = event->key;
  log->last_modifiers = event->modifiers;
  log->last_repeat = event->repeat;
  log->last_pointer_id = event->pointer_id;
  log->last_pressure = event->pressure;
  log->last_pointer_type = event->pointer_type;
  log->last_gesture = event->gesture;
  log->last_gesture_scale = event->gesture_scale;
  log->last_x = event->x;
  log->last_y = event->y;
  switch (event->type) {
    case WY_EVENT_POINTER_ENTER:
      ++log->enters;
      log->enter_target = event->target;
      break;
    case WY_EVENT_POINTER_LEAVE:
      ++log->leaves;
      log->leave_target = event->target;
      break;
    case WY_EVENT_FOCUS_IN:
      ++log->focus_ins;
      log->focus_target = event->target;
      break;
    case WY_EVENT_KEY_DOWN:
      ++log->keys;
      break;
    default:
      break;
  }
  return 0;
}

constexpr uint32_t kInputEventMask =
    WY_EVENT_MASK(WY_EVENT_POINTER_DOWN) | WY_EVENT_MASK(WY_EVENT_POINTER_UP) |
    WY_EVENT_MASK(WY_EVENT_POINTER_MOVE) | WY_EVENT_MASK(WY_EVENT_POINTER_ENTER) |
    WY_EVENT_MASK(WY_EVENT_POINTER_LEAVE) | WY_EVENT_MASK(WY_EVENT_POINTER_CANCEL) |
    WY_EVENT_MASK(WY_EVENT_KEY_DOWN) | WY_EVENT_MASK(WY_EVENT_KEY_UP) |
    WY_EVENT_MASK(WY_EVENT_FOCUS_IN) | WY_EVENT_MASK(WY_EVENT_FOCUS_OUT) |
    WY_EVENT_MASK(WY_EVENT_GESTURE);

void TestWindowBackdropContract() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 40;
  config.height = 30;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.platform_id = "window-test-platform";
  config.backend_id = "software";
  config.font_dir = WY_TEST_FONT_DIR;

  g_fake_backdrop_supported = WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT;
  g_fake_backdrop_active = 0;
  g_fake_backdrop_requested = 0;
  g_fake_backdrop_set_calls = 0;
  g_fake_backdrop_disable_calls = 0;
  g_fake_backdrop_fail = false;
  g_next_window = 0;
  for (FakeWindowState& state : g_windows) {
    state = FakeWindowState{};
  }
  wy_system_theme_init(&g_fake_system_theme);
  g_fake_system_theme.color_scheme = WY_COLOR_SCHEME_DARK;
  g_fake_system_theme.flags = WY_SYSTEM_THEME_SYSTEM_COLORS;

  wy_context* ctx = nullptr;
  WY_TEST_CHECK(wy_context_create_ex(&config, &ctx) == WY_OK && ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_info info = {};
  info.struct_size = sizeof(info);
  WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
  WY_TEST_CHECK_EQ(info.window_backdrop_capabilities,
                   WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT);

  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  WY_TEST_CHECK_EQ(desc.backdrop.struct_size, sizeof(wy_window_backdrop_desc));
  desc.title = "backdrop";
  desc.width = 40;
  desc.height = 30;
  desc.hidden = 1;
  desc.backdrop.flags =
      WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT | WY_WINDOW_BACKDROP_NOISE;
  desc.backdrop.blur_radius = 12.0f;
  desc.backdrop.tint = wy_color{20, 30, 40, 128};
  desc.backdrop.noise_opacity = 0.25f;
  desc.backdrop.desaturate = 0.5f;
  desc.backdrop.fallback_color = wy_color{10, 20, 30, 0};
  wy_window* window = nullptr;
  WY_TEST_CHECK(wy_window_create(ctx, &desc, &window) == WY_OK && window != nullptr);
  if (window != nullptr) {
    wy_window_metrics metrics = {};
    WY_TEST_CHECK(wy_window_get_metrics(window, &metrics, sizeof(metrics)) == WY_OK);
    WY_TEST_CHECK_EQ(metrics.backdrop.supported_flags,
                     WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT);
    WY_TEST_CHECK_EQ(metrics.backdrop.supported, 1);
    WY_TEST_CHECK_EQ(metrics.backdrop.requested_flags,
                     WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT | WY_WINDOW_BACKDROP_NOISE);
    WY_TEST_CHECK_EQ(metrics.backdrop.active, 1);
    WY_TEST_CHECK_EQ(metrics.backdrop.native_active, 1);
    WY_TEST_CHECK_EQ(metrics.backdrop.fallback_active, 0);
    WY_TEST_CHECK_EQ(metrics.backdrop.high_contrast_disabled, 0);
    WY_TEST_CHECK_EQ(metrics.backdrop.active_flags,
                     WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT);
    WY_TEST_CHECK_EQ(metrics.backdrop.fallback_color.r, 10);
    WY_TEST_CHECK_EQ(metrics.backdrop.fallback_color.a, 255);
    WY_TEST_CHECK_EQ(g_fake_backdrop_requested, WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT);
    WY_TEST_CHECK_EQ(g_fake_backdrop_set_calls, 1);
    wy_window_destroy(window);
  }

  /* Unsupported native fields or platform failure fall back deterministically. */
  g_fake_backdrop_supported = WY_WINDOW_BACKDROP_BLUR;
  g_fake_backdrop_fail = false;
  wy_window_desc fallback_desc = desc;
  fallback_desc.backdrop.flags = WY_WINDOW_BACKDROP_TINT;
  fallback_desc.backdrop.fallback_color = wy_color{90, 80, 70, 255};
  window = nullptr;
  WY_TEST_CHECK(wy_window_create(ctx, &fallback_desc, &window) == WY_OK && window != nullptr);
  if (window != nullptr) {
    wy_window_metrics metrics = {};
    WY_TEST_CHECK(wy_window_get_metrics(window, &metrics, sizeof(metrics)) == WY_OK);
    WY_TEST_CHECK_EQ(metrics.backdrop.requested_flags, WY_WINDOW_BACKDROP_TINT);
    WY_TEST_CHECK_EQ(metrics.backdrop.active_flags, 0);
    WY_TEST_CHECK_EQ(metrics.backdrop.native_active, 0);
    WY_TEST_CHECK_EQ(metrics.backdrop.fallback_active, 1);
    WY_TEST_CHECK_EQ(metrics.backdrop.active, 1);
    WY_TEST_CHECK_EQ(metrics.backdrop.fallback_color.r, 90);
    WY_TEST_CHECK(wy_window_commit(window, WY_COMMIT_FORCE) != 0);
    wy_image* image = nullptr;
    WY_TEST_CHECK(wy_window_capture(window, &image) == WY_OK && image != nullptr);
    if (image != nullptr) {
      uint32_t width = 0;
      uint32_t height = 0;
      uint32_t stride = 0;
      const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
      WY_TEST_CHECK(pixels != nullptr && width >= 40 && height >= 30);
      if (pixels != nullptr) {
        WY_TEST_CHECK_EQ(pixels[0], 90);
        WY_TEST_CHECK_EQ(pixels[1], 80);
        WY_TEST_CHECK_EQ(pixels[2], 70);
        WY_TEST_CHECK_EQ(pixels[3], 255);
      }
      wy_image_release(image);
    }
    wy_window_destroy(window);
  }

  /* High contrast suppresses native backdrop and uses the opaque fallback. */
  g_fake_system_theme.flags |= WY_SYSTEM_THEME_HIGH_CONTRAST;
  wy_context* hc_ctx = nullptr;
  WY_TEST_CHECK(wy_context_create_ex(&config, &hc_ctx) == WY_OK && hc_ctx != nullptr);
  if (hc_ctx != nullptr) {
    wy_window_desc high_contrast_desc = desc;
    high_contrast_desc.backdrop.flags = WY_WINDOW_BACKDROP_BLUR;
    high_contrast_desc.backdrop.fallback_color = wy_color{200, 100, 50, 255};
    window = nullptr;
    WY_TEST_CHECK(wy_window_create(hc_ctx, &high_contrast_desc, &window) == WY_OK &&
                  window != nullptr);
    if (window != nullptr) {
      wy_window_metrics metrics = {};
      WY_TEST_CHECK(wy_window_get_metrics(window, &metrics, sizeof(metrics)) == WY_OK);
      WY_TEST_CHECK_EQ(metrics.backdrop.supported_flags, WY_WINDOW_BACKDROP_BLUR);
      WY_TEST_CHECK_EQ(metrics.backdrop.high_contrast_disabled, 1);
      WY_TEST_CHECK_EQ(metrics.backdrop.native_active, 0);
      WY_TEST_CHECK_EQ(metrics.backdrop.fallback_active, 1);
      WY_TEST_CHECK_EQ(metrics.backdrop.active_flags, 0);
      wy_window_destroy(window);
    }
    wy_context_destroy(hc_ctx);
  }

  /* Invalid descriptors are rejected; disabled backdrop reports capability only. */
  wy_window_desc invalid = desc;
  invalid.backdrop.flags = 1u << 20;
  window = nullptr;
  WY_TEST_CHECK_EQ(wy_window_create(ctx, &invalid, &window), WY_ERR_INVALID_ARGUMENT);
  wy_window_desc plain = {};
  wy_window_desc_init(&plain, sizeof(plain));
  plain.title = "plain";
  plain.width = 40;
  plain.height = 30;
  plain.hidden = 1;
  window = nullptr;
  WY_TEST_CHECK(wy_window_create(ctx, &plain, &window) == WY_OK && window != nullptr);
  if (window != nullptr) {
    wy_window_metrics metrics = {};
    WY_TEST_CHECK(wy_window_get_metrics(window, &metrics, sizeof(metrics)) == WY_OK);
    WY_TEST_CHECK_EQ(metrics.backdrop.requested_flags, 0u);
    WY_TEST_CHECK_EQ(metrics.backdrop.active, 0);
    WY_TEST_CHECK_EQ(metrics.backdrop.fallback_active, 0);
    WY_TEST_CHECK_EQ(metrics.backdrop.supported_flags, WY_WINDOW_BACKDROP_BLUR);
    wy_window_destroy(window);
  }
  wy_context_destroy(ctx);
  g_fake_backdrop_fail = false;
  g_fake_backdrop_supported = 0;
}

void TestWindowBackdropTransitionsAndLegacyDescriptors() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 40;
  config.height = 30;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.platform_id = "window-test-platform";
  config.backend_id = "software";
  config.font_dir = WY_TEST_FONT_DIR;

  g_fake_backdrop_supported = WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT;
  g_fake_backdrop_requested = 0;
  g_fake_backdrop_set_calls = 0;
  g_fake_backdrop_disable_calls = 0;
  g_fake_backdrop_fail = false;
  g_next_window = 0;
  for (FakeWindowState& state : g_windows) {
    state = FakeWindowState{};
  }
  wy_system_theme_init(&g_fake_system_theme);
  g_fake_system_theme.flags = WY_SYSTEM_THEME_SYSTEM_COLORS;

  /* Legacy 72-byte wy_window_desc init/creation compatibility (#95). */
  wy_window_desc current_desc = {};
  wy_window_desc_init(&current_desc, sizeof(current_desc));
  WY_TEST_CHECK_EQ(current_desc.struct_size, sizeof(wy_window_desc));
  WY_TEST_CHECK(std::strcmp(current_desc.title, "wenyi") == 0);
  WY_TEST_CHECK_EQ(current_desc.width, 800);
  WY_TEST_CHECK_EQ(current_desc.height, 600);
  WY_TEST_CHECK_EQ(current_desc.backdrop.struct_size, sizeof(wy_window_backdrop_desc));
  WY_TEST_CHECK_EQ(current_desc.backdrop.flags, 0u);
  WY_TEST_CHECK_EQ(current_desc.backdrop.fallback_color.a, 255);

  /* Heap/pointer-helper current 96-byte layout with unknown object size (#101). */
  for (int fill = 0; fill < 2; ++fill) {
    auto* heap = static_cast<wy_window_desc*>(std::malloc(sizeof(wy_window_desc) + 32));
    WY_TEST_CHECK(heap != nullptr);
    if (heap == nullptr) {
      return;
    }
    auto* raw = reinterpret_cast<unsigned char*>(heap);
    std::memset(raw, fill == 0 ? 0 : 0xAB, sizeof(wy_window_desc) + 32);
    if (fill == 0) {
      std::memset(raw, 0, sizeof(wy_window_desc));
    }
    std::memset(raw + sizeof(wy_window_desc), 0xAB, 32);
    InitWindowDescThroughPointer(heap, sizeof(wy_window_desc));
    WY_TEST_CHECK_EQ(heap->struct_size, sizeof(wy_window_desc));
    WY_TEST_CHECK(std::strcmp(heap->title, "wenyi") == 0);
    WY_TEST_CHECK_EQ(heap->width, 800);
    WY_TEST_CHECK_EQ(heap->height, 600);
    WY_TEST_CHECK_EQ(heap->backdrop.struct_size, sizeof(wy_window_backdrop_desc));
    WY_TEST_CHECK_EQ(heap->backdrop.flags, 0u);
    WY_TEST_CHECK_EQ(heap->backdrop.fallback_color.a, 255);
    for (size_t index = sizeof(wy_window_desc); index < sizeof(wy_window_desc) + 32u; ++index) {
      WY_TEST_CHECK_EQ(raw[index], static_cast<unsigned char>(0xAB));
    }
    std::free(heap);
  }

  alignas(wy_window_desc) unsigned char legacy_desc_buffer[72 + 32];
  std::memset(legacy_desc_buffer, 0xAB, sizeof(legacy_desc_buffer));
  wy_window_desc_init(reinterpret_cast<wy_window_desc*>(legacy_desc_buffer), 72u);
  auto* legacy_desc = reinterpret_cast<wy_window_desc*>(legacy_desc_buffer);
  WY_TEST_CHECK_EQ(legacy_desc->struct_size, 72u);
  WY_TEST_CHECK(std::strcmp(legacy_desc->title, "wenyi") == 0);
  WY_TEST_CHECK_EQ(legacy_desc->width, 800);
  WY_TEST_CHECK_EQ(legacy_desc->height, 600);
  for (size_t index = 72; index < sizeof(legacy_desc_buffer); ++index) {
    WY_TEST_CHECK_EQ(legacy_desc_buffer[index], static_cast<unsigned char>(0xAB));
  }
  alignas(wy_window_desc) unsigned char legacy_desc_helper_buffer[72 + 32];
  std::memset(legacy_desc_helper_buffer, 0xAB, sizeof(legacy_desc_helper_buffer));
  InitWindowDescThroughPointer(reinterpret_cast<wy_window_desc*>(legacy_desc_helper_buffer), 72u);
  WY_TEST_CHECK_EQ(reinterpret_cast<wy_window_desc*>(legacy_desc_helper_buffer)->struct_size, 72u);
  for (size_t index = 72; index < sizeof(legacy_desc_helper_buffer); ++index) {
    WY_TEST_CHECK_EQ(legacy_desc_helper_buffer[index], static_cast<unsigned char>(0xAB));
  }
  void (*legacy_desc_init_symbol)(wy_window_desc*) = &wy_window_desc_init;
  alignas(wy_window_desc) unsigned char legacy_symbol_buffer[72 + 32];
  std::memset(legacy_symbol_buffer, 0xAB, sizeof(legacy_symbol_buffer));
  legacy_desc_init_symbol(reinterpret_cast<wy_window_desc*>(legacy_symbol_buffer));
  WY_TEST_CHECK_EQ(reinterpret_cast<wy_window_desc*>(legacy_symbol_buffer)->struct_size, 72u);
  for (size_t index = 72; index < sizeof(legacy_symbol_buffer); ++index) {
    WY_TEST_CHECK_EQ(legacy_symbol_buffer[index], static_cast<unsigned char>(0xAB));
  }

  wy_context* ctx = nullptr;
  WY_TEST_CHECK(wy_context_create_ex(&config, &ctx) == WY_OK && ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  alignas(wy_window_desc) unsigned char zero_legacy_desc[72 + 32];
  std::memset(zero_legacy_desc, 0xAB, sizeof(zero_legacy_desc));
  std::memset(zero_legacy_desc, 0, 72);
  auto* legacy_create_desc = reinterpret_cast<wy_window_desc*>(zero_legacy_desc);
  legacy_create_desc->title = "legacy";
  legacy_create_desc->width = 40;
  legacy_create_desc->height = 30;
  legacy_create_desc->hidden = 1;
  wy_window* window = nullptr;
  WY_TEST_CHECK(wy_window_create(ctx, legacy_create_desc, &window) == WY_OK && window != nullptr);
  for (size_t index = 72; index < sizeof(zero_legacy_desc); ++index) {
    WY_TEST_CHECK_EQ(zero_legacy_desc[index], static_cast<unsigned char>(0xAB));
  }
  if (window != nullptr) {
    /* Legacy 36-byte and current 64-byte wy_window_metrics outputs (#97). */
    auto verify_legacy_metrics = [](unsigned char* buffer) {
      auto* legacy_metrics = reinterpret_cast<wy_window_metrics*>(buffer);
      WY_TEST_CHECK_EQ(legacy_metrics->struct_size, 36u);
      WY_TEST_CHECK_EQ(legacy_metrics->logical_width, 40);
      WY_TEST_CHECK_EQ(legacy_metrics->logical_height, 30);
      for (size_t index = 36; index < 36 + 32; ++index) {
        WY_TEST_CHECK_EQ(buffer[index], static_cast<unsigned char>(0xEF));
      }
    };
    using MetricsFn = wy_status (*)(wy_window*, wy_window_metrics*);
    MetricsFn metrics_symbol = &wy_window_get_metrics;
    alignas(wy_window_metrics) unsigned char legacy_metrics_buffer[36 + 32];
    std::memset(legacy_metrics_buffer, 0xEF, sizeof(legacy_metrics_buffer));
    std::memset(legacy_metrics_buffer, 0, 36);
    WY_TEST_CHECK_EQ(
        metrics_symbol(window, reinterpret_cast<wy_window_metrics*>(legacy_metrics_buffer)), WY_OK);
    verify_legacy_metrics(legacy_metrics_buffer);
    alignas(wy_window_metrics) unsigned char legacy_metrics_macro_buffer[36 + 32];
    std::memset(legacy_metrics_macro_buffer, 0xEF, sizeof(legacy_metrics_macro_buffer));
    std::memset(legacy_metrics_macro_buffer, 0, 36);
    WY_TEST_CHECK_EQ(
        wy_window_get_metrics(
            window, reinterpret_cast<wy_window_metrics*>(legacy_metrics_macro_buffer), 36u),
        WY_OK);
    verify_legacy_metrics(legacy_metrics_macro_buffer);
    alignas(wy_window_metrics) unsigned char legacy_metrics_helper_buffer[36 + 32];
    std::memset(legacy_metrics_helper_buffer, 0xEF, sizeof(legacy_metrics_helper_buffer));
    std::memset(legacy_metrics_helper_buffer, 0, 36);
    WY_TEST_CHECK_EQ(
        GetMetricsThroughPointer(
            window, reinterpret_cast<wy_window_metrics*>(legacy_metrics_helper_buffer), 36u),
        WY_OK);
    verify_legacy_metrics(legacy_metrics_helper_buffer);
    alignas(wy_window_metrics) unsigned char declared_metrics_buffer[36 + 32];
    std::memset(declared_metrics_buffer, 0xEF, sizeof(declared_metrics_buffer));
    std::memset(declared_metrics_buffer, 0, 36);
    auto* declared_metrics = reinterpret_cast<wy_window_metrics*>(declared_metrics_buffer);
    declared_metrics->struct_size = 36;
    WY_TEST_CHECK_EQ(wy_window_get_metrics(window, declared_metrics, 36u), WY_OK);
    verify_legacy_metrics(declared_metrics_buffer);
    wy_window_metrics current_metrics = {};
    WY_TEST_CHECK_EQ(wy_window_get_metrics(window, &current_metrics, sizeof(current_metrics)),
                     WY_OK);
    WY_TEST_CHECK_EQ(current_metrics.struct_size, sizeof(wy_window_metrics));
    WY_TEST_CHECK_EQ(current_metrics.backdrop.supported_flags,
                     WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT);
    WY_TEST_CHECK_EQ(current_metrics.logical_width, 40);

    /* Heap/pointer-helper current 64-byte metrics with unknown object size (#101). */
    auto* heap_metrics =
        static_cast<wy_window_metrics*>(std::malloc(sizeof(wy_window_metrics) + 32));
    WY_TEST_CHECK(heap_metrics != nullptr);
    if (heap_metrics != nullptr) {
      auto* raw = reinterpret_cast<unsigned char*>(heap_metrics);
      std::memset(raw, 0xEF, sizeof(wy_window_metrics) + 32);
      std::memset(raw, 0, sizeof(wy_window_metrics));
      WY_TEST_CHECK_EQ(GetMetricsThroughPointer(window, heap_metrics, sizeof(wy_window_metrics)),
                       WY_OK);
      WY_TEST_CHECK_EQ(heap_metrics->struct_size, sizeof(wy_window_metrics));
      WY_TEST_CHECK_EQ(heap_metrics->logical_width, 40);
      WY_TEST_CHECK_EQ(heap_metrics->backdrop.supported_flags,
                       WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT);
      for (size_t index = sizeof(wy_window_metrics); index < sizeof(wy_window_metrics) + 32u;
           ++index) {
        WY_TEST_CHECK_EQ(raw[index], static_cast<unsigned char>(0xEF));
      }
      std::free(heap_metrics);
    }

    /* Native active -> high contrast disables it; leaving high contrast reapplies (#99). */
    g_fake_backdrop_set_calls = 0;
    g_fake_backdrop_disable_calls = 0;
    g_fake_backdrop_requested = 0;
    wy_window_destroy(window);
    window = nullptr;
    g_next_window = 0;
    for (FakeWindowState& state : g_windows) {
      state = FakeWindowState{};
    }
    wy_context_destroy(ctx);
    ctx = nullptr;
    WY_TEST_CHECK(wy_context_create_ex(&config, &ctx) == WY_OK && ctx != nullptr);
    if (ctx == nullptr) {
      return;
    }
    wy_window_desc backdrop_desc = {};
    wy_window_desc_init(&backdrop_desc, sizeof(backdrop_desc));
    backdrop_desc.title = "backdrop-transition";
    backdrop_desc.width = 40;
    backdrop_desc.height = 30;
    backdrop_desc.hidden = 1;
    backdrop_desc.backdrop.flags = WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT;
    WY_TEST_CHECK(wy_window_create(ctx, &backdrop_desc, &window) == WY_OK && window != nullptr);
    if (window != nullptr) {
      wy_window_metrics metrics = {};
      WY_TEST_CHECK_EQ(wy_window_get_metrics(window, &metrics, sizeof(metrics)), WY_OK);
      WY_TEST_CHECK_EQ(metrics.backdrop.native_active, 1);
      WY_TEST_CHECK_EQ(metrics.backdrop.active_flags,
                       WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT);
      WY_TEST_CHECK_EQ(g_fake_backdrop_disable_calls, 0);
      g_fake_system_theme.flags |= WY_SYSTEM_THEME_HIGH_CONTRAST;
      PushEvent(0, WY_PLATFORM_EVENT_SYSTEM_THEME_CHANGED, 1.25);
      wy_window_event event = {};
      WY_TEST_CHECK_EQ(wy_window_poll_event(window, &event), WY_OK);
      WY_TEST_CHECK_EQ(event.type, WY_WINDOW_EVENT_THEME_CHANGED);
      WY_TEST_CHECK_EQ(wy_window_get_metrics(window, &metrics, sizeof(metrics)), WY_OK);
      WY_TEST_CHECK_EQ(metrics.backdrop.high_contrast_disabled, 1);
      WY_TEST_CHECK_EQ(metrics.backdrop.native_active, 0);
      WY_TEST_CHECK_EQ(metrics.backdrop.active_flags, 0u);
      WY_TEST_CHECK_EQ(metrics.backdrop.fallback_active, 1);
      WY_TEST_CHECK(g_fake_backdrop_disable_calls >= 1);
      WY_TEST_CHECK_EQ(g_fake_backdrop_requested, 0u);
      g_fake_system_theme.flags &= ~WY_SYSTEM_THEME_HIGH_CONTRAST;
      PushEvent(0, WY_PLATFORM_EVENT_SYSTEM_THEME_CHANGED, 2.0);
      WY_TEST_CHECK_EQ(wy_window_poll_event(window, &event), WY_OK);
      WY_TEST_CHECK_EQ(wy_window_get_metrics(window, &metrics, sizeof(metrics)), WY_OK);
      WY_TEST_CHECK_EQ(metrics.backdrop.high_contrast_disabled, 0);
      WY_TEST_CHECK_EQ(metrics.backdrop.native_active, 1);
      WY_TEST_CHECK_EQ(metrics.backdrop.active_flags,
                       WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT);
      WY_TEST_CHECK_EQ(metrics.backdrop.fallback_active, 0);
      WY_TEST_CHECK_EQ(g_fake_backdrop_requested,
                       WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT);
      wy_window_destroy(window);
    }
  }

  /* Legacy 104-byte and current 112-byte wy_info outputs (#97). */
  if (ctx != nullptr) {
    wy_info info = {};
    WY_TEST_CHECK_EQ(wy_context_get_info(ctx, &info, sizeof(info)), WY_OK);
    WY_TEST_CHECK_EQ(info.struct_size, sizeof(wy_info));
    WY_TEST_CHECK(info.platform_id != nullptr &&
                  std::strcmp(info.platform_id, "window-test-platform") == 0);
    WY_TEST_CHECK_EQ(info.window_backdrop_capabilities,
                     WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT);
    auto verify_legacy_info = [](unsigned char* buffer) {
      auto* legacy_info = reinterpret_cast<wy_info*>(buffer);
      WY_TEST_CHECK_EQ(legacy_info->struct_size, 104u);
      WY_TEST_CHECK(legacy_info->platform_id != nullptr &&
                    std::strcmp(legacy_info->platform_id, "window-test-platform") == 0);
      for (size_t index = 104; index < 104 + 32; ++index) {
        WY_TEST_CHECK_EQ(buffer[index], static_cast<unsigned char>(0xCD));
      }
    };
    using InfoFn = wy_status (*)(wy_context*, wy_info*);
    InfoFn info_symbol = &wy_context_get_info;
    alignas(wy_info) unsigned char legacy_info_buffer[104 + 32];
    std::memset(legacy_info_buffer, 0xCD, sizeof(legacy_info_buffer));
    std::memset(legacy_info_buffer, 0, 104);
    WY_TEST_CHECK_EQ(info_symbol(ctx, reinterpret_cast<wy_info*>(legacy_info_buffer)), WY_OK);
    verify_legacy_info(legacy_info_buffer);
    alignas(wy_info) unsigned char legacy_info_macro_buffer[104 + 32];
    std::memset(legacy_info_macro_buffer, 0xCD, sizeof(legacy_info_macro_buffer));
    std::memset(legacy_info_macro_buffer, 0, 104);
    WY_TEST_CHECK_EQ(
        wy_context_get_info(ctx, reinterpret_cast<wy_info*>(legacy_info_macro_buffer), 104u),
        WY_OK);
    verify_legacy_info(legacy_info_macro_buffer);
    alignas(wy_info) unsigned char legacy_info_helper_buffer[104 + 32];
    std::memset(legacy_info_helper_buffer, 0xCD, sizeof(legacy_info_helper_buffer));
    std::memset(legacy_info_helper_buffer, 0, 104);
    WY_TEST_CHECK_EQ(
        GetInfoThroughPointer(ctx, reinterpret_cast<wy_info*>(legacy_info_helper_buffer), 104u),
        WY_OK);
    verify_legacy_info(legacy_info_helper_buffer);
    alignas(wy_info) unsigned char declared_info_buffer[104 + 32];
    std::memset(declared_info_buffer, 0xCD, sizeof(declared_info_buffer));
    std::memset(declared_info_buffer, 0, 104);
    auto* declared_info = reinterpret_cast<wy_info*>(declared_info_buffer);
    declared_info->struct_size = 104;
    WY_TEST_CHECK_EQ(wy_context_get_info(ctx, declared_info, 104u), WY_OK);
    verify_legacy_info(declared_info_buffer);
    alignas(wy_info) unsigned char current_info_buffer[112 + 32];
    std::memset(current_info_buffer, 0xCD, sizeof(current_info_buffer));
    std::memset(current_info_buffer, 0, 112);
    auto* current_info = reinterpret_cast<wy_info*>(current_info_buffer);
    current_info->struct_size = 112;
    WY_TEST_CHECK_EQ(wy_context_get_info(ctx, current_info, 112u), WY_OK);
    WY_TEST_CHECK_EQ(current_info->struct_size, sizeof(wy_info));
    WY_TEST_CHECK_EQ(current_info->window_backdrop_capabilities,
                     WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT);
    for (size_t index = 112; index < sizeof(current_info_buffer); ++index) {
      WY_TEST_CHECK_EQ(current_info_buffer[index], static_cast<unsigned char>(0xCD));
    }

    /* Heap/pointer-helper current 112-byte info with unknown object size (#101). */
    auto* heap_info = static_cast<wy_info*>(std::malloc(sizeof(wy_info) + 32));
    WY_TEST_CHECK(heap_info != nullptr);
    if (heap_info != nullptr) {
      auto* raw = reinterpret_cast<unsigned char*>(heap_info);
      std::memset(raw, 0xCD, sizeof(wy_info) + 32);
      std::memset(raw, 0, sizeof(wy_info));
      WY_TEST_CHECK_EQ(GetInfoThroughPointer(ctx, heap_info, sizeof(wy_info)), WY_OK);
      WY_TEST_CHECK_EQ(heap_info->struct_size, sizeof(wy_info));
      WY_TEST_CHECK(heap_info->platform_id != nullptr &&
                    std::strcmp(heap_info->platform_id, "window-test-platform") == 0);
      WY_TEST_CHECK_EQ(heap_info->window_backdrop_capabilities,
                       WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT);
      for (size_t index = sizeof(wy_info); index < sizeof(wy_info) + 32u; ++index) {
        WY_TEST_CHECK_EQ(raw[index], static_cast<unsigned char>(0xCD));
      }
      std::free(heap_info);
    }
    wy_context_destroy(ctx);
  }
  g_next_window = 0;
  for (FakeWindowState& state : g_windows) {
    state = FakeWindowState{};
  }
  g_fake_backdrop_supported = 0;
  g_fake_backdrop_requested = 0;
  g_fake_backdrop_disable_calls = 0;
  g_fake_backdrop_fail = false;
}

void TestFakeInputContract() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 120;
  config.height = 80;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.platform_id = "window-test-platform";
  config.backend_id = "software";
  config.font_dir = WY_TEST_FONT_DIR;
  wy_context* ctx = nullptr;
  WY_TEST_CHECK(wy_context_create_ex(&config, &ctx) == WY_OK && ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }

  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.display = WY_DISPLAY_COLUMN;
  root_style.gap = 0.0f;
  WY_TEST_CHECK(wy_node_set_style(ctx, wy_context_root(ctx), &root_style) == WY_OK);
  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.width = wy_length{WY_LENGTH_PX, 60.0f};
  box_style.height = wy_length{WY_LENGTH_PX, 30.0f};
  const wy_node first = wy_box_create(ctx, wy_context_root(ctx), &box_style);
  const wy_node second = wy_box_create(ctx, wy_context_root(ctx), &box_style);
  WY_TEST_CHECK(first != 0 && second != 0);
  wy_a11y_info a11y = {};
  wy_a11y_info_init(&a11y);
  a11y.role = WY_A11Y_ROLE_BUTTON;
  a11y.flags = WY_A11Y_FOCUSABLE;
  a11y.name = "first";
  WY_TEST_CHECK(wy_node_set_a11y(ctx, first, &a11y) == WY_OK);
  a11y.name = "second";
  WY_TEST_CHECK(wy_node_set_a11y(ctx, second, &a11y) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = "fake input";
  desc.width = 120;
  desc.height = 80;
  desc.hidden = 1;
  wy_window* window = nullptr;
  WY_TEST_CHECK(wy_window_create(ctx, &desc, &window) == WY_OK && window != nullptr);
  if (window == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK(wy_window_show(window, 1) == WY_OK);

  wy_info info = {};
  WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
  WY_TEST_CHECK((info.input_capabilities & WY_INPUT_CAP_TOUCH) != 0);
  WY_TEST_CHECK((info.input_capabilities & WY_INPUT_CAP_PEN) != 0);
  WY_TEST_CHECK((info.input_capabilities & WY_INPUT_CAP_GESTURE) != 0);
  WY_TEST_CHECK((info.input_capabilities & WY_INPUT_CAP_CURSOR) != 0);
  WY_TEST_CHECK((info.input_capabilities & WY_INPUT_CAP_POINTER_CAPTURE) != 0);

  const int window_slot = g_next_window;
  EventLog log;
  WY_TEST_CHECK(wy_node_on_event(ctx, wy_context_root(ctx), kInputEventMask, &RecordInputEvent,
                                 &log) == WY_OK);
  WY_TEST_CHECK(wy_node_set_focus(ctx, first, 1) == WY_OK);
  // Background input is gated on per-window focus. The fake adapter has no
  // native focus query, so the deterministic path delivers focus first.
  wy_window_event focus_event = {};
  PushEvent(window_slot, WY_PLATFORM_EVENT_WINDOW_FOCUS_GAINED, 0.5);
  WY_TEST_CHECK(wy_window_poll_event(window, &focus_event) == WY_OK &&
                focus_event.type == WY_WINDOW_EVENT_FOCUS_GAINED);
  log = EventLog{};

  // Tab traverses focus through the real framework window event path.
  FakeEvent& tab = PushEvent(window_slot, WY_PLATFORM_EVENT_KEY_DOWN, 1.0);
  tab.key = WY_KEY_TAB;
  FakeEvent& tab_up = PushEvent(window_slot, WY_PLATFORM_EVENT_KEY_UP, 1.01);
  tab_up.key = WY_KEY_TAB;
  wy_window_event window_event = {};
  WY_TEST_CHECK(wy_window_poll_event(window, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_NONE);
  WY_TEST_CHECK(log.focus_ins == 1 && log.focus_target == second);
  WY_TEST_CHECK(log.last_key == WY_KEY_TAB);

  // Normalized key values, modifiers and repeat reach the app event.
  log = EventLog{};
  FakeEvent& home = PushEvent(window_slot, WY_PLATFORM_EVENT_KEY_DOWN, 2.0);
  home.key = WY_KEY_HOME;
  home.modifiers = WY_MOD_SHIFT;
  home.repeat = 1;
  WY_TEST_CHECK(wy_window_poll_event(window, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_NONE);
  WY_TEST_CHECK(log.last_type == WY_EVENT_KEY_DOWN && log.last_key == WY_KEY_HOME);
  WY_TEST_CHECK(log.last_modifiers == WY_MOD_SHIFT && log.last_repeat == 1);

  // Pointer enter/leave follows hit-test transitions without toggling between
  // descendants of the same target.
  log = EventLog{};
  FakeEvent& move_first = PushEvent(window_slot, WY_PLATFORM_EVENT_POINTER_MOVE, 3.0);
  move_first.x = 20.0f;
  move_first.y = 15.0f;
  move_first.pointer_id = 5;
  move_first.pointer_type = WY_POINTER_TYPE_MOUSE;
  WY_TEST_CHECK(wy_window_poll_event(window, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_NONE);
  WY_TEST_CHECK(log.enters == 1 && log.enter_target == first && log.leaves == 0);
  WY_TEST_CHECK(log.last_type == WY_EVENT_POINTER_MOVE && log.last_pointer_id == 5);
  WY_TEST_CHECK(log.last_pointer_type == WY_POINTER_TYPE_MOUSE);

  log = EventLog{};
  FakeEvent& move_second = PushEvent(window_slot, WY_PLATFORM_EVENT_POINTER_MOVE, 3.1);
  move_second.x = 20.0f;
  move_second.y = 45.0f;
  WY_TEST_CHECK(wy_window_poll_event(window, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_NONE);
  WY_TEST_CHECK(log.leaves == 1 && log.leave_target == first);
  WY_TEST_CHECK(log.enters == 1 && log.enter_target == second);
  // Touch pressure, identity and pen class survive normalization.
  log = EventLog{};
  FakeEvent& touch = PushEvent(window_slot, WY_PLATFORM_EVENT_POINTER_DOWN, 4.0);
  touch.x = 20.0f;
  touch.y = 45.0f;
  touch.button = 0;
  touch.pointer_id = 7;
  touch.pointer_type = WY_POINTER_TYPE_TOUCH;
  touch.pressure = 0.5f;
  WY_TEST_CHECK(wy_window_poll_event(window, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_NONE);
  WY_TEST_CHECK(log.last_type == WY_EVENT_POINTER_DOWN && log.last_target == second);
  WY_TEST_CHECK(log.last_pointer_id == 7 && log.last_pointer_type == WY_POINTER_TYPE_TOUCH);
  WY_TEST_CHECK(log.last_pressure > 0.49f && log.last_pressure < 0.51f);

  log = EventLog{};
  FakeEvent& pen = PushEvent(window_slot, WY_PLATFORM_EVENT_POINTER_MOVE, 4.1);
  pen.x = 20.0f;
  pen.y = 10.0f;
  pen.pointer_id = 11;
  pen.pointer_type = WY_POINTER_TYPE_PEN;
  pen.pressure = 0.75f;
  WY_TEST_CHECK(wy_window_poll_event(window, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_NONE);
  WY_TEST_CHECK(log.last_pointer_type == WY_POINTER_TYPE_PEN && log.last_pointer_id == 11);
  WY_TEST_CHECK(log.last_pressure > 0.74f && log.last_pressure < 0.76f);

  // Pinch gesture targets the hovered node and carries its scale.
  log = EventLog{};
  FakeEvent& gesture = PushEvent(window_slot, WY_PLATFORM_EVENT_GESTURE, 5.0);
  gesture.gesture = WY_GESTURE_PINCH;
  gesture.gesture_scale = 1.25f;
  WY_TEST_CHECK(wy_window_poll_event(window, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_NONE);
  WY_TEST_CHECK(log.last_type == WY_EVENT_GESTURE && log.last_target == first);
  WY_TEST_CHECK(log.last_gesture == WY_GESTURE_PINCH && log.last_gesture_scale > 1.24f);

  // Pointer cancel emits cancel and then a leave for the hovered node.
  log = EventLog{};
  FakeEvent& cancel = PushEvent(window_slot, WY_PLATFORM_EVENT_POINTER_CANCEL, 5.1);
  cancel.x = 20.0f;
  cancel.y = 10.0f;
  WY_TEST_CHECK(wy_window_poll_event(window, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_NONE);
  WY_TEST_CHECK(log.leaves == 1 && log.leave_target == first);

  // Focus loss clears hover so the next frame starts without a stale target.
  log = EventLog{};
  FakeEvent& hover_again = PushEvent(window_slot, WY_PLATFORM_EVENT_POINTER_MOVE, 5.9);
  hover_again.x = 20.0f;
  hover_again.y = 45.0f;
  WY_TEST_CHECK(wy_window_poll_event(window, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_NONE);
  WY_TEST_CHECK(log.enters == 1 && log.enter_target == second);
  log = EventLog{};
  PushEvent(window_slot, WY_PLATFORM_EVENT_WINDOW_FOCUS_LOST, 6.0);
  WY_TEST_CHECK(wy_window_poll_event(window, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_FOCUS_LOST);
  WY_TEST_CHECK(log.leaves == 1 && log.leave_target == second);

  // Cursor shape and pointer capture routes are explicit and capability gated.
  const int cursor_calls = g_set_cursor_calls;
  WY_TEST_CHECK(wy_window_set_cursor(window, WY_CURSOR_IBEAM) == WY_OK);
  WY_TEST_CHECK(g_set_cursor_calls == cursor_calls + 1 && g_last_cursor_shape == WY_CURSOR_IBEAM);
  WY_TEST_CHECK(wy_window_set_cursor(window, 1000) == WY_ERR_INVALID_ARGUMENT);
  const int capture_calls = g_capture_calls;
  WY_TEST_CHECK(wy_window_set_pointer_capture(window, 1) == WY_OK);
  WY_TEST_CHECK(g_capture_calls == capture_calls + 1 && g_last_capture == 1);
  WY_TEST_CHECK(wy_window_set_pointer_capture(window, 0) == WY_OK && g_last_capture == 0);

  wy_window_destroy(window);
  wy_context_destroy(ctx);
}

#if defined(_WIN32)
bool QueryNativeImeFontHeight(HWND hwnd, LONG* out_height) {
  if (hwnd == nullptr || out_height == nullptr) {
    return false;
  }
  HIMC context = ImmGetContext(hwnd);
  if (context == nullptr) {
    return false;
  }
  LOGFONTW font = {};
  const bool ok = ImmGetCompositionFontW(context, &font) != FALSE;
  ImmReleaseContext(hwnd, context);
  if (!ok) {
    return false;
  }
  *out_height = font.lfHeight;
  return true;
}

bool QueryNativeImePlacement(HWND hwnd, COMPOSITIONFORM* out_composition,
                             CANDIDATEFORM* out_candidate) {
  if (hwnd == nullptr || out_composition == nullptr || out_candidate == nullptr) {
    return false;
  }
  HIMC context = ImmGetContext(hwnd);
  if (context == nullptr) {
    return false;
  }
  *out_composition = {};
  *out_candidate = {};
  out_candidate->dwIndex = 0;
  const bool composition_ok = ImmGetCompositionWindow(context, out_composition) != FALSE;
  const bool candidate_ok = ImmGetCandidateWindow(context, 0, out_candidate) != FALSE;
  ImmReleaseContext(hwnd, context);
  return composition_ok && candidate_ok;
}

// Real Windows composition-font gate: a hidden SDL3 framework window verifies
// that focused Input/TextArea font sizes reach the IMM32 composition font and
// that explicit/custom ownership restores the platform default.
void TestRealImeFontSync() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 360;
  config.height = 220;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.headless = 0;
  config.allow_software_fallback = 1;
  config.font_dir = WY_TEST_FONT_DIR;
  wy_context* ctx = nullptr;
  if (wy_context_create_ex(&config, &ctx) != WY_OK || ctx == nullptr) {
    std::printf("real Windows IME font check skipped: context unavailable\n");
    return;
  }
  wy_info info = {};
  if (wy_context_get_info(ctx, &info, sizeof(info)) != WY_OK ||
      std::strcmp(info.platform_id, "sdl3") != 0) {
    std::printf("real Windows IME font check skipped: SDL3 platform adapter unavailable\n");
    wy_context_destroy(ctx);
    return;
  }
  const std::string title = "wenyi ime font " + std::to_string(GetCurrentProcessId());
  const std::wstring wide_title(title.begin(), title.end());
  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = title.c_str();
  desc.width = 360;
  desc.height = 220;
  desc.hidden = 1;
  wy_window* window = nullptr;
  if (wy_window_create(ctx, &desc, &window) != WY_OK || window == nullptr) {
    std::printf("real Windows IME font check skipped: window unavailable (%s)\n",
                wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return;
  }
  HWND hwnd = FindWindowW(nullptr, wide_title.c_str());
  if (hwnd == nullptr) {
    std::printf("real Windows IME font check skipped: native window handle unavailable\n");
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return;
  }
  wy_context* scene = wy_window_context(window);
  WY_TEST_CHECK(scene != nullptr);
  if (scene == nullptr) {
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return;
  }
  // Start platform text input through a raw custom text node so the native
  // IME context exists and exposes the platform default composition font.
  wy_text_style raw_style = {};
  wy_text_style_init(&raw_style);
  const wy_node raw_input = wy_text_create(scene, wy_context_root(scene), "custom", 6, &raw_style);
  WY_TEST_CHECK(raw_input != 0);
  if (raw_input != 0) {
    wy_a11y_info raw_a11y = {};
    wy_a11y_info_init(&raw_a11y);
    raw_a11y.role = WY_A11Y_ROLE_TEXT_INPUT;
    raw_a11y.flags = WY_A11Y_FOCUSABLE;
    raw_a11y.name = "custom ime";
    WY_TEST_CHECK_EQ(wy_node_set_a11y(scene, raw_input, &raw_a11y), WY_OK);
    WY_TEST_CHECK_EQ(wy_node_set_focus(scene, raw_input, 1), WY_OK);
  }
  LONG base_height = 0;
  if (!QueryNativeImeFontHeight(hwnd, &base_height)) {
    std::printf("real Windows IME font check skipped: composition font unavailable\n");
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return;
  }

  auto make_input = [&](float y, float font_size) {
    wy_style style = AbsoluteComponentStyle(20.0f, y, 180.0f, 32.0f);
    wy_text_style text_style = {};
    wy_text_style_init(&text_style);
    text_style.size = font_size;
    text_style.line_height = font_size * 1.2f;
    text_style.wrap = 0;
    wy_component component =
        CreateComponent(scene, WY_TYPE_INPUT, wy_context_root(scene), &style, &text_style);
    if (component != 0) {
      WY_TEST_CHECK_EQ(wy_component_set_str(scene, component, WY_PROP_TEXT, "ime", 3), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_i64(scene, component, WY_PROP_CARET, 3), WY_OK);
    }
    return component;
  };

  const wy_component first = make_input(20.0f, 20.0f);
  const wy_component second = make_input(70.0f, 15.0f);
  WY_TEST_CHECK(first != 0 && second != 0);
  if (first != 0 && second != 0) {
    WY_TEST_CHECK(wy_context_commit(scene, WY_COMMIT_FORCE) != 0);
    auto check_height = [&](float font_size) {
      LONG actual = 0;
      const bool read = QueryNativeImeFontHeight(hwnd, &actual);
      WY_TEST_CHECK(read);
      wy_scale_info scale = {};
      WY_TEST_CHECK_EQ(wy_context_get_scale_info(scene, &scale), WY_OK);
      const LONG expected = -static_cast<LONG>(std::lround(font_size * scale.render_scale));
      if (read && actual != expected) {
        std::printf("IME font height mismatch: size %.2f scale %.2f expected %ld actual %ld\n",
                    font_size, scale.render_scale, expected, actual);
      }
      WY_TEST_CHECK_EQ(actual, expected);
    };

    WY_TEST_CHECK_EQ(wy_component_invoke(scene, first, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    check_height(20.0f);
    COMPOSITIONFORM composition = {};
    CANDIDATEFORM candidate = {};
    if (QueryNativeImePlacement(hwnd, &composition, &candidate)) {
      const LONG area_height = composition.rcArea.bottom - composition.rcArea.top;
      // Native composition must start near the top of the requested area, not
      // at its bottom edge from the SDL signed-lfHeight bug.
      WY_TEST_CHECK(area_height > 0);
      // Single-line Input publishes the whole field height so the candidate
      // window opens below the field instead of overlapping it.
      wy_scale_info ime_scale = {};
      WY_TEST_CHECK_EQ(wy_context_get_scale_info(scene, &ime_scale), WY_OK);
      const LONG expected_height = static_cast<LONG>(std::lround(32.0f * ime_scale.render_scale));
      WY_TEST_CHECK_EQ(area_height, expected_height);
      WY_TEST_CHECK(composition.ptCurrentPos.y >= composition.rcArea.top - 4);
      WY_TEST_CHECK(composition.ptCurrentPos.y <= composition.rcArea.top + area_height / 2);
      WY_TEST_CHECK_EQ(candidate.ptCurrentPos.y, composition.rcArea.top);
    } else {
      std::printf("real Windows IME placement check skipped: composition area unavailable\n");
    }

    wy_text_style resized_style = {};
    wy_text_style_init(&resized_style);
    resized_style.size = 28.0f;
    resized_style.line_height = 34.0f;
    resized_style.wrap = 0;
    WY_TEST_CHECK_EQ(wy_component_set_text_style(scene, first, &resized_style), WY_OK);
    WY_TEST_CHECK(wy_context_commit(scene, WY_COMMIT_FORCE) != 0);
    check_height(28.0f);

    WY_TEST_CHECK_EQ(wy_component_invoke(scene, second, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    check_height(15.0f);

    WY_TEST_CHECK_EQ(wy_window_set_page_zoom(window, 1.5f), WY_OK);
    WY_TEST_CHECK(wy_context_commit(scene, WY_COMMIT_FORCE) != 0);
    check_height(15.0f);
    WY_TEST_CHECK_EQ(wy_window_set_pinch_zoom(window, 1.25f), WY_OK);
    check_height(15.0f);
    WY_TEST_CHECK_EQ(wy_window_set_pinch_zoom(window, 1.0f), WY_OK);
    WY_TEST_CHECK_EQ(wy_window_set_page_zoom(window, 1.0f), WY_OK);
    WY_TEST_CHECK(wy_context_commit(scene, WY_COMMIT_FORCE) != 0);
    check_height(15.0f);

    // Explicit wy_context_set_ime_area ownership restores the platform default
    // composition font; a later component caret update reclaims it.
    WY_TEST_CHECK_EQ(wy_context_set_ime_area(scene, wy_rect{20.0f, 30.0f, 120.0f, 24.0f}, 0.0f),
                     WY_OK);
    LONG reset_height = 0;
    const bool reset_read = QueryNativeImeFontHeight(hwnd, &reset_height);
    WY_TEST_CHECK(reset_read);
    if (reset_read) {
      WY_TEST_CHECK_EQ(reset_height, base_height);
    }
    WY_TEST_CHECK_EQ(wy_component_set_i64(scene, second, WY_PROP_CARET, 0), WY_OK);
    check_height(15.0f);

    // Focusing a raw/custom text node stops the component editor and must not
    // leave the component font applied to the native IME.
    if (raw_input != 0) {
      WY_TEST_CHECK_EQ(wy_node_set_focus(scene, raw_input, 1), WY_OK);
      LONG custom_height = 0;
      const bool custom_read = QueryNativeImeFontHeight(hwnd, &custom_height);
      WY_TEST_CHECK(custom_read);
      if (custom_read) {
        WY_TEST_CHECK_EQ(custom_height, base_height);
      }
      WY_TEST_CHECK_EQ(wy_context_set_ime_area(scene, wy_rect{10.0f, 12.0f, 80.0f, 20.0f}, 0.0f),
                       WY_OK);
      custom_height = 0;
      const bool explicit_read = QueryNativeImeFontHeight(hwnd, &custom_height);
      WY_TEST_CHECK(explicit_read);
      if (explicit_read) {
        WY_TEST_CHECK_EQ(custom_height, base_height);
      }
      // Returning focus to the component reapplies its matched font.
      WY_TEST_CHECK_EQ(wy_component_invoke(scene, second, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                       WY_OK);
      check_height(15.0f);
    }
  }

  wy_window_destroy(window);
  wy_context_destroy(ctx);
}

// Real Windows IME candidate-area gate: a focused Input inside a translated
// subtree must publish transformed scene coordinates to SDL3/IMM instead of
// the raw pre-transform layout (which pushes the candidate offscreen).
void TestRealImeAreaFollowsTransform() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 360;
  config.height = 220;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.headless = 0;
  config.allow_software_fallback = 1;
  config.font_dir = WY_TEST_FONT_DIR;
  wy_context* ctx = nullptr;
  if (wy_context_create_ex(&config, &ctx) != WY_OK || ctx == nullptr) {
    std::printf("real Windows IME area check skipped: context unavailable\n");
    return;
  }
  wy_info info = {};
  if (wy_context_get_info(ctx, &info, sizeof(info)) != WY_OK ||
      std::strcmp(info.platform_id, "sdl3") != 0) {
    std::printf("real Windows IME area check skipped: SDL3 platform adapter unavailable\n");
    wy_context_destroy(ctx);
    return;
  }
  const std::string title = "wenyi ime area " + std::to_string(GetCurrentProcessId());
  const std::wstring wide_title(title.begin(), title.end());
  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = title.c_str();
  desc.width = 360;
  desc.height = 220;
  desc.hidden = 1;
  wy_window* window = nullptr;
  if (wy_window_create(ctx, &desc, &window) != WY_OK || window == nullptr) {
    std::printf("real Windows IME area check skipped: window unavailable (%s)\n",
                wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return;
  }
  HWND hwnd = FindWindowW(nullptr, wide_title.c_str());
  wy_context* scene = wy_window_context(window);
  WY_TEST_CHECK(hwnd != nullptr && scene != nullptr);
  if (hwnd == nullptr || scene == nullptr) {
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return;
  }
  constexpr float kShiftY = -800.0f;
  wy_style parent_style = AbsoluteComponentStyle(0.0f, 0.0f, 360.0f, 220.0f);
  parent_style.transform[5] = kShiftY;
  wy_component parent = 0;
  wy_component_desc parent_desc = wy_component_desc_zero();
  parent_desc.type_id = WY_TYPE_CONTAINER;
  parent_desc.parent = wy_context_root(scene);
  parent_desc.style = &parent_style;
  WY_TEST_CHECK_EQ(wy_component_create(scene, &parent_desc, &parent), WY_OK);
  wy_style input_style = AbsoluteComponentStyle(20.0f, 860.0f, 180.0f, 32.0f);
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 14.0f;
  text_style.line_height = 18.0f;
  text_style.wrap = 0;
  const wy_component input =
      CreateComponent(scene, WY_TYPE_INPUT, parent, &input_style, &text_style);
  if (parent != 0 && input != 0) {
    WY_TEST_CHECK_EQ(wy_component_set_str(scene, input, WY_PROP_TEXT, "ime area", 8), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_i64(scene, input, WY_PROP_CARET, 8), WY_OK);
    WY_TEST_CHECK(wy_context_commit(scene, WY_COMMIT_FORCE) != 0);
    WY_TEST_CHECK_EQ(wy_component_invoke(scene, input, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK(wy_context_commit(scene, WY_COMMIT_FORCE) != 0);

    const wy_rect layout = ComponentRect(scene, input, WY_PROP_LAYOUT_RECT);
    const wy_rect ime = ComponentRect(scene, input, WY_PROP_IME_AREA);
    const wy_rect visual{layout.x, layout.y + kShiftY, layout.w, layout.h};
    WY_TEST_CHECK(ime.y >= visual.y - 0.5f && ime.y + ime.h <= visual.y + visual.h + 0.5f);
    WY_TEST_CHECK(ime.y < visual.y + visual.h);

    wy_scale_info scale = {};
    WY_TEST_CHECK_EQ(wy_context_get_scale_info(scene, &scale), WY_OK);
    const LONG expected_left =
        static_cast<LONG>(std::lround(ime.x * scale.render_scale + scale.content_offset_x));
    const LONG expected_top =
        static_cast<LONG>(std::lround(ime.y * scale.render_scale + scale.content_offset_y));
    const LONG expected_right = static_cast<LONG>(
        std::lround((ime.x + ime.w) * scale.render_scale + scale.content_offset_x));
    const LONG expected_bottom = static_cast<LONG>(
        std::lround((ime.y + ime.h) * scale.render_scale + scale.content_offset_y));
    HIMC himc = ImmGetContext(hwnd);
    WY_TEST_CHECK(himc != nullptr);
    if (himc != nullptr) {
      COMPOSITIONFORM composition = {};
      CANDIDATEFORM candidate = {};
      const bool have_composition = ImmGetCompositionWindow(himc, &composition) != FALSE;
      const bool have_candidate = ImmGetCandidateWindow(himc, 0, &candidate) != FALSE;
      ImmReleaseContext(hwnd, himc);
      WY_TEST_CHECK(have_composition);
      WY_TEST_CHECK(have_candidate);
      if (have_composition) {
        WY_TEST_CHECK_EQ(composition.dwStyle, CFS_RECT);
        WY_TEST_CHECK(std::labs(composition.rcArea.left - expected_left) <= 1);
        WY_TEST_CHECK(std::labs(composition.rcArea.top - expected_top) <= 1);
        WY_TEST_CHECK(std::labs(composition.rcArea.right - expected_right) <= 1);
        WY_TEST_CHECK(std::labs(composition.rcArea.bottom - expected_bottom) <= 1);
        WY_TEST_CHECK(composition.rcArea.top >= 0 &&
                      composition.rcArea.bottom <= scale.physical_height + 1);
      }
      if (have_candidate) {
        WY_TEST_CHECK(candidate.rcArea.top >= 0 &&
                      candidate.rcArea.bottom <= scale.physical_height + 1);
      }
    }
  }
  wy_window_destroy(window);
  wy_context_destroy(ctx);
}
#endif

int TestRealTwoWindows() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.headless = 0;
  config.allow_software_fallback = 1;
  wy_context* first = nullptr;
  WY_TEST_CHECK(wy_context_create_ex(&config, &first) == WY_OK && first != nullptr);
  if (first == nullptr) {
    std::printf("real two-window test skipped: context unavailable\n");
    return 77;
  }
  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = "wenyi window A";
  desc.width = 320;
  desc.height = 200;
  desc.hidden = 1;
  wy_window* window_a = nullptr;
  const wy_status create_a = wy_window_create(first, &desc, &window_a);
  if (create_a != WY_OK || window_a == nullptr) {
    std::printf("real two-window test skipped: window A unavailable (%s)\n",
                wy_context_last_error(first));
    wy_context_destroy(first);
    return 77;
  }

  desc.width = 240;
  desc.height = 160;
  desc.title = "wenyi window B";
  wy_window* window_b = nullptr;
  const wy_status create_b = wy_window_create(first, &desc, &window_b);
  if (create_b != WY_OK || window_b == nullptr) {
    std::printf("real two-window test skipped: window B unavailable\n");
    wy_window_destroy(window_a);
    wy_context_destroy(first);
    return 77;
  }
  wy_context* scene_a = wy_window_context(window_a);
  wy_context* scene_b = wy_window_context(window_b);
  WY_TEST_CHECK(scene_a == first);
  WY_TEST_CHECK(scene_b != first && scene_b != nullptr);
  wy_window_show(window_a, 1);
  wy_window_show(window_b, 1);
  SetRootColor(scene_a, wy_color{200, 20, 30, 255});
  SetRootColor(scene_b, wy_color{20, 140, 60, 255});
  WY_TEST_CHECK(wy_window_commit(window_a, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_window_commit(window_b, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_window_present(window_a) == WY_OK);
  WY_TEST_CHECK(wy_window_present(window_b) == WY_OK);
  WY_TEST_CHECK(wy_window_present(window_a) == WY_OK);
  wy_present_stats stats_a = {};
  wy_present_stats_init(&stats_a);
  WY_TEST_CHECK(wy_window_get_present_stats(window_a, &stats_a) == WY_OK);
  WY_TEST_CHECK(stats_a.present_frames >= 2 && stats_a.software_presents >= 2);
  wy_window_metrics metrics_a = {};
  wy_window_metrics metrics_b = {};
  WY_TEST_CHECK(wy_window_get_metrics(window_a, &metrics_a, sizeof(metrics_a)) == WY_OK);
  WY_TEST_CHECK(wy_window_get_metrics(window_b, &metrics_b, sizeof(metrics_b)) == WY_OK);
  WY_TEST_CHECK(metrics_a.pixel_width > 0 && metrics_b.pixel_width > 0);
  WY_TEST_CHECK(metrics_a.logical_width == 320 && metrics_b.logical_width == 240);
  WY_TEST_CHECK(wy_context_get_window_count(first) == 2);

  wy_window_destroy(window_a);
  WY_TEST_CHECK(wy_context_get_window_count(first) == 1);
  WY_TEST_CHECK(wy_window_present(window_b) == WY_OK);
  wy_present_stats stats_b = {};
  wy_present_stats_init(&stats_b);
  WY_TEST_CHECK(wy_window_get_present_stats(window_b, &stats_b) == WY_OK);
  WY_TEST_CHECK(stats_b.present_frames >= 2);
  wy_window_destroy(window_b);
  WY_TEST_CHECK(wy_context_get_window_count(first) == 0);
  WY_TEST_CHECK(wy_context_should_quit(first) == 1);
  wy_context_destroy(first);
  std::printf("real two-window software present ok: A %dx%d, B %dx%d\n", metrics_a.pixel_width,
              metrics_a.pixel_height, metrics_b.pixel_width, metrics_b.pixel_height);
  return 0;
}

int TestRealTwoGpuWindows() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 240;
  config.height = 160;
  config.renderer = WY_RENDERER_GPU;
  config.headless = 0;
  config.allow_software_fallback = 0;
  wy_context* first = nullptr;
  if (wy_context_create_ex(&config, &first) != WY_OK || first == nullptr) {
    std::printf("real two-window GPU section skipped: GPU unavailable\n");
    return 0;
  }
  wy_info info = {};
  if (wy_context_get_info(first, &info, sizeof(info)) != WY_OK ||
      info.renderer != WY_RENDERER_GPU) {
    wy_context_destroy(first);
    std::printf("real two-window GPU section skipped: software selected\n");
    return 0;
  }
  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = "wenyi GPU window A";
  desc.width = 240;
  desc.height = 160;
  desc.hidden = 1;
  wy_window* window_a = nullptr;
  if (wy_window_create(first, &desc, &window_a) != WY_OK || window_a == nullptr) {
    wy_context_destroy(first);
    std::printf("real two-window GPU section skipped: window unavailable\n");
    return 0;
  }
  desc.width = 200;
  desc.height = 140;
  desc.title = "wenyi GPU window B";
  wy_window* window_b = nullptr;
  if (wy_window_create(first, &desc, &window_b) != WY_OK || window_b == nullptr) {
    wy_window_destroy(window_a);
    wy_context_destroy(first);
    std::printf("real two-window GPU section skipped: second window unavailable\n");
    return 0;
  }
  wy_context* scene_a = wy_window_context(window_a);
  wy_context* scene_b = wy_window_context(window_b);
  wy_window_show(window_a, 1);
  wy_window_show(window_b, 1);
  SetRootColor(scene_a, wy_color{180, 40, 20, 255});
  SetRootColor(scene_b, wy_color{20, 40, 180, 255});
  WY_TEST_CHECK(wy_window_commit(window_a, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_window_commit(window_b, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_window_present(window_a) == WY_OK);
  WY_TEST_CHECK(wy_window_present(window_b) == WY_OK);
  WY_TEST_CHECK(wy_window_present(window_a) == WY_OK);
  wy_present_stats stats = {};
  wy_present_stats_init(&stats);
  WY_TEST_CHECK(wy_window_get_present_stats(window_a, &stats) == WY_OK);
  WY_TEST_CHECK(stats.present_frames >= 2);
  WY_TEST_CHECK(stats.present_readbacks == 0 && stats.present_downloads == 0);

  // A live resize must reflow, commit and present through the GPU swapchain.
  // Windows delivers the native resize synchronously; other window systems may
  // apply it asynchronously, so pump until the native size is reported.
  wy_scale_info gpu_scale_before = {};
  WY_TEST_CHECK(wy_context_get_scale_info(scene_a, &gpu_scale_before) == WY_OK);
  wy_frame_stats gpu_frames_before = {};
  WY_TEST_CHECK(wy_context_get_frame_stats(scene_a, &gpu_frames_before) == WY_OK);
  wy_present_stats gpu_presents_before = {};
  WY_TEST_CHECK(wy_context_get_present_stats(scene_a, &gpu_presents_before) == WY_OK);
  WY_TEST_CHECK(wy_window_resize(window_a, 320, 220) == WY_OK);
  wy_scale_info gpu_scale_after = {};
  const auto resize_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  for (;;) {
    WY_TEST_CHECK(wy_context_get_scale_info(scene_a, &gpu_scale_after) == WY_OK);
    if ((gpu_scale_after.layout_width == 320 && gpu_scale_after.layout_height == 220) ||
        std::chrono::steady_clock::now() >= resize_deadline) {
      break;
    }
    wy_window_event event = {};
    WY_TEST_CHECK(wy_window_poll_event(window_a, &event) == WY_OK);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  WY_TEST_CHECK(gpu_scale_after.layout_width == 320 && gpu_scale_after.layout_height == 220);
  WY_TEST_CHECK(gpu_scale_after.layout_passes > gpu_scale_before.layout_passes);
  wy_frame_stats gpu_frames_after = {};
  WY_TEST_CHECK(wy_context_get_frame_stats(scene_a, &gpu_frames_after) == WY_OK);
  WY_TEST_CHECK(gpu_frames_after.frame_index > gpu_frames_before.frame_index);
  wy_present_stats gpu_presents_after = {};
  WY_TEST_CHECK(wy_context_get_present_stats(scene_a, &gpu_presents_after) == WY_OK);
  WY_TEST_CHECK(gpu_presents_after.present_frames > gpu_presents_before.present_frames);
  WY_TEST_CHECK(gpu_presents_after.present_readbacks == 0 &&
                gpu_presents_after.present_downloads == 0);
  wy_window_destroy(window_a);
  WY_TEST_CHECK(wy_window_present(window_b) == WY_OK);
  wy_window_destroy(window_b);
  WY_TEST_CHECK(wy_context_get_window_count(first) == 0);
  wy_context_destroy(first);
  std::printf("real two-window GPU present ok\n");
  return 0;
}

void TestFakeScaleWindowContract() {
  // The earlier contract tests have destroyed their windows. Reset the fake
  // adapter slots so this focused scale test starts from a clean state.
  g_next_window = 0;
  for (FakeWindowState& state : g_windows) {
    state = FakeWindowState{};
  }
  g_events.clear();
  g_set_area_calls = 0;
  g_last_area = {};
  g_last_cursor = 0;

  wy_config config = {};
  wy_config_init(&config);
  config.width = 40;
  config.height = 30;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.platform_id = "window-test-platform";
  config.backend_id = "software";
  config.font_dir = WY_TEST_FONT_DIR;
  wy_context* ctx = nullptr;
  WY_TEST_CHECK(wy_context_create_ex(&config, &ctx) == WY_OK && ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = "fake scale";
  desc.width = 40;
  desc.height = 30;
  desc.hidden = 1;
  wy_window* window = nullptr;
  WY_TEST_CHECK(wy_window_create(ctx, &desc, &window) == WY_OK && window != nullptr);
  if (window == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK(wy_window_show(window, 1) == WY_OK);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_scale_info scale = {};
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &scale) == WY_OK);
  WY_TEST_CHECK(scale.layout_width == 40 && scale.layout_height == 30);
  WY_TEST_CHECK(scale.physical_width == 80 && scale.physical_height == 60);
  WY_TEST_CHECK(std::fabs(scale.device_scale - 2.0f) < 1e-5f);
  WY_TEST_CHECK(scale.layout_passes == 1);
  const uint64_t baseline_passes = scale.layout_passes;
  uint64_t expected_skips = scale.layout_skips;

  const float dpi_values[] = {1.0f, 1.5f, 2.0f};
  for (float dpi : dpi_values) {
    g_windows[0].scale = dpi;
    g_windows[0].logical_width = 40;
    g_windows[0].logical_height = 30;
    g_windows[0].pixel_width = static_cast<int32_t>(std::lround(40.0f * dpi));
    g_windows[0].pixel_height = static_cast<int32_t>(std::lround(30.0f * dpi));
    PushEvent(1, WY_PLATFORM_EVENT_DPI_CHANGED, 1.0 + static_cast<double>(dpi));
    wy_window_event event = {};
    WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK &&
                  event.type == WY_WINDOW_EVENT_DPI_CHANGED);
    WY_TEST_CHECK(std::fabs(event.scale - dpi) < 1e-5f);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    WY_TEST_CHECK(wy_context_get_scale_info(ctx, &scale) == WY_OK);
    WY_TEST_CHECK(scale.layout_width == 40 && scale.layout_height == 30);
    WY_TEST_CHECK(scale.physical_width == g_windows[0].pixel_width);
    WY_TEST_CHECK(std::fabs(scale.device_scale - dpi) < 1e-5f);
    WY_TEST_CHECK(scale.layout_passes == baseline_passes);
    ++expected_skips;
    WY_TEST_CHECK(scale.layout_skips == expected_skips);
    wy_window_metrics metrics = {};
    WY_TEST_CHECK(wy_window_get_metrics(window, &metrics, sizeof(metrics)) == WY_OK);
    WY_TEST_CHECK(std::fabs(metrics.display_scale - dpi) < 1e-5f);
    WY_TEST_CHECK(std::fabs(metrics.scale - dpi) < 1e-5f);
  }

  // Page zoom reflows the layout viewport inside the unchanged physical target.
  const uint64_t passes_before_page = scale.layout_passes;
  WY_TEST_CHECK(wy_window_set_page_zoom(window, 2.0f) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &scale) == WY_OK);
  WY_TEST_CHECK(scale.layout_width == 20 && scale.layout_height == 15);
  WY_TEST_CHECK(scale.physical_width == 80 && scale.physical_height == 60);
  WY_TEST_CHECK(scale.layout_passes == passes_before_page + 1);
  WY_TEST_CHECK(std::fabs(scale.page_zoom - 2.0f) < 1e-5f);
  WY_TEST_CHECK(std::fabs(scale.render_scale - 4.0f) < 1e-5f);

  // IME geometry, caret and input mapping all use the combined scale. The fake
  // adapter reports logical window units (not WY_PLATFORM_CAPABILITY_PIXEL_
  // COORDINATES), so the core applies the logical/pixel window ratio after the
  // scene transform; the Windows adapter exercises the physical-pixel branch.
  WY_TEST_CHECK(wy_context_set_ime_area(ctx, wy_rect{4.0f, 6.0f, 2.0f, 20.0f}, 3.0f) == WY_OK);
  WY_TEST_CHECK(std::fabs(g_last_area.x - 8.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(g_last_area.y - 12.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(g_last_area.w - 4.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(g_last_area.h - 40.0f) < 1e-4f);
  WY_TEST_CHECK(g_last_cursor == 6);

  EventLog input_log;
  WY_TEST_CHECK(wy_node_on_event(ctx, wy_context_root(ctx), kInputEventMask, &RecordInputEvent,
                                 &input_log) == WY_OK);
  FakeEvent& move = PushEvent(1, WY_PLATFORM_EVENT_POINTER_MOVE, 3.0);
  move.x = 8.0f;
  move.y = 12.0f;
  move.pointer_type = WY_POINTER_TYPE_MOUSE;
  wy_window_event event = {};
  WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK);
  WY_TEST_CHECK(std::fabs(input_log.last_x - 4.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(input_log.last_y - 6.0f) < 1e-4f);

  // Pinch is transform-only: layout and hit-test coordinates do not change, but
  // paint, IME and input mapping use device x page x pinch.
  const uint64_t passes_before_pinch = scale.layout_passes;
  const uint64_t skips_before_pinch = scale.layout_skips;
  WY_TEST_CHECK(wy_window_set_pinch_zoom(window, 1.5f) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &scale) == WY_OK);
  WY_TEST_CHECK(scale.layout_width == 20 && scale.layout_height == 15);
  WY_TEST_CHECK(scale.layout_passes == passes_before_pinch);
  WY_TEST_CHECK(scale.layout_skips == skips_before_pinch + 1);
  WY_TEST_CHECK(std::fabs(scale.render_scale - 6.0f) < 1e-5f);
  WY_TEST_CHECK(wy_context_set_ime_area(ctx, wy_rect{4.0f, 6.0f, 2.0f, 20.0f}, 3.0f) == WY_OK);
  WY_TEST_CHECK(std::fabs(g_last_area.x - 12.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(g_last_area.y - 18.0f) < 1e-4f);
  WY_TEST_CHECK(g_last_cursor == 9);
  FakeEvent& pinched_move = PushEvent(1, WY_PLATFORM_EVENT_POINTER_MOVE, 3.1);
  pinched_move.x = 15.0f;
  pinched_move.y = 15.0f;
  pinched_move.pointer_type = WY_POINTER_TYPE_MOUSE;
  WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK);
  WY_TEST_CHECK(std::fabs(input_log.last_x - 5.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(input_log.last_y - 5.0f) < 1e-4f);

  WY_TEST_CHECK(wy_window_set_page_zoom(window, 0.0f) == WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(wy_window_set_pinch_zoom(window, 9.0f) == WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(wy_window_set_page_zoom(window, 1.0f) == WY_OK);
  WY_TEST_CHECK(wy_window_set_pinch_zoom(window, 1.0f) == WY_OK);

  wy_window_destroy(window);
  wy_context_destroy(ctx);
}

}  // namespace

void TestComponentImeAreaPropagation() {
  g_next_window = 0;
  for (FakeWindowState& state : g_windows) {
    state = FakeWindowState{};
  }
  g_events.clear();
  g_next_window_display = 0;
  g_start_text_calls = 0;
  g_stop_text_calls = 0;
  g_set_area_calls = 0;
  g_last_input_scope = -1;
  g_last_input_flags = 0;
  g_last_area = {};
  g_last_cursor = 0;

  wy_config config = {};
  wy_config_init(&config);
  config.width = 400;
  config.height = 300;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.platform_id = "window-test-platform";
  config.backend_id = "software";
  config.font_dir = WY_TEST_FONT_DIR;
  wy_context* ctx = nullptr;
  WY_TEST_CHECK(wy_context_create_ex(&config, &ctx) == WY_OK && ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = "component ime";
  desc.width = 400;
  desc.height = 300;
  desc.hidden = 1;
  wy_window* window = nullptr;
  WY_TEST_CHECK(wy_window_create(ctx, &desc, &window) == WY_OK && window != nullptr);
  if (window == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK(wy_window_show(window, 1) == WY_OK);
  WY_TEST_CHECK(wy_window_context(window) == ctx);

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 14.0f;
  text_style.line_height = 18.0f;
  text_style.wrap = 0;
  wy_text_style area_text_style = text_style;
  area_text_style.wrap = 1;

  wy_style input_style = AbsoluteComponentStyle(20.0f, 20.0f, 140.0f, 30.0f);
  const wy_component input =
      CreateComponent(ctx, WY_TYPE_INPUT, wy_context_root(ctx), &input_style, &text_style);
  WY_TEST_CHECK(input != 0);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, "hello", 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_CARET, 5), WY_OK);

  wy_style second_style = AbsoluteComponentStyle(20.0f, 70.0f, 140.0f, 30.0f);
  wy_text_style second_text_style = text_style;
  second_text_style.size = 22.0f;
  second_text_style.line_height = 26.0f;
  const wy_component second =
      CreateComponent(ctx, WY_TYPE_INPUT, wy_context_root(ctx), &second_style, &second_text_style);
  WY_TEST_CHECK(second != 0);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, second, WY_PROP_TEXT, "two", 3), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, second, WY_PROP_CARET, 3), WY_OK);

  wy_style area_style = AbsoluteComponentStyle(20.0f, 130.0f, 160.0f, 70.0f);
  const wy_component area =
      CreateComponent(ctx, WY_TYPE_TEXT_AREA, wy_context_root(ctx), &area_style, &area_text_style);
  WY_TEST_CHECK(area != 0);
  std::string long_area_text;
  for (int line = 0; line < 20; ++line) {
    if (!long_area_text.empty()) {
      long_area_text.push_back('\n');
    }
    long_area_text += "Line " + std::to_string(line);
  }
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, long_area_text.data(),
                                        static_cast<uint32_t>(long_area_text.size())),
                   WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_set_i64(ctx, area, WY_PROP_CARET, static_cast<int64_t>(long_area_text.size())),
      WY_OK);

  wy_style scroll_style = AbsoluteComponentStyle(220.0f, 20.0f, 160.0f, 100.0f);
  const wy_component scroll =
      CreateComponent(ctx, WY_TYPE_SCROLL_AREA, wy_context_root(ctx), &scroll_style);
  WY_TEST_CHECK(scroll != 0);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, scroll, WY_PROP_MAX_OFFSET, 80.0), WY_OK);
  wy_style scroll_input_style = AbsoluteComponentStyle(0.0f, 120.0f, 120.0f, 30.0f);
  const wy_component scroll_input =
      CreateComponent(ctx, WY_TYPE_INPUT, scroll, &scroll_input_style, &text_style);
  WY_TEST_CHECK(scroll_input != 0);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, scroll_input, WY_PROP_TEXT, "scroll", 6), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scroll_input, WY_PROP_CARET, 6), WY_OK);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(g_start_text_calls, 0);
  WY_TEST_CHECK_EQ(g_set_area_calls, 0);

  // Focus starts platform text input and applies a fresh component metric
  // before the first platform placement.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(g_start_text_calls, 1);
  WY_TEST_CHECK_EQ(g_set_area_calls, 1);
  WY_TEST_CHECK_EQ(g_last_input_scope, WY_INPUT_SCOPE_TEXT);
  WY_TEST_CHECK_EQ(g_last_input_flags, 0u);
  CheckPlatformImeMatches(ctx, window, input);
  wy_rect ime = ComponentRect(ctx, input, WY_PROP_IME_AREA);
  wy_rect layout = ComponentRect(ctx, input, WY_PROP_LAYOUT_RECT);
  WY_TEST_CHECK(ime.w > 0.0f && ime.h > 0.0f);
  WY_TEST_CHECK(ime.x >= layout.x - 0.5f && ime.x + ime.w <= layout.x + layout.w + 0.5f);
  WY_TEST_CHECK(ime.y >= layout.y - 0.5f && ime.y + ime.h <= layout.y + layout.h + 0.5f);

  // A commit with unchanged geometry refreshes retained metrics without
  // issuing a duplicate platform area call.
  const int calls_after_focus = g_set_area_calls;
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(g_set_area_calls, calls_after_focus);
  CheckPlatformImeMatches(ctx, window, input);

  // Moving the caret updates the platform cursor/area immediately.
  const int cursor_before_caret = g_last_cursor;
  const int calls_before_caret = g_set_area_calls;
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_CARET, 2), WY_OK);
  WY_TEST_CHECK_EQ(g_set_area_calls, calls_before_caret + 1);
  CheckPlatformImeMatches(ctx, window, input);
  WY_TEST_CHECK(g_last_cursor != cursor_before_caret);

  // Long text and a trailing caret exercise internal horizontal scrolling and
  // keep the reported IME geometry inside the field viewport after commit.
  const std::string long_input_text(80, 'W');
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, long_input_text.data(),
                                        static_cast<uint32_t>(long_input_text.size())),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_CARET, 80), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  CheckPlatformImeMatches(ctx, window, input);
  ime = ComponentRect(ctx, input, WY_PROP_IME_AREA);
  layout = ComponentRect(ctx, input, WY_PROP_LAYOUT_RECT);
  WY_TEST_CHECK(ime.x >= layout.x - 0.5f && ime.x + ime.w <= layout.x + layout.w + 0.5f);

  // Composition and committed text update the caret area.
  WY_TEST_CHECK_EQ(wy_context_inject_text_editing(ctx, "ni", 2, 2, 2, 0, 2), WY_OK);
  const int calls_before_type = g_set_area_calls;
  WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, "X", 1), WY_OK);
  WY_TEST_CHECK(g_set_area_calls > calls_before_type);
  CheckPlatformImeMatches(ctx, window, input);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  CheckPlatformImeMatches(ctx, window, input);

  // TextArea internal wheel scrolling moves the IME area with the caret line.
  const int stop_before_area = g_stop_text_calls;
  const int start_before_area = g_start_text_calls;
  const int calls_before_area = g_set_area_calls;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(g_stop_text_calls, stop_before_area + 1);
  WY_TEST_CHECK_EQ(g_start_text_calls, start_before_area + 1);
  WY_TEST_CHECK(g_set_area_calls > calls_before_area);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  CheckPlatformImeMatches(ctx, window, area);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, area, WY_PROP_CARET, 0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect area_layout = ComponentRect(ctx, area, WY_PROP_LAYOUT_RECT);
  const wy_rect area_before_wheel = ComponentRect(ctx, area, WY_PROP_IME_AREA);
  const int calls_before_wheel = g_set_area_calls;
  WY_TEST_CHECK_EQ(
      wy_context_inject_wheel(ctx, area_layout.x + 10.0f, area_layout.y + 10.0f, 0.0f, 30.0f, 0),
      WY_OK);
  WY_TEST_CHECK_EQ(g_set_area_calls, calls_before_wheel + 1);
  CheckPlatformImeMatches(ctx, window, area);
  const wy_rect area_after_wheel = ComponentRect(ctx, area, WY_PROP_IME_AREA);
  WY_TEST_CHECK(area_after_wheel.y < area_before_wheel.y - 1.0f);

  // Scrolling an enclosing ScrollArea translates the focused input's IME area
  // immediately, then layout/commit preserves the same placement.
  const int stop_before_scroll = g_stop_text_calls;
  const int start_before_scroll = g_start_text_calls;
  const int calls_before_scroll_focus = g_set_area_calls;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scroll_input, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(g_stop_text_calls, stop_before_scroll + 1);
  WY_TEST_CHECK_EQ(g_start_text_calls, start_before_scroll + 1);
  WY_TEST_CHECK(g_set_area_calls > calls_before_scroll_focus);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  CheckPlatformImeMatches(ctx, window, scroll_input);
  const wy_rect scroll_ime_before = ComponentRect(ctx, scroll_input, WY_PROP_IME_AREA);
  const int calls_before_scroll = g_set_area_calls;
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, scroll, WY_PROP_OFFSET, 40.0), WY_OK);
  WY_TEST_CHECK_EQ(g_set_area_calls, calls_before_scroll + 1);
  CheckPlatformImeMatches(ctx, window, scroll_input);
  const wy_rect scroll_ime_after = ComponentRect(ctx, scroll_input, WY_PROP_IME_AREA);
  WY_TEST_CHECK(NearValue(scroll_ime_before.y - scroll_ime_after.y, 40.0f, 0.5f));
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  CheckPlatformImeMatches(ctx, window, scroll_input);

  // Blur stops platform text input and clears the component-owned IME cache so
  // later transform changes do not keep publishing a stale area.
  const int stop_before_blur = g_stop_text_calls;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scroll_input, WY_ACTION_BLUR, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(g_stop_text_calls, stop_before_blur + 1);
  const int calls_after_blur = g_set_area_calls;
  g_windows[0].scale = 1.0f;
  g_windows[0].pixel_width = g_windows[0].logical_width;
  g_windows[0].pixel_height = g_windows[0].logical_height;
  PushEvent(1, WY_PLATFORM_EVENT_DPI_CHANGED, 2.0);
  wy_window_event event = {};
  WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK &&
                event.type == WY_WINDOW_EVENT_DPI_CHANGED);
  WY_TEST_CHECK_EQ(g_set_area_calls, calls_after_blur);

  // Switching focus between two inputs stops the old field, starts the new one
  // and publishes the new field's geometry in one placement call.
  const int start_before_first = g_start_text_calls;
  const int calls_before_first = g_set_area_calls;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(g_start_text_calls, start_before_first + 1);
  WY_TEST_CHECK_EQ(g_set_area_calls, calls_before_first + 1);
  CheckPlatformImeMatches(ctx, window, input);
  const wy_rect first_ime = ComponentRect(ctx, input, WY_PROP_IME_AREA);
  const int stop_before_switch = g_stop_text_calls;
  const int start_before_switch = g_start_text_calls;
  const int calls_before_switch = g_set_area_calls;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, second, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(g_stop_text_calls, stop_before_switch + 1);
  WY_TEST_CHECK_EQ(g_start_text_calls, start_before_switch + 1);
  WY_TEST_CHECK_EQ(g_set_area_calls, calls_before_switch + 1);
  CheckPlatformImeMatches(ctx, window, second);
  const wy_rect second_ime = ComponentRect(ctx, second, WY_PROP_IME_AREA);
  WY_TEST_CHECK(!NearRect(first_ime, second_ime));

  // Changing the focused input's text size reflows and republishes its IME
  // placement so the native font/area stay in sync with the painted text.
  const int calls_before_text_style = g_set_area_calls;
  wy_text_style resized_style = second_text_style;
  resized_style.size = 18.0f;
  resized_style.line_height = 22.0f;
  WY_TEST_CHECK_EQ(wy_component_set_text_style(ctx, second, &resized_style), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(g_set_area_calls > calls_before_text_style);
  CheckPlatformImeMatches(ctx, window, second);

  // Pinch zoom and mixed DPI/letterbox metrics remap the cached component area.
  const int calls_before_pinch = g_set_area_calls;
  WY_TEST_CHECK_EQ(wy_window_set_pinch_zoom(window, 1.5f), WY_OK);
  WY_TEST_CHECK(g_set_area_calls > calls_before_pinch);
  CheckPlatformImeMatches(ctx, window, second);
  WY_TEST_CHECK_EQ(wy_window_set_pinch_zoom(window, 1.0f), WY_OK);
  CheckPlatformImeMatches(ctx, window, second);
  g_windows[0].scale = 1.25f;
  g_windows[0].logical_width = 400;
  g_windows[0].logical_height = 300;
  g_windows[0].pixel_width = 500;
  g_windows[0].pixel_height = 450;
  const int calls_before_dpi = g_set_area_calls;
  PushEvent(1, WY_PLATFORM_EVENT_DPI_CHANGED, 3.0);
  WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK &&
                event.type == WY_WINDOW_EVENT_DPI_CHANGED);
  WY_TEST_CHECK(g_set_area_calls > calls_before_dpi);
  CheckPlatformImeMatches(ctx, window, second);

  // Page zoom reflows the scene and the post-layout sync keeps the platform
  // placement aligned with the newly laid-out input.
  const int calls_before_page_zoom = g_set_area_calls;
  WY_TEST_CHECK_EQ(wy_window_set_page_zoom(window, 2.0f), WY_OK);
  WY_TEST_CHECK(g_set_area_calls > calls_before_page_zoom);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  CheckPlatformImeMatches(ctx, window, second);
  WY_TEST_CHECK_EQ(wy_window_set_page_zoom(window, 1.0f), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  CheckPlatformImeMatches(ctx, window, second);

  // OS focus loss stops text input; focus gain restarts it with a fresh area.
  const int stop_before_focus_lost = g_stop_text_calls;
  PushEvent(1, WY_PLATFORM_EVENT_WINDOW_FOCUS_LOST, 4.0);
  WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK &&
                event.type == WY_WINDOW_EVENT_FOCUS_LOST);
  WY_TEST_CHECK_EQ(g_stop_text_calls, stop_before_focus_lost + 1);
  const int start_before_focus_gained = g_start_text_calls;
  PushEvent(1, WY_PLATFORM_EVENT_WINDOW_FOCUS_GAINED, 4.1);
  WY_TEST_CHECK(wy_window_poll_event(window, &event) == WY_OK &&
                event.type == WY_WINDOW_EVENT_FOCUS_GAINED);
  WY_TEST_CHECK_EQ(g_start_text_calls, start_before_focus_gained + 1);
  CheckPlatformImeMatches(ctx, window, second);

  wy_window_destroy(window);
  wy_context_destroy(ctx);
  g_next_window = 0;
  for (FakeWindowState& state : g_windows) {
    state = FakeWindowState{};
  }
  g_events.clear();
  g_start_text_calls = 0;
  g_stop_text_calls = 0;
  g_set_area_calls = 0;
  g_last_area = {};
  g_last_cursor = 0;
}

void TestHeadlessThemeUnsupported() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 16;
  config.height = 16;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = nullptr;
  WY_TEST_CHECK(wy_context_create_ex(&config, &ctx) == WY_OK && ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_system_theme theme = {};
  wy_system_theme_init(&theme);
  WY_TEST_CHECK(wy_context_get_system_theme(ctx, &theme) == WY_ERR_UNSUPPORTED);
  WY_TEST_CHECK(theme.color_scheme == WY_COLOR_SCHEME_UNKNOWN);
  wy_buffer* report = nullptr;
  WY_TEST_CHECK(wy_context_dump_font_provider(ctx, &report) == WY_OK && report != nullptr);
  if (report != nullptr) {
    wy_buffer_release(report);
  }
  wy_context_destroy(ctx);
}

int main(int argc, char** argv) {
  const bool fake_only = argc > 1 && std::strcmp(argv[1], "--fake-only") == 0;
  TestHeadlessThemeUnsupported();
  TestFakeWindowContract();
  if (wenyi_test::Failures() != 0) {
    return 1;
  }
  TestWindowBackdropContract();
  if (wenyi_test::Failures() != 0) {
    return 1;
  }
  TestWindowBackdropTransitionsAndLegacyDescriptors();
  if (wenyi_test::Failures() != 0) {
    return 1;
  }
  TestComponentImeAreaPropagation();
  if (wenyi_test::Failures() != 0 || fake_only) {
    return wenyi_test::Failures() == 0 ? 0 : 1;
  }
  TestFakeInputContract();
  if (wenyi_test::Failures() != 0) {
    return 1;
  }
  TestFakeScaleWindowContract();
  if (wenyi_test::Failures() != 0) {
    return 1;
  }
#if defined(_WIN32)
  TestRealImeFontSync();
  if (wenyi_test::Failures() != 0) {
    return 1;
  }
  TestRealImeAreaFollowsTransform();
  if (wenyi_test::Failures() != 0) {
    return 1;
  }
#endif
  const int real_status = TestRealTwoWindows();
  if (real_status == 77) {
    return 77;
  }
  if (real_status != 0) {
    return real_status;
  }
  TestRealTwoGpuWindows();
  return wenyi_test::Failures() == 0 ? 0 : 1;
}
