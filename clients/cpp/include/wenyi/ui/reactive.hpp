// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Reactive state and binding helpers for the retained C++ client.
//
// State<T> for bool, integral, floating-point and std::string values is a
// typed wrapper over the wenyi_app.h AppStore: the value lives in a core store
// slice, updates go through wy_store_set, and listeners are core store
// subscriptions. bind_* helpers for component properties use core
// wy_store_bind so updates are applied by the runtime without a client-side
// state tree or per-frame synchronization.
//
// Arbitrary user-defined T values are runtime-backed when StateCodec<T> is
// specialized with a stable nonzero type_id plus canonical encode/decode
// functions. Core stores those bytes as WY_VALUE_OPAQUE and owns copying,
// equality, transaction rollback, diagnostics/checkpoint serialization and
// listener notification through the normal AppStore path. Unspecialized types
// keep a small compatibility fallback (observer list only); bind helpers fall
// back to ordinary subscriptions for that compatibility path, not as a second
// runtime.
//
// State and bindings are owner-thread only, matching the core runtime.

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "wenyi/client/app_runtime.hpp"
#include "wenyi/ui/controls.hpp"
#include "wenyi/ui/display.hpp"
#include "wenyi/ui/form.hpp"

namespace wenyi::ui {

template <typename T>
class State;

// Customization point for runtime-backed State<T> values.
//
// Specialize StateCodec<T> before instantiating State<T>:
//   template <> struct wenyi::ui::StateCodec<MyType> {
//     static constexpr uint64_t type_id = 0x...; // stable nonzero schema id
//     static bool encode(const MyType& value, std::string& bytes);
//     static bool decode(std::string_view bytes, MyType* out);
//   };
// Encoding must be canonical (equal values produce identical bytes) because
// core equality compares the type id and byte payload directly. Copies of the
// bytes are owned by the AppStore and survive transactions and checkpoints.
template <typename T>
struct StateCodec;

class Subscription {
 public:
  Subscription() = default;
  explicit Subscription(std::function<void()> cancel) : cancel_(std::move(cancel)) {}

  Subscription(const Subscription&) = delete;
  Subscription& operator=(const Subscription&) = delete;

  Subscription(Subscription&& other) noexcept : cancel_(std::move(other.cancel_)) {
    other.cancel_ = nullptr;
  }
  Subscription& operator=(Subscription&& other) noexcept {
    if (this != &other) {
      reset();
      cancel_ = std::move(other.cancel_);
      other.cancel_ = nullptr;
    }
    return *this;
  }

  ~Subscription() { reset(); }

  void reset() {
    if (cancel_) {
      std::function<void()> cancel = std::move(cancel_);
      cancel_ = nullptr;
      cancel();
    }
  }

  bool active() const { return static_cast<bool>(cancel_); }

