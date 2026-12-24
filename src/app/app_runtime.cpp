// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Application runtime state graph. This file owns the C ABI boundary for the
// store, transactions, selectors, subscriptions and reactive component property
// bindings. The runtime is intentionally separate from the retained scene; it
// mutates components only through the public component ABI.

#include "wenyi/wenyi_app.h"

#include "app/app_runtime_internal.h"

#include "core/debug_control.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace wenyi::app {
namespace {

constexpr uint32_t kMaxFields = 4096;
constexpr uint32_t kMaxDependencies = 4096;
constexpr uint32_t kMaxNameBytes = 4096;
constexpr uint32_t kMaxWindows = 1024;
constexpr uint32_t kMaxMessageSubscriptions = 4096;
constexpr uint32_t kMaxQueuedMessages = 4096;
constexpr uint32_t kMaxPendingRequests = 4096;
constexpr uint32_t kMaxPages = 256;
constexpr uint32_t kMaxChildren = 4096;
constexpr uint32_t kMaxContextKeys = 4096;
constexpr uint32_t kMaxBoundaryDepth = 256;

wy_status CopyValue(const wy_value& source, wy_value* out) {
  if (out == nullptr || out->kind != WY_VALUE_NONE) {
    return WY_ERR_INVALID_STATE;
  }
  return wy_value_copy(out, &source);
}

void SetError(wy_app* app, wy_status status, const char* operation,
              std::string_view message) noexcept {
  if (app == nullptr) {
    return;
  }
  try {
    app->runtime.last_status = status;
    app->runtime.last_operation = operation == nullptr ? "" : operation;
    app->runtime.last_error.assign(message.data(), message.size());
  } catch (...) {
  }
}

wy_status Fail(wy_app* app, wy_status status, const char* operation,
               std::string_view message) noexcept {
  SetError(app, status, operation, message);
  return status;
}

uint64_t SteadyNowNs() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count());
}

uint64_t RuntimeNowNs(Runtime& runtime) {
  uint64_t observed = 0;
  if (runtime.clock_injected && runtime.clock_fn != nullptr) {
    try {
      observed = runtime.clock_fn(runtime.clock_user);
    } catch (...) {
      observed = runtime.clock_initialized ? runtime.last_clock_ns : SteadyNowNs();
    }
  } else {
    observed = SteadyNowNs();
  }
  if (!runtime.clock_initialized || observed > runtime.last_clock_ns) {
    runtime.last_clock_ns = observed;
    runtime.clock_initialized = true;
  }
  return runtime.last_clock_ns;
}

uint64_t RuntimeNowNsForPost(wy_app* app) {
  if (app != nullptr && std::this_thread::get_id() == app->runtime.owner) {
    return RuntimeNowNs(app->runtime);
  }
  return SteadyNowNs();
}

// Small cycle/duplicate guard that avoids heap nodes for the common short
// chain or child list; larger sets fall back to a hash set.
class SmallIdSet {
 public:
  bool insert(uint64_t id) {
    if (overflow_.empty()) {
      for (size_t index = 0; index < count_; ++index) {
        if (ids_[index] == id) {
          return false;
        }
      }
      if (count_ < kInlineCapacity) {
        ids_[count_++] = id;
        return true;
      }
      overflow_.reserve(kInlineCapacity * 2);
      for (size_t index = 0; index < count_; ++index) {
        overflow_.insert(ids_[index]);
      }
    }
    return overflow_.insert(id).second;
  }

  bool contains(uint64_t id) const {
    if (!overflow_.empty()) {
      return overflow_.find(id) != overflow_.end();
    }
    for (size_t index = 0; index < count_; ++index) {
      if (ids_[index] == id) {
        return true;
      }
    }
    return false;
  }

 private:
  static constexpr size_t kInlineCapacity = 32;
  uint64_t ids_[kInlineCapacity] = {};
  size_t count_ = 0;
  std::unordered_set<uint64_t> overflow_;
};

uint64_t HashStableKey(std::string_view text) {
  uint64_t hash = UINT64_C(1469598103934665603);
  for (unsigned char byte : text) {
    hash ^= static_cast<uint64_t>(byte);
    hash *= UINT64_C(1099511628211);
  }
  return hash == 0 ? 1 : hash;
}

template <typename History, typename Record>
void PushBoundedHistory(History& history, uint64_t& dropped, Record&& record) {
  if (history.size() >= kRuntimeHistoryLimit) {
    ++dropped;
  }
  history.push_back(std::forward<Record>(record));
}

void RecordMessageHistory(Runtime& runtime, MessageHistoryEvent event, wy_app_window sender,
                          wy_app_window target, wy_app_message message, wy_app_request request,
                          wy_status status, bool broadcast, uint32_t payload_kind) {
  MessageHistoryRecord record;
  record.sequence = runtime.next_message_history_sequence++;
  record.event = static_cast<uint32_t>(event);
  record.payload_kind = payload_kind;
  record.sender = sender;
  record.target = target;
  record.message = message;
  record.request = request;
  record.status = status;
  record.broadcast = broadcast ? 1u : 0u;
  record.clock_ns = runtime.clock_initialized ? runtime.last_clock_ns : 0;
  PushBoundedHistory(runtime.message_history, runtime.message_history_dropped, std::move(record));
}

void RecordTaskHistoryLocked(Runtime& runtime, TaskHistoryEvent event, const Task& task,
                             wy_status status, uint64_t clock_ns) {
  TaskHistoryRecord record;
  record.sequence = runtime.next_task_history_sequence++;
  record.event = static_cast<uint32_t>(event);
  record.status = status;
  record.task = task.id;
  record.owner_window = task.owner_window;
  record.owner_page = task.owner_page;
  record.deadline_ns = task.deadline_ns;
  record.clock_ns = clock_ns;
  record.timed = task.timed ? 1u : 0u;
  PushBoundedHistory(runtime.task_history, runtime.task_history_dropped, std::move(record));
}

bool IsApp(const wy_app* app) {
  return app != nullptr && app->magic == kAppMagic && app->runtime.alive;
}

wy_app* AppFromStore(wy_store* store) {
  if (store == nullptr || store->magic != kStoreMagic || store->app == nullptr) {
    return nullptr;
  }
  return store->app;
}

