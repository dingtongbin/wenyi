// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// GPU vs software curved-path antialiasing acceptance. Renders stroked rings,
// filled circles, even-odd donuts and rounded paths at 1x, 1.5x and 2x device
// scales and compares the GPU output against the supersampled software
// reference with concrete per-region pixel budgets.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "wenyi/wenyi.h"

namespace {

constexpr float kLogicalWidth = 420.0f;
constexpr float kLogicalHeight = 260.0f;

struct Captured {
  std::vector<uint8_t> rgba;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  wy_renderer renderer = WY_RENDERER_NULL;
  uint32_t fallback = 0;
  std::string driver;
};

struct Metrics {
  double mean = 0.0;
  uint32_t maximum = 0;
  double mismatch_gt32 = 0.0;
  uint32_t worst_x = 0;
  uint32_t worst_y = 0;
  uint32_t worst_channel = 0;
  std::array<uint8_t, 4> gpu_pixel = {};
  std::array<uint8_t, 4> software_pixel = {};
  uint32_t samples = 0;
};

bool Capture(wy_context* ctx, Captured* captured) {
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    std::fprintf(stderr, "capture failed: %s\n", wy_context_last_error(ctx));
    return false;
  }
  const uint8_t* pixels =
      wy_image_data(image, &captured->width, &captured->height, &captured->stride);
  if (pixels == nullptr) {
    wy_image_release(image);
    return false;
  }
  captured->rgba.assign(pixels, pixels + static_cast<size_t>(captured->stride) * captured->height);
  wy_info info = {};
  wy_context_get_info(ctx, &info, sizeof(info));
  captured->renderer = info.renderer;
  captured->fallback = info.software_fallback;
  captured->driver = info.driver != nullptr ? info.driver : "";
  wy_image_release(image);
  return true;
}

wy_stroke MakeStroke(float width, wy_color color, wy_stroke_cap cap, wy_stroke_join join) {
  wy_stroke stroke = {};
  stroke.struct_size = sizeof(stroke);
  stroke.color = color;
  stroke.width = width;
  stroke.cap = cap;
  stroke.join = join;
  stroke.miter_limit = 4.0f;
  return stroke;
}

void StrokeCircle(wy_canvas* canvas, float cx, float cy, float radius, float width, wy_color color,
                  wy_stroke_join join = WY_JOIN_ROUND) {
  wy_canvas_begin_path(canvas);
  wy_canvas_circle(canvas, cx, cy, radius);
  const wy_stroke stroke = MakeStroke(width, color, WY_CAP_ROUND, join);
  wy_canvas_stroke(canvas, &stroke);
}

void FillCircle(wy_canvas* canvas, float cx, float cy, float radius, wy_color color) {
  wy_canvas_begin_path(canvas);
  wy_canvas_circle(canvas, cx, cy, radius);
  wy_canvas_fill(canvas, color, WY_FILL_NONZERO);
}

void FillRoundedRect(wy_canvas* canvas, wy_rect rect, float radius, wy_color color) {
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, rect, radius, radius);
  wy_canvas_fill(canvas, color, WY_FILL_NONZERO);
}

