// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// C-ABI-only W5B coverage: cooperative pause/step, breakpoints, watches,
// checkpoint/restore, deterministic replay, structured diff, bundle redaction,
// native stack/error context and the versioned JSONL command protocol.
#include "test_harness.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

namespace {

wy_str MakeStr(const char* text) {
  wy_str value = {};
  value.len = static_cast<uint32_t>(std::strlen(text));
  value.flags = WY_STR_BORROWED;
  value.data = text;
  return value;
}

#if defined(_WIN32)
void SetCrashMinidumpEnv(const char* value) { _putenv_s("WENYI_CRASH_MINIDUMP", value); }
#endif

std::string ReadBuffer(wy_buffer* buffer);

wy_context* MakeContext(uint32_t width = 320, uint32_t height = 200) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = static_cast<int32_t>(width);
  config.height = static_cast<int32_t>(height);
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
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
  if (buffer == nullptr) {
    return {};
  }
  uint32_t size = 0;
  const char* data = wy_buffer_data(buffer, &size);
  std::string text(data == nullptr ? "" : data, size);
  wy_buffer_release(buffer);
  return text;
}

std::string ContextJson(wy_context* ctx, uint32_t category) {
  wy_buffer* buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_context_snapshot_json(ctx, category, 0, &buffer), WY_OK);
  return ReadBuffer(buffer);
}

std::string AppJson(wy_app* app, uint32_t category) {
  wy_buffer* buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_app_snapshot_json(app, category, &buffer), WY_OK);
  return ReadBuffer(buffer);
}

int g_crash_anchor = 0;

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

bool SnapshotsEqual(const std::string& before, const std::string& after) {
  wy_diff_desc desc = {};
  desc.struct_size = WY_DIFF_DESC_MIN_SIZE;
  desc.before_json = before.c_str();
  desc.before_size = static_cast<uint32_t>(before.size());
  desc.after_json = after.c_str();
  desc.after_size = static_cast<uint32_t>(after.size());
  const char* ignore = "/context/scene_serial";
  desc.ignore_paths = &ignore;
  desc.ignore_count = 1;
  wy_buffer* buffer = nullptr;
  if (wy_diagnostics_diff_json(&desc, &buffer) != WY_OK) {
    return false;
  }
  return Has(ReadBuffer(buffer), "\"equal\":true");
}

wy_component MakeComponent(wy_context* ctx, uint32_t type, const char* debug_name, const char* name,
                           int32_t role) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = type;
  desc.parent = wy_context_root(ctx);
  desc.debug_name = MakeStr(debug_name);
  desc.a11y_name = MakeStr(name);
  desc.a11y_role = role;
  wy_component component = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
  return component;
}

std::string Command(wy_context* ctx, const std::string& json) {
  wy_buffer* buffer = nullptr;
  const wy_status status =
      wy_context_debug_command_json(ctx, json.data(), static_cast<uint32_t>(json.size()), &buffer);
  WY_TEST_CHECK_EQ(status, WY_OK);
  return ReadBuffer(buffer);
}

// Extracts the balanced object/array following "result": from a response.
std::string ExtractResult(const std::string& response) {
  const size_t key = response.find("\"result\":");
  if (key == std::string::npos) {
    return {};
  }
  size_t begin = response.find_first_not_of(" \t", key + 9);
  if (begin == std::string::npos || (response[begin] != '{' && response[begin] != '[')) {
    return {};
  }
  const char open = response[begin];
  const char close = open == '{' ? '}' : ']';
  int depth = 0;
  bool in_string = false;
  bool escaped = false;
  for (size_t index = begin; index < response.size(); ++index) {
    const char character = response[index];
    if (in_string) {
      if (escaped) {
        escaped = false;
      } else if (character == '\\') {
        escaped = true;
      } else if (character == '"') {
        in_string = false;
      }
      continue;
    }
    if (character == '"') {
      in_string = true;
      continue;
    }
    if (character == open) {
      ++depth;
    } else if (character == close) {
      --depth;
      if (depth == 0) {
        return response.substr(begin, index - begin + 1);
      }
    }
  }
  return {};
}

struct Runtime {
  wy_context* ctx = nullptr;
  wy_app* app = nullptr;
  wy_store* store = nullptr;
  wy_store_slice slice = 0;
  wy_component text = 0;
  wy_component button = 0;
  wy_component password = 0;
  wy_app_window window = 0;
  uint64_t key = 1;
  int task_runs = 0;
  int messages = 0;
};

void WY_CALL OnMessage(void* user, wy_app_window sender, wy_app_window target,
                       wy_app_message message, const wy_value* payload) {
  (void)sender;
  (void)target;
  (void)message;
  (void)payload;
  auto* runtime = static_cast<Runtime*>(user);
  if (runtime != nullptr) {
    ++runtime->messages;
  }
}

void WY_CALL OnTask(void* user) {
  auto* runtime = static_cast<Runtime*>(user);
  if (runtime != nullptr) {
    ++runtime->task_runs;
  }
}

