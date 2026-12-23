// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0

#include "render/gpu/gpu_renderer.h"

#if defined(WY_HAVE_SDL_GPU)

#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "gpu2d_shaders.h"
#include "gpu_executor.h"
#include "gpu_frame_compiler.h"
#include "gpu_internal.h"
#include "gpu_stage_timer.h"
#include "gpu_tile.h"
#include "text/font.h"

namespace wenyi {

using gpu::GpuState;

void ReleaseGpuContextResources() {
  GpuState& state = gpu::State();
  std::lock_guard<std::mutex> lock(state.mutex);
  gpu::ReleaseIdleGpuResources(state);
}
void ShutdownGpu() {
  GpuState& state = gpu::State();
  std::lock_guard<std::mutex> lock(state.mutex);
  gpu::Destroy(state);
}
using gpu::Executor;
using gpu::FrameCompiler;
using gpu::GpuSegment;
using gpu::PrepareStreamBuffer;
using gpu::StageTimer;
using gpu::UploadTexture;
using gpu::Vertex;
bool RenderGpuInternal(wy_context* ctx, const FrameSnapshot& frame, Image* out,
                       void* present_window, int32_t present_mode, uint32_t max_frames_in_flight) {
  if (ctx == nullptr || (out == nullptr && present_window == nullptr) || frame.width == 0 ||
      frame.height == 0) {
    return false;
  }
  const bool presenting = present_window != nullptr;
  GpuState& state = gpu::State();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (!gpu::PrepareDevice(state, ctx->gpu_driver.c_str()) ||
      !gpu::EnsureStaticGpuResources(state)) {
    return false;
  }
  if (present_window != nullptr &&
      !GpuPreparePresentLocked(ctx, state, present_window, present_mode, max_frames_in_flight)) {
    return false;
  }
  // Per-frame tiling/clip-bounds counters. They describe this render only; a
  // cached/skipped frame leaves them at zero.
  state.frame_fill_tiling = gpu::FillTilingStats{};
  state.tile_frame_hits = 0;
  state.tile_frame_misses = 0;
  state.layer_frame_hits = 0;
  state.layer_frame_misses = 0;
  gpu::BeginLayerCacheFrame(state);
  StageTimer stage(ctx, presenting);
  // A single in-flight VSYNC frame can safely reuse one transient target slot:
  // wait for the previous submission before compiling into those targets. This
  // keeps one warmed effect-target set instead of growing a fresh set per ring
  // slot when a telemetry refresh damages many shadowed panels at once.
  const bool single_transient_slot = state.frames_in_flight <= 1;
  if (single_transient_slot && present_window != nullptr) {
    stage.WaitBegin();
    const bool waited =
        SDL_WaitForGPUSwapchain(state.device, static_cast<SDL_Window*>(present_window));
    stage.WaitEnd();
    if (!waited) {
      return false;
    }
  }
  state.transient_slot =
      single_transient_slot
          ? 0
          : static_cast<uint32_t>(state.transient_serial++ % GpuState::kTransientSlots);
  state.stream_slot = static_cast<uint32_t>(state.stream_serial++ % GpuState::kStreamSlots);
  for (gpu::TransientTexture& entry : state.transient_pools[state.transient_slot]) {
    entry.used = false;
  }
  // Three rotating slots are safe for the default two frames in flight; fall
  // back to per-frame targets on an explicit three-deep queue.
  state.transient_pool_enabled = single_transient_slot || wenyi::ResolveMaxFramesInFlight(ctx) <= 2;
  const bool owner_changed = state.owner_serial != ctx->serial;
  if (owner_changed || ctx->content_generation != state.resource_generation) {
    gpu::ClearTextureCaches(state);
    state.owner_serial = ctx->serial;
    state.resource_generation = ctx->content_generation;
    if (owner_changed) {
      state.frame_valid = false;
      state.frame_analysis.clear();
      state.cached_image.rgba.clear();
    }
  }
  const auto present_retained = [&]() -> bool {
    if (present_window == nullptr || state.frame_target.texture == nullptr ||
        state.frame_target.needs_clear) {
      return false;
    }
    stage.CommandAcquireBegin();
    SDL_GPUCommandBuffer* present_command = SDL_AcquireGPUCommandBuffer(state.device);
    stage.CommandAcquireEnd();
    if (present_command == nullptr) {
      return false;
    }
    SDL_GPUTexture* swapchain_texture = nullptr;
    Uint32 swapchain_width = 0;
    Uint32 swapchain_height = 0;
    stage.WaitBegin();
    const bool acquired =
        gpu::AcquireSwapchain(ctx, present_command, static_cast<SDL_Window*>(present_window),
                              &swapchain_texture, &swapchain_width, &swapchain_height);
    stage.WaitEnd();
    if (!acquired) {
      SDL_CancelGPUCommandBuffer(present_command);
      return false;
    }
    const bool output_ok =
        gpu::PresentOutput(state, ctx, present_command, swapchain_texture, swapchain_width,
                           swapchain_height, &ctx->stats.present_tile_blits);
    stage.SubmitBegin();
    SDL_SubmitGPUCommandBuffer(present_command);
    stage.SubmitEnd();
    if (!output_ok) {
      return false;
    }
    ++ctx->present_stats.present_submits;
    ++ctx->present_stats.gpu_submits;
    ++ctx->present_stats.present_frames;
    ++ctx->present_stats.frame_cache_hits;
    ctx->present_stats.present_tile_blits += ctx->stats.present_tile_blits;
    if (ctx->stats.present_tile_blits == 0) {
      ++ctx->present_stats.present_fullframe_presents;
    }
    ctx->stats.frame_target_reused = 1;
    ++ctx->present_stats.frame_target_reuses;
    state.retained_snapshot = static_cast<const void*>(&frame);
    state.retained_width = frame.width;
    state.retained_height = frame.height;
    state.retained_clear = frame.clear_color;
    state.retained_scale_epoch = frame.scale_epoch;
    state.retained_render_scale = frame.render_scale;
    state.retained_offset_x = frame.content_offset_x;
    state.retained_offset_y = frame.content_offset_y;
    state.retained_debug_flags = ctx->debug_flags;
    state.retained_content_generation = ctx->content_generation;
    gpu::PublishSkippedFrameStats(ctx, state, frame);
    stage.MarkPresented();
    gpu::EndLayerCacheFrame(state);
    return true;
  };
  const bool same_retained_frame =
      presenting && state.frame_valid && state.frame_target.texture != nullptr &&
      !state.frame_target.needs_clear && state.retained_snapshot == &frame &&
      frame.analysis_cache_valid && ctx->debug_flags == 0 && ctx->frame != nullptr &&
      ctx->frame.get() == &frame && state.frame_width == static_cast<int>(frame.width) &&
      state.frame_height == static_cast<int>(frame.height) && state.retained_width == frame.width &&
      state.retained_height == frame.height && state.retained_clear.r == frame.clear_color.r &&
      state.retained_clear.g == frame.clear_color.g &&
      state.retained_clear.b == frame.clear_color.b &&
      state.retained_clear.a == frame.clear_color.a &&
      state.retained_scale_epoch == frame.scale_epoch &&
      state.retained_render_scale == frame.render_scale &&
      state.retained_offset_x == frame.content_offset_x &&
      state.retained_offset_y == frame.content_offset_y &&
      state.retained_debug_flags == ctx->debug_flags &&
      state.retained_content_generation == ctx->content_generation;
  if (same_retained_frame) {
    const bool presented = present_retained();
    if (presented) {
      ++state.retained_frame_skips;
    }
    return presented;
  }
  try {
    state.retained_snapshot = nullptr;
    std::vector<CommandAnalysis>& current = AnalyzeFrameMutable(frame);
    if (state.frame_valid && state.frame_analysis.size() == current.size()) {
      for (size_t index = 0; index < current.size(); ++index) {
        current[index].cacheable = state.frame_analysis[index].hash == current[index].hash;
      }
    } else {
      for (CommandAnalysis& analysis : current) {
        analysis.cacheable = false;
      }
    }
    const int margin = FrameEffectMargin(frame);
    FrameDamage damage = ComputeFrameDamage(
        state.frame_analysis, current, state.frame_valid, static_cast<uint32_t>(state.frame_width),
        static_cast<uint32_t>(state.frame_height), state.frame_clear, frame, margin);
    const bool target_resized = state.frame_target.texture == nullptr ||
                                state.frame_width != static_cast<int>(frame.width) ||
                                state.frame_height != static_cast<int>(frame.height);
    ctx->stats.frame_target_reused = target_resized ? 0 : 1;
    if (target_resized) {
      if (!gpu::FullFrameTransientFits(frame.width, frame.height, 4)) {
        SetError(ctx, WY_ERR_UNSUPPORTED, "frame exceeds the full-frame transient budget");
        return false;
      }
      if (state.frame_target.texture != nullptr) {
        SDL_ReleaseGPUTexture(state.device, state.frame_target.texture);
        state.frame_target.texture = nullptr;
      }
      state.frame_target.texture =
          CreateTexture(state, frame.width, frame.height, state.target_format,
                        SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
      if (state.frame_target.texture == nullptr) {
        return false;
      }
      state.frame_target.mask = false;
      state.frame_target.width = frame.width;
      state.frame_target.height = frame.height;
      state.frame_target.texture_width = frame.width;
      state.frame_target.texture_height = frame.height;
      state.frame_target.needs_clear = true;
      // A resize invalidates the retained tile grid and makes old layer-cache
      // and transient-target sizes dead weight. Rebuildable caches are released
      // eagerly here instead of waiting for later pressure eviction.
      gpu::ReleaseTileCache(state);
      gpu::ReleaseLayerCache(state);
      gpu::ReleaseTransientPools(state);
      state.frame_width = static_cast<int>(frame.width);
      state.frame_height = static_cast<int>(frame.height);
      state.frame_valid = false;
      damage.full = true;
      damage.has_damage = true;
      damage.rects.clear();
      damage.rects.push_back(
          wy_rect{0.0f, 0.0f, static_cast<float>(frame.width), static_cast<float>(frame.height)});
    }
    if (out != nullptr && state.frame_valid && !damage.full && !damage.has_damage &&
        !state.cached_image.rgba.empty() && state.cached_image.width == frame.width &&
        state.cached_image.height == frame.height) {
      *out = state.cached_image;
      gpu::PublishSkippedFrameStats(ctx, state, frame);
      ++ctx->present_stats.frame_cache_hits;
      gpu::EndLayerCacheFrame(state);
      return true;
    }
    if (presenting && state.frame_valid && !damage.has_damage &&
        state.frame_target.texture != nullptr && !state.frame_target.needs_clear) {
      if (present_retained()) {
        return true;
      }
      return false;
    }
    ++ctx->present_stats.frame_cache_misses;
    state.frame_target.clear_color =
        SDL_FColor{frame.clear_color.r / 255.0f * (frame.clear_color.a / 255.0f),
                   frame.clear_color.g / 255.0f * (frame.clear_color.a / 255.0f),
                   frame.clear_color.b / 255.0f * (frame.clear_color.a / 255.0f),
                   frame.clear_color.a / 255.0f};
    const std::vector<wy_rect>* damage_rects =
        damage.has_damage && !damage.full ? &damage.rects : nullptr;
    FrameCompiler compiler(ctx, frame, state, &state.frame_target, damage_rects, damage.full,
                           &current);
    if (!compiler.Compile()) {
      compiler.ReleaseUploads();
      return false;
    }
    const std::vector<Vertex>& vertices = compiler.vertices();
    const std::vector<GpuSegment>& segments = compiler.segments();
    const uint64_t vertex_bytes = static_cast<uint64_t>(vertices.size()) * sizeof(Vertex);
    const uint64_t segment_bytes = static_cast<uint64_t>(segments.size()) * sizeof(GpuSegment);
    if ((vertex_bytes == 0 && !compiler.has_rect_batches()) ||
        vertex_bytes > std::numeric_limits<Uint32>::max() ||
        segment_bytes > std::numeric_limits<Uint32>::max()) {
      compiler.ReleaseUploads();
      return false;
    }
    gpu::StreamBuffer& vertex_stream = state.vertex_streams[state.stream_slot];
    gpu::StreamBuffer& segment_stream = state.segment_streams[state.stream_slot];
    SDL_GPUTransferBuffer* download_transfer = nullptr;
    SDL_GPUCommandBuffer* command = nullptr;
    bool submitted = false;
    auto cleanup = [&]() {
      if (!submitted && command != nullptr) {
        SDL_CancelGPUCommandBuffer(command);
      }
      if (download_transfer != nullptr) {
        SDL_ReleaseGPUTransferBuffer(state.device, download_transfer);
      }
      compiler.ReleaseUploads();
    };
    void* mapped = nullptr;
    if (!PrepareStreamBuffer(state, &vertex_stream, SDL_GPU_BUFFERUSAGE_VERTEX, vertex_bytes,
                             &mapped)) {
      cleanup();
      return false;
    }
    if (vertex_bytes > 0) {
      std::memcpy(mapped, vertices.data(), static_cast<size_t>(vertex_bytes));
      SDL_UnmapGPUTransferBuffer(state.device, vertex_stream.transfer);
    }
    if (segment_bytes > 0) {
      if (!PrepareStreamBuffer(state, &segment_stream, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,
                               segment_bytes, &mapped)) {
        cleanup();
        return false;
      }
      std::memcpy(mapped, segments.data(), static_cast<size_t>(segment_bytes));
      SDL_UnmapGPUTransferBuffer(state.device, segment_stream.transfer);
    }
    SDL_GPUBuffer* vertex_buffer = vertex_bytes > 0 ? vertex_stream.buffer : nullptr;
    SDL_GPUBuffer* segment_buffer = segment_bytes > 0 ? segment_stream.buffer : nullptr;
    SDL_GPUTransferBuffer* vertex_transfer = vertex_bytes > 0 ? vertex_stream.transfer : nullptr;
    SDL_GPUTransferBuffer* segment_transfer = segment_bytes > 0 ? segment_stream.transfer : nullptr;

    if (out != nullptr) {
      SDL_GPUTransferBufferCreateInfo download_info = {};
      download_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
      download_info.size =
          static_cast<Uint32>(static_cast<uint64_t>(frame.width) * frame.height * 4);
      download_transfer = SDL_CreateGPUTransferBuffer(state.device, &download_info);
      if (download_transfer == nullptr) {
        cleanup();
        return false;
      }
      ++ctx->present_stats.gpu_downloads;
      if (presenting) {
        ++ctx->present_stats.present_downloads;
      }
    }

    stage.CommandAcquireBegin();
    command = SDL_AcquireGPUCommandBuffer(state.device);
    stage.CommandAcquireEnd();
    if (command == nullptr) {
      cleanup();
      return false;
    }
    SDL_GPUTexture* swapchain_texture = nullptr;
    Uint32 swapchain_width = 0;
    Uint32 swapchain_height = 0;
    const auto& texture_uploads = compiler.uploads();
    gpu::RecordFrameUploads(command, vertex_transfer, vertex_buffer,
                            static_cast<uint32_t>(vertex_bytes), segment_transfer, segment_buffer,
                            static_cast<uint32_t>(segment_bytes), texture_uploads);
    Executor executor(state.device, command, vertex_buffer, segment_buffer, state, frame.width,
                      frame.height);
    if (!executor.Execute(compiler.ops(), compiler.scissors())) {
      cleanup();
      return false;
    }
    // Capture compares the tile composition with the retained frame target.
    bool tile_cache_updated = false;
    if (out != nullptr) {
      tile_cache_updated = gpu::UpdateTileCache(command, state, frame, damage, current);
      if (!tile_cache_updated) {
        cleanup();
        return false;
      }
    }
    if (present_window != nullptr) {
      // Acquire after recording so the display wait overlaps CPU recording.
      stage.WaitBegin();
      const bool acquired =
          gpu::AcquireSwapchain(ctx, command, static_cast<SDL_Window*>(present_window),
                                &swapchain_texture, &swapchain_width, &swapchain_height);
      stage.WaitEnd();
      if (!acquired) {
        cleanup();
        return false;
      }
      // Only a scaled swapchain needs the border-aware tile compositor; 1:1
      // keeps the cheaper retained full-frame blit.
      if (!tile_cache_updated &&
          (swapchain_width != frame.width || swapchain_height != frame.height) &&
          !gpu::UpdateTileCache(command, state, frame, damage, current)) {
        cleanup();
        return false;
      }
      if (!gpu::PresentOutput(state, ctx, command, swapchain_texture, swapchain_width,
                              swapchain_height, &ctx->stats.present_tile_blits)) {
        cleanup();
        return false;
      }
    }
    if (out != nullptr) {
      SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(command);
      SDL_GPUTextureRegion download_region = {};
      download_region.texture = compiler.main_target()->texture;
      download_region.w = frame.width;
      download_region.h = frame.height;
      download_region.d = 1;
      SDL_GPUTextureTransferInfo download_target = {};
      download_target.transfer_buffer = download_transfer;
      download_target.offset = 0;
      download_target.pixels_per_row = frame.width;
      download_target.rows_per_layer = frame.height;
      SDL_DownloadFromGPUTexture(copy, &download_region, &download_target);
      SDL_EndGPUCopyPass(copy);
      if (presenting) {
        ++ctx->present_stats.present_readbacks;
      } else {
        ++ctx->present_stats.gpu_readbacks;
      }
    }

    if (present_window != nullptr) {
      submitted = true;
      stage.SubmitBegin();
      SDL_SubmitGPUCommandBuffer(command);
      stage.SubmitEnd();
      command = nullptr;
      ++ctx->present_stats.present_submits;
      ++ctx->present_stats.gpu_submits;
    } else {
      stage.SubmitBegin();
      SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(command);
      stage.SubmitEnd();
      submitted = true;
      command = nullptr;
      ++ctx->present_stats.gpu_submits;
      stage.GpuWaitBegin();
      if (fence != nullptr) {
        SDL_WaitForGPUFences(state.device, true, &fence, 1);
        SDL_ReleaseGPUFence(state.device, fence);
      } else {
        SDL_WaitForGPUIdle(state.device);
        ++ctx->present_stats.gpu_idle_waits;
      }
      stage.GpuWaitEnd();
    }

    uint64_t rendered_pixels = static_cast<uint64_t>(frame.width) * frame.height;
    if (damage.has_damage && !damage.full) {
      rendered_pixels = 0;
      for (const wy_rect& rect : damage.rects) {
        const float x0 = std::max(0.0f, rect.x);
        const float y0 = std::max(0.0f, rect.y);
        const float x1 = std::min(static_cast<float>(frame.width), rect.x + rect.w);
        const float y1 = std::min(static_cast<float>(frame.height), rect.y + rect.h);
        if (x1 > x0 && y1 > y0) {
          rendered_pixels += static_cast<uint64_t>(x1 - x0) * static_cast<uint64_t>(y1 - y0);
        }
      }
    }
    if (damage.has_damage) {
      ctx->present_stats.damage_pixels += rendered_pixels;
      ctx->present_stats.rendered_pixels += rendered_pixels;
    }
    if (presenting) {
      ++ctx->present_stats.present_frames;
      ctx->present_stats.present_tile_blits += ctx->stats.present_tile_blits;
      if (ctx->stats.present_tile_blits == 0) {
        ++ctx->present_stats.present_fullframe_presents;
      }
      if (target_resized) {
        ++ctx->present_stats.frame_target_allocations;
      } else {
        ++ctx->present_stats.frame_target_reuses;
      }
      stage.MarkPresented();
    }

    if (out == nullptr) {
      state.frame_analysis.swap(current);
      wenyi::InvalidateFrameAnalysisCache(frame);
      state.frame_valid = true;
      state.frame_clear = frame.clear_color;
      state.cached_image = {};
      gpu::PublishFrameStats(ctx, frame, state, compiler, state.frame_analysis, damage);
      compiler.ReleaseUploads();
      gpu::EndLayerCacheFrame(state);
      return true;
    }

    out->width = frame.width;
    out->height = frame.height;
    out->stride = frame.width * 4;
    out->rgba.resize(static_cast<size_t>(out->stride) * out->height);
    const void* read = SDL_MapGPUTransferBuffer(state.device, download_transfer, false);
    if (read == nullptr) {
      cleanup();
      return false;
    }
    std::memcpy(out->rgba.data(), read, out->rgba.size());
    SDL_UnmapGPUTransferBuffer(state.device, download_transfer);
    gpu::NormalizeReadback(state, out->rgba);
    state.frame_analysis.swap(current);
    wenyi::InvalidateFrameAnalysisCache(frame);
    state.frame_valid = true;
    state.frame_clear = frame.clear_color;
    if (out != nullptr) {
      state.cached_image = *out;
    }
    gpu::PublishFrameStats(ctx, frame, state, compiler, state.frame_analysis, damage);
    SDL_ReleaseGPUTransferBuffer(state.device, download_transfer);
    compiler.ReleaseUploads();
    gpu::EndLayerCacheFrame(state);
    return true;
  } catch (...) {
    return false;
  }
}
bool RenderGpu(wy_context* ctx, const FrameSnapshot& frame, Image* out) {
  return RenderGpuInternal(ctx, frame, out, nullptr, WY_PRESENT_MODE_DEFAULT, 0);
}
bool GpuPresent(wy_context* ctx, const FrameSnapshot& frame, void* native_window,
                int32_t present_mode, uint32_t max_frames_in_flight) {
  if (ctx == nullptr || native_window == nullptr) {
    return false;
  }
  if (gpu::PresentWindowMinimized(native_window)) {
    return true;
  }
  return RenderGpuInternal(ctx, frame, nullptr, native_window, present_mode, max_frames_in_flight);
}
}  // namespace wenyi

#else

namespace wenyi {

bool GpuAvailable() { return false; }
const char* GpuDriverLabel() { return "SDL3 GPU (unavailable)"; }
bool RenderGpu(wy_context*, const FrameSnapshot&, Image*) { return false; }
bool GpuSupportsPresentMode(wy_context*, void*, int32_t) { return false; }
bool GpuEnsureFramesInFlight(wy_context*, uint32_t) { return false; }
bool GpuAttachSurface(wy_context*, void*, int32_t) { return false; }
void GpuDetachSurface(wy_context*, void*) {}
bool GpuPresent(wy_context*, const FrameSnapshot&, void*, int32_t, uint32_t) { return false; }
void ReleaseGpuContextResources() {}
void ShutdownGpu() {}

}  // namespace wenyi

#endif
