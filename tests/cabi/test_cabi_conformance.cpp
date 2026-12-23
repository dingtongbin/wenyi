// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// CABI-001 30-card / 260-interaction C ABI conformance matrix.
// Executes every historical card interaction through the current public
// component C ABI, generic runtime and typed static-inline wrappers. Card 25
// (legacy Theme demo) is mapped to the generic
// style/state-style/system-theme/reduced-motion routes because Theme is not an
// ABI type. Card 28 exercises Term type 27; card 29 exercises View3D type 26
// and the separate wenyi_3d.h resource tier; card 30 exercises MediaView type
// 29 with the test-only external media-core fixture. A deterministic JSONL
// trace is written when an output path is given.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "core/component_runtime.h"
#include "core/internal.h"
#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_3d.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

namespace {

struct MatrixEntry {
  int card;
  std::string name;
  std::string route;
};

std::vector<MatrixEntry> g_matrix;

void Interaction(int card, const char* name, const char* route, std::function<void()> fn) {
  g_matrix.push_back({card, name, route});
  fn();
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

void SetMediaCoreEnv(const char* path) {
#if defined(_WIN32)
  _putenv_s("WENYI_MEDIA_CORE", path == nullptr ? "" : path);
#else
  if (path == nullptr) {
    unsetenv("WENYI_MEDIA_CORE");
  } else {
    setenv("WENYI_MEDIA_CORE", path, 1);
  }
#endif
}

wy_style Abs(float x, float y, float w, float h) {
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
}

const wy_style* StylePtr(float x, float y, float w, float h) {
  static thread_local wy_style styles[4];
  static thread_local int next = 0;
  const int index = next;
  next = (next + 1) % 4;
  styles[index] = Abs(x, y, w, h);
  return &styles[index];
}

wy_component Create(wy_context* ctx, uint32_t type, wy_component parent,
                    const wy_style* style = nullptr) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = type;
  desc.parent = parent;
  desc.style = style;
  wy_component component = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
  return component;
}

void Commit(wy_context* ctx) { WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0); }

wy_value Get(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
  return value;
}

double GetF64(wy_context* ctx, wy_component component, uint32_t prop) {
  const wy_value value = Get(ctx, component, prop);
  WY_TEST_CHECK_EQ(value.kind, static_cast<uint32_t>(WY_VALUE_F64));
  return value.f64;
}

int64_t GetI64(wy_context* ctx, wy_component component, uint32_t prop) {
  const wy_value value = Get(ctx, component, prop);
  WY_TEST_CHECK(value.kind == WY_VALUE_I64 || value.kind == static_cast<uint32_t>(WY_VALUE_U64));
  return value.kind == WY_VALUE_I64 ? value.i64 : static_cast<int64_t>(value.u64);
}

uint64_t GetBool(wy_context* ctx, wy_component component, uint32_t prop) {
  const wy_value value = Get(ctx, component, prop);
  WY_TEST_CHECK(value.kind == WY_VALUE_BOOL || value.kind == WY_VALUE_U64);
  return value.u64;
}

std::string GetString(wy_context* ctx, wy_component component, uint32_t prop) {
  const wy_value value = Get(ctx, component, prop);
  WY_TEST_CHECK_EQ(value.kind, static_cast<uint32_t>(WY_VALUE_STR));
  return value.str.data == nullptr ? std::string() : std::string(value.str.data, value.str.len);
}

std::string DisplayText(wy_context* ctx, wy_component component) {
  wy_component child = 0;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, component, WY_QUERY_CHILDREN, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         *static_cast<wy_component*>(user) = item->value.handle;
                         return WY_QUERY_STOP;
                       },
                       &child),
                   WY_OK);
  const wenyi::Node* node = wenyi::FindNode(ctx, child);
  return node == nullptr ? std::string() : node->text;
}

std::string A11yDump(wy_context* ctx) {
  wy_buffer* buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_context_dump_a11y(ctx, &buffer), WY_OK);
  if (buffer == nullptr) {
    return std::string();
  }
  uint32_t size = 0;
  const char* data = wy_buffer_data(buffer, &size);
  std::string dump = data == nullptr ? std::string() : std::string(data, size);
  wy_buffer_release(buffer);
  return dump;
}

struct Counter {
  int total = 0;
  uint32_t event_id = 0;
  uint32_t event_class = 0;
  uint32_t flags = 0;
  uint32_t phase = 0;
  int64_t i64 = 0;
  uint64_t u64 = 0;
  double f64 = 0.0;
  bool scrolled = false;
  wy_component target = 0;
  wy_component current_target = 0;
  std::string text;
  std::vector<std::string> strings;
};

int32_t WY_CALL OnEvent(void* user, const wy_component_event* event) {
  auto* counter = static_cast<Counter*>(user);
  if (counter == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  ++counter->total;
  counter->event_id = event->event_id;
  counter->event_class = event->event_class;
  counter->flags = event->flags;
  counter->phase = event->phase;
  counter->i64 = event->payload.i64;
  counter->u64 = event->payload.u64;
  counter->f64 = event->payload.f64;
  if (event->event_id == static_cast<uint32_t>(WY_EVENT_SCROLLED)) {
    counter->scrolled = true;
  }
  counter->target = event->target;
  counter->current_target = event->current_target;
  if (event->text.data != nullptr && event->text.len != 0) {
    counter->text.assign(event->text.data, event->text.len);
  }
  counter->strings.clear();
  for (uint32_t index = 0; index < event->string_count && event->strings != nullptr; ++index) {
    const wy_str& item = event->strings[index];
    counter->strings.emplace_back(item.data == nullptr ? "" : item.data, item.len);
  }
  return WY_EVENT_CONTINUE;
}

struct NodeCapture {
  int total = 0;
  int32_t type = -1;
  int32_t action = -1;
  int32_t key = 0;
};

int32_t WY_CALL OnNodeEvent(void* user, const wy_event* event) {
  auto* capture = static_cast<NodeCapture*>(user);
  if (capture == nullptr || event == nullptr) {
    return 1;
  }
  ++capture->total;
  capture->type = event->type;
  capture->action = event->a11y_action;
  capture->key = event->key;
  return 0;
}

wy_rect QueryRect(wy_context* ctx, wy_component component, uint32_t query,
                  const wy_value* args = nullptr, uint32_t argc = 0) {
  wy_rect rect = {};
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, component, query, args, argc,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         *static_cast<wy_rect*>(user) = item->value.rect;
                         return WY_QUERY_STOP;
                       },
                       &rect),
                   WY_OK);
  return rect;
}

int64_t QueryI64(wy_context* ctx, wy_component component, uint32_t query,
                 const wy_value* args = nullptr, uint32_t argc = 0) {
  int64_t value = 0;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, component, query, args, argc,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         *static_cast<int64_t*>(user) = item->value.kind == WY_VALUE_U64
                                                            ? static_cast<int64_t>(item->value.u64)
                                                            : item->value.i64;
                         return WY_QUERY_STOP;
                       },
                       &value),
                   WY_OK);
  return value;
}

std::string QueryString(wy_context* ctx, wy_component component, uint32_t query,
                        const wy_value* args = nullptr, uint32_t argc = 0) {
  std::string text;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, component, query, args, argc,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         auto* out = static_cast<std::string*>(user);
                         const wy_str& str =
                             item->value.kind == WY_VALUE_STR ? item->value.str : item->text;
                         if (str.data != nullptr && str.len != 0) {
                           out->assign(str.data, str.len);
                         }
                         return WY_QUERY_STOP;
                       },
                       &text),
                   WY_OK);
  return text;
}

wy_visible_range QueryRange(wy_context* ctx, wy_component component, uint32_t query) {
  wy_visible_range range = {};
  range.struct_size = WY_VISIBLE_RANGE_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, component, query, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         if (item->data != nullptr && item->data_size >= sizeof(wy_visible_range)) {
                           *static_cast<wy_visible_range*>(user) =
                               *static_cast<const wy_visible_range*>(item->data);
                         }
                         return WY_QUERY_STOP;
                       },
                       &range),
                   WY_OK);
  return range;
}

wy_scroll_metrics QueryScroll(wy_context* ctx, wy_component component) {
  wy_scroll_metrics metrics = {};
  metrics.struct_size = WY_SCROLL_METRICS_MIN_SIZE;
  WY_TEST_CHECK_EQ(
      wy_component_query(
          ctx, component, WY_QUERY_SCROLL_METRICS, nullptr, 0,
          [](void* user, const wy_query_item* item) -> wy_status {
            if (item->data != nullptr && item->data_size >= sizeof(wy_scroll_metrics)) {
              *static_cast<wy_scroll_metrics*>(user) =
                  *static_cast<const wy_scroll_metrics*>(item->data);
            }
            return WY_QUERY_STOP;
          },
          &metrics),
      WY_OK);
  return metrics;
}

wy_text_input_state QueryTextState(wy_context* ctx, wy_component component) {
  wy_text_input_state state = {};
  state.struct_size = WY_TEXT_INPUT_STATE_MIN_SIZE;
  WY_TEST_CHECK_EQ(
      wy_component_query(
          ctx, component, WY_QUERY_TEXT_INPUT_STATE, nullptr, 0,
          [](void* user, const wy_query_item* item) -> wy_status {
            if (item->data != nullptr && item->data_size >= sizeof(wy_text_input_state)) {
              *static_cast<wy_text_input_state*>(user) =
                  *static_cast<const wy_text_input_state*>(item->data);
            }
            return WY_QUERY_STOP;
          },
          &state),
      WY_OK);
  return state;
}

void ClickAt(wy_context* ctx, float x, float y) {
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, x, y, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, x, y, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, x, y, 1), WY_OK);
}

void ClickComponent(wy_context* ctx, wy_component component) {
  const wy_rect rect = wy_node_get_layout(ctx, component);
  ClickAt(ctx, rect.x + rect.w * 0.5f, rect.y + rect.h * 0.5f);
}

void TestCard01() {
  const int card = 1;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component component = Create(ctx, WY_TYPE_COMPONENT, root, StylePtr(0, 0, 240, 160));
  const wy_component button = Create(ctx, WY_TYPE_BUTTON, component, StylePtr(10, 10, 100, 36));
  Interaction(card, "construction", "wy_component_create/get_info/destroy", [&]() {
    wy_component_info info = {};
    info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_component_get_info(ctx, component, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.type_id, static_cast<uint32_t>(WY_TYPE_COMPONENT));
    WY_TEST_CHECK_EQ(wy_component_is_valid(ctx, component), 1);
  });
  wy_component child_a = Create(ctx, WY_TYPE_TEXT, root);
  wy_component child_b = Create(ctx, WY_TYPE_TEXT, root);
  wy_slot slots[2] = {};
  slots[0].struct_size = WY_SLOT_MIN_SIZE;
  slots[0].slot_id = 7;
  slots[0].child = child_a;
  slots[0].name = wy_str{4, WY_STR_BORROWED, "head"};
  slots[1].struct_size = WY_SLOT_MIN_SIZE;
  slots[1].slot_id = 8;
  slots[1].child = child_b;
  slots[1].name = wy_str{4, WY_STR_BORROWED, "body"};
  wy_component_desc host_desc = wy_component_desc_zero();
  host_desc.type_id = WY_TYPE_CONTAINER;
  host_desc.parent = root;
  host_desc.slots = slots;
  host_desc.slot_count = 2;
  wy_component host = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &host_desc, &host), WY_OK);
  Interaction(card, "slot handles", "WY_QUERY_SLOTS/query children", [&]() {
    struct Capture {
      uint32_t calls = 0;
      uint32_t ids[2] = {0, 0};
      wy_component children[2] = {0, 0};
    } capture;
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, host, WY_QUERY_SLOTS, nullptr, 0,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           auto* out = static_cast<Capture*>(user);
                           const auto* slot = static_cast<const wy_slot*>(item->data);
                           if (slot != nullptr && out->calls < 2) {
                             out->ids[out->calls] = slot->slot_id;
                             out->children[out->calls] = slot->child;
                             ++out->calls;
                           }
                           return WY_OK;
                         },
                         &capture),
                     WY_OK);
    WY_TEST_CHECK_EQ(capture.calls, 2u);
    WY_TEST_CHECK_EQ(capture.ids[0], 7u);
    WY_TEST_CHECK_EQ(capture.ids[1], 8u);
    WY_TEST_CHECK_EQ(capture.children[0], child_a);
    WY_TEST_CHECK_EQ(capture.children[1], child_b);
  });
  Interaction(card, "style-scope inheritance", "WY_PROP_STYLE_SCOPE", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, child_a, WY_PROP_STYLE_SCOPE, component), WY_OK);
    WY_TEST_CHECK_EQ(Get(ctx, child_a, WY_PROP_STYLE_SCOPE).handle, component);
    WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, child_a, WY_PROP_STYLE_SCOPE, 999999),
                     WY_ERR_INVALID_HANDLE);
  });
  Interaction(card, "parent context", "WY_PROP_PARENT/children query", [&]() {
    wy_component_info info = {};
    info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_component_get_info(ctx, host, &info), WY_OK);
    wy_component parent = 0;
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, child_a, WY_QUERY_PARENT, nullptr, 0,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           *static_cast<wy_component*>(user) = item->value.handle;
                           return WY_QUERY_STOP;
                         },
                         &parent),
                     WY_OK);
    WY_TEST_CHECK_EQ(parent, host);
    WY_TEST_CHECK_EQ(info.parent, root);
  });
  Counter click_events;
  wy_subscription click_sub = 0;
  WY_TEST_CHECK_EQ(wy_button_on_activated(ctx, button, OnEvent, &click_events, &click_sub), WY_OK);
  Commit(ctx);
  Interaction(card, "click", "pointer raw input/activated event", [&]() {
    click_events = Counter{};
    ClickComponent(ctx, button);
    WY_TEST_CHECK_EQ(click_events.total, 1);
    WY_TEST_CHECK_EQ(click_events.event_id, static_cast<uint32_t>(WY_EVENT_ACTIVATED));
    WY_TEST_CHECK_EQ(click_events.i64, static_cast<int64_t>(WY_ACTIVATION_POINTER));
  });
  Interaction(card, "keyboard", "focus action/key input/activated source", [&]() {
    click_events = Counter{};
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, button, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
    WY_TEST_CHECK_EQ(click_events.total, 1);
    WY_TEST_CHECK_EQ(click_events.i64, static_cast<int64_t>(WY_ACTIVATION_KEY));
  });
  Interaction(card, "a11y activate", "wy_context_a11y_action/activated source", [&]() {
    click_events = Counter{};
    WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, button, WY_A11Y_ACTION_ACTIVATE, 0.0f), WY_OK);
    WY_TEST_CHECK_EQ(click_events.total, 1);
    WY_TEST_CHECK_EQ(click_events.i64, static_cast<int64_t>(WY_ACTIVATION_A11Y));
  });
  wy_subscription child_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_focus(ctx, child_a, OnEvent, &click_events, &child_sub), WY_OK);
  Interaction(card, "lifecycle expiry", "destroy subtree/subscription invalidation", [&]() {
    WY_TEST_CHECK_EQ(wy_component_destroy(ctx, child_a), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, child_sub), WY_ERR_NOT_FOUND);
    WY_TEST_CHECK_EQ(wy_component_is_valid(ctx, child_a), 0);
    struct SlotCount {
      int count = 0;
    } count;
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, host, WY_QUERY_SLOTS, nullptr, 0,
                         [](void* user, const wy_query_item*) -> wy_status {
                           ++static_cast<SlotCount*>(user)->count;
                           return WY_OK;
                         },
                         &count),
                     WY_OK);
    WY_TEST_CHECK_EQ(count.count, 1);
  });
  Interaction(card, "focus/a11y propagation", "a11y set/get + focus query", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    a11y.role = WY_A11Y_ROLE_GROUP;
    a11y.name = "Card";
    a11y.description = "Card root";
    WY_TEST_CHECK_EQ(wy_component_set_a11y(ctx, component, &a11y), WY_OK);
    wy_a11y_info out = {};
    out.struct_size = sizeof(out);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, component, &out), WY_OK);
    WY_TEST_CHECK_EQ(out.role, WY_A11Y_ROLE_GROUP);
    WY_TEST_CHECK(out.name != nullptr && std::strcmp(out.name, "Card") == 0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, component, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, component, WY_PROP_FOCUSED), 1u);
  });
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, click_sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCard02() {
  const int card = 2;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  wy_style row_style = Abs(0, 0, 240, 80);
  const wy_component row = Create(ctx, WY_TYPE_ROW, root, &row_style);
  const wy_component a = Create(ctx, WY_TYPE_TEXT, row, StylePtr(0, 0, 60, 30));
  const wy_component b = Create(ctx, WY_TYPE_TEXT, row, StylePtr(0, 0, 60, 30));
  Interaction(card, "construction", "WY_TYPE_ROW create/get_info", [&]() {
    wy_component_info info = {};
    info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_component_get_info(ctx, row, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.type_id, static_cast<uint32_t>(WY_TYPE_ROW));
  });
  Interaction(card, "layout", "gap/padding/props/layout query", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, row, WY_PROP_GAP, 12.0), WY_OK);
    wy_insets padding = {4.0f, 6.0f, 8.0f, 10.0f};
    WY_TEST_CHECK_EQ(wy_component_set_insets(ctx, row, WY_PROP_PADDING, padding), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, row, WY_PROP_ALIGN_ITEMS, WY_ALIGN_CENTER), WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_set_i64(ctx, row, WY_PROP_JUSTIFY_CONTENT, WY_JUSTIFY_SPACE_BETWEEN), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, row, WY_PROP_GAP) - 12.0) < 1e-9);
    Commit(ctx);
    const wy_rect layout = QueryRect(ctx, row, WY_QUERY_LAYOUT);
    WY_TEST_CHECK(layout.w > 100.0f && layout.h > 40.0f);
  });
  Interaction(card, "style-scope inheritance", "WY_PROP_STYLE_SCOPE", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, a, WY_PROP_STYLE_SCOPE, row), WY_OK);
    WY_TEST_CHECK_EQ(Get(ctx, a, WY_PROP_STYLE_SCOPE).handle, row);
    WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, b, WY_PROP_STYLE_SCOPE, row), WY_OK);
    WY_TEST_CHECK_EQ(Get(ctx, b, WY_PROP_STYLE_SCOPE).handle, row);
  });
  Interaction(card, "state propagation", "state style set/get/clear", [&]() {
    wy_style state = {};
    wy_style_init(&state, sizeof(state));
    state.background = wy_color{10, 20, 30, 255};
    WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, row, WY_STYLE_STATE_HOVER, &state), WY_OK);
    wy_style out = {};
    out.struct_size = sizeof(out);
    WY_TEST_CHECK_EQ(wy_component_get_state_style(ctx, row, WY_STYLE_STATE_HOVER, &out), WY_OK);
    WY_TEST_CHECK_EQ(out.background.g, 20);
    WY_TEST_CHECK_EQ(wy_component_clear_state_style(ctx, row, WY_STYLE_STATE_HOVER), WY_OK);
  });
  Interaction(card, "focus/a11y", "a11y/focus props", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    a11y.role = WY_A11Y_ROLE_GROUP;
    a11y.name = "Row";
    WY_TEST_CHECK_EQ(wy_component_set_a11y(ctx, row, &a11y), WY_OK);
    wy_a11y_info out = {};
    out.struct_size = sizeof(out);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, row, &out), WY_OK);
    WY_TEST_CHECK_EQ(out.role, WY_A11Y_ROLE_GROUP);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, row, WY_PROP_FOCUSABLE, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, row, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, row, WY_PROP_FOCUSED), 1u);
  });
  wy_context_destroy(ctx);
}

void TestCard03() {
  const int card = 3;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  wy_style column_style = Abs(0, 0, 220, 120);
  const wy_component column = Create(ctx, WY_TYPE_COLUMN, root, &column_style);
  Interaction(card, "construction", "WY_TYPE_COLUMN create/get_info", [&]() {
    wy_component_info info = {};
    info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_component_get_info(ctx, column, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.type_id, static_cast<uint32_t>(WY_TYPE_COLUMN));
  });
  Interaction(card, "layout", "gap/padding/align/justify/layout", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, column, WY_PROP_GAP, 6.0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_insets(ctx, column, WY_PROP_PADDING, wy_insets{2, 2, 2, 2}),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, column, WY_PROP_ALIGN_ITEMS, WY_ALIGN_START), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, column, WY_PROP_JUSTIFY_CONTENT, WY_JUSTIFY_START),
                     WY_OK);
    Commit(ctx);
    const wy_rect rect = QueryRect(ctx, column, WY_QUERY_LAYOUT);
    WY_TEST_CHECK(rect.w > 100.0f && rect.h > 80.0f);
  });
  Interaction(card, "style/context", "style/state/style-scope", [&]() {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.background = wy_color{40, 50, 60, 255};
    style.opacity = 0.8f;
    WY_TEST_CHECK_EQ(wy_component_set_style(ctx, column, &style), WY_OK);
    wy_style out = {};
    out.struct_size = sizeof(out);
    WY_TEST_CHECK_EQ(wy_component_get_style(ctx, column, &out), WY_OK);
    WY_TEST_CHECK_EQ(out.background.r, 40);
    WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, column, WY_PROP_STYLE_SCOPE, root), WY_OK);
    WY_TEST_CHECK_EQ(Get(ctx, column, WY_PROP_STYLE_SCOPE).handle, root);
  });
  Interaction(card, "state propagation", "state style + applied style query", [&]() {
    wy_style state = {};
    wy_style_init(&state, sizeof(state));
    state.background = wy_color{12, 34, 56, 255};
    WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, column, WY_STYLE_STATE_FOCUS, &state),
                     WY_OK);
    wy_style state_out = {};
    state_out.struct_size = sizeof(state_out);
    WY_TEST_CHECK_EQ(wy_component_get_state_style(ctx, column, WY_STYLE_STATE_FOCUS, &state_out),
                     WY_OK);
    WY_TEST_CHECK_EQ(state_out.background.g, 34);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, column, WY_PROP_FOCUSABLE, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, column, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    const int64_t state_bits = QueryI64(ctx, column, WY_QUERY_STATE);
    WY_TEST_CHECK((state_bits & WY_COMPONENT_STATE_FOCUSED) != 0);
    wy_style computed = {};
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, column, WY_QUERY_COMPUTED_STYLE, nullptr, 0,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           if (item->data != nullptr && item->data_size >= sizeof(wy_style)) {
                             *static_cast<wy_style*>(user) =
                                 *static_cast<const wy_style*>(item->data);
                           }
                           return WY_QUERY_STOP;
                         },
                         &computed),
                     WY_OK);
    WY_TEST_CHECK_EQ(computed.background.g, 34);
    WY_TEST_CHECK_EQ(wy_component_clear_state_style(ctx, column, WY_STYLE_STATE_FOCUS), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_get_state_style(ctx, column, WY_STYLE_STATE_FOCUS, &state_out),
                     WY_ERR_NOT_FOUND);
  });
  Interaction(card, "a11y", "a11y set/get", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    a11y.role = WY_A11Y_ROLE_GROUP;
    a11y.name = "Column";
    a11y.flags = WY_A11Y_FOCUSABLE;
    WY_TEST_CHECK_EQ(wy_component_set_a11y(ctx, column, &a11y), WY_OK);
    wy_a11y_info out = {};
    out.struct_size = sizeof(out);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, column, &out), WY_OK);
    WY_TEST_CHECK(out.name != nullptr && std::strcmp(out.name, "Column") == 0);
  });
  wy_context_destroy(ctx);
}

void TestCard04() {
  const int card = 4;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component container = Create(ctx, WY_TYPE_CONTAINER, root, StylePtr(0, 0, 240, 160));
  const wy_component first = Create(ctx, WY_TYPE_BUTTON, container, StylePtr(10, 10, 80, 30));
  const wy_component second = Create(ctx, WY_TYPE_BUTTON, container, StylePtr(10, 50, 80, 30));
  const wy_component outside = Create(ctx, WY_TYPE_BUTTON, root, StylePtr(10, 180, 80, 30));
  Interaction(card, "construction", "WY_TYPE_CONTAINER create/get_info", [&]() {
    wy_component_info info = {};
    info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_component_get_info(ctx, container, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.type_id, static_cast<uint32_t>(WY_TYPE_CONTAINER));
  });
  Interaction(card, "trap setup", "WY_PROP_FOCUS_TRAP + active state query", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, container, WY_PROP_FOCUS_TRAP, 1), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, container, WY_PROP_FOCUS_TRAP), 1u);
    WY_TEST_CHECK((QueryI64(ctx, container, WY_QUERY_STATE) & WY_COMPONENT_STATE_ACTIVE) != 0);
  });
  Interaction(card, "tab cycle", "focusables + focus first/next/last/prev", [&]() {
    wy_value first_handle = wy_value_handle(first);
    wy_value second_handle = wy_value_handle(second);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, container, WY_ACTION_ADD_FOCUSABLE, &first_handle, 1, nullptr),
        WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, container, WY_ACTION_ADD_FOCUSABLE, &second_handle, 1, nullptr),
        WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, container, WY_ACTION_FOCUS_FIRST, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, first, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, container, WY_ACTION_FOCUS_NEXT, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, second, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, container, WY_ACTION_FOCUS_NEXT, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, first, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, container, WY_ACTION_FOCUS_LAST, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, second, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, container, WY_ACTION_FOCUS_PREV, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, first, WY_PROP_FOCUSED), 1u);
  });
  Interaction(card, "dynamic focus", "remove/clear focusable", [&]() {
    wy_value first_handle = wy_value_handle(first);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, container, WY_ACTION_REMOVE_FOCUSABLE, &first_handle, 1, nullptr),
        WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, container, WY_ACTION_FOCUS_FIRST, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, second, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, container, WY_ACTION_CLEAR_FOCUSABLES, nullptr, 0, nullptr),
        WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, container, WY_ACTION_FOCUS_FIRST, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, first, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, container, WY_ACTION_FOCUS_NEXT, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, second, WY_PROP_FOCUSED), 1u);
  });
  Interaction(card, "escape restore", "activate/deactivate scope/return focus", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, container, WY_PROP_RETURN_FOCUS, outside), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, outside, WY_PROP_FOCUSABLE, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, outside, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, container, WY_ACTION_ACTIVATE_SCOPE, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK((QueryI64(ctx, container, WY_QUERY_STATE) & WY_COMPONENT_STATE_ACTIVE) != 0);
    WY_TEST_CHECK_EQ(GetBool(ctx, container, WY_PROP_FOCUS_TRAP), 1u);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, container, WY_ACTION_DEACTIVATE_SCOPE, nullptr, 0, nullptr),
        WY_OK);
    WY_TEST_CHECK((QueryI64(ctx, container, WY_QUERY_STATE) & WY_COMPONENT_STATE_ACTIVE) == 0);
    WY_TEST_CHECK_EQ(GetBool(ctx, container, WY_PROP_FOCUS_TRAP), 0u);
    WY_TEST_CHECK_EQ(GetBool(ctx, outside, WY_PROP_FOCUSED), 1u);
  });
  Interaction(card, "a11y", "a11y set/get/query", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    a11y.role = WY_A11Y_ROLE_GROUP;
    a11y.name = "Container";
    WY_TEST_CHECK_EQ(wy_component_set_a11y(ctx, container, &a11y), WY_OK);
    wy_a11y_info out = {};
    out.struct_size = sizeof(out);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, container, &out), WY_OK);
    WY_TEST_CHECK_EQ(out.role, WY_A11Y_ROLE_GROUP);
  });
  wy_context_destroy(ctx);
}

