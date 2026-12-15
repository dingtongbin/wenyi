// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Disabled-debug overhead measurement (DBG-011 evidence). The benchmark runs
// representative core/runtime hot paths with debug tracking disabled and
// active, and measures the exact disabled hook path with a counting allocator.
//
// Methodology: each mode gets its own identically constructed headless rig.
// Both rigs are warmed up before timing, then measured in alternating balanced
// order (AB/BA) with a sample count large enough to span scheduler noise. The
// reported per-op value is the median of per-batch samples, not the minimum of
// a single tiny batch, so transient host load does not flip the disabled/active
// ratio. Thresholds are unchanged.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <new>
#include <string>
#include <vector>

#include "core/debug_control.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

namespace {

std::atomic<uint64_t> g_allocations{0};

using Clock = std::chrono::steady_clock;

double NsPer(Clock::time_point begin, Clock::time_point end, uint64_t count) {
  const double ns =
      std::chrono::duration<double, std::nano>(end - begin).count();
  return count == 0 ? 0.0 : ns / static_cast<double>(count);
}

double Median(std::vector<double> values) {
  if (values.empty()) {
    return 0.0;
  }
  std::sort(values.begin(), values.end());
  const size_t middle = values.size() / 2;
  if ((values.size() & 1u) != 0u) {
    return values[middle];
  }
  return (values[middle - 1] + values[middle]) * 0.5;
}

wy_str Str(const char* text) {
  wy_str value = {};
  value.data = text;
  value.len = static_cast<uint32_t>(std::strlen(text));
  value.flags = WY_STR_STATIC;
  return value;
}

wy_context* MakeContext() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  return wy_context_create(&config);
}

void TriggerTracking(wy_context* ctx) {
  wy_buffer* buffer = nullptr;
  const char* command = "{\"command\":\"debug.state\"}";
  wy_context_debug_command_json(ctx, command,
                                static_cast<uint32_t>(std::strlen(command)),
                                &buffer);
  if (buffer != nullptr) {
    wy_buffer_release(buffer);
  }
}

struct Rig {
  wy_context* ctx = nullptr;
  wy_app* app = nullptr;
  wy_store* store = nullptr;
  wy_store_slice slice = 0;
  bool ok = false;
};

Rig MakeRig() {
  Rig rig;
  rig.ctx = MakeContext();
  if (rig.ctx == nullptr) {
    return rig;
  }
  const wy_node root = wy_context_root(rig.ctx);
  wy_style style = {};
  wy_style_init(&style);
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 24.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 16.0f;
  for (int index = 0; index < 64; ++index) {
    (void)wy_box_create(rig.ctx, root, &style);
  }
  wy_context_commit(rig.ctx, WY_COMMIT_FORCE);

  wy_app_config app_config = {};
  wy_app_config_init(&app_config);
  app_config.context = rig.ctx;
  if (wy_app_create(&app_config, &rig.app) != WY_OK || rig.app == nullptr) {
    return rig;
  }
  rig.store = wy_app_store(rig.app);
  wy_store_field_desc fields[1] = {};
  fields[0].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  fields[0].key = 1;
  fields[0].value_kind = WY_VALUE_I64;
  fields[0].name = Str("count");
  wy_store_slice_desc slice_desc = {};
  slice_desc.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  slice_desc.id = 0x101;
  slice_desc.scope = WY_STORE_SCOPE_APP;
  slice_desc.name = Str("bench.counter");
  slice_desc.fields = fields;
  slice_desc.field_count = 1;
  if (rig.store == nullptr ||
      wy_store_slice_create(rig.store, &slice_desc, &rig.slice) != WY_OK) {
    return rig;
  }
  for (int index = 0; index < 100; ++index) {
    const wy_value value = wy_value_i64(index);
    wy_store_set(rig.store, rig.slice, 1, &value);
  }
  rig.ok = true;
  return rig;
}

void DestroyRig(Rig* rig) {
  if (rig->app != nullptr) {
    wy_app_destroy(rig->app);
  }
  if (rig->ctx != nullptr) {
    wy_context_destroy(rig->ctx);
  }
}

