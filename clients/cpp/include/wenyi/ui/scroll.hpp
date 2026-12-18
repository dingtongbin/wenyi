// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Scroll wrappers over native ScrollArea (10) and Scrollbar (11).
//
// Scrollbar has a real intrinsic thumb and exposes vertical/horizontal
// orientation. ScrollArea exposes offset/max_offset, extents, orientation and
// the public scroll actions; the core applies the active-axis offset to the
// content subtree after layout. ScrollView remains available for compositions
// that need an explicit clipping + transform layer.

#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include "wenyi/client/client.hpp"
#include "wenyi/ui/element.hpp"
#include "wenyi/ui/visual.hpp"

namespace wenyi::ui {

class ScrollBar : public Element {
 public:
  explicit ScrollBar(Element& parent, bool vertical = true, double value = 0.0,
                     double minimum = 0.0, double maximum = 1.0, float thickness = 0.0f)
      : Element(parent.ui(), parent.handle(), WY_TYPE_SCROLLBAR,
                scrollbar_style(vertical, thickness)) {
    component().set_bool(WY_PROP_VERTICAL, vertical);
    component().set_f64(WY_PROP_MIN, minimum);
    component().set_f64(WY_PROP_MAX, maximum);
    component().set_f64(WY_PROP_VALUE, value);
    if (thickness > 0.0f) {
      component().set_f64(WY_PROP_THICKNESS, thickness);
    }
    a11y(client::A11yRole::kSlider, "Scrollbar");
  }

  ScrollBar& value(double current) {
    ui().report(component().set_f64(WY_PROP_VALUE, current), "scrollbar.value");
    return *this;
  }

  double value() const {
    return const_cast<ScrollBar*>(this)->component().get_f64(WY_PROP_VALUE).value_or(0.0);
  }

  ScrollBar& minimum(double minimum) {
    component().set_f64(WY_PROP_MIN, minimum);
    return *this;
  }

  double minimum() const {
    return const_cast<ScrollBar*>(this)->component().get_f64(WY_PROP_MIN).value_or(0.0);
  }

  ScrollBar& maximum(double maximum) {
    component().set_f64(WY_PROP_MAX, maximum);
    return *this;
  }

  double maximum() const {
    return const_cast<ScrollBar*>(this)->component().get_f64(WY_PROP_MAX).value_or(1.0);
  }

  ScrollBar& thickness(float value) {
    const client::Result<void> result = component().set_f64(WY_PROP_THICKNESS, value);
    ui().report(result, "scrollbar.thickness");
    if (result.ok()) {
      const double resolved = component().get_f64(WY_PROP_THICKNESS).value_or(value);
      client::Style updated = style();
      apply_dimensions(updated, vertical(), static_cast<float>(resolved));
      style(updated);
    }
    return *this;
  }

  ScrollBar& vertical(bool value) {
    const client::Result<void> result = component().set_bool(WY_PROP_VERTICAL, value);
    ui().report(result, "scrollbar.vertical");
    if (result.ok()) {
      const double thickness_value =
          component().get_f64(WY_PROP_THICKNESS).value_or(detail::kScrollbarThickness);
      client::Style updated = style();
      apply_dimensions(updated, value, static_cast<float>(thickness_value));
      style(updated);
    }
    return *this;
  }

  bool vertical() const {
    return const_cast<ScrollBar*>(this)->component().get_bool(WY_PROP_VERTICAL).value_or(true);
  }

  bool dragging() const {
    return const_cast<ScrollBar*>(this)->component().get_bool(WY_PROP_DRAGGING).value_or(false);
  }

  ScrollBar& increment() {
    ui().report(component().as_void(component().invoke(WY_ACTION_INCREMENT)),
                "scrollbar.increment");
    return *this;
  }

  ScrollBar& decrement() {
    ui().report(component().as_void(component().invoke(WY_ACTION_DECREMENT)),
                "scrollbar.decrement");
    return *this;
  }

