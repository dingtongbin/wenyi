// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// CABI-002 Property/Event/Action/Query communication conformance target.
// Covers owner-thread rules, typed userdata/subscription handles, reentrancy,
// raw pointer/key/wheel/IME/focus/drag records, capture/target/bubble phases,
// hover/pressed/scrollbar-drag state, and app/context post/wake/subscriptions
// through the existing public C ABI tiers.
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

namespace {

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

wy_style AbsoluteStyle(float x, float y, float w, float h) {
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

wy_value ReadValue(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
  return value;
}

bool IsString(const wy_value& value, const char* expected) {
  return value.kind == WY_VALUE_STR && value.str.data != nullptr &&
         value.str.len == static_cast<uint32_t>(std::strlen(expected)) &&
         std::memcmp(value.str.data, expected, value.str.len) == 0;
}

void TestPropertyContact() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_component button = 0;
  WY_TEST_CHECK_EQ(wy_button_create(ctx, root, "Initial", &button), WY_OK);
  WY_TEST_CHECK(button != 0);
  wy_str label = {};
  WY_TEST_CHECK_EQ(wy_button_get_label(ctx, button, &label), WY_OK);
  WY_TEST_CHECK(label.len == 7 && std::memcmp(label.data, "Initial", 7) == 0);
  WY_TEST_CHECK_EQ(wy_button_set_label(ctx, button, "Next", 4), WY_OK);
  WY_TEST_CHECK_EQ(wy_button_get_label(ctx, button, &label), WY_OK);
  WY_TEST_CHECK(label.len == 4 && std::memcmp(label.data, "Next", 4) == 0);

  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, button, WY_PROP_OPACITY, 0.5), WY_OK);
  WY_TEST_CHECK(std::fabs(ReadValue(ctx, button, WY_PROP_OPACITY).f64 - 0.5) < 1e-6);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_ENABLED, 1), WY_OK);
  WY_TEST_CHECK_EQ(ReadValue(ctx, button, WY_PROP_ENABLED).u64, 1u);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_TEXT_SIZE, 18), WY_OK);
  WY_TEST_CHECK(std::fabs(ReadValue(ctx, button, WY_PROP_TEXT_SIZE).f64 - 18.0) < 1e-6);

  /* set_many validates every entry before applying anything. */
  wy_prop batch[2] = {wy_prop_zero(), wy_prop_zero()};
  batch[0].id = WY_PROP_OPACITY;
  batch[0].value = wy_value_f64(0.25);
  batch[1].id = WY_PROP_LABEL;
  batch[1].value = wy_value_i64(7); /* wrong kind */
  WY_TEST_CHECK_EQ(wy_component_set_many(ctx, button, batch, 2), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(std::fabs(ReadValue(ctx, button, WY_PROP_OPACITY).f64 - 0.5) < 1e-6);
  batch[1].value = wy_value_str("Batch", 5);
  WY_TEST_CHECK_EQ(wy_component_set_many(ctx, button, batch, 2), WY_OK);
  WY_TEST_CHECK(std::fabs(ReadValue(ctx, button, WY_PROP_OPACITY).f64 - 0.25) < 1e-6);
  WY_TEST_CHECK(IsString(ReadValue(ctx, button, WY_PROP_LABEL), "Batch"));

  wy_prop reads[2] = {wy_prop_zero(), wy_prop_zero()};
  reads[0].id = WY_PROP_OPACITY;
  reads[1].id = WY_PROP_LABEL;
  WY_TEST_CHECK_EQ(wy_component_get_many(ctx, button, reads, 2), WY_OK);
  WY_TEST_CHECK(std::fabs(reads[0].value.f64 - 0.25) < 1e-6);
  WY_TEST_CHECK(IsString(reads[1].value, "Batch"));
  wy_prop partial[2] = {wy_prop_zero(), wy_prop_zero()};
  partial[0].id = WY_PROP_OPACITY;
  partial[1].id = 0xF000;
  partial[1].value = wy_value_i64(123);
  WY_TEST_CHECK_EQ(wy_component_get_many(ctx, button, partial, 2), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK(partial[1].value.i64 == 123);
  WY_TEST_CHECK_EQ(wy_component_set_many(ctx, 0, batch, 2), WY_ERR_INVALID_HANDLE);

  /* Reset restores defaults; read-only/wrong-kind/range/unknown are rejected. */
  WY_TEST_CHECK_EQ(wy_component_reset(ctx, button, WY_PROP_OPACITY), WY_OK);
  WY_TEST_CHECK(std::fabs(ReadValue(ctx, button, WY_PROP_OPACITY).f64 - 1.0) < 1e-6);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, button, WY_PROP_OPACITY, 2.0),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, button, WY_PROP_OPACITY, NAN),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, button, WY_PROP_OPACITY, nullptr),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, 0xF000, 1), WY_ERR_NOT_FOUND);
  wy_value wrong = wy_value_str("not-bool", 8);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, button, WY_PROP_ENABLED, &wrong), WY_ERR_INVALID_ARGUMENT);
  wy_value layout = wy_value_rect(wy_rect{0, 0, 10, 10});
  WY_TEST_CHECK_EQ(wy_component_set(ctx, button, WY_PROP_LAYOUT_RECT, &layout), WY_ERR_READ_ONLY);
  wy_value style_value = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_set(ctx, button, WY_PROP_STYLE, &style_value), WY_ERR_READ_ONLY);

  /* Strings are copied, validated and borrowed on output. */
  char mutable_text[8] = "copied!";
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, button, WY_PROP_LABEL, mutable_text, 7), WY_OK);
  mutable_text[0] = 'X';
  WY_TEST_CHECK(IsString(ReadValue(ctx, button, WY_PROP_LABEL), "copied!"));
  const char invalid_utf8[] = {'a', static_cast<char>(0xFF), 'b'};
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, button, WY_PROP_LABEL, invalid_utf8, 3),
                   WY_ERR_INVALID_ARGUMENT);
  const char embedded_nul[] = {'a', '\0', 'b'};
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, button, WY_PROP_LABEL, embedded_nul, 3),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_reset(ctx, button, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_ENABLED, 1), WY_OK);

  /* Value ownership helpers. */
  wy_value source = wy_value_str("owned", 5);
  wy_value copy = wy_value_none();
  WY_TEST_CHECK_EQ(wy_value_copy(&copy, &source), WY_OK);
  WY_TEST_CHECK((copy.flags & WY_VALUE_FLAG_OWNED) != 0);
  WY_TEST_CHECK_EQ(wy_value_equal(&source, &copy), 1);
  WY_TEST_CHECK_EQ(wy_value_release(&copy), WY_OK);
  WY_TEST_CHECK_EQ(wy_value_release(&copy), WY_ERR_INVALID_STATE);

  /* Style, state style, text style and a11y set/get. */
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.background = wy_color{1, 2, 3, 255};
  style.opacity = 0.75f;
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, button, &style), WY_OK);
  wy_style style_out = {};
  style_out.struct_size = sizeof(style_out);
  WY_TEST_CHECK_EQ(wy_component_get_style(ctx, button, &style_out), WY_OK);
  WY_TEST_CHECK_EQ(style_out.background.g, 2);
  WY_TEST_CHECK_EQ(wy_component_clear_state_style(ctx, button, WY_STYLE_STATE_HOVER),
                   WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, button, WY_STYLE_STATE_HOVER, &style), WY_OK);
  wy_style state_out = {};
  state_out.struct_size = sizeof(state_out);
  WY_TEST_CHECK_EQ(wy_component_get_state_style(ctx, button, WY_STYLE_STATE_HOVER, &state_out),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_clear_state_style(ctx, button, WY_STYLE_STATE_HOVER), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get_state_style(ctx, button, WY_STYLE_STATE_HOVER, &state_out),
                   WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, button, WY_STYLE_STATE_HOVER, &style), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, button, WY_STYLE_STATE_HOVER, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get_state_style(ctx, button, WY_STYLE_STATE_HOVER, &state_out),
                   WY_ERR_NOT_FOUND);
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 21.0f;
  WY_TEST_CHECK_EQ(wy_component_set_text_style(ctx, button, &text_style), WY_OK);
  wy_text_style text_out = {};
  text_out.struct_size = sizeof(text_out);
  WY_TEST_CHECK_EQ(wy_component_get_text_style(ctx, button, &text_out), WY_OK);
  WY_TEST_CHECK(std::fabs(text_out.size - 21.0f) < 1e-4f);
  wy_a11y_info a11y = {};
  a11y.struct_size = sizeof(a11y);
  a11y.role = WY_A11Y_ROLE_BUTTON;
  a11y.flags = WY_A11Y_FOCUSABLE | WY_A11Y_DISABLED;
  a11y.name = "Action";
  a11y.description = "Runs the action";
  a11y.value_now = 0.5f;
  WY_TEST_CHECK_EQ(wy_component_set_a11y(ctx, button, &a11y), WY_OK);
  wy_a11y_info a11y_out = {};
  a11y_out.struct_size = sizeof(a11y_out);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, button, &a11y_out), WY_OK);
  WY_TEST_CHECK_EQ(a11y_out.role, WY_A11Y_ROLE_BUTTON);
  WY_TEST_CHECK((a11y_out.flags & WY_A11Y_DISABLED) != 0);
  WY_TEST_CHECK_EQ(wy_component_reset(ctx, button, WY_PROP_STYLE), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get_style(ctx, button, &style_out), WY_ERR_NOT_FOUND);

  /* Reparenting preserves identity and rejects cycles/cross-parent roots. */
  const wy_component first = CreateType(ctx, WY_TYPE_CONTAINER, root);
  const wy_component second = CreateType(ctx, WY_TYPE_CONTAINER, root);
  const wy_component child = CreateType(ctx, WY_TYPE_TEXT, first);
  WY_TEST_CHECK_EQ(wy_component_set_parent(ctx, child, second, 0), WY_OK);
  wy_component_info info = {};
  info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_get_info(ctx, child, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.parent, second);
  WY_TEST_CHECK_EQ(wy_component_set_parent(ctx, second, child, 0), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_set_parent(ctx, child, 999999, 0), WY_ERR_INVALID_HANDLE);

  /* Owner-thread rejection: mutations from a worker do not take effect. */
  const double opacity_before_worker = ReadValue(ctx, button, WY_PROP_OPACITY).f64;
  std::atomic<int> set_status{0};
  std::atomic<int> get_status{0};
  std::atomic<int> subscribe_status{0};
  std::atomic<int> unsubscribe_status{0};
  wy_subscription worker_sub = 0;
  std::thread worker([&]() {
    set_status.store(static_cast<int>(wy_component_set_f64(ctx, button, WY_PROP_OPACITY, 0.1)));
    wy_value value = wy_value_zero();
    get_status.store(static_cast<int>(wy_component_get(ctx, button, WY_PROP_OPACITY, &value)));
    wy_component_event_fn fn = [](void*, const wy_component_event*) -> int32_t {
      return WY_EVENT_CONTINUE;
    };
    subscribe_status.store(static_cast<int>(
        wy_component_subscribe(ctx, button, WY_EVENT_CLASS_ALL, 0, fn, nullptr, &worker_sub)));
    unsubscribe_status.store(static_cast<int>(wy_component_unsubscribe(ctx, 12345)));
  });
  worker.join();
  WY_TEST_CHECK_EQ(set_status.load(), static_cast<int>(WY_ERR_WRONG_THREAD));
  WY_TEST_CHECK_EQ(get_status.load(), static_cast<int>(WY_ERR_WRONG_THREAD));
  WY_TEST_CHECK_EQ(subscribe_status.load(), static_cast<int>(WY_ERR_WRONG_THREAD));
  WY_TEST_CHECK_EQ(unsubscribe_status.load(), static_cast<int>(WY_ERR_WRONG_THREAD));
  WY_TEST_CHECK(std::fabs(ReadValue(ctx, button, WY_PROP_OPACITY).f64 - opacity_before_worker) <
                1e-6);
  wy_context_destroy(ctx);
}

