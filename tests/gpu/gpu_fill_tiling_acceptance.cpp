// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// W16b2 acceptance: filled-path tile binning and bounded clip/effect targets.
//
// 1. Chart/path stress at 1x/1.5x/2x: a 160-point gradient area chart, two
//    self-intersecting rosettes (nonzero and even-odd), an even-odd donut, a
//    transformed rosette, a nested clip-rect + clip-circle, and a stroked
//    outline. The test records source/tile/backdrop segment counts, tile draws,
//    clip/effect target pixels, target allocation/reuse deltas and encode
//    p50/p99.
// 2. Pixel equality: the tiled frame is compared byte-for-byte against the same
//    scene rendered with fill tiling disabled, and against the software
//    reference inside the chart and path regions.
// 3. Bounded targets: a small change under a clip must rebuild a clip mask
//    bounded to clip ∩ damage and match a clean full render exactly. A blurred
//    layer near one disjoint damage rectangle must not allocate a layer across
//    an unrelated damage rectangle.
//
// The tiling/clip counters are internal (the renderer owns them), so this test
// includes the internal GPU header. It is a test target, not a demo.

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "render/gpu/gpu_internal.h"
#include "wenyi/wenyi.h"

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr int kLogicalWidth = 640;
constexpr int kLogicalHeight = 400;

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

struct Diff {
  uint64_t mismatches = 0;
  uint32_t maximum = 0;
  double mean = 0.0;
  double mismatch = 0.0;
  double channel_fraction = 0.0;
};

struct RegionDiff {
  double mean = 0.0;
  uint32_t maximum = 0;
  double mismatch = 0.0;
};

bool Capture(wy_context* ctx, Captured* captured) {
  const auto begin = std::chrono::steady_clock::now();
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
  wy_context_get_frame_stats(ctx, &captured->frame);
  wy_present_stats_init(&captured->present);
  wy_context_get_present_stats(ctx, &captured->present);
  wy_image_release(image);
  const auto end = std::chrono::steady_clock::now();
  captured->capture_ms = std::chrono::duration<double, std::milli>(end - begin).count();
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
  config.gpu_driver = renderer == WY_RENDERER_GPU ? driver : nullptr;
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
  root.background = wy_color{10, 14, 22, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root);
  return ctx;
}

void FillRect(wy_canvas* canvas, wy_rect rect, wy_color color) {
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, rect, 0.0f, 0.0f);
  wy_canvas_fill(canvas, color, WY_FILL_NONZERO);
}

void AppendRosette(wy_canvas* canvas, float cx, float cy, float outer, float inner, int arms) {
  wy_canvas_begin_path(canvas);
  for (int index = 0; index < arms * 2; ++index) {
    const float radius = (index & 1) == 0 ? outer : inner;
    const float angle = -kPi * 0.5f + kPi * static_cast<float>(index) / static_cast<float>(arms);
    const float x = cx + std::cos(angle) * radius;
    const float y = cy + std::sin(angle) * radius;
    if (index == 0) {
      wy_canvas_move_to(canvas, x, y);
    } else {
      wy_canvas_line_to(canvas, x, y);
    }
  }
  wy_canvas_close(canvas);
}

wy_gradient LinearGradient(wy_point start, wy_point end, const wy_gradient_stop* stops,
                           uint32_t count) {
  wy_gradient gradient = {};
  gradient.struct_size = sizeof(gradient);
  gradient.type = WY_GRADIENT_LINEAR;
  gradient.spread = WY_GRADIENT_PAD;
  gradient.start = start;
  gradient.end = end;
  gradient.stops = stops;
  gradient.stop_count = count;
  return gradient;
}

