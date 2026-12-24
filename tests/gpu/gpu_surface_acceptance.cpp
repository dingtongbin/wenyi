// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "wenyi/wenyi.h"

namespace {

struct Size {
  int width;
  int height;
};

bool CaptureExpectedPixel(wy_context* ctx, int x, int y, uint8_t r, uint8_t g, uint8_t b) {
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
    ok = std::abs(static_cast<int>(pixel[0]) - static_cast<int>(r)) <= 2 &&
         std::abs(static_cast<int>(pixel[1]) - static_cast<int>(g)) <= 2 &&
         std::abs(static_cast<int>(pixel[2]) - static_cast<int>(b)) <= 2;
  }
  wy_image_release(image);
  return ok;
}

bool CaptureBoxPixel(wy_context* ctx, int width, int height) {
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    std::fprintf(stderr, "capture failed: %s\n", wy_context_last_error(ctx));
    return false;
  }
  uint32_t captured_width = 0;
  uint32_t captured_height = 0;
  uint32_t stride = 0;
  const uint8_t* pixels = wy_image_data(image, &captured_width, &captured_height, &stride);
  bool ok = false;
  if (pixels != nullptr && captured_width == static_cast<uint32_t>(width) &&
      captured_height == static_cast<uint32_t>(height)) {
    const uint8_t* pixel = pixels + static_cast<std::size_t>(64) * stride + 92 * 4;
    ok = pixel[0] > 150 && pixel[1] < 150 && pixel[2] < 150;
  } else {
    std::fprintf(stderr, "capture size mismatch: got %ux%u expected %dx%d\n", captured_width,
                 captured_height, width, height);
  }
  wy_image_release(image);
  return ok;
}

}  // namespace