struct EventLog {
  struct Record {
    int32_t user_tag = 0;
    uint32_t event_id = 0;
    uint32_t event_class = 0;
    uint32_t phase = 0;
    uint32_t flags = 0;
    wy_component target = 0;
    wy_component current_target = 0;
    int64_t payload_i64 = 0;
    uint64_t payload_u64 = 0;
    double payload_f64 = 0.0;
    int32_t payload_kind = 0;
    float x = 0.0f;
    float y = 0.0f;
    float dx = 0.0f;
    float dy = 0.0f;
    int32_t button = 0;
    int32_t key = 0;
    int32_t pointer_type = 0;
    int32_t selection_start = 0;
    int32_t composition_start = 0;
    int32_t candidate_count = 0;
    int32_t selected_candidate = 0;
    std::string text;
    std::vector<std::string> strings;
  };
  std::vector<Record> records;
  wy_context* ctx = nullptr;
  wy_component destroy_target = 0;
  wy_status destroy_status = WY_OK;
  wy_subscription unsubscribe_handle = 0;
  wy_status unsubscribe_status = WY_OK;
  wy_subscription* create_subscription_out = nullptr;
  wy_component subscribe_target = 0;
  wy_status subscribe_status = WY_OK;
  int32_t return_decision = WY_EVENT_CONTINUE;
  bool request_reentrant_pump = false;
  wy_app* nested_app = nullptr;
  wy_status nested_pump_status = WY_OK;
};

