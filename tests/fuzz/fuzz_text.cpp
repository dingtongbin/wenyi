// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cstddef>
#include <cstdint>
#include <string>

#include "wenyi/wenyi.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (data == nullptr || size == 0 || size > (1u << 20)) {
    return 0;
  }
  wy_config config = {};
  wy_config_init(&config);
  config.width = 128;
  config.height = 96;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return 0;
  }
  wy_style root = {};
  wy_style_init(&root, sizeof(root));
  root.background = wy_color{8, 12, 24, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root);

  wy_text_style style = {};
  wy_text_style_init(&style);
  style.size = 8.0f + static_cast<float>(data[0] % 40);
  style.color = wy_color{240, 245, 255, 255};
  wy_node text = wy_text_create(ctx, wy_context_root(ctx), reinterpret_cast<const char*>(data),
                                static_cast<uint32_t>(size), &style);
  if (text != 0) {
    wy_node_set_text(ctx, text, reinterpret_cast<const char*>(data), static_cast<uint32_t>(size));
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
  return 0;
}
