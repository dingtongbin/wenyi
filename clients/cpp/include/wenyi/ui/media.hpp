// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Thin composable wrapper over native MediaView (type 29). The runtime owns
// the retained component, optional external media-core player lifecycle,
// control hit-testing, keyboard shortcuts, accessibility and diagnostics; this
// wrapper only maps the public component API and explicit local properties.

#include <cstdint>
#include <string>
#include <string_view>

#include "wenyi/client/client.hpp"
#include "wenyi/ui/element.hpp"
#include "wenyi/wenyi_components.h"

namespace wenyi::ui {

class MediaView : public Element {
 public:
  explicit MediaView(Element& parent, const client::Style& style = {})
      : Element(parent.ui(), parent.handle(), WY_TYPE_MEDIA_VIEW, style) {
    a11y(client::A11yRole::kGeneric, "MediaView");
  }

  MediaView& source(std::string_view value) {
    if (valid()) {
      ui().report(component().set_str(WY_PROP_MEDIA_SOURCE, value), "media.source");
    }
    return *this;
  }

  MediaView& play() {
    if (valid()) {
      ui().report(component().as_void(component().invoke(WY_ACTION_MEDIA_PLAY)), "media.play");
    }
    return *this;
  }

  MediaView& pause() {
    if (valid()) {
      ui().report(component().as_void(component().invoke(WY_ACTION_MEDIA_PAUSE)), "media.pause");
    }
    return *this;
  }

  MediaView& stop() {
    if (valid()) {
      ui().report(component().as_void(component().invoke(WY_ACTION_MEDIA_STOP)), "media.stop");
    }
    return *this;
  }

  MediaView& toggle() {
    if (valid()) {
      ui().report(component().as_void(component().invoke(WY_ACTION_MEDIA_TOGGLE)), "media.toggle");
    }
    return *this;
  }

  MediaView& reload() {
    if (valid()) {
      ui().report(component().as_void(component().invoke(WY_ACTION_MEDIA_RELOAD)), "media.reload");
    }
    return *this;
  }

  MediaView& seek(int64_t position_ms) {
    if (valid()) {
      ui().report(component().as_void(component().invoke_i64(WY_ACTION_MEDIA_SEEK, position_ms)),
                  "media.seek");
    }
    return *this;
  }

  MediaView& seek_relative(int64_t delta_ms) {
    if (valid()) {
      ui().report(
          component().as_void(component().invoke_i64(WY_ACTION_MEDIA_SEEK_RELATIVE, delta_ms)),
          "media.seek_relative");
    }
    return *this;
  }

  MediaView& volume(double value) {
    if (valid()) {
      ui().report(component().set_f64(WY_PROP_MEDIA_VOLUME, value), "media.volume");
    }
    return *this;
  }

  MediaView& mute(bool value) {
    if (valid()) {
      ui().report(component().set_bool(WY_PROP_MEDIA_MUTED, value), "media.mute");
    }
    return *this;
  }

  MediaView& toggle_mute() {
    if (valid()) {
      ui().report(component().as_void(component().invoke(WY_ACTION_MEDIA_MUTE)),
                  "media.toggle_mute");
    }
    return *this;
  }

  MediaView& loop(bool value) {
    if (valid()) {
      ui().report(component().set_bool(WY_PROP_MEDIA_LOOP, value), "media.loop");
    }
    return *this;
  }

  MediaView& autoplay(bool value) {
    if (valid()) {
      ui().report(component().set_bool(WY_PROP_MEDIA_AUTOPLAY, value), "media.autoplay");
    }
    return *this;
  }

  MediaView& playback_rate(double value) {
    if (valid()) {
      ui().report(component().set_f64(WY_PROP_MEDIA_PLAYBACK_RATE, value), "media.playback_rate");
    }
    return *this;
  }

  MediaView& controls_visible(bool value) {
    if (valid()) {
      ui().report(component().set_bool(WY_PROP_MEDIA_CONTROLS_VISIBLE, value),
                  "media.controls_visible");
    }
    return *this;
  }

  MediaView& audio_only(bool value) {
    if (valid()) {
      ui().report(component().set_bool(WY_PROP_MEDIA_AUDIO_ONLY, value), "media.audio_only");
    }
    return *this;
  }

  int64_t state() const {
    return const_cast<MediaView*>(this)->component().get_i64(WY_PROP_MEDIA_STATE).value_or(0);
  }

  int64_t position() const {
    return const_cast<MediaView*>(this)->component().get_i64(WY_PROP_MEDIA_POSITION_MS).value_or(0);
  }

  int64_t duration() const {
    return const_cast<MediaView*>(this)->component().get_i64(WY_PROP_MEDIA_DURATION_MS).value_or(0);
  }

  client::Result<std::string> title() const {
    return const_cast<MediaView*>(this)->component().get_str(WY_PROP_MEDIA_TITLE);
  }

  bool backend_available() const {
    return const_cast<MediaView*>(this)
        ->component()
        .get_bool(WY_PROP_MEDIA_BACKEND_AVAILABLE)
        .value_or(false);
  }
};

}  // namespace wenyi::ui
