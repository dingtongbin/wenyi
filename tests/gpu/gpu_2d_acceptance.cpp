// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "wenyi/wenyi.h"

namespace {

struct Captured {
  std::vector<uint8_t> rgba;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  wy_renderer renderer = WY_RENDERER_NULL;
  uint32_t fallback = 0;
  uint32_t raster_us = 0;
  uint32_t draw_calls = 0;
  uint64_t gpu_memory_bytes = 0;
  uint64_t tile_cache_bytes = 0;
  uint64_t tile_cache_capacity_bytes = 0;
  uint32_t atlas_pages = 0;
  uint64_t atlas_bytes = 0;
  uint64_t atlas_fallbacks = 0;
  std::string driver;
};

bool Capture(wy_context* ctx, Captured* captured) {
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    std::fprintf(stderr, "capture failed: %s\n", wy_context_last_error(ctx));
    return false;
  }
  const uint8_t* pixels =
      wy_image_data(image, &captured->width, &captured->height, &captured->stride);
  if (pixels == nullptr) {
    wy_image_release(image);
    return false;
  }
  captured->rgba.assign(pixels, pixels + static_cast<size_t>(captured->stride) * captured->height);
  wy_info info = {};
  wy_context_get_info(ctx, &info, sizeof(info));
  captured->renderer = info.renderer;
  captured->fallback = info.software_fallback;
  captured->driver = info.driver != nullptr ? info.driver : "";
  wy_frame_stats stats = {};
  wy_context_get_frame_stats(ctx, &stats);
  captured->raster_us = stats.raster_us;
  captured->draw_calls = stats.draw_calls;
  wy_present_stats present = {};
  wy_present_stats_init(&present);
  wy_context_get_present_stats(ctx, &present);
  captured->gpu_memory_bytes = present.gpu_memory_bytes;
  captured->tile_cache_bytes = present.tile_cache_bytes;
  captured->tile_cache_capacity_bytes = present.tile_cache_capacity_bytes;
  captured->atlas_pages = present.glyph_atlas_pages;
  captured->atlas_bytes = present.glyph_atlas_bytes;
  captured->atlas_fallbacks = present.glyph_atlas_fallbacks;
  wy_image_release(image);
  return true;
}

void FillRect(wy_canvas* canvas, wy_rect rect, wy_color color) {
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, rect, 0.0f, 0.0f);
  wy_canvas_fill(canvas, color, WY_FILL_NONZERO);
}

