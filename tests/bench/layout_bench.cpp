// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include "perf_support.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace {

constexpr int kSamples = 101;
constexpr int kWarmup = 10;
constexpr int kWidth = 1440;
constexpr int kHeight = 900;
constexpr double kMaxLayoutP50Ms = 3.0;
// A documentation page with hundreds of distinct wrapped text runs must still
// reflow inside one 60 Hz frame.
constexpr double kMaxTextReflowP50Ms = 16.0;

struct CaseResult {
  std::string name;
  int nodes = 0;
  wenyi_bench::Percentiles commit_ms;
  wenyi_bench::Percentiles layout_stage_us;
  wenyi_bench::Percentiles paint_stage_us;
};

CaseResult MeasureCase(const char* name, wy_context* ctx, int node_count) {
  CaseResult result;
  result.name = name;
  result.nodes = node_count;
  std::vector<double> commit_ms;
  std::vector<double> layout_us;
  std::vector<double> paint_us;
  commit_ms.reserve(kSamples);
  layout_us.reserve(kSamples);
  paint_us.reserve(kSamples);
  for (int iteration = 0; iteration < kWarmup + kSamples; ++iteration) {
    const auto begin = std::chrono::steady_clock::now();
    wy_context_commit(ctx, WY_COMMIT_FORCE);
    const auto end = std::chrono::steady_clock::now();
    if (iteration < kWarmup) {
      continue;
    }
    commit_ms.push_back(std::chrono::duration<double, std::milli>(end - begin).count());
    wy_frame_stats stats = {};
    wy_context_get_frame_stats(ctx, &stats);
    layout_us.push_back(static_cast<double>(stats.layout_us));
    paint_us.push_back(static_cast<double>(stats.paint_us));
  }
  result.commit_ms = wenyi_bench::Summarize(commit_ms);
  result.layout_stage_us = wenyi_bench::Summarize(layout_us);
  result.paint_stage_us = wenyi_bench::Summarize(paint_us);
  return result;
}

CaseResult RunFlat(int node_count) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = kWidth;
  config.height = kHeight;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return {};
  }
  const wy_node root = wy_context_root(ctx);
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 200.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 18.0f;
  for (int i = 0; i < node_count; ++i) {
    if (wy_box_create(ctx, root, &style) == 0) {
      wy_context_destroy(ctx);
      return {};
    }
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  CaseResult result = MeasureCase("flat_10k", ctx, node_count);
  wy_context_destroy(ctx);
  return result;
}

int BuildDeep(wy_context* ctx, wy_node parent, int depth, int width) {
  if (depth == 0) {
    return 0;
  }
  int created = 0;
  for (int i = 0; i < width; ++i) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.width.kind = WY_LENGTH_PX;
    style.width.value = 80.0f;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = 18.0f;
    const wy_node child = wy_box_create(ctx, parent, &style);
    if (child == 0) {
      return created;
    }
    ++created;
    if (depth > 1) {
      created += BuildDeep(ctx, child, depth - 1, width);
    }
  }
  return created;
}

CaseResult RunDeep(int depth, int branching) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = kWidth;
  config.height = kHeight;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return {};
  }
  const int created = BuildDeep(ctx, wy_context_root(ctx), depth, branching);
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  CaseResult result = MeasureCase("deep_4x10", ctx, created);
  wy_context_destroy(ctx);
  return result;
}

