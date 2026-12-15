// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "text/font.h"

namespace wenyi::software {

struct Span {
  float start = 0.0f;
  float end = 0.0f;
};

struct EdgeEntry {
  Segment segment;
  float dx = 0.0f;
  float dy = 0.0f;
  float min_x = 0.0f;
  float max_x = 0.0f;
  float min_y = 0.0f;
  float max_y = 0.0f;
  int direction = 1;
};

// Sparse active-edge table for one contour set. Rows must be requested in
// non-decreasing order. It returns exactly the edges that can cross any
// subrow sample in [row, row + 1), so CollectSpans produces the same crossings
// as a full scan without revisiting every edge on every subrow.
class ActiveEdgeTable {
 public:
  explicit ActiveEdgeTable(const std::vector<Segment>& segments) {
    edges_.reserve(segments.size());
    for (const Segment& segment : segments) {
      edges_.push_back(EdgeEntry{segment, segment.bx - segment.ax, segment.by - segment.ay,
                                 std::min(segment.ax, segment.bx), std::max(segment.ax, segment.bx),
                                 std::min(segment.ay, segment.by), std::max(segment.ay, segment.by),
                                 segment.by > segment.ay ? 1 : -1});
    }
    std::sort(edges_.begin(), edges_.end(),
              [](const EdgeEntry& a, const EdgeEntry& b) { return a.min_y < b.min_y; });
  }

  const std::vector<const EdgeEntry*>& AtRow(int row) {
    const float top = static_cast<float>(row);
    const float bottom = static_cast<float>(row + 1);
    while (next_ < edges_.size() && edges_[next_].min_y < bottom) {
      active_.push_back(&edges_[next_]);
      ++next_;
    }
    active_.erase(std::remove_if(active_.begin(), active_.end(),
                                 [top](const EdgeEntry* entry) { return entry->max_y <= top; }),
                  active_.end());
    return active_;
  }

