// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <SDL3/SDL.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include "perf_support.h"
#include "wenyi/wenyi.h"

namespace {

constexpr int kWidth = 1280;
constexpr int kHeight = 720;
constexpr int kWarmup = 10;
constexpr int kSamples = 90;
constexpr double kMaxPresentP99Us = 50000.0;

struct ModeResult {
  int32_t mode = WY_PRESENT_MODE_DEFAULT;
  const char* name = "";
  bool supported = false;
  bool measured = false;
  bool counters_ok = false;
  bool pass = false;
  uint32_t reported_mode = 0;
  uint32_t timing_capabilities = 0;
  bool gpu_timestamp_valid = false;
  wy_present_stats stats_before = {};
  wy_present_stats stats_after = {};
  wenyi_bench::Percentiles present_wall_us;
  wenyi_bench::Percentiles layout_us;
  wenyi_bench::Percentiles paint_us;
  wenyi_bench::Percentiles encode_us;
  wenyi_bench::Percentiles submit_us;
  wenyi_bench::Percentiles present_wait_us;
  wenyi_bench::Percentiles gpu_wait_us;
  int renderer = 0;
  int software_fallback = 0;
  std::string driver;
  std::string adapter;
  std::string backend_id;
  wy_display_info display = {};
  std::string note;
};

const char* TimingCapabilityName(uint32_t capabilities) {
  return (capabilities & WY_TIMING_CAP_GPU_TIMESTAMP) != 0 ? "wired" : "not-wired";
}

const char* ModeName(int32_t mode) {
  switch (mode) {
    case WY_PRESENT_MODE_DEFAULT:
      return "default";
    case WY_PRESENT_MODE_VSYNC:
      return "vsync";
    case WY_PRESENT_MODE_MAILBOX:
      return "mailbox";
    case WY_PRESENT_MODE_IMMEDIATE:
      return "immediate";
    default:
      return "unknown";
  }
}

bool BuildScene(wy_context* ctx, wy_node* moving_box) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{16, 22, 34, 255};
  root_style.padding[0] = 20.0f;
  root_style.padding[1] = 20.0f;
  root_style.padding[2] = 20.0f;
  root_style.padding[3] = 20.0f;
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  for (int index = 0; index < 12; ++index) {
    wy_style box = {};
    wy_style_init(&box, sizeof(box));
    box.position = WY_POSITION_ABSOLUTE;
    box.left.kind = WY_LENGTH_PX;
    box.left.value = 32.0f + static_cast<float>(index) * 92.0f;
    box.top.kind = WY_LENGTH_PX;
    box.top.value = 160.0f;
    box.width.kind = WY_LENGTH_PX;
    box.width.value = 72.0f;
    box.height.kind = WY_LENGTH_PX;
    box.height.value = 72.0f;
    box.border_radius[0] = 12.0f;
    box.border_radius[1] = 12.0f;
    box.border_radius[2] = 12.0f;
    box.border_radius[3] = 12.0f;
    box.background =
        wy_color{static_cast<uint8_t>(60 + index * 12), static_cast<uint8_t>(120 + index * 8),
                 static_cast<uint8_t>(220 - index * 9), 255};
    const wy_node node = wy_box_create(ctx, wy_context_root(ctx), &box);
    if (node == 0) {
      return false;
    }
    if (index == 0) {
      *moving_box = node;
    }
  }

  wy_text_style text = {};
  wy_text_style_init(&text);
  text.size = 28.0f;
  text.color = wy_color{240, 245, 255, 255};
  return wy_text_create(ctx, wy_context_root(ctx), "wenyi present stage benchmark", 29, &text) != 0;
}

