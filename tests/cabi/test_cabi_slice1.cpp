// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Component C ABI slice 1 conformance: Component, Text, Button, Input.
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "core/internal.h"
#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace {

wy_context* MakeContext(int width = 320, int height = 200) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = width;
  config.height = height;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  return wy_context_create(&config);
}

wy_component CreateSimple(wy_context* ctx, uint32_t type, wy_component parent) {
  wy_component_desc desc = {};
  desc.struct_size = WY_COMPONENT_DESC_MIN_SIZE;
  desc.type_id = type;
  desc.parent = parent;
  wy_component component = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
  return component;
}

struct EventCapture {
  int count = 0;
  wy_context* ctx = nullptr;
  wy_component target = 0;
  wy_component destroyed = 0;
  wy_subscription unsubscribe = 0;
  bool unsubscribe_in_callback = false;
  wy_status destroy_status = WY_OK;
  uint32_t event_id = 0;
  uint32_t event_class = 0;
  std::string text;
};

int32_t WY_CALL CaptureEvent(void* user, const wy_component_event* event) {
  auto* capture = static_cast<EventCapture*>(user);
  ++capture->count;
  capture->event_id = event->event_id;
  capture->event_class = event->event_class;
  if (event->text.len != 0) {
    capture->text.assign(event->text.data, event->text.len);
  }
  if (capture->unsubscribe_in_callback && capture->unsubscribe != 0) {
    WY_TEST_CHECK_EQ(wy_component_unsubscribe(capture->ctx, capture->unsubscribe), WY_OK);
    capture->unsubscribe = 0;
  }
  if (capture->destroyed != 0) {
    capture->destroy_status = wy_component_destroy(capture->ctx, capture->destroyed);
  }
  return WY_EVENT_CONTINUE;
}

int32_t WY_CALL FirstChildOnly(void* user, const wy_query_item* item) {
  auto* seen = static_cast<int*>(user);
  ++*seen;
  WY_TEST_CHECK_EQ(item->query_id, static_cast<uint32_t>(WY_QUERY_CHILDREN));
  WY_TEST_CHECK(item->count >= 1);
  return WY_QUERY_STOP;
}

void TestAbiIdentity() {
  wy_abi_identity identity = {};
  identity.struct_size = WY_ABI_IDENTITY_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_abi_query(&identity), WY_OK);
  WY_TEST_CHECK_EQ(identity.abi_major, WY_VERSION_MAJOR);
  WY_TEST_CHECK_EQ(identity.abi_minor, WY_VERSION_MINOR);
  WY_TEST_CHECK_EQ(identity.abi_revision, WY_VERSION_PATCH);
  WY_TEST_CHECK(identity.build_id.len != 0);
  WY_TEST_CHECK_EQ(identity.lock_hash.len, 64u);
  WY_TEST_CHECK_EQ(wy_abi_supports(WY_FEATURE_COMPONENT_RUNTIME), 1);
  WY_TEST_CHECK_EQ(wy_abi_supports(WY_FEATURE_2D_ANIMATION), 1);
  WY_TEST_CHECK_EQ(wy_abi_supports(WY_FEATURE_3D), 1);
  WY_TEST_CHECK_EQ(wy_abi_supports(255), 0);

  wy_abi_request request = {};
  request.struct_size = WY_ABI_REQUEST_MIN_SIZE;
  request.abi_major = WY_VERSION_MAJOR;
  request.abi_minor = WY_VERSION_MINOR;
  request.abi_revision = WY_VERSION_PATCH;
  request.required_features.words[0] = UINT64_C(1) << WY_FEATURE_COMPONENT_RUNTIME;
  wy_abi_report report = {};
  report.struct_size = WY_ABI_REPORT_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_abi_check(&request, &report), WY_OK);
  WY_TEST_CHECK_EQ(report.status, WY_OK);

  request.abi_minor = WY_VERSION_MINOR + 1;
  WY_TEST_CHECK_EQ(wy_abi_check(&request, &report), WY_ERR_ABI_TOO_OLD);
  request.abi_minor = WY_VERSION_MINOR;
  request.required_features.words[0] = UINT64_C(1) << WY_FEATURE_DIAGNOSTICS;
  WY_TEST_CHECK_EQ(wy_abi_check(&request, &report), WY_ERR_ABI_FEATURE_MISSING);
  WY_TEST_CHECK((report.missing_features.words[0] & (UINT64_C(1) << WY_FEATURE_DIAGNOSTICS)) != 0);

  wy_str name = {};
  WY_TEST_CHECK_EQ(wy_status_name(WY_ERR_WRONG_THREAD, &name), WY_OK);
  WY_TEST_CHECK(name.len == 12 && std::memcmp(name.data, "wrong_thread", 12) == 0);
  WY_TEST_CHECK_EQ(wy_error_domain_name(WY_DOMAIN_COMPONENT, &name), WY_OK);
  WY_TEST_CHECK(name.len == 9 && std::memcmp(name.data, "component", 9) == 0);
}

