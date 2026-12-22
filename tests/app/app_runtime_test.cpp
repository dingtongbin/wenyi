// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "test_harness.h"

#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_components.h"

#include <cstdint>
#include <string>
#include <thread>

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

wy_value MakeString(const char* text) {
  return wy_value_str(text, static_cast<uint32_t>(std::char_traits<char>::length(text)));
}

wy_store_slice MakeCountSlice(wy_store* store, uint64_t id, uint64_t count_key, uint64_t text_key,
                              bool text_read_only = false) {
  wy_store_field_desc fields[2] = {};
  fields[0].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  fields[0].key = count_key;
  fields[0].value_kind = WY_VALUE_I64;
  fields[0].name = wy_str{5, WY_STR_STATIC, "count"};
  fields[1].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  fields[1].key = text_key;
  fields[1].value_kind = WY_VALUE_UNKNOWN;
  fields[1].flags = text_read_only ? WY_STORE_FIELD_READ_ONLY : 0;
  fields[1].name = wy_str{4, WY_STR_STATIC, "text"};

  wy_store_slice_desc desc = {};
  desc.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  desc.id = id;
  desc.scope = WY_STORE_SCOPE_APP;
  desc.name = wy_str{10, WY_STR_STATIC, "test.store"};
  desc.fields = fields;
  desc.field_count = 2;
  wy_store_slice out = 0;
  WY_TEST_CHECK_EQ(wy_store_slice_create(store, &desc, &out), WY_OK);
  WY_TEST_CHECK_EQ(out, id);
  return out;
}

int64_t ReadI64(wy_store* store, wy_store_slice slice, uint64_t key) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(store, slice, key, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.kind, WY_VALUE_I64);
  return value.i64;
}

std::string ReadString(wy_store* store, wy_store_slice slice, uint64_t key) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(store, slice, key, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.kind, WY_VALUE_STR);
  std::string result;
  if (value.str.data != nullptr && value.str.len != 0) {
    result.assign(value.str.data, value.str.len);
  }
  WY_TEST_CHECK_EQ(wy_value_release(&value), WY_OK);
  return result;
}

struct ChangeLog {
  int count = 0;
  uint64_t last_key = 0;
  std::string last_old;
  std::string last_new;
};

void WY_CALL OnStoreChange(void* user, wy_store_slice slice, uint64_t key,
                           const wy_value* old_value, const wy_value* new_value) {
  (void)slice;
  ChangeLog* log = static_cast<ChangeLog*>(user);
  if (log == nullptr) {
    return;
  }
  ++log->count;
  log->last_key = key;
  log->last_old.clear();
  log->last_new.clear();
  if (old_value != nullptr && old_value->kind == WY_VALUE_STR && old_value->str.data != nullptr) {
    log->last_old.assign(old_value->str.data, old_value->str.len);
  }
  if (new_value != nullptr && new_value->kind == WY_VALUE_STR && new_value->str.data != nullptr) {
    log->last_new.assign(new_value->str.data, new_value->str.len);
  }
}

struct SumSelector {
  wy_store* store = nullptr;
  wy_store_slice slice = 0;
  uint64_t first = 0;
  uint64_t second = 0;
  int evaluations = 0;
};

wy_status WY_CALL SumValues(void* user, wy_value* out) {
  SumSelector* selector = static_cast<SumSelector*>(user);
  if (selector == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++selector->evaluations;
  wy_value first = wy_value_zero();
  wy_value second = wy_value_zero();
  wy_status status = wy_store_get(selector->store, selector->slice, selector->first, &first);
  if (status != WY_OK) {
    return status;
  }
  status = wy_store_get(selector->store, selector->slice, selector->second, &second);
  if (status != WY_OK) {
    return status;
  }
  *out = MakeI64(first.i64 + second.i64);
  return WY_OK;
}

void WY_CALL OnSelectorChange(void* user, wy_selector selector, const wy_value* value) {
  (void)selector;
  ChangeLog* log = static_cast<ChangeLog*>(user);
  if (log == nullptr || value == nullptr) {
    return;
  }
  ++log->count;
  log->last_key = static_cast<uint64_t>(value->i64);
}

struct ReentrantLog {
  wy_store* store = nullptr;
  wy_store_slice slice = 0;
  uint64_t key = 0;
  wy_status mutation_status = WY_OK;
};

void WY_CALL TryReentrantMutation(void* user, wy_store_slice slice, uint64_t key,
                                  const wy_value* old_value, const wy_value* new_value) {
  (void)slice;
  (void)key;
  (void)old_value;
  (void)new_value;
  ReentrantLog* log = static_cast<ReentrantLog*>(user);
  if (log == nullptr) {
    return;
  }
  const wy_value value = MakeI64(99);
  log->mutation_status = wy_store_set(log->store, log->slice, log->key, &value);
}

void TestAbiAndAppLifecycle() {
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_STORE), 1);
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_TASKS), 1);
  WY_TEST_CHECK_EQ(wy_app_supports(UINT64_C(1) << 63), 0);

  wy_app_config config = {};
  config.struct_size = 0;
  WY_TEST_CHECK_EQ(wy_app_create(&config, nullptr), WY_ERR_INVALID_ARGUMENT);
  wy_app_config_init(&config);
  WY_TEST_CHECK_EQ(config.struct_size, WY_APP_CONFIG_MIN_SIZE);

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
  WY_TEST_CHECK_EQ(wy_app_context(app), ctx);
  wy_store* store = wy_app_store(app);
  WY_TEST_CHECK(store != nullptr);

  wy_app_info info = {};
  info.struct_size = WY_APP_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_get_info(app, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.abi_major, WY_VERSION_MAJOR);
  WY_TEST_CHECK_EQ(info.abi_minor, WY_VERSION_MINOR);
  WY_TEST_CHECK_EQ(info.abi_revision, WY_VERSION_PATCH);
  WY_TEST_CHECK((info.feature_bits & WY_APP_FEATURE_STORE) != 0);
  WY_TEST_CHECK((info.feature_bits & WY_APP_FEATURE_BINDINGS) != 0);

  wy_app_clear_error(app);
  wy_error error = {};
  error.struct_size = WY_ERROR_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_get_error(app, &error), WY_OK);
  WY_TEST_CHECK_EQ(error.status, WY_OK);

  wy_store_slice slice = MakeCountSlice(store, 10, 1, 2);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, nullptr), WY_ERR_INVALID_ARGUMENT);
  wy_app_get_error(app, &error);
  WY_TEST_CHECK_EQ(error.status, WY_ERR_INVALID_ARGUMENT);

  wy_store_unbind(store, 12345);
  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

