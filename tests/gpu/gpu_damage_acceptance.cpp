// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "wenyi/wenyi.h"

namespace {

struct Captured {
  std::vector<uint8_t> rgba;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
};

struct Scene {
  wy_node a = 0;
  wy_node b = 0;
  wy_node c = 0;
  wy_node c_child = 0;
};

bool Capture(wy_context* ctx, Captured* out) {
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    std::fprintf(stderr, "capture failed: %s\n", wy_context_last_error(ctx));
    return false;
  }
  const uint8_t* pixels = wy_image_data(image, &out->width, &out->height, &out->stride);
  if (pixels == nullptr) {
    wy_image_release(image);
    return false;
  }
  out->rgba.assign(pixels, pixels + static_cast<std::size_t>(out->stride) * out->height);
  wy_image_release(image);
  return true;
}

uint32_t DamageCount(wy_context* ctx) { return wy_context_get_damage_rects(ctx, nullptr, 0); }

const uint8_t* PixelAt(const Captured& image, uint32_t x, uint32_t y) {
  return image.rgba.data() + static_cast<std::size_t>(y) * image.stride + x * 4;
}

bool SamePixels(const Captured& a, const Captured& b) {
  return a.width == b.width && a.height == b.height && a.stride == b.stride && a.rgba == b.rgba;
}

void ReportDifference(const Captured& a, const Captured& b) {
  if (a.width != b.width || a.height != b.height || a.stride != b.stride) {
    std::fprintf(stderr, "dimension mismatch\n");
    return;
  }
  size_t differences = 0;
  int max_error = 0;
  for (uint32_t y = 0; y < a.height; ++y) {
    for (uint32_t x = 0; x < a.width; ++x) {
      const uint8_t* pa = PixelAt(a, x, y);
      const uint8_t* pb = PixelAt(b, x, y);
      if (std::memcmp(pa, pb, 4) != 0) {
        if (differences == 0) {
          std::fprintf(stderr, "first diff at %u,%u: %u,%u,%u,%u vs %u,%u,%u,%u\n", x, y, pa[0],
                       pa[1], pa[2], pa[3], pb[0], pb[1], pb[2], pb[3]);
        }
        ++differences;
        for (int channel = 0; channel < 4; ++channel) {
          max_error = std::max(
              max_error, std::abs(static_cast<int>(pa[channel]) - static_cast<int>(pb[channel])));
        }
      }
    }
  }
  std::fprintf(stderr, "differences=%zu max_error=%d\n", differences, max_error);
}

bool RectContains(const wy_rect& rect, float x, float y) {
  return x >= rect.x && y >= rect.y && x < rect.x + rect.w && y < rect.y + rect.h;
}

wy_style MakeBoxStyle(float x, float y, float width, float height, wy_color color, bool shadow) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = x;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = y;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = width;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = height;
  style.background = color;
  if (shadow) {
    style.shadow_color = wy_color{0, 0, 0, 180};
    style.shadow_offset_x = 6.0f;
    style.shadow_offset_y = 6.0f;
    style.shadow_blur = 8.0f;
  }
  return style;
}

