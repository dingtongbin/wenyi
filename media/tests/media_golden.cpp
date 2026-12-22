// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Deterministic headless software golden for MediaView type 29 using the
// test-only external media core fixture: video frame surface, transport
// controls, progress accent, 7-segment time digits and tree dump.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

namespace {

constexpr int kWidth = 320;
constexpr int kHeight = 200;

struct Raster {
  std::vector<uint8_t> pixels;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
};

struct RenderResult {
  Raster raster;
  std::string tree;
  std::string snapshot;
};

void SetFixtureCore() {
#if defined(_WIN32)
  _putenv_s("WENYI_MEDIA_CORE", WY_MEDIA_TEST_CORE_PATH);
#else
  setenv("WENYI_MEDIA_CORE", WY_MEDIA_TEST_CORE_PATH, 1);
#endif
}

RenderResult RenderMediaGolden() {
  RenderResult result;
  SetFixtureCore();
  wy_config config = {};
  wy_config_init(&config);
  config.width = kWidth;
  config.height = kHeight;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return result;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{6, 8, 12, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_style media_style = {};
  wy_style_init(&media_style, sizeof(media_style));
  media_style.position = WY_POSITION_ABSOLUTE;
  media_style.left.kind = WY_LENGTH_PX;
  media_style.left.value = 0.0f;
  media_style.top.kind = WY_LENGTH_PX;
  media_style.top.value = 0.0f;
  media_style.width.kind = WY_LENGTH_PX;
  media_style.width.value = static_cast<float>(kWidth);
  media_style.height.kind = WY_LENGTH_PX;
  media_style.height.value = static_cast<float>(kHeight);
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_MEDIA_VIEW;
  desc.parent = wy_context_root(ctx);
  desc.style = &media_style;
  wy_component view = 0;
  if (wy_component_create(ctx, &desc, &view) != WY_OK) {
    wy_context_destroy(ctx);
    return result;
  }
  if (wy_component_media_set_source(ctx, view, "test:video", 10) != WY_OK ||
      wy_component_media_play(ctx, view) != WY_OK) {
    wy_context_destroy(ctx);
    return result;
  }
  if (wy_context_frame(ctx, 0.1) != WY_OK) {
    wy_context_destroy(ctx);
    return result;
  }
  wy_buffer* tree = nullptr;
  if (wy_context_dump_tree(ctx, &tree) == WY_OK && tree != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(tree, &size);
    if (data != nullptr && size != 0) {
      result.tree.assign(data, size);
    }
    wy_buffer_release(tree);
  }
  wy_buffer* snapshot = nullptr;
  if (wy_context_snapshot_json(ctx, WY_DIAG_CORE_SCENE, 0, &snapshot) == WY_OK &&
      snapshot != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(snapshot, &size);
    if (data != nullptr && size != 0) {
      result.snapshot.assign(data, size);
    }
    wy_buffer_release(snapshot);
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

bool SaveRaster(const char* path, const Raster& raster) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  if (!file) {
    return false;
  }
  file.write(reinterpret_cast<const char*>(raster.pixels.data()),
             static_cast<std::streamsize>(raster.pixels.size()));
  return file.good();
}

bool LoadRaster(const char* path, Raster* out) {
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
  out->width = kWidth;
  out->height = kHeight;
  out->stride = kWidth * 4;
  out->pixels.resize(static_cast<size_t>(size));
  file.read(reinterpret_cast<char*>(out->pixels.data()), size);
  return file.good() || file.eof();
}

}  // namespace

int main(int argc, char** argv) {
  const RenderResult first = RenderMediaGolden();
  const RenderResult second = RenderMediaGolden();
  if (first.raster.pixels.empty() || second.raster.pixels.empty()) {
    std::fprintf(stderr, "media golden render failed\n");
    return 1;
  }
  if (first.raster.width != static_cast<uint32_t>(kWidth) ||
      first.raster.height != static_cast<uint32_t>(kHeight) ||
      first.raster.stride != static_cast<uint32_t>(kWidth * 4) ||
      first.raster.pixels != second.raster.pixels || first.tree != second.tree) {
    std::fprintf(stderr, "media golden render is not deterministic\n");
    return 1;
  }
  if (first.tree.find("\"kind\":\"canvas\"") == std::string::npos ||
      first.tree.find("\"canvas_commands\":") == std::string::npos ||
      first.snapshot.find("\"type_id\":29") == std::string::npos ||
      first.snapshot.find("MediaView") == std::string::npos) {
    std::fprintf(stderr, "media golden tree/snapshot is missing MediaView/canvas\n");
    return 1;
  }
  auto pixel = [&](int x, int y) {
    return first.raster.pixels.data() + static_cast<size_t>(y) * first.raster.stride +
           static_cast<size_t>(x) * 4;
  };
  const uint8_t* video = pixel(160, 80);
  const uint8_t* background = pixel(4, 4);
  const uint8_t* accent = pixel(67, 182);
  if (video[0] != 60 || video[1] != 170 || video[2] != 200 || video[3] != 255) {
    std::fprintf(stderr, "media golden video frame pixel mismatch: %u,%u,%u,%u\n", video[0],
                 video[1], video[2], video[3]);
    return 1;
  }
  if (background[0] != 20 || background[1] != 20 || background[2] != 24 || background[3] != 255) {
    std::fprintf(stderr, "media golden background pixel mismatch: %u,%u,%u,%u\n", background[0],
                 background[1], background[2], background[3]);
    return 1;
  }
  if (accent[0] != 64 || accent[1] != 140 || accent[2] != 255) {
    std::fprintf(stderr, "media golden progress accent pixel mismatch: %u,%u,%u\n", accent[0],
                 accent[1], accent[2]);
    return 1;
  }
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s <baseline.rgba> [--update]\n", argv[0]);
    return 2;
  }
  const bool update = argc > 2 && std::strcmp(argv[2], "--update") == 0;
  if (update) {
    const std::filesystem::path target(argv[1]);
    if (target.has_parent_path()) {
      std::filesystem::create_directories(target.parent_path());
    }
    if (!SaveRaster(argv[1], first.raster)) {
      std::fprintf(stderr, "failed to write media golden baseline %s\n", argv[1]);
      return 1;
    }
    std::printf("media golden baseline updated: %s\n", argv[1]);
    return 0;
  }
  Raster baseline;
  if (!LoadRaster(argv[1], &baseline) || baseline.pixels.size() != first.raster.pixels.size()) {
    std::fprintf(stderr, "committed media golden baseline missing or malformed: %s\n", argv[1]);
    return 1;
  }
  if (baseline.pixels != first.raster.pixels) {
    std::fprintf(stderr, "media golden differs from committed baseline: %s\n", argv[1]);
    return 1;
  }
  std::printf("media golden ok: exact baseline match, size=%ux%u tree=%zu bytes\n",
              first.raster.width, first.raster.height, first.tree.size());
  return 0;
}
