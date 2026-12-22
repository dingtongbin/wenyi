// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Coverage-guided fuzz target for the public C API. Input bytes are a bounded
// command stream over the public surface: scene/style creation, canvas paint,
// events, focus/accessibility, resize, diagnostics, textures and fonts. The
// target is deterministic and never keeps state between inputs.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include "wenyi/wenyi.h"

namespace {

constexpr size_t kMaxInputBytes = 8192;
constexpr int kMaxOps = 48;
constexpr int kMaxBoxes = 6;
constexpr int kMaxTexts = 6;

struct Reader {
  const uint8_t* data = nullptr;
  size_t size = 0;
  size_t offset = 0;

  bool Remaining() const { return offset < size; }

  uint8_t U8() {
    if (offset >= size) {
      return 0;
    }
    return data[offset++];
  }

  uint32_t U32() {
    uint32_t value = 0;
    for (int index = 0; index < 4; ++index) {
      value = (value << 8) | U8();
    }
    return value;
  }

  float F(float low, float high) {
    if (offset + sizeof(float) > size) {
      offset = size;
      return low;
    }
    float value = 0.0f;
    std::memcpy(&value, data + offset, sizeof(value));
    offset += sizeof(value);
    if (!std::isfinite(value)) {
      value = 0.0f;
    }
    return std::clamp(value, low, high);
  }

