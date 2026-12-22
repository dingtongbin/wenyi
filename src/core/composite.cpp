// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// FocusScope composite/roving-focus/selection mechanism. The item universe is
// the FocusScope's registered focusables or focusable descendants; active and
// selected state are keyed so retention survives item reparent/destroy/recycle.
#include "core/component_runtime.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/internal.h"
#include "wenyi/wenyi_components.h"

namespace wenyi {
namespace {

constexpr double kCompositeTypeaheadTimeoutSeconds = 0.5;
constexpr size_t kMaxCompositeTypeaheadBytes = 256;

bool ReadCompositeInteger(const wy_value& value, int64_t* out) {
  if (out == nullptr) {
    return false;
  }
  switch (value.kind) {
    case WY_VALUE_I64:
      *out = value.i64;
      return true;
    case WY_VALUE_U64:
      if (value.u64 > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        return false;
      }
      *out = static_cast<int64_t>(value.u64);
      return true;
    case WY_VALUE_F64:
      if (!std::isfinite(value.f64) || value.f64 != std::floor(value.f64) ||
          value.f64 < -9223372036854775808.0 || value.f64 >= 9223372036854775808.0) {
        return false;
      }
      *out = static_cast<int64_t>(value.f64);
      return true;
    case WY_VALUE_DURATION_MS:
    case WY_VALUE_INDEX:
      *out = value.i64;
      return true;
    default:
      return false;
  }
}

bool ReadCompositeBool(const wy_value& value, bool* out) {
  if (out == nullptr) {
    return false;
  }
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

bool ReadCompositeU64(const wy_value& value, uint64_t* out) {
  if (out == nullptr) {
    return false;
  }
  switch (value.kind) {
    case WY_VALUE_U64:
      *out = value.u64;
      return true;
    case WY_VALUE_I64:
      if (value.i64 < 0) {
        return false;
      }
      *out = static_cast<uint64_t>(value.i64);
      return true;
    case WY_VALUE_F64: {
      if (!std::isfinite(value.f64) || value.f64 < 0.0 || value.f64 != std::floor(value.f64) ||
          value.f64 >= 18446744073709551616.0) {
        return false;
      }
      *out = static_cast<uint64_t>(value.f64);
      return true;
    }
    case WY_VALUE_DURATION_MS:
    case WY_VALUE_INDEX:
      if (value.i64 < 0) {
        return false;
      }
      *out = static_cast<uint64_t>(value.i64);
      return true;
    default:
      return false;
  }
}

int32_t ClampEventIndex(int64_t index) {
  if (index < static_cast<int64_t>(std::numeric_limits<int32_t>::min())) {
    return std::numeric_limits<int32_t>::min();
  }
  if (index > static_cast<int64_t>(std::numeric_limits<int32_t>::max())) {
    return std::numeric_limits<int32_t>::max();
  }
  return static_cast<int32_t>(index);
}

uint64_t EffectiveKey(wy_context* ctx, wy_node item) {
  const ComponentData* data = DataFor(ctx, item);
  if (data != nullptr) {
    if (data->composite_item_key != 0) {
      return data->composite_item_key;
    }
    if (data->stable_id != 0) {
      return data->stable_id;
    }
  }
  return static_cast<uint64_t>(item);
}

void CollectCompositeItems(wy_context* ctx, wy_node scope, wy_node id, std::vector<wy_node>* out,
                           int depth) {
  if (out == nullptr || id == 0 || depth > 4096) {
    return;
  }
  const Node* node = FindNode(ctx, id);
  if (node == nullptr) {
    return;
  }
  if (id != scope && (node->a11y_flags & WY_A11Y_FOCUSABLE) != 0) {
    out->push_back(id);
  }
  for (wy_node child : node->children) {
    CollectCompositeItems(ctx, scope, child, out, depth + 1);
  }
}

void RefreshItems(wy_context* ctx, wy_node scope, ComponentData& data) {
  data.composite_items.clear();
  if (!data.focusables.empty()) {
    for (wy_node handle : data.focusables) {
      if (handle == 0 || handle == scope) {
        continue;
      }
      if (FindNode(ctx, handle) != nullptr) {
        data.composite_items.push_back(handle);
      }
    }
    return;
  }
  const Node* scope_node = FindNode(ctx, scope);
  if (scope_node == nullptr) {
    return;
  }
  for (wy_node child : scope_node->children) {
    CollectCompositeItems(ctx, scope, child, &data.composite_items, 1);
  }
}

bool ItemHidden(wy_context* ctx, wy_node scope, wy_node item) {
  wy_node cursor = item;
  for (int depth = 0; cursor != 0 && depth < 4096; ++depth) {
    const Node* node = FindNode(ctx, cursor);
    if (node == nullptr || !node->visible || node->style.display == WY_DISPLAY_NONE ||
        (node->a11y_flags & WY_A11Y_HIDDEN) != 0) {
      return true;
    }
    if (cursor == scope) {
      break;
    }
    const wy_node parent = node->parent;
    if (parent == 0) {
      break;
    }
    cursor = parent;
  }
  return false;
}

bool ItemDisabled(wy_context* ctx, wy_node item) {
  const Node* node = FindNode(ctx, item);
  if (node == nullptr) {
    return true;
  }
  return !node->enabled || (node->a11y_flags & WY_A11Y_DISABLED) != 0;
}

bool ItemNavigable(wy_context* ctx, wy_node scope, wy_node item) {
  const Node* node = FindNode(ctx, item);
  if (node == nullptr) {
    return false;
  }
  return !ItemDisabled(ctx, item) && !ItemHidden(ctx, scope, item);
}

int64_t ActiveIndexInItems(wy_context* ctx, const ComponentData& data) {
  if (data.composite_active_key == 0) {
    return -1;
  }
  for (size_t index = 0; index < data.composite_items.size(); ++index) {
    if (EffectiveKey(ctx, data.composite_items[index]) == data.composite_active_key) {
      return static_cast<int64_t>(index);
    }
  }
  return -1;
}

int64_t FirstIndexForKey(wy_context* ctx, const ComponentData& data, uint64_t key) {
  if (key == 0) {
    return -1;
  }
  for (size_t index = 0; index < data.composite_items.size(); ++index) {
    if (EffectiveKey(ctx, data.composite_items[index]) == key) {
      return static_cast<int64_t>(index);
    }
  }
  return -1;
}

int64_t AnchorIndexInItems(wy_context* ctx, const ComponentData& data) {
  if (!data.composite_has_anchor || data.composite_anchor_key == 0) {
    return -1;
  }
  return FirstIndexForKey(ctx, data, data.composite_anchor_key);
}

int64_t FocusIndexInItems(wy_context* ctx, const ComponentData& data) {
  if (ctx == nullptr || ctx->focused == 0) {
    return -1;
  }
  for (size_t index = 0; index < data.composite_items.size(); ++index) {
    if (data.composite_items[index] == ctx->focused) {
      return static_cast<int64_t>(index);
    }
  }
  for (size_t index = 0; index < data.composite_items.size(); ++index) {
    if (IsDescendant(ctx, data.composite_items[index], ctx->focused)) {
      return static_cast<int64_t>(index);
    }
  }
  return -1;
}

bool SelectedContains(const ComponentData& data, uint64_t key) {
  return std::binary_search(data.composite_selected_keys.begin(),
                            data.composite_selected_keys.end(), key);
}

void SelectedInsert(ComponentData& data, uint64_t key) {
  auto it = std::lower_bound(data.composite_selected_keys.begin(),
                             data.composite_selected_keys.end(), key);
  if (it == data.composite_selected_keys.end() || *it != key) {
    data.composite_selected_keys.insert(it, key);
  }
}

void SelectedErase(ComponentData& data, uint64_t key) {
  auto it = std::lower_bound(data.composite_selected_keys.begin(),
                             data.composite_selected_keys.end(), key);
  if (it != data.composite_selected_keys.end() && *it == key) {
    data.composite_selected_keys.erase(it);
  }
}

struct PrimaryKeySet {
  std::vector<uint64_t> keys;
  std::vector<uint8_t> used;

  void Prepare(size_t expected) {
    size_t capacity = 16;
    while (capacity < expected * 2 + 1) {
      capacity <<= 1;
    }
    if (keys.size() < capacity) {
      keys.assign(capacity, 0);
      used.assign(capacity, 0);
    } else {
      std::fill(used.begin(), used.end(), 0);
    }
  }

  bool First(uint64_t key) {
    const size_t mask = used.size() - 1;
    size_t slot = Hash(key) & mask;
    while (used[slot] != 0) {
      if (keys[slot] == key) {
        return false;
      }
      slot = (slot + 1) & mask;
    }
    used[slot] = 1;
    keys[slot] = key;
    return true;
  }

  static size_t Hash(uint64_t value) {
    value ^= value >> 33;
    value *= UINT64_C(0xFF51AFD7ED558CCD);
    value ^= value >> 33;
    value *= UINT64_C(0xC4CEB9FE1A85EC53);
    value ^= value >> 33;
    return static_cast<size_t>(value);
  }
};

int64_t SelectedCount(wy_context* ctx, const ComponentData& data) {
  if (data.composite_selected_keys.empty()) {
    return 0;
  }
  thread_local PrimaryKeySet primary;
  primary.Prepare(data.composite_selected_keys.size());
  int64_t count = 0;
  for (wy_node item : data.composite_items) {
    const uint64_t key = EffectiveKey(ctx, item);
    if (SelectedContains(data, key) && primary.First(key)) {
      ++count;
    }
  }
  return count;
}

bool ItemIsPrimarySelected(wy_context* ctx, const ComponentData& data, size_t index, uint64_t key) {
  if (!SelectedContains(data, key)) {
    return false;
  }
  for (size_t current = 0; current <= index; ++current) {
    if (EffectiveKey(ctx, data.composite_items[current]) == key) {
      return current == index;
    }
  }
  return false;
}

void DispatchActiveChanged(wy_context* ctx, wy_node scope, int64_t new_index, int64_t old_index) {
  wy_value payload = wy_value_i64(new_index);
  DispatchComponentEvent(ctx, scope, WY_EVENT_COMPOSITE_ACTIVE_CHANGED, &payload, nullptr, nullptr,
                         ClampEventIndex(old_index), 0);
}

void DispatchSelectionChanged(wy_context* ctx, wy_node scope, int64_t selected_count,
                              int64_t changed_index) {
  wy_value payload = wy_value_i64(selected_count);
  DispatchComponentEvent(ctx, scope, WY_EVENT_COMPOSITE_SELECTION_CHANGED, &payload, nullptr,
                         nullptr, ClampEventIndex(changed_index), 0);
}

void ClearTypeahead(ComponentData& data) {
  data.composite_typeahead_text.clear();
  data.composite_typeahead_timestamp = 0.0;
}

unsigned char AsciiLowerByte(unsigned char value) {
  return (value >= 'A' && value <= 'Z') ? static_cast<unsigned char>(value - 'A' + 'a') : value;
}

bool StartsWithCaseInsensitive(std::string_view candidate, std::string_view prefix) {
  if (candidate.size() < prefix.size()) {
    return false;
  }
  for (size_t index = 0; index < prefix.size(); ++index) {
    if (AsciiLowerByte(static_cast<unsigned char>(candidate[index])) !=
        AsciiLowerByte(static_cast<unsigned char>(prefix[index]))) {
      return false;
    }
  }
  return true;
}

bool IsPrintableCodepoint(int32_t key) {
  if (key < 32 || key == 127 || key > 0x10FFFF) {
    return false;
  }
  if (key >= 0xD800 && key <= 0xDFFF) {
    return false;
  }
  return true;
}

void AppendCodepointLower(std::string* out, int32_t codepoint) {
  if (out == nullptr) {
    return;
  }
  char bytes[4] = {};
  size_t length = 0;
  if (codepoint <= 0x7F) {
    length = 1;
    bytes[0] = static_cast<char>(AsciiLowerByte(static_cast<unsigned char>(codepoint)));
  } else if (codepoint <= 0x7FF) {
    length = 2;
    bytes[0] = static_cast<char>(0xC0 | (codepoint >> 6));
    bytes[1] = static_cast<char>(0x80 | (codepoint & 0x3F));
  } else if (codepoint <= 0xFFFF) {
    length = 3;
    bytes[0] = static_cast<char>(0xE0 | (codepoint >> 12));
    bytes[1] = static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
    bytes[2] = static_cast<char>(0x80 | (codepoint & 0x3F));
  } else {
    length = 4;
    bytes[0] = static_cast<char>(0xF0 | (codepoint >> 18));
    bytes[1] = static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F));
    bytes[2] = static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
    bytes[3] = static_cast<char>(0x80 | (codepoint & 0x3F));
  }
  if (out->size() + length > kMaxCompositeTypeaheadBytes) {
    out->clear();
  }
  out->append(bytes, length);
}

bool NodeMatchesPrefix(const Node& node, std::string_view prefix) {
  if (StartsWithCaseInsensitive(node.A11yName(), prefix) ||
      StartsWithCaseInsensitive(node.DebugName(), prefix) ||
      StartsWithCaseInsensitive(node.text, prefix)) {
    return true;
  }
  return false;
}

bool DescendantMatchesPrefix(wy_context* ctx, const Node& node, wy_node scope,
                             std::string_view prefix, int depth) {
  if (depth > 32) {
    return false;
  }
  for (wy_node child_id : node.children) {
    if (child_id == scope) {
      continue;
    }
    const Node* child = FindNode(ctx, child_id);
    if (child == nullptr) {
      continue;
    }
    if (NodeMatchesPrefix(*child, prefix) ||
        DescendantMatchesPrefix(ctx, *child, scope, prefix, depth + 1)) {
      return true;
    }
  }
  return false;
}

bool ItemMatchesPrefix(wy_context* ctx, wy_node item, std::string_view prefix) {
  const Node* node = FindNode(ctx, item);
  if (node == nullptr) {
    return false;
  }
  if (NodeMatchesPrefix(*node, prefix)) {
    return true;
  }
  if (const ComponentData* data = DataFor(ctx, item); data != nullptr) {
    if (StartsWithCaseInsensitive(data->text, prefix) ||
        StartsWithCaseInsensitive(data->title, prefix) ||
        StartsWithCaseInsensitive(data->message, prefix)) {
      return true;
    }
  }
  return DescendantMatchesPrefix(ctx, *node, item, prefix, 0);
}

void AddNavigableIndex(wy_context* ctx, wy_node scope, const ComponentData& data,
                       std::vector<int64_t>* out) {
  for (size_t index = 0; index < data.composite_items.size(); ++index) {
    if (ItemNavigable(ctx, scope, data.composite_items[index])) {
      out->push_back(static_cast<int64_t>(index));
    }
  }
}

int64_t FindNavigableTarget(wy_context* ctx, wy_node scope, ComponentData& data, int64_t from_index,
                            int64_t delta) {
  thread_local std::vector<int64_t> nav;
  nav.clear();
  AddNavigableIndex(ctx, scope, data, &nav);
  if (nav.empty()) {
    return -1;
  }
  if (from_index < 0) {
    return delta >= 0 ? nav.front() : nav.back();
  }
  auto it = std::lower_bound(nav.begin(), nav.end(), from_index);
  const bool found_current = it != nav.end() && *it == from_index;
  if (!found_current) {
    it = delta >= 0 ? std::upper_bound(nav.begin(), nav.end(), from_index)
                    : std::lower_bound(nav.begin(), nav.end(), from_index);
    if (delta >= 0) {
      if (it != nav.end()) {
        return *it;
      }
      return data.composite_loop ? nav.front() : -1;
    }
    if (it != nav.begin()) {
      --it;
      return *it;
    }
    return data.composite_loop ? nav.back() : -1;
  }
  const int64_t position = static_cast<int64_t>(it - nav.begin());
  int64_t target = position + delta;
  if (data.composite_loop) {
    const int64_t count = static_cast<int64_t>(nav.size());
    target %= count;
    if (target < 0) {
      target += count;
    }
    return nav[static_cast<size_t>(target)];
  }
  if (target < 0 || target >= static_cast<int64_t>(nav.size())) {
    return -1;
  }
  return nav[static_cast<size_t>(target)];
}

int64_t FindEdgeTarget(wy_context* ctx, wy_node scope, ComponentData& data, bool last) {
  thread_local std::vector<int64_t> nav;
  nav.clear();
  AddNavigableIndex(ctx, scope, data, &nav);
  if (nav.empty()) {
    return -1;
  }
  return last ? nav.back() : nav.front();
}

int64_t FindPageTarget(wy_context* ctx, wy_node scope, ComponentData& data, int64_t from_index,
                       int64_t direction) {
  thread_local std::vector<int64_t> nav;
  nav.clear();
  AddNavigableIndex(ctx, scope, data, &nav);
  if (nav.empty()) {
    return -1;
  }
  const int64_t stride = std::max<int64_t>(1, data.composite_page_stride);
  if (from_index < 0) {
    return direction >= 0 ? nav.front() : nav.back();
  }
  auto it = std::lower_bound(nav.begin(), nav.end(), from_index);
  int64_t position = 0;
  if (it != nav.end() && *it == from_index) {
    position = static_cast<int64_t>(it - nav.begin());
  } else {
    position = direction >= 0 ? static_cast<int64_t>(it - nav.begin())
                              : static_cast<int64_t>(it - nav.begin()) - 1;
  }
  const int64_t count = static_cast<int64_t>(nav.size());
  int64_t target = position;
  if (data.composite_loop) {
    const int64_t step = stride % count;
    target = direction >= 0 ? position + step : position - step;
    target %= count;
    if (target < 0) {
      target += count;
    }
  } else if (direction >= 0) {
    if (position < 0) {
      target = 0;
    } else if (stride >= count - position) {
      target = count - 1;
    } else {
      target = position + stride;
    }
  } else {
    if (position >= count) {
      target = count - 1;
    } else if (stride > position) {
      target = 0;
    } else {
      target = position - stride;
    }
  }
  if (target < 0 || target >= count) {
    return -1;
  }
  return nav[static_cast<size_t>(target)];
}

int64_t FindTypeaheadTarget(wy_context* ctx, wy_node scope, ComponentData& data,
                            std::string_view prefix, int64_t active_index) {
  const int64_t count = static_cast<int64_t>(data.composite_items.size());
  if (count <= 0 || prefix.empty()) {
    return -1;
  }
  const int64_t start = active_index >= 0 ? (active_index + 1) % count : 0;
  for (int64_t step = 0; step < count; ++step) {
    const int64_t index = (start + step) % count;
    const wy_node item = data.composite_items[static_cast<size_t>(index)];
    if (!ItemNavigable(ctx, scope, item)) {
      continue;
    }
    if (ItemMatchesPrefix(ctx, item, prefix)) {
      return index;
    }
  }
  return -1;
}

bool ReplaceSelectionKeys(ComponentData& data, std::vector<uint64_t> keys) {
  std::sort(keys.begin(), keys.end());
  keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
  if (keys == data.composite_selected_keys) {
    return false;
  }
  data.composite_selected_keys.assign(keys.begin(), keys.end());
  return true;
}

void MirrorSelection(wy_context* ctx, wy_node scope, ComponentData& data) {
  // Duplicate keys resolve to the first item in focusable order.
  thread_local PrimaryKeySet primary;
  primary.Prepare(data.composite_selected_keys.size());
  for (wy_node item : data.composite_items) {
    const uint64_t key = EffectiveKey(ctx, item);
    const bool should_select = SelectedContains(data, key) && primary.First(key);
    CompositeSetItemSelected(ctx, item, should_select);
  }
  A11yNotifyStructure(ctx, scope);
}

bool QueueSelectionEvent(wy_context* ctx, wy_node scope, ComponentData& data,
                         int64_t changed_index) {
  if (ctx == nullptr || scope == 0) {
    return false;
  }
  MirrorSelection(ctx, scope, data);
  const int64_t count = SelectedCount(ctx, data);
  DispatchSelectionChanged(ctx, scope, count, changed_index);
  return true;
}

int64_t SetActiveKeyInternal(wy_context* ctx, wy_node scope_id, uint64_t new_key, bool focus_target,
                             bool apply_follow_focus, bool extend_selection, bool clear_typeahead,
                             bool follow_when_unchanged = false) {
  ComponentData* data = DataFor(ctx, scope_id);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return -1;
  }
  RefreshItems(ctx, scope_id, *data);
  const int64_t old_index = ActiveIndexInItems(ctx, *data);
  const uint64_t old_key = data->composite_active_key;
  int64_t new_index = -1;
  wy_node target = 0;
  if (new_key != 0) {
    new_index = FirstIndexForKey(ctx, *data, new_key);
    if (new_index < 0) {
      return -1;
    }
    target = data->composite_items[static_cast<size_t>(new_index)];
    if (!ItemNavigable(ctx, scope_id, target)) {
      return -1;
    }
  }
  if (new_key != old_key) {
    data->composite_active_key = new_key;
    if (clear_typeahead) {
      ClearTypeahead(*data);
    }
    DispatchActiveChanged(ctx, scope_id, new_index, old_index);
    data = DataFor(ctx, scope_id);
    if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE ||
        data->composite_active_key != new_key) {
      return -1;
    }
  }
  if (focus_target && new_key != 0) {
    RefreshItems(ctx, scope_id, *data);
    const int64_t current_index = FirstIndexForKey(ctx, *data, new_key);
    if (current_index < 0) {
      return -1;
    }
    const wy_node current_target = data->composite_items[static_cast<size_t>(current_index)];
    if (!ItemNavigable(ctx, scope_id, current_target)) {
      return -1;
    }
    if (ctx->focused != current_target) {
      FocusNode(ctx, current_target);
      data = DataFor(ctx, scope_id);
      if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE ||
          data->composite_active_key != new_key) {
        return -1;
      }
    }
  }
  if (apply_follow_focus && (new_key != old_key || follow_when_unchanged) && new_key != 0 &&
      data->composite_follow_focus &&
      data->composite_selection_mode != WY_COMPOSITE_SELECTION_NONE) {
    RefreshItems(ctx, scope_id, *data);
    const int64_t current_index = FirstIndexForKey(ctx, *data, new_key);
    if (current_index >= 0 &&
        ItemNavigable(ctx, scope_id, data->composite_items[static_cast<size_t>(current_index)])) {
      if (data->composite_selection_mode == WY_COMPOSITE_SELECTION_SINGLE) {
        const bool already = data->composite_selected_keys.size() == 1 &&
                             data->composite_selected_keys[0] == new_key;
        if (!already) {
          data->composite_selected_keys.clear();
          SelectedInsert(*data, new_key);
          data->composite_has_anchor = false;
          data->composite_anchor_key = 0;
          QueueSelectionEvent(ctx, scope_id, *data, current_index);
        } else if (data->composite_has_anchor || data->composite_anchor_key != 0) {
          data->composite_has_anchor = false;
          data->composite_anchor_key = 0;
        }
      } else if (data->composite_selection_mode == WY_COMPOSITE_SELECTION_MULTIPLE) {
        if (!SelectedContains(*data, new_key)) {
          SelectedInsert(*data, new_key);
          data->composite_has_anchor = true;
          data->composite_anchor_key = new_key;
          QueueSelectionEvent(ctx, scope_id, *data, current_index);
        }
      } else if (data->composite_selection_mode == WY_COMPOSITE_SELECTION_RANGE) {
        bool anchor_valid = false;
        int64_t anchor_index = -1;
        if (extend_selection && data->composite_has_anchor) {
          anchor_index = FirstIndexForKey(ctx, *data, data->composite_anchor_key);
          anchor_valid = anchor_index >= 0 &&
                         ItemNavigable(ctx, scope_id,
                                       data->composite_items[static_cast<size_t>(anchor_index)]);
        }
        if (!anchor_valid) {
          const bool already = data->composite_selected_keys.size() == 1 &&
                               data->composite_selected_keys[0] == new_key;
          const bool anchor_changed =
              !data->composite_has_anchor || data->composite_anchor_key != new_key;
          data->composite_has_anchor = true;
          data->composite_anchor_key = new_key;
          if (!already) {
            data->composite_selected_keys.clear();
            SelectedInsert(*data, new_key);
            QueueSelectionEvent(ctx, scope_id, *data, current_index);
          } else if (anchor_changed) {
            data->composite_has_anchor = true;
            data->composite_anchor_key = new_key;
          }
        } else {
          const int64_t low = std::min(anchor_index, current_index);
          const int64_t high = std::max(anchor_index, current_index);
          std::vector<uint64_t> keys;
          keys.reserve(static_cast<size_t>(high - low + 1));
          for (int64_t index = low; index <= high; ++index) {
            const wy_node item = data->composite_items[static_cast<size_t>(index)];
            if (ItemNavigable(ctx, scope_id, item)) {
              keys.push_back(EffectiveKey(ctx, item));
            }
          }
          if (ReplaceSelectionKeys(*data, std::move(keys))) {
            QueueSelectionEvent(ctx, scope_id, *data, current_index);
          }
        }
      }
    }
  }
  return new_index;
}

