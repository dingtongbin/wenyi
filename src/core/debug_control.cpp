// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// W5B cooperative debug control, deterministic replay and the versioned
// JSONL debug command protocol. All control is owner-thread serviced. The
// command handler is the same code used by the named-pipe inspector, the AI
// CLI and in-process tests, so there is exactly one authoritative data source.
#include "core/debug_control.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "app/app_runtime_internal.h"
#include "core/component_runtime.h"
#include "core/events_internal.h"
#include "core/internal.h"
#include "core/json_reader.h"
#include "core/json_writer.h"
#include "core/sha256.h"
#include "core/window_internal.h"
#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

namespace wenyi {
namespace {

using diag::JsonValue;
using diag::JsonWriter;

const char* DomainName(uint32_t domain) {
  switch (static_cast<DebugDomain>(domain)) {
    case DebugDomain::kComponent:
      return "component";
    case DebugDomain::kPage:
      return "page";
    case DebugDomain::kRoute:
      return "route";
    case DebugDomain::kWindow:
      return "window";
    case DebugDomain::kState:
      return "state";
    case DebugDomain::kMessage:
      return "message";
    case DebugDomain::kTask:
      return "task";
  }
  return "unknown";
}

bool DomainFromName(std::string_view name, DebugDomain* out) {
  if (name == "component") {
    *out = DebugDomain::kComponent;
  } else if (name == "page") {
    *out = DebugDomain::kPage;
  } else if (name == "route") {
    *out = DebugDomain::kRoute;
  } else if (name == "window") {
    *out = DebugDomain::kWindow;
  } else if (name == "state") {
    *out = DebugDomain::kState;
  } else if (name == "message") {
    *out = DebugDomain::kMessage;
  } else if (name == "task") {
    *out = DebugDomain::kTask;
  } else {
    return false;
  }
  return true;
}

const char* ConditionSourceName(uint32_t source) {
  switch (static_cast<DebugConditionSource>(source)) {
    case DebugConditionSource::kFrame:
      return "frame";
    case DebugConditionSource::kState:
      return "state";
    case DebugConditionSource::kSelector:
      return "selector";
    case DebugConditionSource::kBinding:
      return "binding";
    case DebugConditionSource::kMessageCount:
      return "message_count";
    case DebugConditionSource::kTaskCount:
      return "task_count";
    case DebugConditionSource::kNodeCount:
      return "node_count";
    case DebugConditionSource::kComponentCount:
      return "component_count";
    case DebugConditionSource::kPageCount:
      return "page_count";
    case DebugConditionSource::kQueuedMessages:
      return "queued_messages";
    case DebugConditionSource::kQueuedTasks:
      return "queued_tasks";
  }
  return "unknown";
}

bool ConditionSourceFromName(std::string_view name, DebugConditionSource* out) {
  if (name == "frame") {
    *out = DebugConditionSource::kFrame;
  } else if (name == "state" || name == "store") {
    *out = DebugConditionSource::kState;
  } else if (name == "selector") {
    *out = DebugConditionSource::kSelector;
  } else if (name == "binding") {
    *out = DebugConditionSource::kBinding;
  } else if (name == "message_count") {
    *out = DebugConditionSource::kMessageCount;
  } else if (name == "task_count") {
    *out = DebugConditionSource::kTaskCount;
  } else if (name == "node_count") {
    *out = DebugConditionSource::kNodeCount;
  } else if (name == "component_count") {
    *out = DebugConditionSource::kComponentCount;
  } else if (name == "page_count") {
    *out = DebugConditionSource::kPageCount;
  } else if (name == "queued_messages") {
    *out = DebugConditionSource::kQueuedMessages;
  } else if (name == "queued_tasks") {
    *out = DebugConditionSource::kQueuedTasks;
  } else {
    return false;
  }
  return true;
}

const char* ConditionOpName(uint32_t op) {
  switch (static_cast<DebugConditionOp>(op)) {
    case DebugConditionOp::kEqual:
      return "eq";
    case DebugConditionOp::kNotEqual:
      return "ne";
    case DebugConditionOp::kLess:
      return "lt";
    case DebugConditionOp::kLessEqual:
      return "le";
    case DebugConditionOp::kGreater:
      return "gt";
    case DebugConditionOp::kGreaterEqual:
      return "ge";
    case DebugConditionOp::kTruthy:
      return "truthy";
    case DebugConditionOp::kFalsy:
      return "falsy";
  }
  return "unknown";
}

bool ConditionOpFromName(std::string_view name, DebugConditionOp* out) {
  if (name == "eq" || name == "==") {
    *out = DebugConditionOp::kEqual;
  } else if (name == "ne" || name == "!=") {
    *out = DebugConditionOp::kNotEqual;
  } else if (name == "lt" || name == "<") {
    *out = DebugConditionOp::kLess;
  } else if (name == "le" || name == "<=") {
    *out = DebugConditionOp::kLessEqual;
  } else if (name == "gt" || name == ">") {
    *out = DebugConditionOp::kGreater;
  } else if (name == "ge" || name == ">=") {
    *out = DebugConditionOp::kGreaterEqual;
  } else if (name == "truthy" || name == "true") {
    *out = DebugConditionOp::kTruthy;
  } else if (name == "falsy" || name == "false") {
    *out = DebugConditionOp::kFalsy;
  } else {
    return false;
  }
  return true;
}

const char* StepName(uint32_t kind) {
  switch (static_cast<uint32_t>(kind)) {
    case WY_DEBUG_STEP_FRAME:
      return "frame";
    case WY_DEBUG_STEP_EVENT:
      return "event";
    case WY_DEBUG_STEP_MESSAGE:
      return "message";
    case WY_DEBUG_STEP_TASK:
      return "task";
    case WY_DEBUG_STEP_TASK_COMPLETION:
      return "task_completion";
    default:
      return "unknown";
  }
}

bool StepFromName(std::string_view name, uint32_t* out) {
  if (name == "frame") {
    *out = WY_DEBUG_STEP_FRAME;
  } else if (name == "event") {
    *out = WY_DEBUG_STEP_EVENT;
  } else if (name == "message") {
    *out = WY_DEBUG_STEP_MESSAGE;
  } else if (name == "task") {
    *out = WY_DEBUG_STEP_TASK;
  } else if (name == "task_completion" || name == "completion") {
    *out = WY_DEBUG_STEP_TASK_COMPLETION;
  } else {
    return false;
  }
  return true;
}

const char* SessionModeName(uint32_t mode) {
  switch (mode) {
    case 0:
      return "observe";
    case 1:
      return "control";
    case 2:
      return "admin";
    default:
      return "unknown";
  }
}

bool SessionModeFromName(std::string_view name, uint32_t* out) {
  if (name == "observe") {
    *out = 0;
  } else if (name == "control") {
    *out = 1;
  } else if (name == "admin") {
    *out = 2;
  } else {
    return false;
  }
  return true;
}

bool ValidSessionId(std::string_view id) {
  if (id.empty() || id.size() > kDebugMaxSessionIdBytes) {
    return false;
  }
  for (char character : id) {
    const unsigned char value = static_cast<unsigned char>(character);
    if (value < 0x20u || value == 0x7fu || character == '"' || character == '\\') {
      return false;
    }
  }
  return true;
}

std::string ReadSessionId(const JsonValue& request) {
  const JsonValue* value = request.Find("session_id");
  if (value == nullptr) {
    value = request.Find("session");
  }
  if (value == nullptr || !value->IsString() || !ValidSessionId(value->string)) {
    return {};
  }
  return value->string;
}

void PruneDebugSessions(DebugControl* control) {
  if (control == nullptr) {
    return;
  }
  const auto now = std::chrono::steady_clock::now();
  control->sessions.erase(
      std::remove_if(control->sessions.begin(), control->sessions.end(),
                     [now](const DebugSessionLease& session) { return now >= session.expires; }),
      control->sessions.end());
  if (control->human_takeover && now >= control->takeover_expires) {
    control->human_takeover = false;
    control->takeover_holder.clear();
    control->takeover_lease_ms = 0;
  }
}

bool IsExclusiveSession(const DebugSessionLease& session) {
  return session.mode == 1 || session.mode == 2;
}

DebugSessionLease* FindExclusiveSession(DebugControl* control) {
  for (DebugSessionLease& session : control->sessions) {
    if (IsExclusiveSession(session)) {
      return &session;
    }
  }
  return nullptr;
}

bool IsControlCommandName(std::string_view name) {
  if (name.rfind("input.", 0) == 0) {
    return true;
  }
  return name == "debug.pause" || name == "debug.resume" || name == "debug.step" ||
         name == "debug.breakpoint.add" || name == "debug.breakpoint.remove" ||
         name == "debug.breakpoint.clear" || name == "debug.watch.add" ||
         name == "debug.watch.remove" || name == "debug.watch.clear" || name == "debug.restore" ||
         name == "automation.invoke" || name == "wait" || name == "replay.run" ||
         name == "replay.record.start" || name == "replay.record.stop" || name == "capture" ||
         name == "bundle.write" || name == "redaction.mode";
}

bool CheckSessionAccess(DebugControl* control, const JsonValue& request, std::string_view name,
                        std::string* error) {
  if (control == nullptr) {
    return true;
  }
  PruneDebugSessions(control);
  if (name.rfind("debug.session.", 0) == 0 || !IsControlCommandName(name)) {
    return true;
  }
  const std::string caller = ReadSessionId(request);
  if (control->human_takeover) {
    if (!caller.empty() && caller == control->takeover_holder) {
      return true;
    }
    if (error != nullptr) {
      *error = "human takeover active";
    }
    return false;
  }
  DebugSessionLease* lease = FindExclusiveSession(control);
  if (lease != nullptr && (caller.empty() || caller != lease->id)) {
    if (error != nullptr) {
      *error = "session lease held by " + lease->id;
    }
    return false;
  }
  return true;
}

void AppendSessionsSummary(JsonWriter& out, const DebugControl& control) {
  out.BeginObject();
  out.Key("count");
  out.UInt(control.sessions.size());
  out.Key("limit");
  out.UInt(kDebugMaxSessions);
  out.Key("sessions");
  out.BeginArray();
  for (const DebugSessionLease& session : control.sessions) {
    out.BeginObject();
    out.Key("id");
    out.String(session.id);
    out.Key("mode");
    out.String(SessionModeName(session.mode));
    out.Key("exclusive");
    out.Bool(IsExclusiveSession(session));
    out.Key("lease_ms");
    out.UInt(session.lease_ms);
    out.Key("takeover_holder");
    out.Bool(session.takeover_holder);
    out.EndObject();
  }
  out.EndArray();
  out.Key("human_takeover");
  out.BeginObject();
  out.Key("active");
  out.Bool(control.human_takeover);
  out.Key("holder");
  out.String(control.human_takeover ? control.takeover_holder : "");
  out.Key("lease_ms");
  out.UInt(control.takeover_lease_ms);
  out.EndObject();
  out.Key("max_lease_ms");
  out.UInt(kDebugMaxLeaseMs);
  out.EndObject();
}

uint64_t NodeStableId(const wy_context* ctx, wy_node node) {
  const Node* value = FindNode(ctx, node);
  if (value == nullptr || value->extras == nullptr || value->extras->component == nullptr) {
    return 0;
  }
  return value->extras->component->stable_id;
}

bool ComponentInChainMatches(const wy_context* ctx, wy_node target, uint64_t breakpoint_target) {
  wy_node node = target;
  uint32_t guard = 0;
  while (node != 0 && guard++ < 4096) {
    const Node* value = FindNode(ctx, node);
    if (value == nullptr) {
      break;
    }
    const uint64_t stable = value->extras != nullptr && value->extras->component != nullptr
                                ? value->extras->component->stable_id
                                : 0;
    if (breakpoint_target == 0 && stable != 0) {
      return true;
    }
    if (breakpoint_target == node || (stable != 0 && breakpoint_target == stable)) {
      return true;
    }
    node = value->parent;
  }
  return false;
}

wy_app* AppForContext(wy_context* ctx) {
  return ctx == nullptr ? nullptr : static_cast<wy_app*>(ctx->app_handle);
}

wy_context* ContextForApp(wy_app* app) { return app == nullptr ? nullptr : app->runtime.context; }

bool IsAppHandle(const wy_app* handle) {
  return handle != nullptr && handle->magic == wenyi::app::kAppMagic && handle->runtime.alive;
}

std::string IdJson(const JsonValue* id) {
  if (id == nullptr) {
    return "null";
  }
  JsonWriter out;
  diag::AppendJson(out, *id, 64);
  return out.Take();
}

std::string StatusResponse(const JsonValue* id, std::string_view command, wy_status status,
                           std::string_view operation, std::string_view message,
                           std::string_view result) {
  JsonWriter out;
  out.BeginObject();
  out.Key("schema");
  out.String(WY_DEBUG_RESPONSE_SCHEMA);
  out.Key("schema_version");
  out.UInt(WY_DEBUG_PROTOCOL_VERSION);
  out.Key("id");
  out.Literal(IdJson(id));
  out.Key("ok");
  out.Bool(status == WY_OK);
  out.Key("command");
  out.String(command);
  out.Key("status");
  out.Int(status);
  out.Key("status_name");
  out.String(StatusName(status));
  if (status == WY_OK) {
    out.Key("result");
    if (result.empty()) {
      out.Null();
    } else {
      out.Literal(result);
    }
  } else {
    out.Key("error");
    out.BeginObject();
    out.Key("code");
    out.Int(status);
    out.Key("name");
    out.String(StatusName(status));
    out.Key("message");
    out.String(message);
    out.Key("operation");
    out.String(operation.empty() ? "debug.command" : operation);
    out.EndObject();
  }
  out.EndObject();
  return out.Take();
}

std::string ErrorResponse(const JsonValue* id, std::string_view command, wy_status status,
                          std::string_view message, std::string_view operation = {}) {
  return StatusResponse(id, command, status, operation, message, {});
}

std::string OkResponse(const JsonValue* id, std::string_view command, std::string result) {
  return StatusResponse(id, command, WY_OK, {}, {}, result);
}

const JsonValue* Member(const JsonValue& object, std::string_view key) {
  return object.IsObject() ? object.Find(key) : nullptr;
}

bool ReadUInt(const JsonValue& object, std::string_view key, uint64_t* out) {
  const JsonValue* value = Member(object, key);
  if (value == nullptr || !value->IsNumber() || value->number < 0.0) {
    return false;
  }
  *out = static_cast<uint64_t>(value->number);
  return true;
}

bool ReadInt(const JsonValue& object, std::string_view key, int64_t* out) {
  const JsonValue* value = Member(object, key);
  if (value == nullptr || !value->IsNumber()) {
    return false;
  }
  *out = static_cast<int64_t>(value->number);
  return true;
}

bool ReadDouble(const JsonValue& object, std::string_view key, double* out) {
  const JsonValue* value = Member(object, key);
  if (value == nullptr || !value->IsNumber() || !std::isfinite(value->number)) {
    return false;
  }
  *out = value->number;
  return true;
}

bool ReadFloat(const JsonValue& object, std::string_view key, float* out) {
  double value = 0.0;
  if (!ReadDouble(object, key, &value)) {
    return false;
  }
  *out = static_cast<float>(value);
  return true;
}

std::string ReadStringOr(const JsonValue& object, std::string_view key, const char* fallback) {
  const JsonValue* value = Member(object, key);
  return value != nullptr && value->IsString() ? value->string : std::string(fallback);
}

bool ReadBool(const JsonValue& object, std::string_view key, bool fallback) {
  const JsonValue* value = Member(object, key);
  return value != nullptr && value->IsBool() ? value->boolean : fallback;
}

bool ParseCondition(const JsonValue& object, DebugCondition* out, std::string* error) {
  if (!object.IsObject()) {
    *error = "condition must be an object";
    return false;
  }
  const JsonValue* source = Member(object, "source");
  if (source == nullptr) {
    *error = "condition.source is required";
    return false;
  }
  if (source->IsString()) {
    DebugConditionSource parsed = DebugConditionSource::kFrame;
    if (!ConditionSourceFromName(source->string, &parsed)) {
      *error = "unknown condition.source";
      return false;
    }
    out->source = static_cast<uint32_t>(parsed);
  } else if (source->IsNumber()) {
    if (source->number < 0.0 ||
        source->number > static_cast<double>(DebugConditionSource::kQueuedTasks)) {
      *error = "condition.source is out of range";
      return false;
    }
    out->source = static_cast<uint32_t>(source->number);
  } else {
    *error = "condition.source must be a string or integer";
    return false;
  }
  uint64_t id = 0;
  uint64_t key = 0;
  if (ReadUInt(object, "id", &id)) {
    out->id = id;
  }
  if (ReadUInt(object, "key", &key)) {
    out->key = key;
  }
  const JsonValue* op = Member(object, "op");
  if (op != nullptr) {
    if (op->IsString()) {
      DebugConditionOp parsed = DebugConditionOp::kEqual;
      if (!ConditionOpFromName(op->string, &parsed)) {
        *error = "unknown condition.op";
        return false;
      }
      out->op = static_cast<uint32_t>(parsed);
    } else if (op->IsNumber()) {
      if (op->number < 0.0 || op->number > static_cast<double>(DebugConditionOp::kFalsy)) {
        *error = "condition.op is out of range";
        return false;
      }
      out->op = static_cast<uint32_t>(op->number);
    } else {
      *error = "condition.op must be a string or integer";
      return false;
    }
  }
  const JsonValue* value = Member(object, "value");
  if (value == nullptr) {
    value = Member(object, "equals");
  }
  if (value != nullptr) {
    if (value->IsNumber()) {
      out->value_kind = static_cast<uint32_t>(DebugConditionValueKind::kNumber);
      out->number = value->number;
    } else if (value->IsBool()) {
      out->value_kind = static_cast<uint32_t>(DebugConditionValueKind::kBoolean);
      out->boolean = value->boolean;
    } else if (value->IsString()) {
      out->value_kind = static_cast<uint32_t>(DebugConditionValueKind::kString);
      out->text = value->string;
    } else {
      *error = "condition.value must be a number, boolean or string";
      return false;
    }
  }
  return true;
}

void AppendCondition(JsonWriter& out, const DebugCondition& condition) {
  out.BeginObject();
  out.Key("source");
  out.String(ConditionSourceName(condition.source));
  out.Key("id");
  out.UInt(condition.id);
  out.Key("key");
  out.UInt(condition.key);
  out.Key("op");
  out.String(ConditionOpName(condition.op));
  out.Key("value_kind");
  switch (static_cast<DebugConditionValueKind>(condition.value_kind)) {
    case DebugConditionValueKind::kNumber:
      out.String("number");
      out.Key("number");
      out.Double(condition.number);
      break;
    case DebugConditionValueKind::kBoolean:
      out.String("boolean");
      out.Key("boolean");
      out.Bool(condition.boolean);
      break;
    case DebugConditionValueKind::kString:
      out.String("string");
      out.Key("text");
      out.String(condition.text);
      break;
  }
  out.EndObject();
}

struct ConditionValue {
  enum class Kind { kNumber, kBoolean, kString, kMissing } kind = Kind::kMissing;
  double number = 0.0;
  bool boolean = false;
  std::string text;
};

ConditionValue ValueToCondition(const wy_value& value) {
  ConditionValue result;
  switch (value.kind) {
    case WY_VALUE_I64:
    case WY_VALUE_INDEX:
    case WY_VALUE_DURATION_MS:
      result.kind = ConditionValue::Kind::kNumber;
      result.number = static_cast<double>(value.i64);
      break;
    case WY_VALUE_U64:
      result.kind = ConditionValue::Kind::kNumber;
      result.number = static_cast<double>(value.u64);
      break;
    case WY_VALUE_F64:
      result.kind = ConditionValue::Kind::kNumber;
      result.number = value.f64;
      break;
    case WY_VALUE_BOOL:
      result.kind = ConditionValue::Kind::kBoolean;
      result.boolean = value.u64 != 0;
      break;
    case WY_VALUE_STR:
      result.kind = ConditionValue::Kind::kString;
      result.text.assign(value.str.data == nullptr ? "" : value.str.data,
                         value.str.data == nullptr ? 0 : value.str.len);
      break;
    default:
      break;
  }
  return result;
}

bool CompareCondition(const DebugCondition& condition, const ConditionValue& value) {
  if (value.kind == ConditionValue::Kind::kMissing) {
    return false;
  }
  const DebugConditionOp op = static_cast<DebugConditionOp>(condition.op);
  const DebugConditionValueKind kind = static_cast<DebugConditionValueKind>(condition.value_kind);
  if (op == DebugConditionOp::kTruthy) {
    if (value.kind == ConditionValue::Kind::kBoolean) {
      return value.boolean;
    }
    if (value.kind == ConditionValue::Kind::kNumber) {
      return value.number != 0.0;
    }
    return !value.text.empty();
  }
  if (op == DebugConditionOp::kFalsy) {
    if (value.kind == ConditionValue::Kind::kBoolean) {
      return !value.boolean;
    }
    if (value.kind == ConditionValue::Kind::kNumber) {
      return value.number == 0.0;
    }
    return value.text.empty();
  }
  if (kind == DebugConditionValueKind::kNumber) {
    if (value.kind != ConditionValue::Kind::kNumber) {
      return false;
    }
    switch (op) {
      case DebugConditionOp::kEqual:
        return value.number == condition.number;
      case DebugConditionOp::kNotEqual:
        return value.number != condition.number;
      case DebugConditionOp::kLess:
        return value.number < condition.number;
      case DebugConditionOp::kLessEqual:
        return value.number <= condition.number;
      case DebugConditionOp::kGreater:
        return value.number > condition.number;
      case DebugConditionOp::kGreaterEqual:
        return value.number >= condition.number;
      default:
        return false;
    }
  }
  if (kind == DebugConditionValueKind::kBoolean) {
    if (value.kind != ConditionValue::Kind::kBoolean) {
      return false;
    }
    if (op == DebugConditionOp::kEqual) {
      return value.boolean == condition.boolean;
    }
    if (op == DebugConditionOp::kNotEqual) {
      return value.boolean != condition.boolean;
    }
    return false;
  }
  if (value.kind != ConditionValue::Kind::kString) {
    return false;
  }
  if (op == DebugConditionOp::kEqual) {
    return value.text == condition.text;
  }
  if (op == DebugConditionOp::kNotEqual) {
    return value.text != condition.text;
  }
  return false;
}

ConditionValue EvaluateCondition(wy_context* ctx, const DebugCondition& condition) {
  ConditionValue result;
  if (ctx == nullptr) {
    return result;
  }
  const DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr) {
    return result;
  }
  switch (static_cast<DebugConditionSource>(condition.source)) {
    case DebugConditionSource::kFrame:
      result.kind = ConditionValue::Kind::kNumber;
      result.number = static_cast<double>(ctx->frame_index);
      break;
    case DebugConditionSource::kMessageCount:
      result.kind = ConditionValue::Kind::kNumber;
      result.number = static_cast<double>(control->message_counter);
      break;
    case DebugConditionSource::kTaskCount:
      result.kind = ConditionValue::Kind::kNumber;
      result.number = static_cast<double>(control->task_counter);
      break;
    case DebugConditionSource::kNodeCount:
      result.kind = ConditionValue::Kind::kNumber;
      result.number = static_cast<double>(ctx->nodes.AliveCount());
      break;
    case DebugConditionSource::kState: {
      wy_app* app = AppForContext(ctx);
      if (app == nullptr) {
        break;
      }
      const auto slice = app->runtime.slices.find(condition.id);
      if (slice == app->runtime.slices.end()) {
        break;
      }
      if (condition.key == 0) {
        result.kind = ConditionValue::Kind::kNumber;
        result.number = static_cast<double>(slice->second.version);
        break;
      }
      const app::OwnedValue* stored = slice->second.FindValue(condition.key);
      if (stored != nullptr) {
        return ValueToCondition(stored->value);
      }
      break;
    }
    case DebugConditionSource::kSelector: {
      wy_app* app = AppForContext(ctx);
      if (app == nullptr) {
        break;
      }
      const auto found = app->runtime.selectors.find(condition.id);
      if (found != app->runtime.selectors.end() && found->second.has_value) {
        return ValueToCondition(found->second.value.value);
      }
      break;
    }
    case DebugConditionSource::kBinding: {
      wy_app* app = AppForContext(ctx);
      if (app == nullptr) {
        break;
      }
      const auto found = app->runtime.bindings.find(condition.id);
      if (found != app->runtime.bindings.end() && found->second.has_applied) {
        return ValueToCondition(found->second.applied.value);
      }
      break;
    }
    case DebugConditionSource::kComponentCount: {
      wy_app* app = AppForContext(ctx);
      if (app != nullptr) {
        result.kind = ConditionValue::Kind::kNumber;
        result.number = static_cast<double>(app->runtime.component_instances.size());
      }
      break;
    }
    case DebugConditionSource::kPageCount: {
      wy_app* app = AppForContext(ctx);
      if (app != nullptr) {
        result.kind = ConditionValue::Kind::kNumber;
        result.number = static_cast<double>(app->runtime.pages.size());
      }
      break;
    }
    case DebugConditionSource::kQueuedMessages: {
      wy_app* app = AppForContext(ctx);
      if (app != nullptr) {
        result.kind = ConditionValue::Kind::kNumber;
        result.number = static_cast<double>(app->runtime.message_queue.size());
      }
      break;
    }
    case DebugConditionSource::kQueuedTasks: {
      wy_app* app = AppForContext(ctx);
      if (app != nullptr) {
        std::lock_guard<std::mutex> lock(app->runtime.task_mutex);
        result.kind = ConditionValue::Kind::kNumber;
        result.number = static_cast<double>(app->runtime.task_queue.size());
      }
      break;
    }
  }
  return result;
}

bool ConditionHit(wy_context* ctx, const DebugCondition& condition) {
  return CompareCondition(condition, EvaluateCondition(ctx, condition));
}

void SampleWatches(wy_context* ctx) {
  DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr) {
    return;
  }
  for (DebugWatch& watch : control->watches) {
    if (!watch.enabled) {
      continue;
    }
    const ConditionValue value = EvaluateCondition(ctx, watch.condition);
    ++watch.samples;
    watch.last_frame = ctx->frame_index;
    switch (value.kind) {
      case ConditionValue::Kind::kNumber:
        watch.last_valid = true;
        watch.last_kind = 0;
        watch.last_number = value.number;
        break;
      case ConditionValue::Kind::kBoolean:
        watch.last_valid = true;
        watch.last_kind = 1;
        watch.last_boolean = value.boolean;
        break;
      case ConditionValue::Kind::kString:
        watch.last_valid = true;
        watch.last_kind = 2;
        watch.last_text = value.text;
        break;
      case ConditionValue::Kind::kMissing:
        watch.last_valid = false;
        watch.last_kind = 3;
        break;
    }
    if (watch.last_valid && CompareCondition(watch.condition, value)) {
      ++watch.hits;
    }
  }
}

void AppendStateValue(JsonWriter& out, const ConditionValue& value) {
  out.BeginObject();
  switch (value.kind) {
    case ConditionValue::Kind::kNumber:
      out.Key("kind");
      out.String("number");
      out.Key("number");
      out.Double(value.number);
      break;
    case ConditionValue::Kind::kBoolean:
      out.Key("kind");
      out.String("boolean");
      out.Key("boolean");
      out.Bool(value.boolean);
      break;
    case ConditionValue::Kind::kString:
      out.Key("kind");
      out.String("string");
      out.Key("text");
      out.String(value.text);
      break;
    case ConditionValue::Kind::kMissing:
      out.Key("kind");
      out.String("missing");
      break;
  }
  out.EndObject();
}

}  // namespace

void SetContextAppHandle(wy_context* ctx, void* app) {
  if (ctx != nullptr) {
    ctx->app_handle = app;
    ctx->app.application_handle = app;
  }
}

DebugControl* DebugControlFor(wy_context* ctx) {
  if (ctx == nullptr) {
    return nullptr;
  }
  return ctx->app.debug.get();
}

const DebugControl* DebugControlFor(const wy_context* ctx) {
  if (ctx == nullptr) {
    return nullptr;
  }
  return ctx->app.debug.get();
}

bool DebugIsPaused(const wy_context* ctx) {
  const DebugControl* control = DebugControlFor(ctx);
  return control != nullptr && control->enabled && control->tracking && control->paused;
}

bool DebugStepAllowed(const wy_context* ctx, uint32_t kind) {
  const DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr || !control->enabled || !control->paused) {
    return true;
  }
  return control->step_kind == kind && control->step_budget > 0;
}

bool DebugConsumeStep(wy_context* ctx, uint32_t kind) {
  DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr || !control->enabled || !control->paused) {
    return true;
  }
  if (control->step_kind != kind || control->step_budget == 0) {
    return false;
  }
  --control->step_budget;
  return true;
}

void DebugPause(wy_context* ctx, DebugStopReason reason, DebugDomain domain, uint64_t id,
                uint64_t key) {
  DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr || !control->enabled) {
    return;
  }
  control->paused = true;
  control->pause_reason = static_cast<uint32_t>(reason);
  control->pause_domain = static_cast<uint32_t>(domain);
  control->pause_id = id;
  control->pause_key = key;
  control->step_budget = 0;
  ++control->total_pause_count;
  DebugStop stop;
  stop.sequence = control->next_stop++;
  stop.reason = static_cast<uint32_t>(reason);
  stop.domain = static_cast<uint32_t>(domain);
  stop.id = id;
  stop.key = key;
  stop.frame = ctx->frame_index;
  stop.messages = control->message_counter;
  stop.tasks = control->task_counter;
  control->stops.push_back(std::move(stop));
  if (control->stops.size() > kDebugMaxStops) {
    control->stops.erase(control->stops.begin());
    control->stops_truncated = true;
  }
}

void DebugAfterEvent(wy_context* ctx, int32_t event_type, wy_node target) {
  DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr || !control->tracking) {
    return;
  }
  ++control->event_counter;
  DebugTrace trace;
  trace.kind = 0;
  trace.id = static_cast<uint64_t>(event_type);
  trace.target = target;
  trace.value = NodeStableId(ctx, target);
  trace.frame = ctx->frame_index;
  control->trace.push_back(trace);
  if (control->trace.size() > kDebugMaxTrace) {
    control->trace.erase(control->trace.begin());
    control->trace_truncated = true;
  }
  SampleWatches(ctx);
  if (!control->enabled) {
    return;
  }
  const uint64_t stable = NodeStableId(ctx, target);
  for (DebugBreakpoint& breakpoint : control->breakpoints) {
    if (breakpoint.domain != static_cast<uint32_t>(DebugDomain::kComponent) ||
        !breakpoint.enabled) {
      continue;
    }
    if (!ComponentInChainMatches(ctx, target, breakpoint.target)) {
      continue;
    }
    if (breakpoint.has_condition && !ConditionHit(ctx, breakpoint.condition)) {
      continue;
    }
    ++breakpoint.hits;
    DebugPause(ctx, DebugStopReason::kBreakpoint, DebugDomain::kComponent, breakpoint.target,
               stable);
    return;
  }
}

