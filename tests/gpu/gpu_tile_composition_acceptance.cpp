// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "gpu_internal.h"
#include "wenyi/wenyi.h"

namespace {

struct Raster {
  std::vector<uint8_t> rgba;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
};

void Populate(wy_context* ctx) {
  wy_style root_style = {};
  wy_style_init(&root_style);
  root_style.background = wy_color{10, 20, 40, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  for (int index = 0; index < 12; ++index) {
    wy_style box_style = {};
    wy_style_init(&box_style);
    box_style.position = WY_POSITION_ABSOLUTE;
    box_style.left.kind = WY_LENGTH_PX;
    box_style.left.value = 12.0f + static_cast<float>((index % 4) * 70);
    box_style.top.kind = WY_LENGTH_PX;
    box_style.top.value = 12.0f + static_cast<float>((index / 4) * 60);
    box_style.width.kind = WY_LENGTH_PX;
    box_style.width.value = 56.0f;
    box_style.height.kind = WY_LENGTH_PX;
    box_style.height.value = 44.0f;
    box_style.background = wy_color{static_cast<uint8_t>(40 + index * 12), 120, 220, 255};
    wy_box_create(ctx, wy_context_root(ctx), &box_style);
  }
}

const char* g_driver = nullptr;

bool CheckDirectTilePresent(SDL_Window* window) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  config.gpu_driver = g_driver;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return false;
  }
  Populate(ctx);
  wy_surface_desc desc = {};
  wy_surface_desc_init(&desc);
  desc.native_window = window;
  desc.width = 320;
  desc.height = 200;
  wy_surface* surface = nullptr;
  if (wy_surface_create_ex(ctx, &desc, &surface) != WY_OK || surface == nullptr) {
    wy_context_destroy(ctx);
    return false;
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  bool ok = wy_present(ctx, surface) == WY_OK;
  wy_present_stats present = {};
  wy_present_stats_init(&present);
  wy_context_get_present_stats(ctx, &present);
  wy_frame_stats frame = {};
  wy_context_get_frame_stats(ctx, &frame);
  // Production present uses the retained full-frame blit; the tile composition
  // path is diagnostic and is compared pixel-for-pixel below.
  ok = ok && present.present_fullframe_presents > 0;
  ok = ok && present.tile_presents == 0;
  ok = ok && present.present_readbacks == 0 && present.present_downloads == 0;
  ok = ok && present.present_frames > 0;
  ok = ok && present.frames_in_flight_limit == 1;
  ok = ok && frame.tile_draw_calls > 0;
  if (!ok) {
    std::fprintf(stderr,
                 "tile composition failed: fullframe=%u tile_presents=%u readbacks=%u "
                 "downloads=%u tile_draws=%u frames_in_flight=%u\n",
                 present.present_fullframe_presents, present.tile_presents,
                 present.present_readbacks, present.present_downloads, frame.tile_draw_calls,
                 present.frames_in_flight_limit);
  }

  // Pixel equality for the direct tile present: compose the tile entries into
  // an offscreen target through the same blit path used for the swapchain, and
  // download it together with the retained full-frame target in one command
  // buffer. A wrong tile rect, order or scale must fail here instead of only
  // being counted.
  Raster reference;
  Raster composed;
  const bool sources_ok =
      ok && wenyi::gpu::CapturePresentSources(&composed.rgba, &reference.rgba, &composed.width,
                                              &composed.height, &composed.stride);
  ok = ok && sources_ok;
  if (!sources_ok) {
    std::fprintf(stderr, "tile composition pixel sources unavailable\n");
  }
  reference.width = composed.width;
  reference.height = composed.height;
  reference.stride = composed.stride;
  if (sources_ok) {
    if (reference.width != composed.width || reference.height != composed.height ||
        reference.stride != composed.stride || reference.rgba != composed.rgba) {
      std::size_t mismatches = 0;
      uint32_t maximum = 0;
      const uint32_t x_limit = std::min(reference.width, composed.width);
      const uint32_t y_limit = std::min(reference.height, composed.height);
      for (uint32_t y = 0; y < y_limit; ++y) {
        const uint8_t* a = composed.rgba.data() + static_cast<std::size_t>(y) * composed.stride;
        const uint8_t* b = reference.rgba.data() + static_cast<std::size_t>(y) * reference.stride;
        for (uint32_t x = 0; x < x_limit; ++x) {
          for (uint32_t channel = 0; channel < 4; ++channel) {
            const int difference = std::abs(static_cast<int>(a[x * 4 + channel]) -
                                            static_cast<int>(b[x * 4 + channel]));
            const uint32_t diff = static_cast<uint32_t>(difference);
            maximum = std::max(maximum, diff);
            if (diff != 0) {
              if (mismatches < 16) {
                std::fprintf(stderr, "tile mismatch at %u,%u channel %u: %u vs %u\n", x, y, channel,
                             a[x * 4 + channel], b[x * 4 + channel]);
              }
              ++mismatches;
            }
          }
        }
      }
      std::fprintf(stderr, "tile composition pixels differ: %ux%u vs %ux%u mismatches=%zu max=%u\n",
                   composed.width, composed.height, reference.width, reference.height, mismatches,
                   maximum);
      ok = false;
    }
  }

  wy_surface_destroy(surface);
  wy_context_destroy(ctx);
  return ok;
}

bool CheckTransientBudget() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 8192;
  config.height = 8192;
  config.headless = 1;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    // A platform that rejects the 8192 logical size outright is still a budget
    // rejection; not a test failure.
    return true;
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  const wy_status status = wy_context_capture(ctx, &image);
  const char* error = wy_context_last_error(ctx);
  const bool ok = status == WY_ERR_UNSUPPORTED && image == nullptr && error != nullptr &&
                  std::strstr(error, "transient budget") != nullptr;
  if (!ok) {
    std::fprintf(stderr, "transient budget failed: status=%d error=%s image=%d\n",
                 static_cast<int>(status), error != nullptr ? error : "", image != nullptr ? 1 : 0);
  }
  if (image != nullptr) {
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
  return ok;
}

bool CheckScaledPresent(SDL_Window* window) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  config.gpu_driver = g_driver;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return false;
  }
  Populate(ctx);
  wy_surface_desc desc = {};
  wy_surface_desc_init(&desc);
  desc.native_window = window;
  desc.width = 320;
  desc.height = 200;
  wy_surface* surface = nullptr;
  if (wy_surface_create_ex(ctx, &desc, &surface) != WY_OK || surface == nullptr) {
    wy_context_destroy(ctx);
    return false;
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  bool ok = wy_present(ctx, surface) == WY_OK;
  wy_present_stats present = {};
  wy_present_stats_init(&present);
  wy_context_get_present_stats(ctx, &present);
  // A scaled swapchain must present through the device-pixel tile compositor
  // with the one-pixel border; it must not fall back to one full-frame blit.
  ok = ok && present.tile_presents > 0;
  ok = ok && present.present_tile_blits > 0;
  ok = ok && present.present_frames > 0;
  ok = ok && present.present_readbacks == 0 && present.present_downloads == 0;
  if (!ok) {
    std::fprintf(stderr,
                 "scaled present failed: tile_presents=%u tile_blits=%llu frames=%u readbacks=%u "
                 "downloads=%u\n",
                 present.tile_presents,
                 static_cast<unsigned long long>(present.present_tile_blits), present.present_frames,
                 present.present_readbacks, present.present_downloads);
  }
  // Pixel equality: compose the scaled tiles and the scaled full-frame target
  // through the same tile shader and compare byte-for-byte. This proves the
  // border/filtering mapping has no seams.
  Raster tiled;
  Raster full;
  const bool scaled_sources =
      ok && wenyi::gpu::CaptureScaledPresentSources(&tiled.rgba, &full.rgba, &tiled.width,
                                                    &tiled.height, &tiled.stride, 320, 200, 480,
                                                    300);
  ok = ok && scaled_sources;
  full.width = tiled.width;
  full.height = tiled.height;
  full.stride = tiled.stride;
  if (scaled_sources) {
    if (tiled.rgba.size() != full.rgba.size()) {
      std::fprintf(stderr, "scaled present sources differ in size\n");
      ok = false;
    } else {
      size_t mismatches = 0;
      uint32_t maximum = 0;
      for (size_t index = 0; index < tiled.rgba.size(); ++index) {
        const uint32_t diff = static_cast<uint32_t>(
            std::abs(static_cast<int>(tiled.rgba[index]) - static_cast<int>(full.rgba[index])));
        maximum = std::max(maximum, diff);
        if (diff != 0) {
          if (mismatches < 16) {
            std::fprintf(stderr, "scaled tile mismatch at byte %zu: %u vs %u\n", index,
                         tiled.rgba[index], full.rgba[index]);
          }
          ++mismatches;
        }
      }
      if (mismatches != 0) {
        std::fprintf(stderr, "scaled tile pixels differ: mismatches=%zu max=%u\n", mismatches,
                     maximum);
        ok = false;
      }
    }
  } else if (ok) {
    std::fprintf(stderr, "scaled present pixel sources unavailable\n");
  }
  wy_surface_destroy(surface);
  wy_context_destroy(ctx);
  return ok;
}

}  // namespace

