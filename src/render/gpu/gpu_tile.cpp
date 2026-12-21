// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "gpu_tile.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#include "gpu_frame_compiler.h"
#include "gpu_glyph_atlas.h"

namespace wenyi::gpu {
namespace {

constexpr int kTileSize = 256;
// One device-pixel replicate border per side. Linear filtering at a scaled tile
// seam then reads the neighbor tile's real pixels instead of clamping at the
// tile edge.
constexpr int kTileBorder = 1;
#if defined(__ANDROID__) || defined(__OHOS__)
constexpr uint64_t kTileCacheCapacity = 32ull * 1024ull * 1024ull;
constexpr uint64_t kFullFrameTransientBudget = 32ull * 1024ull * 1024ull;
constexpr uint64_t kLayerCacheCapacity = 32ull * 1024ull * 1024ull;
#else
constexpr uint64_t kTileCacheCapacity = 64ull * 1024ull * 1024ull;
constexpr uint64_t kFullFrameTransientBudget = 64ull * 1024ull * 1024ull;
constexpr uint64_t kLayerCacheCapacity = 64ull * 1024ull * 1024ull;
#endif
constexpr size_t kLayerCacheMaxEntries = 96;
// A frame uses at most one key-memo entry per retained layer; the bound only
// protects long-lived drop-in scenes.
constexpr size_t kLayerKeyMemoMaxEntries = 128;

bool Intersects(const wy_rect& a, const wy_rect& b) {
  return a.x < b.x + b.w && a.x + a.w > b.x && a.y < b.y + b.h && a.y + a.h > b.y;
}

// Same tile-range rule used by the dirty-tile bitmap: a damage rectangle marks
// every tile from floor(min / tile) through ceil(max) - 1. Evaluating the range
// per tile avoids allocating a tile bitmap on every present/stat publication.
bool DamageMarksTile(const std::vector<wy_rect>& rects, int x, int y, int columns, int rows) {
  for (const wy_rect& rect : rects) {
    const int x0 = std::max(0, static_cast<int>(std::floor(rect.x)) / kTileSize);
    const int y0 = std::max(0, static_cast<int>(std::floor(rect.y)) / kTileSize);
    const int x1 =
        std::clamp((static_cast<int>(std::ceil(rect.x + rect.w)) - 1) / kTileSize, 0, columns - 1);
    const int y1 =
        std::clamp((static_cast<int>(std::ceil(rect.y + rect.h)) - 1) / kTileSize, 0, rows - 1);
    if (x >= x0 && x <= x1 && y >= y0 && y <= y1) {
      return true;
    }
  }
  return false;
}

uint64_t MixHash(uint64_t value) {
  value += 0x9e3779b97f4a7c15ull;
  value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ull;
  value = (value ^ (value >> 27)) * 0x94d049bb133111ebull;
  return value ^ (value >> 31);
}

struct TileHash {
  uint64_t value = 1469598103934665603ull;
  void Bytes(const void* data, size_t size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (size_t index = 0; index < size; ++index) {
      value ^= bytes[index];
      value *= 1099511628211ull;
    }
  }
  template <typename T>
  void Pod(const T& pod) {
    Bytes(&pod, sizeof(pod));
  }
  uint64_t result() const { return MixHash(value); }
};

// Device-pixel content hash for one tile. Every command whose expanded bounds
// touch the tile contributes its content hash; commands elsewhere do not affect
// this tile. Control commands without bounds are included conservatively.
// Building a per-command tile range once turns the per-tile hash from
// O(tiles x commands) into O(touched tile references) while preserving the
// hash sequence (commands in global index order). The work records live in
// GpuState scratch vectors so scaled presents do not allocate per frame.
bool CommandTileRange(const FrameSnapshot& frame, const CommandAnalysis* analysis, float margin,
                      int columns, int rows, uint32_t* x0, uint32_t* y0, uint32_t* x1,
                      uint32_t* y1) {
  if (columns <= 0 || rows <= 0) {
    return false;
  }
  if (analysis == nullptr || !analysis->has_bounds || analysis->control) {
    *x0 = 0;
    *y0 = 0;
    *x1 = static_cast<uint32_t>(columns - 1);
    *y1 = static_cast<uint32_t>(rows - 1);
    return true;
  }
  const wy_rect expanded{analysis->bounds.x - margin, analysis->bounds.y - margin,
                         analysis->bounds.w + margin * 2.0f, analysis->bounds.h + margin * 2.0f};
  if (expanded.x + expanded.w <= 0.0f || expanded.y + expanded.h <= 0.0f ||
      expanded.x >= static_cast<float>(frame.width) ||
      expanded.y >= static_cast<float>(frame.height)) {
    return false;
  }
  const int x0_raw = static_cast<int>(std::floor(expanded.x / static_cast<float>(kTileSize)));
  const int y0_raw = static_cast<int>(std::floor(expanded.y / static_cast<float>(kTileSize)));
  const int x1_raw = static_cast<int>(std::ceil(expanded.x + expanded.w) - 1.0f) / kTileSize;
  const int y1_raw = static_cast<int>(std::ceil(expanded.y + expanded.h) - 1.0f) / kTileSize;
  *x0 = static_cast<uint32_t>(std::clamp(x0_raw, 0, columns - 1));
  *y0 = static_cast<uint32_t>(std::clamp(y0_raw, 0, rows - 1));
  *x1 = static_cast<uint32_t>(std::clamp(x1_raw, 0, columns - 1));
  *y1 = static_cast<uint32_t>(std::clamp(y1_raw, 0, rows - 1));
  return *x1 >= *x0 && *y1 >= *y0;
}

const TileHashGrid& BuildTileHashGrid(GpuState& state, const FrameSnapshot& frame,
                                      const std::vector<CommandAnalysis>& analysis, float margin,
                                      const std::vector<uint8_t>* candidates) {
  const int columns = state.tile_columns;
  const int rows = state.tile_rows;
  const uint32_t tile_count = columns > 0 && rows > 0 ? static_cast<uint32_t>(columns * rows) : 0;
  TileHashGrid& grid = state.tile_hash_grid_scratch;
  grid.starts.assign(static_cast<std::size_t>(tile_count) + 1, 0);
  grid.refs.clear();
  if (tile_count == 0) {
    return grid;
  }
  // The command-to-tile range is a pure function of the command bounds, the
  // effect margin and the grid geometry. Keep the previous frame's ranges and
  // recompute only commands whose analysis hash changed; a partial scaled frame
  // then reuses nearly every range instead of repeating the bounds math.
  const bool range_geometry_matches =
      state.tile_range_cache_valid && state.tile_range_columns == columns &&
      state.tile_range_rows == rows && state.tile_range_margin == margin &&
      state.tile_range_frame_width == frame.width &&
      state.tile_range_frame_height == frame.height &&
      state.tile_range_scale_epoch == frame.scale_epoch &&
      state.tile_range_render_scale == frame.render_scale;
  if (!range_geometry_matches) {
    state.tile_command_ranges.assign(frame.commands.size(), TileCommandRangeCacheEntry{});
    state.tile_range_cache_valid = true;
    state.tile_range_columns = columns;
    state.tile_range_rows = rows;
    state.tile_range_margin = margin;
    state.tile_range_frame_width = frame.width;
    state.tile_range_frame_height = frame.height;
    state.tile_range_scale_epoch = frame.scale_epoch;
    state.tile_range_render_scale = frame.render_scale;
  } else if (state.tile_command_ranges.size() != frame.commands.size()) {
    state.tile_command_ranges.resize(frame.commands.size());
  }
  std::vector<TileRangeCacheWork>& ranges = state.tile_range_work_scratch;
  ranges.clear();
  ranges.reserve(frame.commands.size());
  for (std::size_t index = 0; index < frame.commands.size(); ++index) {
    const CommandAnalysis* command = index < analysis.size() ? &analysis[index] : nullptr;
    TileRangeCacheWork range;
    range.index = static_cast<uint64_t>(index);
    range.hash =
        command != nullptr ? command->hash : CommandContentHash(frame.commands[index], 0.0f, 0.0f);
    if (command != nullptr) {
      TileCommandRangeCacheEntry& cached = state.tile_command_ranges[index];
      if (cached.valid && cached.hash == range.hash && cached.has_bounds == command->has_bounds &&
          cached.control == command->control) {
        range.x0 = cached.x0;
        range.y0 = cached.y0;
        range.x1 = cached.x1;
        range.y1 = cached.y1;
        range.touches = cached.touches;
        ++state.tile_range_reuses;
      } else {
        range.touches = CommandTileRange(frame, command, margin, columns, rows, &range.x0,
                                         &range.y0, &range.x1, &range.y1);
        cached = TileCommandRangeCacheEntry{};
        cached.hash = range.hash;
        cached.x0 = range.x0;
        cached.y0 = range.y0;
        cached.x1 = range.x1;
        cached.y1 = range.y1;
        cached.valid = true;
        cached.touches = range.touches;
        cached.has_bounds = command->has_bounds;
        cached.control = command->control;
        ++state.tile_range_recomputes;
      }
    } else {
      // Without per-command analysis there is no stable content key to validate
      // a cached range against, so fall back to recomputing this command.
      range.touches = CommandTileRange(frame, command, margin, columns, rows, &range.x0, &range.y0,
                                       &range.x1, &range.y1);
    }
    if (range.touches) {
      for (uint32_t y = range.y0; y <= range.y1; ++y) {
        for (uint32_t x = range.x0; x <= range.x1; ++x) {
          const std::size_t tile =
              static_cast<std::size_t>(y) * static_cast<std::size_t>(columns) + x;
          if (candidates != nullptr && (*candidates)[tile] == 0) {
            continue;
          }
          ++grid.starts[tile + 1];
        }
      }
    }
    ranges.push_back(range);
  }
  for (uint32_t tile = 0; tile < tile_count; ++tile) {
    grid.starts[tile + 1] += grid.starts[tile];
  }
  grid.refs.resize(grid.starts[tile_count]);
  std::vector<uint32_t>& cursor = state.tile_hash_cursor_scratch;
  cursor.assign(grid.starts.begin(), grid.starts.end());
  for (const TileRangeCacheWork& range : ranges) {
    if (!range.touches) {
      continue;
    }
    for (uint32_t y = range.y0; y <= range.y1; ++y) {
      for (uint32_t x = range.x0; x <= range.x1; ++x) {
        const std::size_t tile =
            static_cast<std::size_t>(y) * static_cast<std::size_t>(columns) + x;
        if (candidates != nullptr && (*candidates)[tile] == 0) {
          continue;
        }
        grid.refs[cursor[tile]++] = TileCommandRef{range.index, range.hash};
      }
    }
  }
  state.tile_hash_command_refs += grid.refs.size();
  state.tile_hash_naive_refs +=
      static_cast<uint64_t>(tile_count) * static_cast<uint64_t>(frame.commands.size());
  return grid;
}

uint64_t HashTile(const FrameSnapshot& frame, const TileEntry& entry, const TileHashGrid& grid,
                  uint32_t tile_index) {
  TileHash hash;
  hash.Pod(frame.width);
  hash.Pod(frame.height);
  hash.Pod(frame.clear_color);
  hash.Pod(entry.x);
  hash.Pod(entry.y);
  hash.Pod(entry.width);
  hash.Pod(entry.height);
  const uint32_t begin = grid.starts[tile_index];
  const uint32_t end = grid.starts[tile_index + 1];
  for (uint32_t ref_index = begin; ref_index < end; ++ref_index) {
    const TileCommandRef& ref = grid.refs[ref_index];
    hash.Pod(ref.index);
    hash.Pod(ref.hash);
  }
  return hash.result();
}

bool PrepareTileCache(GpuState& state, const FrameSnapshot& frame) {
  const int columns = std::max(1, (static_cast<int>(frame.width) + kTileSize - 1) / kTileSize);
  const int rows = std::max(1, (static_cast<int>(frame.height) + kTileSize - 1) / kTileSize);
  if (state.tile_cache_valid && state.tile_columns == columns && state.tile_rows == rows &&
      state.tile_scale_epoch == frame.scale_epoch &&
      state.tile_render_scale == frame.render_scale &&
      state.tile_entries.size() == static_cast<std::size_t>(columns * rows)) {
    return true;
  }
  ReleaseTileCache(state);
  state.tile_scale_epoch = frame.scale_epoch;
  state.tile_render_scale = frame.render_scale;
  uint64_t estimated_bytes = 0;
  for (int y = 0; y < rows; ++y) {
    for (int x = 0; x < columns; ++x) {
      const uint32_t width =
          std::min<uint32_t>(static_cast<uint32_t>(kTileSize), frame.width - x * kTileSize);
      const uint32_t height =
          std::min<uint32_t>(static_cast<uint32_t>(kTileSize), frame.height - y * kTileSize);
      estimated_bytes += static_cast<uint64_t>(width + 2 * kTileBorder) *
                         static_cast<uint64_t>(height + 2 * kTileBorder) * 4ull;
    }
  }
  if (estimated_bytes > kTileCacheCapacity) {
    // Direct rendering already produced the target; disabling the persistent
    // cache keeps a huge frame inside the hard byte cap instead of failing.
    state.tile_cache_skipped = true;
    return false;
  }
  state.tile_columns = columns;
  state.tile_rows = rows;
  state.tile_entries.resize(static_cast<std::size_t>(columns * rows));
  for (int y = 0; y < rows; ++y) {
    for (int x = 0; x < columns; ++x) {
      TileEntry& entry = state.tile_entries[static_cast<std::size_t>(y * columns + x)];
      entry.x = static_cast<uint32_t>(x * kTileSize);
      entry.y = static_cast<uint32_t>(y * kTileSize);
      entry.width = std::min<uint32_t>(static_cast<uint32_t>(kTileSize), frame.width - entry.x);
      entry.height = std::min<uint32_t>(static_cast<uint32_t>(kTileSize), frame.height - entry.y);
      entry.content_hash = 0;
      entry.texture = CreateTexture(
          state, entry.width + 2 * kTileBorder, entry.height + 2 * kTileBorder, state.target_format,
          SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
      if (entry.texture == nullptr) {
        ReleaseTileCache(state);
        return false;
      }
      entry.valid = false;
    }
  }
  state.tile_cache_valid = true;
  return true;
}

bool TileTouchedByDamage(const TileEntry& entry, const FrameDamage& damage) {
  if (damage.full) {
    return true;
  }
  const wy_rect tile{static_cast<float>(entry.x), static_cast<float>(entry.y),
                     static_cast<float>(entry.width), static_cast<float>(entry.height)};
  for (const wy_rect& rect : damage.rects) {
    if (Intersects(tile, rect)) {
      return true;
    }
  }
  return false;
}

const std::vector<DirtyTile>& DirtyTiles(GpuState& state, const FrameSnapshot& frame,
                                         const FrameDamage& damage,
                                         const std::vector<CommandAnalysis>& analysis) {
  std::vector<DirtyTile>& result = state.tile_dirty_scratch;
  result.clear();
  const uint32_t count = static_cast<uint32_t>(state.tile_entries.size());
  if (!state.tile_cache_valid || count == 0) {
    return result;
  }
  const float margin = static_cast<float>(std::max(2, FrameEffectMargin(frame)));
  // Only tiles touched by the frame damage can have different content: damage
  // is derived from the same changed-command bounds and the same effect margin
  // that define each tile's command references. Tiles outside it keep their
  // retained hash, so the hash grid is built for the candidate tiles only.
  std::vector<uint8_t>& candidates = state.tile_dirty_candidates_scratch;
  candidates.clear();
  if (!damage.full) {
    candidates.assign(static_cast<std::size_t>(count), 0);
    for (uint32_t index = 0; index < count; ++index) {
      const TileEntry& entry = state.tile_entries[static_cast<std::size_t>(index)];
      candidates[index] = TileTouchedByDamage(entry, damage) ? 1 : 0;
    }
  }
  const TileHashGrid& grid =
      BuildTileHashGrid(state, frame, analysis, margin, candidates.empty() ? nullptr : &candidates);
  result.reserve(count);
  uint64_t hits = 0;
  for (uint32_t index = 0; index < count; ++index) {
    TileEntry& entry = state.tile_entries[static_cast<std::size_t>(index)];
    const bool candidate = !damage.full && !candidates.empty() ? candidates[index] != 0 : true;
    if (!candidate && entry.valid) {
      ++hits;
      continue;
    }
    const uint64_t expected = HashTile(frame, entry, grid, index);
    ++state.tile_hash_tiles;
    const bool dirty =
        !entry.valid || TileTouchedByDamage(entry, damage) || entry.content_hash != expected;
    if (dirty) {
      result.push_back(DirtyTile{index, expected});
    } else {
      ++hits;
    }
  }
  state.tile_frame_hits += hits;
  state.tile_frame_misses += result.size();
  return result;
}

void CopyRegion(SDL_GPUCopyPass* copy, SDL_GPUTexture* source, uint32_t source_x, uint32_t source_y,
                uint32_t width, uint32_t height, SDL_GPUTexture* destination,
                uint32_t destination_x, uint32_t destination_y) {
  if (width == 0 || height == 0) {
    return;
  }
  SDL_GPUTextureLocation source_location = {};
  source_location.texture = source;
  source_location.x = source_x;
  source_location.y = source_y;
  SDL_GPUTextureLocation destination_location = {};
  destination_location.texture = destination;
  destination_location.x = destination_x;
  destination_location.y = destination_y;
  SDL_CopyGPUTextureToTexture(copy, &source_location, &destination_location, width, height, 1,
                              false);
}

bool CopyTile(SDL_GPUCopyPass* copy, GpuState& state, const FrameSnapshot& frame,
              TileEntry& entry) {
  if (copy == nullptr || state.frame_target.texture == nullptr || entry.texture == nullptr) {
    return false;
  }
  const int frame_width = static_cast<int>(frame.width);
  const int frame_height = static_cast<int>(frame.height);
  const int content_x = static_cast<int>(entry.x);
  const int content_y = static_cast<int>(entry.y);
  const int content_w = static_cast<int>(entry.width);
  const int content_h = static_cast<int>(entry.height);
  const int expanded_x0 = content_x - kTileBorder;
  const int expanded_y0 = content_y - kTileBorder;
  const int source_x0 = std::max(0, expanded_x0);
  const int source_y0 = std::max(0, expanded_y0);
  const int source_x1 = std::min(frame_width, content_x + content_w + kTileBorder);
  const int source_y1 = std::min(frame_height, content_y + content_h + kTileBorder);
  if (source_x1 <= source_x0 || source_y1 <= source_y0) {
    return false;
  }
  // Frame pixel `content_x` always lands on tile texture pixel 1. When the
  // expanded source is clipped at the frame edge, the source origin moves but
  // the content origin does not, so the offset is relative to the content.
  const uint32_t destination_x = static_cast<uint32_t>(kTileBorder + source_x0 - content_x);
  const uint32_t destination_y = static_cast<uint32_t>(kTileBorder + source_y0 - content_y);
  const uint32_t copy_width = static_cast<uint32_t>(source_x1 - source_x0);
  const uint32_t copy_height = static_cast<uint32_t>(source_y1 - source_y0);
  CopyRegion(copy, state.frame_target.texture, static_cast<uint32_t>(source_x0),
             static_cast<uint32_t>(source_y0), copy_width, copy_height, entry.texture,
             destination_x, destination_y);
  // Tiles touching the frame edge do not get real neighbors; replicate the
  // nearest frame column/row so clamp-to-edge filtering matches a full-frame
  // sample at the output border.
  if (expanded_x0 < 0) {
    CopyRegion(copy, state.frame_target.texture, 0, static_cast<uint32_t>(source_y0), 1,
               copy_height, entry.texture, 0, destination_y);
  }
  if (content_x + content_w + kTileBorder > frame_width) {
    CopyRegion(copy, state.frame_target.texture, static_cast<uint32_t>(frame_width - 1),
               static_cast<uint32_t>(source_y0), 1, copy_height, entry.texture,
               static_cast<uint32_t>(content_w + kTileBorder), destination_y);
  }
  if (expanded_y0 < 0) {
    CopyRegion(copy, state.frame_target.texture, static_cast<uint32_t>(source_x0), 0, copy_width, 1,
               entry.texture, destination_x, 0);
  }
  if (content_y + content_h + kTileBorder > frame_height) {
    CopyRegion(copy, state.frame_target.texture, static_cast<uint32_t>(source_x0),
               static_cast<uint32_t>(frame_height - 1), copy_width, 1, entry.texture, destination_x,
               static_cast<uint32_t>(content_h + kTileBorder));
  }
  if (expanded_x0 < 0 && expanded_y0 < 0) {
    CopyRegion(copy, state.frame_target.texture, 0, 0, 1, 1, entry.texture, 0, 0);
  }
  if (content_x + content_w + kTileBorder > frame_width && expanded_y0 < 0) {
    CopyRegion(copy, state.frame_target.texture, static_cast<uint32_t>(frame_width - 1), 0, 1, 1,
               entry.texture, static_cast<uint32_t>(content_w + kTileBorder), 0);
  }
  if (expanded_x0 < 0 && content_y + content_h + kTileBorder > frame_height) {
    CopyRegion(copy, state.frame_target.texture, 0, static_cast<uint32_t>(frame_height - 1), 1, 1,
               entry.texture, 0, static_cast<uint32_t>(content_h + kTileBorder));
  }
  if (content_x + content_w + kTileBorder > frame_width &&
      content_y + content_h + kTileBorder > frame_height) {
    CopyRegion(copy, state.frame_target.texture, static_cast<uint32_t>(frame_width - 1),
               static_cast<uint32_t>(frame_height - 1), 1, 1, entry.texture,
               static_cast<uint32_t>(content_w + kTileBorder),
               static_cast<uint32_t>(content_h + kTileBorder));
  }
  (void)state;
  return true;
}

bool CopyDirtyTiles(SDL_GPUCommandBuffer* command, GpuState& state, const FrameSnapshot& frame,
                    const std::vector<DirtyTile>& dirty) {
  if (command == nullptr || state.frame_target.texture == nullptr) {
    return false;
  }
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(command);
  if (copy == nullptr) {
    return false;
  }
  for (const DirtyTile& item : dirty) {
    TileEntry& entry = state.tile_entries[static_cast<std::size_t>(item.index)];
    if (!CopyTile(copy, state, frame, entry)) {
      SDL_EndGPUCopyPass(copy);
      entry.valid = false;
      state.tile_cache_valid = false;
      return false;
    }
    entry.content_hash = item.content_hash;
    entry.valid = true;
  }
  SDL_EndGPUCopyPass(copy);
  // A content rewrite updates an existing tile texture in place. The composition
  // plan stores only texture identity and destination geometry, so it stays
  // valid: the next scaled present reuses the same mapping and simply samples
  // the updated tile content.
  for (const TileEntry& entry : state.tile_entries) {
    if (!entry.valid) {
      state.tile_cache_valid = false;
      return true;
    }
  }
  state.tile_cache_valid = true;
  return true;
}

// Rebuilds the cached destination mapping only when the tile generation or the
// source/destination dimensions change. Every tile still contributes exactly one
// scissored draw; the plan removes the per-present validation and float math.
bool PrepareTileCompositionPlan(GpuState& state, uint32_t destination_width,
                                uint32_t destination_height, uint32_t source_width,
                                uint32_t source_height) {
  TileCompositionPlan& plan = state.tile_composition_plan;
  if (plan.valid && state.tile_cache_valid && plan.tile_generation == state.tile_generation &&
      plan.destination_width == destination_width &&
      plan.destination_height == destination_height && plan.source_width == source_width &&
      plan.source_height == source_height) {
    ++state.tile_composition_plan_reuses;
    return true;
  }
  plan.valid = false;
  plan.draws.clear();
  if (!state.tile_cache_valid || state.tile_entries.empty()) {
    return false;
  }
  const float scale_x = static_cast<float>(destination_width) / static_cast<float>(source_width);
  const float scale_y = static_cast<float>(destination_height) / static_cast<float>(source_height);
  const float source_to_destination_x =
      static_cast<float>(source_width) / static_cast<float>(destination_width);
  const float source_to_destination_y =
      static_cast<float>(source_height) / static_cast<float>(destination_height);
  plan.draws.reserve(state.tile_entries.size());
  for (const TileEntry& entry : state.tile_entries) {
    if (!entry.valid || entry.texture == nullptr) {
      plan.draws.clear();
      return false;
    }
    const int x0 = static_cast<int>(std::floor(static_cast<float>(entry.x) * scale_x));
    const int y0 = static_cast<int>(std::floor(static_cast<float>(entry.y) * scale_y));
    int x1 = static_cast<int>(std::floor(static_cast<float>(entry.x + entry.width) * scale_x));
    int y1 = static_cast<int>(std::floor(static_cast<float>(entry.y + entry.height) * scale_y));
    x1 = std::min<int>(x1, static_cast<int>(destination_width));
    y1 = std::min<int>(y1, static_cast<int>(destination_height));
    TileCompositionDraw draw;
    draw.texture = entry.texture;
    draw.scissor = SDL_Rect{x0, y0, x1 - x0, y1 - y0};
    draw.uniform[0] = static_cast<float>(entry.x);
    draw.uniform[1] = static_cast<float>(entry.y);
    draw.uniform[2] = static_cast<float>(entry.width);
    draw.uniform[3] = static_cast<float>(entry.height);
    draw.uniform[4] = source_to_destination_x;
    draw.uniform[5] = source_to_destination_y;
    draw.uniform[6] = 1.0f;
    draw.uniform[7] = 0.0f;
    plan.draws.push_back(draw);
  }
  plan.valid = true;
  plan.destination_width = destination_width;
  plan.destination_height = destination_height;
  plan.source_width = source_width;
  plan.source_height = source_height;
  plan.tile_generation = state.tile_generation;
  ++state.tile_composition_plan_builds;
  return true;
}

bool ComposeTileQuads(GpuState& state, SDL_GPUCommandBuffer* command, SDL_GPUTexture* destination,
                      uint32_t destination_width, uint32_t destination_height,
                      uint32_t source_width, uint32_t source_height, bool use_tiles,
                      uint32_t* tile_draws) {
  if (tile_draws != nullptr) {
    *tile_draws = 0;
  }
  if (command == nullptr || destination == nullptr || source_width == 0 || source_height == 0 ||
      destination_width == 0 || destination_height == 0 || state.output_vertex_buffer == nullptr) {
    return false;
  }
  SDL_GPUGraphicsPipeline* tile_pipeline = EnsureTilePipeline(state);
  if (tile_pipeline == nullptr) {
    return false;
  }
  if (use_tiles && !PrepareTileCompositionPlan(state, destination_width, destination_height,
                                               source_width, source_height)) {
    return false;
  }
  SDL_GPUColorTargetInfo target = {};
  target.texture = destination;
  target.load_op = SDL_GPU_LOADOP_DONT_CARE;
  target.store_op = SDL_GPU_STOREOP_STORE;
  SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(command, &target, 1, nullptr);
  if (pass == nullptr) {
    return false;
  }
  SDL_BindGPUGraphicsPipeline(pass, tile_pipeline);
  SDL_GPUBufferBinding binding = {};
  binding.buffer = state.output_vertex_buffer;
  SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
  SDL_GPUTextureSamplerBinding sampler = {};
  sampler.sampler = state.sampler_linear;
  const auto draw_tile = [&](SDL_GPUTexture* texture, float origin_x, float origin_y,
                             float content_width, float content_height, float border,
                             const SDL_Rect& scissor) {
    if (scissor.w <= 0 || scissor.h <= 0) {
      return;
    }
    SDL_SetGPUScissor(pass, &scissor);
    sampler.texture = texture;
    SDL_BindGPUFragmentSamplers(pass, 0, &sampler, 1);
    const float uniform[8] = {
        origin_x,
        origin_y,
        content_width,
        content_height,
        static_cast<float>(source_width) / static_cast<float>(destination_width),
        static_cast<float>(source_height) / static_cast<float>(destination_height),
        border,
        0.0f};
    SDL_PushGPUFragmentUniformData(command, 0, uniform, sizeof(uniform));
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    if (tile_draws != nullptr) {
      ++*tile_draws;
    }
  };
  if (!use_tiles) {
    const SDL_Rect scissor = {0, 0, static_cast<int>(destination_width),
                              static_cast<int>(destination_height)};
    draw_tile(state.frame_target.texture, 0.0f, 0.0f, static_cast<float>(source_width),
              static_cast<float>(source_height), 0.0f, scissor);
  } else {
    for (const TileCompositionDraw& draw : state.tile_composition_plan.draws) {
      if (draw.scissor.w <= 0 || draw.scissor.h <= 0) {
        continue;
      }
      SDL_SetGPUScissor(pass, &draw.scissor);
      sampler.texture = draw.texture;
      SDL_BindGPUFragmentSamplers(pass, 0, &sampler, 1);
      SDL_PushGPUFragmentUniformData(command, 0, draw.uniform, sizeof(draw.uniform));
      SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
      if (tile_draws != nullptr) {
        ++*tile_draws;
      }
    }
  }
  SDL_EndGPURenderPass(pass);
  return true;
}

// Retained-layer key: node identity + subtree content with whole device-pixel
// translation removed + fractional placement + frame scale/format + layer
// effect properties. Two frames that differ only by scrolling a layer by whole
// device pixels therefore produce the same key.
uint64_t ComputeLayerCacheKey(const GpuState& state, const FrameSnapshot& frame,
                              uint32_t frame_width, uint32_t frame_height, size_t begin, size_t end,
                              const wy_rect& bounds) {
  const int origin_x = static_cast<int>(std::floor(bounds.x));
  const int origin_y = static_cast<int>(std::floor(bounds.y));
  const float shift_x = -static_cast<float>(origin_x);
  const float shift_y = -static_cast<float>(origin_y);
  uint64_t hash = 1469598103934665603ull;
  const auto mix = [&hash](const void* data, size_t size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (size_t index = 0; index < size; ++index) {
      hash ^= bytes[index];
      hash *= 1099511628211ull;
    }
  };
  const auto mix_value = [&mix](auto value) { mix(&value, sizeof(value)); };
  const PaintCommand& layer = frame.commands[begin];
  mix_value(layer.layer.identity);
  mix_value(layer.layer.opacity);
  mix_value(layer.layer.blend);
  mix_value(layer.layer.blur);
  mix_value(layer.layer.shadow_color);
  mix_value(layer.layer.shadow_offset_x);
  mix_value(layer.layer.shadow_offset_y);
  mix_value(layer.layer.shadow_blur);
  mix_value(layer.layer.shadow_ambient_color);
  mix_value(layer.layer.shadow_ambient_offset_x);
  mix_value(layer.layer.shadow_ambient_offset_y);
  mix_value(layer.layer.shadow_ambient_blur);
  mix_value(frame.render_scale);
  mix_value(frame.scale_epoch);
  mix_value(frame_width);
  mix_value(frame_height);
  mix_value(state.target_format);
  mix_value(bounds.x - static_cast<float>(origin_x));
  mix_value(bounds.y - static_cast<float>(origin_y));
  mix_value(bounds.w);
  mix_value(bounds.h);
  mix_value(end - begin);
  for (size_t index = begin; index <= end && index < frame.commands.size(); ++index) {
    const uint64_t content_hash = CommandContentHash(frame.commands[index], shift_x, shift_y);
    mix_value(index - begin);
    mix_value(content_hash);
  }
  return MixHash(hash);
}

bool LayerKeyMemoMatches(const LayerKeyMemoEntry& memo, const FrameSnapshot& frame,
                         const std::vector<CommandAnalysis>& analysis, uint32_t frame_width,
                         uint32_t frame_height, SDL_GPUTextureFormat target_format, size_t begin,
                         size_t end, const wy_rect& bounds) {
  if (end >= analysis.size() || memo.begin != begin || memo.end != end ||
      memo.command_hashes.size() != end - begin + 1) {
    return false;
  }
  const PaintCommand& layer = frame.commands[begin];
  const int origin_x = static_cast<int>(std::floor(bounds.x));
  const int origin_y = static_cast<int>(std::floor(bounds.y));
  if (memo.frame_width != frame_width || memo.frame_height != frame_height ||
      memo.target_format != target_format || memo.render_scale != frame.render_scale ||
      memo.scale_epoch != frame.scale_epoch || memo.origin_x != origin_x ||
      memo.origin_y != origin_y || memo.bounds.w != bounds.w || memo.bounds.h != bounds.h ||
      memo.bounds.x - static_cast<float>(memo.origin_x) !=
          bounds.x - static_cast<float>(origin_x) ||
      memo.bounds.y - static_cast<float>(memo.origin_y) !=
          bounds.y - static_cast<float>(origin_y)) {
    return false;
  }
  if (memo.opacity != layer.layer.opacity || memo.blend != layer.layer.blend ||
      memo.blur != layer.layer.blur ||
      std::memcmp(&memo.shadow_color, &layer.layer.shadow_color, sizeof(wy_color)) != 0 ||
      memo.shadow_offset_x != layer.layer.shadow_offset_x ||
      memo.shadow_offset_y != layer.layer.shadow_offset_y ||
      memo.shadow_blur != layer.layer.shadow_blur ||
      std::memcmp(&memo.shadow_ambient_color, &layer.layer.shadow_ambient_color,
                  sizeof(wy_color)) != 0 ||
      memo.shadow_ambient_offset_x != layer.layer.shadow_ambient_offset_x ||
      memo.shadow_ambient_offset_y != layer.layer.shadow_ambient_offset_y ||
      memo.shadow_ambient_blur != layer.layer.shadow_ambient_blur) {
    return false;
  }
  for (size_t index = begin; index <= end; ++index) {
    if (memo.command_hashes[index - begin] != analysis[index].hash) {
      return false;
    }
  }
  return true;
}

}  // namespace

uint64_t LayerCacheKeyFor(GpuState& state, const FrameSnapshot& frame,
                          const std::vector<CommandAnalysis>& analysis, uint32_t frame_width,
                          uint32_t frame_height, std::size_t begin, std::size_t end,
                          const wy_rect& bounds) {
  if (begin >= frame.commands.size() || end < begin) {
    return 0;
  }
  const PaintCommand& layer = frame.commands[begin];
  if (end < analysis.size()) {
    auto it = state.layer_key_memo.find(layer.layer.identity);
    if (it != state.layer_key_memo.end() &&
        LayerKeyMemoMatches(it->second, frame, analysis, frame_width, frame_height,
                            state.target_format, begin, end, bounds)) {
      ++state.layer_key_memo_hits;
      state.layer_key_memo_commands += end - begin + 1;
      it->second.last_used_frame = state.layer_serial;
      return it->second.key;
    }
  }
  const uint64_t key =
      ComputeLayerCacheKey(state, frame, frame_width, frame_height, begin, end, bounds);
  ++state.layer_key_hashes;
  if (end < analysis.size()) {
    LayerKeyMemoEntry entry;
    entry.begin = begin;
    entry.end = end;
    entry.key = key;
    entry.origin_x = static_cast<int>(std::floor(bounds.x));
    entry.origin_y = static_cast<int>(std::floor(bounds.y));
    entry.bounds = bounds;
    entry.opacity = layer.layer.opacity;
    entry.blend = layer.layer.blend;
    entry.blur = layer.layer.blur;
    entry.shadow_color = layer.layer.shadow_color;
    entry.shadow_offset_x = layer.layer.shadow_offset_x;
    entry.shadow_offset_y = layer.layer.shadow_offset_y;
    entry.shadow_blur = layer.layer.shadow_blur;
    entry.shadow_ambient_color = layer.layer.shadow_ambient_color;
    entry.shadow_ambient_offset_x = layer.layer.shadow_ambient_offset_x;
    entry.shadow_ambient_offset_y = layer.layer.shadow_ambient_offset_y;
    entry.shadow_ambient_blur = layer.layer.shadow_ambient_blur;
    entry.render_scale = frame.render_scale;
    entry.scale_epoch = frame.scale_epoch;
    entry.frame_width = frame_width;
    entry.frame_height = frame_height;
    entry.target_format = state.target_format;
    entry.command_hashes.reserve(end - begin + 1);
    for (size_t index = begin; index <= end; ++index) {
      entry.command_hashes.push_back(analysis[index].hash);
    }
    entry.last_used_frame = state.layer_serial;
    bool can_insert = true;
    if (state.layer_key_memo.size() >= kLayerKeyMemoMaxEntries) {
      auto oldest = state.layer_key_memo.end();
      for (auto candidate = state.layer_key_memo.begin(); candidate != state.layer_key_memo.end();
           ++candidate) {
        if (candidate->second.last_used_frame >= state.layer_serial) {
          continue;
        }
        if (oldest == state.layer_key_memo.end() ||
            candidate->second.last_used_frame < oldest->second.last_used_frame) {
          oldest = candidate;
        }
      }
      if (oldest != state.layer_key_memo.end()) {
        state.layer_key_memo.erase(oldest);
      } else {
        // Every entry was used by this frame: do not grow past the bound.
        can_insert = false;
      }
    }
    if (can_insert) {
      state.layer_key_memo[layer.layer.identity] = std::move(entry);
    }
    ++state.layer_key_memo_misses;
  }
  return key;
}

void ReleaseTileCache(GpuState& state) {
  if (state.tile_cache_valid || !state.tile_entries.empty()) {
    ++state.tile_cache_resets;
  }
  for (TileEntry& entry : state.tile_entries) {
    if (entry.texture != nullptr) {
      SDL_ReleaseGPUTexture(state.device, entry.texture);
      entry.texture = nullptr;
    }
    entry.valid = false;
  }
  state.tile_entries.clear();
  state.tile_columns = 0;
  state.tile_rows = 0;
  state.tile_render_scale = 1.0f;
  state.tile_cache_valid = false;
  state.tile_cache_skipped = false;
  ++state.tile_generation;
  state.tile_composition_plan.valid = false;
  state.tile_composition_plan.draws.clear();
}

bool UpdateTileCache(SDL_GPUCommandBuffer* command, GpuState& state, const FrameSnapshot& frame,
                     const FrameDamage& damage, const std::vector<CommandAnalysis>& analysis) {
  if (!PrepareTileCache(state, frame)) {
    // Capacity overflow is a supported fallback, not a render failure.
    return state.tile_cache_skipped;
  }
  const std::vector<DirtyTile>& dirty = DirtyTiles(state, frame, damage, analysis);
  if (dirty.empty()) {
    return state.tile_cache_valid;
  }
  return CopyDirtyTiles(command, state, frame, dirty);
}

uint64_t TileCacheBytes(const GpuState& state) {
  uint64_t bytes = 0;
  for (const TileEntry& entry : state.tile_entries) {
    bytes += static_cast<uint64_t>(entry.width + 2 * kTileBorder) *
             (entry.height + 2 * kTileBorder) * 4ull;
  }
  return bytes;
}

uint64_t TileCacheCapacityBytes() { return kTileCacheCapacity; }

bool ComposeScaledTiles(GpuState& state, SDL_GPUCommandBuffer* command, SDL_GPUTexture* destination,
                        uint32_t destination_width, uint32_t destination_height,
                        uint32_t source_width, uint32_t source_height, uint32_t* tile_draws) {
  return ComposeTileQuads(state, command, destination, destination_width, destination_height,
                          source_width, source_height, true, tile_draws);
}

bool ComposeScaledFullFrame(GpuState& state, SDL_GPUCommandBuffer* command,
                            SDL_GPUTexture* destination, uint32_t destination_width,
                            uint32_t destination_height, uint32_t source_width,
                            uint32_t source_height) {
  return ComposeTileQuads(state, command, destination, destination_width, destination_height,
                          source_width, source_height, false, nullptr);
}

void ReleaseLayerCache(GpuState& state) {
  for (auto& item : state.layer_cache) {
    if (item.second.texture != nullptr) {
      SDL_ReleaseGPUTexture(state.device, item.second.texture);
      item.second.texture = nullptr;
    }
  }
  state.layer_cache.clear();
  state.layer_cache_bytes = 0;
  state.layer_key_memo.clear();
}

void BeginLayerCacheFrame(GpuState& state) {
  ++state.layer_serial;
  while (!state.layer_cache.empty() && (state.layer_cache.size() > kLayerCacheMaxEntries ||
                                        state.layer_cache_bytes > kLayerCacheCapacity)) {
    auto oldest = state.layer_cache.end();
    for (auto it = state.layer_cache.begin(); it != state.layer_cache.end(); ++it) {
      if (it->second.last_used_frame >= state.layer_serial) {
        continue;
      }
      if (oldest == state.layer_cache.end() ||
          it->second.last_used_frame < oldest->second.last_used_frame) {
        oldest = it;
      }
    }
    if (oldest == state.layer_cache.end()) {
      // Every entry was used by the current frame; wait for a frame where the
      // budget can be enforced without releasing a live cache hit.
      break;
    }
    state.layer_cache_bytes = oldest->second.bytes > state.layer_cache_bytes
                                  ? 0
                                  : state.layer_cache_bytes - oldest->second.bytes;
    if (oldest->second.texture != nullptr) {
      SDL_ReleaseGPUTexture(state.device, oldest->second.texture);
    }
    state.layer_cache.erase(oldest);
    ++state.layer_cache_evictions;
  }
}

void EndLayerCacheFrame(GpuState& state) {
  if (state.layer_cache.size() <= kLayerCacheMaxEntries &&
      state.layer_cache_bytes <= kLayerCacheCapacity) {
    return;
  }
  // New entries recorded this frame are already submitted or about to be; trim
  // the oldest entries that were not used now. SDL defers destruction until any
  // in-flight command buffer releases the texture.
  while (!state.layer_cache.empty() && (state.layer_cache.size() > kLayerCacheMaxEntries ||
                                        state.layer_cache_bytes > kLayerCacheCapacity)) {
    auto oldest = state.layer_cache.end();
    for (auto it = state.layer_cache.begin(); it != state.layer_cache.end(); ++it) {
      if (it->second.last_used_frame >= state.layer_serial) {
        continue;
      }
      if (oldest == state.layer_cache.end() ||
          it->second.last_used_frame < oldest->second.last_used_frame) {
        oldest = it;
      }
    }
    if (oldest == state.layer_cache.end()) {
      break;
    }
    state.layer_cache_bytes = oldest->second.bytes > state.layer_cache_bytes
                                  ? 0
                                  : state.layer_cache_bytes - oldest->second.bytes;
    if (oldest->second.texture != nullptr) {
      SDL_ReleaseGPUTexture(state.device, oldest->second.texture);
    }
    state.layer_cache.erase(oldest);
    ++state.layer_cache_evictions;
  }
}

uint64_t LayerCacheBytes(const GpuState& state) { return state.layer_cache_bytes; }

uint64_t LayerCacheCapacityBytes() { return kLayerCacheCapacity; }

uint64_t FullFrameTransientBudgetBytes() { return kFullFrameTransientBudget; }

bool FullFrameTransientFits(uint32_t width, uint32_t height, uint32_t bytes_per_pixel) {
  if (width == 0 || height == 0 || bytes_per_pixel == 0) {
    return false;
  }
  const uint64_t bytes = static_cast<uint64_t>(width) * static_cast<uint64_t>(height) *
                         static_cast<uint64_t>(bytes_per_pixel);
  return bytes <= kFullFrameTransientBudget;
}

uint32_t TileScopedDrawCalls(const FrameSnapshot& frame,
                             const std::vector<CommandAnalysis>& analysis,
                             const FrameDamage& damage) {
  if (!damage.has_damage) {
    return 0;
  }
  const int columns = std::max(1, (static_cast<int>(frame.width) + kTileSize - 1) / kTileSize);
  const int rows = std::max(1, (static_cast<int>(frame.height) + kTileSize - 1) / kTileSize);
  uint32_t draws = 0;
  for (int y = 0; y < rows; ++y) {
    for (int x = 0; x < columns; ++x) {
      if (!damage.full && !DamageMarksTile(damage.rects, x, y, columns, rows)) {
        continue;
      }
      const wy_rect tile{
          static_cast<float>(x * kTileSize), static_cast<float>(y * kTileSize),
          static_cast<float>(std::min(kTileSize, static_cast<int>(frame.width) - x * kTileSize)),
          static_cast<float>(std::min(kTileSize, static_cast<int>(frame.height) - y * kTileSize))};
      for (const CommandAnalysis& command : analysis) {
        if (command.has_bounds) {
          if (Intersects(command.bounds, tile)) {
            ++draws;
          }
        } else {
          ++draws;
        }
      }
    }
  }
  return draws;
}

bool PresentWindowMinimized(void* window) {
  return window != nullptr &&
         (SDL_GetWindowFlags(static_cast<SDL_Window*>(window)) & SDL_WINDOW_MINIMIZED) != 0;
}

void UpdateMemoryStats(wy_context* ctx, const GpuState& state, uint32_t width, uint32_t height) {
  if (ctx == nullptr) {
    return;
  }
  const uint64_t tile_bytes = TileCacheBytes(state);
  const uint64_t layer_bytes = LayerCacheBytes(state);
  const uint64_t target_bytes =
      state.frame_target.texture == nullptr ? 0 : static_cast<uint64_t>(width) * height * 4ull;
  uint64_t transient_bytes = 0;
  for (const auto& pool : state.transient_pools) {
    for (const TransientTexture& entry : pool) {
      if (entry.texture != nullptr) {
        transient_bytes +=
            static_cast<uint64_t>(entry.width) * entry.height * (entry.mask ? 1ull : 4ull);
      }
    }
  }
  ctx->present_stats.tile_cache_bytes = tile_bytes;
  ctx->present_stats.tile_cache_capacity_bytes = kTileCacheCapacity;
  uint64_t stream_bytes = 0;
  for (const StreamBuffer& stream : state.vertex_streams) {
    stream_bytes += stream.capacity;
  }
  for (const StreamBuffer& stream : state.segment_streams) {
    stream_bytes += stream.capacity;
  }
  ctx->present_stats.gpu_memory_bytes = target_bytes + tile_bytes + layer_bytes + transient_bytes +
                                        stream_bytes + GlyphAtlasBytes(state);
  ctx->present_stats.glyph_atlas_bytes = GlyphAtlasBytes(state);
  ctx->present_stats.glyph_atlas_pages = state.glyph_atlas_page_count;
  ctx->present_stats.glyph_atlas_entries = static_cast<uint32_t>(state.glyph_atlas_entries.size());
  ctx->present_stats.glyph_atlas_uploads = state.glyph_atlas_uploads;
  ctx->present_stats.glyph_atlas_fallbacks = state.glyph_atlas_fallbacks;
  ctx->present_stats.stream_buffer_allocations =
      static_cast<uint32_t>(state.stream_buffer_allocations);
  ctx->present_stats.stream_buffer_reuses = state.stream_buffer_reuses;
  ctx->present_stats.transient_target_allocations =
      static_cast<uint32_t>(state.transient_target_allocations);
  ctx->present_stats.transient_target_reuses = state.transient_target_reuses;
  ctx->present_stats.path_geometry_cache_hits = state.path_geometry_cache_hits;
  ctx->present_stats.path_geometry_cache_misses = state.path_geometry_cache_misses;
  ctx->present_stats.layer_cache_bytes = layer_bytes;
  ctx->present_stats.layer_cache_entries = static_cast<uint32_t>(state.layer_cache.size());
  ctx->present_stats.layer_cache_evictions = state.layer_cache_evictions;
  ctx->tile_cache_resets = state.tile_cache_resets;
}

void UpdateTileStats(wy_context* ctx, GpuState& state, const FrameSnapshot& frame,
                     const FrameDamage& damage) {
  const int columns = std::max(1, (static_cast<int>(frame.width) + kTileSize - 1) / kTileSize);
  const int rows = std::max(1, (static_cast<int>(frame.height) + kTileSize - 1) / kTileSize);
  const uint32_t tile_count = static_cast<uint32_t>(columns * rows);
  uint32_t dirty_tiles = 0;
  if (damage.has_damage) {
    if (damage.full) {
      dirty_tiles = tile_count;
    } else {
      for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < columns; ++x) {
          if (DamageMarksTile(damage.rects, x, y, columns, rows)) {
            ++dirty_tiles;
          }
        }
      }
    }
  }
  ctx->stats.tile_count = tile_count;
  ctx->stats.tile_rasterized = dirty_tiles;
  if (state.tile_cache_valid) {
    ctx->stats.tile_cache_hits = static_cast<uint32_t>(state.tile_frame_hits);
    ctx->stats.tile_cache_misses = static_cast<uint32_t>(state.tile_frame_misses);
  } else {
    ctx->stats.tile_cache_misses = dirty_tiles;
    ctx->stats.tile_cache_hits = tile_count - dirty_tiles;
  }
}

