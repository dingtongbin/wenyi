// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Real Windows input gate. A real SDL3 framework window receives normalized
// keyboard, pointer, pen, touch and gesture events through the adapter and the
// widgets see them only through wy_window_poll_event. The test pushes SDL
// events into the native queue; it skips 77 on a host without an interactive
// video device.

#include <SDL3/SDL.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_components.h"

namespace {

int32_t OnActivated(void* user, const wy_component_event*) {
  ++*static_cast<int*>(user);
  return WY_EVENT_STOP;
}

std::string ComponentText(wy_context* ctx, wy_component component) {
  wy_str value = {};
  if (wy_component_get_str(ctx, component, WY_PROP_TEXT, &value) != WY_OK) {
    return {};
  }
  return std::string(value.data != nullptr ? value.data : "", value.len);
}

bool ComponentHovered(wy_context* ctx, wy_component component) {
  wy_value value = wy_value_zero();
  if (wy_component_get(ctx, component, WY_PROP_HOVERED, &value) != WY_OK) {
    return false;
  }
  return value.u64 != 0;
}

struct Probe {
  int downs = 0;
  int gestures = 0;
  int focus_ins = 0;
  int32_t pointer_id = 0;
  int32_t pointer_type = WY_POINTER_TYPE_UNKNOWN;
  float pressure = 0.0f;
  float gesture_scale = 0.0f;
  wy_node focus_target = 0;
};

void RunPostedTask(void* user) {
  if (user != nullptr) {
    ++*static_cast<int*>(user);
  }
}

int RecordEvent(void* user, const wy_event* event) {
  if (user == nullptr || event == nullptr) {
    return 0;
  }
  auto* probe = static_cast<Probe*>(user);
  if (event->type == WY_EVENT_POINTER_DOWN) {
    ++probe->downs;
    probe->pointer_id = event->pointer_id;
    probe->pointer_type = event->pointer_type;
    probe->pressure = event->pressure;
  } else if (event->type == WY_EVENT_GESTURE) {
    ++probe->gestures;
    probe->gesture_scale = event->gesture_scale;
  } else if (event->type == WY_EVENT_FOCUS_IN) {
    ++probe->focus_ins;
    probe->focus_target = event->target;
  }
  return 0;
}

SDL_WindowID NativeWindowId() {
  int count = 0;
  SDL_Window** windows = SDL_GetWindows(&count);
  if (windows == nullptr || count <= 0) {
    return 0;
  }
  const SDL_WindowID id = SDL_GetWindowID(windows[0]);
  SDL_free(windows);
  return id;
}

void PushKey(SDL_WindowID window, int32_t key, SDL_Keymod modifiers, bool down,
             bool repeat = false) {
  SDL_Event event = {};
  event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  event.key.windowID = window;
  event.key.key = static_cast<SDL_Keycode>(key);
  event.key.mod = modifiers;
  event.key.down = down;
  event.key.repeat = repeat;
  SDL_PushEvent(&event);
}

void PushText(SDL_WindowID window, const char* text) {
  SDL_Event event = {};
  event.type = SDL_EVENT_TEXT_INPUT;
  event.text.windowID = window;
  event.text.text = text;
  SDL_PushEvent(&event);
}

void PushMouse(SDL_WindowID window, int32_t type, float x, float y, int32_t button,
               SDL_MouseID which) {
  SDL_Event event = {};
  event.type = static_cast<SDL_EventType>(type);
  if (type == SDL_EVENT_MOUSE_MOTION) {
    event.motion.windowID = window;
    event.motion.which = which;
    event.motion.x = x;
    event.motion.y = y;
  } else {
    event.button.windowID = window;
    event.button.which = which;
    event.button.button = static_cast<Uint8>(button);
    event.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
    event.button.x = x;
    event.button.y = y;
  }
  SDL_PushEvent(&event);
}

void PushPenAxis(SDL_WindowID window, SDL_PenID which, float pressure) {
  SDL_Event event = {};
  event.type = SDL_EVENT_PEN_AXIS;
  event.paxis.windowID = window;
  event.paxis.which = which;
  event.paxis.axis = SDL_PEN_AXIS_PRESSURE;
  event.paxis.value = pressure;
  SDL_PushEvent(&event);
}

void PushPenTouch(SDL_WindowID window, SDL_PenID which, float x, float y, bool down) {
  SDL_Event event = {};
  event.type = down ? SDL_EVENT_PEN_DOWN : SDL_EVENT_PEN_UP;
  event.ptouch.windowID = window;
  event.ptouch.which = which;
  event.ptouch.x = x;
  event.ptouch.y = y;
  event.ptouch.down = down;
  SDL_PushEvent(&event);
}

void PushFinger(SDL_WindowID window, SDL_FingerID finger, float x, float y, bool down,
                float pressure) {
  SDL_Event event = {};
  event.type = down ? SDL_EVENT_FINGER_DOWN : SDL_EVENT_FINGER_UP;
  event.tfinger.windowID = window;
  event.tfinger.touchID = 1;
  event.tfinger.fingerID = finger;
  event.tfinger.x = x;
  event.tfinger.y = y;
  event.tfinger.pressure = pressure;
  SDL_PushEvent(&event);
}

void PushPinch(SDL_WindowID window, float scale) {
  SDL_Event event = {};
  event.type = SDL_EVENT_PINCH_UPDATE;
  event.pinch.windowID = window;
  event.pinch.scale = scale;
  SDL_PushEvent(&event);
}

bool Drain(wy_window* window) {
  wy_window_event event = {};
  while (wy_window_poll_event(window, &event) == WY_OK && event.type != WY_WINDOW_EVENT_NONE) {
  }
  return true;
}

int Fail(const char* message) {
  std::fprintf(stderr, "windows input failed: %s\n", message);
  return 1;
}

}  // namespace

