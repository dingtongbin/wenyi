// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Typed C++17 wrappers for application routes, pages, async loaders, error
// boundaries, view state and the app/window router stacks in wenyi_app.h.

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "wenyi/client/app_component.hpp"
#include "wenyi/client/app_runtime.hpp"
#include "wenyi/client/app_window.hpp"
#include "wenyi/client/status.hpp"
#include "wenyi/client/types.hpp"
#include "wenyi/wenyi_app.h"

namespace wenyi::client {

enum class RouteCachePolicy : uint32_t {
  kNone = WY_APP_PAGE_CACHE_NONE,
  kRetain = WY_APP_PAGE_CACHE_RETAIN,
};

enum class RoutePresentation : uint32_t {
  kPage = WY_APP_ROUTE_PAGE,
  kModal = WY_APP_ROUTE_MODAL,
};

enum class PageLoadState : uint32_t {
  kIdle = WY_APP_PAGE_LOAD_IDLE,
  kLoading = WY_APP_PAGE_LOAD_LOADING,
  kReady = WY_APP_PAGE_LOAD_READY,
  kError = WY_APP_PAGE_LOAD_ERROR,
  kCanceled = WY_APP_PAGE_LOAD_CANCELED,
};

struct PageContext {
  wy_app* app = nullptr;
  PageId page = 0;
  RouteId route = 0;
  wy_component parent = 0;
  const wy_app_value* params = nullptr;
  uint32_t param_count = 0;
  AppWindowId window = 0;
  wy_context* scene_context = nullptr;

