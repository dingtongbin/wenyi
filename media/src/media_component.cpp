// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "media_internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <string_view>
#include <utility>

#include "media_core_loader.h"
#include "wenyi/wenyi_components.h"

namespace wenyi::media {
namespace {

constexpr int32_t kCodeInvalidProperty = 200;
constexpr int32_t kCodeInvalidState = 201;
constexpr int32_t kCodeBackendUnavailable = 202;
constexpr int32_t kCodeCoreFailure = 203;

wy_status Fail(wy_context* ctx, wy_status status, const char* message, int32_t code,
               std::string_view operation) {
  SetStructuredError(ctx, status, message, WY_DOMAIN_COMPONENT, code, 2, operation);
  return status;
}

MediaViewState* StateOf(ComponentData& data) {
  return static_cast<MediaViewState*>(data.extension_state);
}

wy_value MakeI64(int64_t value, uint32_t flags = 0) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_I64;
  result.flags = flags;
  result.i64 = value;
  return result;
}

wy_value MakeF64(double value, uint32_t flags = 0) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_F64;
  result.flags = flags;
  result.f64 = value;
  return result;
}

wy_value MakeBool(bool value, uint32_t flags = 0) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_BOOL;
  result.flags = flags;
  result.u64 = value ? 1u : 0u;
  return result;
}

wy_value MakeColorValue(wy_color color, uint32_t flags = 0) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_COLOR;
  result.flags = flags;
  result.color = color;
  return result;
}

wy_value MakeBorrowedString(ComponentData& data, const std::string& value) {
  try {
    data.borrowed_string = value;
  } catch (...) {
    data.borrowed_string.clear();
  }
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_STR;
  result.flags = WY_VALUE_FLAG_BORROWED;
  result.str.len = static_cast<uint32_t>(data.borrowed_string.size());
  result.str.flags = WY_STR_BORROWED;
  result.str.data = data.borrowed_string.empty() ? "" : data.borrowed_string.data();
  return result;
}

bool ReadInteger(const wy_value& value, int64_t* out) {
  if (out == nullptr) {
    return false;
  }
  switch (value.kind) {
    case WY_VALUE_I64:
    case WY_VALUE_DURATION_MS:
    case WY_VALUE_INDEX:
      *out = value.i64;
      return true;
    case WY_VALUE_U64:
      if (value.u64 > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        return false;
      }
      *out = static_cast<int64_t>(value.u64);
      return true;
    case WY_VALUE_F64:
      if (!std::isfinite(value.f64) || value.f64 != std::floor(value.f64) ||
          value.f64 < static_cast<double>(std::numeric_limits<int64_t>::min()) ||
          value.f64 > static_cast<double>(std::numeric_limits<int64_t>::max())) {
        return false;
      }
      *out = static_cast<int64_t>(value.f64);
      return true;
    default:
      return false;
  }
}

bool ReadNumber(const wy_value& value, double* out) {
  if (out == nullptr) {
    return false;
  }
  switch (value.kind) {
    case WY_VALUE_I64:
    case WY_VALUE_DURATION_MS:
    case WY_VALUE_INDEX:
      *out = static_cast<double>(value.i64);
      return true;
    case WY_VALUE_U64:
      *out = static_cast<double>(value.u64);
      return true;
    case WY_VALUE_F64:
      *out = value.f64;
      return true;
    case WY_VALUE_BOOL:
      *out = value.u64 != 0 ? 1.0 : 0.0;
      return true;
    default:
      return false;
  }
}

bool ReadBool(const wy_value& value, bool* out) {
  if (out == nullptr) {
    return false;
  }
  if (value.kind == WY_VALUE_BOOL) {
    *out = value.u64 != 0;
    return true;
  }
  int64_t number = 0;
  if ((value.kind == WY_VALUE_I64 || value.kind == WY_VALUE_U64) && ReadInteger(value, &number) &&
      (number == 0 || number == 1)) {
    *out = number != 0;
    return true;
  }
  return false;
}

void UpdateA11y(wy_context* ctx, MediaViewState& view) {
  if (ctx == nullptr || view.host == 0) {
    return;
  }
  Node* node = FindNode(ctx, view.host);
  if (node == nullptr) {
    return;
  }
  if (node->A11yName().empty()) {
    node->MutableA11yName() = "MediaView";
  }
  static const char* kStateNames[] = {"idle",    "loading", "playing", "paused",
                                      "stopped", "ended",   "error"};
  const int state_index = view.state >= 0 && view.state <= 6 ? view.state : 0;
  std::string description = "Media player, ";
  description += kStateNames[state_index];
  if (!view.title.empty()) {
    description += ", ";
    description += view.title;
  }
  node->MutableA11yDescription() = std::move(description);
}

void EmitStateChanged(wy_context* ctx, MediaViewState& view) {
  const wy_value payload = MakeI64(view.state);
  DispatchComponentEvent(ctx, view.host, WY_COMPONENT_EVENT_MEDIA_STATE_CHANGED, &payload, nullptr,
                         nullptr, 0, 0);
}

void EmitMetadataChanged(wy_context* ctx, MediaViewState& view) {
  DispatchComponentEvent(ctx, view.host, WY_COMPONENT_EVENT_MEDIA_METADATA_CHANGED, nullptr,
                         &view.title, nullptr, 0, 0);
}

void EmitPositionChanged(wy_context* ctx, MediaViewState& view) {
  const wy_value payload = MakeI64(view.position_ms);
  DispatchComponentEvent(ctx, view.host, WY_COMPONENT_EVENT_MEDIA_POSITION_CHANGED, &payload,
                         nullptr, nullptr, 0, 0);
}

void EmitEnded(wy_context* ctx, MediaViewState& view) {
  DispatchComponentEvent(ctx, view.host, WY_COMPONENT_EVENT_MEDIA_ENDED, nullptr, nullptr, nullptr,
                         0, 0);
}

void EmitError(wy_context* ctx, MediaViewState& view, wy_status status) {
  const wy_value payload = MakeI64(status);
  DispatchComponentEvent(ctx, view.host, WY_COMPONENT_EVENT_MEDIA_ERROR, &payload, &view.error,
                         nullptr, 0, 0);
}

void EmitBuffering(wy_context* ctx, MediaViewState& view) {
  const wy_value payload = MakeI64(view.buffering ? 1 : 0);
  DispatchComponentEvent(ctx, view.host, WY_COMPONENT_EVENT_MEDIA_BUFFERING, &payload, nullptr,
                         nullptr, 0, 0);
}

void EmitBackendUnavailable(wy_context* ctx, MediaViewState& view, wy_status status,
                            const std::string& message) {
  const wy_value payload = MakeI64(status);
  DispatchComponentEvent(ctx, view.host, WY_COMPONENT_EVENT_MEDIA_BACKEND_UNAVAILABLE, &payload,
                         &message, nullptr, 0, 0);
}

void Redraw(wy_context* ctx, MediaViewState& view) {
  RenderCanvas(ctx, view);
  view.dirty = false;
  if (ctx != nullptr) {
    ctx->dirty = true;
  }
}

void RequestDirty(wy_context* ctx, MediaViewState& view) {
  view.dirty = true;
  if (ctx != nullptr) {
    ctx->dirty = true;
  }
}

bool CanvasSize(wy_context* ctx, const MediaViewState& view, float* out_w, float* out_h,
                wy_node* out_reference = nullptr) {
  if (out_w == nullptr || out_h == nullptr || ctx == nullptr) {
    return false;
  }
  const Node* reference =
      view.canvas_node != 0 ? FindNode(ctx, view.canvas_node) : FindNode(ctx, view.host);
  if (reference == nullptr) {
    return false;
  }
  if (out_reference != nullptr) {
    *out_reference = reference->id;
  }
  float width = reference->layout.w;
  float height = reference->layout.h;
  if (width <= 0.0f || height <= 0.0f) {
    const Node* host = view.host != 0 ? FindNode(ctx, view.host) : nullptr;
    if (host == nullptr) {
      return false;
    }
    if (width <= 0.0f) {
      width = host->layout.w - host->style.border_width[1] - host->style.border_width[3] -
              host->style.padding[1] - host->style.padding[3];
    }
    if (height <= 0.0f) {
      height = host->layout.h - host->style.border_width[0] - host->style.border_width[2] -
               host->style.padding[0] - host->style.padding[2];
    }
  }
  width = std::max(0.0f, width);
  height = std::max(0.0f, height);
  if (width <= 0.0f || height <= 0.0f) {
    return false;
  }
  *out_w = width;
  *out_h = height;
  return true;
}

