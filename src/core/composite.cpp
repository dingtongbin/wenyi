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
#include <cstring>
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

void ReportCompositeAllocationFailure(wy_context* ctx, const char* operation);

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

void CollectCandidateItems(wy_context* ctx, wy_node scope, const ComponentData& data,
                           std::vector<wy_node>* out) {
  out->clear();
  if (!data.focusables.empty()) {
    for (wy_node handle : data.focusables) {
      if (handle == 0 || handle == scope) {
        continue;
      }
      if (FindNode(ctx, handle) != nullptr) {
        out->push_back(handle);
      }
    }
    return;
  }
  const Node* scope_node = FindNode(ctx, scope);
  if (scope_node == nullptr) {
    return;
  }
  for (wy_node child : scope_node->children) {
    CollectCompositeItems(ctx, scope, child, out, 1);
  }
}

void RefreshItems(wy_context* ctx, wy_node scope, ComponentData& data) {
  CollectCandidateItems(ctx, scope, data, &data.composite_items);
}

template <typename Fn>
void VisitAutoCandidateItems(wy_context* ctx, wy_node scope, wy_node id, wy_node excluded_root,
                             bool include_excluded, int depth, Fn& fn) {
  if (id == 0 || depth > 4096) {
    return;
  }
  const Node* node = FindNode(ctx, id);
  if (node == nullptr) {
    return;
  }
  if (!include_excluded && excluded_root != 0 && IsNodeInSubtree(ctx, id, excluded_root)) {
    return;
  }
  if (id != scope && (node->a11y_flags & WY_A11Y_FOCUSABLE) != 0) {
    fn(id);
  }
  for (wy_node child : node->children) {
    VisitAutoCandidateItems(ctx, scope, child, excluded_root, include_excluded, depth + 1, fn);
  }
}