wy_status SetActiveIndexInternal(wy_context* ctx, wy_node scope, int64_t index, bool focus_target,
                                 bool apply_follow_focus, bool extend_selection,
                                 bool clear_typeahead, bool follow_when_unchanged = false) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  RefreshItems(ctx, scope, *data);
  if (index < -1 || index >= static_cast<int64_t>(data->composite_items.size())) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (index == -1) {
    (void)SetActiveKeyInternal(ctx, scope, 0, false, false, false, clear_typeahead);
    return WY_OK;
  }
  const wy_node item = data->composite_items[static_cast<size_t>(index)];
  if (!ItemNavigable(ctx, scope, item)) {
    return WY_ERR_INVALID_STATE;
  }
  const uint64_t key = EffectiveKey(ctx, item);
  (void)SetActiveKeyInternal(ctx, scope, key, focus_target, apply_follow_focus, extend_selection,
                             clear_typeahead, follow_when_unchanged);
  return WY_OK;
}

wy_status MoveActiveStep(wy_context* ctx, wy_node scope, int64_t delta, bool extend_selection) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  RefreshItems(ctx, scope, *data);
  const int64_t from = ActiveIndexInItems(ctx, *data);
  const int64_t target = FindNavigableTarget(ctx, scope, *data, from, delta);
  if (target < 0) {
    return WY_OK;
  }
  (void)SetActiveIndexInternal(ctx, scope, target, true, true, extend_selection, true);
  return WY_OK;
}

