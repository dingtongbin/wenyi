// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>

#include "wenyi/wenyi.h"

namespace {

float RandomFloat(std::mt19937& rng, float low, float high) {
  std::uniform_real_distribution<float> distribution(low, high);
  return distribution(rng);
}

int RandomInt(std::mt19937& rng, int low, int high) {
  std::uniform_int_distribution<int> distribution(low, high);
  return distribution(rng);
}

void RunOne(std::mt19937& rng) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 96;
  config.height = 96;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return;
  }

  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{8, 12, 24, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = 96.0f;
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = 96.0f;
  wy_canvas* canvas = wy_canvas_begin(ctx, wy_canvas_create(ctx, wy_context_root(ctx), &desc));
  if (canvas == nullptr) {
    wy_context_destroy(ctx);
    return;
  }

  const int command_count = RandomInt(rng, 1, 24);
  for (int index = 0; index < command_count; ++index) {
    wy_canvas_begin_path(canvas);
    wy_canvas_move_to(canvas, RandomFloat(rng, -32.0f, 128.0f), RandomFloat(rng, -32.0f, 128.0f));
    const int segment_count = RandomInt(rng, 1, 5);
    for (int segment = 0; segment < segment_count; ++segment) {
      switch (RandomInt(rng, 0, 2)) {
        case 0:
          wy_canvas_line_to(canvas, RandomFloat(rng, -32.0f, 128.0f),
                            RandomFloat(rng, -32.0f, 128.0f));
          break;
        case 1:
          wy_canvas_quad_to(canvas, RandomFloat(rng, -32.0f, 128.0f),
                            RandomFloat(rng, -32.0f, 128.0f), RandomFloat(rng, -32.0f, 128.0f),
                            RandomFloat(rng, -32.0f, 128.0f));
          break;
        default:
          wy_canvas_cubic_to(canvas, RandomFloat(rng, -32.0f, 128.0f),
                             RandomFloat(rng, -32.0f, 128.0f), RandomFloat(rng, -32.0f, 128.0f),
                             RandomFloat(rng, -32.0f, 128.0f), RandomFloat(rng, -32.0f, 128.0f),
                             RandomFloat(rng, -32.0f, 128.0f));
          break;
      }
    }
    if (RandomInt(rng, 0, 1) == 0) {
      wy_canvas_close(canvas);
    }
    wy_canvas_fill(canvas,
                   wy_color{static_cast<uint8_t>(RandomInt(rng, 0, 255)),
                            static_cast<uint8_t>(RandomInt(rng, 0, 255)),
                            static_cast<uint8_t>(RandomInt(rng, 0, 255)),
                            static_cast<uint8_t>(RandomInt(rng, 40, 255))},
                   RandomInt(rng, 0, 1) == 0 ? WY_FILL_NONZERO : WY_FILL_EVENODD);
  }

  std::string text;
  const int text_size = RandomInt(rng, 0, 20);
  text.reserve(static_cast<size_t>(text_size));
  for (int index = 0; index < text_size; ++index) {
    text.push_back(static_cast<char>(RandomInt(rng, 1, 255)));
  }
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = RandomFloat(rng, 4.0f, 32.0f);
  if (!text.empty()) {
    wy_canvas_draw_text(canvas, text.data(), static_cast<uint32_t>(text.size()),
                        wy_point{RandomFloat(rng, -16.0f, 64.0f), RandomFloat(rng, 8.0f, 96.0f)},
                        &text_style);
  }
  wy_canvas_end(canvas);

  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
}

}  // namespace

int main() {
  std::mt19937 rng(0x9e3779b9u);
  for (int iteration = 0; iteration < 64; ++iteration) {
    RunOne(rng);
  }
  std::printf("fuzz smoke: 64 iterations ok\n");
  return 0;
}