  Result<Value> param(uint64_t key) const {
    if (app == nullptr || page == 0) {
      return Result<Value>(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_value raw = wy_value_zero();
    const wy_status status = wy_app_page_get_param(app, page, key, &raw);
    if (status != WY_OK) {
      return Result<Value>(Status(status), detail::AppError(app, status, "wy_app_page_get_param"));
    }
    return Result<Value>(Value::adopt(raw));
  }
};

struct RouteDesc {
  RouteId id = 0;
  std::string path;
  std::string name;
  std::vector<FieldDesc> params;
  RouteCachePolicy cache_policy = RouteCachePolicy::kNone;
  RoutePresentation presentation = RoutePresentation::kPage;
  std::function<Result<wy_component>(const PageContext&)> build;
  std::function<Result<void>(const PageContext&)> enter;
  std::function<Result<void>(const PageContext&)> leave;
  std::function<Result<void>(const PageContext&)> can_leave;
  std::function<Result<void>(const PageContext&)> dispose;
};

struct RouteEntry {
  RouteId route = 0;
  std::vector<AppValue> params;
};

struct PageLoaderDesc {
  std::function<Result<void>(const PageContext&, PageLoadId)> start;
  std::function<void(const PageContext&, PageLoadId)> cancel;
  std::function<void(const PageContext&, PageLoadId, Status, const Value*)> complete;
};

struct PageErrorBoundaryDesc {
  std::function<Result<wy_component>(const PageContext&, Status, std::string_view)> fallback;
  uint32_t max_retries = 0;
};

struct PageLoadInfo {
  PageLoadState state = PageLoadState::kIdle;
  PageLoadId load = 0;
  uint32_t attempts = 0;
  Status status;
  bool has_value = false;
  Value value;
};

struct PageViewState {
  bool captured = false;
  bool has_focus = false;
  uint32_t scroll_count = 0;
  wy_component focus_component = 0;
  uint64_t focus_key = 0;
};

struct PageScrollState {
  bool resolved = false;
  wy_component component = 0;
  double offset = 0.0;
  double max_offset = 0.0;
  uint64_t key = 0;
  std::string name;
};

namespace detail {

inline PageContext MakePageContext(const wy_app_page_context* raw) {
  PageContext context;
  if (raw == nullptr) {
    return context;
  }
  context.app = raw->app;
  context.page = raw->page;
  context.route = raw->route;
  context.parent = raw->parent;
  context.params = raw->params;
  context.param_count = raw->param_count;
  context.window = raw->window;
  context.scene_context = raw->scene_context;
  return context;
}

inline std::vector<wy_app_value> MakeRouteValues(const std::vector<AppValue>& values) {
  std::vector<wy_app_value> result(values.size());
  for (size_t index = 0; index < values.size(); ++index) {
    result[index].key = values[index].key;
    result[index].value = values[index].value.raw();
  }
  return result;
}

inline wy_status WY_CALL RouteBuildThunk(void* user, const wy_app_page_context* context,
                                         wy_component* out_root) {
  auto* desc = static_cast<RouteDesc*>(user);
  if (desc == nullptr || context == nullptr || out_root == nullptr || !desc->build) {
    return WY_ERR_INVALID_STATE;
  }
  try {
    Result<wy_component> built = desc->build(MakePageContext(context));
    if (!built.ok()) {
      return built.status().code();
    }
    *out_root = built.value();
    return WY_OK;
  } catch (...) {
    return WY_ERR_INVALID_STATE;
  }
}

inline wy_status WY_CALL RouteEnterThunk(void* user, const wy_app_page_context* context) {
  auto* desc = static_cast<RouteDesc*>(user);
  if (desc == nullptr || context == nullptr || !desc->enter) {
    return WY_OK;
  }
  try {
    const Result<void> result = desc->enter(MakePageContext(context));
    return result.ok() ? WY_OK : result.status().code();
  } catch (...) {
    return WY_ERR_INVALID_STATE;
  }
}

inline wy_status WY_CALL RouteLeaveThunk(void* user, const wy_app_page_context* context) {
  auto* desc = static_cast<RouteDesc*>(user);
  if (desc == nullptr || context == nullptr || !desc->leave) {
    return WY_OK;
  }
  try {
    const Result<void> result = desc->leave(MakePageContext(context));
    return result.ok() ? WY_OK : result.status().code();
  } catch (...) {
    return WY_ERR_INVALID_STATE;
  }
}

inline wy_status WY_CALL RouteCanLeaveThunk(void* user, const wy_app_page_context* context) {
  auto* desc = static_cast<RouteDesc*>(user);
  if (desc == nullptr || context == nullptr || !desc->can_leave) {
    return WY_OK;
  }
  try {
    const Result<void> result = desc->can_leave(MakePageContext(context));
    return result.ok() ? WY_OK : result.status().code();
  } catch (...) {
    return WY_ERR_INVALID_STATE;
  }
}

inline wy_status WY_CALL RouteDisposeThunk(void* user, const wy_app_page_context* context) {
  auto* desc = static_cast<RouteDesc*>(user);
  if (desc == nullptr || context == nullptr || !desc->dispose) {
    return WY_OK;
  }
  try {
    const Result<void> result = desc->dispose(MakePageContext(context));
    return result.ok() ? WY_OK : result.status().code();
  } catch (...) {
    return WY_ERR_INVALID_STATE;
  }
}

inline wy_status WY_CALL LoaderStartThunk(void* user, const wy_app_page_context* context,
                                          wy_app_page_load load) {
  auto* desc = static_cast<PageLoaderDesc*>(user);
  if (desc == nullptr || context == nullptr || !desc->start) {
    return WY_ERR_INVALID_STATE;
  }
  try {
    const Result<void> result = desc->start(MakePageContext(context), load);
    return result.ok() ? WY_OK : result.status().code();
  } catch (...) {
    return WY_ERR_INVALID_STATE;
  }
}

inline void WY_CALL LoaderCancelThunk(void* user, const wy_app_page_context* context,
                                      wy_app_page_load load) {
  auto* desc = static_cast<PageLoaderDesc*>(user);
  if (desc == nullptr || context == nullptr || !desc->cancel) {
    return;
  }
  try {
    desc->cancel(MakePageContext(context), load);
  } catch (...) {
  }
}

inline void WY_CALL LoaderResultThunk(void* user, const wy_app_page_context* context,
                                      wy_app_page_load load, wy_status status,
                                      const wy_value* value) {
  auto* desc = static_cast<PageLoaderDesc*>(user);
  if (desc == nullptr || context == nullptr || !desc->complete) {
    return;
  }
  try {
    Value wrapped;
    const Value* typed = nullptr;
    if (value != nullptr) {
      wrapped = Value::borrowed(*value);
      typed = &wrapped;
    }
    desc->complete(MakePageContext(context), load, Status(status), typed);
  } catch (...) {
  }
}

inline wy_status WY_CALL PageFallbackThunk(void* user, const wy_app_page_context* context,
                                           wy_status status, wy_str message,
                                           wy_component* out_root) {
  auto* desc = static_cast<PageErrorBoundaryDesc*>(user);
  if (desc == nullptr || context == nullptr || out_root == nullptr || !desc->fallback) {
    return WY_ERR_INVALID_STATE;
  }
  try {
    const std::string_view text = message.data == nullptr || message.len == 0
                                      ? std::string_view()
                                      : std::string_view(message.data, message.len);
    Result<wy_component> built = desc->fallback(MakePageContext(context), Status(status), text);
    if (!built.ok()) {
      return built.status().code();
    }
    *out_root = built.value();
    return WY_OK;
  } catch (...) {
    return WY_ERR_INVALID_STATE;
  }
}

}  // namespace detail

class Page {
 public:
  Page() = default;

  PageId id() const { return id_; }
  bool valid() const { return app_ != nullptr && id_ != 0; }
  explicit operator bool() const { return valid(); }

  Result<wy_component> root() const;
  Result<RouteId> route() const;
  Result<Value> param(uint64_t key) const;
  Result<AppWindowId> window() const;
  Result<void> load_complete(PageLoadId load, Status status, const Value* value = nullptr);
  Result<PageLoadId> load_retry();
  Result<PageLoadInfo> load_state() const;
  Result<void> retry();
  Result<BoundaryInfo> boundary_info() const;
  Result<void> capture_view_state();
  Result<void> restore_view_state();
  Result<PageViewState> view_state() const;
  Result<PageScrollState> scroll_state(uint32_t index) const;

 private:
  friend class Router;
  friend class WindowRouter;
  Page(wy_app* app, PageId id) : app_(app), id_(id) {}

  wy_app* app_ = nullptr;
  PageId id_ = 0;
};

class Route {
 public:
  Route() = default;

  RouteId id() const { return id_; }
  bool valid() const { return app_ != nullptr && id_ != 0; }
  explicit operator bool() const { return valid(); }

  Result<void> unregister();
  Result<void> set_loader(const PageLoaderDesc& desc);
  Result<void> set_error_boundary(const PageErrorBoundaryDesc& desc);

 private:
  friend class Router;
  friend class WindowRouter;
  Route(wy_app* app, detail::CallbackArena arena, RouteId id)
      : app_(app), arena_(std::move(arena)), id_(id) {}

  wy_app* app_ = nullptr;
  detail::CallbackArena arena_;
  RouteId id_ = 0;
};

class Router {
 public:
  Router() = default;

  Result<Route> register_route(const RouteDesc& desc);
  Result<void> unregister_route(RouteId route);
  Result<void> navigate(RouteId route,
                        const std::vector<AppValue>& params = std::vector<AppValue>());
  Result<void> navigate_path(std::string_view path,
                             const std::vector<AppValue>& params = std::vector<AppValue>());
  Result<void> replace(RouteId route,
                       const std::vector<AppValue>& params = std::vector<AppValue>());
  Result<void> push_modal(RouteId route,
                          const std::vector<AppValue>& params = std::vector<AppValue>());
  Result<void> pop_modal();
  Result<void> back();
  Result<void> forward();
  Result<Page> current() const;
  Result<uint32_t> stack_size() const;
  Result<Page> stack_at(uint32_t index) const;
  Result<void> restore(const std::vector<RouteEntry>& entries, uint32_t active_index);

 private:
  friend class App;
  friend class WindowRouter;
  Router(wy_app* app, detail::CallbackArena arena) : app_(app), arena_(std::move(arena)) {}

  wy_app* app_ = nullptr;
  detail::CallbackArena arena_;
};

class WindowRouter {
 public:
  WindowRouter() = default;

  Result<Route> register_route(const RouteDesc& desc);
  Result<void> unregister_route(RouteId route);
  Result<void> navigate(RouteId route,
                        const std::vector<AppValue>& params = std::vector<AppValue>());
  Result<void> navigate_path(std::string_view path,
                             const std::vector<AppValue>& params = std::vector<AppValue>());
  Result<void> replace(RouteId route,
                       const std::vector<AppValue>& params = std::vector<AppValue>());
  Result<void> push_modal(RouteId route,
                          const std::vector<AppValue>& params = std::vector<AppValue>());
  Result<void> pop_modal();
  Result<void> back();
  Result<void> forward();
  Result<Page> current() const;
  Result<uint32_t> stack_size() const;
  Result<Page> stack_at(uint32_t index) const;
  Result<void> restore(const std::vector<RouteEntry>& entries, uint32_t active_index);

 private:
  friend class AppWindow;
  WindowRouter(wy_app* app, detail::CallbackArena arena, AppWindowId window)
      : app_(app), arena_(std::move(arena)), window_(window) {}

  wy_app* app_ = nullptr;
  detail::CallbackArena arena_;
  AppWindowId window_ = 0;
};

inline Router App::router() const { return Router(app_, arena_); }

inline WindowRouter AppWindow::router() const { return WindowRouter(app_, arena_, id_); }

inline Result<void> Route::unregister() {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_route_unregister(app_, id_);
  if (status == WY_OK || status == WY_ERR_INVALID_HANDLE) {
    id_ = 0;
  }
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_route_unregister");
  }
  return success();
}

inline Result<void> Route::set_loader(const PageLoaderDesc& desc) {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  if (!desc.start) {
    return Result<void>(Status(WY_ERR_INVALID_ARGUMENT));
  }
  auto* holder = new PageLoaderDesc(desc);
  wy_app_page_loader_desc raw{};
  raw.struct_size = WY_APP_PAGE_LOADER_DESC_MIN_SIZE;
  raw.start = &detail::LoaderStartThunk;
  raw.cancel = desc.cancel ? &detail::LoaderCancelThunk : nullptr;
  raw.complete = desc.complete ? &detail::LoaderResultThunk : nullptr;
  raw.user = holder;
  const wy_status status = wy_app_route_set_loader(app_, id_, &raw);
  if (status != WY_OK) {
    delete holder;
    return detail::FailVoid(app_, status, "wy_app_route_set_loader");
  }
  detail::RetainHolder(arena_, holder);
  return success();
}

inline Result<void> Route::set_error_boundary(const PageErrorBoundaryDesc& desc) {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  if (!desc.fallback) {
    return Result<void>(Status(WY_ERR_INVALID_ARGUMENT));
  }
  auto* holder = new PageErrorBoundaryDesc(desc);
  wy_app_page_error_boundary_desc raw{};
  raw.struct_size = WY_APP_PAGE_ERROR_BOUNDARY_DESC_MIN_SIZE;
  raw.fallback = &detail::PageFallbackThunk;
  raw.user = holder;
  raw.max_retries = desc.max_retries;
  const wy_status status = wy_app_route_set_error_boundary(app_, id_, &raw);
  if (status != WY_OK) {
    delete holder;
    return detail::FailVoid(app_, status, "wy_app_route_set_error_boundary");
  }
  detail::RetainHolder(arena_, holder);
  return success();
}

inline Result<Route> Router::register_route(const RouteDesc& desc) {
  if (app_ == nullptr) {
    return Result<Route>(Status(WY_ERR_INVALID_HANDLE));
  }
  if (!desc.build) {
    return Result<Route>(Status(WY_ERR_INVALID_ARGUMENT));
  }
  auto* holder = new RouteDesc(desc);
  wy_app_page_ops ops{};
  ops.struct_size = WY_APP_PAGE_OPS_MIN_SIZE;
  ops.build = &detail::RouteBuildThunk;
  ops.enter = desc.enter ? &detail::RouteEnterThunk : nullptr;
  ops.leave = desc.leave ? &detail::RouteLeaveThunk : nullptr;
  ops.can_leave = desc.can_leave ? &detail::RouteCanLeaveThunk : nullptr;
  ops.dispose = desc.dispose ? &detail::RouteDisposeThunk : nullptr;
  ops.user = holder;
  const std::vector<wy_store_field_desc> params = detail::MakeFieldDescs(desc.params);
  wy_app_route_desc raw{};
  raw.struct_size = WY_APP_ROUTE_DESC_MIN_SIZE;
  raw.id = desc.id;
  raw.path = borrowed(desc.path);
  raw.name = borrowed(desc.name);
  raw.params = params.empty() ? nullptr : params.data();
  raw.param_count = static_cast<uint32_t>(params.size());
  raw.ops = &ops;
  raw.cache_policy = static_cast<uint32_t>(desc.cache_policy);
  raw.presentation = static_cast<uint32_t>(desc.presentation);
  wy_app_route route = 0;
  const wy_status status = wy_app_route_register(app_, &raw, &route);
  if (status != WY_OK) {
    delete holder;
    return detail::Fail<Route>(app_, status, "wy_app_route_register");
  }
  detail::RetainHolder(arena_, holder);
  return Result<Route>(Route(app_, arena_, route));
}

inline Result<void> Router::unregister_route(RouteId route) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_route_unregister(app_, route);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_route_unregister");
  }
  return success();
}

