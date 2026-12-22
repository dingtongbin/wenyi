// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/internal.h"

#include "wenyi/wenyi_diagnostics.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <new>
#include <string>
#include <utility>

#include "adapters/platform_adapter.h"
#include "core/component_runtime.h"
#include "core/events_internal.h"
#include "core/window_internal.h"
#include "wenyi/wenyi.h"

namespace wenyi {
namespace {

wy_node HitTest(wy_context* ctx, wy_node id, float x, float y) {
  return wenyi::HitTestSceneNode(ctx, id, x, y);
}

bool DispatchChain(wy_context* ctx, DebugEvent& debug_event, wy_node stop_before = 0) {
  if (ctx == nullptr || debug_event.target == 0 || debug_event.target == stop_before) {
    return false;
  }
  wy_event event = {};
  event.struct_size = sizeof(event);
  event.type = debug_event.type;
  event.target = debug_event.target;
  event.x = debug_event.x;
  event.y = debug_event.y;
  event.dx = debug_event.dx;
  event.dy = debug_event.dy;
  event.button = debug_event.button;
  event.pointer_id = debug_event.pointer_id;
  event.pressure = debug_event.pressure;
  event.key = debug_event.key;
  event.modifiers = debug_event.modifiers;
  event.repeat = debug_event.repeat ? 1 : 0;
  event.pointer_type = debug_event.pointer_type;
  event.gesture = debug_event.gesture;
  event.gesture_scale = debug_event.gesture_scale;
  event.text = debug_event.text.empty() ? nullptr : debug_event.text.c_str();
  event.text_len = static_cast<uint32_t>(debug_event.text.size());
  event.timestamp = debug_event.timestamp;
  event.selection_start = debug_event.selection_start;
  event.selection_end = debug_event.selection_end;
  event.composition_start = debug_event.composition_start;
  event.composition_end = debug_event.composition_end;
  event.a11y_action = debug_event.a11y_action;
  event.a11y_value = debug_event.a11y_value;
  event.candidate_count = debug_event.candidate_count;
  event.selected_candidate = debug_event.selected_candidate;
  std::vector<const char*> candidate_ptrs;
  std::vector<const char*> path_ptrs;
  try {
    candidate_ptrs.reserve(debug_event.candidate_items.size());
    for (const std::string& candidate : debug_event.candidate_items) {
      candidate_ptrs.push_back(candidate.c_str());
    }
    path_ptrs.reserve(debug_event.paths.size());
    for (const std::string& path : debug_event.paths) {
      path_ptrs.push_back(path.c_str());
    }
  } catch (...) {
    SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to build the event payload");
    return false;
  }
  event.candidates = candidate_ptrs.empty() ? nullptr : candidate_ptrs.data();
  event.paths = path_ptrs.empty() ? nullptr : path_ptrs.data();
  event.path_count = static_cast<int32_t>(path_ptrs.size());

  // Build the propagation chain once. Raw node hooks keep their historical
  // target -> ancestor order; component subscriptions additionally receive the
  // capture phase from the highest ancestor down to the target parent. Common
  // shallow chains stay on the stack instead of allocating per event.
  constexpr size_t kInlineChain = 32;
  wy_node inline_chain[kInlineChain];
  size_t chain_size = 0;
  std::vector<wy_node> heap_chain;
  const auto chain_at = [&](size_t index) -> wy_node {
    return heap_chain.empty() ? inline_chain[index] : heap_chain[index];
  };
  try {
    wy_node target = debug_event.target;
    while (target != 0 && target != stop_before) {
      Node* node = FindNode(ctx, target);
      if (node == nullptr) {
        break;
      }
      if (chain_size < kInlineChain) {
        inline_chain[chain_size] = target;
      } else {
        if (heap_chain.empty()) {
          heap_chain.assign(inline_chain, inline_chain + kInlineChain);
        }
        heap_chain.push_back(target);
      }
      ++chain_size;
      target = node->parent;
    }
  } catch (...) {
    SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to allocate the event propagation chain");
    return false;
  }

  uint32_t component_event_id = 0;
  const wenyi::ComponentRuntime& runtime = wenyi::Runtime(ctx);
  const bool has_component_event =
      !runtime.subscriptions.empty() &&
      wenyi::ComponentEventIdForRaw(debug_event.type, &component_event_id);
  if (has_component_event) {
    for (size_t index = chain_size; index > 1; --index) {
      if (wenyi::DispatchComponentRawEvent(ctx, debug_event.target, chain_at(index - 1), 0,
                                           event)) {
        return true;
      }
    }
  }

  for (size_t index = 0; index < chain_size; ++index) {
    const wy_node target = chain_at(index);
    Node* node = FindNode(ctx, target);
    if (node == nullptr) {
      break;
    }
    bool stopped = false;
    const std::vector<EventHook>* source_hooks =
        node->extras != nullptr ? &node->extras->event_hooks : nullptr;
    if (source_hooks != nullptr && !source_hooks->empty()) {
      // Snapshot hooks before dispatch so callbacks may register new hooks on
      // this node without invalidating the active iteration. Small hook lists
      // stay on the stack and nodes without extras avoid allocation.
      constexpr size_t kInlineHooks = 8;
      EventHook inline_hooks[kInlineHooks];
      std::vector<EventHook> heap_hooks;
      const size_t hook_count = source_hooks->size();
      const EventHook* hooks = nullptr;
      if (hook_count <= kInlineHooks) {
        std::copy_n(source_hooks->data(), hook_count, inline_hooks);
        hooks = inline_hooks;
      } else {
        try {
          heap_hooks = *source_hooks;
        } catch (...) {
          SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to snapshot event hooks");
          return false;
        }
        hooks = heap_hooks.data();
      }
      for (size_t hook_index = 0; hook_index < hook_count; ++hook_index) {
        const EventHook& hook = hooks[hook_index];
        if (hook.fn == nullptr || (hook.mask & WY_EVENT_MASK(debug_event.type)) == 0) {
          continue;
        }
        try {
          if (hook.fn(hook.user, &event) != 0) {
            stopped = true;
            break;
          }
        } catch (...) {
          SetError(ctx, WY_ERR_INVALID_STATE, "event callback threw");
          stopped = true;
          break;
        }
      }
    }
    if (stopped) {
      return true;
    }
    if (has_component_event && wenyi::DispatchComponentRawEvent(ctx, debug_event.target, target,
                                                                index == 0 ? 1u : 2u, event)) {
      return true;
    }
    if (index == 0 && debug_event.type == WY_EVENT_WHEEL) {
      // Native scrollables own wheel gestures before ancestor/root
      // subscriptions run, so an inner TextArea/List/ScrollArea never leaks
      // the wheel to an enclosing page ScrollView.
      if (wenyi::HandleWheelDefault(ctx, debug_event.target, debug_event)) {
        return true;
      }
    }
  }
  return false;
}

bool Dispatch(wy_context* ctx, DebugEvent& debug_event, wy_node stop_before = 0) {
  const bool stopped = DispatchChain(ctx, debug_event, stop_before);
  wenyi::UpdateComponentInteractionState(ctx, debug_event, stopped);
  return stopped;
}

// Records and dispatches one event. Enter/leave are recorded too so the event
// dump and replay paths see the same hover transitions as live input.
void RecordAndDispatch(wy_context* ctx, DebugEvent& event, wy_node stop_before = 0) {
  try {
    ctx->events.push_back(event);
  } catch (...) {
    SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to record input event");
    return;
  }
  Dispatch(ctx, event, stop_before);
  wenyi::DebugAfterEvent(ctx, event.type, event.target);
}

// Deepest node that is an ancestor of both inputs (or one of them). Hover
// enter/leave dispatch stops before this node, so moving between descendants of
// a composite widget does not toggle the widget's own hover state.
wy_node DeepestCommonAncestor(wy_context* ctx, wy_node first, wy_node second) {
  if (first == 0 || second == 0) {
    return 0;
  }
  const Node* second_node = FindNode(ctx, second);
  while (second_node != nullptr) {
    if (second_node->id == first || IsDescendant(ctx, second_node->id, first)) {
      return second_node->id;
    }
    if (second_node->parent == 0) {
      break;
    }
    second_node = FindNode(ctx, second_node->parent);
  }
  return 0;
}

int32_t CursorForHover(wy_context* ctx) {
  wy_node node = ctx->hover_node;
  while (node != 0) {
    const Node* current = FindNode(ctx, node);
    if (current == nullptr) {
      break;
    }
    if (current->style.cursor > WY_CURSOR_AUTO && current->style.cursor <= WY_CURSOR_HIDDEN) {
      return current->style.cursor;
    }
    node = current->parent;
  }
  return WY_CURSOR_AUTO;
}

void ApplyHoverCursor(wy_context* ctx) {
  if (ctx->platform == nullptr || ctx->native_window == nullptr || ctx->window == nullptr) {
    return;
  }
  const int32_t shape = CursorForHover(ctx);
  if (shape == ctx->cursor_shape) {
    return;
  }
  if (ctx->platform->set_cursor(ctx->native_window, shape)) {
    ctx->cursor_shape = shape;
  }
}

void DispatchHoverTransition(wy_context* ctx, wy_node next, float x, float y) {
  const wy_node previous = ctx->hover_node;
  ctx->pointer_x = x;
  ctx->pointer_y = y;
  if (previous == next) {
    return;
  }
  const wy_node common = DeepestCommonAncestor(ctx, previous, next);
  // A composite widget that contains both targets keeps its hover state: stop
  // before it. The scene root is not a composite widget, so events between its
  // children still bubble to root listeners.
  const wy_node stop_before = common == wenyi::SceneRoot(ctx) ? 0 : common;
  if (previous != 0) {
    DebugEvent leave;
    leave.type = WY_EVENT_POINTER_LEAVE;
    leave.target = previous;
    leave.x = x;
    leave.y = y;
    leave.pointer_id = ctx->pointer_id;
    leave.pointer_type = ctx->pointer_type;
    RecordAndDispatch(ctx, leave, stop_before);
  }
  if (next != 0) {
    DebugEvent enter;
    enter.type = WY_EVENT_POINTER_ENTER;
    enter.target = next;
    enter.x = x;
    enter.y = y;
    enter.pointer_id = ctx->pointer_id;
    enter.pointer_type = ctx->pointer_type;
    RecordAndDispatch(ctx, enter, stop_before);
  }
  ctx->hover_node = next;
  ApplyHoverCursor(ctx);
}

// Default key action shared by platform events and deterministic injectors.
// Widgets that consume Tab themselves stop propagation and keep their own
// focus trap; otherwise Tab moves focus to the next focusable node.
void ApplyDefaultKeyAction(wy_context* ctx, const DebugEvent& event, bool stopped) {
  if (stopped || event.type != WY_EVENT_KEY_DOWN || event.repeat || event.key != WY_KEY_TAB) {
    return;
  }
  // When a trapping overlay owns key routing, wy_context_focus_next filters
  // candidates to that layer, so Tab moves stale background focus into/within
  // the trap instead of being suppressed.
  // Term consumes Tab itself so terminal key encoding can emit the byte or
  // modified CSI sequence instead of moving focus.
  for (wy_node node = ctx == nullptr ? 0 : ctx->focused; node != 0;) {
    const ComponentData* data = DataFor(ctx, node);
    if (data != nullptr && data->type_id == WY_TYPE_TERM) {
      return;
    }
    const Node* current = FindNode(ctx, node);
    if (current == nullptr) {
      break;
    }
    node = current->parent;
  }
  wy_context_focus_next(ctx, (event.modifiers & WY_MOD_SHIFT) != 0 ? -1 : 1);
}

// Maps window coordinates (logical client units or physical pixels) to scene
// layout coordinates. The context carries the render target size, content
// offset and combined device x page x pinch scale, and the framework window
// carries the logical client size. Keeping the mapping in core means every
// adapter and demo uses the same hit-test/IME geometry.
void MapPlatformWindowCoordinates(wy_context* ctx, PlatformEvent* event) {
  if (ctx == nullptr || event == nullptr || ctx->pixel_width <= 0 || ctx->pixel_height <= 0 ||
      ctx->window_logical_width <= 0 || ctx->window_logical_height <= 0 ||
      !(ctx->render_scale > 0.0f)) {
    return;
  }
  const float scale_x =
      static_cast<float>(ctx->pixel_width) / static_cast<float>(ctx->window_logical_width);
  const float scale_y =
      static_cast<float>(ctx->pixel_height) / static_cast<float>(ctx->window_logical_height);
  switch (event->type) {
    case wenyi::PlatformEventType::kPointerDown:
    case wenyi::PlatformEventType::kPointerUp:
    case wenyi::PlatformEventType::kPointerMove:
    case wenyi::PlatformEventType::kPointerWheel:
    case wenyi::PlatformEventType::kPointerEnter:
    case wenyi::PlatformEventType::kPointerLeave:
    case wenyi::PlatformEventType::kPointerCancel:
    case wenyi::PlatformEventType::kDropFile:
    case wenyi::PlatformEventType::kDropText:
    case wenyi::PlatformEventType::kDragEnter:
    case wenyi::PlatformEventType::kDragOver:
    case wenyi::PlatformEventType::kDragLeave:
      if (ctx->window_pixel_coordinates) {
        // The adapter reports native pixel coordinates. Physical pixels are
        // converted through the same combined render scale used by paint.
        event->x = (event->x - ctx->content_offset_x) / ctx->render_scale;
        event->y = (event->y - ctx->content_offset_y) / ctx->render_scale;
        if (event->type != PlatformEventType::kPointerWheel) {
          event->dx /= ctx->render_scale;
          event->dy /= ctx->render_scale;
        }
      } else {
        event->x = (event->x * scale_x - ctx->content_offset_x) / ctx->render_scale;
        event->y = (event->y * scale_y - ctx->content_offset_y) / ctx->render_scale;
        if (event->type != PlatformEventType::kPointerWheel) {
          event->dx = event->dx * scale_x / ctx->render_scale;
          event->dy = event->dy * scale_y / ctx->render_scale;
        }
      }
      break;
    default:
      break;
  }
}

int32_t EventTypeForPlatform(wenyi::PlatformEventType type) {
  switch (type) {
    case wenyi::PlatformEventType::kPointerDown:
      return WY_EVENT_POINTER_DOWN;
    case wenyi::PlatformEventType::kPointerUp:
      return WY_EVENT_POINTER_UP;
    case wenyi::PlatformEventType::kPointerMove:
      return WY_EVENT_POINTER_MOVE;
    case wenyi::PlatformEventType::kPointerEnter:
      return WY_EVENT_POINTER_ENTER;
    case wenyi::PlatformEventType::kPointerLeave:
      return WY_EVENT_POINTER_LEAVE;
    case wenyi::PlatformEventType::kPointerCancel:
      return WY_EVENT_POINTER_CANCEL;
    case wenyi::PlatformEventType::kPointerWheel:
      return WY_EVENT_WHEEL;
    case wenyi::PlatformEventType::kGesture:
      return WY_EVENT_GESTURE;
    case wenyi::PlatformEventType::kDropFile:
    case wenyi::PlatformEventType::kDropText:
      return WY_EVENT_FILE_DROP;
    case wenyi::PlatformEventType::kDragEnter:
      return WY_EVENT_DRAG_ENTER;
    case wenyi::PlatformEventType::kDragOver:
      return WY_EVENT_DRAG_OVER;
    case wenyi::PlatformEventType::kDragLeave:
      return WY_EVENT_DRAG_LEAVE;
    case wenyi::PlatformEventType::kKeyDown:
      return WY_EVENT_KEY_DOWN;
    case wenyi::PlatformEventType::kKeyUp:
      return WY_EVENT_KEY_UP;
    case wenyi::PlatformEventType::kTextInput:
      return WY_EVENT_TEXT_INPUT;
    case wenyi::PlatformEventType::kTextEditing:
      return WY_EVENT_TEXT_EDITING;
    case wenyi::PlatformEventType::kImeCandidates:
      return WY_EVENT_TEXT_CANDIDATES;
    case wenyi::PlatformEventType::kQuit:
    case wenyi::PlatformEventType::kWindowCloseRequested:
      return WY_EVENT_CLOSE;
    case wenyi::PlatformEventType::kWindowResized:
    case wenyi::PlatformEventType::kWindowPixelSizeChanged:
      return WY_EVENT_RESIZE;
    case wenyi::PlatformEventType::kWindowFocusGained:
      return WY_EVENT_FOCUS_IN;
    case wenyi::PlatformEventType::kWindowFocusLost:
      return WY_EVENT_FOCUS_OUT;
    case wenyi::PlatformEventType::kDpiChanged:
      return WY_EVENT_DPI_CHANGED;
    case wenyi::PlatformEventType::kSystemThemeChanged:
      return WY_EVENT_THEME_CHANGED;
    default:
      return -1;
  }
}

const char* FindValue(const std::string& line, const char* key) {
  const std::string pattern = std::string("\"") + key + "\"";
  const size_t key_pos = line.find(pattern);
  if (key_pos == std::string::npos) {
    return nullptr;
  }
  const size_t colon = line.find(':', key_pos + pattern.size());
  if (colon == std::string::npos) {
    return nullptr;
  }
  size_t value = colon + 1;
  while (value < line.size() && (line[value] == ' ' || line[value] == '\t')) {
    ++value;
  }
  return value < line.size() ? line.c_str() + value : nullptr;
}

bool ParseNumber(const std::string& line, const char* key, double* out) {
  const char* value = FindValue(line, key);
  if (value == nullptr) {
    return false;
  }
  char* end = nullptr;
  const double parsed = std::strtod(value, &end);
  if (end == value) {
    return false;
  }
  *out = parsed;
  return true;
}

bool ParseString(const std::string& line, const char* key, std::string* out) {
  const char* value = FindValue(line, key);
  if (value == nullptr || *value != '"') {
    return false;
  }
  ++value;
  out->clear();
  while (*value != '\0') {
    if (*value == '"') {
      return true;
    }
    if (*value != '\\') {
      out->push_back(*value++);
      continue;
    }
    ++value;
    switch (*value) {
      case '"':
        out->push_back('"');
        break;
      case '\\':
        out->push_back('\\');
        break;
      case 'n':
        out->push_back('\n');
        break;
      case 'r':
        out->push_back('\r');
        break;
      case 't':
        out->push_back('\t');
        break;
      case 'b':
        out->push_back('\b');
        break;
      case 'f':
        out->push_back('\f');
        break;
      default:
        out->push_back(*value);
        break;
    }
    if (*value != '\0') {
      ++value;
    }
  }
  return false;
}

bool ParseStringArray(const std::string& line, const char* key, std::vector<std::string>* out) {
  const char* value = FindValue(line, key);
  if (value == nullptr || out == nullptr) {
    return false;
  }
  while (*value == ' ' || *value == '\t') {
    ++value;
  }
  if (*value != '[') {
    return false;
  }
  ++value;
  out->clear();
  for (;;) {
    while (*value == ' ' || *value == '\t') {
      ++value;
    }
    if (*value == ']') {
      return true;
    }
    if (*value != '"') {
      return false;
    }
    ++value;
    std::string item;
    bool closed = false;
    while (*value != '\0') {
      const char character = *value++;
      if (character == '"') {
        closed = true;
        break;
      }
      if (character != '\\') {
        item.push_back(character);
        continue;
      }
      const char escaped = *value;
      if (escaped == '\0') {
        return false;
      }
      ++value;
      switch (escaped) {
        case '"':
          item.push_back('"');
          break;
        case '\\':
          item.push_back('\\');
          break;
        case 'n':
          item.push_back('\n');
          break;
        case 'r':
          item.push_back('\r');
          break;
        case 't':
          item.push_back('\t');
          break;
        case 'b':
          item.push_back('\b');
          break;
        case 'f':
          item.push_back('\f');
          break;
        default:
          item.push_back(escaped);
          break;
      }
    }
    if (!closed) {
      return false;
    }
    out->push_back(std::move(item));
    while (*value == ' ' || *value == '\t') {
      ++value;
    }
    if (*value == ',') {
      ++value;
      continue;
    }
    if (*value == ']') {
      return true;
    }
    return false;
  }
}

bool FocusRingVisibleFor(const Node& node, const ComponentData* data) {
  if (node.a11y_role == WY_A11Y_ROLE_TEXT_INPUT) {
    return true;
  }
  return data != nullptr && (data->type_id == WY_TYPE_INPUT || data->type_id == WY_TYPE_TEXT_AREA);
}

bool IsFocusedComponentTextEditor(wy_context* ctx, wy_node id, const ComponentData& data) {
  if (ctx == nullptr || id == 0 || ctx->focused != id) {
    return false;
  }
  if (data.type_id != WY_TYPE_INPUT && data.type_id != WY_TYPE_TEXT_AREA &&
      data.type_id != WY_TYPE_TERM) {
    return false;
  }
  const Node* node = FindNode(ctx, id);
  return node != nullptr && node->a11y_role == WY_A11Y_ROLE_TEXT_INPUT;
}

// Copies the focused component's computed caret/IME geometry into the context
// cache. `out_changed` reports whether the cached state moved or changed owner.
bool UpdateFocusedComponentImeState(wy_context* ctx, wy_node id, const ComponentData& data,
                                    bool* out_changed) {
  if (out_changed != nullptr) {
    *out_changed = false;
  }
  if (!IsFocusedComponentTextEditor(ctx, id, data)) {
    return false;
  }
  const wy_rect area = data.ime_area;
  // The public/platform contract expresses the caret cursor as an offset from
  // the reported area origin, matching an already clamped/scrolled text box.
  const float caret_x = data.caret_rect.x - area.x;
  const float font_size =
      std::isfinite(data.ime_font_size) && data.ime_font_size > 0.0f ? data.ime_font_size : 0.0f;
  if (!Finite(area.x) || !Finite(area.y) || !Finite(area.w) || !Finite(area.h) ||
      !Finite(caret_x) || area.w < 0.0f || area.h < 0.0f) {
    return false;
  }
  const bool changed = !ctx->ime_area_valid || ctx->ime_area_component != id ||
                       ctx->ime_area.x != area.x || ctx->ime_area.y != area.y ||
                       ctx->ime_area.w != area.w || ctx->ime_area.h != area.h ||
                       ctx->ime_caret_x != caret_x || ctx->ime_font_size != font_size;
  ctx->ime_area = area;
  ctx->ime_caret_x = caret_x;
  ctx->ime_area_valid = true;
  ctx->ime_area_component = id;
  ctx->ime_font_size = font_size;
  if (out_changed != nullptr) {
    *out_changed = changed;
  }
  return true;
}

void SetFocusWithVisibility(wy_context* ctx, wy_node next, bool pointer_origin) {
  if (ctx == nullptr) {
    return;
  }
  Node* upcoming = FindNode(ctx, next);
  ComponentData* upcoming_data = DataFor(ctx, next);
  const bool next_visible =
      !pointer_origin || (upcoming != nullptr && FocusRingVisibleFor(*upcoming, upcoming_data));
  if (ctx->focused == next) {
    if (next != 0) {
      if (upcoming != nullptr) {
        upcoming->focused = true;
      }
      if (upcoming_data != nullptr && upcoming_data->focus_visible != next_visible) {
        upcoming_data->focus_visible = next_visible;
        ApplyStateStyle(ctx, next, *upcoming_data);
        wy_value payload = wy_value_bool(1);
        wenyi::DispatchComponentEvent(
            ctx, next, WY_EVENT_FOCUS_CHANGED, &payload, nullptr, nullptr, 0, 0,
            next_visible ? static_cast<uint32_t>(WY_COMPONENT_EVENT_FLAG_FOCUS_VISIBLE) : 0u);
      }
    }
    return;
  }
  const Node* previous = FindNode(ctx, ctx->focused);
  const bool previous_text = previous != nullptr && previous->a11y_role == WY_A11Y_ROLE_TEXT_INPUT;
  const bool next_text = upcoming != nullptr && upcoming->a11y_role == WY_A11Y_ROLE_TEXT_INPUT;
  if (previous_text) {
    SetPlatformTextInputFocus(ctx, false);
    // Automatic component IME state dies with component focus; an explicit
    // wy_context_set_ime_area() owner (raw/custom input) keeps its cache.
    if (ctx->ime_area_component != 0 && ctx->ime_area_component == ctx->focused) {
      ctx->ime_area = {};
      ctx->ime_caret_x = 0.0f;
      ctx->ime_area_valid = false;
      ctx->ime_area_component = 0;
      ctx->ime_font_size = 0.0f;
    }
  }
  if (ctx->focused != 0) {
    const wy_node previous_focus = ctx->focused;
    Node* node = FindNode(ctx, previous_focus);
    if (node != nullptr) {
      node->focused = false;
    }
    ComponentData* previous_data = DataFor(ctx, previous_focus);
    if (previous_data != nullptr) {
      previous_data->focus_visible = false;
      ApplyStateStyle(ctx, previous_focus, *previous_data);
    }
    DebugEvent out;
    out.type = WY_EVENT_FOCUS_OUT;
    out.target = previous_focus;
    Dispatch(ctx, out);
    wy_value payload = wy_value_bool(0);
    wenyi::DispatchComponentEvent(ctx, previous_focus, WY_EVENT_FOCUS_CHANGED, &payload, nullptr,
                                  nullptr, 0, 0, 0u);
  }
  ctx->focused = next;
  if (next != 0) {
    if (upcoming != nullptr) {
      upcoming->focused = true;
    }
    if (upcoming_data != nullptr) {
      upcoming_data->focus_visible = next_visible;
      ApplyStateStyle(ctx, next, *upcoming_data);
    }
    if (next_text) {
      if (upcoming_data != nullptr) {
        upcoming_data->text_reveal_caret = true;
        upcoming_data->caret_blink_visible = true;
        upcoming_data->caret_blink_elapsed = 0.0;
      }
      SetPlatformTextInputFocus(ctx, true);
    }
    DebugEvent in;
    in.type = WY_EVENT_FOCUS_IN;
    in.target = next;
    Dispatch(ctx, in);
    wy_value payload = wy_value_bool(1);
    wenyi::DispatchComponentEvent(
        ctx, next, WY_EVENT_FOCUS_CHANGED, &payload, nullptr, nullptr, 0, 0,
        next_visible ? static_cast<uint32_t>(WY_COMPONENT_EVENT_FLAG_FOCUS_VISIBLE) : 0u);
  }
}

}  // namespace

void PublishComponentImeMetrics(wy_context* ctx, wy_node id, const ComponentData& data) {
  if (ctx == nullptr) {
    return;
  }
  bool changed = false;
  if (!UpdateFocusedComponentImeState(ctx, id, data, &changed)) {
    return;
  }
  if (!changed && ctx->ime_applied_scale_epoch == ctx->scale_epoch) {
    return;
  }
  if (!ctx->text_input_running) {
    return;
  }
  ApplyPlatformImeArea(ctx);
}

namespace {

float ImeWindowScaleX(const wy_context& ctx) {
  if (ctx.pixel_width > 0 && ctx.pixel_height > 0 && ctx.window_logical_width > 0 &&
      ctx.window_logical_height > 0) {
    return static_cast<float>(ctx.window_logical_width) / static_cast<float>(ctx.pixel_width);
  }
  return 1.0f;
}

float ImeWindowScaleY(const wy_context& ctx) {
  if (ctx.pixel_width > 0 && ctx.pixel_height > 0 && ctx.window_logical_width > 0 &&
      ctx.window_logical_height > 0) {
    return static_cast<float>(ctx.window_logical_height) / static_cast<float>(ctx.pixel_height);
  }
  return 1.0f;
}

float MapImeFontSizeToWindow(const wy_context& ctx, float font_size) {
  if (!std::isfinite(font_size) || font_size <= 0.0f) {
    return 0.0f;
  }
  const float scene_scale = ctx.render_scale > 0.0f ? ctx.render_scale : 1.0f;
  if (ctx.window_pixel_coordinates) {
    return font_size * scene_scale;
  }
  return font_size * scene_scale * ImeWindowScaleY(ctx);
}

}  // namespace

PlatformImeRect MapImeRectToWindow(const wy_context& ctx, wy_rect rect) {
  const float scene_scale = ctx.render_scale > 0.0f ? ctx.render_scale : 1.0f;
  if (ctx.window_pixel_coordinates) {
    // SDL3 on Windows expects native pixel areas; the combined render scale
    // already maps layout units to physical pixels.
    PlatformImeRect area;
    area.x = rect.x * scene_scale + ctx.content_offset_x;
    area.y = rect.y * scene_scale + ctx.content_offset_y;
    area.width = rect.w * scene_scale;
    area.height = rect.h * scene_scale;
    return area;
  }
  const float window_scale_x = ImeWindowScaleX(ctx);
  const float window_scale_y = ImeWindowScaleY(ctx);
  PlatformImeRect area;
  area.x = (rect.x * scene_scale + ctx.content_offset_x) * window_scale_x;
  area.y = (rect.y * scene_scale + ctx.content_offset_y) * window_scale_y;
  area.width = rect.w * scene_scale * window_scale_x;
  area.height = rect.h * scene_scale * window_scale_y;
  return area;
}

int32_t MapImeCaretToWindow(const wy_context& ctx, float caret_x) {
  const float scene_scale = ctx.render_scale > 0.0f ? ctx.render_scale : 1.0f;
  if (ctx.window_pixel_coordinates) {
    return static_cast<int32_t>(std::lround(caret_x * scene_scale));
  }
  float window_scale_x = 1.0f;
  if (ctx.pixel_width > 0 && ctx.window_logical_width > 0) {
    window_scale_x =
        static_cast<float>(ctx.window_logical_width) / static_cast<float>(ctx.pixel_width);
  }
  return static_cast<int32_t>(std::lround(caret_x * scene_scale * window_scale_x));
}

bool FocusedTextInputSecure(const wy_context* ctx) {
  if (ctx == nullptr) {
    return false;
  }
  const Node* node = FindNode(ctx, ctx->focused);
  if (node == nullptr || node->a11y_role != WY_A11Y_ROLE_TEXT_INPUT) {
    return false;
  }
  if ((node->a11y_flags & WY_A11Y_SECURE) != 0) {
    return true;
  }
  return node->a11y_input_scope == WY_INPUT_SCOPE_PASSWORD ||
         node->a11y_input_scope == WY_INPUT_SCOPE_PASSWORD_VISIBLE ||
         node->a11y_input_scope == WY_INPUT_SCOPE_PIN;
}

void ApplyPlatformImeArea(wy_context* ctx) {
  if (ctx == nullptr || ctx->platform == nullptr || ctx->native_window == nullptr ||
      !ctx->ime_area_valid) {
    return;
  }
  PlatformImeRect area = MapImeRectToWindow(*ctx, ctx->ime_area);
  area.font_size = MapImeFontSizeToWindow(*ctx, ctx->ime_font_size);
  const int32_t caret = MapImeCaretToWindow(*ctx, ctx->ime_caret_x);
  ctx->platform->set_text_input_area(ctx->native_window, area, caret);
  ctx->ime_applied_scale_epoch = ctx->scale_epoch;
}

void SetPlatformTextInputFocus(wy_context* ctx, bool focused) {
  if (ctx == nullptr) {
    return;
  }
  if (!focused) {
    if (!ctx->text_input_running) {
      return;
    }
    if (ctx->platform != nullptr && ctx->native_window != nullptr) {
      ctx->platform->stop_text_input(ctx->native_window);
    }
    ctx->text_input_running = false;
    const Node* node = FindNode(ctx, ctx->focused);
    if (node == nullptr || node->a11y_role != WY_A11Y_ROLE_TEXT_INPUT ||
        FocusedTextInputSecure(ctx)) {
      return;
    }
    // Clear transient composition/candidate state in the widget and app. The
    // empty editing event carries no preedit and the empty candidate event has
    // count 0 / selected -1; both are recorded so replay sees the transition.
    DebugEvent editing;
    editing.type = WY_EVENT_TEXT_EDITING;
    editing.target = ctx->focused;
    editing.composition_start = 0;
    editing.composition_end = 0;
    RecordAndDispatch(ctx, editing);
    DebugEvent candidates;
    candidates.type = WY_EVENT_TEXT_CANDIDATES;
    candidates.target = ctx->focused;
    candidates.candidate_count = 0;
    candidates.selected_candidate = -1;
    RecordAndDispatch(ctx, candidates);
    return;
  }
  // Refresh the focused component's metrics before starting text input or
  // reapplying the cached area so the first platform placement is current.
  Node* focused_node = FindNode(ctx, ctx->focused);
  ComponentData* focused_data = DataFor(ctx, ctx->focused);
  if (focused_node != nullptr && focused_data != nullptr &&
      IsFocusedComponentTextEditor(ctx, focused_node->id, *focused_data)) {
    UpdateInputCaretMetrics(ctx, *focused_node, *focused_data);
    UpdateFocusedComponentImeState(ctx, focused_node->id, *focused_data, nullptr);
  }
  if (ctx->platform == nullptr || ctx->native_window == nullptr) {
    return;
  }
  if (ctx->text_input_running) {
    ApplyPlatformImeArea(ctx);
    return;
  }
  const Node* node = FindNode(ctx, ctx->focused);
  if (node == nullptr || node->a11y_role != WY_A11Y_ROLE_TEXT_INPUT) {
    return;
  }
  const bool secure = FocusedTextInputSecure(ctx);
  ctx->text_input_running =
      ctx->platform->start_text_input(ctx->native_window, node->a11y_input_scope, secure);
  if (ctx->text_input_running) {
    ApplyPlatformImeArea(ctx);
  }
}

void EnsurePlatformTextInputFocus(wy_context* ctx) {
  if (ctx == nullptr || ctx->platform == nullptr || ctx->native_window == nullptr) {
    return;
  }
  Node* focused_node = FindNode(ctx, ctx->focused);
  ComponentData* focused_data = DataFor(ctx, ctx->focused);
  if (focused_node == nullptr || focused_data == nullptr ||
      !IsFocusedComponentTextEditor(ctx, focused_node->id, *focused_data)) {
    return;
  }
  UpdateInputCaretMetrics(ctx, *focused_node, *focused_data);
  UpdateFocusedComponentImeState(ctx, focused_node->id, *focused_data, nullptr);
  const bool secure = FocusedTextInputSecure(ctx);
  // SDL only redisplays a hidden soft keyboard when StartTextInput is called
  // again; its screen-keyboard flag can be clear while logical text input is
  // still marked active after a system Back/gesture dismissal.
  ctx->text_input_running =
      ctx->platform->start_text_input(ctx->native_window, focused_node->a11y_input_scope, secure);
  if (ctx->text_input_running) {
    ApplyPlatformImeArea(ctx);
  }
}

void ClearPointerHover(wy_context* ctx) {
  if (ctx == nullptr || ctx->hover_node == 0) {
    return;
  }
  DebugEvent leave;
  leave.type = WY_EVENT_POINTER_LEAVE;
  leave.target = ctx->hover_node;
  leave.x = ctx->pointer_x;
  leave.y = ctx->pointer_y;
  leave.pointer_id = ctx->pointer_id;
  leave.pointer_type = ctx->pointer_type;
  ctx->hover_node = 0;
  RecordAndDispatch(ctx, leave, 0);
  ApplyHoverCursor(ctx);
}

void RefreshHoverCursor(wy_context* ctx) {
  if (ctx != nullptr) {
    ApplyHoverCursor(ctx);
  }
}

void FocusNodeWithModality(wy_context* ctx, wy_node id, bool pointer_origin) {
  if (ctx == nullptr) {
    return;
  }
  if (id != 0 && !wenyi::PresenceNodeInteractive(ctx, id)) {
    return;
  }
  const wy_node trapping_layer = wenyi::TopTrappingOverlayLayer(ctx);
  if (trapping_layer != 0 && id != 0 && id != trapping_layer &&
      !IsDescendant(ctx, trapping_layer, id)) {
    return;
  }
  Node* previous = FindNode(ctx, ctx->focused);
  Node* next = FindNode(ctx, id);
  SetFocusWithVisibility(ctx, id, pointer_origin);
  if (previous != nullptr) {
    MarkNodeDirty(ctx, previous);
  }
  if (next != nullptr) {
    MarkNodeDirty(ctx, next);
  }
  ctx->dirty = true;
  A11yNotifyFocus(ctx, id);
  wenyi::OverlayNotifyFocusChanged(ctx, id);
  wenyi::CompositeHandleFocusChanged(ctx, id);
}

void FocusNode(wy_context* ctx, wy_node id) { FocusNodeWithModality(ctx, id, false); }

void FocusNodeFromPointer(wy_context* ctx, wy_node id) { FocusNodeWithModality(ctx, id, true); }

int32_t DispatchPlatformEvent(wy_context* ctx, const PlatformEvent& platform_event) {
  if (ctx == nullptr) {
    return -1;
  }
  bool theme_changed = false;
  switch (platform_event.type) {
    case PlatformEventType::kWindowFocusLost:
    case PlatformEventType::kWindowMinimized:
    case PlatformEventType::kWindowCloseRequested:
    case PlatformEventType::kQuit:
      ClearPointerHover(ctx);
      SetPlatformTextInputFocus(ctx, false);
      break;
    case PlatformEventType::kWindowFocusGained:
    case PlatformEventType::kWindowRestored:
      SetPlatformTextInputFocus(ctx, true);
      break;
    case PlatformEventType::kSystemThemeChanged:
      theme_changed = RefreshSystemTheme(ctx);
      ctx->dirty = true;
      ctx->frame_requested = true;
      break;
    default:
      break;
  }
  (void)theme_changed;
  const int32_t type = EventTypeForPlatform(platform_event.type);
  if (type < 0) {
    return type;
  }
  if ((type == WY_EVENT_TEXT_EDITING || type == WY_EVENT_TEXT_CANDIDATES) &&
      FocusedTextInputSecure(ctx)) {
    return type;
  }
  PlatformEvent mapped = platform_event;
  MapPlatformWindowCoordinates(ctx, &mapped);
  DebugEvent event;
  event.type = type;
  event.x = mapped.x;
  event.y = mapped.y;
  event.dx = mapped.dx;
  event.dy = mapped.dy;
  event.button = mapped.button;
  event.key = mapped.key;
  event.modifiers = mapped.modifiers;
  event.repeat = mapped.repeat;
  event.pointer_id = mapped.pointer_id;
  event.pointer_type = static_cast<int32_t>(mapped.pointer_type);
  event.pressure = mapped.pressure;
  event.gesture = static_cast<int32_t>(mapped.gesture);
  event.gesture_scale = mapped.gesture_scale;
  event.selection_start = mapped.selection_start;
  event.selection_end = mapped.selection_end;
  event.composition_start = mapped.selection_start;
  event.composition_end = mapped.selection_end;
  event.candidate_count = mapped.candidate_count;
  event.selected_candidate = mapped.selected_candidate;
  event.candidate_items = mapped.candidates;
  event.paths = mapped.paths;
  event.text = mapped.text;
  event.timestamp = static_cast<double>(mapped.timestamp_ns) / 1000000000.0;

  const bool pointer_position_event = type == WY_EVENT_POINTER_DOWN ||
                                      type == WY_EVENT_POINTER_UP ||
                                      type == WY_EVENT_POINTER_MOVE || type == WY_EVENT_WHEEL;
  bool overlay_consumed = false;
  bool overlay_key_blocked = false;
  if (pointer_position_event) {
    const wy_node hit = HitTest(ctx, wenyi::SceneRoot(ctx), event.x, event.y);
    ctx->pointer_id = event.pointer_id;
    ctx->pointer_type = event.pointer_type;
    event.target = hit;
    const wy_node hover_hit = wenyi::OverlayFilterHoverTarget(ctx, hit);
    overlay_consumed = wenyi::OverlayConsumePointerEvent(ctx, event);
    if (!overlay_consumed && type != WY_EVENT_WHEEL) {
      DispatchHoverTransition(ctx, hover_hit, event.x, event.y);
    }
    if (!overlay_consumed && type == WY_EVENT_POINTER_DOWN) {
      wenyi::FocusPointerTarget(ctx, hit);
    }
  } else if (type == WY_EVENT_POINTER_ENTER) {
    ctx->pointer_id = event.pointer_id;
    ctx->pointer_type = event.pointer_type;
    const wy_node enter_hit =
        wenyi::OverlayFilterHoverTarget(ctx, HitTest(ctx, wenyi::SceneRoot(ctx), event.x, event.y));
    DispatchHoverTransition(ctx, enter_hit, event.x, event.y);
    // The hover transition already emitted the app-level enter event.
    return type;
  } else if (type == WY_EVENT_POINTER_LEAVE) {
    ClearPointerHover(ctx);
    return type;
  } else if (type == WY_EVENT_POINTER_CANCEL) {
    ctx->pointer_id = event.pointer_id;
    ctx->pointer_type = event.pointer_type;
    event.target = ctx->hover_node != 0 ? ctx->hover_node : ctx->focused;
    overlay_consumed = wenyi::OverlayConsumePointerEvent(ctx, event);
  } else if (type == WY_EVENT_GESTURE) {
    event.target = ctx->hover_node != 0 ? ctx->hover_node : ctx->focused;
  } else if (type == WY_EVENT_FILE_DROP || type == WY_EVENT_DRAG_ENTER ||
             type == WY_EVENT_DRAG_OVER || type == WY_EVENT_DRAG_LEAVE) {
    const wy_node hit = HitTest(ctx, wenyi::SceneRoot(ctx), event.x, event.y);
    event.target = hit != 0 ? hit : wenyi::SceneRoot(ctx);
    overlay_consumed = wenyi::OverlayBlocksTarget(ctx, hit);
    ctx->pointer_x = event.x;
    ctx->pointer_y = event.y;
  } else if (type == WY_EVENT_KEY_DOWN || type == WY_EVENT_KEY_UP) {
    event.target = ctx->focused;
    overlay_key_blocked = ctx->focused != 0 && wenyi::OverlayBlocksTarget(ctx, ctx->focused);
  } else if (type == WY_EVENT_TEXT_INPUT || type == WY_EVENT_TEXT_EDITING ||
             type == WY_EVENT_TEXT_CANDIDATES) {
    event.target = ctx->focused;
    overlay_consumed = ctx->focused != 0 && wenyi::OverlayBlocksTarget(ctx, ctx->focused);
  } else if (type == WY_EVENT_THEME_CHANGED) {
    event.target = wenyi::SceneRoot(ctx);
  } else if (type != WY_EVENT_CLOSE && type != WY_EVENT_RESIZE && type != WY_EVENT_DPI_CHANGED) {
    event.target = ctx->focused;
  }
  try {
    ctx->events.push_back(event);
  } catch (...) {
    SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to record platform event");
    return type;
  }
  bool stopped = false;
  if (!overlay_consumed) {
    if (overlay_key_blocked) {
      if (event.type == WY_EVENT_KEY_DOWN) {
        // Do not dispatch raw/background widgets on stale focus, but keep
        // overlay-level Escape/ContextMenu/Tab routing active.
        wenyi::UpdateComponentInteractionState(ctx, event, true);
        ApplyDefaultKeyAction(ctx, event, false);
      }
    } else {
      stopped = Dispatch(ctx, event);
      ApplyDefaultKeyAction(ctx, event, stopped);
    }
  }
  DebugAfterEvent(ctx, event.type, event.target);
  if (!overlay_consumed && type == WY_EVENT_WHEEL && ctx->hover_node != 0) {
    // Wheel scrolling moves content under a stationary pointer. Re-hit-test at
    // the pointer position after dispatch so hover follows the visible target
    // instead of staying attached to the node that scrolled away. If no hover
    // has been established yet (for example a synthetic wheel-only test), do
    // not fabricate a pointer-enter transition.
    const wy_node hover_hit =
        wenyi::OverlayFilterHoverTarget(ctx, HitTest(ctx, wenyi::SceneRoot(ctx), event.x, event.y));
    DispatchHoverTransition(ctx, hover_hit, event.x, event.y);
  }
  if (type == WY_EVENT_POINTER_CANCEL) {
    ClearPointerHover(ctx);
  }
  return type;
}

void InjectDropEvent(wy_context* ctx, const std::vector<std::string>& paths,
                     const std::string& text, float x, float y) {
  DebugEvent event;
  event.type = WY_EVENT_FILE_DROP;
  event.x = x;
  event.y = y;
  event.paths = paths;
  event.text = text;
  const wy_node hit = HitTest(ctx, wenyi::SceneRoot(ctx), x, y);
  event.target = hit != 0 ? hit : wenyi::SceneRoot(ctx);
  ctx->pointer_x = x;
  ctx->pointer_y = y;
  RecordAndDispatch(ctx, event);
}

void InjectDragEvent(wy_context* ctx, int32_t type, float x, float y) {
  DebugEvent event;
  event.type = type;
  event.x = x;
  event.y = y;
  const wy_node hit = HitTest(ctx, wenyi::SceneRoot(ctx), x, y);
  event.target = hit != 0 ? hit : wenyi::SceneRoot(ctx);
  ctx->pointer_x = x;
  ctx->pointer_y = y;
  RecordAndDispatch(ctx, event);
}

wy_status DebugApplyInput(wy_context* ctx, const DebugInput& input) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  try {
    switch (input.kind) {
      case DebugInputKind::kPointer: {
        DebugEvent event;
        event.type = input.event_type;
        event.x = input.x;
        event.y = input.y;
        event.button = static_cast<int32_t>(input.button);
        event.pointer_type = input.pointer_type;
        event.pointer_id = input.pointer_id;
        event.pressure = input.pressure;
        ctx->pointer_id = event.pointer_id;
        ctx->pointer_type = event.pointer_type;
        const wy_node hit = HitTest(ctx, wenyi::SceneRoot(ctx), input.x, input.y);
        bool overlay_consumed = false;
        if (input.event_type == WY_EVENT_POINTER_ENTER) {
          const wy_node enter_hit = wenyi::OverlayFilterHoverTarget(ctx, hit);
          ctx->hover_node = enter_hit;
          ctx->pointer_x = input.x;
          ctx->pointer_y = input.y;
          event.target = enter_hit;
          overlay_consumed = enter_hit == 0;
          RefreshHoverCursor(ctx);
        } else if (input.event_type == WY_EVENT_POINTER_LEAVE) {
          event.target = ctx->hover_node != 0 ? ctx->hover_node : hit;
          ctx->hover_node = 0;
          ctx->pointer_x = input.x;
          ctx->pointer_y = input.y;
          RefreshHoverCursor(ctx);
        } else if (input.event_type == WY_EVENT_POINTER_CANCEL) {
          event.target = ctx->hover_node != 0 ? ctx->hover_node : hit;
          overlay_consumed = wenyi::OverlayConsumePointerEvent(ctx, event);
        } else {
          event.target = hit;
          const wy_node hover_hit = wenyi::OverlayFilterHoverTarget(ctx, hit);
          overlay_consumed = wenyi::OverlayConsumePointerEvent(ctx, event);
          if (!overlay_consumed) {
            DispatchHoverTransition(ctx, hover_hit, input.x, input.y);
            if (input.event_type == WY_EVENT_POINTER_DOWN) {
              wenyi::FocusPointerTarget(ctx, hit);
            }
          }
        }
        ctx->events.push_back(event);
        if (!overlay_consumed) {
          Dispatch(ctx, event);
        }
        if (input.event_type == WY_EVENT_POINTER_CANCEL) {
          ClearPointerHover(ctx);
        }
        DebugAfterEvent(ctx, event.type, event.target);
        return WY_OK;
      }
      case DebugInputKind::kKey: {
        DebugEvent event;
        event.type = input.event_type;
        event.target = ctx->focused;
        event.key = input.key;
        event.modifiers = input.modifiers;
        const bool overlay_key_blocked =
            ctx->focused != 0 && wenyi::OverlayBlocksTarget(ctx, ctx->focused);
        ctx->events.push_back(event);
        if (overlay_key_blocked) {
          if (event.type == WY_EVENT_KEY_DOWN) {
            wenyi::UpdateComponentInteractionState(ctx, event, true);
            ApplyDefaultKeyAction(ctx, event, false);
          }
        } else {
          const bool stopped = Dispatch(ctx, event);
          ApplyDefaultKeyAction(ctx, event, stopped);
        }
        DebugAfterEvent(ctx, event.type, event.target);
        return WY_OK;
      }
      case DebugInputKind::kText: {
        DebugEvent event;
        event.type = WY_EVENT_TEXT_INPUT;
        event.target = ctx->focused;
        event.text = input.text;
        ctx->events.push_back(event);
        if (!(ctx->focused != 0 && wenyi::OverlayBlocksTarget(ctx, ctx->focused))) {
          Dispatch(ctx, event);
        }
        DebugAfterEvent(ctx, event.type, event.target);
        return WY_OK;
      }
      case DebugInputKind::kTextEditing: {
        if (FocusedTextInputSecure(ctx)) {
          return WY_OK;
        }
        const int32_t max_offset = static_cast<int32_t>(input.text.size());
        DebugEvent event;
        event.type = WY_EVENT_TEXT_EDITING;
        event.target = ctx->focused;
        event.selection_start = std::clamp(input.selection_start, 0, max_offset);
        event.selection_end = std::clamp(input.selection_end, 0, max_offset);
        event.composition_start = std::clamp(input.composition_start, 0, max_offset);
        event.composition_end = std::clamp(input.composition_end, 0, max_offset);
        event.text = input.text;
        ctx->events.push_back(event);
        if (!(ctx->focused != 0 && wenyi::OverlayBlocksTarget(ctx, ctx->focused))) {
          Dispatch(ctx, event);
        }
        DebugAfterEvent(ctx, event.type, event.target);
        return WY_OK;
      }
      case DebugInputKind::kTextCandidates: {
        if (FocusedTextInputSecure(ctx)) {
          return WY_OK;
        }
        DebugEvent event;
        event.type = WY_EVENT_TEXT_CANDIDATES;
        event.target = ctx->focused;
        event.candidate_count = static_cast<int32_t>(input.candidates.size());
        event.selected_candidate =
            input.candidates.empty()
                ? -1
                : std::clamp(input.selected_candidate, -1, event.candidate_count - 1);
        event.candidate_items = input.candidates;
        if (event.selected_candidate >= 0) {
          event.text = event.candidate_items[static_cast<size_t>(event.selected_candidate)];
        }
        ctx->events.push_back(event);
        if (!(ctx->focused != 0 && wenyi::OverlayBlocksTarget(ctx, ctx->focused))) {
          Dispatch(ctx, event);
        }
        DebugAfterEvent(ctx, event.type, event.target);
        return WY_OK;
      }
      case DebugInputKind::kFileDrop:
        InjectDropEvent(ctx, input.paths, input.text, input.x, input.y);
        DebugAfterEvent(ctx, WY_EVENT_FILE_DROP, 0);
        return WY_OK;
      case DebugInputKind::kDrag:
        InjectDragEvent(ctx, input.event_type, input.x, input.y);
        DebugAfterEvent(ctx, input.event_type, 0);
        return WY_OK;
      case DebugInputKind::kWheel: {
        DebugEvent event;
        event.type = WY_EVENT_WHEEL;
        event.target = HitTest(ctx, wenyi::SceneRoot(ctx), input.x, input.y);
        event.x = input.x;
        event.y = input.y;
        event.dx = input.dx;
        event.dy = input.dy;
        event.modifiers = input.modifiers;
        const bool overlay_consumed = wenyi::OverlayConsumePointerEvent(ctx, event);
        ctx->events.push_back(event);
        if (!overlay_consumed) {
          Dispatch(ctx, event);
        }
        DebugAfterEvent(ctx, event.type, event.target);
        // Deterministic wheel injection follows the same post-scroll hover
        // rule as platform wheel events when a hovered target already exists.
        if (!overlay_consumed && ctx->hover_node != 0) {
          const wy_node hover_hit = wenyi::OverlayFilterHoverTarget(
              ctx, HitTest(ctx, wenyi::SceneRoot(ctx), input.x, input.y));
          DispatchHoverTransition(ctx, hover_hit, input.x, input.y);
        }
        return WY_OK;
      }
    }
  } catch (...) {
    SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to apply injected input");
    return WY_ERR_OUT_OF_MEMORY;
  }
  return WY_ERR_INVALID_ARGUMENT;
}

}  // namespace wenyi

