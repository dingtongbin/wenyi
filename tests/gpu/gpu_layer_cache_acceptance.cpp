// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// W16c retained layer/display-list raster cache acceptance:
//   * a static shadowed layer is re-composited from its retained texture after
//     a forced full-frame rebuild and matches the uncached render byte-for-byte;
//   * moving that layer by whole device pixels keeps the cache key (integer
//     translation removed), both on a forced full rebuild and on a partial-damage
//     frame, and both match the uncached render;
//   * device x zoom scale is part of the key, so 1x pixels are never reused at
//     1.5x/2x and every zoomed cached render matches its uncached reference;
//   * a partial content change inside a shadowed, blurred and clipped effect
//     layer is byte-identical to a clean render (W16c1);
//   * cache entry count and bytes stay inside the documented bound;
//   * a cold frame hashes at most one layer key per stored layer, and a normal
//     full-frame rebuild with one changed layer hashes the five unchanged
//     layers (plus the changed store) instead of hashing every layer twice;
//   * a warm full rebuild reuses every memoized layer key (6 hits / 0 misses,
//     30 subtree command hashes avoided) and a one-layer change computes
//     exactly one key (5 memo hits / 1 miss).
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "gpu_internal.h"
#include "gpu_tile.h"
#include "wenyi/wenyi.h"

namespace {

struct Raster {
  std::vector<uint8_t> rgba;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
};

constexpr int kWidth = 640;
constexpr int kHeight = 480;
constexpr int kPanelCount = 6;
const char* g_driver = nullptr;

void SetLayerCacheEnabled(bool enabled) {
  wenyi::gpu::GpuState& state = wenyi::gpu::State();
  std::lock_guard<std::mutex> lock(state.mutex);
  state.layer_cache_enabled = enabled;
}

wy_context* CreateContext(bool cache_enabled) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = kWidth;
  config.height = kHeight;
  config.headless = 1;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  config.gpu_driver = g_driver;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::fprintf(stderr, "layer cache context unavailable: driver=%s error=%s\n",
                 g_driver == nullptr ? "default" : g_driver, SDL_GetError());
    return nullptr;
  }
  SetLayerCacheEnabled(cache_enabled);
  return ctx;
}

wy_style PanelStyle(float x, float y, float width, float height, wy_color background,
                    float opacity) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left = wy_length{WY_LENGTH_PX, x};
  style.top = wy_length{WY_LENGTH_PX, y};
  style.width = wy_length{WY_LENGTH_PX, width};
  style.height = wy_length{WY_LENGTH_PX, height};
  style.background = background;
  style.opacity = opacity;
  style.shadow_color = wy_color{0, 0, 0, 48};
  style.shadow_offset_x = 2.0f;
  style.shadow_offset_y = 3.0f;
  style.shadow_blur = 5.0f;
  for (float& radius : style.border_radius) {
    radius = 10.0f;
  }
  return style;
}

std::vector<wy_node> BuildScene(wy_context* ctx) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{18, 24, 38, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  std::vector<wy_node> panels;
  panels.reserve(kPanelCount);
  for (int index = 0; index < kPanelCount; ++index) {
    const float x = 24.0f + static_cast<float>((index % 3) * 200);
    const float y = 24.0f + static_cast<float>((index / 3) * 200);
    const wy_color background{static_cast<uint8_t>(40 + index * 24),
                              static_cast<uint8_t>(120 + index * 10), 210, 255};
    const wy_style style = PanelStyle(x, y, 176.0f, 160.0f, background, 0.72f);
    const wy_node panel = wy_box_create(ctx, wy_context_root(ctx), &style);
    panels.push_back(panel);

    wy_style bar_style = {};
    wy_style_init(&bar_style, sizeof(bar_style));
    bar_style.position = WY_POSITION_ABSOLUTE;
    bar_style.left = wy_length{WY_LENGTH_PX, 14.0f};
    bar_style.top = wy_length{WY_LENGTH_PX, 14.0f};
    bar_style.width = wy_length{WY_LENGTH_PX, 110.0f + index * 6.0f};
    bar_style.height = wy_length{WY_LENGTH_PX, 18.0f};
    bar_style.background = wy_color{245, 245, 250, 220};
    wy_box_create(ctx, panel, &bar_style);

    wy_text_style text_style = {};
    wy_text_style_init(&text_style);
    text_style.size = 18.0f;
    text_style.color = wy_color{255, 255, 255, 255};
    const std::string label = "panel " + std::to_string(index);
    wy_text_create(ctx, panel, label.c_str(), label.size(), &text_style);
  }
  return panels;
}

bool Capture(wy_context* ctx, Raster* out) {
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
  const bool ok = pixels != nullptr && width > 0 && height > 0 && stride >= width * 4;
  if (ok) {
    out->width = width;
    out->height = height;
    out->stride = stride;
    out->rgba.assign(pixels, pixels + static_cast<std::size_t>(stride) * height);
  }
  wy_image_release(image);
  return ok;
}

