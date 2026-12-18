// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Client-owned composable widgets over the live C ABI slice:
// Component, Button, Input, Text.
//
// Row/Column/Container are native core layout types 23/24/25. Slot is a named
// Container. ScrollView is a client-owned composition of nodes, clipping and a
// wheel handler; native ScrollArea/Scrollbar wrappers live in scroll.hpp.
// Form, display, data and overlay wrappers cover the other live core types.

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "wenyi/client/client.hpp"
#include "wenyi/ui/element.hpp"
#include "wenyi/ui/options.hpp"
#include "wenyi/ui/ui_context.hpp"
#include "wenyi/ui/visual.hpp"

namespace wenyi::ui {

namespace detail {

inline std::string editor_text(Element& element) {
  const client::Result<std::string> text = element.component().get_str(WY_PROP_TEXT);
  return text.ok() ? text.value() : std::string();
}

inline int64_t editor_i64(Element& element, uint32_t property) {
  return element.component().get_i64(property).value_or(0);
}

inline void editor_set_selection(Element& element, int64_t anchor, int64_t caret) {
  wy_value args[2] = {wy_value_i64(anchor), wy_value_i64(caret)};
  element.component().invoke(WY_ACTION_SET_SELECTION, args, 2);
}

inline void editor_set_caret(Element& element, int64_t caret) {
  element.component().invoke_i64(WY_ACTION_SET_CARET, caret);
}

inline void editor_set_text(Element& element, const std::string& text) {
  element.component().set_str(WY_PROP_TEXT, text);
}

inline int32_t editor_prev_utf8(const std::string& text, int32_t offset) {
  if (offset <= 0 || text.empty()) {
    return 0;
  }
  int32_t index = std::min<int32_t>(offset, static_cast<int32_t>(text.size()));
  --index;
  while (index > 0 &&
         (static_cast<unsigned char>(text[static_cast<size_t>(index)]) & 0xC0u) == 0x80u) {
    --index;
  }
  return index;
}

inline int32_t editor_next_utf8(const std::string& text, int32_t offset) {
  if (offset >= static_cast<int32_t>(text.size())) {
    return static_cast<int32_t>(text.size());
  }
  int32_t index = std::max(0, offset);
  ++index;
  while (index < static_cast<int32_t>(text.size()) &&
         (static_cast<unsigned char>(text[static_cast<size_t>(index)]) & 0xC0u) == 0x80u) {
    ++index;
  }
  return index;
}

inline int32_t editor_prev_word(const std::string& text, int32_t offset) {
  int32_t index = std::min<int32_t>(offset, static_cast<int32_t>(text.size()));
  while (index > 0 && (text[static_cast<size_t>(index - 1)] == ' ' ||
                       text[static_cast<size_t>(index - 1)] == '\t' ||
                       text[static_cast<size_t>(index - 1)] == '\n')) {
    --index;
  }
  while (index > 0 && text[static_cast<size_t>(index - 1)] != ' ' &&
         text[static_cast<size_t>(index - 1)] != '\t' &&
         text[static_cast<size_t>(index - 1)] != '\n') {
    --index;
  }
  return index;
}

inline int32_t editor_next_word(const std::string& text, int32_t offset) {
  int32_t index = std::max(0, offset);
  const int32_t size = static_cast<int32_t>(text.size());
  while (index < size && text[static_cast<size_t>(index)] != ' ' &&
         text[static_cast<size_t>(index)] != '\t' && text[static_cast<size_t>(index)] != '\n') {
    ++index;
  }
  while (index < size &&
         (text[static_cast<size_t>(index)] == ' ' || text[static_cast<size_t>(index)] == '\t' ||
          text[static_cast<size_t>(index)] == '\n')) {
    ++index;
  }
  return index;
}

// Auto-repeat is meaningful only for direct editing and navigation keys.
// Modifier shortcuts (select-all, copy, cut, paste, undo, redo) stay
// edge-triggered so holding a chord does not repeat a destructive action.
inline bool editor_repeatable_key(int32_t key) {
  switch (key) {
    case WY_KEY_BACKSPACE:
    case WY_KEY_DELETE:
    case WY_KEY_LEFT:
    case WY_KEY_RIGHT:
    case WY_KEY_HOME:
    case WY_KEY_END:
      return true;
    default:
      return false;
  }
}

inline bool handle_editor_key(Element& editor, const client::KeyInputEvent& event) {
  if (!event.raw_input() || event.event_id != WY_COMPONENT_EVENT_KEY_DOWN) {
    return false;
  }
  if (event.repeat && !editor_repeatable_key(event.key)) {
    return false;
  }
  if (editor.component().get_bool(WY_PROP_READ_ONLY).value_or(false)) {
    return false;
  }
  const bool control = event.ctrl();
  const bool shift = event.shift();
  const std::string text = editor_text(editor);
  const int64_t caret = editor_i64(editor, WY_PROP_CARET);
  const int64_t selection_start = editor_i64(editor, WY_PROP_SELECTION_START);
  const int64_t selection_end = editor_i64(editor, WY_PROP_SELECTION_END);
  const bool has_selection = selection_start != selection_end;

  if (control) {
    switch (event.key) {
      case 'a':
      case 'A':
        editor_set_selection(editor, 0, static_cast<int64_t>(text.size()));
        return true;
      case 'c':
      case 'C':
        editor.component().invoke(WY_ACTION_COPY);
        return true;
      case 'x':
      case 'X':
        editor.component().invoke(WY_ACTION_CUT);
        return true;
      case 'v':
      case 'V':
        editor.component().invoke(WY_ACTION_PASTE);
        return true;
      case 'z':
      case 'Z':
        if (shift) {
          editor.component().invoke(WY_ACTION_REDO);
        } else {
          editor.component().invoke(WY_ACTION_UNDO);
        }
        return true;
      case 'y':
      case 'Y':
        editor.component().invoke(WY_ACTION_REDO);
        return true;
      default:
        break;
    }
  }

  if (event.key == WY_KEY_BACKSPACE || event.key == WY_KEY_DELETE) {
    int32_t erase_start = static_cast<int32_t>(caret);
    int32_t erase_end = static_cast<int32_t>(caret);
    if (has_selection) {
      erase_start = static_cast<int32_t>(selection_start);
      erase_end = static_cast<int32_t>(selection_end);
    } else if (event.key == WY_KEY_BACKSPACE) {
      erase_start = editor_prev_utf8(text, static_cast<int32_t>(caret));
    } else {
      erase_end = editor_next_utf8(text, static_cast<int32_t>(caret));
    }
    if (erase_start != erase_end) {
      std::string updated = text;
      updated.erase(static_cast<size_t>(erase_start), static_cast<size_t>(erase_end - erase_start));
      editor_set_text(editor, updated);
      editor_set_caret(editor, erase_start);
    }
    return true;
  }

  if (event.key == WY_KEY_LEFT || event.key == WY_KEY_RIGHT) {
    int64_t target = caret;
    if (!shift && has_selection) {
      target = event.key == WY_KEY_LEFT ? selection_start : selection_end;
    } else if (event.key == WY_KEY_LEFT) {
      target = control ? editor_prev_word(text, static_cast<int32_t>(caret))
                       : editor_prev_utf8(text, static_cast<int32_t>(caret));
    } else {
      target = control ? editor_next_word(text, static_cast<int32_t>(caret))
                       : editor_next_utf8(text, static_cast<int32_t>(caret));
    }
    const int64_t anchor =
        shift ? (caret == selection_end ? selection_start : selection_end) : target;
    editor_set_selection(editor, anchor, target);
    return true;
  }

  if (event.key == WY_KEY_HOME || event.key == WY_KEY_END) {
    const int64_t target = event.key == WY_KEY_HOME ? 0 : static_cast<int64_t>(text.size());
    const int64_t anchor =
        shift ? (caret == selection_end ? selection_start : selection_end) : target;
    editor_set_selection(editor, anchor, target);
    return true;
  }

  return false;
}

}  // namespace detail

// Named wrapper for native Component type 1. Element remains the common base
// for every typed wrapper; Component is the explicit generic-host surface.
class Component : public Element {
 public:
  explicit Component(Element& parent, const client::Style& style = {})
      : Element(parent.ui(), parent.handle(), WY_TYPE_COMPONENT, style) {}
};

class Container : public Element {
 public:
  explicit Container(Element& parent, const client::Style& style = {})
      : Element(parent.ui(), parent.handle(), WY_TYPE_CONTAINER, style) {}