template <typename Fn>
wy_status Guard(wy_app* app, const char* operation, Fn&& fn) noexcept {
  if (!IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (std::this_thread::get_id() != app->runtime.owner) {
    return Fail(app, WY_ERR_WRONG_THREAD, operation, "call is not on the owner thread");
  }
  try {
    return fn();
  } catch (const std::bad_alloc&) {
    return Fail(app, WY_ERR_OUT_OF_MEMORY, operation, "allocation failed");
  } catch (...) {
    return Fail(app, WY_ERR_INVALID_STATE, operation, "runtime operation failed");
  }
}

Slice* FindSlice(Runtime& runtime, wy_store_slice id) {
  const auto found = FindKeySmall(runtime.slices, id);
  return found == runtime.slices.end() ? nullptr : &found->second;
}

Selector* FindSelector(Runtime& runtime, wy_selector id) {
  const auto found = runtime.selectors.find(id);
  if (found == runtime.selectors.end() || !found->second.valid) {
    return nullptr;
  }
  return &found->second;
}

bool ValidName(const wy_str& name) {
  if (name.len > kMaxNameBytes) {
    return false;
  }
  return name.len == 0 || name.data != nullptr;
}

std::string CopyName(const wy_str& name) {
  if (!ValidName(name) || name.len == 0) {
    return std::string();
  }
  return std::string(name.data, name.len);
}

bool ValidFieldKind(uint32_t kind) {
  return kind == WY_VALUE_UNKNOWN || (kind > WY_VALUE_NONE && kind <= WY_VALUE_OPAQUE);
}

void ReleaseReturnedOwnedValue(wy_value* value) {
  if (value == nullptr || (value->flags & WY_VALUE_FLAG_OWNED) == 0) {
    return;
  }
  if (value->kind == WY_VALUE_OPAQUE ||
      (value->kind == WY_VALUE_STR && (value->str.flags & WY_STR_OWNED) != 0)) {
    (void)wy_value_release(value);
  }
}

wy_status ValidateValueForField(const wy_value& value, const Field& field) {
  if (value.kind <= WY_VALUE_NONE || !ValidStoredValue(value)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if ((field.flags & WY_STORE_FIELD_READ_ONLY) != 0) {
    return WY_ERR_READ_ONLY;
  }
  if (field.kind != WY_VALUE_UNKNOWN && field.kind != value.kind) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  return WY_OK;
}

wy_status BuildSchema(Schema& schema, const wy_store_field_desc* fields, uint32_t field_count) {
  if (field_count > kMaxFields || (field_count != 0 && fields == nullptr)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  schema.fields.clear();
  for (uint32_t index = 0; index < field_count; ++index) {
    const wy_store_field_desc& descriptor = fields[index];
    if (descriptor.struct_size < WY_STORE_FIELD_DESC_MIN_SIZE ||
        (descriptor.flags & ~(WY_STORE_FIELD_READ_ONLY | WY_STORE_FIELD_REQUIRED)) != 0 ||
        descriptor.key == 0 || descriptor.key == WY_STORE_KEY_ANY || descriptor.reserved != 0 ||
        !ValidFieldKind(descriptor.value_kind) || !ValidName(descriptor.name)) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    Field field;
    field.key = descriptor.key;
    field.kind = descriptor.value_kind;
    field.flags = descriptor.flags;
    field.name = CopyName(descriptor.name);
    if (!schema.fields.emplace(field.key, std::move(field)).second) {
      return WY_ERR_ALREADY_EXISTS;
    }
  }
  return WY_OK;
}

wy_status ValidateValuesAgainstSchema(const Schema& schema, const wy_app_value* values,
                                      uint32_t value_count, bool allow_read_only,
                                      bool require_required) {
  if (value_count != 0 && values == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (value_count > kMaxFields) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  // Most component props and route parameter lists are tiny; a direct scan
  // avoids allocating hash nodes per call on those hot paths.
  const bool use_set = value_count > 16;
  std::unordered_set<uint64_t> seen;
  if (use_set) {
    seen.reserve(value_count);
  }
  for (uint32_t index = 0; index < value_count; ++index) {
    const wy_app_value& entry = values[index];
    if (entry.key == 0 || entry.key == WY_STORE_KEY_ANY) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    const Field* field = schema.FindField(entry.key);
    if (field == nullptr) {
      return WY_ERR_NOT_FOUND;
    }
    if (!allow_read_only && (field->flags & WY_STORE_FIELD_READ_ONLY) != 0) {
      return WY_ERR_READ_ONLY;
    }
    if (entry.value.kind <= WY_VALUE_NONE || !ValidStoredValue(entry.value) ||
        (field->kind != WY_VALUE_UNKNOWN && field->kind != entry.value.kind)) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    if (use_set) {
      if (!seen.insert(entry.key).second) {
        return WY_ERR_ALREADY_EXISTS;
      }
    } else {
      for (uint32_t previous = 0; previous < index; ++previous) {
        if (values[previous].key == entry.key) {
          return WY_ERR_ALREADY_EXISTS;
        }
      }
    }
  }
  if (require_required) {
    for (const auto& entry : schema.fields) {
      if ((entry.second.flags & WY_STORE_FIELD_REQUIRED) == 0) {
        continue;
      }
      bool present = false;
      if (use_set) {
        present = seen.find(entry.first) != seen.end();
      } else {
        for (uint32_t index = 0; index < value_count; ++index) {
          if (values[index].key == entry.first) {
            present = true;
            break;
          }
        }
      }
      if (!present) {
        return WY_ERR_INVALID_ARGUMENT;
      }
    }
  }
  return WY_OK;
}

wy_status StoreSchemaValues(std::unordered_map<uint64_t, OwnedValue>& target,
                            const wy_app_value* values, uint32_t value_count) {
  for (uint32_t index = 0; index < value_count; ++index) {
    OwnedValue next;
    const wy_status status = next.Set(values[index].value);
    if (status != WY_OK) {
      return status;
    }
    const auto found = target.find(values[index].key);
    if (found == target.end()) {
      target.emplace(values[index].key, std::move(next));
    } else {
      found->second = std::move(next);
    }
  }
  return WY_OK;
}

ComponentDef* FindComponentDef(Runtime& runtime, uint64_t id) {
  const auto found = runtime.component_defs.find(id);
  if (found == runtime.component_defs.end() || !found->second.valid) {
    return nullptr;
  }
  return &found->second;
}

ComponentInstance* FindComponentInstance(Runtime& runtime, uint64_t id) {
  const auto found = runtime.component_instances.find(id);
  if (found == runtime.component_instances.end() || found->second.destroyed) {
    return nullptr;
  }
  return &found->second;
}

void EraseBindingsForComponent(Runtime& runtime, wy_component component) {
  for (auto it = runtime.binding_order.begin(); it != runtime.binding_order.end();) {
    const auto found = runtime.bindings.find(*it);
    if (found != runtime.bindings.end() && found->second.component == component) {
      runtime.bindings.erase(found);
      it = runtime.binding_order.erase(it);
    } else {
      ++it;
    }
  }
}

void EraseBindingsForSlice(Runtime& runtime, uint64_t slice) {
  for (auto it = runtime.binding_order.begin(); it != runtime.binding_order.end();) {
    const auto found = runtime.bindings.find(*it);
    if (found != runtime.bindings.end() && found->second.source == WY_BINDING_SOURCE_SLICE &&
        found->second.slice == slice) {
      runtime.bindings.erase(found);
      it = runtime.binding_order.erase(it);
    } else {
      ++it;
    }
  }
}

void EraseBindingsForSelector(Runtime& runtime, uint64_t selector) {
  for (auto it = runtime.binding_order.begin(); it != runtime.binding_order.end();) {
    const auto found = runtime.bindings.find(*it);
    if (found != runtime.bindings.end() && found->second.source == WY_BINDING_SOURCE_SELECTOR &&
        found->second.selector == selector) {
      runtime.bindings.erase(found);
      it = runtime.binding_order.erase(it);
    } else {
      ++it;
    }
  }
}

void EraseSubscriptionsForSlice(Runtime& runtime, uint64_t slice) {
  for (auto it = runtime.subscription_order.begin(); it != runtime.subscription_order.end();) {
    const auto found = runtime.subscriptions.find(*it);
    if (found != runtime.subscriptions.end() && found->second.slice == slice) {
      runtime.subscriptions.erase(found);
      it = runtime.subscription_order.erase(it);
    } else {
      ++it;
    }
  }
}

void EraseSubscriptionsForSelector(Runtime& runtime, uint64_t selector) {
  for (auto it = runtime.selector_subscription_order.begin();
       it != runtime.selector_subscription_order.end();) {
    const auto found = runtime.selector_subscriptions.find(*it);
    if (found != runtime.selector_subscriptions.end() && found->second.selector == selector) {
      runtime.selector_subscriptions.erase(found);
      it = runtime.selector_subscription_order.erase(it);
    } else {
      ++it;
    }
  }
}

void InvalidateSelectorsForSlice(Runtime& runtime, uint64_t slice) {
  for (auto& entry : runtime.selectors) {
    Selector& selector = entry.second;
    for (const Dependency& dependency : selector.dependencies) {
      if (dependency.slice == slice) {
        selector.valid = false;
        selector.dirty = true;
        break;
      }
    }
  }
}

void DestroySliceInternal(Runtime& runtime, uint64_t slice_id) {
  EraseBindingsForSlice(runtime, slice_id);
  EraseSubscriptionsForSlice(runtime, slice_id);
  InvalidateSelectorsForSlice(runtime, slice_id);
  runtime.slices.erase(slice_id);
  runtime.destroyed_slices.insert(slice_id);
}

void MarkSelectorsDirty(Runtime& runtime, uint64_t slice, uint64_t key) {
  for (auto& entry : runtime.selectors) {
    Selector& selector = entry.second;
    if (!selector.valid) {
      continue;
    }
    for (const Dependency& dependency : selector.dependencies) {
      if (dependency.slice == slice &&
          (dependency.key == WY_STORE_KEY_ANY || dependency.key == key)) {
        selector.dirty = true;
        break;
      }
    }
  }
}

wy_status ComputeSelector(wy_app* app, Selector& selector, bool* out_changed = nullptr) {
  if (out_changed != nullptr) {
    *out_changed = false;
  }
  if (!selector.valid) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (!selector.dirty) {
    return WY_OK;
  }
  if (selector.compute == nullptr) {
    return Fail(app, WY_ERR_INVALID_STATE, "selector.get", "selector has no compute callback");
  }
  wy_value result = wy_value_zero();
  const wy_status status = selector.compute(selector.user, &result);
  if (status != WY_OK) {
    return Fail(app, status, "selector.get", "selector compute failed");
  }
  if (result.kind == WY_VALUE_NONE || !ValidStoredValue(result)) {
    return Fail(app, WY_ERR_INVALID_STATE, "selector.get", "selector returned an invalid value");
  }
  OwnedValue next;
  const wy_status copy_status = next.Set(result);
  if (copy_status != WY_OK) {
    return Fail(app, copy_status, "selector.get", "selector value copy failed");
  }
  const bool changed = !selector.has_value || wy_value_equal(&selector.value.value, &result) == 0;
  if (out_changed != nullptr) {
    *out_changed = changed;
  }
  ReleaseReturnedOwnedValue(&result);
  selector.value = std::move(next);
  selector.has_value = true;
  selector.dirty = false;
  ++selector.evaluations;
  selector.last_evaluation_sequence = app->runtime.commit_sequence;
  return WY_OK;
}

wy_status ApplyBinding(wy_app* app, Binding& binding, bool* remove) {
  *remove = false;
  const wy_value* value = nullptr;
  if (binding.source == WY_BINDING_SOURCE_SLICE) {
    Slice* slice = FindSlice(app->runtime, binding.slice);
    if (slice == nullptr) {
      *remove = true;
      return WY_ERR_INVALID_HANDLE;
    }
    const OwnedValue* stored = slice->FindValue(binding.key);
    value = stored == nullptr ? nullptr : &stored->value;
  } else {
    Selector* selector = FindSelector(app->runtime, binding.selector);
    if (selector == nullptr) {
      *remove = true;
      return WY_ERR_INVALID_HANDLE;
    }
    const wy_status status = ComputeSelector(app, *selector);
    if (status != WY_OK) {
      *remove = true;
      return status;
    }
    value = selector->has_value ? &selector->value.value : nullptr;
  }

  if (value == nullptr) {
    if ((binding.flags & WY_BINDING_RESET_ON_MISSING) == 0) {
      return WY_OK;
    }
    if (!binding.has_applied) {
      return WY_OK;
    }
    const wy_status reset_status =
        wy_component_reset(binding.context, binding.component, binding.property);
    if (reset_status == WY_ERR_INVALID_HANDLE || reset_status == WY_ERR_INVALID_STATE) {
      *remove = true;
    }
    if (reset_status == WY_OK) {
      binding.has_applied = false;
      binding.applied.Reset();
    }
    return reset_status;
  }

  if (binding.has_applied) {
    if (wy_value_equal(&binding.applied.value, value) != 0) {
      return WY_OK;
    }
  }
  const wy_status status =
      wy_component_set(binding.context, binding.component, binding.property, value);
  if (status == WY_ERR_INVALID_HANDLE || status == WY_ERR_INVALID_STATE) {
    *remove = true;
    return status;
  }
  if (status != WY_OK) {
    return status;
  }
  const wy_status copy_status = binding.applied.Set(*value);
  if (copy_status != WY_OK) {
    return copy_status;
  }
  binding.has_applied = true;
  return WY_OK;
}

bool HasStoreObservers(const Runtime& runtime) {
  return !runtime.selector_order.empty() || !runtime.binding_order.empty() ||
         !runtime.subscription_order.empty() || !runtime.selector_subscription_order.empty();
}

void CommitSingleChangeNoObservers(wy_app* app, Slice& slice, uint64_t key) {
  Runtime& runtime = app->runtime;
  ++runtime.commit_sequence;
  ++slice.version;
  runtime.notifying = true;
  struct NotifyingScope {
    Runtime& runtime;
    ~NotifyingScope() { runtime.notifying = false; }
  } notifying_scope{runtime};
  if (runtime.context != nullptr) {
    wenyi::DebugAfterState(app, slice.id, key);
  }
}

wy_status DispatchCommittedChanges(wy_app* app, const Change* changes, size_t count,
                                   Slice* direct_slice = nullptr) {
  Runtime& runtime = app->runtime;
  if (count == 0) {
    return WY_OK;
  }
  ++runtime.commit_sequence;
  if (count == 1 && direct_slice != nullptr && direct_slice->id == changes[0].slice) {
    ++direct_slice->version;
  } else {
    for (size_t index = 0; index < count; ++index) {
      const auto slice = FindKeySmall(runtime.slices, changes[index].slice);
      if (slice != runtime.slices.end()) {
        ++slice->second.version;
      }
    }
  }
  runtime.notifying = true;
  struct NotifyingScope {
    Runtime& runtime;
    ~NotifyingScope() { runtime.notifying = false; }
  } notifying_scope{runtime};
  if (!HasStoreObservers(runtime)) {
    // No selectors, bindings or subscriptions can observe this commit; only
    // the optional debug state hook remains.
    if (runtime.context != nullptr) {
      for (size_t index = 0; index < count; ++index) {
        wenyi::DebugAfterState(app, changes[index].slice, changes[index].key);
      }
    }
    return WY_OK;
  }
  wy_status first_error = WY_OK;

  // Selectors observe the committed values. Only selectors with subscribers
  // are pulled here; binding-only and application-visible selectors stay lazy
  // until the caller reads them. This keeps an unused selector from turning an
  // unrelated store commit into a failure.
  for (size_t index = 0; index < count; ++index) {
    MarkSelectorsDirty(runtime, changes[index].slice, changes[index].key);
  }
  runtime.commit_changed_selectors.clear();
  if (!runtime.selector_order.empty() && !runtime.selector_subscription_order.empty()) {
    runtime.commit_selector_subscription_ids.assign(runtime.selector_subscription_order.begin(),
                                                    runtime.selector_subscription_order.end());
    runtime.commit_subscribed_selectors.clear();
    for (uint64_t id : runtime.commit_selector_subscription_ids) {
      const auto subscription = runtime.selector_subscriptions.find(id);
      if (subscription != runtime.selector_subscriptions.end()) {
        const uint64_t selector = subscription->second.selector;
        if (std::find(runtime.commit_subscribed_selectors.begin(),
                      runtime.commit_subscribed_selectors.end(),
                      selector) == runtime.commit_subscribed_selectors.end()) {
          runtime.commit_subscribed_selectors.push_back(selector);
        }
      }
    }
    std::sort(runtime.commit_subscribed_selectors.begin(),
              runtime.commit_subscribed_selectors.end());
    runtime.commit_selector_ids.assign(runtime.selector_order.begin(),
                                       runtime.selector_order.end());
    for (uint64_t id : runtime.commit_selector_ids) {
      if (!std::binary_search(runtime.commit_subscribed_selectors.begin(),
                              runtime.commit_subscribed_selectors.end(), id)) {
        continue;
      }
      const auto found = runtime.selectors.find(id);
      if (found == runtime.selectors.end() || !found->second.dirty || !found->second.valid) {
        continue;
      }
      bool changed = false;
      const wy_status status = ComputeSelector(app, found->second, &changed);
      if (status != WY_OK) {
        if (first_error == WY_OK) {
          first_error = status;
        }
        continue;
      }
      if (changed) {
        runtime.commit_changed_selectors.push_back(id);
      }
    }
  }

  if (!runtime.binding_order.empty()) {
    runtime.commit_binding_ids.assign(runtime.binding_order.begin(), runtime.binding_order.end());
    for (uint64_t id : runtime.commit_binding_ids) {
      const auto found = runtime.bindings.find(id);
      if (found == runtime.bindings.end()) {
        continue;
      }
      bool remove = false;
      const wy_status status = ApplyBinding(app, found->second, &remove);
      if (status != WY_OK && first_error == WY_OK) {
        first_error = status;
      }
      if (remove) {
        runtime.bindings.erase(found);
      }
    }
    runtime.binding_order.erase(
        std::remove_if(
            runtime.binding_order.begin(), runtime.binding_order.end(),
            [&](uint64_t id) { return runtime.bindings.find(id) == runtime.bindings.end(); }),
        runtime.binding_order.end());
  }

  // Store subscriptions receive the durable old/new pair. A callback cannot
  // mutate the store while this dispatch is active.
  if (!runtime.subscription_order.empty()) {
    runtime.commit_subscription_ids.assign(runtime.subscription_order.begin(),
                                           runtime.subscription_order.end());
    for (size_t change_index = 0; change_index < count; ++change_index) {
      const Change& change = changes[change_index];
      for (uint64_t id : runtime.commit_subscription_ids) {
        const auto found = runtime.subscriptions.find(id);
        if (found == runtime.subscriptions.end()) {
          continue;
        }
        const Subscription& subscription = found->second;
        if (subscription.slice != change.slice ||
            (subscription.key != WY_STORE_KEY_ANY && subscription.key != change.key)) {
          continue;
        }
        const wy_value* old_value = change.had_old ? &change.old_value.value : nullptr;
        const wy_value* new_value = change.has_new ? &change.new_value.value : nullptr;
        subscription.callback(subscription.user, change.slice, change.key, old_value, new_value);
      }
    }
  }

  // Selector subscriptions are coalesced per commit. Only selectors whose
  // cached value changed notify, not every selector sharing a commit.
  if (!runtime.commit_changed_selectors.empty() && !runtime.selector_subscription_order.empty()) {
    runtime.commit_selector_subscription_ids.assign(runtime.selector_subscription_order.begin(),
                                                    runtime.selector_subscription_order.end());
    for (uint64_t id : runtime.commit_changed_selectors) {
      const auto found = runtime.selectors.find(id);
      if (found == runtime.selectors.end() || !found->second.valid || !found->second.has_value) {
        continue;
      }
      for (uint64_t subscription_id : runtime.commit_selector_subscription_ids) {
        const auto subscription = runtime.selector_subscriptions.find(subscription_id);
        if (subscription == runtime.selector_subscriptions.end() ||
            subscription->second.selector != id) {
          continue;
        }
        subscription->second.callback(subscription->second.user, id, &found->second.value.value);
      }
    }
  }

  // State breakpoints stop after the transaction has committed and all normal
  // notifications/bindings have run, so the inspected values are consistent.
  if (app->runtime.context != nullptr) {
    for (size_t index = 0; index < count; ++index) {
      wenyi::DebugAfterState(app, changes[index].slice, changes[index].key);
    }
  }

  return first_error;
}

wy_status DispatchChanges(wy_app* app, std::vector<Change>& changes) {
  changes.erase(std::remove_if(changes.begin(), changes.end(),
                               [](const Change& change) {
                                 if (!change.had_old && !change.has_new) {
                                   return true;
                                 }
                                 return change.had_old && change.has_new &&
                                        wy_value_equal(&change.old_value.value,
                                                       &change.new_value.value) != 0;
                               }),
                changes.end());
  return DispatchCommittedChanges(app, changes.data(), changes.size());
}

constexpr size_t kTransactionLinearChanges = 16;

size_t FindTransactionChange(Runtime& runtime, const ChangeKey& change_key) {
  if (!runtime.transaction_index.empty()) {
    const auto found = runtime.transaction_index.find(change_key);
    return found == runtime.transaction_index.end() ? runtime.transaction_changes.size()
                                                    : found->second;
  }
  for (size_t index = 0; index < runtime.transaction_changes.size(); ++index) {
    const Change& change = runtime.transaction_changes[index];
    if (change.slice == change_key.slice && change.key == change_key.key) {
      return index;
    }
  }
  return runtime.transaction_changes.size();
}

void AppendTransactionChange(Runtime& runtime, const ChangeKey& change_key, Change&& change) {
  const size_t index = runtime.transaction_changes.size();
  runtime.transaction_changes.push_back(std::move(change));
  if (!runtime.transaction_index.empty()) {
    runtime.transaction_index.emplace(change_key, index);
    return;
  }
  if (runtime.transaction_changes.size() > kTransactionLinearChanges) {
    runtime.transaction_index.reserve(runtime.transaction_changes.size() * 2);
    for (size_t position = 0; position < runtime.transaction_changes.size(); ++position) {
      const Change& entry = runtime.transaction_changes[position];
      runtime.transaction_index.emplace(ChangeKey{entry.slice, entry.key}, position);
    }
  }
}

wy_status RecordSet(wy_app* app, Slice& slice, const Field* field, uint64_t key,
                    const wy_value& value) {
  Runtime& runtime = app->runtime;
  if (field != nullptr && (field->flags & WY_STORE_FIELD_READ_ONLY) != 0) {
    return Fail(app, WY_ERR_READ_ONLY, "store.set", "field is read-only");
  }
  auto existing_it = FindKeySmall(slice.values, key);
  const bool has_existing = existing_it != slice.values.end();
  if (has_existing && wy_value_equal(&existing_it->second.value, &value) != 0) {
    return WY_OK;
  }
  OwnedValue next;
  const wy_status copy_status = next.Set(value);
  if (copy_status != WY_OK) {
    return Fail(app, copy_status, "store.set", "value copy failed");
  }

  const bool in_transaction = runtime.in_transaction;
  const bool has_observers = HasStoreObservers(runtime);
  if (!in_transaction && !has_observers) {
    if (has_existing) {
      existing_it->second = std::move(next);
    } else {
      slice.values.emplace(key, std::move(next));
    }
    CommitSingleChangeNoObservers(app, slice, key);
    return WY_OK;
  }

  const bool keep_change_values = in_transaction || !runtime.subscription_order.empty();
  Change change;
  change.slice = slice.id;
  change.key = key;
  if (has_existing) {
    change.had_old = true;
    if (keep_change_values) {
      const wy_status old_status = change.old_value.CloneFrom(existing_it->second);
      if (old_status != WY_OK) {
        return Fail(app, old_status, "store.set", "old value copy failed");
      }
    }
  }
  change.has_new = true;
  if (keep_change_values) {
    const wy_status new_status = change.new_value.CloneFrom(next);
    if (new_status != WY_OK) {
      return Fail(app, new_status, "store.set", "new value copy failed");
    }
  }

  if (has_existing) {
    existing_it->second = std::move(next);
  } else {
    slice.values.emplace(key, std::move(next));
  }

  if (in_transaction) {
    const ChangeKey change_key{change.slice, change.key};
    const size_t existing_index = FindTransactionChange(runtime, change_key);
    if (existing_index == runtime.transaction_changes.size()) {
      AppendTransactionChange(runtime, change_key, std::move(change));
    } else {
      Change& accumulated = runtime.transaction_changes[existing_index];
      accumulated.new_value = std::move(change.new_value);
      accumulated.has_new = true;
    }
    return WY_OK;
  }

  return DispatchCommittedChanges(app, &change, 1, &slice);
}

wy_status RecordRemove(wy_app* app, Slice& slice, uint64_t key) {
  const auto existing = FindKeySmall(slice.values, key);
  if (existing == slice.values.end()) {
    return WY_OK;
  }
  const Field* field = slice.FindField(key);
  if (field != nullptr && (field->flags & WY_STORE_FIELD_READ_ONLY) != 0) {
    return Fail(app, WY_ERR_READ_ONLY, "store.remove", "field is read-only");
  }
  Runtime& runtime = app->runtime;
  const bool in_transaction = runtime.in_transaction;
  const bool has_observers = HasStoreObservers(runtime);
  if (!in_transaction && !has_observers) {
    slice.values.erase(existing);
    CommitSingleChangeNoObservers(app, slice, key);
    return WY_OK;
  }
  const bool keep_change_values = in_transaction || !runtime.subscription_order.empty();
  Change change;
  change.slice = slice.id;
  change.key = key;
  change.had_old = true;
  if (keep_change_values) {
    const wy_status old_status = change.old_value.CloneFrom(existing->second);
    if (old_status != WY_OK) {
      return Fail(app, old_status, "store.remove", "old value copy failed");
    }
  }
  slice.values.erase(existing);

  if (in_transaction) {
    const ChangeKey change_key{change.slice, change.key};
    const size_t existing_index = FindTransactionChange(runtime, change_key);
    if (existing_index == runtime.transaction_changes.size()) {
      AppendTransactionChange(runtime, change_key, std::move(change));
    } else {
      Change& accumulated = runtime.transaction_changes[existing_index];
      accumulated.new_value.Reset();
      accumulated.has_new = false;
    }
    return WY_OK;
  }

  return DispatchCommittedChanges(app, &change, 1, &slice);
}

void RecordComponentError(wy_app* app, ComponentInstance& instance, wy_status status,
                          std::string_view message) {
  instance.error_status = status;
  try {
    instance.error_message.assign(message.data(), message.size());
  } catch (...) {
  }
  Fail(app, status, "component", message);
  if (instance.error_handler == nullptr) {
    return;
  }
  const wy_str text{static_cast<uint32_t>(instance.error_message.size()), WY_STR_BORROWED,
                    instance.error_message.empty() ? nullptr : instance.error_message.data()};
  try {
    instance.error_handler(instance.error_user, instance.id, status, text);
  } catch (...) {
  }
}

enum class BuildRecovery { kNone = 0, kSelfFallback = 1, kAncestorFallback = 2 };

wy_context* ComponentSceneContext(Runtime& runtime, const ComponentInstance& instance) {
  return instance.scene_context != nullptr ? instance.scene_context : runtime.context;
}

wy_component ComponentParentNative(wy_app* app, const ComponentInstance& instance) {
  Runtime& runtime = app->runtime;
  wy_component parent = instance.parent_native;
  if (parent == 0 && instance.parent_instance != 0) {
    ComponentInstance* parent_instance = FindComponentInstance(runtime, instance.parent_instance);
    if (parent_instance != nullptr) {
      parent = parent_instance->root;
    }
  }
  if (parent == 0) {
    wy_context* scene = ComponentSceneContext(runtime, instance);
    if (scene != nullptr) {
      parent = wy_context_root(scene);
    }
  }
  return parent;
}

wy_context* ResolveInstanceSceneContext(wy_app* app, const wy_app_component_instance_desc* desc,
                                        uint64_t parent_instance) {
  Runtime& runtime = app->runtime;
  if (desc != nullptr && desc->struct_size >= WY_APP_COMPONENT_INSTANCE_DESC_MIN_SIZE &&
      desc->scene_context != nullptr) {
    return desc->scene_context;
  }
  if (parent_instance != 0) {
    ComponentInstance* parent = FindComponentInstance(runtime, parent_instance);
    if (parent != nullptr && parent->scene_context != nullptr) {
      return parent->scene_context;
    }
  }
  if (desc != nullptr && desc->parent != 0) {
    for (const auto& entry : runtime.component_instances) {
      if (!entry.second.destroyed && entry.second.root == desc->parent &&
          entry.second.scene_context != nullptr) {
        return entry.second.scene_context;
      }
    }
    for (uint64_t window_id : runtime.window_order) {
      const auto found = runtime.windows.find(window_id);
      if (found == runtime.windows.end() || found->second.native == nullptr) {
        continue;
      }
      wy_context* scene = wy_window_context(found->second.native);
      if (scene == nullptr) {
        continue;
      }
      wy_component_info info = {};
      info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
      if (wy_component_is_valid(scene, desc->parent) != 0 &&
          wy_component_get_info(scene, desc->parent, &info) == WY_OK && info.type_id != 0 &&
          info.window == found->second.native) {
        return scene;
      }
    }
    for (const auto& entry : runtime.pages) {
      wy_context* scene = entry.second.scene_context;
      if (scene == nullptr || entry.second.root != desc->parent) {
        continue;
      }
      if (wy_component_is_valid(scene, desc->parent) != 0) {
        return scene;
      }
    }
    if (runtime.context != nullptr && wy_component_is_valid(runtime.context, desc->parent) != 0) {
      return runtime.context;
    }
  }
  if (desc != nullptr && desc->owner != 0) {
    const auto page = runtime.pages.find(desc->owner);
    if (page != runtime.pages.end() && !page->second.destroyed &&
        page->second.scene_context != nullptr) {
      return page->second.scene_context;
    }
    const auto window = runtime.windows.find(desc->owner);
    if (window != runtime.windows.end()) {
      if (window->second.native != nullptr) {
        wy_context* scene = wy_window_context(window->second.native);
        if (scene != nullptr) {
          return scene;
        }
      }
      return runtime.context;
    }
  }
  return runtime.context;
}

wy_status BuildComponentRootRaw(wy_app* app, ComponentInstance& instance,
                                const ComponentDef& definition, std::string* out_message) {
  Runtime& runtime = app->runtime;
  wy_context* scene = ComponentSceneContext(runtime, instance);
  if (scene == nullptr) {
    if (out_message != nullptr) {
      *out_message = "component instances require a scene context";
    }
    return WY_ERR_INVALID_STATE;
  }
  instance.scene_context = scene;
  wy_app_component_build_context context = {};
  context.struct_size = WY_APP_COMPONENT_BUILD_CONTEXT_MIN_SIZE;
  context.app = app;
  context.instance = instance.id;
  context.parent = ComponentParentNative(app, instance);
  context.scene_context = scene;

  wy_component root = 0;
  instance.building = true;
  wy_status status = WY_OK;
  try {
    status = definition.build(definition.user, &context, &root);
  } catch (const std::bad_alloc&) {
    status = WY_ERR_OUT_OF_MEMORY;
  } catch (...) {
    status = WY_ERR_INVALID_STATE;
  }
  instance.building = false;
  if (status != WY_OK) {
    if (out_message != nullptr) {
      *out_message = "component build failed";
    }
    return status;
  }
  if (root != 0 && wy_component_is_valid(scene, root) == 0) {
    if (out_message != nullptr) {
      *out_message = "component build returned an invalid root";
    }
    return WY_ERR_INVALID_HANDLE;
  }
  instance.root = root;
  instance.boundary.fallback_active = false;
  instance.boundary.error_status = WY_OK;
  instance.boundary.error_message.clear();
  instance.boundary.error_origin = 0;
  instance.error_status = WY_OK;
  instance.error_message.clear();
  return WY_OK;
}

wy_status BuildComponentFallback(wy_app* app, ComponentInstance& boundary, uint64_t origin,
                                 wy_status error_status, std::string_view message) {
  Runtime& runtime = app->runtime;
  if (boundary.boundary.building_fallback) {
    return Fail(app, WY_ERR_REENTRANT, "component.fallback",
                "component fallback is already building");
  }
  wy_context* scene = ComponentSceneContext(runtime, boundary);
  if (scene == nullptr) {
    return Fail(app, WY_ERR_INVALID_STATE, "component.fallback",
                "component fallback requires a scene context");
  }
  boundary.scene_context = scene;
  struct FallbackScope {
    ComponentBoundary& boundary;
    ~FallbackScope() { boundary.building_fallback = false; }
  } scope{boundary.boundary};
  boundary.boundary.building_fallback = true;
  ++boundary.boundary.fallback_builds;
  if (boundary.root != 0 && wy_component_is_valid(scene, boundary.root) != 0) {
    wy_component_destroy(scene, boundary.root);
  }
  boundary.root = 0;
  boundary.slots.clear();

  wy_app_component_build_context context = {};
  context.struct_size = WY_APP_COMPONENT_BUILD_CONTEXT_MIN_SIZE;
  context.app = app;
  context.instance = boundary.id;
  context.parent = ComponentParentNative(app, boundary);
  context.scene_context = scene;
  wy_component root = 0;
  const wy_str text{static_cast<uint32_t>(message.size()), WY_STR_BORROWED,
                    message.empty() ? nullptr : message.data()};
  wy_status status = WY_OK;
  try {
    status =
        boundary.boundary.fallback(boundary.boundary.user, &context, error_status, text, &root);
  } catch (const std::bad_alloc&) {
    status = WY_ERR_OUT_OF_MEMORY;
  } catch (...) {
    status = WY_ERR_INVALID_STATE;
  }
  if (status == WY_OK && root != 0 && wy_component_is_valid(scene, root) == 0) {
    status = WY_ERR_INVALID_HANDLE;
  }
  if (status != WY_OK) {
    boundary.boundary.fallback_active = false;
    boundary.boundary.error_status = status;
    boundary.boundary.error_message.assign(message.data(), message.size());
    boundary.boundary.error_origin = origin;
    boundary.error_status = status;
    boundary.error_message = boundary.boundary.error_message;
    return Fail(app, status, "component.fallback", "component fallback failed");
  }
  boundary.root = root;
  boundary.boundary.fallback_active = true;
  boundary.boundary.error_status = error_status;
  boundary.boundary.error_message.assign(message.data(), message.size());
  boundary.boundary.error_origin = origin;
  boundary.error_status = error_status;
  boundary.error_message = boundary.boundary.error_message;
  return WY_OK;
}

wy_status RecoverComponentBoundary(wy_app* app, uint64_t origin, bool include_self,
                                   wy_status origin_status, std::string_view message,
                                   BuildRecovery* out_recovery) {
  Runtime& runtime = app->runtime;
  ComponentInstance* origin_instance = FindComponentInstance(runtime, origin);
  if (origin_instance == nullptr) {
    return origin_status;
  }
  uint64_t cursor = include_self ? origin : origin_instance->parent_instance;
  std::unordered_set<uint64_t> seen;
  wy_status last_status = origin_status;
  for (uint32_t depth = 0; depth < kMaxBoundaryDepth && cursor != 0; ++depth) {
    if (!seen.insert(cursor).second) {
      break;
    }
    ComponentInstance* candidate = FindComponentInstance(runtime, cursor);
    if (candidate == nullptr) {
      break;
    }
    if (candidate->boundary.configured && candidate->boundary.fallback != nullptr &&
        !candidate->boundary.building_fallback) {
      const wy_status fallback_status =
          BuildComponentFallback(app, *candidate, origin, origin_status, message);
      if (fallback_status == WY_OK) {
        if (out_recovery != nullptr) {
          *out_recovery = candidate->id == origin ? BuildRecovery::kSelfFallback
                                                  : BuildRecovery::kAncestorFallback;
        }
        return WY_OK;
      }
      last_status = fallback_status;
    }
    cursor = candidate->parent_instance;
  }
  return last_status;
}

wy_status BuildComponentRoot(wy_app* app, ComponentInstance& instance,
                             const ComponentDef& definition,
                             BuildRecovery* out_recovery = nullptr) {
  if (out_recovery != nullptr) {
    *out_recovery = BuildRecovery::kNone;
  }
  std::string message;
  const wy_status raw_status = BuildComponentRootRaw(app, instance, definition, &message);
  if (raw_status == WY_OK) {
    return WY_OK;
  }
  const std::string_view error_message =
      message.empty() ? std::string_view("component build failed") : std::string_view(message);
  RecordComponentError(app, instance, raw_status, error_message);
  BuildRecovery recovery = BuildRecovery::kNone;
  const wy_status recovered =
      RecoverComponentBoundary(app, instance.id, true, raw_status, error_message, &recovery);
  if (recovered == WY_OK) {
    if (out_recovery != nullptr) {
      *out_recovery = recovery;
    }
    return WY_OK;
  }
  return recovered == raw_status ? raw_status : recovered;
}

wy_status RebuildChildInstances(wy_app* app, ComponentInstance& instance) {
  Runtime& runtime = app->runtime;
  wy_status first_error = WY_OK;
  const std::vector<uint64_t> children = instance.child_order;
  for (uint64_t child_id : children) {
    ComponentInstance* child = FindComponentInstance(runtime, child_id);
    if (child == nullptr) {
      continue;
    }
    ComponentDef* child_def = FindComponentDef(runtime, child->definition);
    if (child_def == nullptr) {
      if (first_error == WY_OK) {
        first_error = WY_ERR_INVALID_STATE;
      }
      continue;
    }
    // The parent root was just destroyed, so child native roots are stale even
    // if their handles still look valid in a different scene. Rebuild the child
    // subtree while preserving the child instance ID, key, props, state and
    // effects.
    wy_context* child_scene = ComponentSceneContext(runtime, *child);
    if (child->root != 0 && child_scene != nullptr &&
        wy_component_is_valid(child_scene, child->root) != 0) {
      wy_component_destroy(child_scene, child->root);
    }
    child->root = 0;
    child->slots.clear();
    BuildRecovery recovery = BuildRecovery::kNone;
    const wy_status status = BuildComponentRoot(app, *child, *child_def, &recovery);
    if (status != WY_OK) {
      if (first_error == WY_OK) {
        first_error = status;
      }
      continue;
    }
    if (recovery == BuildRecovery::kAncestorFallback) {
      return WY_OK;
    }
    if (recovery == BuildRecovery::kSelfFallback) {
      continue;
    }
    const wy_status nested = RebuildChildInstances(app, *child);
    if (nested != WY_OK && first_error == WY_OK) {
      first_error = nested;
    }
  }
  return first_error;
}

wy_status RebuildInstanceSubtree(wy_app* app, ComponentInstance& instance,
                                 const ComponentDef& definition,
                                 BuildRecovery* out_recovery = nullptr) {
  Runtime& runtime = app->runtime;
  wy_context* scene = ComponentSceneContext(runtime, instance);
  if (instance.root != 0 && scene != nullptr && wy_component_is_valid(scene, instance.root) != 0) {
    wy_component_destroy(scene, instance.root);
  }
  instance.root = 0;
  instance.slots.clear();
  BuildRecovery recovery = BuildRecovery::kNone;
  const wy_status status = BuildComponentRoot(app, instance, definition, &recovery);
  if (out_recovery != nullptr) {
    *out_recovery = recovery;
  }
  if (status != WY_OK) {
    return status;
  }
  if (recovery != BuildRecovery::kNone) {
    return WY_OK;
  }
  return RebuildChildInstances(app, instance);
}

bool ContextTreeBusy(Runtime& runtime, uint64_t instance_id) {
  ComponentInstance* instance = FindComponentInstance(runtime, instance_id);
  if (instance == nullptr) {
    return false;
  }
  if (instance->building || instance->running_effects) {
    return true;
  }
  for (uint64_t child_id : instance->child_order) {
    if (ContextTreeBusy(runtime, child_id)) {
      return true;
    }
  }
  return false;
}

const OwnedValue* ResolveContextValue(Runtime& runtime, uint64_t instance_id, uint64_t key) {
  uint64_t cursor = instance_id;
  SmallIdSet seen;
  while (cursor != 0) {
    if (!seen.insert(cursor)) {
      return nullptr;
    }
    ComponentInstance* instance = FindComponentInstance(runtime, cursor);
    if (instance == nullptr) {
      return nullptr;
    }
    const auto found = instance->context.find(key);
    if (found != instance->context.end()) {
      return &found->second;
    }
    cursor = instance->parent_instance;
  }
  return nullptr;
}

uint64_t ResolveContextOwner(Runtime& runtime, uint64_t instance_id, uint64_t key) {
  uint64_t cursor = instance_id;
  SmallIdSet seen;
  while (cursor != 0) {
    if (!seen.insert(cursor)) {
      return 0;
    }
    ComponentInstance* instance = FindComponentInstance(runtime, cursor);
    if (instance == nullptr) {
      return 0;
    }
    if (instance->context.find(key) != instance->context.end()) {
      return cursor;
    }
    cursor = instance->parent_instance;
  }
  return 0;
}

wy_status CheckRequiredContext(wy_app* app, const ComponentDef& definition,
                               uint64_t parent_instance) {
  for (const auto& entry : definition.context.fields) {
    const OwnedValue* value = ResolveContextValue(app->runtime, parent_instance, entry.first);
    if (value == nullptr) {
      return WY_ERR_NOT_FOUND;
    }
    if (entry.second.kind != WY_VALUE_UNKNOWN && value->value.kind != entry.second.kind) {
      return WY_ERR_INVALID_ARGUMENT;
    }
  }
  return WY_OK;
}

wy_status ValidateContextConsumersForChange(wy_app* app, ComponentInstance& provider, uint64_t key,
                                            const wy_value& value) {
  Runtime& runtime = app->runtime;
  std::vector<uint64_t> pending{provider.id};
  while (!pending.empty()) {
    const uint64_t id = pending.front();
    pending.erase(pending.begin());
    ComponentInstance* instance = FindComponentInstance(runtime, id);
    if (instance == nullptr) {
      continue;
    }
    ComponentDef* definition = FindComponentDef(runtime, instance->definition);
    if (definition != nullptr) {
      const Field* field = definition->context.FindField(key);
      if (field != nullptr && ResolveContextOwner(runtime, id, key) == provider.id &&
          field->kind != WY_VALUE_UNKNOWN && field->kind != value.kind) {
        return WY_ERR_INVALID_ARGUMENT;
      }
    }
    for (uint64_t child_id : instance->child_order) {
      pending.push_back(child_id);
    }
  }
  return WY_OK;
}

wy_status NotifyContextConsumers(wy_app* app, ComponentInstance& provider, uint64_t key) {
  Runtime& runtime = app->runtime;
  wy_status first_error = WY_OK;
  std::vector<uint64_t> pending;
  {
    ComponentDef* definition = FindComponentDef(runtime, provider.definition);
    if (definition != nullptr && definition->context.FindField(key) != nullptr &&
        definition->update_policy == WY_APP_COMPONENT_UPDATE_REBUILD) {
      const wy_status status = RebuildInstanceSubtree(app, provider, *definition);
      if (status != WY_OK) {
        first_error = status;
      }
      // The provider subtree was rebuilt as a whole.
      return first_error;
    }
  }
  pending = provider.child_order;
  std::vector<uint64_t> order;
  while (!pending.empty()) {
    const uint64_t id = pending.front();
    pending.erase(pending.begin());
    ComponentInstance* instance = FindComponentInstance(runtime, id);
    if (instance == nullptr) {
      continue;
    }
    order.push_back(id);
    for (uint64_t child_id : instance->child_order) {
      pending.push_back(child_id);
    }
  }
  for (uint64_t id : order) {
    ComponentInstance* instance = FindComponentInstance(runtime, id);
    if (instance == nullptr) {
      continue;
    }
    ComponentDef* definition = FindComponentDef(runtime, instance->definition);
    if (definition == nullptr || definition->context.FindField(key) == nullptr) {
      continue;
    }
    if (ResolveContextOwner(runtime, id, key) != provider.id) {
      continue;
    }
    if (definition->update_policy != WY_APP_COMPONENT_UPDATE_REBUILD) {
      continue;
    }
    const wy_status status = RebuildInstanceSubtree(app, *instance, *definition);
    if (status != WY_OK && first_error == WY_OK) {
      first_error = status;
    }
  }
  return first_error;
}

wy_status RunInstanceEffects(wy_app* app, ComponentInstance& instance, uint32_t* out_ran) {
  if (out_ran != nullptr) {
    *out_ran = 0;
  }
  if (instance.running_effects) {
    return Fail(app, WY_ERR_REENTRANT, "component.effects",
                "effects are already running for this instance");
  }
  instance.running_effects = true;
  struct EffectScope {
    ComponentInstance& instance;
    ~EffectScope() { instance.running_effects = false; }
  } scope{instance};
  wy_status first_error = WY_OK;
  uint32_t ran = 0;
  const std::vector<uint64_t> order = instance.effect_order;
  for (uint64_t id : order) {
    const auto found = instance.effects.find(id);
    if (found == instance.effects.end() || !found->second.dirty) {
      continue;
    }
    Effect& effect = found->second;
    effect.running = true;
    if (effect.has_run) {
      wy_status status = WY_OK;
      try {
        status = effect.callback(effect.user, instance.id, WY_APP_EFFECT_CLEANUP, id);
      } catch (const std::bad_alloc&) {
        status = WY_ERR_OUT_OF_MEMORY;
      } catch (...) {
        status = WY_ERR_INVALID_STATE;
      }
      if (status != WY_OK && first_error == WY_OK) {
        first_error = status;
      }
    }
    wy_status status = WY_OK;
    try {
      status = effect.callback(effect.user, instance.id, WY_APP_EFFECT_RUN, id);
    } catch (const std::bad_alloc&) {
      status = WY_ERR_OUT_OF_MEMORY;
    } catch (...) {
      status = WY_ERR_INVALID_STATE;
    }
    effect.running = false;
    if (status == WY_OK) {
      effect.has_run = true;
      effect.dirty = instance.effects_invalidated;
    } else if (first_error == WY_OK) {
      first_error = status;
    }
    ++ran;
  }
  instance.effects_invalidated = false;
  if (out_ran != nullptr) {
    *out_ran = ran;
  }
  if (first_error != WY_OK) {
    RecordComponentError(app, instance, first_error, "component effect failed");
  }
  return first_error;
}

void CleanupInstanceEffects(ComponentInstance& instance) {
  for (uint64_t id : instance.effect_order) {
    const auto found = instance.effects.find(id);
    if (found == instance.effects.end() || !found->second.has_run) {
      continue;
    }
    found->second.running = true;
    try {
      found->second.callback(found->second.user, instance.id, WY_APP_EFFECT_CLEANUP, id);
    } catch (...) {
    }
    found->second.running = false;
  }
}

void DetachChildKey(Runtime& runtime, ComponentInstance& instance) {
  auto parent = runtime.component_children.find(instance.parent_instance);
  if (parent != runtime.component_children.end()) {
    parent->second.erase(instance.key);
    if (parent->second.empty()) {
      runtime.component_children.erase(parent);
    }
  }
  ComponentInstance* parent_instance = FindComponentInstance(runtime, instance.parent_instance);
  if (parent_instance != nullptr) {
    parent_instance->child_order.erase(std::remove(parent_instance->child_order.begin(),
                                                   parent_instance->child_order.end(), instance.id),
                                       parent_instance->child_order.end());
  }
}

wy_status DestroyComponentInternal(wy_app* app, uint64_t id) {
  Runtime& runtime = app->runtime;
  ComponentInstance* instance = FindComponentInstance(runtime, id);
  if (instance == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (instance->building || instance->running_effects) {
    return Fail(app, WY_ERR_REENTRANT, "component.destroy",
                "cannot destroy a component during its builder or effect");
  }
  std::vector<uint64_t> children;
  const auto child_map = runtime.component_children.find(id);
  if (child_map != runtime.component_children.end()) {
    for (const auto& entry : child_map->second) {
      children.push_back(entry.second);
    }
  }
  // Destroy in creation/reconcile order where the instance still records it.
  if (!instance->child_order.empty()) {
    children = instance->child_order;
  }
  for (uint64_t child : children) {
    const wy_status status = DestroyComponentInternal(app, child);
    if (status != WY_OK && status != WY_ERR_INVALID_HANDLE) {
      return status;
    }
  }
  CleanupInstanceEffects(*instance);
  wy_context* scene = ComponentSceneContext(runtime, *instance);
  if (instance->root != 0 && scene != nullptr) {
    EraseBindingsForComponent(runtime, instance->root);
    if (wy_component_is_valid(scene, instance->root) != 0) {
      wy_component_destroy(scene, instance->root);
    }
  }
  instance->root = 0;
  instance->destroyed = true;
  DetachChildKey(runtime, *instance);
  runtime.destroyed_component_instances.insert(id);
  runtime.component_instances.erase(id);
  runtime.component_children.erase(id);
  return WY_OK;
}

RouteDef* FindRoute(Runtime& runtime, uint64_t id) {
  const auto found = runtime.routes.find(id);
  if (found == runtime.routes.end() || !found->second.valid) {
    return nullptr;
  }
  return &found->second;
}

Page* FindPage(Runtime& runtime, uint64_t id) {
  const auto found = runtime.pages.find(id);
  if (found == runtime.pages.end() || found->second.destroyed) {
    return nullptr;
  }
  return &found->second;
}

Window* FindWindow(Runtime& runtime, wy_app_window id) {
  const auto found = runtime.windows.find(id);
  return found == runtime.windows.end() ? nullptr : &found->second;
}

bool HasWindowChild(Runtime& runtime, wy_app_window window) {
  for (const auto& entry : runtime.windows) {
    if (entry.second.parent == window) {
      return true;
    }
  }
  return false;
}

bool NativeWindowAssociated(Runtime& runtime, wy_window* native, wy_app_window except) {
  if (native == nullptr) {
    return false;
  }
  for (const auto& entry : runtime.windows) {
    if (entry.first != except && entry.second.native == native) {
      return true;
    }
  }
  return false;
}

wy_status ValidateWindowParent(wy_app* app, wy_app_window window, wy_app_window parent) {
  if (parent == 0) {
    return WY_OK;
  }
  if (parent == window) {
    return Fail(app, WY_ERR_INVALID_ARGUMENT, "window.parent", "a window cannot be its own parent");
  }
  Window* cursor = FindWindow(app->runtime, parent);
  if (cursor == nullptr) {
    return Fail(app, WY_ERR_INVALID_HANDLE, "window.parent", "parent window is not registered");
  }
  SmallIdSet seen;
  while (cursor != nullptr) {
    if (cursor->id == window) {
      return Fail(app, WY_ERR_INVALID_ARGUMENT, "window.parent",
                  "window parent relationship would form a cycle");
    }
    if (!seen.insert(cursor->id)) {
      return Fail(app, WY_ERR_INVALID_STATE, "window.parent",
                  "window parent chain is already cyclic");
    }
    if (cursor->parent == 0) {
      break;
    }
    cursor = FindWindow(app->runtime, cursor->parent);
  }
  return WY_OK;
}

wy_status ResolveNavigation(wy_app* app, wy_app_window window, const char* operation,
                            NavigationStack** out_stack) {
  if (out_stack == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_stack = nullptr;
  if (window == 0) {
    *out_stack = &app->runtime.app_navigation;
    return WY_OK;
  }
  Window* target = FindWindow(app->runtime, window);
  if (target == nullptr) {
    return Fail(app, WY_ERR_INVALID_HANDLE, operation, "runtime window is not registered");
  }
  *out_stack = &target->navigation;
  return WY_OK;
}

wy_context* PageSceneContext(wy_app* app, wy_app_window window) {
  if (window != 0) {
    Window* target = FindWindow(app->runtime, window);
    if (target != nullptr && target->native != nullptr) {
      wy_context* view = wy_window_context(target->native);
      if (view != nullptr) {
        return view;
      }
    }
  }
  return app->runtime.context;
}

void RefreshPageParamView(Page& page) {
  if (page.param_view_ready) {
    return;
  }
  page.param_view.clear();
  page.param_view.reserve(page.params.size());
  for (const auto& entry : page.params) {
    page.param_view.push_back(wy_app_value{entry.first, entry.second.value});
  }
  std::sort(
      page.param_view.begin(), page.param_view.end(),
      [](const wy_app_value& left, const wy_app_value& right) { return left.key < right.key; });
  page.param_view_ready = true;
}

void FillPageContext(wy_app* app, Page& page, wy_app_page_context* out) {
  RefreshPageParamView(page);
  *out = wy_app_page_context{};
  out->struct_size = WY_APP_PAGE_CONTEXT_MIN_SIZE;
  out->app = app;
  out->page = page.id;
  out->route = page.route;
  out->window = page.window;
  out->scene_context = page.scene_context;
  out->parent = page.scene_context == nullptr ? 0 : wy_context_root(page.scene_context);
  out->params = page.param_view.empty() ? nullptr : page.param_view.data();
  out->param_count = static_cast<uint32_t>(page.param_view.size());
}

wy_status CallPageLifecycle(wy_app* app, Page& page, wy_app_page_lifecycle_fn callback,
                            void* user) {
  if (callback == nullptr) {
    return WY_OK;
  }
  wy_app_page_context context = {};
  FillPageContext(app, page, &context);
  try {
    return callback(user, &context);
  } catch (const std::bad_alloc&) {
    return Fail(app, WY_ERR_OUT_OF_MEMORY, "page.lifecycle", "allocation failed");
  } catch (...) {
    return Fail(app, WY_ERR_INVALID_STATE, "page.lifecycle", "page callback failed");
  }
}

wy_status SetPageRootVisible(wy_app* app, Page& page, bool visible) {
  (void)app;
  if (page.root == 0 || page.scene_context == nullptr) {
    return WY_OK;
  }
  if (wy_component_is_valid(page.scene_context, page.root) == 0) {
    page.root = 0;
    return WY_ERR_INVALID_HANDLE;
  }
  const wy_value value = wy_value_bool(visible ? 1 : 0);
  return wy_component_set(page.scene_context, page.root, WY_PROP_VISIBLE, &value);
}

wy_status CancelPageTasks(Runtime& runtime, uint64_t page_id) {
  try {
    std::lock_guard<std::mutex> lock(runtime.task_mutex);
    for (const auto& entry : runtime.tasks) {
      if (entry.second.owner_page == page_id && entry.second.running) {
        return WY_ERR_BUSY;
      }
    }
    const uint64_t now_ns = runtime.clock_initialized ? runtime.last_clock_ns : SteadyNowNs();
    std::vector<uint64_t> canceled;
    for (auto it = runtime.tasks.begin(); it != runtime.tasks.end();) {
      if (it->second.owner_page == page_id) {
        if (!it->second.canceled) {
          RecordTaskHistoryLocked(runtime, TaskHistoryEvent::kCanceled, it->second, WY_ERR_CANCELED,
                                  now_ns);
          ++runtime.task_counters.canceled;
        }
        canceled.push_back(it->first);
        it = runtime.tasks.erase(it);
      } else {
        ++it;
      }
    }
    if (!canceled.empty()) {
      std::sort(canceled.begin(), canceled.end());
      runtime.task_queue.erase(std::remove_if(runtime.task_queue.begin(), runtime.task_queue.end(),
                                              [&canceled](uint64_t id) {
                                                return std::binary_search(canceled.begin(),
                                                                          canceled.end(), id);
                                              }),
                               runtime.task_queue.end());
    }
    return WY_OK;
  } catch (...) {
    return WY_ERR_OUT_OF_MEMORY;
  }
}

wy_status CancelPageLoad(wy_app* app, Page& page) {
  if (page.load.current_load == 0) {
    return WY_OK;
  }
  Runtime& runtime = app->runtime;
  const uint64_t load_id = page.load.current_load;
  runtime.page_loads.erase(load_id);
  page.load.current_load = 0;
  page.load.state = WY_APP_PAGE_LOAD_CANCELED;
  page.load.status = WY_ERR_CANCELED;
  RouteDef* route = FindRoute(runtime, page.route);
  if (route != nullptr && route->loader.configured && route->loader.cancel != nullptr) {
    wy_app_page_context context = {};
    FillPageContext(app, page, &context);
    try {
      route->loader.cancel(route->loader.user, &context, load_id);
    } catch (...) {
    }
  }
  return WY_OK;
}

wy_status StartPageLoad(wy_app* app, Page& page, uint64_t* out_load) {
  if (out_load != nullptr) {
    *out_load = 0;
  }
  Runtime& runtime = app->runtime;
  RouteDef* route = FindRoute(runtime, page.route);
  if (route == nullptr || !route->loader.configured || route->loader.start == nullptr) {
    return WY_ERR_NOT_FOUND;
  }
  uint64_t load_id = runtime.next_page_load++;
  while (load_id == 0 || runtime.page_loads.find(load_id) != runtime.page_loads.end()) {
    load_id = runtime.next_page_load++;
  }
  const uint64_t page_id = page.id;
  runtime.page_loads.emplace(load_id, page_id);
  page.load.current_load = load_id;
  page.load.state = WY_APP_PAGE_LOAD_LOADING;
  page.load.status = WY_OK;
  page.load.value.Reset();
  page.load.has_value = false;
  ++page.load.attempts;
  if (out_load != nullptr) {
    *out_load = load_id;
  }
  wy_app_page_context context = {};
  FillPageContext(app, page, &context);
  wy_status start_status = WY_OK;
  try {
    start_status = route->loader.start(route->loader.user, &context, load_id);
  } catch (const std::bad_alloc&) {
    start_status = WY_ERR_OUT_OF_MEMORY;
  } catch (...) {
    start_status = WY_ERR_INVALID_STATE;
  }
  if (start_status != WY_OK) {
    const auto token = runtime.page_loads.find(load_id);
    if (token != runtime.page_loads.end() && token->second == page_id) {
      runtime.page_loads.erase(token);
      Page* live = FindPage(runtime, page_id);
      if (live != nullptr && live->load.current_load == load_id) {
        live->load.current_load = 0;
        live->load.state =
            start_status == WY_ERR_CANCELED ? WY_APP_PAGE_LOAD_CANCELED : WY_APP_PAGE_LOAD_ERROR;
        live->load.status = start_status;
        if (route->loader.complete != nullptr) {
          wy_app_page_context callback_context = {};
          FillPageContext(app, *live, &callback_context);
          try {
            route->loader.complete(route->loader.user, &callback_context, load_id, start_status,
                                   nullptr);
          } catch (...) {
          }
        }
      }
    }
  }
  return start_status;
}

struct PageChildCollector {
  std::vector<wy_component> children;
};

wy_status WY_CALL CollectPageChildQuery(void* user, const wy_query_item* item) {
  PageChildCollector* collector = static_cast<PageChildCollector*>(user);
  if (collector != nullptr && item != nullptr && item->value.kind == WY_VALUE_HANDLE) {
    collector->children.push_back(item->value.handle);
  }
  return WY_OK;
}

struct PageComponentNode {
  wy_component node = 0;
  std::string path;
  std::string name;
  int64_t type_id = 0;
};

std::string ReadPageComponentDebugName(wy_context* scene, wy_component node) {
  std::string name;
  wy_value debug_name = wy_value_zero();
  if (wy_component_get(scene, node, WY_PROP_DEBUG_NAME, &debug_name) == WY_OK) {
    if (debug_name.kind == WY_VALUE_STR && debug_name.str.data != nullptr &&
        debug_name.str.len != 0) {
      name.assign(debug_name.str.data, debug_name.str.len);
    }
    if (debug_name.kind == WY_VALUE_STR) {
      (void)wy_value_release(&debug_name);
    }
  }
  return name;
}

void GatherPageComponents(wy_context* scene, wy_component node, const std::string& path,
                          std::vector<PageComponentNode>& out, size_t depth = 0) {
  if (scene == nullptr || node == 0 || depth > 128 || out.size() >= 8192) {
    return;
  }
  if (wy_component_is_valid(scene, node) == 0) {
    return;
  }
  wy_component_info info = {};
  info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  if (wy_component_get_info(scene, node, &info) != WY_OK || info.type_id == 0) {
    return;
  }
  PageComponentNode record;
  record.node = node;
  record.path = path;
  record.type_id = static_cast<int64_t>(info.type_id);
  record.name = ReadPageComponentDebugName(scene, node);
  if (record.name.empty()) {
    record.name = std::string("$") + path;
  }
  out.push_back(std::move(record));

  PageChildCollector collector;
  if (wy_component_query(scene, node, WY_QUERY_CHILDREN, nullptr, 0, CollectPageChildQuery,
                         &collector) == WY_OK) {
    for (size_t index = 0; index < collector.children.size(); ++index) {
      const std::string child_path = path + "/" + std::to_string(index);
      GatherPageComponents(scene, collector.children[index], child_path, out, depth + 1);
    }
  }
}

bool ReadComponentF64(wy_context* scene, wy_component node, uint32_t prop, double* out) {
  wy_value value = wy_value_zero();
  if (wy_component_get(scene, node, prop, &value) != WY_OK) {
    return false;
  }
  if (value.kind == WY_VALUE_F64) {
    *out = value.f64;
    return std::isfinite(value.f64);
  }
  if (value.kind == WY_VALUE_I64) {
    *out = static_cast<double>(value.i64);
    return std::isfinite(*out);
  }
  return false;
}

std::string PageNodePath(const size_t* child_indices, size_t depth) {
  std::string path = "0";
  for (size_t index = 0; index < depth; ++index) {
    path.push_back('/');
    char buffer[32];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), child_indices[index]);
    if (result.ec == std::errc()) {
      path.append(buffer, result.ptr);
    }
  }
  return path;
}

void CapturePageTraversal(wy_context* scene, wy_component node, size_t* child_indices, size_t depth,
                          size_t* visited, PageViewState* state) {
  if (scene == nullptr || node == 0 || depth > 128 || *visited >= 8192) {
    return;
  }
  if (wy_component_is_valid(scene, node) == 0) {
    return;
  }
  wy_component_info info = {};
  info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  if (wy_component_get_info(scene, node, &info) != WY_OK || info.type_id == 0) {
    return;
  }
  ++*visited;
  std::string node_name;
  bool name_loaded = false;
  auto load_name = [&]() -> const std::string& {
    if (!name_loaded) {
      node_name = ReadPageComponentDebugName(scene, node);
      if (node_name.empty()) {
        node_name = std::string("$") + PageNodePath(child_indices, depth);
      }
      name_loaded = true;
    }
    return node_name;
  };
  if (!state->has_focus) {
    wy_value focused = wy_value_zero();
    if (wy_component_get(scene, node, WY_PROP_FOCUSED, &focused) == WY_OK &&
        focused.kind == WY_VALUE_BOOL && focused.u64 != 0) {
      state->has_focus = true;
      state->focus_name = load_name();
      state->focus_key = HashStableKey(state->focus_name);
      state->focus_component = node;
    }
  }
  if (info.type_id == WY_TYPE_SCROLL_AREA || info.type_id == WY_TYPE_LIST) {
    double offset = 0.0;
    double max_offset = 0.0;
    if (ReadComponentF64(scene, node, WY_PROP_OFFSET, &offset)) {
      (void)ReadComponentF64(scene, node, WY_PROP_MAX_OFFSET, &max_offset);
      PageScrollEntry entry;
      entry.name = load_name();
      entry.key = HashStableKey(entry.name);
      entry.offset = offset;
      entry.max_offset = max_offset;
      entry.component = node;
      entry.resolved = true;
      state->scroll.push_back(std::move(entry));
    }
  }
  PageChildCollector collector;
  if (wy_component_query(scene, node, WY_QUERY_CHILDREN, nullptr, 0, CollectPageChildQuery,
                         &collector) == WY_OK) {
    for (size_t index = 0; index < collector.children.size(); ++index) {
      if (depth >= 128 || *visited >= 8192) {
        break;
      }
      child_indices[depth] = index;
      CapturePageTraversal(scene, collector.children[index], child_indices, depth + 1, visited,
                           state);
    }
  }
}

void CapturePageViewState(wy_app* app, Page& page) {
  (void)app;
  PageViewState next;
  if (page.root == 0 || page.scene_context == nullptr ||
      wy_component_is_valid(page.scene_context, page.root) == 0) {
    page.view = std::move(next);
    return;
  }
  next.captured = true;
  size_t child_indices[128] = {};
  size_t visited = 0;
  CapturePageTraversal(page.scene_context, page.root, child_indices, 0, &visited, &next);
  page.view = std::move(next);
}

wy_status RestorePageViewState(wy_app* app, Page& page) {
  (void)app;
  if (!page.view.captured) {
    return WY_ERR_INVALID_STATE;
  }
  if (page.root == 0 || page.scene_context == nullptr ||
      wy_component_is_valid(page.scene_context, page.root) == 0) {
    return WY_ERR_INVALID_STATE;
  }
  std::vector<PageComponentNode> nodes;
  GatherPageComponents(page.scene_context, page.root, "0", nodes);
  auto find_node = [&](const std::string& name, wy_component fallback) -> wy_component {
    for (const PageComponentNode& node : nodes) {
      if (node.name == name) {
        return node.node;
      }
    }
    for (const PageComponentNode& node : nodes) {
      if (fallback != 0 && node.node == fallback) {
        return node.node;
      }
    }
    return 0;
  };
  for (PageScrollEntry& entry : page.view.scroll) {
    const wy_component target = find_node(entry.name, entry.component);
    if (target == 0) {
      entry.component = 0;
      entry.resolved = false;
      continue;
    }
    entry.component = target;
    entry.resolved = true;
    double actual_offset = entry.offset;
    double actual_max = entry.max_offset;
    if (ReadComponentF64(page.scene_context, target, WY_PROP_MAX_OFFSET, &actual_max)) {
      entry.max_offset = actual_max;
    }
    wy_value offset_value = wy_value_f64(entry.offset);
    const wy_status set_status =
        wy_component_set(page.scene_context, target, WY_PROP_OFFSET, &offset_value);
    if (set_status != WY_OK) {
      entry.resolved = false;
      continue;
    }
    if (ReadComponentF64(page.scene_context, target, WY_PROP_OFFSET, &actual_offset)) {
      entry.offset = actual_offset;
    }
    if (ReadComponentF64(page.scene_context, target, WY_PROP_MAX_OFFSET, &actual_max)) {
      entry.max_offset = actual_max;
    }
  }
  if (page.view.has_focus) {
    const wy_component target = find_node(page.view.focus_name, page.view.focus_component);
    if (target != 0) {
      const wy_value focused = wy_value_bool(1);
      wy_status focus_status =
          wy_component_set(page.scene_context, target, WY_PROP_FOCUSED, &focused);
      if (focus_status == WY_OK) {
        wy_value check = wy_value_zero();
        if (wy_component_get(page.scene_context, target, WY_PROP_FOCUSED, &check) != WY_OK ||
            check.kind != WY_VALUE_BOOL || check.u64 == 0) {
          (void)wy_node_set_focus(page.scene_context, target, 0);
          focus_status = wy_component_set(page.scene_context, target, WY_PROP_FOCUSED, &focused);
        }
      }
      page.view.focus_component = focus_status == WY_OK ? target : 0;
    } else {
      page.view.focus_component = 0;
    }
  } else {
    page.view.focus_component = 0;
  }
  return WY_OK;
}

wy_status BuildPageRoot(wy_app* app, Page& page) {
  Runtime& runtime = app->runtime;
  RouteDef* route = FindRoute(runtime, page.route);
  if (route == nullptr || page.scene_context == nullptr) {
    return Fail(app, WY_ERR_INVALID_STATE, "page.build",
                "page route or scene context is unavailable");
  }
  wy_app_page_context context = {};
  FillPageContext(app, page, &context);
  wy_component root = 0;
  wy_status status = WY_OK;
  std::string build_message;
  try {
    status = route->ops.build(route->ops.user, &context, &root);
  } catch (const std::bad_alloc&) {
    status = WY_ERR_OUT_OF_MEMORY;
  } catch (...) {
    status = WY_ERR_INVALID_STATE;
  }
  if (status == WY_OK && root != 0 && wy_component_is_valid(page.scene_context, root) == 0) {
    status = WY_ERR_INVALID_HANDLE;
    build_message = "page build returned an invalid root";
  }
  if (status == WY_OK) {
    page.root = root;
    page.boundary.fallback_active = false;
    page.boundary.error_status = WY_OK;
    page.boundary.error_message.clear();
    if (page.root != 0) {
      SetPageRootVisible(app, page, false);
    }
    return WY_OK;
  }
  if (build_message.empty()) {
    build_message = "page build failed";
  }

  if (route->error_boundary.fallback != nullptr && !page.boundary.building_fallback) {
    struct FallbackScope {
      PageRuntimeBoundary& boundary;
      ~FallbackScope() { boundary.building_fallback = false; }
    } scope{page.boundary};
    page.boundary.building_fallback = true;
    ++page.boundary.fallback_builds;
    if (page.root != 0 && wy_component_is_valid(page.scene_context, page.root) != 0) {
      wy_component_destroy(page.scene_context, page.root);
    }
    page.root = 0;
    wy_app_page_context fallback_context = {};
    FillPageContext(app, page, &fallback_context);
    wy_component fallback_root = 0;
    const wy_str text{static_cast<uint32_t>(build_message.size()), WY_STR_BORROWED,
                      build_message.empty() ? nullptr : build_message.data()};
    wy_status fallback_status = WY_OK;
    try {
      fallback_status = route->error_boundary.fallback(
          route->error_boundary.user, &fallback_context, status, text, &fallback_root);
    } catch (const std::bad_alloc&) {
      fallback_status = WY_ERR_OUT_OF_MEMORY;
    } catch (...) {
      fallback_status = WY_ERR_INVALID_STATE;
    }
    if (fallback_status == WY_OK && fallback_root != 0 &&
        wy_component_is_valid(page.scene_context, fallback_root) == 0) {
      fallback_status = WY_ERR_INVALID_HANDLE;
    }
    if (fallback_status == WY_OK) {
      page.root = fallback_root;
      if (page.root != 0) {
        SetPageRootVisible(app, page, false);
      }
      page.boundary.fallback_active = true;
      page.boundary.error_status = status;
      page.boundary.error_message = build_message;
      return WY_OK;
    }
    page.boundary.fallback_active = false;
    page.boundary.error_status = fallback_status;
    page.boundary.error_message = build_message;
    return Fail(app, fallback_status, "page.fallback", "page fallback failed");
  }
  return Fail(app, status, "page.build", build_message);
}

wy_status DeactivatePage(wy_app* app, Page& page) {
  Runtime& runtime = app->runtime;
  if (!page.active) {
    return WY_OK;
  }
  const wy_status task_status = CancelPageTasks(runtime, page.id);
  if (task_status != WY_OK) {
    return Fail(app, task_status, "page.deactivate", "a page-owned task is still running");
  }
  RouteDef* route = FindRoute(runtime, page.route);
  if (route != nullptr) {
    const wy_status status = CallPageLifecycle(app, page, route->ops.leave, route->ops.user);
    if (status != WY_OK) {
      return status;
    }
  }
  CapturePageViewState(app, page);
  page.active = false;
  CancelPageLoad(app, page);
  SetPageRootVisible(app, page, false);
  if (route == nullptr || route->cache_policy == WY_APP_PAGE_CACHE_NONE) {
    if (page.root != 0 && page.scene_context != nullptr &&
        wy_component_is_valid(page.scene_context, page.root) != 0) {
      wy_component_destroy(page.scene_context, page.root);
    }
    page.root = 0;
  }
  wenyi::DebugAfterPage(app, page.id, page.route, page.window, false);
  return WY_OK;
}

wy_status ActivatePage(wy_app* app, Page& page) {
  Runtime& runtime = app->runtime;
  RouteDef* route = FindRoute(runtime, page.route);
  if (route == nullptr) {
    return WY_ERR_INVALID_STATE;
  }
  if (page.root == 0) {
    const wy_status build_status = BuildPageRoot(app, page);
    if (build_status != WY_OK) {
      return build_status;
    }
  }
  const wy_status visible_status = SetPageRootVisible(app, page, true);
  if (visible_status != WY_OK) {
    return visible_status;
  }
  const wy_status status = CallPageLifecycle(app, page, route->ops.enter, route->ops.user);
  if (status != WY_OK) {
    SetPageRootVisible(app, page, false);
    return status;
  }
  page.active = true;
  if (page.view.captured) {
    RestorePageViewState(app, page);
  }
  if (route->loader.configured && route->loader.start != nullptr) {
    wy_app_page_load load = 0;
    (void)StartPageLoad(app, page, &load);
  }
  wenyi::DebugAfterPage(app, page.id, page.route, page.window, true);
  return WY_OK;
}

wy_status DisposePage(wy_app* app, uint64_t id) {
  Runtime& runtime = app->runtime;
  Page* page = FindPage(runtime, id);
  if (page == nullptr) {
    return WY_OK;
  }
  RouteDef* route = FindRoute(runtime, page->route);
  if (page->active) {
    const wy_status deactivate = DeactivatePage(app, *page);
    if (deactivate == WY_ERR_BUSY) {
      return deactivate;
    }
  }
  const wy_status task_status = CancelPageTasks(runtime, id);
  if (task_status != WY_OK) {
    return Fail(app, task_status, "page.dispose", "a page-owned task is still running");
  }
  CancelPageLoad(app, *page);
  if (route != nullptr) {
    CallPageLifecycle(app, *page, route->ops.dispose, route->ops.user);
  }
  if (page->root != 0 && page->scene_context != nullptr &&
      wy_component_is_valid(page->scene_context, page->root) != 0) {
    wy_component_destroy(page->scene_context, page->root);
  }
  page->root = 0;
  page->scene_context = nullptr;
  std::vector<uint64_t> owned_slices;
  for (const auto& entry : runtime.slices) {
    if (entry.second.scope == WY_STORE_SCOPE_PAGE && entry.second.owner == id) {
      owned_slices.push_back(entry.first);
    }
  }
  for (uint64_t slice : owned_slices) {
    DestroySliceInternal(runtime, slice);
  }
  for (auto it = runtime.page_loads.begin(); it != runtime.page_loads.end();) {
    if (it->second == id) {
      it = runtime.page_loads.erase(it);
    } else {
      ++it;
    }
  }
  {
    std::lock_guard<std::mutex> lock(runtime.task_mutex);
    runtime.live_task_pages.erase(id);
  }
  page->destroyed = true;
  runtime.destroyed_pages.insert(id);
  runtime.pages.erase(id);
  return WY_OK;
}

wy_status DestroyForwardPages(wy_app* app, NavigationStack& navigation, uint64_t except) {
  if (navigation.pages.empty() || navigation.index + 1 >= navigation.pages.size()) {
    return WY_OK;
  }
  std::vector<uint64_t> removed(
      navigation.pages.begin() + static_cast<std::ptrdiff_t>(navigation.index + 1),
      navigation.pages.end());
  navigation.pages.erase(
      navigation.pages.begin() + static_cast<std::ptrdiff_t>(navigation.index + 1),
      navigation.pages.end());
  for (uint64_t page : removed) {
    if (page != except) {
      DisposePage(app, page);
    }
  }
  return WY_OK;
}

std::vector<std::string> SplitPath(const std::string& path) {
  std::vector<std::string> segments;
  size_t index = 0;
  while (index < path.size()) {
    while (index < path.size() && path[index] == '/') {
      ++index;
    }
    if (index >= path.size()) {
      break;
    }
    size_t end = index;
    while (end < path.size() && path[end] != '/') {
      ++end;
    }
    segments.emplace_back(path.data() + index, end - index);
    index = end;
  }
  return segments;
}

struct PathSegmentView {
  const char* data = nullptr;
  size_t size = 0;
};

bool NextPathSegment(std::string_view path, size_t* cursor, PathSegmentView* out) {
  size_t index = *cursor;
  while (index < path.size() && path[index] == '/') {
    ++index;
  }
  if (index >= path.size()) {
    *cursor = path.size();
    return false;
  }
  size_t end = index;
  while (end < path.size() && path[end] != '/') {
    ++end;
  }
  out->data = path.data() + index;
  out->size = end - index;
  *cursor = end;
  return true;
}

size_t CountPathSegments(std::string_view path) {
  size_t count = 0;
  size_t cursor = 0;
  PathSegmentView segment;
  while (NextPathSegment(path, &cursor, &segment)) {
    ++count;
  }
  return count;
}

const Field* FindFieldByName(const Schema& schema, std::string_view name) {
  for (const auto& entry : schema.fields) {
    if (entry.second.name == name) {
      return &entry.second;
    }
  }
  return nullptr;
}

const char* NullTerminatePathText(std::string_view text, char* stack, size_t stack_size,
                                  std::string* heap) {
  if (text.size() < stack_size) {
    if (!text.empty()) {
      std::memcpy(stack, text.data(), text.size());
    }
    stack[text.size()] = '\0';
    return stack;
  }
  heap->assign(text.data(), text.size());
  return heap->c_str();
}

wy_status ConvertPathValue(const Field& field, std::string_view text, std::string& storage,
                           wy_value* out) {
  out->struct_size = WY_VALUE_MIN_SIZE;
  switch (field.kind) {
    case WY_VALUE_STR:
      storage.assign(text.data(), text.size());
      out->kind = WY_VALUE_STR;
      out->str = wy_str{static_cast<uint32_t>(storage.size()), WY_STR_BORROWED, storage.data()};
      return WY_OK;
    case WY_VALUE_I64: {
      char stack_text[64];
      std::string heap_text;
      const char* parsed_text =
          NullTerminatePathText(text, stack_text, sizeof(stack_text), &heap_text);
      char* end = nullptr;
      const long long parsed = std::strtoll(parsed_text, &end, 10);
      if (end == nullptr || end == parsed_text || *end != '\0') {
        return WY_ERR_INVALID_ARGUMENT;
      }
      *out = wy_value_i64(static_cast<int64_t>(parsed));
      return WY_OK;
    }
    case WY_VALUE_U64: {
      char stack_text[64];
      std::string heap_text;
      const char* parsed_text =
          NullTerminatePathText(text, stack_text, sizeof(stack_text), &heap_text);
      char* end = nullptr;
      const unsigned long long parsed = std::strtoull(parsed_text, &end, 10);
      if (end == nullptr || end == parsed_text || *end != '\0') {
        return WY_ERR_INVALID_ARGUMENT;
      }
      out->kind = WY_VALUE_U64;
      out->u64 = static_cast<uint64_t>(parsed);
      return WY_OK;
    }
    case WY_VALUE_F64: {
      char stack_text[64];
      std::string heap_text;
      const char* parsed_text =
          NullTerminatePathText(text, stack_text, sizeof(stack_text), &heap_text);
      char* end = nullptr;
      const double parsed = std::strtod(parsed_text, &end);
      if (end == nullptr || end == parsed_text || *end != '\0') {
        return WY_ERR_INVALID_ARGUMENT;
      }
      *out = wy_value_f64(parsed);
      return WY_OK;
    }
    case WY_VALUE_BOOL:
      if (text == "true" || text == "1") {
        *out = wy_value_bool(1);
        return WY_OK;
      }
      if (text == "false" || text == "0") {
        *out = wy_value_bool(0);
        return WY_OK;
      }
      return WY_ERR_INVALID_ARGUMENT;
    default:
      return WY_ERR_UNSUPPORTED;
  }
}

wy_status MatchRoutePath(const RouteDef& route, std::string_view input,
                         std::vector<std::string>& storage, std::vector<wy_app_value>& values) {
  if (input.data() == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const std::string_view pattern_text(route.path);
  const size_t segment_count = CountPathSegments(pattern_text);
  if (segment_count != CountPathSegments(input)) {
    return WY_ERR_NOT_FOUND;
  }
  size_t pattern_cursor = 0;
  size_t input_cursor = 0;
  PathSegmentView pattern_segment;
  PathSegmentView actual_segment;
  bool have_pattern = NextPathSegment(pattern_text, &pattern_cursor, &pattern_segment);
  bool have_actual = NextPathSegment(input, &input_cursor, &actual_segment);
  while (have_pattern && have_actual) {
    if (pattern_segment.size != 0 && pattern_segment.data[0] == ':') {
      const std::string_view name(pattern_segment.data + 1, pattern_segment.size - 1);
      const Field* field = FindFieldByName(route.params, name);
      if (field == nullptr) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      for (const wy_app_value& existing : values) {
        if (existing.key == field->key) {
          return WY_ERR_INVALID_ARGUMENT;
        }
      }
      if (storage.capacity() < storage.size() + segment_count) {
        storage.reserve(storage.size() + segment_count);
      }
      if (values.capacity() < values.size() + segment_count) {
        values.reserve(values.size() + segment_count);
      }
      std::string captured;
      wy_value value = wy_value_zero();
      const wy_status status = ConvertPathValue(
          *field, std::string_view(actual_segment.data, actual_segment.size), captured, &value);
      if (status != WY_OK) {
        return status;
      }
      storage.push_back(std::move(captured));
      if (value.kind == WY_VALUE_STR) {
        value.str.data = storage.back().data();
        value.str.len = static_cast<uint32_t>(storage.back().size());
      }
      values.push_back(wy_app_value{field->key, value});
    } else if (std::string_view(pattern_segment.data, pattern_segment.size) !=
               std::string_view(actual_segment.data, actual_segment.size)) {
      return WY_ERR_NOT_FOUND;
    }
    have_pattern = NextPathSegment(pattern_text, &pattern_cursor, &pattern_segment);
    have_actual = NextPathSegment(input, &input_cursor, &actual_segment);
  }
  return have_pattern == have_actual ? WY_OK : WY_ERR_NOT_FOUND;
}

void MergeParams(std::vector<wy_app_value>& values, const wy_app_value* params, uint32_t count) {
  for (uint32_t index = 0; index < count; ++index) {
    bool replaced = false;
    for (wy_app_value& existing : values) {
      if (existing.key == params[index].key) {
        existing.value = params[index].value;
        replaced = true;
        break;
      }
    }
    if (!replaced) {
      values.push_back(params[index]);
    }
  }
}

wy_status CanLeavePage(wy_app* app, Page* page) {
  if (page == nullptr) {
    return WY_OK;
  }
  Runtime& runtime = app->runtime;
  RouteDef* route = FindRoute(runtime, page->route);
  if (route == nullptr || route->ops.can_leave == nullptr) {
    return WY_OK;
  }
  wy_app_page_context context = {};
  FillPageContext(app, *page, &context);
  wy_status status = WY_OK;
  try {
    status = route->ops.can_leave(route->ops.user, &context);
  } catch (...) {
    status = WY_ERR_INVALID_STATE;
  }
  if (status == WY_ERR_DENIED) {
    return WY_ERR_DENIED;
  }
  if (status != WY_OK) {
    return Fail(app, status, "router.guard", "route guard failed");
  }
  return WY_OK;
}

wy_status NavigateInternal(wy_app* app, NavigationStack& navigation, wy_app_window window,
                           RouteDef& route, const wy_app_value* params, uint32_t param_count,
                           bool replace, bool require_modal) {
  Runtime& runtime = app->runtime;
  if (runtime.navigating) {
    return Fail(app, WY_ERR_REENTRANT, "router.navigate", "navigation is already in progress");
  }
  if (require_modal && route.presentation != WY_APP_ROUTE_MODAL) {
    return Fail(app, WY_ERR_INVALID_ARGUMENT, "router.modal", "route is not a modal route");
  }
  const wy_status validation =
      ValidateValuesAgainstSchema(route.params, params, param_count, false, true);
  if (validation != WY_OK) {
    return Fail(app, validation, "router.navigate", "invalid route parameters");
  }
  struct NavigatingScope {
    Runtime& runtime;
    ~NavigatingScope() { runtime.navigating = false; }
  } navigating_scope{runtime};
  runtime.navigating = true;

  Page* current = nullptr;
  if (navigation.index < navigation.pages.size()) {
    current = FindPage(runtime, navigation.pages[navigation.index]);
  }

  // Copy parameters before any user callback can run. Route matching passes
  // transient parameter storage, and a reentrant navigation attempt from a
  // leave guard must not invalidate the values this navigation still needs.
  Page page;
  page.route = route.id;
  page.window = window;
  page.scene_context = PageSceneContext(app, window);
  const wy_status param_status = StoreSchemaValues(page.params, params, param_count);
  if (param_status != WY_OK) {
    return Fail(app, param_status, "router.navigate", "parameter copy failed");
  }

  const wy_status guard_status = CanLeavePage(app, current);
  if (guard_status != WY_OK) {
    return guard_status;
  }
  page.id = runtime.next_page++;
  const uint64_t page_id = page.id;
  runtime.pages.emplace(page_id, std::move(page));
  {
    std::lock_guard<std::mutex> lock(runtime.task_mutex);
    runtime.live_task_pages.insert(page_id);
  }
  Page* created = FindPage(runtime, page_id);
  const wy_status build_status = BuildPageRoot(app, *created);
  if (build_status != WY_OK) {
    {
      std::lock_guard<std::mutex> lock(runtime.task_mutex);
      runtime.live_task_pages.erase(page_id);
    }
    runtime.pages.erase(page_id);
    runtime.destroyed_pages.insert(page_id);
    return build_status;
  }

  wy_status status = WY_OK;
  if (current != nullptr) {
    status = DeactivatePage(app, *current);
    if (status != WY_OK) {
      DisposePage(app, page_id);
      return status;
    }
  }

  if (replace) {
    if (current != nullptr) {
      const uint64_t old_id = current->id;
      navigation.pages[navigation.index] = page_id;
      DisposePage(app, old_id);
    } else {
      navigation.pages.push_back(page_id);
      navigation.index = navigation.pages.size() - 1;
    }
  } else {
    DestroyForwardPages(app, navigation, page_id);
    navigation.pages.push_back(page_id);
    navigation.index = navigation.pages.size() - 1;
  }

  Page* active = FindPage(runtime, page_id);
  if (active == nullptr) {
    return WY_ERR_INVALID_STATE;
  }
  status = ActivatePage(app, *active);
  if (status != WY_OK) {
    const uint64_t failed_id = active->id;
    DisposePage(app, failed_id);
    navigation.pages.pop_back();
    navigation.index = navigation.pages.empty() ? 0 : navigation.pages.size() - 1;
    if (current != nullptr) {
      ActivatePage(app, *current);
    }
    return status;
  }
  wenyi::DebugAfterRoute(app, route.id, page_id, window);
  return WY_OK;
}

wy_status StepBack(wy_app* app, NavigationStack& navigation, bool require_modal) {
  Runtime& runtime = app->runtime;
  if (navigation.pages.empty() || navigation.index == 0) {
    return WY_ERR_NOT_FOUND;
  }
  Page* current = FindPage(runtime, navigation.pages[navigation.index]);
  if (current == nullptr) {
    return WY_ERR_INVALID_STATE;
  }
  if (require_modal) {
    RouteDef* current_route = FindRoute(runtime, current->route);
    if (current_route == nullptr || current_route->presentation != WY_APP_ROUTE_MODAL) {
      return WY_ERR_NOT_FOUND;
    }
  }
  const wy_status guard_status = CanLeavePage(app, current);
  if (guard_status != WY_OK) {
    return guard_status;
  }
  const uint64_t current_id = current->id;
  const wy_status leave_status = DeactivatePage(app, *current);
  if (leave_status != WY_OK) {
    return leave_status;
  }
  const size_t old_index = navigation.index;
  --navigation.index;
  Page* target = FindPage(runtime, navigation.pages[navigation.index]);
  if (target == nullptr) {
    navigation.index = old_index;
    return WY_ERR_INVALID_STATE;
  }
  const wy_status activate_status = ActivatePage(app, *target);
  if (activate_status != WY_OK) {
    navigation.index = old_index;
    Page* restore = FindPage(runtime, current_id);
    if (restore != nullptr) {
      ActivatePage(app, *restore);
    }
    return activate_status;
  }
  wenyi::DebugAfterRoute(app, target->route, target->id, target->window);
  return WY_OK;
}

wy_status StepForward(wy_app* app, NavigationStack& navigation) {
  Runtime& runtime = app->runtime;
  if (navigation.pages.empty() || navigation.index + 1 >= navigation.pages.size()) {
    return WY_ERR_NOT_FOUND;
  }
  Page* current = FindPage(runtime, navigation.pages[navigation.index]);
  if (current == nullptr) {
    return WY_ERR_INVALID_STATE;
  }
  const wy_status guard_status = CanLeavePage(app, current);
  if (guard_status != WY_OK) {
    return guard_status;
  }
  const uint64_t current_id = current->id;
  const wy_status leave_status = DeactivatePage(app, *current);
  if (leave_status != WY_OK) {
    return leave_status;
  }
  const size_t old_index = navigation.index;
  ++navigation.index;
  Page* target = FindPage(runtime, navigation.pages[navigation.index]);
  if (target == nullptr) {
    navigation.index = old_index;
    return WY_ERR_INVALID_STATE;
  }
  const wy_status activate_status = ActivatePage(app, *target);
  if (activate_status != WY_OK) {
    navigation.index = old_index;
    Page* restore = FindPage(runtime, current_id);
    if (restore != nullptr) {
      ActivatePage(app, *restore);
    }
    return activate_status;
  }
  wenyi::DebugAfterRoute(app, target->route, target->id, target->window);
  return WY_OK;
}

void DisposeAllPages(wy_app* app) {
  Runtime& runtime = app->runtime;
  while (!runtime.pages.empty()) {
    const uint64_t id = runtime.pages.begin()->first;
    DisposePage(app, id);
  }
  runtime.app_navigation.pages.clear();
  runtime.app_navigation.index = 0;
  for (auto& entry : runtime.windows) {
    entry.second.navigation.pages.clear();
    entry.second.navigation.index = 0;
  }
}

wy_status NavigatePathInternal(wy_app* app, NavigationStack& navigation, wy_app_window window,
                               wy_str path, const wy_app_value* params, uint32_t param_count) {
  if (!ValidName(path) || path.data == nullptr || path.len == 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  Runtime& runtime = app->runtime;
  const std::string_view input(path.data, path.len);
  for (uint64_t route_id : runtime.route_order) {
    RouteDef* route = FindRoute(runtime, route_id);
    if (route == nullptr) {
      continue;
    }
    if (std::string_view(route->path) == input) {
      return NavigateInternal(app, navigation, window, *route, params, param_count, false, false);
    }
  }
  for (uint64_t route_id : runtime.route_order) {
    RouteDef* route = FindRoute(runtime, route_id);
    if (route == nullptr) {
      continue;
    }
    runtime.path_match_strings.clear();
    runtime.path_match_values.clear();
    const wy_status match =
        MatchRoutePath(*route, input, runtime.path_match_strings, runtime.path_match_values);
    if (match == WY_ERR_NOT_FOUND) {
      continue;
    }
    if (match != WY_OK) {
      return match;
    }
    MergeParams(runtime.path_match_values, params, param_count);
    return NavigateInternal(app, navigation, window, *route, runtime.path_match_values.data(),
                            static_cast<uint32_t>(runtime.path_match_values.size()), false, false);
  }
  return WY_ERR_NOT_FOUND;
}

wy_status RestoreNavigation(wy_app* app, NavigationStack& navigation, wy_app_window window,
                            const wy_app_route_entry* entries, uint32_t count,
                            uint32_t active_index) {
  Runtime& runtime = app->runtime;
  if (runtime.navigating) {
    return Fail(app, WY_ERR_REENTRANT, "router.restore", "navigation is already in progress");
  }
  if (count > kMaxPages) {
    return Fail(app, WY_ERR_LIMIT, "router.restore", "restored navigation stack is too large");
  }
  if (count == 0) {
    if (active_index != 0) {
      return Fail(app, WY_ERR_INVALID_ARGUMENT, "router.restore",
                  "active index is invalid for an empty stack");
    }
  } else {
    if (entries == nullptr || active_index >= count) {
      return Fail(app, WY_ERR_INVALID_ARGUMENT, "router.restore",
                  "restored navigation entries or active index are invalid");
    }
    for (uint32_t index = 0; index < count; ++index) {
      const wy_app_route_entry& entry = entries[index];
      if (entry.struct_size < WY_APP_ROUTE_ENTRY_MIN_SIZE || entry.flags != 0 ||
          entry.reserved != 0 || entry.route == 0 || entry.param_count > kMaxFields ||
          (entry.param_count != 0 && entry.params == nullptr)) {
        return Fail(app, WY_ERR_INVALID_ARGUMENT, "router.restore", "invalid route entry");
      }
      RouteDef* route = FindRoute(runtime, entry.route);
      if (route == nullptr) {
        return Fail(app, WY_ERR_INVALID_HANDLE, "router.restore", "route is not registered");
      }
      const wy_status validation =
          ValidateValuesAgainstSchema(route->params, entry.params, entry.param_count, false, true);
      if (validation != WY_OK) {
        return Fail(app, validation, "router.restore", "invalid route parameters");
      }
    }
  }

  Page* current = nullptr;
  if (navigation.index < navigation.pages.size()) {
    current = FindPage(runtime, navigation.pages[navigation.index]);
  }
  const wy_status guard_status = CanLeavePage(app, current);
  if (guard_status != WY_OK) {
    return guard_status;
  }
  if (runtime.navigating) {
    return Fail(app, WY_ERR_REENTRANT, "router.restore", "navigation is already in progress");
  }
  struct NavigatingScope {
    Runtime& runtime;
    ~NavigatingScope() { runtime.navigating = false; }
  } navigating_scope{runtime};
  runtime.navigating = true;

  const std::vector<uint64_t> previous = navigation.pages;
  navigation.pages.clear();
  navigation.index = 0;
  for (uint64_t page : previous) {
    DisposePage(app, page);
  }
  if (count == 0) {
    return WY_OK;
  }

  std::vector<uint64_t> restored;
  restored.reserve(count);
  for (uint32_t index = 0; index < count; ++index) {
    const wy_app_route_entry& entry = entries[index];
    Page page;
    page.id = runtime.next_page++;
    page.route = entry.route;
    page.window = window;
    page.scene_context = PageSceneContext(app, window);
    const wy_status param_status = StoreSchemaValues(page.params, entry.params, entry.param_count);
    if (param_status != WY_OK) {
      for (uint64_t created : restored) {
        DisposePage(app, created);
      }
      return Fail(app, param_status, "router.restore", "route parameter copy failed");
    }
    const uint64_t page_id = page.id;
    runtime.pages.emplace(page_id, std::move(page));
    {
      std::lock_guard<std::mutex> lock(runtime.task_mutex);
      runtime.live_task_pages.insert(page_id);
    }
    restored.push_back(page_id);
  }

  navigation.pages = restored;
  navigation.index = active_index;
  Page* active = FindPage(runtime, restored[active_index]);
  const wy_status activate_status =
      active == nullptr ? WY_ERR_INVALID_STATE : ActivatePage(app, *active);
  if (activate_status != WY_OK) {
    for (uint64_t created : restored) {
      DisposePage(app, created);
    }
    navigation.pages.clear();
    navigation.index = 0;
    return activate_status;
  }
  if (active != nullptr) {
    wenyi::DebugAfterRoute(app, active->route, active->id, window);
  }
  return WY_OK;
}

uint64_t AllocateWindowId(Runtime& runtime) {
  while (runtime.next_window == 0 ||
         runtime.windows.find(runtime.next_window) != runtime.windows.end() ||
         runtime.destroyed_windows.find(runtime.next_window) != runtime.destroyed_windows.end()) {
    ++runtime.next_window;
  }
  const uint64_t id = runtime.next_window;
  ++runtime.next_window;
  return id;
}

/* The runtime records parent/modal metadata and forwards it through the public
 * application-owned native window boundary when both endpoints are associated.
 * It never creates, destroys or owns the native window. */
wy_status SyncWindowNativeForwarding(wy_app* app, Window& window, bool explicit_call,
                                     bool force_forward) {
  if (window.native == nullptr) {
    if (explicit_call) {
      return Fail(app, WY_ERR_INVALID_STATE, "window.sync_native",
                  "window has no associated native window");
    }
    return WY_OK;
  }
  if (!explicit_call && !force_forward && window.parent == 0 && window.modal == 0) {
    return WY_OK;
  }
  wy_window* parent_native = nullptr;
  if (window.parent != 0) {
    Window* parent = FindWindow(app->runtime, window.parent);
    if (parent != nullptr) {
      parent_native = parent->native;
    }
    if (parent_native == nullptr) {
      if (explicit_call) {
        return Fail(app, WY_ERR_INVALID_STATE, "window.sync_native",
                    "runtime parent has no associated native window");
      }
      return WY_OK;
    }
  }
  if (!window.native_parent_applied_valid || window.native_parent_applied != parent_native) {
    const wy_status parent_status = wy_window_set_parent(window.native, parent_native);
    if (parent_status == WY_ERR_UNSUPPORTED && !explicit_call) {
      return WY_OK;
    }
    if (parent_status != WY_OK) {
      return Fail(app, parent_status, "window.sync_native", "native parent forwarding failed");
    }
    window.native_parent_applied = parent_native;
    window.native_parent_applied_valid = true;
    ++window.native_parent_forwards;
  }
  if (window.parent != 0 || window.modal != 0) {
    const uint8_t modal = window.modal != 0 ? 1u : 0u;
    if (!window.native_modal_applied_valid || window.native_modal_applied != modal) {
      const wy_status modal_status = wy_window_set_modal(window.native, modal);
      if (modal_status == WY_ERR_UNSUPPORTED && !explicit_call) {
        return WY_OK;
      }
      if (modal_status != WY_OK) {
        return Fail(app, modal_status, "window.sync_native", "native modal forwarding failed");
      }
      window.native_modal_applied = modal;
      window.native_modal_applied_valid = true;
      ++window.native_modal_forwards;
    }
  } else {
    window.native_modal_applied = 0;
    window.native_modal_applied_valid = true;
  }
  return WY_OK;
}

wy_status ValidateMessagePayload(const wy_value* payload) {
  if (payload == nullptr) {
    return WY_OK;
  }
  if (!ValidStoredValue(*payload) || payload->kind == WY_VALUE_UNKNOWN) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (payload->kind == WY_VALUE_HANDLE || payload->kind == WY_VALUE_POINTER) {
    return WY_ERR_UNSUPPORTED;
  }
  return WY_OK;
}

bool MessageMatches(const MessageSubscription& subscription, uint64_t message) {
  return subscription.message == WY_APP_MESSAGE_ANY || subscription.message == message;
}

wy_status EnqueueMessage(wy_app* app, wy_app_window sender, wy_app_window target,
                         wy_app_message message, const wy_value* payload, bool broadcast) {
  Runtime& runtime = app->runtime;
  if (message == 0 || message == WY_APP_MESSAGE_ANY) {
    return Fail(app, WY_ERR_INVALID_ARGUMENT, "message.send",
                "message ID must be a stable nonzero value");
  }
  if (sender != 0 && FindWindow(runtime, sender) == nullptr) {
    return Fail(app, WY_ERR_INVALID_HANDLE, "message.send", "sender window is not registered");
  }
  if (!broadcast && target != 0 && FindWindow(runtime, target) == nullptr) {
    return Fail(app, WY_ERR_INVALID_HANDLE, "message.send", "target window is not registered");
  }
  const wy_status payload_status = ValidateMessagePayload(payload);
  if (payload_status != WY_OK) {
    return Fail(app, payload_status, "message.send", "message payload kind is not transportable");
  }
  if (runtime.message_queue.size() >= kMaxQueuedMessages) {
    return Fail(app, WY_ERR_LIMIT, "message.send", "message queue is full");
  }
  QueuedMessage queued;
  queued.kind = MessageRecordKind::kMessage;
  queued.sender = sender;
  queued.target = target;
  queued.message = message;
  queued.broadcast = broadcast;
  if (payload != nullptr) {
    const wy_status copy_status = queued.payload.Set(*payload);
    if (copy_status != WY_OK) {
      return Fail(app, copy_status, "message.send", "payload copy failed");
    }
    queued.has_payload = true;
  }
  const uint32_t payload_kind =
      payload != nullptr ? payload->kind : static_cast<uint32_t>(WY_VALUE_NONE);
  runtime.message_queue.push_back(std::move(queued));
  if (broadcast) {
    ++runtime.message_counters.broadcast;
  } else {
    ++runtime.message_counters.sent;
  }
  RecordMessageHistory(runtime,
                       broadcast ? MessageHistoryEvent::kBroadcast : MessageHistoryEvent::kSent,
                       sender, broadcast ? 0 : target, message, 0, WY_OK, broadcast, payload_kind);
  return WY_OK;
}

void DropQueuedRequest(Runtime& runtime, uint64_t request) {
  runtime.message_queue.erase_if([request](const QueuedMessage& queued) {
    return (queued.kind == MessageRecordKind::kRequest ||
            queued.kind == MessageRecordKind::kReply) &&
           queued.request == request;
  });
}

wy_status EnqueueReplyRecord(wy_app* app, const RequestRecord& request, wy_status status,
                             const wy_value* payload) {
  Runtime& runtime = app->runtime;
  if (runtime.message_queue.size() >= kMaxQueuedMessages) {
    return WY_ERR_LIMIT;
  }
  QueuedMessage queued;
  queued.kind = MessageRecordKind::kReply;
  queued.sender = request.requester;
  queued.target = request.target;
  queued.message = request.message;
  queued.request = request.id;
  queued.reply = request.reply;
  queued.reply_user = request.user;
  queued.reply_status = status;
  if (payload != nullptr) {
    const wy_status copy_status = queued.payload.Set(*payload);
    if (copy_status != WY_OK) {
      return Fail(app, copy_status, "message.reply", "reply payload copy failed");
    }
    queued.has_payload = true;
  }
  const uint32_t payload_kind =
      payload != nullptr ? payload->kind : static_cast<uint32_t>(WY_VALUE_NONE);
  runtime.message_queue.push_back(std::move(queued));
  ++runtime.message_counters.replies;
  RecordMessageHistory(runtime, MessageHistoryEvent::kReply, request.requester, request.target,
                       request.message, request.id, status, false, payload_kind);
  return WY_OK;
}

void CancelRequestsForRequester(Runtime& runtime, wy_app_window window) {
  std::vector<uint64_t> canceled;
  for (const auto& entry : runtime.requests) {
    if (entry.second.requester == window) {
      canceled.push_back(entry.first);
    }
  }
  for (uint64_t request : canceled) {
    const auto record = runtime.requests.find(request);
    if (record != runtime.requests.end()) {
      RecordMessageHistory(runtime, MessageHistoryEvent::kCanceled, record->second.requester,
                           record->second.target, record->second.message, request, WY_ERR_CANCELED,
                           false, WY_VALUE_NONE);
    }
    runtime.requests.erase(request);
    DropQueuedRequest(runtime, request);
    ++runtime.message_counters.canceled;
  }
}

void FailRequestsForTarget(wy_app* app, wy_app_window window) {
  Runtime& runtime = app->runtime;
  std::vector<uint64_t> failed;
  for (const auto& entry : runtime.requests) {
    if (entry.second.target == window && !entry.second.replied) {
      failed.push_back(entry.first);
    }
  }
  for (uint64_t request : failed) {
    const auto found = runtime.requests.find(request);
    if (found == runtime.requests.end()) {
      continue;
    }
    RequestRecord record = found->second;
    record.replied = true;
    DropQueuedRequest(runtime, request);
    // The target window is closing. Complete the request with an explicit
    // cancellation reply so the requester is not left waiting forever. If the
    // shared queue is full the request is dropped without a callback.
    const wy_status queue_status = EnqueueReplyRecord(app, record, WY_ERR_CANCELED, nullptr);
    RecordMessageHistory(runtime, MessageHistoryEvent::kCompletedError, record.requester,
                         record.target, record.message, request, WY_ERR_CANCELED, false,
                         WY_VALUE_NONE);
    ++runtime.message_counters.canceled;
    ++runtime.message_counters.completed_with_error;
    if (queue_status == WY_OK) {
      found->second = std::move(record);
    } else {
      runtime.requests.erase(found);
    }
  }
}

void RemoveWindowMessageSubscriptions(wy_app* app, wy_app_window window) {
  Runtime& runtime = app->runtime;
  for (auto it = runtime.message_subscriptions.begin();
       it != runtime.message_subscriptions.end();) {
    if (it->second.window == window) {
      const uint64_t id = it->first;
      runtime.message_subscription_order.erase(
          std::remove(runtime.message_subscription_order.begin(),
                      runtime.message_subscription_order.end(), id),
          runtime.message_subscription_order.end());
      it = runtime.message_subscriptions.erase(it);
    } else {
      ++it;
    }
  }
  // A closing requester never receives a reply callback for its pending
  // requests. A closing target completes pending requests with an explicit
  // cancellation reply, delivered on the next pump.
  CancelRequestsForRequester(runtime, window);
  FailRequestsForTarget(app, window);
  runtime.message_queue.erase_if([window](const QueuedMessage& queued) {
    return queued.kind == MessageRecordKind::kMessage && !queued.broadcast &&
           queued.target == window;
  });
}

wy_status PumpMessages(wy_app* app, uint32_t max_messages, uint32_t* out_delivered) {
  Runtime& runtime = app->runtime;
  if (runtime.pumping_messages) {
    return Fail(app, WY_ERR_REENTRANT, "message.pump", "message pump is already active");
  }
  wy_context* debug_context = runtime.context;
  if (wenyi::DebugIsPaused(debug_context) &&
      !wenyi::DebugConsumeStep(debug_context, WY_DEBUG_STEP_MESSAGE)) {
    return WY_OK;
  }
  runtime.pumping_messages = true;
  struct PumpScope {
    Runtime& runtime;
    ~PumpScope() { runtime.pumping_messages = false; }
  } pump_scope{runtime};

  wy_status first_error = WY_OK;
  auto complete_request = [&](uint64_t request, wy_status status) {
    const auto found = runtime.requests.find(request);
    if (found == runtime.requests.end() || found->second.replied) {
      return;
    }
    RequestRecord record = found->second;
    record.replied = true;
    DropQueuedRequest(runtime, request);
    const wy_status queue_status = EnqueueReplyRecord(app, record, status, nullptr);
    if (queue_status == WY_OK) {
      found->second = std::move(record);
    } else {
      runtime.requests.erase(found);
      if (first_error == WY_OK) {
        first_error = queue_status;
      }
    }
  };

  for (uint32_t processed = 0; processed < max_messages; ++processed) {
    if (processed > 0 && wenyi::DebugIsPaused(debug_context)) {
      break;
    }
    if (runtime.message_queue.empty()) {
      break;
    }
    QueuedMessage queued = std::move(runtime.message_queue.front());
    runtime.message_queue.pop_front();
    ++*out_delivered;
    ++runtime.message_counters.delivered;

    if (queued.kind == MessageRecordKind::kMessage) {
      if (!queued.broadcast && queued.target != 0 &&
          FindWindow(runtime, queued.target) == nullptr) {
        continue;
      }
      RecordMessageHistory(
          runtime, MessageHistoryEvent::kDelivered, queued.sender,
          queued.broadcast ? 0 : queued.target, queued.message, 0, WY_OK, queued.broadcast,
          queued.has_payload ? queued.payload.value.kind : static_cast<uint32_t>(WY_VALUE_NONE));
      runtime.message_dispatch_ids.assign(runtime.message_subscription_order.begin(),
                                          runtime.message_subscription_order.end());
      for (uint64_t subscription_id : runtime.message_dispatch_ids) {
        const auto found = runtime.message_subscriptions.find(subscription_id);
        if (found == runtime.message_subscriptions.end() || found->second.handles_requests) {
          continue;
        }
        const MessageSubscription& subscription = found->second;
        if (!queued.broadcast && subscription.window != queued.target) {
          continue;
        }
        if (!MessageMatches(subscription, queued.message)) {
          continue;
        }
        const wy_app_window callback_target =
            queued.broadcast ? subscription.window : queued.target;
        const wy_value* payload = queued.has_payload ? &queued.payload.value : nullptr;
        runtime.dispatching_message = true;
        try {
          subscription.callback(subscription.user, queued.sender, callback_target, queued.message,
                                payload);
        } catch (const std::bad_alloc&) {
          if (first_error == WY_OK) {
            first_error = WY_ERR_OUT_OF_MEMORY;
          }
        } catch (...) {
          if (first_error == WY_OK) {
            first_error = WY_ERR_INVALID_STATE;
          }
        }
        runtime.dispatching_message = false;
      }
      wenyi::DebugAfterMessage(app, queued.message, queued.target, queued.sender, queued.request);
      continue;
    }

    if (queued.kind == MessageRecordKind::kRequest) {
      const auto found = runtime.requests.find(queued.request);
      if (found == runtime.requests.end() || found->second.replied) {
        continue;
      }
      if (queued.sender != 0 && FindWindow(runtime, queued.sender) == nullptr) {
        runtime.requests.erase(found);
        DropQueuedRequest(runtime, queued.request);
        continue;
      }
      if (queued.target != 0 && FindWindow(runtime, queued.target) == nullptr) {
        complete_request(queued.request, WY_ERR_CANCELED);
        continue;
      }
      bool handled = false;
      wy_status handler_error = WY_OK;
      runtime.message_dispatch_ids.assign(runtime.message_subscription_order.begin(),
                                          runtime.message_subscription_order.end());
      for (uint64_t subscription_id : runtime.message_dispatch_ids) {
        const auto subscription = runtime.message_subscriptions.find(subscription_id);
        if (subscription == runtime.message_subscriptions.end() ||
            !subscription->second.handles_requests) {
          continue;
        }
        if (subscription->second.window != queued.target) {
          continue;
        }
        if (!MessageMatches(subscription->second, queued.message)) {
          continue;
        }
        handled = true;
        const wy_value* payload = queued.has_payload ? &queued.payload.value : nullptr;
        runtime.dispatching_message = true;
        try {
          subscription->second.request_callback(subscription->second.user, queued.sender,
                                                queued.target, queued.message, queued.request,
                                                payload);
        } catch (const std::bad_alloc&) {
          handler_error = WY_ERR_OUT_OF_MEMORY;
        } catch (...) {
          handler_error = WY_ERR_INVALID_STATE;
        }
        runtime.dispatching_message = false;
      }
      if (!handled) {
        complete_request(queued.request, WY_ERR_NOT_FOUND);
      } else if (handler_error != WY_OK) {
        if (first_error == WY_OK) {
          first_error = handler_error;
        }
        complete_request(queued.request, handler_error);
      }
      const wy_status request_status = !handled ? WY_ERR_NOT_FOUND : handler_error;
      RecordMessageHistory(
          runtime, MessageHistoryEvent::kRequestDelivered, queued.sender, queued.target,
          queued.message, queued.request, request_status, false,
          queued.has_payload ? queued.payload.value.kind : static_cast<uint32_t>(WY_VALUE_NONE));
      if (request_status != WY_OK) {
        RecordMessageHistory(
            runtime, MessageHistoryEvent::kCompletedError, queued.sender, queued.target,
            queued.message, queued.request, request_status, false,
            queued.has_payload ? queued.payload.value.kind : static_cast<uint32_t>(WY_VALUE_NONE));
      }
      wenyi::DebugAfterMessage(app, queued.message, queued.target, queued.sender, queued.request);
      continue;
    }

    // Reply delivery. The request record is removed before the callback so a
    // duplicate reply or cancel inside the callback is rejected.
    const auto found = runtime.requests.find(queued.request);
    if (found == runtime.requests.end()) {
      continue;
    }
    if (queued.sender != 0 && FindWindow(runtime, queued.sender) == nullptr) {
      runtime.requests.erase(found);
      continue;
    }
    const RequestRecord record = found->second;
    runtime.requests.erase(found);
    RecordMessageHistory(
        runtime, MessageHistoryEvent::kDelivered, queued.sender, queued.target, queued.message,
        queued.request, queued.reply_status, false,
        queued.has_payload ? queued.payload.value.kind : static_cast<uint32_t>(WY_VALUE_NONE));
    if (record.reply == nullptr) {
      continue;
    }
    const wy_value* payload = queued.has_payload ? &queued.payload.value : nullptr;
    runtime.dispatching_message = true;
    try {
      record.reply(record.user, queued.request, queued.reply_status, payload);
    } catch (const std::bad_alloc&) {
      if (first_error == WY_OK) {
        first_error = WY_ERR_OUT_OF_MEMORY;
      }
    } catch (...) {
      if (first_error == WY_OK) {
        first_error = WY_ERR_INVALID_STATE;
      }
    }
    runtime.dispatching_message = false;
    wenyi::DebugAfterMessage(app, queued.message, queued.target, queued.sender, queued.request);
  }
  if (first_error != WY_OK) {
    return Fail(app, first_error, "message.pump", "a message callback failed");
  }
  return WY_OK;
}

wy_status PostTaskInternal(wy_app* app, wy_app_window owner_window, wy_app_page owner_page,
                           bool timed, uint64_t delay_ns, wy_app_task_fn callback, void* user,
                           wy_app_task* out_task) {
  if (out_task == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_task = 0;
  if (!IsApp(app) || callback == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (owner_window != 0 && owner_page != 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const uint64_t posted_now = RuntimeNowNsForPost(app);
  try {
    std::lock_guard<std::mutex> lock(app->runtime.task_mutex);
    if (!app->runtime.alive) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (owner_window != 0 &&
        app->runtime.live_task_windows.find(owner_window) == app->runtime.live_task_windows.end()) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (owner_page != 0 &&
        app->runtime.live_task_pages.find(owner_page) == app->runtime.live_task_pages.end()) {
      return WY_ERR_INVALID_HANDLE;
    }
    Task task;
    task.id = app->runtime.next_task++;
    task.owner_window = owner_window;
    task.owner_page = owner_page;
    task.callback = callback;
    task.user = user;
    task.timed = timed;
    task.sequence = app->runtime.next_task_sequence++;
    task.posted_at_ns = posted_now;
    if (timed) {
      task.deadline_ns = delay_ns > UINT64_MAX - posted_now ? UINT64_MAX : posted_now + delay_ns;
    }
    app->runtime.tasks.emplace(task.id, task);
    app->runtime.task_queue.push_back(task.id);
    ++app->runtime.task_counters.posted;
    RecordTaskHistoryLocked(app->runtime, TaskHistoryEvent::kPosted, task, WY_OK, posted_now);
    if (app->runtime.context != nullptr && std::this_thread::get_id() != app->runtime.owner) {
      // Thread-safe posting can arrive while the owner is blocked in a native
      // idle wait. The foreign-thread request-frame path is a wake-only hint,
      // so it wakes that wait without committing a frame or running the task
      // on the posting thread. Timed work needs the wake too so the owner can
      // recompute the earlier deadline. Keep it under task_mutex so the owner
      // cannot destroy the context before the hint is issued.
      wy_context_request_frame(app->runtime.context);
    }
    *out_task = task.id;
    return WY_OK;
  } catch (...) {
    return WY_ERR_OUT_OF_MEMORY;
  }
}

wy_status CancelWindowTasks(Runtime& runtime, wy_app_window window) {
  try {
    std::lock_guard<std::mutex> lock(runtime.task_mutex);
    for (const auto& entry : runtime.tasks) {
      if (entry.second.owner_window == window && entry.second.running) {
        return WY_ERR_BUSY;
      }
    }
    const uint64_t now_ns = runtime.clock_initialized ? runtime.last_clock_ns : SteadyNowNs();
    std::vector<uint64_t> canceled;
    for (auto it = runtime.tasks.begin(); it != runtime.tasks.end();) {
      if (it->second.owner_window == window) {
        if (!it->second.canceled) {
          RecordTaskHistoryLocked(runtime, TaskHistoryEvent::kCanceled, it->second, WY_ERR_CANCELED,
                                  now_ns);
          ++runtime.task_counters.canceled;
        }
        canceled.push_back(it->first);
        it = runtime.tasks.erase(it);
      } else {
        ++it;
      }
    }
    if (!canceled.empty()) {
      std::sort(canceled.begin(), canceled.end());
      runtime.task_queue.erase(std::remove_if(runtime.task_queue.begin(), runtime.task_queue.end(),
                                              [&canceled](uint64_t id) {
                                                return std::binary_search(canceled.begin(),
                                                                          canceled.end(), id);
                                              }),
                               runtime.task_queue.end());
    }
    runtime.live_task_windows.erase(window);
    return WY_OK;
  } catch (...) {
    return WY_ERR_OUT_OF_MEMORY;
  }
}

void DestroyAllComponents(wy_app* app) {
  Runtime& runtime = app->runtime;
  while (!runtime.component_instances.empty()) {
    const uint64_t id = runtime.component_instances.begin()->first;
    DestroyComponentInternal(app, id);
  }
}

}  // namespace
}  // namespace wenyi::app

namespace wenyi::app {

bool NextRuntimeWakeRemainingNs(wy_app* app, uint64_t* remaining_ns) {
  if (app == nullptr || remaining_ns == nullptr) {
    return false;
  }
  Runtime& runtime = app->runtime;
  std::lock_guard<std::mutex> lock(runtime.task_mutex);
  // Queued messages/requests are runnable immediate work on the owner loop.
  if (!runtime.message_queue.empty()) {
    *remaining_ns = 0;
    return true;
  }
  const bool clock_injected = runtime.clock_injected;
  const uint64_t now = clock_injected ? 0 : SteadyNowNs();
  bool found = false;
  uint64_t earliest = UINT64_MAX;
  for (const auto& entry : runtime.tasks) {
    const Task& task = entry.second;
    if (task.canceled || task.running) {
      continue;
    }
    if (!task.timed) {
      // Immediate tasks are runnable under deterministic clocks too.
      *remaining_ns = 0;
      return true;
    }
    if (clock_injected) {
      // Fake clock deadlines cannot be converted to a real native wait.
      continue;
    }
    if (!found || task.deadline_ns < earliest) {
      earliest = task.deadline_ns;
      found = true;
    }
  }
  if (!found) {
    return false;
  }
  *remaining_ns = earliest <= now ? 0 : earliest - now;
  return true;
}

}  // namespace wenyi::app

extern "C" {

int32_t WY_CALL wy_app_supports(uint64_t feature_bit) {
  switch (feature_bit) {
    case WY_APP_FEATURE_STORE:
    case WY_APP_FEATURE_TRANSACTIONS:
    case WY_APP_FEATURE_SELECTORS:
    case WY_APP_FEATURE_BINDINGS:
    case WY_APP_FEATURE_SUBSCRIPTIONS:
    case WY_APP_FEATURE_TASKS:
    case WY_APP_FEATURE_COMPONENTS:
    case WY_APP_FEATURE_PAGES:
    case WY_APP_FEATURE_ROUTER:
    case WY_APP_FEATURE_WINDOWS:
    case WY_APP_FEATURE_MESSAGES:
    case WY_APP_FEATURE_WINDOW_ROUTER:
    case WY_APP_FEATURE_CONTEXT:
    case WY_APP_FEATURE_KEYED_CHILDREN:
    case WY_APP_FEATURE_ROUTER_RESTORE:
    case WY_APP_FEATURE_MESSAGE_REQUESTS:
    case WY_APP_FEATURE_WINDOW_TASKS:
    case WY_APP_FEATURE_PAGE_LOADERS:
    case WY_APP_FEATURE_TIMERS:
    case WY_APP_FEATURE_PAGE_SCOPES:
    case WY_APP_FEATURE_PAGE_VIEW_STATE:
    case WY_APP_FEATURE_ERROR_BOUNDARIES:
    case WY_APP_FEATURE_SCENE_CONTEXT_BUILDERS:
    case WY_APP_FEATURE_NATIVE_FORWARDING:
    case WY_APP_FEATURE_RUNTIME_HISTORY:
      return 1;
    default:
      return 0;
  }
}

void WY_CALL wy_app_config_init(wy_app_config* config) {
  if (config == nullptr) {
    return;
  }
  std::memset(config, 0, sizeof(*config));
  config->struct_size = WY_APP_CONFIG_MIN_SIZE;
}

wy_status WY_CALL wy_app_create(const wy_app_config* config, wy_app** out_app) {
  if (out_app == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_app = nullptr;
  if (config == nullptr || config->struct_size < WY_APP_CONFIG_MIN_SIZE) {
    return config == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  if (config->flags != 0 || config->reserved[0] != 0 || config->reserved[1] != 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (config->context != nullptr && wy_context_is_owner_thread(config->context) == 0) {
    return WY_ERR_WRONG_THREAD;
  }
  wy_app* app = new (std::nothrow) wy_app();
  if (app == nullptr) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  app->magic = wenyi::app::kAppMagic;
  app->store.magic = wenyi::app::kStoreMagic;
  app->store.app = app;
  app->runtime.context = config->context;
  app->runtime.owner = std::this_thread::get_id();
  if (app->runtime.context != nullptr) {
    wenyi::SetContextAppHandle(app->runtime.context, app);
  }
  *out_app = app;
  return WY_OK;
}

void WY_CALL wy_app_destroy(wy_app* app) {
  if (!wenyi::app::IsApp(app)) {
    return;
  }
  if (std::this_thread::get_id() != app->runtime.owner) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(app->runtime.task_mutex);
    if (app->runtime.pumping_tasks || app->runtime.running_task != 0) {
      return;
    }
  }
  if (app->runtime.pumping_messages || app->runtime.dispatching_message ||
      app->runtime.navigating) {
    return;
  }
  app->runtime.navigating = true;
  wenyi::app::DisposeAllPages(app);
  wenyi::app::DestroyAllComponents(app);
  app->runtime.alive = false;
  {
    std::lock_guard<std::mutex> lock(app->runtime.task_mutex);
    app->runtime.tasks.clear();
    app->runtime.task_queue.clear();
    app->runtime.live_task_windows.clear();
    app->runtime.live_task_pages.clear();
    app->runtime.running_task = 0;
  }
  app->runtime.page_loads.clear();
  app->runtime.message_history.clear();
  app->runtime.task_history.clear();
  app->runtime.windows.clear();
  app->runtime.window_order.clear();
  app->runtime.message_subscriptions.clear();
  app->runtime.message_subscription_order.clear();
  app->runtime.message_queue.clear();
  app->runtime.requests.clear();
  app->runtime.bindings.clear();
  app->runtime.subscriptions.clear();
  app->runtime.selector_subscriptions.clear();
  app->runtime.selectors.clear();
  app->runtime.slices.clear();
  if (app->runtime.context != nullptr) {
    wenyi::SetContextAppHandle(app->runtime.context, nullptr);
  }
  app->magic = 0;
  app->store.magic = 0;
  app->store.app = nullptr;
  delete app;
}

wy_context* WY_CALL wy_app_context(wy_app* app) {
  if (!wenyi::app::IsApp(app)) {
    return nullptr;
  }
  return app->runtime.context;
}

wy_store* WY_CALL wy_app_store(wy_app* app) {
  if (!wenyi::app::IsApp(app)) {
    return nullptr;
  }
  return &app->store;
}

wy_status WY_CALL wy_app_get_info(wy_app* app, wy_app_info* out) {
  constexpr uint32_t kBaseInfoSize = static_cast<uint32_t>(offsetof(wy_app_info, window_count));
  if (out == nullptr || out->struct_size < kBaseInfoSize) {
    return out == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  const uint32_t capacity = out->struct_size;
  wy_app_info info = {};
  info.struct_size = WY_APP_INFO_MIN_SIZE;
  info.abi_major = WY_VERSION_MAJOR;
  info.abi_minor = WY_VERSION_MINOR;
  info.abi_revision = WY_VERSION_PATCH;
  info.feature_level = WY_APP_ABI_FEATURE_LEVEL;
  info.feature_bits =
      WY_APP_FEATURE_STORE | WY_APP_FEATURE_TRANSACTIONS | WY_APP_FEATURE_SELECTORS |
      WY_APP_FEATURE_BINDINGS | WY_APP_FEATURE_SUBSCRIPTIONS | WY_APP_FEATURE_TASKS |
      WY_APP_FEATURE_COMPONENTS | WY_APP_FEATURE_PAGES | WY_APP_FEATURE_ROUTER |
      WY_APP_FEATURE_WINDOWS | WY_APP_FEATURE_MESSAGES | WY_APP_FEATURE_WINDOW_ROUTER |
      WY_APP_FEATURE_CONTEXT | WY_APP_FEATURE_KEYED_CHILDREN | WY_APP_FEATURE_ROUTER_RESTORE |
      WY_APP_FEATURE_MESSAGE_REQUESTS | WY_APP_FEATURE_WINDOW_TASKS | WY_APP_FEATURE_PAGE_LOADERS |
      WY_APP_FEATURE_TIMERS | WY_APP_FEATURE_PAGE_SCOPES | WY_APP_FEATURE_PAGE_VIEW_STATE |
      WY_APP_FEATURE_ERROR_BOUNDARIES | WY_APP_FEATURE_SCENE_CONTEXT_BUILDERS |
      WY_APP_FEATURE_NATIVE_FORWARDING | WY_APP_FEATURE_RUNTIME_HISTORY;
  info.slice_count = static_cast<uint32_t>(app->runtime.slices.size());
  info.selector_count = static_cast<uint32_t>(app->runtime.selectors.size());
  info.binding_count = static_cast<uint32_t>(app->runtime.bindings.size());
  info.subscription_count = static_cast<uint32_t>(app->runtime.subscriptions.size() +
                                                  app->runtime.selector_subscriptions.size());
  info.component_def_count = static_cast<uint32_t>(app->runtime.component_defs.size());
  info.component_instance_count = static_cast<uint32_t>(app->runtime.component_instances.size());
  info.window_count = static_cast<uint32_t>(app->runtime.windows.size());
  info.message_subscription_count =
      static_cast<uint32_t>(app->runtime.message_subscriptions.size());
  info.queued_message_count = static_cast<uint32_t>(app->runtime.message_queue.size());
  uint32_t pending_requests = 0;
  for (const auto& entry : app->runtime.requests) {
    if (!entry.second.replied) {
      ++pending_requests;
    }
  }
  info.pending_request_count = pending_requests;
  const uint32_t copy_size = std::min<uint32_t>(capacity, static_cast<uint32_t>(sizeof(info)));
  std::memcpy(out, &info, copy_size);
  out->struct_size = copy_size;
  return WY_OK;
}

wy_status WY_CALL wy_app_get_error(wy_app* app, wy_error* out) {
  if (out == nullptr || out->struct_size < WY_ERROR_MIN_SIZE) {
    return out == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  wy_error error = {};
  error.struct_size = WY_ERROR_MIN_SIZE;
  error.status = app->runtime.last_status;
  error.domain = app->runtime.last_status == WY_OK ? 0 : WY_DOMAIN_STATE;
  error.code = app->runtime.last_status;
  error.severity = app->runtime.last_status == WY_OK ? 0 : 2;
  error.message.data = app->runtime.last_error.data();
  error.message.len = static_cast<uint32_t>(app->runtime.last_error.size());
  error.message.flags = WY_STR_BORROWED;
  error.operation.data = app->runtime.last_operation.data();
  error.operation.len = static_cast<uint32_t>(app->runtime.last_operation.size());
  error.operation.flags = WY_STR_BORROWED;
  *out = error;
  return WY_OK;
}

wy_status WY_CALL wy_app_clear_error(wy_app* app) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (std::this_thread::get_id() != app->runtime.owner) {
    return WY_ERR_WRONG_THREAD;
  }
  app->runtime.last_status = WY_OK;
  app->runtime.last_error.clear();
  app->runtime.last_operation.clear();
  return WY_OK;
}

void WY_CALL wy_app_request_frame(wy_app* app) {
  if (!wenyi::app::IsApp(app)) {
    return;
  }
  if (app->runtime.context != nullptr) {
    wy_context_request_frame(app->runtime.context);
  }
}

wy_status WY_CALL wy_app_post_task(wy_app* app, wy_app_task_fn callback, void* user,
                                   wy_app_task* out_task) {
  return wenyi::app::PostTaskInternal(app, 0, 0, false, 0, callback, user, out_task);
}

wy_status WY_CALL wy_app_post_task_for_window(wy_app* app, wy_app_window window,
                                              wy_app_task_fn callback, void* user,
                                              wy_app_task* out_task) {
  if (window == 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  return wenyi::app::PostTaskInternal(app, window, 0, false, 0, callback, user, out_task);
}

uint64_t WY_CALL wy_app_now_ns(wy_app* app) {
  if (!wenyi::app::IsApp(app)) {
    return 0;
  }
  if (std::this_thread::get_id() != app->runtime.owner) {
    return 0;
  }
  return wenyi::app::RuntimeNowNs(app->runtime);
}

wy_status WY_CALL wy_app_set_clock(wy_app* app, wy_app_clock_fn now, void* user) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "app.set_clock", [&]() -> wy_status {
    bool has_timed_tasks = false;
    {
      std::lock_guard<std::mutex> lock(app->runtime.task_mutex);
      for (const auto& entry : app->runtime.tasks) {
        if (entry.second.timed && !entry.second.canceled) {
          has_timed_tasks = true;
          break;
        }
      }
    }
    if (has_timed_tasks) {
      return wenyi::app::Fail(app, WY_ERR_BUSY, "app.set_clock", "timed tasks are still pending");
    }
    app->runtime.clock_fn = now;
    app->runtime.clock_user = now == nullptr ? nullptr : user;
    app->runtime.clock_injected = now != nullptr;
    app->runtime.clock_initialized = false;
    app->runtime.last_clock_ns = 0;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_post_task_after(wy_app* app, wy_app_window window, uint64_t delay_ns,
                                         wy_app_task_fn callback, void* user,
                                         wy_app_task* out_task) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "app.post_task_after", [&]() -> wy_status {
    if (window != 0 && wenyi::app::FindWindow(app->runtime, window) == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "app.post_task_after",
                              "window is not registered");
    }
    return wenyi::app::PostTaskInternal(app, window, 0, true, delay_ns, callback, user, out_task);
  });
}

wy_status WY_CALL wy_app_post_task_for_page(wy_app* app, wy_app_page page, uint64_t delay_ns,
                                            wy_app_task_fn callback, void* user,
                                            wy_app_task* out_task) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "app.post_task_for_page", [&]() -> wy_status {
    if (page == 0 || wenyi::app::FindPage(app->runtime, page) == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "app.post_task_for_page",
                              "page is not live");
    }
    return wenyi::app::PostTaskInternal(app, 0, page, delay_ns != 0, delay_ns, callback, user,
                                        out_task);
  });
}

wy_status WY_CALL wy_app_cancel_task(wy_app* app, wy_app_task task_id) {
  if (!wenyi::app::IsApp(app) || task_id == 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  try {
    std::lock_guard<std::mutex> lock(app->runtime.task_mutex);
    const auto found = app->runtime.tasks.find(task_id);
    if (found == app->runtime.tasks.end()) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (found->second.running) {
      return WY_ERR_BUSY;
    }
    if (!found->second.canceled) {
      const uint64_t now_ns =
          app->runtime.clock_initialized ? app->runtime.last_clock_ns : wenyi::app::SteadyNowNs();
      wenyi::app::RecordTaskHistoryLocked(app->runtime, wenyi::app::TaskHistoryEvent::kCanceled,
                                          found->second, WY_ERR_CANCELED, now_ns);
      ++app->runtime.task_counters.canceled;
    }
    found->second.canceled = true;
    return WY_OK;
  } catch (...) {
    return WY_ERR_INVALID_STATE;
  }
}

wy_status WY_CALL wy_app_pump_tasks(wy_app* app, uint32_t max_tasks, uint32_t* out_ran) {
  if (out_ran == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_ran = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "app.pump_tasks", [&]() -> wy_status {
    wy_context* debug_context = app->runtime.context;
    if (wenyi::DebugIsPaused(debug_context) &&
        !wenyi::DebugConsumeStep(debug_context, WY_DEBUG_STEP_TASK) &&
        !wenyi::DebugConsumeStep(debug_context, WY_DEBUG_STEP_TASK_COMPLETION)) {
      return WY_OK;
    }
    {
      std::lock_guard<std::mutex> lock(app->runtime.task_mutex);
      if (app->runtime.pumping_tasks) {
        return wenyi::app::Fail(app, WY_ERR_REENTRANT, "app.pump_tasks",
                                "task pump is already active");
      }
      app->runtime.pumping_tasks = true;
    }
    struct PumpScope {
      wenyi::app::Runtime& runtime;
      ~PumpScope() {
        std::lock_guard<std::mutex> lock(runtime.task_mutex);
        runtime.pumping_tasks = false;
      }
    } pump_scope{app->runtime};

    wy_status first_error = WY_OK;
    for (uint32_t index = 0; index < max_tasks; ++index) {
      const uint64_t now_ns = wenyi::app::RuntimeNowNs(app->runtime);
      wenyi::app::Task task;
      bool have_task = false;
      {
        std::lock_guard<std::mutex> lock(app->runtime.task_mutex);
        for (size_t position = 0; position < app->runtime.task_queue.size();) {
          const uint64_t id = app->runtime.task_queue[position];
          const auto found = app->runtime.tasks.find(id);
          if (found == app->runtime.tasks.end()) {
            app->runtime.task_queue.erase(app->runtime.task_queue.begin() +
                                          static_cast<std::ptrdiff_t>(position));
            continue;
          }
          if (found->second.canceled) {
            app->runtime.tasks.erase(found);
            app->runtime.task_queue.erase(app->runtime.task_queue.begin() +
                                          static_cast<std::ptrdiff_t>(position));
            continue;
          }
          if (found->second.timed && found->second.deadline_ns > now_ns) {
            ++position;
            continue;
          }
          found->second.running = true;
          app->runtime.running_task = id;
          task = found->second;
          have_task = true;
          app->runtime.task_queue.erase(app->runtime.task_queue.begin() +
                                        static_cast<std::ptrdiff_t>(position));
          wenyi::app::RecordTaskHistoryLocked(app->runtime, wenyi::app::TaskHistoryEvent::kStarted,
                                              task, WY_OK, now_ns);
          break;
        }
      }
      if (!have_task) {
        break;
      }
      wy_status callback_status = WY_OK;
      try {
        task.callback(task.user);
      } catch (const std::bad_alloc&) {
        callback_status = WY_ERR_OUT_OF_MEMORY;
      } catch (...) {
        callback_status = WY_ERR_INVALID_STATE;
      }
      if (callback_status != WY_OK && first_error == WY_OK) {
        first_error = callback_status;
      }
      const uint64_t completed_now = wenyi::app::RuntimeNowNs(app->runtime);
      {
        std::lock_guard<std::mutex> lock(app->runtime.task_mutex);
        app->runtime.tasks.erase(task.id);
        app->runtime.running_task = 0;
        ++app->runtime.task_counters.completed;
        wenyi::app::RecordTaskHistoryLocked(app->runtime, wenyi::app::TaskHistoryEvent::kCompleted,
                                            task, callback_status, completed_now);
      }
      ++*out_ran;
      wenyi::DebugAfterTask(app, task.id, task.owner_window);
      if (wenyi::DebugIsPaused(debug_context)) {
        break;
      }
    }
    return first_error;
  });
}

wy_status WY_CALL wy_app_window_register(wy_app* app, const wy_app_window_desc* desc,
                                         wy_app_window* out_window) {
  if (out_window == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_window = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window.register", [&]() -> wy_status {
    if (desc == nullptr || desc->struct_size < WY_APP_WINDOW_DESC_MIN_SIZE) {
      return wenyi::app::Fail(
          app, desc == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL,
          "window.register", "window descriptor is missing or too small");
    }
    if (desc->flags != 0 || desc->reserved != 0 || desc->modal > 1 || desc->reserved2[0] != 0 ||
        desc->reserved2[1] != 0 || !wenyi::app::ValidName(desc->name)) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "window.register",
                              "invalid window descriptor");
    }
    wenyi::app::Runtime& runtime = app->runtime;
    if (runtime.windows.size() >= wenyi::app::kMaxWindows) {
      return wenyi::app::Fail(app, WY_ERR_LIMIT, "window.register", "window registry is full");
    }
    if (desc->modal != 0 && desc->parent == 0) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "window.register",
                              "a modal window requires a parent");
    }
    uint64_t window_id = desc->id;
    if (window_id != 0 &&
        (runtime.windows.find(window_id) != runtime.windows.end() ||
         runtime.destroyed_windows.find(window_id) != runtime.destroyed_windows.end())) {
      return wenyi::app::Fail(app, WY_ERR_ALREADY_EXISTS, "window.register",
                              "runtime window ID is already used");
    }
    const wy_status parent_status = wenyi::app::ValidateWindowParent(app, window_id, desc->parent);
    if (parent_status != WY_OK) {
      return parent_status;
    }
    if (wenyi::app::NativeWindowAssociated(runtime, desc->native_window, 0)) {
      return wenyi::app::Fail(app, WY_ERR_ALREADY_EXISTS, "window.register",
                              "native window is already associated");
    }
    if (window_id == 0) {
      window_id = wenyi::app::AllocateWindowId(runtime);
    }
    wenyi::app::Window window;
    window.id = window_id;
    window.parent = desc->parent;
    window.modal = desc->modal;
    window.native = desc->native_window;
    window.name = wenyi::app::CopyName(desc->name);
    const wy_status forward_status =
        wenyi::app::SyncWindowNativeForwarding(app, window, false, false);
    if (forward_status != WY_OK) {
      return forward_status;
    }
    runtime.windows.emplace(window_id, std::move(window));
    runtime.window_order.push_back(window_id);
    {
      std::lock_guard<std::mutex> lock(runtime.task_mutex);
      runtime.live_task_windows.insert(window_id);
    }
    *out_window = window_id;
    wenyi::DebugAfterWindow(app, window_id, 0);
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_window_unregister(wy_app* app, wy_app_window window_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window.unregister", [&]() -> wy_status {
    if (window_id == 0) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "window.unregister",
                              "0 is the app-level route stack, not a window");
    }
    wenyi::app::Window* window = wenyi::app::FindWindow(app->runtime, window_id);
    if (window == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (app->runtime.navigating) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "window.unregister",
                              "navigation or teardown is already in progress");
    }
    if (wenyi::app::HasWindowChild(app->runtime, window_id)) {
      return wenyi::app::Fail(app, WY_ERR_BUSY, "window.unregister",
                              "registered child or modal windows must close first");
    }
    if (app->runtime.in_transaction || app->runtime.notifying) {
      return wenyi::app::Fail(
          app, WY_ERR_BUSY, "window.unregister",
          "window teardown is not allowed during a store transaction or callback");
    }
    struct TeardownScope {
      wenyi::app::Runtime& runtime;
      ~TeardownScope() { runtime.navigating = false; }
    } teardown_scope{app->runtime};
    app->runtime.navigating = true;

    wenyi::app::NavigationStack& navigation = window->navigation;
    if (!navigation.pages.empty() && navigation.index < navigation.pages.size()) {
      wenyi::app::Page* current =
          wenyi::app::FindPage(app->runtime, navigation.pages[navigation.index]);
      const wy_status guard_status = wenyi::app::CanLeavePage(app, current);
      if (guard_status != WY_OK) {
        return guard_status;
      }
    }
    {
      std::unordered_set<uint64_t> window_pages;
      for (const auto& entry : app->runtime.pages) {
        if (entry.second.window == window_id) {
          window_pages.insert(entry.first);
        }
      }
      std::lock_guard<std::mutex> lock(app->runtime.task_mutex);
      for (const auto& entry : app->runtime.tasks) {
        if (entry.second.running && entry.second.owner_page != 0 &&
            window_pages.find(entry.second.owner_page) != window_pages.end()) {
          return wenyi::app::Fail(app, WY_ERR_BUSY, "window.unregister",
                                  "a page-owned task is still running");
        }
      }
    }
    const wy_status task_status = wenyi::app::CancelWindowTasks(app->runtime, window_id);
    if (task_status != WY_OK) {
      return wenyi::app::Fail(app, task_status, "window.unregister",
                              "a window-owned task is still running");
    }
    std::vector<uint64_t> pages = navigation.pages;
    navigation.pages.clear();
    navigation.index = 0;
    for (uint64_t page : pages) {
      const wy_status dispose_status = wenyi::app::DisposePage(app, page);
      if (dispose_status != WY_OK) {
        return dispose_status;
      }
    }
    wenyi::app::RemoveWindowMessageSubscriptions(app, window_id);
    std::vector<uint64_t> owned_slices;
    for (const auto& entry : app->runtime.slices) {
      if (entry.second.scope == WY_STORE_SCOPE_WINDOW && entry.second.owner == window_id) {
        owned_slices.push_back(entry.first);
      }
    }
    for (uint64_t slice : owned_slices) {
      wenyi::app::DestroySliceInternal(app->runtime, slice);
    }
    app->runtime.windows.erase(window_id);
    app->runtime.window_order.erase(
        std::remove(app->runtime.window_order.begin(), app->runtime.window_order.end(), window_id),
        app->runtime.window_order.end());
    app->runtime.destroyed_windows.insert(window_id);
    wenyi::DebugAfterWindow(app, window_id, 3);
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_window_get_info(wy_app* app, wy_app_window window_id,
                                         wy_app_window_info* out) {
  constexpr uint32_t kLegacyWindowInfoSize =
      static_cast<uint32_t>(offsetof(wy_app_window_info, native_parent_forwards));
  if (out == nullptr || out->struct_size < kLegacyWindowInfoSize) {
    return out == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window.get_info", [&]() -> wy_status {
    wenyi::app::Window* window = wenyi::app::FindWindow(app->runtime, window_id);
    if (window == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    const uint32_t capacity = out->struct_size;
    wy_app_window_info info = {};
    info.struct_size = WY_APP_WINDOW_INFO_MIN_SIZE;
    info.state = window->state;
    info.window = window->id;
    info.parent = window->parent;
    info.modal = window->modal;
    info.focused = window->focused ? 1u : 0u;
    info.native_attached = window->native != nullptr ? 1u : 0u;
    info.page_stack_size = static_cast<uint32_t>(window->navigation.pages.size());
    info.page_stack_index =
        window->navigation.pages.empty() ? 0u : static_cast<uint32_t>(window->navigation.index);
    info.focus_requests = window->focus_requests;
    info.close_requests = window->close_requests;
    info.native_parent_forwards = window->native_parent_forwards;
    info.native_modal_forwards = window->native_modal_forwards;
    const uint32_t copy_size = std::min<uint32_t>(capacity, static_cast<uint32_t>(sizeof(info)));
    std::memcpy(out, &info, copy_size);
    out->struct_size = copy_size;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_window_count(wy_app* app, uint32_t* out_count) {
  if (out_count == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_count = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window.count", [&]() -> wy_status {
    *out_count = static_cast<uint32_t>(app->runtime.window_order.size());
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_window_at(wy_app* app, uint32_t index, wy_app_window* out_window) {
  if (out_window == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_window = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window.at", [&]() -> wy_status {
    if (index >= app->runtime.window_order.size()) {
      return WY_ERR_NOT_FOUND;
    }
    *out_window = app->runtime.window_order[index];
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_window_set_native(wy_app* app, wy_app_window window_id,
                                           wy_window* native_window) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window.set_native", [&]() -> wy_status {
    wenyi::app::Window* window = wenyi::app::FindWindow(app->runtime, window_id);
    if (window == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (window->native == native_window) {
      return WY_OK;
    }
    if (!window->navigation.pages.empty()) {
      return wenyi::app::Fail(app, WY_ERR_BUSY, "window.set_native",
                              "native association is fixed while pages exist");
    }
    if (wenyi::app::NativeWindowAssociated(app->runtime, native_window, window_id)) {
      return wenyi::app::Fail(app, WY_ERR_ALREADY_EXISTS, "window.set_native",
                              "native window is already associated");
    }
    wy_window* previous_native = window->native;
    window->native = native_window;
    window->native_parent_applied = nullptr;
    window->native_modal_applied = 0;
    window->native_parent_applied_valid = false;
    window->native_modal_applied_valid = false;
    const wy_status sync_status =
        wenyi::app::SyncWindowNativeForwarding(app, *window, false, false);
    if (sync_status != WY_OK) {
      window->native = previous_native;
      return sync_status;
    }
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_window_set_parent(wy_app* app, wy_app_window window_id,
                                           wy_app_window parent, uint32_t modal) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window.set_parent", [&]() -> wy_status {
    wenyi::app::Window* window = wenyi::app::FindWindow(app->runtime, window_id);
    if (window == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (modal > 1 || (modal != 0 && parent == 0)) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "window.set_parent",
                              "modal windows require a parent");
    }
    const wy_status parent_status = wenyi::app::ValidateWindowParent(app, window_id, parent);
    if (parent_status != WY_OK) {
      return parent_status;
    }
    const uint64_t old_parent = window->parent;
    const uint32_t old_modal = window->modal;
    window->parent = parent;
    window->modal = modal;
    const wy_status sync_status = wenyi::app::SyncWindowNativeForwarding(app, *window, false, true);
    if (sync_status != WY_OK) {
      window->parent = old_parent;
      window->modal = old_modal;
      (void)wenyi::app::SyncWindowNativeForwarding(app, *window, false, true);
      return sync_status;
    }
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_window_request_focus(wy_app* app, wy_app_window window_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window.request_focus", [&]() -> wy_status {
    wenyi::app::Window* window = wenyi::app::FindWindow(app->runtime, window_id);
    if (window == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (window->native != nullptr) {
      const wy_status native_status = wy_window_focus(window->native);
      if (native_status != WY_OK) {
        return wenyi::app::Fail(app, native_status, "window.request_focus",
                                "native window focus request failed");
      }
    }
    for (auto& entry : app->runtime.windows) {
      entry.second.focused = false;
    }
    window->focused = true;
    ++window->focus_requests;
    wenyi::DebugAfterWindow(app, window_id, 1);
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_window_request_close(wy_app* app, wy_app_window window_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window.request_close", [&]() -> wy_status {
    wenyi::app::Window* window = wenyi::app::FindWindow(app->runtime, window_id);
    if (window == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (window->native != nullptr) {
      const wy_status native_status = wy_window_request_close(window->native);
      if (native_status != WY_OK) {
        return wenyi::app::Fail(app, native_status, "window.request_close",
                                "native window close request failed");
      }
    }
    window->state = WY_APP_WINDOW_STATE_CLOSE_REQUESTED;
    ++window->close_requests;
    wenyi::DebugAfterWindow(app, window_id, 2);
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_window_cancel_close(wy_app* app, wy_app_window window_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window.cancel_close", [&]() -> wy_status {
    wenyi::app::Window* window = wenyi::app::FindWindow(app->runtime, window_id);
    if (window == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    window->state = WY_APP_WINDOW_STATE_OPEN;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_window_sync_native(wy_app* app, wy_app_window window_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window.sync_native", [&]() -> wy_status {
    wenyi::app::Window* window = wenyi::app::FindWindow(app->runtime, window_id);
    if (window == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    return wenyi::app::SyncWindowNativeForwarding(app, *window, true, true);
  });
}

wy_status WY_CALL wy_app_message_send(wy_app* app, wy_app_window sender, wy_app_window target,
                                      wy_app_message message, const wy_value* payload) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "message.send", [&]() -> wy_status {
    return wenyi::app::EnqueueMessage(app, sender, target, message, payload, false);
  });
}

wy_status WY_CALL wy_app_message_broadcast(wy_app* app, wy_app_window sender,
                                           wy_app_message message, const wy_value* payload) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "message.broadcast", [&]() -> wy_status {
    return wenyi::app::EnqueueMessage(app, sender, 0, message, payload, true);
  });
}

wy_status WY_CALL wy_app_message_subscribe(wy_app* app,
                                           const wy_app_message_subscription_desc* desc,
                                           wy_app_message_subscription* out_subscription) {
  if (out_subscription == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_subscription = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "message.subscribe", [&]() -> wy_status {
    if (desc == nullptr || desc->struct_size < WY_APP_MESSAGE_SUBSCRIPTION_DESC_MIN_SIZE) {
      return wenyi::app::Fail(
          app, desc == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL,
          "message.subscribe", "subscription descriptor is missing or too small");
    }
    if (desc->flags != 0 || desc->callback == nullptr || desc->message == 0) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "message.subscribe",
                              "invalid message subscription descriptor");
    }
    if (desc->window != 0 && wenyi::app::FindWindow(app->runtime, desc->window) == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "message.subscribe",
                              "subscription window is not registered");
    }
    if (app->runtime.message_subscriptions.size() >= wenyi::app::kMaxMessageSubscriptions) {
      return wenyi::app::Fail(app, WY_ERR_LIMIT, "message.subscribe",
                              "message subscription registry is full");
    }
    wenyi::app::MessageSubscription subscription;
    subscription.id = app->runtime.next_message_subscription++;
    subscription.window = desc->window;
    subscription.message = desc->message;
    subscription.callback = desc->callback;
    subscription.user = desc->user;
    app->runtime.message_subscriptions.emplace(subscription.id, subscription);
    app->runtime.message_subscription_order.push_back(subscription.id);
    *out_subscription = subscription.id;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_message_unsubscribe(wy_app* app,
                                             wy_app_message_subscription subscription_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "message.unsubscribe", [&]() -> wy_status {
    const auto found = app->runtime.message_subscriptions.find(subscription_id);
    if (found == app->runtime.message_subscriptions.end()) {
      return WY_ERR_INVALID_HANDLE;
    }
    app->runtime.message_subscriptions.erase(found);
    app->runtime.message_subscription_order.erase(
        std::remove(app->runtime.message_subscription_order.begin(),
                    app->runtime.message_subscription_order.end(), subscription_id),
        app->runtime.message_subscription_order.end());
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_pump_messages(wy_app* app, uint32_t max_messages,
                                       uint32_t* out_delivered) {
  if (out_delivered == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_delivered = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "message.pump", [&]() -> wy_status {
    return wenyi::app::PumpMessages(app, max_messages, out_delivered);
  });
}

wy_status WY_CALL wy_app_message_request(wy_app* app, const wy_app_message_request_desc* desc,
                                         wy_app_request* out_request) {
  if (out_request == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_request = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "message.request", [&]() -> wy_status {
    if (desc == nullptr || desc->struct_size < WY_APP_MESSAGE_REQUEST_DESC_MIN_SIZE) {
      return wenyi::app::Fail(
          app, desc == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL,
          "message.request", "request descriptor is missing or too small");
    }
    if (desc->flags != 0 || desc->reserved != 0 || desc->reply == nullptr || desc->message == 0 ||
        desc->message == WY_APP_MESSAGE_ANY) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "message.request",
                              "invalid message request descriptor");
    }
    if (desc->sender != 0 && wenyi::app::FindWindow(app->runtime, desc->sender) == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "message.request",
                              "requester window is not registered");
    }
    if (desc->target != 0 && wenyi::app::FindWindow(app->runtime, desc->target) == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "message.request",
                              "target window is not registered");
    }
    const wy_status payload_status = wenyi::app::ValidateMessagePayload(desc->payload);
    if (payload_status != WY_OK) {
      return wenyi::app::Fail(app, payload_status, "message.request",
                              "message payload kind is not transportable");
    }
    if (app->runtime.requests.size() >= wenyi::app::kMaxPendingRequests) {
      return wenyi::app::Fail(app, WY_ERR_LIMIT, "message.request", "request registry is full");
    }
    if (app->runtime.message_queue.size() >= wenyi::app::kMaxQueuedMessages) {
      return wenyi::app::Fail(app, WY_ERR_LIMIT, "message.request", "message queue is full");
    }
    wenyi::app::RequestRecord record;
    record.id = app->runtime.next_request++;
    record.requester = desc->sender;
    record.target = desc->target;
    record.message = desc->message;
    record.reply = desc->reply;
    record.user = desc->user;
    app->runtime.requests.emplace(record.id, record);

    wenyi::app::QueuedMessage queued;
    queued.kind = wenyi::app::MessageRecordKind::kRequest;
    queued.sender = desc->sender;
    queued.target = desc->target;
    queued.message = desc->message;
    queued.request = record.id;
    queued.reply = desc->reply;
    queued.reply_user = desc->user;
    if (desc->payload != nullptr) {
      const wy_status copy_status = queued.payload.Set(*desc->payload);
      if (copy_status != WY_OK) {
        app->runtime.requests.erase(record.id);
        return wenyi::app::Fail(app, copy_status, "message.request", "payload copy failed");
      }
      queued.has_payload = true;
    }
    try {
      app->runtime.message_queue.push_back(std::move(queued));
    } catch (const std::bad_alloc&) {
      app->runtime.requests.erase(record.id);
      return wenyi::app::Fail(app, WY_ERR_OUT_OF_MEMORY, "message.request",
                              "request queue allocation failed");
    }
    *out_request = record.id;
    ++app->runtime.message_counters.requests;
    wenyi::app::RecordMessageHistory(
        app->runtime, wenyi::app::MessageHistoryEvent::kRequest, desc->sender, desc->target,
        desc->message, record.id, WY_OK, false,
        desc->payload != nullptr ? desc->payload->kind : static_cast<uint32_t>(WY_VALUE_NONE));
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_message_reply(wy_app* app, wy_app_request request, wy_status status,
                                       const wy_value* payload) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "message.reply", [&]() -> wy_status {
    if (request == 0) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    const auto found = app->runtime.requests.find(request);
    if (found == app->runtime.requests.end()) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "message.reply",
                              "request is not pending");
    }
    if (found->second.replied) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_STATE, "message.reply",
                              "request already has a reply");
    }
    const wy_status payload_status = wenyi::app::ValidateMessagePayload(payload);
    if (payload_status != WY_OK) {
      return wenyi::app::Fail(app, payload_status, "message.reply",
                              "reply payload kind is not transportable");
    }
    const wy_status queue_status =
        wenyi::app::EnqueueReplyRecord(app, found->second, status, payload);
    if (queue_status != WY_OK) {
      return wenyi::app::Fail(app, queue_status, "message.reply", "reply could not be queued");
    }
    found->second.replied = true;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_message_cancel_request(wy_app* app, wy_app_request request) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "message.cancel_request", [&]() -> wy_status {
    if (request == 0) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    const auto found = app->runtime.requests.find(request);
    if (found == app->runtime.requests.end()) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (found->second.replied) {
      return WY_ERR_INVALID_STATE;
    }
    const wenyi::app::RequestRecord record = found->second;
    app->runtime.requests.erase(found);
    wenyi::app::DropQueuedRequest(app->runtime, request);
    ++app->runtime.message_counters.canceled;
    wenyi::app::RecordMessageHistory(app->runtime, wenyi::app::MessageHistoryEvent::kCanceled,
                                     record.requester, record.target, record.message, request,
                                     WY_ERR_CANCELED, false, WY_VALUE_NONE);
    return WY_OK;
  });
}

wy_status WY_CALL
wy_app_message_subscribe_requests(wy_app* app, const wy_app_message_request_subscription_desc* desc,
                                  wy_app_message_subscription* out_subscription) {
  if (out_subscription == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_subscription = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "message.subscribe_requests", [&]() -> wy_status {
    if (desc == nullptr || desc->struct_size < WY_APP_MESSAGE_REQUEST_SUBSCRIPTION_DESC_MIN_SIZE) {
      return wenyi::app::Fail(
          app, desc == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL,
          "message.subscribe_requests", "request subscription descriptor is missing or too small");
    }
    if (desc->flags != 0 || desc->callback == nullptr || desc->message == 0) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "message.subscribe_requests",
                              "invalid request subscription descriptor");
    }
    if (desc->window != 0 && wenyi::app::FindWindow(app->runtime, desc->window) == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "message.subscribe_requests",
                              "subscription window is not registered");
    }
    if (app->runtime.message_subscriptions.size() >= wenyi::app::kMaxMessageSubscriptions) {
      return wenyi::app::Fail(app, WY_ERR_LIMIT, "message.subscribe_requests",
                              "message subscription registry is full");
    }
    wenyi::app::MessageSubscription subscription;
    subscription.id = app->runtime.next_message_subscription++;
    subscription.window = desc->window;
    subscription.message = desc->message;
    subscription.request_callback = desc->callback;
    subscription.user = desc->user;
    subscription.handles_requests = true;
    app->runtime.message_subscriptions.emplace(subscription.id, subscription);
    app->runtime.message_subscription_order.push_back(subscription.id);
    *out_subscription = subscription.id;
    return WY_OK;
  });
}

wy_status WY_CALL wy_store_slice_create(wy_store* store, const wy_store_slice_desc* desc,
                                        wy_store_slice* out_slice) {
  if (out_slice == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_slice = 0;
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "store.slice_create", [&]() -> wy_status {
    if (desc == nullptr || desc->struct_size < WY_STORE_SLICE_DESC_MIN_SIZE) {
      return wenyi::app::Fail(
          app, desc == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL,
          "store.slice_create", "slice descriptor is missing or too small");
    }
    if (desc->id == 0 || desc->flags != 0 || desc->reserved != 0 || desc->reserved2 != 0 ||
        (desc->scope > WY_STORE_SCOPE_COMPONENT) || !wenyi::app::ValidName(desc->name)) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "store.slice_create",
                              "invalid slice descriptor");
    }
    if (desc->scope == WY_STORE_SCOPE_WINDOW &&
        wenyi::app::FindWindow(app->runtime, desc->owner) == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "store.slice_create",
                              "window-scoped slice owner is not registered");
    }
    if (desc->scope == WY_STORE_SCOPE_PAGE &&
        wenyi::app::FindPage(app->runtime, desc->owner) == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "store.slice_create",
                              "page-scoped slice owner is not live");
    }
    if (app->runtime.slices.find(desc->id) != app->runtime.slices.end() ||
        app->runtime.destroyed_slices.find(desc->id) != app->runtime.destroyed_slices.end()) {
      return wenyi::app::Fail(app, WY_ERR_ALREADY_EXISTS, "store.slice_create",
                              "slice ID is already used");
    }
    if (desc->field_count > wenyi::app::kMaxFields ||
        (desc->field_count != 0 && desc->fields == nullptr)) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "store.slice_create",
                              "invalid field table");
    }
    wenyi::app::Slice slice;
    slice.id = desc->id;
    slice.scope = desc->scope;
    slice.flags = desc->flags;
    slice.owner = desc->owner;
    slice.name = wenyi::app::CopyName(desc->name);
    for (uint32_t index = 0; index < desc->field_count; ++index) {
      const wy_store_field_desc& field_desc = desc->fields[index];
      if (field_desc.struct_size < WY_STORE_FIELD_DESC_MIN_SIZE ||
          (field_desc.flags & ~(WY_STORE_FIELD_READ_ONLY | WY_STORE_FIELD_REQUIRED)) != 0 ||
          field_desc.key == 0 || field_desc.key == WY_STORE_KEY_ANY || field_desc.reserved != 0 ||
          !wenyi::app::ValidFieldKind(field_desc.value_kind) ||
          !wenyi::app::ValidName(field_desc.name)) {
        return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "store.slice_create",
                                "invalid field descriptor");
      }
      wenyi::app::Field field;
      field.key = field_desc.key;
      field.kind = field_desc.value_kind;
      field.flags = field_desc.flags;
      field.name = wenyi::app::CopyName(field_desc.name);
      if (!slice.fields.emplace(field.key, std::move(field)).second) {
        return wenyi::app::Fail(app, WY_ERR_ALREADY_EXISTS, "store.slice_create",
                                "duplicate field key");
      }
    }
    app->runtime.slices.emplace(slice.id, std::move(slice));
    *out_slice = desc->id;
    return WY_OK;
  });
}