void BuildScene(wy_context* ctx, int width, int height) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{12, 16, 24, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  const wy_node canvas_node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
  wy_style canvas_style = {};
  wy_style_init(&canvas_style, sizeof(canvas_style));
  canvas_style.position = WY_POSITION_ABSOLUTE;
  canvas_style.left.kind = WY_LENGTH_PX;
  canvas_style.top.kind = WY_LENGTH_PX;
  canvas_style.width.kind = WY_LENGTH_PX;
  canvas_style.height.kind = WY_LENGTH_PX;
  canvas_style.width.value = static_cast<float>(width);
  canvas_style.height.value = static_cast<float>(height);
  wy_node_set_style(ctx, canvas_node, &canvas_style);
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  if (canvas == nullptr) {
    std::fprintf(stderr, "canvas begin failed\n");
    return;
  }
  // The scene is authored in a 640x480 coordinate space. Scale it uniformly
  // into each target resolution and center the result; the resulting matrix
  // is a real translate+scale transform, not a resolution-specific redraw.
  const float scale =
      std::min(static_cast<float>(width) / 640.0f, static_cast<float>(height) / 480.0f);
  const float offset_x = (static_cast<float>(width) - 640.0f * scale) * 0.5f;
  const float offset_y = (static_cast<float>(height) - 480.0f * scale) * 0.5f;
  wy_canvas_translate(canvas, offset_x, offset_y);
  wy_canvas_scale(canvas, scale, scale);

  FillRect(canvas, wy_rect{24.0f, 24.0f, 150.0f, 82.0f}, wy_color{44, 120, 220, 255});
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{205.0f, 24.0f, 140.0f, 82.0f}, 20.0f, 20.0f);
  wy_canvas_fill(canvas, wy_color{220, 82, 72, 255}, WY_FILL_NONZERO);

  wy_gradient_stop stops[3] = {
      {0.0f, wy_color{255, 227, 92, 255}},
      {0.55f, wy_color{236, 74, 152, 255}},
      {1.0f, wy_color{60, 156, 255, 255}},
  };
  wy_gradient gradient = {};
  gradient.struct_size = sizeof(gradient);
  gradient.type = WY_GRADIENT_LINEAR;
  gradient.spread = WY_GRADIENT_PAD;
  gradient.start = wy_point{360.0f, 24.0f};
  gradient.end = wy_point{500.0f, 106.0f};
  gradient.stops = stops;
  gradient.stop_count = 3;
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{360.0f, 24.0f, 140.0f, 82.0f}, 12.0f, 12.0f);
  wy_canvas_fill_gradient(canvas, &gradient, WY_FILL_NONZERO);

  wy_stroke stroke = {};
  stroke.struct_size = sizeof(stroke);
  stroke.color = wy_color{56, 220, 160, 255};
  stroke.width = 9.0f;
  stroke.cap = WY_CAP_ROUND;
  stroke.join = WY_JOIN_ROUND;
  wy_canvas_begin_path(canvas);
  wy_canvas_move_to(canvas, 30.0f, 160.0f);
  wy_canvas_cubic_to(canvas, 90.0f, 110.0f, 170.0f, 220.0f, 240.0f, 160.0f);
  wy_canvas_stroke(canvas, &stroke);

  wy_canvas_save(canvas);
  wy_canvas_begin_path(canvas);
  wy_canvas_circle(canvas, 360.0f, 175.0f, 55.0f);
  wy_canvas_clip(canvas, WY_FILL_NONZERO);
  FillRect(canvas, wy_rect{300.0f, 120.0f, 130.0f, 110.0f}, wy_color{255, 170, 40, 255});
  wy_canvas_restore(canvas);

  wy_canvas_set_shadow(canvas, 9.0f, 9.0f, 6.0f, wy_color{255, 40, 30, 220});
  FillRect(canvas, wy_rect{520.0f, 150.0f, 80.0f, 66.0f}, wy_color{120, 220, 255, 255});
  wy_canvas_set_shadow(canvas, 0.0f, 0.0f, 0.0f, wy_color{0, 0, 0, 0});

  wy_canvas_set_blur(canvas, 5.0f);
  FillRect(canvas, wy_rect{40.0f, 250.0f, 125.0f, 60.0f}, wy_color{255, 110, 220, 235});
  wy_canvas_set_blur(canvas, 0.0f);

  wy_canvas_set_blend(canvas, WY_BLEND_MULTIPLY);
  FillRect(canvas, wy_rect{90.0f, 275.0f, 120.0f, 55.0f}, wy_color{230, 230, 80, 220});
  wy_canvas_set_blend(canvas, WY_BLEND_SRC_OVER);

  wy_gradient radial = {};
  radial.struct_size = sizeof(radial);
  radial.type = WY_GRADIENT_RADIAL;
  radial.spread = WY_GRADIENT_REFLECT;
  radial.start = wy_point{100.0f, 382.0f};
  radial.radius = 48.0f;
  radial.stops = stops;
  radial.stop_count = 3;
  wy_canvas_begin_path(canvas);
  wy_canvas_circle(canvas, 100.0f, 382.0f, 44.0f);
  wy_canvas_fill_gradient(canvas, &radial, WY_FILL_NONZERO);

  wy_canvas_begin_path(canvas);
  wy_canvas_circle(canvas, 222.0f, 382.0f, 38.0f);
  wy_canvas_circle(canvas, 222.0f, 382.0f, 19.0f);
  wy_canvas_fill(canvas, wy_color{245, 245, 245, 255}, WY_FILL_EVENODD);

  wy_gradient conic = {};
  conic.struct_size = sizeof(conic);
  conic.type = WY_GRADIENT_CONIC;
  conic.spread = WY_GRADIENT_PAD;
  conic.start = wy_point{420.0f, 405.0f};
  conic.angle = 0.35f;
  conic.stops = stops;
  conic.stop_count = 3;
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{390.0f, 382.0f, 70.0f, 46.0f}, 6.0f, 6.0f);
  wy_canvas_fill_gradient(canvas, &conic, WY_FILL_NONZERO);

  wy_canvas_save(canvas);
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{295.0f, 345.0f, 96.0f, 62.0f}, 8.0f, 8.0f);
  wy_canvas_clip(canvas, WY_FILL_NONZERO);
  FillRect(canvas, wy_rect{280.0f, 330.0f, 130.0f, 100.0f}, wy_color{120, 80, 235, 255});
  wy_canvas_restore(canvas);

  wy_stroke dashed = {};
  dashed.struct_size = sizeof(dashed);
  dashed.color = wy_color{250, 215, 80, 255};
  dashed.width = 5.0f;
  dashed.cap = WY_CAP_BUTT;
  const float dash_pattern[2] = {14.0f, 9.0f};
  dashed.dash = dash_pattern;
  dashed.dash_count = 2;
  wy_canvas_begin_path(canvas);
  wy_canvas_move_to(canvas, 420.0f, 360.0f);
  wy_canvas_line_to(canvas, 560.0f, 360.0f);
  wy_canvas_stroke(canvas, &dashed);

  const uint8_t checker[16] = {255, 255, 255, 255, 30,  30,  30,  255,
                               30,  30,  30,  255, 255, 255, 255, 255};
  wy_texture_desc texture_desc = {};
  wy_texture_desc_init(&texture_desc);
  texture_desc.pixels = checker;
  texture_desc.width = 2;
  texture_desc.height = 2;
  const wy_texture texture = wy_texture_create(ctx, &texture_desc);
  wy_canvas_draw_image(canvas, texture, wy_rect{260.0f, 260.0f, 72.0f, 72.0f},
                       wy_rect{0.0f, 0.0f, 2.0f, 2.0f}, wy_color{255, 255, 255, 255},
                       WY_IMAGE_NEAREST);

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 28.0f;
  text_style.color = wy_color{255, 255, 255, 255};
  wy_canvas_draw_text(canvas, "wenyi GPU 2D", 12, wy_point{350.0f, 290.0f}, &text_style);
  // Mixed LTR paragraph: Arabic and Hebrew runs must be reordered around the
  // CJK/Latin runs exactly as the software renderer does.
  const char mixed_ltr[] = "中文 العربية עברית café";
  text_style.size = 20.0f;
  wy_canvas_draw_text(canvas, mixed_ltr, static_cast<uint32_t>(sizeof(mixed_ltr) - 1),
                      wy_point{350.0f, 330.0f}, &text_style);
  // RTL-first paragraph with letter spacing: the paragraph level is RTL, so
  // the visual order starts with Hebrew/Arabic while CJK/Latin stay LTR.
  const char mixed_rtl[] = "العربية עברית 中文 Latin";
  text_style.size = 18.0f;
  text_style.letter_spacing = 0.5f;
  wy_canvas_draw_text(canvas, mixed_rtl, static_cast<uint32_t>(sizeof(mixed_rtl) - 1),
                      wy_point{24.0f, 240.0f}, &text_style);
  // Emoji/symbol corpus. Segoe UI Emoji is registered as a fallback face; the
  // scene keeps a Latin prefix so the region has deterministic coverage even
  // when the platform exposes only monochrome symbol glyphs.
  const char emoji_text[] = "emoji ☺ ✓ ♥ 😀 🚀";
  text_style.size = 22.0f;
  text_style.letter_spacing = 0.0f;
  wy_canvas_draw_text(canvas, emoji_text, static_cast<uint32_t>(sizeof(emoji_text) - 1),
                      wy_point{350.0f, 218.0f}, &text_style);

  wy_canvas_end(canvas);

  wy_style layer_style = {};
  wy_style_init(&layer_style, sizeof(layer_style));
  layer_style.position = WY_POSITION_ABSOLUTE;
  layer_style.left.kind = WY_LENGTH_PX;
  layer_style.top.kind = WY_LENGTH_PX;
  layer_style.left.value = 500.0f;
  layer_style.top.value = 360.0f;
  layer_style.width.kind = WY_LENGTH_PX;
  layer_style.height.kind = WY_LENGTH_PX;
  layer_style.width.value = 100.0f;
  layer_style.height.value = 70.0f;
  layer_style.background = wy_color{90, 220, 130, 255};
  layer_style.opacity = 0.65f;
  layer_style.blur_radius = 2.0f;
  layer_style.blend_mode = WY_BLEND_SCREEN;
  wy_box_create(ctx, wy_context_root(ctx), &layer_style);
}

