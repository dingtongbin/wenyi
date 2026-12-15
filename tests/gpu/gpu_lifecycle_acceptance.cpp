// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <SDL3/SDL.h>

#include <cstdint>
#include <cstdio>

#include "gpu_internal.h"
#include "wenyi/wenyi.h"

namespace {

bool CaptureRedPixel(wy_context* ctx, int x, int y) {
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    std::fprintf(stderr, "capture failed: %s\n", wy_context_last_error(ctx));
    return false;
  }
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
  bool ok = pixels != nullptr && x >= 0 && y >= 0 && static_cast<uint32_t>(x) < width &&
            static_cast<uint32_t>(y) < height;
  if (ok) {
    const uint8_t* pixel = pixels + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4;
    ok = pixel[0] > 150 && pixel[1] < 120 && pixel[2] < 120;
  }
  wy_image_release(image);
  return ok;
}

wy_surface* CreateSurface(wy_context* ctx, SDL_Window* window, int width, int height) {
  wy_surface_desc desc = {};
  wy_surface_desc_init(&desc);
  desc.native_window = window;
  desc.width = width;
  desc.height = height;
  return wy_surface_create(ctx, &desc);
}

}  // namespace

int main(int argc, char** argv) {
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    std::printf("lifecycle acceptance skipped: SDL video unavailable\n");
    return 77;
  }
  SDL_Window* window = SDL_CreateWindow("wenyi lifecycle acceptance", 320, 200, 0);
  if (window == nullptr) {
    SDL_Quit();
    std::printf("lifecycle acceptance skipped: window unavailable\n");
    return 77;
  }
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  config.gpu_driver = argc > 1 ? argv[1] : nullptr;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    SDL_DestroyWindow(window);
    SDL_Quit();
    std::printf("lifecycle acceptance skipped: GPU context unavailable\n");
    return 77;
  }

  wy_style root_style = {};
  wy_style_init(&root_style);
  root_style.background = wy_color{10, 14, 24, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_style box_style = {};
  wy_style_init(&box_style);
  box_style.position = WY_POSITION_ABSOLUTE;
  box_style.left.kind = WY_LENGTH_PX;
  box_style.left.value = 20.0f;
  box_style.top.kind = WY_LENGTH_PX;
  box_style.top.value = 20.0f;
  box_style.width.kind = WY_LENGTH_PX;
  box_style.width.value = 120.0f;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.height.value = 90.0f;
  box_style.background = wy_color{230, 50, 45, 255};
  wy_box_create(ctx, wy_context_root(ctx), &box_style);

  wy_surface* surface = CreateSurface(ctx, window, 320, 200);
  if (surface == nullptr) {
    wy_context_destroy(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    std::fprintf(stderr, "lifecycle surface create failed\n");
    return 1;
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  if (wy_present(ctx, surface) != WY_OK) {
    std::fprintf(stderr, "initial present failed\n");
    return 1;
  }

  SDL_MinimizeWindow(window);
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  const wy_status minimized = wy_present(ctx, surface);
  SDL_RestoreWindow(window);
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  const wy_status restored = wy_present(ctx, surface);
  if (minimized != WY_OK || restored != WY_OK || !CaptureRedPixel(ctx, 40, 40)) {
    std::fprintf(stderr, "minimize/restore failed: minimized=%d restored=%d\n",
                 static_cast<int>(minimized), static_cast<int>(restored));
    return 1;
  }

  wy_surface_destroy(surface);
  SDL_DestroyWindow(window);
  window = SDL_CreateWindow("wenyi lifecycle acceptance restored", 360, 220, 0);
  if (window == nullptr) {
    std::fprintf(stderr, "surface-loss window recreate failed\n");
    return 1;
  }
  surface = CreateSurface(ctx, window, 320, 200);
  if (surface == nullptr) {
    std::fprintf(stderr, "surface-loss surface recreate failed\n");
    return 1;
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  if (wy_present(ctx, surface) != WY_OK || !CaptureRedPixel(ctx, 40, 40)) {
    std::fprintf(stderr, "surface-loss recovery failed\n");
    return 1;
  }

  // Simulate a device loss at the backend boundary. The next present must
  // recreate the shared device, pipelines, target and tile cache.
  wenyi::gpu::Destroy(wenyi::gpu::State());
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  if (wy_present(ctx, surface) != WY_OK || !CaptureRedPixel(ctx, 40, 40)) {
    std::fprintf(stderr, "device-loss recovery failed\n");
    return 1;
  }

  wy_present_stats stats = {};
  wy_present_stats_init(&stats);
  wy_context_get_present_stats(ctx, &stats);
  std::printf("lifecycle acceptance ok: minimized=%d restored=%d present_frames=%u idle_waits=%u\n",
              static_cast<int>(minimized), static_cast<int>(restored), stats.present_frames,
              stats.gpu_idle_waits);
  wy_surface_destroy(surface);
  wy_context_destroy(ctx);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}