bool PointToLocal(wy_context* ctx, const MediaViewState& view, float x, float y, float* out_x,
                  float* out_y, MediaGeometry* out_geometry = nullptr) {
  if (out_x == nullptr || out_y == nullptr) {
    return false;
  }
  wy_node reference_id = 0;
  float width = 0.0f;
  float height = 0.0f;
  if (!CanvasSize(ctx, view, &width, &height, &reference_id)) {
    return false;
  }
  const Node* reference = FindNode(ctx, reference_id);
  if (reference == nullptr) {
    return false;
  }
  float layout_x = 0.0f;
  float layout_y = 0.0f;
  if (!MapScenePointToNodeLayout(ctx, *reference, x, y, &layout_x, &layout_y)) {
    return false;
  }
  *out_x = layout_x - reference->layout.x;
  *out_y = layout_y - reference->layout.y;
  if (out_geometry != nullptr) {
    *out_geometry = ComputeMediaGeometry(width, height, view.controls_visible, view.control_height);
  }
  return std::isfinite(*out_x) && std::isfinite(*out_y);
}

bool PointInRect(float x, float y, const wy_rect& rect) {
  return x >= rect.x && y >= rect.y && x < rect.x + rect.w && y < rect.y + rect.h;
}

void DestroyPlayer(MediaViewState& view) {
  if (view.player != 0 && view.api != nullptr && view.api->player_destroy != nullptr) {
    view.api->player_destroy(view.player);
  }
  view.player = 0;
}

void ResetMetadata(MediaViewState& view) {
  view.position_ms = 0;
  view.duration_ms = 0;
  view.has_audio = false;
  view.has_video = false;
  view.video_width = 0;
  view.video_height = 0;
  view.title.clear();
  view.buffering = false;
}

void ApplyPlayerConfig(MediaViewState& view) {
  if (view.player == 0 || view.api == nullptr) {
    return;
  }
  if (view.api->set_volume != nullptr) {
    (void)view.api->set_volume(view.player, view.volume);
  }
  if (view.api->set_muted != nullptr) {
    (void)view.api->set_muted(view.player, view.muted ? 1u : 0u);
  }
  if (view.api->set_loop != nullptr) {
    (void)view.api->set_loop(view.player, view.loop ? 1u : 0u);
  }
  if (view.api->set_rate != nullptr) {
    (void)view.api->set_rate(view.player, view.playback_rate);
  }
}

bool EnsureBackend(wy_context* ctx, MediaViewState& view) {
  if (view.api != nullptr && view.backend_available) {
    return true;
  }
  const MediaCoreLoadResult& result = LoadMediaCore();
  if (result.available && result.api != nullptr) {
    view.api = result.api;
    view.backend_available = true;
    view.backend_name = result.backend_name;
    return true;
  }
  view.api = nullptr;
  view.backend_available = false;
  view.backend_name.clear();
  view.state = WY_MEDIA_STATE_ERROR;
  view.error = result.error.empty() ? "media core unavailable" : result.error;
  UpdateA11y(ctx, view);
  return false;
}

bool EnsurePlayer(wy_context* ctx, MediaViewState& view) {
  if (view.player != 0 && view.api != nullptr) {
    return true;
  }
  if (!EnsureBackend(ctx, view)) {
    return false;
  }
  wy_media_core_player player = 0;
  const wy_status status = view.api->player_create(&player);
  if (status != WY_OK || player == 0) {
    view.state = WY_MEDIA_STATE_ERROR;
    view.error = "media core player_create failed";
    UpdateA11y(ctx, view);
    return false;
  }
  view.player = player;
  ApplyPlayerConfig(view);
  return true;
}

bool PollPlayer(wy_context* ctx, MediaViewState& view, double elapsed_ms, bool emit_events,
                bool allow_position_event) {
  if (view.player == 0 || view.api == nullptr || view.api->poll == nullptr) {
    return false;
  }
  wy_media_core_info info = {};
  info.struct_size = WY_MEDIA_CORE_INFO_MIN_SIZE;
  const wy_status status = view.api->poll(view.player, &info);
  if (status != WY_OK || info.struct_size < WY_MEDIA_CORE_INFO_MIN_SIZE) {
    view.state = WY_MEDIA_STATE_ERROR;
    view.error = "media core poll failed";
    view.buffering = false;
    UpdateA11y(ctx, view);
    if (emit_events) {
      EmitStateChanged(ctx, view);
      EmitError(ctx, view, status != WY_OK ? status : WY_ERR_INVALID_STATE);
    }
    RequestDirty(ctx, view);
    return true;
  }
  const int next_state =
      std::clamp<int>(static_cast<int>(info.state), WY_MEDIA_STATE_IDLE, WY_MEDIA_STATE_ERROR);
  const int64_t next_position = std::max<int64_t>(0, info.position_ms);
  const int64_t next_duration = std::max<int64_t>(0, info.duration_ms);
  const bool next_buffering = info.buffering != 0;
  std::string next_title;
  if (info.title != nullptr && info.title_len != 0) {
    next_title.assign(info.title, info.title_len);
  }
  std::string next_error;
  if (info.error != nullptr && info.error_len != 0) {
    next_error.assign(info.error, info.error_len);
  }
  if (next_state == WY_MEDIA_STATE_ERROR && next_error.empty()) {
    next_error = "media core reported an error";
  }
  if (next_state != WY_MEDIA_STATE_ERROR) {
    next_error.clear();
  }
  const bool state_changed = next_state != view.state;
  const bool metadata_changed =
      next_title != view.title || next_duration != view.duration_ms ||
      info.video_width != view.video_width || info.video_height != view.video_height ||
      (info.has_audio != 0) != view.has_audio || (info.has_video != 0) != view.has_video;
  const bool buffering_changed = next_buffering != view.buffering;
  const bool position_changed = next_position != view.position_ms;
  const bool error_changed = next_error != view.error;

  view.state = next_state;
  view.position_ms = next_position;
  view.duration_ms = next_duration;
  view.video_width = info.video_width;
  view.video_height = info.video_height;
  view.has_audio = info.has_audio != 0;
  view.has_video = info.has_video != 0;
  view.buffering = next_buffering;
  view.title = std::move(next_title);
  view.error = std::move(next_error);

  if (state_changed || metadata_changed || buffering_changed || position_changed || error_changed) {
    RequestDirty(ctx, view);
  }
  if (emit_events) {
    if (state_changed) {
      EmitStateChanged(ctx, view);
      if (view.state == WY_MEDIA_STATE_ENDED) {
        EmitEnded(ctx, view);
      } else if (view.state == WY_MEDIA_STATE_ERROR) {
        EmitError(ctx, view, info.last_error != WY_OK ? info.last_error : WY_ERR_INVALID_STATE);
      }
    } else if (view.state == WY_MEDIA_STATE_ERROR && error_changed) {
      EmitError(ctx, view, info.last_error != WY_OK ? info.last_error : WY_ERR_INVALID_STATE);
    }
    if (metadata_changed) {
      EmitMetadataChanged(ctx, view);
    }
    if (buffering_changed) {
      EmitBuffering(ctx, view);
    }
    if (allow_position_event && view.state == WY_MEDIA_STATE_PLAYING && position_changed &&
        elapsed_ms > 0.0) {
      view.position_event_accum_ms += elapsed_ms;
      if (view.position_event_accum_ms >= kPositionEventIntervalMs) {
        view.position_event_accum_ms = 0.0;
        EmitPositionChanged(ctx, view);
        view.last_position_event_ms = view.position_ms;
      }
    } else if (view.state != WY_MEDIA_STATE_PLAYING) {
      view.position_event_accum_ms = 0.0;
    }
  }
  UpdateA11y(ctx, view);
  return state_changed || metadata_changed || buffering_changed || position_changed ||
         error_changed;
}

