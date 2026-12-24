// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (data == nullptr || size < 8 || size > (1u << 20)) {
    return 0;
  }
  wy_config config = {};
  wy_config_init(&config);
  config.width = 160;
  config.height = 120;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return 0;
  }
  wy_style root = {};
  wy_style_init(&root, sizeof(root));
  root.background = wy_color{8, 12, 24, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root);
  wy_style box = {};
  wy_style_init(&box, sizeof(box));
  box.position = WY_POSITION_ABSOLUTE;
  box.left.kind = WY_LENGTH_PX;
  box.top.kind = WY_LENGTH_PX;
  box.width.kind = WY_LENGTH_PX;
  box.height.kind = WY_LENGTH_PX;
  box.width.value = 80.0f;
  box.height.value = 40.0f;
  box.background = wy_color{40, 120, 220, 255};
  wy_box_create(ctx, wy_context_root(ctx), &box);

  wy_component trigger = 0;
  wy_component popup = 0;
  {
    wy_style trigger_style = {};
    wy_style_init(&trigger_style, sizeof(trigger_style));
    trigger_style.position = WY_POSITION_ABSOLUTE;
    trigger_style.left.kind = WY_LENGTH_PX;
    trigger_style.left.value = 0.0f;
    trigger_style.top.kind = WY_LENGTH_PX;
    trigger_style.top.value = 0.0f;
    trigger_style.width.kind = WY_LENGTH_PX;
    trigger_style.width.value = 160.0f;
    trigger_style.height.kind = WY_LENGTH_PX;
    trigger_style.height.value = 120.0f;
    wy_component_desc trigger_desc = wy_component_desc_zero();
    trigger_desc.type_id = WY_TYPE_BUTTON;
    trigger_desc.parent = wy_context_root(ctx);
    trigger_desc.style = &trigger_style;
    if (wy_component_create(ctx, &trigger_desc, &trigger) == WY_OK && trigger != 0) {
      wy_style popup_style = {};
      wy_style_init(&popup_style, sizeof(popup_style));
      popup_style.width.kind = WY_LENGTH_PX;
      popup_style.width.value = 80.0f;
      popup_style.height.kind = WY_LENGTH_PX;
      popup_style.height.value = 40.0f;
      wy_component_desc popup_desc = wy_component_desc_zero();
      popup_desc.type_id = WY_TYPE_POPUP;
      popup_desc.parent = wy_context_root(ctx);
      popup_desc.style = &popup_style;
      if (wy_component_create(ctx, &popup_desc, &popup) == WY_OK && popup != 0) {
        wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, trigger);
        wy_component_set_bool(ctx, popup, WY_PROP_CLOSE_ON_ESCAPE, 1);
        wy_component_set_bool(ctx, popup, WY_PROP_CLOSE_ON_BACKDROP, 1);
      }
    }
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);

  wy_component composite_scope = 0;
  wy_component composite_items[4] = {};
  {
    wy_style scope_style = {};
    wy_style_init(&scope_style, sizeof(scope_style));
    scope_style.width.kind = WY_LENGTH_PX;
    scope_style.width.value = 140.0f;
    scope_style.height.kind = WY_LENGTH_PX;
    scope_style.height.value = 80.0f;
    wy_component_desc scope_desc = wy_component_desc_zero();
    scope_desc.type_id = WY_TYPE_FOCUS_SCOPE;
    scope_desc.parent = wy_context_root(ctx);
    scope_desc.style = &scope_style;
    if (wy_component_create(ctx, &scope_desc, &composite_scope) == WY_OK && composite_scope != 0) {
      wy_component_set_i64(ctx, composite_scope, WY_PROP_COMPOSITE_ORIENTATION, data[0] % 3);
      wy_component_set_bool(ctx, composite_scope, WY_PROP_COMPOSITE_LOOP, data[1] % 2);
      wy_component_set_i64(ctx, composite_scope, WY_PROP_COMPOSITE_SELECTION_MODE, data[2] % 4);
      wy_component_set_bool(ctx, composite_scope, WY_PROP_COMPOSITE_FOLLOW_FOCUS, data[3] % 2);
      wy_component_set_bool(ctx, composite_scope, WY_PROP_COMPOSITE_FOLLOW_SELECTION, data[4] % 2);
      wy_component_set_bool(ctx, composite_scope, WY_PROP_COMPOSITE_RTL, data[5] % 2);
      wy_component_set_i64(ctx, composite_scope, WY_PROP_COMPOSITE_PAGE_STRIDE, 1 + (data[6] % 3));
      const char* labels[4] = {"Alpha", "Alpine", "Beta", "Bravo"};
      wy_style item_style = {};
      wy_style_init(&item_style, sizeof(item_style));
      item_style.width.kind = WY_LENGTH_PX;
      item_style.width.value = 24.0f;
      item_style.height.kind = WY_LENGTH_PX;
      item_style.height.value = 14.0f;
      for (int index = 0; index < 4; ++index) {
        wy_component_desc item_desc = wy_component_desc_zero();
        item_desc.type_id = WY_TYPE_BUTTON;
        item_desc.parent = composite_scope;
        item_desc.style = &item_style;
        if (wy_component_create(ctx, &item_desc, &composite_items[index]) == WY_OK &&
            composite_items[index] != 0) {
          wy_component_set_str(ctx, composite_items[index], WY_PROP_LABEL, labels[index],
                               static_cast<uint32_t>(std::strlen(labels[index])));
          if ((data[7] + index) % 3 == 0) {
            wy_component_set_bool(ctx, composite_items[index], WY_PROP_ENABLED, 0);
          }
          if ((data[0] + index) % 4 == 0) {
            wy_component_set_bool(ctx, composite_items[index], WY_PROP_VISIBLE, 0);
          }
        }
      }
    }
  }

  const bool pointer_inside = (data[2] % 2) != 0;
  const float x = pointer_inside ? 80.0f : static_cast<float>(data[0]);
  const float y = pointer_inside ? 60.0f : static_cast<float>(data[1]);
  const int32_t button = data[3] % 3;
  wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, x, y, button);
  wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, x, y, button);
  wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, x, y, 0);
  if (trigger != 0 && (data[4] % 2) == 0) {
    wy_component_invoke(ctx, trigger, WY_ACTION_FOCUS, nullptr, 0, nullptr);
  }
  const int32_t keys[] = {WY_KEY_ENTER, WY_KEY_SPACE, WY_KEY_ESCAPE, WY_KEY_TAB};
  const int32_t key = keys[data[5] % 4];
  wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, key, 0);
  wy_context_inject_key(ctx, WY_EVENT_KEY_UP, key, 0);
  if (pointer_inside && trigger != 0) {
    wy_context_a11y_action(ctx, trigger, WY_A11Y_ACTION_ACTIVATE, 0.0f);
  }
  wy_context_inject_pointer(ctx, data[2] % 2 == 0 ? WY_EVENT_POINTER_DOWN : WY_EVENT_POINTER_UP, x,
                            y, data[3] % 3);
  wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, x, y, 0);
  wy_context_inject_key(ctx, data[4] % 2 == 0 ? WY_EVENT_KEY_DOWN : WY_EVENT_KEY_UP, data[5], 0);
  wy_context_inject_wheel(ctx, x, y, static_cast<float>(data[6]), static_cast<float>(data[7]), 0);
  wy_context_inject_text(ctx, reinterpret_cast<const char*>(data + 8), size - 8);
  wy_context_focus_next(ctx, data[4] % 2 == 0 ? 1 : -1);
  if (composite_scope != 0) {
    for (int index = 0; index < 4; ++index) {
      if (composite_items[index] != 0 && data[(8 + index) % size] % 2 == 0) {
        wy_component_invoke(ctx, composite_items[index], WY_ACTION_FOCUS, nullptr, 0, nullptr);
        break;
      }
    }
    const int32_t nav_keys[] = {WY_KEY_LEFT,  WY_KEY_RIGHT, WY_KEY_UP,      WY_KEY_DOWN,
                                WY_KEY_HOME,  WY_KEY_END,   WY_KEY_PAGE_UP, WY_KEY_PAGE_DOWN,
                                WY_KEY_SPACE, WY_KEY_ENTER, WY_KEY_TAB,     'a',
                                'b',          'f',          WY_KEY_ESCAPE};
    const int steps = 4 + static_cast<int>(data[6] % 12);
    for (int step = 0; step < steps; ++step) {
      const uint8_t selector = data[(step * 7 + 9) % size];
      wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, nav_keys[selector % 15],
                            (data[(step * 5 + 3) % size] % 4) == 0 ? WY_MOD_SHIFT : 0);
      const int item_index = data[(step * 3 + 1) % size] % 4;
      if (composite_items[item_index] != 0) {
        if (selector % 11 == 0) {
          wy_component_destroy(ctx, composite_items[item_index]);
          composite_items[item_index] = 0;
        } else {
          wy_component_set_bool(ctx, composite_items[item_index], WY_PROP_ENABLED,
                                (selector + step) % 2);
          wy_component_set_bool(ctx, composite_items[item_index], WY_PROP_VISIBLE,
                                (selector + step + 1) % 2);
          if (selector % 3 == 0) {
            wy_component_set_bool(ctx, composite_items[item_index], WY_PROP_FOCUSABLE,
                                  (selector + step + 2) % 2);
          }
        }
      }
    }
    wy_composite_state state = {};
    wy_component_query(
        ctx, composite_scope, WY_QUERY_COMPOSITE_STATE, nullptr, 0,
        [](void*, const wy_query_item*) -> int32_t { return WY_QUERY_STOP; }, &state);
  }
  if (composite_scope != 0) {
    for (int index = 0; index < 4; ++index) {
      wy_component item = composite_items[index];
      if (item == 0) {
        continue;
      }
      wy_component_set_i64(ctx, item, WY_PROP_PRESENCE_ENTER_MS, 0);
      wy_component_set_i64(ctx, item, WY_PROP_PRESENCE_EXIT_MS, 12);
      wy_component_set_bool(ctx, item, WY_PROP_PRESENCE_HIDE_ON_EXIT, data[(8 + index) % size] % 2);
      wy_component_invoke(
          ctx, item,
          data[(12 + index) % size] % 2 == 0 ? WY_ACTION_PRESENCE_SHOW : WY_ACTION_PRESENCE_HIDE,
          nullptr, 0, nullptr);
      wy_presence_state presence = {};
      wy_component_query(
          ctx, item, WY_QUERY_PRESENCE, nullptr, 0,
          [](void*, const wy_query_item*) -> int32_t { return WY_QUERY_STOP; }, &presence);
    }
    wy_buffer* motion_buffer = nullptr;
    if (wy_context_snapshot_json(ctx, WY_DIAG_CORE_MOTION, 0, &motion_buffer) == WY_OK &&
        motion_buffer != nullptr) {
      wy_buffer_release(motion_buffer);
    }
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
  return 0;
}
