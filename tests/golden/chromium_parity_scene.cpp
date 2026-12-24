// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Renders the deterministic self-drawn parity scene used by the offline
// Chromium reference gate. The scene mirrors tests/golden/chromium_parity_scene.html
// and exercises layout boxes, rounded borders, shadows, gradients, clips,
// transforms, opacity, blend modes, images and embedded Inter text.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace {

constexpr int kWidth = 640;
constexpr int kHeight = 480;

bool WriteFile(const char* path, const void* data, size_t size) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  if (!file) {
    return false;
  }
  file.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
  return file.good();
}

wy_style StyleWithRect(float x, float y, float w, float h, wy_color background) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = x;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = y;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = w;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = h;
  style.background = background;
  return style;
}

void FillRect(wy_canvas* canvas, float x, float y, float w, float h, wy_color color) {
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{x, y, w, h}, 0.0f, 0.0f);
  wy_canvas_fill(canvas, color, WY_FILL_NONZERO);
}

void FillRounded(wy_canvas* canvas, float x, float y, float w, float h, float radius,
                 wy_color color) {
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{x, y, w, h}, radius, radius);
  wy_canvas_fill(canvas, color, WY_FILL_NONZERO);
}

bool BuildScene(wy_context* ctx, wy_node* layout_box, wy_node cells[3], wy_texture* out_texture) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{8, 12, 24, 255};
  if (wy_node_set_style(ctx, wy_context_root(ctx), &root_style) != WY_OK) {
    return false;
  }

  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = static_cast<float>(kWidth);
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = static_cast<float>(kHeight);
  const wy_node canvas_node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  if (canvas == nullptr) {
    return false;
  }

  // Rounded rect with a 6 px border and a soft box shadow.
  wy_canvas_set_shadow(canvas, 0.0f, 6.0f, 12.0f, wy_color{0, 0, 0, 140});
  FillRounded(canvas, 196.0f, 60.0f, 92.0f, 88.0f, 24.0f, wy_color{248, 250, 252, 255});
  wy_canvas_set_shadow(canvas, 0.0f, 0.0f, 0.0f, wy_color{0, 0, 0, 0});
  FillRounded(canvas, 202.0f, 66.0f, 80.0f, 76.0f, 18.0f, wy_color{14, 165, 233, 255});

  // Three-stop linear gradient matching the SVG userSpaceOnUse gradient.
  const wy_gradient_stop stops[3] = {
      {0.0f, wy_color{250, 204, 21, 255}},
      {0.5f, wy_color{239, 68, 68, 255}},
      {1.0f, wy_color{59, 130, 246, 255}},
  };
  wy_gradient gradient = {};
  gradient.struct_size = sizeof(gradient);
  gradient.type = WY_GRADIENT_LINEAR;
  gradient.spread = WY_GRADIENT_PAD;
  gradient.start = wy_point{346.0f, 52.0f};
  gradient.end = wy_point{450.0f, 156.0f};
  gradient.stops = stops;
  gradient.stop_count = 3;
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{346.0f, 52.0f, 104.0f, 104.0f}, 20.0f, 20.0f);
  wy_canvas_fill_gradient(canvas, &gradient, WY_FILL_NONZERO);

  // Circular path clip over two full-bleed bands.
  wy_canvas_save(canvas);
  wy_canvas_begin_path(canvas);
  wy_canvas_circle(canvas, 554.0f, 104.0f, 52.0f);
  wy_canvas_clip(canvas, WY_FILL_NONZERO);
  FillRect(canvas, 492.0f, 44.0f, 124.0f, 70.0f, wy_color{249, 115, 22, 255});
  FillRect(canvas, 492.0f, 114.0f, 124.0f, 60.0f, wy_color{59, 130, 246, 255});
  wy_canvas_restore(canvas);

  // 18 degree rotation around the tile center, matching the SVG transform.
  wy_canvas_save(canvas);
  wy_canvas_translate(canvas, 86.0f, 288.0f);
  wy_canvas_rotate(canvas, 0.3141592653589793f);
  wy_canvas_translate(canvas, -86.0f, -288.0f);
  FillRounded(canvas, 41.0f, 253.0f, 90.0f, 70.0f, 16.0f, wy_color{232, 121, 249, 255});
  FillRounded(canvas, 61.0f, 279.0f, 50.0f, 18.0f, 9.0f, wy_color{17, 24, 39, 255});
  wy_canvas_restore(canvas);

  // Half-opacity overlay on an opaque rounded rect.
  FillRounded(canvas, 196.0f, 248.0f, 92.0f, 80.0f, 12.0f, wy_color{239, 68, 68, 255});
  wy_canvas_set_opacity(canvas, 0.5f);
  FillRounded(canvas, 218.0f, 270.0f, 92.0f, 80.0f, 12.0f, wy_color{59, 130, 246, 255});
  wy_canvas_set_opacity(canvas, 1.0f);

  // Multiply, screen and overlay bands matching CSS mix-blend-mode.
  FillRect(canvas, 344.0f, 232.0f, 108.0f, 36.0f, wy_color{192, 132, 252, 255});
  wy_canvas_set_blend(canvas, WY_BLEND_MULTIPLY);
  FillRect(canvas, 344.0f, 232.0f, 108.0f, 36.0f, wy_color{74, 222, 128, 255});
  wy_canvas_set_blend(canvas, WY_BLEND_SRC_OVER);

  FillRect(canvas, 344.0f, 278.0f, 108.0f, 36.0f, wy_color{249, 115, 22, 255});
  wy_canvas_set_blend(canvas, WY_BLEND_SCREEN);
  FillRect(canvas, 344.0f, 278.0f, 108.0f, 36.0f, wy_color{56, 189, 248, 255});
  wy_canvas_set_blend(canvas, WY_BLEND_SRC_OVER);

  FillRect(canvas, 344.0f, 324.0f, 108.0f, 36.0f, wy_color{100, 116, 139, 255});
  wy_canvas_set_blend(canvas, WY_BLEND_OVERLAY);
  FillRect(canvas, 344.0f, 324.0f, 108.0f, 36.0f, wy_color{244, 63, 94, 255});
  wy_canvas_set_blend(canvas, WY_BLEND_SRC_OVER);

  // 4x4 nearest-neighbour texture matching the HTML data URL PNG.
  const uint8_t texels[4 * 4 * 4] = {
      239, 68,  68,  255, 34,  197, 94,  255, 250, 204, 21,  255, 59,  130, 246, 255,
      250, 204, 21,  255, 59,  130, 246, 255, 239, 68,  68,  255, 34,  197, 94,  255,
      34,  197, 94,  255, 239, 68,  68,  255, 59,  130, 246, 255, 250, 204, 21,  255,
      59,  130, 246, 255, 250, 204, 21,  255, 34,  197, 94,  255, 239, 68,  68,  255,
  };
  wy_texture_desc texture_desc = {};
  wy_texture_desc_init(&texture_desc);
  texture_desc.pixels = texels;
  texture_desc.width = 4;
  texture_desc.height = 4;
  texture_desc.stride = 16;
  texture_desc.format = WY_TEXTURE_RGBA8_UNORM;
  const wy_texture texture = wy_texture_create(ctx, &texture_desc);
  if (texture == 0) {
    wy_canvas_end(canvas);
    return false;
  }
  *out_texture = texture;
  wy_canvas_draw_image(canvas, texture, wy_rect{506.0f, 240.0f, 96.0f, 96.0f},
                       wy_rect{0.0f, 0.0f, 4.0f, 4.0f}, wy_color{255, 255, 255, 255},
                       WY_IMAGE_NEAREST);

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.color = wy_color{255, 255, 255, 255};
  text_style.size = 28.0f;
  wy_canvas_draw_text(canvas, "Parity scene", 12, wy_point{24.0f, 428.0f}, &text_style);
  text_style.size = 20.0f;
  wy_canvas_draw_text(canvas, "Chrome reference", 16, wy_point{360.0f, 428.0f}, &text_style);
  wy_canvas_end(canvas);

  // Flex row layout boxes: 138x100 border-box with 2 px border, 8 px padding
  // and 8 px gaps; the three rounded cells split the 102 px content width
  // into 34 px integer cells so layout snapping has no fractional ambiguity.
  wy_style layout_style = StyleWithRect(16.0f, 24.0f, 138.0f, 100.0f, wy_color{17, 24, 39, 255});
  layout_style.display = WY_DISPLAY_ROW;
  layout_style.gap = 8.0f;
  for (int index = 0; index < 4; ++index) {
    layout_style.padding[index] = 8.0f;
    layout_style.border_width[index] = 2.0f;
  }
  layout_style.border_color = wy_color{229, 231, 235, 255};
  *layout_box = wy_box_create(ctx, wy_context_root(ctx), &layout_style);
  if (*layout_box == 0) {
    return false;
  }
  wy_node_set_debug_name(ctx, *layout_box, "parity-layout");
  const wy_color cell_colors[3] = {
      wy_color{239, 68, 68, 255},
      wy_color{34, 197, 94, 255},
      wy_color{59, 130, 246, 255},
  };
  for (int index = 0; index < 3; ++index) {
    wy_style cell_style = {};
    wy_style_init(&cell_style, sizeof(cell_style));
    cell_style.flex_grow = 1.0f;
    cell_style.flex_shrink = 1.0f;
    cell_style.flex_basis.kind = WY_LENGTH_PX;
    cell_style.flex_basis.value = 0.0f;
    for (float& radius : cell_style.border_radius) {
      radius = 8.0f;
    }
    cell_style.background = cell_colors[index];
    cells[index] = wy_box_create(ctx, *layout_box, &cell_style);
    if (cells[index] == 0) {
      return false;
    }
    char name[16] = {};
    std::snprintf(name, sizeof(name), "cell-%d", index);
    wy_node_set_debug_name(ctx, cells[index], name);
  }
  return true;
}

