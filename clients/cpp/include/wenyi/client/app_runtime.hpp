// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Thin C++17 wrappers over the additive wenyi_app.h application runtime tier.
//
// The runtime owns all state, dependency tracking, transactions, selectors,
// subscriptions and component bindings. These classes only hold borrowed or
// owned handles, marshal descriptors/values for one C ABI call, and translate
// callbacks back into ordinary C++ functions. Exceptions never cross a C
// callback: every thunk catches them and reports a structured status or drops
// the notification according to the C ABI contract.
//
// Lifetime rules:
// - App owns wy_app and destroys it in its destructor. Views (Store, Selector,
//   subscriptions, bindings, tasks, windows, routes) borrow the App and must be
//   destroyed before it.
// - Slice, Selector, Transaction, Binding, StoreSubscription and
//   SelectorSubscription own runtime resources and release them in their
//   destructors on the owner thread. Destroy them before the App.
// - Runtime callbacks run on the owner thread. Posting a task for the app or a
//   window is the only documented cross-thread operation.
// - Typed message payloads and callback values are borrowed for the duration
//   of the callback; copy them if they must outlive the call.

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "wenyi/client/component.hpp"
#include "wenyi/client/context.hpp"
#include "wenyi/client/status.hpp"
#include "wenyi/client/types.hpp"
#include "wenyi/wenyi_app.h"

namespace wenyi::client {

using StoreSlice = wy_store_slice;
using SelectorId = wy_selector;
using BindingId = wy_binding;
using StoreSubscriptionId = wy_store_subscription;
using SelectorSubscriptionId = wy_selector_subscription;
using TransactionId = wy_store_transaction;
using TaskId = wy_app_task;
using ComponentDefId = wy_app_component_def;
using ComponentInstanceId = wy_app_component_instance;
using EffectId = wy_app_effect;
using AppWindowId = wy_app_window;
using MessageId = wy_app_message;
using MessageSubscriptionId = wy_app_message_subscription;
using RequestId = wy_app_request;
using PageId = wy_app_page;
using RouteId = wy_app_route;
using PageLoadId = wy_app_page_load;

enum class AppFeature : uint64_t {
  kStore = WY_APP_FEATURE_STORE,
  kTransactions = WY_APP_FEATURE_TRANSACTIONS,
  kSelectors = WY_APP_FEATURE_SELECTORS,
  kBindings = WY_APP_FEATURE_BINDINGS,
  kSubscriptions = WY_APP_FEATURE_SUBSCRIPTIONS,
  kTasks = WY_APP_FEATURE_TASKS,
  kComponents = WY_APP_FEATURE_COMPONENTS,
  kPages = WY_APP_FEATURE_PAGES,
  kRouter = WY_APP_FEATURE_ROUTER,
  kWindows = WY_APP_FEATURE_WINDOWS,
  kMessages = WY_APP_FEATURE_MESSAGES,
  kWindowRouter = WY_APP_FEATURE_WINDOW_ROUTER,
  kContext = WY_APP_FEATURE_CONTEXT,
  kKeyedChildren = WY_APP_FEATURE_KEYED_CHILDREN,
  kRouterRestore = WY_APP_FEATURE_ROUTER_RESTORE,
  kMessageRequests = WY_APP_FEATURE_MESSAGE_REQUESTS,
  kWindowTasks = WY_APP_FEATURE_WINDOW_TASKS,
  kPageLoaders = WY_APP_FEATURE_PAGE_LOADERS,
  kTimers = WY_APP_FEATURE_TIMERS,
  kPageScopes = WY_APP_FEATURE_PAGE_SCOPES,
  kPageViewState = WY_APP_FEATURE_PAGE_VIEW_STATE,
  kErrorBoundaries = WY_APP_FEATURE_ERROR_BOUNDARIES,
  kSceneContextBuilders = WY_APP_FEATURE_SCENE_CONTEXT_BUILDERS,
  kNativeForwarding = WY_APP_FEATURE_NATIVE_FORWARDING,
  kRuntimeHistory = WY_APP_FEATURE_RUNTIME_HISTORY,
};

struct AppInfo {
  uint32_t abi_major = 0;
  uint32_t abi_minor = 0;
  uint32_t abi_revision = 0;
  uint32_t feature_level = 0;
  uint64_t feature_bits = 0;
  uint32_t slice_count = 0;
  uint32_t selector_count = 0;
  uint32_t binding_count = 0;
  uint32_t subscription_count = 0;
  uint32_t component_def_count = 0;
  uint32_t component_instance_count = 0;
  uint32_t window_count = 0;
  uint32_t message_subscription_count = 0;
  uint32_t queued_message_count = 0;
  uint32_t pending_request_count = 0;

  bool supports(AppFeature feature) const {
    return (feature_bits & static_cast<uint64_t>(feature)) != 0;
  }
};

enum class StoreScope : uint32_t {
  kApp = WY_STORE_SCOPE_APP,
  kWindow = WY_STORE_SCOPE_WINDOW,
  kPage = WY_STORE_SCOPE_PAGE,
  kComponent = WY_STORE_SCOPE_COMPONENT,
};

struct FieldDesc {
  uint64_t key = 0;
  uint32_t value_kind = WY_VALUE_UNKNOWN;
  uint32_t flags = 0;
  std::string name;
};

struct SliceDesc {
  uint64_t id = 0;
  StoreScope scope = StoreScope::kApp;
  uint64_t owner = 0;
  uint32_t flags = 0;
  std::string name;
  std::vector<FieldDesc> fields;
};

struct SelectorDep {
  StoreSlice slice = 0;
  uint64_t key = 0;
};

class Value {
 public:
  Value() : raw_(wy_value_zero()) {}

  Value(const Value& other) { copy_from(other); }

  Value& operator=(const Value& other) {
    if (this != &other) {
      reset();
      copy_from(other);
    }
    return *this;
  }

  Value(Value&& other) noexcept
      : raw_(other.raw_),
        storage_(std::move(other.storage_)),
        owned_(other.owned_),
        local_storage_(other.local_storage_) {
    other.raw_ = wy_value_zero();
    other.owned_ = false;
    other.local_storage_ = false;
    fix_local_storage();
  }

  Value& operator=(Value&& other) noexcept {
    if (this != &other) {
      reset();
      raw_ = other.raw_;
      storage_ = std::move(other.storage_);
      owned_ = other.owned_;
      local_storage_ = other.local_storage_;
      other.raw_ = wy_value_zero();
      other.owned_ = false;
      other.local_storage_ = false;
      other.storage_.clear();
      fix_local_storage();
    }
    return *this;
  }

