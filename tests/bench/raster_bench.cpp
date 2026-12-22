// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include "perf_support.h"
#include "wenyi/wenyi.h"

namespace {

constexpr int kSamples = 61;
constexpr uint32_t kFirstFrameBudgetUs = 120000;
constexpr uint32_t kCachedP99BudgetUs = 20000;
constexpr uint32_t kMaxDrawCalls = 300;
constexpr double kMaxRegression = 0.20;

void PrintStats(const char* label, wy_context* ctx) {
  wy_frame_stats stats = {};
  wy_context_get_frame_stats(ctx, &stats);
  std::printf(
      "{\"case\":\"%s\",\"layout_us\":%u,\"paint_us\":%u,\"raster_us\":%u,"
      "\"encode_us\":%u,\"submit_us\":%u,\"present_wait_us\":%u,\"gpu_wait_us\":%u,"
      "\"gpu_us\":%u,\"gpu_timing_valid\":%u,\"timing_capabilities\":%u,"
      "\"draw_calls\":%u,\"tiles\":%u,\"tiles_rasterized\":%u,"
      "\"tile_cache_hits\":%u,\"tile_cache_misses\":%u,\"dirty_rects\":%u}\n",
      label, stats.layout_us, stats.paint_us, stats.raster_us, stats.encode_us, stats.submit_us,
      stats.present_wait_us, stats.gpu_wait_us, stats.gpu_us, stats.gpu_timing_valid,
      stats.timing_capabilities, stats.draw_calls, stats.tile_count, stats.tile_rasterized,
      stats.tile_cache_hits, stats.tile_cache_misses, stats.dirty_rects);
}

int ColumnsForDrawBudget(int rows) {
  if (rows <= 0) {
    return 1;
  }
  // The workload keeps rect+text commands within the documented 300 draw-call
  // budget at every resolution. At 1920x1080 (17 text rows) this selects 16
  // columns: 16*17 rects + 17 labels = 289 draw calls.
  return std::max(1, std::min(20, static_cast<int>((kMaxDrawCalls - rows) / rows)));
}

// One large arbitrary path with many short edges. This isolates the scanline
// fill path from the rectangle/text workload in the main case.
int RunLargePathCase(int width, int height) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = width;
  config.height = height;
  config.headless = 1;
  config.raster_threads = 0;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::fprintf(stderr, "large path: failed to create context\n");
    return 1;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{8, 12, 22, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = static_cast<float>(width);
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = static_cast<float>(height);
  const wy_node canvas_node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  if (canvas == nullptr) {
    wy_context_destroy(ctx);
    return 1;
  }

  constexpr int kEdges = 360;
  const float center_x = static_cast<float>(width) * 0.5f;
  const float center_y = static_cast<float>(height) * 0.5f;
  const float outer = static_cast<float>(std::min(width, height)) * 0.46f;
  const float inner = outer * 0.68f;
  wy_canvas_begin_path(canvas);
  for (int index = 0; index < kEdges; ++index) {
    const float angle = static_cast<float>(index) * 6.28318530718f / static_cast<float>(kEdges);
    const float radius = (index % 2 == 0) ? outer : inner;
    const float x = center_x + std::cos(angle) * radius;
    const float y = center_y + std::sin(angle) * radius;
    if (index == 0) {
      wy_canvas_move_to(canvas, x, y);
    } else {
      wy_canvas_line_to(canvas, x, y);
    }
  }
  wy_canvas_close(canvas);
  wy_canvas_fill(canvas, wy_color{90, 170, 240, 255}, WY_FILL_NONZERO);
  wy_canvas_end(canvas);

  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    std::fprintf(stderr, "large path capture failed: %s\n", wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return 1;
  }
  wy_image_release(image);
  PrintStats("large_path", ctx);
  wy_frame_stats stats = {};
  wy_context_get_frame_stats(ctx, &stats);
  wy_context_destroy(ctx);
  if (stats.raster_us > kFirstFrameBudgetUs) {
    std::fprintf(stderr, "large path raster budget failed: raster_us=%u\n", stats.raster_us);
    return 1;
  }
  std::printf("{\"case\":\"large_path_budget\",\"raster_us\":%u,\"budget_us\":%u}\n",
              stats.raster_us, kFirstFrameBudgetUs);
  return 0;
}

struct RasterArtifact {
  int width = 0;
  int height = 0;
  int columns = 0;
  int rows = 0;
  wy_frame_stats first = {};
  wenyi_bench::Percentiles cached_wall_us;
  wenyi_bench::Percentiles cached_raster_us;
  bool pass = false;
};

void WriteArtifact(const RasterArtifact& artifact, const wenyi_bench::MachineInfo& machine,
                   const char* out_path, bool baseline_checked, double baseline_first_us,
                   double baseline_p99_us) {
  std::ostringstream out;
  out << "{\"harness\":\"wenyi_bench_raster\",\"schema\":1,"
      << "\"workload\":{\"name\":\"rect_grid_text\",\"width\":" << artifact.width
      << ",\"height\":" << artifact.height << ",\"columns\":" << artifact.columns
      << ",\"rows\":" << artifact.rows << ",\"samples\":" << kSamples
      << ",\"renderer\":\"software\"},"
      << "\"machine\":";
  wenyi_bench::WriteMachineJson(out, machine);
  out << ",\"first_raster_us\":" << artifact.first.raster_us
      << ",\"first_draw_calls\":" << artifact.first.draw_calls << ",\"cached_wall\":";
  wenyi_bench::WritePercentilesJson(out, artifact.cached_wall_us, "us");
  out << ",\"cached_raster\":";
  wenyi_bench::WritePercentilesJson(out, artifact.cached_raster_us, "us");
  out << ",\"cached_wall_p99_us\":" << artifact.cached_wall_us.p99
      << ",\"cached_raster_p99_us\":" << artifact.cached_raster_us.p99
      << ",\"budgets\":{\"first_raster_us\":" << kFirstFrameBudgetUs
      << ",\"cached_p99_us\":" << kCachedP99BudgetUs << ",\"draw_calls\":" << kMaxDrawCalls
      << ",\"max_regression_ratio\":" << kMaxRegression
      << ",\"baseline_checked\":" << (baseline_checked ? "true" : "false")
      << ",\"baseline_first_raster_us\":" << baseline_first_us
      << ",\"baseline_cached_p99_us\":" << baseline_p99_us << "},"
      << "\"pass\":" << (artifact.pass ? "true" : "false") << "}\n";
  const std::string text = out.str();
  std::printf("%s", text.c_str());
  if (!wenyi_bench::WriteTextFile(out_path, text)) {
    std::fprintf(stderr, "failed to write artifact %s\n", out_path);
  }
}

}  // namespace

