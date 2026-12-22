// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Deterministic app-level multi-window contract. One application context owns
// several windows with independent scene roots, layout/DPI/IME/focus state and
// presentation surfaces while every window shares the same fake device, fonts,
// theme and event route.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi.hpp"
#include "wenyi/wenyi_3d.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"
#include "wenyi/wenyi_platform.h"

namespace {

constexpr int kMaxWindows = 6;

struct FakeWindow {
  bool active = false;
  int32_t logical_width = 0;
  int32_t logical_height = 0;
  int32_t pixel_width = 0;
  int32_t pixel_height = 0;
  float scale = 1.0f;
  int display_index = 0;
  bool minimized = false;
  bool visible = false;
  bool fullscreen = false;
  bool focused = false;
  bool custom_chrome = false;
  wy_platform_window* parent = nullptr;
  bool modal = false;
  wy_window_chrome_metrics chrome = {};
  int presents = 0;
  int first_pixel = -1;
  int last_width = 0;
  int last_height = 0;
};

struct FakeEvent {
  int window_index = 0;  // 1-based, matching the fake window token order
  int32_t type = 0;
  double timestamp = 0.0;
  int32_t width = 0;
  int32_t height = 0;
  float x = 0.0f;
  float y = 0.0f;
  int32_t button = 0;
  int32_t key = 0;
  int32_t pointer_id = 0;
  uint32_t modifiers = 0;
};

alignas(8) unsigned char g_tokens[kMaxWindows][8] = {};
FakeWindow g_windows[kMaxWindows];
std::deque<FakeEvent> g_events;
int g_window_high_water = 0;
int g_title_calls = 0;
int g_minimize_calls = 0;
int g_maximize_calls = 0;
int g_restore_calls = 0;
int g_begin_drag_calls = 0;
int g_system_menu_calls = 0;
int g_parent_calls = 0;
int g_modal_calls = 0;
int g_focus_calls = 0;
int g_raise_calls = 0;
int g_destroy_calls = 0;
int g_present_calls = 0;
int g_start_text_calls = 0;
int g_stop_text_calls = 0;
int g_ime_area_calls = 0;
wy_rect g_last_ime_area = {};
int32_t g_last_ime_cursor = 0;
int32_t g_last_ime_window = -1;
int32_t g_last_focus_window = -1;
int32_t g_last_modal_window = -1;
int32_t g_last_modal_value = -1;

wy_platform_window* Token(int index) {
  return reinterpret_cast<wy_platform_window*>(g_tokens[index]);
}

int IndexOf(wy_platform_window* window) {
  for (int index = 0; index < kMaxWindows; ++index) {
    if (window == Token(index)) {
      return index;
    }
  }
  return -1;
}

FakeWindow* Find(wy_platform_window* window) {
  const int index = IndexOf(window);
  return index >= 0 ? &g_windows[index] : nullptr;
}

extern "C" {

void* FakeCreate(const wy_platform_config* config) {
  (void)config;
  return g_windows;
}

void FakeDestroy(void* handle) { (void)handle; }

int FakeCreateWindow(void* handle, const wy_platform_window_desc* desc, wy_platform_window** out) {
  (void)handle;
  if (desc == nullptr || out == nullptr) {
    return 1;
  }
  int index = -1;
  for (int candidate = 0; candidate < kMaxWindows; ++candidate) {
    if (!g_windows[candidate].active) {
      index = candidate;
      break;
    }
  }
  if (index < 0) {
    return 1;
  }
  g_window_high_water = std::max(g_window_high_water, index + 1);
  FakeWindow& state = g_windows[index];
  state = FakeWindow{};
  state.active = true;
  state.logical_width = desc->width;
  state.logical_height = desc->height;
  state.scale = 1.0f;
  state.pixel_width = desc->width;
  state.pixel_height = desc->height;
  state.visible = desc->hidden == 0;
  state.fullscreen = desc->fullscreen != 0;
  state.custom_chrome = desc->custom_chrome != 0;
  state.parent = desc->parent;
  state.modal = desc->modal != 0;
  *out = Token(index);
  return 0;
}

void FakeDestroyWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  FakeWindow* state = Find(window);
  if (state != nullptr) {
    ++g_destroy_calls;
    *state = FakeWindow{};
  }
}

void FakeSetTitle(void* handle, wy_platform_window* window, const char* title) {
  (void)handle;
  (void)window;
  (void)title;
  ++g_title_calls;
}

void FakeShowWindow(void* handle, wy_platform_window* window, int show) {
  (void)handle;
  FakeWindow* state = Find(window);
  if (state != nullptr) {
    state->visible = show != 0;
  }
}

void FakeMinimizeWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  FakeWindow* state = Find(window);
  if (state != nullptr) {
    ++g_minimize_calls;
    state->minimized = true;
  }
}

void FakeRestoreWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  FakeWindow* state = Find(window);
  if (state != nullptr) {
    ++g_restore_calls;
    state->minimized = false;
  }
}

void FakeMaximizeWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  FakeWindow* state = Find(window);
  if (state != nullptr) {
    ++g_maximize_calls;
    state->logical_width = std::max(1, state->logical_width);
  }
}

int FakeWindowMinimized(void* handle, wy_platform_window* window) {
  (void)handle;
  FakeWindow* state = Find(window);
  return state != nullptr && state->minimized ? 1 : 0;
}

int FakeWindowFocused(void* handle, wy_platform_window* window) {
  (void)handle;
  FakeWindow* state = Find(window);
  return state != nullptr && state->focused ? 1 : 0;
}

void FakeSetFullscreen(void* handle, wy_platform_window* window, int fullscreen) {
  (void)handle;
  FakeWindow* state = Find(window);
  if (state != nullptr) {
    state->fullscreen = fullscreen != 0;
  }
}

