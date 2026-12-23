// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// C-ABI-only coverage for the W5A diagnostics data plane. The test intentionally
// includes only installed public headers; no core/app private header is used.
#include "test_harness.h"

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <utility>

namespace {

wy_str MakeStr(const char* text) {
  wy_str value = {};
  value.len = static_cast<uint32_t>(std::strlen(text));
  value.flags = WY_STR_BORROWED;
  value.data = text;
  return value;
}

wy_context* MakeContext(uint32_t width = 320, uint32_t height = 200) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = static_cast<int32_t>(width);
  config.height = static_cast<int32_t>(height);
  config.headless = 1;
  config.renderer = WY_RENDERER_NULL;
  return wy_context_create(&config);
}

wy_app* MakeApp(wy_context* ctx) {
  wy_app_config config = {};
  wy_app_config_init(&config);
  config.context = ctx;
  wy_app* app = nullptr;
  if (wy_app_create(&config, &app) != WY_OK) {
    return nullptr;
  }
  return app;
}

std::string ReadBuffer(wy_buffer* buffer) {
  uint32_t size = 0;
  const char* data = wy_buffer_data(buffer, &size);
  std::string text(data == nullptr ? "" : data, size);
  wy_buffer_release(buffer);
  return text;
}

std::string ContextJson(wy_context* ctx, uint32_t category) {
  wy_buffer* buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_context_snapshot_json(ctx, category, 0, &buffer), WY_OK);
  if (buffer == nullptr) {
    return {};
  }
  return ReadBuffer(buffer);
}

std::string AppJson(wy_app* app, uint32_t category) {
  wy_buffer* buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_app_snapshot_json(app, category, &buffer), WY_OK);
  if (buffer == nullptr) {
    return {};
  }
  return ReadBuffer(buffer);
}

bool Has(const std::string& text, const char* needle) {
  return text.find(needle) != std::string::npos;
}

std::string FieldAfter(const std::string& text, const char* quoted_key) {
  const size_t key = text.find(quoted_key);
  if (key == std::string::npos) {
    return {};
  }
  const size_t colon = text.find(':', key + std::strlen(quoted_key));
  if (colon == std::string::npos) {
    return {};
  }
  const size_t begin = text.find_first_not_of(" \t", colon + 1);
  if (begin == std::string::npos) {
    return {};
  }
  const size_t end = text.find_first_of(",}", begin);
  return end == std::string::npos ? text.substr(begin) : text.substr(begin, end - begin);
}

// Optional artifact export for schema review. Normal ctest runs do not touch
// the filesystem; setting WENYI_DIAG_DUMP_DIR writes the exact documents the
// assertions consumed.
void MaybeDump(const char* name, const std::string& json) {
  const char* directory = std::getenv("WENYI_DIAG_DUMP_DIR");
  if (directory == nullptr || directory[0] == '\0') {
    return;
  }
  std::ofstream file(std::string(directory) + "/" + name + ".json", std::ios::binary);
  file.write(json.data(), static_cast<std::streamsize>(json.size()));
}

std::string QueryAutomation(wy_context* ctx, const char* automation_id, const char* role,
                            const char* name) {
  wy_automation_query_desc query = {};
  query.struct_size = WY_AUTOMATION_QUERY_DESC_MIN_SIZE;
  query.automation_id = automation_id;
  query.role = role;
  query.name = name;
  wy_buffer* buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_context_automation_query_json(ctx, &query, &buffer), WY_OK);
  if (buffer == nullptr) {
    return {};
  }
  return ReadBuffer(buffer);
}

wy_component MakeComponent(wy_context* ctx, uint32_t type_id, const char* debug_name,
                           const char* a11y_name, int32_t a11y_role) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = type_id;
  desc.parent = wy_context_root(ctx);
  desc.debug_name = MakeStr(debug_name);
  if (a11y_name != nullptr) {
    desc.a11y_name = MakeStr(a11y_name);
  }
  desc.a11y_role = a11y_role;
  wy_component component = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
  return component;
}

void SetText(wy_context* ctx, wy_component component, const char* text) {
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, component, WY_PROP_TEXT, text,
                                        static_cast<uint32_t>(std::strlen(text))),
                   WY_OK);
}

std::string GetText(wy_context* ctx, wy_component component) {
  wy_str value = {};
  WY_TEST_CHECK_EQ(wy_component_get_str(ctx, component, WY_PROP_TEXT, &value), WY_OK);
  return std::string(value.data == nullptr ? "" : value.data, value.len);
}

struct ActivationLog {
  int activations = 0;
  uint32_t last_event = 0;
};

int32_t WY_CALL OnComponentEvent(void* user, const wy_component_event* event) {
  auto* log = static_cast<ActivationLog*>(user);
  if (log == nullptr || event == nullptr) {
    return WY_QUERY_STOP;
  }
  ++log->activations;
  log->last_event = event->event_id;
  return WY_EVENT_CONTINUE;
}

void TestDiagnosticsIdentity() {
  WY_TEST_CHECK_EQ(WY_DIAGNOSTICS_SCHEMA_VERSION, 1u);
  WY_TEST_CHECK_EQ(wy_diagnostics_schema_version(), WY_DIAGNOSTICS_SCHEMA_VERSION);

  wy_buffer* buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_diagnostics_info_json(&buffer), WY_OK);
  WY_TEST_CHECK(buffer != nullptr);
  const std::string info = ReadBuffer(buffer);
  WY_TEST_CHECK(Has(info, "\"schema\":\"wenyi.diagnostics.info\""));
  WY_TEST_CHECK(Has(info, "\"schema_version\":1"));
  WY_TEST_CHECK(Has(info, "\"name\":\"scene\""));
  WY_TEST_CHECK(Has(info, "\"name\":\"tasks\""));
  WY_TEST_CHECK(Has(info, "\"name\":\"settled\""));
  WY_TEST_CHECK(Has(info, "\"secure_text\":\"[redacted]\""));
  WY_TEST_CHECK(Has(info, "\"annotated_secrets\":"));
  WY_TEST_CHECK(Has(info, "\"strict_mode\":"));
  WY_TEST_CHECK(Has(info, "\"debug_sessions\":"));
  WY_TEST_CHECK(Has(info, "\"crash_handler\":"));
  WY_TEST_CHECK(Has(info, "\"opt_in_env\":\"WENYI_CRASH_MINIDUMP\""));
  WY_TEST_CHECK(Has(info, "\"artifact\":\"crash.dmp\""));
  WY_TEST_CHECK(Has(info, "\"bundled\":false"));
  WY_TEST_CHECK(Has(info, "\"history_schema_version\":1"));
}

void TestCoreSnapshotsAndNonMutation() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }

  // No committed frame yet: display is explicitly unavailable, not fabricated.
  const std::string early_display = ContextJson(ctx, WY_DIAG_CORE_DISPLAY);
  WY_TEST_CHECK(Has(early_display, "\"available\":false"));
  WY_TEST_CHECK(Has(early_display, "\"unavailable_reason\":\"no-committed-frame\""));
  const std::string early_performance = ContextJson(ctx, WY_DIAG_CORE_PERFORMANCE);
  WY_TEST_CHECK(Has(early_performance, "\"percentiles\":{\"available\":false"));
  WY_TEST_CHECK(Has(early_performance, "no-frame-history"));
  const wenyi_test::JsonSummary early_performance_json =
      wenyi_test::ParseJsonSummary(early_performance);
  WY_TEST_CHECK(early_performance_json.valid && early_performance_json.root_object &&
                early_performance_json.has_data_object && early_performance_json.has_truncated &&
                !early_performance_json.truncated);

  const wy_component panel =
      MakeComponent(ctx, WY_TYPE_CONTAINER, "main.panel", "Main panel", WY_A11Y_ROLE_GENERIC);
  WY_TEST_CHECK(panel != 0);
  const wy_component button =
      MakeComponent(ctx, WY_TYPE_BUTTON, "main.save", "Save", WY_A11Y_ROLE_BUTTON);
  WY_TEST_CHECK(button != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  wy_scale_info scale_before = {};
  scale_before.struct_size = sizeof(scale_before);
  WY_TEST_CHECK_EQ(wy_context_get_scale_info(ctx, &scale_before), WY_OK);
  wy_frame_stats stats_before = {};
  stats_before.struct_size = sizeof(stats_before);
  WY_TEST_CHECK_EQ(wy_context_get_frame_stats(ctx, &stats_before), WY_OK);

  const uint32_t categories[] = {
      WY_DIAG_CORE_SCENE,       WY_DIAG_CORE_STYLE,   WY_DIAG_CORE_LAYOUT,  WY_DIAG_CORE_DISPLAY,
      WY_DIAG_CORE_FOCUS,       WY_DIAG_CORE_HOVER,   WY_DIAG_CORE_SCROLL,  WY_DIAG_CORE_INPUT,
      WY_DIAG_CORE_A11Y,        WY_DIAG_CORE_WINDOW,  WY_DIAG_CORE_DPI,     WY_DIAG_CORE_PRESENT,
      WY_DIAG_CORE_PERFORMANCE, WY_DIAG_CORE_MEMORY,  WY_DIAG_CORE_THREADS, WY_DIAG_CORE_ERRORS,
      WY_DIAG_CORE_AUTOMATION,  WY_DIAG_CORE_OVERLAY, WY_DIAG_CORE_MOTION,
  };
  for (uint32_t category : categories) {
    const std::string json = ContextJson(ctx, category);
    WY_TEST_CHECK(Has(json, "\"schema\":\"wenyi.core.snapshot\""));
    WY_TEST_CHECK(Has(json, "\"schema_version\":1"));
    WY_TEST_CHECK(Has(json, "\"kind\":\"core\""));
    WY_TEST_CHECK(Has(json, "\"category\":"));
  }

  const std::string scene = ContextJson(ctx, WY_DIAG_CORE_SCENE);
  MaybeDump("core_scene", scene);
  WY_TEST_CHECK(Has(scene, "\"debug_name\":\"main.panel\""));
  WY_TEST_CHECK(Has(scene, "\"debug_name\":\"main.save\""));
  WY_TEST_CHECK(Has(scene, "\"type\":\"Button\""));
  WY_TEST_CHECK_EQ(scene, ContextJson(ctx, WY_DIAG_CORE_SCENE));

  const std::string style = ContextJson(ctx, WY_DIAG_CORE_STYLE);
  WY_TEST_CHECK(Has(style, "\"style\":"));
  WY_TEST_CHECK(Has(style, "\"text_style\":"));

  const std::string layout = ContextJson(ctx, WY_DIAG_CORE_LAYOUT);
  WY_TEST_CHECK(Has(layout, "\"viewport\":"));
  WY_TEST_CHECK(Has(layout, "\"layout_passes\":"));

  const std::string display = ContextJson(ctx, WY_DIAG_CORE_DISPLAY);
  MaybeDump("core_display", display);
  WY_TEST_CHECK(Has(display, "\"available\":true"));
  WY_TEST_CHECK(Has(display, "\"kind\":\"rect\""));

  const std::string a11y = ContextJson(ctx, WY_DIAG_CORE_A11Y);
  WY_TEST_CHECK(Has(a11y, "\"role_name\":\"button\""));
  WY_TEST_CHECK(Has(a11y, "\"automation_id\":\"main.save\""));

  const std::string memory = ContextJson(ctx, WY_DIAG_CORE_MEMORY);
  WY_TEST_CHECK(Has(memory, "allocator-not-instrumented"));
  WY_TEST_CHECK(Has(memory, "no-leak-tracker"));
  WY_TEST_CHECK(Has(memory, "\"frame_history\":"));
  WY_TEST_CHECK(Has(memory, "\"frame_samples\":1"));
  WY_TEST_CHECK(Has(memory, "\"present_samples\":0"));
  const std::string performance = ContextJson(ctx, WY_DIAG_CORE_PERFORMANCE);
  WY_TEST_CHECK(Has(performance, "\"percentiles\":{\"available\":true"));
  WY_TEST_CHECK(!Has(performance, "no-frame-history"));
  WY_TEST_CHECK(Has(performance, "\"sample_count\":1"));
  WY_TEST_CHECK(Has(performance, "\"p50_us\":"));
  WY_TEST_CHECK(Has(performance, "\"layout\":{\"available\":true,\"sample_count\":1"));
  WY_TEST_CHECK(Has(performance, "\"paint\":{\"available\":true,\"sample_count\":1"));
  WY_TEST_CHECK(Has(performance, "\"gpu_timestamp\""));
  WY_TEST_CHECK(Has(performance, "\"layout\":"));
  const std::string threads = ContextJson(ctx, WY_DIAG_CORE_THREADS);
  WY_TEST_CHECK(Has(threads, "\"caller_is_owner\":true"));
  WY_TEST_CHECK(Has(threads, "no-worker-pool"));
  const std::string errors = ContextJson(ctx, WY_DIAG_CORE_ERRORS);
  WY_TEST_CHECK(Has(errors, "\"context\":"));
  const std::string present = ContextJson(ctx, WY_DIAG_CORE_PRESENT);
  WY_TEST_CHECK(Has(present, "\"stats\":"));
  const std::string window = ContextJson(ctx, WY_DIAG_CORE_WINDOW);
  WY_TEST_CHECK(Has(window, "\"window\":null"));
  const std::string input = ContextJson(ctx, WY_DIAG_CORE_INPUT);
  WY_TEST_CHECK(Has(input, "not-retained"));
  const std::string scroll = ContextJson(ctx, WY_DIAG_CORE_SCROLL);
  WY_TEST_CHECK(Has(scroll, "\"scrollables\":[]"));
  const std::string focus = ContextJson(ctx, WY_DIAG_CORE_FOCUS);
  WY_TEST_CHECK(Has(focus, "\"focused\":"));
  const std::string hover = ContextJson(ctx, WY_DIAG_CORE_HOVER);
  WY_TEST_CHECK(Has(hover, "\"pointer\":"));
  const std::string automation = ContextJson(ctx, WY_DIAG_CORE_AUTOMATION);
  MaybeDump("core_automation", automation);
  WY_TEST_CHECK(Has(automation, "\"automation_id\":\"main.save\""));
  WY_TEST_CHECK(Has(automation, "\"name\":\"activate\""));
  const std::string overlay = ContextJson(ctx, WY_DIAG_CORE_OVERLAY);
  WY_TEST_CHECK(Has(overlay, "\"category\":\"overlay\""));
  WY_TEST_CHECK(Has(overlay, "\"layer_count\":0"));
  WY_TEST_CHECK(Has(overlay, "\"scroll_lock_depth\":0"));
  WY_TEST_CHECK(Has(overlay, "\"layers\":[]"));
  const std::string motion = ContextJson(ctx, WY_DIAG_CORE_MOTION);
  WY_TEST_CHECK(Has(motion, "\"category\":\"motion\""));
  WY_TEST_CHECK(Has(motion, "\"needs_frame\":"));
  WY_TEST_CHECK(Has(motion, "\"frame_reasons\":"));
  WY_TEST_CHECK(Has(motion, "\"animations\":{\"count\":0"));
  WY_TEST_CHECK(Has(motion, "\"style_transitions\":{\"count\":0"));
  WY_TEST_CHECK(Has(motion, "\"presence\":{\"count\":0"));

  const std::string hit = [&]() {
    wy_buffer* buffer = nullptr;
    WY_TEST_CHECK_EQ(wy_context_hit_test_json(ctx, 1.0f, 1.0f, &buffer), WY_OK);
    return buffer == nullptr ? std::string() : ReadBuffer(buffer);
  }();
  WY_TEST_CHECK(Has(hit, "\"category\":\"hit_test\""));
  WY_TEST_CHECK(Has(hit, "\"path\":"));

  wy_scale_info scale_after = {};
  scale_after.struct_size = sizeof(scale_after);
  WY_TEST_CHECK_EQ(wy_context_get_scale_info(ctx, &scale_after), WY_OK);
  wy_frame_stats stats_after = {};
  stats_after.struct_size = sizeof(stats_after);
  WY_TEST_CHECK_EQ(wy_context_get_frame_stats(ctx, &stats_after), WY_OK);
  WY_TEST_CHECK_EQ(scale_after.layout_passes, scale_before.layout_passes);
  WY_TEST_CHECK_EQ(scale_after.layout_skips, scale_before.layout_skips);
  WY_TEST_CHECK_EQ(stats_after.frame_index, stats_before.frame_index);
  WY_TEST_CHECK_EQ(ContextJson(ctx, WY_DIAG_CORE_SCENE), scene);

  wy_context_destroy(ctx);
}