uint32_t ContentPixels(const Captured& image, wy_rect rect) {
  const uint32_t x0 = static_cast<uint32_t>(std::max(0.0f, rect.x));
  const uint32_t y0 = static_cast<uint32_t>(std::max(0.0f, rect.y));
  const uint32_t x1 =
      static_cast<uint32_t>(std::min(static_cast<float>(image.width), rect.x + rect.w));
  const uint32_t y1 =
      static_cast<uint32_t>(std::min(static_cast<float>(image.height), rect.y + rect.h));
  uint32_t count = 0;
  for (uint32_t y = y0; y < y1; ++y) {
    const uint8_t* row = image.rgba.data() + static_cast<size_t>(y) * image.stride;
    for (uint32_t x = x0; x < x1; ++x) {
      const uint8_t* pixel = row + x * 4;
      if (pixel[0] > 24 || pixel[1] > 30 || pixel[2] > 44) {
        ++count;
      }
    }
  }
  return count;
}

struct RegionMetrics {
  double mean = 0.0;
  uint32_t maximum = 0;
  double mismatch = 0.0;
};

std::string ReferenceDriver(const std::string& driver) {
  if (driver.find("D3D12") != std::string::npos) {
    return "d3d12";
  }
  if (driver.find("Vulkan") != std::string::npos) {
    return "vulkan";
  }
  std::string safe;
  for (const char ch : driver) {
    safe.push_back((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')
                       ? ch
                       : '_');
  }
  return safe.empty() ? "unknown" : safe;
}

bool WriteReference(const char* path, const Captured& image, wy_rect rect) {
  const uint32_t x0 = static_cast<uint32_t>(std::max(0.0f, rect.x));
  const uint32_t y0 = static_cast<uint32_t>(std::max(0.0f, rect.y));
  const uint32_t width = static_cast<uint32_t>(std::min(rect.w, 4096.0f));
  const uint32_t height = static_cast<uint32_t>(std::min(rect.h, 4096.0f));
  std::ofstream out(path, std::ios::binary);
  if (!out) {
    return false;
  }
  out.write("WYGRREF1", 8);
  out.write(reinterpret_cast<const char*>(&width), sizeof(width));
  out.write(reinterpret_cast<const char*>(&height), sizeof(height));
  for (uint32_t y = 0; y < height; ++y) {
    const uint8_t* row = image.rgba.data() + static_cast<size_t>(y0 + y) * image.stride + x0 * 4;
    out.write(reinterpret_cast<const char*>(row), width * 4);
  }
  return out.good();
}

bool LoadReference(const char* path, uint32_t* width, uint32_t* height,
                   std::vector<uint8_t>* pixels) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return false;
  }
  char magic[8] = {};
  in.read(magic, sizeof(magic));
  if (in.gcount() != static_cast<std::streamsize>(sizeof(magic)) ||
      std::string(magic, sizeof(magic)) != "WYGRREF1") {
    return false;
  }
  in.read(reinterpret_cast<char*>(width), sizeof(*width));
  in.read(reinterpret_cast<char*>(height), sizeof(*height));
  if (!in || *width == 0 || *height == 0 || *width > 8192 || *height > 8192) {
    return false;
  }
  pixels->resize(static_cast<size_t>(*width) * *height * 4);
  in.read(reinterpret_cast<char*>(pixels->data()), static_cast<std::streamsize>(pixels->size()));
  return in.good();
}

