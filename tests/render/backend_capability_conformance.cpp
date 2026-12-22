// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <vector>

#include "test_harness.h"
#include "wenyi/wenyi.h"

#if defined(WY_HAVE_SDL3)
#include <SDL3/SDL.h>
#endif

namespace {

constexpr uint32_t k2dCapabilities =
    WY_RENDER_CAP_2D | WY_RENDER_CAP_PATH_FILL | WY_RENDER_CAP_PATH_STROKE |
    WY_RENDER_CAP_GRADIENT | WY_RENDER_CAP_CLIP | WY_RENDER_CAP_LAYER | WY_RENDER_CAP_BLUR |
    WY_RENDER_CAP_SHADOW | WY_RENDER_CAP_IMAGE | WY_RENDER_CAP_TEXT | WY_RENDER_CAP_VIEW3D;

constexpr wy_color kBackground{12, 16, 24, 255};

enum class Feature {
  k2d,
  kPathFill,
  kPathStroke,
  kGradient,
  kClip,
  kLayer,
  kBlur,
  kShadow,
  kImage,
  kText,
};

struct FeatureCase {
  Feature feature;
  const char* name;
  uint32_t bit;
  wy_rect region;
  bool thin;
};

constexpr FeatureCase kCases[] = {
    {Feature::k2d, "2d", WY_RENDER_CAP_2D, {40.0f, 40.0f, 160.0f, 100.0f}, false},
    {Feature::kPathFill,
     "path_fill",
     WY_RENDER_CAP_PATH_FILL,
     {60.0f, 40.0f, 200.0f, 140.0f},
     false},
    {Feature::kPathStroke,
     "path_stroke",
     WY_RENDER_CAP_PATH_STROKE,
     {48.0f, 48.0f, 224.0f, 104.0f},
     true},
    {Feature::kGradient, "gradient", WY_RENDER_CAP_GRADIENT, {60.0f, 50.0f, 200.0f, 140.0f}, false},
    {Feature::kClip, "clip", WY_RENDER_CAP_CLIP, {70.0f, 60.0f, 180.0f, 120.0f}, false},
    {Feature::kLayer, "layer", WY_RENDER_CAP_LAYER, {70.0f, 60.0f, 180.0f, 120.0f}, false},
    {Feature::kBlur, "blur", WY_RENDER_CAP_BLUR, {70.0f, 60.0f, 180.0f, 120.0f}, false},
    {Feature::kShadow, "shadow", WY_RENDER_CAP_SHADOW, {72.0f, 52.0f, 168.0f, 136.0f}, false},
    {Feature::kImage, "image", WY_RENDER_CAP_IMAGE, {80.0f, 60.0f, 160.0f, 120.0f}, false},
    {Feature::kText, "text", WY_RENDER_CAP_TEXT, {52.0f, 88.0f, 220.0f, 56.0f}, true},
};

wy_context* CreateBackendContext(const char* backend_id, const char* driver, wy_status* status) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 240;
  config.headless = 1;
  config.renderer = std::string_view(backend_id) == "gpu" ? WY_RENDERER_GPU : WY_RENDERER_SOFTWARE;
  config.backend_id = backend_id;
  config.gpu_driver = driver;
  config.allow_software_fallback = 0;
  wy_context* ctx = nullptr;
  *status = wy_context_create_ex(&config, &ctx);
  return ctx;
}

wy_canvas* CreateCanvas(wy_context* ctx, wy_node* node) {
  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  *node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
  wy_style canvas_style = {};
  wy_style_init(&canvas_style, sizeof(canvas_style));
  canvas_style.position = WY_POSITION_ABSOLUTE;
  canvas_style.left.kind = WY_LENGTH_PX;
  canvas_style.top.kind = WY_LENGTH_PX;
  canvas_style.width.kind = WY_LENGTH_PX;
  canvas_style.height.kind = WY_LENGTH_PX;
  canvas_style.width.value = 320.0f;
  canvas_style.height.value = 240.0f;
  wy_node_set_style(ctx, *node, &canvas_style);
  return wy_canvas_begin(ctx, *node);
}