// Visits the fresh composite candidate universe without allocating. Used by
// pre-removal destroy cleanup so newly created/auto-discovered candidates are
// not missed when the lazy cache is stale.
template <typename Fn>
void ForEachFreshCompositeCandidate(wy_context* ctx, wy_node scope, const ComponentData& data,
                                    wy_node excluded_root, bool include_excluded,
                                    bool use_registered, Fn&& fn) {
  if (use_registered) {
    for (wy_node handle : data.focusables) {
      if (handle == 0 || handle == scope) {
        continue;
      }
      if (FindNode(ctx, handle) == nullptr) {
        continue;
      }
      if (!include_excluded && excluded_root != 0 && IsNodeInSubtree(ctx, handle, excluded_root)) {
        continue;
      }
      fn(handle);
    }
    return;
  }
  const Node* scope_node = FindNode(ctx, scope);
  if (scope_node == nullptr) {
    return;
  }
  auto&& visitor = fn;
  for (wy_node child : scope_node->children) {
    VisitAutoCandidateItems(ctx, scope, child, excluded_root, include_excluded, 1, visitor);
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

int64_t FocusedItemIndex(wy_context* ctx, const std::vector<wy_node>& items) {
  if (ctx == nullptr || ctx->focused == 0) {
    return -1;
  }
  for (size_t index = 0; index < items.size(); ++index) {
    if (items[index] == ctx->focused) {
      return static_cast<int64_t>(index);
    }
  }
  // Focus inside an item's subtree maps to the nearest candidate ancestor.
  wy_node cursor = ctx->focused;
  for (int depth = 0; cursor != 0 && depth < 4096; ++depth) {
    const Node* node = FindNode(ctx, cursor);
    if (node == nullptr) {
      break;
    }
    const wy_node parent = node->parent;
    if (parent == 0) {
      break;
    }
    for (size_t index = 0; index < items.size(); ++index) {
      if (items[index] == parent) {
        return static_cast<int64_t>(index);
      }
    }
    cursor = parent;
  }
  return -1;
}

int64_t FocusIndexInItems(wy_context* ctx, const ComponentData& data) {
  return FocusedItemIndex(ctx, data.composite_items);
}

int64_t LegacyFocusIndexInSubtree(wy_context* ctx, wy_node id, wy_node focused, int64_t* index,
                                  int depth) {
  if (depth > 4096) {
    return -1;
  }
  const Node* node = FindNode(ctx, id);
  if (node == nullptr || !node->visible || !node->enabled) {
    return -1;
  }
  if ((node->a11y_flags & WY_A11Y_FOCUSABLE) != 0) {
    if (id == focused) {
      return *index;
    }
    ++(*index);
  }
  for (wy_node child : node->children) {
    const int64_t found = LegacyFocusIndexInSubtree(ctx, child, focused, index, depth + 1);
    if (found >= 0) {
      return found;
    }
  }
  return -1;
}

int64_t LegacyFocusIndex(wy_context* ctx, wy_node scope, const ComponentData& data) {
  if (ctx == nullptr || ctx->focused == 0) {
    return -1;
  }
  if (!data.focusables.empty()) {
    int64_t index = 0;
    for (wy_node handle : data.focusables) {
      const Node* node = FindNode(ctx, handle);
      if (node != nullptr && node->enabled && node->visible) {
        if (handle == ctx->focused) {
          return index;
        }
        ++index;
      }
    }
    return -1;
  }
  int64_t index = 0;
  return LegacyFocusIndexInSubtree(ctx, scope, ctx->focused, &index, 0);
}

bool SelectedContains(const ComponentData& data, uint64_t key) {
  return std::binary_search(data.composite_selected_keys.begin(),
                            data.composite_selected_keys.end(), key);
}

void SelectedInsert(ComponentData& data, uint64_t key) {
  auto it = std::lower_bound(data.composite_selected_keys.begin(),
                             data.composite_selected_keys.end(), key);
  if (it != data.composite_selected_keys.end() && *it == key) {
    return;
  }
  if (data.composite_selected_keys.size() == data.composite_selected_keys.capacity()) {
    const size_t next =
        data.composite_selected_keys.empty() ? size_t{1} : data.composite_selected_keys.size() * 2;
    data.composite_selected_keys.reserve(next);
    it = std::lower_bound(data.composite_selected_keys.begin(), data.composite_selected_keys.end(),
                          key);
  }
  data.composite_selected_keys.insert(it, key);
}

void EnsureSelectedCapacity(ComponentData& data, size_t capacity) {
  if (data.composite_selected_keys.capacity() < capacity) {
    data.composite_selected_keys.reserve(capacity);
  }
}

void SetSingleSelectionKey(ComponentData& data, uint64_t key) {
  EnsureSelectedCapacity(data, 1);
  data.composite_selected_keys.clear();
  data.composite_selected_keys.push_back(key);
}

void ApplyItemSelectedState(wy_context* ctx, wy_node item, bool selected) {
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

thread_local PrimaryKeySet g_primary_keys;

void PreparePrimaryKeys(size_t expected) { g_primary_keys.Prepare(expected); }

int64_t SelectedCount(wy_context* ctx, const ComponentData& data) {
  if (data.composite_selected_keys.empty()) {
    return 0;
  }
  PreparePrimaryKeys(data.composite_selected_keys.size());
  int64_t count = 0;
  for (wy_node item : data.composite_items) {
    const uint64_t key = EffectiveKey(ctx, item);
    if (SelectedContains(data, key) && g_primary_keys.First(key)) {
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

// Locale-independent simple case folding for common Unicode letter blocks:
// ASCII, Latin-1 Supplement, paired Latin Extended-A capitals, Greek, Cyrillic,
// Armenian, Georgian and Fullwidth Latin. Codepoints outside these mappings
// compare by scalar value (no multi-codepoint expansion).
uint32_t FoldCodepoint(uint32_t cp) {
  if (cp < 0x80) {
    return (cp >= 'A' && cp <= 'Z') ? cp + ('a' - 'A') : cp;
  }
  if (cp == 0x00B5) {
    return 0x03BC;
  }
  if ((cp >= 0x00C0 && cp <= 0x00D6) || (cp >= 0x00D8 && cp <= 0x00DE)) {
    return cp + 0x20;
  }
  if (cp == 0x0178) {
    return 0x00FF;
  }
  if (((cp >= 0x0100 && cp <= 0x012F) || (cp >= 0x0132 && cp <= 0x0137) ||
       (cp >= 0x014A && cp <= 0x0177)) &&
      (cp % 2 == 0)) {
    return cp + 1;
  }
  if (((cp >= 0x0139 && cp <= 0x0148) || (cp >= 0x0179 && cp <= 0x017E)) && (cp % 2 != 0)) {
    return cp + 1;
  }
  if (cp == 0x017F) {
    return 's';
  }
  if (cp == 0x0386) {
    return 0x03AC;
  }
  if (cp >= 0x0388 && cp <= 0x038A) {
    return cp + 0x25;
  }
  if (cp == 0x038C) {
    return 0x03CC;
  }
  if (cp >= 0x038E && cp <= 0x038F) {
    return cp + 0x3F;
  }
  if ((cp >= 0x0391 && cp <= 0x03A1) || (cp >= 0x03A3 && cp <= 0x03AB)) {
    return cp + 0x20;
  }
  if (cp == 0x03C2) {
    return 0x03C3;
  }
  if (cp >= 0x03D8 && cp <= 0x03EE && (cp % 2 == 0)) {
    return cp + 1;
  }
  if (cp >= 0x0400 && cp <= 0x040F) {
    return cp + 0x50;
  }
  if (cp >= 0x0410 && cp <= 0x042F) {
    return cp + 0x20;
  }
  if (cp == 0x04C0) {
    return 0x04CF;
  }
  if ((cp >= 0x0460 && cp <= 0x0480 && (cp % 2 == 0)) ||
      (cp >= 0x048A && cp <= 0x04BE && (cp % 2 == 0)) ||
      (cp >= 0x04D0 && cp <= 0x052E && (cp % 2 == 0))) {
    return cp + 1;
  }
  if (cp >= 0x04C1 && cp <= 0x04CD && (cp % 2 != 0)) {
    return cp + 1;
  }
  if (cp >= 0x0531 && cp <= 0x0556) {
    return cp + 0x30;
  }
  if ((cp >= 0x10A0 && cp <= 0x10C5) || cp == 0x10C7 || cp == 0x10CD) {
    return cp + 7264;
  }
  if (cp >= 0xFF21 && cp <= 0xFF3A) {
    return cp + 0x20;
  }
  return cp;
}

bool DecodeUtf8Codepoint(std::string_view text, size_t* offset, uint32_t* cp) {
  const unsigned char first = static_cast<unsigned char>(text[*offset]);
  if (first < 0x80) {
    *cp = first;
    *offset += 1;
    return true;
  }
  size_t length = 0;
  uint32_t value = 0;
  uint32_t minimum = 0;
  if (first >= 0xC2 && first <= 0xDF) {
    length = 2;
    value = first & 0x1Fu;
    minimum = 0x80;
  } else if (first >= 0xE0 && first <= 0xEF) {
    length = 3;
    value = first & 0x0Fu;
    minimum = 0x800;
  } else if (first >= 0xF0 && first <= 0xF4) {
    length = 4;
    value = first & 0x07u;
    minimum = 0x10000;
  } else {
    *cp = 0x80000000u | first;
    *offset += 1;
    return false;
  }
  if (*offset + length > text.size()) {
    *cp = 0x80000000u | first;
    *offset += 1;
    return false;
  }
  for (size_t index = 1; index < length; ++index) {
    const unsigned char continuation = static_cast<unsigned char>(text[*offset + index]);
    if ((continuation & 0xC0) != 0x80) {
      *cp = 0x80000000u | first;
      *offset += 1;
      return false;
    }
    value = (value << 6) | (continuation & 0x3Fu);
  }
  if (value < minimum || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) {
    *cp = 0x80000000u | first;
    *offset += 1;
    return false;
  }
  *cp = value;
  *offset += length;
  return true;
}

bool StartsWithCaseInsensitive(std::string_view candidate, std::string_view prefix) {
  size_t candidate_offset = 0;
  size_t prefix_offset = 0;
  while (prefix_offset < prefix.size()) {
    if (candidate_offset >= candidate.size()) {
      return false;
    }
    uint32_t candidate_cp = 0;
    uint32_t prefix_cp = 0;
    (void)DecodeUtf8Codepoint(candidate, &candidate_offset, &candidate_cp);
    (void)DecodeUtf8Codepoint(prefix, &prefix_offset, &prefix_cp);
    if (FoldCodepoint(candidate_cp) != FoldCodepoint(prefix_cp)) {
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

size_t EncodeFoldedCodepoint(uint32_t codepoint, char bytes[4]) {
  const uint32_t folded = FoldCodepoint(codepoint);
  if (folded <= 0x7F) {
    bytes[0] = static_cast<char>(folded);
    return 1;
  }
  if (folded <= 0x7FF) {
    bytes[0] = static_cast<char>(0xC0 | (folded >> 6));
    bytes[1] = static_cast<char>(0x80 | (folded & 0x3F));
    return 2;
  }
  if (folded <= 0xFFFF) {
    bytes[0] = static_cast<char>(0xE0 | (folded >> 12));
    bytes[1] = static_cast<char>(0x80 | ((folded >> 6) & 0x3F));
    bytes[2] = static_cast<char>(0x80 | (folded & 0x3F));
    return 3;
  }
  bytes[0] = static_cast<char>(0xF0 | (folded >> 18));
  bytes[1] = static_cast<char>(0x80 | ((folded >> 12) & 0x3F));
  bytes[2] = static_cast<char>(0x80 | ((folded >> 6) & 0x3F));
  bytes[3] = static_cast<char>(0x80 | (folded & 0x3F));
  return 4;
}

void AppendCodepointFolded(std::string* out, uint32_t codepoint) {
  if (out == nullptr) {
    return;
  }
  char bytes[4] = {};
  const size_t length = EncodeFoldedCodepoint(codepoint, bytes);
  if (out->size() + length > kMaxCompositeTypeaheadBytes) {
    out->clear();
  }
  if (out->size() + length > out->capacity()) {
    out->reserve(out->size() + length);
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

void MirrorSelection(wy_context* ctx, wy_node scope, ComponentData& data) {
  // Duplicate keys resolve to the first item in focusable order.
  if (data.composite_selected_keys.empty()) {
    for (wy_node item : data.composite_items) {
      ApplyItemSelectedState(ctx, item, false);
    }
    A11yNotifyStructure(ctx, scope);
    return;
  }
  PreparePrimaryKeys(data.composite_selected_keys.size());
  for (wy_node item : data.composite_items) {
    const uint64_t key = EffectiveKey(ctx, item);
    const bool should_select = SelectedContains(data, key) && g_primary_keys.First(key);
    ApplyItemSelectedState(ctx, item, should_select);
  }
  A11yNotifyStructure(ctx, scope);
}

enum class CompositeSelectionPlanKind : uint8_t {
  kNone,
  kReplaceSingle,
  kAddSingle,
  kRemoveSingle,
  kClear,
  kReplaceKeys,
  kAddKeys
};

struct CompositeSelectionPlan {
  CompositeSelectionPlanKind kind = CompositeSelectionPlanKind::kNone;
  uint64_t single_key = 0;
  std::vector<uint64_t> keys;
  bool has_anchor = false;
  uint64_t anchor_key = 0;
  bool keys_changed = false;
  bool anchor_changed = false;
  int64_t event_index = -1;
};

void BaseSelectionPlan(const ComponentData& data, CompositeSelectionPlan* plan) {
  plan->kind = CompositeSelectionPlanKind::kNone;
  plan->single_key = 0;
  plan->keys.clear();
  plan->has_anchor = data.composite_has_anchor;
  plan->anchor_key = data.composite_anchor_key;
  plan->keys_changed = false;
  plan->anchor_changed = false;
  plan->event_index = -1;
}

void FinalizeSelectionPlan(ComponentData& data, CompositeSelectionPlan* plan) {
  if (plan->kind == CompositeSelectionPlanKind::kReplaceKeys ||
      plan->kind == CompositeSelectionPlanKind::kAddKeys) {
    std::sort(plan->keys.begin(), plan->keys.end());
    plan->keys.erase(std::unique(plan->keys.begin(), plan->keys.end()), plan->keys.end());
  }
  plan->anchor_changed = data.composite_has_anchor != plan->has_anchor ||
                         (plan->has_anchor && data.composite_anchor_key != plan->anchor_key);
  switch (plan->kind) {
    case CompositeSelectionPlanKind::kNone:
      plan->keys_changed = false;
      break;
    case CompositeSelectionPlanKind::kReplaceSingle:
      plan->keys_changed = !(data.composite_selected_keys.size() == 1 &&
                             data.composite_selected_keys[0] == plan->single_key);
      break;
    case CompositeSelectionPlanKind::kAddSingle:
      plan->keys_changed = !SelectedContains(data, plan->single_key);
      break;
    case CompositeSelectionPlanKind::kRemoveSingle:
      plan->keys_changed = SelectedContains(data, plan->single_key);
      break;
    case CompositeSelectionPlanKind::kClear:
      plan->keys_changed = !data.composite_selected_keys.empty();
      break;
    case CompositeSelectionPlanKind::kReplaceKeys:
      plan->keys_changed = plan->keys != data.composite_selected_keys;
      break;
    case CompositeSelectionPlanKind::kAddKeys:
      plan->keys_changed = false;
      for (uint64_t key : plan->keys) {
        if (!SelectedContains(data, key)) {
          plan->keys_changed = true;
          break;
        }
      }
      break;
  }
}

wy_status PrepareSelectionPlanStorage(wy_context* ctx, ComponentData& data,
                                      const CompositeSelectionPlan& plan) {
  if (!plan.keys_changed) {
    return WY_OK;
  }
  try {
    size_t final_count = data.composite_selected_keys.size();
    switch (plan.kind) {
      case CompositeSelectionPlanKind::kNone:
        break;
      case CompositeSelectionPlanKind::kReplaceSingle:
        final_count = 1;
        break;
      case CompositeSelectionPlanKind::kAddSingle:
        if (!SelectedContains(data, plan.single_key)) {
          ++final_count;
        }
        break;
      case CompositeSelectionPlanKind::kRemoveSingle:
        if (SelectedContains(data, plan.single_key)) {
          --final_count;
        }
        break;
      case CompositeSelectionPlanKind::kClear:
        final_count = 0;
        break;
      case CompositeSelectionPlanKind::kReplaceKeys:
        final_count = plan.keys.size();
        break;
      case CompositeSelectionPlanKind::kAddKeys:
        final_count = data.composite_selected_keys.size();
        for (uint64_t key : plan.keys) {
          if (!SelectedContains(data, key)) {
            ++final_count;
          }
        }
        break;
    }
    EnsureSelectedCapacity(data, final_count);
    if (final_count > 0) {
      PreparePrimaryKeys(final_count);
    }
  } catch (...) {
    ReportCompositeAllocationFailure(ctx, "composite.selection_prepare");
    return WY_ERR_OUT_OF_MEMORY;
  }
  return WY_OK;
}

void CommitSelectionPlan(wy_context* ctx, wy_node scope, ComponentData& data,
                         const CompositeSelectionPlan& plan) {
  if (plan.keys_changed) {
    switch (plan.kind) {
      case CompositeSelectionPlanKind::kNone:
        break;
      case CompositeSelectionPlanKind::kReplaceSingle:
        SetSingleSelectionKey(data, plan.single_key);
        break;
      case CompositeSelectionPlanKind::kAddSingle:
        SelectedInsert(data, plan.single_key);
        break;
      case CompositeSelectionPlanKind::kRemoveSingle:
        SelectedErase(data, plan.single_key);
        break;
      case CompositeSelectionPlanKind::kClear:
        data.composite_selected_keys.clear();
        break;
      case CompositeSelectionPlanKind::kReplaceKeys:
        data.composite_selected_keys.assign(plan.keys.begin(), plan.keys.end());
        break;
      case CompositeSelectionPlanKind::kAddKeys:
        for (uint64_t key : plan.keys) {
          SelectedInsert(data, key);
        }
        break;
    }
  }
  data.composite_has_anchor = plan.has_anchor;
  data.composite_anchor_key = plan.anchor_key;
  if (plan.keys_changed) {
    MirrorSelection(ctx, scope, data);
    const int64_t count = SelectedCount(ctx, data);
    DispatchSelectionChanged(ctx, scope, count, plan.event_index);
  } else if (plan.anchor_changed) {
    A11yNotifyStructure(ctx, scope);
  }
}

wy_status BuildRangeSelectionKeys(wy_context* ctx, wy_node scope, const ComponentData& data,
                                  int64_t low, int64_t high, std::vector<uint64_t>* keys) {
  keys->clear();
  keys->reserve(static_cast<size_t>(high - low + 1));
  for (int64_t index = low; index <= high; ++index) {
    const wy_node item = data.composite_items[static_cast<size_t>(index)];
    if (ItemNavigable(ctx, scope, item)) {
      keys->push_back(EffectiveKey(ctx, item));
    }
  }
  return WY_OK;
}

void SyncCompositeActiveDescendantFromCache(wy_context* ctx, wy_node scope,
                                            const ComponentData& data) {
  wy_node active = 0;
  if (data.composite_active_key != 0) {
    for (wy_node item : data.composite_items) {
      if (FindNode(ctx, item) != nullptr && EffectiveKey(ctx, item) == data.composite_active_key) {
        active = item;
        break;
      }
    }
  }
  SyncCompositeActiveDescendantHandle(ctx, scope, active);
}

wy_status SetActiveKeyInternal(wy_context* ctx, wy_node scope_id, uint64_t new_key,
                               bool focus_target, bool apply_follow_focus, bool extend_selection,
                               bool clear_typeahead, bool follow_when_unchanged = false,
                               int64_t* out_new_index = nullptr) {
  if (out_new_index != nullptr) {
    *out_new_index = -1;
  }
  ComponentData* data = DataFor(ctx, scope_id);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_INVALID_STATE;
  }
  try {
    RefreshItems(ctx, scope_id, *data);
    const int64_t old_index = ActiveIndexInItems(ctx, *data);
    const uint64_t old_key = data->composite_active_key;
    int64_t new_index = -1;
    wy_node target = 0;
    if (new_key != 0) {
      new_index = FirstIndexForKey(ctx, *data, new_key);
      if (new_index < 0) {
        return WY_ERR_INVALID_STATE;
      }
      target = data->composite_items[static_cast<size_t>(new_index)];
      if (!ItemNavigable(ctx, scope_id, target)) {
        return WY_ERR_INVALID_STATE;
      }
    }
    const bool active_will_change = new_key != old_key;
    const bool will_follow = apply_follow_focus && (active_will_change || follow_when_unchanged) &&
                             new_key != 0 && data->composite_follow_focus &&
                             data->composite_selection_mode != WY_COMPOSITE_SELECTION_NONE;
    CompositeSelectionPlan plan;
    BaseSelectionPlan(*data, &plan);
    if (will_follow) {
      plan.event_index = new_index;
      if (data->composite_selection_mode == WY_COMPOSITE_SELECTION_SINGLE) {
        plan.kind = CompositeSelectionPlanKind::kReplaceSingle;
        plan.single_key = new_key;
        plan.has_anchor = false;
        plan.anchor_key = 0;
      } else if (data->composite_selection_mode == WY_COMPOSITE_SELECTION_MULTIPLE) {
        if (!SelectedContains(*data, new_key)) {
          plan.kind = CompositeSelectionPlanKind::kAddSingle;
          plan.single_key = new_key;
          plan.has_anchor = true;
          plan.anchor_key = new_key;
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
          plan.kind = CompositeSelectionPlanKind::kReplaceSingle;
          plan.single_key = new_key;
          plan.has_anchor = true;
          plan.anchor_key = new_key;
        } else {
          plan.kind = CompositeSelectionPlanKind::kReplaceKeys;
          plan.has_anchor = true;
          plan.anchor_key = data->composite_anchor_key;
          const int64_t low = std::min(anchor_index, new_index);
          const int64_t high = std::max(anchor_index, new_index);
          (void)BuildRangeSelectionKeys(ctx, scope_id, *data, low, high, &plan.keys);
        }
      }
      FinalizeSelectionPlan(*data, &plan);
      if (plan.keys_changed) {
        const wy_status storage_status = PrepareSelectionPlanStorage(ctx, *data, plan);
        if (storage_status != WY_OK) {
          return storage_status;
        }
      }
    }
    if (active_will_change || (will_follow && plan.keys_changed)) {
      const wy_status event_status = PrepareComponentEventDispatch(ctx);
      if (event_status != WY_OK) {
        return event_status;
      }
    }
    if (active_will_change) {
      data->composite_active_key = new_key;
      if (clear_typeahead) {
        ClearTypeahead(*data);
      }
      SyncCompositeActiveDescendantHandle(ctx, scope_id, target);
      DispatchActiveChanged(ctx, scope_id, new_index, old_index);
      data = DataFor(ctx, scope_id);
      if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE ||
          data->composite_active_key != new_key) {
        return WY_OK;
      }
    }
    if (focus_target && new_key != 0) {
      if (target == 0 || FindNode(ctx, target) == nullptr || EffectiveKey(ctx, target) != new_key ||
          !ItemNavigable(ctx, scope_id, target)) {
        return WY_ERR_INVALID_STATE;
      }
      if (ctx->focused != target) {
        FocusNode(ctx, target);
        data = DataFor(ctx, scope_id);
        if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE ||
            data->composite_active_key != new_key) {
          return WY_OK;
        }
      }
    }
    if (will_follow && (plan.keys_changed || plan.anchor_changed)) {
      CommitSelectionPlan(ctx, scope_id, *data, plan);
    }
    if (out_new_index != nullptr) {
      *out_new_index = new_index;
    }
    return WY_OK;
  } catch (...) {
    ReportCompositeAllocationFailure(ctx, "composite.active_update");
    return WY_ERR_OUT_OF_MEMORY;
  }
}

wy_status SetActiveIndexInternal(wy_context* ctx, wy_node scope, int64_t index, bool focus_target,
                                 bool apply_follow_focus, bool extend_selection,
                                 bool clear_typeahead, bool follow_when_unchanged = false) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  try {
    RefreshItems(ctx, scope, *data);
    if (index < -1 || index >= static_cast<int64_t>(data->composite_items.size())) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    if (index == -1) {
      return SetActiveKeyInternal(ctx, scope, 0, false, false, false, clear_typeahead);
    }
    const wy_node item = data->composite_items[static_cast<size_t>(index)];
    if (!ItemNavigable(ctx, scope, item)) {
      return WY_ERR_INVALID_STATE;
    }
    const uint64_t key = EffectiveKey(ctx, item);
    return SetActiveKeyInternal(ctx, scope, key, focus_target, apply_follow_focus, extend_selection,
                                clear_typeahead, follow_when_unchanged);
  } catch (...) {
    ReportCompositeAllocationFailure(ctx, "composite.active_index");
    return WY_ERR_OUT_OF_MEMORY;
  }
}

wy_status MoveActiveStep(wy_context* ctx, wy_node scope, int64_t delta, bool extend_selection) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  try {
    RefreshItems(ctx, scope, *data);
    const int64_t from = ActiveIndexInItems(ctx, *data);
    const int64_t target = FindNavigableTarget(ctx, scope, *data, from, delta);
    if (target < 0) {
      return WY_OK;
    }
    return SetActiveIndexInternal(ctx, scope, target, true, true, extend_selection, true);
  } catch (...) {
    ReportCompositeAllocationFailure(ctx, "composite.navigation");
    return WY_ERR_OUT_OF_MEMORY;
  }
}

wy_status MoveActiveEdge(wy_context* ctx, wy_node scope, bool last, bool extend_selection) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  try {
    RefreshItems(ctx, scope, *data);
    const int64_t target = FindEdgeTarget(ctx, scope, *data, last);
    if (target < 0) {
      return WY_OK;
    }
    return SetActiveIndexInternal(ctx, scope, target, true, true, extend_selection, true);
  } catch (...) {
    ReportCompositeAllocationFailure(ctx, "composite.navigation");
    return WY_ERR_OUT_OF_MEMORY;
  }
}

wy_status MoveActivePage(wy_context* ctx, wy_node scope, int64_t direction, bool extend_selection) {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  try {
    RefreshItems(ctx, scope, *data);
    const int64_t from = ActiveIndexInItems(ctx, *data);
    const int64_t target = FindPageTarget(ctx, scope, *data, from, direction);
    if (target < 0) {
      return WY_OK;
    }
    return SetActiveIndexInternal(ctx, scope, target, true, true, extend_selection, true);
  } catch (...) {
    ReportCompositeAllocationFailure(ctx, "composite.navigation");
    return WY_ERR_OUT_OF_MEMORY;
  }
}

wy_status MoveActiveForSelection(wy_context* ctx, wy_node scope, uint64_t key) {
  return SetActiveKeyInternal(ctx, scope, key, true, false, false, true);
}

wy_status SelectAction(wy_context* ctx, wy_node scope, int64_t index, int64_t mode) try {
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
  const wy_node item = data->composite_items[static_cast<size_t>(index)];
  if (!ItemNavigable(ctx, scope, item)) {
    return WY_ERR_INVALID_STATE;
  }
  const uint64_t key = EffectiveKey(ctx, item);
  const int32_t selection_mode = data->composite_selection_mode;
  CompositeSelectionPlan plan;
  BaseSelectionPlan(*data, &plan);
  plan.event_index = index;
  if (selection_mode == WY_COMPOSITE_SELECTION_SINGLE) {
    plan.has_anchor = false;
    plan.anchor_key = 0;
    if (mode == 1 && data->composite_selected_keys.size() == 1 && SelectedContains(*data, key)) {
      plan.kind = CompositeSelectionPlanKind::kClear;
    } else {
      plan.kind = CompositeSelectionPlanKind::kReplaceSingle;
      plan.single_key = key;
    }
  } else if (selection_mode == WY_COMPOSITE_SELECTION_MULTIPLE) {
    if (mode == 0) {
      plan.kind = CompositeSelectionPlanKind::kReplaceSingle;
      plan.single_key = key;
      plan.has_anchor = true;
      plan.anchor_key = key;
    } else if (mode == 1) {
      if (SelectedContains(*data, key)) {
        plan.kind = CompositeSelectionPlanKind::kRemoveSingle;
        plan.single_key = key;
        if (plan.has_anchor && plan.anchor_key == key) {
          plan.has_anchor = false;
          plan.anchor_key = 0;
        }
      } else {
        plan.kind = CompositeSelectionPlanKind::kAddSingle;
        plan.single_key = key;
        plan.has_anchor = true;
        plan.anchor_key = key;
      }
    } else {
      int64_t anchor_index = -1;
      if (plan.has_anchor) {
        anchor_index = FirstIndexForKey(ctx, *data, plan.anchor_key);
      }
      if (anchor_index < 0) {
        plan.kind = CompositeSelectionPlanKind::kReplaceSingle;
        plan.single_key = key;
        plan.has_anchor = true;
        plan.anchor_key = key;
      } else {
        const int64_t low = std::min(anchor_index, index);
        const int64_t high = std::max(anchor_index, index);
        plan.kind = CompositeSelectionPlanKind::kAddKeys;
        (void)BuildRangeSelectionKeys(ctx, scope, *data, low, high, &plan.keys);
      }
    }
  } else if (selection_mode == WY_COMPOSITE_SELECTION_RANGE) {
    if (mode == 2) {
      int64_t anchor_index = -1;
      if (plan.has_anchor) {
        anchor_index = FirstIndexForKey(ctx, *data, plan.anchor_key);
        if (anchor_index >= 0 &&
            !ItemNavigable(ctx, scope, data->composite_items[static_cast<size_t>(anchor_index)])) {
          anchor_index = -1;
        }
      }
      if (anchor_index < 0) {
        plan.kind = CompositeSelectionPlanKind::kReplaceSingle;
        plan.single_key = key;
        plan.has_anchor = true;
        plan.anchor_key = key;
      } else {
        const int64_t low = std::min(anchor_index, index);
        const int64_t high = std::max(anchor_index, index);
        plan.kind = CompositeSelectionPlanKind::kReplaceKeys;
        (void)BuildRangeSelectionKeys(ctx, scope, *data, low, high, &plan.keys);
      }
    } else {
      plan.kind = CompositeSelectionPlanKind::kReplaceSingle;
      plan.single_key = key;
      plan.has_anchor = true;
      plan.anchor_key = key;
    }
  }
  FinalizeSelectionPlan(*data, &plan);
  bool target_selected_after = false;
  switch (plan.kind) {
    case CompositeSelectionPlanKind::kReplaceSingle:
    case CompositeSelectionPlanKind::kAddSingle:
      target_selected_after = plan.single_key == key;
      break;
    case CompositeSelectionPlanKind::kReplaceKeys:
    case CompositeSelectionPlanKind::kAddKeys:
      target_selected_after = std::binary_search(plan.keys.begin(), plan.keys.end(), key);
      break;
    case CompositeSelectionPlanKind::kRemoveSingle:
    case CompositeSelectionPlanKind::kClear:
      target_selected_after = false;
      break;
    case CompositeSelectionPlanKind::kNone:
      target_selected_after = SelectedContains(*data, key);
      break;
  }
  const bool follow_active = data->composite_follow_selection && target_selected_after;
  if (plan.keys_changed) {
    const wy_status storage_status = PrepareSelectionPlanStorage(ctx, *data, plan);
    if (storage_status != WY_OK) {
      return storage_status;
    }
  }
  if (follow_active || plan.keys_changed) {
    const wy_status event_status = PrepareComponentEventDispatch(ctx);
    if (event_status != WY_OK) {
      return event_status;
    }
  }
  if (follow_active) {
    const wy_status active_status = MoveActiveForSelection(ctx, scope, key);
    if (active_status != WY_OK) {
      return active_status;
    }
    data = DataFor(ctx, scope);
    if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
      return WY_OK;
    }
    const int64_t current_index = FirstIndexForKey(ctx, *data, key);
    if (current_index < 0) {
      return WY_OK;
    }
    plan.event_index = current_index;
  }
  if (plan.keys_changed || plan.anchor_changed) {
    CommitSelectionPlan(ctx, scope, *data, plan);
  }
  return WY_OK;
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.select");
  return WY_ERR_OUT_OF_MEMORY;
}

wy_status SelectAllAction(wy_context* ctx, wy_node scope) try {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  if (data->composite_selection_mode != WY_COMPOSITE_SELECTION_MULTIPLE &&
      data->composite_selection_mode != WY_COMPOSITE_SELECTION_RANGE) {
    return WY_ERR_UNSUPPORTED;
  }
  RefreshItems(ctx, scope, *data);
  CompositeSelectionPlan plan;
  BaseSelectionPlan(*data, &plan);
  plan.kind = CompositeSelectionPlanKind::kReplaceKeys;
  plan.event_index = -1;
  plan.keys.reserve(data->composite_items.size());
  uint64_t first_key = 0;
  for (wy_node item : data->composite_items) {
    if (ItemNavigable(ctx, scope, item)) {
      const uint64_t key = EffectiveKey(ctx, item);
      if (first_key == 0) {
        first_key = key;
      }
      plan.keys.push_back(key);
    }
  }
  if (data->composite_selection_mode == WY_COMPOSITE_SELECTION_RANGE) {
    plan.has_anchor = first_key != 0;
    plan.anchor_key = first_key;
  }
  FinalizeSelectionPlan(*data, &plan);
  if (plan.keys_changed) {
    const wy_status storage_status = PrepareSelectionPlanStorage(ctx, *data, plan);
    if (storage_status != WY_OK) {
      return storage_status;
    }
    const wy_status event_status = PrepareComponentEventDispatch(ctx);
    if (event_status != WY_OK) {
      return event_status;
    }
  }
  if (plan.keys_changed || plan.anchor_changed) {
    CommitSelectionPlan(ctx, scope, *data, plan);
  }
  return WY_OK;
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.select_all");
  return WY_ERR_OUT_OF_MEMORY;
}

wy_status ClearSelectionAction(wy_context* ctx, wy_node scope) try {
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  if (data->composite_selection_mode == WY_COMPOSITE_SELECTION_NONE) {
    return WY_OK;
  }
  CompositeSelectionPlan plan;
  BaseSelectionPlan(*data, &plan);
  plan.kind = CompositeSelectionPlanKind::kClear;
  plan.has_anchor = false;
  plan.anchor_key = 0;
  plan.event_index = -1;
  FinalizeSelectionPlan(*data, &plan);
  if (plan.keys_changed) {
    const wy_status storage_status = PrepareSelectionPlanStorage(ctx, *data, plan);
    if (storage_status != WY_OK) {
      return storage_status;
    }
    const wy_status event_status = PrepareComponentEventDispatch(ctx);
    if (event_status != WY_OK) {
      return event_status;
    }
  }
  if (plan.keys_changed || plan.anchor_changed) {
    CommitSelectionPlan(ctx, scope, *data, plan);
  }
  return WY_OK;
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.clear_selection");
  return WY_ERR_OUT_OF_MEMORY;
}

wy_status TypeaheadAction(wy_context* ctx, wy_node scope, std::string_view text) try {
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
    return SetActiveIndexInternal(ctx, scope, target, true, true, false, true);
  }
  return WY_OK;
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.typeahead");
  return WY_ERR_OUT_OF_MEMORY;
}

wy_status ChangeSelectionMode(wy_context* ctx, wy_node scope, ComponentData& data,
                              int32_t mode) try {
  if (data.composite_selection_mode == mode) {
    return WY_OK;
  }
  if (mode == WY_COMPOSITE_SELECTION_NONE) {
    CompositeSelectionPlan plan;
    BaseSelectionPlan(data, &plan);
    plan.kind = CompositeSelectionPlanKind::kClear;
    plan.has_anchor = false;
    plan.anchor_key = 0;
    plan.event_index = -1;
    FinalizeSelectionPlan(data, &plan);
    if (plan.keys_changed) {
      RefreshItems(ctx, scope, data);
      const wy_status storage_status = PrepareSelectionPlanStorage(ctx, data, plan);
      if (storage_status != WY_OK) {
        return storage_status;
      }
      const wy_status event_status = PrepareComponentEventDispatch(ctx);
      if (event_status != WY_OK) {
        return event_status;
      }
    }
    data.composite_selection_mode = mode;
    if (plan.keys_changed || plan.anchor_changed) {
      CommitSelectionPlan(ctx, scope, data, plan);
    }
    return WY_OK;
  }
  if (mode == WY_COMPOSITE_SELECTION_SINGLE) {
    CompositeSelectionPlan plan;
    BaseSelectionPlan(data, &plan);
    plan.has_anchor = false;
    plan.anchor_key = 0;
    plan.event_index = -1;
    if (data.composite_selected_keys.size() > 1) {
      RefreshItems(ctx, scope, data);
      uint64_t keep = data.composite_selected_keys.front();
      for (wy_node item : data.composite_items) {
        const uint64_t key = EffectiveKey(ctx, item);
        if (SelectedContains(data, key)) {
          keep = key;
          break;
        }
      }
      plan.kind = CompositeSelectionPlanKind::kReplaceSingle;
      plan.single_key = keep;
      FinalizeSelectionPlan(data, &plan);
      if (plan.keys_changed) {
        const wy_status storage_status = PrepareSelectionPlanStorage(ctx, data, plan);
        if (storage_status != WY_OK) {
          return storage_status;
        }
        const wy_status event_status = PrepareComponentEventDispatch(ctx);
        if (event_status != WY_OK) {
          return event_status;
        }
      }
    } else {
      FinalizeSelectionPlan(data, &plan);
    }
    data.composite_selection_mode = mode;
    if (plan.keys_changed || plan.anchor_changed) {
      CommitSelectionPlan(ctx, scope, data, plan);
    }
    return WY_OK;
  }
  if (mode == WY_COMPOSITE_SELECTION_MULTIPLE) {
    // MULTIPLE retains a valid anchor for anchored EXTEND_RANGE semantics.
    data.composite_selection_mode = mode;
    return WY_OK;
  }
  // Entering RANGE normalizes selection/anchor to one contiguous interval.
  RefreshItems(ctx, scope, data);
  uint64_t target_key = 0;
  for (wy_node item : data.composite_items) {
    const uint64_t key = EffectiveKey(ctx, item);
    if (SelectedContains(data, key)) {
      target_key = key;
      break;
    }
  }
  CompositeSelectionPlan plan;
  BaseSelectionPlan(data, &plan);
  plan.event_index = -1;
  if (target_key != 0) {
    plan.kind = CompositeSelectionPlanKind::kReplaceSingle;
    plan.single_key = target_key;
    plan.has_anchor = true;
    plan.anchor_key = target_key;
  } else {
    plan.kind = CompositeSelectionPlanKind::kClear;
    plan.has_anchor = false;
    plan.anchor_key = 0;
  }
  FinalizeSelectionPlan(data, &plan);
  if (plan.keys_changed) {
    const wy_status storage_status = PrepareSelectionPlanStorage(ctx, data, plan);
    if (storage_status != WY_OK) {
      return storage_status;
    }
    const wy_status event_status = PrepareComponentEventDispatch(ctx);
    if (event_status != WY_OK) {
      return event_status;
    }
  }
  data.composite_selection_mode = mode;
  if (plan.keys_changed || plan.anchor_changed) {
    CommitSelectionPlan(ctx, scope, data, plan);
  }
  return WY_OK;
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.selection_mode");
  return WY_ERR_OUT_OF_MEMORY;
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

void ReportCompositeAllocationFailure(wy_context* ctx, const char* operation) {
  wenyi::SetStructuredError(ctx, WY_ERR_OUT_OF_MEMORY, "composite allocation failed",
                            WY_DOMAIN_MEMORY, 1, 2, operation == nullptr ? "composite" : operation);
}

wy_status FindOwningCompositeScope(wy_context* ctx, wy_node item, wy_node* scope_out,
                                   int64_t* index_out) {
  if (scope_out != nullptr) {
    *scope_out = 0;
  }
  if (index_out != nullptr) {
    *index_out = -1;
  }
  if (ctx == nullptr || item == 0 || scope_out == nullptr || index_out == nullptr) {
    return WY_OK;
  }
  wy_node cursor = item;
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
      for (size_t index = 0; index < scope_data->composite_items.size(); ++index) {
        if (scope_data->composite_items[index] == item) {
          *scope_out = parent;
          *index_out = static_cast<int64_t>(index);
          return WY_OK;
        }
      }
    }
    cursor = parent;
  }
  return WY_OK;
}

struct CandidateReconcilePlan {
  wy_node scope = 0;
  ComponentData* data = nullptr;
  std::vector<wy_node> new_items;
  std::vector<uint64_t> surviving_keys;
  std::vector<uint64_t> new_selected_keys;
  uint64_t old_active_key = 0;
  uint64_t new_active_key = 0;
  int64_t old_active_index = -1;
  int64_t new_active_index = -1;
  bool new_has_anchor = false;
  uint64_t new_anchor_key = 0;
  bool active_changed = false;
  bool selection_changed = false;
};

wy_status ReconcileCandidateScopesInternal(wy_context* ctx, const std::vector<wy_node>& scopes) {
  std::vector<CandidateReconcilePlan> plans;
  plans.reserve(scopes.size());
  bool any_events = false;
  for (wy_node scope : scopes) {
    ComponentData* data = DataFor(ctx, scope);
    if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
      continue;
    }
    ComponentData& scope_data = *data;
    CandidateReconcilePlan plan;
    plan.scope = scope;
    plan.data = data;
    const std::vector<wy_node>& old_items = scope_data.composite_items;
    plan.old_active_key = scope_data.composite_active_key;
    plan.old_active_index = ActiveIndexInItems(ctx, scope_data);
    plan.new_items.reserve(old_items.size() + 1);
    CollectCandidateItems(ctx, scope, scope_data, &plan.new_items);

    plan.surviving_keys.reserve(plan.new_items.size());
    for (wy_node item : plan.new_items) {
      plan.surviving_keys.push_back(EffectiveKey(ctx, item));
    }
    std::sort(plan.surviving_keys.begin(), plan.surviving_keys.end());
    plan.surviving_keys.erase(std::unique(plan.surviving_keys.begin(), plan.surviving_keys.end()),
                              plan.surviving_keys.end());

    plan.new_selected_keys.assign(scope_data.composite_selected_keys.begin(),
                                  scope_data.composite_selected_keys.end());
    size_t write = 0;
    for (uint64_t key : plan.new_selected_keys) {
      if (std::binary_search(plan.surviving_keys.begin(), plan.surviving_keys.end(), key)) {
        plan.new_selected_keys[write++] = key;
      }
    }
    plan.new_selected_keys.resize(write);
    plan.selection_changed = plan.new_selected_keys != scope_data.composite_selected_keys;
    if (!plan.selection_changed && !plan.new_selected_keys.empty()) {
      for (uint64_t key : plan.new_selected_keys) {
        wy_node old_first = 0;
        for (wy_node item : old_items) {
          if (EffectiveKey(ctx, item) == key) {
            old_first = item;
            break;
          }
        }
        if (old_first != 0 && std::find(plan.new_items.begin(), plan.new_items.end(), old_first) ==
                                  plan.new_items.end()) {
          plan.selection_changed = true;
          break;
        }
      }
    }

    plan.new_active_key = plan.old_active_key;
    if (plan.old_active_key != 0 &&
        !std::binary_search(plan.surviving_keys.begin(), plan.surviving_keys.end(),
                            plan.old_active_key)) {
      wy_node next_item = 0;
      wy_node previous_item = 0;
      if (plan.old_active_index >= 0) {
        for (size_t new_index = 0; new_index < plan.new_items.size(); ++new_index) {
          const wy_node item = plan.new_items[new_index];
          if (!ItemNavigable(ctx, scope, item)) {
            continue;
          }
          const auto old_position = std::find(old_items.begin(), old_items.end(), item);
          if (old_position == old_items.end()) {
            continue;
          }
          const int64_t old_index = static_cast<int64_t>(old_position - old_items.begin());
          if (old_index > plan.old_active_index && next_item == 0) {
            next_item = item;
          }
          if (old_index < plan.old_active_index) {
            previous_item = item;
          }
        }
      } else {
        plan.new_active_key = 0;
      }
      if (plan.new_active_key != 0) {
        const wy_node replacement = next_item != 0 ? next_item : previous_item;
        plan.new_active_key = replacement != 0 ? EffectiveKey(ctx, replacement) : 0;
      }
    }
    if (plan.new_active_key != 0) {
      for (size_t index = 0; index < plan.new_items.size(); ++index) {
        if (EffectiveKey(ctx, plan.new_items[index]) == plan.new_active_key) {
          plan.new_active_index = static_cast<int64_t>(index);
          break;
        }
      }
      if (plan.new_active_index < 0) {
        plan.new_active_key = 0;
      }
    }

    plan.new_has_anchor = scope_data.composite_has_anchor;
    plan.new_anchor_key = scope_data.composite_anchor_key;
    if (plan.new_has_anchor &&
        ((scope_data.composite_selection_mode != WY_COMPOSITE_SELECTION_RANGE &&
          scope_data.composite_selection_mode != WY_COMPOSITE_SELECTION_MULTIPLE) ||
         !std::binary_search(plan.surviving_keys.begin(), plan.surviving_keys.end(),
                             plan.new_anchor_key))) {
      plan.new_has_anchor = false;
      plan.new_anchor_key = 0;
    }

    PreparePrimaryKeys(plan.new_selected_keys.size());
    EnsureSelectedCapacity(scope_data, plan.new_selected_keys.size());
    plan.active_changed = plan.new_active_key != plan.old_active_key ||
                          plan.old_active_index != plan.new_active_index;
    if (plan.active_changed || plan.selection_changed) {
      any_events = true;
    }
    plans.push_back(std::move(plan));
  }

  if (any_events) {
    const wy_status event_status = PrepareComponentEventDispatch(ctx);
    if (event_status != WY_OK) {
      return event_status;
    }
  }

  for (CandidateReconcilePlan& plan : plans) {
    ComponentData& scope_data = *plan.data;
    for (wy_node item : scope_data.composite_items) {
      ApplyItemSelectedState(ctx, item, false);
    }
    scope_data.composite_items.swap(plan.new_items);
    scope_data.composite_selected_keys.assign(plan.new_selected_keys.begin(),
                                              plan.new_selected_keys.end());
    scope_data.composite_active_key = plan.new_active_key;
    scope_data.composite_has_anchor = plan.new_has_anchor;
    scope_data.composite_anchor_key = plan.new_anchor_key;
    SyncCompositeActiveDescendantFromCache(ctx, plan.scope, scope_data);
    MirrorSelection(ctx, plan.scope, scope_data);
    if (plan.active_changed) {
      QueueDeferredActive(scope_data, plan.old_active_index, plan.new_active_index);
    }
    if (plan.selection_changed) {
      QueueDeferredSelection(scope_data);
    }
  }
  if (any_events) {
    CompositeDispatchPendingEvents(ctx);
  }
  return WY_OK;
}

}  // namespace

