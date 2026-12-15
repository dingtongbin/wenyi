// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Typed C++17 wrappers for the application component model in wenyi_app.h:
// definitions, instances, props/state, slots, effects, error handlers,
// error boundaries, context, keyed child reconciliation and lifecycle errors.
//
// Definitions, instances and routes are borrowed runtime handles owned by the
// App; methods explicitly unregister or destroy them. Callback storage is
// retained by the App wrapper until its destruction so the runtime never holds
// a dangling user pointer.

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "wenyi/client/app_runtime.hpp"
#include "wenyi/client/status.hpp"
#include "wenyi/client/types.hpp"
#include "wenyi/wenyi_app.h"

namespace wenyi::client {

enum class ComponentUpdatePolicy : uint32_t {
  kBindOnly = WY_APP_COMPONENT_UPDATE_BIND_ONLY,
  kRebuild = WY_APP_COMPONENT_UPDATE_REBUILD,
  kManual = WY_APP_COMPONENT_UPDATE_MANUAL,
};

enum class EffectPhase : uint32_t {
  kRun = WY_APP_EFFECT_RUN,
  kCleanup = WY_APP_EFFECT_CLEANUP,
};

struct SlotDef {
  uint64_t key = 0;
  std::string name;
  bool required = false;
};

struct ComponentBuildContext {
  wy_app* app = nullptr;
  ComponentInstanceId instance = 0;
  wy_component parent = 0;
  wy_context* scene_context = nullptr;
};

struct AppValue {
  uint64_t key = 0;
  Value value;
};

struct ComponentDefDesc {
  ComponentDefId id = 0;
  std::string name;
  std::vector<FieldDesc> props;
  std::vector<FieldDesc> state;
  std::vector<SlotDef> slots;
  ComponentUpdatePolicy update_policy = ComponentUpdatePolicy::kBindOnly;
  std::function<Result<wy_component>(const ComponentBuildContext&)> build;
};

struct ComponentInstanceDesc {
  ComponentDefId definition = 0;
  wy_component parent = 0;
  uint64_t key = 0;
  uint64_t owner = 0;
  std::vector<AppValue> props;
  ComponentInstanceId parent_instance = 0;
  wy_context* scene_context = nullptr;
};

struct KeyedChildDesc {
  ComponentDefId definition = 0;
  uint64_t key = 0;
  std::vector<AppValue> props;
};

struct ComponentErrorBoundaryDesc {
  std::function<Result<wy_component>(const ComponentBuildContext&, Status, std::string_view)>
      fallback;
  uint32_t max_retries = 0;
};

struct BoundaryInfo {
  bool configured = false;
  bool fallback_active = false;
  uint32_t retry_count = 0;
  Status error_status;
  uint64_t error_origin = 0;
  uint64_t fallback_builds = 0;
};

class ComponentDefinition {
 public:
  ComponentDefinition() = default;

  ComponentDefId id() const { return id_; }
  bool valid() const { return app_ != nullptr && id_ != 0; }
  explicit operator bool() const { return valid(); }

  Result<void> unregister();
  Result<void> require_context(const std::vector<FieldDesc>& fields);

 private:
  friend class ComponentModel;
  ComponentDefinition(wy_app* app, ComponentDefId id) : app_(app), id_(id) {}

