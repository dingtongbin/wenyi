// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace wenyi::software {
namespace {

constexpr float kPixelAlignTolerance = 1.0e-3f;
constexpr float kSpanEpsilon = 1.0e-4f;

bool AxisAlignedScaleTransform(const Affine2D& transform) {
  for (float value : transform.m) {
    if (!std::isfinite(value)) {
      return false;
    }
  }
  return transform.m[1] == 0.0f && transform.m[2] == 0.0f && transform.m[0] > 0.0f &&
         transform.m[3] > 0.0f;
}

bool SnapPixelEdge(float value, float* out) {
  const float rounded = std::round(value);
  if (std::fabs(value - rounded) <= kPixelAlignTolerance) {
    *out = rounded;
    return true;
  }
  *out = value;
  return false;
}

void ClampRoundedRadii(const Clip& clip, float rx[4], float ry[4]) {
  const float max_rx = std::max(0.0f, clip.rect.w * 0.5f);
  const float max_ry = std::max(0.0f, clip.rect.h * 0.5f);
  for (int index = 0; index < 4; ++index) {
    rx[index] = std::clamp(clip.radius_x[index], 0.0f, max_rx);
    ry[index] = std::clamp(clip.radius_y[index], 0.0f, max_ry);
  }
}

void RoundedInteriorInfluence(const Clip& clip, float* top, float* bottom) {
  float rx[4];
  float ry[4];
  ClampRoundedRadii(clip, rx, ry);
  *top = 0.0f;
  *bottom = 0.0f;
  for (int corner = 0; corner < 4; ++corner) {
    if (rx[corner] <= 0.0f || ry[corner] <= 0.0f) {
      continue;
    }
    if (corner < 2) {
      *top = std::max(*top, ry[corner]);
    } else {
      *bottom = std::max(*bottom, ry[corner]);
    }
  }
}

bool ClipCoversRect(const Clip& clip, float x0, float y0, float x1, float y1) {
  if (clip.empty) {
    return false;
  }
  if (clip.kind == ClipKind::kRect) {
    return x0 >= clip.rect.x && x1 <= clip.rect.x + clip.rect.w && y0 >= clip.rect.y &&
           y1 <= clip.rect.y + clip.rect.h;
  }
  if (clip.kind != ClipKind::kRoundedRect) {
    return false;
  }
  const wy_rect& rect = clip.rect;
  if (x0 < std::ceil(rect.x) || x1 > std::floor(rect.x + rect.w)) {
    return false;
  }
  float top = 0.0f;
  float bottom = 0.0f;
  RoundedInteriorInfluence(clip, &top, &bottom);
  return y0 >= rect.y + top && y1 <= rect.y + rect.h - bottom;
}

void AppendRectSegments(std::vector<Segment>* segments, const wy_rect& rect) {
  const float x0 = rect.x;
  const float y0 = rect.y;
  const float x1 = rect.x + rect.w;
  const float y1 = rect.y + rect.h;
  AddSegment(*segments, x0, y0, x1, y0);
  AddSegment(*segments, x1, y0, x1, y1);
  AddSegment(*segments, x1, y1, x0, y1);
  AddSegment(*segments, x0, y1, x0, y0);
}

bool PointInRoundedRectXY(float x, float y, const wy_rect& rect, const float rx[4],
                          const float ry[4]) {
  if (x < rect.x || x > rect.x + rect.w || y < rect.y || y > rect.y + rect.h) {
    return false;
  }
  const auto in_corner = [&](int index, float center_x, float center_y) {
    if (rx[index] <= 0.0f || ry[index] <= 0.0f) {
      return true;
    }
    const float dx = (x - center_x) / rx[index];
    const float dy = (y - center_y) / ry[index];
    return dx * dx + dy * dy <= 1.0f;
  };
  if (x < rect.x + rx[0] && y < rect.y + ry[0]) {
    return in_corner(0, rect.x + rx[0], rect.y + ry[0]);
  }
  if (x > rect.x + rect.w - rx[1] && y < rect.y + ry[1]) {
    return in_corner(1, rect.x + rect.w - rx[1], rect.y + ry[1]);
  }
  if (x > rect.x + rect.w - rx[2] && y > rect.y + rect.h - ry[2]) {
    return in_corner(2, rect.x + rect.w - rx[2], rect.y + rect.h - ry[2]);
  }
  if (x < rect.x + rx[3] && y > rect.y + rect.h - ry[3]) {
    return in_corner(3, rect.x + rx[3], rect.y + rect.h - ry[3]);
  }
  return true;
}

bool RoundedClipSpan(const Clip& clip, float y, float* out_start, float* out_end) {
  const wy_rect& rect = clip.rect;
  if (y < rect.y || y > rect.y + rect.h) {
    return false;
  }
  float rx[4];
  float ry[4];
  ClampRoundedRadii(clip, rx, ry);
  float left = rect.x;
  float right = rect.x + rect.w;
  if (rx[0] > 0.0f && ry[0] > 0.0f) {
    const float center_y = rect.y + ry[0];
    if (y < center_y) {
      const float dy = center_y - y;
      if (dy > ry[0]) {
        return false;
      }
      const float ratio = dy / ry[0];
      const float dx = rx[0] * std::sqrt(std::max(0.0f, 1.0f - ratio * ratio));
      left = std::max(left, rect.x + rx[0] - dx);
    }
  }
  if (rx[3] > 0.0f && ry[3] > 0.0f) {
    const float center_y = rect.y + rect.h - ry[3];
    if (y > center_y) {
      const float dy = y - center_y;
      if (dy > ry[3]) {
        return false;
      }
      const float ratio = dy / ry[3];
      const float dx = rx[3] * std::sqrt(std::max(0.0f, 1.0f - ratio * ratio));
      left = std::max(left, rect.x + rx[3] - dx);
    }
  }
  if (rx[1] > 0.0f && ry[1] > 0.0f) {
    const float center_y = rect.y + ry[1];
    if (y < center_y) {
      const float dy = center_y - y;
      if (dy > ry[1]) {
        return false;
      }
      const float ratio = dy / ry[1];
      const float dx = rx[1] * std::sqrt(std::max(0.0f, 1.0f - ratio * ratio));
      right = std::min(right, rect.x + rect.w - rx[1] + dx);
    }
  }
  if (rx[2] > 0.0f && ry[2] > 0.0f) {
    const float center_y = rect.y + rect.h - ry[2];
    if (y > center_y) {
      const float dy = y - center_y;
      if (dy > ry[2]) {
        return false;
      }
      const float ratio = dy / ry[2];
      const float dx = rx[2] * std::sqrt(std::max(0.0f, 1.0f - ratio * ratio));
      right = std::min(right, rect.x + rect.w - rx[2] + dx);
    }
  }
  if (right <= left) {
    return false;
  }
  *out_start = left;
  *out_end = right;
  return true;
}

void PathClipSpans(const Clip& clip, float y, std::vector<std::pair<float, int>>* crossings,
                   std::vector<Span>* out) {
  crossings->clear();
  for (const Segment& segment : clip.segments) {
    if ((segment.ay > y) == (segment.by > y)) {
      continue;
    }
    const float t = (y - segment.ay) / (segment.by - segment.ay);
    const float intersection = segment.ax + t * (segment.bx - segment.ax);
    crossings->emplace_back(intersection, segment.by > segment.ay ? 1 : -1);
  }
  if (crossings->empty()) {
    return;
  }
  std::sort(crossings->begin(), crossings->end(),
            [](const auto& a, const auto& b) { return a.first < b.first; });
  if (clip.rule == WY_FILL_EVENODD) {
    bool inside = false;
    float start = 0.0f;
    for (const auto& crossing : *crossings) {
      if (!inside) {
        start = crossing.first;
        inside = true;
      } else {
        if (crossing.first > start) {
          out->push_back(Span{start, crossing.first});
        }
        inside = false;
      }
    }
    return;
  }
  int winding = 0;
  float start = 0.0f;
  for (const auto& crossing : *crossings) {
    const int previous = winding;
    winding += crossing.second;
    if (previous == 0 && winding != 0) {
      start = crossing.first;
    } else if (previous != 0 && winding == 0 && crossing.first > start) {
      out->push_back(Span{start, crossing.first});
    }
  }
}

void AppendColumnRange(std::vector<std::pair<int, int>>* ranges, int start, int end) {
  if (end <= start) {
    return;
  }
  if (!ranges->empty() && start <= ranges->back().second) {
    ranges->back().second = std::max(ranges->back().second, end);
    return;
  }
  ranges->emplace_back(start, end);
}

}  // namespace

