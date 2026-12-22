// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>

#include "wenyi/wenyi.h"

namespace {

constexpr int kWindowWidth = 960;
constexpr int kWindowHeight = 640;

wy_texture CreateChecker(wy_context* ctx) {
  constexpr uint32_t size = 16;
  uint8_t pixels[size * size * 4];
  for (uint32_t y = 0; y < size; ++y) {
    for (uint32_t x = 0; x < size; ++x) {
      const bool light = ((x / 4) + (y / 4)) % 2 == 0;
      const uint8_t value = light ? 235 : 55;
      const uint8_t alpha = (x < 2 || y < 2 || x >= size - 2 || y >= size - 2) ? 255 : 190;
      const size_t index = (static_cast<size_t>(y) * size + x) * 4;
      pixels[index] = value;
      pixels[index + 1] = static_cast<uint8_t>(light ? 180 : 190);
      pixels[index + 2] = static_cast<uint8_t>(light ? 90 : 210);
      pixels[index + 3] = alpha;
    }
  }
  wy_texture_desc desc = {};
  wy_texture_desc_init(&desc);
  desc.pixels = pixels;
  desc.width = size;
  desc.height = size;
  return wy_texture_create(ctx, &desc);
}

wy_node CreateSceneCanvas(wy_context* ctx) {
  wy_canvas_desc canvas_desc = {};
  wy_canvas_desc_init(&canvas_desc, sizeof(canvas_desc));
  canvas_desc.style.width.kind = WY_LENGTH_PERCENT;
  canvas_desc.style.width.value = 100.0f;
  canvas_desc.style.height.kind = WY_LENGTH_PERCENT;
  canvas_desc.style.height.value = 100.0f;
  return wy_canvas_create(ctx, wy_context_root(ctx), &canvas_desc);
}

// The scene is re-recorded at the current responsive layout extent. Ratios
// keep the header and the two feature columns readable at maximize/resize
// instead of letterboxing a fixed 960x640 composition.
void DrawScene(wy_context* ctx, wy_node canvas_node, wy_texture checker, int width, int height) {
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  if (canvas == nullptr) {
    std::fprintf(stderr, "canvas create failed: %s\n", wy_context_last_error(ctx));
    return;
  }
  const float layout_width = std::max(320.0f, static_cast<float>(width));
  const float layout_height = std::max(240.0f, static_cast<float>(height));
  const float pad = 20.0f;
  const float header_y = 18.0f;
  const float header_height = std::clamp(layout_height * 0.1625f, 80.0f, 120.0f);
  const float body_y = header_y + header_height + 18.0f;
  const float body_height = std::max(120.0f, layout_height - body_y - pad);
  const float columns_width = std::max(240.0f, layout_width - pad * 3.0f);
  const float left_width = columns_width * (440.0f / 900.0f);
  const float right_x = pad + left_width + pad;
  const float right_width = columns_width - left_width;
  const float right_top_height = body_height * 0.4375f;
  const float right_gap = body_height * 0.0625f;
  const float right_bottom_y = body_y + right_top_height + right_gap;
  const float right_bottom_height = std::max(80.0f, body_height - right_top_height - right_gap);
  const float feature_size = std::min(left_width, body_height);

  const wy_gradient_stop header_stops[3] = {{0.0f, wy_color{37, 99, 235, 255}},
                                            {0.55f, wy_color{14, 165, 233, 255}},
                                            {1.0f, wy_color{16, 185, 129, 255}}};
  wy_gradient header = {};
  header.struct_size = sizeof(header);
  header.type = WY_GRADIENT_LINEAR;
  header.start = wy_point{pad, 0.0f};
  header.end = wy_point{layout_width - pad, 0.0f};
  header.stops = header_stops;
  header.stop_count = 3;

  wy_canvas_set_shadow(canvas, 0.0f, 10.0f, 18.0f, wy_color{0, 0, 0, 140});
  wy_canvas_rect(canvas, wy_rect{pad, header_y, layout_width - pad * 2.0f, header_height}, 24.0f,
                 24.0f);
  wy_canvas_fill_gradient(canvas, &header, WY_FILL_NONZERO);
  wy_canvas_set_shadow(canvas, 0.0f, 0.0f, 0.0f, wy_color{0, 0, 0, 0});

  wy_text_style title_style = {};
  wy_text_style_init(&title_style);
  title_style.size = 38.0f;
  title_style.color = wy_color{255, 255, 255, 255};
  wy_canvas_draw_text(canvas, "wenyi 2D", 8, wy_point{pad + 28.0f, header_y + 66.0f}, &title_style);

  wy_text_style caption_style = {};
  wy_text_style_init(&caption_style);
  caption_style.size = 16.0f;
  caption_style.color = wy_color{219, 234, 254, 255};
  constexpr char kSubtitle[] = "gradient / clip / image / dash / blend / text";
  wy_canvas_draw_text(canvas, kSubtitle, sizeof(kSubtitle) - 1,
                      wy_point{pad + 28.0f, header_y + 94.0f}, &caption_style);

  const wy_gradient_stop card_stops[2] = {{0.0f, wy_color{30, 41, 59, 255}},
                                          {1.0f, wy_color{15, 23, 42, 255}}};
  wy_gradient card = {};
  card.struct_size = sizeof(card);
  card.type = WY_GRADIENT_LINEAR;
  card.start = wy_point{pad, body_y};
  card.end = wy_point{pad + left_width, body_y + body_height};
  card.stops = card_stops;
  card.stop_count = 2;
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{pad, body_y, left_width, body_height}, 24.0f, 24.0f);
  wy_canvas_fill_gradient(canvas, &card, WY_FILL_NONZERO);

  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{right_x, body_y, right_width, right_top_height}, 24.0f, 24.0f);
  wy_canvas_fill(canvas, wy_color{30, 41, 59, 255}, WY_FILL_NONZERO);

  const wy_gradient_stop radial_stops[3] = {{0.0f, wy_color{248, 113, 113, 255}},
                                            {0.55f, wy_color{245, 158, 11, 255}},
                                            {1.0f, wy_color{15, 23, 42, 255}}};
  const wy_point radial_center{pad + left_width * 0.5f, body_y + body_height * 0.5f};
  wy_gradient radial = {};
  radial.struct_size = sizeof(radial);
  radial.type = WY_GRADIENT_RADIAL;
  radial.start = radial_center;
  radial.radius = feature_size * 0.3125f;
  radial.stops = radial_stops;
  radial.stop_count = 3;
  wy_canvas_begin_path(canvas);
  wy_canvas_circle(canvas, radial_center.x, radial_center.y, feature_size * 0.275f);
  wy_canvas_fill_gradient(canvas, &radial, WY_FILL_NONZERO);

  wy_canvas_set_opacity(canvas, 0.55f);
  wy_canvas_set_blend(canvas, WY_BLEND_PLUS);
  wy_canvas_begin_path(canvas);
  wy_canvas_circle(canvas, pad + left_width * 0.7159091f, body_y + body_height * 0.4270833f,
                   feature_size * 0.1458333f);
  wy_canvas_fill(canvas, wy_color{59, 130, 246, 255}, WY_FILL_NONZERO);
  wy_canvas_set_blend(canvas, WY_BLEND_SCREEN);
  wy_canvas_begin_path(canvas);
  wy_canvas_circle(canvas, pad + left_width * 0.2954545f, body_y + body_height * 0.6770833f,
                   feature_size * 0.1625f);
  wy_canvas_fill(canvas, wy_color{34, 197, 94, 255}, WY_FILL_NONZERO);
  wy_canvas_set_opacity(canvas, 1.0f);
  wy_canvas_set_blend(canvas, WY_BLEND_SRC_OVER);

  wy_canvas_begin_path(canvas);
  wy_stroke stroke = {};
  stroke.struct_size = sizeof(stroke);
  stroke.width = 3.0f;
  stroke.color = wy_color{148, 163, 184, 255};
  stroke.cap = WY_CAP_ROUND;
  stroke.join = WY_JOIN_ROUND;
  const float dash[2] = {12.0f, 9.0f};
  stroke.dash = dash;
  stroke.dash_count = 2;
  wy_canvas_move_to(canvas, pad + left_width * 0.1181818f, body_y + body_height * 0.8958333f);
  wy_canvas_cubic_to(canvas, pad + left_width * 0.3181818f, body_y + body_height * 0.75f,
                     pad + left_width * 0.6818182f, body_y + body_height * 1.0416667f,
                     pad + left_width * 0.8818182f, body_y + body_height * 0.875f);
  wy_canvas_stroke(canvas, &stroke);

  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{right_x, right_bottom_y, right_width, right_bottom_height}, 24.0f,
                 24.0f);
  wy_canvas_fill(canvas, wy_color{30, 41, 59, 255}, WY_FILL_NONZERO);

  wy_canvas_save(canvas);
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas,
                 wy_rect{right_x + 24.0f, right_bottom_y + 24.0f, right_width - 48.0f,
                         right_bottom_height * 0.625f},
                 18.0f, 18.0f);
  wy_canvas_clip(canvas, WY_FILL_NONZERO);
  wy_canvas_translate(canvas, right_x + right_width * 0.5f,
                      right_bottom_y + right_bottom_height * 0.4166667f);
  wy_canvas_rotate(canvas, -0.22f);
  wy_canvas_set_opacity(canvas, 0.9f);
  for (int index = -4; index <= 4; ++index) {
    const float offset = static_cast<float>(index) * 34.0f;
    wy_canvas_begin_path(canvas);
    wy_canvas_rect(canvas, wy_rect{offset - 12.0f, -130.0f, 24.0f, 260.0f}, 6.0f, 6.0f);
    wy_canvas_fill(canvas,
                   index % 2 == 0 ? wy_color{14, 165, 233, 220} : wy_color{16, 185, 129, 220},
                   WY_FILL_NONZERO);
  }
  wy_canvas_restore(canvas);

  wy_canvas_save(canvas);
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{right_x, right_bottom_y, right_width, right_bottom_height}, 24.0f,
                 24.0f);
  wy_canvas_clip(canvas, WY_FILL_NONZERO);
  wy_canvas_draw_image_nine(
      canvas, checker,
      wy_rect{right_x + 24.0f, right_bottom_y + right_bottom_height * 0.8083333f,
              right_width * 0.3913043f, 22.0f},
      wy_rect{0.0f, 0.0f, 16.0f, 16.0f}, wy_insets{4, 4, 4, 4}, wy_color{255, 255, 255, 255},
      WY_IMAGE_NEAREST);
  wy_canvas_draw_image(canvas, checker,
                       wy_rect{right_x + right_width * 0.4782609f,
                               right_bottom_y + right_bottom_height * 0.7916667f, 48.0f, 48.0f},
                       wy_rect{}, wy_color{255, 255, 255, 255}, WY_IMAGE_NEAREST);
  wy_canvas_restore(canvas);

  wy_text_style panel_style = {};
  wy_text_style_init(&panel_style);
  panel_style.size = 20.0f;
  panel_style.color = wy_color{226, 232, 240, 255};
  wy_canvas_draw_text(canvas, "nine-patch + image", 18,
                      wy_point{right_x + 24.0f, body_y + right_top_height * 0.7619048f},
                      &panel_style);

  wy_text_style body_style = {};
  wy_text_style_init(&body_style);
  body_style.size = 16.0f;
  body_style.color = wy_color{148, 163, 184, 255};
  constexpr char kCaption[] = "clipped stripes / dash / blend";
  wy_canvas_draw_text(canvas, kCaption, sizeof(kCaption) - 1,
                      wy_point{right_x + 24.0f, body_y + right_top_height * 0.9142857f},
                      &body_style);

  wy_canvas_end(canvas);
}