void BuildScene(wy_context* ctx, Feature feature) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = kBackground;
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  if (feature == Feature::k2d) {
    wy_style box_style = {};
    wy_style_init(&box_style, sizeof(box_style));
    box_style.position = WY_POSITION_ABSOLUTE;
    box_style.left.kind = WY_LENGTH_PX;
    box_style.top.kind = WY_LENGTH_PX;
    box_style.width.kind = WY_LENGTH_PX;
    box_style.height.kind = WY_LENGTH_PX;
    box_style.left.value = 40.0f;
    box_style.top.value = 40.0f;
    box_style.width.value = 160.0f;
    box_style.height.value = 100.0f;
    box_style.background = wy_color{40, 120, 220, 255};
    WY_TEST_CHECK(wy_box_create(ctx, wy_context_root(ctx), &box_style) != 0);
    return;
  }

  wy_node canvas_node = 0;
  wy_canvas* canvas = CreateCanvas(ctx, &canvas_node);
  WY_TEST_CHECK(canvas != nullptr);
  if (canvas == nullptr) {
    return;
  }

  switch (feature) {
    case Feature::kPathFill: {
      wy_canvas_begin_path(canvas);
      wy_canvas_move_to(canvas, 60.0f, 180.0f);
      wy_canvas_line_to(canvas, 160.0f, 40.0f);
      wy_canvas_line_to(canvas, 260.0f, 180.0f);
      wy_canvas_close(canvas);
      wy_canvas_fill(canvas, wy_color{240, 140, 60, 255}, WY_FILL_NONZERO);
      break;
    }
    case Feature::kPathStroke: {
      wy_stroke stroke = {};
      stroke.struct_size = sizeof(stroke);
      stroke.width = 10.0f;
      stroke.color = wy_color{60, 220, 160, 255};
      stroke.cap = WY_CAP_ROUND;
      stroke.join = WY_JOIN_ROUND;
      stroke.miter_limit = 4.0f;
      wy_canvas_begin_path(canvas);
      wy_canvas_move_to(canvas, 60.0f, 60.0f);
      wy_canvas_line_to(canvas, 160.0f, 140.0f);
      wy_canvas_line_to(canvas, 260.0f, 60.0f);
      wy_canvas_stroke(canvas, &stroke);
      break;
    }
    case Feature::kGradient: {
      wy_gradient_stop stops[2] = {{0.0f, wy_color{255, 220, 90, 255}},
                                   {1.0f, wy_color{230, 70, 150, 255}}};
      wy_gradient gradient = {};
      gradient.struct_size = sizeof(gradient);
      gradient.type = WY_GRADIENT_LINEAR;
      gradient.spread = WY_GRADIENT_PAD;
      gradient.start = wy_point{60.0f, 50.0f};
      gradient.end = wy_point{260.0f, 190.0f};
      gradient.stops = stops;
      gradient.stop_count = 2;
      wy_canvas_begin_path(canvas);
      wy_canvas_rect(canvas, wy_rect{60.0f, 50.0f, 200.0f, 140.0f}, 0.0f, 0.0f);
      wy_canvas_fill_gradient(canvas, &gradient, WY_FILL_NONZERO);
      break;
    }
    case Feature::kClip: {
      wy_canvas_save(canvas);
      wy_canvas_begin_path(canvas);
      wy_canvas_rect(canvas, wy_rect{70.0f, 60.0f, 180.0f, 120.0f}, 16.0f, 16.0f);
      wy_canvas_clip(canvas, WY_FILL_NONZERO);
      wy_canvas_begin_path(canvas);
      wy_canvas_rect(canvas, wy_rect{40.0f, 30.0f, 240.0f, 180.0f}, 0.0f, 0.0f);
      wy_canvas_fill(canvas, wy_color{120, 80, 235, 255}, WY_FILL_NONZERO);
      wy_canvas_restore(canvas);
      break;
    }
    case Feature::kLayer: {
      wy_canvas_save(canvas);
      wy_canvas_set_opacity(canvas, 0.55f);
      wy_canvas_begin_path(canvas);
      wy_canvas_rect(canvas, wy_rect{70.0f, 60.0f, 180.0f, 120.0f}, 0.0f, 0.0f);
      wy_canvas_fill(canvas, wy_color{250, 180, 60, 255}, WY_FILL_NONZERO);
      wy_canvas_restore(canvas);
      break;
    }
    case Feature::kBlur: {
      wy_canvas_save(canvas);
      wy_canvas_set_blur(canvas, 4.0f);
      wy_canvas_begin_path(canvas);
      wy_canvas_rect(canvas, wy_rect{90.0f, 70.0f, 140.0f, 100.0f}, 8.0f, 8.0f);
      wy_canvas_fill(canvas, wy_color{90, 200, 255, 255}, WY_FILL_NONZERO);
      wy_canvas_restore(canvas);
      break;
    }
    case Feature::kShadow: {
      wy_canvas_save(canvas);
      wy_canvas_set_shadow(canvas, 6.0f, 8.0f, 6.0f, wy_color{0, 0, 0, 160});
      wy_canvas_begin_path(canvas);
      wy_canvas_rect(canvas, wy_rect{80.0f, 60.0f, 140.0f, 100.0f}, 8.0f, 8.0f);
      wy_canvas_fill(canvas, wy_color{240, 120, 80, 255}, WY_FILL_NONZERO);
      wy_canvas_restore(canvas);
      break;
    }
    case Feature::kImage: {
      const uint8_t checker[16] = {255, 255, 255, 255, 20,  20,  20,  255,
                                   20,  20,  20,  255, 255, 255, 255, 255};
      wy_texture_desc texture_desc = {};
      wy_texture_desc_init(&texture_desc);
      texture_desc.pixels = checker;
      texture_desc.width = 2;
      texture_desc.height = 2;
      const wy_texture texture = wy_texture_create(ctx, &texture_desc);
      WY_TEST_CHECK(texture != 0);
      wy_canvas_draw_image(canvas, texture, wy_rect{80.0f, 60.0f, 160.0f, 120.0f}, wy_rect{},
                           wy_color{255, 255, 255, 255}, WY_IMAGE_NEAREST);
      break;
    }
    case Feature::kText: {
      wy_text_style text_style = {};
      wy_text_style_init(&text_style);
      text_style.size = 32.0f;
      text_style.color = wy_color{240, 240, 250, 255};
      wy_canvas_draw_text(canvas, "Capability", 10, wy_point{60.0f, 130.0f}, &text_style);
      break;
    }
    case Feature::k2d:
      break;
  }
  wy_canvas_end(canvas);
}