Clip BuildClip(const PaintClip& source, const Affine2D& transform) {
  Clip clip;
  clip.rule = source.fill_rule;
  const bool axis_aligned = AxisAlignedScaleTransform(transform);
  if (source.rect && axis_aligned) {
    const wy_rect& rect = source.rect_value;
    float x0 = transform.m[0] * rect.x + transform.m[4];
    float y0 = transform.m[3] * rect.y + transform.m[5];
    float x1 = transform.m[0] * (rect.x + rect.w) + transform.m[4];
    float y1 = transform.m[3] * (rect.y + rect.h) + transform.m[5];
    if (x0 > x1) {
      std::swap(x0, x1);
    }
    if (y0 > y1) {
      std::swap(y0, y1);
    }
    const bool finite =
        std::isfinite(x0) && std::isfinite(y0) && std::isfinite(x1) && std::isfinite(y1);
    if (!finite || x1 <= x0 || y1 <= y0) {
      clip.empty = true;
      return clip;
    }
    const bool aligned = SnapPixelEdge(x0, &x0) && SnapPixelEdge(y0, &y0) &&
                         SnapPixelEdge(x1, &x1) && SnapPixelEdge(y1, &y1);
    if (aligned) {
      clip.kind = ClipKind::kRect;
      clip.rect = wy_rect{x0, y0, x1 - x0, y1 - y0};
      clip.bounds = Bounds{x0, y0, x1, y1};
      return clip;
    }
  }
  if (source.rounded && axis_aligned) {
    const wy_rect& rect = source.rounded_rect;
    const float x0 = transform.m[0] * rect.x + transform.m[4];
    const float y0 = transform.m[3] * rect.y + transform.m[5];
    const float x1 = transform.m[0] * (rect.x + rect.w) + transform.m[4];
    const float y1 = transform.m[3] * (rect.y + rect.h) + transform.m[5];
    if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1) ||
        x1 <= x0 || y1 <= y0) {
      clip.empty = true;
      return clip;
    }
    clip.kind = ClipKind::kRoundedRect;
    clip.rect = wy_rect{x0, y0, x1 - x0, y1 - y0};
    for (int index = 0; index < 4; ++index) {
      clip.radius_x[index] = std::max(0.0f, source.rounded_radius_x[index]) * transform.m[0];
      clip.radius_y[index] = std::max(0.0f, source.rounded_radius_y[index]) * transform.m[3];
    }
    clip.bounds = Bounds{x0, y0, x1, y1};
    return clip;
  }
  std::vector<Segment> local;
  if (source.rect) {
    AppendRectSegments(&local, source.rect_value);
  } else if (!source.verbs.empty()) {
    FlattenPath(source.verbs, local, false);
  }
  if (local.empty()) {
    clip.empty = true;
    return clip;
  }
  clip.kind = ClipKind::kPath;
  clip.segments.reserve(local.size());
  for (const Segment& segment : local) {
    float ax = 0.0f;
    float ay = 0.0f;
    float bx = 0.0f;
    float by = 0.0f;
    AffineApply(transform, segment.ax, segment.ay, &ax, &ay);
    AffineApply(transform, segment.bx, segment.by, &bx, &by);
    AddSegment(clip.segments, ax, ay, bx, by);
  }
  if (clip.segments.empty()) {
    clip.empty = true;
    return clip;
  }
  clip.bounds = SegmentBounds(clip.segments);
  if (clip.bounds.min_x >= clip.bounds.max_x || clip.bounds.min_y >= clip.bounds.max_y) {
    clip.empty = true;
  }
  return clip;
}

