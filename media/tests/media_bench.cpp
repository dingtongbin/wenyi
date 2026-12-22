// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Deterministic MediaView frame-update benchmark through the public component
// C ABI with the test-only external media core fixture.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "perf_support.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace {

constexpr int kSamples = 41;
constexpr int kWarmup = 5;

void SetFixtureCore() {
#if defined(_WIN32)
  _putenv_s("WENYI_MEDIA_CORE", WY_MEDIA_TEST_CORE_PATH);
#else
  setenv("WENYI_MEDIA_CORE", WY_MEDIA_TEST_CORE_PATH, 1);
#endif
}

}  // namespace

int main(int argc, char** argv) {
  const char* out_path = nullptr;
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--out") == 0 && index + 1 < argc) {
      out_path = argv[++index];
    }
  }
  SetFixtureCore();
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::fprintf(stderr, "media benchmark: context creation failed\n");
    return 1;
  }
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = 0.0f;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = 0.0f;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 320.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 200.0f;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_MEDIA_VIEW;
  desc.parent = wy_context_root(ctx);
  desc.style = &style;
  wy_component view = 0;
  if (wy_component_create(ctx, &desc, &view) != WY_OK ||
      wy_component_media_set_source(ctx, view, "test:video", 10) != WY_OK ||
      wy_component_set_bool(ctx, view, WY_PROP_MEDIA_LOOP, 1) != WY_OK ||
      wy_component_media_play(ctx, view) != WY_OK) {
    wy_context_destroy(ctx);
    std::fprintf(stderr, "media benchmark: setup failed\n");
    return 1;
  }
  if (wy_context_frame(ctx, 0.016) != WY_OK) {
    wy_context_destroy(ctx);
    std::fprintf(stderr, "media benchmark: warmup failed\n");
    return 1;
  }
  std::vector<double> frame_ms;
  frame_ms.reserve(kSamples);
  for (int sample = 0; sample < kWarmup + kSamples; ++sample) {
    const auto begin = std::chrono::steady_clock::now();
    const wy_status status = wy_context_frame(ctx, 0.016);
    const auto end = std::chrono::steady_clock::now();
    if (status != WY_OK) {
      wy_context_destroy(ctx);
      std::fprintf(stderr, "media benchmark: frame failed\n");
      return 1;
    }
    if (sample >= kWarmup) {
      frame_ms.push_back(std::chrono::duration<double, std::milli>(end - begin).count());
    }
  }
  const wenyi_bench::Percentiles stats = wenyi_bench::Summarize(frame_ms);
  const bool pass = stats.p50 <= 10.0;
  const wenyi_bench::MachineInfo machine = wenyi_bench::QueryMachine();
  std::ostringstream artifact;
  artifact << "{\"harness\":\"wenyi_media_bench\",\"schema\":1,"
           << "\"workload\":{\"logical_size\":\"320x200\",\"video_size\":\"64x48\","
           << "\"samples\":" << kSamples << ",\"frame_dt_ms\":16},"
           << "\"machine\":";
  wenyi_bench::WriteMachineJson(artifact, machine);
  artifact << ",\"budget\":{\"frame_update_p50_ms\":10.0},"
           << "\"pass\":" << (pass ? "true" : "false") << ",\"cases\":{\"frame_update\":";
  wenyi_bench::WritePercentilesJson(artifact, stats, "ms");
  artifact << "}}\n";
  if (out_path != nullptr) {
    std::ofstream file(out_path, std::ios::binary | std::ios::trunc);
    if (!file || !(file << artifact.str())) {
      wy_context_destroy(ctx);
      std::fprintf(stderr, "media benchmark: write failed %s\n", out_path);
      return 1;
    }
  }
  std::printf("media bench: frame_update p50=%.3fms p99=%.3fms pass=%s\n", stats.p50, stats.p99,
              pass ? "true" : "false");
  wy_context_destroy(ctx);
  return pass ? 0 : 1;
}