wy_status MoveActiveEdge(wy_context* ctx, wy_node scope, bool last, bool extend_selection) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  RefreshItems(ctx, scope, *data);
  const int64_t target = FindEdgeTarget(ctx, scope, *data, last);
  if (target < 0) {
    return WY_OK;
  }
  (void)SetActiveIndexInternal(ctx, scope, target, true, true, extend_selection, true);
  return WY_OK;
}

wy_status MoveActivePage(wy_context* ctx, wy_node scope, int64_t direction, bool extend_selection) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  RefreshItems(ctx, scope, *data);
  const int64_t from = ActiveIndexInItems(ctx, *data);
  const int64_t target = FindPageTarget(ctx, scope, *data, from, direction);
  if (target < 0) {
    return WY_OK;
  }
  (void)SetActiveIndexInternal(ctx, scope, target, true, true, extend_selection, true);
  return WY_OK;
}

wy_status MoveActiveForSelection(wy_context* ctx, wy_node scope, uint64_t key) {
  (void)SetActiveKeyInternal(ctx, scope, key, true, false, false, true);
  return WY_OK;
}

wy_status SelectAction(wy_context* ctx, wy_node scope, int64_t index, int64_t mode) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  if (mode < 0 || mode > 2) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (data->composite_selection_mode == WY_COMPOSITE_SELECTION_NONE) {
    return WY_ERR_UNSUPPORTED;
  }
  RefreshItems(ctx, scope, *data);
  if (index < 0 || index >= static_cast<int64_t>(data->composite_items.size())) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_node item = data->composite_items[static_cast<size_t>(index)];
  if (!ItemNavigable(ctx, scope, item)) {
    return WY_ERR_INVALID_STATE;
  }
  const uint64_t key = EffectiveKey(ctx, item);
  int32_t selection_mode = data->composite_selection_mode;
  bool target_selected_after = true;
  if (selection_mode == WY_COMPOSITE_SELECTION_SINGLE) {
    if (mode == 1) {
      target_selected_after =
          !(data->composite_selected_keys.size() == 1 && SelectedContains(*data, key));
    }
  } else if (selection_mode == WY_COMPOSITE_SELECTION_MULTIPLE) {
    if (mode == 1) {
      target_selected_after = !SelectedContains(*data, key);
    }
  }
  if (data->composite_follow_selection && target_selected_after) {
    (void)MoveActiveForSelection(ctx, scope, key);
    data = DataFor(ctx, scope);
    if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
      return WY_OK;
    }
    RefreshItems(ctx, scope, *data);
    const int64_t current_index = FirstIndexForKey(ctx, *data, key);
    if (current_index < 0) {
      return WY_OK;
    }
    item = data->composite_items[static_cast<size_t>(current_index)];
    if (!ItemNavigable(ctx, scope, item)) {
      return WY_ERR_INVALID_STATE;
    }
    index = current_index;
  }
  bool changed = false;
  const int32_t event_index = ClampEventIndex(index);
  if (selection_mode == WY_COMPOSITE_SELECTION_SINGLE) {
    data->composite_has_anchor = false;
    data->composite_anchor_key = 0;
    if (mode == 1 && data->composite_selected_keys.size() == 1 && SelectedContains(*data, key)) {
      data->composite_selected_keys.clear();
      changed = true;
    } else if (!(data->composite_selected_keys.size() == 1 && SelectedContains(*data, key))) {
      data->composite_selected_keys.clear();
      SelectedInsert(*data, key);
      changed = true;
    }
  } else if (selection_mode == WY_COMPOSITE_SELECTION_MULTIPLE) {
    if (mode == 0) {
      if (!(data->composite_selected_keys.size() == 1 && SelectedContains(*data, key))) {
        data->composite_selected_keys.clear();
        SelectedInsert(*data, key);
        changed = true;
      }
      data->composite_has_anchor = true;
      data->composite_anchor_key = key;
    } else if (mode == 1) {
      if (SelectedContains(*data, key)) {
        SelectedErase(*data, key);
        changed = true;
        if (data->composite_has_anchor && data->composite_anchor_key == key) {
          data->composite_has_anchor = false;
          data->composite_anchor_key = 0;
        }
      } else {
        SelectedInsert(*data, key);
        changed = true;
        data->composite_has_anchor = true;
        data->composite_anchor_key = key;
      }
    } else {
      int64_t anchor_index = -1;
      if (data->composite_has_anchor) {
        anchor_index = FirstIndexForKey(ctx, *data, data->composite_anchor_key);
      }
      if (anchor_index < 0) {
        if (!(data->composite_selected_keys.size() == 1 && SelectedContains(*data, key))) {
          data->composite_selected_keys.clear();
          SelectedInsert(*data, key);
          changed = true;
        }
        data->composite_has_anchor = true;
        data->composite_anchor_key = key;
      } else {
        const int64_t low = std::min(anchor_index, index);
        const int64_t high = std::max(anchor_index, index);
        for (int64_t i = low; i <= high; ++i) {
          const wy_node between = data->composite_items[static_cast<size_t>(i)];
          if (!ItemNavigable(ctx, scope, between)) {
            continue;
          }
          const uint64_t item_key = EffectiveKey(ctx, between);
          if (!SelectedContains(*data, item_key)) {
            SelectedInsert(*data, item_key);
            changed = true;
          }
        }
      }
    }
  } else if (selection_mode == WY_COMPOSITE_SELECTION_RANGE) {
    if (mode == 2) {
      int64_t anchor_index = -1;
      if (data->composite_has_anchor) {
        anchor_index = FirstIndexForKey(ctx, *data, data->composite_anchor_key);
        if (anchor_index >= 0 &&
            !ItemNavigable(ctx, scope, data->composite_items[static_cast<size_t>(anchor_index)])) {
          anchor_index = -1;
        }
      }
      if (anchor_index < 0) {
        data->composite_has_anchor = true;
        data->composite_anchor_key = key;
        if (!(data->composite_selected_keys.size() == 1 && SelectedContains(*data, key))) {
          data->composite_selected_keys.clear();
          SelectedInsert(*data, key);
          changed = true;
        }
      } else {
        const int64_t low = std::min(anchor_index, index);
        const int64_t high = std::max(anchor_index, index);
        std::vector<uint64_t> keys;
        keys.reserve(static_cast<size_t>(high - low + 1));
        for (int64_t i = low; i <= high; ++i) {
          const wy_node between = data->composite_items[static_cast<size_t>(i)];
          if (ItemNavigable(ctx, scope, between)) {
            keys.push_back(EffectiveKey(ctx, between));
          }
        }
        changed = ReplaceSelectionKeys(*data, std::move(keys));
      }
    } else {
      data->composite_has_anchor = true;
      data->composite_anchor_key = key;
      if (!(data->composite_selected_keys.size() == 1 && SelectedContains(*data, key))) {
        data->composite_selected_keys.clear();
        SelectedInsert(*data, key);
        changed = true;
      }
    }
  }
  if (changed) {
    QueueSelectionEvent(ctx, scope, *data, event_index);
  }
  return WY_OK;
}

