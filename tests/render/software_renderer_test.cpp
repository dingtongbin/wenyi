// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Targeted software-renderer regressions: worker-pool thread-count parity,
// reusable scratch storage across sizes, padded strides with clips/layers/
// effects, text cache hash index and fallback, and exact-damage updates.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "paint/frame_snapshot.h"
#include "render/software/software_internal.h"
#include "wenyi/wenyi.h"

namespace {

bool Check(bool condition, const char* label) {
  if (!condition) {
    std::fprintf(stderr, "software renderer check failed: %s\n", label);
  }
  return condition;
}

struct Captured {
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint8_t> pixels;
};

bool Capture(wy_context* ctx, Captured* out) {
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    return false;
  }
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
  bool ok = pixels != nullptr && width > 0 && height > 0 && stride >= width * 4;
  if (ok) {
    out->width = width;
    out->height = height;
    out->pixels.resize(static_cast<size_t>(width) * height * 4);
    const size_t row_bytes = static_cast<size_t>(width) * 4;
    for (uint32_t y = 0; y < height; ++y) {
      std::memcpy(out->pixels.data() + static_cast<size_t>(y) * row_bytes,
                  pixels + static_cast<size_t>(y) * stride, row_bytes);
    }
  }
  wy_image_release(image);
  return ok;
}

bool SameCaptured(const Captured& a, const Captured& b) {
  return a.width == b.width && a.height == b.height && a.pixels.size() == b.pixels.size() &&
         std::memcmp(a.pixels.data(), b.pixels.data(), a.pixels.size()) == 0;
}

wy_context* CreateSoftwareContext(uint32_t width, uint32_t height, uint32_t raster_threads) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = static_cast<int>(width);
  config.height = static_cast<int>(height);
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.allow_software_fallback = 0;
  config.raster_threads = raster_threads;
  return wy_context_create(&config);
}

void SetAbsoluteBoxStyle(wy_style* style, float x, float y, float width, float height) {
  style->position = WY_POSITION_ABSOLUTE;
  style->left.kind = WY_LENGTH_PX;
  style->left.value = x;
  style->top.kind = WY_LENGTH_PX;
  style->top.value = y;
  style->width.kind = WY_LENGTH_PX;
  style->width.value = width;
  style->height.kind = WY_LENGTH_PX;
  style->height.value = height;
}

