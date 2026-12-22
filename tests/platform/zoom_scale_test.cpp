// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Deterministic scale-model contract: independent layout viewport, device/DPI
// scale, reflowing page zoom and transform-only pinch zoom. The software
// backend produces real captured pixels for every case, so the evidence is
// raster output rather than geometry-only assertions.

#include <cmath>
#include <cstdint>
#include <cstdio>

#include "test_harness.h"
#include "wenyi/wenyi.h"

namespace {

constexpr int32_t kLayoutWidth = 200;
constexpr int32_t kLayoutHeight = 100;
constexpr wy_color kBackground = {20, 30, 40, 255};
constexpr wy_color kBoxColor = {240, 120, 20, 255};

wy_context* CreateContext() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = kLayoutWidth;
  config.height = kLayoutHeight;
  config.content_scale = 1.0f;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.headless = 1;
  wy_context* ctx = nullptr;
  if (wy_context_create_ex(&config, &ctx) != WY_OK || ctx == nullptr) {
    return nullptr;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = kBackground;
  if (wy_node_set_style(ctx, wy_context_root(ctx), &root_style) != WY_OK) {
    wy_context_destroy(ctx);
    return nullptr;
  }
  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.position = WY_POSITION_ABSOLUTE;
  box_style.left.kind = WY_LENGTH_PX;
  box_style.left.value = 10.0f;
  box_style.top.kind = WY_LENGTH_PX;
  box_style.top.value = 10.0f;
  box_style.width.kind = WY_LENGTH_PX;
  box_style.width.value = 40.0f;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.height.value = 20.0f;
  box_style.background = kBoxColor;
  if (wy_box_create(ctx, wy_context_root(ctx), &box_style) == 0) {
    wy_context_destroy(ctx);
    return nullptr;
  }
  return ctx;
}

wy_scale_info ScaleInfo(wy_context* ctx) {
  wy_scale_info info = {};
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &info) == WY_OK);
  return info;
}

struct Capture {
  wy_image* image = nullptr;
  const uint8_t* pixels = nullptr;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
};

Capture CaptureFrame(wy_context* ctx) {
  Capture capture;
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_context_capture(ctx, &capture.image) == WY_OK && capture.image != nullptr);
  if (capture.image != nullptr) {
    capture.pixels = wy_image_data(capture.image, &capture.width, &capture.height, &capture.stride);
  }
  return capture;
}

void ReleaseCapture(Capture* capture) {
  if (capture->image != nullptr) {
    wy_image_release(capture->image);
    capture->image = nullptr;
  }
}

bool PixelAt(const Capture& capture, int x, int y, wy_color color) {
  if (capture.pixels == nullptr || x < 0 || y < 0 || x >= static_cast<int>(capture.width) ||
      y >= static_cast<int>(capture.height)) {
    return false;
  }
  const uint8_t* pixel =
      capture.pixels + static_cast<size_t>(y) * capture.stride + static_cast<size_t>(x) * 4;
  return pixel[0] == color.r && pixel[1] == color.g && pixel[2] == color.b && pixel[3] == color.a;
}

