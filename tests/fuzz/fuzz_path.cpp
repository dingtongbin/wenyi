// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "wenyi/wenyi.h"

namespace {

float ReadFloat(const uint8_t* data, size_t size, size_t* offset) {
  if (*offset + sizeof(float) > size) {
    return 0.0f;
  }
  float value = 0.0f;
  std::memcpy(&value, data + *offset, sizeof(value));
  *offset += sizeof(value);
  if (!std::isfinite(value)) {
    return 0.0f;
  }
  return std::clamp(value, -512.0f, 512.0f);
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (data == nullptr || size < 16 || size > (1u << 20)) {
    return 0;
  }
  wy_config config = {};
  wy_config_init(&config);
  config.width = 160;
  config.height = 128;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return 0;
  }
  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = 160.0f;
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = 128.0f;
  wy_canvas* canvas = wy_canvas_begin(ctx, wy_canvas_create(ctx, wy_context_root(ctx), &desc));
  if (canvas != nullptr) {
    size_t offset = 1;
    while (offset < size) {
      const uint8_t op = data[offset++] % 8;
      wy_canvas_begin_path(canvas);
      switch (op) {
        case 0:
          wy_canvas_move_to(canvas, ReadFloat(data, size, &offset), ReadFloat(data, size, &offset));
          break;
        case 1:
          wy_canvas_line_to(canvas, ReadFloat(data, size, &offset), ReadFloat(data, size, &offset));
          break;
        case 2:
          wy_canvas_quad_to(canvas, ReadFloat(data, size, &offset), ReadFloat(data, size, &offset),
                            ReadFloat(data, size, &offset), ReadFloat(data, size, &offset));
          break;
        case 3:
          wy_canvas_cubic_to(canvas, ReadFloat(data, size, &offset), ReadFloat(data, size, &offset),
                             ReadFloat(data, size, &offset), ReadFloat(data, size, &offset),
                             ReadFloat(data, size, &offset), ReadFloat(data, size, &offset));
          break;
        case 4:
          wy_canvas_rect(canvas,
                         wy_rect{ReadFloat(data, size, &offset), ReadFloat(data, size, &offset),
                                 std::fabs(ReadFloat(data, size, &offset)),
                                 std::fabs(ReadFloat(data, size, &offset))},
                         2.0f, 2.0f);
          break;
        case 5:
          wy_canvas_circle(canvas, ReadFloat(data, size, &offset), ReadFloat(data, size, &offset),
                           std::fabs(ReadFloat(data, size, &offset)));
          break;
        case 6:
          wy_canvas_close(canvas);
          break;
        default:
          break;
      }
      wy_canvas_fill(canvas,
                     wy_color{static_cast<uint8_t>(data[offset % size]),
                              static_cast<uint8_t>(data[(offset + 1) % size]),
                              static_cast<uint8_t>(data[(offset + 2) % size]), 180},
                     (op & 1u) == 0 ? WY_FILL_NONZERO : WY_FILL_EVENODD);
      if (offset > size) {
        break;
      }
    }
    wy_canvas_end(canvas);
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
  return 0;
}
