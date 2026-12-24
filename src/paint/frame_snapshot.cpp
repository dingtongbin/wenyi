// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "paint/frame_snapshot.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

#include "core/internal.h"

namespace wenyi {
namespace {

// Reuses a recycled snapshot's command slots in order. Commands of the same
// kind keep their nested allocation capacity when rewritten.
class CommandBuilder {
 public:
  explicit CommandBuilder(FrameSnapshot& snapshot) : commands_(snapshot.commands), cursor_(0) {}
  ~CommandBuilder() { Finish(); }

  CommandBuilder(const CommandBuilder&) = delete;
  CommandBuilder& operator=(const CommandBuilder&) = delete;

  PaintCommand& Emit(PaintCommandKind kind) {
    if (cursor_ == commands_.size()) {
      commands_.emplace_back(kind);
    } else {
      commands_[cursor_].Prepare(kind);
    }
    return commands_[cursor_++];
  }

  // Rect payloads overwrite every field (including radius and paint state), so
  // a recycled rect command of the same kind needs no zero-fill before reuse.
  PaintCommand& EmitRect() {
    if (cursor_ == commands_.size()) {
      commands_.emplace_back(PaintCommandKind::kRect);
    } else {
      PaintCommand& command = commands_[cursor_];
      if (command.kind != PaintCommandKind::kRect) {
        command.Prepare(PaintCommandKind::kRect);
      }
    }
    return commands_[cursor_++];
  }

  size_t Mark() const { return cursor_; }

  void Reset(size_t mark) { cursor_ = mark; }

  void Finish() {
    if (commands_.size() > cursor_) {
      commands_.resize(cursor_);
    }
  }