RegionMetrics RegionError(const Captured& a, const Captured& b, wy_rect rect) {
  RegionMetrics metrics;
  const uint32_t x0 = static_cast<uint32_t>(std::max(0.0f, rect.x));
  const uint32_t y0 = static_cast<uint32_t>(std::max(0.0f, rect.y));
  const uint32_t x1 = static_cast<uint32_t>(std::min(static_cast<float>(a.width), rect.x + rect.w));
  const uint32_t y1 =
      static_cast<uint32_t>(std::min(static_cast<float>(a.height), rect.y + rect.h));
  uint64_t total = 0;
  uint64_t samples = 0;
  uint64_t large = 0;
  for (uint32_t y = y0; y < y1; ++y) {
    const uint8_t* row_a = a.rgba.data() + static_cast<size_t>(y) * a.stride;
    const uint8_t* row_b = b.rgba.data() + static_cast<size_t>(y) * b.stride;
    for (uint32_t x = x0; x < x1; ++x) {
      for (uint32_t channel = 0; channel < 4; ++channel) {
        const uint32_t diff = static_cast<uint32_t>(std::abs(
            static_cast<int>(row_a[x * 4 + channel]) - static_cast<int>(row_b[x * 4 + channel])));
        total += diff;
        ++samples;
        if (diff > 32) {
          ++large;
        }
        metrics.maximum = std::max(metrics.maximum, diff);
      }
    }
  }
  if (samples != 0) {
    metrics.mean = static_cast<double>(total) / static_cast<double>(samples);
    metrics.mismatch = static_cast<double>(large) / static_cast<double>(samples);
  }
  return metrics;
}

