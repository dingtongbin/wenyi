// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Core diagnostic snapshot and semantic automation queries. Everything here is
// a read-only projection of the live core state; the only control entry point is
// the explicit deterministic wait. No private pointer or renderer handle is
// emitted and no debug-only scene copy exists.
#include "wenyi/wenyi_diagnostics.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/component_runtime.h"
#include "core/internal.h"
#include "core/json_writer.h"
#include "core/window_internal.h"

namespace wenyi {
namespace {

using diag::AppendColorJson;
using diag::AppendRectJson;
using diag::AppendValueJson;
using diag::JsonWriter;
using diag::kSnapshotItemLimit;
using diag::kSnapshotSchemaVersion;
using diag::kSnapshotTextLimit;

thread_local bool g_core_strict_redaction = false;

bool CoreTextRedacted(bool secured) { return secured || g_core_strict_redaction; }

class CoreRedactionScope {
 public:
  explicit CoreRedactionScope(bool strict) : previous_(g_core_strict_redaction) {
    g_core_strict_redaction = strict;
  }
  ~CoreRedactionScope() { g_core_strict_redaction = previous_; }

 private:
  bool previous_;
};

const char* CoreCategoryName(uint32_t category) {
  switch (category) {
    case WY_DIAG_CORE_SCENE:
      return "scene";
    case WY_DIAG_CORE_STYLE:
      return "style";
    case WY_DIAG_CORE_LAYOUT:
      return "layout";
    case WY_DIAG_CORE_DISPLAY:
      return "display";
    case WY_DIAG_CORE_FOCUS:
      return "focus";
    case WY_DIAG_CORE_HOVER:
      return "hover";
    case WY_DIAG_CORE_SCROLL:
      return "scroll";
    case WY_DIAG_CORE_HIT_TEST:
      return "hit_test";
    case WY_DIAG_CORE_INPUT:
      return "input";
    case WY_DIAG_CORE_A11Y:
      return "a11y";
    case WY_DIAG_CORE_WINDOW:
      return "window";
    case WY_DIAG_CORE_DPI:
      return "dpi";
    case WY_DIAG_CORE_PRESENT:
      return "present";
    case WY_DIAG_CORE_PERFORMANCE:
      return "performance";
    case WY_DIAG_CORE_MEMORY:
      return "memory";
    case WY_DIAG_CORE_THREADS:
      return "threads";
    case WY_DIAG_CORE_ERRORS:
      return "errors";
    case WY_DIAG_CORE_AUTOMATION:
      return "automation";
    case WY_DIAG_CORE_OVERLAY:
      return "overlay";
    case WY_DIAG_CORE_MOTION:
      return "motion";
    default:
      return "unknown";
  }
}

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

const char* WaitConditionName(uint32_t condition) {
  switch (condition) {
    case WY_DIAG_WAIT_SETTLED:
      return "settled";
    case WY_DIAG_WAIT_LAYOUT:
      return "layout";
    case WY_DIAG_WAIT_PAINT:
      return "paint";
    case WY_DIAG_WAIT_TRANSACTION:
      return "transaction";
    case WY_DIAG_WAIT_ROUTE:
      return "route";
    case WY_DIAG_WAIT_MESSAGES:
      return "messages";
    case WY_DIAG_WAIT_TASKS:
      return "tasks";
    case WY_DIAG_WAIT_PREDICATE:
      return "predicate";
    default:
      return "unknown";
  }
}

const char* NodeKindName(wy_node_kind kind) {
  switch (kind) {
    case WY_NODE_BOX:
      return "box";
    case WY_NODE_TEXT:
      return "text";
    case WY_NODE_CANVAS:
      return "canvas";
    case WY_NODE_IMAGE:
      return "image";
    case WY_NODE_VIEW3D:
      return "view3d";
  }
  return "unknown";
}

const char* A11yRoleName(int32_t role) {
  switch (role) {
    case WY_A11Y_ROLE_NONE:
      return "none";
    case WY_A11Y_ROLE_GENERIC:
      return "generic";
    case WY_A11Y_ROLE_BUTTON:
      return "button";
    case WY_A11Y_ROLE_CHECKBOX:
      return "checkbox";
    case WY_A11Y_ROLE_RADIO:
      return "radio";
    case WY_A11Y_ROLE_SWITCH:
      return "switch";
    case WY_A11Y_ROLE_SLIDER:
      return "slider";
    case WY_A11Y_ROLE_TEXT_INPUT:
      return "text_input";
    case WY_A11Y_ROLE_LABEL:
      return "label";
    case WY_A11Y_ROLE_IMAGE:
      return "image";
    case WY_A11Y_ROLE_LIST:
      return "list";
    case WY_A11Y_ROLE_LIST_ITEM:
      return "list_item";
    case WY_A11Y_ROLE_DIALOG:
      return "dialog";
    case WY_A11Y_ROLE_PROGRESS:
      return "progress";
    case WY_A11Y_ROLE_GROUP:
      return "group";
    case WY_A11Y_ROLE_TOOLTIP:
      return "tooltip";
    case WY_A11Y_ROLE_STATUS:
      return "status";
    case WY_A11Y_ROLE_ALERT:
      return "alert";
    case WY_A11Y_ROLE_MENU:
      return "menu";
    case WY_A11Y_ROLE_MENU_ITEM:
      return "menu_item";
    default:
      return "unknown";
  }
}

const char* ScrollKindName(uint32_t type_id) {
  switch (type_id) {
    case WY_TYPE_INPUT:
      return "input_text";
    case WY_TYPE_TEXT_AREA:
      return "text_area";
    case WY_TYPE_SCROLL_AREA:
      return "scroll_area";
    case WY_TYPE_SCROLLBAR:
      return "scrollbar";
    case WY_TYPE_LIST:
      return "list";
    default:
      return "none";
  }
}

std::string LowerSnake(std::string_view text) {
  std::string out;
  out.reserve(text.size() + 4);
  for (size_t index = 0; index < text.size(); ++index) {
    const char ch = text[index];
    if (ch >= 'A' && ch <= 'Z') {
      if (index != 0) {
        out.push_back('_');
      }
      out.push_back(static_cast<char>(ch - 'A' + 'a'));
    } else {
      out.push_back(ch);
    }
  }
  return out;
}

bool NodeIsSecured(const wy_context* ctx, const Node& node) {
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

void WriteText(JsonWriter& out, std::string_view text, bool secured) {
  if (CoreTextRedacted(secured)) {
    out.String("[redacted]");
  } else {
    out.String(text);
  }
}

const component_registry::TypeDef* NodeType(const wy_context* ctx, wy_node id) {
  return FindType(TypeFor(ctx, id));
}

bool TypeHasAction(const wy_context* ctx, wy_node node, uint32_t action) {
  const uint32_t type_id = TypeFor(ctx, node);
  uint32_t count = 0;
  if (type_id == 0 || wy_registry_count(WY_REGISTRY_ACTION, type_id, &count) != WY_OK) {
    return false;
  }
  for (uint32_t index = 0; index < count; ++index) {
    wy_metadata meta = {};
    meta.struct_size = sizeof(meta);
    if (wy_registry_at(WY_REGISTRY_ACTION, type_id, index, &meta) == WY_OK && meta.id == action) {
      return true;
    }
  }
  return false;
}

std::string NodeRole(const wy_context* ctx, const Node& node) {
  if (node.a11y_role != WY_A11Y_ROLE_NONE) {
    return A11yRoleName(node.a11y_role);
  }
  if (const component_registry::TypeDef* type = NodeType(ctx, node.id)) {
    return LowerSnake(type->name);
  }
  return NodeKindName(node.kind);
}

std::vector<wy_node> SubtreeIds(const wy_context* ctx) {
  std::vector<wy_node> ids;
  if (ctx == nullptr) {
    return ids;
  }
  const wy_node root = SceneRoot(ctx);
  ctx->nodes.ForEach([&](const Node& node) {
    if (node.id == root || IsDescendant(ctx, root, node.id)) {
      ids.push_back(node.id);
    }
  });
  std::sort(ids.begin(), ids.end());
  return ids;
}

// Stable automation identity: the application-provided debug name, or a
// node-derived fallback. Duplicate debug names are disambiguated with the node
// ID so an identity is unique within one scene snapshot. Localized a11y text is
// never the identity.
class AutomationIdTable {
 public:
  explicit AutomationIdTable(const wy_context* ctx) {
    const std::vector<wy_node> ids = SubtreeIds(ctx);
    std::unordered_map<std::string, uint32_t> counts;
    for (wy_node id : ids) {
      const Node* node = FindNode(ctx, id);
      if (node == nullptr) {
        continue;
      }
      ++counts[BaseId(*node)];
    }
    for (wy_node id : ids) {
      const Node* node = FindNode(ctx, id);
      if (node == nullptr) {
        continue;
      }
      std::string base = BaseId(*node);
      if (counts[base] > 1) {
        base += "#" + std::to_string(id);
      }
      ids_.emplace_back(id, std::move(base));
    }
  }

  const std::string* Find(wy_node id) const {
    for (const auto& entry : ids_) {
      if (entry.first == id) {
        return &entry.second;
      }
    }
    return nullptr;
  }

  std::string FindByAutomationId(std::string_view automation_id) const {
    for (const auto& entry : ids_) {
      if (entry.second == automation_id) {
        return entry.second;
      }
    }
    return {};
  }

  wy_node NodeFor(std::string_view automation_id) const {
    for (const auto& entry : ids_) {
      if (entry.second == automation_id) {
        return entry.first;
      }
    }
    return 0;
  }

  const std::vector<std::pair<wy_node, std::string>>& entries() const { return ids_; }

 private:
  static std::string BaseId(const Node& node) {
    if (!node.DebugName().empty()) {
      return node.DebugName();
    }
    return "node-" + std::to_string(node.id);
  }

  std::vector<std::pair<wy_node, std::string>> ids_;
};

void AppendLength(JsonWriter& out, const wy_length& length) {
  out.BeginArray();
  out.Int(length.kind);
  out.Double(length.value);
  out.EndArray();
}

void AppendStyle(JsonWriter& out, const wy_style& style) {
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
    AppendLength(out, *entry.value);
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
  AppendColorJson(out, style.background);
  out.Key("border_color");
  AppendColorJson(out, style.border_color);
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
  out.Key("blend_mode");
  out.Int(style.blend_mode);
  out.Key("blur_radius");
  out.Double(style.blur_radius);
  out.Key("shadow_color");
  AppendColorJson(out, style.shadow_color);
  out.Key("shadow_offset");
  out.BeginArray();
  out.Double(style.shadow_offset_x);
  out.Double(style.shadow_offset_y);
  out.EndArray();
  out.Key("shadow_blur");
  out.Double(style.shadow_blur);
  out.Key("shadow_ambient_color");
  AppendColorJson(out, style.shadow_ambient_color);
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

void AppendTextStyle(JsonWriter& out, const wy_text_style& style) {
  out.BeginObject();
  out.Key("size");
  out.Double(style.size);
  out.Key("line_height");
  out.Double(style.line_height);
  out.Key("color");
  AppendColorJson(out, style.color);
  out.Key("align");
  out.Int(style.align);
  out.Key("wrap");
  out.Int(style.wrap);
  out.Key("letter_spacing");
  out.Double(style.letter_spacing);
  out.Key("font_family");
  out.String(std::string_view(style.font_family, BoundedFontFamilyLength(style.font_family)));
  out.Key("font_weight");
  out.Int(style.font_weight);
  out.Key("font_style");
  out.Int(style.font_style);
  out.EndObject();
}

void AppendPaintState(JsonWriter& out, const PaintState& state) {
  out.BeginObject();
  out.Key("transform");
  out.BeginArray();
  for (float value : state.transform.m) {
    out.Double(value);
  }
  out.EndArray();
  out.Key("opacity");
  out.Double(state.opacity);
  out.Key("blend");
  out.Int(state.blend);
  out.Key("antialias");
  out.Bool(state.antialias);
  out.Key("blur");
  out.Double(state.blur);
  out.Key("shadow_color");
  AppendColorJson(out, state.shadow_color);
  out.Key("shadow_offset");
  out.BeginArray();
  out.Double(state.shadow_offset_x);
  out.Double(state.shadow_offset_y);
  out.EndArray();
  out.Key("shadow_blur");
  out.Double(state.shadow_blur);
  out.EndObject();
}

void AppendPathVerbs(JsonWriter& out, const std::vector<PathVerb>& verbs) {
  out.BeginArray();
  for (const PathVerb& verb : verbs) {
    out.BeginObject();
    out.Key("kind");
    out.Int(static_cast<int32_t>(verb.kind));
    out.Key("values");
    out.BeginArray();
    for (float value : verb.values) {
      out.Double(value);
    }
    out.EndArray();
    out.Key("rect");
    AppendRectJson(out, verb.rect);
    out.Key("radius");
    out.BeginArray();
    out.Double(verb.radius);
    out.Double(verb.radius_y);
    out.EndArray();
    out.EndObject();
  }
  out.EndArray();
}

const char* SnapshotPaintKindName(PaintCommandKind kind) {
  switch (kind) {
    case PaintCommandKind::kRect:
      return "rect";
    case PaintCommandKind::kView3D:
      return "view3d";
    case PaintCommandKind::kPath:
      return "path";
    case PaintCommandKind::kImage:
      return "image";
    case PaintCommandKind::kText:
      return "text";
    case PaintCommandKind::kPushClipRect:
      return "push_clip_rect";
    case PaintCommandKind::kPushClipPath:
      return "push_clip_path";
    case PaintCommandKind::kPopClip:
      return "pop_clip";
    case PaintCommandKind::kPushLayer:
      return "push_layer";
    case PaintCommandKind::kPopLayer:
      return "pop_layer";
  }
  return "unknown";
}

void AppendComponentRef(JsonWriter& out, const wy_context* ctx, const Node& node) {
  const ComponentData* data = DataFor(ctx, node.id);
  if (data == nullptr) {
    out.Null();
    return;
  }
  const component_registry::TypeDef* type = FindType(data->type_id);
  out.BeginObject();
  out.Key("type_id");
  out.UInt(data->type_id);
  out.Key("type");
  out.String(type == nullptr ? "" : type->name);
  out.Key("stable_id");
  out.UInt(data->stable_id);
  out.Key("state_flags");
  uint32_t state = 0;
  if (node.enabled) {
    state |= WY_COMPONENT_STATE_ENABLED;
  }
  if (node.visible) {
    state |= WY_COMPONENT_STATE_VISIBLE;
  }
  if (node.focused) {
    state |= WY_COMPONENT_STATE_FOCUSED;
  }
  if (data->hovered) {
    state |= WY_COMPONENT_STATE_HOVERED;
  }
  if (data->pressed) {
    state |= WY_COMPONENT_STATE_PRESSED;
  }
  if (data->checked) {
    state |= WY_COMPONENT_STATE_CHECKED;
  }
  if (data->selected) {
    state |= WY_COMPONENT_STATE_SELECTED;
  }
  if (data->open) {
    state |= WY_COMPONENT_STATE_OPEN;
  }
  if (data->active) {
    state |= WY_COMPONENT_STATE_ACTIVE;
  }
  if (data->read_only) {
    state |= WY_COMPONENT_STATE_READ_ONLY;
  }
  if (data->secure) {
    state |= WY_COMPONENT_STATE_SECURE;
  }
  out.UInt(state);
  out.EndObject();
}

wy_rect ContentBox(const Node& node) {
  const float left = node.style.border_width[3] + node.style.padding[3];
  const float top = node.style.border_width[0] + node.style.padding[0];
  const float right = node.style.border_width[1] + node.style.padding[1];
  const float bottom = node.style.border_width[2] + node.style.padding[2];
  return wy_rect{node.layout.x + left, node.layout.y + top,
                 std::max(0.0f, node.layout.w - left - right),
                 std::max(0.0f, node.layout.h - top - bottom)};
}

void AppendContextHeader(JsonWriter& out, const wy_context* ctx) {
  out.Key("context");
  out.BeginObject();
  out.Key("scene_serial");
  out.UInt(ctx->serial);
  out.Key("root");
  out.UInt(SceneRoot(ctx));
  out.Key("frame");
  out.UInt(ctx->frame_index);
  out.Key("layout_valid");
  out.Bool(ctx->layout_valid);
  out.Key("dirty");
  out.Bool(ctx->dirty);
  out.Key("frame_requested");
  out.Bool(ctx->frame_requested);
  out.EndObject();
}

void BeginCoreDocument(JsonWriter& out, const wy_context* ctx, uint32_t category, bool available,
                       const char* reason) {
  out.BeginObject();
  out.Key("schema");
  out.String("wenyi.core.snapshot");
  out.Key("schema_version");
  out.UInt(kSnapshotSchemaVersion);
  out.Key("kind");
  out.String("core");
  out.Key("category");
  out.String(CoreCategoryName(category));
  out.Key("category_id");
  out.UInt(category);
  out.Key("available");
  out.Bool(available);
  if (!available) {
    out.Key("unavailable_reason");
    out.String(reason == nullptr ? "unavailable" : reason);
  }
  out.Key("limits");
  out.BeginObject();
  out.Key("items");
  out.UInt(kSnapshotItemLimit);
  out.Key("text_bytes");
  out.UInt(kSnapshotTextLimit);
  out.EndObject();
  out.Key("redaction");
  out.BeginObject();
  out.Key("mode");
  out.String(g_core_strict_redaction ? "strict" : "default");
  out.Key("secure_text");
  out.String("[redacted]");
  out.EndObject();
  AppendContextHeader(out, ctx);
  out.Key("data");
}

void EndDocument(JsonWriter& out) {
  out.Key("truncated");
  out.Bool(out.truncated());
  out.EndObject();
}

std::string SnapshotScene(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_SCENE, true, nullptr);
  const std::vector<wy_node> ids = SubtreeIds(ctx);
  out.BeginObject();
  out.Key("root");
  out.UInt(SceneRoot(ctx));
  out.Key("focused");
  out.UInt(ctx->focused);
  out.Key("hover");
  out.UInt(ctx->hover_node);
  out.Key("node_count");
  out.UInt(ids.size());
  out.Key("nodes");
  out.BeginArray();
  for (size_t index = 0; index < ids.size() && index < kSnapshotItemLimit; ++index) {
    const Node* node = FindNode(ctx, ids[index]);
    if (node == nullptr) {
      continue;
    }
    const bool secured = NodeIsSecured(ctx, *node);
    out.BeginObject();
    out.Key("id");
    out.UInt(node->id);
    out.Key("parent");
    out.UInt(node->parent);
    out.Key("kind");
    out.String(NodeKindName(node->kind));
    out.Key("debug_name");
    out.String(node->DebugName());
    out.Key("text");
    WriteText(out, node->text, secured);
    out.Key("redacted");
    out.Bool(CoreTextRedacted(secured));
    out.Key("visible");
    out.Bool(node->visible);
    out.Key("enabled");
    out.Bool(node->enabled);
    out.Key("focused");
    out.Bool(node->focused);
    out.Key("dirty");
    out.Bool(node->dirty);
    out.Key("lazy");
    out.Int(static_cast<int32_t>(node->lazy_policy));
    out.Key("layout");
    AppendRectJson(out, node->layout);
    out.Key("component");
    AppendComponentRef(out, ctx, *node);
    out.Key("children");
    out.BeginArray();
    for (wy_node child : node->children) {
      out.UInt(child);
    }
    out.EndArray();
    out.EndObject();
  }
  if (ids.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotStyle(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_STYLE, true, nullptr);
  const std::vector<wy_node> ids = SubtreeIds(ctx);
  out.BeginObject();
  out.Key("node_count");
  out.UInt(ids.size());
  out.Key("nodes");
  out.BeginArray();
  for (size_t index = 0; index < ids.size() && index < kSnapshotItemLimit; ++index) {
    const Node* node = FindNode(ctx, ids[index]);
    if (node == nullptr) {
      continue;
    }
    out.BeginObject();
    out.Key("id");
    out.UInt(node->id);
    out.Key("style");
    AppendStyle(out, node->style);
    out.Key("text_style");
    const wy_text_style node_text_style = ToPublicTextStyle(*node);
    AppendTextStyle(out, node_text_style);
    out.EndObject();
  }
  if (ids.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotLayout(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_LAYOUT, true, nullptr);
  const std::vector<wy_node> ids = SubtreeIds(ctx);
  out.BeginObject();
  out.Key("viewport");
  out.BeginObject();
  out.Key("layout_width");
  out.Int(ctx->layout_width);
  out.Key("layout_height");
  out.Int(ctx->layout_height);
  out.Key("physical_width");
  out.Int(ctx->pixel_width);
  out.Key("physical_height");
  out.Int(ctx->pixel_height);
  out.Key("device_scale");
  out.Double(ctx->device_scale);
  out.Key("page_zoom");
  out.Double(ctx->page_zoom);
  out.Key("pinch_zoom");
  out.Double(ctx->pinch_zoom);
  out.Key("render_scale");
  out.Double(ctx->render_scale);
  out.Key("content_offset");
  out.BeginArray();
  out.Double(ctx->content_offset_x);
  out.Double(ctx->content_offset_y);
  out.EndArray();
  out.Key("layout_passes");
  out.UInt(ctx->layout_passes);
  out.Key("layout_skips");
  out.UInt(ctx->layout_skips);
  out.Key("scale_epoch");
  out.UInt(ctx->scale_epoch);
  out.Key("tile_cache_resets");
  out.UInt(ctx->tile_cache_resets);
  out.EndObject();
  out.Key("node_count");
  out.UInt(ids.size());
  out.Key("nodes");
  out.BeginArray();
  for (size_t index = 0; index < ids.size() && index < kSnapshotItemLimit; ++index) {
    const Node* node = FindNode(ctx, ids[index]);
    if (node == nullptr) {
      continue;
    }
    out.BeginObject();
    out.Key("id");
    out.UInt(node->id);
    out.Key("layout");
    AppendRectJson(out, node->layout);
    out.Key("content");
    AppendRectJson(out, ContentBox(*node));
    out.Key("box");
    out.BeginObject();
    out.Key("margin");
    out.BeginArray();
    for (float value : node->style.margin) {
      out.Double(value);
    }
    out.EndArray();
    out.Key("padding");
    out.BeginArray();
    for (float value : node->style.padding) {
      out.Double(value);
    }
    out.EndArray();
    out.Key("border");
    out.BeginArray();
    for (float value : node->style.border_width) {
      out.Double(value);
    }
    out.EndArray();
    out.EndObject();
    out.Key("constraints");
    out.BeginObject();
    out.Key("min_width");
    AppendLength(out, node->style.min_width);
    out.Key("min_height");
    AppendLength(out, node->style.min_height);
    out.Key("max_width");
    AppendLength(out, node->style.max_width);
    out.Key("max_height");
    AppendLength(out, node->style.max_height);
    out.Key("flex_grow");
    out.Double(node->style.flex_grow);
    out.Key("flex_shrink");
    out.Double(node->style.flex_shrink);
    out.Key("flex_basis");
    AppendLength(out, node->style.flex_basis);
    out.EndObject();
    out.Key("estimated");
    out.BeginArray();
    out.Double(node->estimated_width);
    out.Double(node->estimated_height);
    out.EndArray();
    const ComponentData* data = DataFor(ctx, node->id);
    out.Key("scroll");
    if (data == nullptr) {
      out.Null();
    } else {
      out.BeginObject();
      out.Key("kind");
      out.String(ScrollKindName(data->type_id));
      out.Key("offset");
      out.Double(data->offset);
      out.Key("max_offset");
      out.Double(data->max_offset);
      out.Key("max_offset_set");
      out.Bool(data->max_offset_set);
      out.Key("viewport_extent");
      out.Double(data->viewport_extent);
      out.Key("content_extent");
      out.Double(data->content_extent);
      out.Key("text_scroll_x");
      out.Double(data->text_scroll_x);
      out.Key("text_scroll_y");
      out.Double(data->text_scroll_y);
      out.Key("selected_index");
      out.Int(data->selected_index);
      out.Key("item_count");
      out.Int(data->item_count);
      out.Key("first_materialized");
      out.Int(data->first_materialized);
      out.Key("last_materialized");
      out.Int(data->last_materialized);
      out.EndObject();
    }
    out.EndObject();
  }
  if (ids.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

bool SecretBoundText(const wy_context* ctx, std::string_view text) {
  bool matched = false;
  ctx->nodes.ForEach([&](const Node& node) {
    if (!matched && NodePropertySecretBound(ctx, node.id) && node.text == text) {
      matched = true;
    }
  });
  return matched;
}

void AppendDisplayCommand(JsonWriter& out, const wy_context* ctx, const PaintCommand& command) {
  out.BeginObject();
  out.Key("kind");
  out.String(SnapshotPaintKindName(command.kind));
  switch (command.kind) {
    case PaintCommandKind::kRect:
      out.Key("rect");
      AppendRectJson(out, command.rect.rect);
      out.Key("color");
      AppendColorJson(out, command.rect.color);
      out.Key("radius");
      out.BeginArray();
      for (float value : command.rect.radius) {
        out.Double(value);
      }
      out.EndArray();
      out.Key("state");
      AppendPaintState(out, command.rect.state);
      break;
    case PaintCommandKind::kPath:
      out.Key("stroke");
      out.Bool(command.path.stroke);
      out.Key("fill_rule");
      out.Int(command.path.fill_rule);
      out.Key("color");
      AppendColorJson(out, command.path.color);
      out.Key("width");
      out.Double(command.path.stroke_width);
      out.Key("verb_count");
      out.UInt(command.path.verbs.size());
      out.Key("verbs");
      AppendPathVerbs(out, command.path.verbs);
      out.Key("state");
      AppendPaintState(out, command.path.state);
      break;
    case PaintCommandKind::kImage:
      out.Key("texture");
      out.UInt(command.image.texture);
      out.Key("dst");
      AppendRectJson(out, command.image.dst);
      out.Key("src");
      AppendRectJson(out, command.image.src);
      out.Key("tint");
      AppendColorJson(out, command.image.tint);
      out.Key("filter");
      out.Int(command.image.filter);
      out.Key("state");
      AppendPaintState(out, command.image.state);
      break;
    case PaintCommandKind::kText:
      out.Key("text");
      if (g_core_strict_redaction || SecretBoundText(ctx, command.text.text)) {
        out.String("[redacted]");
      } else {
        out.String(command.text.text);
      }
      out.Key("position");
      out.BeginArray();
      out.Double(command.text.position.x);
      out.Double(command.text.position.y);
      out.EndArray();
      out.Key("state");
      AppendPaintState(out, command.text.state);
      break;
    case PaintCommandKind::kView3D:
      out.Key("rect");
      AppendRectJson(out, command.view3d.rect);
      out.Key("instances");
      out.UInt(command.view3d.instances.size());
      out.Key("state");
      AppendPaintState(out, command.view3d.state);
      break;
    case PaintCommandKind::kPushClipRect:
      out.Key("rect");
      AppendRectJson(out, command.clip.rect_value);
      break;
    case PaintCommandKind::kPushClipPath:
      out.Key("fill_rule");
      out.Int(command.clip.fill_rule);
      out.Key("verb_count");
      out.UInt(command.clip.verbs.size());
      out.Key("verbs");
      AppendPathVerbs(out, command.clip.verbs);
      break;
    case PaintCommandKind::kPushLayer:
      out.Key("opacity");
      out.Double(command.layer.opacity);
      out.Key("blend");
      out.Int(command.layer.blend);
      out.Key("blur");
      out.Double(command.layer.blur);
      out.Key("shadow_color");
      AppendColorJson(out, command.layer.shadow_color);
      out.Key("shadow_offset");
      out.BeginArray();
      out.Double(command.layer.shadow_offset_x);
      out.Double(command.layer.shadow_offset_y);
      out.EndArray();
      out.Key("shadow_blur");
      out.Double(command.layer.shadow_blur);
      break;
    case PaintCommandKind::kPopClip:
    case PaintCommandKind::kPopLayer:
      break;
  }
  out.EndObject();
}

std::string SnapshotDisplay(const wy_context* ctx, uint32_t category) {
  JsonWriter out;
  const FrameSnapshot* frame = ctx->frame.get();
  if (frame == nullptr) {
    BeginCoreDocument(out, ctx, category, false, "no-committed-frame");
    out.Null();
    EndDocument(out);
    return out.Take();
  }
  BeginCoreDocument(out, ctx, category, true, nullptr);
  out.BeginObject();
  out.Key("frame");
  out.UInt(frame->frame_id);
  out.Key("width");
  out.UInt(frame->width);
  out.Key("height");
  out.UInt(frame->height);
  out.Key("stale");
  out.Bool(ctx->dirty || ctx->frame_requested);
  out.Key("damage_rects");
  out.BeginArray();
  for (size_t index = 0; index < ctx->damage_rects.size() && index < kSnapshotItemLimit; ++index) {
    AppendRectJson(out, ctx->damage_rects[index]);
  }
  if (ctx->damage_rects.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.Key("command_count");
  out.UInt(frame->commands.size());
  out.Key("commands");
  out.BeginArray();
  for (size_t index = 0; index < frame->commands.size() && index < kSnapshotItemLimit; ++index) {
    AppendDisplayCommand(out, ctx, frame->commands[index]);
  }
  if (frame->commands.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

void AppendNodePath(JsonWriter& out, const wy_context* ctx, wy_node node) {
  std::vector<wy_node> path;
  wy_node cursor = node;
  size_t guard = 0;
  while (cursor != 0 && guard++ < kSnapshotItemLimit) {
    path.push_back(cursor);
    const Node* current = FindNode(ctx, cursor);
    if (current == nullptr) {
      break;
    }
    cursor = current->parent;
  }
  std::reverse(path.begin(), path.end());
  out.BeginArray();
  for (wy_node id : path) {
    out.UInt(id);
  }
  out.EndArray();
}

void AppendAutomationNode(JsonWriter& out, const wy_context* ctx, const Node& node,
                          const std::string& automation_id, bool include_actions);

void AppendActionList(JsonWriter& out, const wy_context* ctx, const Node& node) {
  out.BeginArray();
  const uint32_t type_id = TypeFor(ctx, node.id);
  uint32_t count = 0;
  bool has_focus = false;
  if (type_id != 0 && wy_registry_count(WY_REGISTRY_ACTION, type_id, &count) == WY_OK) {
    for (uint32_t index = 0; index < count; ++index) {
      wy_metadata meta = {};
      meta.struct_size = sizeof(meta);
      if (wy_registry_at(WY_REGISTRY_ACTION, type_id, index, &meta) != WY_OK) {
        continue;
      }
      if (meta.id == WY_ACTION_FOCUS) {
        has_focus = true;
      }
      out.BeginObject();
      out.Key("id");
      out.UInt(meta.id);
      out.Key("name");
      out.String(std::string_view(meta.name.data == nullptr ? "" : meta.name.data,
                                  meta.name.data == nullptr ? 0 : meta.name.len));
      const component_registry::ActionDef* definition = FindAction(meta.id);
      out.Key("min_args");
      out.UInt(definition == nullptr ? 0u : definition->min_args);
      out.Key("max_args");
      out.UInt(definition == nullptr ? 0u : definition->max_args);
      out.EndObject();
    }
  }
  if (!has_focus && (node.a11y_flags & WY_A11Y_FOCUSABLE) != 0) {
    out.BeginObject();
    out.Key("id");
    out.UInt(WY_ACTION_FOCUS);
    out.Key("name");
    out.String("focus");
    out.Key("min_args");
    out.UInt(0);
    out.Key("max_args");
    out.UInt(0);
    out.EndObject();
  }
  out.EndArray();
}

void AppendAutomationNode(JsonWriter& out, const wy_context* ctx, const Node& node,
                          const std::string& automation_id, bool include_actions) {
  const ComponentData* data = DataFor(ctx, node.id);
  const bool secured = NodeIsSecured(ctx, node);
  out.BeginObject();
  out.Key("automation_id");
  out.String(automation_id);
  out.Key("node");
  out.UInt(node.id);
  out.Key("role");
  out.String(NodeRole(ctx, node));
  out.Key("name");
  if (CoreTextRedacted(secured)) {
    out.String("[redacted]");
  } else if (!node.A11yName().empty()) {
    out.String(node.A11yName());
  } else if (!node.DebugName().empty()) {
    out.String(node.DebugName());
  } else if (!node.text.empty()) {
    out.String(node.text);
  } else {
    out.String(NodeRole(ctx, node));
  }
  out.Key("description");
  if (CoreTextRedacted(secured)) {
    out.String("[redacted]");
  } else {
    out.String(node.A11yDescription());
  }
  out.Key("bounds");
  AppendRectJson(out, node.layout);
  out.Key("enabled");
  out.Bool(node.enabled);
  out.Key("visible");
  out.Bool(node.visible);
  out.Key("focused");
  out.Bool(node.focused);
  out.Key("redacted");
  out.Bool(CoreTextRedacted(secured));

  out.Key("value");
  out.BeginObject();
  const uint32_t type_id = data == nullptr ? 0 : data->type_id;
  if (type_id == WY_TYPE_INPUT || type_id == WY_TYPE_TEXT_AREA) {
    out.Key("kind");
    out.String("string");
    out.Key("text");
    WriteText(out, data->text, secured);
  } else if (type_id == WY_TYPE_TEXT || node.kind == WY_NODE_TEXT) {
    out.Key("kind");
    out.String("string");
    out.Key("text");
    WriteText(out, type_id == WY_TYPE_TEXT ? data->text : node.text, secured);
  } else if (type_id == WY_TYPE_RANGE) {
    out.Key("kind");
    out.String("number");
    out.Key("number");
    out.Double(data->value);
    out.Key("min");
    out.Double(data->min_value);
    out.Key("max");
    out.Double(data->max_value);
  } else if (type_id == WY_TYPE_PROGRESS_BAR) {
    out.Key("kind");
    out.String("number");
    out.Key("number");
    out.Double(data->progress);
  } else if (type_id == WY_TYPE_CHECKBOX || type_id == WY_TYPE_RADIO || type_id == WY_TYPE_TOGGLE) {
    out.Key("kind");
    out.String("boolean");
    out.Key("boolean");
    out.Bool(data->checked);
  } else if (node.a11y_value_now != 0.0f || node.a11y_value_max != 0.0f) {
    out.Key("kind");
    out.String("number");
    out.Key("number");
    out.Double(node.a11y_value_now);
  } else {
    out.Key("kind");
    out.String("none");
  }
  out.EndObject();

  out.Key("state");
  out.BeginObject();
  const bool hovered = data != nullptr && data->hovered;
  const bool pressed = data != nullptr && data->pressed;
  const bool checked = data != nullptr && data->checked;
  const bool selected = data != nullptr && data->selected;
  const bool open = data != nullptr && data->open;
  const bool expanded = data != nullptr && data->expanded;
  const bool read_only = data != nullptr && data->read_only;
  const bool editable = data != nullptr && data->editable;
  const bool active = data != nullptr && data->active;
  out.Key("hovered");
  out.Bool(hovered);
  out.Key("pressed");
  out.Bool(pressed);
  out.Key("checked");
  out.Bool(checked);
  out.Key("selected");
  out.Bool(selected);
  out.Key("open");
  out.Bool(open);
  out.Key("expanded");
  out.Bool(expanded);
  out.Key("read_only");
  out.Bool(read_only);
  out.Key("editable");
  out.Bool(editable);
  out.Key("active");
  out.Bool(active);
  out.Key("secure");
  out.Bool(secured);
  out.Key("focusable");
  out.Bool((node.a11y_flags & WY_A11Y_FOCUSABLE) != 0 ||
           TypeHasAction(ctx, node.id, WY_ACTION_FOCUS));
  out.EndObject();

  out.Key("component");
  out.BeginObject();
  if (data == nullptr) {
    out.Key("present");
    out.Bool(false);
  } else {
    const component_registry::TypeDef* type = FindType(data->type_id);
    out.Key("present");
    out.Bool(true);
    out.Key("type_id");
    out.UInt(data->type_id);
    out.Key("type");
    out.String(type == nullptr ? "" : type->name);
    out.Key("stable_id");
    out.UInt(data->stable_id);
  }
  out.EndObject();

  out.Key("actions");
  if (include_actions) {
    AppendActionList(out, ctx, node);
  } else {
    out.BeginArray();
    out.EndArray();
  }
  out.EndObject();
}

std::string SnapshotFocus(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_FOCUS, true, nullptr);
  const AutomationIdTable ids(ctx);
  const std::vector<wy_node> nodes = SubtreeIds(ctx);
  out.BeginObject();
  out.Key("focused");
  out.UInt(ctx->focused);
  out.Key("path");
  AppendNodePath(out, ctx, ctx->focused);
  out.Key("focusables");
  out.BeginArray();
  size_t emitted = 0;
  for (wy_node id : nodes) {
    const Node* node = FindNode(ctx, id);
    if (node == nullptr || (node->a11y_flags & WY_A11Y_FOCUSABLE) == 0) {
      continue;
    }
    if (emitted++ >= kSnapshotItemLimit) {
      out.MarkTruncated();
      break;
    }
    const std::string* automation_id = ids.Find(id);
    out.BeginObject();
    out.Key("node");
    out.UInt(id);
    out.Key("automation_id");
    out.String(automation_id == nullptr ? "" : *automation_id);
    out.Key("role");
    out.String(NodeRole(ctx, *node));
    out.Key("name");
    if (g_core_strict_redaction) {
      out.String("[redacted]");
    } else {
      out.String(node->A11yName().empty() ? node->DebugName() : node->A11yName());
    }
    out.Key("enabled");
    out.Bool(node->enabled);
    out.Key("visible");
    out.Bool(node->visible);
    out.EndObject();
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotHover(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_HOVER, true, nullptr);
  const std::vector<wy_node> nodes = SubtreeIds(ctx);
  out.BeginObject();
  out.Key("hover");
  out.UInt(ctx->hover_node);
  out.Key("path");
  AppendNodePath(out, ctx, ctx->hover_node);
  out.Key("pointer");
  out.BeginObject();
  out.Key("x");
  out.Double(ctx->pointer_x);
  out.Key("y");
  out.Double(ctx->pointer_y);
  out.Key("pointer_id");
  out.Int(ctx->pointer_id);
  out.Key("pointer_type");
  out.Int(ctx->pointer_type);
  out.Key("capture");
  out.Bool(ctx->pointer_capture);
  out.Key("cursor");
  out.Int(ctx->cursor_shape);
  out.EndObject();
  out.Key("hovered_components");
  out.BeginArray();
  size_t emitted = 0;
  for (wy_node id : nodes) {
    const ComponentData* data = DataFor(ctx, id);
    if (data == nullptr || !data->hovered) {
      continue;
    }
    if (emitted++ >= kSnapshotItemLimit) {
      out.MarkTruncated();
      break;
    }
    out.UInt(id);
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotScroll(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_SCROLL, true, nullptr);
  const std::vector<wy_node> nodes = SubtreeIds(ctx);
  out.BeginObject();
  out.Key("scrollables");
  out.BeginArray();
  size_t emitted = 0;
  for (wy_node id : nodes) {
    const ComponentData* data = DataFor(ctx, id);
    if (data == nullptr || data->type_id == 0) {
      continue;
    }
    const char* kind = ScrollKindName(data->type_id);
    if (std::string_view(kind) == "none") {
      continue;
    }
    if (emitted++ >= kSnapshotItemLimit) {
      out.MarkTruncated();
      break;
    }
    out.BeginObject();
    out.Key("node");
    out.UInt(id);
    out.Key("kind");
    out.String(kind);
    out.Key("offset");
    out.Double(data->offset);
    out.Key("max_offset");
    out.Double(data->max_offset);
    out.Key("max_offset_set");
    out.Bool(data->max_offset_set);
    out.Key("viewport_extent");
    out.Double(data->viewport_extent);
    out.Key("content_extent");
    out.Double(data->content_extent);
    out.Key("text_scroll_x");
    out.Double(data->text_scroll_x);
    out.Key("text_scroll_y");
    out.Double(data->text_scroll_y);
    out.Key("selected_index");
    out.Int(data->selected_index);
    out.Key("item_count");
    out.Int(data->item_count);
    out.EndObject();
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotHitTest(const wy_context* ctx, float x, float y) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_HIT_TEST, true, nullptr);
  const wy_node hit = wy_context_hit_test(const_cast<wy_context*>(ctx), x, y);
  out.BeginObject();
  out.Key("x");
  out.Double(x);
  out.Key("y");
  out.Double(y);
  out.Key("hit");
  out.UInt(hit);
  out.Key("path");
  AppendNodePath(out, ctx, hit);
  const Node* node = FindNode(ctx, hit);
  out.Key("node");
  if (node == nullptr) {
    out.Null();
  } else {
    const bool secured = NodeIsSecured(ctx, *node);
    out.BeginObject();
    out.Key("id");
    out.UInt(node->id);
    out.Key("kind");
    out.String(NodeKindName(node->kind));
    out.Key("role");
    out.String(NodeRole(ctx, *node));
    out.Key("debug_name");
    out.String(node->DebugName());
    out.Key("text");
    WriteText(out, node->text, secured);
    out.Key("layout");
    AppendRectJson(out, node->layout);
    out.EndObject();
  }
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotInput(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_INPUT, true, nullptr);
  out.BeginObject();
  out.Key("pointer");
  out.BeginObject();
  out.Key("x");
  out.Double(ctx->pointer_x);
  out.Key("y");
  out.Double(ctx->pointer_y);
  out.Key("pointer_id");
  out.Int(ctx->pointer_id);
  out.Key("pointer_type");
  out.Int(ctx->pointer_type);
  out.Key("capture");
  out.Bool(ctx->pointer_capture);
  out.Key("cursor");
  out.Int(ctx->cursor_shape);
  out.EndObject();
  out.Key("text_input");
  const Node* focused = FindNode(ctx, ctx->focused);
  const ComponentData* data = DataFor(ctx, ctx->focused);
  out.BeginObject();
  out.Key("running");
  out.Bool(ctx->text_input_running);
  out.Key("node");
  out.UInt(ctx->focused);
  out.Key("secure");
  out.Bool(focused != nullptr && NodeIsSecured(ctx, *focused));
  if (focused != nullptr) {
    out.Key("input_scope");
    out.Int(focused->a11y_input_scope);
  }
  if (data == nullptr) {
    out.Key("composition");
    out.Null();
    out.Key("candidates");
    out.Null();
  } else {
    const bool secured = focused != nullptr && NodeIsSecured(ctx, *focused);
    out.Key("caret");
    out.Int(data->caret);
    out.Key("selection");
    out.BeginArray();
    out.Int(data->selection_start);
    out.Int(data->selection_end);
    out.EndArray();
    out.Key("composition");
    WriteText(out, data->composition_text, secured);
    out.Key("candidates");
    out.BeginArray();
    if (!CoreTextRedacted(secured)) {
      for (const std::string& candidate : data->candidates) {
        out.String(candidate);
      }
    }
    out.EndArray();
    out.Key("selected_candidate");
    out.Int(CoreTextRedacted(secured) ? -1 : data->selected_candidate);
    out.Key("candidate_count");
    out.UInt(CoreTextRedacted(secured) ? 0 : data->candidates.size());
    out.Key("redacted");
    out.Bool(CoreTextRedacted(secured));
  }
  out.Key("ime_area");
  if (ctx->ime_area_valid) {
    AppendRectJson(out, ctx->ime_area);
  } else {
    out.Null();
  }
  out.EndObject();
  out.Key("unavailable");
  out.BeginArray();
  out.BeginObject();
  out.Key("field");
  out.String("modifiers");
  out.Key("reason");
  out.String("not-retained");
  out.EndObject();
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotA11y(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_A11Y, true, nullptr);
  const AutomationIdTable ids(ctx);
  const std::vector<wy_node> nodes = SubtreeIds(ctx);
  out.BeginObject();
  out.Key("root");
  out.UInt(SceneRoot(ctx));
  out.Key("node_count");
  out.UInt(nodes.size());
  out.Key("nodes");
  out.BeginArray();
  for (size_t index = 0; index < nodes.size() && index < kSnapshotItemLimit; ++index) {
    const Node* node = FindNode(ctx, nodes[index]);
    if (node == nullptr) {
      continue;
    }
    const std::string* automation_id = ids.Find(node->id);
    const bool secured = NodeIsSecured(ctx, *node);
    out.BeginObject();
    out.Key("node");
    out.UInt(node->id);
    out.Key("automation_id");
    out.String(automation_id == nullptr ? "" : *automation_id);
    out.Key("role");
    out.Int(node->a11y_role);
    out.Key("role_name");
    out.String(A11yRoleName(node->a11y_role));
    out.Key("flags");
    out.UInt(node->a11y_flags);
    const NodeA11yRelations& relations = node->A11yRelations();
    out.Key("labelled_by");
    out.UInt(relations.labelled_by);
    out.Key("described_by");
    out.UInt(relations.described_by);
    out.Key("controls");
    out.UInt(relations.controls);
    out.Key("owns");
    out.UInt(relations.owns);
    out.Key("active_descendant");
    out.UInt(relations.active_descendant);
    out.Key("input_scope");
    out.Int(node->a11y_input_scope);
    out.Key("name");
    if (CoreTextRedacted(secured)) {
      out.String("[redacted]");
    } else {
      out.String(node->A11yName());
    }
    out.Key("description");
    if (CoreTextRedacted(secured)) {
      out.String("[redacted]");
    } else {
      out.String(node->A11yDescription());
    }
    out.Key("value");
    out.BeginArray();
    out.Double(node->a11y_value_now);
    out.Double(node->a11y_value_min);
    out.Double(node->a11y_value_max);
    out.EndArray();
    out.Key("text");
    WriteText(out, node->text, secured);
    out.Key("redacted");
    out.Bool(CoreTextRedacted(secured));
    out.Key("layout");
    AppendRectJson(out, node->layout);
    out.Key("focused");
    out.Bool(node->focused);
    out.Key("enabled");
    out.Bool(node->enabled);
    out.Key("visible");
    out.Bool(node->visible);
    out.Key("children");
    out.BeginArray();
    for (wy_node child : node->children) {
      out.UInt(child);
    }
    out.EndArray();
    out.EndObject();
  }
  if (nodes.size() > kSnapshotItemLimit) {
    out.MarkTruncated();
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotWindow(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_WINDOW, true, nullptr);
  const wy_window* window = ctx->window;
  out.BeginObject();
  out.Key("window");
  if (window == nullptr) {
    out.Null();
  } else {
    out.BeginObject();
    out.Key("attached");
    out.Bool(true);
    out.Key("title");
    if (g_core_strict_redaction) {
      out.String("[redacted]");
    } else {
      out.String(window->title);
    }
    out.Key("logical_size");
    out.BeginArray();
    out.Int(window->logical_width);
    out.Int(window->logical_height);
    out.EndArray();
    out.Key("pixel_size");
    out.BeginArray();
    out.Int(window->pixel_width);
    out.Int(window->pixel_height);
    out.EndArray();
    out.Key("device_scale");
    out.Double(window->device_scale);
    out.Key("content_scale");
    out.Double(window->content_scale);
    out.Key("display_index");
    out.UInt(window->display_index);
    out.Key("pixel_coordinates");
    out.Bool(window->pixel_coordinates);
    out.Key("high_dpi");
    out.Bool(window->high_dpi);
    out.Key("minimized");
    out.Bool(window->minimized);
    out.Key("fullscreen");
    out.Bool(window->fullscreen);
    out.Key("maximized");
    out.Bool(window->maximized);
    out.Key("focused");
    out.Bool(window->focused);
    out.Key("visible");
    out.Bool(window->visible);
    out.Key("custom_chrome");
    out.Bool(window->custom_chrome);
    out.Key("parent_attached");
    out.Bool(window->parent != nullptr);
    out.Key("modal");
    out.Bool(window->modal);
    out.Key("surface_attached");
    out.Bool(window->surface != nullptr);
    out.Key("pending_events");
    out.UInt(window->pending_events.size());
    out.EndObject();
  }
  out.Key("scene");
  out.BeginObject();
  out.Key("serial");
  out.UInt(ctx->serial);
  out.Key("root");
  out.UInt(SceneRoot(ctx));
  out.Key("config");
  out.BeginObject();
  out.Key("width");
  out.Int(ctx->config.width);
  out.Key("height");
  out.Int(ctx->config.height);
  out.Key("renderer");
  out.Int(ctx->config.renderer);
  out.Key("present_mode");
  out.Int(ctx->config.present_mode);
  out.Key("headless");
  out.Bool(ctx->config.headless != 0);
  out.Key("content_scale");
  out.Double(ctx->config.content_scale);
  out.Key("max_fps");
  out.UInt(ctx->config.max_fps);
  out.Key("max_frames_in_flight");
  out.UInt(ctx->config.max_frames_in_flight);
  out.EndObject();
  out.EndObject();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotDpi(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_DPI, true, nullptr);
  const wy_window* window = ctx->window;
  out.BeginObject();
  out.Key("scene");
  out.BeginObject();
  out.Key("device_scale");
  out.Double(ctx->device_scale);
  out.Key("page_zoom");
  out.Double(ctx->page_zoom);
  out.Key("pinch_zoom");
  out.Double(ctx->pinch_zoom);
  out.Key("render_scale");
  out.Double(ctx->render_scale);
  out.Key("layout_size");
  out.BeginArray();
  out.Int(ctx->layout_width);
  out.Int(ctx->layout_height);
  out.EndArray();
  out.Key("pixel_size");
  out.BeginArray();
  out.Int(ctx->pixel_width);
  out.Int(ctx->pixel_height);
  out.EndArray();
  out.Key("window_logical_size");
  out.BeginArray();
  out.Int(ctx->window_logical_width);
  out.Int(ctx->window_logical_height);
  out.EndArray();
  out.Key("window_pixel_coordinates");
  out.Bool(ctx->window_pixel_coordinates);
  out.EndObject();
  out.Key("window");
  if (window == nullptr) {
    out.Null();
  } else {
    out.BeginObject();
    out.Key("device_scale");
    out.Double(window->device_scale);
    out.Key("content_scale");
    out.Double(window->content_scale);
    out.Key("display_index");
    out.UInt(window->display_index);
    out.Key("high_dpi");
    out.Bool(window->high_dpi);
    out.Key("pixel_coordinates");
    out.Bool(window->pixel_coordinates);
    out.EndObject();
  }
  out.Key("unavailable");
  out.BeginArray();
  out.BeginObject();
  out.Key("field");
  out.String("monitor_refresh_rate");
  out.Key("reason");
  out.String("not-retained");
  out.EndObject();
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotPresent(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_PRESENT, true, nullptr);
  const wy_present_stats& stats = ctx->present_stats;
  out.BeginObject();
  out.Key("gpu");
  out.Bool(ctx->gpu);
  out.Key("gpu_requested");
  out.Bool(ctx->gpu_requested);
  out.Key("null_renderer");
  out.Bool(ctx->null_renderer);
  out.Key("software_fallback");
  out.Bool(ctx->software_fallback_active);
  out.Key("renderer");
  out.Int(static_cast<int32_t>(ctx->config.renderer));
  out.Key("backend_id");
  out.String(ctx->backend_id);
  out.Key("platform_id");
  out.String(ctx->platform_id);
  out.Key("capabilities");
  out.UInt(ctx->backend != nullptr ? ctx->backend->capabilities() : 0u);
  out.Key("present_mode");
  out.UInt(stats.present_mode);
  out.Key("stats");
  out.BeginObject();
  out.Key("present_attempts");
  out.UInt(stats.present_attempts);
  out.Key("present_frames");
  out.UInt(stats.present_frames);
  out.Key("present_acquires");
  out.UInt(stats.present_acquires);
  out.Key("present_waits");
  out.UInt(stats.present_waits);
  out.Key("present_submits");
  out.UInt(stats.present_submits);
  out.Key("present_readbacks");
  out.UInt(stats.present_readbacks);
  out.Key("present_downloads");
  out.UInt(stats.present_downloads);
  out.Key("gpu_submits");
  out.UInt(stats.gpu_submits);
  out.Key("gpu_readbacks");
  out.UInt(stats.gpu_readbacks);
  out.Key("gpu_downloads");
  out.UInt(stats.gpu_downloads);
  out.Key("frame_cache_hits");
  out.UInt(stats.frame_cache_hits);
  out.Key("frame_cache_misses");
  out.UInt(stats.frame_cache_misses);
  out.Key("device_lost_count");
  out.UInt(stats.device_lost_count);
  out.Key("damage_pixels");
  out.UInt(stats.damage_pixels);
  out.Key("rendered_pixels");
  out.UInt(stats.rendered_pixels);
  out.Key("gpu_memory_bytes");
  out.UInt(stats.gpu_memory_bytes);
  out.Key("tile_cache_bytes");
  out.UInt(stats.tile_cache_bytes);
  out.Key("tile_cache_capacity_bytes");
  out.UInt(stats.tile_cache_capacity_bytes);
  out.Key("gpu_idle_waits");
  out.UInt(stats.gpu_idle_waits);
  out.Key("tile_presents");
  out.UInt(stats.tile_presents);
  out.Key("software_presents");
  out.UInt(stats.software_presents);
  out.Key("frames_in_flight_limit");
  out.UInt(stats.frames_in_flight_limit);
  out.Key("present_configures");
  out.UInt(stats.present_configures);
  out.Key("pacing_sleeps");
  out.UInt(stats.pacing_sleeps);
  out.Key("pacing_sleep_us");
  out.UInt(stats.pacing_sleep_us);
  out.Key("present_encode_us");
  out.UInt(stats.present_encode_us);
  out.Key("present_submit_us");
  out.UInt(stats.present_submit_us);
  out.Key("present_wait_us");
  out.UInt(stats.present_wait_us);
  out.Key("present_gpu_wait_us");
  out.UInt(stats.present_gpu_wait_us);
  out.Key("timing_capabilities");
  out.UInt(stats.timing_capabilities);
  out.Key("present_fullframe_presents");
  out.UInt(stats.present_fullframe_presents);
  out.Key("frame_target_allocations");
  out.UInt(stats.frame_target_allocations);
  out.Key("frame_target_reuses");
  out.UInt(stats.frame_target_reuses);
  out.EndObject();
  out.Key("timing_capabilities");
  out.UInt(stats.timing_capabilities);
  out.Key("unavailable");
  out.BeginArray();
  if ((stats.timing_capabilities & WY_TIMING_CAP_GPU_TIMESTAMP) == 0) {
    out.BeginObject();
    out.Key("field");
    out.String("gpu_timestamp");
    out.Key("reason");
    out.String("capability-clear");
    out.EndObject();
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

struct PercentileSummary {
  uint32_t count = 0;
  uint32_t p50 = 0;
  uint32_t p95 = 0;
  uint32_t p99 = 0;
  uint32_t max = 0;
  double mean = 0.0;
};

template <typename Sample, size_t N, typename Eligible, typename Value>
PercentileSummary SummarizeHistory(const Sample (&samples)[N], uint32_t count, uint32_t write_index,
                                   Eligible&& eligible, Value&& value) {
  std::array<uint32_t, N> values{};
  size_t used = 0;
  const uint32_t limit = std::min<uint32_t>(count, static_cast<uint32_t>(N));
  if (limit == 0) {
    return PercentileSummary{};
  }
  // Walk the ring from the oldest retained slot to the newest so logical
  // sample order matches the emitted oldest-to-newest history metadata.
  const uint32_t start =
      (write_index + static_cast<uint32_t>(N) - limit) % static_cast<uint32_t>(N);
  for (uint32_t step = 0; step < limit; ++step) {
    const uint32_t index = (start + step) % static_cast<uint32_t>(N);
    if (!eligible(samples[index])) {
      continue;
    }
    values[used++] = value(samples[index]);
  }
  PercentileSummary summary;
  summary.count = static_cast<uint32_t>(used);
  if (used == 0) {
    return summary;
  }
  std::sort(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(used));
  auto pick = [&](uint32_t percent) -> uint32_t {
    uint64_t rank = (static_cast<uint64_t>(percent) * used + 99u) / 100u;
    rank = std::max<uint64_t>(rank, 1u);
    rank = std::min<uint64_t>(rank, used);
    return values[static_cast<size_t>(rank - 1)];
  };
  summary.p50 = pick(50);
  summary.p95 = pick(95);
  summary.p99 = pick(99);
  summary.max = values[used - 1];
  uint64_t sum = 0;
  for (size_t index = 0; index < used; ++index) {
    sum += values[index];
  }
  summary.mean = static_cast<double>(sum) / static_cast<double>(used);
  return summary;
}

void EmitPercentileFields(JsonWriter& out, const PercentileSummary& summary) {
  out.Key("p50_us");
  out.UInt(summary.p50);
  out.Key("p95_us");
  out.UInt(summary.p95);
  out.Key("p99_us");
  out.UInt(summary.p99);
  out.Key("max_us");
  out.UInt(summary.max);
  out.Key("mean_us");
  out.Double(summary.mean);
}

void EmitPercentileSummary(JsonWriter& out, const PercentileSummary& summary,
                           const char* empty_reason) {
  out.BeginObject();
  out.Key("available");
  out.Bool(summary.count > 0);
  if (summary.count == 0) {
    out.Key("reason");
    out.String(empty_reason);
  }
  out.Key("sample_count");
  out.UInt(summary.count);
  if (summary.count > 0) {
    EmitPercentileFields(out, summary);
  }
  out.EndObject();
}

std::string SnapshotPerformance(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_PERFORMANCE, true, nullptr);
  const wy_frame_stats& stats = ctx->stats;
  out.BeginObject();
  out.Key("frame");
  out.UInt(stats.frame_index);
  out.Key("timing_capabilities");
  out.UInt(stats.timing_capabilities);
  out.Key("stages");
  out.BeginObject();
  const uint32_t caps = stats.timing_capabilities;
  const struct {
    const char* name;
    uint32_t capability;
    uint32_t value_us;
  } stages[] = {
      {"layout", WY_TIMING_CAP_LAYOUT, stats.layout_us},
      {"paint", WY_TIMING_CAP_PAINT, stats.paint_us},
      {"raster", WY_TIMING_CAP_CPU_RASTER, stats.raster_us},
      {"encode", WY_TIMING_CAP_CPU_ENCODE, stats.encode_us},
      {"submit", WY_TIMING_CAP_CPU_SUBMIT, stats.submit_us},
      {"present_wait", WY_TIMING_CAP_PRESENT_WAIT, stats.present_wait_us},
      {"gpu_wait", WY_TIMING_CAP_GPU_WAIT, stats.gpu_wait_us},
  };
  for (const auto& stage : stages) {
    out.Key(stage.name);
    out.BeginObject();
    out.Key("available");
    out.Bool((caps & stage.capability) != 0);
    out.Key("us");
    out.UInt(stage.value_us);
    out.EndObject();
  }
  out.Key("gpu");
  out.BeginObject();
  out.Key("available");
  out.Bool(stats.gpu_timing_valid != 0);
  out.Key("us");
  out.UInt(stats.gpu_us);
  if (stats.gpu_timing_valid == 0) {
    out.Key("reason");
    out.String("capability-clear");
  }
  out.EndObject();
  out.EndObject();
  out.Key("counters");
  out.BeginObject();
  out.Key("draw_calls");
  out.UInt(stats.draw_calls);
  out.Key("instances");
  out.UInt(stats.instances);
  out.Key("triangles");
  out.UInt(stats.triangles);
  out.Key("dirty_rects");
  out.UInt(stats.dirty_rects);
  out.Key("tile_count");
  out.UInt(stats.tile_count);
  out.Key("tile_rasterized");
  out.UInt(stats.tile_rasterized);
  out.Key("tile_cache_hits");
  out.UInt(stats.tile_cache_hits);
  out.Key("tile_cache_misses");
  out.UInt(stats.tile_cache_misses);
  out.Key("tile_draw_calls");
  out.UInt(stats.tile_draw_calls);
  out.Key("layer_cache_hits");
  out.UInt(stats.layer_cache_hits);
  out.Key("layer_cache_misses");
  out.UInt(stats.layer_cache_misses);
  out.Key("layer_cache_entries");
  out.UInt(stats.layer_cache_entries);
  out.Key("layer_cache_bytes");
  out.UInt(stats.layer_cache_bytes);
  out.Key("skipped");
  out.Bool(stats.skipped != 0);
  out.EndObject();
  out.Key("percentiles");
  const FrameHistory& frame_history = ctx->frame_history;
  const PresentHistory& present_history = ctx->present_history;
  if (frame_history.count == 0) {
    out.BeginObject();
    out.Key("available");
    out.Bool(false);
    out.Key("reason");
    out.String("no-frame-history");
    out.EndObject();
    out.EndObject();
    EndDocument(out);
    return out.Take();
  }

  const uint64_t dropped_frames = frame_history.total_samples > kFrameHistoryCapacity
                                      ? frame_history.total_samples - kFrameHistoryCapacity
                                      : 0;
  const uint64_t dropped_presents = present_history.total_samples > kPresentHistoryCapacity
                                        ? present_history.total_samples - kPresentHistoryCapacity
                                        : 0;
  const bool truncated_frames = frame_history.total_samples > kFrameHistoryCapacity;
  const bool truncated_presents = present_history.total_samples > kPresentHistoryCapacity;
  auto any = [](const auto&) { return true; };
  const PercentileSummary frame_summary =
      SummarizeHistory(frame_history.samples, frame_history.count, frame_history.write_index, any,
                       [](const FrameHistorySample& sample) { return sample.frame_us; });
  const PercentileSummary layout_summary = SummarizeHistory(
      frame_history.samples, frame_history.count, frame_history.write_index,
      [](const FrameHistorySample& sample) {
        return (sample.timing_capabilities & static_cast<uint32_t>(WY_TIMING_CAP_LAYOUT)) != 0;
      },
      [](const FrameHistorySample& sample) { return sample.layout_us; });
  const PercentileSummary paint_summary = SummarizeHistory(
      frame_history.samples, frame_history.count, frame_history.write_index,
      [](const FrameHistorySample& sample) {
        return (sample.timing_capabilities & static_cast<uint32_t>(WY_TIMING_CAP_PAINT)) != 0;
      },
      [](const FrameHistorySample& sample) { return sample.paint_us; });
  const PercentileSummary present_summary =
      SummarizeHistory(present_history.samples, present_history.count, present_history.write_index,
                       any, [](const PresentHistorySample& sample) { return sample.present_us; });
  const PercentileSummary present_cpu_summary = SummarizeHistory(
      present_history.samples, present_history.count, present_history.write_index,
      [](const PresentHistorySample& sample) {
        constexpr uint32_t kCpuCaps = static_cast<uint32_t>(WY_TIMING_CAP_CPU_RASTER) |
                                      static_cast<uint32_t>(WY_TIMING_CAP_CPU_ENCODE) |
                                      static_cast<uint32_t>(WY_TIMING_CAP_CPU_SUBMIT);
        return (sample.timing_capabilities & kCpuCaps) != 0;
      },
      [](const PresentHistorySample& sample) { return sample.present_cpu_us; });
  const PercentileSummary raster_summary = SummarizeHistory(
      present_history.samples, present_history.count, present_history.write_index,
      [](const PresentHistorySample& sample) {
        return (sample.timing_capabilities & static_cast<uint32_t>(WY_TIMING_CAP_CPU_RASTER)) != 0;
      },
      [](const PresentHistorySample& sample) { return sample.raster_us; });
  const PercentileSummary encode_summary = SummarizeHistory(
      present_history.samples, present_history.count, present_history.write_index,
      [](const PresentHistorySample& sample) {
        return (sample.timing_capabilities & static_cast<uint32_t>(WY_TIMING_CAP_CPU_ENCODE)) != 0;
      },
      [](const PresentHistorySample& sample) { return sample.encode_us; });
  const PercentileSummary submit_summary = SummarizeHistory(
      present_history.samples, present_history.count, present_history.write_index,
      [](const PresentHistorySample& sample) {
        return (sample.timing_capabilities & static_cast<uint32_t>(WY_TIMING_CAP_CPU_SUBMIT)) != 0;
      },
      [](const PresentHistorySample& sample) { return sample.submit_us; });
  const PercentileSummary present_wait_summary = SummarizeHistory(
      present_history.samples, present_history.count, present_history.write_index,
      [](const PresentHistorySample& sample) {
        return (sample.timing_capabilities & static_cast<uint32_t>(WY_TIMING_CAP_PRESENT_WAIT)) !=
               0;
      },
      [](const PresentHistorySample& sample) { return sample.present_wait_us; });
  const PercentileSummary gpu_wait_summary = SummarizeHistory(
      present_history.samples, present_history.count, present_history.write_index,
      [](const PresentHistorySample& sample) {
        return (sample.timing_capabilities & static_cast<uint32_t>(WY_TIMING_CAP_GPU_WAIT)) != 0;
      },
      [](const PresentHistorySample& sample) { return sample.gpu_wait_us; });
  const PercentileSummary acquire_summary = SummarizeHistory(
      present_history.samples, present_history.count, present_history.write_index,
      [](const PresentHistorySample& sample) {
        return (sample.timing_capabilities & static_cast<uint32_t>(WY_TIMING_CAP_CPU_ENCODE)) != 0;
      },
      [](const PresentHistorySample& sample) { return sample.command_acquire_us; });
  const PercentileSummary gpu_summary = SummarizeHistory(
      present_history.samples, present_history.count, present_history.write_index,
      [](const PresentHistorySample& sample) { return sample.gpu_timing_valid != 0; },
      [](const PresentHistorySample& sample) { return sample.gpu_us; });
  const char* present_stage_reason =
      present_history.count == 0 ? "no-present-history" : "capability-clear";

  out.BeginObject();
  out.Key("available");
  out.Bool(true);
  out.Key("bounded");
  out.Bool(true);
  out.Key("ordering");
  out.String("oldest-to-newest");
  out.Key("sample_count");
  out.UInt(frame_history.count);
  out.Key("capacity");
  out.UInt(kFrameHistoryCapacity);
  out.Key("dropped");
  out.UInt(dropped_frames);
  out.Key("truncated");
  out.Bool(truncated_frames);
  EmitPercentileFields(out, frame_summary);

  out.Key("frame");
  out.BeginObject();
  out.Key("sample_count");
  out.UInt(frame_history.count);
  out.Key("capacity");
  out.UInt(kFrameHistoryCapacity);
  out.Key("dropped");
  out.UInt(dropped_frames);
  out.Key("truncated");
  out.Bool(truncated_frames);
  EmitPercentileFields(out, frame_summary);
  out.EndObject();

  out.Key("present");
  out.BeginObject();
  out.Key("available");
  out.Bool(present_summary.count > 0);
  if (present_summary.count == 0) {
    out.Key("reason");
    out.String("no-present-history");
  }
  out.Key("sample_count");
  out.UInt(present_history.count);
  out.Key("capacity");
  out.UInt(kPresentHistoryCapacity);
  out.Key("dropped");
  out.UInt(dropped_presents);
  out.Key("truncated");
  out.Bool(truncated_presents);
  if (present_summary.count > 0) {
    EmitPercentileFields(out, present_summary);
  }
  out.Key("cpu");
  EmitPercentileSummary(out, present_cpu_summary, present_stage_reason);
  out.EndObject();

  out.Key("stages");
  out.BeginObject();
  out.Key("layout");
  EmitPercentileSummary(out, layout_summary, "capability-clear");
  out.Key("paint");
  EmitPercentileSummary(out, paint_summary, "capability-clear");
  out.Key("raster");
  EmitPercentileSummary(out, raster_summary, present_stage_reason);
  out.Key("encode");
  EmitPercentileSummary(out, encode_summary, present_stage_reason);
  out.Key("submit");
  EmitPercentileSummary(out, submit_summary, present_stage_reason);
  out.Key("present_wait");
  EmitPercentileSummary(out, present_wait_summary, present_stage_reason);
  out.Key("gpu_wait");
  EmitPercentileSummary(out, gpu_wait_summary, present_stage_reason);
  out.Key("command_acquire");
  EmitPercentileSummary(out, acquire_summary, present_stage_reason);
  out.Key("gpu");
  EmitPercentileSummary(out, gpu_summary, "capability-clear");
  out.EndObject();

  out.Key("unavailable");
  out.BeginArray();
  const struct {
    const char* field;
    uint32_t count;
    const char* reason;
  } unavailable_metrics[] = {
      {"frame", frame_summary.count, "no-frame-history"},
      {"layout", layout_summary.count, "capability-clear"},
      {"paint", paint_summary.count, "capability-clear"},
      {"present", present_summary.count, "no-present-history"},
      {"present_cpu", present_cpu_summary.count, present_stage_reason},
      {"raster", raster_summary.count, present_stage_reason},
      {"encode", encode_summary.count, present_stage_reason},
      {"submit", submit_summary.count, present_stage_reason},
      {"present_wait", present_wait_summary.count, present_stage_reason},
      {"gpu_wait", gpu_wait_summary.count, present_stage_reason},
      {"command_acquire", acquire_summary.count, present_stage_reason},
      {"gpu_timestamp", gpu_summary.count, "capability-clear"},
  };
  for (const auto& metric : unavailable_metrics) {
    if (metric.count != 0) {
      continue;
    }
    out.BeginObject();
    out.Key("field");
    out.String(metric.field);
    out.Key("reason");
    out.String(metric.reason);
    out.EndObject();
  }
  out.EndArray();
  out.EndObject();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotMemory(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_MEMORY, true, nullptr);
  out.BeginObject();
  out.Key("nodes");
  out.BeginObject();
  out.Key("alive");
  out.UInt(ctx->nodes.AliveCount());
  out.EndObject();
  out.Key("resources");
  out.BeginObject();
  out.Key("meshes");
  out.UInt(ctx->meshes.AliveCount());
  out.Key("textures");
  out.UInt(ctx->textures.AliveCount());
  out.Key("materials");
  out.UInt(ctx->materials.AliveCount());
  out.Key("instances");
  out.UInt(ctx->instances.AliveCount());
  out.Key("fonts");
  out.UInt(ctx->fonts.AliveCount());
  out.EndObject();
  out.Key("software_image");
  out.BeginObject();
  out.Key("width");
  out.UInt(ctx->software_image.width);
  out.Key("height");
  out.UInt(ctx->software_image.height);
  out.Key("bytes");
  out.UInt(ctx->software_image.rgba.size());
  out.EndObject();
  out.Key("tile_cache");
  out.BeginObject();
  out.Key("entries");
  out.UInt(ctx->tile_cache.entries.size());
  out.Key("tile_size");
  out.Int(ctx->tile_cache.tile_size);
  out.Key("margin");
  out.Int(ctx->tile_cache.margin);
  out.Key("scale_epoch");
  out.UInt(ctx->tile_cache.scale_epoch);
  out.Key("bytes");
  out.UInt(ctx->present_stats.tile_cache_bytes);
  out.Key("capacity_bytes");
  out.UInt(ctx->present_stats.tile_cache_capacity_bytes);
  out.EndObject();
  out.Key("gpu_memory_bytes");
  out.UInt(ctx->present_stats.gpu_memory_bytes);
  out.Key("frame_history");
  out.BeginObject();
  out.Key("capacity");
  out.UInt(kFrameHistoryCapacity);
  out.Key("frame_samples");
  out.UInt(ctx->frame_history.count);
  out.Key("frame_dropped");
  out.UInt(ctx->frame_history.total_samples > kFrameHistoryCapacity
               ? ctx->frame_history.total_samples - kFrameHistoryCapacity
               : 0);
  out.Key("present_samples");
  out.UInt(ctx->present_history.count);
  out.Key("present_dropped");
  out.UInt(ctx->present_history.total_samples > kPresentHistoryCapacity
               ? ctx->present_history.total_samples - kPresentHistoryCapacity
               : 0);
  out.EndObject();
  out.Key("unavailable");
  out.BeginArray();
  out.BeginObject();
  out.Key("field");
  out.String("heap_allocations");
  out.Key("reason");
  out.String("allocator-not-instrumented");
  out.EndObject();
  out.BeginObject();
  out.Key("field");
  out.String("leak_tracking");
  out.Key("reason");
  out.String("no-leak-tracker");
  out.EndObject();
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotThreads(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_THREADS, true, nullptr);
  const bool owner_recorded = ctx->app.owner_thread != std::thread::id();
  out.BeginObject();
  out.Key("owner_thread");
  out.BeginObject();
  out.Key("recorded");
  out.Bool(owner_recorded);
  out.Key("caller_is_owner");
  out.Bool(IsOwnerThread(ctx));
  out.EndObject();
  out.Key("workers");
  out.BeginObject();
  out.Key("available");
  out.Bool(false);
  out.Key("reason");
  out.String("no-worker-pool");
  out.EndObject();
  out.Key("inspector");
  out.BeginObject();
  out.Key("configured");
  out.Bool(!ctx->inspector_name.empty());
  out.Key("connected");
  out.Bool(ctx->inspector_connected);
  out.EndObject();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotErrors(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_ERRORS, true, nullptr);
  out.BeginObject();
  out.Key("context");
  out.BeginObject();
  out.Key("status");
  out.Int(ctx->last_error_status);
  out.Key("domain");
  out.Int(ctx->last_error_domain);
  out.Key("code");
  out.Int(ctx->last_error_code);
  out.Key("severity");
  out.Int(ctx->last_error_severity);
  out.Key("detail");
  out.UInt(ctx->last_error_detail);
  out.Key("operation");
  out.String(ctx->last_error_operation);
  out.Key("message");
  out.String(ctx->last_error);
  out.EndObject();
  out.Key("app_runtime");
  out.BeginObject();
  out.Key("available");
  out.Bool(false);
  out.Key("reason");
  out.String("query-wy-app-snapshot-errors");
  out.EndObject();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotAutomation(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_AUTOMATION, true, nullptr);
  const AutomationIdTable ids(ctx);
  out.BeginObject();
  out.Key("node_count");
  out.UInt(ids.entries().size());
  out.Key("nodes");
  out.BeginArray();
  size_t emitted = 0;
  for (const auto& entry : ids.entries()) {
    const Node* node = FindNode(ctx, entry.first);
    if (node == nullptr) {
      continue;
    }
    if (emitted++ >= kSnapshotItemLimit) {
      out.MarkTruncated();
      break;
    }
    AppendAutomationNode(out, ctx, *node, entry.second, true);
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotOverlay(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_OVERLAY, true, nullptr);
  wy_context* mutable_ctx = const_cast<wy_context*>(ctx);
  const ComponentRuntime* runtime = ctx->app.components.get();
  std::vector<wy_overlay_layer> layers;
  if (runtime != nullptr) {
    try {
      layers.reserve(std::min<size_t>(runtime->overlay_layers.size(), kSnapshotItemLimit));
    } catch (...) {
      layers.clear();
    }
    for (const ComponentOverlayLayer& entry : runtime->overlay_layers) {
      const Node* node = FindNode(ctx, entry.id);
      const ComponentData* data = DataFor(ctx, entry.id);
      if (node == nullptr || data == nullptr || !data->open) {
        continue;
      }
      wy_overlay_layer layer = {};
      if (!OverlayLayerInfo(mutable_ctx, entry.id, &layer)) {
        continue;
      }
      layers.push_back(layer);
      if (layers.size() >= kSnapshotItemLimit) {
        out.MarkTruncated();
        break;
      }
    }
  }
  std::sort(layers.begin(), layers.end(), [](const wy_overlay_layer& a, const wy_overlay_layer& b) {
    if (a.z_index != b.z_index) {
      return a.z_index < b.z_index;
    }
    return a.order < b.order;
  });
  const wy_node topmost = layers.empty() ? 0 : layers.back().component;
  const wy_node top_interactive = TopInteractiveOverlayLayer(mutable_ctx);
  const wy_node top_trapping = TopTrappingOverlayLayer(mutable_ctx);
  const wy_node top_scroll_lock = TopScrollLockOverlayLayer(mutable_ctx);
  out.BeginObject();
  out.Key("layer_count");
  out.UInt(layers.size());
  out.Key("scroll_lock_depth");
  out.UInt(runtime == nullptr ? 0u : runtime->overlay_scroll_lock_depth);
  out.Key("topmost");
  out.UInt(topmost);
  out.Key("top_interactive");
  out.UInt(top_interactive);
  out.Key("top_trapping");
  out.UInt(top_trapping);
  out.Key("top_scroll_lock");
  out.UInt(top_scroll_lock);
  out.Key("layers");
  out.BeginArray();
  for (const wy_overlay_layer& layer : layers) {
    const Node* node = FindNode(ctx, layer.component);
    out.BeginObject();
    out.Key("component");
    out.UInt(layer.component);
    out.Key("type_id");
    out.UInt(layer.type_id);
    out.Key("debug_name");
    if (node == nullptr || CoreTextRedacted(false)) {
      out.String("[redacted]");
    } else {
      out.String(node->DebugName());
    }
    out.Key("flags");
    out.UInt(layer.flags);
    out.Key("order");
    out.UInt(layer.order);
    out.Key("z_index");
    out.Int(layer.z_index);
    out.Key("rank");
    out.Int(layer.rank);
    out.Key("last_dismiss_reason");
    out.UInt(layer.last_dismiss_reason);
    out.Key("dismiss_policy");
    out.UInt(layer.dismiss_policy);
    out.Key("scroll_lock_depth");
    out.UInt(layer.scroll_lock_depth);
    out.Key("anchor");
    out.UInt(layer.anchor);
    out.Key("return_focus");
    out.UInt(layer.return_focus);
    out.Key("return_focus_fallback");
    out.UInt(layer.return_focus_fallback);
    out.Key("focused_inside");
    out.Bool(ctx->focused != 0 &&
             (ctx->focused == layer.component || IsDescendant(ctx, layer.component, ctx->focused)));
    if (layer.type_id == WY_TYPE_POPUP) {
      wy_overlay_placement placement = {};
      if (OverlayPlacementForPopup(mutable_ctx, layer.component, &placement)) {
        out.Key("placement");
        out.BeginObject();
        out.Key("flags");
        out.UInt(placement.flags);
        out.Key("requested_placement");
        out.Int(placement.requested_placement);
        out.Key("resolved_placement");
        out.Int(placement.resolved_placement);
        out.Key("anchor");
        out.UInt(placement.anchor);
        out.Key("generation");
        out.UInt(placement.generation);
        out.Key("viewport");
        AppendRectJson(out, placement.viewport);
        out.Key("anchor_rect");
        AppendRectJson(out, placement.anchor_rect);
        out.Key("rect");
        AppendRectJson(out, placement.rect);
        out.Key("arrow_rect");
        AppendRectJson(out, placement.arrow_rect);
        out.Key("collision_padding");
        out.Double(placement.collision_padding);
        out.Key("arrow_size");
        out.Double(placement.arrow_size);
        out.Key("gap");
        out.Double(placement.gap);
        out.EndObject();
      }
    }
    out.EndObject();
  }
  out.EndArray();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

std::string SnapshotMotion(const wy_context* ctx) {
  JsonWriter out;
  BeginCoreDocument(out, ctx, WY_DIAG_CORE_MOTION, true, nullptr);
  wy_context* mutable_ctx = const_cast<wy_context*>(ctx);
  const MotionFrameReasons reasons = ComputeMotionFrameReasons(mutable_ctx);
  const ComponentRuntime* runtime = ctx->app.components.get();
  out.BeginObject();
  out.Key("needs_frame");
  out.Bool(reasons.NeedsFrame());
  out.Key("frame_reasons");
  out.BeginObject();
  out.Key("dirty");
  out.Bool(reasons.dirty);
  out.Key("frame_requested");
  out.Bool(reasons.frame_requested);
  out.Key("animations");
  out.Bool(reasons.animations);
  out.Key("style_transitions");
  out.Bool(reasons.style_transitions);
  out.Key("presence");
  out.Bool(reasons.presence);
  out.Key("caret");
  out.Bool(reasons.caret);
  out.Key("scroll_fling");
  out.Bool(reasons.scroll_fling);
  out.Key("extension_motion");
  out.Bool(reasons.extension_motion);
  out.Key("other");
  out.Bool(reasons.other);
  const uint32_t reason_bits =
      (reasons.dirty ? 1u << 0 : 0u) | (reasons.frame_requested ? 1u << 1 : 0u) |
      (reasons.animations ? 1u << 2 : 0u) | (reasons.style_transitions ? 1u << 3 : 0u) |
      (reasons.presence ? 1u << 4 : 0u) | (reasons.caret ? 1u << 5 : 0u) |
      (reasons.scroll_fling ? 1u << 6 : 0u) | (reasons.extension_motion ? 1u << 7 : 0u) |
      (reasons.other ? 1u << 8 : 0u);
  out.Key("bits");
  out.UInt(reason_bits);
  out.EndObject();

  const auto animation_live = [&](const ComponentAnimation& animation) {
    return animation.active && FindNode(ctx, animation.target) != nullptr;
  };
  size_t animation_count = 0;
  if (runtime != nullptr) {
    for (const ComponentAnimation& animation : runtime->animations) {
      if (animation_live(animation)) {
        ++animation_count;
      }
    }
  }
  out.Key("animations");
  out.BeginObject();
  out.Key("count");
  out.UInt(static_cast<uint64_t>(animation_count));
  out.Key("items");
  out.BeginArray();
  if (runtime != nullptr) {
    size_t emitted = 0;
    for (const ComponentAnimation& animation : runtime->animations) {
      if (!animation_live(animation)) {
        continue;
      }
      if (emitted >= kSnapshotItemLimit) {
        out.MarkTruncated();
        break;
      }
      out.BeginObject();
      out.Key("id");
      out.UInt(animation.id);
      out.Key("target");
      out.UInt(animation.target);
      out.Key("state");
      out.UInt(animation.state);
      out.Key("current_time_ms");
      out.UInt(animation.current_time_ms);
      out.Key("duration_ms");
      out.UInt(animation.duration_ms);
      out.Key("iteration");
      out.UInt(animation.iteration);
      out.EndObject();
      ++emitted;
    }
  }
  out.EndArray();
  out.EndObject();

  const auto transition_live = [&](wy_node id) {
    if (FindNode(ctx, id) == nullptr) {
      return false;
    }
    const ComponentData* data = DataFor(ctx, id);
    return data != nullptr && data->style_transition && data->style_transition->active;
  };
  size_t transition_count = 0;
  if (runtime != nullptr) {
    for (wy_node id : runtime->style_transitions) {
      if (transition_live(id)) {
        ++transition_count;
      }
    }
  }
  out.Key("style_transitions");
  out.BeginObject();
  out.Key("count");
  out.UInt(static_cast<uint64_t>(transition_count));
  out.Key("targets");
  out.BeginArray();
  if (runtime != nullptr) {
    size_t emitted = 0;
    for (wy_node id : runtime->style_transitions) {
      if (!transition_live(id)) {
        continue;
      }
      if (emitted >= kSnapshotItemLimit) {
        out.MarkTruncated();
        break;
      }
      out.UInt(id);
      ++emitted;
    }
  }
  out.EndArray();
  out.EndObject();

  const size_t presence_count = runtime == nullptr ? 0 : runtime->presence_active.size();
  out.Key("presence");
  out.BeginObject();
  out.Key("count");
  out.UInt(static_cast<uint64_t>(presence_count));
  out.Key("items");
  out.BeginArray();
  if (runtime != nullptr) {
    size_t emitted = 0;
    for (wy_node id : runtime->presence_active) {
      const ComponentData* data = DataFor(ctx, id);
      if (data == nullptr) {
        continue;
      }
      if (emitted >= kSnapshotItemLimit) {
        out.MarkTruncated();
        break;
      }
      const uint32_t phase = PresencePhaseFor(ctx, id, data);
      out.BeginObject();
      out.Key("component");
      out.UInt(id);
      out.Key("phase");
      out.UInt(phase);
      out.Key("elapsed_ms");
      out.Double(data->presence_elapsed_ms);
      out.Key("enter_ms");
      out.UInt(data->presence_enter_ms);
      out.Key("exit_ms");
      out.UInt(data->presence_exit_ms);
      out.Key("hide_on_exit");
      out.Bool(data->presence_hide_on_exit);
      out.Key("reduced_motion");
      out.Bool(
          (ctx->system_theme_valid &&
           (ctx->system_theme.flags & static_cast<uint32_t>(WY_SYSTEM_THEME_REDUCED_MOTION)) != 0));
      out.EndObject();
      ++emitted;
    }
  }
  out.EndArray();
  out.EndObject();
  out.EndObject();
  EndDocument(out);
  return out.Take();
}

bool IsRuntimeCondition(uint32_t condition) {
  return condition == WY_DIAG_WAIT_TRANSACTION || condition == WY_DIAG_WAIT_ROUTE ||
         condition == WY_DIAG_WAIT_MESSAGES || condition == WY_DIAG_WAIT_TASKS;
}

}  // namespace

wy_status MakeDiagnosticBuffer(std::string&& text, wy_buffer** out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = nullptr;
  auto* buffer = new (std::nothrow) wy_buffer();
  if (buffer == nullptr) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  try {
    buffer->impl.data = std::move(text);
  } catch (...) {
    delete buffer;
    return WY_ERR_OUT_OF_MEMORY;
  }
  *out = buffer;
  return WY_OK;
}

std::string DiagnosticsInfoJson() {
  JsonWriter out;
  out.BeginObject();
  out.Key("schema");
  out.String("wenyi.diagnostics.info");
  out.Key("schema_version");
  out.UInt(kSnapshotSchemaVersion);
  out.Key("diagnostics_abi");
  out.String(std::to_string(WY_VERSION_MAJOR) + "." + std::to_string(WY_VERSION_MINOR) + "." +
             std::to_string(WY_VERSION_PATCH));
  out.Key("environment");
  out.Literal(wenyi::DiagnosticsEnvironmentJson());
  out.Key("debug_protocol");
  out.BeginObject();
  out.Key("version");
  out.UInt(WY_DEBUG_PROTOCOL_VERSION);
  out.Key("command_schema");
  out.String(WY_DEBUG_COMMAND_SCHEMA);
  out.Key("response_schema");
  out.String(WY_DEBUG_RESPONSE_SCHEMA);
  out.Key("transport");
  out.String("jsonl-stdin/stdout-or-named-pipe");
  out.Key("owner_thread");
  out.Bool(true);
  out.Key("step_kinds");
  out.BeginArray();
  out.String("frame");
  out.String("event");
  out.String("message");
  out.String("task");
  out.String("task_completion");
  out.EndArray();
  out.Key("break_on");
  out.BeginArray();
  out.String("component");
  out.String("page");
  out.String("route");
  out.String("window");
  out.String("state");
  out.String("message");
  out.String("task");
  out.EndArray();
  out.EndObject();
  out.Key("limits");
  out.BeginObject();
  out.Key("items");
  out.UInt(kSnapshotItemLimit);
  out.Key("text_bytes");
  out.UInt(kSnapshotTextLimit);
  out.EndObject();
  out.Key("redaction");
  out.BeginObject();
  out.Key("secure_text");
  out.String("[redacted]");
  out.Key("pointer_values");
  out.String("presence-only");
  out.Key("annotated_secrets");
  out.String("redacted-in-live-snapshots-checkpoints-watches-and-bundles");
  out.Key("strict_mode");
  out.String("all-runtime-value-payloads-and-core-text-redacted; identities-preserved");
  out.Key("store_values");
  out.String(
      "annotated-secret-redacted; unannotated-application-authored; bundles-redacted-by-default");
  out.Key("command_input_text");
  out.String("bundles-redacted-by-default; strict-bundles-force-redacted");
  out.Key("paths");
  out.String("bundle/error-context-user-prefixes-sanitized");
  out.EndObject();
  out.Key("debug_sessions");
  out.BeginObject();
  out.Key("observe");
  out.String("shared");
  out.Key("control_admin");
  out.String("exclusive-lease");
  out.Key("human_takeover");
  out.Bool(true);
  out.Key("lease_ms_max");
  out.UInt(3600000);
  out.EndObject();
  out.Key("history_schema_version");
  out.UInt(kSnapshotSchemaVersion);
  out.Key("crash_handler");
  out.BeginObject();
  out.Key("platform");
  out.String("windows");
  out.Key("output");
  out.String("crash.json");
  out.Key("opt_in");
  out.Bool(true);
  out.Key("max_bytes");
  out.UInt(256u * 1024u);
  out.Key("minidump");
  out.BeginObject();
  out.Key("opt_in_env");
  out.String("WENYI_CRASH_MINIDUMP");
  out.Key("artifact");
  out.String("crash.dmp");
  out.Key("max_bytes");
  out.UInt(16u * 1024u * 1024u);
  out.Key("bundled");
  out.Bool(false);
  out.Key("policy");
  out.String("local-opt-in-native-binary-not-bundled");
  out.EndObject();
  out.EndObject();
  out.Key("core_categories");
  out.BeginArray();
  for (uint32_t category = WY_DIAG_CORE_SCENE; category <= WY_DIAG_CORE_MOTION; ++category) {
    out.BeginObject();
    out.Key("id");
    out.UInt(category);
    out.Key("name");
    out.String(CoreCategoryName(category));
    out.EndObject();
  }
  out.EndArray();
  out.Key("runtime_categories");
  out.BeginArray();
  for (uint32_t category = WY_DIAG_RUNTIME_STORES; category <= WY_DIAG_RUNTIME_TASKS; ++category) {
    out.BeginObject();
    out.Key("id");
    out.UInt(category);
    out.Key("name");
    out.String(RuntimeCategoryName(category));
    out.EndObject();
  }
  out.EndArray();
  out.Key("wait_conditions");
  out.BeginArray();
  for (uint32_t condition = WY_DIAG_WAIT_SETTLED; condition <= WY_DIAG_WAIT_PREDICATE;
       ++condition) {
    out.BeginObject();
    out.Key("id");
    out.UInt(condition);
    out.Key("name");
    out.String(WaitConditionName(condition));
    out.EndObject();
  }
  out.EndArray();
  out.Key("automation");
  out.BeginObject();
  out.Key("query_by");
  out.BeginArray();
  out.String("automation_id");
  out.String("role");
  out.String("name");
  out.EndArray();
  out.Key("actions");
  out.String("WY_ACTION_* through component invoke");
  out.EndObject();
  out.EndObject();
  return out.Take();
}

}  // namespace wenyi

extern "C" {

uint32_t wy_diagnostics_schema_version(void) { return WY_DIAGNOSTICS_SCHEMA_VERSION; }

wy_status wy_diagnostics_info_json(wy_buffer** out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  return wenyi::MakeDiagnosticBuffer(wenyi::DiagnosticsInfoJson(), out);
}

wy_status wy_context_snapshot_json(wy_context* ctx, uint32_t category, uint32_t flags,
                                   wy_buffer** out) {
  if (out != nullptr) {
    *out = nullptr;
  }
  if (ctx == nullptr || out == nullptr || (flags & ~WY_DIAG_SNAPSHOT_STRICT_REDACTION) != 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (wy_context_is_owner_thread(ctx) == 0) {
    return WY_ERR_WRONG_THREAD;
  }
  if (category > WY_DIAG_CORE_MOTION) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const bool strict = (flags & WY_DIAG_SNAPSHOT_STRICT_REDACTION) != 0 ||
                      ctx->app.redaction_mode == WY_DIAG_REDACTION_STRICT;
  wenyi::CoreRedactionScope redaction_scope(strict);
  std::string document;
  if (category == WY_DIAG_CORE_HIT_TEST) {
    document = wenyi::SnapshotHitTest(ctx, ctx->pointer_x, ctx->pointer_y);
  } else {
    switch (category) {
      case WY_DIAG_CORE_SCENE:
        document = wenyi::SnapshotScene(ctx);
        break;
      case WY_DIAG_CORE_STYLE:
        document = wenyi::SnapshotStyle(ctx);
        break;
      case WY_DIAG_CORE_LAYOUT:
        document = wenyi::SnapshotLayout(ctx);
        break;
      case WY_DIAG_CORE_DISPLAY:
        document = wenyi::SnapshotDisplay(ctx, category);
        break;
      case WY_DIAG_CORE_FOCUS:
        document = wenyi::SnapshotFocus(ctx);
        break;
      case WY_DIAG_CORE_HOVER:
        document = wenyi::SnapshotHover(ctx);
        break;
      case WY_DIAG_CORE_SCROLL:
        document = wenyi::SnapshotScroll(ctx);
        break;
      case WY_DIAG_CORE_INPUT:
        document = wenyi::SnapshotInput(ctx);
        break;
      case WY_DIAG_CORE_A11Y:
        document = wenyi::SnapshotA11y(ctx);
        break;
      case WY_DIAG_CORE_WINDOW:
        document = wenyi::SnapshotWindow(ctx);
        break;
      case WY_DIAG_CORE_DPI:
        document = wenyi::SnapshotDpi(ctx);
        break;
      case WY_DIAG_CORE_PRESENT:
        document = wenyi::SnapshotPresent(ctx);
        break;
      case WY_DIAG_CORE_PERFORMANCE:
        document = wenyi::SnapshotPerformance(ctx);
        break;
      case WY_DIAG_CORE_MEMORY:
        document = wenyi::SnapshotMemory(ctx);
        break;
      case WY_DIAG_CORE_THREADS:
        document = wenyi::SnapshotThreads(ctx);
        break;
      case WY_DIAG_CORE_ERRORS:
        document = wenyi::SnapshotErrors(ctx);
        break;
      case WY_DIAG_CORE_AUTOMATION:
        document = wenyi::SnapshotAutomation(ctx);
        break;
      case WY_DIAG_CORE_OVERLAY:
        document = wenyi::SnapshotOverlay(ctx);
        break;
      case WY_DIAG_CORE_MOTION:
        document = wenyi::SnapshotMotion(ctx);
        break;
      default:
        return WY_ERR_INVALID_ARGUMENT;
    }
  }
  return wenyi::MakeDiagnosticBuffer(std::move(document), out);
}

wy_status wy_context_hit_test_json(wy_context* ctx, float x, float y, wy_buffer** out) {
  if (out != nullptr) {
    *out = nullptr;
  }
  if (ctx == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (wy_context_is_owner_thread(ctx) == 0) {
    return WY_ERR_WRONG_THREAD;
  }
  wenyi::CoreRedactionScope redaction_scope(ctx->app.redaction_mode == WY_DIAG_REDACTION_STRICT);
  return wenyi::MakeDiagnosticBuffer(wenyi::SnapshotHitTest(ctx, x, y), out);
}

wy_status wy_context_automation_query_json(wy_context* ctx, const wy_automation_query_desc* query,
                                           wy_buffer** out) {
  if (out != nullptr) {
    *out = nullptr;
  }
  if (ctx == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (wy_context_is_owner_thread(ctx) == 0) {
    return WY_ERR_WRONG_THREAD;
  }
  if (query != nullptr && (query->struct_size < WY_AUTOMATION_QUERY_DESC_MIN_SIZE ||
                           query->flags != 0 || query->reserved != 0)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const std::string_view automation_id = query == nullptr || query->automation_id == nullptr
                                             ? std::string_view()
                                             : std::string_view(query->automation_id);
  const std::string_view role = query == nullptr || query->role == nullptr
                                    ? std::string_view()
                                    : std::string_view(query->role);
  const std::string_view name = query == nullptr || query->name == nullptr
                                    ? std::string_view()
                                    : std::string_view(query->name);
  const size_t limit = query == nullptr || query->limit == 0
                           ? wenyi::kSnapshotItemLimit
                           : std::min<size_t>(query->limit, wenyi::kSnapshotItemLimit);
  const wenyi::AutomationIdTable ids(ctx);
  wenyi::diag::JsonWriter out_json;
  out_json.BeginObject();
  out_json.Key("schema");
  out_json.String("wenyi.automation.query");
  out_json.Key("schema_version");
  out_json.UInt(wenyi::kSnapshotSchemaVersion);
  out_json.Key("kind");
  out_json.String("automation");
  out_json.Key("category");
  out_json.String("query");
  out_json.Key("query");
  out_json.BeginObject();
  out_json.Key("automation_id");
  out_json.String(automation_id);
  out_json.Key("role");
  out_json.String(role);
  out_json.Key("name");
  out_json.String(name);
  out_json.Key("limit");
  out_json.UInt(limit);
  out_json.EndObject();
  out_json.Key("matches");
  out_json.BeginArray();
  std::string lowered_role;
  lowered_role.reserve(role.size());
  for (char ch : role) {
    lowered_role.push_back(static_cast<char>(ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch));
  }
  size_t matched = 0;
  size_t available = 0;
  for (const auto& entry : ids.entries()) {
    const wy_node node_id = entry.first;
    const wenyi::Node* node = wenyi::FindNode(ctx, node_id);
    if (node == nullptr) {
      continue;
    }
    const std::string node_role = wenyi::NodeRole(ctx, *node);
    std::string lowered_node_role = node_role;
    for (char& ch : lowered_node_role) {
      if (ch >= 'A' && ch <= 'Z') {
        ch = static_cast<char>(ch - 'A' + 'a');
      }
    }
    if (!automation_id.empty() && entry.second != automation_id) {
      continue;
    }
    if (!lowered_role.empty() && lowered_node_role != lowered_role) {
      const wenyi::component_registry::TypeDef* type = wenyi::NodeType(ctx, node_id);
      std::string lowered_type;
      if (type != nullptr) {
        lowered_type = wenyi::LowerSnake(type->name);
      }
      if (lowered_type != lowered_role) {
        continue;
      }
    }
    if (!name.empty()) {
      std::string node_name;
      if (!node->A11yName().empty()) {
        node_name = node->A11yName();
      } else if (!node->DebugName().empty()) {
        node_name = node->DebugName();
      } else if (!wenyi::NodeIsSecured(ctx, *node) && !node->text.empty()) {
        node_name = node->text;
      } else {
        node_name = node_role;
      }
      if (node_name != name) {
        continue;
      }
    }
    ++available;
    if (matched >= limit) {
      out_json.MarkTruncated();
      continue;
    }
    ++matched;
    wenyi::AppendAutomationNode(out_json, ctx, *node, entry.second, true);
  }
  out_json.EndArray();
  out_json.Key("count");
  out_json.UInt(matched);
  out_json.Key("matched_total");
  out_json.UInt(available);
  out_json.Key("truncated");
  out_json.Bool(out_json.truncated());
  out_json.EndObject();
  return wenyi::MakeDiagnosticBuffer(out_json.Take(), out);
}

wy_status wy_context_automation_invoke_json(wy_context* ctx, const char* automation_id,
                                            uint32_t action, const struct wy_value* value,
                                            wy_buffer** out) {
  if (out != nullptr) {
    *out = nullptr;
  }
  if (ctx == nullptr || out == nullptr || automation_id == nullptr || automation_id[0] == '\0') {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (wy_context_is_owner_thread(ctx) == 0) {
    return WY_ERR_WRONG_THREAD;
  }
  const wenyi::AutomationIdTable ids(ctx);
  const wy_node node_id = ids.NodeFor(automation_id);
  const wenyi::Node* node = wenyi::FindNode(ctx, node_id);
  const bool is_component =
      node != nullptr && node->extras != nullptr && node->extras->component != nullptr;
  uint32_t effective_action = action;
  if (is_component) {
    // Open/close are semantic automation operations. The component contract
    // implements overlay visibility as show/hide/dismiss; use those when the
    // requested open/close action is not part of the type contract.
    if (action == WY_ACTION_OPEN && !wenyi::TypeHasAction(ctx, node_id, WY_ACTION_OPEN) &&
        wenyi::TypeHasAction(ctx, node_id, WY_ACTION_SHOW)) {
      effective_action = WY_ACTION_SHOW;
    } else if (action == WY_ACTION_CLOSE && !wenyi::TypeHasAction(ctx, node_id, WY_ACTION_CLOSE)) {
      if (wenyi::TypeHasAction(ctx, node_id, WY_ACTION_HIDE)) {
        effective_action = WY_ACTION_HIDE;
      } else if (wenyi::TypeHasAction(ctx, node_id, WY_ACTION_DISMISS)) {
        effective_action = WY_ACTION_DISMISS;
      }
    }
  }
  const wenyi::component_registry::ActionDef* definition = wenyi::FindAction(effective_action);
  wy_value result = wy_value_zero();
  wy_status status = WY_OK;
  if (node == nullptr) {
    status = WY_ERR_NOT_FOUND;
  } else if (!is_component) {
    status = WY_ERR_UNSUPPORTED;
  } else {
    const wy_value* args = value;
    const uint32_t argc = value == nullptr ? 0 : 1;
    status = wy_component_invoke(ctx, static_cast<wy_component>(node_id), effective_action, args,
                                 argc, &result);
  }
  wenyi::diag::JsonWriter out_json;
  out_json.BeginObject();
  out_json.Key("schema");
  out_json.String("wenyi.automation.result");
  out_json.Key("schema_version");
  out_json.UInt(wenyi::kSnapshotSchemaVersion);
  out_json.Key("kind");
  out_json.String("automation");
  out_json.Key("category");
  out_json.String("invoke");
  out_json.Key("automation_id");
  out_json.String(automation_id);
  out_json.Key("node");
  out_json.UInt(node_id);
  out_json.Key("action");
  out_json.BeginObject();
  out_json.Key("requested_id");
  out_json.UInt(action);
  out_json.Key("id");
  out_json.UInt(effective_action);
  out_json.Key("name");
  out_json.String(definition == nullptr ? "" : definition->name);
  out_json.Key("min_args");
  out_json.UInt(definition == nullptr ? 0u : definition->min_args);
  out_json.Key("max_args");
  out_json.UInt(definition == nullptr ? 0u : definition->max_args);
  out_json.EndObject();
  out_json.Key("status");
  out_json.BeginObject();
  out_json.Key("code");
  out_json.Int(status);
  out_json.Key("name");
  out_json.String(wenyi::StatusName(status));
  out_json.EndObject();
  out_json.Key("result");
  wenyi::AppendValueJson(out_json, result);
  out_json.Key("truncated");
  out_json.Bool(out_json.truncated());
  out_json.EndObject();
  if ((result.flags & WY_VALUE_FLAG_OWNED) != 0 &&
      (result.kind == WY_VALUE_OPAQUE ||
       (result.kind == WY_VALUE_STR && (result.str.flags & WY_STR_OWNED) != 0))) {
    wy_value_release(&result);
  }
  const wy_status write_status = wenyi::MakeDiagnosticBuffer(out_json.Take(), out);
  return write_status == WY_OK ? status : write_status;
}

wy_status wy_context_wait_for(wy_context* ctx, uint32_t condition, uint32_t timeout_ms) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (wy_context_is_owner_thread(ctx) == 0) {
    return WY_ERR_WRONG_THREAD;
  }
  if (wenyi::IsRuntimeCondition(condition) || condition == WY_DIAG_WAIT_PREDICATE) {
    return WY_ERR_UNSUPPORTED;
  }
  if (condition > WY_DIAG_WAIT_PAINT && condition != WY_DIAG_WAIT_SETTLED) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  for (;;) {
    const bool layout = ctx->layout_valid && !ctx->dirty;
    const bool paint = ctx->frame != nullptr && !ctx->dirty && !ctx->frame_requested;
    const bool satisfied = condition == WY_DIAG_WAIT_LAYOUT
                               ? layout
                               : (condition == WY_DIAG_WAIT_PAINT ? paint : (layout && paint));
    if (satisfied) {
      return WY_OK;
    }
    if (wenyi::DebugIsPaused(ctx)) {
      // Waits must not drive work past a debugger pause. The caller can resume
      // or step, then retry; returning busy avoids a hidden timeout spin.
      return WY_ERR_BUSY;
    }
    if (timeout_ms == 0 || std::chrono::steady_clock::now() >= deadline) {
      return WY_ERR_TIMEOUT;
    }
    const uint32_t flags =
        (ctx->frame == nullptr || !ctx->layout_valid) ? WY_COMMIT_FORCE : WY_COMMIT_NONE;
    wy_context_commit(ctx, flags);
  }
}

}  // extern "C"