struct PresenceQuery {
  wy_presence_state state = {};
  bool captured = false;
};

int32_t WY_CALL CapturePresence(void* user, const wy_query_item* item) {
  auto* capture = static_cast<PresenceQuery*>(user);
  if (capture == nullptr || item == nullptr || item->data == nullptr ||
      item->data_size < sizeof(wy_presence_state)) {
    return WY_QUERY_STOP;
  }
  capture->state = *static_cast<const wy_presence_state*>(item->data);
  capture->captured = true;
  return WY_QUERY_STOP;
}

bool QueryPresence(wy_context* ctx, wy_component component, wy_presence_state* out) {
  PresenceQuery capture;
  if (wy_component_query(ctx, component, WY_QUERY_PRESENCE, nullptr, 0, CapturePresence,
                         &capture) != WY_OK ||
      !capture.captured) {
    return false;
  }
  if (out != nullptr) {
    *out = capture.state;
  }
  return true;
}

wy_component MakeButtonComponent(wy_context* ctx, wy_component parent, const char* label) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = parent;
  wy_component component = 0;
  if (wy_component_create(ctx, &desc, &component) != WY_OK) {
    return 0;
  }
  wy_component_set_str(ctx, component, WY_PROP_LABEL, label,
                       static_cast<uint32_t>(std::strlen(label)));
  return component;
}