bool RunMode(int32_t mode, const char* driver, ModeResult* result) {
  result->mode = mode;
  result->name = ModeName(mode);

  wy_config config = {};
  wy_config_init(&config);
  config.width = kWidth;
  config.height = kHeight;
  config.headless = 0;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  config.present_mode = mode;
  config.gpu_driver = driver;
  wy_context* ctx = nullptr;
  const wy_status create_status = wy_context_create_ex(&config, &ctx);
  if (create_status != WY_OK || ctx == nullptr) {
    result->note = create_status == WY_ERR_UNSUPPORTED ? "unsupported" : "context-unavailable";
    return false;
  }

  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = "wenyi present benchmark";
  desc.width = kWidth;
  desc.height = kHeight;
  desc.present_mode = mode;
  wy_window* window = nullptr;
  const wy_status window_status = wy_window_create(ctx, &desc, &window);
  if (window_status != WY_OK || window == nullptr) {
    result->note = window_status == WY_ERR_UNSUPPORTED ? "unsupported" : "window-unavailable";
    wy_context_destroy(ctx);
    return false;
  }
  result->supported = true;
  wy_info info = {};
  wy_context_get_info(ctx, &info, sizeof(info));
  result->renderer = static_cast<int>(info.renderer);
  result->software_fallback = static_cast<int>(info.software_fallback);
  result->driver = info.driver != nullptr ? info.driver : "";
  result->adapter = info.adapter != nullptr ? info.adapter : "";
  result->backend_id = info.backend_id != nullptr ? info.backend_id : "";
  wy_window_get_display(window, &result->display);

  wy_node moving_box = 0;
  if (!BuildScene(ctx, &moving_box)) {
    result->note = "scene-build-failed";
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return false;
  }
  if (info.renderer != WY_RENDERER_GPU || info.software_fallback != 0) {
    result->note = "gpu-unavailable";
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return false;
  }

  wy_present_stats before = {};
  wy_present_stats_init(&before);

  std::vector<double> wall_us;
  std::vector<double> layout_us;
  std::vector<double> paint_us;
  std::vector<double> encode_us;
  std::vector<double> submit_us;
  std::vector<double> wait_us;
  std::vector<double> gpu_wait_us;
  wall_us.reserve(kSamples);
  layout_us.reserve(kSamples);
  paint_us.reserve(kSamples);
  encode_us.reserve(kSamples);
  submit_us.reserve(kSamples);
  wait_us.reserve(kSamples);
  gpu_wait_us.reserve(kSamples);
  bool ok = true;
  for (int frame = 0; frame < kWarmup + kSamples && ok; ++frame) {
    wy_style animated = {};
    wy_style_init(&animated, sizeof(animated));
    animated.position = WY_POSITION_ABSOLUTE;
    animated.left.kind = WY_LENGTH_PX;
    animated.left.value = 32.0f + static_cast<float>(frame % 120);
    animated.top.kind = WY_LENGTH_PX;
    animated.top.value = 360.0f;
    animated.width.kind = WY_LENGTH_PX;
    animated.width.value = 120.0f;
    animated.height.kind = WY_LENGTH_PX;
    animated.height.value = 64.0f;
    animated.border_radius[0] = 10.0f;
    animated.border_radius[1] = 10.0f;
    animated.border_radius[2] = 10.0f;
    animated.border_radius[3] = 10.0f;
    animated.background = wy_color{230, 120, 70, 255};
    if (wy_node_set_style(ctx, moving_box, &animated) != WY_OK) {
      result->note = "scene-update-failed";
      ok = false;
      break;
    }
    if (wy_context_commit(ctx, WY_COMMIT_FORCE) == 0) {
      result->note = "commit-failed";
      ok = false;
      break;
    }
    if (frame == kWarmup) {
      wy_present_stats_init(&before);
      wy_context_get_present_stats(ctx, &before);
    }
    const auto start = std::chrono::steady_clock::now();
    const wy_status present_status = wy_context_present(ctx);
    const auto end = std::chrono::steady_clock::now();
    if (present_status != WY_OK) {
      result->note = "present-failed";
      ok = false;
      break;
    }
    wy_frame_stats stats = {};
    wy_context_get_frame_stats(ctx, &stats);
    if (frame < kWarmup) {
      continue;
    }
    wall_us.push_back(std::chrono::duration<double, std::micro>(end - start).count());
    layout_us.push_back(static_cast<double>(stats.layout_us));
    paint_us.push_back(static_cast<double>(stats.paint_us));
    encode_us.push_back(static_cast<double>(stats.encode_us));
    submit_us.push_back(static_cast<double>(stats.submit_us));
    wait_us.push_back(static_cast<double>(stats.present_wait_us));
    gpu_wait_us.push_back(static_cast<double>(stats.gpu_wait_us));
    result->timing_capabilities |= stats.timing_capabilities;
    result->gpu_timestamp_valid = result->gpu_timestamp_valid || stats.gpu_timing_valid != 0;
  }

  wy_present_stats after = {};
  wy_present_stats_init(&after);
  wy_context_get_present_stats(ctx, &after);
  result->stats_before = before;
  result->stats_after = after;
  result->reported_mode = after.present_mode;
  result->timing_capabilities |= after.timing_capabilities;
  result->measured = ok && wall_us.size() == static_cast<size_t>(kSamples);
  result->present_wall_us = wenyi_bench::Summarize(wall_us);
  result->layout_us = wenyi_bench::Summarize(layout_us);
  result->paint_us = wenyi_bench::Summarize(paint_us);
  result->encode_us = wenyi_bench::Summarize(encode_us);
  result->submit_us = wenyi_bench::Summarize(submit_us);
  result->present_wait_us = wenyi_bench::Summarize(wait_us);
  result->gpu_wait_us = wenyi_bench::Summarize(gpu_wait_us);
  if (result->measured) {
    const uint64_t wait_delta = after.present_wait_us - before.present_wait_us;
    const uint64_t encode_delta = after.present_encode_us - before.present_encode_us;
    const uint64_t submit_delta = after.present_submit_us - before.present_submit_us;
    const uint64_t gpu_wait_delta = after.present_gpu_wait_us - before.present_gpu_wait_us;
    uint64_t wait_sum = 0;
    uint64_t encode_sum = 0;
    uint64_t submit_sum = 0;
    for (size_t index = 0; index < wait_us.size(); ++index) {
      wait_sum += static_cast<uint64_t>(wait_us[index]);
      encode_sum += static_cast<uint64_t>(encode_us[index]);
      submit_sum += static_cast<uint64_t>(submit_us[index]);
    }
    result->counters_ok = wait_delta == wait_sum && encode_delta == encode_sum &&
                          submit_delta == submit_sum && gpu_wait_delta == 0 &&
                          after.present_tile_blits == before.present_tile_blits &&
                          after.present_fullframe_presents - before.present_fullframe_presents ==
                              static_cast<uint32_t>(kSamples) &&
                          after.frame_target_reuses - before.frame_target_reuses >=
                              static_cast<uint32_t>(kSamples - 1) &&
                          after.stream_buffer_allocations <= 16 &&
                          after.stream_buffer_reuses > before.stream_buffer_reuses;
  }
  const uint32_t required_caps =
      WY_TIMING_CAP_CPU_ENCODE | WY_TIMING_CAP_CPU_SUBMIT | WY_TIMING_CAP_PRESENT_WAIT;
  result->pass = result->measured && result->counters_ok &&
                 (result->timing_capabilities & required_caps) == required_caps &&
                 result->present_wall_us.p99 <= kMaxPresentP99Us;

  if (result->measured) {
    std::printf(
        "%s: p50=%.1f us p95=%.1f us p99=%.1f us layout=%.1f paint=%.1f encode=%.1f "
        "submit=%.1f wait=%.1f gpu_wait=%.1f caps=0x%x mode=%u counters_ok=%s\n",
        result->name, result->present_wall_us.p50, result->present_wall_us.p95,
        result->present_wall_us.p99, result->layout_us.p50, result->paint_us.p50,
        result->encode_us.p50, result->submit_us.p50, result->present_wait_us.p50,
        result->gpu_wait_us.p50, result->timing_capabilities, result->reported_mode,
        result->counters_ok ? "true" : "false");
  } else {
    std::printf("%s: not measured (%s)\n", result->name,
                result->note.empty() ? "unavailable" : result->note.c_str());
  }

  wy_window_destroy(window);
  wy_context_destroy(ctx);
  return result->pass;
}

