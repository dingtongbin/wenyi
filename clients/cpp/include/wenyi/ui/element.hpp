// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Composable retained element over a public wy_component handle.
//
// Elements are non-owning views: the native scene owns the component subtree.
// Styling is applied immediately through the public component C ABI, so the
// tree has no IR, VDOM, stylesheet or hidden global state.

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "wenyi/client/client.hpp"
#include "wenyi/ui/ui_context.hpp"

namespace wenyi::ui {

class Element {
 public:
  Element() = default;

  // Generic native Component (type 1) host. More specific wrappers set their
  // own native type id through the protected constructor.
  explicit Element(Element& parent, const client::Style& style = {})
      : Element(parent.ui(), parent.handle(), WY_TYPE_COMPONENT, style) {}

  Element(const Element&) = delete;
  Element& operator=(const Element&) = delete;

  Element(Element&& other) noexcept
      : ui_(other.ui_),
        component_(std::move(other.component_)),
        style_(other.style_),
        text_style_(other.text_style_),
        type_(other.type_),
        root_view_(other.root_view_),
        initialized_(other.initialized_) {
    other.ui_ = nullptr;
    other.root_view_ = false;
    other.initialized_ = false;
  }

  Element& operator=(Element&& other) noexcept {
    if (this != &other) {
      ui_ = other.ui_;
      component_ = std::move(other.component_);
      style_ = other.style_;
      text_style_ = other.text_style_;
      type_ = other.type_;
      root_view_ = other.root_view_;
      initialized_ = other.initialized_;
      other.ui_ = nullptr;
      other.root_view_ = false;
      other.initialized_ = false;
    }
    return *this;
  }

  virtual ~Element() = default;

  static Element root_view(UiContext& ui) {
    Element element;
    element.ui_ = &ui;
    element.component_ = client::Component::view(ui.context(), ui.root().handle());
    element.root_view_ = true;
    element.initialized_ = true;
    return element;
  }

  bool valid() const {
    if (!initialized_ || ui_ == nullptr) {
      return false;
    }
    if (root_view_) {
      return component_.handle() != 0;
    }
    return component_.valid();
  }
  explicit operator bool() const { return valid(); }

  UiContext& ui() { return *ui_; }
  const UiContext& ui() const { return *ui_; }
  client::Context& context() { return ui_->context(); }
  client::Component& component() { return component_; }
  const client::Component& component() const { return component_; }
  wy_component handle() const { return component_.handle(); }
  uint32_t type_id() const { return type_; }

  Element& style(const client::Style& value) {
    style_ = value;
    apply_style();
    return *this;
  }
  const client::Style& style() const { return style_; }
  client::Style& mutable_style() { return style_; }

  Element& text_style(const client::TextStyle& value) {
    text_style_ = value;
    apply_text_style();
    return *this;
  }
  const client::TextStyle& text_style() const { return text_style_; }

  Element& background(client::Color color) {
    style_.background(color);
    return apply_style();
  }
  Element& border(float width, client::Color color) {
    style_.border(width, color);
    return apply_style();
  }
  Element& border_width(float all) {
    style_.border_width(all);
    return apply_style();
  }
  Element& border_width(float top, float right, float bottom, float left) {
    style_.border_width(top, right, bottom, left);
    return apply_style();
  }
  Element& border_color(client::Color color) {
    style_.border_color(color);
    return apply_style();
  }
  Element& radius(float value) {
    style_.radius(value);
    return apply_style();
  }
  Element& padding(float all) {
    style_.padding(all);
    return apply_style();
  }
  Element& padding(float vertical, float horizontal) {
    style_.padding(vertical, horizontal);
    return apply_style();
  }
  Element& padding(float top, float right, float bottom, float left) {
    style_.padding(top, right, bottom, left);
    return apply_style();
  }
  Element& margin(float all) {
    style_.margin(all);
    return apply_style();
  }
  Element& margin(float vertical, float horizontal) {
    style_.margin(vertical, horizontal);
    return apply_style();
  }
  Element& gap(float value) {
    style_.gap(value);
    return apply_style();
  }
  Element& width(float value) {
    style_.width(value);
    return apply_style();
  }
  Element& height(float value) {
    style_.height(value);
    return apply_style();
  }
  Element& width_percent(float value) {
    style_.width_percent(value);
    return apply_style();
  }
  Element& height_percent(float value) {
    style_.height_percent(value);
    return apply_style();
  }
  Element& min_width(float value) {
    style_.min_width(value);
    return apply_style();
  }
  Element& min_height(float value) {
    style_.min_height(value);
    return apply_style();
  }
  Element& max_width(float value) {
    style_.max_width(value);
    return apply_style();
  }
  Element& max_height(float value) {
    style_.max_height(value);
    return apply_style();
  }
  Element& flex_grow(float value) {
    style_.flex_grow(value);
    return apply_style();
  }
  Element& flex_shrink(float value) {
    style_.flex_shrink(value);
    return apply_style();
  }
  Element& flex(float grow, float shrink = 1.0f) {
    style_.flex(grow, shrink);
    return apply_style();
  }
  Element& flex_basis(client::Length basis) {
    style_.flex_basis(basis);
    return apply_style();
  }
  Element& align_items(client::Align value) {
    style_.align_items(value);
    return apply_style();
  }
  Element& align_self(client::Align value) {
    style_.align_self(value);
    return apply_style();
  }
  Element& justify_content(client::Justify value) {
    style_.justify_content(value);
    return apply_style();
  }
  Element& display(client::Display value) {
    style_.display(value);
    return apply_style();
  }
  Element& overflow(client::Overflow value) {
    style_.overflow(value);
    return apply_style();
  }
  Element& opacity(float value) {
    style_.opacity(value);
    return apply_style();
  }
  Element& z_index(int32_t value) {
    style_.z_index(value);
    return apply_style();
  }
  Element& absolute() {
    style_.absolute();
    return apply_style();
  }
  Element& relative() {
    style_.relative();
    return apply_style();
  }
  Element& left(float value) {
    style_.left(value);
    return apply_style();
  }
  Element& top(float value) {
    style_.top(value);
    return apply_style();
  }
  Element& right(float value) {
    style_.right(value);
    return apply_style();
  }
  Element& bottom(float value) {
    style_.bottom(value);
    return apply_style();
  }
  Element& cursor(client::Cursor value) {
    style_.cursor(value);
    return apply_style();
  }
  Element& visible(bool value) {
    if (valid()) {
      ui_->report(component_.set_bool(WY_PROP_VISIBLE, value), "component.visible");
    }
    return *this;
  }
  Element& enabled(bool value) {
    if (valid()) {
      ui_->report(component_.set_bool(WY_PROP_ENABLED, value), "component.enabled");
    }
    return *this;
  }
  Element& focus(bool value = true) {
    if (valid()) {
      ui_->report(component_.set_focus(value), "component.focused");
    }
    return *this;
  }
  Element& blur() { return focus(false); }
  bool is_enabled() const {
    const client::Result<bool> value =
        const_cast<Element*>(this)->component_.get_bool(WY_PROP_ENABLED);
    return value.ok() && value.value();
  }
  bool is_visible() const {
    const client::Result<bool> value =
        const_cast<Element*>(this)->component_.get_bool(WY_PROP_VISIBLE);
    return value.ok() && value.value();
  }
  bool is_focused() const {
    const client::Result<bool> value =
        const_cast<Element*>(this)->component_.get_bool(WY_PROP_FOCUSED);
    return value.ok() && value.value();
  }

