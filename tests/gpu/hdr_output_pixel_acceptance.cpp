// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <SDL3/SDL.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "gpu_internal.h"
#include "wenyi/wenyi.h"

namespace {

constexpr float kSdrWhiteNits = 203.0f;
constexpr float kPqPeakNits = 10000.0f;

float SrgbToLinear(float channel) {
  return channel <= 0.04045f ? channel / 12.92f : std::pow((channel + 0.055f) / 1.055f, 2.4f);
}

float LinearToPq(float luminance) {
  const float m1 = 2610.0f / 16384.0f;
  const float m2 = 2523.0f / 4096.0f * 128.0f;
  const float c1 = 3424.0f / 4096.0f;
  const float c2 = 2413.0f / 4096.0f * 32.0f;
  const float c3 = 2392.0f / 4096.0f * 32.0f;
  const float p = std::pow(std::fmax(luminance, 0.0f), m1);
  return std::pow((c1 + c2 * p) / (1.0f + c3 * p), m2);
}

// CPU reference for the exact conversion in gpu2d_v2_output.frag: sRGB 8-bit
// input -> linear BT.709 -> BT.2020 primaries -> PQ at 203-nit SDR white.
void ReferencePqCode(uint8_t red, uint8_t green, uint8_t blue, uint16_t out[3]) {
  const float linear[3] = {SrgbToLinear(red / 255.0f), SrgbToLinear(green / 255.0f),
                           SrgbToLinear(blue / 255.0f)};
  const float bt2020[3] = {
      linear[0] * 0.6274f + linear[1] * 0.3293f + linear[2] * 0.0433f,
      linear[0] * 0.0691f + linear[1] * 0.9195f + linear[2] * 0.0114f,
      linear[0] * 0.0164f + linear[1] * 0.0880f + linear[2] * 0.8956f,
  };
  for (int channel = 0; channel < 3; ++channel) {
    const float nits = bt2020[channel] * kSdrWhiteNits;
    const float code = LinearToPq(nits / kPqPeakNits) * 1023.0f;
    out[channel] = static_cast<uint16_t>(std::lround(std::fmax(0.0f, std::fmin(1023.0f, code))));
  }
}

struct ColorCase {
  const char* name;
  float x;
  uint8_t red;
  uint8_t green;
  uint8_t blue;
};

void Populate(wy_context* ctx) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 0, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  const ColorCase cases[] = {
      {"white", 8.0f, 255, 255, 255},
      {"red", 72.0f, 255, 0, 0},
      {"green", 136.0f, 0, 255, 0},
      {"blue", 200.0f, 0, 0, 255},
  };
  for (const ColorCase& item : cases) {
    wy_style box_style = {};
    wy_style_init(&box_style, sizeof(box_style));
    box_style.position = WY_POSITION_ABSOLUTE;
    box_style.left.kind = WY_LENGTH_PX;
    box_style.left.value = item.x;
    box_style.top.kind = WY_LENGTH_PX;
    box_style.top.value = 8.0f;
    box_style.width.kind = WY_LENGTH_PX;
    box_style.width.value = 48.0f;
    box_style.height.kind = WY_LENGTH_PX;
    box_style.height.value = 48.0f;
    box_style.background = wy_color{item.red, item.green, item.blue, 255};
    wy_box_create(ctx, wy_context_root(ctx), &box_style);
  }
}

int SampleChannel(const std::vector<uint16_t>& rgb, uint32_t width, uint32_t x, uint32_t y,
                  int channel) {
  return rgb[(static_cast<size_t>(y) * width + x) * 3 + static_cast<size_t>(channel)];
}

}  // namespace