// Documentation-sized text working set. Every iteration forces a real reflow by
// toggling a spacer, so the layout pass must re-measure hundreds of distinct
// wrapped text runs. This guards the bounded text-layout cache: clearing it on
// overflow makes every item miss and turns one reflow into full re-shaping.
CaseResult RunTextReflow(int text_count) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = kWidth;
  config.height = kHeight;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return {};
  }
  const wy_node root = wy_context_root(ctx);
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.display = WY_DISPLAY_COLUMN;
  root_style.width.kind = WY_LENGTH_PERCENT;
  root_style.width.value = 100.0f;
  wy_node_set_style(ctx, root, &root_style);

  wy_style spacer_style = {};
  wy_style_init(&spacer_style, sizeof(spacer_style));
  spacer_style.width.kind = WY_LENGTH_PERCENT;
  spacer_style.width.value = 100.0f;
  spacer_style.height.kind = WY_LENGTH_PX;
  spacer_style.height.value = 0.0f;
  spacer_style.flex_shrink = 0.0f;
  const wy_node spacer = wy_box_create(ctx, root, &spacer_style);

  std::vector<std::string> texts;
  texts.reserve(static_cast<size_t>(text_count));
  for (int index = 0; index < text_count; ++index) {
    texts.push_back("Widget reference " + std::to_string(index) +
                    ": a wrapped documentation description that exercises text measurement, "
                    "line breaking and cache reuse across the whole page.");
    const std::string& text = texts.back();
    wy_text_style text_style = {};
    wy_text_style_init(&text_style);
    text_style.size = 13.0f;
    text_style.line_height = 19.0f;
    text_style.wrap = 1;
    const wy_node node =
        wy_text_create(ctx, root, text.data(), static_cast<uint32_t>(text.size()), &text_style);
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.display = WY_DISPLAY_BLOCK;
    style.width.kind = WY_LENGTH_PX;
    style.width.value = 960.0f;
    style.flex_shrink = 0.0f;
    wy_node_set_style(ctx, node, &style);
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);

  CaseResult result;
  result.name = "text_gallery_" + std::to_string(text_count);
  result.nodes = text_count + 2;
  std::vector<double> commit_ms;
  std::vector<double> layout_us;
  std::vector<double> paint_us;
  commit_ms.reserve(kSamples);
  layout_us.reserve(kSamples);
  paint_us.reserve(kSamples);
  for (int iteration = 0; iteration < kWarmup + kSamples; ++iteration) {
    spacer_style.height.value = (iteration % 2 == 0) ? 0.0f : 1.0f;
    wy_node_set_style(ctx, spacer, &spacer_style);
    const auto begin = std::chrono::steady_clock::now();
    wy_context_commit(ctx, WY_COMMIT_FORCE);
    const auto end = std::chrono::steady_clock::now();
    if (iteration < kWarmup) {
      continue;
    }
    commit_ms.push_back(std::chrono::duration<double, std::milli>(end - begin).count());
    wy_frame_stats stats = {};
    wy_context_get_frame_stats(ctx, &stats);
    layout_us.push_back(static_cast<double>(stats.layout_us));
    paint_us.push_back(static_cast<double>(stats.paint_us));
  }
  result.commit_ms = wenyi_bench::Summarize(commit_ms);
  result.layout_stage_us = wenyi_bench::Summarize(layout_us);
  result.paint_stage_us = wenyi_bench::Summarize(paint_us);
  wy_context_destroy(ctx);
  return result;
}

CaseResult RunPaintOnlyProgress(int bars) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = kWidth;
  config.height = kHeight;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return {};
  }
  const wy_node root = wy_context_root(ctx);
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.display = WY_DISPLAY_COLUMN;
  root_style.width.kind = WY_LENGTH_PERCENT;
  root_style.width.value = 100.0f;
  wy_node_set_style(ctx, root, &root_style);
  std::vector<wy_component> progress_bars;
  progress_bars.reserve(static_cast<size_t>(bars));
  for (int index = 0; index < bars; ++index) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.width.kind = WY_LENGTH_PX;
    style.width.value = 240.0f;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = 12.0f;
    style.flex_shrink = 0.0f;
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_PROGRESS_BAR;
    desc.parent = root;
    desc.style = &style;
    wy_component bar = 0;
    if (wy_component_create(ctx, &desc, &bar) != WY_OK || bar == 0) {
      wy_context_destroy(ctx);
      return {};
    }
    progress_bars.push_back(bar);
  }
  if (wy_context_commit(ctx, WY_COMMIT_FORCE) == 0) {
    wy_context_destroy(ctx);
    return {};
  }

  CaseResult result;
  result.name = "paint_only_progress_" + std::to_string(bars);
  result.nodes = bars * 2 + 1;
  std::vector<double> commit_ms;
  std::vector<double> layout_us;
  std::vector<double> paint_us;
  commit_ms.reserve(kSamples);
  layout_us.reserve(kSamples);
  paint_us.reserve(kSamples);
  for (int iteration = 0; iteration < kWarmup + kSamples; ++iteration) {
    const double value = iteration % 2 == 0 ? 0.75 : 0.25;
    for (wy_component bar : progress_bars) {
      wy_component_set_f64(ctx, bar, WY_PROP_PROGRESS, value);
    }
    const auto begin = std::chrono::steady_clock::now();
    wy_context_commit(ctx, WY_COMMIT_FORCE);
    const auto end = std::chrono::steady_clock::now();
    if (iteration < kWarmup) {
      continue;
    }
    commit_ms.push_back(std::chrono::duration<double, std::milli>(end - begin).count());
    wy_frame_stats stats = {};
    wy_context_get_frame_stats(ctx, &stats);
    layout_us.push_back(static_cast<double>(stats.layout_us));
    paint_us.push_back(static_cast<double>(stats.paint_us));
  }
  result.commit_ms = wenyi_bench::Summarize(commit_ms);
  result.layout_stage_us = wenyi_bench::Summarize(layout_us);
  result.paint_stage_us = wenyi_bench::Summarize(paint_us);
  wy_context_destroy(ctx);
  return result;
}

