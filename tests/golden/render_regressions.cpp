// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Focused pixel regressions for self-drawn capability fixes:
// elliptical rounded rectangles, rounded box borders, positioned canvas
// gradients and rotated conic gradient angles.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "wenyi/wenyi.h"

namespace {

struct Raster {
  std::vector<uint8_t> pixels;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
};

bool Capture(wy_context* ctx, Raster* out) {
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    return false;
  }
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
  const bool ok = pixels != nullptr && width > 0 && height > 0;
  if (ok) {
    out->width = width;
    out->height = height;
    out->stride = stride;
    out->pixels.assign(pixels, pixels + static_cast<size_t>(stride) * height);
  }
  wy_image_release(image);
  return ok;
}

const uint8_t* Pixel(const Raster& raster, int x, int y) {
  return raster.pixels.data() + static_cast<size_t>(y) * raster.stride + static_cast<size_t>(x) * 4;
}

bool Check(bool condition, const char* label) {
  if (!condition) {
    std::fprintf(stderr, "render regression failed: %s\n", label);
  }
  return condition;
}

wy_context* CreateContext(int width, int height, wy_color background) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = width;
  config.height = height;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return nullptr;
  }
  wy_style root_style = {};
  wy_style_init(&root_style);
  root_style.background = background;
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  return ctx;
}

bool TestEllipticalRoundedRect() {
  wy_context* ctx = CreateContext(96, 64, wy_color{0, 0, 96, 255});
  if (ctx == nullptr) {
    return false;
  }
  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc);
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = 96.0f;
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = 64.0f;
  wy_canvas* canvas = wy_canvas_begin(ctx, wy_canvas_create(ctx, wy_context_root(ctx), &desc));
  if (canvas == nullptr) {
    wy_context_destroy(ctx);
    return false;
  }
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{8.0f, 8.0f, 80.0f, 48.0f}, 36.0f, 8.0f);
  wy_canvas_fill(canvas, wy_color{255, 0, 0, 255}, WY_FILL_NONZERO);
  wy_canvas_end(canvas);
  Raster raster;
  const bool captured = Capture(ctx, &raster);
  wy_context_destroy(ctx);
  if (!captured) {
    return false;
  }
  // With ry=8 the left side is straight from y=16..40. A renderer that reused
  // the 36 px circular corner radius leaves this interior pixel empty.
  const uint8_t* inside = Pixel(raster, 9, 18);
  bool ok = Check(inside[0] > 240 && inside[1] < 20 && inside[2] < 20,
                  "elliptical rounded rect left straight side is filled");
  const uint8_t* corner = Pixel(raster, 8, 8);
  ok = Check(corner[0] < 40 && corner[2] > 60, "elliptical rounded rect corner clipped") && ok;
  return ok;
}

bool TestRoundedBoxBorder() {
  wy_context* ctx = CreateContext(64, 64, wy_color{8, 12, 24, 255});
  if (ctx == nullptr) {
    return false;
  }
  wy_style style = {};
  wy_style_init(&style);
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = 8.0f;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = 8.0f;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 48.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 48.0f;
  style.background = wy_color{14, 165, 233, 255};
  style.border_color = wy_color{248, 250, 252, 255};
  for (int index = 0; index < 4; ++index) {
    style.border_width[index] = 6.0f;
    style.border_radius[index] = 16.0f;
  }
  if (wy_box_create(ctx, wy_context_root(ctx), &style) == 0) {
    wy_context_destroy(ctx);
    return false;
  }
  Raster raster;
  const bool captured = Capture(ctx, &raster);
  wy_context_destroy(ctx);
  if (!captured) {
    return false;
  }
  // The square border quadrants must be clipped by the rounded outer edge.
  const uint8_t* outside = Pixel(raster, 10, 10);
  bool ok = Check(outside[0] < 30 && outside[1] < 30 && outside[2] < 60,
                  "rounded border clipped corner is background");
  // The inner border radius exposes border color where a square border would
  // have left the background visible.
  const uint8_t* ring = Pixel(raster, 16, 16);
  ok = Check(ring[0] > 220 && ring[1] > 220 && ring[2] > 220,
             "rounded border inner corner is border color") &&
       ok;
  const uint8_t* inner = Pixel(raster, 32, 32);
  ok = Check(inner[2] > 200 && inner[0] < 60, "rounded border interior background") && ok;
  return ok;
}