// The chart uses a 160-point polygon, dense enough that the untiled fragment
// loop scans all 163 contour edges per covered pixel.
void DrawStressCanvas(wy_canvas* canvas, float phase, wy_color chart_tint) {
  // Area chart: 160 points, a closed baseline polygon and a stroked outline.
  constexpr int kChartPoints = 160;
  std::array<float, kChartPoints> values{};
  const float x0 = 30.0f;
  const float x1 = 610.0f;
  const float baseline = 248.0f;
  const float top = 34.0f;
  for (int index = 0; index < kChartPoints; ++index) {
    const float t = static_cast<float>(index) / static_cast<float>(kChartPoints - 1);
    values[static_cast<size_t>(index)] = std::clamp(
        0.48f + 0.20f * std::sin(phase + t * 7.2f) + 0.08f * std::sin(phase * 1.7f + t * 19.0f),
        0.06f, 0.96f);
  }
  wy_gradient_stop area_stops[2] = {
      {0.0f, wy_color{chart_tint.r, chart_tint.g, chart_tint.b, 120}},
      {1.0f, wy_color{chart_tint.r, chart_tint.g, chart_tint.b, 8}},
  };
  wy_gradient area = LinearGradient(wy_point{0.0f, top}, wy_point{0.0f, baseline}, area_stops, 2);
  wy_canvas_begin_path(canvas);
  wy_canvas_move_to(canvas, x0, baseline);
  for (int index = 0; index < kChartPoints; ++index) {
    const float t = static_cast<float>(index) / static_cast<float>(kChartPoints - 1);
    const float x = x0 + (x1 - x0) * t;
    const float y = top + (baseline - top) * (1.0f - values[static_cast<size_t>(index)]);
    wy_canvas_line_to(canvas, x, y);
  }
  wy_canvas_line_to(canvas, x1, baseline);
  wy_canvas_close(canvas);
  wy_canvas_fill_gradient(canvas, &area, WY_FILL_NONZERO);

  wy_stroke outline = {};
  outline.struct_size = sizeof(outline);
  outline.width = 2.0f;
  outline.color = chart_tint;
  outline.cap = WY_CAP_ROUND;
  outline.join = WY_JOIN_ROUND;
  wy_canvas_begin_path(canvas);
  for (int index = 0; index < kChartPoints; ++index) {
    const float t = static_cast<float>(index) / static_cast<float>(kChartPoints - 1);
    const float x = x0 + (x1 - x0) * t;
    const float y = top + (baseline - top) * (1.0f - values[static_cast<size_t>(index)]);
    if (index == 0) {
      wy_canvas_move_to(canvas, x, y);
    } else {
      wy_canvas_line_to(canvas, x, y);
    }
  }
  wy_canvas_stroke(canvas, &outline);

  // Bottom path strip: a clip rectangle bounds every following path, and one
  // rosette is nested inside a circular clip path. Both clip masks are bounded
  // to their geometry instead of the full frame.
  wy_canvas_save(canvas);
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{18.0f, 262.0f, 604.0f, 126.0f}, 14.0f, 14.0f);
  wy_canvas_clip(canvas, WY_FILL_NONZERO);

  AppendRosette(canvas, 96.0f, 326.0f, 70.0f, 24.0f, 19);
  wy_canvas_fill(canvas, wy_color{235, 168, 58, 235}, WY_FILL_NONZERO);

  wy_canvas_begin_path(canvas);
  wy_canvas_circle(canvas, 250.0f, 326.0f, 70.0f);
  wy_canvas_circle(canvas, 250.0f, 326.0f, 32.0f);
  wy_canvas_fill(canvas, wy_color{92, 190, 235, 240}, WY_FILL_EVENODD);

  wy_canvas_save(canvas);
  wy_canvas_begin_path(canvas);
  wy_canvas_circle(canvas, 414.0f, 326.0f, 68.0f);
  wy_canvas_clip(canvas, WY_FILL_NONZERO);
  AppendRosette(canvas, 414.0f, 326.0f, 86.0f, 30.0f, 17);
  wy_canvas_fill(canvas, wy_color{226, 104, 142, 230}, WY_FILL_EVENODD);
  wy_canvas_restore(canvas);

  wy_canvas_save(canvas);
  wy_canvas_translate(canvas, 572.0f, 326.0f);
  wy_canvas_rotate(canvas, 0.42f);
  wy_canvas_scale(canvas, 1.18f, 0.92f);
  AppendRosette(canvas, 0.0f, 0.0f, 64.0f, 27.0f, 15);
  wy_canvas_fill(canvas, wy_color{120, 210, 150, 230}, WY_FILL_NONZERO);
  wy_canvas_restore(canvas);
  wy_canvas_restore(canvas);
}

wy_node BuildStressScene(wy_context* ctx, float phase, wy_color chart_tint) {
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
  style.width.value = static_cast<float>(kLogicalWidth);
  style.height.value = static_cast<float>(kLogicalHeight);
  wy_node_set_style(ctx, node, &style);
  wy_canvas* canvas = wy_canvas_begin(ctx, node);
  if (canvas == nullptr) {
    return 0;
  }
  DrawStressCanvas(canvas, phase, chart_tint);
  wy_canvas_end(canvas);
  return node;
}

bool UpdateStressScene(wy_context* ctx, wy_node node, float phase) {
  if (node == 0) {
    return false;
  }
  wy_canvas* canvas = wy_canvas_begin(ctx, node);
  if (canvas == nullptr) {
    return false;
  }
  DrawStressCanvas(canvas, phase, wy_color{120, 182, 255, 235});
  wy_canvas_end(canvas);
  return true;
}