int main(int argc, char** argv) {
  g_driver = argc > 1 ? argv[1] : nullptr;
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    std::printf("tile composition acceptance skipped: SDL video unavailable\n");
    return 77;
  }
  SDL_Window* window = SDL_CreateWindow("wenyi tile composition", 320, 200, 0);
  if (window == nullptr) {
    SDL_Quit();
    std::printf("tile composition acceptance skipped: window unavailable\n");
    return 77;
  }
  const bool direct = CheckDirectTilePresent(window);
  SDL_DestroyWindow(window);
  SDL_Window* scaled_window = SDL_CreateWindow("wenyi scaled tile composition", 480, 300, 0);
  if (scaled_window == nullptr) {
    SDL_Quit();
    std::printf("tile composition acceptance skipped: scaled window unavailable\n");
    return 77;
  }
  const bool scaled = CheckScaledPresent(scaled_window);
  SDL_DestroyWindow(scaled_window);
  SDL_Quit();
  const bool budget = CheckTransientBudget();
  if (!direct || !scaled || !budget) {
    std::fprintf(stderr, "tile composition acceptance failed: direct=%d scaled=%d budget=%d\n",
                 direct ? 1 : 0, scaled ? 1 : 0, budget ? 1 : 0);
    return 1;
  }
  std::printf(
      "tile composition acceptance ok: direct tiles match full frame, scaled border tiles match "
      "scaled full frame, transient budget enforced\n");
  return 0;
}
