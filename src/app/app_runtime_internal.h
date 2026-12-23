// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Private application-runtime state shared by the C ABI implementation and the
// diagnostics data plane. This header is not installed and is not part of any
// public ABI. The diagnostics code reads this state; it must never keep a
// pointer past the snapshot call or create a second shadow copy.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_components.h"

namespace wenyi::app {

/* Opaque app/store magics used by the C ABI guard. */
constexpr uint64_t kAppMagic = UINT64_C(0x57454e5949415050);
constexpr uint64_t kStoreMagic = UINT64_C(0x57454e5953544f52);

inline bool ValidOpaqueValuePayload(const wy_value& value) noexcept {
  return value.handle != 0 && value.u64 <= WY_VALUE_OPAQUE_MAX_BYTES &&
         (value.u64 == 0 || value.ptr != nullptr);
}

inline bool ValidStoredValue(const wy_value& value) noexcept {
  return value.struct_size >= WY_VALUE_MIN_SIZE && value.kind <= WY_VALUE_OPAQUE &&
         (value.kind != WY_VALUE_OPAQUE || ValidOpaqueValuePayload(value)) &&
         (value.kind != WY_VALUE_STR || value.str.data != nullptr || value.str.len == 0);
}

struct OwnedValue {
  wy_value value = wy_value_zero();

  OwnedValue() = default;
  OwnedValue(const OwnedValue&) = delete;
  OwnedValue& operator=(const OwnedValue&) = delete;

  OwnedValue(OwnedValue&& other) noexcept : value(other.value) { other.value = wy_value_zero(); }

  OwnedValue& operator=(OwnedValue&& other) noexcept {
    if (this != &other) {
      ReleaseOwned();
      value = other.value;
      other.value = wy_value_zero();
    }
    return *this;
  }

  ~OwnedValue() { ReleaseOwned(); }

  void Reset() noexcept {
    ReleaseOwned();
    value = wy_value_zero();
  }

  wy_status Set(const wy_value& source) {
    if (!ValidStoredValue(source)) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    if (source.kind == WY_VALUE_STR || source.kind == WY_VALUE_OPAQUE) {
      wy_value copy = wy_value_zero();
      const wy_status status = wy_value_copy(&copy, &source);
      if (status != WY_OK) {
        return status;
      }
      ReleaseOwned();
      value = copy;
      return WY_OK;
    }
    ReleaseOwned();
    value = source;
    value.struct_size = WY_VALUE_MIN_SIZE;
    value.flags &= ~(WY_VALUE_FLAG_BORROWED | WY_VALUE_FLAG_OWNED);
    return WY_OK;
  }

  wy_status CloneFrom(const OwnedValue& source) { return Set(source.value); }

 private:
  bool IsOwnedValue() const noexcept {
    if ((value.flags & WY_VALUE_FLAG_OWNED) == 0) {
      return false;
    }
    if (value.kind == WY_VALUE_STR) {
      return (value.str.flags & WY_STR_OWNED) != 0;
    }
    return value.kind == WY_VALUE_OPAQUE;
  }

  void ReleaseOwned() noexcept {
    if (IsOwnedValue()) {
      (void)wy_value_release(&value);
    }
    value = wy_value_zero();
  }
};

struct Field {
  uint64_t key = 0;
  uint32_t kind = WY_VALUE_UNKNOWN;
  uint32_t flags = 0;
  std::string name;
};

// Most stores have one to a few fields/values per slice. A short linear scan
// avoids hashing and bucket indirection on the store-set hot path while larger
// maps keep their hash lookup.
template <typename Map, typename Key>
auto FindKeySmall(Map& map, const Key& key) -> decltype(map.find(key)) {
  if (map.size() <= 4) {
    for (auto it = map.begin(); it != map.end(); ++it) {
      if (it->first == key) {
        return it;
      }
    }
    return map.end();
  }
  return map.find(key);
}

template <typename Map, typename Key>
auto FindKeySmall(const Map& map, const Key& key) -> decltype(map.find(key)) {
  if (map.size() <= 4) {
    for (auto it = map.begin(); it != map.end(); ++it) {
      if (it->first == key) {
        return it;
      }
    }
    return map.end();
  }
  return map.find(key);
}

struct Slice {
  uint64_t id = 0;
  uint32_t scope = WY_STORE_SCOPE_APP;
  uint32_t flags = 0;
  uint64_t owner = 0;
  std::string name;
  std::unordered_map<uint64_t, Field> fields;
  std::unordered_map<uint64_t, OwnedValue> values;
  /* Durable mutation counter. Incremented once per commit that changes this
   * slice; it is not a transaction id and does not change on reads. */
  uint64_t version = 0;