Diff Compare(const Captured& a, const Captured& b) {
  Diff diff;
  if (a.width != b.width || a.height != b.height || a.stride != b.stride) {
    diff.mismatches = 1;
    diff.maximum = 255;
    diff.mean = 255.0;
    diff.mismatch = 1.0;
    diff.channel_fraction = 1.0;
    return diff;
  }
  uint64_t total = 0;
  uint64_t large = 0;
  const uint64_t samples = static_cast<uint64_t>(a.width) * a.height * 4;
  uint64_t channel_mismatches = 0;
  for (uint32_t y = 0; y < a.height; ++y) {
    const uint8_t* pa = a.rgba.data() + static_cast<size_t>(y) * a.stride;
    const uint8_t* pb = b.rgba.data() + static_cast<size_t>(y) * b.stride;
    for (uint32_t x = 0; x < a.width * 4; ++x) {
      const uint32_t error =
          static_cast<uint32_t>(std::abs(static_cast<int>(pa[x]) - static_cast<int>(pb[x])));
      total += error;
      diff.maximum = std::max(diff.maximum, error);
      if (error > 32) {
        ++large;
      }
      if (error != 0) {
        ++channel_mismatches;
      }
    }
  }
  diff.mismatches = channel_mismatches;
  if (samples != 0) {
    diff.mean = static_cast<double>(total) / static_cast<double>(samples);
    diff.mismatch = static_cast<double>(large) / static_cast<double>(samples);
    diff.channel_fraction = static_cast<double>(channel_mismatches) / static_cast<double>(samples);
  }
  return diff;
}

RegionDiff CompareRegion(const Captured& a, const Captured& b, wy_rect rect) {
  RegionDiff result;
  const uint32_t x0 = static_cast<uint32_t>(std::max(0.0f, rect.x));
  const uint32_t y0 = static_cast<uint32_t>(std::max(0.0f, rect.y));
  const uint32_t x1 = static_cast<uint32_t>(std::min(static_cast<float>(a.width), rect.x + rect.w));
  const uint32_t y1 =
      static_cast<uint32_t>(std::min(static_cast<float>(a.height), rect.y + rect.h));
  uint64_t total = 0;
  uint64_t samples = 0;
  uint64_t large = 0;
  for (uint32_t y = y0; y < y1; ++y) {
    const uint8_t* pa = a.rgba.data() + static_cast<size_t>(y) * a.stride;
    const uint8_t* pb = b.rgba.data() + static_cast<size_t>(y) * b.stride;
    for (uint32_t x = x0; x < x1; ++x) {
      for (uint32_t channel = 0; channel < 4; ++channel) {
        const uint32_t error = static_cast<uint32_t>(std::abs(
            static_cast<int>(pa[x * 4 + channel]) - static_cast<int>(pb[x * 4 + channel])));
        total += error;
        ++samples;
        if (error > 32) {
          ++large;
        }
        result.maximum = std::max(result.maximum, error);
      }
    }
  }
  if (samples != 0) {
    result.mean = static_cast<double>(total) / static_cast<double>(samples);
    result.mismatch = static_cast<double>(large) / static_cast<double>(samples);
  }
  return result;
}

double Percentile(std::vector<double> values, double percentile) {
  if (values.empty()) {
    return 0.0;
  }
  std::sort(values.begin(), values.end());
  const double clamped = std::clamp(percentile, 0.0, 100.0);
  size_t rank =
      static_cast<size_t>(std::ceil(clamped / 100.0 * static_cast<double>(values.size())));
  if (rank == 0) {
    rank = 1;
  }
  if (rank > values.size()) {
    rank = values.size();
  }
  return values[rank - 1];
}

struct ScaleEvidence {
  float scale = 1.0f;
  wenyi::gpu::FillTilingStats counters;
  double encode_p50_us = 0.0;
  double encode_p99_us = 0.0;
  double encode_max_us = 0.0;
  Diff tiled_vs_untiled;
  RegionDiff chart_software;
  RegionDiff paths_software;
  double capture_ms = 0.0;
  uint32_t frame_pixels = 0;
};

struct CaseEvidence {
  wenyi::gpu::FillTilingStats counters;
  Diff changed_vs_clean;
  uint64_t allocation_delta = 0;
  bool ran = false;
};

