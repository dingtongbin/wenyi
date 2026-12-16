// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <utility>

#include "wenyi/wenyi.h"

namespace {

constexpr uint32_t kMaxDashCount = 1024;

bool FinitePoint(float x, float y) { return std::isfinite(x) && std::isfinite(y); }

bool FiniteRect(wy_rect rect) {
  return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.w) &&
         std::isfinite(rect.h) && rect.w >= 0.0f && rect.h >= 0.0f;
}

bool FiniteTransform(const float transform[6]) {
  if (transform == nullptr) {
    return false;
  }
  for (int index = 0; index < 6; ++index) {
    if (!std::isfinite(transform[index])) {
      return false;
    }
  }
  return true;
}

bool ValidFillRule(wy_fill_rule rule) { return rule == WY_FILL_NONZERO || rule == WY_FILL_EVENODD; }

bool ValidGradient(const wy_gradient* gradient) {
  if (gradient == nullptr || !wenyi::ValidStruct(gradient, sizeof(*gradient)) ||
      gradient->type < WY_GRADIENT_LINEAR || gradient->type > WY_GRADIENT_CONIC ||
      gradient->spread < WY_GRADIENT_PAD || gradient->spread > WY_GRADIENT_REFLECT ||
      gradient->stops == nullptr || gradient->stop_count < 2 || gradient->stop_count > 4096 ||
      !std::isfinite(gradient->radius) || !std::isfinite(gradient->angle) ||
      !FinitePoint(gradient->start.x, gradient->start.y) ||
      !FinitePoint(gradient->end.x, gradient->end.y)) {
    return false;
  }
  if (gradient->type == WY_GRADIENT_RADIAL && gradient->radius <= 0.0f) {
    return false;
  }
  for (uint32_t index = 0; index < gradient->stop_count; ++index) {
    const wy_gradient_stop& stop = gradient->stops[index];
    if (!std::isfinite(stop.offset) || stop.offset < 0.0f || stop.offset > 1.0f) {
      return false;
    }
    if (index != 0 && stop.offset < gradient->stops[index - 1].offset) {
      return false;
    }
  }
  return true;
}

constexpr float kKappa = 0.5522847498f;

wenyi::PathVerb MakeVerb(wenyi::PathVerbKind kind) {
  wenyi::PathVerb verb;
  verb.kind = kind;
  return verb;
}

void TransformPoint(const wenyi::Affine2D& transform, float x, float y, float* out_x,
                    float* out_y) {
  wenyi::AffineApply(transform, x, y, out_x, out_y);
}

void AppendMove(std::vector<wenyi::PathVerb>& verbs, const wenyi::Affine2D& transform, float x,
                float y) {
  wenyi::PathVerb verb = MakeVerb(wenyi::PathVerbKind::kMoveTo);
  TransformPoint(transform, x, y, &verb.values[0], &verb.values[1]);
  verbs.push_back(verb);
}

void AppendLine(std::vector<wenyi::PathVerb>& verbs, const wenyi::Affine2D& transform, float x,
                float y) {
  wenyi::PathVerb verb = MakeVerb(wenyi::PathVerbKind::kLineTo);
  TransformPoint(transform, x, y, &verb.values[0], &verb.values[1]);
  verbs.push_back(verb);
}

void AppendCubic(std::vector<wenyi::PathVerb>& verbs, const wenyi::Affine2D& transform, float c1x,
                 float c1y, float c2x, float c2y, float x, float y) {
  wenyi::PathVerb verb = MakeVerb(wenyi::PathVerbKind::kCubicTo);
  TransformPoint(transform, c1x, c1y, &verb.values[0], &verb.values[1]);
  TransformPoint(transform, c2x, c2y, &verb.values[2], &verb.values[3]);
  TransformPoint(transform, x, y, &verb.values[4], &verb.values[5]);
  verbs.push_back(verb);
}