bool BuildVariantScene(wy_context* ctx, const std::string& variant) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  const bool high_contrast = variant == "high-contrast";
  const bool light = variant == "light";
  const bool compact = variant == "compact";
  const bool density = variant == "comfortable" || variant == "compact";
  const bool rtl = variant == "rtl" || variant == "rtl-ltr";
  const wy_color background = high_contrast ? wy_color{0, 0, 0, 255}
                              : light       ? wy_color{245, 245, 245, 255}
                                            : wy_color{15, 23, 42, 255};
  root_style.background = background;
  if (wy_node_set_style(ctx, wy_context_root(ctx), &root_style) != WY_OK) {
    return false;
  }
  if (variant == "scripts") {
    wy_style blur_style = {};
    wy_style_init(&blur_style, sizeof(blur_style));
    blur_style.position = WY_POSITION_ABSOLUTE;
    blur_style.left.kind = WY_LENGTH_PX;
    blur_style.left.value = 488.0f;
    blur_style.top.kind = WY_LENGTH_PX;
    blur_style.top.value = 104.0f;
    blur_style.width.kind = WY_LENGTH_PX;
    blur_style.width.value = 120.0f;
    blur_style.height.kind = WY_LENGTH_PX;
    blur_style.height.value = 84.0f;
    blur_style.background = wy_color{249, 115, 22, 255};
    for (int corner = 0; corner < 4; ++corner) {
      blur_style.border_radius[corner] = 18.0f;
    }
    blur_style.blur_radius = 4.0f;
    if (wy_box_create(ctx, wy_context_root(ctx), &blur_style) == 0) {
      return false;
    }
    wy_canvas_desc canvas_desc = {};
    wy_canvas_desc_init(&canvas_desc, sizeof(canvas_desc));
    canvas_desc.style.width.kind = WY_LENGTH_PX;
    canvas_desc.style.width.value = 640.0f;
    canvas_desc.style.height.kind = WY_LENGTH_PX;
    canvas_desc.style.height.value = 480.0f;
    wy_canvas* canvas =
        wy_canvas_begin(ctx, wy_canvas_create(ctx, wy_context_root(ctx), &canvas_desc));
    if (canvas == nullptr) {
      return false;
    }
    const wy_gradient_stop stops[2] = {{0.0f, {37, 99, 235, 255}}, {1.0f, {14, 165, 233, 255}}};
    wy_gradient gradient = {};
    gradient.struct_size = sizeof(gradient);
    gradient.type = WY_GRADIENT_LINEAR;
    gradient.spread = WY_GRADIENT_PAD;
    gradient.start = wy_point{32.0f, 24.0f};
    gradient.end = wy_point{608.0f, 24.0f};
    gradient.stops = stops;
    gradient.stop_count = 2;
    wy_canvas_begin_path(canvas);
    wy_canvas_rect(canvas, wy_rect{32.0f, 24.0f, 576.0f, 48.0f}, 14.0f, 14.0f);
    wy_canvas_fill_gradient(canvas, &gradient, WY_FILL_NONZERO);

    wy_stroke outline = {};
    outline.struct_size = sizeof(outline);
    outline.width = 1.0f;
    outline.color = wy_color{255, 255, 255, 255};
    outline.cap = WY_CAP_ROUND;
    outline.join = WY_JOIN_ROUND;
    outline.miter_limit = 4.0f;
    wy_canvas_begin_path(canvas);
    wy_canvas_rect(canvas, wy_rect{32.0f, 24.0f, 576.0f, 48.0f}, 14.0f, 14.0f);
    wy_canvas_stroke(canvas, &outline);

    wy_stroke curve = outline;
    curve.width = 1.5f;
    curve.color = wy_color{241, 245, 249, 255};
    wy_canvas_begin_path(canvas);
    wy_canvas_circle(canvas, 64.0f, 128.0f, 18.0f);
    wy_canvas_stroke(canvas, &curve);
    wy_canvas_begin_path(canvas);
    wy_canvas_move_to(canvas, 46.0f, 136.0f);
    wy_canvas_line_to(canvas, 58.0f, 116.0f);
    wy_canvas_line_to(canvas, 72.0f, 132.0f);
    wy_canvas_line_to(canvas, 86.0f, 108.0f);
    wy_canvas_stroke(canvas, &curve);

    const char title_text[] = "wenyi multi-DPI";
    const char latin_text[] = "Latin café 0123456789";
    const char mixed_ltr_text[] = "中文 العربية עברית café";
    const char mixed_rtl_text[] = "العربية עברית 中文 Latin";
    const char emoji_text[] = "emoji ☺ ✓ ♥ 😀 🚀";
    const char cjk_text[] = "中文 日本語 한국어";
    wy_text_style text_style = {};
    wy_text_style_init(&text_style);
    text_style.size = 24.0f;
    text_style.color = wy_color{255, 255, 255, 255};
    wy_canvas_draw_text(canvas, title_text, static_cast<uint32_t>(sizeof(title_text) - 1),
                        wy_point{48.0f, 56.0f}, &text_style);
    text_style.size = 22.0f;
    text_style.color = wy_color{241, 245, 249, 255};
    wy_canvas_draw_text(canvas, latin_text, static_cast<uint32_t>(sizeof(latin_text) - 1),
                        wy_point{120.0f, 140.0f}, &text_style);
    wy_canvas_draw_text(canvas, mixed_ltr_text, static_cast<uint32_t>(sizeof(mixed_ltr_text) - 1),
                        wy_point{48.0f, 196.0f}, &text_style);
    wy_canvas_draw_text(canvas, mixed_rtl_text, static_cast<uint32_t>(sizeof(mixed_rtl_text) - 1),
                        wy_point{48.0f, 244.0f}, &text_style);
    text_style.size = 24.0f;
    wy_canvas_draw_text(canvas, emoji_text, static_cast<uint32_t>(sizeof(emoji_text) - 1),
                        wy_point{48.0f, 300.0f}, &text_style);
    text_style.size = 22.0f;
    wy_canvas_draw_text(canvas, cjk_text, static_cast<uint32_t>(sizeof(cjk_text) - 1),
                        wy_point{48.0f, 352.0f}, &text_style);

    wy_canvas_begin_path(canvas);
    wy_canvas_circle(canvas, 64.0f, 408.0f, 26.0f);
    wy_canvas_stroke(canvas, &curve);
    wy_canvas_begin_path(canvas);
    wy_canvas_circle(canvas, 124.0f, 408.0f, 18.0f);
    wy_canvas_stroke(canvas, &curve);
    wy_canvas_end(canvas);
    return true;
  }
  if (rtl) {
    const wy_color anchor_color =
        high_contrast ? wy_color{255, 255, 255, 255} : wy_color{59, 130, 246, 255};
    const wy_color panel_color =
        high_contrast ? wy_color{255, 255, 0, 255} : wy_color{34, 197, 94, 255};
    wy_style anchor_style = {};
    wy_style_init(&anchor_style, sizeof(anchor_style));
    anchor_style.position = WY_POSITION_ABSOLUTE;
    anchor_style.left.kind = WY_LENGTH_PX;
    anchor_style.left.value = 140.0f;
    anchor_style.top.kind = WY_LENGTH_PX;
    anchor_style.top.value = 90.0f;
    anchor_style.width.kind = WY_LENGTH_PX;
    anchor_style.width.value = 360.0f;
    anchor_style.height.kind = WY_LENGTH_PX;
    anchor_style.height.value = 64.0f;
    anchor_style.background = anchor_color;
    anchor_style.border_radius[0] = 16.0f;
    anchor_style.border_radius[1] = 16.0f;
    anchor_style.border_radius[2] = 16.0f;
    anchor_style.border_radius[3] = 16.0f;
    wy_component_desc anchor_desc = wy_component_desc_zero();
    anchor_desc.type_id = WY_TYPE_CONTAINER;
    anchor_desc.parent = wy_context_root(ctx);
    anchor_desc.style = &anchor_style;
    wy_component anchor = 0;
    if (wy_component_create(ctx, &anchor_desc, &anchor) != WY_OK) {
      return false;
    }
    wy_component_desc popup_desc = wy_component_desc_zero();
    popup_desc.type_id = WY_TYPE_POPUP;
    popup_desc.parent = wy_context_root(ctx);
    wy_component popup = 0;
    if (wy_component_create(ctx, &popup_desc, &popup) != WY_OK) {
      return false;
    }
    wy_style content_style = {};
    wy_style_init(&content_style, sizeof(content_style));
    content_style.width.kind = WY_LENGTH_PX;
    content_style.width.value = 280.0f;
    content_style.height.kind = WY_LENGTH_PX;
    content_style.height.value = 120.0f;
    content_style.background = panel_color;
    content_style.border_radius[0] = 16.0f;
    content_style.border_radius[1] = 16.0f;
    content_style.border_radius[2] = 16.0f;
    content_style.border_radius[3] = 16.0f;
    wy_component_desc content_desc = wy_component_desc_zero();
    content_desc.type_id = WY_TYPE_CONTAINER;
    content_desc.parent = popup;
    content_desc.style = &content_style;
    wy_component content = 0;
    if (wy_component_create(ctx, &content_desc, &content) != WY_OK) {
      return false;
    }
    if (wy_component_set_handle(ctx, popup, WY_PROP_ANCHOR, anchor) != WY_OK ||
        wy_component_set_i64(ctx, popup, WY_PROP_PLACEMENT, WY_POPUP_PLACEMENT_BOTTOM_START) !=
            WY_OK ||
        wy_component_set_bool(ctx, popup, WY_PROP_OVERLAY_RTL, variant == "rtl" ? 1 : 0) != WY_OK ||
        wy_component_invoke(ctx, popup, WY_ACTION_SHOW, nullptr, 0, nullptr) != WY_OK) {
      return false;
    }
    return true;
  }
  if (density) {
    wy_style row = {};
    wy_style_init(&row, sizeof(row));
    row.position = WY_POSITION_ABSOLUTE;
    row.left.kind = WY_LENGTH_PX;
    row.left.value = 60.0f;
    row.top.kind = WY_LENGTH_PX;
    row.top.value = 80.0f;
    row.width.kind = WY_LENGTH_PX;
    row.width.value = 520.0f;
    row.height.kind = WY_LENGTH_PX;
    row.height.value = compact ? 140.0f : 200.0f;
    row.display = WY_DISPLAY_ROW;
    row.gap = compact ? 12.0f : 24.0f;
    row.background = light ? wy_color{255, 255, 255, 255} : wy_color{30, 41, 59, 255};
    row.border_color = high_contrast ? wy_color{255, 255, 255, 255} : wy_color{148, 163, 184, 255};
    for (int index = 0; index < 4; ++index) {
      row.padding[index] = compact ? 12.0f : 24.0f;
      row.border_width[index] = 2.0f;
    }
    const wy_node row_node = wy_box_create(ctx, wy_context_root(ctx), &row);
    const wy_color colors[3] = {
        high_contrast ? wy_color{255, 255, 255, 255} : wy_color{239, 68, 68, 255},
        high_contrast ? wy_color{0, 255, 255, 255} : wy_color{34, 197, 94, 255},
        high_contrast ? wy_color{255, 255, 0, 255} : wy_color{59, 130, 246, 255},
    };
    for (int index = 0; index < 3; ++index) {
      wy_style cell = {};
      wy_style_init(&cell, sizeof(cell));
      cell.flex_grow = 1.0f;
      cell.flex_shrink = 1.0f;
      cell.flex_basis.kind = WY_LENGTH_PX;
      cell.flex_basis.value = 0.0f;
      cell.background = colors[index];
      for (int corner = 0; corner < 4; ++corner) {
        cell.border_radius[corner] = compact ? 8.0f : 16.0f;
      }
      if (wy_box_create(ctx, row_node, &cell) == 0) {
        return false;
      }
    }
    return true;
  }
  const wy_color surface = high_contrast ? wy_color{0, 0, 0, 255}
                           : light       ? wy_color{255, 255, 255, 255}
                                         : wy_color{30, 41, 59, 255};
  const wy_color border = high_contrast ? wy_color{255, 255, 255, 255}
                          : light       ? wy_color{203, 213, 225, 255}
                                        : wy_color{148, 163, 184, 255};
  const wy_color text = high_contrast ? wy_color{255, 255, 255, 255}
                        : light       ? wy_color{15, 23, 42, 255}
                                      : wy_color{241, 245, 249, 255};
  const wy_color focus = high_contrast ? wy_color{255, 255, 0, 255}
                         : light       ? wy_color{37, 99, 235, 255}
                                       : wy_color{96, 165, 250, 255};
  wy_style panel = {};
  wy_style_init(&panel, sizeof(panel));
  panel.position = WY_POSITION_ABSOLUTE;
  panel.left.kind = WY_LENGTH_PX;
  panel.left.value = 60.0f;
  panel.top.kind = WY_LENGTH_PX;
  panel.top.value = 60.0f;
  panel.width.kind = WY_LENGTH_PX;
  panel.width.value = 520.0f;
  panel.height.kind = WY_LENGTH_PX;
  panel.height.value = 280.0f;
  panel.background = surface;
  panel.border_color = border;
  for (int index = 0; index < 4; ++index) {
    panel.border_width[index] = 3.0f;
    panel.border_radius[index] = 24.0f;
  }
  if (wy_box_create(ctx, wy_context_root(ctx), &panel) == 0) {
    return false;
  }
  wy_style focus_style = {};
  wy_style_init(&focus_style, sizeof(focus_style));
  focus_style.position = WY_POSITION_ABSOLUTE;
  focus_style.left.kind = WY_LENGTH_PX;
  focus_style.left.value = 96.0f;
  focus_style.top.kind = WY_LENGTH_PX;
  focus_style.top.value = 280.0f;
  focus_style.width.kind = WY_LENGTH_PX;
  focus_style.width.value = 160.0f;
  focus_style.height.kind = WY_LENGTH_PX;
  focus_style.height.value = 24.0f;
  focus_style.background = focus;
  for (int index = 0; index < 4; ++index) {
    focus_style.border_radius[index] = 12.0f;
  }
  if (wy_box_create(ctx, wy_context_root(ctx), &focus_style) == 0) {
    return false;
  }
  wy_canvas_desc canvas_desc = {};
  wy_canvas_desc_init(&canvas_desc, sizeof(canvas_desc));
  canvas_desc.style.width.kind = WY_LENGTH_PX;
  canvas_desc.style.width.value = 640.0f;
  canvas_desc.style.height.kind = WY_LENGTH_PX;
  canvas_desc.style.height.value = 480.0f;
  wy_canvas* canvas =
      wy_canvas_begin(ctx, wy_canvas_create(ctx, wy_context_root(ctx), &canvas_desc));
  if (canvas == nullptr) {
    return false;
  }
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 32.0f;
  text_style.color = text;
  wy_canvas_draw_text(canvas, "Visual parity", 13, wy_point{96.0f, 150.0f}, &text_style);
  text_style.size = 20.0f;
  wy_canvas_draw_text(canvas, "Aa 123", 6, wy_point{96.0f, 200.0f}, &text_style);
  wy_canvas_end(canvas);
  return true;
}