  wy_app* app_ = nullptr;
  ComponentDefId id_ = 0;
};

class ComponentInstance;

namespace detail {

inline std::vector<wy_store_field_desc> MakeFieldDescs(const std::vector<FieldDesc>& fields) {
  std::vector<wy_store_field_desc> result(fields.size());
  for (size_t index = 0; index < fields.size(); ++index) {
    result[index] = wy_store_field_desc{};
    result[index].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
    result[index].value_kind = fields[index].value_kind;
    result[index].flags = fields[index].flags;
    result[index].key = fields[index].key;
    result[index].name = borrowed(fields[index].name);
  }
  return result;
}

inline std::vector<wy_app_value> MakeAppValues(const std::vector<AppValue>& values) {
  std::vector<wy_app_value> result(values.size());
  for (size_t index = 0; index < values.size(); ++index) {
    result[index].key = values[index].key;
    result[index].value = values[index].value.raw();
  }
  return result;
}

inline wy_status WY_CALL ComponentBuildThunk(void* user,
                                             const wy_app_component_build_context* context,
                                             wy_component* out_root) {
  auto* desc = static_cast<ComponentDefDesc*>(user);
  if (desc == nullptr || context == nullptr || out_root == nullptr || !desc->build) {
    return WY_ERR_INVALID_STATE;
  }
  try {
    ComponentBuildContext typed;
    typed.app = context->app;
    typed.instance = context->instance;
    typed.parent = context->parent;
    typed.scene_context = context->scene_context;
    Result<wy_component> built = desc->build(typed);
    if (!built.ok()) {
      return built.status().code();
    }
    *out_root = built.value();
    return WY_OK;
  } catch (...) {
    return WY_ERR_INVALID_STATE;
  }
}

using EffectCallback =
    std::function<Status(ComponentInstanceId, EffectPhase, EffectId)>;
using ComponentErrorCallback =
    std::function<void(ComponentInstanceId, Status, std::string_view)>;

inline wy_status WY_CALL ComponentEffectThunk(void* user,
                                              wy_app_component_instance instance,
                                              uint32_t phase, wy_app_effect effect) {
  auto* callback = static_cast<EffectCallback*>(user);
  if (callback == nullptr || !*callback) {
    return WY_OK;
  }
  try {
    const EffectPhase typed =
        phase == WY_APP_EFFECT_CLEANUP ? EffectPhase::kCleanup : EffectPhase::kRun;
    return (*callback)(instance, typed, effect).code();
  } catch (...) {
    return WY_ERR_INVALID_STATE;
  }
}

inline void WY_CALL ComponentErrorThunk(void* user, wy_app_component_instance instance,
                                        wy_status status, wy_str message) {
  auto* callback = static_cast<ComponentErrorCallback*>(user);
  if (callback == nullptr || !*callback) {
    return;
  }
  try {
    const std::string_view text =
        message.data == nullptr || message.len == 0
            ? std::string_view()
            : std::string_view(message.data, message.len);
    (*callback)(instance, Status(status), text);
  } catch (...) {
  }
}

inline wy_status WY_CALL ComponentFallbackThunk(void* user,
                                                const wy_app_component_build_context* context,
                                                wy_status status, wy_str message,
                                                wy_component* out_root) {
  auto* desc = static_cast<ComponentErrorBoundaryDesc*>(user);
  if (desc == nullptr || context == nullptr || out_root == nullptr || !desc->fallback) {
    return WY_ERR_INVALID_STATE;
  }
  try {
    ComponentBuildContext typed;
    typed.app = context->app;
    typed.instance = context->instance;
    typed.parent = context->parent;
    typed.scene_context = context->scene_context;
    const std::string_view text =
        message.data == nullptr || message.len == 0
            ? std::string_view()
            : std::string_view(message.data, message.len);
    Result<wy_component> built = desc->fallback(typed, Status(status), text);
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

class ComponentInstance {
 public:
  ComponentInstance() = default;

  ComponentInstanceId id() const { return id_; }
  bool valid() const { return app_ != nullptr && id_ != 0; }
  explicit operator bool() const { return valid(); }

  Result<void> destroy();
  Result<void> set_props(const std::vector<AppValue>& props);
  Result<Value> get_prop(uint64_t key) const;
  Result<std::vector<AppValue>> get_props() const;
  Result<void> set_key(uint64_t key);
  Result<ComponentInstance> find_child(uint64_t key) const;
  Result<Value> get_state(uint64_t key) const;
  Result<void> set_state(uint64_t key, const Value& value);
  Result<void> request_rebuild();
  Result<wy_component> root() const;
  Result<void> slot_attach(uint64_t slot_key, wy_component native_component);
  Result<wy_component> slot_get(uint64_t slot_key) const;
  Result<void> slot_detach(uint64_t slot_key);
  Result<EffectId> add_effect(
      const std::vector<uint64_t>& dependencies,
      std::function<Status(ComponentInstanceId, EffectPhase, EffectId)> callback);
  Result<void> remove_effect(EffectId effect);
  Result<uint32_t> run_effects();
  Result<void> set_error_handler(
      std::function<void(ComponentInstanceId, Status, std::string_view)> handler);
  Error error() const;
  Result<void> set_error_boundary(const ComponentErrorBoundaryDesc& desc);
  Result<void> retry();
  Result<BoundaryInfo> boundary_info() const;
  Result<void> set_context(uint64_t key, const Value& value);
  Result<Value> get_context(uint64_t key) const;
  Result<void> reconcile_children(const std::vector<KeyedChildDesc>& children);

 private:
  friend class ComponentModel;
  ComponentInstance(wy_app* app, detail::CallbackArena arena, ComponentInstanceId id)
      : app_(app), arena_(std::move(arena)), id_(id) {}

  wy_app* app_ = nullptr;
  detail::CallbackArena arena_;
  ComponentInstanceId id_ = 0;
};

class ComponentModel {
 public:
  ComponentModel() = default;

  Result<ComponentDefinition> register_definition(const ComponentDefDesc& desc);
  Result<void> unregister_definition(ComponentDefId definition);
  Result<ComponentInstance> create_instance(const ComponentInstanceDesc& desc);
  Result<void> destroy_instance(ComponentInstanceId instance);
  Result<ComponentInstance> find_instance(ComponentInstanceId parent, uint64_t key) const;

 private:
  friend class App;
  ComponentModel(wy_app* app, detail::CallbackArena arena)
      : app_(app), arena_(std::move(arena)) {}

  wy_app* app_ = nullptr;
  detail::CallbackArena arena_;
};

inline ComponentModel App::components() const { return ComponentModel(app_, arena_); }

inline Result<void> ComponentDefinition::unregister() {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_component_def_unregister(app_, id_);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_component_def_unregister");
  }
  id_ = 0;
  return success();
}

inline Result<void> ComponentDefinition::require_context(const std::vector<FieldDesc>& fields) {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const std::vector<wy_store_field_desc> raw_fields = detail::MakeFieldDescs(fields);
  const wy_status status = wy_app_component_def_require_context(
      app_, id_, raw_fields.empty() ? nullptr : raw_fields.data(),
      static_cast<uint32_t>(raw_fields.size()));
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_component_def_require_context");
  }
  return success();
}

inline Result<void> ComponentInstance::destroy() {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_component_destroy(app_, id_);
  if (status == WY_OK || status == WY_ERR_INVALID_HANDLE) {
    id_ = 0;
  }
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_component_destroy");
  }
  return success();
}

inline Result<void> ComponentInstance::set_props(const std::vector<AppValue>& props) {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const std::vector<wy_app_value> raw = detail::MakeAppValues(props);
  const wy_status status = wy_app_component_set_props(
      app_, id_, raw.empty() ? nullptr : raw.data(), static_cast<uint32_t>(raw.size()));
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_component_set_props");
  }
  return success();
}