 private:
  std::vector<EdgeEntry> edges_;
  std::vector<const EdgeEntry*> active_;
  size_t next_ = 0;
};

void CollectSpans(const std::vector<const EdgeEntry*>& edges, wy_fill_rule rule, float y,
                  float clip_left, float clip_right, std::vector<std::pair<float, int>>* crossings,
                  std::vector<Span>* spans) {
  crossings->clear();
  int left_winding = 0;
  int left_count = 0;
  for (const EdgeEntry* entry : edges) {
    const Segment& segment = entry->segment;
    if ((segment.ay > y) == (segment.by > y)) {
      continue;
    }
    if (entry->max_x < clip_left) {
      if (rule == WY_FILL_EVENODD) {
        left_count ^= 1;
      } else {
        left_winding += entry->direction;
      }
      continue;
    }
    if (entry->min_x > clip_right) {
      continue;
    }
    const float t = (y - segment.ay) / entry->dy;
    const float crossing_x = segment.ax + t * entry->dx;
    if (crossing_x < clip_left) {
      if (rule == WY_FILL_EVENODD) {
        left_count ^= 1;
      } else {
        left_winding += entry->direction;
      }
      continue;
    }
    if (crossing_x > clip_right) {
      continue;
    }
    crossings->emplace_back(crossing_x, entry->direction);
  }
  if (crossings->empty()) {
    if (rule == WY_FILL_EVENODD ? left_count != 0 : left_winding != 0) {
      spans->push_back(Span{clip_left, clip_right});
    }
    return;
  }
  std::sort(crossings->begin(), crossings->end(),
            [](const auto& a, const auto& b) { return a.first < b.first; });
  bool has_duplicate_x = false;
  for (size_t index = 1; index < crossings->size(); ++index) {
    if ((*crossings)[index].first == (*crossings)[index - 1].first) {
      has_duplicate_x = true;
      break;
    }
  }
  if (has_duplicate_x) {
    // Coincident crossings can split spans at the same x in a way that depends
    // on the unstable sort order of the full crossing list. Reproduce the
    // original full sort so AA coverage remains bit-identical.
    crossings->clear();
    for (const EdgeEntry* entry : edges) {
      const Segment& segment = entry->segment;
      if ((segment.ay > y) == (segment.by > y)) {
        continue;
      }
      const float t = (y - segment.ay) / entry->dy;
      crossings->emplace_back(segment.ax + t * entry->dx, entry->direction);
    }
    std::sort(crossings->begin(), crossings->end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    int winding = 0;
    bool inside = false;
    float span_start = 0.0f;
    for (const auto& crossing : *crossings) {
      if (rule == WY_FILL_EVENODD) {
        if (!inside) {
          span_start = crossing.first;
          inside = true;
        } else {
          const float start = std::max(span_start, clip_left);
          const float end = std::min(crossing.first, clip_right);
          if (end > start) {
            spans->push_back(Span{start, end});
          }
          inside = false;
        }
      } else {
        const int previous = winding;
        winding += crossing.second;
        if (previous == 0 && winding != 0) {
          span_start = crossing.first;
        } else if (previous != 0 && winding == 0) {
          const float start = std::max(span_start, clip_left);
          const float end = std::min(crossing.first, clip_right);
          if (end > start) {
            spans->push_back(Span{start, end});
          }
        }
      }
    }
    return;
  }
  int winding = 0;
  bool inside = false;
  float span_start = 0.0f;
  if (rule == WY_FILL_EVENODD) {
    inside = left_count != 0;
    span_start = inside ? clip_left : 0.0f;
  } else {
    winding = left_winding;
    span_start = winding != 0 ? clip_left : 0.0f;
  }
  for (const auto& crossing : *crossings) {
    if (rule == WY_FILL_EVENODD) {
      if (!inside) {
        span_start = crossing.first;
        inside = true;
      } else {
        spans->push_back(Span{span_start, crossing.first});
        inside = false;
      }
    } else {
      const int previous = winding;
      winding += crossing.second;
      if (previous == 0 && winding != 0) {
        span_start = crossing.first;
      } else if (previous != 0 && winding == 0) {
        spans->push_back(Span{span_start, crossing.first});
      }
    }
  }
  const bool still_inside = rule == WY_FILL_EVENODD ? inside : winding != 0;
  if (still_inside) {
    const Span span{span_start, clip_right};
    if (span.end > span.start) {
      spans->push_back(span);
    }
  }
}

void IntersectSpans(std::vector<Span>* spans, const std::vector<Span>& clip_spans) {
  size_t span_index = 0;
  size_t clip_index = 0;
  std::vector<Span> result;
  result.reserve(spans->size());
  while (span_index < spans->size() && clip_index < clip_spans.size()) {
    const float start = std::max((*spans)[span_index].start, clip_spans[clip_index].start);
    const float end = std::min((*spans)[span_index].end, clip_spans[clip_index].end);
    if (end > start) {
      result.push_back(Span{start, end});
    }
    if ((*spans)[span_index].end < clip_spans[clip_index].end) {
      ++span_index;
    } else {
      ++clip_index;
    }
  }
  *spans = std::move(result);
}

bool RasterizeFillScanline(Surface& surface, const PaintPath& path,
                           const std::vector<Segment>& world_segments, const Affine2D& inverse,
                           const std::vector<Clip>& clips) {
  if (!path.state.antialias || world_segments.empty()) {
    return false;
  }
  const Bounds world = SegmentBounds(world_segments);
  const int x0 = std::max(0, static_cast<int>(std::floor(world.min_x)));
  const int y0 = std::max(0, static_cast<int>(std::floor(world.min_y)));
  const int x1 = std::min(surface.width, static_cast<int>(std::ceil(world.max_x)));
  const int y1 = std::min(surface.height, static_cast<int>(std::ceil(world.max_y)));
  if (x0 >= x1 || y0 >= y1) {
    return true;
  }
  // Large DPI-scaled windows have smaller physical edges; 8 subrows with analytic
  // horizontal coverage is visually equivalent while keeping resize interactive.
  const int kSubSamples = (static_cast<int64_t>(surface.width) * surface.height > 1000000) ? 8 : 16;
  const bool flat_fill = !path.use_gradient;
  const Color flat_color = flat_fill ? FromWyColor(path.color) : Color{};
  const bool opaque_flat_src_over =
      flat_fill && flat_color.a >= 1.0f && path.state.opacity >= 1.0f &&
      path.state.blend == WY_BLEND_SRC_OVER && surface.overdraw == nullptr;
  uint32_t packed = 0;
  if (opaque_flat_src_over) {
    packed = static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(flat_color.r) * 255.0f)) |
             (static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(flat_color.g) * 255.0f)) << 8) |
             (static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(flat_color.b) * 255.0f)) << 16) |
             (255u << 24);
  }
  std::vector<std::pair<float, int>> crossings;
  std::vector<Span> spans;
  std::vector<Span> clip_spans;
  // Partial pixel overlap per column, plus a difference array that counts how
  // many subrows fully cover a column. Fully covered columns never enter the
  // per-pixel loop; only the two sub-pixel edges of a span do.
  std::vector<float> partial(static_cast<size_t>(x1 - x0), 0.0f);
  std::vector<int32_t> full_delta(static_cast<size_t>(x1 - x0) + 1, 0);
  ActiveEdgeTable edges(world_segments);
  std::vector<ActiveEdgeTable> clip_tables;
  clip_tables.reserve(clips.size());
  for (const Clip& clip : clips) {
    clip_tables.emplace_back(clip.segments);
  }
  std::vector<const std::vector<const EdgeEntry*>*> clip_rows;
  clip_rows.reserve(clips.size());
  const float x0f = static_cast<float>(x0);
  const float x1f = static_cast<float>(x1);
  for (int y = y0; y < y1; ++y) {
    std::fill(partial.begin(), partial.end(), 0.0f);
    std::fill(full_delta.begin(), full_delta.end(), 0);
    const std::vector<const EdgeEntry*>& row_segments = edges.AtRow(y);
    clip_rows.clear();
    for (ActiveEdgeTable& table : clip_tables) {
      clip_rows.push_back(&table.AtRow(y));
    }
    for (int sub = 0; sub < kSubSamples; ++sub) {
      const float sample_y = static_cast<float>(y) +
                             (static_cast<float>(sub) + 0.5f) / static_cast<float>(kSubSamples);
      spans.clear();
      CollectSpans(row_segments, path.fill_rule, sample_y, x0f, x1f, &crossings, &spans);
      for (size_t clip_index = 0; clip_index < clips.size(); ++clip_index) {
        if (spans.empty()) {
          break;
        }
        clip_spans.clear();
        CollectSpans(*clip_rows[clip_index], clips[clip_index].rule, sample_y, x0f, x1f, &crossings,
                     &clip_spans);
        IntersectSpans(&spans, clip_spans);
      }
      for (const Span& span : spans) {
        const float clipped_start = std::max(span.start, x0f);
        const float clipped_end = std::min(span.end, x1f);
        if (clipped_end <= clipped_start) {
          continue;
        }
        const int first = std::max(x0, static_cast<int>(std::floor(clipped_start)));
        const int last = std::min(x1 - 1, static_cast<int>(std::ceil(clipped_end)) - 1);
        const int first_full = std::max(x0, static_cast<int>(std::ceil(clipped_start)));
        const int last_full = std::min(x1 - 1, static_cast<int>(std::floor(clipped_end)) - 1);
        if (first_full <= last_full) {
          ++full_delta[static_cast<size_t>(first_full - x0)];
          --full_delta[static_cast<size_t>(last_full + 1 - x0)];
          for (int x = first; x < first_full; ++x) {
            partial[static_cast<size_t>(x - x0)] +=
                static_cast<float>(x + 1) - std::max(clipped_start, static_cast<float>(x));
          }
          for (int x = last_full + 1; x <= last; ++x) {
            partial[static_cast<size_t>(x - x0)] +=
                std::min(clipped_end, static_cast<float>(x + 1)) - static_cast<float>(x);
          }
        } else {
          for (int x = first; x <= last; ++x) {
            partial[static_cast<size_t>(x - x0)] +=
                std::min(clipped_end, static_cast<float>(x + 1)) -
                std::max(clipped_start, static_cast<float>(x));
          }
        }
      }
    }
    int32_t full_count = 0;
    int run_start = -1;
    uint8_t* row_pixels = surface.pixels + static_cast<size_t>(y) * surface.stride;
    auto flush_run = [&](int end_x) {
      if (run_start >= 0) {
        std::fill_n(reinterpret_cast<uint32_t*>(row_pixels + static_cast<size_t>(run_start) * 4),
                    static_cast<size_t>(end_x - run_start), packed);
        run_start = -1;
      }
    };
    for (int x = x0; x < x1; ++x) {
      const size_t column = static_cast<size_t>(x - x0);
      full_count += full_delta[column];
      if (opaque_flat_src_over && full_count >= kSubSamples) {
        if (run_start < 0) {
          run_start = x;
        }
        continue;
      }
      if (run_start >= 0) {
        flush_run(x);
      }
      const float total = static_cast<float>(full_count) + partial[column];
      const float alpha = std::min(1.0f, total / static_cast<float>(kSubSamples));
      if (alpha <= 0.0f) {
        continue;
      }
      Color color = flat_color;
      if (!flat_fill) {
        float lx = 0.0f;
        float ly = 0.0f;
        AffineApply(inverse, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, &lx, &ly);
        color = SampleGradient(path.gradient, lx, ly);
      }
      color.a *= alpha;
      BlendCoverage(surface, x, y, color, 1.0f, path.state.opacity, path.state.blend);
    }
    flush_run(x1);
  }
  return true;
}

