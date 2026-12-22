// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <memory>
#include <string>

#include "adapters/platform_adapter.h"
#include "core/internal.h"
#include "core/window_internal.h"
#include "test_harness.h"
#include "wenyi/wenyi.h"

namespace {

struct FakeWindowState {
  int32_t logical_width = 320;
  int32_t logical_height = 200;
  int32_t pixel_width = 640;
  int32_t pixel_height = 400;
  float scale = 2.0f;
};

alignas(8) unsigned char g_window_token[8] = {};
FakeWindowState g_state;

class RecordingPlatformAdapter final : public wenyi::PlatformAdapter {
 public:
  explicit RecordingPlatformAdapter(bool a11y_available) : a11y_available_(a11y_available) {}

  const char* id() const override { return "recording"; }
  wenyi::PlatformKind kind() const override { return wenyi::PlatformKind::kNone; }
  bool available() const override { return true; }
  bool initialize() override { return true; }
  void shutdown() override {}

  void* create_window(const wenyi::PlatformWindowDesc& /*desc*/) override { return g_window_token; }
  void destroy_window(void* /*window*/) override { ++destroy_window_calls; }
  void set_window_title(void* /*window*/, const char* /*title*/) override {}
  void show_window(void* /*window*/, bool /*show*/) override {}
  void maximize_window(void* /*window*/) override {}
  void set_fullscreen(void* /*window*/, bool /*fullscreen*/) override {}
  bool resize_window(void* /*window*/, int32_t width, int32_t height) override {
    g_state.logical_width = width;
    g_state.logical_height = height;
    g_state.pixel_width = width * 2;
    g_state.pixel_height = height * 2;
    ++resize_calls;
    return true;
  }
  bool window_surface(void* /*window*/, wenyi::PlatformSurface* /*out*/) override { return false; }
  bool window_dpi(void* /*window*/, wenyi::PlatformDpi* out) override {
    if (out == nullptr) {
      return false;
    }
    out->scale = g_state.scale;
    out->pixel_width = g_state.pixel_width;
    out->pixel_height = g_state.pixel_height;
    out->logical_width = g_state.logical_width;
    out->logical_height = g_state.logical_height;
    return true;
  }
  bool window_minimized(void* /*window*/) override { return false; }
  void minimize_window(void* /*window*/) override { ++minimize_calls; }
  void restore_window(void* /*window*/) override { ++restore_calls; }
  uint32_t window_count() const override { return 1; }
  void* window_at(uint32_t /*index*/) const override { return g_window_token; }
  uint32_t display_count() const override { return 1; }
  bool display_info(uint32_t index, wenyi::PlatformDisplayInfo* out) const override {
    if (index != 0 || out == nullptr) {
      return false;
    }
    out->display = g_window_token;
    out->bounds = wenyi::PlatformRect{0.0f, 0.0f, 1920.0f, 1080.0f};
    out->work_area = wenyi::PlatformRect{0.0f, 0.0f, 1920.0f, 1040.0f};
    out->scale = g_state.scale;
    out->primary = true;
    return true;
  }
  bool window_display(void* /*window*/, wenyi::PlatformDisplayInfo* out) const override {
    return display_info(0, out);
  }
  bool poll_event(void* /*window*/, wenyi::PlatformEvent* out) override {
    if (events.empty() || out == nullptr) {
      return false;
    }
    *out = events.front();
    events.pop_front();
    return true;
  }
  bool start_text_input(void* /*window*/, int32_t /*input_scope*/, bool /*secure*/) override {
    return false;
  }
  void stop_text_input(void* /*window*/) override {}
  bool text_input_active(void* /*window*/) override { return false; }
  bool set_text_input_area(void* /*window*/, const wenyi::PlatformImeRect& /*rect*/,
                           int32_t /*cursor*/) override {
    return false;
  }

  bool a11y_available() const override { return a11y_available_; }
  bool a11y_attach(void* window, ::wy_context* context, void** bridge) override {
    if (!a11y_available_ || window == nullptr || context == nullptr || bridge == nullptr) {
      return false;
    }
    ++attach_calls;
    *bridge = this;
    return true;
  }
  void a11y_detach(void* bridge) override {
    if (bridge == this) {
      ++detach_calls;
    }
  }
  bool a11y_sync(void* bridge) override {
    if (bridge != this) {
      return false;
    }
    ++sync_calls;
    return true;
  }
  void a11y_notify_focus(void* bridge, uint64_t node) override {
    if (bridge == this) {
      ++focus_calls;
      last_focus = node;
    }
  }
  void a11y_notify_structure(void* bridge, uint64_t node) override {
    if (bridge == this) {
      ++structure_calls;
      last_structure = node;
    }
  }