uint32_t ParseDebugFlags(const std::string& value) {
  uint32_t flags = 0;
  if (value.find("layout") != std::string::npos) {
    flags |= WY_DEBUG_LAYOUT;
  }
  if (value.find("paint") != std::string::npos) {
    flags |= WY_DEBUG_PAINT;
  }
  if (value.find("tiles") != std::string::npos) {
    flags |= WY_DEBUG_TILES;
  }
  if (value.find("overdraw") != std::string::npos) {
    flags |= WY_DEBUG_OVERDRAW;
  }
  return flags;
}

void PrintBuffer(wy_buffer* buffer) {
  if (buffer == nullptr) {
    std::printf("{}\n");
    return;
  }
  uint32_t size = 0;
  const char* data = wy_buffer_data(buffer, &size);
  if (data != nullptr) {
    std::fwrite(data, 1, size, stdout);
  }
  std::printf("\n");
  wy_buffer_release(buffer);
}

void PrintStats(wy_context* ctx) {
  wy_frame_stats stats = {};
  wy_context_get_frame_stats(ctx, &stats);
  std::printf(
      "{\"frame\":%llu,\"layout_us\":%u,\"paint_us\":%u,\"raster_us\":%u,"
      "\"draw_calls\":%u,\"tiles\":%u,\"tiles_rasterized\":%u,"
      "\"tile_cache_hits\":%u,\"tile_cache_misses\":%u}\n",
      static_cast<unsigned long long>(stats.frame_index), stats.layout_us, stats.paint_us,
      stats.raster_us, stats.draw_calls, stats.tile_count, stats.tile_rasterized,
      stats.tile_cache_hits, stats.tile_cache_misses);
}

