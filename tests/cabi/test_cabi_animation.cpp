// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Dedicated ANIM-001 2D component animation conformance target.
// Covers the seven exported animation calls, copied timeline keys, frame
// advance through context/window frames, delay/iteration/direction/fill,
// easing and color/numeric interpolation, reduced-motion end state,
// target-destroy invalidation and WY_COMPONENT_EVENT_ANIMATION_COMPLETED.
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <thread>
#include <vector>

#include "core/component_runtime.h"
#include "core/internal.h"
#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace {

wy_context* MakeContext(int width = 320, int height = 240) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = width;
  config.height = height;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  return wy_context_create(&config);
}

wy_component CreateType(wy_context* ctx, uint32_t type, wy_component parent) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = type;
  desc.parent = parent;
  wy_component component = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
  return component;
}

wy_animation_key MakeF64Key(uint32_t prop, double time, double value,
                            uint32_t easing = WY_EASING_LINEAR) {
  wy_animation_key key = wy_animation_key_zero();
  key.prop = prop;
  key.time = time;
  key.easing = easing;
  key.value = wy_value_f64(value);
  return key;
}

wy_animation_key MakeColorKey(uint32_t prop, double time, wy_color color) {
  wy_animation_key key = wy_animation_key_zero();
  key.prop = prop;
  key.time = time;
  key.easing = WY_EASING_LINEAR;
  key.value = wy_value_color(color);
  return key;
}

wy_animation_desc MakeDesc(wy_component target, const wy_animation_key* keys, uint32_t count,
                           uint32_t duration_ms) {
  wy_animation_desc desc = wy_animation_desc_zero();
  desc.target = target;
  desc.keys = keys;
  desc.key_count = count;
  desc.duration_ms = duration_ms;
  return desc;
}

wy_status GetInfo(wy_context* ctx, wy_animation animation, wy_animation_info* info) {
  *info = {};
  info->struct_size = WY_ANIMATION_INFO_MIN_SIZE;
  return wy_animation_get_info(ctx, animation, info);
}

double ReadF64(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.kind, WY_VALUE_F64);
  return value.f64;
}

struct CompletionCapture {
  int total = 0;
  uint32_t event_id = 0;
  uint32_t event_class = 0;
  uint32_t phase = 0;
  uint32_t flags = 0;
  wy_value payload = {};
  wy_component target = 0;
  wy_component current_target = 0;
  int info_status = 0;
  wy_context* ctx = nullptr;
  wy_animation animation = 0;
  wy_status destroy_status = WY_OK;
  bool probe_reentrant = false;
  int create_status = 0;
  wy_animation create_out = 0;
};