wy_status WY_CALL wy_store_slice_destroy(wy_store* store, wy_store_slice slice_id) {
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "store.slice_destroy", [&]() -> wy_status {
    if (app->runtime.in_transaction || app->runtime.notifying) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "store.slice_destroy",
                              "slice cannot be destroyed during a transaction or callback");
    }
    wenyi::app::Slice* slice = wenyi::app::FindSlice(app->runtime, slice_id);
    if (slice == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "store.slice_destroy",
                              "slice handle is not live");
    }
    wenyi::app::DestroySliceInternal(app->runtime, slice_id);
    return WY_OK;
  });
}

wy_status WY_CALL wy_store_set(wy_store* store, wy_store_slice slice_id, uint64_t key,
                               const wy_value* value) {
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "store.set", [&]() -> wy_status {
    if (app->runtime.notifying) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "store.set",
                              "store mutation is not allowed during notification");
    }
    if (value == nullptr || key == WY_STORE_KEY_ANY || value->kind <= WY_VALUE_NONE ||
        !wenyi::app::ValidStoredValue(*value)) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "store.set",
                              "missing, invalid or reserved value");
    }
    wenyi::app::Slice* slice = wenyi::app::FindSlice(app->runtime, slice_id);
    if (slice == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "store.set", "slice handle is not live");
    }
    const wenyi::app::Field* field = slice->FindField(key);
    if (!slice->fields.empty() && field == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_NOT_FOUND, "store.set",
                              "field is not declared by the slice schema");
    }
    if (field != nullptr) {
      const wy_status validation = wenyi::app::ValidateValueForField(*value, *field);
      if (validation != WY_OK) {
        return wenyi::app::Fail(app, validation, "store.set",
                                "value does not match the field schema");
      }
    }
    return wenyi::app::RecordSet(app, *slice, field, key, *value);
  });
}