bool SamePixels(const Raster& a, const Raster& b) {
  if (a.width != b.width || a.height != b.height || a.stride != b.stride ||
      a.rgba.size() != b.rgba.size()) {
    return false;
  }
  for (uint32_t y = 0; y < a.height; ++y) {
    const uint8_t* row_a = a.rgba.data() + static_cast<std::size_t>(y) * a.stride;
    const uint8_t* row_b = b.rgba.data() + static_cast<std::size_t>(y) * b.stride;
    if (std::memcmp(row_a, row_b, a.stride) != 0) {
      return false;
    }
  }
  return true;
}

void ReportDifference(const Raster& a, const Raster& b) {
  if (a.width != b.width || a.height != b.height || a.stride != b.stride) {
    std::fprintf(stderr, "  dimension mismatch\n");
    return;
  }
  std::size_t mismatches = 0;
  uint32_t maximum = 0;
  int first_x = -1;
  int first_y = -1;
  int min_x = -1;
  int min_y = -1;
  int max_x = -1;
  int max_y = -1;
  for (uint32_t y = 0; y < a.height; ++y) {
    const uint8_t* row_a = a.rgba.data() + static_cast<std::size_t>(y) * a.stride;
    const uint8_t* row_b = b.rgba.data() + static_cast<std::size_t>(y) * b.stride;
    for (uint32_t x = 0; x < a.width; ++x) {
      int error = 0;
      for (int channel = 0; channel < 4; ++channel) {
        const int delta = std::abs(static_cast<int>(row_a[x * 4 + channel]) -
                                   static_cast<int>(row_b[x * 4 + channel]));
        error = std::max(error, delta);
      }
      if (error != 0) {
        if (first_x < 0) {
          first_x = static_cast<int>(x);
          first_y = static_cast<int>(y);
          min_x = first_x;
          min_y = first_y;
        }
        ++mismatches;
        maximum = std::max<uint32_t>(maximum, static_cast<uint32_t>(error));
        min_x = std::min(min_x, static_cast<int>(x));
        min_y = std::min(min_y, static_cast<int>(y));
        max_x = std::max(max_x, static_cast<int>(x));
        max_y = std::max(max_y, static_cast<int>(y));
      }
    }
  }
  std::fprintf(stderr, "  mismatches=%zu max=%u first=%d,%d bbox=%d,%d..%d,%d\n", mismatches,
               maximum, first_x, first_y, min_x, min_y, max_x, max_y);
  int printed = 0;
  for (uint32_t y = 0; y < a.height && printed < 6; ++y) {
    const uint8_t* row_a = a.rgba.data() + static_cast<std::size_t>(y) * a.stride;
    const uint8_t* row_b = b.rgba.data() + static_cast<std::size_t>(y) * b.stride;
    for (uint32_t x = 0; x < a.width && printed < 6; ++x) {
      if (std::memcmp(row_a + x * 4, row_b + x * 4, 4) != 0) {
        std::fprintf(stderr, "    (%u,%u) inc=%u,%u,%u,%u clean=%u,%u,%u,%u\n", x, y, row_a[x * 4],
                     row_a[x * 4 + 1], row_a[x * 4 + 2], row_a[x * 4 + 3], row_b[x * 4],
                     row_b[x * 4 + 1], row_b[x * 4 + 2], row_b[x * 4 + 3]);
        ++printed;
      }
    }
  }
}

void ForceFullRebuild() {
  wenyi::gpu::GpuState& state = wenyi::gpu::State();
  std::lock_guard<std::mutex> lock(state.mutex);
  state.frame_valid = false;
  state.frame_analysis.clear();
}

struct LayerStats {
  uint64_t hits = 0;
  uint64_t misses = 0;
  uint64_t bytes = 0;
  uint32_t entries = 0;
  uint64_t key_hashes = 0;
  uint64_t key_memo_hits = 0;
  uint64_t key_memo_misses = 0;
  uint64_t key_memo_commands = 0;
};

LayerStats ReadLayerStats(wy_context* ctx) {
  LayerStats result;
  wy_present_stats present = {};
  wy_present_stats_init(&present);
  wy_context_get_present_stats(ctx, &present);
  result.hits = present.layer_cache_hits;
  result.misses = present.layer_cache_misses;
  result.bytes = present.layer_cache_bytes;
  result.entries = present.layer_cache_entries;
  {
    wenyi::gpu::GpuState& state = wenyi::gpu::State();
    std::lock_guard<std::mutex> lock(state.mutex);
    result.key_hashes = state.layer_key_hashes;
    result.key_memo_hits = state.layer_key_memo_hits;
    result.key_memo_misses = state.layer_key_memo_misses;
    result.key_memo_commands = state.layer_key_memo_commands;
  }
  return result;
}

