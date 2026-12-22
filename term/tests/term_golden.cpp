// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Deterministic headless golden for the built-in Term component (type 27).
// Uses reverse-video and explicit SGR background cells without glyphs so the
// baseline is stable across text rasterizers while still covering Term cell
// fills, selection overlay, cursor block and palette/truecolor resolution.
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
#include "wenyi/wenyi_components.h"

namespace {

struct Raster {
  std::vector<uint8_t> pixels;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
};

struct RenderResult {
  Raster raster;
  std::string tree;
};

RenderResult RenderTermGolden() {
  RenderResult result;
  wy_config config = {};
  wy_config_init(&config);
  config.width = 160;
  config.height = 64;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return result;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{5, 6, 7, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_style term_style = {};
  wy_style_init(&term_style, sizeof(term_style));
  term_style.position = WY_POSITION_ABSOLUTE;
  term_style.left.kind = WY_LENGTH_PX;
  term_style.left.value = 0.0f;
  term_style.top.kind = WY_LENGTH_PX;
  term_style.top.value = 0.0f;
  term_style.width.kind = WY_LENGTH_PX;
  term_style.width.value = 160.0f;
  term_style.height.kind = WY_LENGTH_PX;
  term_style.height.value = 64.0f;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_TERM;
  desc.parent = wy_context_root(ctx);
  desc.style = &term_style;
  wy_component term = 0;
  if (wy_component_create(ctx, &desc, &term) != WY_OK) {
    wy_context_destroy(ctx);
    return result;
  }
  (void)wy_component_set_f64(ctx, term, WY_PROP_TERM_CELL_WIDTH, 8.0);
  (void)wy_component_set_f64(ctx, term, WY_PROP_TERM_CELL_HEIGHT, 16.0);
  (void)wy_component_set_f64(ctx, term, WY_PROP_TERM_FONT_SIZE, 14.0);
  (void)wy_context_commit(ctx, WY_COMMIT_FORCE);

  const char* payload =
      "\x1b[2J\x1b[H"
      "\x1b[48;5;236m    "
      "\x1b[48;2;1;2;3m    "
      "\x1b[0m\x1b[2;1H\x1b[7m        "
      "\x1b[0m\x1b[3;1H\x1b[48;5;196m          "
      "\x1b[0m\x1b[4;3H";
  (void)wy_component_term_write(ctx, term, payload, static_cast<uint32_t>(std::strlen(payload)));
  (void)wy_component_term_set_selection(ctx, term, 0, 0, 0, 8);
  (void)wy_context_commit(ctx, WY_COMMIT_FORCE);

  wy_buffer* tree = nullptr;
  if (wy_context_dump_tree(ctx, &tree) == WY_OK && tree != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(tree, &size);
    if (data != nullptr && size != 0) {
      result.tree.assign(data, size);
    }
    wy_buffer_release(tree);
  }

  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    if (pixels != nullptr && width > 0 && height > 0) {
      result.raster.width = width;
      result.raster.height = height;
      result.raster.stride = stride;
      result.raster.pixels.assign(pixels, pixels + static_cast<size_t>(stride) * height);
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
  out->width = 160;
  out->height = 64;
  out->stride = 160 * 4;
  out->pixels.resize(static_cast<size_t>(size));
  file.read(reinterpret_cast<char*>(out->pixels.data()), size);
  return file.good() || file.eof();
}

bool WriteFile(const std::string& path, const std::vector<uint8_t>& pixels) {
  const std::filesystem::path target(path);
  if (target.has_parent_path()) {
    std::filesystem::create_directories(target.parent_path());
  }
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
  const RenderResult first = RenderTermGolden();
  const RenderResult second = RenderTermGolden();
  if (first.raster.pixels.empty() || second.raster.pixels.empty()) {
    std::fprintf(stderr, "term golden render failed\n");
    return 1;
  }
  if (first.raster.width != second.raster.width || first.raster.height != second.raster.height ||
      first.raster.stride != second.raster.stride || first.raster.pixels != second.raster.pixels ||
      first.tree != second.tree) {
    std::fprintf(stderr, "term golden render is not deterministic\n");
    return 1;
  }
  if (first.tree.find("\"kind\":\"canvas\"") == std::string::npos ||
      first.tree.find("\"paint\":") == std::string::npos || first.tree.size() < 1024) {
    std::fprintf(stderr, "term golden tree dump is missing the terminal canvas node\n");
    return 1;
  }
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s <baseline.rgba> [--update]\n", argv[0]);
    return 2;
  }
  const bool update = argc > 2 && std::strcmp(argv[2], "--update") == 0;
  if (update) {
    if (!WriteFile(argv[1], first.raster.pixels)) {
      std::fprintf(stderr, "failed to write term golden baseline %s\n", argv[1]);
      return 1;
    }
    std::printf("term golden baseline updated: %s\n", argv[1]);
    return 0;
  }
  Raster baseline;
  if (!LoadBaseline(argv[1], &baseline) || baseline.pixels.size() != first.raster.pixels.size()) {
    std::fprintf(stderr, "committed term golden baseline missing or malformed: %s\n", argv[1]);
    return 1;
  }
  uint64_t total = 0;
  uint64_t large = 0;
  uint32_t maximum = 0;
  for (size_t index = 0; index < first.raster.pixels.size(); ++index) {
    const uint32_t diff = static_cast<uint32_t>(std::abs(
        static_cast<int>(first.raster.pixels[index]) - static_cast<int>(baseline.pixels[index])));
    total += diff;
    maximum = std::max(maximum, diff);
    if (diff > 8) {
      ++large;
    }
  }
  const double mean = static_cast<double>(total) / static_cast<double>(first.raster.pixels.size());
  const double mismatch =
      static_cast<double>(large) / static_cast<double>(first.raster.pixels.size());
  if (maximum > 8 || large > static_cast<uint64_t>(first.raster.pixels.size() / 1000)) {
    std::filesystem::create_directories("build/acceptance/TERM-001");
    WriteFile("build/acceptance/TERM-001/frame.rgba", first.raster.pixels);
    WriteFile("build/acceptance/TERM-001/baseline.rgba", baseline.pixels);
    std::ofstream diff("build/acceptance/TERM-001/diff.json");
    diff << "{\"max\":" << maximum << ",\"mean\":" << mean << ",\"mismatch_gt8\":" << mismatch
         << "}\n";
    std::fprintf(stderr, "term golden mismatch: max=%u mean=%.6f mismatch_gt8=%.6f\n", maximum,
                 mean, mismatch);
    return 1;
  }
  std::printf("term golden ok: max=%u mean=%.6f size=%ux%u tree=%zu bytes\n", maximum, mean,
              first.raster.width, first.raster.height, first.tree.size());
  return 0;
}