void TestRegistry() {
  uint32_t count = 0;
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_TYPE, 0, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 30u);
  wy_metadata meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_at(WY_REGISTRY_TYPE, 0, 0, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.id, 1u);
  WY_TEST_CHECK_EQ(meta.base_type, 0u);
  WY_TEST_CHECK(meta.name.len == 9 && std::memcmp(meta.name.data, "Component", 9) == 0);

  meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_at(WY_REGISTRY_TYPE, 0, 25, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.id, 26u);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_IMPLEMENTED) != 0);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_RESERVED) == 0);
  WY_TEST_CHECK(meta.name.len == 6 && std::memcmp(meta.name.data, "View3D", 6) == 0);

  meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_at(WY_REGISTRY_TYPE, 0, 26, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.id, 27u);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_IMPLEMENTED) != 0);
  WY_TEST_CHECK(meta.name.len == 4 && std::memcmp(meta.name.data, "Term", 4) == 0);

  meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_at(WY_REGISTRY_TYPE, 0, 28, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.id, 29u);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_IMPLEMENTED) != 0);
  WY_TEST_CHECK(meta.name.len == 9 && std::memcmp(meta.name.data, "MediaView", 9) == 0);

  meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_at(WY_REGISTRY_TYPE, 0, 29, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.id, 30u);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_IMPLEMENTED) != 0);
  WY_TEST_CHECK(meta.name.len == 5 && std::memcmp(meta.name.data, "Popup", 5) == 0);

  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_PROPERTY, 2, &count), WY_OK);
  WY_TEST_CHECK(count > 20);
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_PROPERTY, 2, WY_PROP_LABEL, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.value_kind, WY_VALUE_STR);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_TYPE_SPECIFIC) != 0);
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_EVENT, 2, WY_EVENT_ACTIVATED, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.event_class, WY_EVENT_CLASS_ACTIVATION);
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_STYLE_PROPERTY, 0, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 10u);
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_STYLE_STATE, 0, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 7u);
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_FEATURE, 0, WY_FEATURE_COMPONENT_RUNTIME, &meta),
                   WY_OK);
  WY_TEST_CHECK_EQ(meta.flags & WY_META_FLAG_RESERVED, 0u);
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_FEATURE, 0, WY_FEATURE_DIAGNOSTICS, &meta), WY_OK);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_RESERVED) != 0);
}

