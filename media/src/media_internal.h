// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>

#include "core/component_runtime.h"
#include "core/internal.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_media_core.h"

namespace wenyi::media {

inline constexpr uint32_t kMaxSourceBytes = 64u * 1024u;
inline constexpr double kDefaultControlHeight = 36.0;
inline constexpr double kMinPlaybackRate = 0.25;
inline constexpr double kMaxPlaybackRate = 4.0;
inline constexpr double kPositionEventIntervalMs = 500.0;
inline constexpr int64_t kSeekStepMs = 5000;
inline constexpr uint32_t kMaxFrameDimension = 8192u;

struct MediaViewState {
  wy_context* ctx = nullptr;
  wy_node host = 0;
  wy_node canvas_node = 0;

  std::string source;
  int state = WY_MEDIA_STATE_IDLE;
  int64_t position_ms = 0;
  int64_t duration_ms = 0;
  double volume = 1.0;
  bool muted = false;
  bool loop = false;
  bool autoplay = false;
  double playback_rate = 1.0;
  bool controls_visible = true;
  bool audio_only = false;
  bool has_audio = false;
  bool has_video = false;
  uint32_t video_width = 0;
  uint32_t video_height = 0;
  std::string title;
  std::string error;
  bool buffering = false;
  bool backend_available = false;
  std::string backend_name;

  wy_color background_color = wy_color{20, 20, 24, 255};
  wy_color control_color = wy_color{235, 235, 235, 255};
  wy_color track_color = wy_color{90, 90, 96, 255};
  wy_color accent_color = wy_color{64, 140, 255, 255};
  double control_height = kDefaultControlHeight;

  bool focused = false;
  bool dirty = true;
  float last_layout_width = 0.0f;
  float last_layout_height = 0.0f;

  const wy_media_core_api* api = nullptr;
  wy_media_core_player player = 0;
  wy_texture frame_texture = 0;
  uint32_t frame_width = 0;
  uint32_t frame_height = 0;
  uint64_t frame_sequence = 0;
  bool has_frame = false;

  int64_t last_position_event_ms = -1;
  double position_event_accum_ms = 0.0;
  int pressed_control = 0; /* 0 none, 1 play, 2 mute, 3 surface */
  bool dragging_progress = false;
  int32_t drag_pointer_id = -1;
};

struct MediaGeometry {
  float width = 0.0f;
  float height = 0.0f;
  bool controls = false;
  float bar_y = 0.0f;
  float bar_h = 0.0f;
  float button = 0.0f;
  wy_rect play = {};
  wy_rect mute = {};
  wy_rect progress = {};
  wy_rect progress_hit = {};
  float time_x = 0.0f;
  float time_width = 0.0f;
};

inline MediaGeometry ComputeMediaGeometry(float width, float height, bool controls_visible,
                                          double control_height) {
  MediaGeometry geometry;
  geometry.width = width;
  geometry.height = height;
  if (width <= 0.0f || height <= 0.0f) {
    return geometry;
  }
  if (!controls_visible) {
    return geometry;
  }
  geometry.controls = true;
  const float requested = static_cast<float>(control_height);
  geometry.bar_h = std::min(height, std::max(20.0f, requested));
  geometry.bar_y = height - geometry.bar_h;
  geometry.button = std::min(24.0f, std::max(0.0f, geometry.bar_h - 8.0f));
  const float button_y = geometry.bar_y + (geometry.bar_h - geometry.button) * 0.5f;
  geometry.play = wy_rect{6.0f, button_y, geometry.button, geometry.button};
  geometry.mute =
      wy_rect{geometry.play.x + geometry.play.w + 4.0f, button_y, geometry.button, geometry.button};
  geometry.time_width = std::min(88.0f, std::max(0.0f, width * 0.3f));
  geometry.time_x = width - geometry.time_width;
  const float progress_x = geometry.mute.x + geometry.mute.w + 8.0f;
  const float progress_w = std::max(0.0f, geometry.time_x - 8.0f - progress_x);
  const float track_h = 4.0f;
  geometry.progress =
      wy_rect{progress_x, geometry.bar_y + (geometry.bar_h - track_h) * 0.5f, progress_w, track_h};
  geometry.progress_hit = wy_rect{progress_x, geometry.bar_y, progress_w, geometry.bar_h};
  return geometry;
}

void RenderCanvas(wy_context* ctx, MediaViewState& state);
void ReleaseFrameTexture(wy_context* ctx, MediaViewState& state);

}  // namespace wenyi::media
