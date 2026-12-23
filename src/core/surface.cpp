// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <chrono>
#include <new>
#include <thread>

#include "adapters/platform_adapter.h"
#include "core/events_internal.h"
#include "core/internal.h"
#include "render/render_backend.h"

struct wy_surface {
  wy_context* ctx = nullptr;
  void* native_window = nullptr;
  void* native_display = nullptr;
  void* platform_window = nullptr;
  int32_t width = 0;
  int32_t height = 0;
  int32_t present_mode = WY_PRESENT_MODE_DEFAULT;
};

namespace wenyi {
namespace {

void RecordRasterTime(wy_context* ctx, std::chrono::steady_clock::time_point begin,
                      std::chrono::steady_clock::time_point end) {
  ctx->stats.raster_us = TimingMicros(end - begin);
  ctx->stats.timing_capabilities |= WY_TIMING_CAP_CPU_RASTER;
}

uint64_t SteadyNanoseconds(std::chrono::steady_clock::time_point value) {
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(value.time_since_epoch()).count());
}

// Application pacing is a deadline, not an unconditional sleep: a blocking
// present that already consumed the frame budget leaves no remaining wait.
void PacePresent(wy_context* ctx, uint64_t* next_ns) {
  if (ctx->config.max_fps == 0) {
    ctx->pacing_valid = false;
    *next_ns = 0;
    return;
  }
  const uint64_t period_ns = std::max<uint64_t>(1, 1000000000ull / ctx->config.max_fps);
  auto now = std::chrono::steady_clock::now();
  uint64_t now_ns = SteadyNanoseconds(now);
  if (ctx->pacing_valid && ctx->pacing_next_ns > now_ns) {
    const auto deadline =
        std::chrono::steady_clock::time_point(std::chrono::nanoseconds(ctx->pacing_next_ns));
    std::this_thread::sleep_until(deadline);
    const uint64_t after_ns = SteadyNanoseconds(std::chrono::steady_clock::now());
    if (after_ns > now_ns) {
      ++ctx->present_stats.pacing_sleeps;
      ctx->present_stats.pacing_sleep_us += (after_ns - now_ns) / 1000;
    }
    now_ns = after_ns;
  }
  *next_ns = now_ns + period_ns;
}

}  // namespace

int32_t ResolvePresentMode(const wy_context* ctx, int32_t requested, bool gpu) {
  int32_t mode = requested;
  if (mode == WY_PRESENT_MODE_DEFAULT && ctx != nullptr) {
    mode = ctx->config.present_mode;
  }
  if (!ValidPresentMode(mode)) {
    mode = WY_PRESENT_MODE_DEFAULT;
  }
  if (mode == WY_PRESENT_MODE_DEFAULT && gpu) {
    // The GPU backend's documented default is VSYNC; reporting it explicitly
    // keeps mode selection deterministic and observable.
    mode = WY_PRESENT_MODE_VSYNC;
  }
  return mode;
}

uint32_t ResolveMaxFramesInFlight(const wy_context* ctx) {
  uint32_t limit = ctx != nullptr ? ctx->config.max_frames_in_flight : 0;
  if (limit == 0) {
    limit = kDefaultFramesInFlight;
  }
  return std::min<uint32_t>(limit, kMaxFramesInFlight);
}

// A blocking VSYNC present already paces the loop to the display. Keeping more
// than one frame in flight adds a queue the compositor can stall on without
// increasing throughput, and on the measured Intel/Vulkan host it produced a
// 13-24 ms submit tail. Other modes keep the configured bound because they are
// throughput-oriented and do not block on vblank.
uint32_t ResolveEffectiveFramesInFlight(const wy_context* ctx, int32_t present_mode) {
  if (present_mode == WY_PRESENT_MODE_DEFAULT || present_mode == WY_PRESENT_MODE_VSYNC) {
    return 1;
  }
  return ResolveMaxFramesInFlight(ctx);
}

void ResizeSurfaceSize(wy_surface* surface, int32_t width, int32_t height) {
  if (surface == nullptr || width <= 0 || height <= 0) {
    return;
  }
  surface->width = width;
  surface->height = height;
}

