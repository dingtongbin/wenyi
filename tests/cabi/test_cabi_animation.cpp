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
#include <thread>
#include <vector>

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
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &bad, &animation),
                   WY_ERR_ABI_STRUCT_TOO_SMALL);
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
  WY_TEST_CHECK_EQ(wy_component_on_animation_completed(ctx, text, CaptureCompletion, &capture,
                                                       &subscription),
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
  WY_TEST_CHECK_EQ(capture.event_id,
                   static_cast<uint32_t>(WY_COMPONENT_EVENT_ANIMATION_COMPLETED));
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

  wy_animation_key ease_in_out[2] = {
      MakeF64Key(WY_PROP_OPACITY, 0.0, 0.0),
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
  WY_TEST_CHECK_EQ(wy_component_on_animation_completed(ctx, text, CaptureCompletion, &capture,
                                                       &subscription),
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
  wy_window_desc_init(&window_desc);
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
  TestWindowFrameAndWrongThread();
  if (wenyi_test::Failures() != 0) {
    std::fprintf(stderr, "cabi animation failures: %d\n", wenyi_test::Failures());
    return 1;
  }
  std::printf("cabi animation ok: 7 exports, frame advance, reduced motion, completion event\n");
  return 0;
}