bool PollFrame(wy_context* ctx, MediaViewState& view) {
  if (view.player == 0 || view.api == nullptr || view.api->poll_frame == nullptr) {
    return false;
  }
  wy_media_core_frame frame = {};
  frame.struct_size = WY_MEDIA_CORE_FRAME_MIN_SIZE;
  const wy_status status = view.api->poll_frame(view.player, &frame);
  if (status != WY_OK) {
    view.state = WY_MEDIA_STATE_ERROR;
    view.error = "media core poll_frame failed";
    UpdateA11y(ctx, view);
    EmitStateChanged(ctx, view);
    EmitError(ctx, view, status);
    RequestDirty(ctx, view);
    return false;
  }
  if (frame.pixels == nullptr) {
    return false;
  }
  const uint32_t width = frame.width;
  const uint32_t height = frame.height;
  const uint32_t stride = frame.stride;
  const bool valid = frame.format == WY_MEDIA_CORE_FRAME_FORMAT_RGBA8 && width > 0 && height > 0 &&
                     width <= kMaxFrameDimension && height <= kMaxFrameDimension &&
                     stride >= width * 4u;
  if (!valid) {
    view.state = WY_MEDIA_STATE_ERROR;
    view.error = "media core returned an invalid video frame";
    UpdateA11y(ctx, view);
    EmitStateChanged(ctx, view);
    EmitError(ctx, view, WY_ERR_INVALID_ARGUMENT);
    RequestDirty(ctx, view);
    return false;
  }
  if (view.audio_only) {
    return false;
  }
  wy_texture_desc desc = {};
  wy_texture_desc_init(&desc);
  desc.pixels = frame.pixels;
  desc.width = width;
  desc.height = height;
  desc.stride = stride;
  desc.format = WY_TEXTURE_RGBA8_UNORM;
  const wy_texture next_texture = wy_texture_create(ctx, &desc);
  if (next_texture == 0) {
    view.state = WY_MEDIA_STATE_ERROR;
    view.error = "failed to create video texture";
    UpdateA11y(ctx, view);
    EmitStateChanged(ctx, view);
    EmitError(ctx, view, WY_ERR_OUT_OF_MEMORY);
    RequestDirty(ctx, view);
    return false;
  }
  const wy_texture previous_texture = view.frame_texture;
  view.frame_texture = next_texture;
  view.frame_width = width;
  view.frame_height = height;
  view.frame_sequence = frame.sequence;
  view.has_frame = true;
  if (!view.has_video) {
    view.has_video = true;
    if (view.video_width == 0 || view.video_height == 0) {
      view.video_width = width;
      view.video_height = height;
    }
  }
  Redraw(ctx, view);
  if (previous_texture != 0) {
    wy_texture_release(ctx, previous_texture);
  }
  return true;
}

wy_status PlayInternal(wy_context* ctx, MediaViewState& view, std::string_view operation) {
  if (view.source.empty()) {
    return Fail(ctx, WY_ERR_INVALID_STATE, "media view has no source", kCodeInvalidState,
                operation);
  }
  if (!EnsurePlayer(ctx, view)) {
    return Fail(ctx, WY_ERR_UNSUPPORTED, view.error.c_str(), kCodeBackendUnavailable, operation);
  }
  const wy_status status = view.api->play(view.player);
  if (status != WY_OK) {
    view.state = WY_MEDIA_STATE_ERROR;
    view.error = "media core play failed";
    UpdateA11y(ctx, view);
    EmitStateChanged(ctx, view);
    EmitError(ctx, view, status);
    RequestDirty(ctx, view);
    return Fail(ctx, status < 0 ? status : WY_ERR_INVALID_STATE, "media core play failed",
                kCodeCoreFailure, operation);
  }
  (void)PollPlayer(ctx, view, 0.0, true, false);
  if (!PollFrame(ctx, view) && view.dirty) {
    Redraw(ctx, view);
  }
  return WY_OK;
}

wy_status PauseInternal(wy_context* ctx, MediaViewState& view, std::string_view operation) {
  if (view.player == 0 || view.api == nullptr) {
    return Fail(ctx, WY_ERR_INVALID_STATE, "media view has no active player", kCodeInvalidState,
                operation);
  }
  const wy_status status = view.api->pause(view.player);
  if (status != WY_OK) {
    return Fail(ctx, status < 0 ? status : WY_ERR_INVALID_STATE, "media core pause failed",
                kCodeCoreFailure, operation);
  }
  (void)PollPlayer(ctx, view, 0.0, true, false);
  if (view.dirty) {
    Redraw(ctx, view);
  }
  return WY_OK;
}

wy_status StopInternal(wy_context* ctx, MediaViewState& view, std::string_view operation) {
  if (view.player == 0 || view.api == nullptr) {
    return Fail(ctx, WY_ERR_INVALID_STATE, "media view has no active player", kCodeInvalidState,
                operation);
  }
  const wy_status status = view.api->stop(view.player);
  if (status != WY_OK) {
    return Fail(ctx, status < 0 ? status : WY_ERR_INVALID_STATE, "media core stop failed",
                kCodeCoreFailure, operation);
  }
  ReleaseFrameTexture(ctx, view);
  (void)PollPlayer(ctx, view, 0.0, true, false);
  RequestDirty(ctx, view);
  Redraw(ctx, view);
  return WY_OK;
}

wy_status SeekInternal(wy_context* ctx, MediaViewState& view, int64_t target_ms,
                       std::string_view operation) {
  if (view.source.empty()) {
    return Fail(ctx, WY_ERR_INVALID_STATE, "media view has no source", kCodeInvalidState,
                operation);
  }
  if (view.player == 0 || view.api == nullptr) {
    if (!EnsurePlayer(ctx, view)) {
      return Fail(ctx, WY_ERR_UNSUPPORTED, view.error.c_str(), kCodeBackendUnavailable, operation);
    }
  }
  int64_t clamped = std::max<int64_t>(0, target_ms);
  if (view.duration_ms > 0) {
    clamped = std::min(clamped, view.duration_ms);
  }
  const wy_status status = view.api->seek(view.player, clamped);
  if (status != WY_OK) {
    view.state = WY_MEDIA_STATE_ERROR;
    view.error = "media core seek failed";
    UpdateA11y(ctx, view);
    EmitStateChanged(ctx, view);
    EmitError(ctx, view, status);
    RequestDirty(ctx, view);
    return Fail(ctx, status < 0 ? status : WY_ERR_INVALID_STATE, "media core seek failed",
                kCodeCoreFailure, operation);
  }
  (void)PollPlayer(ctx, view, 0.0, true, false);
  view.position_event_accum_ms = 0.0;
  EmitPositionChanged(ctx, view);
  const bool frame_rendered = PollFrame(ctx, view);
  if (!frame_rendered && view.dirty) {
    Redraw(ctx, view);
  }
  return WY_OK;
}

wy_status SetMutedInternal(wy_context* ctx, MediaViewState& view, bool muted,
                           std::string_view operation) {
  if (view.player != 0 && view.api != nullptr && view.api->set_muted != nullptr) {
    const wy_status status = view.api->set_muted(view.player, muted ? 1u : 0u);
    if (status != WY_OK) {
      return Fail(ctx, status < 0 ? status : WY_ERR_INVALID_STATE, "media core set_muted failed",
                  kCodeCoreFailure, operation);
    }
  }
  view.muted = muted;
  RequestDirty(ctx, view);
  Redraw(ctx, view);
  return WY_OK;
}

wy_status ToggleMuted(wy_context* ctx, MediaViewState& view, std::string_view operation) {
  return SetMutedInternal(ctx, view, !view.muted, operation);
}

wy_status TogglePlayPause(wy_context* ctx, MediaViewState& view, std::string_view operation) {
  if (view.state == WY_MEDIA_STATE_PLAYING) {
    return PauseInternal(ctx, view, operation);
  }
  return PlayInternal(ctx, view, operation);
}

wy_status SetVolumeInternal(wy_context* ctx, MediaViewState& view, double volume,
                            std::string_view operation) {
  if (!std::isfinite(volume) || volume < 0.0 || volume > 1.0) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "volume must be in [0, 1]", kCodeInvalidProperty,
                operation);
  }
  if (view.player != 0 && view.api != nullptr && view.api->set_volume != nullptr) {
    const wy_status status = view.api->set_volume(view.player, volume);
    if (status != WY_OK) {
      return Fail(ctx, status < 0 ? status : WY_ERR_INVALID_STATE, "media core set_volume failed",
                  kCodeCoreFailure, operation);
    }
  }
  view.volume = volume;
  return WY_OK;
}

wy_status SetPlaybackRate(wy_context* ctx, MediaViewState& view, double rate,
                          std::string_view operation) {
  if (!std::isfinite(rate) || rate < kMinPlaybackRate || rate > kMaxPlaybackRate) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "playback_rate must be in [0.25, 4.0]",
                kCodeInvalidProperty, operation);
  }
  if (view.player != 0 && view.api != nullptr && view.api->set_rate != nullptr) {
    const wy_status status = view.api->set_rate(view.player, rate);
    if (status != WY_OK) {
      return Fail(ctx, status < 0 ? status : WY_ERR_INVALID_STATE, "media core set_rate failed",
                  kCodeCoreFailure, operation);
    }
  }
  view.playback_rate = rate;
  return WY_OK;
}

