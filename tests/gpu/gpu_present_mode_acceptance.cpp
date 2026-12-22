// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <SDL3/SDL.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "wenyi/wenyi.h"

namespace {

int32_t ParseMode(const char* value) {
  if (value == nullptr || std::strcmp(value, "default") == 0) {
    return WY_PRESENT_MODE_DEFAULT;
  }
  if (std::strcmp(value, "vsync") == 0) {
    return WY_PRESENT_MODE_VSYNC;
  }
  if (std::strcmp(value, "mailbox") == 0) {
    return WY_PRESENT_MODE_MAILBOX;
  }
  if (std::strcmp(value, "immediate") == 0) {
    return WY_PRESENT_MODE_IMMEDIATE;
  }
  return -1;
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
      return "invalid";
  }
}

int Skip(const char* reason) {
  std::printf("present mode acceptance skipped: %s\n", reason);
  return 77;
}

}  // namespace

int main(int argc, char** argv) {
  const int32_t requested_mode = ParseMode(argc > 1 ? argv[1] : nullptr);
  const char* driver = argc > 2 ? argv[2] : nullptr;
  if (requested_mode < 0) {
    std::fprintf(stderr, "invalid present mode argument\n");
    return 1;
  }
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    return Skip("SDL video unavailable");
  }
  // A hidden/minimized swapchain may legitimately return no texture. Present
  // mode acceptance requires a visible window so acquisition is a real test.
  SDL_Window* window = SDL_CreateWindow("wenyi present mode acceptance", 320, 200, 0);
  if (window == nullptr) {
    SDL_Quit();
    return Skip("window unavailable");
  }

  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  config.gpu_driver = driver;
  wy_context* ctx = nullptr;
  if (wy_context_create_ex(&config, &ctx) != WY_OK || ctx == nullptr) {
    SDL_DestroyWindow(window);
    SDL_Quit();
    return Skip("GPU context unavailable");
  }

  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{16, 22, 34, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.position = WY_POSITION_ABSOLUTE;
  box_style.left.kind = WY_LENGTH_PX;
  box_style.left.value = 32.0f;
  box_style.top.kind = WY_LENGTH_PX;
  box_style.top.value = 32.0f;
  box_style.width.kind = WY_LENGTH_PX;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.width.value = 128.0f;
  box_style.height.value = 64.0f;
  box_style.background = wy_color{220, 80, 70, 255};
  wy_box_create(ctx, wy_context_root(ctx), &box_style);

  wy_surface_desc desc = {};
  wy_surface_desc_init(&desc);
  desc.native_window = window;
  desc.width = 320;
  desc.height = 200;
  desc.present_mode = requested_mode;
  wy_surface* surface = nullptr;
  const wy_status create_status = wy_surface_create_ex(ctx, &desc, &surface);
  if (create_status == WY_ERR_UNSUPPORTED) {
    std::printf("present mode %s unsupported on this display/driver: create_status=%d\n",
                ModeName(requested_mode), static_cast<int>(create_status));
    wy_context_destroy(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 77;
  }
  if (create_status != WY_OK || surface == nullptr) {
    std::fprintf(stderr, "present mode %s surface create failed: %s\n", ModeName(requested_mode),
                 wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }
  uint8_t supported = 0;
  if (wy_surface_query_present_mode(surface, WY_PRESENT_MODE_VSYNC, &supported) != WY_OK ||
      supported == 0) {
    std::fprintf(stderr, "VSYNC must be supported on a GPU surface\n");
    wy_surface_destroy(surface);
    wy_context_destroy(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }
  if (wy_surface_query_present_mode(surface, requested_mode, &supported) != WY_OK ||
      supported == 0) {
    std::fprintf(stderr, "created present mode %s did not report support\n",
                 ModeName(requested_mode));
    wy_surface_destroy(surface);
    wy_context_destroy(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }
  int32_t selected = -1;
  if (wy_surface_get_present_mode(surface, &selected) != WY_OK) {
    std::fprintf(stderr, "present mode getter failed\n");
    wy_surface_destroy(surface);
    wy_context_destroy(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }
  const int32_t expected_mode =
      requested_mode == WY_PRESENT_MODE_DEFAULT ? WY_PRESENT_MODE_VSYNC : requested_mode;
  if (selected != expected_mode) {
    std::fprintf(stderr, "selected mode %s, expected %s\n", ModeName(selected),
                 ModeName(expected_mode));
    wy_surface_destroy(surface);
    wy_context_destroy(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }

  wy_present_stats before = {};
  wy_present_stats_init(&before);
  wy_context_get_present_stats(ctx, &before);
  bool presented = true;
  constexpr int kFrames = 8;
  for (int frame = 0; frame < kFrames; ++frame) {
    wy_context_commit(ctx, WY_COMMIT_FORCE);
    if (wy_present(ctx, surface) != WY_OK) {
      std::fprintf(stderr, "present failed: %s\n", wy_context_last_error(ctx));
      presented = false;
      break;
    }
  }
  wy_present_stats after = {};
  wy_present_stats_init(&after);
  wy_context_get_present_stats(ctx, &after);
  const uint32_t frames = after.present_frames - before.present_frames;
  const uint32_t configures = after.present_configures - before.present_configures;
  const uint32_t expected_limit =
      expected_mode == WY_PRESENT_MODE_VSYNC ? 1u : config.max_frames_in_flight;
  const bool counters_ok =
      after.present_attempts - before.present_attempts == kFrames &&
      after.present_acquires - before.present_acquires == kFrames &&
      after.present_waits - before.present_waits == kFrames &&
      after.present_submits - before.present_submits == kFrames &&
      after.present_fullframe_presents - before.present_fullframe_presents == kFrames &&
      after.present_tile_blits == 0 && before.present_tile_blits == 0 &&
      after.frame_target_reuses - before.frame_target_reuses >= kFrames - 1 &&
      after.present_readbacks == 0 && after.present_downloads == 0;
  std::printf(
      "present mode %s: selected=%s frames=%u configures_in_loop=%u acquires=%u waits=%u "
      "submits=%u limit=%u fullframe=%u target_reuses=%u stream_reuses=%llu supported=%u\n",
      ModeName(requested_mode), ModeName(selected), frames, configures,
      after.present_acquires - before.present_acquires, after.present_waits - before.present_waits,
      after.present_submits - before.present_submits, after.frames_in_flight_limit,
      after.present_fullframe_presents - before.present_fullframe_presents,
      after.frame_target_reuses - before.frame_target_reuses,
      static_cast<unsigned long long>(after.stream_buffer_reuses - before.stream_buffer_reuses),
      supported);
  const bool ok = presented && frames == kFrames && configures == 0 && counters_ok &&
                  after.present_mode == static_cast<uint32_t>(selected) &&
                  after.frames_in_flight_limit == expected_limit;
  wy_surface_destroy(surface);
  wy_context_destroy(ctx);
  SDL_DestroyWindow(window);
  SDL_Quit();
  if (!ok) {
    std::fprintf(stderr, "present mode %s acceptance failed\n", ModeName(requested_mode));
    return 1;
  }
  return 0;
}