bool TestPositionedCanvasGradient() {
  wy_context* ctx = CreateContext(80, 48, wy_color{0, 0, 0, 255});
  if (ctx == nullptr) {
    return false;
  }
  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc);
  desc.style.position = WY_POSITION_ABSOLUTE;
  desc.style.left.kind = WY_LENGTH_PX;
  desc.style.left.value = 20.0f;
  desc.style.top.kind = WY_LENGTH_PX;
  desc.style.top.value = 12.0f;
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = 40.0f;
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = 20.0f;
  wy_canvas* canvas = wy_canvas_begin(ctx, wy_canvas_create(ctx, wy_context_root(ctx), &desc));
  if (canvas == nullptr) {
    wy_context_destroy(ctx);
    return false;
  }
  const wy_gradient_stop stops[2] = {
      {0.0f, wy_color{255, 0, 0, 255}},
      {1.0f, wy_color{0, 0, 255, 255}},
  };
  wy_gradient gradient = {};
  gradient.struct_size = sizeof(gradient);
  gradient.type = WY_GRADIENT_LINEAR;
  gradient.spread = WY_GRADIENT_PAD;
  gradient.start = wy_point{0.0f, 0.0f};
  gradient.end = wy_point{40.0f, 0.0f};
  gradient.stops = stops;
  gradient.stop_count = 2;
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{0.0f, 0.0f, 40.0f, 20.0f}, 0.0f, 0.0f);
  wy_canvas_fill_gradient(canvas, &gradient, WY_FILL_NONZERO);
  wy_canvas_end(canvas);
  Raster raster;
  const bool captured = Capture(ctx, &raster);
  wy_context_destroy(ctx);
  if (!captured) {
    return false;
  }
  // The gradient must move with the positioned canvas node; an unshifted
  // gradient start would place this left-side pixel near the purple midpoint.
  const uint8_t* left = Pixel(raster, 21, 20);
  bool ok = Check(left[0] > 200 && left[2] < 70,
                  "positioned canvas gradient left side is near start stop");
  const uint8_t* right = Pixel(raster, 58, 20);
  ok = Check(right[2] > 200 && right[0] < 70,
             "positioned canvas gradient right side is near end stop") &&
       ok;
  return ok;
}

bool TestRotatedConicGradient() {
  wy_context* ctx = CreateContext(96, 96, wy_color{0, 0, 0, 255});
  if (ctx == nullptr) {
    return false;
  }
  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc);
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = 96.0f;
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = 96.0f;
  wy_canvas* canvas = wy_canvas_begin(ctx, wy_canvas_create(ctx, wy_context_root(ctx), &desc));
  if (canvas == nullptr) {
    wy_context_destroy(ctx);
    return false;
  }
  const wy_gradient_stop stops[5] = {
      {0.0f, wy_color{255, 0, 0, 255}}, {0.25f, wy_color{0, 255, 0, 255}},
      {0.5f, wy_color{0, 0, 255, 255}}, {0.75f, wy_color{255, 255, 255, 255}},
      {1.0f, wy_color{255, 0, 0, 255}},
  };
  wy_gradient gradient = {};
  gradient.struct_size = sizeof(gradient);
  gradient.type = WY_GRADIENT_CONIC;
  gradient.spread = WY_GRADIENT_PAD;
  gradient.start = wy_point{48.0f, 48.0f};
  gradient.angle = 0.0f;
  gradient.stops = stops;
  gradient.stop_count = 5;
  wy_canvas_save(canvas);
  wy_canvas_translate(canvas, 48.0f, 48.0f);
  wy_canvas_rotate(canvas, 1.5707963267948966f);
  wy_canvas_translate(canvas, -48.0f, -48.0f);
  wy_canvas_begin_path(canvas);
  wy_canvas_circle(canvas, 48.0f, 48.0f, 36.0f);
  wy_canvas_fill_gradient(canvas, &gradient, WY_FILL_NONZERO);
  wy_canvas_restore(canvas);
  wy_canvas_end(canvas);
  Raster raster;
  const bool captured = Capture(ctx, &raster);
  wy_context_destroy(ctx);
  if (!captured) {
    return false;
  }
  // After a +90 degree canvas rotation the conic zero angle points down, so
  // the right ray reads the 0.75 white stop and the bottom ray reads red.
  const uint8_t* right = Pixel(raster, 80, 48);
  bool ok = Check(right[0] > 220 && right[1] > 200 && right[2] > 200,
                  "rotated conic gradient right ray reads rotated angle");
  const uint8_t* bottom = Pixel(raster, 48, 80);
  ok = Check(bottom[0] > 220 && bottom[1] < 40 && bottom[2] < 40,
             "rotated conic gradient bottom ray reads zero angle") &&
       ok;
  return ok;
}

}  // namespace

int main() {
  bool ok = true;
  ok = Check(TestEllipticalRoundedRect(), "elliptical rounded rect") && ok;
  ok = Check(TestRoundedBoxBorder(), "rounded box border") && ok;
  ok = Check(TestPositionedCanvasGradient(), "positioned canvas gradient") && ok;
  ok = Check(TestRotatedConicGradient(), "rotated conic gradient") && ok;
  if (ok) {
    std::printf(
        "render regressions: elliptical corners, rounded borders, positioned/rotated gradients "
        "ok\n");
    return 0;
  }
  return 1;
}
