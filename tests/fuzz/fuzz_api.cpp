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
#include <limits>
#include <string>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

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

int32_t WY_CALL FuzzCompositeQueryCallback(void*, const wy_query_item*) { return WY_QUERY_STOP; }
int32_t WY_CALL FuzzPresenceQueryCallback(void*, const wy_query_item*) { return WY_QUERY_STOP; }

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

  wy_component trigger_buttons[2] = {};
  wy_component overlay_components[3] = {};
  wy_component composite_scope = 0;
  wy_component composite_items[3] = {};
  {
    wy_style trigger_style = {};
    wy_style_init(&trigger_style, sizeof(trigger_style));
    trigger_style.position = WY_POSITION_ABSOLUTE;
    trigger_style.left.kind = WY_LENGTH_PX;
    trigger_style.left.value = 8.0f;
    trigger_style.top.kind = WY_LENGTH_PX;
    trigger_style.top.value = 8.0f;
    trigger_style.width.kind = WY_LENGTH_PX;
    trigger_style.width.value = 40.0f;
    trigger_style.height.kind = WY_LENGTH_PX;
    trigger_style.height.value = 20.0f;
    for (int index = 0; index < 2; ++index) {
      wy_component_desc desc = wy_component_desc_zero();
      desc.type_id = WY_TYPE_BUTTON;
      desc.parent = wy_context_root(ctx);
      desc.style = &trigger_style;
      wy_component_create(ctx, &desc, &trigger_buttons[index]);
    }
    wy_style overlay_style = {};
    wy_style_init(&overlay_style, sizeof(overlay_style));
    overlay_style.width.kind = WY_LENGTH_PX;
    overlay_style.width.value = 80.0f;
    overlay_style.height.kind = WY_LENGTH_PX;
    overlay_style.height.value = 40.0f;
    const uint32_t overlay_types[3] = {WY_TYPE_POPUP, WY_TYPE_MODAL, WY_TYPE_NOTIFICATION};
    for (int index = 0; index < 3; ++index) {
      wy_component_desc desc = wy_component_desc_zero();
      desc.type_id = overlay_types[index];
      desc.parent = wy_context_root(ctx);
      desc.style = &overlay_style;
      wy_component_create(ctx, &desc, &overlay_components[index]);
    }
    wy_component_desc scope_desc = wy_component_desc_zero();
    scope_desc.type_id = WY_TYPE_FOCUS_SCOPE;
    scope_desc.parent = wy_context_root(ctx);
    scope_desc.style = &overlay_style;
    if (wy_component_create(ctx, &scope_desc, &composite_scope) == WY_OK && composite_scope != 0) {
      wy_style item_style = {};
      wy_style_init(&item_style, sizeof(item_style));
      item_style.width.kind = WY_LENGTH_PX;
      item_style.width.value = 36.0f;
      item_style.height.kind = WY_LENGTH_PX;
      item_style.height.value = 16.0f;
      const char* labels[3] = {"Alpha", "Beta", "Gamma"};
      for (int index = 0; index < 3; ++index) {
        wy_component_desc item_desc = wy_component_desc_zero();
        item_desc.type_id = WY_TYPE_BUTTON;
        item_desc.parent = composite_scope;
        item_desc.style = &item_style;
        if (wy_component_create(ctx, &item_desc, &composite_items[index]) == WY_OK &&
            composite_items[index] != 0) {
          wy_component_set_str(ctx, composite_items[index], WY_PROP_LABEL, labels[index],
                               static_cast<uint32_t>(std::strlen(labels[index])));
        }
      }
    }
  }

  const int ops = 1 + static_cast<int>(reader.U8() % kMaxOps);
  for (int step = 0; step < ops && reader.Remaining(); ++step) {
    switch (reader.U8() % 31) {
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
      case 24: {  // Random trigger property assignment, including stale handles.
        const wy_component overlay = overlay_components[reader.U8() % 3];
        if (overlay == 0) {
          break;
        }
        wy_component candidate = 0;
        switch (reader.U8() % 4) {
          case 0:
          case 1:
            candidate = trigger_buttons[reader.U8() % 2];
            break;
          case 2:
            candidate = overlay_components[reader.U8() % 3];
            break;
          default:
            candidate = static_cast<wy_component>(reader.U32());
            break;
        }
        wy_component_set_handle(ctx, overlay, WY_PROP_TRIGGER, candidate);
        wy_value trigger_value = wy_value_zero();
        wy_component_get(ctx, overlay, WY_PROP_TRIGGER, &trigger_value);
        break;
      }
      case 25: {  // Attach/detach trigger actions with arbitrary handles.
        const wy_component overlay = overlay_components[reader.U8() % 3];
        if (overlay == 0) {
          break;
        }
        if (reader.U8() % 2 == 0) {
          wy_component candidate = trigger_buttons[reader.U8() % 2];
          if (reader.U8() % 4 == 0) {
            candidate = static_cast<wy_component>(reader.U32());
          }
          wy_value argument = wy_value_handle(candidate);
          wy_component_invoke(ctx, overlay, WY_ACTION_ATTACH_TRIGGER, &argument, 1, nullptr);
        } else {
          wy_component_invoke(ctx, overlay, WY_ACTION_DETACH_TRIGGER, nullptr, 0, nullptr);
        }
        break;
      }
      case 26: {  // Trigger/overlay destruction exercises detached cleanup paths.
        if (reader.U8() % 2 == 0) {
          const int trigger_index = reader.U8() % 2;
          if (trigger_buttons[trigger_index] != 0) {
            wy_component_destroy(ctx, trigger_buttons[trigger_index]);
            trigger_buttons[trigger_index] = 0;
          }
        } else {
          const int overlay_index = reader.U8() % 3;
          if (overlay_components[overlay_index] != 0) {
            wy_component_destroy(ctx, overlay_components[overlay_index]);
            overlay_components[overlay_index] = 0;
          }
        }
        break;
      }
      case 27: {  // Composite FocusScope properties, item keys, and invalid values.
        if (composite_scope == 0) {
          break;
        }
        wy_component target = composite_scope;
        if (reader.U8() % 5 == 0) {
          const int item_index = reader.U8() % 3;
          if (composite_items[item_index] != 0) {
            target = composite_items[item_index];
          }
        }
        const uint32_t properties[] = {WY_PROP_COMPOSITE_ORIENTATION,
                                       WY_PROP_COMPOSITE_LOOP,
                                       WY_PROP_COMPOSITE_SELECTION_MODE,
                                       WY_PROP_COMPOSITE_FOLLOW_FOCUS,
                                       WY_PROP_COMPOSITE_FOLLOW_SELECTION,
                                       WY_PROP_COMPOSITE_RTL,
                                       WY_PROP_COMPOSITE_TYPEAHEAD,
                                       WY_PROP_COMPOSITE_PAGE_STRIDE,
                                       WY_PROP_COMPOSITE_ACTIVE_INDEX,
                                       WY_PROP_COMPOSITE_ITEM_KEY,
                                       WY_PROP_SELECTED,
                                       WY_PROP_FOCUSABLE};
        const uint32_t property = properties[reader.U8() % 12];
        if (property == WY_PROP_COMPOSITE_ITEM_KEY) {
          wy_value value = wy_value_u64((static_cast<uint64_t>(reader.U32()) << 32) |
                                        static_cast<uint64_t>(reader.U32()));
          wy_component_set(ctx, target, property, &value);
        } else if (property == WY_PROP_SELECTED || property == WY_PROP_FOCUSABLE) {
          wy_value value = wy_value_bool(reader.U8() % 2);
          wy_component_set(ctx, target, property, &value);
        } else {
          const int64_t values[] = {-3, -1, 0, 1, 2, 3, 4, 99, reader.U8()};
          wy_value value = wy_value_i64(values[reader.U8() % 9]);
          wy_component_set(ctx, target, property, &value);
        }
        wy_value readback = wy_value_zero();
        wy_component_get(ctx, target, property, &readback);
        break;
      }
      case 28: {  // Composite actions with bad indices, huge strings, and stale handles.
        wy_component target = composite_scope;
        if (reader.U8() % 6 == 0) {
          target = trigger_buttons[reader.U8() % 2];
        }
        if (target == 0) {
          break;
        }
        const uint32_t actions[] = {WY_ACTION_COMPOSITE_SET_ACTIVE, WY_ACTION_COMPOSITE_HOME,
                                    WY_ACTION_COMPOSITE_END,        WY_ACTION_COMPOSITE_PAGE_UP,
                                    WY_ACTION_COMPOSITE_PAGE_DOWN,  WY_ACTION_COMPOSITE_TYPEAHEAD,
                                    WY_ACTION_COMPOSITE_SELECT,     WY_ACTION_COMPOSITE_SELECT_ALL,
                                    WY_ACTION_CLEAR_SELECTION};
        const uint32_t action = actions[reader.U8() % 9];
        if (action == WY_ACTION_COMPOSITE_TYPEAHEAD) {
          size_t length = 0;
          const uint8_t* bytes = reader.Bytes(&length, 1024);
          wy_value argument =
              wy_value_str(reinterpret_cast<const char*>(bytes), static_cast<uint32_t>(length));
          wy_component_invoke(ctx, target, action, &argument, 1, nullptr);
        } else if (action == WY_ACTION_COMPOSITE_SET_ACTIVE ||
                   action == WY_ACTION_COMPOSITE_SELECT) {
          const int64_t index_values[] = {-5, -1, 0, 1, 2, 3, 77};
          wy_value args[2] = {
              wy_value_i64(index_values[reader.U8() % 7]),
              wy_value_i64(reader.U8() % 5 == 0 ? reader.U8() % 8 : reader.U8() % 2)};
          wy_component_invoke(ctx, target, action, args, 1 + (reader.U8() % 2), nullptr);
        } else {
          wy_component_invoke(ctx, target, action, nullptr, 0, nullptr);
        }
        break;
      }
      case 29: {  // Composite queries and random item/spawn cleanup with key reuse.
        const wy_component presence_target = trigger_buttons[reader.U8() % 2];
        if (presence_target != 0) {
          const uint32_t presence_props[] = {WY_PROP_PRESENCE_ENTER_MS, WY_PROP_PRESENCE_EXIT_MS};
          const int64_t duration_values[] = {-5, 0, 1, 17, 250};
          for (uint32_t prop : presence_props) {
            wy_value value = wy_value_i64(duration_values[reader.U8() % 5]);
            wy_component_set(ctx, presence_target, prop, &value);
          }
          wy_component_set_bool(ctx, presence_target, WY_PROP_PRESENCE_HIDE_ON_EXIT,
                                reader.U8() % 2);
          const uint32_t presence_actions[] = {WY_ACTION_PRESENCE_SHOW, WY_ACTION_PRESENCE_HIDE};
          wy_component_invoke(ctx, presence_target, presence_actions[reader.U8() % 2], nullptr, 0,
                              nullptr);
          wy_presence_state presence = {};
          wy_component_query(ctx, presence_target, WY_QUERY_PRESENCE, nullptr, 0,
                             FuzzPresenceQueryCallback, &presence);
          wy_buffer* motion_buffer = nullptr;
          if (wy_context_snapshot_json(ctx, WY_DIAG_CORE_MOTION, 0, &motion_buffer) == WY_OK &&
              motion_buffer != nullptr) {
            wy_buffer_release(motion_buffer);
          }
          const double steps[] = {-0.01,
                                  0.0,
                                  0.016,
                                  0.1,
                                  2.0,
                                  std::numeric_limits<double>::quiet_NaN(),
                                  std::numeric_limits<double>::infinity()};
          wy_context_frame(ctx, steps[reader.U8() % 7]);
        }
        if (composite_scope != 0) {
          wy_composite_state state = {};
          wy_component_query(ctx, composite_scope, WY_QUERY_COMPOSITE_STATE, nullptr, 0,
                             FuzzCompositeQueryCallback, &state);
          const int64_t index_values[] = {-1, 0, 1, 2, 3, 50};
          wy_value argument = wy_value_i64(index_values[reader.U8() % 6]);
          wy_composite_item item = {};
          wy_component_query(ctx, composite_scope, WY_QUERY_COMPOSITE_ITEM, &argument, 1,
                             FuzzCompositeQueryCallback, &item);
          if (reader.U8() % 5 == 0) {
            wy_component_query(ctx, trigger_buttons[reader.U8() % 2], WY_QUERY_COMPOSITE_STATE,
                               nullptr, 0, FuzzCompositeQueryCallback, &state);
          }
          if (reader.U8() % 4 == 0) {
            const int item_index = reader.U8() % 3;
            if (composite_items[item_index] != 0) {
              if (reader.U8() % 2 == 0) {
                const uint64_t key = 1000u + static_cast<uint64_t>(item_index);
                wy_value value = wy_value_u64(key);
                wy_component_set(ctx, composite_items[item_index], WY_PROP_COMPOSITE_ITEM_KEY,
                                 &value);
              } else {
                wy_component_destroy(ctx, composite_items[item_index]);
                composite_items[item_index] = 0;
              }
            } else {
              wy_style style = {};
              wy_style_init(&style, sizeof(style));
              style.width.kind = WY_LENGTH_PX;
              style.width.value = 36.0f;
              style.height.kind = WY_LENGTH_PX;
              style.height.value = 16.0f;
              wy_component_desc desc = wy_component_desc_zero();
              desc.type_id = WY_TYPE_BUTTON;
              desc.parent = composite_scope;
              desc.style = &style;
              if (wy_component_create(ctx, &desc, &composite_items[item_index]) == WY_OK) {
                wy_value value = wy_value_u64(1000u + static_cast<uint64_t>(item_index));
                wy_component_set(ctx, composite_items[item_index], WY_PROP_COMPOSITE_ITEM_KEY,
                                 &value);
              }
            }
          }
        }
        break;
      }
      case 30: {  // Dynamic slots, a11y relations/flags, and destroyed targets.
        wy_component host = trigger_buttons[reader.U8() % 2];
        if (host == 0 && composite_scope != 0) {
          host = composite_scope;
        }
        if (host != 0) {
          const int slot_pick = reader.U8() % 3;
          const int64_t slot_ids[] = {-1, 0, 1, 2, 99};
          wy_value args[3] = {wy_value_i64(slot_ids[reader.U8() % 5]), wy_value_handle(0),
                              wy_value_i64(0)};
          if (slot_pick == 0) {
            const wy_component candidates[4] = {0, host, trigger_buttons[reader.U8() % 2],
                                                composite_items[reader.U8() % 3]};
            args[1] = wy_value_handle(candidates[reader.U8() % 4]);
            size_t length = 0;
            const uint8_t* bytes = reader.Bytes(&length, 24);
            args[2] =
                wy_value_str(reinterpret_cast<const char*>(bytes), static_cast<uint32_t>(length));
            wy_component_invoke(ctx, host, WY_ACTION_SLOT_ATTACH, args,
                                2 + static_cast<uint32_t>(reader.U8() % 2), nullptr);
          } else if (slot_pick == 1) {
            wy_component_invoke(ctx, host, WY_ACTION_SLOT_DETACH, args, 1, nullptr);
          } else {
            wy_component_invoke(ctx, host, WY_ACTION_SLOT_CLEAR, nullptr, 0, nullptr);
          }
          const uint32_t relation_props[] = {WY_PROP_A11Y_LABELLED_BY, WY_PROP_A11Y_DESCRIBED_BY,
                                             WY_PROP_A11Y_CONTROLS, WY_PROP_A11Y_OWNS,
                                             WY_PROP_A11Y_ACTIVE_DESCENDANT};
          const uint32_t relation_prop = relation_props[reader.U8() % 5];
          const wy_component targets[5] = {0, host, trigger_buttons[0], trigger_buttons[1],
                                           composite_items[reader.U8() % 3]};
          const wy_component target = targets[reader.U8() % 5];
          wy_component_set_handle(ctx, host, relation_prop, target);
          wy_component_set_bool(ctx, host,
                                reader.U8() % 2 == 0 ? WY_PROP_INVALID : WY_PROP_REQUIRED,
                                reader.U8() % 2);
          wy_a11y_relations relations = {};
          wy_component_query(ctx, host, WY_QUERY_A11Y_RELATIONS, nullptr, 0,
                             FuzzPresenceQueryCallback, &relations);
          if (reader.U8() % 2 == 0) {
            const int index = reader.U8() % 3;
            if (composite_items[index] != 0) {
              wy_component_destroy(ctx, composite_items[index]);
              composite_items[index] = 0;
            }
          }
          wy_buffer* a11y_buffer = nullptr;
          if (wy_context_snapshot_json(ctx, WY_DIAG_CORE_A11Y, 0, &a11y_buffer) == WY_OK &&
              a11y_buffer != nullptr) {
            wy_buffer_release(a11y_buffer);
          }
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