wy_status WY_CALL BuildPage(void* user, const wy_app_page_context* page, wy_component* out_root) {
  (void)user;
  if (page == nullptr || out_root == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_TEXT;
  desc.parent = page->parent;
  desc.debug_name = MakeStr("page.root");
  wy_component root = 0;
  const wy_status status = wy_component_create(page->scene_context, &desc, &root);
  if (status == WY_OK) {
    *out_root = root;
  }
  return status;
}

bool BuildRuntime(Runtime* runtime) {
  runtime->ctx = MakeContext();
  if (runtime->ctx == nullptr) {
    return false;
  }
  runtime->text =
      MakeComponent(runtime->ctx, WY_TYPE_TEXT, "greeting.text", "Greeting", WY_A11Y_ROLE_LABEL);
  runtime->button =
      MakeComponent(runtime->ctx, WY_TYPE_BUTTON, "action.save", "Save", WY_A11Y_ROLE_BUTTON);
  runtime->password = MakeComponent(runtime->ctx, WY_TYPE_INPUT, "login.password", "Password",
                                    WY_A11Y_ROLE_TEXT_INPUT);
  if (runtime->text == 0 || runtime->button == 0 || runtime->password == 0) {
    return false;
  }
  wy_component_set_str(runtime->ctx, runtime->text, WY_PROP_TEXT, "hello", 5);
  wy_component_set_str(runtime->ctx, runtime->button, WY_PROP_TEXT, "Save", 4);
  wy_style button_style = {};
  wy_style_init(&button_style, sizeof(button_style));
  button_style.width.kind = WY_LENGTH_PX;
  button_style.width.value = 88.0f;
  button_style.height.kind = WY_LENGTH_PX;
  button_style.height.value = 32.0f;
  wy_component_set_style(runtime->ctx, runtime->button, &button_style);
  const wy_value secure = wy_value_bool(1);
  wy_component_set(runtime->ctx, runtime->password, WY_PROP_SECURE, &secure);
  wy_component_set_str(runtime->ctx, runtime->password, WY_PROP_TEXT, "hunter2-secret", 14);
  if (wy_context_commit(runtime->ctx, WY_COMMIT_FORCE) == 0) {
    return false;
  }
  runtime->app = MakeApp(runtime->ctx);
  if (runtime->app == nullptr) {
    return false;
  }
  runtime->store = wy_app_store(runtime->app);
  wy_store_field_desc fields[2] = {};
  fields[0].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  fields[0].key = 1;
  fields[0].value_kind = WY_VALUE_I64;
  fields[0].name = MakeStr("count");
  fields[1].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  fields[1].key = 2;
  fields[1].value_kind = WY_VALUE_STR;
  fields[1].name = MakeStr("label");
  wy_store_slice_desc slice_desc = {};
  slice_desc.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  slice_desc.id = 0x111;
  slice_desc.scope = WY_STORE_SCOPE_APP;
  slice_desc.name = MakeStr("app.counter");
  slice_desc.fields = fields;
  slice_desc.field_count = 2;
  WY_TEST_CHECK_EQ(wy_store_slice_create(runtime->store, &slice_desc, &runtime->slice), WY_OK);
  const wy_value count = wy_value_i64(5);
  WY_TEST_CHECK_EQ(wy_store_set(runtime->store, runtime->slice, 1, &count), WY_OK);
  const wy_value label = wy_value_str("visible-secret", 14);
  WY_TEST_CHECK_EQ(wy_store_set(runtime->store, runtime->slice, 2, &label), WY_OK);

  wy_store_binding_desc binding_desc = {};
  binding_desc.struct_size = WY_STORE_BINDING_DESC_MIN_SIZE;
  binding_desc.source_kind = WY_BINDING_SOURCE_SLICE;
  binding_desc.property = WY_PROP_TEXT;
  binding_desc.slice = runtime->slice;
  binding_desc.key = 2;
  binding_desc.component = runtime->text;
  wy_binding binding = 0;
  WY_TEST_CHECK_EQ(wy_store_bind(runtime->store, &binding_desc, &binding), WY_OK);

  wy_app_window_desc window_desc = {};
  window_desc.struct_size = WY_APP_WINDOW_DESC_MIN_SIZE;
  window_desc.id = 0x333;
  window_desc.name = MakeStr("main-window");
  WY_TEST_CHECK_EQ(wy_app_window_register(runtime->app, &window_desc, &runtime->window), WY_OK);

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
  ops.build = BuildPage;
  route_desc.ops = &ops;
  wy_app_route route = 0;
  WY_TEST_CHECK_EQ(wy_app_route_register(runtime->app, &route_desc, &route), WY_OK);
  const wy_str path = MakeStr("/home/debug");
  WY_TEST_CHECK_EQ(wy_app_router_navigate_path(runtime->app, path, nullptr, 0), WY_OK);

  wy_app_message_subscription_desc sub_desc = {};
  sub_desc.struct_size = WY_APP_MESSAGE_SUBSCRIPTION_DESC_MIN_SIZE;
  sub_desc.message = 0x555;
  sub_desc.callback = OnMessage;
  sub_desc.user = runtime;
  wy_app_message_subscription subscription = 0;
  WY_TEST_CHECK_EQ(wy_app_message_subscribe(runtime->app, &sub_desc, &subscription), WY_OK);
  return true;
}

void DestroyRuntime(Runtime* runtime) {
  if (runtime->app != nullptr) {
    wy_app_destroy(runtime->app);
    runtime->app = nullptr;
  }
  if (runtime->ctx != nullptr) {
    wy_context_destroy(runtime->ctx);
    runtime->ctx = nullptr;
  }
}

void TestIdentityAndProtocol() {
  WY_TEST_CHECK_EQ(wy_diagnostics_schema_version(), 1u);
  WY_TEST_CHECK_EQ(WY_DEBUG_PROTOCOL_VERSION, 1u);

  Runtime runtime;
  WY_TEST_CHECK(BuildRuntime(&runtime));
  if (runtime.ctx == nullptr) {
    return;
  }
  const std::string info = Command(runtime.ctx, "{\"id\":1,\"command\":\"info\"}");
  WY_TEST_CHECK(Has(info, "\"schema\":\"wenyi.debug.response\""));
  WY_TEST_CHECK(Has(info, "\"ok\":true"));
  WY_TEST_CHECK(Has(info, "\"debug_protocol\""));
  WY_TEST_CHECK(Has(info, "\"environment\""));
  WY_TEST_CHECK(Has(info, "\"step_kinds\""));
  const std::string state = Command(runtime.ctx, "{\"id\":2,\"command\":\"debug.state\"}");
  WY_TEST_CHECK(Has(state, "\"schema\":\"wenyi.debug.state\""));
  WY_TEST_CHECK(Has(state, "\"paused\":false"));
  const std::string scene = Command(
      runtime.ctx, "{\"id\":3,\"command\":\"snapshot\",\"kind\":\"core\",\"category\":\"scene\"}");
  WY_TEST_CHECK(Has(scene, "\"schema\":\"wenyi.core.snapshot\""));
  WY_TEST_CHECK(Has(scene, "\"debug_name\":\"greeting.text\""));
  const std::string performance =
      Command(runtime.ctx,
              "{\"id\":3,\"command\":\"snapshot\",\"kind\":\"core\",\"category\":\"performance\"}");
  WY_TEST_CHECK(Has(performance, "\"schema\":\"wenyi.core.snapshot\""));
  WY_TEST_CHECK(Has(performance, "\"category\":\"performance\""));
  WY_TEST_CHECK(Has(performance, "\"available\":true"));
  WY_TEST_CHECK(!Has(performance, "no-frame-history"));
  WY_TEST_CHECK(Has(performance, "\"sample_count\":1"));
  WY_TEST_CHECK(Has(performance, "\"p50_us\":"));
  WY_TEST_CHECK(Has(performance, "\"layout\":{\"available\":true,\"sample_count\":1"));
  WY_TEST_CHECK(Has(performance, "\"paint\":{\"available\":true,\"sample_count\":1"));
  const wenyi_test::JsonSummary performance_response_json =
      wenyi_test::ParseJsonSummary(performance);
  WY_TEST_CHECK(performance_response_json.valid && performance_response_json.root_object);
  const std::string performance_result = ExtractResult(performance);
  const wenyi_test::JsonSummary performance_result_json =
      wenyi_test::ParseJsonSummary(performance_result);
  WY_TEST_CHECK(performance_result_json.valid && performance_result_json.root_object &&
                performance_result_json.has_data_object && performance_result_json.has_truncated &&
                !performance_result_json.truncated);
  {
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_CONTAINER;
    desc.parent = wy_context_root(runtime.ctx);
    wy_component a11y_owner = 0;
    wy_component a11y_target = 0;
    WY_TEST_CHECK_EQ(wy_component_create(runtime.ctx, &desc, &a11y_owner), WY_OK);
    desc.type_id = WY_TYPE_BUTTON;
    WY_TEST_CHECK_EQ(wy_component_create(runtime.ctx, &desc, &a11y_target), WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_set_handle(runtime.ctx, a11y_owner, WY_PROP_A11Y_LABELLED_BY, a11y_target),
        WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_bool(runtime.ctx, a11y_owner, WY_PROP_INVALID, 1), WY_OK);
    const std::string a11y = Command(
        runtime.ctx, "{\"id\":3,\"command\":\"snapshot\",\"kind\":\"core\",\"category\":\"a11y\"}");
    WY_TEST_CHECK(Has(a11y, "\"schema\":\"wenyi.core.snapshot\""));
    WY_TEST_CHECK(Has(a11y, "\"category\":\"a11y\""));
    WY_TEST_CHECK(Has(a11y, ("\"labelled_by\":" + std::to_string(a11y_target)).c_str()));
    WY_TEST_CHECK(Has(a11y, "\"active_descendant\":0"));
  }
  const std::string motion = Command(
      runtime.ctx, "{\"id\":3,\"command\":\"snapshot\",\"kind\":\"core\",\"category\":\"motion\"}");
  WY_TEST_CHECK(Has(motion, "\"schema\":\"wenyi.core.snapshot\""));
  WY_TEST_CHECK(Has(motion, "\"category\":\"motion\""));
  WY_TEST_CHECK(Has(motion, "\"frame_reasons\":"));
  WY_TEST_CHECK(Has(motion, "\"presence\":{\"count\":0"));
  {
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_CONTAINER;
    desc.parent = wy_context_root(runtime.ctx);
    wy_component active_presence = 0;
    WY_TEST_CHECK_EQ(wy_component_create(runtime.ctx, &desc, &active_presence), WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_set_i64(runtime.ctx, active_presence, WY_PROP_PRESENCE_EXIT_MS, 50), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(runtime.ctx, active_presence, WY_ACTION_PRESENCE_HIDE,
                                         nullptr, 0, nullptr),
                     WY_OK);
    const std::string active_motion =
        Command(runtime.ctx,
                "{\"id\":3,\"command\":\"snapshot\",\"kind\":\"core\",\"category\":\"motion\"}");
    WY_TEST_CHECK(Has(active_motion, "\"category\":\"motion\""));
    WY_TEST_CHECK(Has(active_motion, "\"presence\":{\"count\":1"));
    WY_TEST_CHECK(Has(active_motion, "\"phase\":3"));
    WY_TEST_CHECK_EQ(wy_component_destroy(runtime.ctx, active_presence), WY_OK);
  }
  const std::string stores =
      Command(runtime.ctx,
              "{\"id\":4,\"command\":\"snapshot\",\"kind\":\"runtime\",\"category\":\"stores\"}");
  WY_TEST_CHECK(Has(stores, "\"schema\":\"wenyi.runtime.snapshot\""));
  WY_TEST_CHECK(Has(stores, "\"name\":\"app.counter\""));
  const std::string bad = Command(runtime.ctx, "{\"id\":5,\"command\":\"missing.command\"}");
  WY_TEST_CHECK(Has(bad, "\"ok\":false"));
  WY_TEST_CHECK(Has(bad, "\"status_name\":\"not_found\""));
  const std::string malformed = Command(runtime.ctx, "{not json");
  WY_TEST_CHECK(Has(malformed, "\"ok\":false"));
  WY_TEST_CHECK(Has(malformed, "\"schema\":\"wenyi.debug.response\""));
  {
    wy_buffer* buffer = nullptr;
    WY_TEST_CHECK_EQ(wy_app_debug_command_json(runtime.app,
                                               "{\"command\":\"snapshot\",\"kind\":\"runtime\","
                                               "\"category\":\"stores\"}",
                                               0, &buffer),
                     WY_OK);
    const std::string app_response = ReadBuffer(buffer);
    WY_TEST_CHECK(Has(app_response, "\"ok\":true"));
    WY_TEST_CHECK(Has(app_response, "\"schema\":\"wenyi.runtime.snapshot\""));
  }

  wy_status wrong_thread = WY_OK;
  std::thread other([&]() {
    wy_buffer* buffer = nullptr;
    wrong_thread =
        wy_context_debug_command_json(runtime.ctx, "{\"command\":\"debug.state\"}", 0, &buffer);
    if (buffer != nullptr) {
      wy_buffer_release(buffer);
    }
  });
  other.join();
  WY_TEST_CHECK_EQ(wrong_thread, WY_ERR_WRONG_THREAD);
  DestroyRuntime(&runtime);
}

void TestPauseStepAndBreakpoints() {
  Runtime runtime;
  WY_TEST_CHECK(BuildRuntime(&runtime));
  if (runtime.ctx == nullptr) {
    return;
  }
  const wy_frame_id frame_before = wy_context_commit(runtime.ctx, WY_COMMIT_FORCE);
  WY_TEST_CHECK(frame_before != 0);
  wy_component_set_str(runtime.ctx, runtime.text, WY_PROP_TEXT, "dirty-before-pause", 17);
  WY_TEST_CHECK(Has(Command(runtime.ctx, "{\"command\":\"debug.pause\"}"), "\"paused\":true"));
  WY_TEST_CHECK_EQ(wy_context_commit(runtime.ctx, WY_COMMIT_FORCE), 0);
  WY_TEST_CHECK_EQ(wy_context_wait_for(runtime.ctx, WY_DIAG_WAIT_LAYOUT, 100), WY_ERR_BUSY);
  const std::string step = Command(runtime.ctx, "{\"command\":\"debug.step\",\"kind\":\"frame\"}");
  WY_TEST_CHECK(Has(step, "\"stepped\":true"));
  WY_TEST_CHECK(Has(step, "\"kind\":\"frame\""));
  WY_TEST_CHECK_EQ(wy_context_commit(runtime.ctx, WY_COMMIT_FORCE), 0);

  // Injected input is deferred while paused and released by one event step.
  const std::string events_before = [&]() {
    wy_buffer* buffer = nullptr;
    WY_TEST_CHECK_EQ(wy_context_dump_events(runtime.ctx, &buffer), WY_OK);
    return ReadBuffer(buffer);
  }();
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(runtime.ctx, WY_EVENT_POINTER_DOWN, 10, 10, 1), WY_OK);
  const std::string queued = Command(runtime.ctx, "{\"command\":\"debug.state\"}");
  WY_TEST_CHECK(Has(queued, "\"pending_inputs\":1"));
  const std::string event_step =
      Command(runtime.ctx, "{\"command\":\"debug.step\",\"kind\":\"event\"}");
  WY_TEST_CHECK(Has(event_step, "\"stepped\":true"));
  const std::string events_after = [&]() {
    wy_buffer* buffer = nullptr;
    WY_TEST_CHECK_EQ(wy_context_dump_events(runtime.ctx, &buffer), WY_OK);
    return ReadBuffer(buffer);
  }();
  WY_TEST_CHECK(events_after.size() > events_before.size());
  WY_TEST_CHECK(Has(Command(runtime.ctx, "{\"command\":\"debug.resume\"}"), "\"paused\":false"));

  // Component breakpoint: the chain match covers the button's text child.
  Command(runtime.ctx,
          "{\"command\":\"debug.breakpoint.add\",\"domain\":\"component\",\"target\":" +
              std::to_string(runtime.button) + "}");
  const wy_rect layout = wy_node_get_layout(runtime.ctx, runtime.button);
  WY_TEST_CHECK(layout.w > 0.0f && layout.h > 0.0f);
  WY_TEST_CHECK_EQ(
      wy_context_inject_pointer(runtime.ctx, WY_EVENT_POINTER_DOWN, layout.x + layout.w * 0.5f,
                                layout.y + layout.h * 0.5f, 1),
      WY_OK);
  const std::string component_stop = Command(runtime.ctx, "{\"command\":\"debug.state\"}");
  WY_TEST_CHECK(Has(component_stop, "\"paused\":true"));
  WY_TEST_CHECK(Has(component_stop, "\"domain\":\"component\""));
  Command(runtime.ctx, "{\"command\":\"debug.resume\"}");
  Command(runtime.ctx, "{\"command\":\"debug.breakpoint.clear\"}");

  // State breakpoint and watch.
  Command(runtime.ctx,
          "{\"command\":\"debug.breakpoint.add\",\"domain\":\"state\",\"target\":273,\"key\":1,"
          "\"condition\":{\"source\":\"state\",\"id\":273,\"key\":1,\"op\":\"eq\",\"value\":9}}");
  const std::string watch = Command(runtime.ctx,
                                    "{\"command\":\"debug.watch.add\",\"label\":\"count\","
                                    "\"condition\":{\"source\":\"state\",\"id\":273,\"key\":1}}");
  WY_TEST_CHECK(Has(watch, "\"watch\""));
  const wy_value nine = wy_value_i64(9);
  WY_TEST_CHECK_EQ(wy_store_set(runtime.store, runtime.slice, 1, &nine), WY_OK);
  const std::string state_stop = Command(runtime.ctx, "{\"command\":\"debug.state\"}");
  WY_TEST_CHECK(Has(state_stop, "\"paused\":true"));
  WY_TEST_CHECK(Has(state_stop, "\"domain\":\"state\""));
  const std::string watches = Command(runtime.ctx, "{\"command\":\"debug.watch.list\"}");
  WY_TEST_CHECK(Has(watches, "\"samples\":"));
  WY_TEST_CHECK(Has(watches, "\"last_value\""));
  Command(runtime.ctx, "{\"command\":\"debug.resume\"}");
  Command(runtime.ctx, "{\"command\":\"debug.breakpoint.clear\"}");

  // Message breakpoint.
  Command(runtime.ctx,
          "{\"command\":\"debug.breakpoint.add\",\"domain\":\"message\",\"target\":1365}");
  const wy_value payload = wy_value_str("ping", 4);
  WY_TEST_CHECK_EQ(wy_app_message_send(runtime.app, 0, 0, 0x555, &payload), WY_OK);
  uint32_t delivered = 0;
  WY_TEST_CHECK_EQ(wy_app_pump_messages(runtime.app, 4, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1u);
  WY_TEST_CHECK_EQ(runtime.messages, 1);
  WY_TEST_CHECK(Has(Command(runtime.ctx, "{\"command\":\"debug.state\"}"), "\"paused\":true"));
  Command(runtime.ctx, "{\"command\":\"debug.resume\"}");
  Command(runtime.ctx, "{\"command\":\"debug.breakpoint.clear\"}");

  // Task breakpoint.
  wy_app_task task = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task(runtime.app, OnTask, &runtime, &task), WY_OK);
  Command(runtime.ctx, "{\"command\":\"debug.breakpoint.add\",\"domain\":\"task\",\"target\":" +
                           std::to_string(task) + "}");
  uint32_t ran = 0;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(runtime.app, 4, &ran), WY_OK);
  WY_TEST_CHECK_EQ(ran, 1u);
  WY_TEST_CHECK_EQ(runtime.task_runs, 1);
  WY_TEST_CHECK(Has(Command(runtime.ctx, "{\"command\":\"debug.state\"}"), "\"paused\":true"));
  Command(runtime.ctx, "{\"command\":\"debug.resume\"}");
  Command(runtime.ctx, "{\"command\":\"debug.breakpoint.clear\"}");

  // Step message/task/completion commands drive exactly one unit while paused.
  Command(runtime.ctx, "{\"command\":\"debug.pause\"}");
  const wy_value step_payload = wy_value_str("step", 4);
  WY_TEST_CHECK_EQ(wy_app_message_send(runtime.app, 0, 0, 0x555, &step_payload), WY_OK);
  const std::string message_step =
      Command(runtime.ctx, "{\"command\":\"debug.step\",\"kind\":\"message\"}");
  WY_TEST_CHECK(Has(message_step, "\"stepped\":true"));
  WY_TEST_CHECK(Has(Command(runtime.ctx, "{\"command\":\"debug.state\"}"), "\"paused\":true"));
  Command(runtime.ctx, "{\"command\":\"debug.resume\"}");

  wy_app_task stepped_task = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task(runtime.app, OnTask, &runtime, &stepped_task), WY_OK);
  Command(runtime.ctx, "{\"command\":\"debug.pause\"}");
  const std::string task_step =
      Command(runtime.ctx, "{\"command\":\"debug.step\",\"kind\":\"task\"}");
  WY_TEST_CHECK(Has(task_step, "\"stepped\":true"));
  Command(runtime.ctx, "{\"command\":\"debug.resume\"}");

  wy_app_task completion_task = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task(runtime.app, OnTask, &runtime, &completion_task), WY_OK);
  Command(runtime.ctx, "{\"command\":\"debug.pause\"}");
  const std::string completion_step =
      Command(runtime.ctx, "{\"command\":\"debug.step\",\"kind\":\"task_completion\"}");
  WY_TEST_CHECK(Has(completion_step, "\"stepped\":true"));
  Command(runtime.ctx, "{\"command\":\"debug.resume\"}");

  // Route/page and window boundaries use the same pause flag.
  Command(runtime.ctx, "{\"command\":\"debug.breakpoint.add\",\"domain\":\"route\",\"target\":0}");
  const wy_str route_path = MakeStr("/home/next");
  WY_TEST_CHECK_EQ(wy_app_router_navigate_path(runtime.app, route_path, nullptr, 0), WY_OK);
  const std::string route_stop = Command(runtime.ctx, "{\"command\":\"debug.state\"}");
  WY_TEST_CHECK(Has(route_stop, "\"domain\":\"route\""));
  Command(runtime.ctx, "{\"command\":\"debug.resume\"}");
  Command(runtime.ctx, "{\"command\":\"debug.breakpoint.clear\"}");
  Command(runtime.ctx, "{\"command\":\"debug.breakpoint.add\",\"domain\":\"window\",\"target\":0}");
  WY_TEST_CHECK_EQ(wy_app_window_request_focus(runtime.app, runtime.window), WY_OK);
  const std::string window_stop = Command(runtime.ctx, "{\"command\":\"debug.state\"}");
  WY_TEST_CHECK(Has(window_stop, "\"domain\":\"window\""));
  Command(runtime.ctx, "{\"command\":\"debug.resume\"}");
  Command(runtime.ctx, "{\"command\":\"debug.breakpoint.clear\"}");
  DestroyRuntime(&runtime);
}

