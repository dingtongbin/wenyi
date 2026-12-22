// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "adapters/platform_adapter.h"
#include "core/events_internal.h"
#include "core/internal.h"
#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_platform.h"

namespace {

class CapturePlatformAdapter final : public wenyi::PlatformAdapter {
 public:
  const char* id() const override { return "capture"; }
  wenyi::PlatformKind kind() const override { return wenyi::PlatformKind::kNone; }
  bool available() const override { return true; }
  bool initialize() override { return true; }
  void shutdown() override {}

  void* create_window(const wenyi::PlatformWindowDesc& /*desc*/) override { return nullptr; }
  void destroy_window(void* /*window*/) override {}
  void set_window_title(void* /*window*/, const char* /*title*/) override {}
  void show_window(void* /*window*/, bool /*show*/) override {}
  void maximize_window(void* /*window*/) override {}
  void set_fullscreen(void* /*window*/, bool /*fullscreen*/) override {}
  bool window_surface(void* /*window*/, wenyi::PlatformSurface* /*out*/) override { return false; }
  bool window_dpi(void* /*window*/, wenyi::PlatformDpi* /*out*/) override { return false; }
  bool window_minimized(void* /*window*/) override { return false; }
  void minimize_window(void* /*window*/) override {}
  void restore_window(void* /*window*/) override {}
  uint32_t window_count() const override { return 0; }
  void* window_at(uint32_t /*index*/) const override { return nullptr; }
  uint32_t display_count() const override { return 0; }
  bool display_info(uint32_t /*index*/, wenyi::PlatformDisplayInfo* /*out*/) const override {
    return false;
  }
  bool window_display(void* /*window*/, wenyi::PlatformDisplayInfo* /*out*/) const override {
    return false;
  }
  bool poll_event(void* /*window*/, wenyi::PlatformEvent* /*out*/) override { return false; }

  bool start_text_input(void* window, int32_t /*input_scope*/, bool /*secure*/) override {
    if (window == nullptr) {
      return false;
    }
    ++start_calls;
    running = true;
    return true;
  }
  void stop_text_input(void* window) override {
    if (window != nullptr) {
      ++stop_calls;
      running = false;
    }
  }
  bool text_input_active(void* window) override { return window != nullptr && running; }
  bool set_text_input_area(void* window, const wenyi::PlatformImeRect& rect,
                           int32_t cursor) override {
    if (window == nullptr) {
      return false;
    }
    ++area_calls;
    last_area = rect;
    last_cursor = cursor;
    return true;
  }

  int start_calls = 0;
  int stop_calls = 0;
  int area_calls = 0;
  bool running = false;
  wenyi::PlatformImeRect last_area = {};
  int32_t last_cursor = 0;
};

struct Capture {
  int count = 0;
  int32_t type = -1;
  std::string text;
  int32_t candidate_count = -1;
  int32_t selected_candidate = -2;
  std::vector<std::string> candidates;
};

int OnEvent(void* user, const wy_event* event) {
  auto* capture = static_cast<Capture*>(user);
  if (capture == nullptr || event == nullptr) {
    return 0;
  }
  ++capture->count;
  capture->type = event->type;
  capture->text.assign(event->text == nullptr ? "" : event->text, event->text_len);
  capture->candidate_count = event->candidate_count;
  capture->selected_candidate = event->selected_candidate;
  capture->candidates.clear();
  if (event->candidates != nullptr) {
    capture->candidates.reserve(static_cast<size_t>(event->candidate_count));
    for (int32_t index = 0; index < event->candidate_count; ++index) {
      capture->candidates.emplace_back(
          event->candidates[index] != nullptr ? event->candidates[index] : "");
    }
  }
  return 1;
}

wy_node CreateTextInput(wy_context* ctx) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 160.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 32.0f;
  const wy_node node = wy_box_create(ctx, wy_context_root(ctx), &style);
  wy_a11y_info info = {};
  wy_a11y_info_init(&info);
  info.role = WY_A11Y_ROLE_TEXT_INPUT;
  info.flags = WY_A11Y_FOCUSABLE;
  info.name = "IME input";
  wy_node_set_a11y(ctx, node, &info);
  wy_node_set_focus(ctx, node, 1);
  return node;
}