  const Field* FindField(uint64_t key) const {
    const auto found = FindKeySmall(fields, key);
    return found == fields.end() ? nullptr : &found->second;
  }

  const OwnedValue* FindValue(uint64_t key) const {
    const auto found = FindKeySmall(values, key);
    return found == values.end() ? nullptr : &found->second;
  }
};

struct ChangeKey {
  uint64_t slice = 0;
  uint64_t key = 0;

  bool operator==(const ChangeKey& other) const { return slice == other.slice && key == other.key; }
};

struct ChangeKeyHash {
  size_t operator()(const ChangeKey& key) const noexcept {
    const uint64_t mixed =
        key.slice * UINT64_C(0x9E3779B97F4A7C15) ^
        (key.key + UINT64_C(0x9E3779B97F4A7C15) + (key.slice << 6) + (key.slice >> 2));
    return static_cast<size_t>(mixed);
  }
};

struct Change {
  uint64_t slice = 0;
  uint64_t key = 0;
  OwnedValue old_value;
  bool had_old = false;
  OwnedValue new_value;
  bool has_new = false;
};

struct Dependency {
  uint64_t slice = 0;
  uint64_t key = 0;
};

struct Selector {
  uint64_t id = 0;
  std::string name;
  std::vector<Dependency> dependencies;
  wy_selector_compute_fn compute = nullptr;
  void* user = nullptr;
  bool dirty = true;
  bool valid = true;
  bool has_value = false;
  OwnedValue value;
  /* Diagnostic counters. They describe work already performed and are never
   * advanced by a snapshot query. */
  uint64_t evaluations = 0;
  uint64_t last_evaluation_sequence = 0;
};

struct Subscription {
  uint64_t id = 0;
  uint64_t slice = 0;
  uint64_t key = 0;
  wy_store_change_fn callback = nullptr;
  void* user = nullptr;
};

struct SelectorSubscription {
  uint64_t id = 0;
  uint64_t selector = 0;
  wy_selector_change_fn callback = nullptr;
  void* user = nullptr;
};

struct Task {
  uint64_t id = 0;
  uint64_t owner_window = 0;
  uint64_t owner_page = 0;
  wy_app_task_fn callback = nullptr;
  void* user = nullptr;
  bool canceled = false;
  bool running = false;
  bool timed = false;
  uint64_t sequence = 0;
  uint64_t deadline_ns = 0;
  uint64_t posted_at_ns = 0;
};

struct Binding {
  uint64_t id = 0;
  wy_binding_source source = WY_BINDING_SOURCE_SLICE;
  uint64_t slice = 0;
  uint64_t key = 0;
  uint64_t selector = 0;
  wy_context* context = nullptr;
  wy_component component = 0;
  uint32_t property = 0;
  uint32_t flags = 0;
  bool has_applied = false;
  OwnedValue applied;
};

struct Schema {
  std::unordered_map<uint64_t, Field> fields;

