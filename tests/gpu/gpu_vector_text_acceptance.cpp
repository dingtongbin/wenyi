// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// W16b1 acceptance: device-space curve flattening and the R8 glyph atlas.
//
// 1. Flattening: a cubic and a circle are flattened at 1x/1.5x/2x/3x with a
//    0.25 physical-pixel error bound. The test measures the actual polyline
//    deviation in physical pixels, the segment count and the flattening cost.
// 2. Atlas: text is rendered at 1.25/1.5/2.0 DPR. The test measures glyph
//    spacing against layout carets, atlas pages/bytes, atlas-batched draw calls
//    and agreement with the software text rasterizer.
// 3. Subpixel phases: one glyph is drawn at four quarter-pixel pen offsets; the
//    measured ink centroids must move by the expected quarter-pixel amounts.
// 4. Large text: a glyph above the atlas threshold must be tessellated into the
//    analytic path pipeline without allocating atlas bytes.
// 5. Clarity: a fractional axis-aligned transform must match a direct placement,
//    and layout text origins inside one physical pixel must render the same
//    glyph phase at 1x/1.5x on GPU and software.
//
// The flattening counters are internal (the path compiler owns them), so this
// test includes the internal geometry header. It is a test target, not a demo.

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "render/gpu/gpu_draw_geometry.h"
#include "text/font.h"
#include "wenyi/wenyi.h"

namespace {

constexpr float kMaxDeviationPixels = 0.25f;
constexpr float kPi = 3.14159265358979323846f;

int failures = 0;

void Check(bool condition, const char* message) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", message);
    ++failures;
  }
}

struct Captured {
  std::vector<uint8_t> rgba;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  wy_frame_stats frame = {};
  wy_present_stats present = {};
  double capture_ms = 0.0;
};

bool Capture(wy_context* ctx, Captured* captured) {
  const auto begin = std::chrono::steady_clock::now();
  if (wy_context_commit(ctx, WY_COMMIT_FORCE) == 0) {
    std::fprintf(stderr, "commit failed: %s\n", wy_context_last_error(ctx));
    return false;
  }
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
  captured->rgba.assign(pixels, pixels + static_cast<size_t>(captured->stride) *
                                             static_cast<size_t>(captured->height));
  wy_frame_stats frame = {};
  wy_context_get_frame_stats(ctx, &frame);
  captured->frame = frame;
  wy_present_stats present = {};
  wy_present_stats_init(&present);
  wy_context_get_present_stats(ctx, &present);
  captured->present = present;
  const auto end = std::chrono::steady_clock::now();
  captured->capture_ms = std::chrono::duration<double, std::milli>(end - begin).count();
  wy_image_release(image);
  return true;
}

wy_context* CreateContext(wy_renderer renderer, int32_t logical_width, int32_t logical_height,
                          int32_t pixel_width, int32_t pixel_height, float content_scale,
                          const char* driver) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = logical_width;
  config.height = logical_height;
  config.headless = 1;
  config.renderer = renderer;
  config.gpu_driver = driver;
  config.allow_software_fallback = renderer == WY_RENDERER_GPU ? 0 : 1;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return nullptr;
  }
  if (wy_context_resize(ctx, logical_width, logical_height, pixel_width, pixel_height,
                        content_scale) != WY_OK) {
    wy_context_destroy(ctx);
    return nullptr;
  }
  wy_style root = {};
  wy_style_init(&root, sizeof(root));
  root.background = wy_color{12, 16, 24, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root);
  return ctx;
}

wy_node CreateCanvas(wy_context* ctx, int32_t width, int32_t height) {
  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  const wy_node node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.top.kind = WY_LENGTH_PX;
  style.width.kind = WY_LENGTH_PX;
  style.height.kind = WY_LENGTH_PX;
  style.width.value = static_cast<float>(width);
  style.height.value = static_cast<float>(height);
  wy_node_set_style(ctx, node, &style);
  return node;
}

float PointSegmentDistance(float x, float y, float ax, float ay, float bx, float by) {
  const float dx = bx - ax;
  const float dy = by - ay;
  const float length_sq = dx * dx + dy * dy;
  if (length_sq <= 1.0e-12f) {
    return std::hypot(x - ax, y - ay);
  }
  const float t = std::clamp(((x - ax) * dx + (y - ay) * dy) / length_sq, 0.0f, 1.0f);
  return std::hypot(x - (ax + dx * t), y - (ay + dy * t));
}

float PolylineDistance(float x, float y, const std::vector<wenyi::gpu::GpuSegment>& segments) {
  float best = 1.0e20f;
  for (const wenyi::gpu::GpuSegment& segment : segments) {
    best = std::min(
        best, PointSegmentDistance(x, y, segment.a[0], segment.a[1], segment.b[0], segment.b[1]));
  }
  return best;
}

struct CurveMetrics {
  int segments = 0;
  float max_deviation = 0.0f;
  double flatten_us = 0.0;
};

float CubicPoint(float p0, float p1, float p2, float p3, float t) {
  const float u = 1.0f - t;
  return u * u * u * p0 + 3.0f * u * u * t * p1 + 3.0f * u * t * t * p2 + t * t * t * p3;
}

CurveMetrics MeasureCubic(float device_scale) {
  std::vector<wenyi::PathVerb> verbs;
  wenyi::PathVerb move;
  move.kind = wenyi::PathVerbKind::kMoveTo;
  verbs.push_back(move);
  wenyi::PathVerb cubic;
  cubic.kind = wenyi::PathVerbKind::kCubicTo;
  cubic.values[0] = 0.0f;
  cubic.values[1] = 100.0f;
  cubic.values[2] = 100.0f;
  cubic.values[3] = 100.0f;
  cubic.values[4] = 100.0f;
  cubic.values[5] = 0.0f;
  verbs.push_back(cubic);
  wenyi::PaintPath path;
  path.stroke = false;
  std::vector<wenyi::gpu::GpuSegment> segments;
  wenyi::gpu::Bounds bounds;
  Check(wenyi::gpu::BuildPathGeometry(verbs, path, device_scale, &segments, &bounds),
        "cubic geometry built");
  CurveMetrics metrics;
  metrics.segments = static_cast<int>(segments.size());
  constexpr int kSamples = 4000;
  for (int sample = 0; sample <= kSamples; ++sample) {
    const float t = static_cast<float>(sample) / kSamples;
    const float x = CubicPoint(0.0f, 0.0f, 100.0f, 100.0f, t);
    const float y = CubicPoint(0.0f, 100.0f, 100.0f, 0.0f, t);
    metrics.max_deviation = std::max(metrics.max_deviation, PolylineDistance(x, y, segments));
  }
  metrics.max_deviation *= device_scale;
  constexpr int kRepetitions = 200;
  const auto begin = std::chrono::steady_clock::now();
  for (int repetition = 0; repetition < kRepetitions; ++repetition) {
    std::vector<wenyi::gpu::GpuSegment> repeat_segments;
    wenyi::gpu::Bounds repeat_bounds;
    wenyi::gpu::BuildPathGeometry(verbs, path, device_scale, &repeat_segments, &repeat_bounds);
  }
  const auto end = std::chrono::steady_clock::now();
  metrics.flatten_us =
      std::chrono::duration<double, std::micro>(end - begin).count() / kRepetitions;
  return metrics;
}