wy_status SelectAllAction(wy_context* ctx, wy_node scope) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  if (data->composite_selection_mode != WY_COMPOSITE_SELECTION_MULTIPLE &&
      data->composite_selection_mode != WY_COMPOSITE_SELECTION_RANGE) {
    return WY_ERR_UNSUPPORTED;
  }
  RefreshItems(ctx, scope, *data);
  std::vector<uint64_t> keys;
  keys.reserve(data->composite_items.size());
  for (wy_node item : data->composite_items) {
    if (ItemNavigable(ctx, scope, item)) {
      keys.push_back(EffectiveKey(ctx, item));
    }
  }
  if (data->composite_selection_mode == WY_COMPOSITE_SELECTION_RANGE) {
    if (!keys.empty()) {
      uint64_t first_key = EffectiveKey(ctx, data->composite_items.front());
      for (wy_node item : data->composite_items) {
        if (ItemNavigable(ctx, scope, item)) {
          first_key = EffectiveKey(ctx, item);
          break;
        }
      }
      data->composite_has_anchor = true;
      data->composite_anchor_key = first_key;
    } else {
      data->composite_has_anchor = false;
      data->composite_anchor_key = 0;
    }
  }
  if (ReplaceSelectionKeys(*data, std::move(keys))) {
    QueueSelectionEvent(ctx, scope, *data, -1);
  }
  return WY_OK;
}