extern "C" {

void* FakeImeCreate(const wy_platform_config* config) {
  (void)config;
  return reinterpret_cast<void*>(static_cast<uintptr_t>(1));
}

void FakeImeDestroy(void* handle) { (void)handle; }

int FakeImePoll(void* handle, wy_platform_window* window, wy_platform_event* out) {
  (void)window;
  static bool emitted = false;
  static const char* candidates[] = {"甲", "乙", "丙"};
  if (handle == nullptr || out == nullptr || emitted) {
    return 0;
  }
  emitted = true;
  out->struct_size = sizeof(*out);
  out->type = WY_PLATFORM_EVENT_TEXT_CANDIDATES;
  out->text = candidates[1];
  out->text_len = 3;
  out->candidates = candidates;
  out->candidate_count = 3;
  out->selected_candidate = 1;
  return 1;
}

int FakeImeStart(void* handle, wy_platform_window* window, int32_t input_scope, uint32_t flags) {
  (void)handle;
  (void)window;
  (void)input_scope;
  (void)flags;
  return 1;
}

void FakeImeStop(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
}

int FakeImeActive(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
  return 1;
}

int FakeImeSetArea(void* handle, wy_platform_window* window, const wy_rect* area, int32_t cursor) {
  (void)handle;
  (void)window;
  (void)area;
  (void)cursor;
  return 1;
}

}  // extern "C"

void TestInjectionAndDump() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 200;
  config.height = 80;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node input = CreateTextInput(ctx);
  WY_TEST_CHECK(input != 0);
  Capture capture;
  WY_TEST_CHECK(wy_node_on_event(ctx, input, WY_EVENT_MASK(WY_EVENT_TEXT_CANDIDATES), &OnEvent,
                                 &capture) == WY_OK);

  const char* candidates[] = {"甲", "乙", "丙"};
  WY_TEST_CHECK(wy_context_inject_text_candidates(ctx, candidates, 3, 1) == WY_OK);
  WY_TEST_CHECK(capture.count == 1);
  WY_TEST_CHECK_EQ(capture.type, WY_EVENT_TEXT_CANDIDATES);
  WY_TEST_CHECK(capture.text == "乙");
  WY_TEST_CHECK_EQ(capture.candidate_count, 3);
  WY_TEST_CHECK_EQ(capture.selected_candidate, 1);
  WY_TEST_CHECK(capture.candidates.size() == 3);
  if (capture.candidates.size() == 3) {
    WY_TEST_CHECK(capture.candidates[0] == "甲");
    WY_TEST_CHECK(capture.candidates[1] == "乙");
    WY_TEST_CHECK(capture.candidates[2] == "丙");
  }

  wy_buffer* buffer = nullptr;
  WY_TEST_CHECK(wy_context_dump_events(ctx, &buffer) == WY_OK);
  if (buffer != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(buffer, &size);
    const std::string json(data == nullptr ? "" : data, size);
    WY_TEST_CHECK(json.find("\"type\":19") != std::string::npos);
    WY_TEST_CHECK(json.find("\"candidate_count\":3") != std::string::npos);
    WY_TEST_CHECK(json.find("\"selected_candidate\":1") != std::string::npos);
    WY_TEST_CHECK(json.find("\"candidates\":[\"甲\",\"乙\",\"丙\"]") != std::string::npos);
    wy_buffer_release(buffer);
  }

  WY_TEST_CHECK(wy_context_set_ime_area(ctx, wy_rect{1.0f, 2.0f, 3.0f, 4.0f}, 0.0f) == WY_OK);
  WY_TEST_CHECK(wy_context_set_ime_area(ctx, wy_rect{0.0f, 0.0f, -1.0f, 4.0f}, 0.0f) ==
                WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(wy_context_set_ime_area(ctx, wy_rect{0.0f, 0.0f, 1.0f, 4.0f},
                                        std::numeric_limits<float>::quiet_NaN()) ==
                WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(wy_context_poll_events(ctx) == WY_OK);
  wy_context_destroy(ctx);
}

void TestReplay() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 200;
  config.height = 80;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node input = CreateTextInput(ctx);
  Capture capture;
  WY_TEST_CHECK(wy_node_on_event(ctx, input, WY_EVENT_MASK(WY_EVENT_TEXT_CANDIDATES), &OnEvent,
                                 &capture) == WY_OK);

  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "wenyi_ime_candidates_replay.jsonl";
  {
    std::ofstream out(path);
    out << "{\"type\":19,\"candidates\":[\"甲\",\"乙\",\"丙\"],\"candidate_count\":3,"
           "\"selected_candidate\":1}\n";
  }
  WY_TEST_CHECK(wy_context_replay_events(ctx, path.string().c_str()) == WY_OK);
  WY_TEST_CHECK(capture.count == 1);
  WY_TEST_CHECK_EQ(capture.type, WY_EVENT_TEXT_CANDIDATES);
  WY_TEST_CHECK(capture.text == "乙");
  WY_TEST_CHECK_EQ(capture.candidate_count, 3);
  WY_TEST_CHECK_EQ(capture.selected_candidate, 1);
  WY_TEST_CHECK(capture.candidates.size() == 3);
  std::error_code error;
  std::filesystem::remove(path, error);
  wy_context_destroy(ctx);
}