void TestMotionSnapshotAndReplay() {
  // Live motion snapshot: active animation + presence, bounded fields.
  {
    wy_context* ctx = MakeContext();
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component button = MakeButtonComponent(ctx, wy_context_root(ctx), "motion");
      WY_TEST_CHECK(button != 0);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_ENTER_MS, 100), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_EXIT_MS, 300), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_VISIBLE, 0), WY_OK);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr), WY_OK);

      wy_animation_key keys[2] = {wy_animation_key_zero(), wy_animation_key_zero()};
      keys[0].prop = WY_PROP_OPACITY;
      keys[0].time = 0.0;
      keys[0].easing = WY_EASING_LINEAR;
      keys[0].value = wy_value_f64(1.0);
      keys[1].prop = WY_PROP_OPACITY;
      keys[1].time = 1.0;
      keys[1].easing = WY_EASING_LINEAR;
      keys[1].value = wy_value_f64(0.5);
      wy_animation_desc animation_desc = wy_animation_desc_zero();
      animation_desc.target = button;
      animation_desc.keys = keys;
      animation_desc.key_count = 2;
      animation_desc.duration_ms = 100;
      wy_animation animation = 0;
      WY_TEST_CHECK_EQ(wy_animation_create(ctx, &animation_desc, &animation), WY_OK);
      WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);

      const std::string motion = ContextJson(ctx, WY_DIAG_CORE_MOTION);
      MaybeDump("core_motion", motion);
      WY_TEST_CHECK(Has(motion, "\"category\":\"motion\""));
      WY_TEST_CHECK(Has(motion, "\"needs_frame\":true"));
      WY_TEST_CHECK(Has(motion, "\"animations\":true"));
      WY_TEST_CHECK(Has(motion, "\"presence\":true"));
      WY_TEST_CHECK(Has(motion, "\"animations\":{\"count\":1"));
      WY_TEST_CHECK(Has(motion, "\"duration_ms\":100"));
      WY_TEST_CHECK(Has(motion, "\"presence\":{\"count\":1"));
      WY_TEST_CHECK(Has(motion, "\"phase\":1"));
      WY_TEST_CHECK(Has(motion, "\"enter_ms\":100"));
      WY_TEST_CHECK(Has(motion, "\"exit_ms\":300"));
      WY_TEST_CHECK(Has(motion, "\"hide_on_exit\":true"));
      WY_TEST_CHECK(Has(motion, "\"reduced_motion\":false"));

      WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
      wy_presence_state state = {};
      WY_TEST_CHECK(QueryPresence(ctx, button, &state));
      WY_TEST_CHECK(state.phase == WY_PRESENCE_PHASE_ENTERING && state.elapsed_ms == 50.0);
      const std::string progressed = ContextJson(ctx, WY_DIAG_CORE_MOTION);
      WY_TEST_CHECK(Has(progressed, "\"elapsed_ms\":50"));

      wy_buffer* strict_buffer = nullptr;
      WY_TEST_CHECK_EQ(wy_context_snapshot_json(ctx, WY_DIAG_CORE_MOTION,
                                                WY_DIAG_SNAPSHOT_STRICT_REDACTION, &strict_buffer),
                       WY_OK);
      WY_TEST_CHECK(strict_buffer != nullptr);
      if (strict_buffer != nullptr) {
        const std::string strict = ReadBuffer(strict_buffer);
        WY_TEST_CHECK(Has(strict, "\"category\":\"motion\""));
        WY_TEST_CHECK(Has(strict, "\"presence\":{\"count\":1"));
        WY_TEST_CHECK(Has(strict, "\"mode\":\"strict\""));
      }
      WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);
      wy_context_destroy(ctx);
    }
  }

  // Destroyed animation targets invalidate their retained animation entries;
  // motion count/list/reason must exclude them consistently.
  {
    wy_context* ctx = MakeContext();
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component button = MakeButtonComponent(ctx, wy_context_root(ctx), "destroyed-anim");
      WY_TEST_CHECK(button != 0);
      wy_animation_key keys[2] = {wy_animation_key_zero(), wy_animation_key_zero()};
      keys[0].prop = WY_PROP_OPACITY;
      keys[0].time = 0.0;
      keys[0].easing = WY_EASING_LINEAR;
      keys[0].value = wy_value_f64(1.0);
      keys[1].prop = WY_PROP_OPACITY;
      keys[1].time = 1.0;
      keys[1].easing = WY_EASING_LINEAR;
      keys[1].value = wy_value_f64(0.5);
      wy_animation_desc animation_desc = wy_animation_desc_zero();
      animation_desc.target = button;
      animation_desc.keys = keys;
      animation_desc.key_count = 2;
      animation_desc.duration_ms = 100;
      wy_animation animation = 0;
      WY_TEST_CHECK_EQ(wy_animation_create(ctx, &animation_desc, &animation), WY_OK);
      WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
      const std::string live_motion = ContextJson(ctx, WY_DIAG_CORE_MOTION);
      WY_TEST_CHECK(Has(live_motion, "\"animations\":{\"count\":1"));
      WY_TEST_CHECK_EQ(wy_component_destroy(ctx, button), WY_OK);
      WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
      const std::string dead_motion = ContextJson(ctx, WY_DIAG_CORE_MOTION);
      WY_TEST_CHECK(Has(dead_motion, "\"needs_frame\":false"));
      WY_TEST_CHECK(Has(dead_motion, "\"animations\":false"));
      WY_TEST_CHECK(Has(dead_motion, "\"animations\":{\"count\":0,\"items\":[]}"));
      wy_context_destroy(ctx);
    }
  }

  // Replay determinism: identical frame dt sequences reproduce presence state
  // and motion diagnostics.
  {
    wy_context* ctx_a = MakeContext();
    wy_context* ctx_b = MakeContext();
    WY_TEST_CHECK(ctx_a != nullptr && ctx_b != nullptr);
    if (ctx_a != nullptr && ctx_b != nullptr) {
      const wy_component button_a = MakeButtonComponent(ctx_a, wy_context_root(ctx_a), "A");
      const wy_component button_b = MakeButtonComponent(ctx_b, wy_context_root(ctx_b), "B");
      for (int index = 0; index < 2; ++index) {
        wy_context* ctx = index == 0 ? ctx_a : ctx_b;
        wy_component button = index == 0 ? button_a : button_b;
        WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_ENTER_MS, 100), WY_OK);
        WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_EXIT_MS, 120), WY_OK);
        WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_VISIBLE, 0), WY_OK);
        WY_TEST_CHECK_EQ(
            wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr), WY_OK);
      }
      for (int step = 0; step < 2; ++step) {
        WY_TEST_CHECK_EQ(wy_context_frame(ctx_a, 0.04), WY_OK);
        WY_TEST_CHECK_EQ(wy_context_frame(ctx_b, 0.04), WY_OK);
        wy_presence_state state_a = {};
        wy_presence_state state_b = {};
        WY_TEST_CHECK(QueryPresence(ctx_a, button_a, &state_a));
        WY_TEST_CHECK(QueryPresence(ctx_b, button_b, &state_b));
        WY_TEST_CHECK(state_a.phase == state_b.phase && state_a.elapsed_ms == state_b.elapsed_ms &&
                      state_a.enter_ms == state_b.enter_ms && state_a.exit_ms == state_b.exit_ms);
      }
      const std::string motion_a = ContextJson(ctx_a, WY_DIAG_CORE_MOTION);
      const std::string motion_b = ContextJson(ctx_b, WY_DIAG_CORE_MOTION);
      WY_TEST_CHECK(motion_a.substr(motion_a.find("\"data\":")) ==
                    motion_b.substr(motion_b.find("\"data\":")));
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx_a, button_a, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr),
          WY_OK);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx_b, button_b, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr),
          WY_OK);
      WY_TEST_CHECK_EQ(wy_context_frame(ctx_a, 0.2), WY_OK);
      WY_TEST_CHECK_EQ(wy_context_frame(ctx_b, 0.2), WY_OK);
      wy_presence_state done_a = {};
      wy_presence_state done_b = {};
      WY_TEST_CHECK(QueryPresence(ctx_a, button_a, &done_a));
      WY_TEST_CHECK(QueryPresence(ctx_b, button_b, &done_b));
      WY_TEST_CHECK(done_a.phase == WY_PRESENCE_PHASE_HIDDEN &&
                    done_b.phase == WY_PRESENCE_PHASE_HIDDEN &&
                    done_a.elapsed_ms == done_b.elapsed_ms);
      const std::string done_motion_a = ContextJson(ctx_a, WY_DIAG_CORE_MOTION);
      const std::string done_motion_b = ContextJson(ctx_b, WY_DIAG_CORE_MOTION);
      WY_TEST_CHECK(done_motion_a.substr(done_motion_a.find("\"data\":")) ==
                    done_motion_b.substr(done_motion_b.find("\"data\":")));
      wy_context_destroy(ctx_b);
      wy_context_destroy(ctx_a);
    }
  }

  // Bounds: active presence list is capped at the shared item limit.
  {
    wy_context* ctx = MakeContext();
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const int kComponents = 1030;
      for (int index = 0; index < kComponents; ++index) {
        wy_component component = 0;
        wy_component_desc desc = wy_component_desc_zero();
        desc.type_id = WY_TYPE_CONTAINER;
        desc.parent = root;
        WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
        WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, component, WY_PROP_PRESENCE_EXIT_MS, 10), WY_OK);
        WY_TEST_CHECK_EQ(
            wy_component_invoke(ctx, component, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr),
            WY_OK);
      }
      const std::string motion = ContextJson(ctx, WY_DIAG_CORE_MOTION);
      WY_TEST_CHECK(Has(motion, "\"count\":1030"));
      WY_TEST_CHECK(Has(motion, "\"truncated\":true"));
      WY_TEST_CHECK(Has(motion, "\"frame_reasons\":{\"dirty\":true"));
      wy_context_destroy(ctx);
    }
  }

  // Bounds: active animation handle list is capped and truncation is marked.
  {
    wy_context* ctx = MakeContext();
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component button = MakeButtonComponent(ctx, wy_context_root(ctx), "anim-bounds");
      WY_TEST_CHECK(button != 0);
      wy_animation_key keys[2] = {wy_animation_key_zero(), wy_animation_key_zero()};
      keys[0].prop = WY_PROP_OPACITY;
      keys[0].time = 0.0;
      keys[0].easing = WY_EASING_LINEAR;
      keys[0].value = wy_value_f64(1.0);
      keys[1].prop = WY_PROP_OPACITY;
      keys[1].time = 1.0;
      keys[1].easing = WY_EASING_LINEAR;
      keys[1].value = wy_value_f64(0.5);
      wy_animation_desc animation_desc = wy_animation_desc_zero();
      animation_desc.target = button;
      animation_desc.keys = keys;
      animation_desc.key_count = 2;
      animation_desc.duration_ms = 100;
      for (int index = 0; index < 1030; ++index) {
        wy_animation animation = 0;
        WY_TEST_CHECK_EQ(wy_animation_create(ctx, &animation_desc, &animation), WY_OK);
      }
      const std::string motion = ContextJson(ctx, WY_DIAG_CORE_MOTION);
      WY_TEST_CHECK(Has(motion, "\"animations\":{\"count\":1030"));
      WY_TEST_CHECK(Has(motion, "\"truncated\":true"));
      wy_context_destroy(ctx);
    }
  }

  // Bounds: active style-transition target list is capped and truncation marked.
  {
    wy_context* ctx = MakeContext();
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      wy_style base = {};
      wy_style_init(&base, sizeof(base));
      base.width.kind = WY_LENGTH_PX;
      base.width.value = 8.0f;
      base.height.kind = WY_LENGTH_PX;
      base.height.value = 8.0f;
      base.opacity = 0.4f;
      base.transition_duration_ms = 10000;
      base.transition_easing = WY_EASING_LINEAR;
      base.transition_properties = WY_STYLE_TRANSITION_OPACITY;
      wy_style changed = base;
      changed.opacity = 0.9f;
      for (int index = 0; index < 1030; ++index) {
        wy_component_desc desc = wy_component_desc_zero();
        desc.type_id = WY_TYPE_BUTTON;
        desc.parent = root;
        desc.style = &base;
        wy_component component = 0;
        WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
        WY_TEST_CHECK_EQ(wy_component_set_style(ctx, component, &changed), WY_OK);
      }
      const std::string motion = ContextJson(ctx, WY_DIAG_CORE_MOTION);
      WY_TEST_CHECK(Has(motion, "\"style_transitions\":{\"count\":1030"));
      WY_TEST_CHECK(Has(motion, "\"truncated\":true"));
      wy_context_destroy(ctx);
    }
  }
}

void TestRedactionAndAutomation() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component password =
      MakeComponent(ctx, WY_TYPE_INPUT, "login.password", "Password", WY_A11Y_ROLE_TEXT_INPUT);
  WY_TEST_CHECK(password != 0);
  const wy_value secure = wy_value_bool(1);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, password, WY_PROP_SECURE, &secure), WY_OK);
  SetText(ctx, password, "hunter2-secret");

  const wy_component button =
      MakeComponent(ctx, WY_TYPE_BUTTON, "login.submit", "Sign in", WY_A11Y_ROLE_BUTTON);
  WY_TEST_CHECK(button != 0);
  const wy_component greeting =
      MakeComponent(ctx, WY_TYPE_TEXT, "greeting.text", "Greeting", WY_A11Y_ROLE_LABEL);
  WY_TEST_CHECK(greeting != 0);
  SetText(ctx, greeting, "hello");
  const wy_component scroll =
      MakeComponent(ctx, WY_TYPE_SCROLL_AREA, "page.scroll", "Page scroll", WY_A11Y_ROLE_GENERIC);
  WY_TEST_CHECK(scroll != 0);
  const wy_component radio =
      MakeComponent(ctx, WY_TYPE_RADIO, "choice.radio", "Choice", WY_A11Y_ROLE_RADIO);
  WY_TEST_CHECK(radio != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  ActivationLog log;
  wy_subscription subscription = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, button, UINT64_MAX, WY_EVENT_ACTIVATED,
                                          OnComponentEvent, &log, &subscription),
                   WY_OK);

  const std::string scene = ContextJson(ctx, WY_DIAG_CORE_SCENE);
  WY_TEST_CHECK(!Has(scene, "hunter2-secret"));
  WY_TEST_CHECK(Has(scene, "[redacted]"));
  const std::string a11y = ContextJson(ctx, WY_DIAG_CORE_A11Y);
  WY_TEST_CHECK(!Has(a11y, "hunter2-secret"));
  const std::string input = ContextJson(ctx, WY_DIAG_CORE_INPUT);
  WY_TEST_CHECK(!Has(input, "hunter2-secret"));

  const std::string by_id = QueryAutomation(ctx, "login.password", nullptr, nullptr);
  MaybeDump("automation_query_id", by_id);
  WY_TEST_CHECK(Has(by_id, "\"automation_id\":\"login.password\""));
  WY_TEST_CHECK(Has(by_id, "\"role\":\"text_input\""));
  WY_TEST_CHECK(Has(by_id, "[redacted]"));
  WY_TEST_CHECK(!Has(by_id, "hunter2-secret"));
  const std::string by_role = QueryAutomation(ctx, nullptr, "button", nullptr);
  WY_TEST_CHECK(Has(by_role, "\"automation_id\":\"login.submit\""));
  WY_TEST_CHECK(!Has(by_role, "login.password"));
  const std::string by_name = QueryAutomation(ctx, nullptr, nullptr, "Sign in");
  WY_TEST_CHECK(Has(by_name, "\"automation_id\":\"login.submit\""));
  WY_TEST_CHECK(Has(by_name, "\"id\":3,\"name\":\"activate\""));

  wy_buffer* result = nullptr;
  WY_TEST_CHECK_EQ(
      wy_context_automation_invoke_json(ctx, "login.submit", WY_ACTION_ACTIVATE, nullptr, &result),
      WY_OK);
  WY_TEST_CHECK(result != nullptr);
  const std::string invoke = ReadBuffer(result);
  WY_TEST_CHECK(Has(invoke, "\"schema\":\"wenyi.automation.result\""));
  WY_TEST_CHECK(Has(invoke, "\"name\":\"activate\""));
  WY_TEST_CHECK(Has(invoke, "\"name\":\"ok\""));
  WY_TEST_CHECK_EQ(log.activations, 1);
  WY_TEST_CHECK_EQ(log.last_event, static_cast<uint32_t>(WY_EVENT_ACTIVATED));

  const wy_value new_text = wy_value_str("updated", 7);
  result = nullptr;
  WY_TEST_CHECK_EQ(wy_context_automation_invoke_json(ctx, "greeting.text", WY_ACTION_SET_VALUE,
                                                     &new_text, &result),
                   WY_OK);
  WY_TEST_CHECK(result != nullptr);
  ReadBuffer(result);
  WY_TEST_CHECK_EQ(GetText(ctx, greeting), "updated");

  result = nullptr;
  WY_TEST_CHECK_EQ(
      wy_context_automation_invoke_json(ctx, "login.submit", WY_ACTION_FOCUS, nullptr, &result),
      WY_OK);
  WY_TEST_CHECK(result != nullptr);
  ReadBuffer(result);
  wy_value focused_value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, button, WY_PROP_FOCUSED, &focused_value), WY_OK);
  WY_TEST_CHECK(focused_value.kind == WY_VALUE_BOOL && focused_value.u64 != 0);

  const wy_value scroll_target = wy_value_f64(5.0);
  result = nullptr;
  WY_TEST_CHECK_EQ(wy_context_automation_invoke_json(ctx, "page.scroll", WY_ACTION_SCROLL_TO,
                                                     &scroll_target, &result),
                   WY_OK);
  WY_TEST_CHECK(result != nullptr);
  ReadBuffer(result);
  wy_value scroll_offset = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, scroll, WY_PROP_OFFSET, &scroll_offset), WY_OK);
  WY_TEST_CHECK(scroll_offset.kind == WY_VALUE_F64 && scroll_offset.f64 == 5.0);

  result = nullptr;
  const wy_value select_value = wy_value_bool(1);
  WY_TEST_CHECK_EQ(wy_context_automation_invoke_json(ctx, "choice.radio", WY_ACTION_SELECT,
                                                     &select_value, &result),
                   WY_OK);
  WY_TEST_CHECK(result != nullptr);
  ReadBuffer(result);
  wy_value checked_value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, radio, WY_PROP_CHECKED, &checked_value), WY_OK);
  WY_TEST_CHECK(checked_value.kind == WY_VALUE_BOOL && checked_value.u64 != 0);

  result = nullptr;
  WY_TEST_CHECK_EQ(
      wy_context_automation_invoke_json(ctx, "missing", WY_ACTION_ACTIVATE, nullptr, &result),
      WY_ERR_NOT_FOUND);
  WY_TEST_CHECK(result != nullptr);
  ReadBuffer(result);

  wy_context_destroy(ctx);
}

