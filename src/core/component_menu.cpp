// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/internal.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "core/component_runtime.h"
#include "wenyi/wenyi_components.h"

namespace wenyi {
namespace {

constexpr float kMenuDefaultItemHeight = 26.0f;
constexpr float kMenuHorizontalPadding = 12.0f;
constexpr float kMenuVerticalPadding = 4.0f;
constexpr float kMenuMinWidth = 120.0f;
constexpr float kMenuSeparatorHeight = 9.0f;
constexpr uint32_t kMaxContextMenuItems = 1024;
constexpr wy_color kMenuBackground = {0xFF, 0xFF, 0xFF, 0xFF};
constexpr wy_color kMenuBorder = {0x8A, 0x8A, 0x8A, 0xFF};
constexpr wy_color kMenuHighlight = {0xE5, 0xE5, 0xE5, 0xFF};
constexpr wy_color kMenuInk = {0x00, 0x00, 0x00, 0xFF};
constexpr wy_color kMenuDisabledInk = {0xA0, 0xA0, 0xA0, 0xFF};

float MenuTextSize(const Node& menu) {
  return menu.text_style.size > 0.0f ? menu.text_style.size : 16.0f;
}

float MenuDefaultRowHeight(const ComponentData& data) {
  return data.item_height > 0.0 ? static_cast<float>(data.item_height) : kMenuDefaultItemHeight;
}

float MenuBorderHorizontal(const Node& menu) {
  return menu.style.border_width[3] + menu.style.border_width[1];
}

float MenuBorderVertical(const Node& menu) {
  return menu.style.border_width[0] + menu.style.border_width[2];
}

void DestroyMenuNodes(wy_context* ctx, ComponentData& data) {
  for (wy_node node : data.menu_item_nodes) {
    if (node != 0 && FindNode(ctx, node) != nullptr) {
      DestroyNode(ctx, node);
    }
  }
  data.menu_item_nodes.clear();
}

void CollectProviderMenuItems(wy_context* ctx, const ComponentData& data,
                              std::vector<MenuItemRecord>* out) {
  out->clear();
  if (!data.has_provider) {
    return;
  }
  uint32_t count = 0;
  if (data.provider.count == nullptr || data.provider.count(data.provider.user, &count) != WY_OK) {
    return;
  }
  count = std::min(count, kMaxContextMenuItems);
  out->reserve(count);
  for (uint32_t index = 0; index < count; ++index) {
    MenuItemRecord record;
    if (data.provider.item != nullptr) {
      wy_data_item item = {};
      item.struct_size = WY_DATA_ITEM_MIN_SIZE;
      if (data.provider.item(data.provider.user, index, &item) == WY_OK) {
        record.flags = item.flags;
        if (item.text.data != nullptr && item.text.len != 0) {
          record.label.assign(item.text.data, item.text.len);
        }
        if (item.a11y_name.data != nullptr && item.a11y_name.len != 0) {
          record.a11y_name.assign(item.a11y_name.data, item.a11y_name.len);
        }
      }
    } else if (data.provider.text != nullptr) {
      wy_str text = {};
      if (data.provider.text(data.provider.user, index, &text) == WY_OK && text.data != nullptr &&
          text.len != 0) {
        record.label.assign(text.data, text.len);
      }
    }
    out->push_back(std::move(record));
  }
  (void)ctx;
}

void ApplyItemVisual(wy_context* ctx, wy_node node_id, const Node& menu, const ComponentData& data,
                     const MenuItemRecord& item, uint32_t index) {
  Node* node = FindNode(ctx, node_id);
  if (node == nullptr) {
    return;
  }
  const bool disabled = (item.flags & WY_DATA_ITEM_FLAG_DISABLED) != 0;
  const bool separator = (item.flags & WY_DATA_ITEM_FLAG_SEPARATOR) != 0;
  const bool selected =
      !disabled && !separator && static_cast<int32_t>(index) == data.selected_index;
  const float row_height = separator ? kMenuSeparatorHeight : MenuDefaultRowHeight(data);
  node->style.background = selected ? kMenuHighlight : wy_color{0, 0, 0, 0};
  node->style.padding[3] = kMenuHorizontalPadding;
  node->style.padding[1] = kMenuHorizontalPadding;
  node->style.padding[0] = 0.0f;
  node->style.padding[2] = 0.0f;
  wenyi::CopyNodeTextStyle(*node, menu);
  node->text_style.size = MenuTextSize(menu);
  node->text_style.line_height = row_height;
  node->text_style.color = disabled
                               ? kMenuDisabledInk
                               : (menu.text_style.color.a != 0 ? menu.text_style.color : kMenuInk);
  uint32_t flags = 0;
  if (disabled) {
    flags |= WY_A11Y_DISABLED;
  }
  if (selected) {
    flags |= WY_A11Y_SELECTED;
  }
  if (separator) {
    node->a11y_role = WY_A11Y_ROLE_NONE;
  } else {
    node->a11y_role = static_cast<int32_t>(WY_A11Y_ROLE_MENU_ITEM);
  }
  node->a11y_flags = flags;
  node->a11y_value_now = static_cast<float>(index);
  RefreshPaintFlags(*node);
  MarkPaintDirty(ctx, node_id);
}

void ShiftMenuLayout(wy_context* ctx, wy_node id, float dx, float dy) {
  Node* node = FindNode(ctx, id);
  if (node == nullptr) {
    return;
  }
  if (dx != 0.0f) {
    node->layout.x += dx;
  }
  if (dy != 0.0f) {
    node->layout.y += dy;
  }
  for (wy_node child : node->children) {
    ShiftMenuLayout(ctx, child, dx, dy);
  }
}

void DispatchMenuEvent(wy_context* ctx, wy_node menu, uint32_t event_id, const wy_value* payload) {
  DispatchComponentEvent(ctx, menu, event_id, payload, nullptr, nullptr, 0, 0);
}

}  // namespace

bool IsContextMenuNode(wy_context* ctx, wy_node id) {
  const ComponentData* data = DataFor(ctx, id);
  return data != nullptr && data->type_id == WY_TYPE_CONTEXT_MENU && FindNode(ctx, id) != nullptr;
}

void SyncContextMenuSelectionVisuals(wy_context* ctx, wy_node menu) {
  Node* menu_node = FindNode(ctx, menu);
  ComponentData* data = DataFor(ctx, menu);
  if (menu_node == nullptr || data == nullptr || data->type_id != WY_TYPE_CONTEXT_MENU) {
    return;
  }
  for (size_t index = 0; index < data->menu_item_nodes.size(); ++index) {
    const wy_node node_id = data->menu_item_nodes[index];
    Node* node = FindNode(ctx, node_id);
    if (node == nullptr) {
      continue;
    }
    const bool separator = index < data->menu_items.size() &&
                           (data->menu_items[index].flags & WY_DATA_ITEM_FLAG_SEPARATOR) != 0;
    const bool disabled = index < data->menu_items.size() &&
                          (data->menu_items[index].flags & WY_DATA_ITEM_FLAG_DISABLED) != 0;
    const bool selected =
        !separator && !disabled && static_cast<int32_t>(index) == data->selected_index;
    const wy_color background = selected ? kMenuHighlight : wy_color{0, 0, 0, 0};
    const bool background_changed =
        node->style.background.r != background.r || node->style.background.g != background.g ||
        node->style.background.b != background.b || node->style.background.a != background.a;
    if (background_changed) {
      node->style.background = background;
      RefreshPaintFlags(*node);
      MarkPaintDirty(ctx, node_id);
    }
    uint32_t flags = 0;
    if (disabled) {
      flags |= WY_A11Y_DISABLED;
    }
    if (selected) {
      flags |= WY_A11Y_SELECTED;
    }
    if (node->a11y_flags != flags) {
      node->a11y_flags = flags;
    }
  }
  MarkPaintDirty(ctx, menu);
}

void SyncContextMenuStyle(wy_context* ctx, wy_node menu) {
  Node* menu_node = FindNode(ctx, menu);
  ComponentData* data = DataFor(ctx, menu);
  if (menu_node == nullptr || data == nullptr || data->type_id != WY_TYPE_CONTEXT_MENU) {
    return;
  }
  for (size_t index = 0; index < data->menu_item_nodes.size(); ++index) {
    if (index >= data->menu_items.size()) {
      break;
    }
    ApplyItemVisual(ctx, data->menu_item_nodes[index], *menu_node, *data, data->menu_items[index],
                    static_cast<uint32_t>(index));
  }
  MarkPaintDirty(ctx, menu);
}

void RefreshContextMenu(wy_context* ctx, wy_node menu) {
  Node* node = FindNode(ctx, menu);
  ComponentData* data = DataFor(ctx, menu);
  if (node == nullptr || data == nullptr || data->type_id != WY_TYPE_CONTEXT_MENU) {
    return;
  }
  if (data->has_provider) {
    try {
      CollectProviderMenuItems(ctx, *data, &data->menu_items);
    } catch (...) {
      data->menu_items.clear();
    }
  }
  if (data->menu_items.size() > kMaxContextMenuItems) {
    data->menu_items.resize(kMaxContextMenuItems);
  }
  data->item_count = static_cast<int64_t>(data->menu_items.size());
  if (data->selected_index >= data->item_count) {
    data->selected_index = -1;
  }

  const float style_padding_x = node->style.padding[3] + node->style.padding[1];
  const float style_padding_y = node->style.padding[0] + node->style.padding[2];
  const float base_row_height = MenuDefaultRowHeight(*data);
  float max_label_width = 0.0f;
  for (const MenuItemRecord& item : data->menu_items) {
    if ((item.flags & WY_DATA_ITEM_FLAG_SEPARATOR) != 0) {
      continue;
    }
    float width = 0.0f;
    wy_text_style measure_style = wenyi::ToPublicTextStyle(*node);
    measure_style.size = MenuTextSize(*node);
    if (!item.label.empty()) {
      wy_text_metrics metrics = {};
      metrics.struct_size = WY_TEXT_METRICS_MIN_SIZE;
      if (wy_text_measure(ctx, item.label.data(), static_cast<uint32_t>(item.label.size()),
                          &measure_style, 0.0f, 0, &metrics) == WY_OK) {
        width = metrics.width;
      } else {
        width = static_cast<float>(item.label.size()) * measure_style.size * 0.6f;
      }
    }
    max_label_width = std::max(max_label_width, width);
  }
  const float content_width =
      std::max(kMenuMinWidth, max_label_width + 2.0f * kMenuHorizontalPadding);
  float content_height = 0.0f;
  for (const MenuItemRecord& item : data->menu_items) {
    content_height +=
        (item.flags & WY_DATA_ITEM_FLAG_SEPARATOR) != 0 ? kMenuSeparatorHeight : base_row_height;
  }
  data->menu_width = content_width + style_padding_x + MenuBorderHorizontal(*node);
  data->menu_height = content_height + style_padding_y + MenuBorderVertical(*node);
  // The item nodes use the menu padding box; IntrinsicStyle defaults padding to
  // kMenuVerticalPadding on first apply. Keep the measured size consistent with
  // those defaults before the style has been materialized.
  if (!data->has_explicit_style && !data->padding_set && style_padding_x == 0.0f &&
      style_padding_y == 0.0f) {
    data->menu_width += 2.0f * kMenuVerticalPadding;
    data->menu_height += 2.0f * kMenuVerticalPadding;
  }

  DestroyMenuNodes(ctx, *data);
  float cursor_y = 0.0f;
  const float item_width = std::max(0.0f, content_width);
  for (size_t index = 0; index < data->menu_items.size(); ++index) {
    const MenuItemRecord& item = data->menu_items[index];
    const bool separator = (item.flags & WY_DATA_ITEM_FLAG_SEPARATOR) != 0;
    const float row_height = separator ? kMenuSeparatorHeight : base_row_height;
    wy_style item_style = {};
    wy_style_init(&item_style, sizeof(item_style));
    item_style.display = WY_DISPLAY_BLOCK;
    item_style.position = WY_POSITION_ABSOLUTE;
    item_style.left.kind = WY_LENGTH_PX;
    item_style.left.value = 0.0f;
    item_style.top.kind = WY_LENGTH_PX;
    item_style.top.value = cursor_y;
    item_style.width.kind = WY_LENGTH_PX;
    item_style.width.value = item_width;
    item_style.height.kind = WY_LENGTH_PX;
    item_style.height.value = row_height;
    item_style.flex_shrink = 0.0f;
    const wy_node item_node = CreateNode(ctx, menu, WY_NODE_TEXT, &item_style);
    if (item_node == 0) {
      break;
    }
    if (Node* created = FindNode(ctx, item_node); created != nullptr) {
      created->text = item.label;
      if (separator) {
        wenyi::CopyNodeTextStyle(*created, *node);
        created->a11y_role = WY_A11Y_ROLE_NONE;
        created->a11y_flags = WY_A11Y_HIDDEN;
      } else {
        ApplyItemVisual(ctx, item_node, *node, *data, item, static_cast<uint32_t>(index));
        created->MutableA11yName() = item.a11y_name.empty() ? item.label : item.a11y_name;
      }
    }
    data->menu_item_nodes.push_back(item_node);
    cursor_y += row_height;
  }
  SyncContextMenuSelectionVisuals(ctx, menu);
  MarkDirty(ctx, menu);
  InvalidateLayout(ctx);
}

int32_t ContextMenuItemAtPoint(wy_context* ctx, wy_node menu, float x, float y) {
  Node* node = FindNode(ctx, menu);
  ComponentData* data = DataFor(ctx, menu);
  if (node == nullptr || data == nullptr || data->type_id != WY_TYPE_CONTEXT_MENU) {
    return -1;
  }
  float local_x = 0.0f;
  float local_y = 0.0f;
  if (!MapScenePointToNodeLayout(ctx, *node, x, y, &local_x, &local_y)) {
    return -1;
  }
  const float content_x = node->layout.x + node->style.border_width[3] + node->style.padding[3];
  const float content_y = node->layout.y + node->style.border_width[0] + node->style.padding[0];
  const float content_w = std::max(0.0f, data->menu_width - MenuBorderHorizontal(*node) -
                                             node->style.padding[3] - node->style.padding[1]);
  if (local_x < content_x || local_x > content_x + content_w || local_y < content_y) {
    return -1;
  }
  const float base_row_height = MenuDefaultRowHeight(*data);
  float cursor = content_y;
  for (size_t index = 0; index < data->menu_items.size(); ++index) {
    const MenuItemRecord& item = data->menu_items[index];
    const bool separator = (item.flags & WY_DATA_ITEM_FLAG_SEPARATOR) != 0;
    const float row_height = separator ? kMenuSeparatorHeight : base_row_height;
    if (local_y >= cursor && local_y < cursor + row_height) {
      if (separator || (item.flags & WY_DATA_ITEM_FLAG_DISABLED) != 0) {
        return -1;
      }
      return static_cast<int32_t>(index);
    }
    cursor += row_height;
  }
  return -1;
}

void SetContextMenuSelection(wy_context* ctx, wy_node menu, int32_t index) {
  ComponentData* data = DataFor(ctx, menu);
  if (data == nullptr || data->type_id != WY_TYPE_CONTEXT_MENU) {
    return;
  }
  if (index < -1 || index >= static_cast<int32_t>(data->menu_items.size())) {
    index = -1;
  }
  if (index >= 0) {
    const MenuItemRecord& item = data->menu_items[static_cast<size_t>(index)];
    if ((item.flags & (WY_DATA_ITEM_FLAG_DISABLED | WY_DATA_ITEM_FLAG_SEPARATOR)) != 0) {
      index = -1;
    }
  }
  if (data->selected_index == index) {
    return;
  }
  data->selected_index = index;
  SyncContextMenuSelectionVisuals(ctx, menu);
}

wy_node FrameworkTextContextMenu(wy_context* ctx, wy_node scene_root) {
  const Node* root = FindNode(ctx, scene_root);
  if (root == nullptr) {
    return 0;
  }
  for (wy_node child : root->children) {
    ComponentData* data = DataFor(ctx, child);
    if (data != nullptr && data->type_id == WY_TYPE_CONTEXT_MENU && data->menu_default_text) {
      return child;
    }
  }
  return 0;
}

bool OpenContextMenuAt(wy_context* ctx, wy_node menu, float x, float y, wy_node return_focus) {
  Node* node = FindNode(ctx, menu);
  ComponentData* data = DataFor(ctx, menu);
  if (node == nullptr || data == nullptr || data->type_id != WY_TYPE_CONTEXT_MENU ||
      !std::isfinite(x) || !std::isfinite(y)) {
    return false;
  }
  ComponentRuntime& runtime = Runtime(ctx);
  if (runtime.context_menu != 0 && runtime.context_menu != menu) {
    CloseContextMenu(ctx, runtime.context_menu, false, true);
  }
  RefreshContextMenu(ctx, menu);
  data->menu_x = x;
  data->menu_y = y;
  data->open = true;
  data->return_focus = return_focus;
  data->selected_index = -1;
  data->tick_accum_ms = 0.0;
  runtime.context_menu = menu;
  runtime.context_menu_pressed_item = -1;
  runtime.context_menu_pointer_id = -1;
  ApplyStateStyle(ctx, menu, *data);
  MarkDirty(ctx, menu);
  InvalidateLayout(ctx);
  FocusNode(ctx, menu);
  DispatchMenuEvent(ctx, menu, WY_EVENT_OPENED, nullptr);
  DispatchMenuEvent(ctx, menu, WY_EVENT_SHOWN, nullptr);
  A11yNotifyStructure(ctx, menu);
  InvalidateLayout(ctx);
  return true;
}

void CloseContextMenu(wy_context* ctx, wy_node menu, bool restore_focus, bool dismissed) {
  Node* node = FindNode(ctx, menu);
  ComponentData* data = DataFor(ctx, menu);
  if (node == nullptr || data == nullptr || data->type_id != WY_TYPE_CONTEXT_MENU) {
    ComponentRuntime& runtime = Runtime(ctx);
    if (runtime.context_menu == menu) {
      runtime.context_menu = 0;
      runtime.context_menu_pressed_item = -1;
      runtime.context_menu_pointer_id = -1;
    }
    return;
  }
  const bool was_open = data->open;
  ComponentRuntime& runtime = Runtime(ctx);
  if (runtime.context_menu == menu) {
    runtime.context_menu = 0;
    runtime.context_menu_pressed_item = -1;
    runtime.context_menu_pointer_id = -1;
  }
  if (!was_open) {
    return;
  }
  const wy_node focus_target = data->return_focus;
  data->open = false;
  data->selected_index = -1;
  data->return_focus = 0;
  if (data->menu_default_text) {
    data->menu_target = 0;
  }
  ApplyStateStyle(ctx, menu, *data);
  MarkDirty(ctx, menu);
  InvalidateLayout(ctx);
  if (dismissed) {
    DispatchMenuEvent(ctx, menu, WY_EVENT_DISMISSED, nullptr);
  }
  DispatchMenuEvent(ctx, menu, WY_EVENT_CLOSED, nullptr);
  DispatchMenuEvent(ctx, menu, WY_EVENT_HIDDEN, nullptr);
  A11yNotifyStructure(ctx, menu);
  if (restore_focus) {
    Node* target_node = focus_target != 0 ? FindNode(ctx, focus_target) : nullptr;
    const bool focusable = target_node != nullptr && target_node->enabled && target_node->visible &&
                           (target_node->a11y_flags & WY_A11Y_FOCUSABLE) != 0;
    FocusNode(ctx, focusable ? focus_target : 0);
  }
}

bool ActivateContextMenuItem(wy_context* ctx, wy_node menu, uint32_t index) {
  const ComponentData* data = DataFor(ctx, menu);
  if (data == nullptr || data->type_id != WY_TYPE_CONTEXT_MENU) {
    return false;
  }
  if (index >= data->menu_items.size()) {
    return false;
  }
  const MenuItemRecord item = data->menu_items[index];
  if ((item.flags & (WY_DATA_ITEM_FLAG_DISABLED | WY_DATA_ITEM_FLAG_SEPARATOR)) != 0) {
    return false;
  }
  const bool default_menu = data->menu_default_text;
  const wy_node target = data->menu_target;
  wy_value payload = {};
  payload.struct_size = WY_VALUE_MIN_SIZE;
  payload.kind = WY_VALUE_I64;
  payload.i64 = static_cast<int64_t>(index);
  if (default_menu && item.action != kMenuItemActionNone) {
    const ComponentData* target_data = DataFor(ctx, target);
    if (target_data != nullptr) {
      if (item.action == kMenuItemActionCut) {
        (void)wy_component_invoke(ctx, target, WY_ACTION_CUT, nullptr, 0, nullptr);
      } else if (item.action == kMenuItemActionCopy) {
        (void)wy_component_invoke(ctx, target, WY_ACTION_COPY, nullptr, 0, nullptr);
      } else if (item.action == kMenuItemActionPaste) {
        (void)wy_component_invoke(ctx, target, WY_ACTION_PASTE, nullptr, 0, nullptr);
      } else if (item.action == kMenuItemActionSelectAll) {
        const int64_t size = static_cast<int64_t>(target_data->text.size());
        wy_value args[2] = {wy_value_i64(0), wy_value_i64(size)};
        (void)wy_component_invoke(ctx, target, WY_ACTION_SET_SELECTION, args, 2, nullptr);
      }
    }
  }
  DispatchMenuEvent(ctx, menu, WY_EVENT_ITEM_ACTIVATED, &payload);
  DispatchMenuEvent(ctx, menu, WY_EVENT_ITEM_SELECTED, &payload);
  CloseContextMenu(ctx, menu, true, false);
  return true;
}

bool ActivateContextMenuSelection(wy_context* ctx, wy_node menu) {
  ComponentData* data = DataFor(ctx, menu);
  if (data == nullptr || data->type_id != WY_TYPE_CONTEXT_MENU || data->selected_index < 0) {
    return false;
  }
  return ActivateContextMenuItem(ctx, menu, static_cast<uint32_t>(data->selected_index));
}

void PlaceContextMenu(wy_context* ctx, Node& node, const ComponentData& data,
                      const wy_rect& viewport) {
  if (data.type_id != WY_TYPE_CONTEXT_MENU || !data.open || !node.visible ||
      node.style.display == WY_DISPLAY_NONE) {
    return;
  }
  float desired_x = node.layout.x;
  float desired_y = node.layout.y;
  if (viewport.w > 0.0f) {
    desired_x =
        std::clamp(desired_x, viewport.x, viewport.x + std::max(0.0f, viewport.w - node.layout.w));
  }
  if (viewport.h > 0.0f) {
    desired_y =
        std::clamp(desired_y, viewport.y, viewport.y + std::max(0.0f, viewport.h - node.layout.h));
  }
  const float dx = desired_x - node.layout.x;
  const float dy = desired_y - node.layout.y;
  if (std::fabs(dx) > 1.0e-4f || std::fabs(dy) > 1.0e-4f) {
    ShiftMenuLayout(ctx, node.id, dx, dy);
  }
}

bool OpenDefaultTextContextMenu(wy_context* ctx, wy_node target, float x, float y) {
  Node* target_node = FindNode(ctx, target);
  ComponentData* target_data = DataFor(ctx, target);
  if (target_node == nullptr || target_data == nullptr || !target_node->enabled) {
    return false;
  }
  const bool editor =
      target_data->type_id == WY_TYPE_INPUT || target_data->type_id == WY_TYPE_TEXT_AREA;
  const bool selectable_text = target_data->type_id == WY_TYPE_TEXT && target_data->selectable;
  if (!editor && !selectable_text) {
    return false;
  }
  const wy_node scene_root = SceneRoot(ctx);
  wy_node menu = FrameworkTextContextMenu(ctx, scene_root);
  if (menu == 0) {
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_CONTEXT_MENU;
    desc.parent = scene_root;
    const char* debug_name = "wenyi.context_menu";
    desc.debug_name.data = debug_name;
    desc.debug_name.len = static_cast<uint32_t>(std::char_traits<char>::length(debug_name));
    desc.debug_name.flags = WY_STR_STATIC;
    const char* a11y_name = "Context menu";
    desc.a11y_name.data = a11y_name;
    desc.a11y_name.len = static_cast<uint32_t>(std::char_traits<char>::length(a11y_name));
    desc.a11y_name.flags = WY_STR_STATIC;
    desc.a11y_role = WY_A11Y_ROLE_MENU;
    desc.a11y_flags = WY_A11Y_FOCUSABLE;
    if (wy_component_create(ctx, &desc, &menu) != WY_OK || menu == 0) {
      return false;
    }
  }
  ComponentData* menu_data = DataFor(ctx, menu);
  if (menu_data == nullptr) {
    return false;
  }
  menu_data->menu_default_text = true;
  menu_data->menu_target = target;
  menu_data->has_provider = false;
  menu_data->provider = {};
  menu_data->text_provider = nullptr;
  menu_data->menu_items.clear();
  const bool editable = editor && !target_data->read_only;
  const bool secure = editor && target_data->secure;
  const size_t text_size = target_data->text.size();
  const int32_t start =
      std::clamp<int32_t>(target_data->selection_start, 0, static_cast<int32_t>(text_size));
  const int32_t end =
      std::clamp<int32_t>(target_data->selection_end, 0, static_cast<int32_t>(text_size));
  const bool has_selection = start < end;
  auto add_item = [&](const char* label, uint32_t action, bool enabled) {
    MenuItemRecord record;
    record.label = label;
    record.action = action;
    record.flags = enabled ? 0u : static_cast<uint32_t>(WY_DATA_ITEM_FLAG_DISABLED);
    menu_data->menu_items.push_back(std::move(record));
  };
  add_item("Cut", kMenuItemActionCut, editable && !secure && has_selection);
  add_item("Copy", kMenuItemActionCopy, !secure && has_selection);
  add_item("Paste", kMenuItemActionPaste, editable);
  add_item("Select All", kMenuItemActionSelectAll, text_size != 0);
  return OpenContextMenuAt(ctx, menu, x, y, target);
}

wy_node ActiveContextMenu(wy_context* ctx) {
  ComponentRuntime& runtime = Runtime(ctx);
  if (runtime.context_menu == 0) {
    return 0;
  }
  const ComponentData* data = DataFor(ctx, runtime.context_menu);
  if (data == nullptr || data->type_id != WY_TYPE_CONTEXT_MENU || !data->open ||
      FindNode(ctx, runtime.context_menu) == nullptr) {
    runtime.context_menu = 0;
    runtime.context_menu_pressed_item = -1;
    runtime.context_menu_pointer_id = -1;
    return 0;
  }
  return runtime.context_menu;
}

}  // namespace wenyi
