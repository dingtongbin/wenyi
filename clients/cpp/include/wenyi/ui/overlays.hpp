// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Overlay wrappers over native Tooltip (19), Modal (20), Notification (21)
// and generic Popup (30).
//
// Core owns open/close state, intrinsic placement/z-index, internal text,
// tooltip hover delay and modal Escape/backdrop dismissal. Wrappers expose the
// properties/actions and typed event subscriptions without adding an input
// layer or faking overlay behavior. Modal composes plain public button children
// inside its content box: a top-right close control and a footer Confirm/Cancel
// pair that invoke the modal actions through the modal component contract.
// Notification composes a plain public dismiss button inside its content box
// that invokes the public dismiss action. Popup exposes the generic overlay
// placement, layer, dismissal and focus-restore mechanism as a thin wrapper.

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

class Popup : public Element {
 public:
  explicit Popup(Element& parent)
      : Element(parent.ui(), parent.handle(), WY_TYPE_POPUP, client::Style{}) {
    a11y(client::A11yRole::kGroup, "Popup");
  }

  Popup& anchor(Element& element) {
    ui().report(component().set_handle(WY_PROP_ANCHOR, element.handle()), "popup.anchor");
    return *this;
  }

  Popup& trigger(Element& element) {
    ui().report(component().attach_trigger(element.handle()), "popup.trigger");
    return *this;
  }

  Popup& detach_trigger() {
    ui().report(component().detach_trigger(), "popup.detach_trigger");
    return *this;
  }

  Popup& placement(int32_t value) {
    ui().report(component().set_i64(WY_PROP_PLACEMENT, value), "popup.placement");
    return *this;
  }

  Popup& offset(double x, double y) {
    ui().report(component().set_f64(WY_PROP_OFFSET_X, x), "popup.offset_x");
    ui().report(component().set_f64(WY_PROP_OFFSET_Y, y), "popup.offset_y");
    return *this;
  }

  Popup& collision_padding(double value) {
    ui().report(component().set_f64(WY_PROP_COLLISION_PADDING, value), "popup.collision_padding");
    return *this;
  }

  Popup& arrow_size(double value) {
    ui().report(component().set_f64(WY_PROP_ARROW_SIZE, value), "popup.arrow_size");
    return *this;
  }

  Popup& match_anchor_width(bool value) {
    ui().report(component().set_bool(WY_PROP_MATCH_ANCHOR_WIDTH, value),
                "popup.match_anchor_width");
    return *this;
  }

  Popup& rtl(bool value) {
    ui().report(component().set_bool(WY_PROP_OVERLAY_RTL, value), "popup.rtl");
    return *this;
  }

  Popup& layer_z(int64_t value) {
    ui().report(component().set_i64(WY_PROP_OVERLAY_Z, value), "popup.layer_z");
    return *this;
  }

  Popup& modal(bool value) {
    ui().report(component().set_bool(WY_PROP_MODAL, value), "popup.modal");
    return *this;
  }

  Popup& focus_trap(bool value) {
    ui().report(component().set_bool(WY_PROP_FOCUS_TRAP, value), "popup.focus_trap");
    return *this;
  }

  Popup& close_on_escape(bool value) {
    ui().report(component().set_bool(WY_PROP_CLOSE_ON_ESCAPE, value), "popup.close_on_escape");
    return *this;
  }

  Popup& close_on_backdrop(bool value) {
    ui().report(component().set_bool(WY_PROP_CLOSE_ON_BACKDROP, value), "popup.close_on_backdrop");
    return *this;
  }

  Popup& close_on_focus_loss(bool value) {
    ui().report(component().set_bool(WY_PROP_CLOSE_ON_FOCUS_LOSS, value),
                "popup.close_on_focus_loss");
    return *this;
  }

  Popup& scroll_lock(bool value) {
    ui().report(component().set_bool(WY_PROP_SCROLL_LOCK, value), "popup.scroll_lock");
    return *this;
  }

  Popup& return_focus(Element& element) {
    ui().report(component().set_handle(WY_PROP_RETURN_FOCUS, element.handle()),
                "popup.return_focus");
    return *this;
  }

  Popup& return_focus_fallback(Element& element) {
    ui().report(component().set_handle(WY_PROP_RETURN_FOCUS_FALLBACK, element.handle()),
                "popup.return_focus_fallback");
    return *this;
  }

  Popup& open(bool value) {
    ui().report(component().set_bool(WY_PROP_OPEN, value), "popup.open");
    return *this;
  }

  bool open() const {
    return const_cast<Popup*>(this)->component().get_bool(WY_PROP_OPEN).value_or(false);
  }