wy_status OpenSource(wy_context* ctx, MediaViewState& view, std::string_view operation) {
  if (view.source.empty()) {
    const int previous_state = view.state;
    const bool had_metadata = view.duration_ms != 0 || !view.title.empty() || view.has_audio ||
                              view.has_video || view.video_width != 0 || view.video_height != 0;
    DestroyPlayer(view);
    ReleaseFrameTexture(ctx, view);
    ResetMetadata(view);
    if (!EnsureBackend(ctx, view)) {
      view.state = WY_MEDIA_STATE_ERROR;
    } else {
      view.state = WY_MEDIA_STATE_IDLE;
      view.error.clear();
    }
    if (previous_state != view.state) {
      EmitStateChanged(ctx, view);
      if (view.state == WY_MEDIA_STATE_ERROR) {
        EmitError(ctx, view, WY_ERR_UNSUPPORTED);
      }
    }
    if (had_metadata) {
      EmitMetadataChanged(ctx, view);
    }
    UpdateA11y(ctx, view);
    RequestDirty(ctx, view);
    return WY_OK;
  }
  const int previous_state = view.state;
  const bool had_metadata = view.duration_ms != 0 || !view.title.empty() || view.has_audio ||
                            view.has_video || view.video_width != 0 || view.video_height != 0;
  ReleaseFrameTexture(ctx, view);
  ResetMetadata(view);
  view.error.clear();
  view.position_event_accum_ms = 0.0;
  view.last_position_event_ms = -1;
  if (!EnsureBackend(ctx, view)) {
    const std::string message = view.error;
    if (previous_state != view.state) {
      EmitStateChanged(ctx, view);
    }
    if (had_metadata) {
      EmitMetadataChanged(ctx, view);
    }
    EmitBackendUnavailable(ctx, view, WY_ERR_UNSUPPORTED, message);
    RequestDirty(ctx, view);
    (void)operation;
    return WY_ERR_UNSUPPORTED;
  }
  if (!EnsurePlayer(ctx, view)) {
    const std::string message = view.error;
    if (previous_state != view.state) {
      EmitStateChanged(ctx, view);
    }
    if (had_metadata) {
      EmitMetadataChanged(ctx, view);
    }
    EmitBackendUnavailable(ctx, view, WY_ERR_OUT_OF_MEMORY, message);
    RequestDirty(ctx, view);
    return WY_ERR_OUT_OF_MEMORY;
  }
  const uint32_t flags =
      view.audio_only ? WY_MEDIA_CORE_SOURCE_FLAG_AUDIO_ONLY : WY_MEDIA_CORE_SOURCE_FLAG_NONE;
  const wy_status status = view.api->set_source(view.player, view.source.data(),
                                                static_cast<uint32_t>(view.source.size()), flags);
  if (status != WY_OK) {
    view.state = WY_MEDIA_STATE_ERROR;
    view.error = "media core set_source failed";
    UpdateA11y(ctx, view);
    if (previous_state != view.state) {
      EmitStateChanged(ctx, view);
    }
    if (had_metadata) {
      EmitMetadataChanged(ctx, view);
    }
    EmitError(ctx, view, status);
    RequestDirty(ctx, view);
    return status;
  }
  ApplyPlayerConfig(view);
  (void)PollPlayer(ctx, view, 0.0, true, false);
  (void)PollFrame(ctx, view);
  if (view.autoplay && view.state != WY_MEDIA_STATE_ERROR && view.state != WY_MEDIA_STATE_ENDED) {
    const wy_status play_status = view.api->play(view.player);
    if (play_status != WY_OK) {
      view.state = WY_MEDIA_STATE_ERROR;
      view.error = "media core play failed";
      UpdateA11y(ctx, view);
      EmitStateChanged(ctx, view);
      EmitError(ctx, view, play_status);
    } else {
      (void)PollPlayer(ctx, view, 0.0, true, false);
    }
  }
  if (view.dirty) {
    Redraw(ctx, view);
  }
  return WY_OK;
}

bool SetMediaProperty(wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                      const wy_value& value, std::string_view operation, wy_status* out_status) {
  (void)host;
  if (prop < WY_PROP_MEDIA_SOURCE || prop > WY_PROP_MEDIA_CONTROL_HEIGHT) {
    return false;
  }
  MediaViewState* view = StateOf(data);
  if (view == nullptr) {
    *out_status = WY_ERR_INVALID_STATE;
    return true;
  }
  switch (prop) {
    case WY_PROP_MEDIA_SOURCE: {
      if (value.kind != WY_VALUE_STR || (value.str.data == nullptr && value.str.len != 0)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "media_source expects a string",
                           kCodeInvalidProperty, operation);
        return true;
      }
      if (value.str.len > kMaxSourceBytes) {
        *out_status = Fail(ctx, WY_ERR_LIMIT, "media_source exceeds the source size limit",
                           kCodeInvalidProperty, operation);
        return true;
      }
      try {
        std::string source;
        if (value.str.len != 0) {
          source.assign(value.str.data, value.str.len);
        }
        view->source = std::move(source);
      } catch (...) {
        *out_status = Fail(ctx, WY_ERR_OUT_OF_MEMORY, "media_source allocation failed",
                           kCodeInvalidProperty, operation);
        return true;
      }
      const wy_status status = OpenSource(ctx, *view, operation);
      *out_status = status == WY_ERR_UNSUPPORTED ? WY_OK : status;
      return true;
    }
    case WY_PROP_MEDIA_VOLUME: {
      double volume = 0.0;
      if (!ReadNumber(value, &volume) || !std::isfinite(volume) || volume < 0.0 || volume > 1.0) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "media_volume must be in [0, 1]",
                           kCodeInvalidProperty, operation);
        return true;
      }
      *out_status = SetVolumeInternal(ctx, *view, volume, operation);
      return true;
    }
    case WY_PROP_MEDIA_MUTED: {
      bool muted = false;
      if (!ReadBool(value, &muted)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "media_muted expects bool",
                           kCodeInvalidProperty, operation);
        return true;
      }
      *out_status = SetMutedInternal(ctx, *view, muted, operation);
      return true;
    }
    case WY_PROP_MEDIA_LOOP: {
      bool loop = false;
      if (!ReadBool(value, &loop)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "media_loop expects bool",
                           kCodeInvalidProperty, operation);
        return true;
      }
      view->loop = loop;
      if (view->player != 0 && view->api != nullptr && view->api->set_loop != nullptr) {
        (void)view->api->set_loop(view->player, loop ? 1u : 0u);
      }
      *out_status = WY_OK;
      return true;
    }
    case WY_PROP_MEDIA_AUTOPLAY: {
      bool autoplay = false;
      if (!ReadBool(value, &autoplay)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "media_autoplay expects bool",
                           kCodeInvalidProperty, operation);
        return true;
      }
      view->autoplay = autoplay;
      *out_status = WY_OK;
      return true;
    }
    case WY_PROP_MEDIA_PLAYBACK_RATE: {
      double rate = 0.0;
      if (!ReadNumber(value, &rate)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "media_playback_rate expects a number",
                           kCodeInvalidProperty, operation);
        return true;
      }
      *out_status = SetPlaybackRate(ctx, *view, rate, operation);
      return true;
    }
    case WY_PROP_MEDIA_CONTROLS_VISIBLE: {
      bool visible = true;
      if (!ReadBool(value, &visible)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "media_controls_visible expects bool",
                           kCodeInvalidProperty, operation);
        return true;
      }
      view->controls_visible = visible;
      RequestDirty(ctx, *view);
      Redraw(ctx, *view);
      *out_status = WY_OK;
      return true;
    }
    case WY_PROP_MEDIA_AUDIO_ONLY: {
      bool audio_only = false;
      if (!ReadBool(value, &audio_only)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "media_audio_only expects bool",
                           kCodeInvalidProperty, operation);
        return true;
      }
      view->audio_only = audio_only;
      RequestDirty(ctx, *view);
      Redraw(ctx, *view);
      *out_status = WY_OK;
      return true;
    }
    case WY_PROP_MEDIA_BACKGROUND_COLOR:
    case WY_PROP_MEDIA_CONTROL_COLOR:
    case WY_PROP_MEDIA_TRACK_COLOR:
    case WY_PROP_MEDIA_ACCENT_COLOR: {
      if (value.kind != WY_VALUE_COLOR) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "media color property expects a color",
                           kCodeInvalidProperty, operation);
        return true;
      }
      if (prop == WY_PROP_MEDIA_BACKGROUND_COLOR) {
        view->background_color = value.color;
      } else if (prop == WY_PROP_MEDIA_CONTROL_COLOR) {
        view->control_color = value.color;
      } else if (prop == WY_PROP_MEDIA_TRACK_COLOR) {
        view->track_color = value.color;
      } else {
        view->accent_color = value.color;
      }
      RequestDirty(ctx, *view);
      Redraw(ctx, *view);
      *out_status = WY_OK;
      return true;
    }
    case WY_PROP_MEDIA_CONTROL_HEIGHT: {
      double height = 0.0;
      if (!ReadNumber(value, &height) || !std::isfinite(height) || height < 20.0 ||
          height > 120.0) {
        *out_status =
            Fail(ctx, WY_ERR_INVALID_ARGUMENT, "media_control_height must be in [20, 120]",
                 kCodeInvalidProperty, operation);
        return true;
      }
      view->control_height = height;
      RequestDirty(ctx, *view);
      Redraw(ctx, *view);
      *out_status = WY_OK;
      return true;
    }
    case WY_PROP_MEDIA_STATE:
    case WY_PROP_MEDIA_POSITION_MS:
    case WY_PROP_MEDIA_DURATION_MS:
    case WY_PROP_MEDIA_HAS_AUDIO:
    case WY_PROP_MEDIA_HAS_VIDEO:
    case WY_PROP_MEDIA_VIDEO_WIDTH:
    case WY_PROP_MEDIA_VIDEO_HEIGHT:
    case WY_PROP_MEDIA_TITLE:
    case WY_PROP_MEDIA_ERROR:
    case WY_PROP_MEDIA_BUFFERING:
    case WY_PROP_MEDIA_BACKEND_AVAILABLE:
    case WY_PROP_MEDIA_BACKEND_NAME:
      *out_status = Fail(ctx, WY_ERR_READ_ONLY, "media property is read-only", kCodeInvalidProperty,
                         operation);
      return true;
    default:
      *out_status = Fail(ctx, WY_ERR_UNSUPPORTED, "media property is not implemented",
                         kCodeInvalidProperty, operation);
      return true;
  }
}