extern "C" {

wy_status wy_node_on_event(wy_context* ctx, wy_node node_id, uint32_t event_mask, wy_event_fn fn,
                           void* user) {
  if (fn == nullptr || event_mask == 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wenyi::Node* node = wenyi::FindNode(ctx, node_id);
  if (node == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  try {
    node->Extras().event_hooks.push_back(wenyi::EventHook{event_mask, fn, user});
  } catch (...) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to register event callback");
    return WY_ERR_OUT_OF_MEMORY;
  }
  return WY_OK;
}

wy_status wy_context_inject_pointer_ex(wy_context* ctx, int32_t event_type, float x, float y,
                                       uint32_t button, int32_t pointer_type, int32_t pointer_id,
                                       float pressure) {
  const bool pointer_event =
      event_type == WY_EVENT_POINTER_DOWN || event_type == WY_EVENT_POINTER_UP ||
      event_type == WY_EVENT_POINTER_MOVE || event_type == WY_EVENT_POINTER_ENTER ||
      event_type == WY_EVENT_POINTER_LEAVE || event_type == WY_EVENT_POINTER_CANCEL;
  const bool valid_pointer_type =
      pointer_type == WY_POINTER_TYPE_UNKNOWN || pointer_type == WY_POINTER_TYPE_MOUSE ||
      pointer_type == WY_POINTER_TYPE_TOUCH || pointer_type == WY_POINTER_TYPE_PEN;
  if (ctx == nullptr || !pointer_event || !wenyi::Finite(x) || !wenyi::Finite(y) ||
      !wenyi::Finite(pressure) || pressure < 0.0f || pressure > 1.0f || pointer_id < 0 ||
      !valid_pointer_type) {
    if (ctx != nullptr) {
      wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "pointer injection parameters are invalid");
    }
    return WY_ERR_INVALID_ARGUMENT;
  }
  wenyi::DebugInput input;
  input.kind = wenyi::DebugInputKind::kPointer;
  input.event_type = event_type;
  input.x = x;
  input.y = y;
  input.button = button;
  input.pointer_type = pointer_type;
  input.pointer_id = pointer_id;
  input.pressure = pressure;
  return wenyi::DebugSubmitInput(ctx, std::move(input));
}

wy_status wy_context_inject_pointer(wy_context* ctx, int32_t event_type, float x, float y,
                                    uint32_t button) {
  return wy_context_inject_pointer_ex(ctx, event_type, x, y, button, WY_POINTER_TYPE_MOUSE, 0,
                                      0.0f);
}

wy_status wy_context_inject_key(wy_context* ctx, int32_t event_type, int32_t key,
                                uint32_t modifiers) {
  if (ctx == nullptr || (event_type != WY_EVENT_KEY_DOWN && event_type != WY_EVENT_KEY_UP)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wenyi::DebugInput input;
  input.kind = wenyi::DebugInputKind::kKey;
  input.event_type = event_type;
  input.key = key;
  input.modifiers = modifiers;
  return wenyi::DebugSubmitInput(ctx, std::move(input));
}

wy_status wy_context_inject_text(wy_context* ctx, const char* utf8, uint32_t len) {
  if (ctx == nullptr || (utf8 == nullptr && len != 0) || len > (1u << 24)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wenyi::DebugInput input;
  input.kind = wenyi::DebugInputKind::kText;
  try {
    input.text.assign(utf8 == nullptr ? "" : utf8, len);
  } catch (...) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy text event");
    return WY_ERR_OUT_OF_MEMORY;
  }
  return wenyi::DebugSubmitInput(ctx, std::move(input));
}

wy_status wy_context_inject_text_editing(wy_context* ctx, const char* utf8, uint32_t len,
                                         int32_t selection_start, int32_t selection_end,
                                         int32_t composition_start, int32_t composition_end) {
  if (ctx == nullptr || (utf8 == nullptr && len != 0) || len > (1u << 24)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (wenyi::FocusedTextInputSecure(ctx)) {
    return WY_OK;
  }
  wenyi::DebugInput input;
  input.kind = wenyi::DebugInputKind::kTextEditing;
  input.selection_start = selection_start;
  input.selection_end = selection_end;
  input.composition_start = composition_start;
  input.composition_end = composition_end;
  try {
    input.text.assign(utf8 == nullptr ? "" : utf8, len);
  } catch (...) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy text editing event");
    return WY_ERR_OUT_OF_MEMORY;
  }
  return wenyi::DebugSubmitInput(ctx, std::move(input));
}

wy_status wy_context_inject_text_candidates(wy_context* ctx, const char* const* candidates,
                                            uint32_t candidate_count, int32_t selected_candidate) {
  if (ctx == nullptr || (candidates == nullptr && candidate_count != 0) ||
      candidate_count > wenyi::kMaxImeCandidates) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (wenyi::FocusedTextInputSecure(ctx)) {
    return WY_OK;
  }
  wenyi::DebugInput input;
  input.kind = wenyi::DebugInputKind::kTextCandidates;
  input.selected_candidate = candidate_count == 0 ? -1 : selected_candidate;
  size_t total_bytes = 0;
  try {
    input.candidates.reserve(candidate_count);
    for (uint32_t index = 0; index < candidate_count; ++index) {
      const char* item = candidates[index] == nullptr ? "" : candidates[index];
      const size_t length = wenyi::BoundedCStringLength(item);
      if (length > wenyi::kMaxPublicStringBytes ||
          total_bytes + length > wenyi::kMaxPublicStringBytes) {
        wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "IME candidate list is too large");
        return WY_ERR_INVALID_ARGUMENT;
      }
      total_bytes += length;
      input.candidates.emplace_back(item, length);
    }
  } catch (...) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy IME candidate list");
    return WY_ERR_OUT_OF_MEMORY;
  }
  return wenyi::DebugSubmitInput(ctx, std::move(input));
}