 private:
  std::vector<PaintCommand>& commands_;
  size_t cursor_;
};

constexpr float kSnapTransformEpsilon = 1.0e-6f;
constexpr float kSnapUniformScaleTolerance = 1.0e-5f;
constexpr double kSnapCoordinateLimit = 1.0e7;

struct DevicePixelRect {
  int x0 = 0;
  int y0 = 0;
  int x1 = 0;
  int y1 = 0;
};

bool AxisAlignedScaleTransform(const Affine2D& transform) {
  for (float value : transform.m) {
    if (!std::isfinite(value)) {
      return false;
    }
  }
  // Only exact axis-aligned scale/translation transforms are snapped. Any
  // rotated or skewed transform keeps its subpixel geometry for path AA.
  return transform.m[1] == 0.0f && transform.m[2] == 0.0f &&
         transform.m[0] > kSnapTransformEpsilon && transform.m[3] > kSnapTransformEpsilon;
}

bool UniformScaleTransform(const Affine2D& transform) {
  const float scale = std::max(transform.m[0], transform.m[3]);
  return std::fabs(transform.m[0] - transform.m[3]) <= kSnapUniformScaleTolerance * scale;
}

int RoundDeviceCoordinate(double value) { return static_cast<int>(std::floor(value + 0.5)); }

// Maps an integer device edge back into local space. When float rounding
// prevents an exact round trip, the local value is biased toward the interior
// of the rectangle so the snapped edge never leaks partial coverage into the
// neighboring pixel.
float DeviceEdgeToLocal(int edge, float scale, float offset, bool min_edge) {
  const float target = static_cast<float>(edge);
  float local = (target - offset) / scale;
  auto world = [scale, offset](float value) { return scale * value + offset; };
  const float inside_direction =
      min_edge ? std::numeric_limits<float>::infinity() : -std::numeric_limits<float>::infinity();
  const float target_direction = -inside_direction;
  const float mapped = world(local);
  if (mapped == target) {
    return local;
  }
  const bool outside = min_edge ? mapped < target : mapped > target;
  if (!outside) {
    // Try to land exactly on the edge from the interior side; an exact hit
    // keeps full interior pixel coverage instead of a 1-LSB darkened edge.
    float candidate = local;
    for (int step = 0; step < 4; ++step) {
      candidate = std::nextafter(candidate, target_direction);
      if (world(candidate) == target) {
        return candidate;
      }
    }
    return local;
  }
  for (int step = 0; step < 8; ++step) {
    local = std::nextafter(local, inside_direction);
    if (world(local) == target) {
      return local;
    }
    const bool now_inside = min_edge ? world(local) >= target : world(local) <= target;
    if (now_inside) {
      break;
    }
  }
  return local;
}

bool SnapDeviceRect(const wy_rect& rect, const Affine2D& transform, bool minimum_one_pixel,
                    DevicePixelRect* out) {
  if (!AxisAlignedScaleTransform(transform) || !(rect.w > 0.0f) || !(rect.h > 0.0f)) {
    return false;
  }
  const double sx = static_cast<double>(transform.m[0]);
  const double sy = static_cast<double>(transform.m[3]);
  const double tx = static_cast<double>(transform.m[4]);
  const double ty = static_cast<double>(transform.m[5]);
  const double dx0 = sx * static_cast<double>(rect.x) + tx;
  const double dy0 = sy * static_cast<double>(rect.y) + ty;
  const double dx1 = sx * static_cast<double>(rect.x + rect.w) + tx;
  const double dy1 = sy * static_cast<double>(rect.y + rect.h) + ty;
  if (!std::isfinite(dx0) || !std::isfinite(dy0) || !std::isfinite(dx1) || !std::isfinite(dy1) ||
      std::fabs(dx0) > kSnapCoordinateLimit || std::fabs(dy0) > kSnapCoordinateLimit ||
      std::fabs(dx1) > kSnapCoordinateLimit || std::fabs(dy1) > kSnapCoordinateLimit) {
    return false;
  }
  int x0 = RoundDeviceCoordinate(dx0);
  int y0 = RoundDeviceCoordinate(dy0);
  int x1 = RoundDeviceCoordinate(dx1);
  int y1 = RoundDeviceCoordinate(dy1);
  x1 = std::max(x1, x0);
  y1 = std::max(y1, y0);
  if (minimum_one_pixel) {
    if (x1 == x0) {
      ++x1;
    }
    if (y1 == y0) {
      ++y1;
    }
  }
  out->x0 = x0;
  out->y0 = y0;
  out->x1 = x1;
  out->y1 = y1;
  return true;
}

wy_rect LocalRectFromDevice(const DevicePixelRect& device, const Affine2D& transform) {
  const float x0 = DeviceEdgeToLocal(device.x0, transform.m[0], transform.m[4], true);
  const float y0 = DeviceEdgeToLocal(device.y0, transform.m[3], transform.m[5], true);
  const float x1 = DeviceEdgeToLocal(device.x1, transform.m[0], transform.m[4], false);
  const float y1 = DeviceEdgeToLocal(device.y1, transform.m[3], transform.m[5], false);
  return wy_rect{x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
}

wy_rect SnapRectToDevice(const wy_rect& rect, const Affine2D& transform, bool minimum_one_pixel) {
  DevicePixelRect device;
  if (!SnapDeviceRect(rect, transform, minimum_one_pixel, &device)) {
    return rect;
  }
  return LocalRectFromDevice(device, transform);
}

float SnapRadiusToDevice(float radius, const Affine2D& transform) {
  if (!(radius > 0.0f) || !UniformScaleTransform(transform)) {
    return radius;
  }
  const double scaled = static_cast<double>(radius) * static_cast<double>(transform.m[0]);
  if (!std::isfinite(scaled) || scaled > kSnapCoordinateLimit) {
    return radius;
  }
  return static_cast<float>(RoundDeviceCoordinate(scaled)) / transform.m[0];
}

int SnapBorderThickness(float width, float scale) {
  if (!(width > 0.0f) || !std::isfinite(width)) {
    return 0;
  }
  const double scaled = static_cast<double>(width) * static_cast<double>(scale);
  if (!std::isfinite(scaled) || scaled > kSnapCoordinateLimit) {
    return 0;
  }
  return std::max(1, RoundDeviceCoordinate(scaled));
}

void EmitRectCommand(CommandBuilder& builder, wy_rect rect, wy_color color, const float radius[4],
                     const PaintState& state) {
  if (color.a == 0 || rect.w <= 0.0f || rect.h <= 0.0f) {
    return;
  }
  PaintCommand& command = builder.EmitRect();
  command.rect.rect = rect;
  command.rect.color = color;
  if (radius != nullptr) {
    std::memcpy(command.rect.radius, radius, sizeof(command.rect.radius));
  } else {
    command.rect.radius[0] = 0.0f;
    command.rect.radius[1] = 0.0f;
    command.rect.radius[2] = 0.0f;
    command.rect.radius[3] = 0.0f;
  }
  command.rect.state = state;
}

void EmitRect(CommandBuilder& builder, wy_rect rect, wy_color color, const float radius[4],
              const PaintState& state) {
  if (color.a == 0 || rect.w <= 0.0f || rect.h <= 0.0f) {
    return;
  }
  const Affine2D& transform = state.transform;
  const bool identity = transform.m[0] == 1.0f && transform.m[1] == 0.0f &&
                        transform.m[2] == 0.0f && transform.m[3] == 1.0f &&
                        transform.m[4] == 0.0f && transform.m[5] == 0.0f;
  const bool integral =
      std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.w) &&
      std::isfinite(rect.h) && std::floor(rect.x) == rect.x && std::floor(rect.y) == rect.y &&
      std::floor(rect.x + rect.w) == rect.x + rect.w &&
      std::floor(rect.y + rect.h) == rect.y + rect.h && std::fabs(rect.x) <= kSnapCoordinateLimit &&
      std::fabs(rect.y) <= kSnapCoordinateLimit &&
      std::fabs(rect.x + rect.w) <= kSnapCoordinateLimit &&
      std::fabs(rect.y + rect.h) <= kSnapCoordinateLimit;
  if (identity && integral) {
    // An identity transform already maps integral layout edges to exact integer
    // device pixels; skip the general snap/round-trip path for this common case.
    if (radius == nullptr) {
      EmitRectCommand(builder, rect, color, nullptr, state);
      return;
    }
    float snapped_radius[4] = {radius[0], radius[1], radius[2], radius[3]};
    for (float& value : snapped_radius) {
      value = SnapRadiusToDevice(value, transform);
    }
    EmitRectCommand(builder, rect, color, snapped_radius, state);
    return;
  }
  DevicePixelRect device;
  if (!SnapDeviceRect(rect, transform, true, &device)) {
    EmitRectCommand(builder, rect, color, radius, state);
    return;
  }
  const wy_rect snapped = LocalRectFromDevice(device, transform);
  if (radius == nullptr) {
    EmitRectCommand(builder, snapped, color, nullptr, state);
    return;
  }
  float snapped_radius[4] = {radius[0], radius[1], radius[2], radius[3]};
  for (float& value : snapped_radius) {
    value = SnapRadiusToDevice(value, transform);
  }
  EmitRectCommand(builder, snapped, color, snapped_radius, state);
}

void TransformPathVerbs(std::vector<PathVerb>* verbs, const Affine2D& transform) {
  for (PathVerb& verb : *verbs) {
    int count = 0;
    if (verb.kind == PathVerbKind::kCubicTo) {
      count = 6;
    } else if (verb.kind == PathVerbKind::kQuadTo) {
      count = 4;
    } else if (verb.kind == PathVerbKind::kMoveTo || verb.kind == PathVerbKind::kLineTo) {
      count = 2;
    }
    for (int index = 0; index + 1 < count; index += 2) {
      float x = 0.0f;
      float y = 0.0f;
      AffineApply(transform, verb.values[index], verb.values[index + 1], &x, &y);
      verb.values[index] = x;
      verb.values[index + 1] = y;
    }
  }
}

wy_rect EmitClipRect(CommandBuilder& builder, wy_rect rect, const PaintState& state) {
  const wy_rect snapped = SnapRectToDevice(rect, state.transform, true);
  PaintCommand& clip = builder.Emit(PaintCommandKind::kPushClipRect);
  clip.clip.rect = true;
  clip.clip.rect_value = snapped;
  clip.clip.transform = state.transform;
  return snapped;
}

void AppendRoundedRectContour(std::vector<PathVerb>& verbs, const wy_rect& rect, const float rx[4],
                              const float ry[4]) {
  const float x0 = rect.x;
  const float y0 = rect.y;
  const float x1 = rect.x + rect.w;
  const float y1 = rect.y + rect.h;
  float cx[4];
  float cy[4];
  for (int index = 0; index < 4; ++index) {
    cx[index] = std::clamp(rx[index], 0.0f, rect.w * 0.5f);
    cy[index] = std::clamp(ry[index], 0.0f, rect.h * 0.5f);
  }
  auto move = [&](float x, float y) {
    PathVerb verb;
    verb.kind = PathVerbKind::kMoveTo;
    verb.values[0] = x;
    verb.values[1] = y;
    verbs.push_back(verb);
  };
  auto line = [&](float x, float y) {
    PathVerb verb;
    verb.kind = PathVerbKind::kLineTo;
    verb.values[0] = x;
    verb.values[1] = y;
    verbs.push_back(verb);
  };
  auto cubic = [&](float c1x, float c1y, float c2x, float c2y, float x, float y) {
    PathVerb verb;
    verb.kind = PathVerbKind::kCubicTo;
    verb.values[0] = c1x;
    verb.values[1] = c1y;
    verb.values[2] = c2x;
    verb.values[3] = c2y;
    verb.values[4] = x;
    verb.values[5] = y;
    verbs.push_back(verb);
  };
  constexpr float kKappa = 0.5522847498f;
  move(x0 + cx[0], y0);
  line(x1 - cx[1], y0);
  if (cx[1] > 0.0f && cy[1] > 0.0f) {
    cubic(x1 - cx[1] + cx[1] * kKappa, y0, x1, y0 + cy[1] - cy[1] * kKappa, x1, y0 + cy[1]);
  } else {
    line(x1, y0);
  }
  line(x1, y1 - cy[2]);
  if (cx[2] > 0.0f && cy[2] > 0.0f) {
    cubic(x1, y1 - cy[2] + cy[2] * kKappa, x1 - cx[2] + cx[2] * kKappa, y1, x1 - cx[2], y1);
  } else {
    line(x1, y1);
  }
  line(x0 + cx[3], y1);
  if (cx[3] > 0.0f && cy[3] > 0.0f) {
    cubic(x0 + cx[3] - cx[3] * kKappa, y1, x0, y1 - cy[3] + cy[3] * kKappa, x0, y1 - cy[3]);
  } else {
    line(x0, y1);
  }
  line(x0, y0 + cy[0]);
  if (cx[0] > 0.0f && cy[0] > 0.0f) {
    cubic(x0, y0 + cy[0] - cy[0] * kKappa, x0 + cx[0] - cx[0] * kKappa, y0, x0 + cx[0], y0);
  } else {
    line(x0, y0);
  }
  PathVerb close;
  close.kind = PathVerbKind::kClose;
  verbs.push_back(close);
}

bool HasRoundedBorderRadius(const wy_style& style) {
  bool rounded = false;
  for (float radius : style.border_radius) {
    if (!std::isfinite(radius) || std::fabs(radius) > kSnapCoordinateLimit) {
      return false;
    }
    rounded = rounded || radius > 0.0f;
  }
  return rounded;
}

struct RoundedPaddingGeometry {
  wy_rect rect;
  float rx[4] = {};
  float ry[4] = {};
};

// Resolves the padding-box geometry shared by an opaque rounded border's
// background fill and overflow clips. Inner radii follow CSS:
// max(0, outer_radius - border_width) per corner axis. When the border box
// snaps to device pixels the geometry mirrors EmitBorder's snapped inner
// contour so fills and clipped children meet the border ring without a seam.
bool ResolveRoundedPaddingGeometry(const Node& node, const PaintState& state,
                                   RoundedPaddingGeometry* out) {
  const wy_style& style = node.style;
  const wy_rect rect = node.layout;
  const float top = style.border_width[0];
  const float right = style.border_width[1];
  const float bottom = style.border_width[2];
  const float left = style.border_width[3];
  const bool finite_borders =
      std::isfinite(top) && std::isfinite(right) && std::isfinite(bottom) && std::isfinite(left) &&
      std::fabs(top) <= kSnapCoordinateLimit && std::fabs(right) <= kSnapCoordinateLimit &&
      std::fabs(bottom) <= kSnapCoordinateLimit && std::fabs(left) <= kSnapCoordinateLimit;
  if (!finite_borders || !HasRoundedBorderRadius(style)) {
    return false;
  }
  const double sx = static_cast<double>(state.transform.m[0]);
  const double sy = static_cast<double>(state.transform.m[3]);
  const auto scaled_in_range = [](float width, double scale) {
    return width <= 0.0f || static_cast<double>(width) * scale <= kSnapCoordinateLimit;
  };
  const bool borders_in_range = scaled_in_range(top, sy) && scaled_in_range(right, sx) &&
                                scaled_in_range(bottom, sy) && scaled_in_range(left, sx);
  DevicePixelRect outer_device;
  if (borders_in_range && SnapDeviceRect(rect, state.transform, true, &outer_device)) {
    const int top_px = SnapBorderThickness(top, state.transform.m[3]);
    const int right_px = SnapBorderThickness(right, state.transform.m[0]);
    const int bottom_px = SnapBorderThickness(bottom, state.transform.m[3]);
    const int left_px = SnapBorderThickness(left, state.transform.m[0]);
    const DevicePixelRect inner_device{outer_device.x0 + left_px, outer_device.y0 + top_px,
                                       outer_device.x1 - right_px, outer_device.y1 - bottom_px};
    if (inner_device.x1 > inner_device.x0 && inner_device.y1 > inner_device.y0) {
      out->rect = LocalRectFromDevice(inner_device, state.transform);
      const bool uniform_scale = UniformScaleTransform(state.transform);
      for (int index = 0; index < 4; ++index) {
        const float radius = std::max(0.0f, style.border_radius[index]);
        const float outer_radius =
            uniform_scale ? SnapRadiusToDevice(radius, state.transform) : radius;
        const int horizontal_px = (index == 0 || index == 3) ? left_px : right_px;
        const int vertical_px = (index == 0 || index == 1) ? top_px : bottom_px;
        const float horizontal = static_cast<float>(horizontal_px) / state.transform.m[0];
        const float vertical = static_cast<float>(vertical_px) / state.transform.m[3];
        out->rx[index] = std::max(0.0f, outer_radius - horizontal);
        out->ry[index] = std::max(0.0f, outer_radius - vertical);
      }
      return true;
    }
  }
  out->rect = wy_rect{rect.x + left, rect.y + top, std::max(0.0f, rect.w - left - right),
                      std::max(0.0f, rect.h - top - bottom)};
  if (!(out->rect.w > 0.0f) || !(out->rect.h > 0.0f)) {
    return false;
  }
  for (int index = 0; index < 4; ++index) {
    const float radius = std::max(0.0f, style.border_radius[index]);
    const float horizontal = (index == 0 || index == 3) ? left : right;
    const float vertical = (index == 0 || index == 1) ? top : bottom;
    out->rx[index] = std::max(0.0f, radius - horizontal);
    out->ry[index] = std::max(0.0f, radius - vertical);
  }
  return true;
}

void EmitClipRoundedRect(CommandBuilder& builder, const wy_rect& rect, const float rx[4],
                         const float ry[4], const PaintState& state) {
  PaintCommand& clip = builder.Emit(PaintCommandKind::kPushClipPath);
  clip.clip.rect = false;
  clip.clip.fill_rule = WY_FILL_NONZERO;
  clip.clip.transform = state.transform;
  clip.clip.rounded = true;
  clip.clip.rounded_rect = rect;
  std::memcpy(clip.clip.rounded_radius_x, rx, sizeof(clip.clip.rounded_radius_x));
  std::memcpy(clip.clip.rounded_radius_y, ry, sizeof(clip.clip.rounded_radius_y));
  AppendRoundedRectContour(clip.clip.verbs, rect, rx, ry);
}

wy_color EffectiveBorderColor(const wy_style& style, int side) {
  const wy_color side_color = style.border_colors[side];
  return side_color.a != 0 ? side_color : style.border_color;
}

bool SamePaintColor(const wy_color& a, const wy_color& b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

bool HasUniformOpaqueRoundedBorder(const wy_style& style) {
  float width = 0.0f;
  for (int index = 0; index < 4; ++index) {
    if (!(style.border_width[index] > 0.0f) || !std::isfinite(style.border_width[index])) {
      return false;
    }
    if (index == 0) {
      width = style.border_width[index];
    } else if (style.border_width[index] != width) {
      return false;
    }
    if (EffectiveBorderColor(style, index).a != 255) {
      return false;
    }
  }
  return width > 0.0f && HasRoundedBorderRadius(style);
}

void EmitResolvedNodeBackground(CommandBuilder& builder, const RoundedPaddingGeometry& geometry,
                                wy_color color, const PaintState& state) {
  bool circular = true;
  for (int index = 0; index < 4; ++index) {
    if (geometry.rx[index] != geometry.ry[index]) {
      circular = false;
      break;
    }
  }
  if (circular) {
    // ResolveRoundedPaddingGeometry already produced the exact snapped local
    // rect and radii; emitting it directly avoids a second independent snap.
    EmitRectCommand(builder, geometry.rect, color, geometry.rx, state);
    return;
  }
  // Non-uniform axis scaling can resolve elliptical inner radii that the
  // scalar-radius rect command cannot represent; use the same contour form as
  // EmitBorder's inner ring hole.
  PaintCommand& paint = builder.Emit(PaintCommandKind::kPath);
  paint.path.state = state;
  paint.path.color = color;
  paint.path.fill_rule = WY_FILL_NONZERO;
  paint.path.shape = PaintShapeKind::kNone;
  AppendRoundedRectContour(paint.path.verbs, geometry.rect, geometry.rx, geometry.ry);
}

void EmitNodeBackground(CommandBuilder& builder, const Node& node, const PaintState& state) {
  const wy_style& style = node.style;
  if (style.background.a == 0 || node.layout.w <= 0.0f || node.layout.h <= 0.0f) {
    return;
  }
  RoundedPaddingGeometry geometry;
  if (HasUniformOpaqueRoundedBorder(style) &&
      ResolveRoundedPaddingGeometry(node, state, &geometry)) {
    // An opaque rounded border is part of the element's outer silhouette: the
    // background must not bleed through the border ring's antialiased outer
    // edge. Reuse the exact padding-box geometry the border ring resolves so
    // fractional styles and scaled layouts cannot leave an inner seam.
    EmitResolvedNodeBackground(builder, geometry, style.background, state);
    return;
  }
  EmitRect(builder, node.layout, style.background, style.border_radius, state);
}

void EmitBorder(CommandBuilder& builder, const Node& node, const PaintState& state) {
  const wy_style& style = node.style;
  wy_color side_colors[4];
  bool any_color = false;
  for (int side = 0; side < 4; ++side) {
    side_colors[side] = EffectiveBorderColor(style, side);
    any_color = any_color || side_colors[side].a != 0;
  }
  if (!any_color) {
    return;
  }
  const wy_color color = side_colors[0];
  const bool uniform_color = SamePaintColor(side_colors[0], side_colors[1]) &&
                             SamePaintColor(side_colors[0], side_colors[2]) &&
                             SamePaintColor(side_colors[0], side_colors[3]);
  const wy_rect rect = node.layout;
  const float top = style.border_width[0];
  const float right = style.border_width[1];
  const float bottom = style.border_width[2];
  const float left = style.border_width[3];
  bool rounded = false;
  for (float radius : style.border_radius) {
    rounded = rounded || radius > 0.0f;
  }
  const bool finite_borders =
      std::isfinite(top) && std::isfinite(right) && std::isfinite(bottom) && std::isfinite(left) &&
      std::fabs(top) <= kSnapCoordinateLimit && std::fabs(right) <= kSnapCoordinateLimit &&
      std::fabs(bottom) <= kSnapCoordinateLimit && std::fabs(left) <= kSnapCoordinateLimit;
  const double sx = static_cast<double>(state.transform.m[0]);
  const double sy = static_cast<double>(state.transform.m[3]);
  const auto scaled_in_range = [](float width, double scale) {
    return width <= 0.0f || static_cast<double>(width) * scale <= kSnapCoordinateLimit;
  };
  const bool borders_in_range = scaled_in_range(top, sy) && scaled_in_range(right, sx) &&
                                scaled_in_range(bottom, sy) && scaled_in_range(left, sx);
  DevicePixelRect outer_device;
  if (!finite_borders || !borders_in_range ||
      !SnapDeviceRect(rect, state.transform, true, &outer_device)) {
    const wy_rect inner_rect{rect.x + left, rect.y + top, rect.w - left - right,
                             rect.h - top - bottom};
    if (rounded && top > 0.0f && right > 0.0f && bottom > 0.0f && left > 0.0f &&
        inner_rect.w > 0.0f && inner_rect.h > 0.0f) {
      const float outer_rx[4] = {style.border_radius[0], style.border_radius[1],
                                 style.border_radius[2], style.border_radius[3]};
      const float horizontal[4] = {left, right, right, left};
      const float vertical[4] = {top, top, bottom, bottom};
      float inner_rx[4];
      float inner_ry[4];
      for (int index = 0; index < 4; ++index) {
        inner_rx[index] = std::max(0.0f, outer_rx[index] - horizontal[index]);
        inner_ry[index] = std::max(0.0f, outer_rx[index] - vertical[index]);
      }
      PaintCommand& paint = builder.Emit(PaintCommandKind::kPath);
      paint.path.state = state;
      paint.path.color = color;
      paint.path.fill_rule = WY_FILL_EVENODD;
      paint.path.shape = PaintShapeKind::kNone;
      AppendRoundedRectContour(paint.path.verbs, rect, outer_rx, outer_rx);
      AppendRoundedRectContour(paint.path.verbs, inner_rect, inner_rx, inner_ry);
      return;
    }
    if (top > 0.0f) {
      EmitRect(builder, wy_rect{rect.x, rect.y, rect.w, top}, side_colors[0], nullptr, state);
    }
    if (bottom > 0.0f) {
      EmitRect(builder, wy_rect{rect.x, rect.y + rect.h - bottom, rect.w, bottom}, side_colors[2],
               nullptr, state);
    }
    if (left > 0.0f) {
      EmitRect(builder, wy_rect{rect.x, rect.y + top, left, rect.h - top - bottom}, side_colors[3],
               nullptr, state);
    }
    if (right > 0.0f) {
      EmitRect(builder,
               wy_rect{rect.x + rect.w - right, rect.y + top, right, rect.h - top - bottom},
               side_colors[1], nullptr, state);
    }
    return;
  }

  const int top_px = SnapBorderThickness(top, state.transform.m[3]);
  const int right_px = SnapBorderThickness(right, state.transform.m[0]);
  const int bottom_px = SnapBorderThickness(bottom, state.transform.m[3]);
  const int left_px = SnapBorderThickness(left, state.transform.m[0]);
  const DevicePixelRect inner_device{outer_device.x0 + left_px, outer_device.y0 + top_px,
                                     outer_device.x1 - right_px, outer_device.y1 - bottom_px};
  if (rounded && top > 0.0f && right > 0.0f && bottom > 0.0f && left > 0.0f &&
      inner_device.x1 > inner_device.x0 && inner_device.y1 > inner_device.y0) {
    const wy_rect outer_local = LocalRectFromDevice(outer_device, state.transform);
    const wy_rect inner_local = LocalRectFromDevice(inner_device, state.transform);
    const bool uniform_scale = UniformScaleTransform(state.transform);
    float outer_rx[4] = {};
    float outer_ry[4] = {};
    float inner_rx[4] = {};
    float inner_ry[4] = {};
    for (int index = 0; index < 4; ++index) {
      const float radius = std::max(0.0f, style.border_radius[index]);
      const float outer_radius =
          uniform_scale ? SnapRadiusToDevice(radius, state.transform) : radius;
      outer_rx[index] = outer_radius;
      outer_ry[index] = outer_radius;
      const int horizontal_px = (index == 0 || index == 3) ? left_px : right_px;
      const int vertical_px = (index == 0 || index == 1) ? top_px : bottom_px;
      const float horizontal = static_cast<float>(horizontal_px) / state.transform.m[0];
      const float vertical = static_cast<float>(vertical_px) / state.transform.m[3];
      inner_rx[index] = std::max(0.0f, outer_radius - horizontal);
      inner_ry[index] = std::max(0.0f, outer_radius - vertical);
    }
    auto emit_ring = [&](const wy_color& ring_color) {
      PaintCommand& paint = builder.Emit(PaintCommandKind::kPath);
      paint.path.state = state;
      paint.path.color = ring_color;
      paint.path.fill_rule = WY_FILL_EVENODD;
      paint.path.shape = PaintShapeKind::kNone;
      AppendRoundedRectContour(paint.path.verbs, outer_local, outer_rx, outer_ry);
      AppendRoundedRectContour(paint.path.verbs, inner_local, inner_rx, inner_ry);
    };
    if (uniform_color) {
      emit_ring(color);
      return;
    }
    // Mixed per-side colors on a rounded ring: clip the exact outer/inner
    // contour ring to four corner-diagonal wedges, one per side, so each side
    // keeps its color while the rounded contour and inner arc stay intact.
    const float x0 = outer_local.x;
    const float y0 = outer_local.y;
    const float x1 = outer_local.x + outer_local.w;
    const float y1 = outer_local.y + outer_local.h;
    const float fx0 = std::max(left, 1.0e-3f);
    const float fy0 = std::max(top, 1.0e-3f);
    const float fx1 = std::max(right, 1.0e-3f);
    const float fy1 = std::max(bottom, 1.0e-3f);
    const float dx_tl = outer_rx[0] > 0.0f && outer_ry[0] > 0.0f ? outer_rx[0] : fx0;
    const float dy_tl = outer_rx[0] > 0.0f && outer_ry[0] > 0.0f ? outer_ry[0] : fy0;
    const float dx_tr = outer_rx[1] > 0.0f && outer_ry[1] > 0.0f ? outer_rx[1] : fx1;
    const float dy_tr = outer_rx[1] > 0.0f && outer_ry[1] > 0.0f ? outer_ry[1] : fy0;
    const float dx_br = outer_rx[2] > 0.0f && outer_ry[2] > 0.0f ? outer_rx[2] : fx1;
    const float dy_br = outer_rx[2] > 0.0f && outer_ry[2] > 0.0f ? outer_ry[2] : fy1;
    const float dx_bl = outer_rx[3] > 0.0f && outer_ry[3] > 0.0f ? outer_rx[3] : fx0;
    const float dy_bl = outer_rx[3] > 0.0f && outer_ry[3] > 0.0f ? outer_ry[3] : fy1;
    auto intersect_lines = [](float ax, float ay, float adx, float ady, float bx, float by,
                              float bdx, float bdy, float* out_x, float* out_y) {
      const float denom = adx * bdy - ady * bdx;
      if (std::fabs(denom) < 1.0e-6f) {
        *out_x = (ax + bx) * 0.5f;
        *out_y = (ay + by) * 0.5f;
        return;
      }
      const float t = ((bx - ax) * bdy - (by - ay) * bdx) / denom;
      *out_x = ax + t * adx;
      *out_y = ay + t * ady;
    };
    float top_x = 0.0f;
    float top_y = 0.0f;
    intersect_lines(x0, y0, dx_tl, dy_tl, x1, y0, -dx_tr, dy_tr, &top_x, &top_y);
    float right_x = 0.0f;
    float right_y = 0.0f;
    intersect_lines(x1, y0, -dx_tr, dy_tr, x1, y1, -dx_br, -dy_br, &right_x, &right_y);
    float bottom_x = 0.0f;
    float bottom_y = 0.0f;
    intersect_lines(x0, y1, dx_bl, -dy_bl, x1, y1, -dx_br, -dy_br, &bottom_x, &bottom_y);
    float left_x = 0.0f;
    float left_y = 0.0f;
    intersect_lines(x0, y0, dx_tl, dy_tl, x0, y1, dx_bl, -dy_bl, &left_x, &left_y);
    auto emit_side = [&](const wy_color& side_color, float ax, float ay, float bx, float by,
                         float cx, float cy) {
      if (side_color.a == 0) {
        return;
      }
      PaintCommand& clip = builder.Emit(PaintCommandKind::kPushClipPath);
      clip.clip.rect = false;
      clip.clip.fill_rule = WY_FILL_NONZERO;
      clip.clip.transform = state.transform;
      clip.clip.rounded = false;
      auto push_vertex = [&](float x, float y, PathVerbKind kind) {
        PathVerb verb;
        verb.kind = kind;
        verb.values[0] = x;
        verb.values[1] = y;
        clip.clip.verbs.push_back(verb);
      };
      push_vertex(ax, ay, PathVerbKind::kMoveTo);
      push_vertex(bx, by, PathVerbKind::kLineTo);
      push_vertex(cx, cy, PathVerbKind::kLineTo);
      PathVerb close;
      close.kind = PathVerbKind::kClose;
      clip.clip.verbs.push_back(close);
      emit_ring(side_color);
      (void)builder.Emit(PaintCommandKind::kPopClip);
    };
    emit_side(side_colors[0], x0, y0, x1, y0, top_x, top_y);
    emit_side(side_colors[1], x1, y0, x1, y1, right_x, right_y);
    emit_side(side_colors[2], x0, y1, x1, y1, bottom_x, bottom_y);
    emit_side(side_colors[3], x0, y0, x0, y1, left_x, left_y);
    return;
  }

  auto emit_device_rect = [&](int x0, int y0, int x1, int y1, const wy_color& rect_color) {
    if (x1 <= x0 || y1 <= y0) {
      return;
    }
    const DevicePixelRect device{x0, y0, x1, y1};
    EmitRectCommand(builder, LocalRectFromDevice(device, state.transform), rect_color, nullptr,
                    state);
  };
  if (top_px > 0) {
    emit_device_rect(outer_device.x0, outer_device.y0, outer_device.x1, outer_device.y0 + top_px,
                     side_colors[0]);
  }
  if (bottom_px > 0) {
    emit_device_rect(outer_device.x0, outer_device.y1 - bottom_px, outer_device.x1, outer_device.y1,
                     side_colors[2]);
  }
  if (left_px > 0) {
    emit_device_rect(outer_device.x0, outer_device.y0 + top_px, outer_device.x0 + left_px,
                     outer_device.y1 - bottom_px, side_colors[3]);
  }
  if (right_px > 0) {
    emit_device_rect(outer_device.x1 - right_px, outer_device.y0 + top_px, outer_device.x1,
                     outer_device.y1 - bottom_px, side_colors[1]);
  }
}

void SnapCanvasPathShape(PaintPath* path, const PaintState& state) {
  if (path->shape != PaintShapeKind::kRoundedRect || path->stroke || path->verbs.empty()) {
    return;
  }
  const Affine2D combined = AffineMultiply(state.transform, path->shape_transform);
  DevicePixelRect device;
  if (!SnapDeviceRect(path->shape_rect, combined, true, &device)) {
    return;
  }
  const wy_rect snapped_rect = LocalRectFromDevice(device, combined);
  const float radius = SnapRadiusToDevice(path->shape_radius[0], combined);
  path->shape_rect = snapped_rect;
  for (float& value : path->shape_radius) {
    value = radius;
  }
  const float rx[4] = {radius, radius, radius, radius};
  path->verbs.clear();
  AppendRoundedRectContour(path->verbs, snapped_rect, rx, rx);
  TransformPathVerbs(&path->verbs, path->shape_transform);
}

PathVerb ToVerb(const CanvasCommand& command, float offset_x, float offset_y) {
  PathVerb verb;
  switch (command.type) {
    case CanvasCommandType::kMoveTo:
      verb.kind = PathVerbKind::kMoveTo;
      verb.values[0] = command.x[0] + offset_x;
      verb.values[1] = command.x[1] + offset_y;
      break;
    case CanvasCommandType::kLineTo:
      verb.kind = PathVerbKind::kLineTo;
      verb.values[0] = command.x[0] + offset_x;
      verb.values[1] = command.x[1] + offset_y;
      break;
    case CanvasCommandType::kQuadTo:
      verb.kind = PathVerbKind::kQuadTo;
      verb.values[0] = command.x[0] + offset_x;
      verb.values[1] = command.x[1] + offset_y;
      verb.values[2] = command.x[2] + offset_x;
      verb.values[3] = command.x[3] + offset_y;
      break;
    case CanvasCommandType::kCubicTo:
      verb.kind = PathVerbKind::kCubicTo;
      verb.values[0] = command.x[0] + offset_x;
      verb.values[1] = command.x[1] + offset_y;
      verb.values[2] = command.x[2] + offset_x;
      verb.values[3] = command.x[3] + offset_y;
      verb.values[4] = command.x[4] + offset_x;
      verb.values[5] = command.x[5] + offset_y;
      break;
    case CanvasCommandType::kClose:
      verb.kind = PathVerbKind::kClose;
      break;
    default:
      break;
  }
  return verb;
}

void TranslateVerb(PathVerb* verb, float offset_x, float offset_y) {
  if (verb->kind == PathVerbKind::kRect) {
    verb->rect.x += offset_x;
    verb->rect.y += offset_y;
    return;
  }
  int count = 0;
  if (verb->kind == PathVerbKind::kCubicTo) {
    count = 6;
  } else if (verb->kind == PathVerbKind::kQuadTo) {
    count = 4;
  } else if (verb->kind == PathVerbKind::kMoveTo || verb->kind == PathVerbKind::kLineTo) {
    count = 2;
  }
  for (int index = 0; index + 1 < count; index += 2) {
    verb->values[index] += offset_x;
    verb->values[index + 1] += offset_y;
  }
}

float DeviceEffectScale(const Affine2D& transform) {
  // Largest singular value of the transform's linear part: the physical
  // pixels per logical unit for blur radii under scale/rotation transforms.
  const float a = transform.m[0] * transform.m[0] + transform.m[1] * transform.m[1];
  const float b = transform.m[2] * transform.m[2] + transform.m[3] * transform.m[3];
  const float dot = transform.m[0] * transform.m[2] + transform.m[1] * transform.m[3];
  const float mean = (a + b) * 0.5f;
  const float spread = std::sqrt(std::max(0.0f, (a - b) * (a - b) * 0.25f + dot * dot));
  return std::sqrt(std::max(0.0f, mean + spread));
}

void TransformEffectOffset(const Affine2D& transform, float* x, float* y) {
  const float local_x = *x;
  const float local_y = *y;
  *x = transform.m[0] * local_x + transform.m[2] * local_y;
  *y = transform.m[1] * local_x + transform.m[3] * local_y;
}

void ScaleEffectValues(const Affine2D& transform, float* blur, float* shadow_blur,
                       float* shadow_offset_x, float* shadow_offset_y, float* ambient_blur,
                       float* ambient_offset_x, float* ambient_offset_y) {
  const float scale = DeviceEffectScale(transform);
  // Style/canvas effect distances are logical pixels. Store device-space
  // values in the snapshot so both backends and effect-margin analysis share
  // one multi-DPI interpretation.
  *blur = std::max(0.0f, *blur) * scale;
  *shadow_blur = std::max(0.0f, *shadow_blur) * scale;
  *ambient_blur = std::max(0.0f, *ambient_blur) * scale;
  TransformEffectOffset(transform, shadow_offset_x, shadow_offset_y);
  TransformEffectOffset(transform, ambient_offset_x, ambient_offset_y);
}

void ScalePaintEffects(PaintState* state, const Affine2D& transform) {
  if (state == nullptr) {
    return;
  }
  ScaleEffectValues(transform, &state->blur, &state->shadow_blur, &state->shadow_offset_x,
                    &state->shadow_offset_y, &state->shadow_ambient_blur,
                    &state->shadow_ambient_offset_x, &state->shadow_ambient_offset_y);
}

void ScaleLayerEffects(PaintLayer* layer, const Affine2D& transform) {
  if (layer == nullptr) {
    return;
  }
  ScaleEffectValues(transform, &layer->blur, &layer->shadow_blur, &layer->shadow_offset_x,
                    &layer->shadow_offset_y, &layer->shadow_ambient_blur,
                    &layer->shadow_ambient_offset_x, &layer->shadow_ambient_offset_y);
}

PaintState CanvasPaint(const PaintState& node_state, const CanvasCommand& command) {
  PaintState state = node_state;
  state.opacity *= command.opacity;
  state.blend = command.blend_mode;
  state.blur = command.blur;
  state.shadow_color = command.shadow_color;
  state.shadow_offset_x = command.shadow_offset_x;
  state.shadow_offset_y = command.shadow_offset_y;
  state.shadow_blur = command.shadow_blur;
  return state;
}

void EmitCanvas(wy_context* ctx, const Node& node, CommandBuilder& builder,
                const PaintState& node_state) {
  std::vector<PathVerb> path;
  PaintShapeKind path_shape = PaintShapeKind::kNone;
  wy_rect path_rect = {};
  float path_radius[4] = {};
  Affine2D path_transform;
  uint32_t clip_depth = 0;
  const float offset_x = node.layout.x;
  const float offset_y = node.layout.y;

  auto pop_clips = [&](uint32_t target) {
    while (clip_depth > target) {
      (void)builder.Emit(PaintCommandKind::kPopClip);
      --clip_depth;
    }
  };

  for (const CanvasCommand& command : node.Extras().canvas) {
    switch (command.type) {
      case CanvasCommandType::kBeginPath:
        path.clear();
        path_shape = PaintShapeKind::kNone;
        break;
      case CanvasCommandType::kMoveTo:
      case CanvasCommandType::kLineTo:
      case CanvasCommandType::kQuadTo:
      case CanvasCommandType::kCubicTo:
      case CanvasCommandType::kClose:
        path_shape = PaintShapeKind::kNone;
        path.push_back(ToVerb(command, offset_x, offset_y));
        break;
      case CanvasCommandType::kRect:
      case CanvasCommandType::kCircle:
      case CanvasCommandType::kEllipse:
        if (!path.empty()) {
          path_shape = PaintShapeKind::kNone;
        } else if (command.type == CanvasCommandType::kCircle ||
                   command.type == CanvasCommandType::kEllipse) {
          path_shape = PaintShapeKind::kCircle;
          path_rect = command.rect;
          path_radius[0] = command.radius;
          path_radius[1] = command.radius_y;
          path_transform = AffineMultiply(AffineTranslate(offset_x, offset_y), command.transform);
        } else {
          path_shape = command.radius == command.radius_y ? PaintShapeKind::kRoundedRect
                                                          : PaintShapeKind::kNone;
          path_rect = command.rect;
          path_radius[0] = command.radius;
          path_radius[1] = command.radius;
          path_radius[2] = command.radius;
          path_radius[3] = command.radius;
          path_transform = AffineMultiply(AffineTranslate(offset_x, offset_y), command.transform);
        }
        for (PathVerb verb : command.shape_verbs) {
          TranslateVerb(&verb, offset_x, offset_y);
          path.push_back(verb);
        }
        break;
      case CanvasCommandType::kFill:
      case CanvasCommandType::kFillGradient: {
        if (path.empty()) {
          break;
        }
        PaintCommand& paint = builder.Emit(PaintCommandKind::kPath);
        paint.path.verbs = path;
        paint.path.state = CanvasPaint(node_state, command);
        ScalePaintEffects(&paint.path.state,
                          AffineMultiply(paint.path.state.transform, command.transform));
        paint.path.color = command.color;
        paint.path.fill_rule = command.rule;
        paint.path.shape = path_shape;
        paint.path.shape_rect = path_rect;
        paint.path.shape_radius[0] = path_radius[0];
        paint.path.shape_radius[1] = path_radius[1];
        paint.path.shape_radius[2] = path_radius[2];
        paint.path.shape_radius[3] = path_radius[3];
        paint.path.shape_transform = path_transform;
        paint.path.stroke = false;
        if (command.type == CanvasCommandType::kFillGradient) {
          paint.path.use_gradient = true;
          paint.path.gradient.type = command.gradient_type;
          paint.path.gradient.spread = command.gradient_spread;
          paint.path.gradient.start =
              wy_point{command.gradient_start.x + offset_x, command.gradient_start.y + offset_y};
          paint.path.gradient.end =
              wy_point{command.gradient_end.x + offset_x, command.gradient_end.y + offset_y};
          paint.path.gradient.radius = command.gradient_radius;
          paint.path.gradient.angle = command.gradient_angle;
          paint.path.gradient.stops = command.gradient_stops;
        }
        SnapCanvasPathShape(&paint.path, paint.path.state);
        break;
      }
      case CanvasCommandType::kStroke: {
        if (path.empty()) {
          break;
        }
        PaintCommand& paint = builder.Emit(PaintCommandKind::kPath);
        paint.path.verbs = path;
        paint.path.state = CanvasPaint(node_state, command);
        ScalePaintEffects(&paint.path.state,
                          AffineMultiply(paint.path.state.transform, command.transform));
        paint.path.color = command.stroke.color;
        paint.path.stroke = true;
        paint.path.stroke_width = command.stroke.width;
        paint.path.cap = command.stroke.cap;
        paint.path.join = command.stroke.join;
        paint.path.miter_limit = command.stroke.miter_limit;
        paint.path.dash = command.dash;
        paint.path.dash_offset = command.stroke.dash_offset;
        break;
      }
      case CanvasCommandType::kClip: {
        PaintCommand& paint = builder.Emit(PaintCommandKind::kPushClipPath);
        paint.clip.rect = false;
        paint.clip.fill_rule = command.rule;
        paint.clip.transform = CanvasPaint(node_state, command).transform;
        paint.clip.verbs = path;
        ++clip_depth;
        break;
      }
      case CanvasCommandType::kDrawImage: {
        PaintCommand& paint = builder.Emit(PaintCommandKind::kImage);
        paint.image.texture = command.texture;
        paint.image.dst = command.dst;
        paint.image.src = command.src;
        paint.image.tint = command.tint;
        paint.image.filter = command.image_filter;
        paint.image.state = CanvasPaint(node_state, command);
        paint.image.state.transform =
            AffineMultiply(paint.image.state.transform,
                           AffineMultiply(AffineTranslate(offset_x, offset_y), command.transform));
        ScalePaintEffects(&paint.image.state, paint.image.state.transform);
        break;
      }
      case CanvasCommandType::kDrawText: {
        PaintCommand& paint = builder.Emit(PaintCommandKind::kText);
        paint.text.text = command.text;
        paint.text.style = command.text_style;
        paint.text.style.font = ResolveTextStyleFontHandle(ctx, command.text_style);
        // Canvas text coordinates are local; the state transform below already
        // contains the node offset. Adding it here double-translates text only.
        paint.text.position = wy_point{command.text_pos.x, command.text_pos.y};
        paint.text.state = CanvasPaint(node_state, command);
        paint.text.state.transform =
            AffineMultiply(paint.text.state.transform,
                           AffineMultiply(AffineTranslate(offset_x, offset_y), command.transform));
        ScalePaintEffects(&paint.text.state, paint.text.state.transform);
        break;
      }
      case CanvasCommandType::kRestore:
        pop_clips(command.clip_depth);
        break;
      case CanvasCommandType::kSave:
      case CanvasCommandType::kSetTransform:
      case CanvasCommandType::kConcatTransform:
      case CanvasCommandType::kSetOpacity:
      case CanvasCommandType::kSetBlend:
      case CanvasCommandType::kSetBlur:
      case CanvasCommandType::kSetShadow:
        break;
    }
  }
  pop_clips(0);
}

bool IsIdentityTransform(const float transform[6]) {
  return transform[0] == 1.0f && transform[1] == 0.0f && transform[2] == 0.0f &&
         transform[3] == 1.0f && transform[4] == 0.0f && transform[5] == 0.0f;
}

Affine2D NodeTransform(const Node& node) {
  Affine2D transform;
  std::memcpy(transform.m, node.style.transform, sizeof(transform.m));
  if (IsIdentityTransform(transform.m)) {
    return AffineIdentity();
  }
  const float cx = node.layout.x + node.layout.w * 0.5f;
  const float cy = node.layout.y + node.layout.h * 0.5f;
  return AffineMultiply(AffineTranslate(cx, cy),
                        AffineMultiply(transform, AffineTranslate(-cx, -cy)));
}

bool ZeroShadowState(const PaintState& state) {
  return state.blur == 0.0f && state.shadow_color.r == 0 && state.shadow_color.g == 0 &&
         state.shadow_color.b == 0 && state.shadow_color.a == 0 && state.shadow_offset_x == 0.0f &&
         state.shadow_offset_y == 0.0f && state.shadow_blur == 0.0f &&
         state.shadow_ambient_color.r == 0 && state.shadow_ambient_color.g == 0 &&
         state.shadow_ambient_color.b == 0 && state.shadow_ambient_color.a == 0 &&
         state.shadow_ambient_offset_x == 0.0f && state.shadow_ambient_offset_y == 0.0f &&
         state.shadow_ambient_blur == 0.0f && state.blend == WY_BLEND_SRC_OVER;
}

bool VisibleNodeHasNoOwnPaint(const Node& node) {
  if (node.extras != nullptr || !node.children.empty() || node.kind != WY_NODE_BOX ||
      node.lazy_policy != WY_LAZY_NORMAL) {
    return false;
  }
  const uint32_t own_paint =
      node.paint_flags & (kNodePaintLayer | kNodePaintBackground | kNodePaintBorder);
  if (own_paint == 0) {
    return true;
  }
  if ((own_paint & kNodePaintLayer) != 0) {
    return false;
  }
  if ((own_paint & kNodePaintBackground) != 0 && node.layout.w > 0.0f && node.layout.h > 0.0f) {
    return false;
  }
  return (own_paint & kNodePaintBorder) == 0;
}

bool NodePaintsNothing(const Node& node) {
  const uint32_t paint_flags = node.paint_flags;
  if (!node.visible || (paint_flags & kNodePaintDisplayVisible) == 0) {
    return true;
  }
  return VisibleNodeHasNoOwnPaint(node);
}

void EmitView3D(wy_context* ctx, const Node& node, CommandBuilder& builder,
                const PaintState& state) {
  PaintCommand& command = builder.Emit(PaintCommandKind::kView3D);
  command.view3d.rect = node.layout;
  command.view3d.camera = node.Extras().view3d.camera;
  command.view3d.clear_color = node.Extras().view3d.clear_color;
  command.view3d.state = state;
  command.view3d.msaa = node.Extras().view3d.msaa;
  command.view3d.depth = node.Extras().view3d.depth;
  command.view3d.render_scale = node.Extras().view3d.render_scale;
  command.view3d.instances.reserve(node.Extras().view3d_instances.size());
  for (wy_instance instance_handle : node.Extras().view3d_instances) {
    const InstanceResource* instance = ctx->instances.Get(instance_handle);
    if (instance == nullptr || ctx->meshes.Get(instance->mesh) == nullptr ||
        ctx->materials.Get(instance->material) == nullptr) {
      continue;
    }
    PaintInstance paint_instance;
    paint_instance.mesh = instance->mesh;
    paint_instance.material = instance->material;
    std::memcpy(paint_instance.transform, instance->transform, sizeof(paint_instance.transform));
    command.view3d.instances.push_back(paint_instance);
  }
}

void EmitImage(wy_context* ctx, const Node& node, CommandBuilder& builder,
               const PaintState& state) {
  const TextureResource* texture = ctx->textures.Get(node.Extras().texture);
  if (texture == nullptr || texture->width == 0 || texture->height == 0) {
    return;
  }
  wy_rect src = node.Extras().image_src;
  if (src.w <= 0.0f || src.h <= 0.0f) {
    src = wy_rect{0.0f, 0.0f, static_cast<float>(texture->width),
                  static_cast<float>(texture->height)};
  }
  wy_rect dst = node.layout;
  if (dst.w <= 0.0f || dst.h <= 0.0f) {
    return;
  }
  const float src_aspect = src.w / src.h;
  const float dst_aspect = dst.w / dst.h;
  if (node.Extras().image_fit == WY_FIT_CONTAIN) {
    if (src_aspect > dst_aspect) {
      const float height = dst.w / src_aspect;
      dst.y += (dst.h - height) * 0.5f;
      dst.h = height;
    } else {
      const float width = dst.h * src_aspect;
      dst.x += (dst.w - width) * 0.5f;
      dst.w = width;
    }
  } else if (node.Extras().image_fit == WY_FIT_COVER) {
    if (src_aspect > dst_aspect) {
      const float width = src.h * dst_aspect;
      src.x += (src.w - width) * 0.5f;
      src.w = width;
    } else {
      const float height = src.w / dst_aspect;
      src.y += (src.h - height) * 0.5f;
      src.h = height;
    }
  }
  PaintCommand& command = builder.Emit(PaintCommandKind::kImage);
  command.image.texture = node.Extras().texture;
  command.image.dst = dst;
  command.image.src = src;
  command.image.tint = wy_color{255, 255, 255, 255};
  command.image.filter = WY_IMAGE_LINEAR;
  command.image.state = state;
}

void EmitText(wy_context* ctx, const Node& node, CommandBuilder& builder, const PaintState& state,
              bool single_line_editor_text) {
  if (node.text.empty()) {
    return;
  }
  const wy_style& layout_style = node.style;
  const float inset_left = layout_style.border_width[3] + layout_style.padding[3];
  const float inset_right = layout_style.border_width[1] + layout_style.padding[1];
  const float inset_top = layout_style.border_width[0] + layout_style.padding[0];
  const float box_width = std::max(0.0f, node.layout.w - inset_left - inset_right);
  const wy_text_style node_style = ToPublicTextStyle(node);
  const float size = node_style.size;
  const float line_height = node_style.line_height > 0.0f ? node_style.line_height : size * 1.2f;
  float ascent = size * 0.8f;
  float descent = size * 0.2f;
  const wy_font resolved_font = ResolveTextStyleFontHandle(ctx, node_style);
  if (const Font* font = ResolveContextFont(ctx, resolved_font);
      font != nullptr && font->valid() && size > 0.0f) {
    ascent = font->Ascent(size);
    descent = font->Descent(size);
  }
  // Center the primary face's ascent/descent box inside each line box so
  // vertically centered labels sit on the optical centerline instead of a
  // baseline pinned to the raw font size.
  const float baseline_offset = (line_height - (ascent + descent)) * 0.5f + ascent;
  PaintCommand& command = builder.Emit(PaintCommandKind::kText);
  command.text.text = node.text;
  command.text.style = node_style;
  command.text.style.font = resolved_font;
  command.text.position =
      wy_point{node.layout.x + inset_left, node.layout.y + inset_top + baseline_offset};
  command.text.box_width = box_width;
  // A single-line input clips its own horizontal scroll window. Disabling the
  // painter's box ellipsis keeps the translated text run intact; otherwise the
  // renderer would append "..." at the original box edge while the scrolled
  // glyphs move underneath it.
  command.text.wrap_width =
      single_line_editor_text || node.style.width.kind == WY_LENGTH_AUTO ? 0.0f : box_width;
  command.text.snap_origin = true;
  command.text.state = state;
}

bool RectsIntersect(const wy_rect& a, const wy_rect& b) {
  return a.w > 0.0f && a.h > 0.0f && b.w > 0.0f && b.h > 0.0f && a.x < b.x + b.w &&
         a.x + a.w > b.x && a.y < b.y + b.h && a.y + a.h > b.y;
}

wy_rect IntersectRects(const wy_rect& a, const wy_rect& b) {
  const float x0 = std::max(a.x, b.x);
  const float y0 = std::max(a.y, b.y);
  const float x1 = std::min(a.x + a.w, b.x + b.w);
  const float y1 = std::min(a.y + a.h, b.y + b.h);
  return wy_rect{x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
}

wy_rect ExpandRect(const wy_rect& rect, float margin) {
  return wy_rect{rect.x - margin, rect.y - margin, rect.w + margin * 2.0f, rect.h + margin * 2.0f};
}

wy_rect TransformedBounds(const Affine2D& transform, const wy_rect& rect) {
  const float xs[4] = {rect.x, rect.x + rect.w, rect.x, rect.x + rect.w};
  const float ys[4] = {rect.y, rect.y, rect.y + rect.h, rect.y + rect.h};
  float min_x = 0.0f;
  float min_y = 0.0f;
  float max_x = 0.0f;
  float max_y = 0.0f;
  for (int index = 0; index < 4; ++index) {
    float x = 0.0f;
    float y = 0.0f;
    AffineApply(transform, xs[index], ys[index], &x, &y);
    if (index == 0) {
      min_x = max_x = x;
      min_y = max_y = y;
    } else {
      min_x = std::min(min_x, x);
      min_y = std::min(min_y, y);
      max_x = std::max(max_x, x);
      max_y = std::max(max_y, y);
    }
  }
  return wy_rect{min_x, min_y, max_x - min_x, max_y - min_y};
}

bool ShouldCullLazy(const Node& node, const PaintState& state, const wy_rect& clip) {
  if (node.lazy_policy == WY_LAZY_NORMAL || node.layout.w <= 0.0f || node.layout.h <= 0.0f) {
    return false;
  }
  wy_rect bounds = TransformedBounds(state.transform, node.layout);
  wy_rect active_clip = clip;
  if (node.lazy_policy == WY_LAZY_CONTENT_VISIBILITY_AUTO && node.lazy_margin > 0.0f) {
    const float determinant =
        state.transform.m[0] * state.transform.m[3] - state.transform.m[1] * state.transform.m[2];
    const float scale = std::sqrt(std::fabs(determinant));
    active_clip = ExpandRect(active_clip, node.lazy_margin * (scale > 0.0f ? scale : 1.0f));
  }
  return !RectsIntersect(bounds, active_clip);
}

// Gray translucent selection highlight and the black caret bar of a text input.
// Selection is painted before the text child so glyphs stay readable on top;
// the caret is painted after the children so it is never covered.
constexpr wy_color kInputSelectionColor = {0x9E, 0x9E, 0x9E, 0x80};
constexpr wy_color kInputCaretColor = {0x00, 0x00, 0x00, 0xFF};

wy_rect ClipToNode(const wy_rect& rect, const wy_rect& node) { return IntersectRects(rect, node); }

void EmitInputSelection(wy_context* ctx, const Node& node, const ComponentData& data,
                        CommandBuilder& builder, const PaintState& state) {
  const bool selectable_text = data.type_id == WY_TYPE_TEXT && data.selectable;
  if (data.type_id != WY_TYPE_INPUT && data.type_id != WY_TYPE_TEXT_AREA && !selectable_text) {
    return;
  }
  if (!node.enabled || data.selection_start == data.selection_end) {
    return;
  }
  wy_text_style text_style = {};
  float text_width = 0.0f;
  wy_rect origin = {};
  wy_rect viewport = {};
  if (selectable_text) {
    text_style = ToPublicTextStyle(node);
    if (text_style.size <= 0.0f) {
      text_style.size = 16.0f;
    }
    const wy_rect content = wenyi::TextContentViewport(node);
    text_width = content.w;
    origin = content;
    viewport = content;
  } else {
    const InputTextBox box = ResolveInputTextBox(ctx, node, data);
    if (!box.valid) {
      return;
    }
    text_style = box.style;
    text_width = box.width;
    origin = box.origin;
    viewport = InputContentViewport(node);
  }
  if (text_width <= 0.0f) {
    return;
  }
  const size_t size = data.text.size();
  const int32_t max_offset = static_cast<int32_t>(size);
  const int32_t start = std::clamp<int32_t>(data.selection_start, 0, max_offset);
  const int32_t end = std::clamp<int32_t>(data.selection_end, 0, max_offset);
  wy_text_caret begin = {};
  begin.struct_size = sizeof(begin);
  wy_text_caret finish = {};
  finish.struct_size = sizeof(finish);
  if (wy_text_caret_at(ctx, data.text.data(), static_cast<uint32_t>(size), &text_style, text_width,
                       text_style.wrap, start, &begin) != WY_OK ||
      wy_text_caret_at(ctx, data.text.data(), static_cast<uint32_t>(size), &text_style, text_width,
                       text_style.wrap, end, &finish) != WY_OK) {
    return;
  }
  const float line_height = InputLineHeight(text_style);
  if (line_height <= 0.0f) {
    return;
  }
  if (begin.line_index == finish.line_index) {
    const float left = std::min(begin.x, finish.x);
    const float width = std::fabs(finish.x - begin.x);
    const wy_rect highlight =
        ClipToNode(wy_rect{origin.x + left, origin.y + begin.y, width, line_height}, viewport);
    EmitRect(builder, highlight, kInputSelectionColor, nullptr, state);
    return;
  }
  const int32_t first_line = std::min(begin.line_index, finish.line_index);
  const int32_t last_line = std::max(begin.line_index, finish.line_index);
  const wy_text_caret& head = begin.line_index <= finish.line_index ? begin : finish;
  const wy_text_caret& tail = begin.line_index <= finish.line_index ? finish : begin;
  for (int32_t line = first_line; line <= last_line && line - first_line < 512; ++line) {
    const float top = origin.y + static_cast<float>(line) * line_height;
    if (top + line_height <= viewport.y || top >= viewport.y + viewport.h) {
      continue;
    }
    float left = 0.0f;
    float right = std::min(text_width, std::max(0.0f, viewport.x + viewport.w - origin.x));
    if (line == first_line) {
      left = std::max(0.0f, head.x);
    }
    if (line == last_line) {
      right = std::min(right, std::max(left, tail.x));
    }
    const wy_rect highlight =
        ClipToNode(wy_rect{origin.x + left, top, right - left, line_height}, viewport);
    EmitRect(builder, highlight, kInputSelectionColor, nullptr, state);
  }
}

void EmitInputCaret(wy_context* ctx, const Node& node, const ComponentData& data,
                    CommandBuilder& builder, const PaintState& state) {
  if (data.type_id != WY_TYPE_INPUT && data.type_id != WY_TYPE_TEXT_AREA) {
    return;
  }
  // Only an enabled, editable, focused field owns an active caret.
  if (!node.focused || !node.enabled || data.read_only || !data.caret_blink_visible) {
    return;
  }
  const InputTextBox box = ResolveInputTextBox(ctx, node, data);
  if (!box.valid) {
    return;
  }
  const int32_t caret_offset =
      std::clamp<int32_t>(data.caret, 0, static_cast<int32_t>(data.text.size()));
  wy_text_caret caret = {};
  caret.struct_size = sizeof(caret);
  if (wy_text_caret_at(ctx, data.text.data(), static_cast<uint32_t>(data.text.size()), &box.style,
                       box.width, box.style.wrap, caret_offset, &caret) != WY_OK) {
    return;
  }
  const float bar_height = InputCaretBarHeight(box.style);
  if (bar_height <= 0.0f) {
    return;
  }
  // Keep the bar inside the text box. Without horizontal scrolling a caret at
  // the trailing edge of a full line would otherwise be clipped away.
  const float min_x = box.origin.x;
  const float max_x = box.origin.x + std::max(0.0f, box.width - 1.0f);
  const float x = std::min(std::max(box.origin.x + caret.x, min_x), max_x);
  const float y = box.origin.y + caret.y + InputCaretTopOffset(box.style);
  EmitRect(builder, ClipToNode(wy_rect{x, y, 1.0f, bar_height}, node.layout), kInputCaretColor,
           nullptr, state);
}

void EmitVisibleNode(wy_context* ctx, const Node& node, CommandBuilder& builder,
                     const PaintState& parent_state, const wy_rect& visible_clip,
                     bool single_line_editor_text = false);

void EmitChildren(wy_context* ctx, const Node& node, CommandBuilder& builder,
                  const PaintState& state, const wy_rect& child_clip, bool editor_text_child) {
  // The common all-zero z-index case emits in one traversal. A child with a
  // non-zero z-index rewinds the command cursor and emits the sorted order.
  const size_t mark = builder.Mark();
  const bool state_clean = ZeroShadowState(state);
  bool needs_sort = false;
  for (wy_node child_id : node.children) {
    const Node* child = ctx->nodes.Get(child_id);
    if (child == nullptr) {
      continue;
    }
    const uint32_t flags = child->paint_flags;
    if (!child->visible || (flags & kNodePaintDisplayVisible) == 0) {
      continue;
    }
    if (state_clean && (flags & (kNodePaintHasZIndex | kNodePaintLayer)) == 0 &&
        (flags & (kNodePaintStateClean | kNodePaintIdentityTransform)) ==
            (kNodePaintStateClean | kNodePaintIdentityTransform) &&
        child->antialias && child->kind == WY_NODE_BOX && child->extras == nullptr &&
        child->lazy_policy == WY_LAZY_NORMAL) {
      if (child->children.empty()) {
        // Clean-state box leaf: inline its own background/border emission
        // instead of entering the full node-state walk.
        if ((flags & kNodePaintBackground) != 0) {
          EmitNodeBackground(builder, *child, state);
        }
        if ((flags & kNodePaintBorder) != 0) {
          EmitBorder(builder, *child, state);
        }
        continue;
      }
      if ((flags & (kNodePaintBackground | kNodePaintBorder | kNodePaintClipChildren)) == 0) {
        EmitChildren(ctx, *child, builder, state, child_clip, false);
        continue;
      }
    }
    if (VisibleNodeHasNoOwnPaint(*child)) {
      continue;
    }
    if ((flags & kNodePaintHasZIndex) != 0) {
      needs_sort = true;
      break;
    }
    EmitVisibleNode(ctx, *child, builder, state, child_clip, editor_text_child);
  }
  if (!needs_sort) {
    return;
  }
  builder.Reset(mark);
  std::vector<const Node*> children;
  children.reserve(node.children.size());
  for (wy_node child_id : node.children) {
    const Node* child = ctx->nodes.Get(child_id);
    if (child != nullptr && !NodePaintsNothing(*child)) {
      children.push_back(child);
    }
  }
  std::stable_sort(children.begin(), children.end(), [](const Node* a, const Node* b) {
    return a->style.z_index < b->style.z_index;
  });
  for (const Node* child : children) {
    EmitVisibleNode(ctx, *child, builder, state, child_clip, editor_text_child);
  }
}

void EmitVisibleNode(wy_context* ctx, const Node& node, CommandBuilder& builder,
                     const PaintState& parent_state, const wy_rect& visible_clip,
                     bool single_line_editor_text) {
  // Callers already rejected hidden or display:none nodes through
  // NodePaintsNothing, so this path handles paint emission only.
  const wy_style& style = node.style;
  const uint32_t paint_flags = node.paint_flags;

  const bool needs_layer = (paint_flags & kNodePaintLayer) != 0;
  const bool identity_transform = (paint_flags & kNodePaintIdentityTransform) != 0;
  const bool state_passthrough = !needs_layer && node.antialias &&
                                 (paint_flags & kNodePaintStateClean) != 0 && identity_transform &&
                                 ZeroShadowState(parent_state);
  if (state_passthrough && node.kind == WY_NODE_BOX && node.extras == nullptr &&
      node.lazy_policy == WY_LAZY_NORMAL) {
    if (node.children.empty()) {
      // A clean-state box leaf has no clip, layer, component or child work;
      // emit its own background/border directly from the parent state.
      if ((paint_flags & kNodePaintBackground) != 0) {
        EmitNodeBackground(builder, node, parent_state);
      }
      if ((paint_flags & kNodePaintBorder) != 0) {
        EmitBorder(builder, node, parent_state);
      }
      return;
    }
    if ((paint_flags & (kNodePaintBackground | kNodePaintBorder | kNodePaintClipChildren)) == 0) {
      // A plain container with an unchanged paint state only forwards its
      // children; skip all own-paint and effect bookkeeping.
      EmitChildren(ctx, node, builder, parent_state, visible_clip, false);
      return;
    }
  }
  PaintState derived;
  const PaintState* state_ptr = &parent_state;
  if (!state_passthrough) {
    derived = parent_state;
    if (identity_transform) {
      derived.transform = parent_state.transform;
    } else {
      derived.transform = AffineMultiply(parent_state.transform, NodeTransform(node));
    }
    derived.opacity = parent_state.opacity;
    derived.antialias = parent_state.antialias && node.antialias;
    if (!needs_layer) {
      derived.opacity *= style.opacity;
    }
    if (!needs_layer && style.blend_mode != WY_BLEND_SRC_OVER) {
      derived.blend = style.blend_mode;
    }
    derived.blur = needs_layer ? 0.0f : style.blur_radius;
    derived.shadow_color = needs_layer ? wy_color{} : style.shadow_color;
    derived.shadow_offset_x = needs_layer ? 0.0f : style.shadow_offset_x;
    derived.shadow_offset_y = needs_layer ? 0.0f : style.shadow_offset_y;
    derived.shadow_blur = needs_layer ? 0.0f : style.shadow_blur;
    derived.shadow_ambient_color = needs_layer ? wy_color{} : style.shadow_ambient_color;
    derived.shadow_ambient_offset_x = needs_layer ? 0.0f : style.shadow_ambient_offset_x;
    derived.shadow_ambient_offset_y = needs_layer ? 0.0f : style.shadow_ambient_offset_y;
    derived.shadow_ambient_blur = needs_layer ? 0.0f : style.shadow_ambient_blur;
    state_ptr = &derived;
  }
  const PaintState& state = *state_ptr;

  if (node.lazy_policy != WY_LAZY_NORMAL && ShouldCullLazy(node, state, visible_clip)) {
    return;
  }

  if (needs_layer) {
    PaintCommand& layer = builder.Emit(PaintCommandKind::kPushLayer);
    layer.layer.identity = node.id;
    layer.layer.opacity = node.style.opacity;
    layer.layer.blend = node.style.blend_mode;
    layer.layer.blur = node.style.blur_radius;
    layer.layer.shadow_color = node.style.shadow_color;
    layer.layer.shadow_offset_x = node.style.shadow_offset_x;
    layer.layer.shadow_offset_y = node.style.shadow_offset_y;
    layer.layer.shadow_blur = node.style.shadow_blur;
    layer.layer.shadow_ambient_color = node.style.shadow_ambient_color;
    layer.layer.shadow_ambient_offset_x = node.style.shadow_ambient_offset_x;
    layer.layer.shadow_ambient_offset_y = node.style.shadow_ambient_offset_y;
    layer.layer.shadow_ambient_blur = node.style.shadow_ambient_blur;
    ScaleLayerEffects(&layer.layer, state.transform);
  }

  if ((paint_flags & kNodePaintBackground) != 0) {
    EmitNodeBackground(builder, node, state);
  }
  if ((paint_flags & kNodePaintBorder) != 0) {
    EmitBorder(builder, node, state);
  }

  if (node.kind == WY_NODE_CANVAS) {
    EmitCanvas(ctx, node, builder, state);
  } else if (node.kind == WY_NODE_VIEW3D) {
    EmitView3D(ctx, node, builder, state);
  } else if (node.kind == WY_NODE_IMAGE) {
    EmitImage(ctx, node, builder, state);
  } else if (node.kind == WY_NODE_TEXT) {
    // Input/TextArea paint their internal text child clipped to the field
    // content box, not the padding box, so scrolled or wrapped text never
    // renders over the field padding/border or outside the caret/selection
    // viewport.
    bool editor_text_clip = false;
    const Node* parent = ctx->nodes.Get(node.parent);
    if (parent != nullptr && parent->extras != nullptr && parent->extras->component != nullptr) {
      const ComponentData* parent_data = parent->extras->component.get();
      if (parent_data->type_id == WY_TYPE_INPUT || parent_data->type_id == WY_TYPE_TEXT_AREA) {
        EmitClipRect(builder, InputContentViewport(*parent), state);
        editor_text_clip = true;
      }
    }
    const ComponentData* own_component =
        node.extras != nullptr ? node.extras->component.get() : nullptr;
    if (own_component != nullptr && own_component->type_id == WY_TYPE_TEXT) {
      EmitInputSelection(ctx, node, *own_component, builder, state);
    }
    EmitText(ctx, node, builder, state, single_line_editor_text);
    if (editor_text_clip) {
      (void)builder.Emit(PaintCommandKind::kPopClip);
    }
  }

  wy_rect child_clip = visible_clip;
  const bool clip_children = (paint_flags & kNodePaintClipChildren) != 0 && !node.children.empty();
  if (clip_children) {
    // Overflow clips at the padding box: children must never overpaint the
    // node's own border. Rounded nodes clip to the padding box with inner
    // corner radii so the child subtree cannot cover the border ring either.
    const float inset_left = style.border_width[3];
    const float inset_right = style.border_width[1];
    const float inset_top = style.border_width[0];
    const float inset_bottom = style.border_width[2];
    const wy_rect padding_box{node.layout.x + inset_left, node.layout.y + inset_top,
                              std::max(0.0f, node.layout.w - inset_left - inset_right),
                              std::max(0.0f, node.layout.h - inset_top - inset_bottom)};
    wy_rect clip_bounds = padding_box;
    bool resolved = false;
    if (HasRoundedBorderRadius(style)) {
      RoundedPaddingGeometry geometry;
      if (ResolveRoundedPaddingGeometry(node, state, &geometry)) {
        resolved = true;
        bool rounded_clip = false;
        for (int index = 0; index < 4; ++index) {
          rounded_clip = rounded_clip || (geometry.rx[index] > 0.0f && geometry.ry[index] > 0.0f);
        }
        if (rounded_clip) {
          EmitClipRoundedRect(builder, geometry.rect, geometry.rx, geometry.ry, state);
          clip_bounds = geometry.rect;
        } else {
          clip_bounds = EmitClipRect(builder, geometry.rect, state);
        }
      }
    }
    if (!resolved) {
      clip_bounds = EmitClipRect(builder, padding_box, state);
    }
    child_clip = IntersectRects(visible_clip, TransformedBounds(state.transform, clip_bounds));
  }

  const ComponentData* component = node.extras != nullptr ? node.extras->component.get() : nullptr;
  if (component != nullptr && component->type_id != WY_TYPE_TEXT) {
    EmitInputSelection(ctx, node, *component, builder, state);
  }

  const bool editor_text_child = component != nullptr && component->type_id == WY_TYPE_INPUT;
  EmitChildren(ctx, node, builder, state, child_clip, editor_text_child);

  if (component != nullptr) {
    EmitInputCaret(ctx, node, *component, builder, state);
  }

  if (clip_children) {
    (void)builder.Emit(PaintCommandKind::kPopClip);
  }
  if (needs_layer) {
    (void)builder.Emit(PaintCommandKind::kPopLayer);
  }
}

}  // namespace

void BuildFrameSnapshotInto(wy_context* ctx, FrameSnapshot& snapshot) {
  if (ctx == nullptr) {
    return;
  }
  snapshot.frame_id = ctx->frame_index;
  snapshot.width = static_cast<uint32_t>(
      ctx->pixel_width > 0
          ? ctx->pixel_width
          : std::lround(static_cast<float>(ctx->config.width) * ctx->device_scale));
  snapshot.height = static_cast<uint32_t>(
      ctx->pixel_height > 0
          ? ctx->pixel_height
          : std::lround(static_cast<float>(ctx->config.height) * ctx->device_scale));
  snapshot.content_offset_x = ctx->content_offset_x;
  snapshot.content_offset_y = ctx->content_offset_y;
  snapshot.device_scale = ctx->device_scale;
  snapshot.page_zoom = ctx->page_zoom;
  snapshot.pinch_zoom = ctx->pinch_zoom;
  snapshot.render_scale = ctx->render_scale;
  snapshot.scale_epoch = ctx->scale_epoch;
  snapshot.clear_color = ctx != nullptr && ctx->window_backdrop_fallback_active
                             ? ctx->window_backdrop_fallback_color
                             : wy_color{0, 0, 0, 255};
  snapshot.analysis_cache_valid = false;
  snapshot.effect_margin_valid = false;
  CommandBuilder builder(snapshot);
  const Node* root = ctx->nodes.Get(wenyi::SceneRoot(ctx));
  if (root != nullptr && !NodePaintsNothing(*root)) {
    PaintState state;
    state.transform = AffineMultiply(AffineTranslate(ctx->content_offset_x, ctx->content_offset_y),
                                     AffineScale(ctx->render_scale, ctx->render_scale));
    const wy_rect viewport{0.0f, 0.0f, static_cast<float>(snapshot.width),
                           static_cast<float>(snapshot.height)};
    EmitVisibleNode(ctx, *root, builder, state, viewport);
  }
  builder.Finish();
}

std::unique_ptr<FrameSnapshot> BuildFrameSnapshot(wy_context* ctx) {
  if (ctx == nullptr) {
    return nullptr;
  }
  auto snapshot = std::make_unique<FrameSnapshot>();
  BuildFrameSnapshotInto(ctx, *snapshot);
  return snapshot;
}

}  // namespace wenyi
