// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace wenyi::software {

void DrawRectDirect(Surface& surface, const PaintRect& rect, const std::vector<Clip>& clips) {
  Affine2D inverse;
  if (!AffineInvert(rect.state.transform, &inverse)) {
    return;
  }
  const Affine2D& transform = rect.state.transform;
  const bool axis_aligned = std::fabs(transform.m[1]) <= 1.0e-6f &&
                            std::fabs(transform.m[2]) <= 1.0e-6f && transform.m[0] > 0.0f &&
                            transform.m[3] > 0.0f;
  const bool has_radius = rect.radius[0] > 0.0f || rect.radius[1] > 0.0f || rect.radius[2] > 0.0f ||
                          rect.radius[3] > 0.0f;
  const Color color = FromWyColor(rect.color);
  Bounds local{rect.rect.x, rect.rect.y, rect.rect.x + rect.rect.w, rect.rect.y + rect.rect.h};
  Bounds world;
  TransformBounds(rect.state.transform, local, &world);
  if (axis_aligned && !has_radius && clips.empty()) {
    // Axis-aligned transforms (translation and/or scale) stay in the analytic
    // coverage path instead of the 8x8 point sampler.
    const wy_rect bounds{world.min_x, world.min_y, world.max_x - world.min_x,
                         world.max_y - world.min_y};
    const int ax0 = std::max(0, static_cast<int>(std::floor(bounds.x)));
    const int ay0 = std::max(0, static_cast<int>(std::floor(bounds.y)));
    const int ax1 = std::min(surface.width, static_cast<int>(std::ceil(bounds.x + bounds.w)));
    const int ay1 = std::min(surface.height, static_cast<int>(std::ceil(bounds.y + bounds.h)));
    const int full_x0 = std::min(ax1, std::max(ax0, static_cast<int>(std::ceil(bounds.x))));
    const int full_x1 =
        std::max(full_x0, std::min(ax1, static_cast<int>(std::floor(bounds.x + bounds.w))));
    const bool opaque = color.a >= 1.0f && rect.state.opacity >= 1.0f &&
                        rect.state.blend == WY_BLEND_SRC_OVER && surface.overdraw == nullptr;
    for (int y = ay0; y < ay1; ++y) {
      const float top = std::max(bounds.y, static_cast<float>(y));
      const float bottom = std::min(bounds.y + bounds.h, static_cast<float>(y + 1));
      const float coverage_y = std::max(0.0f, bottom - top);
      if (opaque && coverage_y >= 1.0f && full_x1 > full_x0) {
        uint8_t* row = surface.pixels + static_cast<size_t>(y) * surface.stride;
        const uint32_t packed =
            static_cast<uint32_t>(static_cast<uint8_t>(color.r * 255.0f)) |
            (static_cast<uint32_t>(static_cast<uint8_t>(color.g * 255.0f)) << 8) |
            (static_cast<uint32_t>(static_cast<uint8_t>(color.b * 255.0f)) << 16) | (255u << 24);
        std::fill_n(reinterpret_cast<uint32_t*>(row + static_cast<size_t>(full_x0) * 4),
                    static_cast<size_t>(full_x1 - full_x0), packed);
        for (int x = ax0; x < full_x0; ++x) {
          const float left = std::max(bounds.x, static_cast<float>(x));
          const float right = std::min(bounds.x + bounds.w, static_cast<float>(x + 1));
          const float coverage = coverage_y * std::max(0.0f, right - left);
          if (coverage > 0.0f) {
            Color sampled = color;
            sampled.a *= coverage;
            BlendPixel(surface, x, y, sampled, rect.state.opacity, rect.state.blend);
          }
        }
        for (int x = full_x1; x < ax1; ++x) {
          const float left = std::max(bounds.x, static_cast<float>(x));
          const float right = std::min(bounds.x + bounds.w, static_cast<float>(x + 1));
          const float coverage = coverage_y * std::max(0.0f, right - left);
          if (coverage > 0.0f) {
            Color sampled = color;
            sampled.a *= coverage;
            BlendPixel(surface, x, y, sampled, rect.state.opacity, rect.state.blend);
          }
        }
        continue;
      }
      for (int x = ax0; x < ax1; ++x) {
        const float left = std::max(bounds.x, static_cast<float>(x));
        const float right = std::min(bounds.x + bounds.w, static_cast<float>(x + 1));
        const float coverage = coverage_y * std::max(0.0f, right - left);
        if (coverage <= 0.0f) {
          continue;
        }
        Color sampled = color;
        sampled.a *= coverage;
        BlendPixel(surface, x, y, sampled, rect.state.opacity, rect.state.blend);
      }
    }
    return;
  }
  const float radius_scale_tolerance = 1.0e-5f * std::max(transform.m[0], transform.m[3]);
  if (has_radius && axis_aligned && clips.empty() &&
      std::fabs(transform.m[0] - transform.m[3]) <= radius_scale_tolerance) {
    const float scale = transform.m[0];
    const wy_rect rounded{rect.rect.x * scale + transform.m[4],
                          rect.rect.y * scale + transform.m[5], rect.rect.w * scale,
                          rect.rect.h * scale};
    if (rounded.w <= 0.0f || rounded.h <= 0.0f) {
      return;
    }
    const float device_radius[4] = {rect.radius[0] * scale, rect.radius[1] * scale,
                                    rect.radius[2] * scale, rect.radius[3] * scale};
    const int x0 = std::max(0, static_cast<int>(std::floor(world.min_x)));
    const int y0 = std::max(0, static_cast<int>(std::floor(world.min_y)));
    const int x1 = std::min(surface.width, static_cast<int>(std::ceil(world.max_x)));
    const int y1 = std::min(surface.height, static_cast<int>(std::ceil(world.max_y)));
    if (x0 >= x1 || y0 >= y1) {
      return;
    }
    const float max_radius = std::min(rounded.w, rounded.h) * 0.5f;
    const float tl = std::clamp(device_radius[0], 0.0f, max_radius);
    const float tr = std::clamp(device_radius[1], 0.0f, max_radius);
    const float br = std::clamp(device_radius[2], 0.0f, max_radius);
    const float bl = std::clamp(device_radius[3], 0.0f, max_radius);
    const float inset = std::max(std::max(std::max(tl, tr), std::max(br, bl)), 0.5f) + 0.01f;
    const bool opaque = color.a >= 1.0f && rect.state.opacity >= 1.0f &&
                        rect.state.blend == WY_BLEND_SRC_OVER && surface.overdraw == nullptr;
    // Every pixel center at least `inset` inside the outer box is guaranteed
    // fully covered; fill that interior in runs and reserve the SDF path for
    // the corner bands and antialiased edges.
    const int ix0 = std::max(x0, static_cast<int>(std::ceil(rounded.x + inset - 0.5f)));
    const int iy0 = std::max(y0, static_cast<int>(std::ceil(rounded.y + inset - 0.5f)));
    const int ix1 =
        std::min(x1, static_cast<int>(std::floor(rounded.x + rounded.w - inset - 0.5f)) + 1);
    const int iy1 =
        std::min(y1, static_cast<int>(std::floor(rounded.y + rounded.h - inset - 0.5f)) + 1);
    const uint32_t packed =
        static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(color.r) * 255.0f)) |
        (static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(color.g) * 255.0f)) << 8) |
        (static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(color.b) * 255.0f)) << 16) |
        (255u << 24);
    const auto draw_span = [&](int y, int begin, int end) {
      for (int x = begin; x < end; ++x) {
        const float distance = RoundedRectDistance(
            static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, rounded, device_radius);
        const float coverage = std::clamp(0.5f - distance, 0.0f, 1.0f);
        if (coverage <= 0.0f) {
          continue;
        }
        Color sampled = color;
        sampled.a *= coverage;
        BlendPixel(surface, x, y, sampled, rect.state.opacity, rect.state.blend);
      }
    };
    for (int y = y0; y < y1; ++y) {
      if (opaque && ix1 > ix0 && y >= iy0 && y < iy1) {
        draw_span(y, x0, ix0);
        draw_span(y, ix1, x1);
        uint8_t* row = surface.pixels + static_cast<size_t>(y) * surface.stride;
        std::fill_n(reinterpret_cast<uint32_t*>(row + static_cast<size_t>(ix0) * 4),
                    static_cast<size_t>(ix1 - ix0), packed);
      } else {
        draw_span(y, x0, x1);
      }
    }
    return;
  }
  const int x0 = std::max(0, static_cast<int>(std::floor(world.min_x)));
  const int y0 = std::max(0, static_cast<int>(std::floor(world.min_y)));
  const int x1 = std::min(surface.width, static_cast<int>(std::ceil(world.max_x)));
  const int y1 = std::min(surface.height, static_cast<int>(std::ceil(world.max_y)));
  const int kSamples = rect.state.antialias ? 8 : 1;
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) {
      int covered = 0;
      for (int sy = 0; sy < kSamples; ++sy) {
        const float sample_y =
            static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) / static_cast<float>(kSamples);
        for (int sx = 0; sx < kSamples; ++sx) {
          const float sample_x = static_cast<float>(x) +
                                 (static_cast<float>(sx) + 0.5f) / static_cast<float>(kSamples);
          if (!InsideClips(clips, sample_x, sample_y)) {
            continue;
          }
          float lx = 0.0f;
          float ly = 0.0f;
          AffineApply(inverse, sample_x, sample_y, &lx, &ly);
          if (PointInRoundedRect(lx, ly, rect.rect, rect.radius)) {
            ++covered;
          }
        }
      }
      if (covered != 0) {
        Color sampled = color;
        sampled.a *= static_cast<float>(covered) / static_cast<float>(kSamples * kSamples);
        BlendPixel(surface, x, y, sampled, rect.state.opacity, rect.state.blend);
      }
    }
  }
}

