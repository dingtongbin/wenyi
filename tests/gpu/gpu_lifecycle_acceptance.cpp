// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <SDL3/SDL.h>

#include <cstdint>
#include <cstdio>

#include "gpu_internal.h"
#include "gpu_renderer.h"
#include "wenyi/wenyi.h"

namespace {

// Device initialization prewarms the minimal common 2D resource set needed by
// a first ordinary 2D frame: static upload/sampler resources plus the rect
// batch, text/glyph and image/quad pipelines. Path/clip-mask, effect, HDR
// output, scaled-tile and View3D resources must still stay lazy.
bool CheckPrewarmedResources(wenyi::gpu::GpuState& state, bool allow_tile, const char* label) {
  std::lock_guard<std::mutex> lock(state.mutex);
  if (state.device == nullptr || !state.available) {
    std::fprintf(stderr, "%s: device unavailable\n", label);
    return false;
  }
  const bool static_ready = state.white != nullptr && state.white_transfer != nullptr &&
                            state.output_vertex_buffer != nullptr &&
                            state.output_vertex_transfer != nullptr &&
                            state.sampler_linear != nullptr && state.sampler_nearest != nullptr;
  const bool common_shaders = state.vertex_shader != nullptr &&
                              state.rect_vertex_shader != nullptr && state.quad_shader != nullptr &&
                              state.glyph_shader != nullptr && state.rect_shader != nullptr &&
                              state.rect_unclipped_shader != nullptr;
  const bool common_pipelines = state.quad_pipeline != nullptr && state.glyph_pipeline != nullptr &&
                                state.rect_pipeline != nullptr &&
                                state.rect_unclipped_pipeline != nullptr;
  const bool features_lazy =
      state.path_shader == nullptr && state.path_pipeline == nullptr &&
      state.path_mask_pipeline == nullptr && state.layer_shader == nullptr &&
      state.layer_pipeline == nullptr && state.recolor_shader == nullptr &&
      state.recolor_pipeline == nullptr && state.blur_shader == nullptr &&
      state.blur_pipeline == nullptr && state.composite_shader == nullptr &&
      state.composite_pipeline == nullptr && state.clear_pipeline == nullptr &&
      state.output_shader == nullptr && state.output_pipeline == nullptr &&
      state.view3d_vertex_shader == nullptr && state.view3d_fragment_shader == nullptr &&
      state.view3d_cull_pipeline == nullptr && state.view3d_nocull_pipeline == nullptr &&
      state.view3d_cull_msaa_pipeline == nullptr && state.view3d_nocull_msaa_pipeline == nullptr;
  const bool tile_lazy =
      allow_tile || (state.tile_shader == nullptr && state.tile_pipeline == nullptr);
  bool backend_ok = true;
  if (state.driver == wenyi::gpu::GpuDriver::kVulkan) {
    // The Vulkan 1:1 SDR present is a texture copy, so the blit pipeline stays
    // lazy on that backend.
    backend_ok = state.blit_shader == nullptr && state.blit_pipeline == nullptr;
  } else {
    backend_ok = state.blit_shader != nullptr && state.blit_pipeline != nullptr;
  }
  const bool atlas_empty = state.glyph_atlas_page_count == 0 && state.glyph_atlas_entries.empty() &&
                           state.glyph_textures.empty();
  if (!static_ready || !common_shaders || !common_pipelines || !features_lazy || !tile_lazy ||
      !backend_ok || !atlas_empty) {
    std::fprintf(
        stderr,
        "%s: prewarmed GPU resource state invalid (static=%d shaders=%d pipelines=%d lazy=%d "
        "tile=%d backend=%d atlas_empty=%d driver=%d rect=%d rectU=%d glyph=%d quad=%d path=%d "
        "mask=%d layer=%d recolor=%d blur=%d composite=%d clear=%d output=%d tile_p=%d blit=%d "
        "blit_s=%d view3d=%d)\n",
        label, static_ready ? 1 : 0, common_shaders ? 1 : 0, common_pipelines ? 1 : 0,
        features_lazy ? 1 : 0, tile_lazy ? 1 : 0, backend_ok ? 1 : 0, atlas_empty ? 1 : 0,
        static_cast<int>(state.driver), state.rect_pipeline != nullptr,
        state.rect_unclipped_pipeline != nullptr, state.glyph_pipeline != nullptr,
        state.quad_pipeline != nullptr, state.path_shader != nullptr,
        state.path_mask_pipeline != nullptr, state.layer_pipeline != nullptr,
        state.recolor_pipeline != nullptr, state.blur_pipeline != nullptr,
        state.composite_pipeline != nullptr, state.clear_pipeline != nullptr,
        state.output_pipeline != nullptr, state.tile_pipeline != nullptr,
        state.blit_pipeline != nullptr, state.blit_shader != nullptr,
        state.view3d_cull_pipeline != nullptr);
    return false;
  }
  return true;
}

// Closing the last GPU context must release rebuildable caches, frame targets
// and stream buffers while keeping the process-wide device, shaders, pipelines
// and static resources warm for a later context.
bool CheckIdleWarmDevice(wenyi::gpu::GpuState& state, SDL_GPUDevice* expected_device,
                         SDL_GPUGraphicsPipeline* expected_rect_pipeline,
                         SDL_GPUShader* expected_glyph_shader, SDL_GPUTexture* expected_white,
                         const char* label) {
  std::lock_guard<std::mutex> lock(state.mutex);
  bool pools_empty = true;
  for (const auto& pool : state.transient_pools) {
    pools_empty = pools_empty && pool.empty();
  }
  bool streams_empty = true;
  for (const auto& stream : state.vertex_streams) {
    streams_empty = streams_empty && stream.buffer == nullptr && stream.transfer == nullptr &&
                    stream.capacity == 0;
  }
  for (const auto& stream : state.segment_streams) {
    streams_empty = streams_empty && stream.buffer == nullptr && stream.transfer == nullptr &&
                    stream.capacity == 0;
  }
  const bool warm = state.device == expected_device && state.device != nullptr && state.available &&
                    state.rect_unclipped_pipeline == expected_rect_pipeline &&
                    state.rect_unclipped_pipeline != nullptr &&
                    state.glyph_shader == expected_glyph_shader && state.glyph_shader != nullptr &&
                    state.white == expected_white && state.white != nullptr &&
                    state.sampler_linear != nullptr && state.sampler_nearest != nullptr &&
                    state.output_vertex_buffer != nullptr && state.white_transfer != nullptr &&
                    state.output_vertex_transfer != nullptr && state.rect_pipeline != nullptr &&
                    state.quad_pipeline != nullptr && state.glyph_pipeline != nullptr;
  const bool clean = state.owner_serial == 0 && state.resource_generation == 0 &&
                     state.tile_entries.empty() && state.layer_cache.empty() && pools_empty &&
                     streams_empty && state.glyph_atlas_page_count == 0 &&
                     state.glyph_atlas_entries.empty() && state.glyph_textures.empty() &&
                     state.image_textures.empty() && state.gradient_textures.empty() &&
                     state.path_geometry_cache.empty() && state.frame_target.texture == nullptr &&
                     state.frame_width == 0 && state.frame_height == 0 && !state.frame_valid &&
                     state.cached_image.rgba.empty() && state.frame_analysis.empty() &&
                     state.surface_windows.empty() && state.surface_configs.empty() &&
                     state.attached_window == nullptr && state.retained_snapshot == nullptr &&
                     state.output_pipeline == nullptr && state.output_mode == 0 &&
                     !state.output_hdr && state.swapchain_format == state.target_format;
  if (!warm || !clean) {
    std::fprintf(stderr,
                 "%s: idle GPU lifecycle invalid (warm=%d clean=%d device=%d rectU=%d glyph_s=%d "
                 "pools=%d streams=%d target=%d frame=%dx%d owner=%llu tiles=%zu layers=%zu "
                 "output=%d mode=%d swap=%d target_fmt=%d)\n",
                 label, warm ? 1 : 0, clean ? 1 : 0, state.device != nullptr,
                 state.rect_unclipped_pipeline != nullptr, state.glyph_shader != nullptr,
                 pools_empty ? 1 : 0, streams_empty ? 1 : 0, state.frame_target.texture != nullptr,
                 state.frame_width, state.frame_height,
                 static_cast<unsigned long long>(state.owner_serial), state.tile_entries.size(),
                 state.layer_cache.size(), state.output_pipeline != nullptr, state.output_mode,
                 static_cast<int>(state.swapchain_format), static_cast<int>(state.target_format));
    return false;
  }
  return true;
}

// The transient effect-target pool must share one byte budget across all ring
// slots. Synthetic entries use the persistent white texture only as a marker so
// the budget check does not need to allocate over 100 MB of real textures.
bool CheckTransientPoolGlobalBudget() {
  wenyi::gpu::GpuState& state = wenyi::gpu::State();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (state.device == nullptr || state.white == nullptr) {
    return false;
  }
  const bool saved_enabled = state.transient_pool_enabled;
  const uint32_t saved_slot = state.transient_slot;
  const uint32_t saved_frames = state.frames_in_flight;
  for (auto& pool : state.transient_pools) {
    pool.clear();
  }
  wenyi::gpu::TransientTexture heavy;
  heavy.texture = state.white;
  heavy.width = 4096;
  heavy.height = 4096;
  heavy.format = state.target_format;
  heavy.mask = false;
  heavy.used = false;
  // Two unmarked 64 MB entries already exceed the 96 MB global pool budget.
  state.transient_pools[0].push_back(heavy);
  state.transient_pools[1].push_back(heavy);
  state.transient_pool_enabled = true;
  state.transient_slot = 2;
  state.frames_in_flight = 2;
  wenyi::gpu::Target target;
  std::vector<SDL_GPUTexture*> owned;
  const bool created = wenyi::gpu::CreateEffectTarget(
      state, 64, 64, false, SDL_FColor{0.0f, 0.0f, 0.0f, 0.0f}, nullptr, &target, &owned);
  // With the global budget enforced the request falls back to an unpooled
  // target instead of adding a third pooled texture.
  const bool budget_ok =
      created && owned.size() == 1 && owned[0] != nullptr && state.transient_pools[2].empty();
  if (!owned.empty() && owned[0] != nullptr) {
    SDL_ReleaseGPUTexture(state.device, owned[0]);
  }
  for (auto& pool : state.transient_pools) {
    pool.clear();
  }
  state.transient_pool_enabled = saved_enabled;
  state.transient_slot = saved_slot;
  state.frames_in_flight = saved_frames;
  return budget_ok;
}

bool CaptureRedPixel(wy_context* ctx, int x, int y) {
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    std::fprintf(stderr, "capture failed: %s\n", wy_context_last_error(ctx));
    return false;
  }
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
  bool ok = pixels != nullptr && x >= 0 && y >= 0 && static_cast<uint32_t>(x) < width &&
            static_cast<uint32_t>(y) < height;
  if (ok) {
    const uint8_t* pixel = pixels + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4;
    ok = pixel[0] > 150 && pixel[1] < 120 && pixel[2] < 120;
  }
  wy_image_release(image);
  return ok;
}

