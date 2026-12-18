// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Per-window UI runtime: root handle, keyboard shortcuts and client-owned
// scroll composition hooks.

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "wenyi/client/client.hpp"
#include "wenyi/client/scene.hpp"
#include "wenyi/wenyi.h"

namespace wenyi::ui {

class ScrollHook {
 public:
  virtual ~ScrollHook() = default;
  virtual bool wheel(float delta_y) = 0;

  // Pointer hooks are routed by UiContext so a drag that leaves the viewport
  // still reaches the hook that captured it. `target` is the event target, not
  // necessarily the viewport, and positions are scene coordinates.
  virtual bool pointer_down(const client::PointerEvent& event) {
    (void)event;
    return false;
  }
  virtual bool pointer_move(const client::PointerEvent& event) {
    (void)event;
    return false;
  }
  virtual bool pointer_up(const client::PointerEvent& event) {
    (void)event;
    return false;
  }
  virtual void pointer_cancel() {}
};

class UiContext {
 public:
  using KeyHandler = std::function<bool(const client::KeyEvent&)>;

  UiContext(client::Context& context, client::Component root, client::App* runtime = nullptr)
      : context_(&context),
        root_(std::move(root)),
        runtime_(runtime),
        scene_(client::Scene::from_handle(context, root_.handle())) {
    if (!root_.valid()) {
      fail(client::Status(WY_ERR_INVALID_HANDLE), "UiContext root");
      return;
    }
    client::Result<client::Subscription> keys =
        scene_.on_key([this](const client::KeyInputEvent& event) { return HandleKey(event); });
    if (!keys.ok()) {
      fail(keys.status(), "UiContext root key subscription");
      return;
    }
    key_subscription_ = std::move(keys).value();

    client::Result<client::Subscription> wheels =
        scene_.on_wheel([this](const client::WheelEvent& event) { return HandleWheel(event); });
    if (!wheels.ok()) {
      fail(wheels.status(), "UiContext root wheel subscription");
      return;
    }
    wheel_subscription_ = std::move(wheels).value();

    client::Result<client::Subscription> pointers = scene_.on_pointer(
        [this](const client::PointerEvent& event) { return HandlePointer(event); });
    if (!pointers.ok()) {
      fail(pointers.status(), "UiContext root pointer subscription");
      return;
    }
    pointer_subscription_ = std::move(pointers).value();
  }

  UiContext(const UiContext&) = delete;
  UiContext& operator=(const UiContext&) = delete;

  client::Context& context() { return *context_; }
  const client::Context& context() const { return *context_; }
  client::App* runtime() { return runtime_; }
  const client::App* runtime() const { return runtime_; }
  client::Component& root() { return root_; }
  const client::Component& root() const { return root_; }

  void set_root_style(const client::Style& style) {
    if (root_.valid()) {
      report(scene_.set_style(style), "UiContext root style");
    }
  }

  void focus_root() {
    if (root_.valid()) {
      report(scene_.focus(true), "UiContext root focus");
    }
  }

  void request_frame() { context_->request_frame(); }

  // Binds the native window used for real pointer capture during a scrollbar
  // thumb drag. Headless contexts leave this null; client drag routing still
  // works inside the scene without platform capture.
  void set_native_window(wy_window* window) { native_window_ = window; }

  uint64_t add_key_handler(KeyHandler handler) {
    const uint64_t id = next_handler_id_++;
    key_handlers_.push_back(KeyHandlerEntry{id, std::move(handler)});
    return id;
  }

  void remove_key_handler(uint64_t id) {
    for (auto it = key_handlers_.begin(); it != key_handlers_.end(); ++it) {
      if (it->id == id) {
        key_handlers_.erase(it);
        return;
      }
    }
  }

  // Registers a client-owned scroll viewport. The hook is owned by the
  // ScrollView, not by UiContext; stale entries are ignored.
  void register_scroll(wy_component viewport, std::shared_ptr<ScrollHook> hook) {
    scrolls_[viewport] = std::move(hook);
  }

  void unregister_scroll(wy_component viewport) { scrolls_.erase(viewport); }

  bool ok() const { return failure_status_.ok(); }
  const client::Status& failure_status() const { return failure_status_; }
  const std::string& failure_operation() const { return failure_operation_; }
  const std::string& failure_message() const { return failure_message_; }

  void report(client::Status status, std::string operation) {
    if (status.ok() || !failure_status_.ok()) {
      return;
    }
    fail(status, std::move(operation));
  }

  void report(const client::Result<void>& result, std::string operation) {
    if (!result.ok()) {
      report(result.status(), std::move(operation));
    }
  }

  void pump_posted() { context_->pump_posted(); }

 private:
  struct KeyHandlerEntry {
    uint64_t id = 0;
    KeyHandler handler;
  };