void TestSecureSuppression() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 200;
  config.height = 80;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  const wy_node input = wy_box_create(ctx, wy_context_root(ctx), &style);
  wy_a11y_info info = {};
  wy_a11y_info_init(&info);
  info.role = WY_A11Y_ROLE_TEXT_INPUT;
  info.flags = WY_A11Y_FOCUSABLE | WY_A11Y_SECURE;
  info.input_scope = WY_INPUT_SCOPE_PASSWORD;
  info.name = "password";
  WY_TEST_CHECK(wy_node_set_a11y(ctx, input, &info) == WY_OK);
  WY_TEST_CHECK(wy_node_set_focus(ctx, input, 1) == WY_OK);

  Capture capture;
  WY_TEST_CHECK(wy_node_on_event(
                    ctx, input,
                    WY_EVENT_MASK(WY_EVENT_TEXT_EDITING) | WY_EVENT_MASK(WY_EVENT_TEXT_CANDIDATES),
                    &OnEvent, &capture) == WY_OK);
  const char* candidates[] = {"secret", "hidden"};
  WY_TEST_CHECK(wy_context_inject_text_editing(ctx, "sec", 3, 3, 3, 0, 3) == WY_OK);
  WY_TEST_CHECK(wy_context_inject_text_candidates(ctx, candidates, 2, 0) == WY_OK);
  WY_TEST_CHECK(capture.count == 0);

  wy_buffer* events = nullptr;
  WY_TEST_CHECK(wy_context_dump_events(ctx, &events) == WY_OK);
  if (events != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(events, &size);
    const std::string json(data == nullptr ? "" : data, size);
    WY_TEST_CHECK(json.find("\"type\":9") == std::string::npos);
    WY_TEST_CHECK(json.find("\"type\":19") == std::string::npos);
    wy_buffer_release(events);
  }

  wy_buffer* a11y = nullptr;
  WY_TEST_CHECK(wy_context_dump_a11y(ctx, &a11y) == WY_OK);
  if (a11y != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(a11y, &size);
    const std::string json(data == nullptr ? "" : data, size);
    WY_TEST_CHECK(json.find("\"input_scope\":4") != std::string::npos);
    wy_buffer_release(a11y);
  }
  wy_context_destroy(ctx);
}

