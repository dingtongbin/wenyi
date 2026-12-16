// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "text/font.h"

namespace wenyi::software {
namespace {

struct GlyphCacheKey {
  const Font* font = nullptr;
  uint32_t glyph = 0;
  uint32_t face = 0;
  uint32_t pixel_size_bits = 0;
  uint32_t shift_x_bits = 0;
  uint8_t by_codepoint = 0;
  uint8_t contrast = 0;
  uint8_t mode = 0;
};

struct GlyphCacheEntry {
  GlyphCacheKey key;
  std::shared_ptr<const GlyphBitmap> bitmap;
};

struct LayoutCacheKey {
  const Font* font = nullptr;
  std::string text;
  uint32_t size_bits = 0;
  uint32_t line_height_bits = 0;
  uint32_t letter_spacing_bits = 0;
  uint32_t max_width_bits = 0;
  uint32_t pixel_scale_bits = 0;
  int32_t wrap = 0;
  bool ellipsis = false;
};

struct LayoutCacheEntry {
  LayoutCacheKey key;
  std::shared_ptr<const TextLayout> layout;
};

}  // namespace

struct SoftwareTextCache {
  std::vector<LayoutCacheEntry> layouts;
  std::vector<GlyphCacheEntry> glyphs;
  // Open-addressed indices into the entry vectors, storing index + 1 with 0
  // as an empty slot. The per-frame cache is built once on the render thread
  // and then read lock-free by tile workers; hashing keeps repeated glyph and
  // layout lookups constant-time for document-sized text runs instead of
  // scanning every prewarmed entry.
  std::vector<uint32_t> layout_slots;
  std::vector<uint32_t> glyph_slots;
};

void SoftwareTextCacheDeleter::operator()(SoftwareTextCache* cache) const { delete cache; }

namespace {

constexpr size_t kMaxFrameGlyphEntries = 8192;
constexpr size_t kMaxFrameLayoutEntries = 128;
// Small caches scan faster than allocating and probing a hash index. Switch to
// the open-addressed index only once a frame has enough distinct entries for
// the asymptotic saving to outweigh the table setup.
constexpr size_t kGlyphLinearLimit = 16;
constexpr size_t kLayoutLinearLimit = 8;

// Trivial pointer-only thread-local state; no nontrivial destructor is
// registered on pooled worker threads. Fallback shared_ptr entries are kept
// alive by the scratch bound to the current render worker.
thread_local const SoftwareTextCache* g_frame_text_cache = nullptr;

uint64_t MixHash(uint64_t hash, uint64_t value) {
  hash ^= value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2);
  return hash;
}

size_t SlotIndex(uint64_t hash, size_t mask) {
  return static_cast<size_t>(hash ^ (hash >> 32)) & mask;
}

bool SameGlyphKey(const GlyphCacheKey& a, const GlyphCacheKey& b) {
  return a.font == b.font && a.glyph == b.glyph && a.face == b.face &&
         a.pixel_size_bits == b.pixel_size_bits && a.shift_x_bits == b.shift_x_bits &&
         a.by_codepoint == b.by_codepoint && a.contrast == b.contrast && a.mode == b.mode;
}

bool LayoutKeyMatches(const LayoutCacheKey& key, const Font* font, std::string_view utf8,
                      const TextLayoutOptions& options) {
  return key.font == font && key.size_bits == std::bit_cast<uint32_t>(options.size) &&
         key.line_height_bits == std::bit_cast<uint32_t>(options.line_height) &&
         key.letter_spacing_bits == std::bit_cast<uint32_t>(options.letter_spacing) &&
         key.max_width_bits == std::bit_cast<uint32_t>(options.max_width) &&
         key.pixel_scale_bits == std::bit_cast<uint32_t>(options.pixel_scale) &&
         key.wrap == options.wrap && key.ellipsis == options.ellipsis &&
         std::string_view(key.text) == utf8;
}

LayoutCacheKey MakeLayoutKey(const Font* font, std::string_view utf8,
                             const TextLayoutOptions& options) {
  LayoutCacheKey key;
  key.font = font;
  key.text.assign(utf8.data(), utf8.size());
  key.size_bits = std::bit_cast<uint32_t>(options.size);
  key.line_height_bits = std::bit_cast<uint32_t>(options.line_height);
  key.letter_spacing_bits = std::bit_cast<uint32_t>(options.letter_spacing);
  key.max_width_bits = std::bit_cast<uint32_t>(options.max_width);
  key.pixel_scale_bits = std::bit_cast<uint32_t>(options.pixel_scale);
  key.wrap = options.wrap;
  key.ellipsis = options.ellipsis;
  return key;
}

GlyphCacheKey MakeGlyphKey(const Font* font, const TextGlyph& item, float physical_size,
                           float shift_x, bool contrast) {
  return GlyphCacheKey{
      font,
      item.glyph,
      item.face,
      std::bit_cast<uint32_t>(physical_size),
      std::bit_cast<uint32_t>(shift_x),
      static_cast<uint8_t>(item.by_codepoint ? 1 : 0),
      static_cast<uint8_t>(contrast ? 1 : 0),
      static_cast<uint8_t>(GlyphRasterMode::kGrayscale),
  };
}

uint64_t GlyphKeyHash(const GlyphCacheKey& key) {
  uint64_t hash = 0x9e3779b97f4a7c15ull;
  hash = MixHash(hash, reinterpret_cast<uintptr_t>(key.font));
  hash = MixHash(hash, key.glyph);
  hash = MixHash(hash, key.face);
  hash = MixHash(hash, key.pixel_size_bits);
  hash = MixHash(hash, key.shift_x_bits);
  hash = MixHash(hash, static_cast<uint64_t>(key.by_codepoint) |
                           (static_cast<uint64_t>(key.contrast) << 8) |
                           (static_cast<uint64_t>(key.mode) << 16));
  return hash;
}

uint64_t LayoutKeyHash(const LayoutCacheKey& key) {
  uint64_t hash = 0x517cc1b727220a95ull;
  hash = MixHash(hash, reinterpret_cast<uintptr_t>(key.font));
  for (const char character : key.text) {
    hash = MixHash(hash, static_cast<uint8_t>(character));
  }
  hash = MixHash(hash, key.size_bits);
  hash = MixHash(hash, key.line_height_bits);
  hash = MixHash(hash, key.letter_spacing_bits);
  hash = MixHash(hash, key.max_width_bits);
  hash = MixHash(hash, key.pixel_scale_bits);
  hash = MixHash(
      hash, static_cast<uint64_t>(key.wrap) | (static_cast<uint64_t>(key.ellipsis ? 1 : 0) << 32));
  return hash;
}

uint64_t LayoutQueryHash(const Font* font, std::string_view utf8,
                         const TextLayoutOptions& options) {
  uint64_t hash = 0x517cc1b727220a95ull;
  hash = MixHash(hash, reinterpret_cast<uintptr_t>(font));
  for (const char character : utf8) {
    hash = MixHash(hash, static_cast<uint8_t>(character));
  }
  hash = MixHash(hash, std::bit_cast<uint32_t>(options.size));
  hash = MixHash(hash, std::bit_cast<uint32_t>(options.line_height));
  hash = MixHash(hash, std::bit_cast<uint32_t>(options.letter_spacing));
  hash = MixHash(hash, std::bit_cast<uint32_t>(options.max_width));
  hash = MixHash(hash, std::bit_cast<uint32_t>(options.pixel_scale));
  hash = MixHash(hash, static_cast<uint64_t>(options.wrap) |
                           (static_cast<uint64_t>(options.ellipsis ? 1 : 0) << 32));
  return hash;
}

const GlyphBitmap* FindGlyphEntry(const SoftwareTextCache& cache, const GlyphCacheKey& key) {
  if (cache.glyphs.size() <= kGlyphLinearLimit) {
    for (const GlyphCacheEntry& entry : cache.glyphs) {
      if (SameGlyphKey(entry.key, key)) {
        return entry.bitmap.get();
      }
    }
    return nullptr;
  }
  if (cache.glyph_slots.empty()) {
    return nullptr;
  }
  const size_t mask = cache.glyph_slots.size() - 1;
  size_t slot = SlotIndex(GlyphKeyHash(key), mask);
  while (true) {
    const uint32_t value = cache.glyph_slots[slot];
    if (value == 0) {
      return nullptr;
    }
    const GlyphCacheEntry& entry = cache.glyphs[value - 1];
    if (SameGlyphKey(entry.key, key)) {
      return entry.bitmap.get();
    }
    slot = (slot + 1) & mask;
  }
}

void RehashGlyphs(SoftwareTextCache& cache) {
  size_t capacity = 64;
  while (capacity < cache.glyphs.size() * 2 + 1) {
    capacity <<= 1;
  }
  cache.glyph_slots.assign(capacity, 0);
  const size_t mask = capacity - 1;
  for (size_t index = 0; index < cache.glyphs.size(); ++index) {
    size_t slot = SlotIndex(GlyphKeyHash(cache.glyphs[index].key), mask);
    while (cache.glyph_slots[slot] != 0) {
      slot = (slot + 1) & mask;
    }
    cache.glyph_slots[slot] = static_cast<uint32_t>(index + 1);
  }
}

void InsertGlyphEntry(SoftwareTextCache& cache, GlyphCacheEntry entry) {
  const size_t previous_size = cache.glyphs.size();
  cache.glyphs.push_back(std::move(entry));
  if (cache.glyphs.size() <= kGlyphLinearLimit) {
    return;
  }
  if (cache.glyph_slots.empty() || (previous_size + 1) * 2 > cache.glyph_slots.size()) {
    RehashGlyphs(cache);
    return;
  }
  const size_t mask = cache.glyph_slots.size() - 1;
  size_t slot = SlotIndex(GlyphKeyHash(cache.glyphs.back().key), mask);
  while (cache.glyph_slots[slot] != 0) {
    slot = (slot + 1) & mask;
  }
  cache.glyph_slots[slot] = static_cast<uint32_t>(cache.glyphs.size());
}

const LayoutCacheEntry* FindLayoutEntry(const SoftwareTextCache& cache, const Font* font,
                                        std::string_view utf8, const TextLayoutOptions& options) {
  if (cache.layouts.size() <= kLayoutLinearLimit) {
    for (const LayoutCacheEntry& entry : cache.layouts) {
      if (LayoutKeyMatches(entry.key, font, utf8, options)) {
        return &entry;
      }
    }
    return nullptr;
  }
  if (cache.layout_slots.empty()) {
    return nullptr;
  }
  const size_t mask = cache.layout_slots.size() - 1;
  size_t slot = SlotIndex(LayoutQueryHash(font, utf8, options), mask);
  while (true) {
    const uint32_t value = cache.layout_slots[slot];
    if (value == 0) {
      return nullptr;
    }
    const LayoutCacheEntry& entry = cache.layouts[value - 1];
    if (LayoutKeyMatches(entry.key, font, utf8, options)) {
      return &entry;
    }
    slot = (slot + 1) & mask;
  }
}

void RehashLayouts(SoftwareTextCache& cache) {
  size_t capacity = 16;
  while (capacity < cache.layouts.size() * 2 + 1) {
    capacity <<= 1;
  }
  cache.layout_slots.assign(capacity, 0);
  const size_t mask = capacity - 1;
  for (size_t index = 0; index < cache.layouts.size(); ++index) {
    size_t slot = SlotIndex(LayoutKeyHash(cache.layouts[index].key), mask);
    while (cache.layout_slots[slot] != 0) {
      slot = (slot + 1) & mask;
    }
    cache.layout_slots[slot] = static_cast<uint32_t>(index + 1);
  }
}

void InsertLayoutEntry(SoftwareTextCache& cache, LayoutCacheEntry entry) {
  const size_t previous_size = cache.layouts.size();
  cache.layouts.push_back(std::move(entry));
  if (cache.layouts.size() <= kLayoutLinearLimit) {
    return;
  }
  if (cache.layout_slots.empty() || (previous_size + 1) * 2 > cache.layout_slots.size()) {
    RehashLayouts(cache);
    return;
  }
  const size_t mask = cache.layout_slots.size() - 1;
  size_t slot = SlotIndex(LayoutKeyHash(cache.layouts.back().key), mask);
  while (cache.layout_slots[slot] != 0) {
    slot = (slot + 1) & mask;
  }
  cache.layout_slots[slot] = static_cast<uint32_t>(cache.layouts.size());
}

std::shared_ptr<const GlyphBitmap> CreateGlyphBitmap(const Font& font, const TextGlyph& item,
                                                     float physical_size, float shift_x,
                                                     bool contrast) {
  return item.by_codepoint
             ? font.RasterizeShared(item.glyph, physical_size, shift_x, 0.0f,
                                    GlyphRasterMode::kGrayscale, contrast)
             : font.RasterizeGlyphOnFaceShared(item.face, item.glyph, physical_size, shift_x, 0.0f,
                                               GlyphRasterMode::kGrayscale, contrast);
}

std::shared_ptr<const TextLayout> PrewarmLayout(SoftwareTextCache& cache, const Font& font,
                                                std::string_view utf8,
                                                const TextLayoutOptions& options) {
  if (const LayoutCacheEntry* found = FindLayoutEntry(cache, &font, utf8, options)) {
    return found->layout;
  }
  std::shared_ptr<const TextLayout> layout = font.LayoutTextShared(utf8, options);
  if (layout == nullptr) {
    return nullptr;
  }
  if (cache.layouts.size() < kMaxFrameLayoutEntries) {
    const std::shared_ptr<const TextLayout> stored = layout;
    InsertLayoutEntry(cache, LayoutCacheEntry{MakeLayoutKey(&font, utf8, options), layout});
    return stored;
  }
  return layout;
}

void PrewarmGlyph(SoftwareTextCache& cache, const Font& font, const TextGlyph& item,
                  float physical_size, float shift_x, bool contrast) {
  const GlyphCacheKey key = MakeGlyphKey(&font, item, physical_size, shift_x, contrast);
  if (FindGlyphEntry(cache, key) != nullptr) {
    return;
  }
  if (cache.glyphs.size() >= kMaxFrameGlyphEntries) {
    return;
  }
  std::shared_ptr<const GlyphBitmap> bitmap =
      item.by_codepoint
          ? font.RasterizeShared(item.glyph, physical_size, shift_x, 0.0f,
                                 GlyphRasterMode::kGrayscale, contrast)
          : font.RasterizeGlyphOnFaceShared(item.face, item.glyph, physical_size, shift_x, 0.0f,
                                            GlyphRasterMode::kGrayscale, contrast);
  if (bitmap == nullptr) {
    return;
  }
  InsertGlyphEntry(cache, GlyphCacheEntry{key, std::move(bitmap)});
}

}  // namespace

