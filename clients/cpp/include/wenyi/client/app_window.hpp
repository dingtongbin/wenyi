// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Typed C++17 wrappers for the runtime window registry, in-process typed
// message bus, asynchronous requests and owner-thread tasks/timers in
// wenyi_app.h. All callbacks run on the owner thread and catch C++ exceptions
// before returning to C.

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "wenyi/client/app_runtime.hpp"
#include "wenyi/client/status.hpp"
#include "wenyi/client/window.hpp"
#include "wenyi/wenyi_app.h"

namespace wenyi::client {

class WindowRouter;

enum class AppWindowState : uint32_t {
  kOpen = WY_APP_WINDOW_STATE_OPEN,
  kCloseRequested = WY_APP_WINDOW_STATE_CLOSE_REQUESTED,
};

struct AppWindowDesc {
  uint64_t id = 0;
  AppWindowId parent = 0;
  bool modal = false;
  wy_window* native_window = nullptr;
  std::string name;
};

struct AppWindowInfo {
  AppWindowState state = AppWindowState::kOpen;
  AppWindowId window = 0;
  AppWindowId parent = 0;
  bool modal = false;
  bool focused = false;
  bool native_attached = false;
  uint32_t page_stack_size = 0;
  uint32_t page_stack_index = 0;
  uint64_t focus_requests = 0;
  uint64_t close_requests = 0;
  uint64_t native_parent_forwards = 0;
  uint64_t native_modal_forwards = 0;
};

namespace detail {

using MessageCallback = std::function<void(AppWindowId, AppWindowId, MessageId,
                                           const Value*)>;
using MessageRequestCallback = std::function<void(AppWindowId, AppWindowId, MessageId,
                                                   RequestId, const Value*)>;
using MessageReplyCallback = std::function<void(RequestId, Status, const Value*)>;
using TaskCallback = std::function<void()>;
using ClockCallback = std::function<uint64_t()>;

inline void WY_CALL MessageThunk(void* user, wy_app_window sender, wy_app_window target,
                                 wy_app_message message, const wy_value* payload) {
  auto* callback = static_cast<MessageCallback*>(user);
  if (callback == nullptr || !*callback) {
    return;
  }
  try {
    Value wrapped;
    const Value* typed = nullptr;
    if (payload != nullptr) {
      wrapped = Value::borrowed(*payload);
      typed = &wrapped;
    }
    (*callback)(sender, target, message, typed);
  } catch (...) {
  }
}

inline void WY_CALL MessageRequestThunk(void* user, wy_app_window sender,
                                        wy_app_window target, wy_app_message message,
                                        wy_app_request request, const wy_value* payload) {
  auto* callback = static_cast<MessageRequestCallback*>(user);
  if (callback == nullptr || !*callback) {
    return;
  }
  try {
    Value wrapped;
    const Value* typed = nullptr;
    if (payload != nullptr) {
      wrapped = Value::borrowed(*payload);
      typed = &wrapped;
    }
    (*callback)(sender, target, message, request, typed);
  } catch (...) {
  }
}

inline void WY_CALL MessageReplyThunk(void* user, wy_app_request request, wy_status status,
                                      const wy_value* payload) {
  auto* callback = static_cast<MessageReplyCallback*>(user);
  if (callback == nullptr || !*callback) {
    return;
  }
  try {
    Value wrapped;
    const Value* typed = nullptr;
    if (payload != nullptr) {
      wrapped = Value::borrowed(*payload);
      typed = &wrapped;
    }
    (*callback)(request, Status(status), typed);
  } catch (...) {
  }
}

inline void WY_CALL TaskThunk(void* user) {
  auto* callback = static_cast<TaskCallback*>(user);
  if (callback == nullptr || !*callback) {
    return;
  }
  try {
    (*callback)();
  } catch (...) {
  }
}

inline uint64_t WY_CALL ClockThunk(void* user) {
  auto* callback = static_cast<ClockCallback*>(user);
  if (callback == nullptr || !*callback) {
    return 0;
  }
  try {
    return (*callback)();
  } catch (...) {
    return 0;
  }
}

}  // namespace detail

class MessageSubscription {
 public:
  MessageSubscription() = default;
  MessageSubscription(const MessageSubscription&) = delete;
  MessageSubscription& operator=(const MessageSubscription&) = delete;