void RunConsole(wy_context* ctx) {
  std::string line;
  while (std::getline(std::cin, line)) {
    std::istringstream input(line);
    std::string command;
    input >> command;
    if (command.empty()) {
      continue;
    }
    if (command == "quit" || command == "exit") {
      std::printf("{\"ok\":true}\n");
      std::fflush(stdout);
      return;
    }
    if (command == "tree") {
      wy_buffer* buffer = nullptr;
      if (wy_context_dump_tree(ctx, &buffer) == WY_OK) {
        PrintBuffer(buffer);
      } else {
        std::printf("{\"ok\":false}\n");
      }
    } else if (command == "display" || command == "display-list") {
      wy_buffer* buffer = nullptr;
      if (wy_context_dump_display_list(ctx, &buffer) == WY_OK) {
        PrintBuffer(buffer);
      } else {
        std::printf("{\"ok\":false}\n");
      }
    } else if (command == "events") {
      wy_buffer* buffer = nullptr;
      if (wy_context_dump_events(ctx, &buffer) == WY_OK) {
        PrintBuffer(buffer);
      } else {
        std::printf("{\"ok\":false}\n");
      }
    } else if (command == "clear-events") {
      wy_context_clear_events(ctx);
      std::printf("{\"ok\":true}\n");
    } else if (command == "debug") {
      std::string value;
      std::getline(input, value);
      if (!value.empty() && value.front() == ' ') {
        value.erase(value.begin());
      }
      wy_context_set_debug_flags(ctx, ParseDebugFlags(value));
      const uint64_t frame = wy_context_commit(ctx, WY_COMMIT_FORCE);
      std::printf("{\"frame\":%llu,\"flags\":%u}\n", static_cast<unsigned long long>(frame),
                  wy_context_get_debug_flags(ctx));
    } else if (command == "stats") {
      PrintStats(ctx);
    } else if (command == "commit") {
      const uint64_t frame = wy_context_commit(ctx, WY_COMMIT_FORCE);
      std::printf("{\"frame\":%llu}\n", static_cast<unsigned long long>(frame));
    } else if (command == "capture") {
      std::string path;
      input >> path;
      const wy_status status =
          path.empty() ? WY_ERR_INVALID_ARGUMENT : wy_context_capture_bmp(ctx, path.c_str());
      std::printf("{\"ok\":%s,\"error\":\"%s\"}\n", status == WY_OK ? "true" : "false",
                  status == WY_OK ? "" : wy_context_last_error(ctx));
    } else if (command == "hit") {
      float x = 0.0f;
      float y = 0.0f;
      input >> x >> y;
      std::printf("{\"target\":%llu}\n",
                  static_cast<unsigned long long>(wy_context_hit_test(ctx, x, y)));
    } else if (command == "replay") {
      std::string path;
      input >> path;
      const wy_status status =
          path.empty() ? WY_ERR_INVALID_ARGUMENT : wy_context_replay_events(ctx, path.c_str());
      std::printf("{\"ok\":%s,\"error\":\"%s\"}\n", status == WY_OK ? "true" : "false",
                  status == WY_OK ? "" : wy_context_last_error(ctx));
    } else if (command == "inject") {
      std::string kind;
      input >> kind;
      if (kind == "pointer") {
        int event_type = 0;
        float x = 0.0f;
        float y = 0.0f;
        uint32_t button = 0;
        input >> event_type >> x >> y >> button;
        const wy_status status = wy_context_inject_pointer(ctx, event_type, x, y, button);
        std::printf("{\"ok\":%s}\n", status == WY_OK ? "true" : "false");
      } else if (kind == "key") {
        int event_type = 0;
        int key = 0;
        uint32_t modifiers = 0;
        input >> event_type >> key >> modifiers;
        const wy_status status = wy_context_inject_key(ctx, event_type, key, modifiers);
        std::printf("{\"ok\":%s}\n", status == WY_OK ? "true" : "false");
      } else if (kind == "text") {
        std::string text;
        std::getline(input, text);
        if (!text.empty() && text.front() == ' ') {
          text.erase(text.begin());
        }
        const wy_status status =
            wy_context_inject_text(ctx, text.data(), static_cast<uint32_t>(text.size()));
        std::printf("{\"ok\":%s}\n", status == WY_OK ? "true" : "false");
      } else if (kind == "wheel") {
        float x = 0.0f;
        float y = 0.0f;
        float dx = 0.0f;
        float dy = 0.0f;
        uint32_t modifiers = 0;
        input >> x >> y >> dx >> dy >> modifiers;
        const wy_status status = wy_context_inject_wheel(ctx, x, y, dx, dy, modifiers);
        std::printf("{\"ok\":%s}\n", status == WY_OK ? "true" : "false");
      } else {
        std::printf("{\"ok\":false,\"error\":\"unknown inject command\"}\n");
      }
    } else {
      std::printf("{\"ok\":false,\"error\":\"unknown command\"}\n");
    }
    std::fflush(stdout);
  }
}

