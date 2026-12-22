// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Layout/composition primitives backed by live native core types:
// Divider (17), Spacer (18), FocusScope (22). Container/Row/Column live in
// controls.hpp and use native types 25/23/24.

#include <cstdint>
#include <string_view>

#include "wenyi/client/client.hpp"
#include "wenyi/ui/element.hpp"
#include "wenyi/ui/visual.hpp"

namespace wenyi::ui {

class Divider : public Element {
 public:
  explicit Divider(Element& parent, bool vertical = false, float thickness = 0.0f,
                   client::Color color = {})
      : Element(parent.ui(), parent.handle(), WY_TYPE_DIVIDER, divider_style()) {
    const float resolved = thickness > 0.0f ? thickness : detail::kBorderWidth;
    component().set_f64(WY_PROP_THICKNESS, resolved);
    component().set_bool(WY_PROP_VERTICAL, vertical);
    const client::Color resolved_color = color.a == 0 ? detail::kBorder : color;
    component().set_color(WY_PROP_COLOR, resolved_color);
    background(resolved_color);
    if (vertical) {
      width(resolved).height_percent(100.0f);
    } else {
      width_percent(100.0f).height(resolved);
    }
  }

  Divider& vertical(bool value) {
    component().set_bool(WY_PROP_VERTICAL, value);
    const float thickness =
        static_cast<float>(component().get_f64(WY_PROP_THICKNESS).value_or(1.0));
    if (value) {
      width(thickness).height_percent(100.0f);
    } else {
      width_percent(100.0f).height(thickness);
    }
    return *this;
  }

  Divider& thickness(float value) {
    component().set_f64(WY_PROP_THICKNESS, value);
    const bool is_vertical = component().get_bool(WY_PROP_VERTICAL).value_or(false);
    if (is_vertical) {
      width(value).height_percent(100.0f);
    } else {
      width_percent(100.0f).height(value);
    }
    return *this;
  }

  Divider& color(client::Color value) {
    component().set_color(WY_PROP_COLOR, value);
    background(value);
    return *this;
  }

  bool vertical() const {
    return const_cast<Divider*>(this)->component().get_bool(WY_PROP_VERTICAL).value_or(false);
  }

  float thickness() const {
    return static_cast<float>(
        const_cast<Divider*>(this)->component().get_f64(WY_PROP_THICKNESS).value_or(0.0));
  }

  client::Result<client::Color> color() const {
    const client::Result<wy_value> value =
        const_cast<Divider*>(this)->component().get(WY_PROP_COLOR);
    if (!value.ok()) {
      return client::Result<client::Color>(value.status(), value.error());
    }
    return client::Result<client::Color>(client::Color::from_wy(value.value().color));
  }

 private:
  static client::Style divider_style() {
    client::Style style;
    style.flex_shrink(0.0f).background(detail::kBorder);
    return style;
  }
};

class Spacer : public Element {
 public:
  explicit Spacer(Element& parent, float size = 0.0f, bool vertical = false)
      : Element(parent.ui(), parent.handle(), WY_TYPE_SPACER, client::Style{}) {
    const float resolved = size > 0.0f ? size : detail::space(2);
    component().set_f64(WY_PROP_SIZE, resolved);
    component().set_bool(WY_PROP_VERTICAL, vertical);
    if (vertical) {
      height(resolved).width_percent(100.0f);
    } else {
      width(resolved).height_percent(100.0f);
    }
  }

  Spacer& size(float value) {
    component().set_f64(WY_PROP_SIZE, value);
    return vertical(component().get_bool(WY_PROP_VERTICAL).value_or(false));
  }

  Spacer& vertical(bool value) {
    component().set_bool(WY_PROP_VERTICAL, value);
    const float size = static_cast<float>(component().get_f64(WY_PROP_SIZE).value_or(8.0));
    if (value) {
      height(size).width_percent(100.0f);
    } else {
      width(size).height_percent(100.0f);
    }
    return *this;
  }

  float size() const {
    return static_cast<float>(
        const_cast<Spacer*>(this)->component().get_f64(WY_PROP_SIZE).value_or(0.0));
  }

  bool vertical() const {
    return const_cast<Spacer*>(this)->component().get_bool(WY_PROP_VERTICAL).value_or(false);
  }
};

class FocusScope : public Element {
 public:
  explicit FocusScope(Element& parent, const client::Style& style = {})
      : Element(parent.ui(), parent.handle(), WY_TYPE_FOCUS_SCOPE, style) {}

  FocusScope& focus_first() { return action(WY_ACTION_FOCUS_FIRST); }
  FocusScope& focus_last() { return action(WY_ACTION_FOCUS_LAST); }
  FocusScope& focus_next() { return action(WY_ACTION_FOCUS_NEXT); }
  FocusScope& focus_prev() { return action(WY_ACTION_FOCUS_PREV); }
  FocusScope& clear_focusables() { return action(WY_ACTION_CLEAR_FOCUSABLES); }

  FocusScope& add_focusable(Element& element) {
    ui().report(
        component().as_void(component().invoke_handle(WY_ACTION_ADD_FOCUSABLE, element.handle())),
        "focus_scope.add_focusable");
    return *this;
  }

  FocusScope& remove_focusable(Element& element) {
    ui().report(component().as_void(
                    component().invoke_handle(WY_ACTION_REMOVE_FOCUSABLE, element.handle())),
                "focus_scope.remove_focusable");
    return *this;
  }