  const Field* FindField(uint64_t key) const {
    const auto found = fields.find(key);
    return found == fields.end() ? nullptr : &found->second;
  }
};

struct SlotDef {
  uint64_t key = 0;
  bool required = false;
  std::string name;
};

struct ComponentDef {
  uint64_t id = 0;
  std::string name;
  Schema props;
  Schema state;
  Schema context;
  std::unordered_map<uint64_t, SlotDef> slots;
  wy_app_component_build_fn build = nullptr;
  void* user = nullptr;
  uint32_t update_policy = WY_APP_COMPONENT_UPDATE_BIND_ONLY;
  bool valid = true;
};

struct Effect {
  uint64_t id = 0;
  uint64_t instance = 0;
  wy_app_effect_fn callback = nullptr;
  void* user = nullptr;
  std::vector<uint64_t> dependencies;
  bool dirty = true;
  bool has_run = false;
  bool running = false;
};

struct ComponentBoundary {
  wy_app_component_fallback_fn fallback = nullptr;
  void* user = nullptr;
  uint32_t max_retries = 0;
  bool configured = false;
  bool fallback_active = false;
  bool building_fallback = false;
  bool retrying = false;
  uint32_t retry_count = 0;
  uint64_t fallback_builds = 0;
  wy_status error_status = WY_OK;
  std::string error_message;
  uint64_t error_origin = 0;
};

struct ComponentInstance {
  uint64_t id = 0;
  uint64_t definition = 0;
  uint64_t parent_instance = 0;
  uint64_t owner = 0;
  uint64_t key = 0;
  wy_context* scene_context = nullptr;
  wy_component parent_native = 0;
  wy_component root = 0;
  ComponentBoundary boundary;
  std::unordered_map<uint64_t, OwnedValue> props;
  std::unordered_map<uint64_t, OwnedValue> state;
  std::unordered_map<uint64_t, OwnedValue> context;
  std::unordered_map<uint64_t, wy_component> slots;
  std::unordered_map<uint64_t, Effect> effects;
  std::vector<uint64_t> effect_order;
  std::vector<uint64_t> child_order;
  wy_app_component_error_fn error_handler = nullptr;
  void* error_user = nullptr;
  wy_status error_status = WY_OK;
  std::string error_message;
  bool building = false;
  bool running_effects = false;
  bool effects_invalidated = false;
  bool destroyed = false;
};

struct PageLoaderConfig {
  wy_app_page_loader_start_fn start = nullptr;
  wy_app_page_loader_cancel_fn cancel = nullptr;
  wy_app_page_loader_result_fn complete = nullptr;
  void* user = nullptr;
  bool configured = false;
};

struct PageErrorBoundaryConfig {
  wy_app_page_fallback_fn fallback = nullptr;
  void* user = nullptr;
  uint32_t max_retries = 0;
};

struct RouteDef {
  uint64_t id = 0;
  std::string path;
  std::string name;
  Schema params;
  wy_app_page_ops ops = {};
  PageLoaderConfig loader;
  PageErrorBoundaryConfig error_boundary;
  uint32_t cache_policy = WY_APP_PAGE_CACHE_NONE;
  uint32_t presentation = WY_APP_ROUTE_PAGE;
  bool valid = true;
};

struct NavigationStack {
  std::vector<uint64_t> pages;
  size_t index = 0; /* index of the active page; size when empty */
};

struct Window {
  uint64_t id = 0;
  uint64_t parent = 0;
  uint32_t modal = 0;
  uint32_t state = WY_APP_WINDOW_STATE_OPEN;
  bool focused = false;
  wy_window* native = nullptr;
  std::string name;
  NavigationStack navigation;
  uint64_t focus_requests = 0;
  uint64_t close_requests = 0;
  uint64_t native_parent_forwards = 0;
  uint64_t native_modal_forwards = 0;
  wy_window* native_parent_applied = nullptr;
  uint32_t native_modal_applied = 0;
  bool native_parent_applied_valid = false;
  bool native_modal_applied_valid = false;
};

enum class MessageRecordKind : uint32_t { kMessage = 0, kRequest = 1, kReply = 2 };

struct MessageSubscription {
  uint64_t id = 0;
  uint64_t window = 0;
  uint64_t message = 0;
  wy_app_message_fn callback = nullptr;
  wy_app_message_request_fn request_callback = nullptr;
  void* user = nullptr;
  bool handles_requests = false;
};

struct RequestRecord {
  uint64_t id = 0;
  uint64_t requester = 0;
  uint64_t target = 0;
  uint64_t message = 0;
  wy_app_message_reply_fn reply = nullptr;
  void* user = nullptr;
  bool replied = false;
};

struct QueuedMessage {
  MessageRecordKind kind = MessageRecordKind::kMessage;
  uint64_t sender = 0;
  uint64_t target = 0;
  uint64_t message = 0;
  bool broadcast = false;
  bool has_payload = false;
  OwnedValue payload;
  uint64_t request = 0;
  wy_app_message_reply_fn reply = nullptr;
  void* reply_user = nullptr;
  wy_status reply_status = WY_OK;
};

// FIFO with an advancing head over one retained vector buffer. The common
// push/pop cycle keeps its capacity instead of allocating a deque block per
// empty transition; removed elements are destroyed on clear/compaction.
class MessageQueue {
 public:
  using iterator = std::vector<QueuedMessage>::iterator;
  using const_iterator = std::vector<QueuedMessage>::const_iterator;

