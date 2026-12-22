// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cstddef>
#include <cstdint>
#include <string>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (data == nullptr || size == 0 || size > (1u << 20)) {
    return 0;
  }
  wy_config config = {};
  wy_config_init(&config);
  config.width = 160;
  config.height = 64;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return 0;
  }
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 160.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 64.0f;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_TERM;
  desc.parent = wy_context_root(ctx);
  desc.style = &style;
  wy_component term = 0;
  if (wy_component_create(ctx, &desc, &term) == WY_OK) {
    (void)wy_component_set_f64(ctx, term, WY_PROP_TERM_CELL_WIDTH, 8.0);
    (void)wy_component_set_f64(ctx, term, WY_PROP_TERM_CELL_HEIGHT, 16.0);
    (void)wy_context_commit(ctx, WY_COMMIT_FORCE);
    (void)wy_component_term_write(ctx, term, reinterpret_cast<const char*>(data),
                                  static_cast<uint32_t>(size));
    if (size >= 2) {
      const int64_t cols = 8 + static_cast<int64_t>(data[0] % 40);
      const int64_t rows = 2 + static_cast<int64_t>(data[1] % 12);
      (void)wy_component_term_resize(ctx, term, cols, rows);
    }
    if ((size % 3) == 0) {
      int64_t count = 0;
      (void)wy_component_term_search(ctx, term, "a", 1, 0, &count);
    }
    if ((size % 5) == 0) {
      (void)wy_component_invoke(ctx, term, WY_ACTION_FOCUS, nullptr, 0, nullptr);
      (void)wy_context_inject_text(ctx, reinterpret_cast<const char*>(data),
                                   static_cast<uint32_t>(size));
      (void)wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0);
    }
    (void)wy_context_commit(ctx, WY_COMMIT_FORCE);
    wy_image* image = nullptr;
    if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
      wy_image_release(image);
    }
  }
  wy_context_destroy(ctx);
  return 0;
}
