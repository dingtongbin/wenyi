// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Focused pixel regressions for self-drawn capability fixes:
// elliptical rounded rectangles, rounded box borders, positioned canvas
// gradients and rotated conic gradient angles.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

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
  wy_style_init(&root_style, sizeof(root_style));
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
  wy_canvas_desc_init(&desc, sizeof(desc));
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
  wy_style_init(&style, sizeof(style));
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

bool NearColor(const uint8_t* pixel, wy_color color);
void SetAbsoluteStyle(wy_style* style, float x, float y, float width, float height);

bool TestMixedBorderColors() {
  const wy_color background{8, 12, 24, 255};
  const wy_color fill{14, 165, 233, 255};
  const wy_color red{255, 0, 0, 255};
  const wy_color green{0, 255, 0, 255};
  const wy_color yellow{255, 255, 0, 255};
  const wy_color cyan{0, 255, 255, 255};
  const wy_color white{255, 255, 255, 255};

  wy_context* ctx = CreateContext(96, 112, background);
  if (ctx == nullptr) {
    return false;
  }
  wy_style square = {};
  wy_style_init(&square, sizeof(square));
  SetAbsoluteStyle(&square, 8.0f, 8.0f, 64.0f, 48.0f);
  square.background = fill;
  square.border_color = white;
  square.border_colors[0] = red;
  square.border_colors[1] = green;
  square.border_colors[2] = yellow;
  square.border_colors[3] = cyan;
  for (float& width : square.border_width) {
    width = 8.0f;
  }
  if (wy_box_create(ctx, wy_context_root(ctx), &square) == 0) {
    wy_context_destroy(ctx);
    return false;
  }
  wy_style fallback = {};
  wy_style_init(&fallback, sizeof(fallback));
  SetAbsoluteStyle(&fallback, 8.0f, 64.0f, 64.0f, 24.0f);
  fallback.background = fill;
  fallback.border_color = white;
  fallback.border_colors[2] = red;
  for (float& width : fallback.border_width) {
    width = 4.0f;
  }
  if (wy_box_create(ctx, wy_context_root(ctx), &fallback) == 0) {
    wy_context_destroy(ctx);
    return false;
  }
  Raster raster;
  const bool captured = Capture(ctx, &raster);
  wy_context_destroy(ctx);
  if (!captured) {
    return false;
  }
  bool ok = Check(NearColor(Pixel(raster, 40, 11), red), "mixed border top color");
  ok = Check(NearColor(Pixel(raster, 68, 32), green), "mixed border right color") && ok;
  ok = Check(NearColor(Pixel(raster, 40, 52), yellow), "mixed border bottom color") && ok;
  ok = Check(NearColor(Pixel(raster, 12, 32), cyan), "mixed border left color") && ok;
  ok = Check(NearColor(Pixel(raster, 40, 32), fill), "mixed border interior fill") && ok;
  ok = Check(NearColor(Pixel(raster, 40, 67), white), "fallback border top color") && ok;
  ok = Check(NearColor(Pixel(raster, 40, 85), red), "fallback border bottom override") && ok;

  ctx = CreateContext(80, 80, background);
  if (ctx == nullptr) {
    return false;
  }
  wy_style rounded = {};
  wy_style_init(&rounded, sizeof(rounded));
  SetAbsoluteStyle(&rounded, 8.0f, 8.0f, 64.0f, 64.0f);
  rounded.background = fill;
  rounded.border_color = white;
  rounded.border_colors[0] = red;
  rounded.border_colors[1] = green;
  rounded.border_colors[2] = yellow;
  rounded.border_colors[3] = cyan;
  for (int index = 0; index < 4; ++index) {
    rounded.border_width[index] = 8.0f;
    rounded.border_radius[index] = 20.0f;
  }
  if (wy_box_create(ctx, wy_context_root(ctx), &rounded) == 0) {
    wy_context_destroy(ctx);
    return false;
  }
  Raster rounded_raster;
  const bool rounded_captured = Capture(ctx, &rounded_raster);
  wy_context_destroy(ctx);
  if (!rounded_captured) {
    return false;
  }
  ok = Check(NearColor(Pixel(rounded_raster, 40, 11), red), "rounded mixed top color") && ok;
  ok = Check(NearColor(Pixel(rounded_raster, 68, 40), green), "rounded mixed right color") && ok;
  ok = Check(NearColor(Pixel(rounded_raster, 40, 68), yellow), "rounded mixed bottom color") && ok;
  ok = Check(NearColor(Pixel(rounded_raster, 12, 40), cyan), "rounded mixed left color") && ok;
  ok = Check(NearColor(Pixel(rounded_raster, 40, 40), fill), "rounded mixed interior fill") && ok;
  const uint8_t* outside = Pixel(rounded_raster, 9, 9);
  ok = Check(std::abs(static_cast<int>(outside[0]) - 8) <= 3 &&
                 std::abs(static_cast<int>(outside[1]) - 12) <= 3 &&
                 std::abs(static_cast<int>(outside[2]) - 24) <= 3,
             "rounded mixed corner clipped") &&
       ok;
  const uint8_t* arc_top = Pixel(rounded_raster, 20, 14);
  ok = Check(NearColor(arc_top, red), "rounded mixed corner arc keeps top color") && ok;
  const uint8_t* arc_left = Pixel(rounded_raster, 14, 20);
  ok = Check(NearColor(arc_left, cyan), "rounded mixed corner arc keeps left color") && ok;
  return ok;
}

bool TestPositionedCanvasGradient() {
  wy_context* ctx = CreateContext(80, 48, wy_color{0, 0, 0, 255});
  if (ctx == nullptr) {
    return false;
  }
  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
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
  wy_canvas_desc_init(&desc, sizeof(desc));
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

bool NearColor(const uint8_t* pixel, wy_color color) {
  return std::abs(static_cast<int>(pixel[0]) - static_cast<int>(color.r)) <= 3 &&
         std::abs(static_cast<int>(pixel[1]) - static_cast<int>(color.g)) <= 3 &&
         std::abs(static_cast<int>(pixel[2]) - static_cast<int>(color.b)) <= 3;
}

int RoundDevice(float value) {
  return static_cast<int>(std::floor(static_cast<double>(value) + 0.5));
}

int BorderPixels(float width, float scale) { return std::max(1, RoundDevice(width * scale)); }

bool PixelNear(const uint8_t* pixel, wy_color color, int tolerance) {
  return std::abs(static_cast<int>(pixel[0]) - static_cast<int>(color.r)) <= tolerance &&
         std::abs(static_cast<int>(pixel[1]) - static_cast<int>(color.g)) <= tolerance &&
         std::abs(static_cast<int>(pixel[2]) - static_cast<int>(color.b)) <= tolerance;
}

bool CheckPixel(const Raster& raster, int x, int y, wy_color expected, const char* what,
                float scale, int tolerance = 2) {
  if (x < 0 || y < 0 || x >= static_cast<int>(raster.width) ||
      y >= static_cast<int>(raster.height)) {
    std::fprintf(stderr, "render regression failed: %s at %.2fx pixel (%d,%d) out of bounds\n",
                 what, static_cast<double>(scale), x, y);
    return false;
  }
  const uint8_t* pixel = Pixel(raster, x, y);
  if (PixelNear(pixel, expected, tolerance)) {
    return true;
  }
  std::fprintf(stderr,
               "render regression failed: %s at %.2fx pixel (%d,%d) expected "
               "(%u,%u,%u,%u) got (%u,%u,%u,%u)\n",
               what, static_cast<double>(scale), x, y, static_cast<unsigned>(expected.r),
               static_cast<unsigned>(expected.g), static_cast<unsigned>(expected.b),
               static_cast<unsigned>(expected.a), static_cast<unsigned>(pixel[0]),
               static_cast<unsigned>(pixel[1]), static_cast<unsigned>(pixel[2]),
               static_cast<unsigned>(pixel[3]));
  return false;
}

bool CheckRowSolid(const Raster& raster, int y, int x0, int x1, wy_color color, const char* what,
                   float scale, int tolerance = 2) {
  bool ok = true;
  for (int x = x0; x <= x1; ++x) {
    ok = CheckPixel(raster, x, y, color, what, scale, tolerance) && ok;
  }
  return ok;
}

bool CheckColumnSolid(const Raster& raster, int x, int y0, int y1, wy_color color, const char* what,
                      float scale, int tolerance = 2) {
  bool ok = true;
  for (int y = y0; y <= y1; ++y) {
    ok = CheckPixel(raster, x, y, color, what, scale, tolerance) && ok;
  }
  return ok;
}

wy_context* CreateScaledContext(int logical_width, int logical_height, float scale,
                                wy_color background) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = logical_width;
  config.height = logical_height;
  config.content_scale = scale;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.allow_software_fallback = 0;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return nullptr;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = background;
  if (wy_node_set_style(ctx, wy_context_root(ctx), &root_style) != WY_OK) {
    wy_context_destroy(ctx);
    return nullptr;
  }
  return ctx;
}

void SetAbsoluteStyle(wy_style* style, float x, float y, float width, float height) {
  style->position = WY_POSITION_ABSOLUTE;
  style->left.kind = WY_LENGTH_PX;
  style->left.value = x;
  style->top.kind = WY_LENGTH_PX;
  style->top.value = y;
  style->width.kind = WY_LENGTH_PX;
  style->width.value = width;
  style->height.kind = WY_LENGTH_PX;
  style->height.value = height;
}

bool TestSnappedRectFills() {
  constexpr wy_color kBackground = {255, 255, 255, 255};
  constexpr wy_color kFill = {15, 108, 189, 255};
  struct RectCase {
    float x;
    float y;
    float w;
    float h;
  };
  const RectCase cases[] = {
      {101.0f, 41.0f, 64.0f, 24.0f},
      {77.3f, 13.6f, 30.4f, 23.4f},
      {10.5f, 70.25f, 20.75f, 9.5f},
  };
  const float scales[] = {1.0f, 1.25f, 1.5f, 2.0f};
  bool ok = true;
  for (float scale : scales) {
    wy_context* ctx = CreateScaledContext(240, 120, scale, kBackground);
    ok = Check(ctx != nullptr, "snapped fill context creates") && ok;
    if (ctx == nullptr) {
      continue;
    }
    for (const RectCase& item : cases) {
      wy_style style = {};
      wy_style_init(&style, sizeof(style));
      SetAbsoluteStyle(&style, item.x, item.y, item.w, item.h);
      style.background = kFill;
      ok = Check(wy_box_create(ctx, wy_context_root(ctx), &style) != 0,
                 "snapped fill box creates") &&
           ok;
    }
    Raster raster;
    ok = Check(Capture(ctx, &raster), "snapped fill capture succeeds") && ok;
    wy_context_destroy(ctx);
    if (!ok) {
      continue;
    }
    for (const RectCase& item : cases) {
      const int x0 = RoundDevice(item.x * scale);
      const int y0 = RoundDevice(item.y * scale);
      const int x1 = RoundDevice((item.x + item.w) * scale);
      const int y1 = RoundDevice((item.y + item.h) * scale);
      const int mid_x = (x0 + x1) / 2;
      const int mid_y = (y0 + y1) / 2;
      ok = CheckPixel(raster, x0 - 1, mid_y, kBackground, "rect left has no halo", scale) && ok;
      ok = CheckPixel(raster, x1, mid_y, kBackground, "rect right has no halo", scale) && ok;
      ok = CheckPixel(raster, mid_x, y0 - 1, kBackground, "rect top has no halo", scale) && ok;
      ok = CheckPixel(raster, mid_x, y1, kBackground, "rect bottom has no halo", scale) && ok;
      ok = CheckRowSolid(raster, mid_y, x0, x1 - 1, kFill, "rect row interior is solid", scale) &&
           ok;
      ok = CheckColumnSolid(raster, mid_x, y0, y1 - 1, kFill, "rect column interior is solid",
                            scale) &&
           ok;
      ok = CheckPixel(raster, x0, y0, kFill, "rect top-left corner is snapped", scale) && ok;
      ok =
          CheckPixel(raster, x1 - 1, y1 - 1, kFill, "rect bottom-right corner is snapped", scale) &&
          ok;
    }
  }
  return ok;
}

bool TestSnappedBorders() {
  constexpr wy_color kBackground = {255, 255, 255, 255};
  constexpr wy_color kBoxFace = {245, 250, 255, 255};
  constexpr wy_color kBorder = {209, 209, 209, 255};
  struct BorderCase {
    float x;
    float y;
    float w;
    float h;
    float widths[4];  // top, right, bottom, left
  };
  const BorderCase cases[] = {
      {101.0f, 41.0f, 64.0f, 24.0f, {1.0f, 1.0f, 1.0f, 1.0f}},
      {77.3f, 13.6f, 30.4f, 23.4f, {2.0f, 1.0f, 2.0f, 1.0f}},
  };
  const float scales[] = {1.0f, 1.25f, 1.5f, 2.0f};
  bool ok = true;
  for (float scale : scales) {
    wy_context* ctx = CreateScaledContext(240, 120, scale, kBackground);
    ok = Check(ctx != nullptr, "snapped border context creates") && ok;
    if (ctx == nullptr) {
      continue;
    }
    for (const BorderCase& item : cases) {
      wy_style style = {};
      wy_style_init(&style, sizeof(style));
      SetAbsoluteStyle(&style, item.x, item.y, item.w, item.h);
      style.background = kBoxFace;
      style.border_color = kBorder;
      for (int index = 0; index < 4; ++index) {
        style.border_width[index] = item.widths[index];
      }
      ok = Check(wy_box_create(ctx, wy_context_root(ctx), &style) != 0,
                 "snapped border box creates") &&
           ok;
    }
    Raster raster;
    ok = Check(Capture(ctx, &raster), "snapped border capture succeeds") && ok;
    wy_context_destroy(ctx);
    if (!ok) {
      continue;
    }
    for (const BorderCase& item : cases) {
      const int x0 = RoundDevice(item.x * scale);
      const int y0 = RoundDevice(item.y * scale);
      const int x1 = RoundDevice((item.x + item.w) * scale);
      const int y1 = RoundDevice((item.y + item.h) * scale);
      const int left_px = BorderPixels(item.widths[3], scale);
      const int right_px = BorderPixels(item.widths[1], scale);
      const int top_px = BorderPixels(item.widths[0], scale);
      const int bottom_px = BorderPixels(item.widths[2], scale);
      const int mid_x = (x0 + x1) / 2;
      const int mid_y = (y0 + y1) / 2;
      ok = CheckPixel(raster, x0 - 1, mid_y, kBackground, "border left outer edge clean", scale) &&
           ok;
      ok = CheckRowSolid(raster, mid_y, x0, x0 + left_px - 1, kBorder,
                         "border left thickness solid", scale) &&
           ok;
      ok = CheckPixel(raster, x0 + left_px, mid_y, kBoxFace, "border left inner edge clean",
                      scale) &&
           ok;
      ok = CheckPixel(raster, x1, mid_y, kBackground, "border right outer edge clean", scale) && ok;
      ok = CheckRowSolid(raster, mid_y, x1 - right_px, x1 - 1, kBorder,
                         "border right thickness solid", scale) &&
           ok;
      ok = CheckPixel(raster, x1 - right_px - 1, mid_y, kBoxFace, "border right inner edge clean",
                      scale) &&
           ok;
      ok = CheckPixel(raster, mid_x, y0 - 1, kBackground, "border top outer edge clean", scale) &&
           ok;
      ok = CheckColumnSolid(raster, mid_x, y0, y0 + top_px - 1, kBorder,
                            "border top thickness solid", scale) &&
           ok;
      ok = CheckPixel(raster, mid_x, y0 + top_px, kBoxFace, "border top inner edge clean", scale) &&
           ok;
      ok =
          CheckPixel(raster, mid_x, y1, kBackground, "border bottom outer edge clean", scale) && ok;
      ok = CheckColumnSolid(raster, mid_x, y1 - bottom_px, y1 - 1, kBorder,
                            "border bottom thickness solid", scale) &&
           ok;
      ok = CheckPixel(raster, mid_x, y1 - bottom_px - 1, kBoxFace, "border bottom inner edge clean",
                      scale) &&
           ok;
    }
  }
  return ok;
}

bool HasIntermediatePixel(const Raster& raster, int x0, int y0, int x1, int y1, wy_color background,
                          wy_color foreground) {
  for (int y = y0; y <= y1; ++y) {
    for (int x = x0; x <= x1; ++x) {
      if (x < 0 || y < 0 || x >= static_cast<int>(raster.width) ||
          y >= static_cast<int>(raster.height)) {
        continue;
      }
      const uint8_t* pixel = Pixel(raster, x, y);
      const bool background_match = PixelNear(pixel, background, 2);
      const bool foreground_match = PixelNear(pixel, foreground, 2);
      if (!background_match && !foreground_match) {
        return true;
      }
    }
  }
  return false;
}

