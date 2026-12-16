// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "text/font.h"

namespace wenyi::software {
namespace {

bool ComputeTextInkBounds(wy_context* ctx, const PaintText& text, Bounds* out) {
  if (text.text.empty()) {
    return false;
  }
  const Font* selected = ResolveContextFont(ctx, text.style.font);
  if (selected == nullptr || !selected->valid()) {
    return false;
  }
  const Font& font = *selected;
  const Affine2D& transform = text.state.transform;
  Affine2D inverse;
  if (!AffineInvert(transform, &inverse)) {
    return false;
  }
  const float transform_det =
      std::fabs(transform.m[0] * transform.m[3] - transform.m[1] * transform.m[2]);
  const bool axis_aligned_text = std::fabs(transform.m[1]) <= 1.0e-6f &&
                                 std::fabs(transform.m[2]) <= 1.0e-6f && transform.m[0] > 1.0e-6f &&
                                 std::fabs(transform.m[0] - transform.m[3]) <= 1.0e-6f;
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
  const TextLayout* layout = FetchTextLayout(font, text.text, options);
  if (layout == nullptr) {
    return false;
  }
  const bool subpixel = pixel_scale > 1.0001f;
  const bool contrast = physical_size < 48.0f;
  bool has_bounds = false;
  Bounds bounds;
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
      const GlyphBitmap* glyph =
          FetchGlyphBitmap(font, item, physical_size, placement.shift_x, contrast);
      if (glyph == nullptr || glyph->width == 0 || glyph->height == 0) {
        pen_x += item.x_advance + text.style.letter_spacing;
        continue;
      }
      if (axis_aligned_text && glyph->channels == 1) {
        const float left = static_cast<float>(
            static_cast<int>(std::lround(placement.raster_origin_x)) + glyph->x_offset);
        const float top = static_cast<float>(
            static_cast<int>(std::lround(placement.raster_origin_y)) + glyph->y_offset);
        Include(&bounds, left, top);
        Include(&bounds, left + static_cast<float>(glyph->width),
                top + static_cast<float>(glyph->height));
      } else {
        const float left =
            placement.placement_x + static_cast<float>(glyph->x_offset) / pixel_scale;
        const float top = placement.placement_y + static_cast<float>(glyph->y_offset) / pixel_scale;
        const float right = left + static_cast<float>(glyph->width) / pixel_scale;
        const float bottom = top + static_cast<float>(glyph->height) / pixel_scale;
        const float corners[4][2] = {{left, top}, {right, top}, {left, bottom}, {right, bottom}};
        for (const auto& corner : corners) {
          float tx = 0.0f;
          float ty = 0.0f;
          AffineApply(transform, corner[0], corner[1], &tx, &ty);
          Include(&bounds, tx, ty);
        }
      }
      has_bounds = true;
      pen_x += item.x_advance + text.style.letter_spacing;
    }
    baseline += line_height;
  }
  if (!has_bounds) {
    return false;
  }
  *out = bounds;
  return true;
}

}  // namespace

void DrawText(wy_context* ctx, Surface& surface, const PaintText& text,
              const std::vector<Clip>& clips) {
  const bool has_shadow = text.state.shadow_color.a != 0;
  if (text.state.blur <= 0.0f && !has_shadow) {
    DrawTextDirect(ctx, surface, text, clips);
    return;
  }
  const Affine2D& transform = text.state.transform;
  const bool pixel_aligned = transform.m[1] == 0.0f && transform.m[2] == 0.0f &&
                             transform.m[0] == 1.0f && transform.m[3] == 1.0f;
  int x0 = 0;
  int y0 = 0;
  int x1 = surface.width;
  int y1 = surface.height;
  if (pixel_aligned) {
    Bounds ink;
    if (!ComputeTextInkBounds(ctx, text, &ink)) {
      return;
    }
    const float padding =
        std::ceil(std::max(text.state.blur, text.state.shadow_blur)) +
        std::max(std::fabs(text.state.shadow_offset_x), std::fabs(text.state.shadow_offset_y)) +
        2.0f;
    x0 = std::max(0, static_cast<int>(std::floor(ink.min_x - padding)));
    y0 = std::max(0, static_cast<int>(std::floor(ink.min_y - padding)));
    x1 = std::min(surface.width, static_cast<int>(std::ceil(ink.max_x + padding)));
    y1 = std::min(surface.height, static_cast<int>(std::ceil(ink.max_y + padding)));
    if (x1 <= x0 || y1 <= y0) {
      return;
    }
  }
  Image layer;
  layer.width = static_cast<uint32_t>(x1 - x0);
  layer.height = static_cast<uint32_t>(y1 - y0);
  layer.stride = layer.width * 4;
  layer.rgba.assign(static_cast<size_t>(layer.stride) * layer.height, 0);
  Surface layer_surface{layer.rgba.data(), static_cast<int>(layer.width),
                        static_cast<int>(layer.height), static_cast<int>(layer.stride)};
  PaintText clean = text;
  clean.state.opacity = 1.0f;
  clean.state.blend = WY_BLEND_SRC_OVER;
  clean.state.blur = 0.0f;
  clean.state.shadow_color.a = 0;
  clean.state.transform = AffineMultiply(
      AffineTranslate(-static_cast<float>(x0), -static_cast<float>(y0)), text.state.transform);
  DrawTextDirect(ctx, layer_surface, clean, {});
  if (has_shadow) {
    Image shadow = layer;
    for (size_t index = 0; index + 3 < shadow.rgba.size(); index += 4) {
      shadow.rgba[index] = text.state.shadow_color.r;
      shadow.rgba[index + 1] = text.state.shadow_color.g;
      shadow.rgba[index + 2] = text.state.shadow_color.b;
      shadow.rgba[index + 3] = static_cast<uint8_t>(static_cast<uint32_t>(shadow.rgba[index + 3]) *
                                                    text.state.shadow_color.a / 255u);
    }
    BlurImage(&shadow, text.state.shadow_blur);
    CompositeImage(surface, shadow, x0 + static_cast<int>(std::lround(text.state.shadow_offset_x)),
                   y0 + static_cast<int>(std::lround(text.state.shadow_offset_y)),
                   text.state.opacity, text.state.blend, clips);
  }
  BlurImage(&layer, text.state.blur);
  CompositeImage(surface, layer, x0, y0, text.state.opacity, text.state.blend, clips);
}

}  // namespace wenyi::software
