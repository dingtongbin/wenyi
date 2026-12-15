// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "text/font.h"

namespace wenyi::software {
namespace {

const std::array<float, 256>& ByteToFloatTable() {
  static const std::array<float, 256> table = [] {
    std::array<float, 256> values{};
    for (int index = 0; index < 256; ++index) {
      values[static_cast<size_t>(index)] = static_cast<float>(index) / 255.0f;
    }
    return values;
  }();
  return table;
}

}  // namespace

void DrawCpuImage(Surface& surface, const Image& image, wy_rect dst, const PaintState& state,
                  const std::vector<Clip>& clips) {
  if (dst.w <= 0.0f || dst.h <= 0.0f) {
    return;
  }
  Affine2D inverse;
  if (!AffineInvert(state.transform, &inverse)) {
    return;
  }
  Bounds local{dst.x, dst.y, dst.x + dst.w, dst.y + dst.h};
  Bounds world;
  TransformBounds(state.transform, local, &world);
  const int x0 = std::max(0, static_cast<int>(std::floor(world.min_x)));
  const int y0 = std::max(0, static_cast<int>(std::floor(world.min_y)));
  const int x1 = std::min(surface.width, static_cast<int>(std::ceil(world.max_x)));
  const int y1 = std::min(surface.height, static_cast<int>(std::ceil(world.max_y)));
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) {
      const float sample_x = static_cast<float>(x) + 0.5f;
      const float sample_y = static_cast<float>(y) + 0.5f;
      if (!InsideClips(clips, sample_x, sample_y)) {
        continue;
      }
      float lx = 0.0f;
      float ly = 0.0f;
      AffineApply(inverse, sample_x, sample_y, &lx, &ly);
      if (lx < dst.x || lx >= dst.x + dst.w || ly < dst.y || ly >= dst.y + dst.h) {
        continue;
      }
      const int sx =
          std::clamp(static_cast<int>((lx - dst.x) / dst.w * static_cast<float>(image.width)), 0,
                     static_cast<int>(image.width) - 1);
      const int sy =
          std::clamp(static_cast<int>((ly - dst.y) / dst.h * static_cast<float>(image.height)), 0,
                     static_cast<int>(image.height) - 1);
      const uint8_t* pixel = image.rgba.data() + static_cast<size_t>(sy) * image.stride + sx * 4;
      const Color color{pixel[0] / 255.0f, pixel[1] / 255.0f, pixel[2] / 255.0f, pixel[3] / 255.0f};
      BlendPixel(surface, x, y, color, state.opacity, state.blend);
    }
  }
}

