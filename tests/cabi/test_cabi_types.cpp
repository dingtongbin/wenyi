// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Component C ABI family conformance: all 29 live types (25 original 2D
// types plus View3D type 26, Term type 27, ContextMenu type 28 and MediaView
// type 29), slots, data-provider List, focus/overlay actions, style metadata,
// 2D animation.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "core/component_runtime.h"
#include "core/internal.h"
#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace {

#if defined(__GNUC__) || defined(__clang__)
#define WY_TEST_NOINLINE __attribute__((noinline))
#elif defined(_MSC_VER)
#define WY_TEST_NOINLINE __declspec(noinline)
#else
#define WY_TEST_NOINLINE
#endif

WY_TEST_NOINLINE void InitStyleThroughPointer(wy_style* style, uint32_t bytes) {
  wy_style_init(style, bytes);
}

WY_TEST_NOINLINE void InitCanvasDescThroughPointer(wy_canvas_desc* desc, uint32_t bytes) {
  wy_canvas_desc_init(desc, bytes);
}

wy_context* MakeContext(int width = 320, int height = 240) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = width;
  config.height = height;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  return wy_context_create(&config);
}

wy_component CreateType(wy_context* ctx, uint32_t type, wy_component parent,
                        const wy_style* style = nullptr) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = type;
  desc.parent = parent;
  desc.style = style;
  wy_component component = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
  return component;
}

struct EventCounter {
  int total = 0;
  uint32_t last_event = 0;
  uint32_t last_class = 0;
  uint32_t last_flags = 0;
  int32_t last_index = 0;
  int64_t last_i64 = 0;
  uint64_t last_u64 = 0;
  double last_f64 = 0.0;
  wy_rect last_rect = {};
  std::string text;
};

struct RawEventCapture {
  int total = 0;
  int phase_count[3] = {0, 0, 0};
  uint32_t last_event = 0;
  uint32_t last_class = 0;
  uint32_t last_phase = 0;
  uint32_t last_flags = 0;
  wy_component target = 0;
  wy_component current_target = 0;
  float x = 0.0f;
  float y = 0.0f;
  float dx = 0.0f;
  float dy = 0.0f;
  int32_t button = 0;
  int32_t key = 0;
  int32_t pointer_id = 0;
  uint32_t repeat = 0;
  int32_t selection_start = 0;
  int32_t composition_start = 0;
  int32_t candidate_count = 0;
  int32_t selected_candidate = 0;
  bool saw_raw_input = false;
  int pointer_down_count = 0;
  int pointer_up_count = 0;
  std::string text;
};

int32_t WY_CALL CaptureRawEvent(void* user, const wy_component_event* event) {
  auto* capture = static_cast<RawEventCapture*>(user);
  if (capture == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  ++capture->total;
  if (event->phase < 3) {
    ++capture->phase_count[event->phase];
  }
  if (event->event_id == WY_COMPONENT_EVENT_POINTER_DOWN) {
    ++capture->pointer_down_count;
  } else if (event->event_id == WY_COMPONENT_EVENT_POINTER_UP) {
    ++capture->pointer_up_count;
  }
  const bool raw_input = (event->flags & WY_COMPONENT_EVENT_FLAG_RAW_INPUT) != 0;
  if (raw_input) {
    capture->saw_raw_input = true;
    capture->last_event = event->event_id;
    capture->last_class = event->event_class;
    capture->last_phase = event->phase;
    capture->last_flags = event->flags;
    capture->target = event->target;
    capture->current_target = event->current_target;
    capture->x = event->pointer_x;
    capture->y = event->pointer_y;
    capture->dx = event->delta_x;
    capture->dy = event->delta_y;
    capture->button = event->button;
    capture->key = event->key;
    capture->pointer_id = event->pointer_id;
    capture->repeat = event->repeat;
    capture->selection_start = event->selection_start;
    capture->composition_start = event->composition_start;
    capture->candidate_count = event->candidate_count;
    capture->selected_candidate = event->selected_candidate;
    if (event->text.len != 0 && event->text.data != nullptr) {
      capture->text.assign(event->text.data, event->text.len);
    }
  }
  return WY_EVENT_CONTINUE;
}

int32_t WY_CALL CountEvent(void* user, const wy_component_event* event) {
  auto* counter = static_cast<EventCounter*>(user);
  if (counter == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  ++counter->total;
  counter->last_event = event->event_id;
  counter->last_class = event->event_class;
  counter->last_flags = event->flags;
  counter->last_index = event->index;
  counter->last_i64 = event->payload.i64;
  counter->last_u64 = event->payload.u64;
  counter->last_f64 = event->payload.f64;
  if (event->payload.kind == WY_VALUE_RECT) {
    counter->last_rect = event->payload.rect;
  }
  if (event->text.len != 0 && event->text.data != nullptr) {
    counter->text.assign(event->text.data, event->text.len);
  }
  return WY_EVENT_CONTINUE;
}

struct TriggerChangedLog {
  wy_component targets[16] = {};
  int64_t payloads[16] = {};
  int count = 0;
};

int32_t WY_CALL RecordTriggerChanged(void* user, const wy_component_event* event) {
  auto* log = static_cast<TriggerChangedLog*>(user);
  if (log == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  if (event->event_id != WY_EVENT_TRIGGER_CHANGED) {
    return WY_EVENT_CONTINUE;
  }
  if (log->count < 16) {
    log->targets[log->count] = event->target;
    log->payloads[log->count] = event->payload.i64;
  }
  ++log->count;
  return WY_EVENT_CONTINUE;
}

struct OverlayDismissProbe {
  bool veto = false;
  int requests = 0;
  int64_t request_reason = 0;
  int dismissed = 0;
  int64_t dismissed_reason = 0;
};

int32_t WY_CALL ObserveDismissProbe(void* user, const wy_component_event* event) {
  auto* probe = static_cast<OverlayDismissProbe*>(user);
  if (probe == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  if (event->event_id == WY_EVENT_DISMISS_REQUESTED) {
    ++probe->requests;
    probe->request_reason = event->payload.i64;
    return probe->veto ? WY_EVENT_STOP : WY_EVENT_CONTINUE;
  }
  if (event->event_id == WY_EVENT_DISMISSED) {
    ++probe->dismissed;
    probe->dismissed_reason = event->payload.i64;
  }
  return WY_EVENT_CONTINUE;
}

struct CompositeReentrantState {
  wy_context* ctx = nullptr;
  wy_component scope = 0;
  wy_component destroy_item = 0;
  bool fired = false;
  wy_status scope_destroy_status = WY_OK;
  wy_status item_destroy_status = WY_OK;
};

int32_t WY_CALL ReentrantCompositeCallback(void* user, const wy_component_event* event) {
  auto* state = static_cast<CompositeReentrantState*>(user);
  if (state == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  if (event->event_id == WY_EVENT_COMPOSITE_ACTIVE_CHANGED && !state->fired) {
    state->fired = true;
    state->scope_destroy_status = wy_component_destroy(state->ctx, state->scope);
    state->item_destroy_status = wy_component_destroy(state->ctx, state->destroy_item);
  }
  return WY_EVENT_CONTINUE;
}

struct CompositeEventLog {
  struct Entry {
    uint32_t event_id = 0;
    wy_component target = 0;
    int64_t payload = 0;
    int32_t index = 0;
  };
  Entry entries[64] = {};
  int count = 0;
};

int32_t WY_CALL RecordCompositeEvent(void* user, const wy_component_event* event) {
  auto* log = static_cast<CompositeEventLog*>(user);
  if (log == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  if (event->event_id != WY_EVENT_COMPOSITE_ACTIVE_CHANGED &&
      event->event_id != WY_EVENT_COMPOSITE_SELECTION_CHANGED) {
    return WY_EVENT_CONTINUE;
  }
  if (log->count < 64) {
    CompositeEventLog::Entry& entry = log->entries[log->count];
    entry.event_id = event->event_id;
    entry.target = event->target;
    entry.payload = event->payload.i64;
    entry.index = event->index;
  }
  ++log->count;
  return WY_EVENT_CONTINUE;
}

struct NestedContextDispatchProbe {
  wy_context* other_ctx = nullptr;
  wy_component other_scope = 0;
  int first = 0;
  int second = 0;
  int other = 0;
  bool triggered = false;
  wy_status trigger_status = WY_OK;
};

int32_t WY_CALL NestedFirstCallback(void* user, const wy_component_event* event) {
  auto* probe = static_cast<NestedContextDispatchProbe*>(user);
  if (probe == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  if (event->event_id == WY_EVENT_COMPOSITE_SELECTION_CHANGED) {
    ++probe->first;
    if (!probe->triggered && probe->other_ctx != nullptr && probe->other_scope != 0) {
      probe->triggered = true;
      wy_value argument = wy_value_i64(1);
      probe->trigger_status = wy_component_invoke(
          probe->other_ctx, probe->other_scope, WY_ACTION_COMPOSITE_SELECT, &argument, 1, nullptr);
    }
  }
  return WY_EVENT_CONTINUE;
}

int32_t WY_CALL NestedSecondCallback(void* user, const wy_component_event* event) {
  auto* probe = static_cast<NestedContextDispatchProbe*>(user);
  if (probe != nullptr && event != nullptr &&
      event->event_id == WY_EVENT_COMPOSITE_SELECTION_CHANGED) {
    ++probe->second;
  }
  return WY_EVENT_CONTINUE;
}

int32_t WY_CALL NestedOtherCallback(void* user, const wy_component_event* event) {
  auto* probe = static_cast<NestedContextDispatchProbe*>(user);
  if (probe != nullptr && event != nullptr &&
      event->event_id == WY_EVENT_COMPOSITE_SELECTION_CHANGED) {
    ++probe->other;
  }
  return WY_EVENT_CONTINUE;
}

struct TriggerCreateProbe {
  wy_context* ctx = nullptr;
  wy_node parent = 0;
  int created = 0;
  int events = 0;
  bool failed = false;
  wy_node first_created = 0;
};

int32_t WY_CALL CreateNodesOnTriggerChanged(void* user, const wy_component_event* event) {
  auto* probe = static_cast<TriggerCreateProbe*>(user);
  if (probe == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  if (event->event_id != WY_EVENT_TRIGGER_CHANGED) {
    return WY_EVENT_CONTINUE;
  }
  ++probe->events;
  if (probe->created != 0 || probe->ctx == nullptr || probe->parent == 0) {
    return WY_EVENT_CONTINUE;
  }
  // More than NodeStore::kBlockSize (256) creations guarantee at least one
  // blocks_ growth while the outer subtree ForEach is active.
  for (int index = 0; index < 300; ++index) {
    const wy_node node = wy_box_create(probe->ctx, probe->parent, nullptr);
    if (node == 0) {
      probe->failed = true;
      break;
    }
    if (probe->first_created == 0) {
      probe->first_created = node;
    }
    ++probe->created;
  }
  return WY_EVENT_CONTINUE;
}

struct CompositeQueryCapture {
  wy_composite_state state = {};
  wy_composite_item item = {};
  bool got_state = false;
  bool got_item = false;
};

int32_t WY_CALL CaptureCompositeQuery(void* user, const wy_query_item* item) {
  auto* capture = static_cast<CompositeQueryCapture*>(user);
  if (capture == nullptr || item == nullptr || item->data == nullptr) {
    return WY_QUERY_STOP;
  }
  if (item->query_id == WY_QUERY_COMPOSITE_STATE && item->data_size >= sizeof(wy_composite_state)) {
    capture->state = *static_cast<const wy_composite_state*>(item->data);
    capture->got_state = true;
  } else if (item->query_id == WY_QUERY_COMPOSITE_ITEM &&
             item->data_size >= sizeof(wy_composite_item)) {
    capture->item = *static_cast<const wy_composite_item*>(item->data);
    capture->got_item = true;
  }
  return WY_QUERY_STOP;
}

struct OverlayQueryCapture {
  wy_overlay_placement placement = {};
  wy_overlay_layer layer = {};
  bool got_placement = false;
  bool got_layer = false;
};

int32_t WY_CALL CaptureOverlayQuery(void* user, const wy_query_item* item) {
  auto* capture = static_cast<OverlayQueryCapture*>(user);
  if (capture == nullptr || item == nullptr || item->data == nullptr) {
    return WY_QUERY_STOP;
  }
  if (item->query_id == WY_QUERY_OVERLAY_PLACEMENT &&
      item->data_size >= sizeof(wy_overlay_placement)) {
    capture->placement = *static_cast<const wy_overlay_placement*>(item->data);
    capture->got_placement = true;
  } else if (item->query_id == WY_QUERY_OVERLAY_LAYER &&
             item->data_size >= sizeof(wy_overlay_layer)) {
    capture->layer = *static_cast<const wy_overlay_layer*>(item->data);
    capture->got_layer = true;
  }
  return WY_QUERY_STOP;
}

struct ReentrantLayoutState {
  wy_context* ctx = nullptr;
  wy_component area = 0;
  wy_component other = 0;
  wy_component moving = 0;
  wy_style transform_style = {};
  int other_events = 0;
  int moving_events = 0;
  bool triggered = false;
  wy_status style_status = WY_OK;
  wy_status scroll_status = WY_OK;
};

int32_t WY_CALL ReentrantLayoutCallback(void* user, const wy_component_event* event) {
  auto* state = static_cast<ReentrantLayoutState*>(user);
  if (state == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  if (event->target == state->other) {
    ++state->other_events;
    if (!state->triggered && state->other_events == 2) {
      state->triggered = true;
      state->style_status =
          wy_component_set_style(state->ctx, state->other, &state->transform_style);
      state->scroll_status = wy_component_set_f64(state->ctx, state->area, WY_PROP_OFFSET, 20.0);
    }
  } else if (event->target == state->moving) {
    ++state->moving_events;
  }
  return WY_EVENT_CONTINUE;
}

void TestAllTypesCreate() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  for (uint32_t type = 1; type <= 30; ++type) {
    const wy_component component = CreateType(ctx, type, root);
    WY_TEST_CHECK(component != 0);
    wy_component_info info = {};
    info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_component_get_info(ctx, component, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.type_id, type);
    WY_TEST_CHECK_EQ(wy_component_destroy(ctx, component), WY_OK);
  }
  wy_component reserved = 0;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = 31;
  desc.parent = root;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &reserved), WY_ERR_INVALID_ARGUMENT);
  wy_component app_type = 0;
  desc.type_id = 0x0200;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &app_type), WY_OK);
  wy_component_info app_info = {};
  app_info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_get_info(ctx, app_type, &app_info), WY_OK);
  WY_TEST_CHECK_EQ(app_info.type_id, 0x0200u);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, app_type), WY_OK);
  desc.type_id = 0x8000;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &app_type), WY_ERR_INVALID_ARGUMENT);

  wy_prop invalid = wy_prop_zero();
  invalid.id = WY_PROP_LABEL;
  invalid.value = wy_value_i64(3);
  wy_component_desc invalid_desc = wy_component_desc_zero();
  invalid_desc.type_id = WY_TYPE_BUTTON;
  invalid_desc.parent = root;
  invalid_desc.props = &invalid;
  invalid_desc.prop_count = 1;
  wy_component rejected = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &invalid_desc, &rejected), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(rejected, 0u);
  wy_context_destroy(ctx);
}

void TestCompositionAndSlots() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style row_style = {};
  wy_style_init(&row_style, sizeof(row_style));
  row_style.height.kind = WY_LENGTH_PX;
  row_style.height.value = 80.0f;
  const wy_component row = CreateType(ctx, WY_TYPE_ROW, root, &row_style);
  const wy_component column = CreateType(ctx, WY_TYPE_COLUMN, row);
  const wy_component container = CreateType(ctx, WY_TYPE_CONTAINER, root);
  WY_TEST_CHECK(row != 0 && column != 0 && container != 0);

  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, row, WY_PROP_GAP, 12.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, row, WY_PROP_ALIGN_ITEMS, WY_ALIGN_CENTER), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_set_i64(ctx, row, WY_PROP_JUSTIFY_CONTENT, WY_JUSTIFY_SPACE_BETWEEN), WY_OK);
  wy_insets padding = {4.0f, 6.0f, 8.0f, 10.0f};
  WY_TEST_CHECK_EQ(wy_component_set_insets(ctx, row, WY_PROP_PADDING, padding), WY_OK);
  wy_insets read_padding = {};
  wy_value padding_value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, row, WY_PROP_PADDING, &padding_value), WY_OK);
  WY_TEST_CHECK_EQ(padding_value.kind, WY_VALUE_INSETS);
  read_padding = padding_value.insets;
  WY_TEST_CHECK(std::fabs(read_padding.left - 10.0f) < 1e-6f);

  const wy_component first = CreateType(ctx, WY_TYPE_TEXT, root);
  const wy_component second = CreateType(ctx, WY_TYPE_TEXT, root);
  wy_slot slots[2] = {};
  slots[0].struct_size = WY_SLOT_MIN_SIZE;
  slots[0].slot_id = 7;
  slots[0].child = first;
  slots[1].struct_size = WY_SLOT_MIN_SIZE;
  slots[1].slot_id = 8;
  slots[1].child = second;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_CONTAINER;
  desc.parent = root;
  desc.slots = slots;
  desc.slot_count = 2;
  wy_component slot_host = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &slot_host), WY_OK);
  wy_component_info info = {};
  info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_get_info(ctx, first, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.parent, slot_host);
  wy_component children[2] = {0, 0};
  std::pair<wy_component*, int> child_state{children, 0};
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, slot_host, WY_QUERY_CHILDREN, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         auto* state = static_cast<std::pair<wy_component*, int>*>(user);
                         if (state->second < 2) {
                           state->first[state->second] = item->value.handle;
                         }
                         ++state->second;
                         return WY_OK;
                       },
                       &child_state),
                   WY_OK);
  WY_TEST_CHECK(child_state.second == 2);
  WY_TEST_CHECK(children[0] == first);
  WY_TEST_CHECK(children[1] == second);

  WY_TEST_CHECK(wy_context_commit(ctx, 0) != 0);
  wy_value layout = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, row, WY_QUERY_LAYOUT, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         *static_cast<wy_rect*>(user) = item->value.rect;
                         return WY_QUERY_STOP;
                       },
                       &layout.rect),
                   WY_OK);
  WY_TEST_CHECK(layout.rect.h > 0.0f);
  wy_context_destroy(ctx);
}

void TestContainerExplicitDisplay() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);

  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.width.kind = WY_LENGTH_PX;
  box_style.width.value = 200.0f;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.height.value = 80.0f;

  wy_style child_style = {};
  wy_style_init(&child_style, sizeof(child_style));
  child_style.width.kind = WY_LENGTH_PX;
  child_style.width.value = 40.0f;
  child_style.height.kind = WY_LENGTH_PX;
  child_style.height.value = 20.0f;

  /* An unset display keeps the intrinsic column layout. */
  const wy_component column_container = CreateType(ctx, WY_TYPE_CONTAINER, root, &box_style);
  const wy_component column_first =
      CreateType(ctx, WY_TYPE_CONTAINER, column_container, &child_style);
  const wy_component column_second =
      CreateType(ctx, WY_TYPE_CONTAINER, column_container, &child_style);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wenyi::Node* column_node = wenyi::FindNode(ctx, column_container);
  WY_TEST_CHECK(column_node != nullptr && column_node->style.display == WY_DISPLAY_COLUMN);
  wy_rect column_first_rect = wy_node_get_layout(ctx, column_first);
  wy_rect column_second_rect = wy_node_get_layout(ctx, column_second);
  WY_TEST_CHECK(std::fabs(column_first_rect.x - column_second_rect.x) < 0.01f);
  WY_TEST_CHECK(std::fabs(column_second_rect.y - (column_first_rect.y + 20.0f)) < 0.01f);

  /* Creation style display=row wins over the container column default. */
  wy_style row_style = box_style;
  row_style.display = WY_DISPLAY_ROW;
  const wy_component row_container = CreateType(ctx, WY_TYPE_CONTAINER, root, &row_style);
  const wy_component row_first = CreateType(ctx, WY_TYPE_CONTAINER, row_container, &child_style);
  const wy_component row_second = CreateType(ctx, WY_TYPE_CONTAINER, row_container, &child_style);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wenyi::Node* row_node = wenyi::FindNode(ctx, row_container);
  WY_TEST_CHECK(row_node != nullptr && row_node->style.display == WY_DISPLAY_ROW);
  wy_rect row_first_rect = wy_node_get_layout(ctx, row_first);
  wy_rect row_second_rect = wy_node_get_layout(ctx, row_second);
  WY_TEST_CHECK(std::fabs(row_first_rect.y - row_second_rect.y) < 0.01f);
  WY_TEST_CHECK(std::fabs(row_second_rect.x - (row_first_rect.x + 40.0f)) < 0.01f);

  /* wy_component_set_style switches display, NONE hides, and null resets to
   * the intrinsic column default. */
  wy_style none_style = box_style;
  none_style.display = WY_DISPLAY_NONE;
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, column_container, &none_style), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  column_node = wenyi::FindNode(ctx, column_container);
  WY_TEST_CHECK(column_node != nullptr && column_node->style.display == WY_DISPLAY_NONE);
  column_first_rect = wy_node_get_layout(ctx, column_first);
  column_second_rect = wy_node_get_layout(ctx, column_second);
  WY_TEST_CHECK(column_first_rect.w == 0.0f && column_first_rect.h == 0.0f);
  WY_TEST_CHECK(column_second_rect.w == 0.0f && column_second_rect.h == 0.0f);

  wy_style switched_style = box_style;
  switched_style.display = WY_DISPLAY_ROW;
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, column_container, &switched_style), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  column_node = wenyi::FindNode(ctx, column_container);
  WY_TEST_CHECK(column_node != nullptr && column_node->style.display == WY_DISPLAY_ROW);
  column_first_rect = wy_node_get_layout(ctx, column_first);
  column_second_rect = wy_node_get_layout(ctx, column_second);
  WY_TEST_CHECK(std::fabs(column_first_rect.y - column_second_rect.y) < 0.01f);
  WY_TEST_CHECK(std::fabs(column_second_rect.x - (column_first_rect.x + 40.0f)) < 0.01f);

  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, column_container, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  column_node = wenyi::FindNode(ctx, column_container);
  WY_TEST_CHECK(column_node != nullptr && column_node->style.display == WY_DISPLAY_COLUMN);
  column_first_rect = wy_node_get_layout(ctx, column_first);
  column_second_rect = wy_node_get_layout(ctx, column_second);
  WY_TEST_CHECK(std::fabs(column_second_rect.y - (column_first_rect.y + 20.0f)) < 0.01f);

  /* An explicit display=column keeps the container column layout. */
  wy_style column_explicit_style = box_style;
  column_explicit_style.display = WY_DISPLAY_COLUMN;
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, column_container, &column_explicit_style), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  column_node = wenyi::FindNode(ctx, column_container);
  WY_TEST_CHECK(column_node != nullptr && column_node->style.display == WY_DISPLAY_COLUMN);

  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, column_container, nullptr), WY_OK);
  wy_context_destroy(ctx);
}

void TestButtonExplicitGap() {
  wy_context* ctx = MakeContext(360, 240);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);

  wy_style button_style = {};
  wy_style_init(&button_style, sizeof(button_style));
  button_style.position = WY_POSITION_ABSOLUTE;
  button_style.left.kind = WY_LENGTH_PX;
  button_style.left.value = 10.0f;
  button_style.top.kind = WY_LENGTH_PX;
  button_style.top.value = 10.0f;
  button_style.width.kind = WY_LENGTH_PX;
  button_style.width.value = 160.0f;
  button_style.height.kind = WY_LENGTH_PX;
  button_style.height.value = 32.0f;

  wy_style child_style = {};
  wy_style_init(&child_style, sizeof(child_style));
  child_style.width.kind = WY_LENGTH_PX;
  child_style.width.value = 20.0f;
  child_style.height.kind = WY_LENGTH_PX;
  child_style.height.value = 16.0f;
  child_style.flex_shrink = 0.0f;

  auto child_gap = [&](wy_component first, wy_component second) {
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    const wy_rect first_rect = wy_node_get_layout(ctx, first);
    const wy_rect second_rect = wy_node_get_layout(ctx, second);
    return second_rect.x - (first_rect.x + first_rect.w);
  };

  /* A default-created Button keeps the intrinsic 6px content gap. */
  const wy_component default_button = CreateType(ctx, WY_TYPE_BUTTON, root);
  const wy_component default_first =
      CreateType(ctx, WY_TYPE_CONTAINER, default_button, &child_style);
  const wy_component default_second =
      CreateType(ctx, WY_TYPE_CONTAINER, default_button, &child_style);
  WY_TEST_CHECK(std::fabs(child_gap(default_first, default_second) - 6.0f) < 0.01f);

  /* A partial explicit style that does not set gap keeps the 6px default. */
  const wy_component partial_button = CreateType(ctx, WY_TYPE_BUTTON, root, &button_style);
  const wy_component partial_first =
      CreateType(ctx, WY_TYPE_CONTAINER, partial_button, &child_style);
  const wy_component partial_second =
      CreateType(ctx, WY_TYPE_CONTAINER, partial_button, &child_style);
  WY_TEST_CHECK(std::fabs(child_gap(partial_first, partial_second) - 6.0f) < 0.01f);

  /* A creation style with gap 0 keeps a zero content gap. */
  wy_style zero_style = button_style;
  zero_style.gap = 0.0f;
  const wy_component zero_button = CreateType(ctx, WY_TYPE_BUTTON, root, &zero_style);
  const wy_component zero_first = CreateType(ctx, WY_TYPE_CONTAINER, zero_button, &child_style);
  const wy_component zero_second = CreateType(ctx, WY_TYPE_CONTAINER, zero_button, &child_style);
  WY_TEST_CHECK(std::fabs(child_gap(zero_first, zero_second)) < 0.01f);

  /* Explicit non-zero style gaps and set_style updates stay authoritative. */
  wy_style wide_style = button_style;
  wide_style.gap = 12.0f;
  wide_style.top.value = 60.0f;
  const wy_component wide_button = CreateType(ctx, WY_TYPE_BUTTON, root, &wide_style);
  const wy_component wide_first = CreateType(ctx, WY_TYPE_CONTAINER, wide_button, &child_style);
  const wy_component wide_second = CreateType(ctx, WY_TYPE_CONTAINER, wide_button, &child_style);
  WY_TEST_CHECK(std::fabs(child_gap(wide_first, wide_second) - 12.0f) < 0.01f);

  wy_style updated_style = wide_style;
  updated_style.gap = 0.0f;
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, wide_button, &updated_style), WY_OK);
  WY_TEST_CHECK(std::fabs(child_gap(wide_first, wide_second)) < 0.01f);
  updated_style.gap = 8.0f;
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, wide_button, &updated_style), WY_OK);
  WY_TEST_CHECK(std::fabs(child_gap(wide_first, wide_second) - 8.0f) < 0.01f);

  /* State styles that leave gap unset inherit the explicit base gap, while a
   * default button keeps its 6px intrinsic gap through state changes. */
  wy_style hover_style = {};
  wy_style_init(&hover_style, sizeof(hover_style));
  hover_style.background = wy_color{0xDD, 0xEE, 0xFF, 0xFF};
  WY_TEST_CHECK_EQ(
      wy_component_set_state_style(ctx, wide_button, WY_STYLE_STATE_HOVER, &hover_style), WY_OK);
  WY_TEST_CHECK(std::fabs(child_gap(wide_first, wide_second) - 8.0f) < 0.01f);
  WY_TEST_CHECK_EQ(
      wy_component_set_state_style(ctx, default_button, WY_STYLE_STATE_HOVER, &hover_style), WY_OK);
  WY_TEST_CHECK(std::fabs(child_gap(default_first, default_second) - 6.0f) < 0.01f);

  /* A state style can explicitly override the base gap, including zero. */
  wy_style zero_hover = hover_style;
  zero_hover.gap = 0.0f;
  WY_TEST_CHECK_EQ(
      wy_component_set_state_style(ctx, wide_button, WY_STYLE_STATE_HOVER, &zero_hover), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 50.0f, 76.0f, 0), WY_OK);
  WY_TEST_CHECK(std::fabs(child_gap(wide_first, wide_second)) < 0.01f);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 340.0f, 220.0f, 0), WY_OK);
  WY_TEST_CHECK(std::fabs(child_gap(wide_first, wide_second) - 8.0f) < 0.01f);

  /* IconButton shares the same explicit-gap contract. */
  const wy_component icon = CreateType(ctx, WY_TYPE_ICON_BUTTON, root, &zero_style);
  wy_style icon_child_style = child_style;
  icon_child_style.width.value = 8.0f;
  icon_child_style.height.value = 8.0f;
  const wy_component icon_first = CreateType(ctx, WY_TYPE_CONTAINER, icon, &icon_child_style);
  const wy_component icon_second = CreateType(ctx, WY_TYPE_CONTAINER, icon, &icon_child_style);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect icon_first_rect = wy_node_get_layout(ctx, icon_first);
  const wy_rect icon_second_rect = wy_node_get_layout(ctx, icon_second);
  WY_TEST_CHECK(std::fabs(icon_second_rect.x - (icon_first_rect.x + icon_first_rect.w)) < 0.01f);

  wy_context_destroy(ctx);
}

void TestForms() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component checkbox = CreateType(ctx, WY_TYPE_CHECKBOX, root);
  const wy_component radio = CreateType(ctx, WY_TYPE_RADIO, root);
  const wy_component toggle = CreateType(ctx, WY_TYPE_TOGGLE, root);
  const wy_component range = CreateType(ctx, WY_TYPE_RANGE, root);
  const wy_component area = CreateType(ctx, WY_TYPE_TEXT_AREA, root);
  EventCounter events;
  wy_subscription subscription = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe_event(ctx, checkbox, 0, CountEvent, &events, &subscription), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, checkbox, WY_PROP_LABEL, "Check", 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, checkbox, WY_ACTION_TOGGLE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(events.total, 2);
  WY_TEST_CHECK(events.last_event == WY_EVENT_CHECKED_CHANGED ||
                events.last_event == WY_EVENT_TOGGLED);
  wy_value checked = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, checkbox, WY_PROP_CHECKED, &checked), WY_OK);
  WY_TEST_CHECK_EQ(checked.u64, 1u);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, subscription), WY_OK);

  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, radio, WY_PROP_RADIO_GROUP, 3), WY_OK);
  wy_value radio_index = wy_value_index(0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, radio, WY_ACTION_SELECT, &radio_index, 1, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, radio, WY_PROP_CHECKED, &checked), WY_OK);
  WY_TEST_CHECK_EQ(checked.u64, 1u);

  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, toggle, WY_ACTION_TOGGLE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, toggle, WY_PROP_CHECKED, &checked), WY_OK);
  WY_TEST_CHECK_EQ(checked.u64, 1u);

  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_MIN, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_MAX, 10.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_STEP, 1.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke_set_value_f64(ctx, range, 5.0), WY_OK);
  wy_value value = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, range, WY_PROP_VALUE, &value), WY_OK);
  WY_TEST_CHECK(std::fabs(value.f64 - 5.0) < 1e-9);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, range, WY_ACTION_INCREMENT, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, range, WY_PROP_VALUE, &value), WY_OK);
  WY_TEST_CHECK(std::fabs(value.f64 - 6.0) < 1e-9);

  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, "one\ntwo", 7), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, area, WY_PROP_OFFSET, 4), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, area, WY_PROP_MAX_OFFSET, 100), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, area, WY_PROP_OFFSET, &value), WY_OK);
  WY_TEST_CHECK(std::fabs(value.f64 - 4.0) < 1e-9);
  WY_TEST_CHECK(wy_context_commit(ctx, 0) != 0);
  int64_t line_count = 0;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, area, WY_QUERY_LINE_COUNT, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         *static_cast<int64_t*>(user) = item->value.i64;
                         return WY_QUERY_STOP;
                       },
                       &line_count),
                   WY_OK);
  WY_TEST_CHECK_EQ(line_count, 2);

  const wy_component edit = CreateType(ctx, WY_TYPE_INPUT, root);
  wy_value edit_text = wy_value_str("abc", 3);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, edit, WY_ACTION_SET_VALUE, &edit_text, 1, nullptr),
                   WY_OK);
  wy_value append = wy_value_str("d", 1);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, edit, WY_ACTION_COMMIT_TEXT, &append, 1, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, edit, WY_ACTION_UNDO, nullptr, 0, nullptr), WY_OK);
  wy_str undone = {};
  WY_TEST_CHECK_EQ(wy_input_get_text(ctx, edit, &undone), WY_OK);
  WY_TEST_CHECK(undone.len == 3 && std::memcmp(undone.data, "abc", 3) == 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, edit, WY_ACTION_REDO, nullptr, 0, nullptr), WY_OK);
  wy_str redone = {};
  WY_TEST_CHECK_EQ(wy_input_get_text(ctx, edit, &redone), WY_OK);
  WY_TEST_CHECK(redone.len == 4 && std::memcmp(redone.data, "abcd", 4) == 0);
  wy_context_destroy(ctx);
}

void TestCheckboxIndeterminateEventsAndA11y() {
  wy_context* ctx = MakeContext(240, 180);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style checkbox_style = {};
  wy_style_init(&checkbox_style, sizeof(checkbox_style));
  checkbox_style.position = WY_POSITION_ABSOLUTE;
  checkbox_style.left.kind = WY_LENGTH_PX;
  checkbox_style.left.value = 20.0f;
  checkbox_style.top.kind = WY_LENGTH_PX;
  checkbox_style.top.value = 20.0f;
  checkbox_style.width.kind = WY_LENGTH_PX;
  checkbox_style.width.value = 120.0f;
  checkbox_style.height.kind = WY_LENGTH_PX;
  checkbox_style.height.value = 30.0f;
  const wy_component checkbox = CreateType(ctx, WY_TYPE_CHECKBOX, root, &checkbox_style);
  WY_TEST_CHECK(checkbox != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  auto a11y_value = [&]() {
    wy_a11y_info info = {};
    info.struct_size = sizeof(info);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, checkbox, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.role, WY_A11Y_ROLE_CHECKBOX);
    return info.value_now;
  };
  auto click = [&]() {
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 80.0f, 35.0f, 0), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 80.0f, 35.0f, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 80.0f, 35.0f, 1), WY_OK);
  };

  EventCounter ind_events;
  wy_subscription ind_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, checkbox, WY_EVENT_INDETERMINATE_CHANGED,
                                                CountEvent, &ind_events, &ind_sub),
                   WY_OK);
  WY_TEST_CHECK(std::fabs(a11y_value()) < 1e-3f);

  /* Programmatic changes emit once per actual value change. */
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, checkbox, WY_PROP_INDETERMINATE, 1), WY_OK);
  WY_TEST_CHECK_EQ(ind_events.total, 1);
  WY_TEST_CHECK_EQ(ind_events.last_event, static_cast<uint32_t>(WY_EVENT_INDETERMINATE_CHANGED));
  WY_TEST_CHECK_EQ(ind_events.last_u64, 1u);
  WY_TEST_CHECK_EQ(ind_events.last_index, 0);
  WY_TEST_CHECK(std::fabs(a11y_value() - 0.5f) < 1e-3f);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, checkbox, WY_PROP_INDETERMINATE, 1), WY_OK);
  WY_TEST_CHECK_EQ(ind_events.total, 1);
  WY_TEST_CHECK(std::fabs(a11y_value() - 0.5f) < 1e-3f);

  /* Pointer and keyboard toggles keep the mixed state visible until checked
   * becomes true, and do not fabricate indeterminate events. */
  click();
  wy_value checked = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, checkbox, WY_PROP_CHECKED, &checked), WY_OK);
  WY_TEST_CHECK_EQ(checked.u64, 1u);
  WY_TEST_CHECK_EQ(ind_events.total, 1);
  WY_TEST_CHECK(std::fabs(a11y_value() - 1.0f) < 1e-3f);
  click();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, checkbox, WY_PROP_CHECKED, &checked), WY_OK);
  WY_TEST_CHECK_EQ(checked.u64, 0u);
  WY_TEST_CHECK(std::fabs(a11y_value() - 0.5f) < 1e-3f);

  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, checkbox, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_SPACE, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, checkbox, WY_PROP_CHECKED, &checked), WY_OK);
  WY_TEST_CHECK_EQ(checked.u64, 1u);
  WY_TEST_CHECK(std::fabs(a11y_value() - 1.0f) < 1e-3f);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_SPACE, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, checkbox, WY_PROP_CHECKED, &checked), WY_OK);
  WY_TEST_CHECK_EQ(checked.u64, 0u);
  WY_TEST_CHECK(std::fabs(a11y_value() - 0.5f) < 1e-3f);
  WY_TEST_CHECK_EQ(ind_events.total, 1);

  /* Clearing indeterminate emits payload 0 once and restores the a11y value. */
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, checkbox, WY_PROP_INDETERMINATE, 0), WY_OK);
  WY_TEST_CHECK_EQ(ind_events.total, 2);
  WY_TEST_CHECK_EQ(ind_events.last_event, static_cast<uint32_t>(WY_EVENT_INDETERMINATE_CHANGED));
  WY_TEST_CHECK_EQ(ind_events.last_u64, 0u);
  WY_TEST_CHECK_EQ(ind_events.last_index, 1);
  WY_TEST_CHECK(std::fabs(a11y_value()) < 1e-3f);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, checkbox, WY_PROP_INDETERMINATE, 0), WY_OK);
  WY_TEST_CHECK_EQ(ind_events.total, 2);

  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, ind_sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestProgressBarIndeterminateEvents() {
  wy_context* ctx = MakeContext(260, 120);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style bar_style = {};
  wy_style_init(&bar_style, sizeof(bar_style));
  bar_style.position = WY_POSITION_ABSOLUTE;
  bar_style.left.kind = WY_LENGTH_PX;
  bar_style.left.value = 20.0f;
  bar_style.top.kind = WY_LENGTH_PX;
  bar_style.top.value = 20.0f;
  bar_style.width.kind = WY_LENGTH_PX;
  bar_style.width.value = 200.0f;
  bar_style.height.kind = WY_LENGTH_PX;
  bar_style.height.value = 12.0f;
  const wy_component bar = CreateType(ctx, WY_TYPE_PROGRESS_BAR, root, &bar_style);
  WY_TEST_CHECK(bar != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  EventCounter ind_events;
  EventCounter value_events;
  wy_subscription ind_sub = 0;
  wy_subscription value_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, bar, WY_EVENT_INDETERMINATE_CHANGED,
                                                CountEvent, &ind_events, &ind_sub),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, bar, WY_EVENT_VALUE_CHANGED, CountEvent,
                                                &value_events, &value_sub),
                   WY_OK);
  auto tick = [&](double delta_ms) {
    wy_value argument = wy_value_f64(delta_ms);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, bar, WY_ACTION_TICK, &argument, 1, nullptr), WY_OK);
  };

  /* Determinate ticks and unchanged indeterminate assignments stay silent. */
  tick(500.0);
  WY_TEST_CHECK_EQ(ind_events.total, 0);
  WY_TEST_CHECK_EQ(value_events.total, 0);

  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, bar, WY_PROP_INDETERMINATE, 1), WY_OK);
  WY_TEST_CHECK_EQ(ind_events.total, 1);
  WY_TEST_CHECK_EQ(ind_events.last_event, static_cast<uint32_t>(WY_EVENT_INDETERMINATE_CHANGED));
  WY_TEST_CHECK_EQ(ind_events.last_u64, 1u);
  WY_TEST_CHECK_EQ(ind_events.last_index, 0);
  WY_TEST_CHECK_EQ(value_events.total, 0);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, bar, WY_PROP_INDETERMINATE, 1), WY_OK);
  WY_TEST_CHECK_EQ(ind_events.total, 1);

  /* Indeterminate ticks emit the normalized phase only when it changes. */
  tick(300.0);
  WY_TEST_CHECK_EQ(value_events.total, 1);
  WY_TEST_CHECK_EQ(value_events.last_event, static_cast<uint32_t>(WY_EVENT_VALUE_CHANGED));
  WY_TEST_CHECK(std::fabs(value_events.last_f64 - 0.25) < 1e-9);
  tick(0.0);
  WY_TEST_CHECK_EQ(value_events.total, 1);
  tick(900.0);
  WY_TEST_CHECK_EQ(value_events.total, 2);
  WY_TEST_CHECK(std::fabs(value_events.last_f64) < 1e-9);
  tick(1200.0);
  WY_TEST_CHECK_EQ(value_events.total, 2);
  tick(16.0);
  WY_TEST_CHECK_EQ(value_events.total, 3);
  WY_TEST_CHECK(std::fabs(value_events.last_f64 - (16.0 / 1200.0)) < 1e-9);

  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, bar, WY_PROP_INDETERMINATE, 0), WY_OK);
  WY_TEST_CHECK_EQ(ind_events.total, 2);
  WY_TEST_CHECK_EQ(ind_events.last_event, static_cast<uint32_t>(WY_EVENT_INDETERMINATE_CHANGED));
  WY_TEST_CHECK_EQ(ind_events.last_u64, 0u);
  WY_TEST_CHECK_EQ(ind_events.last_index, 1);
  WY_TEST_CHECK_EQ(value_events.total, 3);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, bar, WY_PROP_INDETERMINATE, 0), WY_OK);
  WY_TEST_CHECK_EQ(ind_events.total, 2);
  tick(16.0);
  WY_TEST_CHECK_EQ(value_events.total, 3);

  /* Re-entering indeterminate resets the phase to zero and emits deterministically. */
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, bar, WY_PROP_INDETERMINATE, 1), WY_OK);
  WY_TEST_CHECK_EQ(ind_events.total, 3);
  WY_TEST_CHECK_EQ(ind_events.last_index, 0);
  tick(600.0);
  WY_TEST_CHECK_EQ(value_events.total, 4);
  WY_TEST_CHECK(std::fabs(value_events.last_f64 - 0.5) < 1e-9);

  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, ind_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, value_sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestScrollAndList() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style list_style = {};
  wy_style_init(&list_style, sizeof(list_style));
  list_style.height.kind = WY_LENGTH_PX;
  list_style.height.value = 100.0f;
  const wy_component list = CreateType(ctx, WY_TYPE_LIST, root, &list_style);
  const wy_component scroll_area = CreateType(ctx, WY_TYPE_SCROLL_AREA, root);
  const wy_component scrollbar = CreateType(ctx, WY_TYPE_SCROLLBAR, root);
  WY_TEST_CHECK(list != 0 && scroll_area != 0 && scrollbar != 0);

  wy_value item1 = wy_value_str("Alpha", 5);
  wy_value item2 = wy_value_str("Beta", 4);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_APPEND_ITEM, &item1, 1, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_APPEND_ITEM, &item2, 1, nullptr),
                   WY_OK);
  int64_t count = 0;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, list, WY_QUERY_ITEM_COUNT, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         *static_cast<int64_t*>(user) = item->value.i64;
                         return WY_QUERY_STOP;
                       },
                       &count),
                   WY_OK);
  WY_TEST_CHECK_EQ(count, 2);
  std::string item_text;
  wy_value index = wy_value_index(1);
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, list, WY_QUERY_ITEM_TEXT, &index, 1,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         auto* text = static_cast<std::string*>(user);
                         if (item->value.kind == WY_VALUE_STR) {
                           text->assign(item->value.str.data, item->value.str.len);
                         }
                         return WY_QUERY_STOP;
                       },
                       &item_text),
                   WY_OK);
  WY_TEST_CHECK(item_text == "Beta");

  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, list, WY_PROP_ITEM_HEIGHT, 20.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, 0) != 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_REFRESH, nullptr, 0, nullptr), WY_OK);
  wy_visible_range range = {};
  range.struct_size = WY_VISIBLE_RANGE_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, list, WY_QUERY_VISIBLE_RANGE, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         *static_cast<wy_visible_range*>(user) =
                             *static_cast<const wy_visible_range*>(item->data);
                         return WY_QUERY_STOP;
                       },
                       &range),
                   WY_OK);
  WY_TEST_CHECK(range.first == 0);
  WY_TEST_CHECK(range.count >= 1);

  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, scroll_area, WY_PROP_MAX_OFFSET, 200.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke_set_value_f64(ctx, scroll_area, 40.0),
                   WY_ERR_NOT_FOUND); /* scroll_to, not set_value */
  wy_value offset = wy_value_f64(40.0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scroll_area, WY_ACTION_SCROLL_TO, &offset, 1, nullptr),
                   WY_OK);
  wy_value read_offset = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, scroll_area, WY_PROP_OFFSET, &read_offset), WY_OK);
  WY_TEST_CHECK(std::fabs(read_offset.f64 - 40.0) < 1e-9);

  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, scrollbar, WY_PROP_MIN, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, scrollbar, WY_PROP_MAX, 100.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, scrollbar, WY_PROP_VALUE, 10.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scrollbar, WY_ACTION_INCREMENT, nullptr, 0, nullptr),
                   WY_OK);
  wy_value scroll_value = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, scrollbar, WY_PROP_VALUE, &scroll_value), WY_OK);
  WY_TEST_CHECK(std::fabs(scroll_value.f64 - 11.0) < 1e-6);
  wy_context_destroy(ctx);
}

int32_t WY_CALL ProviderCount(void* user, uint32_t* out_count) {
  (void)user;
  *out_count = 100;
  return WY_OK;
}

int32_t WY_CALL ProviderItem(void* user, uint32_t index, wy_data_item* out) {
  (void)user;
  static std::string text;
  text = "Row " + std::to_string(index);
  out->text.len = static_cast<uint32_t>(text.size());
  out->text.data = text.data();
  out->text.flags = WY_STR_BORROWED;
  out->height = 20.0f;
  return WY_OK;
}

void TestListProvider() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style list_style = {};
  wy_style_init(&list_style, sizeof(list_style));
  list_style.height.kind = WY_LENGTH_PX;
  list_style.height.value = 100.0f;
  const wy_component list = CreateType(ctx, WY_TYPE_LIST, root, &list_style);
  wy_data_provider provider = {};
  provider.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
  provider.count = ProviderCount;
  provider.item = ProviderItem;
  WY_TEST_CHECK_EQ(wy_component_set_data_provider(ctx, list, &provider), WY_OK);
  wy_data_provider read_provider = {};
  read_provider.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_get_data_provider(ctx, list, &read_provider), WY_OK);
  WY_TEST_CHECK(read_provider.count == ProviderCount);
  int64_t count = 0;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, list, WY_QUERY_ITEM_COUNT, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         *static_cast<int64_t*>(user) = item->value.i64;
                         return WY_QUERY_STOP;
                       },
                       &count),
                   WY_OK);
  WY_TEST_CHECK_EQ(count, 100);
  WY_TEST_CHECK(wy_context_commit(ctx, 0) != 0);
  WY_TEST_CHECK_EQ(wy_component_notify_data(ctx, list, 0, UINT32_MAX), WY_OK);
  std::string text;
  wy_value index = wy_value_index(3);
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, list, WY_QUERY_ITEM_TEXT, &index, 1,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         auto* out = static_cast<std::string*>(user);
                         out->assign(item->value.str.data, item->value.str.len);
                         return WY_QUERY_STOP;
                       },
                       &text),
                   WY_OK);
  WY_TEST_CHECK(text == "Row 3");
  WY_TEST_CHECK_EQ(wy_component_set_data_provider(ctx, list, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_data_provider(ctx, list, &provider), WY_OK);
  wy_context_destroy(ctx);
}

int32_t WY_CALL VariableProviderCount(void* user, uint32_t* out_count) {
  (void)user;
  *out_count = 4;
  return WY_OK;
}

int32_t WY_CALL VariableProviderItem(void* user, uint32_t index, wy_data_item* out) {
  (void)user;
  static const float heights[4] = {30.0f, 20.0f, 50.0f, 10.0f};
  static std::string text;
  text = "Row " + std::to_string(index);
  out->text.len = static_cast<uint32_t>(text.size());
  out->text.data = text.data();
  out->text.flags = WY_STR_BORROWED;
  out->height = index < 4 ? heights[index] : 20.0f;
  return WY_OK;
}

void TestListKeyboardSelection() {
  wy_context* ctx = MakeContext(260, 220);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style list_style = {};
  wy_style_init(&list_style, sizeof(list_style));
  list_style.position = WY_POSITION_ABSOLUTE;
  list_style.left.kind = WY_LENGTH_PX;
  list_style.left.value = 10.0f;
  list_style.top.kind = WY_LENGTH_PX;
  list_style.top.value = 10.0f;
  list_style.width.kind = WY_LENGTH_PX;
  list_style.width.value = 180.0f;
  list_style.height.kind = WY_LENGTH_PX;
  list_style.height.value = 100.0f;
  const wy_component list = CreateType(ctx, WY_TYPE_LIST, root, &list_style);
  WY_TEST_CHECK(list != 0);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, list, WY_PROP_ITEM_HEIGHT, 20.0), WY_OK);
  wy_value item_count = wy_value_i64(10);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, list, WY_ACTION_SET_ITEM_COUNT, &item_count, 1, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);

  EventCounter selection_events;
  EventCounter item_events;
  wy_subscription selection_sub = 0;
  wy_subscription item_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, list, WY_EVENT_SELECTION_CHANGED, CountEvent,
                                                &selection_events, &selection_sub),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, list, WY_EVENT_ITEM_SELECTED, CountEvent,
                                                &item_events, &item_sub),
                   WY_OK);
  auto selected = [&]() {
    wy_value value = wy_value_none();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, list, WY_PROP_SELECTED_INDEX, &value), WY_OK);
    return value.i64;
  };
  auto offset = [&]() {
    wy_value value = wy_value_none();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, list, WY_PROP_OFFSET, &value), WY_OK);
    return value.f64;
  };
  auto key = [&](int32_t key_code) {
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, key_code, 0), WY_OK);
  };

  key(WY_KEY_DOWN);
  WY_TEST_CHECK_EQ(selected(), 0);
  WY_TEST_CHECK_EQ(selection_events.total, 1);
  WY_TEST_CHECK_EQ(item_events.total, 1);
  WY_TEST_CHECK_EQ(selection_events.last_event, static_cast<uint32_t>(WY_EVENT_SELECTION_CHANGED));
  WY_TEST_CHECK_EQ(item_events.last_event, static_cast<uint32_t>(WY_EVENT_ITEM_SELECTED));
  WY_TEST_CHECK_EQ(selection_events.last_i64, 0);
  WY_TEST_CHECK_EQ(item_events.last_i64, 0);
  key(WY_KEY_DOWN);
  WY_TEST_CHECK_EQ(selected(), 1);
  key(WY_KEY_UP);
  WY_TEST_CHECK_EQ(selected(), 0);
  key(WY_KEY_UP);
  WY_TEST_CHECK_EQ(selected(), 0);
  WY_TEST_CHECK_EQ(selection_events.total, 3);

  key(WY_KEY_END);
  WY_TEST_CHECK_EQ(selected(), 9);
  WY_TEST_CHECK(std::fabs(offset() - 100.0) < 1e-6);
  key(WY_KEY_HOME);
  WY_TEST_CHECK_EQ(selected(), 0);
  WY_TEST_CHECK(std::fabs(offset()) < 1e-6);
  key(WY_KEY_PAGE_DOWN);
  WY_TEST_CHECK_EQ(selected(), 5);
  WY_TEST_CHECK(std::fabs(offset() - 20.0) < 1e-6);
  key(WY_KEY_PAGE_DOWN);
  WY_TEST_CHECK_EQ(selected(), 9);
  WY_TEST_CHECK(std::fabs(offset() - 100.0) < 1e-6);
  key(WY_KEY_PAGE_UP);
  WY_TEST_CHECK_EQ(selected(), 4);
  WY_TEST_CHECK(std::fabs(offset() - 80.0) < 1e-6);
  key(WY_KEY_UP);
  WY_TEST_CHECK_EQ(selected(), 3);
  WY_TEST_CHECK(std::fabs(offset() - 60.0) < 1e-6);

  /* Disabled and empty lists do not move selection or emit selection events. */
  wy_style disabled_style = list_style;
  disabled_style.left.value = 200.0f;
  const wy_component disabled = CreateType(ctx, WY_TYPE_LIST, root, &disabled_style);
  wy_value small_count = wy_value_i64(3);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, disabled, WY_ACTION_SET_ITEM_COUNT, &small_count, 1, nullptr),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, disabled, WY_PROP_SELECTED_INDEX, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, disabled, WY_PROP_ENABLED, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, disabled, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  const int before_selection_events = selection_events.total;
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  key(WY_KEY_DOWN);
  wy_value disabled_selected = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, disabled, WY_PROP_SELECTED_INDEX, &disabled_selected),
                   WY_OK);
  WY_TEST_CHECK_EQ(disabled_selected.i64, 1);

  const wy_component empty = CreateType(ctx, WY_TYPE_LIST, root, &disabled_style);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, empty, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  key(WY_KEY_DOWN);
  wy_value empty_selected = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, empty, WY_PROP_SELECTED_INDEX, &empty_selected), WY_OK);
  WY_TEST_CHECK_EQ(empty_selected.i64, -1);
  WY_TEST_CHECK_EQ(selection_events.total, before_selection_events);

  /* Variable-height provider lists use real row heights for page stepping and
   * reveal offsets. */
  wy_style variable_style = list_style;
  variable_style.left.value = 10.0f;
  variable_style.top.value = 110.0f;
  const wy_component variable = CreateType(ctx, WY_TYPE_LIST, root, &variable_style);
  wy_data_provider provider = {};
  provider.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
  provider.count = VariableProviderCount;
  provider.item = VariableProviderItem;
  WY_TEST_CHECK_EQ(wy_component_set_data_provider(ctx, variable, &provider), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, variable, WY_PROP_VARIABLE_HEIGHT, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, variable, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  auto variable_selected = [&]() {
    wy_value value = wy_value_none();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, variable, WY_PROP_SELECTED_INDEX, &value), WY_OK);
    return value.i64;
  };
  auto variable_offset = [&]() {
    wy_value value = wy_value_none();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, variable, WY_PROP_OFFSET, &value), WY_OK);
    return value.f64;
  };
  key(WY_KEY_PAGE_DOWN);
  WY_TEST_CHECK_EQ(variable_selected(), 2);
  WY_TEST_CHECK(std::fabs(variable_offset()) < 1e-6);
  key(WY_KEY_END);
  WY_TEST_CHECK_EQ(variable_selected(), 3);
  WY_TEST_CHECK(std::fabs(variable_offset() - 10.0) < 1e-6);
  key(WY_KEY_HOME);
  WY_TEST_CHECK_EQ(variable_selected(), 0);
  WY_TEST_CHECK(std::fabs(variable_offset()) < 1e-6);

  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, selection_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, item_sub), WY_OK);
  wy_context_destroy(ctx);
}

int32_t WY_CALL DisabledRowProviderCount(void* user, uint32_t* out_count) {
  (void)user;
  *out_count = 3;
  return WY_OK;
}

int32_t WY_CALL DisabledRowProviderItem(void* user, uint32_t index, wy_data_item* out) {
  (void)user;
  if (index == 1) {
    out->flags = WY_DATA_ITEM_FLAG_DISABLED;
  }
  out->height = 20.0f;
  return WY_OK;
}

int32_t WY_CALL MixedDisabledProviderCount(void* user, uint32_t* out_count) {
  (void)user;
  *out_count = 6;
  return WY_OK;
}

int32_t WY_CALL MixedDisabledProviderItem(void* user, uint32_t index, wy_data_item* out) {
  (void)user;
  if (index == 0 || index == 2 || index == 5) {
    out->flags = WY_DATA_ITEM_FLAG_DISABLED;
  }
  out->height = 20.0f;
  return WY_OK;
}

int32_t WY_CALL VariableDisabledProviderCount(void* user, uint32_t* out_count) {
  (void)user;
  *out_count = 4;
  return WY_OK;
}

int32_t WY_CALL VariableDisabledProviderItem(void* user, uint32_t index, wy_data_item* out) {
  (void)user;
  static const float heights[4] = {20.0f, 40.0f, 30.0f, 50.0f};
  if (index == 0 || index == 2) {
    out->flags = WY_DATA_ITEM_FLAG_DISABLED;
  }
  out->height = heights[index < 4 ? index : 0];
  return WY_OK;
}

int32_t WY_CALL AllDisabledProviderCount(void* user, uint32_t* out_count) {
  (void)user;
  *out_count = 3;
  return WY_OK;
}

int32_t WY_CALL AllDisabledProviderItem(void* user, uint32_t index, wy_data_item* out) {
  (void)user;
  (void)index;
  out->flags = WY_DATA_ITEM_FLAG_DISABLED;
  out->height = 20.0f;
  return WY_OK;
}

void TestListHostStateStylesCompatibility() {
  wy_context* ctx = MakeContext(300, 260);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style list_style = {};
  wy_style_init(&list_style, sizeof(list_style));
  list_style.position = WY_POSITION_ABSOLUTE;
  list_style.left.kind = WY_LENGTH_PX;
  list_style.left.value = 10.0f;
  list_style.top.kind = WY_LENGTH_PX;
  list_style.top.value = 10.0f;
  list_style.width.kind = WY_LENGTH_PX;
  list_style.width.value = 180.0f;
  list_style.height.kind = WY_LENGTH_PX;
  list_style.height.value = 100.0f;
  const wy_component list = CreateType(ctx, WY_TYPE_LIST, root, &list_style);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, list, WY_PROP_ITEM_HEIGHT, 20.0), WY_OK);
  wy_value count = wy_value_i64(6);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_SET_ITEM_COUNT, &count, 1, nullptr),
                   WY_OK);
  auto make_style = [&](wy_color color) {
    wy_style style = list_style;
    style.background = color;
    return style;
  };
  const wy_style normal_style = make_style(wy_color{10, 10, 10, 255});
  const wy_style hover_style = make_style(wy_color{20, 20, 20, 255});
  const wy_style pressed_style = make_style(wy_color{30, 30, 30, 255});
  const wy_style focus_style = make_style(wy_color{40, 40, 40, 255});
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, list, WY_STYLE_STATE_NORMAL, &normal_style),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, list, WY_STYLE_STATE_HOVER, &hover_style),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, list, WY_STYLE_STATE_PRESSED, &pressed_style),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, list, WY_STYLE_STATE_FOCUS, &focus_style),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  auto host_background = [&]() { return wenyi::FindNode(ctx, list)->style.background; };
  auto row_background = [&](int64_t index) {
    auto* host = wenyi::FindNode(ctx, list);
    auto* data =
        host != nullptr && host->extras != nullptr ? host->extras->component.get() : nullptr;
    WY_TEST_CHECK(data != nullptr);
    if (data == nullptr || index < data->first_materialized || index > data->last_materialized) {
      return wy_color{0, 0, 0, 0};
    }
    const size_t slot = static_cast<size_t>(index - data->first_materialized);
    WY_TEST_CHECK(slot < data->item_nodes.size());
    auto* row = wenyi::FindNode(ctx, data->item_nodes[slot]);
    return row != nullptr ? row->style.background : wy_color{0, 0, 0, 0};
  };
  WY_TEST_CHECK_EQ(host_background().r, 10);
  WY_TEST_CHECK_EQ(row_background(0).a, 0);

  /* Default List keeps host hover/pressed/focus state styles. */
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 60.0f, 45.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(host_background().r, 20);
  WY_TEST_CHECK_EQ(row_background(1).a, 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 60.0f, 45.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(host_background().r, 30);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 60.0f, 45.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(host_background().r, 20);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 280.0f, 240.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(host_background().r, 10);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(host_background().r, 40);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_BLUR, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(host_background().r, 10);

  /* Opting into row recipes restores the host base style and applies state
   * styles to materialized rows instead. Toggling back restores host styles. */
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 60.0f, 45.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(host_background().r, 20);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, list, WY_PROP_ROW_STATE_STYLES, 1), WY_OK);
  WY_TEST_CHECK_EQ(host_background().a, 0);
  WY_TEST_CHECK_EQ(row_background(1).r, 20);
  WY_TEST_CHECK_EQ(row_background(0).r, 10);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, list, WY_PROP_ROW_STATE_STYLES, 0), WY_OK);
  WY_TEST_CHECK_EQ(host_background().r, 20);
  WY_TEST_CHECK_EQ(row_background(1).a, 0);
  wy_context_destroy(ctx);
}

void TestListKeyboardSelectionSkipsDisabledRows() {
  wy_context* ctx = MakeContext(320, 340);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  auto make_list_style = [](float top) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.position = WY_POSITION_ABSOLUTE;
    style.left.kind = WY_LENGTH_PX;
    style.left.value = 10.0f;
    style.top.kind = WY_LENGTH_PX;
    style.top.value = top;
    style.width.kind = WY_LENGTH_PX;
    style.width.value = 180.0f;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = 100.0f;
    return style;
  };
  auto key = [&](int32_t key_code) {
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, key_code, 0), WY_OK);
  };
  auto selected_index = [&](wy_component component) {
    wy_value value = wy_value_none();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, component, WY_PROP_SELECTED_INDEX, &value), WY_OK);
    return value.i64;
  };
  auto list_offset = [&](wy_component component) {
    wy_value value = wy_value_none();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, component, WY_PROP_OFFSET, &value), WY_OK);
    return value.f64;
  };
  wy_style list_style = make_list_style(10.0f);
  const wy_component list = CreateType(ctx, WY_TYPE_LIST, root, &list_style);
  wy_data_provider provider = {};
  provider.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
  provider.count = MixedDisabledProviderCount;
  provider.item = MixedDisabledProviderItem;
  WY_TEST_CHECK_EQ(wy_component_set_data_provider(ctx, list, &provider), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, list, WY_PROP_ITEM_HEIGHT, 20.0), WY_OK);
  EventCounter selection_events;
  wy_subscription selection_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, list, WY_EVENT_SELECTION_CHANGED, CountEvent,
                                                &selection_events, &selection_sub),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  key(WY_KEY_DOWN);
  WY_TEST_CHECK_EQ(selected_index(list), 1);
  key(WY_KEY_DOWN);
  WY_TEST_CHECK_EQ(selected_index(list), 3);
  key(WY_KEY_DOWN);
  WY_TEST_CHECK_EQ(selected_index(list), 4);
  key(WY_KEY_DOWN);
  WY_TEST_CHECK_EQ(selected_index(list), 4);
  key(WY_KEY_UP);
  WY_TEST_CHECK_EQ(selected_index(list), 3);
  key(WY_KEY_UP);
  WY_TEST_CHECK_EQ(selected_index(list), 1);
  key(WY_KEY_UP);
  WY_TEST_CHECK_EQ(selected_index(list), 1);
  key(WY_KEY_END);
  WY_TEST_CHECK_EQ(selected_index(list), 4);
  key(WY_KEY_HOME);
  WY_TEST_CHECK_EQ(selected_index(list), 1);
  key(WY_KEY_PAGE_DOWN);
  WY_TEST_CHECK_EQ(selected_index(list), 4);
  key(WY_KEY_PAGE_UP);
  WY_TEST_CHECK_EQ(selected_index(list), 1);
  WY_TEST_CHECK_EQ(selection_events.total, 9);

  /* Variable-height rows skip disabled rows and reveal the real row offset. */
  wy_style variable_style = make_list_style(140.0f);
  const wy_component variable = CreateType(ctx, WY_TYPE_LIST, root, &variable_style);
  wy_data_provider variable_provider = {};
  variable_provider.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
  variable_provider.count = VariableDisabledProviderCount;
  variable_provider.item = VariableDisabledProviderItem;
  WY_TEST_CHECK_EQ(wy_component_set_data_provider(ctx, variable, &variable_provider), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, variable, WY_PROP_VARIABLE_HEIGHT, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, variable, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  key(WY_KEY_HOME);
  WY_TEST_CHECK_EQ(selected_index(variable), 1);
  WY_TEST_CHECK(std::fabs(list_offset(variable)) < 1e-6);
  key(WY_KEY_PAGE_DOWN);
  WY_TEST_CHECK_EQ(selected_index(variable), 3);
  WY_TEST_CHECK(std::fabs(list_offset(variable) - 40.0) < 1e-6);
  key(WY_KEY_PAGE_UP);
  WY_TEST_CHECK_EQ(selected_index(variable), 1);
  WY_TEST_CHECK(std::fabs(list_offset(variable) - 20.0) < 1e-6);
  key(WY_KEY_END);
  WY_TEST_CHECK_EQ(selected_index(variable), 3);
  WY_TEST_CHECK(std::fabs(list_offset(variable) - 40.0) < 1e-6);
  key(WY_KEY_UP);
  WY_TEST_CHECK_EQ(selected_index(variable), 1);
  key(WY_KEY_DOWN);
  WY_TEST_CHECK_EQ(selected_index(variable), 3);

  /* An all-disabled provider list never changes selection or emits events. */
  wy_style all_disabled_style = make_list_style(260.0f);
  const wy_component all_disabled = CreateType(ctx, WY_TYPE_LIST, root, &all_disabled_style);
  wy_data_provider all_disabled_provider = {};
  all_disabled_provider.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
  all_disabled_provider.count = AllDisabledProviderCount;
  all_disabled_provider.item = AllDisabledProviderItem;
  WY_TEST_CHECK_EQ(wy_component_set_data_provider(ctx, all_disabled, &all_disabled_provider),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, all_disabled, WY_PROP_ITEM_HEIGHT, 20.0), WY_OK);
  EventCounter disabled_events;
  wy_subscription disabled_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, all_disabled, WY_EVENT_SELECTION_CHANGED,
                                                CountEvent, &disabled_events, &disabled_sub),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, all_disabled, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                   WY_OK);
  key(WY_KEY_UP);
  key(WY_KEY_DOWN);
  key(WY_KEY_HOME);
  key(WY_KEY_END);
  key(WY_KEY_PAGE_UP);
  key(WY_KEY_PAGE_DOWN);
  WY_TEST_CHECK_EQ(selected_index(all_disabled), -1);
  WY_TEST_CHECK_EQ(disabled_events.total, 0);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, disabled_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, selection_sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestListRowStateStyles() {
  wy_context* ctx = MakeContext(260, 340);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  auto make_style = [](wy_color color, float radius) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.background = color;
    for (int corner = 0; corner < 4; ++corner) {
      style.border_radius[corner] = radius;
    }
    return style;
  };
  const wy_style normal_style = make_style(wy_color{12, 34, 56, 255}, 1.0f);
  const wy_style hover_style = make_style(wy_color{20, 130, 140, 255}, 2.0f);
  const wy_style pressed_style = make_style(wy_color{50, 60, 70, 255}, 3.0f);
  const wy_style selected_style = make_style(wy_color{80, 90, 100, 255}, 4.0f);
  const wy_style disabled_style = make_style(wy_color{110, 120, 130, 255}, 5.0f);
  wy_style focus_style = make_style(wy_color{140, 150, 160, 255}, 6.0f);
  focus_style.border_color = wy_color{250, 0, 250, 255};
  for (int corner = 0; corner < 4; ++corner) {
    focus_style.border_width[corner] = 2.0f;
  }
  auto set_states = [&](wy_component list) {
    WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, list, WY_STYLE_STATE_NORMAL, &normal_style),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, list, WY_STYLE_STATE_HOVER, &hover_style),
                     WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_set_state_style(ctx, list, WY_STYLE_STATE_PRESSED, &pressed_style), WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_set_state_style(ctx, list, WY_STYLE_STATE_SELECTED, &selected_style), WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_set_state_style(ctx, list, WY_STYLE_STATE_DISABLED, &disabled_style), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, list, WY_STYLE_STATE_FOCUS, &focus_style),
                     WY_OK);
  };
  wy_style list_style = {};
  wy_style_init(&list_style, sizeof(list_style));
  list_style.position = WY_POSITION_ABSOLUTE;
  list_style.left.kind = WY_LENGTH_PX;
  list_style.left.value = 10.0f;
  list_style.top.kind = WY_LENGTH_PX;
  list_style.top.value = 10.0f;
  list_style.width.kind = WY_LENGTH_PX;
  list_style.width.value = 180.0f;
  list_style.height.kind = WY_LENGTH_PX;
  list_style.height.value = 100.0f;
  const wy_component list = CreateType(ctx, WY_TYPE_LIST, root, &list_style);
  WY_TEST_CHECK(list != 0);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, list, WY_PROP_ITEM_HEIGHT, 20.0), WY_OK);
  wy_value item_count = wy_value_i64(8);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, list, WY_ACTION_SET_ITEM_COUNT, &item_count, 1, nullptr), WY_OK);
  set_states(list);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, list, WY_PROP_ROW_STATE_STYLES, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  auto row_node = [&](wy_component target, int64_t content_index) -> wenyi::Node* {
    wenyi::Node* host = wenyi::FindNode(ctx, target);
    if (host == nullptr || host->extras == nullptr || host->extras->component == nullptr) {
      return nullptr;
    }
    wenyi::ComponentData* data = host->extras->component.get();
    if (data->first_materialized < 0) {
      return nullptr;
    }
    const int64_t slot = content_index - data->first_materialized;
    if (slot < 0 || static_cast<size_t>(slot) >= data->item_nodes.size()) {
      return nullptr;
    }
    return wenyi::FindNode(ctx, data->item_nodes[static_cast<size_t>(slot)]);
  };
  auto check_row = [&](wy_component target, int64_t content_index, wy_color color, float radius) {
    wenyi::Node* row = row_node(target, content_index);
    WY_TEST_CHECK(row != nullptr);
    if (row == nullptr) {
      return;
    }
    WY_TEST_CHECK(row->style.background.r == color.r && row->style.background.g == color.g &&
                  row->style.background.b == color.b && row->style.background.a == color.a);
    WY_TEST_CHECK(std::fabs(row->style.border_radius[0] - radius) < 0.01f);
  };

  const wy_color list_background = wenyi::FindNode(ctx, list)->style.background;
  check_row(list, 0, normal_style.background, 1.0f);
  check_row(list, 2, normal_style.background, 1.0f);

  /* Hover and press update only the row under the pointer, never the host. */
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 50.0f, 60.0f, 0), WY_OK);
  check_row(list, 2, hover_style.background, 2.0f);
  check_row(list, 1, normal_style.background, 1.0f);
  const wy_color host_after_hover = wenyi::FindNode(ctx, list)->style.background;
  WY_TEST_CHECK(host_after_hover.r == list_background.r &&
                host_after_hover.g == list_background.g &&
                host_after_hover.b == list_background.b && host_after_hover.a == list_background.a);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 50.0f, 60.0f, 1), WY_OK);
  check_row(list, 2, pressed_style.background, 3.0f);
  check_row(list, 1, normal_style.background, 1.0f);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 50.0f, 60.0f, 1), WY_OK);
  wy_value selected = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, list, WY_PROP_SELECTED_INDEX, &selected), WY_OK);
  WY_TEST_CHECK_EQ(selected.i64, 2);
  check_row(list, 2, selected_style.background, 4.0f);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, list, WY_PROP_SELECTED_INDEX, -1), WY_OK);
  check_row(list, 2, hover_style.background, 2.0f);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 50.0f, 40.0f, 0), WY_OK);
  check_row(list, 1, hover_style.background, 2.0f);
  check_row(list, 2, normal_style.background, 1.0f);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 5.0f, 5.0f, 0), WY_OK);
  check_row(list, 1, normal_style.background, 1.0f);

  /* Scrolling clears stale hover state before new rows materialize. */
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 50.0f, 60.0f, 0), WY_OK);
  check_row(list, 2, hover_style.background, 2.0f);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, list, WY_PROP_OFFSET, 20.0), WY_OK);
  check_row(list, 2, normal_style.background, 1.0f);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, list, WY_PROP_OFFSET, 0.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  /* Selected rows use the selected row recipe and keep precedence over hover. */
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, list, WY_PROP_SELECTED_INDEX, 2), WY_OK);
  check_row(list, 2, selected_style.background, 4.0f);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 50.0f, 60.0f, 0), WY_OK);
  check_row(list, 2, selected_style.background, 4.0f);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, list, WY_PROP_SELECTED_INDEX, -1), WY_OK);
  check_row(list, 2, hover_style.background, 2.0f);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 5.0f, 5.0f, 0), WY_OK);

  /* Focus layers over the selected row without clearing the Selected recipe:
   * the selected fill stays visible and the focus border is painted on top. */
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, list, WY_PROP_SELECTED_INDEX, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  check_row(list, 1, selected_style.background, 4.0f);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  wenyi::Node* focused_row = row_node(list, 1);
  WY_TEST_CHECK(focused_row != nullptr);
  if (focused_row != nullptr) {
    WY_TEST_CHECK(focused_row->style.background.r == selected_style.background.r &&
                  focused_row->style.background.g == selected_style.background.g &&
                  focused_row->style.background.b == selected_style.background.b &&
                  focused_row->style.background.a == selected_style.background.a);
    WY_TEST_CHECK(focused_row->style.border_color.r == focus_style.border_color.r &&
                  focused_row->style.border_color.g == focus_style.border_color.g &&
                  focused_row->style.border_color.b == focus_style.border_color.b);
    WY_TEST_CHECK(std::fabs(focused_row->style.border_width[0] - 2.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(focused_row->style.border_radius[0] - 6.0f) < 0.01f);
  }
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_BLUR, nullptr, 0, nullptr), WY_OK);
  check_row(list, 1, selected_style.background, 4.0f);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, list, WY_PROP_SELECTED_INDEX, -1), WY_OK);

  /* Provider-disabled rows use the disabled recipe, ignore hover/press and do
   * not change selection on click. */
  wy_style provider_style = list_style;
  provider_style.top.value = 140.0f;
  provider_style.height.value = 60.0f;
  const wy_component provider_list = CreateType(ctx, WY_TYPE_LIST, root, &provider_style);
  wy_data_provider provider = {};
  provider.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
  provider.count = DisabledRowProviderCount;
  provider.item = DisabledRowProviderItem;
  WY_TEST_CHECK_EQ(wy_component_set_data_provider(ctx, provider_list, &provider), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, provider_list, WY_PROP_ITEM_HEIGHT, 20.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, provider_list, WY_PROP_FOCUSABLE, 1), WY_OK);
  set_states(provider_list);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, provider_list, WY_PROP_ROW_STATE_STYLES, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  check_row(provider_list, 0, normal_style.background, 1.0f);
  check_row(provider_list, 1, disabled_style.background, 5.0f);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 50.0f, 170.0f, 0), WY_OK);
  check_row(provider_list, 1, disabled_style.background, 5.0f);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 50.0f, 170.0f, 1), WY_OK);
  check_row(provider_list, 1, disabled_style.background, 5.0f);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 50.0f, 170.0f, 1), WY_OK);
  check_row(provider_list, 1, disabled_style.background, 5.0f);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, provider_list, WY_PROP_SELECTED_INDEX, &selected), WY_OK);
  WY_TEST_CHECK_EQ(selected.i64, -1);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 50.0f, 150.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 50.0f, 150.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 50.0f, 150.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, provider_list, WY_PROP_SELECTED_INDEX, &selected), WY_OK);
  WY_TEST_CHECK_EQ(selected.i64, 0);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, provider_list, WY_PROP_ENABLED, 0), WY_OK);
  check_row(provider_list, 0, disabled_style.background, 5.0f);
  wy_context_destroy(ctx);
}

void TestLayoutChangedEvents() {
  wy_context* ctx = MakeContext(240, 180);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  auto same_rect = [](const wy_rect& a, const wy_rect& b) {
    return std::fabs(a.x - b.x) < 1e-3f && std::fabs(a.y - b.y) < 1e-3f &&
           std::fabs(a.w - b.w) < 1e-3f && std::fabs(a.h - b.h) < 1e-3f;
  };
  wy_style target_style = {};
  wy_style_init(&target_style, sizeof(target_style));
  target_style.position = WY_POSITION_ABSOLUTE;
  target_style.left.kind = WY_LENGTH_PX;
  target_style.left.value = 10.0f;
  target_style.top.kind = WY_LENGTH_PX;
  target_style.top.value = 10.0f;
  target_style.width.kind = WY_LENGTH_PX;
  target_style.width.value = 80.0f;
  target_style.height.kind = WY_LENGTH_PX;
  target_style.height.value = 30.0f;
  const wy_component target = CreateType(ctx, WY_TYPE_BUTTON, root, &target_style);
  wy_style sibling_style = target_style;
  sibling_style.left.value = 120.0f;
  sibling_style.width.value = 40.0f;
  const wy_component sibling = CreateType(ctx, WY_TYPE_CONTAINER, root, &sibling_style);
  WY_TEST_CHECK(target != 0 && sibling != 0);

  EventCounter events;
  wy_subscription sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe_event(ctx, target, WY_EVENT_LAYOUT_CHANGED, CountEvent, &events, &sub),
      WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(events.total, 1);
  WY_TEST_CHECK_EQ(events.last_event, static_cast<uint32_t>(WY_EVENT_LAYOUT_CHANGED));
  WY_TEST_CHECK(same_rect(events.last_rect, wy_node_get_layout(ctx, target)));
  WY_TEST_CHECK(same_rect(events.last_rect, wy_rect{10.0f, 10.0f, 80.0f, 30.0f}));

  /* Forced commits and sibling-only layout passes do not re-emit for an
   * unchanged rect. */
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(events.total, 1);
  wy_style wider_sibling = sibling_style;
  wider_sibling.width.value = 70.0f;
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, sibling, &wider_sibling), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(events.total, 1);

  wy_style wider_target = target_style;
  wider_target.width.value = 100.0f;
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, target, &wider_target), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(events.total, 2);
  WY_TEST_CHECK(std::fabs(events.last_rect.w - 100.0f) < 1e-3f);

  /* Window resize reflows percent-sized geometry and reports the new rect. */
  wy_style percent_style = {};
  wy_style_init(&percent_style, sizeof(percent_style));
  percent_style.position = WY_POSITION_ABSOLUTE;
  percent_style.left.kind = WY_LENGTH_PX;
  percent_style.left.value = 0.0f;
  percent_style.top.kind = WY_LENGTH_PX;
  percent_style.top.value = 60.0f;
  percent_style.width.kind = WY_LENGTH_PERCENT;
  percent_style.width.value = 50.0f;
  percent_style.height.kind = WY_LENGTH_PX;
  percent_style.height.value = 10.0f;
  const wy_component percentile = CreateType(ctx, WY_TYPE_CONTAINER, root, &percent_style);
  EventCounter resize_events;
  wy_subscription resize_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, percentile, WY_EVENT_LAYOUT_CHANGED,
                                                CountEvent, &resize_events, &resize_sub),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(resize_events.total, 1);
  WY_TEST_CHECK(std::fabs(resize_events.last_rect.w - 120.0f) < 1e-3f);
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 320, 180, 320, 180, 1.0f), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(resize_events.total, 2);
  WY_TEST_CHECK(std::fabs(resize_events.last_rect.w - 160.0f) < 1e-3f);

  /* Scrolling an ancestor shifts descendant rects and emits only on change. */
  wy_style viewport_style = {};
  wy_style_init(&viewport_style, sizeof(viewport_style));
  viewport_style.position = WY_POSITION_ABSOLUTE;
  viewport_style.left.kind = WY_LENGTH_PX;
  viewport_style.left.value = 0.0f;
  viewport_style.top.kind = WY_LENGTH_PX;
  viewport_style.top.value = 90.0f;
  viewport_style.width.kind = WY_LENGTH_PX;
  viewport_style.width.value = 100.0f;
  viewport_style.height.kind = WY_LENGTH_PX;
  viewport_style.height.value = 50.0f;
  const wy_component area = CreateType(ctx, WY_TYPE_SCROLL_AREA, root, &viewport_style);
  wy_style content_style = {};
  wy_style_init(&content_style, sizeof(content_style));
  content_style.position = WY_POSITION_ABSOLUTE;
  content_style.left.kind = WY_LENGTH_PX;
  content_style.left.value = 0.0f;
  content_style.top.kind = WY_LENGTH_PX;
  content_style.top.value = 0.0f;
  content_style.width.kind = WY_LENGTH_PX;
  content_style.width.value = 100.0f;
  content_style.height.kind = WY_LENGTH_PX;
  content_style.height.value = 200.0f;
  const wy_component child = CreateType(ctx, WY_TYPE_CONTAINER, area, &content_style);
  EventCounter scroll_events;
  wy_subscription scroll_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, child, WY_EVENT_LAYOUT_CHANGED, CountEvent,
                                                &scroll_events, &scroll_sub),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(scroll_events.total, 1);
  const wy_rect before_scroll = wy_node_get_layout(ctx, child);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, area, WY_PROP_OFFSET, 40.0), WY_OK);
  WY_TEST_CHECK_EQ(scroll_events.total, 2);
  WY_TEST_CHECK(same_rect(scroll_events.last_rect, wy_node_get_layout(ctx, child)));
  WY_TEST_CHECK(std::fabs(scroll_events.last_rect.y - (before_scroll.y - 40.0f)) < 1e-3f);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, area, WY_PROP_OFFSET, 40.0), WY_OK);
  WY_TEST_CHECK_EQ(scroll_events.total, 2);

  /* Destroyed/detached nodes emit nothing further and leave no stale entries. */
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, child), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, area, WY_PROP_OFFSET, 0.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(scroll_events.total, 2);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, resize_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, scroll_sub), WY_ERR_NOT_FOUND);
  wy_context_destroy(ctx);
}

void TestReentrantLayoutChangedDispatch() {
  wy_context* ctx = MakeContext(280, 220);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style area_style = {};
  wy_style_init(&area_style, sizeof(area_style));
  area_style.position = WY_POSITION_ABSOLUTE;
  area_style.left.kind = WY_LENGTH_PX;
  area_style.left.value = 10.0f;
  area_style.top.kind = WY_LENGTH_PX;
  area_style.top.value = 10.0f;
  area_style.width.kind = WY_LENGTH_PX;
  area_style.width.value = 100.0f;
  area_style.height.kind = WY_LENGTH_PX;
  area_style.height.value = 60.0f;
  const wy_component area = CreateType(ctx, WY_TYPE_SCROLL_AREA, root, &area_style);
  wy_style moving_style = {};
  wy_style_init(&moving_style, sizeof(moving_style));
  moving_style.position = WY_POSITION_ABSOLUTE;
  moving_style.left.kind = WY_LENGTH_PX;
  moving_style.left.value = 0.0f;
  moving_style.top.kind = WY_LENGTH_PX;
  moving_style.top.value = 0.0f;
  moving_style.width.kind = WY_LENGTH_PX;
  moving_style.width.value = 100.0f;
  moving_style.height.kind = WY_LENGTH_PX;
  moving_style.height.value = 200.0f;
  const wy_component moving = CreateType(ctx, WY_TYPE_CONTAINER, area, &moving_style);
  wy_style other_style = {};
  wy_style_init(&other_style, sizeof(other_style));
  other_style.position = WY_POSITION_ABSOLUTE;
  other_style.left.kind = WY_LENGTH_PX;
  other_style.left.value = 150.0f;
  other_style.top.kind = WY_LENGTH_PX;
  other_style.top.value = 10.0f;
  other_style.width.kind = WY_LENGTH_PX;
  other_style.width.value = 80.0f;
  other_style.height.kind = WY_LENGTH_PX;
  other_style.height.value = 30.0f;
  const wy_component other = CreateType(ctx, WY_TYPE_BUTTON, root, &other_style);
  ReentrantLayoutState state;
  state.ctx = ctx;
  state.area = area;
  state.other = other;
  state.moving = moving;
  wy_subscription other_sub = 0;
  wy_subscription moving_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, other, WY_EVENT_LAYOUT_CHANGED,
                                                ReentrantLayoutCallback, &state, &other_sub),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, moving, WY_EVENT_LAYOUT_CHANGED,
                                                ReentrantLayoutCallback, &state, &moving_sub),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(state.other_events, 1);
  WY_TEST_CHECK_EQ(state.moving_events, 1);
  const wy_rect moving_before = wy_node_get_layout(ctx, moving);

  /* A layout callback mutates a transform and scroll offset, causing both
   * style and scroll paths to re-enter SyncComponentLayoutEvents while the
   * outer dispatch is still iterating. The nested pass must report the moved
   * child once and the outer pass must finish without invalidation or
   * duplicate events. */
  wy_style wider_other = other_style;
  wider_other.width.value = 92.0f;
  state.transform_style = wider_other;
  state.transform_style.transform[4] = 5.0f;
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, other, &wider_other), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(state.triggered);
  WY_TEST_CHECK_EQ(state.style_status, WY_OK);
  WY_TEST_CHECK_EQ(state.scroll_status, WY_OK);
  WY_TEST_CHECK_EQ(state.other_events, 2);
  WY_TEST_CHECK_EQ(state.moving_events, 2);
  wy_value offset = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, area, WY_PROP_OFFSET, &offset), WY_OK);
  WY_TEST_CHECK(std::fabs(offset.f64 - 20.0) < 1e-6);
  const wy_rect moving_after = wy_node_get_layout(ctx, moving);
  WY_TEST_CHECK(std::fabs((moving_before.y - moving_after.y) - 20.0f) < 0.01f);
  const wenyi::Node* other_node = wenyi::FindNode(ctx, other);
  WY_TEST_CHECK(other_node != nullptr && std::fabs(other_node->style.transform[4] - 5.0f) < 0.01f);

  /* Additional forced commits keep the final reported rects stable. */
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(state.other_events, 2);
  WY_TEST_CHECK_EQ(state.moving_events, 2);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, other_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, moving_sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestTooltipWrappingAndClamping() {
  wy_context* ctx = MakeContext(200, 100);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style anchor_style = {};
  wy_style_init(&anchor_style, sizeof(anchor_style));
  anchor_style.position = WY_POSITION_ABSOLUTE;
  anchor_style.left.kind = WY_LENGTH_PX;
  anchor_style.left.value = 150.0f;
  anchor_style.top.kind = WY_LENGTH_PX;
  anchor_style.top.value = 70.0f;
  anchor_style.width.kind = WY_LENGTH_PX;
  anchor_style.width.value = 30.0f;
  anchor_style.height.kind = WY_LENGTH_PX;
  anchor_style.height.value = 20.0f;
  const wy_component anchor = CreateType(ctx, WY_TYPE_CONTAINER, root, &anchor_style);
  const wy_component tooltip = CreateType(ctx, WY_TYPE_TOOLTIP, root);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, tooltip, WY_PROP_ANCHOR, anchor), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, tooltip, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, tooltip, WY_PROP_TEXT, "Hi", 2), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_rect rect = wy_node_get_layout(ctx, tooltip);
  WY_TEST_CHECK(rect.w > 0.0f && rect.w < 60.0f);
  WY_TEST_CHECK(rect.h > 0.0f && rect.h <= 24.0f);
  WY_TEST_CHECK(rect.x >= -0.01f && rect.y >= -0.01f && rect.x + rect.w <= 200.01f &&
                rect.y + rect.h <= 100.01f);
  const wy_rect short_rect = rect;
  auto inside_viewport = [](const wy_rect& r, float width, float height) {
    return r.x >= -0.01f && r.y >= -0.01f && r.x + r.w <= width + 0.01f &&
           r.y + r.h <= height + 0.01f;
  };

  /* Long single word wraps with character breaking instead of overflowing. */
  auto text_wrap = [&]() {
    wy_value value = wy_value_none();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, tooltip, WY_PROP_TEXT_WRAP, &value), WY_OK);
    return value.i64;
  };
  const std::string long_word(80, 'W');
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, tooltip, WY_PROP_TEXT, long_word.data(),
                                        static_cast<uint32_t>(long_word.size())),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  rect = wy_node_get_layout(ctx, tooltip);
  WY_TEST_CHECK(rect.w <= 200.01f && rect.h > short_rect.h + 1.0f);
  WY_TEST_CHECK(inside_viewport(rect, 200.0f, 100.0f));
  WY_TEST_CHECK_EQ(text_wrap(), 2);

  /* CJK text wraps and grows tooltip height while remaining inside bounds. */
  std::string cjk;
  for (int index = 0; index < 20; ++index) {
    cjk += "\xE4\xBD\xA0\xE5\xA5\xBD";
  }
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, tooltip, WY_PROP_TEXT, cjk.data(),
                                        static_cast<uint32_t>(cjk.size())),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  rect = wy_node_get_layout(ctx, tooltip);
  WY_TEST_CHECK(rect.w <= 200.01f && rect.h > short_rect.h + 1.0f);
  WY_TEST_CHECK(inside_viewport(rect, 200.0f, 100.0f));

  /* Explicit max_width constrains wrapping to a configurable width. */
  wy_style constrained = {};
  wy_style_init(&constrained, sizeof(constrained));
  constrained.max_width.kind = WY_LENGTH_PX;
  constrained.max_width.value = 80.0f;
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, tooltip, &constrained), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, tooltip, WY_PROP_TEXT, long_word.data(),
                                        static_cast<uint32_t>(long_word.size())),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  rect = wy_node_get_layout(ctx, tooltip);
  WY_TEST_CHECK(rect.w <= 80.01f && rect.h > short_rect.h + 1.0f);
  WY_TEST_CHECK(inside_viewport(rect, 200.0f, 100.0f));

  /* The wrapping option is configurable through WY_PROP_TEXT_WRAP. */
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, tooltip, WY_PROP_TEXT, "Hi", 2), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, tooltip, WY_PROP_TEXT_WRAP, 0), WY_OK);
  WY_TEST_CHECK_EQ(text_wrap(), 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_node_get_layout(ctx, tooltip).h <= 24.0f);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, tooltip, WY_PROP_TEXT_WRAP, 2), WY_OK);
  wy_context_destroy(ctx);

  /* Narrow viewport: wrapped height grows then clamps inside the viewport. */
  ctx = MakeContext(80, 120);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component narrow_root = wy_context_root(ctx);
  wy_style narrow_anchor = anchor_style;
  narrow_anchor.left.value = 40.0f;
  narrow_anchor.top.value = 50.0f;
  narrow_anchor.width.value = 20.0f;
  narrow_anchor.height.value = 20.0f;
  const wy_component narrow_target =
      CreateType(ctx, WY_TYPE_CONTAINER, narrow_root, &narrow_anchor);
  const wy_component narrow_tooltip = CreateType(ctx, WY_TYPE_TOOLTIP, narrow_root);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, narrow_tooltip, WY_PROP_ANCHOR, narrow_target),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, narrow_tooltip, WY_ACTION_SHOW, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, narrow_tooltip, WY_PROP_TEXT, long_word.data(),
                                        static_cast<uint32_t>(long_word.size())),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  rect = wy_node_get_layout(ctx, narrow_tooltip);
  WY_TEST_CHECK(rect.w > 0.0f && rect.w <= 80.01f);
  WY_TEST_CHECK(rect.h > 20.0f && rect.h <= 120.01f);
  WY_TEST_CHECK(inside_viewport(rect, 80.0f, 120.0f));
  wy_context_destroy(ctx);
}

void TestPopupGenericOverlayHost() {
  wy_context* ctx = MakeContext(320, 200);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  auto make_abs = [](float x, float y, float w, float h) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.position = WY_POSITION_ABSOLUTE;
    style.left.kind = WY_LENGTH_PX;
    style.left.value = x;
    style.top.kind = WY_LENGTH_PX;
    style.top.value = y;
    style.width.kind = WY_LENGTH_PX;
    style.width.value = w;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = h;
    return style;
  };
  auto make_box = [](float w, float h) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.width.kind = WY_LENGTH_PX;
    style.width.value = w;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = h;
    return style;
  };
  auto focused = [&](wy_component component) {
    wy_value value = wy_value_none();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, component, WY_PROP_FOCUSED, &value), WY_OK);
    return value.u64 != 0;
  };
  auto inside_viewport = [](const wy_rect& r, float width, float height) {
    return r.x >= -0.01f && r.y >= -0.01f && r.x + r.w <= width + 0.01f &&
           r.y + r.h <= height + 0.01f;
  };
  const wy_style anchor_style = make_abs(260.0f, 150.0f, 40.0f, 20.0f);
  const wy_component anchor = CreateType(ctx, WY_TYPE_CONTAINER, root, &anchor_style);
  const wy_component popup = CreateType(ctx, WY_TYPE_POPUP, root);
  const wy_style content_style = make_box(120.0f, 60.0f);
  const wy_component content = CreateType(ctx, WY_TYPE_CONTAINER, popup, &content_style);
  WY_TEST_CHECK(content != 0);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_ANCHOR, anchor), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, popup, WY_PROP_OFFSET_X, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, popup, WY_PROP_OFFSET_Y, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_rect rect = wy_node_get_layout(ctx, popup);
  WY_TEST_CHECK(std::fabs(rect.w - 120.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(rect.h - 60.0f) < 0.01f);
  WY_TEST_CHECK(inside_viewport(rect, 320.0f, 200.0f));
  WY_TEST_CHECK(rect.y < 150.0f);
  WY_TEST_CHECK(std::fabs(rect.x - 200.0f) < 0.01f);

  WY_TEST_CHECK_EQ(
      wy_component_set_i64(ctx, popup, WY_PROP_PLACEMENT, WY_POPUP_PLACEMENT_RIGHT_START), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  rect = wy_node_get_layout(ctx, popup);
  WY_TEST_CHECK(inside_viewport(rect, 320.0f, 200.0f));
  WY_TEST_CHECK(rect.x < 260.0f);
  WY_TEST_CHECK_EQ(
      wy_component_set_i64(ctx, popup, WY_PROP_PLACEMENT, WY_POPUP_PLACEMENT_LEFT_START), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  rect = wy_node_get_layout(ctx, popup);
  WY_TEST_CHECK(inside_viewport(rect, 320.0f, 200.0f));
  WY_TEST_CHECK(std::fabs(rect.x - 136.0f) < 0.01f);

  wy_value point_args[2] = {wy_value_f64(300.0), wy_value_f64(180.0)};
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_OPEN_AT, point_args, 2, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  rect = wy_node_get_layout(ctx, popup);
  WY_TEST_CHECK(inside_viewport(rect, 320.0f, 200.0f));
  WY_TEST_CHECK(std::fabs(rect.x - 200.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(rect.y - 140.0f) < 0.01f);

  const wy_style trigger_style = make_abs(10.0f, 10.0f, 80.0f, 30.0f);
  const wy_component trigger = CreateType(ctx, WY_TYPE_BUTTON, root, &trigger_style);
  const wy_component popup2 = CreateType(ctx, WY_TYPE_POPUP, root);
  const wy_style button_style = make_box(80.0f, 24.0f);
  const wy_component inside1 = CreateType(ctx, WY_TYPE_BUTTON, popup2, &button_style);
  const wy_component inside2 = CreateType(ctx, WY_TYPE_BUTTON, popup2, &button_style);
  const wenyi::Node* popup_node = wenyi::FindNode(ctx, popup2);
  WY_TEST_CHECK(popup_node != nullptr && popup_node->a11y_role == WY_A11Y_ROLE_GROUP);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, popup2, WY_PROP_A11Y_ROLE, WY_A11Y_ROLE_DIALOG),
                   WY_OK);
  popup_node = wenyi::FindNode(ctx, popup2);
  WY_TEST_CHECK(popup_node != nullptr && popup_node->a11y_role == WY_A11Y_ROLE_DIALOG);
  EventCounter dismissed;
  wy_subscription dismissed_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, popup2, WY_EVENT_DISMISSED, CountEvent,
                                                &dismissed, &dismissed_sub),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup2, WY_PROP_ANCHOR, trigger), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup2, WY_PROP_CLOSE_ON_ESCAPE, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup2, WY_PROP_CLOSE_ON_BACKDROP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup2, WY_PROP_FOCUS_TRAP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup2, WY_PROP_RETURN_FOCUS, trigger), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, trigger, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(focused(trigger));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup2, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(focused(inside1));
  WY_TEST_CHECK(!focused(trigger));
  WY_TEST_CHECK_EQ(wy_context_focus_next(ctx, 1), WY_OK);
  WY_TEST_CHECK(focused(inside2));
  WY_TEST_CHECK_EQ(wy_context_focus_next(ctx, 1), WY_OK);
  WY_TEST_CHECK(focused(inside1));
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0), WY_OK);
  WY_TEST_CHECK(focused(trigger));
  wy_value open_value = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, popup2, WY_PROP_OPEN, &open_value), WY_OK);
  WY_TEST_CHECK_EQ(open_value.u64, 0u);
  WY_TEST_CHECK_EQ(dismissed.total, 1);

  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup2, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(focused(inside1));
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 5.0f, 5.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, popup2, WY_PROP_OPEN, &open_value), WY_OK);
  WY_TEST_CHECK_EQ(open_value.u64, 0u);
  WY_TEST_CHECK(focused(trigger));
  WY_TEST_CHECK_EQ(dismissed.total, 2);

  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup2, WY_PROP_CLOSE_ON_ESCAPE, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup2, WY_PROP_CLOSE_ON_BACKDROP, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup2, WY_PROP_FOCUS_TRAP, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup2, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, popup2, WY_PROP_OPEN, &open_value), WY_OK);
  WY_TEST_CHECK_EQ(open_value.u64, 1u);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, trigger, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(focused(trigger));
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 5.0f, 5.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, popup2, WY_PROP_OPEN, &open_value), WY_OK);
  WY_TEST_CHECK_EQ(open_value.u64, 1u);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup2, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(dismissed.total, 2);

  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup2, WY_PROP_MODAL, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup2, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(focused(inside1));
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 20.0f, 20.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, popup2, WY_PROP_OPEN, &open_value), WY_OK);
  WY_TEST_CHECK_EQ(open_value.u64, 1u);
  WY_TEST_CHECK(focused(inside1));
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, dismissed_sub), WY_OK);
  wy_context_destroy(ctx);

  wy_config dpi_config = {};
  wy_config_init(&dpi_config);
  dpi_config.width = 180;
  dpi_config.height = 120;
  dpi_config.content_scale = 2.0f;
  dpi_config.headless = 1;
  dpi_config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* dpi_ctx = wy_context_create(&dpi_config);
  WY_TEST_CHECK(dpi_ctx != nullptr);
  if (dpi_ctx != nullptr) {
    const wy_component dpi_root = wy_context_root(dpi_ctx);
    const wy_style dpi_anchor_style = make_abs(150.0f, 90.0f, 20.0f, 20.0f);
    const wy_component dpi_anchor =
        CreateType(dpi_ctx, WY_TYPE_CONTAINER, dpi_root, &dpi_anchor_style);
    const wy_component dpi_popup = CreateType(dpi_ctx, WY_TYPE_POPUP, dpi_root);
    const wy_style dpi_content_style = make_box(100.0f, 50.0f);
    CreateType(dpi_ctx, WY_TYPE_CONTAINER, dpi_popup, &dpi_content_style);
    WY_TEST_CHECK_EQ(wy_component_set_handle(dpi_ctx, dpi_popup, WY_PROP_ANCHOR, dpi_anchor),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(dpi_ctx, dpi_popup, WY_ACTION_SHOW, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK(wy_context_commit(dpi_ctx, WY_COMMIT_FORCE) != 0);
    const wy_rect dpi_rect = wy_node_get_layout(dpi_ctx, dpi_popup);
    WY_TEST_CHECK(inside_viewport(dpi_rect, 180.0f, 120.0f));
    WY_TEST_CHECK(std::fabs(dpi_rect.w - 100.0f) < 0.01f);
    wy_context_destroy(dpi_ctx);
  }
}

void TestPopupOverlayMechanismAbi() {
  wy_context* ctx = MakeContext(360, 240);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style anchor_style = {};
  wy_style_init(&anchor_style, sizeof(anchor_style));
  anchor_style.position = WY_POSITION_ABSOLUTE;
  anchor_style.left.kind = WY_LENGTH_PX;
  anchor_style.left.value = 40.0f;
  anchor_style.top.kind = WY_LENGTH_PX;
  anchor_style.top.value = 40.0f;
  anchor_style.width.kind = WY_LENGTH_PX;
  anchor_style.width.value = 80.0f;
  anchor_style.height.kind = WY_LENGTH_PX;
  anchor_style.height.value = 30.0f;
  const wy_component anchor = CreateType(ctx, WY_TYPE_BUTTON, root, &anchor_style);
  const wy_component popup = CreateType(ctx, WY_TYPE_POPUP, root);
  wy_style content_style = {};
  wy_style_init(&content_style, sizeof(content_style));
  content_style.width.kind = WY_LENGTH_PX;
  content_style.width.value = 100.0f;
  content_style.height.kind = WY_LENGTH_PX;
  content_style.height.value = 40.0f;
  const wy_component content = CreateType(ctx, WY_TYPE_CONTAINER, popup, &content_style);
  WY_TEST_CHECK(content != 0);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_ANCHOR, anchor), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_set_i64(ctx, popup, WY_PROP_PLACEMENT, WY_POPUP_PLACEMENT_BOTTOM_START), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, popup, WY_PROP_COLLISION_PADDING, 5.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, popup, WY_PROP_ARROW_SIZE, 6.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup, WY_PROP_MATCH_ANCHOR_WIDTH, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup, WY_PROP_OVERLAY_RTL, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, popup, WY_PROP_OVERLAY_Z, 120), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup, WY_PROP_CLOSE_ON_FOCUS_LOSS, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup, WY_PROP_SCROLL_LOCK, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_RETURN_FOCUS_FALLBACK, anchor),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup, WY_PROP_CLOSE_ON_ESCAPE, 1), WY_OK);
  auto get_value = [&](uint32_t prop) {
    wy_value value = wy_value_none();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, popup, prop, &value), WY_OK);
    return value;
  };
  WY_TEST_CHECK_EQ(get_value(WY_PROP_COLLISION_PADDING).f64, 5.0);
  WY_TEST_CHECK_EQ(get_value(WY_PROP_ARROW_SIZE).f64, 6.0);
  WY_TEST_CHECK_EQ(get_value(WY_PROP_MATCH_ANCHOR_WIDTH).u64, 1u);
  WY_TEST_CHECK_EQ(get_value(WY_PROP_OVERLAY_RTL).u64, 1u);
  WY_TEST_CHECK_EQ(get_value(WY_PROP_OVERLAY_Z).i64, 120);
  WY_TEST_CHECK_EQ(get_value(WY_PROP_CLOSE_ON_FOCUS_LOSS).u64, 1u);
  WY_TEST_CHECK_EQ(get_value(WY_PROP_SCROLL_LOCK).u64, 1u);
  WY_TEST_CHECK_EQ(get_value(WY_PROP_RETURN_FOCUS_FALLBACK).handle, anchor);

  EventCounter dismissed;
  wy_subscription dismissed_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, popup, WY_EVENT_DISMISSED, CountEvent,
                                                &dismissed, &dismissed_sub),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, anchor, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  OverlayQueryCapture capture;
  WY_TEST_CHECK_EQ(wy_component_query(ctx, popup, WY_QUERY_OVERLAY_PLACEMENT, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK(capture.got_placement);
  WY_TEST_CHECK((capture.placement.flags & WY_OVERLAY_PLACEMENT_FLAG_RTL) != 0);
  WY_TEST_CHECK((capture.placement.flags & WY_OVERLAY_PLACEMENT_FLAG_MATCH_WIDTH) != 0);
  WY_TEST_CHECK((capture.placement.flags & WY_OVERLAY_PLACEMENT_FLAG_ARROW) != 0);
  WY_TEST_CHECK_EQ(capture.placement.requested_placement, WY_POPUP_PLACEMENT_BOTTOM_START);
  WY_TEST_CHECK_EQ(capture.placement.resolved_placement, WY_POPUP_PLACEMENT_BOTTOM_END);
  WY_TEST_CHECK(std::fabs(capture.placement.rect.w - 80.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(capture.placement.arrow_rect.w - 6.0f) < 0.01f);
  WY_TEST_CHECK_EQ(wy_component_query(ctx, popup, WY_QUERY_OVERLAY_LAYER, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK(capture.got_layer);
  WY_TEST_CHECK((capture.layer.flags & WY_OVERLAY_LAYER_FLAG_OPEN) != 0);
  WY_TEST_CHECK((capture.layer.flags & WY_OVERLAY_LAYER_FLAG_TOPMOST) != 0);
  WY_TEST_CHECK((capture.layer.flags & WY_OVERLAY_LAYER_FLAG_SCROLL_LOCK) != 0);
  WY_TEST_CHECK((capture.layer.flags & WY_OVERLAY_LAYER_FLAG_TOP_SCROLL_LOCK) != 0);
  WY_TEST_CHECK_EQ(capture.layer.z_index, 120);
  WY_TEST_CHECK_EQ(capture.layer.rank, 0);
  WY_TEST_CHECK_EQ(capture.layer.scroll_lock_depth, 1u);
  WY_TEST_CHECK((capture.layer.dismiss_policy & WY_OVERLAY_DISMISS_POLICY_ESCAPE) != 0);
  WY_TEST_CHECK((capture.layer.dismiss_policy & WY_OVERLAY_DISMISS_POLICY_FOCUS_LOSS) != 0);
  WY_TEST_CHECK_EQ(capture.layer.return_focus, anchor);
  WY_TEST_CHECK_EQ(get_value(WY_PROP_RETURN_FOCUS).handle, anchor);
  WY_TEST_CHECK_EQ(
      wy_component_popup_dismiss_reason(ctx, popup, WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE),
      WY_OK);
  WY_TEST_CHECK_EQ(get_value(WY_PROP_OPEN).u64, 0u);
  WY_TEST_CHECK_EQ(dismissed.total, 1);
  WY_TEST_CHECK_EQ(dismissed.last_event, static_cast<uint32_t>(WY_EVENT_DISMISSED));
  WY_TEST_CHECK_EQ(dismissed.last_i64,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
  WY_TEST_CHECK_EQ(get_value(WY_PROP_LAST_DISMISS_REASON).i64,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
  WY_TEST_CHECK_EQ(get_value(WY_PROP_OVERLAY_INERT).u64, 0u);
  capture = OverlayQueryCapture{};
  WY_TEST_CHECK_EQ(wy_component_query(ctx, popup, WY_QUERY_OVERLAY_LAYER, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK(capture.got_layer);
  WY_TEST_CHECK_EQ(capture.layer.rank, -1);
  WY_TEST_CHECK_EQ(capture.layer.scroll_lock_depth, 0u);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, dismissed_sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestSharedOverlayContractAbi() {
  wy_context* ctx = MakeContext(360, 240);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style anchor_style = {};
  wy_style_init(&anchor_style, sizeof(anchor_style));
  anchor_style.position = WY_POSITION_ABSOLUTE;
  anchor_style.left.kind = WY_LENGTH_PX;
  anchor_style.left.value = 30.0f;
  anchor_style.top.kind = WY_LENGTH_PX;
  anchor_style.top.value = 30.0f;
  anchor_style.width.kind = WY_LENGTH_PX;
  anchor_style.width.value = 60.0f;
  anchor_style.height.kind = WY_LENGTH_PX;
  anchor_style.height.value = 24.0f;
  const wy_component anchor = CreateType(ctx, WY_TYPE_BUTTON, root, &anchor_style);
  auto get_value = [&](wy_component component, uint32_t prop) {
    wy_value value = wy_value_none();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
    return value;
  };

  // Modal shares overlay_z, focus-loss, scroll-lock, fallback, reason, veto,
  // dismiss-reason action and layer query, while placement stays Popup-only.
  const wy_component modal = CreateType(ctx, WY_TYPE_MODAL, root);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, modal, WY_PROP_OVERLAY_Z, 333), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_CLOSE_ON_FOCUS_LOSS, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_SCROLL_LOCK, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, modal, WY_PROP_RETURN_FOCUS_FALLBACK, anchor),
                   WY_OK);
  WY_TEST_CHECK_EQ(get_value(modal, WY_PROP_OVERLAY_Z).i64, 333);
  WY_TEST_CHECK_EQ(get_value(modal, WY_PROP_CLOSE_ON_FOCUS_LOSS).u64, 1u);
  WY_TEST_CHECK_EQ(get_value(modal, WY_PROP_SCROLL_LOCK).u64, 1u);
  WY_TEST_CHECK_EQ(get_value(modal, WY_PROP_RETURN_FOCUS_FALLBACK).handle, anchor);
  EventCounter modal_requests;
  wy_subscription modal_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, modal, WY_EVENT_DISMISS_REQUESTED, CountEvent,
                                                &modal_requests, &modal_sub),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  OverlayQueryCapture capture;
  WY_TEST_CHECK_EQ(wy_component_query(ctx, modal, WY_QUERY_OVERLAY_LAYER, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK(capture.got_layer);
  WY_TEST_CHECK_EQ(capture.layer.z_index, 333);
  WY_TEST_CHECK((capture.layer.flags & WY_OVERLAY_LAYER_FLAG_OPEN) != 0);
  WY_TEST_CHECK((capture.layer.flags & WY_OVERLAY_LAYER_FLAG_SCROLL_LOCK) != 0);
  WY_TEST_CHECK((capture.layer.dismiss_policy & WY_OVERLAY_DISMISS_POLICY_FOCUS_LOSS) != 0);
  WY_TEST_CHECK_EQ(capture.layer.scroll_lock_depth, 1u);
  capture = OverlayQueryCapture{};
  WY_TEST_CHECK(wy_component_query(ctx, modal, WY_QUERY_OVERLAY_PLACEMENT, nullptr, 0,
                                   CaptureOverlayQuery, &capture) != WY_OK);
  wy_value reason = wy_value_i64(WY_OVERLAY_DISMISS_REASON_FOCUS_LOSS);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_DISMISS_REASON, &reason, 1, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(get_value(modal, WY_PROP_OPEN).u64, 0u);
  WY_TEST_CHECK_EQ(get_value(modal, WY_PROP_LAST_DISMISS_REASON).i64,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_FOCUS_LOSS));
  WY_TEST_CHECK_EQ(modal_requests.total, 1);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, modal_sub), WY_OK);

  // ContextMenu contract forwards shared properties through SetMenuProperty.
  const wy_component menu = CreateType(ctx, WY_TYPE_CONTEXT_MENU, root);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, menu, WY_PROP_OVERLAY_Z, 444), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, menu, WY_PROP_CLOSE_ON_FOCUS_LOSS, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, menu, WY_PROP_SCROLL_LOCK, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, menu, WY_PROP_RETURN_FOCUS_FALLBACK, anchor),
                   WY_OK);
  WY_TEST_CHECK_EQ(get_value(menu, WY_PROP_OVERLAY_Z).i64, 444);
  WY_TEST_CHECK_EQ(get_value(menu, WY_PROP_CLOSE_ON_FOCUS_LOSS).u64, 1u);
  WY_TEST_CHECK_EQ(get_value(menu, WY_PROP_SCROLL_LOCK).u64, 1u);
  WY_TEST_CHECK_EQ(get_value(menu, WY_PROP_RETURN_FOCUS_FALLBACK).handle, anchor);
  EventCounter menu_requests;
  wy_subscription menu_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, menu, WY_EVENT_DISMISS_REQUESTED, CountEvent,
                                                &menu_requests, &menu_sub),
                   WY_OK);
  wy_value menu_point[2] = {wy_value_f64(100.0f), wy_value_f64(80.0f)};
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, menu, WY_ACTION_OPEN_AT, menu_point, 2, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  capture = OverlayQueryCapture{};
  WY_TEST_CHECK_EQ(wy_component_query(ctx, menu, WY_QUERY_OVERLAY_LAYER, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK(capture.got_layer);
  WY_TEST_CHECK_EQ(capture.layer.z_index, 444);
  WY_TEST_CHECK((capture.layer.flags & WY_OVERLAY_LAYER_FLAG_TOPMOST) != 0);
  WY_TEST_CHECK((capture.layer.flags & WY_OVERLAY_LAYER_FLAG_SCROLL_LOCK) != 0);
  WY_TEST_CHECK((capture.layer.dismiss_policy & WY_OVERLAY_DISMISS_POLICY_ESCAPE) != 0);
  WY_TEST_CHECK((capture.layer.dismiss_policy & WY_OVERLAY_DISMISS_POLICY_OUTSIDE_POINTER) != 0);
  WY_TEST_CHECK((capture.layer.dismiss_policy & WY_OVERLAY_DISMISS_POLICY_FOCUS_LOSS) != 0);
  wy_value menu_reason = wy_value_i64(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, menu, WY_ACTION_DISMISS_REASON, &menu_reason, 1, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(get_value(menu, WY_PROP_OPEN).u64, 0u);
  WY_TEST_CHECK_EQ(get_value(menu, WY_PROP_LAST_DISMISS_REASON).i64,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
  WY_TEST_CHECK_EQ(menu_requests.total, 1);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, menu_sub), WY_OK);

  const wy_component tooltip = CreateType(ctx, WY_TYPE_TOOLTIP, root);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, tooltip, WY_PROP_OVERLAY_Z, 55), WY_OK);
  WY_TEST_CHECK_EQ(get_value(tooltip, WY_PROP_OVERLAY_Z).i64, 55);
  const wy_component notification = CreateType(ctx, WY_TYPE_NOTIFICATION, root);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, notification, WY_PROP_SCROLL_LOCK, 1), WY_OK);
  WY_TEST_CHECK_EQ(get_value(notification, WY_PROP_SCROLL_LOCK).u64, 1u);
  wy_context_destroy(ctx);
}

void TestTriggerAttachment() {
  wy_context* ctx = MakeContext(360, 260);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  auto make_abs = [](float x, float y, float w, float h) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.position = WY_POSITION_ABSOLUTE;
    style.left.kind = WY_LENGTH_PX;
    style.left.value = x;
    style.top.kind = WY_LENGTH_PX;
    style.top.value = y;
    style.width.kind = WY_LENGTH_PX;
    style.width.value = w;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = h;
    return style;
  };
  auto make_box = [](float w, float h) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.width.kind = WY_LENGTH_PX;
    style.width.value = w;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = h;
    return style;
  };
  auto create_button = [&](wy_component parent, float x, float y, float w, float h) {
    const wy_style style = make_abs(x, y, w, h);
    return CreateType(ctx, WY_TYPE_BUTTON, parent, &style);
  };
  auto get_value = [&](wy_component component, uint32_t prop) {
    wy_value value = wy_value_none();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
    return value;
  };
  auto get_trigger = [&](wy_component overlay) {
    return get_value(overlay, WY_PROP_TRIGGER).handle;
  };
  auto is_open = [&](wy_component overlay) { return get_value(overlay, WY_PROP_OPEN).u64 != 0; };
  auto get_a11y = [&](wy_component component) {
    wy_a11y_info info = {};
    info.struct_size = sizeof(info);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, component, &info), WY_OK);
    return info;
  };
  auto is_expanded = [&](wy_component component) {
    return (get_a11y(component).flags & WY_A11Y_EXPANDED) != 0;
  };
  auto is_focused = [&](wy_component component) {
    return get_value(component, WY_PROP_FOCUSED).u64 != 0;
  };

  const wy_component trigger1 = create_button(root, 20.0f, 20.0f, 80.0f, 24.0f);
  const wy_component trigger2 = create_button(root, 120.0f, 20.0f, 80.0f, 24.0f);
  const wy_component trigger3 = create_button(root, 220.0f, 20.0f, 80.0f, 24.0f);
  const wy_component explicit_anchor = create_button(root, 150.0f, 170.0f, 60.0f, 20.0f);
  const wy_component tooltip = CreateType(ctx, WY_TYPE_TOOLTIP, root);
  wy_a11y_info initial_a11y = {};
  initial_a11y.struct_size = sizeof(initial_a11y);
  initial_a11y.role = WY_A11Y_ROLE_BUTTON;
  initial_a11y.flags = WY_A11Y_FOCUSABLE;
  initial_a11y.name = "Open actions";
  initial_a11y.description = "Shows the popup actions";
  WY_TEST_CHECK_EQ(wy_component_set_a11y(ctx, trigger1, &initial_a11y), WY_OK);

  const wy_component popup = CreateType(ctx, WY_TYPE_POPUP, root);
  const wy_style popup_content_style = make_box(120.0f, 50.0f);
  const wy_component popup_content =
      CreateType(ctx, WY_TYPE_CONTAINER, popup, &popup_content_style);
  const wy_style child_style = make_box(90.0f, 22.0f);
  const wy_component popup_child = CreateType(ctx, WY_TYPE_BUTTON, popup_content, &child_style);
  TriggerChangedLog changed;
  wy_subscription changed_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, popup, WY_EVENT_TRIGGER_CHANGED,
                                                RecordTriggerChanged, &changed, &changed_sub),
                   WY_OK);
  EventCounter activated;
  wy_subscription activated_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, trigger1, WY_EVENT_ACTIVATED, CountEvent,
                                                &activated, &activated_sub),
                   WY_OK);
  OverlayDismissProbe dismiss_probe;
  wy_subscription dismiss_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, popup, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE),
                                          0, ObserveDismissProbe, &dismiss_probe, &dismiss_sub),
                   WY_OK);

  // Unsupported types return UNSUPPORTED for the property and both actions.
  wy_value scratch = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, tooltip, WY_PROP_TRIGGER, &scratch), WY_ERR_UNSUPPORTED);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, tooltip, WY_PROP_TRIGGER, trigger1),
                   WY_ERR_UNSUPPORTED);
  wy_value attach_arg = wy_value_handle(trigger1);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, tooltip, WY_ACTION_ATTACH_TRIGGER, &attach_arg, 1, nullptr),
      WY_ERR_UNSUPPORTED);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, tooltip, WY_ACTION_DETACH_TRIGGER, nullptr, 0, nullptr),
                   WY_ERR_UNSUPPORTED);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, trigger1, WY_PROP_TRIGGER, &scratch), WY_ERR_UNSUPPORTED);

  // Invalid, stale, self and descendant trigger handles are rejected.
  const wy_component stale_trigger = create_button(root, 20.0f, 60.0f, 60.0f, 20.0f);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, stale_trigger), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, stale_trigger),
                   WY_ERR_INVALID_HANDLE);
  wy_value stale_arg = wy_value_handle(stale_trigger);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, popup, WY_ACTION_ATTACH_TRIGGER, &stale_arg, 1, nullptr),
      WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, popup),
                   WY_ERR_INVALID_ARGUMENT);
  wy_value self_arg = wy_value_handle(popup);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_ATTACH_TRIGGER, &self_arg, 1, nullptr),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, popup_child),
                   WY_ERR_INVALID_ARGUMENT);
  wy_value descendant_arg = wy_value_handle(popup_child);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, popup, WY_ACTION_ATTACH_TRIGGER, &descendant_arg, 1, nullptr),
      WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(changed.count, 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_ATTACH_TRIGGER, nullptr, 0, nullptr),
                   WY_ERR_INVALID_ARGUMENT);
  wy_value wrong_kind = wy_value_i64(static_cast<int64_t>(trigger1));
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, popup, WY_ACTION_ATTACH_TRIGGER, &wrong_kind, 1, nullptr),
      WY_ERR_INVALID_ARGUMENT);

  // Property and action attach/detach are equivalent and update the event log.
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, trigger1), WY_OK);
  WY_TEST_CHECK_EQ(get_trigger(popup), trigger1);
  WY_TEST_CHECK_EQ(changed.count, 1);
  WY_TEST_CHECK_EQ(changed.targets[0], popup);
  WY_TEST_CHECK_EQ(changed.payloads[0], static_cast<int64_t>(trigger1));
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, trigger1), WY_OK);
  WY_TEST_CHECK_EQ(changed.count, 1);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, 0), WY_OK);
  WY_TEST_CHECK_EQ(get_trigger(popup), 0u);
  WY_TEST_CHECK_EQ(changed.count, 2);
  WY_TEST_CHECK_EQ(changed.payloads[1], 0);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, 0), WY_OK);
  WY_TEST_CHECK_EQ(changed.count, 2);
  WY_TEST_CHECK_EQ(wy_component_attach_trigger(ctx, popup, trigger1), WY_OK);
  WY_TEST_CHECK_EQ(get_trigger(popup), trigger1);
  WY_TEST_CHECK_EQ(changed.count, 3);
  WY_TEST_CHECK_EQ(changed.payloads[2], static_cast<int64_t>(trigger1));
  WY_TEST_CHECK_EQ(wy_component_detach_trigger(ctx, popup), WY_OK);
  WY_TEST_CHECK_EQ(get_trigger(popup), 0u);
  WY_TEST_CHECK_EQ(changed.count, 4);
  WY_TEST_CHECK_EQ(changed.payloads[3], 0);
  WY_TEST_CHECK_EQ(wy_component_detach_trigger(ctx, popup), WY_OK);
  WY_TEST_CHECK_EQ(changed.count, 4);
  WY_TEST_CHECK_EQ(wy_component_attach_trigger(ctx, popup, trigger1), WY_OK);
  WY_TEST_CHECK_EQ(changed.count, 5);

  // Last-wins rebind detaches the previous overlay, leaves it open, clears the
  // old expanded state, and emits TRIGGER_CHANGED on both overlays in order.
  const wy_component popup2 = CreateType(ctx, WY_TYPE_POPUP, root);
  const wy_style popup2_content_style = make_box(90.0f, 35.0f);
  const wy_component popup2_content =
      CreateType(ctx, WY_TYPE_CONTAINER, popup2, &popup2_content_style);
  WY_TEST_CHECK(popup2_content != 0);
  TriggerChangedLog rebind_log;
  wy_subscription popup_rebind_sub = 0;
  wy_subscription popup2_rebind_sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe_event(ctx, popup, WY_EVENT_TRIGGER_CHANGED, RecordTriggerChanged,
                                   &rebind_log, &popup_rebind_sub),
      WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_subscribe_event(ctx, popup2, WY_EVENT_TRIGGER_CHANGED, RecordTriggerChanged,
                                   &rebind_log, &popup2_rebind_sub),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup2, WY_PROP_TRIGGER, trigger1), WY_OK);
  WY_TEST_CHECK_EQ(get_trigger(popup), 0u);
  WY_TEST_CHECK_EQ(get_trigger(popup2), trigger1);
  WY_TEST_CHECK_EQ(rebind_log.count, 2);
  WY_TEST_CHECK_EQ(rebind_log.targets[0], popup);
  WY_TEST_CHECK_EQ(rebind_log.payloads[0], 0);
  WY_TEST_CHECK_EQ(rebind_log.targets[1], popup2);
  WY_TEST_CHECK_EQ(rebind_log.payloads[1], static_cast<int64_t>(trigger1));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup2, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(is_open(popup2) && is_expanded(trigger1));
  WY_TEST_CHECK_EQ(wy_component_attach_trigger(ctx, popup, trigger1), WY_OK);
  WY_TEST_CHECK(is_open(popup2));
  WY_TEST_CHECK_EQ(get_trigger(popup2), 0u);
  WY_TEST_CHECK_EQ(get_trigger(popup), trigger1);
  WY_TEST_CHECK_EQ(rebind_log.count, 4);
  WY_TEST_CHECK_EQ(rebind_log.targets[2], popup2);
  WY_TEST_CHECK_EQ(rebind_log.payloads[2], 0);
  WY_TEST_CHECK_EQ(rebind_log.targets[3], popup);
  WY_TEST_CHECK_EQ(rebind_log.payloads[3], static_cast<int64_t>(trigger1));
  WY_TEST_CHECK(!is_expanded(trigger1));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup2, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);
  // Replacing an overlay's own trigger emits one event for the new handle.
  rebind_log = TriggerChangedLog{};
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, trigger2), WY_OK);
  WY_TEST_CHECK_EQ(rebind_log.count, 1);
  WY_TEST_CHECK_EQ(rebind_log.targets[0], popup);
  WY_TEST_CHECK_EQ(rebind_log.payloads[0], static_cast<int64_t>(trigger2));
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, trigger1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, popup_rebind_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, popup2_rebind_sub), WY_OK);

  // Effective anchor fallback and explicit anchor precedence.
  WY_TEST_CHECK_EQ(
      wy_component_set_i64(ctx, popup, WY_PROP_PLACEMENT, WY_POPUP_PLACEMENT_BOTTOM_START), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_ANCHOR, 0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  OverlayQueryCapture capture;
  WY_TEST_CHECK_EQ(wy_component_query(ctx, popup, WY_QUERY_OVERLAY_PLACEMENT, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK(capture.got_placement);
  WY_TEST_CHECK_EQ(capture.placement.anchor, trigger1);
  WY_TEST_CHECK(std::fabs(capture.placement.anchor_rect.x - 20.0f) < 0.1f);
  WY_TEST_CHECK(std::fabs(capture.placement.anchor_rect.y - 20.0f) < 0.1f);
  WY_TEST_CHECK(std::fabs(capture.placement.anchor_rect.w - 80.0f) < 0.1f);
  WY_TEST_CHECK(std::fabs(capture.placement.anchor_rect.h - 24.0f) < 0.1f);
  capture = OverlayQueryCapture{};
  WY_TEST_CHECK_EQ(wy_component_query(ctx, popup, WY_QUERY_OVERLAY_LAYER, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK(capture.got_layer);
  WY_TEST_CHECK_EQ(capture.layer.anchor, trigger1);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_ANCHOR, explicit_anchor), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  capture = OverlayQueryCapture{};
  WY_TEST_CHECK_EQ(wy_component_query(ctx, popup, WY_QUERY_OVERLAY_PLACEMENT, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK(capture.got_placement);
  WY_TEST_CHECK_EQ(capture.placement.anchor, explicit_anchor);
  WY_TEST_CHECK(std::fabs(capture.placement.anchor_rect.x - 150.0f) < 0.1f);
  WY_TEST_CHECK(std::fabs(capture.placement.anchor_rect.y - 170.0f) < 0.1f);
  WY_TEST_CHECK_EQ(get_trigger(popup), trigger1);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_ANCHOR, 0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  capture = OverlayQueryCapture{};
  WY_TEST_CHECK_EQ(wy_component_query(ctx, popup, WY_QUERY_OVERLAY_PLACEMENT, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK_EQ(capture.placement.anchor, trigger1);

  // WY_ACTION_OPEN_AT selects explicit point placement and wins over trigger
  // anchor fallback until an explicit anchor or trigger binding change.
  wy_value open_at_args[2] = {wy_value_f64(40.0), wy_value_f64(60.0)};
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_OPEN_AT, open_at_args, 2, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  capture = OverlayQueryCapture{};
  WY_TEST_CHECK_EQ(wy_component_query(ctx, popup, WY_QUERY_OVERLAY_PLACEMENT, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK(capture.got_placement);
  WY_TEST_CHECK_EQ(capture.placement.anchor, 0u);
  WY_TEST_CHECK(std::fabs(capture.placement.rect.x - 40.0f) < 0.1f);
  WY_TEST_CHECK(std::fabs(capture.placement.rect.y - 60.0f) < 0.1f);
  capture = OverlayQueryCapture{};
  WY_TEST_CHECK_EQ(wy_component_query(ctx, popup, WY_QUERY_OVERLAY_LAYER, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK(capture.got_layer);
  WY_TEST_CHECK_EQ(capture.layer.anchor, 0u);
  WY_TEST_CHECK_EQ(get_value(popup, WY_PROP_ANCHOR).handle, 0u);
  WY_TEST_CHECK_EQ(get_trigger(popup), trigger1);
  // Point mode persists across programmatic hide/show until explicitly cleared.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  capture = OverlayQueryCapture{};
  WY_TEST_CHECK_EQ(wy_component_query(ctx, popup, WY_QUERY_OVERLAY_PLACEMENT, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK_EQ(capture.placement.anchor, 0u);
  WY_TEST_CHECK(std::fabs(capture.placement.rect.x - 40.0f) < 0.1f);
  WY_TEST_CHECK(std::fabs(capture.placement.rect.y - 60.0f) < 0.1f);
  // A trigger binding change clears point mode and restores trigger fallback.
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, trigger2), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  capture = OverlayQueryCapture{};
  WY_TEST_CHECK_EQ(wy_component_query(ctx, popup, WY_QUERY_OVERLAY_PLACEMENT, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK_EQ(capture.placement.anchor, trigger2);
  WY_TEST_CHECK(std::fabs(capture.placement.anchor_rect.x - 120.0f) < 0.1f);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, trigger1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, popup, WY_PROP_OFFSET_X, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, popup, WY_PROP_OFFSET_Y, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, trigger1, WY_ACTION_ACTIVATE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  capture = OverlayQueryCapture{};
  WY_TEST_CHECK_EQ(wy_component_query(ctx, popup, WY_QUERY_OVERLAY_PLACEMENT, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK_EQ(capture.placement.anchor, trigger1);
  WY_TEST_CHECK(std::fabs(capture.placement.anchor_rect.x - 20.0f) < 0.1f);
  WY_TEST_CHECK(std::fabs(capture.placement.rect.x - 20.0f) < 0.1f);
  WY_TEST_CHECK(std::fabs(capture.placement.rect.y - 48.0f) < 0.1f);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);
  // Setting WY_PROP_ANCHOR (even to 0) clears point mode.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_OPEN_AT, open_at_args, 2, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  capture = OverlayQueryCapture{};
  WY_TEST_CHECK_EQ(wy_component_query(ctx, popup, WY_QUERY_OVERLAY_PLACEMENT, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK_EQ(capture.placement.anchor, 0u);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_ANCHOR, 0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  capture = OverlayQueryCapture{};
  WY_TEST_CHECK_EQ(wy_component_query(ctx, popup, WY_QUERY_OVERLAY_PLACEMENT, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK_EQ(capture.placement.anchor, trigger1);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, popup, WY_PROP_OFFSET_X, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, popup, WY_PROP_OFFSET_Y, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);

  // Programmatic open/close and trigger-driven activation sync EXPANDED.
  WY_TEST_CHECK(!is_expanded(trigger1));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(is_open(popup) && is_expanded(trigger1));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(!is_open(popup) && !is_expanded(trigger1));
  activated = EventCounter{};
  dismiss_probe = OverlayDismissProbe{};

  const float trigger_x = 60.0f;
  const float trigger_y = 32.0f;
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, trigger_x, trigger_y, 1),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, trigger_x, trigger_y, 1),
                   WY_OK);
  WY_TEST_CHECK(is_open(popup) && is_expanded(trigger1));
  WY_TEST_CHECK_EQ(activated.total, 1);
  wy_a11y_info trigger_a11y = get_a11y(trigger1);
  WY_TEST_CHECK_EQ(trigger_a11y.role, WY_A11Y_ROLE_BUTTON);
  WY_TEST_CHECK(std::strcmp(trigger_a11y.name, "Open actions") == 0);
  WY_TEST_CHECK(std::strcmp(trigger_a11y.description, "Shows the popup actions") == 0);
  WY_TEST_CHECK((trigger_a11y.flags & WY_A11Y_FOCUSABLE) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, trigger_x, trigger_y, 1),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, trigger_x, trigger_y, 1),
                   WY_OK);
  WY_TEST_CHECK(!is_open(popup) && !is_expanded(trigger1));
  WY_TEST_CHECK_EQ(activated.total, 2);
  WY_TEST_CHECK_EQ(dismiss_probe.requests, 1);
  WY_TEST_CHECK_EQ(dismiss_probe.request_reason,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
  WY_TEST_CHECK_EQ(dismiss_probe.dismissed, 1);
  WY_TEST_CHECK_EQ(dismiss_probe.dismissed_reason,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
  WY_TEST_CHECK_EQ(get_value(popup, WY_PROP_LAST_DISMISS_REASON).i64,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(dismiss_probe.dismissed, 1);

  // Enter/Space toggle.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, trigger1, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(is_focused(trigger1));
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
  WY_TEST_CHECK(is_open(popup) && is_expanded(trigger1));
  WY_TEST_CHECK_EQ(activated.total, 3);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_SPACE, 0), WY_OK);
  WY_TEST_CHECK(!is_open(popup) && !is_expanded(trigger1));
  WY_TEST_CHECK_EQ(activated.total, 4);
  WY_TEST_CHECK_EQ(dismiss_probe.dismissed, 2);

  // Accessibility activation toggles open/close.
  WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, trigger1, WY_A11Y_ACTION_ACTIVATE, 0.0f), WY_OK);
  WY_TEST_CHECK(is_open(popup) && is_expanded(trigger1));
  WY_TEST_CHECK_EQ(activated.total, 5);
  WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, trigger1, WY_A11Y_ACTION_ACTIVATE, 0.0f), WY_OK);
  WY_TEST_CHECK(!is_open(popup) && !is_expanded(trigger1));
  WY_TEST_CHECK_EQ(activated.total, 6);
  WY_TEST_CHECK_EQ(dismiss_probe.dismissed, 3);

  // Vetoed trigger-toggle close leaves the overlay open and expanded.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, trigger1, WY_ACTION_ACTIVATE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(is_open(popup) && is_expanded(trigger1));
  dismiss_probe.veto = true;
  const int veto_requests_before = dismiss_probe.requests;
  const int veto_dismissed_before = dismiss_probe.dismissed;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, trigger1, WY_ACTION_ACTIVATE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(is_open(popup) && is_expanded(trigger1));
  WY_TEST_CHECK_EQ(dismiss_probe.requests, veto_requests_before + 1);
  WY_TEST_CHECK_EQ(dismiss_probe.request_reason,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
  WY_TEST_CHECK_EQ(dismiss_probe.dismissed, veto_dismissed_before);
  dismiss_probe.veto = false;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, trigger1, WY_ACTION_ACTIVATE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(!is_open(popup) && !is_expanded(trigger1));
  WY_TEST_CHECK_EQ(dismiss_probe.dismissed, veto_dismissed_before + 1);

  // Disabled trigger (enabled false or accessibility disabled) ignores activation.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, trigger1, WY_ACTION_ACTIVATE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(is_open(popup));
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, trigger1, WY_PROP_ENABLED, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, trigger1, WY_ACTION_ACTIVATE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, trigger_x, trigger_y, 1),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, trigger_x, trigger_y, 1),
                   WY_OK);
  WY_TEST_CHECK(is_open(popup) && is_expanded(trigger1));
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, trigger1, WY_PROP_ENABLED, 1), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_set_i64(ctx, trigger1, WY_PROP_A11Y_FLAGS, WY_A11Y_FOCUSABLE | WY_A11Y_DISABLED),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, trigger1, WY_ACTION_ACTIVATE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(is_open(popup));
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, trigger1, WY_PROP_A11Y_FLAGS, WY_A11Y_FOCUSABLE),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(!is_open(popup) && !is_expanded(trigger1));

  // Regression B1: close_on_focus_loss must not preempt pointer trigger toggle
  // on a non-trapping Popup/Notification (no FOCUS_LOSS request/premature close).
  {
    const wy_component focus_trigger = create_button(root, 20.0f, 110.0f, 80.0f, 24.0f);
    const wy_component focus_popup = CreateType(ctx, WY_TYPE_POPUP, root);
    const wy_style focus_content_style = make_box(100.0f, 40.0f);
    const wy_component focus_content =
        CreateType(ctx, WY_TYPE_CONTAINER, focus_popup, &focus_content_style);
    WY_TEST_CHECK(focus_content != 0);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, focus_popup, WY_PROP_CLOSE_ON_FOCUS_LOSS, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_component_attach_trigger(ctx, focus_popup, focus_trigger), WY_OK);
    OverlayDismissProbe focus_probe;
    wy_subscription focus_sub = 0;
    WY_TEST_CHECK_EQ(
        wy_component_subscribe(ctx, focus_popup, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE), 0,
                               ObserveDismissProbe, &focus_probe, &focus_sub),
        WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    const float focus_x = 60.0f;
    const float focus_y = 122.0f;
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, focus_x, focus_y, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, focus_x, focus_y, 1),
                     WY_OK);
    WY_TEST_CHECK(is_open(focus_popup) && is_expanded(focus_trigger));
    WY_TEST_CHECK(is_focused(focus_trigger));
    WY_TEST_CHECK_EQ(focus_probe.requests, 0);
    WY_TEST_CHECK_EQ(focus_probe.dismissed, 0);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, focus_x, focus_y, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, focus_x, focus_y, 1),
                     WY_OK);
    WY_TEST_CHECK(!is_open(focus_popup) && !is_expanded(focus_trigger));
    WY_TEST_CHECK_EQ(focus_probe.requests, 1);
    WY_TEST_CHECK_EQ(focus_probe.request_reason,
                     static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
    WY_TEST_CHECK_EQ(focus_probe.dismissed, 1);
    WY_TEST_CHECK_EQ(focus_probe.dismissed_reason,
                     static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
    WY_TEST_CHECK_EQ(get_value(focus_popup, WY_PROP_LAST_DISMISS_REASON).i64,
                     static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));

    // Vetoed pointer trigger toggle keeps the Popup open without focus-loss.
    focus_probe = OverlayDismissProbe{};
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, focus_x, focus_y, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, focus_x, focus_y, 1),
                     WY_OK);
    WY_TEST_CHECK(is_open(focus_popup) && is_expanded(focus_trigger));
    focus_probe.veto = true;
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, focus_x, focus_y, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, focus_x, focus_y, 1),
                     WY_OK);
    WY_TEST_CHECK(is_open(focus_popup) && is_expanded(focus_trigger));
    WY_TEST_CHECK_EQ(focus_probe.requests, 1);
    WY_TEST_CHECK_EQ(focus_probe.request_reason,
                     static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
    WY_TEST_CHECK_EQ(focus_probe.dismissed, 0);
    focus_probe.veto = false;
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, focus_x, focus_y, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, focus_x, focus_y, 1),
                     WY_OK);
    WY_TEST_CHECK(!is_open(focus_popup) && !is_expanded(focus_trigger));
    WY_TEST_CHECK_EQ(focus_probe.requests, 2);
    WY_TEST_CHECK_EQ(focus_probe.request_reason,
                     static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
    WY_TEST_CHECK_EQ(focus_probe.dismissed, 1);
    WY_TEST_CHECK_EQ(focus_probe.dismissed_reason,
                     static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));

    // Press/drag/release away from the trigger does not toggle or focus-loss close.
    focus_probe = OverlayDismissProbe{};
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, focus_x, focus_y, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, focus_x, focus_y, 1),
                     WY_OK);
    WY_TEST_CHECK(is_open(focus_popup) && is_expanded(focus_trigger));
    WY_TEST_CHECK_EQ(focus_probe.requests, 0);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, focus_x, focus_y, 1),
                     WY_OK);
    WY_TEST_CHECK(is_open(focus_popup) && is_expanded(focus_trigger));
    WY_TEST_CHECK_EQ(focus_probe.requests, 0);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 320.0f, 240.0f, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 320.0f, 240.0f, 1), WY_OK);
    WY_TEST_CHECK(is_open(focus_popup) && is_expanded(focus_trigger));
    WY_TEST_CHECK_EQ(focus_probe.requests, 0);
    WY_TEST_CHECK_EQ(focus_probe.dismissed, 0);
    WY_TEST_CHECK_EQ(get_value(focus_trigger, WY_PROP_PRESSED).u64, 0u);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, focus_x, focus_y, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, focus_x, focus_y, 1),
                     WY_OK);
    WY_TEST_CHECK(!is_open(focus_popup));
    WY_TEST_CHECK_EQ(focus_probe.requests, 1);
    WY_TEST_CHECK_EQ(focus_probe.request_reason,
                     static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
    WY_TEST_CHECK_EQ(focus_probe.dismissed, 1);
    WY_TEST_CHECK_EQ(focus_probe.dismissed_reason,
                     static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));

    // Keyboard and accessibility activation also close once with trigger reason.
    focus_probe = OverlayDismissProbe{};
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, focus_trigger, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
    WY_TEST_CHECK(is_open(focus_popup) && is_expanded(focus_trigger));
    WY_TEST_CHECK_EQ(focus_probe.requests, 0);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_SPACE, 0), WY_OK);
    WY_TEST_CHECK(!is_open(focus_popup) && !is_expanded(focus_trigger));
    WY_TEST_CHECK_EQ(focus_probe.requests, 1);
    WY_TEST_CHECK_EQ(focus_probe.request_reason,
                     static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
    WY_TEST_CHECK_EQ(focus_probe.dismissed, 1);
    WY_TEST_CHECK_EQ(focus_probe.dismissed_reason,
                     static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
    focus_probe = OverlayDismissProbe{};
    WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, focus_trigger, WY_A11Y_ACTION_ACTIVATE, 0.0f),
                     WY_OK);
    WY_TEST_CHECK(is_open(focus_popup) && is_expanded(focus_trigger));
    WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, focus_trigger, WY_A11Y_ACTION_ACTIVATE, 0.0f),
                     WY_OK);
    WY_TEST_CHECK(!is_open(focus_popup) && !is_expanded(focus_trigger));
    WY_TEST_CHECK_EQ(focus_probe.requests, 1);
    WY_TEST_CHECK_EQ(focus_probe.request_reason,
                     static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
    WY_TEST_CHECK_EQ(focus_probe.dismissed, 1);
    WY_TEST_CHECK_EQ(focus_probe.dismissed_reason,
                     static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
    WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, focus_sub), WY_OK);

    const wy_component notify_trigger = create_button(root, 20.0f, 210.0f, 80.0f, 24.0f);
    const wy_component notify_overlay = CreateType(ctx, WY_TYPE_NOTIFICATION, root);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, notify_overlay, WY_PROP_CLOSE_ON_FOCUS_LOSS, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_component_attach_trigger(ctx, notify_overlay, notify_trigger), WY_OK);
    OverlayDismissProbe notify_probe;
    wy_subscription notify_sub = 0;
    WY_TEST_CHECK_EQ(
        wy_component_subscribe(ctx, notify_overlay, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE),
                               0, ObserveDismissProbe, &notify_probe, &notify_sub),
        WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    const float notify_x = 60.0f;
    const float notify_y = 222.0f;
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, notify_x, notify_y, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, notify_x, notify_y, 1),
                     WY_OK);
    WY_TEST_CHECK(is_open(notify_overlay) && is_expanded(notify_trigger));
    WY_TEST_CHECK_EQ(notify_probe.requests, 0);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, notify_x, notify_y, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, notify_x, notify_y, 1),
                     WY_OK);
    WY_TEST_CHECK(!is_open(notify_overlay) && !is_expanded(notify_trigger));
    WY_TEST_CHECK_EQ(notify_probe.requests, 1);
    WY_TEST_CHECK_EQ(notify_probe.request_reason,
                     static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
    WY_TEST_CHECK_EQ(notify_probe.dismissed, 1);
    WY_TEST_CHECK_EQ(notify_probe.dismissed_reason,
                     static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
    WY_TEST_CHECK_EQ(get_value(notify_overlay, WY_PROP_LAST_DISMISS_REASON).i64,
                     static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
    WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, notify_sub), WY_OK);
  }

  // Explicit return focus wins; trigger fallback restores when none is set and
  // never overwrites WY_PROP_RETURN_FOCUS.
  const wy_component trigger_return = create_button(root, 20.0f, 200.0f, 70.0f, 24.0f);
  const wy_component explicit_return = create_button(root, 110.0f, 200.0f, 70.0f, 24.0f);
  const wy_component popup_return = CreateType(ctx, WY_TYPE_POPUP, root);
  const wy_style return_content_style = make_box(100.0f, 40.0f);
  const wy_component return_content =
      CreateType(ctx, WY_TYPE_CONTAINER, popup_return, &return_content_style);
  const wy_style return_child_style = make_box(80.0f, 22.0f);
  const wy_component return_child =
      CreateType(ctx, WY_TYPE_BUTTON, return_content, &return_child_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup_return, WY_PROP_FOCUS_TRAP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_attach_trigger(ctx, popup_return, trigger_return), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_set_handle(ctx, popup_return, WY_PROP_RETURN_FOCUS, explicit_return), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, trigger_return, WY_ACTION_ACTIVATE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(is_open(popup_return) && is_expanded(trigger_return));
  WY_TEST_CHECK(is_focused(return_child));
  capture = OverlayQueryCapture{};
  WY_TEST_CHECK_EQ(wy_component_query(ctx, popup_return, WY_QUERY_OVERLAY_LAYER, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK_EQ(capture.layer.return_focus, explicit_return);
  WY_TEST_CHECK_EQ(get_value(popup_return, WY_PROP_RETURN_FOCUS).handle, explicit_return);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, trigger_return, WY_ACTION_ACTIVATE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(!is_open(popup_return) && !is_expanded(trigger_return));
  WY_TEST_CHECK(is_focused(explicit_return));

  const wy_component trigger_fallback = create_button(root, 200.0f, 200.0f, 70.0f, 24.0f);
  const wy_component popup_fallback = CreateType(ctx, WY_TYPE_POPUP, root);
  const wy_component fallback_content =
      CreateType(ctx, WY_TYPE_CONTAINER, popup_fallback, &return_content_style);
  const wy_component fallback_child =
      CreateType(ctx, WY_TYPE_BUTTON, fallback_content, &return_child_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup_fallback, WY_PROP_FOCUS_TRAP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup_fallback, WY_PROP_TRIGGER, trigger_fallback),
                   WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, trigger_fallback, WY_ACTION_ACTIVATE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(is_open(popup_fallback) && is_expanded(trigger_fallback));
  WY_TEST_CHECK(is_focused(fallback_child));
  capture = OverlayQueryCapture{};
  WY_TEST_CHECK_EQ(wy_component_query(ctx, popup_fallback, WY_QUERY_OVERLAY_LAYER, nullptr, 0,
                                      CaptureOverlayQuery, &capture),
                   WY_OK);
  WY_TEST_CHECK_EQ(capture.layer.return_focus, trigger_fallback);
  WY_TEST_CHECK_EQ(get_value(popup_fallback, WY_PROP_RETURN_FOCUS).handle, trigger_fallback);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, trigger_fallback, WY_ACTION_ACTIVATE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(!is_open(popup_fallback) && !is_expanded(trigger_fallback));
  WY_TEST_CHECK(is_focused(trigger_fallback));
  WY_TEST_CHECK_EQ(get_value(popup_fallback, WY_PROP_RETURN_FOCUS).handle, 0u);

  // Modal and Notification share the trigger contract. The Modal remains
  // toggleable through its own trigger while trapping.
  const wy_style modal_style = make_abs(200.0f, 130.0f, 140.0f, 80.0f);
  const wy_component modal = CreateType(ctx, WY_TYPE_MODAL, root, &modal_style);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, modal, WY_PROP_TRIGGER, trigger2), WY_OK);
  WY_TEST_CHECK_EQ(get_trigger(modal), trigger2);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, trigger2, WY_ACTION_ACTIVATE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(is_open(modal) && is_expanded(trigger2));
  WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, trigger2, WY_A11Y_ACTION_ACTIVATE, 0.0f), WY_OK);
  WY_TEST_CHECK(!is_open(modal) && !is_expanded(trigger2));
  WY_TEST_CHECK_EQ(get_value(modal, WY_PROP_LAST_DISMISS_REASON).i64,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, trigger2, WY_ACTION_ACTIVATE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 160.0f, 32.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 160.0f, 32.0f, 1), WY_OK);
  WY_TEST_CHECK(!is_open(modal) && !is_expanded(trigger2));

  const wy_component notification = CreateType(ctx, WY_TYPE_NOTIFICATION, root);
  WY_TEST_CHECK_EQ(wy_component_attach_trigger(ctx, notification, trigger3), WY_OK);
  WY_TEST_CHECK_EQ(get_trigger(notification), trigger3);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, trigger3, WY_ACTION_ACTIVATE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(is_open(notification) && is_expanded(trigger3));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, trigger3, WY_ACTION_ACTIVATE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(!is_open(notification) && !is_expanded(trigger3));
  WY_TEST_CHECK_EQ(get_value(notification, WY_PROP_LAST_DISMISS_REASON).i64,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE));
  WY_TEST_CHECK_EQ(wy_component_detach_trigger(ctx, notification), WY_OK);
  WY_TEST_CHECK_EQ(get_trigger(notification), 0u);

  // Trigger destroy while open closes with reason 9 and notifies the overlay.
  const wy_component destroy_trigger = create_button(root, 20.0f, 120.0f, 70.0f, 24.0f);
  const wy_component destroy_popup = CreateType(ctx, WY_TYPE_POPUP, root);
  const wy_component destroy_content =
      CreateType(ctx, WY_TYPE_CONTAINER, destroy_popup, &return_content_style);
  WY_TEST_CHECK(destroy_content != 0);
  TriggerChangedLog destroy_log;
  wy_subscription destroy_log_sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe_event(ctx, destroy_popup, WY_EVENT_TRIGGER_CHANGED,
                                   RecordTriggerChanged, &destroy_log, &destroy_log_sub),
      WY_OK);
  OverlayDismissProbe destroy_probe;
  wy_subscription destroy_probe_sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, destroy_popup, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE), 0,
                             ObserveDismissProbe, &destroy_probe, &destroy_probe_sub),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_attach_trigger(ctx, destroy_popup, destroy_trigger), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, destroy_trigger, WY_ACTION_ACTIVATE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(is_open(destroy_popup) && is_expanded(destroy_trigger));
  destroy_log = TriggerChangedLog{};
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, destroy_trigger), WY_OK);
  WY_TEST_CHECK_EQ(get_trigger(destroy_popup), 0u);
  WY_TEST_CHECK_EQ(destroy_log.count, 1);
  WY_TEST_CHECK_EQ(destroy_log.targets[0], destroy_popup);
  WY_TEST_CHECK_EQ(destroy_log.payloads[0], 0);
  WY_TEST_CHECK_EQ(destroy_probe.requests, 1);
  WY_TEST_CHECK_EQ(destroy_probe.request_reason,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_DESTROYED));
  WY_TEST_CHECK_EQ(destroy_probe.dismissed, 1);
  WY_TEST_CHECK_EQ(destroy_probe.dismissed_reason,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_DESTROYED));
  WY_TEST_CHECK(!is_open(destroy_popup));
  WY_TEST_CHECK_EQ(get_value(destroy_popup, WY_PROP_LAST_DISMISS_REASON).i64,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_DESTROYED));

  // A vetoed trigger-destroy close keeps the overlay open with a detached trigger.
  const wy_component veto_trigger = create_button(root, 100.0f, 120.0f, 70.0f, 24.0f);
  const wy_component veto_popup = CreateType(ctx, WY_TYPE_POPUP, root);
  WY_TEST_CHECK(veto_popup != 0);
  OverlayDismissProbe veto_probe;
  wy_subscription veto_probe_sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, veto_popup, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE), 0,
                             ObserveDismissProbe, &veto_probe, &veto_probe_sub),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_attach_trigger(ctx, veto_popup, veto_trigger), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, veto_trigger, WY_ACTION_ACTIVATE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(is_open(veto_popup) && is_expanded(veto_trigger));
  veto_probe.veto = true;
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, veto_trigger), WY_OK);
  WY_TEST_CHECK_EQ(get_trigger(veto_popup), 0u);
  WY_TEST_CHECK(is_open(veto_popup));
  WY_TEST_CHECK_EQ(veto_probe.requests, 1);
  WY_TEST_CHECK_EQ(veto_probe.request_reason,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_DESTROYED));
  WY_TEST_CHECK_EQ(veto_probe.dismissed, 0);
  veto_probe.veto = false;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, veto_popup, WY_ACTION_HIDE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(!is_open(veto_popup));

  // Trigger destroy while closed detaches and emits without a close request.
  const wy_component closed_trigger = create_button(root, 180.0f, 120.0f, 70.0f, 24.0f);
  const wy_component closed_popup = CreateType(ctx, WY_TYPE_POPUP, root);
  WY_TEST_CHECK(closed_popup != 0);
  TriggerChangedLog closed_log;
  wy_subscription closed_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, closed_popup, WY_EVENT_TRIGGER_CHANGED,
                                                RecordTriggerChanged, &closed_log, &closed_sub),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_attach_trigger(ctx, closed_popup, closed_trigger), WY_OK);
  closed_log = TriggerChangedLog{};
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, closed_trigger), WY_OK);
  WY_TEST_CHECK_EQ(get_trigger(closed_popup), 0u);
  WY_TEST_CHECK(!is_open(closed_popup));
  WY_TEST_CHECK_EQ(closed_log.count, 1);
  WY_TEST_CHECK_EQ(closed_log.targets[0], closed_popup);
  WY_TEST_CHECK_EQ(closed_log.payloads[0], 0);

  // Overlay destroy detaches the trigger, clears EXPANDED, preserves trigger
  // accessibility metadata, and restores focus through the trigger fallback.
  const wy_component overlay_trigger = create_button(root, 250.0f, 120.0f, 70.0f, 24.0f);
  wy_a11y_info overlay_trigger_a11y = {};
  overlay_trigger_a11y.struct_size = sizeof(overlay_trigger_a11y);
  overlay_trigger_a11y.role = WY_A11Y_ROLE_BUTTON;
  overlay_trigger_a11y.flags = WY_A11Y_FOCUSABLE;
  overlay_trigger_a11y.name = "Open options";
  overlay_trigger_a11y.description = "Options menu";
  WY_TEST_CHECK_EQ(wy_component_set_a11y(ctx, overlay_trigger, &overlay_trigger_a11y), WY_OK);
  const wy_component overlay_popup = CreateType(ctx, WY_TYPE_POPUP, root);
  const wy_component overlay_content =
      CreateType(ctx, WY_TYPE_CONTAINER, overlay_popup, &return_content_style);
  const wy_component overlay_child =
      CreateType(ctx, WY_TYPE_BUTTON, overlay_content, &return_child_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, overlay_popup, WY_PROP_FOCUS_TRAP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_attach_trigger(ctx, overlay_popup, overlay_trigger), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, overlay_trigger, WY_ACTION_ACTIVATE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(is_open(overlay_popup) && is_expanded(overlay_trigger));
  WY_TEST_CHECK(is_focused(overlay_child));
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, overlay_popup), WY_OK);
  WY_TEST_CHECK(!is_expanded(overlay_trigger));
  WY_TEST_CHECK(is_focused(overlay_trigger));
  trigger_a11y = get_a11y(overlay_trigger);
  WY_TEST_CHECK_EQ(trigger_a11y.role, WY_A11Y_ROLE_BUTTON);
  WY_TEST_CHECK(std::strcmp(trigger_a11y.name, "Open options") == 0);
  WY_TEST_CHECK(std::strcmp(trigger_a11y.description, "Options menu") == 0);
  const wy_component reuse_popup = CreateType(ctx, WY_TYPE_POPUP, root);
  WY_TEST_CHECK_EQ(wy_component_attach_trigger(ctx, reuse_popup, overlay_trigger), WY_OK);
  WY_TEST_CHECK_EQ(get_trigger(reuse_popup), overlay_trigger);
  WY_TEST_CHECK_EQ(wy_component_detach_trigger(ctx, reuse_popup), WY_OK);

  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, changed_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, activated_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, dismiss_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, destroy_log_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, destroy_probe_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, veto_probe_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, closed_sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCompositeFocusAndSelection() {
  wy_context* ctx = MakeContext(480, 320);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  auto box_style = [](float w, float h, bool display_none = false) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.width.kind = WY_LENGTH_PX;
    style.width.value = w;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = h;
    if (display_none) {
      style.display = WY_DISPLAY_NONE;
    }
    return style;
  };
  auto make_button = [&](wy_component parent, const char* label, bool display_none = false) {
    const wy_style style = box_style(72.0f, 24.0f, display_none);
    const wy_component component = CreateType(ctx, WY_TYPE_BUTTON, parent, &style);
    WY_TEST_CHECK(component != 0);
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, component, WY_PROP_LABEL, label,
                                          static_cast<uint32_t>(std::strlen(label))),
                     WY_OK);
    return component;
  };
  auto get_value = [&](wy_component component, uint32_t prop) {
    wy_value value = wy_value_none();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
    return value;
  };
  auto get_i64 = [&](wy_component component, uint32_t prop) {
    const wy_value value = get_value(component, prop);
    WY_TEST_CHECK(value.kind == WY_VALUE_I64 || value.kind == WY_VALUE_INDEX);
    return value.i64;
  };
  auto get_bool = [&](wy_component component, uint32_t prop) {
    const wy_value value = get_value(component, prop);
    WY_TEST_CHECK(value.kind == WY_VALUE_BOOL);
    return value.u64 != 0;
  };
  auto set_key = [&](wy_component component, uint64_t key) {
    wy_value value = wy_value_u64(key);
    return wy_component_set(ctx, component, WY_PROP_COMPOSITE_ITEM_KEY, &value);
  };
  auto get_a11y = [&](wy_component component) {
    wy_a11y_info info = {};
    info.struct_size = sizeof(info);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, component, &info), WY_OK);
    return info;
  };
  auto is_selected = [&](wy_component component) {
    const wy_value value = get_value(component, WY_PROP_SELECTED);
    WY_TEST_CHECK(value.kind == WY_VALUE_BOOL);
    return value.u64 != 0;
  };
  auto component_state = [&](wy_component component) {
    uint64_t state = 0;
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, component, WY_QUERY_STATE, nullptr, 0,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           *static_cast<uint64_t*>(user) = item->value.u64;
                           return WY_QUERY_STOP;
                         },
                         &state),
                     WY_OK);
    return state;
  };
  auto is_focused = [&](wy_component component) { return get_bool(component, WY_PROP_FOCUSED); };
  auto query_state = [&](wy_component scope) {
    CompositeQueryCapture capture;
    WY_TEST_CHECK_EQ(wy_component_query(ctx, scope, WY_QUERY_COMPOSITE_STATE, nullptr, 0,
                                        CaptureCompositeQuery, &capture),
                     WY_OK);
    WY_TEST_CHECK(capture.got_state);
    return capture.state;
  };
  auto query_item = [&](wy_component scope, int64_t index) {
    CompositeQueryCapture capture;
    wy_value arg = wy_value_i64(index);
    WY_TEST_CHECK_EQ(wy_component_query(ctx, scope, WY_QUERY_COMPOSITE_ITEM, &arg, 1,
                                        CaptureCompositeQuery, &capture),
                     WY_OK);
    WY_TEST_CHECK(capture.got_item);
    return capture.item;
  };
  auto key_down = [&](int32_t key, uint32_t modifiers = 0) {
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, key, modifiers), WY_OK);
  };
  auto invoke_i64 = [&](wy_component component, uint32_t action, int64_t value) {
    wy_value arg = wy_value_i64(value);
    return wy_component_invoke(ctx, component, action, &arg, 1, nullptr);
  };
  auto invoke_i64_i64 = [&](wy_component component, uint32_t action, int64_t a, int64_t b) {
    wy_value args[2] = {wy_value_i64(a), wy_value_i64(b)};
    return wy_component_invoke(ctx, component, action, args, 2, nullptr);
  };

  const wy_component scope = CreateType(ctx, WY_TYPE_FOCUS_SCOPE, root);
  WY_TEST_CHECK(scope != 0);
  WY_TEST_CHECK(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_ORIENTATION,
                                     WY_COMPOSITE_ORIENTATION_BOTH) == WY_OK);
  const wy_component items[8] = {
      make_button(scope, "Alpha"),       make_button(scope, "Bravo"), make_button(scope, "Charlie"),
      make_button(scope, "Delta", true), make_button(scope, "Echo"),  make_button(scope, "Foxtrot"),
      make_button(scope, "Golf"),        make_button(scope, "Fox"),
  };
  WY_TEST_CHECK(wy_component_set_bool(ctx, items[1], WY_PROP_ENABLED, 0) == WY_OK);
  WY_TEST_CHECK(wy_component_set_bool(ctx, items[2], WY_PROP_VISIBLE, 0) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  CompositeEventLog log;
  wy_subscription log_sub = 0;
  const uint64_t composite_event_mask =
      WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_FOCUS) | WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_SELECTION);
  WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, scope, composite_event_mask, 0, RecordCompositeEvent,
                                          &log, &log_sub),
                   WY_OK);
  auto reset_log = [&]() { log = CompositeEventLog{}; };

  // Defaults, item universe flags, invalid values, unsupported types and action parsing.
  {
    const wy_composite_state state = query_state(scope);
    WY_TEST_CHECK_EQ(state.struct_size, WY_COMPOSITE_STATE_MIN_SIZE);
    WY_TEST_CHECK_EQ(state.orientation, WY_COMPOSITE_ORIENTATION_BOTH);
    WY_TEST_CHECK_EQ(state.selection_mode, WY_COMPOSITE_SELECTION_NONE);
    WY_TEST_CHECK_EQ(state.active_index, -1);
    WY_TEST_CHECK_EQ(state.focus_index, -1);
    WY_TEST_CHECK_EQ(state.item_count, 8);
    WY_TEST_CHECK_EQ(state.selected_count, 0);
    WY_TEST_CHECK_EQ(state.anchor_index, -1);
    WY_TEST_CHECK_EQ(state.active_component, 0u);
    WY_TEST_CHECK_EQ(state.active_key, 0u);
    WY_TEST_CHECK(get_bool(scope, WY_PROP_COMPOSITE_LOOP));
    WY_TEST_CHECK(!get_bool(scope, WY_PROP_COMPOSITE_FOLLOW_FOCUS));
    WY_TEST_CHECK(!get_bool(scope, WY_PROP_COMPOSITE_FOLLOW_SELECTION));
    WY_TEST_CHECK(!get_bool(scope, WY_PROP_COMPOSITE_RTL));
    WY_TEST_CHECK(get_bool(scope, WY_PROP_COMPOSITE_TYPEAHEAD));
    WY_TEST_CHECK_EQ(get_i64(scope, WY_PROP_COMPOSITE_PAGE_STRIDE), 1);
    WY_TEST_CHECK_EQ(get_i64(scope, WY_PROP_COMPOSITE_ACTIVE_INDEX), -1);
    const wy_composite_item item0 = query_item(scope, 0);
    WY_TEST_CHECK_EQ(item0.struct_size, WY_COMPOSITE_ITEM_MIN_SIZE);
    WY_TEST_CHECK_EQ(item0.index, 0);
    WY_TEST_CHECK_EQ(item0.component, items[0]);
    WY_TEST_CHECK_EQ(item0.flags, 0u);
    WY_TEST_CHECK((query_item(scope, 1).flags & WY_COMPOSITE_ITEM_DISABLED) != 0);
    WY_TEST_CHECK((query_item(scope, 2).flags & WY_COMPOSITE_ITEM_HIDDEN) != 0);
    WY_TEST_CHECK((query_item(scope, 3).flags & WY_COMPOSITE_ITEM_HIDDEN) != 0);
    WY_TEST_CHECK_EQ(query_item(scope, 4).flags, 0u);

    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_ORIENTATION, 3),
                     WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE, 4),
                     WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_PAGE_STRIDE, 0),
                     WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_ACTIVE_INDEX, -2),
                     WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_ACTIVE_INDEX, 8),
                     WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_ACTIVE_INDEX, 1),
                     WY_ERR_INVALID_STATE);

    wy_value scratch = wy_value_none();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, items[0], WY_PROP_COMPOSITE_ORIENTATION, &scratch),
                     WY_ERR_UNSUPPORTED);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, items[0], WY_PROP_COMPOSITE_LOOP, 1),
                     WY_ERR_UNSUPPORTED);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, items[0], WY_ACTION_COMPOSITE_HOME, nullptr, 0, nullptr),
        WY_ERR_UNSUPPORTED);
    WY_TEST_CHECK_EQ(wy_component_query(ctx, items[0], WY_QUERY_COMPOSITE_STATE, nullptr, 0,
                                        CaptureCompositeQuery, nullptr),
                     WY_ERR_UNSUPPORTED);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SET_ACTIVE, nullptr, 0, nullptr),
        WY_ERR_INVALID_ARGUMENT);
    wy_value wrong = wy_value_str("bad", 3);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SET_ACTIVE, &wrong, 1, nullptr),
        WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(invoke_i64_i64(scope, WY_ACTION_COMPOSITE_SELECT, 0, 9),
                     WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_TYPEAHEAD, nullptr, 0, nullptr),
        WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(invoke_i64(scope, WY_ACTION_COMPOSITE_SELECT, 0), WY_ERR_UNSUPPORTED);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT_ALL, nullptr, 0, nullptr),
        WY_ERR_UNSUPPORTED);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr), WY_OK);
    CompositeQueryCapture bad_item;
    wy_value bad_index = wy_value_i64(8);
    WY_TEST_CHECK_EQ(wy_component_query(ctx, scope, WY_QUERY_COMPOSITE_ITEM, &bad_index, 1,
                                        CaptureCompositeQuery, &bad_item),
                     WY_ERR_NOT_FOUND);
    wy_value negative_index = wy_value_i64(-1);
    WY_TEST_CHECK_EQ(wy_component_query(ctx, scope, WY_QUERY_COMPOSITE_ITEM, &negative_index, 1,
                                        CaptureCompositeQuery, &bad_item),
                     WY_ERR_INVALID_ARGUMENT);
  }

  // Focus enters item -> active index/key sync; roving retention; navigation keys.
  {
    reset_log();
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, items[0], WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    wy_composite_state state = query_state(scope);
    WY_TEST_CHECK_EQ(state.active_index, 0);
    WY_TEST_CHECK_EQ(state.focus_index, 0);
    WY_TEST_CHECK_EQ(state.active_component, items[0]);
    WY_TEST_CHECK(state.active_key != 0);
    WY_TEST_CHECK_EQ(query_item(scope, 0).key, state.active_key);
    WY_TEST_CHECK((query_item(scope, 0).flags & WY_COMPOSITE_ITEM_ACTIVE) != 0);
    WY_TEST_CHECK((query_item(scope, 0).flags & WY_COMPOSITE_ITEM_FOCUSED) != 0);
    WY_TEST_CHECK_EQ(log.count, 1);
    WY_TEST_CHECK_EQ(log.entries[0].event_id, WY_EVENT_COMPOSITE_ACTIVE_CHANGED);
    WY_TEST_CHECK_EQ(log.entries[0].payload, 0);
    WY_TEST_CHECK_EQ(log.entries[0].index, -1);
    const wy_component outside = make_button(root, "Outside");
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, outside, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    state = query_state(scope);
    WY_TEST_CHECK_EQ(state.active_index, 0);
    WY_TEST_CHECK_EQ(state.focus_index, -1);
    WY_TEST_CHECK_EQ(get_i64(scope, WY_PROP_FOCUS_INDEX), 0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, items[0], WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);

    reset_log();
    key_down(WY_KEY_RIGHT);
    state = query_state(scope);
    WY_TEST_CHECK_EQ(state.active_index, 4);
    WY_TEST_CHECK_EQ(state.focus_index, 4);
    WY_TEST_CHECK(is_focused(items[4]));
    WY_TEST_CHECK_EQ(log.count, 1);
    WY_TEST_CHECK_EQ(log.entries[0].event_id, WY_EVENT_COMPOSITE_ACTIVE_CHANGED);
    WY_TEST_CHECK_EQ(log.entries[0].payload, 4);
    WY_TEST_CHECK_EQ(log.entries[0].index, 0);

    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_LOOP, 0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, items[0], WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    reset_log();
    key_down(WY_KEY_LEFT);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 0);
    WY_TEST_CHECK_EQ(log.count, 0);
    key_down(WY_KEY_RIGHT);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 4);
    WY_TEST_CHECK_EQ(log.count, 1);

    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_ORIENTATION,
                                          WY_COMPOSITE_ORIENTATION_HORIZONTAL),
                     WY_OK);
    reset_log();
    key_down(WY_KEY_UP);
    key_down(WY_KEY_DOWN);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 4);
    WY_TEST_CHECK_EQ(log.count, 0);
    key_down(WY_KEY_RIGHT);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 5);
    WY_TEST_CHECK_EQ(log.count, 1);

    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_ORIENTATION,
                                          WY_COMPOSITE_ORIENTATION_VERTICAL),
                     WY_OK);
    reset_log();
    key_down(WY_KEY_RIGHT);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 5);
    WY_TEST_CHECK_EQ(log.count, 0);
    key_down(WY_KEY_DOWN);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 6);
    key_down(WY_KEY_UP);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 5);

    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_ORIENTATION,
                                          WY_COMPOSITE_ORIENTATION_BOTH),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_RTL, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, items[4], WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    reset_log();
    key_down(WY_KEY_LEFT);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 5);
    key_down(WY_KEY_RIGHT);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 4);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_RTL, 0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_LOOP, 1), WY_OK);
  }

  // Home/End/PageUp/PageDown, page stride, loop/clamp.
  {
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_PAGE_STRIDE, 2), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, items[0], WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    reset_log();
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_END, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 7);
    WY_TEST_CHECK(is_focused(items[7]));
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_HOME, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 0);
    reset_log();
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_PAGE_DOWN, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 5);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_PAGE_UP, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 0);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_PAGE_UP, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 6);

    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_LOOP, 0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, items[0], WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_PAGE_DOWN, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 5);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_PAGE_DOWN, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 7);
    reset_log();
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_PAGE_DOWN, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 7);
    WY_TEST_CHECK_EQ(log.count, 0);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_PAGE_UP, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 5);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_LOOP, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_PAGE_STRIDE, 1), WY_OK);
    key_down(WY_KEY_HOME);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 0);
    key_down(WY_KEY_END);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 7);
    key_down(WY_KEY_PAGE_UP);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 6);
  }

  // Typeahead: case-insensitive prefix, repeated same character cycles, resets.
  {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, items[0], WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    reset_log();
    key_down('f');
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 5);
    WY_TEST_CHECK(is_focused(items[5]));
    WY_TEST_CHECK_EQ(log.count, 1);
    WY_TEST_CHECK_EQ(log.entries[0].payload, 5);
    key_down('f');
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 7);
    key_down('f');
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 5);

    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, items[0], WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    reset_log();
    key_down('f');
    key_down('o');
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 7);
    WY_TEST_CHECK_EQ(log.count, 2);

    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, items[0], WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    key_down('G');
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 6);

    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, items[0], WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    reset_log();
    key_down('f');
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 5);
    key_down(WY_KEY_RIGHT);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 6);
    key_down('o');
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 6);
    WY_TEST_CHECK_EQ(log.count, 2);

    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, items[0], WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    reset_log();
    wy_value text_arg = wy_value_str("ech", 3);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_TYPEAHEAD, &text_arg, 1, nullptr),
        WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 4);
    WY_TEST_CHECK(is_focused(items[4]));
    WY_TEST_CHECK_EQ(log.count, 1);
    WY_TEST_CHECK_EQ(log.entries[0].payload, 4);
    wy_value empty_arg = wy_value_str("", 0);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_TYPEAHEAD, &empty_arg, 1, nullptr),
        WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 4);

    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_TYPEAHEAD, 0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, items[0], WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    reset_log();
    key_down('g');
    WY_TEST_CHECK_EQ(query_state(scope).active_index, 0);
    WY_TEST_CHECK_EQ(log.count, 0);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_TYPEAHEAD, 1), WY_OK);
  }

  // Selection modes, disabled/hidden rejection, clear/select-all, a11y/state mirroring.
  {
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                          WY_COMPOSITE_SELECTION_SINGLE),
                     WY_OK);
    WY_TEST_CHECK_EQ(get_i64(scope, WY_PROP_COMPOSITE_ACTIVE_INDEX), 0);
    reset_log();
    WY_TEST_CHECK_EQ(invoke_i64(scope, WY_ACTION_COMPOSITE_SELECT, 0), WY_OK);
    wy_composite_state state = query_state(scope);
    WY_TEST_CHECK_EQ(state.selected_count, 1);
    WY_TEST_CHECK(is_selected(items[0]));
    WY_TEST_CHECK((component_state(items[0]) & WY_COMPONENT_STATE_SELECTED) != 0);
    WY_TEST_CHECK((get_a11y(items[0]).flags & WY_A11Y_SELECTED) != 0);
    WY_TEST_CHECK_EQ(log.count, 1);
    WY_TEST_CHECK_EQ(log.entries[0].event_id, WY_EVENT_COMPOSITE_SELECTION_CHANGED);
    WY_TEST_CHECK_EQ(log.entries[0].payload, 1);
    WY_TEST_CHECK_EQ(log.entries[0].index, 0);
    reset_log();
    WY_TEST_CHECK_EQ(invoke_i64(scope, WY_ACTION_COMPOSITE_SELECT, 4), WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).selected_count, 1);
    WY_TEST_CHECK(!is_selected(items[0]));
    WY_TEST_CHECK((component_state(items[0]) & WY_COMPONENT_STATE_SELECTED) == 0);
    WY_TEST_CHECK(is_selected(items[4]));
    WY_TEST_CHECK((component_state(items[4]) & WY_COMPONENT_STATE_SELECTED) != 0);
    WY_TEST_CHECK_EQ(log.count, 1);
    WY_TEST_CHECK_EQ(log.entries[0].index, 4);
    WY_TEST_CHECK_EQ(invoke_i64(scope, WY_ACTION_COMPOSITE_SELECT, 1), WY_ERR_INVALID_STATE);
    WY_TEST_CHECK_EQ(invoke_i64(scope, WY_ACTION_COMPOSITE_SELECT, 2), WY_ERR_INVALID_STATE);
    WY_TEST_CHECK_EQ(invoke_i64(scope, WY_ACTION_COMPOSITE_SELECT, 99), WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT_ALL, nullptr, 0, nullptr),
        WY_ERR_UNSUPPORTED);
    reset_log();
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).selected_count, 0);
    WY_TEST_CHECK(!is_selected(items[4]));
    WY_TEST_CHECK_EQ(log.count, 1);
    WY_TEST_CHECK_EQ(log.entries[0].payload, 0);
    WY_TEST_CHECK_EQ(log.entries[0].index, -1);

    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                          WY_COMPOSITE_SELECTION_MULTIPLE),
                     WY_OK);
    WY_TEST_CHECK_EQ(invoke_i64(scope, WY_ACTION_COMPOSITE_SELECT, 0), WY_OK);
    WY_TEST_CHECK_EQ(invoke_i64_i64(scope, WY_ACTION_COMPOSITE_SELECT, 4, 1), WY_OK);
    WY_TEST_CHECK_EQ(invoke_i64_i64(scope, WY_ACTION_COMPOSITE_SELECT, 6, 1), WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).selected_count, 3);
    WY_TEST_CHECK(is_selected(items[0]) && is_selected(items[4]) && is_selected(items[6]));
    reset_log();
    WY_TEST_CHECK_EQ(invoke_i64_i64(scope, WY_ACTION_COMPOSITE_SELECT, 4, 1), WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).selected_count, 2);
    WY_TEST_CHECK(!is_selected(items[4]));
    WY_TEST_CHECK_EQ(log.count, 1);
    WY_TEST_CHECK_EQ(log.entries[0].payload, 2);
    WY_TEST_CHECK_EQ(log.entries[0].index, 4);
    WY_TEST_CHECK_EQ(invoke_i64_i64(scope, WY_ACTION_COMPOSITE_SELECT, 7, 0), WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).selected_count, 1);
    WY_TEST_CHECK(is_selected(items[7]));
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr), WY_OK);
    reset_log();
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT_ALL, nullptr, 0, nullptr),
        WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).selected_count, 5);
    WY_TEST_CHECK(is_selected(items[0]) && is_selected(items[4]) && is_selected(items[5]) &&
                  is_selected(items[6]) && is_selected(items[7]));
    WY_TEST_CHECK(!is_selected(items[1]) && !is_selected(items[2]) && !is_selected(items[3]));
    WY_TEST_CHECK_EQ(log.count, 1);
    WY_TEST_CHECK_EQ(log.entries[0].payload, 5);
    WY_TEST_CHECK_EQ(log.entries[0].index, -1);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr), WY_OK);

    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                          WY_COMPOSITE_SELECTION_RANGE),
                     WY_OK);
    reset_log();
    WY_TEST_CHECK_EQ(invoke_i64(scope, WY_ACTION_COMPOSITE_SELECT, 4), WY_OK);
    state = query_state(scope);
    WY_TEST_CHECK_EQ(state.selected_count, 1);
    WY_TEST_CHECK_EQ(state.anchor_index, 4);
    WY_TEST_CHECK((query_item(scope, 4).flags & WY_COMPOSITE_ITEM_RANGE_ANCHOR) != 0);
    reset_log();
    WY_TEST_CHECK_EQ(invoke_i64_i64(scope, WY_ACTION_COMPOSITE_SELECT, 6, 2), WY_OK);
    state = query_state(scope);
    WY_TEST_CHECK_EQ(state.selected_count, 3);
    WY_TEST_CHECK_EQ(state.anchor_index, 4);
    WY_TEST_CHECK(is_selected(items[4]) && is_selected(items[5]) && is_selected(items[6]));
    WY_TEST_CHECK_EQ(log.count, 1);
    WY_TEST_CHECK_EQ(log.entries[0].payload, 3);
    WY_TEST_CHECK_EQ(log.entries[0].index, 6);
    reset_log();
    WY_TEST_CHECK_EQ(invoke_i64_i64(scope, WY_ACTION_COMPOSITE_SELECT, 0, 2), WY_OK);
    state = query_state(scope);
    WY_TEST_CHECK_EQ(state.selected_count, 2);
    WY_TEST_CHECK_EQ(state.anchor_index, 4);
    WY_TEST_CHECK(is_selected(items[0]) && is_selected(items[4]));
    WY_TEST_CHECK(!is_selected(items[5]));
    WY_TEST_CHECK_EQ(invoke_i64(scope, WY_ACTION_COMPOSITE_SELECT, 6), WY_OK);
    state = query_state(scope);
    WY_TEST_CHECK_EQ(state.selected_count, 1);
    WY_TEST_CHECK_EQ(state.anchor_index, 6);
    WY_TEST_CHECK(is_selected(items[6]));
    reset_log();
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr), WY_OK);
    state = query_state(scope);
    WY_TEST_CHECK_EQ(state.selected_count, 0);
    WY_TEST_CHECK_EQ(state.anchor_index, -1);
    WY_TEST_CHECK_EQ(log.count, 1);
    WY_TEST_CHECK_EQ(log.entries[0].payload, 0);
    WY_TEST_CHECK_EQ(log.entries[0].index, -1);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT_ALL, nullptr, 0, nullptr),
        WY_OK);
    state = query_state(scope);
    WY_TEST_CHECK_EQ(state.selected_count, 5);
    WY_TEST_CHECK_EQ(state.anchor_index, 0);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                          WY_COMPOSITE_SELECTION_MULTIPLE),
                     WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT_ALL, nullptr, 0, nullptr),
        WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).selected_count, 5);
    reset_log();
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                          WY_COMPOSITE_SELECTION_NONE),
                     WY_OK);
    WY_TEST_CHECK_EQ(query_state(scope).selected_count, 0);
    WY_TEST_CHECK(!is_selected(items[0]) && !is_selected(items[4]));
    WY_TEST_CHECK_EQ(log.count, 1);
    WY_TEST_CHECK_EQ(log.entries[0].event_id, WY_EVENT_COMPOSITE_SELECTION_CHANGED);
  }

  // Follow-focus (single/multiple/range shift extension) and follow-selection ordering.
  {
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                          WY_COMPOSITE_SELECTION_SINGLE),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_FOLLOW_FOCUS, 1), WY_OK);
    WY_TEST_CHECK_EQ(invoke_i64(scope, WY_ACTION_COMPOSITE_SET_ACTIVE, 0), WY_OK);
    WY_TEST_CHECK(is_selected(items[0]));
    reset_log();
    key_down(WY_KEY_RIGHT);
    wy_composite_state state = query_state(scope);
    WY_TEST_CHECK_EQ(state.active_index, 4);
    WY_TEST_CHECK_EQ(state.selected_count, 1);
    WY_TEST_CHECK(is_selected(items[4]) && !is_selected(items[0]));
    WY_TEST_CHECK_EQ(log.count, 2);
    WY_TEST_CHECK_EQ(log.entries[0].event_id, WY_EVENT_COMPOSITE_ACTIVE_CHANGED);
    WY_TEST_CHECK_EQ(log.entries[0].payload, 4);
    WY_TEST_CHECK_EQ(log.entries[1].event_id, WY_EVENT_COMPOSITE_SELECTION_CHANGED);
    WY_TEST_CHECK_EQ(log.entries[1].payload, 1);
    WY_TEST_CHECK_EQ(log.entries[1].index, 4);

    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                          WY_COMPOSITE_SELECTION_MULTIPLE),
                     WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(invoke_i64(scope, WY_ACTION_COMPOSITE_SET_ACTIVE, 0), WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr), WY_OK);
    reset_log();
    key_down(WY_KEY_RIGHT);
    state = query_state(scope);
    WY_TEST_CHECK_EQ(state.active_index, 4);
    WY_TEST_CHECK_EQ(state.selected_count, 1);
    WY_TEST_CHECK(is_selected(items[4]));
    key_down(WY_KEY_RIGHT);
    state = query_state(scope);
    WY_TEST_CHECK_EQ(state.active_index, 5);
    WY_TEST_CHECK_EQ(state.selected_count, 2);
    WY_TEST_CHECK(is_selected(items[4]) && is_selected(items[5]));
    WY_TEST_CHECK_EQ(log.count, 4);

    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                          WY_COMPOSITE_SELECTION_RANGE),
                     WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(invoke_i64(scope, WY_ACTION_COMPOSITE_SET_ACTIVE, 4), WY_OK);
    state = query_state(scope);
    WY_TEST_CHECK_EQ(state.anchor_index, 4);
    WY_TEST_CHECK_EQ(state.selected_count, 1);
    reset_log();
    key_down(WY_KEY_RIGHT, WY_MOD_SHIFT);
    state = query_state(scope);
    WY_TEST_CHECK_EQ(state.active_index, 5);
    WY_TEST_CHECK_EQ(state.anchor_index, 4);
    WY_TEST_CHECK_EQ(state.selected_count, 2);
    WY_TEST_CHECK(is_selected(items[4]) && is_selected(items[5]));
    WY_TEST_CHECK_EQ(log.count, 2);
    WY_TEST_CHECK_EQ(log.entries[0].event_id, WY_EVENT_COMPOSITE_ACTIVE_CHANGED);
    WY_TEST_CHECK_EQ(log.entries[1].event_id, WY_EVENT_COMPOSITE_SELECTION_CHANGED);
    reset_log();
    key_down(WY_KEY_RIGHT, WY_MOD_SHIFT);
    state = query_state(scope);
    WY_TEST_CHECK_EQ(state.active_index, 6);
    WY_TEST_CHECK_EQ(state.anchor_index, 4);
    WY_TEST_CHECK_EQ(state.selected_count, 3);
    WY_TEST_CHECK(is_selected(items[4]) && is_selected(items[5]) && is_selected(items[6]));
    key_down(WY_KEY_RIGHT);
    state = query_state(scope);
    WY_TEST_CHECK_EQ(state.active_index, 7);
    WY_TEST_CHECK_EQ(state.anchor_index, 7);
    WY_TEST_CHECK_EQ(state.selected_count, 1);
    WY_TEST_CHECK(is_selected(items[7]) && !is_selected(items[4]));

    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                          WY_COMPOSITE_SELECTION_SINGLE),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_FOLLOW_FOCUS, 0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_FOLLOW_SELECTION, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(invoke_i64(scope, WY_ACTION_COMPOSITE_SET_ACTIVE, 0), WY_OK);
    reset_log();
    WY_TEST_CHECK_EQ(invoke_i64(scope, WY_ACTION_COMPOSITE_SELECT, 5), WY_OK);
    state = query_state(scope);
    WY_TEST_CHECK_EQ(state.active_index, 5);
    WY_TEST_CHECK_EQ(state.focus_index, 5);
    WY_TEST_CHECK_EQ(state.selected_count, 1);
    WY_TEST_CHECK(is_selected(items[5]));
    WY_TEST_CHECK(is_focused(items[5]));
    WY_TEST_CHECK_EQ(log.count, 2);
    WY_TEST_CHECK_EQ(log.entries[0].event_id, WY_EVENT_COMPOSITE_ACTIVE_CHANGED);
    WY_TEST_CHECK_EQ(log.entries[0].payload, 5);
    WY_TEST_CHECK_EQ(log.entries[0].index, 0);
    WY_TEST_CHECK_EQ(log.entries[1].event_id, WY_EVENT_COMPOSITE_SELECTION_CHANGED);
    WY_TEST_CHECK_EQ(log.entries[1].payload, 1);
    WY_TEST_CHECK_EQ(log.entries[1].index, 5);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_FOLLOW_SELECTION, 0),
                     WY_OK);
  }

  // Stable keys, key change remap, destroy fallback/events, duplicate-key transfer.
  {
    const wy_component key_scope = CreateType(ctx, WY_TYPE_FOCUS_SCOPE, root);
    WY_TEST_CHECK(key_scope != 0);
    const wy_component ka = make_button(key_scope, "KeyA");
    const wy_component kb = make_button(key_scope, "KeyB");
    const wy_component kc = make_button(key_scope, "KeyC");
    WY_TEST_CHECK_EQ(set_key(ka, 100), WY_OK);
    WY_TEST_CHECK_EQ(set_key(kb, 200), WY_OK);
    WY_TEST_CHECK_EQ(set_key(kc, 300), WY_OK);
    WY_TEST_CHECK_EQ(query_item(key_scope, 0).key, 100u);
    WY_TEST_CHECK_EQ(query_item(key_scope, 1).key, 200u);
    WY_TEST_CHECK_EQ(query_item(key_scope, 2).key, 300u);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, key_scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                          WY_COMPOSITE_SELECTION_SINGLE),
                     WY_OK);
    WY_TEST_CHECK_EQ(invoke_i64(key_scope, WY_ACTION_COMPOSITE_SET_ACTIVE, 1), WY_OK);
    WY_TEST_CHECK_EQ(invoke_i64(key_scope, WY_ACTION_COMPOSITE_SELECT, 1), WY_OK);
    wy_composite_state key_state = query_state(key_scope);
    WY_TEST_CHECK_EQ(key_state.active_key, 200u);
    WY_TEST_CHECK_EQ(key_state.active_index, 1);
    wy_value bad_key = wy_value_str("bad", 3);
    WY_TEST_CHECK_EQ(wy_component_set(ctx, kb, WY_PROP_COMPOSITE_ITEM_KEY, &bad_key),
                     WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(set_key(kb, 201), WY_OK);
    key_state = query_state(key_scope);
    WY_TEST_CHECK_EQ(key_state.active_key, 201u);
    WY_TEST_CHECK_EQ(key_state.active_index, 1);
    WY_TEST_CHECK_EQ(key_state.selected_count, 1);
    WY_TEST_CHECK_EQ(get_value(kb, WY_PROP_COMPOSITE_ITEM_KEY).u64, 201u);
    WY_TEST_CHECK(is_selected(kb));

    CompositeEventLog key_log;
    wy_subscription key_sub = 0;
    WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, key_scope, composite_event_mask, 0,
                                            RecordCompositeEvent, &key_log, &key_sub),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_component_destroy(ctx, kb), WY_OK);
    key_state = query_state(key_scope);
    WY_TEST_CHECK_EQ(key_state.item_count, 2);
    WY_TEST_CHECK_EQ(key_state.active_index, 1);
    WY_TEST_CHECK_EQ(key_state.active_component, kc);
    WY_TEST_CHECK_EQ(key_state.active_key, 300u);
    WY_TEST_CHECK_EQ(key_state.selected_count, 0);
    WY_TEST_CHECK(!is_selected(kc));
    WY_TEST_CHECK_EQ(key_log.count, 2);
    WY_TEST_CHECK_EQ(key_log.entries[0].event_id, WY_EVENT_COMPOSITE_ACTIVE_CHANGED);
    WY_TEST_CHECK_EQ(key_log.entries[0].payload, 1);
    WY_TEST_CHECK_EQ(key_log.entries[0].index, 1);
    WY_TEST_CHECK_EQ(key_log.entries[1].event_id, WY_EVENT_COMPOSITE_SELECTION_CHANGED);
    WY_TEST_CHECK_EQ(key_log.entries[1].payload, 0);
    WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, key_sub), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_destroy(ctx, kc), WY_OK);
    key_state = query_state(key_scope);
    WY_TEST_CHECK_EQ(key_state.active_index, 0);
    WY_TEST_CHECK_EQ(key_state.active_component, ka);
    WY_TEST_CHECK_EQ(query_state(key_scope).active_key, 100u);
    WY_TEST_CHECK_EQ(wy_component_destroy(ctx, ka), WY_OK);
    key_state = query_state(key_scope);
    WY_TEST_CHECK_EQ(key_state.item_count, 0);
    WY_TEST_CHECK_EQ(key_state.active_index, -1);
    WY_TEST_CHECK_EQ(key_state.active_component, 0u);
    WY_TEST_CHECK_EQ(key_state.active_key, 0u);
    WY_TEST_CHECK_EQ(key_state.selected_count, 0);
    WY_TEST_CHECK_EQ(key_state.anchor_index, -1);

    const wy_component dup_scope = CreateType(ctx, WY_TYPE_FOCUS_SCOPE, root);
    const wy_component d0 = make_button(dup_scope, "Dup0");
    const wy_component d1 = make_button(dup_scope, "Dup1");
    const wy_component d2 = make_button(dup_scope, "Dup2");
    WY_TEST_CHECK_EQ(set_key(d0, 500), WY_OK);
    WY_TEST_CHECK_EQ(set_key(d1, 500), WY_OK);
    WY_TEST_CHECK_EQ(set_key(d2, 600), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, dup_scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                          WY_COMPOSITE_SELECTION_SINGLE),
                     WY_OK);
    WY_TEST_CHECK_EQ(invoke_i64(dup_scope, WY_ACTION_COMPOSITE_SET_ACTIVE, 0), WY_OK);
    wy_composite_state dup_state = query_state(dup_scope);
    WY_TEST_CHECK_EQ(dup_state.active_index, 0);
    WY_TEST_CHECK_EQ(dup_state.active_component, d0);
    WY_TEST_CHECK_EQ(dup_state.active_key, 500u);
    WY_TEST_CHECK_EQ(invoke_i64(dup_scope, WY_ACTION_COMPOSITE_SELECT, 0), WY_OK);
    dup_state = query_state(dup_scope);
    WY_TEST_CHECK_EQ(dup_state.selected_count, 1);
    WY_TEST_CHECK(is_selected(d0) && !is_selected(d1));
    WY_TEST_CHECK_EQ(wy_component_destroy(ctx, d0), WY_OK);
    dup_state = query_state(dup_scope);
    WY_TEST_CHECK_EQ(dup_state.active_index, 0);
    WY_TEST_CHECK_EQ(dup_state.active_component, d1);
    WY_TEST_CHECK_EQ(dup_state.active_key, 500u);
    WY_TEST_CHECK_EQ(dup_state.selected_count, 1);
    WY_TEST_CHECK(is_selected(d1));
    WY_TEST_CHECK(!is_selected(d2));
    WY_TEST_CHECK_EQ(wy_component_destroy(ctx, dup_scope), WY_OK);
  }

  // Reentrant event callback destroying an item / attempting to destroy the scope.
  {
    const wy_component rt_scope = CreateType(ctx, WY_TYPE_FOCUS_SCOPE, root);
    WY_TEST_CHECK(rt_scope != 0);
    const wy_component rt0 = make_button(rt_scope, "Reentrant0");
    const wy_component rt1 = make_button(rt_scope, "Reentrant1");
    const wy_component rt2 = make_button(rt_scope, "Reentrant2");
    CompositeReentrantState rt_state;
    rt_state.ctx = ctx;
    rt_state.scope = rt_scope;
    rt_state.destroy_item = rt1;
    wy_subscription rt_sub = 0;
    WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, rt_scope, composite_event_mask, 0,
                                            ReentrantCompositeCallback, &rt_state, &rt_sub),
                     WY_OK);
    WY_TEST_CHECK_EQ(invoke_i64(rt_scope, WY_ACTION_COMPOSITE_SET_ACTIVE, 0), WY_OK);
    WY_TEST_CHECK(rt_state.fired);
    WY_TEST_CHECK_EQ(rt_state.scope_destroy_status, WY_ERR_REENTRANT);
    WY_TEST_CHECK_EQ(rt_state.item_destroy_status, WY_OK);
    const wy_composite_state rt_query = query_state(rt_scope);
    WY_TEST_CHECK_EQ(rt_query.item_count, 2);
    WY_TEST_CHECK_EQ(rt_query.active_index, 0);
    WY_TEST_CHECK_EQ(rt_query.active_component, rt0);
    WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, rt_sub), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_destroy(ctx, rt_scope), WY_OK);
    (void)rt2;
  }

  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, log_sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCompositeReviewRegressions() {
  auto abs_style = [](float x, float y, float w, float h, bool display_none = false) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.position = WY_POSITION_ABSOLUTE;
    style.left.kind = WY_LENGTH_PX;
    style.left.value = x;
    style.top.kind = WY_LENGTH_PX;
    style.top.value = y;
    style.width.kind = WY_LENGTH_PX;
    style.width.value = w;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = h;
    if (display_none) {
      style.display = WY_DISPLAY_NONE;
    }
    return style;
  };
  auto box_style = [](float w, float h, bool display_none = false) {
    static thread_local wy_style style;
    style = {};
    wy_style_init(&style, sizeof(style));
    style.width.kind = WY_LENGTH_PX;
    style.width.value = w;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = h;
    if (display_none) {
      style.display = WY_DISPLAY_NONE;
    }
    return &style;
  };
  auto make_button = [&](wy_context* ctx, wy_component parent, const char* label,
                         const wy_style* style = nullptr) {
    const wy_component item = CreateType(ctx, WY_TYPE_BUTTON, parent, style);
    WY_TEST_CHECK(item != 0);
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, item, WY_PROP_LABEL, label,
                                          static_cast<uint32_t>(std::strlen(label))),
                     WY_OK);
    return item;
  };
  auto get_value = [&](wy_context* ctx, wy_component component, uint32_t prop) {
    wy_value value = wy_value_none();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
    return value;
  };
  auto get_i64 = [&](wy_context* ctx, wy_component component, uint32_t prop) {
    const wy_value value = get_value(ctx, component, prop);
    WY_TEST_CHECK(value.kind == WY_VALUE_I64 || value.kind == WY_VALUE_INDEX);
    return value.i64;
  };
  auto is_selected = [&](wy_context* ctx, wy_component component) {
    const wy_value value = get_value(ctx, component, WY_PROP_SELECTED);
    WY_TEST_CHECK(value.kind == WY_VALUE_BOOL);
    return value.u64 != 0;
  };
  auto is_focused = [&](wy_context* ctx, wy_component component) {
    const wy_value value = get_value(ctx, component, WY_PROP_FOCUSED);
    WY_TEST_CHECK(value.kind == WY_VALUE_BOOL);
    return value.u64 != 0;
  };
  auto a11y_selected = [&](wy_context* ctx, wy_component component) {
    wy_a11y_info info = {};
    info.struct_size = sizeof(info);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, component, &info), WY_OK);
    return (info.flags & WY_A11Y_SELECTED) != 0;
  };
  auto component_state = [&](wy_context* ctx, wy_component component) {
    uint64_t state = 0;
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, component, WY_QUERY_STATE, nullptr, 0,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           *static_cast<uint64_t*>(user) = item->value.u64;
                           return WY_QUERY_STOP;
                         },
                         &state),
                     WY_OK);
    return state;
  };
  auto query_state = [&](wy_context* ctx, wy_component scope) {
    CompositeQueryCapture capture;
    WY_TEST_CHECK_EQ(wy_component_query(ctx, scope, WY_QUERY_COMPOSITE_STATE, nullptr, 0,
                                        CaptureCompositeQuery, &capture),
                     WY_OK);
    WY_TEST_CHECK(capture.got_state);
    return capture.state;
  };
  auto query_item = [&](wy_context* ctx, wy_component scope, int64_t index) {
    CompositeQueryCapture capture;
    wy_value arg = wy_value_i64(index);
    WY_TEST_CHECK_EQ(wy_component_query(ctx, scope, WY_QUERY_COMPOSITE_ITEM, &arg, 1,
                                        CaptureCompositeQuery, &capture),
                     WY_OK);
    WY_TEST_CHECK(capture.got_item);
    return capture.item;
  };
  auto add_focusable = [&](wy_context* ctx, wy_component scope, wy_component item) {
    wy_value arg = wy_value_handle(item);
    return wy_component_invoke(ctx, scope, WY_ACTION_ADD_FOCUSABLE, &arg, 1, nullptr);
  };
  auto remove_focusable = [&](wy_context* ctx, wy_component scope, wy_component item) {
    wy_value arg = wy_value_handle(item);
    return wy_component_invoke(ctx, scope, WY_ACTION_REMOVE_FOCUSABLE, &arg, 1, nullptr);
  };
  auto invoke_i64 = [&](wy_context* ctx, wy_component component, uint32_t action, int64_t value) {
    wy_value arg = wy_value_i64(value);
    return wy_component_invoke(ctx, component, action, &arg, 1, nullptr);
  };
  auto invoke_i64_i64 = [&](wy_context* ctx, wy_component component, uint32_t action, int64_t a,
                            int64_t b) {
    wy_value args[2] = {wy_value_i64(a), wy_value_i64(b)};
    return wy_component_invoke(ctx, component, action, args, 2, nullptr);
  };
  auto subscribe_events = [&](wy_context* ctx, wy_component component, CompositeEventLog* log) {
    wy_subscription sub = 0;
    const uint64_t mask =
        WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_FOCUS) | WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_SELECTION);
    WY_TEST_CHECK_EQ(
        wy_component_subscribe(ctx, component, mask, 0, RecordCompositeEvent, log, &sub), WY_OK);
    return sub;
  };

  // M1: focus inside a registered non-leaf item updates active and emits once.
  {
    wy_context* ctx = MakeContext(440, 280);
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component scope = CreateType(ctx, WY_TYPE_FOCUS_SCOPE, root);
      const wy_style container_style = abs_style(20.0f, 20.0f, 140.0f, 48.0f);
      const wy_component container = CreateType(ctx, WY_TYPE_CONTAINER, scope, &container_style);
      const wy_style child_style = abs_style(10.0f, 8.0f, 90.0f, 26.0f);
      const wy_component child = make_button(ctx, container, "Inner", &child_style);
      WY_TEST_CHECK_EQ(add_focusable(ctx, scope, container), WY_OK);
      const wy_style outside_style = abs_style(240.0f, 20.0f, 90.0f, 26.0f);
      const wy_component outside = make_button(ctx, root, "Outside", &outside_style);
      CompositeEventLog log;
      const wy_subscription sub = subscribe_events(ctx, scope, &log);

      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, child, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                       WY_OK);
      wy_composite_state state = query_state(ctx, scope);
      WY_TEST_CHECK_EQ(state.active_index, 0);
      WY_TEST_CHECK_EQ(state.focus_index, 0);
      WY_TEST_CHECK_EQ(state.active_component, container);
      WY_TEST_CHECK(state.active_key != 0);
      const wy_composite_item item0 = query_item(ctx, scope, 0);
      WY_TEST_CHECK((item0.flags & WY_COMPOSITE_ITEM_ACTIVE) != 0);
      WY_TEST_CHECK((item0.flags & WY_COMPOSITE_ITEM_FOCUSED) != 0);
      WY_TEST_CHECK_EQ(log.count, 1);
      WY_TEST_CHECK_EQ(log.entries[0].event_id, WY_EVENT_COMPOSITE_ACTIVE_CHANGED);
      WY_TEST_CHECK_EQ(log.entries[0].payload, 0);
      WY_TEST_CHECK_EQ(log.entries[0].index, -1);
      log = CompositeEventLog{};
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, child, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                       WY_OK);
      WY_TEST_CHECK_EQ(log.count, 0);

      // Pointer focus on the descendant with active cleared beforehand.
      WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, outside, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                       WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_ACTIVE_INDEX, -1), WY_OK);
      log = CompositeEventLog{};
      WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 55.0f, 40.0f, 0),
                       WY_OK);
      WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 55.0f, 40.0f, 1),
                       WY_OK);
      WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 55.0f, 40.0f, 1), WY_OK);
      WY_TEST_CHECK(is_focused(ctx, child));
      state = query_state(ctx, scope);
      WY_TEST_CHECK_EQ(state.active_index, 0);
      WY_TEST_CHECK_EQ(state.active_component, container);
      WY_TEST_CHECK_EQ(log.count, 1);
      WY_TEST_CHECK_EQ(log.entries[0].event_id, WY_EVENT_COMPOSITE_ACTIVE_CHANGED);

      // Tab/focus traversal into the descendant with active cleared.
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, outside, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                       WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_ACTIVE_INDEX, -1), WY_OK);
      log = CompositeEventLog{};
      WY_TEST_CHECK_EQ(wy_context_focus_next(ctx, 1), WY_OK);
      WY_TEST_CHECK(is_focused(ctx, child));
      state = query_state(ctx, scope);
      WY_TEST_CHECK_EQ(state.active_index, 0);
      WY_TEST_CHECK_EQ(state.active_component, container);
      WY_TEST_CHECK_EQ(log.count, 1);
      WY_TEST_CHECK_EQ(log.entries[0].event_id, WY_EVENT_COMPOSITE_ACTIVE_CHANGED);
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
      wy_context_destroy(ctx);
    }
  }

  // M2: direct WY_PROP_SELECTED writes route through composite selection.
  {
    wy_context* ctx = MakeContext(360, 240);
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component scope = CreateType(ctx, WY_TYPE_FOCUS_SCOPE, root);
      const wy_component a = make_button(ctx, scope, "A", box_style(80.0f, 24.0f));
      const wy_component b = make_button(ctx, scope, "B", box_style(80.0f, 24.0f));
      const wy_component c = make_button(ctx, scope, "C", box_style(80.0f, 24.0f));
      CompositeEventLog log;
      const wy_subscription sub = subscribe_events(ctx, scope, &log);

      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, a, WY_PROP_SELECTED, 1), WY_ERR_UNSUPPORTED);
      WY_TEST_CHECK_EQ(query_state(ctx, scope).selected_count, 0);
      WY_TEST_CHECK(!is_selected(ctx, a));
      WY_TEST_CHECK((component_state(ctx, a) & WY_COMPONENT_STATE_SELECTED) == 0);
      WY_TEST_CHECK(!a11y_selected(ctx, a));
      WY_TEST_CHECK_EQ(log.count, 0);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, a, WY_PROP_SELECTED, 0), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 0);

      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                            WY_COMPOSITE_SELECTION_SINGLE),
                       WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, a, WY_PROP_SELECTED, 1), WY_OK);
      wy_composite_state state = query_state(ctx, scope);
      WY_TEST_CHECK_EQ(state.selected_count, 1);
      WY_TEST_CHECK(is_selected(ctx, a));
      WY_TEST_CHECK((component_state(ctx, a) & WY_COMPONENT_STATE_SELECTED) != 0);
      WY_TEST_CHECK(a11y_selected(ctx, a));
      WY_TEST_CHECK_EQ(log.count, 1);
      WY_TEST_CHECK_EQ(log.entries[0].event_id, WY_EVENT_COMPOSITE_SELECTION_CHANGED);
      WY_TEST_CHECK_EQ(log.entries[0].payload, 1);
      WY_TEST_CHECK_EQ(log.entries[0].index, 0);

      log = CompositeEventLog{};
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, b, WY_PROP_SELECTED, 1), WY_OK);
      state = query_state(ctx, scope);
      WY_TEST_CHECK_EQ(state.selected_count, 1);
      WY_TEST_CHECK(!is_selected(ctx, a) && is_selected(ctx, b));
      WY_TEST_CHECK_EQ(log.count, 1);
      WY_TEST_CHECK_EQ(log.entries[0].payload, 1);
      WY_TEST_CHECK_EQ(log.entries[0].index, 1);

      log = CompositeEventLog{};
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, b, WY_PROP_SELECTED, 0), WY_OK);
      WY_TEST_CHECK_EQ(query_state(ctx, scope).selected_count, 0);
      WY_TEST_CHECK(!is_selected(ctx, b) && !a11y_selected(ctx, b));
      WY_TEST_CHECK_EQ(log.count, 1);
      WY_TEST_CHECK_EQ(log.entries[0].payload, 0);
      WY_TEST_CHECK_EQ(log.entries[0].index, 1);

      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, a, WY_PROP_SELECTED, 1), WY_OK);
      WY_TEST_CHECK_EQ(invoke_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 2), WY_OK);
      WY_TEST_CHECK(!is_selected(ctx, a) && is_selected(ctx, c));
      log = CompositeEventLog{};
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, a, WY_PROP_SELECTED, 0), WY_OK);
      WY_TEST_CHECK_EQ(query_state(ctx, scope).selected_count, 1);
      WY_TEST_CHECK(is_selected(ctx, c));
      WY_TEST_CHECK_EQ(log.count, 0);

      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_FOLLOW_SELECTION, 1),
                       WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, a, WY_PROP_SELECTED, 1), WY_OK);
      state = query_state(ctx, scope);
      WY_TEST_CHECK_EQ(state.active_index, 0);
      WY_TEST_CHECK(is_focused(ctx, a));
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_FOLLOW_SELECTION, 0),
                       WY_OK);

      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                            WY_COMPOSITE_SELECTION_MULTIPLE),
                       WY_OK);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr), WY_OK);
      log = CompositeEventLog{};
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, a, WY_PROP_SELECTED, 1), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, c, WY_PROP_SELECTED, 1), WY_OK);
      state = query_state(ctx, scope);
      WY_TEST_CHECK_EQ(state.selected_count, 2);
      WY_TEST_CHECK(is_selected(ctx, a) && is_selected(ctx, c));
      log = CompositeEventLog{};
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, a, WY_PROP_SELECTED, 0), WY_OK);
      state = query_state(ctx, scope);
      WY_TEST_CHECK_EQ(state.selected_count, 1);
      WY_TEST_CHECK(!is_selected(ctx, a) && is_selected(ctx, c));
      WY_TEST_CHECK_EQ(log.count, 1);
      WY_TEST_CHECK_EQ(log.entries[0].payload, 1);
      WY_TEST_CHECK_EQ(log.entries[0].index, 0);
      WY_TEST_CHECK_EQ(invoke_i64_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 1, 1), WY_OK);
      WY_TEST_CHECK(is_selected(ctx, b) && is_selected(ctx, c));
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
      wy_context_destroy(ctx);
    }
  }

  // M3: focusables mutations reconcile state and drop destroyed handles.
  {
    wy_context* ctx = MakeContext(400, 260);
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component scope = CreateType(ctx, WY_TYPE_FOCUS_SCOPE, root);
      const wy_component a = make_button(ctx, scope, "A", box_style(80.0f, 24.0f));
      const wy_component b = make_button(ctx, scope, "B", box_style(80.0f, 24.0f));
      WY_TEST_CHECK_EQ(add_focusable(ctx, scope, a), WY_OK);
      WY_TEST_CHECK_EQ(add_focusable(ctx, scope, b), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                            WY_COMPOSITE_SELECTION_SINGLE),
                       WY_OK);
      WY_TEST_CHECK_EQ(invoke_i64(ctx, scope, WY_ACTION_COMPOSITE_SET_ACTIVE, 0), WY_OK);
      WY_TEST_CHECK_EQ(invoke_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 0), WY_OK);
      CompositeEventLog log;
      const wy_subscription sub = subscribe_events(ctx, scope, &log);

      WY_TEST_CHECK_EQ(remove_focusable(ctx, scope, a), WY_OK);
      wy_composite_state state = query_state(ctx, scope);
      WY_TEST_CHECK_EQ(state.item_count, 1);
      WY_TEST_CHECK_EQ(state.selected_count, 0);
      WY_TEST_CHECK_EQ(state.active_index, 0);
      WY_TEST_CHECK_EQ(state.active_component, b);
      WY_TEST_CHECK(!is_selected(ctx, a) && !a11y_selected(ctx, a));
      WY_TEST_CHECK_EQ(log.count, 2);
      WY_TEST_CHECK_EQ(log.entries[0].event_id, WY_EVENT_COMPOSITE_ACTIVE_CHANGED);
      WY_TEST_CHECK_EQ(log.entries[1].event_id, WY_EVENT_COMPOSITE_SELECTION_CHANGED);

      log = CompositeEventLog{};
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_FOCUSABLES, nullptr, 0, nullptr), WY_OK);
      state = query_state(ctx, scope);
      WY_TEST_CHECK_EQ(state.item_count, 2);
      WY_TEST_CHECK_EQ(state.selected_count, 0);
      WY_TEST_CHECK(!is_selected(ctx, a) && !a11y_selected(ctx, a));
      WY_TEST_CHECK(!is_selected(ctx, b) && !a11y_selected(ctx, b));
      WY_TEST_CHECK_EQ(log.count, 1);
      WY_TEST_CHECK_EQ(log.entries[0].event_id, WY_EVENT_COMPOSITE_ACTIVE_CHANGED);

      const wy_component auto_scope = CreateType(ctx, WY_TYPE_FOCUS_SCOPE, root);
      const wy_component a2 = make_button(ctx, auto_scope, "A2", box_style(80.0f, 24.0f));
      const wy_component b2 = make_button(ctx, auto_scope, "B2", box_style(80.0f, 24.0f));
      make_button(ctx, auto_scope, "C2", box_style(80.0f, 24.0f));
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, auto_scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                            WY_COMPOSITE_SELECTION_SINGLE),
                       WY_OK);
      WY_TEST_CHECK_EQ(invoke_i64(ctx, auto_scope, WY_ACTION_COMPOSITE_SET_ACTIVE, 0), WY_OK);
      WY_TEST_CHECK_EQ(invoke_i64(ctx, auto_scope, WY_ACTION_COMPOSITE_SELECT, 0), WY_OK);
      CompositeEventLog auto_log;
      const wy_subscription auto_sub = subscribe_events(ctx, auto_scope, &auto_log);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, a2, WY_PROP_FOCUSABLE, 0), WY_OK);
      state = query_state(ctx, auto_scope);
      WY_TEST_CHECK_EQ(state.item_count, 2);
      WY_TEST_CHECK_EQ(state.selected_count, 0);
      WY_TEST_CHECK_EQ(state.active_component, b2);
      WY_TEST_CHECK(!is_selected(ctx, a2) && !a11y_selected(ctx, a2));
      WY_TEST_CHECK_EQ(auto_log.count, 2);
      auto_log = CompositeEventLog{};
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, a2, WY_PROP_FOCUSABLE, 1), WY_OK);
      state = query_state(ctx, auto_scope);
      WY_TEST_CHECK_EQ(state.item_count, 3);
      WY_TEST_CHECK_EQ(state.selected_count, 0);
      WY_TEST_CHECK(!is_selected(ctx, a2));
      WY_TEST_CHECK_EQ(auto_log.count, 1);

      const wy_component recycle_scope = CreateType(ctx, WY_TYPE_FOCUS_SCOPE, root);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, recycle_scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                            WY_COMPOSITE_SELECTION_SINGLE),
                       WY_OK);
      for (int iteration = 0; iteration < 16; ++iteration) {
        const wy_component item =
            make_button(ctx, recycle_scope, "Recycled", box_style(80.0f, 24.0f));
        WY_TEST_CHECK_EQ(add_focusable(ctx, recycle_scope, item), WY_OK);
        WY_TEST_CHECK_EQ(invoke_i64(ctx, recycle_scope, WY_ACTION_COMPOSITE_SET_ACTIVE, 0), WY_OK);
        WY_TEST_CHECK_EQ(invoke_i64(ctx, recycle_scope, WY_ACTION_COMPOSITE_SELECT, 0), WY_OK);
        WY_TEST_CHECK_EQ(wy_component_destroy(ctx, item), WY_OK);
        const wenyi::ComponentData* recycle_data = wenyi::DataFor(ctx, recycle_scope);
        WY_TEST_CHECK(recycle_data != nullptr);
        WY_TEST_CHECK(recycle_data->focusables.empty());
        WY_TEST_CHECK(recycle_data->composite_items.empty());
        state = query_state(ctx, recycle_scope);
        WY_TEST_CHECK_EQ(state.item_count, 0);
        WY_TEST_CHECK_EQ(state.selected_count, 0);
        WY_TEST_CHECK_EQ(state.active_index, -1);
      }
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, auto_sub), WY_OK);
      wy_context_destroy(ctx);
    }
  }

  // m1: selection-mode transitions clear stale anchors and normalize RANGE.
  {
    wy_context* ctx = MakeContext(360, 240);
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component scope = CreateType(ctx, WY_TYPE_FOCUS_SCOPE, root);
      const wy_component items[5] = {
          make_button(ctx, scope, "0", box_style(30.0f, 20.0f)),
          make_button(ctx, scope, "1", box_style(30.0f, 20.0f)),
          make_button(ctx, scope, "2", box_style(30.0f, 20.0f)),
          make_button(ctx, scope, "3", box_style(30.0f, 20.0f)),
          make_button(ctx, scope, "4", box_style(30.0f, 20.0f)),
      };
      CompositeEventLog log;
      const wy_subscription sub = subscribe_events(ctx, scope, &log);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                            WY_COMPOSITE_SELECTION_RANGE),
                       WY_OK);
      WY_TEST_CHECK_EQ(invoke_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 1), WY_OK);
      WY_TEST_CHECK_EQ(query_state(ctx, scope).anchor_index, 1);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                            WY_COMPOSITE_SELECTION_SINGLE),
                       WY_OK);
      wy_composite_state state = query_state(ctx, scope);
      WY_TEST_CHECK_EQ(state.anchor_index, -1);
      WY_TEST_CHECK_EQ(state.selected_count, 1);
      WY_TEST_CHECK((query_item(ctx, scope, 1).flags & WY_COMPOSITE_ITEM_RANGE_ANCHOR) == 0);

      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                            WY_COMPOSITE_SELECTION_RANGE),
                       WY_OK);
      state = query_state(ctx, scope);
      WY_TEST_CHECK_EQ(state.anchor_index, 1);
      WY_TEST_CHECK_EQ(state.selected_count, 1);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                            WY_COMPOSITE_SELECTION_MULTIPLE),
                       WY_OK);
      WY_TEST_CHECK_EQ(query_state(ctx, scope).anchor_index, 1);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(invoke_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 0), WY_OK);
      WY_TEST_CHECK_EQ(invoke_i64_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 4, 1), WY_OK);
      state = query_state(ctx, scope);
      WY_TEST_CHECK_EQ(state.selected_count, 2);
      WY_TEST_CHECK_EQ(state.anchor_index, 4);
      WY_TEST_CHECK(is_selected(ctx, items[0]) && is_selected(ctx, items[4]));
      log = CompositeEventLog{};
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                            WY_COMPOSITE_SELECTION_RANGE),
                       WY_OK);
      state = query_state(ctx, scope);
      WY_TEST_CHECK_EQ(state.selected_count, 1);
      WY_TEST_CHECK_EQ(state.anchor_index, 0);
      WY_TEST_CHECK(is_selected(ctx, items[0]) && !is_selected(ctx, items[4]));
      WY_TEST_CHECK_EQ(log.count, 1);
      WY_TEST_CHECK_EQ(log.entries[0].event_id, WY_EVENT_COMPOSITE_SELECTION_CHANGED);
      WY_TEST_CHECK_EQ(log.entries[0].payload, 1);
      WY_TEST_CHECK_EQ(invoke_i64_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 2, 2), WY_OK);
      WY_TEST_CHECK_EQ(query_state(ctx, scope).selected_count, 3);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                            WY_COMPOSITE_SELECTION_SINGLE),
                       WY_OK);
      state = query_state(ctx, scope);
      WY_TEST_CHECK_EQ(state.selected_count, 1);
      WY_TEST_CHECK_EQ(state.anchor_index, -1);
      WY_TEST_CHECK(is_selected(ctx, items[0]));
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
      wy_context_destroy(ctx);
    }
  }

  // T1.2-fix2: anchored MULTIPLE range semantics and RANGE/direct-write edges.
  {
    wy_context* ctx = MakeContext(360, 240);
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component scope = CreateType(ctx, WY_TYPE_FOCUS_SCOPE, root);
      const wy_component items[6] = {
          make_button(ctx, scope, "0", box_style(30.0f, 20.0f)),
          make_button(ctx, scope, "1", box_style(30.0f, 20.0f)),
          make_button(ctx, scope, "2", box_style(30.0f, 20.0f)),
          make_button(ctx, scope, "3", box_style(30.0f, 20.0f)),
          make_button(ctx, scope, "4", box_style(30.0f, 20.0f)),
          make_button(ctx, scope, "5", box_style(30.0f, 20.0f)),
      };
      auto expect_selection = [&](const bool expected[6], int64_t anchor) {
        const wy_composite_state state = query_state(ctx, scope);
        int64_t count = 0;
        for (int index = 0; index < 6; ++index) {
          WY_TEST_CHECK_EQ(is_selected(ctx, items[index]), expected[index]);
          if (expected[index]) {
            ++count;
          }
        }
        WY_TEST_CHECK_EQ(state.selected_count, count);
        WY_TEST_CHECK_EQ(state.anchor_index, anchor);
      };
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                            WY_COMPOSITE_SELECTION_MULTIPLE),
                       WY_OK);

      const bool only4[6] = {false, false, false, false, true, false};
      const bool range234[6] = {false, false, true, true, true, false};
      const bool range1234[6] = {false, true, true, true, true, false};
      const bool range12345[6] = {false, true, true, true, true, true};
      WY_TEST_CHECK_EQ(invoke_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 4), WY_OK);
      expect_selection(only4, 4);
      WY_TEST_CHECK_EQ(invoke_i64_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 2, 2), WY_OK);
      expect_selection(range234, 4);
      WY_TEST_CHECK_EQ(invoke_i64_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 1, 2), WY_OK);
      expect_selection(range1234, 4);
      WY_TEST_CHECK_EQ(invoke_i64_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 5, 2), WY_OK);
      expect_selection(range12345, 4);

      // Empty selection EXTEND establishes anchor at target, not at prefix zero.
      const bool empty[6] = {false, false, false, false, false, false};
      const bool only2[6] = {false, false, true, false, false, false};
      const bool range02[6] = {true, true, true, false, false, false};
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr), WY_OK);
      expect_selection(empty, -1);
      WY_TEST_CHECK_EQ(invoke_i64_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 2, 2), WY_OK);
      expect_selection(only2, 2);
      WY_TEST_CHECK_EQ(invoke_i64_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 0, 2), WY_OK);
      expect_selection(range02, 2);

      // MULTIPLE toggle sets/clears anchors and REPLACE anchors the target.
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(invoke_i64_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 4, 1), WY_OK);
      expect_selection(only4, 4);
      WY_TEST_CHECK_EQ(invoke_i64_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 2, 2), WY_OK);
      expect_selection(range234, 4);
      const bool sparse24[6] = {false, false, true, false, true, false};
      WY_TEST_CHECK_EQ(invoke_i64_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 3, 1), WY_OK);
      expect_selection(sparse24, 4);
      WY_TEST_CHECK_EQ(invoke_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 1), WY_OK);
      const bool only1[6] = {false, true, false, false, false, false};
      expect_selection(only1, 1);

      // RANGE extension, toggle/replace, and direct WY_PROP_SELECTED behavior.
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                            WY_COMPOSITE_SELECTION_RANGE),
                       WY_OK);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(invoke_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 4), WY_OK);
      expect_selection(only4, 4);
      WY_TEST_CHECK_EQ(invoke_i64_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 2, 2), WY_OK);
      expect_selection(range234, 4);
      WY_TEST_CHECK_EQ(invoke_i64_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 4, 1), WY_OK);
      expect_selection(only4, 4);
      WY_TEST_CHECK_EQ(invoke_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 1), WY_OK);
      expect_selection(only1, 1);
      WY_TEST_CHECK_EQ(invoke_i64_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 3, 2), WY_OK);
      const bool range123[6] = {false, true, true, true, false, false};
      expect_selection(range123, 1);

      // Direct false on an unselected RANGE item preserves the live anchor;
      // true on an already-selected item preserves the current interval.
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, items[0], WY_PROP_SELECTED, 0), WY_OK);
      expect_selection(range123, 1);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, items[2], WY_PROP_SELECTED, 1), WY_OK);
      expect_selection(range123, 1);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, items[1], WY_PROP_SELECTED, 0), WY_OK);
      expect_selection(empty, -1);

      // Standalone WY_PROP_SELECTED remains independent of sibling FocusScope
      // mirroring and round-trips property/state/a11y.
      const wy_component standalone = make_button(ctx, root, "Standalone", box_style(70.0f, 20.0f));
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, standalone, WY_PROP_SELECTED, 1), WY_OK);
      WY_TEST_CHECK(is_selected(ctx, standalone));
      WY_TEST_CHECK((component_state(ctx, standalone) & WY_COMPONENT_STATE_SELECTED) != 0);
      WY_TEST_CHECK(a11y_selected(ctx, standalone));
      WY_TEST_CHECK_EQ(invoke_i64(ctx, scope, WY_ACTION_COMPOSITE_SELECT, 0), WY_OK);
      WY_TEST_CHECK(is_selected(ctx, standalone));
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, standalone, WY_PROP_SELECTED, 0), WY_OK);
      WY_TEST_CHECK(!is_selected(ctx, standalone));
      WY_TEST_CHECK((component_state(ctx, standalone) & WY_COMPONENT_STATE_SELECTED) == 0);
      WY_TEST_CHECK(!a11y_selected(ctx, standalone));
      wy_context_destroy(ctx);
    }
  }

  // m2: typeahead uses locale-independent Unicode case folding.
  {
    wy_context* ctx = MakeContext(360, 240);
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component scope = CreateType(ctx, WY_TYPE_FOCUS_SCOPE, root);
      const wy_component eclair = make_button(ctx, scope,
                                              "\xC3\x89"
                                              "clair",
                                              box_style(70.0f, 20.0f));
      const wy_component zebra = make_button(ctx, scope, "Zebra", box_style(70.0f, 20.0f));
      make_button(ctx, scope,
                  "\xD0\x96"
                  "ук",
                  box_style(70.0f, 20.0f));
      CompositeEventLog log;
      const wy_subscription sub = subscribe_events(ctx, scope, &log);
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, zebra, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                       WY_OK);
      WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, 0x00E9, 0), WY_OK);
      WY_TEST_CHECK_EQ(query_state(ctx, scope).active_component, eclair);
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, zebra, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                       WY_OK);
      WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, 0x0416, 0), WY_OK);
      WY_TEST_CHECK_EQ(query_state(ctx, scope).active_index, 2);
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, zebra, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                       WY_OK);
      wy_value arg = wy_value_str(
          "\xC3\x89"
          "C",
          3);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_TYPEAHEAD, &arg, 1, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(query_state(ctx, scope).active_component, eclair);
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
      wy_context_destroy(ctx);
    }
  }

  // n1: FOCUS_INDEX falls back to the legacy focusable order when active is unset.
  {
    wy_context* ctx = MakeContext(320, 200);
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component scope = CreateType(ctx, WY_TYPE_FOCUS_SCOPE, root);
      const wy_component disabled = make_button(ctx, scope, "Disabled", box_style(70.0f, 20.0f));
      const wy_component enabled = make_button(ctx, scope, "Enabled", box_style(70.0f, 20.0f));
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, disabled, WY_PROP_ENABLED, 0), WY_OK);
      WY_TEST_CHECK_EQ(add_focusable(ctx, scope, disabled), WY_OK);
      WY_TEST_CHECK_EQ(add_focusable(ctx, scope, enabled), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, enabled, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                       WY_OK);
      WY_TEST_CHECK_EQ(query_state(ctx, scope).active_index, 1);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_ACTIVE_INDEX, -1), WY_OK);
      WY_TEST_CHECK_EQ(query_state(ctx, scope).focus_index, 1);
      WY_TEST_CHECK_EQ(get_i64(ctx, scope, WY_PROP_FOCUS_INDEX), 0);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, disabled, WY_PROP_ENABLED, 1), WY_OK);
      WY_TEST_CHECK_EQ(get_i64(ctx, scope, WY_PROP_FOCUS_INDEX), 1);
      (void)disabled;
      wy_context_destroy(ctx);
    }
  }

  // B1: event-dispatch snapshot storage is per context; a callback in context A
  // dispatching into context B must not clobber A's active snapshot.
  {
    wy_context* ctx_a = MakeContext(320, 200);
    wy_context* ctx_b = MakeContext(320, 200);
    WY_TEST_CHECK(ctx_a != nullptr && ctx_b != nullptr);
    if (ctx_a != nullptr && ctx_b != nullptr) {
      const wy_component root_a = wy_context_root(ctx_a);
      const wy_component root_b = wy_context_root(ctx_b);
      const wy_component scope_a = CreateType(ctx_a, WY_TYPE_FOCUS_SCOPE, root_a);
      const wy_component scope_b = CreateType(ctx_b, WY_TYPE_FOCUS_SCOPE, root_b);
      const wy_component a0 = make_button(ctx_a, scope_a, "A0", box_style(40.0f, 20.0f));
      const wy_component a1 = make_button(ctx_a, scope_a, "A1", box_style(40.0f, 20.0f));
      const wy_component b0 = make_button(ctx_b, scope_b, "B0", box_style(40.0f, 20.0f));
      const wy_component b1 = make_button(ctx_b, scope_b, "B1", box_style(40.0f, 20.0f));
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx_a, scope_a, WY_PROP_COMPOSITE_SELECTION_MODE,
                                            WY_COMPOSITE_SELECTION_SINGLE),
                       WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx_b, scope_b, WY_PROP_COMPOSITE_SELECTION_MODE,
                                            WY_COMPOSITE_SELECTION_SINGLE),
                       WY_OK);
      WY_TEST_CHECK_EQ(invoke_i64(ctx_a, scope_a, WY_ACTION_COMPOSITE_SELECT, 0), WY_OK);
      WY_TEST_CHECK_EQ(invoke_i64(ctx_b, scope_b, WY_ACTION_COMPOSITE_SELECT, 0), WY_OK);

      NestedContextDispatchProbe probe;
      probe.other_ctx = ctx_b;
      probe.other_scope = scope_b;
      wy_subscription sub_b = 0;
      wy_subscription sub_a_first = 0;
      wy_subscription sub_a_second = 0;
      WY_TEST_CHECK_EQ(
          wy_component_subscribe_event(ctx_b, scope_b, WY_EVENT_COMPOSITE_SELECTION_CHANGED,
                                       NestedOtherCallback, &probe, &sub_b),
          WY_OK);
      WY_TEST_CHECK_EQ(
          wy_component_subscribe_event(ctx_a, scope_a, WY_EVENT_COMPOSITE_SELECTION_CHANGED,
                                       NestedFirstCallback, &probe, &sub_a_first),
          WY_OK);
      WY_TEST_CHECK_EQ(
          wy_component_subscribe_event(ctx_a, scope_a, WY_EVENT_COMPOSITE_SELECTION_CHANGED,
                                       NestedSecondCallback, &probe, &sub_a_second),
          WY_OK);
      WY_TEST_CHECK_EQ(invoke_i64(ctx_a, scope_a, WY_ACTION_COMPOSITE_SELECT, 1), WY_OK);
      WY_TEST_CHECK_EQ(probe.trigger_status, WY_OK);
      WY_TEST_CHECK_EQ(probe.first, 1);
      WY_TEST_CHECK_EQ(probe.second, 1);
      WY_TEST_CHECK_EQ(probe.other, 1);
      WY_TEST_CHECK(is_selected(ctx_a, a1) && !is_selected(ctx_a, a0));
      WY_TEST_CHECK(is_selected(ctx_b, b1) && !is_selected(ctx_b, b0));
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx_a, sub_a_first), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx_a, sub_a_second), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx_b, sub_b), WY_OK);
      wy_context_destroy(ctx_b);
      wy_context_destroy(ctx_a);
    }
  }

  // M2: destroy fallback resolves freshly created/auto-discovered candidates
  // even when the lazy candidate cache was not refreshed after their creation.
  {
    wy_context* ctx = MakeContext(320, 200);
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component scope = CreateType(ctx, WY_TYPE_FOCUS_SCOPE, root);
      const wy_component first = make_button(ctx, scope, "First", box_style(50.0f, 20.0f));
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_ACTIVE_INDEX, 0), WY_OK);
      wy_composite_state state = query_state(ctx, scope);
      WY_TEST_CHECK(state.item_count == 1 && state.active_component == first);
      const wy_component second = make_button(ctx, scope, "Second", box_style(50.0f, 20.0f));
      WY_TEST_CHECK_EQ(wy_component_destroy(ctx, first), WY_OK);
      state = query_state(ctx, scope);
      WY_TEST_CHECK(state.item_count == 1 && state.active_index == 0 &&
                    state.active_component == second);
      wy_context_destroy(ctx);
    }
  }
  {
    wy_context* ctx = MakeContext(320, 200);
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component scope = CreateType(ctx, WY_TYPE_FOCUS_SCOPE, root);
      const wy_component registered =
          make_button(ctx, scope, "Registered", box_style(50.0f, 20.0f));
      const wy_component auto_item = make_button(ctx, scope, "Auto", box_style(50.0f, 20.0f));
      WY_TEST_CHECK_EQ(add_focusable(ctx, scope, registered), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_ACTIVE_INDEX, 0), WY_OK);
      wy_composite_state state = query_state(ctx, scope);
      WY_TEST_CHECK(state.item_count == 1 && state.active_component == registered);
      WY_TEST_CHECK_EQ(wy_component_destroy(ctx, registered), WY_OK);
      state = query_state(ctx, scope);
      WY_TEST_CHECK(state.item_count == 1 && state.active_index == 0 &&
                    state.active_component == auto_item);
      wy_context_destroy(ctx);
    }
  }

  // R4-M1: reentrant node creation across a NodeStore block boundary during
  // trigger/overlay subtree destruction must not invalidate ForEach.
  {
    wy_context* ctx = MakeContext(320, 200);
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component trigger = make_button(ctx, root, "Trigger", box_style(60.0f, 20.0f));
      const wy_component popup = CreateType(ctx, WY_TYPE_POPUP, root);
      WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, trigger), WY_OK);
      TriggerCreateProbe probe;
      probe.ctx = ctx;
      probe.parent = root;
      wy_subscription sub = 0;
      WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, popup, WY_EVENT_TRIGGER_CHANGED,
                                                    CreateNodesOnTriggerChanged, &probe, &sub),
                       WY_OK);
      WY_TEST_CHECK_EQ(wy_component_destroy(ctx, trigger), WY_OK);
      WY_TEST_CHECK(probe.events >= 1 && probe.created == 300 && !probe.failed &&
                    probe.first_created != 0);
      wy_value trigger_value = wy_value_none();
      WY_TEST_CHECK_EQ(wy_component_get(ctx, popup, WY_PROP_TRIGGER, &trigger_value), WY_OK);
      WY_TEST_CHECK(trigger_value.handle == 0);
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
      wy_context_destroy(ctx);
    }
  }
}

void TestChoiceIndicatorTheming() {
  wy_context* ctx = MakeContext(260, 260);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  auto style_at = [](float top, float width, float height) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.position = WY_POSITION_ABSOLUTE;
    style.left.kind = WY_LENGTH_PX;
    style.left.value = 10.0f;
    style.top.kind = WY_LENGTH_PX;
    style.top.value = top;
    style.width.kind = WY_LENGTH_PX;
    style.width.value = width;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = height;
    return style;
  };
  auto data_for = [&](wy_component component) -> wenyi::ComponentData* {
    wenyi::Node* host = wenyi::FindNode(ctx, component);
    return host != nullptr && host->extras != nullptr ? host->extras->component.get() : nullptr;
  };
  auto node_for = [&](wy_component component, wy_node id) -> wenyi::Node* {
    wenyi::ComponentData* data = data_for(component);
    return data == nullptr ? nullptr : wenyi::FindNode(ctx, id);
  };
  wy_style checkbox_style = style_at(10.0f, 120.0f, 30.0f);
  wy_style radio_style = style_at(60.0f, 120.0f, 30.0f);
  wy_style toggle_style = style_at(110.0f, 120.0f, 30.0f);
  wy_style range_style = style_at(160.0f, 140.0f, 24.0f);
  const wy_component checkbox = CreateType(ctx, WY_TYPE_CHECKBOX, root, &checkbox_style);
  const wy_component radio = CreateType(ctx, WY_TYPE_RADIO, root, &radio_style);
  const wy_component toggle = CreateType(ctx, WY_TYPE_TOGGLE, root, &toggle_style);
  const wy_component range = CreateType(ctx, WY_TYPE_RANGE, root, &range_style);
  WY_TEST_CHECK(checkbox != 0 && radio != 0 && toggle != 0 && range != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  /* Default geometry and colors stay identical when no new property is set. */
  wenyi::ComponentData* checkbox_data = data_for(checkbox);
  wenyi::Node* checkbox_indicator = node_for(checkbox, checkbox_data->indicator_node);
  wenyi::Node* checkbox_mark = node_for(checkbox, checkbox_data->mark_node);
  wenyi::Node* checkbox_dash = node_for(checkbox, checkbox_data->mark_alt_node);
  WY_TEST_CHECK(checkbox_indicator != nullptr && checkbox_mark != nullptr &&
                checkbox_dash != nullptr);
  WY_TEST_CHECK(std::fabs(checkbox_indicator->style.width.value - 16.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(checkbox_indicator->style.height.value - 16.0f) < 0.01f);
  WY_TEST_CHECK(checkbox_indicator->style.background.a == 0xFF &&
                checkbox_indicator->style.border_color.r == 0x76);
  WY_TEST_CHECK(std::fabs(checkbox_mark->style.width.value - 10.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(checkbox_dash->style.width.value - 8.0f) < 0.01f &&
                std::fabs(checkbox_dash->style.height.value - 2.0f) < 0.01f);
  wenyi::ComponentData* radio_data = data_for(radio);
  wenyi::Node* radio_indicator = node_for(radio, radio_data->indicator_node);
  wenyi::Node* radio_face = node_for(radio, radio_data->face_node);
  wenyi::Node* radio_dot = node_for(radio, radio_data->mark_node);
  WY_TEST_CHECK(radio_indicator != nullptr && radio_face != nullptr && radio_dot != nullptr);
  WY_TEST_CHECK(std::fabs(radio_indicator->style.width.value - 16.0f) < 0.01f &&
                std::fabs(radio_face->style.width.value - 14.0f) < 0.01f &&
                std::fabs(radio_dot->style.width.value - 6.0f) < 0.01f);
  wenyi::ComponentData* toggle_data = data_for(toggle);
  wenyi::Node* toggle_track = node_for(toggle, toggle_data->track_node);
  wenyi::Node* toggle_thumb = node_for(toggle, toggle_data->thumb_node);
  WY_TEST_CHECK(toggle_track != nullptr && toggle_thumb != nullptr);
  WY_TEST_CHECK(std::fabs(toggle_track->style.width.value - 34.0f) < 0.01f &&
                std::fabs(toggle_track->style.height.value - 18.0f) < 0.01f &&
                std::fabs(toggle_thumb->style.width.value - 12.0f) < 0.01f);
  wenyi::ComponentData* range_data = data_for(range);
  wenyi::Node* range_track = node_for(range, range_data->track_node);
  wenyi::Node* range_thumb = node_for(range, range_data->thumb_node);
  WY_TEST_CHECK(range_track != nullptr && range_thumb != nullptr);
  WY_TEST_CHECK(std::fabs(range_track->style.height.value - 4.0f) < 0.01f &&
                std::fabs(range_thumb->style.width.value - 14.0f) < 0.01f);

  /* Checkbox colors, large preset, hit testing, focus and keyboard. */
  const wy_color brand{0x12, 0x34, 0x56, 0xFF};
  const wy_color border_color{0x44, 0x55, 0x66, 0xFF};
  const wy_color face_color{0xEE, 0xDD, 0xCC, 0xFF};
  const wy_color mark_color{0xFA, 0xFB, 0xFC, 0xFF};
  WY_TEST_CHECK_EQ(wy_component_set_color(ctx, checkbox, WY_PROP_INDICATOR_COLOR, brand), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_set_color(ctx, checkbox, WY_PROP_INDICATOR_BORDER_COLOR, border_color), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_set_color(ctx, checkbox, WY_PROP_INDICATOR_BACKGROUND_COLOR, face_color), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_color(ctx, checkbox, WY_PROP_MARK_COLOR, mark_color), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, checkbox, WY_PROP_CONTROL_SIZE, 3), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, checkbox, WY_PROP_CONTROL_SIZE, 4),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, checkbox, WY_PROP_INDICATOR_SIZE, -1.0),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, checkbox, WY_PROP_INDICATOR_SIZE, 20.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  checkbox_indicator = node_for(checkbox, checkbox_data->indicator_node);
  checkbox_mark = node_for(checkbox, checkbox_data->mark_node);
  checkbox_dash = node_for(checkbox, checkbox_data->mark_alt_node);
  WY_TEST_CHECK(std::fabs(checkbox_indicator->style.width.value - 20.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(checkbox_mark->style.width.value - 12.5f) < 0.01f);
  WY_TEST_CHECK(std::fabs(checkbox_dash->style.width.value - 10.0f) < 0.01f);
  WY_TEST_CHECK(checkbox_indicator->style.border_color.r == border_color.r &&
                checkbox_indicator->style.background.r == face_color.r);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, checkbox, WY_PROP_CHECKED, 1), WY_OK);
  checkbox_indicator = node_for(checkbox, checkbox_data->indicator_node);
  WY_TEST_CHECK(checkbox_indicator->style.background.r == brand.r &&
                checkbox_indicator->style.background.g == brand.g &&
                checkbox_indicator->style.background.b == brand.b);
  const auto& mark_commands = checkbox_mark->Extras().canvas;
  WY_TEST_CHECK(mark_commands.size() == 4 && mark_commands[3].stroke.color.r == mark_color.r &&
                mark_commands[3].stroke.color.g == mark_color.g);
  WY_TEST_CHECK_EQ(wy_component_reset(ctx, checkbox, WY_PROP_INDICATOR_COLOR), WY_OK);
  checkbox_indicator = node_for(checkbox, checkbox_data->indicator_node);
  WY_TEST_CHECK(checkbox_indicator->style.background.r == 0x20);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, checkbox, WY_PROP_CHECKED, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, checkbox, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  wy_component_info checkbox_info = {};
  checkbox_info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_get_info(ctx, checkbox, &checkbox_info), WY_OK);
  WY_TEST_CHECK((checkbox_info.state & WY_COMPONENT_STATE_FOCUSED) != 0);
  WY_TEST_CHECK((checkbox_info.state & WY_COMPONENT_STATE_FOCUS_VISIBLE) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_SPACE, 0), WY_OK);
  wy_value checked = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, checkbox, WY_PROP_CHECKED, &checked), WY_OK);
  WY_TEST_CHECK_EQ(checked.u64, 1u);
  const wy_rect checkbox_rect = wy_node_get_layout(ctx, checkbox);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE,
                                             checkbox_rect.x + checkbox_rect.w * 0.5f,
                                             checkbox_rect.y + checkbox_rect.h * 0.5f, 0),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN,
                                             checkbox_rect.x + checkbox_rect.w * 0.5f,
                                             checkbox_rect.y + checkbox_rect.h * 0.5f, 1),
                   WY_OK);
  WY_TEST_CHECK_EQ(
      wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, checkbox_rect.x + checkbox_rect.w * 0.5f,
                                checkbox_rect.y + checkbox_rect.h * 0.5f, 1),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, checkbox, WY_PROP_CHECKED, &checked), WY_OK);
  WY_TEST_CHECK_EQ(checked.u64, 0u);

  /* Radio ring, face and dot colors with medium preset. */
  WY_TEST_CHECK_EQ(wy_component_set_color(ctx, radio, WY_PROP_INDICATOR_COLOR, brand), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_color(ctx, radio, WY_PROP_INDICATOR_BORDER_COLOR, border_color),
                   WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_set_color(ctx, radio, WY_PROP_INDICATOR_BACKGROUND_COLOR, face_color), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_color(ctx, radio, WY_PROP_MARK_COLOR, mark_color), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, radio, WY_PROP_CONTROL_SIZE, 2), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, radio, WY_PROP_CHECKED, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  radio_indicator = node_for(radio, radio_data->indicator_node);
  radio_face = node_for(radio, radio_data->face_node);
  radio_dot = node_for(radio, radio_data->mark_node);
  WY_TEST_CHECK(std::fabs(radio_indicator->style.width.value - 20.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(radio_face->style.width.value - 18.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(radio_dot->style.width.value - 7.5f) < 0.01f);
  WY_TEST_CHECK(radio_indicator->style.background.r == brand.r &&
                radio_face->style.background.r == face_color.r &&
                radio_dot->style.background.r == mark_color.r && radio_dot->visible);

  /* Toggle track/thumb colors, medium preset and pointer/keyboard toggles. */
  const wy_color off_color{0x30, 0x40, 0x50, 0xFF};
  const wy_color on_color{0x60, 0x70, 0x80, 0xFF};
  const wy_color thumb_color{0x90, 0xA0, 0xB0, 0xFF};
  WY_TEST_CHECK_EQ(wy_component_set_color(ctx, toggle, WY_PROP_TRACK_COLOR, off_color), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_color(ctx, toggle, WY_PROP_TRACK_ACTIVE_COLOR, on_color),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_color(ctx, toggle, WY_PROP_THUMB_COLOR, thumb_color), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, toggle, WY_PROP_CONTROL_SIZE, 2), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  toggle_track = node_for(toggle, toggle_data->track_node);
  toggle_thumb = node_for(toggle, toggle_data->thumb_node);
  WY_TEST_CHECK(std::fabs(toggle_track->style.width.value - 40.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(toggle_track->style.height.value - 20.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(toggle_thumb->style.width.value - 18.0f) < 0.01f);
  WY_TEST_CHECK(toggle_track->style.background.r == off_color.r &&
                toggle_thumb->style.background.r == thumb_color.r);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, toggle, WY_ACTION_TOGGLE, nullptr, 0, nullptr), WY_OK);
  toggle_track = node_for(toggle, toggle_data->track_node);
  WY_TEST_CHECK(toggle_track->style.background.r == on_color.r &&
                toggle_track->style.justify_content == WY_JUSTIFY_END);

  /* Range track/fill/thumb colors and explicit sizes; keyboard increments. */
  WY_TEST_CHECK_EQ(wy_component_set_color(ctx, range, WY_PROP_TRACK_COLOR, off_color), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_color(ctx, range, WY_PROP_TRACK_ACTIVE_COLOR, on_color), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_color(ctx, range, WY_PROP_THUMB_COLOR, thumb_color), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_TRACK_SIZE, 8.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_THUMB_SIZE, 22.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_MIN, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_MAX, 10.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_STEP, 1.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke_set_value_f64(ctx, range, 5.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  range_track = node_for(range, range_data->track_node);
  wenyi::Node* range_fill = node_for(range, range_data->fill_node);
  range_thumb = node_for(range, range_data->thumb_node);
  WY_TEST_CHECK(std::fabs(range_track->style.height.value - 8.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(range_track->style.border_radius[0] - 4.0f) < 0.01f);
  WY_TEST_CHECK(range_track->style.background.r == off_color.r &&
                range_fill->style.background.r == on_color.r &&
                range_thumb->style.background.r == thumb_color.r);
  WY_TEST_CHECK(std::fabs(range_thumb->style.width.value - 22.0f) < 0.01f &&
                std::fabs(range_thumb->style.transform[4] + 11.0f) < 0.01f);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, range, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_RIGHT, 0), WY_OK);
  wy_value range_value = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, range, WY_PROP_VALUE, &range_value), WY_OK);
  WY_TEST_CHECK(std::fabs(range_value.f64 - 6.0) < 1e-9);
  wy_context_destroy(ctx);
}

void TestScrollbarStylingProperties() {
  wy_context* ctx = MakeContext(200, 160);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component area = CreateType(ctx, WY_TYPE_SCROLL_AREA, root);
  const wy_component scrollbar = CreateType(ctx, WY_TYPE_SCROLLBAR, root);
  WY_TEST_CHECK(area != 0 && scrollbar != 0);
  auto color_of = [&](wy_component component, uint32_t prop, wy_color* out) {
    wy_value value = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
    WY_TEST_CHECK_EQ(value.kind, WY_VALUE_COLOR);
    *out = value.color;
  };
  auto same = [](const wy_color& a, const wy_color& b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
  };
  const wy_color default_thumb{0x9E, 0x9E, 0x9E, 0xFF};
  const wy_color transparent{0, 0, 0, 0};
  const wy_color track{10, 20, 30, 200};
  const wy_color thumb{200, 30, 10, 255};
  const wy_color hover{20, 200, 30, 255};
  const wy_color pressed{30, 10, 200, 255};
  for (wy_component component : {area, scrollbar}) {
    wy_color color = {};
    color_of(component, WY_PROP_SCROLLBAR_TRACK_COLOR, &color);
    WY_TEST_CHECK(same(color, transparent));
    color_of(component, WY_PROP_SCROLLBAR_THUMB_COLOR, &color);
    WY_TEST_CHECK(same(color, default_thumb));
    color_of(component, WY_PROP_SCROLLBAR_THUMB_HOVER_COLOR, &color);
    WY_TEST_CHECK(same(color, default_thumb));
    color_of(component, WY_PROP_SCROLLBAR_THUMB_PRESSED_COLOR, &color);
    WY_TEST_CHECK(same(color, default_thumb));
    wy_value radius = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, component, WY_PROP_SCROLLBAR_RADIUS, &radius), WY_OK);
    WY_TEST_CHECK(std::fabs(radius.f64 + 1.0) < 1e-9);

    WY_TEST_CHECK_EQ(wy_component_set_color(ctx, component, WY_PROP_SCROLLBAR_TRACK_COLOR, track),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_color(ctx, component, WY_PROP_SCROLLBAR_THUMB_COLOR, thumb),
                     WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_set_color(ctx, component, WY_PROP_SCROLLBAR_THUMB_HOVER_COLOR, hover), WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_set_color(ctx, component, WY_PROP_SCROLLBAR_THUMB_PRESSED_COLOR, pressed),
        WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, component, WY_PROP_SCROLLBAR_RADIUS, 3.5), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, component, WY_PROP_THICKNESS, 9.0), WY_OK);
    color_of(component, WY_PROP_SCROLLBAR_TRACK_COLOR, &color);
    WY_TEST_CHECK(same(color, track));
    color_of(component, WY_PROP_SCROLLBAR_THUMB_COLOR, &color);
    WY_TEST_CHECK(same(color, thumb));
    color_of(component, WY_PROP_SCROLLBAR_THUMB_HOVER_COLOR, &color);
    WY_TEST_CHECK(same(color, hover));
    color_of(component, WY_PROP_SCROLLBAR_THUMB_PRESSED_COLOR, &color);
    WY_TEST_CHECK(same(color, pressed));
    WY_TEST_CHECK_EQ(wy_component_get(ctx, component, WY_PROP_SCROLLBAR_RADIUS, &radius), WY_OK);
    WY_TEST_CHECK(std::fabs(radius.f64 - 3.5) < 1e-9);

    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, component, WY_PROP_SCROLLBAR_RADIUS, -2.0),
                     WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(wy_component_reset(ctx, component, WY_PROP_SCROLLBAR_THUMB_COLOR), WY_OK);
    color_of(component, WY_PROP_SCROLLBAR_THUMB_COLOR, &color);
    WY_TEST_CHECK(same(color, default_thumb));
    WY_TEST_CHECK_EQ(wy_component_reset(ctx, component, WY_PROP_SCROLLBAR_RADIUS), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_get(ctx, component, WY_PROP_SCROLLBAR_RADIUS, &radius), WY_OK);
    WY_TEST_CHECK(std::fabs(radius.f64 + 1.0) < 1e-9);
    WY_TEST_CHECK_EQ(wy_component_reset(ctx, component, WY_PROP_SCROLLBAR_TRACK_COLOR), WY_OK);
    color_of(component, WY_PROP_SCROLLBAR_TRACK_COLOR, &color);
    WY_TEST_CHECK(same(color, transparent));
  }
  wy_context_destroy(ctx);
}

void TestFeedbackAndUtility() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component progress = CreateType(ctx, WY_TYPE_PROGRESS_BAR, root);
  const wy_component spinner = CreateType(ctx, WY_TYPE_SPINNER, root);
  const wy_component badge = CreateType(ctx, WY_TYPE_BADGE, root);
  const wy_component divider = CreateType(ctx, WY_TYPE_DIVIDER, root);
  const wy_component spacer = CreateType(ctx, WY_TYPE_SPACER, root);
  const wy_component icon = CreateType(ctx, WY_TYPE_ICON_BUTTON, root);
  WY_TEST_CHECK(progress != 0 && spinner != 0 && badge != 0 && divider != 0 && spacer != 0 &&
                icon != 0);

  EventCounter events;
  wy_subscription subscription = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe_event(ctx, progress, 0, CountEvent, &events, &subscription), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, progress, WY_PROP_PROGRESS, 0.25), WY_OK);
  wy_value value = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, progress, WY_PROP_PROGRESS, &value), WY_OK);
  WY_TEST_CHECK(std::fabs(value.f64 - 0.25) < 1e-9);
  WY_TEST_CHECK_EQ(events.last_event, static_cast<uint32_t>(WY_EVENT_VALUE_CHANGED));
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, subscription), WY_OK);

  wy_value advance = wy_value_f64(100.0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, spinner, WY_ACTION_ADVANCE, &advance, 1, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, spinner, WY_PROP_PROGRESS, &value), WY_OK);
  WY_TEST_CHECK(value.f64 > 0.0);

  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, badge, WY_PROP_COUNT, 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, badge, WY_PROP_MAX_COUNT, 4), WY_OK);
  wy_value badge_count = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, badge, WY_PROP_COUNT, &badge_count), WY_OK);
  WY_TEST_CHECK_EQ(badge_count.i64, 5);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, badge, WY_PROP_TEXT, "New", 3), WY_OK);
  wy_value badge_text = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, badge, WY_PROP_TEXT, &badge_text), WY_OK);
  WY_TEST_CHECK(badge_text.str.len == 3 && std::memcmp(badge_text.str.data, "New", 3) == 0);

  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, divider, WY_PROP_THICKNESS, 2.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, divider, WY_PROP_VERTICAL, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_color(ctx, divider, WY_PROP_COLOR, wy_color{10, 20, 30, 255}),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, divider, WY_PROP_VERTICAL, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.u64, 1u);

  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, spacer, WY_PROP_SIZE, 12.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, icon, WY_PROP_SIZE, 40.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, icon, WY_ACTION_ACTIVATE, nullptr, 0, nullptr), WY_OK);
  wy_context_destroy(ctx);
}

void TestDividerExplicitSizing() {
  wy_context* ctx = MakeContext(240, 480);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);

  wy_style parent_style = {};
  wy_style_init(&parent_style, sizeof(parent_style));
  parent_style.position = WY_POSITION_ABSOLUTE;
  parent_style.left.kind = WY_LENGTH_PX;
  parent_style.left.value = 0.0f;
  parent_style.top.kind = WY_LENGTH_PX;
  parent_style.top.value = 0.0f;
  parent_style.width.kind = WY_LENGTH_PX;
  parent_style.width.value = 120.0f;
  parent_style.height.kind = WY_LENGTH_PX;
  parent_style.height.value = 400.0f;
  const wy_component parent = CreateType(ctx, WY_TYPE_COLUMN, root, &parent_style);

  /* Default horizontal and vertical dividers keep the intrinsic fill axis and
   * thickness axis. */
  const wy_component default_row = CreateType(ctx, WY_TYPE_COLUMN, parent);
  const wy_component default_vertical_parent = CreateType(ctx, WY_TYPE_COLUMN, parent);
  wy_style row_parent_style = {};
  wy_style_init(&row_parent_style, sizeof(row_parent_style));
  row_parent_style.width.kind = WY_LENGTH_PX;
  row_parent_style.width.value = 120.0f;
  row_parent_style.height.kind = WY_LENGTH_PX;
  row_parent_style.height.value = 40.0f;
  row_parent_style.display = WY_DISPLAY_ROW;
  const wy_component vertical_row =
      CreateType(ctx, WY_TYPE_ROW, default_vertical_parent, &row_parent_style);
  const wy_component default_horizontal = CreateType(ctx, WY_TYPE_DIVIDER, default_row, nullptr);
  const wy_component default_vertical = CreateType(ctx, WY_TYPE_DIVIDER, vertical_row, nullptr);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, default_vertical, WY_PROP_VERTICAL, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_rect rect = wy_node_get_layout(ctx, default_horizontal);
  WY_TEST_CHECK(std::fabs(rect.w - 120.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(rect.h - 1.0f) < 0.01f);
  rect = wy_node_get_layout(ctx, default_vertical);
  WY_TEST_CHECK(std::fabs(rect.w - 1.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(rect.h - 40.0f) < 0.01f);

  /* Explicit width/height are authoritative on both orientations; auto axes
   * still receive the intrinsic defaults. */
  wy_style explicit_horizontal_style = {};
  wy_style_init(&explicit_horizontal_style, sizeof(explicit_horizontal_style));
  explicit_horizontal_style.width.kind = WY_LENGTH_PX;
  explicit_horizontal_style.width.value = 60.0f;
  explicit_horizontal_style.height.kind = WY_LENGTH_PX;
  explicit_horizontal_style.height.value = 18.0f;
  const wy_component explicit_horizontal =
      CreateType(ctx, WY_TYPE_DIVIDER, parent, &explicit_horizontal_style);
  wy_style auto_height_style = {};
  wy_style_init(&auto_height_style, sizeof(auto_height_style));
  auto_height_style.width.kind = WY_LENGTH_PX;
  auto_height_style.width.value = 50.0f;
  const wy_component auto_height = CreateType(ctx, WY_TYPE_DIVIDER, parent, &auto_height_style);
  wy_style explicit_vertical_style = {};
  wy_style_init(&explicit_vertical_style, sizeof(explicit_vertical_style));
  explicit_vertical_style.width.kind = WY_LENGTH_PX;
  explicit_vertical_style.width.value = 6.0f;
  explicit_vertical_style.height.kind = WY_LENGTH_PX;
  explicit_vertical_style.height.value = 30.0f;
  const wy_component explicit_vertical =
      CreateType(ctx, WY_TYPE_DIVIDER, parent, &explicit_vertical_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, explicit_vertical, WY_PROP_VERTICAL, 1), WY_OK);
  wy_style auto_height_vertical_style = {};
  wy_style_init(&auto_height_vertical_style, sizeof(auto_height_vertical_style));
  auto_height_vertical_style.width.kind = WY_LENGTH_PX;
  auto_height_vertical_style.width.value = 4.0f;
  auto_height_vertical_style.height.kind = WY_LENGTH_PX;
  auto_height_vertical_style.height.value = 25.0f;
  const wy_component sized_vertical =
      CreateType(ctx, WY_TYPE_DIVIDER, parent, &auto_height_vertical_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, sized_vertical, WY_PROP_VERTICAL, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, auto_height, WY_PROP_THICKNESS, 4.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, explicit_horizontal, WY_PROP_THICKNESS, 9.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  rect = wy_node_get_layout(ctx, explicit_horizontal);
  WY_TEST_CHECK(std::fabs(rect.w - 60.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(rect.h - 18.0f) < 0.01f);
  rect = wy_node_get_layout(ctx, auto_height);
  WY_TEST_CHECK(std::fabs(rect.w - 50.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(rect.h - 4.0f) < 0.01f);
  rect = wy_node_get_layout(ctx, explicit_vertical);
  WY_TEST_CHECK(std::fabs(rect.w - 6.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(rect.h - 30.0f) < 0.01f);
  rect = wy_node_get_layout(ctx, sized_vertical);
  WY_TEST_CHECK(std::fabs(rect.w - 4.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(rect.h - 25.0f) < 0.01f);

  /* An inline divider in a Row honors explicit flex shrink/grow instead of
   * the old forced 100% width. */
  wy_style row_style = {};
  wy_style_init(&row_style, sizeof(row_style));
  row_style.position = WY_POSITION_ABSOLUTE;
  row_style.left.kind = WY_LENGTH_PX;
  row_style.left.value = 0.0f;
  row_style.top.kind = WY_LENGTH_PX;
  row_style.top.value = 90.0f;
  row_style.width.kind = WY_LENGTH_PX;
  row_style.width.value = 100.0f;
  row_style.height.kind = WY_LENGTH_PX;
  row_style.height.value = 20.0f;
  row_style.display = WY_DISPLAY_ROW;
  const wy_component row = CreateType(ctx, WY_TYPE_ROW, root, &row_style);
  wy_style fixed_style = {};
  wy_style_init(&fixed_style, sizeof(fixed_style));
  fixed_style.width.kind = WY_LENGTH_PX;
  fixed_style.width.value = 90.0f;
  fixed_style.height.kind = WY_LENGTH_PX;
  fixed_style.height.value = 10.0f;
  fixed_style.flex_shrink = 0.0f;
  const wy_component fixed_child = CreateType(ctx, WY_TYPE_CONTAINER, row, &fixed_style);
  wy_style shrink_style = {};
  wy_style_init(&shrink_style, sizeof(shrink_style));
  shrink_style.width.kind = WY_LENGTH_PX;
  shrink_style.width.value = 20.0f;
  shrink_style.flex_shrink = 1.0f;
  const wy_component shrink_divider = CreateType(ctx, WY_TYPE_DIVIDER, row, &shrink_style);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect fixed_rect = wy_node_get_layout(ctx, fixed_child);
  rect = wy_node_get_layout(ctx, shrink_divider);
  WY_TEST_CHECK(std::fabs(fixed_rect.w - 90.0f) < 0.01f);
  WY_TEST_CHECK(rect.w > 0.0f && rect.w < 20.0f);
  WY_TEST_CHECK(std::fabs(rect.w - 10.0f) < 0.01f);

  wy_style grow_row_style = row_style;
  grow_row_style.top.value = 120.0f;
  const wy_component grow_row = CreateType(ctx, WY_TYPE_ROW, root, &grow_row_style);
  fixed_style.width.value = 40.0f;
  const wy_component grow_fixed = CreateType(ctx, WY_TYPE_CONTAINER, grow_row, &fixed_style);
  wy_style grow_style = {};
  wy_style_init(&grow_style, sizeof(grow_style));
  grow_style.width.kind = WY_LENGTH_PX;
  grow_style.width.value = 10.0f;
  grow_style.flex_grow = 1.0f;
  const wy_component grow_divider = CreateType(ctx, WY_TYPE_DIVIDER, grow_row, &grow_style);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect grow_fixed_rect = wy_node_get_layout(ctx, grow_fixed);
  rect = wy_node_get_layout(ctx, grow_divider);
  WY_TEST_CHECK(std::fabs(grow_fixed_rect.w - 40.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(rect.w - 60.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(rect.h - 1.0f) < 0.01f);

  wy_context_destroy(ctx);
}

void TestIconButtonNativeIcon() {
  wy_context* ctx = MakeContext(200, 120);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component icon = CreateType(ctx, WY_TYPE_ICON_BUTTON, root);
  WY_TEST_CHECK(icon != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_rect host_rect = wy_node_get_layout(ctx, icon);
  WY_TEST_CHECK(std::fabs(host_rect.w - 36.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(host_rect.h - 36.0f) < 0.01f);

  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, icon, WY_PROP_SIZE, 48.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  host_rect = wy_node_get_layout(ctx, icon);
  WY_TEST_CHECK(std::fabs(host_rect.w - 48.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(host_rect.h - 48.0f) < 0.01f);

  const wenyi::Node* host = wenyi::FindNode(ctx, icon);
  WY_TEST_CHECK(host != nullptr && host->children.size() == 1);
  const wy_node icon_node = host != nullptr && !host->children.empty() ? host->children[0] : 0;
  wenyi::Node* image = wenyi::FindNode(ctx, icon_node);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    WY_TEST_CHECK_EQ(image->kind, WY_NODE_IMAGE);
    WY_TEST_CHECK_EQ(image->style.display, WY_DISPLAY_NONE);
    WY_TEST_CHECK((image->a11y_flags & WY_A11Y_HIDDEN) != 0);
    WY_TEST_CHECK_EQ(image->a11y_role, WY_A11Y_ROLE_NONE);
  }
  wy_a11y_info host_a11y = {};
  host_a11y.struct_size = sizeof(host_a11y);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, icon, &host_a11y), WY_OK);
  WY_TEST_CHECK_EQ(host_a11y.role, WY_A11Y_ROLE_BUTTON);
  WY_TEST_CHECK((host_a11y.flags & WY_A11Y_FOCUSABLE) != 0);

  const wy_font font = wy_font_default(ctx);
  WY_TEST_CHECK(font != 0);
  const uint8_t pixels[2 * 1 * 4] = {255, 255, 0, 255, 0, 255, 255, 255};
  wy_texture_desc texture_desc = {};
  wy_texture_desc_init(&texture_desc);
  texture_desc.pixels = pixels;
  texture_desc.width = 2;
  texture_desc.height = 1;
  texture_desc.stride = 8;
  texture_desc.format = WY_TEXTURE_RGBA8_UNORM;
  wy_texture texture = wy_texture_create(ctx, &texture_desc);
  WY_TEST_CHECK(texture != 0 && texture != font);
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, icon, WY_PROP_ICON, font), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, icon, WY_PROP_ICON, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.handle, 0u);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, icon, WY_PROP_ICON, ~uint64_t{0}),
                   WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, icon, WY_PROP_ICON, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.handle, 0u);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, icon, WY_PROP_ICON, texture), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, icon, WY_PROP_ICON, font), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, icon, WY_PROP_ICON, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.handle, texture);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, icon, WY_PROP_ICON, texture), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, icon, WY_PROP_ICON, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.handle, texture);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  image = wenyi::FindNode(ctx, icon_node);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    WY_TEST_CHECK_EQ(image->style.display, WY_DISPLAY_BLOCK);
    WY_TEST_CHECK_EQ(image->Extras().texture, texture);
    WY_TEST_CHECK_EQ(image->Extras().image_fit, WY_FIT_CONTAIN);
  }
  const wy_rect image_rect = wy_node_get_layout(ctx, icon_node);
  const float content = host_rect.w - 2.0f;
  WY_TEST_CHECK(std::fabs(image_rect.w - content * 0.5f) < 0.01f);
  WY_TEST_CHECK(std::fabs(image_rect.h - content * 0.5f) < 0.01f);
  WY_TEST_CHECK(std::fabs((image_rect.x - host_rect.x) - (host_rect.w - image_rect.w) * 0.5f) <
                0.01f);
  WY_TEST_CHECK(std::fabs((image_rect.y - host_rect.y) - (host_rect.h - image_rect.h) * 0.5f) <
                0.01f);

  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, icon, WY_PROP_ICON, 0xdeadbeefu),
                   WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, icon, WY_PROP_ICON, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.handle, texture);
  image = wenyi::FindNode(ctx, icon_node);
  WY_TEST_CHECK(image != nullptr && image->Extras().texture == texture);

  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, icon, WY_PROP_SIZE, 64.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  host_rect = wy_node_get_layout(ctx, icon);
  const wy_rect resized_icon = wy_node_get_layout(ctx, icon_node);
  WY_TEST_CHECK(std::fabs(host_rect.w - 64.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(host_rect.h - 64.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(resized_icon.w - (64.0f - 2.0f) * 0.5f) < 0.01f);
  WY_TEST_CHECK(std::fabs(resized_icon.h - (64.0f - 2.0f) * 0.5f) < 0.01f);

  WY_TEST_CHECK_EQ(wy_component_reset(ctx, icon, WY_PROP_ICON), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, icon, WY_PROP_ICON, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.handle, 0u);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  image = wenyi::FindNode(ctx, icon_node);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    WY_TEST_CHECK_EQ(image->style.display, WY_DISPLAY_NONE);
    WY_TEST_CHECK_EQ(image->Extras().texture, 0u);
  }

  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, icon, WY_PROP_ICON, font), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, icon, WY_PROP_ICON, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.handle, 0u);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  image = wenyi::FindNode(ctx, icon_node);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    WY_TEST_CHECK_EQ(image->style.display, WY_DISPLAY_NONE);
    WY_TEST_CHECK_EQ(image->Extras().texture, 0u);
  }

  if (texture != 0) {
    wy_texture_release(ctx, texture);
  }
  wy_context_destroy(ctx);
}

void TestOverlaysAndFocus() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component anchor = CreateType(ctx, WY_TYPE_BUTTON, root);
  const wy_component tooltip = CreateType(ctx, WY_TYPE_TOOLTIP, root);
  const wy_component modal = CreateType(ctx, WY_TYPE_MODAL, root);
  const wy_component notification = CreateType(ctx, WY_TYPE_NOTIFICATION, root);
  const wy_component scope = CreateType(ctx, WY_TYPE_FOCUS_SCOPE, root);
  WY_TEST_CHECK(tooltip != 0 && modal != 0 && notification != 0 && scope != 0);

  EventCounter tooltip_events;
  wy_subscription tooltip_subscription = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, tooltip, 0, CountEvent, &tooltip_events,
                                                &tooltip_subscription),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, tooltip, WY_PROP_TEXT, "Hint", 4), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, tooltip, WY_PROP_ANCHOR, anchor), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, tooltip, WY_PROP_DELAY_MS, 10), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, tooltip, WY_ACTION_TICK, nullptr, 0, nullptr), WY_OK);
  wy_value open = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, tooltip, WY_PROP_OPEN, &open), WY_OK);
  WY_TEST_CHECK_EQ(open.u64, 1u);
  WY_TEST_CHECK(tooltip_events.last_event == WY_EVENT_SHOWN);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, tooltip, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(tooltip_events.last_event == WY_EVENT_HIDDEN);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, tooltip_subscription), WY_OK);

  EventCounter modal_events;
  wy_subscription modal_subscription = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe_event(ctx, modal, 0, CountEvent, &modal_events, &modal_subscription),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, modal, WY_PROP_TITLE, "Title", 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, modal, WY_PROP_MESSAGE, "Body", 4), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_FOCUS_TRAP, 1), WY_OK);
  wy_value focus_trap = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, modal, WY_PROP_FOCUS_TRAP, &focus_trap), WY_OK);
  WY_TEST_CHECK_EQ(focus_trap.u64, 1u);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_FOCUS_TRAP, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, modal, WY_PROP_FOCUS_TRAP, &focus_trap), WY_OK);
  WY_TEST_CHECK_EQ(focus_trap.u64, 0u);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, modal, WY_PROP_OPEN, &open), WY_OK);
  WY_TEST_CHECK_EQ(open.u64, 1u);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_CONFIRM, nullptr, 0, nullptr), WY_OK);
  wy_value accepted = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, modal, WY_PROP_LAST_ACCEPTED, &accepted), WY_OK);
  WY_TEST_CHECK_EQ(accepted.u64, 1u);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, modal_subscription), WY_OK);

  EventCounter notification_events;
  wy_subscription notification_subscription = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, notification, 0, CountEvent,
                                                &notification_events, &notification_subscription),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, notification, WY_PROP_MESSAGE, "Saved", 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, notification, WY_PROP_DURATION_MS, 10), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, notification, WY_PROP_DELAY_MS, 75), WY_OK);
  wy_value delay = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, notification, WY_PROP_DELAY_MS, &delay), WY_OK);
  WY_TEST_CHECK_EQ(delay.i64, 75);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, notification, WY_ACTION_SHOW, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, notification, WY_ACTION_TICK, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, notification, WY_PROP_OPEN, &open), WY_OK);
  WY_TEST_CHECK_EQ(open.u64, 0u);
  WY_TEST_CHECK(notification_events.last_event == WY_EVENT_HIDDEN);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, notification_subscription), WY_OK);

  const wy_component first = CreateType(ctx, WY_TYPE_BUTTON, scope);
  const wy_component second = CreateType(ctx, WY_TYPE_BUTTON, scope);
  wy_value first_handle = wy_value_handle(first);
  wy_value second_handle = wy_value_handle(second);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, scope, WY_ACTION_ADD_FOCUSABLE, &first_handle, 1, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, scope, WY_ACTION_ADD_FOCUSABLE, &second_handle, 1, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_FOCUS_FIRST, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(ctx->focused, first);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_FOCUS_NEXT, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(ctx->focused, second);
  wy_value index_value = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, scope, WY_PROP_FOCUS_INDEX, &index_value), WY_OK);
  WY_TEST_CHECK_EQ(index_value.i64, 1);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, scope, WY_PROP_FOCUSABLE_COUNT, &index_value), WY_OK);
  WY_TEST_CHECK_EQ(index_value.i64, 2);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_ACTIVATE_SCOPE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, scope, WY_PROP_ACTIVE, &index_value), WY_OK);
  WY_TEST_CHECK_EQ(index_value.u64, 1u);
  wy_context_destroy(ctx);
}

void TestAnimation() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component text = CreateType(ctx, WY_TYPE_TEXT, root);

  wy_animation_key keys[2] = {wy_animation_key_zero(), wy_animation_key_zero()};
  keys[0].prop = WY_PROP_OPACITY;
  keys[0].time = 0.0;
  keys[0].value = wy_value_f64(1.0);
  keys[1].prop = WY_PROP_OPACITY;
  keys[1].time = 1.0;
  keys[1].value = wy_value_f64(0.5);
  wy_animation_desc desc = wy_animation_desc_zero();
  desc.target = text;
  desc.keys = keys;
  desc.key_count = 2;
  desc.duration_ms = 100;
  desc.fill_mode = WY_ANIMATION_FILL_FORWARDS;
  wy_animation animation = 0;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  WY_TEST_CHECK(animation != 0);
  wy_animation_info info = {};
  info.struct_size = WY_ANIMATION_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_animation_get_info(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_IDLE));

  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_get_info(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_PLAYING));
  WY_TEST_CHECK(wy_context_frame(ctx, 0.05) == WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_get_info(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.current_time_ms, 50u);
  WY_TEST_CHECK_EQ(wy_animation_pause(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_get_info(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_PAUSED));
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK(wy_context_frame(ctx, 0.2) == WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_get_info(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_COMPLETED));
  wy_value opacity = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, text, WY_PROP_OPACITY, &opacity), WY_OK);
  WY_TEST_CHECK(std::fabs(opacity.f64 - 0.5) < 1e-6);

  WY_TEST_CHECK_EQ(wy_animation_seek(ctx, animation, 10), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_get_info(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.current_time_ms, 10u);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_stop(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_get_info(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_STOPPED));
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);
  info.struct_size = WY_ANIMATION_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_animation_get_info(ctx, animation, &info), WY_ERR_INVALID_HANDLE);

  /* Non-animatable properties are rejected at create time. */
  keys[0].prop = WY_PROP_GAP;
  keys[1].prop = WY_PROP_GAP;
  const wy_component row = CreateType(ctx, WY_TYPE_ROW, root);
  desc.target = row;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_ERR_READ_ONLY);

  /* Reduced motion jumps to the end deterministically. */
  keys[0].prop = WY_PROP_OPACITY;
  keys[1].prop = WY_PROP_OPACITY;
  desc.target = text;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  ctx->system_theme_valid = true;
  ctx->system_theme.flags |= static_cast<uint32_t>(WY_SYSTEM_THEME_REDUCED_MOTION);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_get_info(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_COMPLETED));
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);
  wy_context_destroy(ctx);
}

void TestTypedComponentEvents() {
  wy_context* ctx = MakeContext(320, 240);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);

  wy_style button_style = {};
  wy_style_init(&button_style, sizeof(button_style));
  button_style.position = WY_POSITION_ABSOLUTE;
  button_style.left.kind = WY_LENGTH_PX;
  button_style.left.value = 10.0f;
  button_style.top.kind = WY_LENGTH_PX;
  button_style.top.value = 10.0f;
  button_style.width.kind = WY_LENGTH_PX;
  button_style.width.value = 100.0f;
  button_style.height.kind = WY_LENGTH_PX;
  button_style.height.value = 40.0f;
  const wy_component button = CreateType(ctx, WY_TYPE_BUTTON, root, &button_style);
  WY_TEST_CHECK(button != 0);

  RawEventCapture button_pointer;
  RawEventCapture root_pointer;
  RawEventCapture button_key;
  RawEventCapture input_text;
  EventCounter button_events;
  wy_subscription button_pointer_sub = 0;
  wy_subscription root_pointer_sub = 0;
  wy_subscription button_key_sub = 0;
  wy_subscription button_event_sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_on_pointer(ctx, button, CaptureRawEvent, &button_pointer, &button_pointer_sub),
      WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_on_pointer(ctx, root, CaptureRawEvent, &root_pointer, &root_pointer_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_on_key(ctx, button, CaptureRawEvent, &button_key, &button_key_sub),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, button, WY_EVENT_ACTIVATED, CountEvent,
                                                &button_events, &button_event_sub),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, 0) != 0);

  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 60.0f, 30.0f, 0), WY_OK);
  wy_value hovered = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, button, WY_PROP_HOVERED, &hovered), WY_OK);
  WY_TEST_CHECK_EQ(hovered.u64, 1u);
  button_pointer = RawEventCapture{};
  root_pointer = RawEventCapture{};

  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 60.0f, 30.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(button_pointer.pointer_down_count, 1);
  WY_TEST_CHECK_EQ(button_pointer.last_event,
                   static_cast<uint32_t>(WY_COMPONENT_EVENT_POINTER_DOWN));
  WY_TEST_CHECK_EQ(button_pointer.last_class, static_cast<uint32_t>(WY_EVENT_CLASS_INPUT_POINTER));
  WY_TEST_CHECK_EQ(button_pointer.last_phase, 1u);
  WY_TEST_CHECK_EQ(button_pointer.target, button);
  WY_TEST_CHECK_EQ(button_pointer.current_target, button);
  WY_TEST_CHECK(std::fabs(button_pointer.x - 60.0f) < 3.0f);
  WY_TEST_CHECK(std::fabs(button_pointer.y - 30.0f) < 3.0f);
  WY_TEST_CHECK_EQ(button_pointer.button, 1);
  WY_TEST_CHECK(root_pointer.phase_count[0] >= 1);
  WY_TEST_CHECK(root_pointer.phase_count[2] >= 1);
  wy_value pressed = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, button, WY_PROP_PRESSED, &pressed), WY_OK);
  WY_TEST_CHECK_EQ(pressed.u64, 1u);

  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 60.0f, 30.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, button, WY_PROP_PRESSED, &pressed), WY_OK);
  WY_TEST_CHECK_EQ(pressed.u64, 0u);
  WY_TEST_CHECK_EQ(button_events.total, 1);
  WY_TEST_CHECK_EQ(button_events.last_i64, static_cast<int64_t>(WY_ACTIVATION_POINTER));

  button_key = RawEventCapture{};
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
  WY_TEST_CHECK_EQ(button_key.last_event, static_cast<uint32_t>(WY_COMPONENT_EVENT_KEY_DOWN));
  WY_TEST_CHECK_EQ(button_key.last_class, static_cast<uint32_t>(WY_EVENT_CLASS_INPUT_KEY));
  WY_TEST_CHECK_EQ(button_key.key, static_cast<int32_t>(WY_KEY_ENTER));
  WY_TEST_CHECK_EQ(button_events.total, 2);
  WY_TEST_CHECK_EQ(button_events.last_i64, static_cast<int64_t>(WY_ACTIVATION_KEY));

  /* Focus changes are visible to component subscriptions. */
  EventCounter focus_events;
  wy_subscription focus_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_focus(ctx, button, CountEvent, &focus_events, &focus_sub),
                   WY_OK);
  wy_style second_style = button_style;
  second_style.left.value = 200.0f;
  const wy_component second_button = CreateType(ctx, WY_TYPE_BUTTON, root, &second_style);
  WY_TEST_CHECK(second_button != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, 0) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 240.0f, 30.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 240.0f, 30.0f, 1), WY_OK);
  WY_TEST_CHECK(focus_events.total >= 1);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, focus_sub), WY_OK);

  /* ScrollArea applies the offset to its content and reports the real extent. */
  wy_style viewport_style = {};
  wy_style_init(&viewport_style, sizeof(viewport_style));
  viewport_style.position = WY_POSITION_ABSOLUTE;
  viewport_style.left.kind = WY_LENGTH_PX;
  viewport_style.left.value = 0.0f;
  viewport_style.top.kind = WY_LENGTH_PX;
  viewport_style.top.value = 100.0f;
  viewport_style.width.kind = WY_LENGTH_PX;
  viewport_style.width.value = 100.0f;
  viewport_style.height.kind = WY_LENGTH_PX;
  viewport_style.height.value = 60.0f;
  const wy_component scroll_area = CreateType(ctx, WY_TYPE_SCROLL_AREA, root, &viewport_style);
  wy_style content_style = {};
  wy_style_init(&content_style, sizeof(content_style));
  content_style.position = WY_POSITION_ABSOLUTE;
  content_style.left.kind = WY_LENGTH_PX;
  content_style.left.value = 0.0f;
  content_style.top.kind = WY_LENGTH_PX;
  content_style.top.value = 0.0f;
  content_style.width.kind = WY_LENGTH_PX;
  content_style.width.value = 100.0f;
  content_style.height.kind = WY_LENGTH_PX;
  content_style.height.value = 200.0f;
  const wy_component content = CreateType(ctx, WY_TYPE_TEXT, scroll_area, &content_style);
  WY_TEST_CHECK(wy_context_commit(ctx, 0) != 0);
  wy_value extent = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, scroll_area, WY_PROP_CONTENT_EXTENT, &extent), WY_OK);
  WY_TEST_CHECK(extent.f64 >= 190.0);
  EventCounter scroll_events;
  wy_subscription scroll_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, scroll_area, WY_EVENT_SCROLLED, CountEvent,
                                                &scroll_events, &scroll_sub),
                   WY_OK);
  RawEventCapture wheel_capture;
  wy_subscription wheel_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_wheel(ctx, root, CaptureRawEvent, &wheel_capture, &wheel_sub),
                   WY_OK);
  const wy_rect before = wy_node_get_layout(ctx, content);
  WY_TEST_CHECK_EQ(wy_context_inject_wheel(ctx, 50.0f, 120.0f, 0.0f, 30.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(wheel_capture.last_event, static_cast<uint32_t>(WY_COMPONENT_EVENT_WHEEL));
  WY_TEST_CHECK(std::fabs(wheel_capture.dy - 30.0f) < 1e-3f);
  WY_TEST_CHECK(wheel_capture.target == scroll_area || wheel_capture.target == content);
  WY_TEST_CHECK_EQ(wheel_capture.current_target, root);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, wheel_sub), WY_OK);
  wy_value offset = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, scroll_area, WY_PROP_OFFSET, &offset), WY_OK);
  WY_TEST_CHECK(std::fabs(offset.f64 - 30.0) < 1e-6);
  WY_TEST_CHECK(scroll_events.total >= 1);
  const wy_rect after = wy_node_get_layout(ctx, content);
  WY_TEST_CHECK(std::fabs((before.y - after.y) - 30.0f) < 0.01f);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, scroll_sub), WY_OK);

  wy_style scrollbar_style = {};
  wy_style_init(&scrollbar_style, sizeof(scrollbar_style));
  scrollbar_style.position = WY_POSITION_ABSOLUTE;
  scrollbar_style.left.kind = WY_LENGTH_PX;
  scrollbar_style.left.value = 120.0f;
  scrollbar_style.top.kind = WY_LENGTH_PX;
  scrollbar_style.top.value = 100.0f;
  scrollbar_style.width.kind = WY_LENGTH_PX;
  scrollbar_style.width.value = 12.0f;
  scrollbar_style.height.kind = WY_LENGTH_PX;
  scrollbar_style.height.value = 100.0f;
  const wy_component scrollbar = CreateType(ctx, WY_TYPE_SCROLLBAR, root, &scrollbar_style);
  WY_TEST_CHECK(scrollbar != 0);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scrollbar, WY_PROP_VERTICAL, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, scrollbar, WY_PROP_MIN, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, scrollbar, WY_PROP_MAX, 100.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, 0) != 0);
  const wy_rect scrollbar_rect = wy_node_get_layout(ctx, scrollbar);
  const float scrollbar_x = scrollbar_rect.x + scrollbar_rect.w * 0.5f;
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, scrollbar_x, 150.0f, 1),
                   WY_OK);
  wy_value dragging = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, scrollbar, WY_PROP_DRAGGING, &dragging), WY_OK);
  WY_TEST_CHECK_EQ(dragging.u64, 1u);
  wy_value scrollbar_at_down = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, scrollbar, WY_PROP_VALUE, &scrollbar_at_down), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, scrollbar_x, 190.0f, 1),
                   WY_OK);
  wy_value scrollbar_value = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, scrollbar, WY_PROP_VALUE, &scrollbar_value), WY_OK);
  WY_TEST_CHECK(scrollbar_value.f64 > scrollbar_at_down.f64);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, scrollbar_x, 190.0f, 1),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, scrollbar, WY_PROP_DRAGGING, &dragging), WY_OK);
  WY_TEST_CHECK_EQ(dragging.u64, 0u);

  /* Text editing/candidates are delivered with the IME payload. */
  wy_style input_style = {};
  wy_style_init(&input_style, sizeof(input_style));
  input_style.position = WY_POSITION_ABSOLUTE;
  input_style.left.kind = WY_LENGTH_PX;
  input_style.left.value = 0.0f;
  input_style.top.kind = WY_LENGTH_PX;
  input_style.top.value = 180.0f;
  input_style.width.kind = WY_LENGTH_PX;
  input_style.width.value = 200.0f;
  input_style.height.kind = WY_LENGTH_PX;
  input_style.height.value = 30.0f;
  const wy_component input = CreateType(ctx, WY_TYPE_INPUT, root, &input_style);
  WY_TEST_CHECK(input != 0);
  wy_subscription input_text_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_text(ctx, input, CaptureRawEvent, &input_text, &input_text_sub),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, 0) != 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, "abc", 3), WY_OK);
  WY_TEST_CHECK(input_text.total >= 1);
  WY_TEST_CHECK(input_text.text == "abc");
  WY_TEST_CHECK(input_text.saw_raw_input);
  wy_str input_value = {};
  WY_TEST_CHECK_EQ(wy_input_get_text(ctx, input, &input_value), WY_OK);
  WY_TEST_CHECK(input_value.len == 3 && std::memcmp(input_value.data, "abc", 3) == 0);

  WY_TEST_CHECK_EQ(wy_context_inject_text_editing(ctx, "ni", 2, 2, 2, 0, 2), WY_OK);
  WY_TEST_CHECK_EQ(input_text.last_event, static_cast<uint32_t>(WY_COMPONENT_EVENT_TEXT_EDITING));
  WY_TEST_CHECK_EQ(input_text.composition_start, 0);
  std::string composition;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, input, WY_QUERY_COMPOSITION, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         auto* out = static_cast<std::string*>(user);
                         if (item->value.kind == WY_VALUE_STR) {
                           out->assign(item->value.str.data, item->value.str.len);
                         }
                         return WY_QUERY_STOP;
                       },
                       &composition),
                   WY_OK);
  WY_TEST_CHECK(composition == "ni");
  const char* candidates[] = {"ni", "你", "泥"};
  WY_TEST_CHECK_EQ(wy_context_inject_text_candidates(ctx, candidates, 3, 1), WY_OK);
  WY_TEST_CHECK_EQ(input_text.candidate_count, 3);
  WY_TEST_CHECK_EQ(input_text.selected_candidate, 1);
  WY_TEST_CHECK_EQ(input_text.text, "你");
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, input_text_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_SECURE, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, "secret", 6), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, 0) != 0);
  wy_buffer* a11y_dump = nullptr;
  WY_TEST_CHECK_EQ(wy_context_dump_a11y(ctx, &a11y_dump), WY_OK);
  if (a11y_dump != nullptr) {
    uint32_t a11y_size = 0;
    const char* a11y_text = wy_buffer_data(a11y_dump, &a11y_size);
    WY_TEST_CHECK(a11y_text != nullptr && a11y_size != 0);
    if (a11y_text != nullptr) {
      const std::string dump(a11y_text, a11y_size);
      WY_TEST_CHECK(dump.find("secret") == std::string::npos);
    }
    wy_buffer_release(a11y_dump);
  }

  /* Slot introspection returns stable slot IDs and children. */
  wy_component slot_child_a = CreateType(ctx, WY_TYPE_TEXT, root);
  wy_component slot_child_b = CreateType(ctx, WY_TYPE_TEXT, root);
  wy_slot slot_desc[2] = {};
  slot_desc[0].struct_size = WY_SLOT_MIN_SIZE;
  slot_desc[0].slot_id = 41;
  slot_desc[0].child = slot_child_a;
  slot_desc[1].struct_size = WY_SLOT_MIN_SIZE;
  slot_desc[1].slot_id = 42;
  slot_desc[1].child = slot_child_b;
  wy_component_desc host_desc = wy_component_desc_zero();
  host_desc.type_id = WY_TYPE_CONTAINER;
  host_desc.parent = root;
  host_desc.slots = slot_desc;
  host_desc.slot_count = 2;
  wy_component slot_host = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &host_desc, &slot_host), WY_OK);
  struct SlotCapture {
    uint32_t count = 0;
    uint32_t ids[2] = {0, 0};
    wy_component children[2] = {0, 0};
  } slot_capture;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, slot_host, WY_QUERY_SLOTS, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         auto* capture = static_cast<SlotCapture*>(user);
                         const auto* slot = static_cast<const wy_slot*>(item->data);
                         if (slot != nullptr && capture->count < 2) {
                           capture->ids[capture->count] = slot->slot_id;
                           capture->children[capture->count] = slot->child;
                           ++capture->count;
                         }
                         return WY_OK;
                       },
                       &slot_capture),
                   WY_OK);
  WY_TEST_CHECK_EQ(slot_capture.count, 2u);
  WY_TEST_CHECK_EQ(slot_capture.ids[0], 41u);
  WY_TEST_CHECK_EQ(slot_capture.ids[1], 42u);
  WY_TEST_CHECK_EQ(slot_capture.children[0], slot_child_a);
  WY_TEST_CHECK_EQ(slot_capture.children[1], slot_child_b);
  EventCounter expanded_events;
  wy_subscription expanded_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, slot_host, WY_EVENT_EXPANDED_CHANGED,
                                                CountEvent, &expanded_events, &expanded_sub),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, slot_host, WY_PROP_EXPANDED, 1), WY_OK);
  WY_TEST_CHECK_EQ(expanded_events.total, 1);
  WY_TEST_CHECK_EQ(expanded_events.last_event, static_cast<uint32_t>(WY_EVENT_EXPANDED_CHANGED));
  WY_TEST_CHECK_EQ(expanded_events.last_u64, 1u);
  wy_a11y_info slot_a11y = {};
  slot_a11y.struct_size = sizeof(slot_a11y);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, slot_host, &slot_a11y), WY_OK);
  WY_TEST_CHECK((slot_a11y.flags & WY_A11Y_EXPANDED) != 0);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, expanded_sub), WY_OK);

  /* 2D animation completion is a component event, also under reduced motion. */
  EventCounter animation_events;
  wy_subscription animation_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_animation_completed(ctx, button, CountEvent, &animation_events,
                                                       &animation_sub),
                   WY_OK);
  wy_animation_key keys[2] = {wy_animation_key_zero(), wy_animation_key_zero()};
  keys[0].prop = WY_PROP_OPACITY;
  keys[0].time = 0.0;
  keys[0].value = wy_value_f64(1.0);
  keys[1].prop = WY_PROP_OPACITY;
  keys[1].time = 1.0;
  keys[1].value = wy_value_f64(0.5);
  wy_animation_desc animation_desc = wy_animation_desc_zero();
  animation_desc.target = button;
  animation_desc.keys = keys;
  animation_desc.key_count = 2;
  animation_desc.duration_ms = 10;
  wy_animation animation = 0;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &animation_desc, &animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK(wy_context_frame(ctx, 0.02) == WY_OK);
  WY_TEST_CHECK(animation_events.total >= 1);
  WY_TEST_CHECK_EQ(animation_events.last_event,
                   static_cast<uint32_t>(WY_COMPONENT_EVENT_ANIMATION_COMPLETED));
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, animation_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);

  /* Modal escape and backdrop use the configured close policies. */
  const wy_component modal = CreateType(ctx, WY_TYPE_MODAL, root);
  WY_TEST_CHECK(modal != 0);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, modal, WY_PROP_TITLE, "Title", 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_CLOSE_ON_ESCAPE, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_CLOSE_ON_BACKDROP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, 0) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0), WY_OK);
  wy_value open = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, modal, WY_PROP_OPEN, &open), WY_OK);
  WY_TEST_CHECK_EQ(open.u64, 0u);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, 0) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 300.0f, 220.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 300.0f, 220.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, modal, WY_PROP_OPEN, &open), WY_OK);
  WY_TEST_CHECK_EQ(open.u64, 0u);

  /* Tooltip delay follows the anchor hover chain through frames. */
  const wy_component anchor_button = CreateType(ctx, WY_TYPE_BUTTON, root, &second_style);
  const wy_component tooltip = CreateType(ctx, WY_TYPE_TOOLTIP, root);
  WY_TEST_CHECK(anchor_button != 0 && tooltip != 0);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, tooltip, WY_PROP_TEXT, "Hint", 4), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, tooltip, WY_PROP_ANCHOR, anchor_button), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, tooltip, WY_PROP_DELAY_MS, 5), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, 0) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 240.0f, 30.0f, 0), WY_OK);
  WY_TEST_CHECK(wy_context_frame(ctx, 0.02) == WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, tooltip, WY_PROP_OPEN, &open), WY_OK);
  WY_TEST_CHECK_EQ(open.u64, 1u);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 300.0f, 220.0f, 0), WY_OK);
  WY_TEST_CHECK(wy_context_frame(ctx, 0.02) == WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, tooltip, WY_PROP_OPEN, &open), WY_OK);
  WY_TEST_CHECK_EQ(open.u64, 0u);

  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, button_pointer_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, root_pointer_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, button_key_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, button_event_sub), WY_OK);
  wy_context_destroy(ctx);
}

wy_style ComputedStyle(wy_context* ctx, wy_component component) {
  wy_style out = {};
  wy_style_init(&out, sizeof(out));
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, component, WY_QUERY_COMPUTED_STYLE, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         if (item->data != nullptr && item->data_size >= sizeof(wy_style)) {
                           *static_cast<wy_style*>(user) =
                               *static_cast<const wy_style*>(item->data);
                         }
                         return WY_QUERY_STOP;
                       },
                       &out),
                   WY_OK);
  return out;
}

void TestStyleStateTransitions() {
  wy_context* ctx = MakeContext(460, 360);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  auto make_base = [](float top, uint32_t duration_ms, int32_t easing, uint32_t delay_ms,
                      uint32_t flags) {
    wy_style base = {};
    wy_style_init(&base, sizeof(base));
    base.position = WY_POSITION_ABSOLUTE;
    base.left.kind = WY_LENGTH_PX;
    base.left.value = 10.0f;
    base.top.kind = WY_LENGTH_PX;
    base.top.value = top;
    base.width.kind = WY_LENGTH_PX;
    base.width.value = 100.0f;
    base.height.kind = WY_LENGTH_PX;
    base.height.value = 40.0f;
    base.background = wy_color{0, 0, 0, 255};
    base.border_color = wy_color{10, 20, 30, 255};
    for (int index = 0; index < 4; ++index) {
      base.border_width[index] = 1.0f;
      base.border_radius[index] = 2.0f;
    }
    base.opacity = 1.0f;
    base.transition_duration_ms = duration_ms;
    base.transition_delay_ms = delay_ms;
    base.transition_easing = easing;
    base.transition_properties = WY_STYLE_TRANSITION_ALL;
    base.transition_flags = flags;
    return base;
  };
  auto near = [](float actual, float expected, float tolerance = 0.02f) {
    return std::fabs(actual - expected) <= tolerance;
  };

  wy_style base = make_base(10.0f, 100, WY_EASING_LINEAR, 0, 0);
  const wy_component button = CreateType(ctx, WY_TYPE_BUTTON, root, &base);
  WY_TEST_CHECK(button != 0);
  wy_style invalid = base;
  invalid.transition_easing = WY_EASING_STEP + 1;
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, button, &invalid), WY_ERR_INVALID_ARGUMENT);
  invalid = base;
  invalid.transition_properties = 1u << 20;
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, button, &invalid), WY_ERR_INVALID_ARGUMENT);
  invalid = base;
  invalid.transition_flags = 1u << 20;
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, button, &invalid), WY_ERR_INVALID_ARGUMENT);

  wy_style hover = base;
  hover.background = wy_color{200, 40, 80, 255};
  hover.border_color = wy_color{110, 130, 150, 255};
  for (int index = 0; index < 4; ++index) {
    hover.border_width[index] = 3.0f;
    hover.border_radius[index] = 12.0f;
    hover.padding[index] = 8.0f;
  }
  hover.opacity = 0.5f;
  hover.transform[0] = 2.0f;
  hover.transform[3] = 2.0f;
  hover.transform[4] = 20.0f;
  hover.transform[5] = 10.0f;
  hover.width.value = 200.0f;
  hover.height.value = 80.0f;
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, button, WY_STYLE_STATE_HOVER, &hover), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  wy_style computed = ComputedStyle(ctx, button);
  WY_TEST_CHECK_EQ(computed.background.r, 0);
  WY_TEST_CHECK(near(computed.opacity, 1.0f));
  WY_TEST_CHECK(near(computed.width.value, 100.0f));
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 60.0f, 30.0f, 0), WY_OK);
  computed = ComputedStyle(ctx, button);
  WY_TEST_CHECK_EQ(computed.background.r, 0);
  WY_TEST_CHECK(near(computed.opacity, 1.0f));
  WY_TEST_CHECK(near(computed.width.value, 100.0f));

  /* Deterministic midpoint: linear progress over 100 ms applies to background,
   * border, opacity, transform and geometry together. */
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  computed = ComputedStyle(ctx, button);
  WY_TEST_CHECK_EQ(computed.background.r, 100);
  WY_TEST_CHECK_EQ(computed.background.g, 20);
  WY_TEST_CHECK_EQ(computed.border_color.r, 60);
  WY_TEST_CHECK(near(computed.border_width[0], 2.0f));
  WY_TEST_CHECK(near(computed.border_radius[0], 7.0f));
  WY_TEST_CHECK(near(computed.opacity, 0.75f));
  WY_TEST_CHECK(near(computed.transform[0], 1.5f));
  WY_TEST_CHECK(near(computed.transform[3], 1.5f));
  WY_TEST_CHECK(near(computed.transform[4], 10.0f));
  WY_TEST_CHECK(near(computed.transform[5], 5.0f));
  WY_TEST_CHECK(near(computed.width.value, 150.0f));
  WY_TEST_CHECK(near(computed.height.value, 60.0f));
  WY_TEST_CHECK(near(computed.padding[0], 4.0f));
  wy_rect layout = wy_node_get_layout(ctx, button);
  WY_TEST_CHECK(near(layout.w, 150.0f, 0.1f));
  WY_TEST_CHECK(near(layout.h, 60.0f, 0.1f));

  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  computed = ComputedStyle(ctx, button);
  WY_TEST_CHECK_EQ(computed.background.r, 200);
  WY_TEST_CHECK_EQ(computed.background.g, 40);
  WY_TEST_CHECK_EQ(computed.border_color.r, 110);
  WY_TEST_CHECK(near(computed.border_width[0], 3.0f));
  WY_TEST_CHECK(near(computed.border_radius[0], 12.0f));
  WY_TEST_CHECK(near(computed.opacity, 0.5f));
  WY_TEST_CHECK(near(computed.transform[0], 2.0f));
  WY_TEST_CHECK(near(computed.transform[4], 20.0f));
  WY_TEST_CHECK(near(computed.width.value, 200.0f));
  WY_TEST_CHECK(near(computed.height.value, 80.0f));
  layout = wy_node_get_layout(ctx, button);
  WY_TEST_CHECK(near(layout.w, 200.0f, 0.1f));
  WY_TEST_CHECK(near(layout.h, 80.0f, 0.1f));

  /* Interruption restarts from the current interpolated values. */
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 450.0f, 350.0f, 0), WY_OK);
  computed = ComputedStyle(ctx, button);
  WY_TEST_CHECK_EQ(computed.background.r, 200);
  WY_TEST_CHECK(near(computed.width.value, 200.0f));
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.04), WY_OK);
  computed = ComputedStyle(ctx, button);
  WY_TEST_CHECK_EQ(computed.background.r, 120);
  WY_TEST_CHECK(near(computed.width.value, 160.0f));
  WY_TEST_CHECK(near(computed.opacity, 0.7f));
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 60.0f, 30.0f, 0), WY_OK);
  computed = ComputedStyle(ctx, button);
  WY_TEST_CHECK_EQ(computed.background.r, 120);
  WY_TEST_CHECK(near(computed.width.value, 160.0f));
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  computed = ComputedStyle(ctx, button);
  WY_TEST_CHECK_EQ(computed.background.r, 160);
  WY_TEST_CHECK(near(computed.width.value, 180.0f));
  WY_TEST_CHECK(near(computed.opacity, 0.6f));
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  computed = ComputedStyle(ctx, button);
  WY_TEST_CHECK_EQ(computed.background.r, 200);
  WY_TEST_CHECK(near(computed.width.value, 200.0f));
  WY_TEST_CHECK(near(computed.opacity, 0.5f));

  /* Delayed ease-out transition: the delay holds the start value, then the
   * easing curve lands exactly on the target at convergence. */
  wy_style delayed = make_base(160.0f, 100, WY_EASING_EASE_OUT, 50, 0);
  const wy_component delayed_button = CreateType(ctx, WY_TYPE_BUTTON, root, &delayed);
  wy_style delayed_hover = delayed;
  delayed_hover.background = wy_color{200, 0, 0, 255};
  WY_TEST_CHECK_EQ(
      wy_component_set_state_style(ctx, delayed_button, WY_STYLE_STATE_HOVER, &delayed_hover),
      WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 60.0f, 180.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.04), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, delayed_button).background.r, 0);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.06), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, delayed_button).background.r, 150);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, delayed_button).background.r, 200);

  /* Reduced motion snaps immediately; the explicit ignore flag opts out. */
  ctx->system_theme_valid = true;
  ctx->system_theme.flags = static_cast<uint32_t>(WY_SYSTEM_THEME_REDUCED_MOTION);
  wy_style reduced = make_base(240.0f, 100, WY_EASING_LINEAR, 0, 0);
  const wy_component reduced_button = CreateType(ctx, WY_TYPE_BUTTON, root, &reduced);
  wy_style reduced_hover = reduced;
  reduced_hover.background = wy_color{200, 0, 0, 255};
  WY_TEST_CHECK_EQ(
      wy_component_set_state_style(ctx, reduced_button, WY_STYLE_STATE_HOVER, &reduced_hover),
      WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 60.0f, 260.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, reduced_button).background.r, 200);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, reduced_button).background.r, 200);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 450.0f, 350.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, reduced_button).background.r, 0);

  wy_style ignoring =
      make_base(240.0f, 100, WY_EASING_LINEAR, 0, WY_STYLE_TRANSITION_FLAG_IGNORE_REDUCED_MOTION);
  ignoring.left.value = 200.0f;
  const wy_component ignoring_button = CreateType(ctx, WY_TYPE_BUTTON, root, &ignoring);
  wy_style ignoring_hover = ignoring;
  ignoring_hover.background = wy_color{200, 0, 0, 255};
  WY_TEST_CHECK_EQ(
      wy_component_set_state_style(ctx, ignoring_button, WY_STYLE_STATE_HOVER, &ignoring_hover),
      WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 250.0f, 260.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, ignoring_button).background.r, 0);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, ignoring_button).background.r, 100);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, ignoring_button).background.r, 200);

  /* The common opacity property uses the same transition configuration. */
  ctx->system_theme.flags = 0;
  const wy_component opacity_button = CreateType(ctx, WY_TYPE_BUTTON, root, &base);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, opacity_button, WY_PROP_OPACITY, 0.25), WY_OK);
  wy_value opacity_value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, opacity_button, WY_PROP_OPACITY, &opacity_value), WY_OK);
  WY_TEST_CHECK(near(static_cast<float>(opacity_value.f64), 0.25f));
  WY_TEST_CHECK(near(ComputedStyle(ctx, opacity_button).opacity, 1.0f));
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  WY_TEST_CHECK(near(ComputedStyle(ctx, opacity_button).opacity, 0.625f));
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  WY_TEST_CHECK(near(ComputedStyle(ctx, opacity_button).opacity, 0.25f));

  wy_context_destroy(ctx);
}

void TestStateStyleOpacityPresence() {
  wy_context* ctx = MakeContext(320, 240);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  auto make_base = [](float left, float top) {
    wy_style base = {};
    wy_style_init(&base, sizeof(base));
    base.position = WY_POSITION_ABSOLUTE;
    base.left.kind = WY_LENGTH_PX;
    base.left.value = left;
    base.top.kind = WY_LENGTH_PX;
    base.top.value = top;
    base.width.kind = WY_LENGTH_PX;
    base.width.value = 100.0f;
    base.height.kind = WY_LENGTH_PX;
    base.height.value = 40.0f;
    base.background = wy_color{0, 0, 0, 255};
    return base;
  };
  auto near = [](float actual, float expected, float tolerance = 0.02f) {
    return std::fabs(actual - expected) <= tolerance;
  };
  wy_style base = make_base(10.0f, 10.0f);
  base.opacity = 0.5f;
  const wy_component button = CreateType(ctx, WY_TYPE_BUTTON, root, &base);
  WY_TEST_CHECK(button != 0);
  wy_style partial_hover = {};
  wy_style_init(&partial_hover, sizeof(partial_hover));
  partial_hover.background = wy_color{200, 40, 80, 255};
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, button, WY_STYLE_STATE_HOVER, &partial_hover),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 60.0f, 30.0f, 0), WY_OK);
  wy_style computed = ComputedStyle(ctx, button);
  WY_TEST_CHECK_EQ(computed.background.r, 200);
  WY_TEST_CHECK(near(computed.opacity, 0.5f));

  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, button, WY_PROP_OPACITY, 0.25), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  computed = ComputedStyle(ctx, button);
  WY_TEST_CHECK_EQ(computed.background.r, 200);
  WY_TEST_CHECK(near(computed.opacity, 0.25f));

  wy_style explicit_one = {};
  wy_style_init(&explicit_one, sizeof(explicit_one));
  explicit_one.background = wy_color{200, 40, 80, 255};
  wy_style_set_opacity(&explicit_one, 1.0f);
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, button, WY_STYLE_STATE_HOVER, &explicit_one),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  computed = ComputedStyle(ctx, button);
  WY_TEST_CHECK(near(computed.opacity, 1.0f));
  wy_style explicit_half = explicit_one;
  wy_style_set_opacity(&explicit_half, 0.5f);
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, button, WY_STYLE_STATE_HOVER, &explicit_half),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(near(ComputedStyle(ctx, button).opacity, 0.5f));

  /* Explicit opacity overrides still participate in transitions. */
  wy_style transition_base = make_base(10.0f, 100.0f);
  transition_base.opacity = 0.5f;
  transition_base.transition_duration_ms = 100;
  transition_base.transition_easing = WY_EASING_LINEAR;
  transition_base.transition_properties = WY_STYLE_TRANSITION_OPACITY;
  const wy_component transition_button = CreateType(ctx, WY_TYPE_BUTTON, root, &transition_base);
  wy_style transition_hover = {};
  wy_style_init(&transition_hover, sizeof(transition_hover));
  transition_hover.background = wy_color{20, 30, 40, 255};
  wy_style_set_opacity(&transition_hover, 1.0f);
  WY_TEST_CHECK_EQ(
      wy_component_set_state_style(ctx, transition_button, WY_STYLE_STATE_HOVER, &transition_hover),
      WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 60.0f, 120.0f, 0), WY_OK);
  WY_TEST_CHECK(near(ComputedStyle(ctx, transition_button).opacity, 0.5f));
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  WY_TEST_CHECK(near(ComputedStyle(ctx, transition_button).opacity, 0.75f));
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  WY_TEST_CHECK(near(ComputedStyle(ctx, transition_button).opacity, 1.0f));
  wy_context_destroy(ctx);
}

void TestLegacyStyleCompatibility() {
  wy_context* ctx = MakeContext(240, 200);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  alignas(wy_style) unsigned char storage[sizeof(wy_style) + 32];
  auto legacy_style = [&](uint32_t declared) -> wy_style* {
    std::memset(storage, 0xAB, sizeof(storage));
    std::memcpy(storage, &declared, sizeof(declared));
    wy_style* style = reinterpret_cast<wy_style*>(storage);
    wy_style_init(style, declared);
    return style;
  };
  for (uint32_t size : {268u, 284u, 300u}) {
    wy_style* legacy = legacy_style(size);
    WY_TEST_CHECK_EQ(legacy->struct_size, size);
    WY_TEST_CHECK_EQ(legacy->display, WY_DISPLAY_BLOCK);
    WY_TEST_CHECK(legacy->opacity == 1.0f);
    WY_TEST_CHECK(legacy->transform[0] == 1.0f);
    WY_TEST_CHECK(std::signbit(legacy->gap));
    for (size_t index = size; index < sizeof(storage); ++index) {
      WY_TEST_CHECK_EQ(storage[index], static_cast<unsigned char>(0xAB));
    }
  }
  WY_TEST_CHECK_EQ(sizeof(wy_style), 320u);
  wy_style fresh = {};
  wy_style_init(&fresh, sizeof(fresh));
  WY_TEST_CHECK_EQ(fresh.struct_size, sizeof(wy_style));
  WY_TEST_CHECK_EQ(fresh.border_colors[0].a, 0);
  WY_TEST_CHECK_EQ(fresh.shadow_ambient_blur, 0.0f);
  WY_TEST_CHECK_EQ(fresh.transition_properties, 0u);
  WY_TEST_CHECK(std::signbit(fresh.gap));

  /* Direct canvas objects: current and legacy explicit layouts (#104/#105). */
  wy_canvas_desc fresh_canvas = {};
  wy_canvas_desc_init(&fresh_canvas, sizeof(fresh_canvas));
  WY_TEST_CHECK_EQ(fresh_canvas.struct_size, sizeof(wy_canvas_desc));
  WY_TEST_CHECK_EQ(fresh_canvas.style.struct_size, sizeof(wy_style));
  WY_TEST_CHECK_EQ(fresh_canvas.antialias, 1);
  alignas(wy_canvas_desc) unsigned char direct_legacy_canvas[276 + 32];
  std::memset(direct_legacy_canvas, 0xAB, sizeof(direct_legacy_canvas));
  wy_canvas_desc_init(reinterpret_cast<wy_canvas_desc*>(direct_legacy_canvas), 276u);
  WY_TEST_CHECK_EQ(reinterpret_cast<const wy_canvas_desc*>(direct_legacy_canvas)->struct_size,
                   276u);
  WY_TEST_CHECK_EQ(reinterpret_cast<const wy_style*>(direct_legacy_canvas + 4)->struct_size, 268u);
  for (size_t index = 276; index < sizeof(direct_legacy_canvas); ++index) {
    WY_TEST_CHECK_EQ(direct_legacy_canvas[index], static_cast<unsigned char>(0xAB));
  }

  /* Uninitialized struct_size garbage and canary safety (#92). */
  void (*legacy_init_symbol)(wy_style*) = &wy_style_init;
  for (uint32_t garbage : {300u, 268u, 320u, 100u, 1000u}) {
    alignas(wy_style) unsigned char symbol_storage[sizeof(wy_style) + 32];
    std::memset(symbol_storage, 0xAB, sizeof(symbol_storage));
    std::memcpy(symbol_storage, &garbage, sizeof(garbage));
    legacy_init_symbol(reinterpret_cast<wy_style*>(symbol_storage));
    const auto* initialized = reinterpret_cast<const wy_style*>(symbol_storage);
    WY_TEST_CHECK_EQ(initialized->struct_size, 268u);
    WY_TEST_CHECK_EQ(initialized->display, WY_DISPLAY_BLOCK);
    WY_TEST_CHECK(initialized->opacity == 1.0f);
    for (size_t index = 268; index < sizeof(symbol_storage); ++index) {
      WY_TEST_CHECK_EQ(symbol_storage[index], static_cast<unsigned char>(0xAB));
    }
  }
  alignas(wy_style) unsigned char current_storage[sizeof(wy_style) + 32];
  std::memset(current_storage, 0x5A, sizeof(current_storage));
  wy_style_init(reinterpret_cast<wy_style*>(current_storage), sizeof(wy_style));
  auto* current_style = reinterpret_cast<wy_style*>(current_storage);
  WY_TEST_CHECK_EQ(current_style->struct_size, sizeof(wy_style));
  WY_TEST_CHECK_EQ(current_style->transition_properties, 0u);
  WY_TEST_CHECK(std::signbit(current_style->gap));
  for (size_t index = sizeof(wy_style); index < sizeof(current_storage); ++index) {
    WY_TEST_CHECK_EQ(current_storage[index], static_cast<unsigned char>(0x5A));
  }

  /* Current and legacy style/canvas heap/pointer-helper paths use explicit
   * sizes and never truncate current layouts or overrun legacy buffers (#104/#105). */
  {
    auto* heap_style = static_cast<wy_style*>(std::malloc(sizeof(wy_style) + 32));
    WY_TEST_CHECK(heap_style != nullptr);
    if (heap_style != nullptr) {
      auto* raw = reinterpret_cast<unsigned char*>(heap_style);
      std::memset(raw, 0xAB, sizeof(wy_style) + 32);
      InitStyleThroughPointer(heap_style, sizeof(wy_style));
      WY_TEST_CHECK_EQ(heap_style->struct_size, sizeof(wy_style));
      WY_TEST_CHECK_EQ(heap_style->transition_properties, 0u);
      WY_TEST_CHECK(std::signbit(heap_style->gap));
      for (size_t index = sizeof(wy_style); index < sizeof(wy_style) + 32u; ++index) {
        WY_TEST_CHECK_EQ(raw[index], static_cast<unsigned char>(0xAB));
      }
      std::free(heap_style);
    }
  }
  {
    auto* heap_canvas = static_cast<wy_canvas_desc*>(std::malloc(sizeof(wy_canvas_desc) + 32));
    WY_TEST_CHECK(heap_canvas != nullptr);
    if (heap_canvas != nullptr) {
      auto* raw = reinterpret_cast<unsigned char*>(heap_canvas);
      std::memset(raw, 0xAB, sizeof(wy_canvas_desc) + 32);
      InitCanvasDescThroughPointer(heap_canvas, sizeof(wy_canvas_desc));
      WY_TEST_CHECK_EQ(heap_canvas->struct_size, sizeof(wy_canvas_desc));
      WY_TEST_CHECK_EQ(heap_canvas->style.struct_size, sizeof(wy_style));
      WY_TEST_CHECK_EQ(heap_canvas->antialias, 1);
      for (size_t index = sizeof(wy_canvas_desc); index < sizeof(wy_canvas_desc) + 32u; ++index) {
        WY_TEST_CHECK_EQ(raw[index], static_cast<unsigned char>(0xAB));
      }
      std::free(heap_canvas);
    }
  }
  {
    auto* heap_style = static_cast<wy_style*>(std::malloc(sizeof(wy_style) + 32));
    WY_TEST_CHECK(heap_style != nullptr);
    if (heap_style != nullptr) {
      auto* raw = reinterpret_cast<unsigned char*>(heap_style);
      std::memset(raw, 0xAB, sizeof(wy_style) + 32);
      InitStyleThroughPointer(heap_style, 268u);
      WY_TEST_CHECK_EQ(heap_style->struct_size, 268u);
      WY_TEST_CHECK_EQ(heap_style->display, WY_DISPLAY_BLOCK);
      WY_TEST_CHECK(heap_style->opacity == 1.0f);
      WY_TEST_CHECK(heap_style->transform[0] == 1.0f);
      for (size_t index = 268; index < 268 + 32u; ++index) {
        WY_TEST_CHECK_EQ(raw[index], static_cast<unsigned char>(0xAB));
      }
      std::free(heap_style);
    }
  }
  {
    auto* heap_canvas = static_cast<wy_canvas_desc*>(std::malloc(sizeof(wy_canvas_desc) + 32));
    WY_TEST_CHECK(heap_canvas != nullptr);
    if (heap_canvas != nullptr) {
      auto* raw = reinterpret_cast<unsigned char*>(heap_canvas);
      std::memset(raw, 0xAB, sizeof(wy_canvas_desc) + 32);
      InitCanvasDescThroughPointer(heap_canvas, 276u);
      WY_TEST_CHECK_EQ(heap_canvas->struct_size, 276u);
      WY_TEST_CHECK_EQ(heap_canvas->style.struct_size, 268u);
      WY_TEST_CHECK_EQ(heap_canvas->style.display, WY_DISPLAY_BLOCK);
      for (size_t index = 276; index < 276 + 32u; ++index) {
        WY_TEST_CHECK_EQ(raw[index], static_cast<unsigned char>(0xAB));
      }
      std::free(heap_canvas);
    }
  }

  /* Zero-initialized legacy 268-byte styles never read adjacent memory (#93). */
  alignas(wy_style) unsigned char zero_legacy_storage[268 + 64];
  std::memset(zero_legacy_storage, 0xFF, sizeof(zero_legacy_storage));
  std::memset(zero_legacy_storage, 0, 268);
  auto* zero_legacy = reinterpret_cast<wy_style*>(zero_legacy_storage);
  zero_legacy->position = WY_POSITION_ABSOLUTE;
  zero_legacy->left.kind = WY_LENGTH_PX;
  zero_legacy->left.value = 4.0f;
  zero_legacy->top.kind = WY_LENGTH_PX;
  zero_legacy->top.value = 4.0f;
  zero_legacy->width.kind = WY_LENGTH_PX;
  zero_legacy->width.value = 50.0f;
  zero_legacy->height.kind = WY_LENGTH_PX;
  zero_legacy->height.value = 20.0f;
  zero_legacy->background = wy_color{1, 2, 3, 255};
  zero_legacy->border_color = wy_color{4, 5, 6, 255};
  const wy_node zero_box = wy_box_create(ctx, wy_context_root(ctx), zero_legacy);
  WY_TEST_CHECK(zero_box != 0);
  if (zero_box != 0) {
    WY_TEST_CHECK_EQ(wy_node_set_style(ctx, zero_box, zero_legacy), WY_OK);
  }
  wy_component_desc zero_desc = wy_component_desc_zero();
  zero_desc.type_id = WY_TYPE_BUTTON;
  zero_desc.parent = wy_context_root(ctx);
  zero_desc.style = zero_legacy;
  wy_component zero_button = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &zero_desc, &zero_button), WY_OK);
  if (zero_button != 0) {
    WY_TEST_CHECK_EQ(wy_component_set_style(ctx, zero_button, zero_legacy), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_destroy(ctx, zero_button), WY_OK);
  }
  for (size_t index = 268; index < sizeof(zero_legacy_storage); ++index) {
    WY_TEST_CHECK_EQ(zero_legacy_storage[index], static_cast<unsigned char>(0xFF));
  }

  const wy_component root = wy_context_root(ctx);
  wy_style* legacy = legacy_style(268u);
  legacy->position = WY_POSITION_ABSOLUTE;
  legacy->left.kind = WY_LENGTH_PX;
  legacy->left.value = 10.0f;
  legacy->top.kind = WY_LENGTH_PX;
  legacy->top.value = 10.0f;
  legacy->width.kind = WY_LENGTH_PX;
  legacy->width.value = 100.0f;
  legacy->height.kind = WY_LENGTH_PX;
  legacy->height.value = 40.0f;
  legacy->background = wy_color{5, 6, 7, 255};
  legacy->border_color = wy_color{8, 9, 10, 255};
  for (int index = 0; index < 4; ++index) {
    legacy->border_width[index] = 2.0f;
    legacy->border_radius[index] = 3.0f;
  }
  alignas(wy_style) unsigned char base_legacy_storage[sizeof(wy_style) + 32];
  std::memcpy(base_legacy_storage, storage, sizeof(storage));
  wy_style* base_legacy = reinterpret_cast<wy_style*>(base_legacy_storage);
  const wy_node box = wy_box_create(ctx, root, legacy);
  WY_TEST_CHECK(box != 0);
  if (box != 0) {
    WY_TEST_CHECK_EQ(wy_node_set_style(ctx, box, legacy), WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    const wy_rect box_rect = wy_node_get_layout(ctx, box);
    WY_TEST_CHECK(std::fabs(box_rect.w - 100.0f) < 0.01f);
  }
  alignas(wy_canvas_desc) unsigned char canvas_storage[sizeof(wy_canvas_desc) + 16];
  std::memset(canvas_storage, 0xAB, sizeof(canvas_storage));
  const uint32_t legacy_canvas_size =
      static_cast<uint32_t>(sizeof(wy_canvas_desc) - (sizeof(wy_style) - 268u));
  std::memcpy(canvas_storage, &legacy_canvas_size, sizeof(legacy_canvas_size));
  wy_canvas_desc* legacy_canvas = reinterpret_cast<wy_canvas_desc*>(canvas_storage);
  wy_canvas_desc_init_for_size(legacy_canvas, legacy_canvas_size);
  WY_TEST_CHECK_EQ(legacy_canvas->struct_size, legacy_canvas_size);
  WY_TEST_CHECK_EQ(legacy_canvas->style.struct_size, 268u);
  WY_TEST_CHECK_EQ(canvas_storage[legacy_canvas_size - 4], static_cast<unsigned char>(1));
  for (size_t index = legacy_canvas_size; index < sizeof(canvas_storage); ++index) {
    WY_TEST_CHECK_EQ(canvas_storage[index], static_cast<unsigned char>(0xAB));
  }
  WY_TEST_CHECK(wy_canvas_create(ctx, root, legacy_canvas) != 0);

  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = root;
  desc.style = legacy;
  wy_component button = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &button), WY_OK);
  WY_TEST_CHECK(button != 0);
  wy_style computed = ComputedStyle(ctx, button);
  WY_TEST_CHECK_EQ(computed.background.r, 5);
  WY_TEST_CHECK_EQ(computed.border_color.r, 8);
  WY_TEST_CHECK_EQ(computed.border_colors[0].a, 0);
  WY_TEST_CHECK(std::fabs(computed.width.value - 100.0f) < 0.01f);

  wy_style* legacy_state = legacy_style(268u);
  legacy_state->position = WY_POSITION_ABSOLUTE;
  legacy_state->left.kind = WY_LENGTH_PX;
  legacy_state->left.value = 10.0f;
  legacy_state->top.kind = WY_LENGTH_PX;
  legacy_state->top.value = 10.0f;
  legacy_state->width.kind = WY_LENGTH_PX;
  legacy_state->width.value = 100.0f;
  legacy_state->height.kind = WY_LENGTH_PX;
  legacy_state->height.value = 40.0f;
  legacy_state->background = wy_color{50, 60, 70, 255};
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, button, WY_STYLE_STATE_HOVER, legacy_state),
                   WY_OK);

  alignas(wy_style) unsigned char out_storage[sizeof(wy_style) + 16];
  auto old_output = [&](uint32_t declared) -> wy_style* {
    std::memset(out_storage, 0xCD, sizeof(out_storage));
    std::memcpy(out_storage, &declared, sizeof(declared));
    return reinterpret_cast<wy_style*>(out_storage);
  };
  wy_style* old_out = old_output(268u);
  WY_TEST_CHECK_EQ(wy_component_get_state_style(ctx, button, WY_STYLE_STATE_HOVER, old_out), WY_OK);
  WY_TEST_CHECK_EQ(old_out->struct_size, 268u);
  WY_TEST_CHECK_EQ(old_out->background.r, 50);
  for (size_t index = 268; index < sizeof(out_storage); ++index) {
    WY_TEST_CHECK_EQ(out_storage[index], static_cast<unsigned char>(0xCD));
  }
  old_out = old_output(268u);
  WY_TEST_CHECK_EQ(wy_component_get_style(ctx, button, old_out), WY_OK);
  WY_TEST_CHECK_EQ(old_out->struct_size, 268u);
  WY_TEST_CHECK(std::fabs(old_out->width.value - 100.0f) < 0.01f);
  for (size_t index = 268; index < sizeof(out_storage); ++index) {
    WY_TEST_CHECK_EQ(out_storage[index], static_cast<unsigned char>(0xCD));
  }
  wy_style full_state = {};
  wy_style_init(&full_state, sizeof(full_state));
  WY_TEST_CHECK_EQ(wy_component_get_state_style(ctx, button, WY_STYLE_STATE_HOVER, &full_state),
                   WY_OK);
  WY_TEST_CHECK_EQ(full_state.struct_size, sizeof(wy_style));
  WY_TEST_CHECK_EQ(full_state.background.r, 50);
  WY_TEST_CHECK_EQ(full_state.border_colors[0].a, 0);
  old_out = old_output(267u);
  WY_TEST_CHECK_EQ(wy_component_get_style(ctx, button, old_out), WY_ERR_ABI_STRUCT_TOO_SMALL);
  std::memset(storage, 0, sizeof(storage));
  const uint32_t invalid_size = 267u;
  std::memcpy(storage, &invalid_size, sizeof(invalid_size));
  wy_style* too_small = reinterpret_cast<wy_style*>(storage);
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, button, too_small), WY_ERR_INVALID_ARGUMENT);

  /* Old-size components remain usable for rendering with border_color fallback. */
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, button, base_legacy), WY_OK);
  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    WY_TEST_CHECK(pixels != nullptr && width > 60 && height > 12);
    if (pixels != nullptr && width > 60 && height > 12) {
      const uint8_t* border = pixels + static_cast<size_t>(11) * stride + 60 * 4;
      WY_TEST_CHECK(border[0] >= 7 && border[0] <= 9 && border[1] >= 8 && border[1] <= 10 &&
                    border[2] >= 9 && border[2] <= 11);
      const uint8_t* fill = pixels + static_cast<size_t>(20) * stride + 60 * 4;
      WY_TEST_CHECK(std::abs(static_cast<int>(fill[0]) - 5) <= 1 &&
                    std::abs(static_cast<int>(fill[1]) - 6) <= 1 &&
                    std::abs(static_cast<int>(fill[2]) - 7) <= 1);
    }
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
}

void TestPointerFocusStateStyles() {
  wy_context* ctx = MakeContext(360, 240);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style base = {};
  wy_style_init(&base, sizeof(base));
  base.position = WY_POSITION_ABSOLUTE;
  base.left.kind = WY_LENGTH_PX;
  base.left.value = 20.0f;
  base.top.kind = WY_LENGTH_PX;
  base.top.value = 20.0f;
  base.width.kind = WY_LENGTH_PX;
  base.width.value = 120.0f;
  base.height.kind = WY_LENGTH_PX;
  base.height.value = 40.0f;
  base.background = wy_color{1, 1, 1, 255};
  base.border_color = wy_color{2, 2, 2, 255};
  base.border_width[0] = base.border_width[1] = base.border_width[2] = base.border_width[3] = 1.0f;
  const wy_component button = CreateType(ctx, WY_TYPE_BUTTON, root, &base);
  WY_TEST_CHECK(button != 0);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_FOCUSABLE, 1), WY_OK);

  auto set_state = [&](uint32_t state, uint8_t red) {
    wy_style style = base;
    style.background = wy_color{red, red, red, 255};
    WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, button, state, &style), WY_OK);
  };
  set_state(WY_STYLE_STATE_HOVER, 10);
  set_state(WY_STYLE_STATE_PRESSED, 40);
  set_state(WY_STYLE_STATE_FOCUS, 70);
  set_state(WY_STYLE_STATE_DISABLED, 100);

  EventCounter activated;
  wy_subscription activation_sub = 0;
  WY_TEST_CHECK_EQ(wy_button_on_activated(ctx, button, CountEvent, &activated, &activation_sub),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect rect = wy_node_get_layout(ctx, button);
  const float bx = rect.x + rect.w * 0.5f;
  const float by = rect.y + rect.h * 0.5f;
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, button).background.r, 1);

  /* Pointer hover/press use their own state styles even while the click
   * focuses the button. */
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, bx, by, 0), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, button).background.r, 10);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, bx, by, 1), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, button).background.r, 40);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, bx, by, 1), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, button).background.r, 10);
  WY_TEST_CHECK_EQ(activated.total, 1);
  WY_TEST_CHECK_EQ(activated.last_i64, static_cast<int64_t>(WY_ACTIVATION_POINTER));

  /* Repeated clicks keep producing pressed feedback and activation. */
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, bx, by, 1), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, button).background.r, 40);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, bx, by, 1), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, button).background.r, 10);
  WY_TEST_CHECK_EQ(activated.total, 2);

  /* Pointer focus keeps the logical focus but must not leave a persistent
   * focus ring after the pointer leaves. */
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 340.0f, 220.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, button).background.r, 1);
  wy_value focused = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, button, WY_PROP_FOCUSED, &focused), WY_OK);
  WY_TEST_CHECK_EQ(focused.u64, 1u);

  /* Keyboard/programmatic focus shows the focus style, including when the
   * button was already pointer-focused. */
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, button).background.r, 70);

  /* Clicking a keyboard-focused button switches back to pointer feedback and
   * hides the ring on leave. */
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, bx, by, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, bx, by, 1), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, button).background.r, 40);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, bx, by, 1), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, button).background.r, 10);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 340.0f, 220.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, button).background.r, 1);

  /* Disabled overrides focus/hover/pressed; re-enabling restores focus. */
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_ENABLED, 0), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, button).background.r, 100);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_ENABLED, 1), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, button).background.r, 70);

  /* Keyboard Tab applies focus styling to the new target and clears the old
   * target's focus style. */
  wy_style second_base = base;
  second_base.left.value = 170.0f;
  second_base.background = wy_color{1, 1, 1, 255};
  const wy_component second = CreateType(ctx, WY_TYPE_BUTTON, root, &second_base);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, second, WY_PROP_FOCUSABLE, 1), WY_OK);
  wy_style second_focus = second_base;
  second_focus.background = wy_color{130, 130, 130, 255};
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, second, WY_STYLE_STATE_FOCUS, &second_focus),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_TAB, 0), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, second).background.r, 130);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, button).background.r, 1);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_TAB, 0), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, button).background.r, 70);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, second).background.r, 1);

  /* Blur clears the focus state through the same focus path. */
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_BLUR, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, button).background.r, 1);
  wy_value button_focused = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, button, WY_PROP_FOCUSED, &button_focused), WY_OK);
  WY_TEST_CHECK_EQ(button_focused.u64, 0u);

  /* A missing focus/active slot falls back to normal, not to an unrelated
   * disabled or hover state style. */
  wy_style limited_base = base;
  limited_base.left.value = 170.0f;
  limited_base.top.value = 80.0f;
  limited_base.background = wy_color{3, 3, 3, 255};
  const wy_component limited = CreateType(ctx, WY_TYPE_BUTTON, root, &limited_base);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, limited, WY_PROP_FOCUSABLE, 1), WY_OK);
  wy_style limited_disabled = limited_base;
  limited_disabled.background = wy_color{90, 90, 90, 255};
  WY_TEST_CHECK_EQ(
      wy_component_set_state_style(ctx, limited, WY_STYLE_STATE_DISABLED, &limited_disabled),
      WY_OK);
  wy_style limited_hover = limited_base;
  limited_hover.background = wy_color{20, 20, 20, 255};
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, limited, WY_STYLE_STATE_HOVER, &limited_hover),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, limited, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, limited).background.r, 3);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 200.0f, 100.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(ComputedStyle(ctx, limited).background.r, 20);

  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, activation_sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestFocusVisibleStateFlag() {
  wy_context* ctx = MakeContext(360, 240);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style button_style = {};
  wy_style_init(&button_style, sizeof(button_style));
  button_style.position = WY_POSITION_ABSOLUTE;
  button_style.left.kind = WY_LENGTH_PX;
  button_style.left.value = 20.0f;
  button_style.top.kind = WY_LENGTH_PX;
  button_style.top.value = 20.0f;
  button_style.width.kind = WY_LENGTH_PX;
  button_style.width.value = 120.0f;
  button_style.height.kind = WY_LENGTH_PX;
  button_style.height.value = 40.0f;
  const wy_component button = CreateType(ctx, WY_TYPE_BUTTON, root, &button_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_FOCUSABLE, 1), WY_OK);
  wy_style input_style = button_style;
  input_style.top.value = 80.0f;
  input_style.width.value = 200.0f;
  const wy_component input = CreateType(ctx, WY_TYPE_INPUT, root, &input_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_FOCUSABLE, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  auto state_of = [&](wy_component component) {
    wy_component_info info = {};
    info.struct_size = sizeof(info);
    WY_TEST_CHECK_EQ(wy_component_get_info(ctx, component, &info), WY_OK);
    uint32_t queried = 0;
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, component, WY_QUERY_STATE, nullptr, 0,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           *static_cast<uint32_t*>(user) = static_cast<uint32_t>(item->value.u64);
                           return WY_QUERY_STOP;
                         },
                         &queried),
                     WY_OK);
    WY_TEST_CHECK_EQ(info.state, queried);
    return info.state;
  };
  auto style_state_of = [&](wy_component component) {
    int64_t queried = 0;
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, component, WY_QUERY_STYLE_STATE, nullptr, 0,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           *static_cast<int64_t*>(user) = item->value.i64;
                           return WY_QUERY_STOP;
                         },
                         &queried),
                     WY_OK);
    return queried;
  };

  WY_TEST_CHECK((state_of(button) & WY_COMPONENT_STATE_FOCUSED) == 0);
  WY_TEST_CHECK_EQ(style_state_of(button), static_cast<int64_t>(WY_STYLE_STATE_NORMAL));
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 80.0f, 40.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 80.0f, 40.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 80.0f, 40.0f, 1), WY_OK);
  uint32_t state = state_of(button);
  WY_TEST_CHECK((state & WY_COMPONENT_STATE_FOCUSED) != 0);
  WY_TEST_CHECK((state & WY_COMPONENT_STATE_FOCUS_VISIBLE) == 0);
  WY_TEST_CHECK_EQ(style_state_of(button), static_cast<int64_t>(WY_STYLE_STATE_HOVER));

  /* Programmatic focus on an already pointer-focused button makes focus
   * visible without changing the logical focus flag. */
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  state = state_of(button);
  WY_TEST_CHECK((state & WY_COMPONENT_STATE_FOCUSED) != 0);
  WY_TEST_CHECK((state & WY_COMPONENT_STATE_FOCUS_VISIBLE) != 0);
  WY_TEST_CHECK_EQ(style_state_of(button), static_cast<int64_t>(WY_STYLE_STATE_FOCUS));

  /* A pointer press switches back to pointer modality and hides the ring. */
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 80.0f, 40.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 80.0f, 40.0f, 1), WY_OK);
  state = state_of(button);
  WY_TEST_CHECK((state & WY_COMPONENT_STATE_FOCUSED) != 0);
  WY_TEST_CHECK((state & WY_COMPONENT_STATE_FOCUS_VISIBLE) == 0);
  WY_TEST_CHECK_EQ(style_state_of(button), static_cast<int64_t>(WY_STYLE_STATE_PRESSED));
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 80.0f, 40.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(style_state_of(button), static_cast<int64_t>(WY_STYLE_STATE_HOVER));

  /* Text inputs keep their focus treatment visible for pointer focus too. */
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 100.0f, 100.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 100.0f, 100.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 100.0f, 100.0f, 1), WY_OK);
  state = state_of(input);
  WY_TEST_CHECK((state & WY_COMPONENT_STATE_FOCUSED) != 0);
  WY_TEST_CHECK((state & WY_COMPONENT_STATE_FOCUS_VISIBLE) != 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_BLUR, nullptr, 0, nullptr), WY_OK);
  state = state_of(input);
  WY_TEST_CHECK((state & WY_COMPONENT_STATE_FOCUSED) == 0);
  WY_TEST_CHECK((state & WY_COMPONENT_STATE_FOCUS_VISIBLE) == 0);
  wy_context_destroy(ctx);
}

void TestFocusChangedCarriesFocusVisibleFlag() {
  wy_context* ctx = MakeContext(260, 140);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style button_style = {};
  wy_style_init(&button_style, sizeof(button_style));
  button_style.position = WY_POSITION_ABSOLUTE;
  button_style.left.kind = WY_LENGTH_PX;
  button_style.left.value = 10.0f;
  button_style.top.kind = WY_LENGTH_PX;
  button_style.top.value = 10.0f;
  button_style.width.kind = WY_LENGTH_PX;
  button_style.width.value = 80.0f;
  button_style.height.kind = WY_LENGTH_PX;
  button_style.height.value = 30.0f;
  const wy_component first = CreateType(ctx, WY_TYPE_BUTTON, root, &button_style);
  wy_style second_style = button_style;
  second_style.left.value = 120.0f;
  const wy_component second = CreateType(ctx, WY_TYPE_BUTTON, root, &second_style);
  WY_TEST_CHECK(first != 0 && second != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  EventCounter first_focus;
  EventCounter second_focus;
  wy_subscription first_sub = 0;
  wy_subscription second_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_focus(ctx, first, CountEvent, &first_focus, &first_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_on_focus(ctx, second, CountEvent, &second_focus, &second_sub),
                   WY_OK);
  const uint32_t focus_visible_flag = WY_COMPONENT_EVENT_FLAG_FOCUS_VISIBLE;

  /* Programmatic focus reports focus-visible and keeps the boolean payload. */
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, first, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(first_focus.total, 1);
  WY_TEST_CHECK_EQ(first_focus.last_event, static_cast<uint32_t>(WY_EVENT_FOCUS_CHANGED));
  WY_TEST_CHECK_EQ(first_focus.last_u64, 1u);
  WY_TEST_CHECK((first_focus.last_flags & focus_visible_flag) != 0);

  /* Pointer focus on a non-text control reports no focus-visible flag. */
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 160.0f, 25.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 160.0f, 25.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 160.0f, 25.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(first_focus.total, 2);
  WY_TEST_CHECK_EQ(first_focus.last_u64, 0u);
  WY_TEST_CHECK((first_focus.last_flags & focus_visible_flag) == 0);
  WY_TEST_CHECK_EQ(second_focus.total, 1);
  WY_TEST_CHECK_EQ(second_focus.last_u64, 1u);
  WY_TEST_CHECK((second_focus.last_flags & focus_visible_flag) == 0);

  /* Programmatic focus on the already pointer-focused node reports the
   * modality change with both the true payload and the focus-visible flag. */
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, second, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(second_focus.total, 2);
  WY_TEST_CHECK_EQ(second_focus.last_u64, 1u);
  WY_TEST_CHECK((second_focus.last_flags & focus_visible_flag) != 0);

  /* Keyboard Tab traversal moves focus with focus-visible set. */
  const int before_tab = first_focus.total;
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_TAB, 0), WY_OK);
  WY_TEST_CHECK_EQ(second_focus.total, 3);
  WY_TEST_CHECK_EQ(second_focus.last_u64, 0u);
  WY_TEST_CHECK((second_focus.last_flags & focus_visible_flag) == 0);
  WY_TEST_CHECK(first_focus.total > before_tab);
  WY_TEST_CHECK_EQ(first_focus.last_u64, 1u);
  WY_TEST_CHECK((first_focus.last_flags & focus_visible_flag) != 0);

  /* Explicit blur preserves the false boolean payload with no visible flag. */
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, first, WY_ACTION_BLUR, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(first_focus.total, before_tab + 2);
  WY_TEST_CHECK_EQ(first_focus.last_u64, 0u);
  WY_TEST_CHECK((first_focus.last_flags & focus_visible_flag) == 0);

  /* Text inputs always report focus-visible, including pointer focus. */
  wy_style input_style = button_style;
  input_style.left.value = 10.0f;
  input_style.top.value = 70.0f;
  input_style.width.value = 160.0f;
  const wy_component input = CreateType(ctx, WY_TYPE_INPUT, root, &input_style);
  EventCounter input_focus;
  wy_subscription input_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_focus(ctx, input, CountEvent, &input_focus, &input_sub), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 80.0f, 85.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 80.0f, 85.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 80.0f, 85.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(input_focus.total, 1);
  WY_TEST_CHECK_EQ(input_focus.last_u64, 1u);
  WY_TEST_CHECK((input_focus.last_flags & focus_visible_flag) != 0);

  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, first_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, second_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, input_sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestRegistryMetadata() {
  uint32_t count = 0;
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_STYLE_PROPERTY, 2, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 10u);
  wy_metadata meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_STYLE_PROPERTY, 2, 1, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.owner, 2u);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_TYPE_SPECIFIC) != 0);
  meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_STYLE_STATE, 12, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 7u);
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_STYLE_STATE, 12, 2, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.owner, 12u);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_TYPE_SPECIFIC) != 0);
  meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_TYPE, 0, 1, &meta), WY_OK);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_IMPLEMENTED) != 0);
  meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_TYPE, 0, 26, &meta), WY_OK);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_IMPLEMENTED) != 0);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_RESERVED) == 0);
  WY_TEST_CHECK(meta.name.len == 6 && std::memcmp(meta.name.data, "View3D", 6) == 0);
  meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_TYPE, 0, 27, &meta), WY_OK);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_IMPLEMENTED) != 0);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_RESERVED) == 0);
  WY_TEST_CHECK(meta.name.len == 4 && std::memcmp(meta.name.data, "Term", 4) == 0);
}

}  // namespace

int main() {
  TestAllTypesCreate();
  TestCompositionAndSlots();
  TestContainerExplicitDisplay();
  TestButtonExplicitGap();
  TestForms();
  TestCheckboxIndeterminateEventsAndA11y();
  TestProgressBarIndeterminateEvents();
  TestScrollAndList();
  TestListProvider();
  TestListKeyboardSelection();
  TestListRowStateStyles();
  TestListHostStateStylesCompatibility();
  TestListKeyboardSelectionSkipsDisabledRows();
  TestLayoutChangedEvents();
  TestReentrantLayoutChangedDispatch();
  TestTooltipWrappingAndClamping();
  TestPopupGenericOverlayHost();
  TestPopupOverlayMechanismAbi();
  TestSharedOverlayContractAbi();
  TestTriggerAttachment();
  TestCompositeFocusAndSelection();
  TestCompositeReviewRegressions();
  TestChoiceIndicatorTheming();
  TestScrollbarStylingProperties();
  TestFeedbackAndUtility();
  TestDividerExplicitSizing();
  TestIconButtonNativeIcon();
  TestOverlaysAndFocus();
  TestAnimation();
  TestTypedComponentEvents();
  TestStyleStateTransitions();
  TestStateStyleOpacityPresence();
  TestLegacyStyleCompatibility();
  TestPointerFocusStateStyles();
  TestFocusVisibleStateFlag();
  TestFocusChangedCarriesFocusVisibleFlag();
  TestRegistryMetadata();
  if (wenyi_test::Failures() != 0) {
    std::fprintf(stderr, "cabi family failures: %d\n", wenyi_test::Failures());
    return 1;
  }
  std::printf("cabi family ok\n");
  return 0;
}
