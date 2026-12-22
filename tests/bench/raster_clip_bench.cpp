// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Deterministic regression benchmark for clipped software-rendered subtrees.
// The scene mirrors the issue #22 modal settings card: the same card and child
// controls are rendered unclipped, behind a rounded Radius(8) clip, behind a
// plain rectangular OverflowHidden clip, and inside a ScrollArea component.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include "perf_support.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace {

constexpr int kLogicalWidth = 1100;
constexpr int kLogicalHeight = 700;
constexpr float kContentScale = 1.5f;
constexpr int kCardX = 340;
constexpr int kCardY = 90;
constexpr int kCardWidth = 420;
constexpr int kCardHeight = 520;
constexpr int kButtonCount = 12;
constexpr int kButtonWidth = 380;
constexpr int kButtonHeight = 32;
constexpr int kButtonStep = 38;

struct Variant {
  const char* name = nullptr;
  bool card_clip = false;
  bool outer_clip = false;
  bool scroll_area = false;
};

constexpr Variant kVariants[] = {
    {"unclipped", false, false, false},
    {"rounded_clip", true, false, false},
    {"rect_clip", false, true, false},
    {"scroll_area", false, false, true},
};

struct VariantScene {
  wy_context* ctx = nullptr;
  wy_node root = 0;
  wy_node card = 0;
  std::vector<wy_node> buttons;
  wy_color root_color{16, 22, 34, 255};
};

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

wy_style RootStyle(wy_color color) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.background = color;
  return style;
}

wy_style CardStyle() {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  SetAbsoluteBoxStyle(&style, static_cast<float>(kCardX), static_cast<float>(kCardY),
                      static_cast<float>(kCardWidth), static_cast<float>(kCardHeight));
  style.background = wy_color{243, 243, 243, 255};
  style.border_color = wy_color{100, 100, 100, 255};
  for (int index = 0; index < 4; ++index) {
    style.border_width[index] = 1.0f;
    style.border_radius[index] = 8.0f;
  }
  return style;
}

wy_style ButtonStyle(int index, bool hovered) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  SetAbsoluteBoxStyle(&style, 18.0f, 16.0f + static_cast<float>(index) * kButtonStep,
                      static_cast<float>(kButtonWidth), static_cast<float>(kButtonHeight));
  if (hovered) {
    style.background = wy_color{0, 120, 212, 255};
  } else {
    style.background = index % 2 == 0 ? wy_color{255, 255, 255, 255} : wy_color{236, 236, 236, 255};
  }
  style.border_color = wy_color{204, 204, 204, 255};
  for (int corner = 0; corner < 4; ++corner) {
    style.border_width[corner] = 1.0f;
    style.border_radius[corner] = 4.0f;
  }
  return style;
}

wy_style TextBoxStyle() {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  SetAbsoluteBoxStyle(&style, 16.0f, 7.0f, 340.0f, 20.0f);
  return style;
}

wy_node CreateButton(wy_context* ctx, wy_node parent, int index) {
  wy_style button_style = ButtonStyle(index, false);
  const wy_node button = wy_box_create(ctx, parent, &button_style);
  if (button == 0) {
    return 0;
  }
  char label[64];
  std::snprintf(label, sizeof(label), "Settings option %02d", index + 1);
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 13.0f;
  text_style.line_height = 18.0f;
  text_style.color = wy_color{32, 32, 32, 255};
  const wy_node text =
      wy_text_create(ctx, button, label, static_cast<uint32_t>(std::strlen(label)), &text_style);
  if (text != 0) {
    wy_style text_box = TextBoxStyle();
    wy_node_set_style(ctx, text, &text_box);
  }
  return button;
}