  bool empty() const noexcept { return head_ == items_.size(); }
  size_t size() const noexcept { return items_.size() - head_; }
  void clear() noexcept {
    items_.clear();
    head_ = 0;
  }
  QueuedMessage& front() noexcept { return items_[head_]; }
  const QueuedMessage& front() const noexcept { return items_[head_]; }
  void push_back(QueuedMessage&& value) { items_.push_back(std::move(value)); }
  void pop_front() noexcept {
    if (head_ >= items_.size()) {
      return;
    }
    ++head_;
    if (head_ == items_.size()) {
      items_.clear();
      head_ = 0;
    } else if (head_ >= 64 && head_ * 2 >= items_.size()) {
      Compact();
    }
  }
  iterator begin() noexcept { return items_.begin() + static_cast<std::ptrdiff_t>(head_); }
  iterator end() noexcept { return items_.end(); }
  const_iterator begin() const noexcept {
    return items_.begin() + static_cast<std::ptrdiff_t>(head_);
  }
  const_iterator end() const noexcept { return items_.end(); }
  template <typename Predicate>
  void erase_if(Predicate&& predicate) {
    const auto first = items_.begin() + static_cast<std::ptrdiff_t>(head_);
    const auto new_end = std::remove_if(first, items_.end(), std::forward<Predicate>(predicate));
    items_.erase(new_end, items_.end());
    if (head_ == items_.size()) {
      items_.clear();
      head_ = 0;
    } else if (head_ != 0 && head_ * 2 >= items_.size()) {
      Compact();
    }
  }

 private:
  void Compact() noexcept {
    items_.erase(items_.begin(), items_.begin() + static_cast<std::ptrdiff_t>(head_));
    head_ = 0;
  }

  std::vector<QueuedMessage> items_;
  size_t head_ = 0;
};

struct PageLoadState {
  uint32_t state = WY_APP_PAGE_LOAD_IDLE;
  uint64_t current_load = 0;
  uint32_t attempts = 0;
  wy_status status = WY_OK;
  OwnedValue value;
  bool has_value = false;
};

struct PageScrollEntry {
  std::string name;
  uint64_t key = 0;
  double offset = 0.0;
  double max_offset = 0.0;
  wy_component component = 0;
  bool resolved = false;
};

struct PageViewState {
  bool captured = false;
  bool has_focus = false;
  std::string focus_name;
  uint64_t focus_key = 0;
  wy_component focus_component = 0;
  std::vector<PageScrollEntry> scroll;
};

struct PageRuntimeBoundary {
  bool configured = false;
  bool fallback_active = false;
  bool building_fallback = false;
  bool retrying = false;
  uint32_t retry_count = 0;
  uint64_t fallback_builds = 0;
  wy_status error_status = WY_OK;
  std::string error_message;
};

struct Page {
  uint64_t id = 0;
  uint64_t route = 0;
  uint64_t window = 0;
  wy_context* scene_context = nullptr;
  wy_component root = 0;
  std::unordered_map<uint64_t, OwnedValue> params;
  std::vector<wy_app_value> param_view;
  PageLoadState load;
  PageViewState view;
  PageRuntimeBoundary boundary;
  bool param_view_ready = false;
  bool active = false;
  bool destroyed = false;
};

/* Durable delivery/cancellation counters. They are real runtime work counters,
 * not a second message/task log; historical records are not retained. */
struct MessageCounters {
  uint64_t sent = 0;
  uint64_t broadcast = 0;
  uint64_t delivered = 0;
  uint64_t requests = 0;
  uint64_t replies = 0;
  uint64_t canceled = 0;
  uint64_t completed_with_error = 0;
};

struct TaskCounters {
  uint64_t posted = 0;
  uint64_t completed = 0;
  uint64_t canceled = 0;
};

enum class MessageHistoryEvent : uint32_t {
  kSent = 0,
  kBroadcast = 1,
  kDelivered = 2,
  kRequest = 3,
  kRequestDelivered = 4,
  kReply = 5,
  kCanceled = 6,
  kCompletedError = 7
};

struct MessageHistoryRecord {
  uint64_t sequence = 0;
  uint32_t event = 0;
  uint32_t payload_kind = 0;
  wy_app_window sender = 0;
  wy_app_window target = 0;
  wy_app_message message = 0;
  wy_app_request request = 0;
  wy_status status = WY_OK;
  uint32_t broadcast = 0;
  uint64_t clock_ns = 0;
};

enum class TaskHistoryEvent : uint32_t { kPosted = 0, kStarted = 1, kCompleted = 2, kCanceled = 3 };

struct TaskHistoryRecord {
  uint64_t sequence = 0;
  uint32_t event = 0;
  wy_status status = WY_OK;
  uint64_t task = 0;
  uint64_t owner_window = 0;
  uint64_t owner_page = 0;
  uint64_t deadline_ns = 0;
  uint64_t clock_ns = 0;
  uint32_t timed = 0;
};

constexpr size_t kRuntimeHistoryLimit = 256;

template <typename Record, size_t Capacity>
class BoundedHistory {
 public:
  class Iterator {
   public:
    using iterator_category = std::forward_iterator_tag;
    using value_type = Record;
    using difference_type = std::ptrdiff_t;
    using pointer = const Record*;
    using reference = const Record&;