wy_status ClearSelectionAction(wy_context* ctx, wy_node scope) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  if (data->composite_selection_mode == WY_COMPOSITE_SELECTION_NONE) {
    return WY_OK;
  }
  const bool changed = !data->composite_selected_keys.empty();
  data->composite_selected_keys.clear();
  data->composite_has_anchor = false;
  data->composite_anchor_key = 0;
  if (changed) {
    QueueSelectionEvent(ctx, scope, *data, -1);
  }
  return WY_OK;
}

wy_status TypeaheadAction(wy_context* ctx, wy_node scope, std::string_view text) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  ClearTypeahead(*data);
  if (text.empty()) {
    return WY_OK;
  }
  RefreshItems(ctx, scope, *data);
  const int64_t active = ActiveIndexInItems(ctx, *data);
  const int64_t target = FindTypeaheadTarget(ctx, scope, *data, text, active);
  if (target >= 0) {
    (void)SetActiveIndexInternal(ctx, scope, target, true, true, false, true);
  }
  return WY_OK;
}

wy_status ChangeSelectionMode(wy_context* ctx, wy_node scope, ComponentData& data, int32_t mode) {
  if (data.composite_selection_mode == mode) {
    return WY_OK;
  }
  data.composite_selection_mode = mode;
  if (mode == WY_COMPOSITE_SELECTION_NONE) {
    const bool changed = !data.composite_selected_keys.empty();
    data.composite_selected_keys.clear();
    data.composite_has_anchor = false;
    data.composite_anchor_key = 0;
    if (changed) {
      RefreshItems(ctx, scope, data);
      QueueSelectionEvent(ctx, scope, data, -1);
    }
  } else if (mode == WY_COMPOSITE_SELECTION_SINGLE && data.composite_selected_keys.size() > 1) {
    RefreshItems(ctx, scope, data);
    uint64_t keep = data.composite_selected_keys.front();
    for (wy_node item : data.composite_items) {
      const uint64_t key = EffectiveKey(ctx, item);
      if (SelectedContains(data, key)) {
        keep = key;
        break;
      }
    }
    data.composite_selected_keys.clear();
    SelectedInsert(data, keep);
    QueueSelectionEvent(ctx, scope, data, -1);
  } else if (mode == WY_COMPOSITE_SELECTION_RANGE) {
    if (!data.composite_selected_keys.empty() && !data.composite_has_anchor) {
      data.composite_has_anchor = true;
      data.composite_anchor_key = data.composite_selected_keys.front();
    }
  }
  return WY_OK;
}

void QueueDeferredActive(ComponentData& data, int64_t old_index, int64_t new_index) {
  data.composite_pending_active = true;
  data.composite_pending_active_old = ClampEventIndex(old_index);
  data.composite_pending_active_new = ClampEventIndex(new_index);
}

void QueueDeferredSelection(ComponentData& data) {
  data.composite_pending_selection = true;
  data.composite_pending_selection_index = -1;
}

}  // namespace

void CompositeSetItemSelected(wy_context* ctx, wy_node item, bool selected) {
  if (ctx == nullptr || item == 0) {
    return;
  }
  Node* node = FindNode(ctx, item);
  if (node == nullptr) {
    return;
  }
  const uint32_t previous_flags = node->a11y_flags;
  if (selected) {
    node->a11y_flags |= WY_A11Y_SELECTED;
  } else {
    node->a11y_flags &= ~static_cast<uint32_t>(WY_A11Y_SELECTED);
  }
  bool changed = node->a11y_flags != previous_flags;
  if (ComponentData* data = DataFor(ctx, item); data != nullptr && data->selected != selected) {
    data->selected = selected;
    ApplyStateStyle(ctx, item, *data);
    changed = true;
  }
  if (changed) {
    A11yNotifyStructure(ctx, item);
  }
}