std::string ValueNumber(int64_t value) {
  return "{\"kind\":\"i64\",\"number\":" + std::to_string(value) + "}";
}

struct SelectorState {
  wy_store* store = nullptr;
  wy_store_slice slice = 0;
  uint64_t key = 0;
  int evaluations = 0;
};

wy_status WY_CALL ComputeCountPlusOne(void* user, wy_value* out) {
  auto* state = static_cast<SelectorState*>(user);
  if (state == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++state->evaluations;
  wy_value value = wy_value_zero();
  const wy_status status = wy_store_get(state->store, state->slice, state->key, &value);
  if (status != WY_OK) {
    return status;
  }
  *out = wy_value_i64(value.i64 + 1);
  return WY_OK;
}

struct MessageLog {
  int deliveries = 0;
  int replies = 0;
  wy_status last_reply_status = WY_OK;
};

void WY_CALL OnMessage(void* user, wy_app_window sender, wy_app_window target,
                       wy_app_message message, const wy_value* payload) {
  (void)sender;
  (void)target;
  (void)message;
  (void)payload;
  auto* log = static_cast<MessageLog*>(user);
  if (log != nullptr) {
    ++log->deliveries;
  }
}

void WY_CALL OnReply(void* user, wy_app_request request, wy_status status,
                     const wy_value* payload) {
  (void)request;
  (void)payload;
  auto* log = static_cast<MessageLog*>(user);
  if (log != nullptr) {
    ++log->replies;
    log->last_reply_status = status;
  }
}

struct TaskLog {
  int runs = 0;
  bool done = false;
};

void WY_CALL OnTask(void* user) {
  auto* log = static_cast<TaskLog*>(user);
  if (log != nullptr) {
    ++log->runs;
    log->done = true;
  }
}

int32_t WY_CALL DonePredicate(void* user) {
  const auto* log = static_cast<const TaskLog*>(user);
  return log != nullptr && log->done ? 1 : 0;
}

wy_status WY_CALL BuildHomePage(void* user, const wy_app_page_context* context,
                                wy_component* out_root) {
  (void)user;
  if (context == nullptr || out_root == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_TEXT;
  desc.parent = context->parent;
  desc.debug_name = MakeStr("page.home.root");
  wy_component root = 0;
  const wy_status status = wy_component_create(context->scene_context, &desc, &root);
  if (status == WY_OK) {
    *out_root = root;
  }
  return status;
}

void TestRuntimeSnapshotsAndWaits() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_app* app = MakeApp(ctx);
  WY_TEST_CHECK(app != nullptr);
  if (app == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  wy_store* store = wy_app_store(app);
  WY_TEST_CHECK(store != nullptr);

  // App store slice with a schema and one durable value.
  wy_store_field_desc fields[2] = {};
  fields[0].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  fields[0].key = 1;
  fields[0].value_kind = WY_VALUE_I64;
  fields[0].name = MakeStr("count");
  fields[1].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  fields[1].key = 2;
  fields[1].value_kind = WY_VALUE_UNKNOWN;
  fields[1].name = MakeStr("text");
  wy_store_slice_desc slice_desc = {};
  slice_desc.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  slice_desc.id = 0x111;
  slice_desc.scope = WY_STORE_SCOPE_APP;
  slice_desc.name = MakeStr("app.counter");
  slice_desc.fields = fields;
  slice_desc.field_count = 2;
  wy_store_slice slice = 0;
  WY_TEST_CHECK_EQ(wy_store_slice_create(store, &slice_desc, &slice), WY_OK);
  WY_TEST_CHECK_EQ(slice, 0x111);
  const wy_value initial = wy_value_i64(5);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &initial), WY_OK);
  const wy_value text_value = wy_value_str("bound", 5);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 2, &text_value), WY_OK);

  // Selector dependency and one evaluation.
  SelectorState selector_state;
  selector_state.store = store;
  selector_state.slice = slice;
  selector_state.key = 1;
  wy_selector_dep dependency = {};
  dependency.struct_size = WY_SELECTOR_DEP_MIN_SIZE;
  dependency.slice = slice;
  dependency.key = 1;
  wy_selector_desc selector_desc = {};
  selector_desc.struct_size = WY_SELECTOR_DESC_MIN_SIZE;
  selector_desc.id = 0x222;
  selector_desc.name = MakeStr("app.countPlusOne");
  selector_desc.dependencies = &dependency;
  selector_desc.dependency_count = 1;
  selector_desc.compute = ComputeCountPlusOne;
  selector_desc.user = &selector_state;
  wy_selector selector = 0;
  WY_TEST_CHECK_EQ(wy_selector_create(store, &selector_desc, &selector), WY_OK);
  wy_value selector_value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_selector_get(store, selector, &selector_value), WY_OK);
  WY_TEST_CHECK_EQ(selector_value.i64, 6);
  const int evaluations_after_get = selector_state.evaluations;

  // Reactive binding from the slice text to a native text component.
  const wy_component bound =
      MakeComponent(ctx, WY_TYPE_TEXT, "bound.text", "Bound", WY_A11Y_ROLE_LABEL);
  WY_TEST_CHECK(bound != 0);
  wy_store_binding_desc binding_desc = {};
  binding_desc.struct_size = WY_STORE_BINDING_DESC_MIN_SIZE;
  binding_desc.source_kind = WY_BINDING_SOURCE_SLICE;
  binding_desc.property = WY_PROP_TEXT;
  binding_desc.slice = slice;
  binding_desc.key = 2;
  binding_desc.component = bound;
  wy_binding binding = 0;
  WY_TEST_CHECK_EQ(wy_store_bind(store, &binding_desc, &binding), WY_OK);
  WY_TEST_CHECK_EQ(GetText(ctx, bound), "bound");

  // Runtime window and two navigation stacks.
  wy_app_window_desc window_desc = {};
  window_desc.struct_size = WY_APP_WINDOW_DESC_MIN_SIZE;
  window_desc.id = 0x333;
  window_desc.name = MakeStr("main-window");
  wy_app_window window = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &window_desc, &window), WY_OK);

  wy_store_field_desc param_fields[1] = {};
  param_fields[0].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  param_fields[0].key = 1;
  param_fields[0].value_kind = WY_VALUE_STR;
  param_fields[0].name = MakeStr("tab");
  wy_app_route_desc route_desc = {};
  route_desc.struct_size = WY_APP_ROUTE_DESC_MIN_SIZE;
  route_desc.id = 0x444;
  route_desc.path = MakeStr("/home/:tab");
  route_desc.name = MakeStr("home");
  route_desc.params = param_fields;
  route_desc.param_count = 1;
  wy_app_page_ops ops = {};
  ops.struct_size = WY_APP_PAGE_OPS_MIN_SIZE;
  ops.build = BuildHomePage;
  ops.enter = nullptr;
  route_desc.ops = &ops;
  wy_app_route route = 0;
  WY_TEST_CHECK_EQ(wy_app_route_register(app, &route_desc, &route), WY_OK);
  WY_TEST_CHECK_EQ(route, 0x444);
  const wy_str app_path = MakeStr("/home/settings");
  const wy_str window_path = MakeStr("/home/window");
  WY_TEST_CHECK_EQ(wy_app_router_navigate_path(app, app_path, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_router_navigate_path(app, window, window_path, nullptr, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_wait_for(app, WY_DIAG_WAIT_ROUTE, nullptr, nullptr, 100), WY_OK);

  // Message bus: queued message, pending request, explicit cancellation, then a
  // drain through the deterministic wait.
  MessageLog message_log;
  wy_app_message_subscription_desc sub_desc = {};
  sub_desc.struct_size = WY_APP_MESSAGE_SUBSCRIPTION_DESC_MIN_SIZE;
  sub_desc.message = 0x555;
  sub_desc.callback = OnMessage;
  sub_desc.user = &message_log;
  wy_app_message_subscription subscription = 0;
  WY_TEST_CHECK_EQ(wy_app_message_subscribe(app, &sub_desc, &subscription), WY_OK);
  const wy_value payload = wy_value_str("ping", 4);
  WY_TEST_CHECK_EQ(wy_app_message_send(app, 0, 0, 0x555, &payload), WY_OK);
  wy_app_message_request_desc request_desc = {};
  request_desc.struct_size = WY_APP_MESSAGE_REQUEST_DESC_MIN_SIZE;
  request_desc.message = 0x556;
  request_desc.reply = OnReply;
  request_desc.user = &message_log;
  wy_app_request request = 0;
  WY_TEST_CHECK_EQ(wy_app_message_request(app, &request_desc, &request), WY_OK);
  const std::string queued = AppJson(app, WY_DIAG_RUNTIME_MESSAGES);
  WY_TEST_CHECK(Has(queued, "\"kind\":\"message\""));
  WY_TEST_CHECK(Has(queued, "\"kind\":\"request\""));
  WY_TEST_CHECK(Has(queued, "\"sent\":1"));
  WY_TEST_CHECK(Has(queued, "\"requests\":1"));
  WY_TEST_CHECK_EQ(wy_app_message_cancel_request(app, request), WY_OK);
  const std::string canceled = AppJson(app, WY_DIAG_RUNTIME_MESSAGES);
  WY_TEST_CHECK(Has(canceled, "\"canceled\":1"));
  WY_TEST_CHECK_EQ(wy_app_wait_for(app, WY_DIAG_WAIT_MESSAGES, nullptr, nullptr, 1000), WY_OK);
  WY_TEST_CHECK_EQ(message_log.deliveries, 1);
  WY_TEST_CHECK_EQ(message_log.replies, 0);

  // Task queue and predicate/task completion waits.
  TaskLog task_log;
  wy_app_task task = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task(app, OnTask, &task_log, &task), WY_OK);
  const std::string queued_tasks = AppJson(app, WY_DIAG_RUNTIME_TASKS);
  WY_TEST_CHECK(Has(queued_tasks, "\"posted\":1"));
  WY_TEST_CHECK(Has(queued_tasks, "\"history\":["));
  WY_TEST_CHECK(Has(queued_tasks, "\"clock\":{"));
  WY_TEST_CHECK_EQ(wy_app_wait_for(app, WY_DIAG_WAIT_TASKS, nullptr, nullptr, 1000), WY_OK);
  WY_TEST_CHECK_EQ(task_log.runs, 1);
  const std::string completed_tasks = AppJson(app, WY_DIAG_RUNTIME_TASKS);
  WY_TEST_CHECK(Has(completed_tasks, "\"completed\":1"));

  TaskLog predicate_log;
  wy_app_task predicate_task = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task(app, OnTask, &predicate_log, &predicate_task), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_app_wait_for(app, WY_DIAG_WAIT_PREDICATE, DonePredicate, &predicate_log, 1000), WY_OK);
  WY_TEST_CHECK(predicate_log.done);
  TaskLog never_done;
  WY_TEST_CHECK_EQ(wy_app_wait_for(app, WY_DIAG_WAIT_PREDICATE, DonePredicate, &never_done, 1),
                   WY_ERR_TIMEOUT);

  // Transaction state is visible before commit and drains afterwards.
  wy_store_transaction transaction = 0;
  WY_TEST_CHECK_EQ(wy_store_transaction_begin(store, &transaction), WY_OK);
  const wy_value pending_value = wy_value_i64(9);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &pending_value), WY_OK);
  const std::string pending = AppJson(app, WY_DIAG_RUNTIME_STORES);
  WY_TEST_CHECK(Has(pending, "\"pending\":true"));
  WY_TEST_CHECK(Has(pending, "\"change_count\":1"));
  WY_TEST_CHECK_EQ(wy_store_transaction_commit(store, transaction), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_wait_for(app, WY_DIAG_WAIT_TRANSACTION, nullptr, nullptr, 100), WY_OK);
  const std::string committed = AppJson(app, WY_DIAG_RUNTIME_STORES);
  WY_TEST_CHECK(Has(committed, "\"pending\":false"));
  WY_TEST_CHECK(Has(committed, "\"version\":3"));
  WY_TEST_CHECK(Has(committed, ValueNumber(9).c_str()));

  // Layout/paint settle through the context-only wait, then through the app.
  SetText(ctx, bound, "settle-me");
  WY_TEST_CHECK_EQ(wy_context_wait_for(ctx, WY_DIAG_WAIT_LAYOUT, 1000), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_wait_for(ctx, WY_DIAG_WAIT_PAINT, 1000), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_wait_for(app, WY_DIAG_WAIT_SETTLED, nullptr, nullptr, 1000), WY_OK);

  // All runtime categories are structured, bounded and deterministic.
  const uint32_t categories[] = {
      WY_DIAG_RUNTIME_STORES,     WY_DIAG_RUNTIME_SELECTORS, WY_DIAG_RUNTIME_BINDINGS,
      WY_DIAG_RUNTIME_COMPONENTS, WY_DIAG_RUNTIME_PAGES,     WY_DIAG_RUNTIME_ROUTER,
      WY_DIAG_RUNTIME_WINDOWS,    WY_DIAG_RUNTIME_MESSAGES,  WY_DIAG_RUNTIME_TASKS,
  };
  std::string documents[sizeof(categories) / sizeof(categories[0])];
  const char* document_names[] = {"stores", "selectors", "bindings", "components", "pages",
                                  "router", "windows",   "messages", "tasks"};
  for (size_t index = 0; index < sizeof(categories) / sizeof(categories[0]); ++index) {
    documents[index] = AppJson(app, categories[index]);
    MaybeDump((std::string("runtime_") + document_names[index]).c_str(), documents[index]);
    WY_TEST_CHECK(Has(documents[index], "\"schema\":\"wenyi.runtime.snapshot\""));
    WY_TEST_CHECK(Has(documents[index], "\"schema_version\":1"));
    WY_TEST_CHECK(Has(documents[index], "\"kind\":\"runtime\""));
    WY_TEST_CHECK(Has(documents[index], "\"truncated\":false"));
  }
  WY_TEST_CHECK(Has(documents[0], "\"id\":273"));
  WY_TEST_CHECK(Has(documents[0], "\"name\":\"app.counter\""));
  WY_TEST_CHECK(Has(documents[0], "\"scope\":\"app\""));
  WY_TEST_CHECK(Has(documents[0], "\"name\":\"count\""));
  WY_TEST_CHECK(Has(documents[1], "\"id\":546"));
  WY_TEST_CHECK(Has(documents[1], "\"dependencies\":[{\"slice\":273,\"key\":1}]"));
  WY_TEST_CHECK(Has(documents[1], "\"evaluations\":"));
  WY_TEST_CHECK(Has(documents[2], "\"source\":\"slice\""));
  WY_TEST_CHECK(Has(documents[2], "\"last_applied_value\":{\"kind\":\"str\",\"text\":\"bound\"}"));
  WY_TEST_CHECK(Has(documents[3], "\"instances\":"));
  WY_TEST_CHECK(Has(documents[4], "\"route_path\":\"/home/:tab\""));
  WY_TEST_CHECK(Has(documents[4], "\"scene_context\":"));
  WY_TEST_CHECK(Has(documents[5], "\"path\":\"/home/:tab\""));
  WY_TEST_CHECK(Has(documents[5], "\"modal_stack\":"));
  WY_TEST_CHECK(Has(documents[6], "\"id\":819"));
  WY_TEST_CHECK(Has(documents[6], "\"app_store\":true"));
  WY_TEST_CHECK(Has(documents[7], "\"delivered\":1"));
  WY_TEST_CHECK(Has(documents[7], "\"canceled\":1"));
  WY_TEST_CHECK(
      Has(documents[7],
          "\"history_meta\":{\"schema\":\"wenyi.runtime.message_history\",\"schema_version\":1"));
  WY_TEST_CHECK(Has(documents[7], "\"schema\":\"wenyi.runtime.message_history\""));
  WY_TEST_CHECK(Has(documents[7], "\"event\":\"delivered\""));
  WY_TEST_CHECK(Has(documents[7], "\"event\":\"canceled\""));
  WY_TEST_CHECK(Has(documents[7], "\"status_name\":\"canceled\""));
  WY_TEST_CHECK(Has(documents[7], "\"payload_kind_name\":"));
  WY_TEST_CHECK(Has(documents[7], "\"ordering\":\"ascending-sequence\""));
  WY_TEST_CHECK(Has(documents[8], "\"posted\":2"));
  WY_TEST_CHECK(Has(documents[8], "\"completed\":2"));
  WY_TEST_CHECK(
      Has(documents[8],
          "\"history_meta\":{\"schema\":\"wenyi.runtime.task_history\",\"schema_version\":1"));
  WY_TEST_CHECK(Has(documents[8], "\"schema\":\"wenyi.runtime.task_history\""));
  WY_TEST_CHECK(Has(documents[8], "\"event\":\"started\""));
  WY_TEST_CHECK(Has(documents[8], "\"event\":\"completed\""));
  WY_TEST_CHECK(Has(documents[8], "\"status_name\":\"ok\""));
  WY_TEST_CHECK(Has(documents[8], "\"ordering\":\"ascending-sequence\""));
  // A canceled queued task records its cancellation metadata in the same ring.
  TaskLog cancel_log;
  wy_app_task cancel_task = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task(app, OnTask, &cancel_log, &cancel_task), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_cancel_task(app, cancel_task), WY_OK);
  const std::string canceled_task_doc = AppJson(app, WY_DIAG_RUNTIME_TASKS);
  WY_TEST_CHECK(Has(canceled_task_doc, "\"event\":\"canceled\""));
  WY_TEST_CHECK(Has(canceled_task_doc, "\"status_name\":\"canceled\""));
  WY_TEST_CHECK(Has(canceled_task_doc, "\"canceled\":1"));
  documents[8] = canceled_task_doc;

  // Snapshot queries do not evaluate selectors, apply bindings or mutate state.
  WY_TEST_CHECK_EQ(selector_state.evaluations, evaluations_after_get);
  WY_TEST_CHECK_EQ(GetText(ctx, bound), "settle-me");
  wy_value stored = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(store, slice, 1, &stored), WY_OK);
  WY_TEST_CHECK_EQ(stored.i64, 9);
  for (size_t index = 0; index < sizeof(categories) / sizeof(categories[0]); ++index) {
    WY_TEST_CHECK_EQ(AppJson(app, categories[index]), documents[index]);
  }
  WY_TEST_CHECK_EQ(selector_state.evaluations, evaluations_after_get);

  // Wrong-thread queries and waits are rejected without touching state.
  wy_status thread_snapshot = WY_OK;
  wy_status thread_wait = WY_OK;
  std::thread other([&]() {
    wy_buffer* buffer = nullptr;
    thread_snapshot = wy_app_snapshot_json(app, WY_DIAG_RUNTIME_STORES, &buffer);
    if (buffer != nullptr) {
      wy_buffer_release(buffer);
    }
    thread_wait = wy_app_wait_for(app, WY_DIAG_WAIT_SETTLED, nullptr, nullptr, 1);
  });
  other.join();
  WY_TEST_CHECK_EQ(thread_snapshot, WY_ERR_WRONG_THREAD);
  WY_TEST_CHECK_EQ(thread_wait, WY_ERR_WRONG_THREAD);

  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

