// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/internal.h"

#include "wenyi/wenyi_diagnostics.h"

#include <cmath>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "adapters/platform_adapter.h"
#include "core/component_runtime.h"
#include "core/events_internal.h"

namespace {

constexpr size_t kMaxA11yString = wenyi::kMaxPublicStringBytes;

bool ValidRole(int32_t role) { return role >= WY_A11Y_ROLE_NONE && role <= WY_A11Y_ROLE_MENU_ITEM; }

bool ValidInputScope(int32_t scope) {
  return scope >= WY_INPUT_SCOPE_TEXT && scope <= WY_INPUT_SCOPE_PIN;
}

// A node is visible to assistive technology when layout can reach it and the
// application did not mark it hidden. Hidden subtrees are excluded entirely;
// native bridges never see them.
bool ExcludedFromA11y(const wenyi::Node& node) {
  if (!node.visible || node.style.display == WY_DISPLAY_NONE) {
    return true;
  }
  return (node.a11y_flags & WY_A11Y_HIDDEN) != 0;
}

// Decorative containers stay out of the native tree unless they carry explicit
// accessibility metadata or contain an accessible descendant. This keeps the
// UIA/NSAccessibility tree close to the semantic tree instead of mirroring
// every layout box.
bool HasOwnA11yMetadata(const wenyi::Node& node) {
  if (node.a11y_role != WY_A11Y_ROLE_NONE) {
    return true;
  }
  if (!node.A11yName().empty() || !node.A11yDescription().empty() || node.a11y_flags != 0) {
    return true;
  }
  return node.kind == WY_NODE_TEXT && !node.text.empty();
}

std::string SnapshotName(const wenyi::Node& node) {
  if (!node.A11yName().empty()) {
    return node.A11yName();
  }
  const bool text_like = node.kind == WY_NODE_TEXT || node.a11y_role == WY_A11Y_ROLE_LABEL;
  return text_like ? node.text : std::string();
}

}  // namespace

extern "C" {

wy_status wy_node_set_a11y(wy_context* ctx, wy_node node_id, const wy_a11y_info* info) {
  if (ctx == nullptr || info == nullptr || !wenyi::ValidStruct(info, sizeof(*info))) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wenyi::Node* node = wenyi::FindNode(ctx, node_id);
  if (node == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (!ValidRole(info->role) || !ValidInputScope(info->input_scope) ||
      !wenyi::Finite(info->value_min) || !wenyi::Finite(info->value_max) ||
      !wenyi::Finite(info->value_now) || info->value_min > info->value_max) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "accessibility metadata is invalid");
    return WY_ERR_INVALID_ARGUMENT;
  }
  const char* name = info->name == nullptr ? "" : info->name;
  const char* description = info->description == nullptr ? "" : info->description;
  const size_t name_size = wenyi::BoundedCStringLength(name);
  const size_t description_size = wenyi::BoundedCStringLength(description);
  if (name_size > kMaxA11yString || description_size > kMaxA11yString) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "accessibility string is too large");
    return WY_ERR_INVALID_ARGUMENT;
  }
  try {
    node->MutableA11yName().assign(name, name_size);
    node->MutableA11yDescription().assign(description, description_size);
  } catch (...) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy accessibility metadata");
    return WY_ERR_OUT_OF_MEMORY;
  }
  const uint32_t previous_flags = node->a11y_flags;
  const int32_t previous_scope = node->a11y_input_scope;
  node->a11y_role = info->role;
  node->a11y_flags = info->flags;
  node->a11y_input_scope = info->input_scope;
  node->a11y_value_min = info->value_min;
  node->a11y_value_max = info->value_max;
  node->a11y_value_now = info->value_now;
  if (ctx->focused == node_id && node->a11y_role == WY_A11Y_ROLE_TEXT_INPUT &&
      (previous_flags != node->a11y_flags || previous_scope != node->a11y_input_scope)) {
    wenyi::SetPlatformTextInputFocus(ctx, false);
    wenyi::SetPlatformTextInputFocus(ctx, true);
  }
  wenyi::A11yNotifyStructure(ctx, node_id);
  return WY_OK;
}

wy_status wy_context_dump_a11y(wy_context* ctx, wy_buffer** out) {
  if (ctx == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = nullptr;
  auto* buffer = new (std::nothrow) wy_buffer();
  if (buffer == nullptr) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  try {
    buffer->impl.data = wenyi::DumpA11y(ctx);
  } catch (...) {
    delete buffer;
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to dump accessibility tree");
    return WY_ERR_OUT_OF_MEMORY;
  }
  *out = buffer;
  return WY_OK;
}

}  // extern "C"

