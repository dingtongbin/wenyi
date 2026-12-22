// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_backend.h"
#include "wenyi/wenyi_platform.h"

namespace {

constexpr uintptr_t kWindowToken = 0x1001;
constexpr uintptr_t kSurfaceToken = 0x2002;

struct FakeState {
  uint32_t supported_modes = (1u << WY_PRESENT_MODE_VSYNC) | (1u << WY_PRESENT_MODE_MAILBOX);
  int create = 0;
  int destroy = 0;
  int create_window = 0;
  int destroy_window = 0;
  int create_surface = 0;
  int destroy_surface = 0;
  int attach = 0;
  int present = 0;
  int detach = 0;
  int query = 0;
  int last_window_present_mode = WY_PRESENT_MODE_DEFAULT;
  int last_surface_present_mode = -1;
  uint32_t last_frames_in_flight = 0;
  int last_present_mode = -1;
  uint32_t last_present_frames_in_flight = 0;
};

FakeState g_state;

void* WindowToken() { return reinterpret_cast<void*>(kWindowToken); }
void* SurfaceToken() { return reinterpret_cast<void*>(kSurfaceToken); }

extern "C" {

void* FakePlatformCreate(const wy_platform_config* config) {
  (void)config;
  ++g_state.create;
  return &g_state;
}

void FakePlatformDestroy(void* handle) {
  (void)handle;
  ++g_state.destroy;
}

int FakeCreateWindow(void* handle, const wy_platform_window_desc* desc, wy_platform_window** out) {
  if (handle == nullptr || desc == nullptr || out == nullptr) {
    return 1;
  }
  ++g_state.create_window;
  g_state.last_window_present_mode = desc->present_mode;
  *out = reinterpret_cast<wy_platform_window*>(WindowToken());
  return 0;
}

void FakeDestroyWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
  ++g_state.destroy_window;
}

void FakeSetTitle(void*, wy_platform_window*, const char*) {}
void FakeShow(void*, wy_platform_window*, int) {}
void FakeMinimize(void*, wy_platform_window*) {}
void FakeRestore(void*, wy_platform_window*) {}
void FakeMaximize(void*, wy_platform_window*) {}
int FakeMinimized(void*, wy_platform_window*) { return 0; }
void FakeFullscreen(void*, wy_platform_window*, int) {}
void FakeResize(void*, wy_platform_window*, int32_t, int32_t) {}

int FakeCreateSurface(void* handle, wy_platform_window* window, wy_native_surface* out) {
  if (handle == nullptr || window == nullptr || out == nullptr) {
    return 1;
  }
  ++g_state.create_surface;
  out->struct_size = sizeof(*out);
  out->window = SurfaceToken();
  out->display = nullptr;
  out->width = 96;
  out->height = 64;
  out->scale = 1.0f;
  out->present_mode = g_state.last_window_present_mode;
  return 0;
}

void FakeDestroySurface(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
  ++g_state.destroy_surface;
}

uint32_t FakeWindowCount(void*) { return 1; }
wy_platform_window* FakeWindowAt(void*, uint32_t index) {
  return index == 0 ? reinterpret_cast<wy_platform_window*>(WindowToken()) : nullptr;
}

uint32_t FakeDisplayCount(void*) { return 1; }

int FakeDisplayInfo(void*, uint32_t index, wy_platform_display_info* out) {
  if (index != 0 || out == nullptr) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->display = nullptr;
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

int FakeWindowDpi(void*, wy_platform_window*, wy_platform_dpi* out) {
  if (out == nullptr) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->scale = 1.0f;
  out->pixel_width = 96;
  out->pixel_height = 64;
  out->logical_width = 96;
  out->logical_height = 64;
  return 0;
}

int FakePoll(void*, wy_platform_window*, wy_platform_event*) { return 0; }

int FakeQueryPresentMode(void*, wy_platform_window*, int32_t present_mode) {
  if (present_mode < WY_PRESENT_MODE_DEFAULT || present_mode > WY_PRESENT_MODE_IMMEDIATE) {
    return 0;
  }
  return (g_state.supported_modes & (1u << present_mode)) != 0 ? 1 : 0;
}

void* FakeBackendCreate(const wy_backend_config* config) {
  (void)config;
  return &g_state;
}

void FakeBackendDestroy(void* handle) { (void)handle; }

int FakeBackendRenderSoftware(void*, const wy_backend_frame*) { return 1; }

int FakeBackendQueryPresentMode(void*, void* native_window, int32_t present_mode) {
  if (native_window == nullptr || present_mode < WY_PRESENT_MODE_DEFAULT ||
      present_mode > WY_PRESENT_MODE_IMMEDIATE) {
    return 0;
  }
  ++g_state.query;
  return (g_state.supported_modes & (1u << present_mode)) != 0 ? 1 : 0;
}

int FakeBackendAttach(void*, const wy_backend_surface* surface) {
  if (surface == nullptr || surface->struct_size < sizeof(*surface) ||
      surface->native_window == nullptr) {
    return 1;
  }
  ++g_state.attach;
  g_state.last_surface_present_mode = surface->present_mode;
  g_state.last_frames_in_flight = surface->max_frames_in_flight;
  return 0;
}

void FakeBackendDetach(void*, void* native_window) {
  if (native_window != nullptr) {
    ++g_state.detach;
  }
}

int FakeBackendPresent(void*, const wy_backend_frame* frame, const wy_backend_surface* surface) {
  if (frame == nullptr || surface == nullptr) {
    return 1;
  }
  ++g_state.present;
  g_state.last_present_mode = surface->present_mode;
  g_state.last_present_frames_in_flight = surface->max_frames_in_flight;
  return 0;
}

}  // extern "C"

wy_platform_adapter MakePlatformAdapter() {
  wy_platform_adapter adapter = {};
  adapter.struct_size = sizeof(adapter);
  adapter.abi_version = WY_VERSION_PACKED;
  adapter.id = "fake-present-platform";
  adapter.capabilities = WY_PLATFORM_CAPABILITY_WINDOW | WY_PLATFORM_CAPABILITY_WINDOW_ENUMERATION |
                         WY_PLATFORM_CAPABILITY_SURFACE | WY_PLATFORM_CAPABILITY_DISPLAY |
                         WY_PLATFORM_CAPABILITY_EVENTS | WY_PLATFORM_CAPABILITY_PRESENT_MODE;
  adapter.create = &FakePlatformCreate;
  adapter.destroy = &FakePlatformDestroy;
  adapter.create_window = &FakeCreateWindow;
  adapter.destroy_window = &FakeDestroyWindow;
  adapter.set_window_title = &FakeSetTitle;
  adapter.show_window = &FakeShow;
  adapter.minimize_window = &FakeMinimize;
  adapter.restore_window = &FakeRestore;
  adapter.maximize_window = &FakeMaximize;
  adapter.window_minimized = &FakeMinimized;
  adapter.set_fullscreen = &FakeFullscreen;
  adapter.resize_window = &FakeResize;
  adapter.create_surface = &FakeCreateSurface;
  adapter.destroy_surface = &FakeDestroySurface;
  adapter.window_count = &FakeWindowCount;
  adapter.window_at = &FakeWindowAt;
  adapter.display_count = &FakeDisplayCount;
  adapter.display_info = &FakeDisplayInfo;
  adapter.window_display = &FakeWindowDisplay;
  adapter.window_dpi = &FakeWindowDpi;
  adapter.poll_event = &FakePoll;
  adapter.query_present_mode = &FakeQueryPresentMode;
  return adapter;
}

wy_render_backend_adapter MakeBackendAdapter() {
  wy_render_backend_adapter adapter = {};
  adapter.struct_size = sizeof(adapter);
  adapter.abi_version = WY_VERSION_PACKED;
  adapter.id = "fake-present-backend";
  adapter.capabilities = WY_BACKEND_CAPABILITY_ACCELERATED | WY_RENDER_CAP_PRESENT;
  adapter.create = &FakeBackendCreate;
  adapter.destroy = &FakeBackendDestroy;
  adapter.render_software = &FakeBackendRenderSoftware;
  adapter.attach_surface = &FakeBackendAttach;
  adapter.detach_surface = &FakeBackendDetach;
  adapter.present = &FakeBackendPresent;
  adapter.present_mode_supported = &FakeBackendQueryPresentMode;
  return adapter;
}

wy_context* CreateContext(int32_t present_mode, uint8_t max_frames_in_flight, uint32_t max_fps) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 96;
  config.height = 64;
  config.headless = 1;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  config.platform_id = "fake-present-platform";
  config.backend_id = "fake-present-backend";
  config.present_mode = present_mode;
  config.max_frames_in_flight = max_frames_in_flight;
  config.max_fps = max_fps;
  wy_context* ctx = nullptr;
  if (wy_context_create_ex(&config, &ctx) != WY_OK) {
    return nullptr;
  }
  return ctx;
}