void WriteMode(std::ostream& out, const ModeResult& result) {
  out << "{\"mode\":\"" << result.name << "\",\"mode_value\":" << result.mode
      << ",\"supported\":" << (result.supported ? "true" : "false")
      << ",\"measured\":" << (result.measured ? "true" : "false")
      << ",\"reported_present_mode\":" << result.reported_mode
      << ",\"timing_capabilities\":" << result.timing_capabilities << ",\"gpu_timing\":\""
      << TimingCapabilityName(result.timing_capabilities) << "\""
      << ",\"gpu_timing_valid\":" << (result.gpu_timestamp_valid ? "true" : "false")
      << ",\"note\":\"" << wenyi_bench::JsonEscape(result.note) << "\"";
  if (result.measured) {
    out << ",\"present_wall\":";
    wenyi_bench::WritePercentilesJson(out, result.present_wall_us, "us");
    out << ",\"layout\":";
    wenyi_bench::WritePercentilesJson(out, result.layout_us, "us");
    out << ",\"paint\":";
    wenyi_bench::WritePercentilesJson(out, result.paint_us, "us");
    out << ",\"encode\":";
    wenyi_bench::WritePercentilesJson(out, result.encode_us, "us");
    out << ",\"submit\":";
    wenyi_bench::WritePercentilesJson(out, result.submit_us, "us");
    out << ",\"present_wait\":";
    wenyi_bench::WritePercentilesJson(out, result.present_wait_us, "us");
    out << ",\"gpu_wait\":";
    wenyi_bench::WritePercentilesJson(out, result.gpu_wait_us, "us");
    out << ",\"counters_ok\":" << (result.counters_ok ? "true" : "false")
        << ",\"present_attempts\":"
        << result.stats_after.present_attempts - result.stats_before.present_attempts
        << ",\"present_frames\":"
        << result.stats_after.present_frames - result.stats_before.present_frames
        << ",\"present_waits\":"
        << result.stats_after.present_waits - result.stats_before.present_waits
        << ",\"present_submits\":"
        << result.stats_after.present_submits - result.stats_before.present_submits
        << ",\"fullframe_presents\":"
        << result.stats_after.present_fullframe_presents -
               result.stats_before.present_fullframe_presents
        << ",\"tile_blits\":" << result.stats_after.present_tile_blits
        << ",\"frame_target_reuses\":"
        << result.stats_after.frame_target_reuses - result.stats_before.frame_target_reuses
        << ",\"stream_buffer_allocations\":" << result.stats_after.stream_buffer_allocations
        << ",\"stream_buffer_reuses\":"
        << result.stats_after.stream_buffer_reuses - result.stats_before.stream_buffer_reuses
        << ",\"submit_max_us\":" << result.stats_after.present_submit_max_us
        << ",\"wait_max_us\":" << result.stats_after.present_wait_max_us
        << ",\"frames_in_flight_limit\":" << result.stats_after.frames_in_flight_limit;
  }
  out << ",\"pass\":" << (result.pass ? "true" : "false") << "}";
}

}  // namespace