void AppendClose(std::vector<wenyi::PathVerb>& verbs) {
  verbs.push_back(MakeVerb(wenyi::PathVerbKind::kClose));
}

void AppendRoundedRectShape(std::vector<wenyi::PathVerb>& verbs, const wenyi::Affine2D& transform,
                            wy_rect rect, float rx, float ry) {
  const float x0 = rect.x;
  const float y0 = rect.y;
  const float x1 = rect.x + rect.w;
  const float y1 = rect.y + rect.h;
  const float max_rx = rect.w * 0.5f;
  const float max_ry = rect.h * 0.5f;
  rx = std::clamp(rx, 0.0f, max_rx);
  ry = std::clamp(ry, 0.0f, max_ry);
  AppendMove(verbs, transform, x0 + rx, y0);
  AppendLine(verbs, transform, x1 - rx, y0);
  if (rx > 0.0f && ry > 0.0f) {
    AppendCubic(verbs, transform, x1 - rx + rx * kKappa, y0, x1, y0 + ry - ry * kKappa, x1,
                y0 + ry);
  } else {
    AppendLine(verbs, transform, x1, y0);
  }
  AppendLine(verbs, transform, x1, y1 - ry);
  if (rx > 0.0f && ry > 0.0f) {
    AppendCubic(verbs, transform, x1, y1 - ry + ry * kKappa, x1 - rx + rx * kKappa, y1, x1 - rx,
                y1);
  } else {
    AppendLine(verbs, transform, x1, y1);
  }
  AppendLine(verbs, transform, x0 + rx, y1);
  if (rx > 0.0f && ry > 0.0f) {
    AppendCubic(verbs, transform, x0 + rx - rx * kKappa, y1, x0, y1 - ry + ry * kKappa, x0,
                y1 - ry);
  } else {
    AppendLine(verbs, transform, x0, y1);
  }
  AppendLine(verbs, transform, x0, y0 + ry);
  if (rx > 0.0f && ry > 0.0f) {
    AppendCubic(verbs, transform, x0, y0 + ry - ry * kKappa, x0 + rx - rx * kKappa, y0, x0 + rx,
                y0);
  } else {
    AppendLine(verbs, transform, x0, y0);
  }
  AppendClose(verbs);
}

void AppendEllipseShape(std::vector<wenyi::PathVerb>& verbs, const wenyi::Affine2D& transform,
                        float cx, float cy, float rx, float ry) {
  AppendMove(verbs, transform, cx + rx, cy);
  AppendCubic(verbs, transform, cx + rx, cy + ry * kKappa, cx + rx * kKappa, cy + ry, cx, cy + ry);
  AppendCubic(verbs, transform, cx - rx * kKappa, cy + ry, cx - rx, cy + ry * kKappa, cx - rx, cy);
  AppendCubic(verbs, transform, cx - rx, cy - ry * kKappa, cx - rx * kKappa, cy - ry, cx, cy - ry);
  AppendCubic(verbs, transform, cx + rx * kKappa, cy - ry, cx + rx, cy - ry * kKappa, cx + rx, cy);
  AppendClose(verbs);
}

void CaptureState(const wy_canvas* canvas, wenyi::CanvasCommand* command, bool with_transform) {
  command->opacity = canvas->state.opacity;
  command->blend_mode = canvas->state.blend;
  command->blur = canvas->state.blur;
  command->shadow_color = canvas->state.shadow_color;
  command->shadow_offset_x = canvas->state.shadow_offset_x;
  command->shadow_offset_y = canvas->state.shadow_offset_y;
  command->shadow_blur = canvas->state.shadow_blur;
  if (with_transform) {
    command->transform = canvas->state.transform;
  }
}

wenyi::Node* CanvasNode(wy_canvas* canvas) {
  if (canvas == nullptr || !canvas->active) {
    return nullptr;
  }
  wenyi::Node* node = wenyi::FindNode(canvas->ctx, canvas->node);
  return node != nullptr && node->kind == WY_NODE_CANVAS ? node : nullptr;
}

