// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace wenyi::software {

void AddSegment(std::vector<Segment>& segments, float ax, float ay, float bx, float by) {
  if (std::fabs(ax - bx) <= 0.000001f && std::fabs(ay - by) <= 0.000001f) {
    return;
  }
  segments.push_back(Segment{ax, ay, bx, by});
}

void AppendRoundedRect(std::vector<Segment>& segments, wy_rect rect, float rx, float ry) {
  const float x0 = rect.x;
  const float y0 = rect.y;
  const float x1 = rect.x + rect.w;
  const float y1 = rect.y + rect.h;
  rx = std::clamp(rx, 0.0f, rect.w * 0.5f);
  ry = std::clamp(ry, 0.0f, rect.h * 0.5f);
  if (rx <= 0.0f || ry <= 0.0f) {
    AddSegment(segments, x0, y0, x1, y0);
    AddSegment(segments, x1, y0, x1, y1);
    AddSegment(segments, x1, y1, x0, y1);
    AddSegment(segments, x0, y1, x0, y0);
    return;
  }
  constexpr int kArcSteps = 8;
  constexpr float kPi = 3.14159265358979323846f;
  auto arc = [&](float cx, float cy, float start_angle, float radius_x, float radius_y) {
    float px = cx + std::cos(start_angle) * radius_x;
    float py = cy + std::sin(start_angle) * radius_y;
    for (int i = 1; i <= kArcSteps; ++i) {
      const float angle =
          start_angle + (kPi * 0.5f) * static_cast<float>(i) / static_cast<float>(kArcSteps);
      const float nx = cx + std::cos(angle) * radius_x;
      const float ny = cy + std::sin(angle) * radius_y;
      AddSegment(segments, px, py, nx, ny);
      px = nx;
      py = ny;
    }
  };
  AddSegment(segments, x0 + rx, y0, x1 - rx, y0);
  arc(x1 - rx, y0 + ry, -kPi * 0.5f, rx, ry);
  AddSegment(segments, x1, y0 + ry, x1, y1 - ry);
  arc(x1 - rx, y1 - ry, 0.0f, rx, ry);
  AddSegment(segments, x1 - rx, y1, x0 + rx, y1);
  arc(x0 + rx, y1 - ry, kPi * 0.5f, rx, ry);
  AddSegment(segments, x0, y1 - ry, x0, y0 + ry);
  arc(x0 + rx, y0 + ry, kPi, rx, ry);
}

void AppendCircle(std::vector<Segment>& segments, float cx, float cy, float rx, float ry) {
  constexpr int kSteps = 64;
  constexpr float kPi = 3.14159265358979323846f;
  float px = cx + rx;
  float py = cy;
  for (int i = 1; i <= kSteps; ++i) {
    const float angle = (kPi * 2.0f) * static_cast<float>(i) / static_cast<float>(kSteps);
    const float nx = cx + std::cos(angle) * rx;
    const float ny = cy + std::sin(angle) * ry;
    AddSegment(segments, px, py, nx, ny);
    px = nx;
    py = ny;
  }
}

