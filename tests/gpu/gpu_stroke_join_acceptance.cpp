// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "wenyi/wenyi.h"

namespace {

struct Capture {
  std::vector<uint8_t> rgba;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  wy_renderer renderer = WY_RENDERER_NULL;
  std::string driver;
};

bool CaptureFrame(wy_context* ctx, Capture* out) {
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    std::fprintf(stderr, "capture failed: %s\n", wy_context_last_error(ctx));
    return false;
  }
  const uint8_t* pixels = wy_image_data(image, &out->width, &out->height, &out->stride);
  if (pixels == nullptr) {
    wy_image_release(image);
    return false;
  }
  out->rgba.assign(pixels, pixels + static_cast<size_t>(out->stride) * out->height);
  wy_info info = {};
  wy_context_get_info(ctx, &info, sizeof(info));
  out->renderer = info.renderer;
  out->driver = info.driver != nullptr ? info.driver : "";
  wy_image_release(image);
  return true;
}

wy_stroke MakeStroke(float width, wy_color color, wy_stroke_cap cap, wy_stroke_join join,
                     float miter_limit) {
  wy_stroke stroke = {};
  stroke.struct_size = sizeof(stroke);
  stroke.width = width;
  stroke.color = color;
  stroke.cap = cap;
  stroke.join = join;
  stroke.miter_limit = miter_limit;
  return stroke;
}

void Polyline(wy_canvas* canvas, const std::vector<wy_point>& points) {
  if (points.empty()) {
    return;
  }
  wy_canvas_begin_path(canvas);
  wy_canvas_move_to(canvas, points[0].x, points[0].y);
  for (size_t index = 1; index < points.size(); ++index) {
    wy_canvas_line_to(canvas, points[index].x, points[index].y);
  }
}

void BuildScene(wy_context* ctx, int width, int height) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{10, 14, 22, 255};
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
  canvas_style.width.value = static_cast<float>(width);
  canvas_style.height.value = static_cast<float>(height);
  wy_node_set_style(ctx, canvas_node, &canvas_style);
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  if (canvas == nullptr) {
    std::fprintf(stderr, "canvas begin failed\n");
    return;
  }

  Polyline(canvas, {{40.0f, 50.0f}, {140.0f, 50.0f}, {140.0f, 130.0f}});
  wy_stroke bevel =
      MakeStroke(16.0f, wy_color{56, 210, 140, 255}, WY_CAP_BUTT, WY_JOIN_BEVEL, 4.0f);
  wy_canvas_stroke(canvas, &bevel);

  Polyline(canvas, {{200.0f, 50.0f}, {300.0f, 50.0f}, {215.0f, 130.0f}});
  wy_stroke miter_clamped =
      MakeStroke(16.0f, wy_color{240, 150, 50, 255}, WY_CAP_BUTT, WY_JOIN_MITER, 1.5f);
  wy_canvas_stroke(canvas, &miter_clamped);

  Polyline(canvas, {{360.0f, 50.0f}, {460.0f, 50.0f}, {460.0f, 130.0f}});
  wy_stroke miter =
      MakeStroke(16.0f, wy_color{80, 150, 250, 255}, WY_CAP_BUTT, WY_JOIN_MITER, 8.0f);
  wy_canvas_stroke(canvas, &miter);

  Polyline(canvas, {{520.0f, 50.0f}, {600.0f, 50.0f}, {600.0f, 130.0f}});
  wy_stroke round =
      MakeStroke(16.0f, wy_color{230, 90, 180, 255}, WY_CAP_ROUND, WY_JOIN_ROUND, 4.0f);
  wy_canvas_stroke(canvas, &round);

  Polyline(canvas, {{60.0f, 220.0f}, {220.0f, 260.0f}});
  wy_stroke square =
      MakeStroke(18.0f, wy_color{250, 230, 90, 255}, WY_CAP_SQUARE, WY_JOIN_BEVEL, 4.0f);
  wy_canvas_stroke(canvas, &square);

  Polyline(canvas, {{280.0f, 240.0f}, {560.0f, 240.0f}});
  const float dash[2] = {26.0f, 16.0f};
  wy_stroke dashed =
      MakeStroke(14.0f, wy_color{120, 220, 250, 255}, WY_CAP_ROUND, WY_JOIN_ROUND, 4.0f);
  dashed.dash = dash;
  dashed.dash_count = 2;
  wy_canvas_stroke(canvas, &dashed);

  Polyline(canvas, {{100.0f, 340.0f}, {220.0f, 340.0f}, {160.0f, 430.0f}});
  wy_stroke sharp_miter =
      MakeStroke(18.0f, wy_color{250, 100, 100, 255}, WY_CAP_SQUARE, WY_JOIN_MITER, 12.0f);
  wy_canvas_stroke(canvas, &sharp_miter);

  Polyline(canvas, {{320.0f, 340.0f}, {440.0f, 340.0f}, {380.0f, 430.0f}});
  wy_stroke sharp_clamped =
      MakeStroke(18.0f, wy_color{160, 120, 250, 255}, WY_CAP_SQUARE, WY_JOIN_MITER, 2.0f);
  wy_canvas_stroke(canvas, &sharp_clamped);

  // Pathological sharp miter with a large limit: the spike is much longer than
  // the stroke width and self-intersects near the apex. This must still match
  // the exact software join geometry instead of degenerating on the GPU.
  Polyline(canvas, {{480.0f, 300.0f}, {500.0f, 420.0f}, {520.0f, 300.0f}});
  wy_stroke miter_stress =
      MakeStroke(16.0f, wy_color{200, 240, 120, 255}, WY_CAP_BUTT, WY_JOIN_MITER, 20.0f);
  wy_canvas_stroke(canvas, &miter_stress);

  // A dense smooth polyline exercises the compiler's tiled stroke path: it is
  // wide enough to span several local tiles, so every tile must reproduce the
  // same union coverage as the software reference without seams.
  std::vector<wy_point> dense;
  dense.reserve(160);
  for (int index = 0; index < 160; ++index) {
    const float t = static_cast<float>(index) / 159.0f;
    dense.push_back(
        wy_point{24.0f + 592.0f * t, 452.0f + 12.0f * std::sin(t * 10.0f * 3.14159265f)});
  }
  Polyline(canvas, dense);
  wy_stroke dense_stroke =
      MakeStroke(6.0f, wy_color{90, 210, 250, 255}, WY_CAP_ROUND, WY_JOIN_ROUND, 4.0f);
  wy_canvas_stroke(canvas, &dense_stroke);

  wy_canvas_end(canvas);
}