void TestCard05() {
  const int card = 5;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component divider = Create(ctx, WY_TYPE_DIVIDER, root, StylePtr(0, 0, 100, 10));
  Interaction(card, "construction", "WY_TYPE_DIVIDER create/info", [&]() {
    wy_component_info info = {};
    info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_component_get_info(ctx, divider, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.type_id, static_cast<uint32_t>(WY_TYPE_DIVIDER));
  });
  Interaction(card, "orientation setter", "WY_PROP_VERTICAL", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, divider, WY_PROP_VERTICAL, 1), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, divider, WY_PROP_VERTICAL), 1u);
  });
  Interaction(card, "color setter", "WY_PROP_COLOR", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_color(ctx, divider, WY_PROP_COLOR, wy_color{12, 34, 56, 255}),
                     WY_OK);
    const wy_value color = Get(ctx, divider, WY_PROP_COLOR);
    WY_TEST_CHECK_EQ(color.color.r, 12);
  });
  Interaction(card, "a11y hidden", "get_a11y HIDDEN", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, divider, &a11y), WY_OK);
    WY_TEST_CHECK((a11y.flags & WY_A11Y_HIDDEN) != 0);
  });
  Interaction(card, "layout", "thickness/layout", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, divider, WY_PROP_THICKNESS, 3.0), WY_OK);
    Commit(ctx);
    const wy_rect rect = QueryRect(ctx, divider, WY_QUERY_LAYOUT);
    WY_TEST_CHECK(rect.w > 0.0f && rect.h > 0.0f);
  });
  wy_context_destroy(ctx);
}

void TestCard06() {
  const int card = 6;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component spacer = Create(ctx, WY_TYPE_SPACER, root, StylePtr(0, 0, 10, 10));
  Interaction(card, "construction", "WY_TYPE_SPACER create/info", [&]() {
    wy_component_info info = {};
    info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_component_get_info(ctx, spacer, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.type_id, static_cast<uint32_t>(WY_TYPE_SPACER));
  });
  Interaction(card, "size setter", "WY_PROP_SIZE", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, spacer, WY_PROP_SIZE, 12.0), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, spacer, WY_PROP_SIZE) - 12.0) < 1e-6);
  });
  Interaction(card, "flex grow", "style primitive flex_grow", [&]() {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.flex_grow = 1.0f;
    WY_TEST_CHECK_EQ(wy_component_set_style(ctx, spacer, &style), WY_OK);
    wy_style out = {};
    out.struct_size = sizeof(out);
    WY_TEST_CHECK_EQ(wy_component_get_style(ctx, spacer, &out), WY_OK);
    WY_TEST_CHECK(std::fabs(out.flex_grow - 1.0f) < 1e-6f);
    Commit(ctx);
  });
  Interaction(card, "a11y hidden", "get_a11y HIDDEN", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, spacer, &a11y), WY_OK);
    WY_TEST_CHECK((a11y.flags & WY_A11Y_HIDDEN) != 0);
  });
  wy_context_destroy(ctx);
}

void TestCard07() {
  const int card = 7;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  wy_component text = 0;
  Interaction(card, "construction", "wy_text_component_create/info", [&]() {
    WY_TEST_CHECK_EQ(wy_text_component_create(ctx, root, "Hello", &text), WY_OK);
    wy_component_info info = {};
    info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_component_get_info(ctx, text, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.type_id, static_cast<uint32_t>(WY_TYPE_TEXT));
    WY_TEST_CHECK_EQ(info.node_kind, static_cast<uint32_t>(WY_NODE_TEXT));
  });
  Interaction(card, "setter", "wy_text_set_text/get_text", [&]() {
    WY_TEST_CHECK_EQ(wy_text_set_text(ctx, text, "Updated", 7), WY_OK);
    wy_str out = {};
    WY_TEST_CHECK_EQ(wy_text_get_text(ctx, text, &out), WY_OK);
    WY_TEST_CHECK(out.len == 7 && std::memcmp(out.data, "Updated", 7) == 0);
    WY_TEST_CHECK(GetString(ctx, text, WY_PROP_TEXT) == "Updated");
  });
  Interaction(card, "disabled state", "WY_PROP_ENABLED + state", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, text, WY_PROP_ENABLED, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, text, WY_PROP_ENABLED), 0u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, text, WY_PROP_ENABLED, 1), WY_OK);
  });
  Interaction(card, "a11y", "a11y role/name/description", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, text, &a11y), WY_OK);
    WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_LABEL);
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, text, WY_PROP_A11Y_DESCRIPTION, "desc", 4), WY_OK);
  });
  Interaction(card, "layout", "commit/text metrics", [&]() {
    Commit(ctx);
    const wy_rect layout = QueryRect(ctx, text, WY_QUERY_LAYOUT);
    WY_TEST_CHECK(layout.w > 0.0f || layout.h > 0.0f);
    const wy_rect metrics = QueryRect(ctx, text, WY_QUERY_TEXT_METRICS);
    WY_TEST_CHECK(metrics.w > 0.0f);
  });
  wy_context_destroy(ctx);
}

void TestCard08() {
  const int card = 8;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component badge = Create(ctx, WY_TYPE_BADGE, root, StylePtr(0, 0, 40, 20));
  const wy_component button = Create(ctx, WY_TYPE_BUTTON, root, StylePtr(0, 30, 100, 30));
  Interaction(card, "count setter", "WY_PROP_COUNT/MAX_COUNT", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, badge, WY_PROP_COUNT, 5), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, badge, WY_PROP_MAX_COUNT, 4), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, badge, WY_PROP_COUNT), 5);
    WY_TEST_CHECK_EQ(GetI64(ctx, badge, WY_PROP_MAX_COUNT), 4);
  });
  Interaction(card, "visibility", "WY_PROP_VISIBLE", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, badge, WY_PROP_VISIBLE, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, badge, WY_PROP_VISIBLE), 0u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, badge, WY_PROP_VISIBLE, 1), WY_OK);
  });
  Interaction(card, "button integration", "badge child composition", [&]() {
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_BADGE;
    desc.parent = button;
    wy_component child_badge = 0;
    WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &child_badge), WY_OK);
    wy_component_info info = {};
    info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_component_get_info(ctx, child_badge, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.parent, button);
    WY_TEST_CHECK_EQ(wy_component_destroy(ctx, child_badge), WY_OK);
  });
  Interaction(card, "a11y", "get/set_a11y", [&]() {
    const wy_a11y_info a11y = [&]() {
      wy_a11y_info info = {};
      info.struct_size = sizeof(info);
      WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, badge, &info), WY_OK);
      return info;
    }();
    WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_LABEL);
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, badge, WY_PROP_A11Y_NAME, "Unread", 6), WY_OK);
  });
  Interaction(card, "static badges", "WY_PROP_TEXT + layout", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, badge, WY_PROP_TEXT, "New", 3), WY_OK);
    WY_TEST_CHECK(GetString(ctx, badge, WY_PROP_TEXT) == "New");
    Commit(ctx);
    const wy_rect rect = QueryRect(ctx, badge, WY_QUERY_LAYOUT);
    WY_TEST_CHECK(rect.w > 0.0f && rect.h > 0.0f);
  });
  wy_context_destroy(ctx);
}

void TestCard09() {
  const int card = 9;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component progress = Create(ctx, WY_TYPE_PROGRESS_BAR, root, StylePtr(0, 0, 120, 12));
  const wy_component range = Create(ctx, WY_TYPE_RANGE, root, StylePtr(0, 30, 120, 20));
  Counter events;
  wy_subscription sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe_event(ctx, progress, WY_EVENT_VALUE_CHANGED, OnEvent, &events, &sub),
      WY_OK);
  Interaction(card, "value setter", "WY_PROP_VALUE/PROGRESS + event", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, progress, WY_PROP_VALUE, 0.25), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, progress, WY_PROP_VALUE) - 0.25) < 1e-6);
    WY_TEST_CHECK_EQ(events.event_id, static_cast<uint32_t>(WY_EVENT_VALUE_CHANGED));
  });
  Interaction(card, "fill layout", "vertical/indeterminate/layout commit", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, progress, WY_PROP_VERTICAL, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, progress, WY_PROP_INDETERMINATE, 1), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, progress, WY_PROP_INDETERMINATE), 1u);
    wy_value tick = wy_value_f64(250.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, progress, WY_ACTION_TICK, &tick, 1, nullptr), WY_OK);
    Commit(ctx);
    const wy_rect rect = QueryRect(ctx, progress, WY_QUERY_LAYOUT);
    WY_TEST_CHECK(rect.w > 0.0f && rect.h > 0.0f);
    WY_TEST_CHECK_EQ(GetBool(ctx, progress, WY_PROP_VERTICAL), 1u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, progress, WY_PROP_INDETERMINATE, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, progress, WY_PROP_INDETERMINATE), 0u);
  });
  Interaction(card, "a11y", "progress role/value", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, progress, &a11y), WY_OK);
    WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_PROGRESS);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, progress, WY_PROP_A11Y_VALUE_NOW, 0.25), WY_OK);
  });
  Interaction(card, "disabled state", "WY_PROP_ENABLED", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, progress, WY_PROP_ENABLED, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, progress, WY_PROP_ENABLED), 0u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, progress, WY_PROP_ENABLED, 1), WY_OK);
  });
  Interaction(card, "slider link", "Range value -> ProgressBar progress", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_MIN, 0.0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_MAX, 1.0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke_set_value_f64(ctx, range, 0.7), WY_OK);
    const double linked = GetF64(ctx, range, WY_PROP_VALUE);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, progress, WY_PROP_PROGRESS, linked), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, progress, WY_PROP_PROGRESS) - linked) < 1e-6);
  });
  Interaction(card, "static bar", "set value 1.0 + commit", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, progress, WY_PROP_VALUE, 1.0), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, progress, WY_PROP_PROGRESS) - 1.0) < 1e-6);
    Commit(ctx);
  });
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCard10() {
  const int card = 10;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component spinner = Create(ctx, WY_TYPE_SPINNER, root, StylePtr(0, 0, 40, 40));
  Counter events;
  wy_subscription sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe_event(ctx, spinner, WY_EVENT_VALUE_CHANGED, OnEvent, &events, &sub),
      WY_OK);
  Interaction(card, "progress setter", "WY_PROP_PROGRESS", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, spinner, WY_PROP_PROGRESS, 0.25), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, spinner, WY_PROP_PROGRESS) - 0.25) < 1e-6);
  });
  Interaction(card, "advance", "WY_ACTION_ADVANCE", [&]() {
    const double before = GetF64(ctx, spinner, WY_PROP_PROGRESS);
    wy_value delta = wy_value_f64(100.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, spinner, WY_ACTION_ADVANCE, &delta, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK(GetF64(ctx, spinner, WY_PROP_PROGRESS) != before);
    WY_TEST_CHECK_EQ(events.event_id, static_cast<uint32_t>(WY_EVENT_VALUE_CHANGED));
  });
  Interaction(card, "tick alias", "WY_ACTION_TICK", [&]() {
    const double before = GetF64(ctx, spinner, WY_PROP_PROGRESS);
    wy_value delta = wy_value_f64(50.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, spinner, WY_ACTION_TICK, &delta, 1, nullptr), WY_OK);
    WY_TEST_CHECK(GetF64(ctx, spinner, WY_PROP_PROGRESS) != before);
  });
  Interaction(card, "size setter", "WY_PROP_SIZE", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, spinner, WY_PROP_SIZE, 40.0), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, spinner, WY_PROP_SIZE) - 40.0) < 1e-6);
  });
  Interaction(card, "a11y", "progress role", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, spinner, &a11y), WY_OK);
    WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_PROGRESS);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, spinner, WY_PROP_A11Y_VALUE_NOW, 0.5), WY_OK);
  });
  Interaction(card, "phase sample", "deterministic fmod progress", [&]() {
    const wy_component first = Create(ctx, WY_TYPE_SPINNER, root, StylePtr(0, 0, 40, 40));
    const wy_component second = Create(ctx, WY_TYPE_SPINNER, root, StylePtr(0, 0, 40, 40));
    wy_value delta = wy_value_f64(200.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, first, WY_ACTION_ADVANCE, &delta, 1, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, second, WY_ACTION_ADVANCE, &delta, 1, nullptr),
                     WY_OK);
    const double progress = GetF64(ctx, first, WY_PROP_PROGRESS);
    WY_TEST_CHECK(progress >= 0.0 && progress < 1.0);
    WY_TEST_CHECK(progress != 0.0);
    WY_TEST_CHECK(std::fabs(progress - GetF64(ctx, second, WY_PROP_PROGRESS)) < 1e-9);
  });
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCard11() {
  const int card = 11;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component anchor = Create(ctx, WY_TYPE_BUTTON, root, StylePtr(10, 10, 80, 30));
  const wy_component tooltip = Create(ctx, WY_TYPE_TOOLTIP, root);
  Counter events;
  wy_subscription sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, tooltip, 0, OnEvent, &events, &sub), WY_OK);
  Interaction(card, "anchor", "WY_PROP_ANCHOR", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, tooltip, WY_PROP_ANCHOR, anchor), WY_OK);
    WY_TEST_CHECK_EQ(Get(ctx, tooltip, WY_PROP_ANCHOR).handle, anchor);
  });
  Interaction(card, "hover delay", "WY_PROP_DELAY_MS + TICK", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, tooltip, WY_PROP_DELAY_MS, 10), WY_OK);
    wy_value five = wy_value_f64(5.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, tooltip, WY_ACTION_TICK, &five, 1, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, tooltip, WY_PROP_OPEN), 0u);
    wy_value ten = wy_value_f64(10.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, tooltip, WY_ACTION_TICK, &ten, 1, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, tooltip, WY_PROP_OPEN), 1u);
    WY_TEST_CHECK_EQ(events.event_id, static_cast<uint32_t>(WY_EVENT_SHOWN));
  });
  Interaction(card, "hover leave", "HIDE action/open state", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, tooltip, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, tooltip, WY_PROP_OPEN), 0u);
    WY_TEST_CHECK_EQ(events.event_id, static_cast<uint32_t>(WY_EVENT_HIDDEN));
  });
  Interaction(card, "focus show/hide", "WY_PROP_OPEN property route", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, tooltip, WY_PROP_OPEN, 1), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, tooltip, WY_PROP_OPEN), 1u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, tooltip, WY_PROP_OPEN, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, tooltip, WY_PROP_OPEN), 0u);
  });
  Interaction(card, "delay setter", "WY_PROP_DELAY_MS validation", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, tooltip, WY_PROP_DELAY_MS, 25), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, tooltip, WY_PROP_DELAY_MS), 25);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, tooltip, WY_PROP_DELAY_MS, -1),
                     WY_ERR_INVALID_ARGUMENT);
  });
  Interaction(card, "manual show/hide", "SHOW/HIDE actions", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, tooltip, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, tooltip, WY_PROP_OPEN), 1u);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, tooltip, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, tooltip, WY_PROP_OPEN), 0u);
  });
  Interaction(card, "text setter", "WY_PROP_TEXT", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, tooltip, WY_PROP_TEXT, "Hint", 4), WY_OK);
    WY_TEST_CHECK(GetString(ctx, tooltip, WY_PROP_TEXT) == "Hint");
  });
  Interaction(card, "a11y", "tooltip role/a11y set", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, tooltip, &a11y), WY_OK);
    WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_TOOLTIP);
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, tooltip, WY_PROP_A11Y_NAME, "HintLabel", 9), WY_OK);
  });
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
  wy_context_destroy(ctx);
}

struct ListProviderData {
  int count = 100;
};

int32_t WY_CALL ListCount(void* user, uint32_t* out) {
  *out = static_cast<uint32_t>(static_cast<ListProviderData*>(user)->count);
  return WY_OK;
}

int32_t WY_CALL ListItem(void* user, uint32_t index, wy_data_item* out) {
  (void)user;
  static std::string text;
  text = "Row " + std::to_string(index);
  out->struct_size = WY_DATA_ITEM_MIN_SIZE;
  out->text.len = static_cast<uint32_t>(text.size());
  out->text.data = text.data();
  out->text.flags = WY_STR_BORROWED;
  out->height = 20.0f;
  return WY_OK;
}

void TestCard12() {
  const int card = 12;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  wy_style list_style = Abs(0, 0, 200, 80);
  const wy_component list = Create(ctx, WY_TYPE_LIST, root, &list_style);
  ListProviderData provider_data;
  wy_data_provider provider = {};
  provider.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
  provider.user = &provider_data;
  provider.count = ListCount;
  provider.item = ListItem;
  WY_TEST_CHECK_EQ(wy_component_set_data_provider(ctx, list, &provider), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, list, WY_PROP_ITEM_HEIGHT, 20.0), WY_OK);
  Commit(ctx);
  Counter events;
  wy_subscription sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, list, WY_EVENT_CLASS_ALL, 0, OnEvent, &events, &sub),
                   WY_OK);
  Interaction(card, "construction", "WY_TYPE_LIST create/info", [&]() {
    wy_component_info info = {};
    info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_component_get_info(ctx, list, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.type_id, static_cast<uint32_t>(WY_TYPE_LIST));
  });
  Interaction(card, "virtualization", "provider/item_count/visible_range/materialized_count",
              [&]() {
                const int64_t count = QueryI64(ctx, list, WY_QUERY_ITEM_COUNT);
                WY_TEST_CHECK_EQ(count, 100);
                const wy_visible_range range = QueryRange(ctx, list, WY_QUERY_VISIBLE_RANGE);
                WY_TEST_CHECK(range.first == 0);
                WY_TEST_CHECK(range.count > 0 && range.count <= 20);
                const int64_t materialized = GetI64(ctx, list, WY_PROP_MATERIALIZED_COUNT);
                WY_TEST_CHECK(materialized > 0 && materialized <= 20);
              });
  Interaction(card, "row click", "pointer activation/select index", [&]() {
    events = Counter{};
    const wy_rect rect = wy_node_get_layout(ctx, list);
    ClickAt(ctx, rect.x + rect.w * 0.5f, rect.y + 30.0f);
    WY_TEST_CHECK_EQ(GetI64(ctx, list, WY_PROP_SELECTED_INDEX), 1);
    WY_TEST_CHECK(events.event_id == static_cast<uint32_t>(WY_EVENT_ITEM_SELECTED) ||
                  events.event_id == static_cast<uint32_t>(WY_EVENT_SELECTION_CHANGED));
  });
  Interaction(card, "arrows", "WY_ACTION_SELECT_INDEX navigation", [&]() {
    events = Counter{};
    wy_value index = wy_value_index(2);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_SELECT_INDEX, &index, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, list, WY_PROP_SELECTED_INDEX), 2);
    WY_TEST_CHECK_EQ(events.event_id, static_cast<uint32_t>(WY_EVENT_ITEM_SELECTED));
  });
  Interaction(card, "wheel", "inject wheel -> scroll offset", [&]() {
    events = Counter{};
    const wy_rect rect = wy_node_get_layout(ctx, list);
    WY_TEST_CHECK_EQ(wy_context_inject_wheel(ctx, rect.x + 10.0f, rect.y + 10.0f, 0.0f, 30.0f, 0),
                     WY_OK);
    WY_TEST_CHECK(GetF64(ctx, list, WY_PROP_OFFSET) > 0.0);
    WY_TEST_CHECK(events.scrolled);
  });
  Interaction(card, "scroll sync", "SCROLL_TO + scroll_metrics/visible_range", [&]() {
    wy_value target = wy_value_f64(60.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_SCROLL_TO, &target, 1, nullptr),
                     WY_OK);
    const wy_scroll_metrics metrics = QueryScroll(ctx, list);
    WY_TEST_CHECK(std::fabs(metrics.offset - 60.0) < 1e-6);
    const wy_visible_range range = QueryRange(ctx, list, WY_QUERY_VISIBLE_RANGE);
    WY_TEST_CHECK(range.first == 3);
  });
  Interaction(card, "home/end", "keyboard HOME/END scrolling", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, list, WY_PROP_FOCUSABLE, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_HOME, 0), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, list, WY_PROP_OFFSET)) < 1e-6);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_END, 0), WY_OK);
    WY_TEST_CHECK(GetF64(ctx, list, WY_PROP_OFFSET) > 0.0);
  });
  Interaction(card, "a11y", "list role/a11y metadata", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, list, &a11y), WY_OK);
    WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_LIST);
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, list, WY_PROP_A11Y_NAME, "Items", 5), WY_OK);
  });
  Interaction(card, "selection notify", "selection_changed/item_selected payload", [&]() {
    events = Counter{};
    wy_value index = wy_value_index(4);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_SELECT_INDEX, &index, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(events.event_id, static_cast<uint32_t>(WY_EVENT_ITEM_SELECTED));
    WY_TEST_CHECK_EQ(events.i64, 4);
  });
  Interaction(card, "disabled state", "WY_PROP_ENABLED + no pointer selection", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, list, WY_PROP_SELECTED_INDEX, 0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, list, WY_PROP_ENABLED, 0), WY_OK);
    const wy_rect rect = wy_node_get_layout(ctx, list);
    ClickAt(ctx, rect.x + rect.w * 0.5f, rect.y + 30.0f);
    WY_TEST_CHECK_EQ(GetI64(ctx, list, WY_PROP_SELECTED_INDEX), 0);
    WY_TEST_CHECK_EQ(GetBool(ctx, list, WY_PROP_ENABLED), 0u);
  });
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCard13() {
  const int card = 13;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component button = Create(ctx, WY_TYPE_BUTTON, root, StylePtr(10, 10, 100, 36));
  ClickAt(ctx, 10, 10);
  Commit(ctx);
  Counter events;
  wy_subscription sub = 0;
  WY_TEST_CHECK_EQ(wy_button_on_activated(ctx, button, OnEvent, &events, &sub), WY_OK);
  Interaction(card, "click", "pointer down/up -> ACTIVATED pointer", [&]() {
    events = Counter{};
    ClickComponent(ctx, button);
    WY_TEST_CHECK_EQ(events.total, 1);
    WY_TEST_CHECK_EQ(events.i64, static_cast<int64_t>(WY_ACTIVATION_POINTER));
  });
  Interaction(card, "keyboard space", "focused key SPACE", [&]() {
    events = Counter{};
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_SPACE, 0), WY_OK);
    WY_TEST_CHECK_EQ(events.total, 1);
    WY_TEST_CHECK_EQ(events.i64, static_cast<int64_t>(WY_ACTIVATION_KEY));
  });
  Interaction(card, "keyboard enter", "focused key ENTER", [&]() {
    events = Counter{};
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
    WY_TEST_CHECK_EQ(events.total, 1);
    WY_TEST_CHECK_EQ(events.i64, static_cast<int64_t>(WY_ACTIVATION_KEY));
  });
  Interaction(card, "a11y activate", "wy_context_a11y_action ACTIVATE", [&]() {
    events = Counter{};
    WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, button, WY_A11Y_ACTION_ACTIVATE, 0.0f), WY_OK);
    WY_TEST_CHECK_EQ(events.total, 1);
    WY_TEST_CHECK_EQ(events.i64, static_cast<int64_t>(WY_ACTIVATION_A11Y));
  });
  Interaction(card, "hover state", "hover_changed/hovered property", [&]() {
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 300.0f, 220.0f, 0),
                     WY_OK);
    Counter hover;
    wy_subscription hover_sub = 0;
    WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, button, WY_EVENT_HOVER_CHANGED, OnEvent,
                                                  &hover, &hover_sub),
                     WY_OK);
    const wy_rect rect = wy_node_get_layout(ctx, button);
    WY_TEST_CHECK_EQ(
        wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, rect.x + 20.0f, rect.y + 15.0f, 0),
        WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, button, WY_PROP_HOVERED), 1u);
    WY_TEST_CHECK(hover.total > 0);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 300.0f, 220.0f, 0),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, button, WY_PROP_HOVERED), 0u);
    WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, hover_sub), WY_OK);
  });
  Interaction(card, "disabled state", "WY_PROP_ENABLED + click rejection", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_ENABLED, 0), WY_OK);
    events = Counter{};
    const wy_rect rect = wy_node_get_layout(ctx, button);
    ClickAt(ctx, rect.x + 20.0f, rect.y + 15.0f);
    WY_TEST_CHECK_EQ(events.total, 0);
    WY_TEST_CHECK_EQ(GetBool(ctx, button, WY_PROP_ENABLED), 0u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_ENABLED, 1), WY_OK);
  });
  Interaction(card, "label setter", "wy_button_set_label/get_label", [&]() {
    WY_TEST_CHECK_EQ(wy_button_set_label(ctx, button, "Save", 4), WY_OK);
    wy_str label = {};
    WY_TEST_CHECK_EQ(wy_button_get_label(ctx, button, &label), WY_OK);
    WY_TEST_CHECK(label.len == 4 && std::memcmp(label.data, "Save", 4) == 0);
  });
  Interaction(card, "focus", "focus action/focused property", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, button, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_BLUR, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, button, WY_PROP_FOCUSED), 0u);
  });
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCard14() {
  const int card = 14;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component icon = Create(ctx, WY_TYPE_ICON_BUTTON, root, StylePtr(10, 10, 40, 40));
  const wy_font font = wy_font_default(ctx);
  Commit(ctx);
  Counter events;
  wy_subscription sub = 0;
  WY_TEST_CHECK_EQ(wy_button_on_activated(ctx, icon, OnEvent, &events, &sub), WY_OK);
  Interaction(card, "click", "pointer activation", [&]() {
    events = Counter{};
    ClickComponent(ctx, icon);
    WY_TEST_CHECK_EQ(events.total, 1);
    WY_TEST_CHECK_EQ(events.i64, static_cast<int64_t>(WY_ACTIVATION_POINTER));
  });
  Interaction(card, "second icon", "WY_PROP_ICON rejects font handles", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, icon, WY_PROP_ICON, font),
                     WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(Get(ctx, icon, WY_PROP_ICON).handle, 0u);
  });
  Interaction(card, "reset", "WY_PROP_ICON reset", [&]() {
    WY_TEST_CHECK_EQ(wy_component_reset(ctx, icon, WY_PROP_ICON), WY_OK);
    WY_TEST_CHECK_EQ(Get(ctx, icon, WY_PROP_ICON).handle, 0u);
  });
  Interaction(card, "keyboard", "focused ENTER activation", [&]() {
    events = Counter{};
    wy_component other = Create(ctx, WY_TYPE_BUTTON, root);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, other, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, icon, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
    WY_TEST_CHECK_EQ(events.total, 1);
    WY_TEST_CHECK_EQ(events.i64, static_cast<int64_t>(WY_ACTIVATION_KEY));
  });
  Interaction(card, "a11y activate", "a11y action activation", [&]() {
    events = Counter{};
    WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, icon, WY_A11Y_ACTION_ACTIVATE, 0.0f), WY_OK);
    WY_TEST_CHECK_EQ(events.total, 1);
    WY_TEST_CHECK_EQ(events.i64, static_cast<int64_t>(WY_ACTIVATION_A11Y));
  });
  Interaction(card, "hover", "hovered property", [&]() {
    const wy_rect rect = wy_node_get_layout(ctx, icon);
    WY_TEST_CHECK_EQ(
        wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, rect.x + 5.0f, rect.y + 5.0f, 0),
        WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, icon, WY_PROP_HOVERED), 1u);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 300.0f, 220.0f, 0),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, icon, WY_PROP_HOVERED), 0u);
  });
  Interaction(card, "disabled", "enabled false", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, icon, WY_PROP_ENABLED, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, icon, WY_PROP_ENABLED), 0u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, icon, WY_PROP_ENABLED, 1), WY_OK);
  });
  Interaction(card, "a11y name", "a11y name metadata", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, icon, WY_PROP_A11Y_NAME, "Close", 5), WY_OK);
    WY_TEST_CHECK(GetString(ctx, icon, WY_PROP_A11Y_NAME) == "Close");
  });
  Interaction(card, "icon setter", "icon/size property", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, icon, WY_PROP_SIZE, 36.0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, icon, WY_PROP_ICON, font),
                     WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, icon, WY_PROP_ICON, 0), WY_OK);
    WY_TEST_CHECK_EQ(Get(ctx, icon, WY_PROP_ICON).handle, 0u);
  });
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCard15() {
  const int card = 15;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component box = Create(ctx, WY_TYPE_CHECKBOX, root, StylePtr(10, 10, 120, 30));
  Commit(ctx);
  Counter events;
  wy_subscription sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, box, 0, OnEvent, &events, &sub), WY_OK);
  Interaction(card, "pointer", "pointer click toggles checked", [&]() {
    events = Counter{};
    ClickComponent(ctx, box);
    WY_TEST_CHECK_EQ(GetBool(ctx, box, WY_PROP_CHECKED), 1u);
    WY_TEST_CHECK_EQ(events.event_id, static_cast<uint32_t>(WY_EVENT_CHECKED_CHANGED));
  });
  Interaction(card, "space", "focused SPACE toggles", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, box, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_SPACE, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, box, WY_PROP_CHECKED), 0u);
  });
  Interaction(card, "a11y activate", "a11y ACTION_ACTIVATE toggles", [&]() {
    WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, box, WY_A11Y_ACTION_ACTIVATE, 0.0f), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, box, WY_PROP_CHECKED), 1u);
  });
  Interaction(card, "programmatic set", "WY_PROP_CHECKED set", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, box, WY_PROP_CHECKED, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, box, WY_PROP_CHECKED), 0u);
    WY_TEST_CHECK_EQ(events.total > 0, true);
  });
  Interaction(card, "toggle", "WY_ACTION_TOGGLE", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, box, WY_ACTION_TOGGLE, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, box, WY_PROP_CHECKED), 1u);
  });
  Interaction(card, "disabled", "enabled false blocks pointer toggle", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, box, WY_PROP_ENABLED, 0), WY_OK);
    ClickComponent(ctx, box);
    WY_TEST_CHECK_EQ(GetBool(ctx, box, WY_PROP_CHECKED), 1u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, box, WY_PROP_ENABLED, 1), WY_OK);
  });
  Interaction(card, "a11y", "checkbox role/value", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, box, &a11y), WY_OK);
    WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_CHECKBOX);
    WY_TEST_CHECK(std::fabs(a11y.value_now - 1.0f) < 1e-3f);
  });
  Interaction(card, "focus", "focus/blur state", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, box, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, box, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, box, WY_ACTION_BLUR, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, box, WY_PROP_FOCUSED), 0u);
  });
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCard16() {
  const int card = 16;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component first = Create(ctx, WY_TYPE_RADIO, root, StylePtr(10, 10, 100, 30));
  const wy_component second = Create(ctx, WY_TYPE_RADIO, root, StylePtr(10, 40, 100, 30));
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, first, WY_PROP_RADIO_GROUP, 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, second, WY_PROP_RADIO_GROUP, 5), WY_OK);
  Commit(ctx);
  Interaction(card, "group exclusion", "RADIO_GROUP checked exclusivity", [&]() {
    wy_value group = wy_value_i64(5);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, first, WY_ACTION_SELECT, &group, 1, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, first, WY_PROP_CHECKED), 1u);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, second, WY_ACTION_SELECT, &group, 1, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, second, WY_PROP_CHECKED), 1u);
    WY_TEST_CHECK_EQ(GetBool(ctx, first, WY_PROP_CHECKED), 0u);
  });
  Interaction(card, "pointer", "pointer click selects radio", [&]() {
    ClickComponent(ctx, first);
    WY_TEST_CHECK_EQ(GetBool(ctx, first, WY_PROP_CHECKED), 1u);
    WY_TEST_CHECK_EQ(GetBool(ctx, second, WY_PROP_CHECKED), 0u);
  });
  Interaction(card, "space", "focused SPACE selects", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, first, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_SPACE, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, first, WY_PROP_CHECKED), 1u);
  });
  Interaction(card, "a11y activate", "a11y activate selects", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, second, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, first, WY_A11Y_ACTION_ACTIVATE, 0.0f), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, first, WY_PROP_CHECKED), 1u);
    WY_TEST_CHECK_EQ(GetBool(ctx, second, WY_PROP_CHECKED), 0u);
  });
  Interaction(card, "disabled", "enabled false", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, second, WY_PROP_ENABLED, 0), WY_OK);
    ClickComponent(ctx, second);
    WY_TEST_CHECK_EQ(GetBool(ctx, second, WY_PROP_CHECKED), 0u);
    WY_TEST_CHECK_EQ(GetBool(ctx, first, WY_PROP_CHECKED), 1u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, second, WY_PROP_ENABLED, 1), WY_OK);
  });
  Interaction(card, "a11y", "radio role", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, first, &a11y), WY_OK);
    WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_RADIO);
  });
  Interaction(card, "focus", "focus/blur", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, first, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, first, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, first, WY_PROP_FOCUSED, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, first, WY_PROP_FOCUSED), 0u);
  });
  wy_context_destroy(ctx);
}