CurveMetrics MeasureCircle(float device_scale) {
  std::vector<wenyi::PathVerb> verbs;
  wenyi::PathVerb circle;
  circle.kind = wenyi::PathVerbKind::kCircle;
  circle.values[0] = 50.0f;
  circle.values[1] = 50.0f;
  circle.values[2] = 50.0f;
  verbs.push_back(circle);
  wenyi::PaintPath path;
  path.stroke = false;
  std::vector<wenyi::gpu::GpuSegment> segments;
  wenyi::gpu::Bounds bounds;
  Check(wenyi::gpu::BuildPathGeometry(verbs, path, device_scale, &segments, &bounds),
        "circle geometry built");
  CurveMetrics metrics;
  metrics.segments = static_cast<int>(segments.size());
  constexpr int kSamples = 4000;
  for (int sample = 0; sample < kSamples; ++sample) {
    const float angle = 2.0f * kPi * static_cast<float>(sample) / kSamples;
    const float x = 50.0f + std::cos(angle) * 50.0f;
    const float y = 50.0f + std::sin(angle) * 50.0f;
    metrics.max_deviation = std::max(metrics.max_deviation, PolylineDistance(x, y, segments));
  }
  metrics.max_deviation *= device_scale;
  constexpr int kRepetitions = 200;
  const auto begin = std::chrono::steady_clock::now();
  for (int repetition = 0; repetition < kRepetitions; ++repetition) {
    std::vector<wenyi::gpu::GpuSegment> repeat_segments;
    wenyi::gpu::Bounds repeat_bounds;
    wenyi::gpu::BuildPathGeometry(verbs, path, device_scale, &repeat_segments, &repeat_bounds);
  }
  const auto end = std::chrono::steady_clock::now();
  metrics.flatten_us =
      std::chrono::duration<double, std::micro>(end - begin).count() / kRepetitions;
  return metrics;
}

void CheckScaleKeyedCache() {
  std::vector<wenyi::PathVerb> verbs;
  wenyi::PathVerb move;
  move.kind = wenyi::PathVerbKind::kMoveTo;
  verbs.push_back(move);
  wenyi::PathVerb cubic;
  cubic.kind = wenyi::PathVerbKind::kCubicTo;
  cubic.values[0] = 20.0f;
  cubic.values[1] = 80.0f;
  cubic.values[2] = 80.0f;
  cubic.values[3] = 80.0f;
  cubic.values[4] = 100.0f;
  cubic.values[5] = 0.0f;
  verbs.push_back(cubic);
  wenyi::PaintPath path;
  wenyi::gpu::GpuState& state = wenyi::gpu::State();
  const uint64_t key = 0x57454e5956493101ull;
  const uint64_t hits_before = state.path_geometry_cache_hits;
  const uint64_t misses_before = state.path_geometry_cache_misses;
  std::vector<wenyi::gpu::GpuSegment> segments;
  wenyi::gpu::Bounds bounds;
  Check(
      wenyi::gpu::BuildPathGeometryCached(state, key, true, verbs, path, 1.0f, &segments, &bounds),
      "cache first build");
  Check(
      wenyi::gpu::BuildPathGeometryCached(state, key, true, verbs, path, 1.0f, &segments, &bounds),
      "cache hit");
  Check(
      wenyi::gpu::BuildPathGeometryCached(state, key, true, verbs, path, 2.0f, &segments, &bounds),
      "cache scale change rebuild");
  Check(state.path_geometry_cache_hits == hits_before + 1, "exactly one cache hit");
  Check(state.path_geometry_cache_misses == misses_before + 2,
        "scale change misses the transform-keyed cache");
}

struct FillMetric {
  float scale = 1.0f;
  uint32_t gpu_draw_calls = 0;
  double encode_us = 0.0;
  double capture_ms = 0.0;
};

FillMetric MeasureFill(const char* driver, float scale) {
  FillMetric metric;
  metric.scale = scale;
  const int32_t width = 800;
  const int32_t height = 600;
  wy_context* ctx = CreateContext(WY_RENDERER_GPU, width, height, width, height, 1.0f, driver);
  if (ctx == nullptr) {
    Check(false, "GPU fill context");
    return metric;
  }
  std::array<double, 7> encode_samples = {};
  std::array<double, 7> capture_samples = {};
  std::array<uint32_t, 7> draw_samples = {};
  for (size_t iteration = 0; iteration < encode_samples.size(); ++iteration) {
    const wy_node canvas_node = CreateCanvas(ctx, width, height);
    wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
    if (canvas == nullptr) {
      Check(false, "fill canvas begin");
      wy_context_destroy(ctx);
      return metric;
    }
    wy_canvas_translate(canvas, width * 0.5f, height * 0.5f);
    wy_canvas_scale(canvas, scale, scale);
    wy_canvas_begin_path(canvas);
    wy_canvas_move_to(canvas, -100.0f, -80.0f);
    wy_canvas_cubic_to(canvas, -60.0f, 100.0f, 60.0f, 100.0f, 100.0f, -80.0f);
    wy_canvas_close(canvas);
    const uint8_t tint = static_cast<uint8_t>(40 + iteration * 7);
    wy_canvas_fill(canvas, wy_color{tint, 180, 220, 255}, WY_FILL_NONZERO);
    wy_canvas_end(canvas);
    Captured captured;
    if (!Capture(ctx, &captured)) {
      Check(false, "fill capture");
      wy_context_destroy(ctx);
      return metric;
    }
    encode_samples[iteration] = captured.frame.encode_us;
    capture_samples[iteration] = captured.capture_ms;
    draw_samples[iteration] = captured.frame.gpu_draw_calls;
  }
  std::sort(encode_samples.begin(), encode_samples.end());
  std::sort(capture_samples.begin(), capture_samples.end());
  std::sort(draw_samples.begin(), draw_samples.end());
  metric.encode_us = encode_samples[encode_samples.size() / 2];
  metric.capture_ms = capture_samples[capture_samples.size() / 2];
  metric.gpu_draw_calls = draw_samples[draw_samples.size() / 2];
  wy_context_destroy(ctx);
  return metric;
}

struct InkRun {
  int start = 0;
  int end = 0;
  int columns = 0;
};

std::vector<InkRun> FindInkRuns(const Captured& image, int y0, int y1) {
  std::vector<InkRun> runs;
  bool in_run = false;
  InkRun current;
  for (int x = 0; x < static_cast<int>(image.width); ++x) {
    bool ink = false;
    for (int y = std::max(0, y0); y < std::min(static_cast<int>(image.height), y1); ++y) {
      const uint8_t* pixel =
          image.rgba.data() + static_cast<size_t>(y) * image.stride + static_cast<size_t>(x) * 4;
      if (pixel[0] > 60 || pixel[1] > 60 || pixel[2] > 60) {
        ink = true;
        break;
      }
    }
    if (ink) {
      if (!in_run) {
        current = InkRun{};
        current.start = x;
        in_run = true;
      }
      current.end = x;
      ++current.columns;
    } else if (in_run) {
      runs.push_back(current);
      in_run = false;
    }
  }
  if (in_run) {
    runs.push_back(current);
  }
  return runs;
}