  MessageSubscription(MessageSubscription&& other) noexcept
      : app_(other.app_),
        id_(other.id_),
        alive_(std::move(other.alive_)),
        user_(other.user_),
        cleanup_(std::move(other.cleanup_)),
        arena_(std::move(other.arena_)) {
    other.app_ = nullptr;
    other.id_ = 0;
    other.user_ = nullptr;
  }

  MessageSubscription& operator=(MessageSubscription&& other) noexcept {
    if (this != &other) {
      reset();
      app_ = other.app_;
      id_ = other.id_;
      alive_ = std::move(other.alive_);
      user_ = other.user_;
      cleanup_ = std::move(other.cleanup_);
      arena_ = std::move(other.arena_);
      other.app_ = nullptr;
      other.id_ = 0;
      other.user_ = nullptr;
    }
    return *this;
  }

  ~MessageSubscription() { reset(); }

  MessageSubscriptionId id() const { return id_; }
  bool active() const { return id_ != 0 && alive_ && *alive_; }
  void reset();

 private:
  friend class MessageBus;
  MessageSubscription(wy_app* app, MessageSubscriptionId id, std::shared_ptr<bool> alive,
                      void* user, std::function<void()> cleanup,
                      detail::CallbackArena arena)
      : app_(app),
        id_(id),
        alive_(std::move(alive)),
        user_(user),
        cleanup_(std::move(cleanup)),
        arena_(std::move(arena)) {}

  wy_app* app_ = nullptr;
  MessageSubscriptionId id_ = 0;
  std::shared_ptr<bool> alive_;
  void* user_ = nullptr;
  std::function<void()> cleanup_;
  detail::CallbackArena arena_;
};

class AppWindow {
 public:
  AppWindow() = default;

  AppWindowId id() const { return id_; }
  bool valid() const { return app_ != nullptr && id_ != 0; }
  explicit operator bool() const { return valid(); }

  Result<AppWindowInfo> info() const;
  Result<void> unregister();
  Result<void> set_native(Window* native_window);
  Result<void> set_native_handle(wy_window* native_window);
  Result<void> set_parent(AppWindowId parent, bool modal);
  Result<void> request_focus();
  Result<void> request_close();
  Result<void> cancel_close();
  Result<void> sync_native();
  WindowRouter router() const;

 private:
  friend class WindowRegistry;
  friend class WindowRouter;
  AppWindow(wy_app* app, detail::CallbackArena arena, AppWindowId id)
      : app_(app), arena_(std::move(arena)), id_(id) {}

  wy_app* app_ = nullptr;
  detail::CallbackArena arena_;
  AppWindowId id_ = 0;
};

class WindowRegistry {
 public:
  WindowRegistry() = default;

  Result<AppWindow> register_window(const AppWindowDesc& desc);
  Result<void> unregister(AppWindowId window);
  Result<uint32_t> count() const;
  Result<AppWindow> at(uint32_t index) const;
  Result<AppWindow> find(AppWindowId window) const;

 private:
  friend class App;
  WindowRegistry(wy_app* app, detail::CallbackArena arena)
      : app_(app), arena_(std::move(arena)) {}

  wy_app* app_ = nullptr;
  detail::CallbackArena arena_;
};

class MessageBus {
 public:
  MessageBus() = default;

  Result<void> send(AppWindowId sender, AppWindowId target, MessageId message,
                    const Value* payload = nullptr);
  Result<void> broadcast(AppWindowId sender, MessageId message,
                         const Value* payload = nullptr);
  Result<MessageSubscription> subscribe(AppWindowId window, MessageId message,
                                        std::function<void(AppWindowId, AppWindowId,
                                                            MessageId, const Value*)>
                                            callback);
  Result<void> unsubscribe(MessageSubscriptionId subscription);
  Result<uint32_t> pump(uint32_t max_messages);
  Result<RequestId> request(AppWindowId sender, AppWindowId target, MessageId message,
                            const Value* payload,
                            std::function<void(RequestId, Status, const Value*)> reply);
  Result<void> reply(RequestId request, Status status, const Value* payload = nullptr);
  Result<void> cancel_request(RequestId request);
  Result<MessageSubscription> subscribe_requests(
      AppWindowId window, MessageId message,
      std::function<void(AppWindowId, AppWindowId, MessageId, RequestId, const Value*)>
          callback);

 private:
  friend class App;
  MessageBus(wy_app* app, detail::CallbackArena arena)
      : app_(app), arena_(std::move(arena)) {}

