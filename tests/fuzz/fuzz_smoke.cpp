// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size);

namespace {

int32_t WY_CALL SmokeDismissCallback(void*, const wy_component_event*) { return WY_EVENT_CONTINUE; }

int32_t WY_CALL SmokeQueryCallback(void*, const wy_query_item*) { return WY_QUERY_STOP; }

float RandomFloat(std::mt19937& rng, float low, float high) {
  std::uniform_real_distribution<float> distribution(low, high);
  return distribution(rng);
}

int RandomInt(std::mt19937& rng, int low, int high) {
  std::uniform_int_distribution<int> distribution(low, high);
  return distribution(rng);
}

wy_component SmokeCreateType(wy_context* ctx, uint32_t type, wy_component parent,
                             const wy_style* style) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = type;
  desc.parent = parent;
  desc.style = style;
  wy_component component = 0;
  if (wy_component_create(ctx, &desc, &component) != WY_OK) {
    return 0;
  }
  return component;
}

void RunOverlayOne(std::mt19937& rng) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 220;
  config.height = 160;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style anchor_style = {};
  wy_style_init(&anchor_style, sizeof(anchor_style));
  anchor_style.position = WY_POSITION_ABSOLUTE;
  anchor_style.left.kind = WY_LENGTH_PX;
  anchor_style.left.value = RandomFloat(rng, 0.0f, 160.0f);
  anchor_style.top.kind = WY_LENGTH_PX;
  anchor_style.top.value = RandomFloat(rng, 0.0f, 100.0f);
  anchor_style.width.kind = WY_LENGTH_PX;
  anchor_style.width.value = RandomFloat(rng, 10.0f, 48.0f);
  anchor_style.height.kind = WY_LENGTH_PX;
  anchor_style.height.value = RandomFloat(rng, 8.0f, 28.0f);
  const wy_component anchor = SmokeCreateType(ctx, WY_TYPE_BUTTON, root, &anchor_style);
  wy_style content_style = {};
  wy_style_init(&content_style, sizeof(content_style));
  content_style.width.kind = WY_LENGTH_PX;
  content_style.width.value = RandomFloat(rng, 24.0f, 120.0f);
  content_style.height.kind = WY_LENGTH_PX;
  content_style.height.value = RandomFloat(rng, 16.0f, 80.0f);
  const wy_component popup = SmokeCreateType(ctx, WY_TYPE_POPUP, root, nullptr);
  if (popup == 0) {
    wy_context_destroy(ctx);
    return;
  }
  const wy_component content = SmokeCreateType(ctx, WY_TYPE_CONTAINER, popup, &content_style);
  if (content != 0) {
    wy_style button_style = {};
    wy_style_init(&button_style, sizeof(button_style));
    button_style.width.kind = WY_LENGTH_PX;
    button_style.width.value = 32.0f;
    button_style.height.kind = WY_LENGTH_PX;
    button_style.height.value = 18.0f;
    SmokeCreateType(ctx, WY_TYPE_BUTTON, content, &button_style);
  }
  wy_component_set_handle(ctx, popup, WY_PROP_ANCHOR, RandomInt(rng, 0, 3) == 0 ? 0 : anchor);
  wy_component_set_i64(ctx, popup, WY_PROP_PLACEMENT, RandomInt(rng, 0, 8));
  wy_component_set_f64(ctx, popup, WY_PROP_OFFSET_X, RandomFloat(rng, -64.0f, 64.0f));
  wy_component_set_f64(ctx, popup, WY_PROP_OFFSET_Y, RandomFloat(rng, -64.0f, 64.0f));
  wy_component_set_f64(ctx, popup, WY_PROP_COLLISION_PADDING, RandomFloat(rng, 0.0f, 24.0f));
  wy_component_set_f64(ctx, popup, WY_PROP_ARROW_SIZE, RandomFloat(rng, 0.0f, 20.0f));
  wy_component_set_bool(ctx, popup, WY_PROP_MATCH_ANCHOR_WIDTH, RandomInt(rng, 0, 1));
  wy_component_set_bool(ctx, popup, WY_PROP_OVERLAY_RTL, RandomInt(rng, 0, 1));
  wy_component_set_i64(ctx, popup, WY_PROP_OVERLAY_Z, RandomInt(rng, -80, 160));
  wy_component_set_bool(ctx, popup, WY_PROP_MODAL, RandomInt(rng, 0, 1));
  wy_component_set_bool(ctx, popup, WY_PROP_FOCUS_TRAP, RandomInt(rng, 0, 1));
  wy_component_set_bool(ctx, popup, WY_PROP_CLOSE_ON_ESCAPE, RandomInt(rng, 0, 1));
  wy_component_set_bool(ctx, popup, WY_PROP_CLOSE_ON_BACKDROP, RandomInt(rng, 0, 1));
  wy_component_set_bool(ctx, popup, WY_PROP_CLOSE_ON_FOCUS_LOSS, RandomInt(rng, 0, 1));
  wy_component_set_bool(ctx, popup, WY_PROP_SCROLL_LOCK, RandomInt(rng, 0, 1));
  wy_subscription subscription = 0;
  wy_component_subscribe(ctx, popup, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE), 0,
                         SmokeDismissCallback, nullptr, &subscription);
  for (int op = 0; op < 6; ++op) {
    switch (RandomInt(rng, 0, 8)) {
      case 0:
        wy_component_invoke(ctx, popup, WY_ACTION_SHOW, nullptr, 0, nullptr);
        break;
      case 1:
        wy_component_invoke(ctx, popup, WY_ACTION_HIDE, nullptr, 0, nullptr);
        break;
      case 2:
        wy_component_invoke(ctx, popup, WY_ACTION_DISMISS, nullptr, 0, nullptr);
        break;
      case 3: {
        wy_value argument = wy_value_i64(RandomInt(rng, 0, 8));
        wy_component_invoke(ctx, popup, WY_ACTION_DISMISS_REASON, &argument, 1, nullptr);
        break;
      }
      case 4: {
        wy_value args[2] = {wy_value_f64(RandomFloat(rng, 0.0f, 200.0f)),
                            wy_value_f64(RandomFloat(rng, 0.0f, 140.0f))};
        wy_component_invoke(ctx, popup, WY_ACTION_OPEN_AT, args, 2, nullptr);
        break;
      }
      case 5:
        wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0);
        break;
      case 6:
        wy_context_inject_pointer(
            ctx, RandomInt(rng, 0, 1) == 0 ? WY_EVENT_POINTER_DOWN : WY_EVENT_POINTER_UP,
            RandomFloat(rng, -16.0f, 236.0f), RandomFloat(rng, -16.0f, 176.0f),
            RandomInt(rng, 0, 2));
        break;
      case 7:
        wy_context_inject_wheel(ctx, RandomFloat(rng, 0.0f, 220.0f), RandomFloat(rng, 0.0f, 160.0f),
                                RandomFloat(rng, -40.0f, 40.0f), RandomFloat(rng, -40.0f, 40.0f),
                                0);
        break;
      default: {
        wy_overlay_placement placement = {};
        wy_component_query(ctx, popup, WY_QUERY_OVERLAY_PLACEMENT, nullptr, 0, SmokeQueryCallback,
                           &placement);
        wy_overlay_layer layer = {};
        wy_component_query(ctx, popup, WY_QUERY_OVERLAY_LAYER, nullptr, 0, SmokeQueryCallback,
                           &layer);
        wy_buffer* buffer = nullptr;
        if (wy_context_snapshot_json(ctx, WY_DIAG_CORE_OVERLAY, 0, &buffer) == WY_OK &&
            buffer != nullptr) {
          wy_buffer_release(buffer);
        }
        buffer = nullptr;
        if (wy_context_snapshot_json(ctx, WY_DIAG_CORE_MOTION, 0, &buffer) == WY_OK &&
            buffer != nullptr) {
          wy_buffer_release(buffer);
        }
        break;
      }
    }
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_context_destroy(ctx);
}