void FlattenPath(const std::vector<PathVerb>& verbs, std::vector<Segment>& segments, bool stroke) {
  float cx = 0.0f;
  float cy = 0.0f;
  float sx = 0.0f;
  float sy = 0.0f;
  bool has_point = false;
  bool closed = false;

  auto close_contour = [&]() {
    if (has_point && !closed) {
      AddSegment(segments, cx, cy, sx, sy);
      cx = sx;
      cy = sy;
      closed = true;
    }
  };

  for (const PathVerb& verb : verbs) {
    switch (verb.kind) {
      case PathVerbKind::kMoveTo:
        if (has_point && !stroke) {
          close_contour();
        }
        cx = verb.values[0];
        cy = verb.values[1];
        sx = cx;
        sy = cy;
        has_point = true;
        closed = false;
        break;
      case PathVerbKind::kLineTo: {
        const float nx = verb.values[0];
        const float ny = verb.values[1];
        if (has_point) {
          AddSegment(segments, cx, cy, nx, ny);
        }
        cx = nx;
        cy = ny;
        has_point = true;
        closed = false;
        break;
      }
      case PathVerbKind::kQuadTo: {
        const float qx = verb.values[0];
        const float qy = verb.values[1];
        const float ex = verb.values[2];
        const float ey = verb.values[3];
        constexpr int kSteps = 16;
        float px = cx;
        float py = cy;
        for (int i = 1; i <= kSteps; ++i) {
          const float t = static_cast<float>(i) / static_cast<float>(kSteps);
          const float u = 1.0f - t;
          const float nx = u * u * cx + 2.0f * u * t * qx + t * t * ex;
          const float ny = u * u * cy + 2.0f * u * t * qy + t * t * ey;
          AddSegment(segments, px, py, nx, ny);
          px = nx;
          py = ny;
        }
        cx = ex;
        cy = ey;
        break;
      }
      case PathVerbKind::kCubicTo: {
        const float c1x = verb.values[0];
        const float c1y = verb.values[1];
        const float c2x = verb.values[2];
        const float c2y = verb.values[3];
        const float ex = verb.values[4];
        const float ey = verb.values[5];
        constexpr int kSteps = 24;
        float px = cx;
        float py = cy;
        for (int i = 1; i <= kSteps; ++i) {
          const float t = static_cast<float>(i) / static_cast<float>(kSteps);
          const float u = 1.0f - t;
          const float nx =
              u * u * u * cx + 3.0f * u * u * t * c1x + 3.0f * u * t * t * c2x + t * t * t * ex;
          const float ny =
              u * u * u * cy + 3.0f * u * u * t * c1y + 3.0f * u * t * t * c2y + t * t * t * ey;
          AddSegment(segments, px, py, nx, ny);
          px = nx;
          py = ny;
        }
        cx = ex;
        cy = ey;
        break;
      }
      case PathVerbKind::kClose:
        if (has_point) {
          AddSegment(segments, cx, cy, sx, sy);
          cx = sx;
          cy = sy;
          closed = true;
        }
        break;
      case PathVerbKind::kRect:
        if (has_point && !stroke) {
          close_contour();
        }
        AppendRoundedRect(segments, verb.rect, verb.radius, verb.radius_y);
        has_point = false;
        closed = true;
        break;
      case PathVerbKind::kCircle:
        if (has_point && !stroke) {
          close_contour();
        }
        AppendCircle(segments, verb.values[0], verb.values[1], verb.values[2], verb.values[2]);
        has_point = false;
        closed = true;
        break;
      case PathVerbKind::kEllipse:
        if (has_point && !stroke) {
          close_contour();
        }
        AppendCircle(segments, verb.values[0], verb.values[1], verb.values[2], verb.values[3]);
        has_point = false;
        closed = true;
        break;
    }
  }
  if (!stroke) {
    close_contour();
  }
}

bool PointInFill(float x, float y, const std::vector<Segment>& segments, wy_fill_rule rule) {
  int crossings = 0;
  int winding = 0;
  for (const Segment& segment : segments) {
    if ((segment.ay > y) == (segment.by > y)) {
      continue;
    }
    const float t = (y - segment.ay) / (segment.by - segment.ay);
    const float intersection = segment.ax + t * (segment.bx - segment.ax);
    if (intersection <= x) {
      continue;
    }
    ++crossings;
    winding += segment.by > segment.ay ? 1 : -1;
  }
  return rule == WY_FILL_EVENODD ? (crossings & 1) != 0 : winding != 0;
}

float PointSegmentDistance(float x, float y, const Segment& segment) {
  const float vx = segment.bx - segment.ax;
  const float vy = segment.by - segment.ay;
  const float length_sq = vx * vx + vy * vy;
  if (length_sq <= 0.000001f) {
    return std::hypot(x - segment.ax, y - segment.ay);
  }
  float t = ((x - segment.ax) * vx + (y - segment.ay) * vy) / length_sq;
  t = std::clamp(t, 0.0f, 1.0f);
  return std::hypot(x - (segment.ax + t * vx), y - (segment.ay + t * vy));
}