bool TestSnappedRoundedRectAndBorder() {
  constexpr wy_color kBackground = {255, 255, 255, 255};
  constexpr wy_color kFace = {245, 250, 255, 255};
  constexpr wy_color kFill = {15, 108, 189, 255};
  constexpr wy_color kBorder = {40, 80, 140, 255};
  const float scales[] = {1.0f, 1.25f, 1.5f, 2.0f};
  bool ok = true;
  for (float scale : scales) {
    wy_context* ctx = CreateScaledContext(240, 120, scale, kBackground);
    ok = Check(ctx != nullptr, "snapped rounded context creates") && ok;
    if (ctx == nullptr) {
      continue;
    }
    // Rounded fill at fractional logical bounds.
    wy_style fill_style = {};
    wy_style_init(&fill_style, sizeof(fill_style));
    SetAbsoluteStyle(&fill_style, 20.3f, 13.4f, 60.2f, 30.3f);
    fill_style.background = kFill;
    for (float& radius : fill_style.border_radius) {
      radius = 8.0f;
    }
    ok = Check(wy_box_create(ctx, wy_context_root(ctx), &fill_style) != 0,
               "rounded fill box creates") &&
         ok;
    // Rounded border at fractional logical bounds.
    wy_style border_style = {};
    wy_style_init(&border_style, sizeof(border_style));
    SetAbsoluteStyle(&border_style, 130.0f, 51.0f, 70.0f, 40.0f);
    border_style.background = kFace;
    border_style.border_color = kBorder;
    for (int index = 0; index < 4; ++index) {
      border_style.border_width[index] = 2.0f;
      border_style.border_radius[index] = 8.0f;
    }
    ok = Check(wy_box_create(ctx, wy_context_root(ctx), &border_style) != 0,
               "rounded border box creates") &&
         ok;
    Raster raster;
    ok = Check(Capture(ctx, &raster), "rounded capture succeeds") && ok;
    wy_context_destroy(ctx);
    if (!ok) {
      continue;
    }

    const int fx0 = RoundDevice(20.3f * scale);
    const int fy0 = RoundDevice(13.4f * scale);
    const int fx1 = RoundDevice((20.3f + 60.2f) * scale);
    const int fy1 = RoundDevice((13.4f + 30.3f) * scale);
    const int fmid_x = (fx0 + fx1) / 2;
    const int fmid_y = (fy0 + fy1) / 2;
    ok = CheckPixel(raster, fx0 - 1, fmid_y, kBackground, "rounded fill left edge clean", scale) &&
         ok;
    ok = CheckPixel(raster, fx0, fmid_y, kFill, "rounded fill left edge snapped", scale) && ok;
    ok = CheckPixel(raster, fx1 - 1, fmid_y, kFill, "rounded fill right edge snapped", scale) && ok;
    ok = CheckPixel(raster, fx1, fmid_y, kBackground, "rounded fill right edge clean", scale) && ok;
    ok = CheckPixel(raster, fmid_x, fy0, kFill, "rounded fill top edge snapped", scale) && ok;
    ok = CheckPixel(raster, fmid_x, fy0 - 1, kBackground, "rounded fill top edge clean", scale) &&
         ok;
    ok =
        CheckPixel(raster, fmid_x, fy1 - 1, kFill, "rounded fill bottom edge snapped", scale) && ok;
    ok =
        CheckPixel(raster, fmid_x, fy1, kBackground, "rounded fill bottom edge clean", scale) && ok;
    ok = Check(HasIntermediatePixel(raster, fx0, fy0, fx0 + RoundDevice(8.0f * scale),
                                    fy0 + RoundDevice(8.0f * scale), kBackground, kFill),
               "rounded fill corner keeps antialiasing") &&
         ok;

    const int bx0 = RoundDevice(130.0f * scale);
    const int by0 = RoundDevice(51.0f * scale);
    const int bx1 = RoundDevice(200.0f * scale);
    const int by1 = RoundDevice(91.0f * scale);
    const int border_px = BorderPixels(2.0f, scale);
    const int bmid_x = (bx0 + bx1) / 2;
    const int bmid_y = (by0 + by1) / 2;
    ok = CheckPixel(raster, bx0 - 1, bmid_y, kBackground, "rounded border outer edge clean",
                    scale) &&
         ok;
    ok = CheckRowSolid(raster, bmid_y, bx0, bx0 + border_px - 1, kBorder,
                       "rounded border left thickness clean", scale) &&
         ok;
    ok = CheckPixel(raster, bx0 + border_px, bmid_y, kFace, "rounded border inner edge clean",
                    scale) &&
         ok;
    ok = CheckPixel(raster, bmid_x, by0, kBorder, "rounded border top edge snapped", scale) && ok;
    ok = CheckPixel(raster, bmid_x, by0 - 1, kBackground, "rounded border top edge clean", scale) &&
         ok;
    ok = CheckPixel(raster, bmid_x, by0 + border_px, kFace, "rounded border top inner edge clean",
                    scale) &&
         ok;
    ok = Check(HasIntermediatePixel(raster, bx0, by0, bx0 + RoundDevice(8.0f * scale),
                                    by0 + RoundDevice(8.0f * scale), kBackground, kBorder),
               "rounded border corner keeps antialiasing") &&
         ok;
  }
  return ok;
}

bool RenderRotatedBox(int x_offset, Raster* out) {
  constexpr wy_color kBackground = {0, 0, 0, 255};
  constexpr wy_color kFill = {15, 108, 189, 255};
  wy_context* ctx = CreateScaledContext(160, 120, 1.5f, kBackground);
  if (ctx == nullptr) {
    return false;
  }
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  SetAbsoluteStyle(&style, 40.0f + (x_offset != 0 ? 0.3f : 0.0f), 30.0f, 40.0f, 40.0f);
  style.background = kFill;
  constexpr float kAngle = 0.5235987756f;  // 30 degrees
  style.transform[0] = std::cos(kAngle);
  style.transform[1] = std::sin(kAngle);
  style.transform[2] = -std::sin(kAngle);
  style.transform[3] = std::cos(kAngle);
  const bool created = wy_box_create(ctx, wy_context_root(ctx), &style) != 0;
  const bool captured = created && Capture(ctx, out);
  wy_context_destroy(ctx);
  return captured;
}

bool TestRotatedNodesStayUnsnapped() {
  Raster integer_origin;
  Raster fractional_origin;
  bool ok = Check(RenderRotatedBox(0, &integer_origin), "rotated box integer capture") &&
            Check(RenderRotatedBox(1, &fractional_origin), "rotated box fractional capture");
  if (!ok) {
    return false;
  }
  ok = Check(integer_origin.width == fractional_origin.width &&
                 integer_origin.height == fractional_origin.height &&
                 integer_origin.stride == fractional_origin.stride,
             "rotated captures match dimensions") &&
       ok;
  if (!ok) {
    return false;
  }
  size_t different = 0;
  for (uint32_t y = 0; y < integer_origin.height; ++y) {
    for (uint32_t x = 0; x < integer_origin.width; ++x) {
      const uint8_t* a =
          integer_origin.pixels.data() + static_cast<size_t>(y) * integer_origin.stride + x * 4;
      const uint8_t* b = fractional_origin.pixels.data() +
                         static_cast<size_t>(y) * fractional_origin.stride + x * 4;
      if (std::memcmp(a, b, 4) != 0) {
        ++different;
      }
    }
  }
  ok = Check(different > 0, "rotated node preserves subpixel position") && ok;
  ok = Check(HasIntermediatePixel(integer_origin, 30, 20, 130, 100, wy_color{0, 0, 0, 255},
                                  wy_color{15, 108, 189, 255}),
             "rotated node keeps antialiased edges") &&
       ok;
  return ok;
}

bool TestSnappedClipRect() {
  constexpr wy_color kBackground = {255, 255, 255, 255};
  constexpr wy_color kChildFill = {15, 108, 189, 255};
  const float scales[] = {1.0f, 1.25f, 1.5f, 2.0f};
  bool ok = true;
  for (float scale : scales) {
    wy_context* ctx = CreateScaledContext(240, 120, scale, kBackground);
    ok = Check(ctx != nullptr, "snapped clip context creates") && ok;
    if (ctx == nullptr) {
      continue;
    }
    wy_style container_style = {};
    wy_style_init(&container_style, sizeof(container_style));
    SetAbsoluteStyle(&container_style, 101.0f, 21.0f, 40.0f, 20.0f);
    container_style.overflow_x = WY_OVERFLOW_HIDDEN;
    container_style.overflow_y = WY_OVERFLOW_HIDDEN;
    const wy_node container = wy_box_create(ctx, wy_context_root(ctx), &container_style);
    ok = Check(container != 0, "clip container creates") && ok;
    wy_style child_style = {};
    wy_style_init(&child_style, sizeof(child_style));
    SetAbsoluteStyle(&child_style, 0.0f, 0.0f, 80.0f, 20.0f);
    child_style.background = kChildFill;
    ok = Check(wy_box_create(ctx, container, &child_style) != 0, "clip child creates") && ok;
    Raster raster;
    ok = Check(Capture(ctx, &raster), "snapped clip capture succeeds") && ok;
    wy_context_destroy(ctx);
    if (!ok) {
      continue;
    }
    const int x0 = RoundDevice(101.0f * scale);
    const int y0 = RoundDevice(21.0f * scale);
    const int x1 = RoundDevice(141.0f * scale);
    const int y1 = RoundDevice(41.0f * scale);
    const int mid_y = (y0 + y1) / 2;
    const int mid_x = (x0 + x1) / 2;
    ok = CheckPixel(raster, x0 - 1, mid_y, kBackground, "clip left edge clean", scale) && ok;
    ok = CheckPixel(raster, x0, mid_y, kChildFill, "clip left edge snapped", scale) && ok;
    ok = CheckPixel(raster, x1 - 1, mid_y, kChildFill, "clip right inner pixel solid", scale) && ok;
    ok = CheckPixel(raster, x1, mid_y, kBackground, "clip right edge clean", scale) && ok;
    ok = CheckPixel(raster, mid_x, y0 - 1, kBackground, "clip top edge clean", scale) && ok;
    ok = CheckPixel(raster, mid_x, y0, kChildFill, "clip top edge snapped", scale) && ok;
    ok =
        CheckPixel(raster, mid_x, y1 - 1, kChildFill, "clip bottom inner pixel solid", scale) && ok;
    ok = CheckPixel(raster, mid_x, y1, kBackground, "clip bottom edge clean", scale) && ok;
  }
  return ok;
}

void SetBorderWidths(wy_style* style, float top, float right, float bottom, float left) {
  style->border_width[0] = top;
  style->border_width[1] = right;
  style->border_width[2] = bottom;
  style->border_width[3] = left;
}

void SetCornerRadii(wy_style* style, float top_left, float top_right, float bottom_right,
                    float bottom_left) {
  style->border_radius[0] = top_left;
  style->border_radius[1] = top_right;
  style->border_radius[2] = bottom_right;
  style->border_radius[3] = bottom_left;
}

bool TestRoundedOverflowClipping() {
  constexpr wy_color kBackground = {10, 14, 22, 255};
  constexpr wy_color kFace = {30, 80, 140, 255};
  constexpr wy_color kBorder = {250, 210, 40, 255};
  constexpr wy_color kChildFill = {240, 240, 240, 255};
  const float scales[] = {1.0f, 1.25f, 1.5f, 2.0f};
  bool ok = true;
  for (float scale : scales) {
    wy_context* ctx = CreateScaledContext(220, 180, scale, kBackground);
    ok = Check(ctx != nullptr, "rounded overflow context creates") && ok;
    if (ctx == nullptr) {
      continue;
    }
    auto create_parent = [&](float x, float y, float w, float h, bool rounded) -> wy_node {
      wy_style parent = {};
      wy_style_init(&parent, sizeof(parent));
      SetAbsoluteStyle(&parent, x, y, w, h);
      parent.background = kFace;
      parent.border_color = kBorder;
      SetBorderWidths(&parent, 2.0f, 2.0f, 2.0f, 2.0f);
      const float radius = rounded ? 12.0f : 0.0f;
      SetCornerRadii(&parent, radius, radius, radius, radius);
      parent.overflow_x = WY_OVERFLOW_HIDDEN;
      parent.overflow_y = WY_OVERFLOW_HIDDEN;
      const wy_node box = wy_box_create(ctx, wy_context_root(ctx), &parent);
      if (box == 0) {
        return 0;
      }
      wy_style child = {};
      wy_style_init(&child, sizeof(child));
      SetAbsoluteStyle(&child, -24.0f, -24.0f, 160.0f, 120.0f);
      child.background = kChildFill;
      if (wy_box_create(ctx, box, &child) == 0) {
        return 0;
      }
      return box;
    };
    const wy_node rounded_box = create_parent(20.0f, 16.0f, 96.0f, 64.0f, true);
    const wy_node square_box = create_parent(20.0f, 100.0f, 96.0f, 64.0f, false);
    ok = Check(rounded_box != 0 && square_box != 0, "rounded overflow boxes create") && ok;
    Raster raster;
    ok = Check(Capture(ctx, &raster), "rounded overflow capture succeeds") && ok;
    wy_context_destroy(ctx);
    if (!ok) {
      continue;
    }

    const int x0 = RoundDevice(20.0f * scale);
    const int y0 = RoundDevice(16.0f * scale);
    const int x1 = RoundDevice(116.0f * scale);
    const int y1 = RoundDevice(80.0f * scale);
    const int border_px = BorderPixels(2.0f, scale);
    const int outer_radius = RoundDevice(12.0f * scale);
    const int inner_radius = outer_radius - border_px;
    const int mid_x = (x0 + x1) / 2;
    const int mid_y = (y0 + y1) / 2;
    ok = CheckPixel(raster, mid_x, mid_y, kChildFill, "rounded overflow child fills interior",
                    scale) &&
         ok;
    ok = CheckPixel(raster, x0, mid_y, kBorder, "rounded overflow left border preserved", scale) &&
         ok;
    ok = CheckPixel(raster, x0 + border_px - 1, mid_y, kBorder,
                    "rounded overflow inner border preserved", scale) &&
         ok;
    ok = CheckPixel(raster, x0 + border_px, mid_y, kChildFill,
                    "rounded overflow child meets snapped border edge", scale) &&
         ok;
    ok = CheckPixel(raster, x1 - border_px - 1, mid_y, kChildFill,
                    "rounded overflow right interior child fills", scale) &&
         ok;
    ok = CheckPixel(raster, x1 - border_px, mid_y, kBorder,
                    "rounded overflow right border preserved", scale) &&
         ok;
    // A pixel inside the rectangular padding box corner but outside both the
    // rounded clip and the outer border arc must stay parent background. A
    // rectangular-only clip lets the opaque child overwrite this corner.
    ok = CheckPixel(raster, x0 + border_px, y0 + border_px, kBackground,
                    "rounded overflow top-left corner is parent background", scale) &&
         ok;
    ok = CheckPixel(raster, x1 - border_px - 1, y1 - border_px - 1, kBackground,
                    "rounded overflow bottom-right corner is parent background", scale) &&
         ok;
    const float arc_center_x = static_cast<float>(x0 + outer_radius);
    const float arc_center_y = static_cast<float>(y0 + outer_radius);
    const float ring_radius = static_cast<float>(outer_radius + inner_radius) * 0.5f;
    const int ring_x = static_cast<int>(std::floor(arc_center_x - ring_radius * 0.70710678f));
    const int ring_y = static_cast<int>(std::floor(arc_center_y - ring_radius * 0.70710678f));
    ok = CheckPixel(raster, ring_x, ring_y, kBorder, "rounded overflow corner border arc preserved",
                    scale, 6) &&
         ok;

    // Radius zero keeps the rectangular padding-box clip.
    const int sx0 = RoundDevice(20.0f * scale);
    const int sy0 = RoundDevice(100.0f * scale);
    const int sx1 = RoundDevice(116.0f * scale);
    const int sy1 = RoundDevice(164.0f * scale);
    const int smid_x = (sx0 + sx1) / 2;
    const int smid_y = (sy0 + sy1) / 2;
    ok = CheckPixel(raster, sx0, sy0, kBorder, "square overflow corner stays border", scale) && ok;
    ok = CheckPixel(raster, sx0 + border_px, sy0 + border_px, kChildFill,
                    "square overflow inner corner keeps child fill", scale) &&
         ok;
    ok = CheckPixel(raster, sx1 - border_px - 1, sy1 - border_px - 1, kChildFill,
                    "square overflow bottom-right inner corner keeps child fill", scale) &&
         ok;
    ok = CheckPixel(raster, smid_x, sy0 + border_px, kChildFill,
                    "square overflow child meets top border", scale) &&
         ok;
    ok = CheckPixel(raster, smid_x, smid_y, kChildFill, "square overflow child fills interior",
                    scale) &&
         ok;
  }
  return ok;
}