void PublishSkippedFrameStats(wy_context* ctx, GpuState& state, const FrameSnapshot& frame) {
  if (ctx == nullptr) {
    return;
  }
  state.tile_frame_hits = state.tile_cache_valid ? state.tile_entries.size() : 0;
  state.tile_frame_misses = 0;
  state.layer_frame_hits = 0;
  state.layer_frame_misses = 0;
  ctx->damage_rects.clear();
  ctx->stats.dirty_rects = 0;
  ctx->stats.draw_calls = 0;
  ctx->stats.gpu_draw_calls = 0;
  ctx->stats.glyph_atlas_draws = 0;
  ctx->stats.glyph_atlas_glyphs = 0;
  ctx->stats.glyph_path_draws = 0;
  ctx->stats.layer_cache_hits = 0;
  ctx->stats.layer_cache_misses = 0;
  ctx->stats.layer_cache_entries = static_cast<uint32_t>(state.layer_cache.size());
  ctx->stats.layer_cache_bytes = LayerCacheBytes(state);
  UpdateTileStats(ctx, state, frame, FrameDamage{});
  UpdateMemoryStats(ctx, state, frame.width, frame.height);
}

void PublishFrameStats(wy_context* ctx, const FrameSnapshot& frame, GpuState& state,
                       const FrameCompiler& compiler, const std::vector<CommandAnalysis>& analysis,
                       const FrameDamage& damage) {
  if (ctx == nullptr) {
    return;
  }
  ctx->damage_rects.clear();
  if (damage.has_damage) {
    ctx->damage_rects.insert(ctx->damage_rects.end(), damage.rects.begin(), damage.rects.end());
  }
  ctx->stats.dirty_rects = static_cast<uint32_t>(ctx->damage_rects.size());
  ctx->stats.draw_calls = static_cast<uint32_t>(frame.commands.size());
  ctx->stats.gpu_draw_calls = compiler.draw_ops();
  ctx->stats.glyph_atlas_draws = compiler.atlas_draws();
  ctx->stats.glyph_atlas_glyphs = compiler.atlas_glyphs();
  ctx->stats.glyph_path_draws = compiler.path_glyphs();
  ctx->stats.tile_draw_calls = TileScopedDrawCalls(frame, analysis, damage);
  ctx->stats.layer_cache_hits = static_cast<uint32_t>(state.layer_frame_hits);
  ctx->stats.layer_cache_misses = static_cast<uint32_t>(state.layer_frame_misses);
  ctx->stats.layer_cache_entries = static_cast<uint32_t>(state.layer_cache.size());
  ctx->stats.layer_cache_bytes = LayerCacheBytes(state);
  ctx->present_stats.layer_cache_hits += state.layer_frame_hits;
  ctx->present_stats.layer_cache_misses += state.layer_frame_misses;
  UpdateTileStats(ctx, state, frame, damage);
  UpdateMemoryStats(ctx, state, frame.width, frame.height);
}

}  // namespace wenyi::gpu