int32_t WY_CALL CaptureCompletion(void* user, const wy_component_event* event) {
  auto* capture = static_cast<CompletionCapture*>(user);
  if (capture == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  ++capture->total;
  capture->event_id = event->event_id;
  capture->event_class = event->event_class;
  capture->phase = event->phase;
  capture->flags = event->flags;
  capture->payload = event->payload;
  capture->target = event->target;
  capture->current_target = event->current_target;
  if (capture->probe_reentrant && capture->ctx != nullptr) {
    wy_animation_info info = {};
    info.struct_size = WY_ANIMATION_INFO_MIN_SIZE;
    capture->info_status = wy_animation_get_info(capture->ctx, capture->animation, &info);
    capture->destroy_status = wy_animation_destroy(capture->ctx, capture->animation);
    wy_animation_key key = MakeF64Key(WY_PROP_OPACITY, 0.0, 1.0);
    wy_animation_desc desc = MakeDesc(capture->target, &key, 1, 1);
    capture->create_status = wy_animation_create(capture->ctx, &desc, &capture->create_out);
  }
  return WY_EVENT_CONTINUE;
}

struct PresenceQueryCapture {
  wy_presence_state state = {};
  bool captured = false;
};

int32_t WY_CALL CapturePresenceQuery(void* user, const wy_query_item* item) {
  auto* capture = static_cast<PresenceQueryCapture*>(user);
  if (capture == nullptr || item == nullptr || item->data == nullptr ||
      item->data_size < sizeof(wy_presence_state)) {
    return WY_QUERY_STOP;
  }
  capture->state = *static_cast<const wy_presence_state*>(item->data);
  capture->captured = true;
  return WY_QUERY_STOP;
}

struct PresenceEventLog {
  struct Entry {
    uint32_t event_id = 0;
    int64_t payload = 0;
  };
  Entry entries[64] = {};
  int count = 0;
};

int32_t WY_CALL RecordPresenceEvents(void* user, const wy_component_event* event) {
  auto* log = static_cast<PresenceEventLog*>(user);
  if (log == nullptr || event == nullptr) {
    return WY_EVENT_CONTINUE;
  }
  if (event->event_id != WY_EVENT_PRESENCE_PHASE_CHANGED &&
      event->event_id != WY_EVENT_PRESENCE_ENTER_COMPLETED &&
      event->event_id != WY_EVENT_PRESENCE_EXIT_COMPLETED) {
    return WY_EVENT_CONTINUE;
  }
  if (log->count < 64) {
    log->entries[log->count].event_id = event->event_id;
    log->entries[log->count].payload = event->payload.i64;
  }
  ++log->count;
  return WY_EVENT_CONTINUE;
}

struct ActivationCounter {
  int count = 0;
};

int32_t WY_CALL CountActivationEvent(void* user, const wy_component_event* event) {
  auto* counter = static_cast<ActivationCounter*>(user);
  if (counter != nullptr && event != nullptr && event->event_id == WY_EVENT_ACTIVATED) {
    ++counter->count;
  }
  return WY_EVENT_CONTINUE;
}

struct PresenceReenterProbe {
  wy_context* ctx = nullptr;
  wy_component component = 0;
  int phase_events = 0;
  int enter_completed = 0;
  int exit_completed = 0;
  bool hide_on_visible = false;
  bool destroy_on_entering = false;
  bool nested_frame_on_hidden = false;
  int nested_frame_calls = 0;
  wy_status nested_frame_status = WY_OK;
  wy_status destroy_status = WY_OK;
};

int32_t WY_CALL ReenterPresenceEvent(void* user, const wy_component_event* event) {
  auto* probe = static_cast<PresenceReenterProbe*>(user);
  if (probe == nullptr || event == nullptr) {
    return WY_EVENT_CONTINUE;
  }
  if (event->event_id == WY_EVENT_PRESENCE_PHASE_CHANGED) {
    ++probe->phase_events;
    if (probe->destroy_on_entering && event->payload.i64 == WY_PRESENCE_PHASE_ENTERING) {
      probe->destroy_on_entering = false;
      probe->destroy_status = wy_component_destroy(probe->ctx, probe->component);
    } else if (probe->hide_on_visible && event->payload.i64 == WY_PRESENCE_PHASE_VISIBLE) {
      probe->hide_on_visible = false;
      wy_component_invoke(probe->ctx, probe->component, WY_ACTION_PRESENCE_HIDE, nullptr, 0,
                          nullptr);
    } else if (probe->nested_frame_on_hidden && event->payload.i64 == WY_PRESENCE_PHASE_HIDDEN) {
      probe->nested_frame_on_hidden = false;
      ++probe->nested_frame_calls;
      probe->nested_frame_status = wy_context_frame(probe->ctx, 0.05);
    }
  } else if (event->event_id == WY_EVENT_PRESENCE_ENTER_COMPLETED) {
    ++probe->enter_completed;
  } else if (event->event_id == WY_EVENT_PRESENCE_EXIT_COMPLETED) {
    ++probe->exit_completed;
  }
  return WY_EVENT_CONTINUE;
}

void TestCreateAndValidation() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component text = CreateType(ctx, WY_TYPE_TEXT, root);
  const wy_component row = CreateType(ctx, WY_TYPE_ROW, root);
  wy_animation_key keys[2] = {MakeF64Key(WY_PROP_OPACITY, 0.0, 1.0),
                              MakeF64Key(WY_PROP_OPACITY, 1.0, 0.5)};
  wy_animation_desc desc = MakeDesc(text, keys, 2, 100);
  wy_animation animation = 0;

  WY_TEST_CHECK_EQ(wy_animation_create(nullptr, &desc, &animation), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, nullptr, &animation), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, nullptr), WY_ERR_INVALID_ARGUMENT);

  wy_animation_desc bad = desc;
  bad.struct_size = WY_ANIMATION_DESC_MIN_SIZE - 1;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &bad, &animation), WY_ERR_ABI_STRUCT_TOO_SMALL);
  bad = desc;
  bad.reserved0 = 1;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &bad, &animation), WY_ERR_INVALID_ARGUMENT);
  bad = desc;
  bad.flags = 1;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &bad, &animation), WY_ERR_INVALID_ARGUMENT);
  bad = desc;
  bad.key_count = 0;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &bad, &animation), WY_ERR_INVALID_ARGUMENT);
  bad = desc;
  bad.keys = nullptr;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &bad, &animation), WY_ERR_INVALID_ARGUMENT);
  bad = desc;
  bad.duration_ms = 0;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &bad, &animation), WY_ERR_INVALID_ARGUMENT);
  bad = desc;
  bad.direction = WY_ANIMATION_DIRECTION_ALTERNATE_REVERSE + 1;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &bad, &animation), WY_ERR_INVALID_ARGUMENT);
  bad = desc;
  bad.fill_mode = WY_ANIMATION_FILL_BOTH + 1;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &bad, &animation), WY_ERR_INVALID_ARGUMENT);

  wy_animation_key bad_key = keys[0];
  bad_key.struct_size = WY_ANIMATION_KEY_MIN_SIZE - 1;
  wy_animation_key pair[2] = {bad_key, keys[1]};
  desc = MakeDesc(text, pair, 2, 100);
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_ERR_ABI_STRUCT_TOO_SMALL);
  bad_key = keys[0];
  bad_key.reserved[0] = 1;
  pair[0] = bad_key;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_ERR_INVALID_ARGUMENT);
  bad_key = keys[0];
  bad_key.flags = 1;
  pair[0] = bad_key;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_ERR_INVALID_ARGUMENT);
  bad_key = keys[0];
  bad_key.time = -0.1;
  pair[0] = bad_key;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_ERR_INVALID_ARGUMENT);
  bad_key = keys[0];
  bad_key.time = 1.1;
  pair[0] = bad_key;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_ERR_INVALID_ARGUMENT);
  bad_key = keys[0];
  bad_key.time = NAN;
  pair[0] = bad_key;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_ERR_INVALID_ARGUMENT);
  bad_key = keys[0];
  bad_key.easing = WY_EASING_STEP + 1;
  pair[0] = bad_key;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_ERR_INVALID_ARGUMENT);

  desc = MakeDesc(0, keys, 2, 100);
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_ERR_INVALID_HANDLE);
  desc = MakeDesc(row, keys, 2, 100);
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);
  wy_animation_key wrong_kind[2] = {MakeF64Key(WY_PROP_OPACITY, 0.0, 1.0),
                                    MakeF64Key(WY_PROP_OPACITY, 1.0, 0.5)};
  wrong_kind[0].prop = WY_PROP_LABEL;
  desc = MakeDesc(row, wrong_kind, 2, 100);
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_ERR_NOT_FOUND);
  wy_animation_key gap_keys[2] = {MakeF64Key(WY_PROP_GAP, 0.0, 0.0),
                                  MakeF64Key(WY_PROP_GAP, 1.0, 10.0)};
  desc = MakeDesc(row, gap_keys, 2, 100);
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_ERR_READ_ONLY);
  wy_animation_key string_value[2] = {MakeF64Key(WY_PROP_OPACITY, 0.0, 1.0),
                                      MakeF64Key(WY_PROP_OPACITY, 1.0, 0.5)};
  string_value[1].value = wy_value_str("bad", 3);
  desc = MakeDesc(text, string_value, 2, 100);
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_ERR_INVALID_ARGUMENT);

  /* Keys are copied at create time; later caller mutation has no effect. */
  desc = MakeDesc(text, keys, 2, 100);
  desc.fill_mode = WY_ANIMATION_FILL_FORWARDS;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  keys[1].value = wy_value_f64(0.0);
  WY_TEST_CHECK(animation != 0);
  wy_animation_info info = {};
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_IDLE));
  WY_TEST_CHECK_EQ(info.current_time_ms, 0u);
  WY_TEST_CHECK_EQ(info.duration_ms, 100u);
  WY_TEST_CHECK_EQ(info.iteration, 0u);
  WY_TEST_CHECK_EQ(info.flags, 0u);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK(wy_context_frame(ctx, 0.2) == WY_OK);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.5) < 1e-9);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_animation_pause(ctx, animation), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_animation_stop(ctx, animation), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_animation_seek(ctx, animation, 10), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, 0), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, 0), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_animation_pause(ctx, 0), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_animation_stop(ctx, 0), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_animation_seek(ctx, 0, 0), WY_ERR_INVALID_ARGUMENT);
  info.struct_size = WY_ANIMATION_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_animation_get_info(ctx, 0, &info), WY_ERR_INVALID_HANDLE);
  info.struct_size = WY_ANIMATION_INFO_MIN_SIZE - 1;
  WY_TEST_CHECK_EQ(wy_animation_get_info(ctx, 0, &info), WY_ERR_ABI_STRUCT_TOO_SMALL);
  WY_TEST_CHECK_EQ(wy_animation_get_info(ctx, 0, nullptr), WY_ERR_INVALID_ARGUMENT);
  wy_context_destroy(ctx);
}

