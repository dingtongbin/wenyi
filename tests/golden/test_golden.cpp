// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "wenyi/wenyi.h"

namespace {

struct Raster {
  std::vector<uint8_t> pixels;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
};

Raster RenderGoldenScene() {
  Raster result;
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 480;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return result;
  }

  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{8, 12, 24, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = 640.0f;
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = 480.0f;
  wy_canvas* canvas = wy_canvas_begin(ctx, wy_canvas_create(ctx, wy_context_root(ctx), &desc));
  if (canvas == nullptr) {
    wy_context_destroy(ctx);
    return result;
  }

  wy_gradient_stop stops[2] = {{0.0f, wy_color{34, 211, 238, 255}},
                               {1.0f, wy_color{59, 130, 246, 255}}};
  wy_gradient gradient = {};
  gradient.struct_size = sizeof(gradient);
  gradient.type = WY_GRADIENT_LINEAR;
  gradient.start = wy_point{40.0f, 40.0f};
  gradient.end = wy_point{600.0f, 420.0f};
  gradient.stops = stops;
  gradient.stop_count = 2;

  wy_canvas_set_shadow(canvas, 0.0f, 12.0f, 20.0f, wy_color{0, 0, 0, 160});
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{40.0f, 40.0f, 560.0f, 96.0f}, 24.0f, 24.0f);
  wy_canvas_fill_gradient(canvas, &gradient, WY_FILL_NONZERO);
  wy_canvas_set_shadow(canvas, 0.0f, 0.0f, 0.0f, wy_color{0, 0, 0, 0});

  wy_canvas_begin_path(canvas);
  wy_canvas_circle(canvas, 220.0f, 300.0f, 112.0f);
  wy_canvas_fill(canvas, wy_color{249, 115, 22, 255}, WY_FILL_NONZERO);

  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{360.0f, 210.0f, 200.0f, 180.0f}, 32.0f, 32.0f);
  wy_canvas_fill(canvas, wy_color{16, 185, 129, 255}, WY_FILL_NONZERO);

  wy_stroke stroke = {};
  stroke.width = 3.0f;
  stroke.cap = WY_CAP_ROUND;
  stroke.join = WY_JOIN_ROUND;
  stroke.color = wy_color{255, 255, 255, 255};
  wy_canvas_begin_path(canvas);
  wy_canvas_move_to(canvas, 60.0f, 420.0f);
  wy_canvas_cubic_to(canvas, 180.0f, 360.0f, 300.0f, 470.0f, 420.0f, 410.0f);
  wy_canvas_stroke(canvas, &stroke);

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 30.0f;
  text_style.color = wy_color{255, 255, 255, 255};
  wy_canvas_draw_text(canvas, "golden raster", 13, wy_point{64.0f, 98.0f}, &text_style);
  wy_canvas_end(canvas);

  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    if (pixels != nullptr && width > 0 && height > 0) {
      result.width = width;
      result.height = height;
      result.stride = stride;
      result.pixels.assign(pixels, pixels + static_cast<size_t>(stride) * height);
    }
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
  return result;
}

bool LoadBaseline(const char* path, Raster* out) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return false;
  }
  file.seekg(0, std::ios::end);
  const std::streamoff size = file.tellg();
  file.seekg(0, std::ios::beg);
  if (size <= 0) {
    return false;
  }
  out->width = 640;
  out->height = 480;
  out->stride = 640 * 4;
  out->pixels.resize(static_cast<size_t>(size));
  file.read(reinterpret_cast<char*>(out->pixels.data()), size);
  return file.good() || file.eof();
}

bool WriteFile(const std::string& path, const std::vector<uint8_t>& pixels) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  if (!file) {
    return false;
  }
  file.write(reinterpret_cast<const char*>(pixels.data()),
             static_cast<std::streamsize>(pixels.size()));
  return file.good();
}

}  // namespace

int main(int argc, char** argv) {
  const Raster first = RenderGoldenScene();
  const Raster second = RenderGoldenScene();
  if (first.pixels.empty() || second.pixels.empty()) {
    std::fprintf(stderr, "golden render failed\n");
    return 1;
  }
  if (first.width != second.width || first.height != second.height ||
      first.stride != second.stride || first.pixels != second.pixels) {
    std::fprintf(stderr, "golden render is not deterministic\n");
    return 1;
  }
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s <baseline.rgba> [--update]\n", argv[0]);
    return 2;
  }
  const bool update = argc > 2 && std::strcmp(argv[2], "--update") == 0;
  if (update) {
    if (!WriteFile(argv[1], first.pixels)) {
      std::fprintf(stderr, "failed to write golden baseline %s\n", argv[1]);
      return 1;
    }
    std::printf("golden baseline updated: %s\n", argv[1]);
    return 0;
  }

  Raster baseline;
  if (!LoadBaseline(argv[1], &baseline) || baseline.pixels.size() != first.pixels.size()) {
    std::fprintf(stderr, "committed golden baseline missing or malformed: %s\n", argv[1]);
    return 1;
  }
  uint64_t total = 0;
  uint64_t large = 0;
  uint32_t maximum = 0;
  for (size_t index = 0; index < first.pixels.size(); ++index) {
    const uint32_t diff = static_cast<uint32_t>(
        std::abs(static_cast<int>(first.pixels[index]) - static_cast<int>(baseline.pixels[index])));
    total += diff;
    maximum = std::max(maximum, diff);
    if (diff > 8) {
      ++large;
    }
  }
  const double mean = static_cast<double>(total) / static_cast<double>(first.pixels.size());
  const double mismatch = static_cast<double>(large) / static_cast<double>(first.pixels.size());
  // A committed golden must tolerate tiny libm/AA differences across
  // compilers while still catching a real visual regression.
  if (maximum > 8 || large > static_cast<uint64_t>(first.pixels.size() / 1000)) {
    std::filesystem::create_directories("build/acceptance/REL-001");
    WriteFile("build/acceptance/REL-001/frame.rgba", first.pixels);
    WriteFile("build/acceptance/REL-001/baseline.rgba", baseline.pixels);
    std::ofstream diff("build/acceptance/REL-001/diff.json");
    diff << "{\"max\":" << maximum << ",\"mean\":" << mean << ",\"mismatch_gt8\":" << mismatch
         << "}\n";
    std::fprintf(stderr, "golden mismatch: max=%u mean=%.6f mismatch_gt8=%.6f\n", maximum, mean,
                 mismatch);
    return 1;
  }
  std::printf("golden deterministic: %ux%u, %zu bytes, max_error=%u mean=%.6f\n", first.width,
              first.height, first.pixels.size(), maximum, mean);
  return 0;
}