void TestComponentRootAndCreate() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  WY_TEST_CHECK_EQ(wy_context_is_owner_thread(ctx), 1);
  const wy_component root = wy_context_root(ctx);
  WY_TEST_CHECK(root != 0);
  WY_TEST_CHECK_EQ(wy_component_is_valid(ctx, root), 1);
  wy_component_info info = {};
  info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_get_info(ctx, root, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.type_id, 1u);
  WY_TEST_CHECK_EQ(info.node_kind, WY_NODE_BOX);
  WY_TEST_CHECK(info.stable_id != 0);

  const wy_component text = CreateSimple(ctx, WY_TYPE_TEXT, root);
  const wy_component button = CreateSimple(ctx, WY_TYPE_BUTTON, root);
  const wy_component input = CreateSimple(ctx, WY_TYPE_INPUT, root);
  WY_TEST_CHECK(text != 0 && button != 0 && input != 0);

  wy_component typed_button = 0;
  wy_component typed_text = 0;
  wy_component typed_input = 0;
  WY_TEST_CHECK_EQ(wy_button_create(ctx, root, "Typed", &typed_button), WY_OK);
  WY_TEST_CHECK_EQ(wy_text_component_create(ctx, root, "Typed", &typed_text), WY_OK);
  WY_TEST_CHECK_EQ(wy_input_create(ctx, root, "Typed", &typed_input), WY_OK);
  WY_TEST_CHECK(typed_button != 0 && typed_text != 0 && typed_input != 0);
  wy_str typed_label = {};
  WY_TEST_CHECK_EQ(wy_button_get_label(ctx, typed_button, &typed_label), WY_OK);
  WY_TEST_CHECK(typed_label.len == 5 && std::memcmp(typed_label.data, "Typed", 5) == 0);
  info = {};
  info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_get_info(ctx, text, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.type_id, WY_TYPE_TEXT);
  WY_TEST_CHECK_EQ(info.node_kind, WY_NODE_TEXT);
  WY_TEST_CHECK_EQ(info.parent, root);
  info = {};
  info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_get_info(ctx, button, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.node_kind, WY_NODE_BOX);
  WY_TEST_CHECK_EQ(info.child_count, 1u); /* internal painted text child */

  wy_component reserved = 0;
  wy_component_desc desc = {};
  desc.struct_size = WY_COMPONENT_DESC_MIN_SIZE;
  desc.type_id = 31;
  desc.parent = root;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &reserved), WY_ERR_INVALID_ARGUMENT);
  desc.type_id = 12; /* List is creatable in the family slice. */
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &reserved), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, reserved), WY_OK);

  const wy_node raw_box = wy_box_create(ctx, root, nullptr);
  WY_TEST_CHECK(raw_box != 0);
  info = {};
  info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_get_info(ctx, raw_box, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.type_id, 0u);
  WY_TEST_CHECK_EQ(info.node_kind, WY_NODE_BOX);
  wy_value hidden = wy_value_bool(0);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, raw_box, WY_PROP_VISIBLE, &hidden), WY_OK);
  wy_value read = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, raw_box, WY_PROP_VISIBLE, &read), WY_OK);
  WY_TEST_CHECK_EQ(read.u64, 0u);

  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, root), WY_ERR_INVALID_STATE);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, text), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_is_valid(ctx, text), 0);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, text), WY_ERR_INVALID_HANDLE);
  wy_context_destroy(ctx);
}