bool RunScale(const char* driver, float scale, ScaleEvidence* evidence) {
  const int32_t pixel_width = static_cast<int32_t>(std::lround(kLogicalWidth * scale));
  const int32_t pixel_height = static_cast<int32_t>(std::lround(kLogicalHeight * scale));
  evidence->scale = scale;
  evidence->frame_pixels = static_cast<uint32_t>(pixel_width) * static_cast<uint32_t>(pixel_height);

  // Tiled render (default).
  wenyi::gpu::State().path_fill_tiling_enabled = true;
  wy_context* tiled = CreateContext(WY_RENDERER_GPU, kLogicalWidth, kLogicalHeight, pixel_width,
                                    pixel_height, scale, driver);
  if (tiled == nullptr) {
    std::printf("fill tiling acceptance skipped: GPU unavailable at %.2fx\n", scale);
    return false;
  }
  const wy_node tiled_node = BuildStressScene(tiled, 0.35f, wy_color{120, 182, 255, 235});
  Captured tiled_image;
  if (tiled_node == 0 || !Capture(tiled, &tiled_image)) {
    wy_context_destroy(tiled);
    return false;
  }
  evidence->counters = wenyi::gpu::State().frame_fill_tiling;
  evidence->capture_ms = tiled_image.capture_ms;

  // Encode p50/p99 over chart updates in one warmed context. The canvas is
  // redrawn with a different phase, so the 160-point fill and its stroke are
  // re-encoded and re-rasterized every sample.
  std::vector<double> encode_samples;
  encode_samples.reserve(15);
  for (int iteration = 0; iteration < 15; ++iteration) {
    if (!UpdateStressScene(tiled, tiled_node, 0.35f + static_cast<float>(iteration) * 0.23f)) {
      wy_context_destroy(tiled);
      return false;
    }
    Captured sample;
    if (!Capture(tiled, &sample)) {
      wy_context_destroy(tiled);
      return false;
    }
    if (iteration == 0) {
      tiled_image = sample;
    }
    encode_samples.push_back(static_cast<double>(sample.frame.encode_us));
  }
  evidence->encode_p50_us = Percentile(encode_samples, 50.0);
  evidence->encode_p99_us = Percentile(encode_samples, 99.0);
  evidence->encode_max_us = Percentile(encode_samples, 100.0);
  wy_context_destroy(tiled);

  // Untiled render of the identical scene for byte equality. Both fill and
  // stroke binning are disabled so the comparison covers the stroke path too.
  wenyi::gpu::State().path_fill_tiling_enabled = false;
  wenyi::gpu::State().path_stroke_tiling_enabled = false;
  wy_context* untiled = CreateContext(WY_RENDERER_GPU, kLogicalWidth, kLogicalHeight, pixel_width,
                                      pixel_height, scale, driver);
  Captured untiled_image;
  if (untiled == nullptr || BuildStressScene(untiled, 0.35f, wy_color{120, 182, 255, 235}) == 0 ||
      !Capture(untiled, &untiled_image)) {
    if (untiled != nullptr) {
      wy_context_destroy(untiled);
    }
    wenyi::gpu::State().path_fill_tiling_enabled = true;
    wenyi::gpu::State().path_stroke_tiling_enabled = true;
    return false;
  }
  const auto untiled_counters = wenyi::gpu::State().frame_fill_tiling;
  wy_context_destroy(untiled);
  wenyi::gpu::State().path_fill_tiling_enabled = true;
  wenyi::gpu::State().path_stroke_tiling_enabled = true;
  evidence->tiled_vs_untiled = Compare(tiled_image, untiled_image);
  Check(untiled_counters.fill_commands_tiled == 0,
        "disabling fill tiling must disable tiled fill commands");
  Check(untiled_counters.mask_commands_tiled == 0,
        "disabling fill tiling must disable tiled mask commands");
  Check(evidence->tiled_vs_untiled.mismatches == 0,
        "tiled fill/stroke output must be byte-identical to the untiled output");
  if (evidence->tiled_vs_untiled.mismatches != 0) {
    std::fprintf(stderr, "tiled/untiled mismatch at %.2fx: mismatches=%llu max=%u mean=%.4f\n",
                 scale, static_cast<unsigned long long>(evidence->tiled_vs_untiled.mismatches),
                 evidence->tiled_vs_untiled.maximum, evidence->tiled_vs_untiled.mean);
  }

  // Software reference.
  wy_context* software = CreateContext(WY_RENDERER_SOFTWARE, kLogicalWidth, kLogicalHeight,
                                       pixel_width, pixel_height, scale, nullptr);
  Captured software_image;
  if (software == nullptr || BuildStressScene(software, 0.35f, wy_color{120, 182, 255, 235}) == 0 ||
      !Capture(software, &software_image)) {
    if (software != nullptr) {
      wy_context_destroy(software);
    }
    return false;
  }
  wy_context_destroy(software);
  const float sx = static_cast<float>(pixel_width) / static_cast<float>(kLogicalWidth);
  const float sy = static_cast<float>(pixel_height) / static_cast<float>(kLogicalHeight);
  evidence->chart_software = CompareRegion(
      tiled_image, software_image, wy_rect{20.0f * sx, 24.0f * sy, 600.0f * sx, 236.0f * sy});
  evidence->paths_software = CompareRegion(
      tiled_image, software_image, wy_rect{12.0f * sx, 256.0f * sy, 616.0f * sx, 138.0f * sy});
  Check(evidence->chart_software.mean <= 8.0 && evidence->chart_software.mismatch <= 0.08,
        "chart fill must stay within the software-reference tolerance");
  Check(evidence->paths_software.mean <= 14.0 && evidence->paths_software.mismatch <= 0.14,
        "path fill/clip stress must stay within the software-reference tolerance");

  // Tiling must actually have engaged and bounded the per-fragment segment
  // set, and clip masks must not be full-frame.
  const wenyi::gpu::FillTilingStats& counters = evidence->counters;
  Check(counters.fill_commands >= 3, "stress scene must contain multiple filled paths");
  Check(counters.fill_commands_tiled >= 1, "chart fill must use tile binning");
  Check(counters.fill_tile_draws > counters.fill_commands_tiled,
        "tiled fill must emit more than one tile draw");
  Check(counters.fill_backdrop_segments > 0, "tiled fill must encode a winding backdrop");
  Check(counters.fill_tiling_fallbacks == 0, "representative fill stress must not fall back");
  Check(counters.mask_commands >= 1, "stress scene must build clip masks");
  Check(counters.mask_commands_tiled >= 1, "dense clip path must use tile binning");
  Check(counters.clip_mask_targets >= 2, "stacked clips must allocate masks");
  Check(counters.clip_mask_bounded_targets >= 2, "clip masks must be bounded to clip ∩ parent");
  Check(counters.clip_mask_pixels < counters.clip_mask_fullframe_pixels,
        "clip masks must cover less than the full frame");
  if (counters.fill_tile_draws != 0) {
    const double average_tile_segments = static_cast<double>(counters.fill_tile_segments) /
                                         static_cast<double>(counters.fill_tile_draws);
    const double source_segments = static_cast<double>(counters.fill_source_segments);
    Check(average_tile_segments * 2.0 < source_segments,
          "average tiled fill draw must scan far fewer segments than the full path");
  }
  std::printf(
      "fill tiling scale=%.2f fill_cmds=%u tiled=%u tile_draws=%u source_segments=%llu "
      "tile_segments=%llu backdrop=%llu fallbacks=%u mask_cmds=%u mask_tiled=%u "
      "mask_tile_draws=%u mask_source=%llu mask_tile_segments=%llu mask_backdrop=%llu "
      "clip_targets=%u clip_bounded=%u clip_empty=%u clip_px=%llu clip_bounded_px=%llu "
      "fullframe_px=%llu layer_px=%llu encode=%.0f/%.0fus capture=%.2fms tiled_vs_untiled "
      "channels=%llu fraction=%.6f max=%u chart_sw_mean=%.3f chart_sw_mismatch=%.4f "
      "paths_sw_mean=%.3f paths_sw_mismatch=%.4f\n",
      scale, counters.fill_commands, counters.fill_commands_tiled, counters.fill_tile_draws,
      static_cast<unsigned long long>(counters.fill_source_segments),
      static_cast<unsigned long long>(counters.fill_tile_segments),
      static_cast<unsigned long long>(counters.fill_backdrop_segments),
      counters.fill_tiling_fallbacks, counters.mask_commands, counters.mask_commands_tiled,
      counters.mask_tile_draws, static_cast<unsigned long long>(counters.mask_source_segments),
      static_cast<unsigned long long>(counters.mask_tile_segments),
      static_cast<unsigned long long>(counters.mask_backdrop_segments), counters.clip_mask_targets,
      counters.clip_mask_bounded_targets, counters.clip_mask_empty_targets,
      static_cast<unsigned long long>(counters.clip_mask_pixels),
      static_cast<unsigned long long>(counters.clip_mask_bounded_pixels),
      static_cast<unsigned long long>(counters.clip_mask_fullframe_pixels),
      static_cast<unsigned long long>(counters.layer_target_pixels), evidence->encode_p50_us,
      evidence->encode_p99_us, evidence->capture_ms,
      static_cast<unsigned long long>(evidence->tiled_vs_untiled.mismatches),
      evidence->tiled_vs_untiled.channel_fraction, evidence->tiled_vs_untiled.maximum,
      evidence->chart_software.mean, evidence->chart_software.mismatch,
      evidence->paths_software.mean, evidence->paths_software.mismatch);
  return true;
}

