// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Form wrappers over the live native core types:
// Checkbox (4), Radio (5), Toggle (6), Range (7), TextArea (9).
//
// Core exposes checked/radio/value/text properties, toggle/select/increment/
// decrement actions and pointer/key/IME input routing. Wrappers expose the
// programmatic API and typed component subscriptions without adding a second
// input layer.

#include <cstdint>
#include <cstdio>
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

inline client::Style form_row_style(bool checked, bool radio,
                                    ControlSize size = ControlSize::kMedium) {
  (void)checked;
  (void)radio;
  client::Style style;
  // Browser-like form rows: the control carries the state; the row does not
  // paint a selected/checked card around it.
  style.height(detail::control_height(size))
      .width_percent(100.0f)
      .padding(detail::space(1), detail::space(2))
      .gap(detail::space(2))
      .background(client::transparent())
      .border(0.0f, client::transparent())
      .cursor(client::Cursor::kHand)
      .flex_shrink(0.0f);
  return style;
}

inline client::TextStyle form_label_style(ControlSize size) {
  return detail::label_style(detail::kText).size(detail::text_size(size));
}

inline void apply_form_state_styles(Element& element, const client::Style& base) {
  client::Style hover = base;
  client::Style pressed = base;
  client::Style focus = base;
  focus.border(1.0f, detail::kFocus);
  client::Style disabled = base;
  disabled.background(client::transparent()).border_color(client::transparent());
  element.component().set_state_style(WY_STYLE_STATE_HOVER, hover);
  element.component().set_state_style(WY_STYLE_STATE_PRESSED, pressed);
  element.component().set_state_style(WY_STYLE_STATE_FOCUS, focus);
  element.component().set_state_style(WY_STYLE_STATE_DISABLED, disabled);
}

class Checkbox : public Element {
 public:
  explicit Checkbox(Element& parent, std::string_view label, bool checked = false,
                    ControlSize size = ControlSize::kMedium)
      : Element(parent.ui(), parent.handle(), WY_TYPE_CHECKBOX,
                form_row_style(checked, false, size)),
        label_(label),
        checked_(checked),
        size_(size) {
    text_style(form_label_style(size_));
    component().set_str(WY_PROP_LABEL, label_);
    component().set_bool(WY_PROP_CHECKED, checked_);
    a11y(client::A11yRole::kCheckbox, label_);
    refresh_visual();
  }

  Checkbox& label(std::string_view value) {
    label_ = value;
    component().set_str(WY_PROP_LABEL, label_);
    a11y(client::A11yRole::kCheckbox, label_);
    return *this;
  }

  const std::string& label() const { return label_; }

  Checkbox& checked(bool value) {
    checked_ = value;
    ui().report(component().set_bool(WY_PROP_CHECKED, value), "checkbox.checked");
    refresh_visual();
    return *this;
  }

  bool checked() const {
    return const_cast<Checkbox*>(this)->component().get_bool(WY_PROP_CHECKED).value_or(false);
  }

  Checkbox& indeterminate(bool value) {
    ui().report(component().set_bool(WY_PROP_INDETERMINATE, value), "checkbox.indeterminate");
    refresh_visual();
    return *this;
  }

  bool indeterminate() const {
    return const_cast<Checkbox*>(this)->component().get_bool(WY_PROP_INDETERMINATE).value_or(false);
  }

  Checkbox& size(ControlSize value) {
    size_ = value;
    text_style(form_label_style(size_));
    client::Style updated = style();
    updated.height(detail::control_height(size_));
    style(updated);
    return *this;
  }

  ControlSize size() const { return size_; }

  Checkbox& disabled(bool value) {
    enabled(!value);
    return *this;
  }

  bool disabled() const { return !is_enabled(); }

  Checkbox& toggle() {
    ui().report(component().as_void(component().invoke(WY_ACTION_TOGGLE)), "checkbox.toggle");
    checked_ = checked();
    refresh_visual();
    return *this;
  }

