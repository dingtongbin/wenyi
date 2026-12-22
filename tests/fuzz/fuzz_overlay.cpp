// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Coverage-guided fuzz target for the generic overlay public C ABI. Input bytes
// select Popup/Modal/ContextMenu/Notification/Tooltip layer, dismissal, focus,
// placement, timer, pointer and query operations. Every input is bounded and
// leaves no state behind.
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

namespace {

struct Reader {
  const uint8_t* data = nullptr;
  size_t size = 0;
  size_t offset = 0;

  uint8_t U8() {
    if (offset >= size) {
      return 0;
    }
    return data[offset++];
  }

  float F(float low, float high) {
    const uint8_t raw = U8();
    const float unit = static_cast<float>(raw) / 255.0f;
    const float value = low + (high - low) * unit;
    return std::isfinite(value) ? value : low;
  }
};

wy_style AbsStyle(float x, float y, float w, float h) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = x;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = y;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = w;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = h;
  return style;
}

wy_style BoxStyle(float w, float h) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = w;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = h;
  return style;
}

wy_component CreateType(wy_context* ctx, uint32_t type, wy_component parent,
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

int32_t WY_CALL DismissCallback(void* user, const wy_component_event* event) {
  const bool* veto = static_cast<const bool*>(user);
  if (veto == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  if (event->event_id == WY_EVENT_DISMISS_REQUESTED && *veto) {
    return WY_EVENT_STOP;
  }
  return WY_EVENT_CONTINUE;
}

int32_t WY_CALL QueryCallback(void* user, const wy_query_item* item) {
  if (user == nullptr || item == nullptr) {
    return WY_QUERY_STOP;
  }
  return WY_QUERY_STOP;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (data == nullptr || size < 4 || size > (1u << 16)) {
    return 0;
  }
  Reader reader{data, size, 0};
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 240;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return 0;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_style anchor_style = AbsStyle(reader.F(0.0f, 220.0f), reader.F(0.0f, 170.0f),
                                         reader.F(8.0f, 56.0f), reader.F(8.0f, 32.0f));
  const wy_component anchor = CreateType(ctx, WY_TYPE_BUTTON, root, &anchor_style);
  wy_style content_style = BoxStyle(reader.F(30.0f, 150.0f), reader.F(20.0f, 90.0f));
  wy_component popup_content = 0;
  const wy_component popup = CreateType(ctx, WY_TYPE_POPUP, root, nullptr);
  if (popup == 0) {
    wy_context_destroy(ctx);
    return 0;
  }
  popup_content = CreateType(ctx, WY_TYPE_CONTAINER, popup, &content_style);
  wy_style button_style = BoxStyle(36.0f, 18.0f);
  const wy_component popup_button = CreateType(ctx, WY_TYPE_BUTTON, popup_content, &button_style);
  content_style = BoxStyle(reader.F(24.0f, 110.0f), reader.F(16.0f, 70.0f));
  const wy_component other = CreateType(ctx, WY_TYPE_POPUP, root, nullptr);
  CreateType(ctx, WY_TYPE_CONTAINER, other, &content_style);
  content_style = BoxStyle(reader.F(80.0f, 180.0f), reader.F(50.0f, 120.0f));
  const wy_component modal = CreateType(ctx, WY_TYPE_MODAL, root, &content_style);
  const wy_component notification = CreateType(ctx, WY_TYPE_NOTIFICATION, root, &content_style);
  const wy_node tooltip = CreateType(ctx, WY_TYPE_TOOLTIP, root, nullptr);
  const wy_node context_menu = CreateType(ctx, WY_TYPE_CONTEXT_MENU, root, nullptr);
  const wy_component overlays[6] = {popup, other, modal, notification, tooltip, context_menu};
  bool veto = (reader.U8() & 1u) != 0;
  for (int index = 0; index < 6; ++index) {
    const wy_component target = overlays[index];
    if (target == 0) {
      continue;
    }
    wy_component_set_i64(ctx, target, WY_PROP_OVERLAY_Z,
                         static_cast<int64_t>(reader.U8() % 200u) - 100);
    wy_component_set_bool(ctx, target, WY_PROP_CLOSE_ON_FOCUS_LOSS, reader.U8() & 1u);
    wy_component_set_bool(ctx, target, WY_PROP_SCROLL_LOCK, reader.U8() & 1u);
    wy_component_set_handle(ctx, target, WY_PROP_RETURN_FOCUS_FALLBACK, anchor);
    wy_component_set_bool(ctx, target, WY_PROP_CLOSE_ON_ESCAPE, reader.U8() & 1u);
    wy_component_set_bool(ctx, target, WY_PROP_CLOSE_ON_BACKDROP, reader.U8() & 1u);
    if (target == popup || target == other) {
      wy_component_set_handle(ctx, target, WY_PROP_ANCHOR, (reader.U8() & 1u) != 0 ? anchor : 0);
      wy_component_set_i64(ctx, target, WY_PROP_PLACEMENT, static_cast<int64_t>(reader.U8() % 9u));
      wy_component_set_f64(ctx, target, WY_PROP_OFFSET_X, reader.F(-80.0f, 80.0f));
      wy_component_set_f64(ctx, target, WY_PROP_OFFSET_Y, reader.F(-80.0f, 80.0f));
      wy_component_set_f64(ctx, target, WY_PROP_COLLISION_PADDING, reader.F(0.0f, 32.0f));
      wy_component_set_f64(ctx, target, WY_PROP_ARROW_SIZE, reader.F(0.0f, 24.0f));
      wy_component_set_bool(ctx, target, WY_PROP_MATCH_ANCHOR_WIDTH, reader.U8() & 1u);
      wy_component_set_bool(ctx, target, WY_PROP_OVERLAY_RTL, reader.U8() & 1u);
      wy_component_set_bool(ctx, target, WY_PROP_MODAL, reader.U8() & 1u);
      wy_component_set_bool(ctx, target, WY_PROP_FOCUS_TRAP, reader.U8() & 1u);
    }
    if (target == modal) {
      wy_component_set_bool(ctx, target, WY_PROP_FOCUS_TRAP, reader.U8() & 1u);
      wy_component_set_str(ctx, target, WY_PROP_TITLE, "Title", 5);
      wy_component_set_str(ctx, target, WY_PROP_MESSAGE, "Message", 7);
    }
    if (target == tooltip) {
      wy_component_set_handle(ctx, target, WY_PROP_ANCHOR, anchor);
      wy_component_set_str(ctx, target, WY_PROP_TEXT, "Tip", 3);
    }
    if (target == notification) {
      wy_component_set_i64(ctx, target, WY_PROP_DURATION_MS, 10 + (reader.U8() % 100u));
    }
    wy_subscription subscription = 0;
    wy_component_subscribe(ctx, target, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE), 0,
                           DismissCallback, &veto, &subscription);
  }
  if (popup_button != 0) {
    wy_style moved = AbsStyle(reader.F(0.0f, 80.0f), reader.F(0.0f, 40.0f), reader.F(20.0f, 90.0f),
                              reader.F(12.0f, 30.0f));
    wy_component_set_style(ctx, popup_button, &moved);
  }
  const int op_count = 4 + static_cast<int>(reader.U8() % 14u);
  for (int op = 0; op < op_count; ++op) {
    const wy_component target = overlays[reader.U8() % 6u];
    if (target == 0) {
      continue;
    }
    switch (reader.U8() % 14u) {
      case 0:
        wy_component_invoke(ctx, target, WY_ACTION_SHOW, nullptr, 0, nullptr);
        break;
      case 1:
        wy_component_invoke(ctx, target, WY_ACTION_HIDE, nullptr, 0, nullptr);
        break;
      case 2:
        wy_component_invoke(ctx, target, WY_ACTION_DISMISS, nullptr, 0, nullptr);
        break;
      case 3: {
        const int32_t reason = static_cast<int32_t>(reader.U8() % 9u);
        wy_value argument = wy_value_i64(reason);
        wy_component_invoke(ctx, target, WY_ACTION_DISMISS_REASON, &argument, 1, nullptr);
        break;
      }
      case 4: {
        wy_value args[2] = {wy_value_f64(reader.F(0.0f, 300.0f)),
                            wy_value_f64(reader.F(0.0f, 220.0f))};
        wy_component_invoke(ctx, target, WY_ACTION_OPEN_AT, args, 2, nullptr);
        break;
      }
      case 5:
        wy_component_set_i64(ctx, target, WY_PROP_OVERLAY_Z,
                             static_cast<int64_t>(reader.U8()) - 128);
        break;
      case 6: {
        const bool match = (reader.U8() & 1u) != 0;
        wy_component_set_bool(ctx, popup, WY_PROP_MATCH_ANCHOR_WIDTH, match);
        if ((reader.U8() & 7u) == 0) {
          wy_style changed = AbsStyle(reader.F(0.0f, 60.0f), reader.F(0.0f, 40.0f),
                                      reader.F(20.0f, 120.0f), reader.F(16.0f, 60.0f));
          wy_component_set_style(ctx, popup, &changed);
        }
        break;
      }
      case 7: {
        wy_value argument = wy_value_f64(reader.F(0.0f, 120.0f));
        wy_component_invoke(ctx, target, WY_ACTION_TICK, &argument, 1, nullptr);
        break;
      }
      case 8:
        wy_component_invoke(ctx, target, WY_ACTION_DISMISS_REASON, nullptr, 0, nullptr);
        break;
      case 9: {
        const int32_t key = (reader.U8() & 1u) == 0 ? WY_KEY_ESCAPE : WY_KEY_TAB;
        wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, key, 0);
        break;
      }
      case 10: {
        static const int32_t types[] = {WY_EVENT_POINTER_DOWN,  WY_EVENT_POINTER_UP,
                                        WY_EVENT_POINTER_MOVE,  WY_EVENT_POINTER_CANCEL,
                                        WY_EVENT_POINTER_ENTER, WY_EVENT_POINTER_LEAVE};
        wy_context_inject_pointer(ctx, types[reader.U8() % 6u], reader.F(-16.0f, 336.0f),
                                  reader.F(-16.0f, 256.0f), static_cast<int32_t>(reader.U8() % 3u));
        break;
      }
      case 11:
        wy_context_inject_wheel(ctx, reader.F(0.0f, 320.0f), reader.F(0.0f, 240.0f),
                                reader.F(-60.0f, 60.0f), reader.F(-60.0f, 60.0f), 0);
        break;
      case 12: {
        wy_overlay_placement placement = {};
        wy_component_query(ctx, target, WY_QUERY_OVERLAY_PLACEMENT, nullptr, 0, QueryCallback,
                           &placement);
        wy_overlay_layer layer = {};
        wy_component_query(ctx, target, WY_QUERY_OVERLAY_LAYER, nullptr, 0, QueryCallback, &layer);
        break;
      }
      default: {
        wy_buffer* buffer = nullptr;
        if (wy_context_snapshot_json(ctx, WY_DIAG_CORE_OVERLAY, 0, &buffer) == WY_OK &&
            buffer != nullptr) {
          wy_buffer_release(buffer);
        }
        if ((reader.U8() & 3u) == 0) {
          wy_context_frame(ctx, 0.016);
        }
        break;
      }
    }
    if ((reader.U8() & 7u) == 0) {
      wy_context_commit(ctx, WY_COMMIT_FORCE);
    }
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  if (popup_button != 0 && (reader.U8() & 1u) != 0) {
    wy_component_invoke(ctx, popup_button, WY_ACTION_FOCUS, nullptr, 0, nullptr);
    wy_component_destroy(ctx, popup);
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_context_frame(ctx, 0.016);
  wy_context_destroy(ctx);
  return 0;
}

#ifdef WY_FUZZ_STANDALONE_MAIN
int main() {
  uint32_t state = 0x13579bdfu;
  uint8_t data[320] = {};
  for (int iteration = 0; iteration < 64; ++iteration) {
    const size_t length = 8u + static_cast<size_t>((iteration * 37) % 280);
    for (size_t index = 0; index < length; ++index) {
      state = state * 1664525u + 1013904223u;
      data[index] = static_cast<uint8_t>(state >> 24);
    }
    LLVMFuzzerTestOneInput(data, length);
  }
  std::printf("overlay fuzz smoke: 64 iterations ok\n");
  return 0;
}
#endif
