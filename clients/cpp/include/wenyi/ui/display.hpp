// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Display wrappers over native Badge (16), ProgressBar (14), Spinner (15) and
// IconButton (3). Badge/Progress/Spinner painting is core-owned. IconButton
// paints WY_PROP_ICON texture handles natively in core; the client Text child
// remains the fallback for string glyphs because the frozen IconButton type
// contract has no glyph/text property for font-handle icons.

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "wenyi/client/client.hpp"
#include "wenyi/ui/controls.hpp"
#include "wenyi/ui/element.hpp"
#include "wenyi/ui/options.hpp"
#include "wenyi/ui/visual.hpp"

namespace wenyi::ui {

class Badge : public Element {
 public:
  explicit Badge(Element& parent, std::string_view text = {})
      : Element(parent.ui(), parent.handle(), WY_TYPE_BADGE, badge_style()) {
    text_style(detail::badge_label_style());
    component().set_str(WY_PROP_TEXT, text);
    if (!text.empty()) {
      a11y(client::A11yRole::kLabel, text);
    }
  }

  Badge& text(std::string_view value) {
    component().set_str(WY_PROP_TEXT, value);
    a11y(client::A11yRole::kLabel, value);
    return *this;
  }

  Badge& count(int64_t value, int64_t maximum = 0) {
    component().set_i64(WY_PROP_COUNT, value);
    if (maximum > 0) {
      component().set_i64(WY_PROP_MAX_COUNT, maximum);
    }
    return *this;
  }

  int64_t count() const {
    return const_cast<Badge*>(this)->component().get_i64(WY_PROP_COUNT).value_or(0);
  }

  int64_t max_count() const {
    return const_cast<Badge*>(this)->component().get_i64(WY_PROP_MAX_COUNT).value_or(0);
  }

  client::Result<std::string> text() const {
    return const_cast<Badge*>(this)->component().get_str(WY_PROP_TEXT);
  }

  Badge& clear() {
    ui().report(component().as_void(component().invoke(WY_ACTION_CLEAR)), "badge.clear");
    return *this;
  }

 private:
  static client::Style badge_style() {
    client::Style style;
    style.height(20.0f)
        .min_width(20.0f)
        .padding(0.0f, 7.0f)
        .radius(detail::kRadiusPill)
        .background(detail::kSurfaceSunken)
        .border(detail::kBorderWidth, detail::kBorderStrong)
        .cursor(client::Cursor::kArrow)
        .align_self(client::Align::kStart)
        .flex_shrink(0.0f);
    return style;
  }
};

class ProgressBar : public Element {
 public:
  explicit ProgressBar(Element& parent, double progress = 0.0)
      : Element(parent.ui(), parent.handle(), WY_TYPE_PROGRESS_BAR, progress_style()) {
    a11y(client::A11yRole::kProgress, "Progress");
    component().set_f64(WY_PROP_PROGRESS, progress);
  }

  ProgressBar& progress(double value) {
    ui().report(component().set_f64(WY_PROP_PROGRESS, value), "progress.progress");
    return *this;
  }

  double progress() const {
    return const_cast<ProgressBar*>(this)->component().get_f64(WY_PROP_PROGRESS).value_or(0.0);
  }

  ProgressBar& vertical(bool value) {
    component().set_bool(WY_PROP_VERTICAL, value);
    if (value) {
      width(12.0f).height_percent(100.0f);
    } else {
      width_percent(100.0f).height(12.0f);
    }
    return *this;
  }

  bool vertical() const {
    return const_cast<ProgressBar*>(this)->component().get_bool(WY_PROP_VERTICAL).value_or(false);
  }

  ProgressBar& indeterminate(bool value) {
    ui().report(component().set_bool(WY_PROP_INDETERMINATE, value), "progress.indeterminate");
    return *this;
  }

  bool indeterminate() const {
    return const_cast<ProgressBar*>(this)
        ->component()
        .get_bool(WY_PROP_INDETERMINATE)
        .value_or(false);
  }

  // Advances the deterministic indeterminate segment phase. The host calls
  // this from its existing frame loop; core owns the visual state.
  ProgressBar& tick(double seconds) {
    ui().report(component().as_void(component().invoke_f64(WY_ACTION_TICK, seconds * 1000.0)),
                "progress.tick");
    return *this;
  }

