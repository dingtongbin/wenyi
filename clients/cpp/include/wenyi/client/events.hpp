// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Typed callback value views for component subscriptions.
//
// All pointers in these views are borrowed for the duration of the C callback.
// The common metadata lives in ComponentEvent; concrete input views add the
// fields carried by the corresponding wy_component_event channel. Callbacks
// run synchronously on the component/context owner thread.

#include <cstdint>
#include <string>
#include <string_view>

#include "wenyi/client/types.hpp"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace wenyi::client {

enum class EventPhase : uint32_t {
  kCapture = 0,
  kTarget = 1,
  kBubble = 2,
};

struct ComponentEvent {
  uint32_t event_id = 0;
  uint32_t event_class = 0;
  uint32_t phase = 0;
  uint32_t flags = 0;
  wy_component target = 0;
  wy_component current_target = 0;
  uint64_t timestamp_us = 0;
  uint64_t modifiers = 0;
  wy_value payload{};
  std::string_view text;
  const wy_str* strings = nullptr;
  uint32_t string_count = 0;
  int32_t index = 0;

  static ComponentEvent from(const wy_component_event& event) {
    ComponentEvent result;
    result.event_id = event.event_id;
    result.event_class = event.event_class;
    result.phase = event.phase;
    result.flags = event.flags;
    result.target = event.target;
    result.current_target = event.current_target;
    result.timestamp_us = event.timestamp_us;
    result.modifiers = event.modifiers;
    result.payload = event.payload;
    result.text = view(event.text);
    result.strings = event.strings;
    result.string_count = event.string_count;
    result.index = event.index;
    return result;
  }

  std::string text_string() const { return std::string(text); }

  std::string_view string_at(uint32_t index) const {
    if (index >= string_count || strings == nullptr) {
      return {};
    }
    return view(strings[index]);
  }

  bool is(uint32_t id) const { return event_id == id; }
  bool capture_phase() const { return phase == static_cast<uint32_t>(EventPhase::kCapture); }
  bool target_phase() const { return phase == static_cast<uint32_t>(EventPhase::kTarget); }
  bool bubble_phase() const { return phase == static_cast<uint32_t>(EventPhase::kBubble); }
  bool raw_input() const {
    return (flags & WY_COMPONENT_EVENT_FLAG_RAW_INPUT) != 0;
  }
  bool repeat_flag() const { return (flags & WY_COMPONENT_EVENT_FLAG_REPEAT) != 0; }
  bool secure() const { return (flags & WY_COMPONENT_EVENT_FLAG_SECURE) != 0; }
};

struct PointerEvent : ComponentEvent {
  float x = 0.0f;
  float y = 0.0f;
  float delta_x = 0.0f;
  float delta_y = 0.0f;
  float pressure = 0.0f;
  int32_t pointer_id = 0;
  int32_t pointer_type = WY_POINTER_TYPE_UNKNOWN;
  int32_t button = 0;

  static PointerEvent from(const wy_component_event& event) {
    PointerEvent result;
    static_cast<ComponentEvent&>(result) = ComponentEvent::from(event);
    result.x = event.pointer_x;
    result.y = event.pointer_y;
    result.delta_x = event.delta_x;
    result.delta_y = event.delta_y;
    result.pressure = event.pressure;
    result.pointer_id = event.pointer_id;
    result.pointer_type = event.pointer_type;
    result.button = event.button;
    return result;
  }
};

struct WheelEvent : ComponentEvent {
  float x = 0.0f;
  float y = 0.0f;
  float delta_x = 0.0f;
  float delta_y = 0.0f;
  float pressure = 0.0f;
  int32_t pointer_id = 0;
  int32_t pointer_type = WY_POINTER_TYPE_UNKNOWN;

  static WheelEvent from(const wy_component_event& event) {
    WheelEvent result;
    static_cast<ComponentEvent&>(result) = ComponentEvent::from(event);
    result.x = event.pointer_x;
    result.y = event.pointer_y;
    result.delta_x = event.delta_x;
    result.delta_y = event.delta_y;
    result.pressure = event.pressure;
    result.pointer_id = event.pointer_id;
    result.pointer_type = event.pointer_type;
    return result;
  }
};

struct KeyInputEvent : ComponentEvent {
  int32_t key = WY_KEY_UNKNOWN;
  bool repeat = false;

  static KeyInputEvent from(const wy_component_event& event) {
    KeyInputEvent result;
    static_cast<ComponentEvent&>(result) = ComponentEvent::from(event);
    result.key = event.key;
    result.repeat = event.repeat != 0;
    return result;
  }

