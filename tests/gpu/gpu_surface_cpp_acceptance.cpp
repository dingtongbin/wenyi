// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <SDL3/SDL.h>

#include <cstdio>
#include <string>

#include "wenyi/wenyi.hpp"

int main(int argc, char** argv) {
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    std::printf("C++ surface acceptance skipped: SDL video unavailable\n");
    return 77;
  }
  SDL_Window* window = SDL_CreateWindow("wenyi C++ surface acceptance", 320, 200, 0);
  if (window == nullptr) {
    SDL_Quit();
    std::printf("C++ surface acceptance skipped: window unavailable\n");
    return 77;
  }

  int result = 1;
  {
    wy::Config config;
    config.width = 320;
    config.height = 200;
    config.headless = true;
    config.renderer = WY_RENDERER_GPU;
    config.allow_software_fallback = false;
    config.gpu_driver = argc > 1 ? argv[1] : nullptr;
    auto document = wy::Document::create(config);
    if (!document) {
      result = 77;
    } else {
      wy::Style root_style;
      root_style.background(0x101624ff);
      document->root().set_style(root_style);
      wy::Style box_style;
      box_style.position(WY_POSITION_ABSOLUTE)
          .left(32.0f)
          .top(32.0f)
          .width(120.0f)
          .height(64.0f)
          .background(0xdc5046ff);
      wy::div(document->root(), box_style);

      wy_surface_desc desc = {};
      wy_surface_desc_init(&desc);
      desc.native_window = window;
      desc.width = 320;
      desc.height = 200;
      auto surface = wy::Surface::create(document->context(), desc);
      if (!surface) {
        std::fprintf(stderr, "C++ surface create failed: %s\n",
                     std::string(document->last_error()).c_str());
      } else {
        document->commit();
        wy_status status = surface->present();
        status = status == WY_OK ? surface->resize(320, 200) : status;
        if (status == WY_OK) {
          document->commit();
          status = surface->present();
        }
        const wy_present_stats before_retained = document->present_stats();
        status = status == WY_OK ? surface->present() : status;
        const wy_present_stats stats = document->present_stats();
        const bool retained_ok = status == WY_OK &&
                                 stats.present_frames == before_retained.present_frames + 1 &&
                                 stats.damage_pixels == before_retained.damage_pixels &&
                                 stats.rendered_pixels == before_retained.rendered_pixels;
        std::printf(
            "C++ surface present status=%d frames=%u submits=%u "
            "readbacks=%u downloads=%u retained_ok=%s\n",
            static_cast<int>(status), stats.present_frames, stats.present_submits,
            stats.present_readbacks, stats.present_downloads, retained_ok ? "true" : "false");
        if (status == WY_OK && stats.present_frames >= 3 && stats.present_submits >= 3 &&
            stats.present_readbacks == 0 && stats.present_downloads == 0 && retained_ok) {
          result = 0;
        }
      }
    }
  }
  SDL_DestroyWindow(window);
  SDL_Quit();
  return result;
}