inline Result<void> Router::navigate(RouteId route, const std::vector<AppValue>& params) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const std::vector<wy_app_value> raw = detail::MakeRouteValues(params);
  const wy_status status = wy_app_router_navigate(app_, route, raw.empty() ? nullptr : raw.data(),
                                                  static_cast<uint32_t>(raw.size()));
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_router_navigate");
  }
  return success();
}

inline Result<void> Router::navigate_path(std::string_view path,
                                          const std::vector<AppValue>& params) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const std::vector<wy_app_value> raw = detail::MakeRouteValues(params);
  const wy_status status = wy_app_router_navigate_path(
      app_, borrowed(path), raw.empty() ? nullptr : raw.data(), static_cast<uint32_t>(raw.size()));
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_router_navigate_path");
  }
  return success();
}

inline Result<void> Router::replace(RouteId route, const std::vector<AppValue>& params) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const std::vector<wy_app_value> raw = detail::MakeRouteValues(params);
  const wy_status status = wy_app_router_replace(app_, route, raw.empty() ? nullptr : raw.data(),
                                                 static_cast<uint32_t>(raw.size()));
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_router_replace");
  }
  return success();
}

inline Result<void> Router::push_modal(RouteId route, const std::vector<AppValue>& params) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const std::vector<wy_app_value> raw = detail::MakeRouteValues(params);
  const wy_status status = wy_app_router_push_modal(app_, route, raw.empty() ? nullptr : raw.data(),
                                                    static_cast<uint32_t>(raw.size()));
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_router_push_modal");
  }
  return success();
}