void BuildRichScene(wy_context* ctx, uint32_t width, uint32_t height) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{9, 13, 26, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  // Layer node with opacity, blur, shadow and clipped children.
  wy_style layer_style = {};
  wy_style_init(&layer_style, sizeof(layer_style));
  SetAbsoluteBoxStyle(&layer_style, 14.0f, 14.0f, 170.0f, 96.0f);
  layer_style.background = wy_color{38, 84, 150, 220};
  layer_style.border_color = wy_color{230, 238, 255, 255};
  for (int index = 0; index < 4; ++index) {
    layer_style.border_width[index] = 2.0f;
    layer_style.border_radius[index] = 12.0f;
  }
  layer_style.overflow_x = WY_OVERFLOW_HIDDEN;
  layer_style.overflow_y = WY_OVERFLOW_HIDDEN;
  layer_style.opacity = 0.85f;
  layer_style.blur_radius = 0.7f;
  layer_style.shadow_color = wy_color{0, 0, 0, 140};
  layer_style.shadow_offset_x = 3.0f;
  layer_style.shadow_offset_y = 2.0f;
  layer_style.shadow_blur = 2.0f;
  const wy_node layer = wy_box_create(ctx, wy_context_root(ctx), &layer_style);
  wy_style child_style = {};
  wy_style_init(&child_style, sizeof(child_style));
  SetAbsoluteBoxStyle(&child_style, 132.0f, 18.0f, 72.0f, 60.0f);
  child_style.background = wy_color{250, 196, 64, 255};
  child_style.border_radius[0] = 10.0f;
  wy_box_create(ctx, layer, &child_style);

  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = static_cast<float>(width);
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = static_cast<float>(height);
  const wy_node canvas_node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);

  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{210.0f, 20.0f, 130.0f, 56.0f}, 12.0f, 7.0f);
  wy_canvas_fill(canvas, wy_color{220, 74, 92, 235}, WY_FILL_NONZERO);

  wy_canvas_begin_path(canvas);
  constexpr int kPoints = 64;
  const float center_x = static_cast<float>(width) * 0.62f;
  const float center_y = static_cast<float>(height) * 0.62f;
  const float outer = std::min(static_cast<float>(width), static_cast<float>(height)) * 0.34f;
  const float inner = outer * 0.55f;
  for (int index = 0; index < kPoints; ++index) {
    const float angle = static_cast<float>(index) * 6.28318530718f / static_cast<float>(kPoints);
    const float radius = (index % 2 == 0) ? outer : inner;
    const float x = center_x + std::cos(angle) * radius;
    const float y = center_y + std::sin(angle) * radius;
    if (index == 0) {
      wy_canvas_move_to(canvas, x, y);
    } else {
      wy_canvas_line_to(canvas, x, y);
    }
  }
  wy_canvas_close(canvas);
  wy_canvas_fill(canvas, wy_color{74, 170, 240, 205}, WY_FILL_NONZERO);

  const wy_gradient_stop stops[3] = {{0.0f, wy_color{255, 200, 80, 255}},
                                     {0.5f, wy_color{230, 80, 130, 220}},
                                     {1.0f, wy_color{70, 90, 230, 255}}};
  wy_gradient gradient = {};
  gradient.struct_size = sizeof(gradient);
  gradient.type = WY_GRADIENT_LINEAR;
  gradient.start = wy_point{20.0f, 200.0f};
  gradient.end = wy_point{190.0f, 200.0f};
  gradient.stops = stops;
  gradient.stop_count = 3;
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{24.0f, 184.0f, 150.0f, 44.0f}, 8.0f, 8.0f);
  wy_canvas_fill_gradient(canvas, &gradient, WY_FILL_NONZERO);

  static constexpr float kDash[] = {6.0f, 3.0f, 2.0f, 3.0f};
  wy_stroke stroke = {};
  stroke.struct_size = sizeof(stroke);
  stroke.width = 4.0f;
  stroke.color = wy_color{244, 232, 120, 255};
  stroke.cap = WY_CAP_ROUND;
  stroke.join = WY_JOIN_ROUND;
  stroke.miter_limit = 4.0f;
  stroke.dash = kDash;
  stroke.dash_count = sizeof(kDash) / sizeof(kDash[0]);
  wy_canvas_set_shadow(canvas, 1.5f, 1.0f, 1.2f, wy_color{0, 0, 0, 140});
  wy_canvas_begin_path(canvas);
  wy_canvas_move_to(canvas, 204.0f, 104.0f);
  wy_canvas_quad_to(canvas, 248.0f, 138.0f, 330.0f, 106.0f);
  wy_canvas_cubic_to(canvas, 356.0f, 92.0f, 372.0f, 130.0f, 396.0f, 100.0f);
  wy_canvas_stroke(canvas, &stroke);
  wy_canvas_set_shadow(canvas, 0.0f, 0.0f, 0.0f, wy_color{0, 0, 0, 0});

  wy_canvas_save(canvas);
  wy_canvas_begin_path(canvas);
  wy_canvas_circle(canvas, 318.0f, 70.0f, 42.0f);
  wy_canvas_clip(canvas, WY_FILL_NONZERO);
  wy_canvas_set_blur(canvas, 0.8f);
  wy_canvas_set_opacity(canvas, 0.9f);
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{270.0f, 34.0f, 96.0f, 72.0f}, 10.0f, 10.0f);
  wy_canvas_fill(canvas, wy_color{64, 210, 164, 255}, WY_FILL_NONZERO);
  wy_canvas_restore(canvas);

  static constexpr const char* kLabels[] = {
      "ABCDEFGHIJKLMNOPQRSTUVWXYZ",    "abcdefghijklmnopqrstuvwxyz",
      "0123456789!@#$%^&*()_+-=[]",    "The quick brown fox 0123456",
      "jumps over the lazy dog 789",   "Sphinx of black quartz, judge",
      "Pack my box with five dozen",   "How vexingly quick daft zebra",
      "Bright vixens jump; dozy fowl", "Quick zephyrs blow, vexed Jim",
  };
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 10.0f;
  text_style.color = wy_color{238, 244, 255, 255};
  for (int index = 0; index < 10; ++index) {
    if (index % 3 == 1) {
      text_style.color = wy_color{255, 224, 150, 255};
    } else if (index % 3 == 2) {
      text_style.color = wy_color{160, 226, 255, 255};
    } else {
      text_style.color = wy_color{238, 244, 255, 255};
    }
    const char* label = kLabels[index];
    wy_canvas_draw_text(canvas, label, static_cast<uint32_t>(std::strlen(label)),
                        wy_point{16.0f, 116.0f + static_cast<float>(index) * 13.0f}, &text_style);
  }
  wy_canvas_end(canvas);
}

