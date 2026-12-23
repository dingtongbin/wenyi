// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Fault-injection smoke for FocusScope composite C ABI entry points. A fail-once
// (or fail-after-N) global allocation fault must return/record
// WY_ERR_OUT_OF_MEMORY without throwing, roll back or preserve composite state,
// and leave the scope usable afterwards.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace {

std::atomic<int> g_fail_after{-1};
int g_failures = 0;
int g_allocations = 0;

void Check(bool condition, const char* label) {
  if (!condition) {
    std::fprintf(stderr, "composite OOM check failed: %s\n", label);
    ++g_failures;
  }
}

void FailNextAllocation() { g_fail_after.store(0, std::memory_order_relaxed); }
void FailAllocationAfter(int skip) { g_fail_after.store(skip, std::memory_order_relaxed); }
void ClearAllocationFault() { g_fail_after.store(-1, std::memory_order_relaxed); }

void* Allocate(std::size_t size) {
  int remaining = g_fail_after.load(std::memory_order_relaxed);
  if (remaining >= 0) {
    if (remaining == 0) {
      ClearAllocationFault();
      throw std::bad_alloc();
    }
    g_fail_after.store(remaining - 1, std::memory_order_relaxed);
  }
  if (void* pointer = std::malloc(size == 0 ? 1 : size)) {
    ++g_allocations;
    return pointer;
  }
  throw std::bad_alloc();
}

wy_context* MakeContext() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 360;
  config.height = 240;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  return wy_context_create(&config);
}

wy_component MakeScope(wy_context* ctx, wy_component root) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_FOCUS_SCOPE;
  desc.parent = root;
  wy_component component = 0;
  wy_component_create(ctx, &desc, &component);
  return component;
}

wy_component MakeButton(wy_context* ctx, wy_component parent, const char* label) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 72.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 22.0f;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = parent;
  desc.style = &style;
  wy_component item = 0;
  if (wy_component_create(ctx, &desc, &item) != WY_OK || item == 0) {
    return 0;
  }
  wy_component_set_str(ctx, item, WY_PROP_LABEL, label, static_cast<uint32_t>(std::strlen(label)));
  return item;
}

wy_composite_state QueryState(wy_context* ctx, wy_component scope, wy_status* status_out) {
  wy_composite_state state = {};
  const wy_status status = wy_component_query(
      ctx, scope, WY_QUERY_COMPOSITE_STATE, nullptr, 0,
      [](void* user, const wy_query_item* item) -> wy_status {
        if (item == nullptr || item->data == nullptr ||
            item->data_size < sizeof(wy_composite_state)) {
          return WY_QUERY_STOP;
        }
        *static_cast<wy_composite_state*>(user) =
            *static_cast<const wy_composite_state*>(item->data);
        return WY_QUERY_STOP;
      },
      &state);
  if (status_out != nullptr) {
    *status_out = status;
  }
  return state;
}

bool IsSelected(wy_context* ctx, wy_component item) {
  wy_value value = wy_value_none();
  if (wy_component_get(ctx, item, WY_PROP_SELECTED, &value) != WY_OK) {
    return false;
  }
  return value.u64 != 0;
}

uint64_t ComponentState(wy_context* ctx, wy_component component) {
  uint64_t state = 0;
  if (wy_component_query(
          ctx, component, WY_QUERY_STATE, nullptr, 0,
          [](void* user, const wy_query_item* item) -> wy_status {
            *static_cast<uint64_t*>(user) = item->value.u64;
            return WY_QUERY_STOP;
          },
          &state) != WY_OK) {
    return 0;
  }
  return state;
}

bool A11ySelected(wy_context* ctx, wy_component component) {
  wy_a11y_info info = {};
  info.struct_size = sizeof(info);
  if (wy_component_get_a11y(ctx, component, &info) != WY_OK) {
    return false;
  }
  return (info.flags & WY_A11Y_SELECTED) != 0;
}

bool GetBool(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_none();
  if (wy_component_get(ctx, component, prop, &value) != WY_OK) {
    return false;
  }
  return value.u64 != 0;
}

wy_status QueryPresence(wy_context* ctx, wy_component component, wy_presence_state* out) {
  wy_presence_state state = {};
  const wy_status status = wy_component_query(
      ctx, component, WY_QUERY_PRESENCE, nullptr, 0,
      [](void* user, const wy_query_item* item) -> wy_status {
        if (item == nullptr || item->data == nullptr ||
            item->data_size < sizeof(wy_presence_state)) {
          return WY_QUERY_STOP;
        }
        *static_cast<wy_presence_state*>(user) = *static_cast<const wy_presence_state*>(item->data);
        return WY_QUERY_STOP;
      },
      &state);
  if (status == WY_OK && out != nullptr) {
    *out = state;
  }
  return status;
}

wy_component MakeGenericComponent(wy_context* ctx, wy_component parent) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_COMPONENT;
  desc.parent = parent;
  wy_component component = 0;
  if (wy_component_create(ctx, &desc, &component) != WY_OK) {
    return 0;
  }
  return component;
}

wy_component QueryParent(wy_context* ctx, wy_component component) {
  wy_component parent = 0;
  const wy_status status = wy_component_query(
      ctx, component, WY_QUERY_PARENT, nullptr, 0,
      [](void* user, const wy_query_item* item) -> wy_status {
        *static_cast<wy_component*>(user) = item->value.handle;
        return WY_QUERY_STOP;
      },
      &parent);
  return status == WY_OK ? parent : 0;
}

struct SlotLookupState {
  uint32_t slot_id = 0;
  wy_component expected_child = 0;
  bool found = false;
};

bool HasSlot(wy_context* ctx, wy_component host, uint32_t slot_id, wy_component expected_child) {
  SlotLookupState state;
  state.slot_id = slot_id;
  state.expected_child = expected_child;
  const wy_status status = wy_component_query(
      ctx, host, WY_QUERY_SLOTS, nullptr, 0,
      [](void* user, const wy_query_item* item) -> wy_status {
        auto* lookup = static_cast<SlotLookupState*>(user);
        if (lookup == nullptr || item == nullptr || item->data == nullptr ||
            item->data_size < sizeof(wy_slot)) {
          return WY_OK;
        }
        const auto* slot = static_cast<const wy_slot*>(item->data);
        if (slot->slot_id == lookup->slot_id) {
          lookup->found = slot->child == lookup->expected_child;
          return WY_QUERY_STOP;
        }
        return WY_OK;
      },
      &state);
  return status == WY_OK && state.found;
}

struct SlotEventCounts {
  int count = 0;
  int64_t payload = 0;
  int32_t index = -1;
};

int32_t WY_CALL CountSlotEvent(void* user, const wy_component_event* event) {
  auto* counts = static_cast<SlotEventCounts*>(user);
  if (counts != nullptr && event != nullptr && event->event_id == WY_EVENT_SLOT_CHANGED) {
    ++counts->count;
    counts->payload = event->payload.i64;
    counts->index = event->index;
  }
  return WY_EVENT_CONTINUE;
}

