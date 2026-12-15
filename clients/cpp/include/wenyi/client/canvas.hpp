// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// RAII Canvas wrapper over the public immediate-drawing C ABI.
//
// Canvas is the public escape hatch for custom painting such as a console
// grid. It is not a raw node tree builder and it creates no UI component tree.

#include <cstdint>
#include <utility>

#include "wenyi/client/component.hpp"
#include "wenyi/client/context.hpp"
#include "wenyi/client/style.hpp"
#include "wenyi/client/types.hpp"
#include "wenyi/wenyi.h"

namespace wenyi::client {

class Canvas {
 public:
  Canvas() = default;

  static Canvas begin(Context& context, const Component& node) {
    Canvas canvas;
    canvas.context_ = &context;
    canvas.canvas_ = wy_canvas_begin(context.native_handle(), node.handle());
    return canvas;
  }

  Canvas(const Canvas&) = delete;
  Canvas& operator=(const Canvas&) = delete;

  Canvas(Canvas&& other) noexcept
      : context_(other.context_), canvas_(other.canvas_) {
    other.context_ = nullptr;
    other.canvas_ = nullptr;
  }

  Canvas& operator=(Canvas&& other) noexcept {
    if (this != &other) {
      end();
      context_ = other.context_;
      canvas_ = other.canvas_;
      other.context_ = nullptr;
      other.canvas_ = nullptr;
    }
    return *this;
  }

  ~Canvas() { end(); }

  bool ok() const { return canvas_ != nullptr; }
  explicit operator bool() const { return ok(); }
  wy_canvas* native_handle() const { return canvas_; }

  void end() {
    if (canvas_ != nullptr) {
      wy_canvas_end(canvas_);
      canvas_ = nullptr;
    }
  }

  Canvas& begin_path() {
    wy_canvas_begin_path(canvas_);
    return *this;
  }
  Canvas& move_to(float x, float y) {
    wy_canvas_move_to(canvas_, x, y);
    return *this;
  }
  Canvas& line_to(float x, float y) {
    wy_canvas_line_to(canvas_, x, y);
    return *this;
  }
  Canvas& quad_to(float cx, float cy, float x, float y) {
    wy_canvas_quad_to(canvas_, cx, cy, x, y);
    return *this;
  }
  Canvas& cubic_to(float c1x, float c1y, float c2x, float c2y, float x, float y) {
    wy_canvas_cubic_to(canvas_, c1x, c1y, c2x, c2y, x, y);
    return *this;
  }
  Canvas& close() {
    wy_canvas_close(canvas_);
    return *this;
  }
  Canvas& rect(wy_rect rect, float rx = 0.0f, float ry = 0.0f) {
    wy_canvas_rect(canvas_, rect, rx, ry);
    return *this;
  }
  Canvas& circle(float cx, float cy, float radius) {
    wy_canvas_circle(canvas_, cx, cy, radius);
    return *this;
  }
  Canvas& fill(wy_color color, wy_fill_rule rule = WY_FILL_NONZERO) {
    wy_canvas_fill(canvas_, color, rule);
    return *this;
  }
  Canvas& stroke(const wy_stroke& stroke) {
    wy_canvas_stroke(canvas_, &stroke);
    return *this;
  }
  Canvas& stroke(const wy_stroke* stroke) {
    wy_canvas_stroke(canvas_, stroke);
    return *this;
  }
  Canvas& draw_text(const char* utf8, uint32_t len, wy_point position,
                    const wy_text_style* style) {
    wy_canvas_draw_text(canvas_, utf8, len, position, style);
    return *this;
  }
  Canvas& save() {
    wy_canvas_save(canvas_);
    return *this;
  }
  Canvas& restore() {
    wy_canvas_restore(canvas_);
    return *this;
  }
  Canvas& translate(float x, float y) {
    wy_canvas_translate(canvas_, x, y);
    return *this;
  }
  Canvas& scale(float x, float y) {
    wy_canvas_scale(canvas_, x, y);
    return *this;
  }
  Canvas& rotate(float radians) {
    wy_canvas_rotate(canvas_, radians);
    return *this;
  }
  Canvas& concat_transform(float a, float b, float c, float d, float e, float f) {
    const float matrix[6] = {a, b, c, d, e, f};
    wy_canvas_concat_transform(canvas_, matrix);
    return *this;
  }
  Canvas& clip(wy_fill_rule rule = WY_FILL_NONZERO) {
    wy_canvas_clip(canvas_, rule);
    return *this;
  }

 private:
  Context* context_ = nullptr;
  wy_canvas* canvas_ = nullptr;
};

}  // namespace wenyi::client