    Iterator(const Record* data, size_t head, size_t index) noexcept
        : data_(data), head_(head), index_(index) {}

    const Record& operator*() const noexcept { return data_[(head_ + index_) % Capacity]; }
    const Record* operator->() const noexcept { return &data_[(head_ + index_) % Capacity]; }
    Iterator& operator++() noexcept {
      ++index_;
      return *this;
    }
    Iterator operator++(int) noexcept {
      Iterator copy = *this;
      ++index_;
      return copy;
    }
    friend bool operator==(const Iterator& left, const Iterator& right) noexcept {
      return left.data_ == right.data_ && left.index_ == right.index_;
    }
    friend bool operator!=(const Iterator& left, const Iterator& right) noexcept {
      return !(left == right);
    }

   private:
    const Record* data_;
    size_t head_;
    size_t index_;
  };

  Iterator begin() const noexcept { return Iterator(records_.data(), head_, 0); }
  Iterator end() const noexcept { return Iterator(records_.data(), head_, count_); }
  size_t size() const noexcept { return count_; }
  bool empty() const noexcept { return count_ == 0; }
  void clear() noexcept {
    head_ = 0;
    count_ = 0;
  }

  void push_back(const Record& record) {
    if (count_ < Capacity) {
      records_[(head_ + count_) % Capacity] = record;
      ++count_;
    } else {
      records_[head_] = record;
      head_ = (head_ + 1) % Capacity;
    }
  }
  void push_back(Record&& record) {
    if (count_ < Capacity) {
      records_[(head_ + count_) % Capacity] = std::move(record);
      ++count_;
    } else {
      records_[head_] = std::move(record);
      head_ = (head_ + 1) % Capacity;
    }
  }

 private:
  std::array<Record, Capacity> records_{};
  size_t head_ = 0;
  size_t count_ = 0;
};

/* Diagnostics redaction metadata. This is not part of the public ABI; the
 * diagnostics tier annotates application values explicitly and never guesses
 * from content. */
struct SensitivityTag {
  uint32_t target = 0;
  uint64_t id = 0;
  uint64_t key = 0;
};

constexpr uint32_t kRuntimeRedactionDefault = 0;
constexpr uint32_t kRuntimeRedactionStrict = 1;

struct Runtime {
  wy_context* context = nullptr;
  std::thread::id owner;
  wy_status last_status = WY_OK;
  std::string last_error;
  std::string last_operation;
  bool alive = true;

  std::unordered_map<uint64_t, Slice> slices;
  std::unordered_set<uint64_t> destroyed_slices;
  std::unordered_map<uint64_t, Selector> selectors;
  std::unordered_set<uint64_t> destroyed_selectors;
  std::unordered_map<uint64_t, Binding> bindings;
  std::unordered_map<uint64_t, Subscription> subscriptions;
  std::unordered_map<uint64_t, SelectorSubscription> selector_subscriptions;
  std::vector<uint64_t> selector_order;
  std::vector<uint64_t> binding_order;
  std::vector<uint64_t> subscription_order;
  std::vector<uint64_t> selector_subscription_order;

  bool in_transaction = false;
  uint64_t transaction_id = 0;
  std::vector<Change> transaction_changes;
  std::unordered_map<ChangeKey, size_t, ChangeKeyHash> transaction_index;
  std::vector<Change> dispatch_changes;
  std::vector<uint64_t> commit_selector_ids;
  std::vector<uint64_t> commit_selector_subscription_ids;
  std::vector<uint64_t> commit_subscribed_selectors;
  std::vector<uint64_t> commit_changed_selectors;
  std::vector<uint64_t> commit_binding_ids;
  std::vector<uint64_t> commit_subscription_ids;
  bool notifying = false;
  /* Monotonic sequence advanced once per durable change dispatch. Selectors
   * record the sequence of their last evaluation. Snapshot queries do not
   * advance it. */
  uint64_t commit_sequence = 0;