  ~Value() { reset(); }

  static Value adopt(wy_value raw) {
    Value result;
    result.raw_ = raw;
    const bool owned_string = raw.kind == WY_VALUE_STR && (raw.flags & WY_VALUE_FLAG_OWNED) != 0 &&
                              (raw.str.flags & WY_STR_OWNED) != 0;
    const bool owned_opaque = raw.kind == WY_VALUE_OPAQUE && (raw.flags & WY_VALUE_FLAG_OWNED) != 0;
    result.owned_ = owned_string || owned_opaque;
    result.local_storage_ = false;
    return result;
  }

  static Value borrowed(const wy_value& raw) {
    Value result;
    result.raw_ = raw;
    result.owned_ = false;
    result.local_storage_ = false;
    return result;
  }

  static Value none() {
    Value result;
    result.raw_.kind = WY_VALUE_NONE;
    return result;
  }

  static Value from_i64(int64_t value) { return adopt(wy_value_i64(value)); }

  static Value from_u64(uint64_t value) { return adopt(wy_value_u64(value)); }

  static Value from_f64(double value) { return adopt(wy_value_f64(value)); }

  static Value from_bool(bool value) { return adopt(wy_value_bool(value ? 1 : 0)); }

  static Value from_handle(uint64_t value) { return adopt(wy_value_handle(value)); }

  static Value from_color(wy_color color) { return adopt(wy_value_color(color)); }

  static Value from_rect(wy_rect rect) { return adopt(wy_value_rect(rect)); }

  static Value from_string(std::string_view text) {
    Value result;
    if (!text.empty() && text.data() != nullptr) {
      result.storage_.assign(text.data(), text.size());
    } else {
      result.storage_.clear();
    }
    result.raw_.kind = WY_VALUE_STR;
    result.raw_.str.len = static_cast<uint32_t>(result.storage_.size());
    result.raw_.str.flags = WY_STR_BORROWED;
    result.raw_.str.data = result.storage_.empty() ? nullptr : result.storage_.data();
    result.local_storage_ = true;
    return result;
  }

  static Value from_opaque(uint64_t type_id, std::string_view bytes) {
    Value result;
    if (!bytes.empty() && bytes.data() != nullptr) {
      result.storage_.assign(bytes.data(), bytes.size());
    } else {
      result.storage_.clear();
    }
    result.raw_.kind = WY_VALUE_OPAQUE;
    result.raw_.handle = type_id;
    result.raw_.u64 = static_cast<uint64_t>(result.storage_.size());
    result.raw_.ptr = result.storage_.empty() ? nullptr : result.storage_.data();
    result.raw_.flags = 0;
    result.local_storage_ = true;
    return result;
  }

  uint32_t kind() const { return raw_.kind; }
  bool is_kind(uint32_t expected) const { return raw_.kind == expected; }
  bool is_none() const { return raw_.kind == WY_VALUE_NONE; }
  const wy_value& raw() const { return raw_; }

  Result<int64_t> as_i64() const {
    switch (raw_.kind) {
      case WY_VALUE_I64:
      case WY_VALUE_INDEX:
      case WY_VALUE_DURATION_MS:
        return Result<int64_t>(raw_.i64);
      case WY_VALUE_U64:
      case WY_VALUE_BOOL:
        return Result<int64_t>(static_cast<int64_t>(raw_.u64));
      case WY_VALUE_F64:
        return Result<int64_t>(static_cast<int64_t>(raw_.f64));
      default:
        return Result<int64_t>(Status(WY_ERR_INVALID_ARGUMENT));
    }
  }

  Result<double> as_f64() const {
    switch (raw_.kind) {
      case WY_VALUE_F64:
        return Result<double>(raw_.f64);
      case WY_VALUE_I64:
      case WY_VALUE_INDEX:
      case WY_VALUE_DURATION_MS:
        return Result<double>(static_cast<double>(raw_.i64));
      case WY_VALUE_U64:
      case WY_VALUE_BOOL:
        return Result<double>(static_cast<double>(raw_.u64));
      default:
        return Result<double>(Status(WY_ERR_INVALID_ARGUMENT));
    }
  }

  Result<bool> as_bool() const {
    if (raw_.kind == WY_VALUE_BOOL || raw_.kind == WY_VALUE_U64) {
      return Result<bool>(raw_.u64 != 0);
    }
    if (raw_.kind == WY_VALUE_I64) {
      return Result<bool>(raw_.i64 != 0);
    }
    return Result<bool>(Status(WY_ERR_INVALID_ARGUMENT));
  }

  Result<std::string> as_string() const {
    if (raw_.kind != WY_VALUE_STR || (raw_.str.data == nullptr && raw_.str.len != 0)) {
      return Result<std::string>(Status(WY_ERR_INVALID_ARGUMENT));
    }
    if (raw_.str.data == nullptr || raw_.str.len == 0) {
      return Result<std::string>(std::string());
    }
    return Result<std::string>(std::string(raw_.str.data, raw_.str.len));
  }

  Result<uint64_t> as_handle() const {
    if (raw_.kind != WY_VALUE_HANDLE) {
      return Result<uint64_t>(Status(WY_ERR_INVALID_ARGUMENT));
    }
    return Result<uint64_t>(raw_.handle);
  }

 private:
  void reset() {
    if (owned_) {
      (void)wy_value_release(&raw_);
    }
    raw_ = wy_value_zero();
    storage_.clear();
    owned_ = false;
    local_storage_ = false;
  }

  void copy_from(const Value& other) {
    raw_ = wy_value_zero();
    storage_.clear();
    owned_ = false;
    local_storage_ = false;
    if (other.raw_.kind == WY_VALUE_STR) {
      const std::string_view text = other.raw_.str.data == nullptr || other.raw_.str.len == 0
                                        ? std::string_view()
                                        : std::string_view(other.raw_.str.data, other.raw_.str.len);
      storage_.assign(text.begin(), text.end());
      raw_ = other.raw_;
      raw_.flags &= ~(WY_VALUE_FLAG_OWNED | WY_VALUE_FLAG_BORROWED);
      raw_.str.data = storage_.empty() ? nullptr : storage_.data();
      raw_.str.len = static_cast<uint32_t>(storage_.size());
      raw_.str.flags = WY_STR_BORROWED;
      local_storage_ = true;
      return;
    }
    if (other.raw_.kind == WY_VALUE_OPAQUE) {
      const std::string_view bytes =
          other.raw_.ptr == nullptr || other.raw_.u64 == 0
              ? std::string_view()
              : std::string_view(static_cast<const char*>(other.raw_.ptr),
                                 static_cast<size_t>(other.raw_.u64));
      storage_.assign(bytes.begin(), bytes.end());
      raw_ = other.raw_;
      raw_.flags &= ~(WY_VALUE_FLAG_OWNED | WY_VALUE_FLAG_BORROWED);
      raw_.ptr = storage_.empty() ? nullptr : storage_.data();
      raw_.u64 = static_cast<uint64_t>(storage_.size());
      local_storage_ = true;
      return;
    }
    raw_ = other.raw_;
  }