inline Result<void> Router::pop_modal() {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_router_pop_modal(app_);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_router_pop_modal");
  }
  return success();
}

inline Result<void> Router::back() {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_router_back(app_);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_router_back");
  }
  return success();
}

inline Result<void> Router::forward() {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_router_forward(app_);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_router_forward");
  }
  return success();
}

inline Result<Page> Router::current() const {
  if (app_ == nullptr) {
    return Result<Page>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_page page = 0;
  wy_app_route route = 0;
  const wy_status status = wy_app_router_current(app_, &page, &route);
  if (status != WY_OK) {
    return detail::Fail<Page>(app_, status, "wy_app_router_current");
  }
  return Result<Page>(Page(app_, page));
}

inline Result<uint32_t> Router::stack_size() const {
  if (app_ == nullptr) {
    return Result<uint32_t>(Status(WY_ERR_INVALID_HANDLE));
  }
  uint32_t size = 0;
  const wy_status status = wy_app_router_stack_size(app_, &size);
  if (status != WY_OK) {
    return detail::Fail<uint32_t>(app_, status, "wy_app_router_stack_size");
  }
  return Result<uint32_t>(size);
}

inline Result<Page> Router::stack_at(uint32_t index) const {
  if (app_ == nullptr) {
    return Result<Page>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_page page = 0;
  wy_app_route route = 0;
  const wy_status status = wy_app_router_stack_at(app_, index, &page, &route);
  if (status != WY_OK) {
    return detail::Fail<Page>(app_, status, "wy_app_router_stack_at");
  }
  return Result<Page>(Page(app_, page));
}

inline Result<void> Router::restore(const std::vector<RouteEntry>& entries, uint32_t active_index) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  std::vector<std::vector<wy_app_value>> params_storage(entries.size());
  for (size_t index = 0; index < entries.size(); ++index) {
    params_storage[index] = detail::MakeRouteValues(entries[index].params);
  }
  std::vector<wy_app_route_entry> raw(entries.size());
  for (size_t index = 0; index < entries.size(); ++index) {
    raw[index] = wy_app_route_entry{};
    raw[index].struct_size = WY_APP_ROUTE_ENTRY_MIN_SIZE;
    raw[index].route = entries[index].route;
    raw[index].params = params_storage[index].empty() ? nullptr : params_storage[index].data();
    raw[index].param_count = static_cast<uint32_t>(params_storage[index].size());
  }
  const wy_status status = wy_app_router_restore(app_, raw.empty() ? nullptr : raw.data(),
                                                 static_cast<uint32_t>(raw.size()), active_index);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_router_restore");
  }
  return success();
}

