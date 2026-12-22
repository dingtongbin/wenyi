// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "adapters/platform_adapter.h"
#include "core/internal.h"
#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_backend.h"
#include "wenyi/wenyi_platform.h"

namespace {

extern "C" {

void* FakeBackendCreate(const wy_backend_config* config) {
  (void)config;
  return reinterpret_cast<void*>(static_cast<uintptr_t>(1));
}

void FakeBackendDestroy(void* handle) { (void)handle; }

int FakeBackendRenderSoftware(void* handle, const wy_backend_frame* frame) {
  if (handle == nullptr || frame == nullptr || frame->struct_size < sizeof(*frame) ||
      frame->abi_version != WY_VERSION_PACKED || frame->kind != WY_BACKEND_FRAME_SOFTWARE ||
      frame->pixels == nullptr || frame->commands != nullptr || frame->width <= 0 ||
      frame->height <= 0) {
    return 1;
  }
  auto* pixels = static_cast<uint8_t*>(frame->pixels);
  for (int32_t y = 0; y < frame->height; ++y) {
    for (int32_t x = 0; x < frame->width; ++x) {
      uint8_t* pixel = pixels + static_cast<size_t>(y) * frame->stride + static_cast<size_t>(x) * 4;
      pixel[0] = 240;
      pixel[1] = 20;
      pixel[2] = 30;
      pixel[3] = 255;
    }
  }
  return 0;
}

int FakeBackendAttachSurface(void* handle, const wy_backend_surface* surface) {
  if (handle == nullptr || surface == nullptr || surface->struct_size < sizeof(*surface) ||
      surface->native_window == nullptr) {
    return 1;
  }
  return 0;
}

void FakeBackendDetachSurface(void* handle, void* native_window) {
  (void)handle;
  (void)native_window;
}

int FakeBackendPresent(void* handle, const wy_backend_frame* frame,
                       const wy_backend_surface* surface) {
  if (handle == nullptr || frame == nullptr || surface == nullptr ||
      frame->kind != WY_BACKEND_FRAME_ACCELERATED || frame->pixels != nullptr ||
      frame->commands == nullptr || frame->command_count == 0 ||
      surface->native_window == nullptr) {
    return 1;
  }
  return 0;
}

void* FakePlatformCreate(const wy_platform_config* config) {
  (void)config;
  return reinterpret_cast<void*>(static_cast<uintptr_t>(2));
}

void FakePlatformDestroy(void* handle) { (void)handle; }

int FakePlatformCreateWindow(void* handle, const wy_platform_window_desc* desc,
                             wy_platform_window** out) {
  if (handle == nullptr || desc == nullptr || out == nullptr) {
    return 1;
  }
  *out = reinterpret_cast<wy_platform_window*>(static_cast<uintptr_t>(0x1234));
  return 0;
}

void FakePlatformDestroyWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
}

void FakePlatformSetTitle(void* handle, wy_platform_window* window, const char* title) {
  (void)handle;
  (void)window;
  (void)title;
}

void FakePlatformShowWindow(void* handle, wy_platform_window* window, int show) {
  (void)handle;
  (void)window;
  (void)show;
}

void FakePlatformMinimizeWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
}

void FakePlatformRestoreWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
}

void FakePlatformMaximizeWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
}

int FakePlatformWindowMinimized(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
  return 0;
}

void FakePlatformSetFullscreen(void* handle, wy_platform_window* window, int fullscreen) {
  (void)handle;
  (void)window;
  (void)fullscreen;
}

void FakePlatformResizeWindow(void* handle, wy_platform_window* window, int32_t width,
                              int32_t height) {
  (void)handle;
  (void)window;
  (void)width;
  (void)height;
}

int FakePlatformCreateSurface(void* handle, wy_platform_window* window, wy_native_surface* out) {
  if (handle == nullptr || window == nullptr || out == nullptr) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->window = window;
  out->width = 100;
  out->height = 50;
  out->scale = 1.25f;
  out->present_mode = WY_PRESENT_MODE_VSYNC;
  return 0;
}

void FakePlatformDestroySurface(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
}

uint32_t FakePlatformWindowCount(void* handle) {
  (void)handle;
  return 1;
}

wy_platform_window* FakePlatformWindowAt(void* handle, uint32_t index) {
  (void)handle;
  return index == 0 ? reinterpret_cast<wy_platform_window*>(static_cast<uintptr_t>(0x1234))
                    : nullptr;
}

uint32_t FakePlatformDisplayCount(void* handle) {
  (void)handle;
  return 1;
}

