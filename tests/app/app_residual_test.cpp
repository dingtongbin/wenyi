// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// C-ABI coverage for the W3/W4 application-runtime residuals: async page
// loaders, delayed tasks/timers, page-owned scopes, page focus/scroll view
// state, component/page error boundaries, component scene-context builders and
// bounded runtime message/task history snapshots.

#include "test_harness.h"

#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

#include <cmath>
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

wy_value MakeString(const char* text) {
  return wy_value_str(text, static_cast<uint32_t>(std::char_traits<char>::length(text)));
}

wy_str MakeStr(const char* text) {
  return wy_str{static_cast<uint32_t>(std::char_traits<char>::length(text)),
                WY_STR_STATIC, text};
}

wy_app_window_desc MakeWindowDesc(uint64_t id, wy_app_window parent, uint32_t modal,
                                  const char* name) {
  wy_app_window_desc desc = {};
  desc.struct_size = WY_APP_WINDOW_DESC_MIN_SIZE;
  desc.id = id;
  desc.parent = parent;
  desc.modal = modal;
  desc.name = MakeStr(name);
  return desc;
}

wy_store_field_desc MakeField(uint64_t key, uint32_t kind, const char* name) {
  wy_store_field_desc field = {};
  field.struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  field.key = key;
  field.value_kind = kind;
  field.name = MakeStr(name);
  return field;
}

struct SimplePageProbe {
  int builds = 0;
  int enters = 0;
  int leaves = 0;
  int disposes = 0;
  wy_status build_status = WY_OK;
  wy_component root = 0;
};

wy_status WY_CALL SimplePageBuild(void* user, const wy_app_page_context* context,
                                  wy_component* out_root) {
  SimplePageProbe* probe = static_cast<SimplePageProbe*>(user);
  if (probe == nullptr || context == nullptr || out_root == nullptr ||
      context->scene_context == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++probe->builds;
  if (probe->build_status != WY_OK) {
    return probe->build_status;
  }
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = context->parent;
  wy_component root = 0;
  const wy_status status = wy_component_create(context->scene_context, &desc, &root);
  if (status != WY_OK) {
    return status;
  }
  probe->root = root;
  *out_root = root;
  return WY_OK;
}

wy_status WY_CALL SimplePageEnter(void* user, const wy_app_page_context* context) {
  (void)context;
  if (user != nullptr) {
    ++static_cast<SimplePageProbe*>(user)->enters;
  }
  return WY_OK;
}

wy_status WY_CALL SimplePageLeave(void* user, const wy_app_page_context* context) {
  (void)context;
  if (user != nullptr) {
    ++static_cast<SimplePageProbe*>(user)->leaves;
  }
  return WY_OK;
}

wy_status WY_CALL SimplePageDispose(void* user, const wy_app_page_context* context) {
  (void)context;
  if (user != nullptr) {
    ++static_cast<SimplePageProbe*>(user)->disposes;
  }
  return WY_OK;
}

void FillSimpleOps(wy_app_page_ops* ops, SimplePageProbe* probe) {
  *ops = {};
  ops->struct_size = WY_APP_PAGE_OPS_MIN_SIZE;
  ops->build = SimplePageBuild;
  ops->enter = SimplePageEnter;
  ops->leave = SimplePageLeave;
  ops->dispose = SimplePageDispose;
  ops->user = probe;
}

wy_app_route RegisterSimpleRoute(wy_app* app, uint64_t id, const char* path,
                                 wy_app_page_ops* ops, uint32_t cache_policy) {
  wy_app_route_desc desc = {};
  desc.struct_size = WY_APP_ROUTE_DESC_MIN_SIZE;
  desc.id = id;
  desc.path = MakeStr(path);
  desc.name = MakeStr(path);
  desc.ops = ops;
  desc.cache_policy = cache_policy;
  wy_app_route route = 0;
  WY_TEST_CHECK_EQ(wy_app_route_register(app, &desc, &route), WY_OK);
  return route;
}

bool GetF64(wy_context* ctx, wy_component component, uint32_t prop, double* out) {
  wy_value value = wy_value_zero();
  if (wy_component_get(ctx, component, prop, &value) != WY_OK ||
      value.kind != WY_VALUE_F64) {
    return false;
  }
  *out = value.f64;
  return true;
}

bool GetBool(wy_context* ctx, wy_component component, uint32_t prop, bool* out) {
  wy_value value = wy_value_zero();
  if (wy_component_get(ctx, component, prop, &value) != WY_OK ||
      value.kind != WY_VALUE_BOOL) {
    return false;
  }
  *out = value.u64 != 0;
  return true;
}

std::string AppSnapshot(wy_app* app, uint32_t category) {
  wy_buffer* buffer = nullptr;
  if (wy_app_snapshot_json(app, category, &buffer) != WY_OK || buffer == nullptr) {
    return std::string();
  }
  std::string document;
  uint32_t size = 0;
  const char* data = wy_buffer_data(buffer, &size);
  if (data != nullptr && size != 0) {
    document.assign(data, size);
  }
  wy_buffer_release(buffer);
  return document;
}

bool Contains(const std::string& text, const char* needle) {
  return text.find(needle) != std::string::npos;
}

/* ---------------------------------------------------------------- loaders */

struct LoaderProbe {
  wy_status start_status = WY_OK;
  int starts = 0;
  int cancels = 0;
  int completes = 0;
  wy_app_page_load last_load = 0;
  wy_app_page_load last_cancel = 0;
  wy_app_page last_page = 0;
  wy_status last_status = WY_OK;
  int64_t last_value = 0;
  bool has_value = false;
};

wy_status WY_CALL OnLoaderStart(void* user, const wy_app_page_context* context,
                                wy_app_page_load load) {
  LoaderProbe* probe = static_cast<LoaderProbe*>(user);
  if (probe == nullptr || context == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++probe->starts;
  probe->last_load = load;
  probe->last_page = context->page;
  return probe->start_status;
}

void WY_CALL OnLoaderCancel(void* user, const wy_app_page_context* context,
                            wy_app_page_load load) {
  (void)context;
  LoaderProbe* probe = static_cast<LoaderProbe*>(user);
  if (probe != nullptr) {
    ++probe->cancels;
    probe->last_cancel = load;
  }
}

void WY_CALL OnLoaderResult(void* user, const wy_app_page_context* context,
                            wy_app_page_load load, wy_status status,
                            const wy_value* value) {
  (void)context;
  (void)load;
  LoaderProbe* probe = static_cast<LoaderProbe*>(user);
  if (probe == nullptr) {
    return;
  }
  ++probe->completes;
  probe->last_status = status;
  probe->has_value = value != nullptr && value->kind == WY_VALUE_I64;
  if (probe->has_value) {
    probe->last_value = value->i64;
  }
}

void TestAsyncPageLoaders() {
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_PAGE_LOADERS), 1);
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
  SimplePageProbe probe_a;
  SimplePageProbe probe_b;
  wy_app_page_ops ops_a = {};
  wy_app_page_ops ops_b = {};
  FillSimpleOps(&ops_a, &probe_a);
  FillSimpleOps(&ops_b, &probe_b);
  const wy_app_route route_a =
      RegisterSimpleRoute(app, 1001, "/load-a", &ops_a, WY_APP_PAGE_CACHE_NONE);
  const wy_app_route route_b =
      RegisterSimpleRoute(app, 1002, "/load-b", &ops_b, WY_APP_PAGE_CACHE_NONE);

  LoaderProbe loader;
  wy_app_page_loader_desc loader_desc = {};
  loader_desc.struct_size = WY_APP_PAGE_LOADER_DESC_MIN_SIZE;
  loader_desc.start = OnLoaderStart;
  loader_desc.cancel = OnLoaderCancel;
  loader_desc.complete = OnLoaderResult;
  loader_desc.user = &loader;
  WY_TEST_CHECK_EQ(wy_app_route_set_loader(app, route_a, &loader_desc), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_route_set_loader(app, 999999, &loader_desc),
                   WY_ERR_INVALID_HANDLE);

  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, route_a, nullptr, 0), WY_OK);
  wy_app_page page_a = 0;
  wy_app_route current_route = 0;
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &page_a, &current_route), WY_OK);
  WY_TEST_CHECK_EQ(current_route, route_a);
  WY_TEST_CHECK_EQ(loader.starts, 1);
  const wy_app_page_load first_load = loader.last_load;
  WY_TEST_CHECK(first_load != 0);
  WY_TEST_CHECK_EQ(loader.last_page, page_a);

  wy_app_page_load_info info = {};
  info.struct_size = WY_APP_PAGE_LOAD_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_load_state(app, page_a, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, WY_APP_PAGE_LOAD_LOADING);
  WY_TEST_CHECK_EQ(info.load, first_load);
  WY_TEST_CHECK_EQ(info.attempts, 1u);
  WY_TEST_CHECK_EQ(info.status, WY_OK);

  // Completion is owner-thread confined; the deterministic hook is explicit.
  wy_status worker_status = WY_OK;
  std::thread worker([&]() {
    worker_status = wy_app_page_load_complete(app, first_load, WY_OK, nullptr);
  });
  worker.join();
  WY_TEST_CHECK_EQ(worker_status, WY_ERR_WRONG_THREAD);
  info = {};
  info.struct_size = WY_APP_PAGE_LOAD_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_load_state(app, page_a, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, WY_APP_PAGE_LOAD_LOADING);

  const wy_value seven = MakeI64(7);
  WY_TEST_CHECK_EQ(wy_app_page_load_complete(app, first_load, WY_OK, &seven), WY_OK);
  WY_TEST_CHECK_EQ(loader.completes, 1);
  WY_TEST_CHECK_EQ(loader.last_status, WY_OK);
  WY_TEST_CHECK(loader.has_value && loader.last_value == 7);
  info = {};
  info.struct_size = WY_APP_PAGE_LOAD_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_load_state(app, page_a, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, WY_APP_PAGE_LOAD_READY);
  WY_TEST_CHECK_EQ(info.load, 0u);
  WY_TEST_CHECK_EQ(info.attempts, 1u);
  WY_TEST_CHECK_EQ(info.status, WY_OK);
  WY_TEST_CHECK_EQ(info.value.kind, WY_VALUE_I64);
  WY_TEST_CHECK_EQ(info.value.i64, 7);
  WY_TEST_CHECK_EQ(wy_app_page_load_complete(app, first_load, WY_OK, &seven),
                   WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(loader.completes, 1);

  // Loader registration is immutable while a live page references the route.
  WY_TEST_CHECK_EQ(wy_app_route_set_loader(app, route_a, &loader_desc),
                   WY_ERR_BUSY);

  // Error completion and retry generations. A stale token never affects the
  // new generation.
  wy_app_page_load second_load = 0;
  WY_TEST_CHECK_EQ(wy_app_page_load_retry(app, page_a, &second_load), WY_OK);
  WY_TEST_CHECK(second_load != 0 && second_load != first_load);
  WY_TEST_CHECK_EQ(loader.starts, 2);
  WY_TEST_CHECK_EQ(wy_app_page_load_complete(app, second_load, WY_ERR_IO, nullptr),
                   WY_OK);
  info = {};
  info.struct_size = WY_APP_PAGE_LOAD_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_load_state(app, page_a, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, WY_APP_PAGE_LOAD_ERROR);
  WY_TEST_CHECK_EQ(info.status, WY_ERR_IO);
  WY_TEST_CHECK_EQ(info.attempts, 2u);
  WY_TEST_CHECK_EQ(info.value.kind, WY_VALUE_NONE);
  WY_TEST_CHECK_EQ(loader.last_status, WY_ERR_IO);
  WY_TEST_CHECK(!loader.has_value);

  wy_app_page_load third_load = 0;
  WY_TEST_CHECK_EQ(wy_app_page_load_retry(app, page_a, &third_load), WY_OK);
  WY_TEST_CHECK_EQ(loader.starts, 3);
  WY_TEST_CHECK_EQ(wy_app_page_load_complete(app, third_load, WY_OK, &seven), WY_OK);
  info = {};
  info.struct_size = WY_APP_PAGE_LOAD_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_load_state(app, page_a, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, WY_APP_PAGE_LOAD_READY);
  WY_TEST_CHECK_EQ(info.attempts, 3u);

  // Immediate start failure records the error and invokes the result callback.
  loader.start_status = WY_ERR_DENIED;
  wy_app_page_load failed_load = 99;
  WY_TEST_CHECK_EQ(wy_app_page_load_retry(app, page_a, &failed_load),
                   WY_ERR_DENIED);
  WY_TEST_CHECK_EQ(failed_load, 0u);
  WY_TEST_CHECK_EQ(loader.starts, 4);
  WY_TEST_CHECK_EQ(loader.last_status, WY_ERR_DENIED);
  WY_TEST_CHECK(!loader.has_value);
  info = {};
  info.struct_size = WY_APP_PAGE_LOAD_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_load_state(app, page_a, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, WY_APP_PAGE_LOAD_ERROR);
  WY_TEST_CHECK_EQ(info.status, WY_ERR_DENIED);
  WY_TEST_CHECK_EQ(info.attempts, 4u);
  loader.start_status = WY_OK;

  wy_app_page_load pending = 0;
  WY_TEST_CHECK_EQ(wy_app_page_load_retry(app, page_a, &pending), WY_OK);
  WY_TEST_CHECK_EQ(loader.starts, 5);
  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, route_b, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(loader.cancels, 1);
  WY_TEST_CHECK_EQ(loader.last_cancel, pending);
  info = {};
  info.struct_size = WY_APP_PAGE_LOAD_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_load_state(app, page_a, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, WY_APP_PAGE_LOAD_CANCELED);
  WY_TEST_CHECK_EQ(info.load, 0u);
  WY_TEST_CHECK_EQ(wy_app_page_load_complete(app, pending, WY_OK, &seven),
                   WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(loader.completes, 4);

  // Back to the retained page record starts a fresh attempt; stale completions
  // from the old generation remain ignored.
  WY_TEST_CHECK_EQ(wy_app_router_back(app), WY_OK);
  WY_TEST_CHECK_EQ(loader.starts, 6);
  const wy_app_page_load back_load = loader.last_load;
  WY_TEST_CHECK(back_load != pending);
  WY_TEST_CHECK_EQ(wy_app_page_load_complete(app, pending, WY_OK, &seven),
                   WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_page_load_complete(app, back_load, WY_OK, &seven), WY_OK);
  info = {};
  info.struct_size = WY_APP_PAGE_LOAD_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_load_state(app, page_a, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, WY_APP_PAGE_LOAD_READY);
  WY_TEST_CHECK_EQ(info.attempts, 6u);

  // Replace cancels the active load and disposes the old page.
  wy_app_page_load replace_load = 0;
  WY_TEST_CHECK_EQ(wy_app_page_load_retry(app, page_a, &replace_load), WY_OK);
  WY_TEST_CHECK_EQ(loader.starts, 7);
  WY_TEST_CHECK_EQ(wy_app_router_replace(app, route_b, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(loader.cancels, 2);
  WY_TEST_CHECK_EQ(loader.last_cancel, replace_load);
  WY_TEST_CHECK_EQ(wy_app_page_load_complete(app, replace_load, WY_OK, &seven),
                   WY_ERR_INVALID_HANDLE);
  info = {};
  info.struct_size = WY_APP_PAGE_LOAD_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_load_state(app, page_a, &info),
                   WY_ERR_INVALID_HANDLE);

  // Window close/unregister and app destroy cancel active page loads.
  wy_app_window_desc window_desc = MakeWindowDesc(1900, 0, 0, "loader-window");
  wy_app_window window = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &window_desc, &window), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_router_navigate(app, window, route_a, nullptr, 0),
                   WY_OK);
  wy_app_page window_page = 0;
  WY_TEST_CHECK_EQ(wy_app_window_router_current(app, window, &window_page, nullptr),
                   WY_OK);
  const wy_app_page_load window_load = loader.last_load;
  WY_TEST_CHECK_EQ(loader.starts, 8);
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, window), WY_OK);
  WY_TEST_CHECK_EQ(loader.cancels, 3);
  WY_TEST_CHECK_EQ(loader.last_cancel, window_load);
  WY_TEST_CHECK_EQ(wy_app_page_load_complete(app, window_load, WY_OK, &seven),
                   WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_page_get_load_state(app, window_page, &info),
                   WY_ERR_INVALID_HANDLE);

  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, route_a, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(loader.starts, 9);
  const int cancels_before_destroy = loader.cancels;
  wy_app_destroy(app);
  WY_TEST_CHECK_EQ(loader.cancels, cancels_before_destroy + 1);
  wy_context_destroy(ctx);
}

