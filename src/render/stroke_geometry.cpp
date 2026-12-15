// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/stroke_geometry.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace wenyi {
namespace {

void AddSegment(std::vector<Segment>& segments, float ax, float ay, float bx, float by) {
  if (std::fabs(ax - bx) <= 0.000001f && std::fabs(ay - by) <= 0.000001f) {
    return;
  }
  segments.push_back(Segment{ax, ay, bx, by});
}

std::vector<Segment> ApplyDash(const std::vector<Segment>& segments,
                               const std::vector<float>& dash, float offset) {
  if (dash.empty()) {
    return segments;
  }
  std::vector<float> pattern = dash;
  if (pattern.size() % 2 != 0) {
    pattern.insert(pattern.end(), dash.begin(), dash.end());
  }
  float total = 0.0f;
  for (float value : pattern) {
    if (value <= 0.0f) {
      return segments;
    }
    total += value;
  }
  float position = std::fmod(offset, total);
  if (position < 0.0f) {
    position += total;
  }
  size_t index = 0;
  bool on = true;
  while (position > pattern[index]) {
    position -= pattern[index];
    index = (index + 1) % pattern.size();
    on = !on;
  }
  float remainder = pattern[index] - position;
  std::vector<Segment> result;
  for (const Segment& segment : segments) {
    float ax = segment.ax;
    float ay = segment.ay;
    const float dx = segment.bx - segment.ax;
    const float dy = segment.by - segment.ay;
    float length = std::hypot(dx, dy);
    if (length <= 0.000001f) {
      continue;
    }
    float advanced = 0.0f;
    while (advanced < length - 0.000001f) {
      const float step = std::min(remainder, length - advanced);
      if (step > 0.000001f && on) {
        const float t0 = advanced / length;
        const float t1 = (advanced + step) / length;
        AddSegment(result, ax + dx * t0, ay + dy * t0, ax + dx * t1, ay + dy * t1);
      }
      advanced += step;
      remainder -= step;
      if (remainder <= 0.000001f) {
        index = (index + 1) % pattern.size();
        on = !on;
        remainder = pattern[index];
      }
    }
  }
  return result;
}

}  // namespace

StrokeGeometry BuildStrokeGeometry(const PaintPath& path,
                                   const std::vector<Segment>& flatten) {
  StrokeGeometry geometry;
  const float half = std::max(0.25f, path.stroke_width * 0.5f);
  const std::vector<Segment> segments = ApplyDash(flatten, path.dash, path.dash_offset);
  if (segments.empty()) {
    return geometry;
  }
  geometry.segments = segments;

  constexpr float kPointEpsilon = 0.001f;
  auto same_point = [](float ax, float ay, float bx, float by) {
    return std::fabs(ax - bx) <= kPointEpsilon && std::fabs(ay - by) <= kPointEpsilon;
  };
  const bool closed_path =
      segments.size() > 1 &&
      same_point(segments.back().bx, segments.back().by, segments.front().ax, segments.front().ay);

  for (size_t index = 0; index < segments.size(); ++index) {
    const Segment& segment = segments[index];
    const float dx = segment.bx - segment.ax;
    const float dy = segment.by - segment.ay;
    const float length = std::hypot(dx, dy);
    if (length <= 0.000001f) {
      continue;
    }
    const float nx = dx / length * half;
    const float ny = dy / length * half;
    const bool start_cap = index == 0 ? !closed_path
                                      : !same_point(segments[index - 1].bx, segments[index - 1].by,
                                                    segment.ax, segment.ay);
    const bool end_cap =
        index + 1 == segments.size()
            ? !closed_path
            : !same_point(segments[index + 1].ax, segments[index + 1].ay, segment.bx, segment.by);
    if (path.cap == WY_CAP_ROUND) {
      if (start_cap) {
        geometry.circles.push_back(Circle{segment.ax, segment.ay, half});
      }
      if (end_cap) {
        geometry.circles.push_back(Circle{segment.bx, segment.by, half});
      }
    } else if (path.cap == WY_CAP_SQUARE) {
      if (start_cap) {
        geometry.segments.push_back(
            Segment{segment.ax - nx, segment.ay - ny, segment.ax, segment.ay});
      }
      if (end_cap) {
        geometry.segments.push_back(
            Segment{segment.bx, segment.by, segment.bx + nx, segment.by + ny});
      }
    }
  }

  auto add_join = [&](const Segment& previous, const Segment& current) {
    const float pdx = previous.bx - previous.ax;
    const float pdy = previous.by - previous.ay;
    const float cdx = current.bx - current.ax;
    const float cdy = current.by - current.ay;
    const float plen = std::hypot(pdx, pdy);
    const float clen = std::hypot(cdx, cdy);
    if (plen <= 0.000001f || clen <= 0.000001f) {
      return;
    }
    const float px = current.ax;
    const float py = current.ay;
    if (path.join == WY_JOIN_ROUND) {
      geometry.circles.push_back(Circle{px, py, half});
      return;
    }
    const float pnx = -pdy / plen;
    const float pny = pdx / plen;
    const float cnx = -cdy / clen;
    const float cny = cdx / clen;
    for (float side : {-1.0f, 1.0f}) {
      const float ax = px + pnx * half * side;
      const float ay = py + pny * half * side;
      const float bx = px + cnx * half * side;
      const float by = py + cny * half * side;
      if (path.join == WY_JOIN_BEVEL) {
        geometry.triangles.push_back(Triangle{px, py, ax, ay, bx, by});
        continue;
      }
      float mx = pnx * side + cnx * side;
      float my = pny * side + cny * side;
      const float mlen = std::hypot(mx, my);
      if (mlen <= 0.000001f) {
        geometry.triangles.push_back(Triangle{px, py, ax, ay, bx, by});
        continue;
      }
      mx /= mlen;
      my /= mlen;
      const float cos_half = mx * (pnx * side) + my * (pny * side);
      const float miter_limit = std::max(1.0f, path.miter_limit);
      if (cos_half <= 0.0001f || 1.0f / cos_half > miter_limit) {
        geometry.triangles.push_back(Triangle{px, py, ax, ay, bx, by});
        continue;
      }
      const float miter_length = half / cos_half;
      const float tx = px + mx * miter_length;
      const float ty = py + my * miter_length;
      geometry.triangles.push_back(Triangle{px, py, ax, ay, tx, ty});
      geometry.triangles.push_back(Triangle{px, py, tx, ty, bx, by});
    }
  };

  for (size_t index = 1; index < segments.size(); ++index) {
    const Segment& previous = segments[index - 1];
    const Segment& current = segments[index];
    if (same_point(previous.bx, previous.by, current.ax, current.ay)) {
      add_join(previous, current);
    }
  }
  if (segments.size() > 1 && same_point(segments.back().bx, segments.back().by,
                                        segments.front().ax, segments.front().ay)) {
    add_join(segments.back(), segments.front());
  }
  return geometry;
}

}  // namespace wenyi