void DebugAfterFrame(wy_context* ctx, double dt) {
  DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr || !control->tracking) {
    return;
  }
  ++control->frame_counter;
  if (dt > 0.0 && std::isfinite(dt)) {
    control->virtual_time_us += static_cast<uint64_t>(dt * 1000000.0);
  }
  SampleWatches(ctx);
  if (!control->recording) {
    return;
  }
  if (control->record_buffer.size() > kDebugRecordLimitBytes) {
    control->record_truncated = true;
    return;
  }
  JsonWriter line;
  line.BeginObject();
  line.Key("record");
  line.String("frame");
  line.Key("dt");
  line.Double(dt);
  line.EndObject();
  control->record_buffer.append(line.str());
  control->record_buffer.push_back('\n');
  ++control->record_lines;
}

namespace {

void AppendBoundaryRecord(wy_context* ctx, std::string_view kind, uint64_t id, uint64_t target,
                          uint64_t value) {
  DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr || !control->recording) {
    return;
  }
  if (control->record_buffer.size() > kDebugRecordLimitBytes) {
    control->record_truncated = true;
    return;
  }
  JsonWriter line;
  line.BeginObject();
  line.Key("record");
  line.String(kind);
  line.Key("id");
  line.UInt(id);
  line.Key("target");
  line.UInt(target);
  line.Key("value");
  line.UInt(value);
  line.EndObject();
  control->record_buffer.append(line.str());
  control->record_buffer.push_back('\n');
  ++control->record_lines;
}

void AppendTrace(wy_context* ctx, uint32_t kind, uint64_t id, uint64_t target, uint64_t value) {
  DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr) {
    return;
  }
  DebugTrace trace;
  trace.kind = kind;
  trace.id = id;
  trace.target = target;
  trace.value = value;
  trace.frame = ctx->frame_index;
  control->trace.push_back(trace);
  if (control->trace.size() > kDebugMaxTrace) {
    control->trace.erase(control->trace.begin());
    control->trace_truncated = true;
  }
}

}  // namespace

void DebugAfterMessage(wy_app* app, uint64_t message, uint64_t target, uint64_t sender,
                       uint64_t request) {
  wy_context* ctx = ContextForApp(app);
  DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr || !control->tracking) {
    return;
  }
  ++control->message_counter;
  AppendTrace(ctx, 1, message, target, sender);
  AppendBoundaryRecord(ctx, "message", message, target, sender);
  SampleWatches(ctx);
  for (DebugBreakpoint& breakpoint : control->breakpoints) {
    if (breakpoint.domain != static_cast<uint32_t>(DebugDomain::kMessage) || !breakpoint.enabled) {
      continue;
    }
    if (breakpoint.target != 0 && breakpoint.target != message && breakpoint.target != request &&
        breakpoint.target != target) {
      continue;
    }
    if (breakpoint.has_condition && !ConditionHit(ctx, breakpoint.condition)) {
      continue;
    }
    ++breakpoint.hits;
    DebugPause(ctx, DebugStopReason::kBreakpoint, DebugDomain::kMessage,
               breakpoint.target == 0 ? message : breakpoint.target, target);
    return;
  }
}

void DebugAfterTask(wy_app* app, uint64_t task, uint64_t owner) {
  wy_context* ctx = ContextForApp(app);
  DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr || !control->tracking) {
    return;
  }
  ++control->task_counter;
  AppendTrace(ctx, 2, task, owner, 0);
  AppendBoundaryRecord(ctx, "task", task, owner, 0);
  SampleWatches(ctx);
  for (DebugBreakpoint& breakpoint : control->breakpoints) {
    if (breakpoint.domain != static_cast<uint32_t>(DebugDomain::kTask) || !breakpoint.enabled) {
      continue;
    }
    if (breakpoint.target != 0 && breakpoint.target != task && breakpoint.target != owner) {
      continue;
    }
    if (breakpoint.has_condition && !ConditionHit(ctx, breakpoint.condition)) {
      continue;
    }
    ++breakpoint.hits;
    DebugPause(ctx, DebugStopReason::kBreakpoint, DebugDomain::kTask,
               breakpoint.target == 0 ? task : breakpoint.target, owner);
    return;
  }
}

void DebugAfterState(wy_app* app, uint64_t slice, uint64_t key) {
  wy_context* ctx = ContextForApp(app);
  DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr || !control->tracking) {
    return;
  }
  ++control->state_counter;
  AppendTrace(ctx, 3, slice, key, 0);
  SampleWatches(ctx);
  for (DebugBreakpoint& breakpoint : control->breakpoints) {
    if (breakpoint.domain != static_cast<uint32_t>(DebugDomain::kState) || !breakpoint.enabled) {
      continue;
    }
    if (breakpoint.target != 0 && breakpoint.target != slice) {
      continue;
    }
    if (breakpoint.key != 0 && breakpoint.key != key) {
      continue;
    }
    if (breakpoint.has_condition && !ConditionHit(ctx, breakpoint.condition)) {
      continue;
    }
    ++breakpoint.hits;
    DebugPause(ctx, DebugStopReason::kBreakpoint, DebugDomain::kState,
               breakpoint.target == 0 ? slice : breakpoint.target, key);
    return;
  }
}

void DebugAfterRoute(wy_app* app, uint64_t route, uint64_t page, uint64_t window) {
  wy_context* ctx = ContextForApp(app);
  DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr || !control->tracking) {
    return;
  }
  ++control->route_counter;
  AppendTrace(ctx, 4, route, page, window);
  SampleWatches(ctx);
  for (DebugBreakpoint& breakpoint : control->breakpoints) {
    if (!breakpoint.enabled) {
      continue;
    }
    const bool is_route =
        breakpoint.domain == static_cast<uint32_t>(DebugDomain::kRoute) &&
        (breakpoint.target == 0 || breakpoint.target == route || breakpoint.target == page);
    const bool is_page = breakpoint.domain == static_cast<uint32_t>(DebugDomain::kPage) &&
                         (breakpoint.target == 0 || breakpoint.target == page);
    if (!is_route && !is_page) {
      continue;
    }
    if (breakpoint.has_condition && !ConditionHit(ctx, breakpoint.condition)) {
      continue;
    }
    ++breakpoint.hits;
    DebugPause(ctx, DebugStopReason::kBreakpoint,
               is_route ? DebugDomain::kRoute : DebugDomain::kPage,
               breakpoint.target == 0 ? page : breakpoint.target, route);
    return;
  }
}

void DebugAfterPage(wy_app* app, uint64_t page, uint64_t route, uint64_t window, bool active) {
  wy_context* ctx = ContextForApp(app);
  DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr || !control->tracking) {
    return;
  }
  (void)window;
  SampleWatches(ctx);
  for (DebugBreakpoint& breakpoint : control->breakpoints) {
    if (breakpoint.domain != static_cast<uint32_t>(DebugDomain::kPage) || !breakpoint.enabled) {
      continue;
    }
    if (breakpoint.target != 0 && breakpoint.target != page && breakpoint.target != route) {
      continue;
    }
    if (breakpoint.has_condition && !ConditionHit(ctx, breakpoint.condition)) {
      continue;
    }
    ++breakpoint.hits;
    DebugPause(ctx, DebugStopReason::kBreakpoint, DebugDomain::kPage,
               breakpoint.target == 0 ? page : breakpoint.target, active ? 1u : 0u);
    return;
  }
}

void DebugAfterWindow(wy_app* app, uint64_t window, uint32_t action) {
  wy_context* ctx = ContextForApp(app);
  DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr || !control->tracking) {
    return;
  }
  ++control->window_counter;
  AppendTrace(ctx, 5, window, action, 0);
  SampleWatches(ctx);
  for (DebugBreakpoint& breakpoint : control->breakpoints) {
    if (breakpoint.domain != static_cast<uint32_t>(DebugDomain::kWindow) || !breakpoint.enabled) {
      continue;
    }
    if (breakpoint.target != 0 && breakpoint.target != window) {
      continue;
    }
    if (breakpoint.has_condition && !ConditionHit(ctx, breakpoint.condition)) {
      continue;
    }
    ++breakpoint.hits;
    DebugPause(ctx, DebugStopReason::kBreakpoint, DebugDomain::kWindow,
               breakpoint.target == 0 ? window : breakpoint.target, action);
    return;
  }
}

void DebugRecordInput(wy_context* ctx, const DebugInput& input) {
  DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr || !control->tracking || !control->recording) {
    return;
  }
  if (control->record_buffer.size() > kDebugRecordLimitBytes) {
    control->record_truncated = true;
    return;
  }
  JsonWriter line;
  line.BeginObject();
  switch (input.kind) {
    case DebugInputKind::kPointer:
      line.Key("type");
      line.Int(input.event_type);
      line.Key("x");
      line.Double(input.x);
      line.Key("y");
      line.Double(input.y);
      line.Key("button");
      line.UInt(input.button);
      line.Key("pointer_type");
      line.Int(input.pointer_type);
      line.Key("pointer_id");
      line.Int(input.pointer_id);
      line.Key("pressure");
      line.Double(input.pressure);
      break;
    case DebugInputKind::kKey:
      line.Key("type");
      line.Int(input.event_type);
      line.Key("key");
      line.Int(input.key);
      line.Key("modifiers");
      line.UInt(input.modifiers);
      break;
    case DebugInputKind::kText:
      line.Key("type");
      line.Int(WY_EVENT_TEXT_INPUT);
      if (FocusedTextInputSecure(ctx)) {
        line.Key("redacted");
        line.Bool(true);
        line.Key("bytes");
        line.UInt(input.text.size());
      } else {
        line.Key("text");
        line.String(input.text, 1u << 20);
      }
      break;
    case DebugInputKind::kTextEditing:
      line.Key("type");
      line.Int(WY_EVENT_TEXT_EDITING);
      if (FocusedTextInputSecure(ctx)) {
        line.Key("redacted");
        line.Bool(true);
        line.Key("bytes");
        line.UInt(input.text.size());
      } else {
        line.Key("text");
        line.String(input.text, 1u << 20);
      }
      line.Key("selection_start");
      line.Int(input.selection_start);
      line.Key("selection_end");
      line.Int(input.selection_end);
      line.Key("composition_start");
      line.Int(input.composition_start);
      line.Key("composition_end");
      line.Int(input.composition_end);
      break;
    case DebugInputKind::kTextCandidates:
      line.Key("type");
      line.Int(WY_EVENT_TEXT_CANDIDATES);
      if (FocusedTextInputSecure(ctx)) {
        line.Key("redacted");
        line.Bool(true);
        line.Key("count");
        line.UInt(input.candidates.size());
      } else {
        line.Key("candidates");
        line.BeginArray();
        for (const std::string& candidate : input.candidates) {
          line.String(candidate, 1u << 16);
        }
        line.EndArray();
        line.Key("selected_candidate");
        line.Int(input.selected_candidate);
      }
      break;
    case DebugInputKind::kFileDrop:
      line.Key("type");
      line.Int(WY_EVENT_FILE_DROP);
      line.Key("x");
      line.Double(input.x);
      line.Key("y");
      line.Double(input.y);
      line.Key("paths");
      line.BeginArray();
      for (const std::string& path : input.paths) {
        line.String(path, 1u << 16);
      }
      line.EndArray();
      line.Key("text");
      line.String(input.text, 1u << 16);
      break;
    case DebugInputKind::kWheel:
      line.Key("type");
      line.Int(WY_EVENT_WHEEL);
      line.Key("x");
      line.Double(input.x);
      line.Key("y");
      line.Double(input.y);
      line.Key("dx");
      line.Double(input.dx);
      line.Key("dy");
      line.Double(input.dy);
      line.Key("modifiers");
      line.UInt(input.modifiers);
      break;
    case DebugInputKind::kDrag:
      line.Key("type");
      line.Int(input.event_type);
      line.Key("x");
      line.Double(input.x);
      line.Key("y");
      line.Double(input.y);
      break;
  }
  line.Key("truncated");
  line.Bool(line.truncated());
  line.EndObject();
  control->record_buffer.append(line.str());
  control->record_buffer.push_back('\n');
  ++control->record_lines;
}

wy_status DebugSubmitInput(wy_context* ctx, DebugInput&& input) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (input.kind == DebugInputKind::kPointer) {
    const bool valid_type = input.pointer_type == WY_POINTER_TYPE_UNKNOWN ||
                            input.pointer_type == WY_POINTER_TYPE_MOUSE ||
                            input.pointer_type == WY_POINTER_TYPE_TOUCH ||
                            input.pointer_type == WY_POINTER_TYPE_PEN;
    if (!valid_type || input.pointer_id < 0 || !std::isfinite(input.pressure) ||
        input.pressure < 0.0f || input.pressure > 1.0f) {
      SetError(ctx, WY_ERR_INVALID_ARGUMENT, "pointer input parameters are invalid");
      return WY_ERR_INVALID_ARGUMENT;
    }
  }
  DebugRecordInput(ctx, input);
  DebugControl* control = DebugControlFor(ctx);
  if (control != nullptr && control->enabled && control->paused) {
    if (control->pending_inputs.size() >= kDebugMaxPendingInputs) {
      SetError(ctx, WY_ERR_LIMIT, "debug input queue is full");
      return WY_ERR_LIMIT;
    }
    control->pending_inputs.push_back(std::move(input));
    return WY_OK;
  }
  return DebugApplyInput(ctx, input);
}

wy_status DebugApplyQueuedInput(wy_context* ctx, bool* applied) {
  if (applied != nullptr) {
    *applied = false;
  }
  DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr || control->pending_inputs.empty()) {
    return WY_OK;
  }
  DebugInput input = std::move(control->pending_inputs.front());
  control->pending_inputs.pop_front();
  if (applied != nullptr) {
    *applied = true;
  }
  return DebugApplyInput(ctx, input);
}

namespace {

void AppendBreakpointJson(JsonWriter& out, const DebugBreakpoint& breakpoint) {
  out.BeginObject();
  out.Key("id");
  out.UInt(breakpoint.id);
  out.Key("domain");
  out.String(DomainName(breakpoint.domain));
  out.Key("target");
  out.UInt(breakpoint.target);
  out.Key("key");
  out.UInt(breakpoint.key);
  out.Key("enabled");
  out.Bool(breakpoint.enabled);
  out.Key("hits");
  out.UInt(breakpoint.hits);
  out.Key("condition");
  if (breakpoint.has_condition) {
    AppendCondition(out, breakpoint.condition);
  } else {
    out.Null();
  }
  out.EndObject();
}

bool ConditionValueSecret(wy_context* ctx, wy_app* app, const DebugCondition& condition) {
  if (app == nullptr) {
    return false;
  }
  if (condition.source == static_cast<uint32_t>(DebugConditionSource::kState)) {
    return app->runtime.IsSensitive(WY_DIAG_SENSITIVE_STORE_FIELD, condition.id, condition.key);
  }
  if (condition.source == static_cast<uint32_t>(DebugConditionSource::kSelector)) {
    if (app->runtime.IsSensitive(WY_DIAG_SENSITIVE_SELECTOR, condition.id, 0)) {
      return true;
    }
    const auto selector = app->runtime.selectors.find(condition.id);
    if (selector != app->runtime.selectors.end()) {
      for (const app::Dependency& dependency : selector->second.dependencies) {
        if (app->runtime.IsSensitive(WY_DIAG_SENSITIVE_STORE_FIELD, dependency.slice,
                                     dependency.key)) {
          return true;
        }
      }
    }
    return false;
  }
  if (condition.source == static_cast<uint32_t>(DebugConditionSource::kBinding)) {
    if (app->runtime.IsSensitive(WY_DIAG_SENSITIVE_BINDING, condition.id, 0)) {
      return true;
    }
    const auto binding = app->runtime.bindings.find(condition.id);
    if (binding != app->runtime.bindings.end()) {
      if (binding->second.source == WY_BINDING_SOURCE_SELECTOR) {
        DebugCondition derived;
        derived.source = static_cast<uint32_t>(DebugConditionSource::kSelector);
        derived.id = binding->second.selector;
        return ConditionValueSecret(ctx, app, derived);
      }
      return app->runtime.IsSensitive(WY_DIAG_SENSITIVE_STORE_FIELD, binding->second.slice,
                                      binding->second.key);
    }
    return false;
  }
  (void)ctx;
  return false;
}

void AppendWatchJson(JsonWriter& out, const DebugWatch& watch, wy_context* ctx, wy_app* app) {
  out.BeginObject();
  out.Key("id");
  out.UInt(watch.id);
  out.Key("label");
  out.String(watch.label);
  out.Key("enabled");
  out.Bool(watch.enabled);
  out.Key("samples");
  out.UInt(watch.samples);
  out.Key("hits");
  out.UInt(watch.hits);
  out.Key("last_frame");
  out.UInt(watch.last_frame);
  out.Key("condition");
  AppendCondition(out, watch.condition);
  const bool strict = ctx != nullptr && ctx->app.redaction_mode == WY_DIAG_REDACTION_STRICT;
  const bool secret = ConditionValueSecret(ctx, app, watch.condition);
  out.Key("last_value");
  if (watch.last_valid) {
    if (watch.last_kind == 2 && (secret || strict)) {
      out.BeginObject();
      out.Key("kind");
      out.String("string");
      out.Key("redacted");
      out.Bool(true);
      out.Key("sensitivity");
      out.String(secret ? "secret" : "strict");
      out.EndObject();
    } else {
      ConditionValue value;
      if (watch.last_kind == 0) {
        value.kind = ConditionValue::Kind::kNumber;
        value.number = watch.last_number;
      } else if (watch.last_kind == 1) {
        value.kind = ConditionValue::Kind::kBoolean;
        value.boolean = watch.last_boolean;
      } else {
        value.kind = ConditionValue::Kind::kString;
        value.text = watch.last_text;
      }
      AppendStateValue(out, value);
    }
  } else {
    out.Null();
  }
  out.Key("sensitive");
  out.Bool(secret);
  out.EndObject();
}

std::string DebugStateJson(wy_context* ctx) {
  JsonWriter out;
  out.BeginObject();
  out.Key("schema");
  out.String("wenyi.debug.state");
  out.Key("schema_version");
  out.UInt(WY_DEBUG_PROTOCOL_VERSION);
  out.Key("kind");
  out.String("debug");
  out.Key("category");
  out.String("state");
  const DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr) {
    out.Key("available");
    out.Bool(false);
    out.Key("unavailable_reason");
    out.String("no-debug-control");
    out.EndObject();
    return out.Take();
  }
  out.Key("available");
  out.Bool(true);
  out.Key("enabled");
  out.Bool(control->enabled);
  out.Key("tracking");
  out.Bool(control->tracking);
  out.Key("paused");
  out.Bool(control->paused);
  out.Key("pause");
  out.BeginObject();
  const char* reason = "none";
  if (control->paused) {
    if (control->pause_reason == static_cast<uint32_t>(DebugStopReason::kBreakpoint)) {
      reason = "breakpoint";
    } else if (control->pause_reason == static_cast<uint32_t>(DebugStopReason::kStep)) {
      reason = "step";
    } else {
      reason = "pause";
    }
  }
  out.Key("reason");
  out.String(reason);
  out.Key("domain");
  out.String(control->paused ? DomainName(control->pause_domain) : "none");
  out.Key("id");
  out.UInt(control->pause_id);
  out.Key("key");
  out.UInt(control->pause_key);
  out.EndObject();
  out.Key("step");
  out.BeginObject();
  out.Key("kind");
  out.String(control->step_budget > 0 ? StepName(control->step_kind) : "none");
  out.Key("budget");
  out.UInt(control->step_budget);
  out.EndObject();
  out.Key("counters");
  out.BeginObject();
  out.Key("frames");
  out.UInt(control->frame_counter);
  out.Key("events");
  out.UInt(control->event_counter);
  out.Key("messages");
  out.UInt(control->message_counter);
  out.Key("tasks");
  out.UInt(control->task_counter);
  out.Key("state_changes");
  out.UInt(control->state_counter);
  out.Key("routes");
  out.UInt(control->route_counter);
  out.Key("windows");
  out.UInt(control->window_counter);
  out.Key("pauses");
  out.UInt(control->total_pause_count);
  out.EndObject();
  out.Key("virtual_time_us");
  out.UInt(control->virtual_time_us);
  out.Key("frame");
  out.UInt(ctx == nullptr ? 0 : ctx->frame_index);
  out.Key("pending_inputs");
  out.UInt(control->pending_inputs.size());
  out.Key("breakpoints");
  out.BeginArray();
  for (const DebugBreakpoint& breakpoint : control->breakpoints) {
    AppendBreakpointJson(out, breakpoint);
  }
  out.EndArray();
  out.Key("watches");
  out.BeginArray();
  wy_app* app = AppForContext(ctx);
  for (const DebugWatch& watch : control->watches) {
    AppendWatchJson(out, watch, ctx, app);
  }
  out.EndArray();
  out.Key("redaction");
  out.BeginObject();
  out.Key("mode");
  out.String(ctx->app.redaction_mode == WY_DIAG_REDACTION_STRICT ? "strict" : "default");
  out.Key("annotated_secrets");
  out.String("redacted");
  out.EndObject();
  out.Key("stops");
  out.BeginArray();
  for (const DebugStop& stop : control->stops) {
    out.BeginObject();
    out.Key("sequence");
    out.UInt(stop.sequence);
    out.Key("reason");
    out.String(
        stop.reason == static_cast<uint32_t>(DebugStopReason::kBreakpoint)
            ? "breakpoint"
            : (stop.reason == static_cast<uint32_t>(DebugStopReason::kStep) ? "step" : "pause"));
    out.Key("domain");
    out.String(DomainName(stop.domain));
    out.Key("id");
    out.UInt(stop.id);
    out.Key("key");
    out.UInt(stop.key);
    out.Key("frame");
    out.UInt(stop.frame);
    out.Key("messages");
    out.UInt(stop.messages);
    out.Key("tasks");
    out.UInt(stop.tasks);
    out.EndObject();
  }
  out.EndArray();
  out.Key("trace");
  out.BeginArray();
  for (const DebugTrace& trace : control->trace) {
    out.BeginObject();
    out.Key("kind");
    static const char* kKinds[] = {"event", "message", "task", "state", "route", "window"};
    out.String(trace.kind < 6 ? kKinds[trace.kind] : "unknown");
    out.Key("id");
    out.UInt(trace.id);
    out.Key("target");
    out.UInt(trace.target);
    out.Key("value");
    out.UInt(trace.value);
    out.Key("frame");
    out.UInt(trace.frame);
    out.EndObject();
  }
  out.EndArray();
  out.Key("recording");
  out.BeginObject();
  out.Key("active");
  out.Bool(control->recording);
  out.Key("path");
  out.String(control->record_path);
  out.Key("lines");
  out.UInt(control->record_lines);
  out.Key("bytes");
  out.UInt(control->record_buffer.size());
  out.Key("truncated");
  out.Bool(control->record_truncated);
  out.EndObject();
  out.Key("owner_thread_recorded");
  out.Bool(ctx != nullptr && ctx->app.owner_thread != std::thread::id());
  out.Key("caller_is_owner");
  out.Bool(ctx != nullptr && wy_context_is_owner_thread(ctx) != 0);
  out.Key("limits");
  out.BeginObject();
  out.Key("breakpoints");
  out.UInt(kDebugMaxBreakpoints);
  out.Key("watches");
  out.UInt(kDebugMaxWatches);
  out.Key("pending_inputs");
  out.UInt(kDebugMaxPendingInputs);
  out.Key("stops");
  out.UInt(kDebugMaxStops);
  out.Key("trace");
  out.UInt(kDebugMaxTrace);
  out.Key("recording_bytes");
  out.UInt(kDebugRecordLimitBytes);
  out.EndObject();
  out.Key("truncated");
  out.Bool(control->command_log_truncated || control->stops_truncated || control->trace_truncated);
  out.EndObject();
  return out.Take();
}

bool CoreCategoryId(std::string_view name, uint32_t* out) {
  static const char* kNames[] = {"scene",   "style",  "layout",     "display",     "focus",
                                 "hover",   "scroll", "hit_test",   "input",       "a11y",
                                 "window",  "dpi",    "present",    "performance", "memory",
                                 "threads", "errors", "automation", "overlay",     "motion"};
  for (uint32_t index = 0; index < sizeof(kNames) / sizeof(kNames[0]); ++index) {
    if (name == kNames[index]) {
      *out = index;
      return true;
    }
  }
  return false;
}

bool RuntimeCategoryId(std::string_view name, uint32_t* out) {
  static const char* kNames[] = {"stores", "selectors", "bindings", "components", "pages",
                                 "router", "windows",   "messages", "tasks"};
  for (uint32_t index = 0; index < sizeof(kNames) / sizeof(kNames[0]); ++index) {
    if (name == kNames[index]) {
      *out = index;
      return true;
    }
  }
  return false;
}

bool WaitConditionFromName(std::string_view name, uint32_t* out) {
  if (name == "settled") {
    *out = WY_DIAG_WAIT_SETTLED;
  } else if (name == "layout") {
    *out = WY_DIAG_WAIT_LAYOUT;
  } else if (name == "paint") {
    *out = WY_DIAG_WAIT_PAINT;
  } else if (name == "transaction") {
    *out = WY_DIAG_WAIT_TRANSACTION;
  } else if (name == "route") {
    *out = WY_DIAG_WAIT_ROUTE;
  } else if (name == "messages") {
    *out = WY_DIAG_WAIT_MESSAGES;
  } else if (name == "tasks") {
    *out = WY_DIAG_WAIT_TASKS;
  } else if (name == "predicate") {
    *out = WY_DIAG_WAIT_PREDICATE;
  } else {
    return false;
  }
  return true;
}

bool WaitConditionName(uint32_t condition, const char** out) {
  switch (condition) {
    case WY_DIAG_WAIT_SETTLED:
      *out = "settled";
      return true;
    case WY_DIAG_WAIT_LAYOUT:
      *out = "layout";
      return true;
    case WY_DIAG_WAIT_PAINT:
      *out = "paint";
      return true;
    case WY_DIAG_WAIT_TRANSACTION:
      *out = "transaction";
      return true;
    case WY_DIAG_WAIT_ROUTE:
      *out = "route";
      return true;
    case WY_DIAG_WAIT_MESSAGES:
      *out = "messages";
      return true;
    case WY_DIAG_WAIT_TASKS:
      *out = "tasks";
      return true;
    case WY_DIAG_WAIT_PREDICATE:
      *out = "predicate";
      return true;
    default:
      return false;
  }
}

uint32_t ActionFromName(std::string_view name) {
  if (name == "focus") return WY_ACTION_FOCUS;
  if (name == "blur") return WY_ACTION_BLUR;
  if (name == "activate") return WY_ACTION_ACTIVATE;
  if (name == "toggle") return WY_ACTION_TOGGLE;
  if (name == "set_value") return WY_ACTION_SET_VALUE;
  if (name == "increment") return WY_ACTION_INCREMENT;
  if (name == "decrement") return WY_ACTION_DECREMENT;
  if (name == "open") return WY_ACTION_OPEN;
  if (name == "close") return WY_ACTION_CLOSE;
  if (name == "dismiss") return WY_ACTION_DISMISS;
  if (name == "submit") return WY_ACTION_SUBMIT;
  if (name == "cancel") return WY_ACTION_CANCEL;
  if (name == "confirm") return WY_ACTION_CONFIRM;
  if (name == "select") return WY_ACTION_SELECT;
  if (name == "scroll_to") return WY_ACTION_SCROLL_TO;
  if (name == "scroll_by") return WY_ACTION_SCROLL_BY;
  if (name == "select_index") return WY_ACTION_SELECT_INDEX;
  if (name == "show") return WY_ACTION_SHOW;
  if (name == "hide") return WY_ACTION_HIDE;
  return 0;
}

bool JsonToWyValue(const JsonValue& value, wy_value* out, std::string* text_storage) {
  if (value.IsObject()) {
    const JsonValue* kind = value.Find("kind");
    if (kind == nullptr || !kind->IsString()) {
      return false;
    }
    const std::string& name = kind->string;
    if (name == "str") {
      const JsonValue* text = value.Find("text");
      if (text == nullptr || !text->IsString()) {
        return false;
      }
      *text_storage = text->string;
      *out = wy_value_str(text_storage->c_str(), static_cast<uint32_t>(text_storage->size()));
      return true;
    }
    if (name == "opaque") {
      const JsonValue* type = value.Find("type_id");
      const JsonValue* size = value.Find("size");
      const JsonValue* data = value.Find("data");
      if (type == nullptr || !type->IsString() || size == nullptr || !size->IsNumber() ||
          !std::isfinite(size->number) || size->number < 0.0 ||
          size->number > static_cast<double>(WY_VALUE_OPAQUE_MAX_BYTES) ||
          std::floor(size->number) != size->number || data == nullptr || !data->IsString()) {
        return false;
      }
      uint64_t type_id = 0;
      const std::string& type_text = type->string;
      const auto parsed =
          std::from_chars(type_text.data(), type_text.data() + type_text.size(), type_id);
      if (type_text.empty() || parsed.ec != std::errc() ||
          parsed.ptr != type_text.data() + type_text.size() || type_id == 0) {
        return false;
      }
      const uint64_t size_value = static_cast<uint64_t>(size->number);
      std::string decoded;
      if (!diag::DecodeHex(data->string, &decoded) || decoded.size() != size_value) {
        return false;
      }
      *text_storage = std::move(decoded);
      *out = wy_value_opaque(type_id, text_storage->empty() ? nullptr : &(*text_storage)[0],
                             size_value);
      out->flags = 0;
      return true;
    }
    const JsonValue* number = value.Find("number");
    if (name == "i64" || name == "index" || name == "duration_ms") {
      if (number == nullptr || !number->IsNumber()) return false;
      *out = wy_value_i64(static_cast<int64_t>(number->number));
      return true;
    }
    if (name == "u64") {
      if (number == nullptr || !number->IsNumber()) return false;
      *out = wy_value_u64(static_cast<uint64_t>(number->number));
      return true;
    }
    if (name == "f64") {
      if (number == nullptr || !number->IsNumber()) return false;
      *out = wy_value_f64(number->number);
      return true;
    }
    if (name == "bool" || name == "boolean") {
      const JsonValue* boolean = value.Find("boolean");
      if (boolean == nullptr || !boolean->IsBool()) return false;
      *out = wy_value_bool(boolean->boolean ? 1 : 0);
      return true;
    }
    return false;
  }
  if (value.IsNumber()) {
    *out = wy_value_f64(value.number);
    return true;
  }
  if (value.IsBool()) {
    *out = wy_value_bool(value.boolean ? 1 : 0);
    return true;
  }
  if (value.IsString()) {
    *text_storage = value.string;
    *out = wy_value_str(text_storage->c_str(), static_cast<uint32_t>(text_storage->size()));
    return true;
  }
  return false;
}

std::string TakeBuffer(wy_buffer* buffer) {
  if (buffer == nullptr) {
    return {};
  }
  uint32_t size = 0;
  const char* data = wy_buffer_data(buffer, &size);
  std::string text(data == nullptr ? "" : data, size);
  wy_buffer_release(buffer);
  return text;
}

bool AppendStoreValueJson(JsonWriter& out, const app::OwnedValue* stored, bool redact,
                          const char* reason) {
  if (stored == nullptr) {
    out.Null();
    return true;
  }
  if (redact) {
    diag::AppendRedactedValueJson(out, stored->value, reason);
  } else {
    diag::AppendValueJson(out, stored->value);
  }
  return true;
}