  wy_app* app_ = nullptr;
  detail::CallbackArena arena_;
};

class TaskQueue {
 public:
  TaskQueue() = default;

  Result<TaskId> post(std::function<void()> task);
  Result<TaskId> post_for_window(AppWindowId window, std::function<void()> task);
  Result<TaskId> post_after(AppWindowId window, uint64_t delay_ns,
                            std::function<void()> task);
  Result<TaskId> post_for_page(PageId page, uint64_t delay_ns, std::function<void()> task);
  Result<void> cancel(TaskId task);
  Result<uint32_t> pump(uint32_t max_tasks);
  uint64_t now_ns() const;
  Result<void> set_clock(std::function<uint64_t()> clock);
  Result<void> clear_clock();

 private:
  friend class App;
  TaskQueue(wy_app* app, detail::CallbackArena arena)
      : app_(app), arena_(std::move(arena)) {}

  wy_app* app_ = nullptr;
  detail::CallbackArena arena_;
};

inline TaskQueue App::tasks() const { return TaskQueue(app_, arena_); }
inline WindowRegistry App::windows() const { return WindowRegistry(app_, arena_); }
inline MessageBus App::messages() const { return MessageBus(app_, arena_); }

inline void MessageSubscription::reset() {
  if (alive_) {
    *alive_ = false;
  }
  if (id_ != 0 && app_ != nullptr) {
    const wy_status status = wy_app_message_unsubscribe(app_, id_);
    if (status == WY_OK) {
      if (cleanup_) {
        cleanup_();
      }
    } else {
      detail::RetainCallback(arena_, std::move(cleanup_));
    }
  } else if (cleanup_) {
    cleanup_();
  }
  cleanup_ = nullptr;
  user_ = nullptr;
  id_ = 0;
  alive_.reset();
  app_ = nullptr;
}

inline Result<AppWindowInfo> AppWindow::info() const {
  if (app_ == nullptr || id_ == 0) {
    return Result<AppWindowInfo>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_window_info raw{};
  raw.struct_size = WY_APP_WINDOW_INFO_MIN_SIZE;
  const wy_status status = wy_app_window_get_info(app_, id_, &raw);
  if (status != WY_OK) {
    return detail::Fail<AppWindowInfo>(app_, status, "wy_app_window_get_info");
  }
  AppWindowInfo info;
  info.state = raw.state == WY_APP_WINDOW_STATE_CLOSE_REQUESTED
                   ? AppWindowState::kCloseRequested
                   : AppWindowState::kOpen;
  info.window = raw.window;
  info.parent = raw.parent;
  info.modal = raw.modal != 0;
  info.focused = raw.focused != 0;
  info.native_attached = raw.native_attached != 0;
  info.page_stack_size = raw.page_stack_size;
  info.page_stack_index = raw.page_stack_index;
  info.focus_requests = raw.focus_requests;
  info.close_requests = raw.close_requests;
  info.native_parent_forwards = raw.native_parent_forwards;
  info.native_modal_forwards = raw.native_modal_forwards;
  return Result<AppWindowInfo>(info);
}

inline Result<void> AppWindow::unregister() {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_window_unregister(app_, id_);
  if (status == WY_OK || status == WY_ERR_INVALID_HANDLE) {
    id_ = 0;
  }
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_window_unregister");
  }
  return success();
}

inline Result<void> AppWindow::set_native(Window* native_window) {
  return set_native_handle(native_window == nullptr ? nullptr
                                                    : native_window->native_handle());
}

inline Result<void> AppWindow::set_native_handle(wy_window* native_window) {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_window_set_native(app_, id_, native_window);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_window_set_native");
  }
  return success();
}

inline Result<void> AppWindow::set_parent(AppWindowId parent, bool modal) {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status =
      wy_app_window_set_parent(app_, id_, parent, modal ? 1u : 0u);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_window_set_parent");
  }
  return success();
}

inline Result<void> AppWindow::request_focus() {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_window_request_focus(app_, id_);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_window_request_focus");
  }
  return success();
}

inline Result<void> AppWindow::request_close() {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_window_request_close(app_, id_);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_window_request_close");
  }
  return success();
}

inline Result<void> AppWindow::cancel_close() {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_window_cancel_close(app_, id_);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_window_cancel_close");
  }
  return success();
}

inline Result<void> AppWindow::sync_native() {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_window_sync_native(app_, id_);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_window_sync_native");
  }
  return success();
}

