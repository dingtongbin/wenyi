// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// C-only coverage for the W3/W4 semantic closure: component context and
// providers, keyed child reconciliation/rebuild identity, page cache/deep-link
// restoration, asynchronous message request/reply and window-owned teardown.

#include "test_harness.h"

#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_components.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

wy_context* MakeContext() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_NULL;
  return wy_context_create(&config);
}

wy_app* MakeApp(wy_context* ctx) {
  if (ctx == nullptr) {
    return nullptr;
  }
  wy_app_config config = {};
  wy_app_config_init(&config);
  config.context = ctx;
  wy_app* app = nullptr;
  if (wy_app_create(&config, &app) != WY_OK) {
    return nullptr;
  }
  return app;
}

wy_value MakeI64(int64_t value) { return wy_value_i64(value); }

wy_app_window_desc MakeWindowDesc(uint64_t id, wy_app_window parent, uint32_t modal,
                                  const char* name) {
  wy_app_window_desc desc = {};
  desc.struct_size = WY_APP_WINDOW_DESC_MIN_SIZE;
  desc.id = id;
  desc.parent = parent;
  desc.modal = modal;
  desc.name =
      wy_str{static_cast<uint32_t>(std::char_traits<char>::length(name)), WY_STR_STATIC, name};
  return desc;
}