  template <typename F>
  client::Result<void> on_change(F&& callback) {
    client::Result<client::Subscription> subscription = component().subscribe(
        WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_VALUE), WY_EVENT_VALUE_CHANGED,
        [callback = std::forward<F>(callback)](const client::ComponentEvent& event) mutable {
          callback(event.payload.f64);
        });
    if (!subscription.ok()) {
      ui().report(subscription.status(), "scrollbar.on_change");
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

 private:
  static void apply_dimensions(client::Style& style, bool vertical, float thickness) {
    if (vertical) {
      style.width(thickness).height_percent(100.0f);
    } else {
      style.width_percent(100.0f).height(thickness);
    }
  }

  static client::Style scrollbar_style(bool vertical, float thickness) {
    client::Style style;
    const float resolved = thickness > 0.0f ? thickness : detail::kScrollbarThickness;
    apply_dimensions(style, vertical, resolved);
    style.background(client::transparent());
    style.radius(detail::kScrollbarThumbRadius);
    return style;
  }

  std::vector<client::Subscription> subscriptions_;
};

class ScrollArea : public Element {
 public:
  explicit ScrollArea(Element& parent, float height = 180.0f)
      : Element(parent.ui(), parent.handle(), WY_TYPE_SCROLL_AREA, scrollarea_style(height)) {
    a11y(client::A11yRole::kGeneric, "Scroll area");
  }

  ScrollArea& vertical(bool value) {
    ui().report(component().set_bool(WY_PROP_VERTICAL, value), "scroll_area.vertical");
    return *this;
  }

  bool vertical() const {
    return const_cast<ScrollArea*>(this)->component().get_bool(WY_PROP_VERTICAL).value_or(true);
  }

  ScrollArea& offset(double value) {
    ui().report(component().set_f64(WY_PROP_OFFSET, value), "scroll_area.offset");
    return *this;
  }

  double offset() const {
    return const_cast<ScrollArea*>(this)->component().get_f64(WY_PROP_OFFSET).value_or(0.0);
  }

  double viewport_extent() const {
    return const_cast<ScrollArea*>(this)
        ->component()
        .get_f64(WY_PROP_VIEWPORT_EXTENT)
        .value_or(0.0);
  }

  double content_extent() const {
    return const_cast<ScrollArea*>(this)->component().get_f64(WY_PROP_CONTENT_EXTENT).value_or(0.0);
  }

  ScrollArea& max_offset(double value) {
    component().set_f64(WY_PROP_MAX_OFFSET, value);
    return *this;
  }

  double max_offset() const {
    return const_cast<ScrollArea*>(this)->component().get_f64(WY_PROP_MAX_OFFSET).value_or(0.0);
  }

  ScrollArea& scroll_to(double value) {
    ui().report(component().as_void(component().invoke_f64(WY_ACTION_SCROLL_TO, value)),
                "scroll_area.scroll_to");
    return *this;
  }

  ScrollArea& scroll_by(double delta) {
    ui().report(component().as_void(component().invoke_f64(WY_ACTION_SCROLL_BY, delta)),
                "scroll_area.scroll_by");
    return *this;
  }

  ScrollArea& ensure_visible(Element& child) {
    ui().report(
        component().as_void(component().invoke_handle(WY_ACTION_ENSURE_VISIBLE, child.handle())),
        "scroll_area.ensure_visible");
    return *this;
  }

  template <typename F>
  client::Result<void> on_scroll(F&& callback) {
    client::Result<client::Subscription> subscription = component().subscribe(
        WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_SCROLL), WY_EVENT_SCROLLED,
        [callback = std::forward<F>(callback)](const client::ComponentEvent& event) mutable {
          callback(event.payload.f64);
        });
    if (!subscription.ok()) {
      ui().report(subscription.status(), "scroll_area.on_scroll");
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

 private:
  static client::Style scrollarea_style(float height) {
    client::Style style;
    style.width_percent(100.0f)
        .height(height)
        .overflow(client::Overflow::kHidden)
        .background(detail::kSurface)
        .border(detail::kBorderWidth, detail::kBorder)
        .radius(detail::kRadiusMedium)
        .flex_shrink(0.0f);
    return style;
  }

  std::vector<client::Subscription> subscriptions_;
};

}  // namespace wenyi::ui