void TestPlayPauseStopSeekAndEvents() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component text = CreateType(ctx, WY_TYPE_TEXT, root);
  CompletionCapture capture;
  capture.ctx = ctx;
  wy_subscription subscription = 0;
  WY_TEST_CHECK_EQ(
      wy_component_on_animation_completed(ctx, text, CaptureCompletion, &capture, &subscription),
      WY_OK);

  wy_animation_key keys[2] = {MakeF64Key(WY_PROP_OPACITY, 0.0, 1.0),
                              MakeF64Key(WY_PROP_OPACITY, 1.0, 0.25)};
  wy_animation_desc desc = MakeDesc(text, keys, 2, 100);
  desc.fill_mode = WY_ANIMATION_FILL_FORWARDS;
  wy_animation animation = 0;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  wy_animation_info info = {};

  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_PLAYING));
  WY_TEST_CHECK_EQ(wy_animation_pause(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_PAUSED));
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.current_time_ms, 0u);
  WY_TEST_CHECK_EQ(capture.total, 0);

  /* Resume keeps the elapsed time; pause does not reset it. */
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.04), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.current_time_ms, 40u);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.7) < 1e-6);
  WY_TEST_CHECK_EQ(wy_animation_pause(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.50), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.current_time_ms, 40u);
  WY_TEST_CHECK_EQ(capture.total, 0);

  capture.animation = animation;
  capture.target = text;
  capture.probe_reentrant = true;
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.20), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_COMPLETED));
  WY_TEST_CHECK_EQ(info.current_time_ms, 100u);
  WY_TEST_CHECK_EQ(info.iteration, 0u);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.25) < 1e-9);
  WY_TEST_CHECK_EQ(capture.total, 1);
  WY_TEST_CHECK_EQ(capture.event_id, static_cast<uint32_t>(WY_COMPONENT_EVENT_ANIMATION_COMPLETED));
  WY_TEST_CHECK_EQ(capture.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_LIFECYCLE));
  WY_TEST_CHECK_EQ(capture.phase, 1u);
  WY_TEST_CHECK_EQ(capture.flags & WY_COMPONENT_EVENT_FLAG_RAW_INPUT, 0u);
  WY_TEST_CHECK_EQ(capture.payload.kind, WY_VALUE_U64);
  WY_TEST_CHECK_EQ(capture.payload.u64, animation);
  WY_TEST_CHECK_EQ(capture.target, text);
  WY_TEST_CHECK_EQ(capture.current_target, text);
  WY_TEST_CHECK_EQ(capture.info_status, WY_OK);
  WY_TEST_CHECK_EQ(capture.destroy_status, WY_ERR_REENTRANT);
  WY_TEST_CHECK_EQ(capture.create_status, WY_ERR_REENTRANT);
  WY_TEST_CHECK_EQ(capture.create_out, 0u);
  capture.probe_reentrant = false;
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.20), WY_OK);
  WY_TEST_CHECK_EQ(capture.total, 1);

  /* Stop resets to the start value and returns to STOPPED; seek clamps. */
  WY_TEST_CHECK_EQ(wy_animation_stop(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_STOPPED));
  WY_TEST_CHECK_EQ(info.current_time_ms, 0u);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 1.0) < 1e-9);
  WY_TEST_CHECK_EQ(wy_animation_seek(ctx, animation, 25), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_PAUSED));
  WY_TEST_CHECK_EQ(info.current_time_ms, 25u);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.8125) < 1e-6);
  WY_TEST_CHECK_EQ(wy_animation_seek(ctx, animation, 5000), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.current_time_ms, 100u);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.25) < 1e-9);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_seek(ctx, animation, 50), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_PLAYING));
  WY_TEST_CHECK_EQ(info.current_time_ms, 50u);
  WY_TEST_CHECK(wy_context_frame(ctx, 0.02) == WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.current_time_ms, 70u);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, subscription), WY_OK);
  wy_context_destroy(ctx);
}

void TestDelayIterationAndDirection() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component text = CreateType(ctx, WY_TYPE_TEXT, root);
  wy_animation_key keys[2] = {MakeF64Key(WY_PROP_OPACITY, 0.0, 1.0),
                              MakeF64Key(WY_PROP_OPACITY, 1.0, 0.0)};
  wy_animation_desc desc = MakeDesc(text, keys, 2, 100);
  desc.delay_ms = 50;
  desc.fill_mode = WY_ANIMATION_FILL_BOTH;
  wy_animation animation = 0;
  wy_animation_info info = {};
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.02), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_PLAYING));
  WY_TEST_CHECK_EQ(info.current_time_ms, 0u);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 1.0) < 1e-9);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.current_time_ms, 20u);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.8) < 1e-6);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.10), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_COMPLETED));
  WY_TEST_CHECK_EQ(info.current_time_ms, 100u);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.0) < 1e-9);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);

  /* Two normal iterations complete at total duration and report iteration 1. */
  desc = MakeDesc(text, keys, 2, 50);
  desc.iteration_count = 2;
  desc.fill_mode = WY_ANIMATION_FILL_FORWARDS;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.06), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_PLAYING));
  WY_TEST_CHECK_EQ(info.iteration, 1u);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.8) < 1e-6);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_COMPLETED));
  WY_TEST_CHECK_EQ(info.iteration, 1u);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.0) < 1e-9);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);

  /* Alternate direction reverses the second iteration and ends on its start. */
  desc = MakeDesc(text, keys, 2, 100);
  desc.iteration_count = 2;
  desc.direction = WY_ANIMATION_DIRECTION_ALTERNATE;
  desc.fill_mode = WY_ANIMATION_FILL_FORWARDS;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.15), WY_OK);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.5) < 1e-6);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_COMPLETED));
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 1.0) < 1e-9);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);

  /* Reverse direction maps a mid key back toward the first key. */
  desc = MakeDesc(text, keys, 2, 100);
  desc.direction = WY_ANIMATION_DIRECTION_REVERSE;
  desc.fill_mode = WY_ANIMATION_FILL_FORWARDS;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.025), WY_OK);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.25) < 1e-6);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.075), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_COMPLETED));
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 1.0) < 1e-9);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);
  wy_context_destroy(ctx);
}

