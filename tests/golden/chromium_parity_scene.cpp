// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Renders the deterministic self-drawn parity scene used by the offline
// Chromium reference gate. The scene mirrors tests/golden/chromium_parity_scene.html
// and exercises layout boxes, rounded borders, shadows, gradients, clips,
// transforms, opacity, blend modes, images and embedded Inter text.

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
    std::fprintf(stderr, "failed to create parity context\n");
    return 1;
  }
  wy_node layout_box = 0;
  wy_node cells[3] = {};
  wy_texture texture = 0;
  if (!BuildScene(ctx, &layout_box, cells, &texture)) {
    std::fprintf(stderr, "failed to build parity scene: %s\n", wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return 1;
  }
  if (wy_context_commit(ctx, WY_COMMIT_FORCE) == 0) {
    std::fprintf(stderr, "parity scene commit failed\n");
    wy_context_destroy(ctx);
    return 1;
  }

  if (argc > 2) {
    const wy_rect box = wy_node_get_layout(ctx, layout_box);
    std::string json = "{\n  \"canvas\": {\"w\":640,\"h\":480},\n  \"layout_box\": ";
    AppendRect(&json, box);
    json += ",\n  \"cells\": [";
    for (int index = 0; index < 3; ++index) {
      if (index != 0) {
        json += ",";
      }
      AppendRect(&json, wy_node_get_layout(ctx, cells[index]));
    }
    json += "]\n}\n";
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
    std::fprintf(stderr, "parity capture failed\n");
    return 1;
  }
  if (!WriteFile(argv[1], pixels.data(), pixels.size())) {
    std::fprintf(stderr, "failed to write capture %s\n", argv[1]);
    return 1;
  }
  std::printf("chromium parity scene: %ux%u %zu bytes\n", width, height, pixels.size());
  return 0;
}