void TestAbiSurface() {
  WY_TEST_CHECK_EQ(WY_VERSION_MAJOR, 0u);
  WY_TEST_CHECK_EQ(WY_VERSION_MINOR, 1u);
  WY_TEST_CHECK_EQ(WY_VERSION_PATCH, 0u);
  WY_TEST_CHECK_EQ(WY_APP_ABI_FEATURE_LEVEL, 1u);
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_CONTEXT), 1);
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_KEYED_CHILDREN), 1);
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_ROUTER_RESTORE), 1);
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_MESSAGE_REQUESTS), 1);
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_WINDOW_TASKS), 1);
  WY_TEST_CHECK_EQ(wy_app_supports(UINT64_C(1) << 40), 0);

  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_app* app = MakeApp(ctx);
  WY_TEST_CHECK(app != nullptr);
  if (app == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  wy_app_info info = {};
  info.struct_size = WY_APP_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_get_info(app, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.abi_major, WY_VERSION_MAJOR);
  WY_TEST_CHECK_EQ(info.abi_minor, WY_VERSION_MINOR);
  WY_TEST_CHECK_EQ(info.abi_revision, WY_VERSION_PATCH);
  WY_TEST_CHECK((info.feature_bits & WY_APP_FEATURE_MESSAGE_REQUESTS) != 0);
  WY_TEST_CHECK_EQ(info.pending_request_count, 0u);

  wy_app_info legacy;
  std::memset(&legacy, 0xAA, sizeof(legacy));
  legacy.struct_size = static_cast<uint32_t>(offsetof(wy_app_info, reserved2));
  WY_TEST_CHECK_EQ(wy_app_get_info(app, &legacy), WY_OK);
  WY_TEST_CHECK_EQ(legacy.pending_request_count, 0xAAAAAAAAu);

  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

struct BuildProbe {
  wy_app* app = nullptr;
  int builds = 0;
  uint64_t context_key = 0;
  bool has_context = false;
  int64_t context_i64 = 0;
  wy_status build_status = WY_OK;
  wy_component last_root = 0;
};

wy_status WY_CALL BuildProbeButton(void* user, const wy_app_component_build_context* context,
                                   wy_component* out_root) {
  BuildProbe* probe = static_cast<BuildProbe*>(user);
  if (probe == nullptr || context == nullptr || out_root == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++probe->builds;
  if (probe->build_status != WY_OK) {
    return probe->build_status;
  }
  if (probe->context_key != 0) {
    wy_value value = wy_value_zero();
    if (wy_app_component_get_context(context->app, context->instance, probe->context_key, &value) ==
        WY_OK) {
      probe->has_context = true;
      if (value.kind == WY_VALUE_I64) {
        probe->context_i64 = value.i64;
      }
      wy_value_release(&value);
    }
  }
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = context->parent;
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 80.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 24.0f;
  desc.style = &style;
  wy_component root = 0;
  const wy_status status = wy_component_create(wy_app_context(context->app), &desc, &root);
  if (status != WY_OK) {
    return status;
  }
  probe->last_root = root;
  *out_root = root;
  return WY_OK;
}

wy_app_component_def RegisterDef(wy_app* app, uint64_t id, const char* name, BuildProbe* probe,
                                 uint32_t update_policy, const wy_store_field_desc* props,
                                 uint32_t prop_count, const wy_store_field_desc* state,
                                 uint32_t state_count) {
  wy_app_component_def_desc desc = {};
  desc.struct_size = WY_APP_COMPONENT_DEF_DESC_MIN_SIZE;
  desc.id = id;
  desc.name =
      wy_str{static_cast<uint32_t>(std::char_traits<char>::length(name)), WY_STR_STATIC, name};
  desc.props = props;
  desc.prop_count = prop_count;
  desc.state = state;
  desc.state_count = state_count;
  desc.build = BuildProbeButton;
  desc.user = probe;
  desc.update_policy = update_policy;
  wy_app_component_def definition = 0;
  WY_TEST_CHECK_EQ(wy_app_component_def_register(app, &desc, &definition), WY_OK);
  return definition;
}

wy_app_component_instance CreateInstance(wy_app* app, wy_app_component_def definition,
                                         wy_app_component_instance parent, uint64_t key,
                                         const wy_app_value* props, uint32_t prop_count,
                                         wy_status expected = WY_OK) {
  wy_app_component_instance_desc desc = {};
  desc.struct_size = WY_APP_COMPONENT_INSTANCE_DESC_MIN_SIZE;
  desc.definition = definition;
  desc.parent_instance = parent;
  desc.key = key;
  desc.props = props;
  desc.prop_count = prop_count;
  wy_app_component_instance instance = 0;
  const wy_status status = wy_app_component_create(app, &desc, &instance);
  WY_TEST_CHECK_EQ(status, expected);
  return instance;
}

wy_store_field_desc MakeField(uint64_t key, uint32_t kind, const char* name) {
  wy_store_field_desc field = {};
  field.struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  field.key = key;
  field.value_kind = kind;
  field.name =
      wy_str{static_cast<uint32_t>(std::char_traits<char>::length(name)), WY_STR_STATIC, name};
  return field;
}

void TestComponentContext() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_app* app = MakeApp(ctx);
  WY_TEST_CHECK(app != nullptr);
  if (app == nullptr) {
    wy_context_destroy(ctx);
    return;
  }

  BuildProbe provider_probe;
  provider_probe.app = app;
  BuildProbe consumer_probe;
  consumer_probe.app = app;
  consumer_probe.context_key = 500;
  BuildProbe manual_probe;
  manual_probe.app = app;
  manual_probe.context_key = 500;
  BuildProbe grandchild_probe;
  grandchild_probe.app = app;
  grandchild_probe.context_key = 500;

  const wy_app_component_def provider_def =
      RegisterDef(app, 900, "context.provider", &provider_probe, WY_APP_COMPONENT_UPDATE_MANUAL,
                  nullptr, 0, nullptr, 0);
  const wy_app_component_def consumer_def =
      RegisterDef(app, 901, "context.consumer", &consumer_probe, WY_APP_COMPONENT_UPDATE_REBUILD,
                  nullptr, 0, nullptr, 0);
  const wy_app_component_def manual_def =
      RegisterDef(app, 902, "context.manual", &manual_probe, WY_APP_COMPONENT_UPDATE_MANUAL,
                  nullptr, 0, nullptr, 0);
  const wy_app_component_def grandchild_def =
      RegisterDef(app, 903, "context.grandchild", &grandchild_probe,
                  WY_APP_COMPONENT_UPDATE_REBUILD, nullptr, 0, nullptr, 0);
  const wy_app_component_def missing_def =
      RegisterDef(app, 904, "context.missing", &consumer_probe, WY_APP_COMPONENT_UPDATE_MANUAL,
                  nullptr, 0, nullptr, 0);

  wy_store_field_desc required = MakeField(500, WY_VALUE_I64, "context.value");
  wy_store_field_desc missing_required = MakeField(501, WY_VALUE_I64, "context.missing");
  WY_TEST_CHECK_EQ(wy_app_component_def_require_context(app, consumer_def, &required, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_def_require_context(app, manual_def, &required, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_def_require_context(app, grandchild_def, &required, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_def_require_context(app, missing_def, &missing_required, 1),
                   WY_OK);

  wy_app_component_instance provider = CreateInstance(app, provider_def, 0, 0, nullptr, 0);
  WY_TEST_CHECK(provider != 0);
  WY_TEST_CHECK_EQ(provider_probe.builds, 1);

  // Required context is explicit: a missing ancestor value is a create error.
  const wy_app_component_instance missing_instance =
      CreateInstance(app, consumer_def, provider, 1, nullptr, 0, WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(missing_instance, 0);

  const wy_value seven = MakeI64(7);
  WY_TEST_CHECK_EQ(wy_app_component_set_context(app, provider, 500, &seven), WY_OK);

  wy_app_component_instance consumer = CreateInstance(app, consumer_def, provider, 1, nullptr, 0);
  WY_TEST_CHECK(consumer != 0);
  WY_TEST_CHECK_EQ(consumer_probe.builds, 1);
  WY_TEST_CHECK(consumer_probe.has_context);
  WY_TEST_CHECK_EQ(consumer_probe.context_i64, 7);
  wy_app_component_instance manual = CreateInstance(app, manual_def, provider, 2, nullptr, 0);
  WY_TEST_CHECK(manual != 0);
  WY_TEST_CHECK_EQ(manual_probe.context_i64, 7);

  {
    wy_value value = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_app_component_get_context(app, consumer, 500, &value), WY_OK);
    WY_TEST_CHECK_EQ(value.kind, WY_VALUE_I64);
    WY_TEST_CHECK_EQ(value.i64, 7);
    wy_value missing_value = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_app_component_get_context(app, consumer, 501, &missing_value),
                     WY_ERR_NOT_FOUND);
  }

  // Context declarations are immutable while instances exist.
  WY_TEST_CHECK_EQ(wy_app_component_def_require_context(app, consumer_def, nullptr, 0),
                   WY_ERR_BUSY);

  const wy_value eight = MakeI64(8);
  const int consumer_builds = consumer_probe.builds;
  const int manual_builds = manual_probe.builds;
  WY_TEST_CHECK_EQ(wy_app_component_set_context(app, provider, 500, &eight), WY_OK);
  // Only the REBUILD consumer is rebuilt. The manual consumer reads the new
  // value without a structural rebuild.
  WY_TEST_CHECK_EQ(consumer_probe.builds, consumer_builds + 1);
  WY_TEST_CHECK_EQ(consumer_probe.context_i64, 8);
  WY_TEST_CHECK_EQ(manual_probe.builds, manual_builds);
  WY_TEST_CHECK_EQ(wy_app_component_request_rebuild(app, manual), WY_OK);
  WY_TEST_CHECK_EQ(manual_probe.builds, manual_builds + 1);
  WY_TEST_CHECK_EQ(manual_probe.context_i64, 8);

  // A closer provider shadows the outer one. Outer changes do not rebuild a
  // consumer whose effective value still comes from the closer provider.
  wy_app_component_instance grandchild = CreateInstance(app, grandchild_def, manual, 3, nullptr, 0);
  WY_TEST_CHECK(grandchild != 0);
  WY_TEST_CHECK_EQ(grandchild_probe.context_i64, 8);
  const wy_value nine = MakeI64(9);
  const int grandchild_builds = grandchild_probe.builds;
  WY_TEST_CHECK_EQ(wy_app_component_set_context(app, manual, 500, &nine), WY_OK);
  WY_TEST_CHECK_EQ(grandchild_probe.builds, grandchild_builds + 1);
  WY_TEST_CHECK_EQ(grandchild_probe.context_i64, 9);
  const wy_value ten = MakeI64(10);
  WY_TEST_CHECK_EQ(wy_app_component_set_context(app, provider, 500, &ten), WY_OK);
  WY_TEST_CHECK_EQ(grandchild_probe.builds, grandchild_builds + 1);
  {
    wy_value value = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_app_component_get_context(app, grandchild, 500, &value), WY_OK);
    WY_TEST_CHECK_EQ(value.i64, 9);
  }

  // A provider type change is rejected when a live consumer declares the old
  // type; the previous value remains visible.
  const wy_value text = wy_value_str("not an i64", 10);
  WY_TEST_CHECK_EQ(wy_app_component_set_context(app, manual, 500, &text), WY_ERR_INVALID_ARGUMENT);
  {
    wy_value value = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_app_component_get_context(app, grandchild, 500, &value), WY_OK);
    WY_TEST_CHECK_EQ(value.i64, 9);
  }

  // Missing required context is an explicit failure for a separate definition.
  CreateInstance(app, missing_def, provider, 4, nullptr, 0, WY_ERR_NOT_FOUND);

  WY_TEST_CHECK_EQ(wy_app_component_destroy(app, grandchild), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_destroy(app, manual), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_destroy(app, consumer), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_def_require_context(app, consumer_def, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_destroy(app, provider), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_def_unregister(app, missing_def), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_def_unregister(app, grandchild_def), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_def_unregister(app, manual_def), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_def_unregister(app, consumer_def), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_def_unregister(app, provider_def), WY_OK);

  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

struct CleanupLog {
  int cleanups = 0;
};

wy_status WY_CALL OnCleanup(void* user, wy_app_component_instance instance, uint32_t phase,
                            wy_app_effect effect) {
  (void)instance;
  (void)effect;
  if (phase == WY_APP_EFFECT_CLEANUP && user != nullptr) {
    ++static_cast<CleanupLog*>(user)->cleanups;
  }
  return WY_OK;
}

void TestKeyedChildren() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_app* app = MakeApp(ctx);
  WY_TEST_CHECK(app != nullptr);
  if (app == nullptr) {
    wy_context_destroy(ctx);
    return;
  }

  BuildProbe parent_probe;
  parent_probe.app = app;
  BuildProbe child_probe;
  child_probe.app = app;
  BuildProbe failing_probe;
  failing_probe.app = app;
  failing_probe.build_status = WY_ERR_INVALID_STATE;

  const wy_store_field_desc child_state = MakeField(10, WY_VALUE_I64, "local");
  wy_store_field_desc child_prop = MakeField(30, WY_VALUE_I64, "immutable");
  child_prop.flags = WY_STORE_FIELD_READ_ONLY;
  const wy_store_field_desc parent_prop = MakeField(20, WY_VALUE_I64, "version");
  const wy_app_component_def parent_def =
      RegisterDef(app, 1000, "keyed.parent", &parent_probe, WY_APP_COMPONENT_UPDATE_REBUILD,
                  &parent_prop, 1, nullptr, 0);
  const wy_app_component_def child_def =
      RegisterDef(app, 1001, "keyed.child", &child_probe, WY_APP_COMPONENT_UPDATE_BIND_ONLY,
                  &child_prop, 1, &child_state, 1);
  const wy_app_component_def failing_def =
      RegisterDef(app, 1002, "keyed.failing", &failing_probe, WY_APP_COMPONENT_UPDATE_MANUAL,
                  nullptr, 0, nullptr, 0);

  const wy_app_value parent_props[1] = {{20, MakeI64(1)}};
  wy_app_component_instance parent = CreateInstance(app, parent_def, 0, 0, parent_props, 1);
  WY_TEST_CHECK(parent != 0);

  const wy_app_value child_one_props[1] = {{30, MakeI64(1)}};
  const wy_app_value child_two_props[1] = {{30, MakeI64(2)}};
  wy_app_component_child_desc desired[2] = {};
  desired[0].struct_size = WY_APP_COMPONENT_CHILD_DESC_MIN_SIZE;
  desired[0].definition = child_def;
  desired[0].key = 1;
  desired[0].props = child_one_props;
  desired[0].prop_count = 1;
  desired[1].struct_size = WY_APP_COMPONENT_CHILD_DESC_MIN_SIZE;
  desired[1].definition = child_def;
  desired[1].key = 2;
  desired[1].props = child_two_props;
  desired[1].prop_count = 1;
  WY_TEST_CHECK_EQ(wy_app_component_reconcile_children(app, parent, desired, 2), WY_OK);
  wy_app_component_instance first = 0;
  wy_app_component_instance second = 0;
  WY_TEST_CHECK_EQ(wy_app_component_find(app, parent, 1, &first), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_find(app, parent, 2, &second), WY_OK);
  WY_TEST_CHECK(first != 0 && second != 0 && first != second);
  WY_TEST_CHECK_EQ(child_probe.builds, 2);

  const wy_value forty_two = MakeI64(42);
  WY_TEST_CHECK_EQ(wy_app_component_set_state(app, second, 10, &forty_two), WY_OK);
  wy_component first_root_before = 0;
  wy_component second_root_before = 0;
  WY_TEST_CHECK_EQ(wy_app_component_get_root(app, first, &first_root_before), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_get_root(app, second, &second_root_before), WY_OK);
  const int parent_builds = parent_probe.builds;
  const int child_builds = child_probe.builds;

  // Parent rebuild preserves the keyed child instances, their local state and
  // effects, while rebuilding their native roots under the new parent root.
  WY_TEST_CHECK_EQ(wy_app_component_request_rebuild(app, parent), WY_OK);
  WY_TEST_CHECK_EQ(parent_probe.builds, parent_builds + 1);
  WY_TEST_CHECK_EQ(child_probe.builds, child_builds + 2);
  wy_app_component_instance first_after = 0;
  wy_app_component_instance second_after = 0;
  WY_TEST_CHECK_EQ(wy_app_component_find(app, parent, 1, &first_after), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_find(app, parent, 2, &second_after), WY_OK);
  WY_TEST_CHECK_EQ(first_after, first);
  WY_TEST_CHECK_EQ(second_after, second);
  {
    wy_value state = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_app_component_get_state(app, second, 10, &state), WY_OK);
    WY_TEST_CHECK_EQ(state.i64, 42);
  }
  wy_component first_root_after = 0;
  wy_component second_root_after = 0;
  WY_TEST_CHECK_EQ(wy_app_component_get_root(app, first, &first_root_after), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_get_root(app, second, &second_root_after), WY_OK);
  WY_TEST_CHECK(first_root_after != 0 && second_root_after != 0);
  WY_TEST_CHECK(first_root_after != first_root_before);
  WY_TEST_CHECK(second_root_after != second_root_before);
  WY_TEST_CHECK_EQ(wy_component_is_valid(ctx, first_root_after), 1);
  WY_TEST_CHECK_EQ(wy_component_is_valid(ctx, second_root_after), 1);

  // A rebuild policy props update uses the same identity-preserving path.
  const wy_app_value parent_props2[1] = {{20, MakeI64(2)}};
  WY_TEST_CHECK_EQ(wy_app_component_set_props(app, parent, parent_props2, 1), WY_OK);
  wy_app_component_instance second_props_after = 0;
  WY_TEST_CHECK_EQ(wy_app_component_find(app, parent, 2, &second_props_after), WY_OK);
  WY_TEST_CHECK_EQ(second_props_after, second);
  {
    wy_value state = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_app_component_get_state(app, second, 10, &state), WY_OK);
    WY_TEST_CHECK_EQ(state.i64, 42);
  }

  CleanupLog cleanup;
  wy_app_effect_desc effect_desc = {};
  effect_desc.struct_size = WY_APP_EFFECT_DESC_MIN_SIZE;
  effect_desc.callback = OnCleanup;
  effect_desc.user = &cleanup;
  wy_app_effect effect = 0;
  WY_TEST_CHECK_EQ(wy_app_component_effect_add(app, first, &effect_desc, &effect), WY_OK);

  // Reconcile retains key 2 (same instance and state), removes key 1, and adds
  // key 3 in request order.
  wy_app_component_child_desc next[2] = {};
  next[0].struct_size = WY_APP_COMPONENT_CHILD_DESC_MIN_SIZE;
  next[0].definition = child_def;
  next[0].key = 3;
  next[0].props = child_one_props;
  next[0].prop_count = 1;
  next[1].struct_size = WY_APP_COMPONENT_CHILD_DESC_MIN_SIZE;
  next[1].definition = child_def;
  next[1].key = 2;
  next[1].props = child_two_props;
  next[1].prop_count = 1;
  WY_TEST_CHECK_EQ(wy_app_component_reconcile_children(app, parent, next, 2), WY_OK);
  WY_TEST_CHECK_EQ(cleanup.cleanups, 1);
  WY_TEST_CHECK_EQ(wy_app_component_find(app, parent, 1, &first_after), WY_ERR_NOT_FOUND);
  wy_app_component_instance second_reconciled = 0;
  wy_app_component_instance third = 0;
  WY_TEST_CHECK_EQ(wy_app_component_find(app, parent, 2, &second_reconciled), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_find(app, parent, 3, &third), WY_OK);
  WY_TEST_CHECK_EQ(second_reconciled, second);
  WY_TEST_CHECK(third != 0 && third != second);
  {
    wy_value state = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_app_component_get_state(app, second, 10, &state), WY_OK);
    WY_TEST_CHECK_EQ(state.i64, 42);
  }

  // Duplicate keys reject the whole reconcile before mutation.
  wy_app_component_child_desc duplicate[2] = {};
  duplicate[0].struct_size = WY_APP_COMPONENT_CHILD_DESC_MIN_SIZE;
  duplicate[0].definition = child_def;
  duplicate[0].key = 2;
  duplicate[1] = duplicate[0];
  WY_TEST_CHECK_EQ(wy_app_component_reconcile_children(app, parent, duplicate, 2),
                   WY_ERR_ALREADY_EXISTS);
  WY_TEST_CHECK_EQ(wy_app_component_find(app, parent, 3, &third), WY_OK);

  // A read-only child prop may be restated unchanged, but cannot change.
  const wy_app_value changed_prop[1] = {{30, MakeI64(99)}};
  wy_app_component_child_desc read_only_change[1] = {};
  read_only_change[0].struct_size = WY_APP_COMPONENT_CHILD_DESC_MIN_SIZE;
  read_only_change[0].definition = child_def;
  read_only_change[0].key = 2;
  read_only_change[0].props = changed_prop;
  read_only_change[0].prop_count = 1;
  WY_TEST_CHECK_EQ(wy_app_component_reconcile_children(app, parent, read_only_change, 1),
                   WY_ERR_READ_ONLY);
  WY_TEST_CHECK_EQ(wy_app_component_find(app, parent, 3, &third), WY_OK);
  // A retained key cannot switch definition.
  wy_app_component_child_desc switched[1] = {};
  switched[0].struct_size = WY_APP_COMPONENT_CHILD_DESC_MIN_SIZE;
  switched[0].definition = parent_def;
  switched[0].key = 2;
  WY_TEST_CHECK_EQ(wy_app_component_reconcile_children(app, parent, switched, 1),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_app_component_find(app, parent, 2, &second_reconciled), WY_OK);
  WY_TEST_CHECK_EQ(second_reconciled, second);

  // A build failure for a new key rolls back only the additions and leaves the
  // previous collection intact.
  wy_app_component_child_desc failing[2] = {};
  failing[0].struct_size = WY_APP_COMPONENT_CHILD_DESC_MIN_SIZE;
  failing[0].definition = child_def;
  failing[0].key = 3;
  failing[1].struct_size = WY_APP_COMPONENT_CHILD_DESC_MIN_SIZE;
  failing[1].definition = failing_def;
  failing[1].key = 9;
  WY_TEST_CHECK_EQ(wy_app_component_reconcile_children(app, parent, failing, 2),
                   WY_ERR_INVALID_STATE);
  WY_TEST_CHECK_EQ(wy_app_component_find(app, parent, 3, &third), WY_OK);
  wy_app_component_instance missing = 0;
  WY_TEST_CHECK_EQ(wy_app_component_find(app, parent, 9, &missing), WY_ERR_NOT_FOUND);

  // Empty reconcile removes every keyed child.
  WY_TEST_CHECK_EQ(wy_app_component_reconcile_children(app, parent, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_find(app, parent, 2, &second_reconciled), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_app_component_find(app, parent, 3, &third), WY_ERR_NOT_FOUND);

  WY_TEST_CHECK_EQ(wy_app_component_destroy(app, parent), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_def_unregister(app, failing_def), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_def_unregister(app, child_def), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_def_unregister(app, parent_def), WY_OK);
  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

struct PageProbe {
  int builds = 0;
  int enters = 0;
  int leaves = 0;
  int disposes = 0;
  wy_status can_leave = WY_OK;
  wy_app* app = nullptr;
  wy_status reentrant_status = WY_OK;
  int reentrant_attempts = 0;
  wy_app_window last_window = 0;
  wy_context* last_scene = nullptr;
  wy_app_page last_page = 0;
};

wy_status WY_CALL ProbePageBuild(void* user, const wy_app_page_context* context,
                                 wy_component* out_root) {
  PageProbe* probe = static_cast<PageProbe*>(user);
  if (probe == nullptr || context == nullptr || out_root == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++probe->builds;
  probe->last_window = context->window;
  probe->last_scene = context->scene_context;
  probe->last_page = context->page;
  if (context->scene_context == nullptr) {
    return WY_ERR_INVALID_STATE;
  }
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = context->parent;
  wy_component root = 0;
  const wy_status status = wy_component_create(context->scene_context, &desc, &root);
  if (status != WY_OK) {
    return status;
  }
  *out_root = root;
  return WY_OK;
}

wy_status WY_CALL ProbePageEnter(void* user, const wy_app_page_context* context) {
  (void)context;
  if (user != nullptr) {
    ++static_cast<PageProbe*>(user)->enters;
  }
  return WY_OK;
}

wy_status WY_CALL ProbePageLeave(void* user, const wy_app_page_context* context) {
  (void)context;
  if (user != nullptr) {
    ++static_cast<PageProbe*>(user)->leaves;
  }
  return WY_OK;
}

wy_status WY_CALL ProbePageCanLeave(void* user, const wy_app_page_context* context) {
  (void)context;
  return user == nullptr ? WY_OK : static_cast<PageProbe*>(user)->can_leave;
}

wy_status WY_CALL ProbePageCanLeaveReenter(void* user, const wy_app_page_context* context) {
  (void)context;
  PageProbe* probe = static_cast<PageProbe*>(user);
  if (probe == nullptr) {
    return WY_OK;
  }
  if (probe->app != nullptr && probe->reentrant_attempts == 0) {
    ++probe->reentrant_attempts;
    probe->reentrant_status = wy_app_router_navigate_path(
        probe->app, wy_str{10, WY_STR_STATIC, "/users/999"}, nullptr, 0);
  }
  return probe->can_leave;
}

wy_status WY_CALL ProbePageDispose(void* user, const wy_app_page_context* context) {
  (void)context;
  if (user != nullptr) {
    ++static_cast<PageProbe*>(user)->disposes;
  }
  return WY_OK;
}

void FillPageOps(wy_app_page_ops* ops, PageProbe* probe) {
  *ops = {};
  ops->struct_size = WY_APP_PAGE_OPS_MIN_SIZE;
  ops->build = ProbePageBuild;
  ops->enter = ProbePageEnter;
  ops->leave = ProbePageLeave;
  ops->can_leave = ProbePageCanLeave;
  ops->dispose = ProbePageDispose;
  ops->user = probe;
}

wy_app_route RegisterRoute(wy_app* app, uint64_t id, const char* path, const char* name,
                           wy_app_page_ops* ops, uint32_t cache_policy, uint32_t presentation,
                           const wy_store_field_desc* params, uint32_t param_count) {
  wy_app_route_desc desc = {};
  desc.struct_size = WY_APP_ROUTE_DESC_MIN_SIZE;
  desc.id = id;
  desc.path =
      wy_str{static_cast<uint32_t>(std::char_traits<char>::length(path)), WY_STR_STATIC, path};
  desc.name =
      wy_str{static_cast<uint32_t>(std::char_traits<char>::length(name)), WY_STR_STATIC, name};
  desc.ops = ops;
  desc.cache_policy = cache_policy;
  desc.presentation = presentation;
  desc.params = params;
  desc.param_count = param_count;
  wy_app_route route = 0;
  WY_TEST_CHECK_EQ(wy_app_route_register(app, &desc, &route), WY_OK);
  return route;
}

int64_t ReadPageParam(wy_app* app, wy_app_page page, uint64_t key) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_app_page_get_param(app, page, key, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.kind, WY_VALUE_I64);
  return value.i64;
}

void TestPageCacheDeepLinkAndRestore() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_app* app = MakeApp(ctx);
  WY_TEST_CHECK(app != nullptr);
  if (app == nullptr) {
    wy_context_destroy(ctx);
    return;
  }

  PageProbe plain;
  PageProbe retain;
  PageProbe users;
  PageProbe me;
  PageProbe modal;
  wy_app_page_ops plain_ops = {};
  wy_app_page_ops retain_ops = {};
  wy_app_page_ops users_ops = {};
  wy_app_page_ops me_ops = {};
  wy_app_page_ops modal_ops = {};
  FillPageOps(&plain_ops, &plain);
  FillPageOps(&retain_ops, &retain);
  FillPageOps(&users_ops, &users);
  users_ops.can_leave = ProbePageCanLeaveReenter;
  FillPageOps(&me_ops, &me);
  FillPageOps(&modal_ops, &modal);

  wy_store_field_desc required_user_id = MakeField(1, WY_VALUE_I64, "id");
  required_user_id.flags = WY_STORE_FIELD_REQUIRED;
  const wy_app_route plain_route =
      RegisterRoute(app, 2000, "/plain", "plain", &plain_ops, WY_APP_PAGE_CACHE_NONE,
                    WY_APP_ROUTE_PAGE, nullptr, 0);
  const wy_app_route retain_route =
      RegisterRoute(app, 2001, "/retain", "retain", &retain_ops, WY_APP_PAGE_CACHE_RETAIN,
                    WY_APP_ROUTE_PAGE, nullptr, 0);
  const wy_app_route users_route =
      RegisterRoute(app, 2002, "/users/:id", "users", &users_ops, WY_APP_PAGE_CACHE_NONE,
                    WY_APP_ROUTE_PAGE, &required_user_id, 1);
  // Registered after the pattern: exact match still wins.
  const wy_app_route me_route = RegisterRoute(
      app, 2003, "/users/me", "me", &me_ops, WY_APP_PAGE_CACHE_NONE, WY_APP_ROUTE_PAGE, nullptr, 0);
  const wy_app_route modal_route =
      RegisterRoute(app, 2004, "/modal", "modal", &modal_ops, WY_APP_PAGE_CACHE_NONE,
                    WY_APP_ROUTE_MODAL, nullptr, 0);

  wy_app_page page = 0;
  wy_app_route route = 0;
  WY_TEST_CHECK_EQ(
      wy_app_router_navigate_path(app, wy_str{9, WY_STR_STATIC, "/users/42"}, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &page, &route), WY_OK);
  WY_TEST_CHECK_EQ(route, users_route);
  WY_TEST_CHECK_EQ(ReadPageParam(app, page, 1), 42);

  // A leave guard that reenters pattern navigation must not replace the
  // parameters of the outer navigation.
  users.app = app;
  WY_TEST_CHECK_EQ(
      wy_app_router_navigate_path(app, wy_str{9, WY_STR_STATIC, "/users/7"}, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(users.reentrant_attempts, 1);
  WY_TEST_CHECK_EQ(users.reentrant_status, WY_ERR_REENTRANT);
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &page, &route), WY_OK);
  WY_TEST_CHECK_EQ(route, users_route);
  WY_TEST_CHECK_EQ(ReadPageParam(app, page, 1), 7);

  const wy_status me_status =
      wy_app_router_navigate_path(app, wy_str{9, WY_STR_STATIC, "/users/me"}, nullptr, 0);
  WY_TEST_CHECK_EQ(me_status, WY_OK);
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &page, &route), WY_OK);
  WY_TEST_CHECK_EQ(route, me_route);

  WY_TEST_CHECK_EQ(
      wy_app_router_navigate_path(app, wy_str{12, WY_STR_STATIC, "/users/bad-id"}, nullptr, 0),
      WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(
      wy_app_router_navigate_path(app, wy_str{8, WY_STR_STATIC, "/unknown"}, nullptr, 0),
      WY_ERR_NOT_FOUND);

  const wy_app_value explicit_id = {1, MakeI64(9)};
  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, users_route, &explicit_id, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &page, &route), WY_OK);
  WY_TEST_CHECK_EQ(ReadPageParam(app, page, 1), 9);

  // Page cache policy: NONE destroys the root on leave and rebuilds on
  // reactivation; RETAIN keeps the root and only toggles visibility.
  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, plain_route, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(plain.builds, 1);
  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, retain_route, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(retain.builds, 1);
  wy_component retained_root = 0;
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &page, &route), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_page_get_root(app, page, &retained_root), WY_OK);
  WY_TEST_CHECK(retained_root != 0);

  WY_TEST_CHECK_EQ(wy_app_router_back(app), WY_OK);
  WY_TEST_CHECK_EQ(plain.builds, 2);
  WY_TEST_CHECK_EQ(retain.builds, 1);
  {
    wy_value visible = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, retained_root, WY_PROP_VISIBLE, &visible), WY_OK);
    WY_TEST_CHECK_EQ(visible.kind, WY_VALUE_BOOL);
    WY_TEST_CHECK_EQ(visible.i64, 0);
  }
  WY_TEST_CHECK_EQ(wy_app_router_forward(app), WY_OK);
  WY_TEST_CHECK_EQ(retain.builds, 1);
  WY_TEST_CHECK_EQ(retain.enters, 2);
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &page, &route), WY_OK);
  WY_TEST_CHECK_EQ(route, retain_route);

  // Explicit restoration validates every entry before touching the current
  // stack. Insert a modal page to prove the whole history is replaced.
  WY_TEST_CHECK_EQ(wy_app_router_push_modal(app, modal_route, nullptr, 0), WY_OK);
  uint32_t stack = 0;
  WY_TEST_CHECK_EQ(wy_app_router_stack_size(app, &stack), WY_OK);
  const uint32_t stack_before_restore = stack;

  wy_app_route_entry invalid[1] = {};
  invalid[0].struct_size = WY_APP_ROUTE_ENTRY_MIN_SIZE;
  invalid[0].route = 999999;
  WY_TEST_CHECK_EQ(wy_app_router_restore(app, invalid, 1, 0), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_router_stack_size(app, &stack), WY_OK);
  WY_TEST_CHECK_EQ(stack, stack_before_restore);

  wy_app_route_entry out_of_range[1] = {};
  out_of_range[0].struct_size = WY_APP_ROUTE_ENTRY_MIN_SIZE;
  out_of_range[0].route = retain_route;
  WY_TEST_CHECK_EQ(wy_app_router_restore(app, out_of_range, 1, 1), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_app_router_stack_size(app, &stack), WY_OK);
  WY_TEST_CHECK_EQ(stack, stack_before_restore);

  wy_app_route_entry missing_param[1] = {};
  missing_param[0].struct_size = WY_APP_ROUTE_ENTRY_MIN_SIZE;
  missing_param[0].route = users_route;
  WY_TEST_CHECK_EQ(wy_app_router_restore(app, missing_param, 1, 0), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_app_router_stack_size(app, &stack), WY_OK);
  WY_TEST_CHECK_EQ(stack, stack_before_restore);

  modal.can_leave = WY_ERR_DENIED;
  wy_app_route_entry denied[1] = {};
  denied[0].struct_size = WY_APP_ROUTE_ENTRY_MIN_SIZE;
  denied[0].route = retain_route;
  WY_TEST_CHECK_EQ(wy_app_router_restore(app, denied, 1, 0), WY_ERR_DENIED);
  WY_TEST_CHECK_EQ(wy_app_router_stack_size(app, &stack), WY_OK);
  WY_TEST_CHECK_EQ(stack, stack_before_restore);
  modal.can_leave = WY_OK;
  WY_TEST_CHECK_EQ(wy_app_router_pop_modal(app), WY_OK);

  const wy_app_value restored_id = {1, MakeI64(5)};
  wy_app_route_entry restored[2] = {};
  restored[0].struct_size = WY_APP_ROUTE_ENTRY_MIN_SIZE;
  restored[0].route = retain_route;
  restored[1].struct_size = WY_APP_ROUTE_ENTRY_MIN_SIZE;
  restored[1].route = users_route;
  restored[1].params = &restored_id;
  restored[1].param_count = 1;
  const int users_builds = users.builds;
  WY_TEST_CHECK_EQ(wy_app_router_restore(app, restored, 2, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_router_stack_size(app, &stack), WY_OK);
  WY_TEST_CHECK_EQ(stack, 2);
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &page, &route), WY_OK);
  WY_TEST_CHECK_EQ(route, retain_route);
  wy_app_page restored_inactive = 0;
  WY_TEST_CHECK_EQ(wy_app_router_stack_at(app, 1, &restored_inactive, &route), WY_OK);
  WY_TEST_CHECK_EQ(route, users_route);
  WY_TEST_CHECK_EQ(ReadPageParam(app, restored_inactive, 1), 5);
  wy_component inactive_root = 0;
  WY_TEST_CHECK_EQ(wy_app_page_get_root(app, restored_inactive, &inactive_root), WY_OK);
  WY_TEST_CHECK_EQ(inactive_root, static_cast<wy_component>(0));
  WY_TEST_CHECK_EQ(users.builds, users_builds);

  WY_TEST_CHECK_EQ(wy_app_router_forward(app), WY_OK);
  WY_TEST_CHECK_EQ(users.builds, users_builds + 1);
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &page, &route), WY_OK);
  WY_TEST_CHECK_EQ(route, users_route);
  WY_TEST_CHECK_EQ(ReadPageParam(app, page, 1), 5);

  // Empty restore clears the history and disposes every page record.
  WY_TEST_CHECK_EQ(wy_app_router_restore(app, nullptr, 0, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_router_stack_size(app, &stack), WY_OK);
  WY_TEST_CHECK_EQ(stack, 0);
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &page, &route), WY_ERR_NOT_FOUND);

  // Per-window restoration keeps an independent stack.
  wy_app_window_desc window_desc = MakeWindowDesc(2100, 0, 0, "restore-window");
  wy_app_window window = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &window_desc, &window), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_router_navigate(app, window, retain_route, nullptr, 0), WY_OK);
  wy_app_route_entry window_entries[2] = {};
  window_entries[0].struct_size = WY_APP_ROUTE_ENTRY_MIN_SIZE;
  window_entries[0].route = plain_route;
  window_entries[1].struct_size = WY_APP_ROUTE_ENTRY_MIN_SIZE;
  window_entries[1].route = users_route;
  window_entries[1].params = &restored_id;
  window_entries[1].param_count = 1;
  WY_TEST_CHECK_EQ(wy_app_window_router_restore(app, window, window_entries, 2, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_router_stack_size(app, window, &stack), WY_OK);
  WY_TEST_CHECK_EQ(stack, 2);
  WY_TEST_CHECK_EQ(wy_app_window_router_current(app, window, &page, &route), WY_OK);
  WY_TEST_CHECK_EQ(route, plain_route);
  wy_app_window page_window = 0;
  WY_TEST_CHECK_EQ(wy_app_page_get_window(app, page, &page_window), WY_OK);
  WY_TEST_CHECK_EQ(page_window, window);
  WY_TEST_CHECK_EQ(wy_app_router_stack_size(app, &stack), WY_OK);
  WY_TEST_CHECK_EQ(stack, 0);
  WY_TEST_CHECK_EQ(wy_app_window_router_restore(app, window, nullptr, 0, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_router_stack_size(app, window, &stack), WY_OK);
  WY_TEST_CHECK_EQ(stack, 0);

  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, window), WY_OK);
  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