inline Result<Route> WindowRouter::register_route(const RouteDesc& desc) {
  return Router(app_, arena_).register_route(desc);
}

inline Result<void> WindowRouter::unregister_route(RouteId route) {
  return Router(app_, arena_).unregister_route(route);
}

inline Result<void> WindowRouter::navigate(RouteId route, const std::vector<AppValue>& params) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const std::vector<wy_app_value> raw = detail::MakeRouteValues(params);
  const wy_status status = wy_app_window_router_navigate(
      app_, window_, route, raw.empty() ? nullptr : raw.data(), static_cast<uint32_t>(raw.size()));
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_window_router_navigate");
  }
  return success();
}

inline Result<void> WindowRouter::navigate_path(std::string_view path,
                                                const std::vector<AppValue>& params) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const std::vector<wy_app_value> raw = detail::MakeRouteValues(params);
  const wy_status status = wy_app_window_router_navigate_path(app_, window_, borrowed(path),
                                                              raw.empty() ? nullptr : raw.data(),
                                                              static_cast<uint32_t>(raw.size()));
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_window_router_navigate_path");
  }
  return success();
}

inline Result<void> WindowRouter::replace(RouteId route, const std::vector<AppValue>& params) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const std::vector<wy_app_value> raw = detail::MakeRouteValues(params);
  const wy_status status = wy_app_window_router_replace(
      app_, window_, route, raw.empty() ? nullptr : raw.data(), static_cast<uint32_t>(raw.size()));
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_window_router_replace");
  }
  return success();
}