 private:
  std::function<void()> cancel_;
};

namespace detail {

template <typename T, typename = void>
inline constexpr bool kHasStateCodec = false;

template <typename T>
inline constexpr bool kHasStateCodec<
    T, std::void_t<
           decltype(StateCodec<T>::type_id),
           decltype(StateCodec<T>::encode(std::declval<const T&>(), std::declval<std::string&>())),
           decltype(StateCodec<T>::decode(std::declval<std::string_view>(), std::declval<T*>()))>> =
    std::is_convertible_v<decltype(StateCodec<T>::type_id), uint64_t> &&
    std::is_convertible_v<decltype(StateCodec<T>::encode(std::declval<const T&>(),
                                                         std::declval<std::string&>())),
                          bool> &&
    std::is_convertible_v<decltype(StateCodec<T>::decode(std::declval<std::string_view>(),
                                                         std::declval<T*>())),
                          bool>;

template <typename T>
inline constexpr bool kStateScalarCodec =
    std::is_same_v<T, bool> || std::is_same_v<T, std::string> || std::is_integral_v<T> ||
    std::is_floating_point_v<T>;

template <typename T>
inline constexpr bool kStateOpaqueCodec = !kStateScalarCodec<T> && kHasStateCodec<T>;

template <typename T>
inline constexpr bool kStateRuntimeCodec = kStateScalarCodec<T> || kStateOpaqueCodec<T>;

template <typename T>
inline constexpr uint32_t StateValueKind() {
  if constexpr (kStateOpaqueCodec<T>) {
    return WY_VALUE_OPAQUE;
  } else if constexpr (std::is_same_v<T, bool>) {
    return WY_VALUE_BOOL;
  } else if constexpr (std::is_same_v<T, std::string>) {
    return WY_VALUE_STR;
  } else if constexpr (std::is_floating_point_v<T>) {
    return WY_VALUE_F64;
  } else if constexpr (std::is_integral_v<T> && std::is_unsigned_v<T>) {
    return WY_VALUE_U64;
  } else {
    return WY_VALUE_I64;
  }
}

template <typename T>
inline client::Value StateToValue(const T& value) {
  if constexpr (std::is_same_v<T, bool>) {
    return client::Value::from_bool(value);
  } else if constexpr (std::is_same_v<T, std::string>) {
    return client::Value::from_string(value);
  } else if constexpr (std::is_floating_point_v<T>) {
    return client::Value::from_f64(static_cast<double>(value));
  } else if constexpr (std::is_integral_v<T> && std::is_unsigned_v<T>) {
    return client::Value::from_u64(static_cast<uint64_t>(value));
  } else if constexpr (std::is_integral_v<T>) {
    return client::Value::from_i64(static_cast<int64_t>(value));
  } else {
    return client::Value::none();
  }
}

template <typename T>
inline client::Result<T> StateFromValue(const client::Value& value) {
  if constexpr (kStateOpaqueCodec<T>) {
    const uint64_t type_id = static_cast<uint64_t>(StateCodec<T>::type_id);
    const wy_value& raw = value.raw();
    if (type_id == 0 || raw.kind != WY_VALUE_OPAQUE || raw.handle != type_id ||
        raw.u64 > WY_VALUE_OPAQUE_MAX_BYTES || (raw.u64 != 0 && raw.ptr == nullptr)) {
      return client::Result<T>(client::Status(WY_ERR_INVALID_ARGUMENT));
    }
    const std::string_view bytes =
        raw.u64 == 0
            ? std::string_view()
            : std::string_view(static_cast<const char*>(raw.ptr), static_cast<size_t>(raw.u64));
    T decoded{};
    if (!static_cast<bool>(StateCodec<T>::decode(bytes, &decoded))) {
      return client::Result<T>(client::Status(WY_ERR_INVALID_ARGUMENT));
    }
    return client::Result<T>(std::move(decoded));
  } else if constexpr (std::is_same_v<T, bool>) {
    const client::Result<bool> parsed = value.as_bool();
    if (!parsed.ok()) {
      return client::Result<T>(parsed.status(), parsed.error());
    }
    return client::Result<T>(static_cast<T>(parsed.value()));
  } else if constexpr (std::is_same_v<T, std::string>) {
    const wy_value& raw = value.raw();
    if (raw.kind != WY_VALUE_STR || (raw.str.data == nullptr && raw.str.len != 0)) {
      return client::Result<T>(client::Status(WY_ERR_INVALID_ARGUMENT));
    }
    if (raw.str.len == 0) {
      return client::Result<T>(T());
    }
    return client::Result<T>(T(raw.str.data, raw.str.len));
  } else if constexpr (std::is_floating_point_v<T>) {
    const client::Result<double> parsed = value.as_f64();
    if (!parsed.ok()) {
      return client::Result<T>(parsed.status(), parsed.error());
    }
    return client::Result<T>(static_cast<T>(parsed.value()));
  } else if constexpr (std::is_integral_v<T> && std::is_unsigned_v<T>) {
    if (value.kind() == static_cast<uint32_t>(WY_VALUE_U64)) {
      return client::Result<T>(static_cast<T>(value.raw().u64));
    }
    const client::Result<int64_t> parsed = value.as_i64();
    if (!parsed.ok()) {
      return client::Result<T>(parsed.status(), parsed.error());
    }
    return client::Result<T>(static_cast<T>(parsed.value()));
  } else if constexpr (std::is_integral_v<T>) {
    const client::Result<int64_t> parsed = value.as_i64();
    if (!parsed.ok()) {
      return client::Result<T>(parsed.status(), parsed.error());
    }
    return client::Result<T>(static_cast<T>(parsed.value()));
  } else {
    return client::Result<T>(client::Status(WY_ERR_UNSUPPORTED));
  }
}

template <typename T>
inline bool AssignStateValue(const client::Value& value, T* out) {
  if constexpr (std::is_same_v<T, std::string>) {
    const wy_value& raw = value.raw();
    if (raw.kind != WY_VALUE_STR || (raw.str.data == nullptr && raw.str.len != 0)) {
      return false;
    }
    if (raw.str.len == 0) {
      out->clear();
    } else {
      out->assign(raw.str.data, raw.str.len);
    }
    return true;
  } else {
    client::Result<T> parsed = StateFromValue<T>(value);
    if (!parsed.ok()) {
      return false;
    }
    *out = std::move(parsed).value();
    return true;
  }
}

// Borrows the UTF-8 bytes of a runtime-representable scalar/string value for
// the duration of an ABI call; opaque values are encoded into a local Value.
template <typename T>
inline client::Value StateToBorrowedValue(const T& value) {
  if constexpr (std::is_same_v<T, std::string>) {
    wy_value raw = wy_value_zero();
    raw.kind = WY_VALUE_STR;
    raw.str.len = static_cast<uint32_t>(value.size());
    raw.str.flags = WY_STR_BORROWED;
    raw.str.data = value.empty() ? nullptr : value.data();
    return client::Value::borrowed(raw);
  } else {
    return StateToValue<T>(value);
  }
}

template <typename T>
inline client::Result<client::Value> EncodeStateValue(const T& value) {
  if constexpr (kStateOpaqueCodec<T>) {
    const uint64_t type_id = static_cast<uint64_t>(StateCodec<T>::type_id);
    if (type_id == 0) {
      return client::Result<client::Value>(client::Status(WY_ERR_INVALID_ARGUMENT));
    }
    std::string bytes;
    if (!static_cast<bool>(StateCodec<T>::encode(value, bytes))) {
      return client::Result<client::Value>(client::Status(WY_ERR_INVALID_ARGUMENT));
    }
    if (bytes.size() > static_cast<size_t>(WY_VALUE_OPAQUE_MAX_BYTES)) {
      return client::Result<client::Value>(client::Status(WY_ERR_LIMIT));
    }
    return client::Result<client::Value>(client::Value::from_opaque(type_id, bytes));
  } else if constexpr (std::is_same_v<T, std::string>) {
    return client::Result<client::Value>(StateToBorrowedValue<T>(value));
  } else {
    return client::Result<client::Value>(StateToValue<T>(value));
  }
}

template <typename T>
inline std::optional<Subscription> TryBindProperty(const State<T>& state, Element& target,
                                                   uint32_t property) {
  if (!state.runtime_backed() || !target.valid()) {
    return std::nullopt;
  }
  client::Store store = state.native_store();
  if (!store.valid()) {
    return std::nullopt;
  }
  client::Result<client::Binding> bound = store.bind_slice(
      state.store_slice(), state.store_key(), target.context(), target.component(), property);
  if (!bound.ok()) {
    return std::nullopt;
  }
  auto holder = std::make_shared<client::Binding>(std::move(bound).value());
  Subscription subscription([holder]() { holder->reset(); });
  return std::optional<Subscription>(std::move(subscription));
}

}  // namespace detail

template <typename T>
class State {
 public:
  using Listener = std::function<void(const T&)>;

