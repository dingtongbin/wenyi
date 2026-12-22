// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Fluent builders over the public style primitives in wenyi.h.
//
// A Style is a plain wy_style value. It is safe to copy, store in a component
// record and pass to component create/set_style. The C ABI copies the record.

#include <cstdint>
#include <cstring>

#include "wenyi/client/types.hpp"
#include "wenyi/wenyi.h"

namespace wenyi::client {

class Style {
 public:
  Style() { wy_style_init(&style_, sizeof(style_)); }

  static Style from_wy(const wy_style& style) {
    Style result;
    result.style_ = style;
    result.style_.struct_size = static_cast<uint32_t>(sizeof(wy_style));
    return result;
  }

  const wy_style& wy() const { return style_; }
  wy_style& wy_mutable() { return style_; }

  Style& display(Display value) {
    style_.display = static_cast<int32_t>(value);
    return *this;
  }
  Style& position(int32_t value) {
    style_.position = value;
    return *this;
  }
  Style& absolute() { return position(WY_POSITION_ABSOLUTE); }
  Style& relative() { return position(WY_POSITION_RELATIVE); }
  Style& box_sizing(int32_t value) {
    style_.box_sizing = value;
    return *this;
  }

  Style& width(Length value) {
    style_.width = value.to_wy();
    return *this;
  }
  Style& height(Length value) {
    style_.height = value.to_wy();
    return *this;
  }
  Style& width(float pixels) { return width(Length::px(pixels)); }
  Style& height(float pixels) { return height(Length::px(pixels)); }
  Style& width_percent(float value) { return width(Length::percent(value)); }
  Style& height_percent(float value) { return height(Length::percent(value)); }
  Style& min_width(Length value) {
    style_.min_width = value.to_wy();
    return *this;
  }
  Style& min_height(Length value) {
    style_.min_height = value.to_wy();
    return *this;
  }
  Style& max_width(Length value) {
    style_.max_width = value.to_wy();
    return *this;
  }
  Style& max_height(Length value) {
    style_.max_height = value.to_wy();
    return *this;
  }
  Style& min_width(float pixels) { return min_width(Length::px(pixels)); }
  Style& min_height(float pixels) { return min_height(Length::px(pixels)); }
  Style& max_width(float pixels) { return max_width(Length::px(pixels)); }
  Style& max_height(float pixels) { return max_height(Length::px(pixels)); }

  Style& left(Length value) {
    style_.left = value.to_wy();
    return *this;
  }
  Style& top(Length value) {
    style_.top = value.to_wy();
    return *this;
  }
  Style& right(Length value) {
    style_.right = value.to_wy();
    return *this;
  }
  Style& bottom(Length value) {
    style_.bottom = value.to_wy();
    return *this;
  }
  Style& left(float pixels) { return left(Length::px(pixels)); }
  Style& top(float pixels) { return top(Length::px(pixels)); }
  Style& right(float pixels) { return right(Length::px(pixels)); }
  Style& bottom(float pixels) { return bottom(Length::px(pixels)); }