void TestDpiOnlyChangeKeepsLayout() {
  wy_context* ctx = CreateContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  WY_TEST_CHECK(wy_context_resize(ctx, kLayoutWidth, kLayoutHeight, kLayoutWidth, kLayoutHeight,
                                  1.0f) == WY_OK);
  Capture first = CaptureFrame(ctx);
  wy_scale_info baseline = ScaleInfo(ctx);
  WY_TEST_CHECK(baseline.layout_width == kLayoutWidth && baseline.layout_height == kLayoutHeight);
  WY_TEST_CHECK(baseline.physical_width == kLayoutWidth &&
                baseline.physical_height == kLayoutHeight);
  WY_TEST_CHECK(std::fabs(baseline.device_scale - 1.0f) < 1e-5f);
  WY_TEST_CHECK(std::fabs(baseline.render_scale - 1.0f) < 1e-5f);
  WY_TEST_CHECK(baseline.layout_passes == 1 && baseline.layout_skips == 0);
  WY_TEST_CHECK(PixelAt(first, 15, 15, kBoxColor));
  WY_TEST_CHECK(PixelAt(first, 5, 5, kBackground));
  ReleaseCapture(&first);

  const float scales[] = {1.5f, 2.0f};
  uint64_t expected_passes = baseline.layout_passes;
  uint64_t expected_skips = baseline.layout_skips;
  for (float scale : scales) {
    const int32_t pixel_width = static_cast<int32_t>(std::lround(kLayoutWidth * scale));
    const int32_t pixel_height = static_cast<int32_t>(std::lround(kLayoutHeight * scale));
    WY_TEST_CHECK(wy_context_resize(ctx, kLayoutWidth, kLayoutHeight, pixel_width, pixel_height,
                                    scale) == WY_OK);
    Capture capture = CaptureFrame(ctx);
    const wy_scale_info info = ScaleInfo(ctx);
    WY_TEST_CHECK(info.layout_width == kLayoutWidth && info.layout_height == kLayoutHeight);
    WY_TEST_CHECK(info.physical_width == pixel_width && info.physical_height == pixel_height);
    WY_TEST_CHECK(std::fabs(info.device_scale - scale) < 1e-5f);
    WY_TEST_CHECK(std::fabs(info.render_scale - scale) < 1e-5f);
    // A DPI-only change must not rerun LayoutTree when the reflowed layout
    // viewport is unchanged.
    WY_TEST_CHECK(info.layout_passes == expected_passes);
    ++expected_skips;
    WY_TEST_CHECK(info.layout_skips == expected_skips);
    const int box_x = static_cast<int>(std::lround(15.0f * scale));
    const int box_y = static_cast<int>(std::lround(15.0f * scale));
    WY_TEST_CHECK(PixelAt(capture, box_x, box_y, kBoxColor));
    WY_TEST_CHECK(capture.width == static_cast<uint32_t>(pixel_width));
    std::printf(
        "zoom scale dpi=%.2f layout=%dx%d physical=%dx%d render=%.2f passes=%llu skips=%llu "
        "cache_resets=%llu\n",
        static_cast<double>(scale), info.layout_width, info.layout_height, info.physical_width,
        info.physical_height, static_cast<double>(info.render_scale),
        static_cast<unsigned long long>(info.layout_passes),
        static_cast<unsigned long long>(info.layout_skips),
        static_cast<unsigned long long>(info.tile_cache_resets));
    ReleaseCapture(&capture);
  }
  wy_context_destroy(ctx);
}

