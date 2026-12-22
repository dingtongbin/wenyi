// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Overlay mechanism hot-path benchmark: generic Popup open/close commit cycle,
// anchor reposition with placement cache invalidation, and the pure collision
// placement solver. Measurements are retained as JSON artifacts; thresholds are
// deliberately conservative frame-scale budgets, not hardware claims.
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include "core/overlay_placement.h"
#include "perf_support.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace {

constexpr int kSamples = 101;
constexpr int kWarmup = 10;
constexpr int kPlacementIterationsPerSample = 20000;
constexpr double kMaxOpenCloseP50Ms = 16.0;
constexpr double kMaxRepositionP50Ms = 12.0;
constexpr double kMaxPlacementBatchP50Ms = 5.0;

struct BenchResult {
  wenyi_bench::Percentiles open_close_ms;
  wenyi_bench::Percentiles reposition_ms;
  wenyi_bench::Percentiles placement_batch_ms;
  bool valid = false;
};

wy_style AbsStyle(float x, float y, float w, float h) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = x;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = y;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = w;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = h;
  return style;
}

wy_style BoxStyle(float w, float h) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = w;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = h;
  return style;
}

BenchResult RunOverlayBench() {
  BenchResult result;
  wy_config config = {};
  wy_config_init(&config);
  config.width = 1280;
  config.height = 800;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return result;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style anchor_style = AbsStyle(320.0f, 220.0f, 120.0f, 32.0f);
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = root;
  desc.style = &anchor_style;
  wy_component anchor = 0;
  if (wy_component_create(ctx, &desc, &anchor) != WY_OK) {
    wy_context_destroy(ctx);
    return result;
  }
  desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_POPUP;
  desc.parent = root;
  wy_component popup = 0;
  if (wy_component_create(ctx, &desc, &popup) != WY_OK) {
    wy_context_destroy(ctx);
    return result;
  }
  wy_style content_style = BoxStyle(200.0f, 96.0f);
  desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_CONTAINER;
  desc.parent = popup;
  desc.style = &content_style;
  wy_component content = 0;
  if (wy_component_create(ctx, &desc, &content) != WY_OK) {
    wy_context_destroy(ctx);
    return result;
  }
  wy_style child_style = BoxStyle(120.0f, 24.0f);
  desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = content;
  desc.style = &child_style;
  wy_component child = 0;
  if (wy_component_create(ctx, &desc, &child) != WY_OK) {
    wy_context_destroy(ctx);
    return result;
  }
  wy_component_set_handle(ctx, popup, WY_PROP_ANCHOR, anchor);
  wy_component_set_i64(ctx, popup, WY_PROP_PLACEMENT, WY_POPUP_PLACEMENT_BOTTOM_START);
  wy_component_set_f64(ctx, popup, WY_PROP_COLLISION_PADDING, 8.0);
  wy_component_set_f64(ctx, popup, WY_PROP_ARROW_SIZE, 8.0);
  wy_component_set_bool(ctx, popup, WY_PROP_OVERLAY_RTL, 1);
  wy_component_set_bool(ctx, popup, WY_PROP_MATCH_ANCHOR_WIDTH, 1);
  wy_component_set_bool(ctx, popup, WY_PROP_CLOSE_ON_ESCAPE, 1);
  wy_component_set_bool(ctx, popup, WY_PROP_CLOSE_ON_BACKDROP, 1);
  wy_component_invoke(ctx, anchor, WY_ACTION_FOCUS, nullptr, 0, nullptr);
  wy_component_invoke(ctx, popup, WY_ACTION_SHOW, nullptr, 0, nullptr);
  if (wy_context_commit(ctx, WY_COMMIT_FORCE) == 0) {
    wy_context_destroy(ctx);
    return result;
  }

  std::vector<double> open_close;
  std::vector<double> reposition;
  std::vector<double> placement_batch;
  open_close.reserve(kSamples);
  reposition.reserve(kSamples);
  placement_batch.reserve(kSamples);

  for (int iteration = 0; iteration < kWarmup + kSamples; ++iteration) {
    const auto close_begin = std::chrono::steady_clock::now();
    if (wy_component_invoke(ctx, popup, WY_ACTION_HIDE, nullptr, 0, nullptr) != WY_OK ||
        wy_context_commit(ctx, WY_COMMIT_FORCE) == 0 ||
        wy_component_invoke(ctx, popup, WY_ACTION_SHOW, nullptr, 0, nullptr) != WY_OK ||
        wy_context_commit(ctx, WY_COMMIT_FORCE) == 0) {
      wy_context_destroy(ctx);
      return result;
    }
    const auto close_end = std::chrono::steady_clock::now();
    if (iteration >= kWarmup) {
      open_close.push_back(
          std::chrono::duration<double, std::milli>(close_end - close_begin).count());
    }

    anchor_style.left.value = 320.0f + static_cast<float>((iteration % 17) * 4);
    const auto move_begin = std::chrono::steady_clock::now();
    if (wy_node_set_style(ctx, anchor, &anchor_style) != WY_OK ||
        wy_context_commit(ctx, WY_COMMIT_FORCE) == 0) {
      wy_context_destroy(ctx);
      return result;
    }
    const auto move_end = std::chrono::steady_clock::now();
    if (iteration >= kWarmup) {
      reposition.push_back(
          std::chrono::duration<double, std::milli>(move_end - move_begin).count());
    }

    wenyi::OverlayPlacementSpec spec;
    spec.viewport = wy_rect{0.0f, 0.0f, 1280.0f, 800.0f};
    spec.has_anchor = true;
    spec.anchor = wy_rect{anchor_style.left.value, anchor_style.top.value, 120.0f, 32.0f};
    spec.width = 120.0f;
    spec.height = 96.0f;
    spec.placement = WY_POPUP_PLACEMENT_BOTTOM_START;
    spec.collision_padding = 8.0f;
    spec.arrow_size = 8.0f;
    spec.rtl = true;
    spec.match_anchor_width = true;
    float accumulator = 0.0f;
    const auto solve_begin = std::chrono::steady_clock::now();
    for (int solve = 0; solve < kPlacementIterationsPerSample; ++solve) {
      spec.anchor.x = static_cast<float>((solve % 29) * 30);
      spec.anchor.y = static_cast<float>((solve % 13) * 40);
      const wenyi::OverlayPlacementSolution solution = wenyi::ComputeOverlayPlacement(spec);
      accumulator += solution.rect.x + solution.rect.y;
    }
    const auto solve_end = std::chrono::steady_clock::now();
    if (!std::isfinite(accumulator)) {
      wy_context_destroy(ctx);
      return result;
    }
    if (iteration >= kWarmup) {
      placement_batch.push_back(
          std::chrono::duration<double, std::milli>(solve_end - solve_begin).count());
    }
  }

  wy_component_invoke(ctx, popup, WY_ACTION_HIDE, nullptr, 0, nullptr);
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_context_destroy(ctx);
  result.open_close_ms = wenyi_bench::Summarize(open_close);
  result.reposition_ms = wenyi_bench::Summarize(reposition);
  result.placement_batch_ms = wenyi_bench::Summarize(placement_batch);
  result.valid = true;
  return result;
}