void AppendCheckpointValues(JsonWriter& out, const app::Runtime& runtime, bool strict,
                            const std::unordered_map<uint64_t, app::OwnedValue>& values,
                            uint32_t target, uint64_t id, bool all_sensitive = false) {
  out.BeginArray();
  std::vector<uint64_t> keys;
  keys.reserve(values.size());
  for (const auto& entry : values) {
    keys.push_back(entry.first);
  }
  std::sort(keys.begin(), keys.end());
  if (keys.size() > diag::kSnapshotItemLimit) {
    keys.resize(diag::kSnapshotItemLimit);
    out.MarkTruncated();
  }
  for (uint64_t key : keys) {
    const app::OwnedValue* stored = nullptr;
    const auto found = values.find(key);
    if (found != values.end()) {
      stored = &found->second;
    }
    const bool secret = runtime.IsSensitive(target, id, key) || all_sensitive;
    out.BeginObject();
    out.Key("key");
    out.UInt(key);
    out.Key("value");
    AppendStoreValueJson(out, stored, secret || strict, secret ? "secret" : "strict");
    out.EndObject();
  }
  out.EndArray();
}

bool SelectorDerivedSecret(const app::Runtime& runtime, const app::Selector& selector) {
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

bool BindingDerivedSecret(const app::Runtime& runtime, const app::Binding& binding) {
  if (runtime.IsSensitive(WY_DIAG_SENSITIVE_BINDING, binding.id, 0)) {
    return true;
  }
  if (binding.source == WY_BINDING_SOURCE_SELECTOR) {
    const auto selector = runtime.selectors.find(binding.selector);
    return selector != runtime.selectors.end() && SelectorDerivedSecret(runtime, selector->second);
  }
  return runtime.IsSensitive(WY_DIAG_SENSITIVE_STORE_FIELD, binding.slice, binding.key);
}

void AppendExcludedCheckpointSection(JsonWriter& out, const char* section, const char* reason) {
  out.BeginObject();
  out.Key("section");
  out.String(section);
  out.Key("reason");
  out.String(reason);
  out.EndObject();
}

bool CheckpointNodeIsSecured(const wy_context* ctx, const Node& node) {
  if ((node.a11y_flags & WY_A11Y_SECURE) != 0) {
    return true;
  }
  if (NodePropertySecretBound(ctx, node.id)) {
    return true;
  }
  if (node.a11y_role == WY_A11Y_ROLE_TEXT_INPUT &&
      (node.a11y_input_scope == WY_INPUT_SCOPE_PASSWORD ||
       node.a11y_input_scope == WY_INPUT_SCOPE_PASSWORD_VISIBLE ||
       node.a11y_input_scope == WY_INPUT_SCOPE_PIN)) {
    return true;
  }
  const ComponentData* data = DataFor(ctx, node.id);
  return data != nullptr && data->secure;
}

struct CheckpointSceneRef {
  bool window_scene = false;
  uint64_t window = 0;
  wy_context* ctx = nullptr;
};

std::vector<CheckpointSceneRef> CheckpointScenes(wy_app* app) {
  std::vector<CheckpointSceneRef> scenes;
  if (app == nullptr || app->runtime.context == nullptr) {
    return scenes;
  }
  scenes.push_back(CheckpointSceneRef{false, 0, app->runtime.context});
  std::vector<uint64_t> window_ids;
  for (const auto& entry : app->runtime.windows) {
    window_ids.push_back(entry.first);
  }
  std::sort(window_ids.begin(), window_ids.end());
  for (uint64_t window_id : window_ids) {
    const auto found = app->runtime.windows.find(window_id);
    if (found == app->runtime.windows.end()) {
      continue;
    }
    wy_window* native = found->second.native;
    if (native == nullptr || native->scene == nullptr || native->scene == app->runtime.context) {
      continue;
    }
    scenes.push_back(CheckpointSceneRef{true, window_id, native->scene});
  }
  return scenes;
}

wy_context* CheckpointSceneContext(const std::vector<CheckpointSceneRef>& scenes, bool window_scene,
                                   uint64_t window) {
  for (const CheckpointSceneRef& ref : scenes) {
    if (ref.window_scene == window_scene && ref.window == window && ref.ctx != nullptr) {
      return ref.ctx;
    }
  }
  return nullptr;
}

void CheckpointPageRoots(const app::Runtime& runtime, const wy_context* ctx,
                         std::unordered_set<wy_node>* roots) {
  for (const auto& entry : runtime.pages) {
    if (entry.second.destroyed || entry.second.root == 0 || entry.second.scene_context != ctx) {
      continue;
    }
    roots->insert(entry.second.root);
  }
}

void GatherCheckpointSceneNodes(const wy_context* ctx, const app::Runtime& runtime,
                                std::vector<wy_node>* out,
                                std::unordered_set<wy_node>* page_roots) {
  out->clear();
  page_roots->clear();
  if (ctx == nullptr) {
    return;
  }
  CheckpointPageRoots(runtime, ctx, page_roots);
  const wy_node root = SceneRoot(ctx);
  std::vector<wy_node> stack;
  if (root != 0) {
    stack.push_back(root);
  }
  while (!stack.empty()) {
    const wy_node id = stack.back();
    stack.pop_back();
    if (page_roots->find(id) != page_roots->end()) {
      continue;
    }
    const Node* node = FindNode(ctx, id);
    if (node == nullptr) {
      continue;
    }
    out->push_back(id);
    for (auto it = node->children.rbegin(); it != node->children.rend(); ++it) {
      stack.push_back(*it);
    }
  }
  std::sort(out->begin(), out->end());
}

void AppendCheckpointStyle(JsonWriter& out, const wy_style& style) {
  out.BeginObject();
  out.Key("display");
  out.Int(style.display);
  out.Key("position");
  out.Int(style.position);
  out.Key("box_sizing");
  out.Int(style.box_sizing);
  const struct {
    const char* name;
    const wy_length* value;
  } lengths[] = {
      {"width", &style.width},
      {"height", &style.height},
      {"left", &style.left},
      {"top", &style.top},
      {"right", &style.right},
      {"bottom", &style.bottom},
      {"min_width", &style.min_width},
      {"min_height", &style.min_height},
      {"max_width", &style.max_width},
      {"max_height", &style.max_height},
      {"flex_basis", &style.flex_basis},
  };
  for (const auto& entry : lengths) {
    out.Key(entry.name);
    out.BeginArray();
    out.Int(entry.value->kind);
    out.Double(entry.value->value);
    out.EndArray();
  }
  out.Key("margin");
  out.BeginArray();
  for (float value : style.margin) {
    out.Double(value);
  }
  out.EndArray();
  out.Key("padding");
  out.BeginArray();
  for (float value : style.padding) {
    out.Double(value);
  }
  out.EndArray();
  out.Key("border_width");
  out.BeginArray();
  for (float value : style.border_width) {
    out.Double(value);
  }
  out.EndArray();
  out.Key("background");
  diag::AppendColorJson(out, style.background);
  out.Key("border_color");
  diag::AppendColorJson(out, style.border_color);
  out.Key("border_radius");
  out.BeginArray();
  for (float value : style.border_radius) {
    out.Double(value);
  }
  out.EndArray();
  out.Key("gap");
  out.Double(style.gap);
  out.Key("flex_grow");
  out.Double(style.flex_grow);
  out.Key("flex_shrink");
  out.Double(style.flex_shrink);
  out.Key("align_items");
  out.Int(style.align_items);
  out.Key("align_self");
  out.Int(style.align_self);
  out.Key("justify_content");
  out.Int(style.justify_content);
  out.Key("overflow_x");
  out.Int(style.overflow_x);
  out.Key("overflow_y");
  out.Int(style.overflow_y);
  out.Key("opacity");
  out.Double(style.opacity);
  out.Key("z_index");
  out.Int(style.z_index);
  out.Key("transform");
  out.BeginArray();
  for (float value : style.transform) {
    out.Double(value);
  }
  out.EndArray();
  out.Key("cursor");
  out.Int(style.cursor);
  out.Key("blend_mode");
  out.Int(style.blend_mode);
  out.Key("blur_radius");
  out.Double(style.blur_radius);
  out.Key("shadow_color");
  diag::AppendColorJson(out, style.shadow_color);
  out.Key("shadow_offset");
  out.BeginArray();
  out.Double(style.shadow_offset_x);
  out.Double(style.shadow_offset_y);
  out.EndArray();
  out.Key("shadow_blur");
  out.Double(style.shadow_blur);
  out.Key("shadow_ambient_color");
  diag::AppendColorJson(out, style.shadow_ambient_color);
  out.Key("shadow_ambient_offset");
  out.BeginArray();
  out.Double(style.shadow_ambient_offset_x);
  out.Double(style.shadow_ambient_offset_y);
  out.EndArray();
  out.Key("shadow_ambient_blur");
  out.Double(style.shadow_ambient_blur);
  out.Key("transition_duration_ms");
  out.UInt(style.transition_duration_ms);
  out.Key("transition_delay_ms");
  out.UInt(style.transition_delay_ms);
  out.Key("transition_easing");
  out.Int(style.transition_easing);
  out.Key("transition_properties");
  out.UInt(style.transition_properties);
  out.Key("transition_flags");
  out.UInt(style.transition_flags);
  out.EndObject();
}

void AppendCheckpointTextStyle(JsonWriter& out, const wy_text_style& style) {
  const char* family_end =
      static_cast<const char*>(std::memchr(style.font_family, '\0', WY_FONT_FAMILY_MAX));
  out.BeginObject();
  out.Key("size");
  out.Double(style.size);
  out.Key("line_height");
  out.Double(style.line_height);
  out.Key("color");
  diag::AppendColorJson(out, style.color);
  out.Key("align");
  out.Int(style.align);
  out.Key("wrap");
  out.Int(style.wrap);
  out.Key("letter_spacing");
  out.Double(style.letter_spacing);
  out.Key("font_family");
  out.String(std::string_view(
      style.font_family, family_end != nullptr ? static_cast<size_t>(family_end - style.font_family)
                                               : static_cast<size_t>(WY_FONT_FAMILY_MAX)));
  out.Key("font_weight");
  out.Int(style.font_weight);
  out.Key("font_style");
  out.Int(style.font_style);
  out.EndObject();
}

uint32_t Component2DTextProperty(uint32_t type_id) {
  switch (type_id) {
    case WY_TYPE_TEXT:
    case WY_TYPE_INPUT:
    case WY_TYPE_TEXT_AREA:
    case WY_TYPE_BADGE:
    case WY_TYPE_TOOLTIP:
      return WY_PROP_TEXT;
    case WY_TYPE_BUTTON:
    case WY_TYPE_ICON_BUTTON:
    case WY_TYPE_CHECKBOX:
    case WY_TYPE_RADIO:
    case WY_TYPE_TOGGLE:
      return WY_PROP_LABEL;
    default:
      return 0;
  }
}

void AppendCheckpointParams(JsonWriter& out, const app::Runtime& runtime, bool strict,
                            const std::unordered_map<uint64_t, app::OwnedValue>& params) {
  out.BeginArray();
  std::vector<uint64_t> keys;
  keys.reserve(params.size());
  for (const auto& entry : params) {
    keys.push_back(entry.first);
  }
  std::sort(keys.begin(), keys.end());
  if (keys.size() > diag::kSnapshotItemLimit) {
    keys.resize(diag::kSnapshotItemLimit);
    out.MarkTruncated();
  }
  for (uint64_t key : keys) {
    const app::OwnedValue& value = params.at(key);
    out.BeginObject();
    out.Key("key");
    out.UInt(key);
    out.Key("value");
    AppendStoreValueJson(out, &value, strict, "strict");
    out.EndObject();
  }
  out.EndArray();
  (void)runtime;
}

void AppendCheckpointNavigation(JsonWriter& out, const app::Runtime& runtime, bool strict,
                                const app::NavigationStack& stack) {
  out.BeginArray();
  for (uint64_t page_id : stack.pages) {
    const auto page = runtime.pages.find(page_id);
    if (page == runtime.pages.end() || page->second.destroyed) {
      continue;
    }
    out.BeginObject();
    out.Key("page");
    out.UInt(page->second.id);
    out.Key("route");
    out.UInt(page->second.route);
    out.Key("params");
    AppendCheckpointParams(out, runtime, strict, page->second.params);
    out.EndObject();
  }
  out.EndArray();
}

void AppendCheckpointComponent2D(JsonWriter& out, const wy_context* ctx, const Node& node,
                                 const ComponentData& data, bool strict) {
  const bool secured = CheckpointNodeIsSecured(ctx, node);
  const bool text_redacted = !secured && strict;
  const uint32_t type_id = data.type_id;
  out.BeginObject();
  out.Key("id");
  out.UInt(node.id);
  out.Key("type_id");
  out.UInt(type_id);
  const uint32_t text_prop = Component2DTextProperty(type_id);
  if (text_prop != 0) {
    out.Key("text");
    if (secured || text_redacted) {
      out.Null();
    } else {
      out.String(data.text);
    }
    out.Key("text_secure_omitted");
    out.Bool(secured);
    out.Key("text_redacted");
    out.Bool(text_redacted);
  }
  if (type_id == WY_TYPE_INPUT || type_id == WY_TYPE_TEXT_AREA) {
    out.Key("secure");
    out.Bool(data.secure);
    out.Key("read_only");
    out.Bool(data.read_only);
    out.Key("multiline");
    out.Bool(data.multiline);
    if (type_id == WY_TYPE_TEXT_AREA) {
      out.Key("accept_tab");
      out.Bool(data.accept_tab);
    }
    if (!secured && !strict) {
      out.Key("placeholder");
      out.String(data.placeholder);
      out.Key("caret");
      out.Int(data.caret);
      out.Key("selection_start");
      out.Int(data.selection_start);
      out.Key("selection_end");
      out.Int(data.selection_end);
    }
  }
  if (type_id == WY_TYPE_CHECKBOX || type_id == WY_TYPE_RADIO || type_id == WY_TYPE_TOGGLE) {
    out.Key("checked");
    out.Bool(data.checked);
  }
  if (type_id == WY_TYPE_RANGE) {
    out.Key("value");
    out.Double(data.value);
    out.Key("min");
    out.Double(data.min_value);
    out.Key("max");
    out.Double(data.max_value);
    out.Key("step");
    out.Double(data.step);
  }
  if (type_id == WY_TYPE_PROGRESS_BAR || type_id == WY_TYPE_SPINNER) {
    out.Key("progress");
    out.Double(data.progress);
  }
  if (type_id == WY_TYPE_SCROLLBAR) {
    out.Key("value");
    out.Double(data.value);
    out.Key("min");
    out.Double(data.min_value);
    out.Key("max");
    out.Double(data.max_value);
  }
  if (type_id == WY_TYPE_SCROLL_AREA || type_id == WY_TYPE_LIST) {
    out.Key("max_offset");
    out.Double(data.max_offset);
    out.Key("offset");
    out.Double(data.offset);
  }
  if (type_id == WY_TYPE_LIST) {
    out.Key("selected_index");
    out.Int(data.selected_index);
  }
  if (type_id == WY_TYPE_TOOLTIP || type_id == WY_TYPE_MODAL || type_id == WY_TYPE_NOTIFICATION) {
    out.Key("open");
    out.Bool(data.open);
  }
  out.EndObject();
}

bool ReadCheckpointColor(const JsonValue& value, wy_color* out) {
  if (!value.IsArray() || value.array.size() != 4) {
    return false;
  }
  int64_t channels[4] = {};
  for (size_t index = 0; index < 4; ++index) {
    if (!value.array[index].IsNumber()) {
      return false;
    }
    const double number = value.array[index].number;
    if (!std::isfinite(number) || number < 0.0 || number > 255.0 ||
        number != static_cast<double>(static_cast<int64_t>(number))) {
      return false;
    }
    channels[index] = static_cast<int64_t>(number);
  }
  out->r = static_cast<uint8_t>(channels[0]);
  out->g = static_cast<uint8_t>(channels[1]);
  out->b = static_cast<uint8_t>(channels[2]);
  out->a = static_cast<uint8_t>(channels[3]);
  return true;
}

bool ReadCheckpointColorMember(const JsonValue& object, const char* key, wy_color* out) {
  const JsonValue* value = object.Find(key);
  return value != nullptr && ReadCheckpointColor(*value, out);
}

bool ReadCheckpointDoubleArray(const JsonValue& object, const char* key, double* out,
                               size_t count) {
  const JsonValue* value = object.Find(key);
  if (value == nullptr || !value->IsArray() || value->array.size() != count) {
    return false;
  }
  for (size_t index = 0; index < count; ++index) {
    if (!value->array[index].IsNumber() || !std::isfinite(value->array[index].number)) {
      return false;
    }
    out[index] = value->array[index].number;
  }
  return true;
}

bool ReadCheckpointFloatArray(const JsonValue& object, const char* key, float* out, size_t count) {
  double values[8] = {};
  if (count > sizeof(values) / sizeof(values[0]) ||
      !ReadCheckpointDoubleArray(object, key, values, count)) {
    return false;
  }
  for (size_t index = 0; index < count; ++index) {
    out[index] = static_cast<float>(values[index]);
  }
  return true;
}

bool ReadCheckpointLength(const JsonValue& object, const char* key, wy_length* out) {
  const JsonValue* value = object.Find(key);
  if (value == nullptr || !value->IsArray() || value->array.size() != 2 ||
      !value->array[0].IsNumber() || !value->array[1].IsNumber() ||
      !std::isfinite(value->array[1].number)) {
    return false;
  }
  out->kind = static_cast<int32_t>(value->array[0].number);
  out->value = static_cast<float>(value->array[1].number);
  return true;
}

bool ParseCheckpointStyle(const JsonValue& value, wy_style* out) {
  if (!value.IsObject() || out == nullptr) {
    return false;
  }
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  int64_t number = 0;
  if (!ReadInt(value, "display", &number)) return false;
  style.display = static_cast<int32_t>(number);
  if (!ReadInt(value, "position", &number)) return false;
  style.position = static_cast<int32_t>(number);
  if (!ReadInt(value, "box_sizing", &number)) return false;
  style.box_sizing = static_cast<int32_t>(number);
  const struct {
    const char* name;
    wy_length* value;
  } lengths[] = {
      {"width", &style.width},
      {"height", &style.height},
      {"left", &style.left},
      {"top", &style.top},
      {"right", &style.right},
      {"bottom", &style.bottom},
      {"min_width", &style.min_width},
      {"min_height", &style.min_height},
      {"max_width", &style.max_width},
      {"max_height", &style.max_height},
      {"flex_basis", &style.flex_basis},
  };
  for (const auto& entry : lengths) {
    if (!ReadCheckpointLength(value, entry.name, entry.value)) {
      return false;
    }
  }
  if (!ReadCheckpointFloatArray(value, "margin", style.margin, 4) ||
      !ReadCheckpointFloatArray(value, "padding", style.padding, 4) ||
      !ReadCheckpointFloatArray(value, "border_width", style.border_width, 4) ||
      !ReadCheckpointColorMember(value, "background", &style.background) ||
      !ReadCheckpointColorMember(value, "border_color", &style.border_color) ||
      !ReadCheckpointFloatArray(value, "border_radius", style.border_radius, 4)) {
    return false;
  }
  double scalar = 0.0;
  if (!ReadDouble(value, "gap", &scalar)) return false;
  style.gap = static_cast<float>(scalar);
  if (!ReadDouble(value, "flex_grow", &scalar)) return false;
  style.flex_grow = static_cast<float>(scalar);
  if (!ReadDouble(value, "flex_shrink", &scalar)) return false;
  style.flex_shrink = static_cast<float>(scalar);
  if (!ReadInt(value, "align_items", &number)) return false;
  style.align_items = static_cast<int32_t>(number);
  if (!ReadInt(value, "align_self", &number)) return false;
  style.align_self = static_cast<int32_t>(number);
  if (!ReadInt(value, "justify_content", &number)) return false;
  style.justify_content = static_cast<int32_t>(number);
  if (!ReadInt(value, "overflow_x", &number)) return false;
  style.overflow_x = static_cast<int32_t>(number);
  if (!ReadInt(value, "overflow_y", &number)) return false;
  style.overflow_y = static_cast<int32_t>(number);
  if (!ReadDouble(value, "opacity", &scalar)) return false;
  style.opacity = static_cast<float>(scalar);
  if (!ReadInt(value, "z_index", &number)) return false;
  style.z_index = static_cast<int32_t>(number);
  if (!ReadCheckpointFloatArray(value, "transform", style.transform, 6)) return false;
  if (!ReadInt(value, "cursor", &number)) return false;
  style.cursor = static_cast<int32_t>(number);
  if (!ReadInt(value, "blend_mode", &number)) return false;
  style.blend_mode = static_cast<int32_t>(number);
  if (!ReadDouble(value, "blur_radius", &scalar)) return false;
  style.blur_radius = static_cast<float>(scalar);
  if (!ReadCheckpointColorMember(value, "shadow_color", &style.shadow_color)) return false;
  double offset[2] = {};
  if (!ReadCheckpointDoubleArray(value, "shadow_offset", offset, 2)) return false;
  style.shadow_offset_x = static_cast<float>(offset[0]);
  style.shadow_offset_y = static_cast<float>(offset[1]);
  if (!ReadDouble(value, "shadow_blur", &scalar)) return false;
  style.shadow_blur = static_cast<float>(scalar);
  if (value.Find("shadow_ambient_color") != nullptr &&
      !ReadCheckpointColorMember(value, "shadow_ambient_color", &style.shadow_ambient_color)) {
    return false;
  }
  if (value.Find("shadow_ambient_offset") != nullptr) {
    if (!ReadCheckpointDoubleArray(value, "shadow_ambient_offset", offset, 2)) return false;
    style.shadow_ambient_offset_x = static_cast<float>(offset[0]);
    style.shadow_ambient_offset_y = static_cast<float>(offset[1]);
  }
  if (value.Find("shadow_ambient_blur") != nullptr) {
    if (!ReadDouble(value, "shadow_ambient_blur", &scalar)) return false;
    style.shadow_ambient_blur = static_cast<float>(scalar);
  }
  auto read_optional_u32 = [&](const char* key, uint32_t* out_value) {
    if (value.Find(key) == nullptr) {
      return true;
    }
    uint64_t integer = 0;
    if (!ReadUInt(value, key, &integer) || integer > UINT32_MAX) {
      return false;
    }
    *out_value = static_cast<uint32_t>(integer);
    return true;
  };
  if (!read_optional_u32("transition_duration_ms", &style.transition_duration_ms) ||
      !read_optional_u32("transition_delay_ms", &style.transition_delay_ms) ||
      !read_optional_u32("transition_properties", &style.transition_properties) ||
      !read_optional_u32("transition_flags", &style.transition_flags)) {
    return false;
  }
  if (value.Find("transition_easing") != nullptr) {
    if (!ReadInt(value, "transition_easing", &number)) return false;
    style.transition_easing = static_cast<int32_t>(number);
  }
  style.struct_size = sizeof(style);
  if (!ValidateStyle(style)) {
    return false;
  }
  *out = style;
  return true;
}

bool ParseCheckpointTextStyle(const JsonValue& value, wy_text_style* out) {
  if (!value.IsObject() || out == nullptr) {
    return false;
  }
  wy_text_style style = {};
  wy_text_style_init(&style);
  double number = 0.0;
  if (!ReadDouble(value, "size", &number)) return false;
  style.size = static_cast<float>(number);
  if (!ReadDouble(value, "line_height", &number)) return false;
  style.line_height = static_cast<float>(number);
  if (!ReadCheckpointColorMember(value, "color", &style.color)) return false;
  int64_t integer = 0;
  if (!ReadInt(value, "align", &integer)) return false;
  style.align = static_cast<int32_t>(integer);
  if (!ReadInt(value, "wrap", &integer)) return false;
  style.wrap = static_cast<int32_t>(integer);
  if (!ReadDouble(value, "letter_spacing", &number)) return false;
  style.letter_spacing = static_cast<float>(number);
  if (const JsonValue* family = value.Find("font_family"); family != nullptr) {
    if (!family->IsString() || family->string.size() >= WY_FONT_FAMILY_MAX) return false;
    std::memcpy(style.font_family, family->string.data(), family->string.size());
    style.font_family[family->string.size()] = '\0';
  }
  if (value.Find("font_weight") != nullptr) {
    if (!ReadInt(value, "font_weight", &integer)) return false;
    if (integer < 0 || integer > 1000) return false;
    style.font_weight = static_cast<int32_t>(integer);
  }
  if (value.Find("font_style") != nullptr) {
    if (!ReadInt(value, "font_style", &integer)) return false;
    if (integer < WY_FONT_STYLE_NORMAL || integer > WY_FONT_STYLE_OBLIQUE) return false;
    style.font_style = static_cast<int32_t>(integer);
  }
  style.struct_size = sizeof(style);
  if (!ValidateTextStyle(style)) {
    return false;
  }
  *out = style;
  return true;
}

void AppendCheckpointNodeState(JsonWriter& out, const wy_context* ctx,
                               const std::unordered_set<wy_node>& id_set, const Node& node,
                               bool strict) {
  const bool secured = CheckpointNodeIsSecured(ctx, node);
  const bool text_redacted = !secured && strict;
  out.BeginObject();
  out.Key("id");
  out.UInt(node.id);
  out.Key("parent");
  out.UInt(node.parent);
  out.Key("children");
  out.BeginArray();
  for (wy_node child : node.children) {
    if (child != 0 && id_set.find(child) != id_set.end()) {
      out.UInt(child);
    }
  }
  out.EndArray();
  out.Key("kind");
  out.Int(static_cast<int32_t>(node.kind));
  out.Key("visible");
  out.Bool(node.visible);
  out.Key("enabled");
  out.Bool(node.enabled);
  out.Key("debug_name");
  out.String(node.DebugName());
  out.Key("text");
  if (secured || text_redacted) {
    out.Null();
  } else {
    out.String(node.text);
  }
  out.Key("text_secure_omitted");
  out.Bool(secured);
  out.Key("text_redacted");
  out.Bool(text_redacted);
  out.Key("lazy");
  out.BeginArray();
  out.Int(static_cast<int32_t>(node.lazy_policy));
  out.Double(node.lazy_margin);
  out.EndArray();
  out.Key("estimated_size");
  out.BeginArray();
  out.Double(node.estimated_width);
  out.Double(node.estimated_height);
  out.EndArray();
  out.Key("a11y");
  out.BeginObject();
  out.Key("role");
  out.Int(node.a11y_role);
  out.Key("flags");
  out.UInt(node.a11y_flags);
  out.Key("input_scope");
  out.Int(node.a11y_input_scope);
  out.Key("value_min");
  out.Double(node.a11y_value_min);
  out.Key("value_max");
  out.Double(node.a11y_value_max);
  out.Key("value_now");
  out.Double(node.a11y_value_now);
  out.Key("name");
  if (secured || text_redacted) {
    out.Null();
  } else {
    out.String(node.A11yName());
  }
  out.Key("description");
  if (secured || text_redacted) {
    out.Null();
  } else {
    out.String(node.A11yDescription());
  }
  out.EndObject();
  out.EndObject();
}

std::string CheckpointJson(wy_app* app) {
  JsonWriter out;
  out.BeginObject();
  out.Key("schema");
  out.String("wenyi.state.checkpoint");
  out.Key("schema_version");
  out.UInt(3);
  out.Key("kind");
  out.String("state.checkpoint");
  out.Key("available");
  out.Bool(app != nullptr);
  if (app == nullptr) {
    out.Key("unavailable_reason");
    out.String("no-app");
    out.EndObject();
    return out.Take();
  }
  app::Runtime& runtime = app->runtime;
  const bool strict = runtime.redaction_mode == WY_DIAG_REDACTION_STRICT ||
                      (runtime.context != nullptr &&
                       runtime.context->app.redaction_mode == WY_DIAG_REDACTION_STRICT);
  out.Key("preconditions");
  out.BeginObject();
  out.Key("owner_thread");
  out.Bool(true);
  out.Key("requires");
  out.BeginArray();
  out.String("no-open-transaction");
  out.String("no-notification-dispatch");
  out.String("no-message-or-task-pump");
  out.String("no-navigation");
  out.String("no-component-build-or-effects");
  out.String("no-active-page-load");
  out.EndArray();
  out.EndObject();

  out.Key("stores");
  out.BeginArray();
  std::vector<uint64_t> slices;
  slices.reserve(runtime.slices.size());
  for (const auto& entry : runtime.slices) {
    slices.push_back(entry.first);
  }
  std::sort(slices.begin(), slices.end());
  if (slices.size() > diag::kSnapshotItemLimit) {
    slices.resize(diag::kSnapshotItemLimit);
    out.MarkTruncated();
  }
  for (uint64_t id : slices) {
    const app::Slice& slice = runtime.slices.at(id);
    out.BeginObject();
    out.Key("id");
    out.UInt(slice.id);
    out.Key("name");
    out.String(slice.name);
    out.Key("scope");
    out.UInt(slice.scope);
    out.Key("owner");
    out.UInt(slice.owner);
    out.Key("version");
    out.UInt(slice.version);
    out.Key("values");
    AppendCheckpointValues(out, runtime, strict, slice.values, WY_DIAG_SENSITIVE_STORE_FIELD,
                           slice.id);
    out.EndObject();
  }
  out.EndArray();

  out.Key("selectors");
  out.BeginArray();
  std::vector<uint64_t> selector_ids;
  selector_ids.reserve(runtime.selectors.size());
  for (const auto& entry : runtime.selectors) {
    selector_ids.push_back(entry.first);
  }
  std::sort(selector_ids.begin(), selector_ids.end());
  if (selector_ids.size() > diag::kSnapshotItemLimit) {
    selector_ids.resize(diag::kSnapshotItemLimit);
    out.MarkTruncated();
  }
  for (uint64_t id : selector_ids) {
    const app::Selector& selector = runtime.selectors.at(id);
    const bool secret = SelectorDerivedSecret(runtime, selector);
    out.BeginObject();
    out.Key("id");
    out.UInt(selector.id);
    out.Key("name");
    out.String(selector.name);
    out.Key("dirty");
    out.Bool(selector.dirty);
    out.Key("valid");
    out.Bool(selector.valid);
    out.Key("has_value");
    out.Bool(selector.has_value);
    out.Key("sensitive");
    out.Bool(secret);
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
    out.Key("value");
    if (selector.has_value) {
      if (secret || strict) {
        diag::AppendRedactedValueJson(out, selector.value.value, secret ? "secret" : "strict");
      } else {
        diag::AppendValueJson(out, selector.value.value);
      }
    } else {
      out.Null();
    }
    out.EndObject();
  }
  out.EndArray();

  out.Key("bindings");
  out.BeginArray();
  std::vector<uint64_t> binding_ids;
  binding_ids.reserve(runtime.bindings.size());
  for (const auto& entry : runtime.bindings) {
    binding_ids.push_back(entry.first);
  }
  std::sort(binding_ids.begin(), binding_ids.end());
  if (binding_ids.size() > diag::kSnapshotItemLimit) {
    binding_ids.resize(diag::kSnapshotItemLimit);
    out.MarkTruncated();
  }
  for (uint64_t id : binding_ids) {
    const app::Binding& binding = runtime.bindings.at(id);
    const bool secret = BindingDerivedSecret(runtime, binding);
    out.BeginObject();
    out.Key("id");
    out.UInt(binding.id);
    out.Key("source");
    out.String(binding.source == WY_BINDING_SOURCE_SELECTOR ? "selector" : "slice");
    out.Key("slice");
    out.UInt(binding.slice);
    out.Key("key");
    out.UInt(binding.key);
    out.Key("selector");
    out.UInt(binding.selector);
    out.Key("component");
    out.UInt(binding.component);
    out.Key("property");
    out.UInt(binding.property);
    out.Key("flags");
    out.UInt(binding.flags);
    out.Key("sensitive");
    out.Bool(secret);
    out.Key("has_applied");
    out.Bool(binding.has_applied);
    out.Key("applied");
    if (binding.has_applied) {
      if (secret || strict) {
        diag::AppendRedactedValueJson(out, binding.applied.value, secret ? "secret" : "strict");
      } else {
        diag::AppendValueJson(out, binding.applied.value);
      }
    } else {
      out.Null();
    }
    out.EndObject();
  }
  out.EndArray();

  out.Key("components");
  out.BeginArray();
  std::vector<uint64_t> instance_ids;
  instance_ids.reserve(runtime.component_instances.size());
  for (const auto& entry : runtime.component_instances) {
    if (!entry.second.destroyed) {
      instance_ids.push_back(entry.first);
    }
  }
  std::sort(instance_ids.begin(), instance_ids.end());
  if (instance_ids.size() > diag::kSnapshotItemLimit) {
    instance_ids.resize(diag::kSnapshotItemLimit);
    out.MarkTruncated();
  }
  for (uint64_t id : instance_ids) {
    const app::ComponentInstance& instance = runtime.component_instances.at(id);
    out.BeginObject();
    out.Key("id");
    out.UInt(instance.id);
    out.Key("definition");
    out.UInt(instance.definition);
    out.Key("key");
    out.UInt(instance.key);
    out.Key("owner");
    out.UInt(instance.owner);
    out.Key("parent_instance");
    out.UInt(instance.parent_instance);
    out.Key("props");
    AppendCheckpointValues(out, runtime, strict, instance.props, WY_DIAG_SENSITIVE_COMPONENT_PROP,
                           instance.id);
    out.Key("state");
    AppendCheckpointValues(out, runtime, strict, instance.state, WY_DIAG_SENSITIVE_COMPONENT_STATE,
                           instance.id);
    out.Key("context");
    AppendCheckpointValues(out, runtime, strict, instance.context,
                           WY_DIAG_SENSITIVE_COMPONENT_CONTEXT, instance.id);
    out.EndObject();
  }
  out.EndArray();

  out.Key("pages");
  out.BeginArray();
  std::vector<uint64_t> page_ids;
  page_ids.reserve(runtime.pages.size());
  for (const auto& entry : runtime.pages) {
    if (!entry.second.destroyed) {
      page_ids.push_back(entry.first);
    }
  }
  std::sort(page_ids.begin(), page_ids.end());
  if (page_ids.size() > diag::kSnapshotItemLimit) {
    page_ids.resize(diag::kSnapshotItemLimit);
    out.MarkTruncated();
  }
  for (uint64_t id : page_ids) {
    const app::Page& page = runtime.pages.at(id);
    out.BeginObject();
    out.Key("id");
    out.UInt(page.id);
    out.Key("route");
    out.UInt(page.route);
    out.Key("window");
    out.UInt(page.window);
    out.Key("active");
    out.Bool(page.active);
    out.Key("view");
    out.BeginObject();
    out.Key("captured");
    out.Bool(page.view.captured);
    out.Key("has_focus");
    out.Bool(page.view.has_focus);
    out.Key("focus_name");
    out.String(page.view.focus_name);
    out.Key("focus_key");
    out.UInt(page.view.focus_key);
    out.Key("focus_component");
    out.UInt(page.view.focus_component);
    out.Key("scroll");
    out.BeginArray();
    for (const app::PageScrollEntry& entry : page.view.scroll) {
      if (out.truncated()) {
        break;
      }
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
    out.EndObject();
  }
  out.EndArray();

  const std::vector<CheckpointSceneRef> scenes = CheckpointScenes(app);
  struct CapturedScene {
    CheckpointSceneRef ref;
    std::vector<wy_node> ids;
    std::unordered_set<wy_node> id_set;
  };
  std::vector<CapturedScene> captured_scenes;
  for (const CheckpointSceneRef& ref : scenes) {
    CapturedScene captured;
    captured.ref = ref;
    std::unordered_set<wy_node> page_roots;
    GatherCheckpointSceneNodes(ref.ctx, runtime, &captured.ids, &page_roots);
    captured.id_set.insert(captured.ids.begin(), captured.ids.end());
    captured_scenes.push_back(std::move(captured));
  }

  out.Key("scene");
  out.BeginArray();
  for (const CapturedScene& captured : captured_scenes) {
    out.BeginObject();
    out.Key("scene");
    out.String(captured.ref.window_scene ? "window" : "app");
    out.Key("window");
    out.UInt(captured.ref.window);
    out.Key("root");
    out.UInt(SceneRoot(captured.ref.ctx));
    out.Key("nodes");
    out.BeginArray();
    for (wy_node id : captured.ids) {
      if (out.truncated()) {
        break;
      }
      const Node* node = FindNode(captured.ref.ctx, id);
      if (node == nullptr) {
        continue;
      }
      AppendCheckpointNodeState(out, captured.ref.ctx, captured.id_set, *node, strict);
    }
    if (captured.ids.size() > diag::kSnapshotItemLimit) {
      out.MarkTruncated();
    }
    out.EndArray();
    out.EndObject();
  }
  out.EndArray();

  out.Key("style");
  out.BeginArray();
  for (const CapturedScene& captured : captured_scenes) {
    out.BeginObject();
    out.Key("scene");
    out.String(captured.ref.window_scene ? "window" : "app");
    out.Key("window");
    out.UInt(captured.ref.window);
    out.Key("nodes");
    out.BeginArray();
    for (wy_node id : captured.ids) {
      if (out.truncated()) {
        break;
      }
      const Node* node = FindNode(captured.ref.ctx, id);
      if (node == nullptr) {
        continue;
      }
      out.BeginObject();
      out.Key("id");
      out.UInt(node->id);
      out.Key("style");
      AppendCheckpointStyle(out, node->style);
      out.Key("text_style");
      const wy_text_style node_text_style = ToPublicTextStyle(*node);
      AppendCheckpointTextStyle(out, node_text_style);
      out.EndObject();
    }
    out.EndArray();
    out.EndObject();
  }
  out.EndArray();

  out.Key("layout");
  out.BeginArray();
  for (const CheckpointSceneRef& ref : scenes) {
    out.BeginObject();
    out.Key("scene");
    out.String(ref.window_scene ? "window" : "app");
    out.Key("window");
    out.UInt(ref.window);
    out.Key("logical_width");
    out.Int(ref.ctx->config.width);
    out.Key("logical_height");
    out.Int(ref.ctx->config.height);
    out.Key("page_zoom");
    out.Double(ref.ctx->page_zoom);
    out.Key("pinch_zoom");
    out.Double(ref.ctx->pinch_zoom);
    out.EndObject();
  }
  out.EndArray();

  out.Key("router");
  out.BeginObject();
  out.Key("app");
  out.BeginObject();
  out.Key("entries");
  AppendCheckpointNavigation(out, runtime, strict, runtime.app_navigation);
  out.Key("active_index");
  out.UInt(runtime.app_navigation.index);
  out.EndObject();
  out.Key("windows");
  out.BeginArray();
  for (uint64_t window_id : runtime.window_order) {
    const auto window = runtime.windows.find(window_id);
    if (window == runtime.windows.end()) {
      continue;
    }
    out.BeginObject();
    out.Key("window");
    out.UInt(window_id);
    out.Key("entries");
    AppendCheckpointNavigation(out, runtime, strict, window->second.navigation);
    out.Key("active_index");
    out.UInt(window->second.navigation.index);
    out.EndObject();
  }
  out.EndArray();
  out.EndObject();

  out.Key("windows");
  out.BeginArray();
  std::vector<uint64_t> window_ids;
  for (const auto& entry : runtime.windows) {
    window_ids.push_back(entry.first);
  }
  std::sort(window_ids.begin(), window_ids.end());
  for (uint64_t window_id : window_ids) {
    if (out.truncated()) {
      break;
    }
    const app::Window& window = runtime.windows.at(window_id);
    out.BeginObject();
    out.Key("id");
    out.UInt(window.id);
    out.Key("name");
    out.String(window.name);
    out.Key("parent");
    out.UInt(window.parent);
    out.Key("modal");
    out.UInt(window.modal);
    out.Key("state");
    out.UInt(window.state);
    out.Key("native_attached");
    out.Bool(window.native != nullptr);
    out.EndObject();
  }
  if (window_ids.size() > diag::kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();

  out.Key("components_2d");
  out.BeginArray();
  for (const CapturedScene& captured : captured_scenes) {
    for (wy_node id : captured.ids) {
      if (out.truncated()) {
        break;
      }
      const Node* node = FindNode(captured.ref.ctx, id);
      if (node == nullptr || node->extras == nullptr || node->extras->component == nullptr ||
          node->extras->component->type_id == 0) {
        continue;
      }
      out.BeginObject();
      out.Key("scene");
      out.String(captured.ref.window_scene ? "window" : "app");
      out.Key("window");
      out.UInt(captured.ref.window);
      out.Key("state");
      AppendCheckpointComponent2D(out, captured.ref.ctx, *node, *node->extras->component, strict);
      out.EndObject();
    }
  }
  out.EndArray();

  out.Key("messages");
  out.BeginObject();
  out.Key("queue");
  out.BeginArray();
  for (const app::QueuedMessage& message : runtime.message_queue) {
    out.BeginObject();
    if (message.kind == app::MessageRecordKind::kMessage) {
      out.Key("kind");
      out.String("message");
      out.Key("sender");
      out.UInt(message.sender);
      out.Key("target");
      out.UInt(message.target);
      out.Key("message");
      out.UInt(message.message);
      out.Key("broadcast");
      out.Bool(message.broadcast);
      out.Key("has_payload");
      out.Bool(message.has_payload);
      out.Key("payload");
      if (message.has_payload) {
        AppendStoreValueJson(out, &message.payload, strict, "strict");
      } else {
        out.Null();
      }
    } else {
      out.Key("kind");
      out.String(message.kind == app::MessageRecordKind::kRequest ? "request" : "reply");
      out.Key("callback_owned");
      out.Bool(true);
      out.Key("request");
      out.UInt(message.request);
      out.Key("sender");
      out.UInt(message.sender);
      out.Key("target");
      out.UInt(message.target);
      out.Key("message");
      out.UInt(message.message);
    }
    out.EndObject();
  }
  out.EndArray();
  out.Key("requests");
  out.BeginArray();
  std::vector<uint64_t> request_ids;
  for (const auto& entry : runtime.requests) {
    request_ids.push_back(entry.first);
  }
  std::sort(request_ids.begin(), request_ids.end());
  for (uint64_t request_id : request_ids) {
    const app::RequestRecord& request = runtime.requests.at(request_id);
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
    out.Key("callback_owned");
    out.Bool(true);
    out.EndObject();
  }
  out.EndArray();
  out.Key("subscriptions_captured");
  out.Bool(false);
  out.EndObject();

  out.Key("tasks");
  out.BeginObject();
  {
    std::lock_guard<std::mutex> lock(runtime.task_mutex);
    out.Key("callback_owned");
    out.Bool(true);
    out.Key("queue");
    out.BeginArray();
    for (uint64_t task_id : runtime.task_queue) {
      out.UInt(task_id);
    }
    out.EndArray();
    out.Key("tasks");
    out.BeginArray();
    std::vector<uint64_t> task_ids;
    for (const auto& entry : runtime.tasks) {
      task_ids.push_back(entry.first);
    }
    std::sort(task_ids.begin(), task_ids.end());
    for (uint64_t task_id : task_ids) {
      const app::Task& task = runtime.tasks.at(task_id);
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
      out.Key("callback_owned");
      out.Bool(true);
      out.EndObject();
    }
    out.EndArray();
    out.Key("clock_injected");
    out.Bool(runtime.clock_injected);
    out.Key("clock_initialized");
    out.Bool(runtime.clock_initialized);
    out.Key("last_clock_ns");
    out.UInt(runtime.last_clock_ns);
  }
  out.EndObject();

  out.Key("core");
  out.BeginObject();
  out.Key("focus");
  out.UInt(runtime.context == nullptr ? 0 : runtime.context->focused);
  out.EndObject();

  out.Key("restore");
  out.BeginObject();
  out.Key("supported");
  out.String("existing-objects-serializable-state-and-view");
  out.Key("sections");
  out.BeginArray();
  out.String("stores");
  out.String("selectors");
  out.String("bindings");
  out.String("components");
  out.String("pages");
  out.String("core-focus");
  out.String("scene-existing-nodes");
  out.String("style-existing-nodes");
  out.String("layout-viewport-and-zoom");
  out.String("router-stacks");
  out.String("windows-runtime-state");
  out.String("components-2d-properties");
  out.String("messages-plain-queue");
  out.EndArray();
  out.Key("non_restorable");
  out.BeginArray();
  AppendExcludedCheckpointSection(
      out, "scene-topology-recreation",
      "nodes-and-page-roots-cannot-be-created-destroyed-or-reparented; mismatches-rejected");
  AppendExcludedCheckpointSection(
      out, "page-root-subtrees",
      "page-roots-are-built-by-application-callbacks-and-restored-through-route-stacks");
  AppendExcludedCheckpointSection(
      out, "native-window-association-and-os-state",
      "native-window-handles-os-placement-dpi-focus-and-titlebar-state-are-not-serializable");
  AppendExcludedCheckpointSection(
      out, "message-subscriptions-requests-replies",
      "callbacks-correlation-handles-and-reply-functions-are-native-callback-owned");
  AppendExcludedCheckpointSection(
      out, "task-queue-and-timers",
      "task-callbacks-user-pointers-and-deadline-timers-are-callback-owned");
  AppendExcludedCheckpointSection(
      out, "selector-route-component-build-functions",
      "compute-build-effect-lifecycle-and-error-boundary-callbacks-are-native");
  AppendExcludedCheckpointSection(
      out, "component-state-style-tables-and-animations",
      "state-style-definitions-and-active-animation-handles-are-not-serialized");
  AppendExcludedCheckpointSection(out, "gpu-font-and-other-native-resources",
                                  "native-gpu-os-and-font-resources-are-not-serializable");
  AppendExcludedCheckpointSection(
      out, "derived-node-layout-rects",
      "computed-layout-is-recomputed-by-the-normal-layout-pass-after-style-viewport-restore");
  AppendExcludedCheckpointSection(
      out, "transient-input-pointer-hover-ime-recording",
      "volatile-interaction-input-ime-hover-and-debug-control-state-is-not-restored");
  AppendExcludedCheckpointSection(
      out, "secure-text-payloads",
      "secure-text-is-omitted-from-checkpoints-and-left-unchanged-on-restore");
  out.EndArray();
  out.EndObject();
  out.Key("truncated");
  out.Bool(out.truncated());
  out.EndObject();
  return out.Take();
}

struct CheckpointValuePlan {
  uint64_t key = 0;
  app::OwnedValue value;
};

struct CheckpointSelectorPlan {
  uint64_t id = 0;
  bool dirty = true;
  bool valid = true;
  bool has_value = false;
  uint64_t evaluations = 0;
  uint64_t last_evaluation_sequence = 0;
  app::OwnedValue value;
};

struct CheckpointComponentPlan {
  uint64_t id = 0;
  std::vector<CheckpointValuePlan> props;
  std::vector<CheckpointValuePlan> state;
  std::vector<CheckpointValuePlan> context;
};

struct CheckpointPagePlan {
  uint64_t id = 0;
  uint64_t route = 0;
  bool has_route = false;
  app::PageViewState view;
};

struct CheckpointStorePlan {
  uint64_t slice = 0;
  std::vector<CheckpointValuePlan> values;
};

struct CheckpointSceneNodePlan {
  wy_node id = 0;
  wy_node parent = 0;
  int32_t kind = 0;
  std::vector<wy_node> children;
  bool visible = true;
  bool enabled = true;
  std::string debug_name;
  bool has_text = false;
  bool text_secure_omitted = false;
  bool text_redacted = false;
  std::string text;
  int32_t lazy_policy = 0;
  float lazy_margin = 0.0f;
  float estimated_width = 0.0f;
  float estimated_height = 0.0f;
  bool has_a11y = false;
  int32_t a11y_role = 0;
  uint32_t a11y_flags = 0;
  int32_t a11y_scope = 0;
  float a11y_min = 0.0f;
  float a11y_max = 0.0f;
  float a11y_now = 0.0f;
  bool has_a11y_name = false;
  bool has_a11y_description = false;
  std::string a11y_name;
  std::string a11y_description;
  bool has_style = false;
  wy_style style = {};
  wy_text_style text_style = {};
};

struct CheckpointScenePlan {
  bool window_scene = false;
  uint64_t window = 0;
  wy_node root = 0;
  std::vector<CheckpointSceneNodePlan> nodes;
};

struct CheckpointLayoutPlan {
  bool window_scene = false;
  uint64_t window = 0;
  int32_t logical_width = 0;
  int32_t logical_height = 0;
  float page_zoom = 1.0f;
  float pinch_zoom = 1.0f;
};

struct CheckpointRouteParamPlan {
  uint64_t key = 0;
  app::OwnedValue value;
};

struct CheckpointRouteEntryPlan {
  uint64_t old_page = 0;
  uint64_t route = 0;
  std::vector<CheckpointRouteParamPlan> params;
};

struct CheckpointNavigationPlan {
  bool present = false;
  bool window_nav = false;
  uint64_t window = 0;
  std::vector<CheckpointRouteEntryPlan> entries;
  uint32_t active_index = 0;
};

struct CheckpointWindowPlan {
  uint64_t id = 0;
  std::string name;
  uint64_t parent = 0;
  uint32_t modal = 0;
  uint32_t state = 0;
  bool native_attached = false;
};

struct CheckpointComponent2DPlan {
  wy_node id = 0;
  uint32_t type_id = 0;
  bool has_text = false;
  bool text_secure_omitted = false;
  bool text_redacted = false;
  std::string text;
  bool has_placeholder = false;
  std::string placeholder;
  bool has_secure = false;
  bool secure = false;
  bool has_read_only = false;
  bool read_only = false;
  bool has_multiline = false;
  bool multiline = false;
  bool has_accept_tab = false;
  bool accept_tab = false;
  bool has_caret = false;
  int64_t caret = 0;
  bool has_selection_start = false;
  int64_t selection_start = 0;
  bool has_selection_end = false;
  int64_t selection_end = 0;
  bool has_checked = false;
  bool checked = false;
  bool has_value = false;
  double value = 0.0;
  bool has_min = false;
  double min_value = 0.0;
  bool has_max = false;
  double max_value = 0.0;
  bool has_step = false;
  double step = 0.0;
  bool has_progress = false;
  double progress = 0.0;
  bool has_offset = false;
  double offset = 0.0;
  bool has_max_offset = false;
  double max_offset = 0.0;
  bool has_selected_index = false;
  int64_t selected_index = -1;
  bool has_open = false;
  bool open = false;
};

struct CheckpointMessagePlan {
  uint64_t sender = 0;
  uint64_t target = 0;
  uint64_t message = 0;
  bool broadcast = false;
  bool has_payload = false;
  app::OwnedValue payload;
};

struct CheckpointMessagesPlan {
  bool present = false;
  std::vector<CheckpointMessagePlan> queue;
};

bool RejectCheckpointValue(const JsonValue& value, wy_status* status) {
  if (!value.IsObject()) {
    return false;
  }
  const JsonValue* redacted = value.Find("redacted");
  if (redacted != nullptr && redacted->IsBool() && redacted->boolean) {
    *status = WY_ERR_SECURE;
    return true;
  }
  const JsonValue* kind = value.Find("kind");
  if (kind != nullptr && kind->IsString() &&
      (kind->string == "handle" || kind->string == "pointer" || kind->string == "gpu_handle" ||
       kind->string == "native_handle")) {
    *status = WY_ERR_UNSUPPORTED;
    return true;
  }
  return false;
}

bool ReadOptionalCheckpointString(const JsonValue& object, const char* key, bool* present,
                                  std::string* out) {
  const JsonValue* value = object.Find(key);
  if (value == nullptr || value->IsNull()) {
    *present = false;
    return true;
  }
  if (!value->IsString()) {
    return false;
  }
  *present = true;
  *out = value->string;
  return true;
}

bool ParseCheckpointSceneNode(const JsonValue& entry, CheckpointSceneNodePlan* plan,
                              wy_status* status) {
  if (!entry.IsObject()) {
    *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  uint64_t id = 0;
  uint64_t parent = 0;
  int64_t kind = 0;
  if (!ReadUInt(entry, "id", &id) || id == 0 || !ReadUInt(entry, "parent", &parent) ||
      !ReadInt(entry, "kind", &kind)) {
    *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  if (entry.Find("children") == nullptr || !entry.Find("children")->IsArray() ||
      entry.Find("children")->array.size() > diag::kSnapshotItemLimit) {
    *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  plan->id = id;
  plan->parent = parent;
  plan->kind = static_cast<int32_t>(kind);
  for (const JsonValue& child : entry.Find("children")->array) {
    if (!child.IsNumber() || child.number <= 0.0 || child.number > 18446744073709551615.0) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    plan->children.push_back(static_cast<wy_node>(child.number));
  }
  plan->visible = ReadBool(entry, "visible", true);
  plan->enabled = ReadBool(entry, "enabled", true);
  plan->debug_name = ReadStringOr(entry, "debug_name", "");
  const JsonValue* text = entry.Find("text");
  plan->text_secure_omitted = ReadBool(entry, "text_secure_omitted", false);
  plan->text_redacted = ReadBool(entry, "text_redacted", false);
  if (plan->text_redacted && !plan->text_secure_omitted) {
    *status = WY_ERR_SECURE;
    return false;
  }
  if (text != nullptr && !text->IsNull()) {
    if (!text->IsString()) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    plan->has_text = true;
    plan->text = text->string;
  }
  double numbers[2] = {};
  if (!ReadCheckpointDoubleArray(entry, "lazy", numbers, 2) ||
      numbers[0] < static_cast<double>(WY_LAZY_NORMAL) ||
      numbers[0] > static_cast<double>(WY_LAZY_VIRTUALIZED) || numbers[1] < 0.0) {
    *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  plan->lazy_policy = static_cast<int32_t>(numbers[0]);
  plan->lazy_margin = static_cast<float>(numbers[1]);
  if (!ReadCheckpointDoubleArray(entry, "estimated_size", numbers, 2) || numbers[0] < 0.0 ||
      numbers[1] < 0.0) {
    *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  plan->estimated_width = static_cast<float>(numbers[0]);
  plan->estimated_height = static_cast<float>(numbers[1]);
  const JsonValue* a11y = entry.Find("a11y");
  if (a11y != nullptr && !a11y->IsNull()) {
    if (!a11y->IsObject()) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    int64_t role = 0;
    int64_t input_scope = 0;
    uint64_t flags = 0;
    double value_min = 0.0;
    double value_max = 0.0;
    double value_now = 0.0;
    if (!ReadInt(*a11y, "role", &role) || role < WY_A11Y_ROLE_NONE ||
        role > WY_A11Y_ROLE_MENU_ITEM || !ReadUInt(*a11y, "flags", &flags) ||
        !ReadInt(*a11y, "input_scope", &input_scope) || input_scope < WY_INPUT_SCOPE_TEXT ||
        input_scope > WY_INPUT_SCOPE_PIN || !ReadDouble(*a11y, "value_min", &value_min) ||
        !ReadDouble(*a11y, "value_max", &value_max) ||
        !ReadDouble(*a11y, "value_now", &value_now) || value_min > value_max) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    plan->has_a11y = true;
    plan->a11y_role = static_cast<int32_t>(role);
    plan->a11y_flags = static_cast<uint32_t>(flags);
    plan->a11y_scope = static_cast<int32_t>(input_scope);
    plan->a11y_min = static_cast<float>(value_min);
    plan->a11y_max = static_cast<float>(value_max);
    plan->a11y_now = static_cast<float>(value_now);
    if (!ReadOptionalCheckpointString(*a11y, "name", &plan->has_a11y_name, &plan->a11y_name) ||
        !ReadOptionalCheckpointString(*a11y, "description", &plan->has_a11y_description,
                                      &plan->a11y_description)) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
  }
  return true;
}

bool ParseCheckpointSceneSection(const JsonValue& section, std::vector<CheckpointScenePlan>* out,
                                 wy_status* status) {
  if (!section.IsArray() || section.array.size() > diag::kSnapshotItemLimit) {
    *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  for (const JsonValue& scene_value : section.array) {
    if (!scene_value.IsObject()) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    const std::string scene_kind = ReadStringOr(scene_value, "scene", "");
    uint64_t window = 0;
    uint64_t root = 0;
    if ((scene_kind != "app" && scene_kind != "window") ||
        !ReadUInt(scene_value, "window", &window) || !ReadUInt(scene_value, "root", &root)) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    const JsonValue* nodes = scene_value.Find("nodes");
    if (nodes == nullptr || !nodes->IsArray() || nodes->array.size() > diag::kSnapshotItemLimit) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    CheckpointScenePlan plan;
    plan.window_scene = scene_kind == "window";
    plan.window = window;
    plan.root = root;
    std::unordered_set<wy_node> seen;
    for (const JsonValue& entry : nodes->array) {
      CheckpointSceneNodePlan node_plan;
      if (!ParseCheckpointSceneNode(entry, &node_plan, status)) {
        return false;
      }
      if (!seen.insert(node_plan.id).second) {
        *status = WY_ERR_INVALID_ARGUMENT;
        return false;
      }
      plan.nodes.push_back(std::move(node_plan));
    }
    out->push_back(std::move(plan));
  }
  return true;
}

bool ParseCheckpointStyleSection(const JsonValue& section, std::vector<CheckpointScenePlan>* scenes,
                                 wy_status* status) {
  if (!section.IsArray() || section.array.size() > diag::kSnapshotItemLimit) {
    *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  for (const JsonValue& scene_value : section.array) {
    if (!scene_value.IsObject()) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    const std::string scene_kind = ReadStringOr(scene_value, "scene", "");
    uint64_t window = 0;
    if ((scene_kind != "app" && scene_kind != "window") ||
        !ReadUInt(scene_value, "window", &window)) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    CheckpointScenePlan* scene_plan = nullptr;
    for (CheckpointScenePlan& candidate : *scenes) {
      if (candidate.window_scene == (scene_kind == "window") && candidate.window == window) {
        scene_plan = &candidate;
        break;
      }
    }
    if (scene_plan == nullptr) {
      *status = WY_ERR_INVALID_STATE;
      return false;
    }
    const JsonValue* nodes = scene_value.Find("nodes");
    if (nodes == nullptr || !nodes->IsArray() || nodes->array.size() > diag::kSnapshotItemLimit) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    for (const JsonValue& entry : nodes->array) {
      if (!entry.IsObject()) {
        *status = WY_ERR_INVALID_ARGUMENT;
        return false;
      }
      uint64_t id = 0;
      const JsonValue* style = entry.Find("style");
      const JsonValue* text_style = entry.Find("text_style");
      if (!ReadUInt(entry, "id", &id) || id == 0 || style == nullptr || text_style == nullptr) {
        *status = WY_ERR_INVALID_ARGUMENT;
        return false;
      }
      CheckpointSceneNodePlan* node_plan = nullptr;
      for (CheckpointSceneNodePlan& candidate : scene_plan->nodes) {
        if (candidate.id == id) {
          node_plan = &candidate;
          break;
        }
      }
      if (node_plan == nullptr || node_plan->has_style) {
        *status = WY_ERR_INVALID_ARGUMENT;
        return false;
      }
      if (!ParseCheckpointStyle(*style, &node_plan->style) ||
          !ParseCheckpointTextStyle(*text_style, &node_plan->text_style)) {
        *status = WY_ERR_INVALID_ARGUMENT;
        return false;
      }
      node_plan->has_style = true;
    }
  }
  return true;
}

bool ParseCheckpointLayoutSection(const JsonValue& section, std::vector<CheckpointLayoutPlan>* out,
                                  wy_status* status) {
  if (!section.IsArray() || section.array.size() > diag::kSnapshotItemLimit) {
    *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  for (const JsonValue& entry : section.array) {
    if (!entry.IsObject()) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    const std::string scene_kind = ReadStringOr(entry, "scene", "");
    uint64_t window = 0;
    int64_t width = 0;
    int64_t height = 0;
    double page_zoom = 0.0;
    double pinch_zoom = 0.0;
    if ((scene_kind != "app" && scene_kind != "window") || !ReadUInt(entry, "window", &window) ||
        !ReadInt(entry, "logical_width", &width) || !ReadInt(entry, "logical_height", &height) ||
        width <= 0 || height <= 0 || width > 8192 || height > 8192 ||
        !ReadDouble(entry, "page_zoom", &page_zoom) ||
        !ReadDouble(entry, "pinch_zoom", &pinch_zoom) || page_zoom < 0.1 || page_zoom > 8.0 ||
        pinch_zoom < 0.1 || pinch_zoom > 8.0) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    CheckpointLayoutPlan plan;
    plan.window_scene = scene_kind == "window";
    plan.window = window;
    plan.logical_width = static_cast<int32_t>(width);
    plan.logical_height = static_cast<int32_t>(height);
    plan.page_zoom = static_cast<float>(page_zoom);
    plan.pinch_zoom = static_cast<float>(pinch_zoom);
    out->push_back(plan);
  }
  return true;
}

bool ParseCheckpointNavigationEntries(const JsonValue& entries, const app::Runtime& runtime,
                                      CheckpointNavigationPlan* plan, wy_status* status) {
  if (!entries.IsArray() || entries.array.size() > diag::kSnapshotItemLimit) {
    *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  for (const JsonValue& entry : entries.array) {
    if (!entry.IsObject()) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    uint64_t old_page = 0;
    uint64_t route_id = 0;
    if (!ReadUInt(entry, "page", &old_page) || !ReadUInt(entry, "route", &route_id) ||
        route_id == 0) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    const auto route = runtime.routes.find(route_id);
    if (route == runtime.routes.end() || !route->second.valid) {
      *status = WY_ERR_NOT_FOUND;
      return false;
    }
    const JsonValue* params = entry.Find("params");
    if (params == nullptr || !params->IsArray() ||
        params->array.size() > diag::kSnapshotItemLimit) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    CheckpointRouteEntryPlan route_plan;
    route_plan.old_page = old_page;
    route_plan.route = route_id;
    std::unordered_set<uint64_t> seen_keys;
    for (const JsonValue& param : params->array) {
      if (!param.IsObject()) {
        *status = WY_ERR_INVALID_ARGUMENT;
        return false;
      }
      uint64_t key = 0;
      const JsonValue* value = param.Find("value");
      if (!ReadUInt(param, "key", &key) || key == 0 || value == nullptr ||
          !seen_keys.insert(key).second) {
        *status = WY_ERR_INVALID_ARGUMENT;
        return false;
      }
      if (!route->second.params.fields.empty() && route->second.params.FindField(key) == nullptr) {
        *status = WY_ERR_INVALID_STATE;
        return false;
      }
      wy_status reject = WY_OK;
      if (RejectCheckpointValue(*value, &reject)) {
        *status = reject;
        return false;
      }
      wy_value converted = wy_value_zero();
      std::string storage;
      if (!JsonToWyValue(*value, &converted, &storage)) {
        *status = WY_ERR_INVALID_ARGUMENT;
        return false;
      }
      if (converted.kind == WY_VALUE_HANDLE || converted.kind == WY_VALUE_POINTER) {
        *status = WY_ERR_UNSUPPORTED;
        return false;
      }
      CheckpointRouteParamPlan param_plan;
      param_plan.key = key;
      const wy_status set_status = param_plan.value.Set(converted);
      if (set_status != WY_OK) {
        *status = set_status;
        return false;
      }
      route_plan.params.push_back(std::move(param_plan));
    }
    plan->entries.push_back(std::move(route_plan));
  }
  return true;
}

bool ParseCheckpointRouterSection(const JsonValue& section, const app::Runtime& runtime,
                                  std::vector<CheckpointNavigationPlan>* out, wy_status* status) {
  if (!section.IsObject()) {
    *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  const JsonValue* app = section.Find("app");
  if (app == nullptr || !app->IsObject()) {
    *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  CheckpointNavigationPlan app_plan;
  app_plan.present = true;
  uint64_t active_index = 0;
  const JsonValue* entries = app->Find("entries");
  if (entries == nullptr || !ReadUInt(*app, "active_index", &active_index) ||
      !ParseCheckpointNavigationEntries(*entries, runtime, &app_plan, status)) {
    if (*status == WY_OK) *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  if ((app_plan.entries.empty() && active_index != 0) ||
      (!app_plan.entries.empty() && active_index >= app_plan.entries.size())) {
    *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  app_plan.active_index = static_cast<uint32_t>(active_index);
  out->push_back(std::move(app_plan));
  const JsonValue* windows = section.Find("windows");
  if (windows != nullptr) {
    if (!windows->IsArray() || windows->array.size() > diag::kSnapshotItemLimit) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    for (const JsonValue& window_value : windows->array) {
      if (!window_value.IsObject()) {
        *status = WY_ERR_INVALID_ARGUMENT;
        return false;
      }
      uint64_t window_id = 0;
      const JsonValue* window_entries = window_value.Find("entries");
      if (!ReadUInt(window_value, "window", &window_id) || window_id == 0 ||
          window_entries == nullptr || !ReadUInt(window_value, "active_index", &active_index)) {
        *status = WY_ERR_INVALID_ARGUMENT;
        return false;
      }
      CheckpointNavigationPlan window_plan;
      window_plan.present = true;
      window_plan.window_nav = true;
      window_plan.window = window_id;
      if (!ParseCheckpointNavigationEntries(*window_entries, runtime, &window_plan, status)) {
        return false;
      }
      if ((window_plan.entries.empty() && active_index != 0) ||
          (!window_plan.entries.empty() && active_index >= window_plan.entries.size())) {
        *status = WY_ERR_INVALID_ARGUMENT;
        return false;
      }
      window_plan.active_index = static_cast<uint32_t>(active_index);
      out->push_back(std::move(window_plan));
    }
  }
  return true;
}

bool ParseCheckpointWindowsSection(const JsonValue& section, std::vector<CheckpointWindowPlan>* out,
                                   wy_status* status) {
  if (!section.IsArray() || section.array.size() > diag::kSnapshotItemLimit) {
    *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  std::unordered_set<uint64_t> seen;
  for (const JsonValue& entry : section.array) {
    if (!entry.IsObject()) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    uint64_t id = 0;
    uint64_t parent = 0;
    uint64_t modal = 0;
    uint64_t state = 0;
    if (!ReadUInt(entry, "id", &id) || id == 0 || !ReadUInt(entry, "parent", &parent) ||
        !ReadUInt(entry, "modal", &modal) || modal > 1 || !ReadUInt(entry, "state", &state) ||
        state > WY_APP_WINDOW_STATE_CLOSE_REQUESTED || !seen.insert(id).second) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    CheckpointWindowPlan plan;
    plan.id = id;
    plan.name = ReadStringOr(entry, "name", "");
    plan.parent = parent;
    plan.modal = static_cast<uint32_t>(modal);
    plan.state = static_cast<uint32_t>(state);
    const JsonValue* native = entry.Find("native_attached");
    if (native == nullptr || !native->IsBool()) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    plan.native_attached = native->boolean;
    out->push_back(std::move(plan));
  }
  return true;
}

bool ReadCheckpointOptionalDouble(const JsonValue& object, const char* key, bool* present,
                                  double* out) {
  const JsonValue* value = object.Find(key);
  if (value == nullptr) {
    *present = false;
    return true;
  }
  if (!value->IsNumber() || !std::isfinite(value->number)) {
    return false;
  }
  *present = true;
  *out = value->number;
  return true;
}

bool ReadCheckpointOptionalInt(const JsonValue& object, const char* key, bool* present,
                               int64_t* out) {
  const JsonValue* value = object.Find(key);
  if (value == nullptr) {
    *present = false;
    return true;
  }
  if (!value->IsNumber() || !std::isfinite(value->number)) {
    return false;
  }
  *present = true;
  *out = static_cast<int64_t>(value->number);
  return true;
}

bool ReadCheckpointOptionalBool(const JsonValue& object, const char* key, bool* present,
                                bool* out) {
  const JsonValue* value = object.Find(key);
  if (value == nullptr) {
    *present = false;
    return true;
  }
  if (!value->IsBool()) {
    return false;
  }
  *present = true;
  *out = value->boolean;
  return true;
}

bool ParseCheckpointComponent2DSection(const JsonValue& section,
                                       std::vector<CheckpointComponent2DPlan>* out,
                                       wy_status* status) {
  if (!section.IsArray() || section.array.size() > diag::kSnapshotItemLimit) {
    *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  std::unordered_set<wy_node> seen;
  for (const JsonValue& wrapper : section.array) {
    if (!wrapper.IsObject()) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    const JsonValue* state = wrapper.Find("state");
    if (state == nullptr || !state->IsObject()) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    uint64_t id = 0;
    uint64_t type_id = 0;
    if (!ReadUInt(*state, "id", &id) || id == 0 || !ReadUInt(*state, "type_id", &type_id) ||
        !seen.insert(id).second) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    CheckpointComponent2DPlan plan;
    plan.id = id;
    plan.type_id = static_cast<uint32_t>(type_id);
    const JsonValue* text = state->Find("text");
    plan.text_secure_omitted = ReadBool(*state, "text_secure_omitted", false);
    plan.text_redacted = ReadBool(*state, "text_redacted", false);
    if (plan.text_redacted && !plan.text_secure_omitted) {
      *status = WY_ERR_SECURE;
      return false;
    }
    if (text != nullptr && !text->IsNull()) {
      if (!text->IsString()) {
        *status = WY_ERR_INVALID_ARGUMENT;
        return false;
      }
      plan.has_text = true;
      plan.text = text->string;
    }
    bool present = false;
    std::string string_value;
    if (!ReadOptionalCheckpointString(*state, "placeholder", &present, &string_value)) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    plan.has_placeholder = present;
    plan.placeholder = string_value;
    if (!ReadCheckpointOptionalBool(*state, "secure", &plan.has_secure, &plan.secure) ||
        !ReadCheckpointOptionalBool(*state, "read_only", &plan.has_read_only, &plan.read_only) ||
        !ReadCheckpointOptionalBool(*state, "multiline", &plan.has_multiline, &plan.multiline) ||
        !ReadCheckpointOptionalBool(*state, "accept_tab", &plan.has_accept_tab, &plan.accept_tab) ||
        !ReadCheckpointOptionalBool(*state, "checked", &plan.has_checked, &plan.checked) ||
        !ReadCheckpointOptionalBool(*state, "open", &plan.has_open, &plan.open) ||
        !ReadCheckpointOptionalInt(*state, "caret", &plan.has_caret, &plan.caret) ||
        !ReadCheckpointOptionalInt(*state, "selection_start", &plan.has_selection_start,
                                   &plan.selection_start) ||
        !ReadCheckpointOptionalInt(*state, "selection_end", &plan.has_selection_end,
                                   &plan.selection_end) ||
        !ReadCheckpointOptionalInt(*state, "selected_index", &plan.has_selected_index,
                                   &plan.selected_index) ||
        !ReadCheckpointOptionalDouble(*state, "value", &plan.has_value, &plan.value) ||
        !ReadCheckpointOptionalDouble(*state, "min", &plan.has_min, &plan.min_value) ||
        !ReadCheckpointOptionalDouble(*state, "max", &plan.has_max, &plan.max_value) ||
        !ReadCheckpointOptionalDouble(*state, "step", &plan.has_step, &plan.step) ||
        !ReadCheckpointOptionalDouble(*state, "progress", &plan.has_progress, &plan.progress) ||
        !ReadCheckpointOptionalDouble(*state, "offset", &plan.has_offset, &plan.offset) ||
        !ReadCheckpointOptionalDouble(*state, "max_offset", &plan.has_max_offset,
                                      &plan.max_offset)) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    if ((plan.has_offset && plan.offset < 0.0) || (plan.has_max_offset && plan.max_offset < 0.0) ||
        (plan.has_step && plan.step < 0.0) || (plan.has_caret && plan.caret < 0) ||
        (plan.has_selection_start && plan.selection_start < 0) ||
        (plan.has_selection_end && plan.selection_end < 0) ||
        (plan.has_selected_index && plan.selected_index < -1)) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    out->push_back(std::move(plan));
  }
  return true;
}

bool ParseCheckpointMessagesSection(const JsonValue& section, const app::Runtime& runtime,
                                    CheckpointMessagesPlan* out, wy_status* status) {
  if (!section.IsObject()) {
    *status = WY_ERR_UNSUPPORTED;
    return false;
  }
  out->present = true;
  for (const diag::JsonMember& member : section.object) {
    if (member.key == "subscriptions" || member.key == "callbacks") {
      const bool empty = member.value.IsNull() ||
                         (member.value.IsArray() && member.value.array.empty()) ||
                         (member.value.IsObject() && member.value.object.empty());
      if (!empty) {
        *status = WY_ERR_UNSUPPORTED;
        return false;
      }
    }
  }
  const JsonValue* requests = section.Find("requests");
  if (requests != nullptr) {
    if (!requests->IsArray() || requests->array.size() > diag::kSnapshotItemLimit) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    if (!requests->array.empty()) {
      *status = WY_ERR_UNSUPPORTED;
      return false;
    }
  }
  const JsonValue* queue = section.Find("queue");
  if (queue == nullptr || !queue->IsArray() || queue->array.size() > diag::kSnapshotItemLimit) {
    *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  for (const JsonValue& entry : queue->array) {
    if (!entry.IsObject()) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    if (ReadBool(entry, "callback_owned", false)) {
      *status = WY_ERR_UNSUPPORTED;
      return false;
    }
    const std::string kind = ReadStringOr(entry, "kind", "");
    if (kind != "message") {
      *status = WY_ERR_UNSUPPORTED;
      return false;
    }
    uint64_t sender = 0;
    uint64_t target = 0;
    uint64_t message = 0;
    if (!ReadUInt(entry, "sender", &sender) || !ReadUInt(entry, "target", &target) ||
        !ReadUInt(entry, "message", &message) || message == 0 || message == WY_APP_MESSAGE_ANY) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    if ((sender != 0 && runtime.windows.find(sender) == runtime.windows.end()) ||
        (target != 0 && runtime.windows.find(target) == runtime.windows.end())) {
      *status = WY_ERR_INVALID_STATE;
      return false;
    }
    CheckpointMessagePlan plan;
    plan.sender = sender;
    plan.target = target;
    plan.message = message;
    plan.broadcast = ReadBool(entry, "broadcast", false);
    plan.has_payload = ReadBool(entry, "has_payload", false);
    const JsonValue* payload = entry.Find("payload");
    if (plan.has_payload) {
      if (payload == nullptr) {
        *status = WY_ERR_INVALID_ARGUMENT;
        return false;
      }
      wy_status reject = WY_OK;
      if (RejectCheckpointValue(*payload, &reject)) {
        *status = reject;
        return false;
      }
      wy_value converted = wy_value_zero();
      std::string storage;
      if (!JsonToWyValue(*payload, &converted, &storage)) {
        *status = WY_ERR_INVALID_ARGUMENT;
        return false;
      }
      if (converted.kind == WY_VALUE_HANDLE || converted.kind == WY_VALUE_POINTER) {
        *status = WY_ERR_UNSUPPORTED;
        return false;
      }
      const wy_status set_status = plan.payload.Set(converted);
      if (set_status != WY_OK) {
        *status = set_status;
        return false;
      }
    } else if (payload != nullptr && !payload->IsNull()) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    out->queue.push_back(std::move(plan));
  }
  return true;
}

bool ParseCheckpointTasksSection(const JsonValue& section, wy_status* status) {
  if (!section.IsObject()) {
    *status = WY_ERR_UNSUPPORTED;
    return false;
  }
  const char* arrays[] = {"queue", "tasks", "timers", "callbacks"};
  for (const char* key : arrays) {
    const JsonValue* value = section.Find(key);
    if (value == nullptr || value->IsNull()) {
      continue;
    }
    if (!value->IsArray() || value->array.size() > diag::kSnapshotItemLimit) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    if (!value->array.empty()) {
      *status = WY_ERR_UNSUPPORTED;
      return false;
    }
  }
  return true;
}

bool ParseCheckpointOwnedValue(const JsonValue& value, const app::Schema* schema, uint64_t key,
                               app::OwnedValue* out, bool* skip, wy_status* status) {
  *skip = false;
  wy_status reject = WY_OK;
  if (RejectCheckpointValue(value, &reject)) {
    *status = reject;
    return false;
  }
  if (schema != nullptr && !schema->fields.empty()) {
    const app::Field* field = schema->FindField(key);
    if (field == nullptr) {
      *skip = true;
      return true;
    }
    if (field->kind != WY_VALUE_UNKNOWN) {
      const JsonValue* kind = value.IsObject() ? value.Find("kind") : nullptr;
      if (kind != nullptr && kind->IsString()) {
        const std::string& text = kind->string;
        uint32_t parsed = WY_VALUE_UNKNOWN;
        if (text == "str")
          parsed = WY_VALUE_STR;
        else if (text == "i64")
          parsed = WY_VALUE_I64;
        else if (text == "u64")
          parsed = WY_VALUE_U64;
        else if (text == "f64")
          parsed = WY_VALUE_F64;
        else if (text == "bool" || text == "boolean")
          parsed = WY_VALUE_BOOL;
        else if (text == "index")
          parsed = WY_VALUE_INDEX;
        else if (text == "duration_ms")
          parsed = WY_VALUE_DURATION_MS;
        else if (text == "opaque")
          parsed = WY_VALUE_OPAQUE;
        if (parsed != WY_VALUE_UNKNOWN && parsed != field->kind) {
          *status = WY_ERR_INVALID_ARGUMENT;
          return false;
        }
      }
    }
  }
  wy_value converted = wy_value_zero();
  std::string text_storage;
  if (!JsonToWyValue(value, &converted, &text_storage)) {
    *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  if (converted.kind == WY_VALUE_HANDLE || converted.kind == WY_VALUE_POINTER) {
    *status = WY_ERR_UNSUPPORTED;
    return false;
  }
  const wy_status set_status = out->Set(converted);
  if (set_status != WY_OK) {
    *status = set_status;
    return false;
  }
  return true;
}

bool ParseCheckpointValues(const JsonValue* array, const app::Schema* schema,
                           std::vector<CheckpointValuePlan>* out, uint64_t* skipped,
                           wy_status* status) {
  if (array == nullptr || !array->IsArray()) {
    *status = WY_ERR_INVALID_ARGUMENT;
    return false;
  }
  if (array->array.size() > diag::kSnapshotItemLimit) {
    *status = WY_ERR_LIMIT;
    return false;
  }
  for (const JsonValue& entry : array->array) {
    if (!entry.IsObject()) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    uint64_t key = 0;
    const JsonValue* value = entry.Find("value");
    if (!ReadUInt(entry, "key", &key) || key == 0 || value == nullptr) {
      *status = WY_ERR_INVALID_ARGUMENT;
      return false;
    }
    CheckpointValuePlan plan;
    plan.key = key;
    bool skip = false;
    if (!ParseCheckpointOwnedValue(*value, schema, key, &plan.value, &skip, status)) {
      return false;
    }
    if (skip) {
      ++*skipped;
      continue;
    }
    out->push_back(std::move(plan));
  }
  return true;
}

bool WyValuesEqual(const wy_value& a, const wy_value& b) {
  if (a.kind != b.kind) {
    return false;
  }
  switch (a.kind) {
    case WY_VALUE_NONE:
      return true;
    case WY_VALUE_I64:
    case WY_VALUE_DURATION_MS:
    case WY_VALUE_INDEX:
      return a.i64 == b.i64;
    case WY_VALUE_U64:
    case WY_VALUE_BOOL:
      return a.u64 == b.u64;
    case WY_VALUE_F64:
      return a.f64 == b.f64;
    case WY_VALUE_STR: {
      const uint32_t a_len = a.str.data == nullptr ? 0 : a.str.len;
      const uint32_t b_len = b.str.data == nullptr ? 0 : b.str.len;
      if (a_len != b_len) {
        return false;
      }
      return a_len == 0 || std::memcmp(a.str.data, b.str.data, a_len) == 0;
    }
    case WY_VALUE_OPAQUE:
      if (a.handle != b.handle || a.u64 != b.u64) {
        return false;
      }
      if (a.u64 == 0) {
        return true;
      }
      if (a.ptr == nullptr || b.ptr == nullptr) {
        return false;
      }
      return std::memcmp(a.ptr, b.ptr, static_cast<size_t>(a.u64)) == 0;
    default:
      return false;
  }
}

bool OwnedValuesEqual(const app::OwnedValue& a, const app::OwnedValue& b) {
  return WyValuesEqual(a.value, b.value);
}

bool NavigationMatchesPlan(const app::Runtime& runtime, const app::NavigationStack& stack,
                           const CheckpointNavigationPlan& plan) {
  if (stack.pages.size() != plan.entries.size() || stack.index != plan.active_index) {
    return false;
  }
  for (size_t index = 0; index < plan.entries.size(); ++index) {
    const auto page = runtime.pages.find(stack.pages[index]);
    if (page == runtime.pages.end() || page->second.destroyed) {
      return false;
    }
    const CheckpointRouteEntryPlan& entry = plan.entries[index];
    if (page->second.route != entry.route || page->second.params.size() != entry.params.size()) {
      return false;
    }
    for (const CheckpointRouteParamPlan& param : entry.params) {
      const auto found = page->second.params.find(param.key);
      if (found == page->second.params.end() || !OwnedValuesEqual(found->second, param.value)) {
        return false;
      }
    }
  }
  return true;
}

wy_status ApplyNavigationPlan(wy_app* app, CheckpointNavigationPlan& plan,
                              std::unordered_map<uint64_t, uint64_t>* page_map,
                              uint64_t* applied_entries) {
  app::Runtime& runtime = app->runtime;
  app::NavigationStack* stack = &runtime.app_navigation;
  if (plan.window_nav) {
    const auto window = runtime.windows.find(plan.window);
    if (window == runtime.windows.end()) {
      return WY_ERR_NOT_FOUND;
    }
    stack = &window->second.navigation;
  }
  if (applied_entries != nullptr) {
    *applied_entries += plan.entries.size();
  }
  if (NavigationMatchesPlan(runtime, *stack, plan)) {
    for (size_t index = 0; index < plan.entries.size() && index < stack->pages.size(); ++index) {
      if (plan.entries[index].old_page != 0) {
        (*page_map)[plan.entries[index].old_page] = stack->pages[index];
      }
    }
    return WY_OK;
  }
  std::vector<std::vector<wy_app_value>> param_values(plan.entries.size());
  std::vector<wy_app_route_entry> entries(plan.entries.size());
  for (size_t index = 0; index < plan.entries.size(); ++index) {
    const CheckpointRouteEntryPlan& entry = plan.entries[index];
    param_values[index].reserve(entry.params.size());
    for (const CheckpointRouteParamPlan& param : entry.params) {
      wy_app_value value = {};
      value.key = param.key;
      value.value = param.value.value;
      param_values[index].push_back(value);
    }
    entries[index].struct_size = WY_APP_ROUTE_ENTRY_MIN_SIZE;
    entries[index].flags = 0;
    entries[index].route = entry.route;
    entries[index].params = param_values[index].empty() ? nullptr : param_values[index].data();
    entries[index].param_count = static_cast<uint32_t>(param_values[index].size());
    entries[index].reserved = 0;
  }
  const wy_status status =
      plan.window_nav
          ? wy_app_window_router_restore(app, plan.window,
                                         entries.empty() ? nullptr : entries.data(),
                                         static_cast<uint32_t>(entries.size()), plan.active_index)
          : wy_app_router_restore(app, entries.empty() ? nullptr : entries.data(),
                                  static_cast<uint32_t>(entries.size()), plan.active_index);
  if (status != WY_OK) {
    return status;
  }
  for (size_t index = 0; index < plan.entries.size() && index < stack->pages.size(); ++index) {
    if (plan.entries[index].old_page != 0) {
      (*page_map)[plan.entries[index].old_page] = stack->pages[index];
    }
  }
  return WY_OK;
}

wy_status RestoreCheckpointJson(wy_app* app, const JsonValue& checkpoint, std::string* result) {
  if (app == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (!checkpoint.IsObject()) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const JsonValue* schema = checkpoint.Find("schema");
  const JsonValue* schema_version = checkpoint.Find("schema_version");
  if (schema == nullptr || !schema->IsString() || schema->string != "wenyi.state.checkpoint") {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (schema_version == nullptr || !schema_version->IsNumber() ||
      (schema_version->number != 1.0 && schema_version->number != 2.0 &&
       schema_version->number != 3.0)) {
    return WY_ERR_ABI_TOO_OLD;
  }
  const bool legacy_v1 = schema_version->number == 1.0;
  const bool v3 = schema_version->number == 3.0;
  app::Runtime& runtime = app->runtime;
  if (runtime.in_transaction || runtime.notifying || runtime.pumping_messages ||
      runtime.dispatching_message || runtime.pumping_tasks || runtime.navigating) {
    return WY_ERR_BUSY;
  }
  {
    std::lock_guard<std::mutex> lock(runtime.task_mutex);
    if (runtime.running_task != 0) {
      return WY_ERR_BUSY;
    }
  }
  for (const auto& entry : runtime.component_instances) {
    if (entry.second.building || entry.second.running_effects) {
      return WY_ERR_BUSY;
    }
    for (const auto& effect : entry.second.effects) {
      if (effect.second.running) {
        return WY_ERR_BUSY;
      }
    }
  }
  for (const auto& entry : runtime.pages) {
    if (!entry.second.destroyed && entry.second.load.state == WY_APP_PAGE_LOAD_LOADING &&
        entry.second.load.current_load != 0) {
      return WY_ERR_BUSY;
    }
  }
  // Reject checkpoints that carry non-restorable volatile/native sections
  // instead of silently ignoring or fabricating them. v3 owns serializable
  // state for scene/style/layout/router/windows/messages/tasks; the legacy
  // sections remain rejected for v1/v2.
  static const char* kLegacyForbiddenSections[] = {
      "scene",    "style", "layout", "router", "windows", "message_queue",     "task_queue",
      "messages", "tasks", "gpu",    "native", "handles", "selector_functions"};
  static const char* kV3ForbiddenSections[] = {
      "gpu",        "native",         "handles",      "selector_functions",
      "animations", "input",          "pointer",      "hover",
      "ime",        "native_windows", "font_handles", "message_queue",
      "task_queue", "subscriptions",  "requests"};
  for (const diag::JsonMember& member : checkpoint.object) {
    const char* const* forbidden_list = v3 ? kV3ForbiddenSections : kLegacyForbiddenSections;
    const size_t forbidden_count =
        v3 ? sizeof(kV3ForbiddenSections) / sizeof(kV3ForbiddenSections[0])
           : sizeof(kLegacyForbiddenSections) / sizeof(kLegacyForbiddenSections[0]);
    for (size_t index = 0; index < forbidden_count; ++index) {
      if (member.key == forbidden_list[index]) {
        const JsonValue& value = member.value;
        const bool empty = value.IsNull() || (value.IsObject() && value.object.empty()) ||
                           (value.IsArray() && value.array.empty());
        if (!empty) {
          return WY_ERR_UNSUPPORTED;
        }
      }
    }
  }

  const JsonValue* stores = checkpoint.Find("stores");
  if (stores == nullptr || !stores->IsArray()) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (stores->array.size() > diag::kSnapshotItemLimit) {
    return WY_ERR_LIMIT;
  }
  uint64_t skipped = 0;
  std::vector<CheckpointStorePlan> store_plan;
  wy_status status = WY_OK;
  for (const JsonValue& slice_value : stores->array) {
    if (!slice_value.IsObject()) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    uint64_t slice_id = 0;
    if (!ReadUInt(slice_value, "id", &slice_id)) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    const auto found = runtime.slices.find(slice_id);
    if (found == runtime.slices.end()) {
      ++skipped;
      continue;
    }
    const app::Slice& slice = found->second;
    uint64_t value = 0;
    if (ReadUInt(slice_value, "scope", &value) && value != slice.scope) {
      return WY_ERR_INVALID_STATE;
    }
    if (ReadUInt(slice_value, "owner", &value) && value != slice.owner) {
      return WY_ERR_INVALID_STATE;
    }
    const JsonValue* values = slice_value.Find("values");
    if (values == nullptr) {
      if (legacy_v1) {
        ++skipped;
        continue;
      }
      return WY_ERR_INVALID_ARGUMENT;
    }
    CheckpointStorePlan plan;
    plan.slice = slice_id;
    const app::Schema slice_schema{slice.fields};
    if (!ParseCheckpointValues(values, &slice_schema, &plan.values, &skipped, &status)) {
      return status;
    }
    store_plan.push_back(std::move(plan));
  }

  std::vector<CheckpointSelectorPlan> selector_plan;
  std::vector<CheckpointComponentPlan> component_plan;
  std::vector<CheckpointPagePlan> page_plan;
  std::vector<uint64_t> binding_plan;
  std::vector<CheckpointScenePlan> scene_plan;
  std::vector<CheckpointLayoutPlan> layout_plan;
  std::vector<CheckpointNavigationPlan> navigation_plan;
  std::vector<CheckpointWindowPlan> window_plan;
  std::vector<CheckpointComponent2DPlan> component2d_plan;
  CheckpointMessagesPlan messages_plan;
  bool has_messages_plan = false;
  uint64_t focus_plan = 0;
  bool has_focus_plan = false;
  if (!legacy_v1) {
    const JsonValue* selectors = checkpoint.Find("selectors");
    if (selectors != nullptr) {
      if (!selectors->IsArray() || selectors->array.size() > diag::kSnapshotItemLimit) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      for (const JsonValue& entry : selectors->array) {
        if (!entry.IsObject()) return WY_ERR_INVALID_ARGUMENT;
        uint64_t id = 0;
        if (!ReadUInt(entry, "id", &id)) return WY_ERR_INVALID_ARGUMENT;
        const auto found = runtime.selectors.find(id);
        if (found == runtime.selectors.end()) return WY_ERR_NOT_FOUND;
        const app::Selector& selector = found->second;
        CheckpointSelectorPlan plan;
        plan.id = id;
        plan.dirty = ReadBool(entry, "dirty", selector.dirty);
        plan.valid = ReadBool(entry, "valid", selector.valid);
        plan.has_value = ReadBool(entry, "has_value", selector.has_value);
        ReadUInt(entry, "evaluations", &plan.evaluations);
        ReadUInt(entry, "last_evaluation_sequence", &plan.last_evaluation_sequence);
        const JsonValue* dependencies = entry.Find("dependencies");
        if (dependencies != nullptr) {
          if (!dependencies->IsArray() ||
              dependencies->array.size() != selector.dependencies.size()) {
            return WY_ERR_INVALID_STATE;
          }
          for (size_t index = 0; index < selector.dependencies.size(); ++index) {
            const JsonValue& item = dependencies->array[index];
            uint64_t slice = 0;
            uint64_t key = 0;
            if (!item.IsObject() || !ReadUInt(item, "slice", &slice) ||
                !ReadUInt(item, "key", &key) || slice != selector.dependencies[index].slice ||
                key != selector.dependencies[index].key) {
              return WY_ERR_INVALID_STATE;
            }
          }
        }
        const JsonValue* value = entry.Find("value");
        if (value != nullptr && !value->IsNull()) {
          wy_status reject = WY_OK;
          if (RejectCheckpointValue(*value, &reject)) return reject;
          if (!plan.has_value) {
            return WY_ERR_INVALID_ARGUMENT;
          }
          wy_value converted = wy_value_zero();
          std::string text_storage;
          if (!JsonToWyValue(*value, &converted, &text_storage)) {
            return WY_ERR_INVALID_ARGUMENT;
          }
          if (converted.kind == WY_VALUE_HANDLE || converted.kind == WY_VALUE_POINTER) {
            return WY_ERR_UNSUPPORTED;
          }
          const wy_status set_status = plan.value.Set(converted);
          if (set_status != WY_OK) return set_status;
        } else if (plan.has_value) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        selector_plan.push_back(std::move(plan));
      }
    }

    const JsonValue* components = checkpoint.Find("components");
    if (components != nullptr) {
      if (!components->IsArray() || components->array.size() > diag::kSnapshotItemLimit) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      for (const JsonValue& entry : components->array) {
        if (!entry.IsObject()) return WY_ERR_INVALID_ARGUMENT;
        uint64_t id = 0;
        if (!ReadUInt(entry, "id", &id)) return WY_ERR_INVALID_ARGUMENT;
        const auto found = runtime.component_instances.find(id);
        if (found == runtime.component_instances.end() || found->second.destroyed) {
          return WY_ERR_NOT_FOUND;
        }
        app::ComponentInstance& instance = found->second;
        uint64_t definition = 0;
        if (ReadUInt(entry, "definition", &definition) && definition != instance.definition) {
          return WY_ERR_INVALID_STATE;
        }
        if (ReadUInt(entry, "key", &definition) && definition != instance.key) {
          return WY_ERR_INVALID_STATE;
        }
        if (ReadUInt(entry, "owner", &definition) && definition != instance.owner) {
          return WY_ERR_INVALID_STATE;
        }
        if (ReadUInt(entry, "parent_instance", &definition) &&
            definition != instance.parent_instance) {
          return WY_ERR_INVALID_STATE;
        }
        const app::ComponentDef* definition_ptr = nullptr;
        const auto def_found = runtime.component_defs.find(instance.definition);
        if (def_found != runtime.component_defs.end()) {
          definition_ptr = &def_found->second;
        }
        CheckpointComponentPlan plan;
        plan.id = id;
        const JsonValue* props = entry.Find("props");
        const JsonValue* state_values = entry.Find("state");
        const JsonValue* context_values = entry.Find("context");
        if (props == nullptr || state_values == nullptr || context_values == nullptr) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        if (!ParseCheckpointValues(props,
                                   definition_ptr == nullptr ? nullptr : &definition_ptr->props,
                                   &plan.props, &skipped, &status) ||
            !ParseCheckpointValues(state_values,
                                   definition_ptr == nullptr ? nullptr : &definition_ptr->state,
                                   &plan.state, &skipped, &status) ||
            !ParseCheckpointValues(context_values,
                                   definition_ptr == nullptr ? nullptr : &definition_ptr->context,
                                   &plan.context, &skipped, &status)) {
          return status == WY_OK ? WY_ERR_INVALID_ARGUMENT : status;
        }
        component_plan.push_back(std::move(plan));
      }
      if (v3) {
        size_t live_instances = 0;
        for (const auto& entry : runtime.component_instances) {
          if (!entry.second.destroyed) {
            ++live_instances;
          }
        }
        if (live_instances != component_plan.size()) {
          return WY_ERR_UNSUPPORTED;
        }
      }
    }

    const JsonValue* pages = checkpoint.Find("pages");
    if (pages != nullptr) {
      if (!pages->IsArray() || pages->array.size() > diag::kSnapshotItemLimit) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      for (const JsonValue& entry : pages->array) {
        if (!entry.IsObject()) return WY_ERR_INVALID_ARGUMENT;
        uint64_t id = 0;
        if (!ReadUInt(entry, "id", &id)) return WY_ERR_INVALID_ARGUMENT;
        const auto found = runtime.pages.find(id);
        const bool page_live = found != runtime.pages.end() && !found->second.destroyed;
        if (!page_live && !v3) {
          return WY_ERR_NOT_FOUND;
        }
        uint64_t route = 0;
        const bool has_route = ReadUInt(entry, "route", &route);
        if (page_live && has_route && route != found->second.route) {
          return WY_ERR_INVALID_STATE;
        }
        const JsonValue* view = entry.Find("view");
        if (view == nullptr || !view->IsObject()) return WY_ERR_INVALID_ARGUMENT;
        CheckpointPagePlan plan;
        plan.id = id;
        plan.route = route;
        plan.has_route = has_route;
        plan.view.captured = ReadBool(*view, "captured", false);
        plan.view.has_focus = ReadBool(*view, "has_focus", false);
        plan.view.focus_name = ReadStringOr(*view, "focus_name", "");
        ReadUInt(*view, "focus_key", &plan.view.focus_key);
        ReadUInt(*view, "focus_component", &plan.view.focus_component);
        const JsonValue* scroll = view->Find("scroll");
        if (scroll != nullptr) {
          if (!scroll->IsArray() || scroll->array.size() > diag::kSnapshotItemLimit) {
            return WY_ERR_INVALID_ARGUMENT;
          }
          for (const JsonValue& item : scroll->array) {
            if (!item.IsObject()) return WY_ERR_INVALID_ARGUMENT;
            app::PageScrollEntry scroll_entry;
            scroll_entry.name = ReadStringOr(item, "name", "");
            ReadUInt(item, "key", &scroll_entry.key);
            ReadUInt(item, "component", &scroll_entry.component);
            scroll_entry.resolved = ReadBool(item, "resolved", false);
            if (!ReadDouble(item, "offset", &scroll_entry.offset) ||
                !ReadDouble(item, "max_offset", &scroll_entry.max_offset) ||
                !std::isfinite(scroll_entry.offset) || !std::isfinite(scroll_entry.max_offset)) {
              return WY_ERR_INVALID_ARGUMENT;
            }
            plan.view.scroll.push_back(std::move(scroll_entry));
          }
        }
        page_plan.push_back(std::move(plan));
      }
    }

    const JsonValue* bindings = checkpoint.Find("bindings");
    if (bindings != nullptr) {
      if (!bindings->IsArray() || bindings->array.size() > diag::kSnapshotItemLimit) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      for (const JsonValue& entry : bindings->array) {
        if (!entry.IsObject()) return WY_ERR_INVALID_ARGUMENT;
        uint64_t id = 0;
        if (!ReadUInt(entry, "id", &id)) return WY_ERR_INVALID_ARGUMENT;
        const auto found = runtime.bindings.find(id);
        if (found == runtime.bindings.end()) return WY_ERR_NOT_FOUND;
        const app::Binding& binding = found->second;
        uint64_t number = 0;
        const std::string source = ReadStringOr(entry, "source", "");
        if (!source.empty() &&
            source != (binding.source == WY_BINDING_SOURCE_SELECTOR ? "selector" : "slice")) {
          return WY_ERR_INVALID_STATE;
        }
        if (ReadUInt(entry, "slice", &number) && number != binding.slice) {
          return WY_ERR_INVALID_STATE;
        }
        if (ReadUInt(entry, "selector", &number) && number != binding.selector) {
          return WY_ERR_INVALID_STATE;
        }
        if (ReadUInt(entry, "component", &number) && number != binding.component) {
          return WY_ERR_INVALID_STATE;
        }
        if (ReadUInt(entry, "property", &number) && number != binding.property) {
          return WY_ERR_INVALID_STATE;
        }
        if (binding.context == nullptr ||
            wy_component_is_valid(binding.context, binding.component) == 0) {
          return WY_ERR_INVALID_STATE;
        }
        const JsonValue* applied = entry.Find("applied");
        if (applied != nullptr && !applied->IsNull()) {
          wy_status reject = WY_OK;
          if (RejectCheckpointValue(*applied, &reject)) return reject;
        }
        binding_plan.push_back(id);
      }
    }

    const JsonValue* core = checkpoint.Find("core");
    if (core != nullptr) {
      if (!core->IsObject()) return WY_ERR_INVALID_ARGUMENT;
      uint64_t focus = 0;
      if (core->Find("focus") != nullptr) {
        if (!ReadUInt(*core, "focus", &focus)) return WY_ERR_INVALID_ARGUMENT;
        if (focus != 0) {
          wy_context* ctx = runtime.context;
          if (ctx == nullptr || FindNode(ctx, focus) == nullptr) {
            return WY_ERR_NOT_FOUND;
          }
        }
        has_focus_plan = true;
        focus_plan = focus;
      }
    }

    if (v3) {
      const JsonValue* scene_section = checkpoint.Find("scene");
      if (scene_section != nullptr) {
        if (!ParseCheckpointSceneSection(*scene_section, &scene_plan, &status)) {
          return status;
        }
      }
      const JsonValue* style_section = checkpoint.Find("style");
      if (style_section != nullptr) {
        if (!ParseCheckpointStyleSection(*style_section, &scene_plan, &status)) {
          return status;
        }
      }
      const JsonValue* layout_section = checkpoint.Find("layout");
      if (layout_section != nullptr) {
        if (!ParseCheckpointLayoutSection(*layout_section, &layout_plan, &status)) {
          return status;
        }
      }
      const JsonValue* router_section = checkpoint.Find("router");
      if (router_section != nullptr) {
        if (!ParseCheckpointRouterSection(*router_section, runtime, &navigation_plan, &status)) {
          return status;
        }
      }
      const JsonValue* windows_section = checkpoint.Find("windows");
      if (windows_section != nullptr) {
        if (!ParseCheckpointWindowsSection(*windows_section, &window_plan, &status)) {
          return status;
        }
      }
      const JsonValue* components2d_section = checkpoint.Find("components_2d");
      if (components2d_section != nullptr) {
        if (!ParseCheckpointComponent2DSection(*components2d_section, &component2d_plan, &status)) {
          return status;
        }
      }
      const JsonValue* messages_section = checkpoint.Find("messages");
      if (messages_section != nullptr) {
        if (!ParseCheckpointMessagesSection(*messages_section, runtime, &messages_plan, &status)) {
          return status;
        }
        has_messages_plan = messages_plan.present;
      }
      const JsonValue* tasks_section = checkpoint.Find("tasks");
      if (tasks_section != nullptr) {
        if (!ParseCheckpointTasksSection(*tasks_section, &status)) {
          return status;
        }
      }

      const std::vector<CheckpointSceneRef> live_scenes = CheckpointScenes(app);
      for (const CheckpointScenePlan& plan : scene_plan) {
        wy_context* ctx = CheckpointSceneContext(live_scenes, plan.window_scene, plan.window);
        if (ctx == nullptr) {
          return WY_ERR_NOT_FOUND;
        }
        if (SceneRoot(ctx) != plan.root) {
          return WY_ERR_UNSUPPORTED;
        }
        std::vector<wy_node> live_ids;
        std::unordered_set<wy_node> page_roots;
        GatherCheckpointSceneNodes(ctx, runtime, &live_ids, &page_roots);
        std::unordered_set<wy_node> plan_ids;
        for (const CheckpointSceneNodePlan& node : plan.nodes) {
          plan_ids.insert(node.id);
        }
        if (live_ids.size() != plan_ids.size()) {
          return WY_ERR_UNSUPPORTED;
        }
        for (wy_node id : live_ids) {
          if (plan_ids.find(id) == plan_ids.end()) {
            return WY_ERR_UNSUPPORTED;
          }
        }
        for (const CheckpointSceneNodePlan& node_plan : plan.nodes) {
          const Node* node = FindNode(ctx, node_plan.id);
          if (node == nullptr) {
            return WY_ERR_NOT_FOUND;
          }
          if (node_plan.parent != 0 && plan_ids.find(node_plan.parent) == plan_ids.end()) {
            return WY_ERR_UNSUPPORTED;
          }
          if (node_plan.parent != node->parent ||
              node_plan.kind != static_cast<int32_t>(node->kind)) {
            return WY_ERR_UNSUPPORTED;
          }
          std::vector<wy_node> live_children;
          for (wy_node child : node->children) {
            if (plan_ids.find(child) != plan_ids.end()) {
              live_children.push_back(child);
            }
          }
          if (live_children != node_plan.children) {
            return WY_ERR_UNSUPPORTED;
          }
        }
      }
      for (const CheckpointLayoutPlan& plan : layout_plan) {
        if (CheckpointSceneContext(live_scenes, plan.window_scene, plan.window) == nullptr) {
          return WY_ERR_NOT_FOUND;
        }
      }
      for (const CheckpointNavigationPlan& plan : navigation_plan) {
        if (plan.window_nav && runtime.windows.find(plan.window) == runtime.windows.end()) {
          return WY_ERR_NOT_FOUND;
        }
      }
      if (windows_section != nullptr) {
        for (const CheckpointWindowPlan& plan : window_plan) {
          const auto found = runtime.windows.find(plan.id);
          if (found == runtime.windows.end()) {
            return WY_ERR_UNSUPPORTED;
          }
          if (found->second.name != plan.name ||
              ((found->second.native != nullptr) != plan.native_attached)) {
            return WY_ERR_INVALID_STATE;
          }
          if (plan.parent != 0 && runtime.windows.find(plan.parent) == runtime.windows.end()) {
            return WY_ERR_INVALID_STATE;
          }
          if (plan.parent == plan.id) {
            return WY_ERR_INVALID_STATE;
          }
        }
        if (window_plan.size() != runtime.windows.size()) {
          return WY_ERR_UNSUPPORTED;
        }
      }
      for (const CheckpointComponent2DPlan& plan : component2d_plan) {
        const Node* node = nullptr;
        wy_context* owner_ctx = nullptr;
        for (const CheckpointSceneRef& ref : live_scenes) {
          node = FindNode(ref.ctx, plan.id);
          if (node != nullptr) {
            owner_ctx = ref.ctx;
            break;
          }
        }
        if (node == nullptr || owner_ctx == nullptr) {
          return WY_ERR_NOT_FOUND;
        }
        const ComponentData* data = DataFor(owner_ctx, plan.id);
        if (data == nullptr || data->type_id != plan.type_id) {
          return WY_ERR_INVALID_STATE;
        }
        const bool is_text_input =
            plan.type_id == WY_TYPE_INPUT || plan.type_id == WY_TYPE_TEXT_AREA;
        const bool is_action = plan.type_id == WY_TYPE_ICON_BUTTON ||
                               plan.type_id == WY_TYPE_CHECKBOX || plan.type_id == WY_TYPE_RADIO ||
                               plan.type_id == WY_TYPE_TOGGLE;
        if (plan.has_text && Component2DTextProperty(plan.type_id) == 0) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        if ((plan.has_placeholder || plan.has_secure || plan.has_read_only || plan.has_multiline ||
             plan.has_caret || plan.has_selection_start || plan.has_selection_end) &&
            !is_text_input) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        if (plan.has_accept_tab && plan.type_id != WY_TYPE_TEXT_AREA) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        if (plan.has_checked && !is_action) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        if ((plan.has_min || plan.has_max || plan.has_step) && plan.type_id != WY_TYPE_RANGE) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        if (plan.has_value && plan.type_id != WY_TYPE_RANGE && plan.type_id != WY_TYPE_SCROLLBAR) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        if (plan.has_progress && plan.type_id != WY_TYPE_PROGRESS_BAR &&
            plan.type_id != WY_TYPE_SPINNER) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        if ((plan.has_offset || plan.has_max_offset) && plan.type_id != WY_TYPE_SCROLL_AREA &&
            plan.type_id != WY_TYPE_LIST) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        if (plan.has_selected_index && plan.type_id != WY_TYPE_LIST) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        if (plan.has_open && plan.type_id != WY_TYPE_TOOLTIP && plan.type_id != WY_TYPE_MODAL &&
            plan.type_id != WY_TYPE_NOTIFICATION) {
          return WY_ERR_INVALID_ARGUMENT;
        }
      }
      if (has_messages_plan) {
        if (!runtime.requests.empty()) {
          return WY_ERR_BUSY;
        }
        for (const app::QueuedMessage& queued : runtime.message_queue) {
          if (queued.kind != app::MessageRecordKind::kMessage) {
            return WY_ERR_BUSY;
          }
        }
      }
      for (const CheckpointPagePlan& plan : page_plan) {
        const auto found = runtime.pages.find(plan.id);
        const bool live = found != runtime.pages.end() && !found->second.destroyed;
        if (live) {
          continue;
        }
        bool mapped = false;
        for (const CheckpointNavigationPlan& nav : navigation_plan) {
          for (const CheckpointRouteEntryPlan& entry : nav.entries) {
            if (entry.old_page == plan.id && (!plan.has_route || plan.route == entry.route)) {
              mapped = true;
              break;
            }
          }
          if (mapped) break;
        }
        if (!mapped) {
          return WY_ERR_NOT_FOUND;
        }
      }
    }
  }

  wy_store* store = wy_app_store(app);
  if (store == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  std::unordered_map<uint64_t, uint64_t> page_id_map;
  uint64_t router_stacks_restored = 0;
  uint64_t router_entries_restored = 0;
  if (v3) {
    for (CheckpointNavigationPlan& plan : navigation_plan) {
      const wy_status nav_status =
          ApplyNavigationPlan(app, plan, &page_id_map, &router_entries_restored);
      if (nav_status != WY_OK) {
        return nav_status;
      }
      ++router_stacks_restored;
    }
  }
  uint64_t restored_store_values = 0;
  if (!store_plan.empty()) {
    wy_store_transaction transaction = 0;
    status = wy_store_transaction_begin(store, &transaction);
    if (status != WY_OK) {
      return status;
    }
    for (const CheckpointStorePlan& plan : store_plan) {
      for (const CheckpointValuePlan& value : plan.values) {
        std::string text;
        wy_value converted = value.value.value;
        if (converted.kind == WY_VALUE_STR) {
          text.assign(converted.str.data == nullptr ? "" : converted.str.data,
                      converted.str.data == nullptr ? 0 : converted.str.len);
          converted.str.data = text.data();
          converted.str.len = static_cast<uint32_t>(text.size());
        }
        const wy_status set_status = wy_store_set(store, plan.slice, value.key, &converted);
        if (set_status != WY_OK) {
          status = set_status;
          break;
        }
        ++restored_store_values;
      }
      if (status != WY_OK) break;
    }
    if (status != WY_OK) {
      wy_store_transaction_rollback(store, transaction);
      return status;
    }
    status = wy_store_transaction_commit(store, transaction);
    if (status != WY_OK) {
      return status;
    }
  }

  for (CheckpointSelectorPlan& plan : selector_plan) {
    auto found = runtime.selectors.find(plan.id);
    if (found == runtime.selectors.end()) {
      return WY_ERR_NOT_FOUND;
    }
    app::Selector& selector = found->second;
    selector.dirty = plan.dirty;
    selector.valid = plan.valid;
    selector.has_value = plan.has_value;
    selector.evaluations = plan.evaluations;
    selector.last_evaluation_sequence = plan.last_evaluation_sequence;
    if (plan.has_value) {
      selector.value = std::move(plan.value);
    } else {
      selector.value.Reset();
    }
  }

  for (CheckpointComponentPlan& plan : component_plan) {
    auto found = runtime.component_instances.find(plan.id);
    if (found == runtime.component_instances.end()) {
      return WY_ERR_NOT_FOUND;
    }
    app::ComponentInstance& instance = found->second;
    for (CheckpointValuePlan& value : plan.props) {
      instance.props[value.key] = std::move(value.value);
    }
    for (CheckpointValuePlan& value : plan.state) {
      instance.state[value.key] = std::move(value.value);
    }
    for (CheckpointValuePlan& value : plan.context) {
      instance.context[value.key] = std::move(value.value);
    }
  }

  uint64_t bindings_applied = 0;
  for (uint64_t id : binding_plan) {
    auto found = runtime.bindings.find(id);
    if (found == runtime.bindings.end()) {
      return WY_ERR_NOT_FOUND;
    }
    app::Binding& binding = found->second;
    const wy_value* value = nullptr;
    if (binding.source == WY_BINDING_SOURCE_SLICE) {
      const auto slice = runtime.slices.find(binding.slice);
      if (slice == runtime.slices.end()) {
        return WY_ERR_INVALID_STATE;
      }
      const app::OwnedValue* stored = slice->second.FindValue(binding.key);
      if (stored != nullptr) {
        value = &stored->value;
      }
    } else {
      const auto selector = runtime.selectors.find(binding.selector);
      if (selector == runtime.selectors.end()) {
        return WY_ERR_INVALID_STATE;
      }
      if (selector->second.has_value) {
        value = &selector->second.value.value;
      }
    }
    if (value == nullptr) {
      if ((binding.flags & WY_BINDING_RESET_ON_MISSING) != 0 && binding.has_applied) {
        const wy_status reset_status =
            wy_component_reset(binding.context, binding.component, binding.property);
        if (reset_status != WY_OK) {
          return reset_status;
        }
        binding.has_applied = false;
        binding.applied.Reset();
      }
    } else {
      const wy_status set_status =
          wy_component_set(binding.context, binding.component, binding.property, value);
      if (set_status != WY_OK) {
        return set_status;
      }
      const wy_status copy_status = binding.applied.Set(*value);
      if (copy_status != WY_OK) {
        return copy_status;
      }
      binding.has_applied = true;
    }
    ++bindings_applied;
  }

  for (CheckpointPagePlan& plan : page_plan) {
    uint64_t page_id = plan.id;
    const auto mapped = page_id_map.find(plan.id);
    if (mapped != page_id_map.end()) {
      page_id = mapped->second;
    }
    auto found = runtime.pages.find(page_id);
    if (found == runtime.pages.end() || found->second.destroyed) {
      return WY_ERR_NOT_FOUND;
    }
    if (plan.has_route && found->second.route != plan.route) {
      return WY_ERR_INVALID_STATE;
    }
    app::Page& page = found->second;
    page.view = std::move(plan.view);
    if (page.view.captured && page.root != 0 && page.scene_context != nullptr &&
        wy_component_is_valid(page.scene_context, page.root) != 0) {
      const wy_status view_status = wy_app_page_restore_view_state(app, page.id);
      if (view_status != WY_OK) {
        return view_status;
      }
    }
  }

  uint64_t scene_nodes_restored = 0;
  uint64_t style_nodes_restored = 0;
  uint64_t layout_scenes_restored = 0;
  uint64_t windows_restored = 0;
  uint64_t component2d_fields_restored = 0;
  uint64_t messages_restored = 0;
  if (v3) {
    const std::vector<CheckpointSceneRef> live_scenes = CheckpointScenes(app);
    for (const CheckpointLayoutPlan& plan : layout_plan) {
      wy_context* ctx = CheckpointSceneContext(live_scenes, plan.window_scene, plan.window);
      if (ctx == nullptr) {
        return WY_ERR_NOT_FOUND;
      }
      int32_t pixel_width = ctx->pixel_width > 0 ? ctx->pixel_width : plan.logical_width;
      int32_t pixel_height = ctx->pixel_height > 0 ? ctx->pixel_height : plan.logical_height;
      wy_status layout_status = wy_context_resize(ctx, plan.logical_width, plan.logical_height,
                                                  pixel_width, pixel_height, ctx->device_scale);
      if (layout_status != WY_OK) {
        return layout_status;
      }
      layout_status = wy_context_set_page_zoom(ctx, plan.page_zoom);
      if (layout_status != WY_OK) {
        return layout_status;
      }
      layout_status = wy_context_set_pinch_zoom(ctx, plan.pinch_zoom);
      if (layout_status != WY_OK) {
        return layout_status;
      }
      ++layout_scenes_restored;
    }
    for (const CheckpointScenePlan& plan : scene_plan) {
      wy_context* ctx = CheckpointSceneContext(live_scenes, plan.window_scene, plan.window);
      if (ctx == nullptr) {
        return WY_ERR_NOT_FOUND;
      }
      for (const CheckpointSceneNodePlan& node_plan : plan.nodes) {
        const Node* live_node = FindNode(ctx, node_plan.id);
        if (live_node == nullptr) {
          return WY_ERR_NOT_FOUND;
        }
        wy_status set_status = wy_node_set_visible(ctx, node_plan.id, node_plan.visible ? 1u : 0u);
        if (set_status != WY_OK) return set_status;
        set_status = wy_node_set_enabled(ctx, node_plan.id, node_plan.enabled ? 1u : 0u);
        if (set_status != WY_OK) return set_status;
        set_status = wy_node_set_debug_name(ctx, node_plan.id, node_plan.debug_name.c_str());
        if (set_status != WY_OK) return set_status;
        set_status =
            wy_node_set_lazy(ctx, node_plan.id, static_cast<wy_lazy_policy>(node_plan.lazy_policy),
                             node_plan.lazy_margin);
        if (set_status != WY_OK) return set_status;
        set_status = wy_node_set_estimated_size(ctx, node_plan.id, node_plan.estimated_width,
                                                node_plan.estimated_height);
        if (set_status != WY_OK) return set_status;
        if (node_plan.has_a11y) {
          wy_a11y_info info = {};
          info.struct_size = sizeof(info);
          info.role = node_plan.a11y_role;
          info.flags = node_plan.a11y_flags;
          info.value_min = node_plan.a11y_min;
          info.value_max = node_plan.a11y_max;
          info.value_now = node_plan.a11y_now;
          info.input_scope = node_plan.a11y_scope;
          const std::string current_name =
              node_plan.has_a11y_name ? node_plan.a11y_name : live_node->A11yName();
          const std::string current_description = node_plan.has_a11y_description
                                                      ? node_plan.a11y_description
                                                      : live_node->A11yDescription();
          info.name = current_name.c_str();
          info.description = current_description.c_str();
          set_status = wy_node_set_a11y(ctx, node_plan.id, &info);
          if (set_status != WY_OK) return set_status;
        }
        if (node_plan.has_text && DataFor(ctx, node_plan.id) == nullptr) {
          set_status = wy_node_set_text(ctx, node_plan.id, node_plan.text.data(),
                                        static_cast<uint32_t>(node_plan.text.size()));
          if (set_status != WY_OK) return set_status;
        }
        if (node_plan.has_style) {
          Node* style_node = FindNode(ctx, node_plan.id);
          if (style_node == nullptr) {
            return WY_ERR_NOT_FOUND;
          }
          wy_text_style text_style = node_plan.text_style;
          text_style.font = style_node->text_style.font;
          if (DataFor(ctx, node_plan.id) != nullptr) {
            set_status = wy_component_set_style(ctx, node_plan.id, &node_plan.style);
            if (set_status != WY_OK) return set_status;
            set_status = wy_component_set_text_style(ctx, node_plan.id, &text_style);
          } else {
            set_status = wy_node_set_style(ctx, node_plan.id, &node_plan.style);
            if (set_status != WY_OK) return set_status;
            set_status = wy_node_set_text_style(ctx, node_plan.id, &text_style);
          }
          if (set_status != WY_OK) return set_status;
          ++style_nodes_restored;
        }
        ++scene_nodes_restored;
      }
    }
    for (const CheckpointComponent2DPlan& plan : component2d_plan) {
      wy_context* owner_ctx = nullptr;
      for (const CheckpointSceneRef& ref : live_scenes) {
        if (FindNode(ref.ctx, plan.id) != nullptr) {
          owner_ctx = ref.ctx;
          break;
        }
      }
      if (owner_ctx == nullptr) {
        return WY_ERR_NOT_FOUND;
      }
      auto apply_bool = [&](uint32_t prop, bool value) -> wy_status {
        const wy_value converted = wy_value_bool(value ? 1 : 0);
        const wy_status applied = wy_component_set(owner_ctx, plan.id, prop, &converted);
        if (applied == WY_OK) ++component2d_fields_restored;
        return applied;
      };
      auto apply_number = [&](uint32_t prop, double value) -> wy_status {
        const wy_value converted = wy_value_f64(value);
        const wy_status applied = wy_component_set(owner_ctx, plan.id, prop, &converted);
        if (applied == WY_OK) ++component2d_fields_restored;
        return applied;
      };
      auto apply_int = [&](uint32_t prop, int64_t value) -> wy_status {
        const wy_value converted = wy_value_i64(value);
        const wy_status applied = wy_component_set(owner_ctx, plan.id, prop, &converted);
        if (applied == WY_OK) ++component2d_fields_restored;
        return applied;
      };
      auto apply_string = [&](uint32_t prop, const std::string& value) -> wy_status {
        const wy_value converted = wy_value_str(value.data(), static_cast<uint32_t>(value.size()));
        const wy_status applied = wy_component_set(owner_ctx, plan.id, prop, &converted);
        if (applied == WY_OK) ++component2d_fields_restored;
        return applied;
      };
      wy_status set_status = WY_OK;
      if (plan.has_secure) set_status = apply_bool(WY_PROP_SECURE, plan.secure);
      if (set_status != WY_OK) return set_status;
      if (plan.has_read_only) set_status = apply_bool(WY_PROP_READ_ONLY, plan.read_only);
      if (set_status != WY_OK) return set_status;
      if (plan.has_multiline) set_status = apply_bool(WY_PROP_MULTILINE, plan.multiline);
      if (set_status != WY_OK) return set_status;
      if (plan.has_accept_tab && plan.type_id == WY_TYPE_TEXT_AREA) {
        set_status = apply_bool(WY_PROP_ACCEPT_TAB, plan.accept_tab);
        if (set_status != WY_OK) return set_status;
      }
      if (plan.has_placeholder &&
          (plan.type_id == WY_TYPE_INPUT || plan.type_id == WY_TYPE_TEXT_AREA)) {
        set_status = apply_string(WY_PROP_PLACEHOLDER, plan.placeholder);
        if (set_status != WY_OK) return set_status;
      }
      if (plan.has_text) {
        const uint32_t prop = Component2DTextProperty(plan.type_id);
        if (prop == 0) return WY_ERR_INVALID_ARGUMENT;
        set_status = apply_string(prop, plan.text);
        if (set_status != WY_OK) return set_status;
      }
      if (plan.has_checked) set_status = apply_bool(WY_PROP_CHECKED, plan.checked);
      if (set_status != WY_OK) return set_status;
      if (plan.has_min) set_status = apply_number(WY_PROP_MIN, plan.min_value);
      if (set_status != WY_OK) return set_status;
      if (plan.has_max) set_status = apply_number(WY_PROP_MAX, plan.max_value);
      if (set_status != WY_OK) return set_status;
      if (plan.has_step) set_status = apply_number(WY_PROP_STEP, plan.step);
      if (set_status != WY_OK) return set_status;
      if (plan.has_value) set_status = apply_number(WY_PROP_VALUE, plan.value);
      if (set_status != WY_OK) return set_status;
      if (plan.has_progress) set_status = apply_number(WY_PROP_PROGRESS, plan.progress);
      if (set_status != WY_OK) return set_status;
      if (plan.has_max_offset) set_status = apply_number(WY_PROP_MAX_OFFSET, plan.max_offset);
      if (set_status != WY_OK) return set_status;
      if (plan.has_offset) set_status = apply_number(WY_PROP_OFFSET, plan.offset);
      if (set_status != WY_OK) return set_status;
      if (plan.has_selected_index) {
        set_status = apply_int(WY_PROP_SELECTED_INDEX, plan.selected_index);
        if (set_status != WY_OK) return set_status;
      }
      if (plan.has_open) set_status = apply_bool(WY_PROP_OPEN, plan.open);
      if (set_status != WY_OK) return set_status;
      if (plan.has_caret) set_status = apply_int(WY_PROP_CARET, plan.caret);
      if (set_status != WY_OK) return set_status;
      if (plan.has_selection_start) {
        set_status = apply_int(WY_PROP_SELECTION_START, plan.selection_start);
        if (set_status != WY_OK) return set_status;
      }
      if (plan.has_selection_end) {
        set_status = apply_int(WY_PROP_SELECTION_END, plan.selection_end);
        if (set_status != WY_OK) return set_status;
      }
    }
    for (const CheckpointWindowPlan& plan : window_plan) {
      auto found = runtime.windows.find(plan.id);
      if (found == runtime.windows.end()) {
        return WY_ERR_NOT_FOUND;
      }
      app::Window& window = found->second;
      if (window.parent != plan.parent || window.modal != plan.modal) {
        const wy_status parent_status =
            wy_app_window_set_parent(app, plan.id, plan.parent, plan.modal);
        if (parent_status != WY_OK) {
          return parent_status;
        }
      }
      auto updated = runtime.windows.find(plan.id);
      if (updated == runtime.windows.end()) {
        return WY_ERR_NOT_FOUND;
      }
      updated->second.state = plan.state;
      ++windows_restored;
    }
    if (has_messages_plan) {
      runtime.message_queue.clear();
      for (CheckpointMessagePlan& message_plan : messages_plan.queue) {
        app::QueuedMessage queued;
        queued.kind = app::MessageRecordKind::kMessage;
        queued.sender = message_plan.sender;
        queued.target = message_plan.target;
        queued.message = message_plan.message;
        queued.broadcast = message_plan.broadcast;
        queued.has_payload = message_plan.has_payload;
        if (message_plan.has_payload) {
          queued.payload = std::move(message_plan.payload);
        }
        runtime.message_queue.push_back(std::move(queued));
        ++messages_restored;
      }
    }
  }

  if (has_focus_plan && runtime.context != nullptr) {
    wy_context* ctx = runtime.context;
    if (focus_plan != 0) {
      const wy_status focus_status = wy_node_set_focus(ctx, focus_plan, 1);
      if (focus_status != WY_OK) {
        return focus_status;
      }
    } else if (ctx->focused != 0) {
      (void)wy_node_set_focus(ctx, ctx->focused, 0);
    }
  }

  if (result != nullptr) {
    uint64_t component_values = 0;
    for (const CheckpointComponentPlan& plan : component_plan) {
      component_values += plan.props.size() + plan.state.size() + plan.context.size();
    }
    const uint64_t restored = restored_store_values + selector_plan.size() + component_values +
                              bindings_applied + page_plan.size() + (has_focus_plan ? 1u : 0u) +
                              scene_nodes_restored + style_nodes_restored + layout_scenes_restored +
                              router_stacks_restored + windows_restored +
                              component2d_fields_restored + messages_restored;
    JsonWriter out;
    out.BeginObject();
    out.Key("restored");
    out.UInt(restored);
    out.Key("skipped");
    out.UInt(skipped);
    out.Key("safe_subset");
    out.String(v3 ? "runtime-state-v3" : "runtime-state-v2");
    out.Key("sections");
    out.BeginObject();
    out.Key("stores");
    out.UInt(restored_store_values);
    out.Key("selectors");
    out.UInt(selector_plan.size());
    out.Key("bindings");
    out.UInt(bindings_applied);
    out.Key("components");
    out.UInt(component_values);
    out.Key("pages");
    out.UInt(page_plan.size());
    out.Key("core_focus");
    out.Bool(has_focus_plan);
    out.Key("scene_nodes");
    out.UInt(scene_nodes_restored);
    out.Key("style_nodes");
    out.UInt(style_nodes_restored);
    out.Key("layout_scenes");
    out.UInt(layout_scenes_restored);
    out.Key("router_stacks");
    out.UInt(router_stacks_restored);
    out.Key("router_entries");
    out.UInt(router_entries_restored);
    out.Key("windows");
    out.UInt(windows_restored);
    out.Key("components_2d");
    out.UInt(component2d_fields_restored);
    out.Key("messages");
    out.UInt(messages_restored);
    out.EndObject();
    out.Key("non_restorable_applied");
    out.Bool(false);
    out.EndObject();
    *result = out.Take();
  }
  return WY_OK;
}

int32_t PointerEventFromName(std::string_view name) {
  if (name == "down") return WY_EVENT_POINTER_DOWN;
  if (name == "up") return WY_EVENT_POINTER_UP;
  if (name == "move") return WY_EVENT_POINTER_MOVE;
  if (name == "enter") return WY_EVENT_POINTER_ENTER;
  if (name == "leave") return WY_EVENT_POINTER_LEAVE;
  if (name == "cancel") return WY_EVENT_POINTER_CANCEL;
  return -1;
}

int32_t KeyEventFromName(std::string_view name) {
  if (name == "down") return WY_EVENT_KEY_DOWN;
  if (name == "up") return WY_EVENT_KEY_UP;
  return -1;
}

int32_t DragEventFromName(std::string_view name) {
  if (name == "enter") return WY_EVENT_DRAG_ENTER;
  if (name == "over") return WY_EVENT_DRAG_OVER;
  if (name == "leave") return WY_EVENT_DRAG_LEAVE;
  return -1;
}

wy_status ReplayJsonlText(wy_context* ctx, std::string_view text, std::string* result) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (wy_context_is_owner_thread(ctx) == 0) {
    return WY_ERR_WRONG_THREAD;
  }
  if (DebugIsPaused(ctx)) {
    return WY_ERR_BUSY;
  }
  uint64_t lines = 0;
  uint64_t inputs = 0;
  uint64_t frames = 0;
  uint64_t commits = 0;
  uint64_t messages = 0;
  uint64_t tasks = 0;
  uint64_t skipped_redacted = 0;
  uint64_t warnings = 0;
  uint32_t line_number = 0;
  size_t position = 0;
  wy_status status = WY_OK;
  std::string error_text;
  while (position <= text.size()) {
    const size_t end = text.find('\n', position);
    std::string_view line = text.substr(
        position, end == std::string_view::npos ? std::string_view::npos : end - position);
    position = end == std::string_view::npos ? text.size() + 1 : end + 1;
    ++line_number;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
      line.remove_suffix(1);
    }
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) {
      line.remove_prefix(1);
    }
    if (line.empty() || line.front() == '#') {
      continue;
    }
    ++lines;
    JsonValue record;
    std::string parse_error;
    if (!diag::ParseJson(line, &record, &parse_error)) {
      status = WY_ERR_INVALID_ARGUMENT;
      error_text = "line " + std::to_string(line_number) + ": " + parse_error;
      break;
    }
    const JsonValue* kind = record.Find("record");
    if (kind != nullptr && kind->IsString()) {
      if (kind->string == "meta") {
        continue;
      }
      if (kind->string == "frame") {
        double dt = 0.0;
        ReadDouble(record, "dt", &dt);
        status = wy_context_frame(ctx, dt);
        if (status == WY_OK) {
          ++frames;
        }
        if (status != WY_OK) {
          error_text = "line " + std::to_string(line_number) + ": frame failed";
          break;
        }
        continue;
      }
      if (kind->string == "commit") {
        uint64_t flags = 0;
        ReadUInt(record, "flags", &flags);
        wy_context_commit(ctx, static_cast<uint32_t>(flags));
        ++commits;
        continue;
      }
      if (kind->string == "message") {
        ++messages;
        continue;
      }
      if (kind->string == "task") {
        ++tasks;
        continue;
      }
      status = WY_ERR_INVALID_ARGUMENT;
      error_text = "line " + std::to_string(line_number) + ": unknown record";
      break;
    }
    const JsonValue* redacted = record.Find("redacted");
    if (redacted != nullptr && redacted->IsBool() && redacted->boolean) {
      ++skipped_redacted;
      continue;
    }
    int32_t type = 0;
    const JsonValue* type_value = record.Find("type");
    if (type_value == nullptr || !type_value->IsNumber()) {
      status = WY_ERR_INVALID_ARGUMENT;
      error_text = "line " + std::to_string(line_number) + ": missing type";
      break;
    }
    type = static_cast<int32_t>(type_value->number);
    DebugInput input;
    if (type >= WY_EVENT_POINTER_DOWN && type <= WY_EVENT_POINTER_LEAVE) {
      input.kind = DebugInputKind::kPointer;
      input.event_type = type;
      ReadFloat(record, "x", &input.x);
      ReadFloat(record, "y", &input.y);
      uint64_t button = 0;
      ReadUInt(record, "button", &button);
      input.button = static_cast<uint32_t>(button);
      int64_t pointer_type = WY_POINTER_TYPE_MOUSE;
      ReadInt(record, "pointer_type", &pointer_type);
      input.pointer_type = static_cast<int32_t>(pointer_type);
      int64_t pointer_id = 0;
      ReadInt(record, "pointer_id", &pointer_id);
      input.pointer_id = static_cast<int32_t>(pointer_id);
      ReadFloat(record, "pressure", &input.pressure);
    } else if (type == WY_EVENT_POINTER_CANCEL) {
      input.kind = DebugInputKind::kPointer;
      input.event_type = type;
      ReadFloat(record, "x", &input.x);
      ReadFloat(record, "y", &input.y);
      int64_t pointer_type = WY_POINTER_TYPE_MOUSE;
      ReadInt(record, "pointer_type", &pointer_type);
      input.pointer_type = static_cast<int32_t>(pointer_type);
      int64_t pointer_id = 0;
      ReadInt(record, "pointer_id", &pointer_id);
      input.pointer_id = static_cast<int32_t>(pointer_id);
      ReadFloat(record, "pressure", &input.pressure);
    } else if (type == WY_EVENT_WHEEL) {
      input.kind = DebugInputKind::kWheel;
      double x = 0.0;
      double y = 0.0;
      ReadDouble(record, "x", &x);
      ReadDouble(record, "y", &y);
      ReadFloat(record, "dx", &input.dx);
      ReadFloat(record, "dy", &input.dy);
      uint64_t modifiers = 0;
      ReadUInt(record, "modifiers", &modifiers);
      input.x = static_cast<float>(x);
      input.y = static_cast<float>(y);
      input.modifiers = static_cast<uint32_t>(modifiers);
    } else if (type == WY_EVENT_KEY_DOWN || type == WY_EVENT_KEY_UP) {
      input.kind = DebugInputKind::kKey;
      input.event_type = type;
      int64_t key = 0;
      ReadInt(record, "key", &key);
      uint64_t modifiers = 0;
      ReadUInt(record, "modifiers", &modifiers);
      input.key = static_cast<int32_t>(key);
      input.modifiers = static_cast<uint32_t>(modifiers);
    } else if (type == WY_EVENT_TEXT_INPUT) {
      input.kind = DebugInputKind::kText;
      const JsonValue* text_value = record.Find("text");
      if (text_value != nullptr && text_value->IsString()) {
        input.text = text_value->string;
      }
    } else if (type == WY_EVENT_TEXT_EDITING) {
      input.kind = DebugInputKind::kTextEditing;
      const JsonValue* text_value = record.Find("text");
      if (text_value != nullptr && text_value->IsString()) {
        input.text = text_value->string;
      }
      int64_t number = 0;
      if (ReadInt(record, "selection_start", &number))
        input.selection_start = static_cast<int32_t>(number);
      if (ReadInt(record, "selection_end", &number))
        input.selection_end = static_cast<int32_t>(number);
      if (ReadInt(record, "composition_start", &number))
        input.composition_start = static_cast<int32_t>(number);
      if (ReadInt(record, "composition_end", &number))
        input.composition_end = static_cast<int32_t>(number);
    } else if (type == WY_EVENT_TEXT_CANDIDATES) {
      input.kind = DebugInputKind::kTextCandidates;
      const JsonValue* candidates = record.Find("candidates");
      if (candidates != nullptr && candidates->IsArray()) {
        for (const JsonValue& candidate : candidates->array) {
          if (candidate.IsString()) {
            input.candidates.push_back(candidate.string);
          }
        }
      }
      int64_t selected = -1;
      ReadInt(record, "selected_candidate", &selected);
      input.selected_candidate = static_cast<int32_t>(selected);
    } else if (type == WY_EVENT_FILE_DROP) {
      input.kind = DebugInputKind::kFileDrop;
      double x = 0.0;
      double y = 0.0;
      ReadDouble(record, "x", &x);
      ReadDouble(record, "y", &y);
      input.x = static_cast<float>(x);
      input.y = static_cast<float>(y);
      const JsonValue* paths = record.Find("paths");
      if (paths != nullptr && paths->IsArray()) {
        for (const JsonValue& path : paths->array) {
          if (path.IsString()) {
            input.paths.push_back(path.string);
          }
        }
      }
      const JsonValue* text_value = record.Find("text");
      if (text_value != nullptr && text_value->IsString()) {
        input.text = text_value->string;
      }
    } else if (type == WY_EVENT_DRAG_ENTER || type == WY_EVENT_DRAG_OVER ||
               type == WY_EVENT_DRAG_LEAVE) {
      input.kind = DebugInputKind::kDrag;
      input.event_type = type;
      double x = 0.0;
      double y = 0.0;
      ReadDouble(record, "x", &x);
      ReadDouble(record, "y", &y);
      input.x = static_cast<float>(x);
      input.y = static_cast<float>(y);
    } else {
      ++warnings;
      continue;
    }
    status = DebugSubmitInput(ctx, std::move(input));
    if (status != WY_OK) {
      error_text = "line " + std::to_string(line_number) + ": " + std::string(StatusName(status));
      break;
    }
    ++inputs;
  }
  if (result != nullptr) {
    JsonWriter out;
    out.BeginObject();
    out.Key("schema");
    out.String("wenyi.replay.result");
    out.Key("schema_version");
    out.UInt(WY_DEBUG_PROTOCOL_VERSION);
    out.Key("kind");
    out.String("replay");
    out.Key("ok");
    out.Bool(status == WY_OK);
    out.Key("lines");
    out.UInt(lines);
    out.Key("inputs");
    out.UInt(inputs);
    out.Key("frames");
    out.UInt(frames);
    out.Key("commits");
    out.UInt(commits);
    out.Key("message_markers");
    out.UInt(messages);
    out.Key("task_markers");
    out.UInt(tasks);
    out.Key("skipped_redacted");
    out.UInt(skipped_redacted);
    out.Key("warnings");
    out.UInt(warnings);
    out.Key("error");
    if (error_text.empty()) {
      out.Null();
    } else {
      out.String(error_text);
    }
    out.EndObject();
    *result = out.Take();
  }
  return status;
}

namespace {

void RecordCommand(wy_context* ctx, std::string_view command, bool internal) {
  DebugControl* control = DebugControlFor(ctx);
  if (control == nullptr || internal) {
    return;
  }
  std::string normalized(
      command.substr(0, std::min<size_t>(command.size(), kDebugMaxCommandBytes)));
  if (command.size() > kDebugMaxCommandBytes) {
    control->command_log_truncated = true;
  }
  control->command_log.push_back(std::move(normalized));
  if (control->command_log.size() > kDebugMaxCommandLog) {
    control->command_log.erase(control->command_log.begin());
    control->command_log_truncated = true;
  }
}

std::string StepResult(bool stepped, uint32_t kind, uint64_t frame, uint32_t count,
                       uint32_t secondary) {
  JsonWriter out;
  out.BeginObject();
  out.Key("stepped");
  out.Bool(stepped);
  out.Key("kind");
  out.String(StepName(kind));
  out.Key("frame");
  out.UInt(frame);
  out.Key("count");
  out.UInt(count);
  out.Key("secondary");
  out.UInt(secondary);
  out.EndObject();
  return out.Take();
}

bool ReadFileText(const std::string& path, std::string* out, std::string* error) {
  std::ifstream file(path, std::ios::binary);
  if (!file.good()) {
    if (error != nullptr) {
      *error = "failed to open " + path;
    }
    return false;
  }
  std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  *out = std::move(text);
  return true;
}

bool WriteFileText(const std::string& path, std::string_view text, std::string* error) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  if (!file.good()) {
    if (error != nullptr) {
      *error = "failed to open " + path;
    }
    return false;
  }
  file.write(text.data(), static_cast<std::streamsize>(text.size()));
  if (!file.good()) {
    if (error != nullptr) {
      *error = "failed to write " + path;
    }
    return false;
  }
  return true;
}

std::string RecordingSummary(const DebugControl& control) {
  JsonWriter out;
  out.BeginObject();
  out.Key("active");
  out.Bool(control.recording);
  out.Key("path");
  out.String(control.record_path);
  out.Key("lines");
  out.UInt(control.record_lines);
  out.Key("bytes");
  out.UInt(control.record_buffer.size());
  out.Key("truncated");
  out.Bool(control.record_truncated);
  out.EndObject();
  return out.Take();
}

std::string HelpJson() {
  JsonWriter out;
  out.BeginObject();
  out.Key("schema");
  out.String("wenyi.debug.help");
  out.Key("schema_version");
  out.UInt(WY_DEBUG_PROTOCOL_VERSION);
  out.Key("commands");
  out.BeginArray();
  static const char* kCommands[] = {"info",
                                    "snapshot",
                                    "debug.state",
                                    "debug.pause",
                                    "debug.resume",
                                    "debug.step",
                                    "debug.breakpoint.add",
                                    "debug.breakpoint.remove",
                                    "debug.breakpoint.clear",
                                    "debug.breakpoint.list",
                                    "debug.watch.add",
                                    "debug.watch.remove",
                                    "debug.watch.clear",
                                    "debug.watch.list",
                                    "debug.checkpoint",
                                    "debug.restore",
                                    "debug.trace",
                                    "input.pointer",
                                    "input.key",
                                    "input.text",
                                    "input.text_editing",
                                    "input.text_candidates",
                                    "input.file_drop",
                                    "input.wheel",
                                    "input.drag",
                                    "automation.query",
                                    "automation.invoke",
                                    "wait",
                                    "replay.run",
                                    "replay.record.start",
                                    "replay.record.stop",
                                    "replay.state",
                                    "capture",
                                    "diff",
                                    "image.diff",
                                    "bundle.write",
                                    "stack",
                                    "error.context",
                                    "environment",
                                    "redaction.mode",
                                    "debug.session.acquire",
                                    "debug.session.release",
                                    "debug.session.takeover",
                                    "debug.session.list",
                                    "help",
                                    "quit"};
  for (const char* command : kCommands) {
    out.String(command);
  }
  out.EndArray();
  out.Key("step_kinds");
  out.BeginArray();
  out.String("frame");
  out.String("event");
  out.String("message");
  out.String("task");
  out.String("task_completion");
  out.EndArray();
  out.Key("breakpoint_domains");
  out.BeginArray();
  out.String("component");
  out.String("page");
  out.String("route");
  out.String("window");
  out.String("state");
  out.String("message");
  out.String("task");
  out.EndArray();
  out.Key("condition_sources");
  out.BeginArray();
  for (uint32_t source = 0; source <= static_cast<uint32_t>(DebugConditionSource::kQueuedTasks);
       ++source) {
    out.String(ConditionSourceName(source));
  }
  out.EndArray();
  out.Key("condition_ops");
  out.BeginArray();
  for (uint32_t op = 0; op <= static_cast<uint32_t>(DebugConditionOp::kFalsy); ++op) {
    out.String(ConditionOpName(op));
  }
  out.EndArray();
  out.EndObject();
  return out.Take();
}

}  // namespace

}  // namespace

std::string DebugCommandJson(wy_context* ctx, std::string_view command) {
  JsonValue request;
  std::string parse_error;
  if (!diag::ParseJson(command, &request, &parse_error)) {
    return ErrorResponse(nullptr, "", WY_ERR_INVALID_ARGUMENT, parse_error, "debug.parse");
  }
  const JsonValue* id = request.Find("id");
  if (!request.IsObject()) {
    return ErrorResponse(id, "", WY_ERR_INVALID_ARGUMENT, "command must be a JSON object");
  }
  const JsonValue* schema = request.Find("schema");
  if (schema != nullptr && (!schema->IsString() || schema->string != WY_DEBUG_COMMAND_SCHEMA)) {
    return ErrorResponse(id, "", WY_ERR_INVALID_ARGUMENT, "unsupported command schema");
  }
  const JsonValue* version = request.Find("schema_version");
  if (version != nullptr &&
      (!version->IsNumber() || version->number != WY_DEBUG_PROTOCOL_VERSION)) {
    return ErrorResponse(id, "", WY_ERR_ABI_TOO_OLD, "unsupported command schema version");
  }
  const JsonValue* command_value = request.Find("command");
  if (command_value == nullptr || !command_value->IsString()) {
    return ErrorResponse(id, "", WY_ERR_INVALID_ARGUMENT, "command name is required");
  }
  const std::string name = command_value->string;
  if (ctx == nullptr) {
    return ErrorResponse(id, name, WY_ERR_INVALID_HANDLE, "no context");
  }
  if (wy_context_is_owner_thread(ctx) == 0) {
    return ErrorResponse(id, name, WY_ERR_WRONG_THREAD, "debug command is owner-thread only");
  }
  DebugControl* control = DebugControlFor(ctx);
  if (control != nullptr) {
    control->tracking = true;
  }
  const JsonValue* internal_value = request.Find("internal");
  const bool internal_command =
      internal_value != nullptr && internal_value->IsBool() && internal_value->boolean;
  RecordCommand(ctx, command, internal_command);
  std::string session_error;
  if (!CheckSessionAccess(control, request, name, &session_error)) {
    return ErrorResponse(id, name, WY_ERR_BUSY, session_error);
  }
  wy_app* app = AppForContext(ctx);
  try {
    if (name == "info" || name == "environment") {
      wy_buffer* buffer = nullptr;
      const wy_status status = wy_diagnostics_info_json(&buffer);
      if (status != WY_OK) {
        return ErrorResponse(id, name, status, "diagnostics info failed");
      }
      return OkResponse(id, name, TakeBuffer(buffer));
    }
    if (name == "help") {
      return OkResponse(id, name, HelpJson());
    }
    if (name == "quit") {
      JsonWriter out;
      out.BeginObject();
      out.Key("quit");
      out.Bool(true);
      out.EndObject();
      return OkResponse(id, name, out.Take());
    }
    if (name == "snapshot") {
      const std::string kind = ReadStringOr(request, "kind", "core");
      uint32_t snapshot_flags = 0;
      const std::string redaction = ReadStringOr(request, "redaction", "");
      if (redaction == "strict") {
        snapshot_flags |= WY_DIAG_SNAPSHOT_STRICT_REDACTION;
      } else if (!redaction.empty() && redaction != "default") {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT,
                             "redaction must be default or strict");
      }
      const JsonValue* category_value = request.Find("category");
      uint32_t category = 0;
      if (category_value == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "category is required");
      }
      if (category_value->IsString()) {
        const bool found = kind == "runtime" ? RuntimeCategoryId(category_value->string, &category)
                                             : CoreCategoryId(category_value->string, &category);
        if (!found) {
          return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "unknown category");
        }
      } else if (category_value->IsNumber()) {
        category = static_cast<uint32_t>(category_value->number);
      } else {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT,
                             "category must be a name or integer");
      }
      wy_buffer* buffer = nullptr;
      wy_status status = WY_OK;
      if (kind == "runtime") {
        if (app == nullptr) {
          return ErrorResponse(id, name, WY_ERR_UNSUPPORTED, "runtime snapshot requires an app");
        }
        status = wy_app_snapshot_json_ex(app, category, snapshot_flags, &buffer);
      } else {
        status = wy_context_snapshot_json(ctx, category, snapshot_flags, &buffer);
      }
      if (status != WY_OK) {
        return ErrorResponse(id, name, status, "snapshot failed");
      }
      return OkResponse(id, name, TakeBuffer(buffer));
    }
    if (name == "redaction.mode") {
      const std::string requested = ReadStringOr(request, "mode", "");
      uint32_t mode = 0;
      if (requested.empty() || requested == "default") {
        mode = WY_DIAG_REDACTION_DEFAULT;
      } else if (requested == "strict") {
        mode = WY_DIAG_REDACTION_STRICT;
      } else {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "mode must be default or strict");
      }
      const wy_status status = wy_diagnostics_set_redaction_mode(ctx, mode);
      if (status != WY_OK) {
        return ErrorResponse(id, name, status, "redaction mode update failed");
      }
      JsonWriter out;
      out.BeginObject();
      out.Key("mode");
      out.String(mode == WY_DIAG_REDACTION_STRICT ? "strict" : "default");
      out.Key("annotated_secrets");
      out.String("redacted");
      out.EndObject();
      return OkResponse(id, name, out.Take());
    }
    if (name == "debug.session.list") {
      if (control == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_STATE, "debug control unavailable");
      }
      wenyi::PruneDebugSessions(control);
      JsonWriter out;
      out.BeginObject();
      out.Key("sessions");
      out.Literal([&]() {
        JsonWriter summary;
        wenyi::AppendSessionsSummary(summary, *control);
        return summary.Take();
      }());
      out.EndObject();
      return OkResponse(id, name, out.Take());
    }
    if (name == "debug.session.acquire") {
      if (control == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_STATE, "debug control unavailable");
      }
      const std::string session_id = ReadSessionId(request);
      if (session_id.empty()) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT,
                             "session_id is required and must be 1..128 safe bytes");
      }
      uint32_t mode = 0;
      const std::string mode_name = ReadStringOr(request, "mode", "observe");
      if (!SessionModeFromName(mode_name, &mode)) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "unknown session mode");
      }
      uint64_t lease_ms = kDebugDefaultLeaseMs;
      const JsonValue* lease_value = request.Find("lease_ms");
      if (lease_value != nullptr) {
        if (!lease_value->IsNumber() || lease_value->number < 1.0 ||
            lease_value->number > static_cast<double>(kDebugMaxLeaseMs)) {
          return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT,
                               "lease_ms must be within 1..3600000");
        }
        lease_ms = static_cast<uint64_t>(lease_value->number);
      }
      wenyi::PruneDebugSessions(control);
      if (mode != 0) {
        if (control->human_takeover && control->takeover_holder != session_id) {
          return ErrorResponse(id, name, WY_ERR_BUSY, "human takeover active");
        }
        DebugSessionLease* exclusive = FindExclusiveSession(control);
        if (exclusive != nullptr && exclusive->id != session_id) {
          return ErrorResponse(id, name, WY_ERR_BUSY, "session lease held by " + exclusive->id);
        }
      }
      const auto existing =
          std::find_if(control->sessions.begin(), control->sessions.end(),
                       [&](const DebugSessionLease& session) { return session.id == session_id; });
      if (existing == control->sessions.end() && control->sessions.size() >= kDebugMaxSessions) {
        return ErrorResponse(id, name, WY_ERR_LIMIT, "session lease limit reached");
      }
      DebugSessionLease lease;
      lease.id = session_id;
      lease.mode = mode;
      lease.lease_ms = static_cast<uint32_t>(lease_ms);
      lease.expires = std::chrono::steady_clock::now() + std::chrono::milliseconds(lease_ms);
      lease.takeover_holder = control->human_takeover && control->takeover_holder == session_id;
      if (existing == control->sessions.end()) {
        control->sessions.push_back(lease);
      } else {
        *existing = lease;
      }
      JsonWriter out;
      out.BeginObject();
      out.Key("acquired");
      out.Bool(true);
      out.Key("session");
      out.BeginObject();
      out.Key("id");
      out.String(lease.id);
      out.Key("mode");
      out.String(SessionModeName(lease.mode));
      out.Key("exclusive");
      out.Bool(IsExclusiveSession(lease));
      out.Key("lease_ms");
      out.UInt(lease.lease_ms);
      out.EndObject();
      out.Key("sessions");
      out.Literal([&]() {
        JsonWriter summary;
        wenyi::AppendSessionsSummary(summary, *control);
        return summary.Take();
      }());
      out.EndObject();
      return OkResponse(id, name, out.Take());
    }
    if (name == "debug.session.release") {
      if (control == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_STATE, "debug control unavailable");
      }
      const std::string session_id = ReadSessionId(request);
      if (session_id.empty()) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "session_id is required");
      }
      wenyi::PruneDebugSessions(control);
      bool released = false;
      const size_t before = control->sessions.size();
      control->sessions.erase(std::remove_if(control->sessions.begin(), control->sessions.end(),
                                             [&](const DebugSessionLease& session) {
                                               return session.id == session_id;
                                             }),
                              control->sessions.end());
      released = control->sessions.size() != before;
      bool takeover_released = false;
      if (control->human_takeover && control->takeover_holder == session_id) {
        control->human_takeover = false;
        control->takeover_holder.clear();
        control->takeover_lease_ms = 0;
        takeover_released = true;
      }
      JsonWriter out;
      out.BeginObject();
      out.Key("released");
      out.Bool(released || takeover_released);
      out.Key("takeover_released");
      out.Bool(takeover_released);
      out.Key("session_id");
      out.String(session_id);
      out.Key("sessions");
      out.Literal([&]() {
        JsonWriter summary;
        wenyi::AppendSessionsSummary(summary, *control);
        return summary.Take();
      }());
      out.EndObject();
      return OkResponse(id, name, out.Take());
    }
    if (name == "debug.session.takeover") {
      if (control == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_STATE, "debug control unavailable");
      }
      const std::string session_id = ReadSessionId(request);
      if (session_id.empty()) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "session_id is required");
      }
      uint64_t lease_ms = kDebugDefaultLeaseMs;
      const JsonValue* lease_value = request.Find("lease_ms");
      if (lease_value != nullptr) {
        if (!lease_value->IsNumber() || lease_value->number < 1.0 ||
            lease_value->number > static_cast<double>(kDebugMaxLeaseMs)) {
          return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT,
                               "lease_ms must be within 1..3600000");
        }
        lease_ms = static_cast<uint64_t>(lease_value->number);
      }
      wenyi::PruneDebugSessions(control);
      if (control->human_takeover && control->takeover_holder != session_id) {
        return ErrorResponse(id, name, WY_ERR_BUSY,
                             "human takeover already held by " + control->takeover_holder);
      }
      std::vector<std::string> revoked;
      control->sessions.erase(std::remove_if(control->sessions.begin(), control->sessions.end(),
                                             [&](const DebugSessionLease& session) {
                                               if (IsExclusiveSession(session)) {
                                                 revoked.push_back(session.id);
                                                 return true;
                                               }
                                               return false;
                                             }),
                              control->sessions.end());
      control->human_takeover = true;
      control->takeover_holder = session_id;
      control->takeover_lease_ms = static_cast<uint32_t>(lease_ms);
      control->takeover_expires =
          std::chrono::steady_clock::now() + std::chrono::milliseconds(lease_ms);
      const bool pause_requested = ReadBool(request, "pause", false);
      if (pause_requested && !control->paused) {
        DebugPause(ctx, DebugStopReason::kPause, DebugDomain::kComponent, 0, 0);
      }
      JsonWriter out;
      out.BeginObject();
      out.Key("takeover");
      out.BeginObject();
      out.Key("active");
      out.Bool(true);
      out.Key("holder");
      out.String(session_id);
      out.Key("lease_ms");
      out.UInt(control->takeover_lease_ms);
      out.Key("paused");
      out.Bool(control->paused);
      out.EndObject();
      out.Key("revoked_sessions");
      out.BeginArray();
      for (const std::string& id_value : revoked) {
        out.String(id_value);
      }
      out.EndArray();
      out.Key("sessions");
      out.Literal([&]() {
        JsonWriter summary;
        wenyi::AppendSessionsSummary(summary, *control);
        return summary.Take();
      }());
      out.EndObject();
      return OkResponse(id, name, out.Take());
    }
    if (name == "debug.state" || name == "debug.trace") {
      return OkResponse(id, name, DebugStateJson(ctx));
    }
    if (name == "debug.pause") {
      DebugDomain domain = DebugDomain::kComponent;
      uint64_t target = 0;
      uint64_t key = 0;
      const JsonValue* pause = request.Find("pause");
      if (pause != nullptr && pause->IsObject()) {
        const JsonValue* domain_value = pause->Find("domain");
        if (domain_value != nullptr && domain_value->IsString()) {
          DomainFromName(domain_value->string, &domain);
        } else if (domain_value != nullptr && domain_value->IsNumber()) {
          domain = static_cast<DebugDomain>(static_cast<uint32_t>(domain_value->number));
        }
        ReadUInt(*pause, "id", &target);
        ReadUInt(*pause, "key", &key);
      }
      DebugPause(ctx, DebugStopReason::kPause, domain, target, key);
      return OkResponse(id, name, DebugStateJson(ctx));
    }
    if (name == "debug.resume") {
      if (control != nullptr) {
        control->paused = false;
        control->step_budget = 0;
      }
      return OkResponse(id, name, DebugStateJson(ctx));
    }
    if (name == "debug.step") {
      const std::string kind_name = ReadStringOr(request, "kind", "frame");
      uint32_t step_kind = WY_DEBUG_STEP_FRAME;
      if (!StepFromName(kind_name, &step_kind)) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "unknown step kind");
      }
      if (control == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_STATE, "debug control unavailable");
      }
      control->paused = true;
      control->pause_reason = static_cast<uint32_t>(DebugStopReason::kStep);
      control->step_kind = step_kind;
      control->step_budget = 1;
      bool stepped = false;
      uint32_t count = 0;
      uint32_t secondary = 0;
      const uint64_t frame_before = ctx->frame_index;
      wy_status status = WY_OK;
      switch (step_kind) {
        case WY_DEBUG_STEP_FRAME: {
          wy_context_commit(ctx, WY_COMMIT_FORCE);
          stepped = ctx->frame_index != frame_before;
          count = static_cast<uint32_t>(ctx->frame_index - frame_before);
          break;
        }
        case WY_DEBUG_STEP_EVENT: {
          bool applied = false;
          status = DebugApplyQueuedInput(ctx, &applied);
          if (!applied && status == WY_OK && ctx->platform != nullptr) {
            PlatformEvent platform_event;
            if (ctx->platform->poll_event(ctx->native_window, &platform_event)) {
              const int32_t type = DispatchPlatformEvent(ctx, platform_event);
              applied = type >= 0;
            }
          }
          stepped = applied;
          count = applied ? 1u : 0u;
          control->step_budget = 0;
          break;
        }
        case WY_DEBUG_STEP_MESSAGE: {
          if (app == nullptr) {
            return ErrorResponse(id, name, WY_ERR_UNSUPPORTED, "message step requires an app");
          }
          status = wy_app_pump_messages(app, 1, &count);
          stepped = count != 0;
          break;
        }
        case WY_DEBUG_STEP_TASK: {
          if (app == nullptr) {
            return ErrorResponse(id, name, WY_ERR_UNSUPPORTED, "task step requires an app");
          }
          status = wy_app_pump_tasks(app, 1, &count);
          stepped = count != 0;
          break;
        }
        case WY_DEBUG_STEP_TASK_COMPLETION: {
          if (app == nullptr) {
            return ErrorResponse(id, name, WY_ERR_UNSUPPORTED, "task step requires an app");
          }
          for (uint32_t attempt = 0; attempt < 64; ++attempt) {
            bool pending = false;
            {
              std::lock_guard<std::mutex> lock(app->runtime.task_mutex);
              pending = !app->runtime.task_queue.empty();
            }
            if (!pending) {
              break;
            }
            control->step_budget = 1;
            uint32_t ran = 0;
            status = wy_app_pump_tasks(app, 1, &ran);
            if (status != WY_OK) {
              break;
            }
            if (ran != 0) {
              count = ran;
              stepped = true;
              break;
            }
          }
          break;
        }
        default:
          return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "unknown step kind");
      }
      if (status != WY_OK) {
        return ErrorResponse(id, name, status, "step failed");
      }
      return OkResponse(id, name,
                        StepResult(stepped, step_kind, ctx->frame_index, count, secondary));
    }
    if (name == "debug.breakpoint.add") {
      if (control == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_STATE, "debug control unavailable");
      }
      if (control->breakpoints.size() >= kDebugMaxBreakpoints) {
        return ErrorResponse(id, name, WY_ERR_LIMIT, "breakpoint limit reached");
      }
      DebugBreakpoint breakpoint;
      const JsonValue* domain_value = request.Find("domain");
      if (domain_value == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "domain is required");
      }
      DebugDomain domain = DebugDomain::kComponent;
      if (domain_value->IsString()) {
        if (!DomainFromName(domain_value->string, &domain)) {
          return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "unknown breakpoint domain");
        }
      } else if (domain_value->IsNumber()) {
        if (domain_value->number < 0.0 ||
            domain_value->number > static_cast<double>(DebugDomain::kTask)) {
          return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT,
                               "breakpoint domain is out of range");
        }
        domain = static_cast<DebugDomain>(static_cast<uint32_t>(domain_value->number));
      } else {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "domain must be a name or integer");
      }
      breakpoint.domain = static_cast<uint32_t>(domain);
      ReadUInt(request, "target", &breakpoint.target);
      ReadUInt(request, "key", &breakpoint.key);
      breakpoint.enabled = ReadBool(request, "enabled", true);
      breakpoint.id = control->next_breakpoint++;
      const JsonValue* condition = request.Find("condition");
      if (condition == nullptr) {
        condition = request.Find("if");
      }
      if (condition != nullptr) {
        std::string condition_error;
        if (!ParseCondition(*condition, &breakpoint.condition, &condition_error)) {
          return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, condition_error);
        }
        breakpoint.has_condition = true;
      }
      control->breakpoints.push_back(std::move(breakpoint));
      JsonWriter out;
      out.BeginObject();
      out.Key("breakpoint");
      AppendBreakpointJson(out, control->breakpoints.back());
      out.EndObject();
      return OkResponse(id, name, out.Take());
    }
    if (name == "debug.breakpoint.remove") {
      if (control == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_STATE, "debug control unavailable");
      }
      uint64_t breakpoint_id = 0;
      if (!ReadUInt(request, "target", &breakpoint_id) &&
          !ReadUInt(request, "breakpoint", &breakpoint_id)) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "target breakpoint id is required");
      }
      const auto found = std::find_if(
          control->breakpoints.begin(), control->breakpoints.end(),
          [breakpoint_id](const DebugBreakpoint& value) { return value.id == breakpoint_id; });
      if (found == control->breakpoints.end()) {
        return ErrorResponse(id, name, WY_ERR_NOT_FOUND, "breakpoint not found");
      }
      control->breakpoints.erase(found);
      JsonWriter out;
      out.BeginObject();
      out.Key("removed");
      out.UInt(breakpoint_id);
      out.EndObject();
      return OkResponse(id, name, out.Take());
    }
    if (name == "debug.breakpoint.clear") {
      if (control != nullptr) {
        control->breakpoints.clear();
      }
      JsonWriter out;
      out.BeginObject();
      out.Key("cleared");
      out.Bool(true);
      out.EndObject();
      return OkResponse(id, name, out.Take());
    }
    if (name == "debug.breakpoint.list") {
      JsonWriter out;
      out.BeginObject();
      out.Key("breakpoints");
      out.BeginArray();
      if (control != nullptr) {
        for (DebugBreakpoint& breakpoint : control->breakpoints) {
          AppendBreakpointJson(out, breakpoint);
        }
      }
      out.EndArray();
      out.EndObject();
      return OkResponse(id, name, out.Take());
    }
    if (name == "debug.watch.add") {
      if (control == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_STATE, "debug control unavailable");
      }
      if (control->watches.size() >= kDebugMaxWatches) {
        return ErrorResponse(id, name, WY_ERR_LIMIT, "watch limit reached");
      }
      const JsonValue* condition = request.Find("condition");
      if (condition == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "condition is required");
      }
      DebugWatch watch;
      std::string condition_error;
      if (!ParseCondition(*condition, &watch.condition, &condition_error)) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, condition_error);
      }
      watch.id = control->next_watch++;
      watch.label = ReadStringOr(request, "label", "");
      watch.enabled = ReadBool(request, "enabled", true);
      const ConditionValue value = EvaluateCondition(ctx, watch.condition);
      watch.samples = 1;
      watch.last_valid = value.kind != ConditionValue::Kind::kMissing;
      watch.last_number = value.number;
      watch.last_boolean = value.boolean;
      watch.last_text = value.text;
      watch.last_frame = ctx->frame_index;
      watch.last_kind = value.kind == ConditionValue::Kind::kNumber
                            ? 0u
                            : (value.kind == ConditionValue::Kind::kBoolean
                                   ? 1u
                                   : (value.kind == ConditionValue::Kind::kString ? 2u : 3u));
      if (watch.last_valid && CompareCondition(watch.condition, value)) {
        ++watch.hits;
      }
      control->watches.push_back(std::move(watch));
      JsonWriter out;
      out.BeginObject();
      out.Key("watch");
      AppendWatchJson(out, control->watches.back(), ctx, app);
      out.EndObject();
      return OkResponse(id, name, out.Take());
    }
    if (name == "debug.watch.remove") {
      if (control == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_STATE, "debug control unavailable");
      }
      uint64_t watch_id = 0;
      if (!ReadUInt(request, "target", &watch_id) && !ReadUInt(request, "watch", &watch_id)) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "target watch id is required");
      }
      const auto found =
          std::find_if(control->watches.begin(), control->watches.end(),
                       [watch_id](const DebugWatch& value) { return value.id == watch_id; });
      if (found == control->watches.end()) {
        return ErrorResponse(id, name, WY_ERR_NOT_FOUND, "watch not found");
      }
      control->watches.erase(found);
      JsonWriter out;
      out.BeginObject();
      out.Key("removed");
      out.UInt(watch_id);
      out.EndObject();
      return OkResponse(id, name, out.Take());
    }
    if (name == "debug.watch.clear") {
      if (control != nullptr) {
        control->watches.clear();
      }
      JsonWriter out;
      out.BeginObject();
      out.Key("cleared");
      out.Bool(true);
      out.EndObject();
      return OkResponse(id, name, out.Take());
    }
    if (name == "debug.watch.list") {
      JsonWriter out;
      out.BeginObject();
      out.Key("watches");
      out.BeginArray();
      if (control != nullptr) {
        for (const DebugWatch& watch : control->watches) {
          AppendWatchJson(out, watch, ctx, app);
        }
      }
      out.EndArray();
      out.EndObject();
      return OkResponse(id, name, out.Take());
    }
    if (name == "debug.checkpoint") {
      return OkResponse(id, name, CheckpointJson(app));
    }
    if (name == "debug.restore") {
      if (app == nullptr) {
        return ErrorResponse(id, name, WY_ERR_UNSUPPORTED, "restore requires an app");
      }
      const JsonValue* checkpoint = request.Find("checkpoint");
      JsonValue loaded;
      if (checkpoint == nullptr) {
        const std::string path = ReadStringOr(request, "path", "");
        if (path.empty()) {
          return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT,
                               "checkpoint object or path is required");
        }
        std::string file_text;
        std::string file_error;
        if (!ReadFileText(path, &file_text, &file_error)) {
          return ErrorResponse(id, name, WY_ERR_IO, file_error);
        }
        std::string load_error;
        if (!diag::ParseJson(file_text, &loaded, &load_error)) {
          return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, load_error);
        }
        checkpoint = &loaded;
      }
      std::string restore_result;
      const wy_status status = RestoreCheckpointJson(app, *checkpoint, &restore_result);
      if (status != WY_OK) {
        return ErrorResponse(id, name, status, "checkpoint restore failed");
      }
      return OkResponse(id, name, restore_result);
    }
    if (name.rfind("input.", 0) == 0) {
      DebugInput input;
      wy_status status = WY_OK;
      if (name == "input.pointer" || name == "input.drag") {
        int32_t event_type = -1;
        const JsonValue* event = request.Find("event");
        if (event != nullptr && event->IsString()) {
          event_type = name == "input.drag" ? DragEventFromName(event->string)
                                            : PointerEventFromName(event->string);
        } else {
          int64_t type_value = -1;
          ReadInt(request, "type", &type_value);
          event_type = static_cast<int32_t>(type_value);
          input.event_type = event_type;
        }
        if (event_type < 0) {
          return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "unknown event type");
        }
        input.kind = name == "input.drag" ? DebugInputKind::kDrag : DebugInputKind::kPointer;
        input.event_type = event_type;
        double x = 0.0;
        double y = 0.0;
        ReadDouble(request, "x", &x);
        ReadDouble(request, "y", &y);
        input.x = static_cast<float>(x);
        input.y = static_cast<float>(y);
        uint64_t button = 0;
        ReadUInt(request, "button", &button);
        input.button = static_cast<uint32_t>(button);
        int64_t pointer_type = WY_POINTER_TYPE_MOUSE;
        ReadInt(request, "pointer_type", &pointer_type);
        input.pointer_type = static_cast<int32_t>(pointer_type);
        int64_t pointer_id = 0;
        ReadInt(request, "pointer_id", &pointer_id);
        input.pointer_id = static_cast<int32_t>(pointer_id);
        ReadFloat(request, "pressure", &input.pressure);
      } else if (name == "input.key") {
        int32_t event_type = -1;
        const JsonValue* event = request.Find("event");
        if (event != nullptr && event->IsString()) {
          event_type = KeyEventFromName(event->string);
        } else {
          int64_t type_value = -1;
          ReadInt(request, "type", &type_value);
          event_type = static_cast<int32_t>(type_value);
          input.event_type = event_type;
        }
        if (event_type != WY_EVENT_KEY_DOWN && event_type != WY_EVENT_KEY_UP) {
          return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "unknown key event type");
        }
        input.kind = DebugInputKind::kKey;
        input.event_type = event_type;
        int64_t key = 0;
        ReadInt(request, "key", &key);
        input.key = static_cast<int32_t>(key);
        uint64_t modifiers = 0;
        ReadUInt(request, "modifiers", &modifiers);
        input.modifiers = static_cast<uint32_t>(modifiers);
      } else if (name == "input.text") {
        input.kind = DebugInputKind::kText;
        input.text = ReadStringOr(request, "text", "");
      } else if (name == "input.text_editing") {
        input.kind = DebugInputKind::kTextEditing;
        input.text = ReadStringOr(request, "text", "");
        int64_t number = 0;
        if (ReadInt(request, "selection_start", &number))
          input.selection_start = static_cast<int32_t>(number);
        if (ReadInt(request, "selection_end", &number))
          input.selection_end = static_cast<int32_t>(number);
        if (ReadInt(request, "composition_start", &number))
          input.composition_start = static_cast<int32_t>(number);
        if (ReadInt(request, "composition_end", &number))
          input.composition_end = static_cast<int32_t>(number);
      } else if (name == "input.text_candidates") {
        input.kind = DebugInputKind::kTextCandidates;
        const JsonValue* candidates = request.Find("candidates");
        if (candidates != nullptr && candidates->IsArray()) {
          for (const JsonValue& candidate : candidates->array) {
            if (candidate.IsString()) {
              input.candidates.push_back(candidate.string);
            }
          }
        }
        int64_t selected = -1;
        ReadInt(request, "selected_candidate", &selected);
        input.selected_candidate = static_cast<int32_t>(selected);
      } else if (name == "input.file_drop") {
        input.kind = DebugInputKind::kFileDrop;
        const JsonValue* paths = request.Find("paths");
        if (paths != nullptr && paths->IsArray()) {
          for (const JsonValue& path : paths->array) {
            if (path.IsString()) {
              input.paths.push_back(path.string);
            }
          }
        }
        input.text = ReadStringOr(request, "text", "");
        double x = 0.0;
        double y = 0.0;
        ReadDouble(request, "x", &x);
        ReadDouble(request, "y", &y);
        input.x = static_cast<float>(x);
        input.y = static_cast<float>(y);
      } else if (name == "input.wheel") {
        input.kind = DebugInputKind::kWheel;
        double x = 0.0;
        double y = 0.0;
        ReadDouble(request, "x", &x);
        ReadDouble(request, "y", &y);
        ReadFloat(request, "dx", &input.dx);
        ReadFloat(request, "dy", &input.dy);
        input.x = static_cast<float>(x);
        input.y = static_cast<float>(y);
        uint64_t modifiers = 0;
        ReadUInt(request, "modifiers", &modifiers);
        input.modifiers = static_cast<uint32_t>(modifiers);
      } else {
        return ErrorResponse(id, name, WY_ERR_NOT_FOUND, "unknown input command");
      }
      const bool queued = DebugIsPaused(ctx);
      status = DebugSubmitInput(ctx, std::move(input));
      if (status != WY_OK) {
        return ErrorResponse(id, name, status, "input injection failed");
      }
      JsonWriter out;
      out.BeginObject();
      out.Key("accepted");
      out.Bool(true);
      out.Key("queued");
      out.Bool(queued);
      out.EndObject();
      return OkResponse(id, name, out.Take());
    }
    if (name == "automation.query") {
      wy_automation_query_desc desc = {};
      desc.struct_size = WY_AUTOMATION_QUERY_DESC_MIN_SIZE;
      std::string automation_id = ReadStringOr(request, "automation_id", "");
      std::string role = ReadStringOr(request, "role", "");
      std::string search_name = ReadStringOr(request, "name", "");
      uint64_t limit = 0;
      ReadUInt(request, "limit", &limit);
      desc.automation_id = automation_id.empty() ? nullptr : automation_id.c_str();
      desc.role = role.empty() ? nullptr : role.c_str();
      desc.name = search_name.empty() ? nullptr : search_name.c_str();
      desc.limit = static_cast<uint32_t>(limit);
      wy_buffer* buffer = nullptr;
      const wy_status status = wy_context_automation_query_json(ctx, &desc, &buffer);
      if (status != WY_OK) {
        return ErrorResponse(id, name, status, "automation query failed");
      }
      return OkResponse(id, name, TakeBuffer(buffer));
    }
    if (name == "automation.invoke") {
      const std::string automation_id = ReadStringOr(request, "automation_id", "");
      if (automation_id.empty()) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "automation_id is required");
      }
      uint32_t action = 0;
      const JsonValue* action_value = request.Find("action");
      if (action_value == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "action is required");
      }
      if (action_value->IsString()) {
        action = ActionFromName(action_value->string);
      } else if (action_value->IsNumber()) {
        action = static_cast<uint32_t>(action_value->number);
      }
      if (action == 0) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "unknown action");
      }
      wy_value value = wy_value_zero();
      std::string text_storage;
      bool has_value = false;
      const JsonValue* value_json = request.Find("value");
      if (value_json == nullptr) {
        value_json = request.Find("args");
        if (value_json != nullptr && value_json->IsArray() && !value_json->array.empty()) {
          value_json = &value_json->array.front();
        }
      }
      if (value_json != nullptr) {
        if (!JsonToWyValue(*value_json, &value, &text_storage)) {
          return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "invalid action value");
        }
        has_value = true;
      }
      wy_buffer* buffer = nullptr;
      const wy_status status = wy_context_automation_invoke_json(
          ctx, automation_id.c_str(), action, has_value ? &value : nullptr, &buffer);
      if (status != WY_OK) {
        std::string document = TakeBuffer(buffer);
        if (!document.empty()) {
          return OkResponse(id, name, document);
        }
        return ErrorResponse(id, name, status, "automation invoke failed");
      }
      return OkResponse(id, name, TakeBuffer(buffer));
    }
    if (name == "wait") {
      uint32_t condition = 0;
      const JsonValue* condition_value = request.Find("condition");
      if (condition_value == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "condition is required");
      }
      if (condition_value->IsString()) {
        if (!WaitConditionFromName(condition_value->string, &condition)) {
          return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "unknown wait condition");
        }
      } else if (condition_value->IsNumber()) {
        condition = static_cast<uint32_t>(condition_value->number);
      }
      if (condition == WY_DIAG_WAIT_PREDICATE) {
        return ErrorResponse(id, name, WY_ERR_UNSUPPORTED,
                             "predicate waits require a native callback");
      }
      uint64_t timeout = 0;
      ReadUInt(request, "timeout_ms", &timeout);
      wy_status status = WY_OK;
      if (app != nullptr) {
        status = wy_app_wait_for(app, condition, nullptr, nullptr, static_cast<uint32_t>(timeout));
      } else {
        status = wy_context_wait_for(ctx, condition, static_cast<uint32_t>(timeout));
      }
      if (status != WY_OK) {
        return ErrorResponse(id, name, status, "wait failed");
      }
      JsonWriter out;
      out.BeginObject();
      const char* condition_name = nullptr;
      WaitConditionName(condition, &condition_name);
      out.Key("condition");
      out.String(condition_name == nullptr ? "" : condition_name);
      out.Key("satisfied");
      out.Bool(true);
      out.EndObject();
      return OkResponse(id, name, out.Take());
    }
    if (name == "replay.run") {
      std::string replay_text;
      const std::string inline_text = ReadStringOr(request, "jsonl", "");
      if (!inline_text.empty()) {
        replay_text = inline_text;
      } else {
        const std::string path = ReadStringOr(request, "path", "");
        if (path.empty()) {
          return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "jsonl or path is required");
        }
        std::string file_error;
        if (!ReadFileText(path, &replay_text, &file_error)) {
          return ErrorResponse(id, name, WY_ERR_IO, file_error);
        }
      }
      std::string replay_result;
      const wy_status status = ReplayJsonlText(ctx, replay_text, &replay_result);
      if (status != WY_OK) {
        return ErrorResponse(id, name, status, replay_result);
      }
      return OkResponse(id, name, replay_result);
    }
    if (name == "replay.record.start") {
      if (control == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_STATE, "debug control unavailable");
      }
      if (control->recording) {
        return ErrorResponse(id, name, WY_ERR_BUSY, "recording is already active");
      }
      const std::string path = ReadStringOr(request, "path", "");
      if (path.empty()) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "path is required");
      }
      control->recording = true;
      control->record_path = path;
      control->record_buffer.clear();
      control->record_lines = 1;
      control->record_truncated = false;
      control->record_buffer = "{\"record\":\"meta\",\"schema_version\":1,\"debug_protocol\":1}\n";
      return OkResponse(id, name, RecordingSummary(*control));
    }
    if (name == "replay.record.stop") {
      if (control == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_STATE, "debug control unavailable");
      }
      if (!control->recording) {
        return ErrorResponse(id, name, WY_ERR_INVALID_STATE, "recording is not active");
      }
      std::string file_error;
      const std::string path = control->record_path;
      if (!WriteFileText(path, control->record_buffer, &file_error)) {
        return ErrorResponse(id, name, WY_ERR_IO, file_error);
      }
      control->recording = false;
      return OkResponse(id, name, RecordingSummary(*control));
    }
    if (name == "replay.state") {
      if (control == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_STATE, "debug control unavailable");
      }
      return OkResponse(id, name, RecordingSummary(*control));
    }
    if (name == "capture") {
      const std::string path = ReadStringOr(request, "path", "");
      if (path.empty()) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "path is required");
      }
      wy_image* image = nullptr;
      wy_status status = wy_context_capture(ctx, &image);
      if (status != WY_OK || image == nullptr) {
        return ErrorResponse(id, name, status == WY_OK ? WY_ERR_INVALID_STATE : status,
                             "capture failed");
      }
      uint32_t width = 0;
      uint32_t height = 0;
      uint32_t stride = 0;
      const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
      std::string hash;
      if (pixels != nullptr) {
        diag::Sha256 sha;
        for (uint32_t row = 0; row < height; ++row) {
          sha.Update(pixels + static_cast<size_t>(row) * stride, width * 4u);
        }
        hash = sha.FinalHex();
      }
      status = wy_image_save_bmp(image, path.c_str());
      wy_image_release(image);
      if (status != WY_OK) {
        return ErrorResponse(id, name, status, "capture write failed");
      }
      JsonWriter out;
      out.BeginObject();
      out.Key("path");
      out.String(path);
      out.Key("width");
      out.UInt(width);
      out.Key("height");
      out.UInt(height);
      out.Key("rgba_sha256");
      out.String(hash);
      out.EndObject();
      return OkResponse(id, name, out.Take());
    }
    if (name == "diff") {
      const JsonValue* before = request.Find("before");
      const JsonValue* after = request.Find("after");
      if (before == nullptr || after == nullptr) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "before and after are required");
      }
      JsonWriter before_json;
      JsonWriter after_json;
      diag::AppendJson(before_json, *before, 1u << 20);
      diag::AppendJson(after_json, *after, 1u << 20);
      const std::string before_text = before_json.Take();
      const std::string after_text = after_json.Take();
      std::vector<std::string> ignores;
      const JsonValue* ignore = request.Find("ignore");
      if (ignore != nullptr && ignore->IsArray()) {
        for (const JsonValue& item : ignore->array) {
          if (item.IsString()) {
            ignores.push_back(item.string);
          }
        }
      }
      std::vector<const char*> ignore_ptrs;
      ignore_ptrs.reserve(ignores.size());
      for (const std::string& item : ignores) {
        ignore_ptrs.push_back(item.c_str());
      }
      wy_diff_desc desc = {};
      desc.struct_size = WY_DIFF_DESC_MIN_SIZE;
      desc.before_json = before_text.c_str();
      desc.before_size = static_cast<uint32_t>(before_text.size());
      desc.after_json = after_text.c_str();
      desc.after_size = static_cast<uint32_t>(after_text.size());
      desc.ignore_paths = ignore_ptrs.empty() ? nullptr : ignore_ptrs.data();
      desc.ignore_count = static_cast<uint32_t>(ignore_ptrs.size());
      wy_buffer* buffer = nullptr;
      const wy_status status = wy_diagnostics_diff_json(&desc, &buffer);
      if (status != WY_OK) {
        return ErrorResponse(id, name, status, "diff failed");
      }
      return OkResponse(id, name, TakeBuffer(buffer));
    }
    if (name == "bundle.write") {
      const std::string path = ReadStringOr(request, "path", "");
      if (path.empty()) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT, "path is required");
      }
      uint32_t flags = 0;
      if (ReadBool(request, "include_store_values", false)) {
        flags |= WY_DIAG_BUNDLE_INCLUDE_STORE_VALUES;
      }
      if (ReadBool(request, "include_input_text", false)) {
        flags |= WY_DIAG_BUNDLE_INCLUDE_INPUT_TEXT;
      }
      if (ReadBool(request, "include_recording", false)) {
        flags |= WY_DIAG_BUNDLE_INCLUDE_RECORDING;
      }
      if (!ReadBool(request, "capture", true)) {
        flags |= WY_DIAG_BUNDLE_NO_CAPTURE;
      }
      const std::string redaction = ReadStringOr(request, "redaction", "");
      if (ReadBool(request, "strict_redaction", false) || redaction == "strict") {
        flags |= WY_DIAG_BUNDLE_STRICT_REDACTION;
      } else if (!redaction.empty() && redaction != "default") {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT,
                             "redaction must be default or strict");
      }
      wy_buffer* buffer = nullptr;
      const wy_status status = wy_diagnostics_bundle_write(ctx, app, path.c_str(), flags, &buffer);
      if (status != WY_OK) {
        return ErrorResponse(id, name, status, "bundle write failed");
      }
      return OkResponse(id, name, TakeBuffer(buffer));
    }
    if (name == "stack") {
      uint64_t frames = 32;
      ReadUInt(request, "max_frames", &frames);
      wy_buffer* buffer = nullptr;
      const wy_status status = wy_diagnostics_stack_json(static_cast<uint32_t>(frames), &buffer);
      if (status != WY_OK) {
        return ErrorResponse(id, name, status, "stack capture failed");
      }
      return OkResponse(id, name, TakeBuffer(buffer));
    }
    if (name == "error.context") {
      wy_buffer* buffer = nullptr;
      const wy_status status = wy_diagnostics_error_context_json(ctx, app, &buffer);
      if (status != WY_OK) {
        return ErrorResponse(id, name, status, "error context failed");
      }
      return OkResponse(id, name, TakeBuffer(buffer));
    }
    if (name == "image.diff") {
      const std::string before_path = ReadStringOr(request, "before_path", "");
      const std::string after_path = ReadStringOr(request, "after_path", "");
      if (before_path.empty() || after_path.empty()) {
        return ErrorResponse(id, name, WY_ERR_INVALID_ARGUMENT,
                             "before_path and after_path are required");
      }
      uint64_t tolerance = 0;
      ReadUInt(request, "tolerance", &tolerance);
      wy_buffer* buffer = nullptr;
      const wy_status status = wy_diagnostics_bmp_diff_json(
          before_path.c_str(), after_path.c_str(), static_cast<uint32_t>(tolerance), &buffer);
      if (status != WY_OK) {
        return ErrorResponse(id, name, status, "image diff failed");
      }
      return OkResponse(id, name, TakeBuffer(buffer));
    }
    return ErrorResponse(id, name, WY_ERR_NOT_FOUND, "unknown command");
  } catch (const std::bad_alloc&) {
    return ErrorResponse(id, name, WY_ERR_OUT_OF_MEMORY, "out of memory");
  } catch (...) {
    return ErrorResponse(id, name, WY_ERR_INVALID_STATE, "command failed");
  }
}

}  // namespace wenyi