namespace wenyi {

struct A11ySnapshotNode {
  wy_node node = 0;
  wy_node parent = 0;  // nearest included ancestor, 0 for the root
  wy_node_kind kind = WY_NODE_BOX;
  int32_t role = WY_A11Y_ROLE_NONE;
  uint32_t flags = 0;
  std::string name;  // explicit a11y name or text fallback
  std::string description;
  float value_now = 0.0f;
  float value_min = 0.0f;
  float value_max = 0.0f;
  wy_rect bounds = {};  // screen-space in physical pixels
  bool enabled = false;
  bool focused = false;
  bool focusable = false;
  bool visible = false;
  std::vector<wy_node> children;  // included children, in paint order
};

struct A11ySnapshot {
  wy_node root = 0;
  std::vector<A11ySnapshotNode> nodes;          // deterministic pre-order
  std::unordered_map<wy_node, uint32_t> index;  // node -> nodes[] index
};

namespace {

bool CollectIncludedNodes(const wy_context& ctx, const Node& node,
                          std::unordered_set<wy_node>* included) {
  if (ExcludedFromA11y(node)) {
    return false;
  }
  bool has_included_child = false;
  for (const wy_node child_id : node.children) {
    const Node* child = ctx.nodes.Get(child_id);
    if (child != nullptr && CollectIncludedNodes(ctx, *child, included)) {
      has_included_child = true;
    }
  }
  const bool include = HasOwnA11yMetadata(node) || has_included_child || node.id == SceneRoot(&ctx);
  if (include) {
    included->insert(node.id);
  }
  return include;
}

void EmitIncludedNode(const wy_context& ctx, const Node& node, wy_node included_parent,
                      const std::unordered_set<wy_node>& included, float origin_x, float origin_y,
                      A11ySnapshot* snapshot) {
  if (included.count(node.id) == 0) {
    return;
  }
  const float scale = ctx.render_scale > 0.0f ? ctx.render_scale : 1.0f;
  A11ySnapshotNode entry;
  entry.node = node.id;
  entry.parent = included_parent;
  entry.kind = node.kind;
  entry.role = node.a11y_role;
  entry.flags = node.a11y_flags;
  entry.name = SnapshotName(node);
  entry.description = node.A11yDescription();
  entry.value_now = node.a11y_value_now;
  entry.value_min = node.a11y_value_min;
  entry.value_max = node.a11y_value_max;
  entry.bounds.x = origin_x + node.layout.x * scale;
  entry.bounds.y = origin_y + node.layout.y * scale;
  entry.bounds.w = node.layout.w * scale;
  entry.bounds.h = node.layout.h * scale;
  entry.enabled = node.enabled && (node.a11y_flags & WY_A11Y_DISABLED) == 0;
  entry.focused = node.focused;
  entry.focusable =
      (node.a11y_flags & WY_A11Y_FOCUSABLE) != 0 && wenyi::PresenceNodeInteractive(&ctx, node.id);
  entry.visible = node.visible && node.style.display != WY_DISPLAY_NONE;

  const uint32_t index = static_cast<uint32_t>(snapshot->nodes.size());
  snapshot->index[node.id] = index;
  snapshot->nodes.push_back(entry);

  for (const wy_node child_id : node.children) {
    const Node* child = ctx.nodes.Get(child_id);
    if (child == nullptr) {
      continue;
    }
    const size_t before = snapshot->nodes.size();
    EmitIncludedNode(ctx, *child, node.id, included, origin_x, origin_y, snapshot);
    if (snapshot->nodes.size() != before) {
      snapshot->nodes[index].children.push_back(child_id);
    }
  }
}

}  // namespace

std::shared_ptr<const A11ySnapshot> BuildA11ySnapshot(const wy_context* ctx, float origin_x,
                                                      float origin_y) {
  auto snapshot = std::make_shared<A11ySnapshot>();
  if (ctx == nullptr) {
    return snapshot;
  }
  const Node* root = ctx->nodes.Get(SceneRoot(ctx));
  if (root == nullptr) {
    return snapshot;
  }
  std::unordered_set<wy_node> included;
  snapshot->root = root->id;
  included.reserve(ctx->nodes.AliveCount());
  snapshot->nodes.reserve(ctx->nodes.AliveCount());
  snapshot->index.reserve(ctx->nodes.AliveCount());
  CollectIncludedNodes(*ctx, *root, &included);
  EmitIncludedNode(*ctx, *root, 0, included, origin_x, origin_y, snapshot.get());
  return snapshot;
}

wy_node A11ySnapshotRoot(const A11ySnapshot& snapshot) { return snapshot.root; }

float A11yContextContentOffsetX(const wy_context* ctx) {
  return ctx == nullptr ? 0.0f : ctx->content_offset_x;
}

float A11yContextContentOffsetY(const wy_context* ctx) {
  return ctx == nullptr ? 0.0f : ctx->content_offset_y;
}

wy_node A11yContextFocused(const wy_context* ctx) { return ctx == nullptr ? 0 : ctx->focused; }

bool A11yAttach(wy_context* ctx, void* native_window) {
  if (ctx == nullptr || ctx->platform == nullptr || native_window == nullptr) {
    return false;
  }
  if (ctx->a11y_bridge != nullptr) {
    return true;
  }
  void* bridge = nullptr;
  if (!ctx->platform->a11y_attach(native_window, ctx, &bridge) || bridge == nullptr) {
    return false;
  }
  ctx->a11y_bridge = bridge;
  return true;
}

void A11yDetach(wy_context* ctx) {
  if (ctx == nullptr || ctx->a11y_bridge == nullptr) {
    return;
  }
  if (ctx->platform != nullptr) {
    ctx->platform->a11y_detach(ctx->a11y_bridge);
  }
  ctx->a11y_bridge = nullptr;
}

void A11ySync(wy_context* ctx) {
  if (ctx != nullptr && ctx->a11y_bridge != nullptr && ctx->platform != nullptr) {
    ctx->platform->a11y_sync(ctx->a11y_bridge);
  }
}

void A11yNotifyFocus(wy_context* ctx, wy_node node) {
  if (ctx != nullptr && ctx->a11y_bridge != nullptr && ctx->platform != nullptr) {
    ctx->platform->a11y_notify_focus(ctx->a11y_bridge, node);
  }
}

void A11yNotifyStructure(wy_context* ctx, wy_node node) {
  if (ctx != nullptr && ctx->a11y_bridge != nullptr && ctx->platform != nullptr) {
    ctx->platform->a11y_notify_structure(ctx->a11y_bridge, node);
  }
}

size_t A11ySnapshotSize(const A11ySnapshot& snapshot) { return snapshot.nodes.size(); }

const A11ySnapshotNode* A11ySnapshotAt(const A11ySnapshot& snapshot, size_t index) {
  return index < snapshot.nodes.size() ? &snapshot.nodes[index] : nullptr;
}

const A11ySnapshotNode* FindA11ySnapshotNode(const A11ySnapshot& snapshot, wy_node node) {
  const auto found = snapshot.index.find(node);
  if (found == snapshot.index.end() || found->second >= snapshot.nodes.size()) {
    return nullptr;
  }
  return &snapshot.nodes[found->second];
}

wy_node A11yNodeHandle(const A11ySnapshotNode& node) { return node.node; }
wy_node A11yNodeParent(const A11ySnapshotNode& node) { return node.parent; }
wy_node_kind A11yNodeKind(const A11ySnapshotNode& node) { return node.kind; }
int32_t A11yNodeRole(const A11ySnapshotNode& node) { return node.role; }
uint32_t A11yNodeFlags(const A11ySnapshotNode& node) { return node.flags; }
std::string_view A11yNodeName(const A11ySnapshotNode& node) { return node.name; }
std::string_view A11yNodeDescription(const A11ySnapshotNode& node) { return node.description; }
wy_rect A11yNodeBounds(const A11ySnapshotNode& node) { return node.bounds; }
float A11yNodeValue(const A11ySnapshotNode& node) { return node.value_now; }
float A11yNodeMinimum(const A11ySnapshotNode& node) { return node.value_min; }
float A11yNodeMaximum(const A11ySnapshotNode& node) { return node.value_max; }
bool A11yNodeEnabled(const A11ySnapshotNode& node) { return node.enabled; }
bool A11yNodeFocused(const A11ySnapshotNode& node) { return node.focused; }
bool A11yNodeFocusable(const A11ySnapshotNode& node) { return node.focusable; }
bool A11yNodeVisible(const A11ySnapshotNode& node) { return node.visible; }
size_t A11yNodeChildCount(const A11ySnapshotNode& node) { return node.children.size(); }

const A11ySnapshotNode* A11yNodeChild(const A11ySnapshot& snapshot, const A11ySnapshotNode& node,
                                      size_t index) {
  if (index >= node.children.size()) {
    return nullptr;
  }
  return FindA11ySnapshotNode(snapshot, node.children[index]);
}

}  // namespace wenyi