struct RedactionState {
  wy_store* store = nullptr;
  wy_store_slice slice = 0;
  uint64_t key = 0;
};

wy_status WY_CALL ComputeSecretDerived(void* user, wy_value* out) {
  auto* state = static_cast<RedactionState*>(user);
  if (state == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  // The selector only declares a dependency on the secret field and returns a
  // derived integer. Sensitivity must propagate from the dependency.
  *out = wy_value_i64(7);
  return WY_OK;
}

std::string DebugCommand(wy_context* ctx, const std::string& json) {
  wy_buffer* buffer = nullptr;
  WY_TEST_CHECK_EQ(
      wy_context_debug_command_json(ctx, json.data(), static_cast<uint32_t>(json.size()), &buffer),
      WY_OK);
  return ReadBuffer(buffer);
}

std::string ExtractResultObject(const std::string& response) {
  const size_t key = response.find("\"result\":");
  if (key == std::string::npos) {
    return {};
  }
  size_t begin = response.find_first_not_of(" \t", key + 9);
  if (begin == std::string::npos || response[begin] != '{') {
    return {};
  }
  int depth = 0;
  bool in_string = false;
  bool escaped = false;
  for (size_t index = begin; index < response.size(); ++index) {
    const char ch = response[index];
    if (in_string) {
      if (escaped) {
        escaped = false;
      } else if (ch == '\\') {
        escaped = true;
      } else if (ch == '"') {
        in_string = false;
      }
      continue;
    }
    if (ch == '"') {
      in_string = true;
    } else if (ch == '{') {
      ++depth;
    } else if (ch == '}') {
      --depth;
      if (depth == 0) {
        return response.substr(begin, index - begin + 1);
      }
    }
  }
  return {};
}

void TestW5DRedactionAndCheckpoint() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_app* app = MakeApp(ctx);
  WY_TEST_CHECK(app != nullptr);
  if (app == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  wy_store* store = wy_app_store(app);
  WY_TEST_CHECK(store != nullptr);

  wy_store_field_desc fields[2] = {};
  fields[0].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  fields[0].key = 1;
  fields[0].value_kind = WY_VALUE_I64;
  fields[0].name = MakeStr("count");
  fields[1].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  fields[1].key = 2;
  fields[1].value_kind = WY_VALUE_STR;
  fields[1].name = MakeStr("api_token");
  wy_store_slice_desc slice_desc = {};
  slice_desc.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  slice_desc.id = 0x111;
  slice_desc.scope = WY_STORE_SCOPE_APP;
  slice_desc.name = MakeStr("app.account");
  slice_desc.fields = fields;
  slice_desc.field_count = 2;
  wy_store_slice slice = 0;
  WY_TEST_CHECK_EQ(wy_store_slice_create(store, &slice_desc, &slice), WY_OK);
  const wy_value count = wy_value_i64(42);
  const wy_value token = wy_value_str("top-secret-token", 16);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &count), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 2, &token), WY_OK);

  RedactionState selector_state;
  selector_state.store = store;
  selector_state.slice = slice;
  selector_state.key = 2;
  wy_selector_dep dependency = {};
  dependency.struct_size = WY_SELECTOR_DEP_MIN_SIZE;
  dependency.slice = slice;
  dependency.key = 2;
  wy_selector_desc selector_desc = {};
  selector_desc.struct_size = WY_SELECTOR_DESC_MIN_SIZE;
  selector_desc.id = 0x222;
  selector_desc.name = MakeStr("app.derived");
  selector_desc.dependencies = &dependency;
  selector_desc.dependency_count = 1;
  selector_desc.compute = ComputeSecretDerived;
  selector_desc.user = &selector_state;
  wy_selector selector = 0;
  WY_TEST_CHECK_EQ(wy_selector_create(store, &selector_desc, &selector), WY_OK);
  wy_value selector_value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_selector_get(store, selector, &selector_value), WY_OK);
  WY_TEST_CHECK_EQ(selector_value.i64, 7);

  const wy_component bound =
      MakeComponent(ctx, WY_TYPE_TEXT, "bound.secret", "Bound", WY_A11Y_ROLE_LABEL);
  const wy_component visible =
      MakeComponent(ctx, WY_TYPE_TEXT, "bound.public", "Public", WY_A11Y_ROLE_LABEL);
  WY_TEST_CHECK(bound != 0 && visible != 0);
  SetText(ctx, visible, "public-greeting");
  wy_store_binding_desc binding_desc = {};
  binding_desc.struct_size = WY_STORE_BINDING_DESC_MIN_SIZE;
  binding_desc.source_kind = WY_BINDING_SOURCE_SLICE;
  binding_desc.property = WY_PROP_TEXT;
  binding_desc.slice = slice;
  binding_desc.key = 2;
  binding_desc.component = bound;
  wy_binding binding = 0;
  WY_TEST_CHECK_EQ(wy_store_bind(store, &binding_desc, &binding), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);

  // Invalid annotation targets are rejected rather than silently stored.
  WY_TEST_CHECK_EQ(
      wy_diagnostics_set_value_sensitivity(app, WY_DIAG_SENSITIVE_STORE_FIELD, slice, 2, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_diagnostics_set_value_sensitivity(app, 99, slice, 2, 1),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(
      wy_diagnostics_set_value_sensitivity(app, WY_DIAG_SENSITIVE_STORE_FIELD, 0x999, 2, 1),
      WY_ERR_NOT_FOUND);

  const std::string stores = AppJson(app, WY_DIAG_RUNTIME_STORES);
  MaybeDump("w5d_stores_secret", stores);
  WY_TEST_CHECK(Has(stores, "\"sensitivity\":\"secret\""));
  WY_TEST_CHECK(Has(stores, "\"redaction\":{\"mode\":\"default\""));
  WY_TEST_CHECK(!Has(stores, "top-secret-token"));
  WY_TEST_CHECK(Has(stores, "\"number\":42"));
  const std::string selectors = AppJson(app, WY_DIAG_RUNTIME_SELECTORS);
  WY_TEST_CHECK(Has(selectors, "\"sensitive\":true"));
  WY_TEST_CHECK(Has(selectors, "\"sensitivity\":\"secret\""));
  WY_TEST_CHECK(!Has(selectors, "\"number\":7"));
  const std::string bindings = AppJson(app, WY_DIAG_RUNTIME_BINDINGS);
  WY_TEST_CHECK(Has(bindings, "\"sensitive\":true"));
  WY_TEST_CHECK(Has(bindings, "\"sensitivity\":\"secret\""));
  WY_TEST_CHECK(!Has(bindings, "top-secret-token"));
  const std::string scene = ContextJson(ctx, WY_DIAG_CORE_SCENE);
  WY_TEST_CHECK(!Has(scene, "top-secret-token"));
  WY_TEST_CHECK(Has(scene, "\"text\":\"[redacted]\""));
  WY_TEST_CHECK(Has(scene, "public-greeting"));
  const std::string display = ContextJson(ctx, WY_DIAG_CORE_DISPLAY);
  WY_TEST_CHECK(!Has(display, "top-secret-token"));
  WY_TEST_CHECK(Has(display, "public-greeting"));

  // Explicit strict mode redacts all application-authored runtime values and
  // core text while preserving stable automation identities.
  WY_TEST_CHECK_EQ(wy_diagnostics_set_redaction_mode(ctx, WY_DIAG_REDACTION_STRICT), WY_OK);
  uint32_t mode = WY_DIAG_REDACTION_DEFAULT;
  WY_TEST_CHECK_EQ(wy_diagnostics_get_redaction_mode(ctx, &mode), WY_OK);
  WY_TEST_CHECK_EQ(mode, WY_DIAG_REDACTION_STRICT);
  const std::string strict_stores = AppJson(app, WY_DIAG_RUNTIME_STORES);
  WY_TEST_CHECK(Has(strict_stores, "\"redaction\":{\"mode\":\"strict\""));
  WY_TEST_CHECK(Has(strict_stores, "\"sensitivity\":\"strict\""));
  WY_TEST_CHECK(!Has(strict_stores, "\"number\":42"));
  const std::string strict_scene = ContextJson(ctx, WY_DIAG_CORE_SCENE);
  WY_TEST_CHECK(Has(strict_scene, "\"redaction\":{\"mode\":\"strict\""));
  WY_TEST_CHECK(!Has(strict_scene, "public-greeting"));
  WY_TEST_CHECK(Has(strict_scene, "bound.public"));
  WY_TEST_CHECK_EQ(wy_diagnostics_set_redaction_mode(ctx, 7), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_diagnostics_set_redaction_mode(ctx, WY_DIAG_REDACTION_DEFAULT), WY_OK);

  // Per-call strict flags do not mutate the context-wide mode.
  {
    wy_buffer* buffer = nullptr;
    WY_TEST_CHECK_EQ(wy_app_snapshot_json_ex(app, WY_DIAG_RUNTIME_STORES,
                                             WY_DIAG_SNAPSHOT_STRICT_REDACTION, &buffer),
                     WY_OK);
    const std::string forced = ReadBuffer(buffer);
    WY_TEST_CHECK(Has(forced, "\"redaction\":{\"mode\":\"strict\""));
    WY_TEST_CHECK(!Has(forced, "\"number\":42"));
    WY_TEST_CHECK_EQ(wy_app_snapshot_json_ex(app, WY_DIAG_RUNTIME_STORES, 0x80, &buffer),
                     WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(wy_context_snapshot_json(ctx, WY_DIAG_CORE_SCENE, 0x80, &buffer),
                     WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK_EQ(wy_diagnostics_get_redaction_mode(ctx, &mode), WY_OK);
    WY_TEST_CHECK_EQ(mode, WY_DIAG_REDACTION_DEFAULT);
  }

  // Checkpoint captures redacted markers for secret values; restore refuses
  // them with WY_ERR_SECURE without mutating any live value.
  const std::string checkpoint_response = DebugCommand(ctx, "{\"command\":\"debug.checkpoint\"}");
  const std::string checkpoint = ExtractResultObject(checkpoint_response);
  WY_TEST_CHECK(Has(checkpoint, "\"schema_version\":3"));
  WY_TEST_CHECK(Has(checkpoint, "\"non_restorable\""));
  WY_TEST_CHECK(Has(checkpoint, "\"sensitivity\":\"secret\""));
  WY_TEST_CHECK(!Has(checkpoint, "top-secret-token"));
  const wy_value changed = wy_value_i64(99);
  WY_TEST_CHECK_EQ(wy_store_set(store, slice, 1, &changed), WY_OK);
  const std::string restore_response =
      DebugCommand(ctx, "{\"command\":\"debug.restore\",\"checkpoint\":" + checkpoint + "}");
  WY_TEST_CHECK(Has(restore_response, "\"ok\":false"));
  WY_TEST_CHECK(Has(restore_response, "\"status_name\":\"secure\""));
  wy_value stored = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(store, slice, 1, &stored), WY_OK);
  WY_TEST_CHECK_EQ(stored.i64, 99);

  // Watches on annotated secret state are redacted in debug.state/output.
  const std::string watch_response =
      DebugCommand(ctx,
                   "{\"command\":\"debug.watch.add\",\"label\":\"token\","
                   "\"condition\":{\"source\":\"state\",\"id\":273,\"key\":2,\"op\":\"truthy\"}}");
  WY_TEST_CHECK(Has(watch_response, "\"ok\":true"));
  WY_TEST_CHECK(Has(watch_response, "\"sensitivity\":\"secret\""));
  WY_TEST_CHECK(!Has(watch_response, "top-secret-token"));
  const std::string debug_state = DebugCommand(ctx, "{\"command\":\"debug.state\"}");
  WY_TEST_CHECK(Has(debug_state, "\"redaction\":{\"mode\":\"default\""));
  WY_TEST_CHECK(!Has(debug_state, "top-secret-token"));

  // Bundles redact annotated secrets even with the explicit store-values flag;
  // strict bundles redact all runtime value payloads and input text.
  const std::filesystem::path bundle_dir =
      std::filesystem::temp_directory_path() / "wenyi_w5d_bundle_test";
  std::error_code remove_error;
  std::filesystem::remove_all(bundle_dir, remove_error);
  wy_buffer* bundle_buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_diagnostics_bundle_write(ctx, app, bundle_dir.string().c_str(),
                                               WY_DIAG_BUNDLE_INCLUDE_STORE_VALUES, &bundle_buffer),
                   WY_OK);
  const std::string manifest = ReadBuffer(bundle_buffer);
  WY_TEST_CHECK(Has(manifest, "\"annotated_secrets\":\"redacted\""));
  {
    std::ifstream file(bundle_dir / "snapshots" / "runtime.stores.json");
    const std::string bundle_stores((std::istreambuf_iterator<char>(file)),
                                    std::istreambuf_iterator<char>());
    WY_TEST_CHECK(!Has(bundle_stores, "top-secret-token"));
    WY_TEST_CHECK(Has(bundle_stores, "\"sensitivity\":\"secret\""));
    WY_TEST_CHECK(Has(bundle_stores, "\"number\":99"));
  }
  const std::filesystem::path strict_dir =
      std::filesystem::temp_directory_path() / "wenyi_w5d_bundle_strict";
  std::filesystem::remove_all(strict_dir, remove_error);
  bundle_buffer = nullptr;
  WY_TEST_CHECK_EQ(
      wy_diagnostics_bundle_write(
          ctx, app, strict_dir.string().c_str(),
          WY_DIAG_BUNDLE_INCLUDE_STORE_VALUES | WY_DIAG_BUNDLE_STRICT_REDACTION, &bundle_buffer),
      WY_OK);
  const std::string strict_manifest = ReadBuffer(bundle_buffer);
  WY_TEST_CHECK(Has(strict_manifest, "\"mode\":\"strict\""));
  WY_TEST_CHECK(Has(strict_manifest, "\"store_values\":\"redacted-strict\""));
  WY_TEST_CHECK(Has(strict_manifest, "\"input_text\":\"redacted-strict\""));
  {
    std::ifstream file(strict_dir / "snapshots" / "runtime.stores.json");
    const std::string strict_bundle_stores((std::istreambuf_iterator<char>(file)),
                                           std::istreambuf_iterator<char>());
    WY_TEST_CHECK(!Has(strict_bundle_stores, "\"number\":99"));
    WY_TEST_CHECK(Has(strict_bundle_stores, "\"sensitivity\":\"strict\""));
  }
  std::filesystem::remove_all(bundle_dir, remove_error);
  std::filesystem::remove_all(strict_dir, remove_error);
  wy_app_destroy(app);
  wy_context_destroy(ctx);
}

std::string CompactJson(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  bool in_string = false;
  bool escaped = false;
  for (const char ch : text) {
    if (in_string) {
      out.push_back(ch);
      if (escaped) {
        escaped = false;
      } else if (ch == '\\') {
        escaped = true;
      } else if (ch == '"') {
        in_string = false;
      }
      continue;
    }
    if (ch == '"') {
      in_string = true;
      out.push_back(ch);
      continue;
    }
    if (ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') {
      continue;
    }
    out.push_back(ch);
  }
  return out;
}

void TestTreeDumpOptions() {
  wy_context* ctx = MakeContext(320, 200);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_component panel_a =
      MakeComponent(ctx, WY_TYPE_CONTAINER, "panel.a", "Panel A", WY_A11Y_ROLE_GENERIC);
  const wy_component panel_b =
      MakeComponent(ctx, WY_TYPE_CONTAINER, "panel.b", "Panel B", WY_A11Y_ROLE_GENERIC);
  auto make_child = [&](uint32_t type, wy_component parent, const char* debug_name) {
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = type;
    desc.parent = parent;
    desc.debug_name = MakeStr(debug_name);
    wy_component component = 0;
    WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
    return component;
  };
  const wy_component title_a = make_child(WY_TYPE_TEXT, panel_a, "panel.a.title");
  const wy_component inner_a = make_child(WY_TYPE_CONTAINER, panel_a, "panel.a.inner");
  const wy_component inner_label = make_child(WY_TYPE_TEXT, inner_a, "panel.a.inner.label");
  const wy_component title_b = make_child(WY_TYPE_TEXT, panel_b, "panel.b.title");
  WY_TEST_CHECK(panel_a != 0 && panel_b != 0 && title_a != 0 && inner_a != 0 && inner_label != 0 &&
                title_b != 0);
  SetText(ctx, title_a, "Alpha");
  SetText(ctx, inner_label, "Inner");
  SetText(ctx, title_b, "Beta");
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  auto dump_ex = [&](const wy_tree_dump_desc* desc) {
    wy_buffer* buffer = nullptr;
    WY_TEST_CHECK_EQ(wy_context_dump_tree_ex(ctx, desc, &buffer), WY_OK);
    return buffer == nullptr ? std::string() : ReadBuffer(buffer);
  };

  // The legacy compact dump and a default/NULL descriptor remain byte-identical.
  wy_buffer* legacy_buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_context_dump_tree(ctx, &legacy_buffer), WY_OK);
  const std::string compact = legacy_buffer == nullptr ? std::string() : ReadBuffer(legacy_buffer);
  WY_TEST_CHECK(!compact.empty());
  WY_TEST_CHECK(compact.find('\n') == std::string::npos);
  WY_TEST_CHECK_EQ(dump_ex(nullptr), compact);
  wy_tree_dump_desc desc = {};
  wy_tree_dump_desc_init(&desc);
  WY_TEST_CHECK_EQ(desc.struct_size, WY_TREE_DUMP_DESC_MIN_SIZE);
  WY_TEST_CHECK_EQ(desc.flags, 0u);
  WY_TEST_CHECK_EQ(desc.indent, 2u);
  WY_TEST_CHECK_EQ(dump_ex(&desc), compact);

  // Pretty mode is equivalent JSON with indentation; custom indent applies.
  desc.flags = WY_TREE_DUMP_PRETTY;
  const std::string pretty = dump_ex(&desc);
  WY_TEST_CHECK(pretty.find('\n') != std::string::npos);
  WY_TEST_CHECK(Has(pretty, "\n  \"root\":"));
  WY_TEST_CHECK_EQ(CompactJson(pretty), compact);
  desc.indent = 4;
  const std::string pretty_four = dump_ex(&desc);
  WY_TEST_CHECK(Has(pretty_four, "\n    \"root\":"));
  WY_TEST_CHECK_EQ(CompactJson(pretty_four), compact);
  desc.indent = 0;
  WY_TEST_CHECK_EQ(CompactJson(dump_ex(&desc)), compact);

  // Subtree dump by node handle includes the node and all descendants only.
  wy_tree_dump_desc subtree = {};
  wy_tree_dump_desc_init(&subtree);
  subtree.node = panel_a;
  const std::string subtree_json = dump_ex(&subtree);
  WY_TEST_CHECK(Has(subtree_json, ("\"root\":" + std::to_string(panel_a)).c_str()));
  WY_TEST_CHECK(Has(subtree_json, "\"debug_name\":\"panel.a\""));
  WY_TEST_CHECK(Has(subtree_json, "\"debug_name\":\"panel.a.title\""));
  WY_TEST_CHECK(Has(subtree_json, "\"debug_name\":\"panel.a.inner\""));
  WY_TEST_CHECK(Has(subtree_json, "\"debug_name\":\"panel.a.inner.label\""));
  WY_TEST_CHECK(!Has(subtree_json, "panel.b"));

  // Exact debug-name filter emits the matched subtree.
  wy_tree_dump_desc filter = {};
  wy_tree_dump_desc_init(&filter);
  filter.debug_name = "panel.a.inner";
  const std::string exact = dump_ex(&filter);
  WY_TEST_CHECK(Has(exact, "\"debug_name\":\"panel.a.inner\""));
  WY_TEST_CHECK(Has(exact, "\"debug_name\":\"panel.a.inner.label\""));
  WY_TEST_CHECK(!Has(exact, "panel.a.title"));
  WY_TEST_CHECK(!Has(exact, "panel.b"));

  // Debug-name prefix (category) filter emits every matching subtree.
  filter.debug_name = nullptr;
  filter.debug_name_prefix = "panel.";
  const std::string prefix = dump_ex(&filter);
  WY_TEST_CHECK(Has(prefix, "panel.a.title"));
  WY_TEST_CHECK(Has(prefix, "panel.a.inner.label"));
  WY_TEST_CHECK(Has(prefix, "panel.b.title"));
  WY_TEST_CHECK(!Has(prefix, "\"debug_name\":\"\""));

  // Subtree scope combines with filters: only panel.a matches inside panel_a.
  subtree.debug_name_prefix = "panel.";
  const std::string scoped = dump_ex(&subtree);
  WY_TEST_CHECK(Has(scoped, "panel.a.title"));
  WY_TEST_CHECK(!Has(scoped, "panel.b"));

  // Kind-mask filter selects text nodes only; invalid mask bits are rejected.
  filter.debug_name_prefix = nullptr;
  filter.kind_mask = 1u << WY_NODE_TEXT;
  const std::string text_only = dump_ex(&filter);
  WY_TEST_CHECK(Has(text_only, "\"kind\":\"text\""));
  WY_TEST_CHECK(Has(text_only, "panel.a.title"));
  WY_TEST_CHECK(Has(text_only, "panel.b.title"));
  WY_TEST_CHECK(!Has(text_only, "\"kind\":\"box\""));

  // Summary mode keeps concise node records with path and key styles.
  wy_tree_dump_desc summary = {};
  wy_tree_dump_desc_init(&summary);
  summary.flags = WY_TREE_DUMP_SUMMARY;
  const std::string summary_json = dump_ex(&summary);
  WY_TEST_CHECK(Has(summary_json, "\"mode\":\"summary\""));
  WY_TEST_CHECK(Has(summary_json, "\"path\":\""));
  WY_TEST_CHECK(Has(summary_json, ("#" + std::to_string(root) + "/panel.a/panel.a.title").c_str()));
  WY_TEST_CHECK(Has(summary_json, "\"kind\":\"box\""));
  WY_TEST_CHECK(Has(summary_json, "\"layout\":"));
  WY_TEST_CHECK(Has(summary_json, "\"style\":{\"display\":"));
  WY_TEST_CHECK(!Has(summary_json, "\"paint\":"));
  WY_TEST_CHECK(!Has(summary_json, "\"text_style\":"));
  WY_TEST_CHECK(summary_json.find('\n') == std::string::npos);
  summary.flags |= WY_TREE_DUMP_PRETTY;
  const std::string pretty_summary = dump_ex(&summary);
  WY_TEST_CHECK(pretty_summary.find('\n') != std::string::npos);
  WY_TEST_CHECK_EQ(CompactJson(pretty_summary), summary_json);

  // A filter with no matches succeeds with an empty node list.
  wy_tree_dump_desc no_match = {};
  wy_tree_dump_desc_init(&no_match);
  no_match.debug_name = "does.not.exist";
  const std::string empty = dump_ex(&no_match);
  WY_TEST_CHECK(Has(empty, "\"nodes\":[]"));

  // Empty name/prefix strings behave like no filter.
  wy_tree_dump_desc empty_filter = {};
  wy_tree_dump_desc_init(&empty_filter);
  empty_filter.debug_name = "";
  empty_filter.debug_name_prefix = "";
  WY_TEST_CHECK_EQ(dump_ex(&empty_filter), compact);

  // Error paths reject invalid inputs without leaking a buffer.
  wy_buffer* error_buffer = reinterpret_cast<wy_buffer*>(0x1);
  WY_TEST_CHECK_EQ(wy_context_dump_tree_ex(nullptr, nullptr, &error_buffer),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(error_buffer == nullptr);
  WY_TEST_CHECK_EQ(wy_context_dump_tree_ex(ctx, nullptr, nullptr), WY_ERR_INVALID_ARGUMENT);
  wy_tree_dump_desc invalid = {};
  wy_tree_dump_desc_init(&invalid);
  invalid.struct_size = 0;
  error_buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_context_dump_tree_ex(ctx, &invalid, &error_buffer),
                   WY_ERR_ABI_STRUCT_TOO_SMALL);
  WY_TEST_CHECK(error_buffer == nullptr);
  wy_tree_dump_desc_init(&invalid);
  invalid.flags = 1u << 20;
  WY_TEST_CHECK_EQ(wy_context_dump_tree_ex(ctx, &invalid, &error_buffer), WY_ERR_INVALID_ARGUMENT);
  wy_tree_dump_desc_init(&invalid);
  invalid.indent = 17;
  WY_TEST_CHECK_EQ(wy_context_dump_tree_ex(ctx, &invalid, &error_buffer), WY_ERR_INVALID_ARGUMENT);
  wy_tree_dump_desc_init(&invalid);
  invalid.kind_mask = 1u << 20;
  WY_TEST_CHECK_EQ(wy_context_dump_tree_ex(ctx, &invalid, &error_buffer), WY_ERR_INVALID_ARGUMENT);
  wy_tree_dump_desc_init(&invalid);
  invalid.reserved = 1;
  WY_TEST_CHECK_EQ(wy_context_dump_tree_ex(ctx, &invalid, &error_buffer), WY_ERR_INVALID_ARGUMENT);
  wy_tree_dump_desc_init(&invalid);
  invalid.node = 0xdeadbeefu;
  WY_TEST_CHECK_EQ(wy_context_dump_tree_ex(ctx, &invalid, &error_buffer), WY_ERR_INVALID_HANDLE);
  error_buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_window_dump_tree_ex(nullptr, nullptr, &error_buffer), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK(error_buffer == nullptr);

  wy_context_destroy(ctx);
}

