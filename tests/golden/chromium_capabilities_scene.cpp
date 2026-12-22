// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Renders the deterministic self-drawn capability parity scene used by the
// offline Chromium reference gate. The scene mirrors
// tests/golden/chromium_capabilities_scene.html and exercises radial, conic and
// transformed linear gradients, stroke caps/joins/dashes, ellipses and
// asymmetric corners, nested transformed clips, linear/rotated images, group
// opacity, layer blur/shadow, blend combinations, z-index order, rounded
// borders, content-box sizing and wrapped/aligned/rotated text.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "wenyi/wenyi.h"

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

void FillRounded(wy_canvas* canvas, wy_rect rect, float rx, float ry, wy_color color) {
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, rect, rx, ry);
  wy_canvas_fill(canvas, color, WY_FILL_NONZERO);
}

void StrokePolyline(wy_canvas* canvas, const wy_point* points, size_t count, float width,
                    wy_color color, int32_t cap, int32_t join, float miter_limit, const float* dash,
                    uint32_t dash_count, float dash_offset) {
  wy_stroke stroke = {};
  stroke.struct_size = sizeof(stroke);
  stroke.width = width;
  stroke.color = color;
  stroke.cap = cap;
  stroke.join = join;
  stroke.miter_limit = miter_limit;
  stroke.dash = dash;
  stroke.dash_count = dash_count;
  stroke.dash_offset = dash_offset;
  wy_canvas_begin_path(canvas);
  wy_canvas_move_to(canvas, points[0].x, points[0].y);
  for (size_t index = 1; index < count; ++index) {
    wy_canvas_line_to(canvas, points[index].x, points[index].y);
  }
  wy_canvas_stroke(canvas, &stroke);
}