  const uint8_t* Bytes(size_t* count, size_t maximum) {
    const size_t available = size - offset;
    const size_t length = std::min(available, maximum);
    const uint8_t* begin = data + offset;
    offset += length;
    *count = length;
    return begin;
  }
};

wy_color ReadColor(Reader* reader) {
  wy_color color = {};
  color.r = reader->U8();
  color.g = reader->U8();
  color.b = reader->U8();
  color.a = reader->U8();
  return color;
}

wy_style ReadStyle(Reader* reader) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.display = reader->U8() % 4;
  style.background = ReadColor(reader);
  style.padding[0] = reader->F(0.0f, 24.0f);
  style.padding[1] = reader->F(0.0f, 24.0f);
  style.padding[2] = reader->F(0.0f, 24.0f);
  style.padding[3] = reader->F(0.0f, 24.0f);
  if (reader->U8() % 2 == 0) {
    style.width.kind = WY_LENGTH_PX;
    style.width.value = reader->F(0.0f, 200.0f);
    style.height.kind = WY_LENGTH_PX;
    style.height.value = reader->F(0.0f, 200.0f);
  }
  style.opacity = reader->F(0.0f, 1.0f);
  style.overflow_x = reader->U8() % 3;
  style.overflow_y = reader->U8() % 3;
  style.border_radius[0] = reader->F(0.0f, 16.0f);
  style.border_radius[1] = reader->F(0.0f, 16.0f);
  style.border_radius[2] = reader->F(0.0f, 16.0f);
  style.border_radius[3] = reader->F(0.0f, 16.0f);
  return style;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (data == nullptr || size < 8 || size > kMaxInputBytes) {
    return 0;
  }
  Reader reader{data, size, 0};
  wy_config config = {};
  wy_config_init(&config);
  config.width = 64 + static_cast<int>(reader.U8() % 160);
  config.height = 64 + static_cast<int>(reader.U8() % 160);
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return 0;
  }

  wy_node boxes[kMaxBoxes] = {};
  wy_node texts[kMaxTexts] = {};
  int box_count = 0;
  int text_count = 0;
  wy_texture textures[2] = {};
  int texture_count = 0;
  wy_font fonts[2] = {};
  int font_count = 0;
  wy_canvas* canvas = nullptr;
  bool canvas_open = false;

  wy_style root = {};
  wy_style_init(&root, sizeof(root));
  root.background = wy_color{8, 12, 24, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root);

  const int ops = 1 + static_cast<int>(reader.U8() % kMaxOps);
  for (int step = 0; step < ops && reader.Remaining(); ++step) {
    switch (reader.U8() % 24) {
      case 0: {  // Style the root or a live box.
        wy_style style = ReadStyle(&reader);
        wy_node target = wy_context_root(ctx);
        if (box_count > 0) {
          target = boxes[reader.U8() % static_cast<uint8_t>(box_count)];
        }
        wy_node_set_style(ctx, target, &style);
        break;
      }
      case 1: {  // Create a box under the root.
        if (box_count < kMaxBoxes) {
          wy_style style = ReadStyle(&reader);
          boxes[box_count] = wy_box_create(ctx, wy_context_root(ctx), &style);
          if (boxes[box_count] != 0) {
            ++box_count;
          }
        }
        break;
      }
      case 2: {  // Create a text node.
        if (text_count < kMaxTexts) {
          size_t length = 0;
          const uint8_t* bytes = reader.Bytes(&length, 64);
          wy_text_style style = {};
          wy_text_style_init(&style);
          style.size = reader.F(4.0f, 48.0f);
          style.color = ReadColor(&reader);
          style.wrap = reader.U8() % 3;
          texts[text_count] =
              wy_text_create(ctx, wy_context_root(ctx), reinterpret_cast<const char*>(bytes),
                             static_cast<uint32_t>(length), &style);
          if (texts[text_count] != 0) {
            ++text_count;
          }
        }
        break;
      }
      case 3: {  // Replace text on a live text node.
        if (text_count > 0) {
          size_t length = 0;
          const uint8_t* bytes = reader.Bytes(&length, 96);
          wy_text_style style = {};
          wy_text_style_init(&style);
          style.size = reader.F(4.0f, 40.0f);
          style.color = ReadColor(&reader);
          const wy_node node = texts[reader.U8() % static_cast<uint8_t>(text_count)];
          wy_node_set_text(ctx, node, reinterpret_cast<const char*>(bytes),
                           static_cast<uint32_t>(length));
          wy_node_set_text_style(ctx, node, &style);
        }
        break;
      }
      case 4: {  // Create and begin a canvas.
        if (canvas == nullptr) {
          wy_canvas_desc desc = {};
          wy_canvas_desc_init(&desc, sizeof(desc));
          desc.style.width.kind = WY_LENGTH_PX;
          desc.style.width.value = static_cast<float>(config.width);
          desc.style.height.kind = WY_LENGTH_PX;
          desc.style.height.value = static_cast<float>(config.height);
          canvas = wy_canvas_begin(ctx, wy_canvas_create(ctx, wy_context_root(ctx), &desc));
          canvas_open = canvas != nullptr;
        }
        break;
      }
      case 5: {  // Append path primitives.
        if (canvas != nullptr) {
          wy_canvas_begin_path(canvas);
          const float x = reader.F(-32.0f, static_cast<float>(config.width) + 32.0f);
          const float y = reader.F(-32.0f, static_cast<float>(config.height) + 32.0f);
          switch (reader.U8() % 5) {
            case 0:
              wy_canvas_move_to(canvas, x, y);
              wy_canvas_line_to(canvas, reader.F(-32.0f, 256.0f), reader.F(-32.0f, 256.0f));
              break;
            case 1:
              wy_canvas_quad_to(canvas, x, y, reader.F(-32.0f, 256.0f), reader.F(-32.0f, 256.0f));
              break;
            case 2:
              wy_canvas_cubic_to(canvas, x, y, reader.F(-32.0f, 256.0f), reader.F(-32.0f, 256.0f),
                                 reader.F(-32.0f, 256.0f), reader.F(-32.0f, 256.0f));
              break;
            case 3:
              wy_canvas_rect(canvas,
                             wy_rect{x, y, std::fabs(reader.F(-96.0f, 96.0f)),
                                     std::fabs(reader.F(-96.0f, 96.0f))},
                             reader.F(0.0f, 12.0f), reader.F(0.0f, 12.0f));
              break;
            default:
              wy_canvas_ellipse(canvas, x, y, std::fabs(reader.F(-64.0f, 64.0f)),
                                std::fabs(reader.F(-64.0f, 64.0f)));
              break;
          }
          if (reader.U8() % 3 == 0) {
            wy_canvas_close(canvas);
          }
        }
        break;
      }
      case 6: {  // Fill the current path.
        if (canvas != nullptr) {
          wy_canvas_fill(canvas, ReadColor(&reader),
                         reader.U8() % 2 == 0 ? WY_FILL_NONZERO : WY_FILL_EVENODD);
        }
        break;
      }
      case 7: {  // Stroke with caps/joins/dashes.
        if (canvas != nullptr) {
          wy_stroke stroke = {};
          stroke.struct_size = sizeof(stroke);
          stroke.width = reader.F(0.0f, 12.0f);
          stroke.color = ReadColor(&reader);
          stroke.cap = reader.U8() % 3;
          stroke.join = reader.U8() % 3;
          stroke.miter_limit = reader.F(0.0f, 20.0f);
          float dash[3] = {reader.F(0.0f, 12.0f), reader.F(0.0f, 12.0f), reader.F(0.0f, 12.0f)};
          stroke.dash = dash;
          stroke.dash_count = reader.U8() % 4;
          stroke.dash_offset = reader.F(-12.0f, 12.0f);
          wy_canvas_stroke(canvas, &stroke);
        }
        break;
      }
      case 8: {  // Gradient fill.
        if (canvas != nullptr) {
          wy_gradient_stop stops[3] = {};
          stops[0].offset = 0.0f;
          stops[0].color = ReadColor(&reader);
          stops[1].offset = 0.5f;
          stops[1].color = ReadColor(&reader);
          stops[2].offset = 1.0f;
          stops[2].color = ReadColor(&reader);
          wy_gradient gradient = {};
          gradient.struct_size = sizeof(gradient);
          gradient.type = reader.U8() % 3;
          gradient.start = wy_point{reader.F(-32.0f, 224.0f), reader.F(-32.0f, 224.0f)};
          gradient.end = wy_point{reader.F(-32.0f, 224.0f), reader.F(-32.0f, 224.0f)};
          gradient.radius = std::fabs(reader.F(-128.0f, 128.0f));
          gradient.stops = stops;
          gradient.stop_count = 3;
          wy_canvas_fill_gradient(canvas, &gradient,
                                  reader.U8() % 2 == 0 ? WY_FILL_NONZERO : WY_FILL_EVENODD);
        }
        break;
      }
      case 9: {  // Clip and transform stack.
        if (canvas != nullptr) {
          if (reader.U8() % 2 == 0) {
            wy_canvas_save(canvas);
            wy_canvas_clip(canvas, reader.U8() % 2 == 0 ? WY_FILL_NONZERO : WY_FILL_EVENODD);
            wy_canvas_translate(canvas, reader.F(-64.0f, 64.0f), reader.F(-64.0f, 64.0f));
            wy_canvas_rotate(canvas, reader.F(-3.15f, 3.15f));
            wy_canvas_restore(canvas);
          } else {
            wy_canvas_clip(canvas, reader.U8() % 2 == 0 ? WY_FILL_NONZERO : WY_FILL_EVENODD);
          }
        }
        break;
      }
      case 10: {  // Canvas text.
        if (canvas != nullptr) {
          size_t length = 0;
          const uint8_t* bytes = reader.Bytes(&length, 48);
          wy_text_style style = {};
          wy_text_style_init(&style);
          style.size = reader.F(4.0f, 40.0f);
          style.color = ReadColor(&reader);
          wy_canvas_draw_text(canvas, reinterpret_cast<const char*>(bytes),
                              static_cast<uint32_t>(length),
                              wy_point{reader.F(-16.0f, 224.0f), reader.F(-16.0f, 224.0f)}, &style);
        }
        break;
      }
      case 11: {  // Texture and canvas image draw.
        if (texture_count < 2) {
          uint8_t pixels[8 * 8 * 4] = {};
          const uint32_t texture_width = 1 + reader.U8() % 8;
          const uint32_t texture_height = 1 + reader.U8() % 8;
          size_t byte_count = 0;
          const uint8_t* bytes = reader.Bytes(&byte_count, sizeof(pixels));
          if (byte_count > 0) {
            std::memcpy(pixels, bytes, byte_count);
          }
          wy_texture_desc desc = {};
          wy_texture_desc_init(&desc);
          desc.pixels = pixels;
          desc.width = texture_width;
          desc.height = texture_height;
          desc.stride = texture_width * 4;
          textures[texture_count] = wy_texture_create(ctx, &desc);
          if (textures[texture_count] != 0) {
            ++texture_count;
          }
        } else if (canvas != nullptr) {
          const wy_texture texture = textures[reader.U8() % static_cast<uint8_t>(texture_count)];
          wy_canvas_draw_image(
              canvas, texture,
              wy_rect{reader.F(-16.0f, 192.0f), reader.F(-16.0f, 192.0f),
                      std::fabs(reader.F(-96.0f, 96.0f)), std::fabs(reader.F(-96.0f, 96.0f))},
              wy_rect{}, ReadColor(&reader), reader.U8() % 2);
        }
        break;
      }
      case 12: {  // Canvas paint state.
        if (canvas != nullptr) {
          wy_canvas_set_opacity(canvas, reader.F(0.0f, 1.0f));
          wy_canvas_set_blend(canvas, reader.U8() % 5);
          wy_canvas_set_shadow(canvas, reader.F(-8.0f, 8.0f), reader.F(-8.0f, 8.0f),
                               reader.F(0.0f, 16.0f), ReadColor(&reader));
        }
        break;
      }
      case 13: {  // Pointer events.
        const float x = reader.F(-16.0f, static_cast<float>(config.width) + 16.0f);
        const float y = reader.F(-16.0f, static_cast<float>(config.height) + 16.0f);
        const int32_t types[] = {WY_EVENT_POINTER_DOWN, WY_EVENT_POINTER_UP, WY_EVENT_POINTER_MOVE,
                                 WY_EVENT_POINTER_ENTER, WY_EVENT_POINTER_LEAVE};
        wy_context_inject_pointer(ctx, types[reader.U8() % 5], x, y, reader.U8() % 3);
        break;
      }
      case 14: {  // Key events.
        wy_context_inject_key(ctx, reader.U8() % 2 == 0 ? WY_EVENT_KEY_DOWN : WY_EVENT_KEY_UP,
                              static_cast<int32_t>(reader.U8()), reader.U8());
        break;
      }
      case 15: {  // Text input.
        size_t length = 0;
        const uint8_t* bytes = reader.Bytes(&length, 64);
        wy_context_inject_text(ctx, reinterpret_cast<const char*>(bytes),
                               static_cast<uint32_t>(length));
        break;
      }
      case 16: {  // Text editing and candidate updates.
        size_t length = 0;
        const uint8_t* bytes = reader.Bytes(&length, 48);
        const int32_t length_i = static_cast<int32_t>(length);
        const int32_t start =
            static_cast<int32_t>(reader.U8() % static_cast<uint8_t>(length_i + 1));
        const int32_t end = static_cast<int32_t>(reader.U8() % static_cast<uint8_t>(length_i + 1));
        wy_context_inject_text_editing(ctx, reinterpret_cast<const char*>(bytes),
                                       static_cast<uint32_t>(length), start, end, start, end);
        if (reader.U8() % 2 == 0) {
          const std::string candidate(reinterpret_cast<const char*>(bytes), length);
          const char* candidates[] = {candidate.c_str()};
          wy_context_inject_text_candidates(ctx, candidates, 1, 0);
        }
        break;
      }
      case 17: {  // Wheel and focus traversal.
        wy_context_inject_wheel(ctx, reader.F(0.0f, 256.0f), reader.F(0.0f, 256.0f),
                                reader.F(-32.0f, 32.0f), reader.F(-32.0f, 32.0f), reader.U8());
        wy_context_focus_next(ctx, reader.U8() % 2 == 0 ? 1 : -1);
        break;
      }
      case 18: {  // Hit testing and accessibility actions.
        const wy_node node =
            wy_context_hit_test(ctx, reader.F(0.0f, 256.0f), reader.F(0.0f, 256.0f));
        if (node != 0) {
          wy_context_a11y_action(ctx, node, reader.U8() % 6, reader.F(0.0f, 1.0f));
        }
        break;
      }
      case 19: {  // Resize with a bounded non-zero size.
        const int32_t logical_width = 16 + reader.U8() % 240;
        const int32_t logical_height = 16 + reader.U8() % 240;
        const int32_t pixel_width = logical_width + reader.U8() % 32;
        const int32_t pixel_height = logical_height + reader.U8() % 32;
        wy_context_resize(ctx, logical_width, logical_height, pixel_width, pixel_height,
                          reader.F(0.25f, 2.0f));
        break;
      }
      case 20: {  // Debug flags and synthetic frame requests.
        wy_context_set_debug_flags(ctx, reader.U32() & 0x1fu);
        wy_context_request_frame(ctx);
        break;
      }
      case 21: {  // Commit and query stats.
        wy_context_commit(ctx, reader.U8() % 2 == 0 ? WY_COMMIT_FORCE : 0);
        wy_frame_stats stats = {};
        stats.struct_size = sizeof(stats);
        wy_context_get_frame_stats(ctx, &stats);
        wy_present_stats present = {};
        wy_present_stats_init(&present);
        wy_context_get_present_stats(ctx, &present);
        wy_rect damage[4] = {};
        wy_context_get_damage_rects(ctx, damage, 4);
        wy_info info = {};
        info.struct_size = sizeof(info);
        wy_context_get_info(ctx, &info, sizeof(info));
        break;
      }
      case 22: {  // Diagnostics: buffers must be released.
        wy_buffer* buffer = nullptr;
        if (wy_context_dump_tree(ctx, &buffer) == WY_OK && buffer != nullptr) {
          wy_buffer_release(buffer);
        }
        buffer = nullptr;
        if (wy_context_dump_display_list(ctx, &buffer) == WY_OK && buffer != nullptr) {
          wy_buffer_release(buffer);
        }
        buffer = nullptr;
        if (wy_context_dump_events(ctx, &buffer) == WY_OK && buffer != nullptr) {
          wy_buffer_release(buffer);
        }
        buffer = nullptr;
        if (wy_context_dump_a11y(ctx, &buffer) == WY_OK && buffer != nullptr) {
          wy_buffer_release(buffer);
        }
        break;
      }
      default: {  // Font loading and capture.
        if (font_count < 2) {
          size_t length = 0;
          const uint8_t* bytes = reader.Bytes(&length, 48);
          fonts[font_count] = wy_font_load(ctx, bytes, length);
          if (fonts[font_count] != 0) {
            ++font_count;
          }
        } else {
          wy_image* image = nullptr;
          if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
            wy_image_release(image);
          }
          wy_context_clear_events(ctx);
        }
        break;
      }
    }
  }

  if (canvas_open) {
    wy_canvas_end(canvas);
    canvas_open = false;
  }
  for (int index = 0; index < texture_count; ++index) {
    wy_texture_release(ctx, textures[index]);
  }
  for (int index = 0; index < font_count; ++index) {
    wy_font_release(ctx, fonts[index]);
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
  return 0;
}