  void fix_local_storage() {
    if (!local_storage_) {
      return;
    }
    raw_.flags &= ~(WY_VALUE_FLAG_OWNED | WY_VALUE_FLAG_BORROWED);
    if (raw_.kind == WY_VALUE_STR) {
      raw_.str.data = storage_.empty() ? nullptr : storage_.data();
      raw_.str.len = static_cast<uint32_t>(storage_.size());
      raw_.str.flags = WY_STR_BORROWED;
    } else if (raw_.kind == WY_VALUE_OPAQUE) {
      raw_.ptr = storage_.empty() ? nullptr : storage_.data();
      raw_.u64 = static_cast<uint64_t>(storage_.size());
    }
  }

  wy_value raw_;
  std::string storage_;
  bool owned_ = false;
  bool local_storage_ = false;
};

using StoreChangeCallback =
    std::function<void(uint64_t key, const Value* old_value, const Value* new_value)>;
using SelectorChangeCallback = std::function<void(const Value& value)>;
using SelectorComputeCallback = std::function<Result<Value>()>;

class Store;
class Transaction;
class Slice;
class Selector;
class StoreSubscription;
class SelectorSubscription;
class Binding;
class App;
class TaskQueue;
class WindowRegistry;
class MessageBus;
class ComponentModel;
class Router;

namespace detail {

inline Error MakeError(wy_status status, const char* operation) {
  Error error;
  error.status = Status(status);
  error.status_text = status_name(status);
  error.operation = operation == nullptr ? std::string() : std::string(operation);
  error.message = error.status_text;
  return error;
}

inline Error AppError(wy_app* app, wy_status status, const char* operation) {
  Error error = MakeError(status, operation);
  if (app == nullptr || status == WY_OK || status == WY_ERR_WRONG_THREAD) {
    return error;
  }
  wy_error raw{};
  raw.struct_size = WY_ERROR_MIN_SIZE;
  if (wy_app_get_error(app, &raw) == WY_OK) {
    error.status = Status(raw.status);
    error.status_text = status_name(raw.status);
    error.domain = raw.domain;
    error.code = raw.code;
    error.severity = raw.severity;
    error.detail = raw.detail;
    error.message = to_string(raw.message);
    if (!error.message.empty()) {
      error.operation = to_string(raw.operation);
    }
  }
  return error;
}

template <typename T>
Result<T> Fail(wy_app* app, wy_status status, const char* operation) {
  return Result<T>(Status(status), AppError(app, status, operation));
}

inline Result<void> FailVoid(wy_app* app, wy_status status, const char* operation) {
  return Result<void>(Status(status), AppError(app, status, operation));
}

using CallbackArenaState = std::pair<std::mutex, std::vector<std::function<void()>>>;
using CallbackArenaStorage = std::shared_ptr<CallbackArenaState>;
using CallbackArena = std::weak_ptr<CallbackArenaState>;

inline CallbackArenaStorage MakeCallbackArena() {
  return CallbackArenaStorage(new CallbackArenaState(), [](CallbackArenaState* state) noexcept {
    if (state == nullptr) {
      return;
    }
    std::vector<std::function<void()>> pending;
    {
      std::lock_guard<std::mutex> lock(state->first);
      pending.swap(state->second);
    }
    for (auto& cleanup : pending) {
      try {
        if (cleanup) {
          cleanup();
        }
      } catch (...) {
      }
    }
    delete state;
  });
}

inline void RetainCallback(const CallbackArena& arena, std::function<void()> cleanup) {
  if (!cleanup) {
    return;
  }
  if (auto state = arena.lock()) {
    try {
      std::lock_guard<std::mutex> lock(state->first);
      state->second.push_back(std::move(cleanup));
    } catch (...) {
      try {
        cleanup();
      } catch (...) {
      }
    }
    return;
  }
  try {
    cleanup();
  } catch (...) {
  }
}

template <typename F>
void RetainHolder(const CallbackArena& arena, F* holder) {
  if (holder != nullptr) {
    RetainCallback(arena, [holder]() { delete holder; });
  }
}

using StoreChangeHolder = std::function<void(uint64_t, const Value*, const Value*)>;
using SelectorChangeHolder = std::function<void(const Value&)>;
using SelectorComputeHolder = std::function<Result<Value>()>;

inline void WY_CALL StoreChangeThunk(void* user, wy_store_slice slice, uint64_t key,
                                     const wy_value* old_value, const wy_value* new_value) {
  (void)slice;
  auto* callback = static_cast<StoreChangeHolder*>(user);
  if (callback == nullptr || !*callback) {
    return;
  }
  try {
    Value old_wrapped;
    Value new_wrapped;
    const Value* old_ptr = nullptr;
    const Value* new_ptr = nullptr;
    if (old_value != nullptr) {
      old_wrapped = Value::borrowed(*old_value);
      old_ptr = &old_wrapped;
    }
    if (new_value != nullptr) {
      new_wrapped = Value::borrowed(*new_value);
      new_ptr = &new_wrapped;
    }
    (*callback)(key, old_ptr, new_ptr);
  } catch (...) {
  }
}

inline void WY_CALL SelectorChangeThunk(void* user, wy_selector selector, const wy_value* value) {
  (void)selector;
  auto* callback = static_cast<SelectorChangeHolder*>(user);
  if (callback == nullptr || !*callback || value == nullptr) {
    return;
  }
  try {
    const Value wrapped = Value::borrowed(*value);
    (*callback)(wrapped);
  } catch (...) {
  }
}

inline wy_status WY_CALL SelectorComputeThunk(void* user, wy_value* out) {
  auto* callback = static_cast<SelectorComputeHolder*>(user);
  if (callback == nullptr || !*callback || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  try {
    Result<Value> computed = (*callback)();
    if (!computed.ok()) {
      return computed.status().code();
    }
    if (computed.value().is_none()) {
      return WY_ERR_INVALID_STATE;
    }
    return wy_value_copy(out, &computed.value().raw());
  } catch (...) {
    return WY_ERR_INVALID_STATE;
  }
}

}  // namespace detail

class Slice {
 public:
  Slice() = default;
  Slice(const Slice&) = delete;
  Slice& operator=(const Slice&) = delete;

