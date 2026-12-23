// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Fixed-time idle benchmark. A clean committed scene is exercised with
// wy_context_frame calls for fixed sample windows; idle calls must not commit a
// frame or allocate. Reported call-latency percentiles summarize per-window
// average latency (elapsed_us / calls for each 3 ms window), not individual
// call latencies. Process CPU time uses GetProcessTimes on Windows and
// std::clock as the portable fallback. Wakeup counters are not exposed by the
// public ABI, so the wakeup section carries an explicit unavailable marker.
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <new>
#include <sstream>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "perf_support.h"
#include "wenyi/wenyi.h"

namespace {

std::atomic<uint64_t> g_allocations{0};

constexpr int kSamples = 30;
constexpr int kWarmupSamples = 2;
constexpr double kSampleDurationMs = 3.0;
constexpr double kWarmupDurationMs = 1.0;
constexpr int kCallsPerCheck = 64;
constexpr double kMaxWindowAvgCallP99Us = 5.0;
// GetProcessTimes advances in scheduler clock ticks (~15.625 ms on Windows), so
// a short sample window can report a single tick. Keep the budget above one
// tick while still catching runaway idle CPU use.
constexpr double kMaxSampleCpuP99Us = 20000.0;

struct SampleSet {
  std::array<double, kSamples> window_avg_call_us{};
  std::array<double, kSamples> cpu_us{};
  std::array<uint64_t, kSamples> calls{};
  int count = 0;
};

bool ProcessCpuTimeUs(double* out) {
  if (out == nullptr) {
    return false;
  }
#if defined(_WIN32)
  FILETIME creation = {};
  FILETIME exit = {};
  FILETIME kernel = {};
  FILETIME user = {};
  if (!GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user)) {
    return false;
  }
  ULARGE_INTEGER kernel_time = {};
  ULARGE_INTEGER user_time = {};
  kernel_time.LowPart = kernel.dwLowDateTime;
  kernel_time.HighPart = kernel.dwHighDateTime;
  user_time.LowPart = user.dwLowDateTime;
  user_time.HighPart = user.dwHighDateTime;
  *out = static_cast<double>(kernel_time.QuadPart + user_time.QuadPart) / 10.0;
  return true;
#else
  const std::clock_t value = std::clock();
  if (value == static_cast<std::clock_t>(-1)) {
    return false;
  }
  *out = static_cast<double>(value) * 1000000.0 / static_cast<double>(CLOCKS_PER_SEC);
  return true;
#endif
}