wenyi::CanvasCommand* Push(wy_canvas* canvas, wenyi::CanvasCommandType type) noexcept {
  wenyi::Node* node = CanvasNode(canvas);
  if (node == nullptr) {
    return nullptr;
  }
  try {
    node->Extras().canvas.push_back(wenyi::CanvasCommand{});
  } catch (...) {
    wenyi::SetError(canvas->ctx, WY_ERR_OUT_OF_MEMORY, "failed to record canvas command");
    return nullptr;
  }
  wenyi::CanvasCommand& command = node->Extras().canvas.back();
  command.type = type;
  wenyi::MarkDirty(canvas->ctx, canvas->node);
  return &command;
}

}  // namespace

extern "C" {

wy_canvas* wy_canvas_begin(wy_context* ctx, wy_node node_id) {
  if (ctx == nullptr) {
    return nullptr;
  }
  wenyi::Node* node = wenyi::FindNode(ctx, node_id);
  if (node == nullptr || node->kind != WY_NODE_CANVAS) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "canvas node is invalid");
    return nullptr;
  }
  auto* canvas = new (std::nothrow) wy_canvas();
  if (canvas == nullptr) {
    return nullptr;
  }
  node->Extras().canvas.clear();
  canvas->ctx = ctx;
  canvas->node = node_id;
  canvas->active = true;
  canvas->state = wenyi::CanvasState{};
  canvas->stack.clear();
  wenyi::MarkDirty(ctx, node_id);
  return canvas;
}

wy_status wy_canvas_end(wy_canvas* canvas) {
  if (canvas == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const bool active = canvas->active;
  canvas->active = false;
  delete canvas;
  return active ? WY_OK : WY_ERR_INVALID_STATE;
}

wy_status wy_canvas_save(wy_canvas* canvas) {
  if (canvas == nullptr || !canvas->active) {
    return WY_ERR_INVALID_STATE;
  }
  try {
    canvas->stack.push_back(canvas->state);
  } catch (...) {
    wenyi::SetError(canvas->ctx, WY_ERR_OUT_OF_MEMORY, "failed to save canvas state");
    return WY_ERR_OUT_OF_MEMORY;
  }
  return WY_OK;
}

wy_status wy_canvas_restore(wy_canvas* canvas) {
  if (canvas == nullptr || !canvas->active) {
    return WY_ERR_INVALID_STATE;
  }
  if (canvas->stack.empty()) {
    return WY_ERR_INVALID_STATE;
  }
  canvas->state = canvas->stack.back();
  canvas->stack.pop_back();
  if (auto* command = Push(canvas, wenyi::CanvasCommandType::kRestore)) {
    command->clip_depth = canvas->state.clip_depth;
  }
  return WY_OK;
}

void wy_canvas_set_transform(wy_canvas* canvas, const float transform[6]) {
  if (canvas == nullptr || !FiniteTransform(transform)) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas transform is invalid");
    return;
  }
  std::memcpy(canvas->state.transform.m, transform, sizeof(canvas->state.transform.m));
}

void wy_canvas_concat_transform(wy_canvas* canvas, const float transform[6]) {
  if (canvas == nullptr || !FiniteTransform(transform)) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas transform is invalid");
    return;
  }
  wenyi::Affine2D next;
  std::memcpy(next.m, transform, sizeof(next.m));
  canvas->state.transform = wenyi::AffineMultiply(canvas->state.transform, next);
}

void wy_canvas_translate(wy_canvas* canvas, float x, float y) {
  if (!FinitePoint(x, y)) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas translation is invalid");
    return;
  }
  const float transform[6] = {1.0f, 0.0f, 0.0f, 1.0f, x, y};
  wy_canvas_concat_transform(canvas, transform);
}