// A change inside a clip must rebuild a mask bounded to clip ∩ damage and
// match a clean full render exactly.
bool RunBoundedClipCase(const char* driver, CaseEvidence* out) {
  const int32_t width = 480;
  const int32_t height = 320;
  const auto create_scene = [](wy_context* ctx) {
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
  };
  const auto draw_scene = [](wy_context* ctx, wy_node node, wy_color inner) {
    wy_canvas* canvas = wy_canvas_begin(ctx, node);
    if (canvas == nullptr) {
      return false;
    }
    FillRect(canvas, wy_rect{12.0f, 12.0f, 456.0f, 296.0f}, wy_color{24, 34, 48, 255});
    wy_canvas_save(canvas);
    wy_canvas_begin_path(canvas);
    wy_canvas_rect(canvas, wy_rect{40.0f, 40.0f, 300.0f, 220.0f}, 18.0f, 18.0f);
    wy_canvas_clip(canvas, WY_FILL_NONZERO);
    wy_canvas_save(canvas);
    wy_canvas_begin_path(canvas);
    wy_canvas_circle(canvas, 138.0f, 128.0f, 74.0f);
    wy_canvas_clip(canvas, WY_FILL_NONZERO);
    FillRect(canvas, wy_rect{90.0f, 96.0f, 96.0f, 64.0f}, inner);
    wy_canvas_restore(canvas);
    FillRect(canvas, wy_rect{210.0f, 150.0f, 80.0f, 60.0f}, wy_color{90, 200, 140, 255});
    wy_canvas_restore(canvas);
    wy_canvas_end(canvas);
    return true;
  };

  wy_context* ctx = CreateContext(WY_RENDERER_GPU, width, height, width, height, 1.0f, driver);
  if (ctx == nullptr) {
    return true;  // The scale loop already reported that the GPU is unavailable.
  }
  const wy_node node = create_scene(ctx);
  if (node == 0 || !draw_scene(ctx, node, wy_color{230, 120, 70, 255})) {
    wy_context_destroy(ctx);
    return false;
  }
  Captured base;
  if (!Capture(ctx, &base)) {
    wy_context_destroy(ctx);
    return false;
  }
  wy_present_stats base_present = {};
  wy_present_stats_init(&base_present);
  wy_context_get_present_stats(ctx, &base_present);

  Captured changed;
  const wy_color toggled[2] = {wy_color{80, 150, 235, 255}, wy_color{230, 120, 70, 255}};
  for (int iteration = 0; iteration < 5; ++iteration) {
    if (!draw_scene(ctx, node, toggled[iteration & 1]) || !Capture(ctx, &changed)) {
      wy_context_destroy(ctx);
      return false;
    }
  }
  const auto counters = wenyi::gpu::State().frame_fill_tiling;
  wy_present_stats changed_present = {};
  wy_present_stats_init(&changed_present);
  wy_context_get_present_stats(ctx, &changed_present);
  const uint64_t allocation_delta =
      changed_present.transient_target_allocations >= base_present.transient_target_allocations
          ? changed_present.transient_target_allocations - base_present.transient_target_allocations
          : 0;

  wy_context* reference =
      CreateContext(WY_RENDERER_GPU, width, height, width, height, 1.0f, driver);
  Captured clean;
  const wy_node reference_node = reference != nullptr ? create_scene(reference) : 0;
  const bool clean_ok = reference_node != 0 &&
                        draw_scene(reference, reference_node, wy_color{80, 150, 235, 255}) &&
                        Capture(reference, &clean);
  if (reference != nullptr) {
    wy_context_destroy(reference);
  }
  wy_context_destroy(ctx);

  const Diff changed_vs_clean = clean_ok ? Compare(changed, clean) : Diff{1, 255, 255.0, 1.0, 1.0};
  if (out != nullptr) {
    out->counters = counters;
    out->changed_vs_clean = changed_vs_clean;
    out->allocation_delta = allocation_delta;
    out->ran = true;
  }
  Check(clean_ok, "bounded clip clean reference render");
  Check(clean_ok && changed_vs_clean.mismatches == 0,
        "incremental change under a clip must match a clean full render");
  if (changed_vs_clean.mismatches != 0) {
    std::fprintf(stderr, "  clip layout mismatches=%llu max=%u mean=%.4f\n",
                 static_cast<unsigned long long>(changed_vs_clean.mismatches),
                 changed_vs_clean.maximum, changed_vs_clean.mean);
  }
  Check(counters.clip_mask_targets >= 2,
        "incremental change under nested clips must rebuild both masks");
  Check(counters.clip_mask_bounded_targets >= 2,
        "incremental nested clip masks must be bounded to damage");
  Check(counters.clip_mask_bounded_pixels * 3 < counters.clip_mask_fullframe_pixels,
        "incremental clip mask must cover far less than the full frame");
  Check(allocation_delta <= 8,
        "bounded clip target allocation must reuse the warmed transient pool");
  std::printf(
      "bounded clip case: clip_targets=%u clip_bounded=%u clip_px=%llu bounded_px=%llu "
      "fullframe_px=%llu allocation_delta=%llu changed_vs_clean_mean=%.4f\n",
      counters.clip_mask_targets, counters.clip_mask_bounded_targets,
      static_cast<unsigned long long>(counters.clip_mask_pixels),
      static_cast<unsigned long long>(counters.clip_mask_bounded_pixels),
      static_cast<unsigned long long>(counters.clip_mask_fullframe_pixels),
      static_cast<unsigned long long>(allocation_delta), changed_vs_clean.mean);
  return true;
}

