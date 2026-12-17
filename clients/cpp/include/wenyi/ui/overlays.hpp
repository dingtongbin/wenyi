// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Overlay wrappers over native Tooltip (19), Modal (20), Notification (21).
//
// Core owns open/close state, intrinsic placement/z-index, internal text,
// tooltip hover delay and modal Escape/backdrop dismissal. Wrappers expose the
// properties/actions and typed event subscriptions without adding an input
// layer or faking overlay behavior. Modal composes one plain child Button that
// invokes the public dismiss action through the modal component contract.

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "wenyi/client/client.hpp"
#include "wenyi/ui/controls.hpp"
#include "wenyi/ui/element.hpp"
#include "wenyi/ui/visual.hpp"

namespace wenyi::ui {

class Tooltip : public Element {
 public:
  explicit Tooltip(Element& parent, std::string_view text)
      : Element(parent.ui(), parent.handle(), WY_TYPE_TOOLTIP, tooltip_style()) {
    text_style(detail::label_style(detail::kText));
    component().set_str(WY_PROP_TEXT, text);
    a11y(client::A11yRole::kTooltip, text);
  }

  Tooltip& text(std::string_view value) {
    component().set_str(WY_PROP_TEXT, value);
    a11y(client::A11yRole::kTooltip, value);
    return *this;
  }

  Tooltip& anchor(Element& element) {
    ui().report(component().set_handle(WY_PROP_ANCHOR, element.handle()), "tooltip.anchor");
    return *this;
  }

  Tooltip& delay_ms(int64_t value) {
    component().set_i64(WY_PROP_DELAY_MS, value);
    return *this;
  }

  bool open() const {
    return const_cast<Tooltip*>(this)->component().get_bool(WY_PROP_OPEN).value_or(false);
  }

  Tooltip& show() {
    ui().report(component().as_void(component().invoke(WY_ACTION_SHOW)), "tooltip.show");
    return *this;
  }

  Tooltip& hide() {
    ui().report(component().as_void(component().invoke(WY_ACTION_HIDE)), "tooltip.hide");
    return *this;
  }

  Tooltip& dismiss() {
    ui().report(component().as_void(component().invoke(WY_ACTION_DISMISS)), "tooltip.dismiss");
    return *this;
  }

  // Host-driven delay timer; the component owns no timer/event loop.
  Tooltip& tick(double seconds) {
    ui().report(component().as_void(component().invoke_f64(WY_ACTION_TICK, seconds * 1000.0)),
                "tooltip.tick");
    return *this;
  }

  template <typename F>
  client::Result<void> on_shown(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_LIFECYCLE, WY_EVENT_SHOWN, std::forward<F>(callback),
                           "tooltip.on_shown");
  }

