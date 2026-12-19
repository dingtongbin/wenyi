// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Minimal Android capability probe hosted by SDLActivity. It consumes only the
// public wenyi C ABI and uses plain Box/Text nodes to show platform selection,
// renderer/backend selection, lifecycle transitions and touch/text input.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstdio>
#include <cstring>

#include "wenyi/wenyi.h"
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
};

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

void LogTree(ProbeState* state) {
  if (state == nullptr || state->ctx == nullptr) {
    return;
  }
  wy_buffer* buffer = nullptr;
  if (wy_context_dump_tree(state->ctx, &buffer) != WY_OK || buffer == nullptr) {
    return;
  }
  uint32_t size = 0;
  const char* data = wy_buffer_data(buffer, &size);
  if (data != nullptr && size > 0) {
    const int capped = static_cast<int>(size > 4096u ? 4096u : size);
    SDL_Log("wenyi-probe: tree=%.*s", capped, data);
  }
  wy_buffer_release(buffer);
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
  (void)wy_context_get_info(state->ctx, &info);
  (void)wy_window_get_metrics(state->window, &metrics);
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
  wy_window_desc_init(&desc);
  desc.title = "wenyi";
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

  wy_style root_style = {};
  wy_style_init(&root_style);
  root_style.width.kind = WY_LENGTH_PERCENT;
  root_style.width.value = 100.0f;
  root_style.height.kind = WY_LENGTH_PERCENT;
  root_style.height.value = 100.0f;
  root_style.background = wy_color{255, 255, 255, 255};
  (void)wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_text_style title_style = {};
  wy_text_style_init(&title_style);
  title_style.size = 28.0f;
  title_style.color = wy_color{0, 0, 0, 255};
  const char title_text[] = "wenyi Android";
  const wy_node title_node =
      wy_text_create(ctx, wy_context_root(ctx), title_text,
                     static_cast<uint32_t>(sizeof(title_text) - 1), &title_style);
  if (title_node == 0) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "wenyi-probe: title create failed (%s)",
                 wy_context_last_error(ctx));
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }

  wy_text_style status_style = {};
  wy_text_style_init(&status_style);
  status_style.size = 18.0f;
  status_style.color = wy_color{0, 0, 0, 255};
  state.status_node =
      wy_text_create(ctx, wy_context_root(ctx), state.status_text,
                     static_cast<uint32_t>(std::strlen(state.status_text)), &status_style);
  if (state.status_node == 0) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "wenyi-probe: status create failed (%s)",
                 wy_context_last_error(ctx));
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }

  const uint32_t event_mask =
      WY_EVENT_MASK(WY_EVENT_POINTER_DOWN) | WY_EVENT_MASK(WY_EVENT_POINTER_UP) |
      WY_EVENT_MASK(WY_EVENT_POINTER_CANCEL) | WY_EVENT_MASK(WY_EVENT_KEY_DOWN) |
      WY_EVENT_MASK(WY_EVENT_TEXT_INPUT) | WY_EVENT_MASK(WY_EVENT_GESTURE);
  (void)wy_node_on_event(ctx, wy_context_root(ctx), event_mask, &OnNodeEvent, &state);
  (void)wy_node_set_focus(ctx, wy_context_root(ctx), 1);

  state.repaint = true;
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
    if (state.repaint) {
      wy_context_request_frame(ctx);
      if (wy_context_commit(ctx, WY_COMMIT_NONE) != 0) {
        const wy_status present_status = wy_context_present(ctx);
        if (present_status != WY_OK) {
          SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "wenyi-probe: present failed status=%d (%s)",
                       static_cast<int>(present_status), wy_context_last_error(ctx));
          break;
        }
        if (!state.presented_once) {
          state.presented_once = true;
          LogProbeState(&state, "first_frame");
          LogTree(&state);
        }
      }
    }
    (void)wy_context_wait_idle(ctx, 16);
  }

  LogProbeState(&state, "shutdown");
  wy_window_destroy(window);
  wy_context_destroy(ctx);
  return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
  (void)argc;
  (void)argv;
  return RunProbe();
}