wy_status CreateWindow(wy_context* ctx, int32_t present_mode, wy_window** out) {
  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.width = 96;
  desc.height = 64;
  desc.hidden = 1;
  desc.present_mode = present_mode;
  return wy_window_create(ctx, &desc, out);
}

void BuildScene(wy_context* ctx) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.background = wy_color{20, 30, 40, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &style);
  wy_context_commit(ctx, WY_COMMIT_FORCE);
}

void TestDefaults() {
  wy_config config = {};
  wy_config_init(&config);
  WY_TEST_CHECK_EQ(config.present_mode, static_cast<int32_t>(WY_PRESENT_MODE_DEFAULT));
  WY_TEST_CHECK_EQ(config.max_frames_in_flight, 2);

  wy_surface_desc surface = {};
  wy_surface_desc_init(&surface);
  WY_TEST_CHECK_EQ(surface.present_mode, static_cast<int32_t>(WY_PRESENT_MODE_DEFAULT));

  wy_window_desc window = {};
  wy_window_desc_init(&window, sizeof(window));
  WY_TEST_CHECK_EQ(window.present_mode, static_cast<int32_t>(WY_PRESENT_MODE_DEFAULT));

  config.present_mode = 9;
  wy_context* ctx = nullptr;
  WY_TEST_CHECK(wy_context_create_ex(&config, &ctx) == WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(ctx == nullptr);

  wy_config_init(&config);
  config.max_frames_in_flight = 4;
  WY_TEST_CHECK(wy_context_create_ex(&config, &ctx) == WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(ctx == nullptr);
}

void TestConfigInheritanceAndQuery() {
  g_state = FakeState{};
  wy_context* ctx = CreateContext(WY_PRESENT_MODE_MAILBOX, 3, 0);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  BuildScene(ctx);
  wy_window* window = nullptr;
  WY_TEST_CHECK(wy_window_create(ctx, nullptr, &window) == WY_ERR_INVALID_ARGUMENT);
  const wy_status created = CreateWindow(ctx, WY_PRESENT_MODE_DEFAULT, &window);
  WY_TEST_CHECK(created == WY_OK && window != nullptr);
  WY_TEST_CHECK(g_state.create_window == 1);
  WY_TEST_CHECK(g_state.last_window_present_mode == WY_PRESENT_MODE_MAILBOX);
  WY_TEST_CHECK(g_state.attach == 1);
  WY_TEST_CHECK(g_state.last_surface_present_mode == WY_PRESENT_MODE_MAILBOX);
  WY_TEST_CHECK(g_state.last_frames_in_flight == 3);

  int32_t selected = -1;
  WY_TEST_CHECK(wy_window_get_present_mode(window, &selected) == WY_OK);
  WY_TEST_CHECK(selected == WY_PRESENT_MODE_MAILBOX);
  uint8_t supported = 0;
  WY_TEST_CHECK(wy_window_query_present_mode(window, WY_PRESENT_MODE_MAILBOX, &supported) == WY_OK);
  WY_TEST_CHECK(supported == 1);
  WY_TEST_CHECK(wy_window_query_present_mode(window, WY_PRESENT_MODE_IMMEDIATE, &supported) ==
                WY_OK);
  WY_TEST_CHECK(supported == 0);
  WY_TEST_CHECK(g_state.query > 0);

  WY_TEST_CHECK(wy_context_present(ctx) == WY_OK);
  WY_TEST_CHECK(g_state.present == 1);
  WY_TEST_CHECK(g_state.last_present_mode == WY_PRESENT_MODE_MAILBOX);
  WY_TEST_CHECK(g_state.last_present_frames_in_flight == 3);
  wy_present_stats stats = {};
  wy_present_stats_init(&stats);
  WY_TEST_CHECK(wy_context_get_present_stats(ctx, &stats) == WY_OK);
  WY_TEST_CHECK(stats.present_mode == WY_PRESENT_MODE_MAILBOX);
  WY_TEST_CHECK(stats.frames_in_flight_limit == 3);

  wy_window_destroy(window);
  WY_TEST_CHECK(g_state.detach == 1);
  wy_context_destroy(ctx);
  WY_TEST_CHECK(g_state.destroy == 1);
}

void TestUnsupportedExplicitMode() {
  g_state = FakeState{};
  g_state.supported_modes = 1u << WY_PRESENT_MODE_VSYNC;
  wy_context* ctx = CreateContext(WY_PRESENT_MODE_DEFAULT, 2, 0);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  BuildScene(ctx);
  wy_window* window = nullptr;
  const wy_status status = CreateWindow(ctx, WY_PRESENT_MODE_IMMEDIATE, &window);
  WY_TEST_CHECK(status == WY_ERR_UNSUPPORTED);
  WY_TEST_CHECK(window == nullptr);
  WY_TEST_CHECK(g_state.attach == 0);
  WY_TEST_CHECK(std::strstr(wy_context_last_error(ctx), "present mode") != nullptr);

  WY_TEST_CHECK(CreateWindow(ctx, WY_PRESENT_MODE_VSYNC, &window) == WY_OK);
  WY_TEST_CHECK(window != nullptr);
  WY_TEST_CHECK(g_state.attach == 1);
  wy_window_destroy(window);
  wy_context_destroy(ctx);
}

void TestDefaultSelectsVsync() {
  g_state = FakeState{};
  wy_context* ctx = CreateContext(WY_PRESENT_MODE_DEFAULT, 0, 0);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  BuildScene(ctx);
  wy_window* window = nullptr;
  WY_TEST_CHECK(CreateWindow(ctx, WY_PRESENT_MODE_DEFAULT, &window) == WY_OK);
  WY_TEST_CHECK(g_state.last_surface_present_mode == WY_PRESENT_MODE_VSYNC);
  int32_t selected = -1;
  WY_TEST_CHECK(wy_window_get_present_mode(window, &selected) == WY_OK);
  WY_TEST_CHECK(selected == WY_PRESENT_MODE_VSYNC);
  // VSYNC is display-paced: one frame in flight, not the generic 2-frame bound.
  WY_TEST_CHECK(g_state.last_frames_in_flight == 1);
  wy_window_destroy(window);
  wy_context_destroy(ctx);
}

void TestPacing() {
  g_state = FakeState{};
  wy_context* ctx = CreateContext(WY_PRESENT_MODE_DEFAULT, 2, 200);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  BuildScene(ctx);
  wy_window* window = nullptr;
  WY_TEST_CHECK(CreateWindow(ctx, WY_PRESENT_MODE_DEFAULT, &window) == WY_OK);
  for (int frame = 0; frame < 4; ++frame) {
    WY_TEST_CHECK(wy_context_present(ctx) == WY_OK);
  }
  wy_present_stats stats = {};
  wy_present_stats_init(&stats);
  WY_TEST_CHECK(wy_context_get_present_stats(ctx, &stats) == WY_OK);
  WY_TEST_CHECK(stats.pacing_sleeps >= 2);
  WY_TEST_CHECK(stats.pacing_sleep_us >= 8000);
  wy_window_destroy(window);
  wy_context_destroy(ctx);
}

}  // namespace

int main() {
  wy_platform_adapter platform = MakePlatformAdapter();
  wy_render_backend_adapter backend = MakeBackendAdapter();
  WY_TEST_CHECK(wy_register_platform_adapter(&platform) == WY_OK);
  WY_TEST_CHECK(wy_register_render_backend_adapter(&backend) == WY_OK);

  TestDefaults();
  TestConfigInheritanceAndQuery();
  TestUnsupportedExplicitMode();
  TestDefaultSelectsVsync();
  TestPacing();

  if (wenyi_test::Failures() != 0) {
    std::fprintf(stderr, "present mode contract failures: %d\n", wenyi_test::Failures());
    return 1;
  }
  std::printf(
      "present mode contract: default/config inheritance, mailbox, explicit unsupported, "
      "frames-in-flight and max_fps pacing ok\n");
  return 0;
}