void TestCheckpointRestore() {
  Runtime runtime;
  WY_TEST_CHECK(BuildRuntime(&runtime));
  if (runtime.ctx == nullptr) {
    return;
  }
  const wy_value five = wy_value_i64(5);
  WY_TEST_CHECK_EQ(wy_store_set(runtime.store, runtime.slice, 1, &five), WY_OK);
  const std::string checkpoint_response =
      Command(runtime.ctx, "{\"command\":\"debug.checkpoint\"}");
  const std::string checkpoint = ExtractResult(checkpoint_response);
  WY_TEST_CHECK(Has(checkpoint, "\"schema\":\"wenyi.state.checkpoint\""));
  WY_TEST_CHECK(Has(checkpoint, "\"stores\""));
  WY_TEST_CHECK(Has(checkpoint, "\"safe_subset\"") == false);
  const wy_value nine = wy_value_i64(9);
  WY_TEST_CHECK_EQ(wy_store_set(runtime.store, runtime.slice, 1, &nine), WY_OK);
  const std::string restore =
      Command(runtime.ctx, "{\"command\":\"debug.restore\",\"checkpoint\":" + checkpoint + "}");
  WY_TEST_CHECK(Has(restore, "\"restored\":"));
  wy_value restored = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(runtime.store, runtime.slice, 1, &restored), WY_OK);
  WY_TEST_CHECK_EQ(restored.i64, 5);
  // A restore through the normal transaction path reapplies bindings.
  wy_value label = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(runtime.ctx, runtime.text, WY_PROP_TEXT, &label), WY_OK);
  WY_TEST_CHECK(label.kind == WY_VALUE_STR);

  // Opaque type-tagged payloads serialize into checkpoints and restore exactly.
  wy_store_field_desc opaque_field = {};
  opaque_field.struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  opaque_field.key = 1;
  opaque_field.value_kind = WY_VALUE_OPAQUE;
  opaque_field.name = MakeStr("opaque");
  wy_store_slice_desc opaque_desc = {};
  opaque_desc.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  opaque_desc.id = 0x112;
  opaque_desc.scope = WY_STORE_SCOPE_APP;
  opaque_desc.name = MakeStr("app.opaque");
  opaque_desc.fields = &opaque_field;
  opaque_desc.field_count = 1;
  wy_store_slice opaque_slice = 0;
  WY_TEST_CHECK_EQ(wy_store_slice_create(runtime.store, &opaque_desc, &opaque_slice), WY_OK);
  const uint64_t opaque_type = UINT64_C(0x4F50415155455459);
  std::string opaque_payload("\x00\x01\x02\xfe\xff", 5);
  const wy_value opaque_initial =
      wy_value_opaque(opaque_type, opaque_payload.data(), opaque_payload.size());
  WY_TEST_CHECK_EQ(wy_store_set(runtime.store, opaque_slice, 1, &opaque_initial), WY_OK);
  const std::string opaque_checkpoint =
      ExtractResult(Command(runtime.ctx, "{\"command\":\"debug.checkpoint\"}"));
  WY_TEST_CHECK(Has(opaque_checkpoint, "\"kind\":\"opaque\""));
  WY_TEST_CHECK(Has(opaque_checkpoint, "\"type_id\":\"5715139744711922777\""));
  WY_TEST_CHECK(Has(opaque_checkpoint, "\"data\":\"000102feff\""));
  std::string opaque_changed("\x10\x20\x30\x40\x50", 5);
  const wy_value opaque_next =
      wy_value_opaque(opaque_type + 1, opaque_changed.data(), opaque_changed.size());
  WY_TEST_CHECK_EQ(wy_store_set(runtime.store, opaque_slice, 1, &opaque_next), WY_OK);
  const std::string opaque_restore = Command(
      runtime.ctx, "{\"command\":\"debug.restore\",\"checkpoint\":" + opaque_checkpoint + "}");
  WY_TEST_CHECK(Has(opaque_restore, "\"restored\":"));
  wy_value opaque_result = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(runtime.store, opaque_slice, 1, &opaque_result), WY_OK);
  WY_TEST_CHECK_EQ(opaque_result.kind, WY_VALUE_OPAQUE);
  WY_TEST_CHECK_EQ(opaque_result.handle, opaque_type);
  WY_TEST_CHECK_EQ(opaque_result.u64, 5u);
  WY_TEST_CHECK(opaque_result.ptr != nullptr);
  if (opaque_result.ptr != nullptr) {
    WY_TEST_CHECK_EQ(std::string(static_cast<const char*>(opaque_result.ptr), 5), opaque_payload);
  }
  WY_TEST_CHECK_EQ(wy_value_release(&opaque_result), WY_OK);
  DestroyRuntime(&runtime);
}