struct Metrics {
  double mean = 0.0;
  uint32_t maximum = 0;
  uint32_t p99 = 0;
  double mismatch_gt32 = 0.0;
};

Metrics Compare(const Capture& gpu, const Capture& software) {
  Metrics metrics;
  if (gpu.width != software.width || gpu.height != software.height) {
    metrics.mean = 1.0e9;
    return metrics;
  }
  uint64_t total = 0;
  uint64_t samples = 0;
  uint64_t mismatches = 0;
  std::vector<uint32_t> histogram(256, 0);
  for (uint32_t y = 0; y < gpu.height; ++y) {
    const uint8_t* a = gpu.rgba.data() + static_cast<size_t>(y) * gpu.stride;
    const uint8_t* b = software.rgba.data() + static_cast<size_t>(y) * software.stride;
    for (uint32_t x = 0; x < gpu.width * 4; ++x) {
      const uint32_t diff =
          static_cast<uint32_t>(std::abs(static_cast<int>(a[x]) - static_cast<int>(b[x])));
      total += diff;
      ++samples;
      metrics.maximum = std::max(metrics.maximum, diff);
      ++histogram[std::min<uint32_t>(diff, 255)];
      if (diff > 32) {
        ++mismatches;
      }
    }
  }
  metrics.mean = samples == 0 ? 0.0 : static_cast<double>(total) / static_cast<double>(samples);
  metrics.mismatch_gt32 =
      samples == 0 ? 0.0 : static_cast<double>(mismatches) / static_cast<double>(samples);
  const uint64_t target = samples * 99 / 100;
  uint64_t cumulative = 0;
  for (uint32_t value = 0; value < histogram.size(); ++value) {
    cumulative += histogram[value];
    if (cumulative >= target) {
      metrics.p99 = value;
      break;
    }
  }
  return metrics;
}