bool TestThreadCountsAndRepeatedCapture() {
  constexpr uint32_t kWidth = 420;
  constexpr uint32_t kHeight = 300;
  const uint32_t thread_options[] = {1, 8, 3, 5, 2, 0};
  Captured reference;
  bool ok = true;
  for (uint32_t threads : thread_options) {
    wy_context* ctx = CreateSoftwareContext(kWidth, kHeight, threads);
    ok = Check(ctx != nullptr, "rich scene context creates") && ok;
    if (ctx == nullptr) {
      continue;
    }
    BuildRichScene(ctx, kWidth, kHeight);
    Captured first;
    ok = Check(Capture(ctx, &first), "rich scene capture succeeds") && ok;
    Captured second;
    ok = Check(Capture(ctx, &second), "repeated rich scene capture succeeds") && ok;
    ok = Check(SameCaptured(first, second), "repeated capture is byte-identical") && ok;
    if (reference.pixels.empty()) {
      reference = first;
    } else {
      ok = Check(SameCaptured(first, reference),
                 "render output is identical across raster thread counts") &&
           ok;
    }
    wy_context_destroy(ctx);
  }
  return ok;
}

bool BuildPaddedReference(const wenyi::FrameSnapshot& frame, wy_context* ctx, uint32_t width,
                          uint32_t height, bool padded, bool use_cache, bool fresh_scratch,
                          std::vector<uint8_t>* pixels) {
  const int stride = padded ? static_cast<int>(width * 4 + 32) : static_cast<int>(width * 4);
  pixels->assign(static_cast<size_t>(stride) * height, 0xCD);
  wenyi::software::Surface surface{pixels->data(), static_cast<int>(width),
                                   static_cast<int>(height), stride};
  wenyi::software::SoftwareScratch local_scratch;
  wenyi::software::SoftwareScratch* scratch = wenyi::software::CurrentSoftwareScratch();
  std::unique_ptr<wenyi::software::SoftwareScratchScope> scope;
  if (scratch == nullptr || fresh_scratch) {
    scratch = &local_scratch;
    scope = std::make_unique<wenyi::software::SoftwareScratchScope>(&local_scratch);
  }
  wenyi::software::SoftwareTextCachePtr cache;
  if (use_cache) {
    cache = wenyi::software::BuildSoftwareTextCache(ctx, frame, width, height, 0);
    if (cache == nullptr) {
      return false;
    }
    wenyi::software::SetSoftwareTextCache(cache.get());
  } else {
    wenyi::software::SetSoftwareTextCache(nullptr);
  }
  wenyi::software::RenderRange(ctx, frame.commands, 0, frame.commands.size(), surface, {});
  wenyi::software::SetSoftwareTextCache(nullptr);
  return true;
}