/* ----------------------------------------------------------------- timers */

struct FakeClock {
  uint64_t now_ns = 1000;
};

uint64_t WY_CALL ReadFakeClock(void* user) {
  FakeClock* clock = static_cast<FakeClock*>(user);
  return clock == nullptr ? 0 : clock->now_ns;
}

struct TaskCounter {
  wy_app* app = nullptr;
  wy_app_window window = 0;
  wy_app_route route = 0;
  wy_status navigate_status = WY_OK;
  int runs = 0;
  std::thread::id thread;
};

void WY_CALL CountTaskOnOwner(void* user) {
  TaskCounter* counter = static_cast<TaskCounter*>(user);
  if (counter != nullptr) {
    ++counter->runs;
    counter->thread = std::this_thread::get_id();
  }
}

void WY_CALL NavigateDuringTask(void* user) {
  TaskCounter* counter = static_cast<TaskCounter*>(user);
  if (counter == nullptr) {
    return;
  }
  ++counter->runs;
  counter->navigate_status =
      wy_app_router_navigate(counter->app, counter->route, nullptr, 0);
}

void WY_CALL UnregisterWindowDuringTask(void* user) {
  TaskCounter* counter = static_cast<TaskCounter*>(user);
  if (counter == nullptr) {
    return;
  }
  ++counter->runs;
  counter->navigate_status = wy_app_window_unregister(counter->app, counter->window);
}

wy_store_slice CreatePageSlice(wy_store* store, uint64_t id, wy_app_page owner) {
  const wy_store_field_desc field = MakeField(1, WY_VALUE_I64, "value");
  wy_store_slice_desc desc = {};
  desc.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  desc.id = id;
  desc.scope = WY_STORE_SCOPE_PAGE;
  desc.owner = owner;
  desc.name = MakeStr("page.slice");
  desc.fields = &field;
  desc.field_count = 1;
  wy_store_slice slice = 0;
  WY_TEST_CHECK_EQ(wy_store_slice_create(store, &desc, &slice), WY_OK);
  WY_TEST_CHECK_EQ(slice, id);
  return slice;
}

