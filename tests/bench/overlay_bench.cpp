// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Overlay mechanism hot-path benchmark: generic Popup open/close commit cycle,
// anchor reposition with placement cache invalidation, the pure collision
// placement solver, a 32-layer stack routing/query path, and match-anchor-width
// reflow. Measurements are retained as JSON artifacts; thresholds are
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
constexpr int kLayerStackSize = 32;
constexpr int kLayerOperationsPerSample = 100;
constexpr double kMaxOpenCloseP50Ms = 16.0;
constexpr double kMaxOpenCloseP99Ms = 32.0;
constexpr double kMaxRepositionP50Ms = 12.0;
constexpr double kMaxRepositionP99Ms = 24.0;
constexpr double kMaxPlacementBatchP50Ms = 5.0;
constexpr double kMaxPlacementBatchP99Ms = 10.0;
constexpr double kMaxLayerStackP50Ms = 8.0;
constexpr double kMaxLayerStackP99Ms = 16.0;
constexpr double kMaxMatchWidthP50Ms = 12.0;
constexpr double kMaxMatchWidthP99Ms = 24.0;

struct BenchResult {
  wenyi_bench::Percentiles open_close_ms;
  wenyi_bench::Percentiles reposition_ms;
  wenyi_bench::Percentiles placement_batch_ms;
  wenyi_bench::Percentiles layer_stack_ms;
  wenyi_bench::Percentiles match_width_ms;
  bool valid = false;
};

struct BenchVetoState {
  int requests = 0;
};