void BuildScene(wy_context* ctx) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{255, 255, 255, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  const wy_node canvas_node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
  wy_style canvas_style = {};
  wy_style_init(&canvas_style, sizeof(canvas_style));
  canvas_style.position = WY_POSITION_ABSOLUTE;
  canvas_style.left.kind = WY_LENGTH_PX;
  canvas_style.top.kind = WY_LENGTH_PX;
  canvas_style.width.kind = WY_LENGTH_PX;
  canvas_style.height.kind = WY_LENGTH_PX;
  canvas_style.width.value = kLogicalWidth;
  canvas_style.height.value = kLogicalHeight;
  wy_node_set_style(ctx, canvas_node, &canvas_style);
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  if (canvas == nullptr) {
    std::fprintf(stderr, "canvas begin failed: %s\n", wy_context_last_error(ctx));
    return;
  }

  // Fluent control accent blue and neutral surface.
  const wy_color accent{15, 108, 189, 255};
  const wy_color neutral{32, 32, 32, 255};
  const wy_color dark{96, 96, 96, 255};
  const wy_color subtle{209, 209, 209, 255};

  // Row 0: 1 DIP radio/slider rings at integer and fractional layout positions.
  StrokeCircle(canvas, 36.0f, 42.0f, 8.0f, 1.0f, accent);
  StrokeCircle(canvas, 96.0f, 42.0f, 8.0f, 1.0f, accent);
  StrokeCircle(canvas, 156.25f, 42.0f, 7.0f, 1.0f, accent, WY_JOIN_MITER);
  StrokeCircle(canvas, 216.5f, 42.0f, 7.25f, 1.0f, accent, WY_JOIN_BEVEL);
  StrokeCircle(canvas, 276.0f, 42.0f, 10.0f, 2.0f, accent);
  StrokeCircle(canvas, 336.0f, 42.0f, 6.0f, 1.5f, accent);
  StrokeCircle(canvas, 384.0f, 42.0f, 9.0f, 1.0f, neutral, WY_JOIN_MITER);

  // Row 1: filled dots, filled circles, even-odd donut and rounded rectangles.
  FillCircle(canvas, 36.0f, 128.0f, 3.0f, accent);
  FillCircle(canvas, 96.5f, 128.0f, 8.0f, accent);
  FillCircle(canvas, 156.25f, 128.0f, 12.0f, dark);
  wy_canvas_begin_path(canvas);
  wy_canvas_circle(canvas, 216.0f, 128.0f, 14.0f);
  wy_canvas_circle(canvas, 216.0f, 128.0f, 7.0f);
  wy_canvas_fill(canvas, accent, WY_FILL_EVENODD);
  FillRoundedRect(canvas, wy_rect{258.0f, 112.0f, 58.0f, 32.0f}, 4.0f, accent);
  FillRoundedRect(canvas, wy_rect{336.25f, 110.75f, 42.0f, 36.0f}, 12.0f, subtle);

  // Row 2: stroked rounded rectangle, open cubic curve and stroked ellipse.
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{30.0f, 190.0f, 70.0f, 36.0f}, 8.0f, 8.0f);
  {
    const wy_stroke stroke = MakeStroke(1.5f, accent, WY_CAP_ROUND, WY_JOIN_MITER);
    wy_canvas_stroke(canvas, &stroke);
  }
  wy_canvas_begin_path(canvas);
  wy_canvas_move_to(canvas, 124.0f, 208.0f);
  wy_canvas_cubic_to(canvas, 152.0f, 178.0f, 180.0f, 238.0f, 210.0f, 208.0f);
  {
    const wy_stroke stroke = MakeStroke(1.5f, neutral, WY_CAP_ROUND, WY_JOIN_ROUND);
    wy_canvas_stroke(canvas, &stroke);
  }
  wy_canvas_begin_path(canvas);
  wy_canvas_ellipse(canvas, 270.5f, 208.0f, 26.0f, 18.0f);
  {
    const wy_stroke stroke = MakeStroke(1.0f, dark, WY_CAP_BUTT, WY_JOIN_MITER);
    wy_canvas_stroke(canvas, &stroke);
  }
  StrokeCircle(canvas, 338.0f, 208.0f, 16.0f, 2.0f, subtle);
  StrokeCircle(canvas, 384.25f, 208.0f, 10.5f, 3.0f, accent);

  wy_canvas_end(canvas);
}