void TestComponentAutoImeState() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 240;
  config.height = 120;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = 20.0f;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = 30.0f;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 140.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 30.0f;
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 14.0f;
  text_style.line_height = 18.0f;
  text_style.wrap = 0;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_INPUT;
  desc.parent = wy_context_root(ctx);
  desc.style = &style;
  desc.text_style = &text_style;
  wy_component input = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &input), WY_OK);
  WY_TEST_CHECK(input != 0);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, "hello", 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_CARET, 5), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(!ctx->ime_area_valid);

  auto component_rect = [&](uint32_t prop) {
    wy_value value = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, input, prop, &value), WY_OK);
    WY_TEST_CHECK_EQ(value.kind, static_cast<uint32_t>(WY_VALUE_RECT));
    return value.rect;
  };

  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  wy_rect ime_area = component_rect(WY_PROP_IME_AREA);
  wy_rect caret_rect = component_rect(WY_PROP_CARET_RECT);
  WY_TEST_CHECK(ctx->ime_area_valid);
  WY_TEST_CHECK_EQ(ctx->ime_area_component, input);
  WY_TEST_CHECK(std::fabs(ctx->ime_area.x - ime_area.x) < 1e-4f);
  WY_TEST_CHECK(std::fabs(ctx->ime_area.y - ime_area.y) < 1e-4f);
  WY_TEST_CHECK(std::fabs(ctx->ime_area.w - ime_area.w) < 1e-4f);
  WY_TEST_CHECK(std::fabs(ctx->ime_area.h - ime_area.h) < 1e-4f);
  WY_TEST_CHECK(std::fabs(ctx->ime_caret_x - (caret_rect.x - ime_area.x)) < 1e-4f);

  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_CARET, 0), WY_OK);
  ime_area = component_rect(WY_PROP_IME_AREA);
  caret_rect = component_rect(WY_PROP_CARET_RECT);
  WY_TEST_CHECK(std::fabs(ctx->ime_area.x - ime_area.x) < 1e-4f);
  WY_TEST_CHECK(std::fabs(ctx->ime_caret_x - (caret_rect.x - ime_area.x)) < 1e-4f);

  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_BLUR, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(!ctx->ime_area_valid);
  WY_TEST_CHECK(ctx->ime_area_component == 0);

  // The explicit public API remains the owner for custom/legacy text inputs.
  WY_TEST_CHECK_EQ(wy_context_set_ime_area(ctx, wy_rect{1.0f, 2.0f, 3.0f, 4.0f}, 0.5f), WY_OK);
  WY_TEST_CHECK(ctx->ime_area_valid);
  WY_TEST_CHECK(ctx->ime_area_component == 0);
  WY_TEST_CHECK(std::fabs(ctx->ime_caret_x - 0.5f) < 1e-6f);
  wy_context_destroy(ctx);
}

