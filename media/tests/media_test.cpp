// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// MediaView type 29 deterministic functional tests through the public C ABI.
// Exercises the optional external media-core loader (missing core, ABI
// mismatch, env override), playback state machine, seeking/volume/mute/loop/
// rate, video frame rendering, audio-only mode, transport controls/input,
// events/queries, reset/stale handles and lifecycle cleanup against the
// test-only media_core_fixture shared library.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

namespace {

void SetEnv(const char* name, const char* value) {
#if defined(_WIN32)
  _putenv_s(name, value == nullptr ? "" : value);
#else
  if (value == nullptr) {
    unsetenv(name);
  } else {
    setenv(name, value, 1);
  }
#endif
}

wy_context* MakeContext(int width = 320, int height = 200) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = width;
  config.height = height;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  return wy_context_create(&config);
}

wy_style AbsoluteStyle(float x, float y, float w, float h) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = x;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = y;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = w;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = h;
  return style;
}

wy_component CreateMediaView(wy_context* ctx, wy_component parent, const wy_style* style) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_MEDIA_VIEW;
  desc.parent = parent;
  desc.style = style;
  wy_component view = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &view), WY_OK);
  WY_TEST_CHECK(view != 0);
  return view;
}

void Commit(wy_context* ctx) { WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0); }

wy_value GetValue(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
  return value;
}

int64_t GetI64(wy_context* ctx, wy_component component, uint32_t prop) {
  const wy_value value = GetValue(ctx, component, prop);
  WY_TEST_CHECK(value.kind == WY_VALUE_I64 || value.kind == WY_VALUE_U64);
  return value.kind == WY_VALUE_I64 ? value.i64 : static_cast<int64_t>(value.u64);
}

bool GetBool(wy_context* ctx, wy_component component, uint32_t prop) {
  const wy_value value = GetValue(ctx, component, prop);
  WY_TEST_CHECK_EQ(value.kind, static_cast<uint32_t>(WY_VALUE_BOOL));
  return value.u64 != 0;
}

double GetF64(wy_context* ctx, wy_component component, uint32_t prop) {
  const wy_value value = GetValue(ctx, component, prop);
  WY_TEST_CHECK_EQ(value.kind, static_cast<uint32_t>(WY_VALUE_F64));
  return value.f64;
}

wy_color GetColor(wy_context* ctx, wy_component component, uint32_t prop) {
  const wy_value value = GetValue(ctx, component, prop);
  WY_TEST_CHECK_EQ(value.kind, static_cast<uint32_t>(WY_VALUE_COLOR));
  return value.color;
}

std::string GetString(wy_context* ctx, wy_component component, uint32_t prop) {
  const wy_value value = GetValue(ctx, component, prop);
  WY_TEST_CHECK_EQ(value.kind, static_cast<uint32_t>(WY_VALUE_STR));
  if (value.str.data == nullptr || value.str.len == 0) {
    return std::string();
  }
  return std::string(value.str.data, value.str.len);
}

int64_t QueryI64(wy_context* ctx, wy_component component, uint32_t query) {
  int64_t result = -1;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, component, query, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         auto* out = static_cast<int64_t*>(user);
                         if (item->value.kind == WY_VALUE_I64) {
                           *out = item->value.i64;
                         } else if (item->value.kind == WY_VALUE_U64) {
                           *out = static_cast<int64_t>(item->value.u64);
                         }
                         return WY_QUERY_STOP;
                       },
                       &result),
                   WY_OK);
  return result;
}

struct Capture {
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  std::vector<uint8_t> pixels;

  wy_color At(int x, int y) const {
    wy_color color = {};
    if (x < 0 || y < 0 || static_cast<uint32_t>(x) >= width || static_cast<uint32_t>(y) >= height) {
      return color;
    }
    const size_t offset = static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4u;
    if (offset + 3u >= pixels.size()) {
      return color;
    }
    color.r = pixels[offset + 0u];
    color.g = pixels[offset + 1u];
    color.b = pixels[offset + 2u];
    color.a = pixels[offset + 3u];
    return color;
  }
};