int32_t WY_CALL RecordEvent(void* user, const wy_component_event* event) {
  auto* log = static_cast<EventLog*>(user);
  if (log == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  EventLog::Record record;
  record.user_tag = 1;
  record.event_id = event->event_id;
  record.event_class = event->event_class;
  record.phase = event->phase;
  record.flags = event->flags;
  record.target = event->target;
  record.current_target = event->current_target;
  record.payload_kind = static_cast<int32_t>(event->payload.kind);
  record.payload_i64 = event->payload.i64;
  record.payload_u64 = event->payload.u64;
  record.payload_f64 = event->payload.f64;
  record.x = event->pointer_x;
  record.y = event->pointer_y;
  record.dx = event->delta_x;
  record.dy = event->delta_y;
  record.button = event->button;
  record.key = event->key;
  record.pointer_type = event->pointer_type;
  record.selection_start = event->selection_start;
  record.composition_start = event->composition_start;
  record.candidate_count = event->candidate_count;
  record.selected_candidate = event->selected_candidate;
  if (event->text.len != 0 && event->text.data != nullptr) {
    record.text.assign(event->text.data, event->text.len);
  }
  for (uint32_t index = 0; index < event->string_count && event->strings != nullptr; ++index) {
    const wy_str& item = event->strings[index];
    record.strings.emplace_back(item.data == nullptr ? "" : item.data, item.len);
  }
  log->records.push_back(std::move(record));
  if (log->destroy_target != 0) {
    log->destroy_status = wy_component_destroy(log->ctx, log->destroy_target);
    log->destroy_target = 0;
  }
  if (log->unsubscribe_handle != 0) {
    log->unsubscribe_status = wy_component_unsubscribe(log->ctx, log->unsubscribe_handle);
    log->unsubscribe_handle = 0;
  }
  if (log->create_subscription_out != nullptr) {
    log->subscribe_status =
        wy_component_subscribe(log->ctx, log->subscribe_target, WY_EVENT_CLASS_ALL,
                               WY_EVENT_ACTIVATED, RecordEvent, log, log->create_subscription_out);
    log->create_subscription_out = nullptr;
  }
  if (log->request_reentrant_pump && log->nested_app != nullptr) {
    uint32_t delivered = 0;
    log->nested_pump_status = wy_app_pump_messages(log->nested_app, 1, &delivered);
  }
  return log->return_decision;
}

struct TaggedLog {
  EventLog* log = nullptr;
  int32_t tag = 0;
  int32_t return_decision = WY_EVENT_CONTINUE;
};

int32_t WY_CALL RecordTagged(void* user, const wy_component_event* event) {
  auto* tagged = static_cast<TaggedLog*>(user);
  if (tagged == nullptr || tagged->log == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  EventLog::Record record;
  record.user_tag = tagged->tag;
  record.event_id = event->event_id;
  record.event_class = event->event_class;
  record.phase = event->phase;
  record.flags = event->flags;
  record.target = event->target;
  record.current_target = event->current_target;
  record.payload_kind = static_cast<int32_t>(event->payload.kind);
  record.payload_i64 = event->payload.i64;
  record.payload_u64 = event->payload.u64;
  record.payload_f64 = event->payload.f64;
  tagged->log->records.push_back(std::move(record));
  return tagged->return_decision;
}

void TestSubscriptionsAndReentrancy() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_component button = 0;
  WY_TEST_CHECK_EQ(wy_button_create(ctx, root, "Go", &button), WY_OK);
  EventLog first_log;
  EventLog second_log;
  wy_subscription first = 0;
  wy_subscription second = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, button, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_ACTIVATION),
                             WY_EVENT_ACTIVATED, RecordEvent, &first_log, &first),
      WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, button, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_ACTIVATION),
                             WY_EVENT_ACTIVATED, RecordEvent, &second_log, &second),
      WY_OK);
  WY_TEST_CHECK(first != 0 && second != 0 && first != second);
  wy_subscription invalid_sub = 999;
  WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, button, 0, 0, RecordEvent, &first_log, &invalid_sub),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(invalid_sub, 0u);
  invalid_sub = 999;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, button, WY_EVENT_CLASS_ALL, 0, nullptr, &first_log, &invalid_sub),
      WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(invalid_sub, 0u);
  wy_subscription wrong_class_sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, button, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_INPUT_POINTER),
                             WY_EVENT_ACTIVATED, RecordEvent, &first_log, &wrong_class_sub),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke_activate(ctx, button), WY_OK);
  WY_TEST_CHECK_EQ(first_log.records.size(), static_cast<size_t>(1));
  WY_TEST_CHECK_EQ(second_log.records.size(), static_cast<size_t>(1));
  WY_TEST_CHECK_EQ(first_log.records[0].payload_i64,
                   static_cast<int64_t>(WY_ACTIVATION_PROGRAMMATIC));
  WY_TEST_CHECK_EQ(first_log.records[0].phase, 1u);
  WY_TEST_CHECK_EQ(first_log.records[0].target, button);
  WY_TEST_CHECK_EQ(first_log.records[0].current_target, button);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, wrong_class_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, first), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, first), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, 0), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, 999999), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_component_invoke_activate(ctx, button), WY_OK);
  WY_TEST_CHECK_EQ(first_log.records.size(), static_cast<size_t>(1));
  WY_TEST_CHECK_EQ(second_log.records.size(), static_cast<size_t>(2));
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, second), WY_OK);

  /* Callback stop prevents later subscribers; unsubscribe inside a callback
     takes effect for the next event; subscribing during dispatch starts with
     the next event. */
  EventLog stop_log;
  EventLog skipped_log;
  TaggedLog stopper{&stop_log, 10};
  wy_subscription stop_sub = 0;
  wy_subscription skipped_sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, button, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_ACTIVATION),
                             WY_EVENT_ACTIVATED, RecordTagged, &stopper, &stop_sub),
      WY_OK);
  TaggedLog skipped{&skipped_log, 11};
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, button, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_ACTIVATION),
                             WY_EVENT_ACTIVATED, RecordTagged, &skipped, &skipped_sub),
      WY_OK);
  stopper.return_decision = WY_EVENT_STOP;
  WY_TEST_CHECK_EQ(wy_component_invoke_activate(ctx, button), WY_OK);
  WY_TEST_CHECK_EQ(stop_log.records.size(), static_cast<size_t>(1));
  WY_TEST_CHECK_EQ(skipped_log.records.size(), static_cast<size_t>(0));
  stopper.return_decision = WY_EVENT_CONTINUE;
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, stop_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, skipped_sub), WY_OK);

  EventLog self_log;
  self_log.ctx = ctx;
  wy_subscription self_sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, button, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_ACTIVATION),
                             WY_EVENT_ACTIVATED, RecordEvent, &self_log, &self_sub),
      WY_OK);
  self_log.unsubscribe_handle = self_sub;
  WY_TEST_CHECK_EQ(wy_component_invoke_activate(ctx, button), WY_OK);
  WY_TEST_CHECK_EQ(self_log.unsubscribe_status, WY_OK);
  WY_TEST_CHECK_EQ(self_log.records.size(), static_cast<size_t>(1));
  WY_TEST_CHECK_EQ(wy_component_invoke_activate(ctx, button), WY_OK);
  WY_TEST_CHECK_EQ(self_log.records.size(), static_cast<size_t>(1));

  EventLog added_log;
  added_log.ctx = ctx;
  added_log.subscribe_target = button;
  wy_subscription added_handle = 0;
  added_log.create_subscription_out = &added_handle;
  wy_subscription adder_sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, button, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_ACTIVATION),
                             WY_EVENT_ACTIVATED, RecordEvent, &added_log, &adder_sub),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke_activate(ctx, button), WY_OK);
  WY_TEST_CHECK_EQ(added_log.subscribe_status, WY_OK);
  WY_TEST_CHECK(added_handle != 0);
  WY_TEST_CHECK_EQ(added_log.records.size(), static_cast<size_t>(1));
  WY_TEST_CHECK_EQ(wy_component_invoke_activate(ctx, button), WY_OK);
  WY_TEST_CHECK(added_log.records.size() >= static_cast<size_t>(3));
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, adder_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, added_handle), WY_OK);

  /* Destroying the dispatching target from a callback is rejected. */
  EventLog destroy_log;
  destroy_log.ctx = ctx;
  destroy_log.destroy_target = button;
  wy_subscription destroy_sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, button, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_ACTIVATION),
                             WY_EVENT_ACTIVATED, RecordEvent, &destroy_log, &destroy_sub),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke_activate(ctx, button), WY_OK);
  WY_TEST_CHECK_EQ(destroy_log.destroy_status, WY_ERR_REENTRANT);
  WY_TEST_CHECK_EQ(wy_component_is_valid(ctx, button), 1);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, destroy_sub), WY_OK);

  /* Destroying a target auto-invalidates its subscriptions. */
  const wy_component temp = CreateType(ctx, WY_TYPE_TEXT, root);
  wy_subscription temp_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_focus(ctx, temp, RecordEvent, &first_log, &temp_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, temp), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, temp_sub), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_component_is_valid(ctx, temp), 0);
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, temp, WY_PROP_VISIBLE, &value), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, temp, WY_PROP_OPACITY, 0.5), WY_ERR_INVALID_HANDLE);
  wy_context_destroy(ctx);
}