wy_status wy_context_inject_file_drop(wy_context* ctx, const char* const* paths,
                                      uint32_t path_count, const char* utf8, uint32_t utf8_len,
                                      float x, float y) {
  if (ctx == nullptr || (paths == nullptr && path_count != 0) ||
      path_count > wenyi::kMaxPlatformDialogPaths || (utf8 == nullptr && utf8_len != 0) ||
      !wenyi::Finite(x) || !wenyi::Finite(y) || (path_count == 0 && utf8_len == 0)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (path_count != 0 && utf8_len != 0) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "a drop carries either paths or text, not both");
    return WY_ERR_INVALID_ARGUMENT;
  }
  wenyi::DebugInput input;
  input.kind = wenyi::DebugInputKind::kFileDrop;
  input.x = x;
  input.y = y;
  size_t total = 0;
  try {
    if (path_count != 0) {
      input.paths.reserve(path_count);
      for (uint32_t index = 0; index < path_count; ++index) {
        const char* path = paths[index] != nullptr ? paths[index] : "";
        const size_t length = wenyi::BoundedCStringLength(path);
        if (length > wenyi::kMaxPublicStringBytes ||
            total + length > wenyi::kMaxPublicStringBytes) {
          wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "dropped path payload is too large");
          return WY_ERR_INVALID_ARGUMENT;
        }
        total += length;
        input.paths.emplace_back(path, length);
      }
    } else {
      input.text.assign(utf8, utf8_len);
    }
  } catch (...) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy dropped payload");
    return WY_ERR_OUT_OF_MEMORY;
  }
  return wenyi::DebugSubmitInput(ctx, std::move(input));
}