wy_status WY_CALL wy_store_remove(wy_store* store, wy_store_slice slice_id, uint64_t key) {
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "store.remove", [&]() -> wy_status {
    if (app->runtime.notifying) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "store.remove",
                              "store mutation is not allowed during notification");
    }
    if (key == WY_STORE_KEY_ANY) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "store.remove", "reserved key");
    }
    wenyi::app::Slice* slice = wenyi::app::FindSlice(app->runtime, slice_id);
    if (slice == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "store.remove",
                              "slice handle is not live");
    }
    const wenyi::app::Field* field = slice->FindField(key);
    if (!slice->fields.empty() && field == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_NOT_FOUND, "store.remove",
                              "field is not declared by the slice schema");
    }
    return wenyi::app::RecordRemove(app, *slice, key);
  });
}

wy_status WY_CALL wy_store_get(wy_store* store, wy_store_slice slice_id, uint64_t key,
                               wy_value* out) {
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "store.get", [&]() -> wy_status {
    if (out == nullptr || out->kind != WY_VALUE_NONE || key == WY_STORE_KEY_ANY) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "store.get",
                              "output must be a zero value and the key must be valid");
    }
    wenyi::app::Slice* slice = wenyi::app::FindSlice(app->runtime, slice_id);
    if (slice == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "store.get", "slice handle is not live");
    }
    const wenyi::app::OwnedValue* value = slice->FindValue(key);
    if (value == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_NOT_FOUND, "store.get", "field is unset");
    }
    const wy_status status = wenyi::app::CopyValue(value->value, out);
    if (status != WY_OK) {
      return wenyi::app::Fail(app, status, "store.get", "value copy failed");
    }
    return WY_OK;
  });
}