 private:
  struct Core {
    Core() = default;

    void InitOwned(T initial) {
      cached_ = initial;
      if constexpr (detail::kStateRuntimeCodec<T>) {
        client::Result<client::Value> initial_value = detail::EncodeStateValue<T>(initial);
        client::Result<client::App> created = client::App::create();
        if (initial_value.ok() && created.ok()) {
          owned_app_ = std::make_shared<client::App>(std::move(created).value());
          store_ = owned_app_->store();
          client::SliceDesc desc;
          desc.id = 1;
          desc.name = "state";
          client::FieldDesc field;
          field.key = 1;
          field.value_kind = detail::StateValueKind<T>();
          field.name = "value";
          desc.fields.push_back(field);
          client::Result<client::Slice> slice = store_.create_slice(desc);
          if (slice.ok()) {
            slice_ = std::move(slice).value();
            slice_id_ = slice_->id();
            key_ = 1;
            runtime_enabled_ = true;
            const client::Result<void> stored = store_.set(slice_id_, key_, initial_value.value());
            if (!stored.ok()) {
              slice_.reset();
              slice_id_ = 0;
              runtime_enabled_ = false;
            }
          }
        }
      }
    }

    client::Result<void> AttachCreated(client::App& app, uint64_t slice_id, uint64_t key,
                                       const T& initial, client::StoreScope scope, uint64_t owner,
                                       std::string_view name) {
      if constexpr (!detail::kStateRuntimeCodec<T>) {
        return client::Result<void>(client::Status(WY_ERR_UNSUPPORTED));
      } else {
        if (slice_id == 0 || key == 0 || key == WY_STORE_KEY_ANY) {
          return client::Result<void>(client::Status(WY_ERR_INVALID_ARGUMENT));
        }
        client::Result<client::Value> initial_value = detail::EncodeStateValue<T>(initial);
        if (!initial_value.ok()) {
          return client::Result<void>(initial_value.status(), initial_value.error());
        }
        external_app_ = &app;
        store_ = app.store();
        client::SliceDesc desc;
        desc.id = slice_id;
        desc.scope = scope;
        desc.owner = owner;
        desc.name = std::string(name);
        client::FieldDesc field;
        field.key = key;
        field.value_kind = detail::StateValueKind<T>();
        field.name = "value";
        desc.fields.push_back(field);
        client::Result<client::Slice> slice = store_.create_slice(desc);
        if (!slice.ok()) {
          return client::Result<void>(slice.status(), slice.error());
        }
        slice_ = std::move(slice).value();
        slice_id_ = slice_->id();
        key_ = key;
        runtime_enabled_ = true;
        client::Result<void> stored = store_.set(slice_id_, key_, initial_value.value());
        if (!stored.ok()) {
          slice_.reset();
          slice_id_ = 0;
          runtime_enabled_ = false;
          return stored;
        }
        cached_ = initial;
        return client::success();
      }
    }

