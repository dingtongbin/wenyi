// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Clipped software-renderer pixel regressions: rect clips use scissor bounds,
// rounded clips preserve analytic radii, and path clips use scanline spans.
// Clipped rendering must match the unclipped reference wherever clip coverage
// is full and must never paint outside the active clip.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "wenyi/wenyi.h"

namespace {

struct Raster {
  std::vector<uint8_t> pixels;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
};

bool Check(bool condition, const char* label) {
  if (!condition) {
    std::fprintf(stderr, "software clip test failed: %s\n", label);
  }
  return condition;
}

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
  const bool ok = pixels != nullptr && width > 0 && height > 0 && stride >= width * 4;
  if (ok) {
    out->width = width;
    out->height = height;
    out->stride = width * 4;
    out->pixels.assign(static_cast<size_t>(out->stride) * height, 0);
    for (uint32_t y = 0; y < height; ++y) {
      std::memcpy(out->pixels.data() + static_cast<size_t>(y) * out->stride,
                  pixels + static_cast<size_t>(y) * stride, out->stride);
    }
  }
  wy_image_release(image);
  return ok;
}

const uint8_t* Pixel(const Raster& raster, int x, int y) {
  return raster.pixels.data() + static_cast<size_t>(y) * raster.stride + static_cast<size_t>(x) * 4;
}

int RoundDevice(float value) {
  return static_cast<int>(std::floor(static_cast<double>(value) + 0.5));
}