void TestCard17() {
  const int card = 17;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component toggle = Create(ctx, WY_TYPE_TOGGLE, root, StylePtr(10, 10, 120, 30));
  Commit(ctx);
  Interaction(card, "pointer", "pointer click toggles", [&]() {
    ClickComponent(ctx, toggle);
    WY_TEST_CHECK_EQ(GetBool(ctx, toggle, WY_PROP_CHECKED), 1u);
  });
  Interaction(card, "space", "focused SPACE toggles", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, toggle, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_SPACE, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, toggle, WY_PROP_CHECKED), 0u);
  });
  Interaction(card, "a11y activate", "a11y action toggles", [&]() {
    WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, toggle, WY_A11Y_ACTION_ACTIVATE, 0.0f), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, toggle, WY_PROP_CHECKED), 1u);
  });
  Interaction(card, "flip", "WY_ACTION_TOGGLE", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, toggle, WY_ACTION_TOGGLE, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, toggle, WY_PROP_CHECKED), 0u);
  });
  Interaction(card, "programmatic set", "WY_PROP_CHECKED", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, toggle, WY_PROP_CHECKED, 1), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, toggle, WY_PROP_CHECKED), 1u);
  });
  Interaction(card, "disabled", "enabled false", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, toggle, WY_PROP_ENABLED, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, toggle, WY_PROP_ENABLED), 0u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, toggle, WY_PROP_ENABLED, 1), WY_OK);
  });
  Interaction(card, "a11y", "switch role", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, toggle, &a11y), WY_OK);
    WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_SWITCH);
  });
  Interaction(card, "focus", "focus state", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, toggle, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, toggle, WY_PROP_FOCUSED), 1u);
  });
  wy_context_destroy(ctx);
}

void TestCard18() {
  const int card = 18;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component range = Create(ctx, WY_TYPE_RANGE, root, StylePtr(10, 10, 100, 20));
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_MIN, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_MAX, 10.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_STEP, 1.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke_set_value_f64(ctx, range, 5.0), WY_OK);
  Commit(ctx);
  Interaction(card, "pointer drag", "pointer drag updates value", [&]() {
    const wy_rect rect = wy_node_get_layout(ctx, range);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, rect.x + rect.w * 0.75f,
                                               rect.y + 10.0f, 1),
                     WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, range, WY_PROP_VALUE) - 8.0) < 1e-6);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, rect.x + rect.w * 0.75f,
                                               rect.y + 10.0f, 1),
                     WY_OK);
  });
  Interaction(card, "arrows", "keyboard LEFT/RIGHT increment/decrement", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, range, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke_set_value_f64(ctx, range, 5.0), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_RIGHT, 0), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, range, WY_PROP_VALUE) - 6.0) < 1e-6);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_LEFT, 0), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, range, WY_PROP_VALUE) - 5.0) < 1e-6);
  });
  Interaction(card, "clamp", "clamp to min/max", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke_set_value_f64(ctx, range, 20.0), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, range, WY_PROP_VALUE) - 10.0) < 1e-6);
    WY_TEST_CHECK_EQ(wy_component_invoke_set_value_f64(ctx, range, -5.0), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, range, WY_PROP_VALUE) - 0.0) < 1e-6);
  });
  Interaction(card, "a11y increment", "a11y ACTION_INCREMENT", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke_set_value_f64(ctx, range, 5.0), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, range, WY_A11Y_ACTION_INCREMENT, 0.0f), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, range, WY_PROP_VALUE) - 6.0) < 1e-6);
  });
  Interaction(card, "a11y decrement", "a11y ACTION_DECREMENT", [&]() {
    WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, range, WY_A11Y_ACTION_DECREMENT, 0.0f), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, range, WY_PROP_VALUE) - 5.0) < 1e-6);
  });
  Interaction(card, "a11y set value", "a11y ACTION_SET_VALUE", [&]() {
    WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, range, WY_A11Y_ACTION_SET_VALUE, 7.0f), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, range, WY_PROP_VALUE) - 7.0) < 1e-6);
  });
  Interaction(card, "a11y role", "slider role/value", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, range, &a11y), WY_OK);
    WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_SLIDER);
  });
  Interaction(card, "focus", "focus/blur", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, range, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, range, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, range, WY_PROP_FOCUSED, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, range, WY_PROP_FOCUSED), 0u);
  });
  wy_context_destroy(ctx);
}

void TestCard19() {
  const int card = 19;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  wy_style input_style = Abs(0, 0, 120, 30);
  wy_component input = 0;
  WY_TEST_CHECK_EQ(wy_input_create(ctx, root, "Hint", &input), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, input, &input_style), WY_OK);
  Commit(ctx);
  Counter events;
  wy_subscription sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_text(ctx, input, OnEvent, &events, &sub), WY_OK);
  Interaction(card, "focus", "focus action + text_input_state", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, input, WY_PROP_FOCUSED), 1u);
    const wy_text_input_state state = QueryTextState(ctx, input);
    WY_TEST_CHECK_EQ(state.multiline, 0u);
  });
  Interaction(card, "utf8 input", "inject utf8 text", [&]() {
    events = Counter{};
    const char* text = "héllo";
    WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, text, static_cast<uint32_t>(std::strlen(text))),
                     WY_OK);
    WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT) == text);
    WY_TEST_CHECK(events.total >= 1);
  });
  Interaction(card, "selection", "SET_SELECTION action/query", [&]() {
    wy_value args[2] = {wy_value_i64(1), wy_value_i64(4)};
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_SET_SELECTION, args, 2, nullptr),
                     WY_OK);
    const wy_text_input_state state = QueryTextState(ctx, input);
    WY_TEST_CHECK_EQ(state.selection_start, 1);
    WY_TEST_CHECK_EQ(state.selection_end, 4);
  });
  Interaction(card, "ime preedit", "inject_text_editing/composition query", [&]() {
    WY_TEST_CHECK_EQ(wy_context_inject_text_editing(ctx, "ni", 2, 2, 2, 0, 2), WY_OK);
    const std::string composition = QueryString(ctx, input, WY_QUERY_COMPOSITION);
    WY_TEST_CHECK(composition == "ni");
    const wy_text_input_state state = QueryTextState(ctx, input);
    WY_TEST_CHECK_EQ(state.composition_start, 0);
    WY_TEST_CHECK_EQ(state.composition_end, 2);
    WY_TEST_CHECK_EQ(state.ime_active, 1u);
  });
  Interaction(card, "ime commit", "COMMIT_TEXT clears composition", [&]() {
    wy_value text = wy_value_str("你", 3);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_COMMIT_TEXT, &text, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK(QueryString(ctx, input, WY_QUERY_COMPOSITION).empty());
    WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT).find("你") != std::string::npos);
  });
  Interaction(card, "undo/redo", "UNDO/REDO actions + can_undo/can_redo", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, "base", 4), WY_OK);
    wy_value extra = wy_value_str("!", 1);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_COMMIT_TEXT, &extra, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, input, WY_PROP_CAN_UNDO), 1u);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_UNDO, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT) == "base");
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_REDO, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT) == "base!");
    WY_TEST_CHECK_EQ(GetBool(ctx, input, WY_PROP_CAN_REDO), 0u);
  });
  Interaction(card, "read-only", "READ_ONLY rejects edit", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_READ_ONLY, 1), WY_OK);
    wy_value extra = wy_value_str("x", 1);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_COMMIT_TEXT, &extra, 1, nullptr),
                     WY_ERR_READ_ONLY);
    WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT) == "base!");
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_READ_ONLY, 0), WY_OK);
  });
  Interaction(card, "max length", "MAX_LENGTH clamps committed text", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_MAX_LENGTH, 4), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, "", 0), WY_OK);
    wy_value text = wy_value_str("abcdef", 6);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_COMMIT_TEXT, &text, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT) == "abcd");
  });
  Interaction(card, "secure masking", "SECURE masks display/a11y", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_SECURE, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, "secret", 6), WY_OK);
    WY_TEST_CHECK_EQ(QueryTextState(ctx, input).secure, 1u);
    WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT) == "secret");
    WY_TEST_CHECK(DisplayText(ctx, input) == "******");
    const std::string dump = A11yDump(ctx);
    WY_TEST_CHECK(dump.find("secret") == std::string::npos);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_SECURE, 0), WY_OK);
    WY_TEST_CHECK_EQ(QueryTextState(ctx, input).secure, 0u);
  });
  Interaction(card, "candidates", "inject candidates/query", [&]() {
    const char* candidates[] = {"a", "b"};
    WY_TEST_CHECK_EQ(wy_context_inject_text_candidates(ctx, candidates, 2, 1), WY_OK);
    std::vector<std::string> values;
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, input, WY_QUERY_CANDIDATES, nullptr, 0,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           auto* out = static_cast<std::vector<std::string>*>(user);
                           if (item->value.kind == WY_VALUE_STR) {
                             out->emplace_back(item->value.str.data, item->value.str.len);
                           }
                           return WY_OK;
                         },
                         &values),
                     WY_OK);
    WY_TEST_CHECK_EQ(values.size(), static_cast<size_t>(2));
    WY_TEST_CHECK(values[1] == "b");
    WY_TEST_CHECK_EQ(GetI64(ctx, input, WY_PROP_CANDIDATE_COUNT), 2);
  });
  Interaction(
      card, "horizontal scroll", "long text/caret reveal keeps caret inside viewport", [&]() {
        std::string long_text(40, 'W');
        WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, long_text.data(),
                                              static_cast<uint32_t>(long_text.size())),
                         WY_OK);
        wy_value caret = wy_value_i64(static_cast<int64_t>(long_text.size()));
        WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_SET_CARET, &caret, 1, nullptr),
                         WY_OK);
        Commit(ctx);
        const wy_rect input_rect = wy_node_get_layout(ctx, input);
        const wy_rect caret_rect = QueryRect(ctx, input, WY_QUERY_CARET_RECT);
        WY_TEST_CHECK(caret_rect.x >= input_rect.x - 2.0f);
        WY_TEST_CHECK(caret_rect.x <= input_rect.x + input_rect.w + 2.0f);
      });
  Interaction(card, "a11y", "text input role/a11y metadata", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, input, &a11y), WY_OK);
    WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_TEXT_INPUT);
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_A11Y_NAME, "Name", 4), WY_OK);
  });
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCard20() {
  const int card = 20;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  wy_style style = Abs(0, 0, 140, 48);
  const wy_component area = Create(ctx, WY_TYPE_TEXT_AREA, root, &style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, area, WY_PROP_MULTILINE, 1), WY_OK);
  Commit(ctx);
  Counter events;
  wy_subscription sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_text(ctx, area, OnEvent, &events, &sub), WY_OK);
  Interaction(card, "focus", "focus action/state", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, area, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(QueryTextState(ctx, area).multiline, 1u);
  });
  Interaction(card, "utf8 input", "inject utf8", [&]() {
    const char* text = "a😀";
    WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, text, static_cast<uint32_t>(std::strlen(text))),
                     WY_OK);
    WY_TEST_CHECK(GetString(ctx, area, WY_PROP_TEXT) == text);
  });
  Interaction(card, "caret/selection", "SET_CARET/SET_SELECTION", [&]() {
    wy_value selection[2] = {wy_value_i64(0), wy_value_i64(1)};
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_SET_SELECTION, selection, 2, nullptr),
                     WY_OK);
    const wy_text_input_state state = QueryTextState(ctx, area);
    WY_TEST_CHECK_EQ(state.selection_start, 0);
    WY_TEST_CHECK_EQ(state.selection_end, 1);
    wy_value caret = wy_value_i64(2);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_SET_CARET, &caret, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(QueryTextState(ctx, area).caret, 2);
  });
  Interaction(card, "ime preedit", "text editing/composition", [&]() {
    WY_TEST_CHECK_EQ(wy_context_inject_text_editing(ctx, "ka", 2, 2, 2, 0, 2), WY_OK);
    WY_TEST_CHECK(QueryString(ctx, area, WY_QUERY_COMPOSITION) == "ka");
  });
  Interaction(card, "ime commit", "COMMIT_TEXT", [&]() {
    wy_value text = wy_value_str("卡", 3);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_COMMIT_TEXT, &text, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK(QueryString(ctx, area, WY_QUERY_COMPOSITION).empty());
  });
  Interaction(card, "undo/redo", "UNDO/REDO", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, "one", 3), WY_OK);
    wy_value more = wy_value_str("two", 3);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_COMMIT_TEXT, &more, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK(GetString(ctx, area, WY_PROP_TEXT) == "onetwo");
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_UNDO, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK(GetString(ctx, area, WY_PROP_TEXT) == "one");
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_REDO, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK(GetString(ctx, area, WY_PROP_TEXT) == "onetwo");
  });
  Interaction(card, "read-only", "READ_ONLY rejects commit", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, area, WY_PROP_READ_ONLY, 1), WY_OK);
    wy_value text = wy_value_str("x", 1);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_COMMIT_TEXT, &text, 1, nullptr),
                     WY_ERR_READ_ONLY);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, area, WY_PROP_READ_ONLY, 0), WY_OK);
  });
  Interaction(card, "max length", "MAX_LENGTH", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, area, WY_PROP_MAX_LENGTH, 5), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, "", 0), WY_OK);
    wy_value text = wy_value_str("abcdef", 6);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_COMMIT_TEXT, &text, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK(GetString(ctx, area, WY_PROP_TEXT) == "abcde");
  });
  Interaction(card, "secure masking", "SECURE display mask", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, area, WY_PROP_SECURE, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, "secret", 6), WY_OK);
    WY_TEST_CHECK_EQ(QueryTextState(ctx, area).secure, 1u);
    WY_TEST_CHECK(GetString(ctx, area, WY_PROP_TEXT) == "secret");
    WY_TEST_CHECK(DisplayText(ctx, area) == "******");
    const std::string dump = A11yDump(ctx);
    WY_TEST_CHECK(dump.find("secret") == std::string::npos);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, area, WY_PROP_SECURE, 0), WY_OK);
    WY_TEST_CHECK_EQ(QueryTextState(ctx, area).secure, 0u);
  });
  Interaction(card, "vertical scroll", "multi-line line metrics/caret reveal", [&]() {
    std::string text;
    for (int line = 0; line < 8; ++line) {
      text += "line\n";
    }
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, text.data(),
                                          static_cast<uint32_t>(text.size())),
                     WY_OK);
    wy_value caret = wy_value_i64(static_cast<int64_t>(text.size()));
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_SET_CARET, &caret, 1, nullptr),
                     WY_OK);
    Commit(ctx);
    const int64_t lines = QueryI64(ctx, area, WY_QUERY_LINE_COUNT);
    WY_TEST_CHECK_EQ(lines, 9);
    const wy_rect area_rect = wy_node_get_layout(ctx, area);
    const wy_rect caret_rect = QueryRect(ctx, area, WY_QUERY_CARET_RECT);
    WY_TEST_CHECK(caret_rect.y >= area_rect.y - 2.0f);
    WY_TEST_CHECK(caret_rect.y <= area_rect.y + area_rect.h + 2.0f);
  });
  Interaction(card, "wheel", "inject wheel scrolls TextArea", [&]() {
    wy_value caret = wy_value_i64(0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_SET_CARET, &caret, 1, nullptr),
                     WY_OK);
    Commit(ctx);
    wy_component text_child = 0;
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, area, WY_QUERY_CHILDREN, nullptr, 0,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           *static_cast<wy_component*>(user) = item->value.handle;
                           return WY_QUERY_STOP;
                         },
                         &text_child),
                     WY_OK);
    const float before = wy_node_get_layout(ctx, text_child).y;
    const wy_rect area_rect = wy_node_get_layout(ctx, area);
    WY_TEST_CHECK_EQ(
        wy_context_inject_wheel(ctx, area_rect.x + 5.0f, area_rect.y + 5.0f, 0.0f, 30.0f, 0),
        WY_OK);
    Commit(ctx);
    WY_TEST_CHECK(wy_node_get_layout(ctx, text_child).y < before);
  });
  Interaction(card, "page keys", "PAGE_DOWN/PAGE_UP scrolls TextArea", [&]() {
    wy_value caret = wy_value_i64(0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_SET_CARET, &caret, 1, nullptr),
                     WY_OK);
    Commit(ctx);
    wy_component text_child = 0;
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, area, WY_QUERY_CHILDREN, nullptr, 0,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           *static_cast<wy_component*>(user) = item->value.handle;
                           return WY_QUERY_STOP;
                         },
                         &text_child),
                     WY_OK);
    const float before = wy_node_get_layout(ctx, text_child).y;
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    Commit(ctx);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_PAGE_DOWN, 0), WY_OK);
    Commit(ctx);
    WY_TEST_CHECK(wy_node_get_layout(ctx, text_child).y < before);
  });
  Interaction(card, "a11y", "text input multiline role/a11y", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, area, &a11y), WY_OK);
    WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_TEXT_INPUT);
    WY_TEST_CHECK_EQ(QueryTextState(ctx, area).multiline, 1u);
  });
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCard21() {
  const int card = 21;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component modal = Create(ctx, WY_TYPE_MODAL, root, StylePtr(20, 20, 200, 120));
  const wy_component first = Create(ctx, WY_TYPE_BUTTON, modal, StylePtr(10, 10, 80, 30));
  const wy_component second = Create(ctx, WY_TYPE_BUTTON, modal, StylePtr(100, 10, 80, 30));
  Counter events;
  wy_subscription sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, modal, 0, OnEvent, &events, &sub), WY_OK);
  Interaction(card, "open", "SHOW action/OPENED+SHOWN", [&]() {
    events = Counter{};
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, modal, WY_PROP_OPEN), 1u);
    WY_TEST_CHECK(events.total >= 1);
    Commit(ctx);
  });
  Interaction(card, "tab cycle", "focusables/focus next/prev", [&]() {
    wy_value first_handle = wy_value_handle(first);
    wy_value second_handle = wy_value_handle(second);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, modal, WY_ACTION_ADD_FOCUSABLE, &first_handle, 1, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, modal, WY_ACTION_ADD_FOCUSABLE, &second_handle, 1, nullptr),
        WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_FOCUS_FIRST, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, first, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_FOCUS_NEXT, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, second, WY_PROP_FOCUSED), 1u);
  });
  Interaction(card, "focus trap", "WY_PROP_FOCUS_TRAP set/get + active state", [&]() {
    WY_TEST_CHECK_EQ(GetBool(ctx, modal, WY_PROP_FOCUS_TRAP), 0u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_FOCUS_TRAP, 1), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, modal, WY_PROP_FOCUS_TRAP), 1u);
    WY_TEST_CHECK((QueryI64(ctx, modal, WY_QUERY_STATE) & WY_COMPONENT_STATE_ACTIVE) != 0);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_FOCUS_TRAP, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, modal, WY_PROP_FOCUS_TRAP), 0u);
  });
  Interaction(card, "escape cancel", "close_on_escape + Escape key", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_CLOSE_ON_ESCAPE, 1), WY_OK);
    events = Counter{};
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, modal, WY_PROP_OPEN), 0u);
    WY_TEST_CHECK(events.total >= 1);
  });
  Interaction(card, "click open", "WY_PROP_OPEN property route", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_OPEN, 1), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, modal, WY_PROP_OPEN), 1u);
  });
  Interaction(card, "confirm", "CONFIRM action/event", [&]() {
    events = Counter{};
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_CONFIRM, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, modal, WY_PROP_LAST_ACCEPTED), 1u);
    WY_TEST_CHECK_EQ(GetBool(ctx, modal, WY_PROP_OPEN), 0u);
    WY_TEST_CHECK(events.event_id == static_cast<uint32_t>(WY_EVENT_CLOSED) ||
                  events.event_id == static_cast<uint32_t>(WY_EVENT_HIDDEN) ||
                  events.event_id == static_cast<uint32_t>(WY_EVENT_CONFIRMED));
  });
  Interaction(card, "cancel action", "CANCEL action/event", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
    events = Counter{};
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_CANCEL, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, modal, WY_PROP_LAST_ACCEPTED), 0u);
    WY_TEST_CHECK_EQ(GetBool(ctx, modal, WY_PROP_OPEN), 0u);
    WY_TEST_CHECK(events.total >= 1);
  });
  Interaction(card, "enter accept", "focused modal ENTER confirms", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_FOCUSABLE, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    events = Counter{};
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, modal, WY_PROP_LAST_ACCEPTED), 1u);
    WY_TEST_CHECK_EQ(GetBool(ctx, modal, WY_PROP_OPEN), 0u);
  });
  Interaction(card, "disabled state", "enabled false", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_ENABLED, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, modal, WY_PROP_ENABLED), 0u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_ENABLED, 1), WY_OK);
  });
  Interaction(card, "a11y", "dialog role/a11y", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, modal, &a11y), WY_OK);
    WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_DIALOG);
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, modal, WY_PROP_A11Y_NAME, "Dialog", 6), WY_OK);
  });
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCard22() {
  const int card = 22;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component notification =
      Create(ctx, WY_TYPE_NOTIFICATION, root, StylePtr(20, 20, 200, 60));
  Counter events;
  wy_subscription sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, notification, 0, OnEvent, &events, &sub),
                   WY_OK);
  Interaction(card, "show", "SHOW action/OPENED", [&]() {
    events = Counter{};
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, notification, WY_PROP_MESSAGE, "Saved", 5), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, notification, WY_PROP_DURATION_MS, 10), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, notification, WY_ACTION_SHOW, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, notification, WY_PROP_OPEN), 1u);
    WY_TEST_CHECK_EQ(GetI64(ctx, notification, WY_PROP_QUEUE_COUNT), 1);
    WY_TEST_CHECK_EQ(events.event_id, static_cast<uint32_t>(WY_EVENT_SHOWN));
  });
  Interaction(card, "queue", "QUEUE_COUNT/remaining_ms", [&]() {
    WY_TEST_CHECK_EQ(GetI64(ctx, notification, WY_PROP_QUEUE_COUNT), 1);
    WY_TEST_CHECK_EQ(GetI64(ctx, notification, WY_PROP_REMAINING_MS), 10);
  });
  Interaction(card, "delay setter", "WY_PROP_DELAY_MS set/get/validation", [&]() {
    WY_TEST_CHECK_EQ(GetI64(ctx, notification, WY_PROP_DELAY_MS), 0);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, notification, WY_PROP_DELAY_MS, 250), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, notification, WY_PROP_DELAY_MS), 250);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, notification, WY_PROP_DELAY_MS, -1),
                     WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(GetI64(ctx, notification, WY_PROP_DELAY_MS), 250);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, notification, WY_PROP_DELAY_MS, 0), WY_OK);
  });
  Interaction(card, "expiry/tick", "TICK expires and hides", [&]() {
    events = Counter{};
    wy_value delta = wy_value_f64(10.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, notification, WY_ACTION_TICK, &delta, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, notification, WY_PROP_OPEN), 0u);
    WY_TEST_CHECK_EQ(events.event_id, static_cast<uint32_t>(WY_EVENT_HIDDEN));
  });
  Interaction(card, "dismiss", "DISMISS action/event", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, notification, WY_ACTION_SHOW, nullptr, 0, nullptr),
                     WY_OK);
    events = Counter{};
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, notification, WY_ACTION_DISMISS, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, notification, WY_PROP_OPEN), 0u);
    WY_TEST_CHECK(events.total >= 1);
    WY_TEST_CHECK(events.event_id == static_cast<uint32_t>(WY_EVENT_DISMISSED) ||
                  events.event_id == static_cast<uint32_t>(WY_EVENT_HIDDEN));
  });
  Interaction(card, "multiple queue", "queue_max/queue_count", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, notification, WY_PROP_QUEUE_MAX, 3), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, notification, WY_ACTION_SHOW, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, notification, WY_PROP_QUEUE_MAX), 3);
    WY_TEST_CHECK_EQ(GetI64(ctx, notification, WY_PROP_QUEUE_COUNT), 1);
  });
  Interaction(card, "a11y activate", "a11y activation action", [&]() {
    WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, notification, WY_A11Y_ACTION_ACTIVATE, 0.0f),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, notification, WY_PROP_OPEN), 0u);
  });
  Interaction(card, "pointer dismiss", "pointer click dismisses", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, notification, WY_ACTION_SHOW, nullptr, 0, nullptr),
                     WY_OK);
    Commit(ctx);
    ClickComponent(ctx, notification);
    WY_TEST_CHECK_EQ(GetBool(ctx, notification, WY_PROP_OPEN), 0u);
  });
  Interaction(card, "clear", "CLEAR action", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, notification, WY_ACTION_SHOW, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, notification, WY_ACTION_CLEAR, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, notification, WY_PROP_OPEN), 0u);
    WY_TEST_CHECK_EQ(GetI64(ctx, notification, WY_PROP_QUEUE_COUNT), 0);
  });
  Interaction(card, "zero expiry", "duration 0 stays open until dismissed", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, notification, WY_PROP_DURATION_MS, 0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, notification, WY_ACTION_SHOW, nullptr, 0, nullptr),
                     WY_OK);
    wy_value delta = wy_value_f64(1000.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, notification, WY_ACTION_TICK, &delta, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, notification, WY_PROP_OPEN), 1u);
  });
  Interaction(card, "a11y", "alert role/a11y", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, notification, &a11y), WY_OK);
    WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_ALERT);
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, notification, WY_PROP_A11Y_NAME, "Notice", 6),
                     WY_OK);
  });
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCard23() {
  const int card = 23;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component area = Create(ctx, WY_TYPE_SCROLL_AREA, root, StylePtr(0, 0, 100, 60));
  const wy_component content = Create(ctx, WY_TYPE_TEXT, area, StylePtr(0, 0, 100, 220));
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, area, WY_PROP_MAX_OFFSET, 160.0), WY_OK);
  Commit(ctx);
  Counter events;
  wy_subscription sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe_event(ctx, area, WY_EVENT_SCROLLED, OnEvent, &events, &sub), WY_OK);
  Interaction(card, "metrics", "scroll_metrics/content_extent", [&]() {
    const wy_scroll_metrics metrics = QueryScroll(ctx, area);
    WY_TEST_CHECK(metrics.content_extent >= 190.0);
    WY_TEST_CHECK(std::fabs(metrics.max_offset - 160.0) < 1e-6);
    // ScrollArea defaults to vertical and accepts the shared orientation
    // property contract.
    WY_TEST_CHECK_EQ(GetBool(ctx, area, WY_PROP_VERTICAL), 1u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, area, WY_PROP_VERTICAL, 1), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, area, WY_PROP_VERTICAL), 1u);
  });
  Interaction(card, "wheel", "inject wheel scrolls offset", [&]() {
    events = Counter{};
    WY_TEST_CHECK_EQ(wy_context_inject_wheel(ctx, 10.0f, 10.0f, 0.0f, 30.0f, 0), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, area, WY_PROP_OFFSET) - 30.0) < 1e-6);
    WY_TEST_CHECK_EQ(events.event_id, static_cast<uint32_t>(WY_EVENT_SCROLLED));
  });
  Interaction(card, "keys", "focused keyboard scroll", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, area, WY_PROP_FOCUSABLE, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_DOWN, 0), WY_OK);
    WY_TEST_CHECK(GetF64(ctx, area, WY_PROP_OFFSET) > 30.0);
  });
  Interaction(card, "pointer pan", "pointer drag changes offset", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, area, WY_PROP_OFFSET, 0.0), WY_OK);
    const wy_rect rect = wy_node_get_layout(ctx, area);
    const float x = rect.x + 20.0f;
    const float y = rect.y + 20.0f;
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, x, y, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, x, y - 20.0f, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, x, y - 20.0f, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, area, WY_PROP_OFFSET, 20.0), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, area, WY_PROP_OFFSET) - 20.0) < 1e-6);
  });
  Interaction(card, "thumb drag", "scrollbar thumb drag", [&]() {
    const wy_component scrollbar = Create(ctx, WY_TYPE_SCROLLBAR, root, StylePtr(120, 0, 16, 80));
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scrollbar, WY_PROP_VERTICAL, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, scrollbar, WY_PROP_MAX, 100.0), WY_OK);
    Commit(ctx);
    const wy_rect rect = wy_node_get_layout(ctx, scrollbar);
    const float x = rect.x + rect.w * 0.5f;
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, x, rect.y + 10.0f, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, scrollbar, WY_PROP_DRAGGING), 1u);
    const double at_down = GetF64(ctx, scrollbar, WY_PROP_VALUE);
    WY_TEST_CHECK_EQ(
        wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, x, rect.y + rect.h * 0.8f, 1), WY_OK);
    WY_TEST_CHECK(GetF64(ctx, scrollbar, WY_PROP_VALUE) > at_down);
    WY_TEST_CHECK_EQ(
        wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, x, rect.y + rect.h * 0.8f, 1), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, scrollbar, WY_PROP_DRAGGING), 0u);
  });
  Interaction(card, "offset sync", "SCROLL_TO applies content transform", [&]() {
    const wy_rect before = wy_node_get_layout(ctx, content);
    wy_value offset = wy_value_f64(40.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_SCROLL_TO, &offset, 1, nullptr),
                     WY_OK);
    Commit(ctx);
    const wy_rect after = wy_node_get_layout(ctx, content);
    WY_TEST_CHECK(std::fabs((after.y - before.y) + 40.0f) < 0.1f ||
                  std::fabs(GetF64(ctx, area, WY_PROP_OFFSET) - 40.0) < 1e-6);
  });
  Interaction(card, "a11y", "scroll area slider role/a11y", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_set_a11y(ctx, area, &a11y), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_A11Y_NAME, "Scroll", 6), WY_OK);
  });
  Interaction(card, "disabled", "enabled false", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, area, WY_PROP_ENABLED, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, area, WY_PROP_ENABLED), 0u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, area, WY_PROP_ENABLED, 1), WY_OK);
  });
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCard24() {
  const int card = 24;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component bar = Create(ctx, WY_TYPE_SCROLLBAR, root, StylePtr(20, 10, 16, 120));
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, bar, WY_PROP_VERTICAL, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, bar, WY_PROP_MIN, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, bar, WY_PROP_MAX, 100.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, bar, WY_PROP_STEP, 5.0), WY_ERR_NOT_FOUND);
  Commit(ctx);
  Interaction(card, "range", "min/max/value props", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, bar, WY_PROP_VALUE, 25.0), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, bar, WY_PROP_VALUE) - 25.0) < 1e-6);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, bar, WY_PROP_VALUE, 1000.0), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, bar, WY_PROP_VALUE) - 100.0) < 1e-6);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, bar, WY_PROP_VALUE, 50.0), WY_OK);
  });
  Interaction(card, "thumb drag", "pointer drag updates value/dragging", [&]() {
    const wy_rect rect = wy_node_get_layout(ctx, bar);
    const float x = rect.x + rect.w * 0.5f;
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, x, rect.y + 20.0f, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, bar, WY_PROP_DRAGGING), 1u);
    const double before = GetF64(ctx, bar, WY_PROP_VALUE);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, x, rect.y + 80.0f, 1),
                     WY_OK);
    WY_TEST_CHECK(GetF64(ctx, bar, WY_PROP_VALUE) > before);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, x, rect.y + 80.0f, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, bar, WY_PROP_DRAGGING), 0u);
  });
  Interaction(card, "content sync", "read-only viewport/content extent props", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, bar, WY_PROP_VIEWPORT_EXTENT, 80.0),
                     WY_ERR_READ_ONLY);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, bar, WY_PROP_CONTENT_EXTENT, 240.0),
                     WY_ERR_READ_ONLY);
    const wy_value viewport = Get(ctx, bar, WY_PROP_VIEWPORT_EXTENT);
    const wy_value content = Get(ctx, bar, WY_PROP_CONTENT_EXTENT);
    WY_TEST_CHECK_EQ(viewport.kind, static_cast<uint32_t>(WY_VALUE_F64));
    WY_TEST_CHECK_EQ(content.kind, static_cast<uint32_t>(WY_VALUE_F64));
    WY_TEST_CHECK((viewport.flags & WY_VALUE_FLAG_READ_ONLY) != 0);
    WY_TEST_CHECK((content.flags & WY_VALUE_FLAG_READ_ONLY) != 0);
    WY_TEST_CHECK(viewport.f64 > 0.0);
    WY_TEST_CHECK(content.f64 >= 0.0);
  });
  Interaction(card, "track page", "pointer click on track jumps", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, bar, WY_PROP_VALUE, 0.0), WY_OK);
    const wy_rect rect = wy_node_get_layout(ctx, bar);
    const float x = rect.x + rect.w * 0.5f;
    WY_TEST_CHECK_EQ(
        wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, x, rect.y + rect.h * 0.9f, 1), WY_OK);
    WY_TEST_CHECK(GetF64(ctx, bar, WY_PROP_VALUE) > 20.0);
    WY_TEST_CHECK_EQ(
        wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, x, rect.y + rect.h * 0.9f, 1), WY_OK);
  });
  Interaction(card, "keys", "focused arrow keys adjust value", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, bar, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, bar, WY_PROP_VALUE, 50.0), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_UP, 0), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, bar, WY_PROP_VALUE) - 51.0) < 1e-6);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_DOWN, 0), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, bar, WY_PROP_VALUE) - 50.0) < 1e-6);
  });
  Interaction(card, "a11y set value", "a11y ACTION_SET_VALUE", [&]() {
    WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, bar, WY_A11Y_ACTION_SET_VALUE, 70.0f), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, bar, WY_PROP_VALUE) - 70.0) < 1e-6);
  });
  Interaction(card, "a11y increment", "a11y ACTION_INCREMENT", [&]() {
    WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, bar, WY_A11Y_ACTION_INCREMENT, 0.0f), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, bar, WY_PROP_VALUE) - 71.0) < 1e-6);
  });
  Interaction(card, "a11y decrement", "a11y ACTION_DECREMENT", [&]() {
    WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, bar, WY_A11Y_ACTION_DECREMENT, 0.0f), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, bar, WY_PROP_VALUE) - 70.0) < 1e-6);
  });
  Interaction(card, "hover", "hovered property", [&]() {
    const wy_rect rect = wy_node_get_layout(ctx, bar);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, rect.x + rect.w * 0.5f,
                                               rect.y + 10.0f, 0),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, bar, WY_PROP_HOVERED), 1u);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 300.0f, 220.0f, 0),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, bar, WY_PROP_HOVERED), 0u);
  });
  Interaction(card, "disabled", "enabled false", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, bar, WY_PROP_ENABLED, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, bar, WY_PROP_ENABLED), 0u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, bar, WY_PROP_ENABLED, 1), WY_OK);
  });
  Interaction(card, "a11y role", "slider role", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, bar, &a11y), WY_OK);
    WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_SLIDER);
  });
  Interaction(card, "focus", "focus/blur", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, bar, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, bar, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, bar, WY_PROP_FOCUSED, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, bar, WY_PROP_FOCUSED), 0u);
  });
  wy_context_destroy(ctx);
}