wy_status CompositeSetItemSelectedProperty(wy_context* ctx, wy_node item, bool selected) try {
  if (ctx == nullptr || FindNode(ctx, item) == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  wy_node scope = 0;
  int64_t item_index = -1;
  (void)FindOwningCompositeScope(ctx, item, &scope, &item_index);
  if (scope == 0) {
    ApplyItemSelectedState(ctx, item, selected);
    return WY_OK;
  }
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    ApplyItemSelectedState(ctx, item, selected);
    return WY_OK;
  }
  if (data->composite_selection_mode == WY_COMPOSITE_SELECTION_NONE) {
    if (selected) {
      return WY_ERR_UNSUPPORTED;
    }
    ApplyItemSelectedState(ctx, item, false);
    return WY_OK;
  }
  if (selected && !ItemNavigable(ctx, scope, item)) {
    return WY_ERR_INVALID_STATE;
  }
  const uint64_t key = EffectiveKey(ctx, item);
  CompositeSelectionPlan plan;
  BaseSelectionPlan(*data, &plan);
  plan.event_index = item_index;
  const bool is_primary =
      SelectedContains(*data, key) && FirstIndexForKey(ctx, *data, key) == item_index;
  switch (data->composite_selection_mode) {
    case WY_COMPOSITE_SELECTION_SINGLE:
      plan.has_anchor = false;
      plan.anchor_key = 0;
      if (selected) {
        plan.kind = CompositeSelectionPlanKind::kReplaceSingle;
        plan.single_key = key;
      } else if (is_primary) {
        plan.kind = CompositeSelectionPlanKind::kClear;
      }
      break;
    case WY_COMPOSITE_SELECTION_MULTIPLE:
      if (selected) {
        if (!SelectedContains(*data, key)) {
          plan.kind = CompositeSelectionPlanKind::kAddSingle;
          plan.single_key = key;
          plan.has_anchor = true;
          plan.anchor_key = key;
        }
      } else if (is_primary) {
        plan.kind = CompositeSelectionPlanKind::kRemoveSingle;
        plan.single_key = key;
        if (plan.has_anchor && plan.anchor_key == key) {
          plan.has_anchor = false;
          plan.anchor_key = 0;
        }
      }
      break;
    case WY_COMPOSITE_SELECTION_RANGE:
      if (selected) {
        if (!is_primary) {
          plan.kind = CompositeSelectionPlanKind::kReplaceSingle;
          plan.single_key = key;
          plan.has_anchor = true;
          plan.anchor_key = key;
        }
      } else if (is_primary) {
        plan.kind = CompositeSelectionPlanKind::kClear;
        plan.has_anchor = false;
        plan.anchor_key = 0;
      }
      break;
    default:
      break;
  }
  FinalizeSelectionPlan(*data, &plan);
  const bool follow_active = selected && data->composite_follow_selection;
  if (plan.keys_changed) {
    const wy_status storage_status = PrepareSelectionPlanStorage(ctx, *data, plan);
    if (storage_status != WY_OK) {
      return storage_status;
    }
  }
  if (follow_active || plan.keys_changed) {
    const wy_status event_status = PrepareComponentEventDispatch(ctx);
    if (event_status != WY_OK) {
      return event_status;
    }
  }
  if (follow_active) {
    const wy_status active_status = SetActiveKeyInternal(ctx, scope, key, true, false, false, true);
    if (active_status != WY_OK) {
      return active_status;
    }
    data = DataFor(ctx, scope);
    if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE || FindNode(ctx, item) == nullptr) {
      return WY_OK;
    }
    int64_t current_index = -1;
    for (size_t index = 0; index < data->composite_items.size(); ++index) {
      if (data->composite_items[index] == item) {
        current_index = static_cast<int64_t>(index);
        break;
      }
    }
    if (current_index < 0) {
      return WY_OK;
    }
    plan.event_index = current_index;
  }
  if (plan.keys_changed || plan.anchor_changed) {
    CommitSelectionPlan(ctx, scope, *data, plan);
  }
  return WY_OK;
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.selected");
  return WY_ERR_OUT_OF_MEMORY;
}

