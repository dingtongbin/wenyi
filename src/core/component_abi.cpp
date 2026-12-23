// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "core/component_runtime.h"
#include "core/internal.h"
#include "wenyi/wenyi_components.h"

namespace {

using wenyi::ComponentData;
using wenyi::MenuItemRecord;
using wenyi::Node;

struct Lookup {
  wy_context* ctx = nullptr;
  wy_node id = 0;
  Node* node = nullptr;
  ComponentData* data = nullptr;
  uint32_t type = 0;
};

wy_status Fail(wy_context* ctx, wy_status status, const char* message, int32_t code,
               std::string_view operation) {
  wenyi::SetStructuredError(ctx, status, message, WY_DOMAIN_COMPONENT, code, 2, operation);
  return status;
}

// Runtime-value role assignment keeps the pre-freeze registry roles 14..17 out
// of a compile-time enum-range diagnostic while preserving the numeric ABI.
void AssignA11yRole(wenyi::Node* node, int32_t role) { node->a11y_role = role; }

bool IsRoot(const wy_context* ctx, wy_node id) { return ctx != nullptr && ctx->nodes.IsRoot(id); }

// App/extension types have the common contract only. Type 1 is the common
// component contract, so it is the correct membership owner for them. Live
// built-in types (including Term type 27 and ContextMenu type 28) own their
// own contract entries.
uint32_t ContractOwner(uint32_t type) { return wenyi::IsLiveComponentType(type) ? type : 1; }

bool SupportsTriggerProperty(uint32_t type) {
  return type == WY_TYPE_POPUP || type == WY_TYPE_MODAL || type == WY_TYPE_NOTIFICATION;
}

bool IsCompositeScopeProperty(uint32_t prop) {
  return prop >= WY_PROP_COMPOSITE_ORIENTATION && prop <= WY_PROP_COMPOSITE_ACTIVE_INDEX;
}

bool IsCompositeScopeAction(uint32_t action) {
  return action >= WY_ACTION_COMPOSITE_SET_ACTIVE && action <= WY_ACTION_COMPOSITE_SELECT_ALL;
}

wy_status LookupComponent(wy_context* ctx, wy_node id, std::string_view operation, Lookup* out) {
  if (ctx == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wy_status thread = wenyi::RequireOwnerThread(ctx, operation);
  if (thread != WY_OK) {
    return thread;
  }
  Node* node = wenyi::FindNode(ctx, id);
  if (node == nullptr) {
    return Fail(ctx, WY_ERR_INVALID_HANDLE, "component handle is stale or invalid", 2, operation);
  }
  out->ctx = ctx;
  out->id = id;
  out->node = node;
  out->data = wenyi::DataFor(ctx, id);
  out->type = wenyi::TypeFor(ctx, id);
  return WY_OK;
}

wy_status EnsureData(Lookup& lookup, std::string_view operation) {
  if (lookup.data != nullptr) {
    return WY_OK;
  }
  lookup.data = wenyi::EnsureComponentData(lookup.ctx, lookup.id);
  if (lookup.data == nullptr) {
    return Fail(lookup.ctx, WY_ERR_OUT_OF_MEMORY, "component state allocation failed", 1,
                operation);
  }
  if (lookup.data->type_id == 0 && lookup.type != 0) {
    lookup.data->type_id = lookup.type;
  }
  lookup.type = lookup.data->type_id;
  return WY_OK;
}

bool ValidBoolValue(const wy_value& value, bool* out) {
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

bool NumericValue(const wy_value& value, double* out) {
  switch (value.kind) {
    case WY_VALUE_I64:
      *out = static_cast<double>(value.i64);
      return true;
    case WY_VALUE_U64:
      *out = static_cast<double>(value.u64);
      return true;
    case WY_VALUE_F64:
      *out = value.f64;
      return true;
    case WY_VALUE_DURATION_MS:
    case WY_VALUE_INDEX:
      *out = static_cast<double>(value.i64);
      return true;
    case WY_VALUE_BOOL:
      *out = static_cast<double>(value.u64);
      return true;
    default:
      return false;
  }
}

bool IntegerValue(const wy_value& value, int64_t* out) {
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
          value.f64 < static_cast<double>(std::numeric_limits<int64_t>::min()) ||
          value.f64 > static_cast<double>(std::numeric_limits<int64_t>::max())) {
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

std::string MaskSecure(const std::string& text) {
  std::string masked = text;
  for (char& character : masked) {
    if (character != '\n' && character != '\r' && character != '\t') {
      character = '*';
    }
  }
  return masked;
}

Node* TextNodeFor(const Lookup& lookup) {
  if (lookup.data == nullptr) {
    return lookup.type == WY_TYPE_TEXT ? lookup.node : nullptr;
  }
  if (lookup.data->text_node != 0) {
    return wenyi::FindNode(lookup.ctx, lookup.data->text_node);
  }
  if (lookup.type == WY_TYPE_TEXT) {
    return lookup.node;
  }
  return nullptr;
}

void AssignNodeText(wy_context* ctx, Node* node, const std::string& text) {
  if (node == nullptr || node->text == text) {
    return;
  }
  try {
    node->text = text;
  } catch (...) {
    wenyi::SetStructuredError(ctx, WY_ERR_OUT_OF_MEMORY, "text allocation failed", WY_DOMAIN_MEMORY,
                              1, 2, "component.set_text");
    return;
  }
  wenyi::MarkDirty(ctx, node->id);
}

void UpdateDisplay(Lookup& lookup) {
  if (lookup.data == nullptr || lookup.type == WY_TYPE_TEXT) {
    return;
  }
  Node* text_node = TextNodeFor(lookup);
  if (text_node == nullptr) {
    return;
  }
  const bool is_editor = lookup.type == WY_TYPE_INPUT || lookup.type == WY_TYPE_TEXT_AREA;
  std::string shown = ComposeInputDisplayText(*lookup.data);
  if (lookup.data->secure) {
    shown = MaskSecure(shown);
  }
  if (is_editor) {
    // An empty field shows a neutral gray placeholder; a typed value uses the
    // host text color (black for the default style).
    const bool placeholder_only =
        lookup.data->text.empty() && lookup.data->composition_text.empty();
    const wy_color host_color = lookup.node->text_style.color;
    const wy_color color = placeholder_only
                               ? wy_color{118, 118, 118, 255}
                               : (host_color.a != 0 ? host_color : wy_color{0, 0, 0, 255});
    if (text_node->text_style.color.r != color.r || text_node->text_style.color.g != color.g ||
        text_node->text_style.color.b != color.b || text_node->text_style.color.a != color.a) {
      text_node->text_style.color = color;
      wenyi::MarkPaintDirty(lookup.ctx, text_node->id);
    }
  }
  AssignNodeText(lookup.ctx, text_node, shown);
}

void SyncTextStyle(Lookup& lookup) {
  const wy_node children[3] = {lookup.data != nullptr ? lookup.data->text_node : 0,
                               lookup.data != nullptr ? lookup.data->title_node : 0,
                               lookup.data != nullptr ? lookup.data->message_node : 0};
  if (lookup.type == WY_TYPE_TEXT) {
    return;
  }
  if (lookup.type == WY_TYPE_CONTEXT_MENU) {
    wenyi::SyncContextMenuStyle(lookup.ctx, lookup.id);
    return;
  }
  for (wy_node child : children) {
    Node* text_node = wenyi::FindNode(lookup.ctx, child);
    if (text_node == nullptr || text_node == lookup.node) {
      continue;
    }
    wenyi::CopyNodeTextStyle(*text_node, *lookup.node);
    if (lookup.type == WY_TYPE_BUTTON) {
      if (text_node->text_style.size <= 0.0f) {
        text_node->text_style.size = 16.0f;
      }
      if (text_node->text_style.line_height <= 0.0f) {
        text_node->text_style.line_height = text_node->text_style.size;
      }
    }
    wenyi::MarkDirty(lookup.ctx, text_node->id);
  }
  if (lookup.type == WY_TYPE_INPUT || lookup.type == WY_TYPE_TEXT_AREA) {
    // Re-apply the placeholder/value color after the host text style replaced
    // the child color.
    UpdateDisplay(lookup);
  }
}

// Re-applies the type's intrinsic layout/visual style and marks the node dirty.
void SyncVisual(Lookup& lookup) {
  if (lookup.data != nullptr) {
    wenyi::ApplyStateStyle(lookup.ctx, lookup.id, *lookup.data);
  } else {
    wenyi::MarkDirty(lookup.ctx, lookup.id);
  }
}

// Scroll offsets are applied as a post-layout translation of the content
// subtree. When the retained layout is already valid the transform updates
// immediately; otherwise the next commit applies it after LayoutTree.
// Scrolling is paint-only: it never invalidates retained layout, otherwise
// every pointer move would trigger a full relayout of the scene.
void SyncScrollVisual(Lookup& lookup) {
  const bool had_layout = lookup.ctx != nullptr && lookup.ctx->layout_valid;
  if (had_layout) {
    // Apply the offset while the retained layout still describes the content
    // extent before measuring, and keep the update scoped to one ScrollArea.
    if (lookup.type == WY_TYPE_SCROLL_AREA && lookup.id != 0) {
      wenyi::SyncScrollViewportComponent(lookup.ctx, lookup.id);
    } else {
      wenyi::SyncScrollViewports(lookup.ctx);
    }
    wenyi::SyncOverlayPlacements(lookup.ctx);
    wenyi::SyncComponentLayoutEvents(lookup.ctx);
  }
  if (lookup.ctx != nullptr) {
    if (lookup.data != nullptr) {
      wenyi::MarkPaintDirty(lookup.ctx, lookup.id);
    } else {
      wenyi::MarkDirty(lookup.ctx, lookup.id);
    }
  }
  if (had_layout) {
    // The scrolling reflow translated the focused editor's text geometry;
    // publish the new caret/IME location before the next commit.
    wenyi::SyncInputCaretMetrics(lookup.ctx);
    if (lookup.data != nullptr) {
      wenyi::SyncScrollIndicatorComponent(lookup.ctx, lookup.id);
    }
  }
}

int32_t ClampOffset(int64_t requested, size_t size) {
  if (requested < 0) {
    return 0;
  }
  if (requested > static_cast<int64_t>(size)) {
    return static_cast<int32_t>(size);
  }
  return static_cast<int32_t>(requested);
}

void ClampInputOffsets(Lookup& lookup) {
  if (lookup.data == nullptr) {
    return;
  }
  const size_t size = lookup.data->text.size();
  lookup.data->caret = ClampOffset(lookup.data->caret, size);
  lookup.data->selection_start = ClampOffset(lookup.data->selection_start, size);
  lookup.data->selection_end = ClampOffset(lookup.data->selection_end, size);
  lookup.data->composition_start = ClampOffset(lookup.data->composition_start, size);
  lookup.data->composition_end = ClampOffset(lookup.data->composition_end, size);
  if (lookup.data->selection_start > lookup.data->selection_end) {
    std::swap(lookup.data->selection_start, lookup.data->selection_end);
  }
  if (lookup.data->composition_start > lookup.data->composition_end) {
    std::swap(lookup.data->composition_start, lookup.data->composition_end);
  }
}

void RefreshInputMetrics(Lookup& lookup) {
  if (lookup.data == nullptr || lookup.node == nullptr) {
    return;
  }
  wenyi::RefreshInputCaretMetrics(lookup.ctx, *lookup.node, *lookup.data);
}

// Normalizes user-committed text at the editor boundary. Multiline TextArea
// accepts CRLF and lone CR as line feeds; single-line Input (and non-multiline
// TextArea) drops line-break controls so Enter can never insert a newline into
// a single-line field.
std::string NormalizeCommittedEditorText(uint32_t type_id, bool multiline, std::string_view text) {
  std::string result;
  result.reserve(text.size());
  if (type_id == WY_TYPE_TEXT_AREA && multiline) {
    for (size_t index = 0; index < text.size(); ++index) {
      const char character = text[index];
      if (character == '\r') {
        if (index + 1 < text.size() && text[index + 1] == '\n') {
          ++index;
        }
        result.push_back('\n');
      } else {
        result.push_back(character);
      }
    }
    return result;
  }
  for (char character : text) {
    if (character != '\r' && character != '\n') {
      result.push_back(character);
    }
  }
  return result;
}

void UpdateChoiceVisuals(Lookup& lookup);
void UpdateActionVisuals(Lookup& lookup);

// Recomputes the IME candidate area and caret rectangle from the live layout.
// Declared here for the earlier property setters; defined below.

wy_status WriteValueOut(wy_context* ctx, wy_value* out, const wy_value& temp,
                        std::string_view operation) {
  if (out == nullptr || out->struct_size < WY_VALUE_MIN_SIZE) {
    if (ctx != nullptr) {
      wenyi::SetStructuredError(ctx, WY_ERR_ABI_STRUCT_TOO_SMALL,
                                "wy_value output is smaller than its minimum", WY_DOMAIN_ABI, 1, 2,
                                operation);
    }
    return WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  const uint32_t written = std::min<uint32_t>(out->struct_size, sizeof(wy_value));
  std::memcpy(out, &temp, written);
  out->struct_size = written;
  return WY_OK;
}

wy_value MakeI64(int64_t value, uint32_t flags = 0) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_I64;
  result.flags = flags;
  result.i64 = value;
  return result;
}

wy_value MakeU64(uint64_t value, uint32_t flags = 0) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_U64;
  result.flags = flags;
  result.u64 = value;
  return result;
}

wy_value MakeF64(double value, uint32_t flags = 0) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_F64;
  result.flags = flags;
  result.f64 = value;
  return result;
}

wy_value MakeBool(bool value, uint32_t flags = 0) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_BOOL;
  result.flags = flags;
  result.u64 = value ? 1u : 0u;
  return result;
}

wy_value MakeHandle(uint64_t value, uint32_t flags = 0) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_HANDLE;
  result.flags = flags;
  result.handle = value;
  return result;
}

wy_value MakeRect(const wy_rect& value, uint32_t flags = 0) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_RECT;
  result.flags = flags;
  result.rect = value;
  return result;
}

wy_value MakeColor(const wy_color& value, uint32_t flags = 0) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_COLOR;
  result.flags = flags;
  result.color = value;
  return result;
}

wy_value MakeInsets(const wy_insets& value, uint32_t flags = 0) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_INSETS;
  result.flags = flags;
  result.insets = value;
  return result;
}

wy_value MakeString(wy_context* ctx, const std::string& value) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_STR;
  result.flags = WY_VALUE_FLAG_BORROWED;
  result.str.len = static_cast<uint32_t>(value.size());
  result.str.flags = WY_STR_BORROWED;
  result.str.data = value.data();
  (void)ctx;
  return result;
}

const std::string& EmptyBorrowedString() {
  static const std::string empty;
  return empty;
}

// Computed strings (badge text, numeric formatting) need a backing store that
// survives until the next call on the component.
wy_value MakeBorrowedString(Lookup& lookup, std::string value) {
  if (lookup.data == nullptr) {
    return MakeString(lookup.ctx, EmptyBorrowedString());
  }
  try {
    lookup.data->borrowed_string = std::move(value);
  } catch (...) {
    return MakeString(lookup.ctx, EmptyBorrowedString());
  }
  return MakeString(lookup.ctx, lookup.data->borrowed_string);
}

wy_status ValidateStringValue(wy_context* ctx, const wy_value& value, std::string_view operation) {
  if (value.kind != WY_VALUE_STR || (value.str.data == nullptr && value.str.len != 0) ||
      value.str.len > (64u << 20)) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "property expects a string value", 3, operation);
  }
  if (value.str.data != nullptr && value.str.len != 0 &&
      std::memchr(value.str.data, '\0', value.str.len) != nullptr) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "string contains an embedded NUL", 4, operation);
  }
  if (!wenyi::ValidateUtf8(value.str.data, value.str.len)) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "string is not valid UTF-8", 5, operation);
  }
  return WY_OK;
}

wy_status ValidateInputValue(wy_context* ctx, uint32_t type, uint32_t prop, const wy_value& value,
                             const wenyi::component_registry::PropertyDef** out_def,
                             uint32_t* out_flags, std::string_view operation) {
  if (prop == WY_PROP_TRIGGER && !SupportsTriggerProperty(type)) {
    return Fail(ctx, WY_ERR_UNSUPPORTED, "property is not supported on this component type", 84,
                operation);
  }
  if (IsCompositeScopeProperty(prop) && type != WY_TYPE_FOCUS_SCOPE) {
    return Fail(ctx, WY_ERR_UNSUPPORTED, "property is not supported on this component type", 84,
                operation);
  }
  uint32_t flags = 0;
  const auto* def = wenyi::FindTypeProperty(ContractOwner(type), prop, &flags);
  if (def == nullptr) {
    return Fail(ctx, WY_ERR_NOT_FOUND, "property is not in this type contract", 6, operation);
  }
  if ((flags & (WY_META_FLAG_READ_ONLY | WY_META_FLAG_RESERVED)) != 0 || def->transport != 0) {
    return Fail(ctx, WY_ERR_READ_ONLY, "property is read-only, reserved or has a dedicated setter",
                7, operation);
  }
  if (value.struct_size < WY_VALUE_MIN_SIZE) {
    return Fail(ctx, WY_ERR_ABI_STRUCT_TOO_SMALL, "value struct_size is too small", 8, operation);
  }
  if (value.reserved[0] != 0 || value.reserved[1] != 0) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "value reserved fields must be zero", 9, operation);
  }

  switch (def->value_kind) {
    case WY_VALUE_BOOL: {
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "bool property accepts only 0/1", 10, operation);
      }
      break;
    }
    case WY_VALUE_I64:
    case WY_VALUE_U64:
    case WY_VALUE_DURATION_MS:
    case WY_VALUE_INDEX: {
      double numeric = 0.0;
      if (!NumericValue(value, &numeric) || !std::isfinite(numeric)) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "property expects a finite number", 11,
                    operation);
      }
      if (def->has_min && numeric < def->min_f64) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "numeric property is below its minimum", 12,
                    operation);
      }
      if (def->has_max && numeric > def->max_f64) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "numeric property is above its maximum", 13,
                    operation);
      }
      break;
    }
    case WY_VALUE_F64: {
      double numeric = 0.0;
      if (!NumericValue(value, &numeric) || !std::isfinite(numeric)) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "property expects a finite number", 11,
                    operation);
      }
      if (def->has_min && numeric < def->min_f64) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "numeric property is below its minimum", 12,
                    operation);
      }
      if (def->has_max && numeric > def->max_f64) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "numeric property is above its maximum", 13,
                    operation);
      }
      break;
    }
    case WY_VALUE_STR: {
      const wy_status status = ValidateStringValue(ctx, value, operation);
      if (status != WY_OK) {
        return status;
      }
      break;
    }
    case WY_VALUE_COLOR:
      if (value.kind != WY_VALUE_COLOR) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "property expects a color", 14, operation);
      }
      break;
    case WY_VALUE_RECT:
      if (value.kind != WY_VALUE_RECT) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "property expects a rect", 15, operation);
      }
      break;
    case WY_VALUE_INSETS:
      if (value.kind != WY_VALUE_INSETS) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "property expects insets", 16, operation);
      }
      break;
    case WY_VALUE_SIZE:
      if (value.kind != WY_VALUE_SIZE) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "property expects a size", 17, operation);
      }
      break;
    case WY_VALUE_HANDLE:
      if (value.kind != WY_VALUE_HANDLE) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "property expects a handle", 18, operation);
      }
      break;
    case WY_VALUE_POINTER:
      if (value.kind != WY_VALUE_POINTER) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "property expects a pointer", 19, operation);
      }
      break;
    case WY_VALUE_OPAQUE:
      if (value.kind != WY_VALUE_OPAQUE || value.handle == 0 ||
          value.u64 > WY_VALUE_OPAQUE_MAX_BYTES || (value.u64 != 0 && value.ptr == nullptr)) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "property expects an opaque value", 19,
                    operation);
      }
      break;
    default:
      return Fail(ctx, WY_ERR_READ_ONLY, "property value kind is not settable", 20, operation);
  }
  if (out_def != nullptr) {
    *out_def = def;
  }
  if (out_flags != nullptr) {
    *out_flags = flags;
  }
  return WY_OK;
}

wy_status SetButtonProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                            std::string_view operation);
wy_status SetTextProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                          std::string_view operation);
wy_status SetInputProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                           std::string_view operation);
wy_status SetActionProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                            std::string_view operation);
wy_status SetRangeProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                           std::string_view operation);
wy_status SetScrollProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                            std::string_view operation);
wy_status SetListProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                          std::string_view operation);
wy_status SetMenuProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                          std::string_view operation);
wy_status SetFeedbackProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                              std::string_view operation);
wy_status SetUtilityProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                             std::string_view operation);
wy_status SetOverlayProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                             std::string_view operation);
wy_status SetCompositionProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                                 std::string_view operation);
wy_status SetCommonProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                            std::string_view operation);

// Shared helpers used by property setters and actions.
void RefreshList(Lookup& lookup);
wy_status SetListOffset(Lookup& lookup, double offset);
void SetRangeValue(Lookup& lookup, double value, bool dispatch);
void SetProgressValue(Lookup& lookup, double progress);
void SetCheckedState(Lookup& lookup, bool checked);
void SetOpenState(Lookup& lookup, bool open);
void UpdateFeedbackVisuals(Lookup& lookup);
void UpdateOverlayVisuals(Lookup& lookup);
std::vector<wy_component> FocusableOrder(Lookup& lookup);
void FocusScopeAction(Lookup& lookup, uint32_t action);
void SetFocusScopeField(Lookup& lookup, wy_component handle, uint32_t prop);

wy_status SetProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                      std::string_view operation) {
  if (prop == WY_PROP_STYLE || prop == WY_PROP_TEXT_STYLE) {
    return Fail(lookup.ctx, WY_ERR_READ_ONLY, "property has a dedicated setter", 21, operation);
  }
  if (prop == WY_PROP_TRIGGER && !SupportsTriggerProperty(lookup.type)) {
    return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "property is not supported on this component type",
                84, operation);
  }
  if (IsCompositeScopeProperty(prop) && lookup.type != WY_TYPE_FOCUS_SCOPE) {
    return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "property is not supported on this component type",
                84, operation);
  }
  if (prop >= WY_PROP_PRESENCE_PHASE && prop <= WY_PROP_PRESENCE_HIDE_ON_EXIT && lookup.type == 0) {
    return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "presence is supported on components only", 84,
                operation);
  }
  const auto* def = wenyi::FindTypeProperty(ContractOwner(lookup.type), prop, nullptr);
  if (def == nullptr) {
    return Fail(lookup.ctx, WY_ERR_NOT_FOUND, "property is not in this type contract", 6,
                operation);
  }

  if (prop >= 0x0001 && prop <= 0x0012) {
    return SetCommonProperty(lookup, prop, value, operation);
  }
  if (prop >= 0x0B01 && prop <= WY_PROP_REQUIRED) {
    return SetCommonProperty(lookup, prop, value, operation);
  }
  if (prop == WY_PROP_DESCRIPTION) {
    return SetCommonProperty(lookup, prop, value, operation);
  }
  if (prop >= WY_PROP_PRESENCE_PHASE && prop <= WY_PROP_PRESENCE_HIDE_ON_EXIT) {
    return SetCommonProperty(lookup, prop, value, operation);
  }
  if (prop == WY_PROP_CONTEXT_MENU || prop == WY_PROP_SELECTED) {
    return SetCommonProperty(lookup, prop, value, operation);
  }
  if (prop == WY_PROP_COMPOSITE_ITEM_KEY) {
    const wy_status item_status = wenyi::CompositeSetItemKeyProperty(lookup.ctx, lookup.id, value);
    if (item_status == WY_ERR_OUT_OF_MEMORY) {
      return item_status;
    }
    if (item_status == WY_ERR_INVALID_ARGUMENT) {
      return Fail(lookup.ctx, item_status, "composite item key is invalid", 89, operation);
    }
    if (item_status != WY_OK) {
      return Fail(lookup.ctx, item_status, "composite item key could not be updated", 90,
                  operation);
    }
    return WY_OK;
  }
  if (IsCompositeScopeProperty(prop)) {
    const wy_status composite_status =
        wenyi::CompositeSetProperty(lookup.ctx, lookup.id, prop, value);
    if (composite_status == WY_ERR_OUT_OF_MEMORY) {
      return composite_status;
    }
    if (composite_status == WY_ERR_INVALID_ARGUMENT) {
      return Fail(lookup.ctx, composite_status, "composite property value is invalid", 89,
                  operation);
    }
    if (composite_status == WY_ERR_INVALID_STATE) {
      return Fail(lookup.ctx, composite_status, "composite active item is unavailable", 90,
                  operation);
    }
    if (composite_status != WY_OK) {
      return Fail(lookup.ctx, composite_status, "composite property could not be updated", 91,
                  operation);
    }
    return WY_OK;
  }
  if (prop == WY_PROP_EXPANDED) {
    if (lookup.data == nullptr) {
      return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
    }
    bool parsed = false;
    if (!ValidBoolValue(value, &parsed)) {
      return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "expanded expects bool", 10, operation);
    }
    if (lookup.data->expanded == parsed) {
      return WY_OK;
    }
    lookup.data->expanded = parsed;
    if (parsed) {
      lookup.node->a11y_flags |= WY_A11Y_EXPANDED;
    } else {
      lookup.node->a11y_flags &= ~static_cast<uint32_t>(WY_A11Y_EXPANDED);
    }
    wenyi::ApplyStateStyle(lookup.ctx, lookup.id, *lookup.data);
    wy_value payload = MakeBool(parsed);
    wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_EXPANDED_CHANGED, &payload,
                                  nullptr, nullptr, 0, 0);
    wenyi::A11yNotifyStructure(lookup.ctx, lookup.id);
    return WY_OK;
  }
  if (lookup.data != nullptr && lookup.data->extension_ops != nullptr &&
      lookup.data->extension_ops->set_property != nullptr) {
    wy_status extension_status = WY_OK;
    if (lookup.data->extension_ops->set_property(lookup.ctx, lookup.id, *lookup.data, prop, value,
                                                 operation, &extension_status)) {
      return extension_status;
    }
  }
  switch (lookup.type) {
    case WY_TYPE_BUTTON:
      return SetButtonProperty(lookup, prop, value, operation);
    case WY_TYPE_TEXT:
      return SetTextProperty(lookup, prop, value, operation);
    case WY_TYPE_INPUT:
    case WY_TYPE_TEXT_AREA:
      return SetInputProperty(lookup, prop, value, operation);
    case WY_TYPE_ICON_BUTTON:
    case WY_TYPE_CHECKBOX:
    case WY_TYPE_RADIO:
    case WY_TYPE_TOGGLE:
      return SetActionProperty(lookup, prop, value, operation);
    case WY_TYPE_RANGE:
      return SetRangeProperty(lookup, prop, value, operation);
    case WY_TYPE_SCROLL_AREA:
    case WY_TYPE_SCROLLBAR:
      return SetScrollProperty(lookup, prop, value, operation);
    case WY_TYPE_LIST:
      return SetListProperty(lookup, prop, value, operation);
    case WY_TYPE_PROGRESS_BAR:
    case WY_TYPE_SPINNER:
    case WY_TYPE_BADGE:
      return SetFeedbackProperty(lookup, prop, value, operation);
    case WY_TYPE_DIVIDER:
    case WY_TYPE_SPACER:
      return SetUtilityProperty(lookup, prop, value, operation);
    case WY_TYPE_TOOLTIP:
    case WY_TYPE_MODAL:
    case WY_TYPE_NOTIFICATION:
    case WY_TYPE_FOCUS_SCOPE:
    case WY_TYPE_POPUP:
      return SetOverlayProperty(lookup, prop, value, operation);
    case WY_TYPE_CONTEXT_MENU:
      return SetMenuProperty(lookup, prop, value, operation);
    case WY_TYPE_ROW:
    case WY_TYPE_COLUMN:
    case WY_TYPE_CONTAINER:
      if (prop == WY_PROP_FOCUS_TRAP || prop == WY_PROP_RETURN_FOCUS) {
        return SetOverlayProperty(lookup, prop, value, operation);
      }
      return SetCompositionProperty(lookup, prop, value, operation);
    default:
      return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "property is not implemented for this type", 22,
                  operation);
  }
}

wy_status SetCommonProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                            std::string_view operation) {
  Node* node = lookup.node;
  ComponentData* data = lookup.data;
  if (prop >= WY_PROP_PRESENCE_PHASE && prop <= WY_PROP_PRESENCE_HIDE_ON_EXIT && lookup.type == 0) {
    return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "presence is supported on components only", 84,
                operation);
  }
  switch (prop) {
    case WY_PROP_VISIBLE: {
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "visible expects bool", 10, operation);
      }
      if (node->visible != parsed) {
        const bool presence_phase_change =
            data != nullptr && wenyi::PresenceStableVisibilityChanges(*data, parsed);
        if (presence_phase_change) {
          const wy_status event_status =
              wenyi::PresencePrepareStableVisibility(lookup.ctx, *data, parsed);
          if (event_status != WY_OK) {
            return event_status;
          }
        }
        node->visible = parsed;
        uint64_t presence_generation = 0;
        if (presence_phase_change) {
          wenyi::PresenceApplyStableVisibility(*data, parsed);
          presence_generation = data->presence_generation;
        }
        wenyi::MarkDirty(lookup.ctx, lookup.id);
        wenyi::A11yNotifyStructure(lookup.ctx, lookup.id);
        wy_value payload = MakeBool(parsed);
        wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_VISIBILITY_CHANGED, &payload,
                                      nullptr, nullptr, 0, 0);
        if (presence_phase_change) {
          wenyi::PresenceDispatchStableVisibility(
              lookup.ctx, lookup.id, presence_generation,
              parsed ? WY_PRESENCE_PHASE_VISIBLE : WY_PRESENCE_PHASE_HIDDEN);
        }
      }
      return WY_OK;
    }
    case WY_PROP_PRESENCE_PHASE:
      return Fail(lookup.ctx, WY_ERR_READ_ONLY, "presence_phase is read-only", 21, operation);
    case WY_PROP_PRESENCE_ENTER_MS:
    case WY_PROP_PRESENCE_EXIT_MS: {
      if (data == nullptr) {
        return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
      }
      int64_t number = 0;
      if (!IntegerValue(value, &number) || number < 0 ||
          number > static_cast<int64_t>(UINT32_MAX)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT,
                    "presence duration must be a non-negative 32-bit millisecond value", 39,
                    operation);
      }
      if (prop == WY_PROP_PRESENCE_ENTER_MS) {
        data->presence_enter_ms = static_cast<uint32_t>(number);
      } else {
        data->presence_exit_ms = static_cast<uint32_t>(number);
      }
      return WY_OK;
    }
    case WY_PROP_PRESENCE_HIDE_ON_EXIT: {
      if (data == nullptr) {
        return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
      }
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "presence_hide_on_exit expects bool", 10,
                    operation);
      }
      data->presence_hide_on_exit = parsed;
      return WY_OK;
    }
    case WY_PROP_ENABLED: {
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "enabled expects bool", 10, operation);
      }
      if (node->enabled != parsed) {
        node->enabled = parsed;
        wenyi::MarkDirty(lookup.ctx, lookup.id);
        wenyi::A11yNotifyStructure(lookup.ctx, lookup.id);
        wy_value payload = MakeBool(parsed);
        wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_ENABLED_CHANGED, &payload,
                                      nullptr, nullptr, 0, 0);
        if (data != nullptr) {
          wenyi::ApplyStateStyle(lookup.ctx, lookup.id, *data);
          UpdateChoiceVisuals(lookup);
        }
      }
      return WY_OK;
    }
    case WY_PROP_FOCUSABLE: {
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "focusable expects bool", 10, operation);
      }
      const bool was_focusable = (node->a11y_flags & WY_A11Y_FOCUSABLE) != 0;
      if (was_focusable == parsed) {
        return WY_OK;
      }
      const wy_status prepared = wenyi::CompositePrepareItemCandidateChange(lookup.ctx, lookup.id);
      if (prepared != WY_OK) {
        return prepared;
      }
      if (parsed) {
        node->a11y_flags |= WY_A11Y_FOCUSABLE;
      } else {
        node->a11y_flags &= ~static_cast<uint32_t>(WY_A11Y_FOCUSABLE);
      }
      const wy_status reconciled = wenyi::CompositeReconcileItemCandidates(lookup.ctx, lookup.id);
      if (reconciled != WY_OK) {
        if (was_focusable) {
          node->a11y_flags |= WY_A11Y_FOCUSABLE;
        } else {
          node->a11y_flags &= ~static_cast<uint32_t>(WY_A11Y_FOCUSABLE);
        }
        return reconciled;
      }
      return WY_OK;
    }
    case WY_PROP_FOCUSED: {
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "focused expects bool", 10, operation);
      }
      if (parsed) {
        wenyi::FocusNode(lookup.ctx, lookup.id);
      } else if (node->focused) {
        if (lookup.ctx != nullptr && lookup.ctx->focused == lookup.id) {
          wenyi::FocusNode(lookup.ctx, 0);
        } else {
          node->focused = false;
          if (data != nullptr) {
            data->focus_visible = false;
          }
          wenyi::A11yNotifyFocus(lookup.ctx, lookup.id);
          wy_value payload = MakeBool(false);
          wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_FOCUS_CHANGED, &payload,
                                        nullptr, nullptr, 0, 0);
          if (data != nullptr) {
            wenyi::ApplyStateStyle(lookup.ctx, lookup.id, *data);
          }
        }
      }
      return WY_OK;
    }
    case WY_PROP_DEBUG_NAME: {
      std::string text;
      const wy_status status = wenyi::CopyInputString(value.str, &text, operation, lookup.ctx);
      if (status != WY_OK) {
        return status;
      }
      node->MutableDebugName() = std::move(text);
      return WY_OK;
    }
    case WY_PROP_STYLE_SCOPE: {
      if (value.handle != 0 && wenyi::FindNode(lookup.ctx, value.handle) == nullptr) {
        return Fail(lookup.ctx, WY_ERR_INVALID_HANDLE, "style scope handle is invalid", 23,
                    operation);
      }
      if (data == nullptr) {
        return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
      }
      data->style_scope = value.handle;
      return WY_OK;
    }
    case WY_PROP_TOOLTIP: {
      std::string text;
      const wy_status status = wenyi::CopyInputString(value.str, &text, operation, lookup.ctx);
      if (status != WY_OK) {
        return status;
      }
      if (data == nullptr) {
        return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
      }
      data->tooltip = std::move(text);
      return WY_OK;
    }
    case WY_PROP_CURSOR: {
      if (data == nullptr) {
        return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
      }
      int64_t cursor = 0;
      if (!IntegerValue(value, &cursor)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "cursor expects an integer", 25,
                    operation);
      }
      data->cursor = static_cast<int32_t>(cursor);
      wenyi::ApplyStateStyle(lookup.ctx, lookup.id, *data);
      return WY_OK;
    }
    case WY_PROP_SELECTED: {
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "selected expects bool", 10, operation);
      }
      const wy_status selected_status =
          wenyi::CompositeSetItemSelectedProperty(lookup.ctx, lookup.id, parsed);
      if (selected_status == WY_ERR_OUT_OF_MEMORY) {
        return selected_status;
      }
      if (selected_status == WY_ERR_UNSUPPORTED) {
        return Fail(lookup.ctx, selected_status, "selection is disabled for this composite", 92,
                    operation);
      }
      if (selected_status == WY_ERR_INVALID_STATE) {
        return Fail(lookup.ctx, selected_status, "composite item is disabled or hidden", 90,
                    operation);
      }
      if (selected_status != WY_OK) {
        return Fail(lookup.ctx, selected_status, "selected state could not be updated", 93,
                    operation);
      }
      return WY_OK;
    }
    case WY_PROP_CONTEXT_MENU: {
      if (data == nullptr) {
        return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
      }
      if (value.kind != WY_VALUE_HANDLE) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "context_menu expects a handle", 18,
                    operation);
      }
      const wy_component menu = value.handle;
      if (menu != 0 && !wenyi::IsContextMenuNode(lookup.ctx, menu)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_HANDLE, "context_menu handle is not a ContextMenu",
                    23, operation);
      }
      data->context_menu = menu;
      return WY_OK;
    }
    case WY_PROP_OPACITY: {
      double opacity = 0.0;
      if (!NumericValue(value, &opacity) || !std::isfinite(opacity) || opacity < 0.0 ||
          opacity > 1.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "opacity must be in [0,1]", 26, operation);
      }
      if (data == nullptr) {
        return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
      }
      data->opacity = static_cast<float>(opacity);
      wenyi::ApplyStateStyle(lookup.ctx, lookup.id, *data);
      return WY_OK;
    }
    case WY_PROP_A11Y_ROLE: {
      int64_t role = 0;
      if (!IntegerValue(value, &role) || role < 0 || role > WY_A11Y_ROLE_MENU_ITEM) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "a11y role is invalid", 27, operation);
      }
      node->a11y_role = static_cast<int32_t>(role);
      wenyi::A11yNotifyStructure(lookup.ctx, lookup.id);
      return WY_OK;
    }
    case WY_PROP_A11Y_NAME:
    case WY_PROP_A11Y_DESCRIPTION: {
      std::string text;
      const wy_status status = wenyi::CopyInputString(value.str, &text, operation, lookup.ctx);
      if (status != WY_OK) {
        return status;
      }
      if (prop == WY_PROP_A11Y_NAME) {
        node->MutableA11yName() = std::move(text);
        if (data != nullptr) {
          data->flags |= 1u; /* a11y name is explicit */
        }
      } else {
        node->MutableA11yDescription() = std::move(text);
        if (data != nullptr) {
          data->flags |= 2u; /* a11y description is explicit */
        }
      }
      wenyi::A11yNotifyStructure(lookup.ctx, lookup.id);
      return WY_OK;
    }
    case WY_PROP_DESCRIPTION: {
      if (value.kind != WY_VALUE_STR) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "description expects a string", 11,
                    operation);
      }
      if (data == nullptr) {
        return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
      }
      std::string text;
      const wy_status status = wenyi::CopyInputString(value.str, &text, operation, lookup.ctx);
      if (status != WY_OK) {
        return status;
      }
      data->description = std::move(text);
      if ((data->flags & 2u) == 0) {
        node->MutableA11yDescription() = data->description;
      }
      wenyi::A11yNotifyStructure(lookup.ctx, lookup.id);
      return WY_OK;
    }
    case WY_PROP_A11Y_LABELLED_BY:
    case WY_PROP_A11Y_DESCRIBED_BY:
    case WY_PROP_A11Y_CONTROLS:
    case WY_PROP_A11Y_OWNS:
    case WY_PROP_A11Y_ACTIVE_DESCENDANT:
      return wenyi::SetA11yRelationProperty(lookup.ctx, lookup.id, prop, value, operation);
    case WY_PROP_INVALID:
    case WY_PROP_REQUIRED: {
      if (data == nullptr) {
        return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
      }
      return prop == WY_PROP_INVALID
                 ? wenyi::SetInvalidProperty(lookup.ctx, lookup.id, *data, value, operation)
                 : wenyi::SetRequiredProperty(lookup.ctx, lookup.id, *data, value, operation);
    }
    case WY_PROP_A11Y_FLAGS: {
      int64_t flags = 0;
      if (!IntegerValue(value, &flags) || flags < 0 ||
          flags > static_cast<int64_t>(std::numeric_limits<uint32_t>::max())) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "a11y flags are invalid", 28, operation);
      }
      node->a11y_flags = static_cast<uint32_t>(flags);
      if (data != nullptr) {
        const bool old_invalid = data->invalid;
        data->invalid = (node->a11y_flags & static_cast<uint32_t>(WY_A11Y_INVALID)) != 0;
        data->required = (node->a11y_flags & static_cast<uint32_t>(WY_A11Y_REQUIRED)) != 0;
        if (data->invalid != old_invalid) {
          wenyi::ApplyStateStyle(lookup.ctx, lookup.id, *data);
        }
      }
      wenyi::A11yNotifyStructure(lookup.ctx, lookup.id);
      return WY_OK;
    }
    case WY_PROP_A11Y_VALUE_NOW: {
      double number = 0.0;
      if (!NumericValue(value, &number) || !std::isfinite(number)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "a11y value is invalid", 29, operation);
      }
      node->a11y_value_now = static_cast<float>(number);
      wenyi::A11yNotifyStructure(lookup.ctx, lookup.id);
      return WY_OK;
    }
    default:
      return Fail(lookup.ctx, WY_ERR_READ_ONLY, "common property is read-only or reserved", 30,
                  operation);
  }
}

wy_status SetTextBits(Lookup& lookup, uint32_t prop, const wy_value& value,
                      std::string_view operation) {
  double number = 0.0;
  switch (prop) {
    case WY_PROP_TEXT_ALIGN:
    case WY_PROP_TEXT_WRAP: {
      int64_t raw = 0;
      if (!IntegerValue(value, &raw)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "text alignment/wrap expects an integer",
                    31, operation);
      }
      if (raw < 0 || raw > 2) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "text alignment/wrap is out of range", 32,
                    operation);
      }
      if (prop == WY_PROP_TEXT_ALIGN) {
        lookup.node->text_style.align = static_cast<int32_t>(raw);
      } else {
        lookup.node->text_style.wrap = static_cast<int32_t>(raw);
      }
      SyncTextStyle(lookup);
      wenyi::MarkDirty(lookup.ctx, lookup.id);
      return WY_OK;
    }
    case WY_PROP_TEXT_COLOR: {
      if (value.kind != WY_VALUE_COLOR) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "text_color expects a color", 14,
                    operation);
      }
      lookup.node->text_style.color = value.color;
      SyncTextStyle(lookup);
      wenyi::MarkPaintDirty(lookup.ctx, lookup.id);
      return WY_OK;
    }
    case WY_PROP_TEXT_SIZE: {
      if (!NumericValue(value, &number) || !std::isfinite(number) || number < 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "text_size must be non-negative", 33,
                    operation);
      }
      /* 0 is the schema default/auto value; the retained text style uses the
       * provider default size when no explicit size is requested. */
      lookup.node->text_style.size = number == 0.0 ? 16.0f : static_cast<float>(number);
      SyncTextStyle(lookup);
      wenyi::MarkDirty(lookup.ctx, lookup.id);
      return WY_OK;
    }
    case WY_PROP_FONT: {
      if (value.handle != 0 && lookup.ctx->fonts.Get(value.handle) == nullptr) {
        return Fail(lookup.ctx, WY_ERR_INVALID_HANDLE, "font handle is invalid", 34, operation);
      }
      lookup.node->text_style.font = value.handle;
      SyncTextStyle(lookup);
      wenyi::MarkDirty(lookup.ctx, lookup.id);
      return WY_OK;
    }
    default:
      return WY_ERR_UNSUPPORTED;
  }
}

wy_status SetButtonProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                            std::string_view operation) {
  switch (prop) {
    case WY_PROP_LABEL: {
      std::string text;
      const wy_status status = wenyi::CopyInputString(value.str, &text, operation, lookup.ctx);
      if (status != WY_OK) {
        return status;
      }
      if (lookup.data == nullptr) {
        return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
      }
      lookup.data->text = std::move(text);
      UpdateDisplay(lookup);
      if ((lookup.data->flags & 1u) == 0) {
        lookup.node->MutableA11yName() = lookup.data->text;
      }
      wenyi::A11yNotifyStructure(lookup.ctx, lookup.id);
      return WY_OK;
    }
    default:
      return SetTextBits(lookup, prop, value, operation);
  }
}

wy_status SetTextProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                          std::string_view operation) {
  ComponentData* data = lookup.data;
  switch (prop) {
    case WY_PROP_TEXT: {
      std::string text;
      const wy_status status = wenyi::CopyInputString(value.str, &text, operation, lookup.ctx);
      if (status != WY_OK) {
        return status;
      }
      if (data == nullptr) {
        return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
      }
      data->text = std::move(text);
      AssignNodeText(lookup.ctx, lookup.node, data->text);
      ClampInputOffsets(lookup);
      if ((data->flags & 1u) == 0) {
        lookup.node->MutableA11yName() = data->text;
      }
      wenyi::A11yNotifyStructure(lookup.ctx, lookup.id);
      wenyi::MarkPaintDirty(lookup.ctx, lookup.id);
      return WY_OK;
    }
    case WY_PROP_SELECTABLE: {
      if (data == nullptr) {
        return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
      }
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "selectable expects bool", 10, operation);
      }
      if (data->selectable == parsed) {
        return WY_OK;
      }
      data->selectable = parsed;
      if (parsed) {
        lookup.node->a11y_flags |= WY_A11Y_FOCUSABLE;
      } else {
        lookup.node->a11y_flags &= ~static_cast<uint32_t>(WY_A11Y_FOCUSABLE);
        data->caret = 0;
        data->selection_start = 0;
        data->selection_end = 0;
        if (lookup.ctx != nullptr && lookup.ctx->focused == lookup.id) {
          wenyi::FocusNode(lookup.ctx, 0);
        }
      }
      wenyi::MarkPaintDirty(lookup.ctx, lookup.id);
      wenyi::A11yNotifyStructure(lookup.ctx, lookup.id);
      return WY_OK;
    }
    case WY_PROP_CARET:
    case WY_PROP_SELECTION_START:
    case WY_PROP_SELECTION_END: {
      if (data == nullptr) {
        return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
      }
      int64_t number = 0;
      if (!IntegerValue(value, &number) || number < 0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "text offset is invalid", 37, operation);
      }
      const int32_t offset = ClampOffset(number, data->text.size());
      const int32_t previous_start = data->selection_start;
      const int32_t previous_end = data->selection_end;
      if (prop == WY_PROP_CARET) {
        data->caret = offset;
        data->selection_start = offset;
        data->selection_end = offset;
      } else if (prop == WY_PROP_SELECTION_START) {
        data->selection_start = offset;
      } else {
        data->selection_end = offset;
      }
      ClampInputOffsets(lookup);
      wenyi::MarkPaintDirty(lookup.ctx, lookup.id);
      if (data->selection_start != previous_start || data->selection_end != previous_end) {
        wy_value payload = MakeI64(prop == WY_PROP_CARET ? data->caret : data->selection_start);
        wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_SELECTION_CHANGED, &payload,
                                      nullptr, nullptr, 0, 0);
      }
      return WY_OK;
    }
    default:
      return SetTextBits(lookup, prop, value, operation);
  }
}

wy_status SetInputProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                           std::string_view operation) {
  ComponentData* data = lookup.data;
  if (data == nullptr) {
    return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
  }
  switch (prop) {
    case WY_PROP_TEXT: {
      std::string text;
      const wy_status status = wenyi::CopyInputString(value.str, &text, operation, lookup.ctx);
      if (status != WY_OK) {
        return status;
      }
      data->text = std::move(text);
      data->composition_text.clear();
      data->ime_active = false;
      data->text_reveal_caret = true;
      ClampInputOffsets(lookup);
      UpdateDisplay(lookup);
      RefreshInputMetrics(lookup);
      return WY_OK;
    }
    case WY_PROP_PLACEHOLDER: {
      std::string text;
      const wy_status status = wenyi::CopyInputString(value.str, &text, operation, lookup.ctx);
      if (status != WY_OK) {
        return status;
      }
      data->placeholder = std::move(text);
      UpdateDisplay(lookup);
      return WY_OK;
    }
    case WY_PROP_MAX_LENGTH: {
      int64_t number = 0;
      if (!IntegerValue(value, &number) || number < 0 || number > static_cast<int64_t>(64u << 20)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "max_length is out of range", 35,
                    operation);
      }
      data->max_length = static_cast<int32_t>(number);
      return WY_OK;
    }
    case WY_PROP_READ_ONLY:
    case WY_PROP_SECURE:
    case WY_PROP_MULTILINE:
    case WY_PROP_ACCEPT_TAB: {
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "input flag expects bool", 10, operation);
      }
      if (prop == WY_PROP_READ_ONLY) {
        data->read_only = parsed;
      } else if (prop == WY_PROP_SECURE) {
        data->secure = parsed;
        if (parsed) {
          lookup.node->a11y_flags |= WY_A11Y_SECURE;
        } else {
          lookup.node->a11y_flags &= ~static_cast<uint32_t>(WY_A11Y_SECURE);
        }
        wenyi::A11yNotifyStructure(lookup.ctx, lookup.id);
        UpdateDisplay(lookup);
      } else if (prop == WY_PROP_MULTILINE) {
        data->multiline = parsed;
        data->text_reveal_caret = true;
      } else {
        data->accept_tab = parsed;
      }
      return WY_OK;
    }
    case WY_PROP_INPUT_SCOPE: {
      int64_t scope = 0;
      if (!IntegerValue(value, &scope) || scope < 0 || scope > 7) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "input_scope is invalid", 36, operation);
      }
      lookup.node->a11y_input_scope = static_cast<int32_t>(scope);
      return WY_OK;
    }
    case WY_PROP_CARET:
    case WY_PROP_SELECTION_START:
    case WY_PROP_SELECTION_END:
    case WY_PROP_COMPOSITION_START:
    case WY_PROP_COMPOSITION_END: {
      int64_t number = 0;
      if (!IntegerValue(value, &number) || number < 0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "text offset is invalid", 37, operation);
      }
      const int32_t offset = ClampOffset(number, data->text.size());
      if (prop == WY_PROP_CARET) {
        // Setting the caret directly collapses any selection, matching native
        // text fields and keeping client edit sequences consistent.
        data->caret = offset;
        data->selection_start = offset;
        data->selection_end = offset;
      } else if (prop == WY_PROP_SELECTION_START) {
        data->selection_start = offset;
      } else if (prop == WY_PROP_SELECTION_END) {
        data->selection_end = offset;
      } else if (prop == WY_PROP_COMPOSITION_START) {
        data->composition_start = offset;
      } else {
        data->composition_end = offset;
      }
      data->text_reveal_caret = true;
      ClampInputOffsets(lookup);
      UpdateDisplay(lookup);
      RefreshInputMetrics(lookup);
      wenyi::MarkPaintDirty(lookup.ctx, lookup.id);
      return WY_OK;
    }
    case WY_PROP_OFFSET:
    case WY_PROP_MAX_OFFSET: {
      double number = 0.0;
      if (!NumericValue(value, &number) || !std::isfinite(number) || number < 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "scroll offset must be non-negative", 38,
                    operation);
      }
      if (prop == WY_PROP_OFFSET) {
        data->offset = number;
      } else {
        data->max_offset = number;
        data->max_offset_set = true;
      }
      if (data->max_offset_set && data->offset > data->max_offset) {
        data->offset = data->max_offset;
      }
      SyncScrollVisual(lookup);
      return WY_OK;
    }
    default:
      return SetTextBits(lookup, prop, value, operation);
  }
}

namespace {

void SetInternalChildText(Lookup& lookup, wy_node node, const std::string& text) {
  Node* child = wenyi::FindNode(lookup.ctx, node);
  if (child == nullptr || child->text == text) {
    return;
  }
  try {
    child->text = text;
  } catch (...) {
    return;
  }
  wenyi::MarkDirty(lookup.ctx, node);
}

wy_node CreateInternalNode(Lookup& lookup, wy_node_kind kind, const wy_style* style) {
  return wenyi::CreateNode(lookup.ctx, lookup.id, kind, style);
}

void FillTextStyle(Lookup& lookup, wy_node node, float size, wy_color color) {
  Node* text = wenyi::FindNode(lookup.ctx, node);
  if (text == nullptr) {
    return;
  }
  wenyi::CopyNodeTextStyle(*text, *lookup.node);
  if (text->text_style.size <= 0.0f) {
    text->text_style.size = size;
  }
  if (color.a != 0) {
    text->text_style.color = color;
  }
}

/* Neutral control geometry shared by the intrinsic indicators. */
constexpr wy_color kControlBorderColor = {0x76, 0x76, 0x76, 0xFF};
constexpr wy_color kControlInk = {0x20, 0x20, 0x20, 0xFF};
constexpr wy_color kControlFace = {0xFF, 0xFF, 0xFF, 0xFF};
constexpr wy_color kControlDisabledBorder = {0xB0, 0xB0, 0xB0, 0xFF};
constexpr wy_color kControlTrack = {0xD9, 0xD9, 0xD9, 0xFF};
constexpr wy_color kControlTrackFill = {0x76, 0x76, 0x76, 0xFF};
constexpr wy_color kControlToggleOff = {0xC9, 0xC9, 0xC9, 0xFF};
constexpr wy_color kControlToggleOffDisabled = {0xE5, 0xE5, 0xE5, 0xFF};
constexpr float kRangeTrackRadius = 2.0f;
constexpr float kRangeThumbSize = 14.0f;
constexpr float kListRowHorizontalPadding = 8.0f;

bool SameControlColor(const wy_color& a, const wy_color& b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

wy_color ChoiceActiveColor(const ComponentData& data, wy_color fallback = kControlInk) {
  return data.indicator_color.a != 0 ? data.indicator_color : fallback;
}

wy_color ChoiceBorderColor(const ComponentData& data) {
  return data.indicator_border_color.a != 0 ? data.indicator_border_color : kControlBorderColor;
}

wy_color ChoiceBackgroundColor(const ComponentData& data) {
  return data.indicator_background_color.a != 0 ? data.indicator_background_color : kControlFace;
}

wy_color ChoiceMarkColor(const ComponentData& data) {
  return data.mark_color.a != 0 ? data.mark_color : kControlFace;
}

wy_color ChoiceTrackColor(const ComponentData& data, wy_color fallback) {
  return data.track_color.a != 0 ? data.track_color : fallback;
}

wy_color ChoiceTrackActiveColor(const ComponentData& data, wy_color fallback) {
  if (data.track_active_color.a != 0) {
    return data.track_active_color;
  }
  if (data.indicator_color.a != 0) {
    return data.indicator_color;
  }
  return fallback;
}

wy_color ChoiceThumbColor(const ComponentData& data, wy_color fallback) {
  return data.thumb_color.a != 0 ? data.thumb_color : fallback;
}

float ChoiceIndicatorSize(const ComponentData& data) {
  if (data.indicator_size > 0.0) {
    return static_cast<float>(std::clamp(data.indicator_size, 8.0, 64.0));
  }
  switch (data.control_size) {
    case 1:
      return 16.0f;
    case 2:
      return 20.0f;
    case 3:
      return 24.0f;
    default:
      return 16.0f;
  }
}

bool ChoiceUsesLegacyGeometry(const ComponentData& data) {
  return data.control_size == 0 && data.indicator_size <= 0.0 && data.track_size <= 0.0 &&
         data.thumb_size <= 0.0;
}

float ChoiceToggleTrackHeight(const ComponentData& data) {
  if (data.track_size > 0.0) {
    return static_cast<float>(std::clamp(data.track_size, 8.0, 96.0));
  }
  switch (data.control_size) {
    case 1:
      return 16.0f;
    case 2:
      return 20.0f;
    case 3:
      return 24.0f;
    default:
      return 18.0f;
  }
}

float ChoiceToggleTrackWidth(const ComponentData& data) {
  if (data.track_size > 0.0) {
    return static_cast<float>(std::clamp(data.track_size * 2.0, 16.0, 192.0));
  }
  switch (data.control_size) {
    case 1:
      return 32.0f;
    case 2:
      return 40.0f;
    case 3:
      return 48.0f;
    default:
      return 34.0f;
  }
}

float ChoiceToggleThumbSize(const ComponentData& data) {
  const float track_height = ChoiceToggleTrackHeight(data);
  float thumb = 12.0f;
  if (data.thumb_size > 0.0) {
    thumb = static_cast<float>(std::clamp(data.thumb_size, 4.0, 64.0));
  } else {
    switch (data.control_size) {
      case 1:
        thumb = 14.0f;
        break;
      case 2:
        thumb = 18.0f;
        break;
      case 3:
        thumb = 22.0f;
        break;
      default:
        thumb = 12.0f;
        break;
    }
  }
  return std::min(thumb, track_height);
}

float ChoiceRangeTrackThickness(const ComponentData& data) {
  if (data.track_size > 0.0) {
    return static_cast<float>(std::clamp(data.track_size, 2.0, 32.0));
  }
  switch (data.control_size) {
    case 1:
      return 4.0f;
    case 2:
      return 6.0f;
    case 3:
      return 8.0f;
    default:
      return 4.0f;
  }
}

float ChoiceRangeThumbSize(const ComponentData& data) {
  if (data.thumb_size > 0.0) {
    return static_cast<float>(std::clamp(data.thumb_size, 6.0, 64.0));
  }
  switch (data.control_size) {
    case 1:
      return 14.0f;
    case 2:
      return 18.0f;
    case 3:
      return 22.0f;
    default:
      return kRangeThumbSize;
  }
}

float InnerCornerRadius(const wy_style& host, int corner) {
  const float radius = host.border_radius[corner];
  if (radius <= 0.0f) {
    return 0.0f;
  }
  const int horizontal = (corner == 0 || corner == 3) ? 3 : 1;
  const int vertical = corner < 2 ? 0 : 2;
  const float border = std::max(host.border_width[horizontal], host.border_width[vertical]);
  return std::max(0.0f, radius - border);
}

void SetBoxLength(wy_length* length, int32_t kind, float value) {
  length->kind = kind;
  length->value = value;
}

void ApplyBoxStyle(wy_style* style, float width, float height, float radius, wy_color background,
                   wy_color border) {
  wy_style_init_for_size(style, static_cast<uint32_t>(sizeof(wy_style)));
  SetBoxLength(&style->width, WY_LENGTH_PX, width);
  SetBoxLength(&style->height, WY_LENGTH_PX, height);
  style->border_radius[0] = style->border_radius[1] = style->border_radius[2] =
      style->border_radius[3] = radius;
  style->background = background;
  style->border_color = border;
  const float border_width = border.a == 0 ? 0.0f : 1.0f;
  style->border_width[0] = style->border_width[1] = style->border_width[2] =
      style->border_width[3] = border_width;
  style->flex_shrink = 0.0f;
}

wy_node CreateVisualChild(wy_context* ctx, wy_node parent, wy_node_kind kind,
                          const wy_style& style) {
  const wy_node id = wenyi::CreateNode(ctx, parent, kind, &style);
  Node* created = wenyi::FindNode(ctx, id);
  if (created != nullptr) {
    // Indicators are paint-only: they never own focus or a11y identity.
    created->a11y_flags = WY_A11Y_HIDDEN;
  }
  return id;
}

wy_node CreateIconChild(Lookup& lookup) {
  // The texture icon occupies the centered inner half of the button content
  // box and uses WY_FIT_CONTAIN. It stays display:none until a texture handle
  // actually supplies paint content.
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.display = WY_DISPLAY_NONE;
  style.position = WY_POSITION_RELATIVE;
  style.flex_shrink = 0.0f;
  SetBoxLength(&style.width, WY_LENGTH_PERCENT, 50.0f);
  SetBoxLength(&style.height, WY_LENGTH_PERCENT, 50.0f);
  const wy_node id = CreateVisualChild(lookup.ctx, lookup.id, WY_NODE_IMAGE, style);
  Node* icon = wenyi::FindNode(lookup.ctx, id);
  if (icon != nullptr) {
    icon->Extras().image_fit = WY_FIT_CONTAIN;
  }
  return id;
}

bool SetCheckMarkCommands(Node* canvas, float mark_size, wy_color color) {
  if (canvas == nullptr) {
    return false;
  }
  const float scale = std::max(0.1f, mark_size / 10.0f);
  const float width = 1.6f * scale;
  std::vector<wenyi::CanvasCommand>& commands = canvas->Extras().canvas;
  if (commands.size() == 4 && commands[0].type == wenyi::CanvasCommandType::kMoveTo &&
      commands[1].type == wenyi::CanvasCommandType::kLineTo &&
      commands[2].type == wenyi::CanvasCommandType::kLineTo &&
      commands[3].type == wenyi::CanvasCommandType::kStroke && commands[0].x[0] == 1.5f * scale &&
      commands[0].x[1] == 5.0f * scale && commands[1].x[0] == 4.0f * scale &&
      commands[1].x[1] == 7.5f * scale && commands[2].x[0] == 8.5f * scale &&
      commands[2].x[1] == 2.5f * scale && commands[3].stroke.width == width &&
      SameControlColor(commands[3].stroke.color, color)) {
    return false;
  }
  wenyi::CanvasCommand move;
  move.type = wenyi::CanvasCommandType::kMoveTo;
  move.x[0] = 1.5f * scale;
  move.x[1] = 5.0f * scale;
  wenyi::CanvasCommand line_a;
  line_a.type = wenyi::CanvasCommandType::kLineTo;
  line_a.x[0] = 4.0f * scale;
  line_a.x[1] = 7.5f * scale;
  wenyi::CanvasCommand line_b;
  line_b.type = wenyi::CanvasCommandType::kLineTo;
  line_b.x[0] = 8.5f * scale;
  line_b.x[1] = 2.5f * scale;
  wenyi::CanvasCommand stroke;
  stroke.type = wenyi::CanvasCommandType::kStroke;
  stroke.stroke.width = width;
  stroke.stroke.color = color;
  stroke.stroke.cap = WY_CAP_ROUND;
  stroke.stroke.join = WY_JOIN_ROUND;
  commands.clear();
  commands.push_back(std::move(move));
  commands.push_back(std::move(line_a));
  commands.push_back(std::move(line_b));
  commands.push_back(std::move(stroke));
  return true;
}

void PushCheckMark(Node* canvas) { (void)SetCheckMarkCommands(canvas, 10.0f, kControlFace); }

/* Creates the intrinsic indicator nodes for the choice/range family. They are
 * plain internal nodes updated from checked/value state; the component ABI and
 * the native hit area stay unchanged. */
bool CreateChoiceChildren(Lookup& lookup) {
  ComponentData* data = lookup.data;
  if (data == nullptr) {
    return false;
  }
  switch (lookup.type) {
    case WY_TYPE_CHECKBOX: {
      wy_style box = {};
      wy_style_init(&box, sizeof(box));
      SetBoxLength(&box.width, WY_LENGTH_PX, 16.0f);
      SetBoxLength(&box.height, WY_LENGTH_PX, 16.0f);
      box.border_radius[0] = box.border_radius[1] = box.border_radius[2] = box.border_radius[3] =
          3.0f;
      box.background = wy_color{0xFF, 0xFF, 0xFF, 0xFF};
      box.border_color = kControlBorderColor;
      box.border_width[0] = box.border_width[1] = box.border_width[2] = box.border_width[3] = 1.0f;
      box.display = WY_DISPLAY_ROW;
      box.align_items = WY_ALIGN_CENTER;
      box.justify_content = WY_JUSTIFY_CENTER;
      box.flex_shrink = 0.0f;
      data->indicator_node = CreateVisualChild(lookup.ctx, lookup.id, WY_NODE_BOX, box);
      if (data->indicator_node == 0) {
        return false;
      }
      wy_style mark = {};
      wy_style_init(&mark, sizeof(mark));
      SetBoxLength(&mark.width, WY_LENGTH_PX, 10.0f);
      SetBoxLength(&mark.height, WY_LENGTH_PX, 10.0f);
      mark.position = WY_POSITION_ABSOLUTE;
      SetBoxLength(&mark.left, WY_LENGTH_PX, 2.0f);
      SetBoxLength(&mark.top, WY_LENGTH_PX, 2.0f);
      mark.flex_shrink = 0.0f;
      data->mark_node = CreateVisualChild(lookup.ctx, data->indicator_node, WY_NODE_CANVAS, mark);
      if (data->mark_node == 0) {
        return false;
      }
      PushCheckMark(wenyi::FindNode(lookup.ctx, data->mark_node));
      // Indeterminate shows a short white dash instead of a check mark.
      wy_style dash = {};
      ApplyBoxStyle(&dash, 8.0f, 2.0f, 1.0f, wy_color{0xFF, 0xFF, 0xFF, 0xFF},
                    wy_color{0, 0, 0, 0});
      dash.position = WY_POSITION_ABSOLUTE;
      SetBoxLength(&dash.left, WY_LENGTH_PX, 3.0f);
      SetBoxLength(&dash.top, WY_LENGTH_PX, 6.0f);
      data->mark_alt_node = CreateVisualChild(lookup.ctx, data->indicator_node, WY_NODE_BOX, dash);
      return data->mark_alt_node != 0;
    }
    case WY_TYPE_RADIO: {
      // The ring is a filled circle (borders are rectangular in the painter),
      // with a white face and an ink dot layered on top.
      wy_style ring = {};
      wy_style_init(&ring, sizeof(ring));
      SetBoxLength(&ring.width, WY_LENGTH_PX, 16.0f);
      SetBoxLength(&ring.height, WY_LENGTH_PX, 16.0f);
      ring.border_radius[0] = ring.border_radius[1] = ring.border_radius[2] =
          ring.border_radius[3] = 999.0f;
      ring.background = kControlBorderColor;
      ring.flex_shrink = 0.0f;
      data->indicator_node = CreateVisualChild(lookup.ctx, lookup.id, WY_NODE_BOX, ring);
      if (data->indicator_node == 0) {
        return false;
      }
      wy_style face = {};
      ApplyBoxStyle(&face, 14.0f, 14.0f, 999.0f, wy_color{0xFF, 0xFF, 0xFF, 0xFF},
                    wy_color{0, 0, 0, 0});
      face.position = WY_POSITION_ABSOLUTE;
      SetBoxLength(&face.left, WY_LENGTH_PX, 1.0f);
      SetBoxLength(&face.top, WY_LENGTH_PX, 1.0f);
      data->face_node = CreateVisualChild(lookup.ctx, data->indicator_node, WY_NODE_BOX, face);
      if (data->face_node == 0) {
        return false;
      }
      wy_style dot = {};
      ApplyBoxStyle(&dot, 6.0f, 6.0f, 999.0f, kControlInk, wy_color{0, 0, 0, 0});
      dot.position = WY_POSITION_ABSOLUTE;
      SetBoxLength(&dot.left, WY_LENGTH_PX, 5.0f);
      SetBoxLength(&dot.top, WY_LENGTH_PX, 5.0f);
      data->mark_node = CreateVisualChild(lookup.ctx, data->indicator_node, WY_NODE_BOX, dot);
      return data->mark_node != 0;
    }
    case WY_TYPE_TOGGLE: {
      wy_style track = {};
      wy_style_init(&track, sizeof(track));
      SetBoxLength(&track.width, WY_LENGTH_PX, 34.0f);
      SetBoxLength(&track.height, WY_LENGTH_PX, 18.0f);
      track.border_radius[0] = track.border_radius[1] = track.border_radius[2] =
          track.border_radius[3] = 999.0f;
      track.background = wy_color{0xC9, 0xC9, 0xC9, 0xFF};
      track.padding[0] = track.padding[1] = track.padding[2] = track.padding[3] = 2.0f;
      track.display = WY_DISPLAY_ROW;
      track.align_items = WY_ALIGN_CENTER;
      track.justify_content = WY_JUSTIFY_START;
      track.flex_shrink = 0.0f;
      data->track_node = CreateVisualChild(lookup.ctx, lookup.id, WY_NODE_BOX, track);
      if (data->track_node == 0) {
        return false;
      }
      wy_style thumb = {};
      ApplyBoxStyle(&thumb, 12.0f, 12.0f, 999.0f, wy_color{0xFF, 0xFF, 0xFF, 0xFF},
                    wy_color{0, 0, 0, 0});
      data->thumb_node = CreateVisualChild(lookup.ctx, data->track_node, WY_NODE_BOX, thumb);
      return data->thumb_node != 0;
    }
    case WY_TYPE_RANGE: {
      wy_style track = {};
      wy_style_init(&track, sizeof(track));
      SetBoxLength(&track.width, WY_LENGTH_PERCENT, 100.0f);
      SetBoxLength(&track.height, WY_LENGTH_PX, 4.0f);
      track.border_radius[0] = track.border_radius[1] = track.border_radius[2] =
          track.border_radius[3] = kRangeTrackRadius;
      track.background = kControlTrack;
      track.display = WY_DISPLAY_ROW;
      track.align_items = WY_ALIGN_CENTER;
      track.flex_shrink = 1.0f;
      data->track_node = CreateVisualChild(lookup.ctx, lookup.id, WY_NODE_BOX, track);
      if (data->track_node == 0) {
        return false;
      }
      wy_style fill = {};
      wy_style_init(&fill, sizeof(fill));
      SetBoxLength(&fill.width, WY_LENGTH_PERCENT, 0.0f);
      SetBoxLength(&fill.height, WY_LENGTH_PERCENT, 100.0f);
      fill.border_radius[0] = fill.border_radius[1] = fill.border_radius[2] =
          fill.border_radius[3] = kRangeTrackRadius;
      fill.background = kControlTrackFill;
      fill.display = WY_DISPLAY_ROW;
      fill.align_items = WY_ALIGN_CENTER;
      data->fill_node = CreateVisualChild(lookup.ctx, data->track_node, WY_NODE_BOX, fill);
      if (data->fill_node == 0) {
        return false;
      }
      wy_style thumb = {};
      ApplyBoxStyle(&thumb, kRangeThumbSize, kRangeThumbSize, 999.0f, kControlInk,
                    wy_color{0, 0, 0, 0});
      thumb.position = WY_POSITION_ABSOLUTE;
      SetBoxLength(&thumb.left, WY_LENGTH_PERCENT, 0.0f);
      SetBoxLength(&thumb.top, WY_LENGTH_PERCENT, 50.0f);
      data->thumb_node = CreateVisualChild(lookup.ctx, data->track_node, WY_NODE_BOX, thumb);
      return data->thumb_node != 0;
    }
    default:
      return true;
  }
}

std::string BadgeShownText(const ComponentData& data) {
  if (!data.text.empty()) {
    return data.text;
  }
  if (data.count < 0) {
    return std::string();
  }
  if (data.max_count > 0 && data.count > data.max_count) {
    return std::to_string(data.max_count) + "+";
  }
  return std::to_string(data.count);
}

}  // namespace

namespace {

constexpr double kProgressIndeterminateCycleMs = 1200.0;

double ProgressIndeterminatePhase(double accum_ms) {
  return std::fmod(std::max(0.0, accum_ms), kProgressIndeterminateCycleMs) /
         kProgressIndeterminateCycleMs;
}

bool ResolveDirectChildLength(const wy_length& length, float base, float* out) {
  if (out == nullptr || !std::isfinite(length.value)) {
    return false;
  }
  if (length.kind == WY_LENGTH_PX) {
    *out = length.value;
    return true;
  }
  if (length.kind == WY_LENGTH_PERCENT) {
    *out = base * length.value * 0.01f;
    return true;
  }
  return false;
}

float DirectChildAlignOffset(uint32_t align, float available, float used) {
  if (align == WY_ALIGN_CENTER) {
    return (available - used) * 0.5f;
  }
  if (align == WY_ALIGN_END) {
    return available - used;
  }
  return 0.0f;
}

// Updates a leaf visual child's layout rect directly when its style change is
// purely a percentage/absolute fill or thumb geometry change. This keeps
// progress/range animation paint-only instead of invalidating the whole tree
// layout. Any complex style (limits, relative offsets, flow siblings, nested
// children) falls back to the normal layout invalidation path.
bool UpdateDirectVisualChildLayout(wy_context* ctx, Node* parent, Node* child) {
  if (ctx == nullptr || parent == nullptr || child == nullptr || !ctx->layout_valid ||
      parent->id == wenyi::SceneRoot(ctx) || parent->style.display == WY_DISPLAY_NONE ||
      child->style.display == WY_DISPLAY_NONE || !child->children.empty()) {
    return false;
  }
  const wy_style& style = child->style;
  if (style.min_width.kind != WY_LENGTH_AUTO || style.min_height.kind != WY_LENGTH_AUTO ||
      style.max_width.kind != WY_LENGTH_AUTO || style.max_height.kind != WY_LENGTH_AUTO) {
    return false;
  }
  for (int corner = 0; corner < 4; ++corner) {
    if (style.border_width[corner] != 0.0f || style.padding[corner] != 0.0f) {
      return false;
    }
  }
  const float content_x =
      parent->layout.x + parent->style.border_width[3] + parent->style.padding[3];
  const float content_y =
      parent->layout.y + parent->style.border_width[0] + parent->style.padding[0];
  const float content_w = std::max(0.0f, parent->layout.w - parent->style.border_width[3] -
                                             parent->style.border_width[1] -
                                             parent->style.padding[3] - parent->style.padding[1]);
  const float content_h = std::max(0.0f, parent->layout.h - parent->style.border_width[0] -
                                             parent->style.border_width[2] -
                                             parent->style.padding[0] - parent->style.padding[2]);
  const float margin_top = style.margin[0];
  const float margin_right = style.margin[1];
  const float margin_bottom = style.margin[2];
  const float margin_left = style.margin[3];
  float left = 0.0f;
  float right = 0.0f;
  float top = 0.0f;
  float bottom = 0.0f;
  const bool has_left = style.left.kind != WY_LENGTH_AUTO;
  const bool has_right = style.right.kind != WY_LENGTH_AUTO;
  const bool has_top = style.top.kind != WY_LENGTH_AUTO;
  const bool has_bottom = style.bottom.kind != WY_LENGTH_AUTO;
  if (has_left && !ResolveDirectChildLength(style.left, content_w, &left)) {
    return false;
  }
  if (has_right && !ResolveDirectChildLength(style.right, content_w, &right)) {
    return false;
  }
  if (has_top && !ResolveDirectChildLength(style.top, content_h, &top)) {
    return false;
  }
  if (has_bottom && !ResolveDirectChildLength(style.bottom, content_h, &bottom)) {
    return false;
  }
  float width = 0.0f;
  float height = 0.0f;
  const bool has_width = ResolveDirectChildLength(style.width, content_w, &width);
  const bool has_height = ResolveDirectChildLength(style.height, content_h, &height);
  if (style.position == WY_POSITION_ABSOLUTE) {
    if (!has_width) {
      if (!(has_left && has_right)) {
        return false;
      }
      width = std::max(0.0f, content_w - left - right - margin_left - margin_right);
    }
    if (!has_height) {
      if (!(has_top && has_bottom)) {
        return false;
      }
      height = std::max(0.0f, content_h - top - bottom - margin_top - margin_bottom);
    }
    float x = content_x + margin_left;
    if (has_left) {
      x = content_x + left + margin_left;
    } else if (has_right) {
      x = content_x + content_w - right - width - margin_right;
    }
    float y = content_y + margin_top;
    if (has_top) {
      y = content_y + top + margin_top;
    } else if (has_bottom) {
      y = content_y + content_h - bottom - height - margin_bottom;
    }
    child->layout = wy_rect{x, y, std::max(0.0f, width), std::max(0.0f, height)};
    return true;
  }
  if (has_left || has_right || has_top || has_bottom || !has_width || !has_height) {
    return false;
  }
  if (parent->style.justify_content != WY_JUSTIFY_START) {
    return false;
  }
  for (wy_node sibling_id : parent->children) {
    if (sibling_id == child->id) {
      continue;
    }
    Node* sibling = wenyi::FindNode(ctx, sibling_id);
    if (sibling != nullptr && sibling->style.display != WY_DISPLAY_NONE &&
        sibling->style.position != WY_POSITION_ABSOLUTE) {
      return false;
    }
  }
  const bool row = parent->style.display == WY_DISPLAY_ROW;
  const uint32_t align =
      style.align_self == WY_ALIGN_AUTO ? parent->style.align_items : style.align_self;
  const float x =
      row ? content_x + margin_left
          : content_x + margin_left +
                DirectChildAlignOffset(align, content_w - margin_left - margin_right, width);
  const float y =
      row ? content_y + margin_top +
                DirectChildAlignOffset(align, content_h - margin_top - margin_bottom, height)
          : content_y + margin_top;
  child->layout = wy_rect{x, y, std::max(0.0f, width), std::max(0.0f, height)};
  return true;
}

void MarkVisualChildLayoutOrPaint(wy_context* ctx, Node* parent, Node* child) {
  if (child == nullptr) {
    return;
  }
  if (UpdateDirectVisualChildLayout(ctx, parent, child)) {
    wenyi::MarkPaintDirty(ctx, child->id);
  } else {
    wenyi::MarkDirty(ctx, child->id);
  }
}

}  // namespace

void UpdateFeedbackVisuals(Lookup& lookup) {
  ComponentData* data = lookup.data;
  if (data == nullptr) {
    return;
  }
  if (lookup.type == WY_TYPE_PROGRESS_BAR && data->fill_node != 0) {
    Node* fill = wenyi::FindNode(lookup.ctx, data->fill_node);
    if (fill != nullptr) {
      wy_style style = {};
      wy_style_init(&style, sizeof(style));
      for (int corner = 0; corner < 4; ++corner) {
        style.border_radius[corner] = InnerCornerRadius(lookup.node->style, corner);
      }
      if (data->indeterminate) {
        // Deterministic indeterminate segment: a 30% fill travels across the
        // remaining 70% along the active axis as WY_ACTION_TICK advances
        // tick_accum_ms. The initial state is a valid static segment at the
        // start of the track.
        const double phase = ProgressIndeterminatePhase(data->tick_accum_ms);
        style.position = WY_POSITION_ABSOLUTE;
        if (data->vertical) {
          style.width.kind = WY_LENGTH_PERCENT;
          style.width.value = 100.0f;
          style.height.kind = WY_LENGTH_PERCENT;
          style.height.value = 30.0f;
          style.left.kind = WY_LENGTH_PX;
          style.left.value = 0.0f;
          style.top.kind = WY_LENGTH_PERCENT;
          style.top.value = static_cast<float>(phase * 70.0);
        } else {
          style.width.kind = WY_LENGTH_PERCENT;
          style.width.value = 30.0f;
          style.height.kind = WY_LENGTH_PERCENT;
          style.height.value = 100.0f;
          style.left.kind = WY_LENGTH_PERCENT;
          style.left.value = static_cast<float>(phase * 70.0);
          style.top.kind = WY_LENGTH_PX;
          style.top.value = 0.0f;
        }
      } else {
        const double clamped = std::clamp(data->progress, 0.0, 1.0);
        if (data->vertical) {
          style.width.kind = WY_LENGTH_PERCENT;
          style.width.value = 100.0f;
          style.height.kind = WY_LENGTH_PERCENT;
          style.height.value = static_cast<float>(clamped * 100.0);
        } else {
          style.width.kind = WY_LENGTH_PERCENT;
          style.width.value = static_cast<float>(clamped * 100.0);
          style.height.kind = WY_LENGTH_PERCENT;
          style.height.value = 100.0f;
        }
      }
      style.background = data->background_set ? data->background : wy_color{0x76, 0x76, 0x76, 0xFF};
      fill->style = style;
      fill->style.struct_size = sizeof(fill->style);
      wenyi::RefreshPaintFlags(*fill);
      MarkVisualChildLayoutOrPaint(lookup.ctx, lookup.node, fill);
    }
  }
  if (lookup.type == WY_TYPE_SPINNER) {
    const double size = data->size > 0.0 ? data->size : 28.0;
    const double dot = std::max(4.0, size * 0.16);
    const double radius = (size - dot) * 0.5;
    const double center = size * 0.5;
    const int32_t head = static_cast<int32_t>(std::clamp(data->progress, 0.0, 1.0) * 8.0) % 8;
    static constexpr float kCos[8] = {1.0f,  0.70710678f,  0.0f, -0.70710678f,
                                      -1.0f, -0.70710678f, 0.0f, 0.70710678f};
    static constexpr float kSin[8] = {0.0f, 0.70710678f,  1.0f,  0.70710678f,
                                      0.0f, -0.70710678f, -1.0f, -0.70710678f};
    for (size_t index = 0; index < data->spinner_dots.size(); ++index) {
      Node* dot_node = wenyi::FindNode(lookup.ctx, data->spinner_dots[index]);
      if (dot_node == nullptr) {
        continue;
      }
      wy_style style = {};
      wy_style_init(&style, sizeof(style));
      style.position = WY_POSITION_ABSOLUTE;
      style.left.kind = WY_LENGTH_PX;
      style.left.value = static_cast<float>(center + kCos[index] * radius - dot * 0.5);
      style.top.kind = WY_LENGTH_PX;
      style.top.value = static_cast<float>(center + kSin[index] * radius - dot * 0.5);
      style.width.kind = WY_LENGTH_PX;
      style.width.value = static_cast<float>(dot);
      style.height.kind = WY_LENGTH_PX;
      style.height.value = static_cast<float>(dot);
      style.border_radius[0] = style.border_radius[1] = style.border_radius[2] =
          style.border_radius[3] = 999.0f;
      style.background = data->background_set ? data->background : wy_color{0x80, 0x80, 0x80, 255};
      const int32_t distance = (static_cast<int32_t>(index) - head + 8) % 8;
      const float alpha = 0.18f + 0.82f * (1.0f - static_cast<float>(distance) / 8.0f);
      style.background.a = static_cast<uint8_t>(static_cast<float>(style.background.a) * alpha);
      dot_node->style = style;
      dot_node->style.struct_size = sizeof(dot_node->style);
      wenyi::RefreshPaintFlags(*dot_node);
      // Spinner dots are absolutely positioned and animate opacity only. This is
      // a paint-only update: invalidating layout here would make a 28x28
      // animation dirty the whole frame.
      wenyi::MarkPaintDirty(lookup.ctx, dot_node->id);
    }
  }
  if (lookup.type == WY_TYPE_SCROLLBAR && data->thumb_node != 0) {
    Node* thumb = wenyi::FindNode(lookup.ctx, data->thumb_node);
    if (thumb != nullptr) {
      double fraction = 0.0;
      if (data->max_value > data->min_value) {
        fraction = std::clamp((data->value - data->min_value) / (data->max_value - data->min_value),
                              0.0, 1.0);
      }
      wy_style style = {};
      wy_style_init(&style, sizeof(style));
      wy_color thumb_color = data->scrollbar_thumb_color;
      if (lookup.node != nullptr && lookup.node->enabled) {
        if (data->pressed) {
          thumb_color = data->scrollbar_thumb_pressed_color;
        } else if (data->hovered) {
          thumb_color = data->scrollbar_thumb_hover_color;
        }
      }
      style.background = data->background_set ? data->background : thumb_color;
      const double thickness = wenyi::EffectiveScrollbarThickness(*data);
      const double requested_radius =
          data->scrollbar_radius >= 0.0 ? data->scrollbar_radius : thickness * 0.5;
      const float radius =
          static_cast<float>(std::max(0.0, std::min(requested_radius, thickness * 0.5)));
      for (int corner = 0; corner < 4; ++corner) {
        style.border_radius[corner] = radius;
      }
      if (data->vertical) {
        style.width.kind = WY_LENGTH_PERCENT;
        style.width.value = 100.0f;
        style.height.kind = WY_LENGTH_PERCENT;
        style.height.value = 20.0f;
        style.top.kind = WY_LENGTH_PERCENT;
        style.top.value = static_cast<float>(fraction * 80.0);
      } else {
        style.width.kind = WY_LENGTH_PERCENT;
        style.width.value = 20.0f;
        style.height.kind = WY_LENGTH_PERCENT;
        style.height.value = 100.0f;
        style.left.kind = WY_LENGTH_PERCENT;
        style.left.value = static_cast<float>(fraction * 80.0);
      }
      thumb->style = style;
      thumb->style.struct_size = sizeof(thumb->style);
      wenyi::RefreshPaintFlags(*thumb);
      wenyi::MarkDirty(lookup.ctx, data->thumb_node);
    }
  }
  if (lookup.type == WY_TYPE_BADGE) {
    if (data->text_node != 0) {
      SetInternalChildText(lookup, data->text_node, BadgeShownText(*data));
      FillTextStyle(lookup, data->text_node, 11.0f, wy_color{0x20, 0x20, 0x20, 255});
    }
  }
}

/* Applies the grayscale indicator state of Checkbox/Radio/Toggle/Range. Only
 * internal nodes change; the component contract and hit area stay the same. */
void UpdateChoiceVisuals(Lookup& lookup) {
  ComponentData* data = lookup.data;
  Node* host = lookup.node;
  if (data == nullptr || host == nullptr) {
    return;
  }
  const bool enabled = host->enabled;
  switch (lookup.type) {
    case WY_TYPE_CHECKBOX: {
      Node* indicator = wenyi::FindNode(lookup.ctx, data->indicator_node);
      Node* mark = wenyi::FindNode(lookup.ctx, data->mark_node);
      if (indicator == nullptr) {
        return;
      }
      const bool checked = data->checked;
      const bool mixed = data->indeterminate && !checked;
      const bool legacy_geometry = ChoiceUsesLegacyGeometry(*data);
      const float size = ChoiceIndicatorSize(*data);
      const float scale = size / 16.0f;
      const wy_color active = ChoiceActiveColor(*data);
      const wy_color border_color = ChoiceBorderColor(*data);
      const wy_color background = ChoiceBackgroundColor(*data);
      const wy_color mark_color = ChoiceMarkColor(*data);
      wy_color face = background;
      wy_color edge =
          enabled ? border_color
                  : (data->indicator_border_color.a != 0 ? border_color : kControlDisabledBorder);
      if (checked) {
        face = enabled ? active : (data->indicator_color.a != 0 ? active : kControlDisabledBorder);
        edge = face;
      } else if (mixed) {
        face = enabled ? (data->indicator_color.a != 0 ? active : border_color)
                       : (data->indicator_color.a != 0 ? active : kControlDisabledBorder);
        edge = face;
      }
      bool indicator_layout_changed = false;
      auto set_indicator_length = [&](wy_length& length, float value) {
        if (length.kind != WY_LENGTH_PX || length.value != value) {
          length.kind = WY_LENGTH_PX;
          length.value = value;
          indicator_layout_changed = true;
        }
      };
      set_indicator_length(indicator->style.width, size);
      set_indicator_length(indicator->style.height, size);
      if (!SameControlColor(indicator->style.background, face) ||
          !SameControlColor(indicator->style.border_color, edge)) {
        indicator->style.background = face;
        indicator->style.border_color = edge;
        indicator->style.border_width[0] = indicator->style.border_width[1] =
            indicator->style.border_width[2] = indicator->style.border_width[3] = 1.0f;
        wenyi::RefreshPaintFlags(*indicator);
        wenyi::MarkPaintDirty(lookup.ctx, data->indicator_node);
      }
      if (indicator_layout_changed) {
        wenyi::RefreshPaintFlags(*indicator);
        wenyi::MarkDirty(lookup.ctx, data->indicator_node);
      }
      const float mark_size = legacy_geometry ? 10.0f : 10.0f * scale;
      const float mark_left = legacy_geometry ? 2.0f : (size - mark_size) * 0.5f;
      Node* dash = wenyi::FindNode(lookup.ctx, data->mark_alt_node);
      if (mark != nullptr) {
        bool mark_layout_changed = false;
        auto set_mark_length = [&](wy_length& length, float value) {
          if (length.kind != WY_LENGTH_PX || length.value != value) {
            length.kind = WY_LENGTH_PX;
            length.value = value;
            mark_layout_changed = true;
          }
        };
        set_mark_length(mark->style.width, mark_size);
        set_mark_length(mark->style.height, mark_size);
        set_mark_length(mark->style.left, mark_left);
        set_mark_length(mark->style.top, mark_left);
        const bool commands_changed = SetCheckMarkCommands(mark, mark_size, mark_color);
        if (mark_layout_changed || commands_changed) {
          wenyi::RefreshPaintFlags(*mark);
          if (mark_layout_changed) {
            wenyi::MarkDirty(lookup.ctx, data->mark_node);
          } else {
            wenyi::MarkPaintDirty(lookup.ctx, data->mark_node);
          }
        }
        if (mark->visible != (checked && !mixed)) {
          mark->visible = checked && !mixed;
          wenyi::MarkPaintDirty(lookup.ctx, data->mark_node);
        }
      }
      if (dash != nullptr) {
        const float dash_width = legacy_geometry ? 8.0f : 8.0f * scale;
        const float dash_height = legacy_geometry ? 2.0f : std::max(1.5f, 2.0f * scale);
        const float dash_left = legacy_geometry ? 3.0f : (size - dash_width) * 0.5f;
        const float dash_top = legacy_geometry ? 6.0f : (size - dash_height) * 0.5f;
        const float dash_radius = std::min(dash_width, dash_height) * 0.5f;
        bool dash_layout_changed = false;
        auto set_dash_length = [&](wy_length& length, float value) {
          if (length.kind != WY_LENGTH_PX || length.value != value) {
            length.kind = WY_LENGTH_PX;
            length.value = value;
            dash_layout_changed = true;
          }
        };
        set_dash_length(dash->style.width, dash_width);
        set_dash_length(dash->style.height, dash_height);
        set_dash_length(dash->style.left, dash_left);
        set_dash_length(dash->style.top, dash_top);
        bool dash_paint_changed = false;
        if (!SameControlColor(dash->style.background, mark_color)) {
          dash->style.background = mark_color;
          dash_paint_changed = true;
        }
        for (int corner = 0; corner < 4; ++corner) {
          if (dash->style.border_radius[corner] != dash_radius) {
            dash->style.border_radius[corner] = dash_radius;
            dash_paint_changed = true;
          }
        }
        if (dash_layout_changed) {
          wenyi::RefreshPaintFlags(*dash);
          wenyi::MarkDirty(lookup.ctx, data->mark_alt_node);
        } else if (dash_paint_changed) {
          wenyi::RefreshPaintFlags(*dash);
          wenyi::MarkPaintDirty(lookup.ctx, data->mark_alt_node);
        }
        if (dash->visible != mixed) {
          dash->visible = mixed;
          wenyi::MarkPaintDirty(lookup.ctx, data->mark_alt_node);
        }
      }
      return;
    }
    case WY_TYPE_RADIO: {
      Node* indicator = wenyi::FindNode(lookup.ctx, data->indicator_node);
      Node* face = wenyi::FindNode(lookup.ctx, data->face_node);
      Node* dot = wenyi::FindNode(lookup.ctx, data->mark_node);
      if (indicator == nullptr) {
        return;
      }
      const float size = ChoiceIndicatorSize(*data);
      const float dot_size = std::max(4.0f, 6.0f * size / 16.0f);
      const float face_size = std::max(2.0f, size - 2.0f);
      const wy_color active = ChoiceActiveColor(*data);
      const wy_color border_color = ChoiceBorderColor(*data);
      const wy_color background = ChoiceBackgroundColor(*data);
      const wy_color ring =
          data->checked
              ? (enabled ? active
                         : (data->indicator_color.a != 0 ? active : kControlDisabledBorder))
              : (enabled ? border_color
                         : (data->indicator_border_color.a != 0 ? border_color
                                                                : kControlDisabledBorder));
      auto update_box = [&](Node* box, wy_node node_id, float width, float height, wy_color color,
                            bool is_circle, float left, float top) {
        if (box == nullptr) {
          return;
        }
        bool layout_changed = false;
        auto set_px = [&](wy_length& length, float value) {
          if (length.kind != WY_LENGTH_PX || length.value != value) {
            length.kind = WY_LENGTH_PX;
            length.value = value;
            layout_changed = true;
          }
        };
        set_px(box->style.width, width);
        set_px(box->style.height, height);
        if (left >= 0.0f && top >= 0.0f) {
          set_px(box->style.left, left);
          set_px(box->style.top, top);
        }
        bool paint_changed = false;
        if (!SameControlColor(box->style.background, color)) {
          box->style.background = color;
          paint_changed = true;
        }
        if (is_circle) {
          for (int corner = 0; corner < 4; ++corner) {
            if (box->style.border_radius[corner] != 999.0f) {
              box->style.border_radius[corner] = 999.0f;
              paint_changed = true;
            }
          }
        }
        if (layout_changed) {
          wenyi::RefreshPaintFlags(*box);
          wenyi::MarkDirty(lookup.ctx, node_id);
        } else if (paint_changed) {
          wenyi::RefreshPaintFlags(*box);
          wenyi::MarkPaintDirty(lookup.ctx, node_id);
        }
      };
      update_box(indicator, data->indicator_node, size, size, ring, true, -1.0f, -1.0f);
      update_box(face, data->face_node, face_size, face_size, background, true, 1.0f, 1.0f);
      const wy_color dot_color =
          data->mark_color.a != 0
              ? data->mark_color
              : (enabled ? active
                         : (data->indicator_color.a != 0 ? active : kControlDisabledBorder));
      update_box(dot, data->mark_node, dot_size, dot_size, dot_color, true,
                 (size - dot_size) * 0.5f, (size - dot_size) * 0.5f);
      if (dot != nullptr && dot->visible != data->checked) {
        dot->visible = data->checked;
        wenyi::MarkPaintDirty(lookup.ctx, data->mark_node);
      }
      return;
    }
    case WY_TYPE_TOGGLE: {
      Node* track = wenyi::FindNode(lookup.ctx, data->track_node);
      if (track == nullptr) {
        return;
      }
      const bool legacy_geometry = ChoiceUsesLegacyGeometry(*data);
      const float track_height = ChoiceToggleTrackHeight(*data);
      const float track_width = ChoiceToggleTrackWidth(*data);
      const float thumb_size = ChoiceToggleThumbSize(*data);
      const float padding =
          legacy_geometry ? 2.0f : std::max(0.0f, (track_height - thumb_size) * 0.5f);
      const wy_color active = ChoiceTrackActiveColor(*data, kControlInk);
      const wy_color off =
          ChoiceTrackColor(*data, enabled ? kControlToggleOff : kControlToggleOffDisabled);
      const wy_color face =
          data->checked
              ? (enabled ? active
                         : (data->track_active_color.a != 0 || data->indicator_color.a != 0
                                ? active
                                : kControlDisabledBorder))
              : off;
      const wy_color thumb_color = ChoiceThumbColor(*data, kControlFace);
      const int32_t justify = data->checked ? WY_JUSTIFY_END : WY_JUSTIFY_START;
      bool changed = false;
      bool layout_changed = false;
      auto set_px = [&](wy_length& length, float value) {
        if (length.kind != WY_LENGTH_PX || length.value != value) {
          length.kind = WY_LENGTH_PX;
          length.value = value;
          layout_changed = true;
        }
      };
      set_px(track->style.width, track_width);
      set_px(track->style.height, track_height);
      for (int corner = 0; corner < 4; ++corner) {
        if (track->style.padding[corner] != padding) {
          track->style.padding[corner] = padding;
          layout_changed = true;
        }
      }
      if (!SameControlColor(track->style.background, face)) {
        track->style.background = face;
        changed = true;
      }
      if (track->style.justify_content != justify) {
        track->style.justify_content = justify;
        layout_changed = true;
      }
      if (layout_changed) {
        wenyi::RefreshPaintFlags(*track);
        wenyi::MarkDirty(lookup.ctx, data->track_node);
      } else if (changed) {
        wenyi::RefreshPaintFlags(*track);
        wenyi::MarkPaintDirty(lookup.ctx, data->track_node);
      }
      Node* thumb = wenyi::FindNode(lookup.ctx, data->thumb_node);
      if (thumb != nullptr) {
        bool thumb_layout = false;
        auto set_thumb_px = [&](wy_length& length, float value) {
          if (length.kind != WY_LENGTH_PX || length.value != value) {
            length.kind = WY_LENGTH_PX;
            length.value = value;
            thumb_layout = true;
          }
        };
        set_thumb_px(thumb->style.width, thumb_size);
        set_thumb_px(thumb->style.height, thumb_size);
        bool thumb_paint = false;
        if (!SameControlColor(thumb->style.background, thumb_color)) {
          thumb->style.background = thumb_color;
          thumb_paint = true;
        }
        if (thumb_layout) {
          wenyi::RefreshPaintFlags(*thumb);
          wenyi::MarkDirty(lookup.ctx, data->thumb_node);
        } else if (thumb_paint) {
          wenyi::RefreshPaintFlags(*thumb);
          wenyi::MarkPaintDirty(lookup.ctx, data->thumb_node);
        }
      }
      return;
    }
    case WY_TYPE_RANGE: {
      Node* fill = wenyi::FindNode(lookup.ctx, data->fill_node);
      Node* track = wenyi::FindNode(lookup.ctx, data->track_node);
      Node* thumb = wenyi::FindNode(lookup.ctx, data->thumb_node);
      if (fill == nullptr || track == nullptr) {
        return;
      }
      const float track_thickness = ChoiceRangeTrackThickness(*data);
      const float track_radius = track_thickness * 0.5f;
      const float thumb_size = ChoiceRangeThumbSize(*data);
      const wy_color track_color = ChoiceTrackColor(*data, kControlTrack);
      const wy_color active = ChoiceTrackActiveColor(*data, kControlTrackFill);
      const bool has_active_override =
          data->track_active_color.a != 0 || data->indicator_color.a != 0;
      const wy_color fill_color =
          enabled ? active : (has_active_override ? active : kControlDisabledBorder);
      const wy_color thumb_color =
          ChoiceThumbColor(*data, enabled ? kControlInk : kControlDisabledBorder);
      double fraction = 0.0;
      if (data->max_value > data->min_value) {
        fraction = std::clamp((data->value - data->min_value) / (data->max_value - data->min_value),
                              0.0, 1.0);
      }
      auto set_vertical_metrics = [&](Node* node, wy_node node_id, bool is_track) {
        bool layout_changed = false;
        if (is_track && (node->style.height.kind != WY_LENGTH_PX ||
                         node->style.height.value != track_thickness)) {
          SetBoxLength(&node->style.height, WY_LENGTH_PX, track_thickness);
          layout_changed = true;
        }
        for (int corner = 0; corner < 4; ++corner) {
          if (node->style.border_radius[corner] != track_radius) {
            node->style.border_radius[corner] = track_radius;
            layout_changed = true;
          }
        }
        if (layout_changed) {
          wenyi::RefreshPaintFlags(*node);
          wenyi::MarkDirty(lookup.ctx, node_id);
        }
      };
      set_vertical_metrics(track, data->track_node, true);
      set_vertical_metrics(fill, data->fill_node, false);
      if (!SameControlColor(track->style.background, track_color)) {
        track->style.background = track_color;
        wenyi::RefreshPaintFlags(*track);
        wenyi::MarkPaintDirty(lookup.ctx, data->track_node);
      }
      const float percent = static_cast<float>(fraction * 100.0);
      if (fill->style.width.value != percent) {
        fill->style.width.value = percent;
        wenyi::RefreshPaintFlags(*fill);
        MarkVisualChildLayoutOrPaint(lookup.ctx, track, fill);
      }
      if (!SameControlColor(fill->style.background, fill_color)) {
        fill->style.background = fill_color;
        wenyi::RefreshPaintFlags(*fill);
        wenyi::MarkPaintDirty(lookup.ctx, data->fill_node);
      }
      if (thumb != nullptr) {
        bool paint_changed = false;
        bool geometry_changed = false;
        if (!SameControlColor(thumb->style.background, thumb_color)) {
          thumb->style.background = thumb_color;
          paint_changed = true;
        }
        if (thumb->style.width.kind != WY_LENGTH_PX || thumb->style.width.value != thumb_size) {
          SetBoxLength(&thumb->style.width, WY_LENGTH_PX, thumb_size);
          geometry_changed = true;
        }
        if (thumb->style.height.kind != WY_LENGTH_PX || thumb->style.height.value != thumb_size) {
          SetBoxLength(&thumb->style.height, WY_LENGTH_PX, thumb_size);
          geometry_changed = true;
        }
        // The thumb center travels from one track end to the other while the
        // thumb stays inside the track width: center = left + r + f * (w - 2r).
        // Absolute percentage positions at f*w and the transform subtracts 2r*f.
        const float left_percent = static_cast<float>(fraction * 100.0);
        const float tx = -thumb_size * static_cast<float>(fraction);
        const float ty = -thumb_size * 0.5f;
        bool layout_changed = geometry_changed;
        if (thumb->style.position != WY_POSITION_ABSOLUTE) {
          thumb->style.position = WY_POSITION_ABSOLUTE;
          layout_changed = true;
        }
        if (thumb->style.left.kind != WY_LENGTH_PERCENT ||
            std::fabs(thumb->style.left.value - left_percent) > 1.0e-4f) {
          SetBoxLength(&thumb->style.left, WY_LENGTH_PERCENT, left_percent);
          layout_changed = true;
        }
        if (thumb->style.top.kind != WY_LENGTH_PERCENT ||
            std::fabs(thumb->style.top.value - 50.0f) > 1.0e-4f) {
          SetBoxLength(&thumb->style.top, WY_LENGTH_PERCENT, 50.0f);
          layout_changed = true;
        }
        if (thumb->style.transform[0] != 1.0f || thumb->style.transform[1] != 0.0f ||
            thumb->style.transform[2] != 0.0f || thumb->style.transform[3] != 1.0f ||
            std::fabs(thumb->style.transform[4] - tx) > 1.0e-4f ||
            std::fabs(thumb->style.transform[5] - ty) > 1.0e-4f) {
          thumb->style.transform[0] = 1.0f;
          thumb->style.transform[1] = 0.0f;
          thumb->style.transform[2] = 0.0f;
          thumb->style.transform[3] = 1.0f;
          thumb->style.transform[4] = tx;
          thumb->style.transform[5] = ty;
          paint_changed = true;
        }
        if (layout_changed || paint_changed) {
          wenyi::RefreshPaintFlags(*thumb);
        }
        if (layout_changed) {
          MarkVisualChildLayoutOrPaint(lookup.ctx, track, thumb);
        } else if (paint_changed) {
          wenyi::MarkPaintDirty(lookup.ctx, data->thumb_node);
        }
      }
      return;
    }
    default:
      return;
  }
}

// Synchronizes the internal texture image of IconButton with WY_PROP_ICON.
// WY_PROP_ICON accepts only texture resource handles; font handles are
// rejected explicitly by the property setter because IconButton has no glyph
// payload to paint.
void UpdateActionVisuals(Lookup& lookup) {
  ComponentData* data = lookup.data;
  if (data == nullptr || data->type_id != WY_TYPE_ICON_BUTTON || data->icon_node == 0) {
    return;
  }
  Node* icon = wenyi::FindNode(lookup.ctx, data->icon_node);
  if (icon == nullptr) {
    return;
  }
  const bool has_texture =
      data->icon_handle != 0 && lookup.ctx->textures.Get(data->icon_handle) != nullptr;
  bool layout_changed = false;
  bool paint_changed = false;
  const int32_t display = has_texture ? WY_DISPLAY_BLOCK : WY_DISPLAY_NONE;
  if (icon->style.display != display) {
    icon->style.display = display;
    wenyi::RefreshPaintFlags(*icon);
    layout_changed = true;
  }
  const uint64_t texture = has_texture ? data->icon_handle : 0;
  if (icon->Extras().texture != texture) {
    icon->Extras().texture = texture;
    icon->Extras().image_src = wy_rect{};
    icon->Extras().image_fit = WY_FIT_CONTAIN;
    paint_changed = true;
  }
  if (layout_changed) {
    wenyi::MarkDirty(lookup.ctx, data->icon_node);
  } else if (paint_changed) {
    wenyi::MarkPaintDirty(lookup.ctx, data->icon_node);
  }
}

void UpdateOverlayVisuals(Lookup& lookup) {
  ComponentData* data = lookup.data;
  if (data == nullptr) {
    return;
  }
  SyncVisual(lookup);
  if (lookup.type == WY_TYPE_TOOLTIP && data->text_node != 0) {
    SetInternalChildText(lookup, data->text_node, data->text);
  } else if (lookup.type == WY_TYPE_MODAL) {
    if (data->title_node != 0) {
      SetInternalChildText(lookup, data->title_node, data->title);
    }
    if (data->message_node != 0) {
      SetInternalChildText(lookup, data->message_node, data->message);
    }
  } else if (lookup.type == WY_TYPE_NOTIFICATION && data->message_node != 0) {
    SetInternalChildText(lookup, data->message_node, data->message);
  }
}

// Keeps the checkbox/radio/switch accessibility value in sync with checked and
// indeterminate state. Checkbox reports 0.5 for the mixed (unchecked and
// indeterminate) state.
void UpdateChoiceA11yValue(Lookup& lookup) {
  if (lookup.data == nullptr || lookup.node == nullptr) {
    return;
  }
  const int32_t role = lookup.node->a11y_role;
  if (role == WY_A11Y_ROLE_CHECKBOX) {
    lookup.node->a11y_value_now =
        lookup.data->checked ? 1.0f : (lookup.data->indeterminate ? 0.5f : 0.0f);
  } else if (role == WY_A11Y_ROLE_RADIO || role == WY_A11Y_ROLE_SWITCH) {
    lookup.node->a11y_value_now = lookup.data->checked ? 1.0f : 0.0f;
  }
}

void SetCheckedState(Lookup& lookup, bool checked) {
  if (lookup.data == nullptr || lookup.data->checked == checked) {
    return;
  }
  if (lookup.type == WY_TYPE_RADIO && checked) {
    std::vector<wy_node> others;
    const int64_t group = lookup.data->radio_group;
    lookup.ctx->nodes.ForEach([&](Node& node) {
      if (node.id == lookup.id) {
        return;
      }
      ComponentData* data = wenyi::DataFor(lookup.ctx, node.id);
      if (data == nullptr || data->type_id != WY_TYPE_RADIO || !data->checked ||
          data->radio_group != group) {
        return;
      }
      if (group == 0 && node.parent != lookup.node->parent) {
        return;
      }
      others.push_back(node.id);
    });
    for (wy_node id : others) {
      Lookup other;
      other.ctx = lookup.ctx;
      other.id = id;
      other.node = wenyi::FindNode(lookup.ctx, id);
      other.data = wenyi::DataFor(lookup.ctx, id);
      other.type = WY_TYPE_RADIO;
      if (other.node != nullptr && other.data != nullptr) {
        SetCheckedState(other, false);
      }
    }
  }
  lookup.data->checked = checked;
  UpdateChoiceA11yValue(lookup);
  wenyi::ApplyStateStyle(lookup.ctx, lookup.id, *lookup.data);
  UpdateChoiceVisuals(lookup);
  wy_value payload = MakeBool(checked);
  wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_TOGGLED, &payload, nullptr, nullptr,
                                0, 0);
  if (lookup.type == WY_TYPE_RADIO) {
    wy_value selection = MakeI64(lookup.data->radio_group);
    wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_SELECTION_CHANGED, &selection,
                                  nullptr, nullptr, 0, 0);
  } else {
    wy_value checked_payload = MakeBool(checked);
    wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_CHECKED_CHANGED, &checked_payload,
                                  nullptr, nullptr, 0, 0);
  }
  wenyi::A11yNotifyStructure(lookup.ctx, lookup.id);
}

void SetOpenState(Lookup& lookup, bool open) {
  if (lookup.data == nullptr || lookup.data->open == open) {
    return;
  }
  if (open) {
    wenyi::OpenOverlayComponent(lookup.ctx, lookup.id, lookup.type);
  } else {
    (void)wenyi::OverlayRequestClose(lookup.ctx, lookup.id, WY_OVERLAY_DISMISS_REASON_PROGRAMMATIC,
                                     wenyi::kOverlayCloseEventNone, true, true);
  }
}

void SetRangeValue(Lookup& lookup, double value, bool dispatch) {
  if (lookup.data == nullptr) {
    return;
  }
  double next = value;
  if (lookup.data->max_value > lookup.data->min_value) {
    next = std::clamp(next, lookup.data->min_value, lookup.data->max_value);
  }
  if (!std::isfinite(next)) {
    return;
  }
  if (lookup.data->value == next) {
    return;
  }
  lookup.data->value = next;
  wenyi::ApplyStateStyle(lookup.ctx, lookup.id, *lookup.data);
  UpdateChoiceVisuals(lookup);
  if (dispatch) {
    wy_value payload = MakeF64(next);
    wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_VALUE_CHANGED, &payload, nullptr,
                                  nullptr, 0, 0);
  }
}

void SetProgressValue(Lookup& lookup, double progress) {
  if (lookup.data == nullptr) {
    return;
  }
  const double next = std::clamp(progress, 0.0, 1.0);
  if (lookup.data->progress == next) {
    return;
  }
  lookup.data->progress = next;
  UpdateFeedbackVisuals(lookup);
  wy_value payload = MakeF64(next);
  wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_VALUE_CHANGED, &payload, nullptr,
                                nullptr, 0, 0);
}

wy_status SetChoiceStyleProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                                 std::string_view operation) {
  ComponentData* data = lookup.data;
  if (data == nullptr) {
    return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
  }
  bool size_changed = false;
  switch (prop) {
    case WY_PROP_CONTROL_SIZE: {
      int64_t number = 0;
      if (!IntegerValue(value, &number) || number < 0 || number > 3) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "control_size must be 0..3", 39,
                    operation);
      }
      data->control_size = static_cast<int32_t>(number);
      size_changed = true;
      break;
    }
    case WY_PROP_INDICATOR_SIZE:
    case WY_PROP_TRACK_SIZE:
    case WY_PROP_THUMB_SIZE: {
      double number = 0.0;
      if (!NumericValue(value, &number) || !std::isfinite(number) || number < 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "control size must be non-negative", 33,
                    operation);
      }
      if (prop == WY_PROP_INDICATOR_SIZE) {
        data->indicator_size = number;
      } else if (prop == WY_PROP_TRACK_SIZE) {
        data->track_size = number;
      } else {
        data->thumb_size = number;
      }
      size_changed = true;
      break;
    }
    case WY_PROP_INDICATOR_COLOR:
    case WY_PROP_INDICATOR_BORDER_COLOR:
    case WY_PROP_INDICATOR_BACKGROUND_COLOR:
    case WY_PROP_MARK_COLOR:
    case WY_PROP_TRACK_COLOR:
    case WY_PROP_TRACK_ACTIVE_COLOR:
    case WY_PROP_THUMB_COLOR: {
      if (value.kind != WY_VALUE_COLOR) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "control color expects a color", 14,
                    operation);
      }
      if (prop == WY_PROP_INDICATOR_COLOR) {
        data->indicator_color = value.color;
      } else if (prop == WY_PROP_INDICATOR_BORDER_COLOR) {
        data->indicator_border_color = value.color;
      } else if (prop == WY_PROP_INDICATOR_BACKGROUND_COLOR) {
        data->indicator_background_color = value.color;
      } else if (prop == WY_PROP_MARK_COLOR) {
        data->mark_color = value.color;
      } else if (prop == WY_PROP_TRACK_COLOR) {
        data->track_color = value.color;
      } else if (prop == WY_PROP_TRACK_ACTIVE_COLOR) {
        data->track_active_color = value.color;
      } else {
        data->thumb_color = value.color;
      }
      break;
    }
    default:
      return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "property is not implemented for this type", 22,
                  operation);
  }
  if (size_changed) {
    wenyi::InvalidateLayout(lookup.ctx);
  }
  UpdateChoiceVisuals(lookup);
  return WY_OK;
}

wy_status SetActionProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                            std::string_view operation) {
  ComponentData* data = lookup.data;
  if (data == nullptr) {
    return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
  }
  if (prop >= WY_PROP_CONTROL_SIZE && prop <= WY_PROP_THUMB_SIZE) {
    return SetChoiceStyleProperty(lookup, prop, value, operation);
  }
  switch (prop) {
    case WY_PROP_LABEL: {
      std::string text;
      const wy_status status = wenyi::CopyInputString(value.str, &text, operation, lookup.ctx);
      if (status != WY_OK) {
        return status;
      }
      data->text = std::move(text);
      UpdateDisplay(lookup);
      if ((data->flags & 1u) == 0) {
        lookup.node->MutableA11yName() = data->text;
      }
      wenyi::A11yNotifyStructure(lookup.ctx, lookup.id);
      return WY_OK;
    }
    case WY_PROP_ICON: {
      if (value.handle != 0) {
        if (lookup.ctx->fonts.Get(value.handle) != nullptr) {
          return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT,
                      "icon expects a texture handle; font handles are not supported", 35,
                      operation);
        }
        if (lookup.ctx->textures.Get(value.handle) == nullptr) {
          return Fail(lookup.ctx, WY_ERR_INVALID_HANDLE, "icon handle is invalid", 34, operation);
        }
      }
      data->icon_handle = value.handle;
      UpdateActionVisuals(lookup);
      return WY_OK;
    }
    case WY_PROP_SIZE: {
      double size = 0.0;
      if (!NumericValue(value, &size) || !std::isfinite(size) || size < 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "size must be non-negative", 33,
                    operation);
      }
      data->size = size;
      SyncVisual(lookup);
      return WY_OK;
    }
    case WY_PROP_CHECKED: {
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "checked expects bool", 10, operation);
      }
      SetCheckedState(lookup, parsed);
      return WY_OK;
    }
    case WY_PROP_INDETERMINATE: {
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "indeterminate expects bool", 10,
                    operation);
      }
      if (data->indeterminate == parsed) {
        return WY_OK;
      }
      const bool previous = data->indeterminate;
      data->indeterminate = parsed;
      UpdateChoiceA11yValue(lookup);
      wenyi::ApplyStateStyle(lookup.ctx, lookup.id, *data);
      UpdateChoiceVisuals(lookup);
      wy_value payload = MakeBool(parsed);
      wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_INDETERMINATE_CHANGED, &payload,
                                    nullptr, nullptr, previous ? 1 : 0, 0);
      wenyi::A11yNotifyStructure(lookup.ctx, lookup.id);
      return WY_OK;
    }

    case WY_PROP_GROUP_ID: {
      int64_t number = 0;
      if (!IntegerValue(value, &number)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "group_id expects an integer", 25,
                    operation);
      }
      data->group_id = number;
      return WY_OK;
    }
    case WY_PROP_RADIO_GROUP: {
      int64_t number = 0;
      if (!IntegerValue(value, &number)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "radio_group expects an integer", 25,
                    operation);
      }
      data->radio_group = number;
      return WY_OK;
    }
    default:
      return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "property is not implemented for this type", 22,
                  operation);
  }
}

wy_status SetRangeProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                           std::string_view operation) {
  if (lookup.data == nullptr) {
    return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
  }
  if (prop >= WY_PROP_CONTROL_SIZE && prop <= WY_PROP_THUMB_SIZE) {
    return SetChoiceStyleProperty(lookup, prop, value, operation);
  }
  double number = 0.0;
  if (!NumericValue(value, &number) || !std::isfinite(number)) {
    return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "range property expects a finite number", 11,
                operation);
  }
  switch (prop) {
    case WY_PROP_VALUE:
      SetRangeValue(lookup, number, true);
      return WY_OK;
    case WY_PROP_MIN:
      lookup.data->min_value = number;
      if (lookup.data->max_value > lookup.data->min_value) {
        SetRangeValue(lookup, lookup.data->value, true);
      }
      UpdateChoiceVisuals(lookup);
      return WY_OK;
    case WY_PROP_MAX:
      lookup.data->max_value = number;
      if (lookup.data->max_value > lookup.data->min_value) {
        SetRangeValue(lookup, lookup.data->value, true);
      }
      UpdateChoiceVisuals(lookup);
      return WY_OK;
    case WY_PROP_STEP:
      if (number < 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "step must be non-negative", 39,
                    operation);
      }
      lookup.data->step = number;
      return WY_OK;
    default:
      return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "property is not implemented for this type", 22,
                  operation);
  }
}

wy_status SetListOffset(Lookup& lookup, double offset) {
  if (lookup.data == nullptr) {
    return WY_OK;
  }
  const double clamped = std::clamp(offset, 0.0, std::max(0.0, lookup.data->max_offset));
  if (lookup.data->offset == clamped) {
    return WY_OK;
  }
  const double previous_offset = lookup.data->offset;
  lookup.data->offset = clamped;
  try {
    RefreshList(lookup);
  } catch (...) {
    if (lookup.data != nullptr) {
      lookup.data->offset = previous_offset;
    }
    wenyi::SetStructuredError(lookup.ctx, WY_ERR_OUT_OF_MEMORY,
                              "list offset refresh allocation failed", WY_DOMAIN_COMPONENT, 1, 2,
                              "list.offset");
    return WY_ERR_OUT_OF_MEMORY;
  }
  wy_value payload = MakeF64(clamped);
  wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_SCROLLED, &payload, nullptr,
                                nullptr, 0, 0);
  return WY_OK;
}

namespace {

constexpr int64_t kMaxMaterializedRows = 256;

std::string ListItemText(Lookup& lookup, int64_t index) {
  ComponentData& data = *lookup.data;
  uint32_t count = static_cast<uint32_t>(std::max<int64_t>(0, data.item_count));
  if (index < 0 || static_cast<uint32_t>(index) >= count) {
    return std::string();
  }
  const uint32_t position = static_cast<uint32_t>(index);
  if (data.has_provider) {
    wy_str text = {};
    if (data.provider.text != nullptr &&
        data.provider.text(data.provider.user, position, &text) == WY_OK && text.len != 0 &&
        text.data != nullptr) {
      return std::string(text.data, text.len);
    }
    if (data.provider.item != nullptr) {
      wy_data_item item = {};
      item.struct_size = WY_DATA_ITEM_MIN_SIZE;
      if (data.provider.item(data.provider.user, position, &item) == WY_OK && item.text.len != 0 &&
          item.text.data != nullptr) {
        return std::string(item.text.data, item.text.len);
      }
    }
    return std::string();
  }
  return static_cast<size_t>(index) < data.items.size() ? data.items[static_cast<size_t>(index)]
                                                        : std::string();
}

double ListItemHeight(Lookup& lookup, int64_t index) {
  ComponentData& data = *lookup.data;
  double height = data.item_height > 0.0 ? data.item_height : 24.0;
  if (data.has_provider && data.provider.item != nullptr && index >= 0 && index < data.item_count) {
    wy_data_item item = {};
    item.struct_size = WY_DATA_ITEM_MIN_SIZE;
    if (data.provider.item(data.provider.user, static_cast<uint32_t>(index), &item) == WY_OK &&
        item.height > 0.0f) {
      height = item.height;
    }
  }
  return std::max(1.0, height);
}

bool ListItemDisabledInLookup(Lookup& lookup, int64_t index) {
  ComponentData& data = *lookup.data;
  if (!data.has_provider || data.provider.item == nullptr || index < 0 ||
      index >= data.item_count) {
    return false;
  }
  wy_data_item item = {};
  item.struct_size = WY_DATA_ITEM_MIN_SIZE;
  if (data.provider.item(data.provider.user, static_cast<uint32_t>(index), &item) != WY_OK) {
    return false;
  }
  return (item.flags & WY_DATA_ITEM_FLAG_DISABLED) != 0;
}

}  // namespace

void ComputeListVisibleRange(Lookup& lookup, int64_t* first, int64_t* last) {
  if (first == nullptr || last == nullptr) {
    return;
  }
  *first = -1;
  *last = -1;
  if (lookup.data == nullptr || lookup.data->item_count <= 0) {
    return;
  }
  const double height = lookup.data->item_height > 0.0 ? lookup.data->item_height : 24.0;
  const double viewport = lookup.data->viewport_extent > 0.0
                              ? lookup.data->viewport_extent
                              : static_cast<double>(lookup.node->layout.h);
  if (lookup.data->variable_height) {
    *first = lookup.data->first_materialized;
    *last = lookup.data->last_materialized;
    return;
  }
  int64_t first_index = static_cast<int64_t>(std::floor(lookup.data->offset / height));
  first_index = std::clamp<int64_t>(first_index, 0, lookup.data->item_count - 1);
  int64_t last_index = first_index;
  if (viewport > 0.0) {
    last_index =
        static_cast<int64_t>(std::floor((lookup.data->offset + viewport - 1.0e-6) / height));
    last_index = std::clamp<int64_t>(last_index, first_index, lookup.data->item_count - 1);
  }
  *first = first_index;
  *last = last_index;
}

bool SameRowColor(const wy_color& a, const wy_color& b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

bool FocusRecipeHasBorder(const wy_style& focus) {
  if (focus.border_color.a != 0) {
    return true;
  }
  for (int index = 0; index < 4; ++index) {
    if (focus.border_colors[index].a != 0 || focus.border_width[index] != 0.0f) {
      return true;
    }
  }
  return false;
}

bool FocusRecipeHasShadow(const wy_style& focus) {
  return focus.shadow_color.a != 0 || focus.shadow_ambient_color.a != 0 ||
         focus.shadow_offset_x != 0.0f || focus.shadow_offset_y != 0.0f ||
         focus.shadow_blur != 0.0f || focus.shadow_ambient_offset_x != 0.0f ||
         focus.shadow_ambient_offset_y != 0.0f || focus.shadow_ambient_blur != 0.0f;
}

bool FocusRecipeHasTransform(const wy_style& focus) {
  return focus.transform[0] != 1.0f || focus.transform[1] != 0.0f || focus.transform[2] != 0.0f ||
         focus.transform[3] != 1.0f || focus.transform[4] != 0.0f || focus.transform[5] != 0.0f;
}

void ResetRowVisualStyle(wy_style& style) {
  style.background = wy_color{};
  style.border_color = wy_color{};
  for (int index = 0; index < 4; ++index) {
    style.border_colors[index] = wy_color{};
    style.border_width[index] = 0.0f;
    style.border_radius[index] = 0.0f;
  }
  style.shadow_color = wy_color{};
  style.shadow_offset_x = 0.0f;
  style.shadow_offset_y = 0.0f;
  style.shadow_blur = 0.0f;
  style.shadow_ambient_color = wy_color{};
  style.shadow_ambient_offset_x = 0.0f;
  style.shadow_ambient_offset_y = 0.0f;
  style.shadow_ambient_blur = 0.0f;
  style.opacity = 1.0f;
  style.transform[0] = 1.0f;
  style.transform[1] = 0.0f;
  style.transform[2] = 0.0f;
  style.transform[3] = 1.0f;
  style.transform[4] = 0.0f;
  style.transform[5] = 0.0f;
  style.blend_mode = WY_BLEND_SRC_OVER;
  style.blur_radius = 0.0f;
}

void CopyRowVisualRecipe(wy_style& target, const wy_style& recipe) {
  target.background = recipe.background;
  target.border_color = recipe.border_color;
  for (int index = 0; index < 4; ++index) {
    target.border_colors[index] = recipe.border_colors[index];
    target.border_width[index] = recipe.border_width[index];
    target.border_radius[index] = recipe.border_radius[index];
  }
  target.shadow_color = recipe.shadow_color;
  target.shadow_offset_x = recipe.shadow_offset_x;
  target.shadow_offset_y = recipe.shadow_offset_y;
  target.shadow_blur = recipe.shadow_blur;
  target.shadow_ambient_color = recipe.shadow_ambient_color;
  target.shadow_ambient_offset_x = recipe.shadow_ambient_offset_x;
  target.shadow_ambient_offset_y = recipe.shadow_ambient_offset_y;
  target.shadow_ambient_blur = recipe.shadow_ambient_blur;
  target.opacity = recipe.opacity;
  for (int index = 0; index < 6; ++index) {
    target.transform[index] = recipe.transform[index];
  }
  target.blend_mode = recipe.blend_mode;
  target.blur_radius = recipe.blur_radius;
}

void OverlayFocusRecipe(wy_style& recipe, const wy_style& focus, bool keep_background) {
  const bool has_border = FocusRecipeHasBorder(focus);
  if (has_border) {
    recipe.border_color = focus.border_color;
    bool any_width = false;
    for (int index = 0; index < 4; ++index) {
      recipe.border_colors[index] = focus.border_colors[index];
      recipe.border_width[index] = focus.border_width[index];
      any_width = any_width || recipe.border_width[index] > 0.0f;
    }
    if (!any_width && (focus.border_color.a != 0 || focus.border_colors[0].a != 0 ||
                       focus.border_colors[1].a != 0 || focus.border_colors[2].a != 0 ||
                       focus.border_colors[3].a != 0)) {
      for (int index = 0; index < 4; ++index) {
        recipe.border_width[index] = 1.0f;
      }
    }
  } else if (keep_background && recipe.background.a != 0 && focus.background.a != 0) {
    // A focus recipe with only a fill color overlays a ring around the
    // selected row fill so both the selection and focus visual stay visible.
    recipe.border_color = focus.background;
    for (int index = 0; index < 4; ++index) {
      recipe.border_width[index] = 1.0f;
    }
  }
  if (!keep_background) {
    recipe.background = focus.background;
  }
  bool has_radius = false;
  for (int index = 0; index < 4; ++index) {
    if (focus.border_radius[index] != 0.0f) {
      has_radius = true;
    }
  }
  if (has_radius) {
    for (int index = 0; index < 4; ++index) {
      recipe.border_radius[index] = focus.border_radius[index];
    }
  }
  if (FocusRecipeHasShadow(focus)) {
    recipe.shadow_color = focus.shadow_color;
    recipe.shadow_offset_x = focus.shadow_offset_x;
    recipe.shadow_offset_y = focus.shadow_offset_y;
    recipe.shadow_blur = focus.shadow_blur;
    recipe.shadow_ambient_color = focus.shadow_ambient_color;
    recipe.shadow_ambient_offset_x = focus.shadow_ambient_offset_x;
    recipe.shadow_ambient_offset_y = focus.shadow_ambient_offset_y;
    recipe.shadow_ambient_blur = focus.shadow_ambient_blur;
  }
  if (FocusRecipeHasTransform(focus)) {
    for (int index = 0; index < 6; ++index) {
      recipe.transform[index] = focus.transform[index];
    }
  }
  if (focus.opacity != 1.0f) {
    recipe.opacity = focus.opacity;
  }
  if (focus.blur_radius != 0.0f) {
    recipe.blur_radius = focus.blur_radius;
  }
  if (focus.blend_mode != WY_BLEND_SRC_OVER) {
    recipe.blend_mode = focus.blend_mode;
  }
}

void ApplyListRowStyles(Lookup& lookup) {
  ComponentData* data = lookup.data;
  if (lookup.ctx == nullptr || data == nullptr || lookup.type != WY_TYPE_LIST) {
    return;
  }
  Node* host = lookup.node;
  const bool host_enabled = host != nullptr && host->enabled;
  const bool host_focused = host != nullptr && host->focused && data->focus_visible;
  auto pick_style = [&](uint32_t state) -> const wy_style* {
    if (state < WY_STYLE_STATE_NORMAL || state > WY_STYLE_STATE_ERROR) {
      return nullptr;
    }
    return data->state_styles[state].has_value() ? &*data->state_styles[state] : nullptr;
  };
  bool changed = false;
  for (size_t index = 0; index < data->item_nodes.size(); ++index) {
    Node* row = wenyi::FindNode(lookup.ctx, data->item_nodes[index]);
    if (row == nullptr) {
      continue;
    }
    const wy_style previous = row->style;
    const int64_t row_index = data->first_materialized + static_cast<int64_t>(index);
    const bool row_disabled = !host_enabled || ListItemDisabledInLookup(lookup, row_index);
    const bool row_selected = row_index >= 0 && row_index == data->selected_index;
    ResetRowVisualStyle(row->style);
    if (data->row_state_styles) {
      const wy_style* chosen = nullptr;
      uint32_t chosen_state = 0;
      auto pick = [&](uint32_t state) {
        if (chosen == nullptr) {
          chosen = pick_style(state);
          if (chosen != nullptr) {
            chosen_state = state;
          }
        }
      };
      if (row_disabled) {
        pick(WY_STYLE_STATE_DISABLED);
      }
      if (row_selected) {
        pick(WY_STYLE_STATE_SELECTED);
      }
      if (row_index >= 0 && row_index == data->pressed_row) {
        pick(WY_STYLE_STATE_PRESSED);
      }
      if (row_index >= 0 && row_index == data->hovered_row) {
        pick(WY_STYLE_STATE_HOVER);
      }
      pick(WY_STYLE_STATE_NORMAL);
      if (chosen != nullptr) {
        CopyRowVisualRecipe(row->style, *chosen);
      }
      const wy_style* focus = pick_style(WY_STYLE_STATE_FOCUS);
      if (host_focused && row_selected && !row_disabled && focus != nullptr) {
        const bool keep_background =
            chosen_state == WY_STYLE_STATE_SELECTED && row->style.background.a != 0;
        OverlayFocusRecipe(row->style, *focus, keep_background);
      }
    }
    row->style.struct_size = sizeof(row->style);
    bool row_changed = false;
    bool row_layout_changed = false;
    if (!SameRowColor(previous.background, row->style.background) ||
        !SameRowColor(previous.border_color, row->style.border_color) ||
        previous.opacity != row->style.opacity || previous.blend_mode != row->style.blend_mode ||
        previous.blur_radius != row->style.blur_radius ||
        !SameRowColor(previous.shadow_color, row->style.shadow_color) ||
        previous.shadow_offset_x != row->style.shadow_offset_x ||
        previous.shadow_offset_y != row->style.shadow_offset_y ||
        previous.shadow_blur != row->style.shadow_blur ||
        !SameRowColor(previous.shadow_ambient_color, row->style.shadow_ambient_color) ||
        previous.shadow_ambient_offset_x != row->style.shadow_ambient_offset_x ||
        previous.shadow_ambient_offset_y != row->style.shadow_ambient_offset_y ||
        previous.shadow_ambient_blur != row->style.shadow_ambient_blur) {
      row_changed = true;
    }
    for (int corner = 0; corner < 4; ++corner) {
      if (previous.border_radius[corner] != row->style.border_radius[corner] ||
          !SameRowColor(previous.border_colors[corner], row->style.border_colors[corner])) {
        row_changed = true;
      }
      if (previous.border_width[corner] != row->style.border_width[corner]) {
        row_changed = true;
        row_layout_changed = true;
      }
    }
    for (int transform_index = 0; transform_index < 6; ++transform_index) {
      if (previous.transform[transform_index] != row->style.transform[transform_index]) {
        row_changed = true;
      }
    }
    if (row_changed) {
      wenyi::RefreshPaintFlags(*row);
      if (row_layout_changed) {
        wenyi::MarkDirty(lookup.ctx, data->item_nodes[index]);
      } else {
        wenyi::MarkPaintDirty(lookup.ctx, data->item_nodes[index]);
      }
      changed = true;
    }
  }
  if (changed) {
    wenyi::MarkPaintDirty(lookup.ctx, lookup.id);
  }
}

void RefreshList(Lookup& lookup) {
  ComponentData* data = lookup.data;
  if (data == nullptr) {
    return;
  }
  data->hovered_row = -1;
  data->pressed_row = -1;
  int64_t count = data->item_count;
  if (data->has_provider && data->provider.count != nullptr) {
    uint32_t provider_count = 0;
    if (data->provider.count(data->provider.user, &provider_count) == WY_OK) {
      count = provider_count;
    }
  } else if (!data->has_provider) {
    count = static_cast<int64_t>(data->items.size());
  }
  data->item_count = std::max<int64_t>(0, count);
  if (data->selected_index >= data->item_count) {
    data->selected_index = -1;
  }
  const double viewport =
      lookup.node->layout.h > 0.0f ? lookup.node->layout.h : data->viewport_extent;
  data->viewport_extent = viewport;
  double content = 0.0;
  for (int64_t index = 0; index < data->item_count; ++index) {
    content += ListItemHeight(lookup, index);
    if (content > 1.0e12) {
      break;
    }
  }
  data->content_extent = content;
  data->max_offset = std::max(0.0, content - viewport);
  data->offset = std::clamp(data->offset, 0.0, data->max_offset);

  const bool recycling = data->recycle;
  std::vector<wy_node> old_nodes;
  if (recycling) {
    old_nodes = std::move(data->item_nodes);
    data->item_nodes.clear();
  } else {
    for (wy_node node : data->item_nodes) {
      wenyi::DestroyNode(lookup.ctx, node);
    }
    data->item_nodes.clear();
  }
  data->first_materialized = -1;
  data->last_materialized = -1;

  int64_t first = 0;
  double cursor = 0.0;
  int64_t index = 0;
  for (; index < data->item_count; ++index) {
    const double height = ListItemHeight(lookup, index);
    if (cursor + height > data->offset) {
      first = index;
      break;
    }
    cursor += height;
  }
  if (index >= data->item_count) {
    first = data->item_count;
  }
  const int64_t overscan = std::max<int64_t>(0, data->overscan);
  // kMaxMaterializedRows bounds the *window* of rows retained around `first`,
  // not an absolute row index; long lists must still materialize rows after
  // scrolling past the first window.
  const int64_t bounded_count =
      std::min<int64_t>(data->item_count, first + static_cast<int64_t>(kMaxMaterializedRows));
  if (data->item_count > 0 && first < bounded_count) {
    int64_t last = first;
    double visible = 0.0;
    double top = cursor;
    while (last < data->item_count && last < bounded_count &&
           (visible < viewport + static_cast<double>(overscan) * ListItemHeight(lookup, last) ||
            last == first)) {
      visible += ListItemHeight(lookup, last);
      ++last;
      top += ListItemHeight(lookup, last - 1);
      if (!std::isfinite(top)) {
        break;
      }
    }
    last = std::min<int64_t>(data->item_count, last + overscan);
    last = std::min<int64_t>(bounded_count, last);
    data->first_materialized = first;
    data->last_materialized = last - 1;
    double y = 0.0;
    for (int64_t row = 0; row < first; ++row) {
      y += ListItemHeight(lookup, row);
    }
    y -= data->offset;
    const bool row_template =
        lookup.type == WY_TYPE_LIST && data->has_provider && data->provider.row_builder != nullptr;
    size_t reuse_cursor = 0;
    std::vector<wy_node> next_nodes;
    next_nodes.reserve(static_cast<size_t>(last - first));
    for (int64_t row = first; row < last; ++row) {
      const double height = ListItemHeight(lookup, row);
      wy_style style = {};
      wy_style_init(&style, sizeof(style));
      style.position = WY_POSITION_ABSOLUTE;
      style.left.kind = WY_LENGTH_PX;
      style.left.value = 0.0f;
      style.top.kind = WY_LENGTH_PX;
      style.top.value = static_cast<float>(y);
      style.width.kind = WY_LENGTH_PERCENT;
      style.width.value = 100.0f;
      style.height.kind = WY_LENGTH_PX;
      style.height.value = static_cast<float>(height);
      style.padding[1] = kListRowHorizontalPadding;
      style.padding[3] = kListRowHorizontalPadding;
      if (row_template) {
        style.display = WY_DISPLAY_ROW;
        style.align_items = WY_ALIGN_CENTER;
      }
      const wy_node_kind kind = row_template ? WY_NODE_BOX : WY_NODE_TEXT;
      wy_node row_node = 0;
      Node* node = nullptr;
      while (recycling && reuse_cursor < old_nodes.size()) {
        const wy_node candidate = old_nodes[reuse_cursor++];
        Node* candidate_node = wenyi::FindNode(lookup.ctx, candidate);
        if (candidate_node == nullptr) {
          continue;
        }
        if (candidate_node->kind != kind) {
          wenyi::DestroyNode(lookup.ctx, candidate);
          continue;
        }
        row_node = candidate;
        node = candidate_node;
        break;
      }
      if (row_node == 0) {
        row_node = CreateInternalNode(lookup, kind, &style);
        if (row_node == 0) {
          break;
        }
        node = wenyi::FindNode(lookup.ctx, row_node);
      } else if (node != nullptr) {
        node->style = style;
        node->style.struct_size = sizeof(node->style);
        wenyi::RefreshPaintFlags(*node);
        if (kind == WY_NODE_BOX) {
          std::vector<wy_node> children = node->children;
          for (wy_node child : children) {
            wenyi::DestroyNode(lookup.ctx, child);
          }
        }
      }
      if (node != nullptr) {
        node->a11y_role = WY_A11Y_ROLE_LIST_ITEM;
        node->a11y_flags = 0;
        node->a11y_value_now = static_cast<float>(row);
        if (row_template) {
          node->text.clear();
          (void)data->provider.row_builder(data->provider.user, lookup.ctx,
                                           static_cast<uint32_t>(row), row_node);
        } else {
          node->text = ListItemText(lookup, row);
          wenyi::CopyNodeTextStyle(*node, *lookup.node);
          // Rows are single-line fixed-height items; give the line box the row
          // height so the baseline lands on the row's vertical center.
          node->text_style.line_height = static_cast<float>(height);
        }
        wenyi::MarkDirty(lookup.ctx, row_node);
      }
      next_nodes.push_back(row_node);
      y += height;
    }
    for (; reuse_cursor < old_nodes.size(); ++reuse_cursor) {
      if (wenyi::FindNode(lookup.ctx, old_nodes[reuse_cursor]) != nullptr) {
        wenyi::DestroyNode(lookup.ctx, old_nodes[reuse_cursor]);
      }
    }
    data->item_nodes = std::move(next_nodes);
  } else {
    for (wy_node node : old_nodes) {
      if (wenyi::FindNode(lookup.ctx, node) != nullptr) {
        wenyi::DestroyNode(lookup.ctx, node);
      }
    }
  }
  ApplyListRowStyles(lookup);
  wenyi::BringScrollbarNodesToFront(lookup.ctx, lookup.id, *data);
  wenyi::MarkDirty(lookup.ctx, lookup.id);
  wenyi::InvalidateLayout(lookup.ctx);
}

wy_status SetListProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                          std::string_view operation) try {
  ComponentData* data = lookup.data;
  if (data == nullptr) {
    return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
  }
  switch (prop) {
    case WY_PROP_ITEM_HEIGHT: {
      double number = 0.0;
      if (!NumericValue(value, &number) || !std::isfinite(number) || number < 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "item_height must be non-negative", 33,
                    operation);
      }
      data->item_height = number;
      RefreshList(lookup);
      return WY_OK;
    }
    case WY_PROP_SELECTED_INDEX: {
      int64_t number = 0;
      if (!IntegerValue(value, &number)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "selected_index expects an integer", 25,
                    operation);
      }
      if (number < -1 || (data->item_count > 0 && number >= data->item_count)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "selected_index is out of range", 39,
                    operation);
      }
      data->selected_index = number;
      ApplyListRowStyles(lookup);
      wenyi::MarkPaintDirty(lookup.ctx, lookup.id);
      wy_value payload = MakeI64(number);
      wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_SELECTION_CHANGED, &payload,
                                    nullptr, nullptr, 0, 0);
      wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_ITEM_SELECTED, &payload,
                                    nullptr, nullptr, 0, 0);
      return WY_OK;
    }
    case WY_PROP_OFFSET: {
      double number = 0.0;
      if (!NumericValue(value, &number) || !std::isfinite(number)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "offset expects a finite number", 11,
                    operation);
      }
      return SetListOffset(lookup, number);
    }
    case WY_PROP_MAX_OFFSET: {
      double number = 0.0;
      if (!NumericValue(value, &number) || !std::isfinite(number) || number < 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "max_offset must be non-negative", 38,
                    operation);
      }
      data->max_offset = number;
      data->max_offset_set = true;
      data->offset = std::min(data->offset, number);
      RefreshList(lookup);
      return WY_OK;
    }
    case WY_PROP_OVERSCAN: {
      int64_t number = 0;
      if (!IntegerValue(value, &number) || number < 0 || number > kMaxMaterializedRows) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "overscan is out of range", 39, operation);
      }
      data->overscan = number;
      RefreshList(lookup);
      return WY_OK;
    }
    case WY_PROP_RECYCLE:
    case WY_PROP_VARIABLE_HEIGHT:
    case WY_PROP_ROW_STATE_STYLES: {
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "list flag expects bool", 10, operation);
      }
      if (prop == WY_PROP_RECYCLE) {
        data->recycle = parsed;
      } else if (prop == WY_PROP_VARIABLE_HEIGHT) {
        data->variable_height = parsed;
      } else {
        if (data->row_state_styles == parsed) {
          return WY_OK;
        }
        data->row_state_styles = parsed;
        wenyi::ApplyStateStyle(lookup.ctx, lookup.id, *data);
        return WY_OK;
      }
      return WY_OK;
    }
    case WY_PROP_DATA_PROVIDER: {
      if (value.kind != WY_VALUE_POINTER) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "data_provider expects a pointer", 19,
                    operation);
      }
      if (value.ptr == nullptr) {
        data->has_provider = false;
        data->provider = {};
      } else {
        const auto* provider = static_cast<const wy_data_provider*>(value.ptr);
        if (provider->struct_size < WY_DATA_PROVIDER_MIN_SIZE || provider->reserved[0] != 0 ||
            provider->reserved[1] != 0 || provider->count == nullptr ||
            (provider->item == nullptr && provider->text == nullptr)) {
          return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "data provider is invalid", 40,
                      operation);
        }
        data->provider = *provider;
        data->provider.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
        if (data->provider.text == nullptr && data->text_provider != nullptr) {
          data->provider.text = data->text_provider;
        }
        data->has_provider = true;
      }
      RefreshList(lookup);
      wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_DATA_CHANGED, nullptr, nullptr,
                                    nullptr, 0, 0);
      return WY_OK;
    }
    default:
      return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "property is not implemented for this type", 22,
                  operation);
  }
} catch (...) {
  return Fail(lookup.ctx, WY_ERR_OUT_OF_MEMORY, "list property allocation failed", 1, operation);
}

wy_status SetMenuProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                          std::string_view operation) {
  ComponentData* data = lookup.data;
  if (data == nullptr) {
    return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
  }
  switch (prop) {
    case WY_PROP_ITEM_HEIGHT: {
      double number = 0.0;
      if (!NumericValue(value, &number) || !std::isfinite(number) || number < 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "item_height must be non-negative", 33,
                    operation);
      }
      data->item_height = number;
      wenyi::RefreshContextMenu(lookup.ctx, lookup.id);
      wenyi::ApplyStateStyle(lookup.ctx, lookup.id, *data);
      return WY_OK;
    }
    case WY_PROP_SELECTED_INDEX: {
      int64_t number = -1;
      if (!IntegerValue(value, &number) || number < -1 ||
          (data->item_count > 0 && number >= data->item_count)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "selected_index is out of range", 39,
                    operation);
      }
      if (number >= 0) {
        const MenuItemRecord& item = data->menu_items[static_cast<size_t>(number)];
        if ((item.flags & (WY_DATA_ITEM_FLAG_DISABLED | WY_DATA_ITEM_FLAG_SEPARATOR)) != 0) {
          return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "selected menu item is not selectable",
                      39, operation);
        }
      }
      data->selected_index = static_cast<int32_t>(number);
      wenyi::SyncContextMenuSelectionVisuals(lookup.ctx, lookup.id);
      wy_value payload = MakeI64(number);
      wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_SELECTION_CHANGED, &payload,
                                    nullptr, nullptr, 0, 0);
      wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_ITEM_SELECTED, &payload,
                                    nullptr, nullptr, 0, 0);
      return WY_OK;
    }
    case WY_PROP_OPEN: {
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "open expects bool", 10, operation);
      }
      if (parsed == data->open) {
        return WY_OK;
      }
      if (parsed) {
        const wy_node return_focus =
            lookup.ctx != nullptr && lookup.ctx->focused != lookup.id ? lookup.ctx->focused : 0;
        if (!wenyi::OpenContextMenuAt(lookup.ctx, lookup.id, data->menu_x, data->menu_y,
                                      return_focus)) {
          return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "context menu could not open", 24,
                      operation);
        }
      } else {
        (void)wenyi::OverlayRequestClose(lookup.ctx, lookup.id,
                                         WY_OVERLAY_DISMISS_REASON_PROGRAMMATIC,
                                         wenyi::kOverlayCloseEventNone, true, true);
      }
      return WY_OK;
    }
    case WY_PROP_DATA_PROVIDER: {
      if (value.kind != WY_VALUE_POINTER) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "data_provider expects a pointer", 19,
                    operation);
      }
      if (value.ptr == nullptr) {
        data->has_provider = false;
        data->provider = {};
      } else {
        const auto* provider = static_cast<const wy_data_provider*>(value.ptr);
        if (provider->struct_size < WY_DATA_PROVIDER_MIN_SIZE || provider->reserved[0] != 0 ||
            provider->reserved[1] != 0 || provider->count == nullptr ||
            (provider->item == nullptr && provider->text == nullptr)) {
          return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "data provider is invalid", 40,
                      operation);
        }
        data->provider = *provider;
        data->provider.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
        if (data->provider.text == nullptr && data->text_provider != nullptr) {
          data->provider.text = data->text_provider;
        }
        data->has_provider = true;
        data->menu_default_text = false;
      }
      wenyi::RefreshContextMenu(lookup.ctx, lookup.id);
      wenyi::ApplyStateStyle(lookup.ctx, lookup.id, *data);
      wy_value payload = MakeBool(data->has_provider);
      wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_DATA_CHANGED, &payload, nullptr,
                                    nullptr, 0, 0);
      return WY_OK;
    }
    case WY_PROP_OVERLAY_Z:
    case WY_PROP_CLOSE_ON_FOCUS_LOSS:
    case WY_PROP_SCROLL_LOCK:
    case WY_PROP_RETURN_FOCUS_FALLBACK:
      return SetOverlayProperty(lookup, prop, value, operation);
    default:
      return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "property is not implemented for this type", 22,
                  operation);
  }
}

wy_status SetScrollProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                            std::string_view operation) {
  ComponentData* data = lookup.data;
  if (data == nullptr) {
    return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
  }
  double number = 0.0;
  switch (prop) {
    case WY_PROP_OFFSET:
      if (lookup.type != WY_TYPE_SCROLL_AREA) {
        break;
      }
      if (!NumericValue(value, &number) || !std::isfinite(number) || number < 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "offset must be non-negative", 38,
                    operation);
      }
      data->offset = data->max_offset_set ? std::min(number, data->max_offset) : number;
      SyncScrollVisual(lookup);
      {
        wy_value payload = MakeF64(data->offset);
        wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_SCROLLED, &payload, nullptr,
                                      nullptr, 0, 0);
      }
      return WY_OK;
    case WY_PROP_MAX_OFFSET:
      if (!NumericValue(value, &number) || !std::isfinite(number) || number < 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "max_offset must be non-negative", 38,
                    operation);
      }
      data->max_offset = number;
      data->max_offset_set = true;
      data->offset = std::min(data->offset, number);
      SyncScrollVisual(lookup);
      return WY_OK;
    case WY_PROP_THICKNESS:
      if (!NumericValue(value, &number) || !std::isfinite(number) || number <= 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "thickness must be positive", 39,
                    operation);
      }
      data->thickness = number;
      UpdateOverlayVisuals(lookup);
      if (lookup.type == WY_TYPE_SCROLLBAR) {
        UpdateFeedbackVisuals(lookup);
      } else if (lookup.type == WY_TYPE_SCROLL_AREA) {
        wenyi::SyncScrollIndicatorComponent(lookup.ctx, lookup.id);
      }
      return WY_OK;
    case WY_PROP_SCROLLBAR_TRACK_COLOR:
    case WY_PROP_SCROLLBAR_THUMB_COLOR:
    case WY_PROP_SCROLLBAR_THUMB_HOVER_COLOR:
    case WY_PROP_SCROLLBAR_THUMB_PRESSED_COLOR: {
      if (value.kind != WY_VALUE_COLOR) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "scrollbar color expects a color", 14,
                    operation);
      }
      if (prop == WY_PROP_SCROLLBAR_TRACK_COLOR) {
        data->scrollbar_track_color = value.color;
        data->scrollbar_track_color_set = true;
      } else if (prop == WY_PROP_SCROLLBAR_THUMB_COLOR) {
        data->scrollbar_thumb_color = value.color;
      } else if (prop == WY_PROP_SCROLLBAR_THUMB_HOVER_COLOR) {
        data->scrollbar_thumb_hover_color = value.color;
      } else {
        data->scrollbar_thumb_pressed_color = value.color;
      }
      if (lookup.type == WY_TYPE_SCROLLBAR) {
        SyncVisual(lookup);
        UpdateFeedbackVisuals(lookup);
      } else if (lookup.type == WY_TYPE_SCROLL_AREA) {
        wenyi::SyncScrollIndicatorComponent(lookup.ctx, lookup.id);
      }
      return WY_OK;
    }
    case WY_PROP_SCROLLBAR_RADIUS: {
      if (!NumericValue(value, &number) || !std::isfinite(number) || number < -1.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "scrollbar_radius must be >= -1", 39,
                    operation);
      }
      data->scrollbar_radius = number < 0.0 ? -1.0 : number;
      if (lookup.type == WY_TYPE_SCROLLBAR) {
        SyncVisual(lookup);
        UpdateFeedbackVisuals(lookup);
      } else if (lookup.type == WY_TYPE_SCROLL_AREA) {
        wenyi::SyncScrollIndicatorComponent(lookup.ctx, lookup.id);
      }
      return WY_OK;
    }
    case WY_PROP_VERTICAL: {
      if (lookup.type != WY_TYPE_SCROLL_AREA && lookup.type != WY_TYPE_SCROLLBAR) {
        break;
      }
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "vertical expects bool", 10, operation);
      }
      bool orientation_changed = false;
      if (lookup.type == WY_TYPE_SCROLL_AREA) {
        if (data->vertical != parsed) {
          orientation_changed = true;
          data->vertical = parsed;
          // Content layouts carry the applied shift along the old axis; reset
          // the bookkeeping and invalidate layout so a fresh pass clears stale
          // shifts before the new active axis is measured.
          data->scroll_applied_offset = 0.0;
          data->scroll_layout_pass = UINT64_MAX;
          data->viewport_extent = 0.0;
          data->content_extent = 0.0;
          if (!data->max_offset_set) {
            data->max_offset = 0.0;
          }
        }
      } else {
        data->vertical = parsed;
      }
      SyncVisual(lookup);
      if (orientation_changed && lookup.ctx != nullptr) {
        wenyi::InvalidateLayout(lookup.ctx);
      }
      if (lookup.type == WY_TYPE_SCROLLBAR) {
        UpdateFeedbackVisuals(lookup);
      }
      return WY_OK;
    }
    case WY_PROP_VALUE:
    case WY_PROP_MIN:
    case WY_PROP_MAX: {
      if (lookup.type != WY_TYPE_SCROLLBAR) {
        break;
      }
      if (!NumericValue(value, &number) || !std::isfinite(number)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "scrollbar value must be finite", 11,
                    operation);
      }
      if (prop == WY_PROP_VALUE) {
        data->value = number;
      } else if (prop == WY_PROP_MIN) {
        data->min_value = number;
      } else {
        data->max_value = number;
      }
      if (data->max_value > data->min_value) {
        data->value = std::clamp(data->value, data->min_value, data->max_value);
      }
      SyncVisual(lookup);
      UpdateFeedbackVisuals(lookup);
      {
        wy_value payload = MakeF64(data->value);
        wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_VALUE_CHANGED, &payload,
                                      nullptr, nullptr, 0, 0);
        wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_SCROLLED, &payload, nullptr,
                                      nullptr, 0, 0);
      }
      return WY_OK;
    }
    default:
      break;
  }
  return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "property is not implemented for this type", 22,
              operation);
}

wy_status SetFeedbackProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                              std::string_view operation) {
  ComponentData* data = lookup.data;
  if (data == nullptr) {
    return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
  }
  switch (prop) {
    case WY_PROP_VALUE: {
      double number = 0.0;
      if (!NumericValue(value, &number) || !std::isfinite(number)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "value must be finite", 11, operation);
      }
      data->value = number;
      if (lookup.type == WY_TYPE_PROGRESS_BAR) {
        SetProgressValue(lookup, number);
      }
      return WY_OK;
    }
    case WY_PROP_PROGRESS: {
      double number = 0.0;
      if (!NumericValue(value, &number) || !std::isfinite(number)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "progress must be finite", 11, operation);
      }
      SetProgressValue(lookup, number);
      return WY_OK;
    }
    case WY_PROP_VERTICAL: {
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "vertical expects bool", 10, operation);
      }
      data->vertical = parsed;
      SyncVisual(lookup);
      UpdateFeedbackVisuals(lookup);
      return WY_OK;
    }
    case WY_PROP_INDETERMINATE: {
      if (lookup.type != WY_TYPE_PROGRESS_BAR) {
        break;
      }
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "indeterminate expects bool", 10,
                    operation);
      }
      if (data->indeterminate != parsed) {
        const bool previous = data->indeterminate;
        data->indeterminate = parsed;
        if (parsed) {
          data->tick_accum_ms = 0.0;
        }
        UpdateFeedbackVisuals(lookup);
        wy_value payload = MakeBool(parsed);
        wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_INDETERMINATE_CHANGED,
                                      &payload, nullptr, nullptr, previous ? 1 : 0, 0);
      }
      return WY_OK;
    }
    case WY_PROP_SIZE: {
      double number = 0.0;
      if (!NumericValue(value, &number) || !std::isfinite(number) || number < 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "size must be non-negative", 33,
                    operation);
      }
      data->size = number;
      SyncVisual(lookup);
      UpdateFeedbackVisuals(lookup);
      return WY_OK;
    }
    case WY_PROP_TEXT: {
      if (lookup.type != WY_TYPE_BADGE) {
        break;
      }
      std::string text;
      const wy_status status = wenyi::CopyInputString(value.str, &text, operation, lookup.ctx);
      if (status != WY_OK) {
        return status;
      }
      data->text = std::move(text);
      UpdateFeedbackVisuals(lookup);
      return WY_OK;
    }
    case WY_PROP_COUNT:
    case WY_PROP_MAX_COUNT: {
      if (lookup.type != WY_TYPE_BADGE) {
        break;
      }
      int64_t number = 0;
      if (!IntegerValue(value, &number) || number < 0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "badge count must be non-negative", 39,
                    operation);
      }
      if (prop == WY_PROP_COUNT) {
        data->count = number;
      } else {
        data->max_count = number;
      }
      UpdateFeedbackVisuals(lookup);
      {
        wy_value payload = MakeF64(static_cast<double>(data->count));
        wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_VALUE_CHANGED, &payload,
                                      nullptr, nullptr, 0, 0);
      }
      return WY_OK;
    }
    default:
      break;
  }
  return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "property is not implemented for this type", 22,
              operation);
}

wy_status SetUtilityProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                             std::string_view operation) {
  ComponentData* data = lookup.data;
  if (data == nullptr) {
    return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
  }
  switch (prop) {
    case WY_PROP_THICKNESS: {
      double number = 0.0;
      if (!NumericValue(value, &number) || !std::isfinite(number) || number <= 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "thickness must be positive", 39,
                    operation);
      }
      data->thickness = number;
      SyncVisual(lookup);
      return WY_OK;
    }
    case WY_PROP_SIZE: {
      double number = 0.0;
      if (!NumericValue(value, &number) || !std::isfinite(number) || number < 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "size must be non-negative", 33,
                    operation);
      }
      data->size = number;
      SyncVisual(lookup);
      return WY_OK;
    }
    case WY_PROP_VERTICAL: {
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "vertical expects bool", 10, operation);
      }
      data->vertical = parsed;
      SyncVisual(lookup);
      return WY_OK;
    }
    case WY_PROP_COLOR: {
      if (value.kind != WY_VALUE_COLOR) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "color expects a color", 14, operation);
      }
      data->background = value.color;
      data->background_set = true;
      SyncVisual(lookup);
      return WY_OK;
    }
    default:
      break;
  }
  return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "property is not implemented for this type", 22,
              operation);
}

wy_status SetCompositionProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                                 std::string_view operation) {
  ComponentData* data = lookup.data;
  if (data == nullptr) {
    return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
  }
  switch (prop) {
    case WY_PROP_GAP: {
      double number = 0.0;
      if (!NumericValue(value, &number) || !std::isfinite(number) || number < 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "gap must be non-negative", 33, operation);
      }
      data->gap = number;
      SyncVisual(lookup);
      wenyi::InvalidateLayout(lookup.ctx);
      return WY_OK;
    }
    case WY_PROP_PADDING:
      if (value.kind != WY_VALUE_INSETS) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "padding expects insets", 16, operation);
      }
      data->padding = value.insets;
      data->padding_set = true;
      SyncVisual(lookup);
      wenyi::InvalidateLayout(lookup.ctx);
      return WY_OK;
    case WY_PROP_MARGIN:
      if (value.kind != WY_VALUE_INSETS) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "margin expects insets", 16, operation);
      }
      data->margin = value.insets;
      data->margin_set = true;
      SyncVisual(lookup);
      wenyi::InvalidateLayout(lookup.ctx);
      return WY_OK;
    case WY_PROP_BACKGROUND:
    case WY_PROP_BORDER_COLOR:
    case WY_PROP_COLOR: {
      if (value.kind != WY_VALUE_COLOR) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "property expects a color", 14, operation);
      }
      if (prop == WY_PROP_BACKGROUND) {
        data->background = value.color;
        data->background_set = true;
      } else {
        data->border_color = value.color;
        data->border_set = true;
      }
      SyncVisual(lookup);
      return WY_OK;
    }
    case WY_PROP_BORDER_WIDTH: {
      double number = 0.0;
      if (!NumericValue(value, &number) || !std::isfinite(number) || number < 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "border_width must be non-negative", 33,
                    operation);
      }
      data->border_width = number;
      data->border_set = true;
      SyncVisual(lookup);
      return WY_OK;
    }
    case WY_PROP_BORDER_RADIUS: {
      double number = 0.0;
      if (!NumericValue(value, &number) || !std::isfinite(number) || number < 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "border_radius must be non-negative", 33,
                    operation);
      }
      data->border_radius = number;
      data->border_set = true;
      SyncVisual(lookup);
      return WY_OK;
    }
    case WY_PROP_ALIGN_ITEMS: {
      int64_t number = 0;
      if (!IntegerValue(value, &number) || number < 0 || number > 3) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "align_items is invalid", 39, operation);
      }
      data->align_items = static_cast<int32_t>(number);
      SyncVisual(lookup);
      wenyi::InvalidateLayout(lookup.ctx);
      return WY_OK;
    }
    case WY_PROP_JUSTIFY_CONTENT: {
      int64_t number = 0;
      if (!IntegerValue(value, &number) || number < 0 || number > 4) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "justify_content is invalid", 39,
                    operation);
      }
      data->justify_content = static_cast<int32_t>(number);
      SyncVisual(lookup);
      wenyi::InvalidateLayout(lookup.ctx);
      return WY_OK;
    }
    default:
      break;
  }
  return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "property is not implemented for this type", 22,
              operation);
}

namespace {

void CollectFocusableNodes(wy_context* ctx, wy_node id, std::vector<wy_component>* out) {
  const Node* node = wenyi::FindNode(ctx, id);
  if (node == nullptr || !node->visible || !node->enabled) {
    return;
  }
  if ((node->a11y_flags & WY_A11Y_FOCUSABLE) != 0) {
    out->push_back(id);
  }
  for (wy_node child : node->children) {
    CollectFocusableNodes(ctx, child, out);
  }
}

void FocusComponent(wy_context* ctx, wy_node target) {
  if (ctx == nullptr || wenyi::FindNode(ctx, target) == nullptr) {
    return;
  }
  // FocusNode -> SetFocus emits WY_EVENT_FOCUS_CHANGED for both endpoints and
  // updates state styles, so pointer, keyboard, a11y and programmatic focus
  // share one path.
  wenyi::FocusNode(ctx, target);
}

}  // namespace

std::vector<wy_component> FocusableOrder(Lookup& lookup) {
  std::vector<wy_component> result;
  if (lookup.data == nullptr) {
    return result;
  }
  if (!lookup.data->focusables.empty()) {
    for (wy_component handle : lookup.data->focusables) {
      const Node* node = wenyi::FindNode(lookup.ctx, handle);
      if (node != nullptr && node->enabled && node->visible) {
        result.push_back(handle);
      }
    }
    return result;
  }
  CollectFocusableNodes(lookup.ctx, lookup.id, &result);
  return result;
}

void FocusScopeAction(Lookup& lookup, uint32_t action) {
  if (lookup.data == nullptr) {
    return;
  }
  std::vector<wy_component> order = FocusableOrder(lookup);
  if (action == WY_ACTION_CLEAR_FOCUSABLES) {
    lookup.data->focusables.clear();
    return;
  }
  if (order.empty()) {
    return;
  }
  if (action == WY_ACTION_FOCUS_FIRST) {
    FocusComponent(lookup.ctx, order.front());
    return;
  }
  if (action == WY_ACTION_FOCUS_LAST) {
    FocusComponent(lookup.ctx, order.back());
    return;
  }
  int32_t current = -1;
  for (size_t index = 0; index < order.size(); ++index) {
    if (order[index] == lookup.ctx->focused) {
      current = static_cast<int32_t>(index);
      break;
    }
  }
  if (action == WY_ACTION_FOCUS_NEXT) {
    const size_t next = current < 0 ? 0 : (static_cast<size_t>(current) + 1) % order.size();
    FocusComponent(lookup.ctx, order[next]);
  } else if (action == WY_ACTION_FOCUS_PREV) {
    const size_t previous = current <= 0 ? order.size() - 1 : static_cast<size_t>(current) - 1;
    FocusComponent(lookup.ctx, order[previous]);
  }
}

void SetFocusScopeField(Lookup& lookup, wy_component handle, uint32_t prop) {
  if (lookup.data == nullptr) {
    return;
  }
  if (prop == WY_PROP_RETURN_FOCUS) {
    lookup.data->return_focus = handle;
  } else {
    lookup.data->focus_scope = handle;
  }
}

wy_status SetOverlayProperty(Lookup& lookup, uint32_t prop, const wy_value& value,
                             std::string_view operation) {
  ComponentData* data = lookup.data;
  if (data == nullptr) {
    return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
  }
  switch (prop) {
    case WY_PROP_TEXT: {
      if (lookup.type != WY_TYPE_TOOLTIP) {
        break;
      }
      std::string text;
      const wy_status status = wenyi::CopyInputString(value.str, &text, operation, lookup.ctx);
      if (status != WY_OK) {
        return status;
      }
      data->text = std::move(text);
      UpdateOverlayVisuals(lookup);
      return WY_OK;
    }
    case WY_PROP_TITLE:
    case WY_PROP_MESSAGE: {
      if (lookup.type != WY_TYPE_MODAL && lookup.type != WY_TYPE_NOTIFICATION) {
        break;
      }
      if (lookup.type == WY_TYPE_NOTIFICATION && prop != WY_PROP_MESSAGE) {
        break;
      }
      std::string text;
      const wy_status status = wenyi::CopyInputString(value.str, &text, operation, lookup.ctx);
      if (status != WY_OK) {
        return status;
      }
      if (prop == WY_PROP_TITLE) {
        data->title = std::move(text);
      } else {
        data->message = std::move(text);
      }
      UpdateOverlayVisuals(lookup);
      return WY_OK;
    }
    case WY_PROP_OPEN: {
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "open expects bool", 10, operation);
      }
      SetOpenState(lookup, parsed);
      return WY_OK;
    }
    case WY_PROP_TEXT_WRAP:
      return SetTextBits(lookup, prop, value, operation);
    case WY_PROP_DELAY_MS: {
      int64_t number = 0;
      if (!IntegerValue(value, &number) || number < 0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "delay_ms must be non-negative", 39,
                    operation);
      }
      data->delay_ms = number;
      return WY_OK;
    }
    case WY_PROP_DURATION_MS: {
      int64_t number = 0;
      if (!IntegerValue(value, &number) || number < 0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "duration_ms must be non-negative", 39,
                    operation);
      }
      data->duration_ms = number;
      if (data->open) {
        data->remaining_ms = number;
        if (number > 0) {
          // Re-arm the one-shot timeout latch when an open notification gets a
          // new positive timeout duration.
          data->auto_dismiss_requested = false;
        }
      }
      return WY_OK;
    }
    case WY_PROP_QUEUE_MAX: {
      int64_t number = 0;
      if (!IntegerValue(value, &number) || number < 0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "queue_max must be non-negative", 39,
                    operation);
      }
      data->queue_max = number;
      return WY_OK;
    }
    case WY_PROP_COLLISION_PADDING:
    case WY_PROP_ARROW_SIZE: {
      double number = 0.0;
      if (!NumericValue(value, &number) || !std::isfinite(number) || number < 0.0) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT,
                    prop == WY_PROP_ARROW_SIZE
                        ? "arrow_size must be non-negative and finite"
                        : "collision_padding must be non-negative and finite",
                    39, operation);
      }
      if (prop == WY_PROP_COLLISION_PADDING) {
        data->collision_padding = number;
      } else {
        data->arrow_size = number;
      }
      data->placement_cache.valid = false;
      if (lookup.type == WY_TYPE_POPUP) {
        wenyi::MarkDirty(lookup.ctx, lookup.id);
      }
      return WY_OK;
    }
    case WY_PROP_MATCH_ANCHOR_WIDTH:
    case WY_PROP_OVERLAY_RTL:
    case WY_PROP_CLOSE_ON_FOCUS_LOSS:
    case WY_PROP_SCROLL_LOCK: {
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "property expects bool", 10, operation);
      }
      if (prop == WY_PROP_MATCH_ANCHOR_WIDTH) {
        data->match_anchor_width = parsed;
        data->placement_cache.valid = false;
        data->match_width_suspended = false;
        if (!parsed && data->match_width_applied && lookup.node != nullptr) {
          const bool current_is_applied = data->match_width_applied_value.kind == WY_LENGTH_PX &&
                                          lookup.node->style.width.kind == WY_LENGTH_PX &&
                                          std::fabs(lookup.node->style.width.value -
                                                    data->match_width_applied_value.value) <= 0.01f;
          if (current_is_applied) {
            lookup.node->style.width = data->match_width_previous;
          }
          data->match_width_applied = false;
          data->match_width_applied_value = {};
          if (lookup.type == WY_TYPE_POPUP) {
            wenyi::MarkDirty(lookup.ctx, lookup.id);
          }
        } else if (lookup.type == WY_TYPE_POPUP) {
          wenyi::MarkDirty(lookup.ctx, lookup.id);
        }
      } else if (prop == WY_PROP_OVERLAY_RTL) {
        data->overlay_rtl = parsed;
        data->placement_cache.valid = false;
        if (lookup.type == WY_TYPE_POPUP) {
          wenyi::MarkDirty(lookup.ctx, lookup.id);
        }
      } else if (prop == WY_PROP_CLOSE_ON_FOCUS_LOSS) {
        data->close_on_focus_loss = parsed;
      } else {
        data->scroll_lock = parsed;
        wenyi::SyncOverlayLayerState(lookup.ctx, lookup.id);
      }
      return WY_OK;
    }
    case WY_PROP_OVERLAY_Z: {
      int64_t z = 0;
      if (!IntegerValue(value, &z) || z < -1000000 || z > 1000000) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "overlay_z must be an integer in range",
                    39, operation);
      }
      if (data->overlay_z != z) {
        data->overlay_z = z;
        wenyi::ApplyStateStyle(lookup.ctx, lookup.id, *data);
        wenyi::SyncOverlayLayerState(lookup.ctx, lookup.id);
        wenyi::MarkPaintDirty(lookup.ctx, lookup.id);
      }
      return WY_OK;
    }
    case WY_PROP_ANCHOR:
    case WY_PROP_RETURN_FOCUS:
    case WY_PROP_RETURN_FOCUS_FALLBACK:
    case WY_PROP_FOCUS_SCOPE: {
      if (value.kind != WY_VALUE_HANDLE) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "property expects a handle", 18,
                    operation);
      }
      if (value.handle != 0 && wenyi::FindNode(lookup.ctx, value.handle) == nullptr) {
        return Fail(lookup.ctx, WY_ERR_INVALID_HANDLE, "handle is invalid", 23, operation);
      }
      if (prop == WY_PROP_ANCHOR) {
        const bool changed = data->anchor != value.handle || data->overlay_point_placement;
        data->anchor = value.handle;
        data->overlay_point_placement = false;
        if (changed) {
          data->placement_cache.valid = false;
          // Anchored Tooltip/Popup placement depends on the anchor handle; mark
          // the layout stale so the next commit repositions the open overlay.
          wenyi::MarkDirty(lookup.ctx, lookup.id);
        }
      } else if (prop == WY_PROP_RETURN_FOCUS_FALLBACK) {
        data->return_focus_fallback = value.handle;
      } else {
        SetFocusScopeField(lookup, value.handle, prop);
      }
      return WY_OK;
    }
    case WY_PROP_TRIGGER: {
      if (!SupportsTriggerProperty(lookup.type)) {
        return Fail(lookup.ctx, WY_ERR_UNSUPPORTED,
                    "property is not supported on this component type", 84, operation);
      }
      if (value.kind != WY_VALUE_HANDLE) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "property expects a handle", 18,
                    operation);
      }
      const wy_status trigger_status =
          wenyi::SetOverlayTrigger(lookup.ctx, lookup.id, value.handle);
      if (trigger_status == WY_ERR_INVALID_HANDLE) {
        return Fail(lookup.ctx, trigger_status, "trigger handle is invalid", 85, operation);
      }
      if (trigger_status == WY_ERR_INVALID_ARGUMENT) {
        return Fail(lookup.ctx, trigger_status, "trigger cannot be the overlay or its descendant",
                    86, operation);
      }
      return trigger_status;
    }
    case WY_PROP_PLACEMENT: {
      int64_t placement = 0;
      if (!IntegerValue(value, &placement) || placement < WY_POPUP_PLACEMENT_BOTTOM_START ||
          placement > WY_POPUP_PLACEMENT_CENTER) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "placement is out of range", 39,
                    operation);
      }
      if (data->placement != placement) {
        data->placement = static_cast<int32_t>(placement);
        data->placement_cache.valid = false;
        wenyi::MarkDirty(lookup.ctx, lookup.id);
      }
      return WY_OK;
    }
    case WY_PROP_OFFSET_X:
    case WY_PROP_OFFSET_Y: {
      double number = 0.0;
      if (!NumericValue(value, &number) || !std::isfinite(number)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "offset must be finite", 39, operation);
      }
      if (prop == WY_PROP_OFFSET_X) {
        data->offset_x = number;
      } else {
        data->offset_y = number;
      }
      data->placement_cache.valid = false;
      if (lookup.type == WY_TYPE_POPUP) {
        wenyi::MarkDirty(lookup.ctx, lookup.id);
      }
      return WY_OK;
    }
    case WY_PROP_MODAL:
    case WY_PROP_CLOSE_ON_ESCAPE:
    case WY_PROP_CLOSE_ON_BACKDROP:
    case WY_PROP_ACTIVE:
    case WY_PROP_FOCUS_TRAP: {
      bool parsed = false;
      if (!ValidBoolValue(value, &parsed)) {
        return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "property expects bool", 10, operation);
      }
      const bool was_trapping = wenyi::OverlayLayerIsTrapping(lookup.ctx, lookup.id);
      if (prop == WY_PROP_MODAL) {
        data->modal = parsed;
        wenyi::SyncOverlayModalA11y(lookup.ctx, lookup.id, *data);
      } else if (prop == WY_PROP_CLOSE_ON_ESCAPE) {
        data->close_on_escape = parsed;
      } else if (prop == WY_PROP_CLOSE_ON_BACKDROP) {
        data->close_on_backdrop = parsed;
      } else if (prop == WY_PROP_ACTIVE) {
        data->active = parsed;
        if (!parsed) {
          data->focus_trap = false;
          if (data->return_focus != 0 &&
              wenyi::FindNode(lookup.ctx, data->return_focus) != nullptr) {
            FocusComponent(lookup.ctx, data->return_focus);
          }
        }
        wenyi::A11yNotifyStructure(lookup.ctx, lookup.id);
      } else {
        data->focus_trap = parsed;
        if (parsed) {
          data->active = true;
        }
      }
      wenyi::ApplyStateStyle(lookup.ctx, lookup.id, *data);
      wenyi::SyncOverlayLayerState(lookup.ctx, lookup.id);
      if (!was_trapping && data->open && wenyi::OverlayLayerIsTrapping(lookup.ctx, lookup.id)) {
        wenyi::OverlayEnsureTrapFocus(lookup.ctx, lookup.id);
      }
      return WY_OK;
    }
    case WY_PROP_CONFIRM_LABEL:
    case WY_PROP_CANCEL_LABEL: {
      std::string text;
      const wy_status status = wenyi::CopyInputString(value.str, &text, operation, lookup.ctx);
      if (status != WY_OK) {
        return status;
      }
      if (prop == WY_PROP_CONFIRM_LABEL) {
        data->confirm_label = std::move(text);
      } else {
        data->cancel_label = std::move(text);
      }
      return WY_OK;
    }
    default:
      break;
  }
  return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "property is not implemented for this type", 22,
              operation);
}

namespace {

void PushEditSnapshot(Lookup& lookup) {
  if (lookup.data == nullptr) {
    return;
  }
  try {
    wenyi::TextEditSnapshot snapshot;
    snapshot.text = lookup.data->text;
    snapshot.caret = lookup.data->caret;
    snapshot.selection_start = lookup.data->selection_start;
    snapshot.selection_end = lookup.data->selection_end;
    lookup.data->undo_stack.push_back(std::move(snapshot));
    if (lookup.data->undo_stack.size() > 128) {
      lookup.data->undo_stack.erase(lookup.data->undo_stack.begin());
    }
    lookup.data->redo_stack.clear();
    lookup.data->can_undo = true;
    lookup.data->can_redo = false;
  } catch (...) {
  }
}

void RestoreEditSnapshot(Lookup& lookup, bool undo) {
  if (lookup.data == nullptr) {
    return;
  }
  auto& source = undo ? lookup.data->undo_stack : lookup.data->redo_stack;
  auto& destination = undo ? lookup.data->redo_stack : lookup.data->undo_stack;
  if (source.empty()) {
    return;
  }
  try {
    wenyi::TextEditSnapshot current;
    current.text = lookup.data->text;
    current.caret = lookup.data->caret;
    current.selection_start = lookup.data->selection_start;
    current.selection_end = lookup.data->selection_end;
    destination.push_back(std::move(current));
    wenyi::TextEditSnapshot snapshot = std::move(source.back());
    source.pop_back();
    lookup.data->text = std::move(snapshot.text);
    lookup.data->caret = snapshot.caret;
    lookup.data->selection_start = snapshot.selection_start;
    lookup.data->selection_end = snapshot.selection_end;
    ClampInputOffsets(lookup);
    UpdateDisplay(lookup);
    lookup.data->text_reveal_caret = true;
    RefreshInputMetrics(lookup);
    wenyi::MarkPaintDirty(lookup.ctx, lookup.id);
    lookup.data->can_undo = !lookup.data->undo_stack.empty();
    lookup.data->can_redo = !lookup.data->redo_stack.empty();
    wenyi::A11yNotifyStructure(lookup.ctx, lookup.id);
  } catch (...) {
  }
}

wy_status CopySelection(Lookup& lookup, bool cut) {
  if (lookup.data == nullptr) {
    return WY_ERR_INVALID_STATE;
  }
  if (lookup.data->secure) {
    return Fail(lookup.ctx, WY_ERR_SECURE, "secure text cannot be copied", 64, "component.invoke");
  }
  const size_t start = static_cast<size_t>(lookup.data->selection_start);
  const size_t end = static_cast<size_t>(lookup.data->selection_end);
  if (start >= end) {
    return WY_OK;
  }
  std::string selected;
  try {
    selected = lookup.data->text.substr(start, end - start);
  } catch (...) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  const wy_status written = wy_context_clipboard_write_text(lookup.ctx, selected.data(),
                                                            static_cast<uint32_t>(selected.size()));
  if (written != WY_OK) {
    return written;
  }
  if (cut) {
    PushEditSnapshot(lookup);
    try {
      lookup.data->text.erase(start, end - start);
    } catch (...) {
      return WY_ERR_OUT_OF_MEMORY;
    }
    lookup.data->caret = static_cast<int32_t>(std::min(start, lookup.data->text.size()));
    lookup.data->selection_start = lookup.data->caret;
    lookup.data->selection_end = lookup.data->caret;
    lookup.data->composition_start = lookup.data->caret;
    lookup.data->composition_end = lookup.data->caret;
    ClampInputOffsets(lookup);
    UpdateDisplay(lookup);
    lookup.data->text_reveal_caret = true;
    RefreshInputMetrics(lookup);
    wenyi::MarkPaintDirty(lookup.ctx, lookup.id);
    wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_EVENT_VALUE_CHANGED, nullptr, nullptr,
                                  nullptr, 0, 0);
  }
  return WY_OK;
}

wy_status PasteClipboard(Lookup& lookup) {
  if (lookup.data == nullptr) {
    return WY_ERR_INVALID_STATE;
  }
  if (lookup.data->read_only) {
    return Fail(lookup.ctx, WY_ERR_READ_ONLY, "input is read-only", 64, "component.invoke");
  }
  wy_buffer* buffer = nullptr;
  const wy_status read = wy_context_clipboard_read_text(lookup.ctx, &buffer);
  if (read != WY_OK || buffer == nullptr) {
    return read;
  }
  uint32_t size = 0;
  const char* data = wy_buffer_data(buffer, &size);
  std::string pasted;
  if (data != nullptr && size != 0) {
    try {
      pasted = NormalizeCommittedEditorText(lookup.type, lookup.data->multiline,
                                            std::string_view(data, size));
    } catch (...) {
      wy_buffer_release(buffer);
      return WY_ERR_OUT_OF_MEMORY;
    }
  }
  wy_buffer_release(buffer);
  if (pasted.empty()) {
    return WY_OK;
  }
  const size_t start = static_cast<size_t>(lookup.data->selection_start);
  const size_t end = static_cast<size_t>(lookup.data->selection_end);
  if (lookup.data->max_length > 0) {
    const size_t limit = static_cast<size_t>(lookup.data->max_length);
    const size_t remaining = lookup.data->text.size() - (end - start);
    const size_t available = remaining >= limit ? 0 : limit - remaining;
    if (available == 0) {
      return WY_OK;
    }
    if (pasted.size() > available) {
      pasted.resize(available);
      while (!pasted.empty() && (static_cast<unsigned char>(pasted.back()) & 0xC0u) == 0x80u) {
        pasted.pop_back();
      }
      if (pasted.empty()) {
        return WY_OK;
      }
    }
  }
  PushEditSnapshot(lookup);
  try {
    lookup.data->text.replace(start, end - start, pasted);
    lookup.data->caret = static_cast<int32_t>(start + pasted.size());
    lookup.data->selection_start = lookup.data->caret;
    lookup.data->selection_end = lookup.data->caret;
  } catch (...) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  lookup.data->text_reveal_caret = true;
  ClampInputOffsets(lookup);
  UpdateDisplay(lookup);
  RefreshInputMetrics(lookup);
  wenyi::MarkPaintDirty(lookup.ctx, lookup.id);
  wenyi::DispatchComponentEvent(lookup.ctx, lookup.id, WY_COMPONENT_EVENT_TEXT_INPUT, nullptr,
                                &pasted, nullptr, 0, 0);
  return WY_OK;
}

}  // namespace

wy_status GetProperty(Lookup& lookup, uint32_t prop, wy_value* out, std::string_view operation) {
  if (prop == WY_PROP_TRIGGER && !SupportsTriggerProperty(lookup.type)) {
    return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "property is not supported on this component type",
                84, operation);
  }
  if (IsCompositeScopeProperty(prop) && lookup.type != WY_TYPE_FOCUS_SCOPE) {
    return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "property is not supported on this component type",
                84, operation);
  }
  if (prop >= WY_PROP_PRESENCE_PHASE && prop <= WY_PROP_PRESENCE_HIDE_ON_EXIT && lookup.type == 0) {
    return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "presence is supported on components only", 84,
                operation);
  }
  const auto* def = wenyi::FindTypeProperty(ContractOwner(lookup.type), prop, nullptr);
  if (def == nullptr) {
    return Fail(lookup.ctx, WY_ERR_NOT_FOUND, "property is not in this type contract", 6,
                operation);
  }
  if (prop == WY_PROP_STYLE || prop == WY_PROP_TEXT_STYLE) {
    return Fail(lookup.ctx, WY_ERR_READ_ONLY, "property has a dedicated getter", 21, operation);
  }
  Node* node = lookup.node;
  ComponentData* data = lookup.data;
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  if (data != nullptr && data->extension_ops != nullptr &&
      data->extension_ops->get_property != nullptr) {
    wy_value extension_value = {};
    extension_value.struct_size = WY_VALUE_MIN_SIZE;
    wy_status extension_status = WY_OK;
    if (data->extension_ops->get_property(lookup.ctx, lookup.id, *data, prop, &extension_value,
                                          operation, &extension_status)) {
      if (extension_status != WY_OK) {
        return extension_status;
      }
      return WriteValueOut(lookup.ctx, out, extension_value, operation);
    }
  }
  switch (prop) {
    case WY_PROP_VISIBLE:
      result = MakeBool(node->visible);
      break;
    case WY_PROP_PRESENCE_PHASE:
      result = MakeI64(static_cast<int64_t>(wenyi::PresencePhaseFor(lookup.ctx, lookup.id, data)),
                       WY_VALUE_FLAG_READ_ONLY);
      break;
    case WY_PROP_PRESENCE_ENTER_MS:
      result = MakeI64(data == nullptr ? 0 : static_cast<int64_t>(data->presence_enter_ms));
      break;
    case WY_PROP_PRESENCE_EXIT_MS:
      result = MakeI64(data == nullptr ? 0 : static_cast<int64_t>(data->presence_exit_ms));
      break;
    case WY_PROP_PRESENCE_HIDE_ON_EXIT:
      result = MakeBool(data == nullptr || data->presence_hide_on_exit);
      break;
    case WY_PROP_ENABLED:
      result = MakeBool(node->enabled);
      break;
    case WY_PROP_FOCUSABLE:
      result = MakeBool((node->a11y_flags & WY_A11Y_FOCUSABLE) != 0);
      break;
    case WY_PROP_FOCUSED:
      result = MakeBool(node->focused);
      break;
    case WY_PROP_DEBUG_NAME:
      result = MakeString(lookup.ctx, node->DebugName());
      break;
    case WY_PROP_STYLE_SCOPE:
      result = MakeHandle(data == nullptr ? 0 : data->style_scope);
      break;
    case WY_PROP_PARENT:
      result = MakeHandle(node->parent);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_CHILD_COUNT:
      result = MakeI64(static_cast<int64_t>(node->children.size()));
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_TYPE_ID:
      result = MakeI64(lookup.type);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_STABLE_ID:
      result = MakeU64(data == nullptr ? 0 : data->stable_id);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_TOOLTIP:
      result = MakeBorrowedString(lookup, data == nullptr ? std::string() : data->tooltip);
      break;
    case WY_PROP_CURSOR:
      result = MakeI64(data == nullptr ? node->style.cursor : data->cursor);
      break;
    case WY_PROP_OPACITY:
      result = MakeF64(data == nullptr ? static_cast<double>(node->style.opacity) : data->opacity);
      break;
    case WY_PROP_LAYOUT_RECT:
    case WY_PROP_BOUNDS:
      result = MakeRect(node->layout, WY_VALUE_FLAG_READ_ONLY);
      break;
    case WY_PROP_LIFECYCLE_STATE:
      result = MakeI64(0, WY_VALUE_FLAG_READ_ONLY);
      break;
    case WY_PROP_A11Y_ROLE:
      result = MakeI64(static_cast<int64_t>(node->a11y_role));
      break;
    case WY_PROP_A11Y_NAME:
      result = MakeString(lookup.ctx, node->A11yName());
      break;
    case WY_PROP_A11Y_DESCRIPTION:
      result = MakeString(lookup.ctx, node->A11yDescription());
      break;
    case WY_PROP_A11Y_FLAGS:
      result = MakeU64(node->a11y_flags);
      break;
    case WY_PROP_A11Y_VALUE_NOW:
      result = MakeF64(node->a11y_value_now);
      break;
    case WY_PROP_A11Y_LABELLED_BY:
      result = MakeHandle(node->A11yRelations().labelled_by);
      break;
    case WY_PROP_A11Y_DESCRIBED_BY:
      result = MakeHandle(node->A11yRelations().described_by);
      break;
    case WY_PROP_A11Y_CONTROLS:
      result = MakeHandle(node->A11yRelations().controls);
      break;
    case WY_PROP_A11Y_OWNS:
      result = MakeHandle(node->A11yRelations().owns);
      break;
    case WY_PROP_A11Y_ACTIVE_DESCENDANT:
      result = MakeHandle(node->A11yRelations().active_descendant);
      break;
    case WY_PROP_INVALID:
      result = MakeBool(data != nullptr && data->invalid);
      break;
    case WY_PROP_REQUIRED:
      result = MakeBool(data != nullptr && data->required);
      break;
    case WY_PROP_TEXT:
    case WY_PROP_LABEL:
      if (lookup.type == WY_TYPE_TEXT) {
        result = MakeString(lookup.ctx, node->text);
      } else {
        result = MakeBorrowedString(lookup, data == nullptr ? std::string() : data->text);
      }
      break;
    case WY_PROP_PLACEHOLDER:
      result = MakeBorrowedString(lookup, data == nullptr ? std::string() : data->placeholder);
      break;
    case WY_PROP_TEXT_ALIGN:
      result = MakeI64(node->text_style.align);
      break;
    case WY_PROP_TEXT_WRAP:
      result = MakeI64(node->text_style.wrap);
      break;
    case WY_PROP_TEXT_COLOR:
      result.kind = WY_VALUE_COLOR;
      result.color = node->text_style.color;
      break;
    case WY_PROP_TEXT_SIZE:
      result = MakeF64(node->text_style.size);
      break;
    case WY_PROP_FONT:
      result = MakeHandle(node->text_style.font);
      break;
    case WY_PROP_MAX_LENGTH:
      result = MakeI64(data == nullptr ? 0 : data->max_length);
      break;
    case WY_PROP_READ_ONLY:
      result = MakeBool(data != nullptr && data->read_only);
      break;
    case WY_PROP_SECURE:
      result = MakeBool(data != nullptr && data->secure);
      break;
    case WY_PROP_INPUT_SCOPE:
      result = MakeI64(node->a11y_input_scope);
      break;
    case WY_PROP_CARET:
      result = MakeI64(data == nullptr ? 0 : data->caret);
      break;
    case WY_PROP_SELECTION_START:
      result = MakeI64(data == nullptr ? 0 : data->selection_start);
      break;
    case WY_PROP_SELECTION_END:
      result = MakeI64(data == nullptr ? 0 : data->selection_end);
      break;
    case WY_PROP_COMPOSITION_START:
      result = MakeI64(data == nullptr ? 0 : data->composition_start);
      break;
    case WY_PROP_COMPOSITION_END:
      result = MakeI64(data == nullptr ? 0 : data->composition_end);
      break;
    case WY_PROP_MULTILINE:
      result = MakeBool(data != nullptr && data->multiline);
      break;
    case WY_PROP_ACCEPT_TAB:
      result = MakeBool(data != nullptr && data->accept_tab);
      break;
    case WY_PROP_SELECTABLE:
      result = MakeBool(data != nullptr && data->selectable);
      break;
    case WY_PROP_PRESSED:
      result = MakeBool(data != nullptr && data->pressed);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_HOVERED:
      result = MakeBool(data != nullptr && data->hovered);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_CARET_RECT:
      result = MakeRect(data == nullptr ? wy_rect{} : data->caret_rect, WY_VALUE_FLAG_READ_ONLY);
      break;
    case WY_PROP_IME_AREA:
      result = MakeRect(data == nullptr ? wy_rect{} : data->ime_area, WY_VALUE_FLAG_READ_ONLY);
      break;
    case WY_PROP_COMPOSITION_TEXT:
      result = MakeBorrowedString(lookup, data == nullptr ? std::string() : data->composition_text);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_CANDIDATE_COUNT:
      result = MakeI64(data == nullptr ? 0 : static_cast<int64_t>(data->candidates.size()));
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_IME_ACTIVE:
      result = MakeBool(data != nullptr && data->ime_active);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_CAN_UNDO:
      result = MakeBool(data != nullptr && data->can_undo);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_CAN_REDO:
      result = MakeBool(data != nullptr && data->can_redo);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_TITLE:
      result = MakeBorrowedString(lookup, data == nullptr ? std::string() : data->title);
      break;
    case WY_PROP_MESSAGE:
      result = MakeBorrowedString(lookup, data == nullptr ? std::string() : data->message);
      break;
    case WY_PROP_DESCRIPTION:
      result = MakeBorrowedString(lookup, data == nullptr ? std::string() : data->description);
      break;
    case WY_PROP_CONFIRM_LABEL:
      result = MakeBorrowedString(lookup, data == nullptr ? std::string() : data->confirm_label);
      break;
    case WY_PROP_CANCEL_LABEL:
      result = MakeBorrowedString(lookup, data == nullptr ? std::string() : data->cancel_label);
      break;
    case WY_PROP_ICON:
      result = MakeHandle(data == nullptr ? 0 : data->icon_handle);
      break;
    case WY_PROP_VALUE:
      result = MakeF64(data == nullptr ? 0.0 : data->value);
      break;
    case WY_PROP_MIN:
      result = MakeF64(data == nullptr ? 0.0 : data->min_value);
      break;
    case WY_PROP_MAX:
      result = MakeF64(data == nullptr ? 0.0 : data->max_value);
      break;
    case WY_PROP_STEP:
      result = MakeF64(data == nullptr ? 0.0 : data->step);
      break;
    case WY_PROP_PROGRESS:
      result = MakeF64(data == nullptr ? 0.0 : data->progress);
      break;
    case WY_PROP_COUNT:
      result = MakeI64(data == nullptr ? 0 : data->count);
      break;
    case WY_PROP_MAX_COUNT:
      result = MakeI64(data == nullptr ? 0 : data->max_count);
      break;
    case WY_PROP_DURATION_MS:
      result = MakeI64(data == nullptr ? 0 : data->duration_ms);
      break;
    case WY_PROP_DELAY_MS:
      result = MakeI64(data == nullptr ? 0 : data->delay_ms);
      break;
    case WY_PROP_SIZE:
      result = MakeF64(data == nullptr ? 0.0 : data->size);
      break;
    case WY_PROP_THICKNESS:
      result = MakeF64(data == nullptr ? 1.0 : data->thickness);
      break;
    case WY_PROP_VERTICAL:
      result = MakeBool(data != nullptr && data->vertical);
      break;
    case WY_PROP_COLOR:
      result = MakeColor(data == nullptr ? wy_color{} : data->background);
      break;
    case WY_PROP_OFFSET:
      result = MakeF64(data == nullptr ? 0.0 : data->offset);
      break;
    case WY_PROP_MAX_OFFSET:
      result = MakeF64(data == nullptr ? 0.0 : data->max_offset);
      break;
    case WY_PROP_VIEWPORT_EXTENT: {
      const bool horizontal =
          data != nullptr && data->type_id == WY_TYPE_SCROLL_AREA && !data->vertical;
      const float layout_extent = horizontal ? node->layout.w : node->layout.h;
      result = MakeF64(data == nullptr
                           ? 0.0
                           : (data->viewport_extent > 0.0 ? data->viewport_extent : layout_extent));
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    }
    case WY_PROP_CONTENT_EXTENT:
      result = MakeF64(data == nullptr ? 0.0 : data->content_extent);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_ITEM_HEIGHT:
      result = MakeF64(data == nullptr ? 0.0 : data->item_height);
      break;
    case WY_PROP_SELECTED_INDEX:
      result = MakeI64(data == nullptr ? -1 : data->selected_index);
      break;
    case WY_PROP_ITEM_COUNT:
      result = MakeI64(data == nullptr ? 0 : data->item_count);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_MATERIALIZED_COUNT:
      result = MakeI64(data == nullptr ? 0 : static_cast<int64_t>(data->item_nodes.size()));
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_FIRST_MATERIALIZED:
      result = MakeI64(data == nullptr ? -1 : data->first_materialized);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_LAST_MATERIALIZED:
      result = MakeI64(data == nullptr ? -1 : data->last_materialized);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_ORIENTATION:
      result = MakeI64(data == nullptr ? 0 : data->orientation);
      break;
    case WY_PROP_REMAINING_MS:
      result = MakeI64(data == nullptr ? 0 : data->remaining_ms);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_QUEUE_COUNT:
      result = MakeI64(data == nullptr ? 0 : data->queue_count);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_SCROLLBAR_TRACK_COLOR:
      result = MakeColor(data == nullptr ? wy_color{} : data->scrollbar_track_color);
      break;
    case WY_PROP_SCROLLBAR_THUMB_COLOR:
      result = MakeColor(data == nullptr ? wy_color{0x9E, 0x9E, 0x9E, 0xFF}
                                         : data->scrollbar_thumb_color);
      break;
    case WY_PROP_SCROLLBAR_THUMB_HOVER_COLOR:
      result = MakeColor(data == nullptr ? wy_color{0x9E, 0x9E, 0x9E, 0xFF}
                                         : data->scrollbar_thumb_hover_color);
      break;
    case WY_PROP_SCROLLBAR_THUMB_PRESSED_COLOR:
      result = MakeColor(data == nullptr ? wy_color{0x9E, 0x9E, 0x9E, 0xFF}
                                         : data->scrollbar_thumb_pressed_color);
      break;
    case WY_PROP_SCROLLBAR_RADIUS:
      result = MakeF64(data == nullptr ? -1.0 : data->scrollbar_radius);
      break;
    case WY_PROP_CONTROL_SIZE:
      result = MakeI64(data == nullptr ? 0 : data->control_size);
      break;
    case WY_PROP_INDICATOR_SIZE:
      result = MakeF64(data == nullptr ? 0.0 : data->indicator_size);
      break;
    case WY_PROP_TRACK_SIZE:
      result = MakeF64(data == nullptr ? 0.0 : data->track_size);
      break;
    case WY_PROP_THUMB_SIZE:
      result = MakeF64(data == nullptr ? 0.0 : data->thumb_size);
      break;
    case WY_PROP_INDICATOR_COLOR:
      result = MakeColor(data == nullptr ? wy_color{} : data->indicator_color);
      break;
    case WY_PROP_INDICATOR_BORDER_COLOR:
      result = MakeColor(data == nullptr ? wy_color{} : data->indicator_border_color);
      break;
    case WY_PROP_INDICATOR_BACKGROUND_COLOR:
      result = MakeColor(data == nullptr ? wy_color{} : data->indicator_background_color);
      break;
    case WY_PROP_MARK_COLOR:
      result = MakeColor(data == nullptr ? wy_color{} : data->mark_color);
      break;
    case WY_PROP_TRACK_COLOR:
      result = MakeColor(data == nullptr ? wy_color{} : data->track_color);
      break;
    case WY_PROP_TRACK_ACTIVE_COLOR:
      result = MakeColor(data == nullptr ? wy_color{} : data->track_active_color);
      break;
    case WY_PROP_THUMB_COLOR:
      result = MakeColor(data == nullptr ? wy_color{} : data->thumb_color);
      break;
    case WY_PROP_CHECKED:
      result = MakeBool(data != nullptr && data->checked);
      break;
    case WY_PROP_SELECTED:
      result = MakeBool(data != nullptr && data->selected);
      break;
    case WY_PROP_OPEN:
      result = MakeBool(data != nullptr && data->open);
      break;
    case WY_PROP_EXPANDED:
      result = MakeBool(data != nullptr && data->expanded);
      break;
    case WY_PROP_INDETERMINATE:
      result = MakeBool(data != nullptr && data->indeterminate);
      break;
    case WY_PROP_GROUP_ID:
      result = MakeI64(data == nullptr ? 0 : data->group_id);
      break;
    case WY_PROP_RADIO_GROUP:
      result = MakeI64(data == nullptr ? 0 : data->radio_group);
      break;
    case WY_PROP_LAST_ACCEPTED:
      result = MakeBool(data != nullptr && data->last_accepted);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_ACTIVE:
      result = MakeBool(data != nullptr && data->active);
      break;
    case WY_PROP_FOCUS_TRAP:
      result = MakeBool(data != nullptr && data->focus_trap);
      break;
    case WY_PROP_RETURN_FOCUS: {
      const wy_component effective_return_focus =
          data == nullptr
              ? 0
              : (data->return_focus != 0 ? data->return_focus : data->captured_return_focus);
      result = MakeHandle(effective_return_focus);
      break;
    }
    case WY_PROP_DRAGGING:
      result = MakeBool(data != nullptr && data->dragging);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_EDITABLE:
      result = MakeBool(data != nullptr && data->editable);
      break;
    case WY_PROP_CONTEXT_MENU:
      result = MakeHandle(data == nullptr ? 0 : data->context_menu);
      break;
    case WY_PROP_GAP:
      result = MakeF64(data == nullptr ? 0.0 : data->gap);
      break;
    case WY_PROP_PADDING:
      result = MakeInsets(data == nullptr ? wy_insets{} : data->padding);
      break;
    case WY_PROP_MARGIN:
      result = MakeInsets(data == nullptr ? wy_insets{} : data->margin);
      break;
    case WY_PROP_BACKGROUND:
      result = MakeColor(data == nullptr ? wy_color{} : data->background);
      break;
    case WY_PROP_BORDER_COLOR:
      result = MakeColor(data == nullptr ? wy_color{} : data->border_color);
      break;
    case WY_PROP_BORDER_WIDTH:
      result = MakeF64(data == nullptr ? 0.0 : data->border_width);
      break;
    case WY_PROP_BORDER_RADIUS:
      result = MakeF64(data == nullptr ? 0.0 : data->border_radius);
      break;
    case WY_PROP_ALIGN_ITEMS:
      result = MakeI64(data == nullptr ? 0 : data->align_items);
      break;
    case WY_PROP_JUSTIFY_CONTENT:
      result = MakeI64(data == nullptr ? 0 : data->justify_content);
      break;
    case WY_PROP_DATA_PROVIDER:
      result = MakeHandle(0);
      result.kind = WY_VALUE_POINTER;
      result.ptr = data == nullptr || !data->has_provider ? nullptr : &data->provider;
      result.flags |= WY_VALUE_FLAG_READ_ONLY | WY_VALUE_FLAG_BORROWED;
      break;
    case WY_PROP_OVERSCAN:
      result = MakeI64(data == nullptr ? 0 : data->overscan);
      break;
    case WY_PROP_RECYCLE:
      result = MakeBool(data != nullptr && data->recycle);
      break;
    case WY_PROP_VARIABLE_HEIGHT:
      result = MakeBool(data != nullptr && data->variable_height);
      break;
    case WY_PROP_ROW_STATE_STYLES:
      result = MakeBool(data != nullptr && data->row_state_styles);
      break;
    case WY_PROP_ANCHOR:
      result = MakeHandle(data == nullptr ? 0 : data->anchor);
      break;
    case WY_PROP_TRIGGER:
      result = MakeHandle(data == nullptr ? 0 : data->trigger);
      break;
    case WY_PROP_PLACEMENT:
      result = MakeI64(data == nullptr ? 0 : data->placement);
      break;
    case WY_PROP_OFFSET_X:
      result = MakeF64(data == nullptr ? 0.0 : data->offset_x);
      break;
    case WY_PROP_OFFSET_Y:
      result = MakeF64(data == nullptr ? 0.0 : data->offset_y);
      break;
    case WY_PROP_MODAL:
      result = MakeBool(data != nullptr && data->modal);
      break;
    case WY_PROP_CLOSE_ON_ESCAPE:
      result = MakeBool(data != nullptr && data->close_on_escape);
      break;
    case WY_PROP_CLOSE_ON_BACKDROP:
      result = MakeBool(data != nullptr && data->close_on_backdrop);
      break;
    case WY_PROP_QUEUE_MAX:
      result = MakeI64(data == nullptr ? 0 : data->queue_max);
      break;
    case WY_PROP_COLLISION_PADDING:
      result = MakeF64(data == nullptr ? 0.0 : data->collision_padding);
      break;
    case WY_PROP_ARROW_SIZE:
      result = MakeF64(data == nullptr ? 0.0 : data->arrow_size);
      break;
    case WY_PROP_MATCH_ANCHOR_WIDTH:
      result = MakeBool(data != nullptr && data->match_anchor_width);
      break;
    case WY_PROP_OVERLAY_RTL:
      result = MakeBool(data != nullptr && data->overlay_rtl);
      break;
    case WY_PROP_OVERLAY_Z:
      result = MakeI64(data == nullptr ? 0 : data->overlay_z);
      break;
    case WY_PROP_CLOSE_ON_FOCUS_LOSS:
      result = MakeBool(data != nullptr && data->close_on_focus_loss);
      break;
    case WY_PROP_SCROLL_LOCK:
      result = MakeBool(data != nullptr && data->scroll_lock);
      break;
    case WY_PROP_RETURN_FOCUS_FALLBACK:
      result = MakeHandle(data == nullptr ? 0 : data->return_focus_fallback);
      break;
    case WY_PROP_LAST_DISMISS_REASON:
      result = MakeI64(data == nullptr ? 0 : data->last_dismiss_reason);
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_OVERLAY_INERT:
      result = MakeBool(data != nullptr && wenyi::OverlayComponentIsInert(lookup.ctx, lookup.id));
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    case WY_PROP_FOCUS_SCOPE:
      result = MakeHandle(data == nullptr ? 0 : data->focus_scope);
      break;
    case WY_PROP_FOCUSABLE_COUNT: {
      Lookup mutable_lookup = lookup;
      result = MakeI64(static_cast<int64_t>(FocusableOrder(mutable_lookup).size()));
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    }
    case WY_PROP_FOCUS_INDEX: {
      if (lookup.type == WY_TYPE_FOCUS_SCOPE) {
        int64_t index = -1;
        const wy_status focus_status =
            wenyi::CompositeFocusIndexChecked(lookup.ctx, lookup.id, &index);
        if (focus_status != WY_OK) {
          return focus_status;
        }
        result = MakeI64(index);
      } else {
        Lookup mutable_lookup = lookup;
        const std::vector<wy_component> order = FocusableOrder(mutable_lookup);
        int64_t index = -1;
        for (size_t position = 0; position < order.size(); ++position) {
          if (order[position] == lookup.ctx->focused) {
            index = static_cast<int64_t>(position);
            break;
          }
        }
        result = MakeI64(index);
      }
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    }
    case WY_PROP_COMPOSITE_ORIENTATION:
      result =
          MakeI64(data == nullptr ? WY_COMPOSITE_ORIENTATION_BOTH : data->composite_orientation);
      break;
    case WY_PROP_COMPOSITE_LOOP:
      result = MakeBool(data == nullptr || data->composite_loop);
      break;
    case WY_PROP_COMPOSITE_SELECTION_MODE:
      result =
          MakeI64(data == nullptr ? WY_COMPOSITE_SELECTION_NONE : data->composite_selection_mode);
      break;
    case WY_PROP_COMPOSITE_FOLLOW_FOCUS:
      result = MakeBool(data != nullptr && data->composite_follow_focus);
      break;
    case WY_PROP_COMPOSITE_FOLLOW_SELECTION:
      result = MakeBool(data != nullptr && data->composite_follow_selection);
      break;
    case WY_PROP_COMPOSITE_RTL:
      result = MakeBool(data != nullptr && data->composite_rtl);
      break;
    case WY_PROP_COMPOSITE_TYPEAHEAD:
      result = MakeBool(data == nullptr || data->composite_typeahead);
      break;
    case WY_PROP_COMPOSITE_PAGE_STRIDE:
      result = MakeI64(data == nullptr ? 1 : data->composite_page_stride);
      break;
    case WY_PROP_COMPOSITE_ACTIVE_INDEX: {
      int64_t active_index = -1;
      const wy_status active_status =
          wenyi::CompositeActiveIndexChecked(lookup.ctx, lookup.id, &active_index);
      if (active_status != WY_OK) {
        return active_status;
      }
      result = MakeI64(active_index);
      break;
    }
    case WY_PROP_COMPOSITE_ITEM_KEY:
      result = MakeU64(data == nullptr ? 0 : data->composite_item_key);
      break;
    case WY_PROP_LINE_HEIGHT:
      result = MakeF64(node->text_style.line_height);
      break;
    case WY_PROP_LETTER_SPACING:
      result = MakeF64(node->text_style.letter_spacing);
      break;
    case WY_PROP_VALUE_TEXT:
    case WY_PROP_DISPLAY_TEXT: {
      if (lookup.type == WY_TYPE_BADGE && data != nullptr) {
        result = MakeBorrowedString(lookup, BadgeShownText(*data));
      } else if (lookup.type == WY_TYPE_RANGE && data != nullptr) {
        result = MakeBorrowedString(lookup, std::to_string(data->value));
      } else {
        result = MakeString(lookup.ctx, EmptyBorrowedString());
      }
      result.flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    }
    default:
      return Fail(lookup.ctx, WY_ERR_UNSUPPORTED, "property getter is not implemented", 22,
                  operation);
  }
  return WriteValueOut(lookup.ctx, out, result, operation);
}

wy_status ResetProperty(Lookup& lookup, uint32_t prop, std::string_view operation) {
  uint32_t flags = 0;
  const auto* def = wenyi::FindTypeProperty(ContractOwner(lookup.type), prop, &flags);
  if (def == nullptr) {
    return Fail(lookup.ctx, WY_ERR_NOT_FOUND, "property is not in this type contract", 6,
                operation);
  }
  if ((flags & WY_META_FLAG_READ_ONLY) != 0 || def->transport != 0) {
    return Fail(lookup.ctx, WY_ERR_READ_ONLY, "property is read-only or dedicated", 7, operation);
  }
  if (lookup.data != nullptr && lookup.data->extension_ops != nullptr &&
      lookup.data->extension_ops->reset_property != nullptr) {
    wy_status extension_status = WY_OK;
    if (lookup.data->extension_ops->reset_property(lookup.ctx, lookup.id, *lookup.data, prop,
                                                   operation, &extension_status)) {
      return extension_status;
    }
  }
  if (prop == WY_PROP_SCROLLBAR_TRACK_COLOR) {
    if (lookup.data == nullptr) {
      return Fail(lookup.ctx, WY_ERR_INVALID_STATE, "component has no state", 24, operation);
    }
    lookup.data->scrollbar_track_color = wy_color{};
    lookup.data->scrollbar_track_color_set = false;
    if (lookup.type == WY_TYPE_SCROLLBAR) {
      SyncVisual(lookup);
      UpdateFeedbackVisuals(lookup);
    } else if (lookup.type == WY_TYPE_SCROLL_AREA) {
      wenyi::SyncScrollIndicatorComponent(lookup.ctx, lookup.id);
    }
    return WY_OK;
  }
  if (prop == WY_PROP_THICKNESS && def->value_kind == WY_VALUE_F64 && def->default_f64 <= 0.0) {
    const double fallback =
        (lookup.type == WY_TYPE_SCROLL_AREA || lookup.type == WY_TYPE_SCROLLBAR) ? 4.0 : 1.0;
    return SetProperty(lookup, prop, MakeF64(fallback), operation);
  }
  wy_value value = {};
  value.struct_size = WY_VALUE_MIN_SIZE;
  switch (def->value_kind) {
    case WY_VALUE_BOOL:
      value = MakeBool(def->default_i64 != 0);
      break;
    case WY_VALUE_F64:
      value = MakeF64(def->default_f64);
      break;
    case WY_VALUE_STR: {
      value = MakeString(lookup.ctx, def->default_str == nullptr ? "" : def->default_str);
      break;
    }
    case WY_VALUE_HANDLE:
      value = MakeHandle(static_cast<uint64_t>(def->default_i64));
      break;
    case WY_VALUE_COLOR:
      value.kind = WY_VALUE_COLOR;
      value.color = wy_color{0, 0, 0, 0};
      break;
    case WY_VALUE_RECT:
      value.kind = WY_VALUE_RECT;
      value.rect = wy_rect{0, 0, 0, 0};
      break;
    case WY_VALUE_INSETS:
      value.kind = WY_VALUE_INSETS;
      value.insets = wy_insets{0, 0, 0, 0};
      break;
    case WY_VALUE_SIZE:
      value.kind = WY_VALUE_SIZE;
      break;
    case WY_VALUE_POINTER:
      value.kind = WY_VALUE_POINTER;
      value.ptr = nullptr;
      break;
    default:
      value = MakeI64(def->default_i64);
      break;
  }
  if (def->value_kind == WY_VALUE_COLOR &&
      (prop == WY_PROP_SCROLLBAR_THUMB_COLOR || prop == WY_PROP_SCROLLBAR_THUMB_HOVER_COLOR ||
       prop == WY_PROP_SCROLLBAR_THUMB_PRESSED_COLOR)) {
    value.kind = WY_VALUE_COLOR;
    value.color = wy_color{0x9E, 0x9E, 0x9E, 0xFF};
  }
  return SetProperty(lookup, prop, value, operation);
}

wy_status BuildInfo(Lookup& lookup, wy_component_info* out, std::string_view operation) {
  if (out == nullptr) {
    return Fail(lookup.ctx, WY_ERR_INVALID_ARGUMENT, "component info output is null", 40,
                operation);
  }
  if (out->struct_size < WY_COMPONENT_INFO_MIN_SIZE) {
    return Fail(lookup.ctx, WY_ERR_ABI_STRUCT_TOO_SMALL, "component info struct_size is too small",
                40, operation);
  }
  wy_component_info temp = {};
  temp.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  temp.type_id = lookup.type;
  temp.node_kind = static_cast<uint32_t>(lookup.node->kind);
  temp.flags = 0;
  uint32_t state = 0;
  if (lookup.node->enabled) state |= WY_COMPONENT_STATE_ENABLED;
  if (lookup.node->visible) state |= WY_COMPONENT_STATE_VISIBLE;
  if (lookup.node->focused) state |= WY_COMPONENT_STATE_FOCUSED;
  if (lookup.node->focused && lookup.data != nullptr && lookup.data->focus_visible) {
    state |= WY_COMPONENT_STATE_FOCUS_VISIBLE;
  }
  if (lookup.data != nullptr && lookup.data->hovered) state |= WY_COMPONENT_STATE_HOVERED;
  if (lookup.data != nullptr && lookup.data->pressed) state |= WY_COMPONENT_STATE_PRESSED;
  if (lookup.data != nullptr && lookup.data->checked) state |= WY_COMPONENT_STATE_CHECKED;
  if (lookup.data != nullptr && lookup.data->selected) state |= WY_COMPONENT_STATE_SELECTED;
  if (lookup.data != nullptr && lookup.data->open) state |= WY_COMPONENT_STATE_OPEN;
  if (lookup.data != nullptr && lookup.data->active) state |= WY_COMPONENT_STATE_ACTIVE;
  if (lookup.data != nullptr && lookup.data->read_only) state |= WY_COMPONENT_STATE_READ_ONLY;
  if (lookup.data != nullptr && lookup.data->secure) state |= WY_COMPONENT_STATE_SECURE;
  temp.state = state;
  temp.parent = lookup.node->parent;
  temp.window = lookup.ctx->window;
  temp.stable_id = lookup.data == nullptr ? 0 : lookup.data->stable_id;
  temp.child_count = static_cast<uint32_t>(lookup.node->children.size());
  temp.index = 0;
  if (lookup.node->parent != 0) {
    const Node* parent = wenyi::FindNode(lookup.ctx, lookup.node->parent);
    if (parent != nullptr) {
      const auto it = std::find(parent->children.begin(), parent->children.end(), lookup.id);
      if (it != parent->children.end()) {
        temp.index = static_cast<uint32_t>(it - parent->children.begin());
      }
    }
  }
  const uint32_t written = std::min<uint32_t>(out->struct_size, sizeof(temp));
  std::memcpy(out, &temp, written);
  out->struct_size = written;
  return WY_OK;
}

bool IsCreatableType(uint32_t type) {
  return wenyi::IsLiveComponentType(type) || (type >= 0x0200 && type <= 0x03FF);
}

double ApplyEasing(uint32_t easing, double t) {
  t = std::clamp(t, 0.0, 1.0);
  switch (easing) {
    case WY_EASING_EASE_IN:
      return t * t;
    case WY_EASING_EASE_OUT:
      return 1.0 - (1.0 - t) * (1.0 - t);
    case WY_EASING_EASE_IN_OUT:
      return t < 0.5 ? 2.0 * t * t : 1.0 - 2.0 * (1.0 - t) * (1.0 - t);
    case WY_EASING_STEP:
      return t < 1.0 ? 0.0 : 1.0;
    case WY_EASING_LINEAR:
    default:
      return t;
  }
}

bool NumericValueOf(const wy_value& value, double* out) {
  switch (value.kind) {
    case WY_VALUE_I64:
    case WY_VALUE_INDEX:
      *out = static_cast<double>(value.i64);
      return true;
    case WY_VALUE_U64:
      *out = static_cast<double>(value.u64);
      return true;
    case WY_VALUE_F64:
      *out = value.f64;
      return true;
    case WY_VALUE_DURATION_MS:
      *out = static_cast<double>(value.i64);
      return true;
    case WY_VALUE_BOOL:
      *out = value.u64 != 0 ? 1.0 : 0.0;
      return true;
    default:
      return false;
  }
}

wy_value NumericLike(const wy_value& reference, double value) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = reference.kind;
  switch (reference.kind) {
    case WY_VALUE_I64:
    case WY_VALUE_DURATION_MS:
    case WY_VALUE_INDEX:
      result.i64 = static_cast<int64_t>(std::llround(value));
      break;
    case WY_VALUE_U64:
      result.u64 = static_cast<uint64_t>(std::llround(std::max(0.0, value)));
      break;
    case WY_VALUE_F64:
      result.f64 = value;
      break;
    case WY_VALUE_BOOL:
      result.u64 = value >= 0.5 ? 1u : 0u;
      break;
    default:
      break;
  }
  return result;
}

bool InterpolateValue(const wy_value& from, const wy_value& to, double t, wy_value* out) {
  if (out == nullptr) {
    return false;
  }
  if (from.kind == to.kind) {
    double a = 0.0;
    double b = 0.0;
    if (NumericValueOf(from, &a) && NumericValueOf(to, &b)) {
      *out = NumericLike(to, a + (b - a) * t);
      return true;
    }
    if (from.kind == WY_VALUE_COLOR) {
      *out = MakeColor(wy_color{
          static_cast<uint8_t>(std::llround(from.color.r + (to.color.r - from.color.r) * t)),
          static_cast<uint8_t>(std::llround(from.color.g + (to.color.g - from.color.g) * t)),
          static_cast<uint8_t>(std::llround(from.color.b + (to.color.b - from.color.b) * t)),
          static_cast<uint8_t>(std::llround(from.color.a + (to.color.a - from.color.a) * t))});
      return true;
    }
    if (from.kind == WY_VALUE_RECT) {
      wy_rect rect = from.rect;
      rect.x = static_cast<float>(from.rect.x + (to.rect.x - from.rect.x) * t);
      rect.y = static_cast<float>(from.rect.y + (to.rect.y - from.rect.y) * t);
      rect.w = static_cast<float>(from.rect.w + (to.rect.w - from.rect.w) * t);
      rect.h = static_cast<float>(from.rect.h + (to.rect.h - from.rect.h) * t);
      *out = MakeRect(rect);
      return true;
    }
    if (from.kind == WY_VALUE_INSETS) {
      wy_insets insets = from.insets;
      insets.top = static_cast<float>(from.insets.top + (to.insets.top - from.insets.top) * t);
      insets.right =
          static_cast<float>(from.insets.right + (to.insets.right - from.insets.right) * t);
      insets.bottom =
          static_cast<float>(from.insets.bottom + (to.insets.bottom - from.insets.bottom) * t);
      insets.left = static_cast<float>(from.insets.left + (to.insets.left - from.insets.left) * t);
      *out = MakeInsets(insets);
      return true;
    }
  }
  *out = t < 0.5 ? from : to;
  return true;
}

void ApplyAnimationTime(Lookup& lookup, const wenyi::ComponentAnimation& animation,
                        double normalized) {
  if (lookup.data == nullptr) {
    return;
  }
  std::vector<uint32_t> props;
  for (const auto& key : animation.keys) {
    if (std::find(props.begin(), props.end(), key.prop) == props.end()) {
      props.push_back(key.prop);
    }
  }
  for (uint32_t prop : props) {
    const wenyi::ComponentAnimationKey* first = nullptr;
    const wenyi::ComponentAnimationKey* last = nullptr;
    const wenyi::ComponentAnimationKey* before = nullptr;
    const wenyi::ComponentAnimationKey* after = nullptr;
    for (const auto& key : animation.keys) {
      if (key.prop != prop) {
        continue;
      }
      if (first == nullptr) {
        first = &key;
      }
      last = &key;
      if (key.time <= normalized) {
        before = &key;
      }
      if (key.time >= normalized && after == nullptr) {
        after = &key;
      }
    }
    if (first == nullptr || last == nullptr) {
      continue;
    }
    wy_value value = {};
    if (normalized <= first->time) {
      value = first->value;
    } else if (normalized >= last->time) {
      value = last->value;
    } else if (before != nullptr && after != nullptr) {
      const double span = after->time - before->time;
      const double local = span > 0.0 ? (normalized - before->time) / span : 1.0;
      const double eased = ApplyEasing(after->easing, local);
      if (!InterpolateValue(before->value, after->value, eased, &value)) {
        value = after->value;
      }
    } else {
      value = after != nullptr ? after->value : last->value;
    }
    (void)SetProperty(lookup, prop, value, "animation.apply");
  }
}

wenyi::ComponentAnimation* FindAnimation(wy_context* ctx, wy_animation handle) {
  wenyi::ComponentRuntime& runtime = wenyi::Runtime(ctx);
  for (auto& animation : runtime.animations) {
    if (animation.active && animation.id == handle) {
      return &animation;
    }
  }
  return nullptr;
}

double NormalizedAt(const wenyi::ComponentAnimation& animation, double elapsed_ms,
                    bool* completed) {
  const double duration = static_cast<double>(animation.duration_ms);
  if (duration <= 0.0) {
    if (completed != nullptr) {
      *completed = true;
    }
    return 1.0;
  }
  double active = elapsed_ms - static_cast<double>(animation.delay_ms);
  if (active < 0.0) {
    if (completed != nullptr) {
      *completed = false;
    }
    return 0.0;
  }
  const uint32_t iterations = animation.iteration_count;
  bool finished = false;
  if (iterations != 0) {
    const double total = duration * static_cast<double>(iterations);
    if (active >= total) {
      active = total;
      finished = true;
    }
  }
  if (completed != nullptr) {
    *completed = finished;
  }
  const uint32_t iteration =
      finished ? iterations - 1u : static_cast<uint32_t>(std::floor(active / duration));
  // Completion resolves to the exact end of the last iteration so step easing
  // and end-state reduced-motion values do not land on an epsilon-short frame.
  double local = finished ? duration : active - static_cast<double>(iteration) * duration;
  switch (animation.direction) {
    case WY_ANIMATION_DIRECTION_REVERSE:
      local = duration - local;
      break;
    case WY_ANIMATION_DIRECTION_ALTERNATE:
      if (iteration % 2u == 1u) {
        local = duration - local;
      }
      break;
    case WY_ANIMATION_DIRECTION_ALTERNATE_REVERSE:
      if (iteration % 2u == 0u) {
        local = duration - local;
      }
      break;
    case WY_ANIMATION_DIRECTION_NORMAL:
    default:
      break;
  }
  return std::clamp(local / duration, 0.0, 1.0);
}

}  // namespace

namespace wenyi {

bool CreateInternalScrollbar(wy_context* ctx, wy_node host, ComponentData& data) {
  if (ctx == nullptr || host == 0) {
    return false;
  }
  const float thickness = kScrollbarDefaultThickness;
  const float radius = thickness * 0.5f;
  wy_style track_style = {};
  wy_style_init(&track_style, sizeof(track_style));
  track_style.display = WY_DISPLAY_BLOCK;
  track_style.position = WY_POSITION_ABSOLUTE;
  track_style.width.kind = WY_LENGTH_PX;
  track_style.width.value = thickness;
  track_style.height.kind = WY_LENGTH_PX;
  track_style.height.value = 0.0f;
  track_style.background = kScrollbarTrackColor;
  for (int corner = 0; corner < 4; ++corner) {
    track_style.border_radius[corner] = radius;
  }
  const wy_node track_id = CreateNode(ctx, host, WY_NODE_BOX, &track_style);
  if (track_id == 0) {
    return false;
  }
  Node* track = FindNode(ctx, track_id);
  if (track != nullptr) {
    track->visible = false;
    track->a11y_flags = WY_A11Y_HIDDEN;
  }
  wy_style thumb_style = {};
  wy_style_init(&thumb_style, sizeof(thumb_style));
  thumb_style.display = WY_DISPLAY_BLOCK;
  thumb_style.position = WY_POSITION_ABSOLUTE;
  thumb_style.width.kind = WY_LENGTH_PX;
  thumb_style.width.value = thickness;
  thumb_style.height.kind = WY_LENGTH_PX;
  thumb_style.height.value = kScrollbarMinThumbExtent;
  thumb_style.background = kScrollbarThumbColor;
  for (int corner = 0; corner < 4; ++corner) {
    thumb_style.border_radius[corner] = radius;
  }
  const wy_node thumb_id = CreateNode(ctx, host, WY_NODE_BOX, &thumb_style);
  if (thumb_id == 0) {
    DestroyNode(ctx, track_id);
    return false;
  }
  Node* thumb = FindNode(ctx, thumb_id);
  if (thumb != nullptr) {
    thumb->visible = false;
    thumb->a11y_flags = WY_A11Y_HIDDEN;
  }
  data.scrollbar_track_node = track_id;
  data.scrollbar_thumb_node = thumb_id;
  return true;
}

bool SyncListMaterializations(wy_context* ctx) {
  if (ctx == nullptr || !IsOwnerThread(ctx) || ctx->app.components == nullptr ||
      !ctx->app.components->has_components) {
    return false;
  }
  std::vector<wy_node> lists;
  try {
    ctx->nodes.ForEach([&](Node& node) {
      const ComponentData* data = node.extras != nullptr ? node.extras->component.get() : nullptr;
      if (data != nullptr && data->type_id == WY_TYPE_LIST && node.visible &&
          node.style.display != WY_DISPLAY_NONE) {
        lists.push_back(node.id);
      }
    });
  } catch (...) {
    return false;
  }
  bool relayout = false;
  for (wy_node id : lists) {
    Node* node = FindNode(ctx, id);
    ComponentData* data = DataFor(ctx, id);
    if (node == nullptr || data == nullptr) {
      continue;
    }
    Lookup lookup;
    lookup.ctx = ctx;
    lookup.id = id;
    lookup.node = node;
    lookup.data = data;
    lookup.type = WY_TYPE_LIST;
    // Provider data may change without an explicit refresh; keep the count
    // authoritative before deciding whether the retained rows are usable.
    int64_t count = data->item_count;
    if (data->has_provider && data->provider.count != nullptr) {
      uint32_t provider_count = 0;
      if (data->provider.count(data->provider.user, &provider_count) == WY_OK) {
        count = provider_count;
      }
    } else if (!data->has_provider) {
      count = static_cast<int64_t>(data->items.size());
    }
    if (count != data->item_count) {
      RefreshList(lookup);
      relayout = true;
      continue;
    }
    const double viewport =
        node->layout.h > 0.0f ? static_cast<double>(node->layout.h) : data->viewport_extent;
    if (viewport <= 0.0) {
      continue;
    }
    // Rows are refreshed whenever the viewport changes, the provider count
    // changes, or an offset/height property is set. Requiring a second
    // coverage proof here would re-materialize on every pass for providers
    // whose row heights differ from the nominal item_height.
    const bool missing_rows = data->item_count > 0 && data->first_materialized < 0;
    if (std::fabs(viewport - data->viewport_extent) > 1.0e-6 || missing_rows) {
      RefreshList(lookup);
      relayout = true;
    }
  }
  return relayout;
}

bool HandleListKeyboardSelection(wy_context* ctx, wy_node list, int32_t key) {
  Lookup lookup;
  if (LookupComponent(ctx, list, "list.keyboard_selection", &lookup) != WY_OK ||
      lookup.type != WY_TYPE_LIST || lookup.data == nullptr || lookup.node == nullptr) {
    return false;
  }
  ComponentData& data = *lookup.data;
  if (data.item_count <= 0 || !lookup.node->enabled) {
    return false;
  }
  const int64_t count = data.item_count;
  const int64_t current = data.selected_index;
  const double viewport = data.viewport_extent > 0.0 ? data.viewport_extent
                                                     : static_cast<double>(lookup.node->layout.h);
  auto page_rows = [&]() {
    if (!(viewport > 0.0) || count <= 0) {
      return int64_t{1};
    }
    if (!data.variable_height) {
      const double row_height = ListItemHeight(lookup, 0);
      return std::max<int64_t>(1, static_cast<int64_t>(std::floor(viewport / row_height)));
    }
    double consumed = 0.0;
    int64_t rows = 0;
    for (int64_t index = 0; index < count; ++index) {
      consumed += ListItemHeight(lookup, index);
      ++rows;
      if (consumed >= viewport - 1.0e-6) {
        break;
      }
    }
    return std::max<int64_t>(1, rows);
  };
  auto selectable = [&](int64_t index) {
    return index >= 0 && index < count && !ListItemDisabledInLookup(lookup, index);
  };
  auto find_forward = [&](int64_t start) {
    start = std::clamp<int64_t>(start, 0, count - 1);
    for (int64_t index = start; index < count; ++index) {
      if (selectable(index)) {
        return index;
      }
    }
    return int64_t{-1};
  };
  auto find_backward = [&](int64_t start) {
    start = std::clamp<int64_t>(start, 0, count - 1);
    for (int64_t index = start; index >= 0; --index) {
      if (selectable(index)) {
        return index;
      }
    }
    return int64_t{-1};
  };
  int64_t target = current;
  switch (key) {
    case WY_KEY_UP:
      if (current == 0) {
        return true;
      }
      target = find_backward(current < 0 ? count - 1 : current - 1);
      if (target < 0) {
        return true;
      }
      break;
    case WY_KEY_DOWN:
      if (current == count - 1) {
        return true;
      }
      target = find_forward(current < 0 ? 0 : current + 1);
      if (target < 0) {
        return true;
      }
      break;
    case WY_KEY_HOME:
      target = find_forward(0);
      if (target < 0) {
        return true;
      }
      break;
    case WY_KEY_END:
      target = find_backward(count - 1);
      if (target < 0) {
        return true;
      }
      break;
    case WY_KEY_PAGE_UP: {
      const int64_t page = page_rows();
      const int64_t raw = std::clamp<int64_t>(current < 0 ? 0 : current - page, 0, count - 1);
      target = find_backward(raw);
      if (target < 0) {
        target = find_forward(raw);
      }
      if (target < 0) {
        return true;
      }
      break;
    }
    case WY_KEY_PAGE_DOWN: {
      const int64_t page = page_rows();
      const int64_t raw =
          std::clamp<int64_t>(current < 0 ? page - 1 : current + page, 0, count - 1);
      target = find_forward(raw);
      if (target < 0) {
        target = find_backward(raw);
      }
      if (target < 0) {
        return true;
      }
      break;
    }
    default:
      return false;
  }
  if (target != current) {
    wy_value argument = wy_value_index(target);
    if (wy_component_invoke(ctx, list, WY_ACTION_SELECT_INDEX, &argument, 1, nullptr) != WY_OK) {
      return false;
    }
  }
  ComponentData* refreshed = DataFor(ctx, list);
  Node* list_node = FindNode(ctx, list);
  if (refreshed == nullptr || list_node == nullptr) {
    return true;
  }
  double top = 0.0;
  double height = 0.0;
  if (!refreshed->variable_height) {
    height = ListItemHeight(lookup, 0);
    top = height * static_cast<double>(target);
  } else {
    for (int64_t index = 0; index < target; ++index) {
      top += ListItemHeight(lookup, index);
    }
    height = ListItemHeight(lookup, target);
  }
  const double reveal_viewport = refreshed->viewport_extent > 0.0
                                     ? refreshed->viewport_extent
                                     : static_cast<double>(list_node->layout.h);
  if (reveal_viewport > 0.0) {
    if (top < refreshed->offset) {
      if (SetListOffset(lookup, top) != WY_OK) {
        return false;
      }
    } else if (top + height > refreshed->offset + reveal_viewport) {
      if (SetListOffset(lookup, top + height - reveal_viewport) != WY_OK) {
        return false;
      }
    }
  }
  return true;
}

void RefreshListRowStyles(wy_context* ctx, wy_node list) {
  Lookup lookup;
  if (LookupComponent(ctx, list, "list.row_style", &lookup) != WY_OK ||
      lookup.type != WY_TYPE_LIST || lookup.data == nullptr) {
    return;
  }
  ApplyListRowStyles(lookup);
}

bool ListItemIsDisabled(wy_context* ctx, wy_node list, int64_t index) {
  Lookup lookup;
  if (LookupComponent(ctx, list, "list.item_disabled", &lookup) != WY_OK ||
      lookup.type != WY_TYPE_LIST || lookup.data == nullptr) {
    return false;
  }
  return ListItemDisabledInLookup(lookup, index);
}

void SyncScrollbarComponent(wy_context* ctx, wy_node component) {
  Lookup lookup;
  if (LookupComponent(ctx, component, "scrollbar.sync", &lookup) != WY_OK ||
      lookup.type != WY_TYPE_SCROLLBAR || lookup.data == nullptr) {
    return;
  }
  UpdateFeedbackVisuals(lookup);
}

void AdvanceAnimations(wy_context* ctx, double dt) {
  if (ctx == nullptr || !IsOwnerThread(ctx) || !std::isfinite(dt)) {
    return;
  }
  ComponentRuntime& runtime = Runtime(ctx);
  if (runtime.animations.empty()) {
    return;
  }
  std::vector<uint64_t> playing;
  try {
    for (const ComponentAnimation& animation : runtime.animations) {
      if (animation.active && animation.state == WY_ANIMATION_STATE_PLAYING) {
        playing.push_back(animation.id);
      }
    }
  } catch (...) {
    return;
  }
  const double delta_ms = std::max(0.0, dt) * 1000.0;
  bool changed = false;
  std::vector<std::pair<wy_node, uint64_t>> completed_events;
  for (uint64_t id : playing) {
    ComponentAnimation* animation = FindAnimation(ctx, id);
    if (animation == nullptr) {
      continue;
    }
    animation->elapsed_ms += delta_ms;
    const wy_node target = animation->target;
    Lookup lookup;
    if (LookupComponent(ctx, target, "animation.advance", &lookup) != WY_OK ||
        lookup.data == nullptr) {
      animation->active = false;
      continue;
    }
    const uint32_t fill_mode = animation->fill_mode;
    const double active = animation->elapsed_ms - static_cast<double>(animation->delay_ms);
    if (active < 0.0) {
      animation->current_time_ms = 0;
      if (fill_mode == WY_ANIMATION_FILL_BACKWARDS || fill_mode == WY_ANIMATION_FILL_BOTH) {
        ApplyAnimationTime(lookup, *animation, 0.0);
      }
      changed = true;
      continue;
    }
    bool completed = false;
    const double normalized = NormalizedAt(*animation, animation->elapsed_ms, &completed);
    const uint32_t duration_ms = animation->duration_ms;
    if (!completed || fill_mode == WY_ANIMATION_FILL_FORWARDS ||
        fill_mode == WY_ANIMATION_FILL_BOTH) {
      ApplyAnimationTime(lookup, *animation, normalized);
    }
    animation = FindAnimation(ctx, id);
    if (animation == nullptr) {
      changed = true;
      continue;
    }
    animation->current_time_ms = static_cast<uint32_t>(std::llround(std::clamp(
        normalized * static_cast<double>(duration_ms), 0.0, static_cast<double>(duration_ms))));
    animation->iteration = duration_ms == 0
                               ? 0
                               : static_cast<uint32_t>(std::max(
                                     0.0, std::floor((animation->elapsed_ms - animation->delay_ms) /
                                                     static_cast<double>(duration_ms))));
    if (completed) {
      animation->state = WY_ANIMATION_STATE_COMPLETED;
      animation->current_time_ms = duration_ms;
      if (animation->iteration_count != 0 && animation->iteration >= animation->iteration_count) {
        animation->iteration = animation->iteration_count - 1;
      }
      completed_events.push_back({animation->target, animation->id});
    }
    changed = true;
  }
  if (changed) {
    ctx->dirty = true;
  }
  for (const auto& completed : completed_events) {
    wy_value payload = MakeU64(completed.second);
    wenyi::DispatchComponentEvent(ctx, completed.first, WY_COMPONENT_EVENT_ANIMATION_COMPLETED,
                                  &payload, nullptr, nullptr, 0, 0);
  }
}

}  // namespace wenyi

extern "C" {

int32_t WY_CALL wy_context_is_owner_thread(wy_context* ctx) {
  return wenyi::IsOwnerThread(ctx) ? 1 : 0;
}

wy_status WY_CALL wy_context_get_error(wy_context* ctx, wy_error* out) {
  if (ctx == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (out->struct_size < WY_ERROR_MIN_SIZE) {
    return WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  wy_error temp = {};
  temp.struct_size = WY_ERROR_MIN_SIZE;
  temp.status = ctx->last_error_status;
  temp.domain = ctx->last_error_domain;
  temp.code = ctx->last_error_code;
  temp.severity = ctx->last_error_severity;
  temp.message.len = static_cast<uint32_t>(ctx->last_error.size());
  temp.message.flags = WY_STR_BORROWED;
  temp.message.data = ctx->last_error.data();
  temp.operation.len = static_cast<uint32_t>(ctx->last_error_operation.size());
  temp.operation.flags = WY_STR_BORROWED;
  temp.operation.data = ctx->last_error_operation.data();
  temp.detail = ctx->last_error_detail;
  const uint32_t written = std::min<uint32_t>(out->struct_size, sizeof(temp));
  std::memcpy(out, &temp, written);
  out->struct_size = written;
  return WY_OK;
}

wy_status WY_CALL wy_context_clear_error(wy_context* ctx) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ctx->last_error.clear();
  ctx->last_error_operation.clear();
  ctx->last_error_status = WY_OK;
  ctx->last_error_domain = 0;
  ctx->last_error_code = 0;
  ctx->last_error_severity = 0;
  ctx->last_error_detail = 0;
  return WY_OK;
}

wy_status WY_CALL wy_component_create(wy_context* ctx, const wy_component_desc* desc,
                                      wy_component* out) {
  if (ctx == nullptr || desc == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = 0;
  const wy_status thread = wenyi::RequireOwnerThread(ctx, "component.create");
  if (thread != WY_OK) {
    return thread;
  }
  if (desc->struct_size < WY_COMPONENT_DESC_MIN_SIZE) {
    return Fail(ctx, WY_ERR_ABI_STRUCT_TOO_SMALL, "component descriptor is too small", 41,
                "component.create");
  }
  if (desc->reserved0 != 0 || desc->reserved1 != 0 || desc->reserved2 != 0 ||
      desc->reserved[0] != 0 || desc->reserved[1] != 0 || desc->reserved[2] != 0 ||
      desc->reserved[3] != 0) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "component descriptor reserved fields must be zero",
                42, "component.create");
  }
  if (!IsCreatableType(desc->type_id)) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "component type id is not creatable", 43,
                "component.create");
  }
  if (desc->a11y_role < 0 || desc->a11y_role > WY_A11Y_ROLE_MENU_ITEM) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "component a11y role is invalid", 27,
                "component.create");
  }
  if (desc->prop_count > 4096 || desc->slot_count > 4096) {
    return Fail(ctx, WY_ERR_LIMIT, "component descriptor batch is too large", 45,
                "component.create");
  }
  if (desc->props == nullptr && desc->prop_count != 0) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "property batch pointer is null", 46,
                "component.create");
  }
  if (desc->slots == nullptr && desc->slot_count != 0) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "slot batch pointer is null", 47, "component.create");
  }
  for (uint32_t index = 0; index < desc->slot_count; ++index) {
    for (uint32_t other = 0; other < index; ++other) {
      if (desc->slots[index].child != 0 && desc->slots[index].child == desc->slots[other].child) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "slot child is listed twice", 42,
                    "component.create");
      }
    }
  }
  wy_style normalized_style = {};
  const bool has_style = desc->style != nullptr;
  if (has_style) {
    if (!wenyi::CopyPublicStyle(*desc->style, &normalized_style) ||
        !wenyi::ValidateStyle(normalized_style)) {
      return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "component style is invalid", 48,
                  "component.create");
    }
  }
  if (desc->text_style != nullptr && !wenyi::ValidateTextStyle(*desc->text_style)) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "component text style is invalid", 49,
                "component.create");
  }

  wy_node parent = desc->parent;
  if (parent == 0) {
    parent = wenyi::SceneRoot(ctx);
  }
  if (parent == 0 || wenyi::FindNode(ctx, parent) == nullptr) {
    return Fail(ctx, WY_ERR_INVALID_HANDLE, "component parent is invalid", 50, "component.create");
  }

  const wy_node_kind kind = desc->type_id == WY_TYPE_TEXT ? WY_NODE_TEXT : WY_NODE_BOX;
  const wy_node host =
      wenyi::CreateNode(ctx, parent, kind, has_style ? &normalized_style : nullptr);
  if (host == 0) {
    return ctx->last_error_status == WY_OK ? WY_ERR_INVALID_STATE : ctx->last_error_status;
  }
  Lookup lookup;
  lookup.ctx = ctx;
  lookup.id = host;
  lookup.node = wenyi::FindNode(ctx, host);
  lookup.type = desc->type_id;
  if (lookup.node == nullptr || EnsureData(lookup, "component.create") != WY_OK) {
    wenyi::DestroyNode(ctx, host);
    return WY_ERR_OUT_OF_MEMORY;
  }
  lookup.data->type_id = desc->type_id;
  if (desc->type_id == WY_TYPE_TOOLTIP || desc->type_id == WY_TYPE_NOTIFICATION) {
    try {
      wenyi::Runtime(ctx).timed_2d_nodes.push_back(host);
    } catch (...) {
      wenyi::DestroyNode(ctx, host);
      return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "timed component allocation failed", 1,
                  "component.create");
    }
  } else if (desc->type_id == WY_TYPE_VIEW3D) {
    wenyi::Runtime(ctx).has_view3d_motion_candidates = true;
  } else if (desc->type_id == WY_TYPE_MEDIA_VIEW) {
    wenyi::Runtime(ctx).has_media_view_motion_candidates = true;
  }
  lookup.node->a11y_role = desc->a11y_role;
  lookup.node->a11y_flags = desc->a11y_flags;
  if (desc->text_style != nullptr) {
    wenyi::AssignNodeTextStyle(*lookup.node, *desc->text_style);
  } else if (desc->type_id == WY_TYPE_BUTTON) {
    lookup.node->text_style.align = 1;
  }
  if (has_style) {
    lookup.data->has_explicit_style = true;
    lookup.data->explicit_style = normalized_style;
    lookup.data->opacity = normalized_style.opacity;
    lookup.data->cursor = normalized_style.cursor;
    lookup.data->gap = static_cast<double>(normalized_style.gap);
    lookup.data->padding = wy_insets{normalized_style.padding[0], normalized_style.padding[1],
                                     normalized_style.padding[2], normalized_style.padding[3]};
    lookup.data->padding_set = false;
    lookup.data->margin = wy_insets{normalized_style.margin[0], normalized_style.margin[1],
                                    normalized_style.margin[2], normalized_style.margin[3]};
    lookup.data->margin_set = false;
    lookup.data->background = normalized_style.background;
    lookup.data->background_set = false;
    lookup.data->border_color = normalized_style.border_color;
    lookup.data->border_width = normalized_style.border_width[0];
    lookup.data->border_radius = normalized_style.border_radius[0];
    lookup.data->border_set = false;
    lookup.data->align_items = normalized_style.align_items;
    lookup.data->justify_content = normalized_style.justify_content;
    wenyi::ApplyStateStyle(ctx, host, *lookup.data);
  }

  std::string debug_name;
  std::string a11y_name;
  if (desc->debug_name.len != 0 &&
      wenyi::CopyInputString(desc->debug_name, &debug_name, "component.create", ctx) != WY_OK) {
    wenyi::DestroyNode(ctx, host);
    return ctx->last_error_status;
  }
  if (desc->a11y_name.len != 0 &&
      wenyi::CopyInputString(desc->a11y_name, &a11y_name, "component.create", ctx) != WY_OK) {
    wenyi::DestroyNode(ctx, host);
    return ctx->last_error_status;
  }
  lookup.node->MutableDebugName() = std::move(debug_name);
  if (!a11y_name.empty()) {
    lookup.node->MutableA11yName() = std::move(a11y_name);
    lookup.data->flags |= 1u;
  }

  /* Type defaults are applied before descriptor props so props win. */
  switch (desc->type_id) {
    case WY_TYPE_BUTTON:
      if (desc->style == nullptr) {
        lookup.data->border_radius = 4.0;
      }
      break;
    case WY_TYPE_ICON_BUTTON:
      lookup.data->size = 36.0;
      break;
    case WY_TYPE_RANGE:
      lookup.data->min_value = 0.0;
      lookup.data->max_value = 1.0;
      lookup.data->step = 0.01;
      break;
    case WY_TYPE_SCROLLBAR:
      lookup.data->min_value = 0.0;
      lookup.data->max_value = 1.0;
      lookup.data->thickness = wenyi::kScrollbarDefaultThickness;
      break;
    case WY_TYPE_SCROLL_AREA:
      lookup.data->thickness = wenyi::kScrollbarDefaultThickness;
      lookup.data->vertical = true;
      break;
    case WY_TYPE_SPINNER:
      lookup.data->size = 28.0;
      break;
    case WY_TYPE_SPACER:
      lookup.data->size = 8.0;
      break;
    case WY_TYPE_DIVIDER:
      lookup.data->thickness = 1.0;
      break;
    case WY_TYPE_TEXT_AREA:
      lookup.data->multiline = true;
      break;
    default:
      break;
  }

  /* Default semantic role. An explicit descriptor role always wins. */
  if (desc->a11y_role == 0) {
    switch (desc->type_id) {
      case WY_TYPE_COMPONENT:
        lookup.node->a11y_role = WY_A11Y_ROLE_GENERIC;
        break;
      case WY_TYPE_BUTTON:
      case WY_TYPE_ICON_BUTTON:
        lookup.node->a11y_role = WY_A11Y_ROLE_BUTTON;
        lookup.node->a11y_flags |= WY_A11Y_FOCUSABLE;
        break;
      case WY_TYPE_CHECKBOX:
        lookup.node->a11y_role = WY_A11Y_ROLE_CHECKBOX;
        lookup.node->a11y_flags |= WY_A11Y_FOCUSABLE;
        break;
      case WY_TYPE_RADIO:
        lookup.node->a11y_role = WY_A11Y_ROLE_RADIO;
        lookup.node->a11y_flags |= WY_A11Y_FOCUSABLE;
        break;
      case WY_TYPE_TOGGLE:
        lookup.node->a11y_role = WY_A11Y_ROLE_SWITCH;
        lookup.node->a11y_flags |= WY_A11Y_FOCUSABLE;
        break;
      case WY_TYPE_RANGE:
      case WY_TYPE_SCROLLBAR:
        lookup.node->a11y_role = WY_A11Y_ROLE_SLIDER;
        lookup.node->a11y_flags |= WY_A11Y_FOCUSABLE;
        break;
      case WY_TYPE_INPUT:
      case WY_TYPE_TEXT_AREA:
      case WY_TYPE_TERM:
        lookup.node->a11y_role = WY_A11Y_ROLE_TEXT_INPUT;
        lookup.node->a11y_flags |= WY_A11Y_FOCUSABLE;
        break;
      case WY_TYPE_VIEW3D:
        lookup.node->a11y_role = WY_A11Y_ROLE_GENERIC;
        lookup.node->a11y_flags |= WY_A11Y_FOCUSABLE;
        break;
      case WY_TYPE_MEDIA_VIEW:
        lookup.node->a11y_role = WY_A11Y_ROLE_GENERIC;
        lookup.node->a11y_flags |= WY_A11Y_FOCUSABLE;
        break;
      case WY_TYPE_LIST:
        lookup.node->a11y_role = WY_A11Y_ROLE_LIST;
        lookup.node->a11y_flags |= WY_A11Y_FOCUSABLE;
        break;
      case WY_TYPE_TEXT:
      case WY_TYPE_BADGE:
        lookup.node->a11y_role = WY_A11Y_ROLE_LABEL;
        break;
      case WY_TYPE_PROGRESS_BAR:
      case WY_TYPE_SPINNER:
        lookup.node->a11y_role = WY_A11Y_ROLE_PROGRESS;
        break;
      case WY_TYPE_TOOLTIP:
        AssignA11yRole(lookup.node, WY_A11Y_ROLE_TOOLTIP);
        break;
      case WY_TYPE_MODAL:
        lookup.node->a11y_role = WY_A11Y_ROLE_DIALOG;
        lookup.node->a11y_flags |= WY_A11Y_MODAL;
        break;
      case WY_TYPE_NOTIFICATION:
        AssignA11yRole(lookup.node, WY_A11Y_ROLE_ALERT);
        break;
      case WY_TYPE_CONTEXT_MENU:
        AssignA11yRole(lookup.node, WY_A11Y_ROLE_MENU);
        lookup.node->a11y_flags |= WY_A11Y_FOCUSABLE;
        break;
      case WY_TYPE_POPUP:
        AssignA11yRole(lookup.node, WY_A11Y_ROLE_GROUP);
        lookup.node->a11y_flags |= WY_A11Y_FOCUSABLE;
        break;
      case WY_TYPE_DIVIDER:
      case WY_TYPE_SPACER:
        lookup.node->a11y_role = WY_A11Y_ROLE_GENERIC;
        lookup.node->a11y_flags |= WY_A11Y_HIDDEN;
        break;
      default:
        AssignA11yRole(lookup.node, WY_A11Y_ROLE_GROUP);
        break;
    }
  }
  lookup.data->invalid = (lookup.node->a11y_flags & static_cast<uint32_t>(WY_A11Y_INVALID)) != 0;
  lookup.data->required = (lookup.node->a11y_flags & static_cast<uint32_t>(WY_A11Y_REQUIRED)) != 0;
  if (desc->type_id == WY_TYPE_MODAL || desc->type_id == WY_TYPE_POPUP) {
    wenyi::SyncOverlayModalA11y(ctx, host, *lookup.data);
  }

  auto create_text_child = [&](wy_node* slot, float size, wy_color color,
                               wy_a11y_role role) -> bool {
    const wy_node child = CreateInternalNode(lookup, WY_NODE_TEXT, nullptr);
    if (child == 0) {
      return false;
    }
    Node* text = wenyi::FindNode(ctx, child);
    if (text != nullptr) {
      wenyi::CopyNodeTextStyle(*text, *lookup.node);
      if (text->text_style.size <= 0.0f) {
        text->text_style.size = size;
      }
      if (color.a != 0) {
        text->text_style.color = color;
      }
      if (desc->type_id == WY_TYPE_BUTTON && text->text_style.line_height <= 0.0f) {
        text->text_style.line_height = text->text_style.size;
      }
      text->a11y_role = role;
      text->a11y_flags = 0;
    }
    *slot = child;
    return true;
  };

  bool internal_ok = true;
  switch (desc->type_id) {
    case WY_TYPE_BUTTON:
      internal_ok = create_text_child(&lookup.data->text_node, 16.0f,
                                      wy_color{0x20, 0x20, 0x20, 255}, WY_A11Y_ROLE_NONE);
      break;
    case WY_TYPE_CHECKBOX:
    case WY_TYPE_RADIO:
    case WY_TYPE_TOGGLE:
      // The indicator is created first so a left-to-right row paints it before
      // the label, like a native control.
      internal_ok = CreateChoiceChildren(lookup);
      if (internal_ok) {
        internal_ok = create_text_child(&lookup.data->text_node, 14.0f,
                                        wy_color{0x20, 0x20, 0x20, 255}, WY_A11Y_ROLE_NONE);
      }
      break;
    case WY_TYPE_RANGE:
      internal_ok = CreateChoiceChildren(lookup);
      break;
    case WY_TYPE_INPUT:
    case WY_TYPE_TEXT_AREA: {
      // Neutral browser text on the default light surface. A dark host can set
      // WY_PROP_TEXT_COLOR explicitly.
      internal_ok = create_text_child(&lookup.data->text_node, 14.0f, wy_color{0, 0, 0, 255},
                                      WY_A11Y_ROLE_NONE);
      if (internal_ok) {
        // The text child fills the input content box so wrapping, clipping and
        // caret metrics use the painted width instead of an intrinsic run.
        Node* editor_text = wenyi::FindNode(ctx, lookup.data->text_node);
        if (editor_text != nullptr) {
          wy_style text_style = {};
          wy_style_init(&text_style, sizeof(text_style));
          text_style.width.kind = WY_LENGTH_PERCENT;
          text_style.width.value = 100.0f;
          text_style.flex_shrink = 0.0f;
          editor_text->style = text_style;
          editor_text->style.struct_size = sizeof(editor_text->style);
          wenyi::RefreshPaintFlags(*editor_text);
        }
      }
      lookup.data->caret = 0;
      lookup.data->selection_start = 0;
      lookup.data->selection_end = 0;
      break;
    }
    case WY_TYPE_BADGE:
      internal_ok = create_text_child(&lookup.data->text_node, 11.0f,
                                      wy_color{0x20, 0x20, 0x20, 255}, WY_A11Y_ROLE_LABEL);
      break;
    case WY_TYPE_ICON_BUTTON:
      lookup.data->icon_node = CreateIconChild(lookup);
      internal_ok = lookup.data->icon_node != 0;
      break;
    case WY_TYPE_TOOLTIP:
      if (desc->text_style == nullptr) {
        // Default to character breaking so long single words and CJK text
        // wrap inside the viewport-derived tooltip width.
        lookup.node->text_style.wrap = 2;
      }
      internal_ok = create_text_child(&lookup.data->text_node, 12.0f, wy_color{235, 235, 235, 255},
                                      WY_A11Y_ROLE_LABEL);
      break;
    case WY_TYPE_MODAL:
      internal_ok = create_text_child(&lookup.data->title_node, 16.0f, wy_color{245, 245, 245, 255},
                                      WY_A11Y_ROLE_LABEL);
      if (internal_ok) {
        internal_ok = create_text_child(&lookup.data->message_node, 13.0f,
                                        wy_color{220, 220, 220, 255}, WY_A11Y_ROLE_LABEL);
      }
      break;
    case WY_TYPE_NOTIFICATION:
      internal_ok = create_text_child(&lookup.data->message_node, 13.0f,
                                      wy_color{235, 235, 235, 255}, WY_A11Y_ROLE_LABEL);
      break;
    case WY_TYPE_PROGRESS_BAR: {
      wy_style fill_style = {};
      wy_style_init(&fill_style, sizeof(fill_style));
      fill_style.width.kind = WY_LENGTH_PERCENT;
      fill_style.width.value = 0.0f;
      fill_style.height.kind = WY_LENGTH_PERCENT;
      fill_style.height.value = 100.0f;
      fill_style.background = wy_color{0x76, 0x76, 0x76, 255};
      wy_node fill = CreateInternalNode(lookup, WY_NODE_BOX, &fill_style);
      lookup.data->fill_node = fill;
      internal_ok = fill != 0;
      break;
    }
    case WY_TYPE_SCROLLBAR: {
      wy_style thumb_style = {};
      wy_style_init(&thumb_style, sizeof(thumb_style));
      thumb_style.width.kind = WY_LENGTH_PERCENT;
      thumb_style.width.value = 100.0f;
      thumb_style.height.kind = WY_LENGTH_PERCENT;
      thumb_style.height.value = 20.0f;
      thumb_style.background = wy_color{0x76, 0x76, 0x76, 255};
      wy_node thumb = CreateInternalNode(lookup, WY_NODE_BOX, &thumb_style);
      lookup.data->thumb_node = thumb;
      internal_ok = thumb != 0;
      break;
    }
    case WY_TYPE_SPINNER: {
      for (int32_t dot = 0; dot < 8; ++dot) {
        wy_style dot_style = {};
        wy_style_init(&dot_style, sizeof(dot_style));
        dot_style.position = WY_POSITION_ABSOLUTE;
        const wy_node node = CreateInternalNode(lookup, WY_NODE_BOX, &dot_style);
        if (node == 0) {
          internal_ok = false;
          break;
        }
        lookup.data->spinner_dots.push_back(node);
      }
      break;
    }
    default:
      break;
  }
  if (!internal_ok) {
    wenyi::DestroyNode(ctx, host);
    return WY_ERR_INVALID_STATE;
  }
  if (desc->type_id == WY_TYPE_TEXT_AREA || desc->type_id == WY_TYPE_LIST ||
      desc->type_id == WY_TYPE_SCROLL_AREA) {
    if (!wenyi::CreateInternalScrollbar(ctx, host, *lookup.data)) {
      wenyi::DestroyNode(ctx, host);
      return WY_ERR_INVALID_STATE;
    }
  }
  wenyi::ApplyStateStyle(ctx, host, *lookup.data);

  const wenyi::ComponentExtensionOps* extension = wenyi::ComponentExtensionFor(desc->type_id);
  if (extension != nullptr && extension->create != nullptr) {
    lookup.data->extension_ops = extension;
    const wy_status extension_status =
        extension->create(ctx, host, *lookup.data, "component.create");
    if (extension_status != WY_OK) {
      wenyi::DestroyNode(ctx, host);
      return extension_status;
    }
  }

  for (uint32_t index = 0; index < desc->prop_count; ++index) {
    const wy_prop& prop = desc->props[index];
    if (prop.struct_size < WY_PROP_MIN_SIZE) {
      wenyi::DestroyNode(ctx, host);
      return Fail(ctx, WY_ERR_ABI_STRUCT_TOO_SMALL, "property entry is too small", 51,
                  "component.create");
    }
    const wy_status validation = ValidateInputValue(ctx, desc->type_id, prop.id, prop.value,
                                                    nullptr, nullptr, "component.create");
    if (validation != WY_OK) {
      wenyi::DestroyNode(ctx, host);
      return validation;
    }
    const wy_status status = SetProperty(lookup, prop.id, prop.value, "component.create");
    if (status != WY_OK) {
      wenyi::DestroyNode(ctx, host);
      return status;
    }
  }
  lookup.data->invalid = (lookup.node->a11y_flags & static_cast<uint32_t>(WY_A11Y_INVALID)) != 0;
  lookup.data->required = (lookup.node->a11y_flags & static_cast<uint32_t>(WY_A11Y_REQUIRED)) != 0;
  if (desc->type_id == WY_TYPE_MODAL || desc->type_id == WY_TYPE_POPUP) {
    wenyi::SyncOverlayModalA11y(ctx, host, *lookup.data);
  }
  if (lookup.data->invalid) {
    wenyi::ApplyStateStyle(ctx, host, *lookup.data);
  }

  for (uint32_t index = 0; index < desc->slot_count; ++index) {
    const wy_slot& slot = desc->slots[index];
    if (slot.struct_size < WY_SLOT_MIN_SIZE) {
      wenyi::DestroyNode(ctx, host);
      return Fail(ctx, WY_ERR_ABI_STRUCT_TOO_SMALL, "slot entry is too small", 52,
                  "component.create");
    }
    if (slot.reserved0 != 0 || slot.reserved[0] != 0 || slot.reserved[1] != 0) {
      wenyi::DestroyNode(ctx, host);
      return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "slot reserved fields must be zero", 81,
                  "component.create");
    }
    if (slot.child != 0 && wenyi::FindNode(ctx, slot.child) == nullptr) {
      wenyi::DestroyNode(ctx, host);
      return Fail(ctx, WY_ERR_INVALID_HANDLE, "slot child is invalid", 52, "component.create");
    }
    wenyi::ComponentSlotRecord record;
    record.slot_id = slot.slot_id;
    record.child = slot.child;
    if (slot.name.len != 0 &&
        wenyi::CopyInputString(slot.name, &record.name, "component.create", ctx) != WY_OK) {
      wenyi::DestroyNode(ctx, host);
      return ctx->last_error_status;
    }
    try {
      if (lookup.data->slots.capacity() < lookup.data->slots.size() + 1) {
        lookup.data->slots.reserve(lookup.data->slots.size() + 1);
      }
    } catch (...) {
      wenyi::DestroyNode(ctx, host);
      wenyi::SetStructuredError(ctx, WY_ERR_OUT_OF_MEMORY, "slot record allocation failed",
                                WY_DOMAIN_MEMORY, 1, 2, "component.create");
      return WY_ERR_OUT_OF_MEMORY;
    }
    if (slot.child != 0) {
      const wy_status status =
          wy_component_set_parent(ctx, slot.child, host, static_cast<uint32_t>(-1));
      if (status != WY_OK) {
        wenyi::DestroyNode(ctx, host);
        return status;
      }
    }
    lookup.data->slots.push_back(std::move(record));
  }

  UpdateDisplay(lookup);
  UpdateFeedbackVisuals(lookup);
  UpdateOverlayVisuals(lookup);
  if (desc->type_id == WY_TYPE_LIST) {
    try {
      RefreshList(lookup);
    } catch (...) {
      wenyi::DestroyNode(ctx, host);
      return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "list materialization allocation failed", 1,
                  "component.create");
    }
  }
  UpdateChoiceVisuals(lookup);
  wenyi::A11yNotifyStructure(ctx, host);
  wenyi::MarkDirty(ctx, host);
  *out = host;
  return WY_OK;
}

wy_status WY_CALL wy_component_destroy(wy_context* ctx, wy_component component) {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.destroy", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (IsRoot(ctx, component)) {
    return Fail(ctx, WY_ERR_INVALID_STATE, "destroying a scene root is not allowed", 53,
                "component.destroy");
  }
  const wenyi::ComponentRuntime& runtime = wenyi::Runtime(ctx);
  if (runtime.dispatch_depth != 0 &&
      (runtime.dispatching_target == component ||
       wenyi::IsDescendant(ctx, component, runtime.dispatching_target))) {
    return Fail(ctx, WY_ERR_REENTRANT,
                "cannot destroy the dispatching component or its ancestor from a callback", 54,
                "component.destroy");
  }
  const wy_node parent_id = lookup.node->parent;
  try {
    wenyi::DestroyNode(ctx, component);
    if (parent_id != 0) {
      wenyi::ComponentData* parent_data = wenyi::DataFor(ctx, parent_id);
      if (parent_data != nullptr) {
        parent_data->slots.erase(
            std::remove_if(parent_data->slots.begin(), parent_data->slots.end(),
                           [&](const wenyi::ComponentSlotRecord& record) {
                             return record.child == component;
                           }),
            parent_data->slots.end());
      }
    }
    wenyi::ComponentRuntime& active = wenyi::Runtime(ctx);
    if (active.context_menu == component) {
      active.context_menu = 0;
      active.context_menu_pressed_item = -1;
      active.context_menu_pointer_id = -1;
    }
  } catch (...) {
    return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "out of memory destroying component", 1,
                "component.destroy");
  }
  return WY_OK;
}

int32_t WY_CALL wy_component_is_valid(wy_context* ctx, wy_component component) {
  if (ctx == nullptr || !wenyi::IsOwnerThread(ctx)) {
    return 0;
  }
  return wenyi::FindNode(ctx, component) != nullptr ? 1 : 0;
}

wy_status WY_CALL wy_component_get_info(wy_context* ctx, wy_component component,
                                        wy_component_info* out) {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.get_info", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (lookup.type == 0) {
    // A raw scene node is a valid handle but not a public component. Report its
    // node kind with type_id 0 and a stable_id of 0.
    lookup.data = nullptr;
  } else if (lookup.data == nullptr) {
    if (EnsureData(lookup, "component.get_info") != WY_OK) {
      return WY_ERR_OUT_OF_MEMORY;
    }
  }
  return BuildInfo(lookup, out, "component.get_info");
}

wy_status WY_CALL wy_component_set(wy_context* ctx, wy_component component, uint32_t prop,
                                   const wy_value* value) try {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.set", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (value == nullptr) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "value is null", 2, "component.set");
  }
  const wy_status validation =
      ValidateInputValue(ctx, lookup.type, prop, *value, nullptr, nullptr, "component.set");
  if (validation != WY_OK) {
    return validation;
  }
  if (EnsureData(lookup, "component.set") != WY_OK) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  return SetProperty(lookup, prop, *value, "component.set");
} catch (...) {
  return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "component property allocation failed", 1,
              "component.set");
}

wy_status WY_CALL wy_component_get(wy_context* ctx, wy_component component, uint32_t prop,
                                   wy_value* out) {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.get", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (out == nullptr) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "output value is null", 2, "component.get");
  }
  if (lookup.data == nullptr && lookup.type != 0) {
    if (EnsureData(lookup, "component.get") != WY_OK) {
      return WY_ERR_OUT_OF_MEMORY;
    }
  }
  return GetProperty(lookup, prop, out, "component.get");
}

wy_status WY_CALL wy_component_set_many(wy_context* ctx, wy_component component,
                                        const wy_prop* props, uint32_t count) try {
  if (props == nullptr && count != 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (count > 4096) {
    return WY_ERR_LIMIT;
  }
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.set_many", &lookup);
  if (status != WY_OK) {
    return status;
  }
  for (uint32_t index = 0; index < count; ++index) {
    if (props[index].struct_size < WY_PROP_MIN_SIZE) {
      return Fail(ctx, WY_ERR_ABI_STRUCT_TOO_SMALL, "property entry is too small", 51,
                  "component.set_many");
    }
    const wy_status validation =
        ValidateInputValue(ctx, lookup.type, props[index].id, props[index].value, nullptr, nullptr,
                           "component.set_many");
    if (validation != WY_OK) {
      return validation;
    }
  }
  if (count == 0) {
    return WY_OK;
  }
  if (EnsureData(lookup, "component.set_many") != WY_OK) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  for (uint32_t index = 0; index < count; ++index) {
    const wy_status applied =
        SetProperty(lookup, props[index].id, props[index].value, "component.set_many");
    if (applied != WY_OK) {
      return applied;
    }
  }
  return WY_OK;
} catch (...) {
  return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "component property batch allocation failed", 1,
              "component.set_many");
}

wy_status WY_CALL wy_component_get_many(wy_context* ctx, wy_component component, wy_prop* props,
                                        uint32_t count) {
  if (props == nullptr && count != 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (count > 4096) {
    return WY_ERR_LIMIT;
  }
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.get_many", &lookup);
  if (status != WY_OK) {
    return status;
  }
  for (uint32_t index = 0; index < count; ++index) {
    if (props[index].struct_size < WY_PROP_MIN_SIZE) {
      return Fail(ctx, WY_ERR_ABI_STRUCT_TOO_SMALL, "property entry is too small", 51,
                  "component.get_many");
    }
    props[index].value.struct_size = WY_VALUE_MIN_SIZE;
    const wy_status read =
        GetProperty(lookup, props[index].id, &props[index].value, "component.get_many");
    if (read != WY_OK) {
      return read;
    }
  }
  return WY_OK;
}

wy_status WY_CALL wy_component_reset(wy_context* ctx, wy_component component, uint32_t prop) {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.reset", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (EnsureData(lookup, "component.reset") != WY_OK) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  if (prop == WY_PROP_STYLE) {
    lookup.data->has_explicit_style = false;
    lookup.data->explicit_style.reset();
    wenyi::ApplyStateStyle(ctx, component, *lookup.data);
    return WY_OK;
  }
  if (prop == WY_PROP_TEXT_STYLE) {
    wy_text_style defaults = {};
    wy_text_style_init(&defaults);
    return wy_component_set_text_style(ctx, component, &defaults);
  }
  if (prop == 0) {
    if (lookup.type == WY_TYPE_COMPONENT) {
      wenyi::ResetComponentCommon(ctx, component, *lookup.data);
      return WY_OK;
    }
    lookup.data->has_explicit_style = false;
    lookup.data->explicit_style.reset();
    for (auto& state_style : lookup.data->state_styles) {
      state_style.reset();
    }
    wenyi::ApplyStateStyle(ctx, component, *lookup.data);
    const wy_status text_style_status = wy_component_set_text_style(ctx, component, nullptr);
    if (text_style_status != WY_OK) {
      return text_style_status;
    }
    wy_status last = WY_OK;
    if (lookup.type == WY_TYPE_SCROLLBAR || lookup.type == WY_TYPE_SCROLL_AREA) {
      const wy_status track_reset =
          ResetProperty(lookup, WY_PROP_SCROLLBAR_TRACK_COLOR, "component.reset");
      if (track_reset != WY_OK) {
        last = track_reset;
      }
    }
    const uint32_t owner = ContractOwner(lookup.type);
    for (const auto& member : wenyi::component_registry::kTypeProps) {
      if (member.owner != owner) {
        continue;
      }
      const wy_status reset = ResetProperty(lookup, member.id, "component.reset");
      if (reset != WY_OK && reset != WY_ERR_READ_ONLY && reset != WY_ERR_UNSUPPORTED) {
        last = reset;
        break;
      }
    }
    return last;
  }
  return ResetProperty(lookup, prop, "component.reset");
}

wy_status WY_CALL wy_component_subscribe(wy_context* ctx, wy_component component,
                                         uint64_t class_mask, uint32_t event_id,
                                         wy_component_event_fn fn, void* user,
                                         wy_subscription* out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = 0;
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.subscribe", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (fn == nullptr || class_mask == 0) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "subscription needs a callback and class mask", 55,
                "component.subscribe");
  }
  if (event_id != 0) {
    bool member_of_type = false;
    for (const auto& entry : wenyi::component_registry::kTypeEvents) {
      if (entry.owner == ContractOwner(lookup.type) && entry.id == event_id) {
        member_of_type = true;
        break;
      }
    }
    if (!member_of_type) {
      return Fail(ctx, WY_ERR_NOT_FOUND, "event is not in this type contract", 56,
                  "component.subscribe");
    }
  }
  wenyi::ComponentRuntime& runtime = wenyi::Runtime(ctx);
  uint32_t active = 0;
  for (const auto& subscription : runtime.subscriptions) {
    if (subscription.active && subscription.target == component) {
      ++active;
    }
  }
  if (active >= 65536) {
    return Fail(ctx, WY_ERR_LIMIT, "too many subscriptions for this component", 57,
                "component.subscribe");
  }
  wenyi::ComponentSubscription subscription;
  subscription.id = runtime.next_subscription++;
  subscription.target = component;
  subscription.class_mask = class_mask;
  subscription.event_id = event_id;
  subscription.fn = fn;
  subscription.user = user;
  subscription.active = true;
  try {
    runtime.subscriptions.push_back(subscription);
  } catch (...) {
    return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "subscription allocation failed", 1,
                "component.subscribe");
  }
  *out = subscription.id;
  uint32_t layout_class = 0;
  if (wenyi::EventClassFor(WY_EVENT_LAYOUT_CHANGED, &layout_class) &&
      (class_mask & (UINT64_C(1) << layout_class)) != 0 &&
      (event_id == 0 || event_id == WY_EVENT_LAYOUT_CHANGED)) {
    auto& reported = runtime.layout_reported;
    auto it = std::find_if(
        reported.begin(), reported.end(),
        [&](const std::pair<wy_node, wy_rect>& entry) { return entry.first == component; });
    if (it == reported.end()) {
      try {
        reported.emplace_back(component, lookup.node->layout);
      } catch (...) {
      }
    } else {
      it->second = lookup.node->layout;
    }
  }
  return WY_OK;
}

wy_status WY_CALL wy_component_unsubscribe(wy_context* ctx, wy_subscription subscription) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wy_status thread = wenyi::RequireOwnerThread(ctx, "component.unsubscribe");
  if (thread != WY_OK) {
    return thread;
  }
  if (subscription == 0) {
    return WY_ERR_NOT_FOUND;
  }
  wenyi::ComponentRuntime& runtime = wenyi::Runtime(ctx);
  for (auto& candidate : runtime.subscriptions) {
    if (candidate.id == subscription) {
      if (!candidate.active) {
        return Fail(ctx, WY_ERR_NOT_FOUND, "subscription is already invalid", 58,
                    "component.unsubscribe");
      }
      candidate.active = false;
      return WY_OK;
    }
  }
  return Fail(ctx, WY_ERR_NOT_FOUND, "subscription does not exist", 59, "component.unsubscribe");
}

wy_status SlotInvokeAction(Lookup& lookup, uint32_t action, const wy_value* args, uint32_t argc) {
  constexpr int32_t kInvokeOperation = 52;
  wy_context* ctx = lookup.ctx;
  if (ctx == nullptr || lookup.id == 0 || lookup.node == nullptr || lookup.data == nullptr) {
    return Fail(ctx, WY_ERR_INVALID_STATE, "slot host has no component state", 24,
                "component.invoke");
  }
  auto read_slot_id = [&](const wy_value& value, uint32_t* out) -> wy_status {
    int64_t slot_id = 0;
    if (!IntegerValue(value, &slot_id) || slot_id <= 0 ||
        slot_id > static_cast<int64_t>(UINT32_MAX)) {
      return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "slot_id must be a positive 32-bit integer",
                  kInvokeOperation, "component.invoke");
    }
    *out = static_cast<uint32_t>(slot_id);
    return WY_OK;
  };
  auto find_slot_index = [&](ComponentData& data, uint32_t slot_id) -> int64_t {
    for (size_t index = 0; index < data.slots.size(); ++index) {
      if (data.slots[index].slot_id == slot_id) {
        return static_cast<int64_t>(index);
      }
    }
    return -1;
  };
  auto dispatch_slot_changed = [&](uint32_t slot_id, int32_t resulting_index) {
    wy_value payload = wy_value_i64(static_cast<int64_t>(slot_id));
    wenyi::DispatchComponentEvent(ctx, lookup.id, WY_EVENT_SLOT_CHANGED, &payload, nullptr, nullptr,
                                  resulting_index, 0);
  };

  if (action == WY_ACTION_SLOT_CLEAR) {
    if (argc != 0) {
      return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "slot_clear takes no arguments", kInvokeOperation,
                  "component.invoke");
    }
    ComponentData& data = *lookup.data;
    if (data.slots.empty()) {
      return WY_OK;
    }
    const wy_status prepared = wenyi::PrepareComponentEventDispatch(ctx);
    if (prepared != WY_OK) {
      return prepared;
    }
    data.slots.clear();
    wenyi::A11yNotifyStructure(ctx, lookup.id);
    dispatch_slot_changed(0, -1);
    return WY_OK;
  }

  if (action == WY_ACTION_SLOT_DETACH) {
    if (argc != 1) {
      return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "slot_detach expects slot_id", kInvokeOperation,
                  "component.invoke");
    }
    uint32_t slot_id = 0;
    const wy_status id_status = read_slot_id(args[0], &slot_id);
    if (id_status != WY_OK) {
      return id_status;
    }
    ComponentData& data = *lookup.data;
    const int64_t index = find_slot_index(data, slot_id);
    if (index < 0) {
      return Fail(ctx, WY_ERR_NOT_FOUND, "slot was not found", 55, "component.invoke");
    }
    const wy_status prepared = wenyi::PrepareComponentEventDispatch(ctx);
    if (prepared != WY_OK) {
      return prepared;
    }
    data.slots.erase(data.slots.begin() + static_cast<ptrdiff_t>(index));
    wenyi::A11yNotifyStructure(ctx, lookup.id);
    dispatch_slot_changed(slot_id, -1);
    return WY_OK;
  }

  // WY_ACTION_SLOT_ATTACH
  if (argc < 2 || argc > 3) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT,
                "slot_attach expects slot_id, child and optional name", kInvokeOperation,
                "component.invoke");
  }
  uint32_t slot_id = 0;
  const wy_status id_status = read_slot_id(args[0], &slot_id);
  if (id_status != WY_OK) {
    return id_status;
  }
  if (args[1].kind != WY_VALUE_HANDLE) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "slot child must be a handle", 18,
                "component.invoke");
  }
  const wy_node child = args[1].handle;
  std::string name;
  if (argc == 3) {
    if (args[2].kind != WY_VALUE_STR) {
      return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "slot name must be a string", 11,
                  "component.invoke");
    }
    const wy_status name_status =
        wenyi::CopyInputString(args[2].str, &name, "component.invoke", ctx);
    if (name_status != WY_OK) {
      return name_status;
    }
  }
  wy_node child_parent = 0;
  if (child != 0) {
    Node* child_node = wenyi::FindNode(ctx, child);
    if (child_node == nullptr) {
      return Fail(ctx, WY_ERR_INVALID_HANDLE, "slot child is invalid", 50, "component.invoke");
    }
    if (child == lookup.id || wenyi::IsDescendant(ctx, child, lookup.id)) {
      return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "slot child would create a tree cycle", 79,
                  "component.invoke");
    }
    child_parent = child_node->parent;
  }
  ComponentData& data = *lookup.data;
  int64_t existing_index = find_slot_index(data, slot_id);
  if (existing_index >= 0) {
    const wenyi::ComponentSlotRecord& existing = data.slots[static_cast<size_t>(existing_index)];
    if (existing.child == child && (child == 0 || child_parent == lookup.id)) {
      if (existing.name == name) {
        return WY_OK;  // Idempotent re-attach: no state change, event or allocation.
      }
      const wy_status prepared = wenyi::PrepareComponentEventDispatch(ctx);
      if (prepared != WY_OK) {
        return prepared;
      }
      data.slots[static_cast<size_t>(existing_index)].name = std::move(name);
      wenyi::A11yNotifyStructure(ctx, lookup.id);
      dispatch_slot_changed(slot_id, static_cast<int32_t>(existing_index));
      return WY_OK;
    }
  }
  const wy_status prepared = wenyi::PrepareComponentEventDispatch(ctx);
  if (prepared != WY_OK) {
    return prepared;
  }
  if (existing_index < 0) {
    try {
      data.slots.reserve(data.slots.size() + 1);
    } catch (...) {
      wenyi::SetStructuredError(ctx, WY_ERR_OUT_OF_MEMORY, "slot record allocation failed",
                                WY_DOMAIN_MEMORY, 1, 2, "component.invoke");
      return WY_ERR_OUT_OF_MEMORY;
    }
  }
  if (child != 0) {
    const wy_status parent_status =
        wy_component_set_parent(ctx, child, lookup.id, static_cast<uint32_t>(-1));
    if (parent_status != WY_OK) {
      return parent_status;
    }
    if (wenyi::DataFor(ctx, lookup.id) == nullptr) {
      return Fail(ctx, WY_ERR_INVALID_STATE, "slot host disappeared", 24, "component.invoke");
    }
    lookup.data = wenyi::DataFor(ctx, lookup.id);
    lookup.node = wenyi::FindNode(ctx, lookup.id);
    if (lookup.data == nullptr || lookup.node == nullptr) {
      return Fail(ctx, WY_ERR_INVALID_HANDLE, "slot host is invalid", 2, "component.invoke");
    }
  }
  existing_index = find_slot_index(*lookup.data, slot_id);
  int32_t resulting_index = -1;
  if (existing_index >= 0) {
    wenyi::ComponentSlotRecord& record = lookup.data->slots[static_cast<size_t>(existing_index)];
    record.name = std::move(name);
    record.child = child;
    resulting_index = static_cast<int32_t>(existing_index);
  } else {
    wenyi::ComponentSlotRecord record;
    record.slot_id = slot_id;
    record.name = std::move(name);
    record.child = child;
    lookup.data->slots.push_back(std::move(record));
    resulting_index = static_cast<int32_t>(lookup.data->slots.size() - 1);
  }
  wenyi::A11yNotifyStructure(ctx, lookup.id);
  dispatch_slot_changed(slot_id, resulting_index);
  return WY_OK;
}

wy_status WY_CALL wy_component_invoke(wy_context* ctx, wy_component component, uint32_t action,
                                      const wy_value* args, uint32_t argc, wy_value* result) try {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.invoke", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (argc > 16 || (args == nullptr && argc != 0)) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "action argument batch is invalid", 60,
                "component.invoke");
  }
  if ((action == WY_ACTION_ATTACH_TRIGGER || action == WY_ACTION_DETACH_TRIGGER) &&
      !SupportsTriggerProperty(lookup.type)) {
    return Fail(ctx, WY_ERR_UNSUPPORTED, "action is not supported on this component type", 87,
                "component.invoke");
  }
  if (IsCompositeScopeAction(action) && lookup.type != WY_TYPE_FOCUS_SCOPE) {
    return Fail(ctx, WY_ERR_UNSUPPORTED, "action is not supported on this component type", 87,
                "component.invoke");
  }
  bool member = false;
  for (const auto& entry : wenyi::component_registry::kTypeActions) {
    if (entry.owner == ContractOwner(lookup.type) && entry.id == action) {
      member = true;
      break;
    }
  }
  if (!member) {
    return Fail(ctx, WY_ERR_NOT_FOUND, "action is not in this type contract", 61,
                "component.invoke");
  }
  const auto* def = wenyi::FindAction(action);
  if (def == nullptr || argc < def->min_args || argc > def->max_args) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "action argument count is invalid", 62,
                "component.invoke");
  }
  for (uint32_t index = 0; index < argc; ++index) {
    if (args[index].struct_size < WY_VALUE_MIN_SIZE) {
      return Fail(ctx, WY_ERR_ABI_STRUCT_TOO_SMALL, "action argument is too small", 63,
                  "component.invoke");
    }
  }
  if (result != nullptr) {
    result->struct_size = WY_VALUE_MIN_SIZE;
    result->kind = WY_VALUE_NONE;
  }
  if ((action == WY_ACTION_ACTIVATE || action == WY_ACTION_TOGGLE ||
       action == WY_ACTION_ACTIVATE_SCOPE) &&
      !wenyi::PresenceNodeInteractive(ctx, lookup.id)) {
    // An exiting component (or any descendant under an exiting ancestor)
    // remains visible for its exit duration but is non-interactive until exit
    // completes or PRESENCE_SHOW cancels it. Initialized result is returned.
    return WY_OK;
  }
  if (EnsureData(lookup, "component.invoke") != WY_OK) {
    return WY_ERR_OUT_OF_MEMORY;
  }

  if (action != WY_ACTION_FOCUS && action != WY_ACTION_BLUR && lookup.data != nullptr &&
      lookup.data->extension_ops != nullptr && lookup.data->extension_ops->invoke != nullptr) {
    wy_status extension_status = WY_OK;
    if (lookup.data->extension_ops->invoke(lookup.ctx, lookup.id, *lookup.data, action, args, argc,
                                           result, &extension_status)) {
      return extension_status;
    }
  }

  switch (action) {
    case WY_ACTION_FOCUS: {
      FocusComponent(ctx, component);
      return WY_OK;
    }
    case WY_ACTION_BLUR: {
      if (ctx != nullptr && ctx->focused == component) {
        wenyi::FocusNode(ctx, 0);
      } else if (lookup.node->focused) {
        lookup.node->focused = false;
        if (lookup.data != nullptr) {
          lookup.data->focus_visible = false;
        }
        wenyi::A11yNotifyFocus(ctx, component);
        wy_value payload = MakeBool(false);
        wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_FOCUS_CHANGED, &payload, nullptr,
                                      nullptr, 0, 0);
        if (lookup.data != nullptr) {
          wenyi::ApplyStateStyle(ctx, component, *lookup.data);
        }
      }
      return WY_OK;
    }
    case WY_ACTION_ACTIVATE: {
      if (lookup.type == WY_TYPE_CONTEXT_MENU) {
        if (!wenyi::ActivateContextMenuSelection(ctx, component)) {
          return Fail(ctx, WY_ERR_NOT_FOUND, "context menu has no selected item", 83,
                      "component.invoke");
        }
        return WY_OK;
      }
      if (lookup.type != WY_TYPE_BUTTON && lookup.type != WY_TYPE_ICON_BUTTON &&
          lookup.type != WY_TYPE_CHECKBOX && lookup.type != WY_TYPE_RADIO) {
        return WY_ERR_UNSUPPORTED;
      }
      const uint32_t source = wenyi::Runtime(ctx).activation_source != 0
                                  ? wenyi::Runtime(ctx).activation_source
                                  : static_cast<uint32_t>(WY_ACTIVATION_PROGRAMMATIC);
      wy_value payload = MakeI64(source);
      wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_ACTIVATED, &payload, nullptr, nullptr,
                                    0, 0);
      if (lookup.type == WY_TYPE_CHECKBOX) {
        SetCheckedState(lookup, !lookup.data->checked);
      } else if (lookup.type == WY_TYPE_RADIO) {
        SetCheckedState(lookup, true);
      }
      wenyi::ToggleTriggeredOverlay(ctx, component);
      return WY_OK;
    }
    case WY_ACTION_TOGGLE: {
      if (lookup.type != WY_TYPE_CHECKBOX && lookup.type != WY_TYPE_TOGGLE) {
        return WY_ERR_UNSUPPORTED;
      }
      SetCheckedState(lookup, !lookup.data->checked);
      wenyi::ToggleTriggeredOverlay(ctx, component);
      return WY_OK;
    }
    case WY_ACTION_SELECT: {
      if (lookup.type != WY_TYPE_RADIO) {
        return WY_ERR_UNSUPPORTED;
      }
      SetCheckedState(lookup, true);
      return WY_OK;
    }
    case WY_ACTION_SET_VALUE: {
      if (lookup.type == WY_TYPE_TEXT || lookup.type == WY_TYPE_INPUT ||
          lookup.type == WY_TYPE_TEXT_AREA) {
        const wy_status validate = ValidateStringValue(ctx, args[0], "component.invoke");
        if (validate != WY_OK) {
          return validate;
        }
        try {
          if (lookup.type == WY_TYPE_TEXT) {
            lookup.data->text.assign(args[0].str.data == nullptr ? "" : args[0].str.data,
                                     args[0].str.len);
            AssignNodeText(ctx, lookup.node, lookup.data->text);
          } else {
            PushEditSnapshot(lookup);
            lookup.data->text.assign(args[0].str.data == nullptr ? "" : args[0].str.data,
                                     args[0].str.len);
            lookup.data->caret = static_cast<int32_t>(lookup.data->text.size());
            lookup.data->selection_start = lookup.data->caret;
            lookup.data->selection_end = lookup.data->caret;
            lookup.data->text_reveal_caret = true;
            ClampInputOffsets(lookup);
            UpdateDisplay(lookup);
            RefreshInputMetrics(lookup);
          }
        } catch (...) {
          return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "text allocation failed", 1, "component.invoke");
        }
        return WY_OK;
      }
      if (lookup.type == WY_TYPE_RANGE) {
        double number = 0.0;
        if (!NumericValue(args[0], &number) || !std::isfinite(number)) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        SetRangeValue(lookup, number, true);
        return WY_OK;
      }
      if (lookup.type == WY_TYPE_PROGRESS_BAR) {
        double number = 0.0;
        if (!NumericValue(args[0], &number) || !std::isfinite(number)) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        lookup.data->value = number;
        SetProgressValue(lookup, number);
        return WY_OK;
      }
      if (lookup.type == WY_TYPE_SCROLLBAR) {
        double number = 0.0;
        if (!NumericValue(args[0], &number) || !std::isfinite(number)) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        if (lookup.data->max_value > lookup.data->min_value) {
          number = std::clamp(number, lookup.data->min_value, lookup.data->max_value);
        }
        lookup.data->value = number;
        UpdateFeedbackVisuals(lookup);
        wy_value payload = MakeF64(number);
        wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_VALUE_CHANGED, &payload, nullptr,
                                      nullptr, 0, 0);
        wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_SCROLLED, &payload, nullptr, nullptr,
                                      0, 0);
        return WY_OK;
      }
      if (lookup.type == WY_TYPE_BADGE) {
        if (args[0].kind == WY_VALUE_STR) {
          const wy_status validate = ValidateStringValue(ctx, args[0], "component.invoke");
          if (validate != WY_OK) {
            return validate;
          }
          lookup.data->text.assign(args[0].str.data == nullptr ? "" : args[0].str.data,
                                   args[0].str.len);
          lookup.data->count = -1;
        } else {
          double number = 0.0;
          if (!NumericValue(args[0], &number) || !std::isfinite(number) || number < 0.0) {
            return WY_ERR_INVALID_ARGUMENT;
          }
          lookup.data->count = static_cast<int64_t>(number);
          lookup.data->text.clear();
        }
        UpdateFeedbackVisuals(lookup);
        {
          wy_value payload = MakeF64(static_cast<double>(lookup.data->count));
          wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_VALUE_CHANGED, &payload, nullptr,
                                        nullptr, 0, 0);
        }
        return WY_OK;
      }
      return WY_ERR_UNSUPPORTED;
    }
    case WY_ACTION_INCREMENT:
    case WY_ACTION_DECREMENT: {
      if (lookup.type != WY_TYPE_RANGE && lookup.type != WY_TYPE_SCROLLBAR) {
        return WY_ERR_UNSUPPORTED;
      }
      double delta = lookup.data->step > 0.0 ? lookup.data->step : 0.01;
      if (argc != 0) {
        if (!NumericValue(args[0], &delta) || !std::isfinite(delta) || delta < 0.0) {
          return WY_ERR_INVALID_ARGUMENT;
        }
      }
      if (action == WY_ACTION_DECREMENT) {
        delta = -delta;
      }
      if (lookup.type == WY_TYPE_RANGE) {
        SetRangeValue(lookup, lookup.data->value + delta, true);
      } else {
        double next = lookup.data->value + delta;
        if (lookup.data->max_value > lookup.data->min_value) {
          next = std::clamp(next, lookup.data->min_value, lookup.data->max_value);
        }
        lookup.data->value = next;
        UpdateFeedbackVisuals(lookup);
        wy_value payload = MakeF64(next);
        wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_VALUE_CHANGED, &payload, nullptr,
                                      nullptr, 0, 0);
        wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_SCROLLED, &payload, nullptr, nullptr,
                                      0, 0);
      }
      return WY_OK;
    }
    case WY_ACTION_ATTACH_TRIGGER: {
      if (!SupportsTriggerProperty(lookup.type)) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "action is not supported on this component type", 87,
                    "component.invoke");
      }
      if (argc != 1 || args[0].kind != WY_VALUE_HANDLE) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "attach_trigger expects one handle argument", 88,
                    "component.invoke");
      }
      const wy_status trigger_status = wenyi::SetOverlayTrigger(ctx, component, args[0].handle);
      if (trigger_status == WY_ERR_INVALID_HANDLE) {
        return Fail(ctx, trigger_status, "trigger handle is invalid", 85, "component.invoke");
      }
      if (trigger_status == WY_ERR_INVALID_ARGUMENT) {
        return Fail(ctx, trigger_status, "trigger cannot be the overlay or its descendant", 86,
                    "component.invoke");
      }
      return trigger_status;
    }
    case WY_ACTION_DETACH_TRIGGER: {
      if (!SupportsTriggerProperty(lookup.type)) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "action is not supported on this component type", 87,
                    "component.invoke");
      }
      wenyi::ClearOverlayTrigger(ctx, component, true);
      return WY_OK;
    }
    case WY_ACTION_OPEN_AT: {
      if (lookup.type != WY_TYPE_CONTEXT_MENU && lookup.type != WY_TYPE_POPUP) {
        return WY_ERR_UNSUPPORTED;
      }
      double x = 0.0;
      double y = 0.0;
      if (!NumericValue(args[0], &x) || !NumericValue(args[1], &y) || !std::isfinite(x) ||
          !std::isfinite(y)) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      if (lookup.type == WY_TYPE_POPUP) {
        lookup.data->anchor = 0;
        lookup.data->overlay_point_placement = true;
        lookup.data->offset_x = x;
        lookup.data->offset_y = y;
        lookup.data->placement_cache.valid = false;
        wenyi::MarkDirty(lookup.ctx, lookup.id);
        SetOpenState(lookup, true);
        return WY_OK;
      }
      const wy_node return_focus = ctx != nullptr && ctx->focused != component ? ctx->focused : 0;
      if (!wenyi::OpenContextMenuAt(ctx, component, static_cast<float>(x), static_cast<float>(y),
                                    return_focus)) {
        return Fail(ctx, WY_ERR_INVALID_STATE, "context menu could not open", 24,
                    "component.invoke");
      }
      return WY_OK;
    }
    case WY_ACTION_SCROLL_TO:
    case WY_ACTION_SCROLL_BY: {
      if (lookup.type != WY_TYPE_SCROLL_AREA && lookup.type != WY_TYPE_LIST) {
        return WY_ERR_UNSUPPORTED;
      }
      double number = 0.0;
      if (!NumericValue(args[0], &number) || !std::isfinite(number)) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      const double target = action == WY_ACTION_SCROLL_TO ? number : lookup.data->offset + number;
      if (lookup.type == WY_TYPE_LIST) {
        const wy_status offset_status = SetListOffset(lookup, target);
        if (offset_status != WY_OK) {
          return offset_status;
        }
      } else {
        const double max_offset = lookup.data->max_offset_set
                                      ? std::max(0.0, lookup.data->max_offset)
                                      : std::numeric_limits<double>::max();
        lookup.data->offset = std::clamp(target, 0.0, max_offset);
        SyncScrollVisual(lookup);
        wy_value payload = MakeF64(lookup.data->offset);
        wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_SCROLLED, &payload, nullptr, nullptr,
                                      0, 0);
      }
      return WY_OK;
    }
    case WY_ACTION_ENSURE_VISIBLE: {
      if (lookup.type != WY_TYPE_SCROLL_AREA && lookup.type != WY_TYPE_LIST) {
        return WY_ERR_UNSUPPORTED;
      }
      if (args[0].kind != WY_VALUE_HANDLE) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      Node* target = wenyi::FindNode(ctx, args[0].handle);
      if (target == nullptr || !wenyi::IsDescendant(ctx, component, args[0].handle)) {
        return WY_ERR_INVALID_HANDLE;
      }
      if (lookup.type == WY_TYPE_SCROLL_AREA) {
        const bool horizontal = !lookup.data->vertical;
        const double relative =
            static_cast<double>(horizontal ? target->layout.x - lookup.node->layout.x
                                           : target->layout.y - lookup.node->layout.y);
        lookup.data->offset = std::clamp(relative, 0.0, std::max(0.0, lookup.data->max_offset));
        SyncScrollVisual(lookup);
        wy_value payload = MakeF64(lookup.data->offset);
        wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_SCROLLED, &payload, nullptr, nullptr,
                                      0, 0);
      } else {
        for (size_t index = 0; index < lookup.data->item_nodes.size(); ++index) {
          if (lookup.data->item_nodes[index] != args[0].handle) {
            continue;
          }
          const Node* item_node = wenyi::FindNode(ctx, args[0].handle);
          if (item_node == nullptr) {
            break;
          }
          const double relative = static_cast<double>(item_node->layout.y - lookup.node->layout.y);
          const double height = static_cast<double>(item_node->layout.h);
          const double viewport = lookup.data->viewport_extent > 0.0
                                      ? lookup.data->viewport_extent
                                      : static_cast<double>(lookup.node->layout.h);
          if (relative < 0.0) {
            const wy_status offset_status = SetListOffset(lookup, lookup.data->offset + relative);
            if (offset_status != WY_OK) {
              return offset_status;
            }
          } else if (height > 0.0 && relative + height > viewport) {
            const wy_status offset_status =
                SetListOffset(lookup, lookup.data->offset + relative + height - viewport);
            if (offset_status != WY_OK) {
              return offset_status;
            }
          }
          break;
        }
      }
      return WY_OK;
    }
    case WY_ACTION_SELECT_INDEX: {
      if (lookup.type != WY_TYPE_LIST && lookup.type != WY_TYPE_CONTEXT_MENU) {
        return WY_ERR_UNSUPPORTED;
      }
      int64_t index = 0;
      if (!IntegerValue(args[0], &index) || index < 0) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      if (lookup.data->item_count > 0 && index >= lookup.data->item_count) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      if (lookup.type == WY_TYPE_CONTEXT_MENU) {
        const MenuItemRecord& item = lookup.data->menu_items[static_cast<size_t>(index)];
        if ((item.flags & (WY_DATA_ITEM_FLAG_DISABLED | WY_DATA_ITEM_FLAG_SEPARATOR)) != 0) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        lookup.data->selected_index = static_cast<int32_t>(index);
        wenyi::SyncContextMenuSelectionVisuals(ctx, component);
      } else {
        lookup.data->selected_index = index;
        ApplyListRowStyles(lookup);
        wenyi::MarkPaintDirty(lookup.ctx, lookup.id);
      }
      wy_value payload = MakeI64(index);
      wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_SELECTION_CHANGED, &payload, nullptr,
                                    nullptr, 0, 0);
      wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_ITEM_SELECTED, &payload, nullptr,
                                    nullptr, 0, 0);
      return WY_OK;
    }
    case WY_ACTION_APPEND_ITEM:
    case WY_ACTION_REMOVE_ITEM:
    case WY_ACTION_CLEAR_ITEMS:
    case WY_ACTION_SET_ITEM_COUNT:
    case WY_ACTION_SET_ITEM_TEXT:
    case WY_ACTION_SET_TEXT_PROVIDER:
    case WY_ACTION_REFRESH: {
      if (lookup.type != WY_TYPE_LIST && lookup.type != WY_TYPE_CONTEXT_MENU) {
        return WY_ERR_UNSUPPORTED;
      }
      const bool menu = lookup.type == WY_TYPE_CONTEXT_MENU;
      if (action == WY_ACTION_REFRESH) {
        if (menu) {
          wenyi::RefreshContextMenu(ctx, component);
        } else {
          RefreshList(lookup);
        }
        wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_DATA_CHANGED, nullptr, nullptr,
                                      nullptr, 0, 0);
        return WY_OK;
      }
      if (action == WY_ACTION_SET_TEXT_PROVIDER) {
        if (args[0].kind != WY_VALUE_POINTER) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        lookup.data->text_provider = reinterpret_cast<wy_data_text_fn>(args[0].ptr);
        if (lookup.data->has_provider) {
          lookup.data->provider.text = lookup.data->text_provider;
        }
        if (menu) {
          wenyi::RefreshContextMenu(ctx, component);
        } else {
          RefreshList(lookup);
        }
        wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_DATA_CHANGED, nullptr, nullptr,
                                      nullptr, 0, 0);
        return WY_OK;
      }
      if (lookup.data->has_provider) {
        return Fail(ctx, WY_ERR_INVALID_STATE, "component is provider-backed", 40,
                    "component.invoke");
      }
      if (menu) {
        lookup.data->menu_default_text = false;
        if (action == WY_ACTION_APPEND_ITEM) {
          const wy_status validate = ValidateStringValue(ctx, args[0], "component.invoke");
          if (validate != WY_OK) {
            return validate;
          }
          try {
            MenuItemRecord record;
            record.label.assign(args[0].str.data == nullptr ? "" : args[0].str.data,
                                args[0].str.len);
            lookup.data->menu_items.push_back(std::move(record));
          } catch (...) {
            return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "menu item allocation failed", 1,
                        "component.invoke");
          }
        } else if (action == WY_ACTION_REMOVE_ITEM) {
          int64_t index = 0;
          if (!IntegerValue(args[0], &index) || index < 0 ||
              static_cast<size_t>(index) >= lookup.data->menu_items.size()) {
            return WY_ERR_INVALID_ARGUMENT;
          }
          lookup.data->menu_items.erase(lookup.data->menu_items.begin() + index);
        } else if (action == WY_ACTION_CLEAR_ITEMS) {
          lookup.data->menu_items.clear();
        } else if (action == WY_ACTION_SET_ITEM_COUNT) {
          int64_t count = 0;
          if (!IntegerValue(args[0], &count) || count < 0 || count > 1024) {
            return WY_ERR_INVALID_ARGUMENT;
          }
          try {
            lookup.data->menu_items.resize(static_cast<size_t>(count));
          } catch (...) {
            return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "menu item allocation failed", 1,
                        "component.invoke");
          }
        } else {
          int64_t index = 0;
          if (!IntegerValue(args[0], &index) || index < 0) {
            return WY_ERR_INVALID_ARGUMENT;
          }
          const wy_status validate = ValidateStringValue(ctx, args[1], "component.invoke");
          if (validate != WY_OK) {
            return validate;
          }
          try {
            if (static_cast<size_t>(index) >= lookup.data->menu_items.size()) {
              lookup.data->menu_items.resize(static_cast<size_t>(index) + 1);
            }
            lookup.data->menu_items[static_cast<size_t>(index)].label.assign(
                args[1].str.data == nullptr ? "" : args[1].str.data, args[1].str.len);
          } catch (...) {
            return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "menu item allocation failed", 1,
                        "component.invoke");
          }
        }
        wenyi::RefreshContextMenu(ctx, component);
        wenyi::ApplyStateStyle(ctx, component, *lookup.data);
        wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_DATA_CHANGED, nullptr, nullptr,
                                      nullptr, 0, 0);
        return WY_OK;
      }
      if (action == WY_ACTION_APPEND_ITEM) {
        const wy_status validate = ValidateStringValue(ctx, args[0], "component.invoke");
        if (validate != WY_OK) {
          return validate;
        }
        try {
          lookup.data->items.emplace_back(args[0].str.data == nullptr ? "" : args[0].str.data,
                                          args[0].str.len);
        } catch (...) {
          return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "list item allocation failed", 1,
                      "component.invoke");
        }
      } else if (action == WY_ACTION_REMOVE_ITEM) {
        int64_t index = 0;
        if (!IntegerValue(args[0], &index) || index < 0 ||
            static_cast<size_t>(index) >= lookup.data->items.size()) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        lookup.data->items.erase(lookup.data->items.begin() + index);
      } else if (action == WY_ACTION_CLEAR_ITEMS) {
        lookup.data->items.clear();
      } else if (action == WY_ACTION_SET_ITEM_COUNT) {
        int64_t count = 0;
        if (!IntegerValue(args[0], &count) || count < 0 || count > 1000000) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        try {
          lookup.data->items.resize(static_cast<size_t>(count));
        } catch (...) {
          return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "list item allocation failed", 1,
                      "component.invoke");
        }
      } else {
        int64_t index = 0;
        if (!IntegerValue(args[0], &index) || index < 0) {
          return WY_ERR_INVALID_ARGUMENT;
        }
        const wy_status validate = ValidateStringValue(ctx, args[1], "component.invoke");
        if (validate != WY_OK) {
          return validate;
        }
        try {
          if (static_cast<size_t>(index) >= lookup.data->items.size()) {
            lookup.data->items.resize(static_cast<size_t>(index) + 1);
          }
          lookup.data->items[static_cast<size_t>(index)].assign(
              args[1].str.data == nullptr ? "" : args[1].str.data, args[1].str.len);
        } catch (...) {
          return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "list item allocation failed", 1,
                      "component.invoke");
        }
      }
      RefreshList(lookup);
      wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_DATA_CHANGED, nullptr, nullptr,
                                    nullptr, 0, 0);
      return WY_OK;
    }
    case WY_ACTION_OPEN:
    case WY_ACTION_CLOSE:
    case WY_ACTION_SHOW:
    case WY_ACTION_HIDE: {
      if (lookup.type == WY_TYPE_CONTEXT_MENU) {
        const bool open = action == WY_ACTION_OPEN || action == WY_ACTION_SHOW;
        if (open) {
          const wy_node return_focus =
              ctx != nullptr && ctx->focused != component ? ctx->focused : 0;
          if (!wenyi::OpenContextMenuAt(ctx, component, lookup.data->menu_x, lookup.data->menu_y,
                                        return_focus)) {
            return Fail(ctx, WY_ERR_INVALID_STATE, "context menu could not open", 24,
                        "component.invoke");
          }
        } else {
          (void)wenyi::OverlayRequestClose(ctx, component, WY_OVERLAY_DISMISS_REASON_PROGRAMMATIC,
                                           wenyi::kOverlayCloseEventNone, true, true);
        }
        return WY_OK;
      }
      if (lookup.type != WY_TYPE_TOOLTIP && lookup.type != WY_TYPE_MODAL &&
          lookup.type != WY_TYPE_NOTIFICATION && lookup.type != WY_TYPE_POPUP) {
        return WY_ERR_UNSUPPORTED;
      }
      SetOpenState(lookup, action == WY_ACTION_OPEN || action == WY_ACTION_SHOW);
      return WY_OK;
    }
    case WY_ACTION_CONFIRM:
    case WY_ACTION_CANCEL: {
      if (lookup.type != WY_TYPE_MODAL) {
        return WY_ERR_UNSUPPORTED;
      }
      lookup.data->last_accepted = action == WY_ACTION_CONFIRM;
      wenyi::DispatchComponentEvent(
          ctx, component, action == WY_ACTION_CONFIRM ? WY_EVENT_CONFIRMED : WY_EVENT_CANCELED,
          nullptr, nullptr, nullptr, 0, 0);
      (void)wenyi::OverlayRequestClose(ctx, component, WY_OVERLAY_DISMISS_REASON_PROGRAMMATIC,
                                       wenyi::kOverlayCloseEventNone, false, true);
      return WY_OK;
    }
    case WY_ACTION_DISMISS: {
      if (lookup.type != WY_TYPE_CONTEXT_MENU && lookup.type != WY_TYPE_NOTIFICATION &&
          lookup.type != WY_TYPE_MODAL && lookup.type != WY_TYPE_TOOLTIP &&
          lookup.type != WY_TYPE_POPUP) {
        return WY_ERR_UNSUPPORTED;
      }
      (void)wenyi::OverlayRequestClose(ctx, component, WY_OVERLAY_DISMISS_REASON_PROGRAMMATIC,
                                       wenyi::kOverlayCloseEventDismissed, true, true);
      return WY_OK;
    }
    case WY_ACTION_DISMISS_REASON: {
      if (lookup.type != WY_TYPE_CONTEXT_MENU && lookup.type != WY_TYPE_NOTIFICATION &&
          lookup.type != WY_TYPE_MODAL && lookup.type != WY_TYPE_TOOLTIP &&
          lookup.type != WY_TYPE_POPUP) {
        return WY_ERR_UNSUPPORTED;
      }
      int64_t reason = 0;
      if (argc != 1 || !IntegerValue(args[0], &reason) ||
          reason < WY_OVERLAY_DISMISS_REASON_PROGRAMMATIC ||
          reason > WY_OVERLAY_DISMISS_REASON_FOCUS_LOSS) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT,
                    "dismiss reason must be a public overlay reason (1..5)", 39,
                    "component.invoke");
      }
      (void)wenyi::OverlayRequestClose(ctx, component, static_cast<uint32_t>(reason),
                                       wenyi::kOverlayCloseEventDismissed, true, true);
      return WY_OK;
    }
    case WY_ACTION_TICK:
    case WY_ACTION_ADVANCE: {
      if (lookup.type == WY_TYPE_INPUT || lookup.type == WY_TYPE_TEXT_AREA) {
        RefreshInputMetrics(lookup);
        return WY_OK;
      }
      if (lookup.type != WY_TYPE_TOOLTIP && lookup.type != WY_TYPE_MODAL &&
          lookup.type != WY_TYPE_NOTIFICATION && lookup.type != WY_TYPE_SPINNER &&
          lookup.type != WY_TYPE_PROGRESS_BAR) {
        return WY_ERR_UNSUPPORTED;
      }
      double delta_ms = 16.0;
      if (argc != 0) {
        if (!NumericValue(args[0], &delta_ms) || !std::isfinite(delta_ms) || delta_ms < 0.0) {
          return WY_ERR_INVALID_ARGUMENT;
        }
      }
      if (lookup.type == WY_TYPE_PROGRESS_BAR) {
        if (lookup.data->indeterminate) {
          const double previous_phase = ProgressIndeterminatePhase(lookup.data->tick_accum_ms);
          lookup.data->tick_accum_ms += delta_ms;
          const double phase = ProgressIndeterminatePhase(lookup.data->tick_accum_ms);
          UpdateFeedbackVisuals(lookup);
          if (phase != previous_phase) {
            wy_value payload = MakeF64(phase);
            wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_VALUE_CHANGED, &payload, nullptr,
                                          nullptr, 0, 0);
          }
        }
        return WY_OK;
      }
      if (lookup.type == WY_TYPE_SPINNER) {
        lookup.data->tick_accum_ms += delta_ms;
        lookup.data->progress = std::fmod(lookup.data->tick_accum_ms * 0.008, 1.0);
        if (lookup.data->progress < 0.0) {
          lookup.data->progress += 1.0;
        }
        UpdateFeedbackVisuals(lookup);
        wy_value payload = MakeF64(lookup.data->progress);
        wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_VALUE_CHANGED, &payload, nullptr,
                                      nullptr, 0, 0);
        return WY_OK;
      }
      if (lookup.type == WY_TYPE_TOOLTIP) {
        if (!lookup.data->open && lookup.data->delay_ms > 0) {
          lookup.data->tick_accum_ms += delta_ms;
          if (lookup.data->tick_accum_ms >= static_cast<double>(lookup.data->delay_ms)) {
            SetOpenState(lookup, true);
          }
        }
        return WY_OK;
      }
      if (lookup.type == WY_TYPE_NOTIFICATION) {
        if (lookup.data->open && lookup.data->duration_ms > 0) {
          lookup.data->remaining_ms -= static_cast<int64_t>(delta_ms);
          if (lookup.data->remaining_ms <= 0) {
            lookup.data->remaining_ms = 0;
            if (!lookup.data->auto_dismiss_requested) {
              // One timeout dismiss request per open cycle; a veto does not
              // re-request on every subsequent tick.
              lookup.data->auto_dismiss_requested = true;
              (void)wenyi::OverlayRequestClose(ctx, component,
                                               WY_OVERLAY_DISMISS_REASON_PROGRAMMATIC,
                                               wenyi::kOverlayCloseEventDismissed, true, true);
            }
          }
        }
        return WY_OK;
      }
      /* Modal tick is a valid contract call; a modal has no timer field. */
      return WY_OK;
    }
    case WY_ACTION_CLEAR: {
      if (lookup.type == WY_TYPE_INPUT || lookup.type == WY_TYPE_TEXT_AREA) {
        PushEditSnapshot(lookup);
        lookup.data->text.clear();
        lookup.data->caret = 0;
        lookup.data->selection_start = 0;
        lookup.data->selection_end = 0;
        lookup.data->composition_start = 0;
        lookup.data->composition_end = 0;
        lookup.data->composition_text.clear();
        lookup.data->ime_active = false;
        lookup.data->text_reveal_caret = true;
        UpdateDisplay(lookup);
        RefreshInputMetrics(lookup);
        return WY_OK;
      }
      if (lookup.type == WY_TYPE_BADGE) {
        lookup.data->text.clear();
        lookup.data->count = 0;
        UpdateFeedbackVisuals(lookup);
        return WY_OK;
      }
      if (lookup.type == WY_TYPE_NOTIFICATION) {
        lookup.data->remaining_ms = 0;
        lookup.data->tick_accum_ms = 0.0;
        lookup.data->queue_count = 0;
        SetOpenState(lookup, false);
        return WY_OK;
      }
      return WY_ERR_UNSUPPORTED;
    }
    case WY_ACTION_SUBMIT: {
      if (lookup.type != WY_TYPE_INPUT && lookup.type != WY_TYPE_TEXT_AREA) {
        return WY_ERR_UNSUPPORTED;
      }
      wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_SUBMITTED, nullptr, nullptr, nullptr,
                                    0, 0);
      return WY_OK;
    }
    case WY_ACTION_COMMIT_TEXT: {
      if (lookup.type != WY_TYPE_INPUT && lookup.type != WY_TYPE_TEXT_AREA) {
        return WY_ERR_UNSUPPORTED;
      }
      const wy_status validate = ValidateStringValue(ctx, args[0], "component.invoke");
      if (validate != WY_OK) {
        return validate;
      }
      if (lookup.data->read_only) {
        return Fail(ctx, WY_ERR_READ_ONLY, "input is read-only", 64, "component.invoke");
      }
      std::string committed;
      try {
        committed = NormalizeCommittedEditorText(
            lookup.type, lookup.data->multiline,
            std::string_view(args[0].str.data == nullptr ? "" : args[0].str.data, args[0].str.len));
      } catch (...) {
        return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "text allocation failed", 1, "component.invoke");
      }
      if (committed.empty() && args[0].str.len != 0) {
        // The payload consisted only of line breaks removed by single-line
        // filtering; leave selection/caret/undo untouched.
        return WY_OK;
      }
      PushEditSnapshot(lookup);
      if (lookup.data->max_length > 0) {
        const size_t available = static_cast<size_t>(lookup.data->max_length);
        if (lookup.data->text.size() >= available) {
          committed.clear();
        } else if (lookup.data->text.size() + committed.size() > available) {
          committed.resize(available - lookup.data->text.size());
          while (!committed.empty() &&
                 (static_cast<unsigned char>(committed.back()) & 0xC0u) == 0x80u) {
            committed.pop_back();
          }
        }
      }
      try {
        const size_t start = static_cast<size_t>(lookup.data->selection_start);
        const size_t end = static_cast<size_t>(lookup.data->selection_end);
        lookup.data->text.replace(start, end - start, committed);
      } catch (...) {
        return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "text allocation failed", 1, "component.invoke");
      }
      lookup.data->caret = static_cast<int32_t>(static_cast<size_t>(lookup.data->selection_start) +
                                                committed.size());
      lookup.data->selection_start = lookup.data->caret;
      lookup.data->selection_end = lookup.data->caret;
      lookup.data->composition_start = lookup.data->caret;
      lookup.data->composition_end = lookup.data->caret;
      // Committed input replaces any live composition; the platform may deliver
      // the text before it clears the composition event.
      lookup.data->composition_text.clear();
      lookup.data->ime_active = false;
      lookup.data->text_reveal_caret = true;
      ClampInputOffsets(lookup);
      UpdateDisplay(lookup);
      RefreshInputMetrics(lookup);
      wenyi::DispatchComponentEvent(ctx, component, WY_COMPONENT_EVENT_TEXT_INPUT, nullptr,
                                    &committed, nullptr, 0, 0);
      return WY_OK;
    }
    case WY_ACTION_SET_SELECTION:
    case WY_ACTION_SET_CARET: {
      if (lookup.type != WY_TYPE_INPUT && lookup.type != WY_TYPE_TEXT_AREA &&
          lookup.type != WY_TYPE_TEXT) {
        return WY_ERR_UNSUPPORTED;
      }
      if (lookup.type == WY_TYPE_TEXT && !lookup.data->selectable) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "text is not selectable", 65, "component.invoke");
      }
      int64_t first = 0;
      int64_t second = 0;
      if (!IntegerValue(args[0], &first)) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      second = first;
      if (action == WY_ACTION_SET_SELECTION && !IntegerValue(args[1], &second)) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      lookup.data->caret = action == WY_ACTION_SET_CARET
                               ? ClampOffset(first, lookup.data->text.size())
                               : ClampOffset(second, lookup.data->text.size());
      lookup.data->selection_start = ClampOffset(first, lookup.data->text.size());
      lookup.data->selection_end = ClampOffset(second, lookup.data->text.size());
      lookup.data->text_reveal_caret = true;
      ClampInputOffsets(lookup);
      UpdateDisplay(lookup);
      RefreshInputMetrics(lookup);
      wenyi::MarkPaintDirty(ctx, component);
      if (action == WY_ACTION_SET_SELECTION) {
        wy_value payload = MakeI64(lookup.data->selection_start);
        wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_SELECTION_CHANGED, &payload, nullptr,
                                      nullptr, 0, 0);
      }
      return WY_OK;
    }
    case WY_ACTION_COMPOSITE_SET_ACTIVE:
    case WY_ACTION_COMPOSITE_HOME:
    case WY_ACTION_COMPOSITE_END:
    case WY_ACTION_COMPOSITE_PAGE_UP:
    case WY_ACTION_COMPOSITE_PAGE_DOWN:
    case WY_ACTION_COMPOSITE_TYPEAHEAD:
    case WY_ACTION_COMPOSITE_SELECT:
    case WY_ACTION_COMPOSITE_SELECT_ALL: {
      if (lookup.type != WY_TYPE_FOCUS_SCOPE) {
        return WY_ERR_UNSUPPORTED;
      }
      const wy_status composite_status =
          wenyi::CompositeInvokeAction(ctx, component, action, args, argc);
      if (composite_status == WY_ERR_INVALID_ARGUMENT) {
        return Fail(ctx, composite_status, "composite action argument is invalid", 89,
                    "component.invoke");
      }
      if (composite_status == WY_ERR_INVALID_STATE) {
        return Fail(ctx, composite_status, "composite item is disabled or hidden", 90,
                    "component.invoke");
      }
      if (composite_status == WY_ERR_UNSUPPORTED) {
        return Fail(ctx, composite_status, "composite selection is disabled", 91,
                    "component.invoke");
      }
      return composite_status;
    }
    case WY_ACTION_CLEAR_SELECTION: {
      if (lookup.type != WY_TYPE_FOCUS_SCOPE) {
        return WY_ERR_UNSUPPORTED;
      }
      return wenyi::CompositeInvokeAction(ctx, component, action, args, argc);
    }
    case WY_ACTION_PRESENCE_SHOW:
    case WY_ACTION_PRESENCE_HIDE: {
      if (lookup.type == 0) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "presence is supported on components only", 94,
                    "component.invoke");
      }
      if (lookup.data == nullptr) {
        return Fail(ctx, WY_ERR_INVALID_STATE, "component has no state", 24, "component.invoke");
      }
      const wy_status presence_status =
          wenyi::PresenceInvokeAction(ctx, component, *lookup.data, action);
      if (presence_status == WY_ERR_OUT_OF_MEMORY) {
        return presence_status;
      }
      if (presence_status != WY_OK) {
        return Fail(ctx, presence_status, "presence action is unavailable", 94, "component.invoke");
      }
      return WY_OK;
    }
    case WY_ACTION_SLOT_ATTACH:
    case WY_ACTION_SLOT_DETACH:
    case WY_ACTION_SLOT_CLEAR: {
      return SlotInvokeAction(lookup, action, args, argc);
    }
    case WY_ACTION_FOCUS_FIRST:
    case WY_ACTION_FOCUS_LAST:
    case WY_ACTION_FOCUS_NEXT:
    case WY_ACTION_FOCUS_PREV: {
      if (lookup.type != WY_TYPE_FOCUS_SCOPE && lookup.type != WY_TYPE_MODAL &&
          lookup.type != WY_TYPE_CONTAINER && lookup.type != WY_TYPE_POPUP) {
        return WY_ERR_UNSUPPORTED;
      }
      FocusScopeAction(lookup, action);
      return WY_OK;
    }
    case WY_ACTION_CLEAR_FOCUSABLES: {
      if (lookup.type != WY_TYPE_FOCUS_SCOPE && lookup.type != WY_TYPE_MODAL &&
          lookup.type != WY_TYPE_CONTAINER && lookup.type != WY_TYPE_POPUP) {
        return WY_ERR_UNSUPPORTED;
      }
      if (lookup.type != WY_TYPE_FOCUS_SCOPE) {
        lookup.data->focusables.clear();
        return WY_OK;
      }
      const wy_status prepared = wenyi::CompositePrepareCandidateChange(ctx, component);
      if (prepared != WY_OK) {
        return prepared;
      }
      std::vector<wy_node> saved_focusables;
      try {
        saved_focusables = lookup.data->focusables;
      } catch (...) {
        return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "out of memory clearing focusables", 1,
                    "component.invoke");
      }
      lookup.data->focusables.clear();
      const wy_status reconciled = wenyi::CompositeReconcileCandidates(ctx, component);
      if (reconciled != WY_OK) {
        lookup.data->focusables.swap(saved_focusables);
        return reconciled;
      }
      return WY_OK;
    }
    case WY_ACTION_ADD_FOCUSABLE:
    case WY_ACTION_REMOVE_FOCUSABLE: {
      if (lookup.type != WY_TYPE_FOCUS_SCOPE && lookup.type != WY_TYPE_MODAL &&
          lookup.type != WY_TYPE_CONTAINER && lookup.type != WY_TYPE_POPUP) {
        return WY_ERR_UNSUPPORTED;
      }
      if (args[0].kind != WY_VALUE_HANDLE) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      const wy_component handle = args[0].handle;
      if (wenyi::FindNode(ctx, handle) == nullptr || !wenyi::IsDescendant(ctx, component, handle)) {
        return WY_ERR_INVALID_HANDLE;
      }
      auto& focusables = lookup.data->focusables;
      if (action == WY_ACTION_ADD_FOCUSABLE) {
        if (std::find(focusables.begin(), focusables.end(), handle) == focusables.end()) {
          const wy_status prepared = lookup.type == WY_TYPE_FOCUS_SCOPE
                                         ? wenyi::CompositePrepareCandidateChange(ctx, component)
                                         : WY_OK;
          if (prepared != WY_OK) {
            return prepared;
          }
          try {
            focusables.push_back(handle);
          } catch (...) {
            return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "out of memory adding focusable", 1,
                        "component.invoke");
          }
          if (lookup.type == WY_TYPE_FOCUS_SCOPE) {
            const wy_status reconciled = wenyi::CompositeReconcileCandidates(ctx, component);
            if (reconciled != WY_OK) {
              focusables.pop_back();
              return reconciled;
            }
          }
        }
      } else {
        const auto found = std::find(focusables.begin(), focusables.end(), handle);
        if (found != focusables.end()) {
          const wy_status prepared = lookup.type == WY_TYPE_FOCUS_SCOPE
                                         ? wenyi::CompositePrepareCandidateChange(ctx, component)
                                         : WY_OK;
          if (prepared != WY_OK) {
            return prepared;
          }
          const size_t removed_index = static_cast<size_t>(found - focusables.begin());
          focusables.erase(found);
          if (lookup.type == WY_TYPE_FOCUS_SCOPE) {
            const wy_status reconciled = wenyi::CompositeReconcileCandidates(ctx, component);
            if (reconciled != WY_OK) {
              focusables.insert(focusables.begin() + static_cast<ptrdiff_t>(removed_index), handle);
              return reconciled;
            }
          }
        }
      }
      return WY_OK;
    }
    case WY_ACTION_ACTIVATE_SCOPE:
    case WY_ACTION_DEACTIVATE_SCOPE: {
      if (lookup.type != WY_TYPE_FOCUS_SCOPE && lookup.type != WY_TYPE_CONTAINER) {
        return WY_ERR_UNSUPPORTED;
      }
      lookup.data->active = action == WY_ACTION_ACTIVATE_SCOPE;
      if (lookup.data->active) {
        lookup.data->focus_trap = true;
      } else if (lookup.data->return_focus != 0 &&
                 wenyi::FindNode(ctx, lookup.data->return_focus) != nullptr) {
        lookup.data->focus_trap = false;
        FocusComponent(ctx, lookup.data->return_focus);
      } else {
        lookup.data->focus_trap = false;
      }
      wenyi::ApplyStateStyle(ctx, component, *lookup.data);
      wenyi::A11yNotifyStructure(ctx, component);
      return WY_OK;
    }
    case WY_ACTION_COPY: {
      if (lookup.type == WY_TYPE_TEXT) {
        if (!lookup.data->selectable) {
          return WY_ERR_UNSUPPORTED;
        }
        return CopySelection(lookup, false);
      }
      if (lookup.type != WY_TYPE_INPUT && lookup.type != WY_TYPE_TEXT_AREA) {
        return WY_ERR_UNSUPPORTED;
      }
      return CopySelection(lookup, false);
    }
    case WY_ACTION_CUT: {
      if (lookup.type != WY_TYPE_INPUT && lookup.type != WY_TYPE_TEXT_AREA) {
        return WY_ERR_UNSUPPORTED;
      }
      if (lookup.data->read_only) {
        return WY_ERR_READ_ONLY;
      }
      return CopySelection(lookup, true);
    }
    case WY_ACTION_PASTE: {
      if (lookup.type != WY_TYPE_INPUT && lookup.type != WY_TYPE_TEXT_AREA) {
        return WY_ERR_UNSUPPORTED;
      }
      return PasteClipboard(lookup);
    }
    case WY_ACTION_UNDO:
    case WY_ACTION_REDO: {
      if (lookup.type != WY_TYPE_INPUT && lookup.type != WY_TYPE_TEXT_AREA) {
        return WY_ERR_UNSUPPORTED;
      }
      if (action == WY_ACTION_UNDO && lookup.data->undo_stack.empty()) {
        return WY_ERR_NOT_FOUND;
      }
      if (action == WY_ACTION_REDO && lookup.data->redo_stack.empty()) {
        return WY_ERR_NOT_FOUND;
      }
      RestoreEditSnapshot(lookup, action == WY_ACTION_UNDO);
      return WY_OK;
    }
    case WY_ACTION_BEGIN_EDIT:
    case WY_ACTION_END_EDIT: {
      if (lookup.type != WY_TYPE_INPUT && lookup.type != WY_TYPE_TEXT_AREA) {
        return WY_ERR_UNSUPPORTED;
      }
      lookup.data->editing = action == WY_ACTION_BEGIN_EDIT;
      if (lookup.data->editing) {
        FocusComponent(ctx, component);
        lookup.data->text_reveal_caret = true;
        RefreshInputMetrics(lookup);
      } else {
        lookup.data->composition_start = lookup.data->caret;
        lookup.data->composition_end = lookup.data->caret;
        lookup.data->composition_text.clear();
        lookup.data->ime_active = false;
        UpdateDisplay(lookup);
        RefreshInputMetrics(lookup);
      }
      return WY_OK;
    }
    default:
      return Fail(ctx, WY_ERR_UNSUPPORTED, "action is not implemented for this type", 65,
                  "component.invoke");
  }
} catch (...) {
  return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "component action allocation failed", 1,
              "component.invoke");
}

wy_status WY_CALL wy_component_query(wy_context* ctx, wy_component component, uint32_t query,
                                     const wy_value* args, uint32_t argc, wy_query_fn fn,
                                     void* user) {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.query", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (fn == nullptr) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "query callback is null", 66, "component.query");
  }
  if (argc > 16 || (args == nullptr && argc != 0)) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "query argument batch is invalid", 67,
                "component.query");
  }
  if ((query == WY_QUERY_COMPOSITE_STATE || query == WY_QUERY_COMPOSITE_ITEM) &&
      lookup.type != WY_TYPE_FOCUS_SCOPE) {
    return Fail(ctx, WY_ERR_UNSUPPORTED, "query is not supported on this component type", 69,
                "component.query");
  }
  bool member = false;
  for (const auto& entry : wenyi::component_registry::kTypeQueries) {
    if (entry.owner == ContractOwner(lookup.type) && entry.id == query) {
      member = true;
      break;
    }
  }
  if (!member) {
    return Fail(ctx, WY_ERR_NOT_FOUND, "query is not in this type contract", 68, "component.query");
  }

  auto make_item = [&](uint32_t query_id) {
    wy_query_item item = {};
    item.struct_size = WY_QUERY_ITEM_MIN_SIZE;
    item.query_id = query_id;
    item.value.struct_size = WY_VALUE_MIN_SIZE;
    item.value.kind = WY_VALUE_NONE;
    return item;
  };
  auto invoke = [&](wy_query_item* item, bool* out_stopped = nullptr) -> wy_status {
    if (out_stopped != nullptr) {
      *out_stopped = false;
    }
    const int32_t decision = fn(user, item);
    if (decision == WY_QUERY_STOP) {
      if (out_stopped != nullptr) {
        *out_stopped = true;
      }
      return WY_OK;
    }
    if (decision < 0) {
      return decision;
    }
    return WY_OK;
  };

  if (lookup.data != nullptr && lookup.data->extension_ops != nullptr &&
      lookup.data->extension_ops->query != nullptr) {
    wy_status extension_status = WY_OK;
    if (lookup.data->extension_ops->query(lookup.ctx, lookup.id, *lookup.data, query, args, argc,
                                          fn, user, &extension_status)) {
      return extension_status;
    }
  }

  switch (query) {
    case WY_QUERY_INFO: {
      wy_component_info info = {};
      info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
      const wy_status built = BuildInfo(lookup, &info, "component.query");
      if (built != WY_OK) {
        return built;
      }
      wy_query_item item = make_item(query);
      item.data = &info;
      item.data_size = sizeof(info);
      return invoke(&item);
    }
    case WY_QUERY_LAYOUT:
    case WY_QUERY_BOUNDS: {
      wy_query_item item = make_item(query);
      item.value = MakeRect(lookup.node->layout, WY_VALUE_FLAG_READ_ONLY);
      return invoke(&item);
    }
    case WY_QUERY_STATE: {
      wy_query_item item = make_item(query);
      uint32_t state = 0;
      if (lookup.node->enabled) state |= WY_COMPONENT_STATE_ENABLED;
      if (lookup.node->visible) state |= WY_COMPONENT_STATE_VISIBLE;
      if (lookup.node->focused) state |= WY_COMPONENT_STATE_FOCUSED;
      if (lookup.node->focused && lookup.data != nullptr && lookup.data->focus_visible) {
        state |= WY_COMPONENT_STATE_FOCUS_VISIBLE;
      }
      if (lookup.data != nullptr && lookup.data->hovered) state |= WY_COMPONENT_STATE_HOVERED;
      if (lookup.data != nullptr && lookup.data->pressed) state |= WY_COMPONENT_STATE_PRESSED;
      if (lookup.data != nullptr && lookup.data->checked) state |= WY_COMPONENT_STATE_CHECKED;
      if (lookup.data != nullptr && lookup.data->selected) state |= WY_COMPONENT_STATE_SELECTED;
      if (lookup.data != nullptr && lookup.data->open) state |= WY_COMPONENT_STATE_OPEN;
      if (lookup.data != nullptr && lookup.data->active) state |= WY_COMPONENT_STATE_ACTIVE;
      if (lookup.data != nullptr && lookup.data->read_only) state |= WY_COMPONENT_STATE_READ_ONLY;
      if (lookup.data != nullptr && lookup.data->secure) state |= WY_COMPONENT_STATE_SECURE;
      item.value = MakeU64(state);
      return invoke(&item);
    }
    case WY_QUERY_CHILDREN: {
      const uint32_t count = static_cast<uint32_t>(lookup.node->children.size());
      for (uint32_t index = 0; index < count; ++index) {
        wy_query_item item = make_item(query);
        item.index = index;
        item.count = count;
        item.value = MakeHandle(lookup.node->children[index]);
        bool stopped = false;
        const wy_status delivered = invoke(&item, &stopped);
        if (delivered != WY_OK) {
          return delivered;
        }
        if (stopped) {
          return WY_OK;
        }
      }
      return WY_OK;
    }
    case WY_QUERY_SLOTS: {
      const uint32_t count =
          lookup.data == nullptr ? 0u : static_cast<uint32_t>(lookup.data->slots.size());
      for (uint32_t index = 0; index < count; ++index) {
        const wenyi::ComponentSlotRecord& record = lookup.data->slots[index];
        wy_slot slot = {};
        slot.struct_size = WY_SLOT_MIN_SIZE;
        slot.slot_id = record.slot_id;
        slot.child = record.child;
        slot.name.len = static_cast<uint32_t>(record.name.size());
        slot.name.flags = WY_STR_BORROWED;
        slot.name.data = record.name.data();
        wy_query_item item = make_item(query);
        item.index = index;
        item.count = count;
        item.value = MakeHandle(record.child);
        item.data = &slot;
        item.data_size = sizeof(slot);
        bool stopped = false;
        const wy_status delivered = invoke(&item, &stopped);
        if (delivered != WY_OK) {
          return delivered;
        }
        if (stopped) {
          return WY_OK;
        }
      }
      return WY_OK;
    }
    case WY_QUERY_PARENT: {
      wy_query_item item = make_item(query);
      item.value = MakeHandle(lookup.node->parent);
      return invoke(&item);
    }
    case WY_QUERY_A11Y: {
      wy_a11y_info info = {};
      info.struct_size = sizeof(info);
      info.role = lookup.node->a11y_role;
      info.flags = lookup.node->a11y_flags;
      info.name = lookup.node->A11yName().c_str();
      info.description = lookup.node->A11yDescription().c_str();
      info.value_now = lookup.node->a11y_value_now;
      info.input_scope = lookup.node->a11y_input_scope;
      wy_query_item item = make_item(query);
      item.data = &info;
      item.data_size = sizeof(info);
      return invoke(&item);
    }
    case WY_QUERY_A11Y_RELATIONS: {
      wy_a11y_relations relations = {};
      wenyi::FillA11yRelations(ctx, lookup.id, lookup.data, &relations);
      wy_query_item item = make_item(query);
      item.data = &relations;
      item.data_size = sizeof(relations);
      return invoke(&item);
    }
    case WY_QUERY_COMPUTED_STYLE:
    case WY_QUERY_STYLE: {
      wy_query_item item = make_item(query);
      item.data = &lookup.node->style;
      item.data_size = sizeof(wy_style);
      return invoke(&item);
    }
    case WY_QUERY_STYLE_STATE: {
      wy_query_item item = make_item(query);
      item.value = MakeI64(lookup.data == nullptr ? 0 : lookup.data->applied_style_state);
      return invoke(&item);
    }
    case WY_QUERY_TEXT_METRICS: {
      const Node* text_node = TextNodeFor(lookup);
      if (text_node == nullptr) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "text metrics need a text component", 69,
                    "component.query");
      }
      wy_query_item item = make_item(query);
      item.value = MakeRect(text_node->layout);
      return invoke(&item);
    }
    case WY_QUERY_TEXT_CARET_AT:
    case WY_QUERY_TEXT_OFFSET_AT:
    case WY_QUERY_CARET_RECT: {
      if (lookup.type != WY_TYPE_INPUT && lookup.type != WY_TYPE_TEXT_AREA &&
          lookup.type != WY_TYPE_TEXT) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "text query needs a text component", 69,
                    "component.query");
      }
      const std::string& content =
          lookup.type == WY_TYPE_TEXT ? lookup.node->text : lookup.data->text;
      // The painted text box owns the text origin and wrap width. Falling back
      // to the host border box would offset every caret by the padding.
      const wenyi::InputTextBox box =
          lookup.type == WY_TYPE_TEXT ? wenyi::InputTextBox{}
                                      : wenyi::ResolveInputTextBox(ctx, *lookup.node, *lookup.data);
      const wy_rect text_content =
          lookup.type == WY_TYPE_TEXT ? wenyi::TextContentViewport(*lookup.node) : wy_rect{};
      const wy_text_style node_text_style = wenyi::ToPublicTextStyle(*lookup.node);
      const wy_text_style* text_style = box.valid ? &box.style : &node_text_style;
      const float origin_x = box.valid ? box.origin.x : text_content.x;
      const float origin_y = box.valid ? box.origin.y : text_content.y;
      const float max_width = box.valid ? box.width : text_content.w;
      const int32_t wrap = text_style->wrap;
      const Node* geometry_node =
          box.valid && box.text_node != nullptr ? box.text_node : lookup.node;
      const wenyi::Affine2D geometry_transform =
          wenyi::AccumulatedSceneTransform(ctx, *geometry_node);
      wy_query_item item = make_item(query);
      if (query == WY_QUERY_TEXT_OFFSET_AT) {
        if (argc == 0 || args[0].kind != WY_VALUE_RECT) {
          return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "text_offset_at needs a rect point", 82,
                      "component.query");
        }
        float local_x = 0.0f;
        float local_y = 0.0f;
        if (!wenyi::MapScenePointToNodeLayout(ctx, *geometry_node, args[0].rect.x, args[0].rect.y,
                                              &local_x, &local_y)) {
          return Fail(ctx, WY_ERR_INVALID_STATE, "text point cannot be mapped through transform",
                      66, "component.query");
        }
        int32_t offset = 0;
        const wy_status caret_status = wy_text_offset_at(
            ctx, content.data(), static_cast<uint32_t>(content.size()), text_style, max_width, wrap,
            local_x - origin_x, local_y - origin_y, &offset);
        if (caret_status != WY_OK) {
          return caret_status;
        }
        item.value = MakeI64(offset);
        return invoke(&item);
      }
      int64_t requested = lookup.data != nullptr ? lookup.data->caret : 0;
      if (argc != 0 && !IntegerValue(args[0], &requested)) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "caret query expects an integer offset", 82,
                    "component.query");
      }
      const int32_t offset = ClampOffset(requested, content.size());
      if (query == WY_QUERY_TEXT_CARET_AT) {
        item.value = MakeI64(offset);
        return invoke(&item);
      }
      wy_text_caret caret = {};
      caret.struct_size = sizeof(caret);
      const wy_status caret_status =
          wy_text_caret_at(ctx, content.data(), static_cast<uint32_t>(content.size()), text_style,
                           max_width, wrap, offset, &caret);
      if (caret_status != WY_OK) {
        return caret_status;
      }
      const float caret_top = box.valid ? wenyi::InputCaretTopOffset(box.style) : 0.0f;
      const float caret_height = box.valid ? wenyi::InputCaretBarHeight(box.style) : caret.height;
      item.value = MakeRect(
          wenyi::TransformSceneRect(
              geometry_transform,
              wy_rect{origin_x + caret.x, origin_y + caret.y + caret_top, 1.0f, caret_height}),
          WY_VALUE_FLAG_READ_ONLY);
      return invoke(&item);
    }
    case WY_QUERY_SELECTION_RECTS: {
      const bool text_component = lookup.type == WY_TYPE_TEXT;
      if (lookup.type != WY_TYPE_INPUT && lookup.type != WY_TYPE_TEXT_AREA && !text_component) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "selection query needs a text component", 69,
                    "component.query");
      }
      if (text_component && !lookup.data->selectable) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "text is not selectable", 69, "component.query");
      }
      const std::string& content = lookup.data->text;
      wy_text_style text_component_style = {};
      const wenyi::InputTextBox box =
          text_component ? wenyi::InputTextBox{}
                         : wenyi::ResolveInputTextBox(ctx, *lookup.node, *lookup.data);
      text_component_style = wenyi::ToPublicTextStyle(*lookup.node);
      const wy_text_style* text_style = box.valid ? &box.style : &text_component_style;
      if (text_component) {
        if (text_component_style.size <= 0.0f) {
          text_component_style.size = 16.0f;
        }
        text_style = &text_component_style;
      }
      const wy_rect text_content =
          text_component ? wenyi::TextContentViewport(*lookup.node) : wy_rect{};
      const float max_width = box.valid ? box.width : text_content.w;
      const float origin_x = box.valid ? box.origin.x : text_content.x;
      const float origin_y = box.valid ? box.origin.y : text_content.y;
      const Node* geometry_node =
          box.valid && box.text_node != nullptr ? box.text_node : lookup.node;
      const wenyi::Affine2D geometry_transform =
          wenyi::AccumulatedSceneTransform(ctx, *geometry_node);
      wy_text_caret start = {};
      start.struct_size = sizeof(start);
      wy_text_caret end = {};
      end.struct_size = sizeof(end);
      const int32_t start_offset = ClampOffset(lookup.data->selection_start, content.size());
      const int32_t end_offset = ClampOffset(lookup.data->selection_end, content.size());
      if (wy_text_caret_at(ctx, content.data(), static_cast<uint32_t>(content.size()), text_style,
                           max_width, text_style->wrap, start_offset, &start) != WY_OK ||
          wy_text_caret_at(ctx, content.data(), static_cast<uint32_t>(content.size()), text_style,
                           max_width, text_style->wrap, end_offset, &end) != WY_OK) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "selection metrics are unavailable", 69,
                    "component.query");
      }
      const float line_height = wenyi::InputLineHeight(*text_style);
      if (line_height <= 0.0f) {
        return WY_OK;
      }
      const wy_rect viewport =
          text_component ? text_content : wenyi::InputContentViewport(*lookup.node);
      const int32_t first_line = std::min(start.line_index, end.line_index);
      const int32_t last_line = std::max(start.line_index, end.line_index);
      const wy_text_caret& head = start.line_index <= end.line_index ? start : end;
      const wy_text_caret& tail = start.line_index <= end.line_index ? end : start;
      const int32_t line_count = std::min<int32_t>(last_line - first_line + 1, 512);
      for (int32_t line = first_line; line < first_line + line_count; ++line) {
        float left = 0.0f;
        float right = max_width;
        if (first_line == last_line) {
          left = std::min(start.x, end.x);
          right = std::max(start.x, end.x);
        } else if (line == first_line) {
          left = std::max(0.0f, head.x);
        } else if (line == last_line) {
          right = std::min(max_width, std::max(left, tail.x));
        }
        const wy_rect raw{origin_x + left, origin_y + static_cast<float>(line) * line_height,
                          right - left, line_height};
        const float x0 = std::max(raw.x, viewport.x);
        const float y0 = std::max(raw.y, viewport.y);
        const float x1 = std::min(raw.x + raw.w, viewport.x + viewport.w);
        const float y1 = std::min(raw.y + raw.h, viewport.y + viewport.h);
        const wy_rect rect{x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
        if (rect.w <= 0.0f || rect.h <= 0.0f) {
          continue;
        }
        wy_query_item item = make_item(query);
        item.index = static_cast<uint32_t>(line - first_line);
        item.count = static_cast<uint32_t>(line_count);
        item.value =
            MakeRect(wenyi::TransformSceneRect(geometry_transform, rect), WY_VALUE_FLAG_READ_ONLY);
        bool stopped = false;
        const wy_status delivered = invoke(&item, &stopped);
        if (delivered != WY_OK) {
          return delivered;
        }
        if (stopped) {
          return WY_OK;
        }
      }
      return WY_OK;
    }
    case WY_QUERY_LINE_COUNT: {
      if (lookup.type != WY_TYPE_INPUT && lookup.type != WY_TYPE_TEXT_AREA &&
          lookup.type != WY_TYPE_TEXT) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "line query needs a text component", 69,
                    "component.query");
      }
      const std::string& content =
          lookup.type == WY_TYPE_TEXT ? lookup.node->text : lookup.data->text;
      int64_t lines = 1;
      for (char character : content) {
        if (character == '\n') {
          ++lines;
        }
      }
      wy_query_item item = make_item(query);
      item.value = MakeI64(lines);
      return invoke(&item);
    }
    case WY_QUERY_LINE_METRICS: {
      if (lookup.type != WY_TYPE_INPUT && lookup.type != WY_TYPE_TEXT_AREA &&
          lookup.type != WY_TYPE_TEXT) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "line query needs a text component", 69,
                    "component.query");
      }
      const std::string& content =
          lookup.type == WY_TYPE_TEXT ? lookup.node->text : lookup.data->text;
      const float line_height =
          lookup.node->text_style.line_height > 0.0f
              ? lookup.node->text_style.line_height
              : (lookup.node->text_style.size > 0.0f ? lookup.node->text_style.size * 1.2f : 19.2f);
      uint32_t line_index = 0;
      int32_t line_start = 0;
      int32_t line_end = 0;
      for (size_t index = 0; index <= content.size(); ++index) {
        if (index != content.size() && content[index] != '\n') {
          continue;
        }
        wy_line_metrics metrics = {};
        metrics.struct_size = WY_LINE_METRICS_MIN_SIZE;
        metrics.line_index = line_index;
        metrics.byte_start = line_start;
        metrics.byte_end = static_cast<int32_t>(index);
        metrics.x = lookup.node->layout.x;
        metrics.y = lookup.node->layout.y + static_cast<float>(line_index) * line_height;
        metrics.width = lookup.node->layout.w;
        metrics.height = line_height;
        wy_query_item item = make_item(query);
        item.index = line_index;
        item.count = 0;
        item.data = &metrics;
        item.data_size = sizeof(metrics);
        bool stopped = false;
        const wy_status delivered = invoke(&item, &stopped);
        if (delivered != WY_OK) {
          return delivered;
        }
        if (stopped) {
          return WY_OK;
        }
        ++line_index;
        line_start = line_end = static_cast<int32_t>(index) + 1;
      }
      return WY_OK;
    }
    case WY_QUERY_ITEM_COUNT: {
      wy_query_item item = make_item(query);
      item.value = MakeI64(lookup.data == nullptr ? 0 : lookup.data->item_count);
      return invoke(&item);
    }
    case WY_QUERY_ITEM_AT:
    case WY_QUERY_ITEM_TEXT:
    case WY_QUERY_ITEM_RECT: {
      if ((lookup.type != WY_TYPE_LIST && lookup.type != WY_TYPE_CONTEXT_MENU) ||
          lookup.data == nullptr) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "item query needs a List or ContextMenu", 69,
                    "component.query");
      }
      const bool menu = lookup.type == WY_TYPE_CONTEXT_MENU;
      int64_t index = 0;
      if (argc == 0 || !IntegerValue(args[0], &index) || index < 0) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "item query needs a non-negative index", 82,
                    "component.query");
      }
      if (index >= lookup.data->item_count) {
        return Fail(ctx, WY_ERR_NOT_FOUND, "item index is out of range", 83, "component.query");
      }
      wy_query_item item = make_item(query);
      if (query == WY_QUERY_ITEM_TEXT) {
        const std::string text = menu ? lookup.data->menu_items[static_cast<size_t>(index)].label
                                      : ListItemText(lookup, index);
        const wy_value borrowed = MakeBorrowedString(lookup, text);
        item.text = borrowed.str;
        item.value = borrowed;
        return invoke(&item);
      }
      if (menu) {
        if (static_cast<size_t>(index) >= lookup.data->menu_item_nodes.size()) {
          return Fail(lookup.ctx, WY_ERR_NOT_FOUND, "item is not materialized", 83,
                      "component.query");
        }
        const wy_node node = lookup.data->menu_item_nodes[static_cast<size_t>(index)];
        if (query == WY_QUERY_ITEM_AT) {
          item.value = MakeHandle(node);
          return invoke(&item);
        }
        const Node* item_node = wenyi::FindNode(lookup.ctx, node);
        if (item_node == nullptr) {
          return Fail(lookup.ctx, WY_ERR_NOT_FOUND, "item node is stale", 83, "component.query");
        }
        item.value = MakeRect(item_node->layout, WY_VALUE_FLAG_READ_ONLY);
        return invoke(&item);
      }
      const int64_t first = lookup.data->first_materialized;
      const int64_t last = lookup.data->last_materialized;
      if (first < 0 || index < first || index > last ||
          static_cast<size_t>(index - first) >= lookup.data->item_nodes.size()) {
        return Fail(lookup.ctx, WY_ERR_NOT_FOUND, "item is not materialized", 83,
                    "component.query");
      }
      const wy_node node = lookup.data->item_nodes[static_cast<size_t>(index - first)];
      if (query == WY_QUERY_ITEM_AT) {
        item.value = MakeHandle(node);
        return invoke(&item);
      }
      const Node* item_node = wenyi::FindNode(lookup.ctx, node);
      if (item_node == nullptr) {
        return Fail(lookup.ctx, WY_ERR_NOT_FOUND, "item node is stale", 83, "component.query");
      }
      item.value = MakeRect(item_node->layout, WY_VALUE_FLAG_READ_ONLY);
      return invoke(&item);
    }
    case WY_QUERY_VISIBLE_RANGE: {
      if (lookup.type != WY_TYPE_LIST || lookup.data == nullptr) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "visible_range needs a list", 69, "component.query");
      }
      wy_visible_range range = {};
      range.struct_size = WY_VISIBLE_RANGE_MIN_SIZE;
      int64_t first = -1;
      int64_t last = -1;
      ComputeListVisibleRange(lookup, &first, &last);
      range.first = first;
      range.last = last;
      range.count = last >= first ? static_cast<uint32_t>(last - first + 1) : 0u;
      wy_query_item item = make_item(query);
      item.data = &range;
      item.data_size = sizeof(range);
      return invoke(&item);
    }
    case WY_QUERY_SCROLL_METRICS: {
      if (lookup.type != WY_TYPE_LIST && lookup.type != WY_TYPE_SCROLL_AREA &&
          lookup.type != WY_TYPE_SCROLLBAR) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "scroll_metrics needs a scroll type", 69,
                    "component.query");
      }
      wy_scroll_metrics metrics = {};
      metrics.struct_size = WY_SCROLL_METRICS_MIN_SIZE;
      if (lookup.type == WY_TYPE_SCROLLBAR) {
        metrics.offset = lookup.data == nullptr ? 0.0 : lookup.data->value;
        metrics.max_offset = lookup.data == nullptr ? 0.0 : lookup.data->max_value;
        metrics.viewport_extent = lookup.data == nullptr ? 0.0 : lookup.data->viewport_extent;
        metrics.content_extent = lookup.data == nullptr ? 0.0 : lookup.data->content_extent;
        metrics.first_visible = -1;
        metrics.last_visible = -1;
      } else {
        metrics.offset = lookup.data == nullptr ? 0.0 : lookup.data->offset;
        metrics.max_offset = lookup.data == nullptr ? 0.0 : lookup.data->max_offset;
        metrics.viewport_extent = lookup.data == nullptr ? 0.0 : lookup.data->viewport_extent;
        metrics.content_extent = lookup.data == nullptr ? 0.0 : lookup.data->content_extent;
        metrics.item_count = lookup.data == nullptr ? 0 : lookup.data->item_count;
        if (lookup.type == WY_TYPE_LIST) {
          int64_t first = -1;
          int64_t last = -1;
          ComputeListVisibleRange(lookup, &first, &last);
          metrics.first_visible = first;
          metrics.last_visible = last;
        } else {
          metrics.first_visible = lookup.data == nullptr ? -1 : lookup.data->first_materialized;
          metrics.last_visible = lookup.data == nullptr ? -1 : lookup.data->last_materialized;
        }
      }
      wy_query_item item = make_item(query);
      item.data = &metrics;
      item.data_size = sizeof(metrics);
      return invoke(&item);
    }
    case WY_QUERY_DATA_PROVIDER: {
      if ((lookup.type != WY_TYPE_LIST && lookup.type != WY_TYPE_CONTEXT_MENU) ||
          lookup.data == nullptr) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "data_provider needs a List or ContextMenu", 69,
                    "component.query");
      }
      wy_query_item item = make_item(query);
      item.value = wy_value_zero();
      item.value.kind = WY_VALUE_POINTER;
      item.value.ptr = lookup.data->has_provider ? &lookup.data->provider : nullptr;
      return invoke(&item);
    }
    case WY_QUERY_COMPOSITION: {
      if (lookup.type != WY_TYPE_INPUT && lookup.type != WY_TYPE_TEXT_AREA) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "composition needs a text input", 69,
                    "component.query");
      }
      wy_query_item item = make_item(query);
      item.value = MakeString(lookup.ctx, lookup.data->composition_text);
      return invoke(&item);
    }
    case WY_QUERY_CANDIDATES: {
      if (lookup.type != WY_TYPE_INPUT && lookup.type != WY_TYPE_TEXT_AREA) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "candidates needs a text input", 69,
                    "component.query");
      }
      const uint32_t count = static_cast<uint32_t>(lookup.data->candidates.size());
      for (uint32_t index = 0; index < count; ++index) {
        wy_query_item item = make_item(query);
        item.index = static_cast<int32_t>(index);
        item.count = count;
        item.value = MakeString(lookup.ctx, lookup.data->candidates[index]);
        bool stopped = false;
        const wy_status delivered = invoke(&item, &stopped);
        if (delivered != WY_OK) {
          return delivered;
        }
        if (stopped) {
          return WY_OK;
        }
      }
      return WY_OK;
    }
    case WY_QUERY_IME_AREA: {
      if (lookup.type != WY_TYPE_INPUT && lookup.type != WY_TYPE_TEXT_AREA) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "ime_area needs a text input", 69, "component.query");
      }
      wy_query_item item = make_item(query);
      item.value = MakeRect(lookup.data->ime_area, WY_VALUE_FLAG_READ_ONLY);
      return invoke(&item);
    }
    case WY_QUERY_TEXT_INPUT_STATE: {
      if (lookup.type != WY_TYPE_INPUT && lookup.type != WY_TYPE_TEXT_AREA) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "text_input_state needs a text input", 69,
                    "component.query");
      }
      wy_text_input_state state = {};
      state.struct_size = WY_TEXT_INPUT_STATE_MIN_SIZE;
      state.caret = lookup.data->caret;
      state.selection_start = lookup.data->selection_start;
      state.selection_end = lookup.data->selection_end;
      state.composition_start = lookup.data->composition_start;
      state.composition_end = lookup.data->composition_end;
      state.candidate_count = static_cast<uint32_t>(lookup.data->candidates.size());
      state.ime_active = lookup.data->ime_active ? 1u : 0u;
      state.secure = lookup.data->secure ? 1u : 0u;
      state.read_only = lookup.data->read_only ? 1u : 0u;
      state.multiline = lookup.data->multiline ? 1u : 0u;
      wy_query_item item = make_item(query);
      item.data = &state;
      item.data_size = sizeof(state);
      return invoke(&item);
    }
    case WY_QUERY_OVERLAY_LAYER: {
      wy_overlay_layer layer = {};
      if (!wenyi::OverlayLayerInfo(ctx, lookup.id, &layer)) {
        return Fail(ctx, WY_ERR_INVALID_STATE, "overlay layer state is unavailable", 83,
                    "component.query");
      }
      wy_query_item item = make_item(query);
      item.data = &layer;
      item.data_size = sizeof(layer);
      return invoke(&item);
    }
    case WY_QUERY_OVERLAY_PLACEMENT: {
      if (lookup.type != WY_TYPE_POPUP) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "overlay placement query needs a Popup", 69,
                    "component.query");
      }
      wy_overlay_placement placement = {};
      if (!wenyi::OverlayPlacementForPopup(ctx, lookup.id, &placement)) {
        return Fail(ctx, WY_ERR_INVALID_STATE, "overlay placement is unavailable", 83,
                    "component.query");
      }
      wy_query_item item = make_item(query);
      item.data = &placement;
      item.data_size = sizeof(placement);
      return invoke(&item);
    }
    case WY_QUERY_COMPOSITE_STATE: {
      if (lookup.type != WY_TYPE_FOCUS_SCOPE) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "composite state query needs a FocusScope", 69,
                    "component.query");
      }
      wy_composite_state state = {};
      const wy_status state_status = wenyi::CompositeFillState(ctx, lookup.id, &state);
      if (state_status != WY_OK) {
        if (state_status == WY_ERR_OUT_OF_MEMORY) {
          return state_status;
        }
        return Fail(ctx, state_status, "composite state is unavailable", 83, "component.query");
      }
      wy_query_item item = make_item(query);
      item.data = &state;
      item.data_size = sizeof(state);
      return invoke(&item);
    }
    case WY_QUERY_COMPOSITE_ITEM: {
      if (lookup.type != WY_TYPE_FOCUS_SCOPE) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "composite item query needs a FocusScope", 69,
                    "component.query");
      }
      int64_t index = -1;
      if (argc != 1 || !IntegerValue(args[0], &index) || index < 0) {
        return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "composite item query needs a non-negative index",
                    82, "component.query");
      }
      wy_composite_item record = {};
      const wy_status item_status = wenyi::CompositeFillItem(ctx, lookup.id, index, &record);
      if (item_status == WY_ERR_NOT_FOUND) {
        return Fail(ctx, item_status, "composite item index is out of range", 83,
                    "component.query");
      }
      if (item_status == WY_ERR_OUT_OF_MEMORY) {
        return item_status;
      }
      if (item_status != WY_OK) {
        return Fail(ctx, item_status, "composite item query is unavailable", 69, "component.query");
      }
      wy_query_item item = make_item(query);
      item.index = static_cast<uint32_t>(index);
      item.value = MakeHandle(record.component);
      item.data = &record;
      item.data_size = sizeof(record);
      return invoke(&item);
    }
    case WY_QUERY_PRESENCE: {
      if (lookup.type == 0) {
        return Fail(ctx, WY_ERR_UNSUPPORTED, "presence is supported on components only", 69,
                    "component.query");
      }
      wy_presence_state state = {};
      wenyi::PresenceFillState(ctx, lookup.id, lookup.data, &state);
      wy_query_item item = make_item(query);
      item.data = &state;
      item.data_size = sizeof(state);
      return invoke(&item);
    }
    default:
      return Fail(ctx, WY_ERR_UNSUPPORTED, "query is not implemented", 70, "component.query");
  }
}

wy_status WY_CALL wy_component_set_style(wy_context* ctx, wy_component component,
                                         const wy_style* style) {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.set_style", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (EnsureData(lookup, "component.set_style") != WY_OK) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  if (style == nullptr) {
    lookup.data->has_explicit_style = false;
    lookup.data->explicit_style.reset();
    wenyi::ApplyStateStyle(ctx, component, *lookup.data);
    return WY_OK;
  }
  wy_style normalized_style = {};
  if (!wenyi::CopyPublicStyle(*style, &normalized_style) ||
      !wenyi::ValidateStyle(normalized_style)) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "style is invalid", 48, "component.set_style");
  }
  lookup.data->has_explicit_style = true;
  lookup.data->explicit_style = normalized_style;
  lookup.data->opacity = normalized_style.opacity;
  lookup.data->cursor = normalized_style.cursor;
  lookup.data->gap = static_cast<double>(normalized_style.gap);
  lookup.data->align_items = normalized_style.align_items;
  lookup.data->justify_content = normalized_style.justify_content;
  lookup.data->padding = wy_insets{normalized_style.padding[0], normalized_style.padding[1],
                                   normalized_style.padding[2], normalized_style.padding[3]};
  lookup.data->margin = wy_insets{normalized_style.margin[0], normalized_style.margin[1],
                                  normalized_style.margin[2], normalized_style.margin[3]};
  lookup.data->background = normalized_style.background;
  lookup.data->border_color = normalized_style.border_color;
  lookup.data->border_width = normalized_style.border_width[0];
  lookup.data->border_radius = normalized_style.border_radius[0];
  wenyi::ApplyStateStyle(ctx, component, *lookup.data);
  return WY_OK;
}

wy_status WY_CALL wy_component_get_style(wy_context* ctx, wy_component component, wy_style* out) {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.get_style", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (out == nullptr || out->struct_size < wenyi::kWyStyleLegacySize) {
    return Fail(ctx, WY_ERR_ABI_STRUCT_TOO_SMALL, "style output struct_size is too small", 71,
                "component.get_style");
  }
  if (lookup.data == nullptr || !lookup.data->has_explicit_style ||
      !lookup.data->explicit_style.has_value()) {
    return Fail(ctx, WY_ERR_NOT_FOUND, "component has no explicit style", 72,
                "component.get_style");
  }
  wenyi::WritePublicStyle(*lookup.data->explicit_style, out);
  return WY_OK;
}

wy_status WY_CALL wy_component_set_state_style(wy_context* ctx, wy_component component,
                                               uint32_t state, const wy_style* style) {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.set_state_style", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (state < WY_STYLE_STATE_NORMAL || state > WY_STYLE_STATE_ERROR) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "style state is invalid", 73,
                "component.set_state_style");
  }
  if (EnsureData(lookup, "component.set_state_style") != WY_OK) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  if (style == nullptr) {
    lookup.data->state_styles[state].reset();
    wenyi::ApplyStateStyle(ctx, component, *lookup.data);
    if (lookup.type == WY_TYPE_LIST) {
      ApplyListRowStyles(lookup);
      wenyi::MarkPaintDirty(lookup.ctx, lookup.id);
    }
    return WY_OK;
  }
  wy_style normalized_style = {};
  if (!wenyi::CopyPublicStyle(*style, &normalized_style) ||
      !wenyi::ValidateStyle(normalized_style)) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "state style is invalid", 48,
                "component.set_state_style");
  }
  lookup.data->state_styles[state] = normalized_style;
  wenyi::ApplyStateStyle(ctx, component, *lookup.data);
  if (lookup.type == WY_TYPE_LIST) {
    ApplyListRowStyles(lookup);
    wenyi::MarkPaintDirty(lookup.ctx, lookup.id);
  }
  return WY_OK;
}

wy_status WY_CALL wy_component_get_state_style(wy_context* ctx, wy_component component,
                                               uint32_t state, wy_style* out) {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.get_state_style", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (state < WY_STYLE_STATE_NORMAL || state > WY_STYLE_STATE_ERROR) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "style state is invalid", 73,
                "component.get_state_style");
  }
  if (out == nullptr || out->struct_size < wenyi::kWyStyleLegacySize) {
    return Fail(ctx, WY_ERR_ABI_STRUCT_TOO_SMALL, "style output struct_size is too small", 71,
                "component.get_state_style");
  }
  if (lookup.data == nullptr || !lookup.data->state_styles[state].has_value()) {
    return Fail(ctx, WY_ERR_NOT_FOUND, "state style is not set", 74, "component.get_state_style");
  }
  wenyi::WritePublicStyle(*lookup.data->state_styles[state], out);
  return WY_OK;
}

wy_status WY_CALL wy_component_clear_state_style(wy_context* ctx, wy_component component,
                                                 uint32_t state) {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.clear_state_style", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (state < WY_STYLE_STATE_NORMAL || state > WY_STYLE_STATE_ERROR) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "style state is invalid", 73,
                "component.clear_state_style");
  }
  if (lookup.data == nullptr || !lookup.data->state_styles[state].has_value()) {
    return Fail(ctx, WY_ERR_NOT_FOUND, "state style is not set", 74, "component.clear_state_style");
  }
  lookup.data->state_styles[state].reset();
  wenyi::ApplyStateStyle(ctx, component, *lookup.data);
  if (lookup.type == WY_TYPE_LIST) {
    ApplyListRowStyles(lookup);
    wenyi::MarkPaintDirty(lookup.ctx, lookup.id);
  }
  return WY_OK;
}

wy_status WY_CALL wy_component_set_text_style(wy_context* ctx, wy_component component,
                                              const wy_text_style* style) {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.set_text_style", &lookup);
  if (status != WY_OK) {
    return status;
  }
  wy_text_style next = {};
  wy_text_style_init(&next);
  if (style != nullptr) {
    if (!wenyi::ValidateTextStyle(*style)) {
      return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "text style is invalid", 49,
                  "component.set_text_style");
    }
    next = *style;
    next.struct_size = sizeof(wy_text_style);
  }
  wenyi::AssignNodeTextStyle(*lookup.node, next);
  SyncTextStyle(lookup);
  wenyi::MarkDirty(ctx, component);
  return WY_OK;
}

wy_status WY_CALL wy_component_get_text_style(wy_context* ctx, wy_component component,
                                              wy_text_style* out) {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.get_text_style", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (out == nullptr || out->struct_size < sizeof(wy_text_style)) {
    return Fail(ctx, WY_ERR_ABI_STRUCT_TOO_SMALL, "text style output is too small", 75,
                "component.get_text_style");
  }
  wy_text_style current = wenyi::ToPublicTextStyle(*lookup.node);
  current.struct_size = sizeof(wy_text_style);
  const uint32_t written = std::min<uint32_t>(out->struct_size, sizeof(wy_text_style));
  std::memcpy(out, &current, written);
  out->struct_size = written;
  return WY_OK;
}

wy_status WY_CALL wy_component_set_a11y(wy_context* ctx, wy_component component,
                                        const wy_a11y_info* info) {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.set_a11y", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (info != nullptr && info->struct_size < sizeof(wy_a11y_info)) {
    return Fail(ctx, WY_ERR_ABI_STRUCT_TOO_SMALL, "a11y info struct_size is too small", 76,
                "component.set_a11y");
  }
  Node* node = lookup.node;
  const bool old_invalid = lookup.data != nullptr && lookup.data->invalid;
  if (info == nullptr) {
    node->a11y_role = WY_A11Y_ROLE_NONE;
    node->a11y_flags = 0;
    node->ClearA11yStrings();
    node->a11y_value_min = 0.0f;
    node->a11y_value_max = 0.0f;
    node->a11y_value_now = 0.0f;
  } else {
    if (info->role < 0 || info->role > WY_A11Y_ROLE_MENU_ITEM) {
      return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "a11y role is invalid", 27, "component.set_a11y");
    }
    node->a11y_role = info->role;
    node->a11y_flags = info->flags;
    try {
      if (info->name != nullptr) {
        node->MutableA11yName().assign(info->name, wenyi::BoundedCStringLength(info->name));
        if (lookup.data != nullptr) {
          lookup.data->flags |= 1u;
        }
      }
      if (info->description != nullptr) {
        node->MutableA11yDescription().assign(info->description,
                                              wenyi::BoundedCStringLength(info->description));
        if (lookup.data != nullptr) {
          lookup.data->flags |= 2u;
        }
      }
    } catch (...) {
      return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "a11y string allocation failed", 1,
                  "component.set_a11y");
    }
    node->a11y_value_min = info->value_min;
    node->a11y_value_max = info->value_max;
    node->a11y_value_now = info->value_now;
    node->a11y_input_scope = info->input_scope;
  }
  if (lookup.data != nullptr) {
    lookup.data->invalid = (node->a11y_flags & static_cast<uint32_t>(WY_A11Y_INVALID)) != 0;
    lookup.data->required = (node->a11y_flags & static_cast<uint32_t>(WY_A11Y_REQUIRED)) != 0;
    if (lookup.data->invalid != old_invalid) {
      wenyi::ApplyStateStyle(ctx, component, *lookup.data);
    }
  }
  wenyi::A11yNotifyStructure(ctx, component);
  return WY_OK;
}

wy_status WY_CALL wy_component_get_a11y(wy_context* ctx, wy_component component,
                                        wy_a11y_info* out) {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.get_a11y", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (out == nullptr || out->struct_size < sizeof(wy_a11y_info)) {
    return Fail(ctx, WY_ERR_ABI_STRUCT_TOO_SMALL, "a11y info output is too small", 77,
                "component.get_a11y");
  }
  wy_a11y_info temp = {};
  temp.struct_size = sizeof(wy_a11y_info);
  temp.role = lookup.node->a11y_role;
  temp.flags = lookup.node->a11y_flags;
  temp.name = lookup.node->A11yName().c_str();
  temp.description = lookup.node->A11yDescription().c_str();
  temp.value_min = lookup.node->a11y_value_min;
  temp.value_max = lookup.node->a11y_value_max;
  temp.value_now = lookup.node->a11y_value_now;
  temp.input_scope = lookup.node->a11y_input_scope;
  const uint32_t written = std::min<uint32_t>(out->struct_size, sizeof(temp));
  std::memcpy(out, &temp, written);
  out->struct_size = written;
  return WY_OK;
}

wy_status WY_CALL wy_component_set_parent(wy_context* ctx, wy_component component,
                                          wy_component parent, uint32_t index) {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.set_parent", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (IsRoot(ctx, component)) {
    return Fail(ctx, WY_ERR_INVALID_STATE, "cannot reparent a scene root", 78,
                "component.set_parent");
  }
  wy_node new_parent = parent;
  if (new_parent == 0) {
    new_parent = wenyi::SceneRoot(ctx);
  }
  Node* parent_node = wenyi::FindNode(ctx, new_parent);
  if (parent_node == nullptr) {
    return Fail(ctx, WY_ERR_INVALID_HANDLE, "new parent is invalid", 50, "component.set_parent");
  }
  if (new_parent == component || wenyi::IsDescendant(ctx, component, new_parent)) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "reparent would create a cycle", 79,
                "component.set_parent");
  }
  Node* old_parent = lookup.node->parent == 0 ? nullptr : wenyi::FindNode(ctx, lookup.node->parent);
  bool removes_from_old = false;
  if (old_parent != nullptr) {
    removes_from_old = std::find(old_parent->children.begin(), old_parent->children.end(),
                                 component) != old_parent->children.end();
  }
  // Reserve target-parent capacity before detaching the old parent so an OOM
  // leaves the scene tree, parent pointer and slot records untouched.
  if (old_parent != parent_node || !removes_from_old) {
    try {
      if (parent_node->children.capacity() < parent_node->children.size() + 1) {
        parent_node->children.reserve(parent_node->children.size() + 1);
      }
    } catch (...) {
      wenyi::SetStructuredError(ctx, WY_ERR_OUT_OF_MEMORY, "reparent allocation failed",
                                WY_DOMAIN_MEMORY, 1, 2, "component.set_parent");
      return WY_ERR_OUT_OF_MEMORY;
    }
  }
  if (old_parent != nullptr) {
    const auto it = std::find(old_parent->children.begin(), old_parent->children.end(), component);
    if (it != old_parent->children.end()) {
      old_parent->children.erase(it);
    }
    wenyi::ComponentData* old_data = wenyi::DataFor(ctx, lookup.node->parent);
    if (old_data != nullptr) {
      old_data->slots.erase(std::remove_if(old_data->slots.begin(), old_data->slots.end(),
                                           [&](const wenyi::ComponentSlotRecord& record) {
                                             return record.child == component;
                                           }),
                            old_data->slots.end());
    }
  }
  if (index == UINT32_MAX || index >= parent_node->children.size()) {
    parent_node->children.push_back(component);
  } else {
    parent_node->children.insert(parent_node->children.begin() + index, component);
  }
  lookup.node->parent = new_parent;
  wenyi::InvalidateLayout(ctx);
  wenyi::A11yHandleReparent(ctx, component);
  wenyi::A11yNotifyStructure(ctx, component);
  return WY_OK;
}

wy_status WY_CALL wy_component_set_data_provider(wy_context* ctx, wy_component component,
                                                 const wy_data_provider* provider) try {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.set_data_provider", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (lookup.type != WY_TYPE_LIST && lookup.type != WY_TYPE_CONTEXT_MENU) {
    return Fail(ctx, WY_ERR_UNSUPPORTED,
                "data providers are only supported by List and ContextMenu", 22,
                "component.set_data_provider");
  }
  if (EnsureData(lookup, "component.set_data_provider") != WY_OK) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  if (provider == nullptr) {
    lookup.data->has_provider = false;
    lookup.data->provider = {};
  } else {
    if (provider->struct_size < WY_DATA_PROVIDER_MIN_SIZE || provider->reserved[0] != 0 ||
        provider->reserved[1] != 0 || provider->count == nullptr ||
        (provider->item == nullptr && provider->text == nullptr &&
         provider->row_builder == nullptr)) {
      return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "data provider is invalid", 40,
                  "component.set_data_provider");
    }
    lookup.data->provider = *provider;
    lookup.data->provider.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
    if (lookup.data->provider.text == nullptr && lookup.data->text_provider != nullptr) {
      lookup.data->provider.text = lookup.data->text_provider;
    }
    lookup.data->has_provider = true;
    if (lookup.type == WY_TYPE_CONTEXT_MENU) {
      lookup.data->menu_default_text = false;
    }
  }
  if (lookup.type == WY_TYPE_CONTEXT_MENU) {
    wenyi::RefreshContextMenu(ctx, component);
    wenyi::ApplyStateStyle(ctx, component, *lookup.data);
  } else {
    RefreshList(lookup);
  }
  wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_DATA_CHANGED, nullptr, nullptr, nullptr, 0,
                                0);
  return WY_OK;
} catch (...) {
  return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "data provider refresh allocation failed", 1,
              "component.set_data_provider");
}

wy_status WY_CALL wy_component_get_data_provider(wy_context* ctx, wy_component component,
                                                 wy_data_provider* out) {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.get_data_provider", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if (lookup.type != WY_TYPE_LIST && lookup.type != WY_TYPE_CONTEXT_MENU) {
    return Fail(ctx, WY_ERR_UNSUPPORTED,
                "data providers are only supported by List and ContextMenu", 22,
                "component.get_data_provider");
  }
  if (out == nullptr || out->struct_size < WY_DATA_PROVIDER_MIN_SIZE) {
    return Fail(ctx, WY_ERR_ABI_STRUCT_TOO_SMALL, "data provider output is too small", 71,
                "component.get_data_provider");
  }
  wy_data_provider temp = {};
  temp.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
  if (lookup.data != nullptr && lookup.data->has_provider) {
    temp = lookup.data->provider;
    temp.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
  }
  const uint32_t written = std::min<uint32_t>(out->struct_size, sizeof(temp));
  std::memcpy(out, &temp, written);
  out->struct_size = written;
  return WY_OK;
}

wy_status WY_CALL wy_component_notify_data(wy_context* ctx, wy_component component, uint32_t start,
                                           uint32_t count) try {
  Lookup lookup;
  const wy_status status = LookupComponent(ctx, component, "component.notify_data", &lookup);
  if (status != WY_OK) {
    return status;
  }
  if ((lookup.type != WY_TYPE_LIST && lookup.type != WY_TYPE_CONTEXT_MENU) ||
      lookup.data == nullptr || !lookup.data->has_provider) {
    return Fail(ctx, WY_ERR_INVALID_STATE, "component has no data provider", 40,
                "component.notify_data");
  }
  if (start > static_cast<uint32_t>(lookup.data->item_count) && count != UINT32_MAX) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "data notification is out of range", 39,
                "component.notify_data");
  }
  if (lookup.type == WY_TYPE_CONTEXT_MENU) {
    wenyi::RefreshContextMenu(ctx, component);
    wenyi::ApplyStateStyle(ctx, component, *lookup.data);
  } else {
    RefreshList(lookup);
  }
  wenyi::DispatchComponentEvent(ctx, component, WY_EVENT_DATA_CHANGED, nullptr, nullptr, nullptr, 0,
                                0);
  return WY_OK;
} catch (...) {
  return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "data notification refresh allocation failed", 1,
              "component.notify_data");
}

wy_status WY_CALL wy_animation_create(wy_context* ctx, const wy_animation_desc* desc,
                                      wy_animation* out) {
  if (ctx == nullptr || desc == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = 0;
  const wy_status thread = wenyi::RequireOwnerThread(ctx, "animation.create");
  if (thread != WY_OK) {
    return thread;
  }
  if (desc->struct_size < WY_ANIMATION_DESC_MIN_SIZE) {
    return Fail(ctx, WY_ERR_ABI_STRUCT_TOO_SMALL, "animation descriptor is too small", 41,
                "animation.create");
  }
  if (desc->reserved0 != 0 || desc->reserved1 != 0 || desc->reserved[0] != 0 ||
      desc->reserved[1] != 0 || desc->reserved[2] != 0 || desc->reserved[3] != 0) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "animation descriptor reserved fields must be zero",
                42, "animation.create");
  }
  if (desc->flags != 0) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "animation descriptor flags must be zero", 42,
                "animation.create");
  }
  if (desc->key_count == 0 || desc->keys == nullptr || desc->key_count > 4096) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "animation key batch is invalid", 60,
                "animation.create");
  }
  if (desc->duration_ms == 0) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "animation duration must be positive", 39,
                "animation.create");
  }
  if (desc->direction > WY_ANIMATION_DIRECTION_ALTERNATE_REVERSE ||
      desc->fill_mode > WY_ANIMATION_FILL_BOTH) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "animation direction/fill mode is invalid", 39,
                "animation.create");
  }
  Lookup target;
  const wy_status target_status = LookupComponent(ctx, desc->target, "animation.create", &target);
  if (target_status != WY_OK) {
    return target_status;
  }
  if (target.type == 0 || !wenyi::IsLiveComponentType(target.type)) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "animation target is not a public component", 43,
                "animation.create");
  }

  std::vector<wenyi::ComponentAnimationKey> keys;
  try {
    keys.reserve(desc->key_count);
  } catch (...) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  for (uint32_t index = 0; index < desc->key_count; ++index) {
    const wy_animation_key& key = desc->keys[index];
    if (key.struct_size < WY_ANIMATION_KEY_MIN_SIZE) {
      return Fail(ctx, WY_ERR_ABI_STRUCT_TOO_SMALL, "animation key is too small", 51,
                  "animation.create");
    }
    if (key.reserved[0] != 0 || key.reserved[1] != 0) {
      return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "animation key reserved fields must be zero", 42,
                  "animation.create");
    }
    if (key.flags != 0) {
      return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "animation key flags must be zero", 42,
                  "animation.create");
    }
    if (!std::isfinite(key.time) || key.time < 0.0 || key.time > 1.0) {
      return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "animation key time must be in [0,1]", 39,
                  "animation.create");
    }
    if (key.easing > WY_EASING_STEP) {
      return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "animation easing is invalid", 39,
                  "animation.create");
    }
    uint32_t flags = 0;
    const auto* def = wenyi::FindTypeProperty(ContractOwner(target.type), key.prop, &flags);
    if (def == nullptr) {
      return Fail(ctx, WY_ERR_NOT_FOUND, "animation property is not in this type contract", 6,
                  "animation.create");
    }
    if ((flags & (WY_META_FLAG_READ_ONLY | WY_META_FLAG_RESERVED)) != 0 || def->transport != 0 ||
        def->animatable == 0) {
      return Fail(ctx, WY_ERR_READ_ONLY, "animation property is not animatable", 7,
                  "animation.create");
    }
    const wy_status validate = ValidateInputValue(ctx, target.type, key.prop, key.value, nullptr,
                                                  nullptr, "animation.create");
    if (validate != WY_OK) {
      return validate;
    }
    wenyi::ComponentAnimationKey copied;
    copied.prop = key.prop;
    copied.easing = key.easing;
    copied.time = key.time;
    copied.value = key.value;
    copied.value.struct_size = WY_VALUE_MIN_SIZE;
    keys.push_back(copied);
  }
  std::stable_sort(
      keys.begin(), keys.end(),
      [](const wenyi::ComponentAnimationKey& left, const wenyi::ComponentAnimationKey& right) {
        if (left.prop != right.prop) {
          return left.prop < right.prop;
        }
        return left.time < right.time;
      });

  wenyi::ComponentRuntime& runtime = wenyi::Runtime(ctx);
  if (runtime.dispatch_depth != 0) {
    return Fail(ctx, WY_ERR_REENTRANT, "cannot create an animation from a callback", 54,
                "animation.create");
  }
  wenyi::ComponentAnimation animation;
  animation.id = runtime.next_animation++;
  animation.target = desc->target;
  animation.duration_ms = desc->duration_ms;
  animation.delay_ms = desc->delay_ms;
  animation.iteration_count = desc->iteration_count;
  animation.direction = desc->direction;
  animation.fill_mode = desc->fill_mode;
  animation.state = WY_ANIMATION_STATE_IDLE;
  animation.elapsed_ms = 0.0;
  animation.keys = std::move(keys);
  animation.active = true;
  try {
    runtime.animations.push_back(std::move(animation));
  } catch (...) {
    return Fail(ctx, WY_ERR_OUT_OF_MEMORY, "animation allocation failed", 1, "animation.create");
  }
  *out = runtime.animations.back().id;
  return WY_OK;
}

wy_status WY_CALL wy_animation_destroy(wy_context* ctx, wy_animation animation) {
  if (ctx == nullptr || animation == 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wy_status thread = wenyi::RequireOwnerThread(ctx, "animation.destroy");
  if (thread != WY_OK) {
    return thread;
  }
  wenyi::ComponentRuntime& runtime = wenyi::Runtime(ctx);
  if (runtime.dispatch_depth != 0) {
    return Fail(ctx, WY_ERR_REENTRANT, "cannot destroy an animation from a callback", 54,
                "animation.destroy");
  }
  for (size_t index = 0; index < runtime.animations.size(); ++index) {
    if (runtime.animations[index].id == animation && runtime.animations[index].active) {
      runtime.animations[index].active = false;
      runtime.animations.erase(runtime.animations.begin() + static_cast<ptrdiff_t>(index));
      return WY_OK;
    }
  }
  return Fail(ctx, WY_ERR_INVALID_HANDLE, "animation handle is invalid", 2, "animation.destroy");
}

wy_status WY_CALL wy_animation_play(wy_context* ctx, wy_animation animation) {
  if (ctx == nullptr || animation == 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wy_status thread = wenyi::RequireOwnerThread(ctx, "animation.play");
  if (thread != WY_OK) {
    return thread;
  }
  wenyi::ComponentAnimation* target = FindAnimation(ctx, animation);
  if (target == nullptr) {
    return Fail(ctx, WY_ERR_INVALID_HANDLE, "animation handle is invalid", 2, "animation.play");
  }
  if (target->state == WY_ANIMATION_STATE_COMPLETED ||
      target->state == WY_ANIMATION_STATE_STOPPED || target->state == WY_ANIMATION_STATE_IDLE) {
    target->elapsed_ms = 0.0;
    target->current_time_ms = 0;
    target->iteration = 0;
  }
  target->state = WY_ANIMATION_STATE_PLAYING;
  Lookup lookup;
  if (LookupComponent(ctx, target->target, "animation.play", &lookup) != WY_OK ||
      lookup.data == nullptr) {
    target->state = WY_ANIMATION_STATE_IDLE;
    return WY_ERR_INVALID_HANDLE;
  }
  const bool reduced_motion =
      ctx->system_theme_valid &&
      (ctx->system_theme.flags & static_cast<uint32_t>(WY_SYSTEM_THEME_REDUCED_MOTION)) != 0;
  if (reduced_motion) {
    target->elapsed_ms =
        static_cast<double>(target->delay_ms) + static_cast<double>(target->duration_ms);
    bool completed = false;
    const double normalized = NormalizedAt(*target, target->elapsed_ms, &completed);
    ApplyAnimationTime(lookup, *target, normalized);
    target->current_time_ms = target->duration_ms;
    target->state = WY_ANIMATION_STATE_COMPLETED;
    {
      const wy_node node = target->target;
      const uint64_t animation_id = target->id;
      wy_value payload = MakeU64(animation_id);
      wenyi::DispatchComponentEvent(ctx, node, WY_COMPONENT_EVENT_ANIMATION_COMPLETED, &payload,
                                    nullptr, nullptr, 0, 0);
    }
    ctx->dirty = true;
    return WY_OK;
  }
  const double normalized = NormalizedAt(*target, target->elapsed_ms, nullptr);
  if (target->elapsed_ms >= static_cast<double>(target->delay_ms) ||
      target->fill_mode == WY_ANIMATION_FILL_BACKWARDS ||
      target->fill_mode == WY_ANIMATION_FILL_BOTH) {
    ApplyAnimationTime(lookup, *target, normalized);
  }
  ctx->dirty = true;
  return WY_OK;
}

wy_status WY_CALL wy_animation_pause(wy_context* ctx, wy_animation animation) {
  if (ctx == nullptr || animation == 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wy_status thread = wenyi::RequireOwnerThread(ctx, "animation.pause");
  if (thread != WY_OK) {
    return thread;
  }
  wenyi::ComponentAnimation* target = FindAnimation(ctx, animation);
  if (target == nullptr) {
    return Fail(ctx, WY_ERR_INVALID_HANDLE, "animation handle is invalid", 2, "animation.pause");
  }
  if (target->state == WY_ANIMATION_STATE_PLAYING) {
    target->state = WY_ANIMATION_STATE_PAUSED;
  }
  return WY_OK;
}

wy_status WY_CALL wy_animation_stop(wy_context* ctx, wy_animation animation) {
  if (ctx == nullptr || animation == 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wy_status thread = wenyi::RequireOwnerThread(ctx, "animation.stop");
  if (thread != WY_OK) {
    return thread;
  }
  wenyi::ComponentAnimation* target = FindAnimation(ctx, animation);
  if (target == nullptr) {
    return Fail(ctx, WY_ERR_INVALID_HANDLE, "animation handle is invalid", 2, "animation.stop");
  }
  target->state = WY_ANIMATION_STATE_STOPPED;
  target->elapsed_ms = 0.0;
  target->current_time_ms = 0;
  target->iteration = 0;
  Lookup lookup;
  if (LookupComponent(ctx, target->target, "animation.stop", &lookup) == WY_OK) {
    ApplyAnimationTime(lookup, *target, NormalizedAt(*target, target->elapsed_ms, nullptr));
  }
  ctx->dirty = true;
  return WY_OK;
}

wy_status WY_CALL wy_animation_seek(wy_context* ctx, wy_animation animation, uint32_t time_ms) {
  if (ctx == nullptr || animation == 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wy_status thread = wenyi::RequireOwnerThread(ctx, "animation.seek");
  if (thread != WY_OK) {
    return thread;
  }
  wenyi::ComponentAnimation* target = FindAnimation(ctx, animation);
  if (target == nullptr) {
    return Fail(ctx, WY_ERR_INVALID_HANDLE, "animation handle is invalid", 2, "animation.seek");
  }
  const uint32_t clamped = std::min(time_ms, target->duration_ms);
  target->elapsed_ms = static_cast<double>(target->delay_ms) + static_cast<double>(clamped);
  target->current_time_ms = clamped;
  target->iteration = 0;
  if (target->state != WY_ANIMATION_STATE_PLAYING) {
    target->state = WY_ANIMATION_STATE_PAUSED;
  }
  Lookup lookup;
  if (LookupComponent(ctx, target->target, "animation.seek", &lookup) == WY_OK) {
    ApplyAnimationTime(lookup, *target, NormalizedAt(*target, target->elapsed_ms, nullptr));
  }
  ctx->dirty = true;
  return WY_OK;
}

wy_status WY_CALL wy_animation_get_info(wy_context* ctx, wy_animation animation,
                                        wy_animation_info* out) {
  if (ctx == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wy_status thread = wenyi::RequireOwnerThread(ctx, "animation.get_info");
  if (thread != WY_OK) {
    return thread;
  }
  if (out->struct_size < WY_ANIMATION_INFO_MIN_SIZE) {
    return WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  wenyi::ComponentAnimation* target = FindAnimation(ctx, animation);
  if (target == nullptr) {
    return Fail(ctx, WY_ERR_INVALID_HANDLE, "animation handle is invalid", 2, "animation.get_info");
  }
  wy_animation_info temp = {};
  temp.struct_size = WY_ANIMATION_INFO_MIN_SIZE;
  temp.state = target->state;
  temp.current_time_ms = target->current_time_ms;
  temp.duration_ms = target->duration_ms;
  temp.iteration = target->iteration;
  const uint32_t written = std::min<uint32_t>(out->struct_size, sizeof(temp));
  std::memcpy(out, &temp, written);
  out->struct_size = written;
  return WY_OK;
}

}  // extern "C"
