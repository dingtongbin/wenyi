// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "gpu_draw_geometry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include "render/stroke_geometry.h"

namespace wenyi::gpu {
namespace {

constexpr float kPi = 3.14159265358979323846f;

float TargetNdcX(float world_x, const Target* target) {
  return (world_x - static_cast<float>(target->x)) / static_cast<float>(target->width) * 2.0f -
         1.0f;
}

float TargetNdcY(float world_y, const Target* target) {
  return 1.0f -
         (world_y - static_cast<float>(target->y)) / static_cast<float>(target->height) * 2.0f;
}

float ClipUCoordinate(float world_x, const Target* clip_target) {
  if (clip_target == nullptr || clip_target->width == 0 || clip_target->height == 0) {
    // The 1x1 white texture is sampled at its center; the fragment shaders
    // treat only [0,1] as a valid clip fetch.
    return 0.5f;
  }
  return (world_x - static_cast<float>(clip_target->x)) / static_cast<float>(clip_target->width);
}

float ClipVCoordinate(float world_y, const Target* clip_target) {
  if (clip_target == nullptr || clip_target->width == 0 || clip_target->height == 0) {
    return 0.5f;
  }
  return (world_y - static_cast<float>(clip_target->y)) / static_cast<float>(clip_target->height);
}

constexpr int kMaxCurveDepth = 16;
constexpr int kMaxCurveSegments = 4096;

float DistanceToSegment(float x, float y, float ax, float ay, float bx, float by) {
  const float dx = bx - ax;
  const float dy = by - ay;
  const float length_sq = dx * dx + dy * dy;
  if (length_sq <= 1.0e-12f) {
    return std::hypot(x - ax, y - ay);
  }
  const float t = std::clamp(((x - ax) * dx + (y - ay) * dy) / length_sq, 0.0f, 1.0f);
  return std::hypot(x - (ax + dx * t), y - (ay + dy * t));
}

template <typename AddPoint>
void AppendQuadraticAdaptive(float x0, float y0, float x1, float y1, float x2, float y2,
                             float tolerance, AddPoint&& add_point) {
  struct Task {
    float x0;
    float y0;
    float x1;
    float y1;
    float x2;
    float y2;
    int depth;
  };
  std::array<Task, kMaxCurveDepth + 4> stack;
  int stack_size = 1;
  stack[0] = Task{x0, y0, x1, y1, x2, y2, 0};
  int segments = 0;
  while (stack_size > 0) {
    const Task task = stack[--stack_size];
    const float flatness = DistanceToSegment(task.x1, task.y1, task.x0, task.y0, task.x2, task.y2);
    if (segments >= kMaxCurveSegments) {
      add_point(task.x2, task.y2);
      break;
    }
    if (flatness <= tolerance || task.depth >= kMaxCurveDepth) {
      add_point(task.x2, task.y2);
      ++segments;
      continue;
    }
    const float ax = (task.x0 + task.x1) * 0.5f;
    const float ay = (task.y0 + task.y1) * 0.5f;
    const float bx = (task.x1 + task.x2) * 0.5f;
    const float by = (task.y1 + task.y2) * 0.5f;
    const float mx = (ax + bx) * 0.5f;
    const float my = (ay + by) * 0.5f;
    const int depth = task.depth + 1;
    stack[stack_size++] = Task{mx, my, bx, by, task.x2, task.y2, depth};
    stack[stack_size++] = Task{task.x0, task.y0, ax, ay, mx, my, depth};
  }
}

template <typename AddPoint>
void AppendCubicAdaptive(float x0, float y0, float x1, float y1, float x2, float y2, float x3,
                         float y3, float tolerance, AddPoint&& add_point) {
  struct Task {
    float x0;
    float y0;
    float x1;
    float y1;
    float x2;
    float y2;
    float x3;
    float y3;
    int depth;
  };
  std::array<Task, kMaxCurveDepth + 4> stack;
  int stack_size = 1;
  stack[0] = Task{x0, y0, x1, y1, x2, y2, x3, y3, 0};
  int segments = 0;
  while (stack_size > 0) {
    const Task task = stack[--stack_size];
    const float flatness =
        std::max(DistanceToSegment(task.x1, task.y1, task.x0, task.y0, task.x3, task.y3),
                 DistanceToSegment(task.x2, task.y2, task.x0, task.y0, task.x3, task.y3));
    if (segments >= kMaxCurveSegments) {
      add_point(task.x3, task.y3);
      break;
    }
    if (flatness <= tolerance || task.depth >= kMaxCurveDepth) {
      add_point(task.x3, task.y3);
      ++segments;
      continue;
    }
    const float ax = (task.x0 + task.x1) * 0.5f;
    const float ay = (task.y0 + task.y1) * 0.5f;
    const float bx = (task.x1 + task.x2) * 0.5f;
    const float by = (task.y1 + task.y2) * 0.5f;
    const float cx = (task.x2 + task.x3) * 0.5f;
    const float cy = (task.y2 + task.y3) * 0.5f;
    const float abx = (ax + bx) * 0.5f;
    const float aby = (ay + by) * 0.5f;
    const float bcx = (bx + cx) * 0.5f;
    const float bcy = (by + cy) * 0.5f;
    const float mx = (abx + bcx) * 0.5f;
    const float my = (aby + bcy) * 0.5f;
    const int depth = task.depth + 1;
    stack[stack_size++] = Task{mx, my, bcx, bcy, cx, cy, task.x3, task.y3, depth};
    stack[stack_size++] = Task{task.x0, task.y0, ax, ay, abx, aby, mx, my, depth};
  }
}

// The software supersampled reference flattens every quadratic with 16 uniform
// chords and every cubic with 24 uniform chords. The GPU path starts from the
// same uniform vertices so ordinary UI curves rasterize the identical
// polyline; intervals whose control-polygon flatness can exceed the physical
// pixel tolerance are adaptively refined instead of losing accuracy on large
// high-DPI curves.
template <typename AddPoint>
void AppendQuadratic(float x0, float y0, float x1, float y1, float x2, float y2, float tolerance,
                     AddPoint&& add_point) {
  constexpr int kSteps = 16;
  float prev_x = x0;
  float prev_y = y0;
  for (int index = 1; index <= kSteps; ++index) {
    const float t0 = static_cast<float>(index - 1) / static_cast<float>(kSteps);
    const float t1 = static_cast<float>(index) / static_cast<float>(kSteps);
    const float u = 1.0f - t1;
    const float ex = u * u * x0 + 2.0f * u * t1 * x1 + t1 * t1 * x2;
    const float ey = u * u * y0 + 2.0f * u * t1 * y1 + t1 * t1 * y2;
    const float u0 = 1.0f - t0;
    const float dx0 = 2.0f * (u0 * (x1 - x0) + t0 * (x2 - x1));
    const float dy0 = 2.0f * (u0 * (y1 - y0) + t0 * (y2 - y1));
    const float dt = t1 - t0;
    const float cx = prev_x + 0.5f * dt * dx0;
    const float cy = prev_y + 0.5f * dt * dy0;
    const float flatness = DistanceToSegment(cx, cy, prev_x, prev_y, ex, ey);
    // A quadratic deviates from its chord by at most half its control-point
    // distance, so this keeps the physical error within tolerance while
    // preserving the reference vertices whenever they are already accurate.
    if (flatness * 0.5f <= tolerance) {
      add_point(ex, ey);
    } else {
      AppendQuadraticAdaptive(prev_x, prev_y, cx, cy, ex, ey, tolerance, add_point);
    }
    prev_x = ex;
    prev_y = ey;
  }
}

template <typename AddPoint>
void AppendCubic(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3,
                 float tolerance, AddPoint&& add_point) {
  constexpr int kSteps = 24;
  float prev_x = x0;
  float prev_y = y0;
  for (int index = 1; index <= kSteps; ++index) {
    const float t0 = static_cast<float>(index - 1) / static_cast<float>(kSteps);
    const float t1 = static_cast<float>(index) / static_cast<float>(kSteps);
    const float t = t1;
    const float u = 1.0f - t;
    const float ex =
        u * u * u * x0 + 3.0f * u * u * t * x1 + 3.0f * u * t * t * x2 + t * t * t * x3;
    const float ey =
        u * u * u * y0 + 3.0f * u * u * t * y1 + 3.0f * u * t * t * y2 + t * t * t * y3;
    const float u0 = 1.0f - t0;
    const float dx0 =
        3.0f * (u0 * u0 * (x1 - x0) + 2.0f * u0 * t0 * (x2 - x1) + t0 * t0 * (x3 - x2));
    const float dy0 =
        3.0f * (u0 * u0 * (y1 - y0) + 2.0f * u0 * t0 * (y2 - y1) + t0 * t0 * (y3 - y2));
    const float u1 = 1.0f - t1;
    const float dx1 =
        3.0f * (u1 * u1 * (x1 - x0) + 2.0f * u1 * t1 * (x2 - x1) + t1 * t1 * (x3 - x2));
    const float dy1 =
        3.0f * (u1 * u1 * (y1 - y0) + 2.0f * u1 * t1 * (y2 - y1) + t1 * t1 * (y3 - y2));
    const float dt = t1 - t0;
    const float c1x = prev_x + dt * dx0 / 3.0f;
    const float c1y = prev_y + dt * dy0 / 3.0f;
    const float c2x = ex - dt * dx1 / 3.0f;
    const float c2y = ey - dt * dy1 / 3.0f;
    const float flatness = std::max(DistanceToSegment(c1x, c1y, prev_x, prev_y, ex, ey),
                                    DistanceToSegment(c2x, c2y, prev_x, prev_y, ex, ey));
    // A cubic deviates from its chord by at most 3/4 of the largest
    // control-point distance, so the base reference vertices are kept whenever
    // their worst-case physical error is already within tolerance.
    if (flatness * 0.75f <= tolerance) {
      add_point(ex, ey);
    } else {
      AppendCubicAdaptive(prev_x, prev_y, c1x, c1y, c2x, c2y, ex, ey, tolerance, add_point);
    }
    prev_x = ex;
    prev_y = ey;
  }
}

template <typename AddPoint>
void AppendArc(float cx, float cy, float rx, float ry, float start_angle, float sweep, int count,
               bool include_start, AddPoint&& add_point) {
  if (rx <= 0.0f || ry <= 0.0f || sweep == 0.0f || count <= 0) {
    return;
  }
  const int first = include_start ? 0 : 1;
  for (int index = first; index <= count; ++index) {
    const float angle = start_angle + sweep * static_cast<float>(index) / static_cast<float>(count);
    add_point(cx + std::cos(angle) * rx, cy + std::sin(angle) * ry);
  }
}

void AppendSegment(std::vector<GpuSegment>* segments, Bounds* bounds, float ax, float ay, float bx,
                   float by, uint32_t flags) {
  if (segments == nullptr || bounds == nullptr) {
    return;
  }
  if (!std::isfinite(ax) || !std::isfinite(ay) || !std::isfinite(bx) || !std::isfinite(by)) {
    return;
  }
  GpuSegment segment = {};
  segment.a[0] = ax;
  segment.a[1] = ay;
  segment.a[2] = static_cast<float>(flags);
  segment.b[0] = bx;
  segment.b[1] = by;
  segments->push_back(segment);
  bounds->Include(ax, ay);
  bounds->Include(bx, by);
}

// Encodes the shared exact stroke geometry as GPU primitives. a.z is the
// primitive kind (0 = butt-ended segment rectangle, 1 = circle, 2 = triangle);
// a.w carries the segment half width or circle radius. The path fragment shader
// evaluates the union of these primitives exactly.
bool EncodeStrokeGeometry(const wenyi::StrokeGeometry& geometry, float half,
                          std::vector<GpuSegment>* segments, Bounds* bounds) {
  if (segments == nullptr || bounds == nullptr) {
    return false;
  }
  for (const wenyi::Segment& rect : geometry.segments) {
    GpuSegment segment = {};
    segment.a[0] = rect.ax;
    segment.a[1] = rect.ay;
    segment.a[2] = 0.0f;
    segment.a[3] = half;
    segment.b[0] = rect.bx;
    segment.b[1] = rect.by;
    segments->push_back(segment);
    IncludePrimitiveBounds(bounds, rect.ax, rect.ay, half);
    IncludePrimitiveBounds(bounds, rect.bx, rect.by, half);
  }
  for (const wenyi::Circle& circle : geometry.circles) {
    GpuSegment segment = {};
    segment.a[0] = circle.x;
    segment.a[1] = circle.y;
    segment.a[2] = 1.0f;
    segment.a[3] = circle.r;
    segments->push_back(segment);
    IncludePrimitiveBounds(bounds, circle.x, circle.y, circle.r);
  }
  for (const wenyi::Triangle& triangle : geometry.triangles) {
    GpuSegment segment = {};
    segment.a[0] = triangle.ax;
    segment.a[1] = triangle.ay;
    segment.a[2] = 2.0f;
    segment.b[0] = triangle.bx;
    segment.b[1] = triangle.by;
    segment.b[2] = triangle.cx;
    segment.b[3] = triangle.cy;
    segments->push_back(segment);
    bounds->Include(triangle.ax, triangle.ay);
    bounds->Include(triangle.bx, triangle.by);
    bounds->Include(triangle.cx, triangle.cy);
  }
  return !segments->empty();
}

void FlattenPath(const std::vector<PathVerb>& verbs, bool fill, float tolerance,
                 std::vector<PathPoint>* points, std::vector<PathContourRange>* contours,
                 Bounds* bounds) {
  if (points == nullptr || contours == nullptr || bounds == nullptr) {
    return;
  }
  points->clear();
  contours->clear();
  uint32_t current_begin = 0;
  uint32_t current_length = 0;
  bool current_active = false;
  bool current_closed = false;
  const auto begin_contour = [&](float x, float y) {
    current_begin = static_cast<uint32_t>(points->size());
    current_length = 0;
    current_closed = false;
    current_active = true;
    points->push_back(PathPoint{x, y});
    current_length = 1;
    bounds->Include(x, y);
  };
  const auto add_point = [&](float x, float y) {
    if (!current_active) {
      begin_contour(x, y);
      return;
    }
    points->push_back(PathPoint{x, y});
    ++current_length;
    bounds->Include(x, y);
  };
  const auto close_contour = [&](bool fill_contour) {
    if (!current_active) {
      return;
    }
    if (fill_contour && current_length > 2 && !current_closed) {
      const PathPoint first = (*points)[current_begin];
      const PathPoint last = points->back();
      if (first.x != last.x || first.y != last.y) {
        points->push_back(first);
        ++current_length;
      }
      current_closed = true;
    }
    contours->push_back(PathContourRange{current_begin, current_length, current_closed});
    current_active = false;
    current_length = 0;
    current_closed = false;
  };
  for (const PathVerb& verb : verbs) {
    switch (verb.kind) {
      case PathVerbKind::kMoveTo:
        close_contour(fill);
        begin_contour(verb.values[0], verb.values[1]);
        break;
      case PathVerbKind::kLineTo:
        add_point(verb.values[0], verb.values[1]);
        break;
      case PathVerbKind::kQuadTo: {
        if (!current_active) {
          begin_contour(verb.values[0], verb.values[1]);
        }
        const PathPoint last = points->back();
        AppendQuadratic(last.x, last.y, verb.values[0], verb.values[1], verb.values[2],
                        verb.values[3], tolerance, add_point);
        break;
      }
      case PathVerbKind::kCubicTo: {
        if (!current_active) {
          begin_contour(verb.values[0], verb.values[1]);
        }
        const PathPoint last = points->back();
        AppendCubic(last.x, last.y, verb.values[0], verb.values[1], verb.values[2], verb.values[3],
                    verb.values[4], verb.values[5], tolerance, add_point);
        break;
      }
      case PathVerbKind::kClose:
        close_contour(true);
        break;
      case PathVerbKind::kRect: {
        close_contour(fill);
        const wy_rect rect = verb.rect;
        const float rx = std::clamp(std::max(0.0f, verb.radius), 0.0f, rect.w * 0.5f);
        const float ry = std::clamp(verb.radius_y > 0.0f ? verb.radius_y : rx, 0.0f, rect.h * 0.5f);
        if (rx > 0.0f && ry > 0.0f) {
          const float x0 = rect.x;
          const float y0 = rect.y;
          const float x1 = rect.x + rect.w;
          const float y1 = rect.y + rect.h;
          begin_contour(x0 + rx, y0);
          add_point(x1 - rx, y0);
          AppendArc(x1 - rx, y0 + ry, rx, ry, -kPi * 0.5f, kPi * 0.5f, 8, false, add_point);
          add_point(x1, y1 - ry);
          AppendArc(x1 - rx, y1 - ry, rx, ry, 0.0f, kPi * 0.5f, 8, false, add_point);
          add_point(x0 + rx, y1);
          AppendArc(x0 + rx, y1 - ry, rx, ry, kPi * 0.5f, kPi * 0.5f, 8, false, add_point);
          add_point(x0, y0 + ry);
          AppendArc(x0 + rx, y0 + ry, rx, ry, kPi, kPi * 0.5f, 8, false, add_point);
          close_contour(true);
        } else {
          begin_contour(rect.x, rect.y);
          add_point(rect.x + rect.w, rect.y);
          add_point(rect.x + rect.w, rect.y + rect.h);
          add_point(rect.x, rect.y + rect.h);
          close_contour(true);
        }
        break;
      }
      case PathVerbKind::kCircle:
      case PathVerbKind::kEllipse: {
        close_contour(fill);
        const float cx = verb.values[0];
        const float cy = verb.values[1];
        const float rx = std::max(0.0f, verb.values[2]);
        const float ry = verb.kind == PathVerbKind::kEllipse ? std::max(0.0f, verb.values[3]) : rx;
        if (rx > 0.0f && ry > 0.0f) {
          begin_contour(cx + rx, cy);
          AppendArc(cx, cy, rx, ry, 0.0f, 2.0f * kPi, 64, false, add_point);
          close_contour(true);
        }
        break;
      }
    }
  }
  close_contour(fill);
  for (const PathPoint& point : *points) {
    bounds->Include(point.x, point.y);
  }
}

void AppendContourSegments(const std::vector<PathPoint>& points, const PathContourRange& contour,
                           std::vector<GpuSegment>* segments, Bounds* bounds, uint32_t start_flags,
                           uint32_t end_flags) {
  if (contour.length < 2) {
    return;
  }
  for (uint32_t index = 1; index < contour.length; ++index) {
    uint32_t flags = 0;
    if (index == 1) {
      flags |= start_flags;
    }
    if (index + 1 == contour.length) {
      flags |= end_flags;
    }
    const PathPoint& previous = points[contour.begin + index - 1];
    const PathPoint& current = points[contour.begin + index];
    AppendSegment(segments, bounds, previous.x, previous.y, current.x, current.y, flags);
  }
}

}  // namespace

void IncludePrimitiveBounds(Bounds* bounds, float x, float y, float margin) {
  if (bounds == nullptr) {
    return;
  }
  bounds->Include(x - margin, y - margin);
  bounds->Include(x + margin, y + margin);
}

float MaxTransformScale(const Affine2D& transform) {
  // Largest singular value of [[m0, m2], [m1, m3]].
  const float a = transform.m[0] * transform.m[0] + transform.m[1] * transform.m[1];
  const float b = transform.m[2] * transform.m[2] + transform.m[3] * transform.m[3];
  const float dot = transform.m[0] * transform.m[2] + transform.m[1] * transform.m[3];
  const float mean = (a + b) * 0.5f;
  const float spread = std::sqrt(std::max(0.0f, (a - b) * (a - b) * 0.25f + dot * dot));
  return std::sqrt(std::max(0.0f, mean + spread));
}

namespace {

bool SamePoint(float ax, float ay, float bx, float by) {
  return std::fabs(ax - bx) <= 0.001f && std::fabs(ay - by) <= 0.001f;
}

}  // namespace

// Round joins and caps make a stroke exactly the union of capsules around its
// flattened centerline segments, so the fragment shader can evaluate one true
// signed distance instead of a min of overlapping primitive distances (whose
// internal butt ends otherwise cut coverage inside the stroke). Miter and
// bevel joins diverge from round joins by O(half_width * turn_angle^2), so the
// same capsule field is also safe for closed or round-capped strokes whose
// joins are nearly collinear; sharp-corner joins keep the exact primitive
// union, and non-round caps on open contours keep it as well.
bool StrokeUsesCapsuleCoverage(const PaintPath& path, const std::vector<GpuSegment>& segments) {
  if (!path.stroke) {
    return false;
  }
  constexpr float kSmoothJoinRadians = 0.34906585f;  // 20 degrees
  bool have_segment = false;
  bool all_closed = true;
  bool smooth_joins = true;
  float chain_start_x = 0.0f;
  float chain_start_y = 0.0f;
  float prev_end_x = 0.0f;
  float prev_end_y = 0.0f;
  float prev_dir_x = 0.0f;
  float prev_dir_y = 0.0f;
  bool prev_has_dir = false;
  for (const GpuSegment& segment : segments) {
    if (static_cast<int>(segment.a[2]) != 0) {
      continue;
    }
    const float ax = segment.a[0];
    const float ay = segment.a[1];
    const float bx = segment.b[0];
    const float by = segment.b[1];
    if (!have_segment) {
      chain_start_x = ax;
      chain_start_y = ay;
      have_segment = true;
    } else if (!SamePoint(prev_end_x, prev_end_y, ax, ay)) {
      if (!SamePoint(prev_end_x, prev_end_y, chain_start_x, chain_start_y)) {
        all_closed = false;
      }
      chain_start_x = ax;
      chain_start_y = ay;
      prev_has_dir = false;
    } else if (prev_has_dir) {
      const float dx = bx - ax;
      const float dy = by - ay;
      const float len = std::hypot(dx, dy);
      if (len > 1.0e-6f) {
        const float nx = dx / len;
        const float ny = dy / len;
        const float dot = std::clamp(prev_dir_x * nx + prev_dir_y * ny, -1.0f, 1.0f);
        if (std::acos(dot) > kSmoothJoinRadians) {
          smooth_joins = false;
        }
      }
    }
    const float dx = bx - ax;
    const float dy = by - ay;
    const float len = std::hypot(dx, dy);
    if (len > 1.0e-6f) {
      prev_dir_x = dx / len;
      prev_dir_y = dy / len;
      prev_has_dir = true;
    } else {
      prev_has_dir = false;
    }
    prev_end_x = bx;
    prev_end_y = by;
  }
  if (!have_segment) {
    return false;
  }
  if (!SamePoint(prev_end_x, prev_end_y, chain_start_x, chain_start_y)) {
    all_closed = false;
  }
  const bool round_caps = path.cap == WY_CAP_ROUND;
  if (!round_caps && !all_closed) {
    return false;
  }
  if (path.join == WY_JOIN_ROUND) {
    return true;
  }
  return smooth_joins;
}

bool BuildPathGeometryWithScratch(const std::vector<PathVerb>& verbs, const PaintPath& path,
                                  float device_scale, std::vector<GpuSegment>* segments,
                                  Bounds* bounds, std::vector<PathPoint>* points,
                                  std::vector<PathContourRange>* contours) {
  if (segments == nullptr || bounds == nullptr || points == nullptr || contours == nullptr) {
    return false;
  }
  const float scale = std::max(device_scale, 1.0e-4f);
  const float tolerance = std::max(kMaxCurveDeviationPixels / scale, 1.0e-5f);
  const bool fill = !path.stroke;
  FlattenPath(verbs, fill, tolerance, points, contours, bounds);
  if (path.stroke) {
    std::vector<wenyi::Segment> flatten;
    for (const PathContourRange& contour : *contours) {
      for (uint32_t index = 1; index < contour.length; ++index) {
        const PathPoint& previous = (*points)[contour.begin + index - 1];
        const PathPoint& current = (*points)[contour.begin + index];
        flatten.push_back(wenyi::Segment{previous.x, previous.y, current.x, current.y});
      }
    }
    const float half = std::max(0.25f, path.stroke_width * 0.5f);
    const wenyi::StrokeGeometry geometry = wenyi::BuildStrokeGeometry(path, flatten);
    if (!EncodeStrokeGeometry(geometry, half, segments, bounds)) {
      return false;
    }
    if (StrokeUsesCapsuleCoverage(path, *segments)) {
      // Capsule coverage reads only centerline segments; discard join/cap
      // circles and wedges so the fragment loop sees one primitive per chord.
      segments->erase(std::remove_if(segments->begin(), segments->end(),
                                     [](const GpuSegment& segment) {
                                       return static_cast<int>(segment.a[2]) != 0;
                                     }),
                      segments->end());
    }
    return !segments->empty();
  }
  for (const PathContourRange& contour : *contours) {
    AppendContourSegments(*points, contour, segments, bounds, 0, 0);
  }
  return !segments->empty();
}

bool BuildPathGeometry(const std::vector<PathVerb>& verbs, const PaintPath& path,
                       float device_scale, std::vector<GpuSegment>* segments, Bounds* bounds) {
  std::vector<PathPoint> points;
  std::vector<PathContourRange> contours;
  return BuildPathGeometryWithScratch(verbs, path, device_scale, segments, bounds, &points,
                                      &contours);
}

bool ResolvePathGeometryCached(GpuState& state, uint64_t key, bool cacheable,
                               const std::vector<PathVerb>& verbs, const PaintPath& path,
                               float device_scale, std::vector<GpuSegment>* scratch,
                               const std::vector<GpuSegment>** segments, Bounds* bounds) {
  if (scratch == nullptr || segments == nullptr || bounds == nullptr) {
    return false;
  }
  *segments = nullptr;
  if (cacheable) {
    const auto hit = state.path_geometry_cache.find(key);
    if (hit != state.path_geometry_cache.end() && hit->second.valid &&
        std::fabs(hit->second.device_scale - device_scale) <= 1.0e-5f) {
      bounds->Include(hit->second.min_x, hit->second.min_y);
      bounds->Include(hit->second.max_x, hit->second.max_y);
      ++state.path_geometry_cache_hits;
      *segments = &hit->second.segments;
      return !hit->second.segments.empty();
    }
  }
  scratch->clear();
  *bounds = Bounds{};
  if (!BuildPathGeometryWithScratch(verbs, path, device_scale, scratch, bounds,
                                    &state.frame_scratch.path_flatten_points,
                                    &state.frame_scratch.path_flatten_contours)) {
    ++state.path_geometry_cache_misses;
    return false;
  }
  ++state.path_geometry_cache_misses;
  if (cacheable && bounds->valid()) {
    constexpr size_t kMaxCachedCommands = 1024;
    if (state.path_geometry_cache.size() >= kMaxCachedCommands) {
      state.path_geometry_cache.clear();
    }
    PathGeometryCacheEntry entry;
    entry.segments = *scratch;
    entry.min_x = bounds->min_x;
    entry.min_y = bounds->min_y;
    entry.max_x = bounds->max_x;
    entry.max_y = bounds->max_y;
    entry.device_scale = device_scale;
    entry.valid = true;
    state.path_geometry_cache.insert_or_assign(key, std::move(entry));
  }
  *segments = scratch;
  return true;
}

bool BuildPathGeometryCached(GpuState& state, uint64_t key, bool cacheable,
                             const std::vector<PathVerb>& verbs, const PaintPath& path,
                             float device_scale, std::vector<GpuSegment>* segments,
                             Bounds* bounds) {
  if (segments == nullptr || bounds == nullptr) {
    return false;
  }
  const std::vector<GpuSegment>* resolved = nullptr;
  const bool built = ResolvePathGeometryCached(state, key, cacheable, verbs, path, device_scale,
                                               segments, &resolved, bounds);
  if (resolved != nullptr && resolved != segments) {
    *segments = *resolved;
  }
  return built;
}

void AppendVertex(std::vector<Vertex>* vertices, const Target* target, float world_x, float world_y,
                  float u, float v, const Color& color, float local_x, float local_y, int width,
                  int height, const wy_rect* screen_uv_rect, const Target* clip_target) {
  if (vertices == nullptr || target == nullptr || target->width == 0 || target->height == 0 ||
      width <= 0 || height <= 0) {
    return;
  }
  Vertex vertex;
  vertex.x = TargetNdcX(world_x, target);
  vertex.y = TargetNdcY(world_y, target);
  vertex.u = u;
  vertex.v = v;
  vertex.r = color.r;
  vertex.g = color.g;
  vertex.b = color.b;
  vertex.a = color.a;
  vertex.lx = local_x;
  vertex.ly = local_y;
  if (screen_uv_rect != nullptr) {
    vertex.su = (world_x - screen_uv_rect->x) / screen_uv_rect->w;
    vertex.sv = (world_y - screen_uv_rect->y) / screen_uv_rect->h;
  } else {
    vertex.su = world_x / static_cast<float>(width);
    vertex.sv = world_y / static_cast<float>(height);
  }
  vertex.cu = ClipUCoordinate(world_x, clip_target);
  vertex.cv = ClipVCoordinate(world_y, clip_target);
  vertices->push_back(vertex);
}

void AppendQuadVertices(std::vector<Vertex>* vertices, const Target* target,
                        const Affine2D& transform, float x0, float y0, float x1, float y1, float u0,
                        float v0, float u1, float v1, const Color& color, int width, int height,
                        const wy_rect* screen_uv_rect, const Target* clip_target) {
  float ax = 0.0f;
  float ay = 0.0f;
  float bx = 0.0f;
  float by = 0.0f;
  float cx = 0.0f;
  float cy = 0.0f;
  float dx = 0.0f;
  float dy = 0.0f;
  AffineApply(transform, x0, y0, &ax, &ay);
  AffineApply(transform, x1, y0, &bx, &by);
  AffineApply(transform, x1, y1, &cx, &cy);
  AffineApply(transform, x0, y1, &dx, &dy);
  AppendVertex(vertices, target, ax, ay, u0, v0, color, x0, y0, width, height, screen_uv_rect,
               clip_target);
  AppendVertex(vertices, target, bx, by, u1, v0, color, x1, y0, width, height, screen_uv_rect,
               clip_target);
  AppendVertex(vertices, target, cx, cy, u1, v1, color, x1, y1, width, height, screen_uv_rect,
               clip_target);
  AppendVertex(vertices, target, ax, ay, u0, v0, color, x0, y0, width, height, screen_uv_rect,
               clip_target);
  AppendVertex(vertices, target, cx, cy, u1, v1, color, x1, y1, width, height, screen_uv_rect,
               clip_target);
  AppendVertex(vertices, target, dx, dy, u0, v1, color, x0, y1, width, height, screen_uv_rect,
               clip_target);
}

void AppendWorldQuad(std::vector<Vertex>* vertices, const Target* target, float x0, float y0,
                     float x1, float y1, const Color& color, int width, int height,
                     const wy_rect* screen_uv_rect, const Target* clip_target) {
  AppendVertex(vertices, target, x0, y0, 0.0f, 0.0f, color, 0.0f, 0.0f, width, height,
               screen_uv_rect, clip_target);
  AppendVertex(vertices, target, x1, y0, 1.0f, 0.0f, color, 1.0f, 0.0f, width, height,
               screen_uv_rect, clip_target);
  AppendVertex(vertices, target, x1, y1, 1.0f, 1.0f, color, 1.0f, 1.0f, width, height,
               screen_uv_rect, clip_target);
  AppendVertex(vertices, target, x0, y0, 0.0f, 0.0f, color, 0.0f, 0.0f, width, height,
               screen_uv_rect, clip_target);
  AppendVertex(vertices, target, x1, y1, 1.0f, 1.0f, color, 1.0f, 1.0f, width, height,
               screen_uv_rect, clip_target);
  AppendVertex(vertices, target, x0, y1, 0.0f, 1.0f, color, 0.0f, 1.0f, width, height,
               screen_uv_rect, clip_target);
}

RectBatchInstance BuildRectBatchInstance(const Target* target, const Affine2D& transform, float x0,
                                         float y0, float x1, float y1, const Color& color,
                                         float opacity, float aa, const Target* clip_target,
                                         const wy_rect& rect, const float radii[4],
                                         float* bounds_min_x, float* bounds_min_y,
                                         float* bounds_max_x, float* bounds_max_y) {
  RectBatchInstance instance{};
  if (bounds_min_x != nullptr) {
    *bounds_min_x = 0.0f;
  }
  if (bounds_min_y != nullptr) {
    *bounds_min_y = 0.0f;
  }
  if (bounds_max_x != nullptr) {
    *bounds_max_x = 0.0f;
  }
  if (bounds_max_y != nullptr) {
    *bounds_max_y = 0.0f;
  }
  if (target == nullptr || target->width == 0 || target->height == 0) {
    return instance;
  }
  float ax = 0.0f;
  float ay = 0.0f;
  float bx = 0.0f;
  float by = 0.0f;
  float cx = 0.0f;
  float cy = 0.0f;
  float dx = 0.0f;
  float dy = 0.0f;
  AffineApply(transform, x0, y0, &ax, &ay);
  AffineApply(transform, x1, y0, &bx, &by);
  AffineApply(transform, x1, y1, &cx, &cy);
  AffineApply(transform, x0, y1, &dx, &dy);
  const float ndc_ax = TargetNdcX(ax, target);
  const float ndc_ay = TargetNdcY(ay, target);
  const float ndc_bx = TargetNdcX(bx, target);
  const float ndc_by = TargetNdcY(by, target);
  const float ndc_cx = TargetNdcX(cx, target);
  const float ndc_cy = TargetNdcY(cy, target);
  const float ndc_dx = TargetNdcX(dx, target);
  const float ndc_dy = TargetNdcY(dy, target);
  instance.ndc01[0] = ndc_ax;
  instance.ndc01[1] = ndc_ay;
  instance.ndc01[2] = ndc_bx;
  instance.ndc01[3] = ndc_by;
  instance.ndc23[0] = ndc_cx;
  instance.ndc23[1] = ndc_cy;
  instance.ndc23[2] = ndc_dx;
  instance.ndc23[3] = ndc_dy;
  instance.quad[0] = x0;
  instance.quad[1] = y0;
  instance.quad[2] = x1;
  instance.quad[3] = y1;
  instance.clip01[0] = ClipUCoordinate(ax, clip_target);
  instance.clip01[1] = ClipVCoordinate(ay, clip_target);
  instance.clip01[2] = ClipUCoordinate(bx, clip_target);
  instance.clip01[3] = ClipVCoordinate(by, clip_target);
  instance.clip23[0] = ClipUCoordinate(cx, clip_target);
  instance.clip23[1] = ClipVCoordinate(cy, clip_target);
  instance.clip23[2] = ClipUCoordinate(dx, clip_target);
  instance.clip23[3] = ClipVCoordinate(dy, clip_target);
  instance.color[0] = color.r;
  instance.color[1] = color.g;
  instance.color[2] = color.b;
  instance.color[3] = color.a;
  instance.rect[0] = rect.x;
  instance.rect[1] = rect.y;
  instance.rect[2] = rect.w;
  instance.rect[3] = rect.h;
  if (radii != nullptr) {
    instance.radii[0] = radii[0];
    instance.radii[1] = radii[1];
    instance.radii[2] = radii[2];
    instance.radii[3] = radii[3];
  }
  instance.meta[0] = opacity;
  instance.meta[1] = aa;
  const auto bound_x = [target](float ndc_x) {
    return static_cast<float>(target->x) +
           (ndc_x * 0.5f + 0.5f) * static_cast<float>(target->width);
  };
  const auto bound_y = [target](float ndc_y) {
    return static_cast<float>(target->y) +
           (0.5f - ndc_y * 0.5f) * static_cast<float>(target->height);
  };
  const float xs[4] = {bound_x(ndc_ax), bound_x(ndc_bx), bound_x(ndc_cx), bound_x(ndc_dx)};
  const float ys[4] = {bound_y(ndc_ay), bound_y(ndc_by), bound_y(ndc_cy), bound_y(ndc_dy)};
  if (bounds_min_x != nullptr) {
    *bounds_min_x = std::min({xs[0], xs[1], xs[2], xs[3]});
  }
  if (bounds_min_y != nullptr) {
    *bounds_min_y = std::min({ys[0], ys[1], ys[2], ys[3]});
  }
  if (bounds_max_x != nullptr) {
    *bounds_max_x = std::max({xs[0], xs[1], xs[2], xs[3]});
  }
  if (bounds_max_y != nullptr) {
    *bounds_max_y = std::max({ys[0], ys[1], ys[2], ys[3]});
  }
  return instance;
}

}  // namespace wenyi::gpu