void wy_canvas_scale(wy_canvas* canvas, float sx, float sy) {
  if (!std::isfinite(sx) || !std::isfinite(sy)) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas scale is invalid");
    return;
  }
  const float transform[6] = {sx, 0.0f, 0.0f, sy, 0.0f, 0.0f};
  wy_canvas_concat_transform(canvas, transform);
}

void wy_canvas_rotate(wy_canvas* canvas, float radians) {
  if (!std::isfinite(radians)) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas rotation is invalid");
    return;
  }
  const float c = std::cos(radians);
  const float s = std::sin(radians);
  const float transform[6] = {c, s, -s, c, 0.0f, 0.0f};
  wy_canvas_concat_transform(canvas, transform);
}

void wy_canvas_set_opacity(wy_canvas* canvas, float opacity) {
  if (canvas == nullptr || !std::isfinite(opacity) || opacity < 0.0f || opacity > 1.0f) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas opacity is invalid");
    return;
  }
  canvas->state.opacity = opacity;
}

void wy_canvas_set_blend(wy_canvas* canvas, int32_t mode) {
  if (canvas == nullptr || mode < WY_BLEND_SRC_OVER || mode > WY_BLEND_OVERLAY) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas blend mode is invalid");
    return;
  }
  canvas->state.blend = mode;
}

void wy_canvas_set_blur(wy_canvas* canvas, float radius) {
  if (canvas == nullptr || !std::isfinite(radius) || radius < 0.0f) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas blur radius is invalid");
    return;
  }
  canvas->state.blur = radius;
}

void wy_canvas_set_shadow(wy_canvas* canvas, float offset_x, float offset_y, float blur,
                          wy_color color) {
  if (canvas == nullptr || !std::isfinite(offset_x) || !std::isfinite(offset_y) ||
      !std::isfinite(blur) || blur < 0.0f) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas shadow is invalid");
    return;
  }
  canvas->state.shadow_offset_x = offset_x;
  canvas->state.shadow_offset_y = offset_y;
  canvas->state.shadow_blur = blur;
  canvas->state.shadow_color = color;
}

void wy_canvas_begin_path(wy_canvas* canvas) { Push(canvas, wenyi::CanvasCommandType::kBeginPath); }

void wy_canvas_move_to(wy_canvas* canvas, float x, float y) {
  if (canvas == nullptr || !FinitePoint(x, y)) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas point is not finite");
    return;
  }
  if (auto* command = Push(canvas, wenyi::CanvasCommandType::kMoveTo)) {
    TransformPoint(canvas->state.transform, x, y, &command->x[0], &command->x[1]);
  }
}

void wy_canvas_line_to(wy_canvas* canvas, float x, float y) {
  if (canvas == nullptr || !FinitePoint(x, y)) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas point is not finite");
    return;
  }
  if (auto* command = Push(canvas, wenyi::CanvasCommandType::kLineTo)) {
    TransformPoint(canvas->state.transform, x, y, &command->x[0], &command->x[1]);
  }
}

void wy_canvas_quad_to(wy_canvas* canvas, float cx, float cy, float x, float y) {
  if (canvas == nullptr || !FinitePoint(cx, cy) || !FinitePoint(x, y)) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas control point is not finite");
    return;
  }
  if (auto* command = Push(canvas, wenyi::CanvasCommandType::kQuadTo)) {
    TransformPoint(canvas->state.transform, cx, cy, &command->x[0], &command->x[1]);
    TransformPoint(canvas->state.transform, x, y, &command->x[2], &command->x[3]);
  }
}