    client::Result<void> AttachExisting(client::App& app, client::StoreSlice slice, uint64_t key,
                                        const T& fallback) {
      if constexpr (!detail::kStateRuntimeCodec<T>) {
        return client::Result<void>(client::Status(WY_ERR_UNSUPPORTED));
      } else {
        if (slice == 0 || key == 0 || key == WY_STORE_KEY_ANY) {
          return client::Result<void>(client::Status(WY_ERR_INVALID_ARGUMENT));
        }
        external_app_ = &app;
        store_ = app.store();
        slice_id_ = slice;
        key_ = key;
        runtime_enabled_ = true;
        client::Result<client::Value> existing = store_.get(slice, key);
        if (existing.ok()) {
          client::Result<T> parsed = detail::StateFromValue<T>(existing.value());
          if (!parsed.ok()) {
            runtime_enabled_ = false;
            return client::Result<void>(parsed.status(), parsed.error());
          }
          cached_ = std::move(parsed).value();
          return client::success();
        }
        if (!existing.status().is(WY_ERR_NOT_FOUND)) {
          runtime_enabled_ = false;
          return client::Result<void>(existing.status(), existing.error());
        }
        client::Result<client::Value> fallback_value = detail::EncodeStateValue<T>(fallback);
        if (!fallback_value.ok()) {
          runtime_enabled_ = false;
          return client::Result<void>(fallback_value.status(), fallback_value.error());
        }
        client::Result<void> stored = store_.set(slice, key, fallback_value.value());
        if (!stored.ok()) {
          runtime_enabled_ = false;
          return stored;
        }
        cached_ = fallback;
        return client::success();
      }
    }

    bool RuntimeEnabled() const { return runtime_enabled_; }

    const T& Get() const {
      if constexpr (detail::kStateRuntimeCodec<T>) {
        if (runtime_enabled_) {
          client::Result<client::Value> stored = store_.get(slice_id_, key_);
          if (stored.ok()) {
            (void)detail::AssignStateValue<T>(stored.value(), &cached_);
          }
        }
      }
      return cached_;
    }

    client::Result<T> Read() const {
      if constexpr (detail::kStateRuntimeCodec<T>) {
        if (runtime_enabled_) {
          client::Result<client::Value> stored = store_.get(slice_id_, key_);
          if (!stored.ok()) {
            return client::Result<T>(stored.status(), stored.error());
          }
          return detail::StateFromValue<T>(stored.value());
        }
      }
      return client::Result<T>(cached_);
    }

    client::Result<void> TrySet(const T& value) {
      if constexpr (detail::kStateRuntimeCodec<T>) {
        if (runtime_enabled_) {
          client::Result<client::Value> encoded = detail::EncodeStateValue<T>(value);
          if (!encoded.ok()) {
            return client::Result<void>(encoded.status(), encoded.error());
          }
          const client::Result<void> stored = store_.set(slice_id_, key_, encoded.value());
          if (!stored.ok()) {
            return stored;
          }
          cached_ = value;
          return client::success();
        }
      }
      cached_ = value;
      const auto snapshot = listeners;
      for (const auto& entry : snapshot) {
        if (entry.second) {
          entry.second(cached_);
        }
      }
      return client::success();
    }