wy_status CompositePrepareCandidateChange(wy_context* ctx, wy_node scope) try {
  ComponentData* data = DataFor(ctx, scope);
  if (data != nullptr && data->type_id == WY_TYPE_FOCUS_SCOPE) {
    RefreshItems(ctx, scope, *data);
  }
  return WY_OK;
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.candidates_prepare");
  return WY_ERR_OUT_OF_MEMORY;
}

wy_status CompositeReconcileCandidates(wy_context* ctx, wy_node scope) try {
  std::vector<wy_node> scopes;
  scopes.push_back(scope);
  return ReconcileCandidateScopesInternal(ctx, scopes);
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.candidates_reconcile");
  return WY_ERR_OUT_OF_MEMORY;
}

wy_status CompositePrepareItemCandidateChange(wy_context* ctx, wy_node item) try {
  wy_node cursor = item;
  for (int depth = 0; cursor != 0 && depth < 4096; ++depth) {
    const Node* node = FindNode(ctx, cursor);
    if (node == nullptr) {
      break;
    }
    const wy_node parent = node->parent;
    if (parent == 0) {
      break;
    }
    if (ComponentData* data = DataFor(ctx, parent);
        data != nullptr && data->type_id == WY_TYPE_FOCUS_SCOPE) {
      RefreshItems(ctx, parent, *data);
    }
    cursor = parent;
  }
  return WY_OK;
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.item_candidates_prepare");
  return WY_ERR_OUT_OF_MEMORY;
}

