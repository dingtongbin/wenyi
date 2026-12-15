// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <vector>

#include "gpu_internal.h"
#include "text/font.h"

namespace wenyi::gpu {

// A sub-rectangle of an atlas page that must be uploaded before rendering.
// Bytes are tightly packed R8 rows of `width` x `height`.
struct GlyphAtlasUpload {
  SDL_GPUTexture* texture = nullptr;
  uint32_t x = 0;
  uint32_t y = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint8_t> pixels;
};

// Returns the atlas entry for `key`, packing `bitmap` into a new shelf cell
// when the key is not cached. The key must cover the font resource, face,
// glyph/codepoint, pixel size and subpixel phase. `apply_contrast` gamma-corrects
// small-text coverage so atlas compositing matches the software reference's
// text weight. A failed allocation (all pages full) returns false; callers then
// use the bounded per-glyph texture fallback so text is never dropped.
bool AcquireGlyphAtlasEntry(GpuState& state, uint64_t key, const GlyphBitmap& bitmap,
                            bool apply_contrast, GlyphAtlasEntry* entry,
                            std::vector<GlyphAtlasUpload>* uploads);

// Looks up an already packed glyph without rasterizing or uploading. A hit
// carries the same pixel metrics as the bitmap the entry was built from, so the
// text emitter can place the quad directly and skip the font cache and the
// per-glyph CPU copy. `state.glyph_atlas_early_hits` records the avoided work
// for benchmarks and acceptance checks.
bool LookupGlyphAtlasEntry(GpuState& state, uint64_t key, GlyphAtlasEntry* entry);

// Applies the small-text contrast curve used by the software reference to one
// coverage byte. Identity when `apply_contrast` is false.
uint8_t GlyphCoverageByte(uint8_t value, bool apply_contrast);

// Releases atlas pages and entries. Only valid while no submission can still
// sample them (device destruction or explicit cache clear).
void ReleaseGlyphAtlas(GpuState& state);

// Persistent atlas bytes (page textures only, excluding the CPU packing state).
uint64_t GlyphAtlasBytes(const GpuState& state);

}  // namespace wenyi::gpu