Metrics CompareRegion(const Captured& gpu, const Captured& software, wy_rect logical_rect,
                      float scale) {
  Metrics metrics;
  const uint32_t x0 = std::max(0u, static_cast<uint32_t>(std::floor(logical_rect.x * scale)));
  const uint32_t y0 = std::max(0u, static_cast<uint32_t>(std::floor(logical_rect.y * scale)));
  const uint32_t x1 = std::min(
      gpu.width, static_cast<uint32_t>(std::ceil((logical_rect.x + logical_rect.w) * scale)));
  const uint32_t y1 = std::min(
      gpu.height, static_cast<uint32_t>(std::ceil((logical_rect.y + logical_rect.h) * scale)));
  uint64_t total = 0;
  uint64_t samples = 0;
  uint64_t large = 0;
  for (uint32_t y = y0; y < y1; ++y) {
    const uint8_t* a = gpu.rgba.data() + static_cast<size_t>(y) * gpu.stride;
    const uint8_t* b = software.rgba.data() + static_cast<size_t>(y) * software.stride;
    for (uint32_t x = x0; x < x1; ++x) {
      for (uint32_t channel = 0; channel < 4; ++channel) {
        const uint32_t diff = static_cast<uint32_t>(
            std::abs(static_cast<int>(a[x * 4 + channel]) - static_cast<int>(b[x * 4 + channel])));
        total += diff;
        ++samples;
        if (diff > 32) {
          ++large;
        }
        if (diff > metrics.maximum) {
          metrics.maximum = diff;
          metrics.worst_x = x;
          metrics.worst_y = y;
          metrics.worst_channel = channel;
          for (uint32_t c = 0; c < 4; ++c) {
            metrics.gpu_pixel[c] = a[x * 4 + c];
            metrics.software_pixel[c] = b[x * 4 + c];
          }
        }
      }
    }
  }
  metrics.samples = static_cast<uint32_t>(samples);
  if (samples != 0) {
    metrics.mean = static_cast<double>(total) / static_cast<double>(samples);
    metrics.mismatch_gt32 = static_cast<double>(large) / static_cast<double>(samples);
  }
  return metrics;
}

wy_context* CreateContext(wy_renderer renderer, float scale, const char* driver) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = static_cast<int32_t>(kLogicalWidth);
  config.height = static_cast<int32_t>(kLogicalHeight);
  config.headless = 1;
  config.renderer = renderer;
  config.allow_software_fallback = 0;
  config.gpu_driver = driver;
  config.content_scale = scale;
  return wy_context_create(&config);
}

struct RegionCheck {
  const char* name;
  wy_rect logical;
  double mean_limit;
  uint32_t max_limit;
  double mismatch_limit;
};

// Pixel budgets are per region and scale; the software reference is the same
// supersampled 8x8 stroke / analytic shape-SDF raster used by the product.
constexpr RegionCheck kChecks[] = {
    {"rings", wy_rect{14.0f, 18.0f, 390.0f, 52.0f}, 0.30, 32, 0.001},
    {"fills", wy_rect{14.0f, 108.0f, 380.0f, 44.0f}, 0.15, 24, 0.001},
    {"curves", wy_rect{14.0f, 176.0f, 390.0f, 64.0f}, 0.25, 36, 0.001},
};

