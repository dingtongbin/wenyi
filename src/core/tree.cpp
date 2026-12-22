// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

#include "core/component_runtime.h"
#include "wenyi/wenyi.h"

namespace wenyi {
namespace {

constexpr uint32_t kMaxTextBytes = 1u << 24;

bool ValidLength(const wy_length& length) {
  if (length.kind < WY_LENGTH_AUTO || length.kind > WY_LENGTH_PERCENT) {
    return false;
  }
  return std::isfinite(length.value);
}

bool NonNegativeLength(const wy_length& length) {
  return ValidLength(length) && length.value >= 0.0f;
}

bool ValidAlign(wy_align align) { return align >= WY_ALIGN_START && align <= WY_ALIGN_AUTO; }

bool SameLength(const wy_length& a, const wy_length& b) {
  return a.kind == b.kind && a.value == b.value;
}

bool SameColor(const wy_color& a, const wy_color& b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

bool SameFloats(const float* a, const float* b, size_t count) {
  for (size_t index = 0; index < count; ++index) {
    if (a[index] != b[index]) {
      return false;
    }
  }
  return true;
}

// Layout only reads geometry, flow and text-metric fields. Paint consumes the
// remaining style fields (color, radius, opacity, transform, shadow, clip,
// z-order, cursor). Keeping the two sets separate lets hover/press/animation
// updates repaint without rebuilding the whole text layout.
bool SameLayoutStyle(const wy_style& a, const wy_style& b) {
  if (a.display != b.display || a.position != b.position || a.box_sizing != b.box_sizing ||
      !SameLength(a.width, b.width) || !SameLength(a.height, b.height) ||
      !SameLength(a.left, b.left) || !SameLength(a.top, b.top) || !SameLength(a.right, b.right) ||
      !SameLength(a.bottom, b.bottom) || !SameLength(a.min_width, b.min_width) ||
      !SameLength(a.min_height, b.min_height) || !SameLength(a.max_width, b.max_width) ||
      !SameLength(a.max_height, b.max_height) || !SameLength(a.flex_basis, b.flex_basis) ||
      !SameFloats(a.margin, b.margin, 4) || !SameFloats(a.padding, b.padding, 4) ||
      !SameFloats(a.border_width, b.border_width, 4) || a.gap != b.gap ||
      a.flex_grow != b.flex_grow || a.flex_shrink != b.flex_shrink ||
      a.align_items != b.align_items || a.align_self != b.align_self ||
      a.justify_content != b.justify_content) {
    return false;
  }
  return true;
}

bool SamePaintStyle(const wy_style& a, const wy_style& b) {
  for (int index = 0; index < 4; ++index) {
    if (!SameColor(a.border_colors[index], b.border_colors[index])) {
      return false;
    }
  }
  return SameColor(a.background, b.background) && SameColor(a.border_color, b.border_color) &&
         SameFloats(a.border_radius, b.border_radius, 4) && a.overflow_x == b.overflow_x &&
         a.overflow_y == b.overflow_y && a.opacity == b.opacity && a.z_index == b.z_index &&
         SameFloats(a.transform, b.transform, 6) && a.cursor == b.cursor &&
         a.blend_mode == b.blend_mode && a.blur_radius == b.blur_radius &&
         SameColor(a.shadow_color, b.shadow_color) && a.shadow_offset_x == b.shadow_offset_x &&
         a.shadow_offset_y == b.shadow_offset_y && a.shadow_blur == b.shadow_blur &&
         SameColor(a.shadow_ambient_color, b.shadow_ambient_color) &&
         a.shadow_ambient_offset_x == b.shadow_ambient_offset_x &&
         a.shadow_ambient_offset_y == b.shadow_ambient_offset_y &&
         a.shadow_ambient_blur == b.shadow_ambient_blur;
}

bool SameTextMetricsStyle(const wy_text_style& a, const wy_text_style& b) {
  return a.font == b.font && a.size == b.size && a.line_height == b.line_height &&
         a.letter_spacing == b.letter_spacing && a.wrap == b.wrap &&
         a.font_weight == b.font_weight && a.font_style == b.font_style &&
         std::strncmp(a.font_family, b.font_family, WY_FONT_FAMILY_MAX) == 0;
}

bool SameTextPaintStyle(const wy_text_style& a, const wy_text_style& b) {
  return SameColor(a.color, b.color) && a.align == b.align;
}

}  // namespace

bool ValidStruct(const void* data, size_t size) {
  if (data == nullptr) {
    return false;
  }
  uint32_t declared = 0;
  std::memcpy(&declared, data, sizeof(declared));
  return declared == 0 || declared >= size;
}

bool Finite(float value) { return std::isfinite(value); }

bool ValidateStyle(const wy_style& style) {
  if (!ValidStruct(&style, sizeof(style))) {
    return false;
  }
  if (style.display < WY_DISPLAY_BLOCK || style.display > WY_DISPLAY_NONE ||
      style.position < WY_POSITION_RELATIVE || style.position > WY_POSITION_ABSOLUTE ||
      style.box_sizing < WY_BOX_BORDER_BOX || style.box_sizing > WY_BOX_CONTENT_BOX) {
    return false;
  }
  if (!NonNegativeLength(style.width) || !NonNegativeLength(style.height) ||
      !NonNegativeLength(style.min_width) || !NonNegativeLength(style.min_height) ||
      !NonNegativeLength(style.max_width) || !NonNegativeLength(style.max_height) ||
      !NonNegativeLength(style.flex_basis) || !ValidLength(style.left) || !ValidLength(style.top) ||
      !ValidLength(style.right) || !ValidLength(style.bottom)) {
    return false;
  }
  for (int index = 0; index < 4; ++index) {
    if (!Finite(style.margin[index]) || !Finite(style.padding[index]) ||
        !Finite(style.border_width[index]) || !Finite(style.border_radius[index]) ||
        style.padding[index] < 0.0f || style.border_width[index] < 0.0f ||
        style.border_radius[index] < 0.0f) {
      return false;
    }
  }
  if (!Finite(style.gap) || !Finite(style.flex_grow) || !Finite(style.flex_shrink) ||
      !Finite(style.opacity) || !Finite(style.transform[0]) || !Finite(style.transform[1]) ||
      !Finite(style.transform[2]) || !Finite(style.transform[3]) || !Finite(style.transform[4]) ||
      !Finite(style.transform[5])) {
    return false;
  }
  if (style.gap < 0.0f || style.flex_grow < 0.0f || style.flex_shrink < 0.0f ||
      style.opacity < 0.0f || style.opacity > 1.0f || style.blur_radius < 0.0f ||
      style.shadow_blur < 0.0f || style.shadow_ambient_blur < 0.0f || !Finite(style.blur_radius) ||
      !Finite(style.shadow_offset_x) || !Finite(style.shadow_offset_y) ||
      !Finite(style.shadow_blur) || !Finite(style.shadow_ambient_offset_x) ||
      !Finite(style.shadow_ambient_offset_y) || !Finite(style.shadow_ambient_blur)) {
    return false;
  }
  if (style.blend_mode < WY_BLEND_SRC_OVER || style.blend_mode > WY_BLEND_OVERLAY) {
    return false;
  }
  if (style.transition_easing < WY_EASING_LINEAR || style.transition_easing > WY_EASING_STEP ||
      (style.transition_properties & ~WY_STYLE_TRANSITION_ALL) != 0 ||
      (style.transition_flags &
       ~(WY_STYLE_TRANSITION_FLAG_IGNORE_REDUCED_MOTION | WY_STYLE_FLAG_OPACITY_EXPLICIT)) != 0) {
    return false;
  }
  if (!ValidAlign(static_cast<wy_align>(style.align_items)) ||
      !ValidAlign(static_cast<wy_align>(style.align_self)) ||
      style.justify_content < WY_JUSTIFY_START || style.justify_content > WY_JUSTIFY_SPACE_AROUND ||
      style.overflow_x < WY_OVERFLOW_VISIBLE || style.overflow_x > WY_OVERFLOW_SCROLL ||
      style.overflow_y < WY_OVERFLOW_VISIBLE || style.overflow_y > WY_OVERFLOW_SCROLL) {
    return false;
  }
  return true;
}

bool CopyPublicStyleFromBuffer(const void* data, uint32_t available_bytes, wy_style* out) {
  if (data == nullptr || out == nullptr || available_bytes < sizeof(uint32_t)) {
    return false;
  }
  uint32_t declared = 0;
  std::memcpy(&declared, data, sizeof(declared));
  // A zero struct_size is the historical zero-initialized minimal style layout;
  // never read past its 268-byte footprint.
  uint32_t bytes = declared == 0 ? kWyStyleLegacySize : declared;
  if (bytes < kWyStyleLegacySize || bytes > available_bytes) {
    return false;
  }
  bytes = std::min<uint32_t>(bytes, static_cast<uint32_t>(sizeof(wy_style)));
  wy_style normalized = {};
  std::memcpy(&normalized, data, bytes);
  normalized.struct_size = sizeof(wy_style);
  *out = normalized;
  return true;
}

bool CopyPublicStyle(const wy_style& input, wy_style* out) {
  if (out == nullptr) {
    return false;
  }
  const uint32_t declared = input.struct_size;
  uint32_t bytes = declared == 0 ? kWyStyleLegacySize : declared;
  if (bytes < kWyStyleLegacySize) {
    return false;
  }
  bytes = std::min<uint32_t>(bytes, static_cast<uint32_t>(sizeof(wy_style)));
  wy_style normalized = {};
  std::memcpy(&normalized, &input, bytes);
  normalized.struct_size = sizeof(wy_style);
  *out = normalized;
  return true;
}

bool WritePublicStyle(const wy_style& style, wy_style* out) {
  if (out == nullptr || out->struct_size < kWyStyleLegacySize) {
    return false;
  }
  const uint32_t written =
      std::min<uint32_t>(out->struct_size, static_cast<uint32_t>(sizeof(wy_style)));
  wy_style temp = style;
  temp.struct_size = written;
  std::memcpy(out, &temp, written);
  return true;
}

bool ValidateTextStyle(const wy_text_style& style) {
  if (!ValidStruct(&style, sizeof(style))) {
    return false;
  }
  if (!Finite(style.size) || style.size <= 0.0f || !Finite(style.line_height) ||
      style.line_height < 0.0f || !Finite(style.letter_spacing)) {
    return false;
  }
  if (std::memchr(style.font_family, '\0', WY_FONT_FAMILY_MAX) == nullptr ||
      style.font_weight < 0 || style.font_weight > 1000 ||
      style.font_style < WY_FONT_STYLE_NORMAL || style.font_style > WY_FONT_STYLE_OBLIQUE) {
    return false;
  }
  return style.align >= 0 && style.align <= 2 && style.wrap >= 0 && style.wrap <= 2;
}

void CopyTextStyle(Node* node, const wy_text_style& style) {
  if (node == nullptr) {
    return;
  }
  AssignNodeTextStyle(*node, style);
}

bool ValidateCamera(const wy_camera& camera) {
  if (!ValidStruct(&camera, sizeof(camera))) {
    return false;
  }
  if (camera.projection < WY_PROJECTION_PERSPECTIVE ||
      camera.projection > WY_PROJECTION_ORTHOGRAPHIC) {
    return false;
  }
  for (int index = 0; index < 3; ++index) {
    if (!Finite(camera.position[index]) || !Finite(camera.target[index]) ||
        !Finite(camera.up[index])) {
      return false;
    }
  }
  if (!Finite(camera.fov_y_degrees) || camera.fov_y_degrees <= 0.0f ||
      camera.fov_y_degrees >= 180.0f || !Finite(camera.ortho_height) ||
      camera.ortho_height <= 0.0f || !Finite(camera.near_z) || !Finite(camera.far_z) ||
      camera.near_z <= 0.0f || camera.far_z <= camera.near_z) {
    return false;
  }
  return true;
}

bool ValidateTransform(const float transform[16]) {
  if (transform == nullptr) {
    return false;
  }
  for (int index = 0; index < 16; ++index) {
    if (!Finite(transform[index])) {
      return false;
    }
  }
  return true;
}

Node* FindNode(wy_context* ctx, wy_node id) {
  return ctx == nullptr ? nullptr : ctx->nodes.Get(id);
}

const Node* FindNode(const wy_context* ctx, wy_node id) {
  return ctx == nullptr ? nullptr : ctx->nodes.Get(id);
}

void MarkNodeDirty(wy_context* ctx, Node* node) {
  if (ctx == nullptr || node == nullptr || node->dirty) {
    return;
  }
  node->dirty = true;
  try {
    ctx->dirty_nodes.push_back(node->id);
  } catch (...) {
    // Commit falls back to a full node scan if tracking memory is exhausted.
    ctx->dirty_tracking_fallback = true;
  }
}

void MarkDirty(wy_context* ctx, wy_node id) {
  if (ctx == nullptr) {
    return;
  }
  InvalidateLayout(ctx);
  Node* node = FindNode(ctx, id);
  if (node != nullptr) {
    if (node->extras != nullptr) {
      node->extras->text_metrics.valid = false;
    }
    MarkNodeDirty(ctx, node);
  }
}

void InvalidateLayout(wy_context* ctx) {
  if (ctx == nullptr) {
    return;
  }
  ctx->layout_valid = false;
  ctx->dirty = true;
}

void MarkPaintDirty(wy_context* ctx, wy_node id) {
  if (ctx == nullptr) {
    return;
  }
  ctx->dirty = true;
  Node* node = FindNode(ctx, id);
  if (node != nullptr) {
    MarkNodeDirty(ctx, node);
  }
}

void SetError(wy_context* ctx, wy_status status, std::string_view message) noexcept {
  if (ctx == nullptr) {
    return;
  }
  ctx->last_error_status = status;
  ctx->last_error_domain = 3; /* WY_DOMAIN_STATE for legacy callers */
  ctx->last_error_code = static_cast<int32_t>(-status);
  ctx->last_error_severity = 2;
  ctx->last_error_detail = 0;
  ctx->last_error_operation.clear();
  try {
    ctx->last_error.assign(message);
  } catch (...) {
    // Error reporting must never throw across the C ABI.
  }
}

void SetStructuredError(wy_context* ctx, wy_status status, std::string_view message, int32_t domain,
                        int32_t code, int32_t severity, std::string_view operation) noexcept {
  if (ctx == nullptr) {
    return;
  }
  SetError(ctx, status, message);
  ctx->last_error_domain = domain;
  ctx->last_error_code = code;
  ctx->last_error_severity = severity;
  try {
    ctx->last_error_operation.assign(operation);
  } catch (...) {
  }
}

wy_node CreateNode(wy_context* ctx, wy_node parent, wy_node_kind kind, const wy_style* style) {
  if (ctx == nullptr) {
    return 0;
  }
  if (parent != 0 && FindNode(ctx, parent) == nullptr) {
    SetError(ctx, WY_ERR_INVALID_HANDLE, "parent node does not exist");
    return 0;
  }
  wy_style normalized_style = {};
  const wy_style* effective_style = nullptr;
  if (style != nullptr) {
    if (!CopyPublicStyle(*style, &normalized_style) || !ValidateStyle(normalized_style)) {
      SetError(ctx, WY_ERR_INVALID_ARGUMENT, "style is invalid");
      return 0;
    }
    effective_style = &normalized_style;
  }
  try {
    const wy_node id = ctx->nodes.Create(parent, kind, effective_style);
    if (id == 0) {
      SetError(ctx, WY_ERR_INVALID_STATE, "node allocation failed");
      return 0;
    }
    MarkDirty(ctx, id);
    A11yNotifyStructure(ctx, id);
    return id;
  } catch (...) {
    SetError(ctx, WY_ERR_OUT_OF_MEMORY, "node allocation failed");
    return 0;
  }
}

bool IsDescendant(const wy_context* ctx, wy_node ancestor, wy_node node) {
  if (ctx == nullptr || ancestor == 0 || node == 0) {
    return false;
  }
  const Node* current = FindNode(ctx, node);
  while (current != nullptr && current->parent != 0) {
    if (current->parent == ancestor) {
      return true;
    }
    current = FindNode(ctx, current->parent);
  }
  return false;
}

void DestroyNode(wy_context* ctx, wy_node id) {
  if (ctx == nullptr) {
    return;
  }
  if (wenyi::ComponentData* data = DataFor(ctx, id);
      data != nullptr && data->extension_ops != nullptr &&
      data->extension_ops->release_resources != nullptr) {
    data->extension_ops->release_resources(ctx, *data);
  }
  InvalidateComponentSubtree(ctx, id);
  ctx->nodes.Destroy(id);
  CompositeDispatchPendingEvents(ctx);
  InvalidateLayout(ctx);
  A11yNotifyStructure(ctx, id);
}

}  // namespace wenyi

extern "C" {

wy_node wy_box_create(wy_context* ctx, wy_node parent, const wy_style* style) {
  return wenyi::CreateNode(ctx, parent, WY_NODE_BOX, style);
}

wy_node wy_text_create(wy_context* ctx, wy_node parent, const char* utf8, uint32_t len,
                       const wy_text_style* text_style) {
  if (utf8 == nullptr && len != 0) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "text pointer is null");
    return 0;
  }
  if (len > wenyi::kMaxTextBytes) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "text is too large");
    return 0;
  }
  if (text_style != nullptr && !wenyi::ValidateTextStyle(*text_style)) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "text style is invalid");
    return 0;
  }
  const wy_node id = wenyi::CreateNode(ctx, parent, WY_NODE_TEXT, nullptr);
  wenyi::Node* node = wenyi::FindNode(ctx, id);
  if (node == nullptr) {
    return 0;
  }
  if (text_style != nullptr) {
    wenyi::CopyTextStyle(node, *text_style);
  }
  try {
    node->text.assign(utf8 == nullptr ? "" : utf8, len);
  } catch (...) {
    try {
      ctx->nodes.Destroy(id);
    } catch (...) {
    }
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy text");
    return 0;
  }
  wenyi::MarkDirty(ctx, id);
  return id;
}