void FakeResizeWindow(void* handle, wy_platform_window* window, int32_t width, int32_t height) {
  (void)handle;
  FakeWindow* state = Find(window);
  if (state != nullptr) {
    state->logical_width = width;
    state->logical_height = height;
    state->pixel_width = static_cast<int32_t>(std::lround(width * state->scale));
    state->pixel_height = static_cast<int32_t>(std::lround(height * state->scale));
  }
}

int FakeCreateSurface(void* handle, wy_platform_window* window, wy_native_surface* out) {
  (void)handle;
  if (out == nullptr) {
    return 1;
  }
  FakeWindow* state = Find(window);
  if (state == nullptr) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->window = window;
  out->display = nullptr;
  out->width = state->pixel_width;
  out->height = state->pixel_height;
  out->scale = state->scale;
  out->present_mode = WY_PRESENT_MODE_DEFAULT;
  return 0;
}

void FakeDestroySurface(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
}

uint32_t FakeWindowCount(void* handle) {
  (void)handle;
  uint32_t count = 0;
  for (const FakeWindow& window : g_windows) {
    if (window.active) {
      ++count;
    }
  }
  return count;
}

wy_platform_window* FakeWindowAt(void* handle, uint32_t index) {
  (void)handle;
  uint32_t current = 0;
  for (int slot = 0; slot < kMaxWindows; ++slot) {
    if (!g_windows[slot].active) {
      continue;
    }
    if (current == index) {
      return Token(slot);
    }
    ++current;
  }
  return nullptr;
}

uint32_t FakeDisplayCount(void* handle) {
  (void)handle;
  return 1;
}

int FakeDisplayInfo(void* handle, uint32_t index, wy_platform_display_info* out) {
  (void)handle;
  if (index != 0 || out == nullptr) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->display = reinterpret_cast<wy_platform_display*>(g_tokens[0]);
  out->bounds = wy_rect{0.0f, 0.0f, 1920.0f, 1080.0f};
  out->work_area = wy_rect{0.0f, 0.0f, 1920.0f, 1040.0f};
  out->scale = 1.0f;
  out->primary = 1;
  return 0;
}

int FakeWindowDisplay(void* handle, wy_platform_window* window, wy_platform_display_info* out) {
  (void)window;
  return FakeDisplayInfo(handle, 0, out);
}

int FakeWindowDpi(void* handle, wy_platform_window* window, wy_platform_dpi* out) {
  (void)handle;
  FakeWindow* state = Find(window);
  if (state == nullptr || out == nullptr) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->scale = state->scale;
  out->pixel_width = state->pixel_width;
  out->pixel_height = state->pixel_height;
  out->logical_width = state->logical_width;
  out->logical_height = state->logical_height;
  return 0;
}

int FakePollEvent(void* handle, wy_platform_window* window, wy_platform_event* out) {
  (void)handle;
  if (out == nullptr) {
    return 0;
  }
  const int index = IndexOf(window);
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
    out->button = it->button;
    out->key = it->key;
    out->pointer_id = it->pointer_id;
    out->modifiers = it->modifiers;
    g_events.erase(it);
    return 1;
  }
  return 0;
}

int FakeStartTextInput(void* handle, wy_platform_window* window, int32_t input_scope,
                       uint32_t input_flags) {
  (void)handle;
  (void)input_scope;
  (void)input_flags;
  if (Find(window) == nullptr) {
    return 0;
  }
  ++g_start_text_calls;
  return 1;
}

void FakeStopTextInput(void* handle, wy_platform_window* window) {
  (void)handle;
  if (Find(window) != nullptr) {
    ++g_stop_text_calls;
  }
}

int FakeTextInputActive(void* handle, wy_platform_window* window) {
  (void)handle;
  return Find(window) != nullptr ? 1 : 0;
}

int FakeSetTextInputArea(void* handle, wy_platform_window* window, const wy_rect* area,
                         int32_t cursor) {
  (void)handle;
  if (Find(window) == nullptr || area == nullptr) {
    return 0;
  }
  ++g_ime_area_calls;
  g_last_ime_area = *area;
  g_last_ime_cursor = cursor;
  g_last_ime_window = IndexOf(window);
  return 1;
}

int FakePresentSoftware(void* handle, wy_platform_window* window, const uint8_t* pixels,
                        int32_t width, int32_t height, int32_t stride) {
  (void)handle;
  FakeWindow* state = Find(window);
  if (state == nullptr || pixels == nullptr || width <= 0 || height <= 0 || stride <= 0) {
    return 0;
  }
  ++g_present_calls;
  ++state->presents;
  state->first_pixel = pixels[0];
  state->last_width = width;
  state->last_height = height;
  return 1;
}

int FakeFocusWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  FakeWindow* state = Find(window);
  if (state == nullptr) {
    return 0;
  }
  ++g_focus_calls;
  g_last_focus_window = IndexOf(window);
  for (FakeWindow& candidate : g_windows) {
    candidate.focused = false;
  }
  state->focused = true;
  return 1;
}

int FakeRaiseWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  if (Find(window) == nullptr) {
    return 0;
  }
  ++g_raise_calls;
  return 1;
}

int FakeSetParent(void* handle, wy_platform_window* window, wy_platform_window* parent) {
  (void)handle;
  FakeWindow* state = Find(window);
  if (state == nullptr) {
    return 0;
  }
  ++g_parent_calls;
  state->parent = parent;
  return 1;
}