// Workers rendering separate tiles would otherwise contend on the font-wide
// layout and glyph mutexes for every glyph. The render thread prewarms one
// immutable per-frame table; workers read it lock-free and fall back to the
// font API on a miss while the bound worker scratch keeps the result alive.
const GlyphBitmap* FetchGlyphBitmap(const Font& font, const TextGlyph& item, float physical_size,
                                    float shift_x, bool contrast) {
  const GlyphCacheKey key = MakeGlyphKey(&font, item, physical_size, shift_x, contrast);
  if (g_frame_text_cache != nullptr) {
    if (const GlyphBitmap* found = FindGlyphEntry(*g_frame_text_cache, key)) {
      return found;
    }
  }
  std::shared_ptr<const GlyphBitmap> bitmap =
      CreateGlyphBitmap(font, item, physical_size, shift_x, contrast);
  if (bitmap == nullptr) {
    return nullptr;
  }
  SoftwareScratch* scratch = CurrentSoftwareScratch();
  if (scratch == nullptr) {
    return bitmap.get();
  }
  if (scratch->glyph_keepalive.size() >= kMaxFrameGlyphEntries) {
    scratch->glyph_keepalive.clear();
  }
  scratch->glyph_keepalive.push_back(std::move(bitmap));
  return scratch->glyph_keepalive.back().get();
}