int main(int argc, char** argv) {
  int width = 1920;
  int height = 1080;
  const char* out_path = nullptr;
  const char* baseline_path = nullptr;
  int positional = 0;
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--out") == 0 && index + 1 < argc) {
      out_path = argv[++index];
    } else if (std::strcmp(argv[index], "--baseline") == 0 && index + 1 < argc) {
      baseline_path = argv[++index];
    } else {
      const int value = std::atoi(argv[index]);
      if (value <= 0) {
        continue;
      }
      if (positional == 0) {
        width = value;
      } else if (positional == 1) {
        height = value;
      }
      ++positional;
    }
  }

  wy_config config = {};
  wy_config_init(&config);
  config.width = width;
  config.height = height;
  config.headless = 1;
  config.raster_threads = 0;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::fprintf(stderr, "failed to create context\n");
    return 1;
  }

  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{12, 18, 32, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = static_cast<float>(width);
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = static_cast<float>(height);
  const wy_node canvas_node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  if (canvas == nullptr) {
    wy_context_destroy(ctx);
    return 1;
  }

  const int rows = (height + 63) / 64;
  const int columns = ColumnsForDrawBudget(rows);
  const float cell_width = static_cast<float>(width) / static_cast<float>(columns);
  for (int row = 0; row < rows; ++row) {
    for (int column = 0; column < columns; ++column) {
      const float x = static_cast<float>(column) * cell_width + 4.0f;
      const float y = static_cast<float>(row) * 64.0f + 4.0f;
      wy_canvas_begin_path(canvas);
      wy_canvas_rect(canvas, wy_rect{x, y, cell_width - 8.0f, 56.0f}, 8.0f, 8.0f);
      wy_canvas_fill(canvas,
                     wy_color{static_cast<uint8_t>(30 + (column * 7) % 80),
                              static_cast<uint8_t>(90 + (row * 11) % 90),
                              static_cast<uint8_t>(140 + (column * 13) % 80), 255},
                     WY_FILL_NONZERO);
    }
  }

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 18.0f;
  text_style.color = wy_color{240, 245, 255, 255};
  static constexpr char kLabel[] = "wenyi tile raster benchmark";
  for (int row = 0; row < rows; ++row) {
    wy_canvas_draw_text(canvas, kLabel, sizeof(kLabel) - 1,
                        wy_point{12.0f, static_cast<float>(row) * 64.0f + 36.0f}, &text_style);
  }
  wy_canvas_end(canvas);

  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    std::fprintf(stderr, "capture failed: %s\n", wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return 1;
  }
  wy_image_release(image);
  PrintStats("first", ctx);
  wy_frame_stats first_frame = {};
  wy_context_get_frame_stats(ctx, &first_frame);

  std::vector<double> cached_wall_us;
  std::vector<double> cached_raster_us;
  cached_wall_us.reserve(kSamples);
  cached_raster_us.reserve(kSamples);
  for (int iteration = 0; iteration < kSamples; ++iteration) {
    const auto start = std::chrono::steady_clock::now();
    if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
      std::fprintf(stderr, "cached capture failed at iteration %d\n", iteration);
      wy_context_destroy(ctx);
      return 1;
    }
    wy_image_release(image);
    const auto end = std::chrono::steady_clock::now();
    cached_wall_us.push_back(std::chrono::duration<double, std::micro>(end - start).count());
    wy_frame_stats stats = {};
    wy_context_get_frame_stats(ctx, &stats);
    cached_raster_us.push_back(static_cast<double>(stats.raster_us));
  }
  RasterArtifact artifact;
  artifact.width = width;
  artifact.height = height;
  artifact.columns = columns;
  artifact.rows = rows;
  artifact.first = first_frame;
  artifact.cached_wall_us = wenyi_bench::Summarize(cached_wall_us);
  artifact.cached_raster_us = wenyi_bench::Summarize(cached_raster_us);
  std::printf(
      "{\"case\":\"budget\",\"first_raster_us\":%u,\"cached_wall_p50_us\":%.1f,"
      "\"cached_wall_p95_us\":%.1f,\"cached_wall_p99_us\":%.1f,\"cached_raster_p50_us\":%.1f,"
      "\"cached_raster_p95_us\":%.1f,\"cached_raster_p99_us\":%.1f,\"draw_calls\":%u}\n",
      first_frame.raster_us, artifact.cached_wall_us.p50, artifact.cached_wall_us.p95,
      artifact.cached_wall_us.p99, artifact.cached_raster_us.p50, artifact.cached_raster_us.p95,
      artifact.cached_raster_us.p99, first_frame.draw_calls);

  const std::string baseline = wenyi_bench::ReadTextFile(baseline_path);
  double baseline_first_us = 0.0;
  double baseline_p99_us = 0.0;
  const bool baseline_checked = !baseline.empty();
  const bool baseline_ok =
      wenyi_bench::CompareBaseline(baseline, "first_raster_us",
                                   static_cast<double>(first_frame.raster_us), kMaxRegression,
                                   &baseline_first_us) &&
      wenyi_bench::CompareBaseline(baseline, "cached_raster_p99_us", artifact.cached_raster_us.p99,
                                   kMaxRegression, &baseline_p99_us);
  const bool baseline_valid =
      baseline_path == nullptr || (baseline_first_us > 0.0 && baseline_p99_us > 0.0);
  if (baseline_path != nullptr && !baseline_valid) {
    std::fprintf(stderr, "baseline %s is unreadable or missing required keys\n", baseline_path);
  }
  artifact.pass = first_frame.raster_us <= kFirstFrameBudgetUs &&
                  artifact.cached_wall_us.p99 <= static_cast<double>(kCachedP99BudgetUs) &&
                  artifact.cached_raster_us.p99 <= static_cast<double>(kCachedP99BudgetUs) &&
                  first_frame.draw_calls <= kMaxDrawCalls && baseline_ok && baseline_valid;
  const wenyi_bench::MachineInfo machine = wenyi_bench::QueryMachine();
  WriteArtifact(artifact, machine, out_path, baseline_checked, baseline_first_us, baseline_p99_us);

  const int scaled_width = width * 3 / 2;
  const int scaled_height = height * 3 / 2;
  if (wy_context_resize(ctx, width, height, scaled_width, scaled_height, 1.5f) == WY_OK) {
    wy_context_commit(ctx, WY_COMMIT_FORCE);
    if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
      wy_image_release(image);
      PrintStats("resized", ctx);
    }
  }

  wy_context_destroy(ctx);
  if (!artifact.pass) {
    std::fprintf(stderr,
                 "raster budget failed: first_raster_us=%u p99_wall=%.1f p99_raster=%.1f "
                 "draw_calls=%u baseline_ok=%s\n",
                 first_frame.raster_us, artifact.cached_wall_us.p99, artifact.cached_raster_us.p99,
                 first_frame.draw_calls, baseline_ok ? "true" : "false");
    return 1;
  }
  return RunLargePathCase(width, height);
}