int FakeSetModal(void* handle, wy_platform_window* window, int modal) {
  (void)handle;
  FakeWindow* state = Find(window);
  if (state == nullptr) {
    return 0;
  }
  ++g_modal_calls;
  state->modal = modal != 0;
  g_last_modal_window = IndexOf(window);
  g_last_modal_value = modal;
  return 1;
}

int FakeSetCustomChrome(void* handle, wy_platform_window* window, int enabled) {
  (void)handle;
  FakeWindow* state = Find(window);
  if (state == nullptr) {
    return 0;
  }
  state->custom_chrome = enabled != 0;
  return 1;
}

int FakeSetChromeMetrics(void* handle, wy_platform_window* window,
                         const wy_window_chrome_metrics* metrics) {
  (void)handle;
  FakeWindow* state = Find(window);
  if (state == nullptr || metrics == nullptr) {
    return 0;
  }
  state->chrome = *metrics;
  return state->custom_chrome ? 1 : 0;
}

int FakeBeginDrag(void* handle, wy_platform_window* window) {
  (void)handle;
  if (Find(window) == nullptr) {
    return 0;
  }
  ++g_begin_drag_calls;
  return 1;
}

int FakeShowSystemMenu(void* handle, wy_platform_window* window, int32_t x, int32_t y) {
  (void)handle;
  (void)x;
  (void)y;
  if (Find(window) == nullptr) {
    return 0;
  }
  ++g_system_menu_calls;
  return 1;
}

}  // extern "C"

wy_platform_adapter MakeAdapter() {
  wy_platform_adapter adapter = {};
  adapter.struct_size = sizeof(adapter);
  adapter.abi_version = WY_VERSION_PACKED;
  adapter.id = "multiwindow-fake";
  adapter.capabilities =
      WY_PLATFORM_CAPABILITY_WINDOW | WY_PLATFORM_CAPABILITY_WINDOW_ENUMERATION |
      WY_PLATFORM_CAPABILITY_SURFACE | WY_PLATFORM_CAPABILITY_DISPLAY | WY_PLATFORM_CAPABILITY_IME |
      WY_PLATFORM_CAPABILITY_EVENTS | WY_PLATFORM_CAPABILITY_SOFTWARE_PRESENT |
      WY_PLATFORM_CAPABILITY_WINDOW_PARENTING | WY_PLATFORM_CAPABILITY_WINDOW_MODAL |
      WY_PLATFORM_CAPABILITY_WINDOW_FOCUS | WY_PLATFORM_CAPABILITY_CUSTOM_CHROME;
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
  adapter.window_focused = &FakeWindowFocused;
  adapter.focus_window = &FakeFocusWindow;
  adapter.raise_window = &FakeRaiseWindow;
  adapter.set_window_parent = &FakeSetParent;
  adapter.set_window_modal = &FakeSetModal;
  adapter.set_custom_chrome = &FakeSetCustomChrome;
  adapter.set_chrome_metrics = &FakeSetChromeMetrics;
  adapter.begin_window_drag = &FakeBeginDrag;
  adapter.show_system_menu = &FakeShowSystemMenu;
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
  return adapter;
}

struct EventLog {
  int count = 0;
  wy_node last_target = 0;
  int32_t last_type = -1;
  int32_t last_key = 0;
  int32_t last_pointer_id = 0;
};

int CaptureEvent(void* user, const wy_event* event) {
  auto* log = static_cast<EventLog*>(user);
  if (log == nullptr || event == nullptr) {
    return 0;
  }
  ++log->count;
  log->last_target = event->target;
  log->last_type = event->type;
  log->last_key = event->key;
  log->last_pointer_id = event->pointer_id;
  return 0;
}

void PushEvent(int one_based_window, int32_t type, double timestamp) {
  FakeEvent event;
  event.window_index = one_based_window;
  event.type = type;
  event.timestamp = timestamp;
  g_events.push_back(event);
}

void PushPointer(int one_based_window, int32_t type, float x, float y, int32_t pointer_id,
                 double timestamp, int32_t button = 0) {
  FakeEvent event;
  event.window_index = one_based_window;
  event.type = type;
  event.x = x;
  event.y = y;
  event.button = button;
  event.pointer_id = pointer_id;
  event.timestamp = timestamp;
  g_events.push_back(event);
}

void PushKey(int one_based_window, int32_t type, int32_t key, double timestamp) {
  FakeEvent event;
  event.window_index = one_based_window;
  event.type = type;
  event.key = key;
  event.timestamp = timestamp;
  g_events.push_back(event);
}

void SetRootColor(wy_context* scene, wy_color color) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.background = color;
  WY_TEST_CHECK(wy_node_set_style(scene, wy_context_root(scene), &style) == WY_OK);
}

bool PixelIs(const uint8_t* pixels, uint32_t stride, uint32_t width, uint32_t height, int x, int y,
             wy_color color) {
  if (pixels == nullptr || x < 0 || y < 0 || x >= static_cast<int>(width) ||
      y >= static_cast<int>(height)) {
    return false;
  }
  const uint8_t* pixel = pixels + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4;
  return pixel[0] == color.r && pixel[1] == color.g && pixel[2] == color.b && pixel[3] == color.a;
}

void CreateTextInput(wy_context* scene, wy_node* out_node) {
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  const wy_node node = wy_text_create(scene, wy_context_root(scene), "input", 5, &text_style);
  WY_TEST_CHECK(node != 0);
  wy_a11y_info info = {};
  wy_a11y_info_init(&info);
  info.role = WY_A11Y_ROLE_TEXT_INPUT;
  info.flags = WY_A11Y_FOCUSABLE;
  info.name = "input";
  WY_TEST_CHECK(wy_node_set_a11y(scene, node, &info) == WY_OK);
  *out_node = node;
}