void TestInterpolationKindsAndEasing() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component text = CreateType(ctx, WY_TYPE_TEXT, root);
  wy_animation_key color_keys[2] = {
      MakeColorKey(WY_PROP_TEXT_COLOR, 0.0, wy_color{0, 0, 0, 255}),
      MakeColorKey(WY_PROP_TEXT_COLOR, 1.0, wy_color{200, 100, 50, 255})};
  wy_animation_desc desc = MakeDesc(text, color_keys, 2, 100);
  desc.fill_mode = WY_ANIMATION_FILL_FORWARDS;
  wy_animation animation = 0;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  wy_value color = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, text, WY_PROP_TEXT_COLOR, &color), WY_OK);
  WY_TEST_CHECK_EQ(color.kind, WY_VALUE_COLOR);
  WY_TEST_CHECK_EQ(color.color.r, 100);
  WY_TEST_CHECK_EQ(color.color.g, 50);
  WY_TEST_CHECK_EQ(color.color.b, 25);
  WY_TEST_CHECK_EQ(color.color.a, 255);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);

  /* Easing curves are applied to the second key segment. */
  wy_animation_key ease_in[2] = {MakeF64Key(WY_PROP_OPACITY, 0.0, 0.0),
                                 MakeF64Key(WY_PROP_OPACITY, 1.0, 1.0, WY_EASING_EASE_IN)};
  desc = MakeDesc(text, ease_in, 2, 100);
  desc.fill_mode = WY_ANIMATION_FILL_FORWARDS;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.25) < 1e-6);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);

  wy_animation_key ease_out[2] = {MakeF64Key(WY_PROP_OPACITY, 0.0, 0.0),
                                  MakeF64Key(WY_PROP_OPACITY, 1.0, 1.0, WY_EASING_EASE_OUT)};
  desc = MakeDesc(text, ease_out, 2, 100);
  desc.fill_mode = WY_ANIMATION_FILL_FORWARDS;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.75) < 1e-6);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);

  wy_animation_key ease_in_out[2] = {MakeF64Key(WY_PROP_OPACITY, 0.0, 0.0),
                                     MakeF64Key(WY_PROP_OPACITY, 1.0, 1.0, WY_EASING_EASE_IN_OUT)};
  desc = MakeDesc(text, ease_in_out, 2, 100);
  desc.fill_mode = WY_ANIMATION_FILL_FORWARDS;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.025), WY_OK);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.125) < 1e-6);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.025), WY_OK);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.5) < 1e-6);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.025), WY_OK);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.875) < 1e-6);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);

  /* Step easing reaches the exact end value at completion. */
  wy_animation_key step[2] = {MakeF64Key(WY_PROP_OPACITY, 0.0, 0.2),
                              MakeF64Key(WY_PROP_OPACITY, 1.0, 0.9, WY_EASING_STEP)};
  desc = MakeDesc(text, step, 2, 100);
  desc.fill_mode = WY_ANIMATION_FILL_FORWARDS;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.2) < 1e-6);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.9) < 1e-6);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);
  wy_context_destroy(ctx);
}

void TestReducedMotionAndInvalidation() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component text = CreateType(ctx, WY_TYPE_TEXT, root);
  CompletionCapture capture;
  capture.ctx = ctx;
  capture.target = text;
  wy_subscription subscription = 0;
  WY_TEST_CHECK_EQ(
      wy_component_on_animation_completed(ctx, text, CaptureCompletion, &capture, &subscription),
      WY_OK);

  wy_animation_key keys[2] = {MakeF64Key(WY_PROP_OPACITY, 0.0, 1.0),
                              MakeF64Key(WY_PROP_OPACITY, 1.0, 0.2, WY_EASING_STEP)};
  wy_animation_desc desc = MakeDesc(text, keys, 2, 100);
  wy_animation animation = 0;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  capture.animation = animation;
  ctx->system_theme_valid = true;
  ctx->system_theme.flags = static_cast<uint32_t>(WY_SYSTEM_THEME_REDUCED_MOTION);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  wy_animation_info info = {};
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_COMPLETED));
  WY_TEST_CHECK_EQ(info.current_time_ms, 100u);
  WY_TEST_CHECK(std::fabs(ReadF64(ctx, text, WY_PROP_OPACITY) - 0.2) < 1e-6);
  WY_TEST_CHECK_EQ(capture.total, 1);
  WY_TEST_CHECK_EQ(capture.payload.u64, animation);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.1), WY_OK);
  WY_TEST_CHECK_EQ(capture.total, 1);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);

  /* Reduced motion off returns to normal frame-driven playback. */
  ctx->system_theme.flags = 0;
  desc = MakeDesc(text, keys, 2, 100);
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_PLAYING));
  WY_TEST_CHECK_EQ(capture.total, 1);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);

  /* Destroying the target invalidates every animation that targets it. */
  wy_animation_key child_anim_keys[2] = {MakeF64Key(WY_PROP_OPACITY, 0.0, 1.0),
                                         MakeF64Key(WY_PROP_OPACITY, 1.0, 0.0)};
  desc = MakeDesc(text, child_anim_keys, 2, 100);
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, text), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, subscription), WY_ERR_NOT_FOUND);
  wy_context_destroy(ctx);
}