inline Result<AppWindow> WindowRegistry::register_window(const AppWindowDesc& desc) {
  if (app_ == nullptr) {
    return Result<AppWindow>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_window_desc raw{};
  raw.struct_size = WY_APP_WINDOW_DESC_MIN_SIZE;
  raw.id = desc.id;
  raw.parent = desc.parent;
  raw.modal = desc.modal ? 1u : 0u;
  raw.native_window = desc.native_window;
  raw.name = borrowed(desc.name);
  wy_app_window window = 0;
  const wy_status status = wy_app_window_register(app_, &raw, &window);
  if (status != WY_OK) {
    return detail::Fail<AppWindow>(app_, status, "wy_app_window_register");
  }
  return Result<AppWindow>(AppWindow(app_, arena_, window));
}

inline Result<void> WindowRegistry::unregister(AppWindowId window) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_window_unregister(app_, window);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_window_unregister");
  }
  return success();
}

inline Result<uint32_t> WindowRegistry::count() const {
  if (app_ == nullptr) {
    return Result<uint32_t>(Status(WY_ERR_INVALID_HANDLE));
  }
  uint32_t count = 0;
  const wy_status status = wy_app_window_count(app_, &count);
  if (status != WY_OK) {
    return detail::Fail<uint32_t>(app_, status, "wy_app_window_count");
  }
  return Result<uint32_t>(count);
}

inline Result<AppWindow> WindowRegistry::at(uint32_t index) const {
  if (app_ == nullptr) {
    return Result<AppWindow>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_window window = 0;
  const wy_status status = wy_app_window_at(app_, index, &window);
  if (status != WY_OK) {
    return detail::Fail<AppWindow>(app_, status, "wy_app_window_at");
  }
  return Result<AppWindow>(AppWindow(app_, arena_, window));
}

inline Result<AppWindow> WindowRegistry::find(AppWindowId window) const {
  if (app_ == nullptr) {
    return Result<AppWindow>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_window_info info{};
  info.struct_size = WY_APP_WINDOW_INFO_MIN_SIZE;
  const wy_status status = wy_app_window_get_info(app_, window, &info);
  if (status != WY_OK) {
    return detail::Fail<AppWindow>(app_, status, "wy_app_window_get_info");
  }
  return Result<AppWindow>(AppWindow(app_, arena_, window));
}

inline Result<void> MessageBus::send(AppWindowId sender, AppWindowId target,
                                     MessageId message, const Value* payload) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_value* raw = payload == nullptr ? nullptr : &payload->raw();
  const wy_status status = wy_app_message_send(app_, sender, target, message, raw);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_message_send");
  }
  return success();
}

inline Result<void> MessageBus::broadcast(AppWindowId sender, MessageId message,
                                          const Value* payload) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_value* raw = payload == nullptr ? nullptr : &payload->raw();
  const wy_status status = wy_app_message_broadcast(app_, sender, message, raw);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_message_broadcast");
  }
  return success();
}

inline Result<MessageSubscription> MessageBus::subscribe(
    AppWindowId window, MessageId message,
    std::function<void(AppWindowId, AppWindowId, MessageId, const Value*)> callback) {
  if (app_ == nullptr) {
    return Result<MessageSubscription>(Status(WY_ERR_INVALID_HANDLE));
  }
  if (!callback) {
    return Result<MessageSubscription>(Status(WY_ERR_INVALID_ARGUMENT));
  }
  auto alive = std::make_shared<bool>(true);
  auto* holder = new detail::MessageCallback(
      [alive, callback = std::move(callback)](
          AppWindowId sender, AppWindowId target, MessageId id, const Value* payload) mutable {
        if (alive && *alive && callback) {
          callback(sender, target, id, payload);
        }
      });
  wy_app_message_subscription_desc raw{};
  raw.struct_size = WY_APP_MESSAGE_SUBSCRIPTION_DESC_MIN_SIZE;
  raw.window = window;
  raw.message = message;
  raw.callback = &detail::MessageThunk;
  raw.user = holder;
  wy_app_message_subscription subscription = 0;
  const wy_status status = wy_app_message_subscribe(app_, &raw, &subscription);
  if (status != WY_OK) {
    delete holder;
    return detail::Fail<MessageSubscription>(app_, status, "wy_app_message_subscribe");
  }
  return Result<MessageSubscription>(MessageSubscription(
      app_, subscription, std::move(alive), holder, [holder]() { delete holder; }, arena_));
}