void TestInvokeAndQuery() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_component button = 0;
  WY_TEST_CHECK_EQ(wy_button_create(ctx, root, "Run", &button), WY_OK);
  wy_component range = CreateType(ctx, WY_TYPE_RANGE, root);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_SCROLL_TO, nullptr, 0, nullptr),
                   WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, 0xF000, nullptr, 0, nullptr), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, range, WY_ACTION_SET_VALUE, nullptr, 0, nullptr),
                   WY_ERR_INVALID_ARGUMENT);
  wy_value arg = wy_value_f64(0.5);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, range, WY_ACTION_SET_VALUE, nullptr, 1, nullptr),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, range, WY_ACTION_SET_VALUE, &arg, 2, nullptr),
                   WY_ERR_INVALID_ARGUMENT);
  wy_value small_arg = arg;
  small_arg.struct_size = WY_VALUE_MIN_SIZE - 1;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, range, WY_ACTION_SET_VALUE, &small_arg, 1, nullptr),
                   WY_ERR_ABI_STRUCT_TOO_SMALL);
  wy_value result = wy_value_i64(99);
  WY_TEST_CHECK_EQ(wy_component_invoke_set_value_f64(ctx, range, 0.5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, range, WY_ACTION_FOCUS, nullptr, 0, &result), WY_OK);
  WY_TEST_CHECK_EQ(result.kind, static_cast<uint32_t>(WY_VALUE_NONE));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(ReadValue(ctx, button, WY_PROP_FOCUSED).u64, 1u);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_BLUR, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(ReadValue(ctx, button, WY_PROP_FOCUSED).u64, 0u);

  struct QueryCapture {
    int calls = 0;
    uint32_t query_id = 0;
    uint32_t count = 0;
    uint32_t last_index = 0;
    uint64_t data_size = 0;
    wy_rect rect = {};
    wy_component_info info = {};
  } capture;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_query(
          ctx, button, WY_QUERY_INFO, nullptr, 0,
          [](void* user, const wy_query_item* item) -> wy_status {
            auto* out = static_cast<QueryCapture*>(user);
            ++out->calls;
            out->query_id = item->query_id;
            out->data_size = item->data_size;
            if (item->data != nullptr && item->data_size >= sizeof(wy_component_info)) {
              out->info = *static_cast<const wy_component_info*>(item->data);
            }
            return WY_QUERY_STOP;
          },
          &capture),
      WY_OK);
  WY_TEST_CHECK_EQ(capture.calls, 1);
  WY_TEST_CHECK_EQ(capture.query_id, static_cast<uint32_t>(WY_QUERY_INFO));
  WY_TEST_CHECK_EQ(capture.info.type_id, static_cast<uint32_t>(WY_TYPE_BUTTON));
  WY_TEST_CHECK_EQ(capture.info.parent, root);
  WY_TEST_CHECK(capture.info.stable_id != 0);
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, button, WY_QUERY_LAYOUT, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         *static_cast<wy_rect*>(user) = item->value.rect;
                         return WY_QUERY_STOP;
                       },
                       &capture.rect),
                   WY_OK);
  WY_TEST_CHECK_EQ(capture.rect.w >= 0.0f, true);
  wy_a11y_info a11y_capture = {};
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, button, WY_QUERY_A11Y, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         auto* out = static_cast<wy_a11y_info*>(user);
                         if (item->data != nullptr && item->data_size >= sizeof(wy_a11y_info)) {
                           *out = *static_cast<const wy_a11y_info*>(item->data);
                         }
                         return WY_QUERY_STOP;
                       },
                       &a11y_capture),
                   WY_OK);
  WY_TEST_CHECK_EQ(a11y_capture.role, WY_A11Y_ROLE_BUTTON);
  uint32_t child_calls = 0;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, button, WY_QUERY_CHILDREN, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         ++*static_cast<uint32_t*>(user);
                         WY_TEST_CHECK_EQ(item->query_id, static_cast<uint32_t>(WY_QUERY_CHILDREN));
                         return WY_QUERY_STOP;
                       },
                       &child_calls),
                   WY_OK);
  WY_TEST_CHECK_EQ(child_calls, 1u); /* WY_QUERY_STOP honored on multi-item children */
  WY_TEST_CHECK_EQ(
      wy_component_query(
          ctx, button, WY_QUERY_LAYOUT, nullptr, 0,
          [](void*, const wy_query_item*) -> wy_status { return WY_ERR_QUERY; }, nullptr),
      WY_ERR_QUERY);
  WY_TEST_CHECK_EQ(
      wy_component_query(
          ctx, button, 0xF000, nullptr, 0,
          [](void*, const wy_query_item*) -> wy_status { return WY_QUERY_STOP; }, nullptr),
      WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_component_query(ctx, button, WY_QUERY_LAYOUT, nullptr, 0, nullptr, nullptr),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(
      wy_component_query(
          ctx, 0, WY_QUERY_LAYOUT, nullptr, 0,
          [](void*, const wy_query_item*) -> wy_status { return WY_QUERY_STOP; }, nullptr),
      WY_ERR_INVALID_HANDLE);
  wy_context_destroy(ctx);
}

struct OrderLog {
  struct Entry {
    std::string name;
    uint32_t event_id = 0;
    uint32_t event_class = 0;
    uint32_t phase = 0;
    uint32_t flags = 0;
    wy_component target = 0;
    wy_component current_target = 0;
    float x = 0.0f;
    float y = 0.0f;
    float dx = 0.0f;
    float dy = 0.0f;
    int32_t button = 0;
    int32_t key = 0;
    int32_t pointer_type = 0;
    int32_t selection_start = 0;
    int32_t composition_start = 0;
    int32_t candidate_count = 0;
    int32_t selected_candidate = 0;
    int64_t payload_i64 = 0;
    uint64_t payload_u64 = 0;
    int32_t payload_kind = 0;
    std::string text;
    std::vector<std::string> strings;
  };
  std::vector<Entry> entries;
  int32_t decision = WY_EVENT_CONTINUE;
};

void AppendOrderEntry(OrderLog* log, const char* name, const wy_component_event* event) {
  OrderLog::Entry entry;
  entry.name = name == nullptr ? "" : name;
  entry.event_id = event->event_id;
  entry.event_class = event->event_class;
  entry.phase = event->phase;
  entry.flags = event->flags;
  entry.target = event->target;
  entry.current_target = event->current_target;
  entry.x = event->pointer_x;
  entry.y = event->pointer_y;
  entry.dx = event->delta_x;
  entry.dy = event->delta_y;
  entry.button = event->button;
  entry.key = event->key;
  entry.pointer_type = event->pointer_type;
  entry.selection_start = event->selection_start;
  entry.composition_start = event->composition_start;
  entry.candidate_count = event->candidate_count;
  entry.selected_candidate = event->selected_candidate;
  entry.payload_i64 = event->payload.i64;
  entry.payload_u64 = event->payload.u64;
  entry.payload_kind = static_cast<int32_t>(event->payload.kind);
  if (event->text.len != 0 && event->text.data != nullptr) {
    entry.text.assign(event->text.data, event->text.len);
  }
  for (uint32_t index = 0; index < event->string_count && event->strings != nullptr; ++index) {
    const wy_str& item = event->strings[index];
    entry.strings.emplace_back(item.data == nullptr ? "" : item.data, item.len);
  }
  log->entries.push_back(std::move(entry));
}