void InjectPointerBatch(Rig& rig, uint64_t count) {
  for (uint64_t index = 0; index < count; ++index) {
    wy_context_inject_pointer(
        rig.ctx, WY_EVENT_POINTER_MOVE,
        20.0f + static_cast<float>(index % 40), 20.0f, 0);
  }
}

void CommitBatch(Rig& rig, uint64_t count) {
  for (uint64_t index = 0; index < count; ++index) {
    wy_context_commit(rig.ctx, WY_COMMIT_FORCE);
  }
}

void StoreBatch(Rig& rig, uint64_t count) {
  for (uint64_t index = 0; index < count; ++index) {
    const wy_value value =
        wy_value_i64(static_cast<int64_t>(index % 100000));
    wy_store_set(rig.store, rig.slice, 1, &value);
  }
}

template <typename Fn>
double TimeBatch(Fn&& fn, uint64_t ops) {
  const auto begin = Clock::now();
  fn(ops);
  const auto end = Clock::now();
  return NsPer(begin, end, ops);
}

struct MetricResult {
  double disabled_ns = 0.0;
  double active_ns = 0.0;
};

template <typename Fn>
MetricResult MeasurePaired(int samples, uint64_t ops_per_sample,
                           int warmup_batches, Rig& disabled, Rig& active,
                           Fn&& fn) {
  for (int warmup = 0; warmup < warmup_batches; ++warmup) {
    (void)TimeBatch([&](uint64_t count) { fn(disabled, count); },
                    ops_per_sample);
    (void)TimeBatch([&](uint64_t count) { fn(active, count); },
                    ops_per_sample);
  }
  std::vector<double> disabled_samples;
  std::vector<double> active_samples;
  disabled_samples.reserve(static_cast<size_t>(samples));
  active_samples.reserve(static_cast<size_t>(samples));
  for (int sample = 0; sample < samples; ++sample) {
    const bool disabled_first = (sample % 2) == 0;
    double disabled_ns = 0.0;
    double active_ns = 0.0;
    if (disabled_first) {
      disabled_ns = TimeBatch([&](uint64_t count) { fn(disabled, count); },
                              ops_per_sample);
      active_ns = TimeBatch([&](uint64_t count) { fn(active, count); },
                            ops_per_sample);
    } else {
      active_ns = TimeBatch([&](uint64_t count) { fn(active, count); },
                            ops_per_sample);
      disabled_ns = TimeBatch([&](uint64_t count) { fn(disabled, count); },
                              ops_per_sample);
    }
    disabled_samples.push_back(disabled_ns);
    active_samples.push_back(active_ns);
  }
  MetricResult result;
  result.disabled_ns = Median(std::move(disabled_samples));
  result.active_ns = Median(std::move(active_samples));
  return result;
}

struct EventResult {
  MetricResult pointer_event;
  MetricResult commit;
  MetricResult store_set;
  bool ok = false;
};

EventResult MeasureRepresentative() {
  EventResult result;
  constexpr int kSamples = 15;
  constexpr int kWarmupBatches = 3;
  constexpr uint64_t kEventsPerSample = 2000;
  constexpr uint64_t kCommitsPerSample = 1000;
  constexpr uint64_t kStoresPerSample = 5000;

  Rig disabled = MakeRig();
  Rig active = MakeRig();
  if (disabled.ok && active.ok) {
    // Keep setup identical for both rigs, then arm tracking only on the active
    // rig. This isolates the debug overhead from scene/store construction.
    TriggerTracking(active.ctx);
    for (int index = 0; index < 100; ++index) {
      wy_context_inject_pointer(
          disabled.ctx, WY_EVENT_POINTER_MOVE,
          10.0f + static_cast<float>(index % 20), 10.0f, 0);
      wy_context_inject_pointer(
          active.ctx, WY_EVENT_POINTER_MOVE,
          10.0f + static_cast<float>(index % 20), 10.0f, 0);
    }
    // Prime commit state for both rigs before timing.
    for (int index = 0; index < 20; ++index) {
      CommitBatch(disabled, 1);
      CommitBatch(active, 1);
    }
    result.pointer_event = MeasurePaired(
        kSamples, kEventsPerSample, kWarmupBatches, disabled, active,
        InjectPointerBatch);
    result.commit = MeasurePaired(
        kSamples, kCommitsPerSample, kWarmupBatches, disabled, active,
        CommitBatch);
    result.store_set = MeasurePaired(
        kSamples, kStoresPerSample, kWarmupBatches, disabled, active,
        StoreBatch);
    result.ok = true;
  }
  DestroyRig(&disabled);
  DestroyRig(&active);
  return result;
}

