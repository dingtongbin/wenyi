// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// W16c scale-safe tile presentation acceptance:
//   * a 1.5x/2x scaled swapchain presents through the border-aware device-pixel
//     tile compositor and matches the scaled full-frame composition
//     pixel-for-pixel;
//   * a localized content change invalidates only the tiles whose content hash
//     changed (one miss, one hit for a two-tile frame) and keeps the retained
//     frame target plus the scaled output equal to a clean reference render;
//   * an unchanged scaled present reuses every tile and does not fall back to a
//     full-frame blit; the retained destination mapping is reused instead of
//     rebuilt, while every present still issues one draw per tile;
//   * a damage-scoped tile hash reuses the previous command-to-tile ranges and
//     recomputes only the changed command;
//   * no present readback/download or GPU-idle wait is introduced.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "gpu_internal.h"
#include "wenyi/wenyi.h"

namespace {

constexpr int kFrameWidth = 512;
constexpr int kFrameHeight = 200;
constexpr int kExpectedTileCount = 2;  // (512 / 256) x ceil(200 / 256)
const char* g_driver = nullptr;

struct Raster {
  std::vector<uint8_t> rgba;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
};

struct Scene {
  wy_node panel_a = 0;
  wy_node bar_a = 0;
  wy_node panel_b = 0;
  wy_node change_box = 0;
};

struct Difference {
  std::size_t mismatches = 0;
  uint32_t maximum = 0;
};

struct PresentDelta {
  uint32_t tile_presents = 0;
  uint32_t fullframe_presents = 0;
  uint32_t readbacks = 0;
  uint32_t downloads = 0;
  uint32_t gpu_idle_waits = 0;
  uint64_t tile_blits = 0;
};

struct CompositionCounters {
  uint64_t plan_builds = 0;
  uint64_t plan_reuses = 0;
  uint64_t range_reuses = 0;
  uint64_t range_recomputes = 0;
};

struct CaseEvidence {
  float requested_scale = 0.0f;
  float actual_scale_x = 0.0f;
  float actual_scale_y = 0.0f;
  uint32_t destination_width = 0;
  uint32_t destination_height = 0;
  uint32_t tile_count = 0;
  uint32_t first_misses = 0;
  uint32_t retained_hits = 0;
  uint32_t retained_misses = 0;
  uint32_t partial_hits = 0;
  uint32_t partial_misses = 0;
  uint32_t first_hashed_tiles = 0;
  uint32_t retained_hashed_tiles = 0;
  uint32_t partial_hashed_tiles = 0;
  uint64_t static_plan_builds = 0;
  uint64_t static_plan_reuses = 0;
  uint64_t partial_plan_builds = 0;
  uint64_t partial_plan_reuses = 0;
  uint64_t post_partial_plan_builds = 0;
  uint64_t post_partial_plan_reuses = 0;
  PresentDelta partial_present;
  Difference retained_tiles_vs_frame;
  Difference partial_tiles_vs_frame;
  Difference partial_vs_clean_reference;
  uint64_t tile_cache_bytes = 0;
  uint64_t tile_cache_capacity_bytes = 0;
};

wy_style PanelStyle(float x, float y, float width, float height, wy_color background) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left = wy_length{WY_LENGTH_PX, x};
  style.top = wy_length{WY_LENGTH_PX, y};
  style.width = wy_length{WY_LENGTH_PX, width};
  style.height = wy_length{WY_LENGTH_PX, height};
  style.background = background;
  style.opacity = 0.78f;
  style.shadow_color = wy_color{0, 0, 0, 56};
  style.shadow_offset_x = 2.0f;
  style.shadow_offset_y = 3.0f;
  style.shadow_blur = 7.0f;
  for (float& radius : style.border_radius) {
    radius = 12.0f;
  }
  return style;
}

wy_style BarStyle(float width) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left = wy_length{WY_LENGTH_PX, 18.0f};
  style.top = wy_length{WY_LENGTH_PX, 20.0f};
  style.width = wy_length{WY_LENGTH_PX, width};
  style.height = wy_length{WY_LENGTH_PX, 22.0f};
  style.background = wy_color{244, 246, 252, 235};
  for (float& radius : style.border_radius) {
    radius = 5.0f;
  }
  return style;
}

wy_style ChangeBoxStyle(bool changed) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left = wy_length{WY_LENGTH_PX, 24.0f};
  style.top = wy_length{WY_LENGTH_PX, 162.0f};
  style.width = wy_length{WY_LENGTH_PX, changed ? 104.0f : 140.0f};
  style.height = wy_length{WY_LENGTH_PX, 24.0f};
  style.background = changed ? wy_color{232, 126, 54, 255} : wy_color{84, 150, 232, 255};
  for (float& radius : style.border_radius) {
    radius = 6.0f;
  }
  return style;
}