  bool ctrl() const { return (modifiers & WY_MOD_CTRL) != 0; }
  bool shift() const { return (modifiers & WY_MOD_SHIFT) != 0; }
  bool alt() const { return (modifiers & WY_MOD_ALT) != 0; }
  bool super() const { return (modifiers & WY_MOD_SUPER) != 0; }
};

// Alias matching the existing app-level key vocabulary. Component key events
// keep the raw key/modifier/repeat payload and are not the same as window events.
using KeyEvent = KeyInputEvent;

struct TextEvent : ComponentEvent {
  bool secure = false;

  static TextEvent from(const wy_component_event& event) {
    TextEvent result;
    static_cast<ComponentEvent&>(result) = ComponentEvent::from(event);
    result.secure = (event.flags & WY_COMPONENT_EVENT_FLAG_SECURE) != 0;
    return result;
  }
};

struct ImeEvent : ComponentEvent {
  int32_t selection_start = 0;
  int32_t selection_end = 0;
  int32_t composition_start = 0;
  int32_t composition_end = 0;
  int32_t candidate_count = 0;
  int32_t selected_candidate = -1;
  bool secure = false;

  static ImeEvent from(const wy_component_event& event) {
    ImeEvent result;
    static_cast<ComponentEvent&>(result) = ComponentEvent::from(event);
    result.selection_start = event.selection_start;
    result.selection_end = event.selection_end;
    result.composition_start = event.composition_start;
    result.composition_end = event.composition_end;
    result.candidate_count = event.candidate_count;
    result.selected_candidate = event.selected_candidate;
    result.secure = (event.flags & WY_COMPONENT_EVENT_FLAG_SECURE) != 0;
    return result;
  }

  std::string_view candidate(uint32_t index) const { return string_at(index); }
};

struct FocusEvent : ComponentEvent {
  bool focused = false;

  static FocusEvent from(const wy_component_event& event) {
    FocusEvent result;
    static_cast<ComponentEvent&>(result) = ComponentEvent::from(event);
    if (!result.raw_input() && result.payload.kind == WY_VALUE_BOOL) {
      result.focused = result.payload.u64 != 0;
    } else if (!result.raw_input() && result.payload.kind == WY_VALUE_U64) {
      result.focused = result.payload.u64 != 0;
    }
    return result;
  }
};

struct DragEvent : ComponentEvent {
  float x = 0.0f;
  float y = 0.0f;
  float delta_x = 0.0f;
  float delta_y = 0.0f;
  float pressure = 0.0f;
  int32_t pointer_id = 0;
  int32_t pointer_type = WY_POINTER_TYPE_UNKNOWN;
  int32_t button = 0;

  static DragEvent from(const wy_component_event& event) {
    DragEvent result;
    static_cast<ComponentEvent&>(result) = ComponentEvent::from(event);
    result.x = event.pointer_x;
    result.y = event.pointer_y;
    result.delta_x = event.delta_x;
    result.delta_y = event.delta_y;
    result.pressure = event.pressure;
    result.pointer_id = event.pointer_id;
    result.pointer_type = event.pointer_type;
    result.button = event.button;
    return result;
  }

  uint32_t path_count() const { return string_count; }
  std::string_view path(uint32_t index) const { return string_at(index); }
};

struct GestureEvent : ComponentEvent {
  float x = 0.0f;
  float y = 0.0f;
  float delta_x = 0.0f;
  float delta_y = 0.0f;
  float pressure = 0.0f;
  float scale = 1.0f;
  int32_t gesture = 0;

  static GestureEvent from(const wy_component_event& event) {
    GestureEvent result;
    static_cast<ComponentEvent&>(result) = ComponentEvent::from(event);
    result.x = event.pointer_x;
    result.y = event.pointer_y;
    result.delta_x = event.delta_x;
    result.delta_y = event.delta_y;
    result.pressure = event.pressure;
    result.scale = event.gesture_scale;
    result.gesture = event.gesture;
    return result;
  }
};

struct A11yEvent : ComponentEvent {
  int32_t action = 0;

  static A11yEvent from(const wy_component_event& event) {
    A11yEvent result;
    static_cast<ComponentEvent&>(result) = ComponentEvent::from(event);
    if (result.payload.kind == WY_VALUE_I64) {
      result.action = static_cast<int32_t>(result.payload.i64);
    }
    return result;
  }
};

struct AnimationCompletedEvent : ComponentEvent {
  uint64_t animation = 0;

  static AnimationCompletedEvent from(const wy_component_event& event) {
    AnimationCompletedEvent result;
    static_cast<ComponentEvent&>(result) = ComponentEvent::from(event);
    if (result.payload.kind == WY_VALUE_HANDLE) {
      result.animation = result.payload.handle;
    }
    return result;
  }
};

}  // namespace wenyi::client