void wy_canvas_cubic_to(wy_canvas* canvas, float c1x, float c1y, float c2x, float c2y, float x,
                        float y) {
  if (canvas == nullptr || !FinitePoint(c1x, c1y) || !FinitePoint(c2x, c2y) || !FinitePoint(x, y)) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas control point is not finite");
    return;
  }
  if (auto* command = Push(canvas, wenyi::CanvasCommandType::kCubicTo)) {
    TransformPoint(canvas->state.transform, c1x, c1y, &command->x[0], &command->x[1]);
    TransformPoint(canvas->state.transform, c2x, c2y, &command->x[2], &command->x[3]);
    TransformPoint(canvas->state.transform, x, y, &command->x[4], &command->x[5]);
  }
}

void wy_canvas_close(wy_canvas* canvas) { Push(canvas, wenyi::CanvasCommandType::kClose); }

void wy_canvas_rect(wy_canvas* canvas, wy_rect rect, float rx, float ry) {
  if (!FiniteRect(rect) || !std::isfinite(rx) || !std::isfinite(ry) || rx < 0.0f || ry < 0.0f) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas rect is invalid");
    return;
  }
  if (auto* command = Push(canvas, wenyi::CanvasCommandType::kRect)) {
    command->rect = rect;
    command->radius = rx;
    command->radius_y = ry;
    command->transform = canvas->state.transform;
    try {
      AppendRoundedRectShape(command->shape_verbs, canvas->state.transform, rect, rx, ry);
    } catch (...) {
      wenyi::SetError(canvas->ctx, WY_ERR_OUT_OF_MEMORY, "failed to record canvas rect");
    }
  }
}

void wy_canvas_circle(wy_canvas* canvas, float cx, float cy, float r) {
  if (!FinitePoint(cx, cy) || !std::isfinite(r) || r < 0.0f) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas circle is invalid");
    return;
  }
  if (auto* command = Push(canvas, wenyi::CanvasCommandType::kCircle)) {
    command->rect = wy_rect{cx - r, cy - r, r * 2.0f, r * 2.0f};
    command->radius = r;
    command->radius_y = r;
    command->transform = canvas->state.transform;
    try {
      AppendEllipseShape(command->shape_verbs, canvas->state.transform, cx, cy, r, r);
    } catch (...) {
      wenyi::SetError(canvas->ctx, WY_ERR_OUT_OF_MEMORY, "failed to record canvas circle");
    }
  }
}

void wy_canvas_ellipse(wy_canvas* canvas, float cx, float cy, float rx, float ry) {
  if (!FinitePoint(cx, cy) || !std::isfinite(rx) || !std::isfinite(ry) || rx < 0.0f || ry < 0.0f) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas ellipse is invalid");
    return;
  }
  if (auto* command = Push(canvas, wenyi::CanvasCommandType::kEllipse)) {
    command->rect = wy_rect{cx - rx, cy - ry, rx * 2.0f, ry * 2.0f};
    command->radius = rx;
    command->radius_y = ry;
    command->transform = canvas->state.transform;
    try {
      AppendEllipseShape(command->shape_verbs, canvas->state.transform, cx, cy, rx, ry);
    } catch (...) {
      wenyi::SetError(canvas->ctx, WY_ERR_OUT_OF_MEMORY, "failed to record canvas ellipse");
    }
  }
}

void wy_canvas_fill(wy_canvas* canvas, wy_color color, wy_fill_rule rule) {
  if (!ValidFillRule(rule)) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas fill rule is invalid");
    return;
  }
  if (auto* command = Push(canvas, wenyi::CanvasCommandType::kFill)) {
    command->color = color;
    command->rule = rule;
    CaptureState(canvas, command, false);
  }
}

