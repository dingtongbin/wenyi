// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Deterministic Term component benchmark: parser feed, commit/render and input
// dispatch through the public component C ABI only.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "perf_support.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace {

constexpr int kWriteSamples = 21;
constexpr int kWriteWarmup = 3;
constexpr int kCommitSamples = 61;
constexpr int kCommitWarmup = 5;
constexpr int kInputSamples = 41;
constexpr int kInputWarmup = 5;
constexpr int kInputOps = 64;
constexpr size_t kPayloadBytes = 128u * 1024u;

wy_context* MakeContext() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 400;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  return wy_context_create(&config);
}

wy_component MakeTerm(wy_context* ctx) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = 0.0f;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = 0.0f;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 640.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 384.0f;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_TERM;
  desc.parent = wy_context_root(ctx);
  desc.style = &style;
  wy_component term = 0;
  if (wy_component_create(ctx, &desc, &term) != WY_OK) {
    return 0;
  }
  (void)wy_component_set_f64(ctx, term, WY_PROP_TERM_CELL_WIDTH, 8.0);
  (void)wy_component_set_f64(ctx, term, WY_PROP_TERM_CELL_HEIGHT, 16.0);
  (void)wy_component_set_f64(ctx, term, WY_PROP_TERM_FONT_SIZE, 14.0);
  (void)wy_context_commit(ctx, WY_COMMIT_FORCE);
  return term;
}

std::string BuildPayload() {
  std::string payload;
  payload.reserve(kPayloadBytes + 128);
  int line = 0;
  while (payload.size() < kPayloadBytes) {
    payload += "\x1b[32mterm-bench\x1b[0m ";
    payload += std::to_string(line);
    payload += " \x1b[38;2;120;200;255mabcdef0123456789\x1b[0m\r\n";
    ++line;
  }
  return payload;
}

}  // namespace

int main(int argc, char** argv) {
  const char* out_path = nullptr;
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--out") == 0 && index + 1 < argc) {
      out_path = argv[++index];
    }
  }
  wy_context* ctx = MakeContext();
  if (ctx == nullptr) {
    std::fprintf(stderr, "term benchmark: context creation failed\n");
    return 1;
  }
  wy_component term = MakeTerm(ctx);
  if (term == 0) {
    wy_context_destroy(ctx);
    std::fprintf(stderr, "term benchmark: term creation failed\n");
    return 1;
  }
  const std::string payload = BuildPayload();
  std::vector<double> write_ms;
  write_ms.reserve(kWriteSamples);
  for (int sample = 0; sample < kWriteWarmup + kWriteSamples; ++sample) {
    (void)wy_component_invoke(ctx, term, WY_ACTION_TERM_RESET, nullptr, 0, nullptr);
    const auto begin = std::chrono::steady_clock::now();
    const wy_status status =
        wy_component_term_write(ctx, term, payload.data(), static_cast<uint32_t>(payload.size()));
    const auto end = std::chrono::steady_clock::now();
    if (status != WY_OK) {
      wy_context_destroy(ctx);
      std::fprintf(stderr, "term benchmark: write failed\n");
      return 1;
    }
    if (sample >= kWriteWarmup) {
      write_ms.push_back(std::chrono::duration<double, std::milli>(end - begin).count());
    }
  }
  const wenyi_bench::Percentiles write_stats = wenyi_bench::Summarize(write_ms);

  std::vector<double> commit_ms;
  commit_ms.reserve(kCommitSamples);
  for (int sample = 0; sample < kCommitWarmup + kCommitSamples; ++sample) {
    (void)wy_component_term_write(ctx, term, "\x1b[1;1Hbench", 12);
    const auto begin = std::chrono::steady_clock::now();
    (void)wy_context_commit(ctx, WY_COMMIT_FORCE);
    const auto end = std::chrono::steady_clock::now();
    if (sample >= kCommitWarmup) {
      commit_ms.push_back(std::chrono::duration<double, std::milli>(end - begin).count());
    }
  }
  const wenyi_bench::Percentiles commit_stats = wenyi_bench::Summarize(commit_ms);

  std::vector<double> input_ms;
  input_ms.reserve(kInputSamples);
  for (int sample = 0; sample < kInputWarmup + kInputSamples; ++sample) {
    (void)wy_component_invoke(ctx, term, WY_ACTION_FOCUS, nullptr, 0, nullptr);
    const auto begin = std::chrono::steady_clock::now();
    for (int op = 0; op < kInputOps; ++op) {
      (void)wy_context_inject_text(ctx, "x", 1);
      (void)wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0);
    }
    const auto end = std::chrono::steady_clock::now();
    if (sample >= kInputWarmup) {
      input_ms.push_back(std::chrono::duration<double, std::milli>(end - begin).count());
    }
  }
  const wenyi_bench::Percentiles input_stats = wenyi_bench::Summarize(input_ms);

  const double write_p50 = write_stats.p50;
  const double commit_p50 = commit_stats.p50;
  const double input_p50 = input_stats.p50;
  const bool pass = write_p50 <= 250.0 && commit_p50 <= 16.0 && input_p50 <= 10.0;
  const wenyi_bench::MachineInfo machine = wenyi_bench::QueryMachine();
  std::ostringstream artifact;
  artifact << "{\"harness\":\"wenyi_term_bench\",\"schema\":1,"
           << "\"workload\":{\"payload_bytes\":" << payload.size()
           << ",\"write_samples\":" << kWriteSamples << ",\"commit_samples\":" << kCommitSamples
           << ",\"input_samples\":" << kInputSamples << ",\"input_ops\":" << kInputOps << "},"
           << "\"machine\":";
  wenyi_bench::WriteMachineJson(artifact, machine);
  artifact << ",\"budget\":{\"write_p50_ms\":250.0,\"commit_p50_ms\":16.0,\"input_p50_ms\":10.0},"
           << "\"pass\":" << (pass ? "true" : "false") << ",\"cases\":{";
  artifact << "\"write\":";
  wenyi_bench::WritePercentilesJson(artifact, write_stats, "ms");
  artifact << ",\"write_mb_per_second\":"
           << (static_cast<double>(payload.size()) / (1024.0 * 1024.0)) /
                  (write_stats.p50 > 0.0 ? write_stats.p50 / 1000.0 : 1.0);
  artifact << ",\"commit\":";
  wenyi_bench::WritePercentilesJson(artifact, commit_stats, "ms");
  artifact << ",\"input\":";
  wenyi_bench::WritePercentilesJson(artifact, input_stats, "ms");
  artifact << "}}\n";
  if (out_path != nullptr) {
    std::ofstream file(out_path, std::ios::binary | std::ios::trunc);
    if (!file) {
      wy_context_destroy(ctx);
      std::fprintf(stderr, "term benchmark: cannot write %s\n", out_path);
      return 1;
    }
    file << artifact.str();
    if (!file.good()) {
      wy_context_destroy(ctx);
      std::fprintf(stderr, "term benchmark: write failed %s\n", out_path);
      return 1;
    }
  }
  std::printf(
      "term bench: write p50=%.3fms (%.1f MB/s) commit p50=%.3fms input p50=%.3fms pass=%s\n",
      write_p50,
      (static_cast<double>(payload.size()) / (1024.0 * 1024.0)) /
          (write_stats.p50 > 0.0 ? write_stats.p50 / 1000.0 : 1.0),
      commit_p50, input_p50, pass ? "true" : "false");
  wy_context_destroy(ctx);
  return pass ? 0 : 1;
}