    std::shared_ptr<client::App> owned_app_;
    client::App* external_app_ = nullptr;
    client::Store store_;
    std::optional<client::Slice> slice_;
    uint64_t slice_id_ = 0;
    uint64_t key_ = 1;
    bool runtime_enabled_ = false;
    mutable T cached_{};
    std::vector<std::pair<uint64_t, Listener>> listeners;
    uint64_t next_id_ = 1;
  };

 public:
  State() : State(T{}) {}

  explicit State(T value) : core_(std::make_shared<Core>()) { core_->InitOwned(std::move(value)); }

  static client::Result<State<T>> create(client::App& app, uint64_t slice_id, T value,
                                         uint64_t key = 1,
                                         client::StoreScope scope = client::StoreScope::kApp,
                                         uint64_t owner = 0, std::string_view name = "state") {
    auto core = std::make_shared<Core>();
    const client::Result<void> attached =
        core->AttachCreated(app, slice_id, key, value, scope, owner, name);
    if (!attached.ok()) {
      return client::Result<State<T>>(attached.status(), attached.error());
    }
    return client::Result<State<T>>(State<T>(std::move(core)));
  }

  static client::Result<State<T>> create(UiContext& ui, uint64_t slice_id, T value,
                                         uint64_t key = 1,
                                         client::StoreScope scope = client::StoreScope::kApp,
                                         uint64_t owner = 0, std::string_view name = "state") {
    if (ui.runtime() == nullptr) {
      return client::Result<State<T>>(client::Status(WY_ERR_INVALID_HANDLE));
    }
    return create(*ui.runtime(), slice_id, std::move(value), key, scope, owner, name);
  }

  static client::Result<State<T>> attach(client::App& app, client::StoreSlice slice, uint64_t key,
                                         T fallback) {
    auto core = std::make_shared<Core>();
    const client::Result<void> attached = core->AttachExisting(app, slice, key, fallback);
    if (!attached.ok()) {
      return client::Result<State<T>>(attached.status(), attached.error());
    }
    return client::Result<State<T>>(State<T>(std::move(core)));
  }

  const T& get() const { return core_->Get(); }
  const T& operator*() const { return get(); }
  const T* operator->() const { return &get(); }

  void set(const T& value) { (void)try_set(value); }

  client::Result<void> try_set(const T& value) { return core_->TrySet(value); }

  client::Result<T> read() const { return core_->Read(); }

  template <typename F>
  void update(F&& update) {
    set(update(get()));
  }

  [[nodiscard]] Subscription subscribe(Listener listener) const {
    const std::shared_ptr<Core> core = core_;
    if constexpr (detail::kStateRuntimeCodec<T>) {
      if (core && core->RuntimeEnabled()) {
        client::Result<client::StoreSubscription> subscribed = core->store_.subscribe(
            core->slice_id_, core->key_,
            [weak = std::weak_ptr<Core>(core), listener = std::move(listener)](
                uint64_t, const client::Value*, const client::Value* new_value) mutable {
              if (new_value == nullptr) {
                return;
              }
              const std::shared_ptr<Core> locked = weak.lock();
              if (!locked) {
                return;
              }
              if (!detail::AssignStateValue<T>(*new_value, &locked->cached_)) {
                return;
              }
              if (listener) {
                listener(locked->cached_);
              }
            });
        if (subscribed.ok()) {
          auto holder = std::make_shared<client::StoreSubscription>(std::move(subscribed).value());
          return Subscription([holder]() { holder->reset(); });
        }
        return Subscription();
      }
    }
    const uint64_t id = core->next_id_++;
    core->listeners.emplace_back(id, std::move(listener));
    std::weak_ptr<Core> weak = core;
    return Subscription([weak, id]() {
      if (const std::shared_ptr<Core> locked = weak.lock()) {
        for (auto it = locked->listeners.begin(); it != locked->listeners.end(); ++it) {
          if (it->first == id) {
            locked->listeners.erase(it);
            return;
          }
        }
      }
    });
  }