Metrics CompareRegion(const Capture& gpu, const Capture& software, wy_rect rect) {
  Metrics metrics;
  const uint32_t x0 = std::max(0u, static_cast<uint32_t>(rect.x));
  const uint32_t y0 = std::max(0u, static_cast<uint32_t>(rect.y));
  const uint32_t x1 = std::min(gpu.width, static_cast<uint32_t>(rect.x + rect.w));
  const uint32_t y1 = std::min(gpu.height, static_cast<uint32_t>(rect.y + rect.h));
  uint64_t total = 0;
  uint64_t samples = 0;
  uint64_t mismatches = 0;
  for (uint32_t y = y0; y < y1; ++y) {
    const uint8_t* a = gpu.rgba.data() + static_cast<size_t>(y) * gpu.stride;
    const uint8_t* b = software.rgba.data() + static_cast<size_t>(y) * software.stride;
    for (uint32_t x = x0; x < x1; ++x) {
      for (uint32_t channel = 0; channel < 4; ++channel) {
        const uint32_t diff = static_cast<uint32_t>(
            std::abs(static_cast<int>(a[x * 4 + channel]) - static_cast<int>(b[x * 4 + channel])));
        total += diff;
        ++samples;
        metrics.maximum = std::max(metrics.maximum, diff);
        if (diff > 32) {
          ++mismatches;
        }
      }
    }
  }
  metrics.mean = samples == 0 ? 0.0 : static_cast<double>(total) / static_cast<double>(samples);
  metrics.mismatch_gt32 =
      samples == 0 ? 0.0 : static_cast<double>(mismatches) / static_cast<double>(samples);
  return metrics;
}

wy_context* CreateContext(wy_renderer renderer, int width, int height, const char* driver) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = width;
  config.height = height;
  config.headless = 1;
  config.renderer = renderer;
  config.allow_software_fallback = 0;
  config.gpu_driver = driver;
  return wy_context_create(&config);
}

}  // namespace

int main(int argc, char** argv) {
  const char* driver = argc > 1 ? argv[1] : nullptr;
  constexpr int kWidth = 640;
  constexpr int kHeight = 480;
  wy_context* gpu = CreateContext(WY_RENDERER_GPU, kWidth, kHeight, driver);
  if (gpu == nullptr) {
    std::printf("stroke join acceptance skipped: GPU unavailable\n");
    return 77;
  }
  wy_context* software = CreateContext(WY_RENDERER_SOFTWARE, kWidth, kHeight, nullptr);
  if (software == nullptr) {
    wy_context_destroy(gpu);
    std::fprintf(stderr, "software reference context failed\n");
    return 1;
  }
  BuildScene(gpu, kWidth, kHeight);
  BuildScene(software, kWidth, kHeight);
  Capture gpu_image;
  Capture software_image;
  const bool gpu_ok = CaptureFrame(gpu, &gpu_image);
  const bool software_ok = CaptureFrame(software, &software_image);
  wy_context_destroy(gpu);
  wy_context_destroy(software);
  if (!gpu_ok || !software_ok || gpu_image.renderer != WY_RENDERER_GPU) {
    std::fprintf(stderr, "stroke join capture failed\n");
    return 1;
  }
  const Metrics metrics = Compare(gpu_image, software_image);
  std::printf(
      "stroke join acceptance: driver=%s size=%ux%u mean=%.3f max=%u p99=%u mismatch_gt32=%.4f\n",
      gpu_image.driver.c_str(), gpu_image.width, gpu_image.height, metrics.mean, metrics.maximum,
      metrics.p99, metrics.mismatch_gt32);
  if (metrics.mean > 6.0 || metrics.p99 > 192 || metrics.mismatch_gt32 > 0.02) {
    std::fprintf(stderr, "stroke join conformance exceeded the GPU 2D budget\n");
    return 1;
  }

  const wy_rect join_regions[] = {{120.0f, 30.0f, 40.0f, 40.0f},   {280.0f, 30.0f, 40.0f, 40.0f},
                                  {440.0f, 30.0f, 40.0f, 40.0f},   {580.0f, 30.0f, 40.0f, 40.0f},
                                  {40.0f, 200.0f, 50.0f, 50.0f},   {270.0f, 220.0f, 300.0f, 40.0f},
                                  {140.0f, 410.0f, 40.0f, 40.0f},  {360.0f, 410.0f, 40.0f, 40.0f},
                                  {460.0f, 290.0f, 80.0f, 190.0f}, {10.0f, 425.0f, 620.0f, 55.0f}};
  const char* join_names[] = {"bevel",        "miter-clamped", "miter",       "round",
                              "square-cap",   "dash",          "sharp-miter", "sharp-clamped",
                              "miter-stress", "dense-polyline"};
  bool regions_ok = true;
  for (size_t index = 0; index < sizeof(join_regions) / sizeof(join_regions[0]); ++index) {
    const Metrics local = CompareRegion(gpu_image, software_image, join_regions[index]);
    std::printf("stroke join region=%s mean=%.3f max=%u mismatch=%.4f\n", join_names[index],
                local.mean, local.maximum, local.mismatch_gt32);
    if (local.mean > 16.0 || local.mismatch_gt32 > 0.12) {
      std::fprintf(stderr, "stroke join region failed: %s\n", join_names[index]);
      regions_ok = false;
    }
  }
  if (!regions_ok) {
    return 1;
  }
  return 0;
}
