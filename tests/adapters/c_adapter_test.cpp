// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_backend.h"
#include "wenyi/wenyi_platform.h"

namespace {

struct BackendState {
  int32_t render_calls = 0;
  int32_t last_width = 0;
  int32_t last_height = 0;
};

struct PlatformState {
  int32_t create_calls = 0;
  int32_t destroy_calls = 0;
};

void* CreateBackend(const wy_backend_config* config) {
  (void)config;
  return new (std::nothrow) BackendState();
}

void DestroyBackend(void* handle) { delete static_cast<BackendState*>(handle); }

int RenderBackendSoftware(void* handle, const wy_backend_frame* frame) {
  if (handle == nullptr || frame == nullptr || frame->pixels == nullptr ||
      frame->kind != WY_BACKEND_FRAME_SOFTWARE || frame->commands != nullptr) {
    return 1;
  }
  auto* state = static_cast<BackendState*>(handle);
  ++state->render_calls;
  state->last_width = frame->width;
  state->last_height = frame->height;
  std::memset(frame->pixels, 0x20, static_cast<size_t>(frame->stride) * frame->height);
  return 0;
}

void* CreatePlatform(const wy_platform_config* config) {
  (void)config;
  return new (std::nothrow) PlatformState();
}

void DestroyPlatform(void* handle) { delete static_cast<PlatformState*>(handle); }

int PollPlatform(void* handle, wy_platform_window* window, wy_platform_event* out) {
  (void)window;
  if (handle == nullptr || out == nullptr) {
    return 0;
  }
  auto* state = static_cast<PlatformState*>(handle);
  if (state->create_calls++ != 0) {
    return 0;
  }
  out->struct_size = sizeof(*out);
  out->type = WY_PLATFORM_EVENT_POINTER_MOVE;
  out->x = 3.0f;
  out->y = 4.0f;
  return 1;
}

wy_platform_adapter MakePlatformAdapter() {
  wy_platform_adapter adapter = {};
  adapter.struct_size = sizeof(adapter);
  adapter.abi_version = WY_VERSION_PACKED;
  adapter.id = "c-test-platform";
  adapter.capabilities = WY_PLATFORM_CAPABILITY_EVENTS;
  adapter.create = CreatePlatform;
  adapter.destroy = DestroyPlatform;
  adapter.poll_event = PollPlatform;
  return adapter;
}

wy_render_backend_adapter MakeBackendAdapter() {
  wy_render_backend_adapter adapter = {};
  adapter.struct_size = sizeof(adapter);
  adapter.abi_version = WY_VERSION_PACKED;
  adapter.id = "c-test-backend";
  adapter.capabilities = WY_BACKEND_CAPABILITY_SOFTWARE | WY_RENDER_CAP_2D;
  adapter.create = CreateBackend;
  adapter.destroy = DestroyBackend;
  adapter.render_software = RenderBackendSoftware;
  return adapter;
}

bool Check(bool condition, const char* label) {
  if (!condition) {
    std::fprintf(stderr, "c adapter check failed: %s\n", label);
  }
  return condition;
}

}  // namespace

