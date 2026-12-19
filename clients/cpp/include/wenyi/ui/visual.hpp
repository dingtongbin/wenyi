// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Plain base-component styles.
//
// These are local, neutral defaults owned by the browser-like base kit. They
// are not a global token registry or a public design-system API. Components
// receive plain style values through the public C ABI.

#include <array>

#include "wenyi/client/style.hpp"
#include "wenyi/client/types.hpp"
#include "wenyi/ui/options.hpp"

namespace wenyi::ui::detail {

// Browser-native control palette: white surface, black text, #767676 control
// borders, #efefef button faces. There is deliberately no accent hue; state is
// expressed by luminance and the native control shape.
inline constexpr client::Color kText = client::Color::rgb(0x000000);
inline constexpr client::Color kTextMuted = client::Color::rgb(0x5F5F5F);
inline constexpr client::Color kTextSubtle = client::Color::rgb(0x767676);
inline constexpr client::Color kSurface = client::Color::rgb(0xFFFFFF);
inline constexpr client::Color kSurfaceRaised = client::Color::rgb(0xFFFFFF);
inline constexpr client::Color kSurfaceSunken = client::Color::rgb(0xEFEFEF);
inline constexpr client::Color kSurfaceHover = client::Color::rgb(0xE4E4E4);
inline constexpr client::Color kBorder = client::Color::rgb(0xD9D9D9);
inline constexpr client::Color kBorderStrong = client::Color::rgb(0x767676);
// Native button/key face, its darker hover and pressed states, and the neutral
// placeholder color used inside empty text fields.
inline constexpr client::Color kControlFace = client::Color::rgb(0xEFEFEF);
inline constexpr client::Color kControlFaceHover = client::Color::rgb(0xE4E4E4);
inline constexpr client::Color kControlFacePressed = client::Color::rgb(0xD4D4D4);
inline constexpr client::Color kPlaceholder = client::Color::rgb(0x767676);
inline constexpr client::Color kPrimary = client::Color::rgb(0x202020);
inline constexpr client::Color kPrimaryHover = client::Color::rgb(0x3C3C3C);
inline constexpr client::Color kPrimaryPressed = client::Color::rgb(0x000000);
inline constexpr client::Color kPrimarySoft = client::Color::rgb(0xE8E8E8);
inline constexpr client::Color kPrimarySoftHover = client::Color::rgb(0xDADADA);
inline constexpr client::Color kOnPrimary = client::Color::rgb(0xFFFFFF);
inline constexpr client::Color kFocus = client::Color::rgb(0x000000);
inline constexpr client::Color kDanger = client::Color::rgb(0x202020);
inline constexpr client::Color kOverlayScrim = client::Color(0, 0, 0, 96);

// Chrome-like native scrollbar defaults shared by client scroll views and
// native scroll wrappers. These are local plain style values, not theme tokens.
inline constexpr float kScrollbarThickness = 4.0f;
inline constexpr float kScrollbarMinThumbExtent = 24.0f;
inline constexpr float kScrollbarThumbRadius = 2.0f;
inline constexpr client::Color kScrollbarThumb = client::Color::rgb(0x9E9E9E);

inline constexpr float kBorderWidth = 1.0f;
inline constexpr float kFocusWidth = 1.0f;
inline constexpr float kLineHeight = 1.4f;
inline constexpr float kRadiusSmall = 2.0f;
inline constexpr float kRadiusMedium = 2.0f;
inline constexpr float kRadiusLarge = 4.0f;
inline constexpr float kRadiusXLarge = 4.0f;
inline constexpr float kButtonRadius = 4.0f;
inline constexpr float kRadiusPill = 999.0f;

inline constexpr std::array<float, 8> kSpaceScale{4.0f,  8.0f,  12.0f, 16.0f,
                                                  24.0f, 32.0f, 48.0f, 64.0f};

inline float space(int index) {
  if (index < 0) {
    index = 0;
  }
  if (index >= static_cast<int>(kSpaceScale.size())) {
    index = static_cast<int>(kSpaceScale.size()) - 1;
  }
  return kSpaceScale[static_cast<size_t>(index)];
}

inline float control_height(ControlSize size) {
  switch (size) {
    case ControlSize::kSmall:
      return 30.0f;
    case ControlSize::kLarge:
      return 46.0f;
    case ControlSize::kMedium:
    default:
      return 38.0f;
  }
}

inline float font_size(TextRole role) {
  switch (role) {
    case TextRole::kCaption:
      return 12.0f;
    case TextRole::kTitle:
      return 20.0f;
    case TextRole::kDisplay:
      return 30.0f;
    case TextRole::kBody:
    default:
      return 14.0f;
  }
}

inline float text_size(ControlSize size) {
  switch (size) {
    case ControlSize::kSmall:
      return 12.0f;
    case ControlSize::kLarge:
      return 15.0f;
    case ControlSize::kMedium:
    default:
      return 14.0f;
  }
}

inline client::Style surface_card(float padding = 12.0f) {
  client::Style style;
  style.background(kSurface)
      .border(kBorderWidth, kBorder)
      .radius(kRadiusLarge)
      .padding(padding)
      .flex_shrink(0.0f);
  return style;
}

inline client::Style badge_style() {
  client::Style style;
  style.background(kSurfaceSunken)
      .border(kBorderWidth, kBorderStrong)
      .radius(kRadiusPill)
      .padding(4.0f, 8.0f)
      .align_items(client::Align::kCenter)
      .justify_content(client::Justify::kCenter)
      .flex_shrink(0.0f);
  return style;
}

inline client::Style divider_style() {
  client::Style style;
  style.height(kBorderWidth).fill_width().background(kBorder).flex_shrink(0.0f);
  return style;
}

inline client::TextStyle text_style(TextRole role, client::Color color = kText) {
  client::TextStyle style;
  const float size = font_size(role);
  style.size(size).line_height(size * kLineHeight).color(color).wrap(true);
  return style;
}

inline client::TextStyle label_style(client::Color color = kText) {
  return text_style(TextRole::kBody, color).wrap(false);
}

// Badges are single-line compact labels; the line box must fit inside the
// 20px badge interior after the 1px border.
inline constexpr float kBadgeLineHeight = 16.0f;

inline client::TextStyle badge_label_style() {
  client::TextStyle style = label_style(kText);
  style.line_height(kBadgeLineHeight);
  return style;
}

inline constexpr float kButtonLabelHeightPad = 2.0f;

inline client::TextStyle button_label_style(ButtonVariant variant, ControlSize size) {
  const float label_size = text_size(size);
  client::TextStyle style;
  style.size(label_size)
      .line_height(label_size + kButtonLabelHeightPad)
      .align(client::TextAlign::kCenter)
      .wrap(false)
      .color(variant == ButtonVariant::kSolid ? kOnPrimary : kText);
  return style;
}

struct ButtonStyles {
  client::Style base;
  client::Style hover;
  client::Style pressed;
  client::Style focus;
  client::Style disabled;
  client::TextStyle label;
};

inline client::Style button_base(ButtonVariant variant, ControlSize size) {
  const float height = control_height(size);
  const float horizontal =
      size == ControlSize::kSmall ? space(2) : (size == ControlSize::kLarge ? space(4) : space(3));
  client::Style style;
  style.height(height)
      .min_width(size == ControlSize::kSmall ? 60.0f : 72.0f)
      .padding(0.0f, horizontal)
      .radius(kButtonRadius)
      .display(client::Display::kRow)
      .align_items(client::Align::kCenter)
      .justify_content(client::Justify::kCenter)
      .gap(space(1))
      .cursor(client::Cursor::kHand)
      .flex_shrink(0.0f)
      .border(kBorderWidth, kBorder);

  switch (variant) {
    case ButtonVariant::kSolid:
      style.background(kPrimary).border_color(kPrimary);
      break;
    case ButtonVariant::kSoft:
      style.background(kPrimarySoft).border_color(kPrimarySoft);
      break;
    case ButtonVariant::kOutline:
      style.background(kControlFace).border_color(kBorderStrong);
      break;
    case ButtonVariant::kGhost:
      style.background(client::transparent()).border_color(client::transparent());
      break;
  }
  return style;
}

inline ButtonStyles button_styles(ButtonVariant variant, ControlSize size) {
  ButtonStyles result;
  result.base = button_base(variant, size);
  result.label = button_label_style(variant, size);

  result.hover = result.base;
  result.pressed = result.base;
  result.focus = result.base;
  result.disabled = result.base;

  switch (variant) {
    case ButtonVariant::kSolid:
      result.hover.background(kPrimaryHover).border_color(kPrimaryHover);
      result.pressed.background(kPrimaryPressed).border_color(kPrimaryPressed);
      break;
    case ButtonVariant::kSoft:
      result.hover.background(kPrimarySoftHover).border_color(kPrimarySoftHover);
      result.pressed.background(kPrimarySoft).border_color(kPrimary);
      break;
    case ButtonVariant::kOutline:
      result.hover.background(kControlFaceHover).border_color(kBorderStrong);
      result.pressed.background(kControlFacePressed).border_color(kBorderStrong);
      break;
    case ButtonVariant::kGhost:
      result.hover.background(kSurfaceHover).border_color(client::transparent());
      result.pressed.background(kPrimarySoft).border_color(client::transparent());
      break;
  }

  result.focus.border(kFocusWidth, kFocus)
      .background(client::Color::from_wy(result.base.wy().background));
  result.disabled.background(kSurfaceSunken).border_color(kBorder);
  return result;
}

// Merges a visual state's face/border colors onto the caller's current style
// so state transitions preserve explicit layout overrides.
inline client::Style merge_button_state(const client::Style& base, const client::Style& palette,
                                        bool keep_background = false) {
  client::Style merged = base;
  if (!keep_background) {
    merged.background(client::Color::from_wy(palette.wy().background));
  }
  merged.border(palette.wy().border_width[0], client::Color::from_wy(palette.wy().border_color));
  return merged;
}

inline client::Style input_base(ControlSize size) {
  client::Style style;
  style.height(control_height(size))
      .width_percent(100.0f)
      .padding(0.0f, space(2))
      .display(client::Display::kRow)
      .align_items(client::Align::kCenter)
      .background(kSurface)
      .border(kBorderWidth, kBorderStrong)
      .radius(kRadiusMedium)
      .flex_shrink(0.0f);
  if (size == ControlSize::kLarge) {
    // Keep the larger editor text optically centered across glyph rasterizers.
    style.padding(0.0f, space(2), 3.0f, space(2));
  }
  return style;
}

inline client::TextStyle input_text_style(ControlSize size) {
  client::TextStyle style;
  const float resolved = text_size(size);
  // Keep the line box close to the glyph height so the caret and selection
  // highlight line up with the painted text.
  style.size(resolved).line_height(resolved * kLineHeight).color(kText).wrap(false);
  return style;
}

inline client::Style input_focus_style(const client::Style& base) {
  client::Style focus = base;
  focus.border(kFocusWidth, kFocus);
  return focus;
}

inline client::Style input_disabled_style(const client::Style& base) {
  client::Style disabled = base;
  disabled.background(kSurfaceSunken).border_color(kBorder);
  return disabled;
}

inline client::Style scrim_style() {
  client::Style style;
  style.absolute()
      .left(0.0f)
      .top(0.0f)
      .right(0.0f)
      .bottom(0.0f)
      .background(kOverlayScrim)
      .z_index(100);
  return style;
}

}  // namespace wenyi::ui::detail