int main() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 400;
  config.height = 300;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.headless = 0;
  config.allow_software_fallback = 1;
  wy_context* ctx = nullptr;
  if (wy_context_create_ex(&config, &ctx) != WY_OK || ctx == nullptr) {
    std::printf("windows input skipped: context unavailable\n");
    return 77;
  }
  wy_info info = {};
  if (wy_context_get_info(ctx, &info, sizeof(info)) != WY_OK ||
      std::strcmp(info.platform_id, "sdl3") != 0) {
    std::printf("windows input skipped: SDL3 platform adapter unavailable\n");
    wy_context_destroy(ctx);
    return 77;
  }

  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.display = WY_DISPLAY_COLUMN;
  root_style.gap = 8.0f;
  root_style.padding[0] = 8.0f;
  root_style.padding[1] = 8.0f;
  root_style.padding[2] = 8.0f;
  root_style.padding[3] = 8.0f;
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_component_desc input_desc = {};
  input_desc.struct_size = WY_COMPONENT_DESC_MIN_SIZE;
  input_desc.type_id = WY_TYPE_INPUT;
  input_desc.parent = wy_context_root(ctx);
  wy_component input = 0;
  if (wy_component_create(ctx, &input_desc, &input) != WY_OK) {
    return Fail("create input");
  }
  wy_component_set_str(ctx, input, WY_PROP_PLACEHOLDER, "Type", 4);
  wy_a11y_info input_a11y = {};
  wy_a11y_info_init(&input_a11y);
  input_a11y.role = WY_A11Y_ROLE_TEXT_INPUT;
  input_a11y.name = "Type";
  input_a11y.input_scope = WY_INPUT_SCOPE_TEXT;
  wy_component_set_a11y(ctx, input, &input_a11y);

  wy_component_desc button_desc = {};
  button_desc.struct_size = WY_COMPONENT_DESC_MIN_SIZE;
  button_desc.type_id = WY_TYPE_BUTTON;
  button_desc.parent = wy_context_root(ctx);
  wy_component button = 0;
  if (wy_component_create(ctx, &button_desc, &button) != WY_OK) {
    return Fail("create button");
  }
  wy_component_set_str(ctx, button, WY_PROP_LABEL, "Press", 5);
  int clicks = 0;
  wy_subscription activation = 0;
  if (wy_button_on_activated(ctx, button, &OnActivated, &clicks, &activation) != WY_OK) {
    return Fail("button callback");
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);

  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = "wenyi Windows input gate";
  desc.width = 400;
  desc.height = 300;
  desc.resizable = 1;
  desc.centered = 1;
  wy_window* window = nullptr;
  if (wy_window_create(ctx, &desc, &window) != WY_OK || window == nullptr) {
    std::printf("windows input skipped: window unavailable (%s)\n", wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    return 77;
  }
  const SDL_WindowID native = NativeWindowId();
  if (native == 0) {
    std::printf("windows input skipped: native window id unavailable\n");
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 77;
  }
  // The headless test runner can start without foreground focus. Deliver the
  // normalized focus transition explicitly so active key/text/IME events are
  // accepted by the per-window input gate.
  SDL_Event focus_event = {};
  focus_event.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
  focus_event.window.windowID = native;
  SDL_PushEvent(&focus_event);
  Drain(window);

  // Public idle wait contract: timeout 0 returns immediately, a bounded idle
  // wait blocks until its deadline, and a native event wakes the wait early
  // without consuming the event before the next event pump.
  {
    const auto zero_begin = std::chrono::steady_clock::now();
    if (wy_context_wait_idle(ctx, 0) != WY_OK) {
      return Fail("wait_idle zero status");
    }
    const auto zero_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - zero_begin)
                             .count();
    if (zero_ms > 200) {
      return Fail("wait_idle zero blocked");
    }
    // A zero wait may still pump queued native events; drain them before
    // checking that an idle bounded wait reaches its deadline. Early wakeups
    // are valid only when an event became pending, so retry after draining.
    Drain(window);
    bool timed_out = false;
    for (int attempt = 0; attempt < 4 && !timed_out; ++attempt) {
      const auto timeout_begin = std::chrono::steady_clock::now();
      if (wy_context_wait_idle(ctx, 25) != WY_OK) {
        return Fail("wait_idle timeout status");
      }
      const auto timeout_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                  std::chrono::steady_clock::now() - timeout_begin)
                                  .count();
      if (timeout_ms >= 10) {
        timed_out = true;
        break;
      }
      Drain(window);
    }
    if (!timed_out) {
      return Fail("wait_idle timeout did not wait");
    }
    const auto wake_begin = std::chrono::steady_clock::now();
    std::thread waker([native]() {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      SDL_Event wake_event = {};
      wake_event.type = SDL_EVENT_TEXT_INPUT;
      wake_event.text.windowID = native;
      wake_event.text.text = "wake";
      SDL_PushEvent(&wake_event);
    });
    const wy_status wake_status = wy_context_wait_idle(ctx, 1000);
    const auto wake_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - wake_begin)
                             .count();
    waker.join();
    if (wake_status != WY_OK || wake_ms >= 500) {
      return Fail("wait_idle native event wake");
    }
    Drain(window);
  }

  // A foreign-thread context request wakes an idle owner wait promptly without
  // running any scene work on the posting thread.
  {
    const auto wake_begin = std::chrono::steady_clock::now();
    std::thread requester([ctx]() {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      wy_context_request_frame(ctx);
    });
    const wy_status wake_status = wy_context_wait_idle(ctx, 1000);
    const auto wake_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - wake_begin)
                             .count();
    requester.join();
    if (wake_status != WY_OK || wake_ms >= 500) {
      return Fail("wait_idle cross-thread wake");
    }
  }

  // A thread-safe immediate app task post also wakes the owner's idle wait;
  // the task itself still runs only from the owner-thread pump.
  {
    wy_app_config app_config = {};
    wy_app_config_init(&app_config);
    app_config.context = ctx;
    wy_app* app = nullptr;
    if (wy_app_create(&app_config, &app) != WY_OK || app == nullptr) {
      return Fail("app create for task wake");
    }
    int ran = 0;
    wy_status post_status = WY_ERR_INVALID_STATE;
    const auto wake_begin = std::chrono::steady_clock::now();
    std::thread poster([&]() {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      wy_app_task task = 0;
      post_status = wy_app_post_task(app, &RunPostedTask, &ran, &task);
    });
    const wy_status wake_status = wy_context_wait_idle(ctx, 1000);
    const auto wake_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - wake_begin)
                             .count();
    poster.join();
    if (wake_status != WY_OK || wake_ms >= 500 || post_status != WY_OK || ran != 0) {
      wy_app_destroy(app);
      return Fail("wait_idle cross-thread app task wake");
    }
    uint32_t pumped = 0;
    if (wy_app_pump_tasks(app, 1, &pumped) != WY_OK || pumped != 1 || ran != 1) {
      wy_app_destroy(app);
      return Fail("wait_idle cross-thread app task pump");
    }
    wy_app_destroy(app);
  }

  Probe pointer_probe;
  Probe gesture_probe;
  if (wy_node_on_event(ctx, button, WY_EVENT_MASK(WY_EVENT_POINTER_DOWN), &RecordEvent,
                       &pointer_probe) != WY_OK ||
      wy_node_on_event(ctx, wy_context_root(ctx),
                       WY_EVENT_MASK(WY_EVENT_GESTURE) | WY_EVENT_MASK(WY_EVENT_FOCUS_IN),
                       &RecordEvent, &gesture_probe) != WY_OK) {
    return Fail("probe hooks");
  }

  if (wy_node_set_focus(ctx, input, 1) != WY_OK) {
    return Fail("focus input");
  }
  SDL_PumpEvents();
  PushText(native, "abc");
  Drain(window);
  if (ComponentText(ctx, input) != "abc") {
    return Fail("text input");
  }

  // Tab focus traversal runs through the framework default key action.
  gesture_probe.focus_ins = 0;
  PushKey(native, SDLK_TAB, SDL_KMOD_NONE, true);
  PushKey(native, SDLK_TAB, SDL_KMOD_NONE, false);
  Drain(window);
  if (gesture_probe.focus_ins != 1 || gesture_probe.focus_target != button) {
    return Fail("tab focus");
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  const wy_rect label_rect = wy_node_get_layout(ctx, button);
  const float bx = label_rect.x + label_rect.w * 0.5f;
  const float by = label_rect.y + label_rect.h * 0.5f;

  wy_window_metrics metrics = {};
  if (wy_window_get_metrics(window, &metrics, sizeof(metrics)) != WY_OK ||
      metrics.logical_width <= 0 || metrics.logical_height <= 0 || metrics.pixel_width <= 0 ||
      metrics.pixel_height <= 0 || metrics.scale <= 0.0f) {
    return Fail("window metrics");
  }
  // SDL3 pointer/pen events use the native client pixel space on Windows. The
  // framework maps them back to logical scene coordinates using content scale.
  const float native_bx = bx * metrics.scale;
  const float native_by = by * metrics.scale;

  PushMouse(native, SDL_EVENT_MOUSE_MOTION, native_bx, native_by, 0, 5);
  Drain(window);
  if (!ComponentHovered(ctx, button)) {
    return Fail("pointer enter hover");
  }
  PushMouse(native, SDL_EVENT_MOUSE_BUTTON_DOWN, native_bx, native_by, 1, 5);
  PushMouse(native, SDL_EVENT_MOUSE_BUTTON_UP, native_bx, native_by, 1, 5);
  Drain(window);
  if (clicks != 1) {
    return Fail("pointer activation");
  }
  if (pointer_probe.downs != 1 || pointer_probe.pointer_id != 5 ||
      pointer_probe.pointer_type != WY_POINTER_TYPE_MOUSE) {
    return Fail("pointer identity");
  }
  PushMouse(native, SDL_EVENT_MOUSE_MOTION, 4.0f * metrics.scale, 4.0f * metrics.scale, 0, 5);
  Drain(window);
  if (ComponentHovered(ctx, button)) {
    return Fail("pointer leave hover");
  }

  // Pen pressure arrives on a separate axis event and must reach the pointer.
  PushPenAxis(native, 9, 0.7f);
  PushPenTouch(native, 9, native_bx, native_by, true);
  PushPenTouch(native, 9, native_bx, native_by, false);
  Drain(window);
  if (pointer_probe.pointer_type != WY_POINTER_TYPE_PEN || pointer_probe.pointer_id != 9 ||
      pointer_probe.pressure < 0.69f || pointer_probe.pressure > 0.71f) {
    return Fail("pen pressure");
  }

  // Touch is normalized from window-normalized coordinates.
  const float fx = bx / static_cast<float>(metrics.logical_width);
  const float fy = by / static_cast<float>(metrics.logical_height);
  PushFinger(native, 3, fx, fy, true, 0.8f);
  PushFinger(native, 3, fx, fy, false, 0.0f);
  Drain(window);
  if (pointer_probe.pointer_type != WY_POINTER_TYPE_TOUCH || pointer_probe.pressure < 0.79f) {
    return Fail("touch pointer");
  }

  PushPinch(native, 1.3f);
  Drain(window);
  if (gesture_probe.gestures != 1 || gesture_probe.gesture_scale < 1.29f) {
    return Fail("pinch gesture");
  }

  // Cursor and capture routes are real on SDL3.
  if ((info.input_capabilities & WY_INPUT_CAP_CURSOR) == 0 ||
      (info.input_capabilities & WY_INPUT_CAP_POINTER_CAPTURE) == 0) {
    return Fail("input capabilities");
  }
  if (wy_window_set_cursor(window, WY_CURSOR_IBEAM) != WY_OK ||
      wy_window_set_cursor(window, WY_CURSOR_HAND) != WY_OK) {
    return Fail("cursor shapes");
  }
  if (wy_window_set_pointer_capture(window, 1) != WY_OK ||
      wy_window_set_pointer_capture(window, 0) != WY_OK) {
    return Fail("pointer capture");
  }

  wy_component_unsubscribe(ctx, activation);
  wy_window_destroy(window);
  wy_context_destroy(ctx);
  std::printf(
      "windows input ok: keys=normalized pointer=enter/leave pen=touch=gesture cursor=ok\n");
  return 0;
}