Scene BuildScene(wy_context* ctx, bool changed) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{18, 24, 38, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  Scene scene;
  wy_style panel_a_style = PanelStyle(24.0f, 24.0f, 180.0f, 110.0f, wy_color{44, 118, 206, 255});
  scene.panel_a = wy_box_create(ctx, wy_context_root(ctx), &panel_a_style);
  wy_style bar = BarStyle(52.0f);
  scene.bar_a = wy_box_create(ctx, scene.panel_a, &bar);

  wy_style panel_b_style = PanelStyle(300.0f, 24.0f, 180.0f, 110.0f, wy_color{52, 168, 126, 255});
  scene.panel_b = wy_box_create(ctx, wy_context_root(ctx), &panel_b_style);

  // This box is intentionally outside both shadowed panels so a partial update
  // inside tile 0 cannot be affected by a bounded layer effect target.
  wy_style change_style = ChangeBoxStyle(changed);
  scene.change_box = wy_box_create(ctx, wy_context_root(ctx), &change_style);
  return scene;
}

wy_context* CreateContext() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = kFrameWidth;
  config.height = kFrameHeight;
  config.headless = 1;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  config.gpu_driver = g_driver;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::fprintf(stderr, "scaled partial context unavailable: driver=%s error=%s\n",
                 g_driver == nullptr ? "default" : g_driver, SDL_GetError());
  }
  return ctx;
}

wy_surface* CreateSurface(wy_context* ctx, SDL_Window* window) {
  wy_surface_desc desc = {};
  wy_surface_desc_init(&desc);
  desc.native_window = window;
  desc.width = kFrameWidth;
  desc.height = kFrameHeight;
  wy_surface* surface = nullptr;
  if (wy_surface_create_ex(ctx, &desc, &surface) != WY_OK) {
    std::fprintf(stderr, "scaled partial surface unavailable: %s\n", wy_context_last_error(ctx));
    return nullptr;
  }
  return surface;
}

bool ReadPresent(wy_context* ctx, wy_present_stats* out) {
  wy_present_stats_init(out);
  return wy_context_get_present_stats(ctx, out) == WY_OK;
}

uint64_t ReadHashedTiles() {
  wenyi::gpu::GpuState& state = wenyi::gpu::State();
  std::lock_guard<std::mutex> lock(state.mutex);
  return state.tile_hash_tiles;
}

CompositionCounters ReadCompositionCounters() {
  CompositionCounters counters;
  wenyi::gpu::GpuState& state = wenyi::gpu::State();
  std::lock_guard<std::mutex> lock(state.mutex);
  counters.plan_builds = state.tile_composition_plan_builds;
  counters.plan_reuses = state.tile_composition_plan_reuses;
  counters.range_reuses = state.tile_range_reuses;
  counters.range_recomputes = state.tile_range_recomputes;
  return counters;
}

PresentDelta Delta(const wy_present_stats& before, const wy_present_stats& after) {
  PresentDelta delta;
  delta.tile_presents = after.tile_presents - before.tile_presents;
  delta.fullframe_presents = after.present_fullframe_presents - before.present_fullframe_presents;
  delta.readbacks = after.present_readbacks - before.present_readbacks;
  delta.downloads = after.present_downloads - before.present_downloads;
  delta.gpu_idle_waits = after.gpu_idle_waits - before.gpu_idle_waits;
  delta.tile_blits = after.present_tile_blits - before.present_tile_blits;
  return delta;
}

Difference Compare(const Raster& a, const Raster& b) {
  Difference result;
  if (a.width != b.width || a.height != b.height || a.stride != b.stride ||
      a.rgba.size() != b.rgba.size()) {
    result.mismatches = static_cast<std::size_t>(-1);
    result.maximum = 255;
    return result;
  }
  for (uint32_t y = 0; y < a.height; ++y) {
    const uint8_t* row_a = a.rgba.data() + static_cast<std::size_t>(y) * a.stride;
    const uint8_t* row_b = b.rgba.data() + static_cast<std::size_t>(y) * b.stride;
    for (uint32_t x = 0; x < a.width * 4; ++x) {
      const uint32_t diff =
          static_cast<uint32_t>(std::abs(static_cast<int>(row_a[x]) - static_cast<int>(row_b[x])));
      result.maximum = std::max(result.maximum, diff);
      if (diff != 0) {
        ++result.mismatches;
      }
    }
  }
  return result;
}

bool CaptureSources(Raster* tiles, Raster* frame, uint32_t destination_width,
                    uint32_t destination_height) {
  if (!wenyi::gpu::CaptureScaledPresentSources(
          &tiles->rgba, &frame->rgba, &tiles->width, &tiles->height, &tiles->stride, kFrameWidth,
          kFrameHeight, destination_width, destination_height)) {
    std::fprintf(stderr, "scaled present sources unavailable at %ux%u\n", destination_width,
                 destination_height);
    return false;
  }
  frame->width = tiles->width;
  frame->height = tiles->height;
  frame->stride = tiles->stride;
  return true;
}