bool GetMediaProperty(wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                      wy_value* out, std::string_view operation, wy_status* out_status) {
  (void)host;
  if (prop < WY_PROP_MEDIA_SOURCE || prop > WY_PROP_MEDIA_CONTROL_HEIGHT) {
    return false;
  }
  MediaViewState* view = StateOf(data);
  if (view == nullptr) {
    *out_status = WY_ERR_INVALID_STATE;
    return true;
  }
  if (out == nullptr) {
    *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "property output is null",
                       kCodeInvalidProperty, operation);
    return true;
  }
  switch (prop) {
    case WY_PROP_MEDIA_SOURCE:
      *out = MakeBorrowedString(data, view->source);
      break;
    case WY_PROP_MEDIA_STATE:
      *out = MakeI64(view->state, WY_VALUE_FLAG_READ_ONLY);
      break;
    case WY_PROP_MEDIA_POSITION_MS:
      *out = MakeI64(view->position_ms, WY_VALUE_FLAG_READ_ONLY);
      break;
    case WY_PROP_MEDIA_DURATION_MS:
      *out = MakeI64(view->duration_ms, WY_VALUE_FLAG_READ_ONLY);
      break;
    case WY_PROP_MEDIA_VOLUME:
      *out = MakeF64(view->volume);
      break;
    case WY_PROP_MEDIA_MUTED:
      *out = MakeBool(view->muted);
      break;
    case WY_PROP_MEDIA_LOOP:
      *out = MakeBool(view->loop);
      break;
    case WY_PROP_MEDIA_AUTOPLAY:
      *out = MakeBool(view->autoplay);
      break;
    case WY_PROP_MEDIA_PLAYBACK_RATE:
      *out = MakeF64(view->playback_rate);
      break;
    case WY_PROP_MEDIA_CONTROLS_VISIBLE:
      *out = MakeBool(view->controls_visible);
      break;
    case WY_PROP_MEDIA_HAS_AUDIO:
      *out = MakeBool(view->has_audio, WY_VALUE_FLAG_READ_ONLY);
      break;
    case WY_PROP_MEDIA_HAS_VIDEO:
      *out = MakeBool(view->has_video, WY_VALUE_FLAG_READ_ONLY);
      break;
    case WY_PROP_MEDIA_VIDEO_WIDTH:
      *out = MakeI64(static_cast<int64_t>(view->video_width), WY_VALUE_FLAG_READ_ONLY);
      break;
    case WY_PROP_MEDIA_VIDEO_HEIGHT:
      *out = MakeI64(static_cast<int64_t>(view->video_height), WY_VALUE_FLAG_READ_ONLY);
      break;
    case WY_PROP_MEDIA_TITLE:
      *out = MakeBorrowedString(data, view->title);
      break;
    case WY_PROP_MEDIA_ERROR:
      *out = MakeBorrowedString(data, view->error);
      break;
    case WY_PROP_MEDIA_BUFFERING:
      *out = MakeBool(view->buffering, WY_VALUE_FLAG_READ_ONLY);
      break;
    case WY_PROP_MEDIA_AUDIO_ONLY:
      *out = MakeBool(view->audio_only);
      break;
    case WY_PROP_MEDIA_BACKEND_AVAILABLE:
      *out = MakeBool(view->backend_available, WY_VALUE_FLAG_READ_ONLY);
      break;
    case WY_PROP_MEDIA_BACKEND_NAME:
      *out = MakeBorrowedString(data, view->backend_name);
      break;
    case WY_PROP_MEDIA_BACKGROUND_COLOR:
      *out = MakeColorValue(view->background_color);
      break;
    case WY_PROP_MEDIA_CONTROL_COLOR:
      *out = MakeColorValue(view->control_color);
      break;
    case WY_PROP_MEDIA_TRACK_COLOR:
      *out = MakeColorValue(view->track_color);
      break;
    case WY_PROP_MEDIA_ACCENT_COLOR:
      *out = MakeColorValue(view->accent_color);
      break;
    case WY_PROP_MEDIA_CONTROL_HEIGHT:
      *out = MakeF64(view->control_height);
      break;
    default:
      *out_status = Fail(ctx, WY_ERR_UNSUPPORTED, "media property getter is not implemented",
                         kCodeInvalidProperty, operation);
      return true;
  }
  *out_status = WY_OK;
  return true;
}

bool ResetMediaProperty(wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                        std::string_view operation, wy_status* out_status) {
  (void)host;
  if (prop < WY_PROP_MEDIA_SOURCE || prop > WY_PROP_MEDIA_CONTROL_HEIGHT) {
    return false;
  }
  MediaViewState* view = StateOf(data);
  if (view == nullptr) {
    *out_status = WY_ERR_INVALID_STATE;
    return true;
  }
  switch (prop) {
    case WY_PROP_MEDIA_SOURCE:
      view->source.clear();
      *out_status = OpenSource(ctx, *view, operation);
      return true;
    case WY_PROP_MEDIA_VOLUME:
      view->volume = 1.0;
      ApplyPlayerConfig(*view);
      *out_status = WY_OK;
      return true;
    case WY_PROP_MEDIA_MUTED:
      view->muted = false;
      ApplyPlayerConfig(*view);
      RequestDirty(ctx, *view);
      Redraw(ctx, *view);
      *out_status = WY_OK;
      return true;
    case WY_PROP_MEDIA_LOOP:
      view->loop = false;
      ApplyPlayerConfig(*view);
      *out_status = WY_OK;
      return true;
    case WY_PROP_MEDIA_AUTOPLAY:
      view->autoplay = false;
      *out_status = WY_OK;
      return true;
    case WY_PROP_MEDIA_PLAYBACK_RATE:
      view->playback_rate = 1.0;
      ApplyPlayerConfig(*view);
      *out_status = WY_OK;
      return true;
    case WY_PROP_MEDIA_CONTROLS_VISIBLE:
      view->controls_visible = true;
      RequestDirty(ctx, *view);
      Redraw(ctx, *view);
      *out_status = WY_OK;
      return true;
    case WY_PROP_MEDIA_AUDIO_ONLY:
      view->audio_only = false;
      RequestDirty(ctx, *view);
      Redraw(ctx, *view);
      *out_status = WY_OK;
      return true;
    case WY_PROP_MEDIA_BACKGROUND_COLOR:
      view->background_color = wy_color{20, 20, 24, 255};
      RequestDirty(ctx, *view);
      Redraw(ctx, *view);
      *out_status = WY_OK;
      return true;
    case WY_PROP_MEDIA_CONTROL_COLOR:
      view->control_color = wy_color{235, 235, 235, 255};
      RequestDirty(ctx, *view);
      Redraw(ctx, *view);
      *out_status = WY_OK;
      return true;
    case WY_PROP_MEDIA_TRACK_COLOR:
      view->track_color = wy_color{90, 90, 96, 255};
      RequestDirty(ctx, *view);
      Redraw(ctx, *view);
      *out_status = WY_OK;
      return true;
    case WY_PROP_MEDIA_ACCENT_COLOR:
      view->accent_color = wy_color{64, 140, 255, 255};
      RequestDirty(ctx, *view);
      Redraw(ctx, *view);
      *out_status = WY_OK;
      return true;
    case WY_PROP_MEDIA_CONTROL_HEIGHT:
      view->control_height = kDefaultControlHeight;
      RequestDirty(ctx, *view);
      Redraw(ctx, *view);
      *out_status = WY_OK;
      return true;
    default:
      *out_status = Fail(ctx, WY_ERR_READ_ONLY, "media property is read-only", kCodeInvalidProperty,
                         operation);
      return true;
  }
}