bool ClipContainsPoint(const Clip& clip, float x, float y) {
  if (clip.empty) {
    return false;
  }
  switch (clip.kind) {
    case ClipKind::kRect:
      return x >= clip.rect.x && x < clip.rect.x + clip.rect.w && y >= clip.rect.y &&
             y < clip.rect.y + clip.rect.h;
    case ClipKind::kRoundedRect: {
      float rx[4];
      float ry[4];
      ClampRoundedRadii(clip, rx, ry);
      return PointInRoundedRectXY(x, y, clip.rect, rx, ry);
    }
    case ClipKind::kPath:
      if (x < clip.bounds.min_x || x > clip.bounds.max_x || y < clip.bounds.min_y ||
          y > clip.bounds.max_y) {
        return false;
      }
      return PointInFill(x, y, clip.segments, clip.rule);
  }
  return false;
}

bool InsideClips(const std::vector<Clip>& clips, float x, float y) {
  for (const Clip& clip : clips) {
    if (clip.kind == ClipKind::kRect) {
      if (x < clip.rect.x || x >= clip.rect.x + clip.rect.w || y < clip.rect.y ||
          y >= clip.rect.y + clip.rect.h) {
        return false;
      }
      continue;
    }
    if (clip.empty) {
      return false;
    }
    if (!ClipContainsPoint(clip, x, y)) {
      return false;
    }
  }
  return true;
}