float InkCentroid(const Captured& image, int y0, int y1) {
  double weighted = 0.0;
  double total = 0.0;
  for (int y = std::max(0, y0); y < std::min(static_cast<int>(image.height), y1); ++y) {
    const uint8_t* row = image.rgba.data() + static_cast<size_t>(y) * image.stride;
    for (int x = 0; x < static_cast<int>(image.width); ++x) {
      const double brightness = static_cast<double>(row[x * 4]) + row[x * 4 + 1] + row[x * 4 + 2];
      if (brightness <= 120.0) {
        continue;
      }
      weighted += brightness * static_cast<double>(x);
      total += brightness;
    }
  }
  return total > 0.0 ? static_cast<float>(weighted / total) : 0.0f;
}

struct RegionError {
  double mean = 0.0;
  double mismatch = 0.0;
};

// Measures the two text-quality invariants the renderer must preserve:
// total coverage (weight) must agree between the GPU atlas and the software
// reference, and gray text must not carry LCD color fringes when the output is
// composited or high-DPI scaled. Background is the test scene root color.
struct TextRegionStats {
  double coverage = 0.0;
  double fringe = 0.0;
  uint32_t strong = 0;
};

TextRegionStats AnalyzeTextRegion(const Captured& image, int x0, int y0, int x1, int y1) {
  constexpr double kBackgroundMax = 24.0;
  constexpr double kTextMax = 245.0;
  constexpr double kBackgroundSpread = 12.0;
  TextRegionStats stats;
  uint64_t samples = 0;
  for (int y = std::max(0, y0); y < std::min(static_cast<int>(image.height), y1); ++y) {
    const uint8_t* row = image.rgba.data() + static_cast<size_t>(y) * image.stride;
    for (int x = std::max(0, x0); x < std::min(static_cast<int>(image.width), x1); ++x) {
      const double red = row[x * 4];
      const double green = row[x * 4 + 1];
      const double blue = row[x * 4 + 2];
      const double maximum = std::max({red, green, blue});
      const double minimum = std::min({red, green, blue});
      const double coverage =
          std::clamp((maximum - kBackgroundMax) / (kTextMax - kBackgroundMax), 0.0, 1.0);
      stats.coverage += coverage;
      if (coverage > 0.5) {
        ++stats.strong;
      }
      if (coverage > 0.1) {
        const double expected_spread = kBackgroundSpread * (1.0 - coverage);
        stats.fringe += std::max(0.0, (maximum - minimum) - expected_spread);
        ++samples;
      }
    }
  }
  if (samples != 0) {
    stats.fringe /= static_cast<double>(samples);
  }
  return stats;
}

RegionError CompareInk(const Captured& a, const Captured& b, int x0, int y0, int x1, int y1) {
  RegionError error;
  uint64_t total = 0;
  uint64_t samples = 0;
  uint64_t large = 0;
  for (int y = std::max(0, y0); y < std::min(static_cast<int>(a.height), y1); ++y) {
    const uint8_t* row_a = a.rgba.data() + static_cast<size_t>(y) * a.stride;
    const uint8_t* row_b = b.rgba.data() + static_cast<size_t>(y) * b.stride;
    for (int x = std::max(0, x0); x < std::min(static_cast<int>(a.width), x1); ++x) {
      for (int channel = 0; channel < 3; ++channel) {
        const uint32_t diff = static_cast<uint32_t>(std::abs(
            static_cast<int>(row_a[x * 4 + channel]) - static_cast<int>(row_b[x * 4 + channel])));
        total += diff;
        ++samples;
        if (diff > 32) {
          ++large;
        }
      }
    }
  }
  if (samples != 0) {
    error.mean = static_cast<double>(total) / static_cast<double>(samples);
    error.mismatch = static_cast<double>(large) / static_cast<double>(samples);
  }
  return error;
}

struct DprMetric {
  float dpr = 1.0f;
  uint32_t glyphs = 0;
  uint32_t atlas_draws = 0;
  uint32_t gpu_draw_calls = 0;
  uint32_t atlas_pages = 0;
  uint64_t atlas_bytes = 0;
  uint32_t atlas_entries = 0;
  uint64_t atlas_uploads = 0;
  uint64_t atlas_fallbacks = 0;
  float spacing_error = 0.0f;
  double software_mean = 0.0;
  double software_mismatch = 0.0;
  double gpu_coverage = 0.0;
  double software_coverage = 0.0;
  double gpu_fringe = 0.0;
  double software_fringe = 0.0;
  uint32_t gpu_strong = 0;
  uint32_t software_strong = 0;
  uint32_t heading_path_draws = 0;
};

void BuildTextScene(wy_context* ctx, int32_t layout_width, int32_t layout_height) {
  const wy_node canvas_node = CreateCanvas(ctx, layout_width, layout_height);
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  if (canvas == nullptr) {
    Check(false, "text canvas begin");
    return;
  }
  wy_text_style style = {};
  wy_text_style_init(&style);
  style.size = 14.0f;
  style.color = wy_color{245, 245, 245, 255};
  wy_canvas_draw_text(canvas, "llllllll", 8, wy_point{10.3f, 55.7f}, &style);
  style.size = 40.0f;
  wy_canvas_draw_text(canvas, "Heading", 7, wy_point{10.3f, 120.7f}, &style);
  wy_canvas_end(canvas);
}