  FocusScope& activate() { return action(WY_ACTION_ACTIVATE_SCOPE); }
  FocusScope& deactivate() { return action(WY_ACTION_DEACTIVATE_SCOPE); }

  FocusScope& composite_orientation(int32_t value) {
    ui().report(component().set_i64(WY_PROP_COMPOSITE_ORIENTATION, value),
                "focus_scope.composite_orientation");
    return *this;
  }

  FocusScope& composite_loop(bool value) {
    ui().report(component().set_bool(WY_PROP_COMPOSITE_LOOP, value), "focus_scope.composite_loop");
    return *this;
  }

  FocusScope& composite_selection_mode(int32_t value) {
    ui().report(component().set_i64(WY_PROP_COMPOSITE_SELECTION_MODE, value),
                "focus_scope.composite_selection_mode");
    return *this;
  }

  FocusScope& composite_follow_focus(bool value) {
    ui().report(component().set_bool(WY_PROP_COMPOSITE_FOLLOW_FOCUS, value),
                "focus_scope.composite_follow_focus");
    return *this;
  }

  FocusScope& composite_follow_selection(bool value) {
    ui().report(component().set_bool(WY_PROP_COMPOSITE_FOLLOW_SELECTION, value),
                "focus_scope.composite_follow_selection");
    return *this;
  }

  FocusScope& composite_rtl(bool value) {
    ui().report(component().set_bool(WY_PROP_COMPOSITE_RTL, value), "focus_scope.composite_rtl");
    return *this;
  }

  FocusScope& composite_typeahead(bool value) {
    ui().report(component().set_bool(WY_PROP_COMPOSITE_TYPEAHEAD, value),
                "focus_scope.composite_typeahead");
    return *this;
  }

  FocusScope& composite_page_stride(int64_t value) {
    ui().report(component().set_i64(WY_PROP_COMPOSITE_PAGE_STRIDE, value),
                "focus_scope.composite_page_stride");
    return *this;
  }

  FocusScope& composite_active_index(int64_t value) {
    ui().report(component().set_i64(WY_PROP_COMPOSITE_ACTIVE_INDEX, value),
                "focus_scope.composite_active_index");
    return *this;
  }

  FocusScope& composite_set_active(int64_t index, bool focus = true) {
    ui().report(component().composite_set_active(index, focus), "focus_scope.composite_set_active");
    return *this;
  }

  FocusScope& composite_home() {
    ui().report(component().composite_home(), "focus_scope.composite_home");
    return *this;
  }

  FocusScope& composite_end() {
    ui().report(component().composite_end(), "focus_scope.composite_end");
    return *this;
  }

  FocusScope& composite_page_up() {
    ui().report(component().composite_page_up(), "focus_scope.composite_page_up");
    return *this;
  }

  FocusScope& composite_page_down() {
    ui().report(component().composite_page_down(), "focus_scope.composite_page_down");
    return *this;
  }

  FocusScope& composite_typeahead(std::string_view text) {
    ui().report(component().composite_typeahead(text), "focus_scope.composite_typeahead");
    return *this;
  }

  FocusScope& composite_select(int64_t index, int64_t mode = 0) {
    ui().report(component().composite_select(index, mode), "focus_scope.composite_select");
    return *this;
  }

  FocusScope& composite_select_all() {
    ui().report(component().composite_select_all(), "focus_scope.composite_select_all");
    return *this;
  }

  FocusScope& composite_clear_selection() {
    ui().report(component().composite_clear_selection(), "focus_scope.composite_clear_selection");
    return *this;
  }

  client::Result<wy_composite_state> composite_state() { return component().composite_state(); }

  client::Result<wy_composite_item> composite_item(int64_t index) {
    return component().composite_item(index);
  }

  FocusScope& trap_focus(bool value) {
    ui().report(component().set_bool(WY_PROP_FOCUS_TRAP, value), "focus_scope.trap");
    return *this;
  }

  FocusScope& active(bool value) {
    ui().report(component().set_bool(WY_PROP_ACTIVE, value), "focus_scope.active");
    return *this;
  }

  FocusScope& return_focus(Element& element) {
    ui().report(component().set_handle(WY_PROP_RETURN_FOCUS, element.handle()),
                "focus_scope.return_focus");
    return *this;
  }

  FocusScope& focus_scope(Element& element) {
    ui().report(component().set_handle(WY_PROP_FOCUS_SCOPE, element.handle()), "focus_scope.scope");
    return *this;
  }

  int64_t focusable_count() { return component().get_i64(WY_PROP_FOCUSABLE_COUNT).value_or(0); }

  int64_t focus_index() { return component().get_i64(WY_PROP_FOCUS_INDEX).value_or(-1); }

  bool trap_focus() const {
    return const_cast<FocusScope*>(this)->component().get_bool(WY_PROP_FOCUS_TRAP).value_or(false);
  }

  bool active() const {
    return const_cast<FocusScope*>(this)->component().get_bool(WY_PROP_ACTIVE).value_or(false);
  }

 private:
  FocusScope& action(uint32_t action_id) {
    ui().report(component().as_void(component().invoke(action_id)), "focus_scope.action");
    return *this;
  }
};

}  // namespace wenyi::ui
