// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Generic presence lifecycle and idle frame fast-path benchmark: 10k full
// ENTERING/EXITING cycles on a component plus 100k idle wy_context_frame calls.
// Steady-state action/advance/frame paths must not allocate, and idle frames
// must not commit a frame.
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

constexpr int kPresenceCycles = 10000;
constexpr int kPresenceWarmup = 512;
constexpr int kIdleFrames = 100000;
constexpr double kMaxPresenceCycleP99Us = 5000.0;
constexpr double kMaxIdleFrameP99Us = 5.0;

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
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_NULL;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::fprintf(stderr, "presence benchmark context creation failed\n");
    return 1;
  }
  const wy_component root = wy_context_root(ctx);
  wy_component button = 0;
  {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.width.kind = WY_LENGTH_PX;
    style.width.value = 96.0f;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = 24.0f;
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_BUTTON;
    desc.parent = root;
    desc.style = &style;
    if (wy_component_create(ctx, &desc, &button) != WY_OK || button == 0) {
      std::fprintf(stderr, "presence benchmark component creation failed\n");
      wy_context_destroy(ctx);
      return 1;
    }
  }
  if (wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_ENTER_MS, 1) != WY_OK ||
      wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_EXIT_MS, 1) != WY_OK ||
      wy_context_commit(ctx, WY_COMMIT_FORCE) == 0) {
    std::fprintf(stderr, "presence benchmark setup failed\n");
    wy_context_destroy(ctx);
    return 1;
  }

  auto run_cycle = [&]() -> bool {
    if (wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr) != WY_OK) {
      return false;
    }
    if (wy_context_frame(ctx, 0.002) != WY_OK) {
      return false;
    }
    if (wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr) != WY_OK) {
      return false;
    }
    return wy_context_frame(ctx, 0.002) == WY_OK;
  };

  for (int index = 0; index < kPresenceWarmup; ++index) {
    if (!run_cycle()) {
      std::fprintf(stderr, "presence benchmark warmup failed\n");
      wy_context_destroy(ctx);
      return 1;
    }
  }

  std::vector<double> cycle_samples;
  cycle_samples.reserve(kPresenceCycles);
  const uint64_t cycle_allocations_before = g_allocations.load(std::memory_order_relaxed);
  for (int index = 0; index < kPresenceCycles; ++index) {
    const auto begin = std::chrono::steady_clock::now();
    const bool ok = run_cycle();
    const auto end = std::chrono::steady_clock::now();
    if (!ok) {
      std::fprintf(stderr, "presence benchmark cycle failed\n");
      wy_context_destroy(ctx);
      return 1;
    }
    cycle_samples.push_back(std::chrono::duration<double, std::micro>(end - begin).count());
  }
  const uint64_t cycle_allocations =
      g_allocations.load(std::memory_order_relaxed) - cycle_allocations_before;
  const wenyi_bench::Percentiles cycle_timing = wenyi_bench::Summarize(cycle_samples);

  // Leave the component stable and clean before measuring idle frames.
  if (wy_context_commit(ctx, WY_COMMIT_FORCE) == 0) {
    std::fprintf(stderr, "presence benchmark idle setup failed\n");
    wy_context_destroy(ctx);
    return 1;
  }
  std::vector<double> idle_samples;
  idle_samples.reserve(kIdleFrames);
  const uint64_t idle_allocations_before = g_allocations.load(std::memory_order_relaxed);
  for (int index = 0; index < kIdleFrames; ++index) {
    const auto begin = std::chrono::steady_clock::now();
    const wy_status status = wy_context_frame(ctx, 0.016);
    const auto end = std::chrono::steady_clock::now();
    if (status != WY_OK) {
      std::fprintf(stderr, "presence benchmark idle frame failed\n");
      wy_context_destroy(ctx);
      return 1;
    }
    idle_samples.push_back(std::chrono::duration<double, std::micro>(end - begin).count());
  }
  const uint64_t idle_allocations =
      g_allocations.load(std::memory_order_relaxed) - idle_allocations_before;
  const wenyi_bench::Percentiles idle_timing = wenyi_bench::Summarize(idle_samples);
  wy_context_destroy(ctx);

  const bool pass = std::isfinite(cycle_timing.p50) && std::isfinite(cycle_timing.p99) &&
                    std::isfinite(idle_timing.p50) && std::isfinite(idle_timing.p99) &&
                    cycle_timing.p99 <= kMaxPresenceCycleP99Us &&
                    idle_timing.p99 <= kMaxIdleFrameP99Us && cycle_allocations == 0 &&
                    idle_allocations == 0;

  const wenyi_bench::MachineInfo machine = wenyi_bench::QueryMachine();
  std::string artifact = "{\"harness\":\"wenyi_presence_bench\",\"schema\":1,";
  artifact += "\"workload\":{\"presence_cycles\":" + std::to_string(kPresenceCycles) +
              ",\"presence_warmup\":" + std::to_string(kPresenceWarmup) +
              ",\"idle_frames\":" + std::to_string(kIdleFrames) + "},";
  artifact += "\"machine\":";
  {
    std::ostringstream machine_json;
    wenyi_bench::WriteMachineJson(machine_json, machine);
    artifact += machine_json.str();
  }
  artifact +=
      ",\"thresholds\":{\"presence_cycle_p99_us_max\":" + std::to_string(kMaxPresenceCycleP99Us) +
      ",\"idle_frame_p99_us_max\":" + std::to_string(kMaxIdleFrameP99Us) +
      ",\"presence_allocations_max\":0,\"idle_allocations_max\":0},";
  artifact += "\"phases\":{";
  artifact += "\"presence_cycles\":{\"measurement\":";
  {
    std::ostringstream timing_json;
    wenyi_bench::WritePercentilesJson(timing_json, cycle_timing, "us");
    artifact += timing_json.str();
  }
  artifact += ",\"allocation\":{\"iterations\":" + std::to_string(kPresenceCycles) +
              ",\"allocations\":" + std::to_string(cycle_allocations) + "}},";
  artifact += "\"idle_frames\":{\"measurement\":";
  {
    std::ostringstream timing_json;
    wenyi_bench::WritePercentilesJson(timing_json, idle_timing, "us");
    artifact += timing_json.str();
  }
  artifact += ",\"allocation\":{\"iterations\":" + std::to_string(kIdleFrames) +
              ",\"allocations\":" + std::to_string(idle_allocations) + "}}";
  artifact += "},\"allocation\":{\"presence_iterations\":" + std::to_string(kPresenceCycles) +
              ",\"presence_allocations\":" + std::to_string(cycle_allocations) +
              ",\"idle_iterations\":" + std::to_string(kIdleFrames) +
              ",\"idle_allocations\":" + std::to_string(idle_allocations) + "},";
  artifact += "\"pass\":";
  artifact += pass ? "true" : "false";
  artifact += "}\n";

  std::printf(
      "presence cycles: p50=%.3f us p95=%.3f us p99=%.3f us max=%.3f us mean=%.3f us alloc=%llu\n",
      cycle_timing.p50, cycle_timing.p95, cycle_timing.p99, cycle_timing.max, cycle_timing.mean,
      static_cast<unsigned long long>(cycle_allocations));
  std::printf(
      "idle frames: p50=%.3f us p95=%.3f us p99=%.3f us max=%.3f us mean=%.3f us alloc=%llu\n",
      idle_timing.p50, idle_timing.p95, idle_timing.p99, idle_timing.max, idle_timing.mean,
      static_cast<unsigned long long>(idle_allocations));
  std::printf("%s", artifact.c_str());
  if (!wenyi_bench::WriteTextFile(out_path, artifact)) {
    std::fprintf(stderr, "failed to write artifact %s\n", out_path);
    return 1;
  }
  if (!pass) {
    std::fprintf(stderr, "presence benchmark exceeded configured budget or allocated\n");
    return 1;
  }
  return 0;
}