DprMetric MeasureDpr(const char* driver, float dpr) {
  DprMetric metric;
  metric.dpr = dpr;
  const int32_t layout_width = 240;
  const int32_t layout_height = 150;
  const int32_t pixel_width = static_cast<int32_t>(std::lround(layout_width * dpr));
  const int32_t pixel_height = static_cast<int32_t>(std::lround(layout_height * dpr));
  wy_context* gpu = CreateContext(WY_RENDERER_GPU, layout_width, layout_height, pixel_width,
                                  pixel_height, dpr, driver);
  if (gpu == nullptr) {
    Check(false, "GPU DPR context");
    return metric;
  }
  BuildTextScene(gpu, layout_width, layout_height);
  Captured gpu_image;
  if (!Capture(gpu, &gpu_image)) {
    Check(false, "GPU DPR capture");
    wy_context_destroy(gpu);
    return metric;
  }
  metric.glyphs = gpu_image.frame.glyph_atlas_glyphs;
  metric.atlas_draws = gpu_image.frame.glyph_atlas_draws;
  metric.gpu_draw_calls = gpu_image.frame.gpu_draw_calls;
  metric.atlas_pages = gpu_image.present.glyph_atlas_pages;
  metric.atlas_bytes = gpu_image.present.glyph_atlas_bytes;
  metric.atlas_entries = gpu_image.present.glyph_atlas_entries;
  metric.atlas_uploads = gpu_image.present.glyph_atlas_uploads;
  metric.atlas_fallbacks = gpu_image.present.glyph_atlas_fallbacks;
  const char* driver_suffix =
      driver != nullptr && std::strstr(driver, "d3d12") != nullptr ? "d3d12" : "vulkan";
  {
    char bmp[160] = {};
    std::snprintf(bmp, sizeof(bmp), "build/dev/vector_text_gpu_%s_dpr%d.bmp", driver_suffix,
                  static_cast<int>(std::lround(dpr * 100.0f)));
    wy_context_capture_bmp(gpu, bmp);
  }

  // Second capture with an unchanged scene must not add atlas entries or
  // uploads; this is the steady-state cache behavior.
  Captured cached;
  if (!Capture(gpu, &cached)) {
    Check(false, "GPU DPR cached capture");
    wy_context_destroy(gpu);
    return metric;
  }
  Check(cached.present.glyph_atlas_uploads == metric.atlas_uploads,
        "atlas uploads stable across cached frames");
  Check(cached.present.glyph_atlas_entries == metric.atlas_entries,
        "atlas entries stable across cached frames");

  // Glyph spacing: eight copies of the same glyph have identical bearings, so
  // run starts differ by exactly the shaped advance. Compare physical run
  // starts with layout caret positions scaled by DPR.
  wy_text_style measure_style = {};
  wy_text_style_init(&measure_style);
  measure_style.size = 14.0f;
  std::array<float, 9> caret_x = {};
  bool caret_ok = true;
  for (int index = 0; index <= 8; ++index) {
    wy_text_caret caret = {};
    caret.struct_size = sizeof(caret);
    if (wy_text_caret_at(gpu, "llllllll", 8, &measure_style, 0.0f, 0, index, &caret) != WY_OK) {
      caret_ok = false;
      break;
    }
    caret_x[index] = caret.x;
  }
  Check(caret_ok, "caret metrics for spacing check");
  const int band_y0 = static_cast<int>(20.0f * dpr);
  const int band_y1 = static_cast<int>(80.0f * dpr);
  const std::vector<InkRun> runs = FindInkRuns(gpu_image, band_y0, band_y1);
  Check(runs.size() == 8, "eight separated l glyphs in the body line");
  if (runs.size() == 8 && caret_ok) {
    float spacing_error = 0.0f;
    for (size_t index = 1; index < runs.size(); ++index) {
      const float measured = static_cast<float>(runs[index].start - runs[0].start);
      const float expected = (caret_x[index] - caret_x[0]) * dpr;
      spacing_error = std::max(spacing_error, std::fabs(measured - expected));
    }
    metric.spacing_error = spacing_error;
    Check(spacing_error <= 2.0f, "glyph spacing matches layout carets");
  }

  // Heading above 64 physical pixels uses 2x2 phases; it must stay in the
  // atlas (the path fallback threshold is 96).
  metric.heading_path_draws = gpu_image.frame.glyph_path_draws;
  Check(metric.heading_path_draws == 0, "96px threshold keeps heading in atlas");

  wy_context_destroy(gpu);

  wy_context* software = CreateContext(WY_RENDERER_SOFTWARE, layout_width, layout_height,
                                       pixel_width, pixel_height, dpr, nullptr);
  if (software == nullptr) {
    Check(false, "software DPR context");
    return metric;
  }
  BuildTextScene(software, layout_width, layout_height);
  Captured software_image;
  if (!Capture(software, &software_image)) {
    Check(false, "software DPR capture");
    wy_context_destroy(software);
    return metric;
  }
  {
    char bmp[160] = {};
    std::snprintf(bmp, sizeof(bmp), "build/dev/vector_text_software_%s_dpr%d.bmp", driver_suffix,
                  static_cast<int>(std::lround(dpr * 100.0f)));
    wy_context_capture_bmp(software, bmp);
  }
  wy_context_destroy(software);
  Check(software_image.width == gpu_image.width && software_image.height == gpu_image.height,
        "GPU and software DPR sizes match");
  const int body_x0 = 0;
  const int body_x1 = static_cast<int>(std::lround(120.0f * dpr));
  const int body_y0 = static_cast<int>(std::lround(20.0f * dpr));
  const int body_y1 = static_cast<int>(std::lround(80.0f * dpr));
  const TextRegionStats gpu_text = AnalyzeTextRegion(gpu_image, body_x0, body_y0, body_x1, body_y1);
  const TextRegionStats software_text =
      AnalyzeTextRegion(software_image, body_x0, body_y0, body_x1, body_y1);
  metric.gpu_coverage = gpu_text.coverage;
  metric.software_coverage = software_text.coverage;
  metric.gpu_fringe = gpu_text.fringe;
  metric.software_fringe = software_text.fringe;
  metric.gpu_strong = gpu_text.strong;
  metric.software_strong = software_text.strong;
  Check(gpu_text.coverage > 100.0 && software_text.coverage > 100.0, "body text has ink");
  const double coverage_ratio =
      software_text.coverage > 0.0 ? gpu_text.coverage / software_text.coverage : 0.0;
  Check(coverage_ratio >= 0.94 && coverage_ratio <= 1.06,
        "GPU text weight matches the software reference");
  const double strong_ratio =
      software_text.strong > 0 ? static_cast<double>(gpu_text.strong) / software_text.strong : 0.0;
  Check(strong_ratio >= 0.90 && strong_ratio <= 1.10,
        "GPU strong-coverage pixels match the software reference");
  Check(gpu_text.fringe <= 1.0, "GPU glyph coverage has no LCD color fringe");
  Check(software_text.fringe <= 1.0, "software glyph coverage has no LCD color fringe");
  const RegionError error =
      CompareInk(gpu_image, software_image, 0, band_y0, static_cast<int>(gpu_image.width),
                 static_cast<int>(120.0f * dpr));
  metric.software_mean = error.mean;
  metric.software_mismatch = error.mismatch;
  Check(error.mean <= 16.0, "GPU text agrees with software text");
  Check(error.mismatch <= 0.16, "GPU text edge mismatch bounded");
  return metric;
}

struct SubpixelMetric {
  int phases = 0;
  float min_centroid_delta = 0.0f;
  float max_centroid_error = 0.0f;
};

// Fractional logical baselines must not produce different ink weight per row.
// The GPU snaps vertical origins to the physical grid; horizontal subpixel
// positioning remains.
struct BaselineMetric {
  double min_coverage = 0.0;
  double max_coverage = 0.0;
  double ratio = 0.0;
};