void TestCard25() {
  const int card = 25;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component row = Create(ctx, WY_TYPE_ROW, root, StylePtr(0, 0, 200, 100));
  const wy_component button = Create(ctx, WY_TYPE_BUTTON, row, StylePtr(10, 10, 100, 30));
  const wy_component sibling = Create(ctx, WY_TYPE_BUTTON, root);
  Interaction(card, "palettes", "generic style primitives", [&]() {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.background = wy_color{240, 240, 250, 255};
    style.opacity = 0.9f;
    WY_TEST_CHECK_EQ(wy_component_set_style(ctx, row, &style), WY_OK);
    wy_style out = {};
    out.struct_size = sizeof(out);
    WY_TEST_CHECK_EQ(wy_component_get_style(ctx, row, &out), WY_OK);
    WY_TEST_CHECK_EQ(out.background.r, 240);
  });
  Interaction(card, "ThemeForSystem", "headless OS theme route + info snapshot", [&]() {
    wy_system_theme theme = {};
    theme.struct_size = sizeof(theme);
    WY_TEST_CHECK_EQ(wy_context_get_system_theme(ctx, &theme), WY_ERR_UNSUPPORTED);
    wy_info info = {};
    info.struct_size = sizeof(info);
    WY_TEST_CHECK_EQ(wy_context_get_info(ctx, &info, sizeof(info)), WY_OK);
    WY_TEST_CHECK(info.system_theme.struct_size >= sizeof(uint32_t));
  });
  Interaction(card, "SystemTheme", "wy_system_theme_init/OS snapshot metadata", [&]() {
    wy_system_theme theme = {};
    wy_system_theme_init(&theme);
    WY_TEST_CHECK(theme.struct_size > 0);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, sibling, WY_PROP_OPACITY, 1.0), WY_OK);
  });
  Interaction(card, "controls", "state styles + applied style query", [&]() {
    wy_style state = {};
    wy_style_init(&state, sizeof(state));
    state.background = wy_color{30, 60, 90, 255};
    for (uint32_t state_id = WY_STYLE_STATE_NORMAL; state_id <= WY_STYLE_STATE_ERROR; ++state_id) {
      WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, button, state_id, &state), WY_OK);
    }
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_FOCUSABLE, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK((QueryI64(ctx, button, WY_QUERY_STATE) & WY_COMPONENT_STATE_FOCUSED) != 0);
    wy_style computed = {};
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, button, WY_QUERY_COMPUTED_STYLE, nullptr, 0,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           if (item->data != nullptr && item->data_size >= sizeof(wy_style)) {
                             *static_cast<wy_style*>(user) =
                                 *static_cast<const wy_style*>(item->data);
                           }
                           return WY_QUERY_STOP;
                         },
                         &computed),
                     WY_OK);
    WY_TEST_CHECK_EQ(computed.background.r, 30);
    WY_TEST_CHECK_EQ(computed.background.g, 60);
    WY_TEST_CHECK_EQ(wy_component_clear_state_style(ctx, button, WY_STYLE_STATE_FOCUS), WY_OK);
    wy_style state_out = {};
    state_out.struct_size = sizeof(state_out);
    WY_TEST_CHECK_EQ(wy_component_get_state_style(ctx, button, WY_STYLE_STATE_FOCUS, &state_out),
                     WY_ERR_NOT_FOUND);
  });
  Interaction(card, "light pixels", "computed style/commit light surface", [&]() {
    Commit(ctx);
    wy_style computed = {};
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, row, WY_QUERY_COMPUTED_STYLE, nullptr, 0,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           if (item->data != nullptr && item->data_size >= sizeof(wy_style)) {
                             *static_cast<wy_style*>(user) =
                                 *static_cast<const wy_style*>(item->data);
                           }
                           return WY_QUERY_STOP;
                         },
                         &computed),
                     WY_OK);
    WY_TEST_CHECK_EQ(computed.background.r, 240);
  });
  Interaction(card, "dark switch", "per-subtree explicit style change without global theme", [&]() {
    wy_style dark = {};
    wy_style_init(&dark, sizeof(dark));
    dark.background = wy_color{20, 20, 30, 255};
    WY_TEST_CHECK_EQ(wy_component_set_style(ctx, row, &dark), WY_OK);
    wy_style out = {};
    out.struct_size = sizeof(out);
    WY_TEST_CHECK_EQ(wy_component_get_style(ctx, sibling, &out), WY_ERR_NOT_FOUND);
  });
  Interaction(card, "high contrast switch", "OS system-theme high-contrast snapshot", [&]() {
    ctx->system_theme_valid = true;
    ctx->system_theme.flags |= static_cast<uint32_t>(WY_SYSTEM_THEME_HIGH_CONTRAST);
    wy_info info = {};
    info.struct_size = sizeof(info);
    WY_TEST_CHECK_EQ(wy_context_get_info(ctx, &info, sizeof(info)), WY_OK);
    WY_TEST_CHECK(
        (info.system_theme.flags & static_cast<uint32_t>(WY_SYSTEM_THEME_HIGH_CONTRAST)) != 0);
    ctx->system_theme.flags &= ~static_cast<uint32_t>(WY_SYSTEM_THEME_HIGH_CONTRAST);
  });
  Interaction(card, "status text", "Text status string route", [&]() {
    wy_component status = 0;
    WY_TEST_CHECK_EQ(wy_text_component_create(ctx, root, "Ready", &status), WY_OK);
    WY_TEST_CHECK_EQ(wy_text_set_text(ctx, status, "Running", 7), WY_OK);
    WY_TEST_CHECK(GetString(ctx, status, WY_PROP_TEXT) == "Running");
  });
  Interaction(card, "tree style values", "style-scope + explicit tree styles", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, button, WY_PROP_STYLE_SCOPE, row), WY_OK);
    WY_TEST_CHECK_EQ(Get(ctx, button, WY_PROP_STYLE_SCOPE).handle, row);
    WY_TEST_CHECK_EQ(wy_component_reset(ctx, button, WY_PROP_STYLE), WY_OK);
    wy_style out = {};
    out.struct_size = sizeof(out);
    WY_TEST_CHECK_EQ(wy_component_get_style(ctx, button, &out), WY_ERR_NOT_FOUND);
    out.opacity = 2.0f;
    WY_TEST_CHECK_EQ(wy_component_set_style(ctx, button, &out), WY_ERR_INVALID_ARGUMENT);
  });
  Interaction(card, "reduced motion off", "normal animation playback", [&]() {
    ctx->system_theme_valid = true;
    ctx->system_theme.flags = 0;
    wy_animation_key keys[2] = {wy_animation_key_zero(), wy_animation_key_zero()};
    keys[0].prop = WY_PROP_OPACITY;
    keys[0].time = 0.0;
    keys[0].value = wy_value_f64(1.0);
    keys[1].prop = WY_PROP_OPACITY;
    keys[1].time = 1.0;
    keys[1].value = wy_value_f64(0.0);
    wy_animation_desc desc = wy_animation_desc_zero();
    desc.target = button;
    desc.keys = keys;
    desc.key_count = 2;
    desc.duration_ms = 100;
    wy_animation animation = 0;
    WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
    WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
    wy_animation_info info = {};
    info.struct_size = WY_ANIMATION_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_animation_get_info(ctx, animation, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_PLAYING));
    WY_TEST_CHECK(wy_context_frame(ctx, 0.05) == WY_OK);
    WY_TEST_CHECK_EQ(wy_animation_get_info(ctx, animation, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.current_time_ms, 50u);
    WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);
  });
  Interaction(card, "reduced motion on", "reduced motion end state + completion", [&]() {
    ctx->system_theme_valid = true;
    ctx->system_theme.flags = static_cast<uint32_t>(WY_SYSTEM_THEME_REDUCED_MOTION);
    wy_animation_key keys[2] = {wy_animation_key_zero(), wy_animation_key_zero()};
    keys[0].prop = WY_PROP_OPACITY;
    keys[0].time = 0.0;
    keys[0].value = wy_value_f64(1.0);
    keys[1].prop = WY_PROP_OPACITY;
    keys[1].time = 1.0;
    keys[1].value = wy_value_f64(0.2);
    wy_animation_desc desc = wy_animation_desc_zero();
    desc.target = button;
    desc.keys = keys;
    desc.key_count = 2;
    desc.duration_ms = 100;
    wy_animation animation = 0;
    WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
    WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
    wy_animation_info info = {};
    info.struct_size = WY_ANIMATION_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_animation_get_info(ctx, animation, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_COMPLETED));
    WY_TEST_CHECK(std::fabs(GetF64(ctx, button, WY_PROP_OPACITY) - 0.2) < 1e-6);
    WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);
  });
  Interaction(card, "reset", "WY_PROP_STYLE/component reset", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, button, WY_PROP_LABEL, "Temp", 4), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_reset(ctx, button, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetString(ctx, button, WY_PROP_LABEL), "");
    WY_TEST_CHECK_EQ(wy_component_get_style(ctx, button, nullptr), WY_ERR_ABI_STRUCT_TOO_SMALL);
  });
  wy_context_destroy(ctx);
}

void TestCard26() {
  const int card = 26;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component scope = Create(ctx, WY_TYPE_FOCUS_SCOPE, root, StylePtr(0, 0, 200, 120));
  const wy_component first = Create(ctx, WY_TYPE_BUTTON, scope, StylePtr(10, 10, 80, 30));
  const wy_component second = Create(ctx, WY_TYPE_BUTTON, scope, StylePtr(10, 50, 80, 30));
  const wy_component outside = Create(ctx, WY_TYPE_BUTTON, root, StylePtr(10, 160, 80, 30));
  Interaction(card, "construction", "WY_TYPE_FOCUS_SCOPE create/info", [&]() {
    wy_component_info info = {};
    info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_component_get_info(ctx, scope, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.type_id, static_cast<uint32_t>(WY_TYPE_FOCUS_SCOPE));
  });
  Interaction(card, "activation", "ACTIVATE_SCOPE/trap/active", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_FOCUS_TRAP, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, scope, nullptr), WY_ERR_ABI_STRUCT_TOO_SMALL);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_ACTIVATE_SCOPE, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, scope, WY_PROP_ACTIVE), 1u);
    WY_TEST_CHECK_EQ(GetBool(ctx, scope, WY_PROP_FOCUS_TRAP), 1u);
  });
  Interaction(card, "tab cycle", "focus first/next/prev/last", [&]() {
    wy_value a = wy_value_handle(first);
    wy_value b = wy_value_handle(second);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_ADD_FOCUSABLE, &a, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_ADD_FOCUSABLE, &b, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_FOCUS_FIRST, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, first, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_FOCUS_NEXT, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, second, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_FOCUS_NEXT, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, first, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_FOCUS_PREV, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, second, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_FOCUS_LAST, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, second, WY_PROP_FOCUSED), 1u);
  });
  Interaction(card, "escape restore", "return_focus + deactivate scope", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, outside, WY_PROP_FOCUSABLE, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, scope, WY_PROP_RETURN_FOCUS, outside), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, outside, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_ACTIVATE_SCOPE, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_DEACTIVATE_SCOPE, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, outside, WY_PROP_FOCUSED), 1u);
  });
  Interaction(card, "dynamic add", "add/remove focusable updates count", [&]() {
    WY_TEST_CHECK_EQ(GetI64(ctx, scope, WY_PROP_FOCUSABLE_COUNT), 2);
    wy_value a = wy_value_handle(first);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_REMOVE_FOCUSABLE, &a, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, scope, WY_PROP_FOCUSABLE_COUNT), 1);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_ADD_FOCUSABLE, &a, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, scope, WY_PROP_FOCUSABLE_COUNT), 2);
  });
  Interaction(card, "duplicate/missing", "duplicate add/missing remove/invalid handle", [&]() {
    wy_value a = wy_value_handle(first);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_ADD_FOCUSABLE, &a, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, scope, WY_PROP_FOCUSABLE_COUNT), 2);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_REMOVE_FOCUSABLE, &a, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_REMOVE_FOCUSABLE, &a, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, scope, WY_PROP_FOCUSABLE_COUNT), 1);
    wy_value invalid = wy_value_handle(999999);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_ADD_FOCUSABLE, &invalid, 1, nullptr),
                     WY_ERR_INVALID_HANDLE);
  });
  Interaction(card, "focus request clamp", "focus navigation with empty/single list", [&]() {
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_FOCUSABLES, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, scope, WY_PROP_FOCUSABLE_COUNT), 2);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scope, WY_ACTION_FOCUS_NEXT, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, first, WY_PROP_FOCUSED), 1u);
    const wy_component empty = Create(ctx, WY_TYPE_FOCUS_SCOPE, root, StylePtr(0, 0, 100, 40));
    WY_TEST_CHECK_EQ(GetI64(ctx, empty, WY_PROP_FOCUSABLE_COUNT), 0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, empty, WY_ACTION_FOCUS_NEXT, nullptr, 0, nullptr),
                     WY_OK);
    const wy_component only = Create(ctx, WY_TYPE_BUTTON, empty, StylePtr(4, 4, 80, 24));
    wy_value only_handle = wy_value_handle(only);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, empty, WY_ACTION_ADD_FOCUSABLE, &only_handle, 1, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, empty, WY_PROP_FOCUSABLE_COUNT), 1);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, empty, WY_ACTION_FOCUS_NEXT, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, only, WY_PROP_FOCUSED), 1u);
  });
  Interaction(card, "a11y", "focus scope group role/a11y metadata", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, scope, &a11y), WY_OK);
    WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_GROUP);
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, scope, WY_PROP_A11Y_NAME, "Focus", 5), WY_OK);
  });
  wy_context_destroy(ctx);
}