wy_status CompositeReconcileItemCandidates(wy_context* ctx, wy_node item) try {
  std::vector<wy_node> scopes;
  wy_node cursor = item;
  for (int depth = 0; cursor != 0 && depth < 4096; ++depth) {
    const Node* node = FindNode(ctx, cursor);
    if (node == nullptr) {
      break;
    }
    const wy_node parent = node->parent;
    if (parent == 0) {
      break;
    }
    if (ComponentData* data = DataFor(ctx, parent);
        data != nullptr && data->type_id == WY_TYPE_FOCUS_SCOPE) {
      scopes.push_back(parent);
    }
    cursor = parent;
  }
  if (scopes.empty()) {
    return WY_OK;
  }
  return ReconcileCandidateScopesInternal(ctx, scopes);
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.item_candidates_reconcile");
  return WY_ERR_OUT_OF_MEMORY;
}

wy_status CompositeSetProperty(wy_context* ctx, wy_node scope, uint32_t prop,
                               const wy_value& value) try {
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
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.set_property");
  return WY_ERR_OUT_OF_MEMORY;
}

wy_status CompositeSetItemKeyProperty(wy_context* ctx, wy_node item, const wy_value& value) try {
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
  // Preflight every owning scope before mutating any key mapping or item state.
  wy_node preflight_cursor = item;
  while (preflight_cursor != 0) {
    const Node* node = FindNode(ctx, preflight_cursor);
    if (node == nullptr) {
      break;
    }
    if (ComponentData* scope_data = DataFor(ctx, preflight_cursor);
        scope_data != nullptr && scope_data->type_id == WY_TYPE_FOCUS_SCOPE) {
      RefreshItems(ctx, preflight_cursor, *scope_data);
      if (!scope_data->composite_selected_keys.empty()) {
        PreparePrimaryKeys(scope_data->composite_selected_keys.size());
      }
    }
    preflight_cursor = node->parent;
  }

  wy_node cursor = item;
  while (cursor != 0) {
    const Node* node = FindNode(ctx, cursor);
    if (node == nullptr) {
      break;
    }
    if (ComponentData* scope_data = DataFor(ctx, cursor);
        scope_data != nullptr && scope_data->type_id == WY_TYPE_FOCUS_SCOPE) {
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
      MirrorSelection(ctx, cursor, *scope_data);
    }
    cursor = node->parent;
  }
  return WY_OK;
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.item_key");
  return WY_ERR_OUT_OF_MEMORY;
}