bool TestRoundedOverflowPerCorner() {
  constexpr wy_color kBackground = {10, 14, 22, 255};
  constexpr wy_color kFace = {30, 80, 140, 255};
  constexpr wy_color kBorder = {250, 210, 40, 255};
  constexpr wy_color kChildFill = {240, 240, 240, 255};
  const float scales[] = {1.0f, 1.25f, 1.5f, 2.0f};
  bool ok = true;
  for (float scale : scales) {
    wy_context* ctx = CreateScaledContext(220, 140, scale, kBackground);
    ok = Check(ctx != nullptr, "per-corner overflow context creates") && ok;
    if (ctx == nullptr) {
      continue;
    }
    wy_style parent = {};
    wy_style_init(&parent, sizeof(parent));
    SetAbsoluteStyle(&parent, 24.0f, 20.0f, 120.0f, 64.0f);
    parent.background = kFace;
    parent.border_color = kBorder;
    SetBorderWidths(&parent, 2.0f, 1.0f, 3.0f, 2.0f);
    SetCornerRadii(&parent, 16.0f, 0.0f, 12.0f, 0.0f);
    parent.overflow_x = WY_OVERFLOW_HIDDEN;
    parent.overflow_y = WY_OVERFLOW_HIDDEN;
    const wy_node box = wy_box_create(ctx, wy_context_root(ctx), &parent);
    ok = Check(box != 0, "per-corner overflow parent creates") && ok;
    wy_style child = {};
    wy_style_init(&child, sizeof(child));
    SetAbsoluteStyle(&child, -24.0f, -24.0f, 200.0f, 140.0f);
    child.background = kChildFill;
    ok = Check(box != 0 && wy_box_create(ctx, box, &child) != 0,
               "per-corner overflow child creates") &&
         ok;
    Raster raster;
    ok = Check(Capture(ctx, &raster), "per-corner overflow capture succeeds") && ok;
    wy_context_destroy(ctx);
    if (!ok) {
      continue;
    }

    const int x0 = RoundDevice(24.0f * scale);
    const int y0 = RoundDevice(20.0f * scale);
    const int x1 = RoundDevice(144.0f * scale);
    const int y1 = RoundDevice(84.0f * scale);
    const int left_px = BorderPixels(2.0f, scale);
    const int right_px = BorderPixels(1.0f, scale);
    const int top_px = BorderPixels(2.0f, scale);
    const int bottom_px = BorderPixels(3.0f, scale);
    const int inner_x0 = x0 + left_px;
    const int inner_y0 = y0 + top_px;
    const int inner_x1 = x1 - right_px;
    const int inner_y1 = y1 - bottom_px;
    const int mid_x = (x0 + x1) / 2;
    const int mid_y = (y0 + y1) / 2;
    ok = CheckPixel(raster, mid_x, mid_y, kChildFill, "per-corner child fills interior", scale) &&
         ok;

    // Per-side border thickness around the straight edges.
    ok = CheckPixel(raster, mid_x, y0, kBorder, "per-corner top border preserved", scale) && ok;
    ok = CheckPixel(raster, mid_x, y0 + top_px - 1, kBorder, "per-corner top border thickness",
                    scale) &&
         ok;
    ok = CheckPixel(raster, mid_x, y0 + top_px, kChildFill, "per-corner top inner edge clean",
                    scale) &&
         ok;
    ok = CheckPixel(raster, x1 - 1, mid_y, kBorder, "per-corner right border preserved", scale) &&
         ok;
    ok = CheckPixel(raster, x1 - right_px, mid_y, kBorder, "per-corner right border thickness",
                    scale) &&
         ok;
    ok = CheckPixel(raster, x1 - right_px - 1, mid_y, kChildFill,
                    "per-corner right inner edge clean", scale) &&
         ok;
    ok = CheckPixel(raster, mid_x, y1 - 1, kBorder, "per-corner bottom border preserved", scale) &&
         ok;
    ok = CheckPixel(raster, mid_x, y1 - bottom_px, kBorder, "per-corner bottom border thickness",
                    scale) &&
         ok;
    ok = CheckPixel(raster, mid_x, y1 - bottom_px - 1, kChildFill,
                    "per-corner bottom inner edge clean", scale) &&
         ok;
    ok = CheckPixel(raster, x0, mid_y, kBorder, "per-corner left border preserved", scale) && ok;
    ok = CheckPixel(raster, x0 + left_px, mid_y, kChildFill, "per-corner left inner edge clean",
                    scale) &&
         ok;

    // Rounded corners: top-left radius 16 and bottom-right radius 12 clip.
    ok = CheckPixel(raster, inner_x0, inner_y0, kBackground,
                    "per-corner top-left clip corner is background", scale) &&
         ok;
    ok = CheckPixel(raster, inner_x1 - 1, inner_y1 - 1, kBackground,
                    "per-corner bottom-right clip corner is background", scale) &&
         ok;
    // Square corners: top-right and bottom-left radius 0 keep child fill.
    ok = CheckPixel(raster, inner_x1 - 1, inner_y0, kChildFill,
                    "per-corner top-right square corner keeps child fill", scale) &&
         ok;
    ok = CheckPixel(raster, inner_x0, inner_y1 - 1, kChildFill,
                    "per-corner bottom-left square corner keeps child fill", scale) &&
         ok;
    const int tl_outer = RoundDevice(16.0f * scale);
    const int tl_inner = tl_outer - left_px;
    const float tl_center_x = static_cast<float>(x0 + tl_outer);
    const float tl_center_y = static_cast<float>(y0 + tl_outer);
    const float tl_ring = static_cast<float>(tl_outer + tl_inner) * 0.5f;
    const int tl_ring_x = static_cast<int>(std::floor(tl_center_x - tl_ring * 0.70710678f));
    const int tl_ring_y = static_cast<int>(std::floor(tl_center_y - tl_ring * 0.70710678f));
    ok = CheckPixel(raster, tl_ring_x, tl_ring_y, kBorder,
                    "per-corner top-left border arc preserved", scale, 6) &&
         ok;
  }
  return ok;
}

bool TestNestedRoundedOverflowClip() {
  constexpr wy_color kBackground = {10, 14, 22, 255};
  constexpr wy_color kParentFace = {30, 80, 140, 255};
  constexpr wy_color kChildFace = {20, 140, 80, 255};
  constexpr wy_color kBorder = {250, 210, 40, 255};
  constexpr wy_color kGrandchildFill = {230, 40, 40, 255};
  const float scales[] = {1.0f, 1.25f, 1.5f, 2.0f};
  bool ok = true;
  for (float scale : scales) {
    wy_context* ctx = CreateScaledContext(220, 160, scale, kBackground);
    ok = Check(ctx != nullptr, "nested rounded overflow context creates") && ok;
    if (ctx == nullptr) {
      continue;
    }
    wy_style parent = {};
    wy_style_init(&parent, sizeof(parent));
    SetAbsoluteStyle(&parent, 24.0f, 24.0f, 140.0f, 96.0f);
    parent.background = kParentFace;
    SetCornerRadii(&parent, 24.0f, 0.0f, 0.0f, 0.0f);
    parent.overflow_x = WY_OVERFLOW_HIDDEN;
    parent.overflow_y = WY_OVERFLOW_HIDDEN;
    const wy_node outer = wy_box_create(ctx, wy_context_root(ctx), &parent);
    ok = Check(outer != 0, "nested rounded overflow parent creates") && ok;
    wy_style child = {};
    wy_style_init(&child, sizeof(child));
    SetAbsoluteStyle(&child, 0.0f, 0.0f, 120.0f, 80.0f);
    child.background = kChildFace;
    child.border_color = kBorder;
    SetBorderWidths(&child, 2.0f, 2.0f, 2.0f, 2.0f);
    SetCornerRadii(&child, 0.0f, 0.0f, 12.0f, 0.0f);
    child.overflow_x = WY_OVERFLOW_HIDDEN;
    child.overflow_y = WY_OVERFLOW_HIDDEN;
    const wy_node inner = wy_box_create(ctx, outer, &child);
    ok = Check(inner != 0, "nested rounded overflow child creates") && ok;
    wy_style grandchild = {};
    wy_style_init(&grandchild, sizeof(grandchild));
    SetAbsoluteStyle(&grandchild, -20.0f, -20.0f, 200.0f, 200.0f);
    grandchild.background = kGrandchildFill;
    ok = Check(inner != 0 && wy_box_create(ctx, inner, &grandchild) != 0,
               "nested rounded overflow grandchild creates") &&
         ok;
    Raster raster;
    ok = Check(Capture(ctx, &raster), "nested rounded overflow capture succeeds") && ok;
    wy_context_destroy(ctx);
    if (!ok) {
      continue;
    }

    const int px0 = RoundDevice(24.0f * scale);
    const int py0 = RoundDevice(24.0f * scale);
    const int px1 = RoundDevice(164.0f * scale);
    const int py1 = RoundDevice(120.0f * scale);
    const int cx1 = RoundDevice(144.0f * scale);
    const int cy1 = RoundDevice(104.0f * scale);
    const int mid_x = (px0 + cx1) / 2;
    const int mid_y = (py0 + cy1) / 2;
    ok = CheckPixel(raster, mid_x, mid_y, kGrandchildFill,
                    "nested rounded overflow grandchild fills interior", scale) &&
         ok;

    // Inner child lies inside the parent top-left rounded clip: a pixel inside
    // the child's rectangular bounds but outside the parent's rounded clip must
    // show the root background, not the grandchild.
    const int outer_corner_offset = static_cast<int>(6.0f * scale);
    ok = CheckPixel(raster, px0 + outer_corner_offset, py0 + outer_corner_offset, kBackground,
                    "nested parent rounded clip hides child corner", scale) &&
         ok;

    // The child's own bottom-right rounded clip removes the grandchild from its
    // padding-box corner and preserves the child's border arc inside it.
    const int child_border_px = BorderPixels(2.0f, scale);
    const int child_outer = RoundDevice(12.0f * scale);
    const int child_inner = child_outer - child_border_px;
    const float child_center_x = static_cast<float>(cx1 - child_outer);
    const float child_center_y = static_cast<float>(cy1 - child_outer);
    const float child_ring = static_cast<float>(child_outer + child_inner) * 0.5f;
    const int child_ring_x =
        static_cast<int>(std::floor(child_center_x + child_ring * 0.70710678f));
    const int child_ring_y =
        static_cast<int>(std::floor(child_center_y + child_ring * 0.70710678f));
    ok = CheckPixel(raster, child_ring_x, child_ring_y, kBorder,
                    "nested child corner border arc preserved", scale, 8) &&
         ok;
    ok = CheckPixel(raster, cx1 - child_border_px - 1, cy1 - child_border_px - 1, kParentFace,
                    "nested child rounded clip corner shows parent background", scale) &&
         ok;
    // The parent bottom-right corner is square, so the parent still paints
    // around the child's clipped corner.
    ok = CheckPixel(raster, (cx1 + px1) / 2, (cy1 + py1) / 2, kParentFace,
                    "nested parent paints around clipped child corner", scale) &&
         ok;
  }
  return ok;
}

bool TestTransformedRoundedOverflowClip() {
  constexpr wy_color kBackground = {10, 14, 22, 255};
  constexpr wy_color kFace = {30, 80, 140, 255};
  constexpr wy_color kBorder = {250, 210, 40, 255};
  constexpr wy_color kChildFill = {240, 240, 240, 255};
  const float scales[] = {1.0f, 1.25f, 1.5f, 2.0f};
  constexpr double kPi = 3.14159265358979323846;
  const double angle = kPi / 6.0;
  const double cosine = std::cos(angle);
  const double sine = std::sin(angle);
  const double center_x = 60.0 + 50.0;
  const double center_y = 40.0 + 35.0;
  auto map_point = [&](double local_x, double local_y, float scale, int* out_x, int* out_y) {
    const double ox = local_x - center_x;
    const double oy = local_y - center_y;
    const double rx = ox * cosine - oy * sine;
    const double ry = ox * sine + oy * cosine;
    const double dx = (center_x + rx) * static_cast<double>(scale);
    const double dy = (center_y + ry) * static_cast<double>(scale);
    *out_x = static_cast<int>(std::floor(dx));
    *out_y = static_cast<int>(std::floor(dy));
  };
  bool ok = true;
  for (float scale : scales) {
    wy_context* ctx = CreateScaledContext(220, 180, scale, kBackground);
    ok = Check(ctx != nullptr, "transformed rounded overflow context creates") && ok;
    if (ctx == nullptr) {
      continue;
    }
    wy_style parent = {};
    wy_style_init(&parent, sizeof(parent));
    SetAbsoluteStyle(&parent, 60.0f, 40.0f, 100.0f, 70.0f);
    parent.background = kFace;
    parent.border_color = kBorder;
    SetBorderWidths(&parent, 2.0f, 2.0f, 2.0f, 2.0f);
    SetCornerRadii(&parent, 16.0f, 16.0f, 16.0f, 16.0f);
    parent.transform[0] = static_cast<float>(cosine);
    parent.transform[1] = static_cast<float>(sine);
    parent.transform[2] = static_cast<float>(-sine);
    parent.transform[3] = static_cast<float>(cosine);
    parent.overflow_x = WY_OVERFLOW_HIDDEN;
    parent.overflow_y = WY_OVERFLOW_HIDDEN;
    const wy_node box = wy_box_create(ctx, wy_context_root(ctx), &parent);
    ok = Check(box != 0, "transformed rounded overflow parent creates") && ok;
    wy_style child = {};
    wy_style_init(&child, sizeof(child));
    SetAbsoluteStyle(&child, -30.0f, -30.0f, 220.0f, 160.0f);
    child.background = kChildFill;
    ok = Check(box != 0 && wy_box_create(ctx, box, &child) != 0,
               "transformed rounded overflow child creates") &&
         ok;
    Raster raster;
    ok = Check(Capture(ctx, &raster), "transformed rounded overflow capture succeeds") && ok;
    wy_context_destroy(ctx);
    if (!ok) {
      continue;
    }

    int px = 0;
    int py = 0;
    map_point(center_x, center_y, scale, &px, &py);
    ok = CheckPixel(raster, px, py, kChildFill, "transformed rounded overflow center child fill",
                    scale) &&
         ok;
    // Local (63, 43) sits inside the rotated rectangle's square top-left corner
    // but outside the rounded clip (corner arc center (76, 56), radius 16).
    map_point(63.0, 43.0, scale, &px, &py);
    ok = CheckPixel(raster, px, py, kBackground,
                    "transformed rounded overflow clips corner under rotation", scale) &&
         ok;
    // Border arc at the top-left 45 degree midpoint (radius 15, border spans
    // radii 14..16) must survive the rotated rounded clip.
    map_point(76.0 - 15.0 * 0.70710678, 56.0 - 15.0 * 0.70710678, scale, &px, &py);
    ok = CheckPixel(raster, px, py, kBorder, "transformed rounded overflow border arc preserved",
                    scale, 8) &&
         ok;
  }
  return ok;
}

bool TestSnappedCanvasRectFill() {
  constexpr wy_color kBackground = {255, 255, 255, 255};
  constexpr wy_color kFill = {15, 108, 189, 255};
  const float scales[] = {1.0f, 1.25f, 1.5f, 2.0f};
  bool ok = true;
  for (float scale : scales) {
    wy_context* ctx = CreateScaledContext(240, 120, scale, kBackground);
    ok = Check(ctx != nullptr, "snapped canvas context creates") && ok;
    if (ctx == nullptr) {
      continue;
    }
    wy_canvas_desc desc = {};
    wy_canvas_desc_init(&desc, sizeof(desc));
    desc.style.width.kind = WY_LENGTH_PX;
    desc.style.width.value = 240.0f;
    desc.style.height.kind = WY_LENGTH_PX;
    desc.style.height.value = 120.0f;
    wy_canvas* canvas = wy_canvas_begin(ctx, wy_canvas_create(ctx, wy_context_root(ctx), &desc));
    ok = Check(canvas != nullptr, "snapped canvas begins") && ok;
    if (canvas != nullptr) {
      wy_canvas_begin_path(canvas);
      wy_canvas_rect(canvas, wy_rect{101.0f, 41.0f, 64.0f, 24.0f}, 0.0f, 0.0f);
      wy_canvas_fill(canvas, kFill, WY_FILL_NONZERO);
      wy_canvas_begin_path(canvas);
      wy_canvas_rect(canvas, wy_rect{20.3f, 13.4f, 60.2f, 30.3f}, 8.0f, 8.0f);
      wy_canvas_fill(canvas, kFill, WY_FILL_NONZERO);
      wy_canvas_end(canvas);
    }
    Raster raster;
    ok = Check(Capture(ctx, &raster), "snapped canvas capture succeeds") && ok;
    wy_context_destroy(ctx);
    if (!ok) {
      continue;
    }
    const int x0 = RoundDevice(101.0f * scale);
    const int y0 = RoundDevice(41.0f * scale);
    const int x1 = RoundDevice(165.0f * scale);
    const int y1 = RoundDevice(65.0f * scale);
    const int mid_x = (x0 + x1) / 2;
    const int mid_y = (y0 + y1) / 2;
    ok = CheckPixel(raster, x0 - 1, mid_y, kBackground, "canvas fill left edge clean", scale) && ok;
    ok = CheckPixel(raster, x0, mid_y, kFill, "canvas fill left edge snapped", scale) && ok;
    ok = CheckPixel(raster, x1 - 1, mid_y, kFill, "canvas fill right edge snapped", scale) && ok;
    ok = CheckPixel(raster, x1, mid_y, kBackground, "canvas fill right edge clean", scale) && ok;
    ok = CheckPixel(raster, mid_x, y0, kFill, "canvas fill top edge snapped", scale) && ok;
    ok = CheckPixel(raster, mid_x, y0 - 1, kBackground, "canvas fill top edge clean", scale) && ok;
    ok = CheckPixel(raster, mid_x, y1 - 1, kFill, "canvas fill bottom edge snapped", scale) && ok;
    ok = CheckPixel(raster, mid_x, y1, kBackground, "canvas fill bottom edge clean", scale) && ok;

    const int rx0 = RoundDevice(20.3f * scale);
    const int ry0 = RoundDevice(13.4f * scale);
    const int rx1 = RoundDevice((20.3f + 60.2f) * scale);
    const int ry1 = RoundDevice((13.4f + 30.3f) * scale);
    const int rmid_x = (rx0 + rx1) / 2;
    const int rmid_y = (ry0 + ry1) / 2;
    ok = CheckPixel(raster, rx0 - 1, rmid_y, kBackground, "canvas rounded fill left edge clean",
                    scale) &&
         ok;
    ok = CheckPixel(raster, rx0, rmid_y, kFill, "canvas rounded fill left edge snapped", scale) &&
         ok;
    ok = CheckPixel(raster, rx1, rmid_y, kBackground, "canvas rounded fill right edge clean",
                    scale) &&
         ok;
    ok =
        CheckPixel(raster, rmid_x, ry0, kFill, "canvas rounded fill top edge snapped", scale) && ok;
    ok = CheckPixel(raster, rmid_x, ry0 - 1, kBackground, "canvas rounded fill top edge clean",
                    scale) &&
         ok;
    ok = Check(HasIntermediatePixel(raster, rx0, ry0, rx0 + RoundDevice(8.0f * scale),
                                    ry0 + RoundDevice(8.0f * scale), kBackground, kFill),
               "canvas rounded fill corner keeps antialiasing") &&
         ok;
  }
  return ok;
}