struct RequestLog {
  wy_app* app = nullptr;
  std::vector<uint64_t> requests;
  std::vector<int64_t> payloads;
  std::vector<std::thread::id> threads;
  bool reply_immediately = false;
  bool nested_pump = false;
  wy_status nested_status = WY_OK;
  int calls = 0;
};

struct ReplyLog {
  wy_app* app = nullptr;
  std::vector<uint64_t> requests;
  std::vector<wy_status> statuses;
  std::vector<int64_t> payloads;
  std::vector<bool> has_payload;
  int calls = 0;
};

struct NormalMessageLog {
  int calls = 0;
};

void WY_CALL OnNormalMessage(void* user, wy_app_window sender, wy_app_window target,
                             wy_app_message message, const wy_value* payload) {
  (void)sender;
  (void)target;
  (void)message;
  (void)payload;
  if (user != nullptr) {
    ++static_cast<NormalMessageLog*>(user)->calls;
  }
}

wy_status ReplyPayloadValue(const wy_value* payload, int64_t* out) {
  if (payload == nullptr) {
    return WY_ERR_NOT_FOUND;
  }
  if (payload->kind == WY_VALUE_I64) {
    *out = payload->i64;
    return WY_OK;
  }
  return WY_ERR_INVALID_ARGUMENT;
}