bool TestScratchReusePaddedStrideAndTextCache() {
  constexpr uint32_t kWidth = 420;
  constexpr uint32_t kHeight = 300;
  wy_context* ctx = CreateSoftwareContext(kWidth, kHeight, 1);
  bool ok = Check(ctx != nullptr, "scratch context creates");
  if (ctx == nullptr) {
    return false;
  }
  BuildRichScene(ctx, kWidth, kHeight);
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  std::unique_ptr<wenyi::FrameSnapshot> frame = wenyi::BuildFrameSnapshot(ctx);
  ok = Check(frame != nullptr && !frame->commands.empty(), "frame snapshot builds") && ok;
  if (!ok) {
    wy_context_destroy(ctx);
    return false;
  }

  std::vector<uint8_t> contiguous;
  std::vector<uint8_t> padded;
  const int padded_stride = static_cast<int>(kWidth * 4 + 32);
  {
    wenyi::software::SoftwareScratch scratch;
    wenyi::software::SoftwareScratchScope scope(&scratch);
    wenyi::software::SoftwareTextCachePtr cache =
        wenyi::software::BuildSoftwareTextCache(ctx, *frame, kWidth, kHeight, 0);
    ok = Check(cache != nullptr, "text cache builds for rich text scene") && ok;
    if (cache == nullptr) {
      wy_context_destroy(ctx);
      return false;
    }
    wenyi::software::SetSoftwareTextCache(cache.get());

    contiguous.assign(static_cast<size_t>(kWidth) * kHeight * 4, 0);
    wenyi::software::Surface contiguous_surface{contiguous.data(), static_cast<int>(kWidth),
                                                static_cast<int>(kHeight),
                                                static_cast<int>(kWidth * 4)};
    wenyi::software::RenderRange(ctx, frame->commands, 0, frame->commands.size(),
                                 contiguous_surface, {});

    padded.assign(static_cast<size_t>(padded_stride) * kHeight, 0xCD);
    wenyi::software::Surface padded_surface{padded.data(), static_cast<int>(kWidth),
                                            static_cast<int>(kHeight), padded_stride};
    wenyi::software::RenderRange(ctx, frame->commands, 0, frame->commands.size(), padded_surface,
                                 {});

    const size_t row_bytes = static_cast<size_t>(kWidth) * 4;
    const size_t padding_bytes = static_cast<size_t>(padded_stride) - row_bytes;
    bool rows_equal = true;
    bool padding_untouched = true;
    for (uint32_t y = 0; y < kHeight; ++y) {
      const uint8_t* padded_row = padded.data() + static_cast<size_t>(y) * padded_stride;
      if (std::memcmp(padded_row, contiguous.data() + static_cast<size_t>(y) * row_bytes,
                      row_bytes) != 0) {
        rows_equal = false;
      }
      for (size_t index = 0; index < padding_bytes; ++index) {
        if (padded_row[row_bytes + index] != 0xCD) {
          padding_untouched = false;
        }
      }
    }
    ok = Check(rows_equal, "padded stride render matches contiguous rows") && ok;
    ok = Check(padding_untouched, "padded stride render leaves row padding untouched") && ok;

    // Reused scratch across a smaller surface and back to the original size
    // must match renders with fresh scratch storage and the first capture.
    const uint32_t small_width = kWidth / 2;
    const uint32_t small_height = kHeight / 2;
    std::vector<uint8_t> small_reused(static_cast<size_t>(small_width) * small_height * 4, 0);
    wenyi::software::Surface small_reused_surface{
        small_reused.data(), static_cast<int>(small_width), static_cast<int>(small_height),
        static_cast<int>(small_width * 4)};
    wenyi::software::RenderRange(ctx, frame->commands, 0, frame->commands.size(),
                                 small_reused_surface, {});
    std::vector<uint8_t> large_again(static_cast<size_t>(kWidth) * kHeight * 4, 0);
    wenyi::software::Surface large_again_surface{large_again.data(), static_cast<int>(kWidth),
                                                 static_cast<int>(kHeight),
                                                 static_cast<int>(kWidth * 4)};
    wenyi::software::RenderRange(ctx, frame->commands, 0, frame->commands.size(),
                                 large_again_surface, {});
    ok = Check(large_again == contiguous, "scratch reuse after shrink matches first render") && ok;
    wenyi::software::SetSoftwareTextCache(nullptr);

    // Compare with a fresh scratch buffer, small surface.
    std::vector<uint8_t> small_fresh(static_cast<size_t>(small_width) * small_height * 4, 0);
    {
      wenyi::software::SoftwareScratch fresh_scratch;
      wenyi::software::SoftwareScratchScope fresh_scope(&fresh_scratch);
      wenyi::software::SetSoftwareTextCache(cache.get());
      wenyi::software::Surface small_fresh_surface{
          small_fresh.data(), static_cast<int>(small_width), static_cast<int>(small_height),
          static_cast<int>(small_width * 4)};
      wenyi::software::RenderRange(ctx, frame->commands, 0, frame->commands.size(),
                                   small_fresh_surface, {});
      wenyi::software::SetSoftwareTextCache(nullptr);
    }
    ok = Check(small_reused == small_fresh, "reused scratch matches fresh scratch") && ok;
  }

  // Text cache lookup/fallback must not change pixels.
  std::vector<uint8_t> uncached;
  ok = Check(BuildPaddedReference(*frame, ctx, kWidth, kHeight, false, false, true, &uncached),
             "uncached text render succeeds") &&
       ok;
  ok = Check(uncached == contiguous, "text cache output matches uncached glyph fallback") && ok;
  ok = Check(wenyi::software::BuildSoftwareTextCache(ctx, *frame, 0, 0, 0) == nullptr,
             "text cache rejects empty target dimensions") &&
       ok;
  wy_context_destroy(ctx);
  return ok;
}