void TestReplayDeterminism() {
  const char* script =
      "{\"record\":\"meta\",\"schema_version\":1}\n"
      "{\"record\":\"frame\",\"dt\":0.016}\n"
      "{\"type\":0,\"x\":20,\"y\":20,\"button\":1}\n"
      "{\"type\":1,\"x\":20,\"y\":20,\"button\":1}\n"
      "{\"type\":6,\"key\":65,\"modifiers\":0}\n"
      "{\"type\":8,\"text\":\"replay\"}\n"
      "{\"type\":5,\"x\":20,\"y\":20,\"dx\":0,\"dy\":1}\n"
      "{\"record\":\"frame\",\"dt\":0.016}\n";
  Runtime first;
  Runtime second;
  WY_TEST_CHECK(BuildRuntime(&first));
  WY_TEST_CHECK(BuildRuntime(&second));
  if (first.ctx == nullptr || second.ctx == nullptr) {
    DestroyRuntime(&first);
    DestroyRuntime(&second);
    return;
  }
  for (Runtime* runtime : {&first, &second}) {
    wy_buffer* result = nullptr;
    WY_TEST_CHECK_EQ(
        wy_context_replay_jsonl(runtime->ctx, script, static_cast<uint32_t>(std::strlen(script)), 0,
                                &result),
        WY_OK);
    const std::string document = ReadBuffer(result);
    WY_TEST_CHECK(Has(document, "\"schema\":\"wenyi.replay.result\""));
    WY_TEST_CHECK(Has(document, "\"ok\":true"));
    WY_TEST_CHECK(Has(document, "\"frames\":2"));
    WY_TEST_CHECK(wy_context_commit(runtime->ctx, WY_COMMIT_FORCE) != 0);
  }
  WY_TEST_CHECK(SnapshotsEqual(ContextJson(first.ctx, WY_DIAG_CORE_SCENE),
                               ContextJson(second.ctx, WY_DIAG_CORE_SCENE)));
  WY_TEST_CHECK(SnapshotsEqual(ContextJson(first.ctx, WY_DIAG_CORE_LAYOUT),
                               ContextJson(second.ctx, WY_DIAG_CORE_LAYOUT)));
  WY_TEST_CHECK(SnapshotsEqual(ContextJson(first.ctx, WY_DIAG_CORE_DISPLAY),
                               ContextJson(second.ctx, WY_DIAG_CORE_DISPLAY)));
  WY_TEST_CHECK(SnapshotsEqual(ContextJson(first.ctx, WY_DIAG_CORE_INPUT),
                               ContextJson(second.ctx, WY_DIAG_CORE_INPUT)));
  const std::string first_performance = ContextJson(first.ctx, WY_DIAG_CORE_PERFORMANCE);
  const std::string second_performance = ContextJson(second.ctx, WY_DIAG_CORE_PERFORMANCE);
  WY_TEST_CHECK(Has(first_performance, "\"available\":true"));
  WY_TEST_CHECK(Has(second_performance, "\"available\":true"));
  WY_TEST_CHECK(!Has(first_performance, "no-frame-history"));
  WY_TEST_CHECK(!Has(second_performance, "no-frame-history"));
  const char* history_keys[] = {"\"sample_count\"", "\"capacity\"", "\"dropped\"", "\"truncated\"",
                                "\"ordering\""};
  for (const char* key : history_keys) {
    WY_TEST_CHECK_EQ(FieldAfter(first_performance, key), FieldAfter(second_performance, key));
  }
  const wenyi_test::JsonSummary first_perf_json = wenyi_test::ParseJsonSummary(first_performance);
  const wenyi_test::JsonSummary second_perf_json = wenyi_test::ParseJsonSummary(second_performance);
  WY_TEST_CHECK(first_perf_json.valid && first_perf_json.root_object &&
                first_perf_json.has_data_object && first_perf_json.has_truncated &&
                !first_perf_json.truncated);
  WY_TEST_CHECK(second_perf_json.valid && second_perf_json.root_object &&
                second_perf_json.has_data_object && second_perf_json.has_truncated &&
                !second_perf_json.truncated);
  WY_TEST_CHECK_EQ(ContextJson(first.ctx, WY_DIAG_CORE_PERFORMANCE), first_performance);
  WY_TEST_CHECK_EQ(ContextJson(second.ctx, WY_DIAG_CORE_PERFORMANCE), second_performance);
  wy_buffer* first_events = nullptr;
  wy_buffer* second_events = nullptr;
  WY_TEST_CHECK_EQ(wy_context_dump_events(first.ctx, &first_events), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_dump_events(second.ctx, &second_events), WY_OK);
  WY_TEST_CHECK_EQ(ReadBuffer(first_events), ReadBuffer(second_events));
  wy_image* first_image = nullptr;
  wy_image* second_image = nullptr;
  WY_TEST_CHECK_EQ(wy_context_capture(first.ctx, &first_image), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_capture(second.ctx, &second_image), WY_OK);
  wy_buffer* image_diff = nullptr;
  WY_TEST_CHECK_EQ(wy_image_diff_json(first_image, second_image, 0, &image_diff), WY_OK);
  const std::string diff = ReadBuffer(image_diff);
  WY_TEST_CHECK(Has(diff, "\"equal\":true"));
  wy_image_release(first_image);
  wy_image_release(second_image);
  DestroyRuntime(&first);
  DestroyRuntime(&second);
}

void TestRecordReplay() {
  Runtime runtime;
  WY_TEST_CHECK(BuildRuntime(&runtime));
  if (runtime.ctx == nullptr) {
    return;
  }
  const std::filesystem::path recording =
      std::filesystem::temp_directory_path() / "wenyi_debug_recording.jsonl";
  const std::string recording_path = recording.generic_string();
  std::error_code remove_error;
  std::filesystem::remove(recording, remove_error);
  const std::string start = Command(
      runtime.ctx, "{\"command\":\"replay.record.start\",\"path\":\"" + recording_path + "\"}");
  WY_TEST_CHECK(Has(start, "\"active\":true"));
  WY_TEST_CHECK_EQ(wy_context_frame(runtime.ctx, 0.016), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(runtime.ctx, WY_EVENT_POINTER_DOWN, 12, 12, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(runtime.ctx, WY_EVENT_POINTER_MOVE, 14, 14, 1,
                                                WY_POINTER_TYPE_TOUCH, 3, 0.5f),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_text(runtime.ctx, "rec", 3), WY_OK);
  WY_TEST_CHECK_EQ(wy_node_set_focus(runtime.ctx, runtime.password, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_text(runtime.ctx, "hunter2-secret", 14), WY_OK);
  const wy_value payload = wy_value_str("rec", 3);
  WY_TEST_CHECK_EQ(wy_app_message_send(runtime.app, 0, 0, 0x555, &payload), WY_OK);
  uint32_t delivered = 0;
  WY_TEST_CHECK_EQ(wy_app_pump_messages(runtime.app, 4, &delivered), WY_OK);
  wy_app_task task = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task(runtime.app, OnTask, &runtime, &task), WY_OK);
  uint32_t ran = 0;
  WY_TEST_CHECK_EQ(wy_app_pump_tasks(runtime.app, 4, &ran), WY_OK);
  const std::string stop = Command(runtime.ctx, "{\"command\":\"replay.record.stop\"}");
  WY_TEST_CHECK(Has(stop, "\"active\":false"));
  std::ifstream file(recording);
  const std::string recorded((std::istreambuf_iterator<char>(file)),
                             std::istreambuf_iterator<char>());
  WY_TEST_CHECK(Has(recorded, "\"record\":\"meta\""));
  WY_TEST_CHECK(Has(recorded, "\"record\":\"frame\""));
  WY_TEST_CHECK(Has(recorded, "\"record\":\"message\""));
  WY_TEST_CHECK(Has(recorded, "\"record\":\"task\""));
  WY_TEST_CHECK(Has(recorded, "\"type\":0"));
  WY_TEST_CHECK(Has(recorded, "\"pointer_type\":1"));
  WY_TEST_CHECK(Has(recorded, "\"pointer_id\":3"));
  WY_TEST_CHECK(Has(recorded, "\"pressure\":0.5"));
  WY_TEST_CHECK(Has(recorded, "\"redacted\":true"));
  WY_TEST_CHECK(!Has(recorded, "hunter2-secret"));

  Runtime replayed;
  WY_TEST_CHECK(BuildRuntime(&replayed));
  if (replayed.ctx != nullptr) {
    wy_buffer* result = nullptr;
    WY_TEST_CHECK_EQ(wy_context_replay_jsonl(replayed.ctx, recorded.data(),
                                             static_cast<uint32_t>(recorded.size()), 0, &result),
                     WY_OK);
    const std::string document = ReadBuffer(result);
    WY_TEST_CHECK(Has(document, "\"ok\":true"));
    WY_TEST_CHECK(Has(document, "\"frames\":1"));
    WY_TEST_CHECK(Has(document, "\"inputs\":3"));
    WY_TEST_CHECK(Has(document, "\"skipped_redacted\":1"));
    WY_TEST_CHECK(Has(document, "\"message_markers\":1"));
    WY_TEST_CHECK(Has(document, "\"task_markers\":1"));
    DestroyRuntime(&replayed);
  }
  std::filesystem::remove(recording, remove_error);
  DestroyRuntime(&runtime);
}

void TestDiffBundleStack() {
  Runtime runtime;
  WY_TEST_CHECK(BuildRuntime(&runtime));
  if (runtime.ctx == nullptr) {
    return;
  }
  wy_diff_desc desc = {};
  desc.struct_size = WY_DIFF_DESC_MIN_SIZE;
  const char* before = "{\"a\":1,\"b\":{\"c\":2}}";
  const char* after = "{\"a\":2,\"b\":{\"c\":3}}";
  desc.before_json = before;
  desc.before_size = static_cast<uint32_t>(std::strlen(before));
  desc.after_json = after;
  desc.after_size = static_cast<uint32_t>(std::strlen(after));
  const char* ignore = "/b/**";
  desc.ignore_paths = &ignore;
  desc.ignore_count = 1;
  wy_buffer* diff_buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_diagnostics_diff_json(&desc, &diff_buffer), WY_OK);
  const std::string diff = ReadBuffer(diff_buffer);
  WY_TEST_CHECK(Has(diff, "\"equal\":false"));
  WY_TEST_CHECK(Has(diff, "\"/a\""));
  WY_TEST_CHECK(!Has(diff, "\"/b\""));

  const std::string stack = [&]() {
    wy_buffer* buffer = nullptr;
    WY_TEST_CHECK_EQ(wy_diagnostics_stack_json(16, &buffer), WY_OK);
    return ReadBuffer(buffer);
  }();
  WY_TEST_CHECK(Has(stack, "\"schema\":\"wenyi.stack\""));
#if defined(_WIN32)
  WY_TEST_CHECK(Has(stack, "\"available\":true"));
  WY_TEST_CHECK(Has(stack, "\"module\":"));
#else
  WY_TEST_CHECK(Has(stack, "\"available\":false"));
  WY_TEST_CHECK(Has(stack, "\"unavailable_reason\":\"native-stack-not-implemented\""));
#endif
  WY_TEST_CHECK(!Has(stack, "\"pointer\""));

  const std::string error_context = [&]() {
    wy_buffer* buffer = nullptr;
    WY_TEST_CHECK_EQ(wy_diagnostics_error_context_json(runtime.ctx, runtime.app, &buffer), WY_OK);
    return ReadBuffer(buffer);
  }();
  WY_TEST_CHECK(Has(error_context, "\"schema\":\"wenyi.error.context\""));
  WY_TEST_CHECK(Has(error_context, "\"stack\""));
  WY_TEST_CHECK(Has(error_context, "\"environment\""));

  const std::filesystem::path bundle_dir =
      std::filesystem::temp_directory_path() / "wenyi_debug_bundle_test";
  std::error_code remove_error;
  std::filesystem::remove_all(bundle_dir, remove_error);
  std::filesystem::create_directories(bundle_dir, remove_error);
  const std::string bundle_path = bundle_dir.generic_string();
  Command(runtime.ctx,
          "{\"command\":\"capture\",\"path\":\"" + bundle_path + "/command-capture.bmp\"}");
  wy_buffer* bundle_buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_diagnostics_bundle_write(runtime.ctx, runtime.app,
                                               bundle_dir.string().c_str(), 0, &bundle_buffer),
                   WY_OK);
  const std::string manifest = ReadBuffer(bundle_buffer);
  WY_TEST_CHECK(Has(manifest, "\"schema\":\"wenyi.bundle\""));
  WY_TEST_CHECK(Has(manifest, "\"store_values\":\"redacted\""));
  WY_TEST_CHECK(Has(manifest, "\"paths\":\"user-prefixes-sanitized\""));
  WY_TEST_CHECK(std::filesystem::exists(bundle_dir / "bundle.json"));
  WY_TEST_CHECK(std::filesystem::exists(bundle_dir / "hashes.json"));
  WY_TEST_CHECK(std::filesystem::exists(bundle_dir / "commands.jsonl"));
  WY_TEST_CHECK(std::filesystem::exists(bundle_dir / "snapshots" / "core.scene.json"));
  WY_TEST_CHECK(std::filesystem::exists(bundle_dir / "captures" / "frame.bmp"));
  {
    std::ifstream stores_file(bundle_dir / "snapshots" / "runtime.stores.json");
    const std::string stores((std::istreambuf_iterator<char>(stores_file)),
                             std::istreambuf_iterator<char>());
    WY_TEST_CHECK(Has(stores, "[redacted]"));
    WY_TEST_CHECK(!Has(stores, "visible-secret"));
  }
  WY_TEST_CHECK(!Has(manifest, "visible-secret"));
  {
    std::ifstream hashes_file(bundle_dir / "hashes.json");
    const std::string hashes((std::istreambuf_iterator<char>(hashes_file)),
                             std::istreambuf_iterator<char>());
    WY_TEST_CHECK(Has(hashes, "\"sha256\":"));
    WY_TEST_CHECK(!Has(hashes, "C:\\\\Users\\\\"));
  }
  {
    std::ifstream commands_file(bundle_dir / "commands.jsonl");
    const std::string commands((std::istreambuf_iterator<char>(commands_file)),
                               std::istreambuf_iterator<char>());
    WY_TEST_CHECK(Has(commands, "\"path\":"));
    WY_TEST_CHECK(!Has(commands, "C:\\\\Users\\\\"));
    WY_TEST_CHECK(!Has(commands, "C:/Users/"));
    WY_TEST_CHECK(!Has(commands, "hunter2-secret"));
  }

  // The capture path is also covered by an in-memory image diff.
  wy_image* image = nullptr;
  WY_TEST_CHECK_EQ(wy_context_capture(runtime.ctx, &image), WY_OK);
  wy_buffer* image_diff = nullptr;
  WY_TEST_CHECK_EQ(wy_image_diff_json(image, image, 0, &image_diff), WY_OK);
  WY_TEST_CHECK(Has(ReadBuffer(image_diff), "\"equal\":true"));
  const std::filesystem::path first_bmp = bundle_dir / "captures" / "frame.bmp";
  const std::filesystem::path second_bmp = bundle_dir / "captures" / "frame-copy.bmp";
  WY_TEST_CHECK_EQ(wy_image_save_bmp(image, second_bmp.string().c_str()), WY_OK);
  wy_image_release(image);
  wy_buffer* bmp_diff = nullptr;
  WY_TEST_CHECK_EQ(wy_diagnostics_bmp_diff_json(first_bmp.string().c_str(),
                                                second_bmp.string().c_str(), 0, &bmp_diff),
                   WY_OK);
  const std::string bmp_diff_document = ReadBuffer(bmp_diff);
  WY_TEST_CHECK(Has(bmp_diff_document, "\"source\":\"bmp\""));
  WY_TEST_CHECK(Has(bmp_diff_document, "\"equal\":true"));
  std::filesystem::remove_all(bundle_dir, remove_error);
  DestroyRuntime(&runtime);
}