void TestTimersAndPageScopes() {
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_TIMERS), 1);
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_PAGE_SCOPES), 1);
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
  FakeClock clock;
  WY_TEST_CHECK_EQ(wy_app_set_clock(app, ReadFakeClock, &clock), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_now_ns(app), 1000u);
  wy_status worker_clock = WY_OK;
  wy_status worker_post = WY_OK;
  std::thread worker([&]() {
    worker_clock = wy_app_set_clock(app, nullptr, nullptr);
    wy_app_task thread_task = 0;
    worker_post = wy_app_post_task_after(app, 0, 10, CountTaskOnOwner, nullptr,
                                         &thread_task);
  });
  worker.join();
  WY_TEST_CHECK_EQ(worker_clock, WY_ERR_WRONG_THREAD);
  WY_TEST_CHECK_EQ(worker_post, WY_ERR_WRONG_THREAD);

  TaskCounter first;
  first.app = app;
  wy_app_task first_task = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task_after(app, 0, 100, CountTaskOnOwner, &first,
                                          &first_task),
                   WY_OK);
  WY_TEST_CHECK(first_task != 0);
  uint32_t ran = 99;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 8, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 0u);
  clock.now_ns = 1099;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 8, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 0u);
  clock.now_ns = 1100;
  WY_TEST_CHECK_EQ(wy_app_now_ns(app), 1100u);
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 8, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 1u);
  WY_TEST_CHECK_EQ(first.runs, 1);
  WY_TEST_CHECK(first.thread == std::this_thread::get_id());

  // The runtime clock is monotonic even if an injected clock moves backwards.
  clock.now_ns = 900;
  WY_TEST_CHECK_EQ(wy_app_now_ns(app), 1100u);
  clock.now_ns = 1200;

  // Cancellation removes a delayed task without running it.
  TaskCounter canceled;
  wy_app_task canceled_task = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task_after(app, 0, 50, CountTaskOnOwner, &canceled,
                                          &canceled_task),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_cancel_task(app, canceled_task), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_cancel_task(app, canceled_task), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 0u);
  WY_TEST_CHECK_EQ(canceled.runs, 0);
  WY_TEST_CHECK_EQ(wy_app_cancel_task(app, canceled_task), WY_ERR_INVALID_HANDLE);

  // Ready timer ordering skips future deadlines and preserves post order among
  // ready tasks.
  wy_app_window_desc window_desc = MakeWindowDesc(2000, 0, 0, "timer-window");
  wy_app_window window = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &window_desc, &window), WY_OK);
  TaskCounter a;
  TaskCounter b;
  TaskCounter w;
  clock.now_ns = 2000;
  wy_app_task task_a = 0;
  wy_app_task task_b = 0;
  wy_app_task task_w = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task_after(app, 0, 100, CountTaskOnOwner, &a, &task_a),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_post_task_after(app, 0, 10, CountTaskOnOwner, &b, &task_b),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_post_task_after(app, window, 50, CountTaskOnOwner, &w,
                                          &task_w),
                   WY_OK);
  clock.now_ns = 2010;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 1, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 1u);
  WY_TEST_CHECK_EQ(b.runs, 1);
  WY_TEST_CHECK_EQ(a.runs, 0);
  WY_TEST_CHECK_EQ(w.runs, 0);
  clock.now_ns = 2050;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 1, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 1u);
  WY_TEST_CHECK_EQ(w.runs, 1);
  WY_TEST_CHECK_EQ(a.runs, 0);
  clock.now_ns = 2100;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 1, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 1u);
  WY_TEST_CHECK_EQ(a.runs, 1);

  // Deadline addition saturates instead of wrapping.
  wy_app_task overflow_task = 0;
  TaskCounter overflow;
  WY_TEST_CHECK_EQ(wy_app_post_task_after(app, 0, UINT64_MAX,
                                          CountTaskOnOwner, &overflow,
                                          &overflow_task),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_cancel_task(app, overflow_task), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_set_clock(app, nullptr, nullptr), WY_OK);
  WY_TEST_CHECK(wy_app_now_ns(app) > 2100u);
  WY_TEST_CHECK_EQ(wy_app_set_clock(app, ReadFakeClock, &clock), WY_OK);
  clock.now_ns = 5000;
  WY_TEST_CHECK_EQ(wy_app_now_ns(app), 5000u);

  // Window teardown cancels queued delayed tasks and blocks while one runs.
  TaskCounter window_canceled;
  wy_app_task window_canceled_task = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task_after(app, window, 100, CountTaskOnOwner,
                                          &window_canceled, &window_canceled_task),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, window), WY_OK);
  clock.now_ns = 5200;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 0u);
  WY_TEST_CHECK_EQ(window_canceled.runs, 0);

  window_desc = MakeWindowDesc(2001, 0, 0, "timer-window-self");
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &window_desc, &window), WY_OK);
  TaskCounter self_unregister;
  self_unregister.app = app;
  self_unregister.window = window;
  wy_app_task self_window_task = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task_after(app, window, 0,
                                          UnregisterWindowDuringTask,
                                          &self_unregister, &self_window_task),
                   WY_OK);
  clock.now_ns = 6000;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 1, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 1u);
  WY_TEST_CHECK_EQ(self_unregister.navigate_status, WY_ERR_BUSY);
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, window), WY_OK);

  // Page scopes: slice ownership validation, queued cancellation on leave,
  // running-task busy semantics and slice teardown on dispose/replace.
  SimplePageProbe page_probe;
  SimplePageProbe other_probe;
  wy_app_page_ops page_ops = {};
  wy_app_page_ops other_ops = {};
  FillSimpleOps(&page_ops, &page_probe);
  FillSimpleOps(&other_ops, &other_probe);
  const wy_app_route page_route =
      RegisterSimpleRoute(app, 2101, "/scoped", &page_ops, WY_APP_PAGE_CACHE_NONE);
  const wy_app_route other_route =
      RegisterSimpleRoute(app, 2102, "/other", &other_ops, WY_APP_PAGE_CACHE_NONE);
  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, page_route, nullptr, 0), WY_OK);
  wy_app_page page = 0;
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &page, nullptr), WY_OK);
  wy_store* store = wy_app_store(app);
  WY_TEST_CHECK(store != nullptr);
  wy_store_slice_desc bad_slice = {};
  const wy_store_field_desc slice_field = MakeField(1, WY_VALUE_I64, "value");
  bad_slice.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  bad_slice.id = 2202;
  bad_slice.scope = WY_STORE_SCOPE_PAGE;
  bad_slice.owner = 0;
  bad_slice.fields = &slice_field;
  bad_slice.field_count = 1;
  wy_store_slice rejected = 0;
  WY_TEST_CHECK_EQ(wy_store_slice_create(store, &bad_slice, &rejected),
                   WY_ERR_INVALID_HANDLE);
  bad_slice.owner = 999999;
  WY_TEST_CHECK_EQ(wy_store_slice_create(store, &bad_slice, &rejected),
                   WY_ERR_INVALID_HANDLE);
  const wy_store_slice page_slice = CreatePageSlice(store, 2201, page);
  const wy_value slice_value = MakeI64(41);
  WY_TEST_CHECK_EQ(wy_store_set(store, page_slice, 1, &slice_value), WY_OK);

  TaskCounter page_immediate;
  TaskCounter page_delayed;
  wy_app_task immediate_task = 0;
  wy_app_task delayed_task = 0;
  clock.now_ns = 7000;
  WY_TEST_CHECK_EQ(wy_app_post_task_for_page(app, page, 0, CountTaskOnOwner,
                                            &page_immediate, &immediate_task),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_post_task_for_page(app, page, 100, CountTaskOnOwner,
                                            &page_delayed, &delayed_task),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 1u);
  WY_TEST_CHECK_EQ(page_immediate.runs, 1);
  WY_TEST_CHECK_EQ(page_delayed.runs, 0);

  // Page slice survives while the page record is cached in the stack.
  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, other_route, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(page_delayed.runs, 0);
  wy_value stored = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(store, page_slice, 1, &stored), WY_OK);
  WY_TEST_CHECK_EQ(stored.i64, 41);
  clock.now_ns = 7200;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 0u);
  WY_TEST_CHECK_EQ(page_delayed.runs, 0);

  // A running page task blocks leaving/disposal; the page stays active.
  WY_TEST_CHECK_EQ(wy_app_router_back(app), WY_OK);
  TaskCounter running_page_task;
  running_page_task.app = app;
  running_page_task.route = other_route;
  wy_app_task running_handle = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task_for_page(app, page, 0, NavigateDuringTask,
                                            &running_page_task, &running_handle),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 1, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 1u);
  WY_TEST_CHECK_EQ(running_page_task.runs, 1);
  WY_TEST_CHECK_EQ(running_page_task.navigate_status, WY_ERR_BUSY);
  wy_app_route current_route = 0;
  WY_TEST_CHECK_EQ(wy_app_router_current(app, nullptr, &current_route), WY_OK);
  WY_TEST_CHECK_EQ(current_route, page_route);

  // Replace disposes the page, destroys its page-scoped slice and cancels
  // queued page tasks.
  TaskCounter replace_canceled;
  wy_app_task replace_task = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task_for_page(app, page, 1000, CountTaskOnOwner,
                                            &replace_canceled, &replace_task),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_router_replace(app, other_route, nullptr, 0), WY_OK);
  stored = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(store, page_slice, 1, &stored),
                   WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_cancel_task(app, replace_task), WY_ERR_INVALID_HANDLE);
  clock.now_ns = 9000;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 0u);
  WY_TEST_CHECK_EQ(replace_canceled.runs, 0);

  // Window unregister disposes window pages, destroying page slices and
  // canceling queued page tasks.
  wy_app_window_desc scoped_window_desc = MakeWindowDesc(2199, 0, 0, "scoped-window");
  wy_app_window scoped_window = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &scoped_window_desc, &scoped_window),
                   WY_OK);
  WY_TEST_CHECK_EQ(
      wy_app_window_router_navigate(app, scoped_window, page_route, nullptr, 0),
      WY_OK);
  wy_app_page scoped_page = 0;
  WY_TEST_CHECK_EQ(
      wy_app_window_router_current(app, scoped_window, &scoped_page, nullptr),
      WY_OK);
  const wy_store_slice scoped_slice = CreatePageSlice(store, 2203, scoped_page);
  WY_TEST_CHECK_EQ(wy_store_set(store, scoped_slice, 1, &slice_value), WY_OK);
  TaskCounter scoped_task;
  wy_app_task scoped_handle = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task_for_page(app, scoped_page, 1000,
                                            CountTaskOnOwner, &scoped_task,
                                            &scoped_handle),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, scoped_window), WY_OK);
  wy_value scoped_value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(store, scoped_slice, 1, &scoped_value),
                   WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_cancel_task(app, scoped_handle), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(scoped_task.runs, 0);

  // App destroy clears queued page/app timers without running them.
  wy_app_page other_page = 0;
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &other_page, nullptr), WY_OK);
  TaskCounter app_pending;
  wy_app_task app_pending_task = 0;
  wy_app_task page_pending_task = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task_after(app, 0, 1000, CountTaskOnOwner,
                                          &app_pending, &app_pending_task),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_post_task_for_page(app, other_page, 1000,
                                            CountTaskOnOwner, &app_pending,
                                            &page_pending_task),
                   WY_OK);
  wy_app_destroy(app);
  WY_TEST_CHECK_EQ(app_pending.runs, 0);
  wy_context_destroy(ctx);
}