void wy_canvas_fill_gradient(wy_canvas* canvas, const wy_gradient* gradient, wy_fill_rule rule) {
  if (!ValidFillRule(rule) || !ValidGradient(gradient)) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas gradient is invalid");
    return;
  }
  if (auto* command = Push(canvas, wenyi::CanvasCommandType::kFillGradient)) {
    command->rule = rule;
    CaptureState(canvas, command, false);
    command->gradient_type = gradient->type;
    command->gradient_spread = gradient->spread;
    TransformPoint(canvas->state.transform, gradient->start.x, gradient->start.y,
                   &command->gradient_start.x, &command->gradient_start.y);
    TransformPoint(canvas->state.transform, gradient->end.x, gradient->end.y,
                   &command->gradient_end.x, &command->gradient_end.y);
    const float det = canvas->state.transform.m[0] * canvas->state.transform.m[3] -
                      canvas->state.transform.m[1] * canvas->state.transform.m[2];
    command->gradient_radius = gradient->radius * std::sqrt(std::fabs(det));
    const float local_cos = std::cos(gradient->angle);
    const float local_sin = std::sin(gradient->angle);
    const float global_x =
        canvas->state.transform.m[0] * local_cos + canvas->state.transform.m[2] * local_sin;
    const float global_y =
        canvas->state.transform.m[1] * local_cos + canvas->state.transform.m[3] * local_sin;
    command->gradient_angle =
        (global_x == 0.0f && global_y == 0.0f) ? gradient->angle : std::atan2(global_y, global_x);
    try {
      command->gradient_stops.assign(gradient->stops, gradient->stops + gradient->stop_count);
    } catch (...) {
      wenyi::SetError(canvas->ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy canvas gradient");
    }
  }
}

void wy_canvas_draw_image(wy_canvas* canvas, wy_texture texture, wy_rect dst, wy_rect src,
                          wy_color tint, int32_t filter) {
  if (canvas == nullptr || canvas->ctx == nullptr || texture == 0 ||
      canvas->ctx->textures.Get(texture) == nullptr || !FiniteRect(dst) || !FiniteRect(src) ||
      (filter != WY_IMAGE_NEAREST && filter != WY_IMAGE_LINEAR)) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas image is invalid");
    return;
  }
  if (auto* command = Push(canvas, wenyi::CanvasCommandType::kDrawImage)) {
    command->texture = texture;
    command->dst = dst;
    command->src = src;
    command->tint = tint;
    command->image_filter = static_cast<wy_image_filter>(filter);
    CaptureState(canvas, command, true);
  }
}

void wy_canvas_draw_image_nine(wy_canvas* canvas, wy_texture texture, wy_rect dst, wy_rect src,
                               wy_insets insets, wy_color tint, int32_t filter) {
  if (canvas == nullptr || canvas->ctx == nullptr ||
      canvas->ctx->textures.Get(texture) == nullptr || !FiniteRect(dst) || !FiniteRect(src) ||
      insets.top < 0.0f || insets.right < 0.0f || insets.bottom < 0.0f || insets.left < 0.0f ||
      !std::isfinite(insets.top) || !std::isfinite(insets.right) || !std::isfinite(insets.bottom) ||
      !std::isfinite(insets.left)) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas nine-patch is invalid");
    return;
  }
  const wenyi::TextureResource* resource = canvas->ctx->textures.Get(texture);
  wy_rect source = src;
  if (source.w <= 0.0f || source.h <= 0.0f) {
    source = wy_rect{0.0f, 0.0f, static_cast<float>(resource->width),
                     static_cast<float>(resource->height)};
  }
  if (insets.left + insets.right >= source.w || insets.top + insets.bottom >= source.h ||
      insets.left + insets.right >= dst.w || insets.top + insets.bottom >= dst.h) {
    wenyi::SetError(canvas->ctx, WY_ERR_INVALID_ARGUMENT, "canvas nine-patch insets are invalid");
    return;
  }
  const float sx[4] = {source.x, source.x + insets.left, source.x + source.w - insets.right,
                       source.x + source.w};
  const float sy[4] = {source.y, source.y + insets.top, source.y + source.h - insets.bottom,
                       source.y + source.h};
  const float dx[4] = {dst.x, dst.x + insets.left, dst.x + dst.w - insets.right, dst.x + dst.w};
  const float dy[4] = {dst.y, dst.y + insets.top, dst.y + dst.h - insets.bottom, dst.y + dst.h};
  for (int row = 0; row < 3; ++row) {
    for (int column = 0; column < 3; ++column) {
      const wy_rect source_slice{sx[column], sy[row], sx[column + 1] - sx[column],
                                 sy[row + 1] - sy[row]};
      const wy_rect dest_slice{dx[column], dy[row], dx[column + 1] - dx[column],
                               dy[row + 1] - dy[row]};
      if (source_slice.w <= 0.0f || source_slice.h <= 0.0f || dest_slice.w <= 0.0f ||
          dest_slice.h <= 0.0f) {
        continue;
      }
      wy_canvas_draw_image(canvas, texture, dest_slice, source_slice, tint, filter);
    }
  }
}