bool InvokeMedia(wy_context* ctx, wy_node host, ComponentData& data, uint32_t action,
                 const wy_value* args, uint32_t argc, wy_value* result, wy_status* out_status) {
  (void)host;
  (void)result;
  if (action < WY_ACTION_MEDIA_PLAY || action > WY_ACTION_MEDIA_RELOAD) {
    return false;
  }
  MediaViewState* view = StateOf(data);
  if (view == nullptr) {
    *out_status = WY_ERR_INVALID_STATE;
    return true;
  }
  auto require_args = [&](uint32_t minimum, uint32_t maximum) {
    if (argc < minimum || argc > maximum || (args == nullptr && argc != 0)) {
      *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "action argument count is invalid",
                         kCodeInvalidProperty, "component.invoke");
      return false;
    }
    return true;
  };
  switch (action) {
    case WY_ACTION_MEDIA_PLAY:
      if (!require_args(0, 0)) {
        return true;
      }
      *out_status = PlayInternal(ctx, *view, "component.invoke");
      return true;
    case WY_ACTION_MEDIA_PAUSE:
      if (!require_args(0, 0)) {
        return true;
      }
      *out_status = PauseInternal(ctx, *view, "component.invoke");
      return true;
    case WY_ACTION_MEDIA_STOP:
      if (!require_args(0, 0)) {
        return true;
      }
      *out_status = StopInternal(ctx, *view, "component.invoke");
      return true;
    case WY_ACTION_MEDIA_TOGGLE:
      if (!require_args(0, 0)) {
        return true;
      }
      *out_status = TogglePlayPause(ctx, *view, "component.invoke");
      return true;
    case WY_ACTION_MEDIA_SEEK: {
      if (!require_args(1, 1)) {
        return true;
      }
      int64_t target = 0;
      if (!ReadInteger(args[0], &target) || target < 0) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT,
                           "media_seek expects a non-negative millisecond position",
                           kCodeInvalidProperty, "component.invoke");
        return true;
      }
      *out_status = SeekInternal(ctx, *view, target, "component.invoke");
      return true;
    }
    case WY_ACTION_MEDIA_SEEK_RELATIVE: {
      if (!require_args(1, 1)) {
        return true;
      }
      int64_t delta = 0;
      if (!ReadInteger(args[0], &delta)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "media_seek_relative expects milliseconds",
                           kCodeInvalidProperty, "component.invoke");
        return true;
      }
      int64_t target = 0;
      const int64_t max_value = std::numeric_limits<int64_t>::max();
      const int64_t min_value = std::numeric_limits<int64_t>::min();
      if (delta > 0 && view->position_ms > max_value - delta) {
        target = max_value;
      } else if (delta < 0 && view->position_ms < min_value - delta) {
        target = min_value;
      } else {
        target = view->position_ms + delta;
      }
      if (target < 0) {
        target = 0;
      }
      if (view->duration_ms > 0 && target > view->duration_ms) {
        target = view->duration_ms;
      }
      *out_status = SeekInternal(ctx, *view, target, "component.invoke");
      return true;
    }
    case WY_ACTION_MEDIA_SET_VOLUME: {
      if (!require_args(1, 1)) {
        return true;
      }
      double volume = 0.0;
      if (!ReadNumber(args[0], &volume)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "media_set_volume expects a number",
                           kCodeInvalidProperty, "component.invoke");
        return true;
      }
      *out_status = SetVolumeInternal(ctx, *view, volume, "component.invoke");
      return true;
    }
    case WY_ACTION_MEDIA_MUTE: {
      if (!require_args(0, 1)) {
        return true;
      }
      if (argc == 0) {
        *out_status = ToggleMuted(ctx, *view, "component.invoke");
        return true;
      }
      bool muted = false;
      if (!ReadBool(args[0], &muted)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "media_mute expects bool",
                           kCodeInvalidProperty, "component.invoke");
        return true;
      }
      *out_status = SetMutedInternal(ctx, *view, muted, "component.invoke");
      return true;
    }
    case WY_ACTION_MEDIA_RELOAD: {
      if (!require_args(0, 0)) {
        return true;
      }
      const int previous_state = view->state;
      const bool had_metadata = view->duration_ms != 0 || !view->title.empty() || view->has_audio ||
                                view->has_video || view->video_width != 0 ||
                                view->video_height != 0;
      DestroyPlayer(*view);
      ReleaseFrameTexture(ctx, *view);
      ResetMetadata(*view);
      view->error.clear();
      if (!EnsureBackend(ctx, *view)) {
        const std::string message = view->error;
        if (previous_state != view->state) {
          EmitStateChanged(ctx, *view);
        }
        if (had_metadata) {
          EmitMetadataChanged(ctx, *view);
        }
        EmitBackendUnavailable(ctx, *view, WY_ERR_UNSUPPORTED, message);
        RequestDirty(ctx, *view);
        *out_status = Fail(ctx, WY_ERR_UNSUPPORTED, message.c_str(), kCodeBackendUnavailable,
                           "component.invoke");
        return true;
      }
      view->state = WY_MEDIA_STATE_IDLE;
      *out_status = OpenSource(ctx, *view, "component.invoke");
      return true;
    }
    default:
      *out_status = Fail(ctx, WY_ERR_UNSUPPORTED, "media action is not implemented",
                         kCodeInvalidProperty, "component.invoke");
      return true;
  }
}

wy_query_item MakeQueryItem(uint32_t query_id) {
  wy_query_item item = {};
  item.struct_size = WY_QUERY_ITEM_MIN_SIZE;
  item.query_id = query_id;
  item.value.struct_size = WY_VALUE_MIN_SIZE;
  item.value.kind = WY_VALUE_NONE;
  return item;
}

wy_status EmitQueryItem(wy_query_fn fn, void* user, const wy_query_item& item) {
  const int32_t decision = fn(user, &item);
  if (decision < 0) {
    return static_cast<wy_status>(decision);
  }
  return WY_OK;
}