struct CheckpointSelectorState {
  wy_store* store = nullptr;
  wy_store_slice slice = 0;
  uint64_t key = 0;
};

wy_status WY_CALL ComputeCheckpointCount(void* user, wy_value* out) {
  auto* state = static_cast<CheckpointSelectorState*>(user);
  if (state == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_value value = wy_value_zero();
  const wy_status status = wy_store_get(state->store, state->slice, state->key, &value);
  if (status != WY_OK) {
    return status;
  }
  *out = wy_value_i64(value.i64 + 10);
  return WY_OK;
}

wy_status WY_CALL BuildStateOnlyComponent(void* user, const wy_app_component_build_context* context,
                                          wy_component* out_root) {
  (void)user;
  if (context == nullptr || out_root == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_root = 0;
  return WY_OK;
}

wy_store_field_desc CheckpointField(uint64_t key, uint32_t kind, const char* name) {
  wy_store_field_desc field = {};
  field.struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  field.key = key;
  field.value_kind = kind;
  field.name = MakeStr(name);
  return field;
}

void TestExpandedCheckpointRestore() {
  Runtime runtime;
  WY_TEST_CHECK(BuildRuntime(&runtime));
  if (runtime.ctx == nullptr) {
    return;
  }
  const wy_value saved_label = wy_value_str("saved-label", 11);
  WY_TEST_CHECK_EQ(wy_store_set(runtime.store, runtime.slice, 2, &saved_label), WY_OK);

  CheckpointSelectorState selector_state;
  selector_state.store = runtime.store;
  selector_state.slice = runtime.slice;
  selector_state.key = 1;
  wy_selector_dep dependency = {};
  dependency.struct_size = WY_SELECTOR_DEP_MIN_SIZE;
  dependency.slice = runtime.slice;
  dependency.key = 1;
  wy_selector_desc selector_desc = {};
  selector_desc.struct_size = WY_SELECTOR_DESC_MIN_SIZE;
  selector_desc.id = 0x222;
  selector_desc.name = MakeStr("app.checkpointCount");
  selector_desc.dependencies = &dependency;
  selector_desc.dependency_count = 1;
  selector_desc.compute = ComputeCheckpointCount;
  selector_desc.user = &selector_state;
  wy_selector selector = 0;
  WY_TEST_CHECK_EQ(wy_selector_create(runtime.store, &selector_desc, &selector), WY_OK);
  wy_value selector_value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_selector_get(runtime.store, selector, &selector_value), WY_OK);
  WY_TEST_CHECK_EQ(selector_value.i64, 15);

  wy_store_field_desc prop_fields[1] = {CheckpointField(10, WY_VALUE_I64, "value")};
  wy_store_field_desc state_fields[1] = {CheckpointField(20, WY_VALUE_STR, "label")};
  wy_app_component_def_desc def_desc = {};
  def_desc.struct_size = WY_APP_COMPONENT_DEF_DESC_MIN_SIZE;
  def_desc.id = 0x900;
  def_desc.name = MakeStr("checkpoint.component");
  def_desc.props = prop_fields;
  def_desc.prop_count = 1;
  def_desc.state = state_fields;
  def_desc.state_count = 1;
  def_desc.build = BuildStateOnlyComponent;
  def_desc.update_policy = WY_APP_COMPONENT_UPDATE_MANUAL;
  wy_app_component_def definition = 0;
  WY_TEST_CHECK_EQ(wy_app_component_def_register(runtime.app, &def_desc, &definition), WY_OK);
  const wy_value initial_prop = wy_value_i64(1);
  const wy_app_value initial_props[1] = {{10, initial_prop}};
  wy_app_component_instance_desc instance_desc = {};
  instance_desc.struct_size = WY_APP_COMPONENT_INSTANCE_DESC_MIN_SIZE;
  instance_desc.definition = definition;
  instance_desc.key = 5;
  instance_desc.props = initial_props;
  instance_desc.prop_count = 1;
  wy_app_component_instance instance = 0;
  WY_TEST_CHECK_EQ(wy_app_component_create(runtime.app, &instance_desc, &instance), WY_OK);
  const wy_value initial_state = wy_value_str("state-one", 9);
  WY_TEST_CHECK_EQ(wy_app_component_set_state(runtime.app, instance, 20, &initial_state), WY_OK);

  WY_TEST_CHECK_EQ(wy_node_set_focus(runtime.ctx, runtime.button, 1), WY_OK);
  const std::string checkpoint_response =
      Command(runtime.ctx, "{\"command\":\"debug.checkpoint\"}");
  const std::string checkpoint = ExtractResult(checkpoint_response);
  WY_TEST_CHECK(Has(checkpoint, "\"schema_version\":3"));
  WY_TEST_CHECK(Has(checkpoint, "\"selectors\":["));
  WY_TEST_CHECK(Has(checkpoint, "\"components\":["));
  WY_TEST_CHECK(Has(checkpoint, "\"pages\":["));
  WY_TEST_CHECK(Has(checkpoint, "\"bindings\":["));
  WY_TEST_CHECK(Has(checkpoint, "\"non_restorable\":["));

  const wy_value changed_count = wy_value_i64(20);
  const wy_value changed_label = wy_value_str("changed-label", 13);
  const wy_value changed_prop = wy_value_i64(9);
  const wy_value changed_state = wy_value_str("state-two", 9);
  const wy_app_value changed_props[1] = {{10, changed_prop}};
  WY_TEST_CHECK_EQ(wy_store_set(runtime.store, runtime.slice, 1, &changed_count), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_set(runtime.store, runtime.slice, 2, &changed_label), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_set_props(runtime.app, instance, changed_props, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_component_set_state(runtime.app, instance, 20, &changed_state), WY_OK);
  WY_TEST_CHECK_EQ(wy_node_set_focus(runtime.ctx, runtime.text, 1), WY_OK);

  // Negative validation cases reject before mutating any live state.
  auto restore_expect_failure = [&](const std::string& document, const char* status) {
    const std::string response =
        Command(runtime.ctx, "{\"command\":\"debug.restore\",\"checkpoint\":" + document + "}");
    WY_TEST_CHECK(Has(response, "\"ok\":false"));
    WY_TEST_CHECK(Has(response, (std::string("\"status_name\":\"") + status + "\"").c_str()));
    wy_value unchanged = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_store_get(runtime.store, runtime.slice, 1, &unchanged), WY_OK);
    WY_TEST_CHECK_EQ(unchanged.i64, 20);
    WY_TEST_CHECK(Has(ContextJson(runtime.ctx, WY_DIAG_CORE_SCENE),
                      ("\"focused\":" + std::to_string(runtime.text)).c_str()));
  };
  {
    std::string tampered = checkpoint;
    const std::string needle = "\"schema_version\":3";
    tampered.replace(tampered.find(needle), needle.size(), "\"schema_version\":4");
    restore_expect_failure(tampered, "abi_too_old");
  }
  {
    std::string tampered = checkpoint;
    tampered.insert(1, "\"native\":[{\"id\":1}],");
    restore_expect_failure(tampered, "unsupported");
  }
  {
    std::string tampered = checkpoint;
    const std::string needle = "\"kind\":\"i64\",\"number\":";
    const size_t at = tampered.find(needle);
    WY_TEST_CHECK(at != std::string::npos);
    tampered.replace(at, needle.size(), "\"kind\":\"handle\",\"handle\":");
    restore_expect_failure(tampered, "unsupported");
  }
  {
    std::string tampered = checkpoint;
    const std::string needle = "\"scope\":0";
    const size_t at = tampered.find(needle);
    WY_TEST_CHECK(at != std::string::npos);
    tampered.replace(at, needle.size(), "\"scope\":1");
    restore_expect_failure(tampered, "invalid_state");
  }
  {
    std::string tampered = checkpoint;
    const std::string needle = "\"kind\":\"i64\",\"number\":";
    const size_t at = tampered.find(needle);
    tampered.replace(at, needle.size(), "\"kind\":\"pointer\",\"present\":true,\"x\":");
    restore_expect_failure(tampered, "unsupported");
  }

  {
    wy_store_transaction transaction = 0;
    WY_TEST_CHECK_EQ(wy_store_transaction_begin(runtime.store, &transaction), WY_OK);
    const std::string busy =
        Command(runtime.ctx, "{\"command\":\"debug.restore\",\"checkpoint\":" + checkpoint + "}");
    WY_TEST_CHECK(Has(busy, "\"ok\":false"));
    WY_TEST_CHECK(Has(busy, "\"status_name\":\"busy\""));
    WY_TEST_CHECK_EQ(wy_store_transaction_rollback(runtime.store, transaction), WY_OK);
  }
  const std::string restore =
      Command(runtime.ctx, "{\"command\":\"debug.restore\",\"checkpoint\":" + checkpoint + "}");
  WY_TEST_CHECK(Has(restore, "\"ok\":true"));
  WY_TEST_CHECK(Has(restore, "\"safe_subset\":\"runtime-state-v3\""));
  WY_TEST_CHECK(Has(restore, "\"selectors\":1"));
  WY_TEST_CHECK(Has(restore, "\"components\":2"));
  WY_TEST_CHECK(Has(restore, "\"bindings\":1"));
  WY_TEST_CHECK(Has(restore, "\"pages\":1"));
  WY_TEST_CHECK(Has(restore, "\"core_focus\":true"));
  wy_value restored = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(runtime.store, runtime.slice, 1, &restored), WY_OK);
  WY_TEST_CHECK_EQ(restored.i64, 5);
  wy_value restored_label = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(runtime.store, runtime.slice, 2, &restored_label), WY_OK);
  WY_TEST_CHECK(restored_label.kind == WY_VALUE_STR);
  wy_value_release(&restored_label);
  wy_value text_value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(runtime.ctx, runtime.text, WY_PROP_TEXT, &text_value), WY_OK);
  WY_TEST_CHECK(text_value.kind == WY_VALUE_STR);
  WY_TEST_CHECK(std::string(text_value.str.data, text_value.str.len) == "saved-label");
  wy_value restored_prop = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_app_component_get_prop(runtime.app, instance, 10, &restored_prop), WY_OK);
  WY_TEST_CHECK_EQ(restored_prop.i64, 1);
  wy_value restored_state = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_app_component_get_state(runtime.app, instance, 20, &restored_state), WY_OK);
  WY_TEST_CHECK(restored_state.kind == WY_VALUE_STR);
  WY_TEST_CHECK(std::string(restored_state.str.data, restored_state.str.len) == "state-one");
  wy_value_release(&restored_state);
  WY_TEST_CHECK(Has(AppJson(runtime.app, WY_DIAG_RUNTIME_SELECTORS), "\"cache_state\":\"clean\""));
  WY_TEST_CHECK(Has(AppJson(runtime.app, WY_DIAG_RUNTIME_SELECTORS), "\"number\":15"));
  selector_value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_selector_get(runtime.store, selector, &selector_value), WY_OK);
  WY_TEST_CHECK_EQ(selector_value.i64, 15);
  WY_TEST_CHECK(Has(ContextJson(runtime.ctx, WY_DIAG_CORE_SCENE),
                    ("\"focused\":" + std::to_string(runtime.button)).c_str()));
  DestroyRuntime(&runtime);
}