const TextLayout* FetchTextLayout(const Font& font, std::string_view utf8,
                                  const TextLayoutOptions& options) {
  if (g_frame_text_cache != nullptr) {
    if (const LayoutCacheEntry* found =
            FindLayoutEntry(*g_frame_text_cache, &font, utf8, options)) {
      return found->layout.get();
    }
  }
  std::shared_ptr<const TextLayout> layout = font.LayoutTextShared(utf8, options);
  if (layout == nullptr) {
    return nullptr;
  }
  SoftwareScratch* scratch = CurrentSoftwareScratch();
  if (scratch == nullptr) {
    return layout.get();
  }
  if (scratch->layout_keepalive.size() >= kMaxFrameLayoutEntries * 4) {
    scratch->layout_keepalive.clear();
  }
  scratch->layout_keepalive.push_back(std::move(layout));
  return scratch->layout_keepalive.back().get();
}

GlyphPlacement ComputeGlyphPlacement(const PaintText& text, const Affine2D& transform,
                                     bool axis_aligned_text, float pixel_scale, bool subpixel,
                                     float pen_x, float baseline, const TextGlyph& item) {
  GlyphPlacement placement;
  if (axis_aligned_text) {
    const float pen_device = pen_x * pixel_scale + transform.m[4];
    const float baseline_device = baseline * pixel_scale + transform.m[5];
    const float pen_origin = text.snap_origin
                                 ? std::floor(pen_device + 0.5f)
                                 : (subpixel ? pen_device : std::floor(pen_device + 0.5f));
    const float baseline_origin = std::floor(baseline_device + 0.5f);
    const float origin_x = pen_origin + item.x_offset * pixel_scale;
    const float origin_y = baseline_origin - item.y_offset * pixel_scale;
    if (text.snap_origin) {
      placement.raster_origin_x = std::floor(origin_x + 0.5f);
    } else if (subpixel) {
      placement.raster_origin_x = std::floor(origin_x);
      const float fraction = origin_x - placement.raster_origin_x;
      const int phase = std::clamp(static_cast<int>(std::floor(fraction * 4.0f + 0.5f)), 0, 3);
      placement.shift_x = static_cast<float>(phase) * 0.25f;
    } else {
      placement.raster_origin_x = std::floor(origin_x + 0.5f);
    }
    placement.raster_origin_y = std::floor(origin_y + 0.5f);
    placement.placement_x = (placement.raster_origin_x - transform.m[4]) / pixel_scale;
    placement.placement_y = (placement.raster_origin_y - transform.m[5]) / pixel_scale;
  } else {
    const float pen_origin =
        subpixel ? pen_x * pixel_scale : std::floor(pen_x * pixel_scale + 0.5f);
    const float baseline_origin = std::floor(baseline * pixel_scale + 0.5f);
    const float origin_x = pen_origin + item.x_offset * pixel_scale;
    const float origin_y = baseline_origin - item.y_offset * pixel_scale;
    placement.raster_origin_x = subpixel ? std::floor(origin_x) : origin_x;
    placement.raster_origin_y = subpixel ? std::floor(origin_y + 0.5f) : origin_y;
    if (subpixel) {
      const float fraction = origin_x - placement.raster_origin_x;
      const int phase = std::clamp(static_cast<int>(std::floor(fraction * 4.0f + 0.5f)), 0, 3);
      placement.shift_x = static_cast<float>(phase) * 0.25f;
    }
    placement.placement_x = placement.raster_origin_x / pixel_scale;
    placement.placement_y = placement.raster_origin_y / pixel_scale;
  }
  return placement;
}