  Slice(Slice&& other) noexcept
      : app_(other.app_),
        store_(other.store_),
        arena_(std::move(other.arena_)),
        id_(other.id_),
        owns_(other.owns_) {
    other.app_ = nullptr;
    other.store_ = nullptr;
    other.id_ = 0;
    other.owns_ = false;
  }

  Slice& operator=(Slice&& other) noexcept {
    if (this != &other) {
      destroy();
      app_ = other.app_;
      store_ = other.store_;
      arena_ = std::move(other.arena_);
      id_ = other.id_;
      owns_ = other.owns_;
      other.app_ = nullptr;
      other.store_ = nullptr;
      other.id_ = 0;
      other.owns_ = false;
    }
    return *this;
  }

  ~Slice() { (void)destroy(); }

  StoreSlice id() const { return id_; }
  bool valid() const { return id_ != 0; }
  explicit operator bool() const { return valid(); }

  Result<void> destroy();
  StoreSlice release();

 private:
  friend class Store;
  Slice(wy_app* app, wy_store* store, detail::CallbackArena arena, StoreSlice id, bool owns)
      : app_(app), store_(store), arena_(std::move(arena)), id_(id), owns_(owns) {}

  wy_app* app_ = nullptr;
  wy_store* store_ = nullptr;
  detail::CallbackArena arena_;
  StoreSlice id_ = 0;
  bool owns_ = false;
};

class Transaction {
 public:
  Transaction() = default;
  Transaction(const Transaction&) = delete;
  Transaction& operator=(const Transaction&) = delete;

  Transaction(Transaction&& other) noexcept
      : app_(other.app_), store_(other.store_), id_(other.id_), active_(other.active_) {
    other.app_ = nullptr;
    other.store_ = nullptr;
    other.id_ = 0;
    other.active_ = false;
  }

  Transaction& operator=(Transaction&& other) noexcept {
    if (this != &other) {
      if (active_) {
        (void)rollback();
      }
      app_ = other.app_;
      store_ = other.store_;
      id_ = other.id_;
      active_ = other.active_;
      other.app_ = nullptr;
      other.store_ = nullptr;
      other.id_ = 0;
      other.active_ = false;
    }
    return *this;
  }

  ~Transaction() {
    if (active_) {
      (void)rollback();
    }
  }

  TransactionId id() const { return id_; }
  bool active() const { return active_; }
  explicit operator bool() const { return active_; }

  Result<void> commit();
  Result<void> rollback();

 private:
  friend class Store;
  Transaction(wy_app* app, wy_store* store, TransactionId id)
      : app_(app), store_(store), id_(id), active_(true) {}

  wy_app* app_ = nullptr;
  wy_store* store_ = nullptr;
  TransactionId id_ = 0;
  bool active_ = false;
};

class StoreSubscription {
 public:
  StoreSubscription() = default;
  StoreSubscription(const StoreSubscription&) = delete;
  StoreSubscription& operator=(const StoreSubscription&) = delete;

  StoreSubscription(StoreSubscription&& other) noexcept
      : app_(other.app_),
        store_(other.store_),
        id_(other.id_),
        alive_(std::move(other.alive_)),
        user_(other.user_),
        cleanup_(std::move(other.cleanup_)),
        arena_(std::move(other.arena_)) {
    other.app_ = nullptr;
    other.store_ = nullptr;
    other.id_ = 0;
    other.user_ = nullptr;
    other.cleanup_ = nullptr;
  }

  StoreSubscription& operator=(StoreSubscription&& other) noexcept {
    if (this != &other) {
      reset();
      app_ = other.app_;
      store_ = other.store_;
      id_ = other.id_;
      alive_ = std::move(other.alive_);
      user_ = other.user_;
      cleanup_ = std::move(other.cleanup_);
      arena_ = std::move(other.arena_);
      other.app_ = nullptr;
      other.store_ = nullptr;
      other.id_ = 0;
      other.user_ = nullptr;
      other.cleanup_ = nullptr;
    }
    return *this;
  }

  ~StoreSubscription() { reset(); }

  StoreSubscriptionId id() const { return id_; }
  bool active() const { return id_ != 0 && alive_ && *alive_; }
  void reset();

 private:
  friend class Store;
  StoreSubscription(wy_app* app, wy_store* store, StoreSubscriptionId id,
                    std::shared_ptr<bool> alive, void* user, std::function<void()> cleanup,
                    detail::CallbackArena arena)
      : app_(app),
        store_(store),
        id_(id),
        alive_(std::move(alive)),
        user_(user),
        cleanup_(std::move(cleanup)),
        arena_(std::move(arena)) {}

  wy_app* app_ = nullptr;
  wy_store* store_ = nullptr;
  StoreSubscriptionId id_ = 0;
  std::shared_ptr<bool> alive_;
  void* user_ = nullptr;
  std::function<void()> cleanup_;
  detail::CallbackArena arena_;
};

class SelectorSubscription {
 public:
  SelectorSubscription() = default;
  SelectorSubscription(const SelectorSubscription&) = delete;
  SelectorSubscription& operator=(const SelectorSubscription&) = delete;

  SelectorSubscription(SelectorSubscription&& other) noexcept
      : app_(other.app_),
        store_(other.store_),
        id_(other.id_),
        alive_(std::move(other.alive_)),
        user_(other.user_),
        cleanup_(std::move(other.cleanup_)),
        arena_(std::move(other.arena_)) {
    other.app_ = nullptr;
    other.store_ = nullptr;
    other.id_ = 0;
    other.user_ = nullptr;
    other.cleanup_ = nullptr;
  }

  SelectorSubscription& operator=(SelectorSubscription&& other) noexcept {
    if (this != &other) {
      reset();
      app_ = other.app_;
      store_ = other.store_;
      id_ = other.id_;
      alive_ = std::move(other.alive_);
      user_ = other.user_;
      cleanup_ = std::move(other.cleanup_);
      arena_ = std::move(other.arena_);
      other.app_ = nullptr;
      other.store_ = nullptr;
      other.id_ = 0;
      other.user_ = nullptr;
      other.cleanup_ = nullptr;
    }
    return *this;
  }