/* -------------------------------------------------------- page view state */

struct ViewPageProbe {
  int builds = 0;
  wy_component root = 0;
  wy_component nested = 0;
  wy_component focus = 0;
  double initial_offset = 0.0;
};

void SetDebugName(wy_context* ctx, wy_component component, const char* name) {
  const wy_value value = MakeString(name);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, component, WY_PROP_DEBUG_NAME, &value), WY_OK);
}

wy_component CreateScrollArea(wy_context* ctx, wy_component parent, const char* name,
                              double max_offset, double offset) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_SCROLL_AREA;
  desc.parent = parent;
  wy_style style = {};
  wy_style_init(&style);
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 180.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 90.0f;
  desc.style = &style;
  wy_component scroll = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &scroll), WY_OK);
  SetDebugName(ctx, scroll, name);
  const wy_value max_value = wy_value_f64(max_offset);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, scroll, WY_PROP_MAX_OFFSET, &max_value), WY_OK);
  const wy_value offset_value = wy_value_f64(offset);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, scroll, WY_PROP_OFFSET, &offset_value), WY_OK);
  return scroll;
}

wy_status WY_CALL ViewPageBuild(void* user, const wy_app_page_context* context,
                                wy_component* out_root) {
  ViewPageProbe* probe = static_cast<ViewPageProbe*>(user);
  if (probe == nullptr || context == nullptr || out_root == nullptr ||
      context->scene_context == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++probe->builds;
  wy_context* scene = context->scene_context;
  wy_component root = CreateScrollArea(scene, context->parent, "main-scroll", 500.0,
                                       probe->initial_offset);
  wy_component nested = CreateScrollArea(scene, root, "nested-scroll", 200.0, 45.25);
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = root;
  wy_component focus = 0;
  WY_TEST_CHECK_EQ(wy_component_create(scene, &desc, &focus), WY_OK);
  SetDebugName(scene, focus, "focus-target");
  const wy_value focusable = wy_value_bool(1);
  WY_TEST_CHECK_EQ(wy_component_set(scene, focus, WY_PROP_FOCUSABLE, &focusable), WY_OK);
  probe->root = root;
  probe->nested = nested;
  probe->focus = focus;
  *out_root = root;
  return WY_OK;
}

wy_status WY_CALL ViewPageLifecycle(void* user, const wy_app_page_context* context) {
  (void)user;
  (void)context;
  return WY_OK;
}

wy_app_route RegisterViewRoute(wy_app* app, uint64_t id, const char* path,
                               ViewPageProbe* probe, uint32_t cache_policy) {
  wy_app_page_ops ops = {};
  ops.struct_size = WY_APP_PAGE_OPS_MIN_SIZE;
  ops.build = ViewPageBuild;
  ops.enter = ViewPageLifecycle;
  ops.leave = ViewPageLifecycle;
  ops.dispose = ViewPageLifecycle;
  ops.user = probe;
  wy_app_route_desc desc = {};
  desc.struct_size = WY_APP_ROUTE_DESC_MIN_SIZE;
  desc.id = id;
  desc.path = MakeStr(path);
  desc.name = MakeStr(path);
  desc.ops = &ops;
  desc.cache_policy = cache_policy;
  wy_app_route route = 0;
  WY_TEST_CHECK_EQ(wy_app_route_register(app, &desc, &route), WY_OK);
  return route;
}

void TestPageFocusAndScrollState() {
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_PAGE_VIEW_STATE), 1);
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
  ViewPageProbe none_probe;
  ViewPageProbe retain_probe;
  SimplePageProbe other_probe;
  wy_app_page_ops other_ops = {};
  FillSimpleOps(&other_ops, &other_probe);
  const wy_app_route none_route =
      RegisterViewRoute(app, 2301, "/view-none", &none_probe, WY_APP_PAGE_CACHE_NONE);
  const wy_app_route retain_route =
      RegisterViewRoute(app, 2302, "/view-retain", &retain_probe,
                        WY_APP_PAGE_CACHE_RETAIN);
  const wy_app_route other_route =
      RegisterSimpleRoute(app, 2303, "/view-other", &other_ops, WY_APP_PAGE_CACHE_NONE);

  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, none_route, nullptr, 0), WY_OK);
  wy_app_page page_none = 0;
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &page_none, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(none_probe.builds, 1);
  WY_TEST_CHECK(none_probe.root != 0 && none_probe.nested != 0 &&
                none_probe.focus != 0);
  const wy_value root_offset = wy_value_f64(77.5);
  const wy_value nested_offset = wy_value_f64(12.25);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, none_probe.root, WY_PROP_OFFSET,
                                    &root_offset),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, none_probe.nested, WY_PROP_OFFSET,
                                    &nested_offset),
                   WY_OK);
  const wy_value focused = wy_value_bool(1);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, none_probe.focus, WY_PROP_FOCUSED,
                                    &focused),
                   WY_OK);

  wy_app_page_view_state view = {};
  view.struct_size = WY_APP_PAGE_VIEW_STATE_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_view_state(app, page_none, &view), WY_OK);
  WY_TEST_CHECK_EQ(view.captured, 0u);
  WY_TEST_CHECK_EQ(view.scroll_count, 0u);
  WY_TEST_CHECK_EQ(wy_app_page_restore_view_state(app, page_none),
                   WY_ERR_INVALID_STATE);
  WY_TEST_CHECK_EQ(wy_app_page_capture_view_state(app, page_none), WY_OK);
  view = {};
  view.struct_size = WY_APP_PAGE_VIEW_STATE_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_view_state(app, page_none, &view), WY_OK);
  WY_TEST_CHECK_EQ(view.captured, 1u);
  WY_TEST_CHECK_EQ(view.has_focus, 1u);
  WY_TEST_CHECK_EQ(view.scroll_count, 2u);
  WY_TEST_CHECK_EQ(view.focus_component, none_probe.focus);
  WY_TEST_CHECK(view.focus_key != 0);
  wy_app_page_scroll_state scroll = {};
  scroll.struct_size = WY_APP_PAGE_SCROLL_STATE_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_scroll_state(app, page_none, 0, &scroll), WY_OK);
  WY_TEST_CHECK_EQ(scroll.resolved, 1u);
  WY_TEST_CHECK_EQ(scroll.component, none_probe.root);
  WY_TEST_CHECK(std::fabs(scroll.offset - 77.5) < 1.0e-9);
  WY_TEST_CHECK(std::fabs(scroll.max_offset - 500.0) < 1.0e-9);
  WY_TEST_CHECK_EQ(std::string(scroll.name.data, scroll.name.len), "main-scroll");
  WY_TEST_CHECK_EQ(wy_app_page_get_scroll_state(app, page_none, 1, &scroll), WY_OK);
  WY_TEST_CHECK_EQ(scroll.component, none_probe.nested);
  WY_TEST_CHECK(std::fabs(scroll.offset - 12.25) < 1.0e-9);
  WY_TEST_CHECK(std::fabs(scroll.max_offset - 200.0) < 1.0e-9);
  WY_TEST_CHECK_EQ(wy_app_page_get_scroll_state(app, page_none, 2, &scroll),
                   WY_ERR_NOT_FOUND);

  const wy_value small = wy_value_f64(5.0);
  const wy_value unfocused = wy_value_bool(0);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, none_probe.root, WY_PROP_OFFSET, &small),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, none_probe.nested, WY_PROP_OFFSET, &small),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, none_probe.focus, WY_PROP_FOCUSED,
                                    &unfocused),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_page_restore_view_state(app, page_none), WY_OK);
  double actual = 0.0;
  WY_TEST_CHECK(GetF64(ctx, none_probe.root, WY_PROP_OFFSET, &actual));
  WY_TEST_CHECK(std::fabs(actual - 77.5) < 1.0e-9);
  WY_TEST_CHECK(GetF64(ctx, none_probe.nested, WY_PROP_OFFSET, &actual));
  WY_TEST_CHECK(std::fabs(actual - 12.25) < 1.0e-9);
  bool focus_flag = false;
  WY_TEST_CHECK(GetBool(ctx, none_probe.focus, WY_PROP_FOCUSED, &focus_flag));
  WY_TEST_CHECK(focus_flag);
  view = {};
  view.struct_size = WY_APP_PAGE_VIEW_STATE_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_view_state(app, page_none, &view), WY_OK);
  WY_TEST_CHECK_EQ(view.focus_component, none_probe.focus);

  // Retained cache page keeps its root and restores automatically on return.
  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, retain_route, nullptr, 0), WY_OK);
  wy_app_page page_retain = 0;
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &page_retain, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(retain_probe.builds, 1);
  const wy_value retain_offset = wy_value_f64(123.5);
  const wy_value retain_nested = wy_value_f64(22.5);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, retain_probe.root, WY_PROP_OFFSET,
                                    &retain_offset),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, retain_probe.nested, WY_PROP_OFFSET,
                                    &retain_nested),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, retain_probe.focus, WY_PROP_FOCUSED,
                                    &focused),
                   WY_OK);
  const wy_component retained_root = retain_probe.root;
  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, other_route, nullptr, 0), WY_OK);
  view = {};
  view.struct_size = WY_APP_PAGE_VIEW_STATE_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_view_state(app, page_retain, &view), WY_OK);
  WY_TEST_CHECK_EQ(view.captured, 1u);
  WY_TEST_CHECK_EQ(view.has_focus, 1u);
  WY_TEST_CHECK_EQ(wy_app_router_back(app), WY_OK);
  WY_TEST_CHECK_EQ(retain_probe.builds, 1);
  WY_TEST_CHECK_EQ(retain_probe.root, retained_root);
  WY_TEST_CHECK(GetF64(ctx, retain_probe.root, WY_PROP_OFFSET, &actual));
  WY_TEST_CHECK(std::fabs(actual - 123.5) < 1.0e-9);
  WY_TEST_CHECK(GetF64(ctx, retain_probe.nested, WY_PROP_OFFSET, &actual));
  WY_TEST_CHECK(std::fabs(actual - 22.5) < 1.0e-9);
  WY_TEST_CHECK(GetBool(ctx, retain_probe.focus, WY_PROP_FOCUSED, &focus_flag));
  WY_TEST_CHECK(focus_flag);

  // Rebuilt NONE page resolves captured targets by semantic debug name, not by
  // stale component handles, and never fabricates offsets.
  WY_TEST_CHECK_EQ(wy_app_router_restore(app, nullptr, 0, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, none_route, nullptr, 0), WY_OK);
  wy_app_page page_rebuild = 0;
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &page_rebuild, nullptr), WY_OK);
  const wy_component old_root = none_probe.root;
  const wy_component old_focus = none_probe.focus;
  const wy_value rebuild_offset = wy_value_f64(66.5);
  const wy_value rebuild_nested = wy_value_f64(9.25);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, none_probe.root, WY_PROP_OFFSET,
                                    &rebuild_offset),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, none_probe.nested, WY_PROP_OFFSET,
                                    &rebuild_nested),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, none_probe.focus, WY_PROP_FOCUSED,
                                    &focused),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, other_route, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_is_valid(ctx, old_root), 0);
  WY_TEST_CHECK_EQ(wy_app_page_capture_view_state(app, page_rebuild),
                   WY_ERR_INVALID_STATE);
  WY_TEST_CHECK_EQ(wy_app_router_back(app), WY_OK);
  WY_TEST_CHECK(none_probe.root != old_root);
  WY_TEST_CHECK(none_probe.focus != old_focus);
  WY_TEST_CHECK(GetF64(ctx, none_probe.root, WY_PROP_OFFSET, &actual));
  WY_TEST_CHECK(std::fabs(actual - 66.5) < 1.0e-9);
  WY_TEST_CHECK(GetF64(ctx, none_probe.nested, WY_PROP_OFFSET, &actual));
  WY_TEST_CHECK(std::fabs(actual - 9.25) < 1.0e-9);
  WY_TEST_CHECK(GetBool(ctx, none_probe.focus, WY_PROP_FOCUSED, &focus_flag));
  WY_TEST_CHECK(focus_flag);
  view = {};
  view.struct_size = WY_APP_PAGE_VIEW_STATE_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_view_state(app, page_rebuild, &view), WY_OK);
  WY_TEST_CHECK_EQ(view.focus_component, none_probe.focus);
  scroll = {};
  scroll.struct_size = WY_APP_PAGE_SCROLL_STATE_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_scroll_state(app, page_rebuild, 0, &scroll),
                   WY_OK);
  WY_TEST_CHECK_EQ(scroll.component, none_probe.root);
  WY_TEST_CHECK_EQ(scroll.resolved, 1u);
  WY_TEST_CHECK(std::fabs(scroll.offset - 66.5) < 1.0e-9);

  // Snapshot pages expose live focus/scroll/page-scope state.
  const std::string pages_json = AppSnapshot(app, WY_DIAG_RUNTIME_PAGES);
  WY_TEST_CHECK(Contains(pages_json, "\"focus\":{\"available\":true"));
  WY_TEST_CHECK(Contains(pages_json, "\"scroll\":{\"available\":true"));
  WY_TEST_CHECK(Contains(pages_json, "\"owned_tasks\":{\"available\":true"));
  WY_TEST_CHECK(Contains(pages_json, "\"owned_slices\":{\"available\":true"));
  WY_TEST_CHECK(!Contains(pages_json, "page-focus-not-retained"));
  WY_TEST_CHECK(!Contains(pages_json, "page-task-scope-not-implemented"));

  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

