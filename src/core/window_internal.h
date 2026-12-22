// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <deque>
#include <memory>
#include <string>

#include "wenyi/wenyi.h"

struct wy_context;
struct wy_surface;

// One asynchronous file-dialog request owned by a framework window.
struct PendingFileDialog {
  uint64_t request_id = 0;
  wy_file_dialog_fn fn = nullptr;
  void* user = nullptr;
};

// Framework window state. The public ABI keeps wy_window opaque; core and
// deterministic window-contract tests share this definition.
//
// `ctx` is the application context. `scene` is the window-scoped scene context;
// it aliases `ctx` for the first window (preserving the legacy single-window
// API) and owns a separate scene for every additional window. `owned_scene` is
// non-null only for additional windows and keeps that scene alive.
struct wy_window {
  wy_context* ctx = nullptr;
  wy_context* scene = nullptr;
  std::unique_ptr<wy_context> owned_scene;
  void* platform_window = nullptr;
  wy_surface* surface = nullptr;
  std::string title;
  int32_t logical_width = 0;
  int32_t logical_height = 0;
  int32_t pixel_width = 0;
  int32_t pixel_height = 0;
  // Native monitor DPI (physical pixels per logical unit).
  float device_scale = 1.0f;
  // Effective physical pixels per client logical unit for the current surface.
  float content_scale = 1.0f;
  uint32_t display_index = WY_WINDOW_DISPLAY_PRIMARY;
  // The adapter reports and consumes native sizes/positions/events in physical
  // pixels (SDL3 on Windows). `high_dpi` requests logical * display-scale
  // native sizing, so the core converts sizes, placement and event coordinates.
  bool pixel_coordinates = false;
  bool high_dpi = false;
  bool minimized = false;
  bool fullscreen = false;
  bool maximized = false;
  // Guards re-entrant live-resize notifications from nested platform work.
  bool live_resize_active = false;
  bool suppress_live_resize = false;
  bool focused = false;
  bool visible = false;
  // Custom chrome and native owner/modal state.
  bool custom_chrome = false;
  wy_window_chrome_metrics chrome_metrics = {};
  wy_window* parent = nullptr;
  bool modal = false;
  // Generic window backdrop request and resolved state.
  wy_window_backdrop_desc backdrop_request = {};
  wy_window_backdrop_state backdrop_state = {};
  // Synthetic events queued by framework APIs (for example a titlebar close
  // request) and drained before platform events.
  std::deque<wy_window_event> pending_events;
  // At most one file dialog per window; the callback runs from the event pump.
  PendingFileDialog pending_file_dialog;
  // Last throttled platform safe-area/keyboard inset poll (steady clock ns).
  uint64_t content_insets_poll_ns = 0;
};

namespace wenyi {

// Drains native file-dialog completions and invokes the pending app callback on
// the UI thread. May be called from any window/context event pump. If the
// callback destroys the window, the pump stops without touching freed state.
void PumpWindowDialogs(wy_window* window);

// Throttled insets poll for hosts whose keyboard/inset callback can arrive a
// frame before the platform geometry settles (or whose hide event carries the
// previous IME rect). Safe to call from wy_window_poll_event on every pump.
void PollWindowContentInsets(wy_window* window);

// Immediate platform inset refresh without re-querying window size/DPI.
void RefreshWindowContentInsets(wy_window* window);

}  // namespace wenyi