bool QueryMedia(wy_context* ctx, wy_node host, ComponentData& data, uint32_t query,
                const wy_value* args, uint32_t argc, wy_query_fn fn, void* user,
                wy_status* out_status) {
  (void)host;
  if (query < WY_QUERY_MEDIA_STATE || query > WY_QUERY_MEDIA_BACKEND) {
    return false;
  }
  MediaViewState* view = StateOf(data);
  if (view == nullptr) {
    *out_status = WY_ERR_INVALID_STATE;
    return true;
  }
  (void)args;
  if (argc != 0) {
    *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "media query takes no arguments",
                       kCodeInvalidProperty, "component.query");
    return true;
  }
  switch (query) {
    case WY_QUERY_MEDIA_STATE: {
      wy_query_item item = MakeQueryItem(query);
      item.value = MakeI64(view->state, WY_VALUE_FLAG_READ_ONLY);
      *out_status = EmitQueryItem(fn, user, item);
      return true;
    }
    case WY_QUERY_MEDIA_POSITION: {
      wy_query_item item = MakeQueryItem(query);
      item.value = MakeI64(view->position_ms, WY_VALUE_FLAG_READ_ONLY);
      *out_status = EmitQueryItem(fn, user, item);
      return true;
    }
    case WY_QUERY_MEDIA_DURATION: {
      wy_query_item item = MakeQueryItem(query);
      item.value = MakeI64(view->duration_ms, WY_VALUE_FLAG_READ_ONLY);
      *out_status = EmitQueryItem(fn, user, item);
      return true;
    }
    case WY_QUERY_MEDIA_BACKEND: {
      wy_component_media_backend record = {};
      record.struct_size = WY_COMPONENT_MEDIA_BACKEND_MIN_SIZE;
      record.available = view->backend_available ? 1u : 0u;
      record.state = static_cast<uint32_t>(view->state);
      record.buffering = view->buffering ? 1u : 0u;
      record.position_ms = view->position_ms;
      record.duration_ms = view->duration_ms;
      record.video_width = view->video_width;
      record.video_height = view->video_height;
      record.has_audio = view->has_audio ? 1u : 0u;
      record.has_video = view->has_video ? 1u : 0u;
      record.muted = view->muted ? 1u : 0u;
      record.loop = view->loop ? 1u : 0u;
      record.volume = view->volume;
      record.playback_rate = view->playback_rate;
      record.backend_name.len = static_cast<uint32_t>(view->backend_name.size());
      record.backend_name.flags = WY_STR_BORROWED;
      record.backend_name.data = view->backend_name.empty() ? "" : view->backend_name.c_str();
      record.error.len = static_cast<uint32_t>(view->error.size());
      record.error.flags = WY_STR_BORROWED;
      record.error.data = view->error.empty() ? "" : view->error.c_str();
      wy_query_item item = MakeQueryItem(query);
      item.data = &record;
      item.data_size = sizeof(record);
      item.value = MakeBool(view->backend_available, WY_VALUE_FLAG_READ_ONLY);
      *out_status = EmitQueryItem(fn, user, item);
      return true;
    }
    default:
      *out_status = Fail(ctx, WY_ERR_UNSUPPORTED, "media query is not implemented",
                         kCodeInvalidProperty, "component.query");
      return true;
  }
}

void SeekFromPointerRatio(wy_context* ctx, MediaViewState& view, const MediaGeometry& geometry,
                          float local_x) {
  if (view.duration_ms <= 0 || geometry.progress.w <= 0.0f) {
    return;
  }
  const double ratio = std::clamp(
      static_cast<double>((local_x - geometry.progress.x) / geometry.progress.w), 0.0, 1.0);
  const int64_t target =
      static_cast<int64_t>(std::llround(ratio * static_cast<double>(view.duration_ms)));
  (void)SeekInternal(ctx, view, target, "component.pointer");
}

bool PointerEvent(wy_context* ctx, wy_node host, ComponentData& data, const DebugEvent& event,
                  bool* out_capture) {
  (void)host;
  if (out_capture != nullptr) {
    *out_capture = false;
  }
  MediaViewState* view = StateOf(data);
  if (view == nullptr) {
    return false;
  }
  const Node* host_node = FindNode(ctx, view->host);
  if (host_node == nullptr) {
    return false;
  }
  auto reset_pointer = [&]() {
    view->pressed_control = 0;
    view->dragging_progress = false;
    view->drag_pointer_id = -1;
  };
  switch (event.type) {
    case WY_EVENT_POINTER_DOWN: {
      const bool primary_pointer =
          event.button == WY_POINTER_BUTTON_LEFT ||
          event.pointer_type == WY_POINTER_TYPE_TOUCH ||
          event.pointer_type == WY_POINTER_TYPE_PEN;
      if (!host_node->enabled || !host_node->visible || !primary_pointer) {
        return false;
      }
      float local_x = 0.0f;
      float local_y = 0.0f;
      MediaGeometry geometry;
      if (!PointToLocal(ctx, *view, event.x, event.y, &local_x, &local_y, &geometry)) {
        return false;
      }
      if (geometry.controls && PointInRect(local_x, local_y, geometry.play)) {
        view->pressed_control = 1;
        view->drag_pointer_id = event.pointer_id;
        if (out_capture != nullptr) {
          *out_capture = true;
        }
        return true;
      }
      if (geometry.controls && PointInRect(local_x, local_y, geometry.mute)) {
        view->pressed_control = 2;
        view->drag_pointer_id = event.pointer_id;
        if (out_capture != nullptr) {
          *out_capture = true;
        }
        return true;
      }
      if (geometry.controls && PointInRect(local_x, local_y, geometry.progress_hit)) {
        view->dragging_progress = true;
        view->drag_pointer_id = event.pointer_id;
        view->pressed_control = 0;
        if (out_capture != nullptr) {
          *out_capture = true;
        }
        SeekFromPointerRatio(ctx, *view, geometry, local_x);
        return true;
      }
      return false;
    }
    case WY_EVENT_POINTER_MOVE: {
      if (view->drag_pointer_id != event.pointer_id) {
        return false;
      }
      if (view->dragging_progress) {
        float local_x = 0.0f;
        float local_y = 0.0f;
        MediaGeometry geometry;
        if (PointToLocal(ctx, *view, event.x, event.y, &local_x, &local_y, &geometry)) {
          SeekFromPointerRatio(ctx, *view, geometry, local_x);
        }
        if (out_capture != nullptr) {
          *out_capture = true;
        }
        return true;
      }
      if (view->pressed_control != 0) {
        if (out_capture != nullptr) {
          *out_capture = true;
        }
        return true;
      }
      return false;
    }
    case WY_EVENT_POINTER_UP: {
      if (view->drag_pointer_id != event.pointer_id) {
        return false;
      }
      float local_x = 0.0f;
      float local_y = 0.0f;
      MediaGeometry geometry;
      const bool mapped = PointToLocal(ctx, *view, event.x, event.y, &local_x, &local_y, &geometry);
      const int pressed = view->pressed_control;
      const bool was_dragging = view->dragging_progress;
      if (was_dragging && mapped) {
        SeekFromPointerRatio(ctx, *view, geometry, local_x);
      }
      reset_pointer();
      if (pressed == 1 && mapped && PointInRect(local_x, local_y, geometry.play)) {
        (void)TogglePlayPause(ctx, *view, "component.pointer");
      } else if (pressed == 2 && mapped && PointInRect(local_x, local_y, geometry.mute)) {
        (void)ToggleMuted(ctx, *view, "component.pointer");
      }
      return true;
    }
    case WY_EVENT_POINTER_CANCEL: {
      if (view->pressed_control == 0 && !view->dragging_progress) {
        return false;
      }
      reset_pointer();
      return true;
    }
    case WY_EVENT_POINTER_LEAVE:
      return view->pressed_control != 0 || view->dragging_progress;
    default:
      return false;
  }
}

bool KeyEvent(wy_context* ctx, wy_node host, ComponentData& data, const DebugEvent& event) {
  (void)host;
  MediaViewState* view = StateOf(data);
  if (view == nullptr || event.type != WY_EVENT_KEY_DOWN) {
    return false;
  }
  if (view->source.empty() && view->player == 0) {
    return false;
  }
  switch (event.key) {
    case WY_KEY_SPACE:
    case WY_KEY_ENTER:
      (void)TogglePlayPause(ctx, *view, "component.key");
      return true;
    case WY_KEY_LEFT:
      (void)SeekInternal(ctx, *view, std::max<int64_t>(0, view->position_ms - kSeekStepMs),
                         "component.key");
      return true;
    case WY_KEY_RIGHT:
      (void)SeekInternal(ctx, *view, view->position_ms + kSeekStepMs, "component.key");
      return true;
    case WY_KEY_HOME:
      (void)SeekInternal(ctx, *view, 0, "component.key");
      return true;
    case WY_KEY_END:
      (void)SeekInternal(ctx, *view, view->duration_ms, "component.key");
      return true;
    case WY_KEY_UP:
      (void)SetVolumeInternal(ctx, *view, std::min(1.0, view->volume + 0.05), "component.key");
      return true;
    case WY_KEY_DOWN:
      (void)SetVolumeInternal(ctx, *view, std::max(0.0, view->volume - 0.05), "component.key");
      return true;
    case 'm':
    case 'M':
      (void)ToggleMuted(ctx, *view, "component.key");
      return true;
    default:
      return false;
  }
}

void FocusEvent(wy_context* ctx, wy_node host, ComponentData& data, bool focused) {
  (void)host;
  MediaViewState* view = StateOf(data);
  if (view == nullptr) {
    return;
  }
  view->focused = focused;
  RequestDirty(ctx, *view);
  Redraw(ctx, *view);
}

void A11yAction(wy_context* ctx, wy_node host, ComponentData& data, int32_t action, float value) {
  (void)host;
  (void)value;
  MediaViewState* view = StateOf(data);
  if (view == nullptr || action != WY_A11Y_ACTION_ACTIVATE) {
    return;
  }
  (void)TogglePlayPause(ctx, *view, "component.a11y");
}