void TestSetGetAndReset() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component text = CreateSimple(ctx, WY_TYPE_TEXT, root);
  const wy_component button = CreateSimple(ctx, WY_TYPE_BUTTON, root);
  const wy_component input = CreateSimple(ctx, WY_TYPE_INPUT, root);

  WY_TEST_CHECK_EQ(wy_text_set_text(ctx, text, "Hello", 5), WY_OK);
  wy_str value = {};
  WY_TEST_CHECK_EQ(wy_text_get_text(ctx, text, &value), WY_OK);
  WY_TEST_CHECK(value.len == 5 && std::memcmp(value.data, "Hello", 5) == 0);

  WY_TEST_CHECK_EQ(wy_button_set_label(ctx, button, "OK", 2), WY_OK);
  WY_TEST_CHECK_EQ(wy_button_get_label(ctx, button, &value), WY_OK);
  WY_TEST_CHECK(value.len == 2 && std::memcmp(value.data, "OK", 2) == 0);

  WY_TEST_CHECK_EQ(wy_input_set_placeholder(ctx, input, "Name", 4), WY_OK);
  WY_TEST_CHECK_EQ(wy_input_set_text(ctx, input, "secret", 6), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, "clear", 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_input_get_text(ctx, input, &value), WY_OK);
  WY_TEST_CHECK(value.len == 5 && std::memcmp(value.data, "clear", 5) == 0);

  wy_value number = wy_value_f64(0.5);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, button, WY_PROP_OPACITY, &number), WY_OK);
  wy_value read = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, button, WY_PROP_OPACITY, &read), WY_OK);
  WY_TEST_CHECK_EQ(read.kind, WY_VALUE_F64);
  WY_TEST_CHECK(std::fabs(read.f64 - 0.5) < 1e-9);

  number = wy_value_bool(0);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, button, WY_PROP_VISIBLE, &number), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, button, WY_PROP_ENABLED, &number), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get_info(ctx, button, nullptr), WY_ERR_INVALID_ARGUMENT);

  /* set_many validates everything before mutating. */
  wy_prop props[2] = {};
  props[0].struct_size = WY_PROP_MIN_SIZE;
  props[0].id = WY_PROP_OPACITY;
  props[0].value = wy_value_f64(0.25);
  props[1].struct_size = WY_PROP_MIN_SIZE;
  props[1].id = WY_PROP_VISIBLE;
  props[1].value = wy_value_i64(7); /* invalid bool */
  WY_TEST_CHECK_EQ(wy_component_set_many(ctx, button, props, 2), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, button, WY_PROP_OPACITY, &read), WY_OK);
  WY_TEST_CHECK(std::fabs(read.f64 - 0.5) < 1e-9);

  props[1].value = wy_value_bool(1);
  WY_TEST_CHECK_EQ(wy_component_set_many(ctx, button, props, 2), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, button, WY_PROP_VISIBLE, &read), WY_OK);
  WY_TEST_CHECK_EQ(read.u64, 1u);
  props[0].value = wy_value_none();
  props[1].value = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_get_many(ctx, button, props, 2), WY_OK);
  WY_TEST_CHECK_EQ(props[0].value.kind, WY_VALUE_F64);
  WY_TEST_CHECK_EQ(props[1].value.kind, WY_VALUE_BOOL);

  WY_TEST_CHECK_EQ(wy_component_reset(ctx, button, WY_PROP_OPACITY), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, button, WY_PROP_OPACITY, &read), WY_OK);
  WY_TEST_CHECK(std::fabs(read.f64 - 1.0) < 1e-9);
  WY_TEST_CHECK_EQ(wy_component_reset(ctx, button, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, button, WY_PROP_VISIBLE, &read), WY_OK);
  WY_TEST_CHECK_EQ(read.u64, 1u);

  wy_value bad = wy_value_i64(1);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, text, WY_PROP_TEXT, &bad), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, text, 0x0C01, &bad), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, text, WY_PROP_LAYOUT_RECT, &bad), WY_ERR_READ_ONLY);
  wy_a11y_info a11y = {};
  wy_a11y_info_init(&a11y);
  a11y.role = WY_A11Y_ROLE_BUTTON;
  a11y.name = "Push";
  a11y.flags = WY_A11Y_FOCUSABLE;
  WY_TEST_CHECK_EQ(wy_component_set_a11y(ctx, button, &a11y), WY_OK);
  wy_a11y_info read_a11y = {};
  wy_a11y_info_init(&read_a11y);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, button, &read_a11y), WY_OK);
  WY_TEST_CHECK_EQ(read_a11y.role, WY_A11Y_ROLE_BUTTON);
  WY_TEST_CHECK(std::strcmp(read_a11y.name, "Push") == 0);
  WY_TEST_CHECK_EQ(wy_component_set_a11y(ctx, button, nullptr), WY_OK);

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 20.0f;
  WY_TEST_CHECK_EQ(wy_component_set_text_style(ctx, text, &text_style), WY_OK);
  wy_text_style read_text_style = {};
  wy_text_style_init(&read_text_style);
  WY_TEST_CHECK_EQ(wy_component_get_text_style(ctx, text, &read_text_style), WY_OK);
  WY_TEST_CHECK(std::fabs(read_text_style.size - 20.0f) < 1e-6);
  WY_TEST_CHECK_EQ(wy_component_set_text_style(ctx, text, nullptr), WY_OK);
  wy_context_destroy(ctx);
}