  template <typename F>
  client::Result<void> on_hidden(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_LIFECYCLE, WY_EVENT_HIDDEN, std::forward<F>(callback),
                           "tooltip.on_hidden");
  }

 private:
  template <typename F>
  client::Result<void> subscribe_event(uint32_t event_class, uint32_t event_id, F&& callback,
                                       const char* operation) {
    client::Result<client::Subscription> subscription = component().subscribe(
        WY_EVENT_CLASS_MASK(event_class), event_id, std::forward<F>(callback));
    if (!subscription.ok()) {
      ui().report(subscription.status(), operation);
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

  static client::Style tooltip_style() {
    client::Style style;
    style.max_width(280.0f)
        .padding(8.0f, 10.0f)
        .background(detail::kSurfaceRaised)
        .border(detail::kBorderWidth, detail::kBorder)
        .radius(detail::kRadiusSmall)
        .shadow(client::Color(0, 0, 0, 90), 0.0f, 4.0f, 14.0f);
    return style;
  }

  std::vector<client::Subscription> subscriptions_;
};

class Modal : public Element {
 public:
  explicit Modal(Element& parent, std::string_view title, std::string_view message)
      : Element(parent.ui(), parent.handle(), WY_TYPE_MODAL, modal_style()) {
    text_style(detail::label_style(detail::kText));
    component().set_str(WY_PROP_TITLE, title);
    component().set_str(WY_PROP_MESSAGE, message);
    a11y(client::A11yRole::kDialog, title);

    // The compact close control stays inside the modal content box so its ink
    // respects the modal padding and cannot cross the title/message split.
    // It dispatches the native dismiss action through the parent contract.
    close_button_ =
        std::make_unique<Button>(*this, "\xC3\x97", ButtonVariant::kOutline, ControlSize::kSmall);
    close_button_->a11y(client::A11yRole::kButton, "Close");
    close_button_->tooltip("Close");
    client::Style close_style = close_button_->style();
    close_style.absolute()
        .right(0.0f)
        .top(0.0f)
        .width(20.0f)
        .height(20.0f)
        .min_width(20.0f)
        .padding(0.0f);
    close_button_->style(close_style);
    const wy_component modal_handle = component().handle();
    UiContext* ui_context = &ui();
    (void)close_button_->on_activate([modal_handle, ui_context](const client::ComponentEvent&) {
      client::Component modal = client::Component::view(ui_context->context(), modal_handle);
      ui_context->report(modal.as_void(modal.invoke(WY_ACTION_DISMISS)), "modal.close");
    });
  }

  Modal& title(std::string_view value) {
    component().set_str(WY_PROP_TITLE, value);
    a11y(client::A11yRole::kDialog, value);
    return *this;
  }

  Modal& message(std::string_view value) {
    component().set_str(WY_PROP_MESSAGE, value);
    return *this;
  }

  Modal& open(bool value) {
    ui().report(component().set_bool(WY_PROP_OPEN, value), "modal.open");
    return *this;
  }

  bool open() const {
    return const_cast<Modal*>(this)->component().get_bool(WY_PROP_OPEN).value_or(false);
  }

  Modal& modal(bool value) {
    component().set_bool(WY_PROP_MODAL, value);
    return *this;
  }

  Modal& close_on_escape(bool value) {
    component().set_bool(WY_PROP_CLOSE_ON_ESCAPE, value);
    return *this;
  }

  Modal& close_on_backdrop(bool value) {
    component().set_bool(WY_PROP_CLOSE_ON_BACKDROP, value);
    return *this;
  }

  Modal& focus_trap(bool value) {
    component().set_bool(WY_PROP_FOCUS_TRAP, value);
    return *this;
  }

  Modal& return_focus(Element& element) {
    component().set_handle(WY_PROP_RETURN_FOCUS, element.handle());
    return *this;
  }

  Modal& confirm_label(std::string_view value) {
    component().set_str(WY_PROP_CONFIRM_LABEL, value);
    return *this;
  }

  Modal& cancel_label(std::string_view value) {
    component().set_str(WY_PROP_CANCEL_LABEL, value);
    return *this;
  }

  Modal& confirm() {
    ui().report(component().as_void(component().invoke(WY_ACTION_CONFIRM)), "modal.confirm");
    return *this;
  }

  Modal& cancel() {
    ui().report(component().as_void(component().invoke(WY_ACTION_CANCEL)), "modal.cancel");
    return *this;
  }

  Modal& dismiss() {
    ui().report(component().as_void(component().invoke(WY_ACTION_DISMISS)), "modal.dismiss");
    return *this;
  }

  template <typename F>
  client::Result<void> on_confirmed(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_ACTIVATION, WY_EVENT_CONFIRMED, std::forward<F>(callback),
                           "modal.on_confirmed");
  }

  template <typename F>
  client::Result<void> on_canceled(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_ACTIVATION, WY_EVENT_CANCELED, std::forward<F>(callback),
                           "modal.on_canceled");
  }

  template <typename F>
  client::Result<void> on_dismissed(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_LIFECYCLE, WY_EVENT_DISMISSED, std::forward<F>(callback),
                           "modal.on_dismissed");
  }

  template <typename F>
  client::Result<void> on_opened(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_LIFECYCLE, WY_EVENT_OPENED, std::forward<F>(callback),
                           "modal.on_opened");
  }

  template <typename F>
  client::Result<void> on_closed(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_LIFECYCLE, WY_EVENT_CLOSED, std::forward<F>(callback),
                           "modal.on_closed");
  }

  template <typename F>
  client::Result<void> on_shown(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_LIFECYCLE, WY_EVENT_SHOWN, std::forward<F>(callback),
                           "modal.on_shown");
  }

  template <typename F>
  client::Result<void> on_hidden(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_LIFECYCLE, WY_EVENT_HIDDEN, std::forward<F>(callback),
                           "modal.on_hidden");
  }

 private:
  template <typename F>
  client::Result<void> subscribe_event(uint32_t event_class, uint32_t event_id, F&& callback,
                                       const char* operation) {
    client::Result<client::Subscription> subscription = component().subscribe(
        WY_EVENT_CLASS_MASK(event_class), event_id, std::forward<F>(callback));
    if (!subscription.ok()) {
      ui().report(subscription.status(), operation);
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

  static client::Style modal_style() {
    client::Style style;
    style.width(420.0f)
        .padding(detail::space(4))
        .gap(detail::space(2))
        .background(detail::kSurfaceRaised)
        .border(detail::kBorderWidth, detail::kBorder)
        .radius(detail::kRadiusXLarge)
        .shadow(client::Color(0, 0, 0, 120), 0.0f, 20.0f, 48.0f);
    return style;
  }

  std::unique_ptr<Button> close_button_;
  std::vector<client::Subscription> subscriptions_;
};

class Notification : public Element {
 public:
  explicit Notification(Element& parent, std::string_view message)
      : Element(parent.ui(), parent.handle(), WY_TYPE_NOTIFICATION, notification_style()) {
    text_style(detail::label_style(detail::kText));
    component().set_str(WY_PROP_MESSAGE, message);
    a11y(client::A11yRole::kStatus, message);
  }

  Notification& message(std::string_view value) {
    component().set_str(WY_PROP_MESSAGE, value);
    a11y(client::A11yRole::kStatus, value);
    return *this;
  }

  Notification& duration_ms(int64_t value) {
    component().set_i64(WY_PROP_DURATION_MS, value);
    return *this;
  }

  Notification& delay_ms(int64_t value) {
    component().set_i64(WY_PROP_DELAY_MS, value);
    return *this;
  }

  Notification& queue_max(int64_t value) {
    component().set_i64(WY_PROP_QUEUE_MAX, value);
    return *this;
  }

  bool open() const {
    return const_cast<Notification*>(this)->component().get_bool(WY_PROP_OPEN).value_or(false);
  }

  Notification& show() {
    ui().report(component().as_void(component().invoke(WY_ACTION_SHOW)), "notification.show");
    return *this;
  }

  Notification& hide() {
    ui().report(component().as_void(component().invoke(WY_ACTION_HIDE)), "notification.hide");
    return *this;
  }

  Notification& dismiss() {
    ui().report(component().as_void(component().invoke(WY_ACTION_DISMISS)), "notification.dismiss");
    return *this;
  }

  int64_t remaining_ms() const {
    return const_cast<Notification*>(this)->component().get_i64(WY_PROP_REMAINING_MS).value_or(0);
  }

  int64_t queue_count() const {
    return const_cast<Notification*>(this)->component().get_i64(WY_PROP_QUEUE_COUNT).value_or(0);
  }

  Notification& tick(double seconds) {
    ui().report(component().as_void(component().invoke_f64(WY_ACTION_TICK, seconds * 1000.0)),
                "notification.tick");
    return *this;
  }

  template <typename F>
  client::Result<void> on_shown(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_LIFECYCLE, WY_EVENT_SHOWN, std::forward<F>(callback),
                           "notification.on_shown");
  }

  template <typename F>
  client::Result<void> on_hidden(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_LIFECYCLE, WY_EVENT_HIDDEN, std::forward<F>(callback),
                           "notification.on_hidden");
  }

  template <typename F>
  client::Result<void> on_dismissed(F&& callback) {
    client::Result<client::Subscription> subscription =
        component().subscribe(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE), WY_EVENT_DISMISSED,
                              std::forward<F>(callback));
    if (!subscription.ok()) {
      ui().report(subscription.status(), "notification.on_dismissed");
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

 private:
  template <typename F>
  client::Result<void> subscribe_event(uint32_t event_class, uint32_t event_id, F&& callback,
                                       const char* operation) {
    client::Result<client::Subscription> subscription = component().subscribe(
        WY_EVENT_CLASS_MASK(event_class), event_id, std::forward<F>(callback));
    if (!subscription.ok()) {
      ui().report(subscription.status(), operation);
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

  static client::Style notification_style() {
    client::Style style;
    style.width(320.0f)
        .padding(detail::space(3))
        .gap(detail::space(2))
        .background(detail::kSurfaceRaised)
        .border(detail::kBorderWidth, detail::kPrimary)
        .radius(detail::kRadiusMedium)
        .shadow(client::Color(0, 0, 0, 100), 0.0f, 8.0f, 24.0f);
    return style;
  }

  std::vector<client::Subscription> subscriptions_;
};

}  // namespace wenyi::ui