int RunScale(const char* driver, float scale) {
  wy_context* gpu = CreateContext(WY_RENDERER_GPU, scale, driver);
  if (gpu == nullptr) {
    std::printf("curve acceptance skipped: GPU unavailable for %.2fx\n", scale);
    return 77;
  }
  wy_context* software = CreateContext(WY_RENDERER_SOFTWARE, scale, nullptr);
  if (software == nullptr) {
    std::fprintf(stderr, "software reference context failed for %.2fx\n", scale);
    wy_context_destroy(gpu);
    return 1;
  }
  BuildScene(gpu);
  BuildScene(software);
  Captured gpu_image;
  Captured software_image;
  const bool gpu_ok = Capture(gpu, &gpu_image);
  const bool software_ok = Capture(software, &software_image);
  wy_context_destroy(gpu);
  wy_context_destroy(software);
  if (!gpu_ok || !software_ok || gpu_image.renderer != WY_RENDERER_GPU || gpu_image.fallback != 0) {
    std::fprintf(stderr, "curve acceptance capture failed for %.2fx\n", scale);
    return 1;
  }
  if (gpu_image.width != software_image.width || gpu_image.height != software_image.height) {
    std::fprintf(stderr, "curve acceptance dimension mismatch for %.2fx\n", scale);
    return 1;
  }

  // Keep the outer two logical pixels out of the whole-frame summary so the
  // measurement focuses on the curved shapes rather than root-rect edges.
  const Metrics all =
      CompareRegion(gpu_image, software_image,
                    wy_rect{2.0f, 2.0f, kLogicalWidth - 4.0f, kLogicalHeight - 4.0f}, scale);
  std::printf(
      "curve acceptance: driver=%s scale=%.2f size=%ux%u mean=%.3f max=%u "
      "worst=(%u,%u) ch=%u gpu=(%u,%u,%u,%u) sw=(%u,%u,%u,%u) mismatch_gt32=%.4f\n",
      gpu_image.driver.c_str(), scale, gpu_image.width, gpu_image.height, all.mean, all.maximum,
      all.worst_x, all.worst_y, all.worst_channel, all.gpu_pixel[0], all.gpu_pixel[1],
      all.gpu_pixel[2], all.gpu_pixel[3], all.software_pixel[0], all.software_pixel[1],
      all.software_pixel[2], all.software_pixel[3], all.mismatch_gt32);

  bool ok = true;
  const RegionCheck* checks = kChecks;
  const size_t check_count = sizeof(kChecks) / sizeof(kChecks[0]);
  for (size_t index = 0; index < check_count; ++index) {
    const Metrics region = CompareRegion(gpu_image, software_image, checks[index].logical, scale);
    std::printf(
        "curve acceptance region=%s scale=%.2f mean=%.3f max=%u worst=(%u,%u) ch=%u "
        "gpu=(%u,%u,%u,%u) sw=(%u,%u,%u,%u) mismatch_gt32=%.4f\n",
        checks[index].name, scale, region.mean, region.maximum, region.worst_x, region.worst_y,
        region.worst_channel, region.gpu_pixel[0], region.gpu_pixel[1], region.gpu_pixel[2],
        region.gpu_pixel[3], region.software_pixel[0], region.software_pixel[1],
        region.software_pixel[2], region.software_pixel[3], region.mismatch_gt32);
    if (region.mean > checks[index].mean_limit || region.maximum > checks[index].max_limit ||
        region.mismatch_gt32 > checks[index].mismatch_limit) {
      std::fprintf(stderr, "curve acceptance region failed: %s at %.2fx\n", checks[index].name,
                   scale);
      ok = false;
    }
  }
  // Verify the specific radio-ring geometry from the Fluent triage: a 1 DIP
  // ring at a half-physical-pixel position must not render as a solid disc
  // where the software reference is partially covered.
  const float ring_scale = scale;
  const uint32_t probe_x = static_cast<uint32_t>(std::floor(96.0f * ring_scale));
  const uint32_t probe_y = static_cast<uint32_t>(std::floor(42.0f * ring_scale));
  const uint32_t probe_x1 =
      std::min(gpu_image.width, static_cast<uint32_t>(std::ceil(112.0f * ring_scale)));
  const uint32_t probe_y1 =
      std::min(gpu_image.height, static_cast<uint32_t>(std::ceil(58.0f * ring_scale)));
  uint32_t probe_worst = 0;
  for (uint32_t y = probe_y; y < probe_y1; ++y) {
    const uint8_t* a = gpu_image.rgba.data() + static_cast<size_t>(y) * gpu_image.stride;
    const uint8_t* b = software_image.rgba.data() + static_cast<size_t>(y) * software_image.stride;
    for (uint32_t x = probe_x; x < probe_x1; ++x) {
      probe_worst = std::max(
          probe_worst,
          static_cast<uint32_t>(std::abs(static_cast<int>(a[x * 4]) - static_cast<int>(b[x * 4]))));
    }
  }
  std::printf("curve acceptance probe=radio-ring scale=%.2f max_r=%u\n", scale, probe_worst);
  if (probe_worst > checks[0].max_limit) {
    ok = false;
  }
  return ok ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  const char* driver = argc > 1 ? argv[1] : nullptr;
  constexpr float kScales[] = {1.0f, 1.5f, 2.0f};
  int result = 0;
  for (const float scale : kScales) {
    const int scale_result = RunScale(driver, scale);
    if (scale_result == 77) {
      return 77;
    }
    if (scale_result != 0) {
      result = 1;
    }
  }
  return result;
}