 private:
  static client::Style progress_style() {
    client::Style style;
    style.width_percent(100.0f)
        .height(12.0f)
        .radius(detail::kRadiusPill)
        .background(detail::kSurfaceSunken)
        .border(detail::kBorderWidth, detail::kBorder)
        .flex_shrink(0.0f);
    return style;
  }
};

class Spinner : public Element {
 public:
  explicit Spinner(Element& parent, float size = 0.0f)
      : Element(parent.ui(), parent.handle(), WY_TYPE_SPINNER, spinner_style(size)) {
    if (size > 0.0f) {
      component().set_f64(WY_PROP_SIZE, size);
    }
    a11y(client::A11yRole::kProgress, "Spinner");
  }

  Spinner& size(float value) {
    component().set_f64(WY_PROP_SIZE, value);
    width(value).height(value);
    return *this;
  }

  float size() const {
    return static_cast<float>(
        const_cast<Spinner*>(this)->component().get_f64(WY_PROP_SIZE).value_or(0.0));
  }

  Spinner& tick(double seconds) {
    ui().report(component().as_void(component().invoke_f64(WY_ACTION_TICK, seconds * 1000.0)),
                "spinner.tick");
    return *this;
  }

 private:
  static client::Style spinner_style(float size) {
    client::Style style;
    const float resolved = size > 0.0f ? size : 28.0f;
    style.width(resolved).height(resolved).flex_shrink(0.0f);
    return style;
  }
};

class IconButton : public Element {
 public:
  explicit IconButton(Element& parent, std::string_view glyph, float size = 40.0f)
      : Element(parent.ui(), parent.handle(), WY_TYPE_ICON_BUTTON,
                icon_button_style(size, ButtonVariant::kOutline)),
        glyph_(glyph),
        diameter_(size) {
    text_style(detail::label_style(detail::kText));
    component().set_f64(WY_PROP_SIZE, size);
    a11y(client::A11yRole::kButton, glyph_);
    glyph_text_ = std::make_unique<Text>(*this, glyph_, TextRole::kBody);
    client::TextStyle glyph_style = detail::label_style(detail::kText);
    glyph_style.line_height(detail::font_size(TextRole::kBody)).align(client::TextAlign::kCenter);
    glyph_text_->text_style(glyph_style);
    glyph_text_->color(detail::kText).align(client::TextAlign::kCenter);
    // The taller centered box lifts the single-glyph baseline into the optical
    // center for both hinted and unhinted glyph rasterizers.
    glyph_text_->height(detail::font_size(TextRole::kBody) + 3.0f);
    apply_visual();
    track_enabled();
  }

  IconButton& glyph(std::string_view value) {
    glyph_ = value;
    if (glyph_text_) {
      glyph_text_->text(glyph_);
      glyph_text_->display(client::Display::kBlock);
    }
    component().set_handle(WY_PROP_ICON, 0);
    a11y(client::A11yRole::kButton, glyph_);
    return *this;
  }

  const std::string& glyph() const { return glyph_; }

  IconButton& icon(uint64_t texture_handle) {
    const client::Result<void> result = component().set_handle(WY_PROP_ICON, texture_handle);
    if (result.ok() && glyph_text_) {
      // Core paints texture icons natively; hide the client fallback text so
      // it neither double-paints nor consumes layout space.
      glyph_text_->display(texture_handle != 0 ? client::Display::kNone : client::Display::kBlock);
    }
    return *this;
  }

  IconButton& size(float value) {
    diameter_ = value;
    component().set_f64(WY_PROP_SIZE, value);
    return apply_visual();
  }

  IconButton& size(ControlSize value) {
    control_size_ = value;
    diameter_ = detail::control_height(value);
    component().set_f64(WY_PROP_SIZE, diameter_);
    return apply_visual();
  }

  float diameter() const { return diameter_; }
  ControlSize control_size() const { return control_size_; }

  IconButton& variant(ButtonVariant value) {
    variant_ = value;
    return apply_visual();
  }

  ButtonVariant variant() const { return variant_; }

  bool disabled() const { return !is_enabled(); }