void TestBoundsAndUnavailable() {
  wy_context* ctx = MakeContext(200, 120);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_CONTAINER;
  desc.parent = wy_context_root(ctx);
  for (int index = 0; index < 1100; ++index) {
    wy_component component = 0;
    WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
  }
  const std::string scene = ContextJson(ctx, WY_DIAG_CORE_SCENE);
  WY_TEST_CHECK(Has(scene, "\"node_count\":1101"));
  WY_TEST_CHECK(Has(scene, "\"truncated\":true"));

  const std::string long_name(700, 'x');
  const wy_component text =
      MakeComponent(ctx, WY_TYPE_TEXT, long_name.c_str(), "Long", WY_A11Y_ROLE_LABEL);
  WY_TEST_CHECK(text != 0);
  SetText(ctx, text, long_name.c_str());
  const std::string automation = ContextJson(ctx, WY_DIAG_CORE_AUTOMATION);
  WY_TEST_CHECK(Has(automation, "\"truncated\":true"));

  const std::string display = ContextJson(ctx, WY_DIAG_CORE_DISPLAY);
  WY_TEST_CHECK(Has(display, "\"available\":false"));
  WY_TEST_CHECK(Has(display, "no-committed-frame"));

  WY_TEST_CHECK_EQ(wy_context_wait_for(ctx, WY_DIAG_WAIT_MESSAGES, 0), WY_ERR_UNSUPPORTED);
  WY_TEST_CHECK_EQ(wy_context_wait_for(ctx, WY_DIAG_WAIT_SETTLED, 0), WY_ERR_TIMEOUT);
  WY_TEST_CHECK_EQ(wy_context_wait_for(ctx, WY_DIAG_WAIT_SETTLED, 1000), WY_OK);
  WY_TEST_CHECK_EQ(ContextJson(ctx, WY_DIAG_CORE_DISPLAY).find("\"available\":false"),
                   std::string::npos);

  wy_context_destroy(ctx);
}