int FakePlatformDisplayInfo(void* handle, uint32_t index, wy_platform_display_info* out) {
  if (handle == nullptr || index != 0 || out == nullptr) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->display = reinterpret_cast<wy_platform_display*>(static_cast<uintptr_t>(0x55));
  out->bounds = wy_rect{0.0f, 0.0f, 1920.0f, 1080.0f};
  out->work_area = wy_rect{0.0f, 0.0f, 1920.0f, 1040.0f};
  out->scale = 1.25f;
  out->primary = 1;
  return 0;
}

int FakePlatformWindowDisplay(void* handle, wy_platform_window* window,
                              wy_platform_display_info* out) {
  (void)window;
  return FakePlatformDisplayInfo(handle, 0, out);
}

int FakePlatformWindowDpi(void* handle, wy_platform_window* window, wy_platform_dpi* out) {
  if (handle == nullptr || window == nullptr || out == nullptr) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->scale = 1.25f;
  out->pixel_width = 125;
  out->pixel_height = 62;
  return 0;
}

int FakePlatformPoll(void* handle, wy_platform_window* window, wy_platform_event* out) {
  if (handle == nullptr || window == nullptr || out == nullptr) {
    return 0;
  }
  out->struct_size = sizeof(*out);
  out->type = WY_PLATFORM_EVENT_KEY_DOWN;
  out->key = 65;
  out->modifiers = 1;
  out->timestamp = 1.5;
  return 1;
}

int FakePlatformStartTextInput(void* handle, wy_platform_window* window, int32_t input_scope,
                               uint32_t flags) {
  (void)handle;
  (void)window;
  (void)input_scope;
  (void)flags;
  return 1;
}

void FakePlatformStopTextInput(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
}

int FakePlatformTextInputActive(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
  return 1;
}

int FakePlatformSetTextInputArea(void* handle, wy_platform_window* window, const wy_rect* area,
                                 int32_t cursor) {
  (void)handle;
  (void)window;
  (void)area;
  (void)cursor;
  return 1;
}

}  // extern "C"

wy_render_backend_adapter MakeBackendAdapter() {
  wy_render_backend_adapter adapter = {};
  adapter.struct_size = sizeof(adapter);
  adapter.abi_version = WY_VERSION_PACKED;
  adapter.id = "test-c-backend";
  adapter.capabilities =
      WY_BACKEND_CAPABILITY_SOFTWARE | WY_BACKEND_CAPABILITY_ACCELERATED | WY_RENDER_CAP_2D;
  adapter.create = &FakeBackendCreate;
  adapter.destroy = &FakeBackendDestroy;
  adapter.render_software = &FakeBackendRenderSoftware;
  adapter.attach_surface = &FakeBackendAttachSurface;
  adapter.detach_surface = &FakeBackendDetachSurface;
  adapter.present = &FakeBackendPresent;
  return adapter;
}

wy_platform_adapter MakePlatformAdapter() {
  wy_platform_adapter adapter = {};
  adapter.struct_size = sizeof(adapter);
  adapter.abi_version = WY_VERSION_PACKED;
  adapter.id = "test-c-platform";
  adapter.capabilities = WY_PLATFORM_CAPABILITY_WINDOW | WY_PLATFORM_CAPABILITY_WINDOW_ENUMERATION |
                         WY_PLATFORM_CAPABILITY_SURFACE | WY_PLATFORM_CAPABILITY_DISPLAY |
                         WY_PLATFORM_CAPABILITY_IME | WY_PLATFORM_CAPABILITY_EVENTS;
  adapter.create = &FakePlatformCreate;
  adapter.destroy = &FakePlatformDestroy;
  adapter.create_window = &FakePlatformCreateWindow;
  adapter.destroy_window = &FakePlatformDestroyWindow;
  adapter.set_window_title = &FakePlatformSetTitle;
  adapter.show_window = &FakePlatformShowWindow;
  adapter.minimize_window = &FakePlatformMinimizeWindow;
  adapter.restore_window = &FakePlatformRestoreWindow;
  adapter.maximize_window = &FakePlatformMaximizeWindow;
  adapter.window_minimized = &FakePlatformWindowMinimized;
  adapter.set_fullscreen = &FakePlatformSetFullscreen;
  adapter.resize_window = &FakePlatformResizeWindow;
  adapter.create_surface = &FakePlatformCreateSurface;
  adapter.destroy_surface = &FakePlatformDestroySurface;
  adapter.window_count = &FakePlatformWindowCount;
  adapter.window_at = &FakePlatformWindowAt;
  adapter.display_count = &FakePlatformDisplayCount;
  adapter.display_info = &FakePlatformDisplayInfo;
  adapter.window_display = &FakePlatformWindowDisplay;
  adapter.window_dpi = &FakePlatformWindowDpi;
  adapter.poll_event = &FakePlatformPoll;
  adapter.start_text_input = &FakePlatformStartTextInput;
  adapter.stop_text_input = &FakePlatformStopTextInput;
  adapter.text_input_active = &FakePlatformTextInputActive;
  adapter.set_text_input_area = &FakePlatformSetTextInputArea;
  return adapter;
}

