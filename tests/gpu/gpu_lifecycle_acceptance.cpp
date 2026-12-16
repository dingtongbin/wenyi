// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <SDL3/SDL.h>

#include <cstdint>
#include <cstdio>

#include "gpu_internal.h"
#include "wenyi/wenyi.h"

namespace {

// Device creation must not compile or allocate feature pipelines. A rect-only
// scene exercises the rect batch and static white/vertex resources; text, path,
// effect, output-conversion, tile and View3D resources must still be absent.
bool CheckLazyResources(wenyi::gpu::GpuState& state, bool rendered, bool allow_tile,
                        const char* label) {
  std::lock_guard<std::mutex> lock(state.mutex);
  if (state.device == nullptr || !state.available) {
    std::fprintf(stderr, "%s: device unavailable\n", label);
    return false;
  }
  if (!rendered) {
    const bool lazy =
        state.vertex_shader == nullptr && state.rect_vertex_shader == nullptr &&
        state.quad_shader == nullptr && state.white == nullptr && state.white_transfer == nullptr &&
        state.output_vertex_buffer == nullptr && state.sampler_linear == nullptr &&
        state.sampler_nearest == nullptr && state.rect_unclipped_pipeline == nullptr &&
        state.view3d_vertex_shader == nullptr && state.view3d_cull_pipeline == nullptr;
    if (!lazy) {
      std::fprintf(stderr, "%s: device creation eagerly built GPU resources\n", label);
      return false;
    }
    return true;
  }
  const bool static_ready =
      state.rect_vertex_shader != nullptr && state.rect_unclipped_shader != nullptr &&
      state.rect_unclipped_pipeline != nullptr && state.white != nullptr &&
      state.white_transfer != nullptr && state.output_vertex_buffer != nullptr &&
      state.output_vertex_transfer != nullptr && state.sampler_linear != nullptr &&
      state.sampler_nearest != nullptr;
  const bool features_lazy =
      state.glyph_shader == nullptr && state.glyph_pipeline == nullptr &&
      state.path_shader == nullptr && state.path_pipeline == nullptr &&
      state.path_mask_pipeline == nullptr && state.layer_shader == nullptr &&
      state.layer_pipeline == nullptr && state.recolor_shader == nullptr &&
      state.recolor_pipeline == nullptr && state.blur_shader == nullptr &&
      state.blur_pipeline == nullptr && state.composite_shader == nullptr &&
      state.composite_pipeline == nullptr && state.output_shader == nullptr &&
      state.output_pipeline == nullptr && state.view3d_vertex_shader == nullptr &&
      state.view3d_fragment_shader == nullptr && state.view3d_cull_pipeline == nullptr &&
      state.view3d_nocull_pipeline == nullptr && state.view3d_cull_msaa_pipeline == nullptr &&
      state.view3d_nocull_msaa_pipeline == nullptr;
  bool tile_ok = true;
  bool backend_ok = true;
  if (!allow_tile) {
    tile_ok = state.tile_shader == nullptr && state.tile_pipeline == nullptr;
    if (state.driver == wenyi::gpu::GpuDriver::kVulkan) {
      // The Vulkan 1:1 SDR present is a texture copy, so the blit pipeline is
      // not created either.
      backend_ok = state.vertex_shader == nullptr && state.blit_shader == nullptr &&
                   state.blit_pipeline == nullptr;
    } else {
      backend_ok = state.vertex_shader != nullptr && state.blit_shader != nullptr &&
                   state.blit_pipeline != nullptr;
    }
  }
  if (!static_ready || !features_lazy || !tile_ok || !backend_ok) {
    std::fprintf(
        stderr,
        "%s: lazy GPU resource state invalid (static=%d lazy=%d tile=%d backend=%d driver=%d "
        "glyph=%d path=%d mask=%d layer=%d recolor=%d blur=%d composite=%d output=%d tile_p=%d "
        "view3d=%d vertex=%d blit=%d)\n",
        label, static_ready ? 1 : 0, features_lazy ? 1 : 0, tile_ok ? 1 : 0, backend_ok ? 1 : 0,
        static_cast<int>(state.driver), state.glyph_pipeline != nullptr,
        state.path_pipeline != nullptr, state.path_mask_pipeline != nullptr,
        state.layer_pipeline != nullptr, state.recolor_pipeline != nullptr,
        state.blur_pipeline != nullptr, state.composite_pipeline != nullptr,
        state.output_pipeline != nullptr, state.tile_pipeline != nullptr,
        state.view3d_cull_pipeline != nullptr, state.vertex_shader != nullptr,
        state.blit_pipeline != nullptr);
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
  wy_style_init(&root_style);
  root_style.background = wy_color{10, 14, 24, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_style box_style = {};
  wy_style_init(&box_style);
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

  if (!CheckLazyResources(wenyi::gpu::State(), false, false, "after context create")) {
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
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  if (wy_present(ctx, surface) != WY_OK) {
    std::fprintf(stderr, "initial present failed\n");
    return 1;
  }
  if (!CheckLazyResources(wenyi::gpu::State(), true, false, "after initial present")) {
    return 1;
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
  if (!CheckLazyResources(wenyi::gpu::State(), true, true, "after device-loss recovery")) {
    return 1;
  }

  wy_present_stats stats = {};
  wy_present_stats_init(&stats);
  wy_context_get_present_stats(ctx, &stats);
  std::printf("lifecycle acceptance ok: minimized=%d restored=%d present_frames=%u idle_waits=%u\n",
              static_cast<int>(minimized), static_cast<int>(restored), stats.present_frames,
              stats.gpu_idle_waits);
  wy_surface_destroy(surface);
  wy_context_destroy(ctx);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}