bool HasShapeClips(const std::vector<Clip>& clips) {
  for (const Clip& clip : clips) {
    if (clip.kind != ClipKind::kRect) {
      return true;
    }
  }
  return false;
}

bool ClipSetCoversBounds(const std::vector<Clip>& clips, float x0, float y0, float x1, float y1) {
  if (x1 <= x0 || y1 <= y0) {
    return false;
  }
  for (const Clip& clip : clips) {
    if (!ClipCoversRect(clip, x0, y0, x1, y1)) {
      return false;
    }
  }
  return true;
}

bool ComputeClipPixelScissor(const std::vector<Clip>& clips, const Surface& surface, int* x0,
                             int* y0, int* x1, int* y1) {
  if (surface.width <= 0 || surface.height <= 0) {
    return false;
  }
  float min_x = 0.0f;
  float min_y = 0.0f;
  float max_x = static_cast<float>(surface.width);
  float max_y = static_cast<float>(surface.height);
  for (const Clip& clip : clips) {
    if (clip.empty) {
      return false;
    }
    min_x = std::max(min_x, clip.bounds.min_x);
    min_y = std::max(min_y, clip.bounds.min_y);
    max_x = std::min(max_x, clip.bounds.max_x);
    max_y = std::min(max_y, clip.bounds.max_y);
  }
  if (min_x >= max_x || min_y >= max_y) {
    return false;
  }
  const int px0 = std::clamp(static_cast<int>(std::floor(min_x)), 0, surface.width);
  const int py0 = std::clamp(static_cast<int>(std::floor(min_y)), 0, surface.height);
  const int px1 = std::clamp(static_cast<int>(std::ceil(max_x)), 0, surface.width);
  const int py1 = std::clamp(static_cast<int>(std::ceil(max_y)), 0, surface.height);
  if (px0 >= px1 || py0 >= py1) {
    return false;
  }
  *x0 = px0;
  *y0 = py0;
  *x1 = px1;
  *y1 = py1;
  return true;
}

bool ClipRowEvaluator::Initialize(const std::vector<Clip>& clips, const Surface& surface,
                                  const float* cover_bounds) {
  clips_ = &clips;
  shape_clips_.clear();
  rounded_only_clip_ = nullptr;
  has_shape_clips_ = false;
  valid_ = false;
  int px0 = 0;
  int py0 = 0;
  int px1 = 0;
  int py1 = 0;
  if (!ComputeClipPixelScissor(clips, surface, &px0, &py0, &px1, &py1)) {
    return false;
  }
  scissor_x0_ = px0;
  scissor_y0_ = py0;
  scissor_x1_ = px1;
  scissor_y1_ = py1;
  rect_x0_ = static_cast<float>(px0);
  rect_x1_ = static_cast<float>(px1);
  rect_y0_ = static_cast<float>(py0);
  rect_y1_ = static_cast<float>(py1);
  for (const Clip& clip : clips) {
    if (clip.kind == ClipKind::kRect) {
      continue;
    }
    if (cover_bounds != nullptr &&
        ClipCoversRect(clip, cover_bounds[0], cover_bounds[1], cover_bounds[2], cover_bounds[3])) {
      continue;
    }
    shape_clips_.push_back(&clip);
    has_shape_clips_ = true;
  }
  if (shape_clips_.size() == 1 && shape_clips_[0]->kind == ClipKind::kRoundedRect) {
    const Clip& clip = *shape_clips_[0];
    float top_influence = 0.0f;
    float bottom_influence = 0.0f;
    RoundedInteriorInfluence(clip, &top_influence, &bottom_influence);
    rounded_only_clip_ = &clip;
    rounded_top_limit_ = clip.rect.y + top_influence;
    rounded_bottom_limit_ = clip.rect.y + clip.rect.h - bottom_influence;
  }
  valid_ = true;
  return true;
}