void BuildDamageScene(wy_context* ctx, uint32_t width, uint32_t height, wy_color box_color,
                      const char* text, wy_node* box_out, wy_node* text_out) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{16, 22, 36, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  SetAbsoluteBoxStyle(&box_style, static_cast<float>(width) - 58.0f,
                      static_cast<float>(height) - 52.0f, 36.0f, 36.0f);
  box_style.background = box_color;
  box_style.border_radius[0] = 8.0f;
  const wy_node box = wy_box_create(ctx, wy_context_root(ctx), &box_style);

  wy_style text_box_style = {};
  wy_style_init(&text_box_style, sizeof(text_box_style));
  SetAbsoluteBoxStyle(&text_box_style, 14.0f, 46.0f, 280.0f, 28.0f);
  const wy_node text_box = wy_box_create(ctx, wy_context_root(ctx), &text_box_style);
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 13.0f;
  text_style.line_height = 18.0f;
  text_style.color = wy_color{236, 242, 255, 255};
  const wy_node text_node =
      wy_text_create(ctx, text_box, text, static_cast<uint32_t>(strlen(text)), &text_style);
  if (box_out != nullptr) {
    *box_out = box;
  }
  if (text_out != nullptr) {
    *text_out = text_node;
  }
}

bool RenderPersistent(wy_context* ctx) {
  return ctx->backend != nullptr && ctx->frame != nullptr &&
         ctx->backend->render(ctx, *ctx->frame, &ctx->software_image);
}

bool SameImageCaptured(const wenyi::Image& image, const Captured& reference) {
  if (image.width != reference.width || image.height != reference.height ||
      image.stride < image.width * 4) {
    return false;
  }
  const size_t row_bytes = static_cast<size_t>(image.width) * 4;
  for (uint32_t y = 0; y < image.height; ++y) {
    if (std::memcmp(image.rgba.data() + static_cast<size_t>(y) * image.stride,
                    reference.pixels.data() + static_cast<size_t>(y) * row_bytes, row_bytes) != 0) {
      return false;
    }
  }
  return true;
}

