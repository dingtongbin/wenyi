// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Generic component presence lifecycle. Presence state is owned per component
// (ComponentData) with a small runtime list of components whose enter/exit
// duration is actively advancing, keeping idle frames O(1) and deterministic.

#include "core/component_runtime.h"

#include <algorithm>
#include <cmath>

namespace wenyi {
namespace {

bool PresenceReducedMotion(const wy_context* ctx) {
  return ctx != nullptr && ctx->system_theme_valid &&
         (ctx->system_theme.flags & static_cast<uint32_t>(WY_SYSTEM_THEME_REDUCED_MOTION)) != 0;
}

bool PresenceActiveContains(const ComponentRuntime& runtime, wy_node id) {
  return std::find(runtime.presence_active.begin(), runtime.presence_active.end(), id) !=
         runtime.presence_active.end();
}

void PresenceRemoveActive(ComponentRuntime& runtime, wy_node id) {
  runtime.presence_active.erase(
      std::remove(runtime.presence_active.begin(), runtime.presence_active.end(), id),
      runtime.presence_active.end());
}

wy_status PresenceReserveActiveSlot(wy_context* ctx, ComponentRuntime& runtime) {
  try {
    const size_t needed = runtime.presence_active.size() + 1;
    if (runtime.presence_active.capacity() < needed) {
      size_t next = std::max<size_t>(8, runtime.presence_active.capacity() * 2);
      if (next < needed) {
        next = needed;
      }
      runtime.presence_active.reserve(next);
    }
  } catch (...) {
    SetStructuredError(ctx, WY_ERR_OUT_OF_MEMORY, "presence allocation failed", WY_DOMAIN_MEMORY, 1,
                       2, "presence.action");
    return WY_ERR_OUT_OF_MEMORY;
  }
  return WY_OK;
}

void DispatchPresenceEvent(wy_context* ctx, wy_node id, uint32_t event_id, uint32_t phase) {
  wy_value payload = wy_value_i64(static_cast<int64_t>(phase));
  DispatchComponentEvent(ctx, id, event_id, &payload, nullptr, nullptr, 0, 0);
}

void DispatchVisibilityEvent(wy_context* ctx, wy_node id, bool visible) {
  wy_value payload = wy_value_bool(visible ? 1 : 0);
  DispatchComponentEvent(ctx, id, WY_EVENT_VISIBILITY_CHANGED, &payload, nullptr, nullptr, 0, 0);
}

bool PresenceStillCurrent(const wy_context* ctx, wy_node id, uint64_t generation) {
  if (FindNode(ctx, id) == nullptr) {
    return false;
  }
  const ComponentData* data = DataFor(ctx, id);
  return data != nullptr && data->presence_started && data->presence_generation == generation;
}

void PresenceEnterPhase(ComponentData& data, uint32_t phase) {
  data.presence_phase = phase;
  ++data.presence_generation;
}

}  // namespace

uint32_t PresencePhaseFor(const wy_context* ctx, wy_node id, const ComponentData* data) {
  if (data != nullptr && data->presence_started) {
    return data->presence_phase;
  }
  const Node* node = FindNode(ctx, id);
  return node != nullptr && node->visible ? WY_PRESENCE_PHASE_VISIBLE : WY_PRESENCE_PHASE_HIDDEN;
}

void PresenceSyncStableVisibility(wy_context* ctx, wy_node id, ComponentData& data, bool visible) {
  (void)ctx;
  (void)id;
  if (!data.presence_started) {
    return;
  }
  if (data.presence_phase == WY_PRESENCE_PHASE_VISIBLE ||
      data.presence_phase == WY_PRESENCE_PHASE_HIDDEN) {
    const uint32_t next = visible ? WY_PRESENCE_PHASE_VISIBLE : WY_PRESENCE_PHASE_HIDDEN;
    if (data.presence_phase != next) {
      PresenceEnterPhase(data, next);
    }
    data.presence_elapsed_ms = 0.0;
  }
}

wy_status PresenceInvokeAction(wy_context* ctx, wy_node id, ComponentData& data, uint32_t action) {
  if (ctx == nullptr || id == 0) {
    return WY_ERR_INVALID_HANDLE;
  }
  Node* node = FindNode(ctx, id);
  if (node == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  ComponentRuntime& runtime = Runtime(ctx);
  const uint32_t initial_phase = PresencePhaseFor(ctx, id, &data);
  if (!data.presence_started) {
    data.presence_started = true;
    data.presence_phase = initial_phase;
    data.presence_elapsed_ms = 0.0;
  }
  const uint32_t phase = data.presence_phase;
  const bool reduced_motion = PresenceReducedMotion(ctx);

  if (action == WY_ACTION_PRESENCE_SHOW) {
    if (phase == WY_PRESENCE_PHASE_VISIBLE || phase == WY_PRESENCE_PHASE_ENTERING) {
      return WY_OK;
    }
    const bool immediate = data.presence_enter_ms == 0 || reduced_motion;
    if (!immediate && !PresenceActiveContains(runtime, id)) {
      const wy_status reserved = PresenceReserveActiveSlot(ctx, runtime);
      if (reserved != WY_OK) {
        return reserved;
      }
    }
    bool visibility_changed = false;
    if (!node->visible) {
      node->visible = true;
      MarkDirty(ctx, id);
      A11yNotifyStructure(ctx, id);
      visibility_changed = true;
    }
    data.presence_elapsed_ms = 0.0;
    if (immediate) {
      PresenceRemoveActive(runtime, id);
      PresenceEnterPhase(data, WY_PRESENCE_PHASE_VISIBLE);
      const uint64_t generation = data.presence_generation;
      MarkPaintDirty(ctx, id);
      if (visibility_changed) {
        DispatchVisibilityEvent(ctx, id, true);
        if (!PresenceStillCurrent(ctx, id, generation)) {
          return WY_OK;
        }
      }
      DispatchPresenceEvent(ctx, id, WY_EVENT_PRESENCE_PHASE_CHANGED, WY_PRESENCE_PHASE_VISIBLE);
      if (!PresenceStillCurrent(ctx, id, generation)) {
        return WY_OK;
      }
      DispatchPresenceEvent(ctx, id, WY_EVENT_PRESENCE_ENTER_COMPLETED, WY_PRESENCE_PHASE_VISIBLE);
    } else {
      PresenceEnterPhase(data, WY_PRESENCE_PHASE_ENTERING);
      const uint64_t generation = data.presence_generation;
      if (!PresenceActiveContains(runtime, id)) {
        runtime.presence_active.push_back(id);
      }
      MarkPaintDirty(ctx, id);
      if (visibility_changed) {
        DispatchVisibilityEvent(ctx, id, true);
        if (!PresenceStillCurrent(ctx, id, generation)) {
          return WY_OK;
        }
      }
      DispatchPresenceEvent(ctx, id, WY_EVENT_PRESENCE_PHASE_CHANGED, WY_PRESENCE_PHASE_ENTERING);
    }
    return WY_OK;
  }

  if (action == WY_ACTION_PRESENCE_HIDE) {
    if (phase == WY_PRESENCE_PHASE_HIDDEN || phase == WY_PRESENCE_PHASE_EXITING) {
      return WY_OK;
    }
    const bool immediate = data.presence_exit_ms == 0 || reduced_motion;
    if (!immediate && !PresenceActiveContains(runtime, id)) {
      const wy_status reserved = PresenceReserveActiveSlot(ctx, runtime);
      if (reserved != WY_OK) {
        return reserved;
      }
    }
    data.presence_elapsed_ms = 0.0;
    if (immediate) {
      PresenceRemoveActive(runtime, id);
      PresenceEnterPhase(data, WY_PRESENCE_PHASE_HIDDEN);
      const uint64_t generation = data.presence_generation;
      bool visibility_changed = false;
      if (data.presence_hide_on_exit && node->visible) {
        node->visible = false;
        MarkDirty(ctx, id);
        A11yNotifyStructure(ctx, id);
        visibility_changed = true;
      }
      if (!visibility_changed) {
        MarkPaintDirty(ctx, id);
      } else {
        DispatchVisibilityEvent(ctx, id, false);
        if (!PresenceStillCurrent(ctx, id, generation)) {
          return WY_OK;
        }
      }
      DispatchPresenceEvent(ctx, id, WY_EVENT_PRESENCE_PHASE_CHANGED, WY_PRESENCE_PHASE_HIDDEN);
      if (!PresenceStillCurrent(ctx, id, generation)) {
        return WY_OK;
      }
      DispatchPresenceEvent(ctx, id, WY_EVENT_PRESENCE_EXIT_COMPLETED, WY_PRESENCE_PHASE_HIDDEN);
    } else {
      PresenceEnterPhase(data, WY_PRESENCE_PHASE_EXITING);
      if (!PresenceActiveContains(runtime, id)) {
        runtime.presence_active.push_back(id);
      }
      MarkPaintDirty(ctx, id);
      DispatchPresenceEvent(ctx, id, WY_EVENT_PRESENCE_PHASE_CHANGED, WY_PRESENCE_PHASE_EXITING);
    }
    return WY_OK;
  }

  return WY_ERR_UNSUPPORTED;
}

void PresenceFillState(wy_context* ctx, wy_node id, const ComponentData* data,
                       wy_presence_state* out) {
  if (out == nullptr) {
    return;
  }
  out->struct_size = WY_PRESENCE_STATE_MIN_SIZE;
  out->flags = 0;
  out->phase = PresencePhaseFor(ctx, id, data);
  out->reduced_motion = PresenceReducedMotion(ctx) ? 1u : 0u;
  out->elapsed_ms = data != nullptr ? data->presence_elapsed_ms : 0.0;
  out->enter_ms = data != nullptr ? data->presence_enter_ms : 0u;
  out->exit_ms = data != nullptr ? data->presence_exit_ms : 0u;
  out->hide_on_exit = (data == nullptr || data->presence_hide_on_exit) ? 1u : 0u;
  out->component = id;
}

void AdvancePresence(wy_context* ctx, double dt) {
  if (ctx == nullptr || ctx->app.components == nullptr || !IsOwnerThread(ctx) ||
      !std::isfinite(dt) || dt <= 0.0) {
    return;
  }
  ComponentRuntime& runtime = *ctx->app.components;
  if (runtime.presence_active.empty()) {
    return;
  }
  try {
    runtime.presence_scratch.clear();
    runtime.presence_scratch.reserve(runtime.presence_active.size());
  } catch (...) {
    return;
  }
  // Use a dedicated scratch vector: completion callbacks may re-enter presence
  // actions and mutate runtime.presence_active.
  try {
    runtime.presence_scratch.assign(runtime.presence_active.begin(), runtime.presence_active.end());
  } catch (...) {
    runtime.presence_scratch.clear();
    return;
  }
  const double delta_ms = dt * 1000.0;
  const bool reduced_motion = PresenceReducedMotion(ctx);
  for (wy_node id : runtime.presence_scratch) {
    Node* node = FindNode(ctx, id);
    ComponentData* data = DataFor(ctx, id);
    if (node == nullptr || data == nullptr || !data->presence_started) {
      PresenceRemoveActive(runtime, id);
      continue;
    }
    if (data->presence_phase == WY_PRESENCE_PHASE_ENTERING) {
      const uint32_t duration = data->presence_enter_ms;
      const double next = data->presence_elapsed_ms + delta_ms;
      if (reduced_motion || duration == 0 || !std::isfinite(next) ||
          next >= static_cast<double>(duration)) {
        data->presence_elapsed_ms = duration == 0 ? 0.0 : static_cast<double>(duration);
        PresenceRemoveActive(runtime, id);
        PresenceEnterPhase(*data, WY_PRESENCE_PHASE_VISIBLE);
        const uint64_t generation = data->presence_generation;
        MarkPaintDirty(ctx, id);
        DispatchPresenceEvent(ctx, id, WY_EVENT_PRESENCE_PHASE_CHANGED, WY_PRESENCE_PHASE_VISIBLE);
        if (!PresenceStillCurrent(ctx, id, generation)) {
          continue;
        }
        DispatchPresenceEvent(ctx, id, WY_EVENT_PRESENCE_ENTER_COMPLETED,
                              WY_PRESENCE_PHASE_VISIBLE);
      } else if (next > data->presence_elapsed_ms) {
        data->presence_elapsed_ms = next;
        MarkPaintDirty(ctx, id);
      }
    } else if (data->presence_phase == WY_PRESENCE_PHASE_EXITING) {
      const uint32_t duration = data->presence_exit_ms;
      const double next = data->presence_elapsed_ms + delta_ms;
      if (reduced_motion || duration == 0 || !std::isfinite(next) ||
          next >= static_cast<double>(duration)) {
        data->presence_elapsed_ms = duration == 0 ? 0.0 : static_cast<double>(duration);
        PresenceRemoveActive(runtime, id);
        PresenceEnterPhase(*data, WY_PRESENCE_PHASE_HIDDEN);
        const uint64_t generation = data->presence_generation;
        bool visibility_changed = false;
        if (data->presence_hide_on_exit && node->visible) {
          node->visible = false;
          MarkDirty(ctx, id);
          A11yNotifyStructure(ctx, id);
          visibility_changed = true;
        }
        if (!visibility_changed) {
          MarkPaintDirty(ctx, id);
        } else {
          DispatchVisibilityEvent(ctx, id, false);
          if (!PresenceStillCurrent(ctx, id, generation)) {
            continue;
          }
        }
        DispatchPresenceEvent(ctx, id, WY_EVENT_PRESENCE_PHASE_CHANGED, WY_PRESENCE_PHASE_HIDDEN);
        if (!PresenceStillCurrent(ctx, id, generation)) {
          continue;
        }
        DispatchPresenceEvent(ctx, id, WY_EVENT_PRESENCE_EXIT_COMPLETED, WY_PRESENCE_PHASE_HIDDEN);
      } else if (next > data->presence_elapsed_ms) {
        data->presence_elapsed_ms = next;
        MarkPaintDirty(ctx, id);
      }
    } else {
      PresenceRemoveActive(runtime, id);
    }
  }
  runtime.presence_scratch.clear();
}

void PresenceHandleSubtreeDestroyed(wy_context* ctx, wy_node root) {
  if (ctx == nullptr || ctx->app.components == nullptr || root == 0) {
    return;
  }
  ComponentRuntime& runtime = *ctx->app.components;
  auto in_destroyed = [&](wy_node id) { return IsNodeInSubtree(ctx, id, root); };
  runtime.presence_active.erase(
      std::remove_if(runtime.presence_active.begin(), runtime.presence_active.end(), in_destroyed),
      runtime.presence_active.end());
  runtime.timed_2d_nodes.erase(
      std::remove_if(runtime.timed_2d_nodes.begin(), runtime.timed_2d_nodes.end(), in_destroyed),
      runtime.timed_2d_nodes.end());
}

void PresenceResetState(wy_context* ctx, wy_node id, ComponentData& data) {
  if (ctx != nullptr && ctx->app.components != nullptr) {
    PresenceRemoveActive(*ctx->app.components, id);
  }
  const Node* node = FindNode(ctx, id);
  data.presence_phase =
      node != nullptr && node->visible ? WY_PRESENCE_PHASE_VISIBLE : WY_PRESENCE_PHASE_HIDDEN;
  data.presence_started = false;
  data.presence_hide_on_exit = true;
  data.presence_generation = 0;
  data.presence_enter_ms = 0;
  data.presence_exit_ms = 0;
  data.presence_elapsed_ms = 0.0;
}

bool PresenceNodeInteractive(const wy_context* ctx, wy_node id) {
  if (ctx == nullptr || ctx->app.components == nullptr || id == 0 ||
      ctx->app.components->presence_active.empty()) {
    return true;
  }
  wy_node cursor = id;
  for (int depth = 0; cursor != 0 && depth < 4096; ++depth) {
    const ComponentData* data = DataFor(ctx, cursor);
    if (data != nullptr && data->presence_started &&
        data->presence_phase == WY_PRESENCE_PHASE_EXITING) {
      return false;
    }
    const Node* node = FindNode(ctx, cursor);
    if (node == nullptr) {
      break;
    }
    cursor = node->parent;
  }
  return true;
}

bool PresenceHasActiveMotion(const wy_context* ctx) {
  return ctx != nullptr && ctx->app.components != nullptr &&
         !ctx->app.components->presence_active.empty();
}

}  // namespace wenyi
