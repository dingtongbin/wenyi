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
  const bool linear = transform.m[0] == 1.0f && transform.m[1] == 0.0f && transform.m[2] == 0.0f &&
                      transform.m[3] == 1.0f;
  const bool untranslated = linear && transform.m[4] == 0.0f && transform.m[5] == 0.0f;
  const bool has_radius = rect.radius[0] > 0.0f || rect.radius[1] > 0.0f || rect.radius[2] > 0.0f ||
                          rect.radius[3] > 0.0f;
  const Color color = FromWyColor(rect.color);
  if (linear && !has_radius && clips.empty()) {
    // A translation-only transform is still axis aligned; fold it into the rect
    // so ordinary scrolled/offset content does not fall into the 8x8 point
    // sampler.
    const wy_rect bounds{rect.rect.x + transform.m[4], rect.rect.y + transform.m[5], rect.rect.w,
                         rect.rect.h};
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
  Bounds local{rect.rect.x, rect.rect.y, rect.rect.x + rect.rect.w, rect.rect.y + rect.rect.h};
  Bounds world;
  TransformBounds(rect.state.transform, local, &world);
  if (has_radius && untranslated && clips.empty()) {
    const int x0 = std::max(0, static_cast<int>(std::floor(world.min_x)));
    const int y0 = std::max(0, static_cast<int>(std::floor(world.min_y)));
    const int x1 = std::min(surface.width, static_cast<int>(std::ceil(world.max_x)));
    const int y1 = std::min(surface.height, static_cast<int>(std::ceil(world.max_y)));
    for (int y = y0; y < y1; ++y) {
      for (int x = x0; x < x1; ++x) {
        const float distance = RoundedRectDistance(
            static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, rect.rect, rect.radius);
        const float coverage = std::clamp(0.5f - distance, 0.0f, 1.0f);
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