bool TestExactDamageAndTextUpdates() {
  constexpr uint32_t kWidth = 320;
  constexpr uint32_t kHeight = 220;
  wy_context* ctx = CreateSoftwareContext(kWidth, kHeight, 3);
  bool ok = Check(ctx != nullptr, "damage context creates");
  if (ctx == nullptr) {
    return false;
  }
  wy_node box = 0;
  wy_node text_node = 0;
  const char* initial_text = "Static text far from the animated control";
  BuildDamageScene(ctx, kWidth, kHeight, wy_color{210, 68, 84, 255}, initial_text, &box,
                   &text_node);
  ok = Check(box != 0 && text_node != 0, "damage scene nodes exist") && ok;
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  ok = Check(RenderPersistent(ctx), "damage first persistent render succeeds") && ok;

  // Repaint the small box outside the static text: exact damage must skip
  // building the frame text cache and still match a clean full render.
  wy_style changed = {};
  wy_style_init(&changed, sizeof(changed));
  SetAbsoluteBoxStyle(&changed, static_cast<float>(kWidth) - 58.0f,
                      static_cast<float>(kHeight) - 52.0f, 36.0f, 36.0f);
  changed.background = wy_color{64, 184, 120, 255};
  changed.border_radius[0] = 8.0f;
  ok = Check(wy_node_set_style(ctx, box, &changed) == WY_OK, "box restyle succeeds") && ok;
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  ok = Check(RenderPersistent(ctx), "damage persistent render succeeds") && ok;

  wy_context* reference_ctx = CreateSoftwareContext(kWidth, kHeight, 1);
  ok = Check(reference_ctx != nullptr, "reference context creates") && ok;
  if (reference_ctx != nullptr) {
    BuildDamageScene(reference_ctx, kWidth, kHeight, wy_color{64, 184, 120, 255}, initial_text,
                     nullptr, nullptr);
    Captured reference;
    ok = Check(Capture(reference_ctx, &reference), "reference capture succeeds") && ok;
    ok = Check(SameImageCaptured(ctx->software_image, reference),
               "exact command damage matches clean render byte-for-byte") &&
         ok;
    wy_context_destroy(reference_ctx);
  }
  ok = Check(ctx->software_frame.last_exact_damage, "box-only update uses the exact damage path") &&
       ok;
  wy_frame_stats damage_stats = {};
  wy_context_get_frame_stats(ctx, &damage_stats);
  ok = Check(damage_stats.tile_rasterized == 0, "exact damage rasterizes no whole tile") && ok;
  ok = Check(damage_stats.tile_cache_misses > 0 &&
                 damage_stats.tile_cache_misses < damage_stats.tile_count,
             "exact damage invalidates only touched tiles") &&
       ok;
  ok = Check(ctx->software_frame.last_damage_texts == 0,
             "exact damage repaint outside text renders no text commands") &&
       ok;

  // A text change is font-dependent and must fall back to tile rendering while
  // still matching a clean render.
  const char* updated_text = "Updated dynamic text run with new glyphs";
  ok = Check(wy_node_set_text(ctx, text_node, updated_text,
                              static_cast<uint32_t>(strlen(updated_text))) == WY_OK,
             "text update succeeds") &&
       ok;
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  ok = Check(RenderPersistent(ctx), "text change persistent render succeeds") && ok;
  ok = Check(!ctx->software_frame.last_exact_damage, "text update falls back from exact damage") &&
       ok;

  wy_context* text_reference_ctx = CreateSoftwareContext(kWidth, kHeight, 2);
  ok = Check(text_reference_ctx != nullptr, "text reference context creates") && ok;
  if (text_reference_ctx != nullptr) {
    BuildDamageScene(text_reference_ctx, kWidth, kHeight, wy_color{64, 184, 120, 255}, updated_text,
                     nullptr, nullptr);
    Captured text_reference;
    ok = Check(Capture(text_reference_ctx, &text_reference), "text reference capture succeeds") &&
         ok;
    ok = Check(SameImageCaptured(ctx->software_image, text_reference),
               "text tile fallback matches clean render byte-for-byte") &&
         ok;
    wy_context_destroy(text_reference_ctx);
  }
  wy_context_destroy(ctx);
  return ok;
}

}  // namespace

int main() {
  bool ok = true;
  ok = TestThreadCountsAndRepeatedCapture() && ok;
  ok = TestScratchReusePaddedStrideAndTextCache() && ok;
  ok = TestExactDamageAndTextUpdates() && ok;
  if (ok) {
    std::printf("software renderer regressions ok\n");
    return 0;
  }
  return 1;
}