inline Result<Value> ComponentInstance::get_prop(uint64_t key) const {
  if (app_ == nullptr || id_ == 0) {
    return Result<Value>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_value raw = wy_value_zero();
  const wy_status status = wy_app_component_get_prop(app_, id_, key, &raw);
  if (status != WY_OK) {
    return detail::Fail<Value>(app_, status, "wy_app_component_get_prop");
  }
  return Result<Value>(Value::adopt(raw));
}

inline Result<std::vector<AppValue>> ComponentInstance::get_props() const {
  if (app_ == nullptr || id_ == 0) {
    return Result<std::vector<AppValue>>(Status(WY_ERR_INVALID_HANDLE));
  }
  uint32_t count = 0;
  wy_status status = wy_app_component_get_props(app_, id_, nullptr, 0, &count);
  if (status != WY_OK) {
    return detail::Fail<std::vector<AppValue>>(app_, status,
                                                "wy_app_component_get_props");
  }
  std::vector<wy_app_value> raw(count);
  for (auto& entry : raw) {
    entry = wy_app_value{};
    entry.value = wy_value_zero();
  }
  status = wy_app_component_get_props(app_, id_, raw.empty() ? nullptr : raw.data(),
                                      count, &count);
  if (status != WY_OK) {
    for (auto& entry : raw) {
      if (entry.value.kind == WY_VALUE_STR) {
        (void)wy_value_release(&entry.value);
      }
    }
    return detail::Fail<std::vector<AppValue>>(app_, status,
                                                "wy_app_component_get_props");
  }
  std::vector<AppValue> result;
  result.reserve(raw.size());
  for (auto& entry : raw) {
    AppValue item;
    item.key = entry.key;
    item.value = Value::adopt(entry.value);
    result.push_back(std::move(item));
  }
  return Result<std::vector<AppValue>>(std::move(result));
}

inline Result<void> ComponentInstance::set_key(uint64_t key) {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_component_set_key(app_, id_, key);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_component_set_key");
  }
  return success();
}