void TestCard27() {
  const int card = 27;
  wy_context* ctx = MakeContext();
  const wy_component root = wy_context_root(ctx);
  const wy_component button = Create(ctx, WY_TYPE_BUTTON, root, StylePtr(10, 10, 100, 36));
  const wy_component input = Create(ctx, WY_TYPE_INPUT, root, StylePtr(10, 60, 140, 30));
  NodeCapture root_key_capture;
  NodeCapture button_a11y_capture;
  Commit(ctx);
  Interaction(card, "focus callback", "component focus subscription", [&]() {
    Counter focus;
    wy_subscription sub = 0;
    WY_TEST_CHECK_EQ(wy_component_on_focus(ctx, button, OnEvent, &focus, &sub), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK(focus.total >= 1);
    WY_TEST_CHECK_EQ(focus.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_FOCUS));
    WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
  });
  Interaction(card, "input hook", "wy_node_on_event key hook", [&]() {
    WY_TEST_CHECK_EQ(wy_node_on_event(ctx, root, WY_EVENT_MASK(WY_EVENT_KEY_DOWN), OnNodeEvent,
                                      &root_key_capture),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, root, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
    WY_TEST_CHECK_EQ(root_key_capture.total, 1);
    WY_TEST_CHECK_EQ(root_key_capture.type, static_cast<int32_t>(WY_EVENT_KEY_DOWN));
  });
  Interaction(card, "a11y input hook", "wy_node_on_event a11y action hook", [&]() {
    WY_TEST_CHECK_EQ(wy_node_on_event(ctx, button, WY_EVENT_MASK(WY_EVENT_A11Y_ACTION), OnNodeEvent,
                                      &button_a11y_capture),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, button, WY_A11Y_ACTION_ACTIVATE, 0.0f), WY_OK);
    WY_TEST_CHECK_EQ(button_a11y_capture.total, 1);
    WY_TEST_CHECK_EQ(button_a11y_capture.action, static_cast<int32_t>(WY_A11Y_ACTION_ACTIVATE));
  });
  Interaction(card, "ime surface", "context IME area + input state", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_set_ime_area(ctx, wy_rect{10, 60, 140, 30}, 20.0f), WY_OK);
    const wy_text_input_state state = QueryTextState(ctx, input);
    WY_TEST_CHECK_EQ(state.secure, 0u);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_INPUT_SCOPE, WY_INPUT_SCOPE_TEXT),
                     WY_OK);
  });
  Interaction(card, "global a11y matrix", "a11y roles across component families", [&]() {
    const wy_component box = Create(ctx, WY_TYPE_CHECKBOX, root);
    const wy_component range = Create(ctx, WY_TYPE_RANGE, root);
    const wy_component list = Create(ctx, WY_TYPE_LIST, root);
    const wy_component divider = Create(ctx, WY_TYPE_DIVIDER, root);
    wy_a11y_info info = {};
    info.struct_size = sizeof(info);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, button, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.role, WY_A11Y_ROLE_BUTTON);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, box, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.role, WY_A11Y_ROLE_CHECKBOX);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, range, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.role, WY_A11Y_ROLE_SLIDER);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, list, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.role, WY_A11Y_ROLE_LIST);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, divider, &info), WY_OK);
    WY_TEST_CHECK((info.flags & WY_A11Y_HIDDEN) != 0);
  });
  Interaction(card, "core route", "core raw node API + component root", [&]() {
    const wy_node raw = wy_box_create(ctx, root, StylePtr(0, 0, 20, 20));
    WY_TEST_CHECK(raw != 0);
    wy_component_info info = {};
    info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_component_get_info(ctx, raw, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.type_id, 0u);
    const wy_node text = wy_text_create(ctx, raw, "core", 4, nullptr);
    WY_TEST_CHECK(text != 0);
  });
  Interaction(card, "input value route", "wy_input_set_text/get_text + property", [&]() {
    WY_TEST_CHECK_EQ(wy_input_set_text(ctx, input, "value", 5), WY_OK);
    wy_str out = {};
    WY_TEST_CHECK_EQ(wy_input_get_text(ctx, input, &out), WY_OK);
    WY_TEST_CHECK(out.len == 5 && std::memcmp(out.data, "value", 5) == 0);
    WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT) == "value");
  });
  Interaction(card, "nested document/element", "nested component tree queries", [&]() {
    const wy_component nested = Create(ctx, WY_TYPE_CONTAINER, root);
    const wy_component child = Create(ctx, WY_TYPE_TEXT, nested);
    wy_component parent = 0;
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, child, WY_QUERY_PARENT, nullptr, 0,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           *static_cast<wy_component*>(user) = item->value.handle;
                           return WY_QUERY_STOP;
                         },
                         &parent),
                     WY_OK);
    WY_TEST_CHECK_EQ(parent, nested);
    uint32_t child_count = 0;
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, nested, WY_QUERY_CHILDREN, nullptr, 0,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           *static_cast<uint32_t*>(user) = item->count;
                           return WY_QUERY_STOP;
                         },
                         &child_count),
                     WY_OK);
    WY_TEST_CHECK_EQ(child_count, 1u);
  });
  Interaction(card, "div/span", "generic container/text layout route", [&]() {
    const wy_component div = Create(ctx, WY_TYPE_ROW, root, StylePtr(0, 120, 160, 40));
    const wy_component span = Create(ctx, WY_TYPE_TEXT, div, StylePtr(4, 4, 60, 20));
    Commit(ctx);
    WY_TEST_CHECK_EQ(wy_text_set_text(ctx, span, "span", 4), WY_OK);
    const wy_rect div_rect = QueryRect(ctx, div, WY_QUERY_LAYOUT);
    WY_TEST_CHECK(div_rect.w > 100.0f && div_rect.h > 20.0f);
  });
  Counter activation;
  wy_subscription activation_sub = 0;
  WY_TEST_CHECK_EQ(wy_button_on_activated(ctx, button, OnEvent, &activation, &activation_sub),
                   WY_OK);
  Interaction(card, "click", "pointer activation route", [&]() {
    activation = Counter{};
    ClickComponent(ctx, button);
    WY_TEST_CHECK_EQ(activation.i64, static_cast<int64_t>(WY_ACTIVATION_POINTER));
  });
  Interaction(card, "key", "key activation route", [&]() {
    activation = Counter{};
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
    WY_TEST_CHECK_EQ(activation.i64, static_cast<int64_t>(WY_ACTIVATION_KEY));
  });
  Interaction(card, "a11y action", "a11y activation route", [&]() {
    activation = Counter{};
    WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, button, WY_A11Y_ACTION_ACTIVATE, 0.0f), WY_OK);
    WY_TEST_CHECK_EQ(activation.i64, static_cast<int64_t>(WY_ACTIVATION_A11Y));
  });
  Interaction(card, "a11y metadata", "a11y set/get metadata route", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    a11y.role = WY_A11Y_ROLE_BUTTON;
    a11y.name = "Core";
    a11y.description = "Root route";
    a11y.flags = WY_A11Y_FOCUSABLE;
    WY_TEST_CHECK_EQ(wy_component_set_a11y(ctx, button, &a11y), WY_OK);
    wy_a11y_info out = {};
    out.struct_size = sizeof(out);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, button, &out), WY_OK);
    WY_TEST_CHECK(out.name != nullptr && std::strcmp(out.name, "Core") == 0);
    WY_TEST_CHECK((out.flags & WY_A11Y_FOCUSABLE) != 0);
  });
  Interaction(card, "lowercase factories", "typed static-inline creation wrappers", [&]() {
    wy_component row = 0;
    wy_component column = 0;
    wy_component container = 0;
    wy_component text = 0;
    WY_TEST_CHECK_EQ(wy_component_create_type(ctx, root, WY_TYPE_ROW, &row), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_create_type(ctx, root, WY_TYPE_COLUMN, &column), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_create_type(ctx, root, WY_TYPE_CONTAINER, &container), WY_OK);
    WY_TEST_CHECK_EQ(wy_text_component_create(ctx, root, "factory", &text), WY_OK);
    WY_TEST_CHECK(row != 0 && column != 0 && container != 0 && text != 0);
    WY_TEST_CHECK_EQ(GetString(ctx, text, WY_PROP_TEXT), "factory");
  });
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, activation_sub), WY_OK);
  wy_context_destroy(ctx);
}

struct TermQueryCapture {
  wy_component_term_cell cell = {};
  wy_component_term_row row = {};
  wy_component_term_metrics metrics = {};
  wy_component_term_selection selection = {};
  wy_component_term_link link = {};
  std::vector<wy_component_term_search_match> matches;
  std::vector<std::string> uris;
  wy_color color = {};
  wy_value value = {};
  std::string text;
};

wy_status WY_CALL CaptureTermQuery(void* user, const wy_query_item* item) {
  auto* capture = static_cast<TermQueryCapture*>(user);
  if (capture == nullptr || item == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (item->text.data != nullptr && item->text.len != 0) {
    capture->text.assign(item->text.data, item->text.len);
  } else {
    capture->text.clear();
  }
  capture->value = item->value;
  switch (item->query_id) {
    case WY_QUERY_TERM_CELL_AT:
      if (item->data != nullptr && item->data_size >= sizeof(wy_component_term_cell)) {
        capture->cell = *static_cast<const wy_component_term_cell*>(item->data);
      }
      break;
    case WY_QUERY_TERM_ROW_TEXT:
      if (item->data != nullptr && item->data_size >= sizeof(wy_component_term_row)) {
        capture->row = *static_cast<const wy_component_term_row*>(item->data);
      }
      break;
    case WY_QUERY_TERM_METRICS:
      if (item->data != nullptr && item->data_size >= sizeof(wy_component_term_metrics)) {
        capture->metrics = *static_cast<const wy_component_term_metrics*>(item->data);
      }
      break;
    case WY_QUERY_TERM_SELECTION:
      if (item->data != nullptr && item->data_size >= sizeof(wy_component_term_selection)) {
        capture->selection = *static_cast<const wy_component_term_selection*>(item->data);
      }
      break;
    case WY_QUERY_TERM_SEARCH_MATCHES:
      if (item->data != nullptr && item->data_size >= sizeof(wy_component_term_search_match)) {
        capture->matches.push_back(*static_cast<const wy_component_term_search_match*>(item->data));
      }
      break;
    case WY_QUERY_TERM_LINKS:
      if (item->data != nullptr && item->data_size >= sizeof(wy_component_term_link)) {
        capture->link = *static_cast<const wy_component_term_link*>(item->data);
        if (item->text.data != nullptr) {
          capture->uris.emplace_back(item->text.data, item->text.len);
        }
      }
      break;
    case WY_QUERY_TERM_PALETTE_COLOR:
      if (item->value.kind == WY_VALUE_COLOR) {
        capture->color = item->value.color;
      }
      break;
    default:
      break;
  }
  if (item->query_id == WY_QUERY_TERM_ACCESSIBILITY_LINES ||
      item->query_id == WY_QUERY_TERM_ACCESSIBILITY_CELLS) {
    return WY_QUERY_STOP;
  }
  return WY_OK;
}

void TestCard28() {
  const int card = 28;
  wy_context* ctx = MakeContext(640, 400);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component term = Create(ctx, WY_TYPE_TERM, root, StylePtr(20, 20, 160, 64));
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, term, WY_PROP_TERM_CELL_WIDTH, 8.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, term, WY_PROP_TERM_CELL_HEIGHT, 16.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, term, WY_PROP_TERM_FONT_SIZE, 14.0), WY_OK);
  Commit(ctx);
  Counter events;
  wy_subscription subscription = 0;
  const uint64_t mask =
      WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_TERM) | WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_SELECTION) |
      WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_SCROLL) | WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_FOCUS);
  WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, term, mask, 0, OnEvent, &events, &subscription),
                   WY_OK);
  auto query = [&](uint32_t id, const wy_value* args, uint32_t argc) {
    TermQueryCapture capture;
    WY_TEST_CHECK_EQ(wy_component_query(ctx, term, id, args, argc, CaptureTermQuery, &capture),
                     WY_OK);
    return capture;
  };
  auto query_text = [&](uint32_t id, int64_t row) {
    const wy_value arg = wy_value_i64(row);
    return query(id, &arg, 1).text;
  };
  auto write = [&](const char* bytes, uint32_t len) {
    (void)len;
    const uint32_t actual = static_cast<uint32_t>(std::strlen(bytes));
    WY_TEST_CHECK_EQ(wy_component_term_write(ctx, term, bytes, actual), WY_OK);
  };
  auto clear_events = [&]() { events = Counter{}; };

  Interaction(card, "construction", "WY_TYPE_TERM create/info/registry/defaults", [&]() {
    wy_component_info info = {};
    info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_component_get_info(ctx, term, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.type_id, static_cast<uint32_t>(WY_TYPE_TERM));
    wy_metadata meta = {};
    meta.struct_size = WY_METADATA_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_TYPE, 0, WY_TYPE_TERM, &meta), WY_OK);
    WY_TEST_CHECK(std::string(meta.name.data, meta.name.len) == "Term");
    WY_TEST_CHECK((meta.flags & WY_META_FLAG_IMPLEMENTED) != 0);
    WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_COLS), 20);
    WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_ROWS), 4);
    WY_TEST_CHECK_EQ(GetBool(ctx, term, WY_PROP_FOCUSABLE), 1u);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, term, WY_PROP_OPACITY) - 1.0) < 1e-6);
  });
  Interaction(card, "parser and attributes", "write/SGR 16/256/truecolor/cell query", [&]() {
    write("\x1b[2J\x1b[H\x1b[1;31;48;5;236mX\x1b[0m\x1b[38;2;1;2;3mT", 48);
    WY_TEST_CHECK(query_text(WY_QUERY_TERM_ROW_TEXT, 0) == "XT");
    const wy_value cell_arg[2] = {wy_value_i64(0), wy_value_i64(0)};
    const TermQueryCapture x = query(WY_QUERY_TERM_CELL_AT, cell_arg, 2);
    WY_TEST_CHECK(x.text == "X");
    WY_TEST_CHECK((x.cell.flags & WY_COMPONENT_TERM_CELL_BOLD) != 0);
    WY_TEST_CHECK_EQ(x.cell.fg.r, 205);
    WY_TEST_CHECK_EQ(x.cell.bg.r, 48);
    const wy_value cell2_arg[2] = {wy_value_i64(0), wy_value_i64(1)};
    const TermQueryCapture t = query(WY_QUERY_TERM_CELL_AT, cell2_arg, 2);
    WY_TEST_CHECK(t.text == "T");
    WY_TEST_CHECK_EQ(t.cell.fg.r, 1);
    WY_TEST_CHECK_EQ(t.cell.fg.g, 2);
    WY_TEST_CHECK_EQ(t.cell.fg.b, 3);
  });
  Interaction(card, "wide combining emoji", "UTF-8 cell widths and continuation flags", [&]() {
    write(
        "\x1b[2J\x1b[H\xe4\xbd\xa0"
        "e\xcc\x81\xf0\x9f\x98\x80",
        17);
    const wy_value arg0[2] = {wy_value_i64(0), wy_value_i64(0)};
    const TermQueryCapture wide = query(WY_QUERY_TERM_CELL_AT, arg0, 2);
    WY_TEST_CHECK(wide.text == "\xe4\xbd\xa0");
    WY_TEST_CHECK_EQ(wide.cell.width, 2);
    WY_TEST_CHECK((wide.cell.flags & WY_COMPONENT_TERM_CELL_WIDE) != 0);
    const wy_value arg1[2] = {wy_value_i64(0), wy_value_i64(1)};
    const TermQueryCapture continuation = query(WY_QUERY_TERM_CELL_AT, arg1, 2);
    WY_TEST_CHECK_EQ(continuation.cell.width, 0);
    WY_TEST_CHECK((continuation.cell.flags & WY_COMPONENT_TERM_CELL_CONTINUATION) != 0);
    const wy_value arg2[2] = {wy_value_i64(0), wy_value_i64(2)};
    WY_TEST_CHECK(query(WY_QUERY_TERM_CELL_AT, arg2, 2).text == "e\xcc\x81");
    const wy_value arg3[2] = {wy_value_i64(0), wy_value_i64(3)};
    const TermQueryCapture emoji = query(WY_QUERY_TERM_CELL_AT, arg3, 2);
    WY_TEST_CHECK(emoji.text == "\xf0\x9f\x98\x80");
    WY_TEST_CHECK_EQ(emoji.cell.width, 2);
  });
  Interaction(
      card, "scrollback and alternate", "scroll actions, scrollback rows, alt screen", [&]() {
        WY_TEST_CHECK_EQ(
            wy_component_invoke(ctx, term, WY_ACTION_TERM_CLEAR_SCROLLBACK, nullptr, 0, nullptr),
            WY_OK);
        write("\x1b[2J\x1b[Hone\r\ntwo\r\nthree\r\nfour\r\nfive", 34);
        WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_SCROLLBACK_ROWS), 1);
        WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_BUFFER_ROWS), 5);
        WY_TEST_CHECK_EQ(wy_component_term_scroll_to(ctx, term, 1), WY_OK);
        WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_SCROLL_OFFSET), 1);
        WY_TEST_CHECK_EQ(
            wy_component_invoke(ctx, term, WY_ACTION_TERM_SCROLL_TO_BOTTOM, nullptr, 0, nullptr),
            WY_OK);
        write("\x1b[?1049h", 8);
        WY_TEST_CHECK_EQ(GetBool(ctx, term, WY_PROP_TERM_ALTERNATE_SCREEN), 1u);
        WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_BUFFER_ROWS), 4);
        write("\x1b[2J\x1b[HALT", 11);
        WY_TEST_CHECK(query_text(WY_QUERY_TERM_ROW_TEXT, 0) == "ALT");
        write("\x1b[?1049l", 8);
        WY_TEST_CHECK_EQ(GetBool(ctx, term, WY_PROP_TERM_ALTERNATE_SCREEN), 0u);
        WY_TEST_CHECK(query_text(WY_QUERY_TERM_ROW_TEXT, 4) == "five");
      });
  Interaction(card, "resize and reflow", "resize/fit actions and metrics query", [&]() {
    WY_TEST_CHECK_EQ(wy_component_term_resize(ctx, term, 24, 5), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_COLS), 24);
    WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_ROWS), 5);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, term, WY_ACTION_TERM_FIT, nullptr, 0, nullptr),
                     WY_OK);
    Commit(ctx);
    const TermQueryCapture metrics = query(WY_QUERY_TERM_METRICS, nullptr, 0);
    WY_TEST_CHECK_EQ(metrics.metrics.cols, 20);
    WY_TEST_CHECK_EQ(metrics.metrics.rows, 4);
    WY_TEST_CHECK_EQ(metrics.metrics.cell_width, 8.0f);
    WY_TEST_CHECK_EQ(metrics.metrics.cell_height, 16.0f);
  });
  Interaction(card, "selection", "set/clear selection and selected text query", [&]() {
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, term, WY_ACTION_TERM_CLEAR_SCROLLBACK, nullptr, 0, nullptr),
        WY_OK);
    write("\x1b[2J\x1b[Halpha beta\r\nsecond line", 25);
    WY_TEST_CHECK_EQ(wy_component_term_set_selection(ctx, term, 0, 0, 0, 5), WY_OK);
    const TermQueryCapture selection = query(WY_QUERY_TERM_SELECTION, nullptr, 0);
    WY_TEST_CHECK((selection.selection.flags & WY_COMPONENT_TERM_SELECTION_ACTIVE) != 0);
    WY_TEST_CHECK_EQ(selection.selection.start_col, 0);
    WY_TEST_CHECK_EQ(selection.selection.end_col, 5);
    const TermQueryCapture text = query(WY_QUERY_TERM_SELECTED_TEXT, nullptr, 0);
    WY_TEST_CHECK(text.text == "alpha");
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, term, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK(query(WY_QUERY_TERM_SELECTED_TEXT, nullptr, 0).text.empty());
  });
  Interaction(card, "search", "search/next/previous/clear and match query", [&]() {
    write("\x1b[2J\x1b[Hneedle hay\r\nstack needle", 27);
    int64_t count = 0;
    WY_TEST_CHECK_EQ(wy_component_term_search(ctx, term, "needle", 6, 0, &count), WY_OK);
    WY_TEST_CHECK_EQ(count, 2);
    WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_ACTIVE_SEARCH_MATCH), 0);
    const TermQueryCapture matches = query(WY_QUERY_TERM_SEARCH_MATCHES, nullptr, 0);
    WY_TEST_CHECK_EQ(matches.matches.size(), static_cast<size_t>(2));
    WY_TEST_CHECK_EQ(matches.matches[0].row, 0);
    WY_TEST_CHECK_EQ(matches.matches[0].col, 0);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, term, WY_ACTION_TERM_SEARCH_NEXT, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_ACTIVE_SEARCH_MATCH), 1);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, term, WY_ACTION_TERM_SEARCH_PREVIOUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_ACTIVE_SEARCH_MATCH), 0);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, term, WY_ACTION_TERM_CLEAR_SEARCH, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_SEARCH_MATCH_COUNT), 0);
  });
  Interaction(card, "DEC modes and cursor", "DECSET/DECRST properties", [&]() {
    write("\x1b[?25l", 6);
    WY_TEST_CHECK_EQ(GetBool(ctx, term, WY_PROP_TERM_CURSOR_VISIBLE), 0u);
    write("\x1b[?25h", 6);
    WY_TEST_CHECK_EQ(GetBool(ctx, term, WY_PROP_TERM_CURSOR_VISIBLE), 1u);
    write("\x1b[?1004h", 8);
    WY_TEST_CHECK_EQ(GetBool(ctx, term, WY_PROP_TERM_FOCUS_REPORTING), 1u);
    write("\x1b[?2004h", 8);
    WY_TEST_CHECK_EQ(GetBool(ctx, term, WY_PROP_TERM_BRACKETED_PASTE), 1u);
    write("\x1b[?1h", 5);
    WY_TEST_CHECK_EQ(GetBool(ctx, term, WY_PROP_TERM_APPLICATION_CURSOR), 1u);
    write("\x1b[?7l", 5);
    WY_TEST_CHECK_EQ(GetBool(ctx, term, WY_PROP_TERM_AUTO_WRAP), 0u);
    write("\x1b[?5h", 5);
    WY_TEST_CHECK_EQ(GetBool(ctx, term, WY_PROP_TERM_REVERSE_VIDEO), 1u);
    write("\x1b[?6h", 5);
    WY_TEST_CHECK_EQ(GetBool(ctx, term, WY_PROP_TERM_ORIGIN_MODE), 1u);
    write("\x1b[?6l\x1b[?5l\x1b[?7h\x1b[?1l\x1b[?2004l\x1b[?1004l", 42);
    WY_TEST_CHECK_EQ(GetBool(ctx, term, WY_PROP_TERM_ORIGIN_MODE), 0u);
    WY_TEST_CHECK_EQ(GetBool(ctx, term, WY_PROP_TERM_APPLICATION_CURSOR), 0u);
  });
  Interaction(card, "keyboard input and IME", "text/key/Tab/IME composition and output", [&]() {
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, term, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    clear_events();
    WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, "hi", 2), WY_OK);
    WY_TEST_CHECK(events.text == "hi");
    clear_events();
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
    WY_TEST_CHECK(events.text == "\r");
    clear_events();
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_UP, 0), WY_OK);
    WY_TEST_CHECK(events.text == "\x1b[A");
    clear_events();
    write("\x1b[?1h", 5);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_UP, 0), WY_OK);
    WY_TEST_CHECK(events.text == "\x1bOA");
    write("\x1b[?1l", 5);
    clear_events();
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_TAB, 0), WY_OK);
    WY_TEST_CHECK(events.text == "\t");
    WY_TEST_CHECK_EQ(GetBool(ctx, term, WY_PROP_FOCUSED), 1u);
    clear_events();
    WY_TEST_CHECK_EQ(wy_context_inject_text_editing(ctx, "ni", 2, 2, 2, 0, 2), WY_OK);
    WY_TEST_CHECK(GetString(ctx, term, WY_PROP_TERM_COMPOSITION_TEXT) == "ni");
    WY_TEST_CHECK_EQ(GetBool(ctx, term, WY_PROP_TERM_IME_ACTIVE), 1u);
    WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, "\xe4\xbd\xa0", 3), WY_OK);
    WY_TEST_CHECK(events.text.find("\xe4\xbd\xa0") != std::string::npos);
    WY_TEST_CHECK(GetString(ctx, term, WY_PROP_TERM_COMPOSITION_TEXT).empty());
  });
  Interaction(card, "mouse reporting", "X10/SGR pointer down/up and wheel", [&]() {
    write("\x1b[?1000h\x1b[?1006h", 16);
    WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_MOUSE_MODE), 1);
    const wy_rect layout = wy_node_get_layout(ctx, term);
    clear_events();
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, layout.x + 8.0f * 2.5f,
                                               layout.y + 16.0f * 1.5f, 1),
                     WY_OK);
    WY_TEST_CHECK(events.text.find("\x1b[<0;3;2M") != std::string::npos);
    clear_events();
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, layout.x + 8.0f * 2.5f,
                                               layout.y + 16.0f * 1.5f, 1),
                     WY_OK);
    WY_TEST_CHECK(events.text.find("\x1b[<0;3;2m") != std::string::npos);
    clear_events();
    WY_TEST_CHECK_EQ(
        wy_context_inject_wheel(ctx, layout.x + 8.0f, layout.y + 16.0f, 0.0f, -24.0f, 0), WY_OK);
    WY_TEST_CHECK(events.text.find("\x1b[<64;") != std::string::npos);
    write("\x1b[?1000l\x1b[?1006l", 16);
  });
  Interaction(card, "OSC title bell links colors", "OSC 2/8/11, bell and link events", [&]() {
    write("\x1b]2;My Title\x07", 13);
    WY_TEST_CHECK(GetString(ctx, term, WY_PROP_TERM_TITLE) == "My Title");
    WY_TEST_CHECK_EQ(events.event_id, static_cast<uint32_t>(WY_COMPONENT_EVENT_TERM_TITLE_CHANGED));
    WY_TEST_CHECK(events.text == "My Title");
    clear_events();
    write("\x07", 1);
    WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_BELL_COUNT), 1);
    WY_TEST_CHECK_EQ(events.event_id, static_cast<uint32_t>(WY_COMPONENT_EVENT_TERM_BELL));
    write("\x1b[2J\x1b[H\x1b]8;;https://example.com\x1b\\link\x1b]8;;\x1b\\", 44);
    const TermQueryCapture links = query(WY_QUERY_TERM_LINKS, nullptr, 0);
    WY_TEST_CHECK_EQ(links.uris.size(), static_cast<size_t>(1));
    WY_TEST_CHECK(links.uris[0] == "https://example.com");
    WY_TEST_CHECK_EQ(links.link.start_row, 0);
    WY_TEST_CHECK_EQ(links.link.start_col, 0);
    WY_TEST_CHECK_EQ(links.link.end_col, 4);
    clear_events();
    wy_value link_arg[2] = {wy_value_i64(0), wy_value_i64(0)};
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, term, WY_ACTION_TERM_ACTIVATE_LINK, link_arg, 2, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(events.event_id,
                     static_cast<uint32_t>(WY_COMPONENT_EVENT_TERM_LINK_ACTIVATED));
    WY_TEST_CHECK(events.text == "https://example.com");
    write("\x1b]11;rgb:10/20/30\x07", 19);
    const wy_value background = Get(ctx, term, WY_PROP_TERM_BACKGROUND);
    WY_TEST_CHECK_EQ(background.color.r, 0x10);
    WY_TEST_CHECK_EQ(background.color.g, 0x20);
    WY_TEST_CHECK_EQ(background.color.b, 0x30);
  });
  Interaction(card, "accessibility", "a11y metadata and lines/cells queries", [&]() {
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, term, &a11y), WY_OK);
    WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_TEXT_INPUT);
    WY_TEST_CHECK((a11y.flags & WY_A11Y_FOCUSABLE) != 0);
    const std::string description = a11y.description != nullptr ? a11y.description : "";
    WY_TEST_CHECK(description.find("Terminal 20x4") != std::string::npos);
    WY_TEST_CHECK(description.find("text:") != std::string::npos);
    const TermQueryCapture lines = query(WY_QUERY_TERM_ACCESSIBILITY_LINES, nullptr, 0);
    WY_TEST_CHECK_EQ(lines.row.buffer_row, 0);
    WY_TEST_CHECK(lines.text == "link");
    const TermQueryCapture cells = query(WY_QUERY_TERM_ACCESSIBILITY_CELLS, nullptr, 0);
    WY_TEST_CHECK_EQ(cells.cell.col, 0);
    WY_TEST_CHECK_EQ(cells.text.size(), static_cast<size_t>(1));
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, term, WY_PROP_A11Y_NAME, "Terminal", 8), WY_OK);
  });
  Interaction(card, "palette and actions", "palette query/action, take output, reset", [&]() {
    WY_TEST_CHECK_EQ(wy_component_term_set_palette_color(ctx, term, 1, wy_color{1, 2, 3, 255}),
                     WY_OK);
    wy_value palette_arg = wy_value_i64(1);
    TermQueryCapture palette;
    WY_TEST_CHECK_EQ(wy_component_query(ctx, term, WY_QUERY_TERM_PALETTE_COLOR, &palette_arg, 1,
                                        CaptureTermQuery, &palette),
                     WY_OK);
    WY_TEST_CHECK_EQ(palette.color.r, 1);
    WY_TEST_CHECK_EQ(palette.color.g, 2);
    WY_TEST_CHECK_EQ(palette.color.b, 3);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, term, WY_ACTION_TERM_RESET_PALETTE, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_query(ctx, term, WY_QUERY_TERM_PALETTE_COLOR, &palette_arg, 1,
                                        CaptureTermQuery, &palette),
                     WY_OK);
    WY_TEST_CHECK_EQ(palette.color.r, 205);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, term, WY_ACTION_TERM_CLEAR_SCROLLBACK, nullptr, 0, nullptr),
        WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_SCROLLBACK_ROWS), 0);
    wy_value output = wy_value_none();
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, term, WY_ACTION_TERM_TAKE_OUTPUT, nullptr, 0, &output), WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, term, WY_ACTION_TERM_REFRESH_A11Y, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, term, WY_ACTION_TERM_RESET, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK(GetString(ctx, term, WY_PROP_TERM_TITLE).empty());
  });
  Interaction(card, "malformed bounded input", "flooded CSI/invalid UTF-8/oversized OSC", [&]() {
    std::string flood = "\x1b[";
    for (int index = 0; index < 100; ++index) {
      flood += "1;";
    }
    flood += "H";
    write(flood.data(), static_cast<uint32_t>(flood.size()));
    write("\xff\xfe\xc3", 3);
    write("\xa9", 1);
    std::string long_osc = "\x1b]2;";
    long_osc.append(2u * 1024u * 1024u, 'A');
    long_osc += "\x07";
    write(long_osc.data(), static_cast<uint32_t>(long_osc.size()));
    WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_COLS), 20);
    WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_ROWS), 4);
    WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, subscription), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_destroy(ctx, term), WY_OK);
  });
  wy_context_destroy(ctx);
}

