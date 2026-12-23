// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Generic a11y relation properties, validation flags, auto-sync targets and
// dangling-reference cleanup. Relations live in cold NodeExtras storage so
// relation-free nodes keep their compact layout.

#include "core/component_runtime.h"

#include <algorithm>

namespace wenyi {
namespace {

bool RelationBoolValue(const wy_value& value, bool* out) {
  if (value.kind == WY_VALUE_BOOL) {
    *out = value.u64 != 0;
    return true;
  }
  if (value.kind == WY_VALUE_U64 && value.u64 <= 1) {
    *out = value.u64 != 0;
    return true;
  }
  if (value.kind == WY_VALUE_I64 && (value.i64 == 0 || value.i64 == 1)) {
    *out = value.i64 != 0;
    return true;
  }
  return false;
}

wy_status RelationError(wy_context* ctx, wy_status status, const char* message, int32_t code,
                        std::string_view operation) {
  SetStructuredError(ctx, status, message, WY_DOMAIN_COMPONENT, code, 2, operation);
  return status;
}

wy_node* RelationField(NodeA11yRelations& relations, uint32_t prop) {
  switch (prop) {
    case WY_PROP_A11Y_LABELLED_BY:
      return &relations.labelled_by;
    case WY_PROP_A11Y_DESCRIBED_BY:
      return &relations.described_by;
    case WY_PROP_A11Y_CONTROLS:
      return &relations.controls;
    case WY_PROP_A11Y_OWNS:
      return &relations.owns;
    case WY_PROP_A11Y_ACTIVE_DESCENDANT:
      return &relations.active_descendant;
    default:
      return nullptr;
  }
}

}  // namespace

wy_status SetA11yRelationProperty(wy_context* ctx, wy_node id, uint32_t prop, const wy_value& value,
                                  std::string_view operation) {
  Node* node = FindNode(ctx, id);
  if (node == nullptr) {
    return RelationError(ctx, WY_ERR_INVALID_HANDLE, "component handle is invalid", 2, operation);
  }
  if (prop < WY_PROP_A11Y_LABELLED_BY || prop > WY_PROP_A11Y_ACTIVE_DESCENDANT) {
    return RelationError(ctx, WY_ERR_INVALID_ARGUMENT, "a11y relation property is invalid", 27,
                         operation);
  }
  if (value.kind != WY_VALUE_HANDLE) {
    return RelationError(ctx, WY_ERR_INVALID_ARGUMENT, "a11y relation expects a handle", 18,
                         operation);
  }
  const wy_node target = value.handle;
  if (target == id) {
    return RelationError(ctx, WY_ERR_INVALID_ARGUMENT, "a11y relation cannot target self", 27,
                         operation);
  }
  if (target != 0) {
    if (FindNode(ctx, target) == nullptr || TypeFor(ctx, target) == 0 ||
        DataFor(ctx, target) == nullptr) {
      return RelationError(ctx, WY_ERR_INVALID_HANDLE, "a11y relation target is invalid", 23,
                           operation);
    }
    if (prop == WY_PROP_A11Y_ACTIVE_DESCENDANT && !IsDescendant(ctx, id, target)) {
      return RelationError(ctx, WY_ERR_INVALID_ARGUMENT,
                           "active_descendant must be a live descendant", 27, operation);
    }
  }
  try {
    NodeA11yRelations& relations = node->MutableA11yRelations();
    wy_node* field = RelationField(relations, prop);
    *field = target;
    if (prop == WY_PROP_A11Y_CONTROLS) {
      relations.controls_explicit = true;
      relations.controls_auto = false;
    }
  } catch (...) {
    return RelationError(ctx, WY_ERR_OUT_OF_MEMORY, "a11y relation allocation failed", 1,
                         operation);
  }
  if (target != 0 && ctx != nullptr && ctx->app.components != nullptr) {
    ctx->app.components->has_a11y_relations = true;
  }
  A11yNotifyStructure(ctx, id);
  return WY_OK;
}

wy_status SetInvalidProperty(wy_context* ctx, wy_node id, ComponentData& data,
                             const wy_value& value, std::string_view operation) {
  bool parsed = false;
  if (!RelationBoolValue(value, &parsed)) {
    return RelationError(ctx, WY_ERR_INVALID_ARGUMENT, "invalid expects bool", 10, operation);
  }
  if (data.invalid == parsed) {
    return WY_OK;
  }
  const wy_status prepared = PrepareComponentEventDispatch(ctx);
  if (prepared != WY_OK) {
    return prepared;
  }
  Node* node = FindNode(ctx, id);
  if (node == nullptr) {
    return RelationError(ctx, WY_ERR_INVALID_HANDLE, "component handle is invalid", 2, operation);
  }
  data.invalid = parsed;
  if (parsed) {
    node->a11y_flags |= static_cast<uint32_t>(WY_A11Y_INVALID);
  } else {
    node->a11y_flags &= ~static_cast<uint32_t>(WY_A11Y_INVALID);
  }
  ApplyStateStyle(ctx, id, data);
  wy_value payload = wy_value_bool(parsed ? 1 : 0);
  DispatchComponentEvent(ctx, id, WY_EVENT_INVALID_CHANGED, &payload, nullptr, nullptr, 0, 0);
  A11yNotifyStructure(ctx, id);
  return WY_OK;
}

wy_status SetRequiredProperty(wy_context* ctx, wy_node id, ComponentData& data,
                              const wy_value& value, std::string_view operation) {
  bool parsed = false;
  if (!RelationBoolValue(value, &parsed)) {
    return RelationError(ctx, WY_ERR_INVALID_ARGUMENT, "required expects bool", 10, operation);
  }
  if (data.required == parsed) {
    return WY_OK;
  }
  Node* node = FindNode(ctx, id);
  if (node == nullptr) {
    return RelationError(ctx, WY_ERR_INVALID_HANDLE, "component handle is invalid", 2, operation);
  }
  data.required = parsed;
  if (parsed) {
    node->a11y_flags |= static_cast<uint32_t>(WY_A11Y_REQUIRED);
  } else {
    node->a11y_flags &= ~static_cast<uint32_t>(WY_A11Y_REQUIRED);
  }
  A11yNotifyStructure(ctx, id);
  return WY_OK;
}

void FillA11yRelations(const wy_context* ctx, wy_node id, const ComponentData* data,
                       wy_a11y_relations* out) {
  (void)ctx;
  (void)data;
  if (out == nullptr) {
    return;
  }
  const Node* node = FindNode(ctx, id);
  const NodeA11yRelations* relations = node == nullptr ? nullptr : &node->A11yRelations();
  out->struct_size = WY_A11Y_RELATIONS_MIN_SIZE;
  out->flags = node == nullptr ? 0 : node->a11y_flags;
  out->labelled_by = relations == nullptr ? 0 : relations->labelled_by;
  out->described_by = relations == nullptr ? 0 : relations->described_by;
  out->controls = relations == nullptr ? 0 : relations->controls;
  out->owns = relations == nullptr ? 0 : relations->owns;
  out->active_descendant = relations == nullptr ? 0 : relations->active_descendant;
  out->required = (out->flags & static_cast<uint32_t>(WY_A11Y_REQUIRED)) != 0 ? 1u : 0u;
  out->invalid = (out->flags & static_cast<uint32_t>(WY_A11Y_INVALID)) != 0 ? 1u : 0u;
  for (uint64_t& reserved : out->reserved) {
    reserved = 0;
  }
}

void A11yHandleSubtreeDestroyed(wy_context* ctx, wy_node root) {
  if (ctx == nullptr || ctx->app.components == nullptr || root == 0 ||
      !ctx->app.components->has_a11y_relations) {
    return;
  }
  auto contains = [&](wy_node id) { return IsNodeInSubtree(ctx, id, root); };
  ctx->nodes.ForEach([&](const Node& node) {
    if (node.extras == nullptr || contains(node.id)) {
      return;
    }
    NodeA11yRelations& relations = node.extras->a11y_relations;
    bool changed = false;
    auto clear_if = [&](wy_node& field) {
      if (field != 0 && contains(field)) {
        field = 0;
        changed = true;
      }
    };
    clear_if(relations.labelled_by);
    clear_if(relations.described_by);
    if (relations.controls != 0 && contains(relations.controls)) {
      relations.controls = 0;
      relations.controls_auto = false;
      changed = true;
    }
    clear_if(relations.owns);
    clear_if(relations.active_descendant);
    if (changed) {
      A11yNotifyStructure(ctx, node.id);
    }
  });
}

void A11yHandleReparent(wy_context* ctx, wy_node moved) {
  (void)moved;
  if (ctx == nullptr || ctx->app.components == nullptr ||
      !ctx->app.components->has_a11y_relations) {
    return;
  }
  ctx->nodes.ForEach([&](const Node& node) {
    if (node.extras == nullptr) {
      return;
    }
    NodeA11yRelations& relations = node.extras->a11y_relations;
    if (relations.active_descendant == 0) {
      return;
    }
    if (relations.active_descendant == node.id ||
        !IsDescendant(ctx, node.id, relations.active_descendant)) {
      relations.active_descendant = 0;
      A11yNotifyStructure(ctx, node.id);
    }
  });
}

void SyncCompositeActiveDescendantHandle(wy_context* ctx, wy_node scope, wy_node active) {
  if (ctx == nullptr || scope == 0) {
    return;
  }
  Node* node = FindNode(ctx, scope);
  if (node == nullptr) {
    return;
  }
  if (node->A11yRelations().active_descendant == active) {
    return;
  }
  try {
    node->MutableA11yRelations().active_descendant = active;
  } catch (...) {
    SetStructuredError(ctx, WY_ERR_OUT_OF_MEMORY, "a11y relation allocation failed",
                       WY_DOMAIN_MEMORY, 1, 2, "composite.a11y");
    return;
  }
  if (active != 0 && ctx->app.components != nullptr) {
    ctx->app.components->has_a11y_relations = true;
  }
  A11yNotifyStructure(ctx, scope);
}

void SyncOverlayModalA11y(wy_context* ctx, wy_node id, const ComponentData& data) {
  Node* node = FindNode(ctx, id);
  if (node == nullptr) {
    return;
  }
  const bool modal = data.type_id == WY_TYPE_MODAL || (data.type_id == WY_TYPE_POPUP && data.modal);
  const uint32_t previous = node->a11y_flags;
  if (modal) {
    node->a11y_flags |= static_cast<uint32_t>(WY_A11Y_MODAL);
  } else {
    node->a11y_flags &= ~static_cast<uint32_t>(WY_A11Y_MODAL);
  }
  if (node->a11y_flags != previous) {
    A11yNotifyStructure(ctx, id);
  }
}

}  // namespace wenyi