void TestPerformanceHistory() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component box =
      MakeComponent(ctx, WY_TYPE_CONTAINER, "perf.box", "Perf box", WY_A11Y_ROLE_GENERIC);
  WY_TEST_CHECK(box != 0);
  const std::string unavailable = ContextJson(ctx, WY_DIAG_CORE_PERFORMANCE);
  WY_TEST_CHECK(Has(unavailable, "\"percentiles\":{\"available\":false"));
  WY_TEST_CHECK(Has(unavailable, "\"reason\":\"no-frame-history\""));

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const std::string perf1 = ContextJson(ctx, WY_DIAG_CORE_PERFORMANCE);
  WY_TEST_CHECK(Has(perf1, "\"percentiles\":{\"available\":true"));
  WY_TEST_CHECK(!Has(perf1, "no-frame-history"));
  WY_TEST_CHECK_EQ(FieldAfter(perf1, "\"sample_count\""), std::string("1"));
  WY_TEST_CHECK_EQ(FieldAfter(perf1, "\"capacity\""), std::string("256"));
  WY_TEST_CHECK_EQ(FieldAfter(perf1, "\"dropped\""), std::string("0"));
  WY_TEST_CHECK_EQ(FieldAfter(perf1, "\"truncated\""), std::string("false"));
  WY_TEST_CHECK_EQ(FieldAfter(perf1, "\"ordering\""), std::string("\"oldest-to-newest\""));
  WY_TEST_CHECK(Has(perf1, "\"frame\":{\"sample_count\":1,\"capacity\":256,\"dropped\":0"));
  WY_TEST_CHECK(Has(perf1, "\"present\":{\"available\":false,\"reason\":\"no-present-history\""));
  WY_TEST_CHECK(Has(perf1, "\"layout\":{\"available\":true,\"sample_count\":1,\"p50_us\":"));
  WY_TEST_CHECK(Has(perf1, "\"paint\":{\"available\":true,\"sample_count\":1,\"p50_us\":"));
  WY_TEST_CHECK(Has(perf1, "\"gpu\":{\"available\":false,\"reason\":\"capability-clear\""));
  WY_TEST_CHECK(Has(perf1, "{\"field\":\"gpu_timestamp\",\"reason\":\"capability-clear\"}"));
  WY_TEST_CHECK_EQ(ContextJson(ctx, WY_DIAG_CORE_PERFORMANCE), perf1);
  const wenyi_test::JsonSummary perf1_json = wenyi_test::ParseJsonSummary(perf1);
  WY_TEST_CHECK(perf1_json.valid && perf1_json.root_object && perf1_json.has_data_object &&
                perf1_json.has_truncated && !perf1_json.truncated);

  wy_frame_stats stats_before = {};
  stats_before.struct_size = sizeof(stats_before);
  WY_TEST_CHECK_EQ(wy_context_get_frame_stats(ctx, &stats_before), WY_OK);
  WY_TEST_CHECK_EQ(stats_before.frame_index, 1u);
  // Clean idle frames neither commit nor mutate the bounded history.
  for (int index = 0; index < 16; ++index) {
    WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.016), WY_OK);
  }
  wy_frame_stats stats_idle = {};
  stats_idle.struct_size = sizeof(stats_idle);
  WY_TEST_CHECK_EQ(wy_context_get_frame_stats(ctx, &stats_idle), WY_OK);
  WY_TEST_CHECK_EQ(stats_idle.frame_index, 1u);
  WY_TEST_CHECK_EQ(ContextJson(ctx, WY_DIAG_CORE_PERFORMANCE), perf1);

  // A requested frame commits once and records one additional sample.
  wy_context_request_frame(ctx);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.016), WY_OK);
  wy_frame_stats stats_requested = {};
  stats_requested.struct_size = sizeof(stats_requested);
  WY_TEST_CHECK_EQ(wy_context_get_frame_stats(ctx, &stats_requested), WY_OK);
  WY_TEST_CHECK_EQ(stats_requested.frame_index, 2u);
  const std::string perf2 = ContextJson(ctx, WY_DIAG_CORE_PERFORMANCE);
  WY_TEST_CHECK_EQ(FieldAfter(perf2, "\"sample_count\""), std::string("2"));

  // Strict redaction keeps the numeric performance snapshot intact and emits
  // no pointer or arbitrary text fields.
  wy_buffer* strict_buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_context_snapshot_json(ctx, WY_DIAG_CORE_PERFORMANCE,
                                            WY_DIAG_SNAPSHOT_STRICT_REDACTION, &strict_buffer),
                   WY_OK);
  const std::string strict_perf = ReadBuffer(strict_buffer);
  WY_TEST_CHECK(Has(strict_perf, "\"mode\":\"strict\""));
  WY_TEST_CHECK(Has(strict_perf, "\"available\":true"));
  WY_TEST_CHECK(!Has(strict_perf, "no-frame-history"));
  WY_TEST_CHECK(!Has(strict_perf, "0x"));
  WY_TEST_CHECK(!Has(strict_perf, "pointer"));
  const wenyi_test::JsonSummary strict_perf_json = wenyi_test::ParseJsonSummary(strict_perf);
  WY_TEST_CHECK(strict_perf_json.valid && strict_perf_json.root_object &&
                strict_perf_json.has_data_object && strict_perf_json.has_truncated &&
                !strict_perf_json.truncated);
  WY_TEST_CHECK_EQ(ContextJson(ctx, WY_DIAG_CORE_PERFORMANCE), perf2);

  // Bounded ring keeps the newest 256 samples and reports dropped/truncated.
  for (int index = 0; index < 298; ++index) {
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  }
  const std::string bounded = ContextJson(ctx, WY_DIAG_CORE_PERFORMANCE);
  WY_TEST_CHECK_EQ(FieldAfter(bounded, "\"sample_count\""), std::string("256"));
  WY_TEST_CHECK_EQ(FieldAfter(bounded, "\"capacity\""), std::string("256"));
  WY_TEST_CHECK_EQ(FieldAfter(bounded, "\"dropped\""), std::string("44"));
  WY_TEST_CHECK_EQ(FieldAfter(bounded, "\"truncated\""), std::string("true"));
  WY_TEST_CHECK(Has(bounded, "\"p50_us\":"));
  WY_TEST_CHECK(Has(bounded, "\"p95_us\":"));
  WY_TEST_CHECK(Has(bounded, "\"p99_us\":"));
  WY_TEST_CHECK(Has(bounded, "\"max_us\":"));
  WY_TEST_CHECK(Has(bounded, "\"mean_us\":"));
  WY_TEST_CHECK(Has(bounded, "\"truncated\":true"));
  const wenyi_test::JsonSummary bounded_json = wenyi_test::ParseJsonSummary(bounded);
  WY_TEST_CHECK(bounded_json.valid && bounded_json.root_object && bounded_json.has_data_object &&
                bounded_json.has_truncated && !bounded_json.truncated);
  WY_TEST_CHECK_EQ(ContextJson(ctx, WY_DIAG_CORE_PERFORMANCE), bounded);

  const std::string memory = ContextJson(ctx, WY_DIAG_CORE_MEMORY);
  WY_TEST_CHECK(Has(memory, "allocator-not-instrumented"));
  WY_TEST_CHECK(Has(memory, "no-leak-tracker"));
  WY_TEST_CHECK(Has(memory, "\"frame_history\":"));
  WY_TEST_CHECK(Has(memory, "\"frame_samples\":256"));
  WY_TEST_CHECK(Has(memory, "\"frame_dropped\":44"));
  WY_TEST_CHECK(Has(memory, "\"present_samples\":0"));

  // Identical bounded sequences produce identical history metadata/shape; only
  // raw host timing values may differ between runs.
  wy_context* first = MakeContext();
  wy_context* second = MakeContext();
  WY_TEST_CHECK(first != nullptr && second != nullptr);
  if (first != nullptr && second != nullptr) {
    for (int index = 0; index < 5; ++index) {
      WY_TEST_CHECK(wy_context_commit(first, WY_COMMIT_FORCE) != 0);
      WY_TEST_CHECK(wy_context_commit(second, WY_COMMIT_FORCE) != 0);
    }
    const std::string first_perf = ContextJson(first, WY_DIAG_CORE_PERFORMANCE);
    const std::string second_perf = ContextJson(second, WY_DIAG_CORE_PERFORMANCE);
    const char* keys[] = {"\"available\"", "\"bounded\"", "\"ordering\"", "\"sample_count\"",
                          "\"capacity\"",  "\"dropped\"", "\"truncated\""};
    for (const char* key : keys) {
      WY_TEST_CHECK_EQ(FieldAfter(first_perf, key), FieldAfter(second_perf, key));
    }
    WY_TEST_CHECK_EQ(FieldAfter(first_perf, "\"sample_count\""), std::string("5"));
    WY_TEST_CHECK(Has(first_perf, "\"present\":{\"available\":false"));
    WY_TEST_CHECK(Has(second_perf, "\"present\":{\"available\":false"));
    const wenyi_test::JsonSummary first_perf_json = wenyi_test::ParseJsonSummary(first_perf);
    const wenyi_test::JsonSummary second_perf_json = wenyi_test::ParseJsonSummary(second_perf);
    WY_TEST_CHECK(first_perf_json.valid && first_perf_json.root_object &&
                  first_perf_json.has_data_object && first_perf_json.has_truncated &&
                  !first_perf_json.truncated);
    WY_TEST_CHECK(second_perf_json.valid && second_perf_json.root_object &&
                  second_perf_json.has_data_object && second_perf_json.has_truncated &&
                  !second_perf_json.truncated);
    WY_TEST_CHECK_EQ(ContextJson(first, WY_DIAG_CORE_PERFORMANCE), first_perf);
  }
  if (first != nullptr) {
    wy_context_destroy(first);
  }
  if (second != nullptr) {
    wy_context_destroy(second);
  }
  wy_context_destroy(ctx);
}