// Two disjoint changes, one under a blurred layer: rebuilding the layer must
// stay within that layer's own effect rectangle instead of spanning the union
// of all damage or the frame. The layer raster geometry must match a clean
// render byte for byte.
bool RunLayerBoundsCase(const char* driver, CaseEvidence* out) {
  const int32_t width = 480;
  const int32_t height = 320;
  const auto create_scene = [](wy_context* ctx) {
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
  };
  const auto draw_scene = [](wy_context* ctx, wy_node node, wy_color a_color, wy_color b_color) {
    wy_canvas* canvas = wy_canvas_begin(ctx, node);
    if (canvas == nullptr) {
      return false;
    }
    FillRect(canvas, wy_rect{0.0f, 0.0f, 480.0f, 320.0f}, wy_color{20, 28, 40, 255});
    wy_canvas_set_blur(canvas, 8.0f);
    FillRect(canvas, wy_rect{40.0f, 40.0f, 90.0f, 64.0f}, a_color);
    wy_canvas_set_blur(canvas, 0.0f);
    FillRect(canvas, wy_rect{360.0f, 220.0f, 80.0f, 60.0f}, b_color);
    wy_canvas_end(canvas);
    return true;
  };

  wy_context* ctx = CreateContext(WY_RENDERER_GPU, width, height, width, height, 1.0f, driver);
  if (ctx == nullptr) {
    return true;
  }
  const wy_node node = create_scene(ctx);
  if (node == 0 ||
      !draw_scene(ctx, node, wy_color{240, 120, 60, 255}, wy_color{80, 200, 120, 255})) {
    wy_context_destroy(ctx);
    return false;
  }
  Captured base;
  if (!Capture(ctx, &base)) {
    wy_context_destroy(ctx);
    return false;
  }
  if (!draw_scene(ctx, node, wy_color{80, 150, 235, 255}, wy_color{235, 190, 60, 255})) {
    wy_context_destroy(ctx);
    return false;
  }
  Captured changed;
  if (!Capture(ctx, &changed)) {
    wy_context_destroy(ctx);
    return false;
  }
  const auto counters = wenyi::gpu::State().frame_fill_tiling;

  wy_context* reference =
      CreateContext(WY_RENDERER_GPU, width, height, width, height, 1.0f, driver);
  Captured clean;
  const wy_node reference_node = reference != nullptr ? create_scene(reference) : 0;
  const bool clean_ok = reference_node != 0 &&
                        draw_scene(reference, reference_node, wy_color{80, 150, 235, 255},
                                   wy_color{235, 190, 60, 255}) &&
                        Capture(reference, &clean);
  if (reference != nullptr) {
    wy_context_destroy(reference);
  }
  wy_context_destroy(ctx);

  const Diff changed_vs_clean = clean_ok ? Compare(changed, clean) : Diff{1, 255, 255.0, 1.0, 1.0};
  if (out != nullptr) {
    out->counters = counters;
    out->changed_vs_clean = changed_vs_clean;
    out->ran = true;
  }
  Check(clean_ok, "bounded layer clean reference render");
  Check(clean_ok && changed_vs_clean.mismatches == 0,
        "disjoint damage with a blurred layer must match a clean full render");
  Check(counters.layer_targets_bounded >= 1,
        "blurred layer target must stay bounded by its effect rectangle");
  Check(counters.layer_target_pixels * 8 < counters.layer_target_fullframe_pixels,
        "disjoint damage must not inflate a blurred layer target to the frame");
  std::printf(
      "bounded layer case: layer_targets=%u bounded=%u layer_px=%llu fullframe_px=%llu "
      "changed_vs_clean_mean=%.4f\n",
      counters.layer_targets_bounded, counters.layer_targets_bounded,
      static_cast<unsigned long long>(counters.layer_target_pixels),
      static_cast<unsigned long long>(counters.layer_target_fullframe_pixels),
      changed_vs_clean.mean);
  return true;
}