void DrawTextDirect(wy_context* ctx, Surface& surface, const PaintText& text,
                    const std::vector<Clip>& clips) {
  if (text.text.empty()) {
    return;
  }
  const Font* selected = ResolveContextFont(ctx, text.style.font);
  const Font& font = *selected;
  if (!font.valid()) {
    return;
  }
  Affine2D inverse;
  if (!AffineInvert(text.state.transform, &inverse)) {
    return;
  }
  const Affine2D& transform = text.state.transform;
  const float transform_det =
      std::fabs(transform.m[0] * transform.m[3] - transform.m[1] * transform.m[2]);
  // Axis-aligned uniform text is placed in physical pixels so layout and scroll
  // offsets cannot leave a rasterized glyph between target pixels. Rotated and
  // anisotropic text keeps the inverse-transform sampling path.
  const bool axis_aligned_text = std::fabs(transform.m[1]) <= 1.0e-6f &&
                                 std::fabs(transform.m[2]) <= 1.0e-6f && transform.m[0] > 1.0e-6f &&
                                 std::fabs(transform.m[0] - transform.m[3]) <= 1.0e-6f;
  const float pixel_scale =
      axis_aligned_text ? transform.m[0] : std::max(0.01f, std::sqrt(transform_det));
  const float line_height =
      text.style.line_height > 0.0f ? text.style.line_height : text.style.size * 1.2f;
  const float physical_size = text.style.size * pixel_scale;
  const Color color = FromWyColor(text.style.color);
  // Axis-aligned 8-bit glyph blits evaluate the same source-over blend for
  // every pixel; precompute the per-coverage terms once per draw command so
  // the inner loop avoids repeated coverage divisions and color scalings.
  std::array<float, 256> source_alpha{};
  std::array<float, 256> inverse_alpha{};
  std::array<float, 256> scale_r{};
  std::array<float, 256> scale_g{};
  std::array<float, 256> scale_b{};
  for (int value = 0; value < 256; ++value) {
    const float coverage_alpha = static_cast<float>(value) / 255.0f;
    const float alpha = Clamp01((color.a * coverage_alpha) * text.state.opacity);
    source_alpha[static_cast<size_t>(value)] = alpha;
    inverse_alpha[static_cast<size_t>(value)] = 1.0f - alpha;
    scale_r[static_cast<size_t>(value)] = color.r * alpha;
    scale_g[static_cast<size_t>(value)] = color.g * alpha;
    scale_b[static_cast<size_t>(value)] = color.b * alpha;
  }
  const auto& byte_to_float = ByteToFloatTable();

  auto draw_glyph = [&](const GlyphBitmap& glyph, float left, float top, int device_left,
                        int device_top) {
    if (glyph.width == 0 || glyph.height == 0) {
      return;
    }
    if (axis_aligned_text && glyph.channels == 1) {
      // Axis-aligned text snaps each glyph to physical pixels and maps one
      // glyph texel to one target pixel; blit directly instead of running the
      // inverse-transform bilinear sampler for every pixel and channel.
      const int x0 = std::max(0, device_left);
      const int y0 = std::max(0, device_top);
      const int x1 = std::min(surface.width, device_left + glyph.width);
      const int y1 = std::min(surface.height, device_top + glyph.height);
      const bool src_over = text.state.blend == WY_BLEND_SRC_OVER && surface.overdraw == nullptr;
      const float opacity = text.state.opacity;
      const uint32_t packed =
          static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(color.r) * 255.0f)) |
          (static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(color.g) * 255.0f)) << 8) |
          (static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(color.b) * 255.0f)) << 16) |
          (255u << 24);
      for (int y = y0; y < y1; ++y) {
        const uint8_t* row =
            glyph.pixels.data() + static_cast<size_t>(y - device_top) * glyph.width;
        uint8_t* pixel_row = surface.pixels + static_cast<size_t>(y) * surface.stride;
        for (int x = x0; x < x1; ++x) {
          const uint8_t coverage = row[x - device_left];
          if (coverage == 0) {
            continue;
          }
          if (!clips.empty() &&
              !InsideClips(clips, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f)) {
            continue;
          }
          if (!src_over) {
            BlendCoverage(surface, x, y, color, static_cast<float>(coverage) / 255.0f, opacity,
                          text.state.blend);
            continue;
          }
          const size_t coverage_index = coverage;
          const float alpha = source_alpha[coverage_index];
          if (alpha <= 0.0f) {
            continue;
          }
          uint8_t* pixel = pixel_row + static_cast<size_t>(x) * 4;
          if (alpha >= 1.0f) {
            std::memcpy(pixel, &packed, sizeof(packed));
            continue;
          }
          if (pixel[3] == 255) {
            const float inv_alpha = inverse_alpha[coverage_index];
            pixel[0] = static_cast<uint8_t>(
                Clamp01(scale_r[coverage_index] + byte_to_float[pixel[0]] * inv_alpha) * 255.0f);
            pixel[1] = static_cast<uint8_t>(
                Clamp01(scale_g[coverage_index] + byte_to_float[pixel[1]] * inv_alpha) * 255.0f);
            pixel[2] = static_cast<uint8_t>(
                Clamp01(scale_b[coverage_index] + byte_to_float[pixel[2]] * inv_alpha) * 255.0f);
            continue;
          }
          BlendCoverage(surface, x, y, color, static_cast<float>(coverage) / 255.0f, opacity,
                        text.state.blend);
        }
      }
      return;
    }
    const float right = left + static_cast<float>(glyph.width) / pixel_scale;
    const float bottom = top + static_cast<float>(glyph.height) / pixel_scale;
    const float corners[4][2] = {{left, top}, {right, top}, {left, bottom}, {right, bottom}};
    Bounds world;
    for (const auto& corner : corners) {
      float tx = 0.0f;
      float ty = 0.0f;
      AffineApply(text.state.transform, corner[0], corner[1], &tx, &ty);
      Include(&world, tx, ty);
    }
    const int x0 = std::max(0, static_cast<int>(std::floor(world.min_x)));
    const int y0 = std::max(0, static_cast<int>(std::floor(world.min_y)));
    const int x1 = std::min(surface.width, static_cast<int>(std::ceil(world.max_x)));
    const int y1 = std::min(surface.height, static_cast<int>(std::ceil(world.max_y)));
    for (int y = y0; y < y1; ++y) {
      for (int x = x0; x < x1; ++x) {
        const float sample_x = static_cast<float>(x) + 0.5f;
        const float sample_y = static_cast<float>(y) + 0.5f;
        if (!InsideClips(clips, sample_x, sample_y)) {
          continue;
        }
        float lx = 0.0f;
        float ly = 0.0f;
        AffineApply(inverse, sample_x, sample_y, &lx, &ly);
        if (lx < left || lx >= right || ly < top || ly >= bottom) {
          continue;
        }
        // Glyph bitmap samples live at pixel centers; subtract half a source pixel so an
        // integer-positioned glyph is sampled at its centers instead of halfway between them.
        const float glyph_x = (lx - left) * pixel_scale - 0.5f;
        const float glyph_y = (ly - top) * pixel_scale - 0.5f;
        float coverage[3] = {0.0f, 0.0f, 0.0f};
        const int channels = std::max(1, glyph.channels);
        if (text.state.antialias) {
          // Clamp the continuous texel coordinate before splitting it into an
          // index and a fraction. A tiny negative edge coordinate would
          // otherwise floor to -1, clamp to texel 0, and leave tx near 1,
          // sampling the second texel at the left/top edge.
          const float sample_gx = std::clamp(glyph_x, 0.0f, static_cast<float>(glyph.width - 1));
          const float sample_gy = std::clamp(glyph_y, 0.0f, static_cast<float>(glyph.height - 1));
          const int gx0 = static_cast<int>(std::floor(sample_gx));
          const int gy0 = static_cast<int>(std::floor(sample_gy));
          const int gx1 = std::min(gx0 + 1, glyph.width - 1);
          const int gy1 = std::min(gy0 + 1, glyph.height - 1);
          const float tx = sample_gx - std::floor(sample_gx);
          const float ty = sample_gy - std::floor(sample_gy);
          auto sample_glyph = [&](int gx, int gy, int channel) {
            const size_t offset = (static_cast<size_t>(gy) * glyph.width + gx) * channels + channel;
            return glyph.pixels[offset] / 255.0f;
          };
          for (int channel = 0; channel < 3; ++channel) {
            const int source_channel = channels == 3 ? channel : 0;
            const float top_alpha = sample_glyph(gx0, gy0, source_channel) * (1.0f - tx) +
                                    sample_glyph(gx1, gy0, source_channel) * tx;
            const float bottom_alpha = sample_glyph(gx0, gy1, source_channel) * (1.0f - tx) +
                                       sample_glyph(gx1, gy1, source_channel) * tx;
            coverage[channel] = top_alpha * (1.0f - ty) + bottom_alpha * ty;
          }
        } else {
          const int gx = std::clamp(static_cast<int>(glyph_x), 0, glyph.width - 1);
          const int gy = std::clamp(static_cast<int>(glyph_y), 0, glyph.height - 1);
          for (int channel = 0; channel < 3; ++channel) {
            const int source_channel = channels == 3 ? channel : 0;
            const size_t offset =
                (static_cast<size_t>(gy) * glyph.width + gx) * channels + source_channel;
            coverage[channel] = glyph.pixels[offset] / 255.0f;
          }
        }
        const float alpha = (coverage[0] + coverage[1] + coverage[2]) / 3.0f;
        if (alpha <= 0.0f) {
          continue;
        }
        if (channels == 3) {
          BlendCoverageRgb(surface, x, y, color, coverage[0], coverage[1], coverage[2],
                           text.state.opacity, text.state.blend);
        } else {
          BlendCoverage(surface, x, y, color, alpha, text.state.opacity, text.state.blend);
        }
      }
    }
  };

  TextLayoutOptions options;
  options.size = text.style.size;
  options.line_height = line_height;
  options.letter_spacing = text.style.letter_spacing;
  options.max_width = text.wrap_width;
  options.pixel_scale = pixel_scale;
  options.wrap = text.wrap_width > 0.0f ? text.style.wrap : 0;
  options.ellipsis = text.style.wrap == 0 && text.wrap_width > 0.0f;
  const std::shared_ptr<const TextLayout> layout = font.LayoutTextShared(text.text, options);
  if (layout == nullptr) {
    return;
  }

  float baseline = text.position.y;
  for (const TextLine& line : layout->lines) {
    float pen_x = text.position.x;
    if (text.box_width > 0.0f && text.style.align == 1) {
      pen_x += (text.box_width - line.width) * 0.5f;
    } else if (text.box_width > 0.0f && text.style.align == 2) {
      pen_x += text.box_width - line.width;
    }
    for (const TextGlyph& item : line.glyphs) {
      const bool subpixel = pixel_scale > 1.0001f;
      float raster_origin_x = 0.0f;
      float raster_origin_y = 0.0f;
      float shift_x = 0.0f;
      float placement_x = 0.0f;
      float placement_y = 0.0f;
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
          raster_origin_x = std::floor(origin_x + 0.5f);
        } else if (subpixel) {
          raster_origin_x = std::floor(origin_x);
          const float fraction = origin_x - raster_origin_x;
          const int phase = std::clamp(static_cast<int>(std::floor(fraction * 4.0f + 0.5f)), 0, 3);
          shift_x = static_cast<float>(phase) * 0.25f;
        } else {
          raster_origin_x = std::floor(origin_x + 0.5f);
        }
        raster_origin_y = std::floor(origin_y + 0.5f);
        placement_x = (raster_origin_x - transform.m[4]) / pixel_scale;
        placement_y = (raster_origin_y - transform.m[5]) / pixel_scale;
      } else {
        const float pen_origin =
            subpixel ? pen_x * pixel_scale : std::floor(pen_x * pixel_scale + 0.5f);
        const float baseline_origin = std::floor(baseline * pixel_scale + 0.5f);
        const float origin_x = pen_origin + item.x_offset * pixel_scale;
        const float origin_y = baseline_origin - item.y_offset * pixel_scale;
        raster_origin_x = subpixel ? std::floor(origin_x) : origin_x;
        raster_origin_y = subpixel ? std::floor(origin_y + 0.5f) : origin_y;
        if (subpixel) {
          const float fraction = origin_x - raster_origin_x;
          const int phase = std::clamp(static_cast<int>(std::floor(fraction * 4.0f + 0.5f)), 0, 3);
          shift_x = static_cast<float>(phase) * 0.25f;
        }
        placement_x = raster_origin_x / pixel_scale;
        placement_y = raster_origin_y / pixel_scale;
      }
      const bool contrast = physical_size < 48.0f;
      const std::shared_ptr<const GlyphBitmap> glyph =
          item.by_codepoint
              ? font.RasterizeShared(item.glyph, physical_size, shift_x, 0.0f,
                                     GlyphRasterMode::kGrayscale, contrast)
              : font.RasterizeGlyphOnFaceShared(item.face, item.glyph, physical_size, shift_x, 0.0f,
                                                GlyphRasterMode::kGrayscale, contrast);
      if (glyph == nullptr || glyph->width == 0 || glyph->height == 0) {
        pen_x += item.x_advance + text.style.letter_spacing;
        continue;
      }
      const float left = placement_x + static_cast<float>(glyph->x_offset) / pixel_scale;
      const float top = placement_y + static_cast<float>(glyph->y_offset) / pixel_scale;
      const int device_left =
          axis_aligned_text ? static_cast<int>(std::lround(raster_origin_x)) + glyph->x_offset : 0;
      const int device_top =
          axis_aligned_text ? static_cast<int>(std::lround(raster_origin_y)) + glyph->y_offset : 0;
      draw_glyph(*glyph, left, top, device_left, device_top);
      pen_x += item.x_advance + text.style.letter_spacing;
    }
    baseline += line_height;
  }
}

