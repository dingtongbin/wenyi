// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstddef>

#include "core/internal.h"
#include "gpu_internal.h"
#include "paint/frame_analysis.h"
#include "paint/frame_snapshot.h"

namespace wenyi::gpu {

class FrameCompiler;

// Populates the existing frame-stat tile fields from the retained per-tile
// content hashes and the current damage list.
void UpdateTileStats(wy_context* ctx, GpuState& state, const FrameSnapshot& frame,
                     const FrameDamage& damage);

// Publishes the per-frame counters after a compiled frame, including the real
// GPU draw-op count and glyph-atlas/text-path counters plus the retained tile
// and memory stats.
void PublishFrameStats(wy_context* ctx, const FrameSnapshot& frame, GpuState& state,
                       const FrameCompiler& compiler, const std::vector<CommandAnalysis>& analysis,
                       const FrameDamage& damage);

// Publishes a skipped/cached frame: no damage and no compiler draw work.
void PublishSkippedFrameStats(wy_context* ctx, GpuState& state, const FrameSnapshot& frame);

// Persistent 256x256 device-pixel color tiles with a one-pixel replicate border
// and a per-tile content hash. The cache is maintained for scaled presents and
// diagnostic capture; a 1:1 SDR present still uses one retained full-frame blit,
// which is cheaper than the all-tile sweep.
void ReleaseTileCache(GpuState& state);
bool UpdateTileCache(SDL_GPUCommandBuffer* command, GpuState& state, const FrameSnapshot& frame,
                     const FrameDamage& damage, const std::vector<CommandAnalysis>& analysis);
uint64_t TileCacheBytes(const GpuState& state);
uint64_t TileCacheCapacityBytes();
// Composes the retained device-pixel tiles into `destination` through the
// scale-aware tile shader. Each fragment belongs to exactly one tile rectangle
// and samples the tile's one-pixel border, so a scaled swapchain gets the same
// linear-filtered pixels as one full-frame draw. Returns false when a tile is
// invalid or the tile pipeline is unavailable.
bool ComposeScaledTiles(GpuState& state, SDL_GPUCommandBuffer* command, SDL_GPUTexture* destination,
                        uint32_t destination_width, uint32_t destination_height,
                        uint32_t source_width, uint32_t source_height, uint32_t* tile_draws);
// Full-frame reference composition through the same tile shader (border 0) so
// scaled tile presentation can be compared pixel-for-pixel with the retained
// full-frame path.
bool ComposeScaledFullFrame(GpuState& state, SDL_GPUCommandBuffer* command,
                            SDL_GPUTexture* destination, uint32_t destination_width,
                            uint32_t destination_height, uint32_t source_width,
                            uint32_t source_height);
// Retained per-layer/display-list raster cache. Entries are bounded by bytes and
// entry count and evicted least-recently-used when a frame exceeds the budget.
void ReleaseLayerCache(GpuState& state);
void BeginLayerCacheFrame(GpuState& state);
void EndLayerCacheFrame(GpuState& state);
// Retained-layer key for the command range [begin, end]. Reuses the previous
// key when the layer placement, effect properties, frame scale/format and every
// command analysis hash are unchanged; otherwise it hashes the subtree and
// updates the bounded per-identity memo. `analysis` must cover the range.
uint64_t LayerCacheKeyFor(GpuState& state, const FrameSnapshot& frame,
                          const std::vector<CommandAnalysis>& analysis, uint32_t frame_width,
                          uint32_t frame_height, std::size_t begin, std::size_t end,
                          const wy_rect& bounds);
uint64_t LayerCacheBytes(const GpuState& state);
uint64_t LayerCacheCapacityBytes();
// Command x dirty-tile draw work used for tile-scoped accounting.
uint32_t TileScopedDrawCalls(const FrameSnapshot& frame,
                             const std::vector<CommandAnalysis>& analysis,
                             const FrameDamage& damage);
void UpdateMemoryStats(wy_context* ctx, const GpuState& state, uint32_t width, uint32_t height);
bool PresentWindowMinimized(void* window);

}  // namespace wenyi::gpu