bool CheckStaticAndTranslatedLayer(wy_context* reference, wy_context* cached,
                                   const std::vector<wy_node>& reference_panels,
                                   const std::vector<wy_node>& cached_panels) {
  Raster expected;
  Raster first;
  Raster second;
  Raster translated;
  Raster translated_expected;
  if (!Capture(reference, &expected)) {
    return false;
  }
  const uint64_t cold_keys_before = ReadLayerStats(cached).key_hashes;
  if (!Capture(cached, &first)) {
    return false;
  }
  const LayerStats first_stats = ReadLayerStats(cached);
  const uint64_t cold_keys = first_stats.key_hashes - cold_keys_before;
  if (cold_keys > first_stats.misses) {
    std::fprintf(stderr,
                 "cold layer frame hashed more keys than stored layers: keys=%llu misses=%llu\n",
                 static_cast<unsigned long long>(cold_keys),
                 static_cast<unsigned long long>(first_stats.misses));
    return false;
  }
  std::printf("layer cache cold frame: hits=%llu misses=%llu keys=%llu\n",
              static_cast<unsigned long long>(first_stats.hits),
              static_cast<unsigned long long>(first_stats.misses),
              static_cast<unsigned long long>(cold_keys));
  ForceFullRebuild();
  if (!Capture(cached, &second)) {
    return false;
  }
  const LayerStats hit_stats = ReadLayerStats(cached);
  if (hit_stats.hits <= first_stats.hits) {
    std::fprintf(stderr, "layer cache did not report a hit: before=%llu after=%llu\n",
                 static_cast<unsigned long long>(first_stats.hits),
                 static_cast<unsigned long long>(hit_stats.hits));
    return false;
  }
  if (!SamePixels(expected, second)) {
    std::fprintf(stderr, "retained layer render differs from the uncached reference\n");
    return false;
  }

  // Move one existing shadowed layer by a whole device pixel translation. The
  // layer identity is preserved and the key removes integer translation, so the
  // retained texture is re-composited at the new origin instead of rebuilding
  // the subtree.
  const wy_style moved =
      PanelStyle(32.0f, 32.0f, 176.0f, 160.0f, wy_color{40, 120, 210, 255}, 0.72f);
  if (reference_panels.empty() || cached_panels.empty()) {
    return false;
  }
  wy_node_set_style(reference, reference_panels[0], &moved);
  wy_node_set_style(cached, cached_panels[0], &moved);
  const LayerStats before_move = ReadLayerStats(cached);
  ForceFullRebuild();
  if (!Capture(cached, &translated)) {
    return false;
  }
  const LayerStats after_move = ReadLayerStats(cached);
  if (after_move.hits <= before_move.hits) {
    std::fprintf(stderr, "integer-translated layer did not hit the retained cache\n");
    return false;
  }
  if (!Capture(reference, &translated_expected)) {
    return false;
  }
  if (!SamePixels(translated_expected, translated)) {
    std::fprintf(stderr, "integer-translated retained layer differs from the uncached render\n");
    return false;
  }

  // A second whole-pixel move exercises a partial-damage cache hit. The
  // interleaved reference captures switch the global GPU owner and release the
  // retained cache, so first re-warm it from the cached context (this capture is
  // a full compile), then move one more device pixel without a forced rebuild.
  Raster partial_move_warm;
  if (!Capture(cached, &partial_move_warm)) {
    return false;
  }
  const wy_style moved_again =
      PanelStyle(33.0f, 32.0f, 176.0f, 160.0f, wy_color{40, 120, 210, 255}, 0.72f);
  wy_node_set_style(reference, reference_panels[0], &moved_again);
  wy_node_set_style(cached, cached_panels[0], &moved_again);
  const LayerStats before_partial_move = ReadLayerStats(cached);
  Raster partial_move;
  if (!Capture(cached, &partial_move)) {
    return false;
  }
  const LayerStats after_partial_move = ReadLayerStats(cached);
  if (after_partial_move.hits <= before_partial_move.hits) {
    std::fprintf(stderr, "partial-damage integer translation did not hit the retained cache\n");
    return false;
  }
  ForceFullRebuild();
  Raster partial_move_expected;
  if (!Capture(reference, &partial_move_expected)) {
    return false;
  }
  if (!SamePixels(partial_move_expected, partial_move)) {
    std::fprintf(stderr, "partial-damage cached layer differs from the clean render: damage=%u\n",
                 wy_context_get_damage_rects(cached, nullptr, 0));
    ReportDifference(partial_move, partial_move_expected);
    return false;
  }
  std::printf("partial-damage cache hit: hits=+%llu damage=%u\n",
              static_cast<unsigned long long>(after_partial_move.hits - before_partial_move.hits),
              wy_context_get_damage_rects(cached, nullptr, 0));

  // Change exactly one layer's content and force every layer through the
  // compiler. The device-pixel content key must invalidate that layer only:
  // the other panels are re-composited from their retained textures, and the
  // final frame must still equal a clean uncached render.
  wy_style changed = PanelStyle(224.0f, 24.0f, 176.0f, 160.0f, wy_color{240, 170, 50, 255}, 0.72f);
  wy_node_set_style(reference, reference_panels[1], &changed);
  wy_node_set_style(cached, cached_panels[1], &changed);
  const LayerStats before_partial = ReadLayerStats(cached);
  ForceFullRebuild();
  Raster partial;
  if (!Capture(cached, &partial)) {
    return false;
  }
  const LayerStats after_partial = ReadLayerStats(cached);
  if (after_partial.misses < 1) {
    std::fprintf(stderr,
                 "partial layer change did not rebuild the changed layer: hits=%llu misses=%llu\n",
                 static_cast<unsigned long long>(after_partial.hits),
                 static_cast<unsigned long long>(after_partial.misses));
    return false;
  }
  // A second full rebuild must now hit every layer because the changed content
  // was stored by the first rebuild.
  ForceFullRebuild();
  Raster partial_hit;
  if (!Capture(cached, &partial_hit)) {
    return false;
  }
  const LayerStats after_partial_hit = ReadLayerStats(cached);
  const uint64_t warm_hit_delta = after_partial_hit.hits - after_partial.hits;
  const uint64_t warm_miss_delta = after_partial_hit.misses - after_partial.misses;
  const uint64_t warm_memo_hits = after_partial_hit.key_memo_hits - after_partial.key_memo_hits;
  const uint64_t warm_memo_misses =
      after_partial_hit.key_memo_misses - after_partial.key_memo_misses;
  const uint64_t warm_memo_commands =
      after_partial_hit.key_memo_commands - after_partial.key_memo_commands;
  if (warm_hit_delta == 0 || warm_miss_delta != 0) {
    std::fprintf(stderr, "warmed layer rebuild not fully retained: hits=+%llu misses=+%llu\n",
                 static_cast<unsigned long long>(warm_hit_delta),
                 static_cast<unsigned long long>(warm_miss_delta));
    return false;
  }
  // Every layer is unchanged and already memoized, so key computation reuses
  // the previous key instead of rehashing each subtree command.
  if (warm_memo_hits != static_cast<uint64_t>(kPanelCount) || warm_memo_misses != 0 ||
      warm_memo_commands == 0) {
    std::fprintf(stderr,
                 "layer key memo not reused on a warm rebuild: hits=%llu misses=%llu "
                 "commands=%llu\n",
                 static_cast<unsigned long long>(warm_memo_hits),
                 static_cast<unsigned long long>(warm_memo_misses),
                 static_cast<unsigned long long>(warm_memo_commands));
    return false;
  }
  if (!SamePixels(partial, partial_hit)) {
    std::fprintf(stderr, "cached partial layer rebuild differs from the warmed render\n");
    return false;
  }

  // Change that layer again: only it may miss; every other layer must hit.
  wy_style changed_again =
      PanelStyle(224.0f, 24.0f, 176.0f, 160.0f, wy_color{90, 210, 140, 255}, 0.72f);
  wy_node_set_style(reference, reference_panels[1], &changed_again);
  wy_node_set_style(cached, cached_panels[1], &changed_again);
  ForceFullRebuild();
  Raster localized;
  if (!Capture(cached, &localized)) {
    return false;
  }
  const LayerStats after_localized = ReadLayerStats(cached);
  const uint64_t hit_delta = after_localized.hits - after_partial_hit.hits;
  const uint64_t miss_delta = after_localized.misses - after_partial_hit.misses;
  const uint64_t key_delta = after_localized.key_hashes - after_partial_hit.key_hashes;
  const uint64_t localized_memo_hits =
      after_localized.key_memo_hits - after_partial_hit.key_memo_hits;
  const uint64_t localized_memo_misses =
      after_localized.key_memo_misses - after_partial_hit.key_memo_misses;
  if (hit_delta == 0 || miss_delta == 0 || hit_delta <= miss_delta) {
    std::fprintf(
        stderr,
        "partial layer change was not localized: hits=+%llu misses=+%llu (before %llu/%llu)\n",
        static_cast<unsigned long long>(hit_delta), static_cast<unsigned long long>(miss_delta),
        static_cast<unsigned long long>(before_partial.hits),
        static_cast<unsigned long long>(before_partial.misses));
    return false;
  }
  if (key_delta > hit_delta + 1) {
    std::fprintf(stderr, "layer key hashes were not reduced: keys=+%llu hits=+%llu\n",
                 static_cast<unsigned long long>(key_delta),
                 static_cast<unsigned long long>(hit_delta));
    return false;
  }
  // Five unchanged layers reuse their memoized key; the one changed layer
  // computes exactly one key for its store.
  if (key_delta != 1 || localized_memo_hits != static_cast<uint64_t>(kPanelCount - 1) ||
      localized_memo_misses != 1) {
    std::fprintf(stderr,
                 "localized layer key work not minimized: keys=%llu memo_hits=%llu "
                 "memo_misses=%llu\n",
                 static_cast<unsigned long long>(key_delta),
                 static_cast<unsigned long long>(localized_memo_hits),
                 static_cast<unsigned long long>(localized_memo_misses));
    return false;
  }
  Raster partial_expected;
  if (!Capture(reference, &partial_expected)) {
    return false;
  }
  if (!SamePixels(partial_expected, localized)) {
    std::fprintf(stderr, "partially cached layer frame differs from the uncached render\n");
    return false;
  }
  // Rebase the cached context after the reference capture changed the global
  // GPU owner, then exercise the normal (no forced rebuild) path where the
  // per-command analysis says which layer subtree changed. A full-frame root
  // change makes every layer compile; the unchanged layers must hit without
  // hashing their whole subtree, and only the changed layer may miss.
  Raster rebase;
  if (!Capture(cached, &rebase)) {
    return false;
  }
  Raster rebase_warm;
  if (!Capture(cached, &rebase_warm)) {
    return false;
  }
  wy_style changed_root = {};
  wy_style_init(&changed_root, sizeof(changed_root));
  changed_root.background = wy_color{30, 40, 60, 255};
  wy_node_set_style(cached, wy_context_root(cached), &changed_root);
  wy_node_set_style(reference, wy_context_root(reference), &changed_root);
  wy_style changed_final =
      PanelStyle(224.0f, 24.0f, 176.0f, 160.0f, wy_color{180, 90, 200, 255}, 0.72f);
  wy_node_set_style(cached, cached_panels[1], &changed_final);
  wy_node_set_style(reference, reference_panels[1], &changed_final);
  const LayerStats before_normal = ReadLayerStats(cached);
  Raster normal_changed;
  if (!Capture(cached, &normal_changed)) {
    return false;
  }
  const LayerStats after_normal = ReadLayerStats(cached);
  const uint64_t normal_hits = after_normal.hits - before_normal.hits;
  const uint64_t normal_misses = after_normal.misses - before_normal.misses;
  const uint64_t normal_keys = after_normal.key_hashes - before_normal.key_hashes;
  const uint64_t normal_memo_hits = after_normal.key_memo_hits - before_normal.key_memo_hits;
  const uint64_t normal_memo_misses = after_normal.key_memo_misses - before_normal.key_memo_misses;
  if (normal_hits != 5 || normal_misses != 1 || normal_keys > 6) {
    std::fprintf(stderr,
                 "normal-frame layer localization failed: hits=%llu misses=%llu keys=%llu\n",
                 static_cast<unsigned long long>(normal_hits),
                 static_cast<unsigned long long>(normal_misses),
                 static_cast<unsigned long long>(normal_keys));
    return false;
  }
  // The per-command analysis already proves the changed layer is a miss, so no
  // key is hashed for it; the five unchanged layers come from the key memo.
  if (normal_memo_hits != static_cast<uint64_t>(kPanelCount - 1) || normal_memo_misses != 0) {
    std::fprintf(stderr, "normal-frame key memo failed: hits=%llu misses=%llu\n",
                 static_cast<unsigned long long>(normal_memo_hits),
                 static_cast<unsigned long long>(normal_memo_misses));
    return false;
  }
  Raster normal_expected;
  if (!Capture(reference, &normal_expected)) {
    return false;
  }
  if (!SamePixels(normal_expected, normal_changed)) {
    std::fprintf(stderr, "normal-frame cached layer frame differs from the uncached render\n");
    return false;
  }
  std::printf(
      "layer cache partial change: warmed hits=+%llu misses=+%llu memo=+%llu/%llu cmd=%llu, "
      "localized hits=+%llu misses=+%llu keys=+%llu memo=+%llu/%llu, normal hits=+%llu "
      "misses=+%llu keys=+%llu memo=+%llu/%llu\n",
      static_cast<unsigned long long>(warm_hit_delta),
      static_cast<unsigned long long>(warm_miss_delta),
      static_cast<unsigned long long>(warm_memo_hits),
      static_cast<unsigned long long>(warm_memo_misses),
      static_cast<unsigned long long>(warm_memo_commands),
      static_cast<unsigned long long>(hit_delta), static_cast<unsigned long long>(miss_delta),
      static_cast<unsigned long long>(key_delta),
      static_cast<unsigned long long>(localized_memo_hits),
      static_cast<unsigned long long>(localized_memo_misses),
      static_cast<unsigned long long>(normal_hits), static_cast<unsigned long long>(normal_misses),
      static_cast<unsigned long long>(normal_keys),
      static_cast<unsigned long long>(normal_memo_hits),
      static_cast<unsigned long long>(normal_memo_misses));
  return true;
}