void WY_CALL OnRequest(void* user, wy_app_window sender, wy_app_window target,
                       wy_app_message message, wy_app_request request, const wy_value* payload) {
  (void)sender;
  (void)target;
  (void)message;
  RequestLog* log = static_cast<RequestLog*>(user);
  if (log == nullptr) {
    return;
  }
  ++log->calls;
  log->requests.push_back(request);
  log->threads.push_back(std::this_thread::get_id());
  int64_t value = 0;
  if (ReplyPayloadValue(payload, &value) == WY_OK) {
    log->payloads.push_back(value);
  } else {
    log->payloads.push_back(-1);
  }
  if (log->nested_pump) {
    uint32_t delivered = 0;
    log->nested_status = wy_app_pump_messages(log->app, 1, &delivered);
  }
  if (log->reply_immediately) {
    WY_TEST_CHECK_EQ(wy_app_message_reply(log->app, request, WY_OK, payload), WY_OK);
  }
}

void OnReply(void* user, wy_app_request request, wy_status status, const wy_value* payload) {
  ReplyLog* log = static_cast<ReplyLog*>(user);
  if (log == nullptr) {
    return;
  }
  ++log->calls;
  log->requests.push_back(request);
  log->statuses.push_back(status);
  int64_t value = 0;
  if (ReplyPayloadValue(payload, &value) == WY_OK) {
    log->payloads.push_back(value);
    log->has_payload.push_back(true);
  } else {
    log->payloads.push_back(0);
    log->has_payload.push_back(false);
  }
}