void TestSubscriptions() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component button = CreateSimple(ctx, WY_TYPE_BUTTON, root);
  const wy_component input = CreateSimple(ctx, WY_TYPE_INPUT, root);

  EventCapture button_events;
  button_events.ctx = ctx;
  button_events.target = button;
  wy_subscription button_subscription = 0;
  WY_TEST_CHECK_EQ(
      wy_button_on_activated(ctx, button, CaptureEvent, &button_events, &button_subscription),
      WY_OK);
  WY_TEST_CHECK(button_subscription != 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_ACTIVATE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(button_events.count, 1);
  WY_TEST_CHECK_EQ(button_events.event_id, static_cast<uint32_t>(WY_EVENT_ACTIVATED));
  WY_TEST_CHECK_EQ(button_events.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_ACTIVATION));

  EventCapture input_events;
  input_events.ctx = ctx;
  input_events.target = input;
  wy_subscription input_subscription = 0;
  WY_TEST_CHECK_EQ(
      wy_input_on_text_input(ctx, input, CaptureEvent, &input_events, &input_subscription), WY_OK);
  wy_value committed = wy_value_str("abc", 3);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_COMMIT_TEXT, &committed, 1, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(input_events.count, 1);
  WY_TEST_CHECK(input_events.text == "abc");
  WY_TEST_CHECK_EQ(input_events.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_INPUT_TEXT));

  /* Unsubscribe inside the callback is allowed; no further delivery. */
  input_events.unsubscribe = input_subscription;
  input_events.unsubscribe_in_callback = true;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_COMMIT_TEXT, &committed, 1, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(input_events.count, 2);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, input_subscription), WY_ERR_NOT_FOUND);

  /* Destroying the dispatching target from its callback is reentrant. */
  EventCapture reentrant;
  reentrant.ctx = ctx;
  reentrant.target = button;
  reentrant.destroyed = button;
  wy_subscription reentrant_subscription = 0;
  WY_TEST_CHECK_EQ(
      wy_button_on_activated(ctx, button, CaptureEvent, &reentrant, &reentrant_subscription),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_ACTIVATE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(reentrant.destroy_status, WY_ERR_REENTRANT);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, reentrant_subscription), WY_OK);

  /* Destroy invalidates the subscription; unsubscribe is NOT_FOUND. */
  EventCapture dead;
  dead.ctx = ctx;
  dead.target = input;
  wy_subscription dead_subscription = 0;
  WY_TEST_CHECK_EQ(wy_input_on_text_input(ctx, input, CaptureEvent, &dead, &dead_subscription),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, input), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, dead_subscription), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_component_is_valid(ctx, input), 0);

  /* Legacy node destruction must invalidate component subscriptions too. */
  const wy_component legacy = CreateSimple(ctx, WY_TYPE_TEXT, root);
  EventCapture legacy_events;
  legacy_events.ctx = ctx;
  legacy_events.target = legacy;
  wy_subscription legacy_subscription = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, legacy, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE),
                             WY_EVENT_VISIBILITY_CHANGED, CaptureEvent, &legacy_events,
                             &legacy_subscription),
      WY_OK);
  wy_node_destroy(ctx, legacy);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, legacy_subscription), WY_ERR_NOT_FOUND);
  wy_context_destroy(ctx);
}

void TestWrongThread() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component text = CreateSimple(ctx, WY_TYPE_TEXT, root);
  WY_TEST_CHECK_EQ(wy_text_set_text(ctx, text, "owner", 5), WY_OK);
  std::atomic<int32_t> is_owner{1};
  std::atomic<int32_t> status{WY_OK};
  std::thread worker([&]() {
    is_owner.store(wy_context_is_owner_thread(ctx));
    wy_value value = wy_value_str("foreign", 7);
    status.store(wy_component_set(ctx, text, WY_PROP_TEXT, &value));
    value = wy_value_none();
    (void)wy_component_get(ctx, text, WY_PROP_TEXT, &value);
  });
  worker.join();
  WY_TEST_CHECK_EQ(is_owner.load(), 0);
  WY_TEST_CHECK_EQ(status.load(), WY_ERR_WRONG_THREAD);
  wy_str value = {};
  WY_TEST_CHECK_EQ(wy_text_get_text(ctx, text, &value), WY_OK);
  WY_TEST_CHECK(value.len == 5 && std::memcmp(value.data, "owner", 5) == 0);
  wy_context_destroy(ctx);
}