inline Result<ComponentInstance> ComponentInstance::find_child(uint64_t key) const {
  if (app_ == nullptr || id_ == 0) {
    return Result<ComponentInstance>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_component_instance found = 0;
  const wy_status status = wy_app_component_find(app_, id_, key, &found);
  if (status != WY_OK) {
    return detail::Fail<ComponentInstance>(app_, status, "wy_app_component_find");
  }
  return Result<ComponentInstance>(ComponentInstance(app_, arena_, found));
}

inline Result<Value> ComponentInstance::get_state(uint64_t key) const {
  if (app_ == nullptr || id_ == 0) {
    return Result<Value>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_value raw = wy_value_zero();
  const wy_status status = wy_app_component_get_state(app_, id_, key, &raw);
  if (status != WY_OK) {
    return detail::Fail<Value>(app_, status, "wy_app_component_get_state");
  }
  return Result<Value>(Value::adopt(raw));
}

inline Result<void> ComponentInstance::set_state(uint64_t key, const Value& value) {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_value raw = value.raw();
  const wy_status status = wy_app_component_set_state(app_, id_, key, &raw);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_component_set_state");
  }
  return success();
}

inline Result<void> ComponentInstance::request_rebuild() {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_component_request_rebuild(app_, id_);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_component_request_rebuild");
  }
  return success();
}

inline Result<wy_component> ComponentInstance::root() const {
  if (app_ == nullptr || id_ == 0) {
    return Result<wy_component>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_component handle = 0;
  const wy_status status = wy_app_component_get_root(app_, id_, &handle);
  if (status != WY_OK) {
    return detail::Fail<wy_component>(app_, status, "wy_app_component_get_root");
  }
  return Result<wy_component>(handle);
}

inline Result<void> ComponentInstance::slot_attach(uint64_t slot_key,
                                                   wy_component native_component) {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status =
      wy_app_component_slot_attach(app_, id_, slot_key, native_component);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_component_slot_attach");
  }
  return success();
}

inline Result<wy_component> ComponentInstance::slot_get(uint64_t slot_key) const {
  if (app_ == nullptr || id_ == 0) {
    return Result<wy_component>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_component handle = 0;
  const wy_status status = wy_app_component_slot_get(app_, id_, slot_key, &handle);
  if (status != WY_OK) {
    return detail::Fail<wy_component>(app_, status, "wy_app_component_slot_get");
  }
  return Result<wy_component>(handle);
}

inline Result<void> ComponentInstance::slot_detach(uint64_t slot_key) {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_component_slot_detach(app_, id_, slot_key);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_component_slot_detach");
  }
  return success();
}