Scene BuildScene(wy_context* ctx, wy_color a_color, wy_color b_color, float c_opacity = 0.75f,
                 float c_blur = 0.0f, bool c_clip = false, float c_child_width = 0.0f) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{16, 22, 36, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  Scene scene;
  // A translucent surface spanning the gap between the two changed boxes.
  // With a single union scissor it would be composited twice in the gap and
  // change pixels that no command touched.
  wy_style overlay_style = {};
  wy_style_init(&overlay_style, sizeof(overlay_style));
  overlay_style.position = WY_POSITION_ABSOLUTE;
  overlay_style.left.kind = WY_LENGTH_PX;
  overlay_style.width.kind = WY_LENGTH_PX;
  overlay_style.height.kind = WY_LENGTH_PX;
  overlay_style.width.value = 500.0f;
  overlay_style.height.value = 300.0f;
  overlay_style.background = wy_color{80, 100, 140, 80};
  wy_box_create(ctx, wy_context_root(ctx), &overlay_style);

  const wy_style a_style = MakeBoxStyle(40.0f, 40.0f, 100.0f, 70.0f, a_color, true);
  scene.a = wy_box_create(ctx, wy_context_root(ctx), &a_style);
  const wy_style b_style = MakeBoxStyle(300.0f, 80.0f, 120.0f, 90.0f, b_color, false);
  scene.b = wy_box_create(ctx, wy_context_root(ctx), &b_style);
  const wy_style c_style =
      MakeBoxStyle(100.0f, 250.0f, 180.0f, 120.0f, wy_color{70, 130, 220, 255}, false);
  wy_style c_with_opacity = c_style;
  c_with_opacity.opacity = c_opacity;
  c_with_opacity.blur_radius = c_blur;
  if (c_clip) {
    c_with_opacity.overflow_x = WY_OVERFLOW_HIDDEN;
    c_with_opacity.overflow_y = WY_OVERFLOW_HIDDEN;
  }
  scene.c = wy_box_create(ctx, wy_context_root(ctx), &c_with_opacity);
  if (c_clip) {
    wy_style child =
        MakeBoxStyle(20.0f, 20.0f, c_child_width, 60.0f, wy_color{235, 190, 60, 255}, false);
    scene.c_child = wy_box_create(ctx, scene.c, &child);
  }
  return scene;
}

bool SetBox(wy_context* ctx, wy_node node, const wy_style& style) {
  return node != 0 && wy_node_set_style(ctx, node, &style) == WY_OK;
}

bool RunClipDamageTest(const wy_config& config) {
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::fprintf(stderr, "clip damage context failed\n");
    return false;
  }
  const wy_color yellow{235, 190, 60, 255};
  Scene scene = BuildScene(ctx, wy_color{245, 120, 40, 255}, yellow, 0.75f, 0.0f, true, 40.0f);
  Captured base;
  if (scene.c_child == 0 || !Capture(ctx, &base)) {
    wy_context_destroy(ctx);
    std::fprintf(stderr, "clip damage baseline failed\n");
    return false;
  }
  wy_present_stats base_stats = {};
  wy_present_stats_init(&base_stats);
  wy_context_get_present_stats(ctx, &base_stats);

  const wy_style wider_child = MakeBoxStyle(20.0f, 20.0f, 140.0f, 60.0f, yellow, false);
  if (!SetBox(ctx, scene.c_child, wider_child)) {
    wy_context_destroy(ctx);
    return false;
  }
  Captured changed;
  if (!Capture(ctx, &changed)) {
    wy_context_destroy(ctx);
    std::fprintf(stderr, "clip damage capture failed\n");
    return false;
  }
  wy_present_stats stats = {};
  wy_present_stats_init(&stats);
  wy_context_get_present_stats(ctx, &stats);
  wy_rect damage = {};
  const uint32_t count = wy_context_get_damage_rects(ctx, &damage, 1);
  const uint64_t pixels = stats.damage_pixels - base_stats.damage_pixels;
  bool ok = count > 0 && RectContains(damage, 130.0f, 300.0f) && pixels > 0 &&
            pixels < static_cast<uint64_t>(config.width) * config.height / 2 &&
            std::memcmp(PixelAt(changed, 200, 300), PixelAt(base, 200, 300), 4) != 0;
  if (ok) {
    wy_context* reference = wy_context_create(&config);
    Scene reference_scene =
        reference == nullptr
            ? Scene{}
            : BuildScene(reference, wy_color{245, 120, 40, 255}, yellow, 0.75f, 0.0f, true, 140.0f);
    Captured reference_image;
    ok = reference_scene.c_child != 0 && Capture(reference, &reference_image) &&
         SamePixels(changed, reference_image);
    if (!ok) {
      std::fprintf(stderr, "clip damage differs from clean full render\n");
    }
    wy_context_destroy(reference);
  }
  if (!ok) {
    std::fprintf(
        stderr, "clip damage not localized: count=%u rect=%.1f,%.1f %.1fx%.1f pixels=%llu\n", count,
        damage.x, damage.y, damage.w, damage.h, static_cast<unsigned long long>(pixels));
  } else {
    std::printf("clip damage acceptance ok: count=%u pixels=%llu\n", count,
                static_cast<unsigned long long>(pixels));
  }
  wy_context_destroy(ctx);
  return ok;
}

