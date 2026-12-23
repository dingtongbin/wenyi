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
  int clip_x0 = 0;
  int clip_y0 = 0;
  int clip_x1 = surface.width;
  int clip_y1 = surface.height;
  if (!clips.empty() &&
      !ComputeClipPixelScissor(clips, surface, &clip_x0, &clip_y0, &clip_x1, &clip_y1)) {
    return;
  }
  const bool clips_cover_bounds =
      clips.empty() ||
      ClipSetCoversBounds(clips, world.min_x, world.min_y, world.max_x, world.max_y);
  ClipRowEvaluator clip_eval;
  bool shape_clips = false;
  if (!clips_cover_bounds && HasShapeClips(clips)) {
    const float cover_bounds[4] = {world.min_x, world.min_y, world.max_x, world.max_y};
    if (!clip_eval.Initialize(clips, surface, cover_bounds)) {
      return;
    }
    shape_clips = clip_eval.has_shape_clips();
  }
  const auto split_clip_columns = [&](int begin, int end, const auto& full_fn,
                                      const auto& edge_fn) {
    if (!shape_clips || end <= begin) {
      if (end > begin) {
        full_fn(begin, end);
      }
      return;
    }
    for (const auto& range : clip_eval.full_columns()) {
      const int clipped_begin = std::max(begin, range.first);
      const int clipped_end = std::min(end, range.second);
      if (clipped_end > clipped_begin) {
        full_fn(clipped_begin, clipped_end);
      }
    }
    for (const auto& range : clip_eval.edge_columns()) {
      const int clipped_begin = std::max(begin, range.first);
      const int clipped_end = std::min(end, range.second);
      if (clipped_end > clipped_begin) {
        edge_fn(clipped_begin, clipped_end);
      }
    }
  };
  if (axis_aligned && !has_radius && !shape_clips) {
    // Axis-aligned transforms (translation and/or scale) stay in the analytic
    // coverage path instead of the 8x8 point sampler.
    const wy_rect bounds{world.min_x, world.min_y, world.max_x - world.min_x,
                         world.max_y - world.min_y};
    const int ax0 = std::max(clip_x0, static_cast<int>(std::floor(bounds.x)));
    const int ay0 = std::max(clip_y0, static_cast<int>(std::floor(bounds.y)));
    const int ax1 = std::min(clip_x1, static_cast<int>(std::ceil(bounds.x + bounds.w)));
    const int ay1 = std::min(clip_y1, static_cast<int>(std::ceil(bounds.y + bounds.h)));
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
  if (axis_aligned && !has_radius && shape_clips) {
    // Rounded/path clips keep the analytic axis-aligned rectangle coverage:
    // interior clip columns are exact and only clip-boundary columns sample
    // clip coverage.
    const wy_rect bounds{world.min_x, world.min_y, world.max_x - world.min_x,
                         world.max_y - world.min_y};
    const int ax0 = std::max(clip_x0, static_cast<int>(std::floor(bounds.x)));
    const int ay0 = std::max(clip_y0, static_cast<int>(std::floor(bounds.y)));
    const int ax1 = std::min(clip_x1, static_cast<int>(std::ceil(bounds.x + bounds.w)));
    const int ay1 = std::min(clip_y1, static_cast<int>(std::ceil(bounds.y + bounds.h)));
    if (ax0 >= ax1 || ay0 >= ay1) {
      return;
    }
    const bool opaque = color.a >= 1.0f && rect.state.opacity >= 1.0f &&
                        rect.state.blend == WY_BLEND_SRC_OVER && surface.overdraw == nullptr;
    const uint32_t packed =
        static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(color.r) * 255.0f)) |
        (static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(color.g) * 255.0f)) << 8) |
        (static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(color.b) * 255.0f)) << 16) |
        (255u << 24);
    for (int y = ay0; y < ay1; ++y) {
      const float top = std::max(bounds.y, static_cast<float>(y));
      const float bottom = std::min(bounds.y + bounds.h, static_cast<float>(y + 1));
      const float coverage_y = std::max(0.0f, bottom - top);
      if (coverage_y <= 0.0f || !clip_eval.BuildRowBands(y)) {
        continue;
      }
      auto draw_full = [&](int begin, int end) {
        const int fill0 = std::clamp(static_cast<int>(std::ceil(bounds.x)), begin, end);
        const int fill1 = std::clamp(static_cast<int>(std::floor(bounds.x + bounds.w)), fill0, end);
        if (opaque && coverage_y >= 1.0f) {
          if (fill1 > fill0) {
            uint8_t* row = surface.pixels + static_cast<size_t>(y) * surface.stride;
            std::fill_n(reinterpret_cast<uint32_t*>(row + static_cast<size_t>(fill0) * 4),
                        static_cast<size_t>(fill1 - fill0), packed);
          }
          for (int x = begin; x < fill0; ++x) {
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
          for (int x = fill1; x < end; ++x) {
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
          return;
        }
        for (int x = begin; x < end; ++x) {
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
      };
      auto draw_edge = [&](int begin, int end) {
        for (int x = begin; x < end; ++x) {
          const float clip_coverage = clip_eval.EdgeCoverage(x);
          if (clip_coverage <= 0.0f) {
            continue;
          }
          const float left = std::max(bounds.x, static_cast<float>(x));
          const float right = std::min(bounds.x + bounds.w, static_cast<float>(x + 1));
          const float coverage = coverage_y * std::max(0.0f, right - left) * clip_coverage;
          if (coverage <= 0.0f) {
            continue;
          }
          Color sampled = color;
          sampled.a *= coverage;
          BlendPixel(surface, x, y, sampled, rect.state.opacity, rect.state.blend);
        }
      };
      split_clip_columns(ax0, ax1, draw_full, draw_edge);
    }
    return;
  }
  const float radius_scale_tolerance = 1.0e-5f * std::max(transform.m[0], transform.m[3]);
  if (has_radius && axis_aligned &&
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
    const int x0 = std::max(clip_x0, static_cast<int>(std::floor(world.min_x)));
    const int y0 = std::max(clip_y0, static_cast<int>(std::floor(world.min_y)));
    const int x1 = std::min(clip_x1, static_cast<int>(std::ceil(world.max_x)));
    const int y1 = std::min(clip_y1, static_cast<int>(std::ceil(world.max_y)));
    if (x0 >= x1 || y0 >= y1) {
      return;
    }
    const float max_radius = std::min(rounded.w, rounded.h) * 0.5f;
    const float tl = std::clamp(device_radius[0], 0.0f, max_radius);
    const float tr = std::clamp(device_radius[1], 0.0f, max_radius);
    const float br = std::clamp(device_radius[2], 0.0f, max_radius);
    const float bl = std::clamp(device_radius[3], 0.0f, max_radius);
    const float inset = 0.5f + 0.02f;
    const float inner_tl = std::max(0.0f, tl - inset);
    const float inner_tr = std::max(0.0f, tr - inset);
    const float inner_br = std::max(0.0f, br - inset);
    const float inner_bl = std::max(0.0f, bl - inset);
    const bool uniform_radius = tl == tr && tr == br && br == bl;
    const float uniform_radius_value = tl;
    const float center_x = rounded.x + rounded.w * 0.5f;
    const float center_y = rounded.y + rounded.h * 0.5f;
    const float half_w = rounded.w * 0.5f;
    const float half_h = rounded.h * 0.5f;
    const bool opaque = color.a >= 1.0f && rect.state.opacity >= 1.0f &&
                        rect.state.blend == WY_BLEND_SRC_OVER && surface.overdraw == nullptr;
    const uint32_t packed =
        static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(color.r) * 255.0f)) |
        (static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(color.g) * 255.0f)) << 8) |
        (static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(color.b) * 255.0f)) << 16) |
        (255u << 24);
    auto blend_shape_span = [&](int y, int begin, int end, bool use_edge_coverage) {
      for (int x = begin; x < end; ++x) {
        const float distance = RoundedRectDistance(
            static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, rounded, device_radius);
        float coverage = std::clamp(0.5f - distance, 0.0f, 1.0f);
        if (use_edge_coverage) {
          coverage *= clip_eval.EdgeCoverage(x);
        }
        if (coverage <= 0.0f) {
          continue;
        }
        Color sampled = color;
        sampled.a *= coverage;
        BlendPixel(surface, x, y, sampled, rect.state.opacity, rect.state.blend);
      }
    };
    const auto draw_span = [&](int y, int begin, int end) {
      if (!shape_clips) {
        blend_shape_span(y, begin, end, false);
        return;
      }
      split_clip_columns(
          begin, end,
          [&](int clipped_begin, int clipped_end) {
            blend_shape_span(y, clipped_begin, clipped_end, false);
          },
          [&](int clipped_begin, int clipped_end) {
            blend_shape_span(y, clipped_begin, clipped_end, true);
          });
    };
    auto fill_inner_plain = [&](int y, int begin, int end) {
      if (end <= begin) {
        return;
      }
      if (opaque) {
        uint8_t* row = surface.pixels + static_cast<size_t>(y) * surface.stride;
        std::fill_n(reinterpret_cast<uint32_t*>(row + static_cast<size_t>(begin) * 4),
                    static_cast<size_t>(end - begin), packed);
      } else {
        for (int x = begin; x < end; ++x) {
          BlendPixel(surface, x, y, color, rect.state.opacity, rect.state.blend);
        }
      }
    };
    const auto fill_inner = [&](int y, int begin, int end) {
      if (end <= begin) {
        return;
      }
      if (!shape_clips) {
        fill_inner_plain(y, begin, end);
        return;
      }
      split_clip_columns(
          begin, end,
          [&](int clipped_begin, int clipped_end) {
            fill_inner_plain(y, clipped_begin, clipped_end);
          },
          [&](int clipped_begin, int clipped_end) {
            for (int x = clipped_begin; x < clipped_end; ++x) {
              BlendCoverage(surface, x, y, color, clip_eval.EdgeCoverage(x), rect.state.opacity,
                            rect.state.blend);
            }
          });
    };
    const auto blend_constant_span = [&](int y, int begin, int end, float coverage) {
      if (coverage <= 0.0f || end <= begin) {
        return;
      }
      if (!shape_clips) {
        Color sampled = color;
        sampled.a *= coverage;
        for (int x = begin; x < end; ++x) {
          BlendPixel(surface, x, y, sampled, rect.state.opacity, rect.state.blend);
        }
        return;
      }
      split_clip_columns(
          begin, end,
          [&](int clipped_begin, int clipped_end) {
            Color sampled = color;
            sampled.a *= coverage;
            for (int x = clipped_begin; x < clipped_end; ++x) {
              BlendPixel(surface, x, y, sampled, rect.state.opacity, rect.state.blend);
            }
          },
          [&](int clipped_begin, int clipped_end) {
            for (int x = clipped_begin; x < clipped_end; ++x) {
              BlendCoverage(surface, x, y, color, coverage * clip_eval.EdgeCoverage(x),
                            rect.state.opacity, rect.state.blend);
            }
          });
    };
    const wy_rect& box = rounded;
    const float top_edge = box.y + inset;
    const float bottom_edge = box.y + box.h - inset;
    const float left_edge = box.x + inset;
    const float right_edge = box.x + box.w - inset;
    for (int y = y0; y < y1; ++y) {
      if (shape_clips && !clip_eval.BuildRowBands(y)) {
        continue;
      }
      const float local_y = static_cast<float>(y) + 0.5f;
      bool has_inner = false;
      float span_left = 0.0f;
      float span_right = 0.0f;
      if (local_y >= top_edge && local_y <= bottom_edge && right_edge > left_edge) {
        span_left = left_edge;
        span_right = right_edge;
        if (inner_tl > 0.0f && local_y < top_edge + inner_tl) {
          const float dy = top_edge + inner_tl - local_y;
          const float dx = std::sqrt(std::max(0.0f, inner_tl * inner_tl - dy * dy));
          span_left = std::max(span_left, left_edge + inner_tl - dx);
        }
        if (inner_bl > 0.0f && local_y > bottom_edge - inner_bl) {
          const float dy = local_y - (bottom_edge - inner_bl);
          const float dx = std::sqrt(std::max(0.0f, inner_bl * inner_bl - dy * dy));
          span_left = std::max(span_left, left_edge + inner_bl - dx);
        }
        if (inner_tr > 0.0f && local_y < top_edge + inner_tr) {
          const float dy = top_edge + inner_tr - local_y;
          const float dx = std::sqrt(std::max(0.0f, inner_tr * inner_tr - dy * dy));
          span_right = std::min(span_right, right_edge - inner_tr + dx);
        }
        if (inner_br > 0.0f && local_y > bottom_edge - inner_br) {
          const float dy = local_y - (bottom_edge - inner_br);
          const float dx = std::sqrt(std::max(0.0f, inner_br * inner_br - dy * dy));
          span_right = std::min(span_right, right_edge - inner_br + dx);
        }
        if (span_right > span_left) {
          has_inner = true;
        }
      }
      if (!has_inner && uniform_radius) {
        const float py = local_y - center_y;
        const float qy = std::fabs(py) - (half_h - uniform_radius_value);
        const float half_middle = half_w - uniform_radius_value;
        if (qy >= 0.0f && half_middle > 0.0f) {
          auto qx_at = [&](int px) {
            return std::fabs(static_cast<float>(px) + 0.5f - center_x) - half_middle;
          };
          int middle_begin = static_cast<int>(std::floor(center_x - half_middle - 0.5f)) - 1;
          int middle_end = static_cast<int>(std::ceil(center_x + half_middle - 0.5f)) + 1;
          middle_begin = std::clamp(middle_begin, x0, x1 - 1);
          middle_end = std::clamp(middle_end, x0, x1 - 1);
          while (middle_begin <= middle_end && qx_at(middle_begin) > 0.0f) {
            ++middle_begin;
          }
          while (middle_end >= middle_begin && qx_at(middle_end) > 0.0f) {
            --middle_end;
          }
          if (middle_begin <= middle_end) {
            draw_span(y, x0, middle_begin);
            draw_span(y, middle_end + 1, x1);
            const float distance = RoundedRectDistance(static_cast<float>(middle_begin) + 0.5f,
                                                       local_y, rounded, device_radius);
            const float coverage = std::clamp(0.5f - distance, 0.0f, 1.0f);
            if (coverage >= 1.0f) {
              fill_inner(y, middle_begin, middle_end + 1);
            } else if (coverage > 0.0f) {
              blend_constant_span(y, middle_begin, middle_end + 1, coverage);
            }
            continue;
          }
        }
      }
      if (has_inner) {
        const int inner_begin = std::clamp(static_cast<int>(std::ceil(span_left - 0.5f)), x0, x1);
        int inner_end = std::clamp(static_cast<int>(std::floor(span_right - 0.5f)) + 1, x0, x1);
        if (inner_end < inner_begin) {
          inner_end = inner_begin;
        }
        draw_span(y, x0, inner_begin);
        draw_span(y, inner_end, x1);
        fill_inner(y, inner_begin, inner_end);
      } else {
        draw_span(y, x0, x1);
      }
    }
    return;
  }
  const int x0 = std::max(clip_x0, static_cast<int>(std::floor(world.min_x)));
  const int y0 = std::max(clip_y0, static_cast<int>(std::floor(world.min_y)));
  const int x1 = std::min(clip_x1, static_cast<int>(std::ceil(world.max_x)));
  const int y1 = std::min(clip_y1, static_cast<int>(std::ceil(world.max_y)));
  if (x0 >= x1 || y0 >= y1) {
    return;
  }
  const int kSamples = rect.state.antialias ? 8 : 1;
  const auto shape_coverage = [&](int x, int y) {
    int covered = 0;
    for (int sy = 0; sy < kSamples; ++sy) {
      const float sample_y =
          static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) / static_cast<float>(kSamples);
      for (int sx = 0; sx < kSamples; ++sx) {
        const float sample_x =
            static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) / static_cast<float>(kSamples);
        float lx = 0.0f;
        float ly = 0.0f;
        AffineApply(inverse, sample_x, sample_y, &lx, &ly);
        if (PointInRoundedRect(lx, ly, rect.rect, rect.radius)) {
          ++covered;
        }
      }
    }
    return static_cast<float>(covered) / static_cast<float>(kSamples * kSamples);
  };
  const auto blend_with_coverage = [&](int x, int y, float coverage) {
    if (coverage <= 0.0f) {
      return;
    }
    Color sampled = color;
    sampled.a *= coverage;
    BlendPixel(surface, x, y, sampled, rect.state.opacity, rect.state.blend);
  };
  for (int y = y0; y < y1; ++y) {
    if (!shape_clips) {
      for (int x = x0; x < x1; ++x) {
        blend_with_coverage(x, y, shape_coverage(x, y));
      }
      continue;
    }
    if (!clip_eval.BuildRowBands(y)) {
      continue;
    }
    for (const auto& range : clip_eval.full_columns()) {
      const int begin = std::max(x0, range.first);
      const int end = std::min(x1, range.second);
      for (int x = begin; x < end; ++x) {
        blend_with_coverage(x, y, shape_coverage(x, y));
      }
    }
    for (const auto& range : clip_eval.edge_columns()) {
      const int begin = std::max(x0, range.first);
      const int end = std::min(x1, range.second);
      for (int x = begin; x < end; ++x) {
        const float clip_coverage = clip_eval.EdgeCoverage(x);
        if (clip_coverage <= 0.0f) {
          continue;
        }
        blend_with_coverage(x, y, shape_coverage(x, y) * clip_coverage);
      }
    }
  }
}