inline Result<void> WindowRouter::push_modal(RouteId route, const std::vector<AppValue>& params) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const std::vector<wy_app_value> raw = detail::MakeRouteValues(params);
  const wy_status status = wy_app_window_router_push_modal(
      app_, window_, route, raw.empty() ? nullptr : raw.data(), static_cast<uint32_t>(raw.size()));
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_window_router_push_modal");
  }
  return success();
}

inline Result<void> WindowRouter::pop_modal() {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_window_router_pop_modal(app_, window_);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_window_router_pop_modal");
  }
  return success();
}

inline Result<void> WindowRouter::back() {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_window_router_back(app_, window_);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_window_router_back");
  }
  return success();
}

inline Result<void> WindowRouter::forward() {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_window_router_forward(app_, window_);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_window_router_forward");
  }
  return success();
}

inline Result<Page> WindowRouter::current() const {
  if (app_ == nullptr) {
    return Result<Page>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_page page = 0;
  wy_app_route route = 0;
  const wy_status status = wy_app_window_router_current(app_, window_, &page, &route);
  if (status != WY_OK) {
    return detail::Fail<Page>(app_, status, "wy_app_window_router_current");
  }
  return Result<Page>(Page(app_, page));
}

inline Result<uint32_t> WindowRouter::stack_size() const {
  if (app_ == nullptr) {
    return Result<uint32_t>(Status(WY_ERR_INVALID_HANDLE));
  }
  uint32_t size = 0;
  const wy_status status = wy_app_window_router_stack_size(app_, window_, &size);
  if (status != WY_OK) {
    return detail::Fail<uint32_t>(app_, status, "wy_app_window_router_stack_size");
  }
  return Result<uint32_t>(size);
}

inline Result<Page> WindowRouter::stack_at(uint32_t index) const {
  if (app_ == nullptr) {
    return Result<Page>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_page page = 0;
  wy_app_route route = 0;
  const wy_status status = wy_app_window_router_stack_at(app_, window_, index, &page, &route);
  if (status != WY_OK) {
    return detail::Fail<Page>(app_, status, "wy_app_window_router_stack_at");
  }
  return Result<Page>(Page(app_, page));
}

inline Result<void> WindowRouter::restore(const std::vector<RouteEntry>& entries,
                                          uint32_t active_index) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  std::vector<std::vector<wy_app_value>> params_storage(entries.size());
  for (size_t index = 0; index < entries.size(); ++index) {
    params_storage[index] = detail::MakeRouteValues(entries[index].params);
  }
  std::vector<wy_app_route_entry> raw(entries.size());
  for (size_t index = 0; index < entries.size(); ++index) {
    raw[index] = wy_app_route_entry{};
    raw[index].struct_size = WY_APP_ROUTE_ENTRY_MIN_SIZE;
    raw[index].route = entries[index].route;
    raw[index].params = params_storage[index].empty() ? nullptr : params_storage[index].data();
    raw[index].param_count = static_cast<uint32_t>(params_storage[index].size());
  }
  const wy_status status =
      wy_app_window_router_restore(app_, window_, raw.empty() ? nullptr : raw.data(),
                                   static_cast<uint32_t>(raw.size()), active_index);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_window_router_restore");
  }
  return success();
}