bool RasterizeStrokeMask(Surface& surface, const PaintPath& path, const StrokeGeometry& geometry,
                         const Affine2D& inverse) {
  if (!path.state.antialias) {
    return false;
  }
  const Affine2D& transform = path.state.transform;
  const float scale_x = std::hypot(transform.m[0], transform.m[1]);
  const float scale_y = std::hypot(transform.m[2], transform.m[3]);
  const float axis_dot = transform.m[0] * transform.m[2] + transform.m[1] * transform.m[3];
  if (scale_x <= 0.0001f || std::fabs(scale_x - scale_y) > 0.001f || std::fabs(axis_dot) > 0.001f) {
    return false;
  }
  if (geometry.segments.empty() && geometry.circles.empty() && geometry.triangles.empty()) {
    return true;
  }
  const float half = std::max(0.25f, path.stroke_width * 0.5f) * scale_x;
  std::vector<Segment> segments;
  segments.reserve(geometry.segments.size());
  Bounds bounds;
  auto include_world = [&](float x, float y, float padding) {
    Include(&bounds, x - padding, y - padding);
    Include(&bounds, x + padding, y + padding);
  };
  for (const Segment& segment : geometry.segments) {
    Segment world;
    AffineApply(transform, segment.ax, segment.ay, &world.ax, &world.ay);
    AffineApply(transform, segment.bx, segment.by, &world.bx, &world.by);
    segments.push_back(world);
    include_world(world.ax, world.ay, half);
    include_world(world.bx, world.by, half);
  }
  std::vector<Circle> circles;
  circles.reserve(geometry.circles.size());
  for (const Circle& circle : geometry.circles) {
    Circle world;
    AffineApply(transform, circle.x, circle.y, &world.x, &world.y);
    world.r = circle.r * scale_x;
    circles.push_back(world);
    include_world(world.x, world.y, world.r);
  }
  std::vector<Triangle> triangles;
  triangles.reserve(geometry.triangles.size());
  for (const Triangle& triangle : geometry.triangles) {
    Triangle world;
    AffineApply(transform, triangle.ax, triangle.ay, &world.ax, &world.ay);
    AffineApply(transform, triangle.bx, triangle.by, &world.bx, &world.by);
    AffineApply(transform, triangle.cx, triangle.cy, &world.cx, &world.cy);
    triangles.push_back(world);
    include_world(world.ax, world.ay, 0.0f);
    include_world(world.bx, world.by, 0.0f);
    include_world(world.cx, world.cy, 0.0f);
  }
  const int x0 = std::max(0, static_cast<int>(std::floor(bounds.min_x)));
  const int y0 = std::max(0, static_cast<int>(std::floor(bounds.min_y)));
  const int x1 = std::min(surface.width, static_cast<int>(std::ceil(bounds.max_x)));
  const int y1 = std::min(surface.height, static_cast<int>(std::ceil(bounds.max_y)));
  if (x0 >= x1 || y0 >= y1) {
    return true;
  }
  constexpr int kSubSamples = 8;
  std::vector<uint64_t> bits(static_cast<size_t>(x1 - x0) * (y1 - y0), 0);
  auto mark = [&](int px, int py, int sx, int sy) {
    const size_t index = static_cast<size_t>(py - y0) * (x1 - x0) + (px - x0);
    bits[index] |= uint64_t{1} << (sy * kSubSamples + sx);
  };
  for (const Segment& segment : segments) {
    const int sx0 =
        std::max(x0, static_cast<int>(std::floor(std::min(segment.ax, segment.bx) - half)));
    const int sx1 =
        std::min(x1, static_cast<int>(std::ceil(std::max(segment.ax, segment.bx) + half)) + 1);
    const int sy0 =
        std::max(y0, static_cast<int>(std::floor(std::min(segment.ay, segment.by) - half)));
    const int sy1 =
        std::min(y1, static_cast<int>(std::ceil(std::max(segment.ay, segment.by) + half)) + 1);
    for (int py = sy0; py < sy1; ++py) {
      for (int sy = 0; sy < kSubSamples; ++sy) {
        const float sample_y =
            static_cast<float>(py) + (static_cast<float>(sy) + 0.5f) / kSubSamples;
        for (int px = sx0; px < sx1; ++px) {
          for (int sx = 0; sx < kSubSamples; ++sx) {
            const float sample_x =
                static_cast<float>(px) + (static_cast<float>(sx) + 0.5f) / kSubSamples;
            if (PointInSegmentRect(sample_x, sample_y, segment, half)) {
              mark(px, py, sx, sy);
            }
          }
        }
      }
    }
  }
  for (const Circle& circle : circles) {
    const int sx0 = std::max(x0, static_cast<int>(std::floor(circle.x - circle.r)));
    const int sx1 = std::min(x1, static_cast<int>(std::ceil(circle.x + circle.r)) + 1);
    const int sy0 = std::max(y0, static_cast<int>(std::floor(circle.y - circle.r)));
    const int sy1 = std::min(y1, static_cast<int>(std::ceil(circle.y + circle.r)) + 1);
    for (int py = sy0; py < sy1; ++py) {
      for (int sy = 0; sy < kSubSamples; ++sy) {
        const float sample_y =
            static_cast<float>(py) + (static_cast<float>(sy) + 0.5f) / kSubSamples;
        for (int px = sx0; px < sx1; ++px) {
          for (int sx = 0; sx < kSubSamples; ++sx) {
            const float sample_x =
                static_cast<float>(px) + (static_cast<float>(sx) + 0.5f) / kSubSamples;
            if (std::hypot(sample_x - circle.x, sample_y - circle.y) <= circle.r) {
              mark(px, py, sx, sy);
            }
          }
        }
      }
    }
  }
  for (const Triangle& triangle : triangles) {
    const int sx0 = std::max(
        x0, static_cast<int>(std::floor(std::min({triangle.ax, triangle.bx, triangle.cx}))));
    const int sx1 = std::min(
        x1, static_cast<int>(std::ceil(std::max({triangle.ax, triangle.bx, triangle.cx}))) + 1);
    const int sy0 = std::max(
        y0, static_cast<int>(std::floor(std::min({triangle.ay, triangle.by, triangle.cy}))));
    const int sy1 = std::min(
        y1, static_cast<int>(std::ceil(std::max({triangle.ay, triangle.by, triangle.cy}))) + 1);
    for (int py = sy0; py < sy1; ++py) {
      for (int sy = 0; sy < kSubSamples; ++sy) {
        const float sample_y =
            static_cast<float>(py) + (static_cast<float>(sy) + 0.5f) / kSubSamples;
        for (int px = sx0; px < sx1; ++px) {
          for (int sx = 0; sx < kSubSamples; ++sx) {
            const float sample_x =
                static_cast<float>(px) + (static_cast<float>(sx) + 0.5f) / kSubSamples;
            if (PointInTriangle(sample_x, sample_y, triangle)) {
              mark(px, py, sx, sy);
            }
          }
        }
      }
    }
  }
  for (int py = y0; py < y1; ++py) {
    for (int px = x0; px < x1; ++px) {
      const size_t index = static_cast<size_t>(py - y0) * (x1 - x0) + (px - x0);
      const int covered = std::popcount(bits[index]);
      if (covered == 0) {
        continue;
      }
      float lx = 0.0f;
      float ly = 0.0f;
      AffineApply(inverse, static_cast<float>(px) + 0.5f, static_cast<float>(py) + 0.5f, &lx, &ly);
      Color color =
          path.use_gradient ? SampleGradient(path.gradient, lx, ly) : FromWyColor(path.color);
      color.a *= static_cast<float>(covered) / (kSubSamples * kSubSamples);
      BlendCoverage(surface, px, py, color, 1.0f, path.state.opacity, path.state.blend);
    }
  }
  return true;
}