void TestPageZoomReflows() {
  wy_context* ctx = CreateContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  WY_TEST_CHECK(wy_context_resize(ctx, kLayoutWidth, kLayoutHeight, kLayoutWidth, kLayoutHeight,
                                  1.0f) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_scale_info before = ScaleInfo(ctx);

  struct Case {
    float zoom;
    int32_t layout_width;
    int32_t layout_height;
    int blue_x;
    int blue_y;
  };
  const Case cases[] = {
      {0.5f, kLayoutWidth * 2, kLayoutHeight * 2, 6, 6},
      {1.0f, kLayoutWidth, kLayoutHeight, 15, 15},
      {2.0f, kLayoutWidth / 2, kLayoutHeight / 2, 25, 25},
  };
  for (const Case& item : cases) {
    const uint64_t passes_before = before.layout_passes;
    WY_TEST_CHECK(wy_context_set_page_zoom(ctx, item.zoom) == WY_OK);
    WY_TEST_CHECK(std::fabs(wy_context_get_page_zoom(ctx) - item.zoom) < 1e-5f);
    Capture capture = CaptureFrame(ctx);
    const wy_scale_info info = ScaleInfo(ctx);
    WY_TEST_CHECK(info.layout_width == item.layout_width &&
                  info.layout_height == item.layout_height);
    WY_TEST_CHECK(info.physical_width == kLayoutWidth && info.physical_height == kLayoutHeight);
    WY_TEST_CHECK(std::fabs(info.render_scale - item.zoom) < 1e-5f);
    if (item.zoom != 1.0f) {
      // Page zoom changes the layout viewport, so layout must rerun.
      WY_TEST_CHECK(info.layout_passes > passes_before);
    }
    WY_TEST_CHECK(PixelAt(capture, item.blue_x, item.blue_y, kBoxColor));
    WY_TEST_CHECK(capture.width == static_cast<uint32_t>(kLayoutWidth));
    std::printf(
        "zoom page=%.2f layout=%dx%d physical=%dx%d render=%.2f passes=%llu skips=%llu "
        "cache_resets=%llu\n",
        static_cast<double>(item.zoom), info.layout_width, info.layout_height, info.physical_width,
        info.physical_height, static_cast<double>(info.render_scale),
        static_cast<unsigned long long>(info.layout_passes),
        static_cast<unsigned long long>(info.layout_skips),
        static_cast<unsigned long long>(info.tile_cache_resets));
    ReleaseCapture(&capture);
    before = info;
  }

  // Invalid zoom values are rejected without changing the model.
  WY_TEST_CHECK(wy_context_set_page_zoom(ctx, 0.0f) == WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(wy_context_set_page_zoom(ctx, -1.0f) == WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(wy_context_set_page_zoom(ctx, 100.0f) == WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(std::fabs(wy_context_get_page_zoom(ctx) - 2.0f) < 1e-5f);
  WY_TEST_CHECK(wy_context_set_page_zoom(ctx, 1.0f) == WY_OK);
  wy_context_destroy(ctx);
}

void TestPinchIsTransformOnly() {
  wy_context* ctx = CreateContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  WY_TEST_CHECK(wy_context_resize(ctx, kLayoutWidth, kLayoutHeight, kLayoutWidth, kLayoutHeight,
                                  1.0f) == WY_OK);
  Capture first = CaptureFrame(ctx);
  wy_scale_info info = ScaleInfo(ctx);
  WY_TEST_CHECK(info.layout_passes == 1);
  WY_TEST_CHECK(PixelAt(first, 15, 15, kBoxColor));
  WY_TEST_CHECK(PixelAt(first, 55, 55, kBackground));
  ReleaseCapture(&first);
  const uint64_t cache_resets_before = info.tile_cache_resets;
  const uint64_t passes_before = info.layout_passes;
  const uint64_t skips_before = info.layout_skips;

  WY_TEST_CHECK(wy_context_set_pinch_zoom(ctx, 2.0f) == WY_OK);
  WY_TEST_CHECK(std::fabs(wy_context_get_pinch_zoom(ctx) - 2.0f) < 1e-5f);
  Capture pinched = CaptureFrame(ctx);
  info = ScaleInfo(ctx);
  WY_TEST_CHECK(info.layout_width == kLayoutWidth && info.layout_height == kLayoutHeight);
  WY_TEST_CHECK(std::fabs(info.render_scale - 2.0f) < 1e-5f);
  WY_TEST_CHECK(info.layout_passes == passes_before);
  WY_TEST_CHECK(info.layout_skips == skips_before + 1);
  // Combined-scale cache key invalidation is recorded, not silent.
  WY_TEST_CHECK(info.tile_cache_resets > cache_resets_before);
  // The 40x20 layout box paints at (20,20)..(100,60) in physical pixels.
  WY_TEST_CHECK(PixelAt(pinched, 25, 25, kBoxColor));
  WY_TEST_CHECK(PixelAt(pinched, 5, 5, kBackground));
  ReleaseCapture(&pinched);

  // Hit testing stays in layout coordinates: pinch does not move node geometry.
  WY_TEST_CHECK(wy_context_hit_test(ctx, 11.0f, 11.0f) != 0);
  WY_TEST_CHECK(wy_context_hit_test(ctx, 5.0f, 5.0f) == wy_context_root(ctx));
  std::printf("zoom pinch=2.0 layout=%dx%d render=%.2f passes=%llu skips=%llu cache_resets=%llu\n",
              info.layout_width, info.layout_height, static_cast<double>(info.render_scale),
              static_cast<unsigned long long>(info.layout_passes),
              static_cast<unsigned long long>(info.layout_skips),
              static_cast<unsigned long long>(info.tile_cache_resets));

  WY_TEST_CHECK(wy_context_set_pinch_zoom(ctx, 1.0f) == WY_OK);
  Capture restored = CaptureFrame(ctx);
  const wy_scale_info restored_info = ScaleInfo(ctx);
  WY_TEST_CHECK(restored_info.layout_passes == passes_before);
  WY_TEST_CHECK(PixelAt(restored, 15, 15, kBoxColor));
  ReleaseCapture(&restored);
  wy_context_destroy(ctx);
}

void TestScaleInfoValidation() {
  WY_TEST_CHECK(wy_context_get_scale_info(nullptr, nullptr) == WY_ERR_INVALID_ARGUMENT);
  wy_context* ctx = CreateContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx != nullptr) {
    wy_scale_info truncated = {};
    truncated.struct_size = 1;
    WY_TEST_CHECK(wy_context_get_scale_info(ctx, &truncated) == WY_ERR_INVALID_ARGUMENT);
    wy_context_destroy(ctx);
  }
}

}  // namespace

int main() {
  TestDpiOnlyChangeKeepsLayout();
  TestPageZoomReflows();
  TestPinchIsTransformOnly();
  TestScaleInfoValidation();
  return wenyi_test::Failures() == 0 ? 0 : 1;
}
