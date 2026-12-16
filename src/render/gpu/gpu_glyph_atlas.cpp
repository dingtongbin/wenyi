// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "gpu_glyph_atlas.h"

#include <algorithm>
#include <cstring>

namespace wenyi::gpu {
namespace {

constexpr uint32_t kGlyphPadding = 1;

uint8_t CoverageAt(const GlyphBitmap& bitmap, int x, int y) {
  const int channels = std::max(1, bitmap.channels);
  const size_t stride = static_cast<size_t>(bitmap.width) * static_cast<size_t>(channels);
  const uint8_t* pixel = bitmap.pixels.data() + static_cast<size_t>(y) * stride +
                         static_cast<size_t>(x) * static_cast<size_t>(channels);
  if (channels < 3) {
    return pixel[0];
  }
  return static_cast<uint8_t>((static_cast<uint32_t>(pixel[0]) + pixel[1] + pixel[2]) / 3u);
}

bool PlaceInPage(GlyphAtlasPage* page, uint32_t cell_width, uint32_t cell_height, uint32_t* x,
                 uint32_t* y) {
  if (page == nullptr || !page->used || page->texture == nullptr) {
    return false;
  }
  if (cell_width > kGlyphAtlasPageSize || cell_height > kGlyphAtlasPageSize) {
    return false;
  }
  if (page->shelf_x + cell_width > kGlyphAtlasPageSize) {
    page->shelf_y += page->shelf_height;
    page->shelf_x = 0;
    page->shelf_height = 0;
  }
  if (page->shelf_y + cell_height > kGlyphAtlasPageSize) {
    return false;
  }
  *x = page->shelf_x;
  *y = page->shelf_y;
  page->shelf_x += cell_width;
  page->shelf_height = std::max(page->shelf_height, cell_height);
  return true;
}

}  // namespace

uint8_t GlyphCoverageByte(uint8_t value, bool apply_contrast) {
  return apply_contrast ? ApplyTextContrast(value) : value;
}

namespace {

GlyphAtlasLookupSlot& LookupSlot(GpuState& state, uint64_t key) {
  return state.glyph_lookup_cache[key & (GpuState::kGlyphLookupCacheSize - 1)];
}

void StoreLookupSlot(GpuState& state, uint64_t key, const GlyphAtlasEntry& entry) {
  GlyphAtlasLookupSlot& slot = LookupSlot(state, key);
  slot.key = key;
  slot.entry = entry;
  slot.valid = true;
}

}  // namespace

bool LookupGlyphAtlasEntry(GpuState& state, uint64_t key, GlyphAtlasEntry* entry) {
  if (entry == nullptr) {
    return false;
  }
  const GlyphAtlasLookupSlot& slot = LookupSlot(state, key);
  if (slot.valid && slot.key == key) {
    *entry = slot.entry;
    ++state.glyph_atlas_early_hits;
    return true;
  }
  const auto cached = state.glyph_atlas_entries.find(key);
  if (cached == state.glyph_atlas_entries.end() || cached->second.texture == nullptr) {
    return false;
  }
  *entry = cached->second;
  StoreLookupSlot(state, key, cached->second);
  ++state.glyph_atlas_early_hits;
  return true;
}

bool AcquireGlyphAtlasEntry(GpuState& state, uint64_t key, const GlyphBitmap& bitmap,
                            bool apply_contrast, GlyphAtlasEntry* entry,
                            std::vector<GlyphAtlasUpload>* uploads) {
  if (entry == nullptr || uploads == nullptr || state.device == nullptr || bitmap.width <= 0 ||
      bitmap.height <= 0 ||
      bitmap.pixels.size() < static_cast<size_t>(bitmap.width) *
                                 static_cast<size_t>(bitmap.height) *
                                 static_cast<size_t>(std::max(1, bitmap.channels))) {
    return false;
  }
  const auto cached = state.glyph_atlas_entries.find(key);
  if (cached != state.glyph_atlas_entries.end() && cached->second.texture != nullptr) {
    *entry = cached->second;
    StoreLookupSlot(state, key, cached->second);
    return true;
  }

  const uint32_t cell_width = static_cast<uint32_t>(bitmap.width) + kGlyphPadding * 2;
  const uint32_t cell_height = static_cast<uint32_t>(bitmap.height) + kGlyphPadding * 2;
  if (cell_width > kGlyphAtlasPageSize || cell_height > kGlyphAtlasPageSize) {
    return false;
  }
  uint32_t page_index = 0;
  uint32_t cell_x = 0;
  uint32_t cell_y = 0;
  bool placed = false;
  for (; page_index < state.glyph_atlas_page_count; ++page_index) {
    if (PlaceInPage(&state.glyph_atlas_pages[page_index], cell_width, cell_height, &cell_x,
                    &cell_y)) {
      placed = true;
      break;
    }
  }
  if (!placed) {
    if (state.glyph_atlas_page_count >= kMaxGlyphAtlasPages) {
      return false;
    }
    page_index = state.glyph_atlas_page_count;
    GlyphAtlasPage page;
    page.texture = CreateTexture(state, kGlyphAtlasPageSize, kGlyphAtlasPageSize,
                                 SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    if (page.texture == nullptr) {
      return false;
    }
    page.used = true;
    state.glyph_atlas_pages[page_index] = page;
    ++state.glyph_atlas_page_count;
    if (!PlaceInPage(&state.glyph_atlas_pages[page_index], cell_width, cell_height, &cell_x,
                     &cell_y)) {
      return false;
    }
  }

  GlyphAtlasUpload upload;
  upload.texture = state.glyph_atlas_pages[page_index].texture;
  upload.x = cell_x;
  upload.y = cell_y;
  upload.width = cell_width;
  upload.height = cell_height;
  upload.pixels.assign(static_cast<size_t>(cell_width) * cell_height, 0);
  for (int row = 0; row < bitmap.height; ++row) {
    uint8_t* destination = upload.pixels.data() +
                           static_cast<size_t>(row + kGlyphPadding) * cell_width + kGlyphPadding;
    for (int column = 0; column < bitmap.width; ++column) {
      const uint8_t coverage = CoverageAt(bitmap, column, row);
      destination[column] = apply_contrast ? ApplyTextContrast(coverage) : coverage;
    }
  }

  GlyphAtlasEntry placed_entry;
  placed_entry.texture = upload.texture;
  placed_entry.u0 = static_cast<float>(cell_x + kGlyphPadding) / kGlyphAtlasPageSize;
  placed_entry.v0 = static_cast<float>(cell_y + kGlyphPadding) / kGlyphAtlasPageSize;
  placed_entry.u1 = static_cast<float>(cell_x + kGlyphPadding + bitmap.width) / kGlyphAtlasPageSize;
  placed_entry.v1 =
      static_cast<float>(cell_y + kGlyphPadding + bitmap.height) / kGlyphAtlasPageSize;
  placed_entry.width = bitmap.width;
  placed_entry.height = bitmap.height;
  placed_entry.x_offset = bitmap.x_offset;
  placed_entry.y_offset = bitmap.y_offset;
  placed_entry.advance = bitmap.advance;
  state.glyph_atlas_entries[key] = placed_entry;
  StoreLookupSlot(state, key, placed_entry);
  ++state.glyph_atlas_uploads;
  uploads->push_back(std::move(upload));
  *entry = placed_entry;
  return true;
}

void ReleaseGlyphAtlas(GpuState& state) {
  for (GlyphAtlasPage& page : state.glyph_atlas_pages) {
    if (state.device != nullptr && page.texture != nullptr) {
      SDL_ReleaseGPUTexture(state.device, page.texture);
    }
    page = GlyphAtlasPage{};
  }
  state.glyph_atlas_entries.clear();
  for (GlyphAtlasLookupSlot& slot : state.glyph_lookup_cache) {
    slot = GlyphAtlasLookupSlot{};
  }
  state.glyph_atlas_page_count = 0;
}

uint64_t GlyphAtlasBytes(const GpuState& state) {
  return static_cast<uint64_t>(state.glyph_atlas_page_count) * kGlyphAtlasPageSize *
         kGlyphAtlasPageSize;
}

}  // namespace wenyi::gpu