inline Result<void> MessageBus::unsubscribe(MessageSubscriptionId subscription) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_message_unsubscribe(app_, subscription);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_message_unsubscribe");
  }
  return success();
}

inline Result<uint32_t> MessageBus::pump(uint32_t max_messages) {
  if (app_ == nullptr) {
    return Result<uint32_t>(Status(WY_ERR_INVALID_HANDLE));
  }
  uint32_t delivered = 0;
  const wy_status status = wy_app_pump_messages(app_, max_messages, &delivered);
  if (status != WY_OK) {
    return detail::Fail<uint32_t>(app_, status, "wy_app_pump_messages");
  }
  return Result<uint32_t>(delivered);
}

inline Result<RequestId> MessageBus::request(
    AppWindowId sender, AppWindowId target, MessageId message, const Value* payload,
    std::function<void(RequestId, Status, const Value*)> reply) {
  if (app_ == nullptr) {
    return Result<RequestId>(Status(WY_ERR_INVALID_HANDLE));
  }
  if (!reply) {
    return Result<RequestId>(Status(WY_ERR_INVALID_ARGUMENT));
  }
  auto* holder = new detail::MessageReplyCallback(std::move(reply));
  wy_app_message_request_desc raw{};
  raw.struct_size = WY_APP_MESSAGE_REQUEST_DESC_MIN_SIZE;
  raw.sender = sender;
  raw.target = target;
  raw.message = message;
  raw.payload = payload == nullptr ? nullptr : &payload->raw();
  raw.reply = &detail::MessageReplyThunk;
  raw.user = holder;
  wy_app_request request = 0;
  const wy_status status = wy_app_message_request(app_, &raw, &request);
  if (status != WY_OK) {
    delete holder;
    return detail::Fail<RequestId>(app_, status, "wy_app_message_request");
  }
  detail::RetainHolder(arena_, holder);
  return Result<RequestId>(request);
}

inline Result<void> MessageBus::reply(RequestId request, Status status,
                                      const Value* payload) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_value* raw = payload == nullptr ? nullptr : &payload->raw();
  const wy_status result = wy_app_message_reply(app_, request, status.code(), raw);
  if (result != WY_OK) {
    return detail::FailVoid(app_, result, "wy_app_message_reply");
  }
  return success();
}

inline Result<void> MessageBus::cancel_request(RequestId request) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_message_cancel_request(app_, request);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_message_cancel_request");
  }
  return success();
}

inline Result<MessageSubscription> MessageBus::subscribe_requests(
    AppWindowId window, MessageId message,
    std::function<void(AppWindowId, AppWindowId, MessageId, RequestId, const Value*)>
        callback) {
  if (app_ == nullptr) {
    return Result<MessageSubscription>(Status(WY_ERR_INVALID_HANDLE));
  }
  if (!callback) {
    return Result<MessageSubscription>(Status(WY_ERR_INVALID_ARGUMENT));
  }
  auto alive = std::make_shared<bool>(true);
  auto* holder = new detail::MessageRequestCallback(
      [alive, callback = std::move(callback)](
          AppWindowId sender, AppWindowId target, MessageId id, RequestId request,
          const Value* payload) mutable {
        if (alive && *alive && callback) {
          callback(sender, target, id, request, payload);
        }
      });
  wy_app_message_request_subscription_desc raw{};
  raw.struct_size = WY_APP_MESSAGE_REQUEST_SUBSCRIPTION_DESC_MIN_SIZE;
  raw.window = window;
  raw.message = message;
  raw.callback = &detail::MessageRequestThunk;
  raw.user = holder;
  wy_app_message_subscription subscription = 0;
  const wy_status status = wy_app_message_subscribe_requests(app_, &raw, &subscription);
  if (status != WY_OK) {
    delete holder;
    return detail::Fail<MessageSubscription>(app_, status,
                                            "wy_app_message_subscribe_requests");
  }
  return Result<MessageSubscription>(MessageSubscription(
      app_, subscription, std::move(alive), holder, [holder]() { delete holder; }, arena_));
}

