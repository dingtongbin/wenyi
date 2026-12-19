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
  wy_style_init(&root_style);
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
      wy_style_init(&style);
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
      wy_style_init(&style);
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
    wy_style_init(&fill_style);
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
    wy_style_init(&border_style);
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
  wy_style_init(&style);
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
    wy_style_init(&container_style);
    SetAbsoluteStyle(&container_style, 101.0f, 21.0f, 40.0f, 20.0f);
    container_style.overflow_x = WY_OVERFLOW_HIDDEN;
    container_style.overflow_y = WY_OVERFLOW_HIDDEN;
    const wy_node container = wy_box_create(ctx, wy_context_root(ctx), &container_style);
    ok = Check(container != 0, "clip container creates") && ok;
    wy_style child_style = {};
    wy_style_init(&child_style);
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
    wy_canvas_desc_init(&desc);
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
  wy_style_init(&base);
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

  // Reset clears the native texture image; a font handle is still accepted by
  // the frozen property contract but cannot paint a glyph without a text
  // carrier, so the internal texture image stays hidden for it.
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
  ok = Check(font != 0 && wy_component_set_handle(ctx, icon, WY_PROP_ICON, font) == WY_OK &&
                 wy_component_get(ctx, icon, WY_PROP_ICON, &icon_value) == WY_OK &&
                 icon_value.handle == font,
             "font icon handle remains accepted") &&
       ok;
  ok = Check(Capture(ctx, &raster), "font icon capture") && ok;
  ok = Check(NearColor(Pixel(raster, 36, 32), focus.background),
             "font icon handle does not paint texture image") &&
       ok;

  wy_texture_release(ctx, texture);
  wy_context_destroy(ctx);
  return ok;
}

}  // namespace

int main() {
  bool ok = true;
  ok = Check(TestEllipticalRoundedRect(), "elliptical rounded rect") && ok;
  ok = Check(TestRoundedBoxBorder(), "rounded box border") && ok;
  ok = Check(TestPositionedCanvasGradient(), "positioned canvas gradient") && ok;
  ok = Check(TestRotatedConicGradient(), "rotated conic gradient") && ok;
  ok = Check(TestIconButtonNativeTexture(), "icon button native texture") && ok;
  ok = Check(TestSnappedRectFills(), "device-pixel snapped rect fills") && ok;
  ok = Check(TestSnappedBorders(), "device-pixel snapped borders") && ok;
  ok = Check(TestSnappedRoundedRectAndBorder(), "device-pixel snapped rounded rects and borders") &&
       ok;
  ok = Check(TestRotatedNodesStayUnsnapped(), "rotated nodes stay unsnapped") && ok;
  ok = Check(TestSnappedClipRect(), "device-pixel snapped clip rects") && ok;
  ok = Check(TestSnappedCanvasRectFill(), "device-pixel snapped canvas rect fills") && ok;
  if (ok) {
    std::printf(
        "render regressions: elliptical corners, rounded borders, positioned/rotated gradients, "
        "native icon textures, device-pixel snapping, transformed paint ok\n");
    return 0;
  }
  return 1;
}