  uint64_t next_selector = 1;
  uint64_t next_binding = 1;
  uint64_t next_subscription = 1;
  uint64_t next_selector_subscription = 1;
  uint64_t next_transaction = 1;

  std::unordered_map<uint64_t, ComponentDef> component_defs;
  std::unordered_set<uint64_t> destroyed_component_defs;
  std::unordered_map<uint64_t, ComponentInstance> component_instances;
  std::unordered_set<uint64_t> destroyed_component_instances;
  std::unordered_map<uint64_t, std::unordered_map<uint64_t, uint64_t>> component_children;
  uint64_t next_component_instance = 1;
  uint64_t next_effect = 1;

  std::unordered_map<uint64_t, RouteDef> routes;
  std::unordered_set<uint64_t> destroyed_routes;
  std::vector<uint64_t> route_order;
  std::unordered_map<uint64_t, Page> pages;
  std::unordered_set<uint64_t> destroyed_pages;
  std::unordered_map<uint64_t, uint64_t> page_loads;
  NavigationStack app_navigation;
  std::vector<std::string> path_match_strings;
  std::vector<wy_app_value> path_match_values;
  uint64_t next_page = 1;
  uint64_t next_page_load = 1;
  bool navigating = false;

  std::unordered_map<uint64_t, Window> windows;
  std::unordered_set<uint64_t> destroyed_windows;
  std::vector<uint64_t> window_order;
  uint64_t next_window = 1;

  std::unordered_map<uint64_t, MessageSubscription> message_subscriptions;
  std::vector<uint64_t> message_subscription_order;
  MessageQueue message_queue;
  std::vector<uint64_t> message_dispatch_ids;
  std::unordered_map<uint64_t, RequestRecord> requests;
  uint64_t next_message_subscription = 1;
  uint64_t next_request = 1;
  bool pumping_messages = false;
  bool dispatching_message = false;
  MessageCounters message_counters;
  BoundedHistory<MessageHistoryRecord, kRuntimeHistoryLimit> message_history;
  uint64_t next_message_history_sequence = 1;
  uint64_t message_history_dropped = 0;

  wy_app_clock_fn clock_fn = nullptr;
  void* clock_user = nullptr;
  bool clock_injected = false;
  bool clock_initialized = false;
  uint64_t last_clock_ns = 0;

  std::mutex task_mutex;
  std::unordered_map<uint64_t, Task> tasks;
  std::deque<uint64_t> task_queue;
  std::unordered_set<uint64_t> live_task_windows;
  std::unordered_set<uint64_t> live_task_pages;
  uint64_t next_task = 1;
  uint64_t next_task_sequence = 1;
  uint64_t running_task = 0;
  bool pumping_tasks = false;
  TaskCounters task_counters;
  BoundedHistory<TaskHistoryRecord, kRuntimeHistoryLimit> task_history;
  uint64_t next_task_history_sequence = 1;
  uint64_t task_history_dropped = 0;

  /* Diagnostics metadata (owner-thread only). */
  uint32_t redaction_mode = kRuntimeRedactionDefault;
  std::vector<SensitivityTag> sensitivity_tags;

  bool IsSensitive(uint32_t target, uint64_t id, uint64_t key) const {
    for (const SensitivityTag& tag : sensitivity_tags) {
      if (tag.target == target && tag.id == id && tag.key == key) {
        return true;
      }
    }
    return false;
  }
};

}  // namespace wenyi::app

struct wy_store {
  uint64_t magic = wenyi::app::kStoreMagic;
  wy_app* app = nullptr;
};

struct wy_app {
  uint64_t magic = wenyi::app::kAppMagic;
  wy_store store;
  wenyi::app::Runtime runtime;
};

namespace wenyi::app {

// Declared here for the core idle wait; implemented in app_runtime.cpp beside
// the runtime clock and task lock. Returns remaining wall time until the
// earliest runnable task/message wake, or 0 for immediately runnable work.
// Injected test clocks skip wall-clock timed deadlines but still report
// queued immediate tasks.
bool NextRuntimeWakeRemainingNs(wy_app* app, uint64_t* remaining_ns);

}  // namespace wenyi::app