wy_surface* CreateSurface(wy_context* ctx, SDL_Window* window, int width, int height) {
  wy_surface_desc desc = {};
  wy_surface_desc_init(&desc);
  desc.native_window = window;
  desc.width = width;
  desc.height = height;
  return wy_surface_create(ctx, &desc);
}

}  // namespace

int main(int argc, char** argv) {
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    std::printf("lifecycle acceptance skipped: SDL video unavailable\n");
    return 77;
  }
  SDL_Window* window = SDL_CreateWindow("wenyi lifecycle acceptance", 320, 200, 0);
  if (window == nullptr) {
    SDL_Quit();
    std::printf("lifecycle acceptance skipped: window unavailable\n");
    return 77;
  }
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  config.gpu_driver = argc > 1 ? argv[1] : nullptr;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    SDL_DestroyWindow(window);
    SDL_Quit();
    std::printf("lifecycle acceptance skipped: GPU context unavailable\n");
    return 77;
  }

  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{10, 14, 24, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.position = WY_POSITION_ABSOLUTE;
  box_style.left.kind = WY_LENGTH_PX;
  box_style.left.value = 20.0f;
  box_style.top.kind = WY_LENGTH_PX;
  box_style.top.value = 20.0f;
  box_style.width.kind = WY_LENGTH_PX;
  box_style.width.value = 120.0f;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.height.value = 90.0f;
  box_style.background = wy_color{230, 50, 45, 255};
  wy_box_create(ctx, wy_context_root(ctx), &box_style);

  if (!CheckPrewarmedResources(wenyi::gpu::State(), false, "after context create")) {
    wy_context_destroy(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }
  wy_surface* surface = CreateSurface(ctx, window, 320, 200);
  if (surface == nullptr) {
    wy_context_destroy(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    std::fprintf(stderr, "lifecycle surface create failed\n");
    return 1;
  }
  if (!CheckPrewarmedResources(wenyi::gpu::State(), false, "after surface attach")) {
    return 1;
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  if (wy_present(ctx, surface) != WY_OK) {
    std::fprintf(stderr, "initial present failed\n");
    return 1;
  }
  if (!CheckPrewarmedResources(wenyi::gpu::State(), false, "after initial present")) {
    return 1;
  }
  {
    // Repeated clean presents must enter the retained-frame fast path without
    // reconfiguring the swapchain or recompiling unchanged commands.
    wy_present_stats present_before = {};
    wy_present_stats_init(&present_before);
    wy_context_get_present_stats(ctx, &present_before);
    uint64_t skips_before = 0;
    {
      wenyi::gpu::GpuState& state = wenyi::gpu::State();
      std::lock_guard<std::mutex> lock(state.mutex);
      skips_before = state.retained_frame_skips;
    }
    for (int repeat = 0; repeat < 4; ++repeat) {
      wy_context_commit(ctx, WY_COMMIT_FORCE);
      if (wy_present(ctx, surface) != WY_OK) {
        std::fprintf(stderr, "repeated static present failed\n");
        return 1;
      }
    }
    wy_present_stats present_after = {};
    wy_present_stats_init(&present_after);
    wy_context_get_present_stats(ctx, &present_after);
    wenyi::gpu::GpuState& state = wenyi::gpu::State();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (state.retained_frame_skips - skips_before < 2 ||
        present_after.present_configures != present_before.present_configures ||
        present_after.present_frames - present_before.present_frames != 4) {
      std::fprintf(stderr, "retained static fast path did not reuse clean frames\n");
      return 1;
    }
  }
  {
    // An output-format change after conversion setup must not leave the SDR
    // surface fast-hitting stale HDR output state. The attach cache refreshes
    // through SetOutputFormat and restores the surface's cached SDR format.
    wy_present_stats before_switch = {};
    wy_present_stats_init(&before_switch);
    wy_context_get_present_stats(ctx, &before_switch);
    if (!wenyi::gpu::ConfigureHdrConversion(config.gpu_driver)) {
      std::fprintf(stderr, "output-format conversion setup failed\n");
      return 1;
    }
    {
      wenyi::gpu::GpuState& state = wenyi::gpu::State();
      std::lock_guard<std::mutex> lock(state.mutex);
      if (state.output_mode != 1 || !state.output_hdr ||
          state.swapchain_format != SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM ||
          state.target_format != SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM ||
          state.retained_snapshot != nullptr) {
        std::fprintf(stderr, "HDR conversion did not switch output state cleanly\n");
        return 1;
      }
    }
    if (wy_present(ctx, surface) != WY_OK) {
      std::fprintf(stderr, "present after HDR conversion failed: %s\n", wy_context_last_error(ctx));
      return 1;
    }
    {
      wenyi::gpu::GpuState& state = wenyi::gpu::State();
      std::lock_guard<std::mutex> lock(state.mutex);
      if (state.output_mode != 0 || state.output_hdr ||
          state.target_format != state.swapchain_format || state.retained_snapshot != nullptr ||
          state.attached_window != window || state.attached_output_mode != 0 ||
          state.attached_hdr || state.attached_target_format != state.target_format ||
          state.attached_swapchain_format != state.swapchain_format ||
          state.attached_output_generation != state.output_format_generation) {
        std::fprintf(stderr,
                     "surface attach cache left stale output state (mode=%d hdr=%d "
                     "attached_mode=%d attached_window=%d)\n",
                     state.output_mode, state.output_hdr ? 1 : 0, state.attached_output_mode,
                     state.attached_window == window ? 1 : 0);
        return 1;
      }
    }
    wy_present_stats after_switch = {};
    wy_present_stats_init(&after_switch);
    wy_context_get_present_stats(ctx, &after_switch);
    if (after_switch.present_configures != before_switch.present_configures ||
        after_switch.present_frames - before_switch.present_frames != 1) {
      std::fprintf(stderr, "output-format refresh unexpectedly reconfigured the swapchain\n");
      return 1;
    }
    if (!CaptureRedPixel(ctx, 40, 40)) {
      std::fprintf(stderr, "pixels after HDR output refresh did not recover\n");
      return 1;
    }
  }
  {
    // Switching between two surfaces with different cached swapchain formats
    // must reapply each surface's saved format and never fast-hit a stale one.
    SDL_Window* extra_window = SDL_CreateWindow("wenyi lifecycle extra surface", 160, 100, 0);
    if (extra_window == nullptr) {
      std::fprintf(stderr, "extra surface window create failed\n");
      return 1;
    }
    if (!wenyi::GpuAttachSurface(ctx, extra_window, WY_PRESENT_MODE_VSYNC)) {
      SDL_DestroyWindow(extra_window);
      std::fprintf(stderr, "extra surface attach failed\n");
      return 1;
    }
    SDL_GPUTextureFormat original_format = SDL_GPU_TEXTUREFORMAT_INVALID;
    {
      wenyi::gpu::GpuState& state = wenyi::gpu::State();
      std::lock_guard<std::mutex> lock(state.mutex);
      const auto original_it = state.surface_configs.find(window);
      if (original_it == state.surface_configs.end()) {
        SDL_DestroyWindow(extra_window);
        std::fprintf(stderr, "original surface config missing\n");
        return 1;
      }
      original_format = original_it->second.swapchain_format;
      const SDL_GPUTextureFormat alternate_format =
          original_format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM
              ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM
              : SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
      state.surface_configs[extra_window].swapchain_format = alternate_format;
    }
    if (!wenyi::gpu::ConfigureHdrConversion(config.gpu_driver)) {
      SDL_DestroyWindow(extra_window);
      std::fprintf(stderr, "format-switch conversion setup failed\n");
      return 1;
    }
    if (!wenyi::GpuAttachSurface(ctx, extra_window, WY_PRESENT_MODE_VSYNC)) {
      SDL_DestroyWindow(extra_window);
      std::fprintf(stderr, "differently formatted surface attach failed\n");
      return 1;
    }
    {
      wenyi::gpu::GpuState& state = wenyi::gpu::State();
      std::lock_guard<std::mutex> lock(state.mutex);
      const SDL_GPUTextureFormat alternate_format =
          state.surface_configs[extra_window].swapchain_format;
      if (state.attached_window != extra_window || state.output_mode != 0 || state.output_hdr ||
          state.swapchain_format != alternate_format || state.target_format != alternate_format ||
          state.attached_swapchain_format != state.swapchain_format ||
          state.attached_target_format != state.target_format ||
          state.attached_output_generation != state.output_format_generation) {
        SDL_DestroyWindow(extra_window);
        std::fprintf(stderr, "differently formatted surface did not apply cached format\n");
        return 1;
      }
    }
    if (!wenyi::GpuAttachSurface(ctx, window, WY_PRESENT_MODE_VSYNC)) {
      SDL_DestroyWindow(extra_window);
      std::fprintf(stderr, "original surface reattach failed\n");
      return 1;
    }
    {
      wenyi::gpu::GpuState& state = wenyi::gpu::State();
      std::lock_guard<std::mutex> lock(state.mutex);
      if (state.attached_window != window || state.output_mode != 0 || state.output_hdr ||
          state.swapchain_format != original_format || state.target_format != original_format ||
          state.attached_swapchain_format != state.swapchain_format ||
          state.attached_output_generation != state.output_format_generation) {
        SDL_DestroyWindow(extra_window);
        std::fprintf(stderr, "original surface format was not restored after switch\n");
        return 1;
      }
    }
    if (!CaptureRedPixel(ctx, 40, 40)) {
      SDL_DestroyWindow(extra_window);
      std::fprintf(stderr, "pixels after surface format switch did not recover\n");
      return 1;
    }
    for (int repeat = 0; repeat < 2; ++repeat) {
      wy_context_commit(ctx, WY_COMMIT_FORCE);
      if (wy_present(ctx, surface) != WY_OK) {
        SDL_DestroyWindow(extra_window);
        std::fprintf(stderr, "post-switch clean present failed\n");
        return 1;
      }
    }
    {
      wenyi::gpu::GpuState& state = wenyi::gpu::State();
      std::lock_guard<std::mutex> lock(state.mutex);
      if (state.retained_snapshot == nullptr) {
        SDL_DestroyWindow(extra_window);
        std::fprintf(stderr, "post-switch present did not repopulate retained identity\n");
        return 1;
      }
    }
    // Detaching a non-last surface must still clear retained identity.
    wenyi::GpuDetachSurface(ctx, extra_window);
    {
      wenyi::gpu::GpuState& state = wenyi::gpu::State();
      std::lock_guard<std::mutex> lock(state.mutex);
      if (state.retained_snapshot != nullptr || state.attached_window != window ||
          state.surface_configs.find(extra_window) != state.surface_configs.end()) {
        SDL_DestroyWindow(extra_window);
        std::fprintf(stderr, "non-last surface detach left retained identity or cache\n");
        return 1;
      }
    }
    SDL_DestroyWindow(extra_window);
  }
  if (!CheckTransientPoolGlobalBudget()) {
    std::fprintf(stderr, "transient target pool exceeded the global byte budget\n");
    return 1;
  }

  SDL_MinimizeWindow(window);
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  const wy_status minimized = wy_present(ctx, surface);
  SDL_RestoreWindow(window);
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  const wy_status restored = wy_present(ctx, surface);
  if (minimized != WY_OK || restored != WY_OK || !CaptureRedPixel(ctx, 40, 40)) {
    std::fprintf(stderr, "minimize/restore failed: minimized=%d restored=%d\n",
                 static_cast<int>(minimized), static_cast<int>(restored));
    return 1;
  }

  wy_surface_destroy(surface);
  {
    // The last detached surface releases rebuildable GPU caches immediately.
    wenyi::gpu::GpuState& state = wenyi::gpu::State();
    std::lock_guard<std::mutex> lock(state.mutex);
    bool pools_empty = true;
    for (const auto& pool : state.transient_pools) {
      pools_empty = pools_empty && pool.empty();
    }
    if (!state.tile_entries.empty() || !state.layer_cache.empty() || !pools_empty ||
        state.owner_serial != 0) {
      std::fprintf(stderr, "last-surface detach did not trim rebuildable GPU caches\n");
      return 1;
    }
  }
  SDL_DestroyWindow(window);
  window = SDL_CreateWindow("wenyi lifecycle acceptance restored", 360, 220, 0);
  if (window == nullptr) {
    std::fprintf(stderr, "surface-loss window recreate failed\n");
    return 1;
  }
  surface = CreateSurface(ctx, window, 320, 200);
  if (surface == nullptr) {
    std::fprintf(stderr, "surface-loss surface recreate failed\n");
    return 1;
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  if (wy_present(ctx, surface) != WY_OK || !CaptureRedPixel(ctx, 40, 40)) {
    std::fprintf(stderr, "surface-loss recovery failed\n");
    return 1;
  }

  // Simulate a device loss at the backend boundary. The next present must
  // recreate the shared device, lazily rebuild only the resources the scene
  // uses, and recover the target.
  wenyi::gpu::Destroy(wenyi::gpu::State());
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  if (wy_present(ctx, surface) != WY_OK || !CaptureRedPixel(ctx, 40, 40)) {
    std::fprintf(stderr, "device-loss recovery failed\n");
    return 1;
  }
  // The recreated window is 360x220 while the surface is 320x200, so this
  // present legitimately uses the scaled tile pipeline; only unrelated feature
  // pipelines must still stay lazy.
  if (!CheckPrewarmedResources(wenyi::gpu::State(), true, "after device-loss recovery")) {
    return 1;
  }

  wy_present_stats stats = {};
  wy_present_stats_init(&stats);
  wy_context_get_present_stats(ctx, &stats);
  std::printf("lifecycle acceptance ok: minimized=%d restored=%d present_frames=%u idle_waits=%u\n",
              static_cast<int>(minimized), static_cast<int>(restored), stats.present_frames,
              stats.gpu_idle_waits);

  // The last context destroy must keep the process-wide device, shaders,
  // pipelines and static resources warm while releasing rebuildable per-context
  // state. A later context must reuse the same warm resources.
  wy_surface_destroy(surface);
  SDL_GPUDevice* warm_device = nullptr;
  SDL_GPUGraphicsPipeline* warm_rect_pipeline = nullptr;
  SDL_GPUShader* warm_glyph_shader = nullptr;
  SDL_GPUTexture* warm_white = nullptr;
  {
    wenyi::gpu::GpuState& state = wenyi::gpu::State();
    std::lock_guard<std::mutex> lock(state.mutex);
    warm_device = state.device;
    warm_rect_pipeline = state.rect_unclipped_pipeline;
    warm_glyph_shader = state.glyph_shader;
    warm_white = state.white;
  }
  wy_context_destroy(ctx);
  if (!CheckIdleWarmDevice(wenyi::gpu::State(), warm_device, warm_rect_pipeline, warm_glyph_shader,
                           warm_white, "after last context destroy")) {
    return 1;
  }

  wy_context* second_ctx = nullptr;
  if (wy_context_create_ex(&config, &second_ctx) != WY_OK || second_ctx == nullptr) {
    std::fprintf(stderr, "warm second context create failed\n");
    return 1;
  }
  {
    wenyi::gpu::GpuState& state = wenyi::gpu::State();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (state.device != warm_device || state.rect_unclipped_pipeline != warm_rect_pipeline ||
        state.glyph_shader != warm_glyph_shader || state.white != warm_white) {
      std::fprintf(stderr, "second context did not reuse the warm GPU device/resources\n");
      return 1;
    }
  }
  wy_style second_root = {};
  wy_style_init(&second_root, sizeof(second_root));
  second_root.background = wy_color{10, 14, 24, 255};
  wy_node_set_style(second_ctx, wy_context_root(second_ctx), &second_root);
  wy_box_create(second_ctx, wy_context_root(second_ctx), &box_style);
  if (!CaptureRedPixel(second_ctx, 40, 40)) {
    std::fprintf(stderr, "warm second context capture failed\n");
    return 1;
  }
  wy_context_destroy(second_ctx);
  if (!CheckIdleWarmDevice(wenyi::gpu::State(), warm_device, warm_rect_pipeline, warm_glyph_shader,
                           warm_white, "after second context destroy")) {
    return 1;
  }
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}