BaselineMetric MeasureBaselineGrid(const char* driver) {
  BaselineMetric metric;
  constexpr float dpr = 1.5f;
  const int32_t layout_width = 240;
  const int32_t layout_height = 260;
  const int32_t pixel_width = static_cast<int32_t>(std::lround(layout_width * dpr));
  const int32_t pixel_height = static_cast<int32_t>(std::lround(layout_height * dpr));
  wy_context* ctx = CreateContext(WY_RENDERER_GPU, layout_width, layout_height, pixel_width,
                                  pixel_height, dpr, driver);
  if (ctx == nullptr) {
    Check(false, "baseline grid context");
    return metric;
  }
  const wy_node canvas_node = CreateCanvas(ctx, layout_width, layout_height);
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  if (canvas == nullptr) {
    Check(false, "baseline grid canvas begin");
    wy_context_destroy(ctx);
    return metric;
  }
  wy_text_style style = {};
  wy_text_style_init(&style);
  style.size = 14.0f;
  style.color = wy_color{245, 245, 245, 255};
  const char* sample = "Hamburgefon";
  constexpr int kRows = 6;
  for (int row = 0; row < kRows; ++row) {
    wy_canvas_draw_text(canvas, sample, static_cast<uint32_t>(std::strlen(sample)),
                        wy_point{10.3f, 20.0f + 17.5f * static_cast<float>(row)}, &style);
  }
  wy_canvas_end(canvas);
  Captured image;
  if (!Capture(ctx, &image)) {
    Check(false, "baseline grid capture");
    wy_context_destroy(ctx);
    return metric;
  }
  std::array<double, kRows> coverage = {};
  for (int row = 0; row < kRows; ++row) {
    const float baseline = 20.0f + 17.5f * static_cast<float>(row);
    const int y0 = static_cast<int>(std::lround((baseline - 10.0f) * dpr));
    const int y1 = static_cast<int>(std::lround((baseline + 4.0f) * dpr));
    const TextRegionStats stats =
        AnalyzeTextRegion(image, 0, y0, static_cast<int>(std::lround(150.0f * dpr)), y1);
    coverage[row] = stats.coverage;
    Check(stats.coverage > 40.0, "baseline row has ink");
  }
  metric.min_coverage = coverage[0];
  metric.max_coverage = coverage[0];
  for (double value : coverage) {
    metric.min_coverage = std::min(metric.min_coverage, value);
    metric.max_coverage = std::max(metric.max_coverage, value);
  }
  metric.ratio = metric.min_coverage > 0.0 ? metric.max_coverage / metric.min_coverage : 0.0;
  Check(metric.ratio <= 1.02, "fractional row baselines keep uniform ink weight");
  wy_context_destroy(ctx);
  return metric;
}

SubpixelMetric MeasureSubpixel(const char* driver) {
  SubpixelMetric metric;
  constexpr float dpr = 1.25f;
  const int32_t layout_width = 120;
  const int32_t layout_height = 140;
  const int32_t pixel_width = static_cast<int32_t>(std::lround(layout_width * dpr));
  const int32_t pixel_height = static_cast<int32_t>(std::lround(layout_height * dpr));
  wy_context* ctx = CreateContext(WY_RENDERER_GPU, layout_width, layout_height, pixel_width,
                                  pixel_height, dpr, driver);
  if (ctx == nullptr) {
    Check(false, "subpixel context");
    return metric;
  }
  const wy_node canvas_node = CreateCanvas(ctx, layout_width, layout_height);
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  if (canvas == nullptr) {
    Check(false, "subpixel canvas begin");
    wy_context_destroy(ctx);
    return metric;
  }
  wy_text_style style = {};
  wy_text_style_init(&style);
  style.size = 20.0f;
  style.color = wy_color{245, 245, 245, 255};
  const float offsets[4] = {0.0f, 0.2f, 0.4f, 0.6f};
  const float baselines[4] = {30.0f, 60.0f, 90.0f, 120.0f};
  for (int index = 0; index < 4; ++index) {
    wy_canvas_draw_text(canvas, "l", 1, wy_point{30.0f + offsets[index], baselines[index]}, &style);
  }
  wy_canvas_end(canvas);
  Captured image;
  if (!Capture(ctx, &image)) {
    Check(false, "subpixel capture");
    wy_context_destroy(ctx);
    return metric;
  }
  std::array<float, 4> centroids = {};
  for (int index = 0; index < 4; ++index) {
    const int y0 = static_cast<int>((baselines[index] - 22.0f) * dpr);
    const int y1 = static_cast<int>((baselines[index] + 6.0f) * dpr);
    centroids[index] = InkCentroid(image, y0, y1);
  }
  metric.phases = static_cast<int>(image.frame.glyph_atlas_glyphs);
  Check(metric.phases >= 4, "four subpixel phase entries created");
  float previous = centroids[0];
  metric.min_centroid_delta = 1.0e20f;
  metric.max_centroid_error = 0.0f;
  const float expected_step = 0.2f * dpr;
  for (int index = 1; index < 4; ++index) {
    const float delta = centroids[index] - previous;
    metric.min_centroid_delta = std::min(metric.min_centroid_delta, delta);
    metric.max_centroid_error =
        std::max(metric.max_centroid_error, std::fabs(delta - expected_step));
    previous = centroids[index];
  }
  Check(metric.min_centroid_delta > 0.1f, "subpixel phase advances ink centroid");
  Check(metric.max_centroid_error <= 0.2f, "subpixel phase step matches quarter pixel");
  wy_context_destroy(ctx);
  return metric;
}

// Text placed by the retained layout must land on the physical grid at a
// fractional device scale, and a fractional axis-aligned transform must not
// resample an already rasterized glyph. Both cases are compared against a
// direct placement at the same physical origin, so the check is independent of
// the chosen font metrics.
struct ClarityMetric {
  float dpr = 1.0f;
  RegionError transform_error;
  RegionError layout_error;
};

Captured RenderNodeText(wy_context* ctx, float x, const char* sample) {
  wy_text_style style = {};
  wy_text_style_init(&style);
  style.size = 18.0f;
  style.color = wy_color{245, 245, 245, 255};
  const wy_node node = wy_text_create(ctx, wy_context_root(ctx), sample,
                                      static_cast<uint32_t>(std::strlen(sample)), &style);
  wy_style node_style = {};
  wy_style_init(&node_style, sizeof(node_style));
  node_style.position = WY_POSITION_ABSOLUTE;
  node_style.left.kind = WY_LENGTH_PX;
  node_style.left.value = x;
  node_style.top.kind = WY_LENGTH_PX;
  node_style.top.value = 40.0f;
  wy_node_set_style(ctx, node, &node_style);
  Captured captured;
  if (!Capture(ctx, &captured)) {
    Check(false, "node text clarity capture");
  }
  return captured;
}

Captured RenderCanvasText(wy_context* ctx, bool translated, float shift, float x,
                          const char* sample) {
  const wy_node canvas_node = CreateCanvas(ctx, 240, 100);
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  if (canvas == nullptr) {
    Check(false, "clarity canvas begin");
    return Captured{};
  }
  wy_text_style style = {};
  wy_text_style_init(&style);
  style.size = 18.0f;
  style.color = wy_color{245, 245, 245, 255};
  if (translated) {
    wy_canvas_translate(canvas, shift, 0.0f);
  }
  wy_canvas_draw_text(canvas, sample, static_cast<uint32_t>(std::strlen(sample)),
                      wy_point{x, 60.0f}, &style);
  wy_canvas_end(canvas);
  Captured captured;
  if (!Capture(ctx, &captured)) {
    Check(false, "canvas text clarity capture");
  }
  return captured;
}