void DrawPathDirect(Surface& surface, const PaintPath& path, const std::vector<Clip>& clips) {
  if (path.verbs.empty()) {
    return;
  }
  Affine2D inverse;
  if (!AffineInvert(path.state.transform, &inverse)) {
    return;
  }
  // Analytic shapes do not need flattened segments; try the SDF path before
  // paying for curve flattening.
  if (!path.stroke && clips.empty() && path.shape != PaintShapeKind::kNone &&
      RasterizeShapeSdf(surface, path)) {
    return;
  }
  std::vector<Segment> flatten;
  FlattenPath(path.verbs, flatten, path.stroke);
  if (flatten.empty()) {
    return;
  }
  Bounds local = SegmentBounds(flatten);
  if (path.stroke) {
    const float expand = std::max(0.25f, path.stroke_width * 0.5f);
    local.min_x -= expand;
    local.min_y -= expand;
    local.max_x += expand;
    local.max_y += expand;
  }
  Bounds world;
  TransformBounds(path.state.transform, local, &world);
  if (!path.stroke) {
    std::vector<Segment> world_segments;
    world_segments.reserve(flatten.size());
    for (const Segment& segment : flatten) {
      Segment transformed;
      AffineApply(path.state.transform, segment.ax, segment.ay, &transformed.ax, &transformed.ay);
      AffineApply(path.state.transform, segment.bx, segment.by, &transformed.bx, &transformed.by);
      world_segments.push_back(transformed);
    }
    if (RasterizeFillScanline(surface, path, world_segments, inverse, clips)) {
      return;
    }
  }
  const int x0 = std::max(0, static_cast<int>(std::floor(world.min_x)));
  const int y0 = std::max(0, static_cast<int>(std::floor(world.min_y)));
  const int x1 = std::min(surface.width, static_cast<int>(std::ceil(world.max_x)));
  const int y1 = std::min(surface.height, static_cast<int>(std::ceil(world.max_y)));
  const StrokeGeometry stroke = path.stroke ? BuildStroke(path, flatten) : StrokeGeometry{};
  if (path.stroke && clips.empty() && RasterizeStrokeMask(surface, path, stroke, inverse)) {
    return;
  }
  const float half = std::max(0.25f, path.stroke_width * 0.5f);
  const int kSamples = path.state.antialias ? 8 : 1;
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
          const bool inside = path.stroke ? PointInStroke(lx, ly, stroke, half)
                                          : PointInFill(lx, ly, flatten, path.fill_rule);
          if (inside) {
            ++covered;
          }
        }
      }
      if (covered == 0) {
        continue;
      }
      float lx = 0.0f;
      float ly = 0.0f;
      AffineApply(inverse, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, &lx, &ly);
      Color color =
          path.use_gradient ? SampleGradient(path.gradient, lx, ly) : FromWyColor(path.color);
      color.a *= static_cast<float>(covered) / static_cast<float>(kSamples * kSamples);
      BlendPixel(surface, x, y, color, path.state.opacity, path.state.blend);
    }
  }
}