bool BuildScene(wy_context* ctx, wy_node* out_boxes, wy_node* out_texts,
                wy_texture* texture_handle) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{8, 12, 24, 255};
  if (wy_node_set_style(ctx, wy_context_root(ctx), &root_style) != WY_OK) {
    return false;
  }

  // 4x4 opaque checker texture shared with the existing parity scene.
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
    return false;
  }
  *texture_handle = texture;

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

  // T1: radial gradient inside a circle.
  {
    const wy_gradient_stop stops[3] = {
        {0.0f, wy_color{253, 230, 138, 255}},
        {0.45f, wy_color{249, 115, 22, 255}},
        {1.0f, wy_color{124, 58, 237, 255}},
    };
    wy_gradient gradient = {};
    gradient.struct_size = sizeof(gradient);
    gradient.type = WY_GRADIENT_RADIAL;
    gradient.spread = WY_GRADIENT_PAD;
    gradient.start = wy_point{86.0f, 84.0f};
    gradient.radius = 64.0f;
    gradient.stops = stops;
    gradient.stop_count = 3;
    wy_canvas_begin_path(canvas);
    wy_canvas_circle(canvas, 86.0f, 84.0f, 56.0f);
    wy_canvas_fill_gradient(canvas, &gradient, WY_FILL_NONZERO);
  }

  // T2: conic gradient matching CSS conic-gradient(from 30deg).
  {
    const wy_gradient_stop stops[4] = {
        {0.0f, wy_color{34, 211, 238, 255}},
        {1.0f / 3.0f, wy_color{59, 130, 246, 255}},
        {2.0f / 3.0f, wy_color{232, 121, 249, 255}},
        {1.0f, wy_color{34, 211, 238, 255}},
    };
    wy_gradient gradient = {};
    gradient.struct_size = sizeof(gradient);
    gradient.type = WY_GRADIENT_CONIC;
    gradient.spread = WY_GRADIENT_PAD;
    gradient.start = wy_point{242.0f, 84.0f};
    gradient.angle = 30.0f * 3.14159265358979323846f / 180.0f - 3.14159265358979323846f * 0.5f;
    gradient.stops = stops;
    gradient.stop_count = 4;
    wy_canvas_save(canvas);
    wy_canvas_translate(canvas, 242.0f, 84.0f);
    wy_canvas_rotate(canvas, 25.0f * 3.14159265358979323846f / 180.0f);
    wy_canvas_translate(canvas, -242.0f, -84.0f);
    wy_canvas_begin_path(canvas);
    wy_canvas_circle(canvas, 242.0f, 84.0f, 56.0f);
    wy_canvas_fill_gradient(canvas, &gradient, WY_FILL_NONZERO);
    wy_canvas_restore(canvas);
  }

  // T3: stroke caps, joins and dash continuation.
  {
    const wy_point butt_line[2] = {{336.0f, 36.0f}, {366.0f, 36.0f}};
    const wy_point round_line[2] = {{382.0f, 36.0f}, {412.0f, 36.0f}};
    const wy_point square_line[2] = {{428.0f, 36.0f}, {458.0f, 36.0f}};
    StrokePolyline(canvas, butt_line, 2, 10.0f, wy_color{250, 204, 21, 255}, WY_CAP_BUTT,
                   WY_JOIN_MITER, 4.0f, nullptr, 0, 0.0f);
    StrokePolyline(canvas, round_line, 2, 10.0f, wy_color{34, 211, 238, 255}, WY_CAP_ROUND,
                   WY_JOIN_ROUND, 4.0f, nullptr, 0, 0.0f);
    StrokePolyline(canvas, square_line, 2, 10.0f, wy_color{244, 114, 182, 255}, WY_CAP_SQUARE,
                   WY_JOIN_MITER, 4.0f, nullptr, 0, 0.0f);
    const wy_point miter_join[3] = {{338.0f, 98.0f}, {352.0f, 68.0f}, {366.0f, 98.0f}};
    const wy_point round_join[3] = {{386.0f, 98.0f}, {400.0f, 68.0f}, {414.0f, 98.0f}};
    const wy_point bevel_join[3] = {{434.0f, 98.0f}, {448.0f, 68.0f}, {462.0f, 98.0f}};
    StrokePolyline(canvas, miter_join, 3, 9.0f, wy_color{74, 222, 128, 255}, WY_CAP_BUTT,
                   WY_JOIN_MITER, 4.0f, nullptr, 0, 0.0f);
    StrokePolyline(canvas, round_join, 3, 9.0f, wy_color{96, 165, 250, 255}, WY_CAP_BUTT,
                   WY_JOIN_ROUND, 4.0f, nullptr, 0, 0.0f);
    StrokePolyline(canvas, bevel_join, 3, 9.0f, wy_color{251, 191, 36, 255}, WY_CAP_BUTT,
                   WY_JOIN_BEVEL, 4.0f, nullptr, 0, 0.0f);
    const wy_point dash_path[4] = {
        {348.0f, 138.0f}, {378.0f, 118.0f}, {408.0f, 138.0f}, {438.0f, 118.0f}};
    const float dash[2] = {9.0f, 6.0f};
    StrokePolyline(canvas, dash_path, 4, 4.0f, wy_color{251, 113, 133, 255}, WY_CAP_ROUND,
                   WY_JOIN_ROUND, 4.0f, dash, 2, 3.0f);
  }

  // T4: ellipse, circle and elliptical-corner rounded rectangle.
  wy_canvas_begin_path(canvas);
  wy_canvas_ellipse(canvas, 516.0f, 54.0f, 28.0f, 18.0f);
  wy_canvas_fill(canvas, wy_color{251, 146, 60, 255}, WY_FILL_NONZERO);
  wy_canvas_begin_path(canvas);
  wy_canvas_circle(canvas, 580.0f, 52.0f, 16.0f);
  wy_canvas_fill(canvas, wy_color{56, 189, 248, 255}, WY_FILL_NONZERO);
  FillRounded(canvas, wy_rect{492.0f, 84.0f, 68.0f, 46.0f}, 32.0f, 14.0f,
              wy_color{167, 139, 250, 255});

  // T6: nested transformed clips.
  wy_canvas_save(canvas);
  wy_canvas_begin_path(canvas);
  wy_canvas_ellipse(canvas, 242.0f, 236.0f, 66.0f, 58.0f);
  wy_canvas_clip(canvas, WY_FILL_NONZERO);
  wy_canvas_save(canvas);
  wy_canvas_translate(canvas, 242.0f, 236.0f);
  wy_canvas_rotate(canvas, -0.3141592653589793f);
  wy_canvas_translate(canvas, -242.0f, -236.0f);
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{196.0f, 190.0f, 92.0f, 92.0f}, 26.0f, 26.0f);
  wy_canvas_clip(canvas, WY_FILL_NONZERO);
  FillRect(canvas, 160.0f, 168.0f, 164.0f, 50.0f, wy_color{249, 115, 22, 255});
  FillRect(canvas, 160.0f, 218.0f, 164.0f, 44.0f, wy_color{59, 130, 246, 255});
  FillRect(canvas, 160.0f, 262.0f, 164.0f, 44.0f, wy_color{34, 197, 94, 255});
  wy_canvas_begin_path(canvas);
  wy_canvas_circle(canvas, 242.0f, 236.0f, 18.0f);
  wy_canvas_fill(canvas, wy_color{250, 204, 21, 255}, WY_FILL_NONZERO);
  wy_canvas_restore(canvas);
  wy_canvas_restore(canvas);

  // T7: linear filtered and rotated image draws.
  wy_canvas_draw_image(canvas, texture, wy_rect{336.0f, 172.0f, 48.0f, 48.0f},
                       wy_rect{0.0f, 0.0f, 4.0f, 4.0f}, wy_color{255, 255, 255, 255},
                       WY_IMAGE_LINEAR);
  wy_canvas_save(canvas);
  wy_canvas_translate(canvas, 424.0f, 240.0f);
  wy_canvas_rotate(canvas, 0.3141592653589793f);
  wy_canvas_translate(canvas, -424.0f, -240.0f);
  wy_canvas_draw_image(canvas, texture, wy_rect{392.0f, 212.0f, 64.0f, 56.0f},
                       wy_rect{0.0f, 0.0f, 4.0f, 4.0f}, wy_color{255, 255, 255, 255},
                       WY_IMAGE_LINEAR);
  wy_canvas_restore(canvas);

  // T12: rotated canvas text.
  {
    wy_text_style text_style = {};
    wy_text_style_init(&text_style);
    text_style.color = wy_color{226, 232, 240, 255};
    text_style.size = 22.0f;
    wy_canvas_save(canvas);
    wy_canvas_translate(canvas, 540.0f, 360.0f);
    wy_canvas_rotate(canvas, -0.2617993877991494f);
    wy_canvas_translate(canvas, -540.0f, -360.0f);
    wy_canvas_draw_text(canvas, "Rotate", 6, wy_point{498.0f, 360.0f}, &text_style);
    wy_canvas_restore(canvas);
  }
  wy_canvas_end(canvas);

  // T10: positioned canvas node (local coordinates offset by its layout origin).
  wy_canvas_desc positioned_desc = {};
  wy_canvas_desc_init(&positioned_desc, sizeof(positioned_desc));
  positioned_desc.style.position = WY_POSITION_ABSOLUTE;
  positioned_desc.style.left.kind = WY_LENGTH_PX;
  positioned_desc.style.left.value = 168.0f;
  positioned_desc.style.top.kind = WY_LENGTH_PX;
  positioned_desc.style.top.value = 316.0f;
  positioned_desc.style.width.kind = WY_LENGTH_PX;
  positioned_desc.style.width.value = 148.0f;
  positioned_desc.style.height.kind = WY_LENGTH_PX;
  positioned_desc.style.height.value = 144.0f;
  const wy_node positioned_node = wy_canvas_create(ctx, wy_context_root(ctx), &positioned_desc);
  wy_canvas* positioned = wy_canvas_begin(ctx, positioned_node);
  if (positioned == nullptr) {
    return false;
  }
  {
    const wy_gradient_stop stops[3] = {
        {0.0f, wy_color{250, 204, 21, 255}},
        {0.5f, wy_color{251, 113, 133, 255}},
        {1.0f, wy_color{59, 130, 246, 255}},
    };
    wy_gradient gradient = {};
    gradient.struct_size = sizeof(gradient);
    gradient.type = WY_GRADIENT_LINEAR;
    gradient.spread = WY_GRADIENT_PAD;
    gradient.start = wy_point{16.0f, 16.0f};
    gradient.end = wy_point{132.0f, 84.0f};
    gradient.stops = stops;
    gradient.stop_count = 3;
    wy_canvas_begin_path(positioned);
    wy_canvas_rect(positioned, wy_rect{16.0f, 16.0f, 116.0f, 68.0f}, 14.0f, 14.0f);
    wy_canvas_fill_gradient(positioned, &gradient, WY_FILL_NONZERO);

    wy_canvas_set_blend(positioned, WY_BLEND_MULTIPLY);
    FillRounded(positioned, wy_rect{48.0f, 40.0f, 60.0f, 42.0f}, 10.0f, 10.0f,
                wy_color{244, 114, 182, 255});
    wy_canvas_set_blend(positioned, WY_BLEND_SRC_OVER);

    FillRounded(positioned, wy_rect{16.0f, 86.0f, 116.0f, 46.0f}, 10.0f, 10.0f,
                wy_color{29, 78, 216, 255});
    wy_canvas_set_opacity(positioned, 0.75f);
    wy_canvas_set_blend(positioned, WY_BLEND_SCREEN);
    FillRounded(positioned, wy_rect{52.0f, 90.0f, 72.0f, 36.0f}, 12.0f, 12.0f,
                wy_color{34, 211, 238, 255});
    wy_canvas_set_blend(positioned, WY_BLEND_SRC_OVER);
    wy_canvas_set_opacity(positioned, 1.0f);
  }
  wy_canvas_end(positioned);

  // Box nodes: asymmetric corners, rounded borders, content-box layout, group
  // opacity, layer blur/shadow and z-index ordering.
  wy_node* boxes = out_boxes;
  wy_style asym_style = StyleWithRect(568.0f, 86.0f, 46.0f, 42.0f, wy_color{52, 211, 153, 255});
  asym_style.border_radius[0] = 22.0f;
  asym_style.border_radius[1] = 4.0f;
  asym_style.border_radius[2] = 16.0f;
  asym_style.border_radius[3] = 2.0f;
  boxes[0] = wy_box_create(ctx, wy_context_root(ctx), &asym_style);
  wy_node_set_debug_name(ctx, boxes[0], "cap-asym-box");

  wy_style border_style = StyleWithRect(28.0f, 176.0f, 92.0f, 56.0f, wy_color{14, 165, 233, 255});
  for (int index = 0; index < 4; ++index) {
    border_style.border_width[index] = 6.0f;
  }
  border_style.border_color = wy_color{248, 250, 252, 255};
  border_style.border_radius[0] = 24.0f;
  border_style.border_radius[1] = 6.0f;
  border_style.border_radius[2] = 18.0f;
  border_style.border_radius[3] = 10.0f;
  boxes[1] = wy_box_create(ctx, wy_context_root(ctx), &border_style);
  wy_node_set_debug_name(ctx, boxes[1], "cap-border-box");

  wy_style content_style = StyleWithRect(28.0f, 244.0f, 52.0f, 28.0f, wy_color{30, 41, 59, 255});
  content_style.box_sizing = WY_BOX_CONTENT_BOX;
  content_style.padding[0] = 6.0f;
  content_style.padding[1] = 10.0f;
  content_style.padding[2] = 6.0f;
  content_style.padding[3] = 10.0f;
  for (int index = 0; index < 4; ++index) {
    content_style.border_width[index] = 3.0f;
    content_style.border_radius[index] = 8.0f;
  }
  content_style.border_color = wy_color{234, 179, 8, 255};
  boxes[2] = wy_box_create(ctx, wy_context_root(ctx), &content_style);
  wy_node_set_debug_name(ctx, boxes[2], "cap-content-box");

  wy_style opacity_group_style =
      StyleWithRect(496.0f, 180.0f, 116.0f, 108.0f, wy_color{0, 0, 0, 0});
  opacity_group_style.opacity = 0.65f;
  const wy_node opacity_group = wy_box_create(ctx, wy_context_root(ctx), &opacity_group_style);
  wy_node_set_debug_name(ctx, opacity_group, "cap-opacity-group");
  wy_style opacity_a_style = StyleWithRect(0.0f, 0.0f, 72.0f, 72.0f, wy_color{239, 68, 68, 255});
  for (float& radius : opacity_a_style.border_radius) {
    radius = 16.0f;
  }
  boxes[3] = wy_box_create(ctx, opacity_group, &opacity_a_style);
  wy_node_set_debug_name(ctx, boxes[3], "cap-opacity-a");
  wy_style opacity_b_style = StyleWithRect(24.0f, 20.0f, 72.0f, 72.0f, wy_color{59, 130, 246, 255});
  for (float& radius : opacity_b_style.border_radius) {
    radius = 16.0f;
  }
  opacity_b_style.opacity = 0.6f;
  boxes[4] = wy_box_create(ctx, opacity_group, &opacity_b_style);
  wy_node_set_debug_name(ctx, boxes[4], "cap-opacity-b");

  wy_style blur_group_style = StyleWithRect(28.0f, 328.0f, 64.0f, 64.0f, wy_color{0, 0, 0, 0});
  blur_group_style.blur_radius = 3.0f;
  const wy_node blur_group = wy_box_create(ctx, wy_context_root(ctx), &blur_group_style);
  wy_node_set_debug_name(ctx, blur_group, "cap-blur-group");
  wy_style blur_a_style = StyleWithRect(6.0f, 10.0f, 26.0f, 30.0f, wy_color{251, 146, 60, 255});
  for (float& radius : blur_a_style.border_radius) {
    radius = 8.0f;
  }
  boxes[5] = wy_box_create(ctx, blur_group, &blur_a_style);
  wy_node_set_debug_name(ctx, boxes[5], "cap-blur-a");
  wy_style blur_b_style = StyleWithRect(24.0f, 22.0f, 28.0f, 26.0f, wy_color{56, 189, 248, 255});
  for (float& radius : blur_b_style.border_radius) {
    radius = 8.0f;
  }
  boxes[6] = wy_box_create(ctx, blur_group, &blur_b_style);
  wy_node_set_debug_name(ctx, boxes[6], "cap-blur-b");

  wy_style shadow_style = StyleWithRect(96.0f, 334.0f, 48.0f, 52.0f, wy_color{34, 211, 238, 255});
  for (float& radius : shadow_style.border_radius) {
    radius = 12.0f;
  }
  shadow_style.shadow_color = wy_color{0, 0, 0, 140};
  shadow_style.shadow_offset_y = 4.0f;
  shadow_style.shadow_blur = 8.0f;
  boxes[7] = wy_box_create(ctx, wy_context_root(ctx), &shadow_style);
  wy_node_set_debug_name(ctx, boxes[7], "cap-shadow-box");

  const wy_color z_colors[3] = {
      wy_color{239, 68, 68, 255},
      wy_color{234, 179, 8, 255},
      wy_color{34, 197, 94, 255},
  };
  wy_style z_high_style = StyleWithRect(380.0f, 370.0f, 76.0f, 64.0f, z_colors[0]);
  z_high_style.z_index = 20;
  for (float& radius : z_high_style.border_radius) {
    radius = 14.0f;
  }
  boxes[8] = wy_box_create(ctx, wy_context_root(ctx), &z_high_style);
  wy_node_set_debug_name(ctx, boxes[8], "cap-z-high");
  wy_style z_mid_style = StyleWithRect(360.0f, 350.0f, 96.0f, 72.0f, z_colors[1]);
  z_mid_style.z_index = 10;
  for (float& radius : z_mid_style.border_radius) {
    radius = 12.0f;
  }
  boxes[9] = wy_box_create(ctx, wy_context_root(ctx), &z_mid_style);
  wy_node_set_debug_name(ctx, boxes[9], "cap-z-mid");
  wy_style z_low_style = StyleWithRect(340.0f, 330.0f, 96.0f, 72.0f, z_colors[2]);
  z_low_style.z_index = 0;
  for (float& radius : z_low_style.border_radius) {
    radius = 10.0f;
  }
  boxes[10] = wy_box_create(ctx, wy_context_root(ctx), &z_low_style);
  wy_node_set_debug_name(ctx, boxes[10], "cap-z-low");

  // T12: wrapped, centered and right-aligned text nodes.
  wy_text_style center_style = {};
  wy_text_style_init(&center_style);
  center_style.size = 15.0f;
  center_style.line_height = 15.0f * 1.27272727273f;
  center_style.color = wy_color{226, 232, 240, 255};
  center_style.align = 1;
  center_style.wrap = 1;
  const char center_text[] = "alpha-beta-gamma";
  out_texts[0] = wy_text_create(ctx, wy_context_root(ctx), center_text,
                                static_cast<uint32_t>(sizeof(center_text) - 1), &center_style);
  wy_style center_node_style = StyleWithRect(496.0f, 382.0f, 96.0f, 0.0f, wy_color{0, 0, 0, 0});
  center_node_style.height.kind = WY_LENGTH_AUTO;
  wy_node_set_style(ctx, out_texts[0], &center_node_style);
  wy_node_set_debug_name(ctx, out_texts[0], "cap-text-center");

  wy_text_style right_style = {};
  wy_text_style_init(&right_style);
  right_style.size = 14.0f;
  right_style.line_height = 14.0f * 1.27272727273f;
  right_style.color = wy_color{221, 214, 254, 255};
  right_style.align = 2;
  right_style.wrap = 1;
  const char right_text[] = "one-two-three-four";
  out_texts[1] = wy_text_create(ctx, wy_context_root(ctx), right_text,
                                static_cast<uint32_t>(sizeof(right_text) - 1), &right_style);
  wy_style right_node_style = StyleWithRect(496.0f, 422.0f, 88.0f, 0.0f, wy_color{0, 0, 0, 0});
  right_node_style.height.kind = WY_LENGTH_AUTO;
  wy_node_set_style(ctx, out_texts[1], &right_node_style);
  wy_node_set_debug_name(ctx, out_texts[1], "cap-text-right");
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
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s <output.rgba> [layout.json] [tree.json]\n", argv[0]);
    return 2;
  }
  wy_config config = {};
  wy_config_init(&config);
  config.width = kWidth;
  config.height = kHeight;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::fprintf(stderr, "failed to create capabilities context\n");
    return 1;
  }
  wy_node boxes[11] = {};
  wy_node texts[2] = {};
  wy_texture texture = 0;
  if (!BuildScene(ctx, boxes, texts, &texture)) {
    std::fprintf(stderr, "failed to build capabilities scene: %s\n", wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return 1;
  }
  if (wy_context_commit(ctx, WY_COMMIT_FORCE) == 0) {
    std::fprintf(stderr, "capabilities scene commit failed\n");
    wy_context_destroy(ctx);
    return 1;
  }

  if (argc > 2) {
    std::string json = "{\n  \"canvas\": {\"w\":640,\"h\":480},\n  \"boxes\": {";
    const char* names[5] = {"cap-asym-box", "cap-border-box", "cap-content-box", "cap-text-center",
                            "cap-text-right"};
    const wy_node nodes[5] = {boxes[0], boxes[1], boxes[2], texts[0], texts[1]};
    for (int index = 0; index < 5; ++index) {
      if (index != 0) {
        json += ",";
      }
      json += "\n    \"";
      json += names[index];
      json += "\": ";
      AppendRect(&json, wy_node_get_layout(ctx, nodes[index]));
    }
    json += "\n  }\n}\n";
    if (!WriteFile(argv[2], json.data(), json.size())) {
      std::fprintf(stderr, "failed to write layout json %s\n", argv[2]);
      wy_context_destroy(ctx);
      return 1;
    }
  }

  if (argc > 3) {
    wy_buffer* tree = nullptr;
    if (wy_context_dump_tree(ctx, &tree) == WY_OK && tree != nullptr) {
      uint32_t size = 0;
      const char* data = wy_buffer_data(tree, &size);
      const bool written = data != nullptr && size > 0 && WriteFile(argv[3], data, size);
      wy_buffer_release(tree);
      if (!written) {
        std::fprintf(stderr, "failed to write tree dump %s\n", argv[3]);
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
    if (data != nullptr && width == static_cast<uint32_t>(kWidth) &&
        height == static_cast<uint32_t>(kHeight) && stride == static_cast<uint32_t>(kWidth * 4)) {
      pixels.assign(data, data + static_cast<size_t>(stride) * height);
    }
    wy_image_release(image);
  }
  if (texture != 0) {
    wy_texture_release(ctx, texture);
  }
  wy_context_destroy(ctx);
  if (pixels.size() != static_cast<size_t>(kWidth) * kHeight * 4) {
    std::fprintf(stderr, "capabilities capture failed\n");
    return 1;
  }
  if (!WriteFile(argv[1], pixels.data(), pixels.size())) {
    std::fprintf(stderr, "failed to write capture %s\n", argv[1]);
    return 1;
  }
  std::printf("chromium capabilities scene: %ux%u %zu bytes\n", width, height, pixels.size());
  return 0;
}