ClarityMetric MeasureTextClarity(const char* driver, float dpr, bool software = false) {
  ClarityMetric metric;
  metric.dpr = dpr;
  const wy_renderer renderer = software ? WY_RENDERER_SOFTWARE : WY_RENDERER_GPU;
  const int32_t layout_width = 240;
  const int32_t layout_height = 100;
  const int32_t pixel_width = static_cast<int32_t>(std::lround(layout_width * dpr));
  const int32_t pixel_height = static_cast<int32_t>(std::lround(layout_height * dpr));
  const char* sample = "Hamburgefon";
  const char* driver_suffix =
      software
          ? "software"
          : (driver != nullptr && std::strstr(driver, "d3d12") != nullptr ? "d3d12" : "vulkan");

  // A fractional axis-aligned transform must agree with moving the pen by the
  // same amount. The old path rasterized at the untransformed pen and then
  // bilinearly resampled the glyph quad, which softened every edge.
  {
    wy_context* direct_ctx = CreateContext(renderer, layout_width, layout_height, pixel_width,
                                           pixel_height, dpr, software ? nullptr : driver);
    wy_context* translated_ctx = CreateContext(renderer, layout_width, layout_height, pixel_width,
                                               pixel_height, dpr, software ? nullptr : driver);
    if (direct_ctx == nullptr || translated_ctx == nullptr) {
      Check(false, "clarity transform context");
      wy_context_destroy(direct_ctx);
      wy_context_destroy(translated_ctx);
      return metric;
    }
    // Half a logical pixel at both scales: the transformed and directly placed
    // runs then differ only by the order in which the device translation is
    // applied, not by layout metrics.
    const float shift = 0.5f;
    const Captured direct = RenderCanvasText(direct_ctx, false, shift, 10.0f + shift, sample);
    const Captured translated = RenderCanvasText(translated_ctx, true, shift, 10.0f, sample);
    metric.transform_error = CompareInk(direct, translated, 0, 0, pixel_width, pixel_height);
    char bmp[160] = {};
    std::snprintf(bmp, sizeof(bmp), "build/dev/text_clarity_transform_%s_dpr%d.bmp", driver_suffix,
                  static_cast<int>(std::lround(dpr * 100.0f)));
    wy_context_capture_bmp(direct_ctx, bmp);
    std::snprintf(bmp, sizeof(bmp), "build/dev/text_clarity_transform_b_%s_dpr%d.bmp",
                  driver_suffix, static_cast<int>(std::lround(dpr * 100.0f)));
    wy_context_capture_bmp(translated_ctx, bmp);
    wy_context_destroy(direct_ctx);
    wy_context_destroy(translated_ctx);
  }

  // Two layout positions less than one physical pixel apart must round to the
  // same glyph origins once the layout origin is snapped. At 1.5x the old
  // subpixel phases placed the same run at distinct stem phases and produced
  // visibly different pixels.
  {
    wy_context* first_ctx = CreateContext(renderer, layout_width, layout_height, pixel_width,
                                          pixel_height, dpr, software ? nullptr : driver);
    wy_context* second_ctx = CreateContext(renderer, layout_width, layout_height, pixel_width,
                                           pixel_height, dpr, software ? nullptr : driver);
    if (first_ctx == nullptr || second_ctx == nullptr) {
      Check(false, "clarity layout context");
      wy_context_destroy(first_ctx);
      wy_context_destroy(second_ctx);
      return metric;
    }
    // One glyph keeps the check about the snapped origin itself; a longer run
    // also has per-glyph advance rounding, which is intentionally not
    // translation-invariant within a physical pixel.
    const char* layout_sample = "H";
    const float base = 10.0f + 0.1f / dpr;
    const Captured first = RenderNodeText(first_ctx, base, layout_sample);
    const Captured second = RenderNodeText(second_ctx, base + 0.3f / dpr, layout_sample);
    metric.layout_error = CompareInk(first, second, 0, 0, pixel_width, pixel_height);
    char bmp[160] = {};
    std::snprintf(bmp, sizeof(bmp), "build/dev/text_clarity_layout_%s_dpr%d.bmp", driver_suffix,
                  static_cast<int>(std::lround(dpr * 100.0f)));
    wy_context_capture_bmp(first_ctx, bmp);
    std::snprintf(bmp, sizeof(bmp), "build/dev/text_clarity_layout_b_%s_dpr%d.bmp", driver_suffix,
                  static_cast<int>(std::lround(dpr * 100.0f)));
    wy_context_capture_bmp(second_ctx, bmp);
    wy_context_destroy(first_ctx);
    wy_context_destroy(second_ctx);
  }
  Check(metric.transform_error.mean <= 0.02,
        "fractional axis-aligned text transform is pixel exact");
  Check(metric.transform_error.mismatch <= 0.0005,
        "fractional axis-aligned text transform has no displaced glyphs");
  Check(metric.layout_error.mean <= 0.02, "layout text origins snap to the physical pixel grid");
  Check(metric.layout_error.mismatch <= 0.0005,
        "layout text origins keep the same glyph phase within a pixel");
  return metric;
}

struct LargeMetric {
  uint32_t path_draws = 0;
  uint32_t atlas_entries = 0;
  uint64_t atlas_bytes = 0;
  double software_mean = 0.0;
  double software_mismatch = 0.0;
};

LargeMetric MeasureLargeText(const char* driver) {
  LargeMetric metric;
  constexpr float dpr = 1.5f;
  const int32_t layout_width = 400;
  const int32_t layout_height = 200;
  const int32_t pixel_width = static_cast<int32_t>(std::lround(layout_width * dpr));
  const int32_t pixel_height = static_cast<int32_t>(std::lround(layout_height * dpr));
  wy_context* gpu = CreateContext(WY_RENDERER_GPU, layout_width, layout_height, pixel_width,
                                  pixel_height, dpr, driver);
  if (gpu == nullptr) {
    Check(false, "large-text GPU context");
    return metric;
  }
  const auto build = [&](wy_context* ctx) {
    const wy_node canvas_node = CreateCanvas(ctx, layout_width, layout_height);
    wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
    if (canvas == nullptr) {
      Check(false, "large-text canvas begin");
      return;
    }
    wy_text_style style = {};
    wy_text_style_init(&style);
    style.size = 80.0f;
    style.color = wy_color{245, 245, 245, 255};
    wy_canvas_draw_text(canvas, "B", 1, wy_point{20.3f, 130.7f}, &style);
    wy_canvas_end(canvas);
  };
  build(gpu);
  Captured gpu_image;
  if (!Capture(gpu, &gpu_image)) {
    Check(false, "large-text GPU capture");
    wy_context_destroy(gpu);
    return metric;
  }
  metric.path_draws = gpu_image.frame.glyph_path_draws;
  metric.atlas_entries = gpu_image.present.glyph_atlas_entries;
  metric.atlas_bytes = gpu_image.present.glyph_atlas_bytes;
  Check(metric.path_draws >= 1, "large glyph uses the path fallback");
  Check(metric.atlas_entries == 0, "large glyph allocates no atlas entry");
  Check(metric.atlas_bytes == 0, "large glyph allocates no atlas page");
  const std::vector<InkRun> runs =
      FindInkRuns(gpu_image, static_cast<int>(40.0f * dpr), static_cast<int>(140.0f * dpr));
  Check(!runs.empty() && runs[0].columns > static_cast<int>(30.0f * dpr),
        "large glyph has substantial ink");
  wy_context_destroy(gpu);

  wy_context* software = CreateContext(WY_RENDERER_SOFTWARE, layout_width, layout_height,
                                       pixel_width, pixel_height, dpr, nullptr);
  if (software != nullptr) {
    build(software);
    Captured software_image;
    if (Capture(software, &software_image)) {
      const RegionError error =
          CompareInk(gpu_image, software_image, 0, 0, static_cast<int>(gpu_image.width),
                     static_cast<int>(gpu_image.height));
      metric.software_mean = error.mean;
      metric.software_mismatch = error.mismatch;
      Check(error.mean <= 20.0, "large path glyph agrees with software text");
    }
    wy_context_destroy(software);
  }
  return metric;
}