/* --------------------------------------------------------- error boundaries */

struct BuildFailureProbe {
  wy_context* last_scene = nullptr;
  wy_app_component_instance last_instance = 0;
  wy_status last_fallback_status = WY_OK;
  std::string last_message;
  int builds = 0;
  int fallbacks = 0;
  wy_status fail_status = WY_OK;
  wy_status fallback_status = WY_OK;
  wy_component root = 0;
};

wy_status WY_CALL FailableComponentBuild(void* user,
                                         const wy_app_component_build_context* context,
                                         wy_component* out_root) {
  BuildFailureProbe* probe = static_cast<BuildFailureProbe*>(user);
  if (probe == nullptr || context == nullptr || out_root == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++probe->builds;
  probe->last_scene = context->scene_context;
  probe->last_instance = context->instance;
  if (probe->fail_status != WY_OK) {
    return probe->fail_status;
  }
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = context->parent;
  wy_component root = 0;
  const wy_status status =
      wy_component_create(context->scene_context, &desc, &root);
  if (status != WY_OK) {
    return status;
  }
  probe->root = root;
  *out_root = root;
  return WY_OK;
}

wy_status WY_CALL FallbackComponentBuild(void* user,
                                         const wy_app_component_build_context* context,
                                         wy_status status, wy_str message,
                                         wy_component* out_root) {
  BuildFailureProbe* probe = static_cast<BuildFailureProbe*>(user);
  if (probe == nullptr || context == nullptr || out_root == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++probe->fallbacks;
  probe->last_fallback_status = status;
  probe->last_message.assign(message.data == nullptr ? "" : message.data, message.len);
  if (probe->fallback_status != WY_OK) {
    return probe->fallback_status;
  }
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = context->parent;
  wy_component root = 0;
  const wy_status create_status =
      wy_component_create(context->scene_context, &desc, &root);
  if (create_status != WY_OK) {
    return create_status;
  }
  probe->root = root;
  *out_root = root;
  return WY_OK;
}

wy_status WY_CALL FailablePageBuild(void* user, const wy_app_page_context* context,
                                    wy_component* out_root) {
  BuildFailureProbe* probe = static_cast<BuildFailureProbe*>(user);
  if (probe == nullptr || context == nullptr || out_root == nullptr ||
      context->scene_context == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++probe->builds;
  probe->last_scene = context->scene_context;
  if (probe->fail_status != WY_OK) {
    return probe->fail_status;
  }
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = context->parent;
  wy_component root = 0;
  const wy_status status =
      wy_component_create(context->scene_context, &desc, &root);
  if (status != WY_OK) {
    return status;
  }
  probe->root = root;
  *out_root = root;
  return WY_OK;
}

wy_status WY_CALL FallbackPageBuild(void* user, const wy_app_page_context* context,
                                    wy_status status, wy_str message,
                                    wy_component* out_root) {
  BuildFailureProbe* probe = static_cast<BuildFailureProbe*>(user);
  if (probe == nullptr || context == nullptr || out_root == nullptr ||
      context->scene_context == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++probe->fallbacks;
  probe->last_fallback_status = status;
  probe->last_message.assign(message.data == nullptr ? "" : message.data, message.len);
  if (probe->fallback_status != WY_OK) {
    return probe->fallback_status;
  }
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = context->parent;
  wy_component root = 0;
  const wy_status create_status =
      wy_component_create(context->scene_context, &desc, &root);
  if (create_status != WY_OK) {
    return create_status;
  }
  probe->root = root;
  *out_root = root;
  return WY_OK;
}

void TestErrorBoundaries() {
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_ERROR_BOUNDARIES), 1);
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

  BuildFailureProbe component_probe;
  component_probe.fail_status = WY_ERR_INVALID_STATE;
  BuildFailureProbe component_fallback;
  wy_app_component_def_desc def_desc = {};
  def_desc.struct_size = WY_APP_COMPONENT_DEF_DESC_MIN_SIZE;
  def_desc.id = 3001;
  def_desc.name = MakeStr("boundary.component");
  def_desc.build = FailableComponentBuild;
  def_desc.user = &component_probe;
  def_desc.update_policy = WY_APP_COMPONENT_UPDATE_MANUAL;
  wy_app_component_def component_def = 0;
  WY_TEST_CHECK_EQ(wy_app_component_def_register(app, &def_desc, &component_def),
                   WY_OK);

  wy_app_component_instance_desc inst_desc = {};
  inst_desc.struct_size = WY_APP_COMPONENT_INSTANCE_DESC_MIN_SIZE;
  inst_desc.definition = component_def;
  wy_app_component_instance failed_instance = 0;
  WY_TEST_CHECK_EQ(wy_app_component_create(app, &inst_desc, &failed_instance),
                   WY_ERR_INVALID_STATE);
  WY_TEST_CHECK(failed_instance != 0);

  wy_app_component_error_boundary_desc boundary_desc = {};
  boundary_desc.struct_size = WY_APP_COMPONENT_ERROR_BOUNDARY_DESC_MIN_SIZE;
  boundary_desc.fallback = FallbackComponentBuild;
  boundary_desc.user = &component_fallback;
  WY_TEST_CHECK_EQ(
      wy_app_component_set_error_boundary(app, failed_instance, &boundary_desc),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_retry(app, failed_instance), WY_OK);
  WY_TEST_CHECK_EQ(component_fallback.fallbacks, 1);
  WY_TEST_CHECK_EQ(component_fallback.last_fallback_status, WY_ERR_INVALID_STATE);
  WY_TEST_CHECK_EQ(component_fallback.last_message, "component build failed");
  wy_component root = 0;
  WY_TEST_CHECK_EQ(wy_app_component_get_root(app, failed_instance, &root), WY_OK);
  WY_TEST_CHECK_EQ(root, component_fallback.root);
  WY_TEST_CHECK(root != 0 && wy_component_is_valid(ctx, root) == 1);
  wy_app_boundary_info boundary = {};
  boundary.struct_size = WY_APP_BOUNDARY_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(
      wy_app_component_get_boundary_info(app, failed_instance, &boundary), WY_OK);
  WY_TEST_CHECK_EQ(boundary.configured, 1u);
  WY_TEST_CHECK_EQ(boundary.fallback_active, 1u);
  WY_TEST_CHECK_EQ(boundary.error_status, WY_ERR_INVALID_STATE);
  WY_TEST_CHECK_EQ(boundary.error_origin, failed_instance);
  WY_TEST_CHECK_EQ(boundary.retry_count, 1u);
  WY_TEST_CHECK_EQ(boundary.fallback_builds, 1u);
  const std::string components_json = AppSnapshot(app, WY_DIAG_RUNTIME_COMPONENTS);
  WY_TEST_CHECK(Contains(components_json, "\"boundary\":{"));
  WY_TEST_CHECK(Contains(components_json, "\"fallback_active\":true"));
  WY_TEST_CHECK(Contains(components_json, "\"scene_context\":\"app\""));

  component_probe.fail_status = WY_OK;
  WY_TEST_CHECK_EQ(wy_app_component_retry(app, failed_instance), WY_OK);
  WY_TEST_CHECK_EQ(component_fallback.fallbacks, 1);
  boundary = {};
  boundary.struct_size = WY_APP_BOUNDARY_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(
      wy_app_component_get_boundary_info(app, failed_instance, &boundary), WY_OK);
  WY_TEST_CHECK_EQ(boundary.fallback_active, 0u);
  WY_TEST_CHECK_EQ(boundary.error_status, WY_OK);
  WY_TEST_CHECK_EQ(boundary.retry_count, 2u);
  WY_TEST_CHECK_EQ(wy_app_component_get_root(app, failed_instance, &root), WY_OK);
  WY_TEST_CHECK_EQ(root, component_probe.root);

  // max_retries caps explicit retry attempts.
  BuildFailureProbe capped_probe;
  capped_probe.fail_status = WY_ERR_INVALID_STATE;
  BuildFailureProbe capped_fallback;
  def_desc.id = 3002;
  def_desc.name = MakeStr("boundary.capped");
  def_desc.user = &capped_probe;
  wy_app_component_def capped_def = 0;
  WY_TEST_CHECK_EQ(wy_app_component_def_register(app, &def_desc, &capped_def),
                   WY_OK);
  wy_app_component_instance capped_instance = 0;
  inst_desc.definition = capped_def;
  WY_TEST_CHECK_EQ(wy_app_component_create(app, &inst_desc, &capped_instance),
                   WY_ERR_INVALID_STATE);
  boundary_desc.fallback = FallbackComponentBuild;
  boundary_desc.user = &capped_fallback;
  boundary_desc.max_retries = 1;
  WY_TEST_CHECK_EQ(
      wy_app_component_set_error_boundary(app, capped_instance, &boundary_desc),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_retry(app, capped_instance), WY_OK);
  WY_TEST_CHECK_EQ(capped_fallback.fallbacks, 1);
  WY_TEST_CHECK_EQ(wy_app_component_retry(app, capped_instance), WY_ERR_LIMIT);
  WY_TEST_CHECK_EQ(capped_fallback.fallbacks, 1);

  // A failing fallback propagates once and never recurses.
  BuildFailureProbe failed_fallback_probe;
  failed_fallback_probe.fail_status = WY_ERR_INVALID_STATE;
  BuildFailureProbe failed_fallback;
  failed_fallback.fallback_status = WY_ERR_IO;
  def_desc.id = 3003;
  def_desc.name = MakeStr("boundary.failed-fallback");
  def_desc.user = &failed_fallback_probe;
  wy_app_component_def failed_fallback_def = 0;
  WY_TEST_CHECK_EQ(
      wy_app_component_def_register(app, &def_desc, &failed_fallback_def), WY_OK);
  wy_app_component_instance failed_fallback_instance = 0;
  inst_desc.definition = failed_fallback_def;
  WY_TEST_CHECK_EQ(
      wy_app_component_create(app, &inst_desc, &failed_fallback_instance),
      WY_ERR_INVALID_STATE);
  boundary_desc.max_retries = 0;
  boundary_desc.user = &failed_fallback;
  WY_TEST_CHECK_EQ(wy_app_component_set_error_boundary(
                       app, failed_fallback_instance, &boundary_desc),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_retry(app, failed_fallback_instance), WY_ERR_IO);
  WY_TEST_CHECK_EQ(failed_fallback.fallbacks, 1);
  boundary = {};
  boundary.struct_size = WY_APP_BOUNDARY_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_component_get_boundary_info(
                       app, failed_fallback_instance, &boundary),
                   WY_OK);
  WY_TEST_CHECK_EQ(boundary.fallback_active, 0u);
  WY_TEST_CHECK_EQ(boundary.fallback_builds, 1u);

  // A child build failure propagates deterministically to the nearest ancestor
  // boundary, replacing the parent root with its fallback.
  BuildFailureProbe parent_probe;
  BuildFailureProbe child_probe;
  BuildFailureProbe parent_fallback;
  def_desc.id = 3010;
  def_desc.name = MakeStr("boundary.parent");
  def_desc.user = &parent_probe;
  wy_app_component_def parent_def = 0;
  WY_TEST_CHECK_EQ(wy_app_component_def_register(app, &def_desc, &parent_def), WY_OK);
  def_desc.id = 3011;
  def_desc.name = MakeStr("boundary.child");
  def_desc.user = &child_probe;
  wy_app_component_def child_def = 0;
  WY_TEST_CHECK_EQ(wy_app_component_def_register(app, &def_desc, &child_def), WY_OK);
  inst_desc.definition = parent_def;
  wy_app_component_instance parent_instance = 0;
  WY_TEST_CHECK_EQ(wy_app_component_create(app, &inst_desc, &parent_instance), WY_OK);
  boundary_desc.fallback = FallbackComponentBuild;
  boundary_desc.user = &parent_fallback;
  WY_TEST_CHECK_EQ(wy_app_component_set_error_boundary(
                       app, parent_instance, &boundary_desc),
                   WY_OK);
  wy_app_component_instance_desc child_desc = {};
  child_desc.struct_size = WY_APP_COMPONENT_INSTANCE_DESC_MIN_SIZE;
  child_desc.definition = child_def;
  child_desc.parent_instance = parent_instance;
  child_desc.key = 5;
  wy_app_component_instance child_instance = 0;
  WY_TEST_CHECK_EQ(wy_app_component_create(app, &child_desc, &child_instance), WY_OK);
  child_probe.fail_status = WY_ERR_INVALID_STATE;
  WY_TEST_CHECK_EQ(wy_app_component_request_rebuild(app, parent_instance), WY_OK);
  WY_TEST_CHECK_EQ(parent_fallback.fallbacks, 1);
  WY_TEST_CHECK_EQ(parent_fallback.last_fallback_status, WY_ERR_INVALID_STATE);
  boundary = {};
  boundary.struct_size = WY_APP_BOUNDARY_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(
      wy_app_component_get_boundary_info(app, parent_instance, &boundary), WY_OK);
  WY_TEST_CHECK_EQ(boundary.fallback_active, 1u);
  WY_TEST_CHECK_EQ(boundary.error_origin, child_instance);
  child_probe.fail_status = WY_OK;
  WY_TEST_CHECK_EQ(wy_app_component_retry(app, parent_instance), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_get_root(app, parent_instance, &root), WY_OK);
  WY_TEST_CHECK_EQ(root, parent_probe.root);
  boundary = {};
  boundary.struct_size = WY_APP_BOUNDARY_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(
      wy_app_component_get_boundary_info(app, parent_instance, &boundary), WY_OK);
  WY_TEST_CHECK_EQ(boundary.fallback_active, 0u);

  // Page error boundary: fallback keeps the page routable, retry restores the
  // normal root, fallback failure leaves the stack untouched and never loops.
  BuildFailureProbe page_probe;
  page_probe.fail_status = WY_ERR_INVALID_STATE;
  BuildFailureProbe page_fallback;
  wy_app_page_ops page_ops = {};
  page_ops.struct_size = WY_APP_PAGE_OPS_MIN_SIZE;
  page_ops.build = FailablePageBuild;
  page_ops.enter = nullptr;
  page_ops.leave = nullptr;
  page_ops.dispose = nullptr;
  page_ops.user = &page_probe;
  wy_app_route_desc page_route_desc = {};
  page_route_desc.struct_size = WY_APP_ROUTE_DESC_MIN_SIZE;
  page_route_desc.id = 3101;
  page_route_desc.path = MakeStr("/boundary-page");
  page_route_desc.name = MakeStr("boundary-page");
  page_route_desc.ops = &page_ops;
  wy_app_route page_route = 0;
  WY_TEST_CHECK_EQ(wy_app_route_register(app, &page_route_desc, &page_route), WY_OK);
  wy_app_page_error_boundary_desc page_boundary_desc = {};
  page_boundary_desc.struct_size = WY_APP_PAGE_ERROR_BOUNDARY_DESC_MIN_SIZE;
  page_boundary_desc.fallback = FallbackPageBuild;
  page_boundary_desc.user = &page_fallback;
  WY_TEST_CHECK_EQ(
      wy_app_route_set_error_boundary(app, page_route, &page_boundary_desc), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, page_route, nullptr, 0), WY_OK);
  wy_app_page boundary_page = 0;
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &boundary_page, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(page_fallback.fallbacks, 1);
  WY_TEST_CHECK_EQ(page_fallback.last_fallback_status, WY_ERR_INVALID_STATE);
  WY_TEST_CHECK_EQ(wy_app_page_get_root(app, boundary_page, &root), WY_OK);
  WY_TEST_CHECK_EQ(root, page_fallback.root);
  boundary = {};
  boundary.struct_size = WY_APP_BOUNDARY_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_boundary_info(app, boundary_page, &boundary),
                   WY_OK);
  WY_TEST_CHECK_EQ(boundary.configured, 1u);
  WY_TEST_CHECK_EQ(boundary.fallback_active, 1u);
  WY_TEST_CHECK_EQ(boundary.error_status, WY_ERR_INVALID_STATE);
  WY_TEST_CHECK_EQ(boundary.error_origin, boundary_page);
  WY_TEST_CHECK_EQ(boundary.fallback_builds, 1u);
  page_probe.fail_status = WY_OK;
  WY_TEST_CHECK_EQ(wy_app_page_retry(app, boundary_page), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_page_get_root(app, boundary_page, &root), WY_OK);
  WY_TEST_CHECK_EQ(root, page_probe.root);
  boundary = {};
  boundary.struct_size = WY_APP_BOUNDARY_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_page_get_boundary_info(app, boundary_page, &boundary),
                   WY_OK);
  WY_TEST_CHECK_EQ(boundary.fallback_active, 0u);
  WY_TEST_CHECK_EQ(boundary.error_status, WY_OK);
  WY_TEST_CHECK_EQ(boundary.retry_count, 1u);

  // Page retry cap.
  BuildFailureProbe capped_page_probe;
  capped_page_probe.fail_status = WY_ERR_INVALID_STATE;
  BuildFailureProbe capped_page_fallback;
  page_ops.user = &capped_page_probe;
  page_route_desc.id = 3102;
  page_route_desc.path = MakeStr("/boundary-page-capped");
  page_route_desc.name = MakeStr("boundary-page-capped");
  wy_app_route capped_page_route = 0;
  WY_TEST_CHECK_EQ(wy_app_route_register(app, &page_route_desc, &capped_page_route),
                   WY_OK);
  page_boundary_desc.user = &capped_page_fallback;
  page_boundary_desc.max_retries = 1;
  WY_TEST_CHECK_EQ(wy_app_route_set_error_boundary(app, capped_page_route,
                                                   &page_boundary_desc),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, capped_page_route, nullptr, 0), WY_OK);
  wy_app_page capped_page = 0;
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &capped_page, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_page_retry(app, capped_page), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_page_retry(app, capped_page), WY_ERR_LIMIT);

  // Page fallback failure does not install a partial page.
  WY_TEST_CHECK_EQ(wy_app_router_restore(app, nullptr, 0, 0), WY_OK);
  BuildFailureProbe broken_page_probe;
  broken_page_probe.fail_status = WY_ERR_INVALID_STATE;
  BuildFailureProbe broken_page_fallback;
  broken_page_fallback.fallback_status = WY_ERR_IO;
  page_ops.user = &broken_page_probe;
  page_route_desc.id = 3103;
  page_route_desc.path = MakeStr("/boundary-page-broken");
  page_route_desc.name = MakeStr("boundary-page-broken");
  wy_app_route broken_page_route = 0;
  WY_TEST_CHECK_EQ(wy_app_route_register(app, &page_route_desc, &broken_page_route),
                   WY_OK);
  page_boundary_desc.user = &broken_page_fallback;
  page_boundary_desc.max_retries = 0;
  WY_TEST_CHECK_EQ(wy_app_route_set_error_boundary(app, broken_page_route,
                                                   &page_boundary_desc),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, broken_page_route, nullptr, 0),
                   WY_ERR_IO);
  WY_TEST_CHECK_EQ(broken_page_fallback.fallbacks, 1);
  uint32_t stack = 99;
  WY_TEST_CHECK_EQ(wy_app_router_stack_size(app, &stack), WY_OK);
  WY_TEST_CHECK_EQ(stack, 0u);
  WY_TEST_CHECK_EQ(wy_app_page_retry(app, 999999), WY_ERR_INVALID_HANDLE);

  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

