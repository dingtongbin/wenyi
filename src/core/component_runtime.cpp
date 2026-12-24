// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/component_runtime.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <thread>

#include "core/events_internal.h"

namespace wenyi {
namespace {

ComponentRuntime& EmptyRuntime() {
  static ComponentRuntime empty;
  return empty;
}

bool ContainsEmbeddedNul(const char* data, uint32_t len) {
  return data != nullptr && len != 0 && std::memchr(data, '\0', len) != nullptr;
}

// Strict UTF-8 validation for new ABI inputs. This deliberately rejects
// overlong forms, surrogate code points and values above U+10FFFF.
bool ValidUtf8Bytes(const char* data, uint32_t len) {
  const auto* bytes = reinterpret_cast<const unsigned char*>(data);
  uint32_t index = 0;
  while (index < len) {
    const unsigned char first = bytes[index];
    if (first < 0x80) {
      ++index;
      continue;
    }
    uint32_t continuation = 0;
    uint32_t code_point = 0;
    if ((first & 0xE0u) == 0xC0u) {
      continuation = 1;
      code_point = first & 0x1Fu;
      if (code_point < 0x2u) {
        return false;
      }
    } else if ((first & 0xF0u) == 0xE0u) {
      continuation = 2;
      code_point = first & 0x0Fu;
    } else if ((first & 0xF8u) == 0xF0u) {
      continuation = 3;
      code_point = first & 0x07u;
      if (code_point > 0x4u) {
        return false;
      }
    } else {
      return false;
    }
    if (index + continuation >= len) {
      return false;
    }
    for (uint32_t step = 1; step <= continuation; ++step) {
      const unsigned char byte = bytes[index + step];
      if ((byte & 0xC0u) != 0x80u) {
        return false;
      }
      code_point = (code_point << 6u) | (byte & 0x3Fu);
    }
    if ((continuation == 2 && code_point < 0x800u) ||
        (continuation == 3 && code_point < 0x10000u) ||
        (code_point >= 0xD800u && code_point <= 0xDFFFu) || code_point > 0x10FFFFu) {
      return false;
    }
    index += continuation + 1;
  }
  return true;
}

uint64_t TimestampMicros() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count());
}

uint32_t ActiveStyleState(const Node& node, const ComponentData& data) {
  if (!node.enabled) {
    return WY_STYLE_STATE_DISABLED;
  }
  if (data.invalid) {
    return WY_STYLE_STATE_ERROR;
  }
  if (data.selected_candidate >= 0) {
    return WY_STYLE_STATE_SELECTED;
  }
  if (data.pressed) {
    return WY_STYLE_STATE_PRESSED;
  }
  // Focus-visible stays above hover so text inputs and keyboard-focused
  // controls keep their focus treatment while the pointer remains over them.
  if (node.focused && data.focus_visible) {
    return WY_STYLE_STATE_FOCUS;
  }
  if (data.hovered) {
    return WY_STYLE_STATE_HOVER;
  }
  return WY_STYLE_STATE_NORMAL;
}

const wy_style* StateStyle(const ComponentData& data, uint32_t state) {
  if (state < WY_STYLE_STATE_NORMAL || state > WY_STYLE_STATE_ERROR) {
    return nullptr;
  }
  return data.state_styles[state].has_value() ? &*data.state_styles[state] : nullptr;
}

const wy_style* SelectStateStyle(const Node& node, const ComponentData& data) {
  const wy_style* chosen = nullptr;
  if (!node.enabled) {
    chosen = StateStyle(data, WY_STYLE_STATE_DISABLED);
  } else {
    if (data.invalid) {
      chosen = StateStyle(data, WY_STYLE_STATE_ERROR);
    }
    if (chosen == nullptr && data.selected_candidate >= 0) {
      chosen = StateStyle(data, WY_STYLE_STATE_SELECTED);
    }
    if (chosen == nullptr && data.pressed) {
      chosen = StateStyle(data, WY_STYLE_STATE_PRESSED);
    }
    if (chosen == nullptr && node.focused && data.focus_visible) {
      chosen = StateStyle(data, WY_STYLE_STATE_FOCUS);
    }
    if (chosen == nullptr && data.hovered) {
      chosen = StateStyle(data, WY_STYLE_STATE_HOVER);
    }
  }
  if (chosen == nullptr) {
    chosen = StateStyle(data, WY_STYLE_STATE_NORMAL);
  }
  return chosen;
}

bool SameStyleLength(const wy_length& a, const wy_length& b) {
  return a.kind == b.kind && a.value == b.value;
}

bool SameStyleColor(const wy_color& a, const wy_color& b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

bool LayoutStyleChanged(const wy_style& a, const wy_style& b) {
  if (a.display != b.display || a.position != b.position || a.box_sizing != b.box_sizing ||
      !SameStyleLength(a.width, b.width) || !SameStyleLength(a.height, b.height) ||
      !SameStyleLength(a.left, b.left) || !SameStyleLength(a.top, b.top) ||
      !SameStyleLength(a.right, b.right) || !SameStyleLength(a.bottom, b.bottom) ||
      !SameStyleLength(a.min_width, b.min_width) || !SameStyleLength(a.min_height, b.min_height) ||
      !SameStyleLength(a.max_width, b.max_width) || !SameStyleLength(a.max_height, b.max_height) ||
      a.gap != b.gap || a.flex_grow != b.flex_grow || a.flex_shrink != b.flex_shrink ||
      !SameStyleLength(a.flex_basis, b.flex_basis) || a.align_items != b.align_items ||
      a.align_self != b.align_self || a.justify_content != b.justify_content ||
      a.overflow_x != b.overflow_x || a.overflow_y != b.overflow_y) {
    return true;
  }
  for (int index = 0; index < 4; ++index) {
    if (a.margin[index] != b.margin[index] || a.padding[index] != b.padding[index] ||
        a.border_width[index] != b.border_width[index]) {
      return true;
    }
  }
  return false;
}

bool SameStyle(const wy_style& a, const wy_style& b) {
  if (LayoutStyleChanged(a, b) || !SameStyleColor(a.background, b.background) ||
      !SameStyleColor(a.border_color, b.border_color) ||
      !SameStyleColor(a.shadow_color, b.shadow_color) || a.opacity != b.opacity ||
      a.z_index != b.z_index || a.cursor != b.cursor || a.blend_mode != b.blend_mode ||
      a.blur_radius != b.blur_radius || a.shadow_offset_x != b.shadow_offset_x ||
      a.shadow_offset_y != b.shadow_offset_y || a.shadow_blur != b.shadow_blur ||
      !SameStyleColor(a.shadow_ambient_color, b.shadow_ambient_color) ||
      a.shadow_ambient_offset_x != b.shadow_ambient_offset_x ||
      a.shadow_ambient_offset_y != b.shadow_ambient_offset_y ||
      a.shadow_ambient_blur != b.shadow_ambient_blur) {
    return false;
  }
  for (int index = 0; index < 4; ++index) {
    if (a.border_radius[index] != b.border_radius[index] ||
        !SameStyleColor(a.border_colors[index], b.border_colors[index])) {
      return false;
    }
  }
  for (int index = 0; index < 6; ++index) {
    if (a.transform[index] != b.transform[index]) {
      return false;
    }
  }
  return true;
}

struct StyleTransitionConfig {
  uint32_t properties = 0;
  uint32_t duration_ms = 0;
  uint32_t delay_ms = 0;
  int32_t easing = 0;
  uint32_t flags = 0;
};

StyleTransitionConfig ResolveTransitionConfig(const ComponentData& data, const wy_style* chosen) {
  const wy_style* source = nullptr;
  if (chosen != nullptr && chosen->transition_properties != 0) {
    source = chosen;
  } else if (data.explicit_style.has_value() && data.explicit_style->transition_properties != 0) {
    source = &*data.explicit_style;
  } else if (data.state_styles[WY_STYLE_STATE_NORMAL].has_value() &&
             data.state_styles[WY_STYLE_STATE_NORMAL]->transition_properties != 0) {
    source = &*data.state_styles[WY_STYLE_STATE_NORMAL];
  }
  if (source == nullptr) {
    return {};
  }
  StyleTransitionConfig config;
  config.properties = source->transition_properties;
  config.duration_ms = source->transition_duration_ms;
  config.delay_ms = source->transition_delay_ms;
  config.easing = source->transition_easing;
  config.flags = source->transition_flags;
  return config;
}

bool ReducedMotionActive(const wy_context* ctx) {
  return ctx != nullptr && ctx->system_theme_valid &&
         (ctx->system_theme.flags & static_cast<uint32_t>(WY_SYSTEM_THEME_REDUCED_MOTION)) != 0;
}

double TransitionEased(int32_t easing, double t) {
  t = std::clamp(t, 0.0, 1.0);
  switch (easing) {
    case WY_EASING_EASE_IN:
      return t * t;
    case WY_EASING_EASE_OUT:
      return 1.0 - (1.0 - t) * (1.0 - t);
    case WY_EASING_EASE_IN_OUT:
      return t < 0.5 ? 2.0 * t * t : 1.0 - 2.0 * (1.0 - t) * (1.0 - t);
    case WY_EASING_STEP:
      return t < 1.0 ? 0.0 : 1.0;
    case WY_EASING_LINEAR:
    default:
      return t;
  }
}

float LerpFloat(float from, float to, double t) {
  return static_cast<float>(static_cast<double>(from) + (static_cast<double>(to) - from) * t);
}

wy_color LerpColor(const wy_color& from, const wy_color& to, double t) {
  auto channel = [&](uint8_t a, uint8_t b) {
    const double value = static_cast<double>(a) + (static_cast<double>(b) - a) * t;
    return static_cast<uint8_t>(std::clamp<long long>(std::llround(value), 0, 255));
  };
  return wy_color{channel(from.r, to.r), channel(from.g, to.g), channel(from.b, to.b),
                  channel(from.a, to.a)};
}

wy_length LerpLength(const wy_length& from, const wy_length& to, double t) {
  if (from.kind == to.kind && (from.kind == WY_LENGTH_PX || from.kind == WY_LENGTH_PERCENT)) {
    wy_length result;
    result.kind = to.kind;
    result.value = LerpFloat(from.value, to.value, t);
    return result;
  }
  return to;
}

bool TransitionFieldsEqual(const wy_style& a, const wy_style& b, uint32_t properties) {
  if ((properties & WY_STYLE_TRANSITION_BACKGROUND) != 0 &&
      !SameStyleColor(a.background, b.background)) {
    return false;
  }
  if ((properties & WY_STYLE_TRANSITION_BORDER) != 0) {
    if (!SameStyleColor(a.border_color, b.border_color)) {
      return false;
    }
    for (int index = 0; index < 4; ++index) {
      if (!SameStyleColor(a.border_colors[index], b.border_colors[index]) ||
          a.border_width[index] != b.border_width[index] ||
          a.border_radius[index] != b.border_radius[index]) {
        return false;
      }
    }
  }
  if ((properties & WY_STYLE_TRANSITION_OPACITY) != 0 && a.opacity != b.opacity) {
    return false;
  }
  if ((properties & WY_STYLE_TRANSITION_TRANSFORM) != 0) {
    for (int index = 0; index < 6; ++index) {
      if (a.transform[index] != b.transform[index]) {
        return false;
      }
    }
  }
  if ((properties & WY_STYLE_TRANSITION_GEOMETRY) != 0) {
    if (!SameStyleLength(a.width, b.width) || !SameStyleLength(a.height, b.height) ||
        !SameStyleLength(a.left, b.left) || !SameStyleLength(a.top, b.top) ||
        !SameStyleLength(a.right, b.right) || !SameStyleLength(a.bottom, b.bottom) ||
        !SameStyleLength(a.min_width, b.min_width) ||
        !SameStyleLength(a.min_height, b.min_height) ||
        !SameStyleLength(a.max_width, b.max_width) ||
        !SameStyleLength(a.max_height, b.max_height) ||
        !SameStyleLength(a.flex_basis, b.flex_basis) || a.gap != b.gap ||
        a.flex_grow != b.flex_grow || a.flex_shrink != b.flex_shrink) {
      return false;
    }
    for (int index = 0; index < 4; ++index) {
      if (a.margin[index] != b.margin[index] || a.padding[index] != b.padding[index]) {
        return false;
      }
    }
  }
  return true;
}

wy_style ComposeStyleTransition(const wy_style& from, const wy_style& to, uint32_t properties,
                                double progress) {
  if (progress >= 1.0) {
    return to;
  }
  const double t = std::clamp(progress, 0.0, 1.0);
  wy_style result = to;
  if ((properties & WY_STYLE_TRANSITION_BACKGROUND) != 0) {
    result.background = LerpColor(from.background, to.background, t);
  }
  if ((properties & WY_STYLE_TRANSITION_BORDER) != 0) {
    result.border_color = LerpColor(from.border_color, to.border_color, t);
    for (int index = 0; index < 4; ++index) {
      result.border_colors[index] =
          LerpColor(from.border_colors[index], to.border_colors[index], t);
      result.border_width[index] = LerpFloat(from.border_width[index], to.border_width[index], t);
      result.border_radius[index] =
          LerpFloat(from.border_radius[index], to.border_radius[index], t);
    }
  }
  if ((properties & WY_STYLE_TRANSITION_OPACITY) != 0) {
    result.opacity = LerpFloat(from.opacity, to.opacity, t);
  }
  if ((properties & WY_STYLE_TRANSITION_TRANSFORM) != 0) {
    for (int index = 0; index < 6; ++index) {
      result.transform[index] = LerpFloat(from.transform[index], to.transform[index], t);
    }
  }
  if ((properties & WY_STYLE_TRANSITION_GEOMETRY) != 0) {
    result.width = LerpLength(from.width, to.width, t);
    result.height = LerpLength(from.height, to.height, t);
    result.left = LerpLength(from.left, to.left, t);
    result.top = LerpLength(from.top, to.top, t);
    result.right = LerpLength(from.right, to.right, t);
    result.bottom = LerpLength(from.bottom, to.bottom, t);
    result.min_width = LerpLength(from.min_width, to.min_width, t);
    result.min_height = LerpLength(from.min_height, to.min_height, t);
    result.max_width = LerpLength(from.max_width, to.max_width, t);
    result.max_height = LerpLength(from.max_height, to.max_height, t);
    result.flex_basis = LerpLength(from.flex_basis, to.flex_basis, t);
    for (int index = 0; index < 4; ++index) {
      result.margin[index] = LerpFloat(from.margin[index], to.margin[index], t);
      result.padding[index] = LerpFloat(from.padding[index], to.padding[index], t);
    }
    result.gap = LerpFloat(from.gap, to.gap, t);
    result.flex_grow = LerpFloat(from.flex_grow, to.flex_grow, t);
    result.flex_shrink = LerpFloat(from.flex_shrink, to.flex_shrink, t);
  }
  return result;
}

double ActiveTransitionProgress(const StyleTransitionState& transition) {
  if (transition.duration_ms == 0) {
    return 1.0;
  }
  const double active = transition.elapsed_ms - static_cast<double>(transition.delay_ms);
  if (active <= 0.0) {
    return 0.0;
  }
  return std::clamp(active / static_cast<double>(transition.duration_ms), 0.0, 1.0);
}

void CancelStyleTransition(wy_context* ctx, wy_node id, ComponentData& data) {
  if (data.style_transition) {
    data.style_transition->active = false;
    data.style_transition.reset();
  }
  if (ctx != nullptr && ctx->app.components != nullptr) {
    std::vector<wy_node>& active = Runtime(ctx).style_transitions;
    active.erase(std::remove(active.begin(), active.end(), id), active.end());
  }
}

void CommitStyleChange(wy_context* ctx, wy_node id, Node* node, ComponentData& data,
                       const wy_style& next) {
  if (node == nullptr) {
    return;
  }
  const wy_style previous = node->style;
  node->style = next;
  node->style.struct_size = sizeof(node->style);
  RefreshPaintFlags(*node);
  if (data.type_id == WY_TYPE_LIST) {
    RefreshListRowStyles(ctx, id);
  }
  if (SameStyle(previous, node->style)) {
    return;
  }
  if (LayoutStyleChanged(previous, node->style)) {
    MarkDirty(ctx, id);
    return;
  }
  MarkPaintDirty(ctx, id);
  bool transform_changed = false;
  for (int index = 0; index < 6; ++index) {
    if (previous.transform[index] != node->style.transform[index]) {
      transform_changed = true;
      break;
    }
  }
  if (transform_changed) {
    SyncOverlayPlacements(ctx);
    SyncInputCaretMetrics(ctx);
    if (ctx != nullptr && ctx->layout_valid) {
      SyncComponentLayoutEvents(ctx);
    }
  }
}

}  // namespace

ComponentData::~ComponentData() {
  if (extension_ops != nullptr && extension_ops->destroy != nullptr && extension_state != nullptr) {
    extension_ops->destroy(extension_state);
  }
  extension_state = nullptr;
  extension_ops = nullptr;
}

ComponentRuntime& Runtime(wy_context* ctx) {
  if (ctx == nullptr || ctx->app.components == nullptr) {
    return EmptyRuntime();
  }
  return *ctx->app.components;
}

const ComponentRuntime& Runtime(const wy_context* ctx) {
  return Runtime(const_cast<wy_context*>(ctx));
}

bool IsOwnerThread(const wy_context* ctx) {
  return ctx != nullptr && ctx->app.owner_thread == std::this_thread::get_id();
}

wy_status RequireOwnerThread(wy_context* ctx, std::string_view operation) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (!IsOwnerThread(ctx)) {
    // Do not touch the owner-thread error string from a foreign thread; the
    // status alone is the safe cross-thread result. The caller can query
    // wy_context_is_owner_thread and retry on the owner thread.
    (void)operation;
    return WY_ERR_WRONG_THREAD;
  }
  return WY_OK;
}

ComponentData* EnsureComponentData(wy_context* ctx, wy_node id) {
  Node* node = FindNode(ctx, id);
  if (node == nullptr) {
    return nullptr;
  }
  if (node->extras && node->extras->component) {
    return node->extras->component.get();
  }
  try {
    if (!node->extras) {
      node->extras = std::make_unique<NodeExtras>();
    }
    node->extras->component = std::make_unique<ComponentData>();
    if (ctx->app.components != nullptr) {
      ctx->app.components->has_components = true;
    }
  } catch (...) {
    SetStructuredError(ctx, WY_ERR_OUT_OF_MEMORY, "component state allocation failed",
                       WY_DOMAIN_MEMORY, 1, 2, "component.ensure_state");
    return nullptr;
  }
  ComponentData& data = *node->extras->component;
  data.stable_id = Runtime(ctx).next_stable_id++;
  if (ctx->nodes.IsRoot(id)) {
    data.type_id = 1;
  }
  return &data;
}

ComponentData* DataFor(wy_context* ctx, wy_node id) {
  Node* node = FindNode(ctx, id);
  if (node == nullptr || !node->extras) {
    return nullptr;
  }
  return node->extras->component.get();
}

const ComponentData* DataFor(const wy_context* ctx, wy_node id) {
  return DataFor(const_cast<wy_context*>(ctx), id);
}

uint32_t TypeFor(const wy_context* ctx, wy_node id) {
  const ComponentData* data = DataFor(ctx, id);
  if (data != nullptr && data->type_id != 0) {
    return data->type_id;
  }
  if (ctx != nullptr && ctx->nodes.IsRoot(id)) {
    return 1;
  }
  return 0;
}

bool IsNodeInSubtree(wy_context* ctx, wy_node node, wy_node root) {
  if (ctx == nullptr || node == 0 || root == 0) {
    return false;
  }
  for (int depth = 0; node != 0 && depth < 4096; ++depth) {
    if (node == root) {
      return true;
    }
    const Node* ancestor = FindNode(ctx, node);
    if (ancestor == nullptr) {
      return false;
    }
    node = ancestor->parent;
  }
  return false;
}

void InvalidateSubtreeSubscriptions(wy_context* ctx, wy_node root) {
  if (ctx == nullptr || root == 0) {
    return;
  }
  ComponentRuntime& runtime = Runtime(ctx);
  for (ComponentSubscription& subscription : runtime.subscriptions) {
    if (!subscription.active) {
      continue;
    }
    if (IsNodeInSubtree(ctx, subscription.target, root)) {
      subscription.active = false;
    }
  }
  runtime.layout_reported.erase(
      std::remove_if(runtime.layout_reported.begin(), runtime.layout_reported.end(),
                     [&](const std::pair<wy_node, wy_rect>& entry) {
                       return IsNodeInSubtree(ctx, entry.first, root);
                     }),
      runtime.layout_reported.end());
}

void InvalidateSubtreeAnimations(wy_context* ctx, wy_node root) {
  if (ctx == nullptr || root == 0 || ctx->app.components == nullptr) {
    return;
  }
  ComponentRuntime& runtime = Runtime(ctx);
  for (ComponentAnimation& animation : runtime.animations) {
    if (!animation.active) {
      continue;
    }
    if (IsNodeInSubtree(ctx, animation.target, root)) {
      animation.active = false;
    }
  }
  runtime.style_transitions.erase(
      std::remove_if(runtime.style_transitions.begin(), runtime.style_transitions.end(),
                     [&](wy_node id) { return IsNodeInSubtree(ctx, id, root); }),
      runtime.style_transitions.end());
}

void InvalidateComponentSubtree(wy_context* ctx, wy_node id) {
  if (ctx == nullptr || ctx->app.components == nullptr || id == 0) {
    return;
  }
  PresenceHandleSubtreeDestroyed(ctx, id);
  // Deactivate subscriptions on the destroyed subtree before overlay/focus
  // cleanup can dispatch events; surviving targets keep their subscriptions.
  InvalidateSubtreeSubscriptions(ctx, id);
  InvalidateSubtreeAnimations(ctx, id);
  OverlayHandleSubtreeDestroyed(ctx, id);
  CompositeHandleSubtreeDestroyed(ctx, id);
  A11yHandleSubtreeDestroyed(ctx, id);
}

