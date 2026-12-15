// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Thin client facade over a scene root (window root or context root).
//
// The UI framework uses Scene for root style, root focus and typed root event
// subscriptions. It never calls raw C node setters or node event hooks.

#include <cstdint>
#include <utility>

#include "wenyi/client/component.hpp"
#include "wenyi/client/context.hpp"
#include "wenyi/client/status.hpp"
#include "wenyi/client/style.hpp"

namespace wenyi::client {

class Scene {
 public:
  Scene() = default;

  static Scene from_handle(Context& context, wy_component root) {
    Scene scene;
    scene.context_ = &context;
    scene.root_ = root;
    return scene;
  }

  static Scene context_root(Context& context) {
    return from_handle(context, wy_context_root(context.native_handle()));
  }

  bool valid() const { return context_ != nullptr && root_ != 0; }
  explicit operator bool() const { return valid(); }
  wy_component handle() const { return root_; }
  Context* context() const { return context_; }

  Result<void> set_style(const Style& style) {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    return root_component().set_style(style);
  }

  Result<void> focus(bool focused = true) {
    if (!valid()) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    return root_component().set_focus(focused);
  }

  template <typename F>
  Result<Subscription> on_pointer(F&& callback) {
    return root_component().on_pointer(std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_key(F&& callback) {
    return root_component().on_key(std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_wheel(F&& callback) {
    return root_component().on_wheel(std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_text(F&& callback) {
    return root_component().on_text(std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_ime(F&& callback) {
    return root_component().on_ime(std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_focus(F&& callback) {
    return root_component().on_focus(std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_drag(F&& callback) {
    return root_component().on_drag(std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_gesture(F&& callback) {
    return root_component().on_gesture(std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_a11y_action(F&& callback) {
    return root_component().on_a11y_action(std::forward<F>(callback));
  }

  template <typename F>
  Result<Subscription> on_animation_completed(F&& callback) {
    return root_component().on_animation_completed(std::forward<F>(callback));
  }

 private:
  Component root_component() const {
    return valid() ? Component::view(*context_, root_) : Component{};
  }

  Context* context_ = nullptr;
  wy_component root_ = 0;
};

}  // namespace wenyi::client