  // A non-const Container& overload beats the deleted copy constructor for the
  // common `Container child(parent_container)` idiom.
  explicit Container(Container& parent, const client::Style& style = {})
      : Element(parent.ui(), parent.handle(), WY_TYPE_CONTAINER, style) {}

  // Avoid the deleted copy constructor winning overload resolution when the
  // parent is another Container-derived widget (Row/Column/Overlay/Slot).
  template <typename Parent,
            typename = std::enable_if_t<std::is_base_of_v<Element, Parent> &&
                                        !std::is_same_v<std::decay_t<Parent>, Container>>>
  explicit Container(Parent& parent, const client::Style& style = {})
      : Container(static_cast<Element&>(parent), style) {}

  Container(UiContext& ui, const client::Style& style = {})
      : Element(ui, ui.root().handle(), WY_TYPE_CONTAINER, style) {}
};

class Row : public Element {
 public:
  explicit Row(Element& parent, const client::Style& style = {})
      : Element(parent.ui(), parent.handle(), WY_TYPE_ROW, row_style(style)) {}

 private:
  static client::Style row_style(client::Style style) {
    style.display(client::Display::kRow);
    return style;
  }
};

class Column : public Element {
 public:
  explicit Column(Element& parent, const client::Style& style = {})
      : Element(parent.ui(), parent.handle(), WY_TYPE_COLUMN, column_style(style)) {}