  Element& debug_name(std::string_view name) {
    if (valid()) {
      const std::string copy(name);
      ui_->report(component_.set_str(WY_PROP_DEBUG_NAME, copy), "component.debug_name");
    }
    return *this;
  }
  Element& tooltip(std::string_view text) {
    if (valid()) {
      ui_->report(component_.set_str(WY_PROP_TOOLTIP, text), "component.tooltip");
    }
    return *this;
  }
  Element& a11y(client::A11yRole role, std::string_view name = {},
                std::string_view description = {}) {
    if (valid()) {
      uint32_t flags = 0;
      wy_a11y_info existing = {};
      existing.struct_size = sizeof(existing);
      if (wy_component_get_a11y(ui_->context().native_handle(), handle(), &existing) == WY_OK) {
        flags = existing.flags;
      }
      ui_->report(component_.set_a11y(role, name, description, flags), "component.a11y");
    }
    return *this;
  }
  Element& add(Element& child) {
    if (valid() && child.valid()) {
      ui_->report(child.component_.set_parent(handle()), "component.set_parent");
    }
    return *this;
  }

  client::Result<wy_rect> layout() { return component_.layout(); }

  client::Result<std::vector<client::SlotInfo>> slots() { return component_.slots(); }

  template <typename F>
  Element& compose(F&& body) {
    body(*this);
    return *this;
  }

  // Explicitly destroys this native subtree. Element wrappers for descendants
  // become stale views; this is the supported way to rebuild a page.
  client::Result<void> destroy() {
    if (!valid()) {
      return client::success();
    }
    const client::Result<void> result = component_.destroy();
    ui_->report(result, "component.destroy");
    return result;
  }

 protected:
  Element(UiContext& ui, wy_component parent, uint32_t type, client::Style style)
      : ui_(&ui), style_(std::move(style)), type_(type) {
    if (parent == 0) {
      ui_->report(client::Status(WY_ERR_INVALID_HANDLE), "element parent");
      return;
    }
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = type;
    desc.parent = parent;
    desc.style = &style_.wy();
    desc.text_style = &text_style_.wy();
    client::Result<client::Component> created =
        client::Component::create(ui.context(), desc, false);
    if (!created.ok()) {
      ui_->report(created.status(), "component.create");
      return;
    }
    component_ = std::move(created).value();
    initialized_ = true;
  }

  Element& apply_style() {
    if (valid() && !root_view_) {
      ui_->report(component_.set_style(style_), "component.set_style");
      on_style_changed();
    }
    return *this;
  }

  // Composed controls keep their state styles aligned with the current
  // explicit style so state changes do not discard layout overrides.
  virtual void on_style_changed() {}

  Element& apply_text_style() {
    if (valid() && !root_view_) {
      ui_->report(component_.set_text_style(text_style_), "component.set_text_style");
    }
    return *this;
  }

  Element& set_text_value(uint32_t property, std::string_view text) {
    if (valid()) {
      ui_->report(component_.set_str(property, text), "component.set_text");
    }
    return *this;
  }

 private:
  UiContext* ui_ = nullptr;
  client::Component component_;
  client::Style style_;
  client::TextStyle text_style_;
  uint32_t type_ = 0;
  bool root_view_ = false;
  bool initialized_ = false;
};

}  // namespace wenyi::ui