void WriteCountersJson(std::ofstream& out, const wenyi::gpu::FillTilingStats& counters) {
  out << "{\"fill_commands\": " << counters.fill_commands
      << ", \"fill_commands_tiled\": " << counters.fill_commands_tiled
      << ", \"fill_tile_draws\": " << counters.fill_tile_draws
      << ", \"fill_tiling_fallbacks\": " << counters.fill_tiling_fallbacks
      << ", \"fill_source_segments\": " << counters.fill_source_segments
      << ", \"fill_tile_segments\": " << counters.fill_tile_segments
      << ", \"fill_backdrop_segments\": " << counters.fill_backdrop_segments
      << ", \"mask_commands\": " << counters.mask_commands
      << ", \"mask_commands_tiled\": " << counters.mask_commands_tiled
      << ", \"mask_tile_draws\": " << counters.mask_tile_draws
      << ", \"mask_source_segments\": " << counters.mask_source_segments
      << ", \"mask_tile_segments\": " << counters.mask_tile_segments
      << ", \"mask_backdrop_segments\": " << counters.mask_backdrop_segments
      << ", \"clip_mask_targets\": " << counters.clip_mask_targets
      << ", \"clip_mask_bounded_targets\": " << counters.clip_mask_bounded_targets
      << ", \"clip_mask_empty_targets\": " << counters.clip_mask_empty_targets
      << ", \"clip_mask_pixels\": " << counters.clip_mask_pixels
      << ", \"clip_mask_bounded_pixels\": " << counters.clip_mask_bounded_pixels
      << ", \"clip_mask_fullframe_pixels\": " << counters.clip_mask_fullframe_pixels
      << ", \"layer_targets_bounded\": " << counters.layer_targets_bounded
      << ", \"layer_target_pixels\": " << counters.layer_target_pixels
      << ", \"layer_target_fullframe_pixels\": " << counters.layer_target_fullframe_pixels << "}";
}