wy_status CompositeSetProperty(wy_context* ctx, wy_node scope, uint32_t prop,
                               const wy_value& value) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  int64_t number = 0;
  bool flag = false;
  switch (prop) {
    case WY_PROP_COMPOSITE_ORIENTATION:
      if (!ReadCompositeInteger(value, &number) || number < WY_COMPOSITE_ORIENTATION_BOTH ||
          number > WY_COMPOSITE_ORIENTATION_VERTICAL) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      data->composite_orientation = static_cast<int32_t>(number);
      return WY_OK;
    case WY_PROP_COMPOSITE_LOOP:
      if (!ReadCompositeBool(value, &flag)) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      data->composite_loop = flag;
      return WY_OK;
    case WY_PROP_COMPOSITE_SELECTION_MODE:
      if (!ReadCompositeInteger(value, &number) || number < WY_COMPOSITE_SELECTION_NONE ||
          number > WY_COMPOSITE_SELECTION_RANGE) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      return ChangeSelectionMode(ctx, scope, *data, static_cast<int32_t>(number));
    case WY_PROP_COMPOSITE_FOLLOW_FOCUS:
      if (!ReadCompositeBool(value, &flag)) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      data->composite_follow_focus = flag;
      return WY_OK;
    case WY_PROP_COMPOSITE_FOLLOW_SELECTION:
      if (!ReadCompositeBool(value, &flag)) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      data->composite_follow_selection = flag;
      return WY_OK;
    case WY_PROP_COMPOSITE_RTL:
      if (!ReadCompositeBool(value, &flag)) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      data->composite_rtl = flag;
      return WY_OK;
    case WY_PROP_COMPOSITE_TYPEAHEAD:
      if (!ReadCompositeBool(value, &flag)) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      data->composite_typeahead = flag;
      if (!flag) {
        ClearTypeahead(*data);
      }
      return WY_OK;
    case WY_PROP_COMPOSITE_PAGE_STRIDE:
      if (!ReadCompositeInteger(value, &number) || number < 1) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      data->composite_page_stride = number;
      return WY_OK;
    case WY_PROP_COMPOSITE_ACTIVE_INDEX:
      if (!ReadCompositeInteger(value, &number)) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      return SetActiveIndexInternal(ctx, scope, number, false, true, false, true, true);
    default:
      return WY_ERR_UNSUPPORTED;
  }
}

wy_status CompositeSetItemKeyProperty(wy_context* ctx, wy_node item, const wy_value& value) {
  ComponentData* data = DataFor(ctx, item);
  if (data == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  uint64_t explicit_key = 0;
  if (!ReadCompositeU64(value, &explicit_key)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const uint64_t old_explicit = data->composite_item_key;
  const uint64_t stable = data->stable_id != 0 ? data->stable_id : static_cast<uint64_t>(item);
  const uint64_t old_effective = old_explicit != 0 ? old_explicit : stable;
  const uint64_t new_effective = explicit_key != 0 ? explicit_key : stable;
  if (old_effective == new_effective) {
    data->composite_item_key = explicit_key;
    return WY_OK;
  }
  wy_node cursor = item;
  while (cursor != 0) {
    const Node* node = FindNode(ctx, cursor);
    if (node == nullptr) {
      break;
    }
    if (ComponentData* scope_data = DataFor(ctx, cursor);
        scope_data != nullptr && scope_data->type_id == WY_TYPE_FOCUS_SCOPE) {
      RefreshItems(ctx, cursor, *scope_data);
      bool in_items = false;
      wy_node first_old = 0;
      for (wy_node candidate : scope_data->composite_items) {
        if (candidate == item) {
          in_items = true;
        }
        if (first_old == 0 && EffectiveKey(ctx, candidate) == old_effective) {
          first_old = candidate;
        }
      }
      if (in_items) {
        if (scope_data->composite_active_key == old_effective && first_old == item) {
          scope_data->composite_active_key = new_effective;
        }
        if (SelectedContains(*scope_data, old_effective) && first_old == item) {
          SelectedErase(*scope_data, old_effective);
          SelectedInsert(*scope_data, new_effective);
        }
        if (scope_data->composite_has_anchor && scope_data->composite_anchor_key == old_effective &&
            first_old == item) {
          scope_data->composite_anchor_key = new_effective;
        }
      }
    }
    cursor = node->parent;
  }
  data->composite_item_key = explicit_key;
  cursor = item;
  while (cursor != 0) {
    const Node* node = FindNode(ctx, cursor);
    if (node == nullptr) {
      break;
    }
    if (ComponentData* scope_data = DataFor(ctx, cursor);
        scope_data != nullptr && scope_data->type_id == WY_TYPE_FOCUS_SCOPE) {
      RefreshItems(ctx, cursor, *scope_data);
      MirrorSelection(ctx, cursor, *scope_data);
    }
    cursor = node->parent;
  }
  return WY_OK;
}

int64_t CompositeActiveIndex(wy_context* ctx, wy_node scope) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return -1;
  }
  RefreshItems(ctx, scope, *data);
  return ActiveIndexInItems(ctx, *data);
}

int64_t CompositeFocusIndex(wy_context* ctx, wy_node scope) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return -1;
  }
  RefreshItems(ctx, scope, *data);
  const int64_t active = ActiveIndexInItems(ctx, *data);
  if (active >= 0) {
    return active;
  }
  return FocusIndexInItems(ctx, *data);
}

bool CompositeFillState(wy_context* ctx, wy_node scope, wy_composite_state* out) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE || out == nullptr) {
    return false;
  }
  RefreshItems(ctx, scope, *data);
  const int64_t active = ActiveIndexInItems(ctx, *data);
  out->struct_size = WY_COMPOSITE_STATE_MIN_SIZE;
  out->flags = 0;
  out->orientation = data->composite_orientation;
  out->selection_mode = data->composite_selection_mode;
  out->active_index = active;
  out->focus_index = FocusIndexInItems(ctx, *data);
  out->item_count = static_cast<int64_t>(data->composite_items.size());
  out->selected_count = SelectedCount(ctx, *data);
  out->anchor_index = AnchorIndexInItems(ctx, *data);
  out->active_component = active >= 0 ? data->composite_items[static_cast<size_t>(active)] : 0;
  out->active_key =
      active >= 0 ? EffectiveKey(ctx, data->composite_items[static_cast<size_t>(active)]) : 0;
  return true;
}

wy_status CompositeFillItem(wy_context* ctx, wy_node scope, int64_t index, wy_composite_item* out) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE || out == nullptr) {
    return WY_ERR_UNSUPPORTED;
  }
  if (index < 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  RefreshItems(ctx, scope, *data);
  if (index >= static_cast<int64_t>(data->composite_items.size())) {
    return WY_ERR_NOT_FOUND;
  }
  const wy_node item = data->composite_items[static_cast<size_t>(index)];
  const uint64_t key = EffectiveKey(ctx, item);
  const int64_t active = ActiveIndexInItems(ctx, *data);
  const int64_t anchor = AnchorIndexInItems(ctx, *data);
  uint32_t flags = 0;
  if (ctx->focused == item || IsDescendant(ctx, item, ctx->focused)) {
    flags |= WY_COMPOSITE_ITEM_FOCUSED;
  }
  if (active == index) {
    flags |= WY_COMPOSITE_ITEM_ACTIVE;
  }
  if (ItemIsPrimarySelected(ctx, *data, static_cast<size_t>(index), key)) {
    flags |= WY_COMPOSITE_ITEM_SELECTED;
  }
  if (ItemDisabled(ctx, item)) {
    flags |= WY_COMPOSITE_ITEM_DISABLED;
  }
  if (ItemHidden(ctx, scope, item)) {
    flags |= WY_COMPOSITE_ITEM_HIDDEN;
  }
  if (anchor == index) {
    flags |= WY_COMPOSITE_ITEM_RANGE_ANCHOR;
  }
  out->struct_size = WY_COMPOSITE_ITEM_MIN_SIZE;
  out->flags = flags;
  out->index = static_cast<int32_t>(index);
  out->reserved0 = 0;
  out->component = item;
  out->key = key;
  for (uint64_t& reserved : out->reserved) {
    reserved = 0;
  }
  return WY_OK;
}