double MeasureDisabledHook(uint64_t iterations) {
  wy_context* ctx = MakeContext();
  if (ctx == nullptr) {
    return 0.0;
  }
  const auto run = [&](uint64_t count) {
    volatile uint32_t sink = 0;
    const auto begin = Clock::now();
    for (uint64_t index = 0; index < count; ++index) {
      sink ^= static_cast<uint32_t>(wenyi::DebugIsPaused(ctx));
      sink ^= static_cast<uint32_t>(
          wenyi::DebugStepAllowed(ctx, WY_DEBUG_STEP_FRAME));
      wenyi::DebugAfterEvent(ctx, WY_EVENT_POINTER_MOVE, 0);
      wenyi::DebugAfterFrame(ctx, 0.016);
      wenyi::DebugAfterMessage(nullptr, index, 0, 0, 0);
      wenyi::DebugAfterTask(nullptr, index, 0);
      wenyi::DebugAfterState(nullptr, index, 0);
    }
    const auto end = Clock::now();
    (void)sink;
    return NsPer(begin, end, count * 7u);
  };
  // Warm the instruction cache and branch predictors before sampling.
  (void)run(iterations / 4u);
  std::vector<double> samples;
  constexpr int kSamples = 5;
  samples.reserve(kSamples);
  for (int sample = 0; sample < kSamples; ++sample) {
    samples.push_back(run(iterations));
  }
  const double result = Median(std::move(samples));
  wy_context_destroy(ctx);
  return result;
}

uint64_t HookAllocations() {
  // Measure a second short pass only for the allocation delta so the reported
  // number is exact even if the context constructor itself allocates.
  wy_context* ctx = MakeContext();
  if (ctx == nullptr) {
    return 0;
  }
  const uint64_t before = g_allocations.load(std::memory_order_relaxed);
  volatile uint32_t sink = 0;
  for (uint64_t index = 0; index < 100000; ++index) {
    sink ^= static_cast<uint32_t>(wenyi::DebugIsPaused(ctx));
    wenyi::DebugAfterEvent(ctx, WY_EVENT_POINTER_MOVE, 0);
    wenyi::DebugAfterFrame(ctx, 0.016);
    wenyi::DebugAfterMessage(nullptr, index, 0, 0, 0);
    wenyi::DebugAfterState(nullptr, index, 0);
  }
  const uint64_t after = g_allocations.load(std::memory_order_relaxed);
  (void)sink;
  wy_context_destroy(ctx);
  return after - before;
}

}  // namespace

void* operator new(std::size_t size) {
  g_allocations.fetch_add(1, std::memory_order_relaxed);
  if (void* pointer = std::malloc(size == 0 ? 1 : size)) {
    return pointer;
  }
  throw std::bad_alloc();
}

void* operator new[](std::size_t size) {
  return ::operator new(size);
}