RegionMetrics ReferenceError(const uint8_t* reference, uint32_t reference_width,
                             uint32_t reference_height, const Captured& image, uint32_t x,
                             uint32_t y) {
  RegionMetrics metrics;
  uint64_t total = 0;
  uint64_t samples = 0;
  uint64_t large = 0;
  for (uint32_t row = 0; row < reference_height; ++row) {
    const uint8_t* ref = reference + static_cast<size_t>(row) * reference_width * 4;
    const uint8_t* current =
        image.rgba.data() + static_cast<size_t>(y + row) * image.stride + x * 4;
    for (uint32_t column = 0; column < reference_width * 4; ++column) {
      const uint32_t diff = static_cast<uint32_t>(
          std::abs(static_cast<int>(ref[column]) - static_cast<int>(current[column])));
      total += diff;
      ++samples;
      if (diff > 32) {
        ++large;
      }
      metrics.maximum = std::max(metrics.maximum, diff);
    }
  }
  if (samples != 0) {
    metrics.mean = static_cast<double>(total) / static_cast<double>(samples);
    metrics.mismatch = static_cast<double>(large) / static_cast<double>(samples);
  }
  return metrics;
}

void BuildAmbientShadowScene(wy_context* ctx) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{12, 16, 24, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = 64.0f;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = 48.0f;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 96.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 64.0f;
  style.background = wy_color{240, 240, 240, 255};
  style.shadow_color = wy_color{255, 40, 30, 200};
  style.shadow_offset_x = 18.0f;
  style.shadow_offset_y = 12.0f;
  style.shadow_blur = 6.0f;
  style.shadow_ambient_color = wy_color{20, 120, 255, 180};
  style.shadow_ambient_offset_x = -15.0f;
  style.shadow_ambient_offset_y = 10.0f;
  style.shadow_ambient_blur = 10.0f;
  wy_box_create(ctx, wy_context_root(ctx), &style);
}

int RunAmbientShadowParity(const char* driver) {
  wy_config gpu_config = {};
  wy_config_init(&gpu_config);
  gpu_config.width = 240;
  gpu_config.height = 160;
  gpu_config.headless = 1;
  gpu_config.renderer = WY_RENDERER_GPU;
  gpu_config.allow_software_fallback = 0;
  gpu_config.gpu_driver = driver;
  wy_context* gpu = wy_context_create(&gpu_config);
  if (gpu == nullptr) {
    std::printf("gpu unavailable; ambient shadow parity skipped\n");
    return 77;
  }
  BuildAmbientShadowScene(gpu);
  Captured gpu_image;
  const bool gpu_ok = Capture(gpu, &gpu_image);
  wy_context_destroy(gpu);
  if (!gpu_ok) {
    return 1;
  }
  wy_config cpu_config = {};
  wy_config_init(&cpu_config);
  cpu_config.width = 240;
  cpu_config.height = 160;
  cpu_config.headless = 1;
  cpu_config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* cpu = wy_context_create(&cpu_config);
  if (cpu == nullptr) {
    return 1;
  }
  BuildAmbientShadowScene(cpu);
  Captured cpu_image;
  const bool cpu_ok = Capture(cpu, &cpu_image);
  wy_context_destroy(cpu);
  if (!cpu_ok) {
    return 1;
  }
  if (gpu_image.width != cpu_image.width || gpu_image.height != cpu_image.height) {
    return 1;
  }
  uint64_t total = 0;
  uint64_t large = 0;
  uint32_t maximum = 0;
  const uint64_t samples = static_cast<uint64_t>(gpu_image.width) * gpu_image.height * 4;
  for (uint32_t y = 0; y < gpu_image.height; ++y) {
    const uint8_t* a = gpu_image.rgba.data() + static_cast<size_t>(y) * gpu_image.stride;
    const uint8_t* b = cpu_image.rgba.data() + static_cast<size_t>(y) * cpu_image.stride;
    for (uint32_t x = 0; x < gpu_image.width * 4; ++x) {
      const uint32_t diff =
          static_cast<uint32_t>(std::abs(static_cast<int>(a[x]) - static_cast<int>(b[x])));
      total += diff;
      maximum = std::max(maximum, diff);
      if (diff > 32) {
        ++large;
      }
    }
  }
  const double mean = static_cast<double>(total) / static_cast<double>(samples);
  const double mismatch = static_cast<double>(large) / static_cast<double>(samples);
  std::printf("gpu2d ambient shadow parity mean=%.3f max=%u mismatch=%.4f\n", mean, maximum,
              mismatch);
  if (mean > 6.0 || mismatch > 0.02) {
    std::fprintf(stderr, "GPU ambient shadow parity exceeded tolerance\n");
    return 1;
  }
  return 0;
}

