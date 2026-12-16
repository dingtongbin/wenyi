// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Application-runtime diagnostic snapshots and deterministic wait primitives.
// The snapshot reads the same Runtime graph that services the public C ABI; it
// never evaluates a selector, dispatches a message, runs a task, drains a
// transaction or mutates routing/store state.
#include "wenyi/wenyi_diagnostics.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "app/app_runtime_internal.h"
#include "core/component_runtime.h"
#include "core/internal.h"
#include "core/json_writer.h"

namespace wenyi {
namespace {

using app::Binding;
using app::ComponentDef;
using app::ComponentInstance;
using app::Effect;
using app::MessageRecordKind;
using app::Page;
using app::RequestRecord;
using app::RouteDef;
using app::Runtime;
using app::Selector;
using app::Slice;
using app::Task;
using app::Window;
using diag::AppendValueJson;
using diag::JsonWriter;
using diag::kSnapshotItemLimit;
using diag::kSnapshotSchemaVersion;

const char* RuntimeCategoryName(uint32_t category) {
  switch (category) {
    case WY_DIAG_RUNTIME_STORES:
      return "stores";
    case WY_DIAG_RUNTIME_SELECTORS:
      return "selectors";
    case WY_DIAG_RUNTIME_BINDINGS:
      return "bindings";
    case WY_DIAG_RUNTIME_COMPONENTS:
      return "components";
    case WY_DIAG_RUNTIME_PAGES:
      return "pages";
    case WY_DIAG_RUNTIME_ROUTER:
      return "router";
    case WY_DIAG_RUNTIME_WINDOWS:
      return "windows";
    case WY_DIAG_RUNTIME_MESSAGES:
      return "messages";
    case WY_DIAG_RUNTIME_TASKS:
      return "tasks";
    default:
      return "unknown";
  }
}

const char* ScopeName(uint32_t scope) {
  switch (scope) {
    case WY_STORE_SCOPE_APP:
      return "app";
    case WY_STORE_SCOPE_WINDOW:
      return "window";
    case WY_STORE_SCOPE_PAGE:
      return "page";
    case WY_STORE_SCOPE_COMPONENT:
      return "component";
    default:
      return "unknown";
  }
}

const char* CachePolicyName(uint32_t policy) {
  return policy == WY_APP_PAGE_CACHE_RETAIN ? "retain" : "none";
}

const char* PresentationName(uint32_t presentation) {
  return presentation == WY_APP_ROUTE_MODAL ? "modal" : "page";
}

const char* UpdatePolicyName(uint32_t policy) {
  switch (policy) {
    case WY_APP_COMPONENT_UPDATE_REBUILD:
      return "rebuild";
    case WY_APP_COMPONENT_UPDATE_MANUAL:
      return "manual";
    case WY_APP_COMPONENT_UPDATE_BIND_ONLY:
    default:
      return "bind_only";
  }
}

const char* MessageKindName(MessageRecordKind kind) {
  switch (kind) {
    case MessageRecordKind::kMessage:
      return "message";
    case MessageRecordKind::kRequest:
      return "request";
    case MessageRecordKind::kReply:
      return "reply";
  }
  return "unknown";
}

const char* MessageHistoryEventName(uint32_t event) {
  switch (static_cast<app::MessageHistoryEvent>(event)) {
    case app::MessageHistoryEvent::kSent:
      return "sent";
    case app::MessageHistoryEvent::kBroadcast:
      return "broadcast";
    case app::MessageHistoryEvent::kDelivered:
      return "delivered";
    case app::MessageHistoryEvent::kRequest:
      return "request";
    case app::MessageHistoryEvent::kRequestDelivered:
      return "request_delivered";
    case app::MessageHistoryEvent::kReply:
      return "reply";
    case app::MessageHistoryEvent::kCanceled:
      return "canceled";
    case app::MessageHistoryEvent::kCompletedError:
      return "completed_error";
  }
  return "unknown";
}

const char* TaskHistoryEventName(uint32_t event) {
  switch (static_cast<app::TaskHistoryEvent>(event)) {
    case app::TaskHistoryEvent::kPosted:
      return "posted";
    case app::TaskHistoryEvent::kStarted:
      return "started";
    case app::TaskHistoryEvent::kCompleted:
      return "completed";
    case app::TaskHistoryEvent::kCanceled:
      return "canceled";
  }
  return "unknown";
}

const char* LoadStateName(uint32_t state) {
  switch (state) {
    case WY_APP_PAGE_LOAD_IDLE:
      return "idle";
    case WY_APP_PAGE_LOAD_LOADING:
      return "loading";
    case WY_APP_PAGE_LOAD_READY:
      return "ready";
    case WY_APP_PAGE_LOAD_ERROR:
      return "error";
    case WY_APP_PAGE_LOAD_CANCELED:
      return "canceled";
    default:
      return "unknown";
  }
}

template <typename Map>
void FillSortedKeys(const Map& map, std::vector<uint64_t>& keys) {
  keys.clear();
  if (keys.capacity() < map.size()) {
    keys.reserve(map.size());
  }
  for (const auto& entry : map) {
    keys.push_back(entry.first);
  }
  std::sort(keys.begin(), keys.end());
}

void AppendAppHeader(JsonWriter& out, const Runtime& runtime) {
  out.Key("app");
  out.BeginObject();
  out.Key("abi_major");
  out.UInt(WY_VERSION_MAJOR);
  out.Key("abi_minor");
  out.UInt(WY_VERSION_MINOR);
  out.Key("abi_revision");
  out.UInt(WY_VERSION_PATCH);
  out.Key("alive");
  out.Bool(runtime.alive);
  out.Key("owner_thread_recorded");
  out.Bool(runtime.owner != std::thread::id());
  out.Key("last_status");
  out.Int(runtime.last_status);
  out.Key("last_status_name");
  out.String(StatusName(runtime.last_status));
  out.Key("last_operation");
  out.String(runtime.last_operation);
  out.Key("last_error");
  out.String(runtime.last_error);
  out.EndObject();
}

bool SelectorIsSensitive(const Runtime& runtime, const Selector& selector) {
  if (runtime.IsSensitive(WY_DIAG_SENSITIVE_SELECTOR, selector.id, 0)) {
    return true;
  }
  for (const app::Dependency& dependency : selector.dependencies) {
    if (runtime.IsSensitive(WY_DIAG_SENSITIVE_STORE_FIELD, dependency.slice, dependency.key)) {
      return true;
    }
  }
  return false;
}

bool BindingIsSensitive(const Runtime& runtime, const Binding& binding) {
  if (runtime.IsSensitive(WY_DIAG_SENSITIVE_BINDING, binding.id, 0)) {
    return true;
  }
  if (binding.source == WY_BINDING_SOURCE_SELECTOR) {
    const auto selector = runtime.selectors.find(binding.selector);
    return selector != runtime.selectors.end() && SelectorIsSensitive(runtime, selector->second);
  }
  return runtime.IsSensitive(WY_DIAG_SENSITIVE_STORE_FIELD, binding.slice, binding.key);
}

void AppendRedactedValue(JsonWriter& out, const wy_value& value, bool strict,
                         bool annotated_secret) {
  if (value.kind == WY_VALUE_NONE) {
    AppendValueJson(out, value);
    return;
  }
  if (annotated_secret) {
    diag::AppendRedactedValueJson(out, value, "secret");
  } else if (strict) {
    diag::AppendRedactedValueJson(out, value, "strict");
  } else {
    AppendValueJson(out, value);
  }
}

void BeginRuntimeDocument(JsonWriter& out, const Runtime& runtime, uint32_t category, bool strict) {
  out.BeginObject();
  out.Key("schema");
  out.String("wenyi.runtime.snapshot");
  out.Key("schema_version");
  out.UInt(kSnapshotSchemaVersion);
  out.Key("kind");
  out.String("runtime");
  out.Key("category");
  out.String(RuntimeCategoryName(category));
  out.Key("category_id");
  out.UInt(category);
  out.Key("available");
  out.Bool(true);
  out.Key("limits");
  out.BeginObject();
  out.Key("items");
  out.UInt(kSnapshotItemLimit);
  out.Key("text_bytes");
  out.UInt(diag::kSnapshotTextLimit);
  out.EndObject();
  out.Key("redaction");
  out.BeginObject();
  out.Key("mode");
  out.String(strict ? "strict" : "default");
  out.Key("annotated_secrets");
  out.String("redacted");
  out.Key("unannotated_values");
  out.String("application-authored");
  out.EndObject();
  AppendAppHeader(out, runtime);
  out.Key("data");
}

void EndDocument(JsonWriter& out) {
  out.Key("truncated");
  out.Bool(out.truncated());
  out.EndObject();
}

using FieldMap = std::unordered_map<uint64_t, app::Field>;

void AppendSchema(JsonWriter& out, const FieldMap& fields, std::vector<uint64_t>& keys) {
  out.BeginArray();
  FillSortedKeys(fields, keys);
  for (uint64_t key : keys) {
    const auto found = fields.find(key);
    if (found == fields.end()) {
      continue;
    }
    const app::Field& field = found->second;
    out.BeginObject();
    out.Key("key");
    out.UInt(field.key);
    out.Key("name");
    out.String(field.name);
    out.Key("kind");
    out.UInt(field.kind);
    out.Key("kind_name");
    out.String(diag::ValueKindName(field.kind));
    out.Key("flags");
    out.UInt(field.flags);
    out.EndObject();
  }
  out.EndArray();
}

void AppendValues(JsonWriter& out, const Runtime& runtime, bool strict,
                  const std::unordered_map<uint64_t, app::OwnedValue>& values,
                  const FieldMap* fields, uint32_t sensitivity_target, uint64_t id,
                  std::vector<uint64_t>& keys, bool all_sensitive = false) {
  out.BeginArray();
  FillSortedKeys(values, keys);
  for (uint64_t key : keys) {
    const auto found = values.find(key);
    if (found == values.end()) {
      continue;
    }
    out.BeginObject();
    out.Key("key");
    out.UInt(key);
    if (fields != nullptr) {
      const auto field = fields->find(key);
      out.Key("field");
      out.String(field == fields->end() ? "" : field->second.name);
    }
    out.Key("value");
    const bool secret = all_sensitive || runtime.IsSensitive(sensitivity_target, id, key);
    AppendRedactedValue(out, found->second.value, strict, secret);
    out.EndObject();
  }
  out.EndArray();
}

std::string SnapshotStores(const Runtime& runtime, bool strict) {
  JsonWriter out;
  BeginRuntimeDocument(out, runtime, WY_DIAG_RUNTIME_STORES, strict);
  out.BeginObject();
  out.Key("commit_sequence");
  out.UInt(runtime.commit_sequence);
  out.Key("transaction");
  out.BeginObject();
  out.Key("pending");
  out.Bool(runtime.in_transaction);
  out.Key("id");
  out.UInt(runtime.transaction_id);
  out.Key("notifying");
  out.Bool(runtime.notifying);
  out.Key("change_count");
  out.UInt(runtime.transaction_changes.size());
  out.Key("changes");
  out.BeginArray();
  for (const app::Change& change : runtime.transaction_changes) {
    out.BeginObject();
    out.Key("slice");
    out.UInt(change.slice);
    out.Key("key");
    out.UInt(change.key);
    out.Key("old_present");
    out.Bool(change.had_old);
    out.Key("old");
    AppendValueJson(out, change.old_value.value);
    out.Key("new_present");
    out.Bool(change.has_new);
    out.Key("new");
    AppendValueJson(out, change.new_value.value);
    out.EndObject();
  }
  out.EndArray();
  out.EndObject();
  out.Key("slice_count");
  out.UInt(runtime.slices.size());
  out.Key("slices");
  out.BeginArray();
  std::vector<uint64_t> slice_ids;
  FillSortedKeys(runtime.slices, slice_ids);
  std::vector<uint64_t> key_scratch;
  for (size_t index = 0; index < slice_ids.size() && index < kSnapshotItemLimit; ++index) {
    const Slice& slice = runtime.slices.at(slice_ids[index]);
    out.BeginObject();
    out.Key("id");
    out.UInt(slice.id);
    out.Key("name");
    out.String(slice.name);
    out.Key("scope");
    out.String(ScopeName(slice.scope));
    out.Key("scope_id");
    out.UInt(slice.scope);
    out.Key("owner");
    out.UInt(slice.owner);
    out.Key("flags");
    out.UInt(slice.flags);
    out.Key("version");
    out.UInt(slice.version);
    out.Key("field_count");
    out.UInt(slice.fields.size());
    out.Key("value_count");
    out.UInt(slice.values.size());
    out.Key("fields");
    AppendSchema(out, slice.fields, key_scratch);
    out.Key("values");
    AppendValues(out, runtime, strict, slice.values, &slice.fields, WY_DIAG_SENSITIVE_STORE_FIELD,
                 slice.id, key_scratch);
    out.EndObject();
  }
  if (slice_ids.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotSelectors(const Runtime& runtime, bool strict) {
  JsonWriter out;
  BeginRuntimeDocument(out, runtime, WY_DIAG_RUNTIME_SELECTORS, strict);
  out.BeginObject();
  out.Key("selectors");
  out.BeginArray();
  std::vector<uint64_t> selector_ids;
  FillSortedKeys(runtime.selectors, selector_ids);
  for (size_t index = 0; index < selector_ids.size() && index < kSnapshotItemLimit; ++index) {
    const Selector& selector = runtime.selectors.at(selector_ids[index]);
    out.BeginObject();
    out.Key("id");
    out.UInt(selector.id);
    out.Key("name");
    out.String(selector.name);
    out.Key("valid");
    out.Bool(selector.valid);
    out.Key("dirty");
    out.Bool(selector.dirty);
    out.Key("cache_state");
    out.String(selector.dirty ? "dirty" : "clean");
    out.Key("has_value");
    out.Bool(selector.has_value);
    const bool selector_sensitive = SelectorIsSensitive(runtime, selector);
    out.Key("value");
    AppendRedactedValue(out, selector.value.value, strict, selector_sensitive);
    out.Key("sensitive");
    out.Bool(selector_sensitive);
    out.Key("evaluations");
    out.UInt(selector.evaluations);
    out.Key("last_evaluation_sequence");
    out.UInt(selector.last_evaluation_sequence);
    out.Key("dependencies");
    out.BeginArray();
    for (const app::Dependency& dependency : selector.dependencies) {
      out.BeginObject();
      out.Key("slice");
      out.UInt(dependency.slice);
      out.Key("key");
      out.UInt(dependency.key);
      out.EndObject();
    }
    out.EndArray();
    out.Key("unavailable");
    out.BeginArray();
    out.BeginObject();
    out.Key("field");
    out.String("evaluation_duration_us");
    out.Key("reason");
    out.String("not-instrumented");
    out.EndObject();
    out.EndArray();
    out.EndObject();
  }
  if (selector_ids.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotBindings(const Runtime& runtime, bool strict) {
  JsonWriter out;
  BeginRuntimeDocument(out, runtime, WY_DIAG_RUNTIME_BINDINGS, strict);
  out.BeginObject();
  out.Key("bindings");
  out.BeginArray();
  std::vector<uint64_t> binding_ids;
  FillSortedKeys(runtime.bindings, binding_ids);
  for (size_t index = 0; index < binding_ids.size() && index < kSnapshotItemLimit; ++index) {
    const Binding& binding = runtime.bindings.at(binding_ids[index]);
    wy_metadata property = {};
    property.struct_size = sizeof(property);
    const bool has_property =
        wy_registry_get(WY_REGISTRY_PROPERTY, 0, binding.property, &property) == WY_OK;
    out.BeginObject();
    out.Key("id");
    out.UInt(binding.id);
    out.Key("source");
    out.String(binding.source == WY_BINDING_SOURCE_SELECTOR ? "selector" : "slice");
    out.Key("slice");
    out.UInt(binding.slice);
    out.Key("selector");
    out.UInt(binding.selector);
    out.Key("key");
    out.UInt(binding.key);
    out.Key("component");
    out.UInt(binding.component);
    out.Key("property");
    out.UInt(binding.property);
    out.Key("property_name");
    out.String(has_property && property.name.data != nullptr
                   ? std::string_view(property.name.data, property.name.len)
                   : std::string_view());
    out.Key("context");
    out.String(binding.context == runtime.context ? "app" : "window-scene");
    out.Key("has_applied");
    out.Bool(binding.has_applied);
    const bool binding_sensitive = BindingIsSensitive(runtime, binding);
    out.Key("last_applied_value");
    AppendRedactedValue(out, binding.applied.value, strict, binding_sensitive);
    out.Key("sensitive");
    out.Bool(binding_sensitive);
    out.Key("flags");
    out.UInt(binding.flags);
    out.EndObject();
  }
  if (binding_ids.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

void AppendEffect(JsonWriter& out, const Effect& effect) {
  out.BeginObject();
  out.Key("id");
  out.UInt(effect.id);
  out.Key("instance");
  out.UInt(effect.instance);
  out.Key("dirty");
  out.Bool(effect.dirty);
  out.Key("has_run");
  out.Bool(effect.has_run);
  out.Key("running");
  out.Bool(effect.running);
  out.Key("dependencies");
  out.BeginArray();
  for (uint64_t key : effect.dependencies) {
    out.UInt(key);
  }
  out.EndArray();
  out.EndObject();
}

std::string SnapshotComponents(const Runtime& runtime, bool strict) {
  JsonWriter out;
  BeginRuntimeDocument(out, runtime, WY_DIAG_RUNTIME_COMPONENTS, strict);
  out.BeginObject();
  out.Key("definitions");
  out.BeginArray();
  std::vector<uint64_t> def_ids;
  FillSortedKeys(runtime.component_defs, def_ids);
  std::vector<uint64_t> key_scratch;
  for (size_t index = 0; index < def_ids.size() && index < kSnapshotItemLimit; ++index) {
    const ComponentDef& definition = runtime.component_defs.at(def_ids[index]);
    out.BeginObject();
    out.Key("id");
    out.UInt(definition.id);
    out.Key("name");
    out.String(definition.name);
    out.Key("valid");
    out.Bool(definition.valid);
    out.Key("update_policy");
    out.String(UpdatePolicyName(definition.update_policy));
    out.Key("props");
    AppendSchema(out, definition.props.fields, key_scratch);
    out.Key("state");
    AppendSchema(out, definition.state.fields, key_scratch);
    out.Key("context");
    AppendSchema(out, definition.context.fields, key_scratch);
    out.Key("slots");
    out.BeginArray();
    FillSortedKeys(definition.slots, key_scratch);
    for (uint64_t key : key_scratch) {
      const auto slot_found = definition.slots.find(key);
      if (slot_found == definition.slots.end()) {
        continue;
      }
      const app::SlotDef& slot = slot_found->second;
      out.BeginObject();
      out.Key("key");
      out.UInt(slot.key);
      out.Key("name");
      out.String(slot.name);
      out.Key("required");
      out.Bool(slot.required);
      out.EndObject();
    }
    out.EndArray();
    out.EndObject();
  }
  if (def_ids.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.Key("instances");
  out.BeginArray();
  std::vector<uint64_t> instance_ids;
  FillSortedKeys(runtime.component_instances, instance_ids);
  for (size_t index = 0; index < instance_ids.size() && index < kSnapshotItemLimit; ++index) {
    const ComponentInstance& instance = runtime.component_instances.at(instance_ids[index]);
    const auto definition = runtime.component_defs.find(instance.definition);
    out.BeginObject();
    out.Key("id");
    out.UInt(instance.id);
    out.Key("definition");
    out.UInt(instance.definition);
    out.Key("definition_name");
    out.String(definition == runtime.component_defs.end() ? "" : definition->second.name);
    out.Key("key");
    out.UInt(instance.key);
    out.Key("owner");
    out.UInt(instance.owner);
    out.Key("parent_instance");
    out.UInt(instance.parent_instance);
    out.Key("parent_native");
    out.UInt(instance.parent_native);
    out.Key("root");
    out.UInt(instance.root);
    out.Key("destroyed");
    out.Bool(instance.destroyed);
    out.Key("building");
    out.Bool(instance.building);
    out.Key("running_effects");
    out.Bool(instance.running_effects);
    out.Key("effects_invalidated");
    out.Bool(instance.effects_invalidated);
    out.Key("error");
    out.BeginObject();
    out.Key("status");
    out.Int(instance.error_status);
    out.Key("message");
    out.String(instance.error_message);
    out.EndObject();
    out.Key("scene_context");
    out.String(instance.scene_context == nullptr
                   ? "none"
                   : (instance.scene_context == runtime.context ? "app" : "window-or-explicit"));
    out.Key("boundary");
    out.BeginObject();
    out.Key("configured");
    out.Bool(instance.boundary.configured);
    out.Key("fallback_active");
    out.Bool(instance.boundary.fallback_active);
    out.Key("retry_count");
    out.UInt(instance.boundary.retry_count);
    out.Key("fallback_builds");
    out.UInt(instance.boundary.fallback_builds);
    out.Key("error_status");
    out.Int(instance.boundary.error_status);
    out.Key("error_origin");
    out.UInt(instance.boundary.error_origin);
    out.Key("building_fallback");
    out.Bool(instance.boundary.building_fallback);
    out.Key("retrying");
    out.Bool(instance.boundary.retrying);
    out.EndObject();
    out.Key("props");
    AppendValues(
        out, runtime, strict, instance.props,
        definition == runtime.component_defs.end() ? nullptr : &definition->second.props.fields,
        WY_DIAG_SENSITIVE_COMPONENT_PROP, instance.id, key_scratch);
    out.Key("state");
    AppendValues(
        out, runtime, strict, instance.state,
        definition == runtime.component_defs.end() ? nullptr : &definition->second.state.fields,
        WY_DIAG_SENSITIVE_COMPONENT_STATE, instance.id, key_scratch);
    out.Key("context");
    AppendValues(
        out, runtime, strict, instance.context,
        definition == runtime.component_defs.end() ? nullptr : &definition->second.context.fields,
        WY_DIAG_SENSITIVE_COMPONENT_CONTEXT, instance.id, key_scratch);
    out.Key("slots");
    out.BeginArray();
    FillSortedKeys(instance.slots, key_scratch);
    for (uint64_t key : key_scratch) {
      const auto slot_found = instance.slots.find(key);
      if (slot_found == instance.slots.end()) {
        continue;
      }
      out.BeginObject();
      out.Key("key");
      out.UInt(key);
      out.Key("component");
      out.UInt(slot_found->second);
      out.EndObject();
    }
    out.EndArray();
    out.Key("effects");
    out.BeginArray();
    for (uint64_t effect_id : instance.effect_order) {
      const auto effect = instance.effects.find(effect_id);
      if (effect != instance.effects.end()) {
        AppendEffect(out, effect->second);
      }
    }
    out.EndArray();
    out.Key("children");
    out.BeginArray();
    for (uint64_t key : instance.child_order) {
      out.BeginObject();
      out.Key("key");
      out.UInt(key);
      out.EndObject();
    }
    out.EndArray();
    out.EndObject();
  }
  if (instance_ids.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotPages(Runtime& runtime, bool strict) {
  JsonWriter out;
  BeginRuntimeDocument(out, runtime, WY_DIAG_RUNTIME_PAGES, strict);
  out.BeginObject();
  out.Key("pages");
  out.BeginArray();
  std::vector<uint64_t> page_ids;
  FillSortedKeys(runtime.pages, page_ids);
  std::vector<uint64_t> key_scratch;
  for (size_t index = 0; index < page_ids.size() && index < kSnapshotItemLimit; ++index) {
    const Page& page = runtime.pages.at(page_ids[index]);
    const auto route = runtime.routes.find(page.route);
    out.BeginObject();
    out.Key("id");
    out.UInt(page.id);
    out.Key("route");
    out.UInt(page.route);
    out.Key("route_path");
    out.String(route == runtime.routes.end() ? "" : route->second.path);
    out.Key("route_name");
    out.String(route == runtime.routes.end() ? "" : route->second.name);
    out.Key("window");
    out.UInt(page.window);
    out.Key("active");
    out.Bool(page.active);
    out.Key("destroyed");
    out.Bool(page.destroyed);
    out.Key("root");
    out.UInt(page.root);
    out.Key("scene_context");
    out.String(page.scene_context == nullptr
                   ? "none"
                   : (page.scene_context == runtime.context ? "app" : "window"));
    out.Key("cache_policy");
    out.String(route == runtime.routes.end() ? "none"
                                             : CachePolicyName(route->second.cache_policy));
    out.Key("presentation");
    out.String(route == runtime.routes.end() ? "page"
                                             : PresentationName(route->second.presentation));
    out.Key("lifecycle");
    out.BeginObject();
    if (route != runtime.routes.end()) {
      out.Key("build");
      out.Bool(route->second.ops.build != nullptr);
      out.Key("enter");
      out.Bool(route->second.ops.enter != nullptr);
      out.Key("leave");
      out.Bool(route->second.ops.leave != nullptr);
      out.Key("can_leave");
      out.Bool(route->second.ops.can_leave != nullptr);
      out.Key("dispose");
      out.Bool(route->second.ops.dispose != nullptr);
    } else {
      out.Key("build");
      out.Bool(false);
      out.Key("enter");
      out.Bool(false);
      out.Key("leave");
      out.Bool(false);
      out.Key("can_leave");
      out.Bool(false);
      out.Key("dispose");
      out.Bool(false);
    }
    out.EndObject();
    out.Key("params");
    AppendValues(out, runtime, strict, page.params, nullptr, 0, page.id, key_scratch, strict);
    out.Key("focus");
    out.BeginObject();
    out.Key("available");
    out.Bool(true);
    out.Key("captured");
    out.Bool(page.view.captured);
    out.Key("has_focus");
    out.Bool(page.view.has_focus);
    out.Key("component");
    out.UInt(page.view.focus_component);
    out.Key("key");
    out.UInt(page.view.focus_key);
    out.EndObject();
    out.Key("scroll");
    out.BeginObject();
    out.Key("available");
    out.Bool(true);
    out.Key("captured");
    out.Bool(page.view.captured);
    out.Key("count");
    out.UInt(page.view.scroll.size());
    out.Key("entries");
    out.BeginArray();
    for (const app::PageScrollEntry& entry : page.view.scroll) {
      out.BeginObject();
      out.Key("key");
      out.UInt(entry.key);
      out.Key("name");
      out.String(entry.name);
      out.Key("component");
      out.UInt(entry.component);
      out.Key("resolved");
      out.Bool(entry.resolved);
      out.Key("offset");
      out.Double(entry.offset);
      out.Key("max_offset");
      out.Double(entry.max_offset);
      out.EndObject();
    }
    out.EndArray();
    out.EndObject();
    out.Key("loader");
    out.BeginObject();
    out.Key("configured");
    out.Bool(route != runtime.routes.end() && route->second.loader.configured);
    out.Key("state");
    out.String(LoadStateName(page.load.state));
    out.Key("state_id");
    out.UInt(page.load.state);
    out.Key("load");
    out.UInt(page.load.current_load);
    out.Key("attempts");
    out.UInt(page.load.attempts);
    out.Key("status");
    out.Int(page.load.status);
    out.Key("has_value");
    out.Bool(page.load.has_value);
    out.EndObject();
    out.Key("boundary");
    out.BeginObject();
    out.Key("configured");
    out.Bool(route != runtime.routes.end() && route->second.error_boundary.fallback != nullptr);
    out.Key("fallback_active");
    out.Bool(page.boundary.fallback_active);
    out.Key("retry_count");
    out.UInt(page.boundary.retry_count);
    out.Key("fallback_builds");
    out.UInt(page.boundary.fallback_builds);
    out.Key("error_status");
    out.Int(page.boundary.error_status);
    out.EndObject();
    std::vector<uint64_t> owned_task_ids;
    bool running_owned_task = false;
    {
      std::lock_guard<std::mutex> lock(runtime.task_mutex);
      for (const auto& entry : runtime.tasks) {
        if (entry.second.owner_page == page.id) {
          owned_task_ids.push_back(entry.first);
          if (entry.second.running) {
            running_owned_task = true;
          }
        }
      }
    }
    std::sort(owned_task_ids.begin(), owned_task_ids.end());
    out.Key("owned_tasks");
    out.BeginObject();
    out.Key("available");
    out.Bool(true);
    out.Key("count");
    out.UInt(owned_task_ids.size());
    out.Key("running");
    out.Bool(running_owned_task);
    out.Key("ids");
    out.BeginArray();
    for (uint64_t id : owned_task_ids) {
      out.UInt(id);
    }
    out.EndArray();
    out.EndObject();
    std::vector<uint64_t> owned_slices;
    for (const auto& entry : runtime.slices) {
      if (entry.second.scope == WY_STORE_SCOPE_PAGE && entry.second.owner == page.id) {
        owned_slices.push_back(entry.first);
      }
    }
    std::sort(owned_slices.begin(), owned_slices.end());
    out.Key("owned_slices");
    out.BeginObject();
    out.Key("available");
    out.Bool(true);
    out.Key("count");
    out.UInt(owned_slices.size());
    out.Key("ids");
    out.BeginArray();
    for (uint64_t id : owned_slices) {
      out.UInt(id);
    }
    out.EndArray();
    out.EndObject();
    out.EndObject();
  }
  if (page_ids.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

void AppendNavigationStack(JsonWriter& out, const Runtime& runtime, bool strict,
                           const app::NavigationStack& stack, std::vector<uint64_t>& keys) {
  out.BeginObject();
  out.Key("size");
  out.UInt(stack.pages.size());
  out.Key("index");
  out.UInt(stack.index);
  out.Key("back_depth");
  out.UInt(stack.index);
  out.Key("forward_count");
  out.UInt(stack.pages.size() > stack.index ? stack.pages.size() - stack.index - 1 : 0);
  out.Key("entries");
  out.BeginArray();
  for (size_t index = 0; index < stack.pages.size(); ++index) {
    const auto page = runtime.pages.find(stack.pages[index]);
    out.BeginObject();
    out.Key("page");
    out.UInt(stack.pages[index]);
    out.Key("active");
    out.Bool(index == stack.index);
    if (page != runtime.pages.end()) {
      const auto route = runtime.routes.find(page->second.route);
      out.Key("route");
      out.UInt(page->second.route);
      out.Key("route_path");
      out.String(route == runtime.routes.end() ? "" : route->second.path);
      out.Key("presentation");
      out.String(route == runtime.routes.end() ? "page"
                                               : PresentationName(route->second.presentation));
      out.Key("params");
      AppendValues(out, runtime, strict, page->second.params, nullptr, 0, page->second.id, keys,
                   strict);
    }
    out.EndObject();
  }
  out.EndArray();
  out.EndObject();
}

std::string SnapshotRouter(const Runtime& runtime, bool strict) {
  JsonWriter out;
  BeginRuntimeDocument(out, runtime, WY_DIAG_RUNTIME_ROUTER, strict);
  out.BeginObject();
  out.Key("navigating");
  out.Bool(runtime.navigating);
  out.Key("routes");
  out.BeginArray();
  std::vector<uint64_t> route_ids;
  FillSortedKeys(runtime.routes, route_ids);
  std::vector<uint64_t> key_scratch;
  for (size_t index = 0; index < route_ids.size() && index < kSnapshotItemLimit; ++index) {
    const RouteDef& route = runtime.routes.at(route_ids[index]);
    out.BeginObject();
    out.Key("id");
    out.UInt(route.id);
    out.Key("path");
    out.String(route.path);
    out.Key("name");
    out.String(route.name);
    out.Key("params");
    AppendSchema(out, route.params.fields, key_scratch);
    out.Key("cache_policy");
    out.String(CachePolicyName(route.cache_policy));
    out.Key("presentation");
    out.String(PresentationName(route.presentation));
    out.Key("guards");
    out.BeginObject();
    out.Key("can_leave");
    out.Bool(route.ops.can_leave != nullptr);
    out.EndObject();
    out.Key("ops");
    out.BeginObject();
    out.Key("build");
    out.Bool(route.ops.build != nullptr);
    out.Key("enter");
    out.Bool(route.ops.enter != nullptr);
    out.Key("leave");
    out.Bool(route.ops.leave != nullptr);
    out.Key("dispose");
    out.Bool(route.ops.dispose != nullptr);
    out.EndObject();
    out.EndObject();
  }
  if (route_ids.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.Key("app_stack");
  AppendNavigationStack(out, runtime, strict, runtime.app_navigation, key_scratch);
  out.Key("window_stacks");
  out.BeginArray();
  for (uint64_t window_id : runtime.window_order) {
    const auto window = runtime.windows.find(window_id);
    if (window == runtime.windows.end()) {
      continue;
    }
    out.BeginObject();
    out.Key("window");
    out.UInt(window_id);
    out.Key("stack");
    AppendNavigationStack(out, runtime, strict, window->second.navigation, key_scratch);
    out.EndObject();
  }
  out.EndArray();
  out.Key("modal_stack");
  out.BeginArray();
  for (uint64_t page_id : runtime.app_navigation.pages) {
    const auto page = runtime.pages.find(page_id);
    if (page == runtime.pages.end()) {
      continue;
    }
    const auto route = runtime.routes.find(page->second.route);
    if (route != runtime.routes.end() && route->second.presentation == WY_APP_ROUTE_MODAL) {
      out.UInt(page_id);
    }
  }
  for (uint64_t window_id : runtime.window_order) {
    const auto window = runtime.windows.find(window_id);
    if (window == runtime.windows.end()) {
      continue;
    }
    for (uint64_t page_id : window->second.navigation.pages) {
      const auto page = runtime.pages.find(page_id);
      if (page == runtime.pages.end()) {
        continue;
      }
      const auto route = runtime.routes.find(page->second.route);
      if (route != runtime.routes.end() && route->second.presentation == WY_APP_ROUTE_MODAL) {
        out.UInt(page_id);
      }
    }
  }
  out.EndArray();
  out.Key("window_targets");
  out.BeginArray();
  for (uint64_t window_id : runtime.window_order) {
    const auto window = runtime.windows.find(window_id);
    if (window == runtime.windows.end()) {
      continue;
    }
    out.BeginObject();
    out.Key("window");
    out.UInt(window_id);
    out.Key("stack_size");
    out.UInt(window->second.navigation.pages.size());
    out.EndObject();
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotWindows(const Runtime& runtime, bool strict) {
  JsonWriter out;
  BeginRuntimeDocument(out, runtime, WY_DIAG_RUNTIME_WINDOWS, strict);
  out.BeginObject();
  out.Key("windows");
  out.BeginArray();
  std::vector<uint64_t> window_ids;
  FillSortedKeys(runtime.windows, window_ids);
  for (size_t index = 0; index < window_ids.size() && index < kSnapshotItemLimit; ++index) {
    const Window& window = runtime.windows.at(window_ids[index]);
    uint32_t window_slices = 0;
    for (const auto& entry : runtime.slices) {
      if (entry.second.scope == WY_STORE_SCOPE_WINDOW && entry.second.owner == window.id) {
        ++window_slices;
      }
    }
    out.BeginObject();
    out.Key("id");
    out.UInt(window.id);
    out.Key("name");
    out.String(window.name);
    out.Key("parent");
    out.UInt(window.parent);
    out.Key("modal");
    out.Bool(window.modal != 0);
    out.Key("state");
    out.UInt(window.state);
    out.Key("state_name");
    out.String(window.state == WY_APP_WINDOW_STATE_CLOSE_REQUESTED ? "close_requested" : "open");
    out.Key("focused");
    out.Bool(window.focused);
    out.Key("native_attached");
    out.Bool(window.native != nullptr);
    out.Key("focus_requests");
    out.UInt(window.focus_requests);
    out.Key("close_requests");
    out.UInt(window.close_requests);
    out.Key("native_parent_forwards");
    out.UInt(window.native_parent_forwards);
    out.Key("native_modal_forwards");
    out.UInt(window.native_modal_forwards);
    out.Key("navigation");
    out.BeginObject();
    out.Key("size");
    out.UInt(window.navigation.pages.size());
    out.Key("index");
    out.UInt(window.navigation.index);
    out.EndObject();
    out.Key("shared_scope");
    out.BeginObject();
    out.Key("app_store");
    out.Bool(true);
    out.Key("window_slice_count");
    out.UInt(window_slices);
    out.EndObject();
    out.EndObject();
  }
  if (window_ids.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotMessages(const Runtime& runtime, bool strict) {
  JsonWriter out;
  BeginRuntimeDocument(out, runtime, WY_DIAG_RUNTIME_MESSAGES, strict);
  out.BeginObject();
  out.Key("dispatch");
  out.BeginObject();
  out.Key("pumping");
  out.Bool(runtime.pumping_messages);
  out.Key("dispatching");
  out.Bool(runtime.dispatching_message);
  out.EndObject();
  out.Key("counters");
  out.BeginObject();
  out.Key("sent");
  out.UInt(runtime.message_counters.sent);
  out.Key("broadcast");
  out.UInt(runtime.message_counters.broadcast);
  out.Key("delivered");
  out.UInt(runtime.message_counters.delivered);
  out.Key("requests");
  out.UInt(runtime.message_counters.requests);
  out.Key("replies");
  out.UInt(runtime.message_counters.replies);
  out.Key("canceled");
  out.UInt(runtime.message_counters.canceled);
  out.Key("completed_with_error");
  out.UInt(runtime.message_counters.completed_with_error);
  out.EndObject();
  out.Key("subscriptions");
  out.BeginArray();
  std::vector<uint64_t> subscription_ids;
  FillSortedKeys(runtime.message_subscriptions, subscription_ids);
  for (size_t index = 0; index < subscription_ids.size() && index < kSnapshotItemLimit; ++index) {
    const app::MessageSubscription& subscription =
        runtime.message_subscriptions.at(subscription_ids[index]);
    out.BeginObject();
    out.Key("id");
    out.UInt(subscription.id);
    out.Key("window");
    out.UInt(subscription.window);
    out.Key("message");
    out.UInt(subscription.message);
    out.Key("handles_requests");
    out.Bool(subscription.handles_requests);
    out.EndObject();
  }
  if (subscription_ids.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.Key("queue");
  out.BeginArray();
  size_t queued = 0;
  for (const app::QueuedMessage& message : runtime.message_queue) {
    if (queued++ >= kSnapshotItemLimit) {
      out.MarkTruncated();
      break;
    }
    out.BeginObject();
    out.Key("kind");
    out.String(MessageKindName(message.kind));
    out.Key("sender");
    out.UInt(message.sender);
    out.Key("target");
    out.UInt(message.target);
    out.Key("message");
    out.UInt(message.message);
    out.Key("broadcast");
    out.Bool(message.broadcast);
    out.Key("request");
    out.UInt(message.request);
    out.Key("has_payload");
    out.Bool(message.has_payload);
    out.Key("payload");
    AppendRedactedValue(out, message.payload.value, strict, false);
    out.Key("reply_status");
    out.Int(message.reply_status);
    out.EndObject();
  }
  out.EndArray();
  out.Key("requests");
  out.BeginArray();
  std::vector<uint64_t> request_ids;
  FillSortedKeys(runtime.requests, request_ids);
  for (size_t index = 0; index < request_ids.size() && index < kSnapshotItemLimit; ++index) {
    const RequestRecord& request = runtime.requests.at(request_ids[index]);
    out.BeginObject();
    out.Key("id");
    out.UInt(request.id);
    out.Key("requester");
    out.UInt(request.requester);
    out.Key("target");
    out.UInt(request.target);
    out.Key("message");
    out.UInt(request.message);
    out.Key("replied");
    out.Bool(request.replied);
    out.EndObject();
  }
  if (request_ids.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.Key("history");
  out.BeginArray();
  size_t history_count = 0;
  for (const app::MessageHistoryRecord& record : runtime.message_history) {
    if (history_count++ >= kSnapshotItemLimit) {
      out.MarkTruncated();
      break;
    }
    out.BeginObject();
    out.Key("schema");
    out.String("wenyi.runtime.message_history");
    out.Key("schema_version");
    out.UInt(diag::kSnapshotSchemaVersion);
    out.Key("sequence");
    out.UInt(record.sequence);
    out.Key("event");
    out.String(MessageHistoryEventName(record.event));
    out.Key("event_id");
    out.UInt(record.event);
    out.Key("sender");
    out.UInt(record.sender);
    out.Key("target");
    out.UInt(record.target);
    out.Key("message");
    out.UInt(record.message);
    out.Key("request");
    out.UInt(record.request);
    out.Key("status");
    out.Int(record.status);
    out.Key("status_name");
    out.String(StatusName(record.status));
    out.Key("broadcast");
    out.Bool(record.broadcast != 0);
    out.Key("payload_kind");
    out.UInt(record.payload_kind);
    out.Key("payload_kind_name");
    out.String(diag::ValueKindName(record.payload_kind));
    out.Key("clock_ns");
    out.UInt(record.clock_ns);
    out.EndObject();
  }
  out.EndArray();
  out.Key("history_meta");
  out.BeginObject();
  out.Key("schema");
  out.String("wenyi.runtime.message_history");
  out.Key("schema_version");
  out.UInt(diag::kSnapshotSchemaVersion);
  out.Key("bounded");
  out.Bool(true);
  out.Key("capacity");
  out.UInt(app::kRuntimeHistoryLimit);
  out.Key("count");
  out.UInt(runtime.message_history.size());
  out.Key("dropped");
  out.UInt(runtime.message_history_dropped);
  out.Key("next_sequence");
  out.UInt(runtime.next_message_history_sequence);
  out.Key("ordering");
  out.String("ascending-sequence");
  out.EndObject();
  out.Key("unavailable");
  out.BeginArray();
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotTasks(Runtime& runtime, bool strict) {
  JsonWriter out;
  BeginRuntimeDocument(out, runtime, WY_DIAG_RUNTIME_TASKS, strict);
  std::lock_guard<std::mutex> lock(runtime.task_mutex);
  out.BeginObject();
  out.Key("pumping");
  out.Bool(runtime.pumping_tasks);
  out.Key("running");
  out.UInt(runtime.running_task);
  out.Key("counters");
  out.BeginObject();
  out.Key("posted");
  out.UInt(runtime.task_counters.posted);
  out.Key("completed");
  out.UInt(runtime.task_counters.completed);
  out.Key("canceled");
  out.UInt(runtime.task_counters.canceled);
  out.EndObject();
  out.Key("clock");
  out.BeginObject();
  out.Key("injected");
  out.Bool(runtime.clock_injected);
  out.Key("initialized");
  out.Bool(runtime.clock_initialized);
  out.Key("last_ns");
  out.UInt(runtime.last_clock_ns);
  out.EndObject();
  uint32_t pending_timers = 0;
  for (const auto& entry : runtime.tasks) {
    if (entry.second.timed) {
      ++pending_timers;
    }
  }
  out.Key("pending_timers");
  out.UInt(pending_timers);
  out.Key("queue");
  out.BeginArray();
  for (size_t index = 0; index < runtime.task_queue.size() && index < kSnapshotItemLimit; ++index) {
    out.UInt(runtime.task_queue[index]);
  }
  if (runtime.task_queue.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.Key("tasks");
  out.BeginArray();
  std::vector<uint64_t> task_ids;
  FillSortedKeys(runtime.tasks, task_ids);
  for (size_t index = 0; index < task_ids.size() && index < kSnapshotItemLimit; ++index) {
    const Task& task = runtime.tasks.at(task_ids[index]);
    out.BeginObject();
    out.Key("id");
    out.UInt(task.id);
    out.Key("owner_window");
    out.UInt(task.owner_window);
    out.Key("owner_page");
    out.UInt(task.owner_page);
    out.Key("timed");
    out.Bool(task.timed);
    out.Key("deadline_ns");
    out.UInt(task.deadline_ns);
    out.Key("posted_at_ns");
    out.UInt(task.posted_at_ns);
    out.Key("sequence");
    out.UInt(task.sequence);
    out.Key("canceled");
    out.Bool(task.canceled);
    out.Key("running");
    out.Bool(task.running);
    out.EndObject();
  }
  if (task_ids.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.Key("history");
  out.BeginArray();
  size_t history_count = 0;
  for (const app::TaskHistoryRecord& record : runtime.task_history) {
    if (history_count++ >= kSnapshotItemLimit) {
      out.MarkTruncated();
      break;
    }
    out.BeginObject();
    out.Key("schema");
    out.String("wenyi.runtime.task_history");
    out.Key("schema_version");
    out.UInt(diag::kSnapshotSchemaVersion);
    out.Key("sequence");
    out.UInt(record.sequence);
    out.Key("event");
    out.String(TaskHistoryEventName(record.event));
    out.Key("event_id");
    out.UInt(record.event);
    out.Key("status");
    out.Int(record.status);
    out.Key("status_name");
    out.String(StatusName(record.status));
    out.Key("task");
    out.UInt(record.task);
    out.Key("owner_window");
    out.UInt(record.owner_window);
    out.Key("owner_page");
    out.UInt(record.owner_page);
    out.Key("timed");
    out.Bool(record.timed != 0);
    out.Key("deadline_ns");
    out.UInt(record.deadline_ns);
    out.Key("clock_ns");
    out.UInt(record.clock_ns);
    out.EndObject();
  }
  out.EndArray();
  out.Key("history_meta");
  out.BeginObject();
  out.Key("schema");
  out.String("wenyi.runtime.task_history");
  out.Key("schema_version");
  out.UInt(diag::kSnapshotSchemaVersion);
  out.Key("bounded");
  out.Bool(true);
  out.Key("capacity");
  out.UInt(app::kRuntimeHistoryLimit);
  out.Key("count");
  out.UInt(runtime.task_history.size());
  out.Key("dropped");
  out.UInt(runtime.task_history_dropped);
  out.Key("next_sequence");
  out.UInt(runtime.next_task_history_sequence);
  out.Key("ordering");
  out.String("ascending-sequence");
  out.EndObject();
  out.Key("unavailable");
  out.BeginArray();
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string RuntimeSnapshot(Runtime& runtime, uint32_t category, bool strict) {
  switch (category) {
    case WY_DIAG_RUNTIME_STORES:
      return SnapshotStores(runtime, strict);
    case WY_DIAG_RUNTIME_SELECTORS:
      return SnapshotSelectors(runtime, strict);
    case WY_DIAG_RUNTIME_BINDINGS:
      return SnapshotBindings(runtime, strict);
    case WY_DIAG_RUNTIME_COMPONENTS:
      return SnapshotComponents(runtime, strict);
    case WY_DIAG_RUNTIME_PAGES:
      return SnapshotPages(runtime, strict);
    case WY_DIAG_RUNTIME_ROUTER:
      return SnapshotRouter(runtime, strict);
    case WY_DIAG_RUNTIME_WINDOWS:
      return SnapshotWindows(runtime, strict);
    case WY_DIAG_RUNTIME_MESSAGES:
      return SnapshotMessages(runtime, strict);
    case WY_DIAG_RUNTIME_TASKS:
      return SnapshotTasks(runtime, strict);
    default:
      return {};
  }
}

bool IsApp(const wy_app* app) {
  return app != nullptr && app->magic == app::kAppMagic && app->runtime.alive;
}

bool LayoutSettled(const Runtime& runtime) {
  const wy_context* ctx = runtime.context;
  return ctx == nullptr || (ctx->layout_valid && !ctx->dirty);
}

bool PaintSettled(const Runtime& runtime) {
  const wy_context* ctx = runtime.context;
  return ctx == nullptr || (ctx->frame != nullptr && !ctx->dirty && !ctx->frame_requested);
}

bool TransactionSettled(const Runtime& runtime) {
  return !runtime.in_transaction && !runtime.notifying;
}

bool RouteSettled(const Runtime& runtime) { return !runtime.navigating; }

bool MessagesSettled(const Runtime& runtime) {
  return runtime.message_queue.empty() && !runtime.pumping_messages && !runtime.dispatching_message;
}

bool TasksSettled(Runtime& runtime) {
  std::lock_guard<std::mutex> lock(runtime.task_mutex);
  return runtime.task_queue.empty() && runtime.running_task == 0 && !runtime.pumping_tasks;
}

bool ConditionSettled(Runtime& runtime, uint32_t condition, wy_diag_wait_predicate predicate,
                      void* user) {
  switch (condition) {
    case WY_DIAG_WAIT_SETTLED:
      return LayoutSettled(runtime) && PaintSettled(runtime) && TransactionSettled(runtime) &&
             RouteSettled(runtime) && MessagesSettled(runtime) && TasksSettled(runtime);
    case WY_DIAG_WAIT_LAYOUT:
      return LayoutSettled(runtime);
    case WY_DIAG_WAIT_PAINT:
      return PaintSettled(runtime);
    case WY_DIAG_WAIT_TRANSACTION:
      return TransactionSettled(runtime);
    case WY_DIAG_WAIT_ROUTE:
      return RouteSettled(runtime);
    case WY_DIAG_WAIT_MESSAGES:
      return MessagesSettled(runtime);
    case WY_DIAG_WAIT_TASKS:
      return TasksSettled(runtime);
    case WY_DIAG_WAIT_PREDICATE:
      return predicate != nullptr && predicate(user) != 0;
    default:
      return false;
  }
}

void DriveContext(Runtime& runtime) {
  wy_context* ctx = runtime.context;
  if (ctx == nullptr) {
    return;
  }
  const uint32_t flags =
      (ctx->frame == nullptr || !ctx->layout_valid) ? WY_COMMIT_FORCE : WY_COMMIT_NONE;
  if (ctx->dirty || ctx->frame_requested || (flags & WY_COMMIT_FORCE) != 0) {
    wy_context_commit(ctx, flags);
  }
}

bool DrivePumps(wy_app* app, Runtime& runtime, uint32_t condition) {
  bool worked = false;
  if ((condition == WY_DIAG_WAIT_SETTLED || condition == WY_DIAG_WAIT_MESSAGES ||
       condition == WY_DIAG_WAIT_PREDICATE) &&
      !runtime.message_queue.empty() && !runtime.pumping_messages) {
    uint32_t delivered = 0;
    if (wy_app_pump_messages(app, 64, &delivered) == WY_OK) {
      worked = worked || delivered != 0;
    }
  }
  if ((condition == WY_DIAG_WAIT_SETTLED || condition == WY_DIAG_WAIT_TASKS ||
       condition == WY_DIAG_WAIT_PREDICATE) &&
      !runtime.pumping_tasks) {
    uint32_t ran = 0;
    if (wy_app_pump_tasks(app, 64, &ran) == WY_OK) {
      worked = worked || ran != 0;
    }
  }
  return worked;
}

}  // namespace

bool NodePropertySecretBound(const wy_context* ctx, wy_node node) {
  if (ctx == nullptr || ctx->app_handle == nullptr || node == 0) {
    return false;
  }
  wy_app* app = static_cast<wy_app*>(ctx->app_handle);
  if (!IsApp(app)) {
    return false;
  }
  for (const auto& entry : app->runtime.bindings) {
    const Binding& binding = entry.second;
    if (binding.component == node && BindingIsSensitive(app->runtime, binding)) {
      return true;
    }
  }
  return false;
}

}  // namespace wenyi

extern "C" {

wy_status wy_app_snapshot_json_ex(wy_app* app, uint32_t category, uint32_t flags, wy_buffer** out) {
  if (out != nullptr) {
    *out = nullptr;
  }
  if (app == nullptr || out == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (!wenyi::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (app->runtime.owner != std::this_thread::get_id()) {
    return WY_ERR_WRONG_THREAD;
  }
  if (category > WY_DIAG_RUNTIME_TASKS || (flags & ~WY_DIAG_SNAPSHOT_STRICT_REDACTION) != 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  bool strict = (flags & WY_DIAG_SNAPSHOT_STRICT_REDACTION) != 0 ||
                app->runtime.redaction_mode == WY_DIAG_REDACTION_STRICT;
  if (!strict && app->runtime.context != nullptr &&
      app->runtime.context->app.redaction_mode == WY_DIAG_REDACTION_STRICT) {
    strict = true;
  }
  std::string document = wenyi::RuntimeSnapshot(app->runtime, category, strict);
  if (document.empty()) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  return wenyi::MakeDiagnosticBuffer(std::move(document), out);
}

wy_status wy_app_snapshot_json(wy_app* app, uint32_t category, wy_buffer** out) {
  return wy_app_snapshot_json_ex(app, category, 0, out);
}

wy_status wy_diagnostics_set_redaction_mode(wy_context* ctx, uint32_t mode) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (wy_context_is_owner_thread(ctx) == 0) {
    return WY_ERR_WRONG_THREAD;
  }
  if (mode != WY_DIAG_REDACTION_DEFAULT && mode != WY_DIAG_REDACTION_STRICT) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ctx->app.redaction_mode = mode;
  wy_app* app = static_cast<wy_app*>(ctx->app_handle);
  if (wenyi::IsApp(app)) {
    app->runtime.redaction_mode = mode;
  }
  return WY_OK;
}

wy_status wy_diagnostics_get_redaction_mode(wy_context* ctx, uint32_t* out_mode) {
  if (ctx == nullptr || out_mode == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (wy_context_is_owner_thread(ctx) == 0) {
    return WY_ERR_WRONG_THREAD;
  }
  *out_mode = ctx->app.redaction_mode;
  return WY_OK;
}

wy_status wy_diagnostics_set_value_sensitivity(wy_app* app, uint32_t target, uint64_t id,
                                               uint64_t key, uint32_t secret) {
  if (!wenyi::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (app->runtime.owner != std::this_thread::get_id()) {
    return WY_ERR_WRONG_THREAD;
  }
  if (secret > 1 || target > WY_DIAG_SENSITIVE_COMPONENT_CONTEXT) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const bool keyed =
      target == WY_DIAG_SENSITIVE_STORE_FIELD || target == WY_DIAG_SENSITIVE_COMPONENT_PROP ||
      target == WY_DIAG_SENSITIVE_COMPONENT_STATE || target == WY_DIAG_SENSITIVE_COMPONENT_CONTEXT;
  if (id == 0 || (keyed && key == 0)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  switch (target) {
    case WY_DIAG_SENSITIVE_STORE_FIELD: {
      const auto slice = app->runtime.slices.find(id);
      if (slice == app->runtime.slices.end()) {
        return WY_ERR_NOT_FOUND;
      }
      if (!slice->second.fields.empty() &&
          slice->second.fields.find(key) == slice->second.fields.end()) {
        return WY_ERR_NOT_FOUND;
      }
      break;
    }
    case WY_DIAG_SENSITIVE_SELECTOR:
      if (app->runtime.selectors.find(id) == app->runtime.selectors.end()) {
        return WY_ERR_NOT_FOUND;
      }
      break;
    case WY_DIAG_SENSITIVE_BINDING:
      if (app->runtime.bindings.find(id) == app->runtime.bindings.end()) {
        return WY_ERR_NOT_FOUND;
      }
      break;
    case WY_DIAG_SENSITIVE_COMPONENT_PROP:
    case WY_DIAG_SENSITIVE_COMPONENT_STATE:
    case WY_DIAG_SENSITIVE_COMPONENT_CONTEXT:
      if (app->runtime.component_instances.find(id) == app->runtime.component_instances.end()) {
        return WY_ERR_NOT_FOUND;
      }
      break;
    default:
      return WY_ERR_INVALID_ARGUMENT;
  }
  auto& tags = app->runtime.sensitivity_tags;
  const uint64_t effective_key = keyed ? key : 0;
  const auto existing =
      std::find_if(tags.begin(), tags.end(), [&](const wenyi::app::SensitivityTag& tag) {
        return tag.target == target && tag.id == id && tag.key == effective_key;
      });
  if (secret == 0) {
    if (existing != tags.end()) {
      tags.erase(existing);
    }
    return WY_OK;
  }
  if (existing == tags.end()) {
    wenyi::app::SensitivityTag tag;
    tag.target = target;
    tag.id = id;
    tag.key = effective_key;
    tags.push_back(tag);
  }
  return WY_OK;
}

wy_status wy_app_wait_for(wy_app* app, uint32_t condition, wy_diag_wait_predicate predicate,
                          void* user, uint32_t timeout_ms) {
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (!wenyi::IsApp(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (app->runtime.owner != std::this_thread::get_id()) {
    return WY_ERR_WRONG_THREAD;
  }
  if (condition > WY_DIAG_WAIT_PREDICATE) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (condition == WY_DIAG_WAIT_PREDICATE && predicate == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if ((condition == WY_DIAG_WAIT_LAYOUT || condition == WY_DIAG_WAIT_PAINT) &&
      app->runtime.context == nullptr) {
    return WY_ERR_UNSUPPORTED;
  }
  if (app->runtime.pumping_messages || app->runtime.dispatching_message ||
      app->runtime.pumping_tasks || app->runtime.navigating) {
    return WY_ERR_REENTRANT;
  }
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  uint64_t iterations = 0;
  for (;;) {
    if (wenyi::ConditionSettled(app->runtime, condition, predicate, user)) {
      return WY_OK;
    }
    if (wenyi::DebugIsPaused(app->runtime.context)) {
      return WY_ERR_BUSY;
    }
    if (timeout_ms == 0 || std::chrono::steady_clock::now() >= deadline ||
        ++iterations > UINT64_C(10000000)) {
      return WY_ERR_TIMEOUT;
    }
    if (condition == WY_DIAG_WAIT_LAYOUT || condition == WY_DIAG_WAIT_PAINT ||
        condition == WY_DIAG_WAIT_SETTLED) {
      wenyi::DriveContext(app->runtime);
    }
    wenyi::DrivePumps(app, app->runtime, condition);
    if (condition == WY_DIAG_WAIT_TRANSACTION && !app->runtime.in_transaction &&
        !app->runtime.notifying) {
      return WY_OK;
    }
    if (condition == WY_DIAG_WAIT_ROUTE && !app->runtime.navigating) {
      return WY_OK;
    }
  }
}

}  // extern "C"
