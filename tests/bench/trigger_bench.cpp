// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Trigger attachment hot-path benchmark: create a Popup with an attached
// Button trigger and toggle it 10k times through the trigger activation path.
// Reports per-toggle p50/p95/p99/max/mean in microseconds and the steady-state
// allocation count using a counting global allocator.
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

constexpr int kToggles = 10000;
constexpr int kWarmupToggles = 100;
constexpr double kMaxP99Us = 5000.0;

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
    std::fprintf(stderr, "trigger benchmark context creation failed\n");
    return 1;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_style trigger_style = AbsStyle(40.0f, 40.0f, 120.0f, 32.0f);
  const wy_component trigger = CreateType(ctx, WY_TYPE_BUTTON, root, &trigger_style);
  const wy_component popup = CreateType(ctx, WY_TYPE_POPUP, root, nullptr);
  if (trigger == 0 || popup == 0 || wy_context_commit(ctx, WY_COMMIT_FORCE) == 0 ||
      wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, trigger) != WY_OK) {
    std::fprintf(stderr, "trigger benchmark setup failed\n");
    wy_context_destroy(ctx);
    return 1;
  }

  for (int index = 0; index < kWarmupToggles; ++index) {
    if (wy_component_invoke(ctx, trigger, WY_ACTION_ACTIVATE, nullptr, 0, nullptr) != WY_OK) {
      std::fprintf(stderr, "trigger benchmark warmup toggle failed\n");
      wy_context_destroy(ctx);
      return 1;
    }
  }

  std::vector<double> samples;
  samples.reserve(kToggles);
  for (int index = 0; index < kToggles; ++index) {
    const auto begin = std::chrono::steady_clock::now();
    if (wy_component_invoke(ctx, trigger, WY_ACTION_ACTIVATE, nullptr, 0, nullptr) != WY_OK) {
      std::fprintf(stderr, "trigger benchmark toggle failed\n");
      wy_context_destroy(ctx);
      return 1;
    }
    const auto end = std::chrono::steady_clock::now();
    samples.push_back(std::chrono::duration<double, std::micro>(end - begin).count());
  }
  const wenyi_bench::Percentiles timing = wenyi_bench::Summarize(samples);

  // Steady-state allocation pass without per-toggle timing or sample storage.
  const uint64_t allocations_before = g_allocations.load(std::memory_order_relaxed);
  for (int index = 0; index < kToggles; ++index) {
    if (wy_component_invoke(ctx, trigger, WY_ACTION_ACTIVATE, nullptr, 0, nullptr) != WY_OK) {
      std::fprintf(stderr, "trigger benchmark allocation toggle failed\n");
      wy_context_destroy(ctx);
      return 1;
    }
  }
  const uint64_t allocations_after = g_allocations.load(std::memory_order_relaxed);
  const uint64_t allocations = allocations_after - allocations_before;
  wy_context_destroy(ctx);

  const double allocations_per_toggle =
      static_cast<double>(allocations) / static_cast<double>(kToggles);
  const bool pass = std::isfinite(timing.p50) && std::isfinite(timing.p99) &&
                    timing.p99 <= kMaxP99Us && allocations == 0;

  const wenyi_bench::MachineInfo machine = wenyi_bench::QueryMachine();
  std::string artifact = "{\"harness\":\"wenyi_trigger_bench\",\"schema\":1,";
  artifact += "\"workload\":{\"toggles\":" + std::to_string(kToggles) +
              ",\"warmup_toggles\":" + std::to_string(kWarmupToggles) +
              ",\"overlay_type\":\"Popup\",\"trigger_type\":\"Button\"},";
  artifact += "\"machine\":";
  {
    std::ostringstream machine_json;
    wenyi_bench::WriteMachineJson(machine_json, machine);
    artifact += machine_json.str();
  }
  artifact += ",\"thresholds\":{\"p99_us_max\":" + std::to_string(kMaxP99Us) +
              ",\"steady_state_allocations_max\":0},";
  artifact += "\"measurement\":";
  {
    std::ostringstream timing_json;
    wenyi_bench::WritePercentilesJson(timing_json, timing, "us");
    artifact += timing_json.str();
  }
  artifact += ",\"allocation\":{\"toggle_iterations\":" + std::to_string(kToggles) +
              ",\"allocations\":" + std::to_string(allocations) +
              ",\"allocations_per_toggle\":" + std::to_string(allocations_per_toggle) + "},";
  artifact += "\"pass\":";
  artifact += pass ? "true" : "false";
  artifact += "}\n";

  std::printf("trigger toggle: p50=%.3f us p95=%.3f us p99=%.3f us max=%.3f us mean=%.3f us\n",
              timing.p50, timing.p95, timing.p99, timing.max, timing.mean);
  std::printf("steady-state allocations: %llu (%f/toggle)\n",
              static_cast<unsigned long long>(allocations), allocations_per_toggle);
  std::printf("%s", artifact.c_str());
  if (!wenyi_bench::WriteTextFile(out_path, artifact)) {
    std::fprintf(stderr, "failed to write artifact %s\n", out_path);
    return 1;
  }
  if (!pass) {
    std::fprintf(stderr, "trigger benchmark exceeded configured budget or allocated\n");
    return 1;
  }
  return 0;
}