wy_style AbsoluteComponent(float x, float y, float w, float h) {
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

wy_component CreateTextComponent(wy_context* scene, float x, float y, const char* text,
                                 const wy_text_style* text_style) {
  wy_style style = AbsoluteComponent(x, y, 120.0f, 30.0f);
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_INPUT;
  desc.parent = wy_context_root(scene);
  desc.style = &style;
  desc.text_style = text_style;
  wy_component component = 0;
  WY_TEST_CHECK_EQ(wy_component_create(scene, &desc, &component), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(scene, component, WY_PROP_TEXT, text,
                                        static_cast<uint32_t>(std::strlen(text))),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(scene, component, WY_PROP_CARET,
                                        static_cast<int64_t>(std::strlen(text))),
                   WY_OK);
  return component;
}

wy_rect ComponentRect(wy_context* scene, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(scene, component, prop, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.kind, static_cast<uint32_t>(WY_VALUE_RECT));
  return value.rect;
}

void CheckWindowIme(wy_platform_window* expected_window, wy_context* scene,
                    wy_component component) {
  const wy_rect area = ComponentRect(scene, component, WY_PROP_IME_AREA);
  const wy_rect caret = ComponentRect(scene, component, WY_PROP_CARET_RECT);
  WY_TEST_CHECK(std::fabs(g_last_ime_area.x - area.x) < 1e-3f);
  WY_TEST_CHECK(std::fabs(g_last_ime_area.y - area.y) < 1e-3f);
  WY_TEST_CHECK(std::fabs(g_last_ime_area.w - area.w) < 1e-3f);
  WY_TEST_CHECK(std::fabs(g_last_ime_area.h - area.h) < 1e-3f);
  const int32_t expected_cursor = static_cast<int32_t>(std::lround(caret.x - area.x));
  WY_TEST_CHECK_EQ(g_last_ime_cursor, expected_cursor);
  WY_TEST_CHECK_EQ(g_last_ime_window, IndexOf(expected_window));
}

void TestAppMultiwindow() {
  wy_platform_adapter adapter = MakeAdapter();
  WY_TEST_CHECK(wy_register_platform_adapter(&adapter) == WY_OK);
  for (FakeWindow& window : g_windows) {
    window = FakeWindow{};
  }
  g_events.clear();
  g_window_high_water = 0;

  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.platform_id = "multiwindow-fake";
  config.backend_id = "software";
  config.font_dir = WY_TEST_FONT_DIR;
  wy_context* ctx = nullptr;
  WY_TEST_CHECK(wy_context_create_ex(&config, &ctx) == WY_OK && ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }

  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.hidden = 1;
  desc.width = 320;
  desc.height = 200;
  desc.title = "main";
  wy_window* main = nullptr;
  WY_TEST_CHECK(wy_window_create(ctx, &desc, &main) == WY_OK && main != nullptr);

  desc.width = 240;
  desc.height = 160;
  desc.title = "secondary";
  wy_window* secondary = nullptr;
  WY_TEST_CHECK(wy_window_create(ctx, &desc, &secondary) == WY_OK && secondary != nullptr);

  desc.width = 200;
  desc.height = 120;
  desc.title = "chrome";
  desc.custom_chrome = 1;
  wy_window* chrome = nullptr;
  WY_TEST_CHECK(wy_window_create(ctx, &desc, &chrome) == WY_OK && chrome != nullptr);

  WY_TEST_CHECK(wy_context_get_window_count(ctx) == 3);
  WY_TEST_CHECK(wy_context_get_window(ctx, 0) == main);
  WY_TEST_CHECK(wy_context_get_window(ctx, 1) == secondary);
  WY_TEST_CHECK(wy_context_get_window(ctx, 2) == chrome);
  WY_TEST_CHECK(wy_context_get_window(ctx, 3) == nullptr);
  WY_TEST_CHECK(wy_window_context(main) == ctx);
  WY_TEST_CHECK(wy_window_context(secondary) != ctx);
  WY_TEST_CHECK(wy_window_context(chrome) != ctx);
  WY_TEST_CHECK(wy_window_context(secondary) != wy_window_context(chrome));
  WY_TEST_CHECK(wy_window_root(main) == wy_context_root(ctx));
  WY_TEST_CHECK(wy_window_root(secondary) != wy_window_root(main));
  WY_TEST_CHECK(wy_window_root(chrome) != wy_window_root(secondary));
  WY_TEST_CHECK(g_windows[2].custom_chrome);

  WY_TEST_CHECK(wy_window_show(main, 1) == WY_OK);
  WY_TEST_CHECK(wy_window_show(secondary, 1) == WY_OK);
  WY_TEST_CHECK(wy_window_show(chrome, 1) == WY_OK);

  wy_context* main_scene = wy_window_context(main);
  wy_context* secondary_scene = wy_window_context(secondary);
  wy_context* chrome_scene = wy_window_context(chrome);
  const wy_color main_color{200, 30, 40, 255};
  const wy_color secondary_color{30, 160, 60, 255};
  const wy_color chrome_color{40, 60, 210, 255};
  SetRootColor(main_scene, main_color);
  SetRootColor(secondary_scene, secondary_color);
  SetRootColor(chrome_scene, chrome_color);
  wy_node main_input = 0;
  CreateTextInput(main_scene, &main_input);
  WY_TEST_CHECK(wy_node_set_focus(main_scene, main_input, 1) == WY_OK);

  // Shared 3D resources support View3D components in independent window
  // scenes, including the custom-titlebar client-area scene.
  wy_vertex view3d_vertices[3] = {};
  view3d_vertices[0].position[0] = -1.0f;
  view3d_vertices[0].position[1] = -1.0f;
  view3d_vertices[1].position[0] = 1.0f;
  view3d_vertices[1].position[1] = -1.0f;
  view3d_vertices[2].position[1] = 1.0f;
  view3d_vertices[0].normal[2] = 1.0f;
  view3d_vertices[1].normal[2] = 1.0f;
  view3d_vertices[2].normal[2] = 1.0f;
  const uint32_t view3d_indices[3] = {0, 1, 2};
  wy_mesh_desc view3d_mesh_desc = {};
  wy3d_mesh_desc_init(&view3d_mesh_desc);
  view3d_mesh_desc.vertices = view3d_vertices;
  view3d_mesh_desc.vertex_count = 3;
  view3d_mesh_desc.indices = view3d_indices;
  view3d_mesh_desc.index_count = 3;
  wy_mesh view3d_mesh = 0;
  WY_TEST_CHECK_EQ(wy3d_mesh_create(main_scene, &view3d_mesh_desc, &view3d_mesh), WY_OK);
  wy_material_desc view3d_material_desc = {};
  wy3d_material_desc_init(&view3d_material_desc);
  view3d_material_desc.cull_backfaces = 0;
  wy_material view3d_material = 0;
  WY_TEST_CHECK_EQ(wy3d_material_create(main_scene, &view3d_material_desc, &view3d_material),
                   WY_OK);
  wy_instance_desc view3d_instance_desc = {};
  wy3d_instance_desc_init(&view3d_instance_desc);
  view3d_instance_desc.mesh = view3d_mesh;
  view3d_instance_desc.material = view3d_material;
  wy_instance view3d_instance = 0;
  WY_TEST_CHECK_EQ(wy3d_instance_create(main_scene, &view3d_instance_desc, &view3d_instance),
                   WY_OK);
  auto make_window_view3d = [&](wy_context* scene, float x, float y, float w, float h) {
    wy_style style = AbsoluteComponent(x, y, w, h);
    wy_component_desc component_desc = wy_component_desc_zero();
    component_desc.type_id = WY_TYPE_VIEW3D;
    component_desc.parent = wy_context_root(scene);
    component_desc.style = &style;
    wy_component component = 0;
    WY_TEST_CHECK_EQ(wy_component_create(scene, &component_desc, &component), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_view3d_add_instance(scene, component, view3d_instance), WY_OK);
    return component;
  };
  const wy_component secondary_view =
      make_window_view3d(secondary_scene, 0.0f, 0.0f, 240.0f, 160.0f);
  const wy_component chrome_view = make_window_view3d(chrome_scene, 10.0f, 10.0f, 180.0f, 100.0f);

  WY_TEST_CHECK(wy_window_commit(main, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_window_commit(secondary, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_window_commit(chrome, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_window_present(main) == WY_OK);
  WY_TEST_CHECK(wy_window_present(secondary) == WY_OK);
  WY_TEST_CHECK(wy_window_present(chrome) == WY_OK);
  WY_TEST_CHECK(g_present_calls == 3);
  WY_TEST_CHECK(g_windows[0].first_pixel == main_color.r);
  WY_TEST_CHECK(g_windows[1].first_pixel == secondary_color.r);
  WY_TEST_CHECK(g_windows[2].first_pixel == chrome_color.r);
  WY_TEST_CHECK(g_windows[1].last_width == 240 && g_windows[2].last_width == 200);

  {
    const wy_rect secondary_layout = wy_node_get_layout(secondary_scene, secondary_view);
    const wy_rect chrome_layout = wy_node_get_layout(chrome_scene, chrome_view);
    WY_TEST_CHECK(std::fabs(secondary_layout.w - 240.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(secondary_layout.h - 160.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(chrome_layout.x - 10.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(chrome_layout.y - 10.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(chrome_layout.w - 180.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(chrome_layout.h - 100.0f) < 0.01f);
    wy_component_view3d_pick secondary_pick = {};
    WY_TEST_CHECK_EQ(wy_component_view3d_pick_at(secondary_scene, secondary_view, 120.0f, 80.0f,
                                                 &secondary_pick),
                     WY_OK);
    WY_TEST_CHECK((secondary_pick.flags & WY_COMPONENT_VIEW3D_PICK_HIT) != 0);
    WY_TEST_CHECK_EQ(secondary_pick.instance, view3d_instance);
    wy_component_view3d_pick chrome_pick = {};
    WY_TEST_CHECK_EQ(
        wy_component_view3d_pick_at(chrome_scene, chrome_view, 90.0f, 50.0f, &chrome_pick), WY_OK);
    WY_TEST_CHECK((chrome_pick.flags & WY_COMPONENT_VIEW3D_PICK_HIT) != 0);
    WY_TEST_CHECK_EQ(chrome_pick.instance, view3d_instance);
    wy_buffer* tree = nullptr;
    WY_TEST_CHECK_EQ(wy_window_dump_tree(chrome, &tree), WY_OK);
    if (tree != nullptr) {
      uint32_t size = 0;
      const char* data = wy_buffer_data(tree, &size);
      const std::string dump = data == nullptr ? std::string() : std::string(data, size);
      WY_TEST_CHECK(dump.find("\"kind\":\"view3d\"") != std::string::npos);
      wy_buffer_release(tree);
    }
    WY_TEST_CHECK_EQ(wy_component_destroy(chrome_scene, chrome_view), WY_OK);
  }

  // Captures prove the three scene roots render independent content/targets.
  for (wy_window* window : {main, secondary, chrome}) {
    wy_image* image = nullptr;
    WY_TEST_CHECK(wy_window_capture(window, &image) == WY_OK && image != nullptr);
    if (image != nullptr) {
      uint32_t width = 0;
      uint32_t height = 0;
      uint32_t stride = 0;
      const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
      WY_TEST_CHECK(pixels != nullptr && width > 0 && height > 0);
      const wy_color expected = window == main        ? main_color
                                : window == secondary ? secondary_color
                                                      : chrome_color;
      WY_TEST_CHECK(PixelIs(pixels, stride, width, height, 2, 2, expected));
      wy_image_release(image);
    }
  }

  // Per-window DPI: change only the secondary window and verify its layout,
  // pixel target and IME mapping do not leak into the main scene.
  g_windows[1].scale = 1.5f;
  g_windows[1].pixel_width = 360;
  g_windows[1].pixel_height = 240;
  PushEvent(2, WY_PLATFORM_EVENT_DPI_CHANGED, 1.0);
  wy_window_event window_event = {};
  WY_TEST_CHECK(wy_window_poll_event(secondary, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_DPI_CHANGED);
  WY_TEST_CHECK(window_event.scale == 1.5f);
  wy_scale_info secondary_scale = {};
  wy_scale_info main_scale = {};
  WY_TEST_CHECK(wy_window_get_scale_info(secondary, &secondary_scale) == WY_OK);
  WY_TEST_CHECK(wy_window_get_scale_info(main, &main_scale) == WY_OK);
  WY_TEST_CHECK(secondary_scale.device_scale == 1.5f);
  WY_TEST_CHECK(secondary_scale.physical_width == 360 && secondary_scale.physical_height == 240);
  WY_TEST_CHECK(main_scale.device_scale == 1.0f);
  WY_TEST_CHECK(main_scale.physical_width == 320 && main_scale.physical_height == 200);

  // Per-window IME: a text input on the secondary scene starts native text
  // input and publishes an area for that window only.
  wy_node secondary_input = 0;
  CreateTextInput(secondary_scene, &secondary_input);
  const int start_before = g_start_text_calls;
  WY_TEST_CHECK(wy_node_set_focus(secondary_scene, secondary_input, 1) == WY_OK);
  WY_TEST_CHECK(g_start_text_calls == start_before + 1);
  WY_TEST_CHECK(wy_context_set_ime_area(secondary_scene, wy_rect{4.0f, 6.0f, 20.0f, 18.0f}, 2.0f) ==
                WY_OK);
  WY_TEST_CHECK(g_ime_area_calls == 1 && g_last_ime_window == 1);
  WY_TEST_CHECK(std::fabs(g_last_ime_area.x - 4.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(g_last_ime_area.y - 6.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(g_last_ime_area.w - 20.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(g_last_ime_area.h - 18.0f) < 1e-4f);

  // Theme is an app service: the window that observes the native event also
  // queues the same lifecycle event for the other live windows so their
  // framework titlebars repaint with the shared palette.
  PushEvent(1, WY_PLATFORM_EVENT_SYSTEM_THEME_CHANGED, 1.5);
  wy_window_event theme_event = {};
  WY_TEST_CHECK(wy_window_poll_event(main, &theme_event) == WY_OK &&
                theme_event.type == WY_WINDOW_EVENT_THEME_CHANGED);
  WY_TEST_CHECK(wy_window_poll_event(secondary, &theme_event) == WY_OK &&
                theme_event.type == WY_WINDOW_EVENT_THEME_CHANGED);
  WY_TEST_CHECK(wy_window_poll_event(chrome, &theme_event) == WY_OK &&
                theme_event.type == WY_WINDOW_EVENT_THEME_CHANGED);

  // Event routing and focus gating. The main window is focused first; a key
  // there must not reach the secondary scene's input.
  EventLog main_log;
  EventLog secondary_log;
  WY_TEST_CHECK(wy_node_on_event(main_scene, wy_context_root(main_scene),
                                 WY_EVENT_MASK(WY_EVENT_KEY_DOWN), &CaptureEvent,
                                 &main_log) == WY_OK);
  WY_TEST_CHECK(wy_node_on_event(secondary_scene, wy_context_root(secondary_scene),
                                 WY_EVENT_MASK(WY_EVENT_KEY_DOWN), &CaptureEvent,
                                 &secondary_log) == WY_OK);
  PushEvent(1, WY_PLATFORM_EVENT_WINDOW_FOCUS_GAINED, 2.0);
  WY_TEST_CHECK(wy_window_poll_event(main, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_FOCUS_GAINED);
  PushKey(1, WY_PLATFORM_EVENT_KEY_DOWN, 'a', 2.1);
  WY_TEST_CHECK(wy_window_poll_event(main, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_NONE);
  WY_TEST_CHECK(main_log.count == 1 && secondary_log.count == 0);

  // A visible but unfocused window must not receive active key input.
  PushKey(2, WY_PLATFORM_EVENT_KEY_DOWN, 'b', 2.2);
  WY_TEST_CHECK(wy_window_poll_event(secondary, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_NONE);
  WY_TEST_CHECK(secondary_log.count == 0);

  // A minimized window drops key input even when it still reports focus.
  WY_TEST_CHECK(wy_window_minimize(main) == WY_OK);
  PushKey(1, WY_PLATFORM_EVENT_KEY_DOWN, 'c', 2.3);
  WY_TEST_CHECK(wy_window_poll_event(main, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_NONE);
  WY_TEST_CHECK(main_log.count == 1);

  // Pointer routing is per window and stays in that scene's coordinates.
  PushEvent(2, WY_PLATFORM_EVENT_WINDOW_FOCUS_GAINED, 3.0);
  WY_TEST_CHECK(wy_window_poll_event(secondary, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_FOCUS_GAINED);
  PushPointer(2, WY_PLATFORM_EVENT_POINTER_MOVE, 10.0f, 12.0f, 7, 3.1);
  WY_TEST_CHECK(wy_window_poll_event(secondary, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_NONE);
  wy_scale_info pointer_scale = {};
  WY_TEST_CHECK(wy_window_get_scale_info(secondary, &pointer_scale) == WY_OK);
  // Fake reports logical coordinates (no PIXEL_COORDINATES capability), so the
  // physical/logical fit ratio maps 10x12 into the 1.5x scene.
  WY_TEST_CHECK(std::fabs(pointer_scale.render_scale - 1.5f) < 1e-4f);

  // Custom chrome hit regions are logical client units.
  wy_window_chrome_metrics chrome_metrics = {};
  wy_window_chrome_metrics_init(&chrome_metrics);
  WY_TEST_CHECK(wy_window_set_chrome_metrics(chrome, &chrome_metrics) == WY_OK);
  WY_TEST_CHECK(
      g_windows[2].chrome.caption_buttons ==
      (WY_TITLEBAR_BUTTON_MINIMIZE | WY_TITLEBAR_BUTTON_MAXIMIZE | WY_TITLEBAR_BUTTON_CLOSE));
  int32_t region = -1;
  WY_TEST_CHECK(wy_window_hit_test_chrome(chrome, 10.0f, 10.0f, &region) == WY_OK &&
                region == WY_WINDOW_CHROME_DRAG);
  WY_TEST_CHECK(wy_window_hit_test_chrome(chrome, 200.0f - 23.0f, 10.0f, &region) == WY_OK &&
                region == WY_WINDOW_CHROME_CLOSE);
  WY_TEST_CHECK(wy_window_hit_test_chrome(chrome, 200.0f - 46.0f - 23.0f, 10.0f, &region) ==
                    WY_OK &&
                region == WY_WINDOW_CHROME_MAXIMIZE);
  WY_TEST_CHECK(wy_window_hit_test_chrome(chrome, 200.0f - 92.0f - 23.0f, 10.0f, &region) ==
                    WY_OK &&
                region == WY_WINDOW_CHROME_MINIMIZE);
  WY_TEST_CHECK(wy_window_hit_test_chrome(chrome, 100.0f, 100.0f, &region) == WY_OK &&
                region == WY_WINDOW_CHROME_CLIENT);
  WY_TEST_CHECK(wy_window_hit_test_chrome(chrome, 2.0f, 100.0f, &region) == WY_OK &&
                region == WY_WINDOW_CHROME_RESIZE_LEFT);
  WY_TEST_CHECK(wy_window_hit_test_chrome(chrome, 2.0f, 2.0f, &region) == WY_OK &&
                region == WY_WINDOW_CHROME_RESIZE_TOPLEFT);
  WY_TEST_CHECK(wy_window_hit_test_chrome(main, 10.0f, 10.0f, &region) == WY_ERR_INVALID_STATE);

  // Parent/modal and child lifetime: closing the parent detaches the child but
  // does not destroy another independent window.
  wy_window_desc child_desc = desc;
  child_desc.title = "modal";
  child_desc.custom_chrome = 1;
  child_desc.parent = main;
  child_desc.modal = 1;
  wy_window* child = nullptr;
  WY_TEST_CHECK(wy_window_create(ctx, &child_desc, &child) == WY_OK && child != nullptr);
  WY_TEST_CHECK(wy_context_get_window_count(ctx) == 4);
  WY_TEST_CHECK(g_parent_calls == 1 && g_modal_calls == 1);
  WY_TEST_CHECK(g_last_modal_window == 3 && g_last_modal_value == 1);
  WY_TEST_CHECK(g_windows[3].parent == Token(0));

  WY_TEST_CHECK(wy_window_request_close(chrome) == WY_OK);
  WY_TEST_CHECK(wy_window_poll_event(chrome, &window_event) == WY_OK &&
                window_event.type == WY_WINDOW_EVENT_CLOSE_REQUESTED);

  WY_TEST_CHECK_EQ(wy_component_destroy(secondary_scene, secondary_view), WY_OK);
  WY_TEST_CHECK_EQ(wy3d_instance_destroy(ctx, view3d_instance), WY_OK);
  WY_TEST_CHECK_EQ(wy3d_material_destroy(ctx, view3d_material), WY_OK);
  WY_TEST_CHECK_EQ(wy3d_mesh_destroy(ctx, view3d_mesh), WY_OK);
  wy_window_destroy(secondary);
  WY_TEST_CHECK(wy_context_get_window_count(ctx) == 3);
  WY_TEST_CHECK(wy_window_restore(main) == WY_OK);
  WY_TEST_CHECK(wy_window_present(main) == WY_OK);
  WY_TEST_CHECK(wy_window_present(chrome) == WY_OK);
  WY_TEST_CHECK(g_windows[0].presents >= 2);

  const int parent_calls_before = g_parent_calls;
  wy_window_destroy(main);
  WY_TEST_CHECK(wy_context_get_window_count(ctx) == 2);
  WY_TEST_CHECK(child != nullptr);
  WY_TEST_CHECK(g_parent_calls == parent_calls_before + 1);
  WY_TEST_CHECK(g_windows[3].parent == nullptr);
  WY_TEST_CHECK(g_windows[3].modal == false);
  WY_TEST_CHECK(wy_window_present(child) == WY_OK);

  WY_TEST_CHECK(wy_context_should_quit(ctx) == 0);
  wy_window_destroy(child);
  wy_window_destroy(chrome);
  WY_TEST_CHECK(wy_context_get_window_count(ctx) == 0);
  WY_TEST_CHECK(wy_context_should_quit(ctx) == 1);
  wy_context_destroy(ctx);
}

void TestComponentImeAcrossWindows() {
  for (FakeWindow& window : g_windows) {
    window = FakeWindow{};
  }
  g_events.clear();
  g_start_text_calls = 0;
  g_stop_text_calls = 0;
  g_ime_area_calls = 0;
  g_last_ime_area = {};
  g_last_ime_cursor = 0;
  g_last_ime_window = -1;

  wy_config config = {};
  wy_config_init(&config);
  config.width = 240;
  config.height = 160;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.platform_id = "multiwindow-fake";
  config.backend_id = "software";
  config.font_dir = WY_TEST_FONT_DIR;
  wy_context* ctx = nullptr;
  WY_TEST_CHECK(wy_context_create_ex(&config, &ctx) == WY_OK && ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }

  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.hidden = 1;
  desc.title = "ime main";
  desc.width = 240;
  desc.height = 160;
  wy_window* main = nullptr;
  WY_TEST_CHECK(wy_window_create(ctx, &desc, &main) == WY_OK && main != nullptr);
  desc.title = "ime secondary";
  desc.width = 200;
  desc.height = 140;
  wy_window* secondary = nullptr;
  WY_TEST_CHECK(wy_window_create(ctx, &desc, &secondary) == WY_OK && secondary != nullptr);
  if (main == nullptr || secondary == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK(wy_window_show(main, 1) == WY_OK);
  WY_TEST_CHECK(wy_window_show(secondary, 1) == WY_OK);

  wy_context* main_scene = wy_window_context(main);
  wy_context* secondary_scene = wy_window_context(secondary);
  WY_TEST_CHECK(main_scene != secondary_scene);
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 14.0f;
  text_style.line_height = 18.0f;
  text_style.wrap = 0;
  const wy_component main_input =
      CreateTextComponent(main_scene, 10.0f, 10.0f, "alpha", &text_style);
  const wy_component secondary_input =
      CreateTextComponent(secondary_scene, 15.0f, 45.0f, "beta", &text_style);
  WY_TEST_CHECK(wy_window_commit(main, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_window_commit(secondary, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(g_start_text_calls, 0);
  WY_TEST_CHECK_EQ(g_ime_area_calls, 0);

  WY_TEST_CHECK_EQ(wy_window_focus(main), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(main_scene, main_input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(g_start_text_calls, 1);
  WY_TEST_CHECK_EQ(g_ime_area_calls, 1);
  CheckWindowIme(Token(0), main_scene, main_input);

  // Focusing the secondary window's input publishes to that window only.
  WY_TEST_CHECK_EQ(
      wy_component_invoke(secondary_scene, secondary_input, WY_ACTION_FOCUS, nullptr, 0, nullptr),
      WY_OK);
  WY_TEST_CHECK_EQ(g_start_text_calls, 2);
  WY_TEST_CHECK_EQ(g_ime_area_calls, 2);
  CheckWindowIme(Token(1), secondary_scene, secondary_input);
  const wy_rect main_area = ComponentRect(main_scene, main_input, WY_PROP_IME_AREA);
  const wy_rect secondary_area = ComponentRect(secondary_scene, secondary_input, WY_PROP_IME_AREA);
  WY_TEST_CHECK(std::fabs(main_area.y - secondary_area.y) > 1.0f);

  // Native window focus switches stop the previous window's text input and
  // reapply the newly active window's component IME area.
  const int stop_before_secondary_focus = g_stop_text_calls;
  const int calls_before_secondary_focus = g_ime_area_calls;
  WY_TEST_CHECK_EQ(wy_window_focus(secondary), WY_OK);
  WY_TEST_CHECK_EQ(g_stop_text_calls, stop_before_secondary_focus + 1);
  WY_TEST_CHECK(g_ime_area_calls > calls_before_secondary_focus);
  CheckWindowIme(Token(1), secondary_scene, secondary_input);

  const int stop_before_main_focus = g_stop_text_calls;
  const int start_before_main_focus = g_start_text_calls;
  const int calls_before_main_focus = g_ime_area_calls;
  WY_TEST_CHECK_EQ(wy_window_focus(main), WY_OK);
  WY_TEST_CHECK_EQ(g_stop_text_calls, stop_before_main_focus + 1);
  WY_TEST_CHECK_EQ(g_start_text_calls, start_before_main_focus + 1);
  WY_TEST_CHECK(g_ime_area_calls > calls_before_main_focus);
  CheckWindowIme(Token(0), main_scene, main_input);

  // Editing a field in an unfocused window updates that scene's cached metric
  // without disturbing the active window's platform placement.
  const int calls_before_inactive_edit = g_ime_area_calls;
  WY_TEST_CHECK_EQ(wy_component_set_i64(secondary_scene, secondary_input, WY_PROP_CARET, 2), WY_OK);
  WY_TEST_CHECK_EQ(g_ime_area_calls, calls_before_inactive_edit);
  CheckWindowIme(Token(0), main_scene, main_input);

  // Returning focus applies the edited secondary metric on the secondary
  // window.
  const int start_before_secondary = g_start_text_calls;
  const int calls_before_secondary = g_ime_area_calls;
  WY_TEST_CHECK_EQ(wy_window_focus(secondary), WY_OK);
  WY_TEST_CHECK_EQ(g_start_text_calls, start_before_secondary + 1);
  WY_TEST_CHECK(g_ime_area_calls > calls_before_secondary);
  CheckWindowIme(Token(1), secondary_scene, secondary_input);

  wy_window_destroy(main);
  wy_window_destroy(secondary);
  wy_context_destroy(ctx);
}

}  // namespace

int main() {
  TestAppMultiwindow();
  if (wenyi_test::Failures() != 0) {
    return 1;
  }
  TestComponentImeAcrossWindows();
  return wenyi_test::Failures() == 0 ? 0 : 1;
}
