// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "text/font.h"

namespace wenyi::software {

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
      const float* byte_to_float = ByteToFloatTable();
      const Color color{byte_to_float[pixel[0]], byte_to_float[pixel[1]], byte_to_float[pixel[2]],
                        byte_to_float[pixel[3]]};
      BlendPixel(surface, x, y, color, state.opacity, state.blend);
    }
  }
}

void DrawTextDirect(wy_context* ctx, Surface& surface, const PaintText& text,
                    const PaintState& state, const std::vector<Clip>& clips) {
  if (text.text.empty()) {
    return;
  }
  const Font* selected = ResolveContextFont(ctx, text.style.font);
  const Font& font = *selected;
  if (!font.valid()) {
    return;
  }
  Affine2D inverse;
  if (!AffineInvert(state.transform, &inverse)) {
    return;
  }
  const Affine2D& transform = state.transform;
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
  // every pixel; precompute the per-coverage terms once per style so the
  // inner loop avoids repeated coverage divisions and color scalings. Workers
  // retain the last table in their scratch so runs sharing one style reuse it.
  std::array<float, 256> local_source_alpha;
  std::array<float, 256> local_inverse_alpha;
  std::array<float, 256> local_scale_r;
  std::array<float, 256> local_scale_g;
  std::array<float, 256> local_scale_b;
  float* source_alpha = local_source_alpha.data();
  float* inverse_alpha = local_inverse_alpha.data();
  float* scale_r = local_scale_r.data();
  float* scale_g = local_scale_g.data();
  float* scale_b = local_scale_b.data();
  bool table_ready = false;
  SoftwareScratch* scratch = CurrentSoftwareScratch();
  if (scratch != nullptr) {
    const uint64_t key = (static_cast<uint64_t>(text.style.color.r) |
                          (static_cast<uint64_t>(text.style.color.g) << 8) |
                          (static_cast<uint64_t>(text.style.color.b) << 16) |
                          (static_cast<uint64_t>(text.style.color.a) << 24)) |
                         (static_cast<uint64_t>(std::bit_cast<uint32_t>(state.opacity)) << 32);
    source_alpha = scratch->text_source_alpha.data();
    inverse_alpha = scratch->text_inverse_alpha.data();
    scale_r = scratch->text_scale_r.data();
    scale_g = scratch->text_scale_g.data();
    scale_b = scratch->text_scale_b.data();
    if (scratch->text_table_valid && scratch->text_table_key == key) {
      table_ready = true;
    } else {
      scratch->text_table_key = key;
      scratch->text_table_valid = true;
    }
  }
  if (!table_ready) {
    for (int value = 0; value < 256; ++value) {
      const float coverage_alpha = static_cast<float>(value) / 255.0f;
      const float alpha = Clamp01((color.a * coverage_alpha) * state.opacity);
      source_alpha[static_cast<size_t>(value)] = alpha;
      inverse_alpha[static_cast<size_t>(value)] = 1.0f - alpha;
      scale_r[static_cast<size_t>(value)] = color.r * alpha;
      scale_g[static_cast<size_t>(value)] = color.g * alpha;
      scale_b[static_cast<size_t>(value)] = color.b * alpha;
    }
  }
  const float* byte_to_float = ByteToFloatTable();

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
      if (x0 >= x1 || y0 >= y1) {
        return;
      }
      const bool src_over = state.blend == WY_BLEND_SRC_OVER && surface.overdraw == nullptr;
      const float opacity = state.opacity;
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
                          state.blend);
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
                        state.blend);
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
      AffineApply(state.transform, corner[0], corner[1], &tx, &ty);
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
        if (state.antialias) {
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
                           state.opacity, state.blend);
        } else {
          BlendCoverage(surface, x, y, color, alpha, state.opacity, state.blend);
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
  const TextLayout* layout = FetchTextLayout(font, text.text, options);
  if (layout == nullptr) {
    return;
  }

  float baseline = text.position.y;
  for (const TextLine& line : layout->lines) {
    float pen_x = text.position.x;
    if (text.box_width > 0.0f && text.style.align == 1) {
      pen_x += (text.box_width - line.align_width) * 0.5f;
    } else if (text.box_width > 0.0f && text.style.align == 2) {
      pen_x += text.box_width - line.align_width;
    }
    bool line_visible = true;
    if (axis_aligned_text) {
      const float device_left = pen_x * pixel_scale + transform.m[4];
      const float device_right = (pen_x + line.width) * pixel_scale + transform.m[4];
      const float baseline_device = baseline * pixel_scale + transform.m[5];
      const float pad = physical_size;
      line_visible =
          !(device_right + pad < 0.0f || device_left - pad > static_cast<float>(surface.width) ||
            baseline_device + pad * 1.5f < 0.0f ||
            baseline_device - pad * 2.5f > static_cast<float>(surface.height));
    }
    if (!line_visible) {
      baseline += line_height;
      continue;
    }
    for (const TextGlyph& item : line.glyphs) {
      const bool subpixel = pixel_scale > 1.0001f;
      const GlyphPlacement placement = ComputeGlyphPlacement(
          text, transform, axis_aligned_text, pixel_scale, subpixel, pen_x, baseline, item);
      const bool contrast = physical_size < 48.0f;
      const GlyphBitmap* glyph =
          FetchGlyphBitmap(font, item, physical_size, placement.shift_x, contrast);
      if (glyph == nullptr || glyph->width == 0 || glyph->height == 0) {
        pen_x += item.x_advance + text.style.letter_spacing;
        continue;
      }
      const float left = placement.placement_x + static_cast<float>(glyph->x_offset) / pixel_scale;
      const float top = placement.placement_y + static_cast<float>(glyph->y_offset) / pixel_scale;
      const int device_left =
          axis_aligned_text
              ? static_cast<int>(std::lround(placement.raster_origin_x)) + glyph->x_offset
              : 0;
      const int device_top =
          axis_aligned_text
              ? static_cast<int>(std::lround(placement.raster_origin_y)) + glyph->y_offset
              : 0;
      draw_glyph(*glyph, left, top, device_left, device_top);
      pen_x += item.x_advance + text.style.letter_spacing;
    }
    baseline += line_height;
  }
}

}  // namespace wenyi::software
