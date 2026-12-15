// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "test_harness.h"

#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_components.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

wy_context* MakeContext(wy_renderer renderer) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = renderer;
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

wy_app_window_info ReadWindowInfo(wy_app* app, wy_app_window window) {
  wy_app_window_info info = {};
  info.struct_size = WY_APP_WINDOW_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_window_get_info(app, window, &info), WY_OK);
  return info;
}

void TestWindowRegistryLifecycle() {
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_WINDOWS), 1);
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_MESSAGES), 1);
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_WINDOW_ROUTER), 1);
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_PAGES), 1);
  WY_TEST_CHECK_EQ(wy_app_supports(WY_APP_FEATURE_ROUTER), 1);

  wy_context* ctx = MakeContext(WY_RENDERER_NULL);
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

  uint32_t count = 99;
  WY_TEST_CHECK_EQ(wy_app_window_count(app, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 0);
  wy_app_window missing = 0;
  WY_TEST_CHECK_EQ(wy_app_window_at(app, 0, &missing), WY_ERR_NOT_FOUND);

  wy_app_window_desc desc = MakeWindowDesc(0, 0, 0, "main");
  wy_app_window main = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &main), WY_OK);
  WY_TEST_CHECK(main != 0);
  WY_TEST_CHECK_EQ(wy_app_window_count(app, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 1);
  WY_TEST_CHECK_EQ(wy_app_window_at(app, 0, &missing), WY_OK);
  WY_TEST_CHECK_EQ(missing, main);

  // A caller compiled against the pre-W4 info struct keeps the old capacity.
  // The runtime must fill only that prefix and must not write the new fields.
  wy_app_info legacy_info;
  std::memset(&legacy_info, 0xAA, sizeof(legacy_info));
  const uint32_t legacy_size = static_cast<uint32_t>(offsetof(wy_app_info, window_count));
  legacy_info.struct_size = legacy_size;
  WY_TEST_CHECK_EQ(wy_app_get_info(app, &legacy_info), WY_OK);
  WY_TEST_CHECK_EQ(legacy_info.struct_size, legacy_size);
  WY_TEST_CHECK_EQ(legacy_info.abi_major, WY_VERSION_MAJOR);
  WY_TEST_CHECK_EQ(legacy_info.window_count, 0xAAAAAAAAu);

  wy_app_window_info info = ReadWindowInfo(app, main);
  WY_TEST_CHECK_EQ(info.window, main);
  WY_TEST_CHECK_EQ(info.parent, 0);
  WY_TEST_CHECK_EQ(info.modal, 0);
  WY_TEST_CHECK_EQ(info.native_attached, 0);
  WY_TEST_CHECK_EQ(info.focused, 0);
  WY_TEST_CHECK_EQ(info.page_stack_size, 0);
  WY_TEST_CHECK_EQ(info.state, WY_APP_WINDOW_STATE_OPEN);

  desc = MakeWindowDesc(500, main, 1, "modal");
  wy_app_window modal = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &modal), WY_OK);
  WY_TEST_CHECK_EQ(modal, 500);
  info = ReadWindowInfo(app, modal);
  WY_TEST_CHECK_EQ(info.parent, main);
  WY_TEST_CHECK_EQ(info.modal, 1);

  desc = MakeWindowDesc(600, 0, 1, "orphan-modal");
  wy_app_window orphan = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &orphan), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(orphan, 0);

  desc = MakeWindowDesc(601, 999999, 0, "missing-parent");
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &orphan), WY_ERR_INVALID_HANDLE);

  desc = MakeWindowDesc(602, 602, 0, "self-parent");
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &orphan), WY_ERR_INVALID_ARGUMENT);

  desc = MakeWindowDesc(500, 0, 0, "duplicate");
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &orphan), WY_ERR_ALREADY_EXISTS);
  desc = MakeWindowDesc(0, 0, 0, "second-top-level");
  wy_app_window second = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &second), WY_OK);
  WY_TEST_CHECK(second != 0 && second != main && second != modal);

  WY_TEST_CHECK_EQ(wy_app_window_set_parent(app, second, main, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_set_parent(app, main, second, 0), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_app_window_set_parent(app, second, second, 0),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_app_window_set_parent(app, second, 999999, 0),
                   WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_window_set_parent(app, second, 0, 1), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_app_window_set_parent(app, second, 0, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_set_parent(app, modal, 0, 0), WY_OK);
  info = ReadWindowInfo(app, modal);
  WY_TEST_CHECK_EQ(info.modal, 0);
  WY_TEST_CHECK_EQ(wy_app_window_set_parent(app, modal, main, 1), WY_OK);
  info = ReadWindowInfo(app, modal);
  WY_TEST_CHECK_EQ(info.modal, 1);

  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, main), WY_ERR_BUSY);
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, 0), WY_ERR_INVALID_HANDLE);

  WY_TEST_CHECK_EQ(wy_app_window_request_focus(app, main), WY_OK);
  info = ReadWindowInfo(app, main);
  WY_TEST_CHECK_EQ(info.focused, 1);
  WY_TEST_CHECK_EQ(info.focus_requests, 1);
  WY_TEST_CHECK_EQ(wy_app_window_request_focus(app, second), WY_OK);
  WY_TEST_CHECK_EQ(ReadWindowInfo(app, main).focused, 0);
  info = ReadWindowInfo(app, second);
  WY_TEST_CHECK_EQ(info.focused, 1);
  WY_TEST_CHECK_EQ(info.focus_requests, 1);

  WY_TEST_CHECK_EQ(wy_app_window_cancel_close(app, modal), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_request_close(app, modal), WY_OK);
  info = ReadWindowInfo(app, modal);
  WY_TEST_CHECK_EQ(info.state, WY_APP_WINDOW_STATE_CLOSE_REQUESTED);
  WY_TEST_CHECK_EQ(info.close_requests, 1);
  WY_TEST_CHECK_EQ(wy_app_window_request_close(app, modal), WY_OK);
  info = ReadWindowInfo(app, modal);
  WY_TEST_CHECK_EQ(info.close_requests, 2);
  WY_TEST_CHECK_EQ(wy_app_window_cancel_close(app, modal), WY_OK);
  info = ReadWindowInfo(app, modal);
  WY_TEST_CHECK_EQ(info.state, WY_APP_WINDOW_STATE_OPEN);
  WY_TEST_CHECK_EQ(wy_app_window_request_close(app, 123456), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_window_request_focus(app, 123456), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_window_set_native(app, 123456, nullptr), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_window_get_info(app, 123456, &info), WY_ERR_INVALID_HANDLE);

  wy_status other_thread_status = WY_OK;
  std::thread worker([&]() {
    wy_app_window_desc worker_desc = MakeWindowDesc(700, 0, 0, "worker");
    wy_app_window worker_window = 0;
    other_thread_status = wy_app_window_register(app, &worker_desc, &worker_window);
  });
  worker.join();
  WY_TEST_CHECK_EQ(other_thread_status, WY_ERR_WRONG_THREAD);

  const uint64_t destroyed_modal = modal;
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, modal), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_get_info(app, destroyed_modal, &info), WY_ERR_INVALID_HANDLE);
  desc = MakeWindowDesc(destroyed_modal, 0, 0, "reuse");
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &orphan), WY_ERR_ALREADY_EXISTS);

  desc = MakeWindowDesc(0, 0, 0, "auto-after-explicit");
  wy_app_window auto_window = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &auto_window), WY_OK);
  WY_TEST_CHECK(auto_window != 0 && auto_window != destroyed_modal);
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, auto_window), WY_OK);

  WY_TEST_CHECK_EQ(wy_app_window_count(app, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 2);
  WY_TEST_CHECK_EQ(wy_app_window_count(nullptr, &count), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_window_register(app, nullptr, &auto_window), WY_ERR_INVALID_ARGUMENT);

  // App destruction removes registry records without owning native windows.
  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

void TestWindowNativeAssociation() {
  wy_context* ctx = MakeContext(WY_RENDERER_NULL);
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

  wy_app_window_desc desc = MakeWindowDesc(800, 0, 0, "native-a");
  wy_app_window first = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &first), WY_OK);
  desc = MakeWindowDesc(801, 0, 0, "native-b");
  wy_app_window second = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &second), WY_OK);

  // The association is opaque bookkeeping. This test uses a token that is
  // never passed to the native window API; forwarding itself is covered by the
  // native window implementation, not by the app runtime test.
  wy_window* token = reinterpret_cast<wy_window*>(static_cast<uintptr_t>(1));
  WY_TEST_CHECK_EQ(wy_app_window_set_native(app, first, token), WY_OK);
  WY_TEST_CHECK_EQ(ReadWindowInfo(app, first).native_attached, 1);
  WY_TEST_CHECK_EQ(wy_app_window_set_native(app, second, token), WY_ERR_ALREADY_EXISTS);
  WY_TEST_CHECK_EQ(wy_app_window_set_native(app, second, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(ReadWindowInfo(app, second).native_attached, 0);
  WY_TEST_CHECK_EQ(wy_app_window_set_native(app, first, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(ReadWindowInfo(app, first).native_attached, 0);

  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, first), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, second), WY_OK);
  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

struct PageProbe {
  int builds = 0;
  int enters = 0;
  int leaves = 0;
  int disposes = 0;
  wy_status can_leave = WY_OK;
  wy_app_window last_window = 0;
  wy_context* last_scene_context = nullptr;
};

wy_status WY_CALL ProbePageBuild(void* user, const wy_app_page_context* context,
                                 wy_component* out_root) {
  PageProbe* probe = static_cast<PageProbe*>(user);
  if (probe == nullptr || context == nullptr || out_root == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++probe->builds;
  probe->last_window = context->window;
  probe->last_scene_context = context->scene_context;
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

wy_status WY_CALL ProbePageDispose(void* user, const wy_app_page_context* context) {
  (void)context;
  if (user != nullptr) {
    ++static_cast<PageProbe*>(user)->disposes;
  }
  return WY_OK;
}

struct RouteSet {
  PageProbe a;
  PageProbe b;
  PageProbe modal;
  wy_app_route ra = 0;
  wy_app_route rb = 0;
  wy_app_route rm = 0;
};

wy_app_page RegisterProbeRoute(wy_app* app, uint64_t id, const char* path, const char* name,
                               wy_app_page_ops* ops, uint32_t presentation) {
  wy_app_route_desc desc = {};
  desc.struct_size = WY_APP_ROUTE_DESC_MIN_SIZE;
  desc.id = id;
  desc.path =
      wy_str{static_cast<uint32_t>(std::char_traits<char>::length(path)), WY_STR_STATIC, path};
  desc.name =
      wy_str{static_cast<uint32_t>(std::char_traits<char>::length(name)), WY_STR_STATIC, name};
  desc.ops = ops;
  desc.presentation = presentation;
  wy_app_route route = 0;
  WY_TEST_CHECK_EQ(wy_app_route_register(app, &desc, &route), WY_OK);
  return route;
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

void RegisterRoutes(wy_app* app, RouteSet* routes) {
  wy_app_page_ops ops_a = {};
  wy_app_page_ops ops_b = {};
  wy_app_page_ops ops_modal = {};
  FillPageOps(&ops_a, &routes->a);
  FillPageOps(&ops_b, &routes->b);
  FillPageOps(&ops_modal, &routes->modal);
  routes->ra = RegisterProbeRoute(app, 1000, "/a", "page.a", &ops_a, WY_APP_ROUTE_PAGE);
  routes->rb = RegisterProbeRoute(app, 1001, "/b", "page.b", &ops_b, WY_APP_ROUTE_PAGE);
  routes->rm = RegisterProbeRoute(app, 1002, "/m", "page.mod", &ops_modal, WY_APP_ROUTE_MODAL);
}

void TestPerWindowRouting() {
  wy_context* ctx = MakeContext(WY_RENDERER_NULL);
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
  RouteSet routes;
  RegisterRoutes(app, &routes);
  WY_TEST_CHECK(routes.ra != 0 && routes.rb != 0 && routes.rm != 0);

  wy_app_window_desc desc = MakeWindowDesc(1100, 0, 0, "route-a");
  wy_app_window first = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &first), WY_OK);
  desc = MakeWindowDesc(1101, 0, 0, "route-b");
  wy_app_window second = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &second), WY_OK);

  uint32_t size = 0;
  WY_TEST_CHECK_EQ(wy_app_window_router_stack_size(app, first, &size), WY_OK);
  WY_TEST_CHECK_EQ(size, 0);
  WY_TEST_CHECK_EQ(wy_app_window_router_stack_size(app, second, &size), WY_OK);
  WY_TEST_CHECK_EQ(size, 0);

  WY_TEST_CHECK_EQ(wy_app_router_navigate(app, routes.ra, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(routes.a.last_window, 0);
  WY_TEST_CHECK_EQ(routes.a.last_scene_context, ctx);
  WY_TEST_CHECK_EQ(wy_app_router_stack_size(app, &size), WY_OK);
  WY_TEST_CHECK_EQ(size, 1);

  WY_TEST_CHECK_EQ(wy_app_window_router_navigate(app, first, routes.rb, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(routes.b.last_window, first);
  WY_TEST_CHECK_EQ(routes.b.last_scene_context, ctx);
  WY_TEST_CHECK_EQ(wy_app_window_router_stack_size(app, first, &size), WY_OK);
  WY_TEST_CHECK_EQ(size, 1);
  WY_TEST_CHECK_EQ(wy_app_window_router_stack_size(app, second, &size), WY_OK);
  WY_TEST_CHECK_EQ(size, 0);
  WY_TEST_CHECK_EQ(wy_app_router_stack_size(app, &size), WY_OK);
  WY_TEST_CHECK_EQ(size, 1);

  wy_app_page current_page = 0;
  wy_app_route current_route = 0;
  WY_TEST_CHECK_EQ(wy_app_window_router_current(app, first, &current_page, &current_route), WY_OK);
  WY_TEST_CHECK_EQ(current_route, routes.rb);
  wy_app_window page_window = 999;
  WY_TEST_CHECK_EQ(wy_app_page_get_window(app, current_page, &page_window), WY_OK);
  WY_TEST_CHECK_EQ(page_window, first);
  WY_TEST_CHECK_EQ(wy_app_router_current(app, &current_page, &current_route), WY_OK);
  WY_TEST_CHECK_EQ(current_route, routes.ra);
  WY_TEST_CHECK_EQ(wy_app_page_get_window(app, current_page, &page_window), WY_OK);
  WY_TEST_CHECK_EQ(page_window, 0);

  WY_TEST_CHECK_EQ(wy_app_window_router_navigate(app, first, routes.ra, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_router_stack_size(app, first, &size), WY_OK);
  WY_TEST_CHECK_EQ(size, 2);
  WY_TEST_CHECK_EQ(wy_app_window_router_back(app, first), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_router_current(app, first, &current_page, &current_route), WY_OK);
  WY_TEST_CHECK_EQ(current_route, routes.rb);
  WY_TEST_CHECK_EQ(wy_app_window_router_forward(app, first), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_router_current(app, first, &current_page, &current_route), WY_OK);
  WY_TEST_CHECK_EQ(current_route, routes.ra);

  WY_TEST_CHECK_EQ(wy_app_window_router_navigate(app, second, routes.rb, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_router_stack_size(app, second, &size), WY_OK);
  WY_TEST_CHECK_EQ(size, 1);
  WY_TEST_CHECK_EQ(wy_app_window_router_back(app, second), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_app_router_pop_modal(app), WY_ERR_NOT_FOUND);

  WY_TEST_CHECK_EQ(wy_app_window_router_push_modal(app, first, routes.rm, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_router_stack_size(app, first, &size), WY_OK);
  WY_TEST_CHECK_EQ(size, 3);
  WY_TEST_CHECK_EQ(wy_app_window_router_current(app, first, &current_page, &current_route), WY_OK);
  WY_TEST_CHECK_EQ(current_route, routes.rm);
  WY_TEST_CHECK_EQ(wy_app_window_router_pop_modal(app, first), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_router_current(app, first, &current_page, &current_route), WY_OK);
  WY_TEST_CHECK_EQ(current_route, routes.ra);
  WY_TEST_CHECK_EQ(wy_app_window_router_stack_size(app, first, &size), WY_OK);
  WY_TEST_CHECK_EQ(size, 3);

  routes.a.can_leave = WY_ERR_DENIED;
  WY_TEST_CHECK_EQ(wy_app_window_router_back(app, first), WY_ERR_DENIED);
  WY_TEST_CHECK_EQ(wy_app_window_router_current(app, first, &current_page, &current_route), WY_OK);
  WY_TEST_CHECK_EQ(current_route, routes.ra);
  routes.a.can_leave = WY_OK;

  WY_TEST_CHECK_EQ(
      wy_app_window_router_navigate_path(app, second, wy_str{2, WY_STR_STATIC, "/a"}, nullptr, 0),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_router_stack_size(app, second, &size), WY_OK);
  WY_TEST_CHECK_EQ(size, 2);
  WY_TEST_CHECK_EQ(wy_app_window_router_stack_size(app, first, &size), WY_OK);
  WY_TEST_CHECK_EQ(size, 3);
  WY_TEST_CHECK_EQ(wy_app_window_router_stack_size(app, 1200, &size), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_window_router_navigate(app, 1200, routes.ra, nullptr, 0),
                   WY_ERR_INVALID_HANDLE);

  // Unregistering a window honors the active page's can_leave guard.
  routes.a.can_leave = WY_ERR_DENIED;
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, first), WY_ERR_DENIED);
  WY_TEST_CHECK_EQ(wy_app_window_router_stack_size(app, first, &size), WY_OK);
  WY_TEST_CHECK_EQ(size, 3);
  routes.a.can_leave = WY_OK;

  // The window owns its page history. Unregistering it disposes every page in
  // that history, leaves the active page, and leaves the app-level stack alone.
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, first), WY_OK);
  WY_TEST_CHECK_EQ(routes.a.disposes, 1);
  WY_TEST_CHECK_EQ(routes.b.disposes, 1);
  WY_TEST_CHECK_EQ(routes.modal.disposes, 1);
  WY_TEST_CHECK_EQ(wy_app_window_router_current(app, first, &current_page, &current_route),
                   WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_router_stack_size(app, &size), WY_OK);
  WY_TEST_CHECK_EQ(size, 1);
  WY_TEST_CHECK_EQ(wy_app_window_router_stack_size(app, second, &size), WY_OK);
  WY_TEST_CHECK_EQ(size, 2);

  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, second), WY_OK);
  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

struct MessageCall {
  wy_app_window sender = 0;
  wy_app_window target = 0;
  wy_app_message message = 0;
  bool has_payload = false;
  int64_t i64 = 0;
  std::string text;
};

struct MessageLog {
  std::vector<MessageCall> calls;
  wy_app* app = nullptr;
  bool request_reentrant_pump = false;
  wy_status reentrant_pump_status = WY_OK;
  bool forward_once = false;
  wy_app_window forward_target = 0;
  wy_app_message forward_message = 0;

  int Count(wy_app_window target, wy_app_message message) const {
    int count = 0;
    for (const MessageCall& call : calls) {
      if (call.target == target && call.message == message) {
        ++count;
      }
    }
    return count;
  }
};

void WY_CALL OnMessage(void* user, wy_app_window sender, wy_app_window target,
                       wy_app_message message, const wy_value* payload) {
  MessageLog* log = static_cast<MessageLog*>(user);
  if (log == nullptr) {
    return;
  }
  MessageCall call;
  call.sender = sender;
  call.target = target;
  call.message = message;
  if (payload != nullptr) {
    call.has_payload = true;
    if (payload->kind == WY_VALUE_I64) {
      call.i64 = payload->i64;
    } else if (payload->kind == WY_VALUE_STR && payload->str.data != nullptr) {
      call.text.assign(payload->str.data, payload->str.len);
    }
  }
  log->calls.push_back(call);
  if (log->request_reentrant_pump) {
    uint32_t delivered = 0;
    log->reentrant_pump_status = wy_app_pump_messages(log->app, 1, &delivered);
  }
  if (log->forward_once) {
    log->forward_once = false;
    const wy_status status =
        wy_app_message_send(log->app, target, log->forward_target, log->forward_message, payload);
    WY_TEST_CHECK_EQ(status, WY_OK);
  }
}

wy_app_message_subscription Subscribe(wy_app* app, wy_app_window window, wy_app_message message,
                                      MessageLog* log) {
  wy_app_message_subscription_desc desc = {};
  desc.struct_size = WY_APP_MESSAGE_SUBSCRIPTION_DESC_MIN_SIZE;
  desc.window = window;
  desc.message = message;
  desc.callback = OnMessage;
  desc.user = log;
  wy_app_message_subscription subscription = 0;
  WY_TEST_CHECK_EQ(wy_app_message_subscribe(app, &desc, &subscription), WY_OK);
  WY_TEST_CHECK(subscription != 0);
  return subscription;
}

void TestMessageBus() {
  WY_TEST_CHECK_EQ(WY_APP_MESSAGE_ANY, UINT64_MAX);
  wy_context* ctx = MakeContext(WY_RENDERER_NULL);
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
  (void)store;

  wy_app_window_desc desc = MakeWindowDesc(1300, 0, 0, "bus-a");
  wy_app_window first = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &first), WY_OK);
  desc = MakeWindowDesc(1301, 0, 0, "bus-b");
  wy_app_window second = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &desc, &second), WY_OK);

  MessageLog app_log;
  app_log.app = app;
  MessageLog first_log;
  first_log.app = app;
  MessageLog second_log;
  second_log.app = app;

  const wy_app_message_subscription app_any = Subscribe(app, 0, WY_APP_MESSAGE_ANY, &app_log);
  const wy_app_message_subscription first_exact = Subscribe(app, first, 100, &first_log);
  const wy_app_message_subscription second_exact = Subscribe(app, second, 100, &second_log);
  const wy_app_message_subscription first_any =
      Subscribe(app, first, WY_APP_MESSAGE_ANY, &first_log);
  WY_TEST_CHECK(app_any != 0 && first_exact != 0 && second_exact != 0 && first_any != 0);
  (void)app_any;
  (void)first_exact;
  (void)second_exact;

  uint32_t delivered = 0;
  const wy_value forty_two = MakeI64(42);
  WY_TEST_CHECK_EQ(wy_app_message_send(app, first, first, 100, &forty_two), WY_OK);
  WY_TEST_CHECK_EQ(app_log.calls.size(), static_cast<size_t>(0));
  WY_TEST_CHECK_EQ(first_log.calls.size(), static_cast<size_t>(0));
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 16, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1);
  WY_TEST_CHECK_EQ(app_log.calls.size(), static_cast<size_t>(0));
  WY_TEST_CHECK_EQ(first_log.calls.size(), static_cast<size_t>(2));
  WY_TEST_CHECK_EQ(first_log.Count(first, 100), 2);
  WY_TEST_CHECK_EQ(second_log.calls.size(), static_cast<size_t>(0));
  WY_TEST_CHECK_EQ(first_log.calls[0].sender, first);
  WY_TEST_CHECK_EQ(first_log.calls[0].target, first);
  WY_TEST_CHECK_EQ(first_log.calls[0].i64, 42);

  WY_TEST_CHECK_EQ(wy_app_message_send(app, first, second, 100, &forty_two), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 16, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1);
  WY_TEST_CHECK_EQ(second_log.calls.size(), static_cast<size_t>(1));
  WY_TEST_CHECK_EQ(second_log.calls[0].sender, first);
  WY_TEST_CHECK_EQ(second_log.calls[0].target, second);

  WY_TEST_CHECK_EQ(wy_app_message_send(app, 0, 0, 150, &forty_two), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 16, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1);
  WY_TEST_CHECK_EQ(app_log.calls.size(), static_cast<size_t>(1));
  WY_TEST_CHECK_EQ(app_log.calls[0].target, 0);
  WY_TEST_CHECK_EQ(first_log.calls.size(), static_cast<size_t>(2));

  const wy_value two_hundred = MakeI64(200);
  WY_TEST_CHECK_EQ(wy_app_message_broadcast(app, first, 200, &two_hundred), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 16, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1);
  WY_TEST_CHECK_EQ(app_log.Count(0, 200), 1);
  WY_TEST_CHECK_EQ(first_log.Count(first, 200), 1);
  WY_TEST_CHECK_EQ(second_log.Count(second, 200), 0);

  MessageLog second_any_log;
  second_any_log.app = app;
  const wy_app_message_subscription second_any =
      Subscribe(app, second, WY_APP_MESSAGE_ANY, &second_any_log);
  WY_TEST_CHECK(second_any != 0);
  (void)second_any;
  WY_TEST_CHECK_EQ(wy_app_message_broadcast(app, 0, 201, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 16, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1);
  WY_TEST_CHECK_EQ(app_log.Count(0, 201), 1);
  WY_TEST_CHECK_EQ(first_log.Count(first, 201), 1);
  WY_TEST_CHECK_EQ(second_any_log.Count(second, 201), 1);
  WY_TEST_CHECK(app_log.calls.back().has_payload == false);
  WY_TEST_CHECK(first_log.calls.back().has_payload == false);

  std::string text_storage = "stable-text";
  wy_value text = wy_value_str(text_storage.data(), static_cast<uint32_t>(text_storage.size()));
  WY_TEST_CHECK_EQ(wy_app_message_send(app, second, first, 300, &text), WY_OK);
  text_storage.assign("mutated!");
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 16, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1);
  WY_TEST_CHECK_EQ(first_log.calls.back().text, "stable-text");

  WY_TEST_CHECK_EQ(wy_app_message_unsubscribe(app, first_any), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_message_unsubscribe(app, first_any), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_message_broadcast(app, second, 301, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 16, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1);
  WY_TEST_CHECK_EQ(first_log.Count(first, 301), 0);
  WY_TEST_CHECK_EQ(second_any_log.Count(second, 301), 1);

  // Message IDs and payload transport are validated before queuing.
  WY_TEST_CHECK_EQ(wy_app_message_send(app, first, first, 0, nullptr), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_app_message_send(app, first, first, WY_APP_MESSAGE_ANY, nullptr),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_app_message_send(app, 999999, first, 400, nullptr), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_message_send(app, first, 999999, 400, nullptr), WY_ERR_INVALID_HANDLE);
  const wy_value handle = wy_value_handle(7);
  WY_TEST_CHECK_EQ(wy_app_message_send(app, first, second, 400, &handle), WY_ERR_UNSUPPORTED);
  wy_value pointer = wy_value_zero();
  pointer.kind = WY_VALUE_POINTER;
  WY_TEST_CHECK_EQ(wy_app_message_broadcast(app, first, 400, &pointer), WY_ERR_UNSUPPORTED);
  wy_value invalid = wy_value_zero();
  invalid.struct_size = 0;
  WY_TEST_CHECK_EQ(wy_app_message_send(app, first, second, 400, &invalid), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(first_log.Count(first, 400), 0);

  wy_app_message_subscription_desc bad_desc = {};
  bad_desc.struct_size = WY_APP_MESSAGE_SUBSCRIPTION_DESC_MIN_SIZE;
  bad_desc.message = 1;
  bad_desc.callback = nullptr;
  wy_app_message_subscription bad_subscription = 0;
  WY_TEST_CHECK_EQ(wy_app_message_subscribe(app, &bad_desc, &bad_subscription),
                   WY_ERR_INVALID_ARGUMENT);
  bad_desc.callback = OnMessage;
  bad_desc.window = 999999;
  WY_TEST_CHECK_EQ(wy_app_message_subscribe(app, &bad_desc, &bad_subscription),
                   WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_app_message_subscribe(app, nullptr, &bad_subscription),
                   WY_ERR_INVALID_ARGUMENT);

  // The queue is ordered and a pump limit stops in the middle.
  WY_TEST_CHECK_EQ(wy_app_message_send(app, first, second, 500, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_message_send(app, first, second, 501, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 0, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 0);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 1, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1);
  WY_TEST_CHECK_EQ(second_any_log.calls.back().message, 500);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 1, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1);
  WY_TEST_CHECK_EQ(second_any_log.calls.back().message, 501);

  // A callback may enqueue more work; nested pumping is rejected.
  first_log.request_reentrant_pump = true;
  const wy_app_message_subscription reentrant_sub =
      Subscribe(app, first, WY_APP_MESSAGE_ANY, &first_log);
  first_log.forward_once = true;
  first_log.forward_target = first;
  first_log.forward_message = 601;
  WY_TEST_CHECK_EQ(wy_app_message_send(app, second, first, 600, &forty_two), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 8, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 2);
  WY_TEST_CHECK_EQ(first_log.reentrant_pump_status, WY_ERR_REENTRANT);
  WY_TEST_CHECK_EQ(first_log.Count(first, 600), 1);
  WY_TEST_CHECK_EQ(first_log.Count(first, 601), 1);
  first_log.request_reentrant_pump = false;
  (void)reentrant_sub;

  // Queued broadcast is not delivered to a window after it closes, and its
  // subscriptions are removed with the window.
  MessageLog closing_log;
  closing_log.app = app;
  const wy_app_message_subscription closing_sub = Subscribe(app, second, 700, &closing_log);
  WY_TEST_CHECK(closing_sub != 0);
  WY_TEST_CHECK_EQ(wy_app_message_broadcast(app, 0, 700, &forty_two), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, second), WY_OK);
  WY_TEST_CHECK_EQ(closing_log.calls.size(), static_cast<size_t>(0));
  WY_TEST_CHECK_EQ(wy_app_pump_messages(app, 16, &delivered), WY_OK);
  WY_TEST_CHECK(delivered >= 1);
  WY_TEST_CHECK_EQ(closing_log.calls.size(), static_cast<size_t>(0));
  WY_TEST_CHECK_EQ(second_any_log.Count(second, 700), 0);

  wy_status other_thread_status = WY_OK;
  std::thread worker([&]() {
    const wy_value value = MakeI64(1);
    other_thread_status = wy_app_message_send(app, first, first, 800, &value);
  });
  worker.join();
  WY_TEST_CHECK_EQ(other_thread_status, WY_ERR_WRONG_THREAD);
  std::thread pump_worker([&]() {
    uint32_t worker_delivered = 0;
    other_thread_status = wy_app_pump_messages(app, 1, &worker_delivered);
  });
  pump_worker.join();
  WY_TEST_CHECK_EQ(other_thread_status, WY_ERR_WRONG_THREAD);

  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, first), WY_OK);
  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

}  // namespace

int main() {
  TestWindowRegistryLifecycle();
  TestWindowNativeAssociation();
  TestPerWindowRouting();
  TestMessageBus();
  return wenyi_test::Failures() == 0 ? 0 : 1;
}