inline Result<TaskId> TaskQueue::post(std::function<void()> task) {
  if (app_ == nullptr) {
    return Result<TaskId>(Status(WY_ERR_INVALID_HANDLE));
  }
  if (!task) {
    return Result<TaskId>(Status(WY_ERR_INVALID_ARGUMENT));
  }
  auto* holder = new detail::TaskCallback(std::move(task));
  wy_app_task id = 0;
  const wy_status status = wy_app_post_task(app_, &detail::TaskThunk, holder, &id);
  if (status != WY_OK) {
    delete holder;
    return detail::Fail<TaskId>(app_, status, "wy_app_post_task");
  }
  detail::RetainHolder(arena_, holder);
  return Result<TaskId>(id);
}

inline Result<TaskId> TaskQueue::post_for_window(AppWindowId window,
                                                 std::function<void()> task) {
  if (app_ == nullptr) {
    return Result<TaskId>(Status(WY_ERR_INVALID_HANDLE));
  }
  if (!task) {
    return Result<TaskId>(Status(WY_ERR_INVALID_ARGUMENT));
  }
  auto* holder = new detail::TaskCallback(std::move(task));
  wy_app_task id = 0;
  const wy_status status =
      wy_app_post_task_for_window(app_, window, &detail::TaskThunk, holder, &id);
  if (status != WY_OK) {
    delete holder;
    return detail::Fail<TaskId>(app_, status, "wy_app_post_task_for_window");
  }
  detail::RetainHolder(arena_, holder);
  return Result<TaskId>(id);
}

inline Result<TaskId> TaskQueue::post_after(AppWindowId window, uint64_t delay_ns,
                                            std::function<void()> task) {
  if (app_ == nullptr) {
    return Result<TaskId>(Status(WY_ERR_INVALID_HANDLE));
  }
  if (!task) {
    return Result<TaskId>(Status(WY_ERR_INVALID_ARGUMENT));
  }
  auto* holder = new detail::TaskCallback(std::move(task));
  wy_app_task id = 0;
  const wy_status status =
      wy_app_post_task_after(app_, window, delay_ns, &detail::TaskThunk, holder, &id);
  if (status != WY_OK) {
    delete holder;
    return detail::Fail<TaskId>(app_, status, "wy_app_post_task_after");
  }
  detail::RetainHolder(arena_, holder);
  return Result<TaskId>(id);
}

inline Result<TaskId> TaskQueue::post_for_page(PageId page, uint64_t delay_ns,
                                               std::function<void()> task) {
  if (app_ == nullptr) {
    return Result<TaskId>(Status(WY_ERR_INVALID_HANDLE));
  }
  if (!task) {
    return Result<TaskId>(Status(WY_ERR_INVALID_ARGUMENT));
  }
  auto* holder = new detail::TaskCallback(std::move(task));
  wy_app_task id = 0;
  const wy_status status =
      wy_app_post_task_for_page(app_, page, delay_ns, &detail::TaskThunk, holder, &id);
  if (status != WY_OK) {
    delete holder;
    return detail::Fail<TaskId>(app_, status, "wy_app_post_task_for_page");
  }
  detail::RetainHolder(arena_, holder);
  return Result<TaskId>(id);
}

inline Result<void> TaskQueue::cancel(TaskId task) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_cancel_task(app_, task);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_cancel_task");
  }
  return success();
}

inline Result<uint32_t> TaskQueue::pump(uint32_t max_tasks) {
  if (app_ == nullptr) {
    return Result<uint32_t>(Status(WY_ERR_INVALID_HANDLE));
  }
  uint32_t ran = 0;
  const wy_status status = wy_app_pump_tasks(app_, max_tasks, &ran);
  if (status != WY_OK) {
    return detail::Fail<uint32_t>(app_, status, "wy_app_pump_tasks");
  }
  return Result<uint32_t>(ran);
}

inline uint64_t TaskQueue::now_ns() const {
  return app_ == nullptr ? 0 : wy_app_now_ns(app_);
}

inline Result<void> TaskQueue::set_clock(std::function<uint64_t()> clock) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  if (!clock) {
    return clear_clock();
  }
  auto* holder = new detail::ClockCallback(std::move(clock));
  const wy_status status = wy_app_set_clock(app_, &detail::ClockThunk, holder);
  if (status != WY_OK) {
    delete holder;
    return detail::FailVoid(app_, status, "wy_app_set_clock");
  }
  detail::RetainHolder(arena_, holder);
  return success();
}

inline Result<void> TaskQueue::clear_clock() {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_set_clock(app_, nullptr, nullptr);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_set_clock");
  }
  return success();
}

}  // namespace wenyi::client