bool CheckZoomScale(wy_context* cached, const std::vector<wy_node>& cached_panels) {
  (void)cached_panels;
  const float zooms[] = {1.5f, 2.0f};
  for (float zoom : zooms) {
    wy_context_set_pinch_zoom(cached, zoom);
    // Build through a fresh cache-disabled context first. Switching GPU owners
    // rebases the process-wide retained state, so the cached context is
    // repopulated below before the hit comparison.
    wy_context* reference = CreateContext(false);
    if (reference == nullptr) {
      return false;
    }
    wy_style root_style = {};
    wy_style_init(&root_style, sizeof(root_style));
    root_style.background = wy_color{30, 40, 60, 255};
    wy_node_set_style(reference, wy_context_root(reference), &root_style);
    // Rebuild the same scene on the fresh context.
    wy_node first_panel = 0;
    wy_node second_panel = 0;
    for (int index = 0; index < kPanelCount; ++index) {
      const float x = 24.0f + static_cast<float>((index % 3) * 200);
      const float y = 24.0f + static_cast<float>((index / 3) * 200);
      const wy_color background{static_cast<uint8_t>(40 + index * 24),
                                static_cast<uint8_t>(120 + index * 10), 210, 255};
      const wy_style style = PanelStyle(x, y, 176.0f, 160.0f, background, 0.72f);
      const wy_node panel = wy_box_create(reference, wy_context_root(reference), &style);
      if (index == 0) {
        first_panel = panel;
      }
      if (index == 1) {
        second_panel = panel;
      }
      wy_style bar = {};
      wy_style_init(&bar, sizeof(bar));
      bar.position = WY_POSITION_ABSOLUTE;
      bar.left = wy_length{WY_LENGTH_PX, 14.0f};
      bar.top = wy_length{WY_LENGTH_PX, 14.0f};
      bar.width = wy_length{WY_LENGTH_PX, 110.0f + index * 6.0f};
      bar.height = wy_length{WY_LENGTH_PX, 18.0f};
      bar.background = wy_color{245, 245, 250, 220};
      wy_box_create(reference, panel, &bar);
      wy_text_style text_style = {};
      wy_text_style_init(&text_style);
      text_style.size = 18.0f;
      text_style.color = wy_color{255, 255, 255, 255};
      const std::string label = "panel " + std::to_string(index);
      wy_text_create(reference, panel, label.c_str(), label.size(), &text_style);
    }
    // The cached scene's first panel was translated twice by whole device pixels
    // and the second panel's content changed in the previous checks; mirror both
    // in the uncached reference.
    if (first_panel != 0) {
      const wy_style moved =
          PanelStyle(33.0f, 32.0f, 176.0f, 160.0f, wy_color{40, 120, 210, 255}, 0.72f);
      wy_node_set_style(reference, first_panel, &moved);
    }
    if (second_panel != 0) {
      const wy_style changed =
          PanelStyle(224.0f, 24.0f, 176.0f, 160.0f, wy_color{180, 90, 200, 255}, 0.72f);
      wy_node_set_style(reference, second_panel, &changed);
    }
    wy_context_set_pinch_zoom(reference, zoom);
    Raster expected_zoom;
    const bool reference_ok = Capture(reference, &expected_zoom);
    wy_context_destroy(reference);
    if (!reference_ok) {
      return false;
    }
    SetLayerCacheEnabled(true);
    Raster cached_zoom;
    if (!Capture(cached, &cached_zoom)) {
      return false;
    }
    if (!SamePixels(expected_zoom, cached_zoom)) {
      std::fprintf(stderr, "cached zoom %.1fx render differs from the uncached reference\n", zoom);
      return false;
    }
    const LayerStats before = ReadLayerStats(cached);
    ForceFullRebuild();
    Raster cached_zoom_hit;
    if (!Capture(cached, &cached_zoom_hit)) {
      return false;
    }
    const LayerStats after = ReadLayerStats(cached);
    if (after.hits <= before.hits) {
      std::fprintf(stderr, "cached zoom %.1fx rebuild did not hit the retained layers\n", zoom);
      return false;
    }
    if (!SamePixels(expected_zoom, cached_zoom_hit)) {
      std::fprintf(stderr, "cached zoom %.1fx hit render differs from the uncached reference\n",
                   zoom);
      return false;
    }
    if (after.bytes == 0 || after.entries == 0 ||
        after.bytes > wenyi::gpu::LayerCacheCapacityBytes()) {
      std::fprintf(stderr,
                   "layer cache invalid after %.1fx render: hits=%llu misses=%llu bytes=%llu "
                   "entries=%u\n",
                   zoom, static_cast<unsigned long long>(after.hits),
                   static_cast<unsigned long long>(after.misses),
                   static_cast<unsigned long long>(after.bytes), after.entries);
      return false;
    }
  }
  return true;
}