bool PointInSegmentRect(float x, float y, const Segment& segment, float half) {
  const float vx = segment.bx - segment.ax;
  const float vy = segment.by - segment.ay;
  const float length_sq = vx * vx + vy * vy;
  if (length_sq <= 0.000001f) {
    return false;
  }
  const float t = ((x - segment.ax) * vx + (y - segment.ay) * vy) / length_sq;
  if (t < 0.0f || t > 1.0f) {
    return false;
  }
  const float cross = (x - segment.ax) * vy - (y - segment.ay) * vx;
  return std::fabs(cross) <= half * std::sqrt(length_sq) + 0.000001f;
}

bool PointInTriangle(float x, float y, const Triangle& triangle) {
  auto edge = [](float ax, float ay, float bx, float by, float px, float py) {
    return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
  };
  const float area =
      edge(triangle.ax, triangle.ay, triangle.bx, triangle.by, triangle.cx, triangle.cy);
  if (std::fabs(area) <= 0.000001f) {
    return false;
  }
  const float e0 = edge(triangle.ax, triangle.ay, triangle.bx, triangle.by, x, y);
  const float e1 = edge(triangle.bx, triangle.by, triangle.cx, triangle.cy, x, y);
  const float e2 = edge(triangle.cx, triangle.cy, triangle.ax, triangle.ay, x, y);
  const bool negative = e0 < 0.0f || e1 < 0.0f || e2 < 0.0f;
  const bool positive = e0 > 0.0f || e1 > 0.0f || e2 > 0.0f;
  return !(negative && positive);
}

void Include(Bounds* bounds, float x, float y) {
  bounds->min_x = std::min(bounds->min_x, x);
  bounds->min_y = std::min(bounds->min_y, y);
  bounds->max_x = std::max(bounds->max_x, x);
  bounds->max_y = std::max(bounds->max_y, y);
}

Bounds SegmentBounds(const std::vector<Segment>& segments) {
  Bounds bounds;
  for (const Segment& segment : segments) {
    Include(&bounds, segment.ax, segment.ay);
    Include(&bounds, segment.bx, segment.by);
  }
  return bounds;
}

void TransformBounds(const Affine2D& transform, const Bounds& local, Bounds* out) {
  for (float x : {local.min_x, local.max_x}) {
    for (float y : {local.min_y, local.max_y}) {
      float tx = 0.0f;
      float ty = 0.0f;
      AffineApply(transform, x, y, &tx, &ty);
      Include(out, tx, ty);
    }
  }
}

bool InsideClips(const std::vector<Clip>& clips, float x, float y) {
  for (const Clip& clip : clips) {
    if (!PointInFill(x, y, clip.segments, clip.rule)) {
      return false;
    }
  }
  return true;
}

float Spread(float t, int32_t spread) {
  if (spread == WY_GRADIENT_REPEAT) {
    return t - std::floor(t);
  }
  if (spread == WY_GRADIENT_REFLECT) {
    const float value = std::fabs(t - std::floor(t));
    return value <= 0.5f ? value * 2.0f : (1.0f - value) * 2.0f;
  }
  return std::clamp(t, 0.0f, 1.0f);
}