int32_t WY_CALL RecordOrder(void* user, const wy_component_event* event) {
  auto* context = static_cast<std::pair<OrderLog*, const char*>*>(user);
  if (context == nullptr || context->first == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  AppendOrderEntry(context->first, context->second, event);
  return context->first->decision;
}

int32_t WY_CALL RecordOrderDirect(void* user, const wy_component_event* event) {
  auto* log = static_cast<OrderLog*>(user);
  if (log == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  AppendOrderEntry(log, "direct", event);
  return log->decision;
}

int32_t WY_CALL RecordSemantic(void* user, const wy_component_event* event) {
  auto* log = static_cast<OrderLog*>(user);
  if (log == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  OrderLog::Entry entry;
  entry.name = "semantic";
  entry.event_id = event->event_id;
  entry.event_class = event->event_class;
  entry.phase = event->phase;
  entry.flags = event->flags;
  entry.target = event->target;
  entry.current_target = event->current_target;
  entry.payload_i64 = event->payload.i64;
  entry.payload_u64 = event->payload.u64;
  entry.payload_kind = static_cast<int32_t>(event->payload.kind);
  log->entries.push_back(std::move(entry));
  return WY_EVENT_CONTINUE;
}

void TestRawInputPhasesAndState() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style row_style = AbsoluteStyle(10.0f, 10.0f, 220.0f, 110.0f);
  const wy_component row = CreateType(ctx, WY_TYPE_ROW, root, &row_style);
  wy_style button_style = AbsoluteStyle(20.0f, 20.0f, 100.0f, 40.0f);
  const wy_component button = CreateType(ctx, WY_TYPE_BUTTON, row, &button_style);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, 0) != 0, true);
  const wy_rect button_rect = wy_node_get_layout(ctx, button);
  WY_TEST_CHECK(button_rect.w > 10.0f && button_rect.h > 10.0f);
  const float bx = button_rect.x + button_rect.w * 0.5f;
  const float by = button_rect.y + button_rect.h * 0.5f;

  OrderLog pointer_log;
  std::pair<OrderLog*, const char*> root_subscriber{&pointer_log, "root"};
  std::pair<OrderLog*, const char*> row_subscriber{&pointer_log, "row"};
  std::pair<OrderLog*, const char*> button_subscriber{&pointer_log, "button"};
  wy_subscription subs[3] = {};
  WY_TEST_CHECK_EQ(wy_component_on_pointer(ctx, root, RecordOrder, &root_subscriber, &subs[0]),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_on_pointer(ctx, row, RecordOrder, &row_subscriber, &subs[1]),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_on_pointer(ctx, button, RecordOrder, &button_subscriber, &subs[2]),
                   WY_OK);

  OrderLog semantic_log;
  wy_subscription semantic_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, button, WY_EVENT_CLASS_ALL, 0, RecordSemantic,
                                          &semantic_log, &semantic_sub),
                   WY_OK);
  OrderLog hover_log;
  wy_subscription hover_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, button, WY_EVENT_HOVER_CHANGED, RecordSemantic,
                                                &hover_log, &hover_sub),
                   WY_OK);
  OrderLog pressed_log;
  wy_subscription pressed_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, button, WY_EVENT_PRESSED_CHANGED,
                                                RecordSemantic, &pressed_log, &pressed_sub),
                   WY_OK);

  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_ENABLED, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, bx, by, 0), WY_OK);
  WY_TEST_CHECK_EQ(ReadValue(ctx, button, WY_PROP_HOVERED).u64, 1u);
  WY_TEST_CHECK(!hover_log.entries.empty());
  WY_TEST_CHECK_EQ(hover_log.entries.back().event_id,
                   static_cast<uint32_t>(WY_EVENT_HOVER_CHANGED));
  WY_TEST_CHECK_EQ(hover_log.entries.back().flags & WY_COMPONENT_EVENT_FLAG_RAW_INPUT, 0u);
  pointer_log.entries.clear();
  semantic_log.entries.clear();
  pressed_log.entries.clear();

  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, bx, by, 1), WY_OK);
  std::vector<OrderLog::Entry> down_entries;
  for (const auto& entry : pointer_log.entries) {
    if (entry.event_id == WY_COMPONENT_EVENT_POINTER_DOWN) {
      down_entries.push_back(entry);
    }
  }
  WY_TEST_CHECK_EQ(down_entries.size(), static_cast<size_t>(5));
  const char* expected_names[5] = {"root", "row", "button", "row", "root"};
  const uint32_t expected_phases[5] = {0u, 0u, 1u, 2u, 2u};
  const wy_component expected_targets[5] = {root, row, button, row, root};
  for (size_t index = 0; index < down_entries.size() && index < 5; ++index) {
    WY_TEST_CHECK(down_entries[index].name == expected_names[index]);
    WY_TEST_CHECK_EQ(down_entries[index].phase, expected_phases[index]);
    WY_TEST_CHECK_EQ(down_entries[index].current_target, expected_targets[index]);
    WY_TEST_CHECK_EQ(down_entries[index].target, button);
    WY_TEST_CHECK_EQ(down_entries[index].event_class,
                     static_cast<uint32_t>(WY_EVENT_CLASS_INPUT_POINTER));
    WY_TEST_CHECK((down_entries[index].flags & WY_COMPONENT_EVENT_FLAG_RAW_INPUT) != 0);
    WY_TEST_CHECK(std::fabs(down_entries[index].x - bx) < 3.0f);
    WY_TEST_CHECK(std::fabs(down_entries[index].y - by) < 3.0f);
    WY_TEST_CHECK_EQ(down_entries[index].button, 1);
    WY_TEST_CHECK_EQ(down_entries[index].pointer_type, static_cast<int32_t>(WY_POINTER_TYPE_MOUSE));
    WY_TEST_CHECK_EQ(down_entries[index].payload_kind, static_cast<int32_t>(WY_VALUE_RECT));
  }
  WY_TEST_CHECK_EQ(ReadValue(ctx, button, WY_PROP_PRESSED).u64, 1u);
  WY_TEST_CHECK(!pressed_log.entries.empty());
  WY_TEST_CHECK_EQ(pressed_log.entries.back().payload_u64, 1u);

  pointer_log.entries.clear();
  semantic_log.entries.clear();
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, bx, by, 1), WY_OK);
  WY_TEST_CHECK_EQ(ReadValue(ctx, button, WY_PROP_PRESSED).u64, 0u);
  bool saw_activation = false;
  for (const auto& entry : semantic_log.entries) {
    if (entry.event_id == WY_EVENT_ACTIVATED) {
      saw_activation = true;
      WY_TEST_CHECK_EQ(entry.payload_i64, static_cast<int64_t>(WY_ACTIVATION_POINTER));
      WY_TEST_CHECK_EQ(entry.flags & WY_COMPONENT_EVENT_FLAG_RAW_INPUT, 0u);
    }
  }
  WY_TEST_CHECK(saw_activation);
  bool saw_pointer_up_bubble = false;
  for (const auto& entry : pointer_log.entries) {
    if (entry.event_id == WY_COMPONENT_EVENT_POINTER_UP && entry.phase == 2 &&
        entry.current_target == root) {
      saw_pointer_up_bubble = true;
    }
  }
  WY_TEST_CHECK(saw_pointer_up_bubble);

  /* Hover leave clears state and emits the semantic hover event. */
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 300.0f, 220.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(ReadValue(ctx, button, WY_PROP_HOVERED).u64, 0u);
  WY_TEST_CHECK_EQ(hover_log.entries.back().payload_u64, 0u);

  /* Focus + key raw record and keyboard activation source. */
  const wy_component other_button = CreateType(ctx, WY_TYPE_BUTTON, root);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, other_button, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                   WY_OK);
  OrderLog focus_log;
  wy_subscription focus_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_focus(ctx, button, RecordSemantic, &focus_log, &focus_sub),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(!focus_log.entries.empty());
  WY_TEST_CHECK_EQ(focus_log.entries.back().event_class,
                   static_cast<uint32_t>(WY_EVENT_CLASS_FOCUS));
  WY_TEST_CHECK_EQ(ReadValue(ctx, button, WY_PROP_FOCUSED).u64, 1u);
  OrderLog key_log;
  wy_subscription key_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_key(ctx, button, RecordOrderDirect, &key_log, &key_sub), WY_OK);
  OrderLog key_semantic_log;
  wy_subscription key_semantic_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe(
                       ctx, button, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_ACTIVATION),
                       WY_EVENT_ACTIVATED, RecordSemantic, &key_semantic_log, &key_semantic_sub),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
  WY_TEST_CHECK_EQ(key_log.entries.size(), static_cast<size_t>(1));
  WY_TEST_CHECK_EQ(key_log.entries[0].event_id, static_cast<uint32_t>(WY_COMPONENT_EVENT_KEY_DOWN));
  WY_TEST_CHECK_EQ(key_log.entries[0].event_class, static_cast<uint32_t>(WY_EVENT_CLASS_INPUT_KEY));
  WY_TEST_CHECK_EQ(key_log.entries[0].phase, 1u);
  WY_TEST_CHECK_EQ(key_log.entries[0].key, static_cast<int32_t>(WY_KEY_ENTER));
  WY_TEST_CHECK((key_log.entries[0].flags & WY_COMPONENT_EVENT_FLAG_RAW_INPUT) != 0);
  WY_TEST_CHECK(!key_semantic_log.entries.empty());
  WY_TEST_CHECK_EQ(key_semantic_log.entries.back().payload_i64,
                   static_cast<int64_t>(WY_ACTIVATION_KEY));

  /* Wheel raw record + ScrollArea offset + semantic scrolled event. */
  wy_style viewport_style = AbsoluteStyle(0.0f, 0.0f, 100.0f, 60.0f);
  const wy_component scroll_area = CreateType(ctx, WY_TYPE_SCROLL_AREA, root, &viewport_style);
  wy_style content_style = AbsoluteStyle(0.0f, 0.0f, 100.0f, 220.0f);
  const wy_component content = CreateType(ctx, WY_TYPE_TEXT, scroll_area, &content_style);
  wy_style scrollbar_style = AbsoluteStyle(120.0f, 0.0f, 16.0f, 100.0f);
  const wy_component scrollbar = CreateType(ctx, WY_TYPE_SCROLLBAR, root, &scrollbar_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scrollbar, WY_PROP_VERTICAL, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, scrollbar, WY_PROP_MIN, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, scrollbar, WY_PROP_MAX, 100.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, 0) != 0, true);
  OrderLog wheel_log;
  std::pair<OrderLog*, const char*> wheel_root{&wheel_log, "wheel-root"};
  wy_subscription wheel_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_wheel(ctx, root, RecordOrder, &wheel_root, &wheel_sub), WY_OK);
  OrderLog scroll_semantic;
  wy_subscription scroll_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, scroll_area, WY_EVENT_SCROLLED, RecordSemantic,
                                                &scroll_semantic, &scroll_sub),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_wheel(ctx, 10.0f, 20.0f, 0.0f, 30.0f, 0), WY_OK);
  WY_TEST_CHECK(!wheel_log.entries.empty());
  WY_TEST_CHECK_EQ(wheel_log.entries.back().event_id,
                   static_cast<uint32_t>(WY_COMPONENT_EVENT_WHEEL));
  WY_TEST_CHECK((wheel_log.entries.back().flags & WY_COMPONENT_EVENT_FLAG_RAW_INPUT) != 0);
  WY_TEST_CHECK(std::fabs(wheel_log.entries.back().dy - 30.0f) < 1e-3f);
  WY_TEST_CHECK(wheel_log.entries.back().target == scroll_area ||
                wheel_log.entries.back().target == content);
  WY_TEST_CHECK(std::fabs(ReadValue(ctx, scroll_area, WY_PROP_OFFSET).f64 - 30.0) < 1e-6);
  WY_TEST_CHECK(!scroll_semantic.entries.empty());
  WY_TEST_CHECK_EQ(scroll_semantic.entries.back().event_id,
                   static_cast<uint32_t>(WY_EVENT_SCROLLED));

  /* Scrollbar drag updates dragging/value and clears on pointer up. */
  OrderLog scrollbar_log;
  wy_subscription scrollbar_sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_on_pointer(ctx, scrollbar, RecordSemantic, &scrollbar_log, &scrollbar_sub),
      WY_OK);
  const wy_rect scrollbar_rect = wy_node_get_layout(ctx, scrollbar);
  const float sx = scrollbar_rect.x + scrollbar_rect.w * 0.5f;
  const float sy = scrollbar_rect.y + scrollbar_rect.h * 0.3f;
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, sx, sy, 1), WY_OK);
  WY_TEST_CHECK_EQ(ReadValue(ctx, scrollbar, WY_PROP_DRAGGING).u64, 1u);
  const double at_down = ReadValue(ctx, scrollbar, WY_PROP_VALUE).f64;
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, sx,
                                             scrollbar_rect.y + scrollbar_rect.h * 0.8f, 1),
                   WY_OK);
  WY_TEST_CHECK_EQ(ReadValue(ctx, scrollbar, WY_PROP_DRAGGING).u64, 1u);
  WY_TEST_CHECK(ReadValue(ctx, scrollbar, WY_PROP_VALUE).f64 > at_down);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, sx,
                                             scrollbar_rect.y + scrollbar_rect.h * 0.8f, 1),
                   WY_OK);
  WY_TEST_CHECK_EQ(ReadValue(ctx, scrollbar, WY_PROP_DRAGGING).u64, 0u);

  /* Text input and IME raw delivery. */
  wy_style input_style = AbsoluteStyle(0.0f, 130.0f, 200.0f, 30.0f);
  const wy_component input = CreateType(ctx, WY_TYPE_INPUT, root, &input_style);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  OrderLog text_log;
  wy_subscription text_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_text(ctx, input, RecordOrderDirect, &text_log, &text_sub),
                   WY_OK);
  OrderLog ime_log;
  wy_subscription ime_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_ime(ctx, input, RecordOrderDirect, &ime_log, &ime_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, "hi", 2), WY_OK);
  WY_TEST_CHECK(text_log.entries.size() >= static_cast<size_t>(2));
  bool saw_raw_text = false;
  bool saw_semantic_text = false;
  for (const auto& entry : text_log.entries) {
    if (entry.event_id != WY_COMPONENT_EVENT_TEXT_INPUT) {
      continue;
    }
    if ((entry.flags & WY_COMPONENT_EVENT_FLAG_RAW_INPUT) != 0) {
      saw_raw_text = true;
      WY_TEST_CHECK(entry.text == "hi");
      WY_TEST_CHECK_EQ(entry.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_INPUT_TEXT));
    } else {
      saw_semantic_text = true;
      WY_TEST_CHECK(entry.text == "hi");
    }
  }
  WY_TEST_CHECK(saw_raw_text && saw_semantic_text);
  WY_TEST_CHECK(ime_log.entries.size() >= static_cast<size_t>(2));
  wy_str input_value = {};
  WY_TEST_CHECK_EQ(wy_input_get_text(ctx, input, &input_value), WY_OK);
  WY_TEST_CHECK(input_value.len == 2 && std::memcmp(input_value.data, "hi", 2) == 0);

  text_log.entries.clear();
  WY_TEST_CHECK_EQ(wy_context_inject_text_editing(ctx, "ni", 2, 2, 2, 0, 2), WY_OK);
  WY_TEST_CHECK(!text_log.entries.empty());
  const auto& editing = text_log.entries.back();
  WY_TEST_CHECK_EQ(editing.event_id, static_cast<uint32_t>(WY_COMPONENT_EVENT_TEXT_EDITING));
  WY_TEST_CHECK((editing.flags & WY_COMPONENT_EVENT_FLAG_RAW_INPUT) != 0);
  WY_TEST_CHECK(editing.text == "ni");
  WY_TEST_CHECK_EQ(editing.selection_start, 2);
  WY_TEST_CHECK_EQ(editing.composition_start, 0);
  std::string composition;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, input, WY_QUERY_COMPOSITION, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         auto* out = static_cast<std::string*>(user);
                         if (item->value.kind == WY_VALUE_STR && item->value.str.data != nullptr) {
                           out->assign(item->value.str.data, item->value.str.len);
                         }
                         return WY_QUERY_STOP;
                       },
                       &composition),
                   WY_OK);
  WY_TEST_CHECK(composition == "ni");
  const char* candidates[] = {"ni", "你", "泥"};
  text_log.entries.clear();
  WY_TEST_CHECK_EQ(wy_context_inject_text_candidates(ctx, candidates, 3, 1), WY_OK);
  WY_TEST_CHECK(!text_log.entries.empty());
  const auto& candidate_event = text_log.entries.back();
  WY_TEST_CHECK_EQ(candidate_event.event_id,
                   static_cast<uint32_t>(WY_COMPONENT_EVENT_TEXT_CANDIDATES));
  WY_TEST_CHECK((candidate_event.flags & WY_COMPONENT_EVENT_FLAG_RAW_INPUT) != 0);
  WY_TEST_CHECK_EQ(candidate_event.candidate_count, 3);
  WY_TEST_CHECK_EQ(candidate_event.selected_candidate, 1);
  WY_TEST_CHECK_EQ(candidate_event.strings.size(), static_cast<size_t>(3));
  WY_TEST_CHECK(candidate_event.strings[1] == "你");
  WY_TEST_CHECK(candidate_event.text == "你");

  /* Secure text suppresses composition/candidate payloads and marks text
     input records with the secure flag. */
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_SECURE, 1), WY_OK);
  text_log.entries.clear();
  WY_TEST_CHECK_EQ(wy_context_inject_text_editing(ctx, "secret", 6, 0, 0, 0, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_text_candidates(ctx, candidates, 3, 1), WY_OK);
  WY_TEST_CHECK(text_log.entries.empty());
  WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, "x", 1), WY_OK);
  WY_TEST_CHECK(!text_log.entries.empty());
  bool saw_secure = false;
  for (const auto& entry : text_log.entries) {
    if (entry.event_id == WY_COMPONENT_EVENT_TEXT_INPUT &&
        (entry.flags & WY_COMPONENT_EVENT_FLAG_RAW_INPUT) != 0) {
      saw_secure = (entry.flags & WY_COMPONENT_EVENT_FLAG_SECURE) != 0;
    }
  }
  WY_TEST_CHECK(saw_secure);

  /* Drag/drop raw record through the file-drop injection route. */
  OrderLog drag_log;
  wy_subscription drag_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_drag(ctx, root, RecordOrderDirect, &drag_log, &drag_sub), WY_OK);
  const char* paths[] = {"C:/tmp/drop.txt"};
  WY_TEST_CHECK_EQ(wy_context_inject_file_drop(ctx, paths, 1, nullptr, 0, 300.0f, 230.0f), WY_OK);
  bool saw_drop = false;
  for (const auto& entry : drag_log.entries) {
    if (entry.event_id == WY_COMPONENT_EVENT_FILE_DROP) {
      saw_drop = true;
      WY_TEST_CHECK((entry.flags & WY_COMPONENT_EVENT_FLAG_RAW_INPUT) != 0);
      WY_TEST_CHECK_EQ(entry.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_DRAG_DROP));
      WY_TEST_CHECK_EQ(entry.strings.size(), static_cast<size_t>(1));
      WY_TEST_CHECK(entry.strings[0] == "C:/tmp/drop.txt");
    }
  }
  WY_TEST_CHECK(saw_drop);

  for (wy_subscription sub : subs) {
    WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
  }
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, semantic_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, hover_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, pressed_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, focus_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, key_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, key_semantic_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, wheel_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, scroll_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, scrollbar_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, text_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, ime_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, drag_sub), WY_OK);
  wy_context_destroy(ctx);
}