bool BuildScene(VariantScene* scene, const Variant& variant) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = kLogicalWidth;
  config.height = kLogicalHeight;
  config.content_scale = kContentScale;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.allow_software_fallback = 0;
  config.raster_threads = 0;
  scene->ctx = wy_context_create(&config);
  if (scene->ctx == nullptr) {
    return false;
  }
  scene->root = wy_context_root(scene->ctx);
  wy_style root_style = RootStyle(scene->root_color);
  if (wy_node_set_style(scene->ctx, scene->root, &root_style) != WY_OK) {
    return false;
  }

  wy_style card_style = CardStyle();
  if (variant.card_clip) {
    card_style.overflow_x = WY_OVERFLOW_HIDDEN;
    card_style.overflow_y = WY_OVERFLOW_HIDDEN;
  }
  scene->card = wy_box_create(scene->ctx, scene->root, &card_style);
  if (scene->card == 0) {
    return false;
  }
  wy_node content_parent = scene->card;
  if (variant.outer_clip) {
    wy_style clip_style = {};
    wy_style_init(&clip_style, sizeof(clip_style));
    SetAbsoluteBoxStyle(&clip_style, 0.0f, 0.0f, static_cast<float>(kCardWidth),
                        static_cast<float>(kCardHeight));
    clip_style.overflow_x = WY_OVERFLOW_HIDDEN;
    clip_style.overflow_y = WY_OVERFLOW_HIDDEN;
    content_parent = wy_box_create(scene->ctx, scene->card, &clip_style);
    if (content_parent == 0) {
      return false;
    }
  } else if (variant.scroll_area) {
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_SCROLL_AREA;
    desc.parent = scene->card;
    wy_style scroll_style = {};
    wy_style_init(&scroll_style, sizeof(scroll_style));
    SetAbsoluteBoxStyle(&scroll_style, 0.0f, 0.0f, static_cast<float>(kCardWidth),
                        static_cast<float>(kCardHeight));
    desc.style = &scroll_style;
    wy_component scroll = 0;
    if (wy_component_create(scene->ctx, &desc, &scroll) != WY_OK || scroll == 0) {
      return false;
    }
    const wy_value max_offset = wy_value_f64(600.0);
    const wy_value offset = wy_value_f64(40.0);
    wy_component_set(scene->ctx, scroll, WY_PROP_MAX_OFFSET, &max_offset);
    wy_component_set(scene->ctx, scroll, WY_PROP_OFFSET, &offset);
    content_parent = scroll;
  }
  scene->buttons.reserve(kButtonCount);
  for (int index = 0; index < kButtonCount; ++index) {
    const wy_node button = CreateButton(scene->ctx, content_parent, index);
    if (button == 0) {
      return false;
    }
    scene->buttons.push_back(button);
  }
  return true;
}

void DestroyScene(VariantScene* scene) {
  if (scene->ctx != nullptr) {
    wy_context_destroy(scene->ctx);
    scene->ctx = nullptr;
  }
}

bool CaptureFrame(VariantScene* scene, double* draw_us) {
  wy_image* image = nullptr;
  const auto begin = std::chrono::steady_clock::now();
  const wy_status status = wy_context_capture(scene->ctx, &image);
  const auto end = std::chrono::steady_clock::now();
  *draw_us = std::chrono::duration<double, std::micro>(end - begin).count();
  if (status != WY_OK || image == nullptr) {
    return false;
  }
  wy_image_release(image);
  return true;
}

struct ModeStats {
  wenyi_bench::Percentiles commit_us;
  wenyi_bench::Percentiles draw_us;
  wenyi_bench::Percentiles raster_us;
  uint32_t draw_calls = 0;
  uint32_t tiles = 0;
};

