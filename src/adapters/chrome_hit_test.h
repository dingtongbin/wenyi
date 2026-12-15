// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <cstdint>

#include "wenyi/wenyi.h"

namespace wenyi {

// Platform-neutral custom-chrome hit testing. The core uses it to expose
// deterministic region queries; adapters use the same definition for native
// hit-test callbacks. Coordinates, width/height and metrics are all in the same
// logical client space; an adapter that receives physical coordinates scales
// the metrics and inputs before calling.
inline int32_t CaptionButtonCount(uint32_t buttons) {
  int32_t count = 0;
  if ((buttons & WY_TITLEBAR_BUTTON_MINIMIZE) != 0) {
    ++count;
  }
  if ((buttons & WY_TITLEBAR_BUTTON_MAXIMIZE) != 0) {
    ++count;
  }
  if ((buttons & WY_TITLEBAR_BUTTON_CLOSE) != 0) {
    ++count;
  }
  return count;
}

inline wy_window_chrome_region HitTestChrome(const wy_window_chrome_metrics& metrics, float width,
                                             float height, float x, float y, bool maximized,
                                             bool fullscreen, bool resizable) {
  if (fullscreen || width <= 0.0f || height <= 0.0f) {
    return WY_WINDOW_CHROME_CLIENT;
  }
  const float border = metrics.resize_border > 0.0f
                           ? std::min(metrics.resize_border, std::min(width, height) * 0.5f)
                           : 0.0f;
  if (resizable && !maximized && border > 0.0f &&
      (x < border || y < border || x >= width - border || y >= height - border)) {
    const bool left = x < border;
    const bool right = x >= width - border;
    const bool top = y < border;
    const bool bottom = y >= height - border;
    if (top && left) {
      return WY_WINDOW_CHROME_RESIZE_TOPLEFT;
    }
    if (top && right) {
      return WY_WINDOW_CHROME_RESIZE_TOPRIGHT;
    }
    if (bottom && left) {
      return WY_WINDOW_CHROME_RESIZE_BOTTOMLEFT;
    }
    if (bottom && right) {
      return WY_WINDOW_CHROME_RESIZE_BOTTOMRIGHT;
    }
    if (left) {
      return WY_WINDOW_CHROME_RESIZE_LEFT;
    }
    if (right) {
      return WY_WINDOW_CHROME_RESIZE_RIGHT;
    }
    if (top) {
      return WY_WINDOW_CHROME_RESIZE_TOP;
    }
    if (bottom) {
      return WY_WINDOW_CHROME_RESIZE_BOTTOM;
    }
  }
  if (metrics.titlebar_height > 0.0f && y >= 0.0f && y < metrics.titlebar_height) {
    const int32_t count = CaptionButtonCount(metrics.caption_buttons);
    const float button_width =
        metrics.caption_button_width > 0.0f ? metrics.caption_button_width : 0.0f;
    if (count > 0 && button_width > 0.0f) {
      const float buttons_left = width - static_cast<float>(count) * button_width;
      if (x >= buttons_left && x < width) {
        const int32_t slot = static_cast<int32_t>((x - buttons_left) / button_width);
        int32_t index = 0;
        if ((metrics.caption_buttons & WY_TITLEBAR_BUTTON_MINIMIZE) != 0) {
          if (slot == index) {
            return WY_WINDOW_CHROME_MINIMIZE;
          }
          ++index;
        }
        if ((metrics.caption_buttons & WY_TITLEBAR_BUTTON_MAXIMIZE) != 0) {
          if (slot == index) {
            return WY_WINDOW_CHROME_MAXIMIZE;
          }
          ++index;
        }
        if ((metrics.caption_buttons & WY_TITLEBAR_BUTTON_CLOSE) != 0 && slot == index) {
          return WY_WINDOW_CHROME_CLOSE;
        }
        return WY_WINDOW_CHROME_CLIENT;
      }
    }
    return WY_WINDOW_CHROME_DRAG;
  }
  return WY_WINDOW_CHROME_CLIENT;
}

}  // namespace wenyi