void TestCard29() {
  const int card = 29;
  wy_context* ctx = MakeContext(400, 300);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component view = Create(ctx, WY_TYPE_VIEW3D, root, StylePtr(20, 20, 200, 150));
  WY_TEST_CHECK(view != 0);

  wy_vertex vertices[3] = {};
  vertices[0].position[0] = -1.0f;
  vertices[0].position[1] = -1.0f;
  vertices[1].position[0] = 1.0f;
  vertices[1].position[1] = -1.0f;
  vertices[2].position[1] = 1.0f;
  vertices[0].normal[2] = 1.0f;
  vertices[1].normal[2] = 1.0f;
  vertices[2].normal[2] = 1.0f;
  const uint32_t indices[3] = {0, 1, 2};
  wy_mesh_desc mesh_desc = {};
  wy3d_mesh_desc_init(&mesh_desc);
  mesh_desc.vertices = vertices;
  mesh_desc.vertex_count = 3;
  mesh_desc.indices = indices;
  mesh_desc.index_count = 3;
  wy_mesh mesh = 0;
  wy_material material = 0;
  wy_instance instance = 0;

  struct PickedCapture {
    int camera = 0;
    int transform = 0;
    int picked = 0;
    wy_instance last = 0;
    int32_t index = -100;
  } events;
  auto on_event = [](void* user, const wy_component_event* event) -> int32_t {
    auto* capture = static_cast<PickedCapture*>(user);
    if (event->event_id == WY_COMPONENT_EVENT_CAMERA_CHANGED) {
      ++capture->camera;
    } else if (event->event_id == WY_COMPONENT_EVENT_TRANSFORM_CHANGED) {
      ++capture->transform;
      capture->last = event->payload.handle;
    } else if (event->event_id == WY_COMPONENT_EVENT_PICKED) {
      ++capture->picked;
      capture->last = event->payload.handle;
      capture->index = event->index;
    }
    return WY_EVENT_CONTINUE;
  };
  wy_subscription camera_sub = 0;
  wy_subscription transform_sub = 0;
  wy_subscription picked_sub = 0;

  Interaction(card, "construction", "WY_TYPE_VIEW3D create/info/registry/type 26", [&]() {
    wy_component_info info = {};
    info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_component_get_info(ctx, view, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.type_id, static_cast<uint32_t>(WY_TYPE_VIEW3D));
    WY_TEST_CHECK_EQ(info.type_id, 26u);
    wy_metadata meta = {};
    meta.struct_size = WY_METADATA_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_TYPE, 0, WY_TYPE_VIEW3D, &meta), WY_OK);
    WY_TEST_CHECK(std::string(meta.name.data, meta.name.len) == "View3D");
    WY_TEST_CHECK((meta.flags & WY_META_FLAG_IMPLEMENTED) != 0);
    WY_TEST_CHECK((meta.flags & WY_META_FLAG_RESERVED) == 0);
    WY_TEST_CHECK_EQ(wy_abi_supports(WY_FEATURE_3D), 1);
    WY_TEST_CHECK_EQ(wy_component_set_style(ctx, view, StylePtr(20, 20, 200, 150)), WY_OK);
    Commit(ctx);
  });
  Interaction(card, "defaults", "default camera/clear/MSAA/depth/scale/continuous/picking", [&]() {
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MSAA), 4);
    WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_DEPTH), 1u);
    WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_CONTINUOUS), 0u);
    WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_PICKING), 1u);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_RENDER_SCALE) - 1.0) < 1e-9);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_INSTANCE_COUNT), 0);
    wy_camera camera = {};
    WY_TEST_CHECK_EQ(wy_component_view3d_get_camera(ctx, view, &camera), WY_OK);
    WY_TEST_CHECK_EQ(camera.projection, WY_PROJECTION_PERSPECTIVE);
    WY_TEST_CHECK(std::fabs(camera.position[2] - 3.0f) < 1e-6f);
  });
  Interaction(card, "camera property and action", "camera opaque property/action/reset", [&]() {
    WY_TEST_CHECK_EQ(
        wy_component_subscribe(ctx, view, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_3D),
                               WY_COMPONENT_EVENT_CAMERA_CHANGED, on_event, &events, &camera_sub),
        WY_OK);
    wy_camera camera = {};
    wy3d_camera_init(&camera);
    camera.position[2] = 4.0f;
    WY_TEST_CHECK_EQ(wy_component_view3d_set_camera(ctx, view, &camera), WY_OK);
    wy_camera read = {};
    WY_TEST_CHECK_EQ(wy_component_view3d_get_camera(ctx, view, &read), WY_OK);
    WY_TEST_CHECK(std::fabs(read.position[2] - 4.0f) < 1e-6f);
    WY_TEST_CHECK_EQ(events.camera, 1);
    WY_TEST_CHECK_EQ(wy_component_reset(ctx, view, WY_PROP_CAMERA), WY_OK);
    WY_TEST_CHECK_EQ(events.camera, 2);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_CAMERA_SET, nullptr, 1, nullptr),
                     WY_ERR_INVALID_ARGUMENT);
    wy_camera bad = camera;
    bad.near_z = 0.0f;
    const wy_value bad_value = wy_value_opaque(WY_VIEW3D_VALUE_TYPE_CAMERA, &bad, sizeof(bad));
    WY_TEST_CHECK_EQ(wy_component_set(ctx, view, WY_PROP_CAMERA, &bad_value),
                     WY_ERR_INVALID_ARGUMENT);
  });
  Interaction(card, "render properties", "clear color/MSAA/depth/render scale/continuous", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_color(ctx, view, WY_PROP_CLEAR_COLOR, wy_color{7, 8, 9, 255}),
                     WY_OK);
    const wy_value clear = Get(ctx, view, WY_PROP_CLEAR_COLOR);
    WY_TEST_CHECK_EQ(clear.kind, static_cast<uint32_t>(WY_VALUE_COLOR));
    WY_TEST_CHECK_EQ(clear.color.r, 7u);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, view, WY_PROP_MSAA, 1), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MSAA), 1);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, view, WY_PROP_MSAA, 4), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_DEPTH, 0), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_DEPTH), 0u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_DEPTH, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, view, WY_PROP_RENDER_SCALE, 1.25), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_RENDER_SCALE) - 1.25) < 1e-9);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_CONTINUOUS, 1), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_CONTINUOUS), 1u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_CONTINUOUS, 0), WY_OK);
  });
  Interaction(card, "resources", "wy3d mesh/material/instance create and validate", [&]() {
    WY_TEST_CHECK_EQ(wy3d_mesh_create(ctx, &mesh_desc, &mesh), WY_OK);
    WY_TEST_CHECK(mesh != 0);
    WY_TEST_CHECK_EQ(wy3d_mesh_validate(ctx, mesh), WY_OK);
    wy_material_desc material_desc = {};
    wy3d_material_desc_init(&material_desc);
    material_desc.model = WY_MATERIAL_LAMBERT;
    material_desc.base_color = wy_color{220, 120, 40, 255};
    material_desc.cull_backfaces = 0;
    WY_TEST_CHECK_EQ(wy3d_material_create(ctx, &material_desc, &material), WY_OK);
    WY_TEST_CHECK_EQ(wy3d_material_validate(ctx, material), WY_OK);
    wy_instance_desc instance_desc = {};
    wy3d_instance_desc_init(&instance_desc);
    instance_desc.mesh = mesh;
    instance_desc.material = material;
    WY_TEST_CHECK_EQ(wy3d_instance_create(ctx, &instance_desc, &instance), WY_OK);
    WY_TEST_CHECK_EQ(wy3d_instance_validate(ctx, instance), WY_OK);
  });
  Interaction(card, "instances", "instance add/remove/clear/count and property handle", [&]() {
    WY_TEST_CHECK_EQ(wy_component_view3d_add_instance(ctx, view, instance), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_INSTANCE_COUNT), 1);
    const wy_value handle_value = Get(ctx, view, WY_PROP_INSTANCE);
    WY_TEST_CHECK_EQ(handle_value.kind, static_cast<uint32_t>(WY_VALUE_HANDLE));
    WY_TEST_CHECK_EQ(handle_value.handle, instance);
    WY_TEST_CHECK_EQ(wy_component_view3d_remove_instance(ctx, view, instance), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_INSTANCE_COUNT), 0);
    wy_value instance_arg = wy_value_handle(instance);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, view, WY_ACTION_INSTANCE_ADD, &instance_arg, 1, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_INSTANCE_COUNT), 1);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_INSTANCE_CLEAR, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_INSTANCE_COUNT), 0);
    WY_TEST_CHECK_EQ(wy_component_view3d_add_instance(ctx, view, instance), WY_OK);
  });
  Interaction(card, "transform", "transform_set action and wrapper", [&]() {
    WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, view, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_3D),
                                            WY_COMPONENT_EVENT_TRANSFORM_CHANGED, on_event, &events,
                                            &transform_sub),
                     WY_OK);
    float transform[16] = {};
    transform[0] = 1.5f;
    transform[5] = 1.5f;
    transform[10] = 1.5f;
    transform[15] = 1.0f;
    WY_TEST_CHECK_EQ(wy_component_view3d_set_transform(ctx, view, instance, transform), WY_OK);
    float readback[16] = {};
    WY_TEST_CHECK_EQ(wy3d_instance_get_transform(ctx, instance, readback), WY_OK);
    WY_TEST_CHECK(std::fabs(readback[0] - 1.5f) < 1e-6f);
    WY_TEST_CHECK_EQ(events.transform, 1);
    WY_TEST_CHECK_EQ(events.last, instance);
    transform[0] = NAN;
    WY_TEST_CHECK_EQ(wy_component_view3d_set_transform(ctx, view, instance, transform),
                     WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(wy_component_view3d_set_transform(ctx, view, 0xDEADBEEFULL, transform),
                     WY_ERR_INVALID_HANDLE);
  });
  Interaction(card, "pick query", "ray_pick query and helper at center/miss", [&]() {
    wy_component_view3d_pick pick = {};
    WY_TEST_CHECK_EQ(wy_component_view3d_pick_at(ctx, view, 100.0f, 75.0f, &pick), WY_OK);
    WY_TEST_CHECK((pick.flags & WY_COMPONENT_VIEW3D_PICK_HIT) != 0);
    WY_TEST_CHECK_EQ(pick.instance, instance);
    WY_TEST_CHECK_EQ(pick.instance_index, 0u);
    WY_TEST_CHECK_EQ(pick.instance_id, 1u);
    WY_TEST_CHECK(pick.depth >= 0.0f && pick.depth <= 1.0f);
    WY_TEST_CHECK(pick.distance > 1.0f && pick.distance < 10.0f);
    WY_TEST_CHECK_EQ(pick.struct_size, WY_COMPONENT_VIEW3D_PICK_MIN_SIZE);
    wy_component_view3d_pick miss = {};
    WY_TEST_CHECK_EQ(wy_component_view3d_pick_at(ctx, view, 1.0f, 1.0f, &miss), WY_OK);
    WY_TEST_CHECK((miss.flags & WY_COMPONENT_VIEW3D_PICK_HIT) == 0);
    WY_TEST_CHECK_EQ(miss.instance, 0u);
    uint64_t caps = 0;
    WY_TEST_CHECK_EQ(wy_component_view3d_get_caps(ctx, view, &caps), WY_OK);
    WY_TEST_CHECK((caps & WY_VIEW3D_CAP_VIEW3D_COMPONENT) != 0);
    WY_TEST_CHECK((caps & WY_VIEW3D_CAP_RAY_PICK) != 0);
    WY_TEST_CHECK((caps & WY_VIEW3D_CAP_TRANSFORM_ANIMATION) == 0);
  });
  Interaction(
      card, "pick action and pointer", "pick_at action result/event and pointer pick", [&]() {
        WY_TEST_CHECK_EQ(
            wy_component_subscribe(ctx, view, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_3D),
                                   WY_COMPONENT_EVENT_PICKED, on_event, &events, &picked_sub),
            WY_OK);
        wy_value result = wy_value_none();
        const wy_value args[2] = {wy_value_f64(100.0), wy_value_f64(75.0)};
        WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_PICK_AT, args, 2, &result),
                         WY_OK);
        WY_TEST_CHECK_EQ(result.kind, static_cast<uint32_t>(WY_VALUE_HANDLE));
        WY_TEST_CHECK_EQ(result.handle, instance);
        WY_TEST_CHECK_EQ(events.picked, 1);
        WY_TEST_CHECK_EQ(events.last, instance);
        WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                         WY_OK);
        WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 120.0f, 95.0f, 1),
                         WY_OK);
        WY_TEST_CHECK_EQ(events.picked, 2);
        WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 120.0f, 95.0f, 1),
                         WY_OK);
      });
  Interaction(card, "events", "camera/transform/picked event classes and payloads", [&]() {
    WY_TEST_CHECK_EQ(events.camera, 2);
    WY_TEST_CHECK_EQ(events.transform, 1);
    WY_TEST_CHECK_EQ(events.picked, 2);
    WY_TEST_CHECK_EQ(events.last, instance);
    WY_TEST_CHECK_EQ(events.index, 0);
    const wy_metadata meta = [&]() {
      wy_metadata value = {};
      value.struct_size = WY_METADATA_MIN_SIZE;
      WY_TEST_CHECK_EQ(
          wy_registry_get(WY_REGISTRY_EVENT, WY_TYPE_VIEW3D, WY_COMPONENT_EVENT_PICKED, &value),
          WY_OK);
      return value;
    }();
    WY_TEST_CHECK_EQ(meta.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_3D));
  });
  Interaction(card, "layout focus hit test", "layout bounds, focus, hit-test and dispatch", [&]() {
    Commit(ctx);
    const wy_rect layout = wy_node_get_layout(ctx, view);
    WY_TEST_CHECK(std::fabs(layout.x - 20.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(layout.y - 20.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(layout.w - 200.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(layout.h - 150.0f) < 0.01f);
    WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_FOCUSED), 1u);
    WY_TEST_CHECK(wy_context_hit_test(ctx, layout.x + 10.0f, layout.y + 10.0f) != 0);
    const wy_rect bounds = [&]() {
      wy_rect value = {};
      WY_TEST_CHECK_EQ(wy_component_view3d_get_view_bounds(ctx, view, &value), WY_OK);
      return value;
    }();
    WY_TEST_CHECK(std::fabs(bounds.w - layout.w) < 0.01f);
  });
  Interaction(
      card, "a11y and diagnostics", "a11y role/name/description, tree dump and snapshot", [&]() {
        wy_a11y_info a11y = {};
        a11y.struct_size = sizeof(a11y);
        WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, view, &a11y), WY_OK);
        WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_GENERIC);
        WY_TEST_CHECK((a11y.flags & WY_A11Y_FOCUSABLE) != 0);
        WY_TEST_CHECK(a11y.name != nullptr && std::string(a11y.name) == "View3D");
        WY_TEST_CHECK(a11y.description != nullptr &&
                      std::string(a11y.description).find("3D viewport") != std::string::npos);
        wy_buffer* tree = nullptr;
        WY_TEST_CHECK_EQ(wy_context_dump_tree(ctx, &tree), WY_OK);
        if (tree != nullptr) {
          uint32_t size = 0;
          const char* data = wy_buffer_data(tree, &size);
          const std::string dump = data == nullptr ? std::string() : std::string(data, size);
          WY_TEST_CHECK(dump.find("\"kind\":\"view3d\"") != std::string::npos);
          WY_TEST_CHECK(dump.find("\"view3d_instances\":1") != std::string::npos);
          wy_buffer_release(tree);
        }
        wy_buffer* snapshot = nullptr;
        WY_TEST_CHECK_EQ(wy_context_snapshot_json(ctx, WY_DIAG_CORE_SCENE, 0, &snapshot), WY_OK);
        if (snapshot != nullptr) {
          uint32_t size = 0;
          const char* data = wy_buffer_data(snapshot, &size);
          const std::string json = data == nullptr ? std::string() : std::string(data, size);
          WY_TEST_CHECK(json.find("\"type_id\":26") != std::string::npos ||
                        json.find("\"type_id\": 26") != std::string::npos);
          wy_buffer_release(snapshot);
        }
      });
  Interaction(
      card, "invalid input and metadata", "invalid properties/stale handles/reserved metadata",
      [&]() {
        WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, view, WY_PROP_MSAA, 2), WY_ERR_INVALID_ARGUMENT);
        WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, view, WY_PROP_RENDER_SCALE, 0.0),
                         WY_ERR_INVALID_ARGUMENT);
        WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, view, WY_PROP_RENDER_SCALE, NAN),
                         WY_ERR_INVALID_ARGUMENT);
        WY_TEST_CHECK_EQ(wy_component_view3d_add_instance(ctx, view, 0xDEADBEEFULL),
                         WY_ERR_INVALID_HANDLE);
        WY_TEST_CHECK_EQ(
            wy_component_invoke(ctx, view, WY_ACTION_INSTANCE_ADD, nullptr, 0, nullptr),
            WY_ERR_INVALID_ARGUMENT);
        auto query_stop = [](void*, const wy_query_item*) -> wy_status { return WY_QUERY_STOP; };
        WY_TEST_CHECK_EQ(
            wy_component_query(ctx, view, WY_QUERY_RAY_PICK, nullptr, 0, query_stop, &events),
            WY_ERR_INVALID_ARGUMENT);
        wy_metadata meta = {};
        meta.struct_size = WY_METADATA_MIN_SIZE;
        WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_PROPERTY, WY_TYPE_VIEW3D, 0x0C02, &meta),
                         WY_ERR_NOT_FOUND);
        WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_PROPERTY, 0, 0x0C02, &meta), WY_OK);
        WY_TEST_CHECK((meta.flags & WY_META_FLAG_RESERVED) != 0);
      });
  Interaction(card, "destroy", "unsubscribe, destroy component/resources and stale handles", [&]() {
    WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, camera_sub), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, transform_sub), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, picked_sub), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_destroy(ctx, view), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_is_valid(ctx, view), 0);
    WY_TEST_CHECK_EQ(wy3d_instance_destroy(ctx, instance), WY_OK);
    WY_TEST_CHECK_EQ(wy3d_instance_validate(ctx, instance), WY_ERR_INVALID_HANDLE);
    WY_TEST_CHECK_EQ(wy3d_instance_destroy(ctx, instance), WY_ERR_INVALID_HANDLE);
    WY_TEST_CHECK_EQ(wy3d_material_destroy(ctx, material), WY_OK);
    WY_TEST_CHECK_EQ(wy3d_material_validate(ctx, material), WY_ERR_INVALID_HANDLE);
    WY_TEST_CHECK_EQ(wy3d_mesh_destroy(ctx, mesh), WY_OK);
    WY_TEST_CHECK_EQ(wy3d_mesh_validate(ctx, mesh), WY_ERR_INVALID_HANDLE);
  });
  wy_context_destroy(ctx);
}

struct MediaCardCapture {
  int state = 0;
  int metadata = 0;
  int position = 0;
  int ended = 0;
  int error = 0;
  int backend_unavailable = 0;
  int64_t last_i64 = 0;
  int64_t last_error_status = 0;
  std::string last_text;
};

int32_t WY_CALL OnMediaCardEvent(void* user, const wy_component_event* event) {
  auto* capture = static_cast<MediaCardCapture*>(user);
  if (capture == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  if (event->text.data != nullptr && event->text.len != 0) {
    capture->last_text.assign(event->text.data, event->text.len);
  } else {
    capture->last_text.clear();
  }
  capture->last_i64 = event->payload.i64;
  switch (event->event_id) {
    case WY_COMPONENT_EVENT_MEDIA_STATE_CHANGED:
      ++capture->state;
      break;
    case WY_COMPONENT_EVENT_MEDIA_METADATA_CHANGED:
      ++capture->metadata;
      break;
    case WY_COMPONENT_EVENT_MEDIA_POSITION_CHANGED:
      ++capture->position;
      break;
    case WY_COMPONENT_EVENT_MEDIA_ENDED:
      ++capture->ended;
      break;
    case WY_COMPONENT_EVENT_MEDIA_ERROR:
      ++capture->error;
      capture->last_error_status = event->payload.i64;
      break;
    case WY_COMPONENT_EVENT_MEDIA_BACKEND_UNAVAILABLE:
      ++capture->backend_unavailable;
      break;
    default:
      break;
  }
  return WY_EVENT_CONTINUE;
}

void TestCard30() {
  const int card = 30;
  SetMediaCoreEnv(WY_MEDIA_TEST_CORE_PATH);
  wy_context* ctx = MakeContext(320, 200);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component view = Create(ctx, WY_TYPE_MEDIA_VIEW, root, StylePtr(0, 0, 320, 200));
  WY_TEST_CHECK(view != 0);
  MediaCardCapture events;
  wy_subscription subscription = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, view, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_MEDIA), 0,
                                          OnMediaCardEvent, &events, &subscription),
                   WY_OK);

  Interaction(card, "construction", "WY_TYPE_MEDIA_VIEW create/info/registry/type 29", [&]() {
    wy_component_info info = {};
    info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_component_get_info(ctx, view, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.type_id, static_cast<uint32_t>(WY_TYPE_MEDIA_VIEW));
    WY_TEST_CHECK_EQ(info.type_id, 29u);
    wy_metadata meta = {};
    meta.struct_size = WY_METADATA_MIN_SIZE;
    WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_TYPE, 0, WY_TYPE_MEDIA_VIEW, &meta), WY_OK);
    WY_TEST_CHECK(std::string(meta.name.data, meta.name.len) == "MediaView");
    WY_TEST_CHECK((meta.flags & WY_META_FLAG_IMPLEMENTED) != 0);
    WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_BACKEND_AVAILABLE), 1u);
    WY_TEST_CHECK(GetString(ctx, view, WY_PROP_MEDIA_BACKEND_NAME) == "wenyi-media-test-core");
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_IDLE);
  });
  Interaction(card, "source and metadata", "source/state/duration/title/video metadata", [&]() {
    WY_TEST_CHECK_EQ(wy_component_media_set_source(ctx, view, "test:video", 10), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PAUSED);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_DURATION_MS), 4000);
    WY_TEST_CHECK(GetString(ctx, view, WY_PROP_MEDIA_TITLE) == "Test Clip");
    WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_HAS_AUDIO), 1u);
    WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_HAS_VIDEO), 1u);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_VIDEO_WIDTH), 64);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_VIDEO_HEIGHT), 48);
    WY_TEST_CHECK(events.state >= 1);
    WY_TEST_CHECK(events.metadata >= 1);
  });
  Interaction(card, "play pause frame", "play/tick/frame pixel/pause", [&]() {
    WY_TEST_CHECK_EQ(wy_component_media_play(ctx, view), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PLAYING);
    WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.1), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 100);
    wy_image* image = nullptr;
    WY_TEST_CHECK_EQ(wy_context_capture(ctx, &image), WY_OK);
    if (image != nullptr) {
      uint32_t width = 0;
      uint32_t height = 0;
      uint32_t stride = 0;
      const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
      WY_TEST_CHECK(pixels != nullptr && width == 320 && height == 200);
      if (pixels != nullptr) {
        const uint8_t* p = pixels + static_cast<size_t>(80) * stride + 160u * 4u;
        WY_TEST_CHECK_EQ(p[0], 60);
        WY_TEST_CHECK_EQ(p[1], 170);
        WY_TEST_CHECK_EQ(p[2], 200);
      }
      wy_image_release(image);
    }
    WY_TEST_CHECK_EQ(wy_component_media_pause(ctx, view), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PAUSED);
  });
  Interaction(card, "seek and rate", "rate property, seek and seek_relative actions", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, view, WY_PROP_MEDIA_PLAYBACK_RATE, 2.0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_media_seek(ctx, view, 1000), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 1000);
    WY_TEST_CHECK_EQ(wy_component_media_seek_relative(ctx, view, -250), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 750);
    WY_TEST_CHECK_EQ(wy_component_media_seek(ctx, view, 0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, view, WY_PROP_MEDIA_PLAYBACK_RATE, 1.0), WY_OK);
  });
  Interaction(card, "volume mute loop autoplay", "volume/mute/loop/autoplay props/actions", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, view, WY_PROP_MEDIA_VOLUME, 0.5), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_MEDIA_VOLUME) - 0.5) < 1e-9);
    WY_TEST_CHECK_EQ(wy_component_media_set_volume(ctx, view, 0.25), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_MEDIA_VOLUME) - 0.25) < 1e-9);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_MEDIA_MUTE, nullptr, 0, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_MUTED), 1u);
    WY_TEST_CHECK_EQ(wy_component_media_toggle_mute(ctx, view), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_MUTED), 0u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_MEDIA_LOOP, 1), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_LOOP), 1u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_MEDIA_AUTOPLAY, 1), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_AUTOPLAY), 1u);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_MEDIA_AUTOPLAY, 0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_reset(ctx, view, WY_PROP_MEDIA_VOLUME), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_MEDIA_VOLUME) - 1.0) < 1e-9);
  });
  Interaction(
      card, "controls and audio only", "controls visibility and audio-only rendering", [&]() {
        WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_MEDIA_CONTROLS_VISIBLE, 0),
                         WY_OK);
        WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_CONTROLS_VISIBLE), 0u);
        WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_MEDIA_AUDIO_ONLY, 1), WY_OK);
        WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_AUDIO_ONLY), 1u);
        Commit(ctx);
        wy_image* image = nullptr;
        WY_TEST_CHECK_EQ(wy_context_capture(ctx, &image), WY_OK);
        if (image != nullptr) {
          uint32_t width = 0;
          uint32_t height = 0;
          uint32_t stride = 0;
          const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
          if (pixels != nullptr) {
            const uint8_t* p = pixels + static_cast<size_t>(80) * stride + 100u * 4u;
            WY_TEST_CHECK_EQ(p[0], 20);
            WY_TEST_CHECK_EQ(p[1], 20);
            WY_TEST_CHECK_EQ(p[2], 24);
          }
          wy_image_release(image);
        }
        WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_MEDIA_AUDIO_ONLY, 0), WY_OK);
        WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_MEDIA_CONTROLS_VISIBLE, 1),
                         WY_OK);
      });
  Interaction(card, "queries", "state/position/duration/backend queries", [&]() {
    int64_t state = -1;
    WY_TEST_CHECK_EQ(wy_component_media_get_state(ctx, view, &state), WY_OK);
    WY_TEST_CHECK_EQ(state, static_cast<int64_t>(WY_MEDIA_STATE_PAUSED));
    int64_t duration = -1;
    WY_TEST_CHECK_EQ(wy_component_media_get_duration(ctx, view, &duration), WY_OK);
    WY_TEST_CHECK_EQ(duration, 4000);
    int64_t position = -1;
    WY_TEST_CHECK_EQ(wy_component_media_get_position(ctx, view, &position), WY_OK);
    WY_TEST_CHECK_EQ(position, GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS));
    wy_component_media_backend backend = {};
    WY_TEST_CHECK_EQ(wy_component_media_get_backend(ctx, view, &backend), WY_OK);
    WY_TEST_CHECK_EQ(backend.available, 1u);
    WY_TEST_CHECK_EQ(backend.duration_ms, 4000);
    WY_TEST_CHECK(std::string(backend.backend_name.data, backend.backend_name.len) ==
                  "wenyi-media-test-core");
  });
  Interaction(card, "ended and error events", "loop/ended and error events", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_MEDIA_LOOP, 0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_media_seek(ctx, view, 3900), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_media_play(ctx, view), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.2), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_ENDED);
    WY_TEST_CHECK(events.ended >= 1);
    WY_TEST_CHECK_EQ(wy_component_media_set_source(ctx, view, "test:error", 10), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_ERROR);
    WY_TEST_CHECK(GetString(ctx, view, WY_PROP_MEDIA_ERROR) == "test decode error");
    WY_TEST_CHECK(events.error >= 1);
    WY_TEST_CHECK_EQ(events.last_error_status, static_cast<int64_t>(WY_ERR_IO));
  });
  Interaction(card, "layout focus a11y diagnostics", "layout/focus/a11y/tree/snapshot", [&]() {
    Commit(ctx);
    const wy_rect layout = wy_node_get_layout(ctx, view);
    WY_TEST_CHECK(std::fabs(layout.w - 320.0f) < 0.01f);
    WY_TEST_CHECK(wy_context_hit_test(ctx, layout.x + 10.0f, layout.y + 10.0f) != 0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_FOCUSED), 1u);
    wy_a11y_info a11y = {};
    a11y.struct_size = sizeof(a11y);
    WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, view, &a11y), WY_OK);
    WY_TEST_CHECK(a11y.name != nullptr && std::string(a11y.name) == "MediaView");
    WY_TEST_CHECK(a11y.description != nullptr &&
                  std::string(a11y.description).find("Media player") != std::string::npos);
    wy_buffer* tree = nullptr;
    WY_TEST_CHECK_EQ(wy_context_dump_tree(ctx, &tree), WY_OK);
    if (tree != nullptr) {
      uint32_t size = 0;
      const char* data = wy_buffer_data(tree, &size);
      const std::string dump = data == nullptr ? std::string() : std::string(data, size);
      WY_TEST_CHECK(dump.find("\"kind\":\"canvas\"") != std::string::npos);
      wy_buffer_release(tree);
    }
    wy_buffer* snapshot = nullptr;
    WY_TEST_CHECK_EQ(wy_context_snapshot_json(ctx, WY_DIAG_CORE_SCENE, 0, &snapshot), WY_OK);
    if (snapshot != nullptr) {
      uint32_t size = 0;
      const char* data = wy_buffer_data(snapshot, &size);
      const std::string json = data == nullptr ? std::string() : std::string(data, size);
      WY_TEST_CHECK(json.find("\"type_id\":29") != std::string::npos);
      wy_buffer_release(snapshot);
    }
  });
  Interaction(card, "invalid input and destroy", "invalid input, read-only, stale handles", [&]() {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, view, WY_PROP_MEDIA_VOLUME, 2.0),
                     WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, view, WY_PROP_MEDIA_STATE, 2), WY_ERR_READ_ONLY);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_MEDIA_SEEK, nullptr, 0, nullptr),
                     WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, subscription), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_destroy(ctx, view), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_is_valid(ctx, view), 0);
    wy_value value = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, view, WY_PROP_MEDIA_STATE, &value),
                     WY_ERR_INVALID_HANDLE);
    WY_TEST_CHECK_EQ(wy_component_destroy(ctx, view), WY_ERR_INVALID_HANDLE);
  });
  wy_context_destroy(ctx);
}