std::string CheckpointFingerprint(Runtime* runtime) {
  std::string text;
  const uint32_t core_categories[] = {
      WY_DIAG_CORE_SCENE,   WY_DIAG_CORE_STYLE, WY_DIAG_CORE_LAYOUT, WY_DIAG_CORE_DISPLAY,
      WY_DIAG_CORE_FOCUS,   WY_DIAG_CORE_HOVER, WY_DIAG_CORE_SCROLL, WY_DIAG_CORE_INPUT,
      WY_DIAG_CORE_OVERLAY, WY_DIAG_CORE_MOTION};
  for (uint32_t category : core_categories) {
    text += ContextJson(runtime->ctx, category);
    text += "\n";
  }
  const uint32_t runtime_categories[] = {
      WY_DIAG_RUNTIME_STORES,     WY_DIAG_RUNTIME_SELECTORS, WY_DIAG_RUNTIME_BINDINGS,
      WY_DIAG_RUNTIME_COMPONENTS, WY_DIAG_RUNTIME_PAGES,     WY_DIAG_RUNTIME_ROUTER,
      WY_DIAG_RUNTIME_WINDOWS,    WY_DIAG_RUNTIME_MESSAGES,  WY_DIAG_RUNTIME_TASKS};
  for (uint32_t category : runtime_categories) {
    text += AppJson(runtime->app, category);
    text += "\n";
  }
  return text;
}

std::string ComponentString(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
  if (value.kind != WY_VALUE_STR || value.str.data == nullptr) {
    return std::string();
  }
  return std::string(value.str.data, value.str.len);
}

std::string ReplaceFirstCheckpoint(std::string text, const std::string& needle,
                                   const std::string& replacement) {
  const size_t at = text.find(needle);
  WY_TEST_CHECK(at != std::string::npos);
  if (at != std::string::npos) {
    text.replace(at, needle.size(), replacement);
  }
  return text;
}