wy_context* CreateContext(int logical_width, int logical_height, float scale, wy_color background) {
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

void SetAbsoluteBoxStyle(wy_style* style, float x, float y, float width, float height) {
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

wy_texture CreateTestTexture(wy_context* ctx) {
  const uint8_t texels[4 * 4 * 4] = {
      255, 80,  40, 255, 255, 80,  40, 255, 40, 180, 240, 255, 40, 180, 240, 255,
      255, 80,  40, 255, 255, 80,  40, 255, 40, 180, 240, 255, 40, 180, 240, 255,
      250, 220, 60, 255, 250, 220, 60, 255, 70, 210, 120, 255, 70, 210, 120, 255,
      250, 220, 60, 255, 250, 220, 60, 255, 70, 210, 120, 255, 70, 210, 120, 255,
  };
  wy_texture_desc desc = {};
  wy_texture_desc_init(&desc);
  desc.pixels = texels;
  desc.width = 4;
  desc.height = 4;
  desc.stride = 16;
  desc.format = WY_TEXTURE_RGBA8_UNORM;
  return wy_texture_create(ctx, &desc);
}

enum class ClipMode { kUnclipped, kUnclippedNested, kRect, kRounded, kNested };

constexpr wy_color kRootBackground = {12, 16, 24, 255};
constexpr wy_color kParentFace = {40, 90, 150, 255};
constexpr wy_color kChildFill = {232, 228, 214, 255};
constexpr wy_color kInnerFace = {28, 120, 92, 255};
constexpr int kSceneWidth = 260;
constexpr int kSceneHeight = 200;
constexpr float kParentX = 30.0f;
constexpr float kParentY = 25.0f;
constexpr float kParentWidth = 180.0f;
constexpr float kParentHeight = 140.0f;
constexpr float kInnerX = 18.0f;
constexpr float kInnerY = 14.0f;
constexpr float kInnerWidth = 120.0f;
constexpr float kInnerHeight = 92.0f;

bool BuildClippedScene(wy_context* ctx, ClipMode mode) {
  wy_style parent_style = {};
  wy_style_init(&parent_style, sizeof(parent_style));
  SetAbsoluteBoxStyle(&parent_style, kParentX, kParentY, kParentWidth, kParentHeight);
  parent_style.background = kParentFace;
  const bool rounded = mode == ClipMode::kRounded || mode == ClipMode::kNested;
  const float parent_radius = rounded ? 14.0f : 0.0f;
  for (float& radius : parent_style.border_radius) {
    radius = parent_radius;
  }
  if (mode == ClipMode::kRect || mode == ClipMode::kRounded || mode == ClipMode::kNested) {
    parent_style.overflow_x = WY_OVERFLOW_HIDDEN;
    parent_style.overflow_y = WY_OVERFLOW_HIDDEN;
  }
  const wy_node parent = wy_box_create(ctx, wy_context_root(ctx), &parent_style);
  if (parent == 0) {
    return false;
  }
  wy_node content_parent = parent;
  if (mode == ClipMode::kNested || mode == ClipMode::kUnclippedNested) {
    wy_style inner_style = {};
    wy_style_init(&inner_style, sizeof(inner_style));
    SetAbsoluteBoxStyle(&inner_style, kInnerX, kInnerY, kInnerWidth, kInnerHeight);
    inner_style.background = kInnerFace;
    for (float& radius : inner_style.border_radius) {
      radius = 12.0f;
    }
    if (mode == ClipMode::kNested) {
      inner_style.overflow_x = WY_OVERFLOW_HIDDEN;
      inner_style.overflow_y = WY_OVERFLOW_HIDDEN;
    }
    content_parent = wy_box_create(ctx, parent, &inner_style);
    if (content_parent == 0) {
      return false;
    }
  }
  wy_style fill_style = {};
  wy_style_init(&fill_style, sizeof(fill_style));
  SetAbsoluteBoxStyle(&fill_style, -24.0f, -24.0f, 260.0f, 220.0f);
  fill_style.background = kChildFill;
  if (wy_box_create(ctx, content_parent, &fill_style) == 0) {
    return false;
  }
  wy_style rounded_style = {};
  wy_style_init(&rounded_style, sizeof(rounded_style));
  SetAbsoluteBoxStyle(&rounded_style, 10.0f, 10.0f, 64.0f, 30.0f);
  rounded_style.background = wy_color{206, 62, 74, 255};
  for (float& radius : rounded_style.border_radius) {
    radius = 10.0f;
  }
  if (wy_box_create(ctx, content_parent, &rounded_style) == 0) {
    return false;
  }
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 13.0f;
  text_style.line_height = 18.0f;
  text_style.color = wy_color{24, 32, 48, 255};
  static constexpr char kLabel[] = "Clipped text crossing the card edge";
  const wy_node text = wy_text_create(ctx, content_parent, kLabel,
                                      static_cast<uint32_t>(std::strlen(kLabel)), &text_style);
  if (text == 0) {
    return false;
  }
  wy_style text_box = {};
  wy_style_init(&text_box, sizeof(text_box));
  SetAbsoluteBoxStyle(&text_box, 110.0f, 88.0f, 140.0f, 24.0f);
  wy_node_set_style(ctx, text, &text_box);

  const wy_texture texture = CreateTestTexture(ctx);
  if (texture == 0) {
    return false;
  }
  wy_canvas_desc canvas_desc = {};
  wy_canvas_desc_init(&canvas_desc, sizeof(canvas_desc));
  SetAbsoluteBoxStyle(&canvas_desc.style, 76.0f, 48.0f, 56.0f, 32.0f);
  const wy_node canvas_node = wy_canvas_create(ctx, content_parent, &canvas_desc);
  if (canvas_node == 0) {
    return false;
  }
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  if (canvas == nullptr) {
    return false;
  }
  wy_canvas_draw_image(canvas, texture, wy_rect{0.0f, 0.0f, 56.0f, 32.0f}, wy_rect{},
                       wy_color{255, 255, 255, 255}, WY_IMAGE_NEAREST);
  return wy_canvas_end(canvas) == WY_OK;
}

bool CheckRegionEqual(const Raster& a, const Raster& b, int x0, int y0, int x1, int y1,
                      const char* label) {
  if (a.width != b.width || a.height != b.height || a.stride != b.stride) {
    return Check(false, label);
  }
  for (int y = std::max(0, y0); y < std::min<int>(static_cast<int>(a.height), y1); ++y) {
    for (int x = std::max(0, x0); x < std::min<int>(static_cast<int>(a.width), x1); ++x) {
      if (std::memcmp(Pixel(a, x, y), Pixel(b, x, y), 4) != 0) {
        const uint8_t* pa = Pixel(a, x, y);
        const uint8_t* pb = Pixel(b, x, y);
        std::fprintf(stderr,
                     "software clip test failed: %s at (%d,%d) clipped=(%u,%u,%u,%u) "
                     "unclipped=(%u,%u,%u,%u)\n",
                     label, x, y, static_cast<unsigned>(pa[0]), static_cast<unsigned>(pa[1]),
                     static_cast<unsigned>(pa[2]), static_cast<unsigned>(pa[3]),
                     static_cast<unsigned>(pb[0]), static_cast<unsigned>(pb[1]),
                     static_cast<unsigned>(pb[2]), static_cast<unsigned>(pb[3]));
        return false;
      }
    }
  }
  return true;
}

bool CheckColor(const Raster& raster, int x, int y, wy_color expected, const char* label) {
  if (x < 0 || y < 0 || x >= static_cast<int>(raster.width) ||
      y >= static_cast<int>(raster.height)) {
    return Check(false, label);
  }
  const uint8_t* pixel = Pixel(raster, x, y);
  const bool ok = std::abs(static_cast<int>(pixel[0]) - static_cast<int>(expected.r)) <= 1 &&
                  std::abs(static_cast<int>(pixel[1]) - static_cast<int>(expected.g)) <= 1 &&
                  std::abs(static_cast<int>(pixel[2]) - static_cast<int>(expected.b)) <= 1 &&
                  pixel[3] == expected.a;
  if (!ok) {
    std::fprintf(stderr,
                 "software clip test failed: %s at (%d,%d) got (%u,%u,%u,%u) expected "
                 "(%u,%u,%u,%u)\n",
                 label, x, y, static_cast<unsigned>(pixel[0]), static_cast<unsigned>(pixel[1]),
                 static_cast<unsigned>(pixel[2]), static_cast<unsigned>(pixel[3]),
                 static_cast<unsigned>(expected.r), static_cast<unsigned>(expected.g),
                 static_cast<unsigned>(expected.b), static_cast<unsigned>(expected.a));
  }
  return ok;
}

bool TestClipsMatchUnclippedInterior() {
  const float scales[] = {1.0f, 1.25f, 1.5f, 2.0f};
  const ClipMode modes[] = {ClipMode::kRect, ClipMode::kRounded, ClipMode::kNested};
  bool ok = true;
  for (float scale : scales) {
    wy_context* reference_ctx = CreateContext(kSceneWidth, kSceneHeight, scale, kRootBackground);
    ok = Check(reference_ctx != nullptr, "reference context creates") && ok;
    if (reference_ctx == nullptr) {
      continue;
    }
    Raster reference;
    const bool reference_ok = BuildClippedScene(reference_ctx, ClipMode::kUnclipped) &&
                              Capture(reference_ctx, &reference);
    wy_context_destroy(reference_ctx);
    ok = Check(reference_ok, "unclipped reference renders") && ok;
    if (!reference_ok) {
      continue;
    }
    wy_context* nested_reference_ctx =
        CreateContext(kSceneWidth, kSceneHeight, scale, kRootBackground);
    ok = Check(nested_reference_ctx != nullptr, "nested reference context creates") && ok;
    Raster nested_reference;
    bool nested_reference_ok = false;
    if (nested_reference_ctx != nullptr) {
      nested_reference_ok = BuildClippedScene(nested_reference_ctx, ClipMode::kUnclippedNested) &&
                            Capture(nested_reference_ctx, &nested_reference);
      wy_context_destroy(nested_reference_ctx);
    }
    ok = Check(nested_reference_ok, "nested unclipped reference renders") && ok;
    if (!nested_reference_ok) {
      continue;
    }
    for (ClipMode mode : modes) {
      wy_context* ctx = CreateContext(kSceneWidth, kSceneHeight, scale, kRootBackground);
      ok = Check(ctx != nullptr, "clipped context creates") && ok;
      if (ctx == nullptr) {
        continue;
      }
      Raster clipped;
      const bool rendered = BuildClippedScene(ctx, mode) && Capture(ctx, &clipped);
      wy_context_destroy(ctx);
      ok = Check(rendered, "clipped scene renders") && ok;
      if (!rendered) {
        continue;
      }
      const char* label = mode == ClipMode::kRect      ? "rect clip interior"
                          : mode == ClipMode::kRounded ? "rounded clip interior"
                                                       : "nested clip interior";
      int x0 = 0;
      int y0 = 0;
      int x1 = 0;
      int y1 = 0;
      if (mode == ClipMode::kRect) {
        x0 = RoundDevice(kParentX * scale);
        y0 = RoundDevice(kParentY * scale);
        x1 = RoundDevice((kParentX + kParentWidth) * scale);
        y1 = RoundDevice((kParentY + kParentHeight) * scale);
      } else if (mode == ClipMode::kRounded) {
        const float inset = 18.0f;
        x0 = RoundDevice((kParentX + inset) * scale);
        y0 = RoundDevice((kParentY + inset) * scale);
        x1 = RoundDevice((kParentX + kParentWidth - inset) * scale);
        y1 = RoundDevice((kParentY + kParentHeight - inset) * scale);
      } else {
        const float inset = 15.0f;
        const float inner_x = kParentX + kInnerX;
        const float inner_y = kParentY + kInnerY;
        x0 = RoundDevice((inner_x + inset) * scale);
        y0 = RoundDevice((inner_y + inset) * scale);
        x1 = RoundDevice((inner_x + kInnerWidth - inset) * scale);
        y1 = RoundDevice((inner_y + kInnerHeight - inset) * scale);
      }
      ok = CheckRegionEqual(clipped, mode == ClipMode::kNested ? nested_reference : reference, x0,
                            y0, x1, y1, label) &&
           ok;

      const int outside_x = RoundDevice((kParentX + kParentWidth + 8.0f) * scale);
      const int outside_y = RoundDevice((kParentY + kParentHeight * 0.5f) * scale);
      ok = CheckColor(clipped, outside_x, outside_y, kRootBackground,
                      "clipped content stays inside parent bounds") &&
           ok;
      if (mode == ClipMode::kRounded) {
        const int corner_x = RoundDevice((kParentX + 2.0f) * scale);
        const int corner_y = RoundDevice((kParentY + 2.0f) * scale);
        ok = CheckColor(clipped, corner_x, corner_y, kRootBackground,
                        "rounded clip corner shows root background") &&
             ok;
      }
      if (mode == ClipMode::kNested) {
        const int gap_x = RoundDevice((kParentX + 6.0f) * scale);
        const int gap_y = RoundDevice((kParentY + kParentHeight * 0.5f) * scale);
        ok = CheckColor(clipped, gap_x, gap_y, kParentFace,
                        "inner clip keeps outer parent face visible") &&
             ok;
      }
    }
  }
  return ok;
}

bool BuildEffectsScene(wy_context* ctx, bool clipped) {
  wy_style parent_style = {};
  wy_style_init(&parent_style, sizeof(parent_style));
  SetAbsoluteBoxStyle(&parent_style, 30.0f, 25.0f, 180.0f, 140.0f);
  parent_style.background = kParentFace;
  for (float& radius : parent_style.border_radius) {
    radius = 16.0f;
  }
  if (clipped) {
    parent_style.overflow_x = WY_OVERFLOW_HIDDEN;
    parent_style.overflow_y = WY_OVERFLOW_HIDDEN;
  }
  const wy_node parent = wy_box_create(ctx, wy_context_root(ctx), &parent_style);
  if (parent == 0) {
    return false;
  }
  wy_canvas_desc canvas_desc = {};
  wy_canvas_desc_init(&canvas_desc, sizeof(canvas_desc));
  SetAbsoluteBoxStyle(&canvas_desc.style, 0.0f, 0.0f, 180.0f, 140.0f);
  const wy_node canvas_node = wy_canvas_create(ctx, parent, &canvas_desc);
  if (canvas_node == 0) {
    return false;
  }
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  if (canvas == nullptr) {
    return false;
  }
  wy_canvas_set_shadow(canvas, 0.0f, 2.0f, 3.0f, wy_color{0, 0, 0, 180});
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{40.0f, 30.0f, 80.0f, 50.0f}, 8.0f, 8.0f);
  wy_canvas_fill(canvas, wy_color{240, 180, 40, 255}, WY_FILL_NONZERO);
  wy_canvas_set_shadow(canvas, 0.0f, 0.0f, 0.0f, wy_color{0, 0, 0, 0});
  return wy_canvas_end(canvas) == WY_OK;
}

bool TestEffectsInsideClipMatchUnclipped() {
  const float scales[] = {1.0f, 1.5f};
  bool ok = true;
  for (float scale : scales) {
    wy_context* unclipped_ctx = CreateContext(kSceneWidth, kSceneHeight, scale, kRootBackground);
    wy_context* clipped_ctx = CreateContext(kSceneWidth, kSceneHeight, scale, kRootBackground);
    ok = Check(unclipped_ctx != nullptr && clipped_ctx != nullptr, "effects contexts create") && ok;
    if (unclipped_ctx == nullptr || clipped_ctx == nullptr) {
      if (unclipped_ctx != nullptr) {
        wy_context_destroy(unclipped_ctx);
      }
      if (clipped_ctx != nullptr) {
        wy_context_destroy(clipped_ctx);
      }
      continue;
    }
    Raster unclipped;
    Raster clipped;
    const bool rendered = BuildEffectsScene(unclipped_ctx, false) &&
                          Capture(unclipped_ctx, &unclipped) &&
                          BuildEffectsScene(clipped_ctx, true) && Capture(clipped_ctx, &clipped);
    wy_context_destroy(unclipped_ctx);
    wy_context_destroy(clipped_ctx);
    ok = Check(rendered, "effects scenes render") && ok;
    if (!rendered) {
      continue;
    }
    const int x0 = RoundDevice(30.0f * scale);
    const int y0 = RoundDevice(25.0f * scale);
    const int x1 = RoundDevice(210.0f * scale);
    const int y1 = RoundDevice(165.0f * scale);
    ok = CheckRegionEqual(clipped, unclipped, x0, y0, x1, y1,
                          "clipped shadow/blur compositing matches unclipped") &&
         ok;
  }
  return ok;
}

bool TestClippedGradientMatchesUnclipped() {
  const float scales[] = {1.0f, 1.5f};
  bool ok = true;
  for (float scale : scales) {
    wy_context* unclipped_ctx = CreateContext(160, 120, scale, kRootBackground);
    wy_context* clipped_ctx = CreateContext(160, 120, scale, kRootBackground);
    ok =
        Check(unclipped_ctx != nullptr && clipped_ctx != nullptr, "gradient contexts create") && ok;
    if (unclipped_ctx == nullptr || clipped_ctx == nullptr) {
      if (unclipped_ctx != nullptr) {
        wy_context_destroy(unclipped_ctx);
      }
      if (clipped_ctx != nullptr) {
        wy_context_destroy(clipped_ctx);
      }
      continue;
    }
    auto build = [&](wy_context* ctx, bool clipped) {
      wy_style parent_style = {};
      wy_style_init(&parent_style, sizeof(parent_style));
      SetAbsoluteBoxStyle(&parent_style, 20.0f, 15.0f, 120.0f, 90.0f);
      parent_style.background = wy_color{10, 10, 10, 255};
      for (float& radius : parent_style.border_radius) {
        radius = 12.0f;
      }
      if (clipped) {
        parent_style.overflow_x = WY_OVERFLOW_HIDDEN;
        parent_style.overflow_y = WY_OVERFLOW_HIDDEN;
      }
      const wy_node parent = wy_box_create(ctx, wy_context_root(ctx), &parent_style);
      if (parent == 0) {
        return false;
      }
      wy_canvas_desc desc = {};
      wy_canvas_desc_init(&desc, sizeof(desc));
      SetAbsoluteBoxStyle(&desc.style, -10.0f, -10.0f, 200.0f, 150.0f);
      const wy_node node = wy_canvas_create(ctx, parent, &desc);
      wy_canvas* canvas = node != 0 ? wy_canvas_begin(ctx, node) : nullptr;
      if (canvas == nullptr) {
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
      gradient.end = wy_point{200.0f, 0.0f};
      gradient.stops = stops;
      gradient.stop_count = 2;
      wy_canvas_begin_path(canvas);
      wy_canvas_rect(canvas, wy_rect{0.0f, 0.0f, 200.0f, 150.0f}, 0.0f, 0.0f);
      wy_canvas_fill_gradient(canvas, &gradient, WY_FILL_NONZERO);
      return wy_canvas_end(canvas) == WY_OK;
    };
    Raster unclipped;
    Raster clipped;
    const bool rendered = build(unclipped_ctx, false) && Capture(unclipped_ctx, &unclipped) &&
                          build(clipped_ctx, true) && Capture(clipped_ctx, &clipped);
    wy_context_destroy(unclipped_ctx);
    wy_context_destroy(clipped_ctx);
    ok = Check(rendered, "gradient scenes render") && ok;
    if (!rendered) {
      continue;
    }
    const int x0 = RoundDevice(36.0f * scale);
    const int y0 = RoundDevice(31.0f * scale);
    const int x1 = RoundDevice(124.0f * scale);
    const int y1 = RoundDevice(89.0f * scale);
    bool close = true;
    for (int y = y0; y < y1 && close; ++y) {
      for (int x = x0; x < x1; ++x) {
        const uint8_t* a = Pixel(clipped, x, y);
        const uint8_t* b = Pixel(unclipped, x, y);
        for (int channel = 0; channel < 4; ++channel) {
          if (std::abs(static_cast<int>(a[channel]) - static_cast<int>(b[channel])) > 2) {
            close = false;
            break;
          }
        }
      }
    }
    ok = Check(close, "clipped gradient matches unclipped interior") && ok;
    const int left_x = RoundDevice(34.0f * scale);
    const int right_x = RoundDevice(126.0f * scale);
    const int mid_y = RoundDevice(60.0f * scale);
    const uint8_t* left = Pixel(clipped, left_x, mid_y);
    const uint8_t* right = Pixel(clipped, right_x, mid_y);
    ok = Check(left[0] > left[2] + 20 && right[2] > right[0] + 20,
               "clipped gradient preserves left-to-right color ramp") &&
         ok;
    const int outside_x = RoundDevice(146.0f * scale);
    ok = CheckColor(clipped, outside_x, mid_y, kRootBackground,
                    "clipped gradient stays inside parent bounds") &&
         ok;
  }
  return ok;
}

bool TestPathClipSpansAndEvenOdd() {
  const float scales[] = {1.0f, 1.5f};
  bool ok = true;
  for (float scale : scales) {
    // Circle clip with rect, image, text and stroke.
    wy_context* unclipped_ctx = CreateContext(240, 200, scale, kRootBackground);
    wy_context* clipped_ctx = CreateContext(240, 200, scale, kRootBackground);
    ok = Check(unclipped_ctx != nullptr && clipped_ctx != nullptr, "path clip contexts create") &&
         ok;
    if (unclipped_ctx != nullptr && clipped_ctx != nullptr) {
      auto build = [&](wy_context* ctx, bool clipped) {
        const wy_texture texture = CreateTestTexture(ctx);
        if (texture == 0) {
          return false;
        }
        wy_canvas_desc desc = {};
        wy_canvas_desc_init(&desc, sizeof(desc));
        SetAbsoluteBoxStyle(&desc.style, 0.0f, 0.0f, 240.0f, 200.0f);
        const wy_node node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
        if (node == 0) {
          return false;
        }
        wy_canvas* canvas = wy_canvas_begin(ctx, node);
        if (canvas == nullptr) {
          return false;
        }
        if (clipped) {
          wy_canvas_begin_path(canvas);
          wy_canvas_circle(canvas, 120.0f, 100.0f, 70.0f);
          wy_canvas_clip(canvas, WY_FILL_NONZERO);
        }
        wy_canvas_begin_path(canvas);
        wy_canvas_rect(canvas, wy_rect{0.0f, 0.0f, 240.0f, 200.0f}, 0.0f, 0.0f);
        wy_canvas_fill(canvas, wy_color{206, 58, 62, 255}, WY_FILL_NONZERO);
        wy_canvas_draw_image(canvas, texture, wy_rect{90.0f, 68.0f, 60.0f, 40.0f}, wy_rect{},
                             wy_color{255, 255, 255, 255}, WY_IMAGE_NEAREST);
        wy_text_style text_style = {};
        wy_text_style_init(&text_style);
        text_style.size = 14.0f;
        text_style.color = wy_color{245, 245, 245, 255};
        static constexpr char kText[] = "Inside";
        wy_canvas_draw_text(canvas, kText, static_cast<uint32_t>(std::strlen(kText)),
                            wy_point{96.0f, 126.0f}, &text_style);
        wy_stroke stroke = {};
        stroke.struct_size = sizeof(stroke);
        stroke.width = 4.0f;
        stroke.color = wy_color{30, 220, 160, 255};
        stroke.cap = WY_CAP_ROUND;
        stroke.join = WY_JOIN_ROUND;
        wy_canvas_begin_path(canvas);
        wy_canvas_move_to(canvas, 60.0f, 130.0f);
        wy_canvas_line_to(canvas, 180.0f, 130.0f);
        wy_canvas_stroke(canvas, &stroke);
        return wy_canvas_end(canvas) == WY_OK;
      };
      Raster unclipped;
      Raster clipped;
      const bool rendered = build(unclipped_ctx, false) && Capture(unclipped_ctx, &unclipped) &&
                            build(clipped_ctx, true) && Capture(clipped_ctx, &clipped);
      ok = Check(rendered, "path clip scenes render") && ok;
      if (rendered) {
        const int x0 = RoundDevice(90.0f * scale);
        const int y0 = RoundDevice(70.0f * scale);
        const int x1 = RoundDevice(150.0f * scale);
        const int y1 = RoundDevice(130.0f * scale);
        ok = CheckRegionEqual(clipped, unclipped, x0, y0, x1, y1,
                              "path clip interior matches unclipped") &&
             ok;
        const int corner_x = RoundDevice(30.0f * scale);
        const int corner_y = RoundDevice(30.0f * scale);
        ok = CheckColor(clipped, corner_x, corner_y, kRootBackground,
                        "circle clip hides outside content") &&
             ok;
        bool intermediate = false;
        const int edge_center_x = RoundDevice(120.0f * scale);
        const int edge_top_y = RoundDevice(30.0f * scale);
        for (int y = edge_top_y - 3; y <= edge_top_y + 3; ++y) {
          for (int x = edge_center_x - 3; x <= edge_center_x + 3; ++x) {
            if (x < 0 || y < 0 || x >= static_cast<int>(clipped.width) ||
                y >= static_cast<int>(clipped.height)) {
              continue;
            }
            const uint8_t* pixel = Pixel(clipped, x, y);
            if (pixel[0] > 20 && pixel[0] < 200) {
              intermediate = true;
            }
          }
        }
        ok = Check(intermediate, "circle clip edge keeps antialiasing") && ok;
      }
    }
    if (unclipped_ctx != nullptr) {
      wy_context_destroy(unclipped_ctx);
    }
    if (clipped_ctx != nullptr) {
      wy_context_destroy(clipped_ctx);
    }

    // Even-odd rect ring clip produces two spans per row with an empty hole.
    wy_context* ctx = CreateContext(200, 160, scale, kRootBackground);
    ok = Check(ctx != nullptr, "even-odd clip context creates") && ok;
    if (ctx == nullptr) {
      continue;
    }
    wy_canvas_desc desc = {};
    wy_canvas_desc_init(&desc, sizeof(desc));
    SetAbsoluteBoxStyle(&desc.style, 0.0f, 0.0f, 200.0f, 160.0f);
    const wy_node node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
    wy_canvas* canvas = node != 0 ? wy_canvas_begin(ctx, node) : nullptr;
    ok = Check(canvas != nullptr, "even-odd clip canvas begins") && ok;
    if (canvas != nullptr) {
      wy_canvas_begin_path(canvas);
      wy_canvas_rect(canvas, wy_rect{30.0f, 20.0f, 140.0f, 110.0f}, 0.0f, 0.0f);
      wy_canvas_rect(canvas, wy_rect{75.0f, 50.0f, 50.0f, 50.0f}, 0.0f, 0.0f);
      wy_canvas_clip(canvas, WY_FILL_EVENODD);
      wy_canvas_begin_path(canvas);
      wy_canvas_rect(canvas, wy_rect{0.0f, 0.0f, 200.0f, 160.0f}, 0.0f, 0.0f);
      wy_canvas_fill(canvas, wy_color{40, 110, 230, 255}, WY_FILL_NONZERO);
      ok = Check(wy_canvas_end(canvas) == WY_OK, "even-odd clip canvas ends") && ok;
    }
    Raster raster;
    const bool rendered = Capture(ctx, &raster);
    wy_context_destroy(ctx);
    ok = Check(rendered, "even-odd clip renders") && ok;
    if (!rendered) {
      continue;
    }
    ok = CheckColor(raster, RoundDevice(40.0f * scale), RoundDevice(35.0f * scale),
                    wy_color{40, 110, 230, 255}, "even-odd ring is filled") &&
         ok;
    ok = CheckColor(raster, RoundDevice(100.0f * scale), RoundDevice(75.0f * scale),
                    kRootBackground, "even-odd inner hole is empty") &&
         ok;
    ok = CheckColor(raster, RoundDevice(10.0f * scale), RoundDevice(10.0f * scale), kRootBackground,
                    "even-odd outside is empty") &&
         ok;
  }
  return ok;
}

bool TestCoveredPrimitiveClipFastPaths() {
  const float scales[] = {1.0f, 1.25f, 1.5f};
  bool ok = true;
  for (float scale : scales) {
    auto build = [](wy_context* ctx, bool clipped) {
      wy_style parent_style = {};
      wy_style_init(&parent_style, sizeof(parent_style));
      SetAbsoluteBoxStyle(&parent_style, 20.25f, 16.5f, 190.75f, 142.25f);
      parent_style.background = kParentFace;
      for (float& radius : parent_style.border_radius) {
        radius = 18.0f;
      }
      if (clipped) {
        parent_style.overflow_x = WY_OVERFLOW_HIDDEN;
        parent_style.overflow_y = WY_OVERFLOW_HIDDEN;
      }
      const wy_node parent = wy_box_create(ctx, wy_context_root(ctx), &parent_style);
      if (parent == 0) {
        return false;
      }
      wy_style inner_style = {};
      wy_style_init(&inner_style, sizeof(inner_style));
      SetAbsoluteBoxStyle(&inner_style, 27.5f, 23.5f, 136.0f, 95.0f);
      inner_style.background = kInnerFace;
      for (float& radius : inner_style.border_radius) {
        radius = 10.0f;
      }
      if (clipped) {
        inner_style.overflow_x = WY_OVERFLOW_HIDDEN;
        inner_style.overflow_y = WY_OVERFLOW_HIDDEN;
      }
      const wy_node inner = wy_box_create(ctx, parent, &inner_style);
      if (inner == 0) {
        return false;
      }
      wy_style box_style = {};
      wy_style_init(&box_style, sizeof(box_style));
      SetAbsoluteBoxStyle(&box_style, 14.0f, 12.0f, 90.0f, 20.0f);
      box_style.background = kChildFill;
      for (float& radius : box_style.border_radius) {
        radius = 6.0f;
      }
      if (wy_box_create(ctx, inner, &box_style) == 0) {
        return false;
      }
      wy_text_style text_style = {};
      wy_text_style_init(&text_style);
      text_style.size = 11.5f;
      text_style.line_height = 15.0f;
      text_style.color = wy_color{24, 32, 48, 255};
      static constexpr char kLabel[] = "Covered text";
      const wy_node text = wy_text_create(ctx, inner, kLabel,
                                          static_cast<uint32_t>(std::strlen(kLabel)), &text_style);
      if (text == 0) {
        return false;
      }
      wy_style text_box = {};
      wy_style_init(&text_box, sizeof(text_box));
      SetAbsoluteBoxStyle(&text_box, 14.0f, 37.0f, 100.0f, 16.0f);
      if (wy_node_set_style(ctx, text, &text_box) != WY_OK) {
        return false;
      }
      wy_canvas_desc desc = {};
      wy_canvas_desc_init(&desc, sizeof(desc));
      SetAbsoluteBoxStyle(&desc.style, 14.0f, 58.0f, 100.0f, 22.0f);
      const wy_node canvas_node = wy_canvas_create(ctx, inner, &desc);
      if (canvas_node == 0) {
        return false;
      }
      wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
      if (canvas == nullptr) {
        return false;
      }
      wy_canvas_begin_path(canvas);
      wy_canvas_rect(canvas, wy_rect{1.0f, 2.0f, 24.0f, 12.0f}, 3.0f, 3.0f);
      wy_canvas_fill(canvas, wy_color{232, 228, 214, 255}, WY_FILL_NONZERO);
      const wy_gradient_stop stops[2] = {
          {0.0f, wy_color{255, 80, 60, 255}},
          {1.0f, wy_color{40, 110, 240, 255}},
      };
      wy_gradient gradient = {};
      gradient.struct_size = sizeof(gradient);
      gradient.type = WY_GRADIENT_LINEAR;
      gradient.spread = WY_GRADIENT_PAD;
      gradient.start = wy_point{29.0f, 2.0f};
      gradient.end = wy_point{55.0f, 2.0f};
      gradient.stops = stops;
      gradient.stop_count = 2;
      wy_canvas_begin_path(canvas);
      wy_canvas_rect(canvas, wy_rect{29.0f, 2.0f, 26.0f, 12.0f}, 0.0f, 0.0f);
      wy_canvas_fill_gradient(canvas, &gradient, WY_FILL_NONZERO);
      wy_canvas_save(canvas);
      wy_canvas_translate(canvas, 80.0f, 8.0f);
      wy_canvas_rotate(canvas, 0.2f);
      wy_canvas_begin_path(canvas);
      wy_canvas_rect(canvas, wy_rect{-5.0f, -4.0f, 10.0f, 8.0f}, 0.0f, 0.0f);
      wy_canvas_fill(canvas, wy_color{206, 62, 74, 255}, WY_FILL_NONZERO);
      wy_canvas_restore(canvas);
      return wy_canvas_end(canvas) == WY_OK;
    };

    wy_context* unclipped_ctx = CreateContext(240, 190, scale, kRootBackground);
    wy_context* clipped_ctx = CreateContext(240, 190, scale, kRootBackground);
    if (unclipped_ctx == nullptr || clipped_ctx == nullptr) {
      if (unclipped_ctx != nullptr) {
        wy_context_destroy(unclipped_ctx);
      }
      if (clipped_ctx != nullptr) {
        wy_context_destroy(clipped_ctx);
      }
      ok = Check(false, "covered clip contexts create") && ok;
      continue;
    }
    Raster unclipped;
    Raster clipped;
    const bool rendered = build(unclipped_ctx, false) && Capture(unclipped_ctx, &unclipped) &&
                          build(clipped_ctx, true) && Capture(clipped_ctx, &clipped);
    wy_context_destroy(unclipped_ctx);
    wy_context_destroy(clipped_ctx);
    ok = Check(rendered, "covered clip scenes render") && ok;
    if (!rendered) {
      continue;
    }
    char label[96] = {};
    std::snprintf(label, sizeof(label),
                  "covered nested clips match unclipped byte-for-byte (scale %.2f)",
                  static_cast<double>(scale));
    ok = CheckRegionEqual(clipped, unclipped, 0, 0, static_cast<int>(clipped.width),
                          static_cast<int>(clipped.height), label) &&
         ok;
  }
  return ok;
}

bool TestStrokePreservedInsideRoundedClip() {
  const float scales[] = {1.0f, 1.5f};
  bool ok = true;
  for (float scale : scales) {
    auto build = [](wy_context* ctx, bool clipped) {
      wy_style parent_style = {};
      wy_style_init(&parent_style, sizeof(parent_style));
      SetAbsoluteBoxStyle(&parent_style, 28.25f, 22.5f, 140.5f, 95.25f);
      parent_style.background = kParentFace;
      for (float& radius : parent_style.border_radius) {
        radius = 20.0f;
      }
      if (clipped) {
        parent_style.overflow_x = WY_OVERFLOW_HIDDEN;
        parent_style.overflow_y = WY_OVERFLOW_HIDDEN;
      }
      const wy_node parent = wy_box_create(ctx, wy_context_root(ctx), &parent_style);
      if (parent == 0) {
        return false;
      }
      wy_canvas_desc desc = {};
      wy_canvas_desc_init(&desc, sizeof(desc));
      SetAbsoluteBoxStyle(&desc.style, -25.0f, -18.0f, 190.0f, 130.0f);
      const wy_node canvas_node = wy_canvas_create(ctx, parent, &desc);
      if (canvas_node == 0) {
        return false;
      }
      wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
      if (canvas == nullptr) {
        return false;
      }
      wy_stroke stroke = {};
      stroke.struct_size = sizeof(stroke);
      stroke.width = 10.0f;
      stroke.color = wy_color{40, 220, 120, 255};
      stroke.cap = WY_CAP_ROUND;
      stroke.join = WY_JOIN_ROUND;
      wy_canvas_begin_path(canvas);
      wy_canvas_move_to(canvas, 0.0f, 55.0f);
      wy_canvas_line_to(canvas, 170.0f, 55.0f);
      wy_canvas_stroke(canvas, &stroke);
      return wy_canvas_end(canvas) == WY_OK;
    };

    wy_context* unclipped_ctx = CreateContext(220, 170, scale, kRootBackground);
    wy_context* clipped_ctx = CreateContext(220, 170, scale, kRootBackground);
    if (unclipped_ctx == nullptr || clipped_ctx == nullptr) {
      if (unclipped_ctx != nullptr) {
        wy_context_destroy(unclipped_ctx);
      }
      if (clipped_ctx != nullptr) {
        wy_context_destroy(clipped_ctx);
      }
      ok = Check(false, "stroke clip contexts create") && ok;
      continue;
    }
    Raster unclipped;
    Raster clipped;
    const bool rendered = build(unclipped_ctx, false) && Capture(unclipped_ctx, &unclipped) &&
                          build(clipped_ctx, true) && Capture(clipped_ctx, &clipped);
    wy_context_destroy(unclipped_ctx);
    wy_context_destroy(clipped_ctx);
    ok = Check(rendered, "stroke clip scenes render") && ok;
    if (!rendered) {
      continue;
    }
    const float line_y = 22.5f - 18.0f + 55.0f;
    const int inside_x = RoundDevice((28.25f + 70.25f) * scale);
    const int line_px = RoundDevice(line_y * scale);
    ok = CheckColor(clipped, inside_x, line_px, wy_color{40, 220, 120, 255},
                    "stroke stays visible inside rounded clip") &&
         ok;
    const int left_outside_x = RoundDevice((28.25f - 8.0f) * scale);
    ok = CheckColor(clipped, left_outside_x, line_px, kRootBackground,
                    "stroke is clipped at left rounded edge") &&
         ok;
    const int right_outside_x = RoundDevice((28.25f + 140.5f + 2.0f) * scale);
    ok = CheckColor(clipped, right_outside_x, line_px, kRootBackground,
                    "stroke is clipped at right rounded edge") &&
         ok;
    const int left_unclipped_x = left_outside_x;
    const uint8_t* outside_reference = Pixel(unclipped, left_unclipped_x, line_px);
    ok = Check(outside_reference[1] > outside_reference[0] + 60 &&
                   outside_reference[1] > outside_reference[2] + 40,
               "unclipped stroke extends beyond clip") &&
         ok;
    const int x0 = RoundDevice((28.25f + 24.0f) * scale);
    const int y0 = RoundDevice((22.5f + 24.0f) * scale);
    const int x1 = RoundDevice((28.25f + 116.5f) * scale);
    const int y1 = RoundDevice((22.5f + 71.25f) * scale);
    ok = CheckRegionEqual(clipped, unclipped, x0, y0, x1, y1,
                          "clipped stroke interior matches unclipped") &&
         ok;
  }
  return ok;
}

}  // namespace

int main() {
  bool ok = true;
  ok = TestClipsMatchUnclippedInterior() && ok;
  ok = TestEffectsInsideClipMatchUnclipped() && ok;
  ok = TestClippedGradientMatchesUnclipped() && ok;
  ok = TestPathClipSpansAndEvenOdd() && ok;
  ok = TestCoveredPrimitiveClipFastPaths() && ok;
  ok = TestStrokePreservedInsideRoundedClip() && ok;
  if (ok) {
    std::printf("software clip regressions ok\n");
    return 0;
  }
  return 1;
}