void TestRegistrationValidation() {
  wy_render_backend_adapter backend = MakeBackendAdapter();
  WY_TEST_CHECK(wy_register_render_backend_adapter(&backend) == WY_OK);
  WY_TEST_CHECK(wy_register_render_backend_adapter(&backend) == WY_ERR_INVALID_STATE);

  wy_render_backend_adapter invalid_abi = MakeBackendAdapter();
  invalid_abi.id = "bad-abi";
  invalid_abi.abi_version = 99;
  WY_TEST_CHECK(wy_register_render_backend_adapter(&invalid_abi) == WY_ERR_UNSUPPORTED);

  wy_render_backend_adapter missing_id = MakeBackendAdapter();
  missing_id.id = nullptr;
  WY_TEST_CHECK(wy_register_render_backend_adapter(&missing_id) == WY_ERR_INVALID_ARGUMENT);

  wy_render_backend_adapter missing_render = MakeBackendAdapter();
  missing_render.id = "missing-render";
  missing_render.render_software = nullptr;
  WY_TEST_CHECK(wy_register_render_backend_adapter(&missing_render) == WY_ERR_INVALID_ARGUMENT);

  wy_render_backend_adapter missing_present = MakeBackendAdapter();
  missing_present.id = "missing-present";
  missing_present.present = nullptr;
  WY_TEST_CHECK(wy_register_render_backend_adapter(&missing_present) == WY_ERR_INVALID_ARGUMENT);

  wy_render_backend_adapter no_tier = MakeBackendAdapter();
  no_tier.id = "no-tier";
  no_tier.capabilities = WY_RENDER_CAP_2D;
  WY_TEST_CHECK(wy_register_render_backend_adapter(&no_tier) == WY_ERR_INVALID_ARGUMENT);

  wy_platform_adapter platform = MakePlatformAdapter();
  WY_TEST_CHECK(wy_register_platform_adapter(&platform) == WY_OK);
  WY_TEST_CHECK(wy_register_platform_adapter(&platform) == WY_ERR_INVALID_STATE);

  wy_platform_adapter platform_bad_abi = MakePlatformAdapter();
  platform_bad_abi.id = "bad-platform-abi";
  platform_bad_abi.abi_version = 99;
  WY_TEST_CHECK(wy_register_platform_adapter(&platform_bad_abi) == WY_ERR_UNSUPPORTED);

  wy_platform_adapter platform_missing_id = MakePlatformAdapter();
  platform_missing_id.id = "";
  WY_TEST_CHECK(wy_register_platform_adapter(&platform_missing_id) == WY_ERR_INVALID_ARGUMENT);

  wy_platform_adapter platform_incomplete = MakePlatformAdapter();
  platform_incomplete.id = "incomplete-platform";
  platform_incomplete.show_window = nullptr;
  WY_TEST_CHECK(wy_register_platform_adapter(&platform_incomplete) == WY_ERR_INVALID_ARGUMENT);
}

wy_context* CreateWith(const wy_config& config, wy_status expected) {
  wy_context* ctx = nullptr;
  const wy_status status = wy_context_create_ex(&config, &ctx);
  WY_TEST_CHECK_EQ(status, expected);
  return ctx;
}