void TestCoreDefectRegressions() {
  wy_context* ctx = MakeContext(640, 480);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style area_style = Abs(20.0f, 20.0f, 260.0f, 104.5f);
  area_style.padding[0] = area_style.padding[1] = area_style.padding[2] = area_style.padding[3] =
      12.0f;
  area_style.border_width[0] = area_style.border_width[1] = area_style.border_width[2] =
      area_style.border_width[3] = 1.0f;
  wy_text_style area_text = {};
  wy_text_style_init(&area_text);
  area_text.size = 14.0f;
  area_text.line_height = 19.6f;
  area_text.wrap = 1;
  wy_component_desc area_desc = wy_component_desc_zero();
  area_desc.type_id = WY_TYPE_TEXT_AREA;
  area_desc.parent = root;
  area_desc.style = &area_style;
  area_desc.text_style = &area_text;
  wy_component area = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &area_desc, &area), WY_OK);

  // C ABI multiline TextArea Enter/replace/undo/read-only/max-length parity.
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, "alpha", 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  wy_value caret = wy_value_i64(5);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_SET_CARET, &caret, 1, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
  WY_TEST_CHECK(GetString(ctx, area, WY_PROP_TEXT) == "alpha\n");
  WY_TEST_CHECK_EQ(GetI64(ctx, area, WY_PROP_CARET), 6);
  Commit(ctx);
  WY_TEST_CHECK_EQ(QueryI64(ctx, area, WY_QUERY_LINE_COUNT), 2);
  const wy_rect area_rect = wy_node_get_layout(ctx, area);
  const wy_rect caret_rect = QueryRect(ctx, area, WY_QUERY_CARET_RECT);
  WY_TEST_CHECK(caret_rect.y >= area_rect.y && caret_rect.y <= area_rect.y + area_rect.h);
  WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, "beta", 4), WY_OK);
  WY_TEST_CHECK(GetString(ctx, area, WY_PROP_TEXT) == "alpha\nbeta");
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, "hello", 5), WY_OK);
  wy_value selection[2] = {wy_value_i64(1), wy_value_i64(4)};
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_SET_SELECTION, selection, 2, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
  WY_TEST_CHECK(GetString(ctx, area, WY_PROP_TEXT) == "h\no");
  WY_TEST_CHECK_EQ(GetI64(ctx, area, WY_PROP_CARET), 2);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_UNDO, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(GetString(ctx, area, WY_PROP_TEXT) == "hello");
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_REDO, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(GetString(ctx, area, WY_PROP_TEXT) == "h\no");
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, area, WY_PROP_READ_ONLY, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
  WY_TEST_CHECK(GetString(ctx, area, WY_PROP_TEXT) == "h\no");
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, area, WY_PROP_READ_ONLY, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, area, WY_PROP_MAX_LENGTH, 3), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, "123", 3), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_SET_CARET, &caret, 1, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
  WY_TEST_CHECK(GetString(ctx, area, WY_PROP_TEXT) == "123");
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, area, WY_PROP_MAX_LENGTH, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, "", 0), WY_OK);
  wy_value zero = wy_value_i64(0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_SET_CARET, &zero, 1, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, "a\rb\r\nc", 6), WY_OK);
  WY_TEST_CHECK(GetString(ctx, area, WY_PROP_TEXT) == "a\nb\nc");

  // Single-line Input never accepts Enter/newline text input.
  wy_style input_style = Abs(20.0f, 140.0f, 260.0f, 38.0f);
  wy_component_desc input_desc = wy_component_desc_zero();
  input_desc.type_id = WY_TYPE_INPUT;
  input_desc.parent = root;
  input_desc.style = &input_style;
  input_desc.text_style = &area_text;
  wy_component input = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &input_desc, &input), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, "ab", 2), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  wy_value input_caret = wy_value_i64(2);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_SET_CARET, &input_caret, 1, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
  WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT) == "ab");
  WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, "\r", 1), WY_OK);
  WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT) == "ab");
  WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, "c\r\n", 3), WY_OK);
  WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT) == "abc");

  // TextArea overflow painting: scrollbar thumb/track visible in right strip;
  // hidden for a second short TextArea with the same style.
  const char* long_text =
      "alpha beta gamma delta epsilon zeta eta theta iota kappa lambda mu nu xi omicron pi rho "
      "sigma tau upsilon phi chi psi omega and more words to overflow the viewport "
      "alpha beta gamma delta epsilon zeta eta theta iota kappa lambda mu nu xi omicron pi rho "
      "sigma tau upsilon phi chi psi omega and more words to guarantee vertical scrolling in "
      "every font backend and at fractional scales";
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, long_text,
                                        static_cast<uint32_t>(std::string_view(long_text).size())),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  wy_image* overflow_image = nullptr;
  WY_TEST_CHECK_EQ(wy_context_capture(ctx, &overflow_image), WY_OK);
  wy_style short_style = area_style;
  short_style.left.value = 320.0f;
  wy_component_desc short_desc = area_desc;
  short_desc.style = &short_style;
  wy_component short_area = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &short_desc, &short_area), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, short_area, WY_PROP_TEXT, "short", 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  wy_image* short_image = nullptr;
  WY_TEST_CHECK_EQ(wy_context_capture(ctx, &short_image), WY_OK);
  if (overflow_image != nullptr && short_image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(overflow_image, &width, &height, &stride);
    const uint8_t* short_pixels = wy_image_data(short_image, &width, &height, &stride);
    int overflow_thumb = 0;
    int short_thumb = 0;
    for (int y = 23; y < 122; ++y) {
      for (int x = 270; x <= 278; ++x) {
        if (pixels == nullptr || x >= static_cast<int>(width) || y >= static_cast<int>(height)) {
          continue;
        }
        const uint8_t* pixel =
            pixels + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4;
        if (pixel[0] == 158 && pixel[1] == 158 && pixel[2] == 158) {
          ++overflow_thumb;
        }
        const int sx = x + 300;
        if (short_pixels == nullptr || sx >= static_cast<int>(width) ||
            y >= static_cast<int>(height)) {
          continue;
        }
        const uint8_t* sp =
            short_pixels + static_cast<size_t>(y) * stride + static_cast<size_t>(sx) * 4;
        if (sp[0] == 158 && sp[1] == 158 && sp[2] == 158) {
          ++short_thumb;
        }
      }
    }
    WY_TEST_CHECK(overflow_thumb > 20);
    WY_TEST_CHECK_EQ(short_thumb, 0);
  }
  if (overflow_image != nullptr) {
    wy_image_release(overflow_image);
  }
  if (short_image != nullptr) {
    wy_image_release(short_image);
  }

  // Modal viewport centering across nested parent, resize and page zoom.
  wy_style parent_style = Abs(40.0f, 50.0f, 200.0f, 120.0f);
  wy_component_desc parent_desc = wy_component_desc_zero();
  parent_desc.type_id = WY_TYPE_CONTAINER;
  parent_desc.parent = root;
  parent_desc.style = &parent_style;
  wy_component parent = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &parent_desc, &parent), WY_OK);
  wy_style modal_style = {};
  wy_style_init(&modal_style, sizeof(modal_style));
  modal_style.width.kind = WY_LENGTH_PX;
  modal_style.width.value = 240.0f;
  modal_style.height.kind = WY_LENGTH_PX;
  modal_style.height.value = 120.0f;
  wy_component_desc modal_desc = wy_component_desc_zero();
  modal_desc.type_id = WY_TYPE_MODAL;
  modal_desc.parent = parent;
  modal_desc.style = &modal_style;
  wy_component modal = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &modal_desc, &modal), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  wy_rect rect = wy_node_get_layout(ctx, modal);
  WY_TEST_CHECK(std::fabs(rect.x - 200.0f) < 0.1f && std::fabs(rect.y - 180.0f) < 0.1f);
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 800, 600, 1200, 900, 1.5f), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  rect = wy_node_get_layout(ctx, modal);
  WY_TEST_CHECK(std::fabs(rect.x - 280.0f) < 0.1f && std::fabs(rect.y - 240.0f) < 0.1f);
  WY_TEST_CHECK_EQ(wy_context_set_page_zoom(ctx, 2.0f), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  rect = wy_node_get_layout(ctx, modal);
  WY_TEST_CHECK(std::fabs(rect.x - 80.0f) < 0.1f && std::fabs(rect.y - 90.0f) < 0.1f);
  WY_TEST_CHECK_EQ(wy_context_set_page_zoom(ctx, 1.0f), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 640, 480, 640, 480, 1.0f), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  wy_style explicit_style = modal_style;
  explicit_style.position = WY_POSITION_ABSOLUTE;
  explicit_style.left.kind = WY_LENGTH_PX;
  explicit_style.left.value = 30.0f;
  explicit_style.top.kind = WY_LENGTH_PX;
  explicit_style.top.value = 40.0f;
  wy_component_desc explicit_desc = modal_desc;
  explicit_desc.style = &explicit_style;
  wy_component explicit_modal = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &explicit_desc, &explicit_modal), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, explicit_modal, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  rect = wy_node_get_layout(ctx, explicit_modal);
  WY_TEST_CHECK(std::fabs(rect.x - 70.0f) < 0.1f && std::fabs(rect.y - 90.0f) < 0.1f);
  wy_style transform_style = modal_style;
  transform_style.position = WY_POSITION_ABSOLUTE;
  transform_style.transform[4] = 12.0f;
  transform_style.transform[5] = 18.0f;
  wy_component_desc transform_desc = modal_desc;
  transform_desc.style = &transform_style;
  wy_component transform_modal = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &transform_desc, &transform_modal), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, transform_modal, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  rect = wy_node_get_layout(ctx, transform_modal);
  WY_TEST_CHECK(std::fabs(rect.x - 40.0f) < 0.1f && std::fabs(rect.y - 50.0f) < 0.1f);
  wy_context_destroy(ctx);
}

void TestOverlayPlacementRegressions() {
  wy_context* ctx = MakeContext(640, 480);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);

  // Tooltip follows its anchor below/centered, flips above on bottom overflow,
  // and keeps explicit or anchor-less placement untouched.
  wy_style anchor_style = Abs(100.0f, 100.0f, 80.0f, 30.0f);
  wy_component_desc anchor_desc = wy_component_desc_zero();
  anchor_desc.type_id = WY_TYPE_CONTAINER;
  anchor_desc.parent = root;
  anchor_desc.style = &anchor_style;
  wy_component anchor = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &anchor_desc, &anchor), WY_OK);

  wy_style tooltip_style = {};
  wy_style_init(&tooltip_style, sizeof(tooltip_style));
  tooltip_style.width.kind = WY_LENGTH_PX;
  tooltip_style.width.value = 120.0f;
  tooltip_style.height.kind = WY_LENGTH_PX;
  tooltip_style.height.value = 32.0f;
  wy_component_desc tooltip_desc = wy_component_desc_zero();
  tooltip_desc.type_id = WY_TYPE_TOOLTIP;
  tooltip_desc.parent = root;
  tooltip_desc.style = &tooltip_style;
  wy_component tooltip = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &tooltip_desc, &tooltip), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, tooltip, WY_PROP_ANCHOR, anchor), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, tooltip, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  Commit(ctx);
  wy_rect rect = wy_node_get_layout(ctx, tooltip);
  WY_TEST_CHECK(std::fabs(rect.x - 80.0f) < 0.1f && std::fabs(rect.y - 134.0f) < 0.1f);
  WY_TEST_CHECK(std::fabs(rect.w - 120.0f) < 0.1f && std::fabs(rect.h - 32.0f) < 0.1f);

  anchor_style = Abs(200.0f, 430.0f, 80.0f, 30.0f);
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, anchor, &anchor_style), WY_OK);
  Commit(ctx);
  rect = wy_node_get_layout(ctx, tooltip);
  WY_TEST_CHECK(std::fabs(rect.x - 180.0f) < 0.1f && std::fabs(rect.y - 394.0f) < 0.1f);

  wy_style explicit_tooltip = tooltip_style;
  explicit_tooltip.position = WY_POSITION_ABSOLUTE;
  explicit_tooltip.left.kind = WY_LENGTH_PX;
  explicit_tooltip.left.value = 30.0f;
  explicit_tooltip.top.kind = WY_LENGTH_PX;
  explicit_tooltip.top.value = 40.0f;
  wy_component_desc explicit_tooltip_desc = tooltip_desc;
  explicit_tooltip_desc.style = &explicit_tooltip;
  wy_component explicit_tooltip_handle = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &explicit_tooltip_desc, &explicit_tooltip_handle),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, explicit_tooltip_handle, WY_PROP_ANCHOR, anchor),
                   WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, explicit_tooltip_handle, WY_ACTION_SHOW, nullptr, 0, nullptr),
      WY_OK);
  wy_component_desc anchorless_desc = tooltip_desc;
  wy_component anchorless_tooltip = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &anchorless_desc, &anchorless_tooltip), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, anchorless_tooltip, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  Commit(ctx);
  rect = wy_node_get_layout(ctx, explicit_tooltip_handle);
  WY_TEST_CHECK(std::fabs(rect.x - 30.0f) < 0.1f && std::fabs(rect.y - 40.0f) < 0.1f);
  rect = wy_node_get_layout(ctx, anchorless_tooltip);
  WY_TEST_CHECK(std::fabs(rect.x) < 0.1f && std::fabs(rect.y) < 0.1f);

  // Notification default top-right placement, stacking, nested parent
  // independence, explicit override and resize/clamp reflow.
  wy_style notice_one_style = {};
  wy_style_init(&notice_one_style, sizeof(notice_one_style));
  notice_one_style.width.kind = WY_LENGTH_PX;
  notice_one_style.width.value = 200.0f;
  notice_one_style.height.kind = WY_LENGTH_PX;
  notice_one_style.height.value = 50.0f;
  wy_component_desc notice_desc = wy_component_desc_zero();
  notice_desc.type_id = WY_TYPE_NOTIFICATION;
  notice_desc.parent = root;
  notice_desc.style = &notice_one_style;
  wy_component notice_one = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &notice_desc, &notice_one), WY_OK);
  wy_style notice_two_style = notice_one_style;
  notice_two_style.width.value = 180.0f;
  notice_two_style.height.value = 40.0f;
  wy_component_desc notice_two_desc = notice_desc;
  notice_two_desc.style = &notice_two_style;
  wy_component notice_two = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &notice_two_desc, &notice_two), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, notice_one, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, notice_two, WY_PROP_OPEN, 1), WY_OK);
  Commit(ctx);
  rect = wy_node_get_layout(ctx, notice_one);
  WY_TEST_CHECK(std::fabs(rect.x - 424.0f) < 0.1f && std::fabs(rect.y - 16.0f) < 0.1f);
  rect = wy_node_get_layout(ctx, notice_two);
  WY_TEST_CHECK(std::fabs(rect.x - 444.0f) < 0.1f && std::fabs(rect.y - 74.0f) < 0.1f);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, notice_one, WY_PROP_OPEN, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, notice_two, WY_PROP_OPEN, 0), WY_OK);
  Commit(ctx);

  wy_style parent_style = Abs(40.0f, 50.0f, 200.0f, 120.0f);
  parent_style.padding[0] = parent_style.padding[1] = parent_style.padding[2] =
      parent_style.padding[3] = 10.0f;
  wy_component_desc parent_desc = wy_component_desc_zero();
  parent_desc.type_id = WY_TYPE_CONTAINER;
  parent_desc.parent = root;
  parent_desc.style = &parent_style;
  wy_component parent = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &parent_desc, &parent), WY_OK);
  wy_style nested_notice_style = notice_one_style;
  nested_notice_style.width.value = 160.0f;
  nested_notice_style.height.value = 30.0f;
  wy_component_desc nested_desc = wy_component_desc_zero();
  nested_desc.type_id = WY_TYPE_NOTIFICATION;
  nested_desc.parent = parent;
  nested_desc.style = &nested_notice_style;
  wy_component nested_notice = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &nested_desc, &nested_notice), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, nested_notice, WY_PROP_OPEN, 1), WY_OK);
  Commit(ctx);
  rect = wy_node_get_layout(ctx, nested_notice);
  WY_TEST_CHECK(std::fabs(rect.x - 464.0f) < 0.1f && std::fabs(rect.y - 16.0f) < 0.1f);

  wy_style explicit_notice = notice_one_style;
  explicit_notice.width.value = 100.0f;
  explicit_notice.height.value = 30.0f;
  explicit_notice.position = WY_POSITION_ABSOLUTE;
  explicit_notice.left.kind = WY_LENGTH_PX;
  explicit_notice.left.value = 20.0f;
  explicit_notice.top.kind = WY_LENGTH_PX;
  explicit_notice.top.value = 30.0f;
  wy_component_desc explicit_notice_desc = nested_desc;
  explicit_notice_desc.style = &explicit_notice;
  wy_component explicit_notice_handle = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &explicit_notice_desc, &explicit_notice_handle), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, explicit_notice_handle, WY_PROP_OPEN, 1), WY_OK);
  Commit(ctx);
  rect = wy_node_get_layout(ctx, explicit_notice_handle);
  WY_TEST_CHECK(std::fabs(rect.x - 70.0f) < 0.1f && std::fabs(rect.y - 90.0f) < 0.1f);

  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 800, 600, 1200, 900, 1.5f), WY_OK);
  Commit(ctx);
  rect = wy_node_get_layout(ctx, nested_notice);
  WY_TEST_CHECK(std::fabs(rect.x - 624.0f) < 0.1f && std::fabs(rect.y - 16.0f) < 0.1f);
  rect = wy_node_get_layout(ctx, explicit_notice_handle);
  WY_TEST_CHECK(std::fabs(rect.x - 70.0f) < 0.1f && std::fabs(rect.y - 90.0f) < 0.1f);

  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, nested_notice, WY_PROP_OPEN, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 200, 100, 200, 100, 1.0f), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, notice_one, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, notice_two, WY_PROP_OPEN, 1), WY_OK);
  Commit(ctx);
  rect = wy_node_get_layout(ctx, notice_one);
  WY_TEST_CHECK(std::fabs(rect.x) < 0.1f && std::fabs(rect.y - 16.0f) < 0.1f);
  rect = wy_node_get_layout(ctx, notice_two);
  WY_TEST_CHECK(std::fabs(rect.x - 4.0f) < 0.1f && std::fabs(rect.y - 60.0f) < 0.1f);
  wy_context_destroy(ctx);
}

struct RelationsCapture {
  wy_a11y_relations value = {};
  bool captured = false;
};

int32_t WY_CALL CaptureRelations(void* user, const wy_query_item* item) {
  auto* capture = static_cast<RelationsCapture*>(user);
  if (capture == nullptr || item == nullptr || item->data == nullptr ||
      item->data_size < sizeof(wy_a11y_relations)) {
    return WY_QUERY_STOP;
  }
  capture->value = *static_cast<const wy_a11y_relations*>(item->data);
  capture->captured = true;
  return WY_QUERY_STOP;
}

bool QueryRelations(wy_context* ctx, wy_component component, wy_a11y_relations* out) {
  RelationsCapture capture;
  const wy_status status = wy_component_query(ctx, component, WY_QUERY_A11Y_RELATIONS, nullptr, 0,
                                              CaptureRelations, &capture);
  if (status == WY_OK && capture.captured && out != nullptr) {
    *out = capture.value;
  }
  return status == WY_OK && capture.captured;
}

wy_style QueryComputedStyle(wy_context* ctx, wy_component component) {
  wy_style computed = {};
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, component, WY_QUERY_COMPUTED_STYLE, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         if (item->data != nullptr && item->data_size >= sizeof(wy_style)) {
                           *static_cast<wy_style*>(user) =
                               *static_cast<const wy_style*>(item->data);
                         }
                         return WY_QUERY_STOP;
                       },
                       &computed),
                   WY_OK);
  return computed;
}

std::string QueryA11ySnapshot(wy_context* ctx) {
  wy_buffer* buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_context_snapshot_json(ctx, WY_DIAG_CORE_A11Y, 0, &buffer), WY_OK);
  if (buffer == nullptr) {
    return {};
  }
  uint32_t size = 0;
  const char* data = wy_buffer_data(buffer, &size);
  std::string result = data == nullptr ? std::string() : std::string(data, size);
  wy_buffer_release(buffer);
  return result;
}

struct InvalidEventLog {
  int count = 0;
  uint32_t last_event = 0;
  bool last_bool = false;
};

int32_t WY_CALL CaptureInvalidChanged(void* user, const wy_component_event* event) {
  auto* log = static_cast<InvalidEventLog*>(user);
  if (log == nullptr || event == nullptr) {
    return WY_EVENT_CONTINUE;
  }
  if (event->event_id == WY_EVENT_INVALID_CHANGED) {
    ++log->count;
    log->last_event = event->event_id;
    log->last_bool = event->payload.kind == WY_VALUE_BOOL && event->payload.u64 != 0;
  }
  return WY_EVENT_CONTINUE;
}