void TestExpandedTopologyCheckpointV3() {
  Runtime runtime;
  WY_TEST_CHECK(BuildRuntime(&runtime));
  if (runtime.ctx == nullptr || runtime.app == nullptr) {
    return;
  }
  const wy_value saved_count = wy_value_i64(7);
  const wy_value saved_label = wy_value_str("saved-store", 11);
  WY_TEST_CHECK_EQ(wy_store_set(runtime.store, runtime.slice, 1, &saved_count), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_set(runtime.store, runtime.slice, 2, &saved_label), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(runtime.ctx, runtime.button, WY_PROP_LABEL, "Save", 4),
                   WY_OK);

  const wy_component checkbox =
      MakeComponent(runtime.ctx, WY_TYPE_CHECKBOX, "check.agree", "Agree", WY_A11Y_ROLE_CHECKBOX);
  const wy_component range =
      MakeComponent(runtime.ctx, WY_TYPE_RANGE, "range.level", "Level", WY_A11Y_ROLE_SLIDER);
  const wy_component scroll = MakeComponent(runtime.ctx, WY_TYPE_SCROLL_AREA, "scroll.panel",
                                            "Panel", WY_A11Y_ROLE_GENERIC);
  WY_TEST_CHECK(checkbox != 0 && range != 0 && scroll != 0);
  const wy_value checked_true = wy_value_bool(1);
  WY_TEST_CHECK_EQ(wy_component_set(runtime.ctx, checkbox, WY_PROP_CHECKED, &checked_true), WY_OK);
  const wy_value range_value = wy_value_f64(0.5);
  WY_TEST_CHECK_EQ(wy_component_set(runtime.ctx, range, WY_PROP_VALUE, &range_value), WY_OK);
  const wy_value max_offset = wy_value_f64(120.0);
  const wy_value offset = wy_value_f64(30.0);
  WY_TEST_CHECK_EQ(wy_component_set(runtime.ctx, scroll, WY_PROP_MAX_OFFSET, &max_offset), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set(runtime.ctx, scroll, WY_PROP_OFFSET, &offset), WY_OK);

  wy_style raw_style = {};
  wy_style_init(&raw_style, sizeof(raw_style));
  raw_style.width.kind = WY_LENGTH_PX;
  raw_style.width.value = 100.0f;
  raw_style.height.kind = WY_LENGTH_PX;
  raw_style.height.value = 50.0f;
  raw_style.background = wy_color{11, 22, 33, 255};
  const wy_node raw_box = wy_box_create(runtime.ctx, wy_context_root(runtime.ctx), &raw_style);
  WY_TEST_CHECK(raw_box != 0);
  WY_TEST_CHECK_EQ(wy_node_set_debug_name(runtime.ctx, raw_box, "raw.box"), WY_OK);

  wy_app_window_desc child_desc = {};
  child_desc.struct_size = WY_APP_WINDOW_DESC_MIN_SIZE;
  child_desc.id = 0x334;
  child_desc.parent = runtime.window;
  child_desc.modal = 1;
  child_desc.name = MakeStr("child-modal");
  wy_app_window child_window = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(runtime.app, &child_desc, &child_window), WY_OK);

  WY_TEST_CHECK_EQ(wy_context_set_page_zoom(runtime.ctx, 1.25f), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_set_pinch_zoom(runtime.ctx, 0.5f), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_resize(runtime.ctx, 280, 180, 280, 180, 1.0f), WY_OK);
  WY_TEST_CHECK_EQ(wy_node_set_focus(runtime.ctx, runtime.button, 1), WY_OK);
  const wy_value saved_message = wy_value_str("saved-msg", 9);
  WY_TEST_CHECK_EQ(wy_app_message_send(runtime.app, 0, 0, 0x555, &saved_message), WY_OK);
  WY_TEST_CHECK(wy_context_commit(runtime.ctx, WY_COMMIT_FORCE) != 0);

  wy_scale_info saved_scale = {};
  saved_scale.struct_size = sizeof(saved_scale);
  WY_TEST_CHECK_EQ(wy_context_get_scale_info(runtime.ctx, &saved_scale), WY_OK);

  const std::string checkpoint =
      ExtractResult(Command(runtime.ctx, "{\"command\":\"debug.checkpoint\"}"));
  WY_TEST_CHECK(Has(checkpoint, "\"schema_version\":3"));
  WY_TEST_CHECK(Has(checkpoint, "\"scene\":["));
  WY_TEST_CHECK(Has(checkpoint, "\"style\":["));
  WY_TEST_CHECK(Has(checkpoint, "\"layout\":["));
  WY_TEST_CHECK(Has(checkpoint, "\"router\":{"));
  WY_TEST_CHECK(Has(checkpoint, "\"windows\":["));
  WY_TEST_CHECK(Has(checkpoint, "\"components_2d\":["));
  WY_TEST_CHECK(Has(checkpoint, "\"messages\":{"));
  WY_TEST_CHECK(Has(checkpoint, "\"tasks\":{"));
  WY_TEST_CHECK(Has(checkpoint, "\"safe_subset\"") == false);

  // Mutate every serializable category and exercise volatile/callback-owned live state.
  const wy_value changed_count = wy_value_i64(42);
  const wy_value changed_label = wy_value_str("changed-store", 13);
  WY_TEST_CHECK_EQ(wy_store_set(runtime.store, runtime.slice, 1, &changed_count), WY_OK);
  WY_TEST_CHECK_EQ(wy_store_set(runtime.store, runtime.slice, 2, &changed_label), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(runtime.ctx, runtime.button, WY_PROP_LABEL, "Changed", 7),
                   WY_OK);
  const wy_value checked_false = wy_value_bool(0);
  WY_TEST_CHECK_EQ(wy_component_set(runtime.ctx, checkbox, WY_PROP_CHECKED, &checked_false), WY_OK);
  const wy_value changed_range = wy_value_f64(0.9);
  WY_TEST_CHECK_EQ(wy_component_set(runtime.ctx, range, WY_PROP_VALUE, &changed_range), WY_OK);
  const wy_value zero_offset = wy_value_f64(0.0);
  WY_TEST_CHECK_EQ(wy_component_set(runtime.ctx, scroll, WY_PROP_OFFSET, &zero_offset), WY_OK);
  wy_style changed_style = raw_style;
  changed_style.width.value = 250.0f;
  changed_style.background = wy_color{1, 2, 200, 255};
  WY_TEST_CHECK_EQ(wy_node_set_style(runtime.ctx, raw_box, &changed_style), WY_OK);
  WY_TEST_CHECK_EQ(wy_node_set_visible(runtime.ctx, raw_box, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_node_set_debug_name(runtime.ctx, raw_box, "raw.changed"), WY_OK);
  WY_TEST_CHECK_EQ(wy_node_set_focus(runtime.ctx, runtime.text, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_set_page_zoom(runtime.ctx, 1.0f), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_set_pinch_zoom(runtime.ctx, 1.0f), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_resize(runtime.ctx, 320, 200, 320, 200, 1.0f), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_set_parent(runtime.app, child_window, 0, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_request_close(runtime.app, runtime.window), WY_OK);
  const wy_str other_path = MakeStr("/home/other");
  WY_TEST_CHECK_EQ(wy_app_router_navigate_path(runtime.app, other_path, nullptr, 0), WY_OK);
  uint32_t delivered = 0;
  WY_TEST_CHECK_EQ(wy_app_pump_messages(runtime.app, 4, &delivered), WY_OK);
  WY_TEST_CHECK_EQ(delivered, 1u);
  const wy_value changed_message = wy_value_str("changed-msg", 11);
  WY_TEST_CHECK_EQ(wy_app_message_send(runtime.app, 0, 0, 0x555, &changed_message), WY_OK);
  WY_TEST_CHECK(Has(AppJson(runtime.app, WY_DIAG_RUNTIME_MESSAGES), "changed-msg"));
  const std::string baseline = CheckpointFingerprint(&runtime);

  auto expect_rejection = [&](const std::string& document, const char* status) {
    const std::string response =
        Command(runtime.ctx, "{\"command\":\"debug.restore\",\"checkpoint\":" + document + "}");
    WY_TEST_CHECK(Has(response, "\"ok\":false"));
    WY_TEST_CHECK(Has(response, (std::string("\"status_name\":\"") + status + "\"").c_str()));
    WY_TEST_CHECK(CheckpointFingerprint(&runtime) == baseline);
  };

  // Scene topology recreation is explicitly rejected before mutation.
  {
    std::string tampered = checkpoint;
    const size_t scene_at = tampered.find("\"scene\":[");
    WY_TEST_CHECK(scene_at != std::string::npos);
    const size_t children_at = tampered.find("\"children\":[", scene_at);
    WY_TEST_CHECK(children_at != std::string::npos);
    const size_t open = tampered.find('[', children_at);
    const size_t close = tampered.find(']', open);
    WY_TEST_CHECK(open != std::string::npos && close != std::string::npos);
    tampered.replace(open, close - open + 1, "[]");
    expect_rejection(tampered, "unsupported");
  }
  expect_rejection(
      ReplaceFirstCheckpoint(
          checkpoint,
          "\"text\":\"saved-store\",\"text_secure_omitted\":false,\"text_redacted\":false",
          "\"text\":null,\"text_secure_omitted\":false,\"text_redacted\":true"),
      "secure");
  expect_rejection(
      ReplaceFirstCheckpoint(checkpoint, "\"kind\":\"message\",\"sender\":0",
                             "\"kind\":\"request\",\"callback_owned\":true,\"sender\":0"),
      "unsupported");
  expect_rejection(
      ReplaceFirstCheckpoint(checkpoint, "\"tasks\":{\"callback_owned\":true,\"queue\":[]",
                             "\"tasks\":{\"callback_owned\":true,\"queue\":[1]"),
      "unsupported");
  expect_rejection(
      ReplaceFirstCheckpoint(checkpoint, "\"native_attached\":false", "\"native_attached\":true"),
      "invalid_state");
  expect_rejection(ReplaceFirstCheckpoint(
                       checkpoint, "\"display\":0,\"position\":0,\"box_sizing\":0,\"width\":[0,0]",
                       "\"display\":0,\"position\":0,\"box_sizing\":0,\"width\":[0,-1]"),
                   "invalid_argument");
  {
    std::string tampered = checkpoint;
    tampered.insert(1, "\"input\":{\"pointer_x\":1},");
    expect_rejection(tampered, "unsupported");
  }

  const std::string restore =
      Command(runtime.ctx, "{\"command\":\"debug.restore\",\"checkpoint\":" + checkpoint + "}");
  WY_TEST_CHECK(Has(restore, "\"ok\":true"));
  WY_TEST_CHECK(Has(restore, "\"safe_subset\":\"runtime-state-v3\""));
  WY_TEST_CHECK(Has(restore, "\"scene_nodes\":"));
  WY_TEST_CHECK(Has(restore, "\"style_nodes\":"));
  WY_TEST_CHECK(Has(restore, "\"layout_scenes\":1"));
  WY_TEST_CHECK(Has(restore, "\"router_stacks\":"));

  wy_value restored_count = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(runtime.store, runtime.slice, 1, &restored_count), WY_OK);
  WY_TEST_CHECK_EQ(restored_count.i64, 7);
  wy_value restored_label = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_store_get(runtime.store, runtime.slice, 2, &restored_label), WY_OK);
  WY_TEST_CHECK(std::string(restored_label.str.data, restored_label.str.len) == "saved-store");
  wy_value_release(&restored_label);
  WY_TEST_CHECK(ComponentString(runtime.ctx, runtime.text, WY_PROP_TEXT) == "saved-store");
  WY_TEST_CHECK(ComponentString(runtime.ctx, runtime.button, WY_PROP_LABEL) == "Save");
  wy_value restored_checked = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(runtime.ctx, checkbox, WY_PROP_CHECKED, &restored_checked),
                   WY_OK);
  WY_TEST_CHECK(restored_checked.kind == WY_VALUE_BOOL && restored_checked.u64 != 0);
  wy_value restored_range = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(runtime.ctx, range, WY_PROP_VALUE, &restored_range), WY_OK);
  WY_TEST_CHECK(restored_range.kind == WY_VALUE_F64 && restored_range.f64 > 0.49 &&
                restored_range.f64 < 0.51);
  wy_value restored_offset = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(runtime.ctx, scroll, WY_PROP_OFFSET, &restored_offset), WY_OK);
  WY_TEST_CHECK(restored_offset.kind == WY_VALUE_F64 && restored_offset.f64 > 29.9 &&
                restored_offset.f64 < 30.1);
  WY_TEST_CHECK_EQ(wy_node_is_visible(runtime.ctx, raw_box), 1);
  WY_TEST_CHECK(Has(ContextJson(runtime.ctx, WY_DIAG_CORE_SCENE), "\"debug_name\":\"raw.box\""));
  WY_TEST_CHECK(Has(ContextJson(runtime.ctx, WY_DIAG_CORE_STYLE), "[11,22,33,255]"));
  WY_TEST_CHECK(wy_context_commit(runtime.ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect raw_layout = wy_node_get_layout(runtime.ctx, raw_box);
  WY_TEST_CHECK(raw_layout.w > 99.5f && raw_layout.w < 100.5f);
  wy_scale_info restored_scale = {};
  restored_scale.struct_size = sizeof(restored_scale);
  WY_TEST_CHECK_EQ(wy_context_get_scale_info(runtime.ctx, &restored_scale), WY_OK);
  WY_TEST_CHECK_EQ(restored_scale.layout_width, saved_scale.layout_width);
  WY_TEST_CHECK_EQ(restored_scale.layout_height, saved_scale.layout_height);
  WY_TEST_CHECK(restored_scale.page_zoom > 1.249f && restored_scale.page_zoom < 1.251f);
  WY_TEST_CHECK(restored_scale.pinch_zoom > 0.499f && restored_scale.pinch_zoom < 0.501f);
  WY_TEST_CHECK(Has(ContextJson(runtime.ctx, WY_DIAG_CORE_SCENE),
                    ("\"focused\":" + std::to_string(runtime.button)).c_str()));

  wy_app_page current_page = 0;
  wy_app_route current_route = 0;
  WY_TEST_CHECK_EQ(wy_app_router_current(runtime.app, &current_page, &current_route), WY_OK);
  WY_TEST_CHECK_EQ(current_route, static_cast<wy_app_route>(0x444));
  wy_value page_param = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_app_page_get_param(runtime.app, current_page, 1, &page_param), WY_OK);
  WY_TEST_CHECK(page_param.kind == WY_VALUE_STR &&
                std::string(page_param.str.data, page_param.str.len) == "debug");
  wy_value_release(&page_param);
  wy_app_window_info main_info = {};
  main_info.struct_size = sizeof(main_info);
  WY_TEST_CHECK_EQ(wy_app_window_get_info(runtime.app, runtime.window, &main_info), WY_OK);
  WY_TEST_CHECK_EQ(main_info.state, static_cast<uint32_t>(WY_APP_WINDOW_STATE_OPEN));
  wy_app_window_info child_info = {};
  child_info.struct_size = sizeof(child_info);
  WY_TEST_CHECK_EQ(wy_app_window_get_info(runtime.app, child_window, &child_info), WY_OK);
  WY_TEST_CHECK_EQ(child_info.parent, static_cast<wy_app_window>(runtime.window));
  WY_TEST_CHECK_EQ(child_info.modal, 1u);
  const std::string restored_messages = AppJson(runtime.app, WY_DIAG_RUNTIME_MESSAGES);
  WY_TEST_CHECK(Has(restored_messages, "saved-msg"));
  WY_TEST_CHECK(!Has(restored_messages, "changed-msg"));
  DestroyRuntime(&runtime);
}

void TestSymbolizationAndCrashContext() {
  wy_buffer* stack_buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_diagnostics_stack_json(16, &stack_buffer), WY_OK);
  const std::string stack = ReadBuffer(stack_buffer);
  WY_TEST_CHECK(Has(stack, "\"schema\":\"wenyi.stack\""));
#if defined(_WIN32)
  WY_TEST_CHECK(Has(stack, "\"available\":true"));
  WY_TEST_CHECK(Has(stack, "\"module\":"));
  WY_TEST_CHECK(Has(stack, "\"offset\":\"0x"));
  WY_TEST_CHECK(Has(stack, "\"symbolized\":"));
  if (Has(stack, "\"symbolized\":true")) {
    WY_TEST_CHECK(Has(stack, "\"function\":"));
  } else {
    WY_TEST_CHECK(Has(stack, "\"symbols_unavailable_reason\":"));
  }
#else
  WY_TEST_CHECK(Has(stack, "\"available\":false"));
  WY_TEST_CHECK(Has(stack, "\"unavailable_reason\":\"native-stack-not-implemented\""));
  WY_TEST_CHECK(Has(stack, "\"count\":0"));
#endif
  WY_TEST_CHECK(!Has(stack, "\"pointer\""));
  WY_TEST_CHECK(!Has(stack, "C:\\\\"));
  WY_TEST_CHECK(!Has(stack, "C:/"));

  wy_diag_crash_info info = {};
  info.struct_size = WY_DIAG_CRASH_INFO_MIN_SIZE;
  info.code = static_cast<int32_t>(0xC0000005u);
  info.thread_id = 1;
  info.address = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&g_crash_anchor));
  info.max_frames = 8;
  wy_buffer* crash_buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_diagnostics_crash_context_json(&info, &crash_buffer), WY_OK);
  const std::string crash = ReadBuffer(crash_buffer);
  WY_TEST_CHECK(Has(crash, "\"schema\":\"wenyi.crash\""));
  WY_TEST_CHECK(Has(crash, "\"kind\":\"crash\""));
  WY_TEST_CHECK(Has(crash, "\"name\":\"access_violation\""));
#if defined(_WIN32)
  WY_TEST_CHECK(Has(crash, "\"address\":{\"available\":true,\"module\":\""));
#else
  WY_TEST_CHECK(Has(crash, "\"address\":{\"available\":false"));