Color SampleTexture(const TextureResource& texture, float u, float v, bool linear) {
  if (texture.width == 0 || texture.height == 0 || texture.rgba.empty()) {
    return Color{1.0f, 1.0f, 1.0f, 1.0f};
  }
  if (!linear) {
    const int x = std::clamp(static_cast<int>(u * static_cast<float>(texture.width)), 0,
                             static_cast<int>(texture.width) - 1);
    const int y = std::clamp(static_cast<int>(v * static_cast<float>(texture.height)), 0,
                             static_cast<int>(texture.height) - 1);
    const uint8_t* pixel = texture.rgba.data() + static_cast<size_t>(y) * texture.stride + x * 4;
    return Color{pixel[0] / 255.0f, pixel[1] / 255.0f, pixel[2] / 255.0f, pixel[3] / 255.0f};
  }
  const float fx = std::clamp(u * static_cast<float>(texture.width) - 0.5f, 0.0f,
                              static_cast<float>(texture.width) - 1.0f);
  const float fy = std::clamp(v * static_cast<float>(texture.height) - 0.5f, 0.0f,
                              static_cast<float>(texture.height) - 1.0f);
  const int x0 = static_cast<int>(std::floor(fx));
  const int y0 = static_cast<int>(std::floor(fy));
  const int x1 = std::min(x0 + 1, static_cast<int>(texture.width) - 1);
  const int y1 = std::min(y0 + 1, static_cast<int>(texture.height) - 1);
  const float tx = fx - static_cast<float>(x0);
  const float ty = fy - static_cast<float>(y0);
  auto sample = [&](int x, int y) {
    const uint8_t* pixel = texture.rgba.data() + static_cast<size_t>(y) * texture.stride + x * 4;
    return Color{pixel[0] / 255.0f, pixel[1] / 255.0f, pixel[2] / 255.0f, pixel[3] / 255.0f};
  };
  const Color a = sample(x0, y0);
  const Color b = sample(x1, y0);
  const Color c = sample(x0, y1);
  const Color d = sample(x1, y1);
  auto lerp = [](float p, float q, float t) { return p + (q - p) * t; };
  Color top{lerp(a.r, b.r, tx), lerp(a.g, b.g, tx), lerp(a.b, b.b, tx), lerp(a.a, b.a, tx)};
  Color bottom{lerp(c.r, d.r, tx), lerp(c.g, d.g, tx), lerp(c.b, d.b, tx), lerp(c.a, d.a, tx)};
  return Color{lerp(top.r, bottom.r, ty), lerp(top.g, bottom.g, ty), lerp(top.b, bottom.b, ty),
               lerp(top.a, bottom.a, ty)};
}