struct MessageCapture {
  wy_app* app = nullptr;
  wy_context* ctx = nullptr;
  int calls = 0;
  int32_t tag = 0;
  wy_app_window sender = 0;
  wy_app_window target = 0;
  wy_app_message message = 0;
  int64_t payload_i64 = 0;
  bool on_owner_thread = false;
  bool reentrant_pump = false;
  wy_status nested_status = WY_OK;
};

void WY_CALL OnAppMessage(void* user, wy_app_window sender, wy_app_window target,
                          wy_app_message message, const wy_value* payload) {
  auto* capture = static_cast<MessageCapture*>(user);
  if (capture == nullptr) {
    return;
  }
  ++capture->calls;
  capture->sender = sender;
  capture->target = target;
  capture->message = message;
  if (payload != nullptr && payload->kind == WY_VALUE_I64) {
    capture->payload_i64 = payload->i64;
  }
  capture->on_owner_thread = wy_context_is_owner_thread(capture->ctx) != 0;
  if (capture->reentrant_pump) {
    uint32_t delivered = 0;
    capture->nested_status = wy_app_pump_messages(capture->app, 1, &delivered);
  }
}

struct TaskCapture {
  wy_app* app = nullptr;
  wy_context* ctx = nullptr;
  int ran = 0;
  bool on_owner_thread = false;
};

