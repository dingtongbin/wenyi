// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
/*
 * wenyi optional external media-core plugin ABI (separately versioned).
 *
 * This header is NOT linked into libwenyi and is not part of the 201-symbol
 * application ABI. A MediaView component (type 29) loads an external shared
 * library at runtime through WENYI_MEDIA_CORE or safe platform default
 * discovery. The external core owns codecs, demuxing, audio output and any
 * worker threads; wenyi core contains no media codec, device or platform
 * dependency and never links this ABI statically.
 *
 * Plugin contract:
 * - An external shared library exports one C entry point named
 *   `wy_media_core_get_api` with the signature below.
 * - The entry point receives requested_abi_version == WY_MEDIA_CORE_ABI_VERSION
 *   and returns a pointer to a static function table, or NULL when the ABI
 *   version is unsupported. The loader also validates the returned table's
 *   struct_size, abi_version and required function pointers.
 * - The table and its `name` string remain valid for the process lifetime.
 * - All calls occur on the MediaView owner thread. No callback or thread
 *   may call back into wenyi.
 * - Strings and frame pixel buffers are borrowed from the player; their
 *   lifetime ends at the next call that mutates that player, the next
 *   poll_frame/tick/destroy call for frames, or player destruction. Callers
 *   that retain data must copy it before the next call.
 * - Status codes use the wenyi error space: WY_OK on success, negative
 *   WY_ERR_* values on failure. Audio output is handled inside the core.
 *
 * No FFmpeg, SDL, GPU, Vulkan, D3D12, Metal or platform-native type appears
 * in this header. The test fixture in media/tests is test-only and is not
 * linked into libwenyi.
 */
#pragma once

#include <stdint.h>

#include "wenyi/wenyi.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Plugin ABI version carried by the exported function table. */
#define WY_MEDIA_CORE_ABI_VERSION 1u

#if defined(_WIN32) || defined(__CYGWIN__)
#if defined(WY_MEDIA_CORE_IMPLEMENTATION)
#define WY_MEDIA_CORE_API __declspec(dllexport)
#else
#define WY_MEDIA_CORE_API
#endif
#elif defined(__GNUC__) || defined(__clang__)
#if defined(WY_MEDIA_CORE_IMPLEMENTATION)
#define WY_MEDIA_CORE_API __attribute__((visibility("default")))
#else
#define WY_MEDIA_CORE_API
#endif
#else
#define WY_MEDIA_CORE_API
#endif

/* Opaque player handle owned by the external core. 0 is invalid. */
typedef uint64_t wy_media_core_player;

/* Playback state reported by the core (values match MediaView state values). */
typedef enum wy_media_core_state {
  WY_MEDIA_CORE_STATE_IDLE = 0,
  WY_MEDIA_CORE_STATE_LOADING = 1,
  WY_MEDIA_CORE_STATE_PLAYING = 2,
  WY_MEDIA_CORE_STATE_PAUSED = 3,
  WY_MEDIA_CORE_STATE_STOPPED = 4,
  WY_MEDIA_CORE_STATE_ENDED = 5,
  WY_MEDIA_CORE_STATE_ERROR = 6
} wy_media_core_state;

enum { WY_MEDIA_CORE_SOURCE_FLAG_NONE = 0, WY_MEDIA_CORE_SOURCE_FLAG_AUDIO_ONLY = 1u << 0 };

enum { WY_MEDIA_CORE_FRAME_FORMAT_RGBA8 = 1 };

/* One player status snapshot. title/error are borrowed player strings valid
 * until the next mutating call or player destruction. */
typedef struct wy_media_core_info {
  uint32_t struct_size;
  uint32_t state; /* wy_media_core_state */
  int64_t position_ms;
  int64_t duration_ms;
  uint32_t video_width;
  uint32_t video_height;
  uint32_t has_audio;
  uint32_t has_video;
  uint32_t buffering;
  uint32_t muted;
  uint32_t loop;
  uint32_t reserved0;
  double volume;
  double playback_rate;
  wy_status last_error;
  /* Borrowed UTF-8 strings: valid until the next mutating call or player
   * destruction. data is NULL only when len == 0. */
  const char* title;
  uint32_t title_len;
  uint32_t reserved1;
  const char* error;
  uint32_t error_len;
  uint32_t reserved2;
  uint64_t reserved[4];
} wy_media_core_info;

#define WY_MEDIA_CORE_INFO_MIN_SIZE ((uint32_t)sizeof(wy_media_core_info))

/* One decoded RGBA8 frame. pixels is borrowed from the core and remains valid
 * only until the next poll_frame, tick or player_destroy call for the player.
 * pixels == NULL means no new frame is available. stride is the byte distance
 * between rows and must be >= width * 4. */
typedef struct wy_media_core_frame {
  uint32_t struct_size;
  uint32_t format; /* WY_MEDIA_CORE_FRAME_FORMAT_RGBA8 */
  const uint8_t* pixels;
  uint32_t width;
  uint32_t height;
  uint32_t stride;
  uint32_t flags;
  uint64_t timestamp_ms;
  uint64_t sequence;
  uint64_t reserved[4];
} wy_media_core_frame;

#define WY_MEDIA_CORE_FRAME_MIN_SIZE ((uint32_t)sizeof(wy_media_core_frame))

/* Versioned function table returned by wy_media_core_get_api. */
typedef struct wy_media_core_api {
  uint32_t struct_size;
  uint32_t abi_version; /* must equal WY_MEDIA_CORE_ABI_VERSION */
  uint32_t abi_minor;
  uint32_t flags;
  const char* name; /* static backend name */
  wy_status(WY_CALL* player_create)(wy_media_core_player* out);
  void(WY_CALL* player_destroy)(wy_media_core_player player);
  wy_status(WY_CALL* set_source)(wy_media_core_player player, const char* utf8, uint32_t len,
                                 uint32_t flags);
  wy_status(WY_CALL* play)(wy_media_core_player player);
  wy_status(WY_CALL* pause)(wy_media_core_player player);
  wy_status(WY_CALL* stop)(wy_media_core_player player);
  wy_status(WY_CALL* seek)(wy_media_core_player player, int64_t position_ms);
  wy_status(WY_CALL* set_volume)(wy_media_core_player player, double volume);
  wy_status(WY_CALL* set_muted)(wy_media_core_player player, uint32_t muted);
  wy_status(WY_CALL* set_loop)(wy_media_core_player player, uint32_t loop);
  wy_status(WY_CALL* set_rate)(wy_media_core_player player, double rate);
  wy_status(WY_CALL* poll)(wy_media_core_player player, wy_media_core_info* out);
  wy_status(WY_CALL* poll_frame)(wy_media_core_player player, wy_media_core_frame* out);
  /* Optional deterministic/headless time step in milliseconds. Linked wenyi
   * playback ticks pass the component frame delta here before polling; a core
   * with its own clock or audio thread may implement this as a no-op or NULL. */
  void(WY_CALL* tick)(wy_media_core_player player, uint64_t dt_ms);
  uint64_t reserved[4];
} wy_media_core_api;

#define WY_MEDIA_CORE_API_MIN_SIZE ((uint32_t)sizeof(wy_media_core_api))

/* Exported by the external media core library. */
typedef const wy_media_core_api*(WY_CALL* wy_media_core_get_api_fn)(uint32_t requested_abi_version);
WY_MEDIA_CORE_API const wy_media_core_api* WY_CALL
wy_media_core_get_api(uint32_t requested_abi_version);

#ifdef __cplusplus
} /* extern "C" */
#endif