bool RunFixedTimeWindow(wy_context* ctx, double duration_ms, uint64_t* calls_out,
                        double* elapsed_us_out) {
  using Clock = std::chrono::steady_clock;
  const auto begin = Clock::now();
  const auto deadline = begin + std::chrono::duration_cast<Clock::duration>(
                                    std::chrono::duration<double, std::milli>(duration_ms));
  uint64_t calls = 0;
  do {
    for (int index = 0; index < kCallsPerCheck; ++index) {
      if (wy_context_frame(ctx, 0.016) != WY_OK) {
        return false;
      }
      ++calls;
    }
  } while (Clock::now() < deadline);
  const auto end = Clock::now();
  if (calls_out != nullptr) {
    *calls_out = calls;
  }
  if (elapsed_us_out != nullptr) {
    *elapsed_us_out = std::chrono::duration<double, std::micro>(end - begin).count();
  }
  return true;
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

void operator delete(void* pointer) noexcept { std::free(pointer); }
void operator delete[](void* pointer) noexcept { std::free(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { std::free(pointer); }
void operator delete[](void* pointer, std::size_t) noexcept { std::free(pointer); }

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
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::fprintf(stderr, "idle benchmark context creation failed\n");
    return 1;
  }

  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.width.kind = WY_LENGTH_PX;
  box_style.width.value = 24.0f;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.height.value = 16.0f;
  if (wy_box_create(ctx, wy_context_root(ctx), &box_style) == 0 ||
      wy_context_commit(ctx, WY_COMMIT_FORCE) == 0) {
    std::fprintf(stderr, "idle benchmark setup failed\n");
    wy_context_destroy(ctx);
    return 1;
  }

  for (int index = 0; index < kWarmupSamples; ++index) {
    if (!RunFixedTimeWindow(ctx, kWarmupDurationMs, nullptr, nullptr)) {
      std::fprintf(stderr, "idle benchmark warmup failed\n");
      wy_context_destroy(ctx);
      return 1;
    }
  }

  wy_frame_stats frame_before = {};
  frame_before.struct_size = sizeof(frame_before);
  if (wy_context_get_frame_stats(ctx, &frame_before) != WY_OK) {
    std::fprintf(stderr, "idle benchmark frame stats failed\n");
    wy_context_destroy(ctx);
    return 1;
  }

  const uint64_t allocations_before = g_allocations.load(std::memory_order_relaxed);
  double cpu_before = 0.0;
  double cpu_after = 0.0;
  const bool cpu_before_ok = ProcessCpuTimeUs(&cpu_before);
  SampleSet samples;
  const auto measurement_begin = std::chrono::steady_clock::now();
  bool ok = true;
  for (int sample = 0; sample < kSamples && ok; ++sample) {
    double sample_cpu_before = 0.0;
    double sample_cpu_after = 0.0;
    const bool sample_cpu_before_ok = ProcessCpuTimeUs(&sample_cpu_before);
    uint64_t calls = 0;
    double elapsed_us = 0.0;
    ok = RunFixedTimeWindow(ctx, kSampleDurationMs, &calls, &elapsed_us);
    const bool sample_cpu_after_ok = ProcessCpuTimeUs(&sample_cpu_after);
    if (!ok || calls == 0 || !sample_cpu_before_ok || !sample_cpu_after_ok) {
      ok = false;
      break;
    }
    samples.calls[static_cast<size_t>(sample)] = calls;
    samples.window_avg_call_us[static_cast<size_t>(sample)] =
        elapsed_us / static_cast<double>(calls);
    samples.cpu_us[static_cast<size_t>(sample)] = sample_cpu_after - sample_cpu_before;
    samples.count = sample + 1;
  }
  const auto measurement_end = std::chrono::steady_clock::now();
  const bool cpu_after_ok = ProcessCpuTimeUs(&cpu_after);
  const uint64_t allocations_after = g_allocations.load(std::memory_order_relaxed);
  const uint64_t allocations = allocations_after - allocations_before;
  const bool process_cpu_available = cpu_before_ok && cpu_after_ok && ok;
  const double total_duration_us =
      std::chrono::duration<double, std::micro>(measurement_end - measurement_begin).count();
  double total_duration_ms = total_duration_us / 1000.0;

  wy_frame_stats frame_after = {};
  frame_after.struct_size = sizeof(frame_after);
  if (wy_context_get_frame_stats(ctx, &frame_after) != WY_OK) {
    ok = false;
  }
  const uint64_t committed_frames = frame_after.frame_index >= frame_before.frame_index
                                        ? frame_after.frame_index - frame_before.frame_index
                                        : 0;
  wy_context_destroy(ctx);

  uint64_t total_calls = 0;
  uint64_t min_calls = 0;
  uint64_t max_calls = 0;
  std::vector<double> window_avg_values;
  std::vector<double> cpu_values;
  if (ok && samples.count == kSamples) {
    window_avg_values.assign(samples.window_avg_call_us.begin(), samples.window_avg_call_us.end());
    cpu_values.assign(samples.cpu_us.begin(), samples.cpu_us.end());
    min_calls = samples.calls[0];
    max_calls = samples.calls[0];
    for (uint64_t calls : samples.calls) {
      total_calls += calls;
      min_calls = std::min(min_calls, calls);
      max_calls = std::max(max_calls, calls);
    }
  }
  const wenyi_bench::Percentiles window_avg_timing = wenyi_bench::Summarize(window_avg_values);
  const wenyi_bench::Percentiles cpu_timing = wenyi_bench::Summarize(cpu_values);
  const double total_cpu_us = process_cpu_available ? cpu_after - cpu_before : 0.0;
  const double per_call_cpu_us = process_cpu_available && total_calls > 0
                                     ? total_cpu_us / static_cast<double>(total_calls)
                                     : 0.0;
  const bool pass =
      ok && process_cpu_available && samples.count == kSamples && total_calls > 0 &&
      std::isfinite(window_avg_timing.p50) && std::isfinite(window_avg_timing.p95) &&
      std::isfinite(window_avg_timing.p99) && std::isfinite(cpu_timing.p50) &&
      std::isfinite(cpu_timing.p99) && window_avg_timing.p99 <= kMaxWindowAvgCallP99Us &&
      cpu_timing.p99 <= kMaxSampleCpuP99Us && allocations == 0 && committed_frames == 0;

  const wenyi_bench::MachineInfo machine = wenyi_bench::QueryMachine();
  std::string artifact = "{\"harness\":\"wenyi_idle_bench\",\"schema\":1,";
  artifact +=
      "\"workload\":{\"mode\":\"fixed-time-idle\",\"latency_metric\":\"window-average-call-"
      "latency\",\"sample_duration_ms\":" +
      std::to_string(kSampleDurationMs) + ",\"samples\":" + std::to_string(kSamples) +
      ",\"warmup_samples\":" + std::to_string(kWarmupSamples) +
      ",\"calls_per_check\":" + std::to_string(kCallsPerCheck) +
      ",\"calls\":" + std::to_string(total_calls) +
      ",\"calls_per_sample_min\":" + std::to_string(min_calls) +
      ",\"calls_per_sample_max\":" + std::to_string(max_calls) +
      ",\"duration_ms\":" + std::to_string(total_duration_ms) + "},";
  artifact +=
      "\"environment\":{\"renderer\":\"software\",\"headless\":true,\"width\":320,"
      "\"height\":200,\"timer\":\"std::chrono::steady_clock\"},";
  artifact +=
      "\"percentile_semantics\":\"elapsed_us_per_fixed_window_divided_by_calls_in_window;a sample "
      "is one 3 ms window average, not an individual call latency\",";
  artifact += "\"machine\":";
  {
    std::ostringstream machine_json;
    wenyi_bench::WriteMachineJson(machine_json, machine);
    artifact += machine_json.str();
  }
  artifact += ",\"wakeups\":{\"available\":false,\"reason\":\"platform-wait-not-instrumented\"},";
  artifact += "\"process_cpu\":{";
  if (process_cpu_available) {
    artifact += "\"available\":true,\"before_us\":" + std::to_string(cpu_before) +
                ",\"after_us\":" + std::to_string(cpu_after) +
                ",\"total_us\":" + std::to_string(total_cpu_us) +
                ",\"per_call_us\":" + std::to_string(per_call_cpu_us);
  } else {
    artifact += "\"available\":false,\"reason\":\"process-clock-unavailable\"";
  }
  artifact += "},";
  artifact += "\"committed_frames\":{\"before\":" + std::to_string(frame_before.frame_index) +
              ",\"after\":" + std::to_string(frame_after.frame_index) +
              ",\"delta\":" + std::to_string(committed_frames) + "},";
  artifact +=
      "\"thresholds\":{\"window_avg_call_p99_us_max\":" + std::to_string(kMaxWindowAvgCallP99Us) +
      ",\"sample_cpu_p99_us_max\":" + std::to_string(kMaxSampleCpuP99Us) +
      ",\"allocations_max\":0,\"committed_frames_max\":0},";
  artifact += "\"phases\":{\"window_avg_call\":{\"measurement\":";
  {
    std::ostringstream timing_json;
    wenyi_bench::WritePercentilesJson(timing_json, window_avg_timing, "us");
    artifact += timing_json.str();
  }
  artifact += "},\"sample_cpu\":{\"measurement\":";
  {
    std::ostringstream timing_json;
    wenyi_bench::WritePercentilesJson(timing_json, cpu_timing, "us");
    artifact += timing_json.str();
  }
  artifact += "}},";
  artifact += "\"allocation\":{\"iterations\":" + std::to_string(total_calls) +
              ",\"allocations\":" + std::to_string(allocations) + "},";
  artifact += "\"pass\":";
  artifact += pass ? "true" : "false";
  artifact += "}\n";

  std::printf(
      "idle window-avg call: p50=%.3f us p95=%.3f us p99=%.3f us max=%.3f us mean=%.3f us "
      "calls=%llu committed=%llu alloc=%llu\n",
      window_avg_timing.p50, window_avg_timing.p95, window_avg_timing.p99, window_avg_timing.max,
      window_avg_timing.mean, static_cast<unsigned long long>(total_calls),
      static_cast<unsigned long long>(committed_frames),
      static_cast<unsigned long long>(allocations));
  std::printf("idle sample cpu: p50=%.3f us p95=%.3f us p99=%.3f us max=%.3f us mean=%.3f us\n",
              cpu_timing.p50, cpu_timing.p95, cpu_timing.p99, cpu_timing.max, cpu_timing.mean);
  std::printf("%s", artifact.c_str());
  if (!wenyi_bench::WriteTextFile(out_path, artifact)) {
    std::fprintf(stderr, "failed to write artifact %s\n", out_path);
    return 1;
  }
  if (!pass) {
    std::fprintf(stderr, "idle benchmark failed idle/allocation/CPU criteria\n");
    return 1;
  }
  return 0;
}