void WY_CALL OnAppTask(void* user) {
  auto* capture = static_cast<TaskCapture*>(user);
  if (capture == nullptr) {
    return;
  }
  ++capture->ran;
  capture->on_owner_thread = wy_context_is_owner_thread(capture->ctx) != 0;
}

uint64_t WY_CALL FixedClock(void* user) { return *static_cast<uint64_t*>(user); }

struct StoreCapture {
  int calls = 0;
  uint64_t last_key = 0;
  int64_t last_i64 = 0;
};

void WY_CALL OnStoreChange(void* user, wy_store_slice slice, uint64_t key,
                           const wy_value* old_value, const wy_value* new_value) {
  (void)slice;
  (void)old_value;
  auto* capture = static_cast<StoreCapture*>(user);
  if (capture == nullptr) {
    return;
  }
  ++capture->calls;
  capture->last_key = key;
  if (new_value != nullptr && new_value->kind == WY_VALUE_I64) {
    capture->last_i64 = new_value->i64;
  }
}

void TestAppContextPostWakeSubscriptions() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_app_config app_config = {};
  wy_app_config_init(&app_config);
  app_config.context = ctx;
  wy_app* app = nullptr;
  WY_TEST_CHECK_EQ(wy_app_create(&app_config, &app), WY_OK);
  WY_TEST_CHECK(app != nullptr);
  WY_TEST_CHECK_EQ(wy_app_context(app), ctx);

  /* App-level message subscription with userdata and owner-thread pump. */
  MessageCapture message_capture;
  message_capture.app = app;
  message_capture.ctx = ctx;
  wy_app_message_subscription_desc sub_desc = {};
  sub_desc.struct_size = WY_APP_MESSAGE_SUBSCRIPTION_DESC_MIN_SIZE;
  sub_desc.window = 0;
  sub_desc.message = 77;
  sub_desc.callback = OnAppMessage;
  sub_desc.user = &message_capture;
  wy_app_message_subscription message_sub = 0;
  WY_TEST_CHECK_EQ(wy_app_message_subscribe(app, &sub_desc, &message_sub), WY_OK);
  WY_TEST_CHECK(message_sub != 0);
  wy_value payload = wy_value_i64(42);
  WY_TEST_CHECK_EQ(wy_app_message_send(app, 0, 0, 77, &payload), WY_OK);
  uint32_t delivered = 0;
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 8, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1u);
  WY_TEST_CHECK_EQ(message_capture.calls, 1);
  WY_TEST_CHECK_EQ(message_capture.message, 77u);
  WY_TEST_CHECK_EQ(message_capture.payload_i64, 42);
  WY_TEST_CHECK(message_capture.on_owner_thread);
  WY_TEST_CHECK_EQ(wy_app_message_unsubscribe(app, message_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_message_unsubscribe(app, message_sub), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_message_send(app, 0, 0, 77, &payload), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 8, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(message_capture.calls, 1);

  /* Nested pump from a message callback is rejected. */
  MessageCapture reentrant_capture;
  reentrant_capture.app = app;
  reentrant_capture.ctx = ctx;
  reentrant_capture.reentrant_pump = true;
  wy_app_message_subscription_desc reentrant_desc = sub_desc;
  reentrant_desc.message = WY_APP_MESSAGE_ANY;
  reentrant_desc.callback = OnAppMessage;
  reentrant_desc.user = &reentrant_capture;
  wy_app_message_subscription reentrant_sub = 0;
  WY_TEST_CHECK_EQ(wy_app_message_subscribe(app, &reentrant_desc, &reentrant_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_message_broadcast(app, 0, 78, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 8, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(reentrant_capture.calls, 1);
  WY_TEST_CHECK_EQ(reentrant_capture.nested_status, WY_ERR_REENTRANT);
  WY_TEST_CHECK_EQ(wy_app_message_unsubscribe(app, reentrant_sub), WY_OK);

  /* Posting/waking: owner and worker post, cancel, delayed task, frame wake. */
  TaskCapture task_capture;
  task_capture.app = app;
  task_capture.ctx = ctx;
  wy_app_task task = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task(app, OnAppTask, &task_capture, &task), WY_OK);
  WY_TEST_CHECK(task != 0);
  uint32_t ran = 0;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 1u);
  WY_TEST_CHECK_EQ(task_capture.ran, 1);
  WY_TEST_CHECK(task_capture.on_owner_thread);
  wy_app_task canceled = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task(app, OnAppTask, &task_capture, &canceled), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_cancel_task(app, canceled), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 0u);
  WY_TEST_CHECK_EQ(task_capture.ran, 1);

  std::atomic<int> worker_post_status{0};
  std::thread poster([&]() {
    wy_app_task posted = 0;
    worker_post_status.store(
        static_cast<int>(wy_app_post_task(app, OnAppTask, &task_capture, &posted)));
  });
  poster.join();
  WY_TEST_CHECK_EQ(worker_post_status.load(), static_cast<int>(WY_OK));
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 1u);
  WY_TEST_CHECK_EQ(task_capture.ran, 2);

  std::atomic<int> worker_pump_status{0};
  std::thread pump_worker([&]() {
    uint32_t local_ran = 0;
    worker_pump_status.store(static_cast<int>(wy_app_pump_tasks(app, 1, &local_ran)));
  });
  pump_worker.join();
  WY_TEST_CHECK_EQ(worker_pump_status.load(), static_cast<int>(WY_ERR_WRONG_THREAD));

  uint64_t clock = 1000;
  WY_TEST_CHECK_EQ(wy_app_set_clock(app, FixedClock, &clock), WY_OK);
  wy_app_task delayed = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task_after(app, 0, 100, OnAppTask, &task_capture, &delayed), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 0u);
  clock = 1100;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 1u);
  WY_TEST_CHECK_EQ(task_capture.ran, 3);
  WY_TEST_CHECK_EQ(wy_app_set_clock(app, nullptr, nullptr), WY_OK);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_app_request_frame(app);
  WY_TEST_CHECK(wy_context_commit(ctx, 0) != 0);

  /* Store subscription callback with userdata. */
  wy_store* store = wy_app_store(app);
  WY_TEST_CHECK(store != nullptr);
  wy_store_field_desc field = {};
  field.struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  field.key = 1;
  field.value_kind = WY_VALUE_I64;
  field.name = wy_str{5, WY_STR_STATIC, "count"};
  wy_store_slice_desc slice_desc = {};
  slice_desc.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  slice_desc.id = 900;
  slice_desc.scope = WY_STORE_SCOPE_APP;
  slice_desc.name = wy_str{5, WY_STR_STATIC, "slice"};
  slice_desc.fields = &field;
  slice_desc.field_count = 1;
  wy_store_slice slice = 0;
  WY_TEST_CHECK_EQ(wy_store_slice_create(store, &slice_desc, &slice), WY_OK);
  StoreCapture store_capture;
  wy_store_subscription store_sub = 0;
  WY_TEST_CHECK_EQ(wy_store_subscribe(store, slice, 1, OnStoreChange, &store_capture, &store_sub),
                   WY_OK);
  wy_value next = wy_value_i64(9);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &next), WY_OK);
  WY_TEST_CHECK_EQ(store_capture.calls, 1);
  WY_TEST_CHECK_EQ(store_capture.last_key, 1u);
  WY_TEST_CHECK_EQ(store_capture.last_i64, 9);
  WY_TEST_CHECK_EQ(wy_store_unsubscribe(store, store_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_slice_destroy(store, slice), WY_OK);

  /* Context root is a component; component subscriptions cover context-level
     input events with owner-thread delivery. */
  const wy_component root = wy_context_root(ctx);
  OrderLog root_log;
  wy_subscription root_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_key(ctx, root, RecordOrderDirect, &root_log, &root_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, root, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
  WY_TEST_CHECK(!root_log.entries.empty());
  WY_TEST_CHECK_EQ(root_log.entries.back().event_id,
                   static_cast<uint32_t>(WY_COMPONENT_EVENT_KEY_DOWN));
  WY_TEST_CHECK_EQ(root_log.entries.back().target, root);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, root_sub), WY_OK);

  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