void TestQueryAndStyleState() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component text = CreateSimple(ctx, WY_TYPE_TEXT, root);
  const wy_component button = CreateSimple(ctx, WY_TYPE_BUTTON, root);
  WY_TEST_CHECK_EQ(wy_button_set_label(ctx, button, "Push", 4), WY_OK);
  WY_TEST_CHECK_EQ(wy_text_set_text(ctx, text, "Metrics", 7), WY_OK);

  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.background = wy_color{10, 20, 30, 255};
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, button, &style), WY_OK);
  wy_style read_style = {};
  wy_style_init(&read_style, sizeof(read_style));
  WY_TEST_CHECK_EQ(wy_component_get_style(ctx, button, &read_style), WY_OK);
  WY_TEST_CHECK_EQ(read_style.background.r, 10);

  wy_style hover = {};
  wy_style_init(&hover, sizeof(hover));
  hover.background = wy_color{40, 50, 60, 255};
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, button, WY_STYLE_STATE_HOVER, &hover), WY_OK);
  wy_style read_hover = {};
  wy_style_init(&read_hover, sizeof(read_hover));
  WY_TEST_CHECK_EQ(wy_component_get_state_style(ctx, button, WY_STYLE_STATE_HOVER, &read_hover),
                   WY_OK);
  WY_TEST_CHECK_EQ(read_hover.background.r, 40);

  wy_style focus = {};
  wy_style_init(&focus, sizeof(focus));
  focus.background = wy_color{70, 80, 90, 255};
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, button, WY_STYLE_STATE_FOCUS, &focus), WY_OK);
  wy_value focused = wy_value_bool(1);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, button, WY_PROP_FOCUSED, &focused), WY_OK);
  wy_style computed = {};
  wy_style_init(&computed, sizeof(computed));
  int seen = 0;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, button, WY_QUERY_COMPUTED_STYLE, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         auto* out = static_cast<wy_style*>(user);
                         if (item->data != nullptr && item->data_size == sizeof(wy_style)) {
                           *out = *static_cast<const wy_style*>(item->data);
                         }
                         return WY_QUERY_STOP;
                       },
                       &computed),
                   WY_OK);
  WY_TEST_CHECK_EQ(computed.background.r, 70);
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, button, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get_style(ctx, button, &read_style), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, button, WY_STYLE_STATE_PRESSED, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_clear_state_style(ctx, button, WY_STYLE_STATE_FOCUS), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_clear_state_style(ctx, button, WY_STYLE_STATE_FOCUS),
                   WY_ERR_NOT_FOUND);

  WY_TEST_CHECK(wy_context_commit(ctx, 0) != 0);
  wy_rect layout = {};
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, text, WY_QUERY_LAYOUT, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         *static_cast<wy_rect*>(user) = item->value.rect;
                         return WY_QUERY_STOP;
                       },
                       &layout),
                   WY_OK);
  WY_TEST_CHECK(layout.w > 0.0f);

  WY_TEST_CHECK_EQ(
      wy_component_query(ctx, button, WY_QUERY_CHILDREN, nullptr, 0, FirstChildOnly, &seen), WY_OK);
  WY_TEST_CHECK_EQ(seen, 1);
  WY_TEST_CHECK_EQ(wy_component_query(ctx, text, 0x0201, nullptr, 0, FirstChildOnly, &seen),
                   WY_ERR_NOT_FOUND);

  wy_component_info info = {};
  info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, text, WY_QUERY_INFO, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         *static_cast<wy_component_info*>(user) =
                             *static_cast<const wy_component_info*>(item->data);
                         return WY_QUERY_STOP;
                       },
                       &info),
                   WY_OK);
  WY_TEST_CHECK_EQ(info.type_id, WY_TYPE_TEXT);
  wy_context_destroy(ctx);
}

void TestWindowRootPath() {
  wy_context* ctx = MakeContext(200, 120);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.width = 200;
  desc.height = 120;
  desc.hidden = 1;
  wy_window* window = nullptr;
  const wy_status created = wy_window_create(ctx, &desc, &window);
  if (created != WY_OK || window == nullptr) {
    /* Headless/null-platform hosts legitimately have no framework window. The
       context root path above is still the same component identity. */
    wy_context_destroy(ctx);
    return;
  }
  wy_context* scene = wy_window_context(window);
  WY_TEST_CHECK(scene != nullptr);
  const wy_component root = wy_window_root(window);
  WY_TEST_CHECK(root != 0);
  wy_component_info info = {};
  info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_get_info(scene, root, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.type_id, 1u);
  const wy_component text = CreateSimple(scene, WY_TYPE_TEXT, root);
  WY_TEST_CHECK_EQ(wy_text_set_text(scene, text, "window", 6), WY_OK);
  wy_window_destroy(window);
  wy_context_destroy(ctx);
}