wy_app_message_subscription SubscribeRequests(wy_app* app, wy_app_window window,
                                              wy_app_message message, RequestLog* log) {
  wy_app_message_request_subscription_desc desc = {};
  desc.struct_size = WY_APP_MESSAGE_REQUEST_SUBSCRIPTION_DESC_MIN_SIZE;
  desc.window = window;
  desc.message = message;
  desc.callback = OnRequest;
  desc.user = log;
  wy_app_message_subscription subscription = 0;
  WY_TEST_CHECK_EQ(wy_app_message_subscribe_requests(app, &desc, &subscription), WY_OK);
  WY_TEST_CHECK(subscription != 0);
  return subscription;
}

wy_app_request MakeRequest(wy_app* app, wy_app_window sender, wy_app_window target,
                           wy_app_message message, int64_t value, wy_app_message_reply_fn reply,
                           void* user) {
  const wy_value payload = MakeI64(value);
  wy_app_message_request_desc desc = {};
  desc.struct_size = WY_APP_MESSAGE_REQUEST_DESC_MIN_SIZE;
  desc.sender = sender;
  desc.target = target;
  desc.message = message;
  desc.payload = &payload;
  desc.reply = reply;
  desc.user = user;
  wy_app_request request = 0;
  WY_TEST_CHECK_EQ(wy_app_message_request(app, &desc, &request), WY_OK);
  WY_TEST_CHECK(request != 0);
  return request;
}