wy_status wy_context_set_ime_area(wy_context* ctx, wy_rect rect, float caret_x) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (!wenyi::Finite(rect.x) || !wenyi::Finite(rect.y) || !wenyi::Finite(rect.w) ||
      !wenyi::Finite(rect.h) || !wenyi::Finite(caret_x) || rect.w < 0.0f || rect.h < 0.0f) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "IME area rectangle is invalid");
    return WY_ERR_INVALID_ARGUMENT;
  }
  ctx->ime_area = rect;
  ctx->ime_caret_x = caret_x;
  ctx->ime_area_valid = true;
  ctx->ime_area_component = 0;
  ctx->ime_font_size = 0.0f;
  wenyi::ApplyPlatformImeArea(ctx);
  return WY_OK;
}

wy_status wy_context_poll_events(wy_context* ctx) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  wenyi::InspectorTick(ctx);
  if (wenyi::DebugIsPaused(ctx)) {
    // Native input remains in the platform queue. A paused session must not
    // consume it, otherwise step-event replay would lose user input.
    return WY_OK;
  }
  if (ctx->window != nullptr) {
    wenyi::PumpWindowDialogs(ctx->window);
    if (ctx->window == nullptr) {
      return WY_OK;
    }
  }
  if (ctx->platform == nullptr) {
    return WY_OK;
  }
  wenyi::PlatformEvent platform_event;
  while (ctx->platform->poll_event(ctx->native_window, &platform_event)) {
    wenyi::DispatchPlatformEvent(ctx, platform_event);
  }
  return WY_OK;
}