void SetSoftwareTextCache(const SoftwareTextCache* cache) { g_frame_text_cache = cache; }

SoftwareTextCachePtr BuildSoftwareTextCache(wy_context* ctx, const FrameSnapshot& frame,
                                            uint32_t width, uint32_t height, int margin) {
  if (ctx == nullptr || width == 0 || height == 0) {
    return nullptr;
  }
  const float margin_value = static_cast<float>(margin);
  const wy_rect visible{-margin_value, -margin_value,
                        static_cast<float>(width) + margin_value * 2.0f,
                        static_cast<float>(height) + margin_value * 2.0f};
  bool has_visible_text = false;
  for (const PaintCommand& command : frame.commands) {
    if (command.kind != PaintCommandKind::kText || command.text.text.empty()) {
      continue;
    }
    Bounds bounds;
    if (!ComputeCommandBounds(command, &bounds) || BoundsIntersect(bounds, visible)) {
      has_visible_text = true;
      break;
    }
  }
  if (!has_visible_text) {
    return nullptr;
  }
  SoftwareTextCachePtr cache(new SoftwareTextCache());
  cache->layouts.reserve(8);
  cache->glyphs.reserve(64);
  for (const PaintCommand& command : frame.commands) {
    if (command.kind != PaintCommandKind::kText || command.text.text.empty()) {
      continue;
    }
    Bounds bounds;
    if (ComputeCommandBounds(command, &bounds) && !BoundsIntersect(bounds, visible)) {
      continue;
    }
    const PaintText& text = command.text;
    const Font* selected = ResolveContextFont(ctx, text.style.font);
    if (selected == nullptr || !selected->valid()) {
      continue;
    }
    const Font& font = *selected;
    const Affine2D& transform = text.state.transform;
    Affine2D inverse;
    if (!AffineInvert(transform, &inverse)) {
      continue;
    }
    const float transform_det =
        std::fabs(transform.m[0] * transform.m[3] - transform.m[1] * transform.m[2]);
    const bool axis_aligned_text =
        std::fabs(transform.m[1]) <= 1.0e-6f && std::fabs(transform.m[2]) <= 1.0e-6f &&
        transform.m[0] > 1.0e-6f && std::fabs(transform.m[0] - transform.m[3]) <= 1.0e-6f;
    const float pixel_scale =
        axis_aligned_text ? transform.m[0] : std::max(0.01f, std::sqrt(transform_det));
    const float line_height =
        text.style.line_height > 0.0f ? text.style.line_height : text.style.size * 1.2f;
    const float physical_size = text.style.size * pixel_scale;
    TextLayoutOptions options;
    options.size = text.style.size;
    options.line_height = line_height;
    options.letter_spacing = text.style.letter_spacing;
    options.max_width = text.wrap_width;
    options.pixel_scale = pixel_scale;
    options.wrap = text.wrap_width > 0.0f ? text.style.wrap : 0;
    options.ellipsis = text.style.wrap == 0 && text.wrap_width > 0.0f;
    const std::shared_ptr<const TextLayout> layout =
        PrewarmLayout(*cache, font, text.text, options);
    if (layout == nullptr) {
      continue;
    }
    const bool subpixel = pixel_scale > 1.0001f;
    const bool contrast = physical_size < 48.0f;
    float baseline = text.position.y;
    for (const TextLine& line : layout->lines) {
      float pen_x = text.position.x;
      if (text.box_width > 0.0f && text.style.align == 1) {
        pen_x += (text.box_width - line.align_width) * 0.5f;
      } else if (text.box_width > 0.0f && text.style.align == 2) {
        pen_x += text.box_width - line.align_width;
      }
      for (const TextGlyph& item : line.glyphs) {
        const GlyphPlacement placement = ComputeGlyphPlacement(
            text, transform, axis_aligned_text, pixel_scale, subpixel, pen_x, baseline, item);
        PrewarmGlyph(*cache, font, item, physical_size, placement.shift_x, contrast);
        pen_x += item.x_advance + text.style.letter_spacing;
      }
      baseline += line_height;
    }
  }
  if (cache->layouts.empty() && cache->glyphs.empty()) {
    return nullptr;
  }
  return cache;
}

}  // namespace wenyi::software