inline Result<EffectId> ComponentInstance::add_effect(
    const std::vector<uint64_t>& dependencies,
    std::function<Status(ComponentInstanceId, EffectPhase, EffectId)> callback) {
  if (app_ == nullptr || id_ == 0) {
    return Result<EffectId>(Status(WY_ERR_INVALID_HANDLE));
  }
  if (!callback) {
    return Result<EffectId>(Status(WY_ERR_INVALID_ARGUMENT));
  }
  auto* holder = new detail::EffectCallback(std::move(callback));
  wy_app_effect_desc raw{};
  raw.struct_size = WY_APP_EFFECT_DESC_MIN_SIZE;
  raw.dependencies = dependencies.empty() ? nullptr : dependencies.data();
  raw.dependency_count = static_cast<uint32_t>(dependencies.size());
  raw.callback = &detail::ComponentEffectThunk;
  raw.user = holder;
  wy_app_effect effect = 0;
  const wy_status status = wy_app_component_effect_add(app_, id_, &raw, &effect);
  if (status != WY_OK) {
    delete holder;
    return detail::Fail<EffectId>(app_, status, "wy_app_component_effect_add");
  }
  detail::RetainHolder(arena_, holder);
  return Result<EffectId>(effect);
}

inline Result<void> ComponentInstance::remove_effect(EffectId effect) {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_component_effect_remove(app_, id_, effect);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_component_effect_remove");
  }
  return success();
}

inline Result<uint32_t> ComponentInstance::run_effects() {
  if (app_ == nullptr || id_ == 0) {
    return Result<uint32_t>(Status(WY_ERR_INVALID_HANDLE));
  }
  uint32_t ran = 0;
  const wy_status status = wy_app_component_run_effects(app_, id_, &ran);
  if (status != WY_OK) {
    return detail::Fail<uint32_t>(app_, status, "wy_app_component_run_effects");
  }
  return Result<uint32_t>(ran);
}

inline Result<void> ComponentInstance::set_error_handler(
    std::function<void(ComponentInstanceId, Status, std::string_view)> handler) {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  if (!handler) {
    const wy_status status = wy_app_component_set_error_handler(app_, id_, nullptr, nullptr);
    if (status != WY_OK) {
      return detail::FailVoid(app_, status, "wy_app_component_set_error_handler");
    }
    return success();
  }
  auto* holder = new detail::ComponentErrorCallback(std::move(handler));
  const wy_status status =
      wy_app_component_set_error_handler(app_, id_, &detail::ComponentErrorThunk, holder);
  if (status != WY_OK) {
    delete holder;
    return detail::FailVoid(app_, status, "wy_app_component_set_error_handler");
  }
  detail::RetainHolder(arena_, holder);
  return success();
}

inline Error ComponentInstance::error() const {
  Error result;
  result.status = Status(WY_OK);
  if (app_ == nullptr || id_ == 0) {
    result = detail::MakeError(WY_ERR_INVALID_HANDLE, "wy_app_component_get_error");
    return result;
  }
  wy_error raw{};
  raw.struct_size = WY_ERROR_MIN_SIZE;
  const wy_status status = wy_app_component_get_error(app_, id_, &raw);
  if (status != WY_OK) {
    return detail::AppError(app_, status, "wy_app_component_get_error");
  }
  result.status = Status(raw.status);
  result.status_text = status_name(raw.status);
  result.domain = raw.domain;
  result.code = raw.code;
  result.severity = raw.severity;
  result.detail = raw.detail;
  result.message = to_string(raw.message);
  result.operation = to_string(raw.operation);
  return result;
}