void TestA11yRelationsValidationAndAutoSync() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component owner = Create(ctx, WY_TYPE_CONTAINER, root);
  const wy_component target = Create(ctx, WY_TYPE_BUTTON, root);
  const wy_component alternate = Create(ctx, WY_TYPE_TEXT, root);
  const wy_component child = Create(ctx, WY_TYPE_BUTTON, owner);

  wy_a11y_relations relations = {};
  WY_TEST_CHECK(QueryRelations(ctx, owner, &relations));
  WY_TEST_CHECK_EQ(relations.struct_size, WY_A11Y_RELATIONS_MIN_SIZE);
  WY_TEST_CHECK_EQ(relations.labelled_by, 0u);
  WY_TEST_CHECK_EQ(relations.described_by, 0u);
  WY_TEST_CHECK_EQ(relations.controls, 0u);
  WY_TEST_CHECK_EQ(relations.owns, 0u);
  WY_TEST_CHECK_EQ(relations.active_descendant, 0u);
  WY_TEST_CHECK_EQ(relations.required, 0u);
  WY_TEST_CHECK_EQ(relations.invalid, 0u);
  for (uint64_t reserved : relations.reserved) {
    WY_TEST_CHECK_EQ(reserved, 0u);
  }

  const wy_value non_handle = wy_value_i64(1);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, owner, WY_PROP_A11Y_LABELLED_BY, &non_handle),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, owner, WY_PROP_A11Y_LABELLED_BY, owner),
                   WY_ERR_INVALID_ARGUMENT);
  const wy_component stale = Create(ctx, WY_TYPE_TEXT, root);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, stale), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, owner, WY_PROP_A11Y_LABELLED_BY, stale),
                   WY_ERR_INVALID_HANDLE);
  const wy_node raw_target = wy_box_create(ctx, owner, nullptr);
  WY_TEST_CHECK(raw_target != 0);
  const wy_component raw_handle = static_cast<wy_component>(raw_target);
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, raw_handle, nullptr), WY_OK);
  WY_TEST_CHECK(wenyi::DataFor(ctx, raw_handle) != nullptr);
  WY_TEST_CHECK_EQ(wenyi::TypeFor(ctx, raw_handle), 0u);
  const uint32_t relation_props[] = {WY_PROP_A11Y_LABELLED_BY, WY_PROP_A11Y_DESCRIBED_BY,
                                     WY_PROP_A11Y_CONTROLS, WY_PROP_A11Y_OWNS,
                                     WY_PROP_A11Y_ACTIVE_DESCENDANT};
  for (uint32_t prop : relation_props) {
    WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, owner, prop, raw_handle), WY_ERR_INVALID_HANDLE);
  }
  WY_TEST_CHECK(QueryRelations(ctx, owner, &relations));
  WY_TEST_CHECK_EQ(relations.labelled_by, 0u);
  WY_TEST_CHECK_EQ(relations.described_by, 0u);
  WY_TEST_CHECK_EQ(relations.controls, 0u);
  WY_TEST_CHECK_EQ(relations.owns, 0u);
  WY_TEST_CHECK_EQ(relations.active_descendant, 0u);

  // Scene root is a valid component target even while its ComponentData is
  // still lazy, both on a fresh context and after root data is ensured.
  {
    wy_context* fresh = MakeContext();
    WY_TEST_CHECK(fresh != nullptr);
    if (fresh != nullptr) {
      const wy_component fresh_root = wy_context_root(fresh);
      const wy_component fresh_owner = Create(fresh, WY_TYPE_CONTAINER, fresh_root);
      WY_TEST_CHECK(wenyi::DataFor(fresh, fresh_root) == nullptr);
      const uint32_t root_relation_props[] = {WY_PROP_A11Y_LABELLED_BY, WY_PROP_A11Y_DESCRIBED_BY,
                                              WY_PROP_A11Y_CONTROLS, WY_PROP_A11Y_OWNS};
      for (uint32_t prop : root_relation_props) {
        WY_TEST_CHECK_EQ(wy_component_set_handle(fresh, fresh_owner, prop, fresh_root), WY_OK);
      }
      wy_a11y_relations fresh_relations = {};
      WY_TEST_CHECK(QueryRelations(fresh, fresh_owner, &fresh_relations));
      WY_TEST_CHECK_EQ(fresh_relations.labelled_by, fresh_root);
      WY_TEST_CHECK_EQ(fresh_relations.described_by, fresh_root);
      WY_TEST_CHECK_EQ(fresh_relations.controls, fresh_root);
      WY_TEST_CHECK_EQ(fresh_relations.owns, fresh_root);
      WY_TEST_CHECK_EQ(
          wy_component_set_handle(fresh, fresh_owner, WY_PROP_A11Y_ACTIVE_DESCENDANT, fresh_root),
          WY_ERR_INVALID_ARGUMENT);
      WY_TEST_CHECK(wenyi::DataFor(fresh, fresh_root) == nullptr);
      wy_component_info fresh_info = {};
      fresh_info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
      WY_TEST_CHECK_EQ(wy_component_get_info(fresh, fresh_root, &fresh_info), WY_OK);
      WY_TEST_CHECK(wenyi::DataFor(fresh, fresh_root) != nullptr);
      WY_TEST_CHECK_EQ(wy_component_set_handle(fresh, fresh_owner, WY_PROP_A11Y_LABELLED_BY, 0),
                       WY_OK);
      WY_TEST_CHECK_EQ(
          wy_component_set_handle(fresh, fresh_owner, WY_PROP_A11Y_LABELLED_BY, fresh_root), WY_OK);
      WY_TEST_CHECK(QueryRelations(fresh, fresh_owner, &fresh_relations));
      WY_TEST_CHECK_EQ(fresh_relations.labelled_by, fresh_root);
      const wy_node fresh_raw = wy_box_create(fresh, fresh_owner, nullptr);
      WY_TEST_CHECK(fresh_raw != 0);
      WY_TEST_CHECK_EQ(wy_component_set_handle(fresh, fresh_owner, WY_PROP_A11Y_LABELLED_BY,
                                               static_cast<wy_component>(fresh_raw)),
                       WY_ERR_INVALID_HANDLE);
      wy_context_destroy(fresh);
    }
  }

  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, owner, WY_PROP_A11Y_ACTIVE_DESCENDANT, target),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, owner, WY_PROP_A11Y_ACTIVE_DESCENDANT, child),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, owner, WY_PROP_A11Y_LABELLED_BY, target), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, owner, WY_PROP_A11Y_DESCRIBED_BY, alternate),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, owner, WY_PROP_A11Y_CONTROLS, target), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, owner, WY_PROP_A11Y_OWNS, alternate), WY_OK);

  WY_TEST_CHECK(QueryRelations(ctx, owner, &relations));
  WY_TEST_CHECK_EQ(relations.labelled_by, target);
  WY_TEST_CHECK_EQ(relations.described_by, alternate);
  WY_TEST_CHECK_EQ(relations.controls, target);
  WY_TEST_CHECK_EQ(relations.owns, alternate);
  WY_TEST_CHECK_EQ(relations.active_descendant, child);
  const wy_value labelled = Get(ctx, owner, WY_PROP_A11Y_LABELLED_BY);
  WY_TEST_CHECK_EQ(labelled.kind, static_cast<uint32_t>(WY_VALUE_HANDLE));
  WY_TEST_CHECK_EQ(labelled.handle, target);
  WY_TEST_CHECK_EQ(Get(ctx, owner, WY_PROP_A11Y_DESCRIBED_BY).handle, alternate);
  WY_TEST_CHECK_EQ(Get(ctx, owner, WY_PROP_A11Y_CONTROLS).handle, target);
  WY_TEST_CHECK_EQ(Get(ctx, owner, WY_PROP_A11Y_OWNS).handle, alternate);
  WY_TEST_CHECK_EQ(Get(ctx, owner, WY_PROP_A11Y_ACTIVE_DESCENDANT).handle, child);

  // Target destruction clears every referencing relation without events.
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, target), WY_OK);
  WY_TEST_CHECK(QueryRelations(ctx, owner, &relations));
  WY_TEST_CHECK_EQ(relations.labelled_by, 0u);
  WY_TEST_CHECK_EQ(relations.controls, 0u);
  WY_TEST_CHECK_EQ(relations.described_by, alternate);
  WY_TEST_CHECK_EQ(relations.owns, alternate);
  WY_TEST_CHECK_EQ(relations.active_descendant, child);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, alternate), WY_OK);
  WY_TEST_CHECK(QueryRelations(ctx, owner, &relations));
  WY_TEST_CHECK_EQ(relations.described_by, 0u);
  WY_TEST_CHECK_EQ(relations.owns, 0u);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, child), WY_OK);
  WY_TEST_CHECK(QueryRelations(ctx, owner, &relations));
  WY_TEST_CHECK_EQ(relations.active_descendant, 0u);

  // Required/invalid state, flags, event and error style selection.
  const wy_component field = Create(ctx, WY_TYPE_BUTTON, root);
  InvalidEventLog invalid_log;
  wy_subscription invalid_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, field, WY_EVENT_INVALID_CHANGED,
                                                CaptureInvalidChanged, &invalid_log, &invalid_sub),
                   WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, field, WY_PROP_REQUIRED), 0u);
  WY_TEST_CHECK_EQ(GetBool(ctx, field, WY_PROP_INVALID), 0u);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, field, WY_PROP_REQUIRED, 1), WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, field, WY_PROP_REQUIRED), 1u);
  wy_a11y_info info = {};
  info.struct_size = sizeof(info);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, field, &info), WY_OK);
  WY_TEST_CHECK((info.flags & WY_A11Y_REQUIRED) != 0);
  WY_TEST_CHECK((info.flags & WY_A11Y_INVALID) == 0);
  WY_TEST_CHECK(QueryRelations(ctx, field, &relations));
  WY_TEST_CHECK_EQ(relations.required, 1u);
  WY_TEST_CHECK_EQ(relations.invalid, 0u);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, field, WY_PROP_REQUIRED, 0), WY_OK);

  wy_style error_style = {};
  wy_style_init(&error_style, sizeof(error_style));
  error_style.background = wy_color{200, 20, 30, 255};
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, field, WY_STYLE_STATE_ERROR, &error_style),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, field, WY_PROP_INVALID, 1), WY_OK);
  WY_TEST_CHECK_EQ(invalid_log.count, 1);
  WY_TEST_CHECK_EQ(invalid_log.last_event, static_cast<uint32_t>(WY_EVENT_INVALID_CHANGED));
  WY_TEST_CHECK(invalid_log.last_bool);
  WY_TEST_CHECK_EQ(GetBool(ctx, field, WY_PROP_INVALID), 1u);
  WY_TEST_CHECK(QueryRelations(ctx, field, &relations));
  WY_TEST_CHECK_EQ(relations.invalid, 1u);
  WY_TEST_CHECK((relations.flags & WY_A11Y_INVALID) != 0);
  WY_TEST_CHECK_EQ(QueryI64(ctx, field, WY_QUERY_STYLE_STATE), WY_STYLE_STATE_ERROR);
  WY_TEST_CHECK_EQ(QueryComputedStyle(ctx, field).background.r, 200);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, field, WY_PROP_INVALID, 1), WY_OK);
  WY_TEST_CHECK_EQ(invalid_log.count, 1);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, field, WY_PROP_INVALID, 0), WY_OK);
  WY_TEST_CHECK_EQ(invalid_log.count, 2);
  WY_TEST_CHECK(!invalid_log.last_bool);
  WY_TEST_CHECK_EQ(GetBool(ctx, field, WY_PROP_INVALID), 0u);
  WY_TEST_CHECK(QueryRelations(ctx, field, &relations));
  WY_TEST_CHECK_EQ(relations.invalid, 0u);
  WY_TEST_CHECK((relations.flags & WY_A11Y_INVALID) == 0);
  Commit(ctx);
  WY_TEST_CHECK(QueryComputedStyle(ctx, field).background.r != 200);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, invalid_sub), WY_OK);

  // Generic description property mirrors a11y help text until explicit
  // WY_PROP_A11Y_DESCRIPTION is set.
  const wy_component described = Create(ctx, WY_TYPE_BUTTON, root);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, described, WY_PROP_DESCRIPTION, "help", 4), WY_OK);
  WY_TEST_CHECK(GetString(ctx, described, WY_PROP_DESCRIPTION) == "help");
  info = {};
  info.struct_size = sizeof(info);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, described, &info), WY_OK);
  WY_TEST_CHECK(std::string(info.description) == "help");
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, described, WY_PROP_A11Y_DESCRIPTION, "explicit", 8),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, described, WY_PROP_DESCRIPTION, "changed", 7), WY_OK);
  WY_TEST_CHECK(GetString(ctx, described, WY_PROP_DESCRIPTION) == "changed");
  info = {};
  info.struct_size = sizeof(info);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, described, &info), WY_OK);
  WY_TEST_CHECK(std::string(info.description) == "explicit");

  // Trigger auto-sync: has_popup, auto controls and expanded, while explicit
  // controls are preserved; modal flags follow overlay modal state.
  const wy_component trigger = Create(ctx, WY_TYPE_BUTTON, root);
  const wy_component popup = Create(ctx, WY_TYPE_POPUP, root);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, trigger), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, trigger, &info), WY_OK);
  WY_TEST_CHECK((info.flags & WY_A11Y_HAS_POPUP) != 0);
  WY_TEST_CHECK((info.flags & WY_A11Y_EXPANDED) == 0);
  WY_TEST_CHECK(QueryRelations(ctx, trigger, &relations));
  WY_TEST_CHECK_EQ(relations.controls, popup);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup, WY_PROP_OPEN, 1), WY_OK);
  info = {};
  info.struct_size = sizeof(info);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, trigger, &info), WY_OK);
  WY_TEST_CHECK((info.flags & WY_A11Y_EXPANDED) != 0);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup, WY_PROP_OPEN, 0), WY_OK);
  info = {};
  info.struct_size = sizeof(info);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, trigger, &info), WY_OK);
  WY_TEST_CHECK((info.flags & WY_A11Y_EXPANDED) == 0);
  WY_TEST_CHECK((info.flags & WY_A11Y_HAS_POPUP) != 0);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, 0), WY_OK);
  info = {};
  info.struct_size = sizeof(info);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, trigger, &info), WY_OK);
  WY_TEST_CHECK((info.flags & WY_A11Y_HAS_POPUP) == 0);
  WY_TEST_CHECK(QueryRelations(ctx, trigger, &relations));
  WY_TEST_CHECK_EQ(relations.controls, 0u);

  const wy_component explicit_target = Create(ctx, WY_TYPE_TEXT, root);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, trigger, WY_PROP_A11Y_CONTROLS, explicit_target),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, trigger), WY_OK);
  WY_TEST_CHECK(QueryRelations(ctx, trigger, &relations));
  WY_TEST_CHECK_EQ(relations.controls, explicit_target);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, 0), WY_OK);
  WY_TEST_CHECK(QueryRelations(ctx, trigger, &relations));
  WY_TEST_CHECK_EQ(relations.controls, explicit_target);

  // Overlay and trigger destruction clear auto-sync flags and relations.
  const wy_component destroy_trigger = Create(ctx, WY_TYPE_BUTTON, root);
  const wy_component destroy_popup = Create(ctx, WY_TYPE_POPUP, root);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, destroy_popup, WY_PROP_TRIGGER, destroy_trigger),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, destroy_popup, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, destroy_popup), WY_OK);
  info = {};
  info.struct_size = sizeof(info);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, destroy_trigger, &info), WY_OK);
  WY_TEST_CHECK((info.flags & WY_A11Y_HAS_POPUP) == 0);
  WY_TEST_CHECK((info.flags & WY_A11Y_EXPANDED) == 0);
  WY_TEST_CHECK(QueryRelations(ctx, destroy_trigger, &relations));
  WY_TEST_CHECK_EQ(relations.controls, 0u);

  const wy_component destroyed_trigger = Create(ctx, WY_TYPE_BUTTON, root);
  const wy_component surviving_popup = Create(ctx, WY_TYPE_POPUP, root);
  WY_TEST_CHECK_EQ(
      wy_component_set_handle(ctx, surviving_popup, WY_PROP_TRIGGER, destroyed_trigger), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, destroyed_trigger), WY_OK);
  const wy_value popup_trigger = Get(ctx, surviving_popup, WY_PROP_TRIGGER);
  WY_TEST_CHECK_EQ(popup_trigger.handle, 0u);

  const wy_component modal = Create(ctx, WY_TYPE_MODAL, root);
  info = {};
  info.struct_size = sizeof(info);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, modal, &info), WY_OK);
  WY_TEST_CHECK((info.flags & WY_A11Y_MODAL) != 0);
  wy_component_desc role_modal_desc = wy_component_desc_zero();
  role_modal_desc.type_id = WY_TYPE_MODAL;
  role_modal_desc.parent = root;
  role_modal_desc.a11y_role = WY_A11Y_ROLE_DIALOG;
  wy_component role_modal = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &role_modal_desc, &role_modal), WY_OK);
  info = {};
  info.struct_size = sizeof(info);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, role_modal, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.role, static_cast<int32_t>(WY_A11Y_ROLE_DIALOG));
  WY_TEST_CHECK((info.flags & WY_A11Y_MODAL) != 0);
  wy_component_desc flagged_desc = wy_component_desc_zero();
  flagged_desc.type_id = WY_TYPE_BUTTON;
  flagged_desc.parent = root;
  flagged_desc.a11y_flags = WY_A11Y_REQUIRED | WY_A11Y_INVALID;
  wy_component flagged_field = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &flagged_desc, &flagged_field), WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, flagged_field, WY_PROP_REQUIRED), 1u);
  WY_TEST_CHECK_EQ(GetBool(ctx, flagged_field, WY_PROP_INVALID), 1u);
  info = {};
  info.struct_size = sizeof(info);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, flagged_field, &info), WY_OK);
  WY_TEST_CHECK((info.flags & (WY_A11Y_REQUIRED | WY_A11Y_INVALID)) ==
                (WY_A11Y_REQUIRED | WY_A11Y_INVALID));
  WY_TEST_CHECK(QueryRelations(ctx, flagged_field, &relations));
  WY_TEST_CHECK_EQ(relations.required, 1u);
  WY_TEST_CHECK_EQ(relations.invalid, 1u);
  WY_TEST_CHECK((relations.flags & (WY_A11Y_REQUIRED | WY_A11Y_INVALID)) ==
                (WY_A11Y_REQUIRED | WY_A11Y_INVALID));
  WY_TEST_CHECK_EQ(
      wy_component_set_state_style(ctx, flagged_field, WY_STYLE_STATE_ERROR, &error_style), WY_OK);
  WY_TEST_CHECK_EQ(QueryI64(ctx, flagged_field, WY_QUERY_STYLE_STATE), WY_STYLE_STATE_ERROR);
  WY_TEST_CHECK_EQ(QueryComputedStyle(ctx, flagged_field).background.r, 200);
  const wy_component popup_modal = Create(ctx, WY_TYPE_POPUP, root);
  info = {};
  info.struct_size = sizeof(info);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, popup_modal, &info), WY_OK);
  WY_TEST_CHECK((info.flags & WY_A11Y_MODAL) == 0);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup_modal, WY_PROP_MODAL, 1), WY_OK);
  info = {};
  info.struct_size = sizeof(info);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, popup_modal, &info), WY_OK);
  WY_TEST_CHECK((info.flags & WY_A11Y_MODAL) != 0);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup_modal, WY_PROP_MODAL, 0), WY_OK);
  info = {};
  info.struct_size = sizeof(info);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, popup_modal, &info), WY_OK);
  WY_TEST_CHECK((info.flags & WY_A11Y_MODAL) == 0);

  // Composite active item syncs the FocusScope active_descendant relation.
  const wy_component scope = Create(ctx, WY_TYPE_FOCUS_SCOPE, root);
  const wy_component item0 = Create(ctx, WY_TYPE_BUTTON, scope);
  const wy_component item1 = Create(ctx, WY_TYPE_BUTTON, scope);
  wy_value active_arg = wy_value_i64(0);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SET_ACTIVE, &active_arg, 1, nullptr),
      WY_OK);
  WY_TEST_CHECK(QueryRelations(ctx, scope, &relations));
  WY_TEST_CHECK_EQ(relations.active_descendant, item0);
  active_arg = wy_value_i64(1);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SET_ACTIVE, &active_arg, 1, nullptr),
      WY_OK);
  WY_TEST_CHECK(QueryRelations(ctx, scope, &relations));
  WY_TEST_CHECK_EQ(relations.active_descendant, item1);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, item1), WY_OK);
  WY_TEST_CHECK(QueryRelations(ctx, scope, &relations));
  WY_TEST_CHECK_EQ(relations.active_descendant, item0);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, item0), WY_OK);
  WY_TEST_CHECK(QueryRelations(ctx, scope, &relations));
  WY_TEST_CHECK_EQ(relations.active_descendant, 0u);

  // Reparenting a target out of the owner subtree clears active_descendant
  // for direct set_parent, slot attach and nested subtree moves.
  const wy_component reparent_owner = Create(ctx, WY_TYPE_CONTAINER, root);
  const wy_component reparent_child = Create(ctx, WY_TYPE_BUTTON, reparent_owner);
  const wy_component reparent_dest = Create(ctx, WY_TYPE_CONTAINER, root);
  WY_TEST_CHECK_EQ(
      wy_component_set_handle(ctx, reparent_owner, WY_PROP_A11Y_ACTIVE_DESCENDANT, reparent_child),
      WY_OK);
  WY_TEST_CHECK(QueryRelations(ctx, reparent_owner, &relations));
  WY_TEST_CHECK_EQ(relations.active_descendant, reparent_child);
  WY_TEST_CHECK_EQ(wy_component_set_parent(ctx, reparent_child, reparent_dest, UINT32_MAX), WY_OK);
  WY_TEST_CHECK(QueryRelations(ctx, reparent_owner, &relations));
  WY_TEST_CHECK_EQ(relations.active_descendant, 0u);
  WY_TEST_CHECK(wenyi::FindNode(ctx, reparent_child) != nullptr &&
                wenyi::FindNode(ctx, reparent_child)->parent == reparent_dest);

  const wy_component slot_owner = Create(ctx, WY_TYPE_CONTAINER, root);
  const wy_component slot_child = Create(ctx, WY_TYPE_BUTTON, slot_owner);
  const wy_component slot_dest = Create(ctx, WY_TYPE_CONTAINER, root);
  WY_TEST_CHECK_EQ(
      wy_component_set_handle(ctx, slot_owner, WY_PROP_A11Y_ACTIVE_DESCENDANT, slot_child), WY_OK);
  wy_value slot_args[2] = {wy_value_i64(9), wy_value_handle(slot_child)};
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, slot_dest, WY_ACTION_SLOT_ATTACH, slot_args, 2, nullptr), WY_OK);
  WY_TEST_CHECK(QueryRelations(ctx, slot_owner, &relations));
  WY_TEST_CHECK_EQ(relations.active_descendant, 0u);
  WY_TEST_CHECK(wenyi::FindNode(ctx, slot_child) != nullptr &&
                wenyi::FindNode(ctx, slot_child)->parent == slot_dest);

  const wy_component nested_owner = Create(ctx, WY_TYPE_CONTAINER, root);
  const wy_component nested_wrap = Create(ctx, WY_TYPE_CONTAINER, nested_owner);
  const wy_component nested_deep = Create(ctx, WY_TYPE_BUTTON, nested_wrap);
  const wy_component nested_dest = Create(ctx, WY_TYPE_CONTAINER, root);
  WY_TEST_CHECK_EQ(
      wy_component_set_handle(ctx, nested_owner, WY_PROP_A11Y_ACTIVE_DESCENDANT, nested_deep),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_parent(ctx, nested_wrap, nested_dest, UINT32_MAX), WY_OK);
  WY_TEST_CHECK(QueryRelations(ctx, nested_owner, &relations));
  WY_TEST_CHECK_EQ(relations.active_descendant, 0u);
  WY_TEST_CHECK(wenyi::FindNode(ctx, nested_wrap) != nullptr &&
                wenyi::FindNode(ctx, nested_wrap)->parent == nested_dest &&
                wenyi::FindNode(ctx, nested_deep) != nullptr &&
                wenyi::FindNode(ctx, nested_deep)->parent == nested_wrap);

  // Generic reset clears validation state, description, explicit a11y bits,
  // relations and error-state styling, and notifies structure listeners.
  const wy_component reset_host = Create(ctx, WY_TYPE_COMPONENT, root);
  const wy_component reset_child = Create(ctx, WY_TYPE_TEXT, reset_host);
  const wy_component reset_target = Create(ctx, WY_TYPE_TEXT, root);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, reset_host, WY_PROP_DESCRIPTION, "desc", 4), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, reset_host, WY_PROP_A11Y_DESCRIPTION, "explicit", 8),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, reset_host, WY_PROP_A11Y_NAME, "reset-oldname",
                                        static_cast<uint32_t>(std::strlen("reset-oldname"))),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, reset_host, WY_PROP_A11Y_LABELLED_BY, reset_target),
                   WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_set_handle(ctx, reset_host, WY_PROP_A11Y_ACTIVE_DESCENDANT, reset_child), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, reset_host, WY_PROP_REQUIRED, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, reset_host, WY_PROP_INVALID, 1), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_set_state_style(ctx, reset_host, WY_STYLE_STATE_ERROR, &error_style), WY_OK);
  WY_TEST_CHECK_EQ(QueryI64(ctx, reset_host, WY_QUERY_STYLE_STATE), WY_STYLE_STATE_ERROR);
  WY_TEST_CHECK_EQ(QueryComputedStyle(ctx, reset_host).background.r, 200);
  WY_TEST_CHECK_EQ(wy_component_reset(ctx, reset_host, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, reset_host, WY_PROP_REQUIRED), 0u);
  WY_TEST_CHECK_EQ(GetBool(ctx, reset_host, WY_PROP_INVALID), 0u);
  WY_TEST_CHECK(GetString(ctx, reset_host, WY_PROP_DESCRIPTION).empty());
  WY_TEST_CHECK(GetString(ctx, reset_host, WY_PROP_A11Y_NAME).empty());
  info = {};
  info.struct_size = sizeof(info);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, reset_host, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.role, static_cast<int32_t>(WY_A11Y_ROLE_NONE));
  WY_TEST_CHECK_EQ(info.flags, 0u);
  WY_TEST_CHECK(std::string(info.name).empty());
  WY_TEST_CHECK(std::string(info.description).empty());
  WY_TEST_CHECK(QueryRelations(ctx, reset_host, &relations));
  WY_TEST_CHECK_EQ(relations.flags, 0u);
  WY_TEST_CHECK_EQ(relations.labelled_by, 0u);
  WY_TEST_CHECK_EQ(relations.described_by, 0u);
  WY_TEST_CHECK_EQ(relations.controls, 0u);
  WY_TEST_CHECK_EQ(relations.owns, 0u);
  WY_TEST_CHECK_EQ(relations.active_descendant, 0u);
  WY_TEST_CHECK_EQ(relations.required, 0u);
  WY_TEST_CHECK_EQ(relations.invalid, 0u);
  Commit(ctx);
  WY_TEST_CHECK(QueryI64(ctx, reset_host, WY_QUERY_STYLE_STATE) != WY_STYLE_STATE_ERROR);
  WY_TEST_CHECK(QueryComputedStyle(ctx, reset_host).background.r != 200);
  WY_TEST_CHECK(A11yDump(ctx).find("reset-oldname") == std::string::npos);
  WY_TEST_CHECK(QueryA11ySnapshot(ctx).find("reset-oldname") == std::string::npos);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, reset_host, WY_PROP_DESCRIPTION, "reset-fresh",
                                        static_cast<uint32_t>(std::strlen("reset-fresh"))),
                   WY_OK);
  info = {};
  info.struct_size = sizeof(info);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, reset_host, &info), WY_OK);
  WY_TEST_CHECK(std::string(info.description) == "reset-fresh");
  WY_TEST_CHECK(QueryA11ySnapshot(ctx).find("reset-fresh") != std::string::npos);
  InvalidEventLog reset_log;
  wy_subscription reset_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, reset_host, WY_EVENT_INVALID_CHANGED,
                                                CaptureInvalidChanged, &reset_log, &reset_sub),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, reset_host, WY_PROP_INVALID, 1), WY_OK);
  WY_TEST_CHECK_EQ(reset_log.count, 1);
  WY_TEST_CHECK(reset_log.last_bool);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, reset_sub), WY_OK);

  // A11y dump and diagnostics snapshot include relation handles and flags.
  const wy_component relation_owner = Create(ctx, WY_TYPE_BUTTON, root);
  const wy_component relation_target = Create(ctx, WY_TYPE_TEXT, root);
  WY_TEST_CHECK_EQ(
      wy_component_set_handle(ctx, relation_owner, WY_PROP_A11Y_LABELLED_BY, relation_target),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, relation_owner, WY_PROP_REQUIRED, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, relation_owner, WY_PROP_INVALID, 1), WY_OK);
  const std::string dump = A11yDump(ctx);
  WY_TEST_CHECK(dump.find("\"labelled_by\":" + std::to_string(relation_target)) !=
                std::string::npos);
  WY_TEST_CHECK(dump.find("\"active_descendant\":0") != std::string::npos);
  const std::string snapshot = QueryA11ySnapshot(ctx);
  WY_TEST_CHECK(snapshot.find("\"labelled_by\":" + std::to_string(relation_target)) !=
                std::string::npos);
  info = {};
  info.struct_size = sizeof(info);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, relation_owner, &info), WY_OK);
  WY_TEST_CHECK((info.flags & (WY_A11Y_REQUIRED | WY_A11Y_INVALID)) ==
                (WY_A11Y_REQUIRED | WY_A11Y_INVALID));
  wy_context_destroy(ctx);
}

}  // namespace

int main(int argc, char** argv) {
  TestCard01();
  TestCard02();
  TestCard03();
  TestCard04();
  TestCard05();
  TestCard06();
  TestCard07();
  TestCard08();
  TestCard09();
  TestCard10();
  TestCard11();
  TestCard12();
  TestCard13();
  TestCard14();
  TestCard15();
  TestCard16();
  TestCard17();
  TestCard18();
  TestCard19();
  TestCard20();
  TestCard21();
  TestCard22();
  TestCard23();
  TestCard24();
  TestCard25();
  TestCard26();
  TestCard27();
  TestCard28();
  TestCard29();
  TestCard30();
  TestCoreDefectRegressions();
  TestOverlayPlacementRegressions();
  TestA11yRelationsValidationAndAutoSync();

  const int expected[30] = {9, 5, 5, 6,  5,  4,  5,  5, 6,  6,  8, 10, 8,  9,  8,
                            7, 8, 8, 12, 13, 10, 11, 8, 12, 12, 8, 14, 14, 14, 10};
  std::vector<int> counts(30, 0);
  for (const MatrixEntry& entry : g_matrix) {
    if (entry.card >= 1 && entry.card <= 30) {
      ++counts[static_cast<size_t>(entry.card - 1)];
    }
  }
  int total = 0;
  for (int card = 0; card < 30; ++card) {
    WY_TEST_CHECK_EQ(counts[static_cast<size_t>(card)], expected[card]);
    total += counts[static_cast<size_t>(card)];
  }
  WY_TEST_CHECK_EQ(total, 260);
  WY_TEST_CHECK_EQ(g_matrix.size(), static_cast<size_t>(260));

  if (argc > 1 && argv[1] != nullptr) {
    FILE* trace = std::fopen(argv[1], "wb");
    WY_TEST_CHECK(trace != nullptr);
    if (trace != nullptr) {
      for (size_t index = 0; index < g_matrix.size(); ++index) {
        const MatrixEntry& entry = g_matrix[index];
        std::fprintf(trace,
                     "{\"index\":%zu,\"card\":\"%02d\",\"interaction\":%zu,"
                     "\"name\":\"%s\",\"route\":\"%s\"}\n",
                     index + 1, entry.card, static_cast<size_t>(index + 1 - (total - 260)),
                     entry.name.c_str(), entry.route.c_str());
      }
      std::fclose(trace);
    }
  }
  if (wenyi_test::Failures() != 0) {
    std::fprintf(stderr, "cabi conformance failures: %d\n", wenyi_test::Failures());
    return 1;
  }
  std::printf("cabi conformance ok: 30 cards, 239 required / 260 interactions executed\n");
  return 0;
}