bool MeasureVariant(const Variant& variant, int samples, int warmups, bool full_frame,
                    ModeStats* out) {
  VariantScene scene;
  if (!BuildScene(&scene, variant)) {
    DestroyScene(&scene);
    return false;
  }
  constexpr int kHoveredButton = 3;
  auto mutate = [&](int iteration) {
    if (full_frame) {
      scene.root_color = iteration % 2 == 0 ? wy_color{16, 22, 34, 255} : wy_color{18, 24, 36, 255};
      wy_style style = RootStyle(scene.root_color);
      wy_node_set_style(scene.ctx, scene.root, &style);
    } else {
      wy_style style = ButtonStyle(kHoveredButton, iteration % 2 == 0);
      wy_node_set_style(scene.ctx, scene.buttons[kHoveredButton], &style);
    }
  };
  for (int iteration = 0; iteration < warmups; ++iteration) {
    mutate(iteration);
    wy_context_commit(scene.ctx, WY_COMMIT_FORCE);
    double draw_us = 0.0;
    if (!CaptureFrame(&scene, &draw_us)) {
      DestroyScene(&scene);
      return false;
    }
  }
  std::vector<double> commit_samples;
  std::vector<double> draw_samples;
  std::vector<double> raster_samples;
  commit_samples.reserve(static_cast<size_t>(samples));
  draw_samples.reserve(static_cast<size_t>(samples));
  raster_samples.reserve(static_cast<size_t>(samples));
  for (int iteration = 0; iteration < samples; ++iteration) {
    mutate(iteration + warmups);
    const auto commit_begin = std::chrono::steady_clock::now();
    wy_context_commit(scene.ctx, WY_COMMIT_FORCE);
    const auto commit_end = std::chrono::steady_clock::now();
    commit_samples.push_back(
        std::chrono::duration<double, std::micro>(commit_end - commit_begin).count());
    double draw_us = 0.0;
    if (!CaptureFrame(&scene, &draw_us)) {
      DestroyScene(&scene);
      return false;
    }
    draw_samples.push_back(draw_us);
    wy_frame_stats stats = {};
    wy_context_get_frame_stats(scene.ctx, &stats);
    raster_samples.push_back(static_cast<double>(stats.raster_us));
    out->draw_calls = stats.draw_calls;
    out->tiles = stats.tile_count;
  }
  out->commit_us = wenyi_bench::Summarize(commit_samples);
  out->draw_us = wenyi_bench::Summarize(draw_samples);
  out->raster_us = wenyi_bench::Summarize(raster_samples);
  DestroyScene(&scene);
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  int samples = 5;
  int warmups = 1;
  const char* out_path = nullptr;
  double max_ratio = 4.0;
  double slack_us = 4000.0;
  bool check = true;
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--samples") == 0 && index + 1 < argc) {
      samples = std::max(1, std::atoi(argv[++index]));
    } else if (std::strcmp(argv[index], "--warmups") == 0 && index + 1 < argc) {
      warmups = std::max(0, std::atoi(argv[++index]));
    } else if (std::strcmp(argv[index], "--out") == 0 && index + 1 < argc) {
      out_path = argv[++index];
    } else if (std::strcmp(argv[index], "--max-ratio") == 0 && index + 1 < argc) {
      max_ratio = std::atof(argv[++index]);
    } else if (std::strcmp(argv[index], "--slack-us") == 0 && index + 1 < argc) {
      slack_us = std::atof(argv[++index]);
    } else if (std::strcmp(argv[index], "--no-check") == 0) {
      check = false;
    }
  }
  struct Result {
    std::string variant;
    std::string mode;
    ModeStats stats;
  };
  std::vector<Result> results;
  bool ok = true;
  for (const Variant& variant : kVariants) {
    for (int mode = 0; mode < 2; ++mode) {
      const bool full_frame = mode == 0;
      ModeStats stats;
      if (!MeasureVariant(variant, samples, warmups, full_frame, &stats)) {
        std::fprintf(stderr, "raster clip benchmark failed to render %s\n", variant.name);
        return 1;
      }
      const char* mode_name = full_frame ? "full" : "hover";
      std::printf(
          "{\"case\":\"%s\",\"mode\":\"%s\",\"samples\":%d,"
          "\"commit_p50_us\":%.1f,\"commit_p99_us\":%.1f,"
          "\"draw_p50_us\":%.1f,\"draw_p99_us\":%.1f,"
          "\"raster_p50_us\":%.1f,\"raster_p95_us\":%.1f,\"raster_p99_us\":%.1f,"
          "\"draw_calls\":%u,\"tiles\":%u}\n",
          variant.name, mode_name, samples, stats.commit_us.p50, stats.commit_us.p99,
          stats.draw_us.p50, stats.draw_us.p99, stats.raster_us.p50, stats.raster_us.p95,
          stats.raster_us.p99, stats.draw_calls, stats.tiles);
      results.push_back(Result{variant.name, mode_name, stats});
    }
  }
  auto find_result = [&](const char* variant, const char* mode) -> const ModeStats* {
    for (const Result& result : results) {
      if (result.variant == variant && result.mode == mode) {
        return &result.stats;
      }
    }
    return nullptr;
  };
  const ModeStats* unclipped_full = find_result("unclipped", "full");
  const ModeStats* unclipped_hover = find_result("unclipped", "hover");
  std::ostringstream summary;
  summary << "{\"harness\":\"wenyi_bench_raster_clip\",\"schema\":1,"
          << "\"workload\":{\"width\":" << kLogicalWidth << ",\"height\":" << kLogicalHeight
          << ",\"content_scale\":" << kContentScale << ",\"buttons\":" << kButtonCount
          << ",\"samples\":" << samples << ",\"renderer\":\"software\"},\"machine\":";
  wenyi_bench::WriteMachineJson(summary, wenyi_bench::QueryMachine());
  summary << ",\"max_ratio\":" << max_ratio << ",\"slack_us\":" << slack_us << ",\"cases\":[";
  bool first_case = true;
  for (const Result& result : results) {
    if (!first_case) {
      summary << ',';
    }
    first_case = false;
    summary << "{\"case\":\"" << result.variant << "\",\"mode\":\"" << result.mode
            << "\",\"commit_p50_us\":" << result.stats.commit_us.p50
            << ",\"draw_p50_us\":" << result.stats.draw_us.p50
            << ",\"draw_p99_us\":" << result.stats.draw_us.p99
            << ",\"raster_p50_us\":" << result.stats.raster_us.p50
            << ",\"raster_p99_us\":" << result.stats.raster_us.p99 << '}';
  }
  summary << "],\"checks\":[";
  bool first_check = true;
  for (const Variant& variant : kVariants) {
    if (!variant.card_clip && !variant.outer_clip && !variant.scroll_area) {
      continue;
    }
    for (int mode = 0; mode < 2; ++mode) {
      const char* mode_name = mode == 0 ? "full" : "hover";
      const ModeStats* clipped = find_result(variant.name, mode_name);
      const ModeStats* reference = mode == 0 ? unclipped_full : unclipped_hover;
      if (clipped == nullptr || reference == nullptr) {
        ok = false;
        continue;
      }
      const double limit = reference->raster_us.p50 * max_ratio + slack_us;
      const bool pass = clipped->raster_us.p50 <= limit;
      ok = ok && pass;
      if (!first_check) {
        summary << ',';
      }
      first_check = false;
      summary << "{\"case\":\"" << variant.name << "\",\"mode\":\"" << mode_name
              << "\",\"clipped_raster_p50_us\":" << clipped->raster_us.p50
              << ",\"unclipped_raster_p50_us\":" << reference->raster_us.p50
              << ",\"limit_us\":" << limit << ",\"pass\":" << (pass ? "true" : "false") << '}';
      std::printf(
          "{\"check\":\"%s/%s\",\"clipped_raster_p50_us\":%.1f,"
          "\"unclipped_raster_p50_us\":%.1f,\"limit_us\":%.1f,\"pass\":%s}\n",
          variant.name, mode_name, clipped->raster_us.p50, reference->raster_us.p50, limit,
          pass ? "true" : "false");
    }
  }
  summary << "],\"pass\":" << (ok || !check ? "true" : "false") << "}\n";
  const std::string artifact = summary.str();
  std::printf("%s", artifact.c_str());
  if (!wenyi_bench::WriteTextFile(out_path, artifact)) {
    std::fprintf(stderr, "failed to write artifact %s\n", out_path);
    return 1;
  }
  if (check && !ok) {
    std::fprintf(stderr, "raster clip regression threshold failed\n");
    return 1;
  }
  return 0;
}