  Popup& show() {
    ui().report(component().as_void(component().invoke(WY_ACTION_SHOW)), "popup.show");
    return *this;
  }

  Popup& hide() {
    ui().report(component().as_void(component().invoke(WY_ACTION_HIDE)), "popup.hide");
    return *this;
  }

  Popup& dismiss() {
    ui().report(component().as_void(component().invoke(WY_ACTION_DISMISS)), "popup.dismiss");
    return *this;
  }

  Popup& dismiss(int32_t reason) {
    wy_value arg = wy_value_i64(reason);
    ui().report(component().as_void(component().invoke(WY_ACTION_DISMISS_REASON, &arg, 1)),
                "popup.dismiss_reason");
    return *this;
  }

  Popup& open_at(double x, double y) {
    wy_value args[2] = {wy_value_f64(x), wy_value_f64(y)};
    ui().report(component().as_void(component().invoke(WY_ACTION_OPEN_AT, args, 2)),
                "popup.open_at");
    return *this;
  }

  client::Result<wy_overlay_placement> placement_info() const {
    wy_overlay_placement placement{};
    client::Result<void> queried = const_cast<Popup*>(this)->component().query(
        WY_QUERY_OVERLAY_PLACEMENT, nullptr, 0,
        [](void* user, const wy_query_item* item) -> wy_status {
          if (user == nullptr || item == nullptr || item->data == nullptr ||
              item->data_size < sizeof(wy_overlay_placement)) {
            return WY_QUERY_STOP;
          }
          *static_cast<wy_overlay_placement*>(user) =
              *static_cast<const wy_overlay_placement*>(item->data);
          return WY_QUERY_STOP;
        },
        &placement);
    if (!queried.ok()) {
      return client::Result<wy_overlay_placement>(queried.status(), queried.error());
    }
    return placement;
  }

  client::Result<wy_overlay_layer> layer_info() const {
    wy_overlay_layer layer{};
    client::Result<void> queried = const_cast<Popup*>(this)->component().query(
        WY_QUERY_OVERLAY_LAYER, nullptr, 0,
        [](void* user, const wy_query_item* item) -> wy_status {
          if (user == nullptr || item == nullptr || item->data == nullptr ||
              item->data_size < sizeof(wy_overlay_layer)) {
            return WY_QUERY_STOP;
          }
          *static_cast<wy_overlay_layer*>(user) = *static_cast<const wy_overlay_layer*>(item->data);
          return WY_QUERY_STOP;
        },
        &layer);
    if (!queried.ok()) {
      return client::Result<wy_overlay_layer>(queried.status(), queried.error());
    }
    return layer;
  }

  template <typename F>
  client::Result<void> on_dismiss_requested(F&& callback) {
    client::Result<client::Subscription> subscription =
        component().subscribe(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE),
                              WY_EVENT_DISMISS_REQUESTED, std::forward<F>(callback));
    if (!subscription.ok()) {
      ui().report(subscription.status(), "popup.on_dismiss_requested");
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

  template <typename F>
  client::Result<void> on_dismissed(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_LIFECYCLE, WY_EVENT_DISMISSED, std::forward<F>(callback),
                           "popup.on_dismissed");
  }