void WriteCase(std::ostream& out, const char* name, const wenyi_bench::Percentiles& values) {
  out << "{\"name\":\"" << name << "\",\"measurement\":";
  wenyi_bench::WritePercentilesJson(out, values, "ms");
  out << "}";
}

}  // namespace

int main(int argc, char** argv) {
  const char* out_path = nullptr;
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--out") == 0 && index + 1 < argc) {
      out_path = argv[++index];
    }
  }
  const BenchResult result = RunOverlayBench();
  if (!result.valid) {
    std::fprintf(stderr, "overlay benchmark setup failed\n");
    return 1;
  }
  std::printf("open_close: p50=%.3f ms p99=%.3f ms\n", result.open_close_ms.p50,
              result.open_close_ms.p99);
  std::printf("reposition: p50=%.3f ms p99=%.3f ms\n", result.reposition_ms.p50,
              result.reposition_ms.p99);
  std::printf("placement_batch(%d): p50=%.3f ms p99=%.3f ms\n", kPlacementIterationsPerSample,
              result.placement_batch_ms.p50, result.placement_batch_ms.p99);

  const bool pass = result.open_close_ms.p50 <= kMaxOpenCloseP50Ms &&
                    result.reposition_ms.p50 <= kMaxRepositionP50Ms &&
                    result.placement_batch_ms.p50 <= kMaxPlacementBatchP50Ms;
  const wenyi_bench::MachineInfo machine = wenyi_bench::QueryMachine();
  std::string artifact = "{\"harness\":\"wenyi_overlay_bench\",\"schema\":1,";
  artifact += "\"workload\":{\"width\":1280,\"height\":800,\"samples\":101,\"warmup\":10,";
  artifact += "\"placement_iterations_per_sample\":20000},";
  artifact += "\"machine\":";
  {
    std::ostringstream machine_json;
    wenyi_bench::WriteMachineJson(machine_json, machine);
    artifact += machine_json.str();
  }
  artifact += ",\"budgets_p50_ms\":{\"open_close\":";
  artifact += std::to_string(kMaxOpenCloseP50Ms);
  artifact += ",\"reposition\":";
  artifact += std::to_string(kMaxRepositionP50Ms);
  artifact += ",\"placement_batch\":";
  artifact += std::to_string(kMaxPlacementBatchP50Ms);
  artifact += "},\"cases\":[";
  {
    std::ostringstream cases;
    WriteCase(cases, "open_close", result.open_close_ms);
    cases << ",";
    WriteCase(cases, "anchor_reposition", result.reposition_ms);
    cases << ",";
    WriteCase(cases, "placement_solve_x20000", result.placement_batch_ms);
    artifact += cases.str();
  }
  artifact += "],\"pass\":";
  artifact += pass ? "true" : "false";
  artifact += "}\n";
  std::printf("%s", artifact.c_str());
  if (!wenyi_bench::WriteTextFile(out_path, artifact)) {
    std::fprintf(stderr, "failed to write artifact %s\n", out_path);
    return 1;
  }
  if (!pass) {
    std::fprintf(stderr, "overlay benchmark p50 exceeded configured budget\n");
    return 1;
  }
  return 0;
}