void DrawImageDirect(wy_context* ctx, Surface& surface, const PaintImage& image,
                     const std::vector<Clip>& clips) {
  const TextureResource* texture = ctx->textures.Get(image.texture);
  if (texture == nullptr || image.dst.w <= 0.0f || image.dst.h <= 0.0f) {
    return;
  }
  Affine2D inverse;
  if (!AffineInvert(image.state.transform, &inverse)) {
    return;
  }
  Bounds local{image.dst.x, image.dst.y, image.dst.x + image.dst.w, image.dst.y + image.dst.h};
  Bounds world;
  TransformBounds(image.state.transform, local, &world);
  const int x0 = std::max(0, static_cast<int>(std::floor(world.min_x)));
  const int y0 = std::max(0, static_cast<int>(std::floor(world.min_y)));
  const int x1 = std::min(surface.width, static_cast<int>(std::ceil(world.max_x)));
  const int y1 = std::min(surface.height, static_cast<int>(std::ceil(world.max_y)));
  wy_rect src = image.src;
  if (src.w <= 0.0f || src.h <= 0.0f) {
    src = wy_rect{0.0f, 0.0f, static_cast<float>(texture->width),
                  static_cast<float>(texture->height)};
  }
  const Color tint = FromWyColor(image.tint);
  const int sample_count = image.state.antialias ? 8 : 1;
  auto sample_image = [&](float local_x, float local_y) {
    const float u = (local_x - image.dst.x) / image.dst.w;
    const float v = (local_y - image.dst.y) / image.dst.h;
    const float su = (src.x + u * src.w) / static_cast<float>(texture->width);
    const float sv = (src.y + v * src.h) / static_cast<float>(texture->height);
    return SampleTexture(*texture, su, sv, image.filter == WY_IMAGE_LINEAR);
  };
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) {
      Color first_color{};
      bool has_color = false;
      int covered = 0;
      for (int sy = 0; sy < sample_count; ++sy) {
        const float sample_y = static_cast<float>(y) +
                               (static_cast<float>(sy) + 0.5f) / static_cast<float>(sample_count);
        for (int sx = 0; sx < sample_count; ++sx) {
          const float sample_x = static_cast<float>(x) +
                                 (static_cast<float>(sx) + 0.5f) / static_cast<float>(sample_count);
          if (!InsideClips(clips, sample_x, sample_y)) {
            continue;
          }
          float lx = 0.0f;
          float ly = 0.0f;
          AffineApply(inverse, sample_x, sample_y, &lx, &ly);
          if (lx < image.dst.x || lx >= image.dst.x + image.dst.w || ly < image.dst.y ||
              ly >= image.dst.y + image.dst.h) {
            continue;
          }
          ++covered;
          if (!has_color) {
            first_color = sample_image(lx, ly);
            has_color = true;
          }
        }
      }
      if (covered == 0) {
        continue;
      }
      float local_x = 0.0f;
      float local_y = 0.0f;
      AffineApply(inverse, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, &local_x,
                  &local_y);
      const bool center_inside =
          local_x >= image.dst.x && local_x < image.dst.x + image.dst.w && local_y >= image.dst.y &&
          local_y < image.dst.y + image.dst.h &&
          InsideClips(clips, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
      Color color = center_inside ? sample_image(local_x, local_y) : first_color;
      color.r *= tint.r;
      color.g *= tint.g;
      color.b *= tint.b;
      color.a *=
          tint.a * static_cast<float>(covered) / static_cast<float>(sample_count * sample_count);
      BlendPixel(surface, x, y, color, image.state.opacity, image.state.blend);
    }
  }
}

}  // namespace wenyi::software