 private:
  static client::Style column_style(client::Style style) {
    style.display(client::Display::kColumn);
    return style;
  }
};

class Slot : public Container {
 public:
  Slot(Element& parent, std::string_view name, const client::Style& style = {})
      : Container(parent, style), name_(name) {
    debug_name("slot/" + name_);
  }

  const std::string& name() const { return name_; }

 private:
  std::string name_;
};

class Text : public Element {
 public:
  explicit Text(Element& parent, std::string_view text_value, TextRole role = TextRole::kBody)
      : Element(parent.ui(), parent.handle(), WY_TYPE_TEXT, text_box_style()), text_(text_value) {
    text_style(detail::text_style(role, detail::kText));
    set_text_value(WY_PROP_TEXT, text_);
    a11y(client::A11yRole::kLabel, text_);
  }

  Text& text(std::string_view value) {
    text_ = value;
    set_text_value(WY_PROP_TEXT, text_);
    return *this;
  }

  const std::string& text() const {
    if (valid()) {
      const client::Result<std::string> current =
          const_cast<Text*>(this)->component().get_str(WY_PROP_TEXT);
      if (current.ok()) {
        const_cast<Text*>(this)->text_ = current.value();
      }
    }
    return text_;
  }

  Text& color(client::Color value) {
    client::TextStyle style = text_style();
    style.color(value);
    text_style(style);
    return *this;
  }

  Text& size(float value) {
    client::TextStyle style = text_style();
    style.size(value).line_height(value * detail::kLineHeight);
    text_style(style);
    return *this;
  }

  Text& align(client::TextAlign value) {
    client::TextStyle style = text_style();
    style.align(value);
    text_style(style);
    return *this;
  }

  Text& wrap(bool value) {
    client::TextStyle style = text_style();
    style.wrap(value);
    text_style(style);
    return *this;
  }

 private:
  static client::Style text_box_style() {
    client::Style style;
    style.flex_shrink(0.0f);
    return style;
  }

  std::string text_;
};

class Button : public Element {
 public:
  explicit Button(Element& parent, std::string_view label,
                  ButtonVariant variant = ButtonVariant::kOutline,
                  ControlSize size = ControlSize::kMedium)
      : Element(parent.ui(), parent.handle(), WY_TYPE_BUTTON, detail::button_base(variant, size)),
        variant_(variant),
        size_(size),
        label_(label) {
    apply_visual();
    track_enabled();
  }