wy_status wy_context_a11y_action(wy_context* ctx, wy_node node_id, int32_t action, float value) {
  if (ctx == nullptr || !wenyi::Finite(value) || action < WY_A11Y_ACTION_FOCUS ||
      action > WY_A11Y_ACTION_SET_VALUE) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wenyi::Node* node = wenyi::FindNode(ctx, node_id);
  if (node == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (wenyi::OverlayBlocksTarget(ctx, node_id) &&
      !(action == WY_A11Y_ACTION_ACTIVATE &&
        wenyi::OverlayTriggerActivationAllowed(ctx, node_id))) {
    // Inert background accessibility actions are ignored while a trapping
    // modal layer is open.
    return WY_OK;
  }
  if (action == WY_A11Y_ACTION_FOCUS) {
    wenyi::FocusNode(ctx, node_id);
  }
  wenyi::DebugEvent event;
  event.type = WY_EVENT_A11Y_ACTION;
  event.target = node_id;
  event.a11y_action = action;
  event.a11y_value = value;
  try {
    ctx->events.push_back(event);
  } catch (...) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to record accessibility action");
    return WY_ERR_OUT_OF_MEMORY;
  }
  wenyi::Dispatch(ctx, event);
  wenyi::A11ySync(ctx);
  return WY_OK;
}