#endif
  WY_TEST_CHECK(Has(crash, "\"stack\":{\"schema\":\"wenyi.stack\""));
  WY_TEST_CHECK(Has(crash, "\"raw_pointers\":false"));
  WY_TEST_CHECK(Has(crash, "\"bundle_artifact\":\"crash.json\""));
  WY_TEST_CHECK(Has(crash, "\"minidump\":{"));
  WY_TEST_CHECK(Has(crash, "\"opt_in_env\":\"WENYI_CRASH_MINIDUMP\""));
  WY_TEST_CHECK(Has(crash, "\"requested\":false"));
  WY_TEST_CHECK(Has(crash, "\"written\":false"));
  WY_TEST_CHECK(Has(crash, "\"bundled\":false"));
  WY_TEST_CHECK(
      Has(stack, "\"symbol_policy\":\"local-pdb-and-export-symbols-only-no-symbol-server\""));
  WY_TEST_CHECK(!Has(crash, "C:\\\\"));
  WY_TEST_CHECK(!Has(crash, "C:/"));
  WY_TEST_CHECK(crash.size() <= 256u * 1024u);
  WY_TEST_CHECK_EQ(wy_diagnostics_crash_context_json(nullptr, &crash_buffer),
                   WY_ERR_INVALID_ARGUMENT);

  const std::filesystem::path crash_dir =
      std::filesystem::temp_directory_path() / "wenyi_w5d_crash";
  const std::filesystem::path bundle_dir =
      std::filesystem::temp_directory_path() / "wenyi_w5d_crash_bundle";
  std::error_code error;
  std::filesystem::remove_all(crash_dir, error);
  std::filesystem::remove_all(bundle_dir, error);
  std::filesystem::create_directories(crash_dir, error);
  WY_TEST_CHECK_EQ(wy_diagnostics_install_crash_handler("", 0), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_diagnostics_install_crash_handler(crash_dir.string().c_str(), 1),
                   WY_ERR_INVALID_ARGUMENT);
#if defined(_WIN32)
  WY_TEST_CHECK_EQ(wy_diagnostics_install_crash_handler(crash_dir.string().c_str(), 0), WY_OK);
  {
    std::ofstream crash_file(crash_dir / "crash.json", std::ios::binary | std::ios::trunc);
    crash_file.write(crash.data(), static_cast<std::streamsize>(crash.size()));
  }
  Runtime runtime;
  WY_TEST_CHECK(BuildRuntime(&runtime));
  if (runtime.ctx != nullptr) {
    wy_buffer* buffer = nullptr;
    WY_TEST_CHECK_EQ(
        wy_diagnostics_bundle_write(runtime.ctx, runtime.app, bundle_dir.string().c_str(),
                                    WY_DIAG_BUNDLE_NO_CAPTURE, &buffer),
        WY_OK);
    const std::string manifest = ReadBuffer(buffer);
    WY_TEST_CHECK(Has(manifest, "\"handler_installed\":true"));
    WY_TEST_CHECK(Has(manifest, "\"artifact_included\":true"));
    WY_TEST_CHECK(std::filesystem::exists(bundle_dir / "crash.json"));
    DestroyRuntime(&runtime);
  }
  WY_TEST_CHECK_EQ(wy_diagnostics_uninstall_crash_handler(), WY_OK);
  SetCrashMinidumpEnv("1");
  WY_TEST_CHECK_EQ(wy_diagnostics_install_crash_handler(crash_dir.string().c_str(), 0), WY_OK);
  SetCrashMinidumpEnv("");
  WY_TEST_CHECK_EQ(wy_diagnostics_uninstall_crash_handler(), WY_OK);
#else
  WY_TEST_CHECK_EQ(wy_diagnostics_install_crash_handler(crash_dir.string().c_str(), 0),
                   WY_ERR_UNSUPPORTED);
  WY_TEST_CHECK_EQ(wy_diagnostics_uninstall_crash_handler(), WY_ERR_UNSUPPORTED);
#endif
  std::filesystem::remove_all(crash_dir, error);
  std::filesystem::remove_all(bundle_dir, error);
}

void TestSessionLeaseAndTakeover() {
  Runtime runtime;
  WY_TEST_CHECK(BuildRuntime(&runtime));
  if (runtime.ctx == nullptr) {
    return;
  }
  const std::string acquire_agent =
      Command(runtime.ctx,
              "{\"command\":\"debug.session.acquire\",\"session_id\":\"agent-1\","
              "\"mode\":\"control\",\"lease_ms\":60000}");
  WY_TEST_CHECK(Has(acquire_agent, "\"ok\":true"));
  WY_TEST_CHECK(Has(acquire_agent, "\"exclusive\":true"));
  const std::string observe =
      Command(runtime.ctx,
              "{\"command\":\"debug.session.acquire\",\"session_id\":\"observer\","
              "\"mode\":\"observe\",\"lease_ms\":60000}");
  WY_TEST_CHECK(Has(observe, "\"ok\":true"));
  const std::string conflict =
      Command(runtime.ctx,
              "{\"command\":\"debug.session.acquire\",\"session_id\":\"agent-2\","
              "\"mode\":\"control\",\"lease_ms\":60000}");
  WY_TEST_CHECK(Has(conflict, "\"ok\":false"));
  WY_TEST_CHECK(Has(conflict, "\"status_name\":\"busy\""));
  WY_TEST_CHECK(Has(conflict, "session lease held by agent-1"));
  // Observe queries stay shared; control commands require the lease holder.
  WY_TEST_CHECK(Has(
      Command(runtime.ctx, "{\"command\":\"snapshot\",\"kind\":\"core\",\"category\":\"scene\"}"),
      "\"ok\":true"));
  WY_TEST_CHECK(Has(Command(runtime.ctx, "{\"command\":\"debug.pause\"}"), "\"ok\":false"));
  WY_TEST_CHECK(
      Has(Command(runtime.ctx, "{\"command\":\"debug.pause\",\"session_id\":\"agent-2\"}"),
          "\"ok\":false"));
  WY_TEST_CHECK(
      Has(Command(runtime.ctx, "{\"command\":\"debug.pause\",\"session_id\":\"agent-1\"}"),
          "\"paused\":true"));
  WY_TEST_CHECK(
      Has(Command(runtime.ctx, "{\"command\":\"debug.resume\",\"session_id\":\"agent-1\"}"),
          "\"paused\":false"));
  WY_TEST_CHECK(Has(
      Command(runtime.ctx, "{\"command\":\"debug.session.release\",\"session_id\":\"observer\"}"),
      "\"released\":true"));
  WY_TEST_CHECK(Has(
      Command(runtime.ctx, "{\"command\":\"debug.session.release\",\"session_id\":\"agent-1\"}"),
      "\"released\":true"));
  WY_TEST_CHECK(Has(Command(runtime.ctx,
                            "{\"command\":\"debug.session.acquire\",\"session_id\":\"agent-2\","
                            "\"mode\":\"admin\",\"lease_ms\":60000}"),
                    "\"ok\":true"));

  const std::string takeover =
      Command(runtime.ctx,
              "{\"command\":\"debug.session.takeover\",\"session_id\":\"human-1\","
              "\"lease_ms\":60000,\"pause\":true}");
  WY_TEST_CHECK(Has(takeover, "\"ok\":true"));
  WY_TEST_CHECK(Has(takeover, "\"active\":true"));
  WY_TEST_CHECK(Has(takeover, "\"revoked_sessions\":[\"agent-2\"]"));
  WY_TEST_CHECK(Has(takeover, "\"paused\":true"));
  WY_TEST_CHECK(Has(
      Command(runtime.ctx, "{\"command\":\"snapshot\",\"kind\":\"core\",\"category\":\"scene\"}"),
      "\"ok\":true"));
  const std::string denied_ai =
      Command(runtime.ctx, "{\"command\":\"debug.resume\",\"session_id\":\"agent-2\"}");
  WY_TEST_CHECK(Has(denied_ai, "\"ok\":false"));
  WY_TEST_CHECK(Has(denied_ai, "human takeover active"));
  WY_TEST_CHECK(
      Has(Command(runtime.ctx, "{\"command\":\"debug.resume\",\"session_id\":\"human-1\"}"),
          "\"ok\":true"));
  WY_TEST_CHECK(Has(
      Command(runtime.ctx, "{\"command\":\"debug.session.release\",\"session_id\":\"human-1\"}"),
      "\"takeover_released\":true"));
  WY_TEST_CHECK(Has(Command(runtime.ctx,
                            "{\"command\":\"debug.session.takeover\",\"session_id\":\"human-2\","
                            "\"lease_ms\":20}"),
                    "\"ok\":true"));
  std::this_thread::sleep_for(std::chrono::milliseconds(60));
  WY_TEST_CHECK(Has(Command(runtime.ctx,
                            "{\"command\":\"debug.session.acquire\",\"session_id\":\"next\","
                            "\"mode\":\"control\",\"lease_ms\":60000}"),
                    "\"ok\":true"));
  const std::string listed = Command(runtime.ctx, "{\"command\":\"debug.session.list\"}");
  WY_TEST_CHECK(Has(listed, "\"id\":\"next\""));
  WY_TEST_CHECK(!Has(listed, "\"id\":\"human-2\""));
  WY_TEST_CHECK(
      Has(Command(runtime.ctx, "{\"command\":\"debug.session.release\",\"session_id\":\"next\"}"),
          "\"released\":true"));
  DestroyRuntime(&runtime);
}

void TestDisabledTrackingAndHistory() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 10, 10, 1), WY_OK);
  // No debug command has run yet: instrumentation is inactive and the hot
  // paths did not allocate trace/counter state.
  const std::string disabled_state = Command(ctx, "{\"command\":\"debug.state\"}");
  WY_TEST_CHECK(Has(disabled_state, "\"tracking\":true"));
  WY_TEST_CHECK(Has(disabled_state, "\"frames\":0"));
  WY_TEST_CHECK(Has(disabled_state, "\"events\":0"));
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 10, 10, 1), WY_OK);
  const std::string active_state = Command(ctx, "{\"command\":\"debug.state\"}");
  WY_TEST_CHECK(Has(active_state, "\"frames\":1"));
  WY_TEST_CHECK(!Has(active_state, "\"events\":0"));
  wy_context_destroy(ctx);

  Runtime runtime;
  WY_TEST_CHECK(BuildRuntime(&runtime));
  if (runtime.ctx == nullptr) {
    return;
  }
  const std::string messages = [&]() {
    wy_buffer* buffer = nullptr;
    WY_TEST_CHECK_EQ(wy_app_snapshot_json(runtime.app, WY_DIAG_RUNTIME_MESSAGES, &buffer), WY_OK);
    return ReadBuffer(buffer);
  }();
  WY_TEST_CHECK(Has(messages,
                    "\"history_meta\":{\"schema\":\"wenyi.runtime.message_history\","
                    "\"schema_version\":1"));
  const std::string tasks = [&]() {
    wy_buffer* buffer = nullptr;
    WY_TEST_CHECK_EQ(wy_app_snapshot_json(runtime.app, WY_DIAG_RUNTIME_TASKS, &buffer), WY_OK);
    return ReadBuffer(buffer);
  }();
  WY_TEST_CHECK(Has(tasks,
                    "\"history_meta\":{\"schema\":\"wenyi.runtime.task_history\","
                    "\"schema_version\":1"));
  DestroyRuntime(&runtime);
}

}  // namespace

int main() {
  TestIdentityAndProtocol();
  TestPauseStepAndBreakpoints();
  TestCheckpointRestore();
  TestReplayDeterminism();
  TestRecordReplay();
  TestDiffBundleStack();
  TestExpandedCheckpointRestore();
  TestExpandedTopologyCheckpointV3();
  TestSymbolizationAndCrashContext();
  TestSessionLeaseAndTakeover();
  TestDisabledTrackingAndHistory();
  if (wenyi_test::Failures() != 0) {
    std::cerr << "wenyi_debug_control: " << wenyi_test::Failures() << " failure(s)\n";
    return 1;
  }
  std::cout << "wenyi_debug_control: all checks passed\n";
  return 0;
}