  Button& label(std::string_view value) {
    label_ = value;
    set_text_value(WY_PROP_LABEL, label_);
    a11y(client::A11yRole::kButton, label_);
    return *this;
  }

  const std::string& label() const { return label_; }

  Button& variant(ButtonVariant value) {
    variant_ = value;
    apply_visual();
    return *this;
  }

  ButtonVariant variant() const { return variant_; }

  Button& size(ControlSize value) {
    size_ = value;
    apply_visual();
    return *this;
  }

  ControlSize size() const { return size_; }

  Button& disabled(bool value) {
    enabled(!value);
    return *this;
  }

  bool disabled() const { return !is_enabled(); }

  template <typename F>
  client::Result<void> on_activate(F&& callback) {
    client::Result<client::Subscription> subscription =
        component().on_activated(std::forward<F>(callback));
    if (!subscription.ok()) {
      ui().report(subscription.status(), "button.on_activated");
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

  client::Result<void> activate() {
    client::Result<void> result = component().activate();
    ui().report(result, "button.activate");
    return result;
  }

 private:
  void apply_visual() {
    visual_ = detail::button_styles(variant_, size_);
    style(visual_.base);
    update_label_color(is_enabled());
    set_text_value(WY_PROP_LABEL, label_);
    a11y(client::A11yRole::kButton, label_);
  }

  void on_style_changed() override { apply_state_styles(); }

  void apply_state_styles() {
    if (!valid()) {
      return;
    }
    const client::Style base = style();
    component().set_state_style(WY_STYLE_STATE_HOVER,
                                detail::merge_button_state(base, visual_.hover));
    component().set_state_style(WY_STYLE_STATE_PRESSED,
                                detail::merge_button_state(base, visual_.pressed));
    component().set_state_style(WY_STYLE_STATE_FOCUS,
                                detail::merge_button_state(base, visual_.focus, true));
    component().set_state_style(WY_STYLE_STATE_DISABLED,
                                detail::merge_button_state(base, visual_.disabled));
  }

  void update_label_color(bool enabled) {
    client::TextStyle label_style = visual_.label;
    if (!enabled && variant_ == ButtonVariant::kSolid) {
      label_style.color(detail::kText);
    }
    text_style(label_style);
  }

  void track_enabled() {
    client::Result<client::Subscription> subscription = component().subscribe(
        WY_EVENT_CLASS_ALL, WY_EVENT_ENABLED_CHANGED, [this](const client::ComponentEvent& event) {
          update_label_color(event.payload.u64 != 0);
        });
    if (!subscription.ok()) {
      ui().report(subscription.status(), "button.on_enabled_changed");
      return;
    }
    subscriptions_.push_back(std::move(subscription).value());
  }

  ButtonVariant variant_ = ButtonVariant::kOutline;
  ControlSize size_ = ControlSize::kMedium;
  std::string label_;
  detail::ButtonStyles visual_;
  std::vector<client::Subscription> subscriptions_;
};

class Input : public Element {
 public:
  explicit Input(Element& parent, std::string_view placeholder,
                 ControlSize size = ControlSize::kMedium)
      : Element(parent.ui(), parent.handle(), WY_TYPE_INPUT, detail::input_base(size)),
        placeholder_(placeholder),
        size_(size) {
    apply_visual();
    client::Result<client::Subscription> keys =
        component().on_key([this](const client::KeyInputEvent& event) {
          return detail::handle_editor_key(*this, event);
        });
    if (keys.ok()) {
      subscriptions_.push_back(std::move(keys).value());
    } else {
      ui().report(keys.status(), "input.on_key");
    }
  }

  Input& placeholder(std::string_view value) {
    placeholder_ = value;
    set_text_value(WY_PROP_PLACEHOLDER, placeholder_);
    return *this;
  }

  const std::string& placeholder() const { return placeholder_; }

  Input& value(std::string_view text) {
    set_text_value(WY_PROP_TEXT, text);
    return *this;
  }

  client::Result<std::string> value() const {
    return const_cast<Input*>(this)->component().get_str(WY_PROP_TEXT);
  }

  Input& size(ControlSize value) {
    size_ = value;
    client::Style updated = style();
    updated.height(detail::control_height(size_));
    style(updated);
    text_style(detail::input_text_style(size_));
    set_text_value(WY_PROP_PLACEHOLDER, placeholder_);
    return *this;
  }

  ControlSize size() const { return size_; }

  Input& disabled(bool disabled) {
    enabled(!disabled);
    return *this;
  }

  Input& read_only(bool value) {
    if (valid()) {
      ui().report(component().set_bool(WY_PROP_READ_ONLY, value), "input.read_only");
    }
    return *this;
  }

  bool read_only() const {
    return const_cast<Input*>(this)->component().get_bool(WY_PROP_READ_ONLY).value_or(false);
  }

  Input& secure(bool value) {
    if (valid()) {
      ui().report(component().set_bool(WY_PROP_SECURE, value), "input.secure");
    }
    return *this;
  }

  bool secure() const {
    return const_cast<Input*>(this)->component().get_bool(WY_PROP_SECURE).value_or(false);
  }

  Input& max_length(int64_t value) {
    component().set_i64(WY_PROP_MAX_LENGTH, value);
    return *this;
  }

  int64_t max_length() const {
    return const_cast<Input*>(this)->component().get_i64(WY_PROP_MAX_LENGTH).value_or(-1);
  }

  bool disabled() const { return !is_enabled(); }

  Input& undo() { return action(WY_ACTION_UNDO, "input.undo", true); }
  Input& redo() { return action(WY_ACTION_REDO, "input.redo", true); }
  Input& copy() { return action(WY_ACTION_COPY, "input.copy"); }
  Input& cut() { return action(WY_ACTION_CUT, "input.cut"); }
  Input& paste() { return action(WY_ACTION_PASTE, "input.paste"); }
  Input& clear() { return action(WY_ACTION_CLEAR, "input.clear"); }

  int64_t caret() const {
    return const_cast<Input*>(this)->component().get_i64(WY_PROP_CARET).value_or(0);
  }

  int64_t selection_start() const {
    return const_cast<Input*>(this)->component().get_i64(WY_PROP_SELECTION_START).value_or(0);
  }

  int64_t selection_end() const {
    return const_cast<Input*>(this)->component().get_i64(WY_PROP_SELECTION_END).value_or(0);
  }

  template <typename F>
  client::Result<void> on_text_input(F&& callback) {
    client::Result<client::Subscription> subscription =
        component().on_text_input(std::forward<F>(callback));
    if (!subscription.ok()) {
      ui().report(subscription.status(), "input.on_text_input");
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

  template <typename F>
  client::Result<void> on_ime(F&& callback) {
    client::Result<client::Subscription> subscription =
        component().on_ime(std::forward<F>(callback));
    if (!subscription.ok()) {
      ui().report(subscription.status(), "input.on_ime");
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

 private:
  Input& action(uint32_t action_id, const char* operation, bool ignore_not_found = false) {
    const client::Result<wy_value> result = component().invoke(action_id);
    if (!result.ok() && (!ignore_not_found || !result.status().is(WY_ERR_NOT_FOUND))) {
      ui().report(result.status(), operation);
    }
    return *this;
  }

  void apply_visual() {
    style(detail::input_base(size_));
    text_style(detail::input_text_style(size_));
    set_text_value(WY_PROP_PLACEHOLDER, placeholder_);
    a11y(client::A11yRole::kTextInput, placeholder_.empty() ? "Text input" : placeholder_);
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

  std::string placeholder_;
  ControlSize size_ = ControlSize::kMedium;
  std::vector<client::Subscription> subscriptions_;
};

// Absolute positioned generic Component. This is a client composition helper,
// separate from the native Modal/Notification/Tooltip types.
class Overlay : public Container {
 public:
  explicit Overlay(Element& parent, const client::Style& style = {}, int32_t z_index = 50)
      : Container(parent, overlay_style(style, z_index)) {}

 private:
  static client::Style overlay_style(client::Style style, int32_t z_index) {
    style.absolute().z_index(z_index);
    return style;
  }
};

class ScrollState final : public ScrollHook {
 public:
  client::Context* context = nullptr;
  wy_component viewport = 0;
  wy_component content = 0;
  wy_component track = 0;
  wy_component thumb = 0;
  client::Style content_base;
  client::Style thumb_base;
  bool horizontal = false;
  float offset = 0.0f;
  float maximum = 0.0f;
  float viewport_extent = 0.0f;
  float content_extent = 0.0f;
  float applied_offset_ = -1.0f;
  float applied_viewport_ = -1.0f;
  float applied_content_ = -1.0f;
  uint64_t synced_layout_passes_ = 0;
  bool synced_layout_valid_ = false;

  bool wheel(float delta_y) override {
    refresh_layout();
    if (maximum <= 0.0f) {
      return false;
    }
    const float next = std::clamp(offset + delta_y, 0.0f, maximum);
    if (next == offset) {
      return true;
    }
    offset = next;
    apply();
    return true;
  }

  bool pointer_down(const client::PointerEvent& event) override {
    if (context == nullptr || viewport == 0) {
      return false;
    }
    refresh_layout();
    if (maximum <= 0.0f) {
      return false;
    }
    const bool on_thumb = event.target == thumb;
    const bool on_track = event.target == track;
    if (!on_thumb && !on_track) {
      return false;
    }
    const client::Result<wy_rect> viewport_rect =
        client::Component::view(*context, viewport).layout();
    if (!viewport_rect.ok()) {
      return false;
    }
    const float local =
        horizontal ? event.x - viewport_rect.value().x : event.y - viewport_rect.value().y;
    const float start = thumb_start();
    if (on_thumb || (local >= start && local <= start + thumb_extent())) {
      drag_grab_ = local - start;
      dragging_ = true;
      return true;
    }
    const float page = std::max(1.0f, viewport_extent * 0.9f);
    set_offset(local < start ? offset - page : offset + page);
    return true;
  }

  bool pointer_move(const client::PointerEvent& event) override {
    if (!dragging_ || context == nullptr || viewport == 0) {
      return false;
    }
    refresh_layout();
    const client::Result<wy_rect> viewport_rect =
        client::Component::view(*context, viewport).layout();
    if (!viewport_rect.ok()) {
      return false;
    }
    const float local =
        horizontal ? event.x - viewport_rect.value().x : event.y - viewport_rect.value().y;
    set_offset(offset_for_thumb_start(local - drag_grab_));
    return true;
  }

  bool pointer_up(const client::PointerEvent& event) override {
    (void)event;
    dragging_ = false;
    drag_grab_ = 0.0f;
    return true;
  }

  void pointer_cancel() override {
    dragging_ = false;
    drag_grab_ = 0.0f;
  }

  void set_offset(float value) {
    offset = std::clamp(value, 0.0f, std::max(0.0f, maximum));
    apply();
  }

  void apply() {
    if (context == nullptr || content == 0) {
      return;
    }
    if (offset == applied_offset_ && viewport_extent == applied_viewport_ &&
        content_extent == applied_content_) {
      return;
    }
    applied_offset_ = offset;
    applied_viewport_ = viewport_extent;
    applied_content_ = content_extent;
    client::Component content_component = client::Component::view(*context, content);
    client::Style translated = content_base;
    if (horizontal) {
      translated.translate(-offset, 0.0f);
    } else {
      translated.translate(0.0f, -offset);
    }
    content_component.set_style(translated);

    const bool overflow = maximum > 0.0f && viewport_extent > 0.0f;
    if (indicators_visible_ != overflow) {
      indicators_visible_ = overflow;
      if (track != 0) {
        client::Component::view(*context, track).set_bool(WY_PROP_VISIBLE, overflow);
      }
    }
    if (thumb == 0) {
      return;
    }
    client::Component thumb_component = client::Component::view(*context, thumb);
    if (!overflow) {
      thumb_component.set_bool(WY_PROP_VISIBLE, false);
      return;
    }
    client::Style style = thumb_base;
    if (horizontal) {
      style.width(thumb_extent()).left(thumb_start());
    } else {
      style.height(thumb_extent()).top(thumb_start());
    }
    thumb_component.set_style(style);
    thumb_component.set_bool(WY_PROP_VISIBLE, true);
  }

  void sync_layout(float viewport_value, float content_value) {
    viewport_extent = viewport_value;
    content_extent = content_value;
    maximum = std::max(0.0f, content_value - viewport_value);
    offset = std::clamp(offset, 0.0f, maximum);
    apply();
  }

 private:
  void refresh_layout() {
    if (context == nullptr || viewport == 0 || content == 0) {
      return;
    }
    const client::Result<wy_rect> viewport_rect =
        client::Component::view(*context, viewport).layout();
    const client::Result<wy_rect> content_rect =
        client::Component::view(*context, content).layout();
    if (viewport_rect.ok() && content_rect.ok()) {
      sync_layout(horizontal ? viewport_rect.value().w : viewport_rect.value().h,
                  horizontal ? content_rect.value().w : content_rect.value().h);
    }
  }

  float thumb_extent() const {
    if (viewport_extent <= 0.0f) {
      return 0.0f;
    }
    const float ratio = viewport_extent / std::max(content_extent, 1.0f);
    const float minimum = std::min(detail::kScrollbarMinThumbExtent, viewport_extent);
    return std::clamp(viewport_extent * ratio, minimum, viewport_extent);
  }

  float thumb_travel() const { return std::max(0.0f, viewport_extent - thumb_extent()); }

  float thumb_start() const {
    if (maximum <= 0.0f) {
      return 0.0f;
    }
    return thumb_travel() * std::clamp(offset / maximum, 0.0f, 1.0f);
  }

  float offset_for_thumb_start(float start) const {
    const float travel = thumb_travel();
    if (maximum <= 0.0f || travel <= 0.0f) {
      return 0.0f;
    }
    const float fraction = std::clamp(start / travel, 0.0f, 1.0f);
    return fraction * maximum;
  }

  bool dragging_ = false;
  bool indicators_visible_ = false;
  float drag_grab_ = 0.0f;
};

// A client-owned scroll viewport: generic Component + overflow clip + transform
// + wheel handling + a Chrome-like client-drawn scrollbar thumb. Native
// ScrollArea/Scrollbar are creatable in core; this client composition remains
// for client-owned styling and scroll behavior. The optional horizontal flag
// switches to row content, horizontal translation, active-axis extents and a
// bottom scrollbar with identical geometry and colors.
class ScrollView {
 public:
  explicit ScrollView(Element& parent, float height = 0.0f, client::Style viewport_style = {},
                      bool horizontal = false)
      : ui_(&parent.ui()),
        viewport_(parent, make_viewport_style(std::move(viewport_style), height)),
        content_(make_content(viewport_, horizontal)) {
    state_ = std::make_shared<ScrollState>();
    state_->context = &ui_->context();
    state_->horizontal = horizontal;
    state_->viewport = viewport_.handle();
    state_->content = content_->handle();
    state_->content_base = content_->style();

    client::Style track_style;
    if (horizontal) {
      track_style.absolute()
          .left(0.0f)
          .bottom(0.0f)
          .width_percent(100.0f)
          .height(detail::kScrollbarThickness)
          .radius(detail::kScrollbarThumbRadius)
          .background(client::transparent())
          .z_index(19);
    } else {
      track_style.absolute()
          .right(0.0f)
          .top(0.0f)
          .width(detail::kScrollbarThickness)
          .height_percent(100.0f)
          .radius(detail::kScrollbarThumbRadius)
          .background(client::transparent())
          .z_index(19);
    }
    track_ = std::make_unique<Container>(viewport_, track_style);
    state_->track = track_->handle();

    client::Style thumb_style;
    thumb_style.absolute()
        .radius(detail::kScrollbarThumbRadius)
        .background(detail::kScrollbarThumb)
        .z_index(20);
    if (horizontal) {
      thumb_style.left(0.0f)
          .bottom(0.0f)
          .width(detail::kScrollbarMinThumbExtent)
          .height(detail::kScrollbarThickness);
    } else {
      thumb_style.right(0.0f)
          .top(0.0f)
          .width(detail::kScrollbarThickness)
          .height(detail::kScrollbarMinThumbExtent);
    }
    state_->thumb_base = thumb_style;
    thumb_ = std::make_unique<Container>(viewport_, thumb_style);
    state_->thumb = thumb_->handle();
    track_->visible(false);
    thumb_->visible(false);
    ui_->register_scroll(viewport_.handle(), state_);
  }

  ScrollView(const ScrollView&) = delete;
  ScrollView& operator=(const ScrollView&) = delete;

  ~ScrollView() {
    if (ui_ != nullptr) {
      ui_->unregister_scroll(viewport_.handle());
    }
  }

  Element& viewport() { return viewport_; }
  Element& content() { return *content_; }
  Element& thumb() { return *thumb_; }
  Element& track() { return *track_; }

  ScrollView& sync() {
    if (!viewport_.valid() || !content_->valid()) {
      return *this;
    }
    // Content style changes are not required to invalidate layout, so keep the
    // base snapshot current without copying the whole style record when equal.
    const client::Style& content_style = content_->style();
    if (std::memcmp(&content_style.wy(), &state_->content_base.wy(), sizeof(wy_style)) != 0) {
      state_->content_base = content_style;
    }
    // Node geometry only changes when a layout pass runs. Skip the two C ABI
    // layout queries once this viewport's last layout pass is known to still be
    // current; scroll offsets still apply immediately through apply().
    uint64_t layout_passes = 0;
    bool have_layout_passes = false;
    const client::Result<wy_scale_info> scale = ui_->context().scale_info();
    if (scale.ok()) {
      layout_passes = scale.value().layout_passes;
      have_layout_passes = true;
      if (state_->synced_layout_valid_ && layout_passes == state_->synced_layout_passes_) {
        return *this;
      }
    }
    const client::Result<wy_rect> viewport_rect = viewport_.layout();
    const client::Result<wy_rect> content_rect = content_->layout();
    if (viewport_rect.ok() && content_rect.ok()) {
      state_->sync_layout(state_->horizontal ? viewport_rect.value().w : viewport_rect.value().h,
                          state_->horizontal ? content_rect.value().w : content_rect.value().h);
      if (have_layout_passes) {
        state_->synced_layout_passes_ = layout_passes;
        state_->synced_layout_valid_ = true;
      }
    }
    return *this;
  }

  ScrollView& scroll_to(float offset) {
    state_->set_offset(offset);
    return *this;
  }

  float offset() const { return state_->offset; }
  float maximum() const { return state_->maximum; }

 private:
  static client::Style make_viewport_style(client::Style style, float height) {
    if (height > 0.0f) {
      style.height(height);
    }
    style.overflow(client::Overflow::kHidden).flex_shrink(0.0f);
    return style;
  }

  static client::Style content_style(bool horizontal) {
    client::Style style;
    if (horizontal) {
      // A horizontal strip keeps the viewport height but grows to the sum of
      // its children instead of stretching to the viewport width.
      style.height_percent(100.0f)
          .display(client::Display::kRow)
          .align_items(client::Align::kStretch)
          .align_self(client::Align::kStart)
          .flex_shrink(0.0f);
    } else {
      style.width_percent(100.0f)
          .display(client::Display::kColumn)
          .align_items(client::Align::kStretch)
          .flex_shrink(0.0f);
    }
    return style;
  }

  static std::unique_ptr<Element> make_content(Element& viewport, bool horizontal) {
    if (horizontal) {
      return std::make_unique<Row>(viewport, content_style(true));
    }
    return std::make_unique<Column>(viewport, content_style(false));
  }

  UiContext* ui_ = nullptr;
  Container viewport_;
  std::unique_ptr<Element> content_;
  std::unique_ptr<Container> track_;
  std::unique_ptr<Container> thumb_;
  std::shared_ptr<ScrollState> state_;
};

class Fragment {
 public:
  virtual ~Fragment() = default;
  virtual void build(Element& parent) = 0;
  void mount(Element& parent) { build(parent); }
};

class FunctionFragment final : public Fragment {
 public:
  explicit FunctionFragment(std::function<void(Element&)> body) : body_(std::move(body)) {}
  void build(Element& parent) override {
    if (body_) {
      body_(parent);
    }
  }

 private:
  std::function<void(Element&)> body_;
};

}  // namespace wenyi::ui