void TestExplicitSelection() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 24;
  config.headless = 1;

  config.backend_id = "software";
  wy_context* ctx = CreateWith(config, WY_OK);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx != nullptr) {
    wy_info info = {};
    WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
    WY_TEST_CHECK(std::string_view(info.backend_id) == "software");
    WY_TEST_CHECK(std::string_view(info.platform_id) == "headless");
    WY_TEST_CHECK_EQ(info.renderer, WY_RENDERER_SOFTWARE);
    wy_context_destroy(ctx);
  }

  config.backend_id = "test-c-backend";
  config.allow_software_fallback = 0;
  ctx = CreateWith(config, WY_OK);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx != nullptr) {
    wy_info info = {};
    WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
    WY_TEST_CHECK(std::string_view(info.backend_id) == "test-c-backend");
    WY_TEST_CHECK_EQ(info.renderer, WY_RENDERER_GPU);
    WY_TEST_CHECK((info.capabilities & WY_RENDER_CAP_2D) != 0);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    wy_image* image = nullptr;
    WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
    if (image != nullptr) {
      uint32_t width = 0;
      uint32_t height = 0;
      uint32_t stride = 0;
      const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
      WY_TEST_CHECK(pixels != nullptr && width == 32 && height == 24);
      if (pixels != nullptr && width > 0 && height > 0) {
        WY_TEST_CHECK(pixels[0] == 240 && pixels[1] == 20 && pixels[2] == 30);
      }
      wy_image_release(image);
    }
    wy_context_destroy(ctx);
  }

  config.backend_id = "missing-backend";
  ctx = CreateWith(config, WY_ERR_UNSUPPORTED);
  WY_TEST_CHECK(ctx == nullptr);

  config.backend_id = "software";
  config.platform_id = "test-c-platform";
  ctx = CreateWith(config, WY_OK);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx != nullptr) {
    wy_info info = {};
    WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
    WY_TEST_CHECK(std::string_view(info.platform_id) == "test-c-platform");
    WY_TEST_CHECK(ctx->platform != nullptr);
    if (ctx->platform != nullptr) {
      WY_TEST_CHECK(ctx->platform->initialize());
      wenyi::PlatformWindowDesc desc;
      desc.title = "c platform test";
      desc.width = 100;
      desc.height = 50;
      void* window = ctx->platform->create_window(desc);
      WY_TEST_CHECK(window != nullptr);
      WY_TEST_CHECK(ctx->platform->window_count() == 1);
      WY_TEST_CHECK(ctx->platform->window_at(0) == window);
      wenyi::PlatformSurface surface;
      WY_TEST_CHECK(ctx->platform->window_surface(window, &surface));
      WY_TEST_CHECK(surface.window != nullptr && surface.width == 100 && surface.height == 50);
      WY_TEST_CHECK(surface.scale == 1.25f);
      wenyi::PlatformDpi dpi;
      WY_TEST_CHECK(ctx->platform->window_dpi(window, &dpi));
      WY_TEST_CHECK(dpi.scale == 1.25f && dpi.pixel_width == 125 && dpi.pixel_height == 62);
      wenyi::PlatformDisplayInfo display;
      WY_TEST_CHECK(ctx->platform->display_count() == 1);
      WY_TEST_CHECK(ctx->platform->display_info(0, &display));
      WY_TEST_CHECK(display.work_area.width == 1920.0f && display.work_area.height == 1040.0f);
      WY_TEST_CHECK(display.scale == 1.25f && display.primary);
      WY_TEST_CHECK(ctx->platform->start_text_input(window, WY_INPUT_SCOPE_TEXT, false));
      WY_TEST_CHECK(ctx->platform->text_input_active(window));
      wenyi::PlatformImeRect area;
      area.x = 1.0f;
      area.y = 2.0f;
      area.width = 3.0f;
      area.height = 4.0f;
      WY_TEST_CHECK(ctx->platform->set_text_input_area(window, area, 0));
      ctx->platform->stop_text_input(window);
      ctx->platform->destroy_surface(surface.window);
      wenyi::PlatformEvent event;
      WY_TEST_CHECK(ctx->platform->poll_event(window, &event));
      WY_TEST_CHECK(event.type == wenyi::PlatformEventType::kKeyDown);
      WY_TEST_CHECK(event.key == 65);
      WY_TEST_CHECK(event.timestamp_ns == 1500000000ull);
      ctx->platform->destroy_window(window);
      ctx->platform->shutdown();
    }
    wy_context_destroy(ctx);
  }

  config.platform_id = "missing-platform";
  ctx = CreateWith(config, WY_ERR_UNSUPPORTED);
  WY_TEST_CHECK(ctx == nullptr);

  config.platform_id = nullptr;
  config.backend_id = nullptr;
  config.renderer = WY_RENDERER_NULL;
  ctx = CreateWith(config, WY_OK);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx != nullptr) {
    wy_info info = {};
    WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
    WY_TEST_CHECK(std::string_view(info.backend_id) == "null");
    WY_TEST_CHECK_EQ(info.renderer, WY_RENDERER_NULL);
    WY_TEST_CHECK_EQ(info.capabilities, 0u);
    wy_context_destroy(ctx);
  }
}

void TestTruncatedConfig() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 24;
  config.headless = 1;
  config.struct_size = static_cast<uint32_t>(offsetof(wy_config, platform_id));
  wy_context* ctx = CreateWith(config, WY_OK);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx != nullptr) {
    wy_info info = {};
    WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
    WY_TEST_CHECK(std::string_view(info.platform_id) == "headless");
    WY_TEST_CHECK(std::string_view(info.backend_id) == "software");
    wy_context_destroy(ctx);
  }
}