wy_status wy_context_inject_wheel(wy_context* ctx, float x, float y, float dx, float dy,
                                  uint32_t modifiers) {
  if (ctx == nullptr || !wenyi::Finite(x) || !wenyi::Finite(y) || !wenyi::Finite(dx) ||
      !wenyi::Finite(dy)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wenyi::DebugInput input;
  input.kind = wenyi::DebugInputKind::kWheel;
  input.x = x;
  input.y = y;
  input.dx = dx;
  input.dy = dy;
  input.modifiers = modifiers;
  return wenyi::DebugSubmitInput(ctx, std::move(input));
}

void wy_context_clear_events(wy_context* ctx) {
  if (ctx != nullptr) {
    ctx->events.clear();
  }
}

wy_status wy_context_replay_events(wy_context* ctx, const char* path) {
  if (ctx == nullptr || path == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  std::ifstream input(path);
  if (!input.good()) {
    wenyi::SetError(ctx, WY_ERR_IO, "failed to open event replay file");
    return WY_ERR_IO;
  }
  std::string line;
  uint32_t line_number = 0;
  while (std::getline(input, line)) {
    ++line_number;
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty() || line[0] == '#') {
      continue;
    }
    double type_value = 0.0;
    if (!wenyi::ParseNumber(line, "type", &type_value)) {
      wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT,
                      "event replay line " + std::to_string(line_number) + " has no type");
      return WY_ERR_INVALID_ARGUMENT;
    }
    const int32_t type = static_cast<int32_t>(type_value);
    if ((type >= WY_EVENT_POINTER_DOWN && type <= WY_EVENT_POINTER_LEAVE) ||
        type == WY_EVENT_POINTER_CANCEL) {
      double x = 0.0;
      double y = 0.0;
      double button = 0.0;
      double pointer_type = WY_POINTER_TYPE_MOUSE;
      double pointer_id = 0.0;
      double pressure = 0.0;
      wenyi::ParseNumber(line, "x", &x);
      wenyi::ParseNumber(line, "y", &y);
      wenyi::ParseNumber(line, "button", &button);
      wenyi::ParseNumber(line, "pointer_type", &pointer_type);
      wenyi::ParseNumber(line, "pointer_id", &pointer_id);
      wenyi::ParseNumber(line, "pressure", &pressure);
      if (!std::isfinite(pointer_type) || pointer_type < -1.0 || pointer_type > 2.0 ||
          !std::isfinite(pointer_id) || pointer_id < 0.0 || pointer_id > 2147483647.0 ||
          !std::isfinite(pressure) || pressure < 0.0 || pressure > 1.0 || !std::isfinite(x) ||
          !std::isfinite(y)) {
        wenyi::SetError(
            ctx, WY_ERR_INVALID_ARGUMENT,
            "event replay line " + std::to_string(line_number) + " has invalid pointer parameters");
        return WY_ERR_INVALID_ARGUMENT;
      }
      const wy_status status = wy_context_inject_pointer_ex(
          ctx, type, static_cast<float>(x), static_cast<float>(y),
          static_cast<uint32_t>(button < 0.0 ? 0.0 : button), static_cast<int32_t>(pointer_type),
          static_cast<int32_t>(pointer_id), static_cast<float>(pressure));
      if (status != WY_OK) {
        return status;
      }
    } else if (type == WY_EVENT_WHEEL) {
      double x = 0.0;
      double y = 0.0;
      double dx = 0.0;
      double dy = 0.0;
      double modifiers = 0.0;
      wenyi::ParseNumber(line, "x", &x);
      wenyi::ParseNumber(line, "y", &y);
      wenyi::ParseNumber(line, "dx", &dx);
      wenyi::ParseNumber(line, "dy", &dy);
      wenyi::ParseNumber(line, "modifiers", &modifiers);
      const wy_status status = wy_context_inject_wheel(
          ctx, static_cast<float>(x), static_cast<float>(y), static_cast<float>(dx),
          static_cast<float>(dy), static_cast<uint32_t>(modifiers < 0.0 ? 0.0 : modifiers));
      if (status != WY_OK) {
        return status;
      }
    } else if (type == WY_EVENT_KEY_DOWN || type == WY_EVENT_KEY_UP) {
      double key = 0.0;
      double modifiers = 0.0;
      wenyi::ParseNumber(line, "key", &key);
      wenyi::ParseNumber(line, "modifiers", &modifiers);
      const wy_status status =
          wy_context_inject_key(ctx, type, static_cast<int32_t>(key),
                                static_cast<uint32_t>(modifiers < 0.0 ? 0.0 : modifiers));
      if (status != WY_OK) {
        return status;
      }
    } else if (type == WY_EVENT_TEXT_INPUT) {
      std::string text;
      wenyi::ParseString(line, "text", &text);
      const wy_status status =
          wy_context_inject_text(ctx, text.data(), static_cast<uint32_t>(text.size()));
      if (status != WY_OK) {
        return status;
      }
    } else if (type == WY_EVENT_TEXT_EDITING) {
      std::string text;
      double selection_start = 0.0;
      double selection_end = 0.0;
      double composition_start = 0.0;
      double composition_end = 0.0;
      wenyi::ParseString(line, "text", &text);
      wenyi::ParseNumber(line, "selection_start", &selection_start);
      wenyi::ParseNumber(line, "selection_end", &selection_end);
      wenyi::ParseNumber(line, "composition_start", &composition_start);
      wenyi::ParseNumber(line, "composition_end", &composition_end);
      const wy_status status = wy_context_inject_text_editing(
          ctx, text.data(), static_cast<uint32_t>(text.size()),
          static_cast<int32_t>(selection_start), static_cast<int32_t>(selection_end),
          static_cast<int32_t>(composition_start), static_cast<int32_t>(composition_end));
      if (status != WY_OK) {
        return status;
      }
    } else if (type == WY_EVENT_TEXT_CANDIDATES) {
      double selected_candidate = -1.0;
      std::vector<std::string> candidates;
      if (!wenyi::ParseStringArray(line, "candidates", &candidates)) {
        wenyi::SetError(
            ctx, WY_ERR_INVALID_ARGUMENT,
            "event replay line " + std::to_string(line_number) + " has no candidate list");
        return WY_ERR_INVALID_ARGUMENT;
      }
      wenyi::ParseNumber(line, "selected_candidate", &selected_candidate);
      std::vector<const char*> candidate_ptrs;
      candidate_ptrs.reserve(candidates.size());
      for (const std::string& candidate : candidates) {
        candidate_ptrs.push_back(candidate.c_str());
      }
      const wy_status status = wy_context_inject_text_candidates(
          ctx, candidate_ptrs.empty() ? nullptr : candidate_ptrs.data(),
          static_cast<uint32_t>(candidate_ptrs.size()), static_cast<int32_t>(selected_candidate));
      if (status != WY_OK) {
        return status;
      }
    } else if (type == WY_EVENT_FILE_DROP) {
      double x = 0.0;
      double y = 0.0;
      std::vector<std::string> paths;
      std::string text;
      wenyi::ParseNumber(line, "x", &x);
      wenyi::ParseNumber(line, "y", &y);
      wenyi::ParseStringArray(line, "paths", &paths);
      wenyi::ParseString(line, "text", &text);
      std::vector<const char*> path_ptrs;
      path_ptrs.reserve(paths.size());
      for (const std::string& drop_path : paths) {
        path_ptrs.push_back(drop_path.c_str());
      }
      const wy_status status = wy_context_inject_file_drop(
          ctx, path_ptrs.empty() ? nullptr : path_ptrs.data(),
          static_cast<uint32_t>(path_ptrs.size()), text.data(), static_cast<uint32_t>(text.size()),
          static_cast<float>(x), static_cast<float>(y));
      if (status != WY_OK) {
        return status;
      }
    } else if (type == WY_EVENT_DRAG_ENTER || type == WY_EVENT_DRAG_OVER ||
               type == WY_EVENT_DRAG_LEAVE) {
      double x = 0.0;
      double y = 0.0;
      wenyi::ParseNumber(line, "x", &x);
      wenyi::ParseNumber(line, "y", &y);
      wenyi::InjectDragEvent(ctx, type, static_cast<float>(x), static_cast<float>(y));
    } else {
      wenyi::SetError(
          ctx, WY_ERR_INVALID_ARGUMENT,
          "event replay line " + std::to_string(line_number) + " uses an unsupported type");
      return WY_ERR_INVALID_ARGUMENT;
    }
  }
  return WY_OK;
}

wy_status wy_context_dump_events(wy_context* ctx, wy_buffer** out) {
  if (ctx == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = nullptr;
  auto* buffer = new (std::nothrow) wy_buffer();
  if (buffer == nullptr) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  try {
    buffer->impl.data = wenyi::DumpEvents(ctx);
  } catch (...) {
    delete buffer;
    return WY_ERR_OUT_OF_MEMORY;
  }
  *out = buffer;
  return WY_OK;
}

}  // extern "C"