namespace {

bool SameLayoutRect(const wy_rect& a, const wy_rect& b) {
  return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

}  // namespace

void SyncComponentLayoutEvents(wy_context* ctx) {
  if (ctx == nullptr || !IsOwnerThread(ctx) || ctx->app.components == nullptr ||
      !ctx->app.components->has_components) {
    return;
  }
  ComponentRuntime& runtime = Runtime(ctx);
  if (runtime.subscriptions.empty()) {
    return;
  }
  uint32_t layout_class = 0;
  if (!EventClassFor(WY_EVENT_LAYOUT_CHANGED, &layout_class)) {
    return;
  }
  try {
    // Each invocation owns its target snapshot: callbacks may trigger nested
    // layout synchronization (for example by changing scroll offsets or
    // transforms), and that reentrant pass must not clear or refill the outer
    // iteration vector. layout_reported is updated before dispatch so nested
    // passes report only genuinely new rect changes and skip duplicates.
    std::vector<wy_node> targets;
    targets.reserve(runtime.subscriptions.size());
    for (const ComponentSubscription& subscription : runtime.subscriptions) {
      if (!subscription.active || subscription.target == 0) {
        continue;
      }
      if ((subscription.class_mask & (UINT64_C(1) << layout_class)) == 0) {
        continue;
      }
      if (subscription.event_id != 0 && subscription.event_id != WY_EVENT_LAYOUT_CHANGED) {
        continue;
      }
      if (std::find(targets.begin(), targets.end(), subscription.target) == targets.end()) {
        targets.push_back(subscription.target);
      }
    }
    for (wy_node target : targets) {
      if (!IsOwnerThread(ctx) || ctx->app.components == nullptr) {
        return;
      }
      ComponentRuntime& current = Runtime(ctx);
      const Node* node = FindNode(ctx, target);
      if (node == nullptr) {
        continue;
      }
      const wy_rect rect = node->layout;
      auto it = std::find_if(
          current.layout_reported.begin(), current.layout_reported.end(),
          [&](const std::pair<wy_node, wy_rect>& entry) { return entry.first == target; });
      if (it != current.layout_reported.end() && SameLayoutRect(it->second, rect)) {
        continue;
      }
      if (it == current.layout_reported.end()) {
        current.layout_reported.emplace_back(target, rect);
      } else {
        it->second = rect;
      }
      wy_value payload = {};
      payload.struct_size = WY_VALUE_MIN_SIZE;
      payload.kind = WY_VALUE_RECT;
      payload.rect = rect;
      DispatchComponentEvent(ctx, target, WY_EVENT_LAYOUT_CHANGED, &payload, nullptr, nullptr, 0,
                             0);
    }
  } catch (...) {
    SetStructuredError(ctx, WY_ERR_OUT_OF_MEMORY, "layout event allocation failed",
                       WY_DOMAIN_COMPONENT, 1, 2, "component.layout_event");
  }
}

bool EventClassFor(uint32_t event_id, uint32_t* out_class) {
  const auto* entry = FindEvent(event_id);
  if (entry == nullptr) {
    return false;
  }
  if (out_class != nullptr) {
    *out_class = entry->event_class;
  }
  return true;
}

const char* EventNameFor(uint32_t event_id) {
  const auto* entry = FindEvent(event_id);
  return entry == nullptr ? "" : entry->name;
}

wy_status ReserveComponentEventSnapshot(wy_context* ctx, ComponentRuntime& runtime) {
  if (runtime.subscriptions.empty()) {
    return WY_OK;
  }
  try {
    const size_t level = runtime.dispatch_depth;
    if (runtime.event_snapshot_levels.size() <= level) {
      runtime.event_snapshot_levels.resize(level + 1);
    }
    std::vector<uint64_t>& snapshot = runtime.event_snapshot_levels[level];
    if (snapshot.capacity() < runtime.subscriptions.size()) {
      snapshot.reserve(runtime.subscriptions.size());
    }
  } catch (...) {
    SetStructuredError(ctx, WY_ERR_OUT_OF_MEMORY, "event dispatch allocation failed",
                       WY_DOMAIN_MEMORY, 1, 2, "component.event_dispatch");
    return WY_ERR_OUT_OF_MEMORY;
  }
  return WY_OK;
}

wy_status PrepareComponentEventDispatch(wy_context* ctx) {
  if (ctx == nullptr || !IsOwnerThread(ctx) || ctx->app.components == nullptr) {
    return WY_OK;
  }
  return ReserveComponentEventSnapshot(ctx, Runtime(ctx));
}

bool DispatchComponentEvent(wy_context* ctx, wy_node target, uint32_t event_id,
                            const wy_value* payload, const std::string* text,
                            const std::vector<std::string>* strings, int32_t index,
                            uint64_t modifiers, uint32_t flags) {
  if (ctx == nullptr || target == 0 || !IsOwnerThread(ctx)) {
    return false;
  }
  uint32_t event_class = 0;
  if (!EventClassFor(event_id, &event_class)) {
    return false;
  }
  ComponentRuntime& runtime = Runtime(ctx);
  if (runtime.subscriptions.empty()) {
    return false;
  }

  wy_component_event event = {};
  event.struct_size = WY_COMPONENT_EVENT_MIN_SIZE;
  event.event_id = event_id;
  event.event_class = event_class;
  event.phase = 1;
  event.flags = flags;
  event.target = target;
  event.current_target = target;
  event.timestamp_us = TimestampMicros();
  event.modifiers = modifiers;
  if (payload != nullptr) {
    event.payload = *payload;
  } else {
    event.payload.struct_size = WY_VALUE_MIN_SIZE;
    event.payload.kind = WY_VALUE_NONE;
  }
  if (text != nullptr) {
    event.text.len = static_cast<uint32_t>(text->size());
    event.text.flags = WY_STR_BORROWED;
    event.text.data = text->data();
  }

  std::vector<wy_str> borrowed_strings;
  if (strings != nullptr) {
    borrowed_strings.reserve(strings->size());
    for (const std::string& item : *strings) {
      wy_str value = {};
      value.len = static_cast<uint32_t>(item.size());
      value.flags = WY_STR_BORROWED;
      value.data = item.data();
      borrowed_strings.push_back(value);
    }
    event.strings = borrowed_strings.empty() ? nullptr : borrowed_strings.data();
    event.string_count = static_cast<uint32_t>(borrowed_strings.size());
  }
  event.index = index;

  if (ReserveComponentEventSnapshot(ctx, runtime) != WY_OK) {
    return false;
  }
  const size_t snapshot_level = runtime.dispatch_depth;
  std::vector<uint64_t>& snapshot = runtime.event_snapshot_levels[snapshot_level];
  snapshot.clear();
  for (const ComponentSubscription& subscription : runtime.subscriptions) {
    if (!subscription.active || subscription.target != target) {
      continue;
    }
    if ((subscription.class_mask & (UINT64_C(1) << event_class)) == 0) {
      continue;
    }
    if (subscription.event_id != 0 && subscription.event_id != event_id) {
      continue;
    }
    snapshot.push_back(subscription.id);
  }
  const size_t snapshot_count = snapshot.size();
  if (snapshot_count == 0) {
    return false;
  }

  const uint32_t previous_depth = runtime.dispatch_depth;
  const wy_node previous_target = runtime.dispatching_target;
  ++runtime.dispatch_depth;
  runtime.dispatching_target = target;
  bool stopped = false;
  for (size_t snapshot_index = 0; snapshot_index < snapshot_count; ++snapshot_index) {
    // Re-fetch by level: callbacks can dispatch nested events in this context,
    // which may grow the level table and move outer vector objects.
    const uint64_t id = runtime.event_snapshot_levels[snapshot_level][snapshot_index];
    ComponentSubscription* subscription = nullptr;
    for (ComponentSubscription& candidate : runtime.subscriptions) {
      if (candidate.id == id && candidate.active) {
        subscription = &candidate;
        break;
      }
    }
    if (subscription == nullptr) {
      continue;
    }
    int32_t decision = WY_EVENT_CONTINUE;
    try {
      decision = subscription->fn(subscription->user, &event);
    } catch (...) {
      SetStructuredError(ctx, WY_ERR_INVALID_STATE, "component callback threw an exception",
                         WY_DOMAIN_COMPONENT, 1, 2, "component.dispatch");
      decision = WY_EVENT_STOP;
    }
    if (decision != WY_EVENT_CONTINUE) {
      stopped = true;
      break;
    }
  }
  runtime.dispatch_depth = previous_depth;
  runtime.dispatching_target = previous_target;
  return stopped;
}

bool ComponentEventIdForRaw(int32_t raw_type, uint32_t* out_id) {
  if (out_id == nullptr) {
    return false;
  }
  switch (raw_type) {
    case WY_EVENT_POINTER_DOWN:
      *out_id = WY_COMPONENT_EVENT_POINTER_DOWN;
      return true;
    case WY_EVENT_POINTER_UP:
      *out_id = WY_COMPONENT_EVENT_POINTER_UP;
      return true;
    case WY_EVENT_POINTER_MOVE:
      *out_id = WY_COMPONENT_EVENT_POINTER_MOVE;
      return true;
    case WY_EVENT_POINTER_ENTER:
      *out_id = WY_COMPONENT_EVENT_POINTER_ENTER;
      return true;
    case WY_EVENT_POINTER_LEAVE:
      *out_id = WY_COMPONENT_EVENT_POINTER_LEAVE;
      return true;
    case WY_EVENT_POINTER_CANCEL:
      *out_id = WY_COMPONENT_EVENT_POINTER_CANCEL;
      return true;
    case WY_EVENT_WHEEL:
      *out_id = WY_COMPONENT_EVENT_WHEEL;
      return true;
    case WY_EVENT_GESTURE:
      *out_id = WY_COMPONENT_EVENT_GESTURE;
      return true;
    case WY_EVENT_KEY_DOWN:
      *out_id = WY_COMPONENT_EVENT_KEY_DOWN;
      return true;
    case WY_EVENT_KEY_UP:
      *out_id = WY_COMPONENT_EVENT_KEY_UP;
      return true;
    case WY_EVENT_TEXT_INPUT:
      *out_id = WY_COMPONENT_EVENT_TEXT_INPUT;
      return true;
    case WY_EVENT_TEXT_EDITING:
      *out_id = WY_COMPONENT_EVENT_TEXT_EDITING;
      return true;
    case WY_EVENT_TEXT_CANDIDATES:
      *out_id = WY_COMPONENT_EVENT_TEXT_CANDIDATES;
      return true;
    case WY_EVENT_FILE_DROP:
      *out_id = WY_COMPONENT_EVENT_FILE_DROP;
      return true;
    case WY_EVENT_DRAG_ENTER:
      *out_id = WY_COMPONENT_EVENT_DRAG_ENTER;
      return true;
    case WY_EVENT_DRAG_OVER:
      *out_id = WY_COMPONENT_EVENT_DRAG_OVER;
      return true;
    case WY_EVENT_DRAG_LEAVE:
      *out_id = WY_COMPONENT_EVENT_DRAG_LEAVE;
      return true;
    case WY_EVENT_A11Y_ACTION:
      *out_id = WY_COMPONENT_EVENT_A11Y_ACTION;
      return true;
    default:
      return false;
  }
}

namespace {

bool FocusedInputIsSecure(const wy_context* ctx) {
  const Node* node = ctx == nullptr ? nullptr : FindNode(ctx, ctx->focused);
  if (node == nullptr) {
    return false;
  }
  if ((node->a11y_flags & WY_A11Y_SECURE) != 0) {
    return true;
  }
  return node->a11y_input_scope == WY_INPUT_SCOPE_PASSWORD ||
         node->a11y_input_scope == WY_INPUT_SCOPE_PASSWORD_VISIBLE ||
         node->a11y_input_scope == WY_INPUT_SCOPE_PIN;
}

wy_value RawPayload(const wy_event& raw) {
  wy_value payload = wy_value_zero();
  switch (raw.type) {
    case WY_EVENT_POINTER_DOWN:
    case WY_EVENT_POINTER_UP:
    case WY_EVENT_POINTER_MOVE:
    case WY_EVENT_POINTER_ENTER:
    case WY_EVENT_POINTER_LEAVE:
    case WY_EVENT_POINTER_CANCEL:
    case WY_EVENT_WHEEL:
    case WY_EVENT_GESTURE:
    case WY_EVENT_FILE_DROP:
    case WY_EVENT_DRAG_ENTER:
    case WY_EVENT_DRAG_OVER:
    case WY_EVENT_DRAG_LEAVE:
      payload.kind = WY_VALUE_RECT;
      payload.rect = wy_rect{raw.x, raw.y, raw.dx, raw.dy};
      return payload;
    case WY_EVENT_KEY_DOWN:
    case WY_EVENT_KEY_UP:
      payload.kind = WY_VALUE_I64;
      payload.i64 = raw.key;
      return payload;
    case WY_EVENT_A11Y_ACTION:
      payload.kind = WY_VALUE_I64;
      payload.i64 = raw.a11y_action;
      return payload;
    default:
      return payload;
  }
}

}  // namespace

bool DispatchComponentRawEvent(wy_context* ctx, wy_node target, wy_node current_target,
                               uint32_t phase, const wy_event& raw) {
  if (ctx == nullptr || target == 0 || current_target == 0 || !IsOwnerThread(ctx)) {
    return false;
  }
  ComponentRuntime& runtime = Runtime(ctx);
  if (runtime.subscriptions.empty()) {
    return false;
  }
  uint32_t event_id = 0;
  if (!ComponentEventIdForRaw(raw.type, &event_id)) {
    return false;
  }
  uint32_t event_class = 0;
  if (!EventClassFor(event_id, &event_class)) {
    return false;
  }

  wy_component_event event = {};
  event.struct_size = WY_COMPONENT_EVENT_MIN_SIZE;
  event.event_id = event_id;
  event.event_class = event_class;
  event.phase = phase;
  event.target = target;
  event.current_target = current_target;
  event.timestamp_us = TimestampMicros();
  event.modifiers = raw.modifiers;
  event.payload = RawPayload(raw);
  event.pointer_x = raw.x;
  event.pointer_y = raw.y;
  event.delta_x = raw.dx;
  event.delta_y = raw.dy;
  event.pressure = raw.pressure;
  event.gesture_scale = raw.gesture_scale;
  event.pointer_id = raw.pointer_id;
  event.pointer_type = raw.pointer_type;
  event.button = raw.button;
  event.key = raw.key;
  event.repeat = raw.repeat != 0 ? 1u : 0u;
  event.gesture = raw.gesture;
  event.selection_start = raw.selection_start;
  event.selection_end = raw.selection_end;
  event.composition_start = raw.composition_start;
  event.composition_end = raw.composition_end;
  event.candidate_count = raw.candidate_count;
  event.selected_candidate = raw.selected_candidate;
  event.index = raw.selected_candidate;
  event.flags |= WY_COMPONENT_EVENT_FLAG_RAW_INPUT;
  if (raw.repeat != 0) {
    event.flags |= WY_COMPONENT_EVENT_FLAG_REPEAT;
  }
  if (event_class == WY_EVENT_CLASS_INPUT_TEXT && FocusedInputIsSecure(ctx)) {
    event.flags |= WY_COMPONENT_EVENT_FLAG_SECURE;
  }
  if (raw.text != nullptr) {
    event.text.len = raw.text_len;
    event.text.flags = WY_STR_BORROWED;
    event.text.data = raw.text;
  }

  std::vector<wy_str> borrowed_strings;
  const char* const* source = nullptr;
  int32_t source_count = 0;
  if (event_id == WY_COMPONENT_EVENT_TEXT_CANDIDATES) {
    source = raw.candidates;
    source_count = raw.candidate_count;
  } else if (event_id == WY_COMPONENT_EVENT_FILE_DROP) {
    source = raw.paths;
    source_count = raw.path_count;
  }
  if (source != nullptr && source_count > 0) {
    try {
      borrowed_strings.reserve(static_cast<size_t>(source_count));
      for (int32_t index = 0; index < source_count; ++index) {
        const char* item = source[index];
        const size_t length = item == nullptr ? 0 : std::strlen(item);
        wy_str value = {};
        value.len = static_cast<uint32_t>(std::min<size_t>(length, kMaxPublicStringBytes));
        value.flags = WY_STR_BORROWED;
        value.data = item;
        borrowed_strings.push_back(value);
      }
    } catch (...) {
      return false;
    }
    event.strings = borrowed_strings.empty() ? nullptr : borrowed_strings.data();
    event.string_count = static_cast<uint32_t>(borrowed_strings.size());
  }

  std::vector<uint64_t> snapshot;
  snapshot.reserve(runtime.subscriptions.size());
  for (const ComponentSubscription& subscription : runtime.subscriptions) {
    if (!subscription.active || subscription.target != current_target) {
      continue;
    }
    if ((subscription.class_mask & (UINT64_C(1) << event_class)) == 0) {
      continue;
    }
    if (subscription.event_id != 0 && subscription.event_id != event_id) {
      continue;
    }
    snapshot.push_back(subscription.id);
  }
  if (snapshot.empty()) {
    return false;
  }

  const uint32_t previous_depth = runtime.dispatch_depth;
  const wy_node previous_target = runtime.dispatching_target;
  ++runtime.dispatch_depth;
  runtime.dispatching_target = current_target;
  bool stopped = false;
  for (uint64_t id : snapshot) {
    ComponentSubscription* subscription = nullptr;
    for (ComponentSubscription& candidate : runtime.subscriptions) {
      if (candidate.id == id && candidate.active) {
        subscription = &candidate;
        break;
      }
    }
    if (subscription == nullptr) {
      continue;
    }
    int32_t decision = WY_EVENT_CONTINUE;
    try {
      decision = subscription->fn(subscription->user, &event);
    } catch (...) {
      SetStructuredError(ctx, WY_ERR_INVALID_STATE, "component callback threw an exception",
                         WY_DOMAIN_COMPONENT, 1, 2, "component.dispatch");
      decision = WY_EVENT_STOP;
    }
    if (decision != WY_EVENT_CONTINUE) {
      stopped = true;
      break;
    }
  }
  runtime.dispatch_depth = previous_depth;
  runtime.dispatching_target = previous_target;
  return stopped;
}

wy_node ListHostAndRowForTarget(wy_context* ctx, wy_node target, int64_t* out_row) {
  if (out_row != nullptr) {
    *out_row = -1;
  }
  if (ctx == nullptr || target == 0) {
    return 0;
  }
  wy_node current = target;
  for (uint32_t depth = 0; current != 0 && depth < 4096; ++depth) {
    const Node* node = FindNode(ctx, current);
    if (node == nullptr) {
      return 0;
    }
    if (ComponentData* own = DataFor(ctx, current);
        own != nullptr && own->type_id == WY_TYPE_LIST) {
      return current;
    }
    const wy_node parent = node->parent;
    if (parent == 0) {
      return 0;
    }
    ComponentData* host = DataFor(ctx, parent);
    if (host != nullptr && host->type_id == WY_TYPE_LIST) {
      if (out_row != nullptr) {
        for (size_t index = 0; index < host->item_nodes.size(); ++index) {
          if (host->item_nodes[index] == current) {
            *out_row = host->first_materialized + static_cast<int64_t>(index);
            break;
          }
        }
      }
      return parent;
    }
    current = parent;
  }
  return 0;
}

void UpdateListHoverRow(wy_context* ctx, wy_node target, bool hovered) {
  int64_t row = -1;
  const wy_node host_id = ListHostAndRowForTarget(ctx, target, &row);
  if (host_id == 0) {
    return;
  }
  ComponentData* host = DataFor(ctx, host_id);
  if (host == nullptr || host->type_id != WY_TYPE_LIST) {
    return;
  }
  int64_t next = -1;
  if (hovered && row >= 0) {
    next = row;
  }
  if (host->hovered_row != next) {
    host->hovered_row = next;
    RefreshListRowStyles(ctx, host_id);
  }
}

void UpdateComponentHoverChain(wy_context* ctx, wy_node target, bool hovered) {
  if (ctx == nullptr || target == 0 || !IsOwnerThread(ctx) || ctx->app.components == nullptr ||
      !ctx->app.components->has_components) {
    return;
  }
  UpdateListHoverRow(ctx, target, hovered);
  // Internal scrollbar thumb hover drives the hover thumb color without making
  // the internal paint node a public component.
  if (const Node* target_node = FindNode(ctx, target);
      target_node != nullptr && target_node->parent != 0) {
    const wy_node host_id = target_node->parent;
    ComponentData* host_data = DataFor(ctx, host_id);
    if (host_data != nullptr && target == host_data->scrollbar_thumb_node &&
        host_data->scrollbar_hovered != hovered) {
      host_data->scrollbar_hovered = hovered;
      SyncScrollIndicatorComponent(ctx, host_id);
    }
  }
  wy_node cursor = target;
  for (uint32_t depth = 0; cursor != 0 && depth < 4096; ++depth) {
    Node* node = FindNode(ctx, cursor);
    if (node == nullptr) {
      break;
    }
    const wy_node parent = node->parent;
    ComponentData* data = DataFor(ctx, cursor);
    if (data != nullptr && data->hovered != hovered) {
      data->hovered = hovered;
      ApplyStateStyle(ctx, cursor, *data);
      if (data->type_id == WY_TYPE_SCROLLBAR) {
        SyncScrollbarComponent(ctx, cursor);
      }
      wy_value payload = wy_value_bool(hovered ? 1 : 0);
      DispatchComponentEvent(ctx, cursor, WY_EVENT_HOVER_CHANGED, &payload, nullptr, nullptr, 0, 0);
    }
    cursor = parent;
  }
}

void ApplyStateStyle(wy_context* ctx, wy_node id, ComponentData& data) {
  Node* node = FindNode(ctx, id);
  if (node == nullptr) {
    return;
  }
  if (data.match_width_applied) {
    // Any base/state style application supersedes the temporary matched width.
    data.match_width_applied = false;
    data.match_width_applied_value = {};
  }
  data.match_width_suspended = false;
  const wy_style previous = node->style;
  const uint32_t selected = ActiveStyleState(*node, data);
  data.applied_style_state = selected;
  // List state-style slots apply to the host by default (pre-row-recipe
  // behavior). WY_PROP_ROW_STATE_STYLES opts the List into per-row recipes;
  // the host then keeps its base style instead of painting the whole list.
  const bool list_row_recipes = data.type_id == WY_TYPE_LIST && data.row_state_styles;
  const wy_style* chosen = list_row_recipes ? nullptr : SelectStateStyle(*node, data);
  if (chosen == nullptr && !data.explicit_style.has_value() && data.type_id == 0) {
    // A raw Canvas/Image/legacy box keeps its scene style; only the common
    // primitive fields this API owns are updated.
    CancelStyleTransition(ctx, id, data);
    node->style.opacity = data.opacity;
    node->style.cursor = data.cursor;
    RefreshPaintFlags(*node);
    MarkPaintDirty(ctx, id);
    return;
  }
  wy_style desired = {};
  if (chosen != nullptr) {
    desired = *chosen;
  } else if (data.explicit_style.has_value()) {
    desired = *data.explicit_style;
  } else {
    wy_style_init(&desired, sizeof(desired));
  }
  desired.struct_size = sizeof(desired);
  // Common style primitives are independent of the optional state style. A
  // state style whose opacity differs from the base style overrides opacity.
  float opacity = data.opacity;
  if (chosen != nullptr) {
    const bool opacity_override =
        chosen->opacity != 1.0f || (chosen->transition_flags & WY_STYLE_FLAG_OPACITY_EXPLICIT) != 0;
    if (opacity_override) {
      opacity = chosen->opacity;
    }
  }
  desired.opacity = opacity;
  desired.cursor = data.cursor;
  // Resolve intrinsic defaults against the desired style, then restore the
  // current visual style before committing the transition decision.
  node->style = desired;
  ApplyIntrinsicStyle(ctx, id, data);
  desired = node->style;
  desired.struct_size = sizeof(desired);
  node->style = previous;

  const StyleTransitionConfig config = ResolveTransitionConfig(data, chosen);
  const bool reduced_motion = ReducedMotionActive(ctx) &&
                              (config.flags & WY_STYLE_TRANSITION_FLAG_IGNORE_REDUCED_MOTION) == 0;
  const bool allow_transition =
      data.style_initialized && config.duration_ms > 0 && config.properties != 0 && !reduced_motion;
  data.style_initialized = true;
  if (!allow_transition) {
    CancelStyleTransition(ctx, id, data);
    CommitStyleChange(ctx, id, node, data, desired);
    return;
  }
  if (data.style_transition && data.style_transition->active &&
      data.style_transition->properties == config.properties &&
      data.style_transition->duration_ms == config.duration_ms &&
      data.style_transition->delay_ms == config.delay_ms &&
      data.style_transition->easing == config.easing &&
      TransitionFieldsEqual(data.style_transition->to, desired, config.properties)) {
    // The visual target is unchanged; keep the timeline and update any
    // non-transitioned fields that changed in the meantime.
    StyleTransitionState& transition = *data.style_transition;
    transition.to = desired;
    const double progress = ActiveTransitionProgress(transition);
    const double eased = TransitionEased(transition.easing, progress);
    const wy_style next =
        ComposeStyleTransition(transition.from, transition.to, transition.properties, eased);
    CommitStyleChange(ctx, id, node, data, next);
    return;
  }
  if (TransitionFieldsEqual(previous, desired, config.properties)) {
    CancelStyleTransition(ctx, id, data);
    CommitStyleChange(ctx, id, node, data, desired);
    return;
  }
  bool started = false;
  try {
    auto transition = std::make_unique<StyleTransitionState>();
    transition->from = previous;
    transition->to = desired;
    transition->properties = config.properties;
    transition->duration_ms = config.duration_ms;
    transition->delay_ms = config.delay_ms;
    transition->easing = config.easing;
    transition->flags = config.flags;
    transition->elapsed_ms = 0.0;
    transition->active = true;
    data.style_transition = std::move(transition);
    if (ctx != nullptr && ctx->app.components != nullptr) {
      std::vector<wy_node>& active = Runtime(ctx).style_transitions;
      if (std::find(active.begin(), active.end(), id) == active.end()) {
        active.push_back(id);
      }
    }
    started = true;
  } catch (...) {
    data.style_transition.reset();
  }
  if (!started) {
    CancelStyleTransition(ctx, id, data);
    CommitStyleChange(ctx, id, node, data, desired);
    return;
  }
  const wy_style initial = ComposeStyleTransition(previous, desired, config.properties, 0.0);
  CommitStyleChange(ctx, id, node, data, initial);
}

namespace {

void SetLength(wy_length* length, int32_t kind, float value) {
  length->kind = kind;
  length->value = value;
}

void SetPadding(float padding[4], const wy_insets& insets) {
  padding[0] = insets.top;
  padding[1] = insets.right;
  padding[2] = insets.bottom;
  padding[3] = insets.left;
}

void SetMargin(float margin[4], const wy_insets& insets) {
  margin[0] = insets.top;
  margin[1] = insets.right;
  margin[2] = insets.bottom;
  margin[3] = insets.left;
}

void SetRadius(float radius[4], float value) {
  radius[0] = value;
  radius[1] = value;
  radius[2] = value;
  radius[3] = value;
}

}  // namespace

void ApplyIntrinsicStyle(wy_context* ctx, wy_node id, ComponentData& data) {
  Node* node = FindNode(ctx, id);
  if (node == nullptr || data.type_id == 0) {
    return;
  }
  wy_style& style = node->style;
  // Neutral, browser-like defaults. They only fill fields the caller left
  // unset, so an explicit component style always wins.
  auto default_background = [&](wy_color color) {
    if (!data.background_set && !data.has_explicit_style && style.background.a == 0) {
      style.background = color;
    }
  };
  auto default_border = [&](wy_color color) {
    if (data.border_set || style.border_width[0] != 0.0f || style.border_width[1] != 0.0f ||
        style.border_width[2] != 0.0f || style.border_width[3] != 0.0f) {
      return;
    }
    style.border_color = color;
    style.border_width[0] = style.border_width[1] = style.border_width[2] = style.border_width[3] =
        1.0f;
  };
  auto clip_children = [&]() {
    style.overflow_x = WY_OVERFLOW_HIDDEN;
    style.overflow_y = WY_OVERFLOW_HIDDEN;
  };
  switch (data.type_id) {
    case WY_TYPE_ROW:
      style.display = WY_DISPLAY_ROW;
      style.gap = static_cast<float>(data.gap);
      style.align_items = data.align_items;
      style.justify_content = data.justify_content;
      break;
    case WY_TYPE_COLUMN:
      style.display = WY_DISPLAY_COLUMN;
      style.gap = static_cast<float>(data.gap);
      style.align_items = data.align_items;
      style.justify_content = data.justify_content;
      break;
    case WY_TYPE_CONTAINER:
      style.display = WY_DISPLAY_COLUMN;
      style.gap = static_cast<float>(data.gap);
      style.align_items = data.align_items;
      style.justify_content = data.justify_content;
      break;
    case WY_TYPE_SCROLL_AREA:
    case WY_TYPE_LIST:
      style.display = WY_DISPLAY_BLOCK;
      style.overflow_x = WY_OVERFLOW_HIDDEN;
      style.overflow_y = WY_OVERFLOW_HIDDEN;
      break;
    case WY_TYPE_DIVIDER:
      style.display = WY_DISPLAY_BLOCK;
      // Full-axis fill and thickness defaults apply only when the caller left
      // that axis auto; explicit width/height and flex behavior stay
      // authoritative.
      if (data.vertical) {
        if (style.width.kind == WY_LENGTH_AUTO) {
          SetLength(&style.width, WY_LENGTH_PX, static_cast<float>(data.thickness));
        }
        if (style.height.kind == WY_LENGTH_AUTO) {
          SetLength(&style.height, WY_LENGTH_PERCENT, 100.0f);
        }
      } else {
        if (style.width.kind == WY_LENGTH_AUTO) {
          SetLength(&style.width, WY_LENGTH_PERCENT, 100.0f);
        }
        if (style.height.kind == WY_LENGTH_AUTO) {
          SetLength(&style.height, WY_LENGTH_PX, static_cast<float>(data.thickness));
        }
      }
      if (data.background_set) {
        style.background = data.background;
      } else if (style.background.a == 0) {
        style.background = wy_color{128, 128, 128, 255};
      }
      break;
    case WY_TYPE_SPACER:
      style.display = WY_DISPLAY_BLOCK;
      if (data.vertical) {
        SetLength(&style.width, WY_LENGTH_PERCENT, 100.0f);
        SetLength(&style.height, WY_LENGTH_PX, static_cast<float>(data.size));
      } else {
        SetLength(&style.width, WY_LENGTH_PX, static_cast<float>(data.size));
        SetLength(&style.height, WY_LENGTH_PERCENT, 100.0f);
      }
      break;
    case WY_TYPE_PROGRESS_BAR:
      style.display = data.vertical ? WY_DISPLAY_COLUMN : WY_DISPLAY_ROW;
      style.align_items = WY_ALIGN_CENTER;
      style.justify_content = data.vertical ? WY_JUSTIFY_END : WY_JUSTIFY_START;
      // Default extents apply only when the caller left that axis auto; an
      // explicit width/height remains authoritative.
      if (style.width.kind == WY_LENGTH_AUTO) {
        if (data.vertical) {
          SetLength(&style.width, WY_LENGTH_PX, 12.0f);
        } else {
          SetLength(&style.width, WY_LENGTH_PERCENT, 100.0f);
        }
      }
      if (style.height.kind == WY_LENGTH_AUTO) {
        if (data.vertical) {
          SetLength(&style.height, WY_LENGTH_PERCENT, 100.0f);
        } else {
          SetLength(&style.height, WY_LENGTH_PX, 12.0f);
        }
      }
      default_background(wy_color{0xE5, 0xE5, 0xE5, 0xFF});
      break;
    case WY_TYPE_SCROLLBAR: {
      style.display = WY_DISPLAY_BLOCK;
      const double thickness = EffectiveScrollbarThickness(data);
      if (data.vertical) {
        SetLength(&style.width, WY_LENGTH_PX, static_cast<float>(thickness));
        SetLength(&style.height, WY_LENGTH_PERCENT, 100.0f);
      } else {
        SetLength(&style.width, WY_LENGTH_PERCENT, 100.0f);
        SetLength(&style.height, WY_LENGTH_PX, static_cast<float>(thickness));
      }
      // A scrollbar's thickness is intrinsic geometry; flex layouts must not
      // collapse it to zero next to a full-width sibling.
      style.flex_shrink = 0.0f;
      // The default track is transparent; an explicit component/state style
      // background remains authoritative unless the track-color property is
      // set.
      if (data.scrollbar_track_color_set) {
        style.background = data.scrollbar_track_color;
      } else if (!data.background_set && !data.has_explicit_style && style.background.a == 0) {
        style.background = kScrollbarTrackColor;
      }
      if (data.scrollbar_radius >= 0.0) {
        const float radius = static_cast<float>(std::min(data.scrollbar_radius, thickness * 0.5));
        SetRadius(style.border_radius, radius);
      } else if (!data.has_explicit_style && !data.border_set && style.border_radius[0] == 0.0f &&
                 style.border_radius[1] == 0.0f && style.border_radius[2] == 0.0f &&
                 style.border_radius[3] == 0.0f) {
        SetRadius(style.border_radius, static_cast<float>(thickness * 0.5));
      }
      break;
    }
    case WY_TYPE_BUTTON:
    case WY_TYPE_ICON_BUTTON:
      style.display = WY_DISPLAY_ROW;
      style.align_items = WY_ALIGN_CENTER;
      style.justify_content = WY_JUSTIFY_CENTER;
      if (std::signbit(style.gap)) {
        // Negative zero marks an unspecified gap. An explicit style's gap is
        // authoritative, including an explicit zero; an unset state-style gap
        // inherits the explicit base or normal recipe gap, while a
        // default-created button keeps the intrinsic 6px content gap.
        if (data.has_explicit_style && data.explicit_style.has_value() &&
            !std::signbit(data.explicit_style->gap)) {
          style.gap = data.explicit_style->gap;
        } else if (data.state_styles[WY_STYLE_STATE_NORMAL].has_value() &&
                   !std::signbit(data.state_styles[WY_STYLE_STATE_NORMAL]->gap)) {
          style.gap = data.state_styles[WY_STYLE_STATE_NORMAL]->gap;
        } else {
          style.gap = 6.0f;
        }
      }
      default_background(wy_color{0xEF, 0xEF, 0xEF, 0xFF});
      default_border(wy_color{0x76, 0x76, 0x76, 0xFF});
      if (data.type_id == WY_TYPE_BUTTON && !data.has_explicit_style && !data.border_set &&
          style.border_radius[0] == 0.0f && style.border_radius[1] == 0.0f &&
          style.border_radius[2] == 0.0f && style.border_radius[3] == 0.0f) {
        SetRadius(style.border_radius,
                  data.border_radius > 0.0 ? static_cast<float>(data.border_radius) : 4.0f);
      }
      if (data.type_id == WY_TYPE_ICON_BUTTON) {
        // WY_PROP_SIZE supplies the intrinsic square icon-button extent when
        // the caller left width/height auto. Explicit layout styles still win.
        const float extent = static_cast<float>(data.size > 0.0 ? data.size : 36.0);
        if (style.width.kind == WY_LENGTH_AUTO) {
          SetLength(&style.width, WY_LENGTH_PX, extent);
        }
        if (style.height.kind == WY_LENGTH_AUTO) {
          SetLength(&style.height, WY_LENGTH_PX, extent);
        }
      }
      break;
    case WY_TYPE_CHECKBOX:
    case WY_TYPE_RADIO:
    case WY_TYPE_TOGGLE:
    case WY_TYPE_RANGE:
      style.display = WY_DISPLAY_ROW;
      style.align_items = WY_ALIGN_CENTER;
      if (std::signbit(style.gap)) {
        style.gap = 6.0f;
      }
      break;
    case WY_TYPE_INPUT:
      style.display = WY_DISPLAY_ROW;
      style.align_items = WY_ALIGN_CENTER;
      clip_children();
      default_background(wy_color{0xFF, 0xFF, 0xFF, 0xFF});
      default_border(wy_color{0x76, 0x76, 0x76, 0xFF});
      break;
    case WY_TYPE_TEXT_AREA:
      style.display = WY_DISPLAY_BLOCK;
      clip_children();
      default_background(wy_color{0xFF, 0xFF, 0xFF, 0xFF});
      default_border(wy_color{0x76, 0x76, 0x76, 0xFF});
      break;
    case WY_TYPE_BADGE:
      style.display = WY_DISPLAY_ROW;
      style.align_items = WY_ALIGN_CENTER;
      style.justify_content = WY_JUSTIFY_CENTER;
      if (style.min_width.kind == WY_LENGTH_AUTO) {
        SetLength(&style.min_width, WY_LENGTH_PX, 20.0f);
      }
      if (style.height.kind == WY_LENGTH_AUTO) {
        SetLength(&style.height, WY_LENGTH_PX, 20.0f);
      }
      if (style.border_radius[0] == 0.0f) {
        SetRadius(style.border_radius, 10.0f);
      }
      default_background(wy_color{0xEF, 0xEF, 0xEF, 0xFF});
      break;
    case WY_TYPE_SPINNER:
      style.display = WY_DISPLAY_BLOCK;
      SetLength(&style.width, WY_LENGTH_PX, static_cast<float>(data.size > 0.0 ? data.size : 28.0));
      SetLength(&style.height, WY_LENGTH_PX,
                static_cast<float>(data.size > 0.0 ? data.size : 28.0));
      break;
    case WY_TYPE_VIEW3D:
      style.display = WY_DISPLAY_BLOCK;
      clip_children();
      if (style.height.kind == WY_LENGTH_AUTO) {
        SetLength(&style.height, WY_LENGTH_PX, 240.0f);
      }
      break;
    case WY_TYPE_TERM:
      style.display = WY_DISPLAY_BLOCK;
      clip_children();
      default_background(wy_color{12, 12, 12, 255});
      if (style.height.kind == WY_LENGTH_AUTO) {
        SetLength(&style.height, WY_LENGTH_PX, 432.0f);
      }
      break;
    case WY_TYPE_MEDIA_VIEW:
      style.display = WY_DISPLAY_BLOCK;
      clip_children();
      if (style.height.kind == WY_LENGTH_AUTO) {
        SetLength(&style.height, WY_LENGTH_PX, 200.0f);
      }
      break;
    case WY_TYPE_TOOLTIP:
    case WY_TYPE_MODAL:
    case WY_TYPE_NOTIFICATION:
      style.display = data.open ? WY_DISPLAY_COLUMN : WY_DISPLAY_NONE;
      style.position = WY_POSITION_ABSOLUTE;
      if (data.type_id == WY_TYPE_TOOLTIP) {
        style.z_index = data.overlay_z != 0 ? static_cast<int32_t>(data.overlay_z) : 30;
        // Labels wrap to the viewport-derived width by default and remain
        // bounded on both axes; explicit width/height/max constraints win.
        if (style.max_width.kind == WY_LENGTH_AUTO) {
          SetLength(&style.max_width, WY_LENGTH_PERCENT, 100.0f);
        }
        if (style.max_height.kind == WY_LENGTH_AUTO) {
          SetLength(&style.max_height, WY_LENGTH_PERCENT, 100.0f);
        }
        style.overflow_x = WY_OVERFLOW_HIDDEN;
        style.overflow_y = WY_OVERFLOW_HIDDEN;
      } else if (data.type_id == WY_TYPE_MODAL) {
        style.z_index = data.overlay_z != 0 ? static_cast<int32_t>(data.overlay_z) : 40;
      } else {
        style.z_index = data.overlay_z != 0 ? static_cast<int32_t>(data.overlay_z) : 50;
      }
      if (data.type_id == WY_TYPE_MODAL || data.type_id == WY_TYPE_NOTIFICATION) {
        if (style.background.a == 0) {
          style.background = wy_color{32, 32, 32, 245};
        }
        if (style.padding[0] == 0.0f) {
          style.padding[0] = style.padding[1] = style.padding[2] = style.padding[3] = 12.0f;
        }
      }
      break;
    case WY_TYPE_POPUP:
      style.display = data.open ? WY_DISPLAY_COLUMN : WY_DISPLAY_NONE;
      style.position = WY_POSITION_ABSOLUTE;
      style.z_index = data.overlay_z != 0 ? static_cast<int32_t>(data.overlay_z) : 70;
      break;
    case WY_TYPE_CONTEXT_MENU:
      style.display = data.open ? WY_DISPLAY_BLOCK : WY_DISPLAY_NONE;
      style.position = WY_POSITION_ABSOLUTE;
      style.z_index = data.overlay_z != 0 ? static_cast<int32_t>(data.overlay_z) : 80;
      SetLength(&style.width, WY_LENGTH_PX, data.menu_width);
      SetLength(&style.height, WY_LENGTH_PX, data.menu_height);
      SetLength(&style.left, WY_LENGTH_PX, data.menu_x);
      SetLength(&style.top, WY_LENGTH_PX, data.menu_y);
      if (!data.has_explicit_style) {
        if (!data.background_set && style.background.a == 0) {
          style.background = wy_color{0xFF, 0xFF, 0xFF, 0xFF};
        }
        if (!data.border_set && style.border_width[0] == 0.0f && style.border_width[1] == 0.0f &&
            style.border_width[2] == 0.0f && style.border_width[3] == 0.0f) {
          style.border_color = wy_color{0x8A, 0x8A, 0x8A, 0xFF};
          style.border_width[0] = style.border_width[1] = style.border_width[2] =
              style.border_width[3] = 1.0f;
        }
        if (style.border_radius[0] == 0.0f && style.border_radius[1] == 0.0f &&
            style.border_radius[2] == 0.0f && style.border_radius[3] == 0.0f) {
          SetRadius(style.border_radius, 4.0f);
        }
        if (!data.padding_set && style.padding[0] == 0.0f && style.padding[1] == 0.0f &&
            style.padding[2] == 0.0f && style.padding[3] == 0.0f) {
          style.padding[0] = style.padding[1] = style.padding[2] = style.padding[3] = 4.0f;
        }
      }
      style.overflow_x = WY_OVERFLOW_HIDDEN;
      style.overflow_y = WY_OVERFLOW_HIDDEN;
      break;
    default:
      break;
  }
  if (data.padding_set) {
    SetPadding(style.padding, data.padding);
  }
  if (std::signbit(style.gap)) {
    style.gap = 0.0f;
  }
  if (data.margin_set) {
    SetMargin(style.margin, data.margin);
  }
  if (data.background_set) {
    style.background = data.background;
  }
  if (data.border_set) {
    style.border_color = data.border_color;
    style.border_width[0] = style.border_width[1] = style.border_width[2] = style.border_width[3] =
        static_cast<float>(data.border_width);
    SetRadius(style.border_radius, static_cast<float>(data.border_radius));
  }
  // An explicit display on a component (through the creation style or
  // wy_component_set_style) must win over the intrinsic row/column/block
  // display defaults. WY_DISPLAY_BLOCK is the wy_style_init default and means
  // the caller left display unset; WY_DISPLAY_NONE always wins so hidden
  // components collapse out of layout. A Container defaults to column but
  // respects any other explicit display, such as row for a horizontal bar.
  if (data.has_explicit_style && data.explicit_style.has_value()) {
    const int32_t explicit_display = data.explicit_style->display;
    if (explicit_display == WY_DISPLAY_NONE) {
      style.display = WY_DISPLAY_NONE;
    } else if (data.type_id == WY_TYPE_CONTAINER && explicit_display != WY_DISPLAY_BLOCK) {
      style.display = explicit_display;
    }
  }
  RefreshPaintFlags(*node);
}

namespace {

wy_node NearestComponentNode(wy_context* ctx, wy_node node) {
  for (uint32_t depth = 0; node != 0 && depth < 4096; ++depth) {
    if (DataFor(ctx, node) != nullptr) {
      return node;
    }
    const Node* current = FindNode(ctx, node);
    if (current == nullptr) {
      return 0;
    }
    node = current->parent;
  }
  return 0;
}

bool IsPassivePointerComponent(const Node& node, const ComponentData& data) {
  if ((node.a11y_flags & WY_A11Y_FOCUSABLE) != 0) {
    return false;
  }
  switch (data.type_id) {
    case WY_TYPE_BUTTON:
    case WY_TYPE_ICON_BUTTON:
    case WY_TYPE_CHECKBOX:
    case WY_TYPE_RADIO:
    case WY_TYPE_TOGGLE:
    case WY_TYPE_RANGE:
    case WY_TYPE_SCROLLBAR:
    case WY_TYPE_INPUT:
    case WY_TYPE_TEXT_AREA:
    case WY_TYPE_LIST:
    case WY_TYPE_SCROLL_AREA:
    case WY_TYPE_TOOLTIP:
    case WY_TYPE_MODAL:
    case WY_TYPE_NOTIFICATION:
    case WY_TYPE_VIEW3D:
    case WY_TYPE_TERM:
    case WY_TYPE_MEDIA_VIEW:
    case WY_TYPE_CONTEXT_MENU:
    case WY_TYPE_POPUP:
      return false;
    case WY_TYPE_TEXT:
      return !data.selectable;
    default:
      return true;
  }
}

// Default pointer handling belongs to the nearest interactive component.
// Paint-only descendants (for example an IconButton glyph Text component) must
// not swallow clicks meant for an interactive ancestor; hit testing and raw
// event propagation still target the deepest scene node.
wy_node NearestPointerComponentNode(wy_context* ctx, wy_node node) {
  wy_node first_component = 0;
  for (uint32_t depth = 0; node != 0 && depth < 4096; ++depth) {
    const Node* current = FindNode(ctx, node);
    if (current == nullptr) {
      return first_component;
    }
    ComponentData* data = DataFor(ctx, node);
    if (data != nullptr) {
      if (first_component == 0) {
        first_component = node;
      }
      if (!IsPassivePointerComponent(*current, *data)) {
        return node;
      }
    }
    node = current->parent;
  }
  return first_component;
}

wy_node NearestFocusableNode(wy_context* ctx, wy_node node) {
  for (uint32_t depth = 0; node != 0 && depth < 4096; ++depth) {
    const Node* current = FindNode(ctx, node);
    if (current == nullptr) {
      return 0;
    }
    if ((current->a11y_flags & WY_A11Y_FOCUSABLE) != 0 && current->enabled && current->visible) {
      return node;
    }
    node = current->parent;
  }
  return 0;
}

bool ChainContains(wy_context* ctx, wy_node node, wy_node ancestor) {
  for (uint32_t depth = 0; node != 0 && depth < 4096; ++depth) {
    if (node == ancestor) {
      return true;
    }
    const Node* current = FindNode(ctx, node);
    if (current == nullptr) {
      return false;
    }
    node = current->parent;
  }
  return false;
}

void ShiftSubtreeY(wy_context* ctx, wy_node node, float dy) {
  Node* current = FindNode(ctx, node);
  if (current == nullptr || dy == 0.0f) {
    return;
  }
  // Default viewport-centered modals and auto-stacked notifications stay fixed
  // to the scene viewport even when nested under a scrolled content subtree.
  if (ModalCentersInViewport(*current) || NotificationAxisAutoPlaced(*current, false)) {
    return;
  }
  current->layout.y += dy;
  for (wy_node child : current->children) {
    ShiftSubtreeY(ctx, child, dy);
  }
}

void ShiftSubtreeX(wy_context* ctx, wy_node node, float dx) {
  Node* current = FindNode(ctx, node);
  if (current == nullptr || dx == 0.0f) {
    return;
  }
  // Viewport-centered modals and auto-placed notifications stay fixed to the
  // scene viewport even when nested under horizontally scrolled content.
  if (ModalCentersInViewport(*current) || NotificationAxisAutoPlaced(*current, true)) {
    return;
  }
  current->layout.x += dx;
  for (wy_node child : current->children) {
    ShiftSubtreeX(ctx, child, dx);
  }
}

void SetPressedChain(wy_context* ctx, wy_node target, bool pressed) {
  for (uint32_t depth = 0; target != 0 && depth < 4096; ++depth) {
    Node* node = FindNode(ctx, target);
    if (node == nullptr) {
      break;
    }
    const wy_node parent = node->parent;
    ComponentData* data = DataFor(ctx, target);
    if (data != nullptr && data->pressed != pressed) {
      data->pressed = pressed;
      ApplyStateStyle(ctx, target, *data);
      if (data->type_id == WY_TYPE_SCROLLBAR) {
        SyncScrollbarComponent(ctx, target);
      }
      wy_value payload = wy_value_bool(pressed ? 1 : 0);
      DispatchComponentEvent(ctx, target, WY_EVENT_PRESSED_CHANGED, &payload, nullptr, nullptr, 0,
                             0);
    }
    target = parent;
  }
}

std::string MaskSecureText(const std::string& text) {
  std::string masked = text;
  for (char& character : masked) {
    if (character != '\n' && character != '\r' && character != '\t') {
      character = '*';
    }
  }
  return masked;
}

void RefreshCompositionDisplay(wy_context* ctx, wy_node component) {
  ComponentData* data = DataFor(ctx, component);
  if (data == nullptr || data->text_node == 0) {
    return;
  }
  Node* text_node = FindNode(ctx, data->text_node);
  if (text_node == nullptr) {
    return;
  }
  std::string shown = ComposeInputDisplayText(*data);
  if (data->secure) {
    shown = MaskSecureText(shown);
  }
  if (text_node->text != shown) {
    text_node->text = std::move(shown);
    MarkDirty(ctx, data->text_node);
  }
}

bool IsTextEditor(const ComponentData& data) {
  return data.type_id == WY_TYPE_INPUT || data.type_id == WY_TYPE_TEXT_AREA;
}

bool IsSelectableTextComponent(const ComponentData& data) {
  return data.type_id == WY_TYPE_TEXT && data.selectable;
}

bool IsTextSelectionComponent(const ComponentData& data) {
  return IsTextEditor(data) || IsSelectableTextComponent(data);
}

int32_t ClampTextOffset(int32_t offset, size_t size) {
  if (offset < 0) {
    return 0;
  }
  if (offset > static_cast<int32_t>(size)) {
    return static_cast<int32_t>(size);
  }
  return offset;
}

// Nearest text offset for a pointer position in scene coordinates. Uses the
// public text-metrics inverse against the painted text box, so caret placement
// matches the glyph layout the painter uses.
bool TextOffsetFromPointer(wy_context* ctx, wy_node component, float x, float y,
                           int32_t* out_offset) {
  Node* node = FindNode(ctx, component);
  ComponentData* data = DataFor(ctx, component);
  if (node == nullptr || data == nullptr || out_offset == nullptr ||
      !IsTextSelectionComponent(*data) || !node->enabled) {
    return false;
  }
  if (IsSelectableTextComponent(*data)) {
    float local_x = 0.0f;
    float local_y = 0.0f;
    if (!MapScenePointToNodeLayout(ctx, *node, x, y, &local_x, &local_y)) {
      return false;
    }
    wy_text_style style = wenyi::ToPublicTextStyle(*node);
    if (style.size <= 0.0f) {
      style.size = 16.0f;
    }
    const wy_rect viewport = TextContentViewport(*node);
    int32_t offset = 0;
    if (wy_text_offset_at(ctx, data->text.data(), static_cast<uint32_t>(data->text.size()), &style,
                          viewport.w, style.wrap, local_x - viewport.x, local_y - viewport.y,
                          &offset) != WY_OK) {
      return false;
    }
    *out_offset = ClampTextOffset(offset, data->text.size());
    return true;
  }
  const InputTextBox box = ResolveInputTextBox(ctx, *node, *data);
  if (!box.valid || box.text_node == nullptr) {
    return false;
  }
  float local_x = x;
  float local_y = y;
  if (!MapScenePointToNodeLayout(ctx, *box.text_node, x, y, &local_x, &local_y)) {
    return false;
  }
  int32_t offset = 0;
  if (wy_text_offset_at(ctx, data->text.data(), static_cast<uint32_t>(data->text.size()),
                        &box.style, box.width, box.style.wrap, local_x - box.origin.x,
                        local_y - box.origin.y, &offset) != WY_OK) {
    return false;
  }
  *out_offset = ClampTextOffset(offset, data->text.size());
  return true;
}

// Stores a collapsed caret or an anchored selection. Selection start/end stay
// ordered so editing actions can erase the range directly; caret keeps the
// moving end so shifted navigation can grow and shrink in either direction.
void SetTextCaret(wy_context* ctx, wy_node component, int32_t offset, int32_t anchor) {
  Node* node = FindNode(ctx, component);
  ComponentData* data = DataFor(ctx, component);
  if (node == nullptr || data == nullptr) {
    return;
  }
  offset = ClampTextOffset(offset, data->text.size());
  anchor = ClampTextOffset(anchor, data->text.size());
  data->caret = offset;
  data->selection_start = std::min(anchor, offset);
  data->selection_end = std::max(anchor, offset);
  data->text_reveal_caret = true;
  if (IsTextEditor(*data)) {
    RefreshInputCaretMetrics(ctx, *node, *data);
  } else {
    data->text_reveal_caret = false;
  }
  MarkPaintDirty(ctx, component);
  if (data->text_node != 0) {
    MarkPaintDirty(ctx, data->text_node);
  }
}

int32_t PreviousWordOffset(const std::string& text, int32_t offset) {
  int32_t index = std::clamp<int32_t>(offset, 0, static_cast<int32_t>(text.size()));
  auto is_space = [&](size_t position) {
    const char character = text[position];
    return character == ' ' || character == '\t' || character == '\n' || character == '\r';
  };
  while (index > 0 && is_space(static_cast<size_t>(index - 1))) {
    --index;
  }
  while (index > 0 && !is_space(static_cast<size_t>(index - 1))) {
    --index;
  }
  return index;
}

int32_t NextWordOffset(const std::string& text, int32_t offset) {
  const int32_t size = static_cast<int32_t>(text.size());
  int32_t index = std::clamp<int32_t>(offset, 0, size);
  auto is_space = [&](size_t position) {
    const char character = text[position];
    return character == ' ' || character == '\t' || character == '\n' || character == '\r';
  };
  while (index < size && !is_space(static_cast<size_t>(index))) {
    ++index;
  }
  while (index < size && is_space(static_cast<size_t>(index))) {
    ++index;
  }
  return index;
}

int32_t VerticalTextOffset(wy_context* ctx, wy_node component, ComponentData& data, int32_t offset,
                           bool down) {
  Node* node = FindNode(ctx, component);
  if (node == nullptr) {
    return offset;
  }
  wy_text_style style = {};
  float width = 0.0f;
  if (IsTextEditor(data)) {
    const InputTextBox box = ResolveInputTextBox(ctx, *node, data);
    if (!box.valid) {
      return offset;
    }
    style = box.style;
    width = box.width;
  } else {
    style = wenyi::ToPublicTextStyle(*node);
    if (style.size <= 0.0f) {
      style.size = 16.0f;
    }
    width = TextContentViewport(*node).w;
  }
  const int32_t clamped = ClampTextOffset(offset, data.text.size());
  wy_text_caret caret = {};
  caret.struct_size = sizeof(caret);
  if (wy_text_caret_at(ctx, data.text.data(), static_cast<uint32_t>(data.text.size()), &style,
                       width, style.wrap, clamped, &caret) != WY_OK) {
    return offset;
  }
  const float line_height = InputLineHeight(style);
  if (line_height <= 0.0f) {
    return offset;
  }
  const float target_y = down ? caret.y + line_height + 0.5f : std::max(0.0f, caret.y - 0.5f);
  int32_t result = offset;
  if (wy_text_offset_at(ctx, data.text.data(), static_cast<uint32_t>(data.text.size()), &style,
                        width, style.wrap, caret.x, target_y, &result) != WY_OK) {
    return offset;
  }
  return ClampTextOffset(result, data.text.size());
}

void ClearTextDrag(ComponentRuntime& runtime) {
  runtime.text_component = 0;
  runtime.text_anchor = -1;
}

void ClearRangeDrag(ComponentRuntime& runtime) {
  runtime.range_component = 0;
  runtime.range_pointer_id = -1;
  runtime.range_grab_x = 0.0f;
}

void InvokeWithSource(wy_context* ctx, wy_node component, uint32_t action, uint32_t source) {
  ComponentRuntime& runtime = Runtime(ctx);
  const uint32_t previous = runtime.activation_source;
  runtime.activation_source = source;
  wy_component_invoke(ctx, component, action, nullptr, 0, nullptr);
  runtime.activation_source = previous;
  (void)previous;
}

// Toggle exposes only WY_ACTION_TOGGLE in its component contract, while the
// other choice controls expose WY_ACTION_ACTIVATE.
void InvokeActivation(wy_context* ctx, wy_node component, uint32_t type_id, uint32_t source) {
  if (type_id == WY_TYPE_TOGGLE) {
    wy_component_invoke(ctx, component, WY_ACTION_TOGGLE, nullptr, 0, nullptr);
    return;
  }
  InvokeWithSource(ctx, component, WY_ACTION_ACTIVATE, source);
}

void InvokeSetValue(wy_context* ctx, wy_node component, double value) {
  wy_value argument = wy_value_f64(value);
  wy_component_invoke(ctx, component, WY_ACTION_SET_VALUE, &argument, 1, nullptr);
}

// Scrollbar pointer tracking maps against its host layout, which owns the thumb
// directly. Range uses its nested internal track geometry instead.
void UpdateSliderFromPointer(wy_context* ctx, wy_node component, float x, float y) {
  Node* node = FindNode(ctx, component);
  ComponentData* data = DataFor(ctx, component);
  if (node == nullptr || data == nullptr) {
    return;
  }
  float local_x = x;
  float local_y = y;
  if (!MapScenePointToNodeLayout(ctx, *node, x, y, &local_x, &local_y)) {
    return;
  }
  const double max_value = data->max_value > data->min_value ? data->max_value : 1.0;
  const double min_value = data->max_value > data->min_value ? data->min_value : 0.0;
  double fraction = 0.0;
  if (data->vertical) {
    if (node->layout.h > 0.0f) {
      fraction = (static_cast<double>(local_y) - node->layout.y) / node->layout.h;
    }
  } else if (node->layout.w > 0.0f) {
    fraction = (static_cast<double>(local_x) - node->layout.x) / node->layout.w;
  }
  fraction = std::clamp(fraction, 0.0, 1.0);
  double value = min_value + fraction * (max_value - min_value);
  // Scrollbar drags stay continuous: its default step drives increment/
  // decrement, not pointer tracking, otherwise a 0..1 scrollbar would jump
  // between the track ends.
  InvokeSetValue(ctx, component, value);
}

bool LayoutsIntersect(const wy_rect& first, const wy_rect& second) {
  return first.x < second.x + second.w && second.x < first.x + first.w &&
         first.y < second.y + second.h && second.y < first.y + first.h;
}

// A Range host may contain client-painted overlay children (a full-size Canvas
// or a decorative focus-ring container) layered over the internal track. A
// passive overlay that intersects the track belongs to the Range interaction
// surface, while a text label or an unrelated child outside the track remains
// a separate pointer target.
bool RangeOverlayStartsDrag(wy_context* ctx, wy_node component, const ComponentData& data,
                            wy_node target) {
  if (data.track_node == 0 || target == component) {
    return false;
  }
  const Node* track = FindNode(ctx, data.track_node);
  const Node* node = FindNode(ctx, target);
  if (track == nullptr || node == nullptr) {
    return false;
  }
  const Node* overlay_root = nullptr;
  for (uint32_t depth = 0; node != nullptr && depth < 4096; ++depth) {
    if (node->id == component || node->kind == WY_NODE_TEXT) {
      return false;
    }
    const ComponentData* node_data = DataFor(ctx, node->id);
    if (node_data != nullptr) {
      if (node_data->type_id == WY_TYPE_TEXT || !IsPassivePointerComponent(*node, *node_data)) {
        return false;
      }
    } else if ((node->a11y_flags & WY_A11Y_FOCUSABLE) != 0) {
      return false;
    }
    if (node->parent == component) {
      overlay_root = node;
      break;
    }
    node = FindNode(ctx, node->parent);
  }
  return overlay_root != nullptr && LayoutsIntersect(overlay_root->layout, track->layout);
}

bool RangeTargetStartsDrag(wy_context* ctx, wy_node component, const ComponentData& data,
                           wy_node target) {
  if (target == 0) {
    return false;
  }
  if (target == component) {
    return true;
  }
  if (data.track_node == 0) {
    return false;
  }
  if (target == data.track_node || IsDescendant(ctx, data.track_node, target)) {
    return true;
  }
  return RangeOverlayStartsDrag(ctx, component, data, target);
}

// Returns the scene-space thumb center for the current Range value using the
// internal track layout and thumb travel.
bool RangeThumbCenterX(wy_context* ctx, const ComponentData& data, const Node& node, float* out_x) {
  if (out_x == nullptr) {
    return false;
  }
  const Node* track = data.track_node != 0 ? FindNode(ctx, data.track_node) : &node;
  if (track == nullptr || track->layout.w <= 0.0f) {
    return false;
  }
  const Node* thumb = data.thumb_node != 0 ? FindNode(ctx, data.thumb_node) : nullptr;
  const float thumb_w = thumb != nullptr && thumb->layout.w > 0.0f
                            ? std::min(thumb->layout.w, track->layout.w)
                            : 0.0f;
  const float travel = track->layout.w - thumb_w;
  double fraction = 0.0;
  if (data.max_value > data.min_value) {
    fraction =
        std::clamp((data.value - data.min_value) / (data.max_value - data.min_value), 0.0, 1.0);
  }
  *out_x = track->layout.x + thumb_w * 0.5f + static_cast<float>(fraction) * travel;
  return true;
}

// Resolves the effective internal Range press target even when a paint-only
// overlay covers the track and thumb, preserving press-time thumb grab offset.
wy_node RangePressTarget(wy_context* ctx, const ComponentData& data, wy_node target, float x,
                         float y) {
  if (target == data.thumb_node) {
    return target;
  }
  if (data.track_node == 0 || target == data.track_node ||
      IsDescendant(ctx, data.track_node, target)) {
    return target;
  }
  const Node* track = FindNode(ctx, data.track_node);
  if (track == nullptr) {
    return target;
  }
  float track_x = 0.0f;
  float track_y = 0.0f;
  if (!MapScenePointToNodeLayout(ctx, *track, x, y, &track_x, &track_y)) {
    return target;
  }
  const wy_node internal = HitTestSceneNode(ctx, data.track_node, track_x, track_y);
  return internal != 0 ? internal : target;
}

// Maps the pointer onto the real Range track, accounting for the thumb travel
// and any press-time grab offset so grabbing a thumb never jumps.
bool UpdateRangeFromPointer(wy_context* ctx, wy_node component, float x, float grab_offset) {
  Node* node = FindNode(ctx, component);
  ComponentData* data = DataFor(ctx, component);
  if (node == nullptr || data == nullptr || !node->enabled) {
    return false;
  }
  const Node* track = data->track_node != 0 ? FindNode(ctx, data->track_node) : node;
  if (track == nullptr) {
    return false;
  }
  const Node* thumb = data->thumb_node != 0 ? FindNode(ctx, data->thumb_node) : nullptr;
  const float track_x = track->layout.x;
  const float track_w = track->layout.w;
  const float thumb_w = thumb != nullptr && thumb->layout.w > 0.0f && track_w > 0.0f
                            ? std::min(thumb->layout.w, track_w)
                            : 0.0f;
  const double pointer_x = static_cast<double>(x) - static_cast<double>(grab_offset);
  const double travel = static_cast<double>(track_w - thumb_w);
  double fraction = 0.0;
  if (travel > 0.5) {
    fraction =
        (pointer_x - (static_cast<double>(track_x) + static_cast<double>(thumb_w) * 0.5)) / travel;
  } else if (track_w > 0.0f) {
    fraction = (pointer_x - static_cast<double>(track_x)) / static_cast<double>(track_w);
  }
  fraction = std::clamp(fraction, 0.0, 1.0);
  const bool valid_range = data->max_value > data->min_value;
  const double min_value = valid_range ? data->min_value : 0.0;
  const double max_value = valid_range ? data->max_value : 1.0;
  double value = min_value;
  if (fraction >= 1.0) {
    value = max_value;
  } else if (fraction > 0.0) {
    value = min_value + fraction * (max_value - min_value);
    if (data->step > 0.0) {
      value = min_value + std::round((value - min_value) / data->step) * data->step;
      value = std::clamp(value, min_value, max_value);
    }
  }
  InvokeSetValue(ctx, component, value);
  return true;
}

wy_node NearestScrollableNode(wy_context* ctx, wy_node node) {
  for (uint32_t depth = 0; node != 0 && depth < 4096; ++depth) {
    ComponentData* data = DataFor(ctx, node);
    if (data != nullptr &&
        (data->type_id == WY_TYPE_SCROLL_AREA || data->type_id == WY_TYPE_LIST)) {
      return node;
    }
    const Node* current = FindNode(ctx, node);
    if (current == nullptr) {
      return 0;
    }
    node = current->parent;
  }
  return 0;
}

bool IsOverlayLayerType(uint32_t type_id) {
  return type_id == WY_TYPE_POPUP || type_id == WY_TYPE_MODAL || type_id == WY_TYPE_NOTIFICATION ||
         type_id == WY_TYPE_TOOLTIP || type_id == WY_TYPE_CONTEXT_MENU;
}

bool IsInteractiveOverlayType(uint32_t type_id) {
  return type_id == WY_TYPE_POPUP || type_id == WY_TYPE_MODAL || type_id == WY_TYPE_CONTEXT_MENU;
}

int64_t OverlayTypeDefaultZ(uint32_t type_id) {
  switch (type_id) {
    case WY_TYPE_TOOLTIP:
      return 30;
    case WY_TYPE_MODAL:
      return 40;
    case WY_TYPE_NOTIFICATION:
      return 50;
    case WY_TYPE_CONTEXT_MENU:
      return 80;
    case WY_TYPE_POPUP:
      return 70;
    default:
      return 0;
  }
}

int64_t EffectiveOverlayZ(const ComponentData& data) {
  return data.overlay_z != 0 ? data.overlay_z : OverlayTypeDefaultZ(data.type_id);
}

bool OverlayLayerIsTrappingData(const ComponentData& data) {
  if (data.type_id == WY_TYPE_MODAL) {
    return true;
  }
  return data.type_id == WY_TYPE_POPUP && (data.focus_trap || data.modal);
}

bool OverlayLayerLocksScrollData(const ComponentData& data) {
  if (data.type_id == WY_TYPE_MODAL || data.scroll_lock) {
    return true;
  }
  return data.type_id == WY_TYPE_POPUP && data.modal;
}

ComponentOverlayLayer* FindOverlayEntry(ComponentRuntime& runtime, wy_node id) {
  for (ComponentOverlayLayer& entry : runtime.overlay_layers) {
    if (entry.id == id) {
      return &entry;
    }
  }
  return nullptr;
}

bool OverlayEntryValid(const wy_context* ctx, const ComponentOverlayLayer& entry) {
  if (ctx == nullptr || FindNode(ctx, entry.id) == nullptr) {
    return false;
  }
  const ComponentData* data = DataFor(ctx, entry.id);
  return data != nullptr && data->open && IsOverlayLayerType(entry.type_id);
}

bool OverlayEntryAbove(int64_t z_a, uint64_t order_a, int64_t z_b, uint64_t order_b) {
  return z_a != z_b ? z_a > z_b : order_a > order_b;
}

void OverlayReleaseEntryLock(ComponentRuntime& runtime, ComponentOverlayLayer& entry) {
  if (entry.scroll_locked) {
    entry.scroll_locked = false;
    if (runtime.overlay_scroll_lock_depth > 0) {
      --runtime.overlay_scroll_lock_depth;
    }
  }
}

void CollectFocusableOverlayNodes(wy_context* ctx, wy_node id, wy_node skip,
                                  std::vector<wy_node>* out) {
  const Node* node = FindNode(ctx, id);
  if (node == nullptr || !node->visible || !node->enabled || !PresenceNodeInteractive(ctx, id)) {
    return;
  }
  if (id != skip && (node->a11y_flags & WY_A11Y_FOCUSABLE) != 0) {
    out->push_back(id);
  }
  for (wy_node child : node->children) {
    CollectFocusableOverlayNodes(ctx, child, skip, out);
  }
}

wy_node FirstOverlayFocusable(wy_context* ctx, wy_node id, const ComponentData& data) {
  std::vector<wy_node> candidates;
  try {
    if (!data.focusables.empty()) {
      for (wy_node handle : data.focusables) {
        const Node* node = FindNode(ctx, handle);
        if (node != nullptr && node->enabled && node->visible &&
            PresenceNodeInteractive(ctx, handle)) {
          candidates.push_back(handle);
        }
      }
    } else {
      CollectFocusableOverlayNodes(ctx, id, 0, &candidates);
    }
  } catch (...) {
    return 0;
  }
  for (wy_node candidate : candidates) {
    if (candidate != id) {
      return candidate;
    }
  }
  return 0;
}

bool OverlayFocusCandidateValid(wy_context* ctx, wy_node candidate, wy_node closing) {
  if (candidate == 0 || ctx == nullptr) {
    return false;
  }
  const Node* node = FindNode(ctx, candidate);
  if (node == nullptr || !node->alive || !node->enabled || !node->visible ||
      node->style.display == WY_DISPLAY_NONE || (node->a11y_flags & WY_A11Y_FOCUSABLE) == 0 ||
      !PresenceNodeInteractive(ctx, candidate)) {
    return false;
  }
  if (candidate == closing || IsDescendant(ctx, closing, candidate)) {
    return false;
  }
  return true;
}

void RestoreOverlayFocus(wy_context* ctx, wy_node closing, const ComponentData& data,
                         wy_node captured_return_focus, bool was_trapping) {
  const wy_node top_after = TopTrappingOverlayLayer(ctx);
  const wy_node current = ctx->focused;
  const bool current_invalid = current != 0 && FindNode(ctx, current) == nullptr;
  const bool focus_in_closed =
      current != 0 && (current == closing || IsDescendant(ctx, closing, current));
  const bool top_after_contains_focus =
      top_after != 0 && current != 0 &&
      (current == top_after || IsDescendant(ctx, top_after, current));
  if (top_after_contains_focus) {
    return;
  }
  if (!focus_in_closed && !current_invalid && current != 0 && top_after != 0) {
    return;
  }
  if (!focus_in_closed && !current_invalid && current != 0 && !was_trapping) {
    return;
  }
  const wy_node candidates[] = {data.return_focus, captured_return_focus,
                                data.return_focus_fallback};
  for (wy_node candidate : candidates) {
    if (OverlayFocusCandidateValid(ctx, candidate, closing)) {
      FocusNode(ctx, candidate);
      return;
    }
  }
  if (focus_in_closed || current_invalid) {
    FocusNode(ctx, 0);
  }
}

void OverlayFocusFirst(wy_context* ctx, wy_node id, ComponentData& data) {
  const wy_node target = FirstOverlayFocusable(ctx, id, data);
  if (target != 0) {
    FocusNode(ctx, target);
    return;
  }
  const Node* node = FindNode(ctx, id);
  if (node != nullptr && node->enabled && node->visible &&
      ((node->a11y_flags & WY_A11Y_FOCUSABLE) != 0 || OverlayLayerIsTrappingData(data))) {
    // A trapping layer with no focusable descendant still owns focus itself so
    // background keyboard/raw subscriptions cannot remain active underneath.
    FocusNode(ctx, id);
  }
}

void ApplyTextInput(wy_context* ctx, const DebugEvent& event) {
  if (OverlayBlocksTarget(ctx, ctx->focused)) {
    return;
  }
  const wy_node component = NearestComponentNode(ctx, ctx->focused);
  ComponentData* data = DataFor(ctx, component);
  if (data == nullptr || event.text.empty()) {
    return;
  }
  if (data->extension_ops != nullptr && data->extension_ops->text_input != nullptr) {
    data->extension_ops->text_input(ctx, component, *data, event.text);
    return;
  }
  if (data->read_only) {
    return;
  }
  if (data->type_id != WY_TYPE_INPUT && data->type_id != WY_TYPE_TEXT_AREA) {
    return;
  }
  wy_value text = wy_value_str(event.text.data(), static_cast<uint32_t>(event.text.size()));
  wy_component_invoke(ctx, component, WY_ACTION_COMMIT_TEXT, &text, 1, nullptr);
}

void ApplyTextEditing(wy_context* ctx, const DebugEvent& event) {
  if (OverlayBlocksTarget(ctx, ctx->focused)) {
    return;
  }
  const wy_node component = NearestComponentNode(ctx, ctx->focused);
  ComponentData* data = DataFor(ctx, component);
  if (data == nullptr) {
    return;
  }
  if (data->extension_ops != nullptr && data->extension_ops->text_editing != nullptr) {
    data->extension_ops->text_editing(ctx, component, *data, event.text);
    return;
  }
  if (data->type_id != WY_TYPE_INPUT && data->type_id != WY_TYPE_TEXT_AREA) {
    return;
  }
  data->composition_text = event.text;
  data->composition_start = event.composition_start;
  data->composition_end = event.composition_end;
  data->ime_active = !event.text.empty();
  data->text_reveal_caret = true;
  RefreshCompositionDisplay(ctx, component);
  if (Node* node = FindNode(ctx, component); node != nullptr) {
    RefreshInputCaretMetrics(ctx, *node, *data);
  }
}

void ApplyTextCandidates(wy_context* ctx, const DebugEvent& event) {
  if (OverlayBlocksTarget(ctx, ctx->focused)) {
    return;
  }
  const wy_node component = NearestComponentNode(ctx, ctx->focused);
  ComponentData* data = DataFor(ctx, component);
  if (data == nullptr) {
    return;
  }
  if (data->extension_ops != nullptr && data->extension_ops->text_candidates != nullptr) {
    data->extension_ops->text_candidates(ctx, component, *data, event.candidate_count,
                                         event.selected_candidate);
    return;
  }
  if (data->type_id != WY_TYPE_INPUT && data->type_id != WY_TYPE_TEXT_AREA) {
    return;
  }
  data->candidates = event.candidate_items;
  data->selected_candidate = event.selected_candidate;
  data->ime_active = event.candidate_count != 0;
}

int32_t PreviousTextOffset(const std::string& text, int32_t offset) {
  size_t index =
      static_cast<size_t>(std::clamp<int32_t>(offset, 0, static_cast<int32_t>(text.size())));
  const auto* bytes = reinterpret_cast<const unsigned char*>(text.data());
  if (index == 0) {
    return 0;
  }
  --index;
  while (index > 0 && (bytes[index] & 0xC0u) == 0x80u) {
    --index;
  }
  return static_cast<int32_t>(index);
}

int32_t NextTextOffset(const std::string& text, int32_t offset) {
  const size_t size = text.size();
  size_t index = static_cast<size_t>(std::clamp<int32_t>(offset, 0, static_cast<int32_t>(size)));
  const auto* bytes = reinterpret_cast<const unsigned char*>(text.data());
  if (index >= size) {
    return static_cast<int32_t>(size);
  }
  ++index;
  while (index < size && (bytes[index] & 0xC0u) == 0x80u) {
    ++index;
  }
  return static_cast<int32_t>(index);
}

void SetEditorCaret(wy_context* ctx, wy_node component, int32_t offset) {
  wy_value argument = wy_value_i64(offset);
  (void)wy_component_invoke(ctx, component, WY_ACTION_SET_CARET, &argument, 1, nullptr);
}

bool ReplaceEditorSelection(wy_context* ctx, wy_node component, ComponentData& data, int32_t start,
                            int32_t end, const char* insertion, uint32_t length) {
  if (data.read_only || start < 0 || end < start || end > static_cast<int32_t>(data.text.size())) {
    return false;
  }
  wy_value selection[2] = {wy_value_i64(start), wy_value_i64(end)};
  if (wy_component_invoke(ctx, component, WY_ACTION_SET_SELECTION, selection, 2, nullptr) !=
      WY_OK) {
    return false;
  }
  wy_value replacement = wy_value_str(insertion, length);
  return wy_component_invoke(ctx, component, WY_ACTION_COMMIT_TEXT, &replacement, 1, nullptr) ==
         WY_OK;
}

// Native desktop and mobile soft keyboards deliver delete/backspace as key
// events rather than committed text. Route those keys through the same
// selection/commit actions as typing so single-line filtering, maximum length,
// undo snapshots, caret reveal, metrics and semantic text events stay unified.
bool HandleTextEditorKey(wy_context* ctx, wy_node component, ComponentData& data,
                         const DebugEvent& event) {
  const bool editor = IsTextEditor(data);
  const bool selectable_text = IsSelectableTextComponent(data);
  if (!editor && !selectable_text) {
    return false;
  }
  const bool editable = editor && !data.read_only;
  const int32_t size = static_cast<int32_t>(data.text.size());
  const int32_t selection_start = std::clamp<int32_t>(data.selection_start, 0, size);
  const int32_t selection_end = std::clamp<int32_t>(data.selection_end, 0, size);
  const int32_t caret = std::clamp<int32_t>(data.caret, 0, size);
  const bool has_selection = selection_start < selection_end;
  const bool shift = (event.modifiers & WY_MOD_SHIFT) != 0;
  const bool word = (event.modifiers & (WY_MOD_CTRL | WY_MOD_SUPER)) != 0;
  const bool shortcut =
      (event.modifiers & (WY_MOD_CTRL | WY_MOD_SUPER)) != 0 && (event.modifiers & WY_MOD_ALT) == 0;
  auto apply_selection = [&](int32_t anchor, int32_t focus) {
    SetTextCaret(ctx, component, focus, anchor);
    wy_value payload = wy_value_i64(data.selection_start);
    DispatchComponentEvent(ctx, component, WY_EVENT_SELECTION_CHANGED, &payload, nullptr, nullptr,
                           0, 0);
  };
  auto selection_anchor = [&]() {
    if (!has_selection) {
      return caret;
    }
    return caret <= selection_start ? selection_end : selection_start;
  };
  auto selection_moving_end = [&]() {
    if (!has_selection) {
      return caret;
    }
    return caret <= selection_start ? selection_start : selection_end;
  };

  if (shortcut) {
    if (event.repeat) {
      // Clipboard/selection/undo shortcuts are edge-triggered; holding the
      // key must not repeat destructive edits or copy/cut again.
      return true;
    }
    int32_t key = event.key;
    if (key >= 'A' && key <= 'Z') {
      key = key - 'A' + 'a';
    }
    if (!shift) {
      switch (key) {
        case 'a': {
          wy_value selection[2] = {wy_value_i64(0), wy_value_i64(size)};
          (void)wy_component_invoke(ctx, component, WY_ACTION_SET_SELECTION, selection, 2, nullptr);
          return true;
        }
        case 'c':
          (void)wy_component_invoke(ctx, component, WY_ACTION_COPY, nullptr, 0, nullptr);
          return true;
        case 'x':
          if (editable) {
            (void)wy_component_invoke(ctx, component, WY_ACTION_CUT, nullptr, 0, nullptr);
          }
          return true;
        case 'v':
          if (editable) {
            (void)wy_component_invoke(ctx, component, WY_ACTION_PASTE, nullptr, 0, nullptr);
          }
          return true;
        case 'z':
          if (editable) {
            (void)wy_component_invoke(ctx, component, WY_ACTION_UNDO, nullptr, 0, nullptr);
          }
          return true;
        case 'y':
          if (editable) {
            (void)wy_component_invoke(ctx, component, WY_ACTION_REDO, nullptr, 0, nullptr);
          }
          return true;
        default:
          break;
      }
    } else if ((key == 'z' || key == 'Z') && editable) {
      (void)wy_component_invoke(ctx, component, WY_ACTION_REDO, nullptr, 0, nullptr);
      return true;
    }
  }

  switch (event.key) {
    case WY_KEY_BACKSPACE:
      if (!editable) {
        return true;
      }
      if (has_selection) {
        (void)ReplaceEditorSelection(ctx, component, data, selection_start, selection_end, "", 0);
      } else if (caret > 0) {
        const int32_t start = PreviousTextOffset(data.text, caret);
        (void)ReplaceEditorSelection(ctx, component, data, start, caret, "", 0);
      }
      return true;
    case WY_KEY_DELETE:
      if (!editable) {
        return true;
      }
      if (has_selection) {
        (void)ReplaceEditorSelection(ctx, component, data, selection_start, selection_end, "", 0);
      } else if (caret < size) {
        const int32_t end = NextTextOffset(data.text, caret);
        (void)ReplaceEditorSelection(ctx, component, data, caret, end, "", 0);
      }
      return true;
    case WY_KEY_LEFT:
    case WY_KEY_RIGHT: {
      const bool left = event.key == WY_KEY_LEFT;
      if (!shift) {
        int32_t target = caret;
        if (has_selection) {
          target = left ? selection_start : selection_end;
        } else if (left) {
          target =
              word ? PreviousWordOffset(data.text, caret) : PreviousTextOffset(data.text, caret);
        } else {
          target = word ? NextWordOffset(data.text, caret) : NextTextOffset(data.text, caret);
        }
        SetEditorCaret(ctx, component, target);
        return true;
      }
      const int32_t anchor = selection_anchor();
      const int32_t moving = has_selection ? selection_moving_end()
                                           : (caret <= selection_start ? selection_start : caret);
      int32_t target = moving;
      if (left) {
        target =
            word ? PreviousWordOffset(data.text, moving) : PreviousTextOffset(data.text, moving);
      } else {
        target = word ? NextWordOffset(data.text, moving) : NextTextOffset(data.text, moving);
      }
      apply_selection(anchor, target);
      return true;
    }
    case WY_KEY_HOME:
    case WY_KEY_END: {
      const bool multiline =
          (data.type_id == WY_TYPE_TEXT_AREA && data.multiline) || selectable_text;
      int32_t moving = shift ? (has_selection ? selection_moving_end() : caret) : caret;
      int32_t target = event.key == WY_KEY_HOME ? 0 : size;
      if (multiline) {
        if (event.key == WY_KEY_HOME) {
          const size_t newline = data.text.rfind('\n', static_cast<size_t>(moving) == 0
                                                           ? std::string::npos
                                                           : static_cast<size_t>(moving - 1));
          target = newline == std::string::npos ? 0 : static_cast<int32_t>(newline + 1);
        } else {
          const size_t newline = data.text.find('\n', static_cast<size_t>(moving));
          target = newline == std::string::npos ? size : static_cast<int32_t>(newline);
        }
      }
      if (shift) {
        apply_selection(selection_anchor(), target);
      } else {
        SetEditorCaret(ctx, component, target);
      }
      return true;
    }
    case WY_KEY_UP:
    case WY_KEY_DOWN: {
      const bool multiline =
          (data.type_id == WY_TYPE_TEXT_AREA && data.multiline) || selectable_text;
      if (!multiline) {
        return false;
      }
      const int32_t moving = shift ? (has_selection ? selection_moving_end() : caret) : caret;
      const int32_t target =
          VerticalTextOffset(ctx, component, data, moving, event.key == WY_KEY_DOWN);
      if (shift) {
        apply_selection(selection_anchor(), target);
      } else if (has_selection) {
        SetEditorCaret(ctx, component, target);
      } else if (target != caret) {
        SetEditorCaret(ctx, component, target);
      }
      return true;
    }
    default:
      return false;
  }
}

void MoveContextMenuSelection(wy_context* ctx, wy_node menu, int32_t direction) {
  ComponentData* data = DataFor(ctx, menu);
  if (data == nullptr || data->type_id != WY_TYPE_CONTEXT_MENU) {
    return;
  }
  const int32_t count = static_cast<int32_t>(data->menu_items.size());
  if (count <= 0) {
    return;
  }
  auto selectable = [&](int32_t index) {
    if (index < 0 || index >= count) {
      return false;
    }
    return (data->menu_items[static_cast<size_t>(index)].flags &
            (WY_DATA_ITEM_FLAG_DISABLED | WY_DATA_ITEM_FLAG_SEPARATOR)) == 0;
  };
  if (direction == -2 || direction == 2) {
    if (direction == -2) {
      for (int32_t index = 0; index < count; ++index) {
        if (selectable(index)) {
          SetContextMenuSelection(ctx, menu, index);
          return;
        }
      }
    } else {
      for (int32_t index = count - 1; index >= 0; --index) {
        if (selectable(index)) {
          SetContextMenuSelection(ctx, menu, index);
          return;
        }
      }
    }
    return;
  }
  const int32_t step = direction < 0 ? -1 : 1;
  int32_t index = static_cast<int32_t>(data->selected_index);
  if (index < 0) {
    index = step > 0 ? -1 : count;
  }
  for (int32_t probe = 0; probe < count; ++probe) {
    index = (index + step + count) % count;
    if (selectable(index)) {
      SetContextMenuSelection(ctx, menu, index);
      return;
    }
  }
}

void HandleKeyInput(wy_context* ctx, const DebugEvent& event, bool stopped) {
  if (event.type != WY_EVENT_KEY_DOWN) {
    return;
  }
  const wy_node top_layer = TopInteractiveOverlayLayer(ctx);
  ComponentData* top_data = DataFor(ctx, top_layer);
  if (event.key == WY_KEY_ESCAPE && top_layer != 0 && top_data != nullptr) {
    if (top_data->type_id == WY_TYPE_CONTEXT_MENU) {
      (void)OverlayRequestClose(ctx, top_layer, WY_OVERLAY_DISMISS_REASON_ESCAPE,
                                kOverlayCloseEventDismissed, true, true);
      return;
    }
    if (top_data->close_on_escape) {
      const OverlayCloseEvent close_event = top_data->type_id == WY_TYPE_MODAL
                                                ? kOverlayCloseEventCanceled
                                                : kOverlayCloseEventDismissed;
      (void)OverlayRequestClose(ctx, top_layer, WY_OVERLAY_DISMISS_REASON_ESCAPE, close_event, true,
                                true);
      return;
    }
    if (top_data->type_id == WY_TYPE_MODAL || top_data->modal || top_data->focus_trap) {
      return;
    }
  }
  const wy_node active_menu = ActiveContextMenu(ctx);
  if (active_menu != 0 && (top_layer == 0 || top_layer == active_menu)) {
    ComponentData* menu_data = DataFor(ctx, active_menu);
    switch (event.key) {
      case WY_KEY_DOWN:
        MoveContextMenuSelection(ctx, active_menu, 1);
        return;
      case WY_KEY_UP:
        MoveContextMenuSelection(ctx, active_menu, -1);
        return;
      case WY_KEY_HOME:
        MoveContextMenuSelection(ctx, active_menu, -2);
        return;
      case WY_KEY_END:
        MoveContextMenuSelection(ctx, active_menu, 2);
        return;
      case WY_KEY_ENTER:
      case WY_KEY_SPACE:
        if (!event.repeat && menu_data != nullptr) {
          if (menu_data->selected_index < 0) {
            for (size_t index = 0; index < menu_data->menu_items.size(); ++index) {
              if ((menu_data->menu_items[index].flags &
                   (WY_DATA_ITEM_FLAG_DISABLED | WY_DATA_ITEM_FLAG_SEPARATOR)) == 0) {
                SetContextMenuSelection(ctx, active_menu, static_cast<int32_t>(index));
                break;
              }
            }
          }
          if (!ActivateContextMenuSelection(ctx, active_menu) && menu_data->selected_index >= 0) {
            (void)ActivateContextMenuItem(ctx, active_menu,
                                          static_cast<uint32_t>(menu_data->selected_index));
          }
        }
        return;
      case WY_KEY_TAB:
        if (!event.repeat) {
          (void)OverlayRequestClose(ctx, active_menu, WY_OVERLAY_DISMISS_REASON_PROGRAMMATIC,
                                    kOverlayCloseEventDismissed, true, true);
        }
        return;
      default:
        break;
    }
  }
  if (top_layer != 0 && top_data != nullptr &&
      (top_data->type_id == WY_TYPE_MODAL || top_data->modal || top_data->focus_trap) &&
      ctx->focused != top_layer && !IsDescendant(ctx, top_layer, ctx->focused)) {
    return;
  }
  const wy_node focused_component = NearestComponentNode(ctx, ctx->focused);
  ComponentData* data = DataFor(ctx, focused_component);
  if (focused_component != 0 && !PresenceNodeInteractive(ctx, ctx->focused)) {
    return;
  }
  if (!stopped && data != nullptr && data->extension_ops != nullptr &&
      data->extension_ops->key_event != nullptr &&
      data->extension_ops->key_event(ctx, focused_component, *data, event)) {
    return;
  }
  if (!stopped && data != nullptr && !(event.modifiers & WY_MOD_ALT) &&
      IsTextSelectionComponent(*data)) {
    if (HandleTextEditorKey(ctx, focused_component, *data, event)) {
      return;
    }
  }
  if (!stopped && data != nullptr && event.key == WY_KEY_ENTER &&
      data->type_id == WY_TYPE_TEXT_AREA && data->multiline) {
    // Enter in a multiline TextArea commits a real line feed at the caret via
    // the same action path as typed text (selection replacement, max length,
    // undo history, composition clearing, event dispatch and scroll reveal).
    wy_value newline = wy_value_str("\n", 1);
    wy_component_invoke(ctx, focused_component, WY_ACTION_COMMIT_TEXT, &newline, 1, nullptr);
    return;
  }
  if (CompositeHandleKeyEvent(ctx, event, ctx->focused)) {
    return;
  }
  if (event.repeat) {
    return;
  }
  if (data == nullptr) {
    return;
  }
  if (data->type_id == WY_TYPE_MODAL && data->open && event.key == WY_KEY_ENTER) {
    wy_component_invoke(ctx, focused_component, WY_ACTION_CONFIRM, nullptr, 0, nullptr);
    return;
  }
  if (event.key == WY_KEY_ENTER || event.key == WY_KEY_SPACE) {
    if (data->type_id == WY_TYPE_BUTTON || data->type_id == WY_TYPE_ICON_BUTTON ||
        data->type_id == WY_TYPE_CHECKBOX || data->type_id == WY_TYPE_RADIO ||
        data->type_id == WY_TYPE_TOGGLE) {
      InvokeActivation(ctx, focused_component, data->type_id, WY_ACTIVATION_KEY);
    } else if (data->trigger_overlay != 0) {
      ToggleTriggeredOverlay(ctx, focused_component);
    }
    return;
  }
  if (data->type_id == WY_TYPE_RANGE || data->type_id == WY_TYPE_SCROLLBAR) {
    if (event.key == WY_KEY_LEFT || event.key == WY_KEY_DOWN) {
      wy_component_invoke(ctx, focused_component, WY_ACTION_DECREMENT, nullptr, 0, nullptr);
    } else if (event.key == WY_KEY_RIGHT || event.key == WY_KEY_UP) {
      wy_component_invoke(ctx, focused_component, WY_ACTION_INCREMENT, nullptr, 0, nullptr);
    }
    return;
  }
  if (data->type_id == WY_TYPE_TEXT_AREA &&
      (event.key == WY_KEY_PAGE_UP || event.key == WY_KEY_PAGE_DOWN)) {
    const Node* node = FindNode(ctx, ctx->focused);
    const double page =
        node != nullptr && node->layout.h > 0.0f ? static_cast<double>(node->layout.h) : 80.0;
    ScrollTextAreaBy(ctx, ctx->focused, event.key == WY_KEY_PAGE_DOWN ? page : -page);
    return;
  }
  const wy_node lock_layer = TopScrollLockOverlayLayer(ctx);
  const bool scroll_locked_out =
      lock_layer != 0 && ctx->focused != lock_layer && !IsDescendant(ctx, lock_layer, ctx->focused);
  const wy_node selected_scrollable =
      scroll_locked_out ? 0 : NearestScrollableNode(ctx, ctx->focused);
  if (!stopped && selected_scrollable != 0) {
    const ComponentData* scroll_data = DataFor(ctx, selected_scrollable);
    if (scroll_data != nullptr && scroll_data->type_id == WY_TYPE_LIST &&
        HandleListKeyboardSelection(ctx, selected_scrollable, event.key)) {
      return;
    }
  }
  const wy_node scrollable = selected_scrollable;
  if (scrollable != 0) {
    double delta = 0.0;
    const double page = data->viewport_extent > 0.0 ? data->viewport_extent : 100.0;
    switch (event.key) {
      case WY_KEY_PAGE_UP:
        delta = -page;
        break;
      case WY_KEY_PAGE_DOWN:
        delta = page;
        break;
      case WY_KEY_HOME:
        delta = -1.0e12;
        break;
      case WY_KEY_END:
        delta = 1.0e12;
        break;
      case WY_KEY_UP:
        delta = -40.0;
        break;
      case WY_KEY_DOWN:
        delta = 40.0;
        break;
      default:
        return;
    }
    wy_value argument = wy_value_f64(delta);
    wy_component_invoke(ctx, scrollable, WY_ACTION_SCROLL_BY, &argument, 1, nullptr);
  }
}

void ActivateOnPointer(wy_context* ctx, wy_node component, const DebugEvent& event) {
  ComponentData* data = DataFor(ctx, component);
  if (data == nullptr || !PresenceNodeInteractive(ctx, component)) {
    return;
  }
  switch (data->type_id) {
    case WY_TYPE_BUTTON:
    case WY_TYPE_ICON_BUTTON:
    case WY_TYPE_CHECKBOX:
    case WY_TYPE_RADIO:
    case WY_TYPE_TOGGLE:
      InvokeActivation(ctx, component, data->type_id, WY_ACTIVATION_POINTER);
      break;
    case WY_TYPE_NOTIFICATION:
      wy_component_invoke(ctx, component, WY_ACTION_HIDE, nullptr, 0, nullptr);
      break;
    case WY_TYPE_LIST: {
      Node* node = FindNode(ctx, component);
      if (node == nullptr || data->item_count <= 0) {
        break;
      }
      int64_t index = -1;
      const wy_node target_host = ListHostAndRowForTarget(ctx, event.target, &index);
      if (target_host != component || index < 0) {
        float local_x = 0.0f;
        float local_y = 0.0f;
        if (!MapScenePointToNodeLayout(ctx, *node, event.x, event.y, &local_x, &local_y)) {
          break;
        }
        const double relative = static_cast<double>(local_y - node->layout.y) + data->offset;
        if (data->variable_height) {
          auto row_height_at = [&](int64_t row) {
            double height = data->item_height > 0.0 ? data->item_height : 24.0;
            if (data->has_provider && data->provider.item != nullptr) {
              wy_data_item item = {};
              item.struct_size = WY_DATA_ITEM_MIN_SIZE;
              if (data->provider.item(data->provider.user, static_cast<uint32_t>(row), &item) ==
                      WY_OK &&
                  item.height > 0.0f) {
                height = static_cast<double>(item.height);
              }
            }
            return std::max(1.0, height);
          };
          double cursor = 0.0;
          for (int64_t row = 0; row < data->item_count; ++row) {
            const double height = row_height_at(row);
            if (relative < cursor + height) {
              index = row;
              break;
            }
            cursor += height;
          }
          if (index < 0) {
            index = data->item_count - 1;
          }
        } else {
          const double height = data->item_height > 0.0 ? data->item_height : 24.0;
          index = static_cast<int64_t>(std::floor(relative / height));
          index = std::clamp<int64_t>(index, 0, data->item_count - 1);
        }
      }
      if (index < 0 || ListItemIsDisabled(ctx, component, index)) {
        break;
      }
      wy_value argument = wy_value_index(index);
      wy_component_invoke(ctx, component, WY_ACTION_SELECT_INDEX, &argument, 1, nullptr);
      break;
    }
    default:
      break;
  }
  const ComponentData* current = DataFor(ctx, component);
  if (current != nullptr && current->trigger_overlay != 0 && current->type_id != WY_TYPE_BUTTON &&
      current->type_id != WY_TYPE_ICON_BUTTON && current->type_id != WY_TYPE_CHECKBOX &&
      current->type_id != WY_TYPE_RADIO && current->type_id != WY_TYPE_TOGGLE) {
    ToggleTriggeredOverlay(ctx, component);
  }
}

struct ScrollMetrics {
  bool eligible = false;
  double viewport = 0.0;
  double content = 0.0;
  double max_offset = 0.0;
  double offset = 0.0;
  double span = 0.0;
};

ScrollMetrics ScrollMetricsFor(wy_context* ctx, ComponentData& data, const Node& node) {
  ScrollMetrics metrics;
  switch (data.type_id) {
    case WY_TYPE_TEXT_AREA: {
      if (!data.multiline || data.text_node == 0) {
        return metrics;
      }
      Node* text_node = FindNode(ctx, data.text_node);
      if (text_node == nullptr) {
        return metrics;
      }
      const float inner_height =
          std::max(0.0f, node.layout.h - node.style.border_width[0] - node.style.border_width[2] -
                             node.style.padding[0] - node.style.padding[2]);
      const double viewport = static_cast<double>(inner_height);
      const double content = std::max(0.0, static_cast<double>(text_node->layout.h));
      metrics.eligible = true;
      metrics.viewport = viewport;
      metrics.content = content;
      if (viewport <= 0.0 || content <= viewport + 0.5) {
        metrics.max_offset = 0.0;
        metrics.offset = 0.0;
        metrics.span = std::max(viewport, content);
        return metrics;
      }
      metrics.max_offset = content - viewport;
      metrics.offset = std::clamp(static_cast<double>(data.text_scroll_y), 0.0, metrics.max_offset);
      metrics.span = content;
      return metrics;
    }
    case WY_TYPE_LIST:
    case WY_TYPE_SCROLL_AREA: {
      const bool horizontal = data.type_id == WY_TYPE_SCROLL_AREA && !data.vertical;
      const double layout_extent = static_cast<double>(horizontal ? node.layout.w : node.layout.h);
      const double viewport = data.viewport_extent > 0.0 ? data.viewport_extent : layout_extent;
      const double content = std::max(0.0, data.content_extent);
      const double max_offset = std::max(0.0, data.max_offset);
      metrics.eligible = true;
      metrics.viewport = viewport;
      metrics.content = content;
      metrics.max_offset = max_offset;
      metrics.offset = std::clamp(data.offset, 0.0, max_offset);
      metrics.span = std::max(content, std::max(viewport, viewport + max_offset));
      return metrics;
    }
    default:
      return metrics;
  }
}

bool IsInternalScrollbarNode(const ComponentData& data, wy_node target) {
  return target != 0 &&
         (target == data.scrollbar_track_node || target == data.scrollbar_thumb_node);
}

bool IsNativeScrollable(const ComponentData& data) {
  return data.type_id == WY_TYPE_TEXT_AREA || data.type_id == WY_TYPE_LIST ||
         data.type_id == WY_TYPE_SCROLL_AREA;
}

bool UpdateIndicatorNode(wy_context* ctx, const Node& host, Node* node, const wy_rect& rect,
                         wy_color background, float radius, bool visible) {
  if (node == nullptr) {
    return false;
  }
  bool changed = false;
  if (node->visible != visible) {
    node->visible = visible;
    changed = true;
  }
  if (!visible) {
    if (changed) {
      MarkPaintDirty(ctx, node->id);
    }
    return changed;
  }
  const float content_x = host.layout.x + host.style.border_width[3] + host.style.padding[3];
  const float content_y = host.layout.y + host.style.border_width[0] + host.style.padding[0];
  const float left = rect.x - content_x;
  const float top = rect.y - content_y;
  wy_style& style = node->style;
  auto set_length = [&](wy_length& length, int32_t kind, float value) {
    if (length.kind != kind || length.value != value) {
      length.kind = kind;
      length.value = value;
      changed = true;
    }
  };
  if (style.position != WY_POSITION_ABSOLUTE) {
    style.position = WY_POSITION_ABSOLUTE;
    changed = true;
  }
  if (style.display != WY_DISPLAY_BLOCK) {
    style.display = WY_DISPLAY_BLOCK;
    changed = true;
  }
  set_length(style.left, WY_LENGTH_PX, left);
  set_length(style.top, WY_LENGTH_PX, top);
  set_length(style.width, WY_LENGTH_PX, rect.w);
  set_length(style.height, WY_LENGTH_PX, rect.h);
  if (style.background.r != background.r || style.background.g != background.g ||
      style.background.b != background.b || style.background.a != background.a) {
    style.background = background;
    changed = true;
  }
  if (style.border_radius[0] != radius || style.border_radius[1] != radius ||
      style.border_radius[2] != radius || style.border_radius[3] != radius) {
    for (int corner = 0; corner < 4; ++corner) {
      style.border_radius[corner] = radius;
    }
    changed = true;
  }
  if (node->layout.x != rect.x || node->layout.y != rect.y || node->layout.w != rect.w ||
      node->layout.h != rect.h) {
    node->layout = rect;
    changed = true;
  }
  if (changed) {
    RefreshPaintFlags(*node);
    MarkPaintDirty(ctx, node->id);
  }
  return changed;
}

bool ScrollTextAreaNodeBy(wy_context* ctx, wy_node area_node, double delta) {
  if (ctx == nullptr || area_node == 0 || !std::isfinite(delta)) {
    return false;
  }
  ComponentData* data = DataFor(ctx, area_node);
  Node* node = FindNode(ctx, area_node);
  if (data == nullptr || node == nullptr || data->type_id != WY_TYPE_TEXT_AREA ||
      !data->multiline) {
    return false;
  }
  const InputTextBox box = ResolveInputTextBox(ctx, *node, *data);
  if (!box.valid || box.text_node == nullptr) {
    return false;
  }
  const float inner_height =
      std::max(0.0f, node->layout.h - node->style.border_width[0] - node->style.border_width[2] -
                         node->style.padding[0] - node->style.padding[2]);
  const float content_height = std::max(0.0f, box.text_node->layout.h);
  if (content_height <= inner_height + 0.5f) {
    return false;
  }
  const double max_offset = static_cast<double>(content_height - inner_height);
  const double next = std::clamp(static_cast<double>(data->text_scroll_y) + delta, 0.0, max_offset);
  data->text_reveal_caret = false;
  data->text_scroll_y = static_cast<float>(next);
  SyncTextEditorScroll(ctx, area_node, *data, false);
  MeasureInputCaretMetrics(ctx, *node, *data);
  PublishComponentImeMetrics(ctx, area_node, *data);
  MarkPaintDirty(ctx, area_node);
  SyncScrollIndicators(ctx);
  return true;
}

bool SetScrollableOffsetAbsolute(wy_context* ctx, wy_node component, ComponentData& data,
                                 double target) {
  if (ctx == nullptr || component == 0 || !std::isfinite(target)) {
    return false;
  }
  if (data.type_id == WY_TYPE_TEXT_AREA) {
    Node* node = FindNode(ctx, component);
    if (node == nullptr) {
      return false;
    }
    const InputTextBox box = ResolveInputTextBox(ctx, *node, data);
    if (!box.valid || box.text_node == nullptr) {
      return false;
    }
    const float inner_height =
        std::max(0.0f, node->layout.h - node->style.border_width[0] - node->style.border_width[2] -
                           node->style.padding[0] - node->style.padding[2]);
    const float content_height = std::max(0.0f, box.text_node->layout.h);
    if (content_height <= inner_height + 0.5f) {
      return false;
    }
    const double max_offset = static_cast<double>(content_height - inner_height);
    const double clamped = std::clamp(target, 0.0, max_offset);
    data.text_reveal_caret = false;
    data.text_scroll_y = static_cast<float>(clamped);
    SyncTextEditorScroll(ctx, component, data, false);
    MeasureInputCaretMetrics(ctx, *node, data);
    PublishComponentImeMetrics(ctx, component, data);
    MarkPaintDirty(ctx, component);
    SyncScrollIndicatorComponent(ctx, component);
    return true;
  }
  if (data.type_id == WY_TYPE_LIST || data.type_id == WY_TYPE_SCROLL_AREA) {
    wy_value argument = wy_value_f64(target);
    const wy_status status =
        wy_component_invoke(ctx, component, WY_ACTION_SCROLL_TO, &argument, 1, nullptr);
    if (status != WY_OK) {
      return false;
    }
    return true;
  }
  return false;
}

bool UpdateScrollbarThumbDrag(wy_context* ctx, wy_node component, ComponentData& data,
                              const DebugEvent& event) {
  Node* node = FindNode(ctx, component);
  Node* track = FindNode(ctx, data.scrollbar_track_node);
  Node* thumb = FindNode(ctx, data.scrollbar_thumb_node);
  if (node == nullptr || track == nullptr || thumb == nullptr) {
    return false;
  }
  const bool horizontal = data.type_id == WY_TYPE_SCROLL_AREA && !data.vertical;
  const float track_extent = horizontal ? track->layout.w : track->layout.h;
  const float thumb_extent = horizontal ? thumb->layout.w : thumb->layout.h;
  const double travel = static_cast<double>(track_extent - thumb_extent);
  if (travel <= 0.5) {
    return false;
  }
  float local_x = 0.0f;
  float local_y = 0.0f;
  if (!MapScenePointToNodeLayout(ctx, *node, event.x, event.y, &local_x, &local_y)) {
    return false;
  }
  const ComponentRuntime& runtime = Runtime(ctx);
  const float pointer = (horizontal ? local_x : local_y) - runtime.scrollbar_grab_axis;
  const double track_origin = horizontal ? track->layout.x : track->layout.y;
  const double fraction =
      std::clamp((static_cast<double>(pointer) - track_origin) / travel, 0.0, 1.0);
  const ScrollMetrics metrics = ScrollMetricsFor(ctx, data, *node);
  if (!metrics.eligible || metrics.max_offset <= 0.0) {
    return false;
  }
  return SetScrollableOffsetAbsolute(ctx, component, data, fraction * metrics.max_offset);
}

float PointerDragSlop(const DebugEvent& event) {
  return event.pointer_type == WY_POINTER_TYPE_TOUCH || event.pointer_type == WY_POINTER_TYPE_PEN
             ? 8.0f
             : 4.0f;
}

double SteadyNowSeconds() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

double PointerEventSeconds(const DebugEvent& event) {
  return std::isfinite(event.timestamp) && event.timestamp > 0.0 ? event.timestamp
                                                                 : SteadyNowSeconds();
}

void CancelScrollFling(ComponentRuntime& runtime) {
  runtime.scroll_fling_component = 0;
  runtime.scroll_fling_velocity = 0.0;
}

bool PointInsideExpandedRect(float x, float y, const wy_rect& rect, float padding) {
  return x >= rect.x - padding && x <= rect.x + rect.w + padding && y >= rect.y - padding &&
         y <= rect.y + rect.h + padding;
}

// Touch scrollbars use the shared default thickness but accept a wider finger
// target near the host edge. Without changing the indicator style, a touch
// slightly outside the painted pill resolves to the same track/thumb.
bool ResolveTouchScrollbarHit(wy_context* ctx, const DebugEvent& event, wy_node hit,
                              wy_node* out_component, wy_node* out_target) {
  if (ctx == nullptr || out_component == nullptr || out_target == nullptr ||
      (event.pointer_type != WY_POINTER_TYPE_TOUCH && event.pointer_type != WY_POINTER_TYPE_PEN)) {
    return false;
  }
  wy_node node_id = hit;
  for (uint32_t depth = 0; node_id != 0 && depth < 4096; ++depth) {
    ComponentData* data = DataFor(ctx, node_id);
    Node* host = FindNode(ctx, node_id);
    if (data != nullptr && host != nullptr &&
        (data->type_id == WY_TYPE_SCROLL_AREA || data->type_id == WY_TYPE_LIST ||
         data->type_id == WY_TYPE_TEXT_AREA)) {
      Node* track = FindNode(ctx, data->scrollbar_track_node);
      Node* thumb = FindNode(ctx, data->scrollbar_thumb_node);
      if (track != nullptr && thumb != nullptr && track->visible && thumb->visible &&
          track->layout.w > 0.0f && track->layout.h > 0.0f) {
        float local_x = 0.0f;
        float local_y = 0.0f;
        if (MapScenePointToNodeLayout(ctx, *host, event.x, event.y, &local_x, &local_y) &&
            PointInsideExpandedRect(local_x, local_y, track->layout, 10.0f)) {
          *out_component = node_id;
          *out_target = PointInsideExpandedRect(local_x, local_y, thumb->layout, 10.0f)
                            ? data->scrollbar_thumb_node
                            : data->scrollbar_track_node;
          return true;
        }
      }
    }
    const Node* current = FindNode(ctx, node_id);
    if (current == nullptr) {
      break;
    }
    node_id = current->parent;
  }
  return false;
}

wy_node NearestDragScrollable(wy_context* ctx, wy_node target, bool* out_horizontal) {
  if (out_horizontal != nullptr) {
    *out_horizontal = false;
  }
  wy_node node_id = target;
  for (uint32_t depth = 0; node_id != 0 && depth < 4096; ++depth) {
    ComponentData* data = DataFor(ctx, node_id);
    Node* node = FindNode(ctx, node_id);
    if (data != nullptr && node != nullptr &&
        (data->type_id == WY_TYPE_SCROLL_AREA || data->type_id == WY_TYPE_LIST)) {
      const ScrollMetrics metrics = ScrollMetricsFor(ctx, *data, *node);
      if (metrics.eligible && metrics.max_offset > 0.01) {
        if (out_horizontal != nullptr) {
          *out_horizontal = data->type_id == WY_TYPE_SCROLL_AREA && !data->vertical;
        }
        return node_id;
      }
    }
    if (node == nullptr) {
      break;
    }
    node_id = node->parent;
  }
  return 0;
}

}  // namespace

namespace {

bool IsTriggerOverlayType(uint32_t type_id) {
  return type_id == WY_TYPE_POPUP || type_id == WY_TYPE_MODAL || type_id == WY_TYPE_NOTIFICATION;
}

wy_node EffectiveOverlayAnchor(const ComponentData& data) {
  if (data.overlay_point_placement) {
    return 0;
  }
  return data.anchor != 0 ? data.anchor : data.trigger;
}

void SetTriggerExpandedState(wy_context* ctx, wy_node trigger, bool expanded) {
  if (ctx == nullptr || trigger == 0) {
    return;
  }
  Node* node = FindNode(ctx, trigger);
  if (node == nullptr) {
    return;
  }
  const uint32_t previous = node->a11y_flags;
  if (expanded) {
    node->a11y_flags |= WY_A11Y_EXPANDED;
  } else {
    node->a11y_flags &= ~static_cast<uint32_t>(WY_A11Y_EXPANDED);
  }
  if (node->a11y_flags != previous) {
    A11yNotifyStructure(ctx, trigger);
  }
}

void SyncTriggerPopupA11y(wy_context* ctx, wy_node trigger, wy_node overlay, bool attached) {
  if (ctx == nullptr || trigger == 0) {
    return;
  }
  Node* node = FindNode(ctx, trigger);
  if (node == nullptr) {
    return;
  }
  const uint32_t previous = node->a11y_flags;
  bool relation_changed = false;
  NodeA11yRelations* relations = node->extras != nullptr ? &node->extras->a11y_relations : nullptr;
  if (attached) {
    node->a11y_flags |= static_cast<uint32_t>(WY_A11Y_HAS_POPUP);
    if (relations != nullptr && !relations->controls_explicit) {
      if (relations->controls != overlay || !relations->controls_auto) {
        relations->controls = overlay;
        relations->controls_auto = true;
        relation_changed = true;
      }
    }
    if (relation_changed && ctx->app.components != nullptr) {
      ctx->app.components->has_a11y_relations = true;
    }
  } else {
    node->a11y_flags &= ~static_cast<uint32_t>(WY_A11Y_HAS_POPUP);
    if (relations != nullptr && relations->controls_auto) {
      relations->controls = 0;
      relations->controls_auto = false;
      relation_changed = true;
    }
  }
  if (node->a11y_flags != previous || relation_changed) {
    A11yNotifyStructure(ctx, trigger);
  }
}

void ClearTriggerA11y(wy_context* ctx, wy_node trigger) {
  if (ctx == nullptr || trigger == 0) {
    return;
  }
  Node* node = FindNode(ctx, trigger);
  if (node == nullptr) {
    return;
  }
  const uint32_t previous = node->a11y_flags;
  bool relation_changed = false;
  node->a11y_flags &= ~static_cast<uint32_t>(WY_A11Y_EXPANDED | WY_A11Y_HAS_POPUP);
  if (node->extras != nullptr && node->extras->a11y_relations.controls_auto) {
    node->extras->a11y_relations.controls = 0;
    node->extras->a11y_relations.controls_auto = false;
    relation_changed = true;
  }
  if (node->a11y_flags != previous || relation_changed) {
    A11yNotifyStructure(ctx, trigger);
  }
}

void DispatchTriggerChangedEvent(wy_context* ctx, wy_node overlay, wy_node trigger) {
  if (ctx == nullptr || overlay == 0 || FindNode(ctx, overlay) == nullptr) {
    return;
  }
  wy_value payload = wy_value_i64(static_cast<int64_t>(trigger));
  DispatchComponentEvent(ctx, overlay, WY_EVENT_TRIGGER_CHANGED, &payload, nullptr, nullptr, 0, 0);
}

void MarkOverlayAnchorChanged(wy_context* ctx, wy_node overlay, ComponentData& data) {
  // An explicit trigger binding change ends WY_ACTION_OPEN_AT point mode so
  // effective-anchor fallback applies again.
  data.overlay_point_placement = false;
  data.placement_cache.valid = false;
  if (data.type_id == WY_TYPE_POPUP) {
    MarkDirty(ctx, overlay);
  }
}

OverlayCloseEvent TriggerCloseEventForType(uint32_t type_id) {
  return type_id == WY_TYPE_MODAL ? kOverlayCloseEventCanceled : kOverlayCloseEventDismissed;
}

void UnbindOverlayTrigger(wy_context* ctx, wy_node overlay, ComponentData& data, bool emit_event) {
  const wy_node trigger = data.trigger;
  if (trigger == 0) {
    return;
  }
  data.trigger = 0;
  if (ComponentData* trigger_data = DataFor(ctx, trigger);
      trigger_data != nullptr && trigger_data->trigger_overlay == overlay) {
    trigger_data->trigger_overlay = 0;
  }
  SyncTriggerA11y(ctx, overlay, trigger);
  MarkOverlayAnchorChanged(ctx, overlay, data);
  if (emit_event) {
    DispatchTriggerChangedEvent(ctx, overlay, 0);
  }
}

}  // namespace

void SyncTriggerA11y(wy_context* ctx, wy_node overlay, wy_node trigger) {
  if (ctx == nullptr || trigger == 0) {
    return;
  }
  const ComponentData* data = DataFor(ctx, overlay);
  const bool attached =
      data != nullptr && data->trigger == trigger && IsTriggerOverlayType(data->type_id);
  SetTriggerExpandedState(ctx, trigger, attached && data->open);
  SyncTriggerPopupA11y(ctx, trigger, overlay, attached);
}

void ClearOverlayTrigger(wy_context* ctx, wy_node overlay, bool emit_event) {
  if (ctx == nullptr || overlay == 0) {
    return;
  }
  ComponentData* data = DataFor(ctx, overlay);
  if (data == nullptr) {
    return;
  }
  UnbindOverlayTrigger(ctx, overlay, *data, emit_event);
}

wy_status SetOverlayTrigger(wy_context* ctx, wy_node overlay, wy_node trigger) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ComponentData* overlay_data = DataFor(ctx, overlay);
  if (overlay_data == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (!IsTriggerOverlayType(overlay_data->type_id)) {
    return WY_ERR_UNSUPPORTED;
  }
  if (trigger == 0) {
    ClearOverlayTrigger(ctx, overlay, true);
    return WY_OK;
  }
  if (FindNode(ctx, trigger) == nullptr || DataFor(ctx, trigger) == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (overlay_data->trigger == trigger) {
    if (ComponentData* trigger_data = DataFor(ctx, trigger); trigger_data != nullptr) {
      trigger_data->trigger_overlay = overlay;
    }
    SyncTriggerA11y(ctx, overlay, trigger);
    return WY_OK;
  }
  if (trigger == overlay || IsDescendant(ctx, overlay, trigger)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  // Replacing this overlay's trigger emits one final TRIGGER_CHANGED below.
  UnbindOverlayTrigger(ctx, overlay, *overlay_data, false);
  for (int retry = 0; retry < 8; ++retry) {
    overlay_data = DataFor(ctx, overlay);
    ComponentData* trigger_data = DataFor(ctx, trigger);
    if (overlay_data == nullptr || trigger_data == nullptr || FindNode(ctx, overlay) == nullptr ||
        FindNode(ctx, trigger) == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    if (!IsTriggerOverlayType(overlay_data->type_id)) {
      return WY_ERR_UNSUPPORTED;
    }
    if (trigger == overlay || IsDescendant(ctx, overlay, trigger)) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    const wy_node previous_overlay = trigger_data->trigger_overlay;
    if (previous_overlay == 0 || previous_overlay == overlay) {
      trigger_data->trigger_overlay = 0;
      break;
    }
    ComponentData* previous_data = DataFor(ctx, previous_overlay);
    if (previous_data == nullptr || previous_data->trigger != trigger) {
      trigger_data->trigger_overlay = 0;
      break;
    }
    // Last-wins rebind: detach the trigger from the previous overlay without
    // closing it, clear expanded, and notify the previous overlay first.
    previous_data->trigger = 0;
    trigger_data->trigger_overlay = 0;
    SyncTriggerA11y(ctx, previous_overlay, trigger);
    MarkOverlayAnchorChanged(ctx, previous_overlay, *previous_data);
    DispatchTriggerChangedEvent(ctx, previous_overlay, 0);
  }
  overlay_data = DataFor(ctx, overlay);
  ComponentData* trigger_data = DataFor(ctx, trigger);
  if (overlay_data == nullptr || trigger_data == nullptr || FindNode(ctx, overlay) == nullptr ||
      FindNode(ctx, trigger) == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (!IsTriggerOverlayType(overlay_data->type_id)) {
    return WY_ERR_UNSUPPORTED;
  }
  if (trigger_data->trigger_overlay != 0 && trigger_data->trigger_overlay != overlay) {
    const wy_node stale_overlay = trigger_data->trigger_overlay;
    if (ComponentData* stale_data = DataFor(ctx, stale_overlay);
        stale_data != nullptr && stale_data->trigger == trigger) {
      stale_data->trigger = 0;
      MarkOverlayAnchorChanged(ctx, stale_overlay, *stale_data);
    }
    trigger_data->trigger_overlay = 0;
  }
  overlay_data->trigger = trigger;
  trigger_data->trigger_overlay = overlay;
  MarkOverlayAnchorChanged(ctx, overlay, *overlay_data);
  SyncTriggerA11y(ctx, overlay, trigger);
  DispatchTriggerChangedEvent(ctx, overlay, trigger);
  return WY_OK;
}

void ToggleTriggeredOverlay(wy_context* ctx, wy_node trigger) {
  if (ctx == nullptr || trigger == 0) {
    return;
  }
  Node* trigger_node = FindNode(ctx, trigger);
  ComponentData* trigger_data = DataFor(ctx, trigger);
  if (trigger_node == nullptr || trigger_data == nullptr) {
    return;
  }
  if (!trigger_node->enabled || (trigger_node->a11y_flags & WY_A11Y_DISABLED) != 0) {
    return;
  }
  const wy_node overlay_id = trigger_data->trigger_overlay;
  if (overlay_id == 0) {
    return;
  }
  ComponentData* overlay_data = DataFor(ctx, overlay_id);
  if (overlay_data == nullptr || !IsTriggerOverlayType(overlay_data->type_id)) {
    trigger_data = DataFor(ctx, trigger);
    if (trigger_data != nullptr) {
      trigger_data->trigger_overlay = 0;
    }
    SetTriggerExpandedState(ctx, trigger, false);
    return;
  }
  if (overlay_data->trigger != trigger) {
    return;
  }
  if (!overlay_data->open) {
    if (overlay_data->return_focus == 0 && overlay_data->captured_return_focus == 0) {
      // Effective fallback return focus; the public return_focus property is
      // never overwritten by trigger activation.
      overlay_data->captured_return_focus = trigger;
    }
    OpenOverlayComponent(ctx, overlay_id, overlay_data->type_id);
    return;
  }
  (void)OverlayRequestClose(ctx, overlay_id, WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE,
                            TriggerCloseEventForType(overlay_data->type_id), true, true);
}

bool OverlayTriggerActivationAllowed(wy_context* ctx, wy_node target) {
  if (ctx == nullptr || target == 0) {
    return false;
  }
  const wy_node top = TopTrappingOverlayLayer(ctx);
  if (top == 0) {
    return false;
  }
  const ComponentData* data = DataFor(ctx, top);
  if (data == nullptr || data->trigger == 0) {
    return false;
  }
  return target == data->trigger || IsDescendant(ctx, data->trigger, target);
}

namespace {

template <typename Predicate>
wy_node TopOverlayLayerWhere(wy_context* ctx, Predicate predicate) {
  if (ctx == nullptr || ctx->app.components == nullptr) {
    return 0;
  }
  ComponentRuntime& runtime = *ctx->app.components;
  wy_node best = 0;
  int64_t best_z = 0;
  uint64_t best_order = 0;
  for (const ComponentOverlayLayer& entry : runtime.overlay_layers) {
    if (!OverlayEntryValid(ctx, entry)) {
      continue;
    }
    const ComponentData* data = DataFor(ctx, entry.id);
    if (data == nullptr || !predicate(*data, entry)) {
      continue;
    }
    const int64_t z = EffectiveOverlayZ(*data);
    if (best == 0 || OverlayEntryAbove(z, entry.order, best_z, best_order)) {
      best = entry.id;
      best_z = z;
      best_order = entry.order;
    }
  }
  return best;
}

uint32_t OverlayDismissPolicyFor(const ComponentData& data) {
  uint32_t policy = 0;
  if (data.type_id == WY_TYPE_CONTEXT_MENU) {
    policy |= WY_OVERLAY_DISMISS_POLICY_ESCAPE | WY_OVERLAY_DISMISS_POLICY_OUTSIDE_POINTER;
  } else {
    if (data.close_on_escape) {
      policy |= WY_OVERLAY_DISMISS_POLICY_ESCAPE;
    }
    if (data.close_on_backdrop) {
      policy |= WY_OVERLAY_DISMISS_POLICY_OUTSIDE_POINTER;
    }
  }
  if (data.close_on_focus_loss) {
    policy |= WY_OVERLAY_DISMISS_POLICY_FOCUS_LOSS;
  }
  if (IsInteractiveOverlayType(data.type_id)) {
    policy |= WY_OVERLAY_DISMISS_POLICY_ANCESTOR_CLOSE;
  }
  return policy;
}

}  // namespace

wy_node TopOpenPopup(wy_context* ctx) {
  return TopOverlayLayerWhere(ctx, [](const ComponentData& data, const ComponentOverlayLayer&) {
    return data.type_id == WY_TYPE_POPUP;
  });
}

wy_node TopTrappingPopup(wy_context* ctx) {
  return TopOverlayLayerWhere(ctx, [](const ComponentData& data, const ComponentOverlayLayer&) {
    return data.type_id == WY_TYPE_POPUP && (data.focus_trap || data.modal);
  });
}

wy_node TopInteractiveOverlayLayer(wy_context* ctx) {
  return TopOverlayLayerWhere(ctx, [](const ComponentData& data, const ComponentOverlayLayer&) {
    return IsInteractiveOverlayType(data.type_id);
  });
}

wy_node TopTrappingOverlayLayer(wy_context* ctx) {
  return TopOverlayLayerWhere(ctx, [](const ComponentData& data, const ComponentOverlayLayer&) {
    return OverlayLayerIsTrappingData(data);
  });
}

wy_node TopScrollLockOverlayLayer(wy_context* ctx) {
  return TopOverlayLayerWhere(ctx, [](const ComponentData& data, const ComponentOverlayLayer&) {
    return OverlayLayerLocksScrollData(data);
  });
}

bool OverlayLayerIsTrapping(const wy_context* ctx, wy_node id) {
  const ComponentData* data = DataFor(ctx, id);
  return data != nullptr && data->open && IsOverlayLayerType(data->type_id) &&
         OverlayLayerIsTrappingData(*data);
}

void OverlayEnsureTrapFocus(wy_context* ctx, wy_node id) {
  if (ctx == nullptr || id == 0) {
    return;
  }
  ComponentData* data = DataFor(ctx, id);
  if (data == nullptr || !data->open || !IsOverlayLayerType(data->type_id) ||
      !OverlayLayerIsTrappingData(*data)) {
    return;
  }
  if (ctx->focused == id || (ctx->focused != 0 && IsDescendant(ctx, id, ctx->focused))) {
    return;
  }
  OverlayFocusFirst(ctx, id, *data);
}

bool OverlayLayerIsModal(const wy_context* ctx, wy_node id) {
  const ComponentData* data = DataFor(ctx, id);
  if (data == nullptr || !data->open || !IsOverlayLayerType(data->type_id)) {
    return false;
  }
  return data->type_id == WY_TYPE_MODAL || (data->type_id == WY_TYPE_POPUP && data->modal);
}

uint32_t OverlayScrollLockDepth(const wy_context* ctx) {
  if (ctx == nullptr || ctx->app.components == nullptr) {
    return 0;
  }
  return ctx->app.components->overlay_scroll_lock_depth;
}

bool OverlayLayerOpened(wy_context* ctx, wy_node id, uint32_t type_id) {
  if (ctx == nullptr || ctx->app.components == nullptr || id == 0) {
    return false;
  }
  ComponentRuntime& runtime = *ctx->app.components;
  ComponentData* data = DataFor(ctx, id);
  if (data == nullptr) {
    return false;
  }
  if (!IsOverlayLayerType(type_id)) {
    type_id = data->type_id;
  }
  try {
    ComponentOverlayLayer* existing = FindOverlayEntry(runtime, id);
    if (existing == nullptr) {
      ComponentOverlayLayer entry;
      entry.id = id;
      entry.type_id = type_id;
      entry.order = runtime.next_overlay_order++;
      entry.z_index = EffectiveOverlayZ(*data);
      runtime.overlay_layers.push_back(entry);
    } else {
      existing->type_id = type_id;
      existing->z_index = EffectiveOverlayZ(*data);
    }
  } catch (...) {
    SetStructuredError(ctx, WY_ERR_OUT_OF_MEMORY, "overlay layer allocation failed",
                       WY_DOMAIN_COMPONENT, 1, 2, "overlay.layer");
    return false;
  }
  SyncOverlayLayerState(ctx, id);
  return FindOverlayEntry(runtime, id) != nullptr;
}

void OverlayLayerClosed(wy_context* ctx, wy_node id) {
  if (ctx == nullptr || ctx->app.components == nullptr || id == 0) {
    return;
  }
  ComponentRuntime& runtime = *ctx->app.components;
  for (size_t index = 0; index < runtime.overlay_layers.size(); ++index) {
    if (runtime.overlay_layers[index].id != id) {
      continue;
    }
    OverlayReleaseEntryLock(runtime, runtime.overlay_layers[index]);
    runtime.overlay_layers.erase(runtime.overlay_layers.begin() + static_cast<ptrdiff_t>(index));
    return;
  }
}

void SyncOverlayLayerState(wy_context* ctx, wy_node id) {
  if (ctx == nullptr || ctx->app.components == nullptr || id == 0) {
    return;
  }
  ComponentRuntime& runtime = *ctx->app.components;
  ComponentData* data = DataFor(ctx, id);
  if (data == nullptr || !IsOverlayLayerType(data->type_id)) {
    return;
  }
  ComponentOverlayLayer* entry = FindOverlayEntry(runtime, id);
  if (entry == nullptr) {
    if (data->open) {
      (void)OverlayLayerOpened(ctx, id, data->type_id);
    }
    return;
  }
  entry->type_id = data->type_id;
  entry->z_index = EffectiveOverlayZ(*data);
  const bool should_lock = data->open && OverlayLayerLocksScrollData(*data);
  if (should_lock != entry->scroll_locked) {
    if (should_lock) {
      ++runtime.overlay_scroll_lock_depth;
    } else if (runtime.overlay_scroll_lock_depth > 0) {
      --runtime.overlay_scroll_lock_depth;
    }
    entry->scroll_locked = should_lock;
  }
  if (!data->open) {
    OverlayReleaseEntryLock(runtime, *entry);
    const wy_node erase_id = entry->id;
    runtime.overlay_layers.erase(
        std::remove_if(
            runtime.overlay_layers.begin(), runtime.overlay_layers.end(),
            [&](const ComponentOverlayLayer& candidate) { return candidate.id == erase_id; }),
        runtime.overlay_layers.end());
  }
}

bool OverlayComponentIsInert(const wy_context* ctx, wy_node id) {
  const wy_node top = TopTrappingOverlayLayer(const_cast<wy_context*>(ctx));
  if (top == 0) {
    return false;
  }
  return id != top && !IsDescendant(ctx, top, id);
}

bool OverlayBlocksTarget(wy_context* ctx, wy_node target) {
  const wy_node top = TopTrappingOverlayLayer(ctx);
  if (top == 0) {
    return false;
  }
  return target == 0 || (target != top && !IsDescendant(ctx, top, target));
}

void OverlayLayerInfoFill(const wy_context* ctx, const ComponentData& data, wy_overlay_layer* out) {
  if (out == nullptr) {
    return;
  }
  out->struct_size = WY_OVERLAY_LAYER_MIN_SIZE;
  out->type_id = data.type_id;
  out->last_dismiss_reason = data.last_dismiss_reason;
  out->dismiss_policy = OverlayDismissPolicyFor(data);
  out->anchor = EffectiveOverlayAnchor(data);
  out->return_focus = data.return_focus != 0 ? data.return_focus : data.captured_return_focus;
  out->return_focus_fallback = data.return_focus_fallback;
  out->z_index = EffectiveOverlayZ(data);
  out->rank = -1;
  out->order = 0;
  out->flags = 0;
  out->component = 0;
  if (ctx == nullptr || ctx->app.components == nullptr) {
    return;
  }
  const ComponentRuntime& runtime = *ctx->app.components;
  out->scroll_lock_depth = runtime.overlay_scroll_lock_depth;
  if (data.open) {
    out->flags |= WY_OVERLAY_LAYER_FLAG_OPEN;
  }
  if (data.type_id == WY_TYPE_MODAL || (data.type_id == WY_TYPE_POPUP && data.modal)) {
    out->flags |= WY_OVERLAY_LAYER_FLAG_MODAL;
  }
  if (data.focus_trap) {
    out->flags |= WY_OVERLAY_LAYER_FLAG_FOCUS_TRAP;
  }
}

bool OverlayLayerInfo(wy_context* ctx, wy_node id, wy_overlay_layer* out) {
  if (ctx == nullptr || out == nullptr) {
    return false;
  }
  ComponentData* data = DataFor(ctx, id);
  if (data == nullptr || !IsOverlayLayerType(data->type_id)) {
    return false;
  }
  OverlayLayerInfoFill(ctx, *data, out);
  out->component = id;
  if (ctx->app.components == nullptr) {
    return true;
  }
  const ComponentRuntime& runtime = *ctx->app.components;
  const ComponentOverlayLayer* self = nullptr;
  for (const ComponentOverlayLayer& entry : runtime.overlay_layers) {
    if (entry.id == id) {
      self = &entry;
      break;
    }
  }
  if (self == nullptr || !data->open) {
    return true;
  }
  out->order = self->order;
  out->z_index = self->z_index;
  int32_t rank = 0;
  for (const ComponentOverlayLayer& entry : runtime.overlay_layers) {
    if (!OverlayEntryValid(ctx, entry) || entry.id == id) {
      continue;
    }
    if (entry.z_index < self->z_index ||
        (entry.z_index == self->z_index && entry.order < self->order)) {
      ++rank;
    }
  }
  out->rank = rank;
  if (self->scroll_locked) {
    out->flags |= WY_OVERLAY_LAYER_FLAG_SCROLL_LOCK;
  }
  if (TopOverlayLayerWhere(
          ctx, [](const ComponentData&, const ComponentOverlayLayer&) { return true; }) == id) {
    out->flags |= WY_OVERLAY_LAYER_FLAG_TOPMOST;
  }
  if (TopTrappingOverlayLayer(ctx) == id) {
    out->flags |= WY_OVERLAY_LAYER_FLAG_TOP_TRAPPING;
  }
  if (TopScrollLockOverlayLayer(ctx) == id) {
    out->flags |= WY_OVERLAY_LAYER_FLAG_TOP_SCROLL_LOCK;
  }
  if (OverlayComponentIsInert(ctx, id)) {
    out->flags |= WY_OVERLAY_LAYER_FLAG_INERT;
  }
  return true;
}

void OpenOverlayComponent(wy_context* ctx, wy_node id, uint32_t type_id) {
  if (ctx == nullptr || ctx->app.components == nullptr || id == 0) {
    return;
  }
  Node* node = FindNode(ctx, id);
  ComponentData* data = DataFor(ctx, id);
  if (node == nullptr || data == nullptr) {
    return;
  }
  if (!IsOverlayLayerType(type_id)) {
    type_id = data->type_id;
  }
  if (!IsOverlayLayerType(type_id) || data->open) {
    return;
  }
  data->type_id = type_id;
  SyncOverlayModalA11y(ctx, id, *data);
  const bool modal_type = type_id == WY_TYPE_MODAL;
  const bool popup_trap = type_id == WY_TYPE_POPUP && (data->focus_trap || data->modal);
  bool captured_new_focus = false;
  if ((type_id == WY_TYPE_POPUP || modal_type || popup_trap) && data->return_focus == 0 &&
      data->captured_return_focus == 0) {
    const wy_node previous = ctx->focused;
    if (previous != 0 && previous != id && !IsDescendant(ctx, id, previous)) {
      data->captured_return_focus = previous;
      captured_new_focus = true;
    }
  }
  if (popup_trap || modal_type) {
    data->active = true;
  }
  data->open = true;
  if (type_id == WY_TYPE_NOTIFICATION) {
    data->queue_count = 1;
    data->remaining_ms = data->duration_ms;
  } else {
    data->remaining_ms = 0;
  }
  data->tick_accum_ms = 0.0;
  data->auto_dismiss_requested = false;
  data->match_width_suspended = false;
  data->placement_cache.valid = false;
  ApplyStateStyle(ctx, id, *data);
  MarkDirty(ctx, id);
  if (!OverlayLayerOpened(ctx, id, type_id)) {
    // Roll back an open that could not register in the scene layer stack.
    data->open = false;
    data->active = false;
    if (captured_new_focus) {
      data->captured_return_focus = 0;
    }
    if (type_id == WY_TYPE_NOTIFICATION) {
      data->queue_count = 0;
    }
    ApplyStateStyle(ctx, id, *data);
    MarkDirty(ctx, id);
    return;
  }
  SyncTriggerA11y(ctx, id, data->trigger);
  if (type_id == WY_TYPE_MODAL || type_id == WY_TYPE_POPUP) {
    DispatchComponentEvent(ctx, id, WY_EVENT_OPENED, nullptr, nullptr, nullptr, 0, 0);
    DispatchComponentEvent(ctx, id, WY_EVENT_SHOWN, nullptr, nullptr, nullptr, 0, 0);
  } else {
    DispatchComponentEvent(ctx, id, WY_EVENT_SHOWN, nullptr, nullptr, nullptr, 0, 0);
  }
  data = DataFor(ctx, id);
  node = FindNode(ctx, id);
  if (data == nullptr || node == nullptr || !data->open) {
    return;
  }
  if (popup_trap || modal_type) {
    OverlayFocusFirst(ctx, id, *data);
  }
  A11yNotifyStructure(ctx, id);
}

bool OverlayRequestClose(wy_context* ctx, wy_node id, uint32_t reason, OverlayCloseEvent event,
                         bool allow_veto, bool restore_focus) {
  if (ctx == nullptr || ctx->app.components == nullptr || id == 0) {
    return false;
  }
  Node* node = FindNode(ctx, id);
  ComponentData* data = DataFor(ctx, id);
  if (node == nullptr || data == nullptr || !data->open || !IsOverlayLayerType(data->type_id)) {
    return false;
  }
  if (allow_veto) {
    wy_value payload = wy_value_i64(static_cast<int64_t>(reason));
    if (DispatchComponentEvent(ctx, id, WY_EVENT_DISMISS_REQUESTED, &payload, nullptr, nullptr, 0,
                               0)) {
      return false;
    }
    node = FindNode(ctx, id);
    data = DataFor(ctx, id);
    if (node == nullptr || data == nullptr || !data->open) {
      return false;
    }
  }
  ComponentRuntime& runtime = *ctx->app.components;
  // Close nested open layers first, topmost first, without allocating a
  // temporary list so ancestor-close cleanup cannot fail under allocation
  // pressure.
  while (true) {
    wy_node child = 0;
    int64_t best_z = 0;
    uint64_t best_order = 0;
    for (const ComponentOverlayLayer& entry : runtime.overlay_layers) {
      if (entry.id == id || !OverlayEntryValid(ctx, entry) || !IsDescendant(ctx, id, entry.id)) {
        continue;
      }
      const ComponentData* child_data = DataFor(ctx, entry.id);
      if (child_data == nullptr) {
        continue;
      }
      const int64_t z = EffectiveOverlayZ(*child_data);
      if (child == 0 || OverlayEntryAbove(z, entry.order, best_z, best_order)) {
        child = entry.id;
        best_z = z;
        best_order = entry.order;
      }
    }
    if (child == 0) {
      break;
    }
    (void)OverlayRequestClose(ctx, child, WY_OVERLAY_DISMISS_REASON_ANCESTOR_CLOSE,
                              kOverlayCloseEventDismissed, false, restore_focus);
    node = FindNode(ctx, id);
    data = DataFor(ctx, id);
    if (node == nullptr || data == nullptr || !data->open) {
      return false;
    }
  }
  node = FindNode(ctx, id);
  data = DataFor(ctx, id);
  if (node == nullptr || data == nullptr || !data->open) {
    return false;
  }
  const uint32_t type_id = data->type_id;
  const bool was_trapping = OverlayLayerIsTrappingData(*data);
  const wy_node captured_return_focus = data->captured_return_focus;
  const wy_node context_return_focus = data->return_focus;
  data->last_dismiss_reason = reason;
  if (type_id == WY_TYPE_MODAL && event == kOverlayCloseEventCanceled) {
    data->last_accepted = false;
  }
  data->open = false;
  data->captured_return_focus = 0;
  SyncTriggerA11y(ctx, id, data->trigger);
  if (type_id == WY_TYPE_POPUP || type_id == WY_TYPE_MODAL) {
    data->active = false;
  }
  if (type_id == WY_TYPE_NOTIFICATION) {
    data->queue_count = 0;
  }
  if (type_id == WY_TYPE_CONTEXT_MENU) {
    data->selected_index = -1;
    if (data->menu_default_text) {
      data->menu_target = 0;
    }
    if (runtime.context_menu == id) {
      runtime.context_menu = 0;
      runtime.context_menu_pressed_item = -1;
      runtime.context_menu_pointer_id = -1;
    }
  }
  const bool popup_modal = type_id == WY_TYPE_MODAL || type_id == WY_TYPE_POPUP;
  ApplyStateStyle(ctx, id, *data);
  MarkDirty(ctx, id);
  if (type_id == WY_TYPE_CONTEXT_MENU) {
    InvalidateLayout(ctx);
  }
  OverlayLayerClosed(ctx, id);
  if (event == kOverlayCloseEventDismissed) {
    wy_value payload = wy_value_i64(static_cast<int64_t>(reason));
    DispatchComponentEvent(ctx, id, WY_EVENT_DISMISSED, &payload, nullptr, nullptr, 0, 0);
  } else if (event == kOverlayCloseEventCanceled) {
    DispatchComponentEvent(ctx, id, WY_EVENT_CANCELED, nullptr, nullptr, nullptr, 0, 0);
  }
  if (popup_modal) {
    DispatchComponentEvent(ctx, id, WY_EVENT_CLOSED, nullptr, nullptr, nullptr, 0, 0);
    DispatchComponentEvent(ctx, id, WY_EVENT_HIDDEN, nullptr, nullptr, nullptr, 0, 0);
  } else if (type_id == WY_TYPE_CONTEXT_MENU) {
    DispatchComponentEvent(ctx, id, WY_EVENT_CLOSED, nullptr, nullptr, nullptr, 0, 0);
    DispatchComponentEvent(ctx, id, WY_EVENT_HIDDEN, nullptr, nullptr, nullptr, 0, 0);
  } else {
    DispatchComponentEvent(ctx, id, WY_EVENT_HIDDEN, nullptr, nullptr, nullptr, 0, 0);
  }
  data = DataFor(ctx, id);
  if (data != nullptr && node != nullptr && restore_focus &&
      (type_id == WY_TYPE_POPUP || type_id == WY_TYPE_MODAL || type_id == WY_TYPE_CONTEXT_MENU ||
       was_trapping || data->return_focus != 0 || captured_return_focus != 0 ||
       context_return_focus != 0 || data->return_focus_fallback != 0)) {
    RestoreOverlayFocus(ctx, id, *data, captured_return_focus, was_trapping);
  }
  data = DataFor(ctx, id);
  if (data != nullptr && type_id == WY_TYPE_CONTEXT_MENU) {
    data->return_focus = 0;
  }
  A11yNotifyStructure(ctx, id);
  return true;
}

void OverlayNotifyFocusChanged(wy_context* ctx, wy_node focus) {
  if (ctx == nullptr || ctx->app.components == nullptr) {
    return;
  }
  ComponentRuntime& runtime = *ctx->app.components;
  wy_node candidate = 0;
  int64_t best_z = 0;
  uint64_t best_order = 0;
  for (const ComponentOverlayLayer& entry : runtime.overlay_layers) {
    if (!OverlayEntryValid(ctx, entry)) {
      continue;
    }
    const ComponentData* data = DataFor(ctx, entry.id);
    if (data == nullptr || !data->close_on_focus_loss) {
      continue;
    }
    const bool focus_in_layer =
        focus != 0 && (focus == entry.id || IsDescendant(ctx, entry.id, focus));
    const bool focus_on_own_trigger =
        focus != 0 && data->trigger != 0 &&
        (focus == data->trigger || IsDescendant(ctx, data->trigger, focus));
    if (!focus_in_layer && focus_on_own_trigger) {
      // Focusing the layer's own trigger is trigger activation, not focus loss.
      continue;
    }
    const int64_t z = EffectiveOverlayZ(*data);
    if (candidate == 0 || OverlayEntryAbove(z, entry.order, best_z, best_order)) {
      candidate = entry.id;
      best_z = z;
      best_order = entry.order;
    }
  }
  if (candidate == 0) {
    return;
  }
  if (focus != 0 && (focus == candidate || IsDescendant(ctx, candidate, focus))) {
    return;
  }
  const ComponentOverlayLayer* candidate_entry = FindOverlayEntry(runtime, candidate);
  for (const ComponentOverlayLayer& entry : runtime.overlay_layers) {
    if (!OverlayEntryValid(ctx, entry) || entry.id == candidate) {
      continue;
    }
    if (candidate_entry != nullptr &&
        !OverlayEntryAbove(entry.z_index, entry.order, candidate_entry->z_index,
                           candidate_entry->order)) {
      continue;
    }
    if (focus != 0 && (focus == entry.id || IsDescendant(ctx, entry.id, focus))) {
      return;
    }
  }
  (void)OverlayRequestClose(ctx, candidate, WY_OVERLAY_DISMISS_REASON_FOCUS_LOSS,
                            kOverlayCloseEventDismissed, true, true);
}

wy_node OverlayFilterHoverTarget(wy_context* ctx, wy_node hit) {
  if (ctx == nullptr) {
    return hit;
  }
  const wy_node top = TopTrappingOverlayLayer(ctx);
  if (top == 0) {
    return hit;
  }
  if (hit != 0 && (hit == top || IsDescendant(ctx, top, hit))) {
    return hit;
  }
  const ComponentData* top_data = DataFor(ctx, top);
  if (top_data != nullptr && top_data->trigger != 0 && hit != 0 &&
      (hit == top_data->trigger || IsDescendant(ctx, top_data->trigger, hit))) {
    return hit;
  }
  return 0;
}

bool OverlayConsumePointerEvent(wy_context* ctx, DebugEvent& event) {
  if (ctx == nullptr || ctx->app.components == nullptr) {
    return false;
  }
  const bool down = event.type == WY_EVENT_POINTER_DOWN;
  const bool up = event.type == WY_EVENT_POINTER_UP;
  const bool cancel = event.type == WY_EVENT_POINTER_CANCEL;
  const bool move = event.type == WY_EVENT_POINTER_MOVE;
  const bool wheel = event.type == WY_EVENT_WHEEL;
  if (!(down || up || cancel || move || wheel)) {
    return false;
  }
  ComponentRuntime& runtime = *ctx->app.components;
  auto finishPointerConsumed = [&]() {
    if (up || cancel) {
      // Core press/drag cleanup must still run for a release/cancel consumed at
      // an overlay barrier; no raw/background event is dispatched.
      UpdateComponentInteractionState(ctx, event, true);
    }
  };
  if (runtime.overlay_pointer_consumed && !down) {
    if (cancel || (up && (runtime.overlay_consumed_pointer_id < 0 ||
                          event.pointer_id == runtime.overlay_consumed_pointer_id))) {
      runtime.overlay_pointer_consumed = false;
      runtime.overlay_consumed_pointer_id = -1;
      finishPointerConsumed();
      return true;
    }
    if (move || wheel || event.pointer_id == runtime.overlay_consumed_pointer_id) {
      return true;
    }
  }
  const wy_node hit = event.target;
  if (wheel) {
    const wy_node lock_layer = TopScrollLockOverlayLayer(ctx);
    if (lock_layer != 0) {
      const bool inside_lock =
          hit != 0 && (hit == lock_layer || IsDescendant(ctx, lock_layer, hit));
      if (!inside_lock) {
        return true;
      }
    }
    const wy_node trap_layer = TopTrappingOverlayLayer(ctx);
    if (trap_layer != 0) {
      const bool inside_trap =
          hit != 0 && (hit == trap_layer || IsDescendant(ctx, trap_layer, hit));
      if (!inside_trap) {
        return true;
      }
    }
    return false;
  }
  const wy_node top = TopInteractiveOverlayLayer(ctx);
  if (top == 0) {
    return false;
  }
  if (hit != 0 && (hit == top || IsDescendant(ctx, top, hit))) {
    return false;
  }
  ComponentData* data = DataFor(ctx, top);
  if (data == nullptr) {
    return false;
  }
  if (!wheel && hit != 0 && data->trigger != 0 &&
      (hit == data->trigger || IsDescendant(ctx, data->trigger, hit))) {
    // The overlay's own trigger remains interactive so pointer activation can
    // toggle it closed even when the layer is modal/trapping or would treat
    // outside presses as backdrop dismissal.
    return false;
  }
  const bool modal = OverlayLayerIsModal(ctx, top) || data->focus_trap;
  const bool close_backdrop = data->close_on_backdrop || data->type_id == WY_TYPE_CONTEXT_MENU;
  if (down) {
    if (close_backdrop) {
      const OverlayCloseEvent close_event =
          data->type_id == WY_TYPE_MODAL ? kOverlayCloseEventCanceled : kOverlayCloseEventDismissed;
      (void)OverlayRequestClose(ctx, top, WY_OVERLAY_DISMISS_REASON_OUTSIDE_POINTER, close_event,
                                true, true);
    }
    if (close_backdrop || modal) {
      runtime.overlay_pointer_consumed = true;
      runtime.overlay_consumed_pointer_id = event.pointer_id;
      return true;
    }
    const wy_node barrier = TopTrappingOverlayLayer(ctx);
    if (barrier != 0 && barrier != top) {
      const bool inside_barrier = hit != 0 && (hit == barrier || IsDescendant(ctx, barrier, hit));
      if (!inside_barrier) {
        runtime.overlay_pointer_consumed = true;
        runtime.overlay_consumed_pointer_id = event.pointer_id;
        return true;
      }
    }
    return false;
  }
  if (modal) {
    if (up || cancel) {
      runtime.overlay_pointer_consumed = false;
      runtime.overlay_consumed_pointer_id = -1;
      finishPointerConsumed();
    }
    return true;
  }
  const wy_node barrier = TopTrappingOverlayLayer(ctx);
  if (barrier != 0 && barrier != top) {
    const bool inside_barrier = hit != 0 && (hit == barrier || IsDescendant(ctx, barrier, hit));
    if (!inside_barrier) {
      if (up || cancel) {
        runtime.overlay_pointer_consumed = false;
        runtime.overlay_consumed_pointer_id = -1;
        finishPointerConsumed();
      }
      return true;
    }
  }
  return false;
}

void OverlayHandleSubtreeDestroyed(wy_context* ctx, wy_node root) {
  if (ctx == nullptr || ctx->app.components == nullptr || root == 0) {
    return;
  }
  auto contains = [&](wy_node id) { return IsNodeInSubtree(ctx, id, root); };
  ComponentRuntime& runtime = *ctx->app.components;
  // Capture a valid focus restore target from the destroyed layers before any
  // handles are cleared and before entries are detached. Explicit return focus,
  // auto-captured focus and fallback all participate in topmost-first order.
  wy_node restore = 0;
  if (contains(ctx->focused)) {
    for (auto it = runtime.overlay_layers.rbegin(); it != runtime.overlay_layers.rend(); ++it) {
      if (!contains(it->id)) {
        continue;
      }
      const ComponentData* data = DataFor(ctx, it->id);
      if (data == nullptr) {
        continue;
      }
      const wy_node candidates[] = {data->return_focus, data->captured_return_focus,
                                    data->return_focus_fallback};
      for (wy_node candidate : candidates) {
        if (!contains(candidate) && OverlayFocusCandidateValid(ctx, candidate, it->id)) {
          restore = candidate;
          break;
        }
      }
      if (restore != 0) {
        break;
      }
    }
  }
  // Clear dangling focus restore handles first so restoring or closing never
  // targets a node that is about to be removed. Anchors are handled below so
  // anchored overlays can still be identified and closed with a reason.
  for (const ComponentOverlayLayer& entry : runtime.overlay_layers) {
    ComponentData* data = DataFor(ctx, entry.id);
    if (data == nullptr) {
      continue;
    }
    if (contains(data->return_focus)) {
      data->return_focus = 0;
    }
    if (contains(data->return_focus_fallback)) {
      data->return_focus_fallback = 0;
    }
    if (contains(data->captured_return_focus)) {
      data->captured_return_focus = 0;
    }
  }
  // Detach trigger bindings owned by destroyed nodes and close surviving
  // overlays whose trigger was destroyed. This runs after dangling focus
  // handles are cleared so a trigger-destroy close cannot restore focus to the
  // node being removed.
  ctx->nodes.ForEach([&](const Node& node) {
    const wy_node id = node.id;
    if (!contains(id)) {
      return;
    }
    ComponentData* data = DataFor(ctx, id);
    if (data == nullptr) {
      return;
    }
    if (data->trigger != 0) {
      const wy_node trigger_id = data->trigger;
      data->trigger = 0;
      ComponentData* trigger_data = DataFor(ctx, trigger_id);
      if (trigger_data != nullptr && trigger_data->trigger_overlay == id) {
        trigger_data->trigger_overlay = 0;
      }
      if (const bool trigger_removed = contains(trigger_id); trigger_id != 0) {
        if (trigger_removed) {
          if (Node* trigger_node = FindNode(ctx, trigger_id); trigger_node != nullptr) {
            trigger_node->a11y_flags &= ~static_cast<uint32_t>(WY_A11Y_EXPANDED);
          }
        } else {
          SyncTriggerA11y(ctx, id, trigger_id);
        }
      }
    }
    if (data->trigger_overlay != 0) {
      const wy_node overlay_id = data->trigger_overlay;
      data->trigger_overlay = 0;
      ClearTriggerA11y(ctx, id);
      if (overlay_id == 0 || contains(overlay_id)) {
        return;
      }
      ComponentData* overlay_data = DataFor(ctx, overlay_id);
      if (overlay_data == nullptr || overlay_data->trigger != id) {
        return;
      }
      overlay_data->trigger = 0;
      if (overlay_data->anchor == id) {
        overlay_data->anchor = 0;
      }
      if (overlay_data->return_focus == id) {
        overlay_data->return_focus = 0;
      }
      if (overlay_data->return_focus_fallback == id) {
        overlay_data->return_focus_fallback = 0;
      }
      if (overlay_data->captured_return_focus == id) {
        overlay_data->captured_return_focus = 0;
      }
      MarkOverlayAnchorChanged(ctx, overlay_id, *overlay_data);
      DispatchTriggerChangedEvent(ctx, overlay_id, 0);
      overlay_data = DataFor(ctx, overlay_id);
      if (overlay_data != nullptr && overlay_data->open && FindNode(ctx, overlay_id) != nullptr) {
        const OverlayCloseEvent close_event = TriggerCloseEventForType(overlay_data->type_id);
        (void)OverlayRequestClose(ctx, overlay_id, WY_OVERLAY_DISMISS_REASON_TRIGGER_DESTROYED,
                                  close_event, true, true);
      }
    }
  });
  // Remove destroyed layers without events and release their scroll locks
  // before restoring focus so the destroyed trap no longer blocks restore.
  for (size_t index = 0; index < runtime.overlay_layers.size();) {
    const wy_node id = runtime.overlay_layers[index].id;
    if (!contains(id)) {
      ++index;
      continue;
    }
    if (ComponentData* data = DataFor(ctx, id); data != nullptr) {
      data->open = false;
      data->last_dismiss_reason = WY_OVERLAY_DISMISS_REASON_DESTROY;
      data->active = false;
      data->captured_return_focus = 0;
      OverlayReleaseEntryLock(runtime, runtime.overlay_layers[index]);
    }
    runtime.overlay_layers.erase(runtime.overlay_layers.begin() + static_cast<ptrdiff_t>(index));
  }
  if (contains(ctx->focused)) {
    if (restore != 0) {
      FocusNode(ctx, restore);
      if (contains(ctx->focused)) {
        // Respect a surviving higher trapping layer rather than leaving focus
        // on a node that is about to be removed.
        const wy_node surviving = TopTrappingOverlayLayer(ctx);
        if (surviving != 0) {
          FocusNode(ctx, surviving);
        }
        if (contains(ctx->focused)) {
          FocusNode(ctx, 0);
        }
      }
    } else {
      FocusNode(ctx, 0);
    }
  }
  // Close overlays outside the destroyed subtree whose anchor lived inside it,
  // rescanning without a temporary allocation so cleanup cannot be skipped.
  while (true) {
    wy_node anchored = 0;
    for (const ComponentOverlayLayer& entry : runtime.overlay_layers) {
      if (contains(entry.id)) {
        continue;
      }
      ComponentData* data = DataFor(ctx, entry.id);
      if (data == nullptr || !data->open || !contains(data->anchor)) {
        continue;
      }
      data->anchor = 0;
      anchored = entry.id;
      break;
    }
    if (anchored == 0) {
      break;
    }
    (void)OverlayRequestClose(ctx, anchored, WY_OVERLAY_DISMISS_REASON_ANCHOR_DESTROYED,
                              kOverlayCloseEventDismissed, false, true);
  }
  if (contains(ctx->focused)) {
    FocusNode(ctx, 0);
  }
}

void BringScrollbarNodesToFront(wy_context* ctx, wy_node host_id, ComponentData& data) {
  if (ctx == nullptr || host_id == 0 || data.scrollbar_track_node == 0 ||
      data.scrollbar_thumb_node == 0) {
    return;
  }
  Node* host = FindNode(ctx, host_id);
  if (host == nullptr || FindNode(ctx, data.scrollbar_track_node) == nullptr ||
      FindNode(ctx, data.scrollbar_thumb_node) == nullptr) {
    return;
  }
  const size_t count = host->children.size();
  if (count >= 2 && host->children[count - 2] == data.scrollbar_track_node &&
      host->children[count - 1] == data.scrollbar_thumb_node) {
    return;
  }
  const wy_node track = data.scrollbar_track_node;
  const wy_node thumb = data.scrollbar_thumb_node;
  host->children.erase(
      std::remove_if(host->children.begin(), host->children.end(),
                     [&](wy_node child) { return child == track || child == thumb; }),
      host->children.end());
  host->children.push_back(track);
  host->children.push_back(thumb);
  MarkPaintDirty(ctx, host_id);
}

namespace {

void SyncScrollIndicatorNode(wy_context* ctx, Node& node, ComponentData& data) {
  if (data.scrollbar_track_node == 0 || data.scrollbar_thumb_node == 0) {
    return;
  }
  BringScrollbarNodesToFront(ctx, node.id, data);
  Node* track = FindNode(ctx, data.scrollbar_track_node);
  Node* thumb = FindNode(ctx, data.scrollbar_thumb_node);
  if (track == nullptr || thumb == nullptr) {
    return;
  }
  const bool host_visible = node.visible && node.style.display != WY_DISPLAY_NONE;
  const ScrollMetrics metrics = ScrollMetricsFor(ctx, data, node);
  const bool overflow =
      host_visible && metrics.eligible && metrics.viewport > 0.5 && metrics.max_offset > 0.01;
  if (!overflow) {
    UpdateIndicatorNode(ctx, node, track, wy_rect{}, wy_color{}, 0.0f, false);
    UpdateIndicatorNode(ctx, node, thumb, wy_rect{}, wy_color{}, 0.0f, false);
    return;
  }
  const bool horizontal = data.type_id == WY_TYPE_SCROLL_AREA && !data.vertical;
  const float border_left = node.style.border_width[3];
  const float border_right = node.style.border_width[1];
  const float border_top = node.style.border_width[0];
  const float border_bottom = node.style.border_width[2];
  const double requested_thickness = data.type_id == WY_TYPE_SCROLL_AREA
                                         ? EffectiveScrollbarThickness(data)
                                         : static_cast<double>(kScrollbarDefaultThickness);
  wy_rect track_rect{};
  wy_rect thumb_rect{};
  if (!horizontal) {
    const float available_width = std::max(0.0f, node.layout.w - border_left - border_right);
    const float track_width =
        static_cast<float>(std::min(requested_thickness, static_cast<double>(available_width)));
    const float track_height = std::max(0.0f, node.layout.h - border_top - border_bottom - 2.0f);
    if (available_width > 0.0f && track_width > 0.0f && track_height > 2.0f) {
      const float track_x =
          std::max(node.layout.x + border_left,
                   node.layout.x + node.layout.w - border_right - track_width - 1.0f);
      const float track_y = node.layout.y + border_top + 1.0f;
      const double ratio =
          std::clamp(metrics.viewport / std::max(metrics.viewport, metrics.span), 0.0, 1.0);
      const float min_thumb = std::min(track_height, static_cast<float>(kScrollbarMinThumbExtent));
      const float thumb_height =
          std::clamp(static_cast<float>(track_height * ratio), min_thumb, track_height);
      const float travel = std::max(0.0f, track_height - thumb_height);
      const double fraction = metrics.max_offset > 0.0
                                  ? std::clamp(metrics.offset / metrics.max_offset, 0.0, 1.0)
                                  : 0.0;
      const float thumb_y = track_y + travel * static_cast<float>(fraction);
      track_rect = wy_rect{track_x, track_y, track_width, track_height};
      thumb_rect = wy_rect{track_x, thumb_y, track_width, thumb_height};
    }
  } else {
    const float available_height = std::max(0.0f, node.layout.h - border_top - border_bottom);
    const float track_height =
        static_cast<float>(std::min(requested_thickness, static_cast<double>(available_height)));
    const float track_width = std::max(0.0f, node.layout.w - border_left - border_right - 2.0f);
    if (available_height > 0.0f && track_height > 0.0f && track_width > 2.0f) {
      const float track_x = node.layout.x + border_left + 1.0f;
      const float track_y =
          std::max(node.layout.y + border_top,
                   node.layout.y + node.layout.h - border_bottom - track_height - 1.0f);
      const double ratio =
          std::clamp(metrics.viewport / std::max(metrics.viewport, metrics.span), 0.0, 1.0);
      const float min_thumb = std::min(track_width, static_cast<float>(kScrollbarMinThumbExtent));
      const float thumb_width =
          std::clamp(static_cast<float>(track_width * ratio), min_thumb, track_width);
      const float travel = std::max(0.0f, track_width - thumb_width);
      const double fraction = metrics.max_offset > 0.0
                                  ? std::clamp(metrics.offset / metrics.max_offset, 0.0, 1.0)
                                  : 0.0;
      const float thumb_x = track_x + travel * static_cast<float>(fraction);
      track_rect = wy_rect{track_x, track_y, track_width, track_height};
      thumb_rect = wy_rect{thumb_x, track_y, thumb_width, track_height};
    }
  }
  if (track_rect.w <= 0.0f || track_rect.h <= 0.0f || thumb_rect.w <= 0.0f ||
      thumb_rect.h <= 0.0f) {
    UpdateIndicatorNode(ctx, node, track, wy_rect{}, wy_color{}, 0.0f, false);
    UpdateIndicatorNode(ctx, node, thumb, wy_rect{}, wy_color{}, 0.0f, false);
    return;
  }
  const float pill_radius = std::min(track_rect.w, track_rect.h) * 0.5f;
  const float radius = data.scrollbar_radius >= 0.0
                           ? std::min(static_cast<float>(data.scrollbar_radius), pill_radius)
                           : pill_radius;
  wy_color track_color = data.scrollbar_track_color;
  wy_color thumb_color = data.scrollbar_thumb_color;
  if (node.enabled) {
    if (data.scrollbar_pressed) {
      thumb_color = data.scrollbar_thumb_pressed_color;
    } else if (data.scrollbar_hovered) {
      thumb_color = data.scrollbar_thumb_hover_color;
    }
  }
  UpdateIndicatorNode(ctx, node, track, track_rect, track_color, radius, true);
  UpdateIndicatorNode(ctx, node, thumb, thumb_rect, thumb_color, radius, true);
}

}  // namespace

void SyncScrollIndicators(wy_context* ctx) {
  if (ctx == nullptr || !IsOwnerThread(ctx) || !ctx->layout_valid ||
      ctx->app.components == nullptr || !ctx->app.components->has_components) {
    return;
  }
  ctx->nodes.ForEach([&](Node& node) {
    ComponentData* data = node.extras != nullptr ? node.extras->component.get() : nullptr;
    if (data == nullptr || !IsNativeScrollable(*data)) {
      return;
    }
    SyncScrollIndicatorNode(ctx, node, *data);
  });
}

void SyncScrollIndicatorComponent(wy_context* ctx, wy_node component) {
  if (ctx == nullptr || !IsOwnerThread(ctx) || !ctx->layout_valid || component == 0) {
    return;
  }
  Node* node = FindNode(ctx, component);
  ComponentData* data = DataFor(ctx, component);
  if (node == nullptr || data == nullptr || !IsNativeScrollable(*data)) {
    return;
  }
  SyncScrollIndicatorNode(ctx, *node, *data);
}

bool HandleWheelDefault(wy_context* ctx, wy_node target, const DebugEvent& event) {
  const double delta_x = event.dx;
  const double delta_y = event.dy;
  if (ctx == nullptr || !IsOwnerThread(ctx) || !std::isfinite(delta_x) || !std::isfinite(delta_y) ||
      (delta_x == 0.0 && delta_y == 0.0)) {
    return false;
  }
  const wy_node lock_layer = TopScrollLockOverlayLayer(ctx);
  if (lock_layer != 0 && target != lock_layer && !IsDescendant(ctx, lock_layer, target)) {
    return true;
  }
  const wy_node trap_layer = TopTrappingOverlayLayer(ctx);
  if (trap_layer != 0 && target != trap_layer && !IsDescendant(ctx, trap_layer, target)) {
    return true;
  }
  CancelScrollFling(Runtime(ctx));
  for (uint32_t depth = 0; target != 0 && depth < 4096; ++depth) {
    ComponentData* data = DataFor(ctx, target);
    if (data != nullptr) {
      if (data->extension_ops != nullptr && data->extension_ops->wheel_event != nullptr) {
        if (data->extension_ops->wheel_event(ctx, target, *data, event)) {
          return true;
        }
      }
      if (data->type_id == WY_TYPE_TEXT_AREA) {
        if (delta_y != 0.0 && ScrollTextAreaNodeBy(ctx, target, delta_y)) {
          return true;
        }
      } else if (data->type_id == WY_TYPE_LIST) {
        Node* node = FindNode(ctx, target);
        if (node != nullptr && delta_y != 0.0) {
          const ScrollMetrics metrics = ScrollMetricsFor(ctx, *data, *node);
          if (metrics.eligible && metrics.max_offset > 0.01) {
            wy_value argument = wy_value_f64(delta_y);
            wy_component_invoke(ctx, target, WY_ACTION_SCROLL_BY, &argument, 1, nullptr);
            SyncScrollIndicators(ctx);
            return true;
          }
        }
      } else if (data->type_id == WY_TYPE_SCROLL_AREA) {
        Node* node = FindNode(ctx, target);
        const double delta = data->vertical ? delta_y : (delta_x != 0.0 ? delta_x : delta_y);
        if (node != nullptr && delta != 0.0) {
          const ScrollMetrics metrics = ScrollMetricsFor(ctx, *data, *node);
          if (metrics.eligible && metrics.max_offset > 0.01) {
            wy_value argument = wy_value_f64(delta);
            wy_component_invoke(ctx, target, WY_ACTION_SCROLL_BY, &argument, 1, nullptr);
            SyncScrollIndicators(ctx);
            return true;
          }
        }
      }
    }
    const Node* current = FindNode(ctx, target);
    if (current == nullptr) {
      break;
    }
    target = current->parent;
  }
  return false;
}

void FocusPointerTarget(wy_context* ctx, wy_node target) {
  if (ctx == nullptr || !IsOwnerThread(ctx)) {
    return;
  }
  const wy_node focusable = NearestFocusableNode(ctx, target);
  if (focusable != 0) {
    FocusNodeFromPointer(ctx, focusable);
    return;
  }
  // Legacy raw scene nodes remain focus targets for node event hooks. A
  // non-focusable component subtree, however, must not trap focus on its
  // internal paint children.
  if (NearestComponentNode(ctx, target) == 0) {
    FocusNodeFromPointer(ctx, target);
    return;
  }
  FocusNodeFromPointer(ctx, 0);
}

void ResolveContextMenuTarget(wy_context* ctx, wy_node hit, wy_node* out_attached_menu,
                              wy_node* out_text_target) {
  if (out_attached_menu == nullptr || out_text_target == nullptr) {
    return;
  }
  *out_attached_menu = 0;
  *out_text_target = 0;
  wy_node cursor = hit;
  for (uint32_t depth = 0; cursor != 0 && depth < 4096; ++depth) {
    const Node* node = FindNode(ctx, cursor);
    if (node == nullptr) {
      break;
    }
    const ComponentData* data = DataFor(ctx, cursor);
    if (data != nullptr) {
      if (data->context_menu != 0 && IsContextMenuNode(ctx, data->context_menu)) {
        *out_attached_menu = data->context_menu;
        return;
      }
      if (*out_text_target == 0 && node->enabled && IsTextSelectionComponent(*data)) {
        *out_text_target = cursor;
      }
    }
    cursor = node->parent;
  }
}

void UpdateComponentInteractionState(wy_context* ctx, const DebugEvent& event, bool stopped) {
  if (ctx == nullptr || !IsOwnerThread(ctx)) {
    return;
  }
  ComponentRuntime& runtime = Runtime(ctx);
  switch (event.type) {
    case WY_EVENT_POINTER_ENTER:
      UpdateComponentHoverChain(ctx, event.target, true);
      return;
    case WY_EVENT_POINTER_LEAVE: {
      UpdateComponentHoverChain(ctx, event.target, false);
      for (wy_node node = event.target; node != 0;) {
        ComponentData* data = DataFor(ctx, node);
        if (data != nullptr && data->extension_ops != nullptr &&
            data->extension_ops->pointer_event != nullptr) {
          bool capture = false;
          (void)data->extension_ops->pointer_event(ctx, node, *data, event, &capture);
          break;
        }
        const Node* current = FindNode(ctx, node);
        if (current == nullptr) {
          break;
        }
        node = current->parent;
      }
      return;
    }
    case WY_EVENT_POINTER_DOWN: {
      const wy_node active_menu = ActiveContextMenu(ctx);
      if (active_menu != 0 && ChainContains(ctx, event.target, active_menu)) {
        const int32_t item = ContextMenuItemAtPoint(ctx, active_menu, event.x, event.y);
        runtime.context_menu_pressed_item = item;
        runtime.context_menu_pointer_id = item >= 0 ? event.pointer_id : -1;
        if (item >= 0) {
          SetContextMenuSelection(ctx, active_menu, item);
        }
        return;
      }
      const wy_node focusable = NearestFocusableNode(ctx, event.target);
      if (focusable != 0) {
        FocusNodeFromPointer(ctx, focusable);
      }
      if (event.button == WY_POINTER_BUTTON_RIGHT) {
        wy_node attached_menu = 0;
        wy_node text_target = 0;
        ResolveContextMenuTarget(ctx, event.target, &attached_menu, &text_target);
        if (attached_menu != 0) {
          const wy_node return_focus = ctx->focused != attached_menu ? ctx->focused : 0;
          if (OpenContextMenuAt(ctx, attached_menu, event.x, event.y, return_focus)) {
            ClearRangeDrag(runtime);
            ClearTextDrag(runtime);
            return;
          }
        } else if (text_target != 0) {
          ComponentData* target_data = DataFor(ctx, text_target);
          if (target_data != nullptr) {
            int32_t offset = 0;
            if (TextOffsetFromPointer(ctx, text_target, event.x, event.y, &offset)) {
              const int32_t size = static_cast<int32_t>(target_data->text.size());
              const int32_t start = std::clamp<int32_t>(target_data->selection_start, 0, size);
              const int32_t end = std::clamp<int32_t>(target_data->selection_end, 0, size);
              const bool inside_selection = start < end && offset >= start && offset <= end;
              if (!inside_selection) {
                SetTextCaret(ctx, text_target, offset, offset);
              }
            }
            if (OpenDefaultTextContextMenu(ctx, text_target, event.x, event.y)) {
              ClearRangeDrag(runtime);
              ClearTextDrag(runtime);
              return;
            }
          }
        }
      }
      for (wy_node node = event.target; node != 0;) {
        ComponentData* extension_data = DataFor(ctx, node);
        if (extension_data != nullptr && extension_data->extension_ops != nullptr &&
            extension_data->extension_ops->pointer_event != nullptr) {
          bool capture = false;
          if (extension_data->extension_ops->pointer_event(ctx, node, *extension_data, event,
                                                           &capture)) {
            runtime.extension_pointer_component = capture ? node : 0;
            runtime.extension_pointer_id = capture ? event.pointer_id : -1;
            return;
          }
          break;
        }
        const Node* current = FindNode(ctx, node);
        if (current == nullptr) {
          break;
        }
        node = current->parent;
      }
      if (event.button == WY_POINTER_BUTTON_RIGHT) {
        ClearRangeDrag(runtime);
        ClearTextDrag(runtime);
        runtime.pressed_component = 0;
        runtime.pressed_node = 0;
        runtime.pressed_pointer_id = -1;
        return;
      }
      if (event.button == WY_POINTER_BUTTON_MIDDLE) {
        return;
      }
      if (runtime.scroll_component != 0 && runtime.scroll_active &&
          runtime.scroll_pointer_id != event.pointer_id) {
        // A second finger during an active content drag must not steal the
        // gesture or replace the pressed component state.
        return;
      }
      CancelScrollFling(runtime);
      wy_node component = NearestPointerComponentNode(ctx, event.target);
      wy_node scrollbar_target = event.target;
      const wy_node lock_layer = TopScrollLockOverlayLayer(ctx);
      const bool scroll_locked_out =
          lock_layer != 0 && (event.target == 0 || (event.target != lock_layer &&
                                                    !IsDescendant(ctx, lock_layer, event.target)));
      if (component != 0) {
        wy_node resolved_component = 0;
        wy_node resolved_target = 0;
        if (ResolveTouchScrollbarHit(ctx, event, event.target, &resolved_component,
                                     &resolved_target)) {
          component = resolved_component;
          scrollbar_target = resolved_target;
        }
      }
      ComponentData* data = DataFor(ctx, component);
      const Node* node = FindNode(ctx, component);
      if (scroll_locked_out && component != 0 && data != nullptr && node != nullptr &&
          (IsInternalScrollbarNode(*data, scrollbar_target) ||
           data->type_id == WY_TYPE_SCROLLBAR)) {
        // A scroll-lock-only layer freezes background scrollbar dragging while
        // leaving ordinary non-scroll interaction policy intact.
        return;
      }
      ClearRangeDrag(runtime);
      runtime.scroll_component = 0;
      runtime.scroll_pointer_id = -1;
      runtime.scroll_active = false;
      runtime.scroll_horizontal = false;
      runtime.scroll_start_offset = 0.0;
      runtime.scroll_velocity = 0.0;
      runtime.scroll_press_time = 0.0;
      runtime.scroll_last_time = 0.0;
      if (component != 0 && data != nullptr && node != nullptr &&
          IsInternalScrollbarNode(*data, scrollbar_target)) {
        float local_x = 0.0f;
        float local_y = 0.0f;
        if (!MapScenePointToNodeLayout(ctx, *node, event.x, event.y, &local_x, &local_y)) {
          return;
        }
        runtime.scrollbar_component = component;
        runtime.scrollbar_pointer_id = event.pointer_id;
        runtime.scrollbar_drag_thumb = false;
        runtime.scrollbar_grab_axis = 0.0f;
        if (data->scrollbar_pressed != node->enabled) {
          data->scrollbar_pressed = node->enabled;
          SyncScrollIndicatorComponent(ctx, component);
        }
        const bool horizontal = data->type_id == WY_TYPE_SCROLL_AREA && !data->vertical;
        if (scrollbar_target == data->scrollbar_thumb_node) {
          const Node* thumb = FindNode(ctx, data->scrollbar_thumb_node);
          runtime.scrollbar_drag_thumb = true;
          runtime.scrollbar_grab_axis = thumb != nullptr ? (horizontal ? local_x - thumb->layout.x
                                                                       : local_y - thumb->layout.y)
                                                         : 0.0f;
        } else if (scrollbar_target == data->scrollbar_track_node) {
          const Node* thumb = FindNode(ctx, data->scrollbar_thumb_node);
          const ScrollMetrics metrics = ScrollMetricsFor(ctx, *data, *node);
          if (thumb != nullptr && metrics.eligible && metrics.viewport > 0.0) {
            const double page = std::max(1.0, metrics.viewport * 0.9);
            const bool before_thumb =
                horizontal ? local_x < thumb->layout.x : local_y < thumb->layout.y;
            const double target = metrics.offset + (before_thumb ? -page : page);
            SetScrollableOffsetAbsolute(ctx, component, *data, target);
          }
        }
        return;
      }
      runtime.scrollbar_component = 0;
      runtime.scrollbar_pointer_id = -1;
      runtime.scrollbar_drag_thumb = false;
      runtime.scrollbar_grab_axis = 0.0f;
      if (component != 0 && data != nullptr && node != nullptr) {
        runtime.pressed_component = component;
        runtime.pressed_node = event.target;
        runtime.pressed_pointer_id = event.pointer_id;
        runtime.press_x = event.x;
        runtime.press_y = event.y;
        if (data->type_id == WY_TYPE_LIST) {
          int64_t row = -1;
          const wy_node host_id = ListHostAndRowForTarget(ctx, event.target, &row);
          const int64_t pressed_row = host_id == component && node->enabled ? row : -1;
          if (data->pressed_row != pressed_row) {
            data->pressed_row = pressed_row;
            RefreshListRowStyles(ctx, component);
          }
        }
        SetPressedChain(ctx, event.target, true);
        const bool text_editor = IsTextEditor(*data);
        const bool selectable_text = IsSelectableTextComponent(*data);
        const bool text_selection = text_editor || selectable_text;
        const bool owns_pointer_drag =
            text_selection || data->type_id == WY_TYPE_RANGE || data->type_id == WY_TYPE_SCROLLBAR;
        if (!owns_pointer_drag && !scroll_locked_out) {
          bool horizontal = false;
          const wy_node scroll_node = NearestDragScrollable(ctx, event.target, &horizontal);
          ComponentData* scroll_data = DataFor(ctx, scroll_node);
          const Node* scroll_host = FindNode(ctx, scroll_node);
          if (scroll_node != 0 && scroll_data != nullptr && scroll_host != nullptr) {
            const ScrollMetrics metrics = ScrollMetricsFor(ctx, *scroll_data, *scroll_host);
            if (metrics.eligible && metrics.max_offset > 0.01) {
              runtime.scroll_component = scroll_node;
              runtime.scroll_pointer_id = event.pointer_id;
              runtime.scroll_active = false;
              runtime.scroll_horizontal = horizontal;
              runtime.scroll_press_x = event.x;
              runtime.scroll_press_y = event.y;
              runtime.scroll_start_offset = metrics.offset;
              runtime.scroll_press_time = PointerEventSeconds(event);
              runtime.scroll_last_time = runtime.scroll_press_time;
              runtime.scroll_velocity = 0.0;
            }
          }
        }
        if (text_selection) {
          int32_t offset = 0;
          if (node->enabled && TextOffsetFromPointer(ctx, component, event.x, event.y, &offset)) {
            int32_t anchor = offset;
            if ((event.modifiers & WY_MOD_SHIFT) != 0) {
              const int32_t size = static_cast<int32_t>(data->text.size());
              const int32_t start = std::clamp<int32_t>(data->selection_start, 0, size);
              const int32_t end = std::clamp<int32_t>(data->selection_end, 0, size);
              const int32_t caret = std::clamp<int32_t>(data->caret, 0, size);
              anchor = start < end ? (caret <= start ? end : start) : caret;
            }
            runtime.text_component = component;
            runtime.text_anchor = anchor;
            SetTextCaret(ctx, component, offset, anchor);
          }
          if (text_editor && node->enabled &&
              (event.pointer_type == WY_POINTER_TYPE_TOUCH ||
               event.pointer_type == WY_POINTER_TYPE_PEN || !ctx->text_input_running)) {
            // A tap on a field must be able to re-show an IME that the system
            // hid while logical focus stayed on this same input.
            EnsurePlatformTextInputFocus(ctx);
          }
        } else if (data->type_id == WY_TYPE_SCROLLBAR) {
          data->dragging = true;
          UpdateSliderFromPointer(ctx, component, event.x, event.y);
        } else if (data->type_id == WY_TYPE_RANGE) {
          if (node->enabled && RangeTargetStartsDrag(ctx, component, *data, event.target)) {
            float local_x = 0.0f;
            float local_y = 0.0f;
            if (!MapScenePointToNodeLayout(ctx, *node, event.x, event.y, &local_x, &local_y)) {
              return;
            }
            float grab_x = 0.0f;
            const wy_node press_target =
                RangePressTarget(ctx, *data, event.target, event.x, event.y);
            if (press_target == data->thumb_node) {
              float thumb_center_x = 0.0f;
              if (RangeThumbCenterX(ctx, *data, *node, &thumb_center_x)) {
                grab_x = local_x - thumb_center_x;
              }
            }
            runtime.range_component = component;
            runtime.range_pointer_id = event.pointer_id;
            runtime.range_grab_x = grab_x;
            data->dragging = true;
            UpdateRangeFromPointer(ctx, component, local_x, grab_x);
          }
        }
      }
      return;
    }
    case WY_EVENT_POINTER_MOVE: {
      const wy_node active_menu = ActiveContextMenu(ctx);
      if (active_menu != 0) {
        const int32_t item = ChainContains(ctx, event.target, active_menu)
                                 ? ContextMenuItemAtPoint(ctx, active_menu, event.x, event.y)
                                 : -1;
        SetContextMenuSelection(ctx, active_menu, item);
        return;
      }
      if (runtime.extension_pointer_component != 0) {
        ComponentData* extension_data = DataFor(ctx, runtime.extension_pointer_component);
        if (extension_data == nullptr || extension_data->extension_ops == nullptr ||
            extension_data->extension_ops->pointer_event == nullptr) {
          runtime.extension_pointer_component = 0;
          runtime.extension_pointer_id = -1;
        } else {
          bool capture = false;
          (void)extension_data->extension_ops->pointer_event(
              ctx, runtime.extension_pointer_component, *extension_data, event, &capture);
          if (!capture) {
            runtime.extension_pointer_component = 0;
            runtime.extension_pointer_id = -1;
          }
          return;
        }
      }
      if (runtime.scroll_component == 0) {
        for (wy_node node = event.target; node != 0;) {
          ComponentData* extension_data = DataFor(ctx, node);
          if (extension_data != nullptr && extension_data->extension_ops != nullptr &&
              extension_data->extension_ops->pointer_event != nullptr) {
            bool capture = false;
            if (extension_data->extension_ops->pointer_event(ctx, node, *extension_data, event,
                                                             &capture)) {
              if (capture) {
                runtime.extension_pointer_component = node;
                runtime.extension_pointer_id = event.pointer_id;
              }
              return;
            }
            break;
          }
          const Node* current = FindNode(ctx, node);
          if (current == nullptr) {
            break;
          }
          node = current->parent;
        }
      }
      if (runtime.scroll_component != 0 && runtime.scroll_pointer_id == event.pointer_id) {
        ComponentData* scroll_data = DataFor(ctx, runtime.scroll_component);
        const Node* scroll_node = FindNode(ctx, runtime.scroll_component);
        if (scroll_data == nullptr || scroll_node == nullptr || !IsNativeScrollable(*scroll_data)) {
          runtime.scroll_component = 0;
          runtime.scroll_pointer_id = -1;
          runtime.scroll_active = false;
        } else {
          if (!runtime.scroll_active) {
            const float dx = event.x - runtime.scroll_press_x;
            const float dy = event.y - runtime.scroll_press_y;
            const float primary = runtime.scroll_horizontal ? dx : dy;
            const float secondary = runtime.scroll_horizontal ? dy : dx;
            const float slop = PointerDragSlop(event);
            if (std::fabs(primary) >= slop && std::fabs(primary) >= std::fabs(secondary)) {
              runtime.scroll_active = true;
              runtime.scroll_last_time = runtime.scroll_press_time;
              runtime.scroll_velocity = 0.0;
              if (runtime.pressed_node != 0) {
                SetPressedChain(ctx, runtime.pressed_node, false);
              }
              if (ComponentData* pressed_data = DataFor(ctx, runtime.pressed_component);
                  pressed_data != nullptr) {
                pressed_data->dragging = true;
              }
            }
          }
          if (runtime.scroll_active) {
            const double now = PointerEventSeconds(event);
            const double before = scroll_data->offset;
            const double delta = runtime.scroll_horizontal
                                     ? static_cast<double>(event.x - runtime.scroll_press_x)
                                     : static_cast<double>(event.y - runtime.scroll_press_y);
            (void)SetScrollableOffsetAbsolute(ctx, runtime.scroll_component, *scroll_data,
                                              runtime.scroll_start_offset - delta);
            const double applied = scroll_data->offset - before;
            const double sample_dt = now - runtime.scroll_last_time;
            if (sample_dt > 0.0005 && sample_dt <= 0.2) {
              const double instant = applied / sample_dt;
              const double alpha = 1.0 - std::exp(-sample_dt / 0.05);
              runtime.scroll_velocity += alpha * (instant - runtime.scroll_velocity);
            } else if (sample_dt > 0.2) {
              runtime.scroll_velocity = 0.0;
            }
            runtime.scroll_last_time = now;
            return;
          }
        }
      }
      if (runtime.scrollbar_component != 0) {
        if (runtime.scrollbar_pointer_id != event.pointer_id) {
          return;
        }
        ComponentData* scroll_data = DataFor(ctx, runtime.scrollbar_component);
        if (scroll_data == nullptr || !IsNativeScrollable(*scroll_data)) {
          runtime.scrollbar_component = 0;
          runtime.scrollbar_pointer_id = -1;
          runtime.scrollbar_drag_thumb = false;
          runtime.scrollbar_grab_axis = 0.0f;
          return;
        }
        if (runtime.scrollbar_drag_thumb) {
          UpdateScrollbarThumbDrag(ctx, runtime.scrollbar_component, *scroll_data, event);
        }
        return;
      }
      if (runtime.pressed_component == 0 || runtime.pressed_pointer_id != event.pointer_id) {
        return;
      }
      ComponentData* data = DataFor(ctx, runtime.pressed_component);
      const Node* pressed_node = FindNode(ctx, runtime.pressed_component);
      if (data == nullptr) {
        runtime.pressed_component = 0;
        runtime.pressed_node = 0;
        ClearRangeDrag(runtime);
        ClearTextDrag(runtime);
        return;
      }
      if (runtime.text_component == runtime.pressed_component) {
        int32_t offset = 0;
        if (TextOffsetFromPointer(ctx, runtime.text_component, event.x, event.y, &offset)) {
          SetTextCaret(ctx, runtime.text_component, offset, runtime.text_anchor);
          data->dragging = true;
        }
      } else if (data->type_id == WY_TYPE_SCROLLBAR) {
        data->dragging = true;
        UpdateSliderFromPointer(ctx, runtime.pressed_component, event.x, event.y);
      } else if (data->type_id == WY_TYPE_RANGE) {
        if (runtime.range_component != runtime.pressed_component ||
            runtime.range_pointer_id != event.pointer_id) {
          return;
        }
        const Node* component_node = FindNode(ctx, runtime.pressed_component);
        float local_x = 0.0f;
        float local_y = 0.0f;
        if (component_node == nullptr || !MapScenePointToNodeLayout(ctx, *component_node, event.x,
                                                                    event.y, &local_x, &local_y)) {
          return;
        }
        if (pressed_node == nullptr || !pressed_node->enabled) {
          data->dragging = false;
          return;
        }
        data->dragging = true;
        UpdateRangeFromPointer(ctx, runtime.pressed_component, local_x, runtime.range_grab_x);
      }
      return;
    }
    case WY_EVENT_POINTER_UP: {
      const wy_node active_menu = ActiveContextMenu(ctx);
      if (active_menu != 0 && runtime.context_menu_pressed_item >= 0 &&
          runtime.context_menu_pointer_id == event.pointer_id) {
        const int32_t pressed_item = runtime.context_menu_pressed_item;
        runtime.context_menu_pressed_item = -1;
        runtime.context_menu_pointer_id = -1;
        const int32_t released_item =
            ChainContains(ctx, event.target, active_menu)
                ? ContextMenuItemAtPoint(ctx, active_menu, event.x, event.y)
                : -1;
        if (pressed_item >= 0 && released_item == pressed_item) {
          (void)ActivateContextMenuItem(ctx, active_menu, static_cast<uint32_t>(pressed_item));
        }
        return;
      }
      if (runtime.extension_pointer_component != 0) {
        ComponentData* extension_data = DataFor(ctx, runtime.extension_pointer_component);
        if (extension_data != nullptr && extension_data->extension_ops != nullptr &&
            extension_data->extension_ops->pointer_event != nullptr) {
          bool capture = false;
          (void)extension_data->extension_ops->pointer_event(
              ctx, runtime.extension_pointer_component, *extension_data, event, &capture);
        }
        runtime.extension_pointer_component = 0;
        runtime.extension_pointer_id = -1;
        return;
      }
      const bool scroll_consumed = runtime.scroll_component != 0 &&
                                   runtime.scroll_pointer_id == event.pointer_id &&
                                   runtime.scroll_active;
      if (runtime.scroll_component != 0 && runtime.scroll_pointer_id == event.pointer_id) {
        if (scroll_consumed && (event.pointer_type == WY_POINTER_TYPE_TOUCH ||
                                event.pointer_type == WY_POINTER_TYPE_PEN)) {
          const double now = PointerEventSeconds(event);
          const double age = now - runtime.scroll_last_time;
          const double velocity = runtime.scroll_velocity;
          if (age >= 0.0 && age <= 0.12 && std::isfinite(velocity) && std::fabs(velocity) >= 80.0) {
            ComponentData* fling_data = DataFor(ctx, runtime.scroll_component);
            if (fling_data != nullptr && IsNativeScrollable(*fling_data)) {
              runtime.scroll_fling_component = runtime.scroll_component;
              runtime.scroll_fling_velocity = std::clamp(velocity, -6000.0, 6000.0);
              ctx->dirty = true;
            }
          }
        }
        runtime.scroll_component = 0;
        runtime.scroll_pointer_id = -1;
        runtime.scroll_active = false;
        runtime.scroll_horizontal = false;
        runtime.scroll_start_offset = 0.0;
        runtime.scroll_velocity = 0.0;
        runtime.scroll_last_time = 0.0;
      }
      if (runtime.scrollbar_component != 0) {
        const wy_node scroll_component = runtime.scrollbar_component;
        runtime.scrollbar_component = 0;
        runtime.scrollbar_pointer_id = -1;
        runtime.scrollbar_drag_thumb = false;
        runtime.scrollbar_grab_axis = 0.0f;
        if (ComponentData* scroll_data = DataFor(ctx, scroll_component);
            scroll_data != nullptr && scroll_data->scrollbar_pressed) {
          scroll_data->scrollbar_pressed = false;
          SyncScrollIndicatorComponent(ctx, scroll_component);
        }
        ClearRangeDrag(runtime);
        return;
      }
      if (runtime.pressed_component == 0) {
        ClearRangeDrag(runtime);
        return;
      }
      const wy_node component = runtime.pressed_component;
      ComponentData* data = DataFor(ctx, component);
      const bool inside = ChainContains(ctx, event.target, component);
      const bool dragged = data != nullptr && data->dragging;
      SetPressedChain(ctx, runtime.pressed_node, false);
      if (data != nullptr) {
        if (data->type_id == WY_TYPE_LIST && data->pressed_row != -1) {
          data->pressed_row = -1;
          RefreshListRowStyles(ctx, component);
        }
        data->dragging = false;
      }
      runtime.pressed_component = 0;
      runtime.pressed_node = 0;
      runtime.drag_component = 0;
      runtime.pressed_pointer_id = -1;
      ClearRangeDrag(runtime);
      ClearTextDrag(runtime);
      if (!stopped && inside && !dragged && !scroll_consumed) {
        ActivateOnPointer(ctx, component, event);
      }
      return;
    }
    case WY_EVENT_POINTER_CANCEL:
      runtime.context_menu_pressed_item = -1;
      runtime.context_menu_pointer_id = -1;
      if (runtime.extension_pointer_component != 0) {
        ComponentData* extension_data = DataFor(ctx, runtime.extension_pointer_component);
        if (extension_data != nullptr && extension_data->extension_ops != nullptr &&
            extension_data->extension_ops->pointer_event != nullptr) {
          bool capture = false;
          (void)extension_data->extension_ops->pointer_event(
              ctx, runtime.extension_pointer_component, *extension_data, event, &capture);
        }
        runtime.extension_pointer_component = 0;
        runtime.extension_pointer_id = -1;
      }
      CancelScrollFling(runtime);
      runtime.scroll_component = 0;
      runtime.scroll_pointer_id = -1;
      runtime.scroll_active = false;
      runtime.scroll_horizontal = false;
      runtime.scroll_start_offset = 0.0;
      runtime.scroll_velocity = 0.0;
      runtime.scroll_last_time = 0.0;
      if (runtime.scrollbar_component != 0) {
        const wy_node scroll_component = runtime.scrollbar_component;
        runtime.scrollbar_component = 0;
        runtime.scrollbar_pointer_id = -1;
        runtime.scrollbar_drag_thumb = false;
        runtime.scrollbar_grab_axis = 0.0f;
        if (ComponentData* scroll_data = DataFor(ctx, scroll_component);
            scroll_data != nullptr && scroll_data->scrollbar_pressed) {
          scroll_data->scrollbar_pressed = false;
          SyncScrollIndicatorComponent(ctx, scroll_component);
        }
      }
      if (runtime.pressed_node != 0) {
        SetPressedChain(ctx, runtime.pressed_node, false);
      }
      if (ComponentData* data = DataFor(ctx, runtime.pressed_component); data != nullptr) {
        if (data->type_id == WY_TYPE_LIST && data->pressed_row != -1) {
          const wy_node list_component = runtime.pressed_component;
          data->pressed_row = -1;
          RefreshListRowStyles(ctx, list_component);
        }
        data->dragging = false;
      }
      runtime.pressed_component = 0;
      runtime.pressed_node = 0;
      runtime.drag_component = 0;
      runtime.pressed_pointer_id = -1;
      ClearRangeDrag(runtime);
      ClearTextDrag(runtime);
      return;
    case WY_EVENT_WHEEL:
      // Wheel routing runs inside the target dispatch chain before ancestor
      // subscriptions so inner native scrollables contain the gesture.
      return;
    case WY_EVENT_KEY_DOWN:
      HandleKeyInput(ctx, event, stopped);
      return;
    case WY_EVENT_FOCUS_IN:
    case WY_EVENT_FOCUS_OUT: {
      const wy_node component = NearestComponentNode(ctx, event.target);
      ComponentData* data = DataFor(ctx, component);
      if (data != nullptr && data->extension_ops != nullptr &&
          data->extension_ops->focus_event != nullptr) {
        data->extension_ops->focus_event(ctx, component, *data, event.type == WY_EVENT_FOCUS_IN);
      }
      return;
    }
    case WY_EVENT_TEXT_INPUT:
      ApplyTextInput(ctx, event);
      return;
    case WY_EVENT_TEXT_EDITING:
      ApplyTextEditing(ctx, event);
      return;
    case WY_EVENT_TEXT_CANDIDATES:
      ApplyTextCandidates(ctx, event);
      return;
    case WY_EVENT_A11Y_ACTION: {
      const bool own_trigger_activation = event.a11y_action == WY_A11Y_ACTION_ACTIVATE &&
                                          OverlayTriggerActivationAllowed(ctx, event.target);
      if (OverlayBlocksTarget(ctx, event.target) && !own_trigger_activation) {
        return;
      }
      const wy_node component = NearestComponentNode(ctx, event.target);
      ComponentData* data = DataFor(ctx, component);
      if (component == 0 || data == nullptr || !PresenceNodeInteractive(ctx, component)) {
        return;
      }
      if (data->type_id == WY_TYPE_CONTEXT_MENU) {
        if (event.a11y_action == WY_A11Y_ACTION_ACTIVATE) {
          int32_t index = -1;
          for (size_t candidate = 0; candidate < data->menu_item_nodes.size(); ++candidate) {
            if (data->menu_item_nodes[candidate] == event.target) {
              index = static_cast<int32_t>(candidate);
              break;
            }
          }
          if (index < 0) {
            index = static_cast<int32_t>(data->selected_index);
          }
          if (index < 0) {
            for (size_t candidate = 0; candidate < data->menu_items.size(); ++candidate) {
              if ((data->menu_items[candidate].flags &
                   (WY_DATA_ITEM_FLAG_DISABLED | WY_DATA_ITEM_FLAG_SEPARATOR)) == 0) {
                index = static_cast<int32_t>(candidate);
                break;
              }
            }
          }
          if (index >= 0) {
            (void)ActivateContextMenuItem(ctx, component, static_cast<uint32_t>(index));
          }
        }
        return;
      }
      if (data->extension_ops != nullptr && data->extension_ops->a11y_action != nullptr) {
        data->extension_ops->a11y_action(ctx, component, *data, event.a11y_action,
                                         event.a11y_value);
      }
      if (event.a11y_action == WY_A11Y_ACTION_ACTIVATE) {
        if (data->type_id == WY_TYPE_MODAL && data->open) {
          wy_component_invoke(ctx, component, WY_ACTION_CONFIRM, nullptr, 0, nullptr);
        } else if (data->type_id == WY_TYPE_NOTIFICATION) {
          wy_component_invoke(ctx, component, WY_ACTION_HIDE, nullptr, 0, nullptr);
        } else if (data->type_id == WY_TYPE_BUTTON || data->type_id == WY_TYPE_ICON_BUTTON ||
                   data->type_id == WY_TYPE_CHECKBOX || data->type_id == WY_TYPE_RADIO ||
                   data->type_id == WY_TYPE_TOGGLE) {
          InvokeActivation(ctx, component, data->type_id, WY_ACTIVATION_A11Y);
        } else if (data->trigger_overlay != 0) {
          ToggleTriggeredOverlay(ctx, component);
        }
      } else if (event.a11y_action == WY_A11Y_ACTION_INCREMENT ||
                 event.a11y_action == WY_A11Y_ACTION_DECREMENT) {
        if (data->type_id == WY_TYPE_RANGE || data->type_id == WY_TYPE_SCROLLBAR) {
          wy_component_invoke(ctx, component,
                              event.a11y_action == WY_A11Y_ACTION_INCREMENT ? WY_ACTION_INCREMENT
                                                                            : WY_ACTION_DECREMENT,
                              nullptr, 0, nullptr);
        }
      } else if (event.a11y_action == WY_A11Y_ACTION_SET_VALUE) {
        if (data->type_id == WY_TYPE_RANGE || data->type_id == WY_TYPE_SCROLLBAR ||
            data->type_id == WY_TYPE_PROGRESS_BAR) {
          wy_value argument = wy_value_f64(static_cast<double>(event.a11y_value));
          wy_component_invoke(ctx, component, WY_ACTION_SET_VALUE, &argument, 1, nullptr);
        }
      }
      return;
    }
    default:
      return;
  }
}

bool RevealFocusedEditorInScroll(wy_context* ctx) {
  if (ctx == nullptr || !ctx->layout_valid || ctx->focused == 0) {
    return false;
  }
  ComponentData* data = DataFor(ctx, ctx->focused);
  Node* node = FindNode(ctx, ctx->focused);
  if (data == nullptr || node == nullptr || !IsTextEditor(*data)) {
    return false;
  }
  const wy_node scroll_id = NearestScrollableNode(ctx, ctx->focused);
  if (scroll_id == 0) {
    return false;
  }
  ComponentData* scroll_data = DataFor(ctx, scroll_id);
  Node* scroll_node = FindNode(ctx, scroll_id);
  if (scroll_data == nullptr || scroll_node == nullptr) {
    return false;
  }
  const bool horizontal = scroll_data->type_id == WY_TYPE_SCROLL_AREA && !scroll_data->vertical;
  const float margin = 8.0f;
  const float view_start = (horizontal ? scroll_node->layout.x : scroll_node->layout.y) + margin;
  const float view_end = (horizontal ? scroll_node->layout.x + scroll_node->layout.w
                                     : scroll_node->layout.y + scroll_node->layout.h) -
                         margin;
  const float node_start = horizontal ? node->layout.x : node->layout.y;
  const float node_end =
      horizontal ? node->layout.x + node->layout.w : node->layout.y + node->layout.h;
  double delta = 0.0;
  if (node_end > view_end) {
    delta = static_cast<double>(node_end - view_end);
  } else if (node_start < view_start) {
    delta = static_cast<double>(node_start - view_start);
  }
  if (std::fabs(delta) < 0.01) {
    return false;
  }
  return SetScrollableOffsetAbsolute(ctx, scroll_id, *scroll_data, scroll_data->offset + delta);
}

void SyncInputCaretMetrics(wy_context* ctx) {
  if (ctx == nullptr || !IsOwnerThread(ctx)) {
    return;
  }
  Node* node = FindNode(ctx, ctx->focused);
  ComponentData* data = DataFor(ctx, ctx->focused);
  if (node == nullptr || data == nullptr) {
    return;
  }
  if (data->extension_ops != nullptr && data->extension_ops->measure_ime != nullptr) {
    data->extension_ops->measure_ime(ctx, node->id, *data);
    PublishComponentImeMetrics(ctx, node->id, *data);
    return;
  }
  if (data->type_id != WY_TYPE_INPUT && data->type_id != WY_TYPE_TEXT_AREA) {
    return;
  }
  RefreshInputCaretMetrics(ctx, *node, *data);
}

namespace {

void SyncScrollViewportNode(wy_context* ctx, Node& node, ComponentData& data) {
  if (data.type_id != WY_TYPE_SCROLL_AREA) {
    return;
  }
  // A fresh layout pass resets all node layouts to unscrolled positions.
  // Otherwise children still include the previous applied translation, so
  // remove that translation when measuring the content extent; otherwise
  // max_offset shrinks by the current offset on every immediate scroll
  // action and caps wheel/drag progress halfway through the content.
  if (data.scroll_layout_pass != ctx->layout_passes) {
    data.scroll_layout_pass = ctx->layout_passes;
    data.scroll_applied_offset = 0.0;
  }
  const double applied_offset = data.scroll_applied_offset;
  const bool horizontal = !data.vertical;
  double content_extent = 0.0;
  for (wy_node child : node.children) {
    if (child == data.scrollbar_track_node || child == data.scrollbar_thumb_node) {
      continue;
    }
    const Node* child_node = FindNode(ctx, child);
    if (child_node == nullptr || child_node->style.display == WY_DISPLAY_NONE) {
      continue;
    }
    if (horizontal) {
      content_extent =
          std::max(content_extent, static_cast<double>(child_node->layout.x) + applied_offset +
                                       static_cast<double>(child_node->layout.w) -
                                       static_cast<double>(node.layout.x));
    } else {
      content_extent =
          std::max(content_extent, static_cast<double>(child_node->layout.y) + applied_offset +
                                       static_cast<double>(child_node->layout.h) -
                                       static_cast<double>(node.layout.y));
    }
  }
  const double viewport =
      std::max(0.0, static_cast<double>(horizontal ? node.layout.w : node.layout.h));
  data.viewport_extent = viewport;
  data.content_extent = std::max(0.0, content_extent);
  const double auto_max = std::max(0.0, content_extent - viewport);
  data.max_offset = data.max_offset_set ? std::max(data.max_offset, auto_max) : auto_max;
  data.offset = std::clamp(data.offset, 0.0, std::max(0.0, data.max_offset));
  const double delta = data.offset - data.scroll_applied_offset;
  if (std::fabs(delta) > 1.0e-9) {
    for (wy_node child : node.children) {
      if (child == data.scrollbar_track_node || child == data.scrollbar_thumb_node) {
        continue;
      }
      if (horizontal) {
        ShiftSubtreeX(ctx, child, static_cast<float>(-delta));
      } else {
        ShiftSubtreeY(ctx, child, static_cast<float>(-delta));
      }
    }
    data.scroll_applied_offset = data.offset;
  }
}

}  // namespace

void SyncScrollViewports(wy_context* ctx) {
  if (ctx == nullptr || !IsOwnerThread(ctx) || ctx->app.components == nullptr ||
      !ctx->app.components->has_components) {
    return;
  }
  Node* root = ctx->nodes.Get(SceneRoot(ctx));
  if (root == nullptr) {
    return;
  }
  thread_local std::vector<Node*> stack;
  stack.clear();
  stack.push_back(root);
  while (!stack.empty()) {
    Node* node = stack.back();
    stack.pop_back();
    ComponentData* data = node->extras != nullptr ? node->extras->component.get() : nullptr;
    if (data != nullptr) {
      SyncScrollViewportNode(ctx, *node, *data);
    }
    for (wy_node child_id : node->children) {
      Node* child = ctx->nodes.Get(child_id);
      if (child != nullptr) {
        stack.push_back(child);
      }
    }
  }
}

void SyncScrollViewportComponent(wy_context* ctx, wy_node component) {
  if (ctx == nullptr || !IsOwnerThread(ctx) || !ctx->layout_valid || component == 0) {
    return;
  }
  Node* node = FindNode(ctx, component);
  ComponentData* data = DataFor(ctx, component);
  if (node == nullptr || data == nullptr) {
    return;
  }
  SyncScrollViewportNode(ctx, *node, *data);
}

namespace {

constexpr float kTooltipAnchorGap = 4.0f;
constexpr float kNotificationViewportMargin = 16.0f;
constexpr float kNotificationStackGap = 8.0f;

void ShiftPlacedOverlaySubtree(wy_context* ctx, wy_node id, float dx, float dy) {
  if (dx == 0.0f && dy == 0.0f) {
    return;
  }
  Node* node = FindNode(ctx, id);
  if (node == nullptr) {
    return;
  }
  node->layout.x += dx;
  node->layout.y += dy;
  for (wy_node child_id : node->children) {
    Node* child = FindNode(ctx, child_id);
    if (child == nullptr) {
      continue;
    }
    // Auto-placed overlay axes own their viewport position; keep their own
    // sync pass authoritative while still shifting explicit child axes.
    if (ModalCentersInViewport(*child)) {
      continue;
    }
    float child_dx = dx;
    float child_dy = dy;
    if (TooltipAxisAutoPlaced(*child, true) || NotificationAxisAutoPlaced(*child, true)) {
      child_dx = 0.0f;
    }
    if (TooltipAxisAutoPlaced(*child, false) || NotificationAxisAutoPlaced(*child, false)) {
      child_dy = 0.0f;
    }
    if (child_dx == 0.0f && child_dy == 0.0f) {
      continue;
    }
    ShiftPlacedOverlaySubtree(ctx, child_id, child_dx, child_dy);
  }
}

void PlaceTooltip(wy_context* ctx, const wy_rect& viewport, Node& node, const ComponentData& data) {
  if (!data.open || !node.visible || node.style.display == WY_DISPLAY_NONE) {
    return;
  }
  const bool auto_x = TooltipAxisAutoPlaced(node, true);
  const bool auto_y = TooltipAxisAutoPlaced(node, false);
  if (!auto_x && !auto_y) {
    return;
  }
  const Node* anchor =
      data.anchor != 0 && data.anchor != node.id ? FindNode(ctx, data.anchor) : nullptr;
  if (anchor == nullptr) {
    return;
  }
  // Anchor geometry follows the same accumulated paint transform as the
  // anchor's painting, so tooltips attached inside a scrolled/transformed
  // subtree stay beside the visible anchor rather than its pre-transform spot.
  const wy_rect anchor_rect =
      TransformSceneRect(AccumulatedSceneTransform(ctx, *anchor), anchor->layout);
  float x = node.layout.x;
  float y = node.layout.y;
  if (auto_x) {
    x = anchor_rect.x + (anchor_rect.w - node.layout.w) * 0.5f;
    const float max_x = viewport.x + std::max(0.0f, viewport.w - node.layout.w);
    x = std::clamp(x, viewport.x, max_x);
  }
  if (auto_y) {
    const float viewport_bottom = viewport.y + viewport.h;
    y = anchor_rect.y + anchor_rect.h + kTooltipAnchorGap;
    if (y + node.layout.h > viewport_bottom) {
      y = anchor_rect.y - kTooltipAnchorGap - node.layout.h;
    }
    const float max_y = viewport.y + std::max(0.0f, viewport.h - node.layout.h);
    y = std::clamp(y, viewport.y, max_y);
  }
  ShiftPlacedOverlaySubtree(ctx, node.id, x - node.layout.x, y - node.layout.y);
}

OverlayPlacementSpec BuildPopupPlacementSpec(wy_context* ctx, Node& node, const ComponentData& data,
                                             const wy_rect& viewport) {
  OverlayPlacementSpec spec;
  spec.viewport = viewport;
  spec.width = node.layout.w;
  spec.height = node.layout.h;
  spec.placement = data.placement;
  spec.offset_x = static_cast<float>(data.offset_x);
  spec.offset_y = static_cast<float>(data.offset_y);
  spec.collision_padding = static_cast<float>(data.collision_padding);
  spec.gap = 4.0f;
  spec.arrow_size = static_cast<float>(data.arrow_size);
  spec.rtl = data.overlay_rtl;
  spec.match_anchor_width = data.match_anchor_width && !data.match_width_suspended;
  const wy_node anchor_id = EffectiveOverlayAnchor(data);
  const Node* anchor = anchor_id != 0 && anchor_id != node.id ? FindNode(ctx, anchor_id) : nullptr;
  if (anchor != nullptr) {
    spec.has_anchor = true;
    spec.anchor = TransformSceneRect(AccumulatedSceneTransform(ctx, *anchor), anchor->layout);
  }
  return spec;
}

void PlacePopup(wy_context* ctx, const wy_rect& viewport, Node& node, ComponentData& data) {
  if (!data.open || !node.visible || node.style.display == WY_DISPLAY_NONE) {
    return;
  }
  ComponentRuntime& runtime = Runtime(ctx);
  if (!runtime.overlay_relayout_frozen && data.match_width_suspended) {
    data.match_width_suspended = false;
  }
  const wy_node anchor_id = EffectiveOverlayAnchor(data);
  const Node* anchor = anchor_id != 0 && anchor_id != node.id ? FindNode(ctx, anchor_id) : nullptr;
  if (data.match_anchor_width && anchor != nullptr) {
    const wy_rect anchor_rect =
        TransformSceneRect(AccumulatedSceneTransform(ctx, *anchor), anchor->layout);
    const float desired = std::max(0.0f, anchor_rect.w);
    if (!data.match_width_applied) {
      data.match_width_previous = node.style.width;
      data.match_width_applied = true;
    } else {
      const bool current_is_applied =
          data.match_width_applied_value.kind == WY_LENGTH_PX &&
          node.style.width.kind == WY_LENGTH_PX &&
          std::fabs(node.style.width.value - data.match_width_applied_value.value) <= 0.01f;
      if (!current_is_applied) {
        // An external style update changed width while match mode was active;
        // remember that explicit width as the new restore target.
        data.match_width_previous = node.style.width;
      }
    }
    const bool already = node.style.width.kind == WY_LENGTH_PX &&
                         std::fabs(node.style.width.value - desired) <= 0.01f;
    if (!already) {
      if (runtime.overlay_relayout_frozen) {
        // Bounded reflow exhausted: stop mutating styles and let placement use
        // the committed layout width so styles, layout and placement agree.
        data.match_width_suspended = true;
      } else {
        node.style.width.kind = WY_LENGTH_PX;
        node.style.width.value = desired;
        data.match_width_applied_value = node.style.width;
        MarkDirty(ctx, node.id);
        runtime.overlay_relayout_requested = true;
        return;
      }
    }
    data.match_width_applied_value = node.style.width;
  } else if (data.match_width_applied) {
    const bool current_is_applied =
        data.match_width_applied_value.kind == WY_LENGTH_PX &&
        node.style.width.kind == WY_LENGTH_PX &&
        std::fabs(node.style.width.value - data.match_width_applied_value.value) <= 0.01f;
    data.match_width_applied = false;
    data.match_width_suspended = false;
    if (current_is_applied) {
      node.style.width = data.match_width_previous;
      MarkDirty(ctx, node.id);
      runtime.overlay_relayout_requested = true;
      return;
    }
  }
  const OverlayPlacementSpec spec = BuildPopupPlacementSpec(ctx, node, data, viewport);
  if (!data.placement_cache.valid || !SameOverlayPlacementSpec(spec, data.placement_cache.spec)) {
    data.placement_cache.solution = ComputeOverlayPlacement(spec);
    data.placement_cache.spec = spec;
    data.placement_cache.valid = true;
    data.placement_cache.generation = ++runtime.overlay_placement_generation;
  }
  const OverlayPlacementSolution& solved = data.placement_cache.solution;
  ShiftPlacedOverlaySubtree(ctx, node.id, solved.rect.x - node.layout.x,
                            solved.rect.y - node.layout.y);
}

void PlaceNotificationStack(wy_context* ctx, const wy_rect& viewport,
                            std::vector<Node*>& notifications) {
  if (notifications.empty()) {
    return;
  }
  std::sort(notifications.begin(), notifications.end(),
            [](const Node* a, const Node* b) { return a->id < b->id; });
  float cursor_y = viewport.y + kNotificationViewportMargin;
  for (Node* node : notifications) {
    const ComponentData* data = node->extras != nullptr ? node->extras->component.get() : nullptr;
    if (data == nullptr) {
      continue;
    }
    const bool auto_x = NotificationAxisAutoPlaced(*node, true);
    const bool auto_y = NotificationAxisAutoPlaced(*node, false);
    float x = node->layout.x;
    float y = node->layout.y;
    if (auto_x) {
      x = viewport.x + viewport.w - kNotificationViewportMargin - node->layout.w;
      const float max_x = viewport.x + std::max(0.0f, viewport.w - node->layout.w);
      x = std::clamp(x, viewport.x, max_x);
    }
    if (auto_y) {
      const float max_y = viewport.y + std::max(0.0f, viewport.h - node->layout.h);
      y = std::clamp(cursor_y, viewport.y, max_y);
      cursor_y += node->layout.h + kNotificationStackGap;
    }
    ShiftPlacedOverlaySubtree(ctx, node->id, x - node->layout.x, y - node->layout.y);
  }
}

}  // namespace

bool OverlayPlacementForPopup(wy_context* ctx, wy_node id, wy_overlay_placement* out) {
  if (ctx == nullptr || out == nullptr) {
    return false;
  }
  Node* node = FindNode(ctx, id);
  ComponentData* data = DataFor(ctx, id);
  if (node == nullptr || data == nullptr || data->type_id != WY_TYPE_POPUP) {
    return false;
  }
  const Node* root = FindNode(ctx, SceneRoot(ctx));
  const wy_rect viewport = root != nullptr ? root->layout : wy_rect{};
  const OverlayPlacementSpec spec = BuildPopupPlacementSpec(ctx, *node, *data, viewport);
  OverlayPlacementSolution solved;
  uint32_t generation = 0;
  if (data->placement_cache.valid && SameOverlayPlacementSpec(spec, data->placement_cache.spec)) {
    solved = data->placement_cache.solution;
    generation = data->placement_cache.generation;
  } else {
    solved = ComputeOverlayPlacement(spec);
  }
  *out = wy_overlay_placement{};
  out->struct_size = WY_OVERLAY_PLACEMENT_MIN_SIZE;
  out->flags = solved.flags;
  out->requested_placement = solved.requested_placement;
  out->resolved_placement = solved.resolved_placement;
  out->anchor = spec.has_anchor ? EffectiveOverlayAnchor(*data) : 0;
  out->generation = generation;
  out->viewport = viewport;
  out->anchor_rect = spec.anchor;
  out->rect = solved.rect;
  out->arrow_rect = solved.arrow;
  out->collision_padding = static_cast<float>(data->collision_padding);
  out->arrow_size = static_cast<float>(data->arrow_size);
  out->gap = spec.gap;
  return true;
}

void SyncOverlayPlacements(wy_context* ctx) {
  if (ctx == nullptr || !IsOwnerThread(ctx) || !ctx->layout_valid ||
      ctx->app.components == nullptr || !ctx->app.components->has_components) {
    return;
  }
  Node* root = FindNode(ctx, SceneRoot(ctx));
  if (root == nullptr) {
    return;
  }
  const wy_rect viewport = root->layout;
  ComponentRuntime& runtime = *ctx->app.components;
  thread_local std::vector<ComponentOverlayLayer> layers;
  thread_local std::vector<Node*> notifications;
  layers.clear();
  notifications.clear();
  try {
    layers.assign(runtime.overlay_layers.begin(), runtime.overlay_layers.end());
  } catch (...) {
    return;
  }
  std::sort(layers.begin(), layers.end(),
            [](const ComponentOverlayLayer& a, const ComponentOverlayLayer& b) {
              return a.z_index != b.z_index ? a.z_index < b.z_index : a.order < b.order;
            });
  for (const ComponentOverlayLayer& entry : layers) {
    if (!OverlayEntryValid(ctx, entry)) {
      continue;
    }
    Node* node = FindNode(ctx, entry.id);
    ComponentData* data = DataFor(ctx, entry.id);
    if (node == nullptr || data == nullptr) {
      continue;
    }
    if (data->type_id == WY_TYPE_TOOLTIP) {
      PlaceTooltip(ctx, viewport, *node, *data);
    } else if (data->type_id == WY_TYPE_POPUP) {
      PlacePopup(ctx, viewport, *node, *data);
    } else if (data->type_id == WY_TYPE_CONTEXT_MENU) {
      PlaceContextMenu(ctx, *node, *data, viewport);
    } else if (data->type_id == WY_TYPE_NOTIFICATION && data->open && node->visible &&
               node->style.display != WY_DISPLAY_NONE) {
      notifications.push_back(node);
    }
  }
  PlaceNotificationStack(ctx, viewport, notifications);
}

void SyncTextEditorScroll(wy_context* ctx, wy_node id, ComponentData& data, bool reveal_caret) {
  if (ctx == nullptr || !IsOwnerThread(ctx) || !ctx->layout_valid) {
    return;
  }
  if (data.type_id != WY_TYPE_INPUT && data.type_id != WY_TYPE_TEXT_AREA) {
    return;
  }
  Node* node = FindNode(ctx, id);
  Node* text_node = FindNode(ctx, data.text_node);
  if (node == nullptr || text_node == nullptr || !node->visible ||
      node->style.display == WY_DISPLAY_NONE) {
    return;
  }
  const InputTextBox box = ResolveInputTextBox(ctx, *node, data);
  if (!box.valid || box.text_node == nullptr) {
    return;
  }
  // A fresh layout positions the text child at its unshifted origin; discard
  // the applied offset before comparing the retained scroll with it.
  if (data.text_scroll_layout_pass != ctx->layout_passes) {
    data.text_scroll_layout_pass = ctx->layout_passes;
    data.text_scroll_applied_x = 0.0f;
    data.text_scroll_applied_y = 0.0f;
  }
  const bool horizontal = data.type_id == WY_TYPE_INPUT && box.style.wrap == 0;
  const bool vertical = data.type_id == WY_TYPE_TEXT_AREA && data.multiline;
  const float inner_width =
      std::max(0.0f, node->layout.w - node->style.border_width[1] - node->style.border_width[3] -
                         node->style.padding[1] - node->style.padding[3]);
  const float inner_height =
      std::max(0.0f, node->layout.h - node->style.border_width[0] - node->style.border_width[2] -
                         node->style.padding[0] - node->style.padding[2]);
  const float viewport_width = std::max(0.0f, std::min(box.width, inner_width));
  wy_text_caret caret = {};
  caret.struct_size = sizeof(caret);
  const bool caret_valid =
      wy_text_caret_at(ctx, data.text.data(), static_cast<uint32_t>(data.text.size()), &box.style,
                       box.width, box.style.wrap, data.caret, &caret) == WY_OK;

  float max_x = 0.0f;
  if (horizontal && viewport_width > 0.0f) {
    float content_width = 0.0f;
    wy_text_caret end = {};
    end.struct_size = sizeof(end);
    if (wy_text_caret_at(ctx, data.text.data(), static_cast<uint32_t>(data.text.size()), &box.style,
                         box.width, box.style.wrap, static_cast<int32_t>(data.text.size()),
                         &end) == WY_OK) {
      content_width = std::max(0.0f, end.x);
    }
    if (caret_valid) {
      content_width = std::max(content_width, caret.x + 1.0f);
    }
    max_x = std::max(0.0f, content_width - viewport_width);
  }
  float max_y = 0.0f;
  if (vertical && inner_height > 0.0f) {
    max_y = std::max(0.0f, text_node->layout.h - inner_height);
  }

  float scroll_x = data.text_scroll_x;
  float scroll_y = data.text_scroll_y;
  if (reveal_caret && caret_valid) {
    if (horizontal && viewport_width > 0.0f) {
      if (caret.x < scroll_x) {
        scroll_x = caret.x;
      } else if (caret.x + 1.0f > scroll_x + viewport_width) {
        scroll_x = caret.x + 1.0f - viewport_width;
      }
    }
    if (vertical && inner_height > 0.0f) {
      const float line_height = InputLineHeight(box.style);
      if (caret.y < scroll_y) {
        scroll_y = caret.y;
      } else if (caret.y + line_height > scroll_y + inner_height) {
        scroll_y = caret.y + line_height - inner_height;
      }
    }
  }
  scroll_x = std::clamp(scroll_x, 0.0f, max_x);
  scroll_y = std::clamp(scroll_y, 0.0f, max_y);

  const float delta_x = scroll_x - data.text_scroll_applied_x;
  const float delta_y = scroll_y - data.text_scroll_applied_y;
  data.text_scroll_x = scroll_x;
  data.text_scroll_y = scroll_y;
  if (std::fabs(delta_x) <= 1.0e-4f && std::fabs(delta_y) <= 1.0e-4f) {
    return;
  }
  text_node->layout.x -= delta_x;
  text_node->layout.y -= delta_y;
  data.text_scroll_applied_x = scroll_x;
  data.text_scroll_applied_y = scroll_y;
  MarkPaintDirty(ctx, id);
  MarkPaintDirty(ctx, data.text_node);
}

void SyncTextEditorViewports(wy_context* ctx) {
  if (ctx == nullptr || !IsOwnerThread(ctx) || !ctx->layout_valid ||
      ctx->app.components == nullptr || !ctx->app.components->has_components) {
    return;
  }
  ctx->nodes.ForEach([&](Node& node) {
    ComponentData* data = node.extras != nullptr ? node.extras->component.get() : nullptr;
    if (data == nullptr) {
      return;
    }
    if (data->type_id == WY_TYPE_INPUT || data->type_id == WY_TYPE_TEXT_AREA) {
      const bool reveal = data->text_reveal_caret;
      SyncTextEditorScroll(ctx, node.id, *data, reveal);
      if (reveal) {
        data->text_reveal_caret = false;
      }
    }
  });
}

bool ScrollTextAreaBy(wy_context* ctx, wy_node target, double delta) {
  if (ctx == nullptr || !IsOwnerThread(ctx) || !ctx->layout_valid || !std::isfinite(delta) ||
      delta == 0.0) {
    return false;
  }
  for (uint32_t depth = 0; target != 0 && depth < 4096; ++depth) {
    const Node* current = FindNode(ctx, target);
    if (current == nullptr) {
      break;
    }
    ComponentData* data = DataFor(ctx, target);
    if (data != nullptr && data->type_id == WY_TYPE_TEXT_AREA) {
      return ScrollTextAreaNodeBy(ctx, target, delta);
    }
    target = current->parent;
  }
  return false;
}

namespace {

bool FocusedInputBlinksCaret(wy_context* ctx) {
  if (ctx == nullptr || ctx->app.components == nullptr) {
    return false;
  }
  const Node* node = FindNode(ctx, ctx->focused);
  const ComponentData* data = DataFor(ctx, ctx->focused);
  if (node == nullptr || data == nullptr || !node->focused || !node->visible || !node->enabled ||
      data->read_only) {
    return false;
  }
  if (PresencePhaseFor(ctx, ctx->focused, data) == WY_PRESENCE_PHASE_HIDDEN ||
      !PresenceNodeInteractive(ctx, ctx->focused)) {
    return false;
  }
  return data->type_id == WY_TYPE_INPUT || data->type_id == WY_TYPE_TEXT_AREA;
}

bool View3DHasContinuousMotion(wy_context* ctx) {
  if (ctx == nullptr || ctx->app.components == nullptr || !ctx->app.components->has_components ||
      !ctx->app.components->has_view3d_motion_candidates) {
    return false;
  }
  bool motion = false;
  ctx->nodes.ForEach([&](Node& node) {
    if (motion || node.extras == nullptr || !node.extras->component) {
      return;
    }
    ComponentData* data = node.extras->component.get();
    if (data->type_id != WY_TYPE_VIEW3D || data->extension_ops == nullptr ||
        data->extension_ops->has_motion == nullptr) {
      return;
    }
    if (data->extension_ops->has_motion(ctx, node.id, *data)) {
      motion = true;
    }
  });
  return motion;
}

bool MediaViewHasMotion(wy_context* ctx) {
  if (ctx == nullptr || ctx->app.components == nullptr || !ctx->app.components->has_components ||
      !ctx->app.components->has_media_view_motion_candidates) {
    return false;
  }
  bool motion = false;
  ctx->nodes.ForEach([&](Node& node) {
    if (motion || node.extras == nullptr || !node.extras->component) {
      return;
    }
    ComponentData* data = node.extras->component.get();
    if (data->type_id != WY_TYPE_MEDIA_VIEW || data->extension_ops == nullptr ||
        data->extension_ops->has_motion == nullptr) {
      return;
    }
    if (data->extension_ops->has_motion(ctx, node.id, *data)) {
      motion = true;
    }
  });
  return motion;
}

void AdvanceMediaViews(wy_context* ctx, double dt) {
  if (ctx == nullptr || ctx->app.components == nullptr || !ctx->app.components->has_components) {
    return;
  }
  ctx->nodes.ForEach([&](Node& node) {
    if (node.extras == nullptr || !node.extras->component) {
      return;
    }
    ComponentData* data = node.extras->component.get();
    if (data->type_id != WY_TYPE_MEDIA_VIEW || data->extension_ops == nullptr ||
        data->extension_ops->advance == nullptr) {
      return;
    }
    if (data->extension_ops->has_motion != nullptr &&
        !data->extension_ops->has_motion(ctx, node.id, *data)) {
      return;
    }
    data->extension_ops->advance(ctx, node.id, *data, dt);
  });
}

bool Timed2DHasWork(wy_context* ctx, const ComponentRuntime& runtime) {
  for (wy_node id : runtime.timed_2d_nodes) {
    const ComponentData* data = DataFor(ctx, id);
    if (data == nullptr) {
      continue;
    }
    if (data->type_id == WY_TYPE_TOOLTIP) {
      bool anchor_hovered = false;
      if (data->anchor != 0) {
        const ComponentData* anchor = DataFor(ctx, data->anchor);
        anchor_hovered = anchor != nullptr && anchor->hovered;
      }
      if (data->open) {
        if ((!anchor_hovered && !data->auto_dismiss_requested) ||
            (anchor_hovered && data->auto_dismiss_requested)) {
          return true;
        }
      } else if (anchor_hovered && data->delay_ms > 0) {
        return true;
      }
    } else if (data->type_id == WY_TYPE_NOTIFICATION && data->open && data->duration_ms > 0 &&
               !data->auto_dismiss_requested) {
      return true;
    }
  }
  return false;
}

}  // namespace

MotionFrameReasons ComputeMotionFrameReasons(wy_context* ctx) {
  MotionFrameReasons reasons;
  if (ctx == nullptr) {
    return reasons;
  }
  reasons.dirty = ctx->dirty;
  reasons.frame_requested = ctx->frame_requested;
  if (ctx->app.components != nullptr) {
    const ComponentRuntime& runtime = *ctx->app.components;
    for (const ComponentAnimation& animation : runtime.animations) {
      if (animation.active && animation.state == WY_ANIMATION_STATE_PLAYING &&
          FindNode(ctx, animation.target) != nullptr) {
        reasons.animations = true;
        break;
      }
    }
    reasons.style_transitions = !runtime.style_transitions.empty();
    reasons.presence = PresenceHasActiveMotion(ctx);
    reasons.scroll_fling = runtime.scroll_fling_component != 0;
    reasons.other = Timed2DHasWork(ctx, runtime);
  }
  reasons.caret = FocusedInputBlinksCaret(ctx);
  reasons.extension_motion = View3DHasContinuousMotion(ctx) || MediaViewHasMotion(ctx);
  if (!reasons.extension_motion) {
    const wy_node focused = ctx->focused;
    ComponentData* data = DataFor(ctx, focused);
    if (data != nullptr && data->type_id != WY_TYPE_MEDIA_VIEW && data->extension_ops != nullptr &&
        data->extension_ops->has_motion != nullptr) {
      reasons.extension_motion = data->extension_ops->has_motion(ctx, focused, *data);
    }
  }
  return reasons;
}

bool HasActiveTimeBasedMotion(wy_context* ctx) { return ComputeMotionFrameReasons(ctx).Motion(); }

namespace {

void AdvanceScrollFling(wy_context* ctx, double dt) {
  if (ctx == nullptr || ctx->app.components == nullptr) {
    return;
  }
  ComponentRuntime& runtime = *ctx->app.components;
  if (runtime.scroll_fling_component == 0) {
    return;
  }
  if (!std::isfinite(dt) || dt <= 0.0 || dt > 0.25) {
    CancelScrollFling(runtime);
    return;
  }
  const wy_node component = runtime.scroll_fling_component;
  ComponentData* data = DataFor(ctx, component);
  if (data == nullptr || (data->type_id != WY_TYPE_SCROLL_AREA && data->type_id != WY_TYPE_LIST)) {
    CancelScrollFling(runtime);
    return;
  }
  constexpr double kDecayRate = 4.2;  // 1/s, browser-like touch fling friction
  constexpr double kStopVelocity = 24.0;
  const double velocity = runtime.scroll_fling_velocity;
  if (!std::isfinite(velocity) || std::fabs(velocity) < kStopVelocity) {
    CancelScrollFling(runtime);
    return;
  }
  const double decay = std::exp(-kDecayRate * dt);
  const double next_velocity = velocity * decay;
  const double distance = (velocity - next_velocity) / kDecayRate;
  const double before = data->offset;
  const double requested = before + distance;
  const bool moved = SetScrollableOffsetAbsolute(ctx, component, *data, requested);
  const bool clamped = std::fabs(data->offset - requested) > 0.01;
  if (!moved || std::fabs(data->offset - before) < 1.0e-5 || clamped ||
      std::fabs(next_velocity) < kStopVelocity) {
    CancelScrollFling(runtime);
    ctx->dirty = true;
    return;
  }
  runtime.scroll_fling_velocity = next_velocity;
  ctx->dirty = true;
}

}  // namespace

void AdvanceTimeBased2D(wy_context* ctx, double dt) {
  if (ctx == nullptr || !std::isfinite(dt) || dt <= 0.0 || !IsOwnerThread(ctx)) {
    return;
  }
  AdvanceScrollFling(ctx, dt);
  if (View3DHasContinuousMotion(ctx)) {
    ctx->dirty = true;
  }
  AdvanceMediaViews(ctx, dt);
  {
    const wy_node focused = ctx->focused;
    ComponentData* data = DataFor(ctx, focused);
    if (data != nullptr && data->type_id != WY_TYPE_MEDIA_VIEW && data->extension_ops != nullptr &&
        data->extension_ops->advance != nullptr) {
      data->extension_ops->advance(ctx, focused, *data, dt);
    }
  }
  if (FocusedInputBlinksCaret(ctx)) {
    constexpr double kCaretBlinkPeriodSeconds = 0.53;
    ComponentData* focused_data = DataFor(ctx, ctx->focused);
    if (focused_data != nullptr) {
      focused_data->caret_blink_elapsed += dt;
      bool toggled = false;
      while (focused_data->caret_blink_elapsed >= kCaretBlinkPeriodSeconds) {
        focused_data->caret_blink_elapsed -= kCaretBlinkPeriodSeconds;
        focused_data->caret_blink_visible = !focused_data->caret_blink_visible;
        toggled = true;
      }
      if (toggled) {
        MarkPaintDirty(ctx, ctx->focused);
        ctx->dirty = true;
      }
    }
  }
  ComponentRuntime& runtime = Runtime(ctx);
  if (!runtime.timed_2d_nodes.empty()) {
    try {
      runtime.timed_2d_scratch.assign(runtime.timed_2d_nodes.begin(), runtime.timed_2d_nodes.end());
    } catch (...) {
      runtime.timed_2d_scratch.clear();
    }
    const double delta_ms = std::min(dt * 1000.0, 1000.0);
    for (wy_node id : runtime.timed_2d_scratch) {
      ComponentData* data = DataFor(ctx, id);
      if (data == nullptr) {
        continue;
      }
      if (data->type_id == WY_TYPE_TOOLTIP) {
        bool anchor_hovered = false;
        if (data->anchor != 0) {
          const ComponentData* anchor = DataFor(ctx, data->anchor);
          anchor_hovered = anchor != nullptr && anchor->hovered;
        }
        if (anchor_hovered && !data->open) {
          wy_value argument = wy_value_f64(delta_ms);
          wy_component_invoke(ctx, id, WY_ACTION_TICK, &argument, 1, nullptr);
        } else if (!anchor_hovered && data->open && !data->auto_dismiss_requested) {
          // Auto-hide is one request per leave cycle; a veto keeps the tooltip
          // open without re-emitting dismiss requests every frame.
          data->auto_dismiss_requested = true;
          wy_component_invoke(ctx, id, WY_ACTION_HIDE, nullptr, 0, nullptr);
        } else if (anchor_hovered && data->open) {
          data->auto_dismiss_requested = false;
        }
      } else if (data->type_id == WY_TYPE_NOTIFICATION && data->open) {
        wy_value argument = wy_value_f64(delta_ms);
        wy_component_invoke(ctx, id, WY_ACTION_TICK, &argument, 1, nullptr);
      }
    }
    runtime.timed_2d_scratch.clear();
  }
}

void SyncComponentExtensions(wy_context* ctx) {
  if (ctx == nullptr || !IsOwnerThread(ctx) || ctx->app.components == nullptr ||
      !ctx->app.components->has_components) {
    return;
  }
  Node* root = FindNode(ctx, SceneRoot(ctx));
  if (root == nullptr) {
    return;
  }
  thread_local std::vector<Node*> stack;
  stack.clear();
  stack.push_back(root);
  while (!stack.empty()) {
    Node* node = stack.back();
    stack.pop_back();
    ComponentData* data = node->extras != nullptr ? node->extras->component.get() : nullptr;
    if (data != nullptr && data->extension_ops != nullptr &&
        data->extension_ops->sync_layout != nullptr) {
      data->extension_ops->sync_layout(ctx, node->id, *data);
    }
    for (wy_node child_id : node->children) {
      Node* child = ctx->nodes.Get(child_id);
      if (child != nullptr) {
        stack.push_back(child);
      }
    }
  }
}

void ResetComponentCommon(wy_context* ctx, wy_node id, ComponentData& data) {
  Node* node = FindNode(ctx, id);
  if (node == nullptr) {
    return;
  }
  node->visible = true;
  node->enabled = true;
  node->focused = false;
  data.focus_visible = false;
  node->ClearColdStrings();
  if (node->extras != nullptr) {
    node->extras->a11y_relations = NodeA11yRelations{};
  }
  node->a11y_role = WY_A11Y_ROLE_NONE;
  node->a11y_flags = 0;
  node->a11y_input_scope = WY_INPUT_SCOPE_TEXT;
  node->a11y_value_min = 0.0f;
  node->a11y_value_max = 0.0f;
  node->a11y_value_now = 0.0f;
  data.invalid = false;
  data.required = false;
  data.description.clear();
  data.flags = 0;
  data.style_scope = 0;
  data.tooltip.clear();
  data.cursor = 0;
  data.opacity = 1.0f;
  data.has_explicit_style = false;
  data.explicit_style.reset();
  for (auto& state_style : data.state_styles) {
    state_style.reset();
  }
  data.applied_style_state = 0;
  CancelStyleTransition(ctx, id, data);
  PresenceResetState(ctx, id, data);
  data.style_initialized = false;
  ApplyStateStyle(ctx, id, data);
  MarkDirty(ctx, id);
  A11yNotifyStructure(ctx, id);
}

void AdvanceStyleTransitions(wy_context* ctx, double dt) {
  if (ctx == nullptr || !IsOwnerThread(ctx) || ctx->app.components == nullptr || !(dt > 0.0) ||
      !std::isfinite(dt)) {
    return;
  }
  ComponentRuntime& runtime = Runtime(ctx);
  if (runtime.style_transitions.empty()) {
    return;
  }
  const double delta_ms = dt * 1000.0;
  std::vector<wy_node> remaining;
  try {
    remaining.reserve(runtime.style_transitions.size());
  } catch (...) {
    return;
  }
  bool changed = false;
  for (wy_node id : runtime.style_transitions) {
    Node* node = FindNode(ctx, id);
    ComponentData* data = DataFor(ctx, id);
    if (node == nullptr || data == nullptr || !data->style_transition ||
        !data->style_transition->active) {
      continue;
    }
    StyleTransitionState& transition = *data->style_transition;
    transition.elapsed_ms += delta_ms;
    const bool reduced_motion =
        ReducedMotionActive(ctx) &&
        (transition.flags & WY_STYLE_TRANSITION_FLAG_IGNORE_REDUCED_MOTION) == 0;
    double progress = ActiveTransitionProgress(transition);
    bool complete = progress >= 1.0 || reduced_motion;
    if (reduced_motion) {
      progress = 1.0;
    }
    const double eased = complete ? 1.0 : TransitionEased(transition.easing, progress);
    const wy_style next = complete ? transition.to
                                   : ComposeStyleTransition(transition.from, transition.to,
                                                            transition.properties, eased);
    CommitStyleChange(ctx, id, node, *data, next);
    changed = true;
    if (complete) {
      transition.active = false;
      data->style_transition.reset();
    } else {
      remaining.push_back(id);
    }
  }
  runtime.style_transitions = std::move(remaining);
  if (changed) {
    ctx->dirty = true;
  }
}

const component_registry::TypeDef* FindType(uint32_t type_id) {
  for (const auto& entry : component_registry::kTypes) {
    if (entry.id == type_id) {
      return &entry;
    }
  }
  for (const auto& entry : component_registry::kReservedTypes) {
    if (entry.id == type_id) {
      return &entry;
    }
  }
  return nullptr;
}

const component_registry::PropertyDef* FindProperty(uint32_t prop) {
  for (const auto& entry : component_registry::kProperties) {
    if (entry.id == prop) {
      return &entry;
    }
  }
  return nullptr;
}

namespace {

const component_registry::MemberDef* FindMember(const component_registry::MemberDef* entries,
                                                size_t count, uint32_t owner, uint32_t id,
                                                uint32_t* out_flags) {
  for (size_t index = 0; index < count; ++index) {
    if (entries[index].owner == owner && entries[index].id == id) {
      if (out_flags != nullptr) {
        *out_flags = entries[index].flags;
      }
      return &entries[index];
    }
  }
  return nullptr;
}

}  // namespace

const component_registry::PropertyDef* FindTypeProperty(uint32_t owner, uint32_t prop,
                                                        uint32_t* out_flags) {
  if (owner == 0) {
    if (out_flags != nullptr) {
      const auto* global = FindProperty(prop);
      *out_flags = global == nullptr ? 0 : global->flags;
    }
    return FindProperty(prop);
  }
  uint32_t flags = 0;
  if (FindMember(component_registry::kTypeProps, std::size(component_registry::kTypeProps), owner,
                 prop, &flags) == nullptr) {
    return nullptr;
  }
  if (out_flags != nullptr) {
    *out_flags = flags;
  }
  return FindProperty(prop);
}

const component_registry::EventDef* FindEvent(uint32_t event_id) {
  for (const auto& entry : component_registry::kEvents) {
    if (entry.id == event_id) {
      return &entry;
    }
  }
  return nullptr;
}

const component_registry::ActionDef* FindAction(uint32_t action) {
  for (const auto& entry : component_registry::kActions) {
    if (entry.id == action) {
      return &entry;
    }
  }
  return nullptr;
}

const component_registry::QueryDef* FindQuery(uint32_t query) {
  for (const auto& entry : component_registry::kQueries) {
    if (entry.id == query) {
      return &entry;
    }
  }
  return nullptr;
}

bool ValidateUtf8(const char* data, uint32_t len) {
  if (data == nullptr) {
    return len == 0;
  }
  return ValidUtf8Bytes(data, len);
}

wy_status CopyInputString(const wy_str& input, std::string* out, std::string_view operation,
                          wy_context* ctx) {
  if (out == nullptr || (input.data == nullptr && input.len != 0) || input.len > (64u << 20) ||
      ContainsEmbeddedNul(input.data, input.len)) {
    SetStructuredError(ctx, WY_ERR_INVALID_ARGUMENT, "string is invalid", WY_DOMAIN_ARGUMENT, 1, 2,
                       operation);
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (!ValidateUtf8(input.data, input.len)) {
    SetStructuredError(ctx, WY_ERR_INVALID_ARGUMENT, "string is not valid UTF-8",
                       WY_DOMAIN_ARGUMENT, 2, 2, operation);
    return WY_ERR_INVALID_ARGUMENT;
  }
  try {
    out->assign(input.data == nullptr ? "" : input.data, input.len);
  } catch (...) {
    SetStructuredError(ctx, WY_ERR_OUT_OF_MEMORY, "string copy failed", WY_DOMAIN_MEMORY, 1, 2,
                       operation);
    return WY_ERR_OUT_OF_MEMORY;
  }
  return WY_OK;
}

std::string_view StatusName(wy_status status) {
  switch (status) {
    case WY_OK:
      return "ok";
    case WY_ERR_INVALID_ARGUMENT:
      return "invalid_argument";
    case WY_ERR_INVALID_HANDLE:
      return "invalid_handle";
    case WY_ERR_OUT_OF_MEMORY:
      return "out_of_memory";
    case WY_ERR_GPU:
      return "gpu";
    case WY_ERR_IO:
      return "io";
    case WY_ERR_UNSUPPORTED:
      return "unsupported";
    case WY_ERR_INVALID_STATE:
      return "invalid_state";
    case WY_ERR_WRONG_THREAD:
      return "wrong_thread";
    case WY_ERR_REENTRANT:
      return "reentrant";
    case WY_ERR_BUSY:
      return "busy";
    case WY_ERR_TIMEOUT:
      return "timeout";
    case WY_ERR_CANCELED:
      return "canceled";
    case WY_ERR_ABI_TOO_OLD:
      return "abi_too_old";
    case WY_ERR_ABI_STRUCT_TOO_SMALL:
      return "abi_struct_too_small";
    case WY_ERR_ABI_FEATURE_MISSING:
      return "abi_feature_missing";
    case WY_ERR_DEVICE_LOST:
      return "device_lost";
    case WY_ERR_SUSPENDED:
      return "suspended";
    case WY_ERR_NOT_FOUND:
      return "not_found";
    case WY_ERR_ALREADY_EXISTS:
      return "already_exists";
    case WY_ERR_LIMIT:
      return "limit";
    case WY_ERR_READ_ONLY:
      return "read_only";
    case WY_ERR_SECURE:
      return "secure";
    case WY_ERR_DENIED:
      return "denied";
    case WY_ERR_PLATFORM:
      return "platform";
    case WY_ERR_QUERY:
      return "query";
    default:
      return "unknown";
  }
}

std::string_view DomainName(int32_t domain) {
  for (const auto& entry : component_registry::kDomains) {
    if (static_cast<int32_t>(entry.id) == domain) {
      return entry.name;
    }
  }
  return "unknown";
}

}  // namespace wenyi
