// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/internal.h"
#include "wenyi/wenyi.h"

#include <cstddef>
#include <cstring>

namespace {

void set_length(wy_length* value, wy_length_kind kind, float v) {
  value->kind = static_cast<int32_t>(kind);
  value->value = v;
}

// Initializes only the fields present in the caller's declared layout. Every
// baseline default lives below the legacy 268-byte boundary; newer extension
// fields default to zero through the bounded memset.
void InitStyleBase(wy_style* style, uint32_t limit) {
  if (style == nullptr || limit < wenyi::kWyStyleLegacySize) {
    return;
  }
  if (limit > sizeof(wy_style)) {
    limit = static_cast<uint32_t>(sizeof(wy_style));
  }
  std::memset(style, 0, limit);
  style->struct_size = limit;
  style->display = WY_DISPLAY_BLOCK;
  style->position = WY_POSITION_RELATIVE;
  style->box_sizing = WY_BOX_BORDER_BOX;
  set_length(&style->width, WY_LENGTH_AUTO, 0.0f);
  set_length(&style->height, WY_LENGTH_AUTO, 0.0f);
  set_length(&style->left, WY_LENGTH_AUTO, 0.0f);
  set_length(&style->top, WY_LENGTH_AUTO, 0.0f);
  set_length(&style->right, WY_LENGTH_AUTO, 0.0f);
  set_length(&style->bottom, WY_LENGTH_AUTO, 0.0f);
  set_length(&style->min_width, WY_LENGTH_AUTO, 0.0f);
  set_length(&style->min_height, WY_LENGTH_AUTO, 0.0f);
  set_length(&style->max_width, WY_LENGTH_AUTO, 0.0f);
  set_length(&style->max_height, WY_LENGTH_AUTO, 0.0f);
  set_length(&style->flex_basis, WY_LENGTH_AUTO, 0.0f);
  style->flex_shrink = 1.0f;
  style->align_items = WY_ALIGN_STRETCH;
  style->align_self = WY_ALIGN_AUTO;
  style->justify_content = WY_JUSTIFY_START;
  // Negative zero marks an unspecified gap while comparing equal to 0.0f and
  // keeping the built-in browser-like zero gap for raw style consumers.
  style->gap = -0.0f;
  style->overflow_x = WY_OVERFLOW_VISIBLE;
  style->overflow_y = WY_OVERFLOW_VISIBLE;
  style->opacity = 1.0f;
  style->transform[0] = 1.0f;
  style->transform[3] = 1.0f;
  style->blend_mode = WY_BLEND_SRC_OVER;
  style->blur_radius = 0.0f;
  style->shadow_color = wy_color{0, 0, 0, 0};
  style->shadow_offset_x = 0.0f;
  style->shadow_offset_y = 0.0f;
  style->shadow_blur = 0.0f;
}

}  // namespace

extern "C" {

uint32_t wy_version(void) { return WY_VERSION_PACKED; }

void wy_config_init(wy_config* config) {
  if (config == nullptr) {
    return;
  }
  std::memset(config, 0, sizeof(*config));
  config->struct_size = sizeof(*config);
  config->width = 800;
  config->height = 600;
  config->renderer = WY_RENDERER_AUTO;
  config->present_mode = WY_PRESENT_MODE_DEFAULT;
  config->allow_software_fallback = 1;
  config->max_frames_in_flight = 2;
  config->output_color_space = WY_OUTPUT_COLOR_SPACE_AUTO;
}

void wy_surface_desc_init(wy_surface_desc* desc) {
  if (desc == nullptr) {
    return;
  }
  std::memset(desc, 0, sizeof(*desc));
  desc->struct_size = sizeof(*desc);
  desc->present_mode = WY_PRESENT_MODE_DEFAULT;
}

void wy_style_init(wy_style* style) {
  if (style == nullptr) {
    return;
  }
  const uint32_t declared = style->struct_size;
  uint32_t limit = static_cast<uint32_t>(sizeof(wy_style));
  if (declared >= wenyi::kWyStyleLegacySize && declared <= sizeof(wy_style)) {
    limit = declared;
  }
  InitStyleBase(style, limit);
}

void wy_text_style_init(wy_text_style* style) {
  if (style == nullptr) {
    return;
  }
  std::memset(style, 0, sizeof(*style));
  style->struct_size = sizeof(*style);
  style->size = 16.0f;
  style->color = wy_color{0, 0, 0, 255};
  style->align = 0;
  style->wrap = 1;
  style->font_weight = 400;
  style->font_style = WY_FONT_STYLE_NORMAL;
}

void wy_canvas_desc_init(wy_canvas_desc* desc) {
  if (desc == nullptr) {
    return;
  }
  constexpr uint32_t kStyleOffset = static_cast<uint32_t>(offsetof(wy_canvas_desc, style));
  constexpr uint32_t kAntialiasOffset = static_cast<uint32_t>(offsetof(wy_canvas_desc, antialias));
  constexpr uint32_t kLegacyDescSize =
      sizeof(wy_canvas_desc) - (sizeof(wy_style) - wenyi::kWyStyleLegacySize);
  const uint32_t declared = desc->struct_size;
  uint32_t limit = static_cast<uint32_t>(sizeof(*desc));
  if (declared >= kLegacyDescSize && declared <= sizeof(*desc)) {
    limit = declared;
  }
  std::memset(desc, 0, limit);
  desc->struct_size = limit;
  const uint32_t style_limit =
      static_cast<uint32_t>(sizeof(wy_style)) - (static_cast<uint32_t>(sizeof(*desc)) - limit);
  if (style_limit >= kStyleOffset && limit >= kStyleOffset + wenyi::kWyStyleLegacySize) {
    InitStyleBase(&desc->style, style_limit);
    const uint32_t antialias_offset =
        limit - (static_cast<uint32_t>(sizeof(*desc)) - kAntialiasOffset);
    if (antialias_offset < limit) {
      reinterpret_cast<uint8_t*>(desc)[antialias_offset] = 1;
    }
  }
}

void wy_texture_desc_init(wy_texture_desc* desc) {
  if (desc == nullptr) {
    return;
  }
  std::memset(desc, 0, sizeof(*desc));
  desc->struct_size = sizeof(*desc);
  desc->format = WY_TEXTURE_RGBA8_UNORM;
}

}  // extern "C"