  Style& padding(float all) {
    style_.padding[0] = all;
    style_.padding[1] = all;
    style_.padding[2] = all;
    style_.padding[3] = all;
    return *this;
  }
  Style& padding(float vertical, float horizontal) {
    style_.padding[0] = vertical;
    style_.padding[1] = horizontal;
    style_.padding[2] = vertical;
    style_.padding[3] = horizontal;
    return *this;
  }
  Style& padding(float top, float right, float bottom, float left) {
    style_.padding[0] = top;
    style_.padding[1] = right;
    style_.padding[2] = bottom;
    style_.padding[3] = left;
    return *this;
  }
  Style& margin(float all) {
    style_.margin[0] = all;
    style_.margin[1] = all;
    style_.margin[2] = all;
    style_.margin[3] = all;
    return *this;
  }
  Style& margin(float vertical, float horizontal) {
    style_.margin[0] = vertical;
    style_.margin[1] = horizontal;
    style_.margin[2] = vertical;
    style_.margin[3] = horizontal;
    return *this;
  }
  Style& margin(float top, float right, float bottom, float left) {
    style_.margin[0] = top;
    style_.margin[1] = right;
    style_.margin[2] = bottom;
    style_.margin[3] = left;
    return *this;
  }
  Style& border_width(float all) {
    style_.border_width[0] = all;
    style_.border_width[1] = all;
    style_.border_width[2] = all;
    style_.border_width[3] = all;
    return *this;
  }
  Style& border_width(float top, float right, float bottom, float left) {
    style_.border_width[0] = top;
    style_.border_width[1] = right;
    style_.border_width[2] = bottom;
    style_.border_width[3] = left;
    return *this;
  }
  Style& border_color(Color color) {
    style_.border_color = color.to_wy();
    return *this;
  }
  Style& border_color_top(Color color) {
    style_.border_colors[0] = color.to_wy();
    return *this;
  }
  Style& border_color_right(Color color) {
    style_.border_colors[1] = color.to_wy();
    return *this;
  }
  Style& border_color_bottom(Color color) {
    style_.border_colors[2] = color.to_wy();
    return *this;
  }
  Style& border_color_left(Color color) {
    style_.border_colors[3] = color.to_wy();
    return *this;
  }
  Style& border(float width, Color color) { return border_width(width).border_color(color); }

  Style& background(Color color) {
    style_.background = color.to_wy();
    return *this;
  }
  Style& radius(float all) {
    style_.border_radius[0] = all;
    style_.border_radius[1] = all;
    style_.border_radius[2] = all;
    style_.border_radius[3] = all;
    return *this;
  }
  Style& radius(float top_left, float top_right, float bottom_right, float bottom_left) {
    style_.border_radius[0] = top_left;
    style_.border_radius[1] = top_right;
    style_.border_radius[2] = bottom_right;
    style_.border_radius[3] = bottom_left;
    return *this;
  }
  Style& gap(float value) {
    style_.gap = value;
    return *this;
  }
  Style& flex_grow(float value) {
    style_.flex_grow = value;
    return *this;
  }
  Style& flex_shrink(float value) {
    style_.flex_shrink = value;
    return *this;
  }
  Style& flex_basis(Length value) {
    style_.flex_basis = value.to_wy();
    return *this;
  }
  Style& flex(float grow, float shrink = 1.0f, Length basis = Length::auto_value()) {
    style_.flex_grow = grow;
    style_.flex_shrink = shrink;
    style_.flex_basis = basis.to_wy();
    return *this;
  }
  Style& align_items(Align value) {
    style_.align_items = static_cast<int32_t>(value);
    return *this;
  }
  Style& align_self(Align value) {
    style_.align_self = static_cast<int32_t>(value);
    return *this;
  }
  Style& justify_content(Justify value) {
    style_.justify_content = static_cast<int32_t>(value);
    return *this;
  }
  Style& overflow(Overflow value) {
    style_.overflow_x = static_cast<int32_t>(value);
    style_.overflow_y = static_cast<int32_t>(value);
    return *this;
  }
  Style& overflow(Overflow x, Overflow y) {
    style_.overflow_x = static_cast<int32_t>(x);
    style_.overflow_y = static_cast<int32_t>(y);
    return *this;
  }
  Style& clip() { return overflow(Overflow::kHidden); }
  Style& opacity(float value) {
    style_.opacity = value;
    return *this;
  }
  Style& z_index(int32_t value) {
    style_.z_index = value;
    return *this;
  }
  Style& cursor(Cursor value) {
    style_.cursor = static_cast<int32_t>(value);
    return *this;
  }
  Style& blend_mode(wy_blend_mode value) {
    style_.blend_mode = static_cast<int32_t>(value);
    return *this;
  }
  Style& shadow(Color color, float offset_x, float offset_y, float blur) {
    style_.shadow_color = color.to_wy();
    style_.shadow_offset_x = offset_x;
    style_.shadow_offset_y = offset_y;
    style_.shadow_blur = blur;
    return *this;
  }
  Style& ambient_shadow(Color color, float offset_x, float offset_y, float blur) {
    style_.shadow_ambient_color = color.to_wy();
    style_.shadow_ambient_offset_x = offset_x;
    style_.shadow_ambient_offset_y = offset_y;
    style_.shadow_ambient_blur = blur;
    return *this;
  }
  Style& blur(float radius) {
    style_.blur_radius = radius;
    return *this;
  }
  Style& transform(float a, float b, float c, float d, float e, float f) {
    style_.transform[0] = a;
    style_.transform[1] = b;
    style_.transform[2] = c;
    style_.transform[3] = d;
    style_.transform[4] = e;
    style_.transform[5] = f;
    return *this;
  }
  Style& translate(float x, float y) { return transform(1.0f, 0.0f, 0.0f, 1.0f, x, y); }
  Style& transition(uint32_t properties, uint32_t duration_ms, int32_t easing = 0) {
    style_.transition_properties = properties;
    style_.transition_duration_ms = duration_ms;
    style_.transition_easing = easing;
    return *this;
  }
  Style& transition_delay(uint32_t delay_ms) {
    style_.transition_delay_ms = delay_ms;
    return *this;
  }
  Style& transition_ignore_reduced_motion(bool ignore = true) {
    if (ignore) {
      style_.transition_flags |= WY_STYLE_TRANSITION_FLAG_IGNORE_REDUCED_MOTION;
    } else {
      style_.transition_flags &= ~WY_STYLE_TRANSITION_FLAG_IGNORE_REDUCED_MOTION;
    }
    return *this;
  }
  Style& fill_width() { return width_percent(100.0f); }
  Style& fill_height() { return height_percent(100.0f); }

