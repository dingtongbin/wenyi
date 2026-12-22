// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "transport.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <utility>

#include "inspector_client.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

namespace wenyi::mcp {
namespace {

struct Fixture {
  wy_context* ctx = nullptr;
  wy_app* app = nullptr;
  wy_store* store = nullptr;
  wy_store_slice counter_slice = 0;
  wy_component greeting = 0;
  wy_component button = 0;
  wy_app_window window = 0;
  wy_app_route route = 0;
  uint64_t counter_key = 1;
  uint64_t text_key = 2;
  uint64_t message_id = 0x555;
  int task_runs = 0;
};

wy_str Str(const char* text) {
  wy_str value = {};
  value.data = text;
  value.len = static_cast<uint32_t>(std::strlen(text));
  value.flags = WY_STR_STATIC;
  return value;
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

wy_context* CreateContext() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 480;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  return wy_context_create(&config);
}

wy_component MakeComponent(wy_context* ctx, uint32_t type,
                           const char* debug_name, const char* a11y_name,
                           int32_t role) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = type;
  desc.parent = wy_context_root(ctx);
  desc.debug_name = Str(debug_name);
  desc.a11y_name = Str(a11y_name);
  desc.a11y_role = role;
  wy_component component = 0;
  if (wy_component_create(ctx, &desc, &component) != WY_OK) {
    return 0;
  }
  return component;
}

wy_status WY_CALL BuildHome(void* user, const wy_app_page_context* page,
                            wy_component* out_root) {
  (void)user;
  if (page == nullptr || out_root == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_TEXT;
  desc.parent = page->parent;
  desc.debug_name = Str("page.home.root");
  desc.a11y_name = Str("Home");
  desc.a11y_role = WY_A11Y_ROLE_LABEL;
  wy_component root = 0;
  const wy_status status =
      wy_component_create(page->scene_context, &desc, &root);
  if (status == WY_OK) {
    wy_component_set_str(page->scene_context, root, WY_PROP_TEXT, "home", 4);
    *out_root = root;
  }
  return status;
}

wy_status WY_CALL ComputePlusOne(void* user, wy_value* out) {
  auto* fixture = static_cast<Fixture*>(user);
  if (fixture == nullptr || out == nullptr || fixture->store == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_value value = wy_value_zero();
  const wy_status status =
      wy_store_get(fixture->store, fixture->counter_slice,
                   fixture->counter_key, &value);
  if (status != WY_OK) {
    return status;
  }
  *out = wy_value_i64(value.i64 + 1);
  return WY_OK;
}

void WY_CALL OnMessage(void* user, wy_app_window sender, wy_app_window target,
                       wy_app_message message, const wy_value* payload) {
  (void)user;
  (void)sender;
  (void)target;
  (void)message;
  (void)payload;
}

void WY_CALL OnTask(void* user) {
  auto* fixture = static_cast<Fixture*>(user);
  if (fixture != nullptr) {
    ++fixture->task_runs;
  }
}

bool InitFixture(Fixture* fixture) {
  fixture->ctx = CreateContext();
  if (fixture->ctx == nullptr) {
    return false;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{10, 16, 28, 255};
  wy_node_set_style(fixture->ctx, wy_context_root(fixture->ctx), &root_style);
  fixture->greeting = MakeComponent(fixture->ctx, WY_TYPE_TEXT,
                                    "greeting.text", "Greeting",
                                    WY_A11Y_ROLE_LABEL);
  fixture->button = MakeComponent(fixture->ctx, WY_TYPE_BUTTON, "action.save",
                                  "Save", WY_A11Y_ROLE_BUTTON);
  const wy_component input =
      MakeComponent(fixture->ctx, WY_TYPE_INPUT, "search.query", "Search",
                    WY_A11Y_ROLE_TEXT_INPUT);
  const wy_component password =
      MakeComponent(fixture->ctx, WY_TYPE_INPUT, "login.password", "Password",
                    WY_A11Y_ROLE_TEXT_INPUT);
  const wy_value secure = wy_value_bool(1);
  wy_component_set(fixture->ctx, password, WY_PROP_SECURE, &secure);
  if (fixture->greeting == 0 || fixture->button == 0 || input == 0 ||
      password == 0) {
    return false;
  }
  wy_component_set_str(fixture->ctx, fixture->greeting, WY_PROP_TEXT, "hello",
                       5);

  wy_app_config app_config = {};
  wy_app_config_init(&app_config);
  app_config.context = fixture->ctx;
  if (wy_app_create(&app_config, &fixture->app) != WY_OK) {
    return false;
  }
  fixture->store = wy_app_store(fixture->app);
  if (fixture->store == nullptr) {
    return false;
  }
  wy_store_field_desc fields[2] = {};
  fields[0].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  fields[0].key = fixture->counter_key;
  fields[0].value_kind = WY_VALUE_I64;
  fields[0].name = Str("count");
  fields[1].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  fields[1].key = fixture->text_key;
  fields[1].value_kind = WY_VALUE_STR;
  fields[1].name = Str("label");
  wy_store_slice_desc slice_desc = {};
  slice_desc.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  slice_desc.id = 0x111;
  slice_desc.scope = WY_STORE_SCOPE_APP;
  slice_desc.name = Str("app.counter");
  slice_desc.fields = fields;
  slice_desc.field_count = 2;
  if (wy_store_slice_create(fixture->store, &slice_desc,
                            &fixture->counter_slice) != WY_OK) {
    return false;
  }
  const wy_value initial = wy_value_i64(5);
  wy_store_set(fixture->store, fixture->counter_slice, fixture->counter_key,
               &initial);
  const wy_value label = wy_value_str("bound", 5);
  wy_store_set(fixture->store, fixture->counter_slice, fixture->text_key,
               &label);

  wy_selector_dep dependency = {};
  dependency.struct_size = WY_SELECTOR_DEP_MIN_SIZE;
  dependency.slice = fixture->counter_slice;
  dependency.key = fixture->counter_key;
  wy_selector_desc selector_desc = {};
  selector_desc.struct_size = WY_SELECTOR_DESC_MIN_SIZE;
  selector_desc.id = 0x222;
  selector_desc.name = Str("app.countPlusOne");
  selector_desc.dependencies = &dependency;
  selector_desc.dependency_count = 1;
  selector_desc.compute = ComputePlusOne;
  selector_desc.user = fixture;
  wy_selector selector = 0;
  if (wy_selector_create(fixture->store, &selector_desc, &selector) !=
      WY_OK) {
    return false;
  }
  wy_store_binding_desc binding_desc = {};
  binding_desc.struct_size = WY_STORE_BINDING_DESC_MIN_SIZE;
  binding_desc.source_kind = WY_BINDING_SOURCE_SLICE;
  binding_desc.property = WY_PROP_TEXT;
  binding_desc.slice = fixture->counter_slice;
  binding_desc.key = fixture->text_key;
  binding_desc.component = fixture->greeting;
  wy_binding binding = 0;
  if (wy_store_bind(fixture->store, &binding_desc, &binding) != WY_OK) {
    return false;
  }

  wy_app_window_desc window_desc = {};
  window_desc.struct_size = WY_APP_WINDOW_DESC_MIN_SIZE;
  window_desc.id = 0x333;
  window_desc.name = Str("main-window");
  if (wy_app_window_register(fixture->app, &window_desc, &fixture->window) !=
      WY_OK) {
    return false;
  }
  wy_store_field_desc param_fields[1] = {};
  param_fields[0].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  param_fields[0].key = 1;
  param_fields[0].value_kind = WY_VALUE_STR;
  param_fields[0].name = Str("tab");
  wy_app_route_desc route_desc = {};
  route_desc.struct_size = WY_APP_ROUTE_DESC_MIN_SIZE;
  route_desc.id = 0x444;
  route_desc.path = Str("/home/:tab");
  route_desc.name = Str("home");
  route_desc.params = param_fields;
  route_desc.param_count = 1;
  wy_app_page_ops ops = {};
  ops.struct_size = WY_APP_PAGE_OPS_MIN_SIZE;
  ops.build = BuildHome;
  route_desc.ops = &ops;
  if (wy_app_route_register(fixture->app, &route_desc, &fixture->route) !=
      WY_OK) {
    return false;
  }
  const wy_str page_path = Str("/home/debug");
  wy_app_router_navigate_path(fixture->app, page_path, nullptr, 0);

  wy_app_message_subscription_desc sub_desc = {};
  sub_desc.struct_size = WY_APP_MESSAGE_SUBSCRIPTION_DESC_MIN_SIZE;
  sub_desc.message = fixture->message_id;
  sub_desc.callback = OnMessage;
  wy_app_message_subscription subscription = 0;
  wy_app_message_subscribe(fixture->app, &sub_desc, &subscription);
  const wy_value payload = wy_value_str("ping", 4);
  wy_app_message_send(fixture->app, 0, 0, fixture->message_id, &payload);
  wy_app_post_task(fixture->app, OnTask, fixture, nullptr);

  if (wy_context_commit(fixture->ctx, WY_COMMIT_FORCE) == 0) {
    return false;
  }
  return true;
}

void DestroyFixture(Fixture* fixture) {
  if (fixture->app != nullptr) {
    wy_app_destroy(fixture->app);
    fixture->app = nullptr;
  }
  if (fixture->ctx != nullptr) {
    wy_context_destroy(fixture->ctx);
    fixture->ctx = nullptr;
  }
}

class SessionTransport final : public DebugTransport {
 public:
  SessionTransport() = default;
  ~SessionTransport() override { Close(); }

  bool Open(std::string* error) override {
    if (fixture_.ctx != nullptr) {
      return true;
    }
    if (!InitFixture(&fixture_)) {
      DestroyFixture(&fixture_);
      if (error != nullptr) {
        *error = "session fixture creation failed";
      }
      return false;
    }
    return true;
  }

  void Close() override { DestroyFixture(&fixture_); }

  bool Execute(const std::string& command_json, uint32_t timeout_ms,
               std::string* response, std::string* error) override {
    (void)timeout_ms;
    if (fixture_.ctx == nullptr) {
      if (error != nullptr) {
        *error = "session transport is closed";
      }
      return false;
    }
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_debug_command_json(
        fixture_.ctx, command_json.data(),
        static_cast<uint32_t>(command_json.size()), &buffer);
    if (status != WY_OK) {
      if (error != nullptr) {
        *error = "diagnostics command status " + std::to_string(status);
      }
      if (buffer != nullptr) {
        wy_buffer_release(buffer);
      }
      return false;
    }
    *response = ReadBuffer(buffer);
    return true;
  }

  const char* kind() const override { return "session"; }

 private:
  Fixture fixture_;
};

class PipeTransport final : public DebugTransport {
 public:
  PipeTransport(std::string pipe_name, uint32_t connect_timeout_ms)
      : pipe_name_(std::move(pipe_name)),
        connect_timeout_ms_(connect_timeout_ms) {}
  ~PipeTransport() override { Close(); }

  bool Open(std::string* error) override {
    if (client_.connected()) {
      return true;
    }
    if (!client_.Connect(pipe_name_, connect_timeout_ms_)) {
      if (error != nullptr) {
        *error = "inspector pipe connect failed";
      }
      return false;
    }
    return true;
  }

  void Close() override { client_.Close(); }

  bool Execute(const std::string& command_json, uint32_t timeout_ms,
               std::string* response, std::string* error) override {
    if (!client_.SendLine(command_json)) {
      if (error != nullptr) {
        *error = "inspector pipe send failed";
      }
      return false;
    }
    if (!client_.ReadLine(response, timeout_ms)) {
      if (error != nullptr) {
        *error = client_.connected() ? "timeout" : "inspector pipe read failed";
      }
      return false;
    }
    return true;
  }

  const char* kind() const override { return "attach"; }

 private:
  std::string pipe_name_;
  uint32_t connect_timeout_ms_ = 5000;
  inspector::PipeClient client_;
};

}  // namespace

std::unique_ptr<DebugTransport> MakeSessionTransport() {
  return std::make_unique<SessionTransport>();
}

std::unique_ptr<DebugTransport> MakePipeTransport(std::string pipe_name,
                                                  uint32_t connect_timeout_ms) {
  return std::make_unique<PipeTransport>(std::move(pipe_name),
                                         connect_timeout_ms);
}

}  // namespace wenyi::mcp