bool CheckOomError(wy_context* ctx, const char* label) {
  wy_error error = {};
  error.struct_size = sizeof(error);
  const wy_status status = wy_context_get_error(ctx, &error);
  if (status != WY_OK || error.status != WY_ERR_OUT_OF_MEMORY || error.domain != WY_DOMAIN_MEMORY ||
      error.code != 1) {
    std::fprintf(
        stderr, "composite OOM check failed: %s (status=%d domain=%d code=%d error_status=%d)\n",
        label, static_cast<int>(error.status), error.domain, error.code, static_cast<int>(status));
    ++g_failures;
    return false;
  }
  return true;
}

void WarmInputEventBuffer(wy_context* ctx) {
  for (int index = 0; index < 16; ++index) {
    wy_context_inject_key(ctx, WY_EVENT_KEY_UP, WY_KEY_F1, 0);
  }
  wy_context_clear_events(ctx);
}

struct PresenceEventCounts {
  int phase_changed = 0;
  int enter_completed = 0;
  int exit_completed = 0;
  int visibility_changed = 0;
};

int32_t WY_CALL CountPresenceEvent(void* user, const wy_component_event* event) {
  auto* counts = static_cast<PresenceEventCounts*>(user);
  if (counts == nullptr || event == nullptr) {
    return WY_EVENT_CONTINUE;
  }
  if (event->event_id == WY_EVENT_PRESENCE_PHASE_CHANGED) {
    ++counts->phase_changed;
  } else if (event->event_id == WY_EVENT_PRESENCE_ENTER_COMPLETED) {
    ++counts->enter_completed;
  } else if (event->event_id == WY_EVENT_PRESENCE_EXIT_COMPLETED) {
    ++counts->exit_completed;
  } else if (event->event_id == WY_EVENT_VISIBILITY_CHANGED) {
    ++counts->visibility_changed;
  }
  return WY_EVENT_CONTINUE;
}

struct EventCounts {
  int active = 0;
  int selection = 0;
};

int32_t WY_CALL CountActiveEvent(void* user, const wy_component_event* event) {
  if (user != nullptr && event != nullptr && event->event_id == WY_EVENT_COMPOSITE_ACTIVE_CHANGED) {
    ++static_cast<EventCounts*>(user)->active;
  }
  return WY_EVENT_CONTINUE;
}

int32_t WY_CALL CountSelectionEvent(void* user, const wy_component_event* event) {
  if (user != nullptr && event != nullptr &&
      event->event_id == WY_EVENT_COMPOSITE_SELECTION_CHANGED) {
    ++static_cast<EventCounts*>(user)->selection;
  }
  return WY_EVENT_CONTINUE;
}

}  // namespace