bool WriteEvidence(const ScaleEvidence* evidence, size_t count, const char* driver,
                   const CaseEvidence& clip_case, const CaseEvidence& layer_case) {
  std::filesystem::create_directories("build/dev");
  const std::string artifact =
      std::string("build/dev/fill_tiling_evidence_") +
      (driver != nullptr && std::strcmp(driver, "d3d12") == 0 ? "d3d12" : "vulkan") + ".json";
  std::ofstream out(artifact);
  if (!out) {
    return false;
  }
  out << "{\n  \"schema\": 1,\n  \"workload\": \"fill_tiling_and_bounded_targets\",\n"
      << "  \"driver\": \"" << (driver == nullptr ? "auto" : driver) << "\",\n"
      << "  \"scales\": [\n";
  for (size_t index = 0; index < count; ++index) {
    const ScaleEvidence& sample = evidence[index];
    out << "    {\"scale\": " << sample.scale << ", \"frame_pixels\": " << sample.frame_pixels
        << ", \"counters\": ";
    WriteCountersJson(out, sample.counters);
    out << ", \"encode_us\": {\"p50\": " << sample.encode_p50_us
        << ", \"p99\": " << sample.encode_p99_us << ", \"max\": " << sample.encode_max_us << "}"
        << ", \"capture_ms\": " << sample.capture_ms
        << ", \"tiled_vs_untiled\": {\"mismatched_channels\": "
        << sample.tiled_vs_untiled.mismatches
        << ", \"channel_fraction\": " << sample.tiled_vs_untiled.channel_fraction
        << ", \"max_error\": " << sample.tiled_vs_untiled.maximum
        << ", \"mean_error\": " << sample.tiled_vs_untiled.mean << "}"
        << ", \"software_chart\": {\"mean\": " << sample.chart_software.mean
        << ", \"max\": " << sample.chart_software.maximum
        << ", \"mismatch_gt32\": " << sample.chart_software.mismatch << "}"
        << ", \"software_paths\": {\"mean\": " << sample.paths_software.mean
        << ", \"max\": " << sample.paths_software.maximum
        << ", \"mismatch_gt32\": " << sample.paths_software.mismatch << "}}";
    if (index + 1 < count) {
      out << ",";
    }
    out << "\n";
  }
  out << "  ],\n";
  out << "  \"bounded_clip_case\": {\"ran\": " << (clip_case.ran ? 1 : 0)
      << ", \"mismatched_channels\": " << clip_case.changed_vs_clean.mismatches
      << ", \"max_error\": " << clip_case.changed_vs_clean.maximum
      << ", \"allocation_delta\": " << clip_case.allocation_delta << ", \"counters\": ";
  WriteCountersJson(out, clip_case.counters);
  out << "},\n  \"bounded_layer_case\": {\"ran\": " << (layer_case.ran ? 1 : 0)
      << ", \"mismatched_channels\": " << layer_case.changed_vs_clean.mismatches
      << ", \"max_error\": " << layer_case.changed_vs_clean.maximum << ", \"counters\": ";
  WriteCountersJson(out, layer_case.counters);
  out << "}\n}\n";
  std::printf("fill tiling evidence: %s\n", artifact.c_str());
  return out.good();
}

}  // namespace

int main(int argc, char** argv) {
  const char* driver = argc > 1 ? argv[1] : nullptr;

  ScaleEvidence evidence[3];
  const float scales[3] = {1.0f, 1.5f, 2.0f};
  for (size_t index = 0; index < 3; ++index) {
    if (!RunScale(driver, scales[index], &evidence[index])) {
      std::fprintf(stderr, "fill tiling scale %.2f failed\n", scales[index]);
      return 1;
    }
  }
  CaseEvidence clip_case;
  CaseEvidence layer_case;
  if (!RunBoundedClipCase(driver, &clip_case)) {
    return 1;
  }
  if (!RunLayerBoundsCase(driver, &layer_case)) {
    return 1;
  }
  if (!WriteEvidence(evidence, 3, driver, clip_case, layer_case)) {
    std::fprintf(stderr, "failed to write fill tiling evidence\n");
    return 1;
  }
  if (failures != 0) {
    std::fprintf(stderr, "fill tiling acceptance failed: %d checks\n", failures);
    return 1;
  }
  std::printf("fill tiling acceptance ok\n");
  return 0;
}