void TestComponentAutoImeFontSize() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 240;
  config.height = 120;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  auto capture = std::make_unique<CapturePlatformAdapter>();
  CapturePlatformAdapter* platform = capture.get();
  ctx->platform = std::move(capture);
  ctx->native_window = reinterpret_cast<void*>(static_cast<uintptr_t>(0x1));
  ctx->text_input_running = false;

  auto create_editor = [&](uint32_t type, float x, float y, float width, float height,
                           float font_size) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.position = WY_POSITION_ABSOLUTE;
    style.left.kind = WY_LENGTH_PX;
    style.left.value = x;
    style.top.kind = WY_LENGTH_PX;
    style.top.value = y;
    style.width.kind = WY_LENGTH_PX;
    style.width.value = width;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = height;
    wy_text_style text_style = {};
    wy_text_style_init(&text_style);
    text_style.size = font_size;
    text_style.line_height = font_size * 1.2f;
    text_style.wrap = type == WY_TYPE_TEXT_AREA ? 1 : 0;
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = type;
    desc.parent = wy_context_root(ctx);
    desc.style = &style;
    desc.text_style = &text_style;
    wy_component component = 0;
    WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
    WY_TEST_CHECK(component != 0);
    if (component != 0) {
      WY_TEST_CHECK_EQ(wy_component_set_str(ctx, component, WY_PROP_TEXT, "abc", 3), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, component, WY_PROP_CARET, 3), WY_OK);
    }
    return component;
  };

  const wy_component input_a = create_editor(WY_TYPE_INPUT, 10.0f, 10.0f, 120.0f, 28.0f, 14.0f);
  const wy_component input_b = create_editor(WY_TYPE_INPUT, 10.0f, 50.0f, 120.0f, 34.0f, 21.0f);
  const wy_component area = create_editor(WY_TYPE_TEXT_AREA, 10.0f, 90.0f, 160.0f, 80.0f, 26.0f);
  if (input_a == 0 || input_b == 0 || area == 0) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(!ctx->ime_area_valid);
  WY_TEST_CHECK(ctx->ime_font_size == 0.0f);
  WY_TEST_CHECK_EQ(platform->area_calls, 0);

  // Focusing an input maps its logical layout font size next to the IME area.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input_a, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(ctx->ime_area_valid);
  WY_TEST_CHECK_EQ(ctx->ime_area_component, input_a);
  WY_TEST_CHECK(std::fabs(ctx->ime_font_size - 14.0f) < 1e-4f);
  WY_TEST_CHECK_EQ(platform->start_calls, 1);
  WY_TEST_CHECK_EQ(platform->area_calls, 1);
  WY_TEST_CHECK(std::fabs(platform->last_area.font_size - 14.0f) < 1e-4f);
  const int calls_after_focus = platform->area_calls;
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(platform->area_calls, calls_after_focus);

  // Text style size changes update the applied font after layout settles.
  wy_text_style updated_style = {};
  wy_text_style_init(&updated_style);
  updated_style.size = 18.0f;
  updated_style.line_height = 22.0f;
  updated_style.wrap = 0;
  const int calls_before_style = platform->area_calls;
  WY_TEST_CHECK_EQ(wy_component_set_text_style(ctx, input_a, &updated_style), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(platform->area_calls > calls_before_style);
  WY_TEST_CHECK(std::fabs(ctx->ime_font_size - 18.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(platform->last_area.font_size - 18.0f) < 1e-4f);

  updated_style.size = 19.0f;
  updated_style.line_height = 23.0f;
  const int calls_before_size_update = platform->area_calls;
  WY_TEST_CHECK_EQ(wy_component_set_text_style(ctx, input_a, &updated_style), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(platform->area_calls > calls_before_size_update);
  WY_TEST_CHECK(std::fabs(ctx->ime_font_size - 19.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(platform->last_area.font_size - 19.0f) < 1e-4f);

  // Switching focus stops the old editor and publishes the new font size in
  // the same placement call.
  const int stops_before_switch = platform->stop_calls;
  const int starts_before_switch = platform->start_calls;
  const int calls_before_switch = platform->area_calls;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input_b, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(platform->stop_calls, stops_before_switch + 1);
  WY_TEST_CHECK_EQ(platform->start_calls, starts_before_switch + 1);
  WY_TEST_CHECK_EQ(platform->area_calls, calls_before_switch + 1);
  WY_TEST_CHECK(std::fabs(ctx->ime_font_size - 21.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(platform->last_area.font_size - 21.0f) < 1e-4f);

  const int calls_before_area_focus = platform->area_calls;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(platform->area_calls > calls_before_area_focus);
  WY_TEST_CHECK(std::fabs(ctx->ime_font_size - 26.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(platform->last_area.font_size - 26.0f) < 1e-4f);

  // Explicit wy_context_set_ime_area ownership reports the platform default
  // font (zero). A later component caret publish reclaims ownership.
  WY_TEST_CHECK_EQ(wy_context_set_ime_area(ctx, wy_rect{5.0f, 6.0f, 30.0f, 12.0f}, 1.0f), WY_OK);
  WY_TEST_CHECK(ctx->ime_area_valid);
  WY_TEST_CHECK(ctx->ime_area_component == 0);
  WY_TEST_CHECK(ctx->ime_font_size == 0.0f);
  WY_TEST_CHECK(platform->last_area.font_size == 0.0f);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, area, WY_PROP_CARET, 0), WY_OK);
  WY_TEST_CHECK(ctx->ime_area_component == area);
  WY_TEST_CHECK(std::fabs(ctx->ime_font_size - 26.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(platform->last_area.font_size - 26.0f) < 1e-4f);

  // Blur clears the automatic font state so raw/custom text inputs use the
  // platform default.
  const int stops_before_blur = platform->stop_calls;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_BLUR, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(platform->stop_calls, stops_before_blur + 1);
  WY_TEST_CHECK(!ctx->ime_area_valid);
  WY_TEST_CHECK(ctx->ime_area_component == 0);
  WY_TEST_CHECK(ctx->ime_font_size == 0.0f);
  wy_text_style raw_style = {};
  wy_text_style_init(&raw_style);
  const wy_node raw_input = wy_text_create(ctx, wy_context_root(ctx), "raw", 3, &raw_style);
  WY_TEST_CHECK(raw_input != 0);
  wy_a11y_info raw_a11y = {};
  wy_a11y_info_init(&raw_a11y);
  raw_a11y.role = WY_A11Y_ROLE_TEXT_INPUT;
  raw_a11y.flags = WY_A11Y_FOCUSABLE;
  raw_a11y.name = "raw input";
  WY_TEST_CHECK_EQ(wy_node_set_a11y(ctx, raw_input, &raw_a11y), WY_OK);
  WY_TEST_CHECK_EQ(wy_node_set_focus(ctx, raw_input, 1), WY_OK);
  WY_TEST_CHECK(!ctx->ime_area_valid);
  WY_TEST_CHECK(ctx->ime_font_size == 0.0f);
  WY_TEST_CHECK_EQ(wy_context_set_ime_area(ctx, wy_rect{4.0f, 6.0f, 2.0f, 20.0f}, 1.0f), WY_OK);
  WY_TEST_CHECK(ctx->ime_area_component == 0);
  WY_TEST_CHECK(ctx->ime_font_size == 0.0f);
  WY_TEST_CHECK(platform->last_area.font_size == 0.0f);

  // Scale mapping matches the IME area height units: combined render scale
  // plus the logical/pixel window ratio only when the adapter reports logical
  // window coordinates.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input_b, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(std::fabs(ctx->ime_font_size - 21.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(platform->last_area.font_size - 21.0f) < 1e-4f);
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 200, 100, 300, 150, 1.5f), WY_OK);
  WY_TEST_CHECK(std::fabs(platform->last_area.font_size - 31.5f) < 1e-4f);
  WY_TEST_CHECK_EQ(wy_context_set_page_zoom(ctx, 2.0f), WY_OK);
  WY_TEST_CHECK(std::fabs(platform->last_area.font_size - 63.0f) < 1e-4f);
  WY_TEST_CHECK_EQ(wy_context_set_pinch_zoom(ctx, 0.5f), WY_OK);
  WY_TEST_CHECK(std::fabs(platform->last_area.font_size - 31.5f) < 1e-4f);
  WY_TEST_CHECK_EQ(wy_context_set_pinch_zoom(ctx, 1.0f), WY_OK);
  // Logical window coordinates: window_scale_y = logical / pixel = 200 / 300.
  ctx->window_pixel_coordinates = false;
  ctx->pixel_width = 250;
  ctx->pixel_height = 200;
  ctx->window_logical_width = 200;
  ctx->window_logical_height = 150;
  ctx->render_scale = 3.0f;
  WY_TEST_CHECK_EQ(wy_context_set_page_zoom(ctx, 4.0f), WY_OK);  // render_scale = 6
  const float expected_logical = 21.0f * 6.0f * (150.0f / 200.0f);
  WY_TEST_CHECK(std::fabs(platform->last_area.font_size - expected_logical) < 1e-3f);
  const float area_height_font =
      wenyi::MapImeRectToWindow(*ctx, wy_rect{0.0f, 0.0f, 0.0f, 21.0f}).height;
  WY_TEST_CHECK(std::fabs(platform->last_area.font_size - area_height_font) < 1e-4f);
  // Native physical-pixel coordinates ignore the logical/pixel window ratio.
  ctx->window_pixel_coordinates = true;
  WY_TEST_CHECK_EQ(wy_context_set_page_zoom(ctx, 2.0f), WY_OK);  // render_scale = 3
  WY_TEST_CHECK(std::fabs(platform->last_area.font_size - 63.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(ctx->ime_font_size - 21.0f) < 1e-4f);

  wy_context_destroy(ctx);
}

void TestNativePollBridge() {
  wy_platform_adapter adapter = {};
  adapter.struct_size = sizeof(adapter);
  adapter.abi_version = WY_VERSION_PACKED;
  adapter.id = "test-ime-platform";
  adapter.capabilities = WY_PLATFORM_CAPABILITY_IME | WY_PLATFORM_CAPABILITY_EVENTS;
  adapter.create = &FakeImeCreate;
  adapter.destroy = &FakeImeDestroy;
  adapter.poll_event = &FakeImePoll;
  adapter.start_text_input = &FakeImeStart;
  adapter.stop_text_input = &FakeImeStop;
  adapter.text_input_active = &FakeImeActive;
  adapter.set_text_input_area = &FakeImeSetArea;
  WY_TEST_CHECK(wy_register_platform_adapter(&adapter) == WY_OK);

  wy_config config = {};
  wy_config_init(&config);
  config.width = 200;
  config.height = 80;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.platform_id = "test-ime-platform";
  wy_context* ctx = nullptr;
  WY_TEST_CHECK(wy_context_create_ex(&config, &ctx) == WY_OK);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node input = CreateTextInput(ctx);
  Capture capture;
  WY_TEST_CHECK(wy_node_on_event(ctx, input, WY_EVENT_MASK(WY_EVENT_TEXT_CANDIDATES), &OnEvent,
                                 &capture) == WY_OK);
  WY_TEST_CHECK(ctx->platform != nullptr);
  if (ctx->platform != nullptr) {
    WY_TEST_CHECK(ctx->platform->initialize());
    WY_TEST_CHECK(wy_context_poll_events(ctx) == WY_OK);
    WY_TEST_CHECK(capture.count == 1);
    WY_TEST_CHECK_EQ(capture.type, WY_EVENT_TEXT_CANDIDATES);
    WY_TEST_CHECK(capture.text == "乙");
    WY_TEST_CHECK_EQ(capture.candidate_count, 3);
    WY_TEST_CHECK_EQ(capture.selected_candidate, 1);
    WY_TEST_CHECK(capture.candidates.size() == 3);
    if (capture.candidates.size() == 3) {
      WY_TEST_CHECK(capture.candidates[2] == "丙");
    }
  }
  wy_context_destroy(ctx);
}

}  // namespace

int main() {
  TestInjectionAndDump();
  TestReplay();
  TestSecureSuppression();
  TestComponentAutoImeState();
  TestComponentAutoImeFontSize();
  TestNativePollBridge();
  return wenyi_test::Failures() == 0 ? 0 : 1;
}