  bool HandleKey(const client::KeyInputEvent& event) {
    // The root sees capture and bubble phases for focused descendants. Act
    // once, on the target/bubble pass, so shortcuts do not run twice.
    if (event.capture_phase() || !event.raw_input() ||
        event.event_id != WY_COMPONENT_EVENT_KEY_DOWN) {
      return false;
    }
    for (auto it = key_handlers_.rbegin(); it != key_handlers_.rend(); ++it) {
      if (!it->handler) {
        continue;
      }
      try {
        if (it->handler(event)) {
          return true;
        }
      } catch (...) {
        return true;
      }
    }
    return false;
  }

  bool HandlePointer(const client::PointerEvent& event) {
    if (event.capture_phase() || !event.raw_input()) {
      return false;
    }
    switch (event.event_id) {
      case WY_COMPONENT_EVENT_POINTER_DOWN: {
        // A release outside the scene has no hit target, so no pointer-up
        // component event reaches this router. Dropping stale capture on the
        // next press prevents a previous drag from pinning the pointer.
        if (std::shared_ptr<ScrollHook> stale = active_pointer_hook_.lock()) {
          stale->pointer_cancel();
        }
        active_pointer_hook_.reset();
        active_pointer_id_ = -1;
        SetPointerCapture(false);

        const bool primary = event.button == 1 || event.pointer_type == WY_POINTER_TYPE_TOUCH ||
                             event.pointer_type == WY_POINTER_TYPE_PEN;
        if (!primary) {
          return false;
        }
        wy_component cursor = event.target != 0 ? event.target : root_.handle();
        for (uint32_t depth = 0; depth < 256 && cursor != 0; ++depth) {
          auto found = scrolls_.find(cursor);
          if (found != scrolls_.end()) {
            std::shared_ptr<ScrollHook> hook = found->second.lock();
            if (!hook) {
              scrolls_.erase(found);
              return false;
            }
            if (hook->pointer_down(event)) {
              active_pointer_hook_ = std::move(hook);
              active_pointer_id_ = event.pointer_id;
              SetPointerCapture(true);
              return true;
            }
          }
          wy_component_info info{};
          info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
          if (wy_component_get_info(context_->native_handle(), cursor, &info) != WY_OK) {
            return false;
          }
          cursor = info.parent;
        }
        return false;
      }
      case WY_COMPONENT_EVENT_POINTER_MOVE:
      case WY_COMPONENT_EVENT_POINTER_UP:
      case WY_COMPONENT_EVENT_POINTER_CANCEL: {
        std::shared_ptr<ScrollHook> hook = active_pointer_hook_.lock();
        if (!hook) {
          active_pointer_hook_.reset();
          active_pointer_id_ = -1;
          SetPointerCapture(false);
          return false;
        }
        if (event.pointer_id != active_pointer_id_) {
          return false;
        }
        if (event.event_id == WY_COMPONENT_EVENT_POINTER_MOVE) {
          return hook->pointer_move(event);
        }
        if (event.event_id == WY_COMPONENT_EVENT_POINTER_UP) {
          hook->pointer_up(event);
        } else {
          hook->pointer_cancel();
        }
        active_pointer_hook_.reset();
        active_pointer_id_ = -1;
        SetPointerCapture(false);
        return true;
      }
      default:
        return false;
    }
  }

  void SetPointerCapture(bool enabled) {
    if (native_window_ != nullptr) {
      wy_window_set_pointer_capture(native_window_, enabled ? 1 : 0);
    }
  }

  bool HandleWheel(const client::WheelEvent& event) {
    if (event.capture_phase() || !event.raw_input()) {
      return false;
    }
    wy_component cursor = event.target != 0 ? event.target : root_.handle();
    for (uint32_t depth = 0; depth < 256 && cursor != 0; ++depth) {
      auto found = scrolls_.find(cursor);
      if (found != scrolls_.end()) {
        std::shared_ptr<ScrollHook> hook = found->second.lock();
        if (!hook) {
          scrolls_.erase(found);
        } else if (hook->wheel(event.delta_y != 0.0f ? event.delta_y : event.delta_x)) {
          return true;
        }
      }
      wy_component_info info{};
      info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
      if (wy_component_get_info(context_->native_handle(), cursor, &info) != WY_OK) {
        return false;
      }
      cursor = info.parent;
    }
    return false;
  }

  void fail(client::Status status, std::string operation) {
    failure_status_ = status;
    failure_operation_ = std::move(operation);
    failure_message_ = context_->error().message;
  }

  client::Context* context_ = nullptr;
  client::Component root_;
  client::App* runtime_ = nullptr;
  client::Scene scene_;
  client::Subscription key_subscription_;
  client::Subscription wheel_subscription_;
  client::Subscription pointer_subscription_;
  std::vector<KeyHandlerEntry> key_handlers_;
  std::unordered_map<wy_component, std::weak_ptr<ScrollHook>> scrolls_;
  std::weak_ptr<ScrollHook> active_pointer_hook_;
  int32_t active_pointer_id_ = -1;
  wy_window* native_window_ = nullptr;
  uint64_t next_handler_id_ = 1;
  client::Status failure_status_;
  std::string failure_operation_;
  std::string failure_message_;
};

}  // namespace wenyi::ui