inline Result<void> ComponentInstance::set_error_boundary(
    const ComponentErrorBoundaryDesc& desc) {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  if (!desc.fallback) {
    return Result<void>(Status(WY_ERR_INVALID_ARGUMENT));
  }
  auto* holder = new ComponentErrorBoundaryDesc(desc);
  wy_app_component_error_boundary_desc raw{};
  raw.struct_size = WY_APP_COMPONENT_ERROR_BOUNDARY_DESC_MIN_SIZE;
  raw.fallback = &detail::ComponentFallbackThunk;
  raw.user = holder;
  raw.max_retries = desc.max_retries;
  const wy_status status = wy_app_component_set_error_boundary(app_, id_, &raw);
  if (status != WY_OK) {
    delete holder;
    return detail::FailVoid(app_, status, "wy_app_component_set_error_boundary");
  }
  detail::RetainHolder(arena_, holder);
  return success();
}

inline Result<void> ComponentInstance::retry() {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_component_retry(app_, id_);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_component_retry");
  }
  return success();
}

inline Result<BoundaryInfo> ComponentInstance::boundary_info() const {
  if (app_ == nullptr || id_ == 0) {
    return Result<BoundaryInfo>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_boundary_info raw{};
  raw.struct_size = WY_APP_BOUNDARY_INFO_MIN_SIZE;
  const wy_status status = wy_app_component_get_boundary_info(app_, id_, &raw);
  if (status != WY_OK) {
    return detail::Fail<BoundaryInfo>(app_, status,
                                      "wy_app_component_get_boundary_info");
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

inline Result<void> ComponentInstance::set_context(uint64_t key, const Value& value) {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_value raw = value.raw();
  const wy_status status = wy_app_component_set_context(app_, id_, key, &raw);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_component_set_context");
  }
  return success();
}

inline Result<Value> ComponentInstance::get_context(uint64_t key) const {
  if (app_ == nullptr || id_ == 0) {
    return Result<Value>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_value raw = wy_value_zero();
  const wy_status status = wy_app_component_get_context(app_, id_, key, &raw);
  if (status != WY_OK) {
    return detail::Fail<Value>(app_, status, "wy_app_component_get_context");
  }
  return Result<Value>(Value::adopt(raw));
}

inline Result<void> ComponentInstance::reconcile_children(
    const std::vector<KeyedChildDesc>& children) {
  if (app_ == nullptr || id_ == 0) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  std::vector<std::vector<wy_app_value>> prop_storage(children.size());
  for (size_t index = 0; index < children.size(); ++index) {
    prop_storage[index] = detail::MakeAppValues(children[index].props);
  }
  std::vector<wy_app_component_child_desc> raw(children.size());
  for (size_t index = 0; index < children.size(); ++index) {
    raw[index] = wy_app_component_child_desc{};
    raw[index].struct_size = WY_APP_COMPONENT_CHILD_DESC_MIN_SIZE;
    raw[index].definition = children[index].definition;
    raw[index].key = children[index].key;
    raw[index].props = prop_storage[index].empty() ? nullptr : prop_storage[index].data();
    raw[index].prop_count = static_cast<uint32_t>(prop_storage[index].size());
  }
  const wy_status status = wy_app_component_reconcile_children(
      app_, id_, raw.empty() ? nullptr : raw.data(), static_cast<uint32_t>(raw.size()));
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_component_reconcile_children");
  }
  return success();
}

inline Result<ComponentDefinition> ComponentModel::register_definition(
    const ComponentDefDesc& desc) {
  if (app_ == nullptr) {
    return Result<ComponentDefinition>(Status(WY_ERR_INVALID_HANDLE));
  }
  if (!desc.build) {
    return Result<ComponentDefinition>(Status(WY_ERR_INVALID_ARGUMENT));
  }
  const std::vector<wy_store_field_desc> props = detail::MakeFieldDescs(desc.props);
  const std::vector<wy_store_field_desc> state = detail::MakeFieldDescs(desc.state);
  std::vector<wy_app_slot_def> slots(desc.slots.size());
  for (size_t index = 0; index < desc.slots.size(); ++index) {
    slots[index] = wy_app_slot_def{};
    slots[index].struct_size = WY_APP_SLOT_DEF_MIN_SIZE;
    slots[index].key = desc.slots[index].key;
    slots[index].name = borrowed(desc.slots[index].name);
    slots[index].required = desc.slots[index].required ? 1u : 0u;
  }
  auto* holder = new ComponentDefDesc(desc);
  wy_app_component_def_desc raw{};
  raw.struct_size = WY_APP_COMPONENT_DEF_DESC_MIN_SIZE;
  raw.id = desc.id;
  raw.name = borrowed(desc.name);
  raw.props = props.empty() ? nullptr : props.data();
  raw.prop_count = static_cast<uint32_t>(props.size());
  raw.state = state.empty() ? nullptr : state.data();
  raw.state_count = static_cast<uint32_t>(state.size());
  raw.slots = slots.empty() ? nullptr : slots.data();
  raw.slot_count = static_cast<uint32_t>(slots.size());
  raw.build = &detail::ComponentBuildThunk;
  raw.user = holder;
  raw.update_policy = static_cast<uint32_t>(desc.update_policy);
  wy_app_component_def definition = 0;
  const wy_status status = wy_app_component_def_register(app_, &raw, &definition);
  if (status != WY_OK) {
    delete holder;
    return detail::Fail<ComponentDefinition>(app_, status,
                                            "wy_app_component_def_register");
  }
  detail::RetainHolder(arena_, holder);
  return Result<ComponentDefinition>(ComponentDefinition(app_, definition));
}

inline Result<void> ComponentModel::unregister_definition(ComponentDefId definition) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_component_def_unregister(app_, definition);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_component_def_unregister");
  }
  return success();
}