bool TestAmbientShadowLayers() {
  constexpr wy_color kBackground = {0, 0, 0, 255};
  constexpr wy_color kFill = {255, 255, 255, 255};
  constexpr wy_color kPrimary = {255, 0, 0, 255};
  constexpr wy_color kAmbient = {0, 255, 0, 255};
  auto render_case = [&](bool primary, bool ambient, bool ambient_disabled_metadata, Raster* out) {
    wy_context* ctx = CreateContext(96, 64, kBackground);
    if (ctx == nullptr) {
      return false;
    }
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    SetAbsoluteStyle(&style, 32.0f, 20.0f, 24.0f, 20.0f);
    style.background = kFill;
    if (primary) {
      style.shadow_color = kPrimary;
      style.shadow_offset_x = 12.0f;
      style.shadow_offset_y = 0.0f;
      style.shadow_blur = 0.0f;
    }
    if (ambient) {
      style.shadow_ambient_color = kAmbient;
      style.shadow_ambient_offset_x = -12.0f;
      style.shadow_ambient_offset_y = 0.0f;
      style.shadow_ambient_blur = 0.0f;
    } else if (ambient_disabled_metadata) {
      style.shadow_ambient_color = wy_color{0, 255, 0, 0};
      style.shadow_ambient_offset_x = -12.0f;
      style.shadow_ambient_offset_y = 3.0f;
      style.shadow_ambient_blur = 4.0f;
    }
    const wy_node box = wy_box_create(ctx, wy_context_root(ctx), &style);
    const bool ok = box != 0 && Capture(ctx, out);
    wy_context_destroy(ctx);
    return ok;
  };
  Raster primary_only;
  Raster disabled_metadata;
  Raster ambient_only;
  Raster both;
  bool ok = render_case(true, false, false, &primary_only);
  ok = render_case(true, false, true, &disabled_metadata) && ok;
  ok = render_case(false, true, false, &ambient_only) && ok;
  ok = render_case(true, true, false, &both) && ok;
  if (!ok) {
    return false;
  }
  // Disabled ambient metadata (alpha 0) must be byte-for-byte identical to
  // the original single-shadow path.
  ok = Check(primary_only.pixels.size() == disabled_metadata.pixels.size() &&
                 std::memcmp(primary_only.pixels.data(), disabled_metadata.pixels.data(),
                             primary_only.pixels.size()) == 0,
             "disabled ambient shadow preserves single-shadow pixels") &&
       ok;
  ok = Check(NearColor(Pixel(primary_only, 60, 30), kPrimary),
             "single primary shadow remains rendered") &&
       ok;
  ok = Check(NearColor(Pixel(primary_only, 25, 30), kBackground),
             "primary-only has no ambient shadow") &&
       ok;
  ok = Check(NearColor(Pixel(ambient_only, 25, 30), kAmbient),
             "ambient shadow renders at its offset") &&
       ok;
  ok = Check(NearColor(Pixel(ambient_only, 60, 30), kBackground),
             "ambient-only has no primary shadow") &&
       ok;
  ok = Check(NearColor(Pixel(both, 40, 30), kFill), "two-layer box fill remains visible") && ok;
  ok = Check(NearColor(Pixel(both, 25, 30), kAmbient), "two-layer ambient shadow renders") && ok;
  ok = Check(NearColor(Pixel(both, 60, 30), kPrimary), "two-layer primary shadow renders") && ok;
  return ok;
}

bool TestChoiceIndicatorThemingColors() {
  constexpr wy_color kBackground = {8, 12, 24, 255};
  constexpr wy_color kPale = {230, 220, 210, 255};
  constexpr wy_color kPurple = {160, 40, 200, 255};
  constexpr wy_color kOrange = {250, 160, 20, 255};
  constexpr wy_color kTeal = {20, 120, 130, 255};
  constexpr wy_color kMagenta = {200, 40, 160, 255};
  constexpr wy_color kYellow = {240, 220, 40, 255};
  constexpr wy_color kGray = {80, 90, 100, 255};
  constexpr wy_color kCyan = {20, 180, 210, 255};
  constexpr wy_color kThumb = {250, 140, 30, 255};
  wy_context* ctx = CreateContext(240, 180, kBackground);
  if (ctx == nullptr) {
    return false;
  }
  auto make = [&](uint32_t type, float y, float width, float height) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    SetAbsoluteStyle(&style, 10.0f, y, width, height);
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = type;
    desc.parent = wy_context_root(ctx);
    desc.style = &style;
    wy_component component = 0;
    if (wy_component_create(ctx, &desc, &component) != WY_OK) {
      return wy_component{0};
    }
    return component;
  };
  const wy_component checkbox = make(WY_TYPE_CHECKBOX, 10.0f, 120.0f, 32.0f);
  const wy_component radio = make(WY_TYPE_RADIO, 50.0f, 120.0f, 32.0f);
  const wy_component toggle = make(WY_TYPE_TOGGLE, 90.0f, 120.0f, 32.0f);
  const wy_component range = make(WY_TYPE_RANGE, 130.0f, 140.0f, 24.0f);
  bool ok = Check(checkbox != 0 && radio != 0 && toggle != 0 && range != 0,
                  "themed choice controls create");
  ok = Check(wy_component_set_color(ctx, checkbox, WY_PROP_INDICATOR_BACKGROUND_COLOR, kPale) ==
                     WY_OK &&
                 wy_component_set_color(ctx, checkbox, WY_PROP_INDICATOR_BORDER_COLOR,
                                        wy_color{40, 50, 60, 255}) == WY_OK,
             "checkbox colors set") &&
       ok;
  ok = Check(wy_component_set_color(ctx, radio, WY_PROP_INDICATOR_COLOR, kPurple) == WY_OK &&
                 wy_component_set_color(ctx, radio, WY_PROP_INDICATOR_BACKGROUND_COLOR, kPale) ==
                     WY_OK &&
                 wy_component_set_color(ctx, radio, WY_PROP_MARK_COLOR, kOrange) == WY_OK &&
                 wy_component_set_bool(ctx, radio, WY_PROP_CHECKED, 1) == WY_OK,
             "radio colors set") &&
       ok;
  ok = Check(
           wy_component_set_color(ctx, toggle, WY_PROP_TRACK_COLOR, kTeal) == WY_OK &&
               wy_component_set_color(ctx, toggle, WY_PROP_TRACK_ACTIVE_COLOR, kMagenta) == WY_OK &&
               wy_component_set_color(ctx, toggle, WY_PROP_THUMB_COLOR, kYellow) == WY_OK &&
               wy_component_set_bool(ctx, toggle, WY_PROP_CHECKED, 1) == WY_OK,
           "toggle colors set") &&
       ok;
  ok = Check(wy_component_set_color(ctx, range, WY_PROP_TRACK_COLOR, kGray) == WY_OK &&
                 wy_component_set_color(ctx, range, WY_PROP_TRACK_ACTIVE_COLOR, kCyan) == WY_OK &&
                 wy_component_set_color(ctx, range, WY_PROP_THUMB_COLOR, kThumb) == WY_OK &&
                 wy_component_invoke_set_value_f64(ctx, range, 0.5) == WY_OK,
             "range colors set") &&
       ok;
  Raster raster;
  ok = Check(Capture(ctx, &raster), "themed choice capture") && ok;
  wy_context_destroy(ctx);
  if (!ok) {
    return false;
  }
  ok = Check(NearColor(Pixel(raster, 18, 26), kPale), "checkbox indicator background color") && ok;
  ok = Check(NearColor(Pixel(raster, 18, 66), kOrange), "radio dot mark color") && ok;
  ok = Check(NearColor(Pixel(raster, 13, 66), kPale), "radio indicator background color") && ok;
  ok = Check(NearColor(Pixel(raster, 25, 106), kMagenta), "toggle active track color") && ok;
  ok = Check(NearColor(Pixel(raster, 36, 106), kYellow), "toggle thumb color") && ok;
  ok = Check(NearColor(Pixel(raster, 30, 142), kCyan), "range active fill color") && ok;
  ok = Check(NearColor(Pixel(raster, 130, 142), kGray), "range track color") && ok;
  ok = Check(NearColor(Pixel(raster, 80, 142), kThumb), "range thumb color") && ok;
  return ok;
}

bool TestScrollbarTheming() {
  constexpr wy_color kBackground = {6, 8, 12, 255};
  constexpr wy_color kTrack = {20, 30, 40, 255};
  constexpr wy_color kThumb = {200, 40, 40, 255};
  constexpr wy_color kHover = {40, 200, 40, 255};
  constexpr wy_color kPressed = {40, 40, 200, 255};
  auto create_area = [&](wy_context* ctx, float x, float y, float width, float height,
                         bool vertical, float content_width, float content_height) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    SetAbsoluteStyle(&style, x, y, width, height);
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_SCROLL_AREA;
    desc.parent = wy_context_root(ctx);
    desc.style = &style;
    wy_component area = 0;
    if (wy_component_create(ctx, &desc, &area) != WY_OK) {
      return wy_component{0};
    }
    wy_component_set_bool(ctx, area, WY_PROP_VERTICAL, vertical ? 1 : 0);
    wy_component_set_f64(ctx, area, WY_PROP_THICKNESS, 8.0);
    wy_component_set_f64(ctx, area, WY_PROP_SCROLLBAR_RADIUS, 0.0);
    wy_component_set_color(ctx, area, WY_PROP_SCROLLBAR_TRACK_COLOR, kTrack);
    wy_component_set_color(ctx, area, WY_PROP_SCROLLBAR_THUMB_COLOR, kThumb);
    wy_component_set_color(ctx, area, WY_PROP_SCROLLBAR_THUMB_HOVER_COLOR, kHover);
    wy_component_set_color(ctx, area, WY_PROP_SCROLLBAR_THUMB_PRESSED_COLOR, kPressed);
    wy_style content_style = {};
    wy_style_init(&content_style, sizeof(content_style));
    SetAbsoluteStyle(&content_style, 0.0f, 0.0f, content_width, content_height);
    wy_component_desc content_desc = wy_component_desc_zero();
    content_desc.type_id = WY_TYPE_CONTAINER;
    content_desc.parent = area;
    content_desc.style = &content_style;
    wy_component content = 0;
    if (wy_component_create(ctx, &content_desc, &content) != WY_OK) {
      return wy_component{0};
    }
    return area;
  };

  wy_context* ctx = CreateContext(120, 220, kBackground);
  if (ctx == nullptr) {
    return false;
  }
  const wy_component area = create_area(ctx, 0.0f, 0.0f, 100.0f, 80.0f, true, 100.0f, 300.0f);
  bool ok = Check(area != 0, "themed vertical scroll area creates");
  Raster raster;
  ok = Check(Capture(ctx, &raster), "themed vertical scroll area capture") && ok;
  if (ok) {
    ok = Check(NearColor(Pixel(raster, 95, 10), kThumb), "vertical scrollbar thumb color") && ok;
    ok = Check(NearColor(Pixel(raster, 95, 50), kTrack), "vertical scrollbar track color") && ok;
  }
  wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 95.0f, 10.0f, 0);
  ok = Check(Capture(ctx, &raster), "scrollbar hover capture") && ok;
  if (ok) {
    ok = Check(NearColor(Pixel(raster, 95, 10), kHover), "scrollbar thumb hover color") && ok;
  }
  wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 95.0f, 10.0f, 1);
  ok = Check(Capture(ctx, &raster), "scrollbar press capture") && ok;
  if (ok) {
    ok = Check(NearColor(Pixel(raster, 95, 10), kPressed), "scrollbar thumb pressed color") && ok;
  }
  wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 95.0f, 10.0f, 1);
  wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 5.0f, 5.0f, 0);
  ok = Check(Capture(ctx, &raster), "scrollbar release capture") && ok;
  if (ok) {
    ok = Check(NearColor(Pixel(raster, 95, 10), kThumb), "scrollbar thumb restores base color") &&
         ok;
  }
  wy_component_set_bool(ctx, area, WY_PROP_ENABLED, 0);
  wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 95.0f, 10.0f, 0);
  ok = Check(Capture(ctx, &raster), "scrollbar disabled capture") && ok;
  if (ok) {
    ok =
        Check(NearColor(Pixel(raster, 95, 10), kThumb), "scrollbar disabled uses base thumb") && ok;
  }
  wy_component_set_bool(ctx, area, WY_PROP_ENABLED, 1);

  const wy_component horizontal =
      create_area(ctx, 0.0f, 110.0f, 100.0f, 80.0f, false, 300.0f, 80.0f);
  ok = Check(horizontal != 0, "themed horizontal scroll area creates") && ok;
  ok = Check(Capture(ctx, &raster), "themed horizontal scroll area capture") && ok;
  if (ok) {
    ok = Check(NearColor(Pixel(raster, 10, 185), kThumb), "horizontal scrollbar thumb color") && ok;
    ok = Check(NearColor(Pixel(raster, 50, 185), kTrack), "horizontal scrollbar track color") && ok;
  }
  wy_context_destroy(ctx);

  ctx = CreateScaledContext(120, 100, 2.0f, kBackground);
  ok = Check(ctx != nullptr, "high-DPI scroll area context creates") && ok;
  if (ctx != nullptr) {
    const wy_component scaled_area =
        create_area(ctx, 0.0f, 0.0f, 100.0f, 80.0f, true, 100.0f, 300.0f);
    ok = Check(scaled_area != 0, "high-DPI scroll area creates") && ok;
    ok = Check(Capture(ctx, &raster), "high-DPI scroll area capture") && ok;
    if (ok) {
      ok = Check(NearColor(Pixel(raster, 190, 20), kThumb), "high-DPI scrollbar thumb color") && ok;
      ok =
          Check(NearColor(Pixel(raster, 190, 100), kTrack), "high-DPI scrollbar track color") && ok;
    }
    wy_context_destroy(ctx);
  }

  ctx = CreateContext(120, 100, kBackground);
  ok = Check(ctx != nullptr, "standalone scrollbar context creates") && ok;
  if (ctx != nullptr) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    SetAbsoluteStyle(&style, 10.0f, 0.0f, 8.0f, 100.0f);
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_SCROLLBAR;
    desc.parent = wy_context_root(ctx);
    desc.style = &style;
    wy_component bar = 0;
    ok = Check(wy_component_create(ctx, &desc, &bar) == WY_OK && bar != 0,
               "standalone scrollbar creates") &&
         ok;
    if (bar != 0) {
      wy_component_set_bool(ctx, bar, WY_PROP_VERTICAL, 1);
      wy_component_set_f64(ctx, bar, WY_PROP_THICKNESS, 8.0);
      wy_component_set_f64(ctx, bar, WY_PROP_SCROLLBAR_RADIUS, 0.0);
      wy_component_set_color(ctx, bar, WY_PROP_SCROLLBAR_TRACK_COLOR, kTrack);
      wy_component_set_color(ctx, bar, WY_PROP_SCROLLBAR_THUMB_COLOR, kThumb);
      wy_component_set_color(ctx, bar, WY_PROP_SCROLLBAR_THUMB_HOVER_COLOR, kHover);
      wy_component_set_color(ctx, bar, WY_PROP_SCROLLBAR_THUMB_PRESSED_COLOR, kPressed);
      ok = Check(Capture(ctx, &raster), "standalone scrollbar capture") && ok;
      if (ok) {
        ok = Check(NearColor(Pixel(raster, 14, 10), kThumb), "standalone scrollbar thumb color") &&
             ok;
        ok = Check(NearColor(Pixel(raster, 14, 50), kTrack), "standalone scrollbar track color") &&
             ok;
      }
      wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 14.0f, 10.0f, 0);
      ok = Check(Capture(ctx, &raster), "standalone scrollbar hover capture") && ok;
      if (ok) {
        ok = Check(NearColor(Pixel(raster, 14, 10), kHover), "standalone scrollbar hover color") &&
             ok;
      }
      wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 14.0f, 10.0f, 1);
      ok = Check(Capture(ctx, &raster), "standalone scrollbar press capture") && ok;
      if (ok) {
        ok = Check(NearColor(Pixel(raster, 14, 10), kPressed),
                   "standalone scrollbar pressed color") &&
             ok;
      }
      wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 14.0f, 10.0f, 1);
    }
    wy_context_destroy(ctx);
  }
  return ok;
}

