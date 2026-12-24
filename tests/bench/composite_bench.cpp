// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// FocusScope composite/roving-focus/selection benchmark: 1k focusable items,
// 10k arrow/Home/End/typeahead moves, 5k selection toggles and 1k item
// destroy/recycle operations. Reports per-operation latency distributions and
// allocation counts (moves and selection toggles are steady-state zero-alloc).
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <sstream>
#include <string>
#include <vector>

#include "perf_support.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace {

std::atomic<uint64_t> g_allocations{0};

constexpr int kItems = 1000;
constexpr int kMoveIterations = 10000;
constexpr int kSelectionIterations = 5000;
constexpr int kRecycleIterations = 1000;
constexpr int kMoveWarmup = kMoveIterations;
constexpr int kSelectionWarmup = 256;
constexpr double kMaxMoveP99Us = 5000.0;
constexpr double kMaxSelectionP99Us = 5000.0;
constexpr double kMaxRecycleP99Us = 5000.0;

wy_style ItemStyle() {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 96.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 24.0f;
  return style;
}

wy_component CreateItem(wy_context* ctx, wy_component scope, const wy_style* style, int index) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = scope;
  desc.style = style;
  wy_component item = 0;
  if (wy_component_create(ctx, &desc, &item) != WY_OK || item == 0) {
    return 0;
  }
  char label[32] = {};
  std::snprintf(label, sizeof(label), "Item %04d", index);
  wy_component_set_str(ctx, item, WY_PROP_LABEL, label, static_cast<uint32_t>(std::strlen(label)));
  wy_value key = wy_value_u64(100000u + static_cast<uint64_t>(index));
  wy_component_set(ctx, item, WY_PROP_COMPOSITE_ITEM_KEY, &key);
  return item;
}

void RunMoveIteration(wy_context* ctx, int index) {
  const int32_t keys[] = {WY_KEY_RIGHT, WY_KEY_LEFT, WY_KEY_HOME, WY_KEY_END, 'i'};
  wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, keys[static_cast<size_t>(index) % 5u], 0);
}

void RunSelectionIteration(wy_context* ctx, wy_component scope, int index) {
  wy_value args[2] = {wy_value_i64(index % 64), wy_value_i64(1)};
  wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, args, 2, nullptr);
}

}  // namespace

void* operator new(std::size_t size) {
  g_allocations.fetch_add(1, std::memory_order_relaxed);
  if (void* pointer = std::malloc(size == 0 ? 1 : size)) {
    return pointer;
  }
  throw std::bad_alloc();
}

void* operator new[](std::size_t size) { return ::operator new(size); }

WY_BENCH_NOINLINE void operator delete(void* pointer) noexcept { std::free(pointer); }
WY_BENCH_NOINLINE void operator delete[](void* pointer) noexcept { std::free(pointer); }
WY_BENCH_NOINLINE void operator delete(void* pointer, std::size_t) noexcept { std::free(pointer); }
WY_BENCH_NOINLINE void operator delete[](void* pointer, std::size_t) noexcept {
  std::free(pointer);
}