wy_status WY_CALL wy_store_contains(wy_store* store, wy_store_slice slice_id, uint64_t key,
                                    uint8_t* out_contains) {
  if (out_contains == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_contains = 0;
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "store.contains", [&]() -> wy_status {
    if (key == WY_STORE_KEY_ANY) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "store.contains", "reserved key");
    }
    wenyi::app::Slice* slice = wenyi::app::FindSlice(app->runtime, slice_id);
    if (slice == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "store.contains",
                              "slice handle is not live");
    }
    *out_contains = slice->FindValue(key) != nullptr ? 1 : 0;
    return WY_OK;
  });
}

wy_status WY_CALL wy_store_transaction_begin(wy_store* store,
                                             wy_store_transaction* out_transaction) {
  if (out_transaction == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_transaction = 0;
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "store.transaction_begin", [&]() -> wy_status {
    if (app->runtime.in_transaction) {
      return wenyi::app::Fail(app, WY_ERR_BUSY, "store.transaction_begin",
                              "a transaction is already active");
    }
    if (app->runtime.notifying) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "store.transaction_begin",
                              "transaction cannot start during notification");
    }
    app->runtime.in_transaction = true;
    app->runtime.transaction_id = app->runtime.next_transaction++;
    app->runtime.transaction_changes.clear();
    app->runtime.transaction_index.clear();
    *out_transaction = app->runtime.transaction_id;
    return WY_OK;
  });
}