int RunHeadless(const std::string& output_dir, uint32_t debug_flags, const std::string& event_path,
                bool console, float content_scale) {
  std::error_code error;
  std::filesystem::create_directories(output_dir, error);
  if (error) {
    std::fprintf(stderr, "cannot create output directory: %s\n", error.message().c_str());
    return 1;
  }

  wy_config config = {};
  wy_config_init(&config);
  config.width = kWindowWidth;
  config.height = kWindowHeight;
  config.headless = 1;
  config.content_scale = std::clamp(content_scale, 0.25f, 4.0f);
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::fprintf(stderr, "wenyi context creation failed\n");
    return 1;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.width.kind = WY_LENGTH_PERCENT;
  root_style.width.value = 100.0f;
  root_style.height.kind = WY_LENGTH_PERCENT;
  root_style.height.value = 100.0f;
  root_style.background = wy_color{9, 14, 28, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  const wy_texture checker = CreateChecker(ctx);
  const wy_node scene_canvas = CreateSceneCanvas(ctx);
  if (scene_canvas == 0) {
    std::fprintf(stderr, "canvas create failed: %s\n", wy_context_last_error(ctx));
    wy_texture_release(ctx, checker);
    wy_context_destroy(ctx);
    return 1;
  }
  DrawScene(ctx, scene_canvas, checker, kWindowWidth, kWindowHeight);
  wy_context_set_debug_flags(ctx, debug_flags);
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  if (!event_path.empty()) {
    if (wy_context_replay_events(ctx, event_path.c_str()) != WY_OK) {
      std::fprintf(stderr, "event replay failed: %s\n", wy_context_last_error(ctx));
      wy_texture_release(ctx, checker);
      wy_context_destroy(ctx);
      return 1;
    }
    wy_context_commit(ctx, WY_COMMIT_FORCE);
  }

  const std::string capture_path = output_dir + "/frame.bmp";
  const std::string tree_path = output_dir + "/tree.json";
  const std::string display_path = output_dir + "/display_list.json";
  const std::string events_path = output_dir + "/events.json";
  const std::string stats_path = output_dir + "/stats.txt";
  if (wy_context_capture_bmp(ctx, capture_path.c_str()) != WY_OK) {
    std::fprintf(stderr, "capture failed: %s\n", wy_context_last_error(ctx));
    wy_texture_release(ctx, checker);
    wy_context_destroy(ctx);
    return 1;
  }

  wy_buffer* tree = nullptr;
  if (wy_context_dump_tree(ctx, &tree) == WY_OK && tree != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(tree, &size);
    std::ofstream out(tree_path, std::ios::binary);
    if (data != nullptr) {
      out.write(data, static_cast<std::streamsize>(size));
    }
    wy_buffer_release(tree);
  }

  wy_buffer* display_list = nullptr;
  if (wy_context_dump_display_list(ctx, &display_list) == WY_OK && display_list != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(display_list, &size);
    std::ofstream out(display_path, std::ios::binary);
    if (data != nullptr) {
      out.write(data, static_cast<std::streamsize>(size));
    }
    wy_buffer_release(display_list);
  }

  wy_buffer* events = nullptr;
  if (wy_context_dump_events(ctx, &events) == WY_OK && events != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(events, &size);
    std::ofstream out(events_path, std::ios::binary);
    if (data != nullptr) {
      out.write(data, static_cast<std::streamsize>(size));
    }
    wy_buffer_release(events);
  }

  wy_frame_stats stats = {};
  wy_context_get_frame_stats(ctx, &stats);
  std::ofstream stats_file(stats_path);
  stats_file << "frame=" << stats.frame_index << "\n"
             << "layout_us=" << stats.layout_us << "\n"
             << "paint_us=" << stats.paint_us << "\n"
             << "raster_us=" << stats.raster_us << "\n"
             << "upload_us=" << stats.upload_us << "\n"
             << "composite_us=" << stats.composite_us << "\n"
             << "dirty_rects=" << stats.dirty_rects << "\n"
             << "draw_calls=" << stats.draw_calls << "\n"
             << "tiles=" << stats.tile_count << "\n"
             << "tiles_rasterized=" << stats.tile_rasterized << "\n"
             << "tile_cache_hits=" << stats.tile_cache_hits << "\n"
             << "tile_cache_misses=" << stats.tile_cache_misses << "\n";

  std::printf("headless artifacts: %s, %s, %s, %s, %s\n", capture_path.c_str(), tree_path.c_str(),
              display_path.c_str(), events_path.c_str(), stats_path.c_str());
  std::fflush(stdout);
  if (console) {
    RunConsole(ctx);
  }
  wy_texture_release(ctx, checker);
  wy_context_destroy(ctx);
  return 0;
}

struct LoopState {
  bool running = true;
  bool repaint = false;
  bool resize = false;
  bool minimized = false;
  uint32_t presents = 0;
  uint32_t present_limit = 0;
};

int OnWindowEvent(void* user, const wy_window_event* event) {
  auto* state = static_cast<LoopState*>(user);
  if (state == nullptr || event == nullptr) {
    return 1;
  }
  switch (event->type) {
    case WY_WINDOW_EVENT_QUIT:
    case WY_WINDOW_EVENT_CLOSE_REQUESTED:
      state->running = false;
      return 1;
    case WY_WINDOW_EVENT_MINIMIZED:
      state->minimized = true;
      return 0;
    case WY_WINDOW_EVENT_RESTORED:
    case WY_WINDOW_EVENT_MAXIMIZED:
    case WY_WINDOW_EVENT_RESIZED:
    case WY_WINDOW_EVENT_DPI_CHANGED:
      state->resize = true;
      state->repaint = true;
      state->minimized = false;
      return 0;
    case WY_WINDOW_EVENT_EXPOSED:
    case WY_WINDOW_EVENT_FOCUS_GAINED:
    case WY_WINDOW_EVENT_THEME_CHANGED:
      state->repaint = true;
      return 0;
    default:
      return 0;
  }
}

int OnKeyEvent(void* user, const wy_event* event) {
  auto* state = static_cast<LoopState*>(user);
  if (state != nullptr && event != nullptr && event->type == WY_EVENT_KEY_DOWN &&
      event->key == WY_KEY_ESCAPE) {
    state->running = false;
    return 1;
  }
  return 0;
}

int RunInteractive(const std::string& capture_path, uint32_t present_limit) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = kWindowWidth;
  config.height = kWindowHeight;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 1;
  config.headless = 0;
  wy_context* ctx = nullptr;
  if (wy_context_create_ex(&config, &ctx) != WY_OK || ctx == nullptr) {
    std::fprintf(stderr, "wenyi context creation failed\n");
    return 1;
  }

  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = "wenyi 2D";
  desc.width = kWindowWidth;
  desc.height = kWindowHeight;
  desc.resizable = 1;
  desc.high_dpi = 1;
  desc.centered = 1;
  desc.fit_to_work_area = 1;
  desc.maximized = 1;
  wy_window* window = nullptr;
  const wy_status window_status = wy_window_create(ctx, &desc, &window);
  if (window_status != WY_OK || window == nullptr) {
    std::fprintf(stderr, "framework window creation failed: status %d (%s)\n",
                 static_cast<int>(window_status), wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return 1;
  }

  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.width.kind = WY_LENGTH_PERCENT;
  root_style.width.value = 100.0f;
  root_style.height.kind = WY_LENGTH_PERCENT;
  root_style.height.value = 100.0f;
  root_style.background = wy_color{9, 14, 28, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  const wy_texture checker = CreateChecker(ctx);
  const wy_node scene_canvas = CreateSceneCanvas(ctx);
  wy_scale_info initial_scale = {};
  if (scene_canvas == 0 || wy_context_get_scale_info(ctx, &initial_scale) != WY_OK) {
    std::fprintf(stderr, "scene layout failed: %s\n", wy_context_last_error(ctx));
    wy_texture_release(ctx, checker);
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }
  DrawScene(ctx, scene_canvas, checker, initial_scale.layout_width, initial_scale.layout_height);

  LoopState loop;
  loop.present_limit = present_limit;
  wy_node_on_event(ctx, wy_context_root(ctx), WY_EVENT_MASK(WY_EVENT_KEY_DOWN), &OnKeyEvent, &loop);
  wy_node_set_focus(ctx, wy_context_root(ctx), 1);

  int status = 0;
  bool first_frame = true;
  bool captured = false;
  while (loop.running) {
    loop.repaint = false;
    loop.resize = false;
    if (wy_window_pump_events(window, &OnWindowEvent, &loop) != WY_OK || !loop.running) {
      break;
    }
    if (loop.minimized) {
      std::this_thread::sleep_for(std::chrono::milliseconds(16));
      continue;
    }
    if (loop.resize) {
      wy_scale_info scale = {};
      if (wy_context_get_scale_info(ctx, &scale) != WY_OK) {
        std::fprintf(stderr, "scene resize failed: %s\n", wy_context_last_error(ctx));
        status = 1;
        break;
      }
      DrawScene(ctx, scene_canvas, checker, scale.layout_width, scale.layout_height);
      loop.repaint = true;
    }
    const bool limit_pending = loop.present_limit != 0 && loop.presents < loop.present_limit;
    if (!first_frame && !loop.repaint && !limit_pending) {
      std::this_thread::sleep_for(std::chrono::milliseconds(8));
      continue;
    }
    if (loop.repaint || limit_pending) {
      // Diagnostic present counts and expose/resize repaints request a retained
      // frame through the public API; they never force a scene recompile.
      wy_context_request_frame(ctx);
    }
    if (wy_context_commit(ctx, WY_COMMIT_NONE) == 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(8));
      continue;
    }
    const wy_status present_status = wy_context_present(ctx);
    if (present_status != WY_OK) {
      std::fprintf(stderr, "present failed: status %d (%s)\n", static_cast<int>(present_status),
                   wy_context_last_error(ctx));
      status = 1;
      break;
    }
    ++loop.presents;
    first_frame = false;
    if (!captured && !capture_path.empty()) {
      if (wy_context_capture_bmp(ctx, capture_path.c_str()) != WY_OK) {
        std::fprintf(stderr, "capture failed: %s\n", wy_context_last_error(ctx));
        status = 1;
        break;
      }
      captured = true;
    }
    if (loop.present_limit != 0 && loop.presents >= loop.present_limit) {
      break;
    }
  }

  wy_present_stats present = {};
  wy_present_stats_init(&present);
  wy_context_get_present_stats(ctx, &present);
  wy_window_metrics metrics = {};
  wy_window_get_metrics(window, &metrics, sizeof(metrics));
  wy_scale_info final_scale = {};
  wy_context_get_scale_info(ctx, &final_scale);
  std::printf("window present: frames=%u software=%u size=%dx%d logical=%dx%d layout=%dx%d\n",
              present.present_frames, present.software_presents, metrics.pixel_width,
              metrics.pixel_height, metrics.logical_width, metrics.logical_height,
              final_scale.layout_width, final_scale.layout_height);
  std::fflush(stdout);

  wy_texture_release(ctx, checker);
  wy_window_destroy(window);
  wy_context_destroy(ctx);
  return status;
}

}  // namespace