wy_status CompositeInvokeAction(wy_context* ctx, wy_node scope, uint32_t action,
                                const wy_value* args, uint32_t argc) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  switch (action) {
    case WY_ACTION_COMPOSITE_SET_ACTIVE: {
      if (argc < 1 || argc > 2) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      int64_t index = 0;
      if (!ReadCompositeInteger(args[0], &index)) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      bool focus = true;
      if (argc == 2 && !ReadCompositeBool(args[1], &focus)) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      return SetActiveIndexInternal(ctx, scope, index, focus, true, false, true, true);
    }
    case WY_ACTION_COMPOSITE_HOME:
      return MoveActiveEdge(ctx, scope, false, false);
    case WY_ACTION_COMPOSITE_END:
      return MoveActiveEdge(ctx, scope, true, false);
    case WY_ACTION_COMPOSITE_PAGE_UP:
      return MoveActivePage(ctx, scope, -1, false);
    case WY_ACTION_COMPOSITE_PAGE_DOWN:
      return MoveActivePage(ctx, scope, 1, false);
    case WY_ACTION_COMPOSITE_TYPEAHEAD: {
      if (argc != 1 || args[0].kind != WY_VALUE_STR ||
          (args[0].str.data == nullptr && args[0].str.len != 0)) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      const std::string_view text(args[0].str.data == nullptr ? "" : args[0].str.data,
                                  args[0].str.len);
      return TypeaheadAction(ctx, scope, text);
    }
    case WY_ACTION_COMPOSITE_SELECT: {
      if (argc < 1 || argc > 2) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      int64_t index = 0;
      if (!ReadCompositeInteger(args[0], &index)) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      int64_t mode = 0;
      if (argc == 2 && !ReadCompositeInteger(args[1], &mode)) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      return SelectAction(ctx, scope, index, mode);
    }
    case WY_ACTION_COMPOSITE_SELECT_ALL:
      return SelectAllAction(ctx, scope);
    case WY_ACTION_CLEAR_SELECTION:
      return ClearSelectionAction(ctx, scope);
    default:
      return WY_ERR_UNSUPPORTED;
  }
}

void CompositeHandleFocusChanged(wy_context* ctx, wy_node focus) {
  if (ctx == nullptr || ctx->app.components == nullptr || focus == 0) {
    return;
  }
  wy_node cursor = focus;
  for (int depth = 0; cursor != 0 && depth < 4096; ++depth) {
    const Node* node = FindNode(ctx, cursor);
    if (node == nullptr) {
      break;
    }
    const wy_node parent = node->parent;
    if (parent == 0) {
      break;
    }
    ComponentData* scope_data = DataFor(ctx, parent);
    if (scope_data != nullptr && scope_data->type_id == WY_TYPE_FOCUS_SCOPE) {
      RefreshItems(ctx, parent, *scope_data);
      bool contains_focus = false;
      for (wy_node item : scope_data->composite_items) {
        if (item == focus) {
          contains_focus = true;
          break;
        }
      }
      if (contains_focus && ItemNavigable(ctx, parent, focus)) {
        const uint64_t key = EffectiveKey(ctx, focus);
        if (scope_data->composite_active_key != key) {
          (void)SetActiveKeyInternal(ctx, parent, key, false, true, false, true);
        }
      }
    }
    cursor = parent;
  }
}

bool CompositeHandleKeyEvent(wy_context* ctx, const DebugEvent& event, wy_node focused) {
  if (ctx == nullptr || ctx->app.components == nullptr || focused == 0 ||
      event.type != WY_EVENT_KEY_DOWN) {
    return false;
  }
  wy_node focused_component = 0;
  for (wy_node cursor = focused; cursor != 0;) {
    const Node* node = FindNode(ctx, cursor);
    if (node == nullptr) {
      break;
    }
    if (DataFor(ctx, cursor) != nullptr) {
      focused_component = cursor;
      break;
    }
    cursor = node->parent;
  }
  if (const ComponentData* focused_data = DataFor(ctx, focused_component);
      focused_data != nullptr &&
      (focused_data->type_id == WY_TYPE_INPUT || focused_data->type_id == WY_TYPE_TEXT_AREA ||
       (focused_data->type_id == WY_TYPE_TEXT && focused_data->selectable))) {
    return false;
  }
  wy_node scope = 0;
  for (wy_node cursor = focused; cursor != 0;) {
    const Node* node = FindNode(ctx, cursor);
    if (node == nullptr) {
      break;
    }
    if (const ComponentData* data = DataFor(ctx, cursor);
        data != nullptr && data->type_id == WY_TYPE_FOCUS_SCOPE) {
      scope = cursor;
      break;
    }
    cursor = node->parent;
  }
  if (scope == 0) {
    return false;
  }
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr) {
    return false;
  }
  const int32_t key = event.key;
  const bool shift = (event.modifiers & WY_MOD_SHIFT) != 0;
  const bool shortcut_modifier = (event.modifiers & (WY_MOD_CTRL | WY_MOD_ALT | WY_MOD_SUPER)) != 0;
  if (key == WY_KEY_LEFT || key == WY_KEY_RIGHT || key == WY_KEY_UP || key == WY_KEY_DOWN) {
    ClearTypeahead(*data);
    int64_t delta = 0;
    if (key == WY_KEY_LEFT || key == WY_KEY_RIGHT) {
      if (data->composite_orientation == WY_COMPOSITE_ORIENTATION_VERTICAL) {
        return false;
      }
      delta = key == WY_KEY_LEFT ? -1 : 1;
      if (data->composite_rtl) {
        delta = -delta;
      }
    } else {
      if (data->composite_orientation == WY_COMPOSITE_ORIENTATION_HORIZONTAL) {
        return false;
      }
      delta = key == WY_KEY_UP ? -1 : 1;
    }
    (void)MoveActiveStep(ctx, scope, delta, shift);
    return true;
  }
  if (key == WY_KEY_HOME || key == WY_KEY_END) {
    ClearTypeahead(*data);
    (void)MoveActiveEdge(ctx, scope, key == WY_KEY_END, shift);
    return true;
  }
  if (key == WY_KEY_PAGE_UP || key == WY_KEY_PAGE_DOWN) {
    ClearTypeahead(*data);
    (void)MoveActivePage(ctx, scope, key == WY_KEY_PAGE_UP ? -1 : 1, shift);
    return true;
  }
  if (shortcut_modifier) {
    ClearTypeahead(*data);
    return false;
  }
  if (!IsPrintableCodepoint(key)) {
    ClearTypeahead(*data);
    return false;
  }
  if (key == WY_KEY_SPACE && focused_component != 0) {
    const ComponentData* focused_data = DataFor(ctx, focused_component);
    if (focused_data != nullptr &&
        (focused_data->type_id == WY_TYPE_BUTTON || focused_data->type_id == WY_TYPE_ICON_BUTTON ||
         focused_data->type_id == WY_TYPE_CHECKBOX || focused_data->type_id == WY_TYPE_RADIO ||
         focused_data->type_id == WY_TYPE_TOGGLE || focused_data->trigger_overlay != 0)) {
      return false;
    }
  }
  if (!data->composite_typeahead) {
    return false;
  }
  if (event.timestamp > 0.0 && data->composite_typeahead_timestamp > 0.0 &&
      event.timestamp - data->composite_typeahead_timestamp > kCompositeTypeaheadTimeoutSeconds) {
    ClearTypeahead(*data);
  }
  std::string next_char;
  AppendCodepointLower(&next_char, key);
  const bool repeats_last =
      !data->composite_typeahead_text.empty() && data->composite_typeahead_text == next_char;
  if (!repeats_last) {
    AppendCodepointLower(&data->composite_typeahead_text, key);
  }
  if (event.timestamp > 0.0) {
    data->composite_typeahead_timestamp = event.timestamp;
  }
  RefreshItems(ctx, scope, *data);
  const int64_t active = ActiveIndexInItems(ctx, *data);
  const int64_t target =
      FindTypeaheadTarget(ctx, scope, *data, data->composite_typeahead_text, active);
  if (target >= 0) {
    (void)SetActiveIndexInternal(ctx, scope, target, true, true, false, false);
  }
  return true;
}