void ClipRowEvaluator::ComputeClipSpans(const Clip& clip, float y, std::vector<Span>* out) {
  if (clip.kind == ClipKind::kRoundedRect) {
    float start = 0.0f;
    float end = 0.0f;
    if (RoundedClipSpan(clip, y, &start, &end)) {
      out->push_back(Span{start, end});
    }
    return;
  }
  if (clip.kind == ClipKind::kPath) {
    PathClipSpans(clip, y, &crossings_, out);
  }
}

void ClipRowEvaluator::IntersectSpans(const std::vector<Span>& a, const std::vector<Span>& b,
                                      std::vector<Span>* out) {
  out->clear();
  size_t left = 0;
  size_t right = 0;
  while (left < a.size() && right < b.size()) {
    const float start = std::max(a[left].start, b[right].start);
    const float end = std::min(a[left].end, b[right].end);
    if (end > start) {
      out->push_back(Span{start, end});
    }
    if (a[left].end < b[right].end) {
      ++left;
    } else {
      ++right;
    }
  }
}

void ClipRowEvaluator::SpansAt(float y, std::vector<Span>* out) {
  out->clear();
  if (!valid_ || y < rect_y0_ || y >= rect_y1_) {
    return;
  }
  if (rounded_only_clip_ != nullptr && y >= rounded_top_limit_ && y <= rounded_bottom_limit_) {
    const wy_rect& rect = rounded_only_clip_->rect;
    const float start = std::max(rect.x, rect_x0_);
    const float end = std::min(rect.x + rect.w, rect_x1_);
    if (end > start) {
      out->push_back(Span{start, end});
    }
    return;
  }
  current_spans_.clear();
  current_spans_.push_back(Span{rect_x0_, rect_x1_});
  for (const Clip* clip : shape_clips_) {
    clip_spans_.clear();
    ComputeClipSpans(*clip, y, &clip_spans_);
    if (clip_spans_.empty()) {
      return;
    }
    // Keep row-band accumulation in intersection_a_ untouched; SpansAt uses
    // intersection_b_ as its per-sample intersection scratch.
    IntersectSpans(current_spans_, clip_spans_, &intersection_b_);
    current_spans_.swap(intersection_b_);
    if (current_spans_.empty()) {
      return;
    }
  }
  *out = current_spans_;
}

