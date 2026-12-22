// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cstddef>
#include <cstdint>
#include <vector>

#include "wenyi/wenyi.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (data == nullptr || size < 16 || size > (1u << 20)) {
    return 0;
  }
  const uint32_t width = 1 + (data[0] % 64);
  const uint32_t height = 1 + (data[1] % 64);
  const uint32_t stride = width * 4;
  if (static_cast<uint64_t>(stride) * height + 16u > size) {
    return 0;
  }
  wy_config config = {};
  wy_config_init(&config);
  config.width = 160;
  config.height = 120;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return 0;
  }
  wy_texture_desc desc = {};
  wy_texture_desc_init(&desc);
  desc.pixels = data + 16;
  desc.width = width;
  desc.height = height;
  desc.stride = stride;
  desc.format = WY_TEXTURE_RGBA8_UNORM;
  const wy_texture texture = wy_texture_create(ctx, &desc);
  if (texture != 0) {
    wy_node image = wy_image_node_create(
        ctx, wy_context_root(ctx), texture,
        wy_rect{0, 0, static_cast<float>(width), static_cast<float>(height)}, WY_FIT_STRETCH);
    if (image != 0) {
      wy_style style = {};
      wy_style_init(&style, sizeof(style));
      style.width.kind = WY_LENGTH_PX;
      style.height.kind = WY_LENGTH_PX;
      style.width.value = 120.0f;
      style.height.value = 90.0f;
      wy_node_set_style(ctx, image, &style);
    }
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
  return 0;
}