  void Push(wenyi::PlatformEventType type) {
    wenyi::PlatformEvent event;
    event.type = type;
    event.window_width = g_state.logical_width;
    event.window_height = g_state.logical_height;
    event.scale = g_state.scale;
    events.push_back(event);
  }

  std::deque<wenyi::PlatformEvent> events;
  int attach_calls = 0;
  int detach_calls = 0;
  int sync_calls = 0;
  int focus_calls = 0;
  int structure_calls = 0;
  int resize_calls = 0;
  int minimize_calls = 0;
  int restore_calls = 0;
  int destroy_window_calls = 0;
  uint64_t last_focus = 0;
  uint64_t last_structure = 0;

 private:
  bool a11y_available_ = false;
};

void AttachManualWindow(wy_context* ctx, wy_window* window) {
  window->ctx = ctx;
  window->scene = ctx;
  ctx->window = window;
  ctx->app.windows.push_back(window);
}

wy_node CreateButton(wy_context* ctx, wy_node parent, const char* name) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = 10.0f;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = 10.0f;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 120.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 32.0f;
  const wy_node node = wy_box_create(ctx, parent, &style);
  wy_a11y_info info = {};
  wy_a11y_info_init(&info);
  info.role = WY_A11Y_ROLE_BUTTON;
  info.flags = WY_A11Y_FOCUSABLE;
  info.name = name;
  if (node == 0 || wy_node_set_a11y(ctx, node, &info) != WY_OK) {
    return 0;
  }
  return node;
}

void TestBridgeLifecycle() {
  wy_context ctx;
  auto adapter = std::make_unique<RecordingPlatformAdapter>(true);
  RecordingPlatformAdapter* recording = adapter.get();
  ctx.platform = std::move(adapter);
  const wy_node root = wy_box_create(&ctx, 0, nullptr);
  WY_TEST_CHECK(root != 0);

  auto* window = new wy_window();
  AttachManualWindow(&ctx, window);
  window->platform_window = g_window_token;
  window->logical_width = g_state.logical_width;
  window->logical_height = g_state.logical_height;

  WY_TEST_CHECK_EQ(wy_window_set_a11y_enabled(window, 1), WY_OK);
  WY_TEST_CHECK_EQ(recording->attach_calls, 1);
  WY_TEST_CHECK(ctx.a11y_bridge != nullptr);
  const int sync_after_attach = recording->sync_calls;
  WY_TEST_CHECK_EQ(wy_window_set_a11y_enabled(window, 1), WY_OK);
  WY_TEST_CHECK_EQ(recording->attach_calls, 1);
  WY_TEST_CHECK(recording->sync_calls >= sync_after_attach);

  const wy_node button = CreateButton(&ctx, root, "Bridge Button");
  WY_TEST_CHECK(button != 0);
  WY_TEST_CHECK(recording->structure_calls >= 1);
  WY_TEST_CHECK_EQ(recording->last_structure, button);

  WY_TEST_CHECK_EQ(wy_node_set_focus(&ctx, button, 1), WY_OK);
  WY_TEST_CHECK(recording->focus_calls >= 1);
  WY_TEST_CHECK_EQ(recording->last_focus, button);

  const int sync_before_resize = recording->sync_calls;
  WY_TEST_CHECK_EQ(wy_window_resize(window, 400, 300), WY_OK);
  WY_TEST_CHECK(recording->sync_calls > sync_before_resize);
  WY_TEST_CHECK_EQ(recording->resize_calls, 1);

  const int sync_before_focus_event = recording->sync_calls;
  recording->Push(wenyi::PlatformEventType::kWindowFocusGained);
  wy_window_event event = {};
  WY_TEST_CHECK_EQ(wy_window_poll_event(window, &event), WY_OK);
  WY_TEST_CHECK_EQ(event.type, WY_WINDOW_EVENT_FOCUS_GAINED);
  WY_TEST_CHECK(recording->sync_calls > sync_before_focus_event);

  const int sync_before_dpi = recording->sync_calls;
  g_state.scale = 1.5f;
  g_state.logical_width = 420;
  g_state.logical_height = 280;
  g_state.pixel_width = 630;
  g_state.pixel_height = 420;
  recording->Push(wenyi::PlatformEventType::kDpiChanged);
  WY_TEST_CHECK_EQ(wy_window_poll_event(window, &event), WY_OK);
  WY_TEST_CHECK_EQ(event.type, WY_WINDOW_EVENT_DPI_CHANGED);
  WY_TEST_CHECK(recording->sync_calls > sync_before_dpi);

  // Accessibility bounds use the combined device x page x pinch scale while the
  // node geometry stays in layout units.
  ctx.device_scale = 2.0f;
  ctx.page_zoom = 1.5f;
  ctx.pinch_zoom = 2.0f;
  ctx.render_scale = ctx.device_scale * ctx.page_zoom * ctx.pinch_zoom;
  wenyi::Node* button_node = wenyi::FindNode(&ctx, button);
  WY_TEST_CHECK(button_node != nullptr);
  if (button_node != nullptr) {
    button_node->layout = wy_rect{10.0f, 20.0f, 120.0f, 32.0f};
    const auto snapshot = wenyi::BuildA11ySnapshot(&ctx, 100.0f, 200.0f);
    const wenyi::A11ySnapshotNode* entry = wenyi::FindA11ySnapshotNode(*snapshot, button);
    WY_TEST_CHECK(entry != nullptr);
    if (entry != nullptr) {
      const wy_rect bounds = wenyi::A11yNodeBounds(*entry);
      WY_TEST_CHECK(std::fabs(bounds.x - 160.0f) < 1e-4f);
      WY_TEST_CHECK(std::fabs(bounds.y - 320.0f) < 1e-4f);
      WY_TEST_CHECK(std::fabs(bounds.w - 720.0f) < 1e-4f);
      WY_TEST_CHECK(std::fabs(bounds.h - 192.0f) < 1e-4f);
    }
  }
  ctx.device_scale = 1.0f;
  ctx.page_zoom = 1.0f;
  ctx.pinch_zoom = 1.0f;
  ctx.render_scale = 1.0f;

  const int sync_before_minimize = recording->sync_calls;
  WY_TEST_CHECK_EQ(wy_window_minimize(window), WY_OK);
  WY_TEST_CHECK(recording->sync_calls > sync_before_minimize);
  WY_TEST_CHECK_EQ(recording->minimize_calls, 1);
  WY_TEST_CHECK_EQ(wy_window_restore(window), WY_OK);
  WY_TEST_CHECK_EQ(recording->restore_calls, 1);

  WY_TEST_CHECK_EQ(wy_window_set_a11y_enabled(window, 0), WY_OK);
  WY_TEST_CHECK_EQ(recording->detach_calls, 1);
  WY_TEST_CHECK(ctx.a11y_bridge == nullptr);
  WY_TEST_CHECK_EQ(wy_window_set_a11y_enabled(window, 0), WY_OK);
  WY_TEST_CHECK_EQ(recording->detach_calls, 1);

  WY_TEST_CHECK_EQ(wy_window_set_a11y_enabled(window, 1), WY_OK);
  WY_TEST_CHECK_EQ(recording->attach_calls, 2);
  wy_window_destroy(window);
  WY_TEST_CHECK_EQ(recording->detach_calls, 2);
  WY_TEST_CHECK(recording->destroy_window_calls == 1);
  WY_TEST_CHECK(ctx.window == nullptr);
}