int main(int argc, char** argv) {
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    std::printf("surface acceptance skipped: SDL video unavailable\n");
    return 77;
  }
  SDL_Window* window = SDL_CreateWindow("wenyi surface acceptance", 320, 200, 0);
  if (window == nullptr) {
    SDL_Quit();
    std::printf("surface acceptance skipped: window unavailable\n");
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
    std::printf("surface acceptance skipped: GPU context unavailable\n");
    return 77;
  }

  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{18, 24, 38, 255};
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
  box_style.width.value = 120.0f;
  box_style.height.value = 64.0f;
  box_style.background = wy_color{220, 80, 70, 255};
  wy_box_create(ctx, wy_context_root(ctx), &box_style);

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 20.0f;
  text_style.color = wy_color{255, 255, 255, 255};
  wy_text_create(ctx, wy_context_root(ctx), "surface", 7, &text_style);

  wy_surface_desc desc = {};
  wy_surface_desc_init(&desc);
  desc.native_window = window;
  desc.width = 320;
  desc.height = 200;
  wy_surface* surface = wy_surface_create(ctx, &desc);
  if (surface == nullptr) {
    std::fprintf(stderr, "surface create failed: %s\n", wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }

  wy_present_stats before = {};
  wy_present_stats_init(&before);
  wy_context_get_present_stats(ctx, &before);

  wy_status status = WY_OK;
  constexpr int kPresentWarmup = 12;
  constexpr int kPresentFrames = 180;
  std::vector<uint64_t> present_us;
  std::vector<uint64_t> present_cpu_us;
  std::vector<uint64_t> present_wait_us;
  std::vector<uint64_t> present_encode_us;
  std::vector<uint64_t> present_submit_us;
  std::vector<uint64_t> present_acquire_us;
  present_us.reserve(kPresentFrames);
  present_cpu_us.reserve(kPresentFrames);
  present_wait_us.reserve(kPresentFrames);
  present_encode_us.reserve(kPresentFrames);
  present_submit_us.reserve(kPresentFrames);
  present_acquire_us.reserve(kPresentFrames);
  wy_present_stats stage_before = before;
  for (int frame = 0; frame < kPresentWarmup + kPresentFrames && status == WY_OK; ++frame) {
    wy_context_commit(ctx, WY_COMMIT_FORCE);
    const auto start = std::chrono::steady_clock::now();
    status = wy_present(ctx, surface);
    const auto end = std::chrono::steady_clock::now();
    wy_present_stats stage_after = {};
    wy_present_stats_init(&stage_after);
    wy_context_get_present_stats(ctx, &stage_after);
    const uint64_t encode_us = stage_after.present_encode_us - stage_before.present_encode_us;
    const uint64_t submit_us = stage_after.present_submit_us - stage_before.present_submit_us;
    const uint64_t wait_us = stage_after.present_wait_us - stage_before.present_wait_us;
    const uint64_t acquire_us =
        stage_after.present_command_acquire_us - stage_before.present_command_acquire_us;
    stage_before = stage_after;
    if (frame < kPresentWarmup) {
      continue;
    }
    present_us.push_back(static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(end - start).count()));
    present_encode_us.push_back(encode_us);
    present_submit_us.push_back(submit_us);
    present_wait_us.push_back(wait_us);
    present_acquire_us.push_back(acquire_us);
    present_cpu_us.push_back(encode_us + submit_us + acquire_us);
    if (status != WY_OK) {
      std::fprintf(stderr, "present failed: %s (%s)\n", wy_context_last_error(ctx), SDL_GetError());
    }
  }
  const auto percentile = [](std::vector<uint64_t>* samples, double fraction) -> uint64_t {
    if (samples == nullptr || samples->empty()) {
      return 0;
    }
    std::sort(samples->begin(), samples->end());
    const size_t rank =
        static_cast<size_t>(std::ceil(fraction * static_cast<double>(samples->size()))) - 1;
    return (*samples)[std::min(rank, samples->size() - 1)];
  };
  const uint64_t present_p99_us = percentile(&present_us, 0.99);
  const uint64_t present_cpu_p99_us = percentile(&present_cpu_us, 0.99);
  const uint64_t present_wait_p99_us = percentile(&present_wait_us, 0.99);
  const uint64_t present_encode_p99_us = percentile(&present_encode_us, 0.99);
  const uint64_t present_submit_p99_us = percentile(&present_submit_us, 0.99);
  const uint64_t present_acquire_p99_us = percentile(&present_acquire_us, 0.99);

  wy_present_stats present_only = {};
  wy_present_stats_init(&present_only);
  wy_context_get_present_stats(ctx, &present_only);
  constexpr uint32_t kTotalPresents = static_cast<uint32_t>(kPresentWarmup + kPresentFrames);
  const uint32_t present_frames = present_only.present_frames - before.present_frames;
  const uint32_t present_configures = present_only.present_configures - before.present_configures;
  const uint32_t frame_cache_hits = present_only.frame_cache_hits - before.frame_cache_hits;
  const uint32_t present_readbacks = present_only.present_readbacks - before.present_readbacks;
  const uint32_t present_downloads = present_only.present_downloads - before.present_downloads;
  const uint32_t gpu_readbacks = present_only.gpu_readbacks - before.gpu_readbacks;
  if (present_frames != kTotalPresents || present_configures != 0 ||
      frame_cache_hits < kPresentFrames ||
      present_only.present_attempts - before.present_attempts != kTotalPresents ||
      present_only.present_acquires - before.present_acquires != kTotalPresents ||
      present_only.present_waits - before.present_waits != kTotalPresents ||
      present_only.present_submits - before.present_submits != kTotalPresents ||
      present_readbacks != 0 || present_downloads != 0 || gpu_readbacks != 0) {
    std::fprintf(stderr,
                 "present counters invalid: frames=%u configures=%u cache_hits=%u attempts=%u "
                 "acquires=%u waits=%u submits=%u readbacks=%u downloads=%u gpu_readbacks=%u\n",
                 present_frames, present_configures, frame_cache_hits,
                 present_only.present_attempts - before.present_attempts,
                 present_only.present_acquires - before.present_acquires,
                 present_only.present_waits - before.present_waits,
                 present_only.present_submits - before.present_submits, present_readbacks,
                 present_downloads, gpu_readbacks);
    wy_surface_destroy(surface);
    wy_context_destroy(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }

  wy_present_stats before_retained = {};
  wy_present_stats_init(&before_retained);
  wy_context_get_present_stats(ctx, &before_retained);
  status = wy_present(ctx, surface);
  wy_present_stats after_retained = {};
  wy_present_stats_init(&after_retained);
  wy_context_get_present_stats(ctx, &after_retained);
  wy_frame_stats retained_frame_stats = {};
  wy_context_get_frame_stats(ctx, &retained_frame_stats);
  const bool retained_ok = status == WY_OK &&
                           after_retained.present_frames == before_retained.present_frames + 1 &&
                           after_retained.damage_pixels == before_retained.damage_pixels &&
                           after_retained.rendered_pixels == before_retained.rendered_pixels &&
                           after_retained.frame_cache_hits > before_retained.frame_cache_hits &&
                           retained_frame_stats.tile_rasterized == 0 &&
                           retained_frame_stats.tile_cache_hits == retained_frame_stats.tile_count;
  if (!retained_ok) {
    std::fprintf(stderr,
                 "retained present redrew: status=%d frames=%u->%u pixels=%llu->%llu "
                 "hits=%u->%u\n",
                 static_cast<int>(status), before_retained.present_frames,
                 after_retained.present_frames,
                 static_cast<unsigned long long>(before_retained.damage_pixels),
                 static_cast<unsigned long long>(after_retained.damage_pixels),
                 before_retained.frame_cache_hits, after_retained.frame_cache_hits);
  }

  // The retained present fast path must invalidate when the scene changes.
  root_style.background = wy_color{18, 70, 190, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  status = wy_present(ctx, surface);
  if (status != WY_OK || !CaptureExpectedPixel(ctx, 4, 4, 18, 70, 190)) {
    std::fprintf(stderr, "retained present fast-path invalidation failed: %s\n",
                 wy_context_last_error(ctx));
    wy_surface_destroy(surface);
    wy_context_destroy(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }

  const Size sizes[] = {{320, 200}, {480, 320}, {640, 360}};
  bool pixels_ok = retained_ok;
  for (const Size& size : sizes) {
    if (!SDL_SetWindowSize(window, size.width, size.height)) {
      std::fprintf(stderr, "SDL_SetWindowSize failed: %s\n", SDL_GetError());
      status = WY_ERR_GPU;
      break;
    }
    status = wy_surface_resize(surface, size.width, size.height);
    if (status != WY_OK) {
      std::fprintf(stderr, "surface resize failed: %s\n", wy_context_last_error(ctx));
      break;
    }
    wy_context_commit(ctx, WY_COMMIT_FORCE);
    status = wy_present(ctx, surface);
    if (status != WY_OK) {
      std::fprintf(stderr, "present after resize failed: %s (%s)\n", wy_context_last_error(ctx),
                   SDL_GetError());
      break;
    }
    if (!CaptureBoxPixel(ctx, size.width, size.height)) {
      std::fprintf(stderr, "presented pixel invalid at %dx%d\n", size.width, size.height);
      pixels_ok = false;
      break;
    }
  }

  wy_present_stats after = {};
  wy_present_stats_init(&after);
  wy_context_get_present_stats(ctx, &after);
  if (after.present_readbacks != 0 || after.present_downloads != 0) {
    std::fprintf(stderr, "present performed readback/download: readbacks=%u downloads=%u\n",
                 after.present_readbacks, after.present_downloads);
    pixels_ok = false;
  }
  if (after.gpu_idle_waits != 0 || after.tile_cache_bytes > after.tile_cache_capacity_bytes ||
      after.gpu_memory_bytes < after.tile_cache_bytes ||
      after.gpu_memory_bytes > after.tile_cache_capacity_bytes) {
    std::fprintf(
        stderr, "present idle/memory contract failed: idle_waits=%u cache=%llu cap=%llu mem=%llu\n",
        after.gpu_idle_waits, static_cast<unsigned long long>(after.tile_cache_bytes),
        static_cast<unsigned long long>(after.tile_cache_capacity_bytes),
        static_cast<unsigned long long>(after.gpu_memory_bytes));
    pixels_ok = false;
  }
  if (present_p99_us > 50000) {
    std::fprintf(stderr,
                 "present wall p99 exceeded: wall=%llu us cpu=%llu us wait=%llu us "
                 "encode=%llu us submit=%llu us acquire=%llu us\n",
                 static_cast<unsigned long long>(present_p99_us),
                 static_cast<unsigned long long>(present_cpu_p99_us),
                 static_cast<unsigned long long>(present_wait_p99_us),
                 static_cast<unsigned long long>(present_encode_p99_us),
                 static_cast<unsigned long long>(present_submit_p99_us),
                 static_cast<unsigned long long>(present_acquire_p99_us));
    pixels_ok = false;
  }
  if (present_cpu_p99_us > 8000) {
    std::fprintf(stderr,
                 "present CPU p99 exceeded 8 ms: cpu=%llu us encode=%llu us submit=%llu us "
                 "acquire=%llu us\n",
                 static_cast<unsigned long long>(present_cpu_p99_us),
                 static_cast<unsigned long long>(present_encode_p99_us),
                 static_cast<unsigned long long>(present_submit_p99_us),
                 static_cast<unsigned long long>(present_acquire_p99_us));
    pixels_ok = false;
  }

  wy_info info = {};
  wy_frame_stats stats = {};
  wy_context_get_info(ctx, &info, sizeof(info));
  wy_context_get_frame_stats(ctx, &stats);
  std::printf(
      "surface present status=%d renderer=%d fallback=%u frames=%llu dirty_rects=%u "
      "pixels_ok=%s retained_ok=%s present_frames=%u present_attempts=%u present_acquires=%u "
      "present_waits=%u present_submits=%u present_readbacks=%u present_downloads=%u "
      "gpu_submits=%u gpu_readbacks=%u damage_pixels=%llu rendered_pixels=%llu "
      "tiles=%u tile_hits=%u tile_misses=%u idle_waits=%u cache_bytes=%llu "
      "cache_cap=%llu gpu_mem=%llu present_p99_us=%llu present_cpu_p99_us=%llu "
      "present_wait_p99_us=%llu present_encode_p99_us=%llu present_submit_p99_us=%llu "
      "present_acquire_p99_us=%llu\n",
      static_cast<int>(status), static_cast<int>(info.renderer), info.software_fallback,
      static_cast<unsigned long long>(stats.frame_index), stats.dirty_rects,
      pixels_ok ? "true" : "false", retained_ok ? "true" : "false", after.present_frames,
      after.present_attempts, after.present_acquires, after.present_waits, after.present_submits,
      after.present_readbacks, after.present_downloads, after.gpu_submits, after.gpu_readbacks,
      static_cast<unsigned long long>(after.damage_pixels),
      static_cast<unsigned long long>(after.rendered_pixels), retained_frame_stats.tile_count,
      retained_frame_stats.tile_cache_hits, retained_frame_stats.tile_cache_misses,
      after.gpu_idle_waits, static_cast<unsigned long long>(after.tile_cache_bytes),
      static_cast<unsigned long long>(after.tile_cache_capacity_bytes),
      static_cast<unsigned long long>(after.gpu_memory_bytes),
      static_cast<unsigned long long>(present_p99_us),
      static_cast<unsigned long long>(present_cpu_p99_us),
      static_cast<unsigned long long>(present_wait_p99_us),
      static_cast<unsigned long long>(present_encode_p99_us),
      static_cast<unsigned long long>(present_submit_p99_us),
      static_cast<unsigned long long>(present_acquire_p99_us));

  wy_surface_destroy(surface);
  wy_context_destroy(ctx);
  SDL_DestroyWindow(window);
  SDL_Quit();
  if (status != WY_OK || !pixels_ok) {
    return 1;
  }
  if (info.renderer != WY_RENDERER_GPU || info.software_fallback != 0 ||
      after.present_frames < kTotalPresents || after.present_readbacks != 0 ||
      after.present_downloads != 0 || after.gpu_idle_waits != 0 ||
      after.tile_cache_bytes > after.tile_cache_capacity_bytes || after.damage_pixels == 0 ||
      after.rendered_pixels == 0) {
    return 1;
  }
  return 0;
}