void RunOne(std::mt19937& rng) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 96;
  config.height = 96;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return;
  }

  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{8, 12, 24, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = 96.0f;
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = 96.0f;
  wy_canvas* canvas = wy_canvas_begin(ctx, wy_canvas_create(ctx, wy_context_root(ctx), &desc));
  if (canvas == nullptr) {
    wy_context_destroy(ctx);
    return;
  }

  const int command_count = RandomInt(rng, 1, 24);
  for (int index = 0; index < command_count; ++index) {
    wy_canvas_begin_path(canvas);
    wy_canvas_move_to(canvas, RandomFloat(rng, -32.0f, 128.0f), RandomFloat(rng, -32.0f, 128.0f));
    const int segment_count = RandomInt(rng, 1, 5);
    for (int segment = 0; segment < segment_count; ++segment) {
      switch (RandomInt(rng, 0, 2)) {
        case 0:
          wy_canvas_line_to(canvas, RandomFloat(rng, -32.0f, 128.0f),
                            RandomFloat(rng, -32.0f, 128.0f));
          break;
        case 1:
          wy_canvas_quad_to(canvas, RandomFloat(rng, -32.0f, 128.0f),
                            RandomFloat(rng, -32.0f, 128.0f), RandomFloat(rng, -32.0f, 128.0f),
                            RandomFloat(rng, -32.0f, 128.0f));
          break;
        default:
          wy_canvas_cubic_to(canvas, RandomFloat(rng, -32.0f, 128.0f),
                             RandomFloat(rng, -32.0f, 128.0f), RandomFloat(rng, -32.0f, 128.0f),
                             RandomFloat(rng, -32.0f, 128.0f), RandomFloat(rng, -32.0f, 128.0f),
                             RandomFloat(rng, -32.0f, 128.0f));
          break;
      }
    }
    if (RandomInt(rng, 0, 1) == 0) {
      wy_canvas_close(canvas);
    }
    wy_canvas_fill(canvas,
                   wy_color{static_cast<uint8_t>(RandomInt(rng, 0, 255)),
                            static_cast<uint8_t>(RandomInt(rng, 0, 255)),
                            static_cast<uint8_t>(RandomInt(rng, 0, 255)),
                            static_cast<uint8_t>(RandomInt(rng, 40, 255))},
                   RandomInt(rng, 0, 1) == 0 ? WY_FILL_NONZERO : WY_FILL_EVENODD);
  }

  std::string text;
  const int text_size = RandomInt(rng, 0, 20);
  text.reserve(static_cast<size_t>(text_size));
  for (int index = 0; index < text_size; ++index) {
    text.push_back(static_cast<char>(RandomInt(rng, 1, 255)));
  }
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = RandomFloat(rng, 4.0f, 32.0f);
  if (!text.empty()) {
    wy_canvas_draw_text(canvas, text.data(), static_cast<uint32_t>(text.size()),
                        wy_point{RandomFloat(rng, -16.0f, 64.0f), RandomFloat(rng, 8.0f, 96.0f)},
                        &text_style);
  }
  wy_canvas_end(canvas);

  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
}