bool TestIconButtonNativeTexture() {
  wy_context* ctx = CreateContext(96, 64, wy_color{0, 0, 0, 255});
  if (ctx == nullptr) {
    return false;
  }
  const uint8_t texels[4 * 2 * 4] = {
      255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255,
      255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255,
  };
  wy_texture_desc texture_desc = {};
  wy_texture_desc_init(&texture_desc);
  texture_desc.pixels = texels;
  texture_desc.width = 4;
  texture_desc.height = 2;
  texture_desc.stride = 16;
  texture_desc.format = WY_TEXTURE_RGBA8_UNORM;
  // Resource stores allocate handle values independently per kind, so the
  // first texture handle can equal the default font handle. Burn one texture
  // generation so the font-handle assertion below names a font-only handle.
  const wy_texture scratch_texture = wy_texture_create(ctx, &texture_desc);
  wy_texture_release(ctx, scratch_texture);
  const wy_texture texture = wy_texture_create(ctx, &texture_desc);
  bool ok = Check(texture != 0, "icon texture created");

  wy_style base = {};
  wy_style_init(&base, sizeof(base));
  base.position = WY_POSITION_ABSOLUTE;
  base.left.kind = WY_LENGTH_PX;
  base.left.value = 16.0f;
  base.top.kind = WY_LENGTH_PX;
  base.top.value = 12.0f;
  base.width.kind = WY_LENGTH_PX;
  base.width.value = 40.0f;
  base.height.kind = WY_LENGTH_PX;
  base.height.value = 40.0f;
  for (int index = 0; index < 4; ++index) {
    base.border_radius[index] = 20.0f;
    base.border_width[index] = 1.0f;
  }
  base.border_color = wy_color{16, 32, 48, 255};
  base.background = wy_color{32, 64, 96, 255};

  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_ICON_BUTTON;
  desc.parent = wy_context_root(ctx);
  desc.style = &base;
  wy_component icon = 0;
  ok = Check(wy_component_create(ctx, &desc, &icon) == WY_OK && icon != 0, "icon button created") &&
       ok;

  wy_style hover = base;
  hover.background = wy_color{48, 80, 112, 255};
  wy_style pressed = base;
  pressed.background = wy_color{64, 96, 128, 255};
  wy_style focus = base;
  focus.background = wy_color{80, 112, 144, 255};
  focus.border_color = wy_color{255, 208, 0, 255};
  wy_style disabled = base;
  disabled.background = wy_color{16, 32, 48, 255};
  ok = Check(
           wy_component_set_state_style(ctx, icon, WY_STYLE_STATE_HOVER, &hover) == WY_OK &&
               wy_component_set_state_style(ctx, icon, WY_STYLE_STATE_PRESSED, &pressed) == WY_OK &&
               wy_component_set_state_style(ctx, icon, WY_STYLE_STATE_FOCUS, &focus) == WY_OK &&
               wy_component_set_state_style(ctx, icon, WY_STYLE_STATE_DISABLED, &disabled) == WY_OK,
           "icon button state styles set") &&
       ok;
  ok = Check(wy_component_set_f64(ctx, icon, WY_PROP_SIZE, 40.0) == WY_OK &&
                 wy_component_set_handle(ctx, icon, WY_PROP_ICON, texture) == WY_OK,
             "icon button size and texture set") &&
       ok;

  Raster raster;
  ok = Check(Capture(ctx, &raster), "icon initial capture") && ok;
  if (!ok) {
    wy_texture_release(ctx, texture);
    wy_context_destroy(ctx);
    return false;
  }
  // Button layout: (16,12) 40x40 with 1px border; inner icon child is 50% of
  // the 38px content box = 19x19 centered at (36,32). WY_FIT_CONTAIN reduces
  // the 2:1 texture to 19x9.5, leaving host background above and below it.
  ok = Check(NearColor(Pixel(raster, 36, 32), wy_color{255, 0, 0, 255}),
             "native texture icon paints centered in icon button") &&
       ok;
  ok = Check(NearColor(Pixel(raster, 36, 39), base.background),
             "contained texture letterboxes inside icon box") &&
       ok;
  ok = Check(NearColor(Pixel(raster, 49, 32), base.background),
             "icon button base background surrounds native icon") &&
       ok;
  ok = Check(NearColor(Pixel(raster, 15, 11), wy_color{0, 0, 0, 255}),
             "native icon paints inside the button bounds only") &&
       ok;

  // Invalid icon handles keep the previous valid texture and do not change
  // the rendered frame.
  wy_value icon_value = wy_value_zero();
  ok = Check(wy_component_set_handle(ctx, icon, WY_PROP_ICON, 0xdeadbeefu) == WY_ERR_INVALID_HANDLE,
             "invalid icon handle rejected") &&
       ok;
  ok = Check(wy_component_get(ctx, icon, WY_PROP_ICON, &icon_value) == WY_OK &&
                 icon_value.handle == texture,
             "invalid icon handle leaves prior handle") &&
       ok;

  // Hover, pressed, focus and disabled state styles repaint the control while
  // keeping the native texture visible.
  ok = Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 36.0f, 32.0f, 0) == WY_OK,
             "icon pointer hover injection") &&
       ok;
  ok = Check(Capture(ctx, &raster), "icon hover capture") && ok;
  ok = Check(NearColor(Pixel(raster, 49, 32), hover.background),
             "icon button hover style paints around native icon") &&
       ok;
  ok = Check(NearColor(Pixel(raster, 36, 32), wy_color{255, 0, 0, 255}),
             "native icon remains visible while hovered") &&
       ok;

  ok = Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 36.0f, 32.0f, 1) == WY_OK,
             "icon pointer down injection") &&
       ok;
  ok = Check(Capture(ctx, &raster), "icon pressed capture") && ok;
  ok = Check(NearColor(Pixel(raster, 49, 32), pressed.background),
             "icon button pressed style paints around native icon") &&
       ok;
  ok = Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 36.0f, 32.0f, 1) == WY_OK &&
                 wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 88.0f, 56.0f, 0) == WY_OK,
             "icon pointer release and leave") &&
       ok;
  ok = Check(wy_component_invoke(ctx, icon, WY_ACTION_FOCUS, nullptr, 0, nullptr) == WY_OK &&
                 Capture(ctx, &raster),
             "icon focus capture") &&
       ok;
  ok = Check(NearColor(Pixel(raster, 49, 32), focus.background),
             "icon button focus style paints around native icon") &&
       ok;
  ok = Check(NearColor(Pixel(raster, 36, 32), wy_color{255, 0, 0, 255}),
             "native icon remains visible while focused") &&
       ok;
  ok = Check(wy_component_set_bool(ctx, icon, WY_PROP_ENABLED, 0) == WY_OK,
             "icon disabled property") &&
       ok;
  ok = Check(Capture(ctx, &raster), "icon disabled capture") && ok;
  ok = Check(NearColor(Pixel(raster, 49, 32), disabled.background),
             "icon button disabled style paints around native icon") &&
       ok;
  ok = Check(NearColor(Pixel(raster, 36, 32), wy_color{255, 0, 0, 255}),
             "native icon remains visible while disabled") &&
       ok;
  ok = Check(wy_component_set_bool(ctx, icon, WY_PROP_ENABLED, 1) == WY_OK,
             "icon re-enabled property") &&
       ok;

  // Reset clears the native texture image; a font handle is rejected
  // explicitly because IconButton has no font glyph payload for WY_PROP_ICON.
  ok = Check(wy_component_reset(ctx, icon, WY_PROP_ICON) == WY_OK &&
                 wy_component_get(ctx, icon, WY_PROP_ICON, &icon_value) == WY_OK &&
                 icon_value.handle == 0,
             "icon reset clears handle") &&
       ok;
  ok = Check(Capture(ctx, &raster), "icon reset capture") && ok;
  ok = Check(NearColor(Pixel(raster, 36, 32), focus.background),
             "icon reset removes native texture paint") &&
       ok;
  const wy_font font = wy_font_default(ctx);
  ok =
      Check(font != 0 &&
                wy_component_set_handle(ctx, icon, WY_PROP_ICON, font) == WY_ERR_INVALID_ARGUMENT &&
                wy_component_get(ctx, icon, WY_PROP_ICON, &icon_value) == WY_OK &&
                icon_value.handle == 0,
            "font icon handle is rejected") &&
      ok;
  ok = Check(Capture(ctx, &raster), "font icon capture") && ok;
  ok = Check(NearColor(Pixel(raster, 36, 32), focus.background),
             "rejected font icon handle does not paint texture image") &&
       ok;

  wy_texture_release(ctx, texture);
  wy_context_destroy(ctx);
  return ok;
}

bool TestScrollbarTrackColorReset() {
  constexpr wy_color kBackground = {6, 8, 12, 255};
  constexpr wy_color kExplicit = {90, 80, 70, 255};
  constexpr wy_color kTrack = {20, 30, 40, 255};
  constexpr wy_color kThumb = {200, 40, 40, 255};
  bool ok = true;
  auto check_pixel = [&](wy_context* ctx, int x, int y, wy_color expected, const char* label) {
    Raster raster;
    if (!Check(Capture(ctx, &raster), label)) {
      return false;
    }
    return Check(NearColor(Pixel(raster, x, y), expected), label);
  };
  auto make_scrollbar = [&](wy_context* ctx, float x, float y, bool vertical) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    SetAbsoluteStyle(&style, x, y, 8.0f, 8.0f);
    style.background = kExplicit;
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_SCROLLBAR;
    desc.parent = wy_context_root(ctx);
    desc.style = &style;
    wy_component bar = 0;
    if (wy_component_create(ctx, &desc, &bar) != WY_OK) {
      return wy_component{0};
    }
    wy_component_set_bool(ctx, bar, WY_PROP_VERTICAL, vertical ? 1 : 0);
    wy_component_set_f64(ctx, bar, WY_PROP_THICKNESS, 8.0);
    wy_component_set_f64(ctx, bar, WY_PROP_SCROLLBAR_RADIUS, 0.0);
    wy_component_set_color(ctx, bar, WY_PROP_SCROLLBAR_THUMB_COLOR, kThumb);
    return bar;
  };
  auto make_area = [&](wy_context* ctx, float y, bool vertical) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    SetAbsoluteStyle(&style, 0.0f, y, 100.0f, 80.0f);
    style.background = kExplicit;
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_SCROLL_AREA;
    desc.parent = wy_context_root(ctx);
    desc.style = &style;
    wy_component area = 0;
    if (wy_component_create(ctx, &desc, &area) != WY_OK) {
      return wy_component{0};
    }
    wy_component_set_bool(ctx, area, WY_PROP_VERTICAL, vertical ? 1 : 0);
    wy_component_set_f64(ctx, area, WY_PROP_THICKNESS, 8.0);
    wy_component_set_f64(ctx, area, WY_PROP_SCROLLBAR_RADIUS, 0.0);
    wy_component_set_color(ctx, area, WY_PROP_SCROLLBAR_THUMB_COLOR, kThumb);
    wy_style content_style = {};
    wy_style_init(&content_style, sizeof(content_style));
    SetAbsoluteStyle(&content_style, 0.0f, 0.0f, vertical ? 100.0f : 300.0f,
                     vertical ? 300.0f : 80.0f);
    wy_component_desc content_desc = wy_component_desc_zero();
    content_desc.type_id = WY_TYPE_CONTAINER;
    content_desc.parent = area;
    content_desc.style = &content_style;
    wy_component content = 0;
    if (wy_component_create(ctx, &content_desc, &content) != WY_OK) {
      return wy_component{0};
    }
    return area;
  };

  wy_context* ctx = CreateContext(120, 100, kBackground);
  ok = ctx != nullptr && ok;
  if (ctx != nullptr) {
    const wy_component bar = make_scrollbar(ctx, 10.0f, 0.0f, true);
    ok = bar != 0 && ok;
    ok = check_pixel(ctx, 14, 50, kExplicit, "standalone track starts explicit") && ok;
    wy_component_set_color(ctx, bar, WY_PROP_SCROLLBAR_TRACK_COLOR, kTrack);
    ok = check_pixel(ctx, 14, 50, kTrack, "standalone track property paints") && ok;
    wy_component_reset(ctx, bar, WY_PROP_SCROLLBAR_TRACK_COLOR);
    ok = check_pixel(ctx, 14, 50, kExplicit, "standalone track reset restores background") && ok;
    wy_component_set_color(ctx, bar, WY_PROP_SCROLLBAR_TRACK_COLOR, kTrack);
    wy_component_reset(ctx, bar, 0);
    wy_style restored = {};
    wy_style_init(&restored, sizeof(restored));
    SetAbsoluteStyle(&restored, 10.0f, 0.0f, 8.0f, 8.0f);
    restored.background = kExplicit;
    wy_component_set_style(ctx, bar, &restored);
    wy_component_set_bool(ctx, bar, WY_PROP_VERTICAL, 1);
    wy_component_set_f64(ctx, bar, WY_PROP_THICKNESS, 8.0);
    wy_component_set_f64(ctx, bar, WY_PROP_SCROLLBAR_RADIUS, 0.0);
    wy_component_set_color(ctx, bar, WY_PROP_SCROLLBAR_THUMB_COLOR, kThumb);
    ok = check_pixel(ctx, 14, 50, kExplicit, "standalone reset-all clears track override") && ok;
    wy_context_destroy(ctx);
  }

  ctx = CreateContext(120, 100, kBackground);
  ok = ctx != nullptr && ok;
  if (ctx != nullptr) {
    const wy_component bar = make_scrollbar(ctx, 0.0f, 20.0f, false);
    ok = bar != 0 && ok;
    ok = check_pixel(ctx, 60, 24, kExplicit, "horizontal standalone track starts explicit") && ok;
    wy_component_set_color(ctx, bar, WY_PROP_SCROLLBAR_TRACK_COLOR, kTrack);
    ok = check_pixel(ctx, 60, 24, kTrack, "horizontal standalone track paints") && ok;
    wy_component_reset(ctx, bar, WY_PROP_SCROLLBAR_TRACK_COLOR);
    ok = check_pixel(ctx, 60, 24, kExplicit,
                     "horizontal standalone track reset restores background") &&
         ok;
    wy_context_destroy(ctx);
  }

  ctx = CreateContext(120, 100, kBackground);
  ok = ctx != nullptr && ok;
  if (ctx != nullptr) {
    const wy_component area = make_area(ctx, 0.0f, true);
    ok = area != 0 && ok;
    ok = check_pixel(ctx, 95, 50, kExplicit, "vertical area track starts explicit") && ok;
    wy_component_set_color(ctx, area, WY_PROP_SCROLLBAR_TRACK_COLOR, kTrack);
    ok = check_pixel(ctx, 95, 50, kTrack, "vertical area track property paints") && ok;
    wy_component_reset(ctx, area, WY_PROP_SCROLLBAR_TRACK_COLOR);
    ok = check_pixel(ctx, 95, 50, kExplicit, "vertical area track reset restores background") && ok;
    wy_component_set_color(ctx, area, WY_PROP_SCROLLBAR_TRACK_COLOR, kTrack);
    wy_component_reset(ctx, area, 0);
    wy_style restored = {};
    wy_style_init(&restored, sizeof(restored));
    SetAbsoluteStyle(&restored, 0.0f, 0.0f, 100.0f, 80.0f);
    restored.background = kExplicit;
    wy_component_set_style(ctx, area, &restored);
    wy_component_set_bool(ctx, area, WY_PROP_VERTICAL, 1);
    wy_component_set_f64(ctx, area, WY_PROP_THICKNESS, 8.0);
    wy_component_set_f64(ctx, area, WY_PROP_SCROLLBAR_RADIUS, 0.0);
    wy_component_set_color(ctx, area, WY_PROP_SCROLLBAR_THUMB_COLOR, kThumb);
    ok = check_pixel(ctx, 95, 50, kExplicit, "vertical area reset-all clears track override") && ok;
    wy_context_destroy(ctx);
  }

  ctx = CreateContext(120, 100, kBackground);
  ok = ctx != nullptr && ok;
  if (ctx != nullptr) {
    const wy_component area = make_area(ctx, 10.0f, false);
    ok = area != 0 && ok;
    ok = check_pixel(ctx, 50, 85, kExplicit, "horizontal area track starts explicit") && ok;
    wy_component_set_color(ctx, area, WY_PROP_SCROLLBAR_TRACK_COLOR, kTrack);
    ok = check_pixel(ctx, 50, 85, kTrack, "horizontal area track property paints") && ok;
    wy_component_reset(ctx, area, WY_PROP_SCROLLBAR_TRACK_COLOR);
    ok = check_pixel(ctx, 50, 85, kExplicit, "horizontal area track reset restores background") &&
         ok;
    wy_context_destroy(ctx);
  }
  return ok;
}