uint32_t ReadPendingRequests(wy_app* app) {
  wy_app_info info = {};
  info.struct_size = WY_APP_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_get_info(app, &info), WY_OK);
  return info.pending_request_count;
}

void TestMessageRequests() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_app* app = MakeApp(ctx);
  WY_TEST_CHECK(app != nullptr);
  if (app == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  wy_app_window_desc desc = MakeWindowDesc(2200, 0, 0, "request-a");
  wy_app_window first = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &first), WY_OK);
  desc = MakeWindowDesc(2201, 0, 0, "request-b");
  wy_app_window second = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &second), WY_OK);

  RequestLog handler;
  handler.app = app;
  ReplyLog replies;
  replies.app = app;
  const wy_app_message_subscription subscription = SubscribeRequests(app, second, 800, &handler);
  WY_TEST_CHECK(subscription != 0);

  // Normal subscriptions never observe requests.
  NormalMessageLog normal_log;
  wy_app_message_subscription_desc normal_desc = {};
  normal_desc.struct_size = WY_APP_MESSAGE_SUBSCRIPTION_DESC_MIN_SIZE;
  normal_desc.window = second;
  normal_desc.message = WY_APP_MESSAGE_ANY;
  normal_desc.callback = OnNormalMessage;
  normal_desc.user = &normal_log;
  wy_app_message_subscription normal_subscription = 0;
  WY_TEST_CHECK_EQ(wy_app_message_subscribe(app, &normal_desc, &normal_subscription), WY_OK);
  uint32_t delivered = 0;
  WY_TEST_CHECK_EQ(wy_app_message_send(app, first, second, 801, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 1, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1);
  WY_TEST_CHECK_EQ(handler.calls, 0);
  WY_TEST_CHECK_EQ(normal_log.calls, 1);

  handler.reply_immediately = true;
  const wy_app_request one = MakeRequest(app, first, second, 800, 11, OnReply, &replies);
  WY_TEST_CHECK_EQ(ReadPendingRequests(app), 1u);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 1, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1);
  WY_TEST_CHECK_EQ(handler.calls, 1);
  WY_TEST_CHECK_EQ(handler.requests.back(), one);
  WY_TEST_CHECK_EQ(handler.payloads.back(), 11);
  WY_TEST_CHECK_EQ(handler.threads.back(), std::this_thread::get_id());
  WY_TEST_CHECK_EQ(normal_log.calls, 1);
  WY_TEST_CHECK_EQ(replies.calls, 0);
  WY_TEST_CHECK_EQ(ReadPendingRequests(app), 0u);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 1, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1);
  WY_TEST_CHECK_EQ(replies.calls, 1);
  WY_TEST_CHECK_EQ(replies.requests.back(), one);
  WY_TEST_CHECK_EQ(replies.statuses.back(), WY_OK);
  WY_TEST_CHECK_EQ(replies.payloads.back(), 11);
  WY_TEST_CHECK_EQ(wy_app_message_reply(app, one, WY_OK, nullptr), WY_ERR_INVALID_HANDLE);

  // Asynchronous replies use correlation IDs and preserve reply order.
  handler.reply_immediately = false;
  ReplyLog async_replies;
  async_replies.app = app;
  const wy_app_request two = MakeRequest(app, first, second, 800, 20, OnReply, &async_replies);
  const wy_app_request three = MakeRequest(app, first, second, 800, 30, OnReply, &async_replies);
  WY_TEST_CHECK(two != three);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 2, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 2);
  WY_TEST_CHECK_EQ(handler.calls, 3);
  WY_TEST_CHECK_EQ(handler.requests[1], two);
  WY_TEST_CHECK_EQ(handler.requests[2], three);
  const wy_value twenty_one = MakeI64(21);
  const wy_value thirty_one = MakeI64(31);
  WY_TEST_CHECK_EQ(wy_app_message_reply(app, three, WY_OK, &thirty_one), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_message_reply(app, three, WY_OK, &thirty_one), WY_ERR_INVALID_STATE);
  WY_TEST_CHECK_EQ(wy_app_message_reply(app, two, WY_OK, &twenty_one), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 2, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 2);
  WY_TEST_CHECK_EQ(async_replies.calls, 2);
  // Replies are delivered in enqueue order (three was enqueued first).
  WY_TEST_CHECK_EQ(async_replies.requests[0], three);
  WY_TEST_CHECK_EQ(async_replies.payloads[0], 31);
  WY_TEST_CHECK_EQ(async_replies.requests[1], two);
  WY_TEST_CHECK_EQ(async_replies.payloads[1], 21);

  // No handler produces an explicit NOT_FOUND completion.
  ReplyLog missing_replies;
  missing_replies.app = app;
  MakeRequest(app, first, second, 899, 1, OnReply, &missing_replies);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 1, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 1, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1);
  WY_TEST_CHECK_EQ(missing_replies.calls, 1);
  WY_TEST_CHECK_EQ(missing_replies.statuses.back(), WY_ERR_NOT_FOUND);

  // Explicit cancellation drops the request without a reply callback.
  ReplyLog canceled_replies;
  canceled_replies.app = app;
  const wy_app_request canceled =
      MakeRequest(app, first, second, 800, 40, OnReply, &canceled_replies);
  WY_TEST_CHECK_EQ(wy_app_message_cancel_request(app, canceled), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_message_cancel_request(app, canceled), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 2, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(canceled_replies.calls, 0);
  WY_TEST_CHECK_EQ(handler.calls, 3);

  // Target close completes a pending request with WY_ERR_CANCELED.
  ReplyLog target_closed;
  target_closed.app = app;
  MakeRequest(app, first, second, 800, 50, OnReply, &target_closed);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 1, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(handler.calls, 4);
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, second), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 1, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1);
  WY_TEST_CHECK_EQ(target_closed.calls, 1);
  WY_TEST_CHECK_EQ(target_closed.statuses.back(), WY_ERR_CANCELED);

  // Requester close cancels a request without a reply callback. A later reply
  // is rejected as an unknown request.
  RequestLog second_handler;
  second_handler.app = app;
  SubscribeRequests(app, first, 810, &second_handler);
  ReplyLog requester_closed;
  requester_closed.app = app;
  wy_app_message_request_desc unregistered_sender = {};
  unregistered_sender.struct_size = WY_APP_MESSAGE_REQUEST_DESC_MIN_SIZE;
  unregistered_sender.sender = second;
  unregistered_sender.target = first;
  unregistered_sender.message = 810;
  unregistered_sender.reply = OnReply;
  unregistered_sender.user = &requester_closed;
  wy_app_request invalid_request = 0;
  WY_TEST_CHECK_EQ(wy_app_message_request(app, &unregistered_sender, &invalid_request),
                   WY_ERR_INVALID_HANDLE);
  const wy_app_request requester_request2 =
      MakeRequest(app, first, first, 810, 61, OnReply, &requester_closed);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 1, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(second_handler.calls, 1);
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, first), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 2, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(requester_closed.calls, 0);
  WY_TEST_CHECK_EQ(wy_app_message_reply(app, requester_request2, WY_OK, nullptr),
                   WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(ReadPendingRequests(app), 0u);

  // Reentrant pumping and owner-thread confinement are rejected.
  wy_app_window_desc third_desc = MakeWindowDesc(2202, 0, 0, "request-c");
  wy_app_window third = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &third_desc, &third), WY_OK);
  RequestLog nested;
  nested.app = app;
  nested.nested_pump = true;
  SubscribeRequests(app, third, 820, &nested);
  ReplyLog nested_replies;
  nested_replies.app = app;
  MakeRequest(app, third, third, 820, 70, OnReply, &nested_replies);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 1, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(nested.nested_status, WY_ERR_REENTRANT);
  wy_status wrong_thread = WY_OK;
  std::thread worker([&]() {
    wy_app_message_request_desc request_desc = {};
    request_desc.struct_size = WY_APP_MESSAGE_REQUEST_DESC_MIN_SIZE;
    request_desc.sender = third;
    request_desc.target = third;
    request_desc.message = 821;
    request_desc.reply = OnReply;
    wy_app_request request = 0;
    wrong_thread = wy_app_message_request(app, &request_desc, &request);
  });
  worker.join();
  WY_TEST_CHECK_EQ(wrong_thread, WY_ERR_WRONG_THREAD);
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, third), WY_OK);
  wy_app_destroy(app);
  wy_context_destroy(ctx);

  // App destruction clears pending requests without invoking reply callbacks.
  ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx != nullptr) {
    app = MakeApp(ctx);
    WY_TEST_CHECK(app != nullptr);
    if (app != nullptr) {
      RequestLog app_handler;
      app_handler.app = app;
      SubscribeRequests(app, 0, 830, &app_handler);
      ReplyLog app_replies;
      app_replies.app = app;
      MakeRequest(app, 0, 0, 830, 80, OnReply, &app_replies);
      wy_app_destroy(app);
      WY_TEST_CHECK_EQ(app_replies.calls, 0);
      WY_TEST_CHECK_EQ(app_handler.calls, 0);
    }
    wy_context_destroy(ctx);
  }
}