void CheckGlyphCacheIsolation() {
  const wenyi::Font& font = wenyi::Font::Embedded();
  bool isolated = false;
  bool any_glyph_bitmap = false;
  for (uint32_t value : {10u, 36u, 50u, 108u, 200u, 500u}) {
    const wenyi::GlyphBitmap by_codepoint =
        font.Rasterize(value, 21.0f, 0.0f, 0.0f, wenyi::GlyphRasterMode::kGrayscale);
    const wenyi::GlyphBitmap by_glyph =
        font.RasterizeGlyph(value, 21.0f, 0.0f, 0.0f, wenyi::GlyphRasterMode::kAuto);
    if (by_codepoint.pixels.empty() || by_glyph.pixels.empty()) {
      continue;
    }
    any_glyph_bitmap = true;
    if (by_codepoint.width != by_glyph.width || by_codepoint.height != by_glyph.height ||
        by_codepoint.channels != by_glyph.channels || by_codepoint.pixels != by_glyph.pixels) {
      isolated = true;
      break;
    }
  }
  if (!any_glyph_bitmap) {
    return;
  }
  Check(isolated, "codepoint and glyph cache entries are isolated");
  const wenyi::GlyphBitmap unshifted =
      font.Rasterize('l', 21.0f, 0.0f, 0.0f, wenyi::GlyphRasterMode::kGrayscale);
  const wenyi::GlyphBitmap one_pixel =
      font.Rasterize('l', 21.0f, 1.0f, 0.0f, wenyi::GlyphRasterMode::kGrayscale);
  Check(one_pixel.x_offset == unshifted.x_offset + 1,
        "a one-pixel shift is not aliased to the quarter-phase cache");
}

bool WriteArtifact(const std::string& path, const std::string& json) {
  std::ofstream out(path, std::ios::binary);
  if (!out) {
    return false;
  }
  out << json;
  return out.good();
}

}  // namespace

