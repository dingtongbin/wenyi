// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Small value types shared by the client wrapper and the UI framework.
//
// These types are client-owned. They are converted to fixed C records only for
// the duration of a C ABI call; no STL type crosses the ABI.

#include <cstdint>
#include <string>
#include <string_view>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace wenyi::client {

inline std::string_view view(wy_str text) {
  if (text.data == nullptr || text.len == 0) {
    return {};
  }
  return std::string_view(text.data, text.len);
}

inline std::string to_string(wy_str text) { return std::string(view(text)); }

// Borrowed input view for calls whose callee copies the bytes before returning.
inline wy_str borrowed(std::string_view text) {
  wy_str value{};
  value.len = static_cast<uint32_t>(text.size());
  value.flags = WY_STR_BORROWED;
  value.data = text.empty() ? nullptr : text.data();
  return value;
}

// Static string for compile-time literals; the pointer must outlive the call.
inline wy_str literal(std::string_view text) {
  wy_str value{};
  value.len = static_cast<uint32_t>(text.size());
  value.flags = WY_STR_STATIC;
  value.data = text.empty() ? nullptr : text.data();
  return value;
}

class Color {
 public:
  constexpr Color() = default;
  constexpr Color(uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha = 255)
      : r(red), g(green), b(blue), a(alpha) {}

  // 0xRRGGBB
  static constexpr Color rgb(uint32_t value, uint8_t alpha = 255) {
    return Color(static_cast<uint8_t>((value >> 16) & 0xffu),
                 static_cast<uint8_t>((value >> 8) & 0xffu), static_cast<uint8_t>(value & 0xffu),
                 alpha);
  }

  // 0xRRGGBBAA
  static constexpr Color rgba(uint32_t value) {
    return Color(static_cast<uint8_t>((value >> 24) & 0xffu),
                 static_cast<uint8_t>((value >> 16) & 0xffu),
                 static_cast<uint8_t>((value >> 8) & 0xffu), static_cast<uint8_t>(value & 0xffu));
  }

  static constexpr Color from_wy(wy_color color) {
    return Color(color.r, color.g, color.b, color.a);
  }

  constexpr wy_color to_wy() const { return wy_color{r, g, b, a}; }

  constexpr Color with_alpha(uint8_t alpha) const { return Color(r, g, b, alpha); }

  Color mix(const Color& other, float amount) const {
    if (amount <= 0.0f) {
      return *this;
    }
    if (amount >= 1.0f) {
      return other;
    }
    const auto blend = [amount](uint8_t first, uint8_t second) {
      const float value = static_cast<float>(first) +
                          (static_cast<float>(second) - static_cast<float>(first)) * amount;
      return static_cast<uint8_t>(value + 0.5f);
    };
    return Color(blend(r, other.r), blend(g, other.g), blend(b, other.b), blend(a, other.a));
  }

  bool operator==(const Color& other) const {
    return r == other.r && g == other.g && b == other.b && a == other.a;
  }
  bool operator!=(const Color& other) const { return !(*this == other); }

  uint8_t r = 0;
  uint8_t g = 0;
  uint8_t b = 0;
  uint8_t a = 255;
};

constexpr Color transparent() { return Color(0, 0, 0, 0); }

// A layout length is one of auto, logical pixels, or a percentage.
class Length {
 public:
  constexpr Length() = default;
  constexpr Length(int32_t kind, float value) : kind_(kind), value_(value) {}

  static constexpr Length auto_value() { return Length(WY_LENGTH_AUTO, 0.0f); }
  static constexpr Length px(float pixels) { return Length(WY_LENGTH_PX, pixels); }
  static constexpr Length percent(float percent) { return Length(WY_LENGTH_PERCENT, percent); }

  constexpr wy_length to_wy() const { return wy_length{kind_, value_}; }
  constexpr int32_t kind() const { return kind_; }
  constexpr float value() const { return value_; }

 private:
  int32_t kind_ = WY_LENGTH_AUTO;
  float value_ = 0.0f;
};

inline Length px(float pixels) { return Length::px(pixels); }
inline Length percent(float value) { return Length::percent(value); }
inline Length auto_length() { return Length::auto_value(); }

enum class Align : int32_t {
  kStart = WY_ALIGN_START,
  kCenter = WY_ALIGN_CENTER,
  kEnd = WY_ALIGN_END,
  kStretch = WY_ALIGN_STRETCH,
  kAuto = WY_ALIGN_AUTO,
};

enum class Justify : int32_t {
  kStart = WY_JUSTIFY_START,
  kCenter = WY_JUSTIFY_CENTER,
  kEnd = WY_JUSTIFY_END,
  kSpaceBetween = WY_JUSTIFY_SPACE_BETWEEN,
  kSpaceAround = WY_JUSTIFY_SPACE_AROUND,
};

enum class Display : int32_t {
  kBlock = WY_DISPLAY_BLOCK,
  kRow = WY_DISPLAY_ROW,
  kColumn = WY_DISPLAY_COLUMN,
  kNone = WY_DISPLAY_NONE,
};

enum class Overflow : int32_t {
  kVisible = WY_OVERFLOW_VISIBLE,
  kHidden = WY_OVERFLOW_HIDDEN,
  kScroll = WY_OVERFLOW_SCROLL,
};

enum class Cursor : int32_t {
  kAuto = WY_CURSOR_AUTO,
  kArrow = WY_CURSOR_ARROW,
  kIbeam = WY_CURSOR_IBEAM,
  kHand = WY_CURSOR_HAND,
  kCrosshair = WY_CURSOR_CROSSHAIR,
  kResizeHorizontal = WY_CURSOR_RESIZE_HORIZONTAL,
  kResizeVertical = WY_CURSOR_RESIZE_VERTICAL,
  kMove = WY_CURSOR_MOVE,
  kNotAllowed = WY_CURSOR_NOT_ALLOWED,
  kHidden = WY_CURSOR_HIDDEN,
};

enum class TextAlign : int32_t {
  kStart = 0,
  kCenter = 1,
  kEnd = 2,
};

enum class FontStyle : int32_t {
  kNormal = WY_FONT_STYLE_NORMAL,
  kItalic = WY_FONT_STYLE_ITALIC,
  kOblique = WY_FONT_STYLE_OBLIQUE,
};

enum class A11yRole : int32_t {
  kNone = WY_A11Y_ROLE_NONE,
  kGeneric = WY_A11Y_ROLE_GENERIC,
  kButton = WY_A11Y_ROLE_BUTTON,
  kCheckbox = WY_A11Y_ROLE_CHECKBOX,
  kRadio = WY_A11Y_ROLE_RADIO,
  kSwitch = WY_A11Y_ROLE_SWITCH,
  kSlider = WY_A11Y_ROLE_SLIDER,
  kTextInput = WY_A11Y_ROLE_TEXT_INPUT,
  kLabel = WY_A11Y_ROLE_LABEL,
  kImage = WY_A11Y_ROLE_IMAGE,
  kList = WY_A11Y_ROLE_LIST,
  kListItem = WY_A11Y_ROLE_LIST_ITEM,
  kDialog = WY_A11Y_ROLE_DIALOG,
  kProgress = WY_A11Y_ROLE_PROGRESS,
  kGroup = 14,
  kTooltip = 15,
  kStatus = 16,
  kAlert = 17,
  kMenu = 18,
  kMenuItem = 19,
};

}  // namespace wenyi::client