void TestPresenceLifecycleAndFrameScheduling() {
  auto query_presence = [](wy_context* ctx, wy_component component, wy_presence_state* out) {
    PresenceQueryCapture capture;
    const wy_status status = wy_component_query(ctx, component, WY_QUERY_PRESENCE, nullptr, 0,
                                                CapturePresenceQuery, &capture);
    if (status == WY_OK && capture.captured && out != nullptr) {
      *out = capture.state;
    }
    return status;
  };
  auto get_bool = [](wy_context* ctx, wy_component component, uint32_t prop) {
    wy_value value = wy_value_zero();
    if (wy_component_get(ctx, component, prop, &value) != WY_OK) {
      return false;
    }
    return value.u64 != 0;
  };
  auto subscribe_presence = [](wy_context* ctx, wy_component component, PresenceEventLog* log) {
    wy_subscription sub = 0;
    WY_TEST_CHECK_EQ(
        wy_component_subscribe(ctx, component, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE), 0,
                               RecordPresenceEvents, log, &sub),
        WY_OK);
    return sub;
  };

  // Defaults, validation, immediate transitions, idempotence and hide_on_exit.
  {
    wy_context* ctx = MakeContext();
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component button = CreateType(ctx, WY_TYPE_BUTTON, root);
      wy_presence_state state = {};
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK_EQ(state.struct_size, WY_PRESENCE_STATE_MIN_SIZE);
      WY_TEST_CHECK_EQ(state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_VISIBLE));
      WY_TEST_CHECK_EQ(state.reduced_motion, 0u);
      WY_TEST_CHECK_EQ(state.elapsed_ms, 0.0);
      WY_TEST_CHECK_EQ(state.enter_ms, 0u);
      WY_TEST_CHECK_EQ(state.exit_ms, 0u);
      WY_TEST_CHECK_EQ(state.hide_on_exit, 1u);
      WY_TEST_CHECK_EQ(state.component, button);
      WY_TEST_CHECK_EQ(
          wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_PHASE, WY_PRESENCE_PHASE_HIDDEN),
          WY_ERR_READ_ONLY);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_ENTER_MS, -1),
                       WY_ERR_INVALID_ARGUMENT);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_EXIT_MS,
                                            static_cast<int64_t>(UINT32_MAX) + 1),
                       WY_ERR_INVALID_ARGUMENT);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_HIDE_ON_EXIT, 2),
                       WY_ERR_INVALID_ARGUMENT);
      PresenceEventLog log;
      const wy_subscription sub = subscribe_presence(ctx, button, &log);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 0);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 2);
      WY_TEST_CHECK_EQ(log.entries[0].event_id,
                       static_cast<uint32_t>(WY_EVENT_PRESENCE_PHASE_CHANGED));
      WY_TEST_CHECK_EQ(log.entries[0].payload, static_cast<int64_t>(WY_PRESENCE_PHASE_HIDDEN));
      WY_TEST_CHECK_EQ(log.entries[1].event_id,
                       static_cast<uint32_t>(WY_EVENT_PRESENCE_EXIT_COMPLETED));
      WY_TEST_CHECK_EQ(log.entries[1].payload, static_cast<int64_t>(WY_PRESENCE_PHASE_HIDDEN));
      WY_TEST_CHECK(!get_bool(ctx, button, WY_PROP_VISIBLE));
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK_EQ(state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_HIDDEN));
      log.count = 0;
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 0);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 2);
      WY_TEST_CHECK_EQ(log.entries[0].event_id,
                       static_cast<uint32_t>(WY_EVENT_PRESENCE_PHASE_CHANGED));
      WY_TEST_CHECK_EQ(log.entries[0].payload, static_cast<int64_t>(WY_PRESENCE_PHASE_VISIBLE));
      WY_TEST_CHECK_EQ(log.entries[1].event_id,
                       static_cast<uint32_t>(WY_EVENT_PRESENCE_ENTER_COMPLETED));
      WY_TEST_CHECK_EQ(log.entries[1].payload, static_cast<int64_t>(WY_PRESENCE_PHASE_VISIBLE));
      WY_TEST_CHECK(get_bool(ctx, button, WY_PROP_VISIBLE));
      log.count = 0;
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 0);

      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_EXIT_MS, 60), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_PRESENCE_HIDE_ON_EXIT, 0), WY_OK);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 1);
      WY_TEST_CHECK_EQ(log.entries[0].event_id,
                       static_cast<uint32_t>(WY_EVENT_PRESENCE_PHASE_CHANGED));
      WY_TEST_CHECK_EQ(log.entries[0].payload, static_cast<int64_t>(WY_PRESENCE_PHASE_EXITING));
      WY_TEST_CHECK(wenyi::HasActiveTimeBasedMotion(ctx));
      WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.06), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 3);
      WY_TEST_CHECK_EQ(log.entries[1].event_id,
                       static_cast<uint32_t>(WY_EVENT_PRESENCE_PHASE_CHANGED));
      WY_TEST_CHECK_EQ(log.entries[1].payload, static_cast<int64_t>(WY_PRESENCE_PHASE_HIDDEN));
      WY_TEST_CHECK_EQ(log.entries[2].event_id,
                       static_cast<uint32_t>(WY_EVENT_PRESENCE_EXIT_COMPLETED));
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK_EQ(state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_HIDDEN));
      WY_TEST_CHECK_EQ(state.hide_on_exit, 0u);
      WY_TEST_CHECK(get_bool(ctx, button, WY_PROP_VISIBLE));
      WY_TEST_CHECK(!wenyi::HasActiveTimeBasedMotion(ctx));
      // Direct WY_PROP_VISIBLE changes on a stable phase synchronize presence
      // and emit phase-changed plus the matching completion event.
      log.count = 0;
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_VISIBLE, 0), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 0);
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK_EQ(state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_HIDDEN));
      WY_TEST_CHECK(!get_bool(ctx, button, WY_PROP_VISIBLE));
      log.count = 0;
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_VISIBLE, 1), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 2);
      WY_TEST_CHECK_EQ(log.entries[0].event_id,
                       static_cast<uint32_t>(WY_EVENT_PRESENCE_PHASE_CHANGED));
      WY_TEST_CHECK_EQ(log.entries[0].payload, static_cast<int64_t>(WY_PRESENCE_PHASE_VISIBLE));
      WY_TEST_CHECK_EQ(log.entries[1].event_id,
                       static_cast<uint32_t>(WY_EVENT_PRESENCE_ENTER_COMPLETED));
      WY_TEST_CHECK_EQ(log.entries[1].payload, static_cast<int64_t>(WY_PRESENCE_PHASE_VISIBLE));
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK_EQ(state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_VISIBLE));
      log.count = 0;
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_VISIBLE, 0), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 2);
      WY_TEST_CHECK_EQ(log.entries[0].event_id,
                       static_cast<uint32_t>(WY_EVENT_PRESENCE_PHASE_CHANGED));
      WY_TEST_CHECK_EQ(log.entries[0].payload, static_cast<int64_t>(WY_PRESENCE_PHASE_HIDDEN));
      WY_TEST_CHECK_EQ(log.entries[1].event_id,
                       static_cast<uint32_t>(WY_EVENT_PRESENCE_EXIT_COMPLETED));
      WY_TEST_CHECK_EQ(log.entries[1].payload, static_cast<int64_t>(WY_PRESENCE_PHASE_HIDDEN));
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK_EQ(state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_HIDDEN));
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
      const wy_component raw_box = wy_box_create(ctx, root, nullptr);
      WY_TEST_CHECK(raw_box != 0);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, raw_box, WY_PROP_PRESENCE_ENTER_MS, 10),
                       WY_ERR_UNSUPPORTED);
      wy_value raw_value = wy_value_zero();
      WY_TEST_CHECK_EQ(wy_component_get(ctx, raw_box, WY_PROP_PRESENCE_PHASE, &raw_value),
                       WY_ERR_UNSUPPORTED);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, raw_box, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr),
          WY_ERR_UNSUPPORTED);
      WY_TEST_CHECK_EQ(wy_component_query(ctx, raw_box, WY_QUERY_PRESENCE, nullptr, 0,
                                          CapturePresenceQuery, nullptr),
                       WY_ERR_UNSUPPORTED);
      wy_context_destroy(ctx);
    }
  }

  // Duration advance, dt validation, reopen/cancel, zero durations, reduced motion.
  {
    wy_context* ctx = MakeContext();
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component button = CreateType(ctx, WY_TYPE_BUTTON, root);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_VISIBLE, 0), WY_OK);
      wy_presence_state state = {};
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK_EQ(state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_HIDDEN));
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_ENTER_MS, 100), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_EXIT_MS, 100), WY_OK);
      PresenceEventLog log;
      const wy_subscription sub = subscribe_presence(ctx, button, &log);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 1);
      WY_TEST_CHECK_EQ(log.entries[0].payload, static_cast<int64_t>(WY_PRESENCE_PHASE_ENTERING));
      WY_TEST_CHECK(wenyi::HasActiveTimeBasedMotion(ctx));
      WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.0), WY_OK);
      WY_TEST_CHECK_EQ(wy_context_frame(ctx, -0.1), WY_OK);
      WY_TEST_CHECK_EQ(wy_context_frame(ctx, std::numeric_limits<double>::quiet_NaN()), WY_OK);
      WY_TEST_CHECK_EQ(wy_context_frame(ctx, std::numeric_limits<double>::infinity()), WY_OK);
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK_EQ(state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_ENTERING));
      WY_TEST_CHECK_EQ(state.elapsed_ms, 0.0);
      WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.04), WY_OK);
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK_EQ(state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_ENTERING));
      WY_TEST_CHECK(std::fabs(state.elapsed_ms - 40.0) < 1e-6);
      WY_TEST_CHECK(ctx->layout_valid);
      WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.20), WY_OK);
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK_EQ(state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_VISIBLE));
      WY_TEST_CHECK_EQ(state.elapsed_ms, 100.0);
      WY_TEST_CHECK_EQ(log.count, 3);
      WY_TEST_CHECK_EQ(log.entries[1].event_id,
                       static_cast<uint32_t>(WY_EVENT_PRESENCE_PHASE_CHANGED));
      WY_TEST_CHECK_EQ(log.entries[1].payload, static_cast<int64_t>(WY_PRESENCE_PHASE_VISIBLE));
      WY_TEST_CHECK_EQ(log.entries[2].event_id,
                       static_cast<uint32_t>(WY_EVENT_PRESENCE_ENTER_COMPLETED));
      WY_TEST_CHECK(!wenyi::HasActiveTimeBasedMotion(ctx));
      WY_TEST_CHECK(ctx->layout_valid);

      // Exit -> partial -> SHOW cancels exit; no exit-completed fires.
      log.count = 0;
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.04), WY_OK);
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK_EQ(state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_EXITING));
      WY_TEST_CHECK(std::fabs(state.elapsed_ms - 40.0) < 1e-6);
      log.count = 0;
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 1);
      WY_TEST_CHECK_EQ(log.entries[0].event_id,
                       static_cast<uint32_t>(WY_EVENT_PRESENCE_PHASE_CHANGED));
      WY_TEST_CHECK_EQ(log.entries[0].payload, static_cast<int64_t>(WY_PRESENCE_PHASE_ENTERING));
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK_EQ(state.elapsed_ms, 0.0);
      WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK(std::fabs(state.elapsed_ms - 50.0) < 1e-6);
      // HIDE during ENTERING reverses to EXITING without enter-completed.
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK_EQ(state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_EXITING));
      WY_TEST_CHECK_EQ(state.elapsed_ms, 0.0);
      WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.20), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 4);
      bool saw_enter_completed = false;
      bool saw_exit_completed = false;
      for (int index = 0; index < log.count; ++index) {
        saw_enter_completed =
            saw_enter_completed ||
            log.entries[index].event_id == static_cast<uint32_t>(WY_EVENT_PRESENCE_ENTER_COMPLETED);
        saw_exit_completed =
            saw_exit_completed ||
            log.entries[index].event_id == static_cast<uint32_t>(WY_EVENT_PRESENCE_EXIT_COMPLETED);
      }
      WY_TEST_CHECK(!saw_enter_completed && saw_exit_completed);
      WY_TEST_CHECK(!get_bool(ctx, button, WY_PROP_VISIBLE));

      // Zero duration completes in the same call both ways.
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_ENTER_MS, 0), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_EXIT_MS, 0), WY_OK);
      log.count = 0;
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 2);
      WY_TEST_CHECK_EQ(log.entries[0].payload, static_cast<int64_t>(WY_PRESENCE_PHASE_VISIBLE));
      WY_TEST_CHECK_EQ(log.entries[1].event_id,
                       static_cast<uint32_t>(WY_EVENT_PRESENCE_ENTER_COMPLETED));
      log.count = 0;
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 2);
      WY_TEST_CHECK_EQ(log.entries[0].payload, static_cast<int64_t>(WY_PRESENCE_PHASE_HIDDEN));
      WY_TEST_CHECK_EQ(log.entries[1].event_id,
                       static_cast<uint32_t>(WY_EVENT_PRESENCE_EXIT_COMPLETED));

      // Reduced motion completes non-zero durations immediately.
      ctx->system_theme_valid = true;
      ctx->system_theme.flags = static_cast<uint32_t>(WY_SYSTEM_THEME_REDUCED_MOTION);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_ENTER_MS, 250), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_EXIT_MS, 250), WY_OK);
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK_EQ(state.reduced_motion, 1u);
      log.count = 0;
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 2);
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK_EQ(state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_VISIBLE));
      WY_TEST_CHECK(!wenyi::HasActiveTimeBasedMotion(ctx));
      log.count = 0;
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 2);
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK_EQ(state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_HIDDEN));
      WY_TEST_CHECK(!get_bool(ctx, button, WY_PROP_VISIBLE));
      WY_TEST_CHECK(!wenyi::HasActiveTimeBasedMotion(ctx));
      ctx->system_theme.flags = 0;
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
      wy_context_destroy(ctx);
    }
  }

  // Interaction blocking while exiting (pointer/focus/key activation).
  {
    wy_context* ctx = MakeContext();
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      wy_style style = {};
      wy_style_init(&style, sizeof(style));
      style.width.kind = WY_LENGTH_PX;
      style.width.value = 100.0f;
      style.height.kind = WY_LENGTH_PX;
      style.height.value = 40.0f;
      wy_component_desc desc = wy_component_desc_zero();
      desc.type_id = WY_TYPE_BUTTON;
      desc.parent = root;
      desc.style = &style;
      wy_component button = 0;
      WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &button), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_str(ctx, button, WY_PROP_LABEL, "Exit", 4), WY_OK);
      WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
      const wy_rect layout = wy_node_get_layout(ctx, button);
      const float center_x = layout.x + layout.w * 0.5f;
      const float center_y = layout.y + layout.h * 0.5f;
      ActivationCounter activations;
      wy_subscription activation_sub = 0;
      WY_TEST_CHECK_EQ(
          wy_component_subscribe_event(ctx, button, WY_EVENT_ACTIVATED, CountActivationEvent,
                                       &activations, &activation_sub),
          WY_OK);
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                       WY_OK);
      WY_TEST_CHECK(get_bool(ctx, button, WY_PROP_FOCUSED));
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_EXIT_MS, 100), WY_OK);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr), WY_OK);
      wy_presence_state state = {};
      WY_TEST_CHECK_EQ(query_presence(ctx, button, &state), WY_OK);
      WY_TEST_CHECK_EQ(state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_EXITING));
      WY_TEST_CHECK(get_bool(ctx, button, WY_PROP_VISIBLE));
      WY_TEST_CHECK(wenyi::HitTestSceneNode(ctx, wy_context_root(ctx), center_x, center_y) !=
                    button);
      WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
      WY_TEST_CHECK_EQ(activations.count, 0);
      WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, button, WY_A11Y_ACTION_ACTIVATE, 0.0f), WY_OK);
      WY_TEST_CHECK_EQ(activations.count, 0);
      const std::shared_ptr<const wenyi::A11ySnapshot> exiting_snapshot =
          wenyi::BuildA11ySnapshot(ctx, 0.0f, 0.0f);
      const wenyi::A11ySnapshotNode* exiting_node =
          exiting_snapshot == nullptr ? nullptr
                                      : wenyi::FindA11ySnapshotNode(*exiting_snapshot, button);
      WY_TEST_CHECK(exiting_node != nullptr && !wenyi::A11yNodeFocusable(*exiting_node));
      wy_value blocked_result = wy_value_i64(123);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_ACTIVATE, nullptr, 0, &blocked_result), WY_OK);
      WY_TEST_CHECK_EQ(blocked_result.struct_size, WY_VALUE_MIN_SIZE);
      WY_TEST_CHECK_EQ(blocked_result.kind, WY_VALUE_NONE);
      WY_TEST_CHECK_EQ(activations.count, 0);
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_BLUR, nullptr, 0, nullptr),
                       WY_OK);
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                       WY_OK);
      WY_TEST_CHECK(!get_bool(ctx, button, WY_PROP_FOCUSED));
      WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, center_x, center_y, 1),
                       WY_OK);
      WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, center_x, center_y, 1),
                       WY_OK);
      WY_TEST_CHECK_EQ(activations.count, 0);
      WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.1), WY_OK);
      WY_TEST_CHECK(!get_bool(ctx, button, WY_PROP_VISIBLE));
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK(get_bool(ctx, button, WY_PROP_VISIBLE));
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_FOCUS, nullptr, 0, nullptr),
                       WY_OK);
      WY_TEST_CHECK(get_bool(ctx, button, WY_PROP_FOCUSED));
      const std::shared_ptr<const wenyi::A11ySnapshot> restored_snapshot =
          wenyi::BuildA11ySnapshot(ctx, 0.0f, 0.0f);
      const wenyi::A11ySnapshotNode* restored_node =
          restored_snapshot == nullptr ? nullptr
                                       : wenyi::FindA11ySnapshotNode(*restored_snapshot, button);
      WY_TEST_CHECK(restored_node != nullptr && wenyi::A11yNodeFocusable(*restored_node));
      WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, button, WY_A11Y_ACTION_ACTIVATE, 0.0f), WY_OK);
      WY_TEST_CHECK_EQ(activations.count, 1);
      WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
      WY_TEST_CHECK_EQ(activations.count, 2);
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, activation_sub), WY_OK);
      wy_context_destroy(ctx);
    }
  }

  // Programmatic activation is blocked for a child under an exiting ancestor
  // and still normalizes a non-null result value.
  {
    wy_context* ctx = MakeContext();
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component parent = CreateType(ctx, WY_TYPE_CONTAINER, root);
      const wy_component child = CreateType(ctx, WY_TYPE_BUTTON, parent);
      ActivationCounter activations;
      wy_subscription activation_sub = 0;
      WY_TEST_CHECK_EQ(
          wy_component_subscribe_event(ctx, child, WY_EVENT_ACTIVATED, CountActivationEvent,
                                       &activations, &activation_sub),
          WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, parent, WY_PROP_PRESENCE_EXIT_MS, 100), WY_OK);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, parent, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr), WY_OK);
      wy_presence_state parent_state = {};
      WY_TEST_CHECK_EQ(query_presence(ctx, parent, &parent_state), WY_OK);
      WY_TEST_CHECK_EQ(parent_state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_EXITING));
      wy_value blocked_result = wy_value_i64(77);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, child, WY_ACTION_ACTIVATE, nullptr, 0, &blocked_result), WY_OK);
      WY_TEST_CHECK_EQ(blocked_result.struct_size, WY_VALUE_MIN_SIZE);
      WY_TEST_CHECK_EQ(blocked_result.kind, WY_VALUE_NONE);
      WY_TEST_CHECK_EQ(activations.count, 0);
      WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.1), WY_OK);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, parent, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, child, WY_ACTION_ACTIVATE, nullptr, 0, nullptr),
                       WY_OK);
      WY_TEST_CHECK_EQ(activations.count, 1);
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, activation_sub), WY_OK);
      wy_context_destroy(ctx);
    }
  }

  // Reentrant presence callbacks: state changes or destroy during dispatch
  // suppress stale completion events and leave no dangling active entry.
  {
    wy_context* ctx = MakeContext();
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      wy_component button = CreateType(ctx, WY_TYPE_BUTTON, root);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_VISIBLE, 0), WY_OK);
      PresenceReenterProbe probe;
      probe.ctx = ctx;
      probe.component = button;
      probe.hide_on_visible = true;
      wy_subscription sub = 0;
      WY_TEST_CHECK_EQ(
          wy_component_subscribe(ctx, button, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE), 0,
                                 ReenterPresenceEvent, &probe, &sub),
          WY_OK);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr), WY_OK);
      // Immediate SHOW -> VISIBLE phase callback runs HIDE -> HIDDEN; the outer
      // enter-completed must not fire after the nested transition.
      WY_TEST_CHECK_EQ(probe.phase_events, 2);
      WY_TEST_CHECK_EQ(probe.enter_completed, 0);
      WY_TEST_CHECK_EQ(probe.exit_completed, 1);
      WY_TEST_CHECK(!get_bool(ctx, button, WY_PROP_VISIBLE));
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);

      button = CreateType(ctx, WY_TYPE_BUTTON, root);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_VISIBLE, 0), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_ENTER_MS, 100), WY_OK);
      probe = PresenceReenterProbe{};
      probe.ctx = ctx;
      probe.component = button;
      probe.destroy_on_entering = true;
      sub = 0;
      WY_TEST_CHECK_EQ(
          wy_component_subscribe(ctx, button, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE), 0,
                                 ReenterPresenceEvent, &probe, &sub),
          WY_OK);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(probe.phase_events, 1);
      WY_TEST_CHECK_EQ(probe.enter_completed, 0);
      WY_TEST_CHECK_EQ(probe.destroy_status, WY_ERR_REENTRANT);
      WY_TEST_CHECK(wenyi::HasActiveTimeBasedMotion(ctx));
      WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.2), WY_OK);
      WY_TEST_CHECK_EQ(probe.phase_events, 2);
      WY_TEST_CHECK_EQ(probe.enter_completed, 1);
      WY_TEST_CHECK(!wenyi::HasActiveTimeBasedMotion(ctx));
      WY_TEST_CHECK_EQ(wy_component_destroy(ctx, button), WY_OK);

      // Nested wy_context_frame from a completion callback is rejected with
      // WY_ERR_REENTRANT and does not clobber or double-advance other active
      // presence entries.
      wy_component frame_a = CreateType(ctx, WY_TYPE_BUTTON, root);
      wy_component frame_b = CreateType(ctx, WY_TYPE_BUTTON, root);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, frame_a, WY_PROP_PRESENCE_EXIT_MS, 50), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, frame_b, WY_PROP_PRESENCE_ENTER_MS, 100), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, frame_b, WY_PROP_VISIBLE, 0), WY_OK);
      PresenceReenterProbe frame_probe;
      frame_probe.ctx = ctx;
      frame_probe.component = frame_a;
      frame_probe.nested_frame_on_hidden = true;
      sub = 0;
      WY_TEST_CHECK_EQ(
          wy_component_subscribe(ctx, frame_a, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE), 0,
                                 ReenterPresenceEvent, &frame_probe, &sub),
          WY_OK);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, frame_a, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, frame_b, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
      WY_TEST_CHECK_EQ(frame_probe.nested_frame_calls, 1);
      WY_TEST_CHECK_EQ(frame_probe.nested_frame_status, WY_ERR_REENTRANT);
      WY_TEST_CHECK_EQ(frame_probe.phase_events, 2);
      WY_TEST_CHECK_EQ(frame_probe.exit_completed, 1);
      wy_presence_state a_state = {};
      wy_presence_state b_state = {};
      WY_TEST_CHECK_EQ(query_presence(ctx, frame_a, &a_state), WY_OK);
      WY_TEST_CHECK_EQ(query_presence(ctx, frame_b, &b_state), WY_OK);
      WY_TEST_CHECK_EQ(a_state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_HIDDEN));
      WY_TEST_CHECK_EQ(b_state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_ENTERING));
      WY_TEST_CHECK(std::fabs(b_state.elapsed_ms - 50.0) < 1e-6);
      WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
      WY_TEST_CHECK_EQ(query_presence(ctx, frame_b, &b_state), WY_OK);
      WY_TEST_CHECK_EQ(b_state.phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_VISIBLE));
      WY_TEST_CHECK_EQ(b_state.elapsed_ms, 100.0);
      WY_TEST_CHECK_EQ(frame_probe.phase_events, 2);
      WY_TEST_CHECK_EQ(frame_probe.exit_completed, 1);
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
      wy_context_destroy(ctx);
    }
  }

  // Subtree destruction cleanup clears active presence without stale events.
  {
    wy_context* ctx = MakeContext();
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_component parent = CreateType(ctx, WY_TYPE_CONTAINER, root);
      const wy_component child = CreateType(ctx, WY_TYPE_BUTTON, parent);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, child, WY_PROP_PRESENCE_EXIT_MS, 100), WY_OK);
      PresenceEventLog log;
      const wy_subscription sub = subscribe_presence(ctx, child, &log);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, child, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK(wenyi::HasActiveTimeBasedMotion(ctx));
      WY_TEST_CHECK_EQ(wy_component_destroy(ctx, parent), WY_OK);
      WY_TEST_CHECK(!wenyi::HasActiveTimeBasedMotion(ctx));
      WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.2), WY_OK);
      WY_TEST_CHECK_EQ(log.count, 1);
      WY_TEST_CHECK(ctx->app.components == nullptr || ctx->app.components->presence_active.empty());
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_ERR_NOT_FOUND);
      wy_context_destroy(ctx);
    }
  }
}