void RunCompositeOne(std::mt19937& rng) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 240;
  config.height = 180;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style scope_style = {};
  wy_style_init(&scope_style, sizeof(scope_style));
  scope_style.width.kind = WY_LENGTH_PX;
  scope_style.width.value = 200.0f;
  scope_style.height.kind = WY_LENGTH_PX;
  scope_style.height.value = 140.0f;
  const wy_component scope = SmokeCreateType(ctx, WY_TYPE_FOCUS_SCOPE, root, &scope_style);
  if (scope == 0) {
    wy_context_destroy(ctx);
    return;
  }
  wy_component items[4] = {};
  const char* labels[4] = {"Alpha", "Alpine", "Beta", "Bravo"};
  wy_style item_style = {};
  wy_style_init(&item_style, sizeof(item_style));
  item_style.width.kind = WY_LENGTH_PX;
  item_style.width.value = 48.0f;
  item_style.height.kind = WY_LENGTH_PX;
  item_style.height.value = 18.0f;
  for (int index = 0; index < 4; ++index) {
    items[index] = SmokeCreateType(ctx, WY_TYPE_BUTTON, scope, &item_style);
    if (items[index] != 0) {
      wy_component_set_str(ctx, items[index], WY_PROP_LABEL, labels[index],
                           static_cast<uint32_t>(std::strlen(labels[index])));
      if (RandomInt(rng, 0, 3) == 0) {
        wy_value key_value = wy_value_u64(1000u + static_cast<uint64_t>(RandomInt(rng, 0, 2)));
        wy_component_set(ctx, items[index], WY_PROP_COMPOSITE_ITEM_KEY, &key_value);
        wy_component_set_bool(ctx, items[index], WY_PROP_ENABLED, RandomInt(rng, 0, 1));
        wy_component_set_bool(ctx, items[index], WY_PROP_VISIBLE, RandomInt(rng, 0, 1));
      }
    }
  }
  wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_ORIENTATION, RandomInt(rng, 0, 2));
  wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_LOOP, RandomInt(rng, 0, 1));
  wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE, RandomInt(rng, 0, 3));
  wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_FOLLOW_FOCUS, RandomInt(rng, 0, 1));
  wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_FOLLOW_SELECTION, RandomInt(rng, 0, 1));
  wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_RTL, RandomInt(rng, 0, 1));
  wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_TYPEAHEAD, RandomInt(rng, 0, 1));
  wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_PAGE_STRIDE, RandomInt(rng, 1, 4));
  const int steps = RandomInt(rng, 4, 16);
  const int32_t keys[] = {
      WY_KEY_LEFT,    WY_KEY_RIGHT,     WY_KEY_UP,    WY_KEY_DOWN, WY_KEY_HOME, WY_KEY_END,
      WY_KEY_PAGE_UP, WY_KEY_PAGE_DOWN, WY_KEY_SPACE, 'a',         'b',         'f'};
  for (int step = 0; step < steps; ++step) {
    switch (RandomInt(rng, 0, 9)) {
      case 0:
      case 1:
      case 2:
        wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, keys[RandomInt(rng, 0, 11)],
                              RandomInt(rng, 0, 3) == 0 ? WY_MOD_SHIFT : 0);
        break;
      case 3: {
        wy_value args[2] = {wy_value_i64(RandomInt(rng, -1, 5)),
                            wy_value_bool(RandomInt(rng, 0, 1))};
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SET_ACTIVE, args, RandomInt(rng, 1, 2),
                            nullptr);
        break;
      }
      case 4: {
        const uint32_t actions[] = {WY_ACTION_COMPOSITE_HOME,       WY_ACTION_COMPOSITE_END,
                                    WY_ACTION_COMPOSITE_PAGE_UP,    WY_ACTION_COMPOSITE_PAGE_DOWN,
                                    WY_ACTION_COMPOSITE_SELECT_ALL, WY_ACTION_CLEAR_SELECTION};
        wy_component_invoke(ctx, scope, actions[RandomInt(rng, 0, 5)], nullptr, 0, nullptr);
        break;
      }
      case 5: {
        wy_value args[2] = {wy_value_i64(RandomInt(rng, -1, 5)),
                            wy_value_i64(RandomInt(rng, 0, 3))};
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT, args, RandomInt(rng, 1, 2),
                            nullptr);
        break;
      }
      case 6: {
        const std::string query = RandomInt(rng, 0, 1) == 0 ? "al" : "brav";
        wy_value arg = wy_value_str(query.data(), static_cast<uint32_t>(query.size()));
        wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_TYPEAHEAD, &arg, 1, nullptr);
        break;
      }
      case 7: {
        const int index = RandomInt(rng, 0, 3);
        if (items[index] != 0) {
          wy_component_set_bool(ctx, items[index], WY_PROP_ENABLED, RandomInt(rng, 0, 1));
          wy_component_set_bool(ctx, items[index], WY_PROP_VISIBLE, RandomInt(rng, 0, 1));
          if (RandomInt(rng, 0, 2) == 0) {
            wy_component_set_bool(ctx, items[index], WY_PROP_FOCUSABLE, RandomInt(rng, 0, 1));
          }
        }
        break;
      }
      case 8: {
        const int index = RandomInt(rng, 0, 3);
        if (items[index] != 0 && RandomInt(rng, 0, 2) == 0) {
          wy_component_destroy(ctx, items[index]);
          items[index] = 0;
        } else if (items[index] == 0) {
          items[index] = SmokeCreateType(ctx, WY_TYPE_BUTTON, scope, &item_style);
          if (items[index] != 0) {
            wy_value key_value = wy_value_u64(1000u + static_cast<uint64_t>(index % 3));
            wy_component_set(ctx, items[index], WY_PROP_COMPOSITE_ITEM_KEY, &key_value);
          }
        }
        break;
      }
      default: {
        wy_composite_state state = {};
        wy_component_query(ctx, scope, WY_QUERY_COMPOSITE_STATE, nullptr, 0, SmokeQueryCallback,
                           &state);
        wy_value arg = wy_value_i64(RandomInt(rng, -1, 5));
        wy_composite_item item = {};
        wy_component_query(ctx, scope, WY_QUERY_COMPOSITE_ITEM, &arg, 1, SmokeQueryCallback, &item);
        wy_context_commit(ctx, WY_COMMIT_FORCE);
        break;
      }
    }
  }
  for (int index = 0; index < 4; ++index) {
    if (items[index] != 0) {
      wy_component_set_i64(ctx, items[index], WY_PROP_PRESENCE_ENTER_MS, RandomInt(rng, 0, 25));
      wy_component_set_i64(ctx, items[index], WY_PROP_PRESENCE_EXIT_MS, RandomInt(rng, 0, 25));
      wy_component_set_bool(ctx, items[index], WY_PROP_PRESENCE_HIDE_ON_EXIT, RandomInt(rng, 0, 1));
      wy_component_invoke(
          ctx, items[index],
          RandomInt(rng, 0, 1) == 0 ? WY_ACTION_PRESENCE_SHOW : WY_ACTION_PRESENCE_HIDE, nullptr, 0,
          nullptr);
      wy_presence_state presence = {};
      wy_component_query(ctx, items[index], WY_QUERY_PRESENCE, nullptr, 0, SmokeQueryCallback,
                         &presence);
    }
  }
  wy_context_frame(ctx, RandomFloat(rng, -0.01f, 0.08f));
  wy_buffer* motion_buffer = nullptr;
  if (wy_context_snapshot_json(ctx, WY_DIAG_CORE_MOTION, 0, &motion_buffer) == WY_OK &&
      motion_buffer != nullptr) {
    wy_buffer_release(motion_buffer);
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_context_destroy(ctx);
}