bool RasterizeShapeSdf(Surface& surface, const PaintPath& path) {
  if (!path.state.antialias || path.shape == PaintShapeKind::kNone) {
    return false;
  }
  if (path.shape == PaintShapeKind::kCircle &&
      std::fabs(path.shape_radius[0] - path.shape_radius[1]) > 0.001f) {
    return false;
  }
  const Affine2D combined = AffineMultiply(path.state.transform, path.shape_transform);
  Affine2D inverse;
  if (!AffineInvert(combined, &inverse)) {
    return false;
  }
  const float scale_x = std::hypot(combined.m[0], combined.m[1]);
  const float scale_y = std::hypot(combined.m[2], combined.m[3]);
  const float axis_dot = combined.m[0] * combined.m[2] + combined.m[1] * combined.m[3];
  if (scale_x <= 0.0001f || std::fabs(scale_x - scale_y) > 0.001f || std::fabs(axis_dot) > 0.001f) {
    return false;
  }
  Bounds local{path.shape_rect.x, path.shape_rect.y, path.shape_rect.x + path.shape_rect.w,
               path.shape_rect.y + path.shape_rect.h};
  Bounds world;
  TransformBounds(combined, local, &world);
  const int x0 = std::max(0, static_cast<int>(std::floor(world.min_x)));
  const int y0 = std::max(0, static_cast<int>(std::floor(world.min_y)));
  const int x1 = std::min(surface.width, static_cast<int>(std::ceil(world.max_x)));
  const int y1 = std::min(surface.height, static_cast<int>(std::ceil(world.max_y)));
  if (x0 >= x1 || y0 >= y1) {
    return true;
  }
  const float radius = path.shape_radius[0];
  const float center_x = path.shape_rect.x + path.shape_rect.w * 0.5f;
  const float center_y = path.shape_rect.y + path.shape_rect.h * 0.5f;
  const float half_w = path.shape_rect.w * 0.5f;
  const float half_h = path.shape_rect.h * 0.5f;
  const float max_corner_radius = std::min(half_w, half_h);
  auto rounded_distance = [&](float x, float y) {
    const float px = x - center_x;
    const float py = y - center_y;
    const float corner = px < 0.0f ? (py < 0.0f ? path.shape_radius[0] : path.shape_radius[3])
                                   : (py < 0.0f ? path.shape_radius[1] : path.shape_radius[2]);
    const float r = std::clamp(corner, 0.0f, max_corner_radius);
    const float qx = std::abs(px) - (half_w - r);
    const float qy = std::abs(py) - (half_h - r);
    const float outside_x = std::max(qx, 0.0f);
    const float outside_y = std::max(qy, 0.0f);
    return std::sqrt(outside_x * outside_x + outside_y * outside_y) +
           std::min(std::max(qx, qy), 0.0f) - r;
  };
  const bool flat_fill = !path.use_gradient;
  const Color flat_color = flat_fill ? FromWyColor(path.color) : Color{};
  const bool opaque_src_over = flat_fill && flat_color.a >= 1.0f && path.state.opacity >= 1.0f &&
                               path.state.blend == WY_BLEND_SRC_OVER && surface.overdraw == nullptr;
  uint32_t packed = 0;
  if (opaque_src_over) {
    packed = static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(flat_color.r) * 255.0f)) |
             (static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(flat_color.g) * 255.0f)) << 8) |
             (static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(flat_color.b) * 255.0f)) << 16) |
             (255u << 24);
  }
  const bool axis_aligned = combined.m[1] == 0.0f && combined.m[2] == 0.0f &&
                            combined.m[0] > 0.0f && combined.m[3] > 0.0f;
  if (axis_aligned) {
    const float inv_x = inverse.m[0];
    const float inv_y = inverse.m[3];
    // Pixels whose local sample lies inside the shape offset inward by
    // 0.5/scale + margin are guaranteed full coverage. The margin absorbs
    // float rounding at the boundary so the fast span stays bit-identical to
    // the per-pixel SDF clamp.
    const float inset = 0.5f / scale_x + 0.02f;
    float corner_radius[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (path.shape == PaintShapeKind::kRoundedRect) {
      const float max_radius = std::min(path.shape_rect.w, path.shape_rect.h) * 0.5f;
      for (int corner = 0; corner < 4; ++corner) {
        const float clamped = std::clamp(path.shape_radius[corner], 0.0f, max_radius);
        corner_radius[corner] = std::max(0.0f, clamped - inset);
      }
    }
    auto draw_sdf_pixel = [&](int x, int y, float local_x, float local_y) {
      float distance = 0.0f;
      if (path.shape == PaintShapeKind::kCircle) {
        distance = std::hypot(local_x - center_x, local_y - center_y) - radius;
      } else {
        distance = rounded_distance(local_x, local_y);
      }
      const float coverage = std::clamp(0.5f - distance * scale_x, 0.0f, 1.0f);
      if (coverage <= 0.0f) {
        return;
      }
      Color color = flat_color;
      if (!flat_fill) {
        float gradient_x = 0.0f;
        float gradient_y = 0.0f;
        // Canvas gradients are recorded in canvas/world coordinates. The shape transform
        // (not the layer-local state transform) maps shape-local samples back to that space.
        AffineApply(path.shape_transform, local_x, local_y, &gradient_x, &gradient_y);
        color = SampleGradient(path.gradient, gradient_x, gradient_y);
      }
      color.a *= coverage;
      if (opaque_src_over) {
        uint8_t* pixel =
            surface.pixels + static_cast<size_t>(y) * surface.stride + static_cast<size_t>(x) * 4;
        const float source_alpha = Clamp01(color.a * path.state.opacity);
        if (source_alpha >= 1.0f) {
          pixel[0] = static_cast<uint8_t>(packed);
          pixel[1] = static_cast<uint8_t>(packed >> 8);
          pixel[2] = static_cast<uint8_t>(packed >> 16);
          pixel[3] = 255;
          return;
        }
        if (pixel[3] == 255) {
          const float blend_inverse = 1.0f - source_alpha;
          pixel[0] = static_cast<uint8_t>(
              Clamp01(flat_color.r * source_alpha + pixel[0] / 255.0f * blend_inverse) * 255.0f);
          pixel[1] = static_cast<uint8_t>(
              Clamp01(flat_color.g * source_alpha + pixel[1] / 255.0f * blend_inverse) * 255.0f);
          pixel[2] = static_cast<uint8_t>(
              Clamp01(flat_color.b * source_alpha + pixel[2] / 255.0f * blend_inverse) * 255.0f);
          return;
        }
      }
      BlendCoverage(surface, x, y, color, 1.0f, path.state.opacity, path.state.blend);
    };
    for (int y = y0; y < y1; ++y) {
      const float local_y = inv_y * (static_cast<float>(y) + 0.5f) + inverse.m[5];
      float inner_left = 0.0f;
      float inner_right = 0.0f;
      bool has_inner = false;
      if (path.shape == PaintShapeKind::kCircle) {
        const float inner_radius = radius - inset;
        if (inner_radius > 0.0f) {
          const float dy = local_y - center_y;
          if (std::fabs(dy) < inner_radius) {
            const float dx = std::sqrt(std::max(0.0f, inner_radius * inner_radius - dy * dy));
            inner_left = center_x - dx;
            inner_right = center_x + dx;
            has_inner = true;
          }
        }
      } else {
        const wy_rect& rect = path.shape_rect;
        const float top = rect.y + inset;
        const float bottom = rect.y + rect.h - inset;
        const float left = rect.x + inset;
        const float right = rect.x + rect.w - inset;
        if (local_y >= top && local_y <= bottom && right > left) {
          float span_left = left;
          float span_right = right;
          const float tl = corner_radius[0];
          const float tr = corner_radius[1];
          const float br = corner_radius[2];
          const float bl = corner_radius[3];
          if (tl > 0.0f && local_y < top + tl) {
            const float dy = top + tl - local_y;
            const float dx = std::sqrt(std::max(0.0f, tl * tl - dy * dy));
            span_left = std::max(span_left, left + tl - dx);
          }
          if (bl > 0.0f && local_y > bottom - bl) {
            const float dy = local_y - (bottom - bl);
            const float dx = std::sqrt(std::max(0.0f, bl * bl - dy * dy));
            span_left = std::max(span_left, left + bl - dx);
          }
          if (tr > 0.0f && local_y < top + tr) {
            const float dy = top + tr - local_y;
            const float dx = std::sqrt(std::max(0.0f, tr * tr - dy * dy));
            span_right = std::min(span_right, right - tr + dx);
          }
          if (br > 0.0f && local_y > bottom - br) {
            const float dy = local_y - (bottom - br);
            const float dx = std::sqrt(std::max(0.0f, br * br - dy * dy));
            span_right = std::min(span_right, right - br + dx);
          }
          if (span_right > span_left) {
            inner_left = span_left;
            inner_right = span_right;
            has_inner = true;
          }
        }
      }
      int inner_begin = x1;
      int inner_end = x1;
      if (has_inner) {
        const float device_left = combined.m[0] * inner_left + combined.m[4];
        const float device_right = combined.m[0] * inner_right + combined.m[4];
        inner_begin = std::clamp(static_cast<int>(std::ceil(device_left - 0.5f)), x0, x1);
        inner_end = std::clamp(static_cast<int>(std::floor(device_right - 0.5f)) + 1, x0, x1);
        if (inner_end < inner_begin) {
          inner_end = inner_begin;
        }
      }
      for (int x = x0; x < inner_begin; ++x) {
        const float local_x = inv_x * (static_cast<float>(x) + 0.5f) + inverse.m[4];
        draw_sdf_pixel(x, y, local_x, local_y);
      }
      if (inner_end > inner_begin) {
        if (opaque_src_over) {
          uint8_t* row = surface.pixels + static_cast<size_t>(y) * surface.stride;
          std::fill_n(reinterpret_cast<uint32_t*>(row + static_cast<size_t>(inner_begin) * 4),
                      static_cast<size_t>(inner_end - inner_begin), packed);
        } else if (flat_fill) {
          for (int x = inner_begin; x < inner_end; ++x) {
            BlendCoverage(surface, x, y, flat_color, 1.0f, path.state.opacity, path.state.blend);
          }
        } else {
          for (int x = inner_begin; x < inner_end; ++x) {
            const float local_x = inv_x * (static_cast<float>(x) + 0.5f) + inverse.m[4];
            float gradient_x = 0.0f;
            float gradient_y = 0.0f;
            AffineApply(path.shape_transform, local_x, local_y, &gradient_x, &gradient_y);
            const Color color = SampleGradient(path.gradient, gradient_x, gradient_y);
            BlendCoverage(surface, x, y, color, 1.0f, path.state.opacity, path.state.blend);
          }
        }
      }
      for (int x = inner_end; x < x1; ++x) {
        const float local_x = inv_x * (static_cast<float>(x) + 0.5f) + inverse.m[4];
        draw_sdf_pixel(x, y, local_x, local_y);
      }
    }
    return true;
  }
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) {
      float local_x = 0.0f;
      float local_y = 0.0f;
      AffineApply(inverse, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, &local_x,
                  &local_y);
      float distance = 0.0f;
      if (path.shape == PaintShapeKind::kCircle) {
        distance = std::hypot(local_x - center_x, local_y - center_y) - radius;
      } else {
        distance = rounded_distance(local_x, local_y);
      }
      const float coverage = std::clamp(0.5f - distance * scale_x, 0.0f, 1.0f);
      if (coverage <= 0.0f) {
        continue;
      }
      Color color = flat_color;
      if (!flat_fill) {
        float gradient_x = 0.0f;
        float gradient_y = 0.0f;
        AffineApply(path.shape_transform, local_x, local_y, &gradient_x, &gradient_y);
        color = SampleGradient(path.gradient, gradient_x, gradient_y);
      }
      color.a *= coverage;
      if (opaque_src_over) {
        uint8_t* pixel =
            surface.pixels + static_cast<size_t>(y) * surface.stride + static_cast<size_t>(x) * 4;
        const float source_alpha = Clamp01(color.a * path.state.opacity);
        if (source_alpha >= 1.0f) {
          pixel[0] = static_cast<uint8_t>(packed);
          pixel[1] = static_cast<uint8_t>(packed >> 8);
          pixel[2] = static_cast<uint8_t>(packed >> 16);
          pixel[3] = 255;
          continue;
        }
        if (pixel[3] == 255) {
          const float blend_inverse = 1.0f - source_alpha;
          pixel[0] = static_cast<uint8_t>(
              Clamp01(flat_color.r * source_alpha + pixel[0] / 255.0f * blend_inverse) * 255.0f);
          pixel[1] = static_cast<uint8_t>(
              Clamp01(flat_color.g * source_alpha + pixel[1] / 255.0f * blend_inverse) * 255.0f);
          pixel[2] = static_cast<uint8_t>(
              Clamp01(flat_color.b * source_alpha + pixel[2] / 255.0f * blend_inverse) * 255.0f);
          continue;
        }
      }
      BlendCoverage(surface, x, y, color, 1.0f, path.state.opacity, path.state.blend);
    }
  }
  return true;
}

}  // namespace wenyi::software
