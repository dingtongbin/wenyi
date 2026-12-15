// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "catalog.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <utility>

namespace wenyi::mcp {
namespace {

JsonValue StringProp(std::string description) {
  return JsonValue::Object({{"type", "string"}, {"description", description}});
}

JsonValue EnumProp(std::string description,
                   std::initializer_list<const char*> values) {
  JsonValue list;
  list.type = JsonValue::Type::kArray;
  for (const char* value : values) {
    list.array.push_back(JsonValue(value));
  }
  return JsonValue::Object(
      {{"type", "string"}, {"description", description}, {"enum", list}});
}

constexpr int64_t kMaxJsonInteger = std::numeric_limits<int64_t>::max();
constexpr int64_t kMaxUInt32 = std::numeric_limits<uint32_t>::max();

JsonValue IntegerProp(std::string description, int64_t minimum,
                      int64_t maximum) {
  return JsonValue::Object({{"type", "integer"},
                            {"description", description},
                            {"minimum", minimum},
                            {"maximum", maximum}});
}

JsonValue BoolProp(std::string description) {
  return JsonValue::Object({{"type", "boolean"}, {"description", description}});
}

JsonValue AnyProp(std::string description) {
  return JsonValue::Object({{"description", description}});
}

JsonValue StringArrayProp(std::string description) {
  return JsonValue::Object({
      {"type", "array"},
      {"description", description},
      {"items", JsonValue::Object({{"type", "string"}})},
  });
}

JsonValue Schema(
    std::initializer_list<std::pair<std::string, JsonValue>> properties,
    std::initializer_list<const char*> required) {
  JsonValue required_array;
  required_array.type = JsonValue::Type::kArray;
  for (const char* name : required) {
    required_array.array.push_back(JsonValue(name));
  }
  return JsonValue::Object({
      {"type", "object"},
      {"properties", JsonValue::Object(properties)},
      {"required", required_array},
      {"additionalProperties", false},
  });
}

JsonValue NoArgsSchema() { return Schema({}, {}); }

JsonValue ConditionSchema() {
  return JsonValue::Object({
      {"type", "object"},
      {"description",
       "Bounded structured condition. This is not an eval language."},
      {"properties",
       JsonValue::Object({
           {"source",
            EnumProp("Condition source.",
                     {"frame", "state", "selector", "binding", "message_count",
                      "task_count", "node_count", "component_count",
                      "page_count", "queued_messages", "queued_tasks"})},
           {"id", IntegerProp("Entity ID used by state/selector/binding.", 0,
                              kMaxJsonInteger)},
           {"key", IntegerProp("Store field key; 0 means any key.", 0,
                              kMaxJsonInteger)},
           {"op",
            EnumProp("Comparison operator.",
                     {"eq", "ne", "lt", "le", "gt", "ge", "truthy",
                      "falsy"})},
           {"value", AnyProp("Number, boolean or UTF-8 string.")},
       })},
      {"required", JsonValue::Array({"source"})},
      {"additionalProperties", false},
  });
}

JsonValue SnapshotSchema() {
  return Schema(
      {
          {"kind",
           EnumProp("Snapshot data plane.", {"core", "runtime"})},
          {"category",
           StringProp("Stable category name from info/environment.")},
      },
      {"category"});
}

ToolSpec Tool(std::string name, std::string title, std::string description,
              McpMode required_mode, bool read_only, bool destructive,
              bool idempotent, std::string command, std::string schema_ref,
              JsonValue input_schema) {
  ToolSpec spec;
  spec.name = std::move(name);
  spec.title = std::move(title);
  spec.description = std::move(description);
  spec.required_mode = required_mode;
  spec.read_only = read_only;
  spec.destructive = destructive;
  spec.idempotent = idempotent;
  spec.command = std::move(command);
  spec.schema_ref = std::move(schema_ref);
  spec.input_schema = std::move(input_schema);
  return spec;
}

std::vector<ToolSpec> BuildTools() {
  const std::string debug = "wenyi.debug.v1.schema.json";
  const std::string automation = "wenyi.automation.v1.schema.json";
  const std::string diff = "wenyi.diff.v1.schema.json";
  const std::string bundle = "wenyi.bundle.v1.schema.json";
  std::vector<ToolSpec> tools;
  tools.push_back(Tool(
      "wenyi.snapshot", "Snapshot",
      "Read one versioned core or runtime snapshot category. Snapshots are "
      "bounded, deterministic and non-mutating.",
      McpMode::kObserve, true, false, true, "snapshot", debug,
      SnapshotSchema()));
  tools.push_back(Tool(
      "wenyi.info", "Diagnostics info",
      "Return diagnostics ABI/schema/protocol, limits, categories, wait "
      "conditions, environment and redaction policy.",
      McpMode::kObserve, true, false, true, "info", debug, NoArgsSchema()));
  tools.push_back(Tool(
      "wenyi.automation.query", "Find UI by semantics",
      "Find interface elements by stable automation identity, normalized role "
      "or name. Never identify targets by coordinates or localized pixels.",
      McpMode::kObserve, true, false, true, "automation.query", automation,
      Schema(
          {
              {"automation_id",
               StringProp("Stable automation identity; omitted means any.")},
              {"role",
               StringProp("Normalized role such as button or text_input.")},
              {"name", StringProp("Exact accessibility name.")},
              {"limit", IntegerProp("Maximum matches; 0 uses the schema limit.",
                                    0, 1024)},
          },
          {})));
  tools.push_back(Tool(
      "wenyi.automation.invoke", "Invoke semantic action",
      "Invoke a supported semantic action on an automation ID. This uses the "
      "normal component action/event path; it is not a coordinate click.",
      McpMode::kControl, false, true, false, "automation.invoke", automation,
      Schema(
          {
              {"automation_id",
               StringProp("Stable automation identity to resolve.")},
              {"action",
               AnyProp("Action name such as activate, set_value or focus, or "
                       "a numeric WY_ACTION_* value.")},
              {"value", AnyProp("Optional action value.")},
          },
          {"automation_id", "action"})));
  tools.push_back(Tool(
      "wenyi.debug.state", "Debug state",
      "Read cooperative pause/step state, breakpoints, watches, bounded stops "
      "and trace, and recording state.",
      McpMode::kObserve, true, false, true, "debug.state", debug,
      NoArgsSchema()));
  tools.push_back(Tool(
      "wenyi.debug.pause", "Pause",
      "Pause at the next completed unit boundary. Does not interrupt a "
      "callback.",
      McpMode::kControl, false, false, true, "debug.pause", debug,
      Schema(
          {
              {"pause",
               JsonValue::Object(
                   {{"type", "object"},
                    {"description", "Optional conditional pause descriptor."},
                    {"properties",
                     JsonValue::Object(
                         {{"domain",
                           EnumProp("Boundary domain.",
                                    {"component", "page", "route", "window",
                                     "state", "message", "task"})},
                          {"id", IntegerProp("Entity ID; 0 means any.", 0,
                                             kMaxJsonInteger)},
                          {"key", IntegerProp("Optional field key.", 0,
                                              kMaxJsonInteger)}})},
                    {"additionalProperties", false}})},
          },
          {})));
  tools.push_back(Tool("wenyi.debug.resume", "Resume",
                       "Resume a paused session at the next safe boundary.",
                       McpMode::kControl, false, false, true, "debug.resume",
                       debug, NoArgsSchema()));
  tools.push_back(Tool(
      "wenyi.debug.step", "Step",
      "Release exactly one frame, event, message, task or task completion "
      "while paused.",
      McpMode::kControl, false, false, false, "debug.step", debug,
      Schema(
          {
              {"kind",
               EnumProp("Boundary to step.",
                        {"frame", "event", "message", "task",
                         "task_completion"})},
          },
          {})));
  tools.push_back(Tool(
      "wenyi.breakpoint.add", "Add breakpoint",
      "Add a bounded breakpoint on a component, page, route, window, state, "
      "message or task ID.",
      McpMode::kControl, false, false, false, "debug.breakpoint.add", debug,
      Schema(
          {
              {"domain",
               EnumProp("Breakpoint domain.",
                        {"component", "page", "route", "window", "state",
                         "message", "task"})},
              {"target", IntegerProp("Entity ID or 0 where documented.", 0,
                                     kMaxJsonInteger)},
              {"key", IntegerProp("Optional state field key.", 0,
                                  kMaxJsonInteger)},
              {"enabled", BoolProp("Breakpoint enabled; default true.")},
              {"condition", ConditionSchema()},
          },
          {"domain", "target"})));
  tools.push_back(Tool(
      "wenyi.breakpoint.remove", "Remove breakpoint",
      "Remove one breakpoint by its stable breakpoint ID.",
      McpMode::kControl, false, false, false, "debug.breakpoint.remove",
      debug,
      Schema(
          {
              {"target", IntegerProp("Breakpoint ID.", 0, kMaxJsonInteger)},
          },
          {"target"})));
  tools.push_back(Tool(
      "wenyi.breakpoint.clear", "Clear breakpoints",
      "Remove all breakpoints from the debug session.",
      McpMode::kControl, false, false, true, "debug.breakpoint.clear", debug,
      NoArgsSchema()));
  tools.push_back(Tool(
      "wenyi.breakpoint.list", "List breakpoints",
      "List active breakpoints with stable IDs and hit counts.",
      McpMode::kObserve, true, false, true, "debug.breakpoint.list", debug,
      NoArgsSchema()));
  tools.push_back(Tool(
      "wenyi.watch.add", "Add watch",
      "Add a bounded observational condition watch.",
      McpMode::kControl, false, false, false, "debug.watch.add", debug,
      Schema(
          {
              {"label", StringProp("Stable watch label.")},
              {"condition", ConditionSchema()},
              {"enabled", BoolProp("Watch enabled; default true.")},
          },
          {"label", "condition"})));
  tools.push_back(Tool(
      "wenyi.watch.remove", "Remove watch",
      "Remove one watch by its stable watch ID.",
      McpMode::kControl, false, false, false, "debug.watch.remove", debug,
      Schema(
          {
              {"target", IntegerProp("Watch ID.", 0, kMaxJsonInteger)},
          },
          {"target"})));
  tools.push_back(Tool(
      "wenyi.watch.clear", "Clear watches", "Remove all watches.",
      McpMode::kControl, false, false, true, "debug.watch.clear", debug,
      NoArgsSchema()));
  tools.push_back(Tool(
      "wenyi.watch.list", "List watches",
      "List watches with sample/hit counters and last values.",
      McpMode::kObserve, true, false, true, "debug.watch.list", debug,
      NoArgsSchema()));
  tools.push_back(Tool(
      "wenyi.wait", "Wait for condition",
      "Wait for layout, paint, transaction, route, message, task or settled "
      "state. No fixed sleeps are used. The timeout defaults to the server "
      "max-wait bound; values above the advertised server bound are rejected.",
      McpMode::kControl, false, false, true, "wait", debug,
      Schema(
          {
              {"condition",
               EnumProp("Wait condition.",
                        {"settled", "layout", "paint", "transaction", "route",
                         "messages", "tasks"})},
              {"timeout_ms",
               IntegerProp("Maximum wait in ms; bounded by the server "
                           "max-wait policy.",
                           0, 120000)},
          },
          {"condition"})));
  tools.push_back(Tool(
      "wenyi.inject", "Inject normalized input",
      "Queue one normalized debug input record. Semantic interface actions "
      "belong to wenyi.automation.invoke, not coordinate injection.",
      McpMode::kControl, false, true, false, "input.*", debug,
      Schema(
          {
              {"kind",
               EnumProp("Input record kind.",
                        {"pointer", "key", "text", "text_editing", "wheel",
                         "file_drop", "text_candidates", "drag"})},
              {"event",
               StringProp("Pointer/key/drag event name such as down or up.")},
              {"type", IntegerProp("Numeric normalized event type.", 0,
                                   kMaxJsonInteger)},
              {"x", AnyProp("Pointer/wheel x in logical pixels.")},
              {"y", AnyProp("Pointer/wheel y in logical pixels.")},
              {"dx", AnyProp("Wheel x delta.")},
              {"dy", AnyProp("Wheel y delta.")},
              {"button", IntegerProp("Pointer button.", 0, 255)},
              {"key", IntegerProp("Normalized key code.", 0, kMaxJsonInteger)},
              {"modifiers", IntegerProp("Normalized modifier mask.", 0,
                                        kMaxUInt32)},
              {"text", StringProp("UTF-8 text. Audit logs redact this field.")},
              {"selection_start", IntegerProp("Selection start offset.", 0,
                                              kMaxJsonInteger)},
              {"selection_end", IntegerProp("Selection end offset.", 0,
                                            kMaxJsonInteger)},
              {"composition_start", IntegerProp("Composition start offset.",
                                                0, kMaxJsonInteger)},
              {"composition_end", IntegerProp("Composition end offset.", 0,
                                              kMaxJsonInteger)},
              {"paths", StringArrayProp("Drop paths relative to artifact root.")},
              {"candidates", StringArrayProp("IME candidate strings.")},
              {"selected_candidate", IntegerProp("Selected candidate index.",
                                                 0, kMaxJsonInteger)},
          },
          {"kind"})));
  tools.push_back(Tool(
      "wenyi.replay.run", "Replay input stream",
      "Replay a versioned JSONL input stream from an inline string or a file "
      "under the artifact root. Replay is refused while paused.",
      McpMode::kControl, false, true, false, "replay.run", debug,
      Schema(
          {
              {"jsonl", StringProp("Inline JSONL input stream.")},
              {"path",
               StringProp("JSONL file relative to the artifact root.")},
          },
          {})));
  tools.push_back(Tool(
      "wenyi.replay.state", "Replay/recording state",
      "Read the active recording summary.",
      McpMode::kObserve, true, false, true, "replay.state", debug,
      NoArgsSchema()));
  tools.push_back(Tool(
      "wenyi.diff", "Structured JSON diff",
      "Compare two in-memory JSON documents with optional JSON-pointer ignore "
      "paths. Deterministic key order.",
      McpMode::kObserve, true, false, true, "diff", diff,
      Schema(
          {
              {"before", AnyProp("Before JSON value.")},
              {"after", AnyProp("After JSON value.")},
              {"ignore", StringArrayProp("JSON-pointer ignore paths.")},
          },
          {"before", "after"})));
  tools.push_back(Tool(
      "wenyi.image.diff", "Compare capture BMPs",
      "Compare two before/after BMP captures under the artifact root and "
      "return bounded pixel-difference evidence.",
      McpMode::kObserve, true, false, true, "image.diff", diff,
      Schema(
          {
              {"before_path",
               StringProp("Before BMP relative to the artifact root.")},
              {"after_path",
               StringProp("After BMP relative to the artifact root.")},
              {"tolerance",
               IntegerProp("Per-channel tolerance 0..255.", 0, 255)},
          },
          {"before_path", "after_path"})));
  tools.push_back(Tool(
      "wenyi.capture", "Capture frame",
      "Capture the current retained frame to a BMP path under the artifact "
      "root. Host artifact write; admin mode only.",
      McpMode::kAdmin, false, false, false, "capture", debug,
      Schema(
          {
              {"path",
               StringProp("BMP path relative to the artifact root.")},
          },
          {"path"})));
  tools.push_back(Tool(
      "wenyi.bundle", "Write diagnostic bundle",
      "Write a bounded, redacted diagnostic bundle under the artifact root. "
      "Store values and input text stay redacted; host artifact write; admin "
      "mode only.",
      McpMode::kAdmin, false, false, false, "bundle.write", bundle,
      Schema(
          {
              {"path",
               StringProp("Bundle directory relative to the artifact root.")},
              {"capture", BoolProp("Include the retained frame; default true.")},
          },
          {"path"})));
  tools.push_back(Tool(
      "wenyi.replay.record.start", "Start input recording",
      "Start recording normalized input and frame dt to a file under the "
      "artifact root. Admin mode only.",
      McpMode::kAdmin, false, false, false, "replay.record.start", debug,
      Schema(
          {
              {"path",
               StringProp("Recording path relative to the artifact root.")},
          },
          {"path"})));
  tools.push_back(Tool(
      "wenyi.replay.record.stop", "Stop input recording",
      "Flush and close the active recording. Admin mode only.",
      McpMode::kAdmin, false, false, true, "replay.record.stop", debug,
      NoArgsSchema()));
  tools.push_back(Tool(
      "wenyi.stack", "Native stack",
      "Return module-relative native frames; symbols are explicitly "
      "unavailable instead of fabricated.",
      McpMode::kObserve, true, false, true, "stack", debug,
      Schema(
          {
              {"max_frames",
               IntegerProp("Maximum frames; default 32.", 1, 128)},
          },
          {})));
  tools.push_back(Tool(
      "wenyi.error.context", "Error context",
      "Return the last structured core/runtime error, stable IDs, environment "
      "and bounded native stack context.",
      McpMode::kObserve, true, false, true, "error.context", debug,
      NoArgsSchema()));
  std::sort(tools.begin(), tools.end(),
            [](const ToolSpec& first, const ToolSpec& second) {
              return first.name < second.name;
            });
  return tools;
}

std::vector<ResourceSpec> BuildStaticResources() {
  std::vector<ResourceSpec> resources;
  resources.push_back(
      {"wenyi://session/environment", "session.environment",
       "Session environment",
       "Diagnostics ABI/schema/protocol, environment, limits and redaction "
       "policy for this session.",
       "wenyi.debug.v1.schema.json"});
  resources.push_back(
      {"wenyi://session/capabilities", "session.capabilities",
       "Session capabilities",
       "Effective mode, allowed tools/resources, transport, limits, audit and "
       "human-takeover state.",
       "wenyi.mcp.v1.schema.json"});
  resources.push_back(
      {"wenyi://session/inspector", "session.inspector",
       "Inspector state",
       "Live pause/step state, breakpoints, watches, bounded stops/trace and "
       "recording summary.",
       "wenyi.debug.v1.schema.json"});
  resources.push_back(
      {"wenyi://session/bundles", "session.bundles",
       "Session bundles",
       "Bundles written by this MCP session, with stable bundle IDs and "
       "redacted manifests.",
       "wenyi.mcp.v1.schema.json"});
  for (const std::string& category : CoreCategories()) {
    resources.push_back({"wenyi://core/" + category, "core." + category,
                         "Core " + category + " snapshot",
                         "Versioned core." + category + " snapshot.",
                         "wenyi.core.snapshot.v1.schema.json"});
  }
  for (const std::string& category : RuntimeCategories()) {
    resources.push_back({"wenyi://runtime/" + category,
                         "runtime." + category,
                         "Runtime " + category + " snapshot",
                         "Versioned runtime." + category + " snapshot.",
                         "wenyi.runtime.snapshot.v1.schema.json"});
  }
  resources.push_back(
      {"wenyi://schemas/index", "schemas.index", "Schema index",
       "Index of versioned JSON schema artifacts exposed by this server.",
       "wenyi.mcp.v1.schema.json"});
  for (const std::string& file : SchemaFiles()) {
    resources.push_back({"wenyi://schemas/" + file, "schemas." + file,
                         "Schema " + file,
                         "Versioned JSON schema artifact " + file + ".",
                         "wenyi.mcp.v1.schema.json"});
  }
  std::sort(resources.begin(), resources.end(),
            [](const ResourceSpec& first, const ResourceSpec& second) {
              return first.uri < second.uri;
            });
  return resources;
}

}  // namespace

bool ParseMode(std::string_view text, McpMode* out) {
  if (text == "observe") {
    *out = McpMode::kObserve;
    return true;
  }
  if (text == "control") {
    *out = McpMode::kControl;
    return true;
  }
  if (text == "admin") {
    *out = McpMode::kAdmin;
    return true;
  }
  return false;
}

const char* ModeName(McpMode mode) {
  switch (mode) {
    case McpMode::kObserve:
      return "observe";
    case McpMode::kControl:
      return "control";
    case McpMode::kAdmin:
      return "admin";
  }
  return "observe";
}

bool ModeAllows(McpMode server_mode, McpMode required_mode) {
  return static_cast<uint32_t>(server_mode) >= static_cast<uint32_t>(required_mode);
}

const std::vector<ToolSpec>& Tools() {
  static const std::vector<ToolSpec> tools = BuildTools();
  return tools;
}

const ToolSpec* FindTool(std::string_view name) {
  for (const ToolSpec& tool : Tools()) {
    if (tool.name == name) {
      return &tool;
    }
  }
  return nullptr;
}

const std::vector<std::string>& CoreCategories() {
  static const std::vector<std::string> categories = {
      "scene", "style", "layout", "display", "focus", "hover",
      "scroll", "hit_test", "input", "a11y", "window", "dpi",
      "present", "performance", "memory", "threads", "errors", "automation",
  };
  return categories;
}

const std::vector<std::string>& RuntimeCategories() {
  static const std::vector<std::string> categories = {
      "stores", "selectors", "bindings", "components", "pages",
      "router", "windows", "messages", "tasks",
  };
  return categories;
}

bool IsCoreCategory(std::string_view name) {
  const auto& categories = CoreCategories();
  return std::find(categories.begin(), categories.end(), name) !=
         categories.end();
}

bool IsRuntimeCategory(std::string_view name) {
  const auto& categories = RuntimeCategories();
  return std::find(categories.begin(), categories.end(), name) !=
         categories.end();
}

const std::vector<std::string>& SchemaFiles() {
  static const std::vector<std::string> files = {
      "wenyi.core.snapshot.v1.schema.json",
      "wenyi.runtime.snapshot.v1.schema.json",
      "wenyi.automation.v1.schema.json",
      "wenyi.debug.v1.schema.json",
      "wenyi.diff.v1.schema.json",
      "wenyi.bundle.v1.schema.json",
      "wenyi.mcp.v1.schema.json",
  };
  return files;
}

bool IsSchemaFile(std::string_view name) {
  const auto& files = SchemaFiles();
  return std::find(files.begin(), files.end(), name) != files.end();
}

const std::vector<ResourceSpec>& StaticResources() {
  static const std::vector<ResourceSpec> resources = BuildStaticResources();
  return resources;
}

const std::vector<ResourceSpec>& ResourceTemplates() {
  static const std::vector<ResourceSpec> templates = {
      {"wenyi://session/bundles/{bundle_id}", "session.bundle",
       "Session bundle by ID",
       "Read one bundle manifest created by this session.",
       "wenyi.bundle.v1.schema.json"},
  };
  return templates;
}

std::string SchemaRefForSnapshot(std::string_view kind) {
  return kind == "runtime" ? "wenyi.runtime.snapshot.v1.schema.json"
                           : "wenyi.core.snapshot.v1.schema.json";
}

std::string SchemaRefForTool(const ToolSpec& tool, std::string_view kind) {
  if (tool.command == "snapshot") {
    return SchemaRefForSnapshot(kind);
  }
  return tool.schema_ref;
}

}  // namespace wenyi::mcp
