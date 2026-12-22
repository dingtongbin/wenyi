// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Fault-injection smoke for FocusScope composite C ABI entry points: the next
// global allocation fails once and the operation must return
// WY_ERR_OUT_OF_MEMORY without throwing or leaving partial selection state.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace {

std::atomic<bool> g_fail_next_allocation{false};
int g_failures = 0;

void Check(bool condition, const char* label) {
  if (!condition) {
    std::fprintf(stderr, "composite OOM check failed: %s\n", label);
    ++g_failures;
  }
}

void FailNextAllocation() { g_fail_next_allocation.store(true, std::memory_order_relaxed); }

void* Allocate(std::size_t size) {
  if (g_fail_next_allocation.exchange(false, std::memory_order_relaxed)) {
    throw std::bad_alloc();
  }
  if (void* pointer = std::malloc(size == 0 ? 1 : size)) {
    return pointer;
  }
  throw std::bad_alloc();
}

wy_context* MakeContext() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  return wy_context_create(&config);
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
  wy_context* ctx = MakeContext();
  Check(ctx != nullptr, "context create");
  if (ctx == nullptr) {
    return 1;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component scope = [&]() {
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_FOCUS_SCOPE;
    desc.parent = root;
    wy_component component = 0;
    wy_component_create(ctx, &desc, &component);
    return component;
  }();
  Check(scope != 0, "scope create");
  const wy_component a = MakeButton(ctx, scope, "A");
  const wy_component b = MakeButton(ctx, scope, "B");
  const wy_component c = MakeButton(ctx, scope, "C");
  Check(a != 0 && b != 0 && c != 0, "item create");
  Check(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                             WY_COMPOSITE_SELECTION_SINGLE) == WY_OK,
        "set single mode");
  wy_status status = WY_OK;
  (void)QueryState(ctx, scope, &status);
  Check(status == WY_OK, "warm query state");

  // Direct WY_PROP_SELECTED write allocation failure leaves selection empty.
  FailNextAllocation();
  status = wy_component_set_bool(ctx, a, WY_PROP_SELECTED, 1);
  Check(status == WY_ERR_OUT_OF_MEMORY, "direct selected OOM status");
  wy_composite_state state = QueryState(ctx, scope, &status);
  Check(status == WY_OK, "state after direct selected OOM");
  Check(state.selected_count == 0, "direct selected OOM selected count");
  Check(!IsSelected(ctx, a), "direct selected OOM item state");

  // COMPOSITE_SELECT preflight allocation failure leaves selection empty.
  FailNextAllocation();
  wy_value select_arg = wy_value_i64(0);
  status = wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, &select_arg, 1, nullptr);
  Check(status == WY_ERR_OUT_OF_MEMORY, "composite select OOM status");
  state = QueryState(ctx, scope, &status);
  Check(status == WY_OK, "state after composite select OOM");
  Check(state.selected_count == 0, "composite select OOM selected count");
  Check(!IsSelected(ctx, a), "composite select OOM item state");

  // Operation remains usable after allocation failure.
  status = wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, &select_arg, 1, nullptr);
  Check(status == WY_OK, "composite select after OOM");
  state = QueryState(ctx, scope, &status);
  Check(state.selected_count == 1 && IsSelected(ctx, a), "composite select recovered");

  Check(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                             WY_COMPOSITE_SELECTION_MULTIPLE) == WY_OK,
        "set multiple mode");
  Check(wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr) == WY_OK,
        "clear before select all OOM");
  FailNextAllocation();
  status = wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT_ALL, nullptr, 0, nullptr);
  Check(status == WY_ERR_OUT_OF_MEMORY, "select all OOM status");
  state = QueryState(ctx, scope, &status);
  Check(status == WY_OK, "state after select all OOM");
  Check(state.selected_count == 0, "select all OOM selected count");

  // Query-state candidate allocation failure returns OOM without throwing.
  const wy_component fresh_scope = [&]() {
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_FOCUS_SCOPE;
    desc.parent = root;
    wy_component component = 0;
    wy_component_create(ctx, &desc, &component);
    return component;
  }();
  Check(fresh_scope != 0, "fresh scope create");
  const wy_component fresh_a = MakeButton(ctx, fresh_scope, "FreshA");
  const wy_component fresh_b = MakeButton(ctx, fresh_scope, "FreshB");
  Check(fresh_a != 0 && fresh_b != 0, "fresh items create");
  FailNextAllocation();
  state = QueryState(ctx, fresh_scope, &status);
  Check(status == WY_ERR_OUT_OF_MEMORY, "query state OOM status");
  state = QueryState(ctx, fresh_scope, &status);
  Check(status == WY_OK && state.item_count == 2, "query state recovered");
  FailNextAllocation();
  status = wy_component_set_bool(ctx, fresh_a, WY_PROP_FOCUSABLE, 0);
  Check(status == WY_ERR_OUT_OF_MEMORY, "focusable toggle OOM status");
  wy_value focusable_value = wy_value_none();
  Check(wy_component_get(ctx, fresh_a, WY_PROP_FOCUSABLE, &focusable_value) == WY_OK &&
            focusable_value.u64 != 0,
        "focusable toggle OOM rollback");
  state = QueryState(ctx, fresh_scope, &status);
  Check(status == WY_OK && state.item_count == 2, "candidate reconcile OOM rollback");

  wy_context_destroy(ctx);
  if (g_failures != 0) {
    std::fprintf(stderr, "composite OOM failures: %d\n", g_failures);
    return 1;
  }
  std::printf("composite OOM checks passed\n");
  return 0;
}
