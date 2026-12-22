// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "wenyi/wenyi.h"

int main() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 1;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::fprintf(stderr, "context creation failed\n");
    return 1;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{10, 20, 40, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.position = WY_POSITION_ABSOLUTE;
  box_style.left.kind = WY_LENGTH_PX;
  box_style.left.value = 32.0f;
  box_style.top.kind = WY_LENGTH_PX;
  box_style.top.value = 32.0f;
  box_style.width.kind = WY_LENGTH_PX;
  box_style.width.value = 128.0f;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.height.value = 64.0f;
  box_style.background = wy_color{220, 60, 40, 255};
  wy_box_create(ctx, wy_context_root(ctx), &box_style);

  const uint8_t image_pixels[16] = {255, 255, 255, 255, 220, 60,  40,  255,
                                    220, 60,  40,  255, 255, 255, 255, 255};
  wy_texture_desc texture_desc = {};
  wy_texture_desc_init(&texture_desc);
  texture_desc.pixels = image_pixels;
  texture_desc.width = 2;
  texture_desc.height = 2;
  const wy_texture texture = wy_texture_create(ctx, &texture_desc);
  const wy_node image_node =
      wy_image_node_create(ctx, wy_context_root(ctx), texture, wy_rect{}, WY_FIT_STRETCH);
  wy_style image_style = {};
  wy_style_init(&image_style, sizeof(image_style));
  image_style.position = WY_POSITION_ABSOLUTE;
  image_style.left.kind = WY_LENGTH_PX;
  image_style.left.value = 200.0f;
  image_style.top.kind = WY_LENGTH_PX;
  image_style.top.value = 32.0f;
  image_style.width.kind = WY_LENGTH_PX;
  image_style.width.value = 64.0f;
  image_style.height.kind = WY_LENGTH_PX;
  image_style.height.value = 64.0f;
  wy_node_set_style(ctx, image_node, &image_style);

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 24.0f;
  text_style.color = wy_color{255, 255, 255, 255};
  wy_text_create(ctx, wy_context_root(ctx), "GPU smoke", 9, &text_style);

  if (wy_context_commit(ctx, WY_COMMIT_FORCE) == 0) {
    std::fprintf(stderr, "commit failed\n");
    wy_context_destroy(ctx);
    return 1;
  }
  wy_image* image = nullptr;
  const wy_status status = wy_context_capture(ctx, &image);
  if (status != WY_OK || image == nullptr) {
    std::fprintf(stderr, "capture failed: %s\n", wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return 1;
  }
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
  bool non_clear = false;
  if (pixels != nullptr) {
    for (uint32_t y = 0; y < height && !non_clear; ++y) {
      for (uint32_t x = 0; x < width; ++x) {
        const uint8_t* pixel = pixels + static_cast<size_t>(y) * stride + x * 4;
        if (pixel[0] != 10 || pixel[1] != 20 || pixel[2] != 40) {
          non_clear = true;
          break;
        }
      }
    }
  }
  wy_info info = {};
  wy_context_get_info(ctx, &info, sizeof(info));
  wy_frame_stats stats = {};
  wy_context_get_frame_stats(ctx, &stats);
  std::printf(
      "renderer=%d driver=%s size=%ux%u non_clear=%s raster_us=%u "
      "software_fallback=%u\n",
      static_cast<int>(info.renderer), info.driver ? info.driver : "", width, height,
      non_clear ? "true" : "false", stats.raster_us, info.software_fallback);
  wy_context_capture_bmp(ctx, "build/dev/gpu_smoke.bmp");
  wy_image_release(image);
  wy_context_destroy(ctx);
  return non_clear ? 0 : 1;
}