SDL_Window* CreateScaledWindow(float requested_scale, uint32_t* destination_width,
                               uint32_t* destination_height, float* actual_scale) {
  SDL_DisplayID display = SDL_GetPrimaryDisplay();
  float content_scale = SDL_GetDisplayContentScale(display);
  if (!(content_scale > 0.0f)) {
    content_scale = 1.0f;
  }
  int logical_width = static_cast<int>(
      std::lround(static_cast<float>(kFrameWidth) * requested_scale / content_scale));
  int logical_height = static_cast<int>(
      std::lround(static_cast<float>(kFrameHeight) * requested_scale / content_scale));
  logical_width = std::max(logical_width, 64);
  logical_height = std::max(logical_height, 64);
  SDL_Window* window = SDL_CreateWindow("wenyi scaled partial", logical_width, logical_height, 0);
  if (window == nullptr) {
    return nullptr;
  }
  int pixel_width = 0;
  int pixel_height = 0;
  SDL_GetWindowSizeInPixels(window, &pixel_width, &pixel_height);
  if (pixel_width <= 0 || pixel_height <= 0) {
    SDL_DestroyWindow(window);
    return nullptr;
  }
  float scale_x = static_cast<float>(pixel_width) / static_cast<float>(kFrameWidth);
  // A host whose window points map 1:1 to pixels needs one correction pass to
  // reach the requested device scale; the actual scale is what the test reports.
  if (std::fabs(scale_x - requested_scale) > 0.01f) {
    logical_width = static_cast<int>(std::lround(static_cast<float>(logical_width) *
                                                 requested_scale / std::max(scale_x, 0.01f)));
    logical_height = static_cast<int>(std::lround(static_cast<float>(logical_height) *
                                                  requested_scale / std::max(scale_x, 0.01f)));
    SDL_SetWindowSize(window, logical_width, logical_height);
    SDL_GetWindowSizeInPixels(window, &pixel_width, &pixel_height);
    scale_x = static_cast<float>(pixel_width) / static_cast<float>(kFrameWidth);
  }
  *destination_width = static_cast<uint32_t>(pixel_width);
  *destination_height = static_cast<uint32_t>(pixel_height);
  *actual_scale = scale_x;
  return window;
}