wy_status CreateSurfaceForWindow(wy_context* ctx, void* native_window, void* native_display,
                                 void* platform_window, int32_t width, int32_t height,
                                 int32_t present_mode, wy_surface** out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = nullptr;
  if (ctx == nullptr || native_window == nullptr || width <= 0 || height <= 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (!ValidPresentMode(present_mode)) {
    SetError(ctx, WY_ERR_INVALID_ARGUMENT, "surface present mode is invalid");
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (ctx->backend == nullptr) {
    return WY_ERR_INVALID_STATE;
  }
  const bool gpu = ctx->backend->kind() == wenyi::RenderBackendKind::kGpu;
  if (!gpu) {
    if (ctx->null_renderer) {
      SetError(ctx, WY_ERR_UNSUPPORTED, "the null renderer has no presentation surface");
      return WY_ERR_UNSUPPORTED;
    }
    if (ctx->platform == nullptr || !ctx->platform->software_present_available()) {
      SetError(ctx, WY_ERR_UNSUPPORTED, "software presentation is not available");
      return WY_ERR_UNSUPPORTED;
    }
  }
  const int32_t resolved_mode = ResolvePresentMode(ctx, present_mode, gpu);
  wenyi::SurfaceNative native;
  native.window = native_window;
  native.display = native_display;
  native.width = width;
  native.height = height;
  native.scale = ctx->device_scale;
  native.present_mode = resolved_mode;
  native.max_frames_in_flight = ResolveEffectiveFramesInFlight(ctx, resolved_mode);
  if (gpu) {
    if (!ctx->backend->supports_present_mode(ctx, native, resolved_mode)) {
      SetError(ctx, WY_ERR_UNSUPPORTED,
               "the render backend or display does not support the requested present mode");
      return WY_ERR_UNSUPPORTED;
    }
  } else {
    if (!ctx->platform->initialize()) {
      SetError(ctx, WY_ERR_UNSUPPORTED, "platform initialization failed");
      return WY_ERR_UNSUPPORTED;
    }
    if (!ctx->platform->present_mode_supported(
            platform_window != nullptr ? platform_window : native_window, resolved_mode)) {
      SetError(ctx, WY_ERR_UNSUPPORTED,
               "the platform presentation path does not support the requested present mode");
      return WY_ERR_UNSUPPORTED;
    }
  }
  ctx->last_error.clear();
  ctx->last_error_status = WY_OK;
  if (gpu && !ctx->backend->attach_surface(ctx, native)) {
    if (ctx->last_error.empty()) {
      SetError(ctx, WY_ERR_GPU, "failed to attach GPU surface");
    }
    return ctx->last_error_status != WY_OK ? ctx->last_error_status : WY_ERR_GPU;
  }
  wy_surface* surface = new (std::nothrow) wy_surface();
  if (surface == nullptr) {
    if (gpu) {
      ctx->backend->detach_surface(ctx, native_window);
    }
    SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to allocate surface");
    return WY_ERR_OUT_OF_MEMORY;
  }
  surface->ctx = ctx;
  surface->native_window = native_window;
  surface->native_display = native_display;
  surface->platform_window = platform_window;
  surface->width = width;
  surface->height = height;
  surface->present_mode = resolved_mode;
  *out = surface;
  return WY_OK;
}

}  // namespace wenyi

extern "C" {

wy_status wy_surface_create_ex(wy_context* ctx, const wy_surface_desc* desc, wy_surface** out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = nullptr;
  if (ctx == nullptr || desc == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (desc->struct_size != 0 && desc->struct_size < sizeof(*desc)) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "surface descriptor is truncated");
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (desc->native_window == nullptr || desc->width <= 0 || desc->height <= 0) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "surface window/size is invalid");
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_surface* surface = nullptr;
  const wy_status status =
      wenyi::CreateSurfaceForWindow(ctx, desc->native_window, desc->native_display, nullptr,
                                    desc->width, desc->height, desc->present_mode, &surface);
  if (status != WY_OK) {
    return status;
  }
  ctx->native_window = desc->native_window;
  if (ctx->platform != nullptr) {
    ctx->platform->initialize();
    wenyi::SetPlatformTextInputFocus(ctx, true);
  }
  *out = surface;
  return WY_OK;
}

wy_surface* wy_surface_create(wy_context* ctx, const wy_surface_desc* desc) {
  wy_surface* surface = nullptr;
  return wy_surface_create_ex(ctx, desc, &surface) == WY_OK ? surface : nullptr;
}

wy_status wy_surface_resize(wy_surface* surface, int32_t width, int32_t height) {
  if (surface == nullptr || surface->ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (width <= 0 || height <= 0) {
    wenyi::SetError(surface->ctx, WY_ERR_INVALID_ARGUMENT, "surface size is invalid");
    return WY_ERR_INVALID_ARGUMENT;
  }
  surface->width = width;
  surface->height = height;
  return wy_context_resize(surface->ctx, width, height, width, height, 1.0f);
}

wy_status wy_present(wy_context* ctx, wy_surface* surface) {
  if (ctx == nullptr || surface == nullptr || surface->ctx != ctx) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (ctx->backend == nullptr) {
    wenyi::SetError(ctx, WY_ERR_INVALID_STATE, "context has no render backend");
    return WY_ERR_INVALID_STATE;
  }
  if (ctx->frame == nullptr || ctx->dirty) {
    if (wy_context_commit(ctx, WY_COMMIT_FORCE) == 0) {
      wenyi::SetError(ctx, WY_ERR_INVALID_STATE, "no frame is available for present");
      return WY_ERR_INVALID_STATE;
    }
  }
  // Present stages are measured independently for this present call. Display
  // wait is a separate stage, never folded into encode or submit.
  const auto present_begin = std::chrono::steady_clock::now();
  ctx->stats.raster_us = 0;
  ctx->stats.encode_us = 0;
  ctx->stats.submit_us = 0;
  ctx->stats.present_wait_us = 0;
  ctx->stats.gpu_wait_us = 0;
  ctx->stats.gpu_us = 0;
  ctx->stats.gpu_timing_valid = 0;
  ctx->stats.command_acquire_us = 0;
  ctx->stats.present_tile_blits = 0;
  ctx->stats.frame_target_reused = 0;
  ctx->stats.timing_capabilities &=
      ~(WY_TIMING_CAP_CPU_RASTER | WY_TIMING_CAP_CPU_ENCODE | WY_TIMING_CAP_CPU_SUBMIT |
        WY_TIMING_CAP_PRESENT_WAIT | WY_TIMING_CAP_GPU_WAIT | WY_TIMING_CAP_GPU_TIMESTAMP);
  uint64_t next_present_ns = 0;
  wenyi::PacePresent(ctx, &next_present_ns);
  ++ctx->present_stats.present_attempts;
  wenyi::SurfaceNative native;
  native.window = surface->native_window;
  native.display = surface->native_display;
  native.width = surface->width;
  native.height = surface->height;
  native.scale = ctx->device_scale;
  native.present_mode = surface->present_mode;
  native.max_frames_in_flight = wenyi::ResolveEffectiveFramesInFlight(ctx, surface->present_mode);
  native.public_surface = surface;
  if (ctx->backend->kind() == wenyi::RenderBackendKind::kGpu) {
    if (!ctx->backend->present(ctx, *ctx->frame, native)) {
      wenyi::SetError(ctx, WY_ERR_GPU, "GPU presentation failed");
      return WY_ERR_GPU;
    }
    ctx->gpu_frame = true;
    ctx->software_fallback_active = false;
  } else {
    if (ctx->platform == nullptr || !ctx->platform->software_present_available()) {
      wenyi::SetError(ctx, WY_ERR_UNSUPPORTED, "software presentation is not available");
      return WY_ERR_UNSUPPORTED;
    }
    void* platform_window =
        surface->platform_window != nullptr ? surface->platform_window : surface->native_window;
    if (ctx->platform->window_minimized(platform_window)) {
      return WY_OK;
    }
    const auto raster_begin = std::chrono::steady_clock::now();
    wenyi::Image& image = ctx->software_image;
    bool rendered = ctx->backend->render(ctx, *ctx->frame, &image);
    if (!rendered && ctx->fallback_backend != nullptr) {
      rendered = ctx->fallback_backend->render(ctx, *ctx->frame, &image);
    }
    wenyi::RecordRasterTime(ctx, raster_begin, std::chrono::steady_clock::now());
    if (!rendered || image.rgba.empty()) {
      wenyi::SetError(ctx, WY_ERR_INVALID_STATE, "no renderer backend could draw the frame");
      return WY_ERR_INVALID_STATE;
    }
    // A software frame that the damage-aware path proved unchanged is already
    // present in the window. Do not pay for another full-frame blit and window
    // update. Repeated explicit presents of the same legacy tile frame keep the
    // historical present behavior.
    if (ctx->damage_rects.empty() && ctx->software_frame.skip_present && image.width > 0 &&
        image.height > 0) {
      ctx->gpu_frame = false;
      ctx->software_fallback_active = ctx->gpu;
      ctx->pacing_next_ns = next_present_ns;
      ctx->pacing_valid = ctx->config.max_fps != 0;
      return WY_OK;
    }
    if (!ctx->platform->present_software_rects(
            surface->native_window, image.rgba.data(), static_cast<int32_t>(image.width),
            static_cast<int32_t>(image.height), static_cast<int32_t>(image.stride),
            ctx->damage_rects.data(), static_cast<uint32_t>(ctx->damage_rects.size()))) {
      wenyi::SetError(ctx, WY_ERR_UNSUPPORTED, "software presentation failed");
      return WY_ERR_UNSUPPORTED;
    }
    ++ctx->present_stats.software_presents;
    ++ctx->present_stats.present_frames;
    ctx->gpu_frame = false;
    ctx->software_fallback_active = ctx->gpu;
  }
  ctx->pacing_next_ns = next_present_ns;
  ctx->pacing_valid = ctx->config.max_fps != 0;
  ctx->present_stats.present_mode = static_cast<uint32_t>(surface->present_mode);
  ctx->present_stats.frames_in_flight_limit =
      ctx->backend->kind() == wenyi::RenderBackendKind::kGpu ? native.max_frames_in_flight : 0;
  ctx->present_stats.timing_capabilities = ctx->stats.timing_capabilities;
  const auto present_end = std::chrono::steady_clock::now();
  wenyi::RecordPresentHistory(ctx, wenyi::TimingMicros(present_end - present_begin));
  return WY_OK;
}

wy_status wy_surface_query_present_mode(wy_surface* surface, int32_t mode, uint8_t* out_supported) {
  if (surface == nullptr || surface->ctx == nullptr || out_supported == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_supported = 0;
  if (!wenyi::ValidPresentMode(mode)) {
    wenyi::SetError(surface->ctx, WY_ERR_INVALID_ARGUMENT, "present mode is invalid");
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_context* ctx = surface->ctx;
  if (ctx->backend == nullptr) {
    return WY_ERR_INVALID_STATE;
  }
  if (ctx->backend->kind() == wenyi::RenderBackendKind::kGpu) {
    wenyi::SurfaceNative native;
    native.window = surface->native_window;
    native.display = surface->native_display;
    native.width = surface->width;
    native.height = surface->height;
    native.scale = ctx->device_scale;
    native.present_mode = mode;
    *out_supported = ctx->backend->supports_present_mode(ctx, native, mode) ? 1 : 0;
    return WY_OK;
  }
  if (ctx->platform == nullptr) {
    return WY_OK;
  }
  *out_supported =
      ctx->platform->present_mode_supported(
          surface->platform_window != nullptr ? surface->platform_window : surface->native_window,
          mode)
          ? 1
          : 0;
  return WY_OK;
}

wy_status wy_surface_get_present_mode(wy_surface* surface, int32_t* out_mode) {
  if (surface == nullptr || surface->ctx == nullptr || out_mode == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_mode = surface->present_mode;
  return WY_OK;
}

void wy_surface_destroy(wy_surface* surface) {
  if (surface == nullptr) {
    return;
  }
  if (surface->ctx != nullptr) {
    const bool owns_platform_window = surface->ctx->native_window == surface->native_window ||
                                      (surface->platform_window != nullptr &&
                                       surface->ctx->native_window == surface->platform_window);
    if (owns_platform_window) {
      if (surface->ctx->platform != nullptr) {
        wenyi::SetPlatformTextInputFocus(surface->ctx, false);
      }
      surface->ctx->native_window = nullptr;
    }
    if (surface->ctx->backend != nullptr && surface->native_window != nullptr &&
        surface->ctx->backend->kind() == wenyi::RenderBackendKind::kGpu) {
      surface->ctx->backend->detach_surface(surface->ctx, surface->native_window);
    }
    if (surface->ctx->platform != nullptr) {
      surface->ctx->platform->destroy_surface(surface->native_window);
    }
  }
  delete surface;
}

}  // extern "C"