int32_t WY_CALL VetoDismissRequested(void* user, const wy_component_event* event) {
  auto* state = static_cast<BenchVetoState*>(user);
  if (state == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  if (event->event_id == WY_EVENT_DISMISS_REQUESTED) {
    ++state->requests;
    return WY_EVENT_STOP;
  }
  return WY_EVENT_CONTINUE;
}

int32_t WY_CALL CaptureLayerQuery(void* user, const wy_query_item* item) {
  auto* out = static_cast<wy_overlay_layer*>(user);
  if (out == nullptr || item == nullptr || item->data == nullptr ||
      item->data_size < sizeof(wy_overlay_layer)) {
    return WY_QUERY_STOP;
  }
  *out = *static_cast<const wy_overlay_layer*>(item->data);
  return WY_QUERY_STOP;
}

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

wy_component CreateType(wy_context* ctx, uint32_t type, wy_component parent,
                        const wy_style* style) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = type;
  desc.parent = parent;
  desc.style = style;
  wy_component component = 0;
  if (wy_component_create(ctx, &desc, &component) != WY_OK) {
    return 0;
  }
  return component;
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
  const wy_component anchor = CreateType(ctx, WY_TYPE_BUTTON, root, &anchor_style);
  const wy_component popup = CreateType(ctx, WY_TYPE_POPUP, root, nullptr);
  wy_style content_style = BoxStyle(200.0f, 96.0f);
  const wy_component content = CreateType(ctx, WY_TYPE_CONTAINER, popup, &content_style);
  wy_style child_style = BoxStyle(120.0f, 24.0f);
  const wy_component child = CreateType(ctx, WY_TYPE_BUTTON, content, &child_style);
  if (anchor == 0 || popup == 0 || content == 0 || child == 0) {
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

  // 32-layer stack: repeated topmost Escape veto routing plus layer query.
  {
    wy_context* stack_ctx = wy_context_create(&config);
    if (stack_ctx == nullptr) {
      return result;
    }
    const wy_component stack_root = wy_context_root(stack_ctx);
    wy_component top_popup = 0;
    const wy_style small_content = BoxStyle(80.0f, 30.0f);
    for (int index = 0; index < kLayerStackSize; ++index) {
      const wy_component layer_popup = CreateType(stack_ctx, WY_TYPE_POPUP, stack_root, nullptr);
      if (layer_popup == 0 ||
          CreateType(stack_ctx, WY_TYPE_CONTAINER, layer_popup, &small_content) == 0) {
        wy_context_destroy(stack_ctx);
        return result;
      }
      wy_component_set_i64(stack_ctx, layer_popup, WY_PROP_OVERLAY_Z, 100 + index);
      wy_component_set_bool(stack_ctx, layer_popup, WY_PROP_CLOSE_ON_ESCAPE, 1);
      wy_component_invoke(stack_ctx, layer_popup, WY_ACTION_SHOW, nullptr, 0, nullptr);
      top_popup = layer_popup;
    }
    if (wy_context_commit(stack_ctx, WY_COMMIT_FORCE) == 0) {
      wy_context_destroy(stack_ctx);
      return result;
    }
    BenchVetoState veto;
    wy_subscription veto_sub = 0;
    if (wy_component_subscribe(stack_ctx, top_popup, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE),
                               0, VetoDismissRequested, &veto, &veto_sub) != WY_OK) {
      wy_context_destroy(stack_ctx);
      return result;
    }
    std::vector<double> layer_stack;
    layer_stack.reserve(kSamples);
    for (int iteration = 0; iteration < kWarmup + kSamples; ++iteration) {
      const int requests_before = veto.requests;
      const auto begin = std::chrono::steady_clock::now();
      for (int op = 0; op < kLayerOperationsPerSample; ++op) {
        if (wy_context_inject_key(stack_ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0) != WY_OK) {
          wy_context_destroy(stack_ctx);
          return result;
        }
        wy_overlay_layer layer = {};
        if (wy_component_query(stack_ctx, top_popup, WY_QUERY_OVERLAY_LAYER, nullptr, 0,
                               CaptureLayerQuery, &layer) != WY_OK ||
            (layer.flags & WY_OVERLAY_LAYER_FLAG_TOPMOST) == 0 || layer.rank != 31) {
          wy_context_destroy(stack_ctx);
          return result;
        }
      }
      const auto end = std::chrono::steady_clock::now();
      if (veto.requests != requests_before + kLayerOperationsPerSample) {
        wy_context_destroy(stack_ctx);
        return result;
      }
      wy_context_clear_events(stack_ctx);
      if (iteration >= kWarmup) {
        layer_stack.push_back(std::chrono::duration<double, std::milli>(end - begin).count());
      }
    }
    wy_component_unsubscribe(stack_ctx, veto_sub);
    wy_context_destroy(stack_ctx);
    result.layer_stack_ms = wenyi_bench::Summarize(layer_stack);
  }

  // Match-anchor-width reflow: toggle anchor width and commit each sample.
  {
    wy_context* reflow_ctx = wy_context_create(&config);
    if (reflow_ctx == nullptr) {
      return result;
    }
    const wy_component reflow_root = wy_context_root(reflow_ctx);
    wy_style reflow_anchor_style = AbsStyle(240.0f, 180.0f, 120.0f, 32.0f);
    const wy_component reflow_anchor =
        CreateType(reflow_ctx, WY_TYPE_BUTTON, reflow_root, &reflow_anchor_style);
    const wy_component reflow_popup = CreateType(reflow_ctx, WY_TYPE_POPUP, reflow_root, nullptr);
    wy_style reflow_content = BoxStyle(100.0f, 60.0f);
    const wy_component reflow_content_node =
        CreateType(reflow_ctx, WY_TYPE_CONTAINER, reflow_popup, &reflow_content);
    if (reflow_anchor == 0 || reflow_popup == 0 || reflow_content_node == 0) {
      wy_context_destroy(reflow_ctx);
      return result;
    }
    wy_component_set_handle(reflow_ctx, reflow_popup, WY_PROP_ANCHOR, reflow_anchor);
    wy_component_set_bool(reflow_ctx, reflow_popup, WY_PROP_MATCH_ANCHOR_WIDTH, 1);
    wy_component_invoke(reflow_ctx, reflow_popup, WY_ACTION_SHOW, nullptr, 0, nullptr);
    if (wy_context_commit(reflow_ctx, WY_COMMIT_FORCE) == 0) {
      wy_context_destroy(reflow_ctx);
      return result;
    }
    std::vector<double> match_width;
    match_width.reserve(kSamples);
    for (int iteration = 0; iteration < kWarmup + kSamples; ++iteration) {
      reflow_anchor_style.width.value = (iteration % 2 == 0) ? 120.0f : 150.0f;
      const auto begin = std::chrono::steady_clock::now();
      if (wy_node_set_style(reflow_ctx, reflow_anchor, &reflow_anchor_style) != WY_OK ||
          wy_context_commit(reflow_ctx, WY_COMMIT_FORCE) == 0) {
        wy_context_destroy(reflow_ctx);
        return result;
      }
      const auto end = std::chrono::steady_clock::now();
      if (iteration >= kWarmup) {
        match_width.push_back(std::chrono::duration<double, std::milli>(end - begin).count());
      }
    }
    wy_context_destroy(reflow_ctx);
    result.match_width_ms = wenyi_bench::Summarize(match_width);
  }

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
  std::printf("layer_stack(%d): p50=%.3f ms p99=%.3f ms\n", kLayerStackSize,
              result.layer_stack_ms.p50, result.layer_stack_ms.p99);
  std::printf("match_width_reflow: p50=%.3f ms p99=%.3f ms\n", result.match_width_ms.p50,
              result.match_width_ms.p99);

  const bool pass = result.open_close_ms.p50 <= kMaxOpenCloseP50Ms &&
                    result.open_close_ms.p99 <= kMaxOpenCloseP99Ms &&
                    result.reposition_ms.p50 <= kMaxRepositionP50Ms &&
                    result.reposition_ms.p99 <= kMaxRepositionP99Ms &&
                    result.placement_batch_ms.p50 <= kMaxPlacementBatchP50Ms &&
                    result.placement_batch_ms.p99 <= kMaxPlacementBatchP99Ms &&
                    result.layer_stack_ms.p50 <= kMaxLayerStackP50Ms &&
                    result.layer_stack_ms.p99 <= kMaxLayerStackP99Ms &&
                    result.match_width_ms.p50 <= kMaxMatchWidthP50Ms &&
                    result.match_width_ms.p99 <= kMaxMatchWidthP99Ms;
  const wenyi_bench::MachineInfo machine = wenyi_bench::QueryMachine();
  std::string artifact = "{\"harness\":\"wenyi_overlay_bench\",\"schema\":1,";
  artifact += "\"workload\":{\"width\":1280,\"height\":800,\"samples\":101,\"warmup\":10,";
  artifact += "\"placement_iterations_per_sample\":20000,\"layer_stack_size\":32,";
  artifact += "\"layer_ops_per_sample\":100},";
  artifact += "\"machine\":";
  {
    std::ostringstream machine_json;
    wenyi_bench::WriteMachineJson(machine_json, machine);
    artifact += machine_json.str();
  }
  artifact += ",\"budgets\":{\"open_close\":{\"p50_ms\":";
  artifact += std::to_string(kMaxOpenCloseP50Ms);
  artifact += ",\"p99_ms\":";
  artifact += std::to_string(kMaxOpenCloseP99Ms);
  artifact += "},\"reposition\":{\"p50_ms\":";
  artifact += std::to_string(kMaxRepositionP50Ms);
  artifact += ",\"p99_ms\":";
  artifact += std::to_string(kMaxRepositionP99Ms);
  artifact += "},\"placement_batch\":{\"p50_ms\":";
  artifact += std::to_string(kMaxPlacementBatchP50Ms);
  artifact += ",\"p99_ms\":";
  artifact += std::to_string(kMaxPlacementBatchP99Ms);
  artifact += "},\"layer_stack\":{\"p50_ms\":";
  artifact += std::to_string(kMaxLayerStackP50Ms);
  artifact += ",\"p99_ms\":";
  artifact += std::to_string(kMaxLayerStackP99Ms);
  artifact += "},\"match_width_reflow\":{\"p50_ms\":";
  artifact += std::to_string(kMaxMatchWidthP50Ms);
  artifact += ",\"p99_ms\":";
  artifact += std::to_string(kMaxMatchWidthP99Ms);
  artifact += "}},\"cases\":[";
  {
    std::ostringstream cases;
    WriteCase(cases, "open_close", result.open_close_ms);
    cases << ",";
    WriteCase(cases, "anchor_reposition", result.reposition_ms);
    cases << ",";
    WriteCase(cases, "placement_solve_x20000", result.placement_batch_ms);
    cases << ",";
    WriteCase(cases, "layer_stack_32_veto_query_x100", result.layer_stack_ms);
    cases << ",";
    WriteCase(cases, "match_width_reflow", result.match_width_ms);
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
    std::fprintf(stderr, "overlay benchmark p50/p99 exceeded configured budget\n");
    return 1;
  }
  return 0;
}
