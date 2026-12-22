// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "wenyi/wenyi_components.h"

namespace wenyi {

// Pure, deterministic overlay placement input. All fields are sanitized before
// use: non-finite values fall back to zero (gap falls back to 4), negative
// extents/padding/arrow sizes clamp to zero, and out-of-range placements map to
// WY_POPUP_PLACEMENT_BOTTOM_START.
struct OverlayPlacementSpec {
  wy_rect viewport = {};
  wy_rect anchor = {};
  bool has_anchor = false;
  float width = 0.0f;
  float height = 0.0f;
  int32_t placement = WY_POPUP_PLACEMENT_BOTTOM_START;
  float offset_x = 0.0f;
  float offset_y = 0.0f;
  float collision_padding = 0.0f;
  float gap = 4.0f;
  float arrow_size = 0.0f;
  bool rtl = false;
  bool match_anchor_width = false;
};

struct OverlayPlacementSolution {
  wy_rect rect = {};
  wy_rect arrow = {};
  int32_t requested_placement = WY_POPUP_PLACEMENT_BOTTOM_START;
  int32_t resolved_placement = WY_POPUP_PLACEMENT_BOTTOM_START;
  uint32_t flags = 0;
};

inline bool SameOverlayPlacementSpec(const OverlayPlacementSpec& a, const OverlayPlacementSpec& b) {
  return a.viewport.x == b.viewport.x && a.viewport.y == b.viewport.y &&
         a.viewport.w == b.viewport.w && a.viewport.h == b.viewport.h && a.anchor.x == b.anchor.x &&
         a.anchor.y == b.anchor.y && a.anchor.w == b.anchor.w && a.anchor.h == b.anchor.h &&
         a.has_anchor == b.has_anchor && a.width == b.width && a.height == b.height &&
         a.placement == b.placement && a.offset_x == b.offset_x && a.offset_y == b.offset_y &&
         a.collision_padding == b.collision_padding && a.gap == b.gap &&
         a.arrow_size == b.arrow_size && a.rtl == b.rtl &&
         a.match_anchor_width == b.match_anchor_width;
}

namespace overlay_placement_detail {

inline float Coord(float value) {
  if (!std::isfinite(value)) {
    return 0.0f;
  }
  return std::clamp(value, -1000000.0f, 1000000.0f);
}

inline float Extent(float value) {
  if (!std::isfinite(value) || value <= 0.0f) {
    return 0.0f;
  }
  return std::min(value, 1000000.0f);
}

inline float Gap(float value) {
  if (!std::isfinite(value)) {
    return 4.0f;
  }
  return std::clamp(value, 0.0f, 1000000.0f);
}

inline int32_t MirrorForRtl(int32_t placement) {
  switch (placement) {
    case WY_POPUP_PLACEMENT_BOTTOM_START:
      return WY_POPUP_PLACEMENT_BOTTOM_END;
    case WY_POPUP_PLACEMENT_BOTTOM_END:
      return WY_POPUP_PLACEMENT_BOTTOM_START;
    case WY_POPUP_PLACEMENT_TOP_START:
      return WY_POPUP_PLACEMENT_TOP_END;
    case WY_POPUP_PLACEMENT_TOP_END:
      return WY_POPUP_PLACEMENT_TOP_START;
    case WY_POPUP_PLACEMENT_RIGHT_START:
      return WY_POPUP_PLACEMENT_LEFT_START;
    case WY_POPUP_PLACEMENT_RIGHT_END:
      return WY_POPUP_PLACEMENT_LEFT_END;
    case WY_POPUP_PLACEMENT_LEFT_START:
      return WY_POPUP_PLACEMENT_RIGHT_START;
    case WY_POPUP_PLACEMENT_LEFT_END:
      return WY_POPUP_PLACEMENT_RIGHT_END;
    case WY_POPUP_PLACEMENT_CENTER:
    default:
      return WY_POPUP_PLACEMENT_CENTER;
  }
}

inline int32_t OppositePlacement(int32_t placement) {
  switch (placement) {
    case WY_POPUP_PLACEMENT_BOTTOM_START:
      return WY_POPUP_PLACEMENT_TOP_START;
    case WY_POPUP_PLACEMENT_BOTTOM_END:
      return WY_POPUP_PLACEMENT_TOP_END;
    case WY_POPUP_PLACEMENT_TOP_START:
      return WY_POPUP_PLACEMENT_BOTTOM_START;
    case WY_POPUP_PLACEMENT_TOP_END:
      return WY_POPUP_PLACEMENT_BOTTOM_END;
    case WY_POPUP_PLACEMENT_RIGHT_START:
      return WY_POPUP_PLACEMENT_LEFT_START;
    case WY_POPUP_PLACEMENT_RIGHT_END:
      return WY_POPUP_PLACEMENT_LEFT_END;
    case WY_POPUP_PLACEMENT_LEFT_START:
      return WY_POPUP_PLACEMENT_RIGHT_START;
    case WY_POPUP_PLACEMENT_LEFT_END:
      return WY_POPUP_PLACEMENT_RIGHT_END;
    default:
      return placement;
  }
}

inline float ClampAxis(float value, float min_bound, float max_bound, float extent, bool* shifted) {
  const float upper = std::max(min_bound, max_bound - extent);
  const float clamped = std::clamp(value, min_bound, upper);
  if (clamped != value && shifted != nullptr) {
    *shifted = true;
  }
  return clamped;
}

inline float AxisOverflow(float value, float min_bound, float max_bound, float extent) {
  if (value < min_bound) {
    return min_bound - value;
  }
  const float high = value + extent;
  if (high > max_bound) {
    return high - max_bound;
  }
  return 0.0f;
}

}  // namespace overlay_placement_detail

inline OverlayPlacementSolution ComputeOverlayPlacement(const OverlayPlacementSpec& spec) {
  using namespace overlay_placement_detail;
  OverlayPlacementSolution solution;
  const float vx = Coord(spec.viewport.x);
  const float vy = Coord(spec.viewport.y);
  const float vw = Extent(spec.viewport.w);
  const float vh = Extent(spec.viewport.h);
  const float ax = spec.has_anchor ? Coord(spec.anchor.x) : 0.0f;
  const float ay = spec.has_anchor ? Coord(spec.anchor.y) : 0.0f;
  const float aw = spec.has_anchor ? Extent(spec.anchor.w) : 0.0f;
  const float ah = spec.has_anchor ? Extent(spec.anchor.h) : 0.0f;
  const float offset_x = Coord(spec.offset_x);
  const float offset_y = Coord(spec.offset_y);
  const float padding = Extent(spec.collision_padding);
  const float gap = Gap(spec.gap);
  const float arrow_size = Extent(spec.arrow_size);
  const int32_t requested = spec.placement >= WY_POPUP_PLACEMENT_BOTTOM_START &&
                                    spec.placement <= WY_POPUP_PLACEMENT_CENTER
                                ? spec.placement
                                : WY_POPUP_PLACEMENT_BOTTOM_START;
  solution.requested_placement = requested;
  int32_t placement = spec.rtl ? MirrorForRtl(requested) : requested;
  if (spec.rtl) {
    solution.flags |= WY_OVERLAY_PLACEMENT_FLAG_RTL;
  }

  float width = Extent(spec.width);
  const float height = Extent(spec.height);
  if (spec.match_anchor_width && spec.has_anchor) {
    width = aw;
    solution.flags |= WY_OVERLAY_PLACEMENT_FLAG_MATCH_WIDTH;
  }

  float left = vx + padding;
  float top = vy + padding;
  float right = std::max(vx, vx + vw - padding);
  float bottom = std::max(vy, vy + vh - padding);
  const bool collapsed_x = right < left;
  const bool collapsed_y = bottom < top;
  if (collapsed_x) {
    left = right = vx + vw * 0.5f;
  }
  if (collapsed_y) {
    top = bottom = vy + vh * 0.5f;
  }
  const float usable_w = std::max(0.0f, right - left);
  const float usable_h = std::max(0.0f, bottom - top);
  if (width > usable_w || height > usable_h || collapsed_x || collapsed_y) {
    solution.flags |= WY_OVERLAY_PLACEMENT_FLAG_CLAMPED;
  }

  auto place_at = [&](int32_t p, float* out_x, float* out_y) {
    switch (p) {
      case WY_POPUP_PLACEMENT_BOTTOM_END:
        *out_x = ax + aw - width;
        *out_y = ay + ah + gap;
        break;
      case WY_POPUP_PLACEMENT_TOP_START:
        *out_x = ax;
        *out_y = ay - gap - height;
        break;
      case WY_POPUP_PLACEMENT_TOP_END:
        *out_x = ax + aw - width;
        *out_y = ay - gap - height;
        break;
      case WY_POPUP_PLACEMENT_RIGHT_START:
        *out_x = ax + aw + gap;
        *out_y = ay;
        break;
      case WY_POPUP_PLACEMENT_RIGHT_END:
        *out_x = ax + aw + gap;
        *out_y = ay + ah - height;
        break;
      case WY_POPUP_PLACEMENT_LEFT_START:
        *out_x = ax - gap - width;
        *out_y = ay;
        break;
      case WY_POPUP_PLACEMENT_LEFT_END:
        *out_x = ax - gap - width;
        *out_y = ay + ah - height;
        break;
      case WY_POPUP_PLACEMENT_CENTER:
        *out_x = ax + (aw - width) * 0.5f;
        *out_y = ay + (ah - height) * 0.5f;
        break;
      case WY_POPUP_PLACEMENT_BOTTOM_START:
      default:
        *out_x = ax;
        *out_y = ay + ah + gap;
        break;
    }
  };

  float x = offset_x;
  float y = offset_y;
  if (spec.has_anchor) {
    place_at(placement, &x, &y);
    x += offset_x;
    y += offset_y;
    bool shifted_x = false;
    bool shifted_y = false;
    if (placement <= WY_POPUP_PLACEMENT_TOP_END) {
      const float preferred_overflow = AxisOverflow(y, top, bottom, height);
      if (preferred_overflow > 0.0f) {
        const int32_t opposite = OppositePlacement(placement);
        float candidate_x = 0.0f;
        float candidate_y = 0.0f;
        place_at(opposite, &candidate_x, &candidate_y);
        candidate_x += offset_x;
        candidate_y += offset_y;
        const float candidate_overflow = AxisOverflow(candidate_y, top, bottom, height);
        if (candidate_overflow < preferred_overflow) {
          x = candidate_x;
          y = candidate_y;
          placement = opposite;
          solution.flags |= WY_OVERLAY_PLACEMENT_FLAG_FLIPPED_Y;
        }
      }
      x = ClampAxis(x, left, right, width, &shifted_x);
      y = ClampAxis(y, top, bottom, height, &shifted_y);
    } else if (placement >= WY_POPUP_PLACEMENT_RIGHT_START &&
               placement <= WY_POPUP_PLACEMENT_LEFT_END) {
      const float preferred_overflow = AxisOverflow(x, left, right, width);
      if (preferred_overflow > 0.0f) {
        const int32_t opposite = OppositePlacement(placement);
        float candidate_x = 0.0f;
        float candidate_y = 0.0f;
        place_at(opposite, &candidate_x, &candidate_y);
        candidate_x += offset_x;
        candidate_y += offset_y;
        const float candidate_overflow = AxisOverflow(candidate_x, left, right, width);
        if (candidate_overflow < preferred_overflow) {
          x = candidate_x;
          y = candidate_y;
          placement = opposite;
          solution.flags |= WY_OVERLAY_PLACEMENT_FLAG_FLIPPED_X;
        }
      }
      y = ClampAxis(y, top, bottom, height, &shifted_y);
      x = ClampAxis(x, left, right, width, &shifted_x);
    } else {
      x = ClampAxis(x, left, right, width, &shifted_x);
      y = ClampAxis(y, top, bottom, height, &shifted_y);
    }
    if (shifted_x) {
      solution.flags |= WY_OVERLAY_PLACEMENT_FLAG_SHIFTED_X;
    }
    if (shifted_y) {
      solution.flags |= WY_OVERLAY_PLACEMENT_FLAG_SHIFTED_Y;
    }
  } else {
    bool shifted_x = false;
    bool shifted_y = false;
    x = ClampAxis(x, left, right, width, &shifted_x);
    y = ClampAxis(y, top, bottom, height, &shifted_y);
    if (shifted_x) {
      solution.flags |= WY_OVERLAY_PLACEMENT_FLAG_SHIFTED_X;
    }
    if (shifted_y) {
      solution.flags |= WY_OVERLAY_PLACEMENT_FLAG_SHIFTED_Y;
    }
    placement = requested;
    solution.flags |= WY_OVERLAY_PLACEMENT_FLAG_ANCHOR_POINT;
  }

  solution.resolved_placement = placement;
  solution.rect = wy_rect{x, y, width, height};

  if (arrow_size > 0.0f && spec.has_anchor && placement != WY_POPUP_PLACEMENT_CENTER) {
    const float size = std::min(arrow_size, std::min(width, height));
    if (size > 0.0f) {
      if (placement <= WY_POPUP_PLACEMENT_TOP_END) {
        const bool below = placement == WY_POPUP_PLACEMENT_BOTTOM_START ||
                           placement == WY_POPUP_PLACEMENT_BOTTOM_END;
        const float edge_y = below ? y : y + height - size;
        const float min_center = width >= size ? x + size * 0.5f : x + width * 0.5f;
        const float max_center = width >= size ? x + width - size * 0.5f : min_center;
        const float center = std::clamp(ax + aw * 0.5f, min_center, max_center);
        solution.arrow = wy_rect{center - size * 0.5f, edge_y, size, size};
      } else {
        const bool right_side = placement == WY_POPUP_PLACEMENT_RIGHT_START ||
                                placement == WY_POPUP_PLACEMENT_RIGHT_END;
        const float edge_x = right_side ? x : x + width - size;
        const float min_center = height >= size ? y + size * 0.5f : y + height * 0.5f;
        const float max_center = height >= size ? y + height - size * 0.5f : min_center;
        const float center = std::clamp(ay + ah * 0.5f, min_center, max_center);
        solution.arrow = wy_rect{edge_x, center - size * 0.5f, size, size};
      }
      solution.flags |= WY_OVERLAY_PLACEMENT_FLAG_ARROW;
    }
  }
  return solution;
}

}  // namespace wenyi