wy_node wy_canvas_create(wy_context* ctx, wy_node parent, const wy_canvas_desc* desc) {
  wy_style style = {};
  if (desc != nullptr) {
    constexpr uint32_t kStyleOffset = static_cast<uint32_t>(offsetof(wy_canvas_desc, style));
    constexpr uint32_t kLegacyDescSize =
        sizeof(wy_canvas_desc) - (sizeof(wy_style) - wenyi::kWyStyleLegacySize);
    const uint32_t declared = desc->struct_size;
    if (declared != 0 && declared < kLegacyDescSize) {
      wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "canvas descriptor is invalid");
      return 0;
    }
    uint32_t limit = static_cast<uint32_t>(sizeof(*desc));
    if (declared >= kLegacyDescSize && declared <= sizeof(*desc)) {
      limit = declared;
    }
    const uint32_t style_available =
        static_cast<uint32_t>(sizeof(wy_style)) - (static_cast<uint32_t>(sizeof(*desc)) - limit);
    if (limit < kStyleOffset + wenyi::kWyStyleLegacySize ||
        !wenyi::CopyPublicStyleFromBuffer(reinterpret_cast<const uint8_t*>(desc) + kStyleOffset,
                                          style_available, &style)) {
      wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "canvas style is invalid");
      return 0;
    }
  } else {
    wy_style_init(&style, sizeof(style));
  }
  return wenyi::CreateNode(ctx, parent, WY_NODE_CANVAS, &style);
}