  template <typename F>
  client::Result<void> on_opened(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_LIFECYCLE, WY_EVENT_OPENED, std::forward<F>(callback),
                           "popup.on_opened");
  }

  template <typename F>
  client::Result<void> on_trigger_changed(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_LIFECYCLE, WY_EVENT_TRIGGER_CHANGED,
                           std::forward<F>(callback), "popup.on_trigger_changed");
  }

  template <typename F>
  client::Result<void> on_closed(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_LIFECYCLE, WY_EVENT_CLOSED, std::forward<F>(callback),
                           "popup.on_closed");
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

  std::vector<client::Subscription> subscriptions_;
};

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
    close_button_->debug_name("modal.close");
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
      InvokeModalAction(modal_handle, ui_context, WY_ACTION_DISMISS, "modal.close");
    });

    // The footer actions are ordinary public Button children inside the modal
    // column, so they participate in modal layout, focus traversal and event
    // bubbling instead of living as external page controls.
    client::Style footer_style;
    footer_style.display(client::Display::kRow)
        .align_items(client::Align::kCenter)
        .justify_content(client::Justify::kEnd)
        .gap(detail::space(2))
        .width_percent(100.0f)
        .flex_shrink(0.0f);
    footer_ = std::make_unique<Row>(*this, footer_style);
    confirm_label_ = "Confirm";
    cancel_label_ = "Cancel";
    component().set_str(WY_PROP_CONFIRM_LABEL, confirm_label_);
    component().set_str(WY_PROP_CANCEL_LABEL, cancel_label_);
    confirm_button_ = std::make_unique<Button>(*footer_, confirm_label_, ButtonVariant::kSolid,
                                               ControlSize::kMedium);
    confirm_button_->debug_name("modal.confirm");
    SetButtonLabel(*confirm_button_, confirm_label_);
    (void)confirm_button_->on_activate([modal_handle, ui_context](const client::ComponentEvent&) {
      InvokeModalAction(modal_handle, ui_context, WY_ACTION_CONFIRM, "modal.confirm");
    });
    cancel_button_ = std::make_unique<Button>(*footer_, cancel_label_, ButtonVariant::kOutline,
                                              ControlSize::kMedium);
    cancel_button_->debug_name("modal.cancel");
    SetButtonLabel(*cancel_button_, cancel_label_);
    (void)cancel_button_->on_activate([modal_handle, ui_context](const client::ComponentEvent&) {
      InvokeModalAction(modal_handle, ui_context, WY_ACTION_CANCEL, "modal.cancel");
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

  Modal& trigger(Element& element) {
    ui().report(component().attach_trigger(element.handle()), "modal.trigger");
    return *this;
  }

  Modal& detach_trigger() {
    ui().report(component().detach_trigger(), "modal.detach_trigger");
    return *this;
  }

  Modal& close_label(std::string_view value) {
    close_label_ = value.empty() ? std::string("Close") : std::string(value);
    if (close_button_) {
      close_button_->a11y(client::A11yRole::kButton, close_label_);
      close_button_->tooltip(close_label_);
    }
    return *this;
  }

  Modal& confirm_label(std::string_view value) {
    component().set_str(WY_PROP_CONFIRM_LABEL, value);
    confirm_label_ = value.empty() ? std::string("Confirm") : std::string(value);
    if (confirm_button_) {
      SetButtonLabel(*confirm_button_, confirm_label_);
    }
    return *this;
  }

  Modal& cancel_label(std::string_view value) {
    component().set_str(WY_PROP_CANCEL_LABEL, value);
    cancel_label_ = value.empty() ? std::string("Cancel") : std::string(value);
    if (cancel_button_) {
      SetButtonLabel(*cancel_button_, cancel_label_);
    }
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
  client::Result<void> on_trigger_changed(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_LIFECYCLE, WY_EVENT_TRIGGER_CHANGED,
                           std::forward<F>(callback), "modal.on_trigger_changed");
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

  static void InvokeModalAction(wy_component modal_handle, UiContext* ui_context, uint32_t action,
                                const char* operation) {
    client::Component modal = client::Component::view(ui_context->context(), modal_handle);
    ui_context->report(modal.as_void(modal.invoke(action)), operation);
  }

  static void SetButtonLabel(Button& button, std::string_view label) {
    button.label(label);
    button.a11y(client::A11yRole::kButton, label);
    button.tooltip(label);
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
  std::unique_ptr<Row> footer_;
  std::unique_ptr<Button> confirm_button_;
  std::unique_ptr<Button> cancel_button_;
  std::string close_label_ = "Close";
  std::string confirm_label_ = "Confirm";
  std::string cancel_label_ = "Cancel";
  std::vector<client::Subscription> subscriptions_;
};

class Notification : public Element {
 public:
  explicit Notification(Element& parent, std::string_view message)
      : Element(parent.ui(), parent.handle(), WY_TYPE_NOTIFICATION, notification_style()) {
    text_style(detail::label_style(detail::kText));
    component().set_str(WY_PROP_MESSAGE, message);
    a11y(client::A11yRole::kStatus, message);

    // The dismiss action is an ordinary public Button child laid out below the
    // message in the notification column, so it never covers the message text.
    client::Style footer_style;
    footer_style.display(client::Display::kRow)
        .align_items(client::Align::kCenter)
        .justify_content(client::Justify::kEnd)
        .gap(detail::space(2))
        .width_percent(100.0f)
        .flex_shrink(0.0f);
    footer_ = std::make_unique<Row>(*this, footer_style);
    dismiss_label_ = "Dismiss";
    dismiss_button_ = std::make_unique<Button>(*footer_, dismiss_label_, ButtonVariant::kOutline,
                                               ControlSize::kSmall);
    dismiss_button_->debug_name("notification.dismiss");
    SetButtonLabel(*dismiss_button_, dismiss_label_);
    const wy_component notification_handle = component().handle();
    UiContext* ui_context = &ui();
    (void)dismiss_button_->on_activate([notification_handle,
                                        ui_context](const client::ComponentEvent&) {
      client::Component item = client::Component::view(ui_context->context(), notification_handle);
      ui_context->report(item.as_void(item.invoke(WY_ACTION_DISMISS)), "notification.dismiss");
    });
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

  Notification& trigger(Element& element) {
    ui().report(component().attach_trigger(element.handle()), "notification.trigger");
    return *this;
  }

  Notification& detach_trigger() {
    ui().report(component().detach_trigger(), "notification.detach_trigger");
    return *this;
  }

  Notification& dismiss_label(std::string_view value) {
    dismiss_label_ = value.empty() ? std::string("Dismiss") : std::string(value);
    if (dismiss_button_) {
      SetButtonLabel(*dismiss_button_, dismiss_label_);
    }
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

  template <typename F>
  client::Result<void> on_trigger_changed(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_LIFECYCLE, WY_EVENT_TRIGGER_CHANGED,
                           std::forward<F>(callback), "notification.on_trigger_changed");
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

  static void SetButtonLabel(Button& button, std::string_view label) {
    button.label(label);
    button.a11y(client::A11yRole::kButton, label);
    button.tooltip(label);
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

  std::unique_ptr<Row> footer_;
  std::unique_ptr<Button> dismiss_button_;
  std::string dismiss_label_ = "Dismiss";
  std::vector<client::Subscription> subscriptions_;
};

// Plain ContextMenu popup over the native type-28 component. Applications add
// business items and either open the menu at a point or attach it to a target
// component; the framework owns right-click dispatch, placement clamping,
// pointer/keyboard navigation, dismissal and accessibility.
class ContextMenu : public Element {
 public:
  explicit ContextMenu(Element& parent)
      : Element(parent.ui(), parent.handle(), WY_TYPE_CONTEXT_MENU, context_menu_style()) {
    a11y(client::A11yRole::kMenu, "Context menu");
  }

  ContextMenu& item(std::string_view label) {
    ui().report(component().as_void(component().invoke_str(WY_ACTION_APPEND_ITEM, label)),
                "context_menu.item");
    return *this;
  }

  ContextMenu& clear_items() {
    ui().report(component().as_void(component().invoke(WY_ACTION_CLEAR_ITEMS)),
                "context_menu.clear_items");
    return *this;
  }

  ContextMenu& item_height(double value) {
    component().set_f64(WY_PROP_ITEM_HEIGHT, value);
    return *this;
  }

  ContextMenu& open_at(float x, float y) {
    wy_value args[2] = {wy_value_f64(static_cast<double>(x)), wy_value_f64(static_cast<double>(y))};
    ui().report(component().as_void(component().invoke(WY_ACTION_OPEN_AT, args, 2)),
                "context_menu.open_at");
    return *this;
  }

  ContextMenu& close() {
    ui().report(component().as_void(component().invoke(WY_ACTION_CLOSE)), "context_menu.close");
    return *this;
  }

  ContextMenu& dismiss() {
    ui().report(component().as_void(component().invoke(WY_ACTION_DISMISS)), "context_menu.dismiss");
    return *this;
  }

  // Attaches this menu to a target component so a right-click on the target or
  // any descendant opens it at the pointer.
  ContextMenu& attach_to(Element& target) {
    ui().report(target.component().set_handle(WY_PROP_CONTEXT_MENU, handle()),
                "context_menu.attach_to");
    return *this;
  }

  bool open() const {
    return const_cast<ContextMenu*>(this)->component().get_bool(WY_PROP_OPEN).value_or(false);
  }

  int64_t item_count() const {
    return const_cast<ContextMenu*>(this)->component().get_i64(WY_PROP_ITEM_COUNT).value_or(0);
  }

  template <typename F>
  client::Result<void> on_item_activated(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_ACTIVATION, WY_EVENT_ITEM_ACTIVATED,
                           std::forward<F>(callback), "context_menu.on_item_activated");
  }

  template <typename F>
  client::Result<void> on_dismissed(F&& callback) {
    return subscribe_event(WY_EVENT_CLASS_LIFECYCLE, WY_EVENT_DISMISSED, std::forward<F>(callback),
                           "context_menu.on_dismissed");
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

  static client::Style context_menu_style() {
    client::Style style;
    style.padding(4.0f)
        .background(client::Color::rgb(0xFFFFFF))
        .border(1.0f, client::Color::rgb(0x8A8A8A))
        .radius(4.0f);
    return style;
  }

  std::vector<client::Subscription> subscriptions_;
};

}  // namespace wenyi::ui