void TestUnsupportedBridge() {
  wy_context ctx;
  auto adapter = std::make_unique<RecordingPlatformAdapter>(false);
  RecordingPlatformAdapter* recording = adapter.get();
  ctx.platform = std::move(adapter);
  WY_TEST_CHECK(wy_box_create(&ctx, 0, nullptr) != 0);

  auto* window = new wy_window();
  AttachManualWindow(&ctx, window);
  window->platform_window = g_window_token;
  WY_TEST_CHECK_EQ(wy_window_set_a11y_enabled(window, 1), WY_ERR_UNSUPPORTED);
  WY_TEST_CHECK_EQ(recording->attach_calls, 0);
  WY_TEST_CHECK(ctx.a11y_bridge == nullptr);
  WY_TEST_CHECK_EQ(wy_window_set_a11y_enabled(window, 0), WY_OK);
  wy_window_destroy(window);
}

void TestInvalidArguments() {
  WY_TEST_CHECK_EQ(wy_window_set_a11y_enabled(nullptr, 1), WY_ERR_INVALID_HANDLE);
  wy_context ctx;
  auto* window = new wy_window();
  AttachManualWindow(&ctx, window);
  WY_TEST_CHECK_EQ(wy_window_set_a11y_enabled(window, 1), WY_ERR_UNSUPPORTED);
  wy_window_destroy(window);
}

}  // namespace

int main() {
  TestBridgeLifecycle();
  TestUnsupportedBridge();
  TestInvalidArguments();
  if (wenyi_test::Failures() != 0) {
    std::printf("%d check(s) failed\n", wenyi_test::Failures());
    return 1;
  }
  std::printf("a11y bridge contract ok\n");
  return 0;
}