inline Result<wy_component> Page::root() const {
  if (app_ == nullptr || id_ == 0) {
    return Result<wy_component>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_component handle = 0;
  const wy_status status = wy_app_page_get_root(app_, id_, &handle);
  if (status != WY_OK) {
    return detail::Fail<wy_component>(app_, status, "wy_app_page_get_root");
  }
  return Result<wy_component>(handle);
}

inline Result<RouteId> Page::route() const {
  if (app_ == nullptr || id_ == 0) {
    return Result<RouteId>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_route route = 0;
  const wy_status status = wy_app_page_get_route(app_, id_, &route);
  if (status != WY_OK) {
    return detail::Fail<RouteId>(app_, status, "wy_app_page_get_route");
  }
  return Result<RouteId>(route);
}

inline Result<Value> Page::param(uint64_t key) const {
  if (app_ == nullptr || id_ == 0) {
    return Result<Value>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_value raw = wy_value_zero();
  const wy_status status = wy_app_page_get_param(app_, id_, key, &raw);
  if (status != WY_OK) {
    return detail::Fail<Value>(app_, status, "wy_app_page_get_param");
  }
  return Result<Value>(Value::adopt(raw));
}

inline Result<AppWindowId> Page::window() const {
  if (app_ == nullptr || id_ == 0) {
    return Result<AppWindowId>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_window window = 0;
  const wy_status status = wy_app_page_get_window(app_, id_, &window);
  if (status != WY_OK) {
    return detail::Fail<AppWindowId>(app_, status, "wy_app_page_get_window");
  }
  return Result<AppWindowId>(window);
}

inline Result<void> Page::load_complete(PageLoadId load, Status status, const Value* value) {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status result = wy_app_page_load_complete(app_, load, status.code(),
                                                     value == nullptr ? nullptr : &value->raw());
  if (result != WY_OK) {
    return detail::FailVoid(app_, result, "wy_app_page_load_complete");
  }
  return success();
}

inline Result<PageLoadId> Page::load_retry() {
  if (app_ == nullptr || id_ == 0) {
    return Result<PageLoadId>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_page_load load = 0;
  const wy_status status = wy_app_page_load_retry(app_, id_, &load);
  if (status != WY_OK) {
    return detail::Fail<PageLoadId>(app_, status, "wy_app_page_load_retry");
  }
  return Result<PageLoadId>(load);
}

inline Result<PageLoadInfo> Page::load_state() const {
  if (app_ == nullptr || id_ == 0) {
    return Result<PageLoadInfo>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_page_load_info raw{};
  raw.struct_size = WY_APP_PAGE_LOAD_INFO_MIN_SIZE;
  const wy_status status = wy_app_page_get_load_state(app_, id_, &raw);
  if (status != WY_OK) {
    return detail::Fail<PageLoadInfo>(app_, status, "wy_app_page_get_load_state");
  }
  PageLoadInfo info;
  switch (raw.state) {
    case WY_APP_PAGE_LOAD_LOADING:
      info.state = PageLoadState::kLoading;
      break;
    case WY_APP_PAGE_LOAD_READY:
      info.state = PageLoadState::kReady;
      break;
    case WY_APP_PAGE_LOAD_ERROR:
      info.state = PageLoadState::kError;
      break;
    case WY_APP_PAGE_LOAD_CANCELED:
      info.state = PageLoadState::kCanceled;
      break;
    default:
      info.state = PageLoadState::kIdle;
      break;
  }
  info.load = raw.load;
  info.attempts = raw.attempts;
  info.status = Status(raw.status);
  info.has_value = raw.value.kind != WY_VALUE_NONE;
  if (info.has_value) {
    info.value = Value::adopt(raw.value);
  }
  return Result<PageLoadInfo>(std::move(info));
}

inline Result<void> Page::retry() {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_page_retry(app_, id_);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_page_retry");
  }
  return success();
}

inline Result<BoundaryInfo> Page::boundary_info() const {
  if (app_ == nullptr || id_ == 0) {
    return Result<BoundaryInfo>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_boundary_info raw{};
  raw.struct_size = WY_APP_BOUNDARY_INFO_MIN_SIZE;
  const wy_status status = wy_app_page_get_boundary_info(app_, id_, &raw);
  if (status != WY_OK) {
    return detail::Fail<BoundaryInfo>(app_, status, "wy_app_page_get_boundary_info");
  }
  BoundaryInfo info;
  info.configured = raw.configured != 0;
  info.fallback_active = raw.fallback_active != 0;
  info.retry_count = raw.retry_count;
  info.error_status = Status(raw.error_status);
  info.error_origin = raw.error_origin;
  info.fallback_builds = raw.fallback_builds;
  return Result<BoundaryInfo>(info);
}

inline Result<void> Page::capture_view_state() {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_page_capture_view_state(app_, id_);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_page_capture_view_state");
  }
  return success();
}

inline Result<void> Page::restore_view_state() {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_page_restore_view_state(app_, id_);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_page_restore_view_state");
  }
  return success();
}

inline Result<PageViewState> Page::view_state() const {
  if (app_ == nullptr || id_ == 0) {
    return Result<PageViewState>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_page_view_state raw{};
  raw.struct_size = WY_APP_PAGE_VIEW_STATE_MIN_SIZE;
  const wy_status status = wy_app_page_get_view_state(app_, id_, &raw);
  if (status != WY_OK) {
    return detail::Fail<PageViewState>(app_, status, "wy_app_page_get_view_state");
  }
  PageViewState state;
  state.captured = raw.captured != 0;
  state.has_focus = raw.has_focus != 0;
  state.scroll_count = raw.scroll_count;
  state.focus_component = raw.focus_component;
  state.focus_key = raw.focus_key;
  return Result<PageViewState>(state);
}

inline Result<PageScrollState> Page::scroll_state(uint32_t index) const {
  if (app_ == nullptr || id_ == 0) {
    return Result<PageScrollState>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_page_scroll_state raw{};
  raw.struct_size = WY_APP_PAGE_SCROLL_STATE_MIN_SIZE;
  const wy_status status = wy_app_page_get_scroll_state(app_, id_, index, &raw);
  if (status != WY_OK) {
    return detail::Fail<PageScrollState>(app_, status, "wy_app_page_get_scroll_state");
  }
  PageScrollState state;
  state.resolved = raw.resolved != 0;
  state.component = raw.component;
  state.offset = raw.offset;
  state.max_offset = raw.max_offset;
  state.key = raw.key;
  state.name = to_string(raw.name);
  return Result<PageScrollState>(state);
}

}  // namespace wenyi::client