void TestStoreTransactionsAndSubscriptions() {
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
  const wy_store_slice slice = MakeCountSlice(store, 20, 1, 2);

  const wy_value initial = MakeI64(3);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &initial), WY_OK);
  WY_TEST_CHECK_EQ(ReadI64(store, slice, 1), 3);

  ChangeLog log;
  wy_store_subscription subscription = 0;
  WY_TEST_CHECK_EQ(wy_store_subscribe(store, slice, 1, OnStoreChange, &log, &subscription), WY_OK);
  WY_TEST_CHECK(subscription != 0);
  ChangeLog text_log;
  wy_store_subscription text_subscription = 0;
  WY_TEST_CHECK_EQ(
      wy_store_subscribe(store, slice, 2, OnStoreChange, &text_log, &text_subscription), WY_OK);

  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &initial), WY_OK);
  WY_TEST_CHECK_EQ(log.count, 0);

  const wy_value five = MakeI64(5);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &five), WY_OK);
  WY_TEST_CHECK_EQ(log.count, 1);
  WY_TEST_CHECK_EQ(ReadI64(store, slice, 1), 5);

  wy_store_transaction tx = 0;
  WY_TEST_CHECK_EQ(wy_store_transaction_begin(store, &tx), WY_OK);
  WY_TEST_CHECK(tx != 0);
  const wy_value seven = MakeI64(7);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &seven), WY_OK);
  WY_TEST_CHECK_EQ(ReadI64(store, slice, 1), 7);
  WY_TEST_CHECK_EQ(log.count, 1);
  WY_TEST_CHECK_EQ(wy_store_transaction_rollback(store, tx), WY_OK);
  WY_TEST_CHECK_EQ(ReadI64(store, slice, 1), 5);
  WY_TEST_CHECK_EQ(log.count, 1);

  WY_TEST_CHECK_EQ(wy_store_transaction_begin(store, &tx), WY_OK);
  const wy_value nine = MakeI64(9);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &nine), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_transaction_commit(store, tx), WY_OK);
  WY_TEST_CHECK_EQ(ReadI64(store, slice, 1), 9);
  WY_TEST_CHECK_EQ(log.count, 2);

  WY_TEST_CHECK_EQ(wy_store_transaction_begin(store, &tx), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_remove(store, slice, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &nine), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_transaction_commit(store, tx), WY_OK);
  WY_TEST_CHECK_EQ(ReadI64(store, slice, 1), 9);
  WY_TEST_CHECK_EQ(log.count, 2);

  const wy_value text = MakeString("hello");
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 2, &text), WY_OK);
  WY_TEST_CHECK_EQ(ReadString(store, slice, 2), "hello");
  WY_TEST_CHECK_EQ(text_log.count, 1);
  WY_TEST_CHECK_EQ(text_log.last_new, "hello");

  const wy_value text_again = MakeString("world");
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 2, &text_again), WY_OK);
  WY_TEST_CHECK_EQ(ReadString(store, slice, 2), "world");
  WY_TEST_CHECK_EQ(text_log.count, 2);
  WY_TEST_CHECK_EQ(log.count, 2);

  // Larger transactions switch from the linear accumulation scan to the
  // indexed path; repeated writes to a key still coalesce inside one commit and
  // rollback restores the pre-transaction values.
  wy_store_slice_desc wide_desc = {};
  wide_desc.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  wide_desc.id = 21;
  wide_desc.name = wy_str{10, WY_STR_STATIC, "wide.store"};
  wy_store_slice wide = 0;
  WY_TEST_CHECK_EQ(wy_store_slice_create(store, &wide_desc, &wide), WY_OK);
  ChangeLog wide_log;
  wy_store_subscription wide_subscription = 0;
  WY_TEST_CHECK_EQ(wy_store_subscribe(store, wide, WY_STORE_KEY_ANY, OnStoreChange, &wide_log,
                                      &wide_subscription),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_store_transaction_begin(store, &tx), WY_OK);
  for (uint64_t key = 1; key <= 20; ++key) {
    const wy_value value = MakeI64(static_cast<int64_t>(key));
    WY_TEST_CHECK_EQ(wy_store_set(store, wide, key, &value), WY_OK);
  }
  for (uint64_t key = 1; key <= 20; ++key) {
    const wy_value value = MakeI64(static_cast<int64_t>(key * 10));
    WY_TEST_CHECK_EQ(wy_store_set(store, wide, key, &value), WY_OK);
  }
  WY_TEST_CHECK_EQ(wide_log.count, 0);
  WY_TEST_CHECK_EQ(wy_store_transaction_commit(store, tx), WY_OK);
  WY_TEST_CHECK_EQ(wide_log.count, 20);
  WY_TEST_CHECK_EQ(ReadI64(store, wide, 20), 200);
  WY_TEST_CHECK_EQ(wy_store_transaction_begin(store, &tx), WY_OK);
  for (uint64_t key = 1; key <= 20; ++key) {
    const wy_value value = MakeI64(static_cast<int64_t>(key * 100));
    WY_TEST_CHECK_EQ(wy_store_set(store, wide, key, &value), WY_OK);
  }
  WY_TEST_CHECK_EQ(wy_store_transaction_rollback(store, tx), WY_OK);
  WY_TEST_CHECK_EQ(wide_log.count, 20);
  WY_TEST_CHECK_EQ(ReadI64(store, wide, 20), 200);
  WY_TEST_CHECK_EQ(wy_store_unsubscribe(store, wide_subscription), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_slice_destroy(store, wide), WY_OK);

  const wy_value wrong_kind = MakeString("not a number");
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &wrong_kind), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 99, &five), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_store_remove(store, slice, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_contains(store, slice, 1, nullptr), WY_ERR_INVALID_ARGUMENT);
  uint8_t contains = 1;
  WY_TEST_CHECK_EQ(wy_store_contains(store, slice, 1, &contains), WY_OK);
  WY_TEST_CHECK_EQ(contains, 0);

  WY_TEST_CHECK_EQ(wy_store_unsubscribe(store, subscription), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_unsubscribe(store, subscription), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_unsubscribe(store, text_subscription), WY_OK);

  WY_TEST_CHECK_EQ(wy_store_slice_destroy(store, slice), WY_OK);
  wy_value missing = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(store, slice, 1, &missing), WY_ERR_INVALID_HANDLE);

  wy_store_slice_desc recreate = {};
  recreate.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  recreate.id = 20;
  wy_store_slice rejected = 0;
  WY_TEST_CHECK_EQ(wy_store_slice_create(store, &recreate, &rejected), WY_ERR_ALREADY_EXISTS);

  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