Color SampleGradient(const PaintGradient& gradient, float x, float y) {
  if (gradient.stops.empty()) {
    return Color{};
  }
  float t = 0.0f;
  switch (gradient.type) {
    case WY_GRADIENT_RADIAL: {
      const float dx = x - gradient.start.x;
      const float dy = y - gradient.start.y;
      t = std::hypot(dx, dy) / gradient.radius;
      break;
    }
    case WY_GRADIENT_CONIC: {
      const float dx = x - gradient.start.x;
      const float dy = y - gradient.start.y;
      const float pi = 3.14159265358979323846f;
      t = (std::atan2(dy, dx) - gradient.angle) / (2.0f * pi);
      t -= std::floor(t);
      break;
    }
    case WY_GRADIENT_LINEAR:
    default: {
      const float dx = gradient.end.x - gradient.start.x;
      const float dy = gradient.end.y - gradient.start.y;
      const float length_sq = dx * dx + dy * dy;
      t = length_sq <= 0.000001f
              ? 0.0f
              : ((x - gradient.start.x) * dx + (y - gradient.start.y) * dy) / length_sq;
      break;
    }
  }
  t = Spread(t, gradient.spread);
  const auto& stops = gradient.stops;
  if (t <= stops.front().offset) {
    return FromWyColor(stops.front().color);
  }
  if (t >= stops.back().offset) {
    return FromWyColor(stops.back().color);
  }
  for (size_t i = 1; i < stops.size(); ++i) {
    if (t <= stops[i].offset) {
      const float span = stops[i].offset - stops[i - 1].offset;
      const float factor = span <= 0.000001f ? 0.0f : (t - stops[i - 1].offset) / span;
      const Color a = FromWyColor(stops[i - 1].color);
      const Color b = FromWyColor(stops[i].color);
      return Color{a.r + (b.r - a.r) * factor, a.g + (b.g - a.g) * factor,
                   a.b + (b.b - a.b) * factor, a.a + (b.a - a.a) * factor};
    }
  }
  return FromWyColor(stops.back().color);
}

bool PointInRoundedRect(float x, float y, wy_rect rect, const float radius[4]) {
  if (x < rect.x || x > rect.x + rect.w || y < rect.y || y > rect.y + rect.h) {
    return false;
  }
  const float max_radius = std::min(rect.w, rect.h) * 0.5f;
  const float tl = std::clamp(radius[0], 0.0f, max_radius);
  const float tr = std::clamp(radius[1], 0.0f, max_radius);
  const float br = std::clamp(radius[2], 0.0f, max_radius);
  const float bl = std::clamp(radius[3], 0.0f, max_radius);
  auto in_corner = [](float px, float py, float cx, float cy, float r) {
    if (r <= 0.0f) {
      return true;
    }
    const float dx = px - cx;
    const float dy = py - cy;
    return dx * dx + dy * dy <= r * r;
  };
  if (x < rect.x + tl && y < rect.y + tl) {
    return in_corner(x, y, rect.x + tl, rect.y + tl, tl);
  }
  if (x > rect.x + rect.w - tr && y < rect.y + tr) {
    return in_corner(x, y, rect.x + rect.w - tr, rect.y + tr, tr);
  }
  if (x > rect.x + rect.w - br && y > rect.y + rect.h - br) {
    return in_corner(x, y, rect.x + rect.w - br, rect.y + rect.h - br, br);
  }
  if (x < rect.x + bl && y > rect.y + rect.h - bl) {
    return in_corner(x, y, rect.x + bl, rect.y + rect.h - bl, bl);
  }
  return true;
}

float RoundedRectDistance(float x, float y, const wy_rect& rect, const float radius[4]) {
  const float center_x = rect.x + rect.w * 0.5f;
  const float center_y = rect.y + rect.h * 0.5f;
  const float px = x - center_x;
  const float py = y - center_y;
  const float half_w = rect.w * 0.5f;
  const float half_h = rect.h * 0.5f;
  const float corner =
      px < 0.0f ? (py < 0.0f ? radius[0] : radius[3]) : (py < 0.0f ? radius[1] : radius[2]);
  const float r = std::clamp(corner, 0.0f, std::min(half_w, half_h));
  const float qx = std::abs(px) - (half_w - r);
  const float qy = std::abs(py) - (half_h - r);
  const float outside_x = std::max(qx, 0.0f);
  const float outside_y = std::max(qy, 0.0f);
  return std::sqrt(outside_x * outside_x + outside_y * outside_y) +
         std::min(std::max(qx, qy), 0.0f) - r;
}

}  // namespace wenyi::software