wy_status WY_CALL wy_store_transaction_commit(wy_store* store, wy_store_transaction transaction) {
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "store.transaction_commit", [&]() -> wy_status {
    if (!app->runtime.in_transaction || transaction == 0 ||
        transaction != app->runtime.transaction_id) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "store.transaction_commit",
                              "transaction handle is not active");
    }
    wenyi::app::Runtime& runtime = app->runtime;
    runtime.dispatch_changes.clear();
    runtime.dispatch_changes.swap(runtime.transaction_changes);
    runtime.transaction_index.clear();
    runtime.in_transaction = false;
    runtime.transaction_id = 0;
    struct DispatchScope {
      wenyi::app::Runtime& runtime;
      ~DispatchScope() {
        runtime.dispatch_changes.clear();
        runtime.transaction_changes.swap(runtime.dispatch_changes);
      }
    } dispatch_scope{runtime};
    return wenyi::app::DispatchChanges(app, runtime.dispatch_changes);
  });
}

wy_status WY_CALL wy_store_transaction_rollback(wy_store* store, wy_store_transaction transaction) {
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "store.transaction_rollback", [&]() -> wy_status {
    if (!app->runtime.in_transaction || transaction == 0 ||
        transaction != app->runtime.transaction_id) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "store.transaction_rollback",
                              "transaction handle is not active");
    }
    for (auto it = app->runtime.transaction_changes.rbegin();
         it != app->runtime.transaction_changes.rend(); ++it) {
      wenyi::app::Slice* slice = wenyi::app::FindSlice(app->runtime, it->slice);
      if (slice == nullptr) {
        continue;
      }
      if (it->had_old) {
        slice->values[it->key] = std::move(it->old_value);
      } else {
        slice->values.erase(it->key);
      }
    }
    app->runtime.transaction_changes.clear();
    app->runtime.transaction_index.clear();
    app->runtime.in_transaction = false;
    app->runtime.transaction_id = 0;
    return WY_OK;
  });
}

wy_status WY_CALL wy_store_subscribe(wy_store* store, wy_store_slice slice_id, uint64_t key,
                                     wy_store_change_fn callback, void* user,
                                     wy_store_subscription* out_subscription) {
  if (out_subscription == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_subscription = 0;
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "store.subscribe", [&]() -> wy_status {
    if (callback == nullptr || key == 0) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "store.subscribe",
                              "callback and key are required");
    }
    wenyi::app::Slice* slice = wenyi::app::FindSlice(app->runtime, slice_id);
    if (slice == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "store.subscribe",
                              "slice handle is not live");
    }
    wenyi::app::Subscription subscription;
    subscription.id = app->runtime.next_subscription++;
    subscription.slice = slice_id;
    subscription.key = key;
    subscription.callback = callback;
    subscription.user = user;
    app->runtime.subscriptions.emplace(subscription.id, subscription);
    app->runtime.subscription_order.push_back(subscription.id);
    *out_subscription = subscription.id;
    return WY_OK;
  });
}

wy_status WY_CALL wy_store_unsubscribe(wy_store* store, wy_store_subscription subscription_id) {
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "store.unsubscribe", [&]() -> wy_status {
    if (app->runtime.notifying) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "store.unsubscribe",
                              "subscription cannot be removed during notification");
    }
    app->runtime.subscriptions.erase(subscription_id);
    app->runtime.subscription_order.erase(
        std::remove(app->runtime.subscription_order.begin(), app->runtime.subscription_order.end(),
                    subscription_id),
        app->runtime.subscription_order.end());
    return WY_OK;
  });
}

wy_status WY_CALL wy_selector_create(wy_store* store, const wy_selector_desc* desc,
                                     wy_selector* out_selector) {
  if (out_selector == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_selector = 0;
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "selector.create", [&]() -> wy_status {
    if (desc == nullptr || desc->struct_size < WY_SELECTOR_DESC_MIN_SIZE) {
      return wenyi::app::Fail(
          app, desc == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL,
          "selector.create", "selector descriptor is missing or too small");
    }
    if (desc->id == 0 || desc->flags != 0 || desc->reserved != 0 || desc->compute == nullptr ||
        !wenyi::app::ValidName(desc->name) ||
        desc->dependency_count > wenyi::app::kMaxDependencies ||
        (desc->dependency_count != 0 && desc->dependencies == nullptr)) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "selector.create",
                              "invalid selector descriptor");
    }
    if (app->runtime.selectors.find(desc->id) != app->runtime.selectors.end() ||
        app->runtime.destroyed_selectors.find(desc->id) != app->runtime.destroyed_selectors.end()) {
      return wenyi::app::Fail(app, WY_ERR_ALREADY_EXISTS, "selector.create",
                              "selector ID is already used");
    }
    wenyi::app::Selector selector;
    selector.id = desc->id;
    selector.name = wenyi::app::CopyName(desc->name);
    selector.compute = desc->compute;
    selector.user = desc->user;
    for (uint32_t index = 0; index < desc->dependency_count; ++index) {
      const wy_selector_dep& dep = desc->dependencies[index];
      if (dep.struct_size < WY_SELECTOR_DEP_MIN_SIZE || dep.reserved != 0 ||
          wenyi::app::FindSlice(app->runtime, dep.slice) == nullptr || dep.key == 0) {
        return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "selector.create",
                                "invalid selector dependency");
      }
      const wenyi::app::Dependency dependency{dep.slice, dep.key};
      if (std::find_if(selector.dependencies.begin(), selector.dependencies.end(),
                       [&](const wenyi::app::Dependency& existing) {
                         return existing.slice == dependency.slice &&
                                existing.key == dependency.key;
                       }) != selector.dependencies.end()) {
        return wenyi::app::Fail(app, WY_ERR_ALREADY_EXISTS, "selector.create",
                                "duplicate selector dependency");
      }
      selector.dependencies.push_back(dependency);
    }
    app->runtime.selectors.emplace(selector.id, std::move(selector));
    app->runtime.selector_order.push_back(desc->id);
    *out_selector = desc->id;
    return WY_OK;
  });
}

wy_status WY_CALL wy_selector_destroy(wy_store* store, wy_selector selector_id) {
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "selector.destroy", [&]() -> wy_status {
    if (app->runtime.notifying) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "selector.destroy",
                              "selector cannot be destroyed during notification");
    }
    if (app->runtime.selectors.erase(selector_id) == 0) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "selector.destroy",
                              "selector handle is not live");
    }
    app->runtime.destroyed_selectors.insert(selector_id);
    wenyi::app::EraseBindingsForSelector(app->runtime, selector_id);
    wenyi::app::EraseSubscriptionsForSelector(app->runtime, selector_id);
    app->runtime.selector_order.erase(std::remove(app->runtime.selector_order.begin(),
                                                  app->runtime.selector_order.end(), selector_id),
                                      app->runtime.selector_order.end());
    return WY_OK;
  });
}

wy_status WY_CALL wy_selector_get(wy_store* store, wy_selector selector_id, wy_value* out) {
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "selector.get", [&]() -> wy_status {
    if (out == nullptr || out->kind != WY_VALUE_NONE) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "selector.get",
                              "output must be a zero value");
    }
    wenyi::app::Selector* selector = wenyi::app::FindSelector(app->runtime, selector_id);
    if (selector == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "selector.get",
                              "selector handle is not live");
    }
    const wy_status compute_status = wenyi::app::ComputeSelector(app, *selector);
    if (compute_status != WY_OK) {
      return compute_status;
    }
    if (!selector->has_value) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_STATE, "selector.get", "selector has no value");
    }
    const wy_status status = wenyi::app::CopyValue(selector->value.value, out);
    if (status != WY_OK) {
      return wenyi::app::Fail(app, status, "selector.get", "value copy failed");
    }
    return WY_OK;
  });
}

wy_status WY_CALL wy_selector_subscribe(wy_store* store, wy_selector selector_id,
                                        wy_selector_change_fn callback, void* user,
                                        wy_selector_subscription* out_subscription) {
  if (out_subscription == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_subscription = 0;
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "selector.subscribe", [&]() -> wy_status {
    if (callback == nullptr || wenyi::app::FindSelector(app->runtime, selector_id) == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "selector.subscribe",
                              "callback and live selector are required");
    }
    wenyi::app::SelectorSubscription subscription;
    subscription.id = app->runtime.next_selector_subscription++;
    subscription.selector = selector_id;
    subscription.callback = callback;
    subscription.user = user;
    app->runtime.selector_subscriptions.emplace(subscription.id, subscription);
    app->runtime.selector_subscription_order.push_back(subscription.id);
    *out_subscription = subscription.id;
    return WY_OK;
  });
}

wy_status WY_CALL wy_selector_unsubscribe(wy_store* store,
                                          wy_selector_subscription subscription_id) {
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "selector.unsubscribe", [&]() -> wy_status {
    if (app->runtime.notifying) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "selector.unsubscribe",
                              "subscription cannot be removed during notification");
    }
    app->runtime.selector_subscriptions.erase(subscription_id);
    app->runtime.selector_subscription_order.erase(
        std::remove(app->runtime.selector_subscription_order.begin(),
                    app->runtime.selector_subscription_order.end(), subscription_id),
        app->runtime.selector_subscription_order.end());
    return WY_OK;
  });
}

wy_status WY_CALL wy_store_bind(wy_store* store, const wy_store_binding_desc* desc,
                                wy_binding* out_binding) {
  if (out_binding == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_binding = 0;
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "store.bind", [&]() -> wy_status {
    if (desc == nullptr || desc->struct_size < WY_STORE_BINDING_DESC_MIN_SIZE) {
      return wenyi::app::Fail(
          app, desc == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL,
          "store.bind", "binding descriptor is missing or too small");
    }
    wy_context* context = desc->context != nullptr ? desc->context : app->runtime.context;
    if (context == nullptr || desc->component == 0 || desc->property == 0 ||
        desc->source_kind > WY_BINDING_SOURCE_SELECTOR ||
        (desc->flags & ~WY_BINDING_RESET_ON_MISSING) != 0) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "store.bind",
                              "binding target is invalid");
    }
    if (wy_context_is_owner_thread(context) == 0) {
      return wenyi::app::Fail(app, WY_ERR_WRONG_THREAD, "store.bind",
                              "binding context is not on the owner thread");
    }
    wenyi::app::Binding binding;
    binding.id = app->runtime.next_binding++;
    binding.source = static_cast<wy_binding_source>(desc->source_kind);
    binding.slice = desc->slice;
    binding.key = desc->key;
    binding.selector = desc->selector;
    binding.context = context;
    binding.component = desc->component;
    binding.property = desc->property;
    binding.flags = desc->flags;
    if (binding.source == WY_BINDING_SOURCE_SLICE) {
      if (binding.slice == 0 || binding.key == 0 || binding.key == WY_STORE_KEY_ANY ||
          wenyi::app::FindSlice(app->runtime, binding.slice) == nullptr) {
        return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "store.bind",
                                "slice binding source is invalid");
      }
    } else if (wenyi::app::FindSelector(app->runtime, binding.selector) == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "store.bind",
                              "selector binding source is invalid");
    }

    bool remove = false;
    const wy_status apply_status = wenyi::app::ApplyBinding(app, binding, &remove);
    if (apply_status != WY_OK) {
      return wenyi::app::Fail(app, apply_status, "store.bind",
                              "initial binding application failed");
    }
    const uint64_t binding_id = binding.id;
    app->runtime.bindings.emplace(binding_id, std::move(binding));
    app->runtime.binding_order.push_back(binding_id);
    *out_binding = binding_id;
    return WY_OK;
  });
}