void TestSelectors() {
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
  const wy_store_slice slice = MakeCountSlice(store, 30, 1, 2);
  const wy_value two = MakeI64(2);
  const wy_value three = MakeI64(3);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &two), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 2, &three), WY_OK);

  SumSelector sum;
  sum.store = store;
  sum.slice = slice;
  sum.first = 1;
  sum.second = 2;

  wy_selector_dep deps[2] = {};
  deps[0].struct_size = WY_SELECTOR_DEP_MIN_SIZE;
  deps[0].slice = slice;
  deps[0].key = 1;
  deps[1].struct_size = WY_SELECTOR_DEP_MIN_SIZE;
  deps[1].slice = slice;
  deps[1].key = 2;

  wy_selector_desc desc = {};
  desc.struct_size = WY_SELECTOR_DESC_MIN_SIZE;
  desc.id = 50;
  desc.name = wy_str{3, WY_STR_STATIC, "sum"};
  desc.dependencies = deps;
  desc.dependency_count = 2;
  desc.compute = SumValues;
  desc.user = &sum;
  wy_selector selector = 0;
  WY_TEST_CHECK_EQ(wy_selector_create(store, &desc, &selector), WY_OK);
  WY_TEST_CHECK_EQ(selector, 50);

  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_selector_get(store, selector, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.kind, WY_VALUE_I64);
  WY_TEST_CHECK_EQ(value.i64, 5);
  WY_TEST_CHECK_EQ(sum.evaluations, 1);

  ChangeLog log;
  wy_selector_subscription sub = 0;
  WY_TEST_CHECK_EQ(wy_selector_subscribe(store, selector, OnSelectorChange, &log, &sub), WY_OK);
  const wy_value four = MakeI64(4);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &four), WY_OK);
  WY_TEST_CHECK_EQ(log.count, 1);
  WY_TEST_CHECK_EQ(static_cast<int64_t>(log.last_key), 7);
  WY_TEST_CHECK_EQ(sum.evaluations, 2);

  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &four), WY_OK);
  WY_TEST_CHECK_EQ(log.count, 1);
  WY_TEST_CHECK_EQ(sum.evaluations, 2);

  WY_TEST_CHECK_EQ(wy_selector_unsubscribe(store, sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_selector_destroy(store, selector), WY_OK);
  wy_value after_destroy = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_selector_get(store, selector, &after_destroy), WY_ERR_INVALID_HANDLE);

  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

void TestBindings() {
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
  const wy_store_slice slice = MakeCountSlice(store, 40, 1, 2);

  wy_component_desc component_desc = wy_component_desc_zero();
  component_desc.type_id = WY_TYPE_BUTTON;
  component_desc.parent = wy_context_root(ctx);
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 160.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 36.0f;
  component_desc.style = &style;
  wy_component button = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &component_desc, &button), WY_OK);

  const wy_value initial = MakeString("Initial");
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 2, &initial), WY_OK);
  wy_store_binding_desc binding_desc = {};
  binding_desc.struct_size = WY_STORE_BINDING_DESC_MIN_SIZE;
  binding_desc.source_kind = WY_BINDING_SOURCE_SLICE;
  binding_desc.slice = slice;
  binding_desc.key = 2;
  binding_desc.component = button;
  binding_desc.property = WY_PROP_LABEL;
  wy_binding binding = 0;
  WY_TEST_CHECK_EQ(wy_store_bind(store, &binding_desc, &binding), WY_OK);
  WY_TEST_CHECK(binding != 0);

  {
    wy_value label = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, button, WY_PROP_LABEL, &label), WY_OK);
    WY_TEST_CHECK_EQ(label.kind, WY_VALUE_STR);
    WY_TEST_CHECK_EQ(std::string(label.str.data, label.str.len), "Initial");
  }

  const wy_value next = MakeString("Next");
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 2, &next), WY_OK);
  {
    wy_value label = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, button, WY_PROP_LABEL, &label), WY_OK);
    WY_TEST_CHECK_EQ(std::string(label.str.data, label.str.len), "Next");
  }

  WY_TEST_CHECK_EQ(wy_store_unbind(store, binding), WY_OK);
  const wy_value after = MakeString("After");
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 2, &after), WY_OK);
  {
    wy_value label = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, button, WY_PROP_LABEL, &label), WY_OK);
    WY_TEST_CHECK_EQ(std::string(label.str.data, label.str.len), "Next");
  }

  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

struct TaskLog {
  wy_app* app = nullptr;
  wy_app_task self = 0;
  int ran = 0;
  wy_status cancel_status = WY_OK;
  wy_status pump_status = WY_OK;
};
void WY_CALL CountTask(void* user) {
  TaskLog* log = static_cast<TaskLog*>(user);
  if (log != nullptr) {
    ++log->ran;
  }
}

void WY_CALL CancelSelfTask(void* user) {
  TaskLog* log = static_cast<TaskLog*>(user);
  if (log != nullptr) {
    ++log->ran;
    log->cancel_status = wy_app_cancel_task(log->app, log->self);
    uint32_t ran = 0;
    log->pump_status = wy_app_pump_tasks(log->app, 1, &ran);
  }
}

void TestTasks() {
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

  TaskLog log;
  log.app = app;
  wy_app_task task = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task(app, CountTask, &log, &task), WY_OK);
  WY_TEST_CHECK(task != 0);
  uint32_t ran = 0;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 1);
  WY_TEST_CHECK_EQ(log.ran, 1);

  wy_app_task canceled = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task(app, CountTask, &log, &canceled), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_cancel_task(app, canceled), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_cancel_task(app, canceled), WY_OK);
  ran = 0;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 0);
  WY_TEST_CHECK_EQ(log.ran, 1);

  std::thread poster([&]() {
    wy_app_task posted = 0;
    const wy_status status = wy_app_post_task(app, CountTask, &log, &posted);
    WY_TEST_CHECK_EQ(status, WY_OK);
  });
  poster.join();
  ran = 0;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 1);
  WY_TEST_CHECK_EQ(log.ran, 2);

  TaskLog self_log;
  self_log.app = app;
  wy_app_task self = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task(app, CancelSelfTask, &self_log, &self), WY_OK);
  self_log.self = self;
  ran = 0;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 1, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 1);
  WY_TEST_CHECK_EQ(self_log.cancel_status, WY_ERR_BUSY);
  WY_TEST_CHECK_EQ(self_log.pump_status, WY_ERR_REENTRANT);

  wy_status wrong_thread = WY_OK;
  std::thread pump_thread([&]() {
    uint32_t local_ran = 0;
    wrong_thread = wy_app_pump_tasks(app, 1, &local_ran);
  });
  pump_thread.join();
  WY_TEST_CHECK_EQ(wrong_thread, WY_ERR_WRONG_THREAD);

  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

