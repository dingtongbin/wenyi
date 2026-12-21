// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "media_internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace wenyi::media {
namespace {

void FillRect(wy_canvas* canvas, const wy_rect& rect, wy_color color) {
  if (canvas == nullptr || rect.w <= 0.0f || rect.h <= 0.0f || color.a == 0) {
    return;
  }
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, rect, 0.0f, 0.0f);
  wy_canvas_fill(canvas, color, WY_FILL_NONZERO);
}

void FillTriangle(wy_canvas* canvas, float ax, float ay, float bx, float by, float cx, float cy,
                  wy_color color) {
  wy_canvas_begin_path(canvas);
  wy_canvas_move_to(canvas, ax, ay);
  wy_canvas_line_to(canvas, bx, by);
  wy_canvas_line_to(canvas, cx, cy);
  wy_canvas_close(canvas);
  wy_canvas_fill(canvas, color, WY_FILL_NONZERO);
}

void StrokeLine(wy_canvas* canvas, float x0, float y0, float x1, float y1, float width,
                wy_color color) {
  if (canvas == nullptr || width <= 0.0f) {
    return;
  }
  wy_stroke stroke = {};
  stroke.struct_size = sizeof(stroke);
  stroke.width = width;
  stroke.color = color;
  stroke.cap = WY_CAP_ROUND;
  stroke.join = WY_JOIN_ROUND;
  wy_canvas_begin_path(canvas);
  wy_canvas_move_to(canvas, x0, y0);
  wy_canvas_line_to(canvas, x1, y1);
  wy_canvas_stroke(canvas, &stroke);
}

const uint8_t kSegments[10][7] = {
    {1, 1, 1, 1, 1, 1, 0}, /* 0 */
    {0, 1, 1, 0, 0, 0, 0}, /* 1 */
    {1, 1, 0, 1, 1, 0, 1}, /* 2 */
    {1, 1, 1, 1, 0, 0, 1}, /* 3 */
    {0, 1, 1, 0, 0, 1, 1}, /* 4 */
    {1, 0, 1, 1, 0, 1, 1}, /* 5 */
    {1, 0, 1, 1, 1, 1, 1}, /* 6 */
    {1, 1, 1, 0, 0, 0, 0}, /* 7 */
    {1, 1, 1, 1, 1, 1, 1}, /* 8 */
    {1, 1, 1, 1, 0, 1, 1}, /* 9 */
};

void DrawDigit(wy_canvas* canvas, int digit, float x, float y, wy_color color) {
  if (digit < 0 || digit > 9) {
    return;
  }
  const float w = 5.0f;
  const float h = 9.0f;
  const float t = 1.5f;
  const uint8_t* segments = kSegments[digit];
  if (segments[0] != 0) {
    FillRect(canvas, wy_rect{x + t, y, w - 2.0f * t, t}, color);
  }
  if (segments[1] != 0) {
    FillRect(canvas, wy_rect{x + w - t, y + t, t, h * 0.5f - 1.5f * t}, color);
  }
  if (segments[2] != 0) {
    FillRect(canvas, wy_rect{x + w - t, y + h * 0.5f + 0.5f * t, t, h * 0.5f - 1.5f * t}, color);
  }
  if (segments[3] != 0) {
    FillRect(canvas, wy_rect{x + t, y + h - t, w - 2.0f * t, t}, color);
  }
  if (segments[4] != 0) {
    FillRect(canvas, wy_rect{x, y + h * 0.5f + 0.5f * t, t, h * 0.5f - 1.5f * t}, color);
  }
  if (segments[5] != 0) {
    FillRect(canvas, wy_rect{x, y + t, t, h * 0.5f - 1.5f * t}, color);
  }
  if (segments[6] != 0) {
    FillRect(canvas, wy_rect{x + t, y + h * 0.5f - 0.75f * t, w - 2.0f * t, t}, color);
  }
}

float DrawTimeText(wy_canvas* canvas, int64_t milliseconds, float x, float y, wy_color color) {
  const int64_t clamped = std::max<int64_t>(0, milliseconds);
  int64_t seconds = clamped / 1000;
  int64_t minutes = seconds / 60;
  seconds %= 60;
  if (minutes > 99) {
    minutes = 99;
    seconds = 59;
  }
  const int digits[4] = {static_cast<int>(minutes / 10), static_cast<int>(minutes % 10),
                         static_cast<int>(seconds / 10), static_cast<int>(seconds % 10)};
  float cursor = x;
  DrawDigit(canvas, digits[0], cursor, y, color);
  cursor += 7.0f;
  DrawDigit(canvas, digits[1], cursor, y, color);
  cursor += 7.0f;
  FillRect(canvas, wy_rect{cursor + 1.0f, y + 2.0f, 1.5f, 1.5f}, color);
  FillRect(canvas, wy_rect{cursor + 1.0f, y + 5.5f, 1.5f, 1.5f}, color);
  cursor += 4.5f;
  DrawDigit(canvas, digits[2], cursor, y, color);
  cursor += 7.0f;
  DrawDigit(canvas, digits[3], cursor, y, color);
  cursor += 5.0f;
  return cursor - x;
}