bool CheckScale(float requested_scale, CaseEvidence* evidence) {
  uint32_t destination_width = 0;
  uint32_t destination_height = 0;
  float actual_scale = 0.0f;
  SDL_Window* window =
      CreateScaledWindow(requested_scale, &destination_width, &destination_height, &actual_scale);
  if (window == nullptr) {
    std::fprintf(stderr, "scaled partial window unavailable: %s\n", SDL_GetError());
    return false;
  }
  evidence->requested_scale = requested_scale;
  evidence->actual_scale_x = actual_scale;
  evidence->actual_scale_y =
      static_cast<float>(destination_height) / static_cast<float>(kFrameHeight);
  evidence->destination_width = destination_width;
  evidence->destination_height = destination_height;
  const bool scale_ok = std::fabs(evidence->actual_scale_x - requested_scale) <= 0.02f &&
                        std::fabs(evidence->actual_scale_y - requested_scale) <= 0.02f;
  if (!scale_ok) {
    std::fprintf(stderr, "scaled partial window scale %.3fx/%.3fx requested %.2fx\n",
                 evidence->actual_scale_x, evidence->actual_scale_y, requested_scale);
  }

  Raster cached_tiles;
  Raster cached_frame;
  bool ok = scale_ok;
  {
    wy_context* ctx = CreateContext();
    wy_surface* surface = ctx != nullptr ? CreateSurface(ctx, window) : nullptr;
    if (ctx == nullptr || surface == nullptr) {
      if (surface != nullptr) {
        wy_surface_destroy(surface);
      }
      if (ctx != nullptr) {
        wy_context_destroy(ctx);
      }
      SDL_DestroyWindow(window);
      return false;
    }
    Scene scene = BuildScene(ctx, false);
    wy_context_commit(ctx, WY_COMMIT_FORCE);
    wy_present_stats initial = {};
    const uint64_t hashes_before_first = ReadHashedTiles();
    ok = ReadPresent(ctx, &initial) && wy_present(ctx, surface) == WY_OK;
    const uint64_t hashes_after_first = ReadHashedTiles();
    wy_present_stats after_first = {};
    ok = ok && ReadPresent(ctx, &after_first);
    wy_frame_stats first_frame = {};
    ok = ok && wy_context_get_frame_stats(ctx, &first_frame) == WY_OK;
    evidence->tile_count = first_frame.tile_count;
    evidence->first_misses = first_frame.tile_cache_misses;
    evidence->first_hashed_tiles = static_cast<uint32_t>(hashes_after_first - hashes_before_first);
    ok = ok && first_frame.tile_count == kExpectedTileCount;
    ok = ok && first_frame.tile_cache_misses == first_frame.tile_count;
    // A first frame is full damage, so every tile is hashed and copied.
    ok = ok && evidence->first_hashed_tiles == kExpectedTileCount;

    // An unchanged present must reuse every tile and still present through the
    // scaled tile compositor instead of a full-frame blit.
    const uint64_t hashes_before_retained = ReadHashedTiles();
    ok = ok && wy_present(ctx, surface) == WY_OK;
    const uint64_t hashes_after_retained = ReadHashedTiles();
    wy_present_stats after_retained = {};
    wy_frame_stats retained_frame = {};
    ok = ok && ReadPresent(ctx, &after_retained);
    ok = ok && wy_context_get_frame_stats(ctx, &retained_frame) == WY_OK;
    evidence->retained_hits = retained_frame.tile_cache_hits;
    evidence->retained_misses = retained_frame.tile_cache_misses;
    evidence->retained_hashed_tiles =
        static_cast<uint32_t>(hashes_after_retained - hashes_before_retained);
    const PresentDelta retained_delta = Delta(after_first, after_retained);
    ok = ok && retained_frame.tile_cache_hits == kExpectedTileCount;
    ok = ok && retained_frame.tile_cache_misses == 0;
    // Nothing changed, so no tile content hash is recomputed.
    ok = ok && evidence->retained_hashed_tiles == 0;
    ok = ok && retained_delta.tile_presents == 1;
    ok = ok && retained_delta.fullframe_presents == 0;
    ok = ok && retained_delta.tile_blits == static_cast<uint64_t>(kExpectedTileCount);
    ok = ok && retained_delta.readbacks == 0 && retained_delta.downloads == 0;

    // Two further unchanged presents must reuse the cached destination mapping.
    // The swapchain is write-only, so every tile is still drawn once per present;
    // the plan removes the repeated per-tile scale/scissor/uniform work.
    wy_present_stats before_static = {};
    ok = ok && ReadPresent(ctx, &before_static);
    const CompositionCounters before_static_plan = ReadCompositionCounters();
    for (int index = 0; index < 2; ++index) {
      ok = ok && wy_present(ctx, surface) == WY_OK;
    }
    const CompositionCounters after_static_plan = ReadCompositionCounters();
    wy_present_stats after_static = {};
    ok = ok && ReadPresent(ctx, &after_static);
    const PresentDelta static_delta = Delta(before_static, after_static);
    evidence->static_plan_builds = after_static_plan.plan_builds - before_static_plan.plan_builds;
    evidence->static_plan_reuses = after_static_plan.plan_reuses - before_static_plan.plan_reuses;
    ok = ok && evidence->static_plan_builds == 0;
    ok = ok && evidence->static_plan_reuses == 2;
    ok = ok && static_delta.tile_presents == 2;
    ok = ok && static_delta.fullframe_presents == 0;
    ok = ok && static_delta.tile_blits == static_cast<uint64_t>(2 * kExpectedTileCount);

    // Change only the top-level box in tile 0; its damage cannot reach tile 1.
    wy_style changed_style = ChangeBoxStyle(true);
    wy_node_set_style(ctx, scene.change_box, &changed_style);
    wy_context_commit(ctx, WY_COMMIT_FORCE);
    wy_present_stats before_partial = {};
    const uint64_t hashes_before_partial = ReadHashedTiles();
    const CompositionCounters before_partial_plan = ReadCompositionCounters();
    ok = ok && ReadPresent(ctx, &before_partial);
    ok = ok && wy_present(ctx, surface) == WY_OK;
    const uint64_t hashes_after_partial = ReadHashedTiles();
    const CompositionCounters after_partial_plan = ReadCompositionCounters();
    wy_present_stats after_partial = {};
    wy_frame_stats partial_frame = {};
    ok = ok && ReadPresent(ctx, &after_partial);
    ok = ok && wy_context_get_frame_stats(ctx, &partial_frame) == WY_OK;
    evidence->partial_hits = partial_frame.tile_cache_hits;
    evidence->partial_misses = partial_frame.tile_cache_misses;
    evidence->partial_hashed_tiles =
        static_cast<uint32_t>(hashes_after_partial - hashes_before_partial);
    evidence->partial_present = Delta(before_partial, after_partial);
    evidence->partial_plan_builds =
        after_partial_plan.plan_builds - before_partial_plan.plan_builds;
    evidence->partial_plan_reuses =
        after_partial_plan.plan_reuses - before_partial_plan.plan_reuses;
    evidence->tile_cache_bytes = after_partial.tile_cache_bytes;
    evidence->tile_cache_capacity_bytes = after_partial.tile_cache_capacity_bytes;
    // The bar is inside tile 0 and its damage cannot reach tile 1, so the
    // device-pixel content hash must invalidate exactly one tile, and the hash
    // index/hash work is scoped to that damaged tile instead of the whole grid.
    ok = ok && partial_frame.tile_count == kExpectedTileCount;
    ok = ok && partial_frame.tile_cache_misses == 1;
    ok = ok && partial_frame.tile_cache_hits == kExpectedTileCount - 1;
    ok = ok && evidence->partial_hashed_tiles == 1;
    ok = ok && evidence->partial_present.tile_presents == 1;
    ok = ok && evidence->partial_present.fullframe_presents == 0;
    ok = ok && evidence->partial_present.tile_blits == static_cast<uint64_t>(kExpectedTileCount);
    ok = ok && evidence->partial_present.readbacks == 0 &&
         evidence->partial_present.downloads == 0 && evidence->partial_present.gpu_idle_waits == 0;
    ok = ok && evidence->tile_cache_bytes <= evidence->tile_cache_capacity_bytes;
    // The dirty tile rewrote an existing texture in place, so the cached tile
    // list and destination mapping stay valid: this present reuses the plan
    // instead of rebuilding it. One-tile invalidation still holds because only
    // the dirty tile was re-copied and hashed.
    ok = ok && evidence->partial_plan_builds == 0;
    ok = ok && evidence->partial_plan_reuses == 1;

    wy_present_stats before_post_partial = {};
    ok = ok && ReadPresent(ctx, &before_post_partial);
    const CompositionCounters before_post_plan = ReadCompositionCounters();
    ok = ok && wy_present(ctx, surface) == WY_OK;
    const CompositionCounters after_post_plan = ReadCompositionCounters();
    wy_present_stats after_post_partial = {};
    ok = ok && ReadPresent(ctx, &after_post_partial);
    const PresentDelta post_partial_delta = Delta(before_post_partial, after_post_partial);
    evidence->post_partial_plan_builds = after_post_plan.plan_builds - before_post_plan.plan_builds;
    evidence->post_partial_plan_reuses = after_post_plan.plan_reuses - before_post_plan.plan_reuses;
    ok = ok && evidence->post_partial_plan_builds == 0;
    ok = ok && evidence->post_partial_plan_reuses == 1;
    ok = ok && post_partial_delta.tile_presents == 1;
    ok = ok && post_partial_delta.fullframe_presents == 0;
    ok = ok && post_partial_delta.tile_blits == static_cast<uint64_t>(kExpectedTileCount);

    if (ok) {
      ok = CaptureSources(&cached_tiles, &cached_frame, destination_width, destination_height);
    }
    wy_surface_destroy(surface);
    wy_context_destroy(ctx);
  }

  if (!ok) {
    std::fprintf(stderr, "scaled %.2fx cached case failed\n", requested_scale);
    SDL_DestroyWindow(window);
    return false;
  }
  evidence->partial_tiles_vs_frame = Compare(cached_tiles, cached_frame);
  ok = evidence->partial_tiles_vs_frame.mismatches == 0;
  if (!ok) {
    std::fprintf(stderr,
                 "scaled %.2fx partial tiles differ from retained frame: mismatches=%zu max=%u\n",
                 requested_scale, evidence->partial_tiles_vs_frame.mismatches,
                 evidence->partial_tiles_vs_frame.maximum);
  }

  // A fresh context renders the same changed scene from scratch. Its scaled
  // full-frame composition must equal the incrementally retained result.
  {
    wy_context* reference = CreateContext();
    wy_surface* reference_surface =
        reference != nullptr ? CreateSurface(reference, window) : nullptr;
    if (reference == nullptr || reference_surface == nullptr) {
      if (reference_surface != nullptr) {
        wy_surface_destroy(reference_surface);
      }
      if (reference != nullptr) {
        wy_context_destroy(reference);
      }
      SDL_DestroyWindow(window);
      return false;
    }
    BuildScene(reference, true);
    wy_context_commit(reference, WY_COMMIT_FORCE);
    ok = wy_present(reference, reference_surface) == WY_OK;
    Raster reference_tiles;
    Raster reference_frame;
    if (ok) {
      ok =
          CaptureSources(&reference_tiles, &reference_frame, destination_width, destination_height);
    }
    if (ok) {
      const Difference reference_pair = Compare(reference_tiles, reference_frame);
      evidence->retained_tiles_vs_frame = reference_pair;
      evidence->partial_vs_clean_reference = Compare(cached_frame, reference_frame);
      ok = reference_pair.mismatches == 0;
      ok = ok && evidence->partial_vs_clean_reference.mismatches == 0;
      if (!ok) {
        std::fprintf(stderr, "scaled %.2fx reference mismatch: ref_pair=%zu partial=%zu max=%u\n",
                     requested_scale, reference_pair.mismatches,
                     evidence->partial_vs_clean_reference.mismatches,
                     evidence->partial_vs_clean_reference.maximum);
      }
    }
    wy_surface_destroy(reference_surface);
    wy_context_destroy(reference);
  }
  SDL_DestroyWindow(window);
  if (ok) {
    std::printf("scaled %.2fx tile hashes: first=%u retained=%u partial=%u tiles=%u\n",
                requested_scale, evidence->first_hashed_tiles, evidence->retained_hashed_tiles,
                evidence->partial_hashed_tiles, evidence->tile_count);
  }
  return ok;
}