  bool runtime_backed() const { return core_ && core_->RuntimeEnabled(); }
  client::Store native_store() const { return core_->store_; }
  client::StoreSlice store_slice() const { return core_->slice_id_; }
  uint64_t store_key() const { return core_->key_; }
  client::App* runtime_app() const {
    if (!core_) {
      return nullptr;
    }
    return core_->owned_app_ ? core_->owned_app_.get() : core_->external_app_;
  }

 private:
  explicit State(std::shared_ptr<Core> core) : core_(std::move(core)) {}

  std::shared_ptr<Core> core_;
};

template <typename T, typename Setter>
Subscription bind(const State<T>& state, Setter setter) {
  setter(state.get());
  return state.subscribe([setter = std::move(setter)](const T& value) mutable { setter(value); });
}

inline Subscription bind_text(Text& target, const State<std::string>& state) {
  std::optional<Subscription> runtime = detail::TryBindProperty(state, target, WY_PROP_TEXT);
  if (runtime.has_value()) {
    return std::move(runtime).value();
  }
  return bind(state, [&target](const std::string& value) { target.text(value); });
}

inline Subscription bind_value(Input& target, const State<std::string>& state) {
  std::optional<Subscription> runtime = detail::TryBindProperty(state, target, WY_PROP_TEXT);
  if (runtime.has_value()) {
    return std::move(runtime).value();
  }
  return bind(state, [&target](const std::string& value) {
    const auto current = target.value();
    if (!current.ok() || current.value() != value) {
      target.value(value);
    }
  });
}

inline Subscription bind_value(TextArea& target, const State<std::string>& state) {
  std::optional<Subscription> runtime = detail::TryBindProperty(state, target, WY_PROP_TEXT);
  if (runtime.has_value()) {
    return std::move(runtime).value();
  }
  return bind(state, [&target](const std::string& value) {
    const auto current = target.value();
    if (!current.ok() || current.value() != value) {
      target.value(value);
    }
  });
}

inline Subscription bind_value(Range& target, const State<double>& state) {
  std::optional<Subscription> runtime = detail::TryBindProperty(state, target, WY_PROP_VALUE);
  if (runtime.has_value()) {
    return std::move(runtime).value();
  }
  return bind(state, [&target](double value) { target.value(value); });
}

inline Subscription bind_checked(Checkbox& target, const State<bool>& state) {
  std::optional<Subscription> runtime = detail::TryBindProperty(state, target, WY_PROP_CHECKED);
  if (runtime.has_value()) {
    return std::move(runtime).value();
  }
  return bind(state, [&target](bool value) { target.checked(value); });
}

inline Subscription bind_checked(Toggle& target, const State<bool>& state) {
  std::optional<Subscription> runtime = detail::TryBindProperty(state, target, WY_PROP_CHECKED);
  if (runtime.has_value()) {
    return std::move(runtime).value();
  }
  return bind(state, [&target](bool value) { target.checked(value); });
}

inline Subscription bind_selected(Radio& target, const State<bool>& state) {
  std::optional<Subscription> runtime = detail::TryBindProperty(state, target, WY_PROP_CHECKED);
  if (runtime.has_value()) {
    return std::move(runtime).value();
  }
  return bind(state, [&target](bool value) { target.selected(value); });
}

inline Subscription bind_progress(ProgressBar& target, const State<double>& state) {
  std::optional<Subscription> runtime = detail::TryBindProperty(state, target, WY_PROP_PROGRESS);
  if (runtime.has_value()) {
    return std::move(runtime).value();
  }
  return bind(state, [&target](double value) { target.progress(value); });
}

inline Subscription bind_count(Badge& target, const State<int64_t>& state) {
  std::optional<Subscription> runtime = detail::TryBindProperty(state, target, WY_PROP_COUNT);
  if (runtime.has_value()) {
    return std::move(runtime).value();
  }
  return bind(state, [&target](int64_t value) { target.count(value); });
}

inline Subscription bind_enabled(Element& target, const State<bool>& state) {
  std::optional<Subscription> runtime = detail::TryBindProperty(state, target, WY_PROP_ENABLED);
  if (runtime.has_value()) {
    return std::move(runtime).value();
  }
  return bind(state, [&target](bool value) { target.enabled(value); });
}

inline Subscription bind_visible(Element& target, const State<bool>& state) {
  std::optional<Subscription> runtime = detail::TryBindProperty(state, target, WY_PROP_VISIBLE);
  if (runtime.has_value()) {
    return std::move(runtime).value();
  }
  return bind(state, [&target](bool value) { target.visible(value); });
}

}  // namespace wenyi::ui
