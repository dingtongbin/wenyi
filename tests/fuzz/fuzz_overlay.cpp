// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Coverage-guided fuzz target for the generic overlay public C ABI. Input bytes
// select Popup placement/layer/dismiss properties, actions, queries, pointer and
// Escape routing and modal/scroll-lock interactions. Every input is bounded and
// leaves no state behind.
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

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

wy_component CreateType(wy_context* ctx, uint32_t type, wy_component parent,
                        const wy_style* style = nullptr) {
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
  config.width = 240;
  config.height = 180;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return 0;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style anchor_style = {};
  wy_style_init(&anchor_style, sizeof(anchor_style));
  anchor_style.position = WY_POSITION_ABSOLUTE;
  anchor_style.left.kind = WY_LENGTH_PX;
  anchor_style.left.value = reader.F(0.0f, 180.0f);
  anchor_style.top.kind = WY_LENGTH_PX;
  anchor_style.top.value = reader.F(0.0f, 130.0f);
  anchor_style.width.kind = WY_LENGTH_PX;
  anchor_style.width.value = reader.F(8.0f, 48.0f);
  anchor_style.height.kind = WY_LENGTH_PX;
  anchor_style.height.value = reader.F(8.0f, 32.0f);
  const wy_component anchor = CreateType(ctx, WY_TYPE_BUTTON, root, &anchor_style);
  wy_style content_style = {};
  wy_style_init(&content_style, sizeof(content_style));
  content_style.width.kind = WY_LENGTH_PX;
  content_style.width.value = reader.F(20.0f, 140.0f);
  content_style.height.kind = WY_LENGTH_PX;
  content_style.height.value = reader.F(16.0f, 90.0f);
  const wy_component popup = CreateType(ctx, WY_TYPE_POPUP, root);
  if (popup == 0) {
    wy_context_destroy(ctx);
    return 0;
  }
  const wy_component content = CreateType(ctx, WY_TYPE_CONTAINER, popup, &content_style);
  const wy_component other = CreateType(ctx, WY_TYPE_POPUP, root);
  bool veto = (reader.U8() & 1u) != 0;
  const wy_component targets[2] = {popup, other};
  for (int index = 0; index < 2; ++index) {
    const wy_component target = targets[index];
    if (target == 0) {
      continue;
    }
    wy_component_set_handle(ctx, target, WY_PROP_ANCHOR, (reader.U8() & 1u) != 0 ? anchor : 0);
    wy_component_set_i64(ctx, target, WY_PROP_PLACEMENT, static_cast<int64_t>(reader.U8() % 9u));
    wy_component_set_f64(ctx, target, WY_PROP_OFFSET_X, reader.F(-80.0f, 80.0f));
    wy_component_set_f64(ctx, target, WY_PROP_OFFSET_Y, reader.F(-80.0f, 80.0f));
    wy_component_set_f64(ctx, target, WY_PROP_COLLISION_PADDING, reader.F(0.0f, 32.0f));
    wy_component_set_f64(ctx, target, WY_PROP_ARROW_SIZE, reader.F(0.0f, 24.0f));
    wy_component_set_bool(ctx, target, WY_PROP_MATCH_ANCHOR_WIDTH, reader.U8() & 1u);
    wy_component_set_bool(ctx, target, WY_PROP_OVERLAY_RTL, reader.U8() & 1u);
    wy_component_set_i64(ctx, target, WY_PROP_OVERLAY_Z,
                         static_cast<int64_t>(reader.U8() % 200u) - 100);
    wy_component_set_bool(ctx, target, WY_PROP_MODAL, reader.U8() & 1u);
    wy_component_set_bool(ctx, target, WY_PROP_FOCUS_TRAP, reader.U8() & 1u);
    wy_component_set_bool(ctx, target, WY_PROP_CLOSE_ON_ESCAPE, reader.U8() & 1u);
    wy_component_set_bool(ctx, target, WY_PROP_CLOSE_ON_BACKDROP, reader.U8() & 1u);
    wy_component_set_bool(ctx, target, WY_PROP_CLOSE_ON_FOCUS_LOSS, reader.U8() & 1u);
    wy_component_set_bool(ctx, target, WY_PROP_SCROLL_LOCK, reader.U8() & 1u);
    wy_component_set_handle(ctx, target, WY_PROP_RETURN_FOCUS_FALLBACK, anchor);
    wy_subscription subscription = 0;
    wy_component_subscribe(ctx, target, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE), 0,
                           DismissCallback, &veto, &subscription);
  }
  if (content != 0) {
    wy_style button_style = {};
    wy_style_init(&button_style, sizeof(button_style));
    button_style.width.kind = WY_LENGTH_PX;
    button_style.width.value = 30.0f;
    button_style.height.kind = WY_LENGTH_PX;
    button_style.height.value = 16.0f;
    CreateType(ctx, WY_TYPE_BUTTON, content, &button_style);
  }
  const int op_count = 2 + static_cast<int>(reader.U8() % 10u);
  for (int op = 0; op < op_count; ++op) {
    const wy_component target = targets[reader.U8() & 1u];
    if (target == 0) {
      continue;
    }
    switch (reader.U8() % 10u) {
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
        wy_value args[2] = {wy_value_f64(reader.F(0.0f, 220.0f)),
                            wy_value_f64(reader.F(0.0f, 160.0f))};
        wy_component_invoke(ctx, target, WY_ACTION_OPEN_AT, args, 2, nullptr);
        break;
      }
      case 5:
        wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0);
        break;
      case 6:
        wy_context_inject_pointer(
            ctx, (reader.U8() & 1u) != 0 ? WY_EVENT_POINTER_DOWN : WY_EVENT_POINTER_UP,
            reader.F(-16.0f, 256.0f), reader.F(-16.0f, 196.0f),
            static_cast<int32_t>(reader.U8() % 3u));
        break;
      case 7:
        wy_context_inject_wheel(ctx, reader.F(0.0f, 240.0f), reader.F(0.0f, 180.0f),
                                reader.F(-60.0f, 60.0f), reader.F(-60.0f, 60.0f), 0);
        break;
      case 8: {
        wy_overlay_placement placement = {};
        wy_component_query(ctx, target, WY_QUERY_OVERLAY_PLACEMENT, nullptr, 0, QueryCallback,
                           &placement);
        break;
      }
      default: {
        wy_overlay_layer layer = {};
        wy_component_query(ctx, target, WY_QUERY_OVERLAY_LAYER, nullptr, 0, QueryCallback, &layer);
        wy_buffer* buffer = nullptr;
        if (wy_context_snapshot_json(ctx, WY_DIAG_CORE_OVERLAY, 0, &buffer) == WY_OK &&
            buffer != nullptr) {
          wy_buffer_release(buffer);
        }
        break;
      }
    }
    if ((reader.U8() & 7u) == 0) {
      wy_context_commit(ctx, WY_COMMIT_FORCE);
    }
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_context_destroy(ctx);
  return 0;
}
