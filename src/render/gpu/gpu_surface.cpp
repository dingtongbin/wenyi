// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/gpu/gpu_renderer.h"

#if defined(WY_HAVE_SDL_GPU)

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

#include "gpu_internal.h"
#include "gpu_tile.h"

namespace wenyi {
namespace {

struct OutputPlan {
  SDL_GPUSwapchainComposition composition = SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
  int mode = 0;
  bool hdr = false;
};

bool PlanOutput(int32_t color_space, OutputPlan* plan) {
  switch (color_space) {
    case WY_OUTPUT_COLOR_SPACE_AUTO:
    case WY_OUTPUT_COLOR_SPACE_SDR_SRGB:
      plan->composition = SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
      plan->mode = 0;
      plan->hdr = false;
      return true;
    case WY_OUTPUT_COLOR_SPACE_DISPLAY_P3:
      // SDL3 exposes SDR, SDR-linear, extended-linear and HDR10 compositions;
      // none of them is a Display P3 10-bit composition. Extended-linear is
      // scRGB-style output, not a P3 signal, so it must not be accepted as P3.
      return false;
    case WY_OUTPUT_COLOR_SPACE_HDR10_PQ:
      plan->composition = SDL_GPU_SWAPCHAINCOMPOSITION_HDR10_ST2084;
      plan->mode = 1;
      plan->hdr = true;
      return true;
    default:
      // SDL3 has no HLG swapchain composition; an explicit HLG request must
      // fail rather than silently degrade to SDR.
      return false;
  }
}

bool MapPresentMode(int32_t present_mode, SDL_GPUPresentMode* out) {
  if (out == nullptr) {
    return false;
  }
  switch (present_mode) {
    case WY_PRESENT_MODE_DEFAULT:
    case WY_PRESENT_MODE_VSYNC:
      *out = SDL_GPU_PRESENTMODE_VSYNC;
      return true;
    case WY_PRESENT_MODE_MAILBOX:
      *out = SDL_GPU_PRESENTMODE_MAILBOX;
      return true;
    case WY_PRESENT_MODE_IMMEDIATE:
      *out = SDL_GPU_PRESENTMODE_IMMEDIATE;
      return true;
    default:
      return false;
  }
}

bool EnsureFramesInFlight(gpu::GpuState& state, uint32_t limit) {
  const uint32_t bounded = std::min<uint32_t>(std::max<uint32_t>(limit, 1), 3);
  if (state.allowed_frames_in_flight == bounded) {
    return true;
  }
  if (!SDL_SetGPUAllowedFramesInFlight(state.device, bounded)) {
    return false;
  }
  state.allowed_frames_in_flight = bounded;
  state.frames_in_flight = bounded;
  return true;
}

// Blits every valid tile into `destination` using the retained tile rects. This
// is the one direct tile composition path and it is only valid for a 1:1 frame
// and swapchain; a scaled swapchain uses the full-frame scaled blit instead so
// tile seams are never sampled independently.
bool BlitTilesTo(gpu::GpuState& state, SDL_GPUCommandBuffer* command, SDL_GPUTexture* destination,
                 uint32_t destination_width, uint32_t destination_height,
                 uint32_t* blit_count = nullptr) {
  if (blit_count != nullptr) {
    *blit_count = 0;
  }
  if (command == nullptr || destination == nullptr) {
    return false;
  }
  const uint32_t source_width =
      state.frame_width > 0 ? static_cast<uint32_t>(state.frame_width) : destination_width;
  const uint32_t source_height =
      state.frame_height > 0 ? static_cast<uint32_t>(state.frame_height) : destination_height;
  if (source_width == 0 || source_height == 0 || destination_width != source_width ||
      destination_height != source_height) {
    return false;
  }
  for (const gpu::TileEntry& entry : state.tile_entries) {
    if (!entry.valid || entry.texture == nullptr) {
      return false;
    }
    SDL_GPUBlitInfo blit = {};
    blit.source.texture = entry.texture;
    // Tile textures carry a one-pixel replicate border; compose only the
    // content rectangle so the destination stays exactly 1:1.
    blit.source.x = 1;
    blit.source.y = 1;
    blit.source.w = entry.width;
    blit.source.h = entry.height;
    blit.destination.texture = destination;
    blit.destination.x = static_cast<int>(entry.x);
    blit.destination.y = static_cast<int>(entry.y);
    blit.destination.w = static_cast<int>(entry.width);
    blit.destination.h = static_cast<int>(entry.height);
    blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
    blit.filter = SDL_GPU_FILTER_NEAREST;
    blit.flip_mode = SDL_FLIP_NONE;
    blit.cycle = false;
    SDL_BlitGPUTexture(command, &blit);
    if (blit_count != nullptr) {
      ++*blit_count;
    }
  }
  return true;
}

}  // namespace

bool GpuSupportsPresentMode(wy_context* ctx, void* native_window, int32_t present_mode) {
  if (ctx == nullptr || native_window == nullptr || !ValidPresentMode(present_mode)) {
    return false;
  }
  gpu::GpuState& state = gpu::State();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (!gpu::PrepareDevice(state, ctx->gpu_driver.c_str())) {
    return false;
  }
  if (present_mode == WY_PRESENT_MODE_DEFAULT) {
    return true;
  }
  SDL_GPUPresentMode sdl_mode = SDL_GPU_PRESENTMODE_VSYNC;
  if (!MapPresentMode(present_mode, &sdl_mode)) {
    return false;
  }
  SDL_Window* window = static_cast<SDL_Window*>(native_window);
  const bool claimed = state.surface_windows.find(window) != state.surface_windows.end();
  if (!claimed && !SDL_ClaimWindowForGPUDevice(state.device, window)) {
    return false;
  }
  const bool supported = SDL_WindowSupportsGPUPresentMode(state.device, window, sdl_mode);
  if (!claimed) {
    // A capability query must not keep the window claimed; attach_surface owns
    // the claim/release lifecycle.
    SDL_ReleaseWindowFromGPUDevice(state.device, window);
  }
  return supported;
}

bool GpuEnsureFramesInFlight(wy_context* ctx, uint32_t max_frames_in_flight) {
  if (ctx == nullptr) {
    return false;
  }
  gpu::GpuState& state = gpu::State();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (!gpu::PrepareDevice(state, ctx->gpu_driver.c_str())) {
    return false;
  }
  return EnsureFramesInFlight(state, max_frames_in_flight);
}

bool AttachSurfaceLocked(wy_context* ctx, gpu::GpuState& state, void* native_window,
                         int32_t present_mode) {
  if (ctx == nullptr || native_window == nullptr || !ValidPresentMode(present_mode) ||
      state.device == nullptr) {
    return false;
  }
  SDL_Window* window = static_cast<SDL_Window*>(native_window);
  if (state.attached_window == window && state.attached_present_mode == present_mode &&
      state.attached_color_space == ctx->config.output_color_space &&
      state.attached_output_generation == state.output_format_generation &&
      state.output_mode == state.attached_output_mode && state.output_hdr == state.attached_hdr &&
      state.target_format == state.attached_target_format &&
      state.swapchain_format == state.attached_swapchain_format) {
    ctx->output_color_space = ctx->config.output_color_space == WY_OUTPUT_COLOR_SPACE_AUTO
                                  ? WY_OUTPUT_COLOR_SPACE_SDR_SRGB
                                  : ctx->config.output_color_space;
    ctx->hdr_active = state.attached_hdr;
    return true;
  }
  OutputPlan plan;
  if (!PlanOutput(ctx->config.output_color_space, &plan)) {
    SetError(ctx, WY_ERR_UNSUPPORTED, "requested output color space is not supported");
    return false;
  }
  SDL_GPUPresentMode sdl_present_mode = SDL_GPU_PRESENTMODE_VSYNC;
  if (!MapPresentMode(present_mode, &sdl_present_mode)) {
    SetError(ctx, WY_ERR_UNSUPPORTED, "requested present mode is not supported");
    return false;
  }
  if (state.attached_window == window) {
    state.attached_window = nullptr;
  }
  const bool claimed = state.surface_windows.find(window) != state.surface_windows.end();
  const auto config_it = state.surface_configs.find(window);
  if (claimed && config_it != state.surface_configs.end() &&
      config_it->second.composition == plan.composition &&
      config_it->second.present_mode == sdl_present_mode &&
      config_it->second.output_mode == plan.mode) {
    // Steady-state attach after an output generation bump: the SDL swapchain
    // config still matches, but the process-wide output format may have been
    // changed by another context or conversion test. Reapply this window's
    // format before refreshing the cache so a stale format cannot fast-hit.
    if (!gpu::SetOutputFormat(state, config_it->second.swapchain_format, plan.mode)) {
      SetError(ctx, WY_ERR_UNSUPPORTED, "failed to configure the output color pipeline");
      return false;
    }
    state.attached_window = window;
    state.attached_present_mode = present_mode;
    state.attached_color_space = ctx->config.output_color_space;
    state.attached_output_mode = state.output_mode;
    state.attached_hdr = plan.hdr;
    state.attached_target_format = state.target_format;
    state.attached_swapchain_format = state.swapchain_format;
    state.attached_output_generation = state.output_format_generation;
    ctx->output_color_space = ctx->config.output_color_space == WY_OUTPUT_COLOR_SPACE_AUTO
                                  ? WY_OUTPUT_COLOR_SPACE_SDR_SRGB
                                  : ctx->config.output_color_space;
    ctx->hdr_active = plan.hdr;
    return true;
  }
  if (!claimed && !SDL_ClaimWindowForGPUDevice(state.device, window)) {
    return false;
  }
  bool configured = false;
  SDL_GPUTextureFormat configured_format = SDL_GPU_TEXTUREFORMAT_INVALID;
  if (!SDL_WindowSupportsGPUPresentMode(state.device, window, sdl_present_mode)) {
    SetError(ctx, WY_ERR_UNSUPPORTED, "window does not support the requested present mode");
  } else if (plan.mode != 0 &&
             !SDL_WindowSupportsGPUSwapchainComposition(state.device, window, plan.composition)) {
    SetError(ctx, WY_ERR_UNSUPPORTED, "window does not support the requested output color space");
  } else if (!SDL_SetGPUSwapchainParameters(state.device, window, plan.composition,
                                            sdl_present_mode)) {
    SetError(ctx, WY_ERR_UNSUPPORTED, "failed to configure the requested swapchain parameters");
  } else {
    configured_format = SDL_GetGPUSwapchainTextureFormat(state.device, window);
    if (configured_format == SDL_GPU_TEXTUREFORMAT_INVALID ||
        !gpu::SetOutputFormat(state, configured_format, plan.mode)) {
      SetError(ctx, WY_ERR_UNSUPPORTED, "failed to configure the output color pipeline");
    } else {
      configured = true;
    }
  }
  if (!configured) {
    if (!claimed) {
      SDL_ReleaseWindowFromGPUDevice(state.device, window);
    }
    return false;
  }
  state.surface_windows.insert(window);
  state.surface_configs.insert_or_assign(
      window, gpu::GpuState::SurfaceConfig{plan.composition, sdl_present_mode, plan.mode,
                                           configured_format});
  state.attached_window = window;
  state.attached_present_mode = present_mode;
  state.attached_color_space = ctx->config.output_color_space;
  state.attached_output_mode = state.output_mode;
  state.attached_hdr = plan.hdr;
  state.attached_target_format = state.target_format;
  state.attached_swapchain_format = state.swapchain_format;
  state.attached_output_generation = state.output_format_generation;
  ++ctx->present_stats.present_configures;
  ctx->output_color_space = ctx->config.output_color_space == WY_OUTPUT_COLOR_SPACE_AUTO
                                ? WY_OUTPUT_COLOR_SPACE_SDR_SRGB
                                : ctx->config.output_color_space;
  ctx->hdr_active = plan.hdr;
  return true;
}

bool GpuAttachSurface(wy_context* ctx, void* native_window, int32_t present_mode) {
  if (ctx == nullptr || native_window == nullptr || !ValidPresentMode(present_mode)) {
    return false;
  }
  gpu::GpuState& state = gpu::State();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (!gpu::PrepareDevice(state, ctx->gpu_driver.c_str())) {
    return false;
  }
  return AttachSurfaceLocked(ctx, state, native_window, present_mode);
}

bool GpuPreparePresentLocked(wy_context* ctx, gpu::GpuState& state, void* native_window,
                             int32_t present_mode, uint32_t max_frames_in_flight) {
  if (!EnsureFramesInFlight(state, max_frames_in_flight)) {
    return false;
  }
  return AttachSurfaceLocked(ctx, state, native_window, present_mode);
}

void GpuDetachSurface(wy_context* ctx, void* native_window) {
  if (native_window == nullptr) {
    return;
  }
  gpu::GpuState& state = gpu::State();
  std::lock_guard<std::mutex> lock(state.mutex);
  // Any surface detach invalidates the retained-frame fast-path identity; the
  // shared target may be presented through a different surface next.
  state.retained_snapshot = nullptr;
  SDL_Window* window = static_cast<SDL_Window*>(native_window);
  if (state.attached_window == window) {
    state.attached_window = nullptr;
  }
  auto it = state.surface_windows.find(window);
  if (it != state.surface_windows.end()) {
    if (state.device != nullptr) {
      SDL_ReleaseWindowFromGPUDevice(state.device, window);
    }
    state.surface_windows.erase(it);
  }
  state.surface_configs.erase(window);
  if (state.device != nullptr && state.surface_windows.empty()) {
    // No presented window remains; reclaim every rebuildable GPU cache. The
    // process-wide device and its pipelines/static resources stay ready for a
    // later window or headless context.
    gpu::ClearTextureCaches(state);
  }
  if (ctx != nullptr) {
    // The negotiated output state belongs to the surface, not the context.
    // Without an attached surface the context reports plain SDR again.
    ctx->hdr_active = false;
    ctx->output_color_space = WY_OUTPUT_COLOR_SPACE_SDR_SRGB;
  }
}

namespace gpu {

bool AcquireSwapchain(wy_context* ctx, SDL_GPUCommandBuffer* command, SDL_Window* window,
                      SDL_GPUTexture** texture, Uint32* width, Uint32* height) {
  if (ctx == nullptr || command == nullptr || window == nullptr || texture == nullptr ||
      width == nullptr || height == nullptr) {
    return false;
  }
  for (int attempt = 0; attempt < 2; ++attempt) {
    ++ctx->present_stats.present_acquires;
    ++ctx->present_stats.present_waits;
    SDL_GPUTexture* acquired = nullptr;
    Uint32 acquired_width = 0;
    Uint32 acquired_height = 0;
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(command, window, &acquired, &acquired_width,
                                               &acquired_height)) {
      return false;
    }
    if (acquired != nullptr && acquired_width > 0 && acquired_height > 0) {
      *texture = acquired;
      *width = acquired_width;
      *height = acquired_height;
      return true;
    }
    // A visible window can pass through an Android surface/swapchain recreation
    // where SDL marks the surface lost and returns a null texture once. Retry so
    // SDL can rebuild its surface and swapchain against the new native window
    // instead of failing the whole present (and forcing the application to quit
    // when it returns from the background).
    if ((SDL_GetWindowFlags(window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) != 0) {
      return false;
    }
  }
  return false;
}

bool ConfigureHdrConversion(const char* requested_driver) {
  GpuState& state = State();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (!PrepareDevice(state, requested_driver)) {
    return false;
  }
  return SetOutputFormat(state, SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM, 1);
}

void NormalizeReadback(GpuState& state, std::vector<uint8_t>& rgba) {
  if (state.target_format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM) {
    for (size_t pixel = 0; pixel + 3 < rgba.size(); pixel += 4) {
      std::swap(rgba[pixel], rgba[pixel + 2]);
    }
  }
  for (size_t pixel = 0; pixel + 3 < rgba.size(); pixel += 4) {
    const uint8_t alpha = rgba[pixel + 3];
    if (alpha != 0 && alpha != 255) {
      for (int channel = 0; channel < 3; ++channel) {
        const uint32_t value = static_cast<uint32_t>(rgba[pixel + channel]) * 255u;
        rgba[pixel + channel] =
            static_cast<uint8_t>(std::min<uint32_t>(255u, (value + alpha / 2u) / alpha));
      }
    }
  }
}

bool CapturePresentSources(std::vector<uint8_t>* tiles, std::vector<uint8_t>* frame,
                           uint32_t* width, uint32_t* height, uint32_t* stride) {
  if (tiles == nullptr || frame == nullptr || width == nullptr || height == nullptr ||
      stride == nullptr) {
    return false;
  }
  GpuState& state = State();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (state.output_mode != 0 || state.tile_cache_skipped || state.frame_target.texture == nullptr ||
      state.frame_width <= 0 || state.frame_height <= 0) {
    return false;
  }
  const uint32_t target_width = static_cast<uint32_t>(state.frame_width);
  const uint32_t target_height = static_cast<uint32_t>(state.frame_height);
  const Uint32 target_bytes =
      static_cast<Uint32>(static_cast<uint64_t>(target_width) * target_height * 4);
  SDL_GPUTexture* target =
      CreateTexture(state, target_width, target_height, state.target_format,
                    SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
  if (target == nullptr) {
    return false;
  }
  SDL_GPUTransferBufferCreateInfo download_info = {};
  download_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
  download_info.size = target_bytes;
  SDL_GPUTransferBuffer* tile_download = SDL_CreateGPUTransferBuffer(state.device, &download_info);
  SDL_GPUTransferBuffer* frame_download = SDL_CreateGPUTransferBuffer(state.device, &download_info);
  if (tile_download == nullptr || frame_download == nullptr) {
    if (tile_download != nullptr) {
      SDL_ReleaseGPUTransferBuffer(state.device, tile_download);
    }
    if (frame_download != nullptr) {
      SDL_ReleaseGPUTransferBuffer(state.device, frame_download);
    }
    SDL_ReleaseGPUTexture(state.device, target);
    return false;
  }
  SDL_GPUCommandBuffer* command = SDL_AcquireGPUCommandBuffer(state.device);
  bool submitted = false;
  auto cleanup = [&]() {
    if (!submitted && command != nullptr) {
      SDL_CancelGPUCommandBuffer(command);
    }
    SDL_ReleaseGPUTransferBuffer(state.device, tile_download);
    SDL_ReleaseGPUTransferBuffer(state.device, frame_download);
    SDL_ReleaseGPUTexture(state.device, target);
  };
  if (command == nullptr) {
    cleanup();
    return false;
  }
  // Production present does not maintain the tile cache; build it on demand
  // from the retained full-frame target for this diagnostic comparison.
  if (!state.tile_cache_valid || state.tile_entries.empty()) {
    FrameSnapshot captured;
    captured.width = target_width;
    captured.height = target_height;
    FrameDamage full;
    full.full = true;
    full.has_damage = true;
    full.rects.push_back(
        wy_rect{0.0f, 0.0f, static_cast<float>(target_width), static_cast<float>(target_height)});
    if (!UpdateTileCache(command, state, captured, full, std::vector<CommandAnalysis>{})) {
      cleanup();
      return false;
    }
  }
  if (!BlitTilesTo(state, command, target, target_width, target_height)) {
    cleanup();
    return false;
  }
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(command);
  if (copy == nullptr) {
    cleanup();
    return false;
  }
  SDL_GPUTextureRegion region = {};
  region.w = target_width;
  region.h = target_height;
  region.d = 1;
  SDL_GPUTextureTransferInfo destination = {};
  destination.offset = 0;
  destination.pixels_per_row = target_width;
  destination.rows_per_layer = target_height;
  region.texture = target;
  destination.transfer_buffer = tile_download;
  SDL_DownloadFromGPUTexture(copy, &region, &destination);
  region.texture = state.frame_target.texture;
  destination.transfer_buffer = frame_download;
  SDL_DownloadFromGPUTexture(copy, &region, &destination);
  SDL_EndGPUCopyPass(copy);
  SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(command);
  submitted = true;
  command = nullptr;
  if (fence != nullptr) {
    SDL_WaitForGPUFences(state.device, true, &fence, 1);
    SDL_ReleaseGPUFence(state.device, fence);
  } else {
    SDL_WaitForGPUIdle(state.device);
  }
  const auto read_buffer = [&](SDL_GPUTransferBuffer* buffer, std::vector<uint8_t>* out) {
    const void* read = SDL_MapGPUTransferBuffer(state.device, buffer, false);
    if (read == nullptr) {
      return false;
    }
    out->assign(target_bytes, 0);
    std::memcpy(out->data(), read, out->size());
    SDL_UnmapGPUTransferBuffer(state.device, buffer);
    NormalizeReadback(state, *out);
    return true;
  };
  const bool read_ok = read_buffer(tile_download, tiles) && read_buffer(frame_download, frame);
  cleanup();
  if (!read_ok) {
    return false;
  }
  *width = target_width;
  *height = target_height;
  *stride = target_width * 4;
  return true;
}

bool CaptureScaledPresentSources(std::vector<uint8_t>* tiles, std::vector<uint8_t>* frame,
                                 uint32_t* width, uint32_t* height, uint32_t* stride,
                                 uint32_t source_width, uint32_t source_height,
                                 uint32_t destination_width, uint32_t destination_height) {
  if (tiles == nullptr || frame == nullptr || width == nullptr || height == nullptr ||
      stride == nullptr || source_width == 0 || source_height == 0 || destination_width == 0 ||
      destination_height == 0) {
    return false;
  }
  GpuState& state = State();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (state.output_mode != 0 || state.tile_cache_skipped || state.frame_target.texture == nullptr ||
      static_cast<uint32_t>(state.frame_width) != source_width ||
      static_cast<uint32_t>(state.frame_height) != source_height) {
    return false;
  }
  const Uint32 target_bytes =
      static_cast<Uint32>(static_cast<uint64_t>(destination_width) * destination_height * 4);
  SDL_GPUTexture* tile_target =
      CreateTexture(state, destination_width, destination_height, state.target_format,
                    SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
  SDL_GPUTexture* frame_target =
      CreateTexture(state, destination_width, destination_height, state.target_format,
                    SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
  SDL_GPUTransferBufferCreateInfo download_info = {};
  download_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
  download_info.size = target_bytes;
  SDL_GPUTransferBuffer* tile_download = SDL_CreateGPUTransferBuffer(state.device, &download_info);
  SDL_GPUTransferBuffer* frame_download = SDL_CreateGPUTransferBuffer(state.device, &download_info);
  auto cleanup = [&]() {
    if (tile_download != nullptr) {
      SDL_ReleaseGPUTransferBuffer(state.device, tile_download);
    }
    if (frame_download != nullptr) {
      SDL_ReleaseGPUTransferBuffer(state.device, frame_download);
    }
    if (tile_target != nullptr) {
      SDL_ReleaseGPUTexture(state.device, tile_target);
    }
    if (frame_target != nullptr) {
      SDL_ReleaseGPUTexture(state.device, frame_target);
    }
  };
  if (tile_target == nullptr || frame_target == nullptr || tile_download == nullptr ||
      frame_download == nullptr) {
    cleanup();
    return false;
  }
  SDL_GPUCommandBuffer* command = SDL_AcquireGPUCommandBuffer(state.device);
  if (command == nullptr) {
    cleanup();
    return false;
  }
  bool submitted = false;
  auto cancel = [&]() {
    if (!submitted && command != nullptr) {
      SDL_CancelGPUCommandBuffer(command);
      command = nullptr;
    }
    cleanup();
  };
  if (!ComposeScaledTiles(state, command, tile_target, destination_width, destination_height,
                          source_width, source_height, nullptr) ||
      !ComposeScaledFullFrame(state, command, frame_target, destination_width, destination_height,
                              source_width, source_height)) {
    cancel();
    return false;
  }
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(command);
  if (copy == nullptr) {
    cancel();
    return false;
  }
  SDL_GPUTextureRegion region = {};
  region.w = destination_width;
  region.h = destination_height;
  region.d = 1;
  SDL_GPUTextureTransferInfo destination = {};
  destination.offset = 0;
  destination.pixels_per_row = destination_width;
  destination.rows_per_layer = destination_height;
  region.texture = tile_target;
  destination.transfer_buffer = tile_download;
  SDL_DownloadFromGPUTexture(copy, &region, &destination);
  region.texture = frame_target;
  destination.transfer_buffer = frame_download;
  SDL_DownloadFromGPUTexture(copy, &region, &destination);
  SDL_EndGPUCopyPass(copy);
  SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(command);
  submitted = true;
  command = nullptr;
  if (fence != nullptr) {
    SDL_WaitForGPUFences(state.device, true, &fence, 1);
    SDL_ReleaseGPUFence(state.device, fence);
  } else {
    SDL_WaitForGPUIdle(state.device);
  }
  const auto read_buffer = [&](SDL_GPUTransferBuffer* buffer, std::vector<uint8_t>* out) {
    const void* read = SDL_MapGPUTransferBuffer(state.device, buffer, false);
    if (read == nullptr) {
      return false;
    }
    out->assign(target_bytes, 0);
    std::memcpy(out->data(), read, out->size());
    SDL_UnmapGPUTransferBuffer(state.device, buffer);
    NormalizeReadback(state, *out);
    return true;
  };
  const bool read_ok = read_buffer(tile_download, tiles) && read_buffer(frame_download, frame);
  cleanup();
  if (!read_ok) {
    return false;
  }
  *width = destination_width;
  *height = destination_height;
  *stride = destination_width * 4;
  return true;
}

bool CaptureHdrOutput(std::vector<uint16_t>* rgb, uint32_t* width, uint32_t* height,
                      SDL_GPUTextureFormat* format) {
  if (rgb == nullptr || width == nullptr || height == nullptr || format == nullptr) {
    return false;
  }
  GpuState& state = State();
  std::lock_guard<std::mutex> lock(state.mutex);
  *format = state.swapchain_format;
  if (state.output_mode != 1 || state.frame_target.texture == nullptr ||
      state.swapchain_format != SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM || state.frame_width <= 0 ||
      state.frame_height <= 0 || state.output_vertex_buffer == nullptr ||
      EnsureOutputPipeline(state) == nullptr) {
    return false;
  }
  const uint32_t target_width = static_cast<uint32_t>(state.frame_width);
  const uint32_t target_height = static_cast<uint32_t>(state.frame_height);
  const Uint32 target_bytes =
      static_cast<Uint32>(static_cast<uint64_t>(target_width) * target_height * 4);
  SDL_GPUTexture* target =
      CreateTexture(state, target_width, target_height, state.swapchain_format,
                    SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
  if (target == nullptr) {
    return false;
  }
  SDL_GPUTransferBufferCreateInfo download_info = {};
  download_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
  download_info.size = target_bytes;
  SDL_GPUTransferBuffer* download = SDL_CreateGPUTransferBuffer(state.device, &download_info);
  if (download == nullptr) {
    SDL_ReleaseGPUTexture(state.device, target);
    return false;
  }
  SDL_GPUCommandBuffer* command = SDL_AcquireGPUCommandBuffer(state.device);
  bool submitted = false;
  auto cleanup = [&]() {
    if (!submitted && command != nullptr) {
      SDL_CancelGPUCommandBuffer(command);
    }
    SDL_ReleaseGPUTransferBuffer(state.device, download);
    SDL_ReleaseGPUTexture(state.device, target);
  };
  if (command == nullptr) {
    cleanup();
    return false;
  }
  SDL_GPUColorTargetInfo color = {};
  color.texture = target;
  color.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
  color.load_op = SDL_GPU_LOADOP_CLEAR;
  color.store_op = SDL_GPU_STOREOP_STORE;
  SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(command, &color, 1, nullptr);
  if (pass == nullptr) {
    cleanup();
    return false;
  }
  SDL_BindGPUGraphicsPipeline(pass, state.output_pipeline);
  SDL_GPUBufferBinding binding = {};
  binding.buffer = state.output_vertex_buffer;
  binding.offset = 0;
  SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
  SDL_GPUTextureSamplerBinding sampler = {};
  sampler.texture = state.frame_target.texture;
  sampler.sampler = state.sampler_linear;
  SDL_BindGPUFragmentSamplers(pass, 0, &sampler, 1);
  const float meta[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  SDL_PushGPUFragmentUniformData(command, 0, meta, sizeof(meta));
  const SDL_Rect scissor = {0, 0, static_cast<int>(target_width), static_cast<int>(target_height)};
  SDL_SetGPUScissor(pass, &scissor);
  SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
  SDL_EndGPURenderPass(pass);
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(command);
  if (copy == nullptr) {
    cleanup();
    return false;
  }
  SDL_GPUTextureRegion region = {};
  region.texture = target;
  region.w = target_width;
  region.h = target_height;
  region.d = 1;
  SDL_GPUTextureTransferInfo destination = {};
  destination.transfer_buffer = download;
  destination.offset = 0;
  destination.pixels_per_row = target_width;
  destination.rows_per_layer = target_height;
  SDL_DownloadFromGPUTexture(copy, &region, &destination);
  SDL_EndGPUCopyPass(copy);
  SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(command);
  submitted = true;
  command = nullptr;
  if (fence != nullptr) {
    SDL_WaitForGPUFences(state.device, true, &fence, 1);
    SDL_ReleaseGPUFence(state.device, fence);
  } else {
    SDL_WaitForGPUIdle(state.device);
  }
  const void* read = SDL_MapGPUTransferBuffer(state.device, download, false);
  if (read == nullptr) {
    cleanup();
    return false;
  }
  rgb->resize(static_cast<size_t>(target_width) * target_height * 3);
  const uint8_t* data = static_cast<const uint8_t*>(read);
  for (size_t pixel = 0; pixel < static_cast<size_t>(target_width) * target_height; ++pixel) {
    uint32_t packed = 0;
    std::memcpy(&packed, data + pixel * 4, sizeof(packed));
    (*rgb)[pixel * 3 + 0] = static_cast<uint16_t>(packed & 0x3FFu);
    (*rgb)[pixel * 3 + 1] = static_cast<uint16_t>((packed >> 10) & 0x3FFu);
    (*rgb)[pixel * 3 + 2] = static_cast<uint16_t>((packed >> 20) & 0x3FFu);
  }
  SDL_UnmapGPUTransferBuffer(state.device, download);
  cleanup();
  *width = target_width;
  *height = target_height;
  return true;
}

bool PresentOutput(GpuState& state, wy_context* ctx, SDL_GPUCommandBuffer* command,
                   SDL_GPUTexture* swapchain, uint32_t swapchain_width, uint32_t swapchain_height,
                   uint32_t* tile_blits) {
  if (tile_blits != nullptr) {
    *tile_blits = 0;
  }
  if (state.frame_target.texture == nullptr) {
    return false;
  }
  const uint32_t source_width =
      state.frame_width > 0 ? static_cast<uint32_t>(state.frame_width) : swapchain_width;
  const uint32_t source_height =
      state.frame_height > 0 ? static_cast<uint32_t>(state.frame_height) : swapchain_height;
  if (state.output_mode == 0) {
    if (source_width == swapchain_width && source_height == swapchain_height) {
      // F3: the retained full-frame target already contains every valid tile.
      // A 1:1 SDR present is a texel-exact image copy on Vulkan, where the
      // swapchain image advertises TRANSFER_DST and a copy avoids the full
      // render pass, pipeline bind and descriptor update a blit would record.
      // D3D12 swapchain copies are slower than one small fullscreen pass, so
      // that backend draws the persistent fullscreen triangle with the
      // uniform-free sampler shader instead of SDL_BlitGPUTexture, avoiding the
      // blit pipeline's per-present fragment uniform push and offset rebind.
      if (state.driver == gpu::GpuDriver::kVulkan) {
        SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(command);
        if (copy == nullptr) {
          return false;
        }
        SDL_GPUTextureLocation source = {};
        source.texture = state.frame_target.texture;
        source.x = 0;
        source.y = 0;
        SDL_GPUTextureLocation destination = {};
        destination.texture = swapchain;
        destination.x = 0;
        destination.y = 0;
        SDL_CopyGPUTextureToTexture(copy, &source, &destination, source_width, source_height, 1,
                                    false);
        SDL_EndGPUCopyPass(copy);
        return true;
      }
      SDL_GPUGraphicsPipeline* blit_pipeline = gpu::EnsureBlitPipeline(state);
      if (blit_pipeline == nullptr || state.output_vertex_buffer == nullptr) {
        return false;
      }
      SDL_GPUColorTargetInfo target = {};
      target.texture = swapchain;
      target.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
      target.load_op = SDL_GPU_LOADOP_DONT_CARE;
      target.store_op = SDL_GPU_STOREOP_STORE;
      SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(command, &target, 1, nullptr);
      if (pass == nullptr) {
        return false;
      }
      SDL_BindGPUGraphicsPipeline(pass, blit_pipeline);
      SDL_GPUBufferBinding binding = {};
      binding.buffer = state.output_vertex_buffer;
      binding.offset = 0;
      SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
      SDL_GPUTextureSamplerBinding sampler = {};
      sampler.texture = state.frame_target.texture;
      sampler.sampler = state.sampler_nearest;
      SDL_BindGPUFragmentSamplers(pass, 0, &sampler, 1);
      SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
      SDL_EndGPURenderPass(pass);
      return true;
    }
    // A scaled swapchain cannot use a borderless per-tile blit without visible
    // seams. Compose the device-pixel tiles through the tile shader: each
    // fragment is owned by exactly one tile destination rectangle and samples
    // the tile's one-pixel replicate border, so filtering matches the
    // full-frame path while only dirty tiles were re-rasterized this frame.
    uint32_t tile_draws = 0;
    if (gpu::ComposeScaledTiles(state, command, swapchain, swapchain_width, swapchain_height,
                                source_width, source_height, &tile_draws)) {
      if (tile_blits != nullptr) {
        *tile_blits = tile_draws;
      }
      if (ctx != nullptr) {
        ++ctx->present_stats.tile_presents;
      }
      return true;
    }
    // The tile cache is unavailable (first frame with a fully overlarge frame,
    // capacity skip or no tile pipeline). The scaled full-frame shader keeps
    // linear filtering and the same source mapping without seams.
    return gpu::ComposeScaledFullFrame(state, command, swapchain, swapchain_width, swapchain_height,
                                       source_width, source_height);
  }
  SDL_GPUGraphicsPipeline* output_pipeline = gpu::EnsureOutputPipeline(state);
  if (output_pipeline == nullptr || state.output_vertex_buffer == nullptr) {
    return false;
  }
  SDL_GPUColorTargetInfo target = {};
  target.texture = swapchain;
  target.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
  target.load_op = SDL_GPU_LOADOP_CLEAR;
  target.store_op = SDL_GPU_STOREOP_STORE;
  SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(command, &target, 1, nullptr);
  if (pass == nullptr) {
    return false;
  }
  SDL_BindGPUGraphicsPipeline(pass, output_pipeline);
  SDL_GPUBufferBinding binding = {};
  binding.buffer = state.output_vertex_buffer;
  binding.offset = 0;
  SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
  SDL_GPUTextureSamplerBinding sampler = {};
  sampler.texture = state.frame_target.texture;
  sampler.sampler = state.sampler_linear;
  SDL_BindGPUFragmentSamplers(pass, 0, &sampler, 1);
  const float meta[4] = {static_cast<float>(state.output_mode), 0.0f, 0.0f, 0.0f};
  SDL_PushGPUFragmentUniformData(command, 0, meta, sizeof(meta));
  const SDL_Rect scissor = {0, 0, static_cast<int>(swapchain_width),
                            static_cast<int>(swapchain_height)};
  SDL_SetGPUScissor(pass, &scissor);
  SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
  SDL_EndGPURenderPass(pass);
  return true;
}

}  // namespace gpu

}  // namespace wenyi

#else

namespace wenyi {

bool GpuSupportsPresentMode(wy_context*, void*, int32_t) { return false; }
bool GpuEnsureFramesInFlight(wy_context*, uint32_t) { return false; }
bool GpuAttachSurface(wy_context*, void*, int32_t) { return false; }
void GpuDetachSurface(wy_context*, void*) {}

}  // namespace wenyi

#endif