int main(int argc, char** argv) {
  const char* out_path = nullptr;
  const char* driver = nullptr;
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--out") == 0 && index + 1 < argc) {
      out_path = argv[++index];
    } else if (std::strcmp(argv[index], "--driver") == 0 && index + 1 < argc) {
      driver = argv[++index];
    }
  }

  if (!SDL_Init(SDL_INIT_VIDEO)) {
    std::printf("present benchmark skipped: SDL video unavailable\n");
    return 77;
  }

  const int32_t modes[] = {WY_PRESENT_MODE_VSYNC, WY_PRESENT_MODE_MAILBOX,
                           WY_PRESENT_MODE_IMMEDIATE};
  std::vector<ModeResult> results;
  results.reserve(3);
  int supported_count = 0;
  for (int32_t mode : modes) {
    ModeResult result;
    RunMode(mode, driver, &result);
    if (result.supported) {
      ++supported_count;
    }
    results.push_back(result);
  }

  const ModeResult* representative = nullptr;
  for (const ModeResult& result : results) {
    if (result.supported && representative == nullptr) {
      representative = &result;
    }
  }
  const int renderer = representative != nullptr ? representative->renderer : 0;
  const int software_fallback = representative != nullptr ? representative->software_fallback : 0;
  const std::string driver_label = representative != nullptr ? representative->driver : "";
  const std::string adapter_label = representative != nullptr ? representative->adapter : "";
  const std::string backend_label = representative != nullptr ? representative->backend_id : "";
  const wy_display_info display =
      representative != nullptr ? representative->display : wy_display_info{};
  float refresh_hz = 0.0f;
  const SDL_DisplayID display_id = SDL_GetPrimaryDisplay();
  const SDL_DisplayMode* display_mode = SDL_GetCurrentDisplayMode(display_id);
  if (display_mode != nullptr) {
    refresh_hz = display_mode->refresh_rate;
  }

  const wenyi_bench::MachineInfo machine = wenyi_bench::QueryMachine();
  std::ostringstream artifact;
  artifact << "{\"harness\":\"wenyi_bench_present\",\"schema\":1,"
           << "\"workload\":{\"name\":\"animated_box\",\"width\":" << kWidth
           << ",\"height\":" << kHeight << ",\"warmup\":" << kWarmup << ",\"samples\":" << kSamples
           << "},\"machine\":";
  wenyi_bench::WriteMachineJson(artifact, machine);
  artifact << ",\"renderer\":\"" << (renderer == WY_RENDERER_GPU ? "gpu" : "software")
           << "\",\"software_fallback\":" << software_fallback << ",\"driver\":\""
           << wenyi_bench::JsonEscape(driver_label) << "\",\"adapter\":\""
           << wenyi_bench::JsonEscape(adapter_label) << "\",\"backend_id\":\""
           << wenyi_bench::JsonEscape(backend_label)
           << "\",\"display\":{\"width\":" << display.bounds.w << ",\"height\":" << display.bounds.h
           << ",\"scale\":" << display.scale << ",\"refresh_hz\":" << refresh_hz
           << "},\"supported_modes\":" << supported_count << ",\"modes\":[";
  for (size_t index = 0; index < results.size(); ++index) {
    if (index != 0) {
      artifact << ",";
    }
    WriteMode(artifact, results[index]);
  }
  artifact << "],\"budget_present_p99_us\":" << kMaxPresentP99Us << ",\"gpu_timing\":\"";
  bool measured_any = false;
  bool pass = true;
  uint32_t aggregate_caps = 0;
  for (const ModeResult& result : results) {
    measured_any = measured_any || result.measured;
    aggregate_caps |= result.timing_capabilities;
    if (result.measured) {
      pass = pass && result.pass;
    }
  }
  pass = pass && measured_any;
  artifact << TimingCapabilityName(aggregate_caps) << "\",\"pass\":";
  artifact << (pass ? "true" : "false") << "}\n";
  const std::string text = artifact.str();
  std::printf("%s", text.c_str());
  if (!wenyi_bench::WriteTextFile(out_path, text)) {
    std::fprintf(stderr, "failed to write artifact %s\n", out_path);
    SDL_Quit();
    return 1;
  }
  SDL_Quit();
  if (!measured_any) {
    std::printf("present benchmark skipped: no GPU present mode available\n");
    return 77;
  }
  return pass ? 0 : 1;
}