struct TileHashEvidence {
  uint64_t command_refs = 0;
  uint64_t naive_refs = 0;
  uint32_t tile_count = 0;
  uint32_t command_count = 0;
  uint32_t partial_hashed_tiles = 0;
  uint32_t partial_misses = 0;
  uint32_t partial_hits = 0;
  uint64_t partial_refs = 0;
  uint64_t first_range_reuses = 0;
  uint64_t first_range_recomputes = 0;
  uint64_t partial_range_reuses = 0;
  uint64_t partial_range_recomputes = 0;
};

TileHashEvidence g_tile_hash;

TileHashEvidence ReadTileHashCounters() {
  TileHashEvidence evidence;
  wenyi::gpu::GpuState& state = wenyi::gpu::State();
  std::lock_guard<std::mutex> lock(state.mutex);
  evidence.command_refs = state.tile_hash_command_refs;
  evidence.naive_refs = state.tile_hash_naive_refs;
  evidence.tile_count = static_cast<uint32_t>(state.tile_columns * state.tile_rows);
  evidence.first_range_reuses = state.tile_range_reuses;
  evidence.first_range_recomputes = state.tile_range_recomputes;
  return evidence;
}

// A 1024x768 frame over a 12-tile grid with 144 localized boxes. The indexed
// tile hash visits only the commands touching each tile; without the index the
// same frame hashes every command for every tile. The gate asserts at least a
// 4x reduction in command/tile hash references.
bool CheckTileHashIndex() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 1024;
  config.height = 768;
  config.headless = 1;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  config.gpu_driver = g_driver;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::fprintf(stderr, "tile hash context unavailable: %s\n", SDL_GetError());
    return false;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{16, 22, 34, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_node first_box = 0;
  for (int index = 0; index < 144; ++index) {
    wy_style box_style = {};
    wy_style_init(&box_style, sizeof(box_style));
    box_style.position = WY_POSITION_ABSOLUTE;
    box_style.left = wy_length{WY_LENGTH_PX, 6.0f + static_cast<float>(index % 12) * 84.0f};
    box_style.top = wy_length{WY_LENGTH_PX, 6.0f + static_cast<float>(index / 12) * 60.0f};
    box_style.width = wy_length{WY_LENGTH_PX, 48.0f};
    box_style.height = wy_length{WY_LENGTH_PX, 32.0f};
    box_style.background =
        wy_color{static_cast<uint8_t>(40 + index), 120, static_cast<uint8_t>(200 - index / 2), 255};
    const wy_node box = wy_box_create(ctx, wy_context_root(ctx), &box_style);
    if (index == 0) {
      first_box = box;
    }
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  const TileHashEvidence before = ReadTileHashCounters();
  uint64_t hashed_tiles_before = 0;
  {
    wenyi::gpu::GpuState& state = wenyi::gpu::State();
    std::lock_guard<std::mutex> lock(state.mutex);
    hashed_tiles_before = state.tile_hash_tiles;
  }
  wy_image* image = nullptr;
  const bool captured = wy_context_capture(ctx, &image) == WY_OK && image != nullptr;
  if (image != nullptr) {
    wy_image_release(image);
  }
  const TileHashEvidence after = ReadTileHashCounters();
  uint64_t hashed_tiles_after = 0;
  {
    wenyi::gpu::GpuState& state = wenyi::gpu::State();
    std::lock_guard<std::mutex> lock(state.mutex);
    hashed_tiles_after = state.tile_hash_tiles;
  }
  g_tile_hash.command_refs = after.command_refs - before.command_refs;
  g_tile_hash.naive_refs = after.naive_refs - before.naive_refs;
  g_tile_hash.tile_count = after.tile_count;
  g_tile_hash.command_count =
      g_tile_hash.tile_count > 0
          ? static_cast<uint32_t>(g_tile_hash.naive_refs / g_tile_hash.tile_count)
          : 0;
  g_tile_hash.first_range_reuses = after.first_range_reuses - before.first_range_reuses;
  g_tile_hash.first_range_recomputes = after.first_range_recomputes - before.first_range_recomputes;
  const uint32_t first_hashed = static_cast<uint32_t>(hashed_tiles_after - hashed_tiles_before);
  bool ok = captured && g_tile_hash.naive_refs > 0 && g_tile_hash.tile_count > 1 &&
            g_tile_hash.command_refs * 4 < g_tile_hash.naive_refs &&
            first_hashed == g_tile_hash.tile_count && g_tile_hash.first_range_reuses == 0 &&
            g_tile_hash.first_range_recomputes == g_tile_hash.command_count;
  // Change one box (one tile). The damage-scoped hash path must hash only that
  // tile: 1 hash instead of tile_count, and the command reference work is the
  // damaged tile's references instead of the whole grid's.
  if (ok && first_box != 0) {
    wy_image* changed_image = nullptr;
    wy_style changed_style = {};
    wy_style_init(&changed_style, sizeof(changed_style));
    changed_style.position = WY_POSITION_ABSOLUTE;
    changed_style.left = wy_length{WY_LENGTH_PX, 6.0f};
    changed_style.top = wy_length{WY_LENGTH_PX, 6.0f};
    changed_style.width = wy_length{WY_LENGTH_PX, 48.0f};
    changed_style.height = wy_length{WY_LENGTH_PX, 32.0f};
    changed_style.background = wy_color{250, 250, 250, 255};
    wy_node_set_style(ctx, first_box, &changed_style);
    wy_context_commit(ctx, WY_COMMIT_FORCE);
    const TileHashEvidence partial_before = ReadTileHashCounters();
    uint64_t partial_hashes_before = 0;
    {
      wenyi::gpu::GpuState& state = wenyi::gpu::State();
      std::lock_guard<std::mutex> lock(state.mutex);
      partial_hashes_before = state.tile_hash_tiles;
    }
    const bool changed_captured =
        wy_context_capture(ctx, &changed_image) == WY_OK && changed_image != nullptr;
    if (changed_image != nullptr) {
      wy_image_release(changed_image);
    }
    const TileHashEvidence partial_after = ReadTileHashCounters();
    uint64_t partial_hashes_after = 0;
    uint32_t partial_misses = 0;
    uint32_t partial_hits = 0;
    {
      wenyi::gpu::GpuState& state = wenyi::gpu::State();
      std::lock_guard<std::mutex> lock(state.mutex);
      partial_hashes_after = state.tile_hash_tiles;
      partial_misses = static_cast<uint32_t>(state.tile_frame_misses);
      partial_hits = static_cast<uint32_t>(state.tile_frame_hits);
    }
    g_tile_hash.partial_hashed_tiles =
        static_cast<uint32_t>(partial_hashes_after - partial_hashes_before);
    g_tile_hash.partial_refs = partial_after.command_refs - partial_before.command_refs;
    g_tile_hash.partial_misses = partial_misses;
    g_tile_hash.partial_hits = partial_hits;
    g_tile_hash.partial_range_reuses =
        partial_after.first_range_reuses - partial_before.first_range_reuses;
    g_tile_hash.partial_range_recomputes =
        partial_after.first_range_recomputes - partial_before.first_range_recomputes;
    ok = ok && changed_captured && g_tile_hash.partial_hashed_tiles == 1 &&
         g_tile_hash.partial_misses == 1 &&
         g_tile_hash.partial_hits == g_tile_hash.tile_count - 1 &&
         g_tile_hash.partial_refs * 4 < g_tile_hash.command_refs;
    // One changed box leaves every other command's tile range reusable; the
    // partial grid then recomputes one range instead of all commands.
    ok = ok && g_tile_hash.partial_range_recomputes == 1 &&
         g_tile_hash.partial_range_reuses == g_tile_hash.command_count - 1;
  } else {
    ok = false;
  }
  if (!ok) {
    std::fprintf(stderr,
                 "tile hash index failed: capture=%d tiles=%u commands=%u refs=%llu naive=%llu "
                 "first_hashed=%u partial_hashed=%u partial_refs=%llu partial_misses=%u "
                 "partial_hits=%u first_ranges=%llu/%llu partial_ranges=%llu/%llu\n",
                 captured ? 1 : 0, g_tile_hash.tile_count, g_tile_hash.command_count,
                 static_cast<unsigned long long>(g_tile_hash.command_refs),
                 static_cast<unsigned long long>(g_tile_hash.naive_refs), first_hashed,
                 g_tile_hash.partial_hashed_tiles,
                 static_cast<unsigned long long>(g_tile_hash.partial_refs),
                 g_tile_hash.partial_misses, g_tile_hash.partial_hits,
                 static_cast<unsigned long long>(g_tile_hash.first_range_reuses),
                 static_cast<unsigned long long>(g_tile_hash.first_range_recomputes),
                 static_cast<unsigned long long>(g_tile_hash.partial_range_reuses),
                 static_cast<unsigned long long>(g_tile_hash.partial_range_recomputes));
  } else {
    std::printf(
        "tile hash index: tiles=%u commands=%u refs=%llu naive=%llu partial_tiles=%u "
        "partial_refs=%llu partial_misses=%u partial_hits=%u first_ranges=%llu/%llu "
        "partial_ranges=%llu/%llu\n",
        g_tile_hash.tile_count, g_tile_hash.command_count,
        static_cast<unsigned long long>(g_tile_hash.command_refs),
        static_cast<unsigned long long>(g_tile_hash.naive_refs), g_tile_hash.partial_hashed_tiles,
        static_cast<unsigned long long>(g_tile_hash.partial_refs), g_tile_hash.partial_misses,
        g_tile_hash.partial_hits, static_cast<unsigned long long>(g_tile_hash.first_range_reuses),
        static_cast<unsigned long long>(g_tile_hash.first_range_recomputes),
        static_cast<unsigned long long>(g_tile_hash.partial_range_reuses),
        static_cast<unsigned long long>(g_tile_hash.partial_range_recomputes));
  }
  wy_context_destroy(ctx);
  return ok;
}

void WriteJson(std::ofstream& out, const CaseEvidence& evidence) {
  out << "    {\n"
      << "      \"requested_scale\": " << evidence.requested_scale << ",\n"
      << "      \"actual_scale_x\": " << evidence.actual_scale_x << ",\n"
      << "      \"actual_scale_y\": " << evidence.actual_scale_y << ",\n"
      << "      \"destination_width\": " << evidence.destination_width << ",\n"
      << "      \"destination_height\": " << evidence.destination_height << ",\n"
      << "      \"tile_count\": " << evidence.tile_count << ",\n"
      << "      \"first_misses\": " << evidence.first_misses << ",\n"
      << "      \"retained_hits\": " << evidence.retained_hits << ",\n"
      << "      \"retained_misses\": " << evidence.retained_misses << ",\n"
      << "      \"partial_hits\": " << evidence.partial_hits << ",\n"
      << "      \"partial_misses\": " << evidence.partial_misses << ",\n"
      << "      \"first_hashed_tiles\": " << evidence.first_hashed_tiles << ",\n"
      << "      \"retained_hashed_tiles\": " << evidence.retained_hashed_tiles << ",\n"
      << "      \"partial_hashed_tiles\": " << evidence.partial_hashed_tiles << ",\n"
      << "      \"static_plan_builds\": " << evidence.static_plan_builds << ",\n"
      << "      \"static_plan_reuses\": " << evidence.static_plan_reuses << ",\n"
      << "      \"partial_plan_builds\": " << evidence.partial_plan_builds << ",\n"
      << "      \"partial_plan_reuses\": " << evidence.partial_plan_reuses << ",\n"
      << "      \"post_partial_plan_builds\": " << evidence.post_partial_plan_builds << ",\n"
      << "      \"post_partial_plan_reuses\": " << evidence.post_partial_plan_reuses << ",\n"
      << "      \"partial_tile_presents\": " << evidence.partial_present.tile_presents << ",\n"
      << "      \"partial_fullframe_presents\": " << evidence.partial_present.fullframe_presents
      << ",\n"
      << "      \"partial_tile_blits\": " << evidence.partial_present.tile_blits << ",\n"
      << "      \"partial_readbacks\": " << evidence.partial_present.readbacks << ",\n"
      << "      \"partial_downloads\": " << evidence.partial_present.downloads << ",\n"
      << "      \"tile_cache_bytes\": " << evidence.tile_cache_bytes << ",\n"
      << "      \"tile_cache_capacity_bytes\": " << evidence.tile_cache_capacity_bytes << ",\n"
      << "      \"tiles_vs_frame_mismatches\": " << evidence.partial_tiles_vs_frame.mismatches
      << ",\n"
      << "      \"tiles_vs_frame_max\": " << evidence.partial_tiles_vs_frame.maximum << ",\n"
      << "      \"clean_reference_mismatches\": " << evidence.partial_vs_clean_reference.mismatches
      << ",\n"
      << "      \"clean_reference_max\": " << evidence.partial_vs_clean_reference.maximum << "\n"
      << "    }";
}

bool WriteEvidence(const CaseEvidence* cases, size_t count) {
  const std::string artifact =
      std::string("build/dev/scaled_partial_evidence_") +
      (g_driver != nullptr && std::strcmp(g_driver, "d3d12") == 0 ? "d3d12" : "vulkan") + ".json";
  std::error_code directory_error;
  std::filesystem::create_directories("build/dev", directory_error);
  std::ofstream out(artifact);
  if (!out) {
    std::fprintf(stderr, "failed to open %s\n", artifact.c_str());
    return false;
  }
  out << "{\n  \"schema\": 1,\n  \"driver\": \"" << (g_driver == nullptr ? "vulkan" : g_driver)
      << "\",\n  \"frame_width\": " << kFrameWidth << ",\n  \"frame_height\": " << kFrameHeight
      << ",\n  \"tile_hash\": {\"tiles\": " << g_tile_hash.tile_count
      << ", \"commands\": " << g_tile_hash.command_count
      << ", \"refs\": " << g_tile_hash.command_refs
      << ", \"naive_refs\": " << g_tile_hash.naive_refs
      << ", \"partial_hashed_tiles\": " << g_tile_hash.partial_hashed_tiles
      << ", \"partial_refs\": " << g_tile_hash.partial_refs
      << ", \"partial_misses\": " << g_tile_hash.partial_misses
      << ", \"partial_hits\": " << g_tile_hash.partial_hits
      << ", \"first_range_reuses\": " << g_tile_hash.first_range_reuses
      << ", \"first_range_recomputes\": " << g_tile_hash.first_range_recomputes
      << ", \"partial_range_reuses\": " << g_tile_hash.partial_range_reuses
      << ", \"partial_range_recomputes\": " << g_tile_hash.partial_range_recomputes
      << "},\n  \"cases\": [\n";
  for (size_t index = 0; index < count; ++index) {
    WriteJson(out, cases[index]);
    out << (index + 1 < count ? ",\n" : "\n");
  }
  out << "  ]\n}\n";
  if (!out.good()) {
    return false;
  }
  std::printf("scaled partial evidence: %s\n", artifact.c_str());
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  g_driver = argc > 1 ? argv[1] : nullptr;
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    std::printf("scaled partial acceptance skipped: SDL video unavailable\n");
    return 77;
  }
  CaseEvidence cases[2];
  bool ok = true;
  const float scales[2] = {1.5f, 2.0f};
  for (size_t index = 0; index < 2 && ok; ++index) {
    ok = CheckScale(scales[index], &cases[index]);
  }
  if (ok) {
    ok = CheckTileHashIndex();
  }
  if (ok) {
    ok = WriteEvidence(cases, 2);
  }
  SDL_Quit();
  if (!ok) {
    std::fprintf(stderr, "scaled partial acceptance failed\n");
    return 1;
  }
  std::printf(
      "scaled partial acceptance ok: 1.5x/2x border tiles match the scaled full-frame path, "
      "one dirty tile invalidated, retained present reuses all tiles\n");
  return 0;
}