bool ClipRowEvaluator::BuildRowBands(int y) {
  union_columns_.clear();
  full_columns_.clear();
  edge_columns_.clear();
  if (!valid_ || y < scissor_y0_ || y >= scissor_y1_) {
    return false;
  }
  if (rounded_only_clip_ != nullptr) {
    const float sample_min = static_cast<float>(y) + 0.5f / static_cast<float>(kClipSubSamples);
    const float sample_max =
        static_cast<float>(y) + 1.0f - 0.5f / static_cast<float>(kClipSubSamples);
    if (sample_min >= rounded_top_limit_ && sample_max <= rounded_bottom_limit_) {
      const wy_rect& rect = rounded_only_clip_->rect;
      const float start = std::max(rect.x, rect_x0_);
      const float end = std::min(rect.x + rect.w, rect_x1_);
      if (end <= start) {
        return false;
      }
      if (start == std::floor(start) && end == std::floor(end)) {
        const int x0 = std::clamp(static_cast<int>(start), scissor_x0_, scissor_x1_);
        const int x1 = std::clamp(static_cast<int>(end), scissor_x0_, scissor_x1_);
        if (x1 <= x0) {
          return false;
        }
        union_columns_.emplace_back(x0, x1);
        full_columns_.emplace_back(x0, x1);
        return true;
      }
    }
  }
  const float base = static_cast<float>(y);
  intersection_a_.clear();
  for (int sub = 0; sub < kClipSubSamples; ++sub) {
    const float sample_y =
        base + (static_cast<float>(sub) + 0.5f) / static_cast<float>(kClipSubSamples);
    SpansAt(sample_y, &sub_spans_[sub]);
    intersection_a_.insert(intersection_a_.end(), sub_spans_[sub].begin(), sub_spans_[sub].end());
  }
  if (intersection_a_.empty()) {
    return false;
  }
  std::sort(intersection_a_.begin(), intersection_a_.end(),
            [](const Span& a, const Span& b) { return a.start < b.start; });
  intersection_b_.clear();
  for (const Span& span : intersection_a_) {
    if (!intersection_b_.empty() && span.start <= intersection_b_.back().end) {
      intersection_b_.back().end = std::max(intersection_b_.back().end, span.end);
    } else {
      intersection_b_.push_back(span);
    }
  }
  for (const Span& span : intersection_b_) {
    const int start =
        std::clamp(static_cast<int>(std::floor(span.start)), scissor_x0_, scissor_x1_);
    const int end = std::clamp(static_cast<int>(std::ceil(span.end)), scissor_x0_, scissor_x1_);
    AppendColumnRange(&union_columns_, start, end);
  }
  if (union_columns_.empty()) {
    return false;
  }

  current_spans_ = sub_spans_[0];
  for (int sub = 1; sub < kClipSubSamples && !current_spans_.empty(); ++sub) {
    IntersectSpans(current_spans_, sub_spans_[sub], &intersection_a_);
    current_spans_.swap(intersection_a_);
  }
  for (const Span& span : current_spans_) {
    const int start = std::clamp(static_cast<int>(std::ceil(span.start - kSpanEpsilon)),
                                 scissor_x0_, scissor_x1_);
    const int end =
        std::clamp(static_cast<int>(std::floor(span.end + kSpanEpsilon)), scissor_x0_, scissor_x1_);
    AppendColumnRange(&full_columns_, start, end);
  }
  size_t full_index = 0;
  for (const auto& range : union_columns_) {
    int cursor = range.first;
    while (cursor < range.second) {
      while (full_index < full_columns_.size() && full_columns_[full_index].second <= cursor) {
        ++full_index;
      }
      if (full_index >= full_columns_.size() || full_columns_[full_index].first >= range.second) {
        edge_columns_.emplace_back(cursor, range.second);
        break;
      }
      if (full_columns_[full_index].first > cursor) {
        edge_columns_.emplace_back(cursor, full_columns_[full_index].first);
      }
      cursor = std::max(cursor, full_columns_[full_index].second);
    }
  }
  return true;
}

float ClipRowEvaluator::EdgeCoverage(int column) const {
  const float x0 = static_cast<float>(column);
  const float x1 = x0 + 1.0f;
  float total = 0.0f;
  for (int sub = 0; sub < kClipSubSamples; ++sub) {
    for (const Span& span : sub_spans_[sub]) {
      if (span.end <= x0) {
        continue;
      }
      if (span.start >= x1) {
        break;
      }
      total += std::min(x1, span.end) - std::max(x0, span.start);
    }
  }
  return std::clamp(total / static_cast<float>(kClipSubSamples), 0.0f, 1.0f);
}

float ClipRowEvaluator::ColumnCoverage(int column) const {
  for (const auto& range : full_columns_) {
    if (column < range.first) {
      break;
    }
    if (column < range.second) {
      return 1.0f;
    }
  }
  return EdgeCoverage(column);
}