void TestWindowFrameAndWrongThread() {
  wy_context* ctx = MakeContext(240, 160);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component text = CreateType(ctx, WY_TYPE_TEXT, root);
  wy_animation_key keys[2] = {MakeF64Key(WY_PROP_OPACITY, 0.0, 1.0),
                              MakeF64Key(WY_PROP_OPACITY, 1.0, 0.5)};
  wy_animation_desc desc = MakeDesc(text, keys, 2, 100);
  wy_animation animation = 0;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);

  std::atomic<int> wrong_play{0};
  std::atomic<int> wrong_info{0};
  std::thread worker([&]() {
    wrong_play.store(static_cast<int>(wy_animation_play(ctx, animation)));
    wy_animation_info info = {};
    info.struct_size = WY_ANIMATION_INFO_MIN_SIZE;
    wrong_info.store(static_cast<int>(wy_animation_get_info(ctx, animation, &info)));
  });
  worker.join();
  WY_TEST_CHECK_EQ(wrong_play.load(), static_cast<int>(WY_ERR_WRONG_THREAD));
  WY_TEST_CHECK_EQ(wrong_info.load(), static_cast<int>(WY_ERR_WRONG_THREAD));

  wy_window_desc window_desc = {};
  wy_window_desc_init(&window_desc, sizeof(window_desc));
  window_desc.width = 240;
  window_desc.height = 160;
  window_desc.hidden = 1;
  wy_window* window = nullptr;
  if (wy_window_create(ctx, &window_desc, &window) == WY_OK && window != nullptr) {
    WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
    WY_TEST_CHECK_EQ(wy_window_frame(window, 0.05), WY_OK);
    wy_animation_info info = {};
    WY_TEST_CHECK_EQ(GetInfo(ctx, animation, &info), WY_OK);
    WY_TEST_CHECK_EQ(info.current_time_ms, 50u);
    wy_window_destroy(window);
  }
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);
  wy_context_destroy(ctx);
}

}  // namespace

int main() {
  TestCreateAndValidation();
  TestPlayPauseStopSeekAndEvents();
  TestDelayIterationAndDirection();
  TestInterpolationKindsAndEasing();
  TestReducedMotionAndInvalidation();
  TestPresenceLifecycleAndFrameScheduling();
  TestWindowFrameAndWrongThread();
  if (wenyi_test::Failures() != 0) {
    std::fprintf(stderr, "cabi animation failures: %d\n", wenyi_test::Failures());
    return 1;
  }
  std::printf("cabi animation ok: 7 exports, frame advance, reduced motion, completion event\n");
  return 0;
}