bool RasterizeShapeSdf(Surface& surface, const PaintPath& path, const PaintState& state,
                       const std::vector<Clip>& clips) {
  if (!state.antialias || path.shape == PaintShapeKind::kNone || HasShapeClips(clips)) {
    return false;
  }
  if (path.shape == PaintShapeKind::kCircle &&
      std::fabs(path.shape_radius[0] - path.shape_radius[1]) > 0.001f) {
    return false;
  }
  const Affine2D combined = AffineMultiply(state.transform, path.shape_transform);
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
  int clip_x0 = 0;
  int clip_y0 = 0;
  int clip_x1 = surface.width;
  int clip_y1 = surface.height;
  if (!clips.empty() &&
      !ComputeClipPixelScissor(clips, surface, &clip_x0, &clip_y0, &clip_x1, &clip_y1)) {
    return true;
  }
  const int x0 = std::max(clip_x0, static_cast<int>(std::floor(world.min_x)));
  const int y0 = std::max(clip_y0, static_cast<int>(std::floor(world.min_y)));
  const int x1 = std::min(clip_x1, static_cast<int>(std::ceil(world.max_x)));
  const int y1 = std::min(clip_y1, static_cast<int>(std::ceil(world.max_y)));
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
  const bool opaque_src_over = flat_fill && flat_color.a >= 1.0f && state.opacity >= 1.0f &&
                               state.blend == WY_BLEND_SRC_OVER && surface.overdraw == nullptr;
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
    float uniform_radius = -1.0f;
    if (path.shape == PaintShapeKind::kRoundedRect) {
      const float max_radius = std::min(path.shape_rect.w, path.shape_rect.h) * 0.5f;
      float raw_radius[4] = {0.0f, 0.0f, 0.0f, 0.0f};
      for (int corner = 0; corner < 4; ++corner) {
        const float clamped = std::clamp(path.shape_radius[corner], 0.0f, max_radius);
        raw_radius[corner] = clamped;
        corner_radius[corner] = std::max(0.0f, clamped - inset);
      }
      if (raw_radius[0] == raw_radius[1] && raw_radius[1] == raw_radius[2] &&
          raw_radius[2] == raw_radius[3]) {
        uniform_radius = raw_radius[0];
      }
    }
    auto apply_flat_coverage = [&](int x, int y, float coverage) {
      if (coverage <= 0.0f) {
        return;
      }
      Color color = flat_color;
      color.a *= coverage;
      uint8_t* pixel =
          surface.pixels + static_cast<size_t>(y) * surface.stride + static_cast<size_t>(x) * 4;
      const float source_alpha = Clamp01(color.a * state.opacity);
      if (source_alpha >= 1.0f) {
        pixel[0] = static_cast<uint8_t>(packed);
        pixel[1] = static_cast<uint8_t>(packed >> 8);
        pixel[2] = static_cast<uint8_t>(packed >> 16);
        pixel[3] = 255;
        return;
      }
      if (pixel[3] == 255) {
        const float blend_inverse = 1.0f - source_alpha;
        const float* byte_to_float = ByteToFloatTable();
        pixel[0] = static_cast<uint8_t>(
            Clamp01(flat_color.r * source_alpha + byte_to_float[pixel[0]] * blend_inverse) *
            255.0f);
        pixel[1] = static_cast<uint8_t>(
            Clamp01(flat_color.g * source_alpha + byte_to_float[pixel[1]] * blend_inverse) *
            255.0f);
        pixel[2] = static_cast<uint8_t>(
            Clamp01(flat_color.b * source_alpha + byte_to_float[pixel[2]] * blend_inverse) *
            255.0f);
        return;
      }
      BlendCoverage(surface, x, y, color, 1.0f, state.opacity, state.blend);
    };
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
        const float source_alpha = Clamp01(color.a * state.opacity);
        if (source_alpha >= 1.0f) {
          pixel[0] = static_cast<uint8_t>(packed);
          pixel[1] = static_cast<uint8_t>(packed >> 8);
          pixel[2] = static_cast<uint8_t>(packed >> 16);
          pixel[3] = 255;
          return;
        }
        if (pixel[3] == 255) {
          const float blend_inverse = 1.0f - source_alpha;
          const float* byte_to_float = ByteToFloatTable();
          pixel[0] = static_cast<uint8_t>(
              Clamp01(flat_color.r * source_alpha + byte_to_float[pixel[0]] * blend_inverse) *
              255.0f);
          pixel[1] = static_cast<uint8_t>(
              Clamp01(flat_color.g * source_alpha + byte_to_float[pixel[1]] * blend_inverse) *
              255.0f);
          pixel[2] = static_cast<uint8_t>(
              Clamp01(flat_color.b * source_alpha + byte_to_float[pixel[2]] * blend_inverse) *
              255.0f);
          return;
        }
      }
      BlendCoverage(surface, x, y, color, 1.0f, state.opacity, state.blend);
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
      if (!has_inner && opaque_src_over && uniform_radius >= 0.0f) {
        const float py = local_y - center_y;
        const float qy = std::fabs(py) - (half_h - uniform_radius);
        const float half_middle = half_w - uniform_radius;
        if (qy >= 0.0f && half_middle > 0.0f) {
          auto qx_at = [&](int px) {
            const float local_x = inv_x * (static_cast<float>(px) + 0.5f) + inverse.m[4];
            return std::fabs(local_x - center_x) - half_middle;
          };
          const double inv = static_cast<double>(inv_x);
          const double offset = static_cast<double>(inverse.m[4]);
          const double local_left =
              static_cast<double>(center_x) - static_cast<double>(half_middle);
          const double local_right =
              static_cast<double>(center_x) + static_cast<double>(half_middle);
          int middle_begin = static_cast<int>(std::floor((local_left - offset) / inv - 0.5 - 1.0));
          int middle_end = static_cast<int>(std::ceil((local_right - offset) / inv - 0.5 + 1.0));
          middle_begin = std::clamp(middle_begin, x0, x1 - 1);
          middle_end = std::clamp(middle_end, x0, x1 - 1);
          while (middle_begin <= middle_end && qx_at(middle_begin) > 0.0f) {
            ++middle_begin;
          }
          while (middle_end >= middle_begin && qx_at(middle_end) > 0.0f) {
            --middle_end;
          }
          if (middle_begin <= middle_end) {
            for (int x = x0; x < middle_begin; ++x) {
              const float local_x = inv_x * (static_cast<float>(x) + 0.5f) + inverse.m[4];
              draw_sdf_pixel(x, y, local_x, local_y);
            }
            const float middle_local_x =
                inv_x * (static_cast<float>(middle_begin) + 0.5f) + inverse.m[4];
            const float distance = rounded_distance(middle_local_x, local_y);
            const float coverage = std::clamp(0.5f - distance * scale_x, 0.0f, 1.0f);
            if (coverage >= 1.0f) {
              uint8_t* row = surface.pixels + static_cast<size_t>(y) * surface.stride;
              std::fill_n(reinterpret_cast<uint32_t*>(row + static_cast<size_t>(middle_begin) * 4),
                          static_cast<size_t>(middle_end - middle_begin + 1), packed);
            } else if (coverage > 0.0f) {
              for (int x = middle_begin; x <= middle_end; ++x) {
                apply_flat_coverage(x, y, coverage);
              }
            }
            for (int x = middle_end + 1; x < x1; ++x) {
              const float local_x = inv_x * (static_cast<float>(x) + 0.5f) + inverse.m[4];
              draw_sdf_pixel(x, y, local_x, local_y);
            }
            continue;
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
            BlendCoverage(surface, x, y, flat_color, 1.0f, state.opacity, state.blend);
          }
        } else {
          for (int x = inner_begin; x < inner_end; ++x) {
            const float local_x = inv_x * (static_cast<float>(x) + 0.5f) + inverse.m[4];
            float gradient_x = 0.0f;
            float gradient_y = 0.0f;
            AffineApply(path.shape_transform, local_x, local_y, &gradient_x, &gradient_y);
            const Color color = SampleGradient(path.gradient, gradient_x, gradient_y);
            BlendCoverage(surface, x, y, color, 1.0f, state.opacity, state.blend);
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
        const float source_alpha = Clamp01(color.a * state.opacity);
        if (source_alpha >= 1.0f) {
          pixel[0] = static_cast<uint8_t>(packed);
          pixel[1] = static_cast<uint8_t>(packed >> 8);
          pixel[2] = static_cast<uint8_t>(packed >> 16);
          pixel[3] = 255;
          continue;
        }
        if (pixel[3] == 255) {
          const float blend_inverse = 1.0f - source_alpha;
          const float* byte_to_float = ByteToFloatTable();
          pixel[0] = static_cast<uint8_t>(
              Clamp01(flat_color.r * source_alpha + byte_to_float[pixel[0]] * blend_inverse) *
              255.0f);
          pixel[1] = static_cast<uint8_t>(
              Clamp01(flat_color.g * source_alpha + byte_to_float[pixel[1]] * blend_inverse) *
              255.0f);
          pixel[2] = static_cast<uint8_t>(
              Clamp01(flat_color.b * source_alpha + byte_to_float[pixel[2]] * blend_inverse) *
              255.0f);
          continue;
        }
      }
      BlendCoverage(surface, x, y, color, 1.0f, state.opacity, state.blend);
    }
  }
  return true;
}

}  // namespace wenyi::software