int main(int argc, char** argv) {
  const char* out_path = nullptr;
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--out") == 0 && index + 1 < argc) {
      out_path = argv[++index];
    }
  }
  wy_config config = {};
  wy_config_init(&config);
  config.width = 1280;
  config.height = 800;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::fprintf(stderr, "composite benchmark context creation failed\n");
    return 1;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component scope = [&]() {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.width.kind = WY_LENGTH_PX;
    style.width.value = 1200.0f;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = 760.0f;
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_FOCUS_SCOPE;
    desc.parent = root;
    desc.style = &style;
    wy_component component = 0;
    wy_component_create(ctx, &desc, &component);
    return component;
  }();
  if (scope == 0) {
    std::fprintf(stderr, "composite benchmark scope creation failed\n");
    wy_context_destroy(ctx);
    return 1;
  }
  const wy_style item_style = ItemStyle();
  wy_component items[kItems] = {};
  for (int index = 0; index < kItems; ++index) {
    items[static_cast<size_t>(index)] = CreateItem(ctx, scope, &item_style, index);
    if (items[static_cast<size_t>(index)] == 0) {
      std::fprintf(stderr, "composite benchmark item creation failed\n");
      wy_context_destroy(ctx);
      return 1;
    }
  }
  if (wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_ORIENTATION,
                           WY_COMPOSITE_ORIENTATION_HORIZONTAL) != WY_OK ||
      wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_LOOP, 1) != WY_OK ||
      wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_TYPEAHEAD, 1) != WY_OK ||
      wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_PAGE_STRIDE, 10) != WY_OK ||
      wy_component_invoke(ctx, items[0], WY_ACTION_FOCUS, nullptr, 0, nullptr) != WY_OK) {
    std::fprintf(stderr, "composite benchmark property setup failed\n");
    wy_context_destroy(ctx);
    return 1;
  }
  for (int index = 0; index < kMoveWarmup; ++index) {
    RunMoveIteration(ctx, index);
  }
  // Keep the retained input-event buffer capacity from warmup while resetting
  // the recorded sequence so the measured move pass is steady-state.
  wy_context_clear_events(ctx);

  std::vector<double> move_samples;
  move_samples.reserve(kMoveIterations);
  uint64_t move_allocations_before = g_allocations.load(std::memory_order_relaxed);
  for (int index = 0; index < kMoveIterations; ++index) {
    const auto begin = std::chrono::steady_clock::now();
    RunMoveIteration(ctx, index);
    const auto end = std::chrono::steady_clock::now();
    move_samples.push_back(std::chrono::duration<double, std::micro>(end - begin).count());
  }
  const uint64_t move_allocations =
      g_allocations.load(std::memory_order_relaxed) - move_allocations_before;
  const wenyi_bench::Percentiles move_timing = wenyi_bench::Summarize(move_samples);

  if (wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                           WY_COMPOSITE_SELECTION_MULTIPLE) != WY_OK ||
      wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr) != WY_OK) {
    std::fprintf(stderr, "composite benchmark selection setup failed\n");
    wy_context_destroy(ctx);
    return 1;
  }
  for (int index = 0; index < kSelectionWarmup; ++index) {
    RunSelectionIteration(ctx, scope, index);
  }
  wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr);

  std::vector<double> selection_samples;
  selection_samples.reserve(kSelectionIterations);
  uint64_t selection_allocations_before = g_allocations.load(std::memory_order_relaxed);
  for (int index = 0; index < kSelectionIterations; ++index) {
    const auto begin = std::chrono::steady_clock::now();
    RunSelectionIteration(ctx, scope, index);
    const auto end = std::chrono::steady_clock::now();
    selection_samples.push_back(std::chrono::duration<double, std::micro>(end - begin).count());
  }
  const uint64_t selection_allocations =
      g_allocations.load(std::memory_order_relaxed) - selection_allocations_before;
  const wenyi_bench::Percentiles selection_timing = wenyi_bench::Summarize(selection_samples);

  // Active/selection retention across item destroy/recycle.
  wy_component_invoke(ctx, scope, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr);
  wy_value select_first = wy_value_i64(0);
  wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, &select_first, 1, nullptr);
  std::vector<double> recycle_samples;
  recycle_samples.reserve(kRecycleIterations);
  uint64_t recycle_allocations_before = g_allocations.load(std::memory_order_relaxed);
  for (int index = 0; index < kRecycleIterations; ++index) {
    const int slot = index % kItems;
    const auto begin = std::chrono::steady_clock::now();
    const wy_component old_item = items[static_cast<size_t>(slot)];
    if (old_item != 0 && wy_component_destroy(ctx, old_item) != WY_OK) {
      std::fprintf(stderr, "composite benchmark recycle destroy failed\n");
      wy_context_destroy(ctx);
      return 1;
    }
    const wy_component replacement = CreateItem(ctx, scope, &item_style, slot);
    if (replacement == 0) {
      std::fprintf(stderr, "composite benchmark recycle create failed\n");
      wy_context_destroy(ctx);
      return 1;
    }
    items[static_cast<size_t>(slot)] = replacement;
    const auto end = std::chrono::steady_clock::now();
    recycle_samples.push_back(std::chrono::duration<double, std::micro>(end - begin).count());
  }
  const uint64_t recycle_allocations =
      g_allocations.load(std::memory_order_relaxed) - recycle_allocations_before;
  const wenyi_bench::Percentiles recycle_timing = wenyi_bench::Summarize(recycle_samples);
  wy_context_destroy(ctx);

  const bool pass =
      std::isfinite(move_timing.p50) && std::isfinite(move_timing.p99) &&
      std::isfinite(selection_timing.p50) && std::isfinite(selection_timing.p99) &&
      std::isfinite(recycle_timing.p50) && std::isfinite(recycle_timing.p99) &&
      move_timing.p99 <= kMaxMoveP99Us && selection_timing.p99 <= kMaxSelectionP99Us &&
      recycle_timing.p99 <= kMaxRecycleP99Us && move_allocations == 0 && selection_allocations == 0;

  const wenyi_bench::MachineInfo machine = wenyi_bench::QueryMachine();
  std::string artifact = "{\"harness\":\"wenyi_composite_bench\",\"schema\":1,";
  artifact += "\"workload\":{\"items\":" + std::to_string(kItems) +
              ",\"move_iterations\":" + std::to_string(kMoveIterations) +
              ",\"move_warmup\":" + std::to_string(kMoveWarmup) +
              ",\"selection_iterations\":" + std::to_string(kSelectionIterations) +
              ",\"selection_warmup\":" + std::to_string(kSelectionWarmup) +
              ",\"recycle_iterations\":" + std::to_string(kRecycleIterations) + "},";
  artifact += "\"machine\":";
  {
    std::ostringstream machine_json;
    wenyi_bench::WriteMachineJson(machine_json, machine);
    artifact += machine_json.str();
  }
  artifact += ",\"thresholds\":{\"move_p99_us_max\":" + std::to_string(kMaxMoveP99Us) +
              ",\"selection_p99_us_max\":" + std::to_string(kMaxSelectionP99Us) +
              ",\"recycle_p99_us_max\":" + std::to_string(kMaxRecycleP99Us) +
              ",\"move_allocations_max\":0,\"selection_allocations_max\":0},";
  artifact += "\"phases\":{";
  artifact += "\"moves\":{\"measurement\":";
  {
    std::ostringstream timing_json;
    wenyi_bench::WritePercentilesJson(timing_json, move_timing, "us");
    artifact += timing_json.str();
  }
  artifact += ",\"allocation\":{\"iterations\":" + std::to_string(kMoveIterations) +
              ",\"allocations\":" + std::to_string(move_allocations) + "}},";
  artifact += "\"selection\":{\"measurement\":";
  {
    std::ostringstream timing_json;
    wenyi_bench::WritePercentilesJson(timing_json, selection_timing, "us");
    artifact += timing_json.str();
  }
  artifact += ",\"allocation\":{\"iterations\":" + std::to_string(kSelectionIterations) +
              ",\"allocations\":" + std::to_string(selection_allocations) + "}},";
  artifact += "\"recycle\":{\"measurement\":";
  {
    std::ostringstream timing_json;
    wenyi_bench::WritePercentilesJson(timing_json, recycle_timing, "us");
    artifact += timing_json.str();
  }
  artifact += ",\"allocation\":{\"iterations\":" + std::to_string(kRecycleIterations) +
              ",\"allocations\":" + std::to_string(recycle_allocations) + "}}";
  artifact += "},\"allocation\":{\"move_iterations\":" + std::to_string(kMoveIterations) +
              ",\"move_allocations\":" + std::to_string(move_allocations) +
              ",\"selection_iterations\":" + std::to_string(kSelectionIterations) +
              ",\"selection_allocations\":" + std::to_string(selection_allocations) +
              ",\"recycle_iterations\":" + std::to_string(kRecycleIterations) +
              ",\"recycle_allocations\":" + std::to_string(recycle_allocations) + "},";
  artifact += "\"pass\":";
  artifact += pass ? "true" : "false";
  artifact += "}\n";

  std::printf(
      "composite moves: p50=%.3f us p95=%.3f us p99=%.3f us max=%.3f us mean=%.3f us "
      "alloc=%llu\n",
      move_timing.p50, move_timing.p95, move_timing.p99, move_timing.max, move_timing.mean,
      static_cast<unsigned long long>(move_allocations));
  std::printf(
      "composite selection: p50=%.3f us p95=%.3f us p99=%.3f us max=%.3f us mean=%.3f us "
      "alloc=%llu\n",
      selection_timing.p50, selection_timing.p95, selection_timing.p99, selection_timing.max,
      selection_timing.mean, static_cast<unsigned long long>(selection_allocations));
  std::printf(
      "composite recycle: p50=%.3f us p95=%.3f us p99=%.3f us max=%.3f us mean=%.3f us "
      "alloc=%llu\n",
      recycle_timing.p50, recycle_timing.p95, recycle_timing.p99, recycle_timing.max,
      recycle_timing.mean, static_cast<unsigned long long>(recycle_allocations));
  std::printf("%s", artifact.c_str());
  if (!wenyi_bench::WriteTextFile(out_path, artifact)) {
    std::fprintf(stderr, "failed to write artifact %s\n", out_path);
    return 1;
  }
  if (!pass) {
    std::fprintf(stderr, "composite benchmark exceeded configured budget or allocated\n");
    return 1;
  }
  return 0;
}