void DrawCpuImage(Surface& surface, const Image& image, wy_rect dst, const PaintState& state,
                  const std::vector<Clip>& clips) {
  if (dst.w <= 0.0f || dst.h <= 0.0f || image.width == 0 || image.height == 0) {
    return;
  }
  Affine2D inverse;
  if (!AffineInvert(state.transform, &inverse)) {
    return;
  }
  Bounds local{dst.x, dst.y, dst.x + dst.w, dst.y + dst.h};
  Bounds world;
  TransformBounds(state.transform, local, &world);
  int clip_x0 = 0;
  int clip_y0 = 0;
  int clip_x1 = surface.width;
  int clip_y1 = surface.height;
  if (!clips.empty() &&
      !ComputeClipPixelScissor(clips, surface, &clip_x0, &clip_y0, &clip_x1, &clip_y1)) {
    return;
  }
  const int x0 = std::max(clip_x0, static_cast<int>(std::floor(world.min_x)));
  const int y0 = std::max(clip_y0, static_cast<int>(std::floor(world.min_y)));
  const int x1 = std::min(clip_x1, static_cast<int>(std::ceil(world.max_x)));
  const int y1 = std::min(clip_y1, static_cast<int>(std::ceil(world.max_y)));
  if (x0 >= x1 || y0 >= y1) {
    return;
  }
  const bool shape_clips = HasShapeClips(clips);
  ClipRowEvaluator clip_eval;
  if (shape_clips && !clip_eval.Initialize(clips, surface)) {
    return;
  }
  std::vector<Span> spans;
  const float* byte_to_float = ByteToFloatTable();
  for (int y = y0; y < y1; ++y) {
    const float sample_y = static_cast<float>(y) + 0.5f;
    if (shape_clips) {
      clip_eval.SpansAt(sample_y, &spans);
      if (spans.empty()) {
        continue;
      }
    }
    for (int x = x0; x < x1; ++x) {
      const float sample_x = static_cast<float>(x) + 0.5f;
      if (shape_clips) {
        bool inside = false;
        for (const Span& span : spans) {
          if (sample_x < span.start) {
            break;
          }
          if (sample_x < span.end) {
            inside = true;
            break;
          }
        }
        if (!inside) {
          continue;
        }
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
      const Color color{byte_to_float[pixel[0]], byte_to_float[pixel[1]], byte_to_float[pixel[2]],
                        byte_to_float[pixel[3]]};
      BlendPixel(surface, x, y, color, state.opacity, state.blend);
    }
  }
}

void CompositeImage(Surface& target, const Image& source, int offset_x, int offset_y, float opacity,
                    int32_t blend, const std::vector<Clip>& clips) {
  if (source.width == 0 || source.height == 0 || source.rgba.empty()) {
    return;
  }
  int clip_x0 = 0;
  int clip_y0 = 0;
  int clip_x1 = target.width;
  int clip_y1 = target.height;
  if (!clips.empty() &&
      !ComputeClipPixelScissor(clips, target, &clip_x0, &clip_y0, &clip_x1, &clip_y1)) {
    return;
  }
  const int source_width = static_cast<int>(source.width);
  const int source_height = static_cast<int>(source.height);
  const int sx0 = std::max(0, clip_x0 - offset_x);
  const int sx1 = std::min(source_width, clip_x1 - offset_x);
  const int sy0 = std::max(0, clip_y0 - offset_y);
  const int sy1 = std::min(source_height, clip_y1 - offset_y);
  if (sx0 >= sx1 || sy0 >= sy1) {
    return;
  }
  const bool has_shape_clips = HasShapeClips(clips);
  ClipRowEvaluator evaluator;
  if (has_shape_clips && !evaluator.Initialize(clips, target)) {
    return;
  }
  std::vector<Span> spans;
  const float* byte_to_float = ByteToFloatTable();
  for (int y = sy0; y < sy1; ++y) {
    const int ty = offset_y + y;
    if (ty < clip_y0 || ty >= clip_y1) {
      continue;
    }
    if (has_shape_clips) {
      evaluator.SpansAt(static_cast<float>(ty) + 0.5f, &spans);
      if (spans.empty()) {
        continue;
      }
    }
    const uint8_t* row = source.rgba.data() + static_cast<size_t>(y) * source.stride;
    for (int x = sx0; x < sx1; ++x) {
      const int tx = offset_x + x;
      if (has_shape_clips) {
        const float center_x = static_cast<float>(tx) + 0.5f;
        bool inside = false;
        for (const Span& span : spans) {
          if (center_x < span.start) {
            break;
          }
          if (center_x < span.end) {
            inside = true;
            break;
          }
        }
        if (!inside) {
          continue;
        }
      }
      const uint8_t* pixel = row + static_cast<size_t>(x) * 4;
      if (pixel[3] == 0) {
        continue;
      }
      const Color color{byte_to_float[pixel[0]], byte_to_float[pixel[1]], byte_to_float[pixel[2]],
                        byte_to_float[pixel[3]]};
      BlendPixel(target, tx, ty, color, opacity, blend);
    }
  }
}

}  // namespace wenyi::software