void operator delete(void* pointer) noexcept { std::free(pointer); }
void operator delete[](void* pointer) noexcept { std::free(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { std::free(pointer); }
void operator delete[](void* pointer, std::size_t) noexcept { std::free(pointer); }

int main(int argc, char** argv) {
  std::string out_path;
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--out") == 0 && index + 1 < argc) {
      out_path = argv[++index];
    }
  }
  constexpr uint64_t kHookIterations = 200000;
  constexpr double kRatioMax = 1.10;
  const double hook_ns = MeasureDisabledHook(kHookIterations);
  const uint64_t hook_allocations = HookAllocations();
  const EventResult representative = MeasureRepresentative();

  const double event_ratio =
      representative.pointer_event.disabled_ns > 0.0
          ? representative.pointer_event.disabled_ns /
                std::max(representative.pointer_event.active_ns, 1e-9)
          : 0.0;
  const double commit_ratio =
      representative.commit.disabled_ns > 0.0
          ? representative.commit.disabled_ns /
                std::max(representative.commit.active_ns, 1e-9)
          : 0.0;
  const double store_ratio =
      representative.store_set.disabled_ns > 0.0
          ? representative.store_set.disabled_ns /
                std::max(representative.store_set.active_ns, 1e-9)
          : 0.0;

  std::string document;
  document += "{\n";
  document += "  \"schema\":\"wenyi.bench.debug_overhead\",\n";
  document += "  \"schema_version\":1,\n";
  document += "  \"timer\":\"std::chrono::steady_clock\",\n";
  document += "  \"thresholds\":{\"disabled_hook_ns_max\":50.0,"
              "\"disabled_hook_allocations_max\":0,\n";
  document += "                 \"disabled_vs_active_ratio_max\":" +
              std::to_string(kRatioMax) + "},\n";
  document += "  \"disabled_hook\":{";
  document += "\"iterations\":" + std::to_string(kHookIterations) + ",";
  document += "\"samples\":5,";
  document += "\"hooks_per_iteration\":7,";
  document += "\"ns_per_hook\":" + std::to_string(hook_ns) + ",";
  document += "\"allocations\":" + std::to_string(hook_allocations) + "},\n";
  document += "  \"representative\":{\n";
  document += "    \"sampling\":{\"samples\":15,\"warmup_batches\":3,"
              "\"order\":\"alternating-ab-ba\",\"aggregation\":\"median\",";
  document += "\"isolated_rigs\":true,\"pointer_event_ops_per_batch\":2000,";
  document += "\"commit_ops_per_batch\":1000,"
              "\"store_set_ops_per_batch\":5000},\n";
  document += "    \"pointer_event\":{\"disabled_ns_per_op\":" +
              std::to_string(representative.pointer_event.disabled_ns) +
              ",\"active_ns_per_op\":" +
              std::to_string(representative.pointer_event.active_ns) +
              ",\"disabled_over_active_ratio\":" + std::to_string(event_ratio) +
              "},\n";
  document += "    \"commit\":{\"disabled_ns_per_op\":" +
              std::to_string(representative.commit.disabled_ns) +
              ",\"active_ns_per_op\":" +
              std::to_string(representative.commit.active_ns) +
              ",\"disabled_over_active_ratio\":" + std::to_string(commit_ratio) +
              "},\n";
  document += "    \"store_set\":{\"disabled_ns_per_op\":" +
              std::to_string(representative.store_set.disabled_ns) +
              ",\"active_ns_per_op\":" +
              std::to_string(representative.store_set.active_ns) +
              ",\"disabled_over_active_ratio\":" + std::to_string(store_ratio) +
              "}\n";
  document += "  },\n";
  document += "  \"methodology\":\"disabled tracking is the default until the "
              "first owner-thread debug command; hooks return before trace, "
              "watch, breakpoint or allocation work; isolated identically "
              "constructed rigs are warmed up and sampled in alternating "
              "balanced order, reported as per-batch medians\",\n";
  const bool pass = representative.ok && hook_ns <= 50.0 &&
                    hook_allocations == 0 && event_ratio <= kRatioMax &&
                    commit_ratio <= kRatioMax && store_ratio <= kRatioMax;
  document += "  \"pass\":";
  document += pass ? "true" : "false";
  document += "\n";
  document += "}\n";
  if (!out_path.empty()) {
    std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
    out << document;
  }
  std::printf("%s", document.c_str());
  return pass ? 0 : 1;
}