Capture CaptureFrame(wy_context* ctx) {
  Capture capture;
  wy_image* image = nullptr;
  WY_TEST_CHECK_EQ(wy_context_capture(ctx, &image), WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image == nullptr) {
    return capture;
  }
  const uint8_t* data = wy_image_data(image, &capture.width, &capture.height, &capture.stride);
  WY_TEST_CHECK(data != nullptr);
  if (data != nullptr) {
    capture.pixels.assign(data, data + static_cast<size_t>(capture.stride) * capture.height);
  }
  wy_image_release(image);
  return capture;
}

bool SameColor(const wy_color& a, const wy_color& b, int tolerance = 1) {
  return std::abs(static_cast<int>(a.r) - static_cast<int>(b.r)) <= tolerance &&
         std::abs(static_cast<int>(a.g) - static_cast<int>(b.g)) <= tolerance &&
         std::abs(static_cast<int>(a.b) - static_cast<int>(b.b)) <= tolerance &&
         std::abs(static_cast<int>(a.a) - static_cast<int>(b.a)) <= tolerance;
}

const wy_color kBackground = wy_color{20, 20, 24, 255};
const wy_color kFrameEven = wy_color{200, 70, 60, 255};
const wy_color kFrameOdd = wy_color{60, 170, 200, 255};

struct MediaEvents {
  int total = 0;
  int state_changed = 0;
  int metadata_changed = 0;
  int position_changed = 0;
  int ended = 0;
  int error = 0;
  int buffering = 0;
  int backend_unavailable = 0;
  uint32_t last_event = 0;
  int64_t last_i64 = 0;
  int64_t last_position = -1;
  int last_buffering = -1;
  int64_t last_error_status = 0;
  std::string last_text;
  std::string last_metadata;
  std::string last_error_text;
  std::string last_backend_text;
};

int32_t WY_CALL OnMediaEvent(void* user, const wy_component_event* event) {
  auto* events = static_cast<MediaEvents*>(user);
  if (events == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  ++events->total;
  events->last_event = event->event_id;
  events->last_i64 = event->payload.i64;
  std::string text;
  if (event->text.data != nullptr && event->text.len != 0) {
    text.assign(event->text.data, event->text.len);
  }
  switch (event->event_id) {
    case WY_COMPONENT_EVENT_MEDIA_STATE_CHANGED:
      ++events->state_changed;
      break;
    case WY_COMPONENT_EVENT_MEDIA_METADATA_CHANGED:
      ++events->metadata_changed;
      events->last_metadata = text;
      break;
    case WY_COMPONENT_EVENT_MEDIA_POSITION_CHANGED:
      ++events->position_changed;
      events->last_position = event->payload.i64;
      break;
    case WY_COMPONENT_EVENT_MEDIA_ENDED:
      ++events->ended;
      break;
    case WY_COMPONENT_EVENT_MEDIA_ERROR:
      ++events->error;
      events->last_error_status = event->payload.i64;
      events->last_error_text = text;
      break;
    case WY_COMPONENT_EVENT_MEDIA_BUFFERING:
      ++events->buffering;
      events->last_buffering = static_cast<int>(event->payload.i64);
      break;
    case WY_COMPONENT_EVENT_MEDIA_BACKEND_UNAVAILABLE:
      ++events->backend_unavailable;
      events->last_backend_text = text;
      break;
    default:
      break;
  }
  events->last_text = text;
  return WY_EVENT_CONTINUE;
}

wy_subscription SubscribeMedia(wy_context* ctx, wy_component view, MediaEvents* events) {
  wy_subscription subscription = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, view, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_MEDIA), 0,
                                          OnMediaEvent, events, &subscription),
                   WY_OK);
  WY_TEST_CHECK(subscription != 0);
  return subscription;
}

void Click(wy_context* ctx, float x, float y) {
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, x, y, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, x, y, 1), WY_OK);
}