int main(int argc, char** argv) {
  bool headless = false;
  bool console = false;
  std::string output_dir = ".";
  std::string capture_path;
  uint32_t debug_flags = 0;
  std::string event_path;
  uint32_t present_limit = 0;
  float content_scale = 1.0f;
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--headless") == 0) {
      headless = true;
    } else if (std::strcmp(argv[index], "--console") == 0) {
      console = true;
    } else if (std::strcmp(argv[index], "--out") == 0 && index + 1 < argc) {
      output_dir = argv[++index];
    } else if (std::strcmp(argv[index], "--scale") == 0 && index + 1 < argc) {
      content_scale = static_cast<float>(std::strtod(argv[++index], nullptr));
    } else if (std::strcmp(argv[index], "--capture") == 0 && index + 1 < argc) {
      capture_path = argv[++index];
    } else if (std::strcmp(argv[index], "--debug") == 0 && index + 1 < argc) {
      debug_flags = ParseDebugFlags(argv[++index]);
    } else if (std::strcmp(argv[index], "--present") == 0 && index + 1 < argc) {
      present_limit = static_cast<uint32_t>(std::strtoul(argv[++index], nullptr, 10));
    } else if (std::strcmp(argv[index], "--events") == 0 && index + 1 < argc) {
      event_path = argv[++index];
    }
  }
  if (headless) {
    return RunHeadless(output_dir, debug_flags, event_path, console, content_scale);
  }
  return RunInteractive(capture_path, present_limit);
}