int main() {
  wy_platform_adapter platform = MakePlatformAdapter();
  wy_render_backend_adapter backend = MakeBackendAdapter();
  bool ok = true;

  ok = Check(wy_register_platform_adapter(&platform) == WY_OK, "register platform") && ok;
  ok = Check(wy_register_render_backend_adapter(&backend) == WY_OK, "register backend") && ok;
  ok = Check(wy_register_platform_adapter(&platform) == WY_ERR_INVALID_STATE,
             "duplicate platform") &&
       ok;
  ok = Check(wy_register_render_backend_adapter(&backend) == WY_ERR_INVALID_STATE,
             "duplicate backend") &&
       ok;

  wy_platform_adapter bad_platform = platform;
  bad_platform.id = "bad-platform";
  bad_platform.abi_version = 0;
  ok = Check(wy_register_platform_adapter(&bad_platform) == WY_ERR_UNSUPPORTED,
             "platform ABI mismatch") &&
       ok;
  wy_render_backend_adapter bad_backend = backend;
  bad_backend.id = "bad-backend";
  bad_backend.abi_version = 0;
  ok = Check(wy_register_render_backend_adapter(&bad_backend) == WY_ERR_UNSUPPORTED,
             "backend ABI mismatch") &&
       ok;

  wy_platform_adapter incomplete_clipboard = platform;
  incomplete_clipboard.id = "incomplete-clipboard";
  incomplete_clipboard.capabilities |= WY_PLATFORM_CAPABILITY_CLIPBOARD;
  ok = Check(wy_register_platform_adapter(&incomplete_clipboard) == WY_ERR_INVALID_ARGUMENT,
             "clipboard group incomplete") &&
       ok;
  wy_platform_adapter incomplete_dialog = platform;
  incomplete_dialog.id = "incomplete-dialog";
  incomplete_dialog.capabilities |= WY_PLATFORM_CAPABILITY_FILE_DIALOG;
  ok = Check(wy_register_platform_adapter(&incomplete_dialog) == WY_ERR_INVALID_ARGUMENT,
             "file dialog group incomplete") &&
       ok;
  wy_platform_adapter incomplete_message = platform;
  incomplete_message.id = "incomplete-message";
  incomplete_message.capabilities |= WY_PLATFORM_CAPABILITY_MESSAGE_DIALOG;
  ok = Check(wy_register_platform_adapter(&incomplete_message) == WY_ERR_INVALID_ARGUMENT,
             "message dialog group incomplete") &&
       ok;
  wy_platform_adapter incomplete_drop = platform;
  incomplete_drop.id = "incomplete-drop";
  incomplete_drop.capabilities = WY_PLATFORM_CAPABILITY_DRAG_DROP;
  incomplete_drop.poll_event = nullptr;
  ok = Check(wy_register_platform_adapter(&incomplete_drop) == WY_ERR_INVALID_ARGUMENT,
             "drag drop group incomplete") &&
       ok;

  wy_platform_adapter incomplete_present = platform;
  incomplete_present.id = "incomplete-present";
  incomplete_present.capabilities |= WY_PLATFORM_CAPABILITY_PRESENT_MODE;
  ok = Check(wy_register_platform_adapter(&incomplete_present) == WY_ERR_INVALID_ARGUMENT,
             "present mode group incomplete") &&
       ok;

  wy_config config = {};
  wy_config_init(&config);
  config.width = 96;
  config.height = 64;
  config.headless = 1;
  config.platform_id = "c-test-platform";
  config.backend_id = "c-test-backend";
  wy_context* ctx = nullptr;
  ok = Check(wy_context_create_ex(&config, &ctx) == WY_OK && ctx != nullptr,
             "explicit C adapters") &&
       ok;
  if (ctx != nullptr) {
    wy_info info = {};
    info.struct_size = sizeof(info);
    ok = Check(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK, "get info") && ok;
    ok = Check(info.platform_id != nullptr && std::strcmp(info.platform_id, "c-test-platform") == 0,
               "selected platform id") &&
         ok;
    ok = Check(info.backend_id != nullptr && std::strcmp(info.backend_id, "c-test-backend") == 0,
               "selected backend id") &&
         ok;
    ok = Check((info.capabilities & WY_RENDER_CAP_2D) != 0, "backend capability") && ok;

    wy_context_commit(ctx, WY_COMMIT_FORCE);
    wy_image* image = nullptr;
    ok = Check(wy_context_capture(ctx, &image) == WY_OK && image != nullptr, "capture") && ok;
    if (image != nullptr) {
      uint32_t width = 0;
      uint32_t height = 0;
      uint32_t stride = 0;
      const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
      ok = Check(pixels != nullptr && width == 96 && height == 64 && stride >= 96 * 4,
                 "capture dimensions") &&
           ok;
      wy_image_release(image);
    }
    wy_context_destroy(ctx);
  }

  config.backend_id = "missing-backend";
  wy_context* missing = nullptr;
  ok = Check(wy_context_create_ex(&config, &missing) == WY_ERR_UNSUPPORTED && missing == nullptr,
             "missing backend") &&
       ok;
  config.backend_id = nullptr;
  config.platform_id = "missing-platform";
  ok = Check(wy_context_create_ex(&config, &missing) == WY_ERR_UNSUPPORTED && missing == nullptr,
             "missing platform") &&
       ok;

  if (ok) {
    std::printf("c adapters: registration, selection, render and error paths ok\n");
    return 0;
  }
  return 1;
}