wy_status CompositeActiveIndexChecked(wy_context* ctx, wy_node scope, int64_t* out) try {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = -1;
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  RefreshItems(ctx, scope, *data);
  *out = ActiveIndexInItems(ctx, *data);
  return WY_OK;
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.active_index");
  return WY_ERR_OUT_OF_MEMORY;
}

wy_status CompositeFocusIndexChecked(wy_context* ctx, wy_node scope, int64_t* out) try {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = -1;
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
  }
  RefreshItems(ctx, scope, *data);
  const int64_t active = ActiveIndexInItems(ctx, *data);
  *out = active >= 0 ? active : LegacyFocusIndex(ctx, scope, *data);
  return WY_OK;
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.focus_index");
  return WY_ERR_OUT_OF_MEMORY;
}

int64_t CompositeActiveIndex(wy_context* ctx, wy_node scope) {
  int64_t index = -1;
  if (CompositeActiveIndexChecked(ctx, scope, &index) != WY_OK) {
    return -1;
  }
  return index;
}

int64_t CompositeFocusIndex(wy_context* ctx, wy_node scope) {
  int64_t index = -1;
  if (CompositeFocusIndexChecked(ctx, scope, &index) != WY_OK) {
    return -1;
  }
  return index;
}

wy_status CompositeFillState(wy_context* ctx, wy_node scope, wy_composite_state* out) try {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
    return WY_ERR_UNSUPPORTED;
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
  return WY_OK;
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.query_state");
  return WY_ERR_OUT_OF_MEMORY;
}

