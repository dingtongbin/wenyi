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

}  // namespace wenyi::software