struct TaskProbe {
  wy_app* app = nullptr;
  wy_app_window window = 0;
  int ran = 0;
  wy_status unregister_status = WY_OK;
};

void WY_CALL CountTask(void* user) {
  TaskProbe* probe = static_cast<TaskProbe*>(user);
  if (probe != nullptr) {
    ++probe->ran;
  }
}

void WY_CALL UnregisterWindowTask(void* user) {
  TaskProbe* probe = static_cast<TaskProbe*>(user);
  if (probe != nullptr) {
    ++probe->ran;
    probe->unregister_status = wy_app_window_unregister(probe->app, probe->window);
  }
}

wy_store_slice MakeWindowSlice(wy_store* store, uint64_t id, wy_app_window owner, uint64_t key) {
  wy_store_field_desc field = MakeField(key, WY_VALUE_I64, "value");
  wy_store_slice_desc desc = {};
  desc.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  desc.id = id;
  desc.scope = WY_STORE_SCOPE_WINDOW;
  desc.owner = owner;
  desc.name = wy_str{12, WY_STR_STATIC, "window.slice"};
  desc.fields = &field;
  desc.field_count = 1;
  wy_store_slice slice = 0;
  WY_TEST_CHECK_EQ(wy_store_slice_create(store, &desc, &slice), WY_OK);
  WY_TEST_CHECK_EQ(slice, id);
  return slice;
}

struct SliceSum {
  wy_store* store = nullptr;
  wy_store_slice slice = 0;
  uint64_t key = 0;
  int evaluations = 0;
};

wy_status WY_CALL ComputeSliceSum(void* user, wy_value* out) {
  SliceSum* sum = static_cast<SliceSum*>(user);
  if (sum == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++sum->evaluations;
  wy_value value = wy_value_zero();
  const wy_status status = wy_store_get(sum->store, sum->slice, sum->key, &value);
  if (status != WY_OK) {
    return status;
  }
  *out = MakeI64(value.i64 + 1);
  return WY_OK;
}

void TestWindowOwnedTeardown() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_app* app = MakeApp(ctx);
  WY_TEST_CHECK(app != nullptr);
  if (app == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  wy_store* store = wy_app_store(app);
  WY_TEST_CHECK(store != nullptr);

  wy_app_window_desc desc = MakeWindowDesc(2300, 0, 0, "owned-a");
  wy_app_window first = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &first), WY_OK);
  desc = MakeWindowDesc(2301, 0, 0, "owned-b");
  wy_app_window second = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &second), WY_OK);

  // Window-scoped slice creation validates its owner.
  wy_store_field_desc field = MakeField(1, WY_VALUE_I64, "value");
  wy_store_slice_desc bad_slice = {};
  bad_slice.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  bad_slice.id = 3000;
  bad_slice.scope = WY_STORE_SCOPE_WINDOW;
  bad_slice.owner = 0;
  bad_slice.fields = &field;
  bad_slice.field_count = 1;
  wy_store_slice rejected = 0;
  WY_TEST_CHECK_EQ(wy_store_slice_create(store, &bad_slice, &rejected), WY_ERR_INVALID_HANDLE);
  bad_slice.owner = 999999;
  WY_TEST_CHECK_EQ(wy_store_slice_create(store, &bad_slice, &rejected), WY_ERR_INVALID_HANDLE);

  const wy_store_slice first_slice = MakeWindowSlice(store, 3001, first, 1);
  const wy_store_slice second_slice = MakeWindowSlice(store, 3002, second, 1);
  wy_store_slice_desc app_slice_desc = {};
  app_slice_desc.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  app_slice_desc.id = 3003;
  app_slice_desc.scope = WY_STORE_SCOPE_APP;
  app_slice_desc.owner = first;
  app_slice_desc.name = wy_str{9, WY_STR_STATIC, "app.slice"};
  app_slice_desc.fields = &field;
  app_slice_desc.field_count = 1;
  wy_store_slice app_slice = 0;
  WY_TEST_CHECK_EQ(wy_store_slice_create(store, &app_slice_desc, &app_slice), WY_OK);
  const wy_value first_value = MakeI64(10);
  const wy_value second_value = MakeI64(20);
  const wy_value app_value = MakeI64(30);
  WY_TEST_CHECK_EQ(wy_store_set(store, first_slice, 1, &first_value), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_set(store, second_slice, 1, &second_value), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_set(store, app_slice, 1, &app_value), WY_OK);

  SliceSum sum;
  sum.store = store;
  sum.slice = first_slice;
  sum.key = 1;
  wy_selector_dep dep = {};
  dep.struct_size = WY_SELECTOR_DEP_MIN_SIZE;
  dep.slice = first_slice;
  dep.key = 1;
  wy_selector_desc selector_desc = {};
  selector_desc.struct_size = WY_SELECTOR_DESC_MIN_SIZE;
  selector_desc.id = 3100;
  selector_desc.name = wy_str{9, WY_STR_STATIC, "slice.sum"};
  selector_desc.dependencies = &dep;
  selector_desc.dependency_count = 1;
  selector_desc.compute = ComputeSliceSum;
  selector_desc.user = &sum;
  wy_selector selector = 0;
  WY_TEST_CHECK_EQ(wy_selector_create(store, &selector_desc, &selector), WY_OK);
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_selector_get(store, selector, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.i64, 11);

  wy_app_info info = {};
  info.struct_size = WY_APP_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_get_info(app, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.slice_count, 3u);

  // Window-owned tasks are canceled on unregister. Running window tasks block
  // unregister, so a task cannot tear down its own window.
  TaskProbe first_task;
  first_task.app = app;
  first_task.window = first;
  TaskProbe second_task;
  second_task.app = app;
  second_task.window = second;
  wy_app_task first_handle = 0;
  wy_app_task second_handle = 0;
  wy_app_task app_handle = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task_for_window(app, first, CountTask, &first_task, &first_handle),
                   WY_OK);
  WY_TEST_CHECK_EQ(
      wy_app_post_task_for_window(app, second, CountTask, &second_task, &second_handle), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_post_task(app, CountTask, &first_task, &app_handle), WY_OK);
  uint32_t ran = 0;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 3);
  WY_TEST_CHECK_EQ(first_task.ran, 2);
  WY_TEST_CHECK_EQ(second_task.ran, 1);

  // An active store transaction blocks window teardown so rollback cannot lose
  // its slice.
  wy_store_transaction transaction = 0;
  WY_TEST_CHECK_EQ(wy_store_transaction_begin(store, &transaction), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, first), WY_ERR_BUSY);
  WY_TEST_CHECK_EQ(wy_store_transaction_rollback(store, transaction), WY_OK);

  // A denied page guard also leaves tasks/slices untouched.
  PageProbe page_probe;
  wy_app_page_ops ops = {};
  FillPageOps(&ops, &page_probe);
  const wy_app_route route = RegisterRoute(app, 2400, "/owned", "owned", &ops,
                                           WY_APP_PAGE_CACHE_NONE, WY_APP_ROUTE_PAGE, nullptr, 0);
  WY_TEST_CHECK_EQ(wy_app_window_router_navigate(app, first, route, nullptr, 0), WY_OK);
  page_probe.can_leave = WY_ERR_DENIED;
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, first), WY_ERR_DENIED);
  {
    wy_value probe_value = wy_value_zero();
    const wy_status probe_status = wy_store_get(store, first_slice, 1, &probe_value);
    WY_TEST_CHECK_EQ(probe_status, WY_OK);
  }
  page_probe.can_leave = WY_OK;

  TaskProbe self_task;
  self_task.app = app;
  self_task.window = second;
  wy_app_task self_handle = 0;
  WY_TEST_CHECK_EQ(
      wy_app_post_task_for_window(app, second, UnregisterWindowTask, &self_task, &self_handle),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 1, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 1);
  WY_TEST_CHECK_EQ(self_task.ran, 1);
  WY_TEST_CHECK_EQ(self_task.unregister_status, WY_ERR_BUSY);

  // Post a queued window task and prove unregister cancels it.
  wy_app_task canceled = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task_for_window(app, first, CountTask, &first_task, &canceled),
                   WY_OK);

  // Unregistering `first` disposes its page, cancels its queued task, and
  // destroys its window-scoped slice (in that order).
  const wy_status first_unregister = wy_app_window_unregister(app, first);
  WY_TEST_CHECK_EQ(first_unregister, WY_OK);
  WY_TEST_CHECK_EQ(first_task.ran, 2);
  WY_TEST_CHECK_EQ(wy_app_cancel_task(app, canceled), WY_ERR_INVALID_HANDLE);
  {
    wy_value after_value = wy_value_zero();
    const wy_status after_status = wy_store_get(store, first_slice, 1, &after_value);
    WY_TEST_CHECK_EQ(after_status, WY_ERR_INVALID_HANDLE);
  }
  value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_selector_get(store, selector, &value), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_store_slice_destroy(store, first_slice), WY_ERR_INVALID_HANDLE);
  wy_app_task late = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task_for_window(app, first, CountTask, &first_task, &late),
                   WY_ERR_INVALID_HANDLE);
  TaskProbe app_after;
  app_after.app = app;
  wy_app_task app_after_handle = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task(app, CountTask, &app_after, &app_after_handle), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 1, &ran), WY_OK);
  WY_TEST_CHECK_EQ(app_after.ran, 1);

  // Other windows and app-scoped state survive.
  wy_value surviving_value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(store, second_slice, 1, &surviving_value), WY_OK);
  WY_TEST_CHECK_EQ(surviving_value.i64, 20);
  wy_value app_surviving = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(store, app_slice, 1, &app_surviving), WY_OK);
  WY_TEST_CHECK_EQ(app_surviving.i64, 30);
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, second), WY_OK);
  wy_value gone_value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(store, second_slice, 1, &gone_value), WY_ERR_INVALID_HANDLE);
  app_surviving = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(store, app_slice, 1, &app_surviving), WY_OK);
  WY_TEST_CHECK_EQ(app_surviving.i64, 30);

  // Thread-safe window task posting while the window is live.
  wy_app_window_desc third_desc = MakeWindowDesc(2302, 0, 0, "owned-c");
  wy_app_window third = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &third_desc, &third), WY_OK);
  TaskProbe thread_task;
  thread_task.app = app;
  thread_task.window = third;
  wy_status worker_status = WY_OK;
  std::thread poster([&]() {
    wy_app_task handle = 0;
    worker_status = wy_app_post_task_for_window(app, third, CountTask, &thread_task, &handle);
  });
  poster.join();
  WY_TEST_CHECK_EQ(worker_status, WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 1, &ran), WY_OK);
  WY_TEST_CHECK_EQ(thread_task.ran, 1);
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, third), WY_OK);

  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