void wy_canvas_draw_text(wy_canvas* canvas, const char* utf8, uint32_t len, wy_point pos,
                         const wy_text_style* style) {
  if (canvas == nullptr || (utf8 == nullptr && len != 0) || len > (1u << 24) ||
      !FinitePoint(pos.x, pos.y) || (style != nullptr && !wenyi::ValidateTextStyle(*style))) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas text is invalid");
    return;
  }
  if (auto* command = Push(canvas, wenyi::CanvasCommandType::kDrawText)) {
    command->text_pos = pos;
    CaptureState(canvas, command, true);
    if (style != nullptr) {
      command->text_style = *style;
      command->text_style.struct_size = sizeof(command->text_style);
    } else {
      wy_text_style_init(&command->text_style);
    }
    try {
      command->text.assign(utf8 == nullptr ? "" : utf8, len);
    } catch (...) {
      wenyi::SetError(canvas->ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy canvas text");
    }
  }
}

void wy_canvas_stroke(wy_canvas* canvas, const wy_stroke* stroke) {
  if (stroke == nullptr || !wenyi::ValidStruct(stroke, sizeof(*stroke))) {
    return;
  }
  if (!std::isfinite(stroke->width) || stroke->width < 0.0f ||
      !std::isfinite(stroke->miter_limit) || stroke->miter_limit < 0.0f ||
      stroke->cap < WY_CAP_BUTT || stroke->cap > WY_CAP_SQUARE || stroke->join < WY_JOIN_MITER ||
      stroke->join > WY_JOIN_BEVEL || stroke->dash_count > kMaxDashCount ||
      (stroke->dash_count != 0 && stroke->dash == nullptr)) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas stroke is invalid");
    return;
  }
  for (uint32_t index = 0; index < stroke->dash_count; ++index) {
    if (!std::isfinite(stroke->dash[index]) || stroke->dash[index] < 0.0f) {
      wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                      "canvas dash is invalid");
      return;
    }
  }
  if (auto* command = Push(canvas, wenyi::CanvasCommandType::kStroke)) {
    command->stroke = *stroke;
    CaptureState(canvas, command, false);
    if (stroke->dash != nullptr && stroke->dash_count != 0) {
      try {
        command->dash.assign(stroke->dash, stroke->dash + stroke->dash_count);
      } catch (...) {
        wenyi::SetError(canvas->ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy canvas dash");
        command->stroke.dash = nullptr;
        command->stroke.dash_count = 0;
        return;
      }
      command->stroke.dash = command->dash.data();
    } else {
      command->stroke.dash = nullptr;
      command->stroke.dash_count = 0;
    }
  }
}

void wy_canvas_clip(wy_canvas* canvas, wy_fill_rule rule) {
  if (!ValidFillRule(rule)) {
    wenyi::SetError(canvas == nullptr ? nullptr : canvas->ctx, WY_ERR_INVALID_ARGUMENT,
                    "canvas clip rule is invalid");
    return;
  }
  if (auto* command = Push(canvas, wenyi::CanvasCommandType::kClip)) {
    command->rule = rule;
    ++canvas->state.clip_depth;
  }
}

}  // extern "C"