bool RunTextDamageTest(const wy_config& config) {
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return false;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{16, 22, 36, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 28.0f;
  text_style.color = wy_color{245, 245, 245, 255};
  const wy_node first = wy_text_create(ctx, wy_context_root(ctx), "AAAA", 4, &text_style);
  const wy_node second = wy_text_create(ctx, wy_context_root(ctx), "BBBB", 4, &text_style);
  wy_style box = {};
  wy_style_init(&box, sizeof(box));
  box.position = WY_POSITION_ABSOLUTE;
  box.left.kind = WY_LENGTH_PX;
  box.left.value = 400.0f;
  box.top.kind = WY_LENGTH_PX;
  box.top.value = 180.0f;
  box.width.kind = WY_LENGTH_PX;
  box.width.value = 160.0f;
  box.height.kind = WY_LENGTH_PX;
  box.height.value = 40.0f;
  if (first == 0 || second == 0 || wy_node_set_style(ctx, first, &box) != WY_OK ||
      wy_node_set_style(ctx, second, &box) != WY_OK ||
      wy_node_set_visible(ctx, second, 0) != WY_OK) {
    wy_context_destroy(ctx);
    return false;
  }
  Captured base;
  if (!Capture(ctx, &base)) {
    wy_context_destroy(ctx);
    return false;
  }
  wy_present_stats base_stats = {};
  wy_present_stats_init(&base_stats);
  wy_context_get_present_stats(ctx, &base_stats);
  if (wy_node_set_visible(ctx, first, 0) != WY_OK || wy_node_set_visible(ctx, second, 1) != WY_OK) {
    wy_context_destroy(ctx);
    return false;
  }
  Captured changed;
  if (!Capture(ctx, &changed)) {
    wy_context_destroy(ctx);
    return false;
  }
  wy_present_stats stats = {};
  wy_present_stats_init(&stats);
  wy_context_get_present_stats(ctx, &stats);
  wy_rect damage = {};
  const uint32_t count = wy_context_get_damage_rects(ctx, &damage, 1);
  const uint64_t pixels = stats.damage_pixels - base_stats.damage_pixels;
  bool ok = count > 0 && RectContains(damage, 400.0f, 180.0f) && pixels > 0 &&
            pixels < static_cast<uint64_t>(config.width) * config.height / 2;
  if (ok) {
    wy_context* reference = wy_context_create(&config);
    if (reference == nullptr) {
      ok = false;
    } else {
      wy_style ref_root = {};
      wy_style_init(&ref_root, sizeof(ref_root));
      ref_root.background = wy_color{16, 22, 36, 255};
      wy_node_set_style(reference, wy_context_root(reference), &ref_root);
      const wy_node ref_first =
          wy_text_create(reference, wy_context_root(reference), "AAAA", 4, &text_style);
      const wy_node ref_second =
          wy_text_create(reference, wy_context_root(reference), "BBBB", 4, &text_style);
      wy_node_set_style(reference, ref_first, &box);
      wy_node_set_style(reference, ref_second, &box);
      wy_node_set_visible(reference, ref_first, 0);
      Captured reference_image;
      ok = ref_first != 0 && ref_second != 0 && Capture(reference, &reference_image) &&
           SamePixels(changed, reference_image);
      if (!ok) {
        std::fprintf(stderr, "text damage differs from clean full render\n");
      }
      wy_context_destroy(reference);
    }
  }
  if (!ok) {
    std::fprintf(
        stderr, "text damage not localized: count=%u rect=%.1f,%.1f %.1fx%.1f pixels=%llu\n", count,
        damage.x, damage.y, damage.w, damage.h, static_cast<unsigned long long>(pixels));
  } else {
    std::printf("text damage acceptance ok: count=%u pixels=%llu\n", count,
                static_cast<unsigned long long>(pixels));
  }
  wy_context_destroy(ctx);
  return ok;
}

bool RunImageDamageTest(const wy_config& config) {
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return false;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{16, 22, 36, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  std::vector<uint8_t> red(8 * 8 * 4);
  std::vector<uint8_t> blue(8 * 8 * 4);
  for (size_t pixel = 0; pixel < red.size(); pixel += 4) {
    red[pixel + 0] = 230;
    red[pixel + 3] = 255;
    blue[pixel + 2] = 230;
    blue[pixel + 3] = 255;
  }
  wy_texture_desc desc = {};
  wy_texture_desc_init(&desc);
  desc.width = 8;
  desc.height = 8;
  desc.stride = 8 * 4;
  desc.format = WY_TEXTURE_RGBA8_UNORM;
  desc.pixels = red.data();
  const wy_texture red_texture = wy_texture_create(ctx, &desc);
  desc.pixels = blue.data();
  const wy_texture blue_texture = wy_texture_create(ctx, &desc);
  const wy_node first = wy_image_node_create(ctx, wy_context_root(ctx), red_texture,
                                             wy_rect{0, 0, 8, 8}, WY_FIT_STRETCH);
  const wy_node second = wy_image_node_create(ctx, wy_context_root(ctx), blue_texture,
                                              wy_rect{0, 0, 8, 8}, WY_FIT_STRETCH);
  wy_style box = {};
  wy_style_init(&box, sizeof(box));
  box.position = WY_POSITION_ABSOLUTE;
  box.left.kind = WY_LENGTH_PX;
  box.left.value = 400.0f;
  box.top.kind = WY_LENGTH_PX;
  box.top.value = 320.0f;
  box.width.kind = WY_LENGTH_PX;
  box.width.value = 64.0f;
  box.height.kind = WY_LENGTH_PX;
  box.height.value = 64.0f;
  if (red_texture == 0 || blue_texture == 0 || first == 0 || second == 0 ||
      wy_node_set_style(ctx, first, &box) != WY_OK ||
      wy_node_set_style(ctx, second, &box) != WY_OK ||
      wy_node_set_visible(ctx, second, 0) != WY_OK) {
    wy_context_destroy(ctx);
    return false;
  }
  Captured base;
  if (!Capture(ctx, &base)) {
    wy_context_destroy(ctx);
    return false;
  }
  wy_present_stats base_stats = {};
  wy_present_stats_init(&base_stats);
  wy_context_get_present_stats(ctx, &base_stats);
  if (wy_node_set_visible(ctx, first, 0) != WY_OK || wy_node_set_visible(ctx, second, 1) != WY_OK) {
    wy_context_destroy(ctx);
    return false;
  }
  Captured changed;
  if (!Capture(ctx, &changed)) {
    wy_context_destroy(ctx);
    return false;
  }
  wy_present_stats stats = {};
  wy_present_stats_init(&stats);
  wy_context_get_present_stats(ctx, &stats);
  wy_rect damage = {};
  const uint32_t count = wy_context_get_damage_rects(ctx, &damage, 1);
  const uint64_t pixels = stats.damage_pixels - base_stats.damage_pixels;
  bool ok = count > 0 && RectContains(damage, 410.0f, 330.0f) && pixels > 0 &&
            pixels < static_cast<uint64_t>(config.width) * config.height / 2 &&
            std::memcmp(PixelAt(changed, 410, 330), PixelAt(base, 410, 330), 4) != 0;
  if (ok) {
    wy_context* reference = wy_context_create(&config);
    if (reference == nullptr) {
      ok = false;
    } else {
      wy_style ref_root = {};
      wy_style_init(&ref_root, sizeof(ref_root));
      ref_root.background = wy_color{16, 22, 36, 255};
      wy_node_set_style(reference, wy_context_root(reference), &ref_root);
      wy_texture_desc ref_desc = {};
      wy_texture_desc_init(&ref_desc);
      ref_desc.width = 8;
      ref_desc.height = 8;
      ref_desc.stride = 8 * 4;
      ref_desc.format = WY_TEXTURE_RGBA8_UNORM;
      ref_desc.pixels = red.data();
      const wy_texture ref_red = wy_texture_create(reference, &ref_desc);
      ref_desc.pixels = blue.data();
      const wy_texture ref_blue = wy_texture_create(reference, &ref_desc);
      const wy_node ref_first = wy_image_node_create(reference, wy_context_root(reference), ref_red,
                                                     wy_rect{0, 0, 8, 8}, WY_FIT_STRETCH);
      const wy_node ref_second = wy_image_node_create(
          reference, wy_context_root(reference), ref_blue, wy_rect{0, 0, 8, 8}, WY_FIT_STRETCH);
      wy_node_set_style(reference, ref_first, &box);
      wy_node_set_style(reference, ref_second, &box);
      wy_node_set_visible(reference, ref_first, 0);
      Captured reference_image;
      ok = ref_first != 0 && ref_second != 0 && Capture(reference, &reference_image) &&
           SamePixels(changed, reference_image);
      if (!ok) {
        std::fprintf(stderr, "image damage differs from clean full render\n");
      }
      wy_context_destroy(reference);
    }
  }
  if (!ok) {
    std::fprintf(
        stderr, "image damage not localized: count=%u rect=%.1f,%.1f %.1fx%.1f pixels=%llu\n",
        count, damage.x, damage.y, damage.w, damage.h, static_cast<unsigned long long>(pixels));
  } else {
    std::printf("image damage acceptance ok: count=%u pixels=%llu\n", count,
                static_cast<unsigned long long>(pixels));
  }
  wy_context_destroy(ctx);
  return ok;
}

}  // namespace

int main(int argc, char** argv) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 480;
  config.headless = 1;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  config.gpu_driver = argc > 1 ? argv[1] : nullptr;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::printf("gpu damage acceptance skipped: GPU unavailable\n");
    return 77;
  }

  const wy_color red{220, 70, 60, 255};
  const wy_color green{60, 180, 90, 255};
  const wy_color blue{60, 140, 230, 255};
  const wy_color orange{245, 120, 40, 255};
  const wy_color yellow{235, 190, 60, 255};
  Scene scene = BuildScene(ctx, red, green);
  if (scene.a == 0 || scene.b == 0 || scene.c == 0) {
    wy_context_destroy(ctx);
    return 1;
  }

  Captured first;
  if (!Capture(ctx, &first)) {
    wy_context_destroy(ctx);
    return 1;
  }
  wy_present_stats first_stats = {};
  wy_present_stats_init(&first_stats);
  wy_context_get_present_stats(ctx, &first_stats);
  const uint32_t first_damage = DamageCount(ctx);

  Captured cached;
  if (!Capture(ctx, &cached)) {
    wy_context_destroy(ctx);
    return 1;
  }
  wy_present_stats cached_stats = {};
  wy_present_stats_init(&cached_stats);
  wy_context_get_present_stats(ctx, &cached_stats);
  const uint32_t cached_damage = DamageCount(ctx);
  if (cached_damage != 0 || !SamePixels(cached, first) ||
      cached_stats.frame_cache_hits <= first_stats.frame_cache_hits) {
    std::fprintf(stderr, "cached frame mismatch: damage=%u hits=%u->%u\n", cached_damage,
                 first_stats.frame_cache_hits, cached_stats.frame_cache_hits);
    wy_context_destroy(ctx);
    return 1;
  }

  const wy_style changed_a_style = MakeBoxStyle(40.0f, 40.0f, 100.0f, 70.0f, blue, true);
  if (!SetBox(ctx, scene.a, changed_a_style)) {
    wy_context_destroy(ctx);
    return 1;
  }
  Captured changed_image;
  if (!Capture(ctx, &changed_image)) {
    wy_context_destroy(ctx);
    return 1;
  }
  wy_present_stats changed_stats = {};
  wy_present_stats_init(&changed_stats);
  wy_context_get_present_stats(ctx, &changed_stats);
  const uint32_t changed_damage = DamageCount(ctx);
  wy_rect damage = {};
  wy_context_get_damage_rects(ctx, &damage, 1);
  if (changed_damage == 0 || damage.w <= 0.0f || damage.h <= 0.0f ||
      damage.w >= static_cast<float>(config.width) ||
      damage.h >= static_cast<float>(config.height) || !RectContains(damage, 90.0f, 75.0f)) {
    std::fprintf(stderr, "damage was not localized: count=%u rect=%.1f,%.1f %.1fx%.1f\n",
                 changed_damage, damage.x, damage.y, damage.w, damage.h);
    wy_context_destroy(ctx);
    return 1;
  }
  const uint64_t damage_pixels = changed_stats.damage_pixels - first_stats.damage_pixels;
  if (damage_pixels == 0 ||
      damage_pixels >= static_cast<uint64_t>(config.width) * config.height / 2) {
    std::fprintf(stderr, "damage pixel count is not localized: %llu\n",
                 static_cast<unsigned long long>(damage_pixels));
    wy_context_destroy(ctx);
    return 1;
  }
  if (std::memcmp(PixelAt(changed_image, 90, 75), PixelAt(first, 90, 75), 4) == 0) {
    std::fprintf(stderr, "changed pixel was not updated\n");
    wy_context_destroy(ctx);
    return 1;
  }
  if (std::memcmp(PixelAt(changed_image, 500, 400), PixelAt(first, 500, 400), 4) != 0) {
    std::fprintf(stderr, "unchanged pixel was invalidated\n");
    wy_context_destroy(ctx);
    return 1;
  }
  if (std::memcmp(PixelAt(changed_image, 250, 220), PixelAt(first, 250, 220), 4) != 0) {
    std::fprintf(stderr, "translucent gap pixel was double-composited\n");
    wy_context_destroy(ctx);
    return 1;
  }
  if (changed_stats.present_readbacks != 0 || changed_stats.present_downloads != 0) {
    std::fprintf(stderr, "present path read back: readbacks=%u downloads=%u\n",
                 changed_stats.present_readbacks, changed_stats.present_downloads);
    wy_context_destroy(ctx);
    return 1;
  }

  // Two disjoint changes must produce one conservative union rect that covers
  // both regions and remains smaller than the full frame.
  const wy_style changed_b_style = MakeBoxStyle(300.0f, 80.0f, 120.0f, 90.0f, yellow, false);
  const wy_style multi_a_style = MakeBoxStyle(40.0f, 40.0f, 100.0f, 70.0f, orange, true);
  if (!SetBox(ctx, scene.a, multi_a_style) || !SetBox(ctx, scene.b, changed_b_style)) {
    wy_context_destroy(ctx);
    return 1;
  }
  Captured multi;
  if (!Capture(ctx, &multi)) {
    wy_context_destroy(ctx);
    return 1;
  }
  wy_present_stats multi_stats = {};
  wy_present_stats_init(&multi_stats);
  wy_context_get_present_stats(ctx, &multi_stats);
  const uint32_t multi_damage = wy_context_get_damage_rects(ctx, nullptr, 0);
  std::vector<wy_rect> multi_rects(multi_damage);
  if (multi_damage != 0) {
    wy_context_get_damage_rects(ctx, multi_rects.data(), multi_damage);
  }
  bool covers_a = false;
  bool covers_b = false;
  bool multi_localized = multi_damage >= 2;
  for (const wy_rect& rect : multi_rects) {
    covers_a = covers_a || RectContains(rect, 90.0f, 75.0f);
    covers_b = covers_b || RectContains(rect, 360.0f, 125.0f);
    if (rect.w <= 0.0f || rect.h <= 0.0f || rect.w >= static_cast<float>(config.width) ||
        rect.h >= static_cast<float>(config.height)) {
      multi_localized = false;
    }
  }
  wy_frame_stats multi_frame_stats = {};
  wy_context_get_frame_stats(ctx, &multi_frame_stats);
  const bool tiles_ok = multi_frame_stats.tile_count > 1 &&
                        multi_frame_stats.tile_rasterized == multi_frame_stats.tile_cache_misses &&
                        multi_frame_stats.tile_cache_misses > 0 &&
                        multi_frame_stats.tile_cache_hits > 0;
  const uint64_t multi_pixels = multi_stats.damage_pixels - changed_stats.damage_pixels;
  if (!tiles_ok || !multi_localized || !covers_a || !covers_b || multi_pixels == 0 ||
      multi_pixels >= static_cast<uint64_t>(config.width) * config.height / 2) {
    std::fprintf(stderr, "multi-change damage invalid: count=%u pixels=%llu\n", multi_damage,
                 static_cast<unsigned long long>(multi_pixels));
    for (const wy_rect& rect : multi_rects) {
      std::fprintf(stderr, "  rect=%.1f,%.1f %.1fx%.1f\n", rect.x, rect.y, rect.w, rect.h);
    }
    wy_context_destroy(ctx);
    return 1;
  }

  wy_context* multi_reference = wy_context_create(&config);
  if (multi_reference == nullptr) {
    wy_context_destroy(ctx);
    return 1;
  }
  const Scene multi_reference_scene = BuildScene(multi_reference, orange, yellow);
  Captured multi_reference_image;
  const bool multi_reference_ok =
      multi_reference_scene.a != 0 && Capture(multi_reference, &multi_reference_image);
  wy_context_destroy(multi_reference);
  if (!multi_reference_ok || !SamePixels(multi, multi_reference_image)) {
    std::fprintf(stderr, "multi-change frame differs from clean full render\n");
    wy_context_destroy(ctx);
    return 1;
  }
  if (std::memcmp(PixelAt(multi, 250, 220), PixelAt(first, 250, 220), 4) != 0) {
    std::fprintf(stderr, "multi-change translucent gap pixel changed\n");
    wy_context_destroy(ctx);
    return 1;
  }

  // Creating the clean-reference context changes the global GPU owner. Rebase
  // the incremental context once so the next change starts from a valid frame.
  Captured rebase;
  if (!Capture(ctx, &rebase)) {
    wy_context_destroy(ctx);
    return 1;
  }
  wy_present_stats rebase_stats = {};
  wy_present_stats_init(&rebase_stats);
  wy_context_get_present_stats(ctx, &rebase_stats);

  // Layer opacity changes the PushLayer control command, which has no draw
  // geometry. The damage must still cover the enclosed group.
  wy_style layer_style =
      MakeBoxStyle(100.0f, 250.0f, 180.0f, 120.0f, wy_color{70, 130, 220, 255}, false);
  layer_style.opacity = 0.25f;
  if (!SetBox(ctx, scene.c, layer_style)) {
    wy_context_destroy(ctx);
    return 1;
  }
  Captured layer_image;
  if (!Capture(ctx, &layer_image)) {
    wy_context_destroy(ctx);
    return 1;
  }
  wy_present_stats layer_stats = {};
  wy_present_stats_init(&layer_stats);
  wy_context_get_present_stats(ctx, &layer_stats);
  wy_rect layer_damage = {};
  const uint32_t layer_damage_count = wy_context_get_damage_rects(ctx, &layer_damage, 1);
  const uint64_t layer_pixels = layer_stats.damage_pixels - rebase_stats.damage_pixels;
  if (layer_damage_count == 0 || !RectContains(layer_damage, 150.0f, 300.0f) || layer_pixels == 0 ||
      layer_pixels >= static_cast<uint64_t>(config.width) * config.height / 2 ||
      std::memcmp(PixelAt(layer_image, 150, 300), PixelAt(rebase, 150, 300), 4) == 0) {
    std::fprintf(stderr,
                 "layer opacity damage missing: count=%u rect=%.1f,%.1f %.1fx%.1f pixels=%llu\n",
                 layer_damage_count, layer_damage.x, layer_damage.y, layer_damage.w, layer_damage.h,
                 static_cast<unsigned long long>(layer_pixels));
    wy_context_destroy(ctx);
    return 1;
  }
  wy_context* layer_reference = wy_context_create(&config);
  if (layer_reference == nullptr) {
    wy_context_destroy(ctx);
    return 1;
  }
  BuildScene(layer_reference, orange, yellow, 0.25f);
  Captured layer_reference_image;
  const bool layer_reference_ok = Capture(layer_reference, &layer_reference_image);
  wy_context_destroy(layer_reference);
  if (!layer_reference_ok || !SamePixels(layer_image, layer_reference_image)) {
    std::fprintf(stderr, "layer opacity frame differs from clean full render\n");
    if (layer_reference_ok) {
      ReportDifference(layer_image, layer_reference_image);
    }
    wy_context_destroy(ctx);
    return 1;
  }

  // Rebase again after the layer reference context changed the GPU owner.
  Captured blur_rebase;
  if (!Capture(ctx, &blur_rebase)) {
    wy_context_destroy(ctx);
    return 1;
  }
  wy_present_stats blur_rebase_stats = {};
  wy_present_stats_init(&blur_rebase_stats);
  wy_context_get_present_stats(ctx, &blur_rebase_stats);

  // Blur expands the layer's damage beyond the node rectangle.
  layer_style.blur_radius = 8.0f;
  if (!SetBox(ctx, scene.c, layer_style)) {
    wy_context_destroy(ctx);
    return 1;
  }
  Captured blur_image;
  if (!Capture(ctx, &blur_image)) {
    wy_context_destroy(ctx);
    return 1;
  }
  wy_rect blur_damage = {};
  const uint32_t blur_damage_count = wy_context_get_damage_rects(ctx, &blur_damage, 1);
  if (blur_damage_count == 0 || !RectContains(blur_damage, 150.0f, 300.0f) ||
      blur_damage.x >= 100.0f || blur_damage.y >= 250.0f ||
      blur_damage.x + blur_damage.w <= 280.0f || blur_damage.y + blur_damage.h <= 370.0f) {
    std::fprintf(stderr, "blur damage did not expand: count=%u rect=%.1f,%.1f %.1fx%.1f\n",
                 blur_damage_count, blur_damage.x, blur_damage.y, blur_damage.w, blur_damage.h);
    wy_context_destroy(ctx);
    return 1;
  }
  wy_context* blur_reference = wy_context_create(&config);
  if (blur_reference == nullptr) {
    wy_context_destroy(ctx);
    return 1;
  }
  BuildScene(blur_reference, orange, yellow, 0.25f, 8.0f);
  Captured blur_reference_image;
  const bool blur_reference_ok = Capture(blur_reference, &blur_reference_image);
  wy_context_destroy(blur_reference);
  if (!blur_reference_ok || !SamePixels(blur_image, blur_reference_image)) {
    std::fprintf(stderr, "blur frame differs from clean full render\n");
    wy_context_destroy(ctx);
    return 1;
  }

  std::printf(
      "gpu damage acceptance: first_damage=%u cached_damage=%u "
      "changed_damage=%u rect=%.1f,%.1f %.1fx%.1f damage_pixels=%llu "
      "multi_damage=%u multi_rects=%zu multi_pixels=%llu "
      "tiles=%u tile_hits=%u tile_misses=%u cache_hits=%u "
      "cache_misses=%u readbacks=%u\n",
      first_damage, cached_damage, changed_damage, damage.x, damage.y, damage.w, damage.h,
      static_cast<unsigned long long>(damage_pixels), multi_damage, multi_rects.size(),
      static_cast<unsigned long long>(multi_pixels), multi_frame_stats.tile_count,
      multi_frame_stats.tile_cache_hits, multi_frame_stats.tile_cache_misses,
      multi_stats.frame_cache_hits, multi_stats.frame_cache_misses, multi_stats.gpu_readbacks);
  wy_context_destroy(ctx);
  if (!RunClipDamageTest(config)) {
    return 1;
  }
  if (!RunTextDamageTest(config)) {
    return 1;
  }
  return RunImageDamageTest(config) ? 0 : 1;
}