  ~SelectorSubscription() { reset(); }

  SelectorSubscriptionId id() const { return id_; }
  bool active() const { return id_ != 0 && alive_ && *alive_; }
  void reset();

 private:
  friend class Store;
  friend class Selector;
  SelectorSubscription(wy_app* app, wy_store* store, SelectorSubscriptionId id,
                       std::shared_ptr<bool> alive, void* user, std::function<void()> cleanup,
                       detail::CallbackArena arena)
      : app_(app),
        store_(store),
        id_(id),
        alive_(std::move(alive)),
        user_(user),
        cleanup_(std::move(cleanup)),
        arena_(std::move(arena)) {}

  wy_app* app_ = nullptr;
  wy_store* store_ = nullptr;
  SelectorSubscriptionId id_ = 0;
  std::shared_ptr<bool> alive_;
  void* user_ = nullptr;
  std::function<void()> cleanup_;
  detail::CallbackArena arena_;
};

class Binding {
 public:
  Binding() = default;
  Binding(const Binding&) = delete;
  Binding& operator=(const Binding&) = delete;

  Binding(Binding&& other) noexcept : app_(other.app_), store_(other.store_), id_(other.id_) {
    other.app_ = nullptr;
    other.store_ = nullptr;
    other.id_ = 0;
  }

  Binding& operator=(Binding&& other) noexcept {
    if (this != &other) {
      reset();
      app_ = other.app_;
      store_ = other.store_;
      id_ = other.id_;
      other.app_ = nullptr;
      other.store_ = nullptr;
      other.id_ = 0;
    }
    return *this;
  }

  ~Binding() { reset(); }

  BindingId id() const { return id_; }
  bool active() const { return id_ != 0; }
  explicit operator bool() const { return active(); }
  void reset();

 private:
  friend class Store;
  Binding(wy_app* app, wy_store* store, BindingId id) : app_(app), store_(store), id_(id) {}

  wy_app* app_ = nullptr;
  wy_store* store_ = nullptr;
  BindingId id_ = 0;
};

class Selector {
 public:
  Selector() = default;
  Selector(const Selector&) = delete;
  Selector& operator=(const Selector&) = delete;

  Selector(Selector&& other) noexcept
      : app_(other.app_), store_(other.store_), arena_(std::move(other.arena_)), id_(other.id_) {
    other.app_ = nullptr;
    other.store_ = nullptr;
    other.id_ = 0;
  }

  Selector& operator=(Selector&& other) noexcept {
    if (this != &other) {
      (void)destroy();
      app_ = other.app_;
      store_ = other.store_;
      arena_ = std::move(other.arena_);
      id_ = other.id_;
      other.app_ = nullptr;
      other.store_ = nullptr;
      other.id_ = 0;
    }
    return *this;
  }

  ~Selector() { (void)destroy(); }

  SelectorId id() const { return id_; }
  bool valid() const { return id_ != 0; }
  explicit operator bool() const { return valid(); }
  Result<Value> get() const;
  Result<SelectorSubscription> subscribe(SelectorChangeCallback callback);
  Result<void> destroy();

 private:
  friend class Store;
  Selector(wy_app* app, wy_store* store, detail::CallbackArena arena, SelectorId id)
      : app_(app), store_(store), arena_(std::move(arena)), id_(id) {}

  wy_app* app_ = nullptr;
  wy_store* store_ = nullptr;
  detail::CallbackArena arena_;
  SelectorId id_ = 0;
};

class Store {
 public:
  Store() = default;

  bool valid() const { return store_ != nullptr; }
  explicit operator bool() const { return valid(); }
  wy_store* native_handle() const { return store_; }

  Result<Slice> create_slice(const SliceDesc& desc) {
    if (store_ == nullptr) {
      return detail::Fail<Slice>(app_, WY_ERR_INVALID_HANDLE, "wy_store_slice_create");
    }
    std::vector<wy_store_field_desc> fields(desc.fields.size());
    for (size_t index = 0; index < desc.fields.size(); ++index) {
      const FieldDesc& source = desc.fields[index];
      wy_store_field_desc& target = fields[index];
      target = wy_store_field_desc{};
      target.struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
      target.value_kind = source.value_kind;
      target.flags = source.flags;
      target.key = source.key;
      target.name = borrowed(source.name);
    }
    wy_store_slice_desc raw{};
    raw.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
    raw.scope = static_cast<uint32_t>(desc.scope);
    raw.flags = desc.flags;
    raw.id = desc.id;
    raw.owner = desc.owner;
    raw.name = borrowed(desc.name);
    raw.fields = fields.empty() ? nullptr : fields.data();
    raw.field_count = static_cast<uint32_t>(fields.size());
    wy_store_slice slice = 0;
    const wy_status status = wy_store_slice_create(store_, &raw, &slice);
    if (status != WY_OK) {
      return detail::Fail<Slice>(app_, status, "wy_store_slice_create");
    }
    return Result<Slice>(Slice(app_, store_, arena_, slice, true));
  }

  Result<void> destroy_slice(StoreSlice slice) {
    if (store_ == nullptr) {
      return detail::FailVoid(app_, WY_ERR_INVALID_HANDLE, "wy_store_slice_destroy");
    }
    const wy_status status = wy_store_slice_destroy(store_, slice);
    if (status != WY_OK) {
      return detail::FailVoid(app_, status, "wy_store_slice_destroy");
    }
    return success();
  }

  Result<void> set(StoreSlice slice, uint64_t key, const Value& value) {
    if (store_ == nullptr) {
      return detail::FailVoid(app_, WY_ERR_INVALID_HANDLE, "wy_store_set");
    }
    const wy_value raw = value.raw();
    const wy_status status = wy_store_set(store_, slice, key, &raw);
    if (status != WY_OK) {
      return detail::FailVoid(app_, status, "wy_store_set");
    }
    return success();
  }

  Result<void> remove(StoreSlice slice, uint64_t key) {
    if (store_ == nullptr) {
      return detail::FailVoid(app_, WY_ERR_INVALID_HANDLE, "wy_store_remove");
    }
    const wy_status status = wy_store_remove(store_, slice, key);
    if (status != WY_OK) {
      return detail::FailVoid(app_, status, "wy_store_remove");
    }
    return success();
  }