  template <typename F>
  client::Result<void> on_change(F&& callback) {
    client::Result<client::Subscription> subscription = component().subscribe(
        WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_VALUE), WY_EVENT_TOGGLED,
        [this, callback = std::forward<F>(callback)](const client::ComponentEvent& event) mutable {
          callback(event.payload.u64 != 0);
          refresh_visual();
        });
    return keep(std::move(subscription));
  }

 private:
  client::Result<void> keep(client::Result<client::Subscription> subscription) {
    if (!subscription.ok()) {
      ui().report(subscription.status(), "checkbox.on_change");
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

  void on_style_changed() override { refresh_visual(); }

  void refresh_visual() {
    if (!valid()) {
      return;
    }
    apply_form_state_styles(*this, style());
  }

  std::string label_;
  bool checked_ = false;
  ControlSize size_ = ControlSize::kMedium;
  std::vector<client::Subscription> subscriptions_;
};

class Radio : public Element {
 public:
  explicit Radio(Element& parent, std::string_view label, bool selected = false, int64_t group = 0,
                 ControlSize size = ControlSize::kMedium)
      : Element(parent.ui(), parent.handle(), WY_TYPE_RADIO, form_row_style(selected, true, size)),
        label_(label),
        selected_(selected),
        group_(group),
        size_(size) {
    text_style(form_label_style(size_));
    component().set_str(WY_PROP_LABEL, label_);
    component().set_i64(WY_PROP_RADIO_GROUP, group_);
    component().set_bool(WY_PROP_CHECKED, selected_);
    a11y(client::A11yRole::kRadio, label_);
    refresh_visual();
  }

  Radio& label(std::string_view value) {
    label_ = value;
    component().set_str(WY_PROP_LABEL, label_);
    a11y(client::A11yRole::kRadio, label_);
    return *this;
  }

  Radio& group(int64_t value) {
    group_ = value;
    component().set_i64(WY_PROP_RADIO_GROUP, group_);
    return *this;
  }

  int64_t group() const { return group_; }

  Radio& size(ControlSize value) {
    size_ = value;
    text_style(form_label_style(size_));
    client::Style updated = style();
    updated.height(detail::control_height(size_));
    style(updated);
    return *this;
  }

  ControlSize size() const { return size_; }

  Radio& disabled(bool value) {
    enabled(!value);
    return *this;
  }

  bool disabled() const { return !is_enabled(); }

  Radio& selected(bool value) {
    selected_ = value;
    component().set_bool(WY_PROP_CHECKED, value);
    refresh_visual();
    return *this;
  }

  bool selected() const {
    return const_cast<Radio*>(this)->component().get_bool(WY_PROP_CHECKED).value_or(false);
  }

  Radio& select() {
    ui().report(component().as_void(component().invoke_i64(WY_ACTION_SELECT, group_)),
                "radio.select");
    selected_ = selected();
    refresh_visual();
    return *this;
  }

  template <typename F>
  client::Result<void> on_select(F&& callback) {
    client::Result<client::Subscription> subscription = component().subscribe(
        WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_SELECTION), WY_EVENT_SELECTION_CHANGED,
        [this, callback = std::forward<F>(callback)](const client::ComponentEvent& event) mutable {
          callback(event.payload.i64);
          selected_ = selected();
          refresh_visual();
        });
    return keep(std::move(subscription));
  }

 private:
  client::Result<void> keep(client::Result<client::Subscription> subscription) {
    if (!subscription.ok()) {
      ui().report(subscription.status(), "radio.on_select");
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

  void on_style_changed() override { refresh_visual(); }

  void refresh_visual() {
    if (!valid()) {
      return;
    }
    apply_form_state_styles(*this, style());
  }

  std::string label_;
  bool selected_ = false;
  int64_t group_ = 0;
  ControlSize size_ = ControlSize::kMedium;
  std::vector<client::Subscription> subscriptions_;
};

class Toggle : public Element {
 public:
  explicit Toggle(Element& parent, std::string_view label, bool enabled = false,
                  ControlSize size = ControlSize::kMedium)
      : Element(parent.ui(), parent.handle(), WY_TYPE_TOGGLE, form_row_style(enabled, false, size)),
        label_(label),
        checked_(enabled),
        size_(size) {
    text_style(form_label_style(size_));
    component().set_str(WY_PROP_LABEL, label_);
    component().set_bool(WY_PROP_CHECKED, checked_);
    a11y(client::A11yRole::kSwitch, label_);
    refresh_visual();
  }

  Toggle& label(std::string_view value) {
    label_ = value;
    component().set_str(WY_PROP_LABEL, label_);
    a11y(client::A11yRole::kSwitch, label_);
    return *this;
  }

  Toggle& checked(bool value) {
    checked_ = value;
    ui().report(component().set_bool(WY_PROP_CHECKED, value), "toggle.checked");
    refresh_visual();
    return *this;
  }

  bool checked() const {
    return const_cast<Toggle*>(this)->component().get_bool(WY_PROP_CHECKED).value_or(false);
  }

  Toggle& size(ControlSize value) {
    size_ = value;
    text_style(form_label_style(size_));
    client::Style updated = style();
    updated.height(detail::control_height(size_));
    style(updated);
    return *this;
  }

  ControlSize size() const { return size_; }

  Toggle& disabled(bool value) {
    enabled(!value);
    return *this;
  }

  bool disabled() const { return !is_enabled(); }

  Toggle& toggle() {
    ui().report(component().as_void(component().invoke(WY_ACTION_TOGGLE)), "toggle.toggle");
    checked_ = checked();
    refresh_visual();
    return *this;
  }

  template <typename F>
  client::Result<void> on_change(F&& callback) {
    client::Result<client::Subscription> subscription = component().subscribe(
        WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_VALUE), WY_EVENT_TOGGLED,
        [this, callback = std::forward<F>(callback)](const client::ComponentEvent& event) mutable {
          callback(event.payload.u64 != 0);
          refresh_visual();
        });
    return keep(std::move(subscription));
  }

 private:
  client::Result<void> keep(client::Result<client::Subscription> subscription) {
    if (!subscription.ok()) {
      ui().report(subscription.status(), "toggle.on_change");
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

  void on_style_changed() override { refresh_visual(); }

  void refresh_visual() {
    if (!valid()) {
      return;
    }
    apply_form_state_styles(*this, style());
  }

  std::string label_;
  bool checked_ = false;
  ControlSize size_ = ControlSize::kMedium;
  std::vector<client::Subscription> subscriptions_;
};

class Range : public Element {
 public:
  explicit Range(Element& parent, double value = 0.0, double minimum = 0.0, double maximum = 1.0,
                 double step = 0.01, ControlSize size = ControlSize::kMedium)
      : Element(parent.ui(), parent.handle(), WY_TYPE_RANGE, range_style(size)), size_(size) {
    component().set_f64(WY_PROP_MIN, minimum);
    component().set_f64(WY_PROP_MAX, maximum);
    component().set_f64(WY_PROP_STEP, step);
    component().set_f64(WY_PROP_VALUE, value);
    a11y(client::A11yRole::kSlider, "Range");
    value_text_ = std::make_unique<Text>(*this, "", TextRole::kCaption);
    value_text_->color(detail::kTextMuted);
    // Optical centering lift for the small caption across fractional scales and
    // hinted/unhinted glyph rasterizers.
    value_text_->height(detail::font_size(TextRole::kCaption) * detail::kLineHeight + 1.0f);
    refresh_value_text();
    client::Result<client::Subscription> changes =
        component().subscribe(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_VALUE), WY_EVENT_VALUE_CHANGED,
                              [this](const client::ComponentEvent&) { refresh_value_text(); });
    if (changes.ok()) {
      subscriptions_.push_back(std::move(changes).value());
    }
    refresh_state_styles();
  }

  Range& value(double value) {
    ui().report(component().set_f64(WY_PROP_VALUE, value), "range.value");
    refresh_value_text();
    return *this;
  }

  double value() const {
    return const_cast<Range*>(this)->component().get_f64(WY_PROP_VALUE).value_or(0.0);
  }

  Range& minimum(double value) {
    component().set_f64(WY_PROP_MIN, value);
    return refresh_value_text();
  }

  Range& maximum(double value) {
    component().set_f64(WY_PROP_MAX, value);
    return refresh_value_text();
  }

  Range& step(double value) {
    component().set_f64(WY_PROP_STEP, value);
    return *this;
  }

  double minimum() const {
    return const_cast<Range*>(this)->component().get_f64(WY_PROP_MIN).value_or(0.0);
  }

  double maximum() const {
    return const_cast<Range*>(this)->component().get_f64(WY_PROP_MAX).value_or(1.0);
  }

  double step() const {
    return const_cast<Range*>(this)->component().get_f64(WY_PROP_STEP).value_or(0.01);
  }

  Range& size(ControlSize value) {
    size_ = value;
    client::Style updated = style();
    updated.height(detail::control_height(size_));
    style(updated);
    return *this;
  }

  ControlSize size() const { return size_; }

  Range& disabled(bool value) {
    enabled(!value);
    return *this;
  }

  bool disabled() const { return !is_enabled(); }

  Range& increment() {
    ui().report(component().as_void(component().invoke(WY_ACTION_INCREMENT)), "range.increment");
    return refresh_value_text();
  }

  Range& decrement() {
    ui().report(component().as_void(component().invoke(WY_ACTION_DECREMENT)), "range.decrement");
    return refresh_value_text();
  }

  template <typename F>
  client::Result<void> on_change(F&& callback) {
    client::Result<client::Subscription> subscription = component().subscribe(
        WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_VALUE), WY_EVENT_VALUE_CHANGED,
        [this, callback = std::forward<F>(callback)](const client::ComponentEvent& event) mutable {
          callback(event.payload.f64);
          refresh_value_text();
        });
    if (!subscription.ok()) {
      ui().report(subscription.status(), "range.on_change");
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

 private:
  void on_style_changed() override { refresh_state_styles(); }

  void refresh_state_styles() {
    if (!valid()) {
      return;
    }
    client::Style focus = style();
    focus.border(1.0f, detail::kFocus);
    component().set_state_style(WY_STYLE_STATE_FOCUS, focus);
  }

  static client::Style range_style(ControlSize size) {
    client::Style style;
    // The native Range paints its own track, filled range and thumb. The host
    // row stays transparent so a default control is not wrapped in a card.
    style.width(220.0f)
        .height(detail::control_height(size))
        .padding(0.0f, detail::space(1))
        .gap(detail::space(2))
        .background(client::transparent())
        .border(0.0f, client::transparent())
        .cursor(client::Cursor::kHand);
    return style;
  }

  Range& refresh_value_text() {
    if (value_text_) {
      char buffer[48] = {};
      std::snprintf(buffer, sizeof(buffer), "Range %.2f", value());
      value_text_->text(buffer);
    }
    return *this;
  }

  std::unique_ptr<Text> value_text_;
  ControlSize size_ = ControlSize::kMedium;
  std::vector<client::Subscription> subscriptions_;
};

class TextArea : public Element {
 public:
  explicit TextArea(Element& parent, std::string_view placeholder,
                    ControlSize size = ControlSize::kMedium)
      : Element(parent.ui(), parent.handle(), WY_TYPE_TEXT_AREA, text_area_style(size)),
        placeholder_(placeholder),
        size_(size) {
    apply_visual();
    component().set_str(WY_PROP_PLACEHOLDER, placeholder_);
    a11y(client::A11yRole::kTextInput, placeholder_);
    client::Result<client::Subscription> keys =
        component().on_key([this](const client::KeyInputEvent& event) {
          return detail::handle_editor_key(*this, event);
        });
    if (keys.ok()) {
      subscriptions_.push_back(std::move(keys).value());
    } else {
      ui().report(keys.status(), "text_area.on_key");
    }
  }

  TextArea& placeholder(std::string_view value) {
    placeholder_ = value;
    component().set_str(WY_PROP_PLACEHOLDER, value);
    a11y(client::A11yRole::kTextInput, placeholder_);
    return *this;
  }

  TextArea& value(std::string_view text) {
    component().set_str(WY_PROP_TEXT, text);
    return *this;
  }

  client::Result<std::string> value() const {
    return const_cast<TextArea*>(this)->component().get_str(WY_PROP_TEXT);
  }

  TextArea& read_only(bool value) {
    ui().report(component().set_bool(WY_PROP_READ_ONLY, value), "text_area.read_only");
    return *this;
  }

  TextArea& max_length(int64_t value) {
    component().set_i64(WY_PROP_MAX_LENGTH, value);
    return *this;
  }

  int64_t max_length() const {
    return const_cast<TextArea*>(this)->component().get_i64(WY_PROP_MAX_LENGTH).value_or(-1);
  }

  bool read_only() const {
    return const_cast<TextArea*>(this)->component().get_bool(WY_PROP_READ_ONLY).value_or(false);
  }

  TextArea& secure(bool value) {
    ui().report(component().set_bool(WY_PROP_SECURE, value), "text_area.secure");
    return *this;
  }

  bool secure() const {
    return const_cast<TextArea*>(this)->component().get_bool(WY_PROP_SECURE).value_or(false);
  }

  TextArea& size(ControlSize value) {
    size_ = value;
    client::Style updated = style();
    updated.height(text_area_height(size_));
    style(updated);
    text_style(detail::input_text_style(size_).wrap(true));
    component().set_str(WY_PROP_PLACEHOLDER, placeholder_);
    return *this;
  }

  ControlSize size() const { return size_; }

  TextArea& disabled(bool value) {
    enabled(!value);
    return *this;
  }

  bool disabled() const { return !is_enabled(); }

  TextArea& undo() { return action(WY_ACTION_UNDO, "text_area.undo", true); }
  TextArea& redo() { return action(WY_ACTION_REDO, "text_area.redo", true); }
  TextArea& copy() { return action(WY_ACTION_COPY, "text_area.copy"); }
  TextArea& cut() { return action(WY_ACTION_CUT, "text_area.cut"); }
  TextArea& paste() { return action(WY_ACTION_PASTE, "text_area.paste"); }
  TextArea& clear() { return action(WY_ACTION_CLEAR, "text_area.clear"); }

  int64_t caret() const {
    return const_cast<TextArea*>(this)->component().get_i64(WY_PROP_CARET).value_or(0);
  }

  int64_t selection_start() const {
    return const_cast<TextArea*>(this)->component().get_i64(WY_PROP_SELECTION_START).value_or(0);
  }

  int64_t selection_end() const {
    return const_cast<TextArea*>(this)->component().get_i64(WY_PROP_SELECTION_END).value_or(0);
  }

  template <typename F>
  client::Result<void> on_text_input(F&& callback) {
    client::Result<client::Subscription> subscription =
        component().on_text_input(std::forward<F>(callback));
    if (!subscription.ok()) {
      ui().report(subscription.status(), "text_area.on_text_input");
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

 private:
  TextArea& action(uint32_t action_id, const char* operation, bool ignore_not_found = false) {
    const client::Result<wy_value> result = component().invoke(action_id);
    if (!result.ok() && (!ignore_not_found || !result.status().is(WY_ERR_NOT_FOUND))) {
      ui().report(result.status(), operation);
    }
    return *this;
  }

  void apply_visual() {
    style(text_area_style(size_));
    text_style(detail::input_text_style(size_).wrap(true));
    // Re-apply the placeholder so an empty field keeps its gray placeholder
    // color after a text-style update.
    component().set_str(WY_PROP_PLACEHOLDER, placeholder_);
  }

  void on_style_changed() override { refresh_state_styles(); }

  void refresh_state_styles() {
    if (!valid()) {
      return;
    }
    const client::Style base = style();
    component().set_state_style(WY_STYLE_STATE_FOCUS, detail::input_focus_style(base));
    component().set_state_style(WY_STYLE_STATE_DISABLED, detail::input_disabled_style(base));
  }

  static float text_area_height(ControlSize size) { return detail::control_height(size) * 2.75f; }

  static client::Style text_area_style(ControlSize size) {
    client::Style style;
    style.width_percent(100.0f)
        .height(text_area_height(size))
        .padding(detail::space(2))
        .radius(detail::kRadiusMedium)
        .background(detail::kSurface)
        .border(detail::kBorderWidth, detail::kBorderStrong);
    return style;
  }

  std::string placeholder_;
  ControlSize size_ = ControlSize::kMedium;
  std::vector<client::Subscription> subscriptions_;
};

}  // namespace wenyi::ui