bool TestListRowRecipeRendering() {
  wy_context* ctx = CreateContext(200, 120, wy_color{4, 6, 8, 255});
  if (ctx == nullptr) {
    return false;
  }
  wy_style list_style = {};
  wy_style_init(&list_style, sizeof(list_style));
  list_style.position = WY_POSITION_ABSOLUTE;
  list_style.left.kind = WY_LENGTH_PX;
  list_style.left.value = 10.0f;
  list_style.top.kind = WY_LENGTH_PX;
  list_style.top.value = 10.0f;
  list_style.width.kind = WY_LENGTH_PX;
  list_style.width.value = 120.0f;
  list_style.height.kind = WY_LENGTH_PX;
  list_style.height.value = 80.0f;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_LIST;
  desc.parent = wy_context_root(ctx);
  desc.style = &list_style;
  wy_component list = 0;
  if (wy_component_create(ctx, &desc, &list) != WY_OK) {
    wy_context_destroy(ctx);
    return false;
  }
  bool ok = Check(wy_component_set_bool(ctx, list, WY_PROP_ROW_STATE_STYLES, 1) == WY_OK,
                  "row state style opt-in");
  wy_value row_count = wy_value_i64(3);
  ok = Check(wy_component_invoke(ctx, list, WY_ACTION_SET_ITEM_COUNT, &row_count, 1, nullptr) ==
                 WY_OK,
             "row list item count") &&
       ok;
  ok = Check(wy_component_set_f64(ctx, list, WY_PROP_ITEM_HEIGHT, 20.0) == WY_OK &&
                 wy_component_set_i64(ctx, list, WY_PROP_SELECTED_INDEX, 1) == WY_OK,
             "row list setup") &&
       ok;
  wy_style normal = {};
  wy_style_init(&normal, sizeof(normal));
  normal.background = wy_color{10, 20, 30, 255};
  wy_style selected = normal;
  selected.background = wy_color{220, 40, 20, 255};
  selected.border_radius[0] = selected.border_radius[1] = 4.0f;
  selected.border_radius[2] = selected.border_radius[3] = 4.0f;
  wy_style focus = {};
  wy_style_init(&focus, sizeof(focus));
  focus.border_color = wy_color{40, 220, 60, 255};
  for (int corner = 0; corner < 4; ++corner) {
    focus.border_width[corner] = 3.0f;
  }
  ok = Check(wy_component_set_state_style(ctx, list, WY_STYLE_STATE_NORMAL, &normal) == WY_OK &&
                 wy_component_set_state_style(ctx, list, WY_STYLE_STATE_SELECTED, &selected) ==
                     WY_OK &&
                 wy_component_set_state_style(ctx, list, WY_STYLE_STATE_FOCUS, &focus) == WY_OK,
             "row recipe styles") &&
       ok;
  ok = Check(wy_component_invoke(ctx, list, WY_ACTION_FOCUS, nullptr, 0, nullptr) == WY_OK,
             "row list focus") &&
       ok;
  Raster raster;
  const bool captured = Capture(ctx, &raster);
  wy_context_destroy(ctx);
  if (!captured) {
    return false;
  }
  ok = Check(NearColor(Pixel(raster, 70, 20), normal.background),
             "row normal recipe background renders") &&
       ok;
  ok = Check(NearColor(Pixel(raster, 70, 40), selected.background),
             "selected row fill renders under focus overlay") &&
       ok;
  ok = Check(NearColor(Pixel(raster, 70, 31), focus.border_color),
             "focus recipe border renders around selected row") &&
       ok;
  return ok;
}

bool TestOpaqueRoundedBorderClip() {
  constexpr wy_color kBackground = {8, 12, 24, 255};
  constexpr wy_color kFill = {14, 165, 233, 255};
  constexpr wy_color kBorder = {248, 250, 252, 255};
  wy_context* ctx = CreateContext(110, 80, kBackground);
  if (ctx == nullptr) {
    return false;
  }
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  SetAbsoluteStyle(&style, 8.0f, 8.0f, 92.0f, 56.0f);
  style.background = kFill;
  style.border_color = kBorder;
  for (int index = 0; index < 4; ++index) {
    style.border_width[index] = 6.0f;
    style.border_radius[index] = 10.0f;
  }
  const bool created = wy_box_create(ctx, wy_context_root(ctx), &style) != 0;
  Raster raster;
  const bool captured = created && Capture(ctx, &raster);
  wy_context_destroy(ctx);
  if (!captured) {
    return false;
  }
  // Bottom-left outer corner antialiasing must composite the opaque border
  // against the background, not leak the padding-box fill through the ring.
  const uint8_t* corner = Pixel(raster, 12, 62);
  bool ok = Check(corner[1] >= 20 && corner[1] - corner[0] <= 12 && corner[2] - corner[0] <= 24,
                  "opaque rounded border outer corner has no fill halo");
  const uint8_t* ring = Pixel(raster, 10, 36);
  ok = Check(NearColor(ring, kBorder), "opaque rounded border ring stays solid") && ok;
  const uint8_t* interior = Pixel(raster, 54, 36);
  ok = Check(NearColor(interior, kFill), "opaque rounded border interior fill remains") && ok;
  return ok;
}

bool TestOpaqueRoundedBorderSharedGeometry() {
  constexpr wy_color kBackground = {8, 12, 24, 255};
  constexpr wy_color kFill = {14, 165, 233, 255};
  constexpr wy_color kBorder = {248, 250, 252, 255};
  bool ok = true;
  {
    // Fractional position/border at 1x: border hole resolves to device [2,100]
    // while an independently snapped background rect stops at x=99.
    wy_context* ctx = CreateContext(110, 44, kBackground);
    ok = Check(ctx != nullptr, "fractional border position context creates") && ok;
    if (ctx != nullptr) {
      wy_style style = {};
      wy_style_init(&style, sizeof(style));
      SetAbsoluteStyle(&style, 0.6f, 0.6f, 100.0f, 40.0f);
      style.background = kFill;
      style.border_color = kBorder;
      for (int index = 0; index < 4; ++index) {
        style.border_width[index] = 1.2f;
        style.border_radius[index] = 10.0f;
      }
      const bool created = wy_box_create(ctx, wy_context_root(ctx), &style) != 0;
      Raster raster;
      const bool captured = created && Capture(ctx, &raster);
      wy_context_destroy(ctx);
      ok = Check(captured, "fractional border position capture succeeds") && ok;
      if (captured) {
        ok = CheckPixel(raster, 99, 20, kFill, "fractional border position leaves no right gap",
                        1.0f, 4) &&
             ok;
        ok = CheckPixel(raster, 1, 20, kBorder, "fractional border position keeps left ring", 1.0f,
                        6) &&
             ok;
        ok = CheckPixel(raster, 100, 20, kBorder, "fractional border position keeps right ring",
                        1.0f, 6) &&
             ok;
      }
    }
  }
  {
    // Fractional radius/border at 1x: border hole radius resolves to 8 while
    // an independently snapped background cuts radius 9.
    wy_context* ctx = CreateContext(104, 104, kBackground);
    ok = Check(ctx != nullptr, "fractional border radius context creates") && ok;
    if (ctx != nullptr) {
      wy_style style = {};
      wy_style_init(&style, sizeof(style));
      SetAbsoluteStyle(&style, 0.0f, 0.0f, 100.0f, 100.0f);
      style.background = kFill;
      style.border_color = kBorder;
      for (int index = 0; index < 4; ++index) {
        style.border_width[index] = 1.8f;
        style.border_radius[index] = 10.4f;
      }
      const bool created = wy_box_create(ctx, wy_context_root(ctx), &style) != 0;
      Raster raster;
      const bool captured = created && Capture(ctx, &raster);
      wy_context_destroy(ctx);
      ok = Check(captured, "fractional border radius capture succeeds") && ok;
      if (captured) {
        const uint8_t* corner = Pixel(raster, 4, 4);
        ok = Check(corner[2] > corner[0] + 80,
                   "fractional border radius fills inner corner without gap") &&
             ok;
        const uint8_t* opposite = Pixel(raster, 95, 95);
        ok = Check(opposite[2] > opposite[0] + 80,
                   "fractional border radius fills opposite inner corner") &&
             ok;
      }
    }
  }
  const float scales[] = {1.25f, 1.5f};
  for (float scale : scales) {
    wy_context* ctx = CreateScaledContext(140, 90, scale, kBackground);
    ok = Check(ctx != nullptr, "scaled rounded border context creates") && ok;
    if (ctx == nullptr) {
      continue;
    }
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    SetAbsoluteStyle(&style, 10.0f, 10.0f, 80.0f, 40.0f);
    style.background = kFill;
    style.border_color = kBorder;
    for (int index = 0; index < 4; ++index) {
      style.border_width[index] = 1.0f;
      style.border_radius[index] = 10.0f;
    }
    const bool created = wy_box_create(ctx, wy_context_root(ctx), &style) != 0;
    Raster raster;
    const bool captured = created && Capture(ctx, &raster);
    wy_context_destroy(ctx);
    ok = Check(captured, "scaled rounded border capture succeeds") && ok;
    if (!captured) {
      continue;
    }
    if (scale == 1.25f) {
      ok = CheckPixel(raster, 111, 38, kFill, "1.25x rounded border fills right inner hole", scale,
                      4) &&
           ok;
    } else {
      const uint8_t* corner = Pixel(raster, 24, 18);
      ok = Check(corner[2] > corner[0] + 50,
                 "1.5x rounded border fills corner between hole and ring") &&
           ok;
    }
    const int center_x = static_cast<int>(std::lround(50.0f * scale));
    const int center_y = static_cast<int>(std::lround(30.0f * scale));
    ok = CheckPixel(raster, center_x, center_y, kFill, "scaled rounded border keeps interior fill",
                    scale, 4) &&
         ok;
    const int ring_x = RoundDevice(10.0f * scale);
    ok = CheckPixel(raster, ring_x, center_y, kBorder, "scaled rounded border keeps left ring",
                    scale, 8) &&
         ok;
  }
  return ok;
}

wy_canvas* BeginEffectCanvas(wy_context* ctx, float width, float height) {
  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = width;
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = height;
  return wy_canvas_begin(ctx, wy_canvas_create(ctx, wy_context_root(ctx), &desc));
}

void DrawCanvasEffectShape(wy_canvas* canvas, int kind, wy_color color, wy_color gradient_end) {
  if (kind == 2) {
    wy_stroke stroke = {};
    stroke.struct_size = sizeof(stroke);
    stroke.width = 10.0f;
    stroke.color = color;
    stroke.cap = WY_CAP_BUTT;
    stroke.join = WY_JOIN_MITER;
    stroke.miter_limit = 4.0f;
    wy_canvas_begin_path(canvas);
    wy_canvas_move_to(canvas, 10.0f, 20.0f);
    wy_canvas_line_to(canvas, 30.0f, 20.0f);
    wy_canvas_stroke(canvas, &stroke);
    return;
  }
  if (kind == 1) {
    const wy_gradient_stop stops[2] = {{0.0f, color}, {1.0f, gradient_end}};
    wy_gradient gradient = {};
    gradient.struct_size = sizeof(gradient);
    gradient.type = WY_GRADIENT_LINEAR;
    gradient.spread = WY_GRADIENT_PAD;
    gradient.start = wy_point{10.0f, 10.0f};
    gradient.end = wy_point{30.0f, 10.0f};
    gradient.stops = stops;
    gradient.stop_count = 2;
    wy_canvas_begin_path(canvas);
    wy_canvas_rect(canvas, wy_rect{10.0f, 10.0f, 20.0f, 20.0f}, 0.0f, 0.0f);
    wy_canvas_fill_gradient(canvas, &gradient, WY_FILL_NONZERO);
    return;
  }
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{10.0f, 10.0f, 20.0f, 20.0f}, 0.0f, 0.0f);
  wy_canvas_fill(canvas, color, WY_FILL_NONZERO);
}

const char* CanvasEffectLabel(int kind, const char* effect) {
  if (kind == 1) {
    return effect[0] == 's' ? "scaled canvas gradient shadow edge"
                            : "scaled canvas gradient blur edge";
  }
  if (kind == 2) {
    return effect[0] == 's' ? "scaled canvas stroke shadow edge" : "scaled canvas stroke blur edge";
  }
  return effect[0] == 's' ? "scaled canvas fill shadow edge" : "scaled canvas fill blur edge";
}

bool CheckScaledCanvasShadow(float scale, int kind) {
  constexpr wy_color kBackground = {255, 255, 255, 255};
  constexpr wy_color kFill = {15, 108, 189, 255};
  constexpr wy_color kGradientEnd = {239, 68, 68, 255};
  constexpr wy_color kShadow = {0, 0, 0, 255};
  constexpr float kCanvasScale = 1.5f;
  constexpr float kOffset = 8.0f;
  wy_context* ctx = CreateScaledContext(200, 100, scale, kBackground);
  bool ok = Check(ctx != nullptr, "scaled canvas shadow context creates");
  if (ctx == nullptr) {
    return false;
  }
  wy_canvas* canvas = BeginEffectCanvas(ctx, 200.0f, 100.0f);
  if (canvas == nullptr) {
    wy_context_destroy(ctx);
    return false;
  }
  wy_canvas_scale(canvas, kCanvasScale, kCanvasScale);
  wy_canvas_set_shadow(canvas, kOffset, 0.0f, 0.0f, kShadow);
  DrawCanvasEffectShape(canvas, kind, kFill, kGradientEnd);
  wy_canvas_set_shadow(canvas, 0.0f, 0.0f, 0.0f, wy_color{0, 0, 0, 0});
  wy_canvas_end(canvas);
  Raster raster;
  const bool captured = Capture(ctx, &raster);
  wy_context_destroy(ctx);
  ok = Check(captured, "scaled canvas shadow capture succeeds") && ok;
  if (!captured) {
    return false;
  }
  const int x1 = RoundDevice(45.0f * scale);
  const int y_mid = RoundDevice(30.0f * scale);
  const int offset = RoundDevice(kOffset * kCanvasScale * scale);
  ok = CheckPixel(raster, x1 + offset - 2, y_mid, kShadow, CanvasEffectLabel(kind, "shadow"), scale,
                  2) &&
       ok;
  ok = CheckPixel(raster, x1 + offset + 2, y_mid, kBackground, CanvasEffectLabel(kind, "shadow"),
                  scale, 2) &&
       ok;
  return ok;
}

bool CheckScaledCanvasBlur(float scale, int kind) {
  constexpr wy_color kBackground = {255, 255, 255, 255};
  constexpr wy_color kFill = {230, 50, 45, 255};
  constexpr wy_color kGradientEnd = {30, 80, 230, 255};
  constexpr float kCanvasScale = 1.5f;
  constexpr float kBlur = 3.0f;
  wy_context* ctx = CreateScaledContext(200, 100, scale, kBackground);
  bool ok = Check(ctx != nullptr, "scaled canvas blur context creates");
  if (ctx == nullptr) {
    return false;
  }
  wy_canvas* canvas = BeginEffectCanvas(ctx, 200.0f, 100.0f);
  if (canvas == nullptr) {
    wy_context_destroy(ctx);
    return false;
  }
  wy_canvas_scale(canvas, kCanvasScale, kCanvasScale);
  wy_canvas_set_blur(canvas, kBlur);
  DrawCanvasEffectShape(canvas, kind, kFill, kGradientEnd);
  wy_canvas_set_blur(canvas, 0.0f);
  wy_canvas_end(canvas);
  Raster raster;
  const bool captured = Capture(ctx, &raster);
  wy_context_destroy(ctx);
  ok = Check(captured, "scaled canvas blur capture succeeds") && ok;
  if (!captured) {
    return false;
  }
  const int radius = static_cast<int>(std::ceil(kBlur * kCanvasScale * scale));
  const int x1 = RoundDevice(45.0f * scale);
  const int y_mid = RoundDevice(30.0f * scale);
  const uint8_t* halo = Pixel(raster, x1 + radius - 1, y_mid);
  ok = Check(!NearColor(halo, kBackground), CanvasEffectLabel(kind, "blur")) && ok;
  const uint8_t* outside = Pixel(raster, x1 + radius + 2, y_mid);
  ok = Check(NearColor(outside, kBackground), CanvasEffectLabel(kind, "blur")) && ok;
  return ok;
}