  Result<Value> get(StoreSlice slice, uint64_t key) const {
    if (store_ == nullptr) {
      return detail::Fail<Value>(app_, WY_ERR_INVALID_HANDLE, "wy_store_get");
    }
    wy_value raw = wy_value_zero();
    const wy_status status = wy_store_get(store_, slice, key, &raw);
    if (status != WY_OK) {
      return detail::Fail<Value>(app_, status, "wy_store_get");
    }
    return Result<Value>(Value::adopt(raw));
  }

  Result<bool> contains(StoreSlice slice, uint64_t key) const {
    if (store_ == nullptr) {
      return detail::Fail<bool>(app_, WY_ERR_INVALID_HANDLE, "wy_store_contains");
    }
    uint8_t found = 0;
    const wy_status status = wy_store_contains(store_, slice, key, &found);
    if (status != WY_OK) {
      return detail::Fail<bool>(app_, status, "wy_store_contains");
    }
    return Result<bool>(found != 0);
  }

  Result<Transaction> begin_transaction() {
    if (store_ == nullptr) {
      return detail::Fail<Transaction>(app_, WY_ERR_INVALID_HANDLE, "wy_store_transaction_begin");
    }
    wy_store_transaction transaction = 0;
    const wy_status status = wy_store_transaction_begin(store_, &transaction);
    if (status != WY_OK) {
      return detail::Fail<Transaction>(app_, status, "wy_store_transaction_begin");
    }
    return Result<Transaction>(Transaction(app_, store_, transaction));
  }

  Result<Selector> create_selector(uint64_t id, std::string_view name,
                                   const std::vector<SelectorDep>& dependencies,
                                   SelectorComputeCallback compute) {
    if (store_ == nullptr) {
      return detail::Fail<Selector>(app_, WY_ERR_INVALID_HANDLE, "wy_selector_create");
    }
    if (!compute) {
      return detail::Fail<Selector>(app_, WY_ERR_INVALID_ARGUMENT, "wy_selector_create");
    }
    auto* holder = new detail::SelectorComputeHolder(std::move(compute));
    std::vector<wy_selector_dep> raw_dependencies(dependencies.size());
    for (size_t index = 0; index < dependencies.size(); ++index) {
      raw_dependencies[index] = wy_selector_dep{};
      raw_dependencies[index].struct_size = WY_SELECTOR_DEP_MIN_SIZE;
      raw_dependencies[index].slice = dependencies[index].slice;
      raw_dependencies[index].key = dependencies[index].key;
    }
    wy_selector_desc raw{};
    raw.struct_size = WY_SELECTOR_DESC_MIN_SIZE;
    raw.id = id;
    raw.name = borrowed(name);
    raw.dependencies = raw_dependencies.empty() ? nullptr : raw_dependencies.data();
    raw.dependency_count = static_cast<uint32_t>(raw_dependencies.size());
    raw.compute = &detail::SelectorComputeThunk;
    raw.user = holder;
    wy_selector selector = 0;
    const wy_status status = wy_selector_create(store_, &raw, &selector);
    if (status != WY_OK) {
      delete holder;
      return detail::Fail<Selector>(app_, status, "wy_selector_create");
    }
    detail::RetainHolder(arena_, holder);
    return Result<Selector>(Selector(app_, store_, arena_, selector));
  }

  Result<void> destroy_selector(SelectorId selector) {
    if (store_ == nullptr) {
      return detail::FailVoid(app_, WY_ERR_INVALID_HANDLE, "wy_selector_destroy");
    }
    const wy_status status = wy_selector_destroy(store_, selector);
    if (status != WY_OK) {
      return detail::FailVoid(app_, status, "wy_selector_destroy");
    }
    return success();
  }

  Result<Value> selector_get(SelectorId selector) const {
    if (store_ == nullptr) {
      return detail::Fail<Value>(app_, WY_ERR_INVALID_HANDLE, "wy_selector_get");
    }
    wy_value raw = wy_value_zero();
    const wy_status status = wy_selector_get(store_, selector, &raw);
    if (status != WY_OK) {
      return detail::Fail<Value>(app_, status, "wy_selector_get");
    }
    return Result<Value>(Value::adopt(raw));
  }

  Result<StoreSubscription> subscribe(StoreSlice slice, uint64_t key,
                                      StoreChangeCallback callback) {
    if (store_ == nullptr) {
      return detail::Fail<StoreSubscription>(app_, WY_ERR_INVALID_HANDLE, "wy_store_subscribe");
    }
    if (!callback) {
      return detail::Fail<StoreSubscription>(app_, WY_ERR_INVALID_ARGUMENT, "wy_store_subscribe");
    }
    auto alive = std::make_shared<bool>(true);
    auto* holder = new detail::StoreChangeHolder(
        [alive, callback = std::move(callback)](uint64_t changed_key, const Value* old_value,
                                                const Value* new_value) mutable {
          if (alive && *alive && callback) {
            callback(changed_key, old_value, new_value);
          }
        });
    wy_store_subscription subscription = 0;
    const wy_status status =
        wy_store_subscribe(store_, slice, key, &detail::StoreChangeThunk, holder, &subscription);
    if (status != WY_OK) {
      delete holder;
      return detail::Fail<StoreSubscription>(app_, status, "wy_store_subscribe");
    }
    return Result<StoreSubscription>(StoreSubscription(
        app_, store_, subscription, std::move(alive), holder, [holder]() { delete holder; },
        arena_));
  }

  Result<SelectorSubscription> subscribe_selector(SelectorId selector,
                                                  SelectorChangeCallback callback) {
    if (store_ == nullptr) {
      return detail::Fail<SelectorSubscription>(app_, WY_ERR_INVALID_HANDLE,
                                                "wy_selector_subscribe");
    }
    if (!callback) {
      return detail::Fail<SelectorSubscription>(app_, WY_ERR_INVALID_ARGUMENT,
                                                "wy_selector_subscribe");
    }
    auto alive = std::make_shared<bool>(true);
    auto* holder = new detail::SelectorChangeHolder(
        [alive, callback = std::move(callback)](const Value& value) mutable {
          if (alive && *alive && callback) {
            callback(value);
          }
        });
    wy_selector_subscription subscription = 0;
    const wy_status status = wy_selector_subscribe(store_, selector, &detail::SelectorChangeThunk,
                                                   holder, &subscription);
    if (status != WY_OK) {
      delete holder;
      return detail::Fail<SelectorSubscription>(app_, status, "wy_selector_subscribe");
    }
    return Result<SelectorSubscription>(SelectorSubscription(
        app_, store_, subscription, std::move(alive), holder, [holder]() { delete holder; },
        arena_));
  }