struct BuildRecord {
  wy_app* app = nullptr;
  int builds = 0;
  wy_status fail_status = WY_OK;
  wy_component last_parent = 0;
};

wy_status WY_CALL BuildButton(void* user, const wy_app_component_build_context* context,
                              wy_component* out_root) {
  BuildRecord* record = static_cast<BuildRecord*>(user);
  if (record == nullptr || context == nullptr || out_root == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++record->builds;
  record->last_parent = context->parent;
  if (record->fail_status != WY_OK) {
    return record->fail_status;
  }
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = context->parent;
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 120.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 32.0f;
  desc.style = &style;
  wy_component root = 0;
  const wy_status status = wy_component_create(wy_app_context(context->app), &desc, &root);
  if (status != WY_OK) {
    return status;
  }
  *out_root = root;
  return WY_OK;
}

struct EventLog {
  int runs = 0;
  int cleanups = 0;
  wy_status run_status = WY_OK;
};

wy_status WY_CALL TrackEffect(void* user, wy_app_component_instance instance, uint32_t phase,
                              wy_app_effect effect) {
  (void)instance;
  (void)effect;
  EventLog* log = static_cast<EventLog*>(user);
  if (log == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (phase == WY_APP_EFFECT_CLEANUP) {
    ++log->cleanups;
    return WY_OK;
  }
  ++log->runs;
  return log->run_status;
}

struct ComponentErrorLog {
  int calls = 0;
  wy_status status = WY_OK;
  std::string message;
};

void WY_CALL OnComponentError(void* user, wy_app_component_instance instance, wy_status status,
                              wy_str message) {
  (void)instance;
  ComponentErrorLog* log = static_cast<ComponentErrorLog*>(user);
  if (log == nullptr) {
    return;
  }
  ++log->calls;
  log->status = status;
  log->message.assign(message.data == nullptr ? "" : message.data, message.len);
}

void TestComponents() {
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
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_COMPONENTS), 1);

  wy_store_field_desc props[2] = {};
  props[0].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  props[0].key = 1;
  props[0].value_kind = WY_VALUE_I64;
  props[0].flags = WY_STORE_FIELD_REQUIRED | WY_STORE_FIELD_READ_ONLY;
  props[0].name = wy_str{5, WY_STR_STATIC, "count"};
  props[1].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  props[1].key = 2;
  props[1].value_kind = WY_VALUE_STR;
  props[1].name = wy_str{5, WY_STR_STATIC, "label"};

  wy_store_field_desc state[1] = {};
  state[0].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  state[0].key = 10;
  state[0].value_kind = WY_VALUE_I64;
  state[0].name = wy_str{5, WY_STR_STATIC, "count"};

  wy_app_slot_def slots[1] = {};
  slots[0].struct_size = WY_APP_SLOT_DEF_MIN_SIZE;
  slots[0].key = 100;
  slots[0].name = wy_str{4, WY_STR_STATIC, "body"};

  BuildRecord build;
  build.app = app;
  wy_app_component_def_desc def = {};
  def.struct_size = WY_APP_COMPONENT_DEF_DESC_MIN_SIZE;
  def.id = 900;
  def.name = wy_str{11, WY_STR_STATIC, "test.button"};
  def.props = props;
  def.prop_count = 2;
  def.state = state;
  def.state_count = 1;
  def.slots = slots;
  def.slot_count = 1;
  def.build = BuildButton;
  def.user = &build;
  def.update_policy = WY_APP_COMPONENT_UPDATE_BIND_ONLY;
  wy_app_component_def definition = 0;
  WY_TEST_CHECK_EQ(wy_app_component_def_register(app, &def, &definition), WY_OK);
  WY_TEST_CHECK_EQ(definition, 900);
  wy_app_component_def duplicate = 0;
  WY_TEST_CHECK_EQ(wy_app_component_def_register(app, &def, &duplicate), WY_ERR_ALREADY_EXISTS);

  const wy_app_value initial_props[2] = {
      {1, MakeI64(3)},
      {2, MakeString("alpha")},
  };
  wy_app_component_instance instance = 0;
  wy_app_component_instance_desc inst = {};
  inst.struct_size = WY_APP_COMPONENT_INSTANCE_DESC_MIN_SIZE;
  inst.definition = definition;
  inst.key = 7;
  inst.props = initial_props;
  inst.prop_count = 2;
  WY_TEST_CHECK_EQ(wy_app_component_create(app, &inst, &instance), WY_OK);
  WY_TEST_CHECK(instance != 0);
  WY_TEST_CHECK_EQ(build.builds, 1);
  WY_TEST_CHECK(build.last_parent != 0);

  {
    wy_value value = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_app_component_get_prop(app, instance, 1, &value), WY_OK);
    WY_TEST_CHECK_EQ(value.kind, WY_VALUE_I64);
    WY_TEST_CHECK_EQ(value.i64, 3);
    value = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_app_component_get_prop(app, instance, 2, &value), WY_OK);
    WY_TEST_CHECK_EQ(value.kind, WY_VALUE_STR);
    WY_TEST_CHECK_EQ(std::string(value.str.data, value.str.len), "alpha");
    WY_TEST_CHECK_EQ(wy_value_release(&value), WY_OK);

    wy_app_value all[2] = {};
    uint32_t count = 0;
    WY_TEST_CHECK_EQ(wy_app_component_get_props(app, instance, all, 1, &count), WY_ERR_LIMIT);
    WY_TEST_CHECK_EQ(count, 2);
    WY_TEST_CHECK_EQ(wy_app_component_get_props(app, instance, all, 2, &count), WY_OK);
    WY_TEST_CHECK_EQ(count, 2);
    for (uint32_t index = 0; index < count; ++index) {
      if (all[index].value.kind == WY_VALUE_STR) {
        WY_TEST_CHECK_EQ(wy_value_release(&all[index].value), WY_OK);
      }
    }
  }

  WY_TEST_CHECK_EQ(wy_app_component_set_props(app, instance, nullptr, 0), WY_OK);
  const wy_app_value optional_prop = {2, MakeString("beta")};
  WY_TEST_CHECK_EQ(wy_app_component_set_props(app, instance, &optional_prop, 1), WY_OK);
  {
    wy_value value = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_app_component_get_prop(app, instance, 2, &value), WY_OK);
    WY_TEST_CHECK_EQ(std::string(value.str.data, value.str.len), "beta");
    WY_TEST_CHECK_EQ(wy_value_release(&value), WY_OK);
  }
  const wy_app_value read_only_prop = {1, MakeI64(4)};
  WY_TEST_CHECK_EQ(wy_app_component_set_props(app, instance, &read_only_prop, 1), WY_ERR_READ_ONLY);
  const wy_app_value unknown_prop = {99, MakeI64(1)};
  WY_TEST_CHECK_EQ(wy_app_component_set_props(app, instance, &unknown_prop, 1), WY_ERR_NOT_FOUND);

  wy_app_component_instance found = 0;
  WY_TEST_CHECK_EQ(wy_app_component_find(app, 0, 7, &found), WY_OK);
  WY_TEST_CHECK_EQ(found, instance);
  WY_TEST_CHECK_EQ(wy_app_component_find(app, 0, 8, &found), WY_ERR_NOT_FOUND);

  const wy_app_value child_props[1] = {{1, MakeI64(1)}};
  wy_component parent_root = 0;
  WY_TEST_CHECK_EQ(wy_app_component_get_root(app, instance, &parent_root), WY_OK);
  wy_app_component_instance_desc child_desc = {};
  child_desc.struct_size = WY_APP_COMPONENT_INSTANCE_DESC_MIN_SIZE;
  child_desc.definition = definition;
  child_desc.parent_instance = instance;
  child_desc.key = 2;
  child_desc.props = child_props;
  child_desc.prop_count = 1;
  wy_app_component_instance child = 0;
  WY_TEST_CHECK_EQ(wy_app_component_create(app, &child_desc, &child), WY_OK);
  WY_TEST_CHECK_EQ(build.last_parent, parent_root);
  WY_TEST_CHECK_EQ(wy_app_component_find(app, instance, 2, &found), WY_OK);
  WY_TEST_CHECK_EQ(found, child);
  wy_app_component_instance duplicate_child = 0;
  WY_TEST_CHECK_EQ(wy_app_component_create(app, &child_desc, &duplicate_child),
                   WY_ERR_ALREADY_EXISTS);

  {
    wy_value state_value = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_app_component_get_state(app, instance, 10, &state_value), WY_ERR_NOT_FOUND);
    const wy_value four = MakeI64(4);
    WY_TEST_CHECK_EQ(wy_app_component_set_state(app, instance, 10, &four), WY_OK);
    WY_TEST_CHECK_EQ(wy_app_component_get_state(app, instance, 10, &state_value), WY_OK);
    WY_TEST_CHECK_EQ(state_value.kind, WY_VALUE_I64);
    WY_TEST_CHECK_EQ(state_value.i64, 4);
    const wy_value wrong_kind = MakeString("bad");
    WY_TEST_CHECK_EQ(wy_app_component_set_state(app, instance, 10, &wrong_kind),
                     WY_ERR_INVALID_ARGUMENT);
  }

  EventLog effect_log;
  const uint64_t dependency = 10;
  wy_app_effect_desc effect_desc = {};
  effect_desc.struct_size = WY_APP_EFFECT_DESC_MIN_SIZE;
  effect_desc.dependencies = &dependency;
  effect_desc.dependency_count = 1;
  effect_desc.callback = TrackEffect;
  effect_desc.user = &effect_log;
  wy_app_effect effect = 0;
  WY_TEST_CHECK_EQ(wy_app_component_effect_add(app, instance, &effect_desc, &effect), WY_OK);
  WY_TEST_CHECK_EQ(effect_log.runs, 1);
  const wy_value five = MakeI64(5);
  WY_TEST_CHECK_EQ(wy_app_component_set_state(app, instance, 10, &five), WY_OK);
  WY_TEST_CHECK_EQ(effect_log.runs, 2);
  WY_TEST_CHECK_EQ(effect_log.cleanups, 1);
  WY_TEST_CHECK_EQ(wy_app_component_effect_remove(app, instance, effect), WY_OK);
  WY_TEST_CHECK_EQ(effect_log.cleanups, 2);

  wy_component slot_component = 0;
  wy_component_desc slot_desc = wy_component_desc_zero();
  slot_desc.type_id = WY_TYPE_TEXT;
  slot_desc.parent = build.last_parent;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &slot_desc, &slot_component), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_slot_attach(app, instance, 100, slot_component), WY_OK);
  wy_component attached = 0;
  WY_TEST_CHECK_EQ(wy_app_component_slot_get(app, instance, 100, &attached), WY_OK);
  WY_TEST_CHECK_EQ(attached, slot_component);
  WY_TEST_CHECK_EQ(wy_app_component_slot_detach(app, instance, 100), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, slot_component), WY_OK);

  wy_component old_root = 0;
  WY_TEST_CHECK_EQ(wy_app_component_get_root(app, instance, &old_root), WY_OK);
  const int builds_before_rebuild = build.builds;
  WY_TEST_CHECK_EQ(wy_app_component_request_rebuild(app, instance), WY_OK);
  // A keyed child instance survives the parent rebuild, so both the parent and
  // its one retained child rebuild their native roots.
  WY_TEST_CHECK_EQ(build.builds, builds_before_rebuild + 2);
  wy_component new_root = 0;
  WY_TEST_CHECK_EQ(wy_app_component_get_root(app, instance, &new_root), WY_OK);
  WY_TEST_CHECK(new_root != old_root);

  WY_TEST_CHECK_EQ(wy_app_component_def_unregister(app, definition), WY_ERR_BUSY);
  WY_TEST_CHECK_EQ(wy_app_component_destroy(app, instance), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_find(app, instance, 2, &found), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_component_get_root(app, instance, &new_root), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_component_destroy(app, instance), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_component_def_unregister(app, definition), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_def_unregister(app, definition), WY_ERR_INVALID_HANDLE);

  BuildRecord failing_build;
  failing_build.app = app;
  failing_build.fail_status = WY_ERR_INVALID_STATE;
  def.id = 901;
  def.name = wy_str{12, WY_STR_STATIC, "test.failing"};
  def.user = &failing_build;
  wy_app_component_def failing_definition = 0;
  WY_TEST_CHECK_EQ(wy_app_component_def_register(app, &def, &failing_definition), WY_OK);
  wy_app_component_instance failed = 0;
  inst.definition = failing_definition;
  inst.key = 9;
  WY_TEST_CHECK_EQ(wy_app_component_create(app, &inst, &failed), WY_ERR_INVALID_STATE);
  WY_TEST_CHECK(failed != 0);
  wy_error error = {};
  error.struct_size = WY_ERROR_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_component_get_error(app, failed, &error), WY_OK);
  WY_TEST_CHECK_EQ(error.status, WY_ERR_INVALID_STATE);
  ComponentErrorLog error_log;
  WY_TEST_CHECK_EQ(wy_app_component_set_error_handler(app, failed, OnComponentError, &error_log),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_request_rebuild(app, failed), WY_ERR_INVALID_STATE);
  WY_TEST_CHECK_EQ(error_log.calls, 1);
  WY_TEST_CHECK_EQ(wy_app_component_destroy(app, failed), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_def_unregister(app, failing_definition), WY_OK);

  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