struct Raster {
  std::vector<uint8_t> rgba;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
};

struct RegionMetrics {
  double mean = 0.0;
  uint32_t maximum = 0;
  double mismatch_gt32 = 0.0;
  uint32_t content = 0;
};

bool CaptureRaster(wy_context* ctx, Raster* out) {
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    return false;
  }
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
  if (pixels == nullptr || width != 320 || height != 240 || stride < width * 4) {
    wy_image_release(image);
    return false;
  }
  out->width = width;
  out->height = height;
  out->stride = stride;
  out->rgba.assign(pixels, pixels + static_cast<size_t>(stride) * height);
  wy_image_release(image);
  return true;
}

RegionMetrics CompareRegion(const Raster& gpu, const Raster& software, wy_rect rect) {
  RegionMetrics metrics;
  const uint32_t x0 = std::max(0u, static_cast<uint32_t>(rect.x));
  const uint32_t y0 = std::max(0u, static_cast<uint32_t>(rect.y));
  const uint32_t x1 = std::min(gpu.width, static_cast<uint32_t>(rect.x + rect.w));
  const uint32_t y1 = std::min(gpu.height, static_cast<uint32_t>(rect.y + rect.h));
  uint64_t total = 0;
  uint64_t samples = 0;
  uint64_t mismatches = 0;
  for (uint32_t y = y0; y < y1; ++y) {
    const uint8_t* a = gpu.rgba.data() + static_cast<size_t>(y) * gpu.stride;
    const uint8_t* b = software.rgba.data() + static_cast<size_t>(y) * software.stride;
    for (uint32_t x = x0; x < x1; ++x) {
      const uint32_t offset = x * 4;
      const uint32_t content =
          static_cast<uint32_t>(std::abs(static_cast<int>(b[offset]) - kBackground.r)) +
          static_cast<uint32_t>(std::abs(static_cast<int>(b[offset + 1]) - kBackground.g)) +
          static_cast<uint32_t>(std::abs(static_cast<int>(b[offset + 2]) - kBackground.b));
      if (content > 24) {
        ++metrics.content;
      }
      for (uint32_t channel = 0; channel < 4; ++channel) {
        const uint32_t diff = static_cast<uint32_t>(std::abs(
            static_cast<int>(a[offset + channel]) - static_cast<int>(b[offset + channel])));
        total += diff;
        ++samples;
        metrics.maximum = std::max(metrics.maximum, diff);
        if (diff > 32) {
          ++mismatches;
        }
      }
    }
  }
  metrics.mean = samples == 0 ? 0.0 : static_cast<double>(total) / static_cast<double>(samples);
  metrics.mismatch_gt32 =
      samples == 0 ? 0.0 : static_cast<double>(mismatches) / static_cast<double>(samples);
  return metrics;
}

