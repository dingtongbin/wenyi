// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Composition/a11y mechanism benchmark: dynamic slot attach/detach cycles,
// a11y relation set/query/clear cycles, and trigger auto-sync/auto-clear
// cycles. Reports per-operation latency distributions and steady-state
// allocations; all phases are expected to be allocation-free after warmup.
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

constexpr int kSlotCycles = 5000;
constexpr int kSlotWarmup = 64;
constexpr int kRelationCycles = 10000;
constexpr int kRelationWarmup = 128;
constexpr int kAutoClearCycles = 10000;
constexpr int kAutoClearWarmup = 128;
constexpr double kMaxP99Us = 5000.0;

int32_t WY_CALL CaptureRelations(void* user, const wy_query_item* item) {
  auto* out = static_cast<wy_a11y_relations*>(user);
  if (out == nullptr || item == nullptr || item->data == nullptr ||
      item->data_size < sizeof(wy_a11y_relations)) {
    return WY_QUERY_STOP;
  }
  *out = *static_cast<const wy_a11y_relations*>(item->data);
  return WY_QUERY_STOP;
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
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_NULL;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::fprintf(stderr, "slot/a11y benchmark context creation failed\n");
    return 1;
  }
  auto create_type = [&](uint32_t type, wy_component parent) {
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = type;
    desc.parent = parent;
    wy_component component = 0;
    if (wy_component_create(ctx, &desc, &component) != WY_OK) {
      return wy_component{0};
    }
    return component;
  };
  const wy_component root = wy_context_root(ctx);
  const wy_component host = create_type(WY_TYPE_CONTAINER, root);
  const wy_component slot_child = create_type(WY_TYPE_BUTTON, root);
  const wy_component relation_owner = create_type(WY_TYPE_BUTTON, root);
  const wy_component relation_target = create_type(WY_TYPE_TEXT, root);
  const wy_component trigger = create_type(WY_TYPE_BUTTON, root);
  const wy_component popup = create_type(WY_TYPE_POPUP, root);
  if (host == 0 || slot_child == 0 || relation_owner == 0 || relation_target == 0 || trigger == 0 ||
      popup == 0) {
    std::fprintf(stderr, "slot/a11y benchmark component creation failed\n");
    wy_context_destroy(ctx);
    return 1;
  }

  const wy_value slot_id = wy_value_i64(77);
  const wy_value slot_child_value = wy_value_handle(slot_child);
  wy_value slot_args[2] = {slot_id, slot_child_value};
  auto run_slot_cycle = [&]() {
    if (wy_component_invoke(ctx, host, WY_ACTION_SLOT_ATTACH, slot_args, 2, nullptr) != WY_OK) {
      return false;
    }
    return wy_component_invoke(ctx, host, WY_ACTION_SLOT_DETACH, slot_args, 1, nullptr) == WY_OK;
  };
  auto run_relation_cycle = [&]() {
    if (wy_component_set_handle(ctx, relation_owner, WY_PROP_A11Y_LABELLED_BY, relation_target) !=
        WY_OK) {
      return false;
    }
    wy_a11y_relations relations = {};
    if (wy_component_query(ctx, relation_owner, WY_QUERY_A11Y_RELATIONS, nullptr, 0,
                           CaptureRelations, &relations) != WY_OK ||
        relations.labelled_by != relation_target) {
      return false;
    }
    return wy_component_set_handle(ctx, relation_owner, WY_PROP_A11Y_LABELLED_BY, 0) == WY_OK;
  };
  auto run_auto_clear_cycle = [&]() {
    if (wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, trigger) != WY_OK) {
      return false;
    }
    wy_a11y_relations relations = {};
    if (wy_component_query(ctx, trigger, WY_QUERY_A11Y_RELATIONS, nullptr, 0, CaptureRelations,
                           &relations) != WY_OK ||
        relations.controls != popup) {
      return false;
    }
    if (wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, 0) != WY_OK) {
      return false;
    }
    relations = {};
    return wy_component_query(ctx, trigger, WY_QUERY_A11Y_RELATIONS, nullptr, 0, CaptureRelations,
                              &relations) == WY_OK &&
           relations.controls == 0;
  };

  auto measure = [&](int warmup, int iterations, auto&& operation, std::vector<double>* samples,
                     uint64_t* allocations) {
    for (int index = 0; index < warmup; ++index) {
      if (!operation()) {
        return false;
      }
    }
    const uint64_t before = g_allocations.load(std::memory_order_relaxed);
    for (int index = 0; index < iterations; ++index) {
      const auto begin = std::chrono::steady_clock::now();
      const bool ok = operation();
      const auto end = std::chrono::steady_clock::now();
      if (!ok) {
        return false;
      }
      samples->push_back(std::chrono::duration<double, std::micro>(end - begin).count());
    }
    *allocations = g_allocations.load(std::memory_order_relaxed) - before;
    return true;
  };

  std::vector<double> slot_samples;
  slot_samples.reserve(kSlotCycles);
  std::vector<double> relation_samples;
  relation_samples.reserve(kRelationCycles);
  std::vector<double> auto_clear_samples;
  auto_clear_samples.reserve(kAutoClearCycles);
  uint64_t slot_allocations = 0;
  uint64_t relation_allocations = 0;
  uint64_t auto_clear_allocations = 0;
  if (!measure(kSlotWarmup, kSlotCycles, run_slot_cycle, &slot_samples, &slot_allocations) ||
      !measure(kRelationWarmup, kRelationCycles, run_relation_cycle, &relation_samples,
               &relation_allocations) ||
      !measure(kAutoClearWarmup, kAutoClearCycles, run_auto_clear_cycle, &auto_clear_samples,
               &auto_clear_allocations)) {
    std::fprintf(stderr, "slot/a11y benchmark operation failed\n");
    wy_context_destroy(ctx);
    return 1;
  }
  const wenyi_bench::Percentiles slot_timing = wenyi_bench::Summarize(slot_samples);
  const wenyi_bench::Percentiles relation_timing = wenyi_bench::Summarize(relation_samples);
  const wenyi_bench::Percentiles auto_clear_timing = wenyi_bench::Summarize(auto_clear_samples);
  wy_context_destroy(ctx);

  const bool pass = std::isfinite(slot_timing.p50) && std::isfinite(slot_timing.p99) &&
                    std::isfinite(relation_timing.p50) && std::isfinite(relation_timing.p99) &&
                    std::isfinite(auto_clear_timing.p50) && std::isfinite(auto_clear_timing.p99) &&
                    slot_timing.p99 <= kMaxP99Us && relation_timing.p99 <= kMaxP99Us &&
                    auto_clear_timing.p99 <= kMaxP99Us && slot_allocations == 0 &&
                    relation_allocations == 0 && auto_clear_allocations == 0;

  const wenyi_bench::MachineInfo machine = wenyi_bench::QueryMachine();
  std::string artifact = "{\"harness\":\"wenyi_slot_a11y_bench\",\"schema\":1,";
  artifact += "\"workload\":{\"slot_cycles\":" + std::to_string(kSlotCycles) +
              ",\"slot_warmup\":" + std::to_string(kSlotWarmup) +
              ",\"relation_cycles\":" + std::to_string(kRelationCycles) +
              ",\"relation_warmup\":" + std::to_string(kRelationWarmup) +
              ",\"auto_clear_cycles\":" + std::to_string(kAutoClearCycles) +
              ",\"auto_clear_warmup\":" + std::to_string(kAutoClearWarmup) + "},";
  artifact += "\"machine\":";
  {
    std::ostringstream machine_json;
    wenyi_bench::WriteMachineJson(machine_json, machine);
    artifact += machine_json.str();
  }
  artifact +=
      ",\"thresholds\":{\"p99_us_max\":" + std::to_string(kMaxP99Us) + ",\"allocations_max\":0},";
  artifact += "\"phases\":{";
  auto append_phase = [&](const char* name, const wenyi_bench::Percentiles& timing, int iterations,
                          uint64_t allocations, bool comma) {
    artifact += "\"";
    artifact += name;
    artifact += "\":{\"measurement\":";
    std::ostringstream timing_json;
    wenyi_bench::WritePercentilesJson(timing_json, timing, "us");
    artifact += timing_json.str();
    artifact += ",\"allocation\":{\"iterations\":" + std::to_string(iterations) +
                ",\"allocations\":" + std::to_string(allocations) + "}}";
    if (comma) {
      artifact += ",";
    }
  };
  append_phase("slot_cycles", slot_timing, kSlotCycles, slot_allocations, true);
  append_phase("relation_cycles", relation_timing, kRelationCycles, relation_allocations, true);
  append_phase("auto_clear_cycles", auto_clear_timing, kAutoClearCycles, auto_clear_allocations,
               false);
  artifact += "},\"allocation\":{\"slot_allocations\":" + std::to_string(slot_allocations) +
              ",\"relation_allocations\":" + std::to_string(relation_allocations) +
              ",\"auto_clear_allocations\":" + std::to_string(auto_clear_allocations) + "},";
  artifact += "\"pass\":";
  artifact += pass ? "true" : "false";
  artifact += "}\n";

  std::printf(
      "slot cycles: p50=%.3f us p95=%.3f us p99=%.3f us max=%.3f us mean=%.3f us alloc=%llu\n",
      slot_timing.p50, slot_timing.p95, slot_timing.p99, slot_timing.max, slot_timing.mean,
      static_cast<unsigned long long>(slot_allocations));
  std::printf(
      "relation cycles: p50=%.3f us p95=%.3f us p99=%.3f us max=%.3f us mean=%.3f us alloc=%llu\n",
      relation_timing.p50, relation_timing.p95, relation_timing.p99, relation_timing.max,
      relation_timing.mean, static_cast<unsigned long long>(relation_allocations));
  std::printf(
      "auto-clear cycles: p50=%.3f us p95=%.3f us p99=%.3f us max=%.3f us mean=%.3f us "
      "alloc=%llu\n",
      auto_clear_timing.p50, auto_clear_timing.p95, auto_clear_timing.p99, auto_clear_timing.max,
      auto_clear_timing.mean, static_cast<unsigned long long>(auto_clear_allocations));
  std::printf("%s", artifact.c_str());
  if (!wenyi_bench::WriteTextFile(out_path, artifact)) {
    std::fprintf(stderr, "failed to write artifact %s\n", out_path);
    return 1;
  }
  if (!pass) {
    std::fprintf(stderr, "slot/a11y benchmark exceeded configured budget or allocated\n");
    return 1;
  }
  return 0;
}