void DrawPlayPauseIcon(wy_canvas* canvas, const MediaGeometry& geometry,
                       const MediaViewState& state) {
  const float b = geometry.button;
  if (b <= 0.0f) {
    return;
  }
  const float x = geometry.play.x;
  const float y = geometry.play.y;
  if (state.state == WY_MEDIA_STATE_PLAYING) {
    FillRect(canvas, wy_rect{x + b * 0.28f, y + b * 0.2f, b * 0.16f, b * 0.6f},
             state.control_color);
    FillRect(canvas, wy_rect{x + b * 0.56f, y + b * 0.2f, b * 0.16f, b * 0.6f},
             state.control_color);
  } else {
    FillTriangle(canvas, x + b * 0.3f, y + b * 0.2f, x + b * 0.3f, y + b * 0.8f, x + b * 0.78f,
                 y + b * 0.5f, state.control_color);
  }
}

void DrawMuteIcon(wy_canvas* canvas, const MediaGeometry& geometry, const MediaViewState& state) {
  const float b = geometry.button;
  if (b <= 0.0f) {
    return;
  }
  const float x = geometry.mute.x;
  const float y = geometry.mute.y;
  FillRect(canvas, wy_rect{x + b * 0.18f, y + b * 0.38f, b * 0.2f, b * 0.24f}, state.control_color);
  FillTriangle(canvas, x + b * 0.36f, y + b * 0.28f, x + b * 0.56f, y + b * 0.16f, x + b * 0.56f,
               y + b * 0.84f, state.control_color);
  FillTriangle(canvas, x + b * 0.36f, y + b * 0.72f, x + b * 0.56f, y + b * 0.84f, x + b * 0.56f,
               y + b * 0.16f, state.control_color);
  if (state.muted) {
    StrokeLine(canvas, x + b * 0.18f, y + b * 0.82f, x + b * 0.82f, y + b * 0.18f,
               std::max(1.5f, b * 0.09f), state.accent_color);
  }
}

void DrawControls(wy_canvas* canvas, const MediaGeometry& geometry, const MediaViewState& state) {
  FillRect(canvas, wy_rect{0.0f, geometry.bar_y, geometry.width, geometry.bar_h},
           wy_color{0, 0, 0, 150});
  DrawPlayPauseIcon(canvas, geometry, state);
  DrawMuteIcon(canvas, geometry, state);

  if (geometry.progress.w > 0.0f) {
    FillRect(canvas, geometry.progress, state.track_color);
    double ratio = 0.0;
    if (state.duration_ms > 0) {
      ratio = static_cast<double>(state.position_ms) / static_cast<double>(state.duration_ms);
    }
    ratio = std::clamp(ratio, 0.0, 1.0);
    const float fill_w = geometry.progress.w * static_cast<float>(ratio);
    if (fill_w > 0.0f) {
      FillRect(canvas,
               wy_rect{geometry.progress.x, geometry.progress.y, fill_w, geometry.progress.h},
               state.accent_color);
    }
    const float thumb_h = std::min(geometry.bar_h - 8.0f, 12.0f);
    const float thumb_w = 3.0f;
    const float thumb_x =
        std::clamp(geometry.progress.x + fill_w - thumb_w * 0.5f, geometry.progress.x,
                   geometry.progress.x + geometry.progress.w - thumb_w);
    FillRect(canvas,
             wy_rect{thumb_x, geometry.bar_y + (geometry.bar_h - thumb_h) * 0.5f, thumb_w,
                     std::max(0.0f, thumb_h)},
             state.control_color);
  }

  if (geometry.time_width >= 64.0f) {
    const float y = geometry.bar_y + (geometry.bar_h - 9.0f) * 0.5f;
    float cursor = geometry.time_x + std::max(0.0f, (geometry.time_width - 72.0f) * 0.5f);
    cursor += DrawTimeText(canvas, state.position_ms, cursor, y, state.control_color);
    cursor += 3.0f;
    StrokeLine(canvas, cursor + 2.0f, y + 8.0f, cursor + 0.5f, y + 1.0f, 1.0f, state.track_color);
    cursor += 6.0f;
    (void)DrawTimeText(canvas, state.duration_ms, cursor, y, state.track_color);
  }
}

