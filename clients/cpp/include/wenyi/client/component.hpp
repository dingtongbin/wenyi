// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// RAII component handle and typed event subscriptions over wy_component_*.
//
// Component owns its handle by default. A Component::view() is a non-owning
// handle used by the retained UI tree, where the native scene owns children.
// Subscriptions unsubscribe in their destructor and check the target component
// before touching the core, so a component may be destroyed first. Components
// and subscriptions must be destroyed on the owner thread before their Context.

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "wenyi/client/context.hpp"
#include "wenyi/client/events.hpp"
#include "wenyi/client/status.hpp"
#include "wenyi/client/style.hpp"
#include "wenyi/client/types.hpp"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace wenyi::client {

namespace detail {

template <typename F>
int32_t WY_CALL ComponentCallbackThunk(void* user, const wy_component_event* event) {
  auto* callback = static_cast<F*>(user);
  if (callback == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  try {
    if constexpr (std::is_void_v<std::invoke_result_t<F&, const ComponentEvent&>>) {
      (*callback)(ComponentEvent::from(*event));
      return WY_EVENT_CONTINUE;
    } else {
      return static_cast<int32_t>((*callback)(ComponentEvent::from(*event)));
    }
  } catch (...) {
    // Exceptions must never cross the C ABI. The event is stopped and the
    // core records the structured component error.
    return WY_EVENT_STOP;
  }
}

template <typename Event, typename F>
int32_t WY_CALL TypedComponentCallbackThunk(void* user, const wy_component_event* event) {
  auto* callback = static_cast<F*>(user);
  if (callback == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  try {
    const Event typed = Event::from(*event);
    using Return = std::invoke_result_t<F&, const Event&>;
    if constexpr (std::is_void_v<Return>) {
      (*callback)(typed);
      return WY_EVENT_CONTINUE;
    } else {
      return static_cast<int32_t>((*callback)(typed));
    }
  } catch (...) {
    // Exceptions must never cross the C ABI. The event is stopped and the
    // core records the structured component error.
    return WY_EVENT_STOP;
  }
}

template <typename F>
void DestroyCallback(void* user) {
  delete static_cast<F*>(user);
}

}  // namespace detail

class Subscription {
 public:
  Subscription() = default;
  Subscription(Context* context, wy_component target, wy_subscription subscription, void* user,
               void (*destroy)(void*))
      : context_(context),
        target_(target),
        subscription_(subscription),
        user_(user),
        destroy_(destroy) {}

  Subscription(const Subscription&) = delete;
  Subscription& operator=(const Subscription&) = delete;

  Subscription(Subscription&& other) noexcept
      : context_(other.context_),
        target_(other.target_),
        subscription_(other.subscription_),
        user_(other.user_),
        destroy_(other.destroy_) {
    other.context_ = nullptr;
    other.target_ = 0;
    other.subscription_ = 0;
    other.user_ = nullptr;
    other.destroy_ = nullptr;
  }

  Subscription& operator=(Subscription&& other) noexcept {
    if (this != &other) {
      reset();
      context_ = other.context_;
      target_ = other.target_;
      subscription_ = other.subscription_;
      user_ = other.user_;
      destroy_ = other.destroy_;
      other.context_ = nullptr;
      other.target_ = 0;
      other.subscription_ = 0;
      other.user_ = nullptr;
      other.destroy_ = nullptr;
    }
    return *this;
  }

  ~Subscription() { reset(); }

  bool active() const {
    if (context_ == nullptr || target_ == 0 || subscription_ == 0) {
      return false;
    }
    return wy_component_is_valid(context_->native_handle(), target_) != 0;
  }
  wy_subscription handle() const { return subscription_; }
  wy_component target() const { return target_; }

  void reset() {
    bool callback_safe_to_free = true;
    if (context_ != nullptr && target_ != 0 && subscription_ != 0) {
      if (!context_->is_owner_thread()) {
        // Touching the owner-thread subscription table from another thread
        // would race. Retain the callback storage rather than leave the core
        // with a dangling user pointer; the UI contract requires owner-thread
        // teardown.
        callback_safe_to_free = false;
      } else if (wy_component_is_valid(context_->native_handle(), target_) != 0) {
        (void)wy_component_unsubscribe(context_->native_handle(), subscription_);
      }
    }
    if (callback_safe_to_free && destroy_ != nullptr && user_ != nullptr) {
      destroy_(user_);
    }
    context_ = nullptr;
    target_ = 0;
    subscription_ = 0;
    user_ = nullptr;
    destroy_ = nullptr;
  }

  // Releases the subscription without unsubscribing. The C runtime will keep
  // the callback alive until component/context destruction; callers that use
  // this must own the callback storage themselves. Provided for completeness.
  wy_subscription release() {
    const wy_subscription result = subscription_;
    context_ = nullptr;
    target_ = 0;
    subscription_ = 0;
    user_ = nullptr;
    destroy_ = nullptr;
    return result;
  }

 private:
  Context* context_ = nullptr;
  wy_component target_ = 0;
  wy_subscription subscription_ = 0;
  void* user_ = nullptr;
  void (*destroy_)(void*) = nullptr;
};

struct ComponentInfo {
  uint32_t type_id = 0;
  uint32_t node_kind = 0;
  uint32_t flags = 0;
  uint32_t state = 0;
  wy_component parent = 0;
  wy_window* window = nullptr;
  uint64_t stable_id = 0;
  uint32_t child_count = 0;
  uint32_t index = 0;
};

struct SlotInfo {
  uint32_t id = 0;
  std::string name;
  wy_component child = 0;
};

class Component {
 public:
  Component() = default;

  static Component view(Context& context, wy_component handle) {
    return Component(&context, handle, false);
  }

  static Result<Component> create(Context& context, const wy_component_desc& desc,
                                  bool owning = true) {
    wy_component handle = 0;
    const wy_status status = wy_component_create(context.native_handle(), &desc, &handle);
    if (status != WY_OK) {
      return Result<Component>(Status(status), context.error());
    }
    return Result<Component>(Component(&context, handle, owning));
  }

  // A generic Component host with no native type-specific behavior. Used for
  // client-owned composition (panels, scrollbars, a11y layers).
  static Result<Component> create_generic(Context& context, wy_component parent,
                                          const Style& style) {
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_COMPONENT;
    desc.parent = parent;
    desc.style = &style.wy();
    return create(context, desc, false);
  }

  // A Canvas node is a public immediate-drawing escape hatch, not a UI box.
  static Component create_canvas(Context& context, wy_component parent, const Style& style) {
    wy_canvas_desc desc{};
    wy_canvas_desc_init(&desc, sizeof(desc));
    desc.style = style.wy();
    const wy_component node = wy_canvas_create(context.native_handle(), parent, &desc);
    return node == 0 ? Component{} : Component::view(context, node);
  }

  Component(const Component&) = delete;
  Component& operator=(const Component&) = delete;

  Component(Component&& other) noexcept
      : context_(other.context_), handle_(other.handle_), owns_(other.owns_) {
    other.context_ = nullptr;
    other.handle_ = 0;
    other.owns_ = false;
  }

  Component& operator=(Component&& other) noexcept {
    if (this != &other) {
      reset();
      context_ = other.context_;
      handle_ = other.handle_;
      owns_ = other.owns_;
      other.context_ = nullptr;
      other.handle_ = 0;
      other.owns_ = false;
    }
    return *this;
  }

  ~Component() {
    if (owns_) {
      reset();
    }
  }

  bool valid() const {
    return context_ != nullptr && handle_ != 0 &&
           wy_component_is_valid(context_->native_handle(), handle_) != 0;
  }

  explicit operator bool() const { return valid(); }
  wy_component handle() const { return handle_; }
  Context* context() const { return context_; }

  // Explicit destroy works for owning and view handles. It is safe to call
  // more than once; a stale handle is ignored.
  Result<void> destroy() {
    if (!valid()) {
      handle_ = 0;
      return success();
    }
    const wy_status status = wy_component_destroy(context_->native_handle(), handle_);
    handle_ = 0;
    if (status != WY_OK) {
      return Result<void>(Status(status), context_->error());
    }
    return success();
  }

  // Detaches ownership without destroying the native component.
  wy_component release() {
    const wy_component result = handle_;
    handle_ = 0;
    owns_ = false;
    return result;
  }

  Result<void> set(uint32_t property, const wy_value& value) {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status = wy_component_set(context_->native_handle(), handle_, property, &value);
    return status == WY_OK ? success() : Result<void>(Status(status), context_->error());
  }

  Result<void> set_i64(uint32_t property, int64_t value) {
    return set(property, wy_value_i64(value));
  }
  Result<void> set_u64(uint32_t property, uint64_t value) {
    return set(property, wy_value_u64(value));
  }
  Result<void> set_bool(uint32_t property, bool value) {
    return set(property, wy_value_bool(value ? 1 : 0));
  }
  Result<void> set_f64(uint32_t property, double value) {
    return set(property, wy_value_f64(value));
  }
  Result<void> set_str(uint32_t property, std::string_view text) {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status = wy_component_set_str(context_->native_handle(), handle_, property,
                                                  text.data(), static_cast<uint32_t>(text.size()));
    return status == WY_OK ? success() : Result<void>(Status(status), context_->error());
  }
  Result<void> set_color(uint32_t property, Color color) {
    wy_value value = wy_value_zero();
    value.kind = WY_VALUE_COLOR;
    value.color = color.to_wy();
    return set(property, value);
  }

  Result<void> set_handle(uint32_t property, uint64_t handle) {
    return set(property, wy_value_handle(handle));
  }

  Result<wy_value> get(uint32_t property) {
    if (!valid()) {
      return Result<wy_value>(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_value value = wy_value_zero();
    const wy_status status = wy_component_get(context_->native_handle(), handle_, property, &value);
    if (status != WY_OK) {
      return Result<wy_value>(Status(status), context_->error());
    }
    return Result<wy_value>(value);
  }

  Result<std::string> get_str(uint32_t property) {
    if (!valid()) {
      return Result<std::string>(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_str value{};
    const wy_status status =
        wy_component_get_str(context_->native_handle(), handle_, property, &value);
    if (status != WY_OK) {
      return Result<std::string>(Status(status), context_->error());
    }
    return Result<std::string>(to_string(value));
  }

  Result<ComponentInfo> info() {
    if (!valid()) {
      return Result<ComponentInfo>(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_component_info raw{};
    raw.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    const wy_status status = wy_component_get_info(context_->native_handle(), handle_, &raw);
    if (status != WY_OK) {
      return Result<ComponentInfo>(Status(status), context_->error());
    }
    ComponentInfo result;
    result.type_id = raw.type_id;
    result.node_kind = raw.node_kind;
    result.flags = raw.flags;
    result.state = raw.state;
    result.parent = raw.parent;
    result.window = raw.window;
    result.stable_id = raw.stable_id;
    result.child_count = raw.child_count;
    result.index = raw.index;
    return Result<ComponentInfo>(result);
  }

  bool is_self_or_descendant(wy_component ancestor) const {
    if (!valid() || ancestor == 0) {
      return false;
    }
    wy_component cursor = handle_;
    for (uint32_t depth = 0; depth < 256 && cursor != 0; ++depth) {
      if (cursor == ancestor) {
        return true;
      }
      wy_component_info raw{};
      raw.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
      if (wy_component_get_info(context_->native_handle(), cursor, &raw) != WY_OK) {
        return false;
      }
      cursor = raw.parent;
    }
    return false;
  }

  Result<void> set_style(const Style& style) {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status =
        wy_component_set_style(context_->native_handle(), handle_, &style.wy());
    return status == WY_OK ? success() : Result<void>(Status(status), context_->error());
  }

  Result<Style> get_style() {
    if (!valid()) {
      return Result<Style>(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_style raw{};
    raw.struct_size = static_cast<uint32_t>(sizeof(wy_style));
    const wy_status status = wy_component_get_style(context_->native_handle(), handle_, &raw);
    if (status != WY_OK) {
      return Result<Style>(Status(status), context_->error());
    }
    return Result<Style>(Style::from_wy(raw));
  }

  Result<void> set_state_style(uint32_t state, const Style& style) {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status =
        wy_component_set_state_style(context_->native_handle(), handle_, state, &style.wy());
    return status == WY_OK ? success() : Result<void>(Status(status), context_->error());
  }

  Result<void> clear_state_style(uint32_t state) {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status =
        wy_component_clear_state_style(context_->native_handle(), handle_, state);
    return status == WY_OK ? success() : Result<void>(Status(status), context_->error());
  }

  Result<void> set_text_style(const TextStyle& style) {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status =
        wy_component_set_text_style(context_->native_handle(), handle_, &style.wy());
    return status == WY_OK ? success() : Result<void>(Status(status), context_->error());
  }

  Result<TextStyle> get_text_style() {
    if (!valid()) {
      return Result<TextStyle>(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_text_style raw{};
    raw.struct_size = static_cast<uint32_t>(sizeof(wy_text_style));
    const wy_status status = wy_component_get_text_style(context_->native_handle(), handle_, &raw);
    if (status != WY_OK) {
      return Result<TextStyle>(Status(status), context_->error());
    }
    return Result<TextStyle>(TextStyle::from_wy(raw));
  }

  Result<void> set_a11y(A11yRole role, std::string_view name, std::string_view description = {},
                        uint32_t flags = 0) {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_a11y_info raw{};
    raw.struct_size = static_cast<uint32_t>(sizeof(raw));
    raw.role = static_cast<int32_t>(role);
    raw.flags = flags;
    const std::string name_copy(name);
    const std::string description_copy(description);
    raw.name = name_copy.empty() ? nullptr : name_copy.c_str();
    raw.description = description_copy.empty() ? nullptr : description_copy.c_str();
    return set_a11y_info(raw);
  }

  Result<void> set_a11y_info(const wy_a11y_info& info) {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_a11y_info raw = info;
    raw.struct_size = static_cast<uint32_t>(sizeof(raw));
    const wy_status status = wy_component_set_a11y(context_->native_handle(), handle_, &raw);
    return status == WY_OK ? success() : Result<void>(Status(status), context_->error());
  }

  Result<wy_a11y_relations> a11y_relations() {
    wy_a11y_relations relations{};
    bool captured = false;
    std::pair<wy_a11y_relations*, bool*> capture{&relations, &captured};
    const Result<void> result = query(
        WY_QUERY_A11Y_RELATIONS, nullptr, 0,
        [](void* user, const wy_query_item* item) -> wy_status {
          if (item == nullptr || item->data == nullptr ||
              item->data_size < sizeof(wy_a11y_relations)) {
            return WY_QUERY_STOP;
          }
          auto* output = static_cast<std::pair<wy_a11y_relations*, bool*>*>(user);
          *output->first = *static_cast<const wy_a11y_relations*>(item->data);
          *output->second = true;
          return WY_QUERY_STOP;
        },
        &capture);
    if (!result.ok()) {
      return Result<wy_a11y_relations>(result.status(), result.error());
    }
    if (!captured) {
      return Result<wy_a11y_relations>(Status(WY_ERR_INVALID_STATE));
    }
    return Result<wy_a11y_relations>(relations);
  }

  Result<void> set_a11y_labelled_by(wy_component target) {
    return set_handle(WY_PROP_A11Y_LABELLED_BY, target);
  }
  Result<void> set_a11y_described_by(wy_component target) {
    return set_handle(WY_PROP_A11Y_DESCRIBED_BY, target);
  }
  Result<void> set_a11y_controls(wy_component target) {
    return set_handle(WY_PROP_A11Y_CONTROLS, target);
  }
  Result<void> set_a11y_owns(wy_component target) { return set_handle(WY_PROP_A11Y_OWNS, target); }
  Result<void> set_a11y_active_descendant(wy_component target) {
    return set_handle(WY_PROP_A11Y_ACTIVE_DESCENDANT, target);
  }
  Result<void> set_description(std::string_view text) { return set_str(WY_PROP_DESCRIPTION, text); }
  Result<void> set_invalid(bool value) { return set_bool(WY_PROP_INVALID, value); }
  Result<void> set_required(bool value) { return set_bool(WY_PROP_REQUIRED, value); }

  Result<void> set_visible(bool value) { return set_bool(WY_PROP_VISIBLE, value); }
  Result<void> set_enabled(bool value) { return set_bool(WY_PROP_ENABLED, value); }
  // FocusNode dispatches focus-in/out to public node hooks. WY_PROP_FOCUSED is
  // still queryable and remains the component state bit.
  Result<void> set_focus(bool value) {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    if (value) {
      Result<wy_value> focused = invoke(WY_ACTION_FOCUS);
      return focused.ok() ? success() : Result<void>(focused.status(), focused.error());
    }
    const wy_component root = context_->root_handle();
    if (root == 0 || root == handle_) {
      return success();
    }
    // Move focus to the scene root. FocusNode dispatches focus-out to this
    // component through the public node event route and leaves the root focused.
    Result<wy_value> focused = Component::view(*context_, root).invoke(WY_ACTION_FOCUS);
    return focused.ok() ? success() : Result<void>(focused.status(), focused.error());
  }
  Result<void> set_focusable(bool value) { return set_bool(WY_PROP_FOCUSABLE, value); }

  Result<bool> get_bool(uint32_t property) {
    Result<wy_value> value = get(property);
    if (!value.ok()) {
      return Result<bool>(value.status(), value.error());
    }
    return Result<bool>(value.value().u64 != 0);
  }

  Result<int64_t> get_i64(uint32_t property) {
    Result<wy_value> value = get(property);
    if (!value.ok()) {
      return Result<int64_t>(value.status(), value.error());
    }
    const wy_value& raw = value.value();
    switch (raw.kind) {
      case WY_VALUE_I64:
      case WY_VALUE_INDEX:
      case WY_VALUE_DURATION_MS:
        return Result<int64_t>(raw.i64);
      case WY_VALUE_U64:
      case WY_VALUE_BOOL:
        return Result<int64_t>(static_cast<int64_t>(raw.u64));
      case WY_VALUE_F64:
        return Result<int64_t>(static_cast<int64_t>(raw.f64));
      default:
        return Result<int64_t>(Status(WY_ERR_INVALID_ARGUMENT));
    }
  }

  Result<uint64_t> get_u64(uint32_t property) {
    Result<wy_value> value = get(property);
    if (!value.ok()) {
      return Result<uint64_t>(value.status(), value.error());
    }
    const wy_value& raw = value.value();
    switch (raw.kind) {
      case WY_VALUE_U64:
      case WY_VALUE_BOOL:
        return Result<uint64_t>(raw.u64);
      case WY_VALUE_I64:
      case WY_VALUE_INDEX:
      case WY_VALUE_DURATION_MS:
        if (raw.i64 < 0) {
          return Result<uint64_t>(Status(WY_ERR_INVALID_ARGUMENT));
        }
        return Result<uint64_t>(static_cast<uint64_t>(raw.i64));
      default:
        return Result<uint64_t>(Status(WY_ERR_INVALID_ARGUMENT));
    }
  }

  Result<double> get_f64(uint32_t property) {
    Result<wy_value> value = get(property);
    if (!value.ok()) {
      return Result<double>(value.status(), value.error());
    }
    const wy_value& raw = value.value();
    switch (raw.kind) {
      case WY_VALUE_F64:
        return Result<double>(raw.f64);
      case WY_VALUE_I64:
      case WY_VALUE_INDEX:
      case WY_VALUE_DURATION_MS:
        return Result<double>(static_cast<double>(raw.i64));
      case WY_VALUE_U64:
      case WY_VALUE_BOOL:
        return Result<double>(static_cast<double>(raw.u64));
      default:
        return Result<double>(Status(WY_ERR_INVALID_ARGUMENT));
    }
  }

  Result<wy_component> get_handle(uint32_t property) {
    Result<wy_value> value = get(property);
    if (!value.ok()) {
      return Result<wy_component>(value.status(), value.error());
    }
    if (value.value().kind != WY_VALUE_HANDLE) {
      return Result<wy_component>(Status(WY_ERR_INVALID_ARGUMENT));
    }
    return Result<wy_component>(value.value().handle);
  }

  Result<void> set_data_provider(const wy_data_provider* provider) {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status =
        wy_component_set_data_provider(context_->native_handle(), handle_, provider);
    return status == WY_OK ? success() : Result<void>(Status(status), context_->error());
  }

  Result<wy_data_provider> get_data_provider() {
    if (!valid()) {
      return Result<wy_data_provider>(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_data_provider provider{};
    provider.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
    const wy_status status =
        wy_component_get_data_provider(context_->native_handle(), handle_, &provider);
    if (status != WY_OK) {
      return Result<wy_data_provider>(Status(status), context_->error());
    }
    return Result<wy_data_provider>(provider);
  }

  Result<void> notify_data(uint32_t start, uint32_t count) {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status =
        wy_component_notify_data(context_->native_handle(), handle_, start, count);
    return status == WY_OK ? success() : Result<void>(Status(status), context_->error());
  }

  Result<void> query(uint32_t query_id, const wy_value* args, uint32_t argc, wy_query_fn callback,
                     void* user) {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status = wy_component_query(context_->native_handle(), handle_, query_id, args,
                                                argc, callback, user);
    return status == WY_OK ? success() : Result<void>(Status(status), context_->error());
  }

  Result<std::vector<SlotInfo>> slots() {
    std::vector<SlotInfo> result;
    const client::Result<void> queried = query(
        WY_QUERY_SLOTS, nullptr, 0,
        [](void* user, const wy_query_item* item) -> wy_status {
          auto* slots = static_cast<std::vector<SlotInfo>*>(user);
          if (slots == nullptr || item == nullptr || item->data == nullptr) {
            return WY_QUERY_STOP;
          }
          const auto* slot = static_cast<const wy_slot*>(item->data);
          SlotInfo info;
          info.id = slot->slot_id;
          info.name = to_string(slot->name);
          info.child = slot->child;
          slots->push_back(std::move(info));
          return WY_OK;
        },
        &result);
    if (!queried.ok()) {
      return Result<std::vector<SlotInfo>>(queried.status(), queried.error());
    }
    return Result<std::vector<SlotInfo>>(std::move(result));
  }

  Result<wy_rect> layout() {
    if (!valid()) {
      return Result<wy_rect>(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_rect rect{};
    const wy_status status = wy_component_query(
        context_->native_handle(), handle_, WY_QUERY_LAYOUT, nullptr, 0,
        [](void* user, const wy_query_item* item) -> wy_status {
          auto* output = static_cast<wy_rect*>(user);
          *output = item->value.rect;
          return WY_OK;
        },
        &rect);
    if (status != WY_OK) {
      return Result<wy_rect>(Status(status), context_->error());
    }
    return Result<wy_rect>(rect);
  }

  Result<void> set_parent(wy_component parent, uint32_t index = static_cast<uint32_t>(-1)) {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status =
        wy_component_set_parent(context_->native_handle(), handle_, parent, index);
    return status == WY_OK ? success() : Result<void>(Status(status), context_->error());
  }

  Result<void> slot_attach(int64_t slot_id, wy_component child = 0, std::string_view name = {}) {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const char* name_data = name.empty() ? "" : name.data();
    wy_value args[3] = {wy_value_i64(slot_id), wy_value_handle(child),
                        wy_value_str(name_data, static_cast<uint32_t>(name.size()))};
    const wy_status status = wy_component_invoke(context_->native_handle(), handle_,
                                                 WY_ACTION_SLOT_ATTACH, args, 3, nullptr);
    return status == WY_OK ? success() : Result<void>(Status(status), context_->error());
  }

  Result<void> slot_detach(int64_t slot_id) {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_value arg = wy_value_i64(slot_id);
    const wy_status status = wy_component_invoke(context_->native_handle(), handle_,
                                                 WY_ACTION_SLOT_DETACH, &arg, 1, nullptr);
    return status == WY_OK ? success() : Result<void>(Status(status), context_->error());
  }

  Result<void> slot_clear() {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status = wy_component_invoke(context_->native_handle(), handle_,
                                                 WY_ACTION_SLOT_CLEAR, nullptr, 0, nullptr);
    return status == WY_OK ? success() : Result<void>(Status(status), context_->error());
  }

  Result<wy_value> invoke(uint32_t action, const wy_value* args = nullptr, uint32_t argc = 0) {
    if (!valid()) {
      return Result<wy_value>(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_value result = wy_value_zero();
    const wy_status status =
        wy_component_invoke(context_->native_handle(), handle_, action, args, argc, &result);
    if (status != WY_OK) {
      return Result<wy_value>(Status(status), context_->error());
    }
    return Result<wy_value>(result);
  }

  Result<void> activate() {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status = wy_component_invoke_activate(context_->native_handle(), handle_);
    return status == WY_OK ? success() : Result<void>(Status(status), context_->error());
  }

  Result<void> attach_trigger(wy_component trigger) {
    return as_void(invoke_handle(WY_ACTION_ATTACH_TRIGGER, trigger));
  }

  Result<void> detach_trigger() { return as_void(invoke(WY_ACTION_DETACH_TRIGGER)); }

  Result<wy_component> trigger() { return get_handle(WY_PROP_TRIGGER); }

  // FocusScope composite/roving-focus/selection helpers.
  Result<wy_composite_state> composite_state() {
    wy_composite_state state{};
    bool captured = false;
    std::pair<wy_composite_state*, bool*> capture{&state, &captured};
    const Result<void> result = query(
        WY_QUERY_COMPOSITE_STATE, nullptr, 0,
        [](void* user, const wy_query_item* item) -> wy_status {
          if (item == nullptr || item->data == nullptr ||
              item->data_size < sizeof(wy_composite_state)) {
            return WY_QUERY_STOP;
          }
          auto* output = static_cast<std::pair<wy_composite_state*, bool*>*>(user);
          *output->first = *static_cast<const wy_composite_state*>(item->data);
          *output->second = true;
          return WY_QUERY_STOP;
        },
        &capture);
    if (!result.ok()) {
      return Result<wy_composite_state>(result.status(), result.error());
    }
    if (!captured) {
      return Result<wy_composite_state>(Status(WY_ERR_INVALID_STATE));
    }
    return Result<wy_composite_state>(state);
  }

  Result<wy_composite_item> composite_item(int64_t index) {
    wy_composite_item record{};
    bool captured = false;
    std::pair<wy_composite_item*, bool*> capture{&record, &captured};
    const wy_value arg = wy_value_i64(index);
    const Result<void> result = query(
        WY_QUERY_COMPOSITE_ITEM, &arg, 1,
        [](void* user, const wy_query_item* item) -> wy_status {
          if (item == nullptr || item->data == nullptr ||
              item->data_size < sizeof(wy_composite_item)) {
            return WY_QUERY_STOP;
          }
          auto* output = static_cast<std::pair<wy_composite_item*, bool*>*>(user);
          *output->first = *static_cast<const wy_composite_item*>(item->data);
          *output->second = true;
          return WY_QUERY_STOP;
        },
        &capture);
    if (!result.ok()) {
      return Result<wy_composite_item>(result.status(), result.error());
    }
    if (!captured) {
      return Result<wy_composite_item>(Status(WY_ERR_INVALID_STATE));
    }
    return Result<wy_composite_item>(record);
  }

  Result<void> composite_set_active(int64_t index, bool focus = true) {
    wy_value args[2] = {wy_value_i64(index), wy_value_bool(focus ? 1 : 0)};
    return as_void(invoke(WY_ACTION_COMPOSITE_SET_ACTIVE, args, 2));
  }
  Result<void> composite_home() { return as_void(invoke(WY_ACTION_COMPOSITE_HOME)); }
  Result<void> composite_end() { return as_void(invoke(WY_ACTION_COMPOSITE_END)); }
  Result<void> composite_page_up() { return as_void(invoke(WY_ACTION_COMPOSITE_PAGE_UP)); }
  Result<void> composite_page_down() { return as_void(invoke(WY_ACTION_COMPOSITE_PAGE_DOWN)); }
  Result<void> composite_typeahead(std::string_view text) {
    return as_void(invoke_str(WY_ACTION_COMPOSITE_TYPEAHEAD, text));
  }
  Result<void> composite_select(int64_t index, int64_t mode = 0) {
    wy_value args[2] = {wy_value_i64(index), wy_value_i64(mode)};
    return as_void(invoke(WY_ACTION_COMPOSITE_SELECT, args, 2));
  }
  Result<void> composite_select_all() { return as_void(invoke(WY_ACTION_COMPOSITE_SELECT_ALL)); }
  Result<void> composite_clear_selection() { return as_void(invoke(WY_ACTION_CLEAR_SELECTION)); }

  // Generic component presence lifecycle helpers.
  Result<wy_presence_state> presence_state() {
    wy_presence_state state{};
    bool captured = false;
    std::pair<wy_presence_state*, bool*> capture{&state, &captured};
    const Result<void> result = query(
        WY_QUERY_PRESENCE, nullptr, 0,
        [](void* user, const wy_query_item* item) -> wy_status {
          if (item == nullptr || item->data == nullptr ||
              item->data_size < sizeof(wy_presence_state)) {
            return WY_QUERY_STOP;
          }
          auto* output = static_cast<std::pair<wy_presence_state*, bool*>*>(user);
          *output->first = *static_cast<const wy_presence_state*>(item->data);
          *output->second = true;
          return WY_QUERY_STOP;
        },
        &capture);
    if (!result.ok()) {
      return Result<wy_presence_state>(result.status(), result.error());
    }
    if (!captured) {
      return Result<wy_presence_state>(Status(WY_ERR_INVALID_STATE));
    }
    return Result<wy_presence_state>(state);
  }
  Result<void> presence_show() { return as_void(invoke(WY_ACTION_PRESENCE_SHOW)); }
  Result<void> presence_hide() { return as_void(invoke(WY_ACTION_PRESENCE_HIDE)); }

  Result<wy_value> invoke_i64(uint32_t action, int64_t value) {
    const wy_value argument = wy_value_i64(value);
    return invoke(action, &argument, 1);
  }

  Result<wy_value> invoke_f64(uint32_t action, double value) {
    const wy_value argument = wy_value_f64(value);
    return invoke(action, &argument, 1);
  }

  Result<wy_value> invoke_str(uint32_t action, std::string_view text) {
    const wy_value argument = wy_value_str(text.data(), static_cast<uint32_t>(text.size()));
    return invoke(action, &argument, 1);
  }

  Result<wy_value> invoke_handle(uint32_t action, uint64_t handle) {
    const wy_value argument = wy_value_handle(handle);
    return invoke(action, &argument, 1);
  }

  Result<void> as_void(Result<wy_value> result) const {
    return result.ok() ? success() : Result<void>(result.status(), result.error());
  }

  template <typename F>
  Result<Subscription> subscribe(uint64_t class_mask, uint32_t event_id, F&& callback) {
    if (!valid()) {
      return Result<Subscription>(Status(WY_ERR_INVALID_HANDLE));
    }
    using Holder = std::decay_t<F>;
    auto holder = std::make_unique<Holder>(std::forward<F>(callback));
    wy_subscription subscription = 0;
    const wy_status status = wy_component_subscribe(
        context_->native_handle(), handle_, class_mask, event_id,
        &detail::ComponentCallbackThunk<Holder>, holder.get(), &subscription);
    if (status != WY_OK) {
      return Result<Subscription>(Status(status), context_->error());
    }
    Holder* user = holder.release();
    return Result<Subscription>(
        Subscription(context_, handle_, subscription, user, &detail::DestroyCallback<Holder>));
  }

  template <typename F>
  Result<Subscription> on_activated(F&& callback) {
    return subscribe(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_ACTIVATION), WY_EVENT_ACTIVATED,
                     std::forward<F>(callback));
  }

  // Typed raw-input subscriptions. A component subscription sees capture,
  // target and bubble phases for events in its subtree; callbacks that should
  // act once typically ignore capture_phase().
  template <typename F>
  Result<Subscription> on_pointer(F&& callback) {
    return subscribe_typed<PointerEvent>(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_INPUT_POINTER), 0,
                                         std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_key(F&& callback) {
    return subscribe_typed<KeyInputEvent>(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_INPUT_KEY), 0,
                                          std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_wheel(F&& callback) {
    return subscribe_typed<WheelEvent>(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_INPUT_POINTER),
                                       WY_COMPONENT_EVENT_WHEEL, std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_text(F&& callback) {
    return subscribe_typed<TextEvent>(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_INPUT_TEXT),
                                      WY_COMPONENT_EVENT_TEXT_INPUT, std::forward<F>(callback));
  }

  // Matches the core helper: the complete INPUT_TEXT class, including commit,
  // editing and candidate events. Callers distinguish them with event_id.
  template <typename F>
  Result<Subscription> on_ime(F&& callback) {
    return subscribe_typed<ImeEvent>(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_INPUT_TEXT), 0,
                                     std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_focus(F&& callback) {
    return subscribe_typed<FocusEvent>(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_FOCUS),
                                       WY_EVENT_FOCUS_CHANGED, std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_drag(F&& callback) {
    return subscribe_typed<DragEvent>(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_DRAG_DROP), 0,
                                      std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_gesture(F&& callback) {
    return subscribe_typed<GestureEvent>(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_GESTURE), 0,
                                         std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_a11y_action(F&& callback) {
    // A11Y_ACTION is class-scoped but is not listed in every type contract, so
    // subscribe to the class and let the typed view expose the action payload.
    return subscribe_typed<A11yEvent>(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_A11Y), 0,
                                      std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_animation_completed(F&& callback) {
    return subscribe_typed<AnimationCompletedEvent>(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE),
                                                    WY_COMPONENT_EVENT_ANIMATION_COMPLETED,
                                                    std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_composite_active_changed(F&& callback) {
    return subscribe_typed<ComponentEvent>(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_FOCUS),
                                           WY_EVENT_COMPOSITE_ACTIVE_CHANGED,
                                           std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_composite_selection_changed(F&& callback) {
    return subscribe_typed<ComponentEvent>(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_SELECTION),
                                           WY_EVENT_COMPOSITE_SELECTION_CHANGED,
                                           std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_presence_phase_changed(F&& callback) {
    return subscribe_typed<ComponentEvent>(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE),
                                           WY_EVENT_PRESENCE_PHASE_CHANGED,
                                           std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_presence_enter_completed(F&& callback) {
    return subscribe_typed<ComponentEvent>(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE),
                                           WY_EVENT_PRESENCE_ENTER_COMPLETED,
                                           std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_presence_exit_completed(F&& callback) {
    return subscribe_typed<ComponentEvent>(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE),
                                           WY_EVENT_PRESENCE_EXIT_COMPLETED,
                                           std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_slot_changed(F&& callback) {
    return subscribe_typed<ComponentEvent>(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE),
                                           WY_EVENT_SLOT_CHANGED, std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_invalid_changed(F&& callback) {
    return subscribe_typed<ComponentEvent>(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_VALUE),
                                           WY_EVENT_INVALID_CHANGED, std::forward<F>(callback));
  }

  // Compatibility alias for the committed text-input event. The callback now
  // receives the typed TextEvent view.
  template <typename F>
  Result<Subscription> on_text_input(F&& callback) {
    return on_text(std::forward<F>(callback));
  }

 private:
  template <typename Event, typename F>
  Result<Subscription> subscribe_typed(uint64_t class_mask, uint32_t event_id, F&& callback) {
    if (!valid()) {
      return Result<Subscription>(Status(WY_ERR_INVALID_HANDLE));
    }
    using Holder = std::decay_t<F>;
    auto holder = std::make_unique<Holder>(std::forward<F>(callback));
    wy_subscription subscription = 0;
    const wy_status status = wy_component_subscribe(
        context_->native_handle(), handle_, class_mask, event_id,
        &detail::TypedComponentCallbackThunk<Event, Holder>, holder.get(), &subscription);
    if (status != WY_OK) {
      return Result<Subscription>(Status(status), context_->error());
    }
    Holder* user = holder.release();
    return Result<Subscription>(
        Subscription(context_, handle_, subscription, user, &detail::DestroyCallback<Holder>));
  }

  Component(Context* context, wy_component handle, bool owns)
      : context_(context), handle_(handle), owns_(owns) {}

  void reset() {
    if (valid()) {
      wy_component_destroy(context_->native_handle(), handle_);
    }
    handle_ = 0;
    owns_ = false;
  }

  Context* context_ = nullptr;
  wy_component handle_ = 0;
  bool owns_ = false;
};

}  // namespace wenyi::client