/* ---------------------------------------------------- scene context builder */

struct SceneProbe {
  int builds = 0;
  wy_context* last_scene = nullptr;
  wy_app_component_instance last_instance = 0;
  wy_component root = 0;
};

wy_status WY_CALL SceneComponentBuild(void* user,
                                      const wy_app_component_build_context* context,
                                      wy_component* out_root) {
  SceneProbe* probe = static_cast<SceneProbe*>(user);
  if (probe == nullptr || context == nullptr || out_root == nullptr ||
      context->scene_context == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++probe->builds;
  probe->last_scene = context->scene_context;
  probe->last_instance = context->instance;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = context->parent;
  wy_component root = 0;
  const wy_status status =
      wy_component_create(context->scene_context, &desc, &root);
  if (status != WY_OK) {
    return status;
  }
  probe->root = root;
  *out_root = root;
  return WY_OK;
}

void TestComponentSceneContextBuilders() {
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_SCENE_CONTEXT_BUILDERS), 1);
  wy_context* ctx = MakeContext();
  wy_context* other = MakeContext();
  WY_TEST_CHECK(ctx != nullptr && other != nullptr);
  if (ctx == nullptr || other == nullptr) {
    if (ctx != nullptr) {
      wy_context_destroy(ctx);
    }
    if (other != nullptr) {
      wy_context_destroy(other);
    }
    return;
  }
  wy_app* app = MakeApp(ctx);
  WY_TEST_CHECK(app != nullptr);
  if (app == nullptr) {
    wy_context_destroy(other);
    wy_context_destroy(ctx);
    return;
  }
  SceneProbe probe;
  wy_app_component_def_desc def_desc = {};
  def_desc.struct_size = WY_APP_COMPONENT_DEF_DESC_MIN_SIZE;
  def_desc.id = 4001;
  def_desc.name = MakeStr("scene.component");
  def_desc.build = SceneComponentBuild;
  def_desc.user = &probe;
  def_desc.update_policy = WY_APP_COMPONENT_UPDATE_MANUAL;
  wy_app_component_def definition = 0;
  WY_TEST_CHECK_EQ(wy_app_component_def_register(app, &def_desc, &definition),
                   WY_OK);

  // App-level instances keep the app context (including headless apps).
  wy_app_component_instance_desc inst_desc = {};
  inst_desc.struct_size = WY_APP_COMPONENT_INSTANCE_DESC_MIN_SIZE;
  inst_desc.definition = definition;
  wy_app_component_instance app_instance = 0;
  WY_TEST_CHECK_EQ(wy_app_component_create(app, &inst_desc, &app_instance), WY_OK);
  WY_TEST_CHECK_EQ(probe.last_scene, ctx);
  WY_TEST_CHECK_EQ(probe.last_instance, app_instance);
  wy_component app_root = 0;
  WY_TEST_CHECK_EQ(wy_app_component_get_root(app, app_instance, &app_root), WY_OK);
  WY_TEST_CHECK(app_root != 0 && wy_component_is_valid(ctx, app_root) == 1);

  // Explicit scene context routes build and teardown to that context.
  wy_app_component_instance_desc other_desc = {};
  other_desc.struct_size = WY_APP_COMPONENT_INSTANCE_DESC_MIN_SIZE;
  other_desc.definition = definition;
  other_desc.scene_context = other;
  wy_app_component_instance other_instance = 0;
  WY_TEST_CHECK_EQ(wy_app_component_create(app, &other_desc, &other_instance), WY_OK);
  WY_TEST_CHECK_EQ(probe.last_scene, other);
  wy_component other_root = 0;
  WY_TEST_CHECK_EQ(wy_app_component_get_root(app, other_instance, &other_root), WY_OK);
  WY_TEST_CHECK(other_root != 0 && wy_component_is_valid(other, other_root) == 1);

  // A child instance inherits the parent instance's scene context.
  wy_app_component_instance_desc child_desc = {};
  child_desc.struct_size = WY_APP_COMPONENT_INSTANCE_DESC_MIN_SIZE;
  child_desc.definition = definition;
  child_desc.parent_instance = other_instance;
  child_desc.key = 9;
  wy_app_component_instance child_instance = 0;
  WY_TEST_CHECK_EQ(wy_app_component_create(app, &child_desc, &child_instance), WY_OK);
  WY_TEST_CHECK_EQ(probe.last_scene, other);
  wy_component child_root = 0;
  WY_TEST_CHECK_EQ(wy_app_component_get_root(app, child_instance, &child_root), WY_OK);
  WY_TEST_CHECK(child_root != 0 && wy_component_is_valid(other, child_root) == 1);

  // A pre-scene-context (legacy-sized) descriptor remains accepted and uses
  // the app context default.
  wy_app_component_instance_desc legacy_desc = {};
  legacy_desc.struct_size = static_cast<uint32_t>(
      offsetof(wy_app_component_instance_desc, scene_context));
  legacy_desc.definition = definition;
  wy_app_component_instance legacy_instance = 0;
  WY_TEST_CHECK_EQ(wy_app_component_create(app, &legacy_desc, &legacy_instance), WY_OK);
  WY_TEST_CHECK_EQ(probe.last_scene, ctx);
  WY_TEST_CHECK_EQ(wy_app_component_destroy(app, legacy_instance), WY_OK);

  // Wrong-thread scene-context build is rejected by owner-thread confinement.
  wy_status worker_status = WY_OK;
  std::thread worker([&]() {
    wy_app_component_instance_desc worker_desc = other_desc;
    wy_app_component_instance worker_instance = 0;
    worker_status = wy_app_component_create(app, &worker_desc, &worker_instance);
  });
  worker.join();
  WY_TEST_CHECK_EQ(worker_status, WY_ERR_WRONG_THREAD);

  WY_TEST_CHECK_EQ(wy_app_component_destroy(app, other_instance), WY_OK);
  wy_component stale = 0;
  WY_TEST_CHECK_EQ(wy_app_component_get_root(app, other_instance, &stale),
                   WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_component_destroy(app, app_instance), WY_OK);
  wy_app_destroy(app);
  wy_context_destroy(other);
  wy_context_destroy(ctx);
}