int main(int argc, char** argv) {
  const char* driver = nullptr;
  for (int index = 1; index < argc; ++index) {
    if (std::strncmp(argv[index], "--", 2) != 0) {
      driver = argv[index];
    }
  }
  wy_info info = {};
  wy_context* probe = CreateContext(WY_RENDERER_GPU, 64, 64, 64, 64, 1.0f, driver);
  if (probe == nullptr) {
    std::printf("GPU unavailable; vector/text acceptance skipped\n");
    return 77;
  }
  std::string driver_label;
  if (wy_context_get_info(probe, &info, sizeof(info)) == WY_OK && info.driver != nullptr) {
    driver_label = info.driver;
  }
  wy_context_destroy(probe);

  std::string json = "{\n  \"flattening\": [\n";
  const float scales[] = {1.0f, 1.5f, 2.0f, 3.0f};
  bool first_scale = true;
  for (float scale : scales) {
    const CurveMetrics cubic = MeasureCubic(scale);
    const CurveMetrics circle = MeasureCircle(scale);
    std::printf(
        "flatten scale=%.2f cubic_segments=%d cubic_deviation_px=%.4f "
        "circle_segments=%d circle_deviation_px=%.4f cubic_us=%.2f circle_us=%.2f\n",
        scale, cubic.segments, cubic.max_deviation, circle.segments, circle.max_deviation,
        cubic.flatten_us, circle.flatten_us);
    Check(cubic.max_deviation <= kMaxDeviationPixels + 1.0e-3f,
          "cubic deviation within physical tolerance");
    Check(circle.max_deviation <= kMaxDeviationPixels + 1.0e-3f,
          "circle deviation within physical tolerance");
    if (!first_scale) {
      json += ",\n";
    }
    first_scale = false;
    char buffer[512] = {};
    std::snprintf(buffer, sizeof(buffer),
                  "    {\"scale\":%.2f,\"cubic_segments\":%d,\"cubic_deviation_px\":%.4f,"
                  "\"circle_segments\":%d,\"circle_deviation_px\":%.4f,"
                  "\"cubic_flatten_us\":%.2f,\"circle_flatten_us\":%.2f}",
                  scale, cubic.segments, cubic.max_deviation, circle.segments, circle.max_deviation,
                  cubic.flatten_us, circle.flatten_us);
    json += buffer;
  }
  json += "\n  ],\n  \"fill\": [\n";
  bool first_fill = true;
  for (float scale : scales) {
    const FillMetric fill = MeasureFill(driver, scale);
    std::printf("fill scale=%.2f gpu_draw_calls=%u encode_us=%.1f capture_ms=%.2f\n", scale,
                fill.gpu_draw_calls, fill.encode_us, fill.capture_ms);
    if (!first_fill) {
      json += ",\n";
    }
    first_fill = false;
    char buffer[512] = {};
    std::snprintf(buffer, sizeof(buffer),
                  "    {\"scale\":%.2f,\"gpu_draw_calls\":%u,\"encode_us\":%.1f,"
                  "\"capture_ms_including_readback\":%.2f}",
                  scale, fill.gpu_draw_calls, fill.encode_us, fill.capture_ms);
    json += buffer;
  }
  json += "\n  ],\n  \"text\": [\n";
  const float dprs[] = {1.0f, 1.25f, 1.5f, 2.0f};
  bool first_dpr = true;
  for (float dpr : dprs) {
    const DprMetric metric = MeasureDpr(driver, dpr);
    std::printf(
        "text dpr=%.2f glyphs=%u atlas_draws=%u gpu_draw_calls=%u pages=%u bytes=%llu "
        "entries=%u uploads=%llu fallbacks=%llu spacing_error=%.2f software_mean=%.2f "
        "software_mismatch=%.3f coverage=%.1f/%.1f strong=%u/%u fringe=%.2f/%.2f\n",
        dpr, metric.glyphs, metric.atlas_draws, metric.gpu_draw_calls, metric.atlas_pages,
        static_cast<unsigned long long>(metric.atlas_bytes), metric.atlas_entries,
        static_cast<unsigned long long>(metric.atlas_uploads),
        static_cast<unsigned long long>(metric.atlas_fallbacks), metric.spacing_error,
        metric.software_mean, metric.software_mismatch, metric.gpu_coverage,
        metric.software_coverage, metric.gpu_strong, metric.software_strong, metric.gpu_fringe,
        metric.software_fringe);
    Check(metric.atlas_pages >= 1 && metric.atlas_pages <= 4, "atlas page count bounded");
    Check(wenyi::gpu::kGlyphAtlasPageSize == 1024u, "atlas page is 1 MB");
    Check(metric.atlas_bytes == static_cast<uint64_t>(metric.atlas_pages) * 1024ull * 1024ull,
          "atlas bytes match page count");
    Check(metric.glyphs > 0, "atlas emits glyphs");
    Check(metric.atlas_draws >= 1 && metric.atlas_draws <= 3,
          "atlas batches a text run into a few draws");
    Check(metric.gpu_draw_calls <= metric.atlas_draws + 4,
          "atlas does not issue one draw per glyph");
    Check(metric.atlas_fallbacks == 0, "no per-glyph texture fallback at DPR");
    if (!first_dpr) {
      json += ",\n";
    }
    first_dpr = false;
    char buffer[900] = {};
    std::snprintf(
        buffer, sizeof(buffer),
        "    {\"dpr\":%.2f,\"atlas_glyphs\":%u,\"atlas_draws\":%u,\"gpu_draw_calls\":%u,"
        "\"atlas_pages\":%u,\"atlas_bytes\":%llu,\"atlas_entries\":%u,\"atlas_uploads\":%llu,"
        "\"atlas_fallbacks\":%llu,\"spacing_error_px\":%.2f,\"software_mean\":%.2f,"
        "\"software_mismatch\":%.3f,\"gpu_coverage\":%.1f,\"software_coverage\":%.1f,"
        "\"gpu_strong\":%u,\"software_strong\":%u,\"gpu_fringe\":%.2f,"
        "\"software_fringe\":%.2f}",
        dpr, metric.glyphs, metric.atlas_draws, metric.gpu_draw_calls, metric.atlas_pages,
        static_cast<unsigned long long>(metric.atlas_bytes), metric.atlas_entries,
        static_cast<unsigned long long>(metric.atlas_uploads),
        static_cast<unsigned long long>(metric.atlas_fallbacks), metric.spacing_error,
        metric.software_mean, metric.software_mismatch, metric.gpu_coverage,
        metric.software_coverage, metric.gpu_strong, metric.software_strong, metric.gpu_fringe,
        metric.software_fringe);
    json += buffer;
  }
  json += "\n  ],\n";
  const SubpixelMetric subpixel = MeasureSubpixel(driver);
  std::printf("subpixel phases=%d min_centroid_delta=%.3f max_centroid_error=%.3f\n",
              subpixel.phases, subpixel.min_centroid_delta, subpixel.max_centroid_error);
  char subpixel_buffer[256] = {};
  std::snprintf(subpixel_buffer, sizeof(subpixel_buffer),
                "  \"subpixel\": {\"phase_glyphs\":%d,\"min_centroid_delta_px\":%.3f,"
                "\"max_step_error_px\":%.3f},\n",
                subpixel.phases, subpixel.min_centroid_delta, subpixel.max_centroid_error);
  json += subpixel_buffer;
  const BaselineMetric baseline = MeasureBaselineGrid(driver);
  std::printf("baseline min=%.1f max=%.1f ratio=%.3f\n", baseline.min_coverage,
              baseline.max_coverage, baseline.ratio);
  char baseline_buffer[256] = {};
  std::snprintf(baseline_buffer, sizeof(baseline_buffer),
                "  \"baseline_grid\": {\"min_coverage\":%.1f,\"max_coverage\":%.1f,"
                "\"ratio\":%.3f},\n",
                baseline.min_coverage, baseline.max_coverage, baseline.ratio);
  json += baseline_buffer;
  const ClarityMetric clarity_1x = MeasureTextClarity(driver, 1.0f);
  const ClarityMetric clarity_15x = MeasureTextClarity(driver, 1.5f);
  const ClarityMetric clarity_sw_1x = MeasureTextClarity(nullptr, 1.0f, true);
  const ClarityMetric clarity_sw_15x = MeasureTextClarity(nullptr, 1.5f, true);
  std::printf(
      "clarity 1x transform_mean=%.2f transform_mismatch=%.3f layout_mean=%.2f "
      "layout_mismatch=%.3f\n",
      clarity_1x.transform_error.mean, clarity_1x.transform_error.mismatch,
      clarity_1x.layout_error.mean, clarity_1x.layout_error.mismatch);
  std::printf(
      "clarity 1.5x transform_mean=%.2f transform_mismatch=%.3f layout_mean=%.2f "
      "layout_mismatch=%.3f\n",
      clarity_15x.transform_error.mean, clarity_15x.transform_error.mismatch,
      clarity_15x.layout_error.mean, clarity_15x.layout_error.mismatch);
  std::printf("clarity software 1x transform_mean=%.2f layout_mean=%.2f\n",
              clarity_sw_1x.transform_error.mean, clarity_sw_1x.layout_error.mean);
  std::printf("clarity software 1.5x transform_mean=%.2f layout_mean=%.2f\n",
              clarity_sw_15x.transform_error.mean, clarity_sw_15x.layout_error.mean);
  char clarity_buffer[720] = {};
  std::snprintf(clarity_buffer, sizeof(clarity_buffer),
                "  \"clarity\": {\"1x\":{\"transform_mean\":%.2f,\"transform_mismatch\":%.3f,"
                "\"layout_mean\":%.2f,\"layout_mismatch\":%.3f},"
                "\"1.5x\":{\"transform_mean\":%.2f,\"transform_mismatch\":%.3f,"
                "\"layout_mean\":%.2f,\"layout_mismatch\":%.3f},"
                "\"software_1x\":{\"transform_mean\":%.2f,\"layout_mean\":%.2f},"
                "\"software_1.5x\":{\"transform_mean\":%.2f,\"layout_mean\":%.2f}},\n",
                clarity_1x.transform_error.mean, clarity_1x.transform_error.mismatch,
                clarity_1x.layout_error.mean, clarity_1x.layout_error.mismatch,
                clarity_15x.transform_error.mean, clarity_15x.transform_error.mismatch,
                clarity_15x.layout_error.mean, clarity_15x.layout_error.mismatch,
                clarity_sw_1x.transform_error.mean, clarity_sw_1x.layout_error.mean,
                clarity_sw_15x.transform_error.mean, clarity_sw_15x.layout_error.mean);
  json += clarity_buffer;
  const LargeMetric large = MeasureLargeText(driver);
  std::printf(
      "large path_draws=%u atlas_entries=%u atlas_bytes=%llu software_mean=%.2f "
      "software_mismatch=%.3f\n",
      large.path_draws, large.atlas_entries, static_cast<unsigned long long>(large.atlas_bytes),
      large.software_mean, large.software_mismatch);
  char large_buffer[320] = {};
  std::snprintf(large_buffer, sizeof(large_buffer),
                "  \"large_text\": {\"path_draws\":%u,\"atlas_entries\":%u,"
                "\"atlas_bytes\":%llu,\"software_mean\":%.2f,\"software_mismatch\":%.3f},\n",
                large.path_draws, large.atlas_entries,
                static_cast<unsigned long long>(large.atlas_bytes), large.software_mean,
                large.software_mismatch);
  json += large_buffer;
  CheckScaleKeyedCache();
  CheckGlyphCacheIsolation();
  json += "  \"driver\": \"";
  json += driver_label;
  json += "\"\n}\n";
  const bool dxil = driver_label.find("D3D12") != std::string::npos;
  const std::string artifact = dxil ? "build/dev/vector_text_evidence_d3d12.json"
                                    : "build/dev/vector_text_evidence_vulkan.json";
  if (!WriteArtifact(artifact, json)) {
    std::fprintf(stderr, "failed to write %s\n", artifact.c_str());
    ++failures;
  }
  if (failures != 0) {
    std::fprintf(stderr, "vector/text acceptance failed: %d checks\n", failures);
    return 1;
  }
  std::printf("vector/text acceptance passed\n");
  return 0;
}