wy_status WY_CALL wy_store_unbind(wy_store* store, wy_binding binding_id) {
  wy_app* app = wenyi::app::AppFromStore(store);
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "store.unbind", [&]() -> wy_status {
    if (app->runtime.notifying) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "store.unbind",
                              "binding cannot be removed during notification");
    }
    app->runtime.bindings.erase(binding_id);
    app->runtime.binding_order.erase(std::remove(app->runtime.binding_order.begin(),
                                                 app->runtime.binding_order.end(), binding_id),
                                     app->runtime.binding_order.end());
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_component_def_register(wy_app* app, const wy_app_component_def_desc* desc,
                                                wy_app_component_def* out_definition) {
  if (out_definition == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_definition = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.def_register", [&]() -> wy_status {
    if (desc == nullptr || desc->struct_size < WY_APP_COMPONENT_DEF_DESC_MIN_SIZE) {
      return wenyi::app::Fail(
          app, desc == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL,
          "component.def_register", "definition descriptor is missing or too small");
    }
    if (desc->id == 0 || desc->flags != 0 || desc->reserved != 0 || desc->reserved2 != 0 ||
        desc->reserved3 != 0 || desc->reserved4 != 0 || desc->build == nullptr ||
        !wenyi::app::ValidName(desc->name) ||
        desc->update_policy > WY_APP_COMPONENT_UPDATE_MANUAL ||
        desc->prop_count > wenyi::app::kMaxFields || desc->state_count > wenyi::app::kMaxFields ||
        desc->slot_count > wenyi::app::kMaxFields ||
        (desc->prop_count != 0 && desc->props == nullptr) ||
        (desc->state_count != 0 && desc->state == nullptr) ||
        (desc->slot_count != 0 && desc->slots == nullptr)) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "component.def_register",
                              "invalid definition descriptor");
    }
    if (app->runtime.component_defs.find(desc->id) != app->runtime.component_defs.end() ||
        app->runtime.destroyed_component_defs.find(desc->id) !=
            app->runtime.destroyed_component_defs.end()) {
      return wenyi::app::Fail(app, WY_ERR_ALREADY_EXISTS, "component.def_register",
                              "definition ID is already used");
    }
    wenyi::app::ComponentDef definition;
    definition.id = desc->id;
    definition.name = wenyi::app::CopyName(desc->name);
    definition.build = desc->build;
    definition.user = desc->user;
    definition.update_policy = desc->update_policy;
    wy_status status = wenyi::app::BuildSchema(definition.props, desc->props, desc->prop_count);
    if (status != WY_OK) {
      return wenyi::app::Fail(app, status, "component.def_register", "invalid props schema");
    }
    status = wenyi::app::BuildSchema(definition.state, desc->state, desc->state_count);
    if (status != WY_OK) {
      return wenyi::app::Fail(app, status, "component.def_register", "invalid state schema");
    }
    for (uint32_t index = 0; index < desc->slot_count; ++index) {
      const wy_app_slot_def& slot = desc->slots[index];
      if (slot.struct_size < WY_APP_SLOT_DEF_MIN_SIZE || slot.flags != 0 || slot.key == 0 ||
          slot.key == WY_STORE_KEY_ANY || slot.reserved != 0 || slot.required > 1 ||
          !wenyi::app::ValidName(slot.name)) {
        return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "component.def_register",
                                "invalid slot definition");
      }
      wenyi::app::SlotDef stored;
      stored.key = slot.key;
      stored.required = slot.required != 0;
      stored.name = wenyi::app::CopyName(slot.name);
      if (!definition.slots.emplace(stored.key, std::move(stored)).second) {
        return wenyi::app::Fail(app, WY_ERR_ALREADY_EXISTS, "component.def_register",
                                "duplicate slot key");
      }
    }
    app->runtime.component_defs.emplace(definition.id, std::move(definition));
    *out_definition = desc->id;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_component_def_unregister(wy_app* app, wy_app_component_def definition_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.def_unregister", [&]() -> wy_status {
    const auto found = app->runtime.component_defs.find(definition_id);
    if (found == app->runtime.component_defs.end()) {
      return WY_ERR_INVALID_HANDLE;
    }
    for (const auto& entry : app->runtime.component_instances) {
      if (entry.second.definition == definition_id) {
        return wenyi::app::Fail(app, WY_ERR_BUSY, "component.def_unregister",
                                "definition is still used by an instance");
      }
    }
    app->runtime.component_defs.erase(found);
    app->runtime.destroyed_component_defs.insert(definition_id);
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_component_create(wy_app* app, const wy_app_component_instance_desc* desc,
                                          wy_app_component_instance* out_instance) {
  if (out_instance == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_instance = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.create", [&]() -> wy_status {
    constexpr uint32_t kLegacyInstanceDescSize =
        static_cast<uint32_t>(offsetof(wy_app_component_instance_desc, scene_context));
    if (desc == nullptr || desc->struct_size < kLegacyInstanceDescSize) {
      return wenyi::app::Fail(
          app, desc == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL,
          "component.create", "instance descriptor is missing or too small");
    }
    if (desc->flags != 0 || desc->reserved != 0 || desc->reserved2 != 0 || desc->reserved3 != 0 ||
        (desc->struct_size >= WY_APP_COMPONENT_INSTANCE_DESC_MIN_SIZE && desc->reserved4 != 0) ||
        app->runtime.context == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "component.create",
                              "invalid instance descriptor or missing context");
    }
    wy_context* resolved_scene =
        wenyi::app::ResolveInstanceSceneContext(app, desc, desc->parent_instance);
    if (desc->parent != 0 &&
        (resolved_scene == nullptr || wy_component_is_valid(resolved_scene, desc->parent) == 0)) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "component.create",
                              "native parent is invalid");
    }
    if (desc->struct_size >= WY_APP_COMPONENT_INSTANCE_DESC_MIN_SIZE &&
        desc->scene_context != nullptr && wy_context_is_owner_thread(desc->scene_context) == 0) {
      return wenyi::app::Fail(app, WY_ERR_WRONG_THREAD, "component.create",
                              "scene context is not on the owner thread");
    }
    wenyi::app::ComponentDef* definition =
        wenyi::app::FindComponentDef(app->runtime, desc->definition);
    if (definition == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "component.create",
                              "definition is not registered");
    }
    if (desc->parent_instance != 0 &&
        wenyi::app::FindComponentInstance(app->runtime, desc->parent_instance) == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "component.create",
                              "parent instance is invalid");
    }
    const wy_status prop_status = wenyi::app::ValidateValuesAgainstSchema(
        definition->props, desc->props, desc->prop_count, true, true);
    if (prop_status != WY_OK) {
      return wenyi::app::Fail(app, prop_status, "component.create", "invalid initial props");
    }
    if (desc->key != 0) {
      const auto parent_children = app->runtime.component_children.find(desc->parent_instance);
      if (parent_children != app->runtime.component_children.end() &&
          parent_children->second.find(desc->key) != parent_children->second.end()) {
        return wenyi::app::Fail(app, WY_ERR_ALREADY_EXISTS, "component.create",
                                "duplicate sibling key");
      }
    }
    const wy_status context_status =
        wenyi::app::CheckRequiredContext(app, *definition, desc->parent_instance);
    if (context_status != WY_OK) {
      return wenyi::app::Fail(app, context_status, "component.create",
                              context_status == WY_ERR_NOT_FOUND
                                  ? "required component context is not provided"
                                  : "required component context has the wrong value kind");
    }

    wenyi::app::ComponentInstance instance;
    instance.id = app->runtime.next_component_instance++;
    instance.definition = desc->definition;
    instance.parent_instance = desc->parent_instance;
    instance.owner = desc->owner;
    instance.key = desc->key;
    instance.scene_context = resolved_scene;
    instance.parent_native = desc->parent;
    const wy_status store_status =
        wenyi::app::StoreSchemaValues(instance.props, desc->props, desc->prop_count);
    if (store_status != WY_OK) {
      return wenyi::app::Fail(app, store_status, "component.create", "props copy failed");
    }
    if (desc->key != 0) {
      app->runtime.component_children[desc->parent_instance][desc->key] = instance.id;
    }
    const uint64_t instance_id = instance.id;
    app->runtime.component_instances.emplace(instance_id, std::move(instance));
    if (desc->parent_instance != 0) {
      wenyi::app::ComponentInstance* parent =
          wenyi::app::FindComponentInstance(app->runtime, desc->parent_instance);
      if (parent != nullptr) {
        parent->child_order.push_back(instance_id);
      }
    }
    *out_instance = instance_id;
    wenyi::app::ComponentInstance* created =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (created == nullptr) {
      return WY_ERR_INVALID_STATE;
    }
    const wy_status build_status = wenyi::app::BuildComponentRoot(app, *created, *definition);
    if (build_status != WY_OK) {
      return build_status;
    }
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_component_destroy(wy_app* app, wy_app_component_instance instance_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.destroy", [&]() -> wy_status {
    if (app->runtime.notifying) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "component.destroy",
                              "component cannot be destroyed during notification");
    }
    return wenyi::app::DestroyComponentInternal(app, instance_id);
  });
}

wy_status WY_CALL wy_app_component_set_props(wy_app* app, wy_app_component_instance instance_id,
                                             const wy_app_value* props, uint32_t prop_count) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.set_props", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    wenyi::app::ComponentDef* definition =
        wenyi::app::FindComponentDef(app->runtime, instance->definition);
    if (definition == nullptr) {
      return WY_ERR_INVALID_STATE;
    }
    if (instance->building || instance->running_effects) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "component.set_props",
                              "props cannot change during build/effects");
    }
    const wy_status status =
        wenyi::app::ValidateValuesAgainstSchema(definition->props, props, prop_count, false, false);
    if (status != WY_OK) {
      return wenyi::app::Fail(app, status, "component.set_props", "invalid props update");
    }
    const wy_status store_status =
        wenyi::app::StoreSchemaValues(instance->props, props, prop_count);
    if (store_status != WY_OK) {
      return wenyi::app::Fail(app, store_status, "component.set_props", "props copy failed");
    }
    if (definition->update_policy == WY_APP_COMPONENT_UPDATE_REBUILD) {
      const wy_status build_status =
          wenyi::app::RebuildInstanceSubtree(app, *instance, *definition);
      if (build_status != WY_OK) {
        return build_status;
      }
    }
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_component_get_prop(wy_app* app, wy_app_component_instance instance_id,
                                            uint64_t key, wy_value* out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.get_prop", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    const auto found = instance->props.find(key);
    if (found == instance->props.end()) {
      return WY_ERR_NOT_FOUND;
    }
    return wenyi::app::CopyValue(found->second.value, out);
  });
}

wy_status WY_CALL wy_app_component_get_props(wy_app* app, wy_app_component_instance instance_id,
                                             wy_app_value* out, uint32_t capacity,
                                             uint32_t* out_count) {
  if (out_count == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_count = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.get_props", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    std::vector<uint64_t> keys;
    keys.reserve(instance->props.size());
    for (const auto& entry : instance->props) {
      keys.push_back(entry.first);
    }
    std::sort(keys.begin(), keys.end());
    *out_count = static_cast<uint32_t>(keys.size());
    if (out == nullptr || capacity == 0) {
      return WY_OK;
    }
    if (capacity < keys.size()) {
      return WY_ERR_LIMIT;
    }
    for (size_t index = 0; index < keys.size(); ++index) {
      out[index].key = keys[index];
      out[index].value = wy_value_zero();
      const wy_status status =
          wenyi::app::CopyValue(instance->props.at(keys[index]).value, &out[index].value);
      if (status != WY_OK) {
        for (size_t cleanup = 0; cleanup < index; ++cleanup) {
          wenyi::app::ReleaseReturnedOwnedValue(&out[cleanup].value);
        }
        return status;
      }
    }
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_component_set_key(wy_app* app, wy_app_component_instance instance_id,
                                           uint64_t key) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.set_key", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (instance->building || instance->running_effects) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "component.set_key",
                              "key cannot change during build/effects");
    }
    if (instance->key == key) {
      return WY_OK;
    }
    if (key != 0) {
      const auto parent_children = app->runtime.component_children.find(instance->parent_instance);
      if (parent_children != app->runtime.component_children.end() &&
          parent_children->second.find(key) != parent_children->second.end()) {
        return WY_ERR_ALREADY_EXISTS;
      }
    }
    wenyi::app::DetachChildKey(app->runtime, *instance);
    instance->key = key;
    if (key != 0) {
      app->runtime.component_children[instance->parent_instance][key] = instance->id;
    }
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_component_find(wy_app* app, wy_app_component_instance parent_id,
                                        uint64_t key, wy_app_component_instance* out_instance) {
  if (out_instance == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_instance = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (key == 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  return wenyi::app::Guard(app, "component.find", [&]() -> wy_status {
    if (parent_id != 0 && wenyi::app::FindComponentInstance(app->runtime, parent_id) == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    const auto found = app->runtime.component_children.find(parent_id);
    if (found == app->runtime.component_children.end()) {
      return WY_ERR_NOT_FOUND;
    }
    const auto child = found->second.find(key);
    if (child == found->second.end()) {
      return WY_ERR_NOT_FOUND;
    }
    *out_instance = child->second;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_component_get_state(wy_app* app, wy_app_component_instance instance_id,
                                             uint64_t key, wy_value* out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.get_state", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    const auto found = instance->state.find(key);
    if (found == instance->state.end()) {
      return WY_ERR_NOT_FOUND;
    }
    return wenyi::app::CopyValue(found->second.value, out);
  });
}

wy_status WY_CALL wy_app_component_set_state(wy_app* app, wy_app_component_instance instance_id,
                                             uint64_t key, const wy_value* value) {
  if (!wenyi::app::IsApp(app) || value == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  return wenyi::app::Guard(app, "component.set_state", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (instance->building) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "component.set_state",
                              "state cannot change during build");
    }
    wenyi::app::ComponentDef* definition =
        wenyi::app::FindComponentDef(app->runtime, instance->definition);
    if (definition == nullptr) {
      return WY_ERR_INVALID_STATE;
    }
    const wy_app_value entry{key, *value};
    const wy_status status =
        wenyi::app::ValidateValuesAgainstSchema(definition->state, &entry, 1, false, false);
    if (status != WY_OK) {
      return wenyi::app::Fail(app, status, "component.set_state", "invalid state value");
    }
    wenyi::app::OwnedValue next;
    const wy_status copy_status = next.Set(*value);
    if (copy_status != WY_OK) {
      return wenyi::app::Fail(app, copy_status, "component.set_state", "state copy failed");
    }
    instance->state[key] = std::move(next);
    for (uint64_t effect_id : instance->effect_order) {
      const auto effect = instance->effects.find(effect_id);
      if (effect == instance->effects.end()) {
        continue;
      }
      if (std::find(effect->second.dependencies.begin(), effect->second.dependencies.end(), key) !=
          effect->second.dependencies.end()) {
        effect->second.dirty = true;
        if (instance->running_effects) {
          instance->effects_invalidated = true;
        }
      }
    }
    if (instance->running_effects) {
      return WY_OK;
    }
    uint32_t ran = 0;
    return wenyi::app::RunInstanceEffects(app, *instance, &ran);
  });
}

wy_status WY_CALL wy_app_component_request_rebuild(wy_app* app,
                                                   wy_app_component_instance instance_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.rebuild", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (instance->building || instance->running_effects) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "component.rebuild",
                              "rebuild cannot re-enter build/effects");
    }
    wenyi::app::ComponentDef* definition =
        wenyi::app::FindComponentDef(app->runtime, instance->definition);
    if (definition == nullptr) {
      return WY_ERR_INVALID_STATE;
    }
    return wenyi::app::RebuildInstanceSubtree(app, *instance, *definition);
  });
}

wy_status WY_CALL wy_app_component_get_root(wy_app* app, wy_app_component_instance instance_id,
                                            wy_component* out_root) {
  if (out_root == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_root = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.get_root", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    *out_root = instance->root;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_component_slot_attach(wy_app* app, wy_app_component_instance instance_id,
                                               uint64_t slot_key, wy_component native_component) {
  if (!wenyi::app::IsApp(app) || native_component == 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  return wenyi::app::Guard(app, "component.slot_attach", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    wenyi::app::ComponentDef* definition =
        wenyi::app::FindComponentDef(app->runtime, instance->definition);
    if (definition == nullptr || definition->slots.find(slot_key) == definition->slots.end()) {
      return WY_ERR_NOT_FOUND;
    }
    wy_context* scene = wenyi::app::ComponentSceneContext(app->runtime, *instance);
    if (scene == nullptr || wy_component_is_valid(scene, native_component) == 0) {
      return WY_ERR_INVALID_HANDLE;
    }
    instance->slots[slot_key] = native_component;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_component_slot_get(wy_app* app, wy_app_component_instance instance_id,
                                            uint64_t slot_key, wy_component* out_native_component) {
  if (out_native_component == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_native_component = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.slot_get", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    const auto found = instance->slots.find(slot_key);
    if (found == instance->slots.end()) {
      return WY_ERR_NOT_FOUND;
    }
    *out_native_component = found->second;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_component_slot_detach(wy_app* app, wy_app_component_instance instance_id,
                                               uint64_t slot_key) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.slot_detach", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    instance->slots.erase(slot_key);
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_component_effect_add(wy_app* app, wy_app_component_instance instance_id,
                                              const wy_app_effect_desc* desc,
                                              wy_app_effect* out_effect) {
  if (out_effect == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_effect = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.effect_add", [&]() -> wy_status {
    if (desc == nullptr || desc->struct_size < WY_APP_EFFECT_DESC_MIN_SIZE) {
      return wenyi::app::Fail(
          app, desc == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL,
          "component.effect_add", "effect descriptor is missing or too small");
    }
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (instance->running_effects) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "component.effect_add",
                              "effect cannot be added while effects run");
    }
    if (desc->flags != 0 || desc->reserved != 0 || desc->callback == nullptr ||
        desc->dependency_count > wenyi::app::kMaxDependencies ||
        (desc->dependency_count != 0 && desc->dependencies == nullptr)) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    wenyi::app::ComponentDef* definition =
        wenyi::app::FindComponentDef(app->runtime, instance->definition);
    if (definition == nullptr) {
      return WY_ERR_INVALID_STATE;
    }
    wenyi::app::Effect effect;
    effect.id = app->runtime.next_effect++;
    effect.instance = instance_id;
    effect.callback = desc->callback;
    effect.user = desc->user;
    for (uint32_t index = 0; index < desc->dependency_count; ++index) {
      const uint64_t key = desc->dependencies[index];
      if (key == 0 || definition->state.FindField(key) == nullptr ||
          std::find(effect.dependencies.begin(), effect.dependencies.end(), key) !=
              effect.dependencies.end()) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      effect.dependencies.push_back(key);
    }
    const uint64_t effect_id = effect.id;
    instance->effects.emplace(effect_id, std::move(effect));
    instance->effect_order.push_back(effect_id);
    *out_effect = effect_id;
    uint32_t ran = 0;
    return wenyi::app::RunInstanceEffects(app, *instance, &ran);
  });
}

wy_status WY_CALL wy_app_component_effect_remove(wy_app* app, wy_app_component_instance instance_id,
                                                 wy_app_effect effect_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.effect_remove", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    const auto found = instance->effects.find(effect_id);
    if (found == instance->effects.end()) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (found->second.running || instance->running_effects) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "component.effect_remove",
                              "effect cannot be removed while it is running");
    }
    if (found->second.has_run) {
      found->second.running = true;
      try {
        found->second.callback(found->second.user, instance_id, WY_APP_EFFECT_CLEANUP, effect_id);
      } catch (...) {
      }
      found->second.running = false;
    }
    instance->effects.erase(found);
    instance->effect_order.erase(
        std::remove(instance->effect_order.begin(), instance->effect_order.end(), effect_id),
        instance->effect_order.end());
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_component_run_effects(wy_app* app, wy_app_component_instance instance_id,
                                               uint32_t* out_ran) {
  if (out_ran == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_ran = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.run_effects", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    return wenyi::app::RunInstanceEffects(app, *instance, out_ran);
  });
}

wy_status WY_CALL wy_app_component_set_error_handler(wy_app* app,
                                                     wy_app_component_instance instance_id,
                                                     wy_app_component_error_fn callback,
                                                     void* user) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.set_error_handler", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    instance->error_handler = callback;
    instance->error_user = user;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_component_get_error(wy_app* app, wy_app_component_instance instance_id,
                                             wy_error* out) {
  if (out == nullptr || out->struct_size < WY_ERROR_MIN_SIZE) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.get_error", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    std::memset(out, 0, sizeof(*out));
    out->struct_size = WY_ERROR_MIN_SIZE;
    out->status = instance->error_status;
    out->domain = WY_DOMAIN_STATE;
    out->severity = instance->error_status == WY_OK ? 0 : 2;
    out->message =
        wy_str{static_cast<uint32_t>(instance->error_message.size()), WY_STR_BORROWED,
               instance->error_message.empty() ? nullptr : instance->error_message.data()};
    out->operation = wy_str{9, WY_STR_STATIC, "component"};
    out->detail = instance_id;
    return WY_OK;
  });
}

wy_status WY_CALL
wy_app_component_set_error_boundary(wy_app* app, wy_app_component_instance instance_id,
                                    const wy_app_component_error_boundary_desc* desc) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.set_error_boundary", [&]() -> wy_status {
    if (desc == nullptr || desc->struct_size < WY_APP_COMPONENT_ERROR_BOUNDARY_DESC_MIN_SIZE) {
      return wenyi::app::Fail(
          app, desc == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL,
          "component.set_error_boundary", "error boundary descriptor is missing or too small");
    }
    if (desc->flags != 0 || desc->reserved != 0 || desc->fallback == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "component.set_error_boundary",
                              "invalid error boundary descriptor");
    }
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (instance->building || instance->running_effects || instance->boundary.retrying ||
        instance->boundary.building_fallback) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "component.set_error_boundary",
                              "boundary cannot change during build/fallback/retry");
    }
    if (instance->boundary.fallback_active) {
      return wenyi::app::Fail(app, WY_ERR_BUSY, "component.set_error_boundary",
                              "boundary cannot change while fallback is active");
    }
    instance->boundary = wenyi::app::ComponentBoundary{};
    instance->boundary.configured = true;
    instance->boundary.fallback = desc->fallback;
    instance->boundary.user = desc->user;
    instance->boundary.max_retries = desc->max_retries;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_component_retry(wy_app* app, wy_app_component_instance instance_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.retry", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (!instance->boundary.configured || instance->boundary.fallback == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_STATE, "component.retry",
                              "component has no error boundary");
    }
    if (instance->building || instance->running_effects || instance->boundary.retrying ||
        instance->boundary.building_fallback) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "component.retry",
                              "retry cannot re-enter build/fallback/retry");
    }
    if (instance->boundary.max_retries != 0 &&
        instance->boundary.retry_count >= instance->boundary.max_retries) {
      return wenyi::app::Fail(app, WY_ERR_LIMIT, "component.retry",
                              "component retry limit reached");
    }
    wenyi::app::ComponentDef* definition =
        wenyi::app::FindComponentDef(app->runtime, instance->definition);
    if (definition == nullptr) {
      return WY_ERR_INVALID_STATE;
    }
    struct RetryScope {
      wenyi::app::ComponentBoundary& boundary;
      ~RetryScope() { boundary.retrying = false; }
    } retry_scope{instance->boundary};
    instance->boundary.retrying = true;
    ++instance->boundary.retry_count;
    return wenyi::app::RebuildInstanceSubtree(app, *instance, *definition);
  });
}

wy_status WY_CALL wy_app_component_get_boundary_info(wy_app* app,
                                                     wy_app_component_instance instance_id,
                                                     wy_app_boundary_info* out) {
  if (out == nullptr || out->struct_size < WY_APP_BOUNDARY_INFO_MIN_SIZE) {
    return out == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.get_boundary_info", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    wy_app_boundary_info info = {};
    info.struct_size = WY_APP_BOUNDARY_INFO_MIN_SIZE;
    info.configured = instance->boundary.configured ? 1u : 0u;
    info.fallback_active = instance->boundary.fallback_active ? 1u : 0u;
    info.retry_count = instance->boundary.retry_count;
    info.error_status = instance->boundary.error_status;
    info.error_origin = instance->boundary.error_origin;
    info.fallback_builds = instance->boundary.fallback_builds;
    *out = info;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_component_def_require_context(wy_app* app,
                                                       wy_app_component_def definition_id,
                                                       const wy_store_field_desc* context,
                                                       uint32_t context_count) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.require_context", [&]() -> wy_status {
    wenyi::app::ComponentDef* definition =
        wenyi::app::FindComponentDef(app->runtime, definition_id);
    if (definition == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    for (const auto& entry : app->runtime.component_instances) {
      if (entry.second.definition == definition_id) {
        return wenyi::app::Fail(app, WY_ERR_BUSY, "component.require_context",
                                "context requirements cannot change while an instance exists");
      }
    }
    if (context_count > wenyi::app::kMaxContextKeys || (context_count != 0 && context == nullptr)) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "component.require_context",
                              "invalid context requirement table");
    }
    const wy_status status = wenyi::app::BuildSchema(definition->context, context, context_count);
    if (status != WY_OK) {
      return wenyi::app::Fail(app, status, "component.require_context",
                              "invalid context requirement schema");
    }
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_component_set_context(wy_app* app, wy_app_component_instance instance_id,
                                               uint64_t key, const wy_value* value) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.set_context", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (value == nullptr || key == 0 || key == WY_STORE_KEY_ANY || value->kind <= WY_VALUE_NONE ||
        !wenyi::app::ValidStoredValue(*value)) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "component.set_context",
                              "invalid context value");
    }
    if (instance->building || instance->running_effects) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "component.set_context",
                              "context cannot change during build or effects");
    }
    if (wenyi::app::ContextTreeBusy(app->runtime, instance_id)) {
      return wenyi::app::Fail(
          app, WY_ERR_REENTRANT, "component.set_context",
          "context cannot change while the subtree is building or running effects");
    }
    const auto existing = instance->context.find(key);
    if (existing != instance->context.end() &&
        wy_value_equal(&existing->second.value, value) != 0) {
      return WY_OK;
    }
    const wy_status kind_status =
        wenyi::app::ValidateContextConsumersForChange(app, *instance, key, *value);
    if (kind_status != WY_OK) {
      return wenyi::app::Fail(app, kind_status, "component.set_context",
                              "context value kind does not match a consumer schema");
    }
    wenyi::app::OwnedValue next;
    const wy_status copy_status = next.Set(*value);
    if (copy_status != WY_OK) {
      return wenyi::app::Fail(app, copy_status, "component.set_context",
                              "context value copy failed");
    }
    instance->context[key] = std::move(next);
    return wenyi::app::NotifyContextConsumers(app, *instance, key);
  });
}

wy_status WY_CALL wy_app_component_get_context(wy_app* app, wy_app_component_instance instance_id,
                                               uint64_t key, wy_value* out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.get_context", [&]() -> wy_status {
    wenyi::app::ComponentInstance* instance =
        wenyi::app::FindComponentInstance(app->runtime, instance_id);
    if (instance == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (key == 0 || key == WY_STORE_KEY_ANY) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    const wenyi::app::OwnedValue* value =
        wenyi::app::ResolveContextValue(app->runtime, instance_id, key);
    if (value == nullptr) {
      return WY_ERR_NOT_FOUND;
    }
    return wenyi::app::CopyValue(value->value, out);
  });
}