void CompositeHandleSubtreeDestroyed(wy_context* ctx, const std::vector<wy_node>& nodes) {
  if (ctx == nullptr || ctx->app.components == nullptr || nodes.empty()) {
    return;
  }
  auto contains = [&](wy_node id) {
    return id != 0 && std::find(nodes.begin(), nodes.end(), id) != nodes.end();
  };
  std::vector<wy_node> scopes;
  ctx->nodes.ForEach([&](const Node& node) {
    if (contains(node.id)) {
      return;
    }
    const ComponentData* data = DataFor(ctx, node.id);
    if (data != nullptr && data->type_id == WY_TYPE_FOCUS_SCOPE) {
      scopes.push_back(node.id);
    }
  });
  for (wy_node scope : scopes) {
    if (contains(scope)) {
      continue;
    }
    ComponentData* data = DataFor(ctx, scope);
    if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
      continue;
    }
    RefreshItems(ctx, scope, *data);
    const int64_t old_active_index = ActiveIndexInItems(ctx, *data);
    const uint64_t old_active_key = data->composite_active_key;
    wy_node old_active_handle = 0;
    if (old_active_key != 0) {
      for (wy_node item : data->composite_items) {
        if (EffectiveKey(ctx, item) == old_active_key) {
          old_active_handle = item;
          break;
        }
      }
    }
    std::vector<uint64_t> surviving_keys;
    surviving_keys.reserve(data->composite_items.size());
    for (wy_node item : data->composite_items) {
      if (!contains(item)) {
        surviving_keys.push_back(EffectiveKey(ctx, item));
      }
    }
    std::sort(surviving_keys.begin(), surviving_keys.end());
    surviving_keys.erase(std::unique(surviving_keys.begin(), surviving_keys.end()),
                         surviving_keys.end());
    bool primary_selected_removed = false;
    if (!data->composite_selected_keys.empty()) {
      thread_local PrimaryKeySet selected_seen;
      selected_seen.Prepare(data->composite_selected_keys.size());
      for (wy_node item : data->composite_items) {
        const uint64_t key = EffectiveKey(ctx, item);
        if (!SelectedContains(*data, key)) {
          continue;
        }
        const bool first = selected_seen.First(key);
        if (first && contains(item) &&
            std::binary_search(surviving_keys.begin(), surviving_keys.end(), key)) {
          primary_selected_removed = true;
        }
      }
    }
    const size_t selected_before = data->composite_selected_keys.size();
    if (!data->composite_selected_keys.empty()) {
      size_t write = 0;
      for (uint64_t key : data->composite_selected_keys) {
        if (std::binary_search(surviving_keys.begin(), surviving_keys.end(), key)) {
          data->composite_selected_keys[write++] = key;
        }
      }
      data->composite_selected_keys.resize(write);
    }
    const bool selection_changed =
        selected_before != data->composite_selected_keys.size() || primary_selected_removed;
    const bool active_component_changed =
        old_active_handle != 0 && contains(old_active_handle) &&
        std::binary_search(surviving_keys.begin(), surviving_keys.end(), old_active_key);
    uint64_t new_active_key = old_active_key;
    if (old_active_key != 0 &&
        !std::binary_search(surviving_keys.begin(), surviving_keys.end(), old_active_key)) {
      wy_node next_item = 0;
      wy_node previous_item = 0;
      for (size_t index = 0; index < data->composite_items.size(); ++index) {
        const wy_node item = data->composite_items[index];
        if (contains(item) || !ItemNavigable(ctx, scope, item)) {
          continue;
        }
        if (old_active_index >= 0 && static_cast<int64_t>(index) > old_active_index &&
            next_item == 0) {
          next_item = item;
        }
        if (old_active_index >= 0 && static_cast<int64_t>(index) < old_active_index) {
          previous_item = item;
        }
      }
      if (next_item == 0 && old_active_index < 0) {
        for (wy_node item : data->composite_items) {
          if (!contains(item) && ItemNavigable(ctx, scope, item)) {
            next_item = item;
            break;
          }
        }
      }
      const wy_node replacement = next_item != 0 ? next_item : previous_item;
      new_active_key = replacement != 0 ? EffectiveKey(ctx, replacement) : 0;
    }
    if (new_active_key != old_active_key || active_component_changed) {
      data->composite_active_key = new_active_key;
    }
    if (data->composite_has_anchor &&
        !std::binary_search(surviving_keys.begin(), surviving_keys.end(),
                            data->composite_anchor_key)) {
      data->composite_has_anchor = false;
      data->composite_anchor_key = 0;
    }
    int64_t new_active_index = -1;
    if (data->composite_active_key != 0) {
      int64_t surviving_index = 0;
      for (wy_node item : data->composite_items) {
        if (contains(item)) {
          continue;
        }
        if (EffectiveKey(ctx, item) == data->composite_active_key) {
          new_active_index = surviving_index;
          break;
        }
        ++surviving_index;
      }
    }
    if (new_active_key != old_active_key || active_component_changed ||
        old_active_index != new_active_index) {
      ClearTypeahead(*data);
    }
    if (new_active_index < 0 || old_active_index != new_active_index ||
        new_active_key != old_active_key || active_component_changed) {
      QueueDeferredActive(*data, old_active_index, new_active_index);
    }
    if (selection_changed) {
      QueueDeferredSelection(*data);
    }
    data->composite_items.erase(
        std::remove_if(data->composite_items.begin(), data->composite_items.end(), contains),
        data->composite_items.end());
  }
}

void CompositeDispatchPendingEvents(wy_context* ctx) {
  if (ctx == nullptr || ctx->app.components == nullptr) {
    return;
  }
  while (true) {
    wy_node scope = 0;
    bool has_active = false;
    bool has_selection = false;
    int32_t active_old = -1;
    int32_t active_new = -1;
    int32_t selection_index = -1;
    ctx->nodes.ForEach([&](const Node& node) {
      if (scope != 0) {
        return;
      }
      ComponentData* data = DataFor(ctx, node.id);
      if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
        return;
      }
      if (!data->composite_pending_active && !data->composite_pending_selection) {
        return;
      }
      scope = node.id;
      has_active = data->composite_pending_active;
      has_selection = data->composite_pending_selection;
      active_old = data->composite_pending_active_old;
      active_new = data->composite_pending_active_new;
      selection_index = data->composite_pending_selection_index;
      data->composite_pending_active = false;
      data->composite_pending_selection = false;
      data->composite_pending_active_old = -1;
      data->composite_pending_active_new = -1;
      data->composite_pending_selection_index = -1;
    });
    if (scope == 0) {
      break;
    }
    ComponentData* scope_data = DataFor(ctx, scope);
    if (scope_data == nullptr || scope_data->type_id != WY_TYPE_FOCUS_SCOPE) {
      continue;
    }
    RefreshItems(ctx, scope, *scope_data);
    if (has_active) {
      active_new = ClampEventIndex(
          scope_data->composite_active_key != 0 ? ActiveIndexInItems(ctx, *scope_data) : -1);
    }
    if (has_selection) {
      MirrorSelection(ctx, scope, *scope_data);
    }
    if (has_active) {
      DispatchActiveChanged(ctx, scope, active_new, active_old);
    }
    if (has_selection && FindNode(ctx, scope) != nullptr) {
      scope_data = DataFor(ctx, scope);
      if (scope_data != nullptr && scope_data->type_id == WY_TYPE_FOCUS_SCOPE) {
        RefreshItems(ctx, scope, *scope_data);
        MirrorSelection(ctx, scope, *scope_data);
        const int64_t selected_count = SelectedCount(ctx, *scope_data);
        DispatchSelectionChanged(ctx, scope, selected_count, selection_index);
      }
    }
  }
}

}  // namespace wenyi