  Result<Binding> bind_slice(StoreSlice slice, uint64_t key, Context& context,
                             const Component& component, uint32_t property, uint32_t flags = 0) {
    return bind_slice(slice, key, context.native_handle(), component.handle(), property, flags);
  }

  Result<Binding> bind_slice(StoreSlice slice, uint64_t key, wy_context* context,
                             wy_component component, uint32_t property, uint32_t flags = 0) {
    if (store_ == nullptr) {
      return detail::Fail<Binding>(app_, WY_ERR_INVALID_HANDLE, "wy_store_bind");
    }
    wy_store_binding_desc raw{};
    raw.struct_size = WY_STORE_BINDING_DESC_MIN_SIZE;
    raw.source_kind = WY_BINDING_SOURCE_SLICE;
    raw.flags = flags;
    raw.property = property;
    raw.slice = slice;
    raw.key = key;
    raw.context = context;
    raw.component = component;
    wy_binding binding = 0;
    const wy_status status = wy_store_bind(store_, &raw, &binding);
    if (status != WY_OK) {
      return detail::Fail<Binding>(app_, status, "wy_store_bind");
    }
    return Result<Binding>(Binding(app_, store_, binding));
  }

  Result<Binding> bind_selector(SelectorId selector, Context& context, const Component& component,
                                uint32_t property, uint32_t flags = 0) {
    return bind_selector(selector, context.native_handle(), component.handle(), property, flags);
  }

  Result<Binding> bind_selector(SelectorId selector, wy_context* context, wy_component component,
                                uint32_t property, uint32_t flags = 0) {
    if (store_ == nullptr) {
      return detail::Fail<Binding>(app_, WY_ERR_INVALID_HANDLE, "wy_store_bind");
    }
    wy_store_binding_desc raw{};
    raw.struct_size = WY_STORE_BINDING_DESC_MIN_SIZE;
    raw.source_kind = WY_BINDING_SOURCE_SELECTOR;
    raw.flags = flags;
    raw.property = property;
    raw.selector = selector;
    raw.context = context;
    raw.component = component;
    wy_binding binding = 0;
    const wy_status status = wy_store_bind(store_, &raw, &binding);
    if (status != WY_OK) {
      return detail::Fail<Binding>(app_, status, "wy_store_bind");
    }
    return Result<Binding>(Binding(app_, store_, binding));
  }

  Result<void> unbind(BindingId binding) {
    if (store_ == nullptr) {
      return detail::FailVoid(app_, WY_ERR_INVALID_HANDLE, "wy_store_unbind");
    }
    const wy_status status = wy_store_unbind(store_, binding);
    if (status != WY_OK) {
      return detail::FailVoid(app_, status, "wy_store_unbind");
    }
    return success();
  }

 private:
  friend class App;
  friend class TaskQueue;
  friend class WindowRegistry;
  friend class MessageBus;
  friend class ComponentModel;
  friend class Router;

  Store(wy_app* app, wy_store* store, detail::CallbackArena arena)
      : app_(app), store_(store), arena_(std::move(arena)) {}

  wy_app* app_ = nullptr;
  wy_store* store_ = nullptr;
  detail::CallbackArena arena_;
};

class App {
 public:
  App() = default;
  App(const App&) = delete;
  App& operator=(const App&) = delete;

  App(App&& other) noexcept : app_(other.app_), arena_(std::move(other.arena_)) {
    other.app_ = nullptr;
  }

  App& operator=(App&& other) noexcept {
    if (this != &other) {
      destroy();
      app_ = other.app_;
      arena_ = std::move(other.arena_);
      other.app_ = nullptr;
    }
    return *this;
  }

  ~App() { destroy(); }

  static bool supports(AppFeature feature) {
    return wy_app_supports(static_cast<uint64_t>(feature)) != 0;
  }
  static bool supports(uint64_t feature_bit) { return wy_app_supports(feature_bit) != 0; }

  static Result<App> create();
  static Result<App> create(Context& context);

  bool valid() const { return app_ != nullptr; }
  explicit operator bool() const { return valid(); }
  wy_app* native_handle() const { return app_; }
  wy_context* context_handle() const { return app_ == nullptr ? nullptr : wy_app_context(app_); }

  Result<AppInfo> info() const;
  Error error() const;
  Result<void> clear_error() const;
  void request_frame();

  Store store() const;
  TaskQueue tasks() const;
  WindowRegistry windows() const;
  MessageBus messages() const;
  ComponentModel components() const;
  Router router() const;

 private:
  friend class TaskQueue;
  friend class WindowRegistry;
  friend class MessageBus;
  friend class ComponentModel;
  friend class Router;

  void destroy() {
    if (app_ != nullptr) {
      wy_app_destroy(app_);
      app_ = nullptr;
    }
    arena_.reset();
  }