void TestThreadConfinedAndReentrantCalls() {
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
  const wy_store_slice slice = MakeCountSlice(store, 60, 1, 2);
  const wy_value one = MakeI64(1);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &one), WY_OK);

  wy_status other_thread_status = WY_OK;
  std::thread worker([&]() {
    const wy_value value = MakeI64(2);
    other_thread_status = wy_store_set(store, slice, 1, &value);
  });
  worker.join();
  WY_TEST_CHECK_EQ(other_thread_status, WY_ERR_WRONG_THREAD);

  ReentrantLog reentrant;
  reentrant.store = store;
  reentrant.slice = slice;
  reentrant.key = 1;
  wy_store_subscription subscription = 0;
  WY_TEST_CHECK_EQ(
      wy_store_subscribe(store, slice, 1, TryReentrantMutation, &reentrant, &subscription), WY_OK);
  const wy_value two = MakeI64(2);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &two), WY_OK);
  WY_TEST_CHECK_EQ(reentrant.mutation_status, WY_ERR_REENTRANT);
  WY_TEST_CHECK_EQ(ReadI64(store, slice, 1), 2);

  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

struct PageProbe {
  int builds = 0;
  int enters = 0;
  int leaves = 0;
  int disposes = 0;
  wy_status can_leave = WY_OK;
  wy_app_page last_page = 0;
};