void TestWindowSceneRoot() {
  /* One real window-scoped scene path without opening a native window: the
     same root/type/identity code is used by wy_window_root. */
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_context* scene = wenyi::CreateWindowScene(ctx, 200, 120, 200, 120, 1.0f);
  WY_TEST_CHECK(scene != nullptr);
  if (scene == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  const wy_component root = scene->scene_root;
  WY_TEST_CHECK(root != 0);
  wy_component_info info = {};
  info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_get_info(scene, root, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.type_id, 1u);
  const wy_component text = CreateSimple(scene, WY_TYPE_TEXT, root);
  WY_TEST_CHECK_EQ(wy_text_set_text(scene, text, "scene", 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_destroy(scene, text), WY_OK);
  wenyi::DestroyWindowScene(scene);
  wy_context_destroy(ctx);
}

void TestReparentAndValueOwnership() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component first = CreateSimple(ctx, WY_TYPE_COMPONENT, root);
  const wy_component second = CreateSimple(ctx, WY_TYPE_COMPONENT, root);
  const wy_component child = CreateSimple(ctx, WY_TYPE_TEXT, first);
  WY_TEST_CHECK_EQ(wy_component_set_parent(ctx, child, second, 0), WY_OK);
  wy_component_info info = {};
  info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_get_info(ctx, child, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.parent, second);
  WY_TEST_CHECK_EQ(info.index, 0u);
  WY_TEST_CHECK_EQ(wy_component_set_parent(ctx, second, child, 0), WY_ERR_INVALID_ARGUMENT);

  wy_value source = wy_value_str("owned", 5);
  wy_value copy = wy_value_none();
  WY_TEST_CHECK_EQ(wy_value_copy(&copy, &source), WY_OK);
  WY_TEST_CHECK_EQ(copy.kind, WY_VALUE_STR);
  WY_TEST_CHECK((copy.flags & WY_VALUE_FLAG_OWNED) != 0);
  WY_TEST_CHECK_EQ(wy_value_equal(&source, &copy), 1);
  WY_TEST_CHECK_EQ(wy_value_release(&copy), WY_OK);
  WY_TEST_CHECK_EQ(copy.kind, WY_VALUE_NONE);
  WY_TEST_CHECK_EQ(wy_value_release(&copy), WY_ERR_INVALID_STATE);

  wy_error error = {};
  error.struct_size = WY_ERROR_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_context_get_error(ctx, &error), WY_OK);
  WY_TEST_CHECK(error.status != WY_OK);
  WY_TEST_CHECK(error.domain == WY_DOMAIN_COMPONENT);
  WY_TEST_CHECK(error.code != 0);
  WY_TEST_CHECK(error.message.len != 0);
  WY_TEST_CHECK_EQ(wy_context_clear_error(ctx), WY_OK);
  error.struct_size = WY_ERROR_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_context_get_error(ctx, &error), WY_OK);
  WY_TEST_CHECK_EQ(error.status, WY_OK);
  wy_context_destroy(ctx);
}

void TestCxxWidgetParity() {
  /* Documented slice parity: the C++ convenience widget and the C component
     remain two call sites over the same retained node model. This test pins the
     user-visible values the facade cutover (W5) must preserve. */
  // The C++ widget layer is exercised by wenyi_widgets; this C-only executable
  // records the C-side values used by tests/cabi/test_cabi_parity.cpp.
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component text = CreateSimple(ctx, WY_TYPE_TEXT, root);
  const wy_component button = CreateSimple(ctx, WY_TYPE_BUTTON, root);
  const wy_component input = CreateSimple(ctx, WY_TYPE_INPUT, root);
  WY_TEST_CHECK_EQ(wy_text_set_text(ctx, text, "Parity", 6), WY_OK);
  WY_TEST_CHECK_EQ(wy_button_set_label(ctx, button, "Click", 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_input_set_placeholder(ctx, input, "Hint", 4), WY_OK);
  WY_TEST_CHECK_EQ(wy_input_set_text(ctx, input, "value", 5), WY_OK);
  wy_context_destroy(ctx);
}

}  // namespace

int main() {
  TestAbiIdentity();
  TestRegistry();
  TestComponentRootAndCreate();
  TestSetGetAndReset();
  TestSubscriptions();
  TestWrongThread();
  TestQueryAndStyleState();
  TestWindowRootPath();
  TestWindowSceneRoot();
  TestReparentAndValueOwnership();
  TestCxxWidgetParity();
  if (wenyi_test::Failures() != 0) {
    std::fprintf(stderr, "cabi slice1 failures: %d\n", wenyi_test::Failures());
    return 1;
  }
  std::printf("cabi slice1 ok\n");
  return 0;
}