void TestMobilePointerScrollEditorKeysAndClickCancel() {
  wy_context* ctx = MakeContext(320, 240);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style viewport_style = AbsoluteStyle(0.0f, 0.0f, 200.0f, 100.0f);
  const wy_component scroll = CreateType(ctx, WY_TYPE_SCROLL_AREA, root, &viewport_style);
  wy_style content_style = AbsoluteStyle(0.0f, 0.0f, 200.0f, 300.0f);
  const wy_component content = CreateType(ctx, WY_TYPE_CONTAINER, scroll, &content_style);
  wy_style nested_button_style = AbsoluteStyle(0.0f, 60.0f, 180.0f, 40.0f);
  const wy_component nested_button = CreateType(ctx, WY_TYPE_BUTTON, content, &nested_button_style);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, nested_button, WY_PROP_LABEL, "Scroll", 6), WY_OK);
  wy_style button_style = AbsoluteStyle(220.0f, 0.0f, 80.0f, 40.0f);
  const wy_component button = CreateType(ctx, WY_TYPE_BUTTON, root, &button_style);
  wy_style input_style = AbsoluteStyle(0.0f, 120.0f, 200.0f, 30.0f);
  const wy_component input = CreateType(ctx, WY_TYPE_INPUT, root, &input_style);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, button, WY_PROP_LABEL, "Drag", 4), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, 0) != 0, true);

  OrderLog activation_log;
  wy_subscription activation_sub = 0;
  WY_TEST_CHECK_EQ(
      wy_button_on_activated(ctx, button, RecordSemantic, &activation_log, &activation_sub), WY_OK);
  OrderLog nested_activation_log;
  wy_subscription nested_activation_sub = 0;
  WY_TEST_CHECK_EQ(wy_button_on_activated(ctx, nested_button, RecordSemantic,
                                          &nested_activation_log, &nested_activation_sub),
                   WY_OK);
  const wy_rect button_rect = wy_node_get_layout(ctx, button);
  const float bx = button_rect.x + button_rect.w * 0.5f;
  const float by = button_rect.y + button_rect.h * 0.5f;
  /* Releasing a press outside the button cancels activation; a stationary tap
     inside still activates. */
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, bx, by, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 10.0f, 10.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 10.0f, 10.0f, 1), WY_OK);
  WY_TEST_CHECK(activation_log.entries.empty());
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, bx, by, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, bx, by, 1), WY_OK);
  WY_TEST_CHECK_EQ(activation_log.entries.size(), static_cast<size_t>(1));
  WY_TEST_CHECK_EQ(activation_log.entries.back().event_id,
                   static_cast<uint32_t>(WY_EVENT_ACTIVATED));

  /* A button inside ScrollArea does not activate when the gesture becomes a
     content scroll drag; after the drag it still activates on a normal tap. */
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 90.0f, 80.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 90.0f, 60.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 90.0f, 30.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 90.0f, 30.0f, 1), WY_OK);
  WY_TEST_CHECK(nested_activation_log.entries.empty());
  WY_TEST_CHECK(ReadValue(ctx, scroll, WY_PROP_OFFSET).f64 > 30.0);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, scroll, WY_PROP_OFFSET, 0.0), WY_OK);

  /* Pointer drag scrolls ScrollArea content (mouse or touch path). */
  const double before = ReadValue(ctx, scroll, WY_PROP_OFFSET).f64;
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 100.0f, 70.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 100.0f, 55.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 100.0f, 20.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 100.0f, 20.0f, 1), WY_OK);
  const double after_drag = ReadValue(ctx, scroll, WY_PROP_OFFSET).f64;
  WY_TEST_CHECK(after_drag - before > 30.0);
  WY_TEST_CHECK(std::fabs(after_drag - 50.0) < 1.0);
  WY_TEST_CHECK(nested_activation_log.entries.empty());
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 90.0f, 30.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 90.0f, 30.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(nested_activation_log.entries.size(), static_cast<size_t>(1));

  /* Editor keys: backspace/delete handle UTF-8 codepoints, selection erase,
     arrow/home/end caret movement and readonly no-op. */
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  OrderLog text_log;
  wy_subscription text_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_on_text(ctx, input, RecordOrderDirect, &text_log, &text_sub),
                   WY_OK);
  const char utf8_input[] =
      "a\xE4\xB8\xAD"
      "b";
  WY_TEST_CHECK_EQ(wy_input_set_text(ctx, input, utf8_input, 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_CARET, 5), WY_OK);
  text_log.entries.clear();
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_BACKSPACE, 0), WY_OK);
  wy_str value = {};
  WY_TEST_CHECK_EQ(wy_input_get_text(ctx, input, &value), WY_OK);
  WY_TEST_CHECK(value.len == 4 && std::memcmp(value.data, "a\xE4\xB8\xAD", 4) == 0);
  WY_TEST_CHECK(!text_log.entries.empty());
  WY_TEST_CHECK_EQ(text_log.entries.back().event_id,
                   static_cast<uint32_t>(WY_COMPONENT_EVENT_TEXT_INPUT));
  WY_TEST_CHECK(text_log.entries.back().text.empty());
  text_log.entries.clear();
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_BACKSPACE, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_input_get_text(ctx, input, &value), WY_OK);
  WY_TEST_CHECK(value.len == 1 && std::memcmp(value.data, "a", 1) == 0);
  WY_TEST_CHECK(!text_log.entries.empty());

  WY_TEST_CHECK_EQ(wy_input_set_text(ctx, input, "hello", 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_CARET, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_DELETE, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_input_get_text(ctx, input, &value), WY_OK);
  WY_TEST_CHECK(value.len == 4 && std::memcmp(value.data, "hllo", 4) == 0);

  WY_TEST_CHECK_EQ(wy_input_set_text(ctx, input, "hello", 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_CARET, 4), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_SELECTION_START, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_SELECTION_END, 4), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_BACKSPACE, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_input_get_text(ctx, input, &value), WY_OK);
  WY_TEST_CHECK(value.len == 2 && std::memcmp(value.data, "ho", 2) == 0);

  WY_TEST_CHECK_EQ(wy_input_set_text(ctx, input, "abc", 3), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_CARET, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_RIGHT, 0), WY_OK);
  WY_TEST_CHECK_EQ(ReadValue(ctx, input, WY_PROP_CARET).i64, 1);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_END, 0), WY_OK);
  WY_TEST_CHECK_EQ(ReadValue(ctx, input, WY_PROP_CARET).i64, 3);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_LEFT, 0), WY_OK);
  WY_TEST_CHECK_EQ(ReadValue(ctx, input, WY_PROP_CARET).i64, 2);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_HOME, 0), WY_OK);
  WY_TEST_CHECK_EQ(ReadValue(ctx, input, WY_PROP_CARET).i64, 0);

  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_READ_ONLY, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_DELETE, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_input_get_text(ctx, input, &value), WY_OK);
  WY_TEST_CHECK(value.len == 3 && std::memcmp(value.data, "abc", 3) == 0);

  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, activation_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, nested_activation_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, text_sub), WY_OK);
  wy_context_destroy(ctx);
}

}  // namespace

int main() {
  TestPropertyContact();
  TestSubscriptionsAndReentrancy();
  TestInvokeAndQuery();
  TestRawInputPhasesAndState();
  TestMobilePointerScrollEditorKeysAndClickCancel();
  TestAppContextPostWakeSubscriptions();
  if (wenyi_test::Failures() != 0) {
    std::fprintf(stderr, "cabi communication failures: %d\n", wenyi_test::Failures());
    return 1;
  }
  std::printf(
      "cabi communication ok: property/event/action/query, phases, app post/wake/subscriptions\n");
  return 0;
}