void PrintCase(const CaseResult& result) {
  std::printf("%s: nodes=%d commit p50=%.3f ms p95=%.3f ms p99=%.3f ms\n", result.name.c_str(),
              result.nodes, result.commit_ms.p50, result.commit_ms.p95, result.commit_ms.p99);
}

void WriteCase(std::ostream& out, const CaseResult& result) {
  out << "{\"name\":\"" << result.name << "\",\"nodes\":" << result.nodes << ",\"commit\":";
  wenyi_bench::WritePercentilesJson(out, result.commit_ms, "ms");
  out << ",\"layout_stage\":";
  wenyi_bench::WritePercentilesJson(out, result.layout_stage_us, "us");
  out << ",\"paint_stage\":";
  wenyi_bench::WritePercentilesJson(out, result.paint_stage_us, "us");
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

  const CaseResult flat = RunFlat(10000);
  if (flat.nodes == 0) {
    std::fprintf(stderr, "flat layout benchmark failed\n");
    return 1;
  }
  const CaseResult deep = RunDeep(4, 10);
  if (deep.nodes == 0) {
    std::fprintf(stderr, "deep layout benchmark failed\n");
    return 1;
  }
  const CaseResult text_reflow = RunTextReflow(400);
  if (text_reflow.nodes == 0) {
    std::fprintf(stderr, "text reflow benchmark failed\n");
    return 1;
  }
  const CaseResult progress = RunPaintOnlyProgress(200);
  if (progress.nodes == 0) {
    std::fprintf(stderr, "paint-only progress benchmark failed\n");
    return 1;
  }
  PrintCase(flat);
  PrintCase(deep);
  PrintCase(text_reflow);
  PrintCase(progress);

  const bool flat_pass = flat.commit_ms.p50 <= kMaxLayoutP50Ms;
  const bool deep_pass = deep.commit_ms.p50 <= kMaxLayoutP50Ms;
  const bool text_pass = text_reflow.commit_ms.p50 <= kMaxTextReflowP50Ms;
  const bool progress_pass = progress.commit_ms.p50 <= kMaxLayoutP50Ms;
  const wenyi_bench::MachineInfo machine = wenyi_bench::QueryMachine();
  std::string artifact = "{\"harness\":\"wenyi_layout_bench\",\"schema\":1,";
  artifact += "\"workload\":{\"width\":1440,\"height\":900,\"samples\":101,\"warmup\":10,";
  artifact += "\"commit_flags\":\"WY_COMMIT_FORCE\"},\"machine\":";
  {
    std::ostringstream machine_json;
    wenyi_bench::WriteMachineJson(machine_json, machine);
    artifact += machine_json.str();
  }
  artifact += ",\"budget_p50_ms\":3.0,\"text_reflow_budget_p50_ms\":";
  artifact += std::to_string(kMaxTextReflowP50Ms);
  artifact += ",\"cases\":[";
  {
    std::ostringstream cases;
    WriteCase(cases, flat);
    cases << ",";
    WriteCase(cases, deep);
    cases << ",";
    WriteCase(cases, text_reflow);
    cases << ",";
    WriteCase(cases, progress);
    artifact += cases.str();
  }
  artifact += "],\"pass\":";
  artifact += flat_pass && deep_pass && text_pass && progress_pass ? "true" : "false";
  artifact += "}\n";
  std::printf("%s", artifact.c_str());
  if (!wenyi_bench::WriteTextFile(out_path, artifact)) {
    std::fprintf(stderr, "failed to write artifact %s\n", out_path);
    return 1;
  }
  if (!flat_pass || !deep_pass || !text_pass || !progress_pass) {
    std::fprintf(stderr, "layout p50 exceeded %.1f ms (text reflow budget %.1f ms)\n",
                 kMaxLayoutP50Ms, kMaxTextReflowP50Ms);
    return 1;
  }
  return 0;
}
