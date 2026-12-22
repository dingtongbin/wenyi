// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Android capability and local E2E probe hosted by SDLActivity. It consumes
// only the public wenyi C ABI and runs the shared View3D (type 26) + MediaView
// (type 29) probe scene with the packaged test-only external media-core fixture
// (no audio device). Real touch/back input is handled by the interactive loop.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstdio>
#include <cstring>

#include "e2e_scene.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

namespace {

struct ProbeState {
  wy_context* ctx = nullptr;
  wy_window* window = nullptr;
  wy_node status_node = 0;
  bool running = true;
  bool minimized = false;
  bool repaint = false;
  bool scene_dirty = false;
  bool presented_once = false;
  uint32_t pointer_events = 0;
  uint32_t key_events = 0;
  uint32_t text_events = 0;
  char status_text[160] = "pointer 0  key 0  text 0";
  wenyi_e2e::ProbeState e2e;
  int last_media_state = -1;
  int last_picked_events = 0;
  bool loop_present_failed = false;
};

void AndroidE2ELog(void* user, const char* line) {
  (void)user;
  if (line != nullptr) {
    SDL_Log("wenyi-probe: %s", line);
  }
}

bool ReadMediaI64(wy_context* ctx, wy_component media, uint32_t prop, int64_t* out) {
  if (ctx == nullptr || media == 0 || out == nullptr) {
    return false;
  }
  wy_value value = wy_value_zero();
  if (wy_component_get(ctx, media, prop, &value) != WY_OK) {
    return false;
  }
  if (value.kind == WY_VALUE_I64) {
    *out = value.i64;
    return true;
  }
  if (value.kind == WY_VALUE_U64) {
    *out = static_cast<int64_t>(value.u64);
    return true;
  }
  return false;
}

void UpdateStatusText(ProbeState* state) {
  if (state == nullptr || state->ctx == nullptr || state->status_node == 0) {
    return;
  }
  std::snprintf(state->status_text, sizeof(state->status_text), "pointer %u  key %u  text %u",
                state->pointer_events, state->key_events, state->text_events);
  (void)wy_node_set_text(state->ctx, state->status_node, state->status_text,
                         static_cast<uint32_t>(std::strlen(state->status_text)));
}

int OnNodeEvent(void* user, const wy_event* event) {
  auto* state = static_cast<ProbeState*>(user);
  if (state == nullptr || event == nullptr) {
    return 0;
  }
  switch (event->type) {
    case WY_EVENT_POINTER_DOWN:
      ++state->pointer_events;
      SDL_Log("wenyi-probe: pointer_down id=%d type=%d x=%.1f y=%.1f pressure=%.2f",
              event->pointer_id, event->pointer_type, static_cast<double>(event->x),
              static_cast<double>(event->y), static_cast<double>(event->pressure));
      state->scene_dirty = true;
      state->repaint = true;
      break;
    case WY_EVENT_POINTER_UP:
      ++state->pointer_events;
      SDL_Log("wenyi-probe: pointer_up id=%d type=%d x=%.1f y=%.1f pressure=%.2f",
              event->pointer_id, event->pointer_type, static_cast<double>(event->x),
              static_cast<double>(event->y), static_cast<double>(event->pressure));
      state->scene_dirty = true;
      state->repaint = true;
      break;
    case WY_EVENT_POINTER_CANCEL:
      SDL_Log("wenyi-probe: pointer_cancel id=%d type=%d", event->pointer_id, event->pointer_type);
      state->repaint = true;
      break;
    case WY_EVENT_KEY_DOWN:
      ++state->key_events;
      SDL_Log("wenyi-probe: key_down key=%d modifiers=%u", static_cast<int>(event->key),
              event->modifiers);
      state->scene_dirty = true;
      state->repaint = true;
      if (event->key == WY_KEY_ESCAPE) {
        SDL_Log("wenyi-probe: back/escape requested quit");
        state->running = false;
        return 1;
      }
      break;
    case WY_EVENT_TEXT_INPUT:
      ++state->text_events;
      SDL_Log("wenyi-probe: text_input text=%.*s", static_cast<int>(event->text_len),
              event->text != nullptr ? event->text : "");
      state->scene_dirty = true;
      state->repaint = true;
      break;
    case WY_EVENT_GESTURE:
      SDL_Log("wenyi-probe: gesture kind=%d scale=%.3f", event->gesture,
              static_cast<double>(event->gesture_scale));
      break;
    default:
      break;
  }
  return 0;
}

int OnWindowEvent(void* user, const wy_window_event* event) {
  auto* state = static_cast<ProbeState*>(user);
  if (state == nullptr || event == nullptr) {
    return 0;
  }
  SDL_Log("wenyi-probe: window_event type=%d width=%d height=%d scale=%.2f", event->type,
          event->width, event->height, static_cast<double>(event->scale));
  switch (event->type) {
    case WY_WINDOW_EVENT_QUIT:
    case WY_WINDOW_EVENT_CLOSE_REQUESTED:
      state->running = false;
      return 1;
    case WY_WINDOW_EVENT_MINIMIZED:
      state->minimized = true;
      return 0;
    case WY_WINDOW_EVENT_RESTORED:
    case WY_WINDOW_EVENT_MAXIMIZED:
    case WY_WINDOW_EVENT_RESIZED:
    case WY_WINDOW_EVENT_DPI_CHANGED:
    case WY_WINDOW_EVENT_EXPOSED:
    case WY_WINDOW_EVENT_FOCUS_GAINED:
    case WY_WINDOW_EVENT_THEME_CHANGED:
      state->minimized = false;
      state->repaint = true;
      return 0;
    case WY_WINDOW_EVENT_FOCUS_LOST:
      state->repaint = true;
      return 0;
    default:
      return 0;
  }
}

void LogProbeState(ProbeState* state, const char* stage) {
  if (state == nullptr || state->ctx == nullptr) {
    return;
  }
  wy_info info = {};
  info.struct_size = sizeof(info);
  wy_window_metrics metrics = {};
  metrics.struct_size = sizeof(metrics);
  wy_present_stats present = {};
  wy_present_stats_init(&present);
  wy_scale_info scale = {};
  scale.struct_size = sizeof(scale);
  (void)wy_context_get_info(state->ctx, &info, sizeof(info));
  (void)wy_window_get_metrics(state->window, &metrics, sizeof(metrics));
  (void)wy_context_get_present_stats(state->ctx, &present);
  (void)wy_context_get_scale_info(state->ctx, &scale);
  SDL_Log(
      "wenyi-probe: %s platform=%s backend=%s driver=%s renderer=%d input=0x%x services=0x%x "
      "fonts=0x%x pixel=%dx%d logical=%dx%d layout=%dx%d scale=%.2f presents=%u software=%u",
      stage, info.platform_id != nullptr ? info.platform_id : "?",
      info.backend_id != nullptr ? info.backend_id : "?",
      info.driver != nullptr ? info.driver : "?", static_cast<int>(info.renderer),
      info.input_capabilities, info.service_capabilities, info.font_capabilities,
      metrics.pixel_width, metrics.pixel_height, metrics.logical_width, metrics.logical_height,
      scale.layout_width, scale.layout_height, static_cast<double>(metrics.display_scale),
      present.present_frames, present.software_presents);
}

int RunProbe() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 800;
  config.height = 600;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 1;
  config.headless = 0;
  wy_context* ctx = nullptr;
  if (wy_context_create_ex(&config, &ctx) != WY_OK || ctx == nullptr) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "wenyi-probe: context create failed");
    return 1;
  }

  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = "wenyi-e2e";
  desc.width = 800;
  desc.height = 600;
  desc.resizable = 1;
  desc.high_dpi = 1;
  desc.centered = 1;
  wy_window* window = nullptr;
  const wy_status window_status = wy_window_create(ctx, &desc, &window);
  if (window_status != WY_OK || window == nullptr) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "wenyi-probe: window create failed status=%d (%s)",
                 static_cast<int>(window_status), wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return 1;
  }

  ProbeState state;
  state.ctx = ctx;
  state.window = window;
  state.e2e.ctx = ctx;
  state.e2e.window = window;
  wenyi_e2e::ProbeSetLog(&state.e2e, &AndroidE2ELog, &state);

  // Pump once so the Android surface size/density resize reaches the context
  // before the probe computes its absolute layout rectangles.
  (void)wy_window_pump_events(window, &OnWindowEvent, &state);

  const bool unavailable_ok = wenyi_e2e::ProbeRunUnavailableCoreChecks(&state.e2e);
  const bool scene_built = state.running && wenyi_e2e::ProbeBuildScene(&state.e2e, true);
  bool scene_checked = false;
  if (scene_built) {
    state.status_node = state.e2e.status_text;
    const uint32_t event_mask =
        WY_EVENT_MASK(WY_EVENT_POINTER_DOWN) | WY_EVENT_MASK(WY_EVENT_POINTER_UP) |
        WY_EVENT_MASK(WY_EVENT_POINTER_CANCEL) | WY_EVENT_MASK(WY_EVENT_KEY_DOWN) |
        WY_EVENT_MASK(WY_EVENT_TEXT_INPUT) | WY_EVENT_MASK(WY_EVENT_GESTURE);
    (void)wy_node_on_event(ctx, wy_context_root(ctx), event_mask, &OnNodeEvent, &state);
    (void)wy_node_set_focus(ctx, wy_context_root(ctx), 1);
    scene_checked = wenyi_e2e::ProbeRunSceneChecks(&state.e2e, true, nullptr, true);
    LogProbeState(&state, "first_frame");
    state.last_media_state = static_cast<int>(state.e2e.media_last_state);
    state.last_picked_events = state.e2e.picked_events;
    state.presented_once = true;
    SDL_Log("wenyi-probe: e2e result=%s unavailable=%d scene_built=%d scene_checked=%d "
            "checks=%d failed=%d",
            (unavailable_ok && scene_built && scene_checked && state.e2e.failed == 0) ? "PASS"
                                                                                     : "FAIL",
            unavailable_ok ? 1 : 0, scene_built ? 1 : 0, scene_checked ? 1 : 0,
            state.e2e.passed, state.e2e.failed);
  }

  state.repaint = false;
  while (state.running && wy_context_should_quit(ctx) == 0) {
    state.repaint = false;
    if (wy_window_pump_events(window, &OnWindowEvent, &state) != WY_OK || !state.running) {
      break;
    }
    if (state.scene_dirty) {
      UpdateStatusText(&state);
      state.scene_dirty = false;
    }
    if (state.minimized) {
      (void)wy_context_wait_idle(ctx, 32);
      continue;
    }
    int64_t media_state = -1;
    if (state.e2e.media != 0 &&
        ReadMediaI64(ctx, state.e2e.media, WY_PROP_MEDIA_STATE, &media_state)) {
      if (static_cast<int>(media_state) != state.last_media_state) {
        state.last_media_state = static_cast<int>(media_state);
        int64_t position = -1;
        (void)ReadMediaI64(ctx, state.e2e.media, WY_PROP_MEDIA_POSITION_MS, &position);
        SDL_Log("wenyi-probe: media_state state=%d position=%lld", static_cast<int>(media_state),
                static_cast<long long>(position));
        state.repaint = true;
      }
    }
    if (state.e2e.picked_events != state.last_picked_events) {
      state.last_picked_events = state.e2e.picked_events;
      SDL_Log("wenyi-probe: pick_event count=%d instance=%llu", state.e2e.picked_events,
              static_cast<unsigned long long>(state.e2e.last_picked_instance));
      state.repaint = true;
    }
    const bool playing = media_state == WY_MEDIA_STATE_PLAYING;
    if (playing) {
      const wy_status frame_status = wy_context_frame(ctx, 0.016);
      if (frame_status != WY_OK) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "wenyi-probe: frame failed status=%d (%s)",
                     static_cast<int>(frame_status), wy_context_last_error(ctx));
        state.loop_present_failed = true;
        break;
      }
      const wy_status present_status = wy_context_present(ctx);
      if (present_status != WY_OK) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "wenyi-probe: present failed status=%d (%s)",
                     static_cast<int>(present_status), wy_context_last_error(ctx));
        state.loop_present_failed = true;
        break;
      }
    } else if (state.repaint) {
      wy_context_request_frame(ctx);
      if (wy_context_commit(ctx, WY_COMMIT_NONE) != 0) {
        const wy_status present_status = wy_context_present(ctx);
        if (present_status != WY_OK) {
          SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "wenyi-probe: present failed status=%d (%s)",
                       static_cast<int>(present_status), wy_context_last_error(ctx));
          state.loop_present_failed = true;
          break;
        }
      }
    }
    (void)wy_context_wait_idle(ctx, 16);
  }

  LogProbeState(&state, "shutdown");
  wenyi_e2e::ProbeDestroyScene(&state.e2e);
  wy_window_destroy(window);
  wy_context_destroy(ctx);
  const bool passed = unavailable_ok && scene_built && scene_checked && state.e2e.failed == 0 &&
                      !state.loop_present_failed;
  return passed ? 0 : 1;
}

}  // namespace

int main(int argc, char* argv[]) {
  (void)argc;
  (void)argv;
  return RunProbe();
}
