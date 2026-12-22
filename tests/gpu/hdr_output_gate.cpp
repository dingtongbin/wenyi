// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <SDL3/SDL.h>

#include <cstdint>
#include <cstdio>

#include "wenyi/wenyi.h"

namespace {

void Populate(wy_context* ctx) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{10, 20, 40, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.position = WY_POSITION_ABSOLUTE;
  box_style.left.kind = WY_LENGTH_PX;
  box_style.left.value = 32.0f;
  box_style.top.kind = WY_LENGTH_PX;
  box_style.top.value = 32.0f;
  box_style.width.kind = WY_LENGTH_PX;
  box_style.width.value = 120.0f;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.height.value = 64.0f;
  box_style.background = wy_color{220, 60, 40, 255};
  wy_box_create(ctx, wy_context_root(ctx), &box_style);
}

}  // namespace

int main(int argc, char** argv) {
  const char* driver = argc > 1 ? argv[1] : nullptr;
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    std::printf("HDR gate skipped: SDL video unavailable\n");
    return 77;
  }
  SDL_Window* window = SDL_CreateWindow("wenyi HDR gate", 320, 200, 0);
  if (window == nullptr) {
    SDL_Quit();
    std::printf("HDR gate skipped: window unavailable\n");
    return 77;
  }
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  config.output_color_space = WY_OUTPUT_COLOR_SPACE_HDR10_PQ;
  config.gpu_driver = driver;
  wy_context* ctx = nullptr;
  if (wy_context_create_ex(&config, &ctx) != WY_OK || ctx == nullptr) {
    SDL_DestroyWindow(window);
    SDL_Quit();
    std::printf("HDR gate skipped: GPU context unavailable\n");
    return 77;
  }
  Populate(ctx);
  wy_surface_desc desc = {};
  wy_surface_desc_init(&desc);
  desc.native_window = window;
  desc.width = 320;
  desc.height = 200;
  wy_surface* surface = nullptr;
  const wy_status status = wy_surface_create_ex(ctx, &desc, &surface);
  wy_info info = {};
  wy_context_get_info(ctx, &info, sizeof(info));
  if (status != WY_OK || surface == nullptr) {
    std::printf("HDR gate blocked: HDR10 PQ swapchain unavailable: status=%d error=%s\n",
                static_cast<int>(status), wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 77;
  }
  if (info.output_color_space != WY_OUTPUT_COLOR_SPACE_HDR10_PQ || info.hdr != 1) {
    std::printf("HDR gate failed: info color_space=%d hdr=%u\n",
                static_cast<int>(info.output_color_space), static_cast<unsigned>(info.hdr));
    wy_surface_destroy(surface);
    wy_context_destroy(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }
  for (int frame = 0; frame < 3; ++frame) {
    if (wy_present(ctx, surface) != WY_OK) {
      std::fprintf(stderr, "HDR gate present failed: %s\n", wy_context_last_error(ctx));
      wy_surface_destroy(surface);
      wy_context_destroy(ctx);
      SDL_DestroyWindow(window);
      SDL_Quit();
      return 1;
    }
  }
  std::printf("HDR gate ok: driver=%s color_space=HDR10_PQ hdr=%u\n",
              info.driver != nullptr ? info.driver : "", static_cast<unsigned>(info.hdr));
  wy_surface_destroy(surface);
  wy_context_destroy(ctx);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}