wy_status CompositeFillItem(wy_context* ctx, wy_node scope, int64_t index,
                            wy_composite_item* out) try {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ComponentData* data = DataFor(ctx, scope);
  if (data == nullptr || data->type_id != WY_TYPE_FOCUS_SCOPE) {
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
  const int64_t focused_item = FocusIndexInItems(ctx, *data);
  uint32_t flags = 0;
  if (focused_item == index) {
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
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.query_item");
  return WY_ERR_OUT_OF_MEMORY;
}

wy_status CompositeInvokeAction(wy_context* ctx, wy_node scope, uint32_t action,
                                const wy_value* args, uint32_t argc) try {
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
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.invoke");
  return WY_ERR_OUT_OF_MEMORY;
}

void CompositeHandleFocusChanged(wy_context* ctx, wy_node focus) {
  if (ctx == nullptr || ctx->app.components == nullptr || focus == 0) {
    return;
  }
  try {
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
        const int64_t focused_index = FocusIndexInItems(ctx, *scope_data);
        if (focused_index >= 0) {
          const wy_node focused_item =
              scope_data->composite_items[static_cast<size_t>(focused_index)];
          if (ItemNavigable(ctx, parent, focused_item)) {
            const uint64_t key = EffectiveKey(ctx, focused_item);
            if (scope_data->composite_active_key != key) {
              (void)SetActiveKeyInternal(ctx, parent, key, false, true, false, true);
            }
          }
        }
      }
      cursor = parent;
    }
  } catch (...) {
    ReportCompositeAllocationFailure(ctx, "composite.focus_changed");
  }
}