inline Result<ComponentInstance> ComponentModel::create_instance(
    const ComponentInstanceDesc& desc) {
  if (app_ == nullptr) {
    return Result<ComponentInstance>(Status(WY_ERR_INVALID_HANDLE));
  }
  const std::vector<wy_app_value> props = detail::MakeAppValues(desc.props);
  wy_app_component_instance_desc raw{};
  raw.struct_size = WY_APP_COMPONENT_INSTANCE_DESC_MIN_SIZE;
  raw.definition = desc.definition;
  raw.parent = desc.parent;
  raw.key = desc.key;
  raw.owner = desc.owner;
  raw.props = props.empty() ? nullptr : props.data();
  raw.prop_count = static_cast<uint32_t>(props.size());
  raw.parent_instance = desc.parent_instance;
  raw.scene_context = desc.scene_context;
  wy_app_component_instance instance = 0;
  const wy_status status = wy_app_component_create(app_, &raw, &instance);
  if (status != WY_OK) {
    if (instance != 0) {
      (void)wy_app_component_destroy(app_, instance);
    }
    return detail::Fail<ComponentInstance>(app_, status, "wy_app_component_create");
  }
  return Result<ComponentInstance>(ComponentInstance(app_, arena_, instance));
}

inline Result<void> ComponentModel::destroy_instance(ComponentInstanceId instance) {
  if (app_ == nullptr) {
    return Result<void>(Status(WY_ERR_INVALID_HANDLE));
  }
  const wy_status status = wy_app_component_destroy(app_, instance);
  if (status != WY_OK) {
    return detail::FailVoid(app_, status, "wy_app_component_destroy");
  }
  return success();
}

inline Result<ComponentInstance> ComponentModel::find_instance(
    ComponentInstanceId parent, uint64_t key) const {
  if (app_ == nullptr) {
    return Result<ComponentInstance>(Status(WY_ERR_INVALID_HANDLE));
  }
  wy_app_component_instance found = 0;
  const wy_status status = wy_app_component_find(app_, parent, key, &found);
  if (status != WY_OK) {
    return detail::Fail<ComponentInstance>(app_, status, "wy_app_component_find");
  }
  return Result<ComponentInstance>(ComponentInstance(app_, arena_, found));
}

}  // namespace wenyi::client