bool HasMotion(wy_context* ctx, wy_node host, ComponentData& data) {
  (void)ctx;
  (void)host;
  const MediaViewState* view = StateOf(data);
  return view != nullptr && view->player != 0 &&
         (view->state == WY_MEDIA_STATE_PLAYING || view->state == WY_MEDIA_STATE_LOADING);
}

void Advance(wy_context* ctx, wy_node host, ComponentData& data, double dt) {
  (void)host;
  MediaViewState* view = StateOf(data);
  if (view == nullptr || view->player == 0 || view->api == nullptr || !(dt > 0.0)) {
    return;
  }
  if (view->state != WY_MEDIA_STATE_PLAYING && view->state != WY_MEDIA_STATE_LOADING) {
    return;
  }
  double clamped = std::min(dt, 60.0);
  uint64_t dt_ms = static_cast<uint64_t>(std::llround(clamped * 1000.0));
  if (dt_ms == 0) {
    dt_ms = 1;
  }
  if (view->api->tick != nullptr) {
    view->api->tick(view->player, dt_ms);
  }
  (void)PollPlayer(ctx, *view, static_cast<double>(dt_ms), true, true);
  const bool frame_rendered = PollFrame(ctx, *view);
  if (!frame_rendered && view->dirty) {
    Redraw(ctx, *view);
  }
}

void SyncLayout(wy_context* ctx, wy_node host, ComponentData& data) {
  (void)host;
  MediaViewState* view = StateOf(data);
  if (view == nullptr) {
    return;
  }
  float width = 0.0f;
  float height = 0.0f;
  if (CanvasSize(ctx, *view, &width, &height)) {
    if (width != view->last_layout_width || height != view->last_layout_height) {
      view->last_layout_width = width;
      view->last_layout_height = height;
      view->dirty = true;
    }
  }
  if (view->dirty) {
    RenderCanvas(ctx, *view);
    view->dirty = false;
  }
}

void ReleaseResources(wy_context* ctx, ComponentData& data) {
  MediaViewState* view = StateOf(data);
  if (view == nullptr) {
    return;
  }
  DestroyPlayer(*view);
  ReleaseFrameTexture(ctx, *view);
}

wy_status CreateMediaView(wy_context* ctx, wy_node host, ComponentData& data,
                          std::string_view operation) {
  (void)operation;
  MediaViewState* view = new (std::nothrow) MediaViewState();
  if (view == nullptr) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  view->ctx = ctx;
  view->host = host;
  data.extension_state = view;
  (void)EnsureBackend(ctx, *view);
  UpdateA11y(ctx, *view);

  wy_style canvas_style = {};
  wy_style_init(&canvas_style, sizeof(canvas_style));
  canvas_style.position = WY_POSITION_ABSOLUTE;
  canvas_style.display = WY_DISPLAY_BLOCK;
  canvas_style.left.kind = WY_LENGTH_PX;
  canvas_style.left.value = 0.0f;
  canvas_style.top.kind = WY_LENGTH_PX;
  canvas_style.top.value = 0.0f;
  canvas_style.width.kind = WY_LENGTH_PERCENT;
  canvas_style.width.value = 100.0f;
  canvas_style.height.kind = WY_LENGTH_PERCENT;
  canvas_style.height.value = 100.0f;
  canvas_style.flex_shrink = 0.0f;
  const wy_node canvas_id = CreateNode(ctx, host, WY_NODE_CANVAS, &canvas_style);
  if (canvas_id == 0) {
    data.extension_state = nullptr;
    delete view;
    return WY_ERR_OUT_OF_MEMORY;
  }
  Node* canvas_node = FindNode(ctx, canvas_id);
  if (canvas_node != nullptr) {
    canvas_node->a11y_flags = WY_A11Y_HIDDEN;
    canvas_node->a11y_role = WY_A11Y_ROLE_NONE;
  }
  view->canvas_node = canvas_id;
  RenderCanvas(ctx, *view);
  view->dirty = false;
  return WY_OK;
}

void DestroyMediaViewState(void* state) {
  auto* view = static_cast<MediaViewState*>(state);
  if (view == nullptr) {
    return;
  }
  DestroyPlayer(*view);
  delete view;
}

ComponentExtensionOps MakeOps() {
  ComponentExtensionOps ops = {};
  ops.create = [](wy_context* ctx, wy_node host, ComponentData& data,
                  std::string_view operation) -> wy_status {
    try {
      return CreateMediaView(ctx, host, data, operation);
    } catch (...) {
      return WY_ERR_OUT_OF_MEMORY;
    }
  };
  ops.destroy = [](void* state) {
    try {
      DestroyMediaViewState(state);
    } catch (...) {
    }
  };
  ops.set_property = [](wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                        const wy_value& value, std::string_view operation,
                        wy_status* out_status) -> bool {
    try {
      return SetMediaProperty(ctx, host, data, prop, value, operation, out_status);
    } catch (...) {
      if (out_status != nullptr) {
        *out_status = WY_ERR_OUT_OF_MEMORY;
      }
      return true;
    }
  };
  ops.get_property = [](wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                        wy_value* out, std::string_view operation, wy_status* out_status) -> bool {
    try {
      return GetMediaProperty(ctx, host, data, prop, out, operation, out_status);
    } catch (...) {
      if (out_status != nullptr) {
        *out_status = WY_ERR_OUT_OF_MEMORY;
      }
      return true;
    }
  };
  ops.reset_property = [](wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                          std::string_view operation, wy_status* out_status) -> bool {
    try {
      return ResetMediaProperty(ctx, host, data, prop, operation, out_status);
    } catch (...) {
      if (out_status != nullptr) {
        *out_status = WY_ERR_OUT_OF_MEMORY;
      }
      return true;
    }
  };
  ops.invoke = [](wy_context* ctx, wy_node host, ComponentData& data, uint32_t action,
                  const wy_value* args, uint32_t argc, wy_value* result,
                  wy_status* out_status) -> bool {
    try {
      return InvokeMedia(ctx, host, data, action, args, argc, result, out_status);
    } catch (...) {
      if (out_status != nullptr) {
        *out_status = WY_ERR_OUT_OF_MEMORY;
      }
      return true;
    }
  };
  ops.query = [](wy_context* ctx, wy_node host, ComponentData& data, uint32_t query,
                 const wy_value* args, uint32_t argc, wy_query_fn fn, void* user,
                 wy_status* out_status) -> bool {
    try {
      return QueryMedia(ctx, host, data, query, args, argc, fn, user, out_status);
    } catch (...) {
      if (out_status != nullptr) {
        *out_status = WY_ERR_OUT_OF_MEMORY;
      }
      return true;
    }
  };
  ops.sync_layout = [](wy_context* ctx, wy_node host, ComponentData& data) {
    try {
      SyncLayout(ctx, host, data);
    } catch (...) {
    }
  };
  ops.pointer_event = [](wy_context* ctx, wy_node host, ComponentData& data,
                         const DebugEvent& event, bool* out_capture) -> bool {
    try {
      return PointerEvent(ctx, host, data, event, out_capture);
    } catch (...) {
      if (out_capture != nullptr) {
        *out_capture = false;
      }
      return false;
    }
  };
  ops.key_event = [](wy_context* ctx, wy_node host, ComponentData& data,
                     const DebugEvent& event) -> bool {
    try {
      return KeyEvent(ctx, host, data, event);
    } catch (...) {
      return false;
    }
  };
  ops.focus_event = [](wy_context* ctx, wy_node host, ComponentData& data, bool focused) {
    try {
      FocusEvent(ctx, host, data, focused);
    } catch (...) {
    }
  };
  ops.a11y_action = [](wy_context* ctx, wy_node host, ComponentData& data, int32_t action,
                       float value) {
    try {
      A11yAction(ctx, host, data, action, value);
    } catch (...) {
    }
  };
  ops.has_motion = [](wy_context* ctx, wy_node host, ComponentData& data) -> bool {
    try {
      return HasMotion(ctx, host, data);
    } catch (...) {
      return false;
    }
  };
  ops.advance = [](wy_context* ctx, wy_node host, ComponentData& data, double dt) {
    try {
      Advance(ctx, host, data, dt);
    } catch (...) {
    }
  };
  ops.release_resources = [](wy_context* ctx, ComponentData& data) {
    try {
      ReleaseResources(ctx, data);
    } catch (...) {
    }
  };
  return ops;
}

}  // namespace
}  // namespace wenyi::media

namespace wenyi {

const ComponentExtensionOps* MediaViewComponentExtensionOps() {
  static const ComponentExtensionOps ops = media::MakeOps();
  return &ops;
}

}  // namespace wenyi