uint32_t ExpectedCapabilities(const char* backend_id) {
  if (std::string_view(backend_id) == "gpu") {
    return k2dCapabilities | WY_RENDER_CAP_PRESENT;
  }
  return k2dCapabilities;
}

bool RunFeature(const FeatureCase& feature_case, const char* backend_id, const char* driver,
                Raster* out) {
  wy_status status = WY_OK;
  wy_context* ctx = CreateBackendContext(backend_id, driver, &status);
  if (ctx == nullptr) {
    return false;
  }
  wy_info info = {};
  WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
  WY_TEST_CHECK_EQ(info.capabilities, ExpectedCapabilities(backend_id));
  WY_TEST_CHECK((info.capabilities & feature_case.bit) != 0);
  BuildScene(ctx, feature_case.feature);
  const bool captured = CaptureRaster(ctx, out);
  WY_TEST_CHECK(captured);
  wy_context_destroy(ctx);
  return captured;
}

bool CheckBackground(const Raster& image) {
  // A feature that fills the whole frame or leaks outside its region must fail,
  // so compare the untouched corner against the expected background directly.
  for (uint32_t y = 208; y < 240; ++y) {
    const uint8_t* row = image.rgba.data() + static_cast<size_t>(y) * image.stride;
    for (uint32_t x = 0; x < 32; ++x) {
      const uint8_t* pixel = row + x * 4;
      if (std::abs(static_cast<int>(pixel[0]) - kBackground.r) > 3 ||
          std::abs(static_cast<int>(pixel[1]) - kBackground.g) > 3 ||
          std::abs(static_cast<int>(pixel[2]) - kBackground.b) > 3) {
        std::fprintf(stderr, "background leak at %u,%u: %u,%u,%u\n", x, y, pixel[0], pixel[1],
                     pixel[2]);
        return false;
      }
    }
  }
  return true;
}

// Present support is only exercised when SDL3 is available, but the result type
// and the unavailable fallback are unconditional so the conformance driver can
// build and report "unavailable" on platforms without a windowing backend.
enum class PresentResult { kOk, kUnavailable, kFail };