wy_status WY_CALL ProbePageBuild(void* user, const wy_app_page_context* context,
                                 wy_component* out_root) {
  PageProbe* probe = static_cast<PageProbe*>(user);
  if (probe == nullptr || context == nullptr || out_root == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++probe->builds;
  probe->last_page = context->page;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = context->parent;
  wy_component root = 0;
  const wy_status status = wy_component_create(wy_app_context(context->app), &desc, &root);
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

wy_status WY_CALL ProbePageDispose(void* user, const wy_app_page_context* context) {
  (void)context;
  if (user != nullptr) {
    ++static_cast<PageProbe*>(user)->disposes;
  }
  return WY_OK;
}

void TestPagesAndRouter() {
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

  PageProbe a;
  PageProbe b;
  PageProbe modal;
  wy_app_page_ops ops_a = {};
  ops_a.struct_size = WY_APP_PAGE_OPS_MIN_SIZE;
  ops_a.build = ProbePageBuild;
  ops_a.enter = ProbePageEnter;
  ops_a.leave = ProbePageLeave;
  ops_a.can_leave = ProbePageCanLeave;
  ops_a.dispose = ProbePageDispose;
  ops_a.user = &a;
  wy_app_page_ops ops_b = ops_a;
  ops_b.user = &b;
  wy_app_page_ops ops_modal = ops_a;
  ops_modal.user = &modal;

  wy_app_route_desc route_a = {};
  route_a.struct_size = WY_APP_ROUTE_DESC_MIN_SIZE;
  route_a.id = 100;
  route_a.path = wy_str{2, WY_STR_STATIC, "/a"};
  route_a.name = wy_str{6, WY_STR_STATIC, "page.a"};
  route_a.ops = &ops_a;
  wy_app_route_desc route_b = route_a;
  route_b.id = 200;
  route_b.path = wy_str{2, WY_STR_STATIC, "/b"};
  route_b.name = wy_str{6, WY_STR_STATIC, "page.b"};
  route_b.ops = &ops_b;
  wy_app_route_desc route_modal = route_a;
  route_modal.id = 300;
  route_modal.path = wy_str{2, WY_STR_STATIC, "/m"};
  route_modal.name = wy_str{8, WY_STR_STATIC, "page.mod"};
  route_modal.ops = &ops_modal;
  route_modal.presentation = WY_APP_ROUTE_MODAL;

  wy_app_route ra = 0;
  wy_app_route rb = 0;
  wy_app_route rm = 0;
  WY_TEST_CHECK_EQ(wy_app_route_register(app, &route_a, &ra), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_route_register(app, &route_b, &rb), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_route_register(app, &route_modal, &rm), WY_OK);
  WY_TEST_CHECK_EQ(ra, 100);
  WY_TEST_CHECK_EQ(rb, 200);
  WY_TEST_CHECK_EQ(rm, 300);

  uint32_t stack = 0;
  WY_TEST_CHECK_EQ(wy_app_router_stack_size(app, &stack), WY_OK);
  WY_TEST_CHECK_EQ(stack, 0);
  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, ra, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(a.builds, 1);
  WY_TEST_CHECK_EQ(a.enters, 1);
  wy_app_page current_page = 0;
  wy_app_route current_route = 0;
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &current_page, &current_route), WY_OK);
  WY_TEST_CHECK(current_page != 0);
  WY_TEST_CHECK_EQ(current_route, ra);
  wy_component root = 0;
  WY_TEST_CHECK_EQ(wy_app_page_get_root(app, current_page, &root), WY_OK);
  WY_TEST_CHECK(root != 0);
  WY_TEST_CHECK_EQ(wy_app_router_stack_size(app, &stack), WY_OK);
  WY_TEST_CHECK_EQ(stack, 1);

  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, rb, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(b.builds, 1);
  WY_TEST_CHECK_EQ(a.leaves, 1);
  WY_TEST_CHECK_EQ(wy_app_router_stack_size(app, &stack), WY_OK);
  WY_TEST_CHECK_EQ(stack, 2);
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &current_page, &current_route), WY_OK);
  WY_TEST_CHECK_EQ(current_route, rb);

  b.can_leave = WY_ERR_DENIED;
  WY_TEST_CHECK_EQ(wy_app_router_back(app), WY_ERR_DENIED);
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &current_page, &current_route), WY_OK);
  WY_TEST_CHECK_EQ(current_route, rb);
  b.can_leave = WY_OK;
  WY_TEST_CHECK_EQ(wy_app_router_back(app), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &current_page, &current_route), WY_OK);
  WY_TEST_CHECK_EQ(current_route, ra);
  WY_TEST_CHECK_EQ(wy_app_router_forward(app), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &current_page, &current_route), WY_OK);
  WY_TEST_CHECK_EQ(current_route, rb);

  WY_TEST_CHECK_EQ(wy_app_router_replace(app, ra, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &current_page, &current_route), WY_OK);
  WY_TEST_CHECK_EQ(current_route, ra);
  WY_TEST_CHECK_EQ(wy_app_router_stack_size(app, &stack), WY_OK);
  WY_TEST_CHECK(stack >= 1);

  WY_TEST_CHECK_EQ(wy_app_router_push_modal(app, rm, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(modal.builds, 1);
  WY_TEST_CHECK_EQ(modal.enters, 1);
  WY_TEST_CHECK_EQ(wy_app_router_pop_modal(app), WY_OK);
  WY_TEST_CHECK_EQ(modal.leaves, 1);
  WY_TEST_CHECK_EQ(modal.disposes, 0);
  // Page metadata is retained for navigation history; its native root may be
  // destroyed by the no-cache policy. Route removal while a page references it
  // is therefore rejected until app teardown.
  WY_TEST_CHECK_EQ(wy_app_route_unregister(app, rm), WY_ERR_BUSY);
  WY_TEST_CHECK_EQ(wy_app_route_unregister(app, rb), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_route_unregister(app, ra), WY_ERR_BUSY);

  wy_app_route_desc unused = route_a;
  unused.id = 400;
  unused.path = wy_str{8, WY_STR_STATIC, "/unused"};
  unused.name = wy_str{8, WY_STR_STATIC, "page.unused"};
  wy_app_route ru = 0;
  WY_TEST_CHECK_EQ(wy_app_route_register(app, &unused, &ru), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_route_unregister(app, ru), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_route_unregister(app, ru), WY_ERR_INVALID_HANDLE);

  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

struct OpaqueChangeLog {
  int count = 0;
  uint64_t type_id = 0;
  std::string bytes;
};

void WY_CALL OnOpaqueStoreChange(void* user, wy_store_slice slice, uint64_t key,
                                 const wy_value* old_value, const wy_value* new_value) {
  (void)slice;
  (void)key;
  (void)old_value;
  OpaqueChangeLog* log = static_cast<OpaqueChangeLog*>(user);
  if (log == nullptr) {
    return;
  }
  ++log->count;
  log->type_id = 0;
  log->bytes.clear();
  if (new_value != nullptr && new_value->kind == WY_VALUE_OPAQUE) {
    log->type_id = new_value->handle;
    if (new_value->ptr != nullptr && new_value->u64 != 0) {
      log->bytes.assign(static_cast<const char*>(new_value->ptr),
                        static_cast<size_t>(new_value->u64));
    }
  }
}

struct OpaqueSelectorResult {
  uint64_t type_id = 0;
  const char* data = nullptr;
  uint64_t size = 0;
};

wy_status WY_CALL ComputeOpaqueSelector(void* user, wy_value* out) {
  const auto* result = static_cast<const OpaqueSelectorResult*>(user);
  if (result == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = wy_value_opaque(result->type_id, result->data, result->size);
  return WY_OK;
}

std::string ReadOpaque(wy_store* store, wy_store_slice slice, uint64_t key, uint64_t* type_id) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(store, slice, key, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.kind, WY_VALUE_OPAQUE);
  WY_TEST_CHECK((value.flags & WY_VALUE_FLAG_OWNED) != 0);
  if (type_id != nullptr) {
    *type_id = value.handle;
  }
  std::string bytes;
  if (value.ptr != nullptr && value.u64 != 0) {
    bytes.assign(static_cast<const char*>(value.ptr), static_cast<size_t>(value.u64));
  }
  WY_TEST_CHECK_EQ(wy_value_release(&value), WY_OK);
  return bytes;
}

void TestOpaqueValues() {
  const uint64_t type_id = UINT64_C(0x1122334455667788);
  std::string payload("\x00\x01\x02\xfe", 4);

  // Value ownership, equality and validation.
  wy_value borrowed = wy_value_opaque(type_id, payload.data(), payload.size());
  wy_value copied = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_value_copy(&copied, &borrowed), WY_OK);
  WY_TEST_CHECK_EQ(copied.kind, WY_VALUE_OPAQUE);
  WY_TEST_CHECK((copied.flags & WY_VALUE_FLAG_OWNED) != 0);
  WY_TEST_CHECK_EQ(copied.handle, type_id);
  WY_TEST_CHECK_EQ(copied.u64, payload.size());
  WY_TEST_CHECK(wy_value_equal(&borrowed, &copied) == 1);
  payload[3] = '\x00';
  WY_TEST_CHECK(wy_value_equal(&borrowed, &copied) == 0);
  WY_TEST_CHECK_EQ(wy_value_release(&copied), WY_OK);
  WY_TEST_CHECK_EQ(copied.kind, WY_VALUE_NONE);
  WY_TEST_CHECK_EQ(wy_value_release(&copied), WY_ERR_INVALID_STATE);

  wy_value invalid = wy_value_zero();
  const wy_value zero_type = wy_value_opaque(0, payload.data(), payload.size());
  WY_TEST_CHECK_EQ(wy_value_copy(&invalid, &zero_type), WY_ERR_INVALID_ARGUMENT);
  const wy_value oversized = wy_value_opaque(type_id, payload.data(),
                                             static_cast<uint64_t>(WY_VALUE_OPAQUE_MAX_BYTES) + 1);
  WY_TEST_CHECK_EQ(wy_value_copy(&invalid, &oversized), WY_ERR_INVALID_ARGUMENT);
  const wy_value missing_data = wy_value_opaque(type_id, nullptr, 3);
  WY_TEST_CHECK_EQ(wy_value_copy(&invalid, &missing_data), WY_ERR_INVALID_ARGUMENT);
  const wy_value empty = wy_value_opaque(type_id, nullptr, 0);
  WY_TEST_CHECK_EQ(wy_value_copy(&invalid, &empty), WY_OK);
  WY_TEST_CHECK(wy_value_equal(&empty, &invalid) == 1);
  WY_TEST_CHECK_EQ(wy_value_release(&invalid), WY_OK);

  // Store schema validation, copies, equality suppression and transactions.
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
  wy_store_field_desc field = {};
  field.struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  field.key = 1;
  field.value_kind = WY_VALUE_OPAQUE;
  field.name = wy_str{6, WY_STR_STATIC, "opaque"};
  wy_store_slice_desc desc = {};
  desc.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  desc.id = 70;
  desc.scope = WY_STORE_SCOPE_APP;
  desc.name = wy_str{12, WY_STR_STATIC, "opaque.store"};
  desc.fields = &field;
  desc.field_count = 1;
  wy_store_slice slice = 0;
  WY_TEST_CHECK_EQ(wy_store_slice_create(store, &desc, &slice), WY_OK);

  std::string first("\x00\x01\x02\xfd", 4);
  const wy_value first_value = wy_value_opaque(type_id, first.data(), first.size());
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &first_value), WY_OK);
  first[0] = '\x7f';
  uint64_t read_type_id = 0;
  const std::string read_first = ReadOpaque(store, slice, 1, &read_type_id);
  WY_TEST_CHECK_EQ(read_type_id, type_id);
  WY_TEST_CHECK_EQ(read_first, std::string("\x00\x01\x02\xfd", 4));

  OpaqueChangeLog log;
  wy_store_subscription subscription = 0;
  WY_TEST_CHECK_EQ(wy_store_subscribe(store, slice, 1, OnOpaqueStoreChange, &log, &subscription),
                   WY_OK);
  std::string first_again("\x00\x01\x02\xfd", 4);
  const wy_value equal_value = wy_value_opaque(type_id, first_again.data(), first_again.size());
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &equal_value), WY_OK);
  WY_TEST_CHECK_EQ(log.count, 0);

  std::string second("\x00\x02\x03\xfc", 4);
  const wy_value second_value = wy_value_opaque(type_id + 1, second.data(), second.size());
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &second_value), WY_OK);
  WY_TEST_CHECK_EQ(log.count, 1);
  WY_TEST_CHECK_EQ(log.type_id, type_id + 1);
  WY_TEST_CHECK_EQ(log.bytes, second);

  wy_store_transaction tx = 0;
  WY_TEST_CHECK_EQ(wy_store_transaction_begin(store, &tx), WY_OK);
  std::string third("\x00\x03\x04\xfb", 4);
  const wy_value third_value = wy_value_opaque(type_id + 2, third.data(), third.size());
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &third_value), WY_OK);
  WY_TEST_CHECK_EQ(ReadOpaque(store, slice, 1, nullptr), third);
  WY_TEST_CHECK_EQ(wy_store_transaction_rollback(store, tx), WY_OK);
  WY_TEST_CHECK_EQ(ReadOpaque(store, slice, 1, nullptr), second);
  WY_TEST_CHECK_EQ(log.count, 1);

  WY_TEST_CHECK_EQ(wy_store_transaction_begin(store, &tx), WY_OK);
  std::string fourth("\x00\x04\x05\xfa", 4);
  const wy_value fourth_value = wy_value_opaque(type_id + 3, fourth.data(), fourth.size());
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &fourth_value), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_transaction_commit(store, tx), WY_OK);
  WY_TEST_CHECK_EQ(ReadOpaque(store, slice, 1, nullptr), fourth);
  WY_TEST_CHECK_EQ(log.count, 2);
  WY_TEST_CHECK_EQ(wy_store_unsubscribe(store, subscription), WY_OK);

  const wy_value invalid_zero = wy_value_opaque(0, fourth.data(), fourth.size());
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &invalid_zero), WY_ERR_INVALID_ARGUMENT);
  const wy_value invalid_size =
      wy_value_opaque(type_id, fourth.data(), static_cast<uint64_t>(WY_VALUE_OPAQUE_MAX_BYTES) + 1);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &invalid_size), WY_ERR_INVALID_ARGUMENT);
  const wy_value invalid_ptr = wy_value_opaque(type_id, nullptr, 2);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &invalid_ptr), WY_ERR_INVALID_ARGUMENT);
  const wy_value wrong_kind = wy_value_i64(1);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &wrong_kind), WY_ERR_INVALID_ARGUMENT);

  // Untyped slices still validate opaque payload structure.
  wy_store_slice_desc untyped_desc = {};
  untyped_desc.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  untyped_desc.id = 71;
  untyped_desc.scope = WY_STORE_SCOPE_APP;
  untyped_desc.name = wy_str{11, WY_STR_STATIC, "untyped.raw"};
  wy_store_slice untyped = 0;
  WY_TEST_CHECK_EQ(wy_store_slice_create(store, &untyped_desc, &untyped), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_set(store, untyped, 9, &invalid_zero), WY_ERR_INVALID_ARGUMENT);
  const wy_value valid_untyped = wy_value_opaque(type_id, fourth.data(), fourth.size());
  WY_TEST_CHECK_EQ(wy_store_set(store, untyped, 9, &valid_untyped), WY_OK);
  WY_TEST_CHECK_EQ(ReadOpaque(store, untyped, 9, nullptr), fourth);

  // Selectors can return opaque values and their owned copies release cleanly.
  OpaqueSelectorResult selector_result;
  selector_result.type_id = type_id;
  selector_result.data = fourth.data();
  selector_result.size = fourth.size();
  wy_selector_desc selector_desc = {};
  selector_desc.struct_size = WY_SELECTOR_DESC_MIN_SIZE;
  selector_desc.id = 72;
  selector_desc.name = wy_str{6, WY_STR_STATIC, "opaque"};
  selector_desc.compute = ComputeOpaqueSelector;
  selector_desc.user = &selector_result;
  wy_selector selector = 0;
  WY_TEST_CHECK_EQ(wy_selector_create(store, &selector_desc, &selector), WY_OK);
  wy_value selected = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_selector_get(store, selector, &selected), WY_OK);
  WY_TEST_CHECK_EQ(selected.kind, WY_VALUE_OPAQUE);
  WY_TEST_CHECK_EQ(selected.handle, type_id);
  WY_TEST_CHECK(wy_value_equal(&selected, &valid_untyped) == 1);
  WY_TEST_CHECK_EQ(wy_value_release(&selected), WY_OK);
  WY_TEST_CHECK_EQ(wy_selector_destroy(store, selector), WY_OK);

  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

}  // namespace

int main() {
  TestAbiAndAppLifecycle();
  TestStoreTransactionsAndSubscriptions();
  TestSelectors();
  TestBindings();
  TestTasks();
  TestComponents();
  TestPagesAndRouter();
  TestThreadConfinedAndReentrantCalls();
  TestOpaqueValues();
  return wenyi_test::Failures() == 0 ? 0 : 1;
}