bool TestScaledLayerEffects() {
  constexpr wy_color kBackground = {255, 255, 255, 255};
  constexpr wy_color kFill = {15, 108, 189, 255};
  constexpr wy_color kShadow = {0, 0, 0, 255};
  constexpr wy_color kBlurFill = {230, 50, 45, 255};
  const float scales[] = {1.0f, 1.25f, 1.5f, 2.0f};
  bool ok = true;
  for (float scale : scales) {
    {
      wy_context* ctx = CreateScaledContext(160, 80, scale, kBackground);
      ok = Check(ctx != nullptr, "scaled shadow context creates") && ok;
      if (ctx != nullptr) {
        wy_style style = {};
        wy_style_init(&style, sizeof(style));
        SetAbsoluteStyle(&style, 20.0f, 20.0f, 20.0f, 20.0f);
        style.background = kFill;
        style.shadow_color = kShadow;
        style.shadow_offset_x = 8.0f;
        style.shadow_offset_y = 0.0f;
        style.shadow_blur = 0.0f;
        const bool created = wy_box_create(ctx, wy_context_root(ctx), &style) != 0;
        Raster raster;
        const bool captured = created && Capture(ctx, &raster);
        wy_context_destroy(ctx);
        ok = Check(captured, "scaled shadow capture succeeds") && ok;
        if (captured) {
          const int x1 = RoundDevice(40.0f * scale);
          const int y0 = RoundDevice(20.0f * scale);
          const int y1 = RoundDevice(40.0f * scale);
          const int offset = RoundDevice(8.0f * scale);
          const int mid_y = (y0 + y1) / 2;
          ok = CheckPixel(raster, x1 + offset - 1, mid_y, kShadow,
                          "scaled shadow reaches device-offset edge", scale, 2) &&
               ok;
          ok = CheckPixel(raster, x1 + offset + 1, mid_y, kBackground,
                          "scaled shadow ends at device-offset edge", scale, 2) &&
               ok;
        }
      }
    }
    {
      wy_context* ctx = CreateScaledContext(160, 80, scale, kBackground);
      ok = Check(ctx != nullptr, "scaled blur context creates") && ok;
      if (ctx != nullptr) {
        wy_style style = {};
        wy_style_init(&style, sizeof(style));
        SetAbsoluteStyle(&style, 30.0f, 20.0f, 20.0f, 20.0f);
        style.background = kBlurFill;
        style.blur_radius = 3.0f;
        const bool created = wy_box_create(ctx, wy_context_root(ctx), &style) != 0;
        Raster raster;
        const bool captured = created && Capture(ctx, &raster);
        wy_context_destroy(ctx);
        ok = Check(captured, "scaled blur capture succeeds") && ok;
        if (captured) {
          const int radius = static_cast<int>(std::ceil(3.0f * scale));
          const int x1 = RoundDevice(50.0f * scale);
          const int mid_y = RoundDevice(30.0f * scale);
          const uint8_t* halo = Pixel(raster, x1 + radius - 1, mid_y);
          ok = Check(halo[1] < 252 || halo[2] < 252,
                     "scaled blur halo reaches scaled kernel extent") &&
               ok;
          const uint8_t* outside = Pixel(raster, x1 + radius + 2, mid_y);
          ok =
              Check(NearColor(outside, kBackground), "scaled blur ends beyond scaled kernel") && ok;
        }
      }
    }
    for (int kind = 0; kind < 3; ++kind) {
      ok = CheckScaledCanvasShadow(scale, kind) && ok;
      ok = CheckScaledCanvasBlur(scale, kind) && ok;
    }
  }
  return ok;
}

bool TestMultiScaleGradientTextAndCurves() {
  constexpr wy_color kBackground = {8, 12, 24, 255};
  constexpr wy_color kRed = {255, 0, 0, 255};
  constexpr wy_color kBlue = {0, 0, 255, 255};
  constexpr wy_color kWhite = {255, 255, 255, 255};
  constexpr wy_color kCurve = {34, 197, 94, 255};
  const float scales[] = {1.0f, 1.25f, 1.5f, 2.0f};
  bool ok = true;
  for (float scale : scales) {
    wy_context* ctx = CreateScaledContext(200, 100, scale, kBackground);
    ok = Check(ctx != nullptr, "multi-scale gradient context creates") && ok;
    if (ctx == nullptr) {
      continue;
    }
    wy_canvas_desc desc = {};
    wy_canvas_desc_init(&desc, sizeof(desc));
    desc.style.width.kind = WY_LENGTH_PX;
    desc.style.width.value = 200.0f;
    desc.style.height.kind = WY_LENGTH_PX;
    desc.style.height.value = 100.0f;
    wy_canvas* canvas = wy_canvas_begin(ctx, wy_canvas_create(ctx, wy_context_root(ctx), &desc));
    ok = Check(canvas != nullptr, "multi-scale gradient canvas begins") && ok;
    if (canvas != nullptr) {
      const wy_gradient_stop stops[2] = {{0.0f, kRed}, {1.0f, kBlue}};
      wy_gradient gradient = {};
      gradient.struct_size = sizeof(gradient);
      gradient.type = WY_GRADIENT_LINEAR;
      gradient.spread = WY_GRADIENT_PAD;
      gradient.start = wy_point{10.0f, 10.0f};
      gradient.end = wy_point{90.0f, 10.0f};
      gradient.stops = stops;
      gradient.stop_count = 2;
      wy_canvas_begin_path(canvas);
      wy_canvas_rect(canvas, wy_rect{10.0f, 10.0f, 80.0f, 24.0f}, 4.0f, 4.0f);
      wy_canvas_fill_gradient(canvas, &gradient, WY_FILL_NONZERO);

      wy_text_style text_style = {};
      wy_text_style_init(&text_style);
      text_style.size = 12.0f;
      text_style.color = kWhite;
      wy_canvas_draw_text(canvas, "Ag", 2, wy_point{110.0f, 30.0f}, &text_style);

      wy_canvas_begin_path(canvas);
      wy_canvas_circle(canvas, 160.0f, 60.0f, 14.0f);
      wy_canvas_fill(canvas, kCurve, WY_FILL_NONZERO);
      wy_canvas_end(canvas);
    }
    Raster raster;
    const bool captured = canvas != nullptr && Capture(ctx, &raster);
    wy_context_destroy(ctx);
    ok = Check(captured, "multi-scale gradient capture succeeds") && ok;
    if (!captured) {
      continue;
    }
    const int gy = RoundDevice(22.0f * scale);
    const uint8_t* left = Pixel(raster, RoundDevice(13.0f * scale), gy);
    const uint8_t* right = Pixel(raster, RoundDevice(87.0f * scale), gy);
    ok = Check(left[0] > left[2] + 150, "scaled gradient starts red") && ok;
    ok = Check(right[2] > right[0] + 150, "scaled gradient ends blue") && ok;

    int ink_min_x = static_cast<int>(raster.width);
    int ink_min_y = static_cast<int>(raster.height);
    int ink_max_x = -1;
    int ink_max_y = -1;
    int ink_count = 0;
    for (int y = 0; y < static_cast<int>(raster.height); ++y) {
      for (int x = 0; x < static_cast<int>(raster.width); ++x) {
        if (y < RoundDevice(12.0f * scale) || x > RoundDevice(146.0f * scale) ||
            x < RoundDevice(100.0f * scale)) {
          continue;
        }
        const uint8_t* pixel = Pixel(raster, x, y);
        if (pixel[0] > 150 && pixel[1] > 150 && pixel[2] > 150) {
          ++ink_count;
          ink_min_x = std::min(ink_min_x, x);
          ink_max_x = std::max(ink_max_x, x);
          ink_min_y = std::min(ink_min_y, y);
          ink_max_y = std::max(ink_max_y, y);
        }
      }
    }
    ok = Check(ink_count > 8, "scaled canvas text renders ink") && ok;
    ok = Check(ink_min_x >= static_cast<int>(std::floor(106.0f * scale)) &&
                   ink_max_x <= static_cast<int>(std::ceil(146.0f * scale)) &&
                   ink_min_y >= static_cast<int>(std::floor(15.0f * scale)) &&
                   ink_max_y <= static_cast<int>(std::ceil(34.0f * scale)),
               "scaled canvas text remains inside expected device extent") &&
         ok;

    const int circle_x0 = RoundDevice(146.0f * scale);
    const int circle_y0 = RoundDevice(46.0f * scale);
    const uint8_t* corner = Pixel(raster, circle_x0, circle_y0);
    ok =
        Check(PixelNear(corner, kBackground, 4), "scaled curve corner stays outside AA edge") && ok;
    ok = Check(HasIntermediatePixel(raster, circle_x0, circle_y0, RoundDevice(174.0f * scale),
                                    RoundDevice(56.0f * scale), kBackground, kCurve),
               "scaled curve keeps antialiasing") &&
         ok;
    const uint8_t* center = Pixel(raster, RoundDevice(160.0f * scale), RoundDevice(60.0f * scale));
    ok = Check(PixelNear(center, kCurve, 4), "scaled curve center is solid") && ok;
  }
  return ok;
}

bool ContainsNonAsciiByte(const char* text) {
  for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text); *p != 0; ++p) {
    if (*p >= 0x80) {
      return true;
    }
  }
  return false;
}

bool ContainsCodepoint(const char* text, uint32_t codepoint) {
  const unsigned char* p = reinterpret_cast<const unsigned char*>(text);
  while (*p != 0) {
    uint32_t decoded = 0;
    size_t extra = 0;
    if (*p < 0x80) {
      decoded = *p;
    } else if ((*p & 0xE0) == 0xC0) {
      decoded = *p & 0x1F;
      extra = 1;
    } else if ((*p & 0xF0) == 0xE0) {
      decoded = *p & 0x0F;
      extra = 2;
    } else if ((*p & 0xF8) == 0xF0) {
      decoded = *p & 0x07;
      extra = 3;
    } else {
      ++p;
      continue;
    }
    ++p;
    bool valid = true;
    for (size_t index = 0; index < extra; ++index) {
      if ((*p & 0xC0) != 0x80) {
        valid = false;
        break;
      }
      decoded = (decoded << 6) | (*p & 0x3F);
      ++p;
    }
    if (valid && decoded == codepoint) {
      return true;
    }
  }
  return false;
}

bool TestMultiScaleMixedScriptText() {
  constexpr wy_color kBackground = {8, 12, 24, 255};
  const char* const lines[] = {
      "wenyi multi-DPI", "中文 العربية עברית café", "العربية עברית 中文 Latin",
      "☺ ✓ ♥ 😀 🚀",     "中文 日本語 한국어",      "العربية עברית",
  };
  const float sizes[] = {20.0f, 18.0f, 18.0f, 22.0f, 20.0f, 20.0f};
  const float baselines[] = {28.0f, 68.0f, 108.0f, 152.0f, 192.0f, 232.0f};
  const int bands[6][2] = {{0, 44}, {44, 84}, {84, 124}, {124, 172}, {172, 212}, {212, 260}};
  const float scales[] = {1.0f, 1.25f, 1.5f, 2.0f};
  bool ok = true;
  ok = Check(ContainsNonAsciiByte(lines[1]) && ContainsNonAsciiByte(lines[2]) &&
                 ContainsNonAsciiByte(lines[3]) && ContainsNonAsciiByte(lines[4]) &&
                 ContainsNonAsciiByte(lines[5]),
             "mixed-script lines contain real UTF-8") &&
       ok;
  ok = Check(ContainsCodepoint(lines[1], 0x4E2D) && ContainsCodepoint(lines[1], 0x0627) &&
                 ContainsCodepoint(lines[1], 0x05E2) && ContainsCodepoint(lines[1], 0x00E9),
             "mixed LTR line has CJK/Arabic/Hebrew/Latin codepoints") &&
       ok;
  ok = Check(ContainsCodepoint(lines[2], 0x0627) && ContainsCodepoint(lines[2], 0x05E2) &&
                 ContainsCodepoint(lines[2], 0x4E2D) && ContainsCodepoint(lines[2], 'L'),
             "mixed RTL line has Arabic/Hebrew/CJK/Latin codepoints") &&
       ok;
  ok = Check(ContainsCodepoint(lines[3], 0x263A) && ContainsCodepoint(lines[3], 0x1F600) &&
                 ContainsCodepoint(lines[3], 0x1F680),
             "emoji-only line has symbol/emoji codepoints") &&
       ok;
  ok = Check(ContainsCodepoint(lines[4], 0x4E2D) && ContainsCodepoint(lines[4], 0x65E5) &&
                 ContainsCodepoint(lines[4], 0xD55C),
             "CJK-only line has Chinese/Japanese/Korean codepoints") &&
       ok;
  ok = Check(ContainsCodepoint(lines[5], 0x0627) && ContainsCodepoint(lines[5], 0x05E2),
             "RTL-only line has Arabic/Hebrew codepoints") &&
       ok;
  for (float scale : scales) {
    wy_context* ctx = CreateScaledContext(360, 260, scale, kBackground);
    ok = Check(ctx != nullptr, "mixed-script context creates") && ok;
    if (ctx == nullptr) {
      continue;
    }
    wy_canvas_desc desc = {};
    wy_canvas_desc_init(&desc, sizeof(desc));
    desc.style.width.kind = WY_LENGTH_PX;
    desc.style.width.value = 360.0f;
    desc.style.height.kind = WY_LENGTH_PX;
    desc.style.height.value = 260.0f;
    wy_canvas* canvas = wy_canvas_begin(ctx, wy_canvas_create(ctx, wy_context_root(ctx), &desc));
    ok = Check(canvas != nullptr, "mixed-script canvas begins") && ok;
    if (canvas != nullptr) {
      for (int index = 0; index < 6; ++index) {
        wy_text_style style = {};
        wy_text_style_init(&style);
        style.size = sizes[index];
        style.color = wy_color{245, 245, 250, 255};
        wy_canvas_draw_text(canvas, lines[index], static_cast<uint32_t>(std::strlen(lines[index])),
                            wy_point{12.0f, baselines[index]}, &style);
      }
      wy_canvas_end(canvas);
    }
    Raster raster;
    const bool captured = canvas != nullptr && Capture(ctx, &raster);
    wy_context_destroy(ctx);
    ok = Check(captured, "mixed-script capture succeeds") && ok;
    if (!captured) {
      continue;
    }
    for (int index = 0; index < 6; ++index) {
      const int y0 = static_cast<int>(std::floor(bands[index][0] * scale));
      const int y1 = std::min(static_cast<int>(raster.height),
                              static_cast<int>(std::ceil(bands[index][1] * scale)));
      int ink_count = 0;
      int min_x = static_cast<int>(raster.width);
      int max_x = -1;
      for (int y = y0; y < y1; ++y) {
        for (int x = 0; x < static_cast<int>(raster.width); ++x) {
          const uint8_t* pixel = Pixel(raster, x, y);
          if (!PixelNear(pixel, kBackground, 6)) {
            ++ink_count;
            min_x = std::min(min_x, x);
            max_x = std::max(max_x, x);
          }
        }
      }
      ok = Check(ink_count > 20, "scaled mixed-script line renders ink") && ok;
      ok = Check(min_x >= static_cast<int>(std::floor(8.0f * scale)) &&
                     max_x <= static_cast<int>(std::ceil(350.0f * scale)),
                 "scaled mixed-script line stays unclipped") &&
           ok;
    }
  }
  return ok;
}

double LinearChannel(uint8_t value) {
  const double srgb = static_cast<double>(value) / 255.0;
  return srgb <= 0.04045 ? srgb / 12.92 : std::pow((srgb + 0.055) / 1.055, 2.4);
}

double RelativeLuminance(wy_color color) {
  return 0.2126 * LinearChannel(color.r) + 0.7152 * LinearChannel(color.g) +
         0.0722 * LinearChannel(color.b);
}

double ContrastRatio(wy_color a, wy_color b) {
  const double la = RelativeLuminance(a);
  const double lb = RelativeLuminance(b);
  const double lighter = std::max(la, lb);
  const double darker = std::min(la, lb);
  return (lighter + 0.05) / (darker + 0.05);
}

