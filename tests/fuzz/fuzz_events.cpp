// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cstddef>
#include <cstdint>
#include <string>

#include "wenyi/wenyi.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (data == nullptr || size < 8 || size > (1u << 20)) {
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
  wy_style root = {};
  wy_style_init(&root, sizeof(root));
  root.background = wy_color{8, 12, 24, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root);
  wy_style box = {};
  wy_style_init(&box, sizeof(box));
  box.position = WY_POSITION_ABSOLUTE;
  box.left.kind = WY_LENGTH_PX;
  box.top.kind = WY_LENGTH_PX;
  box.width.kind = WY_LENGTH_PX;
  box.height.kind = WY_LENGTH_PX;
  box.width.value = 80.0f;
  box.height.value = 40.0f;
  box.background = wy_color{40, 120, 220, 255};
  wy_box_create(ctx, wy_context_root(ctx), &box);
  wy_context_commit(ctx, WY_COMMIT_FORCE);

  const float x = static_cast<float>(data[0]);
  const float y = static_cast<float>(data[1]);
  wy_context_inject_pointer(ctx, data[2] % 2 == 0 ? WY_EVENT_POINTER_DOWN : WY_EVENT_POINTER_UP, x,
                            y, data[3] % 3);
  wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, x, y, 0);
  wy_context_inject_key(ctx, data[4] % 2 == 0 ? WY_EVENT_KEY_DOWN : WY_EVENT_KEY_UP, data[5], 0);
  wy_context_inject_wheel(ctx, x, y, static_cast<float>(data[6]), static_cast<float>(data[7]), 0);
  wy_context_inject_text(ctx, reinterpret_cast<const char*>(data + 8), size - 8);
  wy_context_focus_next(ctx, data[4] % 2 == 0 ? 1 : -1);
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
  return 0;
}