void DrawText(wy_context* ctx, Surface& surface, const PaintText& text,
              const std::vector<Clip>& clips) {
  const bool has_shadow = text.state.shadow_color.a != 0;
  if (text.state.blur <= 0.0f && !has_shadow) {
    DrawTextDirect(ctx, surface, text, clips);
    return;
  }
  Image layer;
  layer.width = static_cast<uint32_t>(surface.width);
  layer.height = static_cast<uint32_t>(surface.height);
  layer.stride = layer.width * 4;
  layer.rgba.assign(static_cast<size_t>(layer.stride) * layer.height, 0);
  Surface layer_surface{layer.rgba.data(), surface.width, surface.height, surface.stride};
  PaintText clean = text;
  clean.state.opacity = 1.0f;
  clean.state.blend = WY_BLEND_SRC_OVER;
  clean.state.blur = 0.0f;
  clean.state.shadow_color.a = 0;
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
    CompositeImage(surface, shadow, static_cast<int>(std::lround(text.state.shadow_offset_x)),
                   static_cast<int>(std::lround(text.state.shadow_offset_y)), text.state.opacity,
                   text.state.blend, clips);
  }
  BlurImage(&layer, text.state.blur);
  CompositeImage(surface, layer, 0, 0, text.state.opacity, text.state.blend, clips);
}

}  // namespace wenyi::software