void TestMissingAndBadAbiCore() {
  SetEnv("WENYI_MEDIA_CORE", "wenyi_media_core_missing_does_not_exist.dll");
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_style style = AbsoluteStyle(0.0f, 0.0f, 320.0f, 200.0f);
  const wy_component view = CreateMediaView(ctx, wy_context_root(ctx), &style);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_BACKEND_AVAILABLE), false);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_ERROR);
  WY_TEST_CHECK(GetString(ctx, view, WY_PROP_MEDIA_ERROR).find("media core") != std::string::npos);
  WY_TEST_CHECK(GetString(ctx, view, WY_PROP_MEDIA_BACKEND_NAME).empty());

  MediaEvents events;
  const wy_subscription subscription = SubscribeMedia(ctx, view, &events);
  WY_TEST_CHECK_EQ(wy_component_media_set_source(ctx, view, "test:video", 10), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_ERROR);
  WY_TEST_CHECK(!GetString(ctx, view, WY_PROP_MEDIA_ERROR).empty());
  WY_TEST_CHECK_EQ(events.backend_unavailable, 1);
  WY_TEST_CHECK(events.last_backend_text.find("media core") != std::string::npos);
  WY_TEST_CHECK_EQ(events.last_i64, static_cast<int64_t>(WY_ERR_UNSUPPORTED));

  wy_context_clear_error(ctx);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_MEDIA_PLAY, nullptr, 0, nullptr),
                   WY_ERR_UNSUPPORTED);
  wy_error error = {};
  error.struct_size = sizeof(error);
  WY_TEST_CHECK_EQ(wy_context_get_error(ctx, &error), WY_OK);
  WY_TEST_CHECK_EQ(error.status, WY_ERR_UNSUPPORTED);
  WY_TEST_CHECK_EQ(error.domain, WY_DOMAIN_COMPONENT);
  WY_TEST_CHECK(error.message.len != 0 && error.message.data != nullptr);

  wy_context_clear_error(ctx);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_MEDIA_RELOAD, nullptr, 0, nullptr),
                   WY_ERR_UNSUPPORTED);
  WY_TEST_CHECK_EQ(events.backend_unavailable, 2);

  wy_component_media_backend backend = {};
  WY_TEST_CHECK_EQ(wy_component_media_get_backend(ctx, view, &backend), WY_OK);
  WY_TEST_CHECK_EQ(backend.struct_size, WY_COMPONENT_MEDIA_BACKEND_MIN_SIZE);
  WY_TEST_CHECK_EQ(backend.available, 0u);
  WY_TEST_CHECK_EQ(backend.state, static_cast<uint32_t>(WY_MEDIA_STATE_ERROR));
  WY_TEST_CHECK(backend.error.len != 0);

  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, subscription), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, view), WY_OK);
  wy_context_destroy(ctx);

  // ABI mismatch fixture: loader validates table version and fails explicitly.
  SetEnv("WENYI_MEDIA_CORE", WY_MEDIA_TEST_CORE_BAD_ABI_PATH);
  ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component bad = CreateMediaView(ctx, wy_context_root(ctx), &style);
  WY_TEST_CHECK_EQ(GetBool(ctx, bad, WY_PROP_MEDIA_BACKEND_AVAILABLE), false);
  WY_TEST_CHECK_EQ(GetI64(ctx, bad, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_ERROR);
  const std::string bad_error = GetString(ctx, bad, WY_PROP_MEDIA_ERROR);
  WY_TEST_CHECK(bad_error.find("ABI mismatch") != std::string::npos);
  WY_TEST_CHECK(bad_error.find("expected version 1") != std::string::npos);
  WY_TEST_CHECK_EQ(wy_component_media_set_source(ctx, bad, "test:video", 10), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, bad, WY_ACTION_MEDIA_PLAY, nullptr, 0, nullptr),
                   WY_ERR_UNSUPPORTED);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, bad), WY_OK);
  wy_context_destroy(ctx);
}