int RunCase(const char* driver, int width, int height, bool write_reference) {
  wy_config gpu_config = {};
  wy_config_init(&gpu_config);
  gpu_config.width = width;
  gpu_config.height = height;
  gpu_config.headless = 1;
  gpu_config.renderer = WY_RENDERER_GPU;
  gpu_config.allow_software_fallback = 0;
  gpu_config.gpu_driver = driver;
  wy_context* gpu = wy_context_create(&gpu_config);
  if (gpu == nullptr) {
    std::printf("gpu unavailable; acceptance skipped for %dx%d\n", width, height);
    return 77;
  }
  BuildScene(gpu, width, height);
  Captured gpu_image;
  if (!Capture(gpu, &gpu_image)) {
    wy_context_destroy(gpu);
    return 1;
  }
  char output[192] = {};
  std::snprintf(output, sizeof(output), "build/dev/gpu2d_acceptance_%dx%d_%s.bmp", width, height,
                ReferenceDriver(gpu_image.driver).c_str());
  wy_context_capture_bmp(gpu, output);
  if (width == 640 && height == 480) {
    wy_context_capture_bmp(gpu, "build/dev/gpu2d_acceptance_gpu.bmp");
  }
  wy_context_destroy(gpu);
  if (gpu_image.fallback != 0 || gpu_image.renderer != WY_RENDERER_GPU) {
    std::fprintf(stderr, "GPU acceptance used fallback or non-GPU renderer\n");
    return 1;
  }
  if (gpu_image.draw_calls > 300 ||
      gpu_image.tile_cache_bytes > gpu_image.tile_cache_capacity_bytes ||
      gpu_image.gpu_memory_bytes > gpu_image.tile_cache_capacity_bytes) {
    std::fprintf(stderr,
                 "GPU acceptance budget failed: draw_calls=%u cache=%llu cap=%llu mem=%llu\n",
                 gpu_image.draw_calls, static_cast<unsigned long long>(gpu_image.tile_cache_bytes),
                 static_cast<unsigned long long>(gpu_image.tile_cache_capacity_bytes),
                 static_cast<unsigned long long>(gpu_image.gpu_memory_bytes));
    return 1;
  }

  wy_config cpu_config = {};
  wy_config_init(&cpu_config);
  cpu_config.width = width;
  cpu_config.height = height;
  cpu_config.headless = 1;
  cpu_config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* cpu = wy_context_create(&cpu_config);
  if (cpu == nullptr) {
    std::fprintf(stderr, "software reference context failed for %dx%d\n", width, height);
    return 1;
  }
  BuildScene(cpu, width, height);
  Captured cpu_image;
  if (!Capture(cpu, &cpu_image)) {
    wy_context_destroy(cpu);
    return 1;
  }
  char software_output[192] = {};
  std::snprintf(software_output, sizeof(software_output),
                "build/dev/gpu2d_acceptance_%dx%d_software.bmp", width, height);
  wy_context_capture_bmp(cpu, software_output);
  if (width == 640 && height == 480) {
    wy_context_capture_bmp(cpu, "build/dev/gpu2d_acceptance_software.bmp");
  }
  wy_context_destroy(cpu);

  if (gpu_image.width != cpu_image.width || gpu_image.height != cpu_image.height) {
    std::fprintf(stderr, "dimension mismatch for %dx%d\n", width, height);
    return 1;
  }
  uint64_t total = 0;
  uint64_t large = 0;
  uint32_t maximum = 0;
  std::array<uint64_t, 256> histogram = {};
  const uint64_t samples = static_cast<uint64_t>(gpu_image.width) * gpu_image.height * 4;
  for (uint32_t y = 0; y < gpu_image.height; ++y) {
    const uint8_t* a = gpu_image.rgba.data() + static_cast<size_t>(y) * gpu_image.stride;
    const uint8_t* b = cpu_image.rgba.data() + static_cast<size_t>(y) * cpu_image.stride;
    for (uint32_t x = 0; x < gpu_image.width * 4; ++x) {
      const uint32_t diff =
          static_cast<uint32_t>(std::abs(static_cast<int>(a[x]) - static_cast<int>(b[x])));
      total += diff;
      maximum = std::max(maximum, diff);
      ++histogram[diff];
      if (diff > 32) {
        ++large;
      }
    }
  }
  const double mean = static_cast<double>(total) / static_cast<double>(samples);
  const double mismatch = static_cast<double>(large) / static_cast<double>(samples);
  uint64_t cumulative = 0;
  uint32_t p99 = 0;
  const uint64_t p99_target = samples * 99 / 100;
  for (uint32_t value = 0; value < histogram.size(); ++value) {
    cumulative += histogram[value];
    if (cumulative >= p99_target) {
      p99 = value;
      break;
    }
  }
  std::printf(
      "gpu2d acceptance: driver=%s size=%ux%u mean_error=%.3f max_error=%u "
      "p99_error=%u mismatch_gt32=%.4f fallback=%u raster_us=%u draw_calls=%u "
      "cache_bytes=%llu cache_cap=%llu gpu_mem=%llu atlas_pages=%u atlas_bytes=%llu "
      "atlas_fallbacks=%llu output=%s\n",
      gpu_image.driver.c_str(), gpu_image.width, gpu_image.height, mean, maximum, p99, mismatch,
      gpu_image.fallback, gpu_image.raster_us, gpu_image.draw_calls,
      static_cast<unsigned long long>(gpu_image.tile_cache_bytes),
      static_cast<unsigned long long>(gpu_image.tile_cache_capacity_bytes),
      static_cast<unsigned long long>(gpu_image.gpu_memory_bytes), gpu_image.atlas_pages,
      static_cast<unsigned long long>(gpu_image.atlas_bytes),
      static_cast<unsigned long long>(gpu_image.atlas_fallbacks), output);

  // Feature regions are authored in the base 640x480 scene and transformed
  // with the same matrix as the scene itself.
  const float scale =
      std::min(static_cast<float>(width) / 640.0f, static_cast<float>(height) / 480.0f);
  const float offset_x = (static_cast<float>(width) - 640.0f * scale) * 0.5f;
  const float offset_y = (static_cast<float>(height) - 480.0f * scale) * 0.5f;
  const wy_rect base_regions[] = {
      {360.0f, 24.0f, 140.0f, 82.0f},   // linear gradient
      {56.0f, 338.0f, 88.0f, 88.0f},    // radial gradient
      {390.0f, 382.0f, 70.0f, 46.0f},   // conic gradient
      {300.0f, 330.0f, 96.0f, 62.0f},   // path clip
      {527.0f, 156.0f, 90.0f, 72.0f},   // shadow
      {40.0f, 250.0f, 125.0f, 60.0f},   // blur
      {350.0f, 265.0f, 210.0f, 34.0f},  // text
      {350.0f, 305.0f, 300.0f, 40.0f},  // mixed Arabic/Hebrew/CJK/Latin text
      {20.0f, 220.0f, 320.0f, 28.0f},   // RTL-first mixed text with letter spacing
      {350.0f, 195.0f, 260.0f, 30.0f},  // emoji/symbol corpus
      {260.0f, 260.0f, 72.0f, 72.0f},   // image
      {420.0f, 350.0f, 80.0f, 24.0f},   // dashed stroke
      {184.0f, 344.0f, 76.0f, 76.0f},   // even-odd donut
      {500.0f, 360.0f, 100.0f, 70.0f},  // node layer
  };
  const char* base_names[] = {"linear", "radial", "conic", "path_clip", "shadow", "blur",  "text",
                              "mixed",  "rtl",    "emoji", "image",     "dashed", "donut", "layer"};
  static_assert(
      sizeof(base_names) / sizeof(base_names[0]) == sizeof(base_regions) / sizeof(base_regions[0]),
      "reference names must match regions");
  bool regions_ok = true;
  for (size_t index = 0; index < sizeof(base_regions) / sizeof(base_regions[0]); ++index) {
    const wy_rect& base = base_regions[index];
    const wy_rect region{offset_x + base.x * scale, offset_y + base.y * scale, base.w * scale,
                         base.h * scale};
    if (ContentPixels(gpu_image, region) < 32) {
      std::fprintf(stderr, "GPU 2D feature region is empty at %dx%d: %.1f,%.1f %.1fx%.1f\n", width,
                   height, region.x, region.y, region.w, region.h);
      regions_ok = false;
      continue;
    }
    const RegionMetrics metrics = RegionError(gpu_image, cpu_image, region);
    std::printf("gpu2d region=%.1f,%.1f,%.1f,%.1f mean=%.3f max=%u mismatch=%.4f\n", region.x,
                region.y, region.w, region.h, metrics.mean, metrics.maximum, metrics.mismatch);
    // Thin strokes and text concentrate anti-aliasing on nearly every pixel,
    // so their per-region budget is wider than filled-area regions.
    const bool thin = base.w <= 120.0f && base.h <= 48.0f;
    const double mean_limit = thin ? 16.0 : 8.0;
    const double mismatch_limit = thin ? 0.12 : 0.08;
    if (metrics.mean > mean_limit || metrics.mismatch > mismatch_limit) {
      std::fprintf(stderr, "GPU 2D region exceeded tolerance at %dx%d: %.1f,%.1f %.1fx%.1f\n",
                   width, height, region.x, region.y, region.w, region.h);
      regions_ok = false;
    }
    if (width == 640 && height == 480) {
#if defined(_WIN32)
      char reference_path[512] = {};
      std::snprintf(reference_path, sizeof(reference_path),
                    "%s/tests/gpu/reference/%s_640x480_%s.rgba", WY_SOURCE_DIR,
                    ReferenceDriver(gpu_image.driver).c_str(), base_names[index]);
      if (write_reference) {
        if (!WriteReference(reference_path, gpu_image, base)) {
          std::fprintf(stderr, "failed to write GPU reference crop: %s\n", reference_path);
          regions_ok = false;
        }
      } else {
        uint32_t reference_width = 0;
        uint32_t reference_height = 0;
        std::vector<uint8_t> reference;
        if (!LoadReference(reference_path, &reference_width, &reference_height, &reference)) {
          std::fprintf(stderr, "missing GPU reference crop: %s\n", reference_path);
          regions_ok = false;
          continue;
        }
        if (reference_width != static_cast<uint32_t>(base.w) ||
            reference_height != static_cast<uint32_t>(base.h)) {
          std::fprintf(stderr, "GPU reference crop size mismatch: %s\n", reference_path);
          regions_ok = false;
          continue;
        }
        const RegionMetrics reference_metrics =
            ReferenceError(reference.data(), reference_width, reference_height, gpu_image,
                           static_cast<uint32_t>(base.x), static_cast<uint32_t>(base.y));
        std::printf("gpu2d reference=%s mean=%.3f max=%u mismatch=%.4f\n", base_names[index],
                    reference_metrics.mean, reference_metrics.maximum, reference_metrics.mismatch);
        if (reference_metrics.mean > 2.0 || reference_metrics.maximum > 64) {
          std::fprintf(stderr, "GPU reference crop drift: %s\n", reference_path);
          regions_ok = false;
        }
        // The committed crop is a GPU capture. Comparing it with the software
        // reference of the same region turns the "independent baseline review"
        // into an automated conformance check instead of trusting a
        // self-generated GPU image.
        const RegionMetrics software_metrics =
            ReferenceError(reference.data(), reference_width, reference_height, cpu_image,
                           static_cast<uint32_t>(base.x), static_cast<uint32_t>(base.y));
        std::printf("gpu2d reference-vs-software=%s mean=%.3f max=%u mismatch=%.4f\n",
                    base_names[index], software_metrics.mean, software_metrics.maximum,
                    software_metrics.mismatch);
        if (software_metrics.mean > mean_limit || software_metrics.mismatch > mismatch_limit) {
          std::fprintf(stderr, "GPU reference crop disagrees with software reference: %s\n",
                       reference_path);
          regions_ok = false;
        }
      }
#else
      (void)write_reference;
#endif
    }
  }
  if (!regions_ok || mean > 6.0 || mismatch > 0.02 || p99 > 192) {
    std::fprintf(stderr, "GPU 2D acceptance exceeded tolerance at %dx%d\n", width, height);
    return 1;
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  const char* driver = nullptr;
  bool write_reference = false;
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--write-reference") == 0) {
      write_reference = true;
    } else {
      driver = argv[index];
    }
  }
  const int parity = RunAmbientShadowParity(driver);
  if (parity != 0) {
    return parity;
  }
  const int resolutions[][2] = {{640, 480}, {1280, 720}, {1920, 1080}};
  for (const auto& resolution : resolutions) {
    const int result = RunCase(driver, resolution[0], resolution[1], write_reference);
    if (result != 0) {
      return result;
    }
  }
  return 0;
}