extern "C" {

wy_status wy_context_debug_command_json(wy_context* ctx, const char* command_json, uint32_t size,
                                        wy_buffer** out) {
  if (out != nullptr) {
    *out = nullptr;
  }
  if (ctx == nullptr || out == nullptr || (command_json == nullptr && size != 0)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (wy_context_is_owner_thread(ctx) == 0) {
    return WY_ERR_WRONG_THREAD;
  }
  const size_t length =
      size == 0 ? wenyi::BoundedCStringLength(command_json) : static_cast<size_t>(size);
  if (length > (16u << 20)) {
    return WY_ERR_LIMIT;
  }
  const std::string_view command(command_json == nullptr ? "" : command_json, length);
  return wenyi::MakeDiagnosticBuffer(wenyi::DebugCommandJson(ctx, command), out);
}

wy_status wy_app_debug_command_json(wy_app* app, const char* command_json, uint32_t size,
                                    wy_buffer** out) {
  if (out != nullptr) {
    *out = nullptr;
  }
  if (app == nullptr || out == nullptr || (command_json == nullptr && size != 0)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (!wenyi::IsAppHandle(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (app->runtime.owner != std::this_thread::get_id()) {
    return WY_ERR_WRONG_THREAD;
  }
  if (app->runtime.context == nullptr) {
    const size_t length =
        size == 0 ? wenyi::BoundedCStringLength(command_json) : static_cast<size_t>(size);
    wenyi::diag::JsonValue request;
    std::string parse_error;
    const std::string_view text(command_json == nullptr ? "" : command_json, length);
    if (!wenyi::diag::ParseJson(text, &request, &parse_error)) {
      return wenyi::MakeDiagnosticBuffer(
          wenyi::ErrorResponse(nullptr, "", WY_ERR_INVALID_ARGUMENT, parse_error, "debug.parse"),
          out);
    }
    const wenyi::diag::JsonValue* id = request.Find("id");
    const wenyi::diag::JsonValue* command = request.Find("command");
    return wenyi::MakeDiagnosticBuffer(
        wenyi::ErrorResponse(id, command != nullptr && command->IsString() ? command->string : "",
                             WY_ERR_UNSUPPORTED, "app has no context", "debug.command"),
        out);
  }
  return wy_context_debug_command_json(app->runtime.context, command_json, size, out);
}

wy_status wy_context_replay_jsonl(wy_context* ctx, const char* jsonl, uint32_t size, uint32_t flags,
                                  wy_buffer** out) {
  if (out != nullptr) {
    *out = nullptr;
  }
  if (ctx == nullptr || out == nullptr || (jsonl == nullptr && size != 0) || flags != 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (wy_context_is_owner_thread(ctx) == 0) {
    return WY_ERR_WRONG_THREAD;
  }
  const size_t length = size == 0 ? wenyi::BoundedCStringLength(jsonl) : static_cast<size_t>(size);
  if (length > (16u << 20)) {
    return WY_ERR_LIMIT;
  }
  std::string result;
  const wy_status status =
      wenyi::ReplayJsonlText(ctx, std::string_view(jsonl == nullptr ? "" : jsonl, length), &result);
  const wy_status write_status = wenyi::MakeDiagnosticBuffer(std::move(result), out);
  return status != WY_OK ? status : write_status;
}

}  // extern "C"