#if defined(WY_HAVE_SDL3)
PresentResult CheckPresent(const char* driver) {
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    std::printf("backend capability present: SDL video unavailable\n");
    return PresentResult::kUnavailable;
  }
  SDL_Window* window = SDL_CreateWindow("wenyi capability present", 320, 240, 0);
  if (window == nullptr) {
    SDL_Quit();
    std::printf("backend capability present: window unavailable\n");
    return PresentResult::kUnavailable;
  }
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 240;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  config.gpu_driver = driver;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    SDL_DestroyWindow(window);
    SDL_Quit();
    return PresentResult::kFail;
  }
  wy_info info = {};
  bool ok = wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK &&
            (info.capabilities & WY_RENDER_CAP_PRESENT) != 0;
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = kBackground;
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.position = WY_POSITION_ABSOLUTE;
  box_style.left.kind = WY_LENGTH_PX;
  box_style.top.kind = WY_LENGTH_PX;
  box_style.width.kind = WY_LENGTH_PX;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.left.value = 40.0f;
  box_style.top.value = 40.0f;
  box_style.width.value = 160.0f;
  box_style.height.value = 100.0f;
  box_style.background = wy_color{40, 120, 220, 255};
  wy_box_create(ctx, wy_context_root(ctx), &box_style);
  wy_surface_desc desc = {};
  wy_surface_desc_init(&desc);
  desc.native_window = window;
  desc.width = 320;
  desc.height = 240;
  wy_surface* surface = nullptr;
  if (wy_surface_create_ex(ctx, &desc, &surface) != WY_OK || surface == nullptr) {
    ok = false;
  }
  if (ok) {
    wy_context_commit(ctx, WY_COMMIT_FORCE);
    ok = wy_present(ctx, surface) == WY_OK;
    wy_present_stats stats = {};
    wy_present_stats_init(&stats);
    wy_context_get_present_stats(ctx, &stats);
    ok = ok && stats.present_frames > 0 && stats.present_readbacks == 0 &&
         stats.present_downloads == 0 && stats.present_fullframe_presents > 0 &&
         stats.tile_presents == 0;
    if (!ok) {
      std::fprintf(stderr,
                   "present failed: frames=%u readbacks=%u downloads=%u fullframe=%u "
                   "tile_presents=%u\n",
                   stats.present_frames, stats.present_readbacks, stats.present_downloads,
                   stats.present_fullframe_presents, stats.tile_presents);
    }
  }
  if (surface != nullptr) {
    wy_surface_destroy(surface);
  }
  wy_context_destroy(ctx);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return ok ? PresentResult::kOk : PresentResult::kFail;
}
#else
PresentResult CheckPresent(const char*) { return PresentResult::kUnavailable; }
#endif

}  // namespace

int main(int argc, char** argv) {
  const char* driver = argc > 1 ? argv[1] : nullptr;
  wy_status status = WY_OK;
  wy_context* software_ctx = CreateBackendContext("software", nullptr, &status);
  if (software_ctx == nullptr) {
    std::fprintf(stderr, "software backend unavailable: status=%d\n", static_cast<int>(status));
    return 1;
  }
  wy_info software_info = {};
  WY_TEST_CHECK(wy_context_get_info(software_ctx, &software_info, sizeof(software_info)) == WY_OK);
  WY_TEST_CHECK_EQ(software_info.capabilities, ExpectedCapabilities("software"));
  wy_context_destroy(software_ctx);

  // Confirm the backend is usable before paying for every isolated case.
  Raster probe;
  if (!RunFeature(kCases[0], "gpu", driver, &probe)) {
    if (wenyi_test::Failures() == 0) {
      std::printf("backend capability conformance: GPU unavailable, skipped\n");
      return 77;
    }
    return 1;
  }

  bool ok = true;
  for (const FeatureCase& feature_case : kCases) {
    Raster reference;
    Raster gpu;
    if (!RunFeature(feature_case, "software", nullptr, &reference) ||
        !RunFeature(feature_case, "gpu", driver, &gpu)) {
      std::fprintf(stderr, "backend capability case failed to run: %s\n", feature_case.name);
      ok = false;
      continue;
    }
    const RegionMetrics metrics = CompareRegion(gpu, reference, feature_case.region);
    const double mean_limit = feature_case.thin ? 18.0 : 8.0;
    const double mismatch_limit = feature_case.thin ? 0.15 : 0.08;
    const uint32_t content_limit = feature_case.thin ? 24u : 128u;
    std::printf("backend capability case=%s mean=%.3f max=%u mismatch=%.4f content=%u\n",
                feature_case.name, metrics.mean, metrics.maximum, metrics.mismatch_gt32,
                metrics.content);
    if (metrics.content < content_limit || metrics.mean > mean_limit ||
        metrics.mismatch_gt32 > mismatch_limit || !CheckBackground(gpu) ||
        !CheckBackground(reference)) {
      std::fprintf(stderr, "backend capability case failed: %s\n", feature_case.name);
      ok = false;
    }
  }

  const PresentResult present = CheckPresent(driver);
  if (present == PresentResult::kFail) {
    std::fprintf(stderr, "backend capability present check failed\n");
    ok = false;
  }
  if (ok && present == PresentResult::kUnavailable) {
    std::printf("backend capability conformance: present evidence unavailable\n");
    return 77;
  }
  if (ok) {
    std::printf("backend capability conformance: isolated feature pixels + present ok\n");
  }
  return ok && wenyi_test::Failures() == 0 ? 0 : 1;
}
