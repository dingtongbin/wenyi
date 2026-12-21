// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Desktop (Windows/Linux) public-API end-to-end probe for view3d type 26 and
// MediaView type 29. Default mode opens a real framework window and presents
// frames; --headless runs the same checks without a window for CI/no-display.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

#include "e2e_scene.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace {

struct DesktopLog {
  FILE* file = nullptr;
};

void DesktopLogLine(void* user, const char* line) {
  auto* state = static_cast<DesktopLog*>(user);
  if (line == nullptr) {
    return;
  }
  std::printf("e2e: %s\n", line);
  std::fflush(stdout);
  if (state != nullptr && state->file != nullptr) {
    std::fprintf(state->file, "e2e: %s\n", line);
    std::fflush(state->file);
  }
}

void PrintUsage() {
  std::printf(
      "usage: wenyi_e2e_probe [--headless] [--software|--gpu|--auto] "
      "[--renderer=gpu|software|auto] [--gpu-driver=vulkan|d3d12|metal] [--out=DIR]\n");
}

int ParseRenderer(const std::string& value, wy_renderer* out) {
  if (value == "gpu") {
    *out = WY_RENDERER_GPU;
    return 1;
  }
  if (value == "software" || value == "software-fallback") {
    *out = WY_RENDERER_SOFTWARE;
    return 1;
  }
  if (value == "auto") {
    *out = WY_RENDERER_AUTO;
    return 1;
  }
  return 0;
}

int OnWindowEvent(void* user, const wy_window_event* event) {
  auto* probe = static_cast<wenyi_e2e::ProbeState*>(user);
  if (probe == nullptr || event == nullptr) {
    return 0;
  }
  wenyi_e2e::ProbeLog(probe, "window_event type=%d width=%d height=%d scale=%.2f", event->type,
                      event->width, event->height, static_cast<double>(event->scale));
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  bool headless = false;
  bool renderer_explicit = false;
  wy_renderer renderer = WY_RENDERER_GPU;
  std::string gpu_driver;
  std::string out_dir;
  for (int index = 1; index < argc; ++index) {
    const std::string arg = argv[index] != nullptr ? argv[index] : "";
    if (arg == "--help" || arg == "-h") {
      PrintUsage();
      return 0;
    }
    if (arg == "--headless") {
      headless = true;
    } else if (arg == "--software") {
      renderer = WY_RENDERER_SOFTWARE;
      renderer_explicit = true;
    } else if (arg == "--gpu") {
      renderer = WY_RENDERER_GPU;
      renderer_explicit = true;
    } else if (arg == "--auto") {
      renderer = WY_RENDERER_AUTO;
      renderer_explicit = true;
    } else if (arg.rfind("--renderer=", 0) == 0) {
      if (!ParseRenderer(arg.substr(11), &renderer)) {
        std::fprintf(stderr, "e2e: invalid renderer '%s'\n", arg.c_str() + 11);
        return 2;
      }
      renderer_explicit = true;
    } else if (arg.rfind("--gpu-driver=", 0) == 0) {
      gpu_driver = arg.substr(13);
    } else if (arg.rfind("--out=", 0) == 0) {
      out_dir = arg.substr(6);
    } else {
      std::fprintf(stderr, "e2e: unknown argument '%s'\n", arg.c_str());
      PrintUsage();
      return 2;
    }
  }
  if (headless && !renderer_explicit) {
    renderer = WY_RENDERER_SOFTWARE;
  }

  DesktopLog desktop_log;
  if (!out_dir.empty()) {
    std::error_code error;
    std::filesystem::create_directories(out_dir, error);
    if (error) {
      std::fprintf(stderr, "e2e: cannot create out dir '%s': %s\n", out_dir.c_str(),
                   error.message().c_str());
      return 2;
    }
    const std::string log_path = out_dir + "/probe.log";
    desktop_log.file = std::fopen(log_path.c_str(), "wb");
  }

  wy_config config = {};
  wy_config_init(&config);
  config.width = 800;
  config.height = 600;
  config.renderer = renderer;
  config.allow_software_fallback = 1;
  config.headless = headless ? 1 : 0;
  config.gpu_driver = gpu_driver.empty() ? nullptr : gpu_driver.c_str();
  wy_context* ctx = nullptr;
  const wy_status context_status = wy_context_create_ex(&config, &ctx);
  if (context_status != WY_OK || ctx == nullptr) {
    std::fprintf(stderr, "e2e: context create failed status=%d\n", static_cast<int>(context_status));
    if (desktop_log.file != nullptr) {
      std::fclose(desktop_log.file);
    }
    return 1;
  }

  wenyi_e2e::ProbeState probe;
  probe.ctx = ctx;
  wenyi_e2e::ProbeSetLog(&probe, &DesktopLogLine, &desktop_log);
  wenyi_e2e::ProbeLog(&probe, "mode=%s renderer=%d gpu_driver=%s",
                      headless ? "headless" : "window", static_cast<int>(renderer),
                      gpu_driver.empty() ? "default" : gpu_driver.c_str());

  wy_window* window = nullptr;
  if (!headless) {
    wy_window_desc window_desc = {};
    wy_window_desc_init(&window_desc);
    window_desc.title = "wenyi local E2E probe";
    window_desc.width = config.width;
    window_desc.height = config.height;
    window_desc.resizable = 1;
    window_desc.high_dpi = 1;
    window_desc.centered = 1;
    const wy_status window_status = wy_window_create(ctx, &window_desc, &window);
    if (window_status != WY_OK || window == nullptr) {
      wenyi_e2e::ProbeLog(&probe, "FAIL window_create status=%d error=%s",
                          static_cast<int>(window_status), wy_context_last_error(ctx));
      ProbeDestroyScene(&probe);
      probe.ctx = ctx;
      wy_context_destroy(ctx);
      if (desktop_log.file != nullptr) {
        std::fclose(desktop_log.file);
      }
      return 1;
    }
    probe.window = window;
    const wy_status pump_status = wy_window_pump_events(window, &OnWindowEvent, &probe);
    wenyi_e2e::ProbeCheckDetail(&probe, pump_status == WY_OK, "window_pump_initial", nullptr);
  }

  const bool unavailable_ok = wenyi_e2e::ProbeRunUnavailableCoreChecks(&probe);
  const bool scene_built = wenyi_e2e::ProbeBuildScene(&probe, false);
  bool scene_checked = false;
  if (scene_built) {
    scene_checked = wenyi_e2e::ProbeRunSceneChecks(
        &probe, !headless, out_dir.empty() ? nullptr : out_dir.c_str(), false);
  }

  wenyi_e2e::ProbeLog(&probe, "RESULT %s unavailable=%d scene_built=%d scene_checked=%d checks=%d failed=%d",
                      (unavailable_ok && scene_built && scene_checked && probe.failed == 0) ? "PASS"
                                                                                              : "FAIL",
                      unavailable_ok ? 1 : 0, scene_built ? 1 : 0, scene_checked ? 1 : 0,
                      probe.passed, probe.failed);
  const bool passed =
      unavailable_ok && scene_built && scene_checked && probe.failed == 0 && probe.passed > 0;
  wenyi_e2e::ProbeDestroyScene(&probe);
  probe.ctx = ctx;
  if (window != nullptr) {
    (void)wy_window_destroy(window);
  }
  wy_context_destroy(ctx);
  if (desktop_log.file != nullptr) {
    std::fclose(desktop_log.file);
  }
  return passed ? 0 : 1;
}