bool CheckMemoryBound() {
  wy_context* ctx = CreateContext(true);
  if (ctx == nullptr) {
    return false;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{12, 16, 24, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  for (int index = 0; index < 120; ++index) {
    const float x = static_cast<float>((index % 8) * 76);
    const float y = static_cast<float>((index / 8) * 30);
    wy_style style = PanelStyle(x, y, 300.0f, 220.0f,
                                wy_color{static_cast<uint8_t>(40 + index), 110, 190, 200}, 0.6f);
    wy_box_create(ctx, wy_context_root(ctx), &style);
  }
  Raster image;
  if (!Capture(ctx, &image)) {
    wy_context_destroy(ctx);
    return false;
  }
  const LayerStats stats = ReadLayerStats(ctx);
  const uint64_t capacity = wenyi::gpu::LayerCacheCapacityBytes();
  const bool ok = stats.bytes <= capacity && stats.entries <= 96 && stats.bytes > 0;
  if (!ok) {
    std::fprintf(stderr, "layer cache bound failed: bytes=%llu cap=%llu entries=%u\n",
                 static_cast<unsigned long long>(stats.bytes),
                 static_cast<unsigned long long>(capacity), stats.entries);
  }
  wy_context_destroy(ctx);
  return ok;
}

// A partial content change inside a shadowed + blurred + translucent layer must
// be pixel-identical to a clean full render. The layer is rebuilt over its
// bounded effect target, but the whole target content is painted so the blur and
// shadow kernels have the same source pixels they read in a clean render; only
// the final composite into the retained frame target is damage-scissored.
// Without that split the effect source is truncated at the damage edge and the
// incremental frame differs by one or more channel steps at the margin.
bool CheckPartialEffectLayerExactness() {
  wy_context* ctx = CreateContext(false);
  if (ctx == nullptr) {
    return false;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{16, 22, 34, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_style card_style = {};
  wy_style_init(&card_style, sizeof(card_style));
  card_style.position = WY_POSITION_ABSOLUTE;
  card_style.left = wy_length{WY_LENGTH_PX, 40.0f};
  card_style.top = wy_length{WY_LENGTH_PX, 40.0f};
  card_style.width = wy_length{WY_LENGTH_PX, 180.0f};
  card_style.height = wy_length{WY_LENGTH_PX, 120.0f};
  card_style.background = wy_color{58, 130, 220, 255};
  card_style.opacity = 0.8f;
  card_style.blur_radius = 6.0f;
  card_style.shadow_color = wy_color{0, 0, 0, 64};
  card_style.shadow_offset_x = 2.0f;
  card_style.shadow_offset_y = 3.0f;
  card_style.shadow_blur = 4.0f;
  card_style.overflow_x = WY_OVERFLOW_HIDDEN;
  card_style.overflow_y = WY_OVERFLOW_HIDDEN;
  for (float& radius : card_style.border_radius) {
    radius = 10.0f;
  }
  const wy_node card = wy_box_create(ctx, wy_context_root(ctx), &card_style);
  wy_style bar_style = {};
  wy_style_init(&bar_style, sizeof(bar_style));
  bar_style.position = WY_POSITION_ABSOLUTE;
  bar_style.left = wy_length{WY_LENGTH_PX, 14.0f};
  bar_style.top = wy_length{WY_LENGTH_PX, 18.0f};
  bar_style.width = wy_length{WY_LENGTH_PX, 84.0f};
  bar_style.height = wy_length{WY_LENGTH_PX, 24.0f};
  bar_style.background = wy_color{246, 242, 226, 255};
  for (float& radius : bar_style.border_radius) {
    radius = 5.0f;
  }
  const wy_node bar = wy_box_create(ctx, card, &bar_style);
  if (card == 0 || bar == 0) {
    wy_context_destroy(ctx);
    return false;
  }
  Raster base;
  if (!Capture(ctx, &base)) {
    wy_context_destroy(ctx);
    return false;
  }
  wy_present_stats base_stats = {};
  wy_present_stats_init(&base_stats);
  wy_context_get_present_stats(ctx, &base_stats);

  wy_style wider = bar_style;
  wider.width = wy_length{WY_LENGTH_PX, 190.0f};
  if (wy_node_set_style(ctx, bar, &wider) != WY_OK) {
    wy_context_destroy(ctx);
    return false;
  }
  Raster changed;
  if (!Capture(ctx, &changed)) {
    wy_context_destroy(ctx);
    return false;
  }
  wy_present_stats stats = {};
  wy_present_stats_init(&stats);
  wy_context_get_present_stats(ctx, &stats);
  wy_rect damage = {};
  const uint32_t damage_count = wy_context_get_damage_rects(ctx, &damage, 1);
  const uint64_t damage_pixels = stats.damage_pixels - base_stats.damage_pixels;
  wenyi::gpu::FillTilingStats tiling = {};
  {
    wenyi::gpu::GpuState& state = wenyi::gpu::State();
    std::lock_guard<std::mutex> lock(state.mutex);
    tiling = state.frame_fill_tiling;
  }
  bool ok = damage_count == 1 && damage_pixels > 0 &&
            damage_pixels < static_cast<uint64_t>(kWidth) * kHeight / 2 &&
            tiling.layer_targets_bounded > 0 &&
            tiling.layer_target_pixels < static_cast<uint64_t>(kWidth) * kHeight &&
            std::memcmp(base.rgba.data() + (70 * base.stride) + 150 * 4,
                        changed.rgba.data() + (70 * changed.stride) + 150 * 4, 4) != 0;
  if (!ok) {
    std::fprintf(stderr,
                 "partial effect change not localized: damage_count=%u pixels=%llu bounded=%u "
                 "layer_pixels=%llu\n",
                 damage_count, static_cast<unsigned long long>(damage_pixels),
                 tiling.layer_targets_bounded,
                 static_cast<unsigned long long>(tiling.layer_target_pixels));
    wy_context_destroy(ctx);
    return false;
  }
  wy_context_destroy(ctx);

  // Clean reference: the same final scene built from scratch, so the whole
  // frame is compiled with full damage and no retained pixels.
  wy_context* reference = CreateContext(false);
  if (reference == nullptr) {
    return false;
  }
  wy_node_set_style(reference, wy_context_root(reference), &root_style);
  const wy_node reference_card = wy_box_create(reference, wy_context_root(reference), &card_style);
  const wy_node reference_bar = wy_box_create(reference, reference_card, &wider);
  Raster expected;
  const bool reference_ok = reference_bar != 0 && Capture(reference, &expected);
  wy_context_destroy(reference);
  if (!reference_ok) {
    return false;
  }
  if (!SamePixels(changed, expected)) {
    std::fprintf(stderr,
                 "partial effect layer differs from clean render: damage=%.1f,%.1f %.1fx%.1f "
                 "pixels=%llu bounded=%u layer_pixels=%llu\n",
                 damage.x, damage.y, damage.w, damage.h,
                 static_cast<unsigned long long>(damage_pixels), tiling.layer_targets_bounded,
                 static_cast<unsigned long long>(tiling.layer_target_pixels));
    ReportDifference(changed, expected);
    return false;
  }
  std::printf(
      "partial effect layer exact: damage=%.1f,%.1f %.1fx%.1f pixels=%llu bounded_targets=%u "
      "layer_pixels=%llu\n",
      damage.x, damage.y, damage.w, damage.h, static_cast<unsigned long long>(damage_pixels),
      tiling.layer_targets_bounded, static_cast<unsigned long long>(tiling.layer_target_pixels));
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  g_driver = argc > 1 ? argv[1] : nullptr;
  wy_context* reference = CreateContext(false);
  wy_context* cached = CreateContext(true);
  if (reference == nullptr || cached == nullptr) {
    if (reference != nullptr) {
      wy_context_destroy(reference);
    }
    if (cached != nullptr) {
      wy_context_destroy(cached);
    }
    std::printf("layer cache acceptance skipped: GPU context unavailable\n");
    return 77;
  }
  const std::vector<wy_node> reference_panels = BuildScene(reference);
  const std::vector<wy_node> cached_panels = BuildScene(cached);
  const bool static_ok =
      CheckStaticAndTranslatedLayer(reference, cached, reference_panels, cached_panels);
  const bool zoom_ok = static_ok && CheckZoomScale(cached, cached_panels);
  wy_context_destroy(reference);
  wy_context_destroy(cached);
  const bool bound_ok = CheckMemoryBound();
  const bool effect_ok = bound_ok && CheckPartialEffectLayerExactness();
  if (!static_ok || !zoom_ok || !bound_ok || !effect_ok) {
    std::fprintf(stderr, "layer cache acceptance failed: static=%d zoom=%d bound=%d effect=%d\n",
                 static_ok ? 1 : 0, zoom_ok ? 1 : 0, bound_ok ? 1 : 0, effect_ok ? 1 : 0);
    return 1;
  }
  std::printf(
      "layer cache acceptance ok: retained hit equals uncached, integer translation and device x "
      "zoom keys verified, partial effect layer exact, memory bounded\n");
  return 0;
}