wy_status WY_CALL wy_app_component_reconcile_children(wy_app* app,
                                                      wy_app_component_instance parent_id,
                                                      const wy_app_component_child_desc* children,
                                                      uint32_t child_count) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "component.reconcile_children", [&]() -> wy_status {
    wenyi::app::ComponentInstance* parent =
        wenyi::app::FindComponentInstance(app->runtime, parent_id);
    if (parent == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (parent->building || parent->running_effects) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "component.reconcile_children",
                              "children cannot change during build or effects");
    }
    if (child_count > wenyi::app::kMaxChildren || (child_count != 0 && children == nullptr)) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "component.reconcile_children",
                              "invalid child collection");
    }
    wenyi::app::SmallIdSet requested;
    std::vector<uint32_t> additions;
    std::vector<uint32_t> retained;
    additions.reserve(child_count);
    retained.reserve(child_count);
    for (uint32_t index = 0; index < child_count; ++index) {
      const wy_app_component_child_desc& entry = children[index];
      if (entry.struct_size < WY_APP_COMPONENT_CHILD_DESC_MIN_SIZE || entry.flags != 0 ||
          entry.reserved != 0 || entry.key == 0 || entry.key == WY_STORE_KEY_ANY) {
        return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "component.reconcile_children",
                                "invalid keyed child descriptor");
      }
      if (!requested.insert(entry.key)) {
        return wenyi::app::Fail(app, WY_ERR_ALREADY_EXISTS, "component.reconcile_children",
                                "duplicate child key");
      }
      wenyi::app::ComponentDef* definition =
          wenyi::app::FindComponentDef(app->runtime, entry.definition);
      if (definition == nullptr) {
        return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "component.reconcile_children",
                                "child definition is not registered");
      }
      const wy_status prop_status = wenyi::app::ValidateValuesAgainstSchema(
          definition->props, entry.props, entry.prop_count, true, true);
      if (prop_status != WY_OK) {
        return wenyi::app::Fail(app, prop_status, "component.reconcile_children",
                                "invalid child props");
      }
      bool is_existing = false;
      uint64_t existing_id = 0;
      const auto existing_children = app->runtime.component_children.find(parent_id);
      if (existing_children != app->runtime.component_children.end()) {
        const auto found = existing_children->second.find(entry.key);
        if (found != existing_children->second.end()) {
          is_existing = true;
          existing_id = found->second;
        }
      }
      if (is_existing) {
        wenyi::app::ComponentInstance* child =
            wenyi::app::FindComponentInstance(app->runtime, existing_id);
        if (child == nullptr) {
          return wenyi::app::Fail(app, WY_ERR_INVALID_STATE, "component.reconcile_children",
                                  "keyed child record is stale");
        }
        if (child->definition != entry.definition) {
          return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "component.reconcile_children",
                                  "a retained key cannot change definition");
        }
        retained.push_back(index);
      } else {
        const wy_status context_status =
            wenyi::app::CheckRequiredContext(app, *definition, parent_id);
        if (context_status != WY_OK) {
          return wenyi::app::Fail(app, context_status, "component.reconcile_children",
                                  context_status == WY_ERR_NOT_FOUND
                                      ? "required component context is not provided"
                                      : "required component context has the wrong value kind");
        }
        additions.push_back(index);
      }
    }

    std::vector<wy_app_component_instance> created;
    for (uint32_t index : additions) {
      const wy_app_component_child_desc& entry = children[index];
      wy_app_component_instance_desc desc = {};
      desc.struct_size = WY_APP_COMPONENT_INSTANCE_DESC_MIN_SIZE;
      desc.definition = entry.definition;
      desc.parent_instance = parent_id;
      desc.key = entry.key;
      desc.props = entry.props;
      desc.prop_count = entry.prop_count;
      wy_app_component_instance instance = 0;
      const wy_status create_status = wy_app_component_create(app, &desc, &instance);
      if (instance != 0) {
        created.push_back(instance);
      }
      if (create_status != WY_OK) {
        for (wy_app_component_instance added : created) {
          wenyi::app::DestroyComponentInternal(app, added);
        }
        return create_status;
      }
    }

    for (uint32_t index : retained) {
      const wy_app_component_child_desc& entry = children[index];
      const auto parent_children = app->runtime.component_children.find(parent_id);
      if (parent_children == app->runtime.component_children.end()) {
        continue;
      }
      const auto found = parent_children->second.find(entry.key);
      if (found == parent_children->second.end()) {
        continue;
      }
      wenyi::app::ComponentInstance* child =
          wenyi::app::FindComponentInstance(app->runtime, found->second);
      if (child == nullptr) {
        continue;
      }
      wenyi::app::ComponentDef* definition =
          wenyi::app::FindComponentDef(app->runtime, child->definition);
      if (definition == nullptr) {
        for (wy_app_component_instance added : created) {
          wenyi::app::DestroyComponentInternal(app, added);
        }
        return WY_ERR_INVALID_STATE;
      }
      const wy_status prop_status = wenyi::app::ValidateValuesAgainstSchema(
          definition->props, entry.props, entry.prop_count, true, false);
      if (prop_status != WY_OK) {
        for (wy_app_component_instance added : created) {
          wenyi::app::DestroyComponentInternal(app, added);
        }
        return wenyi::app::Fail(app, prop_status, "component.reconcile_children",
                                "invalid retained child props update");
      }
      // Read-only props may be restated with their existing value, but cannot
      // change after the collection child was created.
      for (uint32_t prop_index = 0; prop_index < entry.prop_count; ++prop_index) {
        const wy_app_value& prop = entry.props[prop_index];
        const wenyi::app::Field* field = definition->props.FindField(prop.key);
        if (field == nullptr || (field->flags & WY_STORE_FIELD_READ_ONLY) == 0) {
          continue;
        }
        const auto current = child->props.find(prop.key);
        if (current == child->props.end() ||
            wy_value_equal(&current->second.value, &prop.value) == 0) {
          for (wy_app_component_instance added : created) {
            wenyi::app::DestroyComponentInternal(app, added);
          }
          return wenyi::app::Fail(app, WY_ERR_READ_ONLY, "component.reconcile_children",
                                  "retained child read-only prop cannot change");
        }
      }
      const wy_status store_status =
          wenyi::app::StoreSchemaValues(child->props, entry.props, entry.prop_count);
      if (store_status != WY_OK) {
        for (wy_app_component_instance added : created) {
          wenyi::app::DestroyComponentInternal(app, added);
        }
        return wenyi::app::Fail(app, store_status, "component.reconcile_children",
                                "retained child props copy failed");
      }
      if (definition->update_policy == WY_APP_COMPONENT_UPDATE_REBUILD) {
        const wy_status rebuild_status =
            wenyi::app::RebuildInstanceSubtree(app, *child, *definition);
        if (rebuild_status != WY_OK) {
          for (wy_app_component_instance added : created) {
            wenyi::app::DestroyComponentInternal(app, added);
          }
          return rebuild_status;
        }
      }
    }

    const std::vector<uint64_t> order = parent->child_order;
    for (uint64_t child_id : order) {
      wenyi::app::ComponentInstance* child =
          wenyi::app::FindComponentInstance(app->runtime, child_id);
      if (child == nullptr || child->key == 0 || requested.contains(child->key)) {
        continue;
      }
      const wy_status destroy_status = wenyi::app::DestroyComponentInternal(app, child_id);
      if (destroy_status != WY_OK) {
        return destroy_status;
      }
    }
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_route_register(wy_app* app, const wy_app_route_desc* desc,
                                        wy_app_route* out_route) {
  if (out_route == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_route = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "route.register", [&]() -> wy_status {
    if (desc == nullptr || desc->struct_size < WY_APP_ROUTE_DESC_MIN_SIZE) {
      return wenyi::app::Fail(
          app, desc == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL,
          "route.register", "route descriptor is missing or too small");
    }
    if (desc->id == 0 || desc->flags != 0 || desc->reserved != 0 || desc->ops == nullptr ||
        desc->ops->struct_size < WY_APP_PAGE_OPS_MIN_SIZE || desc->ops->flags != 0 ||
        desc->ops->build == nullptr || !wenyi::app::ValidName(desc->path) || desc->path.len == 0 ||
        desc->path.data == nullptr || !wenyi::app::ValidName(desc->name) ||
        desc->param_count > wenyi::app::kMaxFields ||
        (desc->param_count != 0 && desc->params == nullptr) ||
        desc->cache_policy > WY_APP_PAGE_CACHE_RETAIN || desc->presentation > WY_APP_ROUTE_MODAL) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "route.register",
                              "invalid route descriptor");
    }
    if (app->runtime.routes.find(desc->id) != app->runtime.routes.end() ||
        app->runtime.destroyed_routes.find(desc->id) != app->runtime.destroyed_routes.end()) {
      return wenyi::app::Fail(app, WY_ERR_ALREADY_EXISTS, "route.register",
                              "route ID is already used");
    }
    wenyi::app::RouteDef route;
    route.id = desc->id;
    route.path.assign(desc->path.data, desc->path.len);
    route.name = wenyi::app::CopyName(desc->name);
    route.ops = *desc->ops;
    route.cache_policy = desc->cache_policy;
    route.presentation = desc->presentation;
    const wy_status schema_status =
        wenyi::app::BuildSchema(route.params, desc->params, desc->param_count);
    if (schema_status != WY_OK) {
      return wenyi::app::Fail(app, schema_status, "route.register",
                              "invalid route parameter schema");
    }
    const std::vector<std::string> pattern = wenyi::app::SplitPath(route.path);
    std::unordered_set<std::string> path_names;
    for (const std::string& segment : pattern) {
      if (segment.empty()) {
        return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "route.register",
                                "empty route path segment");
      }
      if (segment[0] != ':') {
        continue;
      }
      const std::string name = segment.substr(1);
      if (name.empty() || !path_names.insert(name).second ||
          wenyi::app::FindFieldByName(route.params, name) == nullptr) {
        return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "route.register",
                                "route path parameter has no schema field");
      }
    }
    for (const auto& entry : app->runtime.routes) {
      if (entry.second.path == route.path) {
        return wenyi::app::Fail(app, WY_ERR_ALREADY_EXISTS, "route.register",
                                "route path is already registered");
      }
    }
    app->runtime.routes.emplace(route.id, std::move(route));
    app->runtime.route_order.push_back(desc->id);
    *out_route = desc->id;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_route_unregister(wy_app* app, wy_app_route route_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "route.unregister", [&]() -> wy_status {
    const auto found = app->runtime.routes.find(route_id);
    if (found == app->runtime.routes.end()) {
      return WY_ERR_INVALID_HANDLE;
    }
    for (const auto& entry : app->runtime.pages) {
      if (entry.second.route == route_id) {
        return wenyi::app::Fail(app, WY_ERR_BUSY, "route.unregister",
                                "route is still used by a page");
      }
    }
    app->runtime.routes.erase(found);
    app->runtime.route_order.erase(
        std::remove(app->runtime.route_order.begin(), app->runtime.route_order.end(), route_id),
        app->runtime.route_order.end());
    app->runtime.destroyed_routes.insert(route_id);
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_router_navigate(wy_app* app, wy_app_route route_id,
                                         const wy_app_value* params, uint32_t param_count) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "router.navigate", [&]() -> wy_status {
    wenyi::app::RouteDef* route = wenyi::app::FindRoute(app->runtime, route_id);
    if (route == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    return wenyi::app::NavigateInternal(app, app->runtime.app_navigation, 0, *route, params,
                                        param_count, false, false);
  });
}

wy_status WY_CALL wy_app_router_replace(wy_app* app, wy_app_route route_id,
                                        const wy_app_value* params, uint32_t param_count) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "router.replace", [&]() -> wy_status {
    wenyi::app::RouteDef* route = wenyi::app::FindRoute(app->runtime, route_id);
    if (route == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    return wenyi::app::NavigateInternal(app, app->runtime.app_navigation, 0, *route, params,
                                        param_count, true, false);
  });
}

wy_status WY_CALL wy_app_router_push_modal(wy_app* app, wy_app_route route_id,
                                           const wy_app_value* params, uint32_t param_count) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "router.push_modal", [&]() -> wy_status {
    wenyi::app::RouteDef* route = wenyi::app::FindRoute(app->runtime, route_id);
    if (route == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    return wenyi::app::NavigateInternal(app, app->runtime.app_navigation, 0, *route, params,
                                        param_count, false, true);
  });
}

wy_status WY_CALL wy_app_router_navigate_path(wy_app* app, wy_str path, const wy_app_value* params,
                                              uint32_t param_count) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "router.navigate_path", [&]() -> wy_status {
    return wenyi::app::NavigatePathInternal(app, app->runtime.app_navigation, 0, path, params,
                                            param_count);
  });
}

wy_status WY_CALL wy_app_router_back(wy_app* app) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "router.back", [&]() -> wy_status {
    return wenyi::app::StepBack(app, app->runtime.app_navigation, false);
  });
}

wy_status WY_CALL wy_app_router_forward(wy_app* app) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "router.forward", [&]() -> wy_status {
    return wenyi::app::StepForward(app, app->runtime.app_navigation);
  });
}

wy_status WY_CALL wy_app_router_pop_modal(wy_app* app) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "router.pop_modal", [&]() -> wy_status {
    return wenyi::app::StepBack(app, app->runtime.app_navigation, true);
  });
}

wy_status WY_CALL wy_app_router_current(wy_app* app, wy_app_page* out_page,
                                        wy_app_route* out_route) {
  if (out_page == nullptr && out_route == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (out_page != nullptr) {
    *out_page = 0;
  }
  if (out_route != nullptr) {
    *out_route = 0;
  }
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "router.current", [&]() -> wy_status {
    wenyi::app::NavigationStack& navigation = app->runtime.app_navigation;
    if (navigation.pages.empty() || navigation.index >= navigation.pages.size()) {
      return WY_ERR_NOT_FOUND;
    }
    wenyi::app::Page* page = wenyi::app::FindPage(app->runtime, navigation.pages[navigation.index]);
    if (page == nullptr) {
      return WY_ERR_INVALID_STATE;
    }
    if (out_page != nullptr) {
      *out_page = page->id;
    }
    if (out_route != nullptr) {
      *out_route = page->route;
    }
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_router_stack_size(wy_app* app, uint32_t* out_size) {
  if (out_size == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_size = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "router.stack_size", [&]() -> wy_status {
    *out_size = static_cast<uint32_t>(app->runtime.app_navigation.pages.size());
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_router_stack_at(wy_app* app, uint32_t index, wy_app_page* out_page,
                                         wy_app_route* out_route) {
  if (out_page == nullptr && out_route == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (out_page != nullptr) {
    *out_page = 0;
  }
  if (out_route != nullptr) {
    *out_route = 0;
  }
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "router.stack_at", [&]() -> wy_status {
    wenyi::app::NavigationStack& navigation = app->runtime.app_navigation;
    if (index >= navigation.pages.size()) {
      return WY_ERR_NOT_FOUND;
    }
    wenyi::app::Page* page = wenyi::app::FindPage(app->runtime, navigation.pages[index]);
    if (page == nullptr) {
      return WY_ERR_INVALID_STATE;
    }
    if (out_page != nullptr) {
      *out_page = page->id;
    }
    if (out_route != nullptr) {
      *out_route = page->route;
    }
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_router_restore(wy_app* app, const wy_app_route_entry* entries,
                                        uint32_t count, uint32_t active_index) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "router.restore", [&]() -> wy_status {
    return wenyi::app::RestoreNavigation(app, app->runtime.app_navigation, 0, entries, count,
                                         active_index);
  });
}

wy_status WY_CALL wy_app_window_router_restore(wy_app* app, wy_app_window window_id,
                                               const wy_app_route_entry* entries, uint32_t count,
                                               uint32_t active_index) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window_router.restore", [&]() -> wy_status {
    wenyi::app::NavigationStack* navigation = nullptr;
    const wy_status resolve_status =
        wenyi::app::ResolveNavigation(app, window_id, "window_router.restore", &navigation);
    if (resolve_status != WY_OK) {
      return resolve_status;
    }
    return wenyi::app::RestoreNavigation(app, *navigation, window_id, entries, count, active_index);
  });
}

wy_status WY_CALL wy_app_window_router_navigate(wy_app* app, wy_app_window window_id,
                                                wy_app_route route_id, const wy_app_value* params,
                                                uint32_t param_count) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window_router.navigate", [&]() -> wy_status {
    wenyi::app::NavigationStack* navigation = nullptr;
    const wy_status resolve_status =
        wenyi::app::ResolveNavigation(app, window_id, "window_router.navigate", &navigation);
    if (resolve_status != WY_OK) {
      return resolve_status;
    }
    wenyi::app::RouteDef* route = wenyi::app::FindRoute(app->runtime, route_id);
    if (route == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    return wenyi::app::NavigateInternal(app, *navigation, window_id, *route, params, param_count,
                                        false, false);
  });
}

wy_status WY_CALL wy_app_window_router_navigate_path(wy_app* app, wy_app_window window_id,
                                                     wy_str path, const wy_app_value* params,
                                                     uint32_t param_count) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window_router.navigate_path", [&]() -> wy_status {
    wenyi::app::NavigationStack* navigation = nullptr;
    const wy_status resolve_status =
        wenyi::app::ResolveNavigation(app, window_id, "window_router.navigate_path", &navigation);
    if (resolve_status != WY_OK) {
      return resolve_status;
    }
    return wenyi::app::NavigatePathInternal(app, *navigation, window_id, path, params, param_count);
  });
}

wy_status WY_CALL wy_app_window_router_replace(wy_app* app, wy_app_window window_id,
                                               wy_app_route route_id, const wy_app_value* params,
                                               uint32_t param_count) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window_router.replace", [&]() -> wy_status {
    wenyi::app::NavigationStack* navigation = nullptr;
    const wy_status resolve_status =
        wenyi::app::ResolveNavigation(app, window_id, "window_router.replace", &navigation);
    if (resolve_status != WY_OK) {
      return resolve_status;
    }
    wenyi::app::RouteDef* route = wenyi::app::FindRoute(app->runtime, route_id);
    if (route == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    return wenyi::app::NavigateInternal(app, *navigation, window_id, *route, params, param_count,
                                        true, false);
  });
}

wy_status WY_CALL wy_app_window_router_push_modal(wy_app* app, wy_app_window window_id,
                                                  wy_app_route route_id, const wy_app_value* params,
                                                  uint32_t param_count) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window_router.push_modal", [&]() -> wy_status {
    wenyi::app::NavigationStack* navigation = nullptr;
    const wy_status resolve_status =
        wenyi::app::ResolveNavigation(app, window_id, "window_router.push_modal", &navigation);
    if (resolve_status != WY_OK) {
      return resolve_status;
    }
    wenyi::app::RouteDef* route = wenyi::app::FindRoute(app->runtime, route_id);
    if (route == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    return wenyi::app::NavigateInternal(app, *navigation, window_id, *route, params, param_count,
                                        false, true);
  });
}

wy_status WY_CALL wy_app_window_router_pop_modal(wy_app* app, wy_app_window window_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window_router.pop_modal", [&]() -> wy_status {
    wenyi::app::NavigationStack* navigation = nullptr;
    const wy_status resolve_status =
        wenyi::app::ResolveNavigation(app, window_id, "window_router.pop_modal", &navigation);
    if (resolve_status != WY_OK) {
      return resolve_status;
    }
    return wenyi::app::StepBack(app, *navigation, true);
  });
}

wy_status WY_CALL wy_app_window_router_back(wy_app* app, wy_app_window window_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window_router.back", [&]() -> wy_status {
    wenyi::app::NavigationStack* navigation = nullptr;
    const wy_status resolve_status =
        wenyi::app::ResolveNavigation(app, window_id, "window_router.back", &navigation);
    if (resolve_status != WY_OK) {
      return resolve_status;
    }
    return wenyi::app::StepBack(app, *navigation, false);
  });
}

wy_status WY_CALL wy_app_window_router_forward(wy_app* app, wy_app_window window_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window_router.forward", [&]() -> wy_status {
    wenyi::app::NavigationStack* navigation = nullptr;
    const wy_status resolve_status =
        wenyi::app::ResolveNavigation(app, window_id, "window_router.forward", &navigation);
    if (resolve_status != WY_OK) {
      return resolve_status;
    }
    return wenyi::app::StepForward(app, *navigation);
  });
}

wy_status WY_CALL wy_app_window_router_current(wy_app* app, wy_app_window window_id,
                                               wy_app_page* out_page, wy_app_route* out_route) {
  if (out_page == nullptr && out_route == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (out_page != nullptr) {
    *out_page = 0;
  }
  if (out_route != nullptr) {
    *out_route = 0;
  }
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window_router.current", [&]() -> wy_status {
    wenyi::app::NavigationStack* navigation = nullptr;
    const wy_status resolve_status =
        wenyi::app::ResolveNavigation(app, window_id, "window_router.current", &navigation);
    if (resolve_status != WY_OK) {
      return resolve_status;
    }
    if (navigation->pages.empty() || navigation->index >= navigation->pages.size()) {
      return WY_ERR_NOT_FOUND;
    }
    wenyi::app::Page* page =
        wenyi::app::FindPage(app->runtime, navigation->pages[navigation->index]);
    if (page == nullptr) {
      return WY_ERR_INVALID_STATE;
    }
    if (out_page != nullptr) {
      *out_page = page->id;
    }
    if (out_route != nullptr) {
      *out_route = page->route;
    }
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_window_router_stack_size(wy_app* app, wy_app_window window_id,
                                                  uint32_t* out_size) {
  if (out_size == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_size = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window_router.stack_size", [&]() -> wy_status {
    wenyi::app::NavigationStack* navigation = nullptr;
    const wy_status resolve_status =
        wenyi::app::ResolveNavigation(app, window_id, "window_router.stack_size", &navigation);
    if (resolve_status != WY_OK) {
      return resolve_status;
    }
    *out_size = static_cast<uint32_t>(navigation->pages.size());
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_window_router_stack_at(wy_app* app, wy_app_window window_id,
                                                uint32_t index, wy_app_page* out_page,
                                                wy_app_route* out_route) {
  if (out_page == nullptr && out_route == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (out_page != nullptr) {
    *out_page = 0;
  }
  if (out_route != nullptr) {
    *out_route = 0;
  }
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "window_router.stack_at", [&]() -> wy_status {
    wenyi::app::NavigationStack* navigation = nullptr;
    const wy_status resolve_status =
        wenyi::app::ResolveNavigation(app, window_id, "window_router.stack_at", &navigation);
    if (resolve_status != WY_OK) {
      return resolve_status;
    }
    if (index >= navigation->pages.size()) {
      return WY_ERR_NOT_FOUND;
    }
    wenyi::app::Page* page = wenyi::app::FindPage(app->runtime, navigation->pages[index]);
    if (page == nullptr) {
      return WY_ERR_INVALID_STATE;
    }
    if (out_page != nullptr) {
      *out_page = page->id;
    }
    if (out_route != nullptr) {
      *out_route = page->route;
    }
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_page_get_root(wy_app* app, wy_app_page page_id, wy_component* out_root) {
  if (out_root == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_root = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "page.get_root", [&]() -> wy_status {
    wenyi::app::Page* page = wenyi::app::FindPage(app->runtime, page_id);
    if (page == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    *out_root = page->root;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_page_get_route(wy_app* app, wy_app_page page_id, wy_app_route* out_route) {
  if (out_route == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_route = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "page.get_route", [&]() -> wy_status {
    wenyi::app::Page* page = wenyi::app::FindPage(app->runtime, page_id);
    if (page == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    *out_route = page->route;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_page_get_param(wy_app* app, wy_app_page page_id, uint64_t key,
                                        wy_value* out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "page.get_param", [&]() -> wy_status {
    wenyi::app::Page* page = wenyi::app::FindPage(app->runtime, page_id);
    if (page == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    const auto found = page->params.find(key);
    if (found == page->params.end()) {
      return WY_ERR_NOT_FOUND;
    }
    return wenyi::app::CopyValue(found->second.value, out);
  });
}

wy_status WY_CALL wy_app_page_get_window(wy_app* app, wy_app_page page_id,
                                         wy_app_window* out_window) {
  if (out_window == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_window = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "page.get_window", [&]() -> wy_status {
    wenyi::app::Page* page = wenyi::app::FindPage(app->runtime, page_id);
    if (page == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    *out_window = page->window;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_route_set_loader(wy_app* app, wy_app_route route_id,
                                          const wy_app_page_loader_desc* desc) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "route.set_loader", [&]() -> wy_status {
    if (desc == nullptr || desc->struct_size < WY_APP_PAGE_LOADER_DESC_MIN_SIZE) {
      return wenyi::app::Fail(
          app, desc == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL,
          "route.set_loader", "page loader descriptor is missing or too small");
    }
    if (desc->flags != 0 || desc->reserved != 0 || desc->start == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "route.set_loader",
                              "invalid page loader descriptor");
    }
    wenyi::app::RouteDef* route = wenyi::app::FindRoute(app->runtime, route_id);
    if (route == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    for (const auto& entry : app->runtime.pages) {
      if (entry.second.route == route_id) {
        return wenyi::app::Fail(app, WY_ERR_BUSY, "route.set_loader", "route has live pages");
      }
    }
    route->loader.configured = true;
    route->loader.start = desc->start;
    route->loader.cancel = desc->cancel;
    route->loader.complete = desc->complete;
    route->loader.user = desc->user;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_page_load_complete(wy_app* app, wy_app_page_load load, wy_status status,
                                            const wy_value* value) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "page.load_complete", [&]() -> wy_status {
    if (load == 0) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    const wy_status payload_status = wenyi::app::ValidateMessagePayload(value);
    if (payload_status != WY_OK) {
      return wenyi::app::Fail(app, payload_status, "page.load_complete",
                              "load value kind is not transportable");
    }
    auto token = app->runtime.page_loads.find(load);
    if (token == app->runtime.page_loads.end()) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "page.load_complete",
                              "load handle is stale or canceled");
    }
    const uint64_t page_id = token->second;
    wenyi::app::Page* page = wenyi::app::FindPage(app->runtime, page_id);
    if (page == nullptr || !page->active || page->load.current_load != load) {
      app->runtime.page_loads.erase(token);
      return wenyi::app::Fail(app, WY_ERR_INVALID_HANDLE, "page.load_complete",
                              "load handle is not active");
    }
    wenyi::app::OwnedValue copy;
    if (status == WY_OK && value != nullptr) {
      const wy_status copy_status = copy.Set(*value);
      if (copy_status != WY_OK) {
        return wenyi::app::Fail(app, copy_status, "page.load_complete", "load value copy failed");
      }
    }
    app->runtime.page_loads.erase(token);
    page->load.current_load = 0;
    if (status == WY_OK) {
      page->load.state = WY_APP_PAGE_LOAD_READY;
    } else if (status == WY_ERR_CANCELED) {
      page->load.state = WY_APP_PAGE_LOAD_CANCELED;
    } else {
      page->load.state = WY_APP_PAGE_LOAD_ERROR;
    }
    page->load.status = status;
    page->load.has_value = status == WY_OK && value != nullptr;
    page->load.value = std::move(copy);
    wenyi::app::RouteDef* route = wenyi::app::FindRoute(app->runtime, page->route);
    if (route != nullptr && route->loader.configured && route->loader.complete != nullptr) {
      wy_app_page_context context = {};
      wenyi::app::FillPageContext(app, *page, &context);
      const wy_value* payload =
          (status == WY_OK && page->load.has_value) ? &page->load.value.value : nullptr;
      try {
        route->loader.complete(route->loader.user, &context, load, status, payload);
      } catch (...) {
      }
    }
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_page_load_retry(wy_app* app, wy_app_page page_id,
                                         wy_app_page_load* out_load) {
  if (out_load == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_load = 0;
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "page.load_retry", [&]() -> wy_status {
    wenyi::app::Page* page = wenyi::app::FindPage(app->runtime, page_id);
    if (page == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    wenyi::app::RouteDef* route = wenyi::app::FindRoute(app->runtime, page->route);
    if (route == nullptr || !route->loader.configured || route->loader.start == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_NOT_FOUND, "page.load_retry", "route has no page loader");
    }
    if (!page->active) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_STATE, "page.load_retry", "page is not active");
    }
    if (page->load.current_load != 0) {
      wenyi::app::CancelPageLoad(app, *page);
      page = wenyi::app::FindPage(app->runtime, page_id);
      if (page == nullptr) {
        return WY_ERR_INVALID_HANDLE;
      }
    }
    wy_app_page_load load = 0;
    const wy_status status = wenyi::app::StartPageLoad(app, *page, &load);
    if (status == WY_OK) {
      *out_load = load;
    }
    return status;
  });
}

wy_status WY_CALL wy_app_page_get_load_state(wy_app* app, wy_app_page page_id,
                                             wy_app_page_load_info* out) {
  if (out == nullptr || out->struct_size < WY_APP_PAGE_LOAD_INFO_MIN_SIZE) {
    return out == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "page.get_load_state", [&]() -> wy_status {
    wenyi::app::Page* page = wenyi::app::FindPage(app->runtime, page_id);
    if (page == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    wy_app_page_load_info info = {};
    info.struct_size = WY_APP_PAGE_LOAD_INFO_MIN_SIZE;
    info.state = page->load.state;
    info.load = page->load.current_load;
    info.attempts = page->load.attempts;
    info.status = page->load.status;
    if (page->load.has_value) {
      const wy_status copy_status = wenyi::app::CopyValue(page->load.value.value, &info.value);
      if (copy_status != WY_OK) {
        return wenyi::app::Fail(app, copy_status, "page.get_load_state", "load value copy failed");
      }
    }
    *out = info;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_route_set_error_boundary(wy_app* app, wy_app_route route_id,
                                                  const wy_app_page_error_boundary_desc* desc) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "route.set_error_boundary", [&]() -> wy_status {
    if (desc == nullptr || desc->struct_size < WY_APP_PAGE_ERROR_BOUNDARY_DESC_MIN_SIZE) {
      return wenyi::app::Fail(
          app, desc == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL,
          "route.set_error_boundary", "page error boundary descriptor is missing or too small");
    }
    if (desc->flags != 0 || desc->reserved != 0 || desc->fallback == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_ARGUMENT, "route.set_error_boundary",
                              "invalid page error boundary descriptor");
    }
    wenyi::app::RouteDef* route = wenyi::app::FindRoute(app->runtime, route_id);
    if (route == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    route->error_boundary.fallback = desc->fallback;
    route->error_boundary.user = desc->user;
    route->error_boundary.max_retries = desc->max_retries;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_page_retry(wy_app* app, wy_app_page page_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "page.retry", [&]() -> wy_status {
    wenyi::app::Page* page = wenyi::app::FindPage(app->runtime, page_id);
    if (page == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    wenyi::app::RouteDef* route = wenyi::app::FindRoute(app->runtime, page->route);
    if (route == nullptr || route->error_boundary.fallback == nullptr) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_STATE, "page.retry",
                              "route has no error boundary");
    }
    if (!page->active) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_STATE, "page.retry", "page is not active");
    }
    if (page->boundary.retrying || page->boundary.building_fallback) {
      return wenyi::app::Fail(app, WY_ERR_REENTRANT, "page.retry",
                              "retry cannot re-enter build/fallback/retry");
    }
    if (route->error_boundary.max_retries != 0 &&
        page->boundary.retry_count >= route->error_boundary.max_retries) {
      return wenyi::app::Fail(app, WY_ERR_LIMIT, "page.retry", "page retry limit reached");
    }
    struct RetryScope {
      wenyi::app::PageRuntimeBoundary& boundary;
      ~RetryScope() { boundary.retrying = false; }
    } retry_scope{page->boundary};
    page->boundary.retrying = true;
    ++page->boundary.retry_count;
    if (page->root != 0 && page->scene_context != nullptr &&
        wy_component_is_valid(page->scene_context, page->root) != 0) {
      wy_component_destroy(page->scene_context, page->root);
    }
    page->root = 0;
    const wy_status build_status = wenyi::app::BuildPageRoot(app, *page);
    if (build_status != WY_OK) {
      return build_status;
    }
    if (page->active) {
      const wy_status visible_status = wenyi::app::SetPageRootVisible(app, *page, true);
      if (visible_status != WY_OK) {
        return visible_status;
      }
    }
    if (page->view.captured) {
      (void)wenyi::app::RestorePageViewState(app, *page);
    }
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_page_get_boundary_info(wy_app* app, wy_app_page page_id,
                                                wy_app_boundary_info* out) {
  if (out == nullptr || out->struct_size < WY_APP_BOUNDARY_INFO_MIN_SIZE) {
    return out == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "page.get_boundary_info", [&]() -> wy_status {
    wenyi::app::Page* page = wenyi::app::FindPage(app->runtime, page_id);
    if (page == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    wenyi::app::RouteDef* route = wenyi::app::FindRoute(app->runtime, page->route);
    wy_app_boundary_info info = {};
    info.struct_size = WY_APP_BOUNDARY_INFO_MIN_SIZE;
    info.configured = (route != nullptr && route->error_boundary.fallback != nullptr) ? 1u : 0u;
    info.fallback_active = page->boundary.fallback_active ? 1u : 0u;
    info.retry_count = page->boundary.retry_count;
    info.error_status = page->boundary.error_status;
    info.error_origin = page->boundary.error_status == WY_OK ? 0u : page->id;
    info.fallback_builds = page->boundary.fallback_builds;
    *out = info;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_page_capture_view_state(wy_app* app, wy_app_page page_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "page.capture_view_state", [&]() -> wy_status {
    wenyi::app::Page* page = wenyi::app::FindPage(app->runtime, page_id);
    if (page == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (page->root == 0 || page->scene_context == nullptr ||
        wy_component_is_valid(page->scene_context, page->root) == 0) {
      return wenyi::app::Fail(app, WY_ERR_INVALID_STATE, "page.capture_view_state",
                              "page has no live root to capture");
    }
    wenyi::app::CapturePageViewState(app, *page);
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_page_restore_view_state(wy_app* app, wy_app_page page_id) {
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "page.restore_view_state", [&]() -> wy_status {
    wenyi::app::Page* page = wenyi::app::FindPage(app->runtime, page_id);
    if (page == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    return wenyi::app::RestorePageViewState(app, *page);
  });
}

wy_status WY_CALL wy_app_page_get_view_state(wy_app* app, wy_app_page page_id,
                                             wy_app_page_view_state* out) {
  if (out == nullptr || out->struct_size < WY_APP_PAGE_VIEW_STATE_MIN_SIZE) {
    return out == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "page.get_view_state", [&]() -> wy_status {
    wenyi::app::Page* page = wenyi::app::FindPage(app->runtime, page_id);
    if (page == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    wy_app_page_view_state info = {};
    info.struct_size = WY_APP_PAGE_VIEW_STATE_MIN_SIZE;
    info.captured = page->view.captured ? 1u : 0u;
    info.has_focus = page->view.has_focus ? 1u : 0u;
    info.scroll_count = static_cast<uint32_t>(page->view.scroll.size());
    info.focus_component = page->view.focus_component;
    info.focus_key = page->view.focus_key;
    *out = info;
    return WY_OK;
  });
}

wy_status WY_CALL wy_app_page_get_scroll_state(wy_app* app, wy_app_page page_id, uint32_t index,
                                               wy_app_page_scroll_state* out) {
  if (out == nullptr || out->struct_size < WY_APP_PAGE_SCROLL_STATE_MIN_SIZE) {
    return out == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  if (!wenyi::app::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::app::Guard(app, "page.get_scroll_state", [&]() -> wy_status {
    wenyi::app::Page* page = wenyi::app::FindPage(app->runtime, page_id);
    if (page == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (index >= page->view.scroll.size()) {
      return WY_ERR_NOT_FOUND;
    }
    const wenyi::app::PageScrollEntry& entry = page->view.scroll[index];
    wy_app_page_scroll_state info = {};
    info.struct_size = WY_APP_PAGE_SCROLL_STATE_MIN_SIZE;
    info.resolved = entry.resolved ? 1u : 0u;
    info.component = entry.component;
    info.offset = entry.offset;
    info.max_offset = entry.max_offset;
    info.key = entry.key;
    info.name = wy_str{static_cast<uint32_t>(entry.name.size()), WY_STR_BORROWED,
                       entry.name.empty() ? nullptr : entry.name.data()};
    *out = info;
    return WY_OK;
  });
}

}  // extern "C"
