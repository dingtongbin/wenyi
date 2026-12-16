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
};

void SoftwareTextCacheDeleter::operator()(SoftwareTextCache* cache) const { delete cache; }

namespace {

constexpr size_t kMaxFrameGlyphEntries = 8192;
constexpr size_t kMaxFrameLayoutEntries = 128;

// Trivial pointer-only thread-local state; no nontrivial destructor is
// registered on pooled worker threads. Fallback shared_ptr entries are kept
// alive by the scratch bound to the current render worker.
thread_local const SoftwareTextCache* g_frame_text_cache = nullptr;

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

const GlyphBitmap* FindGlyphEntry(const std::vector<GlyphCacheEntry>& entries,
                                  const GlyphCacheKey& key) {
  for (const GlyphCacheEntry& entry : entries) {
    if (SameGlyphKey(entry.key, key)) {
      return entry.bitmap.get();
    }
  }
  return nullptr;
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
  for (const LayoutCacheEntry& entry : cache.layouts) {
    if (LayoutKeyMatches(entry.key, &font, utf8, options)) {
      return entry.layout;
    }
  }
  std::shared_ptr<const TextLayout> layout = font.LayoutTextShared(utf8, options);
  if (layout == nullptr) {
    return nullptr;
  }
  if (cache.layouts.size() < kMaxFrameLayoutEntries) {
    cache.layouts.push_back(
        LayoutCacheEntry{MakeLayoutKey(&font, utf8, options), std::move(layout)});
    return cache.layouts.back().layout;
  }
  return layout;
}

void PrewarmGlyph(SoftwareTextCache& cache, const Font& font, const TextGlyph& item,
                  float physical_size, float shift_x, bool contrast) {
  const GlyphCacheKey key = MakeGlyphKey(&font, item, physical_size, shift_x, contrast);
  if (FindGlyphEntry(cache.glyphs, key) != nullptr) {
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
  cache.glyphs.push_back(GlyphCacheEntry{key, std::move(bitmap)});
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
    if (const GlyphBitmap* found = FindGlyphEntry(g_frame_text_cache->glyphs, key)) {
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
    for (const LayoutCacheEntry& entry : g_frame_text_cache->layouts) {
      if (LayoutKeyMatches(entry.key, &font, utf8, options)) {
        return entry.layout.get();
      }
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