void* operator new(std::size_t size) { return Allocate(size); }
void* operator new[](std::size_t size) { return Allocate(size); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
  try {
    return Allocate(size);
  } catch (...) {
    return nullptr;
  }
}
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
  try {
    return Allocate(size);
  } catch (...) {
    return nullptr;
  }
}
void operator delete(void* pointer) noexcept { std::free(pointer); }
void operator delete[](void* pointer) noexcept { std::free(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { std::free(pointer); }
void operator delete[](void* pointer, std::size_t) noexcept { std::free(pointer); }

int main() {
  // Event-dispatch preflight failure: selection state must not change and no
  // callback may run.
  {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "event OOM context");
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component scope = MakeScope(ctx, root);
      const wy_component a = MakeButton(ctx, scope, "A");
      const wy_component b = MakeButton(ctx, scope, "B");
      Check(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                 WY_COMPOSITE_SELECTION_SINGLE) == WY_OK,
            "event OOM mode");
      wy_value arg = wy_value_i64(0);
      Check(wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, &arg, 1, nullptr) == WY_OK,
            "event OOM initial select");
      EventCounts counts;
      wy_subscription selection_sub = 0;
      Check(wy_component_subscribe_event(ctx, scope, WY_EVENT_COMPOSITE_SELECTION_CHANGED,
                                         CountSelectionEvent, &counts, &selection_sub) == WY_OK,
            "event OOM subscribe selection");
      FailNextAllocation();
      arg = wy_value_i64(1);
      wy_status status =
          wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, &arg, 1, nullptr);
      Check(status == WY_ERR_OUT_OF_MEMORY, "event OOM status");
      CheckOomError(ctx, "event OOM error domain");
      wy_status query_status = WY_OK;
      wy_composite_state state = QueryState(ctx, scope, &query_status);
      Check(query_status == WY_OK && state.selected_count == 1 && IsSelected(ctx, a) &&
                !IsSelected(ctx, b),
            "event OOM selection unchanged");
      Check(counts.selection == 0, "event OOM no callbacks");
      status = wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, &arg, 1, nullptr);
      Check(status == WY_OK, "event OOM recovered status");
      state = QueryState(ctx, scope, &query_status);
      Check(query_status == WY_OK && state.selected_count == 1 && IsSelected(ctx, b) &&
                !IsSelected(ctx, a),
            "event OOM recovered selection");
      Check(counts.selection == 1, "event OOM recovered callback");
      wy_component_unsubscribe(ctx, selection_sub);
      wy_context_destroy(ctx);
    }
  }

  // Follow-focus RANGE Shift+Right: temporary range keys are allocated before
  // active/focus/events, so failure leaves active/focus/selection unchanged.
  {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "follow-focus OOM context");
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component scope = MakeScope(ctx, root);
      const wy_component a = MakeButton(ctx, scope, "A");
      const wy_component b = MakeButton(ctx, scope, "B");
      const wy_component c = MakeButton(ctx, scope, "C");
      Check(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                 WY_COMPOSITE_SELECTION_RANGE) == WY_OK,
            "follow-focus OOM mode");
      Check(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_FOLLOW_FOCUS, 1) == WY_OK,
            "follow-focus OOM follow flag");
      Check(wy_component_invoke(ctx, a, WY_ACTION_FOCUS, nullptr, 0, nullptr) == WY_OK,
            "follow-focus OOM focus a");
      WarmInputEventBuffer(ctx);
      FailNextAllocation();
      const wy_status key_status =
          wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_RIGHT, WY_MOD_SHIFT);
      Check(key_status == WY_OK, "follow-focus OOM key status");
      CheckOomError(ctx, "follow-focus OOM error domain");
      wy_status query_status = WY_OK;
      wy_composite_state state = QueryState(ctx, scope, &query_status);
      Check(query_status == WY_OK && state.active_index == 0 && state.active_component == a &&
                state.selected_count == 1 && state.anchor_index == 0 && IsSelected(ctx, a),
            "follow-focus OOM state unchanged");
      wy_value focused_value = wy_value_none();
      Check(wy_component_get(ctx, a, WY_PROP_FOCUSED, &focused_value) == WY_OK &&
                focused_value.u64 != 0,
            "follow-focus OOM focus unchanged");
      Check(wy_component_invoke(ctx, b, WY_ACTION_FOCUS, nullptr, 0, nullptr) == WY_OK,
            "follow-focus OOM recovered focus");
      state = QueryState(ctx, scope, &query_status);
      Check(query_status == WY_OK && state.active_index == 1 && IsSelected(ctx, b),
            "follow-focus OOM recovered active");
      (void)c;
      wy_context_destroy(ctx);
    }
  }

  // Follow-selection RANGE EXTEND_RANGE and MULTIPLE EXTEND_RANGE: plan keys
  // allocate before active/focus/selection commit.
  {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "follow-selection range OOM context");
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component scope = MakeScope(ctx, root);
      const wy_component a = MakeButton(ctx, scope, "A");
      const wy_component b = MakeButton(ctx, scope, "B");
      const wy_component c = MakeButton(ctx, scope, "C");
      Check(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                 WY_COMPOSITE_SELECTION_RANGE) == WY_OK,
            "follow-selection range mode");
      Check(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_FOLLOW_SELECTION, 1) == WY_OK,
            "follow-selection range flag");
      wy_value arg = wy_value_i64(0);
      Check(wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, &arg, 1, nullptr) == WY_OK,
            "follow-selection range setup");
      wy_value args[2] = {wy_value_i64(2), wy_value_i64(2)};
      FailNextAllocation();
      wy_status status =
          wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, args, 2, nullptr);
      Check(status == WY_ERR_OUT_OF_MEMORY, "follow-selection range OOM status");
      CheckOomError(ctx, "follow-selection range OOM error domain");
      wy_status query_status = WY_OK;
      wy_composite_state state = QueryState(ctx, scope, &query_status);
      Check(query_status == WY_OK && state.active_component == a && state.selected_count == 1 &&
                state.anchor_index == 0 && IsSelected(ctx, a) && !IsSelected(ctx, b) &&
                !IsSelected(ctx, c),
            "follow-selection range OOM transactional");
      status = wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, args, 2, nullptr);
      Check(status == WY_OK, "follow-selection range recovered");
      state = QueryState(ctx, scope, &query_status);
      Check(query_status == WY_OK && state.active_component == c && state.selected_count == 3 &&
                IsSelected(ctx, a) && IsSelected(ctx, b) && IsSelected(ctx, c),
            "follow-selection range recovered state");
      wy_context_destroy(ctx);
    }
  }
  {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "follow-selection multiple OOM context");
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component scope = MakeScope(ctx, root);
      const wy_component a = MakeButton(ctx, scope, "A");
      const wy_component b = MakeButton(ctx, scope, "B");
      const wy_component c = MakeButton(ctx, scope, "C");
      const wy_component d = MakeButton(ctx, scope, "D");
      Check(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                 WY_COMPOSITE_SELECTION_MULTIPLE) == WY_OK,
            "follow-selection multiple mode");
      Check(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_FOLLOW_SELECTION, 1) == WY_OK,
            "follow-selection multiple flag");
      wy_value seed = wy_value_i64(2);
      Check(wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, &seed, 1, nullptr) == WY_OK,
            "follow-selection multiple setup");
      wy_value args[2] = {wy_value_i64(0), wy_value_i64(2)};
      FailNextAllocation();
      wy_status status =
          wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, args, 2, nullptr);
      Check(status == WY_ERR_OUT_OF_MEMORY, "follow-selection multiple OOM status");
      CheckOomError(ctx, "follow-selection multiple OOM error domain");
      wy_status query_status = WY_OK;
      wy_composite_state state = QueryState(ctx, scope, &query_status);
      Check(query_status == WY_OK && state.active_component == c && state.selected_count == 1 &&
                state.anchor_index == 2 && IsSelected(ctx, c) && !IsSelected(ctx, a) &&
                !IsSelected(ctx, b) && !IsSelected(ctx, d),
            "follow-selection multiple OOM transactional");
      status = wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, args, 2, nullptr);
      Check(status == WY_OK, "follow-selection multiple recovered");
      state = QueryState(ctx, scope, &query_status);
      Check(query_status == WY_OK && state.active_component == a && state.selected_count == 3 &&
                state.anchor_index == 2 && IsSelected(ctx, a) && IsSelected(ctx, b) &&
                IsSelected(ctx, c) && !IsSelected(ctx, d),
            "follow-selection multiple recovered state");
      wy_context_destroy(ctx);
    }
  }

  // Key-change preflight failure leaves the item key and scope state unchanged.
  {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "key-change OOM context");
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component scope = MakeScope(ctx, root);
      const wy_component item = MakeButton(ctx, scope, "Item");
      wy_value key_value = wy_value_u64(555);
      FailNextAllocation();
      wy_status status = wy_component_set(ctx, item, WY_PROP_COMPOSITE_ITEM_KEY, &key_value);
      Check(status == WY_ERR_OUT_OF_MEMORY, "key-change OOM status");
      CheckOomError(ctx, "key-change OOM error domain");
      wy_value readback = wy_value_none();
      Check(wy_component_get(ctx, item, WY_PROP_COMPOSITE_ITEM_KEY, &readback) == WY_OK &&
                readback.u64 == 0,
            "key-change OOM key unchanged");
      status = wy_component_set(ctx, item, WY_PROP_COMPOSITE_ITEM_KEY, &key_value);
      Check(status == WY_OK, "key-change recovered");
      Check(wy_component_get(ctx, item, WY_PROP_COMPOSITE_ITEM_KEY, &readback) == WY_OK &&
                readback.u64 == 555,
            "key-change recovered key");
      wy_context_destroy(ctx);
    }
  }

  // Existing single-entry OOM checks: direct selected, select, select-all,
  // query state, and focusable-toggle rollback.
  {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "single OOM context");
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component scope = MakeScope(ctx, root);
      const wy_component a = MakeButton(ctx, scope, "A");
      const wy_component b = MakeButton(ctx, scope, "B");
      const wy_component c = MakeButton(ctx, scope, "C");
      Check(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                 WY_COMPOSITE_SELECTION_SINGLE) == WY_OK,
            "single OOM mode");
      wy_status status = WY_OK;
      (void)QueryState(ctx, scope, &status);
      Check(status == WY_OK, "single OOM warm query");

      FailNextAllocation();
      status = wy_component_set_bool(ctx, a, WY_PROP_SELECTED, 1);
      Check(status == WY_ERR_OUT_OF_MEMORY, "direct selected OOM status");
      CheckOomError(ctx, "direct selected OOM error domain");
      wy_composite_state state = QueryState(ctx, scope, &status);
      Check(status == WY_OK && state.selected_count == 0 && !IsSelected(ctx, a),
            "direct selected OOM state");

      FailNextAllocation();
      wy_value select_arg = wy_value_i64(0);
      status = wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, &select_arg, 1, nullptr);
      Check(status == WY_ERR_OUT_OF_MEMORY, "composite select OOM status");
      CheckOomError(ctx, "composite select OOM error domain");
      state = QueryState(ctx, scope, &status);
      Check(status == WY_OK && state.selected_count == 0 && !IsSelected(ctx, a),
            "composite select OOM state");

      status = wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, &select_arg, 1, nullptr);
      Check(status == WY_OK, "composite select recovered");
      state = QueryState(ctx, scope, &status);
      Check(state.selected_count == 1 && IsSelected(ctx, a), "composite select recovered state");

      Check(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                 WY_COMPOSITE_SELECTION_MULTIPLE) == WY_OK,
            "select all OOM mode");
      Check(
          wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr) == WY_OK,
          "select all OOM clear");
      FailNextAllocation();
      status = wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT_ALL, nullptr, 0, nullptr);
      Check(status == WY_ERR_OUT_OF_MEMORY, "select all OOM status");
      CheckOomError(ctx, "select all OOM error domain");
      state = QueryState(ctx, scope, &status);
      Check(status == WY_OK && state.selected_count == 0, "select all OOM state");
      (void)b;
      (void)c;
      wy_context_destroy(ctx);
    }
  }
  {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "query/focusable OOM context");
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component scope = MakeScope(ctx, root);
      const wy_component a = MakeButton(ctx, scope, "A");
      const wy_component b = MakeButton(ctx, scope, "B");
      wy_status status = WY_OK;
      FailNextAllocation();
      wy_composite_state state = QueryState(ctx, scope, &status);
      (void)state;
      Check(status == WY_ERR_OUT_OF_MEMORY, "query state OOM status");
      CheckOomError(ctx, "query state OOM error domain");
      state = QueryState(ctx, scope, &status);
      Check(status == WY_OK && state.item_count == 2, "query state recovered");
      FailNextAllocation();
      status = wy_component_set_bool(ctx, a, WY_PROP_FOCUSABLE, 0);
      Check(status == WY_ERR_OUT_OF_MEMORY, "focusable toggle OOM status");
      CheckOomError(ctx, "focusable toggle OOM error domain");
      wy_value focusable_value = wy_value_none();
      Check(wy_component_get(ctx, a, WY_PROP_FOCUSABLE, &focusable_value) == WY_OK &&
                focusable_value.u64 != 0,
            "focusable toggle OOM rollback");
      state = QueryState(ctx, scope, &status);
      Check(status == WY_OK && state.item_count == 2, "candidate reconcile OOM rollback");
      (void)b;
      wy_context_destroy(ctx);
    }
  }

  // Destroy cleanup is allocation-free through pruning and selection mirroring;
  // the first pending-event snapshot preflight may fail after cleanup, leaving
  // the pruned state consistent and suppressing events.
  bool saw_destroy_pending_oom = false;
  bool saw_destroy_normal = false;
  for (int skip = 0; skip < 3; ++skip) {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "destroy OOM context");
    if (ctx == nullptr) {
      continue;
    }
    const wy_component root = wy_context_root(ctx);
    const wy_component scope = MakeScope(ctx, root);
    const wy_component a = MakeButton(ctx, scope, "A");
    const wy_component b = MakeButton(ctx, scope, "B");
    Check(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                               WY_COMPOSITE_SELECTION_SINGLE) == WY_OK,
          "destroy OOM mode");
    Check(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_ACTIVE_INDEX, 0) == WY_OK,
          "destroy OOM active");
    wy_value select_arg = wy_value_i64(0);
    Check(wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, &select_arg, 1, nullptr) ==
              WY_OK,
          "destroy OOM select");
    EventCounts counts;
    wy_subscription selection_sub = 0;
    wy_subscription active_sub = 0;
    Check(wy_component_subscribe_event(ctx, scope, WY_EVENT_COMPOSITE_SELECTION_CHANGED,
                                       CountSelectionEvent, &counts, &selection_sub) == WY_OK,
          "destroy OOM subscribe selection");
    Check(wy_component_subscribe_event(ctx, scope, WY_EVENT_COMPOSITE_ACTIVE_CHANGED,
                                       CountActiveEvent, &counts, &active_sub) == WY_OK,
          "destroy OOM subscribe active");
    FailAllocationAfter(skip);
    const wy_status destroy_status = wy_component_destroy(ctx, a);
    ClearAllocationFault();
    Check(destroy_status == WY_OK && wy_component_is_valid(ctx, a) == 0,
          "destroy OOM item destroyed");
    wy_error error = {};
    error.struct_size = sizeof(error);
    const wy_status error_read = wy_context_get_error(ctx, &error);
    wy_status query_status = WY_OK;
    const wy_composite_state state = QueryState(ctx, scope, &query_status);
    Check(query_status == WY_OK && state.item_count == 1 && state.selected_count == 0 &&
              state.active_component == b && !IsSelected(ctx, a),
          "destroy OOM pruned state");
    if (error_read == WY_OK && error.status == WY_ERR_OUT_OF_MEMORY) {
      saw_destroy_pending_oom = true;
      Check(error.domain == WY_DOMAIN_MEMORY && error.code == 1,
            "destroy OOM pending event structured error");
      Check(counts.active == 0 && counts.selection == 0,
            "destroy OOM pending event callbacks suppressed");
    } else {
      saw_destroy_normal = true;
      Check(counts.active == 1 && counts.selection == 1, "destroy OOM normal cleanup callbacks");
    }
    Check(wy_component_invoke(ctx, b, WY_ACTION_FOCUS, nullptr, 0, nullptr) == WY_OK,
          "destroy OOM scope usable after failure");
    wy_component_unsubscribe(ctx, active_sub);
    wy_component_unsubscribe(ctx, selection_sub);
    wy_context_destroy(ctx);
  }
  Check(saw_destroy_pending_oom && saw_destroy_normal, "destroy OOM allocation-stage coverage");

  // m2: pending destroy-event preflight failure must still mirror surviving
  // duplicate-key selection visuals/a11y state.
  {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "destroy mirror OOM context");
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component scope = MakeScope(ctx, root);
      const wy_component primary = MakeButton(ctx, scope, "Primary");
      const wy_component duplicate = MakeButton(ctx, scope, "Duplicate");
      const wy_value duplicate_key = wy_value_u64(9001);
      Check(wy_component_set(ctx, primary, WY_PROP_COMPOSITE_ITEM_KEY, &duplicate_key) == WY_OK,
            "destroy mirror primary key");
      Check(wy_component_set(ctx, duplicate, WY_PROP_COMPOSITE_ITEM_KEY, &duplicate_key) == WY_OK,
            "destroy mirror duplicate key");
      Check(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                 WY_COMPOSITE_SELECTION_SINGLE) == WY_OK,
            "destroy mirror mode");
      wy_value select_arg = wy_value_i64(0);
      Check(wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, &select_arg, 1, nullptr) ==
                WY_OK,
            "destroy mirror initial select");
      wy_status query_status = WY_OK;
      wy_composite_state state = QueryState(ctx, scope, &query_status);
      Check(query_status == WY_OK && state.selected_count == 1 && IsSelected(ctx, primary) &&
                !IsSelected(ctx, duplicate),
            "destroy mirror initial primary");
      EventCounts counts;
      wy_subscription selection_sub = 0;
      Check(wy_component_subscribe_event(ctx, scope, WY_EVENT_COMPOSITE_SELECTION_CHANGED,
                                         CountSelectionEvent, &counts, &selection_sub) == WY_OK,
            "destroy mirror subscribe");
      FailNextAllocation();
      const wy_status destroy_status = wy_component_destroy(ctx, primary);
      ClearAllocationFault();
      Check(destroy_status == WY_OK && wy_component_is_valid(ctx, primary) == 0,
            "destroy mirror primary destroyed");
      CheckOomError(ctx, "destroy mirror preflight OOM error");
      state = QueryState(ctx, scope, &query_status);
      Check(query_status == WY_OK && state.item_count == 1 && state.selected_count == 1 &&
                IsSelected(ctx, duplicate) &&
                (ComponentState(ctx, duplicate) & WY_COMPONENT_STATE_SELECTED) != 0 &&
                A11ySelected(ctx, duplicate),
            "destroy mirror duplicate selected visuals");
      Check(counts.selection == 0, "destroy mirror callbacks suppressed");
      wy_component_unsubscribe(ctx, selection_sub);
      wy_context_destroy(ctx);
    }
  }

  // M1: list materialized refresh OOM must return WY_ERR_OUT_OF_MEMORY, not
  // leak std::bad_alloc through the C ABI, and remain usable afterwards.
  {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "list refresh OOM context");
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      wy_style list_style = {};
      wy_style_init(&list_style, sizeof(list_style));
      list_style.height.kind = WY_LENGTH_PX;
      list_style.height.value = 100.0f;
      wy_component_desc desc = wy_component_desc_zero();
      desc.type_id = WY_TYPE_LIST;
      desc.parent = root;
      desc.style = &list_style;
      wy_component list = 0;
      Check(wy_component_create(ctx, &desc, &list) == WY_OK && list != 0,
            "list refresh OOM create");
      for (int index = 0; index < 6; ++index) {
        char label[16];
        std::snprintf(label, sizeof(label), "Row%d", index);
        wy_value item = wy_value_str(label, static_cast<uint32_t>(std::strlen(label)));
        Check(wy_component_invoke(ctx, list, WY_ACTION_APPEND_ITEM, &item, 1, nullptr) == WY_OK,
              "list refresh OOM append");
      }
      Check(wy_component_set_f64(ctx, list, WY_PROP_ITEM_HEIGHT, 20.0) == WY_OK,
            "list refresh OOM initial height");
      (void)wy_context_commit(ctx, 0);
      Check(wy_component_invoke(ctx, list, WY_ACTION_REFRESH, nullptr, 0, nullptr) == WY_OK,
            "list refresh OOM initial materialize");
      FailNextAllocation();
      const wy_status status = wy_component_set_f64(ctx, list, WY_PROP_ITEM_HEIGHT, 25.0);
      ClearAllocationFault();
      Check(status == WY_ERR_OUT_OF_MEMORY, "list refresh OOM status");
      wy_error error = {};
      error.struct_size = sizeof(error);
      const wy_status error_read = wy_context_get_error(ctx, &error);
      Check(error_read == WY_OK && error.status == WY_ERR_OUT_OF_MEMORY && error.code == 1 &&
                (error.domain == WY_DOMAIN_COMPONENT || error.domain == WY_DOMAIN_MEMORY),
            "list refresh OOM structured error");
      Check(wy_component_is_valid(ctx, list) != 0, "list refresh OOM component valid");
      Check(wy_component_set_f64(ctx, list, WY_PROP_ITEM_HEIGHT, 25.0) == WY_OK,
            "list refresh OOM recovered");
      (void)wy_context_commit(ctx, 0);
      Check(wy_component_invoke(ctx, list, WY_ACTION_REFRESH, nullptr, 0, nullptr) == WY_OK,
            "list refresh OOM recovered materialize");

      // R4-m1: WY_PROP_OFFSET must propagate OOM and roll back offset when the
      // row refresh fails.
      FailNextAllocation();
      const wy_status offset_status = wy_component_set_f64(ctx, list, WY_PROP_OFFSET, 20.0);
      ClearAllocationFault();
      Check(offset_status == WY_ERR_OUT_OF_MEMORY, "list offset OOM property status");
      wy_error offset_error = {};
      offset_error.struct_size = sizeof(offset_error);
      const wy_status offset_error_read = wy_context_get_error(ctx, &offset_error);
      Check(offset_error_read == WY_OK && offset_error.status == WY_ERR_OUT_OF_MEMORY &&
                offset_error.code == 1 &&
                (offset_error.domain == WY_DOMAIN_COMPONENT ||
                 offset_error.domain == WY_DOMAIN_MEMORY),
            "list offset OOM property structured error");
      wy_value offset_value = wy_value_none();
      Check(wy_component_get(ctx, list, WY_PROP_OFFSET, &offset_value) == WY_OK &&
                offset_value.kind == WY_VALUE_F64 && offset_value.f64 == 0.0,
            "list offset OOM property rollback");
      Check(wy_component_set_f64(ctx, list, WY_PROP_OFFSET, 20.0) == WY_OK,
            "list offset OOM property recovered");
      Check(wy_component_get(ctx, list, WY_PROP_OFFSET, &offset_value) == WY_OK &&
                offset_value.kind == WY_VALUE_F64 && offset_value.f64 == 20.0,
            "list offset recovered value");

      FailNextAllocation();
      wy_value scroll_arg = wy_value_f64(30.0);
      const wy_status scroll_status =
          wy_component_invoke(ctx, list, WY_ACTION_SCROLL_TO, &scroll_arg, 1, nullptr);
      ClearAllocationFault();
      Check(scroll_status == WY_ERR_OUT_OF_MEMORY, "list offset OOM scroll action status");
      offset_error = {};
      offset_error.struct_size = sizeof(offset_error);
      Check(wy_context_get_error(ctx, &offset_error) == WY_OK &&
                offset_error.status == WY_ERR_OUT_OF_MEMORY && offset_error.code == 1,
            "list offset OOM scroll action structured error");
      Check(wy_component_get(ctx, list, WY_PROP_OFFSET, &offset_value) == WY_OK &&
                offset_value.kind == WY_VALUE_F64 && offset_value.f64 == 20.0,
            "list offset OOM scroll action rollback");
      wy_context_destroy(ctx);
    }
  }

  // m3: nested focusable reconciliation is atomic across ancestor FocusScopes
  // under allocation failure.
  bool saw_nested_oom = false;
  bool saw_nested_success = false;
  for (int skip = 0; skip < 20 && !(saw_nested_oom && saw_nested_success); ++skip) {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "nested reconcile OOM context");
    if (ctx == nullptr) {
      continue;
    }
    const wy_component root = wy_context_root(ctx);
    const wy_component outer = MakeScope(ctx, root);
    const wy_component inner = MakeScope(ctx, outer);
    const wy_component baseline = MakeButton(ctx, inner, "Baseline");
    const wy_component toggle = MakeButton(ctx, inner, "Toggle");
    Check(wy_component_set_bool(ctx, baseline, WY_PROP_FOCUSABLE, 1) == WY_OK &&
              wy_component_set_bool(ctx, toggle, WY_PROP_FOCUSABLE, 0) == WY_OK,
          "nested reconcile OOM setup focusable");
    wy_status qs = WY_OK;
    wy_composite_state outer_before = QueryState(ctx, outer, &qs);
    Check(qs == WY_OK && outer_before.item_count == 1, "nested reconcile outer baseline");
    wy_composite_state inner_before = QueryState(ctx, inner, &qs);
    Check(qs == WY_OK && inner_before.item_count == 1, "nested reconcile inner baseline");
    Check(wy_component_set_i64(ctx, outer, WY_PROP_COMPOSITE_ACTIVE_INDEX, 0) == WY_OK &&
              wy_component_set_i64(ctx, inner, WY_PROP_COMPOSITE_ACTIVE_INDEX, 0) == WY_OK,
          "nested reconcile active setup");
    FailAllocationAfter(skip);
    const wy_status status = wy_component_set_bool(ctx, toggle, WY_PROP_FOCUSABLE, 1);
    ClearAllocationFault();
    const bool toggle_focusable = GetBool(ctx, toggle, WY_PROP_FOCUSABLE);
    const wy_composite_state outer_after = QueryState(ctx, outer, &qs);
    Check(qs == WY_OK, "nested reconcile outer query");
    const wy_composite_state inner_after = QueryState(ctx, inner, &qs);
    Check(qs == WY_OK, "nested reconcile inner query");
    if (status == WY_ERR_OUT_OF_MEMORY) {
      saw_nested_oom = true;
      Check(!toggle_focusable, "nested reconcile OOM focusable rollback");
      Check(outer_after.item_count == 1 && inner_after.item_count == 1 &&
                outer_after.active_component == baseline &&
                inner_after.active_component == baseline,
            "nested reconcile OOM atomic scopes");
    } else {
      Check(status == WY_OK && toggle_focusable, "nested reconcile success status");
      Check(outer_after.item_count == 2 && inner_after.item_count == 2 &&
                outer_after.active_component == baseline &&
                inner_after.active_component == baseline,
            "nested reconcile success consistent scopes");
      saw_nested_success = true;
    }
    wy_context_destroy(ctx);
  }
  Check(saw_nested_oom && saw_nested_success, "nested reconcile OOM coverage");

  // Presence active-list reservation is preflighted before state/visibility
  // mutation so action OOM is reported structurally and leaves the component
  // stable and usable afterward.
  bool saw_presence_oom = false;
  bool saw_presence_success = false;
  for (int skip = 0; skip < 6 && !(saw_presence_oom && saw_presence_success); ++skip) {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "presence OOM context");
    if (ctx == nullptr) {
      continue;
    }
    const wy_component button = MakeButton(ctx, wy_context_root(ctx), "Presence");
    Check(button != 0 && wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_EXIT_MS, 100) == WY_OK,
          "presence OOM setup");
    FailAllocationAfter(skip);
    const wy_status status =
        wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr);
    ClearAllocationFault();
    wy_presence_state state = {};
    const wy_status query_status = QueryPresence(ctx, button, &state);
    if (status == WY_ERR_OUT_OF_MEMORY) {
      saw_presence_oom = true;
      CheckOomError(ctx, "presence action OOM error");
      Check(query_status == WY_OK && state.phase == WY_PRESENCE_PHASE_VISIBLE &&
                state.elapsed_ms == 0.0 && state.exit_ms == 100 &&
                GetBool(ctx, button, WY_PROP_VISIBLE),
            "presence action OOM preserves stable visible state");
      Check(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr) == WY_OK &&
              QueryPresence(ctx, button, &state) == WY_OK &&
              state.phase == WY_PRESENCE_PHASE_EXITING,
          "presence action usable after OOM");
    } else {
      Check(status == WY_OK && query_status == WY_OK && state.phase == WY_PRESENCE_PHASE_EXITING,
            "presence action success");
      saw_presence_success = true;
    }
    wy_context_destroy(ctx);
  }
  Check(saw_presence_oom && saw_presence_success, "presence action OOM coverage");

  // Presence action event-snapshot preflight: with warmed active-list capacity
  // and a lifecycle subscription, failing event-snapshot allocation must return
  // OOM before mutating phase/visibility or dispatching events.
  bool saw_event_action_oom = false;
  bool saw_event_action_success = false;
  for (int skip = 0; skip < 4 && !(saw_event_action_oom && saw_event_action_success); ++skip) {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "presence event action OOM context");
    if (ctx == nullptr) {
      continue;
    }
    const wy_component button = MakeButton(ctx, wy_context_root(ctx), "PresenceEvent");
    Check(button != 0 && wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_EXIT_MS, 100) == WY_OK,
          "presence event action OOM setup");
    // Warm presence_active capacity without a subscription (no event snapshot).
    Check(
        wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr) == WY_OK &&
            wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr) == WY_OK,
        "presence event action OOM warm active capacity");
    PresenceEventCounts counts;
    wy_subscription sub = 0;
    Check(wy_component_subscribe(ctx, button, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE), 0,
                                 CountPresenceEvent, &counts, &sub) == WY_OK,
          "presence event action OOM subscribe");
    FailAllocationAfter(skip);
    const wy_status status =
        wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr);
    ClearAllocationFault();
    wy_presence_state state = {};
    const wy_status query_status = QueryPresence(ctx, button, &state);
    if (status == WY_ERR_OUT_OF_MEMORY) {
      saw_event_action_oom = true;
      CheckOomError(ctx, "presence event action OOM error");
      Check(query_status == WY_OK && state.phase == WY_PRESENCE_PHASE_VISIBLE &&
                state.elapsed_ms == 0.0 && state.exit_ms == 100 &&
                GetBool(ctx, button, WY_PROP_VISIBLE) && counts.phase_changed == 0 &&
                counts.enter_completed == 0 && counts.exit_completed == 0 &&
                counts.visibility_changed == 0,
            "presence event action OOM leaves state and events unchanged");
      Check(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr) == WY_OK &&
              QueryPresence(ctx, button, &state) == WY_OK &&
              state.phase == WY_PRESENCE_PHASE_EXITING && counts.phase_changed == 1 &&
              GetBool(ctx, button, WY_PROP_VISIBLE),
          "presence event action retry succeeds");
    } else {
      Check(status == WY_OK && query_status == WY_OK && state.phase == WY_PRESENCE_PHASE_EXITING &&
                counts.phase_changed == 1,
            "presence event action success path");
      saw_event_action_success = true;
    }
    wy_context_destroy(ctx);
  }
  Check(saw_event_action_oom && saw_event_action_success, "presence action event OOM coverage");

  // Presence advance scratch OOM returns WY_ERR_OUT_OF_MEMORY structurally and
  // leaves the active transition uncommitted for retry.
  {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "presence scratch OOM context");
    if (ctx != nullptr) {
      const wy_component button = MakeButton(ctx, wy_context_root(ctx), "PresenceScratch");
      Check(button != 0 &&
                wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_EXIT_MS, 100) == WY_OK &&
                wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr) ==
                    WY_OK,
            "presence scratch OOM setup");
      wy_presence_state state = {};
      Check(QueryPresence(ctx, button, &state) == WY_OK &&
                state.phase == WY_PRESENCE_PHASE_EXITING && state.elapsed_ms == 0.0,
            "presence scratch OOM initial exiting state");
      FailAllocationAfter(0);
      const wy_status status = wy_context_frame(ctx, 0.1);
      ClearAllocationFault();
      Check(status == WY_ERR_OUT_OF_MEMORY, "presence scratch OOM frame status");
      CheckOomError(ctx, "presence scratch OOM error");
      Check(QueryPresence(ctx, button, &state) == WY_OK &&
                state.phase == WY_PRESENCE_PHASE_EXITING && state.elapsed_ms == 0.0 &&
                GetBool(ctx, button, WY_PROP_VISIBLE),
            "presence scratch OOM leaves state unchanged");
      Check(wy_context_frame(ctx, 0.1) == WY_OK && QueryPresence(ctx, button, &state) == WY_OK &&
                state.phase == WY_PRESENCE_PHASE_HIDDEN && !GetBool(ctx, button, WY_PROP_VISIBLE),
            "presence scratch OOM retry completes");
      wy_context_destroy(ctx);
    }
  }

  // Presence completion event-snapshot OOM during wy_context_frame: warm the
  // per-frame scratch on a partial advance, subscribe, fail the completion
  // preflight, and assert phase/elapsed/visibility/events are untouched.
  bool saw_completion_event_oom = false;
  bool saw_completion_event_success = false;
  for (int skip = 0; skip < 4 && !(saw_completion_event_oom && saw_completion_event_success);
       ++skip) {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "presence completion event OOM context");
    if (ctx == nullptr) {
      continue;
    }
    const wy_component button = MakeButton(ctx, wy_context_root(ctx), "PresenceCompletion");
    Check(button != 0 &&
              wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_EXIT_MS, 100) == WY_OK &&
              wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr) ==
                  WY_OK &&
              wy_context_frame(ctx, 0.01) == WY_OK,
          "presence completion event OOM warm partial frame");
    wy_presence_state state = {};
    Check(QueryPresence(ctx, button, &state) == WY_OK && state.phase == WY_PRESENCE_PHASE_EXITING &&
              state.elapsed_ms == 10.0,
          "presence completion event OOM partial state");
    PresenceEventCounts counts;
    wy_subscription sub = 0;
    Check(wy_component_subscribe(ctx, button, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE), 0,
                                 CountPresenceEvent, &counts, &sub) == WY_OK,
          "presence completion event OOM subscribe");
    FailAllocationAfter(skip);
    const wy_status status = wy_context_frame(ctx, 0.1);
    ClearAllocationFault();
    const wy_status query_status = QueryPresence(ctx, button, &state);
    if (status == WY_ERR_OUT_OF_MEMORY) {
      saw_completion_event_oom = true;
      CheckOomError(ctx, "presence completion event OOM error");
      Check(query_status == WY_OK && state.phase == WY_PRESENCE_PHASE_EXITING &&
                state.elapsed_ms == 10.0 && GetBool(ctx, button, WY_PROP_VISIBLE) &&
                counts.phase_changed == 0 && counts.exit_completed == 0 &&
                counts.visibility_changed == 0,
            "presence completion event OOM leaves state and events unchanged");
      Check(wy_context_frame(ctx, 0.1) == WY_OK && QueryPresence(ctx, button, &state) == WY_OK &&
                state.phase == WY_PRESENCE_PHASE_HIDDEN && state.elapsed_ms == 100.0 &&
                !GetBool(ctx, button, WY_PROP_VISIBLE) && counts.phase_changed == 1 &&
                counts.exit_completed == 1 && counts.visibility_changed == 1,
            "presence completion event OOM retry succeeds");
    } else {
      Check(status == WY_OK && query_status == WY_OK && state.phase == WY_PRESENCE_PHASE_HIDDEN &&
                counts.phase_changed == 1 && counts.exit_completed == 1,
            "presence completion event success path");
      saw_completion_event_success = true;
    }
    wy_context_destroy(ctx);
  }
  Check(saw_completion_event_oom && saw_completion_event_success,
        "presence completion event OOM coverage");

  auto attach_slot = [](wy_context* ctx, wy_component host, int64_t slot_id, wy_component child,
                        const char* name, bool with_name) {
    wy_value args[3] = {wy_value_i64(slot_id), wy_value_handle(child),
                        wy_value_str(name, static_cast<uint32_t>(std::strlen(name)))};
    return wy_component_invoke(ctx, host, WY_ACTION_SLOT_ATTACH, args, with_name ? 3u : 2u,
                               nullptr);
  };

  // Direct set_parent OOM while growing the target's child list must leave the
  // old parent's children and slot mappings intact.
  {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "set_parent OOM context");
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component old_parent = MakeGenericComponent(ctx, root);
      const wy_component new_host = MakeGenericComponent(ctx, root);
      const wy_component holder = MakeGenericComponent(ctx, new_host);
      const wy_component moving = MakeGenericComponent(ctx, root);
      Check(old_parent != 0 && new_host != 0 && holder != 0 && moving != 0,
            "set_parent OOM setup components");
      Check(attach_slot(ctx, old_parent, 5, moving, "", false) == WY_OK &&
                QueryParent(ctx, moving) == old_parent && HasSlot(ctx, old_parent, 5, moving) &&
                QueryParent(ctx, holder) == new_host,
            "set_parent OOM setup state");
      FailNextAllocation();
      const wy_status status = wy_component_set_parent(ctx, moving, new_host, UINT32_MAX);
      Check(status == WY_ERR_OUT_OF_MEMORY, "set_parent OOM status");
      CheckOomError(ctx, "set_parent OOM error domain");
      Check(QueryParent(ctx, moving) == old_parent && QueryParent(ctx, holder) == new_host &&
                HasSlot(ctx, old_parent, 5, moving),
            "set_parent OOM preserves old parent and slots");
      Check(wy_component_set_parent(ctx, moving, new_host, UINT32_MAX) == WY_OK,
            "set_parent OOM retry succeeds");
      Check(QueryParent(ctx, moving) == new_host && !HasSlot(ctx, old_parent, 5, moving),
            "set_parent OOM retry moves child and clears old slot");
      wy_context_destroy(ctx);
    }
  }

  // Slot attach OOM at the target-parent children reservation.
  {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "slot attach child-growth OOM context");
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component old_parent = MakeGenericComponent(ctx, root);
      const wy_component host = MakeGenericComponent(ctx, root);
      const wy_component placeholder = MakeGenericComponent(ctx, host);
      const wy_component moving = MakeGenericComponent(ctx, root);
      Check(old_parent != 0 && host != 0 && placeholder != 0 && moving != 0,
            "slot attach child-growth OOM setup components");
      Check(attach_slot(ctx, old_parent, 5, moving, "", false) == WY_OK &&
                attach_slot(ctx, host, 77, 0, "", false) == WY_OK && HasSlot(ctx, host, 77, 0) &&
                HasSlot(ctx, old_parent, 5, moving),
            "slot attach child-growth OOM setup state");
      FailNextAllocation();
      const wy_status status = attach_slot(ctx, host, 77, moving, "", false);
      Check(status == WY_ERR_OUT_OF_MEMORY, "slot attach child-growth OOM status");
      CheckOomError(ctx, "slot attach child-growth OOM error domain");
      Check(QueryParent(ctx, moving) == old_parent && HasSlot(ctx, old_parent, 5, moving) &&
                QueryParent(ctx, placeholder) == host && HasSlot(ctx, host, 77, 0),
            "slot attach child-growth OOM preserves tree and slots");
      Check(attach_slot(ctx, host, 77, moving, "", false) == WY_OK,
            "slot attach child-growth OOM retry succeeds");
      Check(QueryParent(ctx, moving) == host && !HasSlot(ctx, old_parent, 5, moving) &&
                HasSlot(ctx, host, 77, moving),
            "slot attach child-growth OOM retry commits slot");
      wy_context_destroy(ctx);
    }
  }

  // Slot attach OOM while growing the host's slot record vector.
  {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "slot attach slot-vector OOM context");
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component host = MakeGenericComponent(ctx, root);
      const wy_component moving = MakeGenericComponent(ctx, root);
      Check(host != 0 && moving != 0, "slot attach slot-vector OOM setup");
      FailNextAllocation();
      const wy_status status = attach_slot(ctx, host, 50, moving, "", false);
      Check(status == WY_ERR_OUT_OF_MEMORY, "slot attach slot-vector OOM status");
      CheckOomError(ctx, "slot attach slot-vector OOM error domain");
      Check(QueryParent(ctx, moving) == root && !HasSlot(ctx, host, 50, moving),
            "slot attach slot-vector OOM preserves tree and slots");
      Check(attach_slot(ctx, host, 50, moving, "", false) == WY_OK &&
                QueryParent(ctx, moving) == host && HasSlot(ctx, host, 50, moving),
            "slot attach slot-vector OOM retry succeeds");
      wy_context_destroy(ctx);
    }
  }

  // Slot attach OOM while copying a long (heap-allocating) slot name.
  {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "slot attach name OOM context");
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component host = MakeGenericComponent(ctx, root);
      const wy_component moving = MakeGenericComponent(ctx, root);
      Check(host != 0 && moving != 0, "slot attach name OOM setup");
      const char* long_name = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
      SlotEventCounts events;
      wy_subscription subscription = 0;
      Check(wy_component_subscribe_event(ctx, host, WY_EVENT_SLOT_CHANGED, CountSlotEvent, &events,
                                         &subscription) == WY_OK,
            "slot attach name OOM subscribe");
      FailNextAllocation();
      const wy_status status = attach_slot(ctx, host, 60, moving, long_name, true);
      Check(status == WY_ERR_OUT_OF_MEMORY, "slot attach name OOM status");
      CheckOomError(ctx, "slot attach name OOM error domain");
      wy_error error = {};
      error.struct_size = sizeof(error);
      const char* expected_message = "string copy failed";
      const size_t expected_len = std::strlen(expected_message);
      Check(wy_context_get_error(ctx, &error) == WY_OK && error.message.data != nullptr &&
                error.message.len == expected_len &&
                std::memcmp(error.message.data, expected_message, expected_len) == 0,
            "slot attach name OOM hits name copy path");
      Check(
          QueryParent(ctx, moving) == root && !HasSlot(ctx, host, 60, moving) && events.count == 0,
          "slot attach name OOM preserves tree, slots and events");
      Check(attach_slot(ctx, host, 60, moving, long_name, true) == WY_OK &&
                QueryParent(ctx, moving) == host && HasSlot(ctx, host, 60, moving) &&
                events.count == 1 && events.payload == 60 && events.index == 0,
            "slot attach name OOM retry succeeds");
      wy_component_unsubscribe(ctx, subscription);
      wy_context_destroy(ctx);
    }
  }

  // Slot attach event-preflight OOM runs before any tree or slot mutation.
  {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "slot attach event OOM context");
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component host = MakeGenericComponent(ctx, root);
      const wy_component moving = MakeGenericComponent(ctx, root);
      Check(host != 0 && moving != 0, "slot attach event OOM setup");
      SlotEventCounts events;
      wy_subscription subscription = 0;
      Check(wy_component_subscribe_event(ctx, host, WY_EVENT_SLOT_CHANGED, CountSlotEvent, &events,
                                         &subscription) == WY_OK,
            "slot attach event OOM subscribe");
      FailNextAllocation();
      const wy_status status = attach_slot(ctx, host, 70, moving, "", false);
      Check(status == WY_ERR_OUT_OF_MEMORY, "slot attach event OOM status");
      CheckOomError(ctx, "slot attach event OOM error domain");
      Check(
          QueryParent(ctx, moving) == root && !HasSlot(ctx, host, 70, moving) && events.count == 0,
          "slot attach event OOM preserves tree, slots and events");
      Check(attach_slot(ctx, host, 70, moving, "", false) == WY_OK &&
                QueryParent(ctx, moving) == host && HasSlot(ctx, host, 70, moving) &&
                events.count == 1 && events.payload == 70 && events.index == 0,
            "slot attach event OOM retry succeeds");
      wy_component_unsubscribe(ctx, subscription);
      wy_context_destroy(ctx);
    }
  }

  // m1: fresh node creation uses geometric free-list growth (bounded
  // allocations), and node destruction remains allocation-free.
  {
    wy_context* ctx = MakeContext();
    Check(ctx != nullptr, "node store allocation context");
    if (ctx != nullptr) {
      const wy_node root = wy_context_root(ctx);
      wy_node boxes[256] = {};
      const int before_create = g_allocations;
      int created = 0;
      for (; created < 256; ++created) {
        boxes[created] = wy_box_create(ctx, root, nullptr);
        if (boxes[created] == 0) {
          break;
        }
      }
      const int create_allocations = g_allocations - before_create;
      Check(created == 256 && create_allocations < 96,
            "node store geometric fresh creation allocations");
      const int before_destroy = g_allocations;
      for (int index = 0; index < created; ++index) {
        wy_node_destroy(ctx, boxes[index]);
      }
      const int destroy_allocations = g_allocations - before_destroy;
      Check(destroy_allocations == 0, "node store destroy allocation-free");
      wy_context_destroy(ctx);
    }
  }

  if (g_failures != 0) {
    std::fprintf(stderr, "composite OOM failures: %d\n", g_failures);
    return 1;
  }
  std::printf("composite OOM checks passed\n");
  return 0;
}