  template <typename F>
  client::Result<void> on_activate(F&& callback) {
    client::Result<client::Subscription> subscription =
        component().on_activated(std::forward<F>(callback));
    if (!subscription.ok()) {
      ui().report(subscription.status(), "icon_button.on_activate");
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

  client::Result<void> activate() {
    client::Result<void> result = component().activate();
    ui().report(result, "icon_button.activate");
    return result;
  }

 private:
  IconButton& apply_visual() {
    style(icon_button_style(diameter_, variant_));
    return *this;
  }

  void on_style_changed() override { apply_state_styles(); }

  void apply_state_styles() {
    if (!valid()) {
      return;
    }
    const client::Style base = style();
    client::Style hover = base;
    client::Style pressed = base;
    client::Style focus = base;
    client::Style disabled_style = base;
    switch (variant_) {
      case ButtonVariant::kSolid:
        hover.background(detail::kPrimaryHover).border_color(detail::kPrimaryHover);
        pressed.background(detail::kPrimaryPressed).border_color(detail::kPrimaryPressed);
        break;
      case ButtonVariant::kSoft:
        hover.background(detail::kPrimarySoftHover).border_color(detail::kPrimarySoftHover);
        pressed.background(detail::kPrimarySoft).border_color(detail::kPrimary);
        break;
      case ButtonVariant::kOutline:
        hover.background(detail::kControlFaceHover).border_color(detail::kBorderStrong);
        pressed.background(detail::kControlFacePressed).border_color(detail::kBorderStrong);
        break;
      case ButtonVariant::kGhost:
        hover.background(detail::kSurfaceHover).border_color(client::transparent());
        pressed.background(detail::kPrimarySoft).border_color(client::transparent());
        break;
    }
    focus.border(detail::kFocusWidth, detail::kFocus);
    disabled_style.background(detail::kSurfaceSunken).border_color(detail::kBorder);
    component().set_state_style(WY_STYLE_STATE_HOVER, hover);
    component().set_state_style(WY_STYLE_STATE_PRESSED, pressed);
    component().set_state_style(WY_STYLE_STATE_FOCUS, focus);
    component().set_state_style(WY_STYLE_STATE_DISABLED, disabled_style);
    update_glyph_color(is_enabled());
  }

  void update_glyph_color(bool enabled) {
    if (!glyph_text_) {
      return;
    }
    const client::Color glyph_color =
        variant_ == ButtonVariant::kSolid && enabled ? detail::kOnPrimary : detail::kText;
    glyph_text_->color(glyph_color);
  }

  void track_enabled() {
    client::Result<client::Subscription> subscription = component().subscribe(
        WY_EVENT_CLASS_ALL, WY_EVENT_ENABLED_CHANGED, [this](const client::ComponentEvent& event) {
          update_glyph_color(event.payload.u64 != 0);
        });
    if (!subscription.ok()) {
      ui().report(subscription.status(), "icon_button.on_enabled_changed");
      return;
    }
    subscriptions_.push_back(std::move(subscription).value());
  }

  static client::Style icon_button_style(float size, ButtonVariant variant) {
    client::Style style;
    style.width(size)
        .height(size)
        .radius(size * 0.5f)
        .display(client::Display::kRow)
        .align_items(client::Align::kCenter)
        .justify_content(client::Justify::kCenter)
        .cursor(client::Cursor::kHand)
        .flex_shrink(0.0f)
        .border(detail::kBorderWidth, detail::kBorderStrong);
    switch (variant) {
      case ButtonVariant::kSolid:
        style.background(detail::kPrimary).border_color(detail::kPrimary);
        break;
      case ButtonVariant::kSoft:
        style.background(detail::kPrimarySoft).border_color(detail::kPrimarySoft);
        break;
      case ButtonVariant::kOutline:
        style.background(detail::kControlFace).border_color(detail::kBorderStrong);
        break;
      case ButtonVariant::kGhost:
        style.background(client::transparent()).border_color(client::transparent());
        break;
    }
    return style;
  }

  std::string glyph_;
  float diameter_ = 40.0f;
  ControlSize control_size_ = ControlSize::kMedium;
  ButtonVariant variant_ = ButtonVariant::kOutline;
  std::unique_ptr<Text> glyph_text_;
  std::vector<client::Subscription> subscriptions_;
};

}  // namespace wenyi::ui