void TestExplicitGpuFallback() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 24;
  config.headless = 1;
  config.renderer = WY_RENDERER_GPU;
  config.gpu_driver = "wenyi-does-not-exist";
  config.allow_software_fallback = 1;
  wy_context* ctx = CreateWith(config, WY_OK);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx != nullptr) {
    wy_info info = {};
    WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
    WY_TEST_CHECK(std::string_view(info.backend_id) == "software");
    WY_TEST_CHECK_EQ(info.software_fallback, 1);
    wy_context_destroy(ctx);
  }
  config.allow_software_fallback = 0;
  WY_TEST_CHECK(wy_context_create(&config) == nullptr);

  config.renderer = WY_RENDERER_AUTO;
  config.backend_id = "gpu";
  config.gpu_driver = "wenyi-does-not-exist";
  config.allow_software_fallback = 1;
  ctx = CreateWith(config, WY_OK);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx != nullptr) {
    wy_info info = {};
    WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
    WY_TEST_CHECK(std::string_view(info.backend_id) == "software");
    WY_TEST_CHECK_EQ(info.software_fallback, 1);
    wy_context_destroy(ctx);
  }
}

void TestAutoSelection() {
  // Headless AUTO remains deterministic software, even when fallback is
  // disabled and the host has an available GPU.
  {
    wy_config config = {};
    wy_config_init(&config);
    config.width = 32;
    config.height = 24;
    config.headless = 1;
    config.allow_software_fallback = 0;
    wy_context* ctx = CreateWith(config, WY_OK);
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      wy_info info = {};
      WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
      WY_TEST_CHECK(std::string_view(info.backend_id) == "software");
      WY_TEST_CHECK_EQ(info.renderer, WY_RENDERER_SOFTWARE);
      WY_TEST_CHECK_EQ(info.software_fallback, 0);
      WY_TEST_CHECK(std::string_view(info.driver) == "software");
      wy_context_destroy(ctx);
    }
  }

  // Non-headless AUTO selects software fallback when the requested GPU driver
  // is unavailable and fallback is allowed, and installs a fallback backend.
  {
    wy_config config = {};
    wy_config_init(&config);
    config.width = 32;
    config.height = 24;
    config.headless = 0;
    config.platform_id = "test-c-platform";
    config.gpu_driver = "wenyi-does-not-exist";
    config.allow_software_fallback = 1;
    wy_context* ctx = CreateWith(config, WY_OK);
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      wy_info info = {};
      WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
      WY_TEST_CHECK(std::string_view(info.backend_id) == "software");
      WY_TEST_CHECK_EQ(info.renderer, WY_RENDERER_SOFTWARE);
      WY_TEST_CHECK_EQ(info.software_fallback, 1);
      WY_TEST_CHECK(std::string_view(info.platform_id) == "test-c-platform");
      WY_TEST_CHECK(ctx->fallback_backend != nullptr);
      wy_context_destroy(ctx);
    }
  }

  // Non-headless AUTO rejects an unavailable GPU when fallback is disabled,
  // matching explicit GPU mode.
  {
    wy_config config = {};
    wy_config_init(&config);
    config.width = 32;
    config.height = 24;
    config.headless = 0;
    config.platform_id = "test-c-platform";
    config.gpu_driver = "wenyi-does-not-exist";
    config.allow_software_fallback = 0;
    wy_context* ctx = CreateWith(config, WY_ERR_UNSUPPORTED);
    WY_TEST_CHECK(ctx == nullptr);
  }

  // Explicit SOFTWARE is unchanged for non-headless contexts: it stays
  // software and never reports GPU fallback.
  {
    wy_config config = {};
    wy_config_init(&config);
    config.width = 32;
    config.height = 24;
    config.headless = 0;
    config.platform_id = "test-c-platform";
    config.renderer = WY_RENDERER_SOFTWARE;
    wy_context* ctx = CreateWith(config, WY_OK);
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      wy_info info = {};
      WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
      WY_TEST_CHECK(std::string_view(info.backend_id) == "software");
      WY_TEST_CHECK_EQ(info.renderer, WY_RENDERER_SOFTWARE);
      WY_TEST_CHECK_EQ(info.software_fallback, 0);
      wy_context_destroy(ctx);
    }
  }
}

}  // namespace

int main() {
  TestRegistrationValidation();
  TestExplicitSelection();
  TestTruncatedConfig();
  TestExplicitGpuFallback();
  TestAutoSelection();
  return wenyi_test::Failures() == 0 ? 0 : 1;
}