void TestPlaybackAndRendering() {
  SetEnv("WENYI_MEDIA_CORE", WY_MEDIA_TEST_CORE_PATH);
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_style style = AbsoluteStyle(0.0f, 0.0f, 320.0f, 200.0f);
  const wy_component view = CreateMediaView(ctx, wy_context_root(ctx), &style);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_BACKEND_AVAILABLE), true);
  WY_TEST_CHECK(GetString(ctx, view, WY_PROP_MEDIA_BACKEND_NAME) == "wenyi-media-test-core");
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_IDLE);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 0);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_DURATION_MS), 0);
  WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_MEDIA_VOLUME) - 1.0) < 1e-9);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_MUTED), false);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_LOOP), false);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_AUTOPLAY), false);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_CONTROLS_VISIBLE), true);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_AUDIO_ONLY), false);
  WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_MEDIA_PLAYBACK_RATE) - 1.0) < 1e-9);
  WY_TEST_CHECK(GetString(ctx, view, WY_PROP_MEDIA_TITLE).empty());
  WY_TEST_CHECK(GetString(ctx, view, WY_PROP_MEDIA_ERROR).empty());

  MediaEvents events;
  const wy_subscription subscription = SubscribeMedia(ctx, view, &events);
  Commit(ctx);
  wy_component_info info = {};
  info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_get_info(ctx, view, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.type_id, 29u);
  wy_metadata meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_TYPE, 0, WY_TYPE_MEDIA_VIEW, &meta), WY_OK);
  WY_TEST_CHECK(std::string(meta.name.data, meta.name.len) == "MediaView");
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_IMPLEMENTED) != 0);

  WY_TEST_CHECK_EQ(wy_component_media_set_source(ctx, view, "test:video", 10), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PAUSED);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_DURATION_MS), 4000);
  WY_TEST_CHECK(GetString(ctx, view, WY_PROP_MEDIA_TITLE) == "Test Clip");
  WY_TEST_CHECK(GetString(ctx, view, WY_PROP_MEDIA_SOURCE) == "test:video");
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_HAS_AUDIO), true);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_HAS_VIDEO), true);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_VIDEO_WIDTH), 64);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_VIDEO_HEIGHT), 48);
  WY_TEST_CHECK(events.state_changed >= 1);
  WY_TEST_CHECK(events.metadata_changed >= 1);
  WY_TEST_CHECK(events.last_metadata == "Test Clip");
  Commit(ctx);
  Capture capture = CaptureFrame(ctx);
  WY_TEST_CHECK(SameColor(capture.At(160, 80), kFrameEven));
  WY_TEST_CHECK(SameColor(capture.At(100, 40), kFrameEven));
  WY_TEST_CHECK(SameColor(capture.At(60, 10), kFrameEven));

  // Playback advances deterministic frames and renders the updated texture.
  WY_TEST_CHECK_EQ(wy_component_media_play(ctx, view), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PLAYING);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.1), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 100);
  capture = CaptureFrame(ctx);
  WY_TEST_CHECK(SameColor(capture.At(160, 80), kFrameOdd));
  WY_TEST_CHECK_EQ(events.position_changed, 0);

  WY_TEST_CHECK_EQ(wy_component_media_pause(ctx, view), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PAUSED);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.2), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 100);
  capture = CaptureFrame(ctx);
  WY_TEST_CHECK(SameColor(capture.At(160, 80), kFrameOdd));

  // Position events are throttled to low frequency over 500 ms.
  WY_TEST_CHECK_EQ(wy_component_media_play(ctx, view), WY_OK);
  for (int index = 0; index < 5; ++index) {
    WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.1), WY_OK);
  }
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 600);
  WY_TEST_CHECK_EQ(events.position_changed, 1);
  WY_TEST_CHECK_EQ(events.last_position, 600);
  capture = CaptureFrame(ctx);
  WY_TEST_CHECK(SameColor(capture.At(160, 80), kFrameEven));

  // Seeking, relative seek, clamping and playback rate.
  WY_TEST_CHECK_EQ(wy_component_media_pause(ctx, view), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_media_seek(ctx, view, 1500), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 1500);
  WY_TEST_CHECK_EQ(wy_component_media_seek_relative(ctx, view, -500), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 1000);
  WY_TEST_CHECK_EQ(wy_component_media_seek_relative(ctx, view, 100000), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 4000);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_MEDIA_SEEK, nullptr, 0, nullptr),
                   WY_ERR_INVALID_ARGUMENT);
  wy_value negative_seek = wy_value_i64(-1);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_MEDIA_SEEK, &negative_seek, 1, nullptr),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_media_seek(ctx, view, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, view, WY_PROP_MEDIA_PLAYBACK_RATE, 2.0), WY_OK);
  WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_MEDIA_PLAYBACK_RATE) - 2.0) < 1e-9);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, view, WY_PROP_MEDIA_PLAYBACK_RATE, 0.1),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_media_play(ctx, view), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.1), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 200);
  WY_TEST_CHECK_EQ(wy_component_media_pause(ctx, view), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, view, WY_PROP_MEDIA_PLAYBACK_RATE, 1.0), WY_OK);

  // Loop and ended transitions.
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_MEDIA_LOOP, 1), WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_LOOP), true);
  WY_TEST_CHECK_EQ(wy_component_media_seek(ctx, view, 3900), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_media_play(ctx, view), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.2), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PLAYING);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 100);
  WY_TEST_CHECK_EQ(wy_component_media_pause(ctx, view), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_MEDIA_LOOP, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_media_seek(ctx, view, 3900), WY_OK);
  const int ended_before = events.ended;
  WY_TEST_CHECK_EQ(wy_component_media_play(ctx, view), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.2), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_ENDED);
  WY_TEST_CHECK_EQ(events.ended, ended_before + 1);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 4000);

  // Stop clears position/frame.
  WY_TEST_CHECK_EQ(wy_component_media_stop(ctx, view), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_STOPPED);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 0);
  Commit(ctx);
  capture = CaptureFrame(ctx);
  WY_TEST_CHECK(SameColor(capture.At(160, 80), kBackground));

  // Volume/mute properties and actions.
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, view, WY_PROP_MEDIA_VOLUME, 0.25), WY_OK);
  WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_MEDIA_VOLUME) - 0.25) < 1e-9);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, view, WY_PROP_MEDIA_VOLUME, 1.5),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_media_set_volume(ctx, view, 0.5), WY_OK);
  WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_MEDIA_VOLUME) - 0.5) < 1e-9);
  wy_value bad_volume = wy_value_f64(2.0);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, view, WY_ACTION_MEDIA_SET_VOLUME, &bad_volume, 1, nullptr),
      WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_media_toggle_mute(ctx, view), WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_MUTED), true);
  WY_TEST_CHECK_EQ(wy_component_media_mute(ctx, view, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_MUTED), false);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_MEDIA_MUTE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_MUTED), true);

  // Reset properties.
  WY_TEST_CHECK_EQ(wy_component_reset(ctx, view, WY_PROP_MEDIA_VOLUME), WY_OK);
  WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_MEDIA_VOLUME) - 1.0) < 1e-9);
  WY_TEST_CHECK_EQ(wy_component_reset(ctx, view, WY_PROP_MEDIA_MUTED), WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_MUTED), false);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, view, WY_PROP_MEDIA_CONTROL_HEIGHT, 24.0), WY_OK);
  WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_MEDIA_CONTROL_HEIGHT) - 24.0) < 1e-9);
  WY_TEST_CHECK_EQ(wy_component_reset(ctx, view, WY_PROP_MEDIA_CONTROL_HEIGHT), WY_OK);
  WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_MEDIA_CONTROL_HEIGHT) - 36.0) < 1e-9);
  WY_TEST_CHECK_EQ(wy_component_reset(ctx, view, WY_PROP_MEDIA_STATE), WY_ERR_READ_ONLY);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, view, WY_PROP_MEDIA_STATE, 2), WY_ERR_READ_ONLY);

  // Explicit local colors and audio-only/controls visibility.
  WY_TEST_CHECK_EQ(
      wy_component_set_color(ctx, view, WY_PROP_MEDIA_BACKGROUND_COLOR, wy_color{11, 22, 33, 255}),
      WY_OK);
  wy_color local_bg = GetColor(ctx, view, WY_PROP_MEDIA_BACKGROUND_COLOR);
  WY_TEST_CHECK_EQ(local_bg.r, static_cast<uint8_t>(11));
  WY_TEST_CHECK_EQ(local_bg.g, static_cast<uint8_t>(22));
  WY_TEST_CHECK_EQ(local_bg.b, static_cast<uint8_t>(33));
  WY_TEST_CHECK_EQ(wy_component_reset(ctx, view, WY_PROP_MEDIA_BACKGROUND_COLOR), WY_OK);

  // Audio-only media and audio-only rendering of video media.
  WY_TEST_CHECK_EQ(wy_component_media_set_source(ctx, view, "test:audio", 10), WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_HAS_AUDIO), true);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_HAS_VIDEO), false);
  WY_TEST_CHECK(GetString(ctx, view, WY_PROP_MEDIA_TITLE) == "Test Audio");
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_DURATION_MS), 3000);
  Commit(ctx);
  capture = CaptureFrame(ctx);
  WY_TEST_CHECK(SameColor(capture.At(100, 80), kBackground));
  WY_TEST_CHECK_EQ(wy_component_media_play(ctx, view), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.1), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 100);

  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_MEDIA_AUDIO_ONLY, 1), WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_AUDIO_ONLY), true);
  WY_TEST_CHECK_EQ(wy_component_media_set_source(ctx, view, "test:video", 10), WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_HAS_VIDEO), true);
  Commit(ctx);
  capture = CaptureFrame(ctx);
  WY_TEST_CHECK(SameColor(capture.At(100, 80), kBackground));
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_MEDIA_AUDIO_ONLY, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_media_play(ctx, view), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.1), WY_OK);
  capture = CaptureFrame(ctx);
  WY_TEST_CHECK(SameColor(capture.At(160, 80), kFrameOdd));
  WY_TEST_CHECK_EQ(wy_component_media_pause(ctx, view), WY_OK);

  // Transport controls visibility and pointer/keyboard input.
  WY_TEST_CHECK_EQ(wy_component_media_seek(ctx, view, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_MEDIA_CONTROLS_VISIBLE, 0), WY_OK);
  Commit(ctx);
  Click(ctx, 18.0f, 182.0f);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PAUSED);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_MEDIA_CONTROLS_VISIBLE, 1), WY_OK);
  Commit(ctx);
  capture = CaptureFrame(ctx);
  WY_TEST_CHECK(!SameColor(capture.At(18, 182), kFrameEven));

  Click(ctx, 18.0f, 182.0f);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PLAYING);
  Click(ctx, 18.0f, 182.0f);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PAUSED);
  Click(ctx, 46.0f, 182.0f);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_MUTED), true);
  Click(ctx, 46.0f, 182.0f);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_MUTED), false);

  // Progress track click and drag.
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 105.5f, 182.0f, 1), WY_OK);
  WY_TEST_CHECK(std::llabs(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS) - 1000) <= 2);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 184.5f, 182.0f, 1), WY_OK);
  WY_TEST_CHECK(std::llabs(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS) - 3000) <= 2);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 184.5f, 182.0f, 1), WY_OK);
  WY_TEST_CHECK(std::llabs(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS) - 3000) <= 2);

  // Focus and keyboard controls.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_FOCUSED), true);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_SPACE, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PLAYING);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_SPACE, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PAUSED);
  const bool muted_before_key = GetBool(ctx, view, WY_PROP_MEDIA_MUTED);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, 'm', 0), WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_MUTED), !muted_before_key);
  WY_TEST_CHECK_EQ(wy_component_media_seek(ctx, view, 1000), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_RIGHT, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 4000);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_LEFT, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 0);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, view, WY_PROP_MEDIA_VOLUME, 0.5), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_UP, 0), WY_OK);
  WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_MEDIA_VOLUME) - 0.55) < 1e-9);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_DOWN, 0), WY_OK);
  WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_MEDIA_VOLUME) - 0.5) < 1e-9);

  // Mobile touch/pen primary events (button 0) drive the transport controls.
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PAUSED);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_DOWN, 18.0f, 182.0f, 0,
                                                WY_POINTER_TYPE_TOUCH, 2, 1.0f),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_UP, 18.0f, 182.0f, 0,
                                                WY_POINTER_TYPE_TOUCH, 2, 0.0f),
                   WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PLAYING);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_DOWN, 18.0f, 182.0f, 0,
                                                WY_POINTER_TYPE_PEN, 3, 0.5f),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_UP, 18.0f, 182.0f, 0,
                                                WY_POINTER_TYPE_PEN, 3, 0.0f),
                   WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PAUSED);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_DOWN, 105.5f, 182.0f, 0,
                                                WY_POINTER_TYPE_TOUCH, 4, 1.0f),
                   WY_OK);
  WY_TEST_CHECK(std::llabs(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS) - 1000) <= 2);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_MOVE, 184.5f, 182.0f, 0,
                                                WY_POINTER_TYPE_TOUCH, 4, 1.0f),
                   WY_OK);
  WY_TEST_CHECK(std::llabs(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS) - 3000) <= 2);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_UP, 184.5f, 182.0f, 0,
                                                WY_POINTER_TYPE_TOUCH, 4, 0.0f),
                   WY_OK);
  WY_TEST_CHECK(std::llabs(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS) - 3000) <= 2);

  // Error and buffering state transitions and events.
  const int errors_before = events.error;
  WY_TEST_CHECK_EQ(wy_component_media_set_source(ctx, view, "test:error", 10), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_ERROR);
  WY_TEST_CHECK(GetString(ctx, view, WY_PROP_MEDIA_ERROR) == "test decode error");
  WY_TEST_CHECK_EQ(events.error, errors_before + 1);
  WY_TEST_CHECK_EQ(events.last_error_status, static_cast<int64_t>(WY_ERR_IO));
  WY_TEST_CHECK(events.last_error_text == "test decode error");
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_MEDIA_PLAY, nullptr, 0, nullptr),
                   WY_ERR_INVALID_STATE);

  const int buffering_before = events.buffering;
  WY_TEST_CHECK_EQ(wy_component_media_set_source(ctx, view, "test:slow", 9), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_LOADING);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_BUFFERING), true);
  WY_TEST_CHECK(GetString(ctx, view, WY_PROP_MEDIA_ERROR).empty());
  WY_TEST_CHECK_EQ(events.buffering, buffering_before + 1);
  WY_TEST_CHECK_EQ(events.last_buffering, 1);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.1), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_LOADING);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.1), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PAUSED);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_BUFFERING), false);
  WY_TEST_CHECK_EQ(events.last_buffering, 0);
  WY_TEST_CHECK(GetString(ctx, view, WY_PROP_MEDIA_TITLE) == "Slow Clip");
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_DURATION_MS), 3000);
  Commit(ctx);
  capture = CaptureFrame(ctx);
  WY_TEST_CHECK(SameColor(capture.At(160, 80), kFrameEven));

  // Queries and backend record.
  WY_TEST_CHECK_EQ(QueryI64(ctx, view, WY_QUERY_MEDIA_STATE), WY_MEDIA_STATE_PAUSED);
  WY_TEST_CHECK_EQ(QueryI64(ctx, view, WY_QUERY_MEDIA_DURATION), 3000);
  WY_TEST_CHECK_EQ(QueryI64(ctx, view, WY_QUERY_MEDIA_POSITION),
                   GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS));
  wy_component_media_backend backend = {};
  WY_TEST_CHECK_EQ(wy_component_media_get_backend(ctx, view, &backend), WY_OK);
  WY_TEST_CHECK_EQ(backend.available, 1u);
  WY_TEST_CHECK_EQ(backend.state, static_cast<uint32_t>(WY_MEDIA_STATE_PAUSED));
  WY_TEST_CHECK_EQ(backend.duration_ms, 3000);
  WY_TEST_CHECK_EQ(backend.video_width, 64u);
  WY_TEST_CHECK_EQ(backend.video_height, 48u);
  WY_TEST_CHECK_EQ(backend.has_audio, 1u);
  WY_TEST_CHECK_EQ(backend.has_video, 1u);
  WY_TEST_CHECK(std::string(backend.backend_name.data, backend.backend_name.len) ==
                "wenyi-media-test-core");
  WY_TEST_CHECK(backend.error.len == 0);
  int64_t queried_state = -1;
  WY_TEST_CHECK_EQ(wy_component_media_get_state(ctx, view, &queried_state), WY_OK);
  WY_TEST_CHECK_EQ(queried_state, WY_MEDIA_STATE_PAUSED);
  int64_t queried_position = -1;
  WY_TEST_CHECK_EQ(wy_component_media_get_position(ctx, view, &queried_position), WY_OK);
  int64_t queried_duration = -1;
  WY_TEST_CHECK_EQ(wy_component_media_get_duration(ctx, view, &queried_duration), WY_OK);
  WY_TEST_CHECK_EQ(queried_duration, 3000);
  wy_value arg = wy_value_i64(1);
  WY_TEST_CHECK_EQ(
      wy_component_query(
          ctx, view, WY_QUERY_MEDIA_STATE, &arg, 1,
          [](void*, const wy_query_item*) -> wy_status { return WY_QUERY_STOP; }, nullptr),
      WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(
      wy_component_query(ctx, view, WY_QUERY_MEDIA_STATE, nullptr, 0, nullptr, nullptr),
      WY_ERR_INVALID_ARGUMENT);

  // Autoplay and reload.
  wy_component autoplay = 0;
  WY_TEST_CHECK_EQ(wy_component_media_create(ctx, wy_context_root(ctx), &autoplay), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, autoplay, WY_PROP_MEDIA_AUTOPLAY, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_media_set_source(ctx, autoplay, "test:video", 10), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, autoplay, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PLAYING);
  WY_TEST_CHECK_EQ(wy_component_media_reload(ctx, autoplay), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, autoplay, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PLAYING);
  WY_TEST_CHECK_EQ(GetI64(ctx, autoplay, WY_PROP_MEDIA_POSITION_MS), 0);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, autoplay), WY_OK);

  // Empty source resets state and releases the player.
  WY_TEST_CHECK_EQ(wy_component_media_set_source(ctx, view, "", 0), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_IDLE);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_DURATION_MS), 0);
  WY_TEST_CHECK(GetString(ctx, view, WY_PROP_MEDIA_TITLE).empty());
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_HAS_VIDEO), false);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_HAS_AUDIO), false);

  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, subscription), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, view), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_is_valid(ctx, view), 0);
  wy_value destroyed_value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, view, WY_PROP_MEDIA_STATE, &destroyed_value),
                   WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_MEDIA_LOOP, 1), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_MEDIA_PLAY, nullptr, 0, nullptr),
                   WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_component_media_get_state(ctx, view, &queried_state), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, view), WY_ERR_INVALID_HANDLE);

  // Create/destroy churn exercises texture/player cleanup with frames active.
  for (int index = 0; index < 8; ++index) {
    const wy_component churn = CreateMediaView(ctx, wy_context_root(ctx), &style);
    WY_TEST_CHECK_EQ(wy_component_media_set_source(ctx, churn, "test:video", 10), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_media_play(ctx, churn), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.1), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_destroy(ctx, churn), WY_OK);
  }
  wy_context_destroy(ctx);
}

}  // namespace

int main() {
  TestMissingAndBadAbiCore();
  TestPlaybackAndRendering();
  if (wenyi_test::Failures() != 0) {
    std::fprintf(stderr, "media tests failures: %d\n", wenyi_test::Failures());
    return 1;
  }
  std::printf("media tests ok: loader fallback/ABI checks, playback, frames, controls, events\n");
  return 0;
}