wy_node wy_image_node_create(wy_context* ctx, wy_node parent, wy_texture texture, wy_rect src,
                             uint8_t fit) {
  if (ctx == nullptr) {
    return 0;
  }
  if (texture != 0 && ctx->textures.Get(texture) == nullptr) {
    wenyi::SetError(ctx, WY_ERR_INVALID_HANDLE, "image texture does not exist");
    return 0;
  }
  if (!wenyi::Finite(src.x) || !wenyi::Finite(src.y) || !wenyi::Finite(src.w) ||
      !wenyi::Finite(src.h) || src.w < 0.0f || src.h < 0.0f) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "image source rect is invalid");
    return 0;
  }
  const wy_node id = wenyi::CreateNode(ctx, parent, WY_NODE_IMAGE, nullptr);
  wenyi::Node* node = wenyi::FindNode(ctx, id);
  if (node != nullptr) {
    node->Extras().texture = texture;
    node->Extras().image_src = src;
    node->Extras().image_fit = fit;
  }
  return id;
}

wy_status wy_node_set_style(wy_context* ctx, wy_node id, const wy_style* style) {
  wenyi::Node* node = wenyi::FindNode(ctx, id);
  if (node == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  wy_style next = {};
  if (style == nullptr || !wenyi::CopyPublicStyle(*style, &next) || !wenyi::ValidateStyle(next)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const bool layout_changed = !wenyi::SameLayoutStyle(node->style, next);
  const bool paint_changed = !wenyi::SamePaintStyle(node->style, next);
  if (!layout_changed && !paint_changed) {
    return WY_OK;
  }
  const bool transform_changed = !wenyi::SameFloats(node->style.transform, next.transform, 6);
  node->style = next;
  wenyi::RefreshPaintFlags(*node);
  if (layout_changed) {
    wenyi::MarkDirty(ctx, id);
  } else {
    wenyi::MarkPaintDirty(ctx, id);
    if (transform_changed && ctx->layout_valid) {
      // A transform-only raw style assignment keeps the retained layout valid
      // but changes scene-space caret/IME and anchored overlay geometry.
      wenyi::SyncInputCaretMetrics(ctx);
      wenyi::SyncOverlayPlacements(ctx);
      wenyi::SyncComponentLayoutEvents(ctx);
    }
  }
  return WY_OK;
}

wy_status wy_node_set_text(wy_context* ctx, wy_node id, const char* utf8, uint32_t len) {
  wenyi::Node* node = wenyi::FindNode(ctx, id);
  if (node == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (utf8 == nullptr && len != 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (len > wenyi::kMaxTextBytes) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  // Retained-mode setters are state assignments, not invalidation requests.
  // Repeating the same text (for example a throttled status readout) must not
  // dirty the node or the context.
  if (node->text.size() == len && (len == 0 || std::memcmp(node->text.data(), utf8, len) == 0)) {
    return WY_OK;
  }
  try {
    node->text.assign(utf8 == nullptr ? "" : utf8, len);
  } catch (...) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy text");
    return WY_ERR_OUT_OF_MEMORY;
  }
  wenyi::MarkDirty(ctx, id);
  wenyi::A11yNotifyStructure(ctx, id);
  return WY_OK;
}

wy_status wy_node_set_text_style(wy_context* ctx, wy_node id, const wy_text_style* style) {
  wenyi::Node* node = wenyi::FindNode(ctx, id);
  if (node == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (style == nullptr || !wenyi::ValidateTextStyle(*style)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_text_style next = *style;
  next.struct_size = sizeof(next);
  const wy_text_style current = wenyi::ToPublicTextStyle(*node);
  const bool metrics_changed = !wenyi::SameTextMetricsStyle(current, next);
  const bool paint_changed = !wenyi::SameTextPaintStyle(current, next);
  if (!metrics_changed && !paint_changed) {
    return WY_OK;
  }
  wenyi::AssignNodeTextStyle(*node, next);
  if (metrics_changed) {
    wenyi::MarkDirty(ctx, id);
  } else {
    wenyi::MarkPaintDirty(ctx, id);
  }
  return WY_OK;
}

wy_status wy_node_set_visible(wy_context* ctx, wy_node id, uint8_t visible) {
  wenyi::Node* node = wenyi::FindNode(ctx, id);
  if (node == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  const bool next = visible != 0;
  if (node->visible == next) {
    return WY_OK;
  }
  node->visible = next;
  wenyi::MarkPaintDirty(ctx, id);
  wenyi::A11yNotifyStructure(ctx, id);
  return WY_OK;
}

wy_status wy_node_set_enabled(wy_context* ctx, wy_node id, uint8_t enabled) {
  wenyi::Node* node = wenyi::FindNode(ctx, id);
  if (node == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  const bool next = enabled != 0;
  if (node->enabled == next) {
    return WY_OK;
  }
  node->enabled = next;
  wenyi::MarkPaintDirty(ctx, id);
  wenyi::A11yNotifyStructure(ctx, id);
  return WY_OK;
}

wy_status wy_node_set_focus(wy_context* ctx, wy_node id, uint8_t focused) {
  wenyi::Node* node = wenyi::FindNode(ctx, id);
  if (node == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (focused != 0) {
    wenyi::FocusNode(ctx, id);
  } else if (ctx != nullptr && ctx->focused == id) {
    wenyi::FocusNode(ctx, 0);
  } else {
    node->focused = false;
    wenyi::MarkDirty(ctx, id);
  }
  return WY_OK;
}

wy_status wy_context_focus_next(wy_context* ctx, int32_t direction) {
  if (ctx == nullptr || direction == 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  std::vector<wy_node> focusable;
  const wy_node trapping_popup = wenyi::TopTrappingOverlayLayer(ctx);
  ctx->nodes.ForEach([&](const wenyi::Node& node) {
    if (node.alive && node.visible && node.enabled && node.style.display != WY_DISPLAY_NONE &&
        (node.a11y_flags & WY_A11Y_FOCUSABLE) != 0 &&
        wenyi::PresenceNodeInteractive(ctx, node.id) &&
        (trapping_popup == 0 || node.id == trapping_popup ||
         wenyi::IsDescendant(ctx, trapping_popup, node.id))) {
      focusable.push_back(node.id);
    }
  });
  if (trapping_popup != 0 && focusable.size() > 1) {
    std::vector<wy_node> descendants;
    descendants.reserve(focusable.size());
    for (wy_node id : focusable) {
      if (id != trapping_popup) {
        descendants.push_back(id);
      }
    }
    if (!descendants.empty()) {
      focusable = std::move(descendants);
    }
  }
  if (focusable.empty()) {
    wenyi::FocusNode(ctx, trapping_popup != 0 ? trapping_popup : 0);
    return WY_OK;
  }
  size_t index = focusable.size();
  for (size_t current = 0; current < focusable.size(); ++current) {
    if (focusable[current] == ctx->focused) {
      index = current;
      break;
    }
  }
  if (index == focusable.size()) {
    index = direction > 0 ? 0 : focusable.size() - 1;
  } else if (direction > 0) {
    index = (index + 1) % focusable.size();
  } else {
    index = (index + focusable.size() - 1) % focusable.size();
  }
  wenyi::FocusNode(ctx, focusable[index]);
  return WY_OK;
}

wy_status wy_node_set_debug_name(wy_context* ctx, wy_node id, const char* utf8) {
  wenyi::Node* node = wenyi::FindNode(ctx, id);
  if (node == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  const size_t length = wenyi::BoundedCStringLength(utf8);
  if (length > wenyi::kMaxPublicStringBytes) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "debug name is too large");
    return WY_ERR_INVALID_ARGUMENT;
  }
  try {
    node->MutableDebugName().assign(utf8 == nullptr ? "" : utf8, length);
  } catch (...) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy debug name");
    return WY_ERR_OUT_OF_MEMORY;
  }
  return WY_OK;
}

wy_status wy_node_set_lazy(wy_context* ctx, wy_node id, wy_lazy_policy policy,
                           float prefetch_margin) {
  wenyi::Node* node = wenyi::FindNode(ctx, id);
  if (node == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  int32_t policy_value = 0;
  std::memcpy(&policy_value, &policy, sizeof(policy_value));
  if (policy_value < WY_LAZY_NORMAL || policy_value > WY_LAZY_VIRTUALIZED ||
      !wenyi::Finite(prefetch_margin) || prefetch_margin < 0.0f) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  node->lazy_policy = policy;
  node->lazy_margin = prefetch_margin;
  wenyi::MarkDirty(ctx, id);
  return WY_OK;
}

wy_status wy_node_set_estimated_size(wy_context* ctx, wy_node id, float width, float height) {
  wenyi::Node* node = wenyi::FindNode(ctx, id);
  if (node == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (!wenyi::Finite(width) || !wenyi::Finite(height) || width < 0.0f || height < 0.0f) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  node->estimated_width = width;
  node->estimated_height = height;
  wenyi::MarkDirty(ctx, id);
  return WY_OK;
}

wy_rect wy_node_get_layout(wy_context* ctx, wy_node id) {
  const wenyi::Node* node = wenyi::FindNode(ctx, id);
  return node == nullptr ? wy_rect{} : node->layout;
}

uint8_t wy_node_is_visible(wy_context* ctx, wy_node id) {
  const wenyi::Node* node = wenyi::FindNode(ctx, id);
  return node != nullptr && node->visible && node->style.display != WY_DISPLAY_NONE ? 1 : 0;
}

void wy_node_destroy(wy_context* ctx, wy_node id) {
  wenyi::Node* node = wenyi::FindNode(ctx, id);
  if (node == nullptr || ctx->nodes.IsRoot(id)) {
    return;
  }
  try {
    wenyi::DestroyNode(ctx, id);
  } catch (...) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to destroy node");
  }
}

}  // extern "C"