struct ControlledCheckboxProbe {
  wy_store* store = nullptr;
  wy_store_slice slice = 0;
  uint64_t key = 1;
  int checked_events = 0;
};

int32_t WY_CALL OnControlledChecked(void* user, const wy_component_event* event) {
  auto* probe = static_cast<ControlledCheckboxProbe*>(user);
  if (probe == nullptr || event == nullptr || event->event_id != WY_EVENT_CHECKED_CHANGED) {
    return WY_EVENT_CONTINUE;
  }
  ++probe->checked_events;
  wy_value value = wy_value_bool(event->payload.u64 != 0 ? 1 : 0);
  (void)wy_store_set(probe->store, probe->slice, probe->key, &value);
  return WY_EVENT_CONTINUE;
}

void TestControlledCheckboxBinding() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_app* app = MakeApp(ctx);
  WY_TEST_CHECK(app != nullptr);
  if (app == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  wy_store* store = wy_app_store(app);
  wy_store_field_desc field = MakeField(1, WY_VALUE_BOOL, "checked");
  wy_store_slice_desc slice_desc = {};
  slice_desc.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  slice_desc.id = 9101;
  slice_desc.scope = WY_STORE_SCOPE_APP;
  slice_desc.name = wy_str{19, WY_STR_STATIC, "controlled.checkbox"};
  slice_desc.fields = &field;
  slice_desc.field_count = 1;
  wy_store_slice slice = 0;
  WY_TEST_CHECK_EQ(wy_store_slice_create(store, &slice_desc, &slice), WY_OK);
  const wy_value initial = wy_value_bool(0);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &initial), WY_OK);

  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_CHECKBOX;
  desc.parent = wy_context_root(ctx);
  wy_component checkbox = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &checkbox), WY_OK);
  ControlledCheckboxProbe probe;
  probe.store = store;
  probe.slice = slice;
  probe.key = 1;
  wy_subscription subscription = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, checkbox, WY_EVENT_CHECKED_CHANGED,
                                                OnControlledChecked, &probe, &subscription),
                   WY_OK);
  wy_store_binding_desc binding_desc = {};
  binding_desc.struct_size = WY_STORE_BINDING_DESC_MIN_SIZE;
  binding_desc.source_kind = WY_BINDING_SOURCE_SLICE;
  binding_desc.slice = slice;
  binding_desc.key = 1;
  binding_desc.component = checkbox;
  binding_desc.property = WY_PROP_CHECKED;
  wy_binding binding = 0;
  WY_TEST_CHECK_EQ(wy_store_bind(store, &binding_desc, &binding), WY_OK);

  wy_value checked = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, checkbox, WY_PROP_CHECKED, &checked), WY_OK);
  WY_TEST_CHECK(checked.u64 == 0);

  // Store binding -> component property.
  const wy_value on = wy_value_bool(1);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &on), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, checkbox, WY_PROP_CHECKED, &checked), WY_OK);
  WY_TEST_CHECK(checked.u64 != 0);
  const int events_after_store = probe.checked_events;
  WY_TEST_CHECK(events_after_store >= 1);

  // Component interaction event -> application store update (controlled loop).
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, checkbox, WY_ACTION_TOGGLE, nullptr, 0, nullptr),
                   WY_OK);
  wy_value stored = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(store, slice, 1, &stored), WY_OK);
  WY_TEST_CHECK(stored.kind == WY_VALUE_BOOL && stored.u64 == 0);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, checkbox, WY_PROP_CHECKED, &checked), WY_OK);
  WY_TEST_CHECK(checked.u64 == 0);
  WY_TEST_CHECK_EQ(probe.checked_events, events_after_store + 1);

  WY_TEST_CHECK_EQ(wy_store_unbind(store, binding), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, subscription), WY_OK);
  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

}  // namespace

int main() {
  TestAbiSurface();
  TestComponentContext();
  TestKeyedChildren();
  TestPageCacheDeepLinkAndRestore();
  TestMessageRequests();
  TestControlledCheckboxBinding();
  TestWindowOwnedTeardown();
  return wenyi_test::Failures() == 0 ? 0 : 1;
}
