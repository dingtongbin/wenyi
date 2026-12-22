// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Acceptance for the packed glyph-atlas reuse path. A text node is captured,
// its content is replaced with a string that has a different glyph set and then
// restored. The restored frame must be pixel-identical to the first frame, and
// every emitted glyph must be served from the atlas without another raster
// request or upload. This pins both the CPU saving and the pixel contract.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "render/gpu/gpu_glyph_atlas.h"
#include "render/gpu/gpu_internal.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_diagnostics.h"

namespace {

struct Captured {
  std::vector<uint8_t> rgba;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  uint32_t glyphs = 0;
  uint64_t early_hits = 0;
  uint64_t uploads = 0;
};

bool Capture(wy_context* ctx, Captured* out) {
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    return false;
  }
  const uint8_t* pixels = wy_image_data(image, &out->width, &out->height, &out->stride);
  if (pixels == nullptr) {
    wy_image_release(image);
    return false;
  }
  out->rgba.assign(pixels, pixels + static_cast<size_t>(out->stride) * out->height);
  wy_image_release(image);
  wy_frame_stats stats = {};
  wy_context_get_frame_stats(ctx, &stats);
  wy_present_stats present = {};
  wy_present_stats_init(&present);
  wy_context_get_present_stats(ctx, &present);
  out->glyphs = stats.glyph_atlas_glyphs;
  out->early_hits = wenyi::gpu::State().glyph_atlas_early_hits;
  out->uploads = present.glyph_atlas_uploads;
  return true;
}

// Returns true when both images have the same dimensions and byte count.
bool Compare(const Captured& a, const Captured& b, uint32_t* max_delta, uint64_t* differing) {
  *max_delta = 0;
  *differing = 0;
  if (a.rgba.size() != b.rgba.size()) {
    return false;
  }
  for (size_t index = 0; index < a.rgba.size(); ++index) {
    const uint32_t delta = a.rgba[index] > b.rgba[index] ? a.rgba[index] - b.rgba[index]
                                                         : b.rgba[index] - a.rgba[index];
    if (delta != 0) {
      ++*differing;
      if (delta > *max_delta) {
        *max_delta = delta;
      }
    }
  }
  return true;
}

bool Check(bool condition, const char* message) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", message);
  }
  return condition;
}

bool CheckGlyphAtlasKeySeparation() {
  using wenyi::gpu::GlyphAtlasKey;
  const uint64_t base = GlyphAtlasKey(3, 0, 42, false, 21, 0, 0);
  bool ok = true;
  // Glyph ids and pixel sizes must not mix symmetrically: these pairs used to
  // collide and swap glyph bitmaps in the GPU atlas.
  ok = Check(base != GlyphAtlasKey(3, 0, 21, false, 42, 0, 0),
             "glyph id 42 at 21px differs from glyph id 21 at 42px") &&
       ok;
  ok = Check(GlyphAtlasKey(3, 0, 18, false, 21, 0, 0) != GlyphAtlasKey(3, 0, 21, false, 18, 0, 0),
             "swapped glyph id and pixel size have distinct keys") &&
       ok;
  ok = Check(GlyphAtlasKey(3, 0, 21, false, 21, 0, 0) != GlyphAtlasKey(3, 0, 18, false, 18, 0, 0),
             "equal glyph id and pixel size do not collapse to one key") &&
       ok;
  ok = Check(base != GlyphAtlasKey(4, 0, 42, false, 21, 0, 0), "font changes key") && ok;
  ok = Check(base != GlyphAtlasKey(3, 1, 42, false, 21, 0, 0), "face changes key") && ok;
  ok = Check(base != GlyphAtlasKey(3, 0, 42, true, 21, 0, 0), "codepoint mode changes key") && ok;
  ok = Check(base != GlyphAtlasKey(3, 0, 42, false, 21, 1, 0), "phase_x changes key") && ok;
  ok = Check(base != GlyphAtlasKey(3, 0, 42, false, 21, 0, 1), "phase_y changes key") && ok;
  return ok;
}

int Run(const char* driver) {
  if (!CheckGlyphAtlasKeySeparation()) {
    return 1;
  }
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 320;
  config.headless = 1;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  config.gpu_driver = driver;
  wy_context* ctx = nullptr;
  if (wy_context_create_ex(&config, &ctx) != WY_OK || ctx == nullptr) {
    std::printf("gpu text atlas reuse: driver %s unavailable\n", driver);
    return 77;
  }

  wy_style root = {};
  wy_style_init(&root, sizeof(root));
  root.background = wy_color{18, 24, 36, 255};
  root.padding[0] = 12.0f;
  root.padding[1] = 12.0f;
  root.padding[2] = 12.0f;
  root.padding[3] = 12.0f;
  wy_node_set_style(ctx, wy_context_root(ctx), &root);

  wy_text_style style = {};
  wy_text_style_init(&style);
  style.size = 18.0f;
  style.color = wy_color{235, 240, 250, 255};
  const char* original = "atlas reuse: the quick brown fox 0123456789";
  const char* alternate = "alternate: WWW MMM QQQ 9876543210";
  const wy_node node = wy_text_create(ctx, wy_context_root(ctx), original,
                                      static_cast<uint32_t>(std::strlen(original)), &style);
  if (!Check(node != 0, "text node created")) {
    wy_context_destroy(ctx);
    return 1;
  }

  Captured first;
  Captured alternate_frame;
  Captured restored;
  bool ok = Check(Capture(ctx, &first), "first capture");
  if (ok) {
    ok = Check(wy_node_set_text(ctx, node, alternate,
                                static_cast<uint32_t>(std::strlen(alternate))) == WY_OK,
               "alternate text accepted");
  }
  if (ok) {
    ok = Check(Capture(ctx, &alternate_frame), "alternate capture");
  }
  if (ok) {
    ok = Check(wy_node_set_text(ctx, node, original,
                                static_cast<uint32_t>(std::strlen(original))) == WY_OK,
               "original text restored");
  }
  if (ok) {
    ok = Check(Capture(ctx, &restored), "restored capture");
  }

  uint32_t max_delta = 0;
  uint64_t differing = 0;
  if (ok) {
    ok = Check(Compare(first, restored, &max_delta, &differing),
               "restored frame has the same dimensions");
  }
  if (ok) {
    ok = Check(first.glyphs != 0 && restored.glyphs != 0, "both frames emit atlas glyphs");
  }
  if (ok) {
    ok = Check(max_delta == 0 && differing == 0, "restored frame is byte-identical");
  }
  if (ok) {
    // Every glyph emitted by the restored frame must have been resolved by the
    // early atlas lookup: one hit per glyph, no raster request or upload.
    ok = Check(restored.early_hits - alternate_frame.early_hits == restored.glyphs,
               "every restored glyph is an atlas cache hit");
  }
  if (ok) {
    ok = Check(alternate_frame.uploads == restored.uploads,
               "restoring cached text uploads no atlas cells");
  }
  if (ok) {
    std::printf("gpu text atlas reuse: %u glyphs, %u delta, driver=%s\n", restored.glyphs,
                max_delta, driver);
  }
  wy_context_destroy(ctx);
  return ok ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  const char* driver = argc > 1 ? argv[1] : "vulkan";
  return Run(driver);
}