  wy_app* app_ = nullptr;
  detail::CallbackArenaStorage arena_;
};

// ----- Inline resource methods ---------------------------------------------

inline Result<void> Slice::destroy() {
  if (id_ == 0) {
    return success();
  }
  const StoreSlice target = id_;
  id_ = 0;
  const bool owns = owns_;
  owns_ = false;
  if (!owns) {
    return success();
  }
  if (store_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_store_slice_destroy(store_, target);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_store_slice_destroy");
  }
  return success();
}

inline StoreSlice Slice::release() {
  const StoreSlice result = id_;
  id_ = 0;
  owns_ = false;
  return result;
}

inline Result<void> Transaction::commit() {
  if (!active_ || store_ == nullptr) {
    return failure(Status(WY_ERR_INVALID_STATE));
  }
  const wy_status status = wy_store_transaction_commit(store_, id_);
  if (status == WY_OK) {
    active_ = false;
    id_ = 0;
    return success();
  }
  return detail::FailVoid(app_, status, "wy_store_transaction_commit");
}

inline Result<void> Transaction::rollback() {
  if (!active_ || store_ == nullptr) {
    return failure(Status(WY_ERR_INVALID_STATE));
  }
  const wy_status status = wy_store_transaction_rollback(store_, id_);
  if (status == WY_OK) {
    active_ = false;
    id_ = 0;
    return success();
  }
  return detail::FailVoid(app_, status, "wy_store_transaction_rollback");
}

inline void StoreSubscription::reset() {
  if (alive_) {
    *alive_ = false;
  }
  if (id_ != 0 && store_ != nullptr) {
    const wy_status status = wy_store_unsubscribe(store_, id_);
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
  store_ = nullptr;
  app_ = nullptr;
}

inline void SelectorSubscription::reset() {
  if (alive_) {
    *alive_ = false;
  }
  if (id_ != 0 && store_ != nullptr) {
    const wy_status status = wy_selector_unsubscribe(store_, id_);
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
  store_ = nullptr;
  app_ = nullptr;
}

inline void Binding::reset() {
  if (id_ == 0) {
    return;
  }
  const BindingId target = id_;
  id_ = 0;
  if (store_ != nullptr) {
    (void)wy_store_unbind(store_, target);
  }
  store_ = nullptr;
  app_ = nullptr;
}

inline Result<Value> Selector::get() const {
  if (store_ == nullptr) {
    return detail::Fail<Value>(app_, WY_ERR_INVALID_HANDLE, "wy_selector_get");
  }
  wy_value raw = wy_value_zero();
  const wy_status status = wy_selector_get(store_, id_, &raw);
  if (status != WY_OK) {
    return detail::Fail<Value>(app_, status, "wy_selector_get");
  }
  return Result<Value>(Value::adopt(raw));
}

inline Result<SelectorSubscription> Selector::subscribe(SelectorChangeCallback callback) {
  if (store_ == nullptr) {
    return detail::Fail<SelectorSubscription>(app_, WY_ERR_INVALID_HANDLE, "wy_selector_subscribe");
  }
  if (!callback) {
    return detail::Fail<SelectorSubscription>(app_, WY_ERR_INVALID_ARGUMENT,
                                              "wy_selector_subscribe");
  }
  auto alive = std::make_shared<bool>(true);
  auto* holder = new detail::SelectorChangeHolder(
      [alive, callback = std::move(callback)](const Value& value) mutable {
        if (alive && *alive && callback) {
          callback(value);
        }
      });
  wy_selector_subscription subscription = 0;
  const wy_status status =
      wy_selector_subscribe(store_, id_, &detail::SelectorChangeThunk, holder, &subscription);
  if (status != WY_OK) {
    delete holder;
    return detail::Fail<SelectorSubscription>(app_, status, "wy_selector_subscribe");
  }
  return Result<SelectorSubscription>(SelectorSubscription(
      app_, store_, subscription, std::move(alive), holder, [holder]() { delete holder; }, arena_));
}

inline Result<void> Selector::destroy() {
  if (id_ == 0) {
    return success();
  }
  const SelectorId target = id_;
  id_ = 0;
  if (store_ == nullptr) {
    return success();
  }
  const wy_status status = wy_selector_destroy(store_, target);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_selector_destroy");
  }
  return success();
}

// ----- App ------------------------------------------------------------------

inline Result<App> App::create() {
  wy_app_config config{};
  wy_app_config_init(&config);
  config.context = nullptr;
  wy_app* app = nullptr;
  const wy_status status = wy_app_create(&config, &app);
  if (status != WY_OK || app == nullptr) {
    return Result<App>(Status(status), detail::MakeError(status, "wy_app_create"));
  }
  App result;
  result.app_ = app;
  result.arena_ = detail::MakeCallbackArena();
  return Result<App>(std::move(result));
}

inline Result<App> App::create(Context& context) {
  wy_app_config config{};
  wy_app_config_init(&config);
  config.context = context.native_handle();
  wy_app* app = nullptr;
  const wy_status status = wy_app_create(&config, &app);
  if (status != WY_OK || app == nullptr) {
    Error error = context.error();
    if (error.status.ok()) {
      error = detail::MakeError(status, "wy_app_create");
    }
    return Result<App>(Status(status), std::move(error));
  }
  App result;
  result.app_ = app;
  result.arena_ = detail::MakeCallbackArena();
  return Result<App>(std::move(result));
}

inline Result<AppInfo> App::info() const {
  if (app_ == nullptr) {
    return Result<AppInfo>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_info raw{};
  raw.struct_size = WY_APP_INFO_MIN_SIZE;
  const wy_status status = wy_app_get_info(app_, &raw);
  if (status != WY_OK) {
    return detail::Fail<AppInfo>(app_, status, "wy_app_get_info");
  }
  AppInfo info;
  info.abi_major = raw.abi_major;
  info.abi_minor = raw.abi_minor;
  info.abi_revision = raw.abi_revision;
  info.feature_level = raw.feature_level;
  info.feature_bits = raw.feature_bits;
  info.slice_count = raw.slice_count;
  info.selector_count = raw.selector_count;
  info.binding_count = raw.binding_count;
  info.subscription_count = raw.subscription_count;
  info.component_def_count = raw.component_def_count;
  info.component_instance_count = raw.component_instance_count;
  info.window_count = raw.window_count;
  info.message_subscription_count = raw.message_subscription_count;
  info.queued_message_count = raw.queued_message_count;
  info.pending_request_count = raw.pending_request_count;
  return Result<AppInfo>(info);
}

inline Error App::error() const {
  Error result;
  result.status = Status(WY_OK);
  if (app_ == nullptr) {
    result = detail::MakeError(WY_ERR_INVALID_HANDLE, "app.error");
    result.message = "application runtime is not valid";
    return result;
  }
  wy_error raw{};
  raw.struct_size = WY_ERROR_MIN_SIZE;
  if (wy_app_get_error(app_, &raw) != WY_OK) {
    result = detail::MakeError(WY_ERR_INVALID_STATE, "wy_app_get_error");
    result.message = "failed to read the structured error";
    return result;
  }
  result.status = Status(raw.status);
  result.status_text = status_name(raw.status);
  result.domain = raw.domain;
  result.code = raw.code;
  result.severity = raw.severity;
  result.detail = raw.detail;
  result.message = to_string(raw.message);
  result.operation = to_string(raw.operation);
  return result;
}

inline Result<void> App::clear_error() const {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_clear_error(app_);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_clear_error");
  }
  return success();
}

inline void App::request_frame() {
  if (app_ != nullptr) {
    wy_app_request_frame(app_);
  }
}

inline Store App::store() const {
  return Store(app_, app_ == nullptr ? nullptr : wy_app_store(app_), arena_);
}

}  // namespace wenyi::client