/* ----------------------------------------------------------------- history */

struct HistoryMessageProbe {
  int messages = 0;
  int replies = 0;
  wy_status last_reply_status = WY_OK;
};

void WY_CALL HistoryMessageCallback(void* user, wy_app_window sender,
                                    wy_app_window target, wy_app_message message,
                                    const wy_value* payload) {
  (void)target;
  (void)message;
  (void)payload;
  if (user != nullptr && sender == 0) {
    ++static_cast<HistoryMessageProbe*>(user)->messages;
  }
}

void WY_CALL HistoryReplyCallback(void* user, wy_app_request request,
                                   wy_status status, const wy_value* payload) {
  (void)request;
  (void)payload;
  HistoryMessageProbe* probe = static_cast<HistoryMessageProbe*>(user);
  if (probe != nullptr) {
    ++probe->replies;
    probe->last_reply_status = status;
  }
}

void TestRuntimeHistorySnapshots() {
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_RUNTIME_HISTORY), 1);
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
  FakeClock clock;
  clock.now_ns = 1000;
  WY_TEST_CHECK_EQ(wy_app_set_clock(app, ReadFakeClock, &clock), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_now_ns(app), 1000u);

  wy_app_window_desc window_desc = MakeWindowDesc(5000, 0, 0, "history-window");
  wy_app_window window = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &window_desc, &window), WY_OK);
  HistoryMessageProbe probe;
  wy_app_message_subscription_desc sub_desc = {};
  sub_desc.struct_size = WY_APP_MESSAGE_SUBSCRIPTION_DESC_MIN_SIZE;
  sub_desc.window = window;
  sub_desc.message = WY_APP_MESSAGE_ANY;
  sub_desc.callback = HistoryMessageCallback;
  sub_desc.user = &probe;
  wy_app_message_subscription subscription = 0;
  WY_TEST_CHECK_EQ(wy_app_message_subscribe(app, &sub_desc, &subscription), WY_OK);
  const wy_value payload = MakeI64(5);
  WY_TEST_CHECK_EQ(wy_app_message_send(app, 0, window, 501, &payload), WY_OK);
  uint32_t delivered = 0;
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 4, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1u);
  WY_TEST_CHECK_EQ(probe.messages, 1);

  wy_app_message_request_desc request_desc = {};
  request_desc.struct_size = WY_APP_MESSAGE_REQUEST_DESC_MIN_SIZE;
  request_desc.sender = 0;
  request_desc.target = window;
  request_desc.message = 502;
  request_desc.reply = HistoryReplyCallback;
  request_desc.user = &probe;
  wy_app_request missing_request = 0;
  WY_TEST_CHECK_EQ(wy_app_message_request(app, &request_desc, &missing_request),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 4, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 4, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(probe.replies, 1);
  WY_TEST_CHECK_EQ(probe.last_reply_status, WY_ERR_NOT_FOUND);

  wy_app_request canceled_request = 0;
  request_desc.message = 503;
  WY_TEST_CHECK_EQ(wy_app_message_request(app, &request_desc, &canceled_request),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_message_cancel_request(app, canceled_request), WY_OK);

  std::string messages_json = AppSnapshot(app, WY_DIAG_RUNTIME_MESSAGES);
  WY_TEST_CHECK(Contains(messages_json, "\"history\":["));
  WY_TEST_CHECK(Contains(messages_json, "\"event\":\"sent\""));
  WY_TEST_CHECK(Contains(messages_json, "\"event\":\"delivered\""));
  WY_TEST_CHECK(Contains(messages_json, "\"event\":\"request\""));
  WY_TEST_CHECK(Contains(messages_json, "\"event\":\"request_delivered\""));
  WY_TEST_CHECK(Contains(messages_json, "\"event\":\"reply\""));
  WY_TEST_CHECK(Contains(messages_json, "\"event\":\"canceled\""));
  WY_TEST_CHECK(Contains(messages_json, "\"event\":\"completed_error\""));
  WY_TEST_CHECK(Contains(messages_json, "\"history_meta\":"));
  WY_TEST_CHECK(Contains(messages_json, "\"capacity\":256"));
  WY_TEST_CHECK(Contains(messages_json, "\"dropped\":0"));
  WY_TEST_CHECK_EQ(AppSnapshot(app, WY_DIAG_RUNTIME_MESSAGES), messages_json);

  TaskCounter task_probe;
  wy_app_task immediate_task = 0;
  wy_app_task timed_task = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task(app, CountTaskOnOwner, &task_probe,
                                    &immediate_task),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_post_task_after(app, 0, 100, CountTaskOnOwner,
                                          &task_probe, &timed_task),
                   WY_OK);
  uint32_t ran = 0;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 1u);
  std::string tasks_json = AppSnapshot(app, WY_DIAG_RUNTIME_TASKS);
  WY_TEST_CHECK(Contains(tasks_json, "\"history\":["));
  WY_TEST_CHECK(Contains(tasks_json, "\"event\":\"posted\""));
  WY_TEST_CHECK(Contains(tasks_json, "\"event\":\"started\""));
  WY_TEST_CHECK(Contains(tasks_json, "\"event\":\"completed\""));
  WY_TEST_CHECK(Contains(tasks_json, "\"pending_timers\":1"));
  WY_TEST_CHECK(Contains(tasks_json, "\"injected\":true"));
  WY_TEST_CHECK(Contains(tasks_json, "\"deadline_ns\":1100"));
  WY_TEST_CHECK(Contains(tasks_json, "\"history_meta\":"));
  WY_TEST_CHECK_EQ(AppSnapshot(app, WY_DIAG_RUNTIME_TASKS), tasks_json);
  clock.now_ns = 1100;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 1u);
  tasks_json = AppSnapshot(app, WY_DIAG_RUNTIME_TASKS);
  WY_TEST_CHECK(Contains(tasks_json, "\"pending_timers\":0"));
  WY_TEST_CHECK_EQ(AppSnapshot(app, WY_DIAG_RUNTIME_TASKS), tasks_json);

  wy_app_task cancel_task = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task_after(app, 0, 50, CountTaskOnOwner,
                                          &task_probe, &cancel_task),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_cancel_task(app, cancel_task), WY_OK);
  tasks_json = AppSnapshot(app, WY_DIAG_RUNTIME_TASKS);
  WY_TEST_CHECK(Contains(tasks_json, "\"event\":\"canceled\""));
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 0u);

  // History is a bounded ring: old records are dropped, the document remains
  // valid, deterministic and non-mutating.
  for (int index = 0; index < 300; ++index) {
    WY_TEST_CHECK_EQ(
        wy_app_message_send(app, 0, window, static_cast<wy_app_message>(600 + index),
                            nullptr),
        WY_OK);
  }
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 400, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 300u);
  messages_json = AppSnapshot(app, WY_DIAG_RUNTIME_MESSAGES);
  WY_TEST_CHECK(Contains(messages_json, "\"count\":256"));
  WY_TEST_CHECK(Contains(messages_json, "\"dropped\":"));
  WY_TEST_CHECK(!Contains(messages_json, "\"dropped\":0"));
  WY_TEST_CHECK_EQ(AppSnapshot(app, WY_DIAG_RUNTIME_MESSAGES), messages_json);

  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

}  // namespace

int main() {
  TestAsyncPageLoaders();
  TestTimersAndPageScopes();
  TestPageFocusAndScrollState();
  TestErrorBoundaries();
  TestComponentSceneContextBuilders();
  TestRuntimeHistorySnapshots();
  return wenyi_test::Failures() == 0 ? 0 : 1;
}