bool CompositeHandleKeyEvent(wy_context* ctx, const DebugEvent& event, wy_node focused) try {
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
  char next_char[4] = {};
  const size_t next_char_length = EncodeFoldedCodepoint(static_cast<uint32_t>(key), next_char);
  const bool repeats_last =
      data->composite_typeahead_text.size() == next_char_length &&
      std::memcmp(data->composite_typeahead_text.data(), next_char, next_char_length) == 0;
  if (!repeats_last) {
    AppendCodepointFolded(&data->composite_typeahead_text, static_cast<uint32_t>(key));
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
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.key");
  return false;
}

void CompositeHandleSubtreeDestroyed(wy_context* ctx, wy_node root) try {
  if (ctx == nullptr || ctx->app.components == nullptr || root == 0) {
    return;
  }
  auto contains = [&](wy_node id) { return IsNodeInSubtree(ctx, id, root); };
  // This pre-removal pass is allocation-free: prune candidate/focusable handles,
  // selection keys, anchors, active fallback, and pending event flags
  // deterministically before node removal. Candidate resolution walks the live
  // tree so items created after the last cache refresh are still considered.
  ctx->nodes.ForEach([&](const Node& node) {
    if (contains(node.id)) {
      return;
    }
    ComponentData* data = DataFor(ctx, node.id);
    if (data == nullptr) {
      return;
    }
    if (data->type_id != WY_TYPE_FOCUS_SCOPE) {
      if (!data->focusables.empty()) {
        data->focusables.erase(
            std::remove_if(data->focusables.begin(), data->focusables.end(), contains),
            data->focusables.end());
      }
      return;
    }
    ComponentData& scope_data = *data;
    const wy_node scope_id = node.id;
    const bool old_use_registered = !scope_data.focusables.empty();
    bool survivor_use_registered = false;
    for (wy_node handle : scope_data.focusables) {
      if (!contains(handle)) {
        survivor_use_registered = true;
        break;
      }
    }

    const uint64_t old_active_key = scope_data.composite_active_key;
    int64_t old_active_index = -1;
    wy_node old_active_handle = 0;
    if (old_active_key != 0) {
      int64_t candidate_index = 0;
      ForEachFreshCompositeCandidate(
          ctx, scope_id, scope_data, root, true, old_use_registered, [&](wy_node item) {
            if (old_active_handle == 0 && EffectiveKey(ctx, item) == old_active_key) {
              old_active_index = candidate_index;
              old_active_handle = item;
            }
            ++candidate_index;
          });
    }

    const size_t selected_before = scope_data.composite_selected_keys.size();
    bool primary_selected_removed = false;
    if (!scope_data.composite_selected_keys.empty()) {
      size_t write = 0;
      for (uint64_t key : scope_data.composite_selected_keys) {
        wy_node old_primary = 0;
        ForEachFreshCompositeCandidate(ctx, scope_id, scope_data, root, true, old_use_registered,
                                       [&](wy_node item) {
                                         if (old_primary == 0 && EffectiveKey(ctx, item) == key) {
                                           old_primary = item;
                                         }
                                       });
        wy_node surviving_primary = 0;
        ForEachFreshCompositeCandidate(
            ctx, scope_id, scope_data, root, false, survivor_use_registered, [&](wy_node item) {
              if (surviving_primary == 0 && EffectiveKey(ctx, item) == key) {
                surviving_primary = item;
              }
            });
        if (surviving_primary != 0) {
          scope_data.composite_selected_keys[write++] = key;
          if (old_primary == 0 || contains(old_primary)) {
            primary_selected_removed = true;
          }
        }
      }
      scope_data.composite_selected_keys.resize(write);
    }
    const bool selection_changed =
        selected_before != scope_data.composite_selected_keys.size() || primary_selected_removed;

    bool active_key_survives = false;
    if (old_active_key != 0) {
      ForEachFreshCompositeCandidate(
          ctx, scope_id, scope_data, root, false, survivor_use_registered, [&](wy_node item) {
            if (!active_key_survives && EffectiveKey(ctx, item) == old_active_key) {
              active_key_survives = true;
            }
          });
    }
    const bool active_component_changed =
        old_active_handle != 0 && contains(old_active_handle) && active_key_survives;
    uint64_t new_active_key = old_active_key;
    if (old_active_key != 0 && !active_key_survives) {
      wy_node next_item = 0;
      wy_node previous_item = 0;
      if (old_use_registered == survivor_use_registered) {
        int64_t candidate_index = 0;
        ForEachFreshCompositeCandidate(
            ctx, scope_id, scope_data, root, true, old_use_registered, [&](wy_node item) {
              const int64_t index = candidate_index++;
              if (contains(item) || !ItemNavigable(ctx, scope_id, item)) {
                return;
              }
              if (old_active_index >= 0) {
                if (index > old_active_index && next_item == 0) {
                  next_item = item;
                }
                if (index < old_active_index) {
                  previous_item = item;
                }
              } else if (next_item == 0) {
                next_item = item;
              }
            });
      } else {
        // Pruning the last registered focusable switches the surviving universe
        // to auto-discovery; choose its first navigable item as fallback.
        ForEachFreshCompositeCandidate(ctx, scope_id, scope_data, root, false,
                                       survivor_use_registered, [&](wy_node item) {
                                         if (next_item == 0 && ItemNavigable(ctx, scope_id, item)) {
                                           next_item = item;
                                         }
                                       });
      }
      const wy_node replacement = next_item != 0 ? next_item : previous_item;
      new_active_key = replacement != 0 ? EffectiveKey(ctx, replacement) : 0;
    }
    if (new_active_key != old_active_key || active_component_changed) {
      scope_data.composite_active_key = new_active_key;
    }
    if (scope_data.composite_has_anchor) {
      bool anchor_survives = false;
      ForEachFreshCompositeCandidate(
          ctx, scope_id, scope_data, root, false, survivor_use_registered, [&](wy_node item) {
            if (!anchor_survives && EffectiveKey(ctx, item) == scope_data.composite_anchor_key) {
              anchor_survives = true;
            }
          });
      if (!anchor_survives) {
        scope_data.composite_has_anchor = false;
        scope_data.composite_anchor_key = 0;
      }
    }
    int64_t new_active_index = -1;
    if (scope_data.composite_active_key != 0) {
      int64_t surviving_index = 0;
      ForEachFreshCompositeCandidate(
          ctx, scope_id, scope_data, root, false, survivor_use_registered, [&](wy_node item) {
            if (new_active_index < 0 &&
                EffectiveKey(ctx, item) == scope_data.composite_active_key) {
              new_active_index = surviving_index;
            }
            ++surviving_index;
          });
    }
    if (new_active_key != old_active_key || active_component_changed ||
        old_active_index != new_active_index) {
      ClearTypeahead(scope_data);
    }
    if (new_active_index < 0 || old_active_index != new_active_index ||
        new_active_key != old_active_key || active_component_changed) {
      QueueDeferredActive(scope_data, old_active_index, new_active_index);
    }
    if (selection_changed) {
      QueueDeferredSelection(scope_data);
    }
    scope_data.composite_items.erase(std::remove_if(scope_data.composite_items.begin(),
                                                    scope_data.composite_items.end(), contains),
                                     scope_data.composite_items.end());
    scope_data.focusables.erase(
        std::remove_if(scope_data.focusables.begin(), scope_data.focusables.end(), contains),
        scope_data.focusables.end());
    wy_node active_descendant = 0;
    if (scope_data.composite_active_key != 0) {
      ForEachFreshCompositeCandidate(
          ctx, scope_id, scope_data, root, false, survivor_use_registered, [&](wy_node item) {
            if (active_descendant == 0 &&
                EffectiveKey(ctx, item) == scope_data.composite_active_key) {
              active_descendant = item;
            }
          });
    }
    SyncCompositeActiveDescendantHandle(ctx, scope_id, active_descendant);
  });
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.destroy_cleanup");
}

void CompositeDispatchPendingEvents(wy_context* ctx) try {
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
      // Mirror surviving duplicate-key selections before event preflight can
      // fail; pending flags are already cleared, so the visual state must not
      // depend on event delivery succeeding.
      MirrorSelection(ctx, scope, *scope_data);
    }
    if (PrepareComponentEventDispatch(ctx) != WY_OK) {
      continue;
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
} catch (...) {
  ReportCompositeAllocationFailure(ctx, "composite.pending_events");
}

}  // namespace wenyi