void DrawPlaceholder(wy_canvas* canvas, float width, float height, const MediaViewState& state) {
  const float center_x = width * 0.5f;
  const float center_y = height * 0.5f;
  const float heights[5] = {0.12f, 0.24f, 0.36f, 0.2f, 0.1f};
  const float bar_width = std::max(2.0f, std::min(6.0f, width * 0.02f));
  const float gap = bar_width * 0.6f;
  const float total = 5.0f * bar_width + 4.0f * gap;
  float x = center_x - total * 0.5f;
  for (int index = 0; index < 5; ++index) {
    const float bar_height = std::max(2.0f, height * heights[index]);
    const wy_color color = index == 2 ? state.accent_color : state.track_color;
    FillRect(canvas, wy_rect{x, center_y - bar_height * 0.5f, bar_width, bar_height}, color);
    x += bar_width + gap;
  }
}

}  // namespace

void ReleaseFrameTexture(wy_context* ctx, MediaViewState& state) {
  if (ctx != nullptr && state.frame_texture != 0) {
    wy_texture_release(ctx, state.frame_texture);
  }
  state.frame_texture = 0;
  state.frame_width = 0;
  state.frame_height = 0;
  state.has_frame = false;
}

void RenderCanvas(wy_context* ctx, MediaViewState& state) {
  if (ctx == nullptr || state.canvas_node == 0) {
    return;
  }
  Node* canvas_node = FindNode(ctx, state.canvas_node);
  if (canvas_node == nullptr || canvas_node->kind != WY_NODE_CANVAS) {
    return;
  }
  float width = canvas_node->layout.w;
  float height = canvas_node->layout.h;
  if (width <= 0.0f || height <= 0.0f) {
    const Node* host = state.host != 0 ? FindNode(ctx, state.host) : nullptr;
    if (host != nullptr) {
      width = std::max(0.0f, host->layout.w - host->style.border_width[1] -
                                 host->style.border_width[3] - host->style.padding[1] -
                                 host->style.padding[3]);
      height = std::max(0.0f, host->layout.h - host->style.border_width[0] -
                                  host->style.border_width[2] - host->style.padding[0] -
                                  host->style.padding[2]);
    }
  }
  if (width <= 0.0f || height <= 0.0f) {
    return;
  }
  wy_canvas* canvas = wy_canvas_begin(ctx, state.canvas_node);
  if (canvas == nullptr) {
    return;
  }
  FillRect(canvas, wy_rect{0.0f, 0.0f, width, height}, state.background_color);
  const MediaGeometry geometry =
      ComputeMediaGeometry(width, height, state.controls_visible, state.control_height);
  const float content_h = geometry.controls ? geometry.bar_y : height;
  const bool show_video = state.has_video && !state.audio_only && state.has_frame &&
                          state.frame_texture != 0 && state.frame_width > 0 &&
                          state.frame_height > 0 && content_h > 0.0f;
  if (show_video) {
    const float frame_w = static_cast<float>(state.frame_width);
    const float frame_h = static_cast<float>(state.frame_height);
    const float scale = std::min(width / frame_w, content_h / frame_h);
    const float draw_w = frame_w * scale;
    const float draw_h = frame_h * scale;
    const float draw_x = (width - draw_w) * 0.5f;
    const float draw_y = (content_h - draw_h) * 0.5f;
    wy_canvas_draw_image(canvas, state.frame_texture, wy_rect{draw_x, draw_y, draw_w, draw_h},
                         wy_rect{0.0f, 0.0f, frame_w, frame_h}, wy_color{255, 255, 255, 255},
                         WY_IMAGE_LINEAR);
  } else if (!state.has_video || state.audio_only) {
    DrawPlaceholder(canvas, width, content_h, state);
  }
  if (geometry.controls) {
    DrawControls(canvas, geometry, state);
  }
  if (state.focused) {
    const wy_color focus = state.accent_color;
    FillRect(canvas, wy_rect{0.0f, 0.0f, width, 2.0f}, focus);
    FillRect(canvas, wy_rect{0.0f, height - 2.0f, width, 2.0f}, focus);
    FillRect(canvas, wy_rect{0.0f, 0.0f, 2.0f, height}, focus);
    FillRect(canvas, wy_rect{width - 2.0f, 0.0f, 2.0f, height}, focus);
  }
  wy_canvas_end(canvas);
  MarkPaintDirty(ctx, state.canvas_node);
  if (state.host != 0) {
    MarkPaintDirty(ctx, state.host);
  }
}

}  // namespace wenyi::media