bool TestExplicitPalettesContrastAndDensity() {
  struct PaletteCase {
    wy_color background;
    wy_color surface;
    wy_color border;
    wy_color text;
    wy_color focus;
    const char* label;
  };
  const PaletteCase palettes[] = {
      {{245, 245, 245, 255},
       {255, 255, 255, 255},
       {203, 213, 225, 255},
       {15, 23, 42, 255},
       {37, 99, 235, 255},
       "light"},
      {{15, 23, 42, 255},
       {30, 41, 59, 255},
       {71, 85, 105, 255},
       {241, 245, 249, 255},
       {96, 165, 250, 255},
       "dark"},
      {{0, 0, 0, 255},
       {0, 0, 0, 255},
       {255, 255, 255, 255},
       {255, 255, 255, 255},
       {255, 255, 0, 255},
       "high-contrast"},
  };
  bool ok = true;
  for (const PaletteCase& palette : palettes) {
    ok = Check(ContrastRatio(palette.text, palette.surface) >= 7.0,
               "explicit palette text contrast meets AAA") &&
         ok;
    ok = Check(ContrastRatio(palette.focus, palette.background) >= 3.0,
               "explicit palette focus contrast is readable") &&
         ok;
    wy_context* ctx = CreateContext(120, 80, palette.background);
    ok = Check(ctx != nullptr, "explicit palette context creates") && ok;
    if (ctx == nullptr) {
      continue;
    }
    wy_style panel = {};
    wy_style_init(&panel, sizeof(panel));
    SetAbsoluteStyle(&panel, 8.0f, 8.0f, 104.0f, 64.0f);
    panel.background = palette.surface;
    panel.border_color = palette.border;
    for (int index = 0; index < 4; ++index) {
      panel.border_width[index] = 2.0f;
      panel.border_radius[index] = 8.0f;
    }
    ok = Check(wy_box_create(ctx, wy_context_root(ctx), &panel) != 0,
               "explicit palette panel creates") &&
         ok;
    wy_style focus = {};
    wy_style_init(&focus, sizeof(focus));
    SetAbsoluteStyle(&focus, 14.0f, 58.0f, 32.0f, 6.0f);
    focus.background = palette.focus;
    focus.border_radius[0] = 3.0f;
    focus.border_radius[1] = 3.0f;
    focus.border_radius[2] = 3.0f;
    focus.border_radius[3] = 3.0f;
    ok = Check(wy_box_create(ctx, wy_context_root(ctx), &focus) != 0,
               "explicit palette focus marker creates") &&
         ok;
    wy_canvas_desc desc = {};
    wy_canvas_desc_init(&desc, sizeof(desc));
    desc.style.position = WY_POSITION_ABSOLUTE;
    desc.style.left.kind = WY_LENGTH_PX;
    desc.style.left.value = 0.0f;
    desc.style.top.kind = WY_LENGTH_PX;
    desc.style.top.value = 0.0f;
    desc.style.width.kind = WY_LENGTH_PX;
    desc.style.width.value = 120.0f;
    desc.style.height.kind = WY_LENGTH_PX;
    desc.style.height.value = 80.0f;
    wy_canvas* canvas = wy_canvas_begin(ctx, wy_canvas_create(ctx, wy_context_root(ctx), &desc));
    if (canvas != nullptr) {
      wy_text_style text_style = {};
      wy_text_style_init(&text_style);
      text_style.size = 18.0f;
      text_style.color = palette.text;
      wy_canvas_draw_text(canvas, "Aa", 2, wy_point{20.0f, 38.0f}, &text_style);
      wy_canvas_end(canvas);
    }
    Raster raster;
    const bool captured = Capture(ctx, &raster);
    wy_context_destroy(ctx);
    ok = Check(captured, "explicit palette capture succeeds") && ok;
    if (!captured) {
      continue;
    }
    const uint8_t* bg = Pixel(raster, 2, 2);
    const uint8_t* surface = Pixel(raster, 60, 50);
    const uint8_t* focus_px = Pixel(raster, 20, 61);
    ok = Check(NearColor(bg, palette.background), "palette background unchanged") && ok;
    ok = Check(NearColor(surface, palette.surface), "palette surface unchanged") && ok;
    ok = Check(NearColor(focus_px, palette.focus), "palette focus color exact") && ok;
    double max_contrast = 0.0;
    bool found_ink = false;
    for (int y = 20; y < 45; ++y) {
      for (int x = 16; x < 80; ++x) {
        const uint8_t* pixel = Pixel(raster, x, y);
        const wy_color sample{pixel[0], pixel[1], pixel[2], 255};
        if (!PixelNear(pixel, palette.surface, 6)) {
          found_ink = true;
          max_contrast = std::max(max_contrast, ContrastRatio(sample, palette.surface));
        }
      }
    }
    ok = Check(found_ink && max_contrast >= 4.5, "palette text renders readable ink") && ok;
  }

  struct DensityCase {
    float height;
    float padding;
    float gap;
  };
  const DensityCase densities[] = {{44.0f, 8.0f, 8.0f}, {32.0f, 4.0f, 4.0f}};
  wy_rect child_rects[2][2] = {};
  for (int density = 0; density < 2; ++density) {
    wy_context* ctx = CreateContext(140, 80, wy_color{8, 12, 24, 255});
    ok = Check(ctx != nullptr, "density context creates") && ok;
    if (ctx == nullptr) {
      return false;
    }
    wy_style row = {};
    wy_style_init(&row, sizeof(row));
    SetAbsoluteStyle(&row, 10.0f, 10.0f, 100.0f, densities[density].height);
    row.display = WY_DISPLAY_ROW;
    row.gap = densities[density].gap;
    row.background = wy_color{30, 41, 59, 255};
    row.border_color = wy_color{203, 213, 225, 255};
    for (int index = 0; index < 4; ++index) {
      row.padding[index] = densities[density].padding;
      row.border_width[index] = 1.0f;
    }
    const wy_node row_node = wy_box_create(ctx, wy_context_root(ctx), &row);
    wy_node cells[2] = {};
    const wy_color colors[2] = {wy_color{239, 68, 68, 255}, wy_color{34, 197, 94, 255}};
    for (int index = 0; index < 2; ++index) {
      wy_style cell = {};
      wy_style_init(&cell, sizeof(cell));
      cell.flex_grow = 1.0f;
      cell.flex_shrink = 1.0f;
      cell.flex_basis.kind = WY_LENGTH_PX;
      cell.flex_basis.value = 0.0f;
      cell.background = colors[index];
      cells[index] = wy_box_create(ctx, row_node, &cell);
      ok = Check(cells[index] != 0, "density cell creates") && ok;
    }
    Raster raster;
    const bool captured = Capture(ctx, &raster);
    for (int index = 0; index < 2; ++index) {
      child_rects[density][index] =
          cells[index] != 0 ? wy_node_get_layout(ctx, cells[index]) : wy_rect{};
    }
    wy_context_destroy(ctx);
    ok = Check(captured, "density capture succeeds") && ok;
    if (captured) {
      for (int index = 0; index < 2; ++index) {
        const wy_rect& r = child_rects[density][index];
        const int cx = static_cast<int>(std::floor(r.x + r.w * 0.5f));
        const int cy = static_cast<int>(std::floor(r.y + r.h * 0.5f));
        ok = CheckPixel(raster, cx, cy, colors[index], "density cell paints", 1.0f, 3) && ok;
      }
    }
  }
  const wy_rect& comfy_a = child_rects[0][0];
  const wy_rect& comfy_b = child_rects[0][1];
  const wy_rect& compact_a = child_rects[1][0];
  const wy_rect& compact_b = child_rects[1][1];
  const float comfy_gap = comfy_b.x - (comfy_a.x + comfy_a.w);
  const float compact_gap = compact_b.x - (compact_a.x + compact_a.w);
  ok = Check(compact_a.h < comfy_a.h && compact_gap < comfy_gap,
             "compact density reduces height and gap") &&
       ok;
  ok = Check(comfy_gap > 0.0f && compact_gap > 0.0f && comfy_b.x >= comfy_a.x + comfy_a.w &&
                 compact_b.x >= compact_a.x + compact_a.w,
             "density cells do not overlap or clip") &&
       ok;
  return ok;
}

bool TestRtlVisualMirroring() {
  constexpr wy_color kBackground = {15, 23, 42, 255};
  constexpr wy_color kAnchor = {59, 130, 246, 255};
  constexpr wy_color kPopup = {34, 197, 94, 255};
  wy_rect content_rects[2] = {};
  bool ok = true;
  for (int rtl = 0; rtl < 2; ++rtl) {
    wy_context* ctx = CreateContext(240, 180, kBackground);
    ok = Check(ctx != nullptr, "rtl context creates") && ok;
    if (ctx == nullptr) {
      return false;
    }
    wy_style anchor_style = {};
    wy_style_init(&anchor_style, sizeof(anchor_style));
    SetAbsoluteStyle(&anchor_style, 80.0f, 20.0f, 80.0f, 30.0f);
    anchor_style.background = kAnchor;
    wy_component_desc anchor_desc = wy_component_desc_zero();
    anchor_desc.type_id = WY_TYPE_CONTAINER;
    anchor_desc.parent = wy_context_root(ctx);
    anchor_desc.style = &anchor_style;
    wy_component anchor = 0;
    ok = Check(wy_component_create(ctx, &anchor_desc, &anchor) == WY_OK && anchor != 0,
               "rtl anchor creates") &&
         ok;
    wy_component_desc popup_desc = wy_component_desc_zero();
    popup_desc.type_id = WY_TYPE_POPUP;
    popup_desc.parent = wy_context_root(ctx);
    wy_component popup = 0;
    ok = Check(wy_component_create(ctx, &popup_desc, &popup) == WY_OK && popup != 0,
               "rtl popup creates") &&
         ok;
    wy_style content_style = {};
    wy_style_init(&content_style, sizeof(content_style));
    content_style.width.kind = WY_LENGTH_PX;
    content_style.width.value = 60.0f;
    content_style.height.kind = WY_LENGTH_PX;
    content_style.height.value = 30.0f;
    content_style.background = kPopup;
    wy_component_desc content_desc = wy_component_desc_zero();
    content_desc.type_id = WY_TYPE_CONTAINER;
    content_desc.parent = popup;
    content_desc.style = &content_style;
    wy_component content = 0;
    ok = Check(wy_component_create(ctx, &content_desc, &content) == WY_OK && content != 0,
               "rtl popup content creates") &&
         ok;
    if (anchor != 0 && popup != 0 && content != 0) {
      ok = Check(wy_component_set_handle(ctx, popup, WY_PROP_ANCHOR, anchor) == WY_OK,
                 "rtl anchor assignment") &&
           ok;
      ok = Check(wy_component_set_i64(ctx, popup, WY_PROP_PLACEMENT,
                                      WY_POPUP_PLACEMENT_BOTTOM_START) == WY_OK,
                 "rtl placement assignment") &&
           ok;
      ok = Check(wy_component_set_bool(ctx, popup, WY_PROP_OVERLAY_RTL, rtl) == WY_OK,
                 "rtl flag assignment") &&
           ok;
      ok = Check(wy_component_invoke(ctx, popup, WY_ACTION_SHOW, nullptr, 0, nullptr) == WY_OK,
                 "rtl popup show") &&
           ok;
      Raster raster;
      const bool captured = Capture(ctx, &raster);
      content_rects[rtl] = wy_node_get_layout(ctx, content);
      ok = Check(captured, "rtl popup capture succeeds") && ok;
      if (captured) {
        const wy_rect& r = content_rects[rtl];
        const int cx = static_cast<int>(std::floor(r.x + r.w * 0.5f));
        const int cy = static_cast<int>(std::floor(r.y + r.h * 0.5f));
        ok = CheckPixel(raster, cx, cy, kPopup, "rtl popup content paints", 1.0f, 3) && ok;
        ok = Check(r.x >= 0.0f && r.y >= 0.0f && r.x + r.w <= 240.0f && r.y + r.h <= 180.0f,
                   "rtl popup remains inside viewport without clipping") &&
             ok;
      }
    }
    wy_context_destroy(ctx);
  }
  ok = Check(content_rects[1].w == content_rects[0].w && content_rects[1].h == content_rects[0].h,
             "rtl popup keeps content size") &&
       ok;
  ok = Check(content_rects[1].x > content_rects[0].x &&
                 std::fabs(content_rects[1].x - content_rects[0].x - 20.0f) <= 1.0f,
             "rtl popup mirrors bottom-start placement") &&
       ok;
  return ok;
}

bool TestBlendQuantizationRounding() {
  wy_context* ctx = CreateContext(64, 48, wy_color{8, 12, 24, 255});
  if (ctx == nullptr) {
    return false;
  }
  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = 64.0f;
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = 48.0f;
  wy_canvas* canvas = wy_canvas_begin(ctx, wy_canvas_create(ctx, wy_context_root(ctx), &desc));
  if (canvas == nullptr) {
    wy_context_destroy(ctx);
    return false;
  }
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{0.0f, 0.0f, 32.0f, 48.0f}, 0.0f, 0.0f);
  wy_canvas_fill(canvas, wy_color{192, 132, 252, 255}, WY_FILL_NONZERO);
  wy_canvas_set_blend(canvas, WY_BLEND_MULTIPLY);
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{0.0f, 0.0f, 32.0f, 48.0f}, 0.0f, 0.0f);
  wy_canvas_fill(canvas, wy_color{74, 222, 128, 255}, WY_FILL_NONZERO);
  wy_canvas_set_blend(canvas, WY_BLEND_SRC_OVER);
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{32.0f, 0.0f, 32.0f, 48.0f}, 0.0f, 0.0f);
  wy_canvas_fill(canvas, wy_color{249, 115, 22, 255}, WY_FILL_NONZERO);
  wy_canvas_set_blend(canvas, WY_BLEND_SCREEN);
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{32.0f, 0.0f, 32.0f, 48.0f}, 0.0f, 0.0f);
  wy_canvas_fill(canvas, wy_color{56, 189, 248, 255}, WY_FILL_NONZERO);
  wy_canvas_set_blend(canvas, WY_BLEND_SRC_OVER);
  wy_canvas_end(canvas);
  Raster raster;
  const bool captured = Capture(ctx, &raster);
  wy_context_destroy(ctx);
  if (!captured) {
    return false;
  }
  bool ok = CheckPixel(raster, 16, 24, wy_color{56, 115, 126, 255},
                       "multiply blend rounds to nearest byte", 1.0f, 0) &&
            CheckPixel(raster, 48, 24, wy_color{250, 219, 249, 255},
                       "screen blend rounds to nearest byte", 1.0f, 0);
  return ok;
}

bool TestPremultipliedLayerBlur() {
  wy_context* ctx = CreateContext(96, 96, wy_color{8, 12, 24, 255});
  if (ctx == nullptr) {
    return false;
  }
  wy_style group = {};
  wy_style_init(&group, sizeof(group));
  SetAbsoluteStyle(&group, 8.0f, 8.0f, 64.0f, 64.0f);
  group.background = wy_color{0, 0, 0, 0};
  group.blur_radius = 3.0f;
  const wy_node group_node = wy_box_create(ctx, wy_context_root(ctx), &group);
  if (group_node == 0) {
    wy_context_destroy(ctx);
    return false;
  }
  wy_style orange = {};
  wy_style_init(&orange, sizeof(orange));
  SetAbsoluteStyle(&orange, 6.0f, 10.0f, 26.0f, 30.0f);
  orange.background = wy_color{251, 146, 60, 255};
  for (float& radius : orange.border_radius) {
    radius = 8.0f;
  }
  wy_style blue = {};
  wy_style_init(&blue, sizeof(blue));
  SetAbsoluteStyle(&blue, 24.0f, 22.0f, 28.0f, 26.0f);
  blue.background = wy_color{56, 189, 248, 255};
  for (float& radius : blue.border_radius) {
    radius = 8.0f;
  }
  const bool created =
      wy_box_create(ctx, group_node, &orange) != 0 && wy_box_create(ctx, group_node, &blue) != 0;
  Raster raster;
  const bool captured = created && Capture(ctx, &raster);
  wy_context_destroy(ctx);
  if (!captured) {
    return false;
  }
  // Straight-alpha blurring of transparent-black neighbors darkens this edge
  // to nearly background black; premultiplied blur keeps the orange halo.
  const uint8_t* halo = Pixel(raster, 13, 20);
  bool ok = Check(halo[0] >= 30 && halo[0] > halo[2] && halo[1] >= 20,
                  "blurred shape edge keeps unpremultiplied color halo");
  const uint8_t* core = Pixel(raster, 44, 40);
  ok = Check(core[2] >= 200 && core[0] <= 90, "blurred blue shape core stays blue") && ok;
  return ok;
}

}  // namespace

int main() {
  bool ok = true;
  ok = Check(TestEllipticalRoundedRect(), "elliptical rounded rect") && ok;
  ok = Check(TestRoundedBoxBorder(), "rounded box border") && ok;
  ok = Check(TestMixedBorderColors(), "mixed border colors") && ok;
  ok = Check(TestPositionedCanvasGradient(), "positioned canvas gradient") && ok;
  ok = Check(TestRotatedConicGradient(), "rotated conic gradient") && ok;
  ok = Check(TestIconButtonNativeTexture(), "icon button native texture") && ok;
  ok = Check(TestSnappedRectFills(), "device-pixel snapped rect fills") && ok;
  ok = Check(TestSnappedBorders(), "device-pixel snapped borders") && ok;
  ok = Check(TestSnappedRoundedRectAndBorder(), "device-pixel snapped rounded rects and borders") &&
       ok;
  ok = Check(TestRotatedNodesStayUnsnapped(), "rotated nodes stay unsnapped") && ok;
  ok = Check(TestSnappedClipRect(), "device-pixel snapped clip rects") && ok;
  ok = Check(TestRoundedOverflowClipping(), "rounded overflow clipping") && ok;
  ok = Check(TestRoundedOverflowPerCorner(), "rounded overflow per-corner radii") && ok;
  ok = Check(TestNestedRoundedOverflowClip(), "nested rounded overflow clips") && ok;
  ok = Check(TestTransformedRoundedOverflowClip(), "transformed rounded overflow clips") && ok;
  ok = Check(TestSnappedCanvasRectFill(), "device-pixel snapped canvas rect fills") && ok;
  ok = Check(TestScrollbarTheming(), "scrollbar theming") && ok;
  ok = Check(TestChoiceIndicatorThemingColors(), "choice indicator theming") && ok;
  ok = Check(TestAmbientShadowLayers(), "ambient shadow layers") && ok;
  ok = Check(TestOpaqueRoundedBorderClip(), "opaque rounded border background clip") && ok;
  ok = Check(TestOpaqueRoundedBorderSharedGeometry(),
             "opaque rounded border shared padding geometry") &&
       ok;
  ok = Check(TestBlendQuantizationRounding(), "blend quantization rounding") && ok;
  ok = Check(TestScaledLayerEffects(), "scaled layer effects") && ok;
  ok = Check(TestMultiScaleGradientTextAndCurves(), "multi-scale gradient text and curves") && ok;
  ok = Check(TestMultiScaleMixedScriptText(), "multi-scale mixed-script text") && ok;
  ok = Check(TestExplicitPalettesContrastAndDensity(), "explicit palettes contrast density") && ok;
  ok = Check(TestRtlVisualMirroring(), "rtl visual mirroring") && ok;
  ok = Check(TestPremultipliedLayerBlur(), "premultiplied layer blur") && ok;
  ok = Check(TestScrollbarTrackColorReset(), "scrollbar track color reset") && ok;
  ok = Check(TestListRowRecipeRendering(), "list row recipe rendering") && ok;
  if (ok) {
    std::printf(
        "render regressions: elliptical corners, rounded borders, positioned/rotated gradients, "
        "native icon textures, device-pixel snapping, transformed paint, premultiplied blur, "
        "rounded blend quantization, scaled effects, multi-scale gradients/text/mixed "
        "scripts/curves, explicit palettes/density and RTL mirroring ok\n");
    return 0;
  }
  return 1;
}