void RunEventRegressionInputs() {
  // Coverage-gate event crash corpus inputs (Linux and Windows discovery).
  constexpr uint8_t kLinuxEventCrash[] = {0x1e, 0x14, 0x00, 0x01, 0x00, 0x41, 0x07,
                                          0x00, 0x70, 0x6f, 0x69, 0x65, 0x65, 0x64};
  constexpr uint8_t kWindowsEventCrash[] = {0x78, 0x50, 0x01, 0x00, 0x01, 0x10, 0x00,
                                            0xff, 0x63, 0x6c, 0x69, 0x63, 0x6b, 0x20};
  // Exercise every valid input length from the minimum 8 bytes through the
  // full crash units so short-input present-index paths stay bounded.
  for (size_t length = 8; length <= sizeof(kLinuxEventCrash); ++length) {
    LLVMFuzzerTestOneInput(kLinuxEventCrash, length);
  }
  for (size_t length = 8; length <= sizeof(kWindowsEventCrash); ++length) {
    LLVMFuzzerTestOneInput(kWindowsEventCrash, length);
  }
}

}  // namespace

int main() {
  std::mt19937 rng(0x9e3779b9u);
  RunEventRegressionInputs();
  for (int iteration = 0; iteration < 64; ++iteration) {
    RunOne(rng);
    RunOverlayOne(rng);
    RunCompositeOne(rng);
  }
  std::printf(
      "fuzz smoke: 64 iterations (canvas + overlay + composite) + event crash regressions ok\n");
  return 0;
}
