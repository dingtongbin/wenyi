// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Test-only deterministic external media core implementing the optional
// wenyi_media_core.h plugin ABI. This shared library is built only for tests
// and is never linked into libwenyi.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <new>
#include <string>
#include <vector>

#include "wenyi/wenyi_media_core.h"

namespace {

constexpr uint32_t kFrameWidth = 64;
constexpr uint32_t kFrameHeight = 48;

struct TestPlayer {
  std::string source;
  int state = WY_MEDIA_CORE_STATE_IDLE;
  int64_t position_ms = 0;
  int64_t duration_ms = 0;
  uint32_t video_width = 0;
  uint32_t video_height = 0;
  bool has_audio = false;
  bool has_video = false;
  bool buffering = false;
  bool muted = false;
  bool loop = false;
  double volume = 1.0;
  double playback_rate = 1.0;
  wy_status last_error = WY_OK;
  std::string title;
  std::string error;

  bool pending_loading = false;
  uint64_t loading_remaining_ms = 0;

  std::vector<uint8_t> frame;
  uint64_t frame_sequence = 0;
  bool frame_pending = false;
};

TestPlayer* PlayerFrom(wy_media_core_player handle) {
  return reinterpret_cast<TestPlayer*>(static_cast<uintptr_t>(handle));
}

wy_media_core_player HandleFrom(TestPlayer* player) {
  return static_cast<wy_media_core_player>(reinterpret_cast<uintptr_t>(player));
}

void GenerateFrame(TestPlayer& player) {
  if (!player.has_video) {
    player.frame_pending = false;
    return;
  }
  player.frame.resize(static_cast<size_t>(kFrameWidth) * kFrameHeight * 4u);
  const bool odd = (player.frame_sequence % 2u) != 0;
  const uint8_t r = odd ? 60 : 200;
  const uint8_t g = odd ? 170 : 70;
  const uint8_t b = odd ? 200 : 60;
  uint8_t* pixels = player.frame.data();
  for (uint32_t index = 0; index < kFrameWidth * kFrameHeight; ++index) {
    pixels[index * 4u + 0u] = r;
    pixels[index * 4u + 1u] = g;
    pixels[index * 4u + 2u] = b;
    pixels[index * 4u + 3u] = 255;
  }
  player.frame_pending = true;
}

wy_status WY_CALL PlayerCreate(wy_media_core_player* out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  auto* player = new (std::nothrow) TestPlayer();
  if (player == nullptr) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  *out = HandleFrom(player);
  return WY_OK;
}

void WY_CALL PlayerDestroy(wy_media_core_player handle) { delete PlayerFrom(handle); }

wy_status WY_CALL SetSource(wy_media_core_player handle, const char* utf8, uint32_t len,
                            uint32_t flags) {
  (void)flags;
  TestPlayer* player = PlayerFrom(handle);
  if (player == nullptr || utf8 == nullptr || len == 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  std::string source(utf8, len);
  player->source = source;
  player->position_ms = 0;
  player->duration_ms = 0;
  player->video_width = 0;
  player->video_height = 0;
  player->has_audio = false;
  player->has_video = false;
  player->buffering = false;
  player->last_error = WY_OK;
  player->title.clear();
  player->error.clear();
  player->pending_loading = false;
  player->loading_remaining_ms = 0;
  player->frame_sequence = 0;
  player->frame_pending = false;
  player->frame.clear();

  if (source.find("error") != std::string::npos) {
    player->state = WY_MEDIA_CORE_STATE_ERROR;
    player->last_error = WY_ERR_IO;
    player->error = "test decode error";
    player->title = "Test Error";
    return WY_OK;
  }
  if (source.find("slow") != std::string::npos) {
    player->state = WY_MEDIA_CORE_STATE_LOADING;
    player->pending_loading = true;
    player->loading_remaining_ms = 300;
    player->buffering = true;
    player->duration_ms = 3000;
    player->title = "Slow Clip";
    player->has_audio = true;
    player->has_video = true;
    player->video_width = kFrameWidth;
    player->video_height = kFrameHeight;
    return WY_OK;
  }
  if (source.find("audio") != std::string::npos) {
    player->state = WY_MEDIA_CORE_STATE_PAUSED;
    player->duration_ms = 3000;
    player->title = "Test Audio";
    player->has_audio = true;
    player->has_video = false;
    return WY_OK;
  }
  player->state = WY_MEDIA_CORE_STATE_PAUSED;
  player->duration_ms = 4000;
  player->title = "Test Clip";
  player->has_audio = true;
  player->has_video = true;
  player->video_width = kFrameWidth;
  player->video_height = kFrameHeight;
  GenerateFrame(*player);
  return WY_OK;
}

wy_status WY_CALL Play(wy_media_core_player handle) {
  TestPlayer* player = PlayerFrom(handle);
  if (player == nullptr || player->source.empty()) {
    return WY_ERR_INVALID_STATE;
  }
  if (player->state == WY_MEDIA_CORE_STATE_ERROR) {
    return WY_ERR_INVALID_STATE;
  }
  if (player->state == WY_MEDIA_CORE_STATE_ENDED) {
    player->position_ms = 0;
  }
  if (player->state == WY_MEDIA_CORE_STATE_LOADING) {
    return WY_OK;
  }
  player->state = WY_MEDIA_CORE_STATE_PLAYING;
  return WY_OK;
}

wy_status WY_CALL Pause(wy_media_core_player handle) {
  TestPlayer* player = PlayerFrom(handle);
  if (player == nullptr || player->source.empty()) {
    return WY_ERR_INVALID_STATE;
  }
  if (player->state == WY_MEDIA_CORE_STATE_PLAYING) {
    player->state = WY_MEDIA_CORE_STATE_PAUSED;
  }
  return WY_OK;
}

wy_status WY_CALL Stop(wy_media_core_player handle) {
  TestPlayer* player = PlayerFrom(handle);
  if (player == nullptr || player->source.empty()) {
    return WY_ERR_INVALID_STATE;
  }
  player->state = WY_MEDIA_CORE_STATE_STOPPED;
  player->position_ms = 0;
  player->frame_pending = false;
  return WY_OK;
}

wy_status WY_CALL Seek(wy_media_core_player handle, int64_t position_ms) {
  TestPlayer* player = PlayerFrom(handle);
  if (player == nullptr || player->source.empty()) {
    return WY_ERR_INVALID_STATE;
  }
  if (player->state == WY_MEDIA_CORE_STATE_ERROR) {
    return WY_ERR_INVALID_STATE;
  }
  if (position_ms < 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  int64_t clamped = std::min(position_ms, player->duration_ms);
  if (clamped < 0) {
    clamped = 0;
  }
  player->position_ms = clamped;
  if (player->state == WY_MEDIA_CORE_STATE_ENDED || player->state == WY_MEDIA_CORE_STATE_STOPPED) {
    player->state = WY_MEDIA_CORE_STATE_PAUSED;
  }
  if (player->has_video) {
    ++player->frame_sequence;
    GenerateFrame(*player);
  }
  return WY_OK;
}

wy_status WY_CALL SetVolume(wy_media_core_player handle, double volume) {
  TestPlayer* player = PlayerFrom(handle);
  if (player == nullptr || !std::isfinite(volume) || volume < 0.0 || volume > 1.0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  player->volume = volume;
  return WY_OK;
}

wy_status WY_CALL SetMuted(wy_media_core_player handle, uint32_t muted) {
  TestPlayer* player = PlayerFrom(handle);
  if (player == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  player->muted = muted != 0;
  return WY_OK;
}

wy_status WY_CALL SetLoop(wy_media_core_player handle, uint32_t loop) {
  TestPlayer* player = PlayerFrom(handle);
  if (player == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  player->loop = loop != 0;
  return WY_OK;
}

wy_status WY_CALL SetRate(wy_media_core_player handle, double rate) {
  TestPlayer* player = PlayerFrom(handle);
  if (player == nullptr || !std::isfinite(rate) || rate < 0.25 || rate > 4.0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  player->playback_rate = rate;
  return WY_OK;
}

wy_status WY_CALL Poll(wy_media_core_player handle, wy_media_core_info* out) {
  TestPlayer* player = PlayerFrom(handle);
  if (player == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (out->struct_size < WY_MEDIA_CORE_INFO_MIN_SIZE) {
    return WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  wy_media_core_info info = {};
  info.struct_size = WY_MEDIA_CORE_INFO_MIN_SIZE;
  info.state = static_cast<uint32_t>(player->state);
  info.position_ms = player->position_ms;
  info.duration_ms = player->duration_ms;
  info.video_width = player->video_width;
  info.video_height = player->video_height;
  info.has_audio = player->has_audio ? 1u : 0u;
  info.has_video = player->has_video ? 1u : 0u;
  info.buffering = player->buffering ? 1u : 0u;
  info.muted = player->muted ? 1u : 0u;
  info.loop = player->loop ? 1u : 0u;
  info.volume = player->volume;
  info.playback_rate = player->playback_rate;
  info.last_error = player->last_error;
  info.title = player->title.c_str();
  info.title_len = static_cast<uint32_t>(player->title.size());
  info.error = player->error.c_str();
  info.error_len = static_cast<uint32_t>(player->error.size());
  const uint32_t caller_size = out->struct_size;
  const uint32_t written = std::min<uint32_t>(caller_size, static_cast<uint32_t>(sizeof(info)));
  std::memcpy(out, &info, written);
  out->struct_size = written;
  return WY_OK;
}

wy_status WY_CALL PollFrame(wy_media_core_player handle, wy_media_core_frame* out) {
  TestPlayer* player = PlayerFrom(handle);
  if (player == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (out->struct_size < WY_MEDIA_CORE_FRAME_MIN_SIZE) {
    return WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  wy_media_core_frame frame = {};
  frame.struct_size = WY_MEDIA_CORE_FRAME_MIN_SIZE;
  if (player->frame_pending && player->has_video && player->state != WY_MEDIA_CORE_STATE_ERROR) {
    frame.format = WY_MEDIA_CORE_FRAME_FORMAT_RGBA8;
    frame.pixels = player->frame.data();
    frame.width = kFrameWidth;
    frame.height = kFrameHeight;
    frame.stride = kFrameWidth * 4u;
    frame.timestamp_ms = static_cast<uint64_t>(std::max<int64_t>(0, player->position_ms));
    frame.sequence = player->frame_sequence;
    player->frame_pending = false;
  }
  const uint32_t caller_size = out->struct_size;
  const uint32_t written = std::min<uint32_t>(caller_size, static_cast<uint32_t>(sizeof(frame)));
  std::memcpy(out, &frame, written);
  out->struct_size = written;
  return WY_OK;
}

void WY_CALL Tick(wy_media_core_player handle, uint64_t dt_ms) {
  TestPlayer* player = PlayerFrom(handle);
  if (player == nullptr) {
    return;
  }
  if (player->state == WY_MEDIA_CORE_STATE_LOADING && player->pending_loading) {
    if (dt_ms >= player->loading_remaining_ms) {
      player->loading_remaining_ms = 0;
      player->pending_loading = false;
      player->state = WY_MEDIA_CORE_STATE_PAUSED;
      player->buffering = false;
      GenerateFrame(*player);
    } else {
      player->loading_remaining_ms -= dt_ms;
      player->buffering = true;
    }
    return;
  }
  if (player->state != WY_MEDIA_CORE_STATE_PLAYING) {
    return;
  }
  const int64_t advance =
      static_cast<int64_t>(std::llround(static_cast<double>(dt_ms) * player->playback_rate));
  player->position_ms += std::max<int64_t>(0, advance);
  if (player->duration_ms > 0 && player->position_ms >= player->duration_ms) {
    if (player->loop) {
      player->position_ms %= player->duration_ms;
    } else {
      player->position_ms = player->duration_ms;
      player->state = WY_MEDIA_CORE_STATE_ENDED;
    }
  }
  ++player->frame_sequence;
  if (player->has_video) {
    GenerateFrame(*player);
  }
}

const wy_media_core_api* WY_CALL GetApi(uint32_t requested_abi_version) {
#if defined(WY_MEDIA_TEST_BAD_ABI)
  (void)requested_abi_version;
#else
  if (requested_abi_version != WY_MEDIA_CORE_ABI_VERSION) {
    return nullptr;
  }
#endif
  static const wy_media_core_api api = []() {
    wy_media_core_api table = {};
    table.struct_size = WY_MEDIA_CORE_API_MIN_SIZE;
#if defined(WY_MEDIA_TEST_BAD_ABI)
    table.abi_version = WY_MEDIA_CORE_ABI_VERSION + 1u;
#else
    table.abi_version = WY_MEDIA_CORE_ABI_VERSION;
#endif
    table.abi_minor = 0;
    table.flags = 0;
    table.name = "wenyi-media-test-core";
    table.player_create = &PlayerCreate;
    table.player_destroy = &PlayerDestroy;
    table.set_source = &SetSource;
    table.play = &Play;
    table.pause = &Pause;
    table.stop = &Stop;
    table.seek = &Seek;
    table.set_volume = &SetVolume;
    table.set_muted = &SetMuted;
    table.set_loop = &SetLoop;
    table.set_rate = &SetRate;
    table.poll = &Poll;
    table.poll_frame = &PollFrame;
    table.tick = &Tick;
    return table;
  }();
  return &api;
}

}  // namespace

extern "C" WY_MEDIA_CORE_API const wy_media_core_api* WY_CALL
wy_media_core_get_api(uint32_t requested_abi_version) {
  return GetApi(requested_abi_version);
}