int main(int argc, char** argv) {
  const bool offscreen = argc > 1 && std::strcmp(argv[1], "offscreen") == 0;
  const char* driver = nullptr;
  if (offscreen) {
    driver = argc > 2 ? argv[2] : "vulkan";
  } else {
    driver = argc > 1 ? argv[1] : nullptr;
  }
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    std::printf("HDR pixel gate skipped: SDL video unavailable\n");
    return 77;
  }
  SDL_Window* window = nullptr;
  if (!offscreen) {
    window = SDL_CreateWindow("wenyi HDR pixel gate", 320, 200, 0);
    if (window == nullptr) {
      SDL_Quit();
      std::printf("HDR pixel gate skipped: window unavailable\n");
      return 77;
    }
  }
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = offscreen ? 1 : 0;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  config.output_color_space =
      offscreen ? WY_OUTPUT_COLOR_SPACE_SDR_SRGB : WY_OUTPUT_COLOR_SPACE_HDR10_PQ;
  config.gpu_driver = driver;
  wy_context* ctx = nullptr;
  if (wy_context_create_ex(&config, &ctx) != WY_OK || ctx == nullptr) {
    if (window != nullptr) {
      SDL_DestroyWindow(window);
    }
    SDL_Quit();
    std::printf("HDR pixel gate skipped: GPU context unavailable\n");
    return 77;
  }
  Populate(ctx);

  std::vector<uint16_t> codes;
  uint32_t width = 0;
  uint32_t height = 0;
  SDL_GPUTextureFormat format = SDL_GPU_TEXTUREFORMAT_INVALID;
  wy_surface* surface = nullptr;
  bool captured = false;
  if (offscreen) {
    if (!wenyi::gpu::ConfigureHdrConversion(driver)) {
      std::fprintf(stderr, "HDR pixel gate failed: offscreen conversion unavailable\n");
      wy_context_destroy(ctx);
      SDL_Quit();
      return 1;
    }
    wy_context_commit(ctx, WY_COMMIT_FORCE);
    wy_image* image = nullptr;
    wy_context_capture(ctx, &image);
    if (image != nullptr) {
      wy_image_release(image);
    }
    captured = wenyi::gpu::CaptureHdrOutput(&codes, &width, &height, &format);
  } else {
    wy_surface_desc desc = {};
    wy_surface_desc_init(&desc);
    desc.native_window = window;
    desc.width = 320;
    desc.height = 200;
    const wy_status surface_status = wy_surface_create_ex(ctx, &desc, &surface);
    if (surface_status != WY_OK || surface == nullptr) {
      // HDR10 composition is a per-backend capability. A backend that cannot
      // create the swapchain is skipped explicitly, never marked as passing.
      std::printf("HDR pixel gate blocked: HDR10 PQ swapchain unavailable: status=%d error=%s\n",
                  static_cast<int>(surface_status), wy_context_last_error(ctx));
      wy_context_destroy(ctx);
      SDL_DestroyWindow(window);
      SDL_Quit();
      return 77;
    }
    wy_info info = {};
    wy_context_get_info(ctx, &info, sizeof(info));
    if (info.output_color_space != WY_OUTPUT_COLOR_SPACE_HDR10_PQ || info.hdr != 1) {
      std::fprintf(stderr, "HDR pixel gate info mismatch: color_space=%d hdr=%u\n",
                   static_cast<int>(info.output_color_space), static_cast<unsigned>(info.hdr));
      wy_surface_destroy(surface);
      wy_context_destroy(ctx);
      SDL_DestroyWindow(window);
      SDL_Quit();
      return 1;
    }
    if (wy_present(ctx, surface) != WY_OK) {
      std::fprintf(stderr, "HDR pixel gate present failed: %s\n", wy_context_last_error(ctx));
      wy_surface_destroy(surface);
      wy_context_destroy(ctx);
      SDL_DestroyWindow(window);
      SDL_Quit();
      return 1;
    }
    wy_present_stats before = {};
    wy_present_stats_init(&before);
    wy_context_get_present_stats(ctx, &before);
    for (int frame = 0; frame < 4; ++frame) {
      wy_context_commit(ctx, WY_COMMIT_FORCE);
      if (wy_present(ctx, surface) != WY_OK) {
        std::fprintf(stderr, "HDR pixel gate repeated present failed: %s\n",
                     wy_context_last_error(ctx));
        wy_surface_destroy(surface);
        wy_context_destroy(ctx);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
      }
    }
    wy_present_stats after = {};
    wy_present_stats_init(&after);
    wy_context_get_present_stats(ctx, &after);
    if (after.present_configures != before.present_configures ||
        after.present_frames - before.present_frames < 4) {
      std::fprintf(stderr, "HDR swapchain reattached per frame: configures=%u->%u frames=%u->%u\n",
                   before.present_configures, after.present_configures, before.present_frames,
                   after.present_frames);
      wy_surface_destroy(surface);
      wy_context_destroy(ctx);
      SDL_DestroyWindow(window);
      SDL_Quit();
      return 1;
    }
    captured = wenyi::gpu::CaptureHdrOutput(&codes, &width, &height, &format);
  }
  if (surface != nullptr) {
    wy_surface_destroy(surface);
  }
  wy_context_destroy(ctx);
  if (window != nullptr) {
    SDL_DestroyWindow(window);
  }
  SDL_Quit();
  if (!captured) {
    std::fprintf(stderr,
                 "HDR pixel gate failed: output capture unavailable (format=%d; expected "
                 "R10G10B10A2_UNORM=%d)\n",
                 static_cast<int>(format),
                 static_cast<int>(SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM));
    return 1;
  }

  const ColorCase cases[] = {
      {"white", 8.0f, 255, 255, 255},
      {"red", 72.0f, 255, 0, 0},
      {"green", 136.0f, 0, 255, 0},
      {"blue", 200.0f, 0, 0, 255},
  };
  bool ok = true;
  constexpr int kTolerance = 3;
  for (const ColorCase& item : cases) {
    const uint32_t sample_x = static_cast<uint32_t>(item.x + 24.0f);
    const uint32_t sample_y = 32;
    uint16_t expected[3] = {};
    ReferencePqCode(item.red, item.green, item.blue, expected);
    for (int channel = 0; channel < 3; ++channel) {
      const int actual = SampleChannel(codes, width, sample_x, sample_y, channel);
      const int difference = std::abs(actual - static_cast<int>(expected[channel]));
      std::printf("HDR pixel %s channel=%d expected=%u actual=%d diff=%d\n", item.name, channel,
                  static_cast<unsigned>(expected[channel]), actual, difference);
      if (difference > kTolerance) {
        std::fprintf(stderr, "HDR pixel gate mismatch: %s channel=%d expected=%u actual=%d\n",
                     item.name, channel, static_cast<unsigned>(expected[channel]), actual);
        ok = false;
      }
    }
  }
  // Black must encode to PQ zero, not an offset or a clamped sRGB value.
  const uint16_t black_expected[3] = {0, 0, 0};
  for (int channel = 0; channel < 3; ++channel) {
    const int actual = SampleChannel(codes, width, 300, 180, channel);
    std::printf("HDR pixel black channel=%d expected=%u actual=%d\n", channel,
                static_cast<unsigned>(black_expected[channel]), actual);
    if (std::abs(actual - static_cast<int>(black_expected[channel])) > kTolerance) {
      std::fprintf(stderr, "HDR pixel gate mismatch: black channel=%d actual=%d\n", channel,
                   actual);
      ok = false;
    }
  }
  if (!ok) {
    return 1;
  }
  std::printf("HDR pixel gate ok: format=%d PQ/BT.2020 known colors match\n",
              static_cast<int>(format));
  return 0;
}