void AppendRect(std::string* out, const wy_rect& rect) {
  char line[128] = {};
  std::snprintf(line, sizeof(line), "{\"x\":%.4f,\"y\":%.4f,\"w\":%.4f,\"h\":%.4f}", rect.x, rect.y,
                rect.w, rect.h);
  *out += line;
}

}  // namespace

int main(int argc, char** argv) {
  const char* positional[3] = {nullptr, nullptr, nullptr};
  int positional_count = 0;
  float scale = 1.0f;
  const char* driver = nullptr;
  std::string variant;
  bool gpu = false;
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--variant") == 0) {
      if (index + 1 >= argc) {
        std::fprintf(stderr, "--variant requires a value\n");
        return 2;
      }
      variant = argv[++index];
      if (variant != "light" && variant != "dark" && variant != "high-contrast" &&
          variant != "comfortable" && variant != "compact" && variant != "rtl-ltr" &&
          variant != "rtl" && variant != "scripts") {
        std::fprintf(stderr, "invalid variant: %s\n", variant.c_str());
        return 2;
      }
    } else if (std::strcmp(argv[index], "--scale") == 0) {
      if (index + 1 >= argc) {
        std::fprintf(stderr, "--scale requires a value\n");
        return 2;
      }
      char* end = nullptr;
      scale = std::strtof(argv[++index], &end);
      if (end == argv[index] || *end != '\0' || !std::isfinite(scale) || scale < 0.5f ||
          scale > 4.0f) {
        std::fprintf(stderr, "invalid scale: %s\n", argv[index]);
        return 2;
      }
    } else if (std::strcmp(argv[index], "--driver") == 0) {
      if (index + 1 >= argc) {
        std::fprintf(stderr, "--driver requires a value\n");
        return 2;
      }
      driver = argv[++index];
      gpu = true;
    } else if (positional_count < 3) {
      positional[positional_count++] = argv[index];
    } else {
      std::fprintf(stderr, "unexpected argument: %s\n", argv[index]);
      return 2;
    }
  }
  if (positional_count < 1) {
    std::fprintf(stderr,
                 "usage: %s <output.rgba> [layout.json] [tree.json] [--scale S] "
                 "[--driver vulkan|d3d12]\n",
                 argv[0]);
    return 2;
  }
  const uint32_t expected_width = static_cast<uint32_t>(std::lround(kWidth * scale));
  const uint32_t expected_height = static_cast<uint32_t>(std::lround(kHeight * scale));
  wy_config config = {};
  wy_config_init(&config);
  config.width = kWidth;
  config.height = kHeight;
  config.content_scale = scale;
  config.headless = 1;
  config.renderer = gpu ? WY_RENDERER_GPU : WY_RENDERER_SOFTWARE;
  config.gpu_driver = driver;
  config.allow_software_fallback = 0;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::fprintf(stderr, "failed to create parity context\n");
    return 1;
  }
  wy_node layout_box = 0;
  wy_node cells[3] = {};
  wy_texture texture = 0;
  const bool variant_scene = !variant.empty();
  if (variant_scene) {
    if (!BuildVariantScene(ctx, variant)) {
      std::fprintf(stderr, "failed to build parity variant %s: %s\n", variant.c_str(),
                   wy_context_last_error(ctx));
      wy_context_destroy(ctx);
      return 1;
    }
  } else if (!BuildScene(ctx, &layout_box, cells, &texture)) {
    std::fprintf(stderr, "failed to build parity scene: %s\n", wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return 1;
  }
  if (wy_context_commit(ctx, WY_COMMIT_FORCE) == 0) {
    std::fprintf(stderr, "parity scene commit failed\n");
    wy_context_destroy(ctx);
    return 1;
  }
  if (positional[1] != nullptr) {
    std::string json = "{\n  \"canvas\": {\"w\":640,\"h\":480}";
    if (variant_scene) {
      json += ",\n  \"variant\": \"" + variant + "\"";
    } else {
      const wy_rect box = wy_node_get_layout(ctx, layout_box);
      json += ",\n  \"layout_box\": ";
      AppendRect(&json, box);
      json += ",\n  \"cells\": [";
      for (int index = 0; index < 3; ++index) {
        if (index != 0) {
          json += ",";
        }
        AppendRect(&json, wy_node_get_layout(ctx, cells[index]));
      }
      json += "]";
    }
    json += "\n}\n";
    if (!WriteFile(positional[1], json.data(), json.size())) {
      std::fprintf(stderr, "failed to write layout json %s\n", positional[1]);
      wy_context_destroy(ctx);
      return 1;
    }
  }

  if (positional[2] != nullptr) {
    wy_buffer* tree = nullptr;
    if (wy_context_dump_tree(ctx, &tree) == WY_OK && tree != nullptr) {
      uint32_t size = 0;
      const char* data = wy_buffer_data(tree, &size);
      const bool written = data != nullptr && size > 0 && WriteFile(positional[2], data, size);
      wy_buffer_release(tree);
      if (!written) {
        std::fprintf(stderr, "failed to write tree dump %s\n", positional[2]);
        wy_context_destroy(ctx);
        return 1;
      }
    }
  }

  wy_image* image = nullptr;
  std::vector<uint8_t> pixels;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
    const uint8_t* data = wy_image_data(image, &width, &height, &stride);
    if (data != nullptr && width == expected_width && height == expected_height &&
        stride == expected_width * 4) {
      pixels.assign(data, data + static_cast<size_t>(stride) * height);
    }
    wy_image_release(image);
  }
  wy_frame_stats frame_stats = {};
  frame_stats.struct_size = sizeof(frame_stats);
  (void)wy_context_get_frame_stats(ctx, &frame_stats);
  if (texture != 0) {
    wy_texture_release(ctx, texture);
  }
  wy_context_destroy(ctx);
  if (pixels.size() != static_cast<size_t>(expected_width) * expected_height * 4) {
    std::fprintf(stderr, "parity capture failed\n");
    return 1;
  }
  if (!WriteFile(positional[0], pixels.data(), pixels.size())) {
    std::fprintf(stderr, "failed to write capture %s\n", positional[0]);
    return 1;
  }
  std::printf("chromium parity scene: %ux%u scale=%.2f driver=%s %zu bytes\n", width, height,
              static_cast<double>(scale), gpu ? (driver != nullptr ? driver : "gpu") : "software",
              pixels.size());
  std::printf(
      "{\"scene\":\"chromium_parity\",\"variant\":\"%s\",\"scale\":%.2f,"
      "\"driver\":\"%s\",\"layout_us\":%u,\"paint_us\":%u,\"raster_us\":%u,"
      "\"encode_us\":%u,\"submit_us\":%u,\"draw_calls\":%u,\"tiles\":%u,"
      "\"tiles_rasterized\":%u,\"tile_cache_hits\":%u,\"tile_cache_misses\":%u,"
      "\"gpu_timing_valid\":%u}\n",
      variant.empty() ? "default" : variant.c_str(), static_cast<double>(scale),
      gpu ? (driver != nullptr ? driver : "gpu") : "software", frame_stats.layout_us,
      frame_stats.paint_us, frame_stats.raster_us, frame_stats.encode_us, frame_stats.submit_us,
      frame_stats.draw_calls, frame_stats.tile_count, frame_stats.tile_rasterized,
      frame_stats.tile_cache_hits, frame_stats.tile_cache_misses,
      static_cast<unsigned>(frame_stats.gpu_timing_valid));
  return 0;
}