 private:
  wy_style style_{};
};

class TextStyle {
 public:
  TextStyle() { wy_text_style_init(&text_style_); }

  static TextStyle from_wy(const wy_text_style& text_style) {
    TextStyle result;
    result.text_style_ = text_style;
    result.text_style_.struct_size = static_cast<uint32_t>(sizeof(wy_text_style));
    return result;
  }

  const wy_text_style& wy() const { return text_style_; }
  wy_text_style& wy_mutable() { return text_style_; }

  TextStyle& font(wy_font value) {
    text_style_.font = value;
    return *this;
  }
  TextStyle& size(float value) {
    text_style_.size = value;
    return *this;
  }
  TextStyle& line_height(float value) {
    text_style_.line_height = value;
    return *this;
  }
  TextStyle& color(Color value) {
    text_style_.color = value.to_wy();
    return *this;
  }
  TextStyle& align(TextAlign value) {
    text_style_.align = static_cast<int32_t>(value);
    return *this;
  }
  TextStyle& wrap(bool enabled) {
    text_style_.wrap = enabled ? 1 : 0;
    return *this;
  }
  TextStyle& letter_spacing(float value) {
    text_style_.letter_spacing = value;
    return *this;
  }
  TextStyle& family(std::string_view value) {
    const size_t length =
        value.size() < WY_FONT_FAMILY_MAX - 1 ? value.size() : WY_FONT_FAMILY_MAX - 1;
    for (char& slot : text_style_.font_family) {
      slot = '\0';
    }
    if (length != 0) {
      std::memcpy(text_style_.font_family, value.data(), length);
    }
    return *this;
  }
  TextStyle& weight(int32_t value) {
    text_style_.font_weight = value;
    return *this;
  }
  TextStyle& style(FontStyle value) {
    text_style_.font_style = static_cast<int32_t>(value);
    return *this;
  }

 private:
  wy_text_style text_style_{};
};

}  // namespace wenyi::client