void TestA11yRelationSnapshotFields() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component owner =
      MakeComponent(ctx, WY_TYPE_CONTAINER, "a11y.owner", "Owner", WY_A11Y_ROLE_GROUP);
  const wy_component target =
      MakeComponent(ctx, WY_TYPE_BUTTON, "a11y.target", "Target", WY_A11Y_ROLE_BUTTON);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, owner, WY_PROP_A11Y_LABELLED_BY, target), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, owner, WY_PROP_A11Y_CONTROLS, target), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, owner, WY_PROP_REQUIRED, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, owner, WY_PROP_INVALID, 1), WY_OK);
  wy_buffer* dump_buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_context_dump_a11y(ctx, &dump_buffer), WY_OK);
  const std::string dump = dump_buffer == nullptr ? std::string() : ReadBuffer(dump_buffer);
  WY_TEST_CHECK(Has(dump, ("\"labelled_by\":" + std::to_string(target)).c_str()));
  WY_TEST_CHECK(Has(dump, ("\"controls\":" + std::to_string(target)).c_str()));
  const std::string snapshot = ContextJson(ctx, WY_DIAG_CORE_A11Y);
  WY_TEST_CHECK(Has(snapshot, ("\"labelled_by\":" + std::to_string(target)).c_str()));
  WY_TEST_CHECK(Has(snapshot, ("\"controls\":" + std::to_string(target)).c_str()));
  WY_TEST_CHECK(Has(snapshot, "\"active_descendant\":0"));
  wy_context_destroy(ctx);
}

}  // namespace

int main() {
  TestDiagnosticsIdentity();
  TestCoreSnapshotsAndNonMutation();
  TestPerformanceHistory();
  TestMotionSnapshotAndReplay();
  TestA11yRelationSnapshotFields();
  TestRedactionAndAutomation();
  TestRuntimeSnapshotsAndWaits();
  TestW5DRedactionAndCheckpoint();
  TestTreeDumpOptions();
  TestBoundsAndUnavailable();
  if (wenyi_test::Failures() != 0) {
    std::cerr << "wenyi_diagnostics: " << wenyi_test::Failures() << " failure(s)\n";
    return 1;
  }
  std::cout << "wenyi_diagnostics: all checks passed\n";
  return 0;
}
