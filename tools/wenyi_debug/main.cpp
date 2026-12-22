// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// wenyi_debug: versioned JSONL AI CLI for the diagnostics control protocol.
//
// Modes:
//   --selftest            run a deterministic in-process protocol round-trip
//   --session --script F  drive an in-process headless fixture with JSONL
//   --attach PIPE --script F  drive a live target over its inspector pipe
//   --replay F            replay a recorded JSONL script on a fresh fixture
//
// Exit codes are stable: 0 ok, 2 usage, 3 command failed, 4 IO/connect,
// 5 protocol/schema, 6 timeout.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <process.h>
#include <windows.h>
#endif

#include "inspector_client.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

namespace {

constexpr int kExitOk = 0;
constexpr int kExitUsage = 2;
constexpr int kExitCommand = 3;
constexpr int kExitIo = 4;
constexpr int kExitProtocol = 5;
constexpr int kExitTimeout = 6;

struct Options {
  bool selftest = false;
  bool crash_selftest = false;
  bool crash_child = false;
  bool crash_child_minidump = false;
  std::string crash_dir;
  bool session = false;
  std::string attach;
  std::string script;
  std::string command;
  std::string replay;
  std::string out;
  std::string bundle;
};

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

bool Has(std::string_view text, std::string_view needle) {
  return text.find(needle) != std::string_view::npos;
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

wy_component MakeComponent(wy_context* ctx, uint32_t type, const char* debug_name,
                           const char* a11y_name, int32_t role) {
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
  const wy_status status = wy_component_create(page->scene_context, &desc, &root);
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
      wy_store_get(fixture->store, fixture->counter_slice, fixture->counter_key, &value);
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
  fixture->greeting =
      MakeComponent(fixture->ctx, WY_TYPE_TEXT, "greeting.text", "Greeting", WY_A11Y_ROLE_LABEL);
  fixture->button =
      MakeComponent(fixture->ctx, WY_TYPE_BUTTON, "action.save", "Save", WY_A11Y_ROLE_BUTTON);
  const wy_component input =
      MakeComponent(fixture->ctx, WY_TYPE_INPUT, "search.query", "Search", WY_A11Y_ROLE_TEXT_INPUT);
  const wy_component password =
      MakeComponent(fixture->ctx, WY_TYPE_INPUT, "login.password", "Password",
                    WY_A11Y_ROLE_TEXT_INPUT);
  const wy_value secure = wy_value_bool(1);
  wy_component_set(fixture->ctx, password, WY_PROP_SECURE, &secure);
  if (fixture->greeting == 0 || fixture->button == 0 || input == 0 || password == 0) {
    return false;
  }
  wy_component_set_str(fixture->ctx, fixture->greeting, WY_PROP_TEXT, "hello", 5);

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
  if (wy_store_slice_create(fixture->store, &slice_desc, &fixture->counter_slice) != WY_OK) {
    return false;
  }
  const wy_value initial = wy_value_i64(5);
  wy_store_set(fixture->store, fixture->counter_slice, fixture->counter_key, &initial);
  const wy_value label = wy_value_str("bound", 5);
  wy_store_set(fixture->store, fixture->counter_slice, fixture->text_key, &label);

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
  if (wy_selector_create(fixture->store, &selector_desc, &selector) != WY_OK) {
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
  if (wy_app_window_register(fixture->app, &window_desc, &fixture->window) != WY_OK) {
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
  if (wy_app_route_register(fixture->app, &route_desc, &fixture->route) != WY_OK) {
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

int PartialResponseStatus(const std::string& response) {
  if (response.empty()) {
    return kExitProtocol;
  }
  if (!Has(response, "\"schema\":\"wenyi.debug.response\"") ||
      !Has(response, "\"schema_version\":1")) {
    return kExitProtocol;
  }
  if (Has(response, "\"ok\":true")) {
    return kExitOk;
  }
  if (Has(response, "\"status_name\":\"timeout\"")) {
    return kExitTimeout;
  }
  return kExitCommand;
}

std::string Command(wy_context* ctx, const std::string& json, int* exit_code) {
  wy_buffer* buffer = nullptr;
  const wy_status status = wy_context_debug_command_json(
      ctx, json.data(), static_cast<uint32_t>(json.size()), &buffer);
  if (status != WY_OK) {
    if (exit_code != nullptr) {
      *exit_code = status == WY_ERR_TIMEOUT ? kExitTimeout : kExitCommand;
    }
    return std::string("{\"ok\":false,\"status\":") + std::to_string(status) + "}";
  }
  const std::string response = ReadBuffer(buffer);
  if (exit_code != nullptr) {
    *exit_code = PartialResponseStatus(response);
  }
  return response;
}

std::string ReadTextFile(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file.good()) {
    return {};
  }
  return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

std::string CommandPath(const std::string& path) {
  std::string normalized = path;
  std::replace(normalized.begin(), normalized.end(), '\\', '/');
  return normalized;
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
    } else if (character == '{') {
      ++depth;
    } else if (character == '}') {
      --depth;
      if (depth == 0) {
        return response.substr(begin, index - begin + 1);
      }
    }
  }
  return {};
}

std::string TempRoot() {
  std::error_code error;
  const std::filesystem::path root =
      std::filesystem::temp_directory_path(error) / "wenyi_debug_cli";
  std::filesystem::create_directories(root, error);
  return root.generic_string();
}

bool WriteText(const std::string& path, std::string_view text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  if (!file.good()) {
    return false;
  }
  file.write(text.data(), static_cast<std::streamsize>(text.size()));
  return file.good();
}

int RunScript(wy_context* ctx, const std::string& script, const std::string& out_path) {
  std::ifstream file(script);
  if (!file.good()) {
    std::fprintf(stderr, "wenyi_debug: cannot open script %s\n", script.c_str());
    return kExitIo;
  }
  std::ofstream out;
  if (!out_path.empty()) {
    out.open(out_path, std::ios::binary | std::ios::trunc);
    if (!out.good()) {
      return kExitIo;
    }
  }
  std::string line;
  int result = kExitOk;
  while (std::getline(file, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty() || line[0] == '#') {
      continue;
    }
    int command_result = kExitOk;
    const std::string response = Command(ctx, line, &command_result);
    std::printf("%s\n", response.c_str());
    if (out.is_open()) {
      out << response << '\n';
    }
    if (command_result != kExitOk) {
      result = command_result;
    }
  }
  return result;
}

#if defined(_WIN32)
// ASan handles access violations before the user exception filter.  The crash
// selftest deliberately raises one to verify the installed handler, so disable
// ASan's SEGV interception in the spawned child while preserving other options.
struct ScopedCrashChildAsanOptions {
  bool had_original = false;
  std::string original;

  ScopedCrashChildAsanOptions() {
    if (const char* value = std::getenv("ASAN_OPTIONS")) {
      had_original = true;
      original = value;
    }
    std::string options = original;
    if (options.find("handle_segv=0") == std::string::npos) {
      if (!options.empty()) {
        options.push_back(':');
      }
      options += "handle_segv=0";
    }
    _putenv_s("ASAN_OPTIONS", options.c_str());
  }

  ~ScopedCrashChildAsanOptions() {
    _putenv_s("ASAN_OPTIONS", had_original ? original.c_str() : "");
  }
};

int RunCrashChild(const std::string& directory, bool minidump) {
  if (minidump) {
    _putenv_s("WENYI_CRASH_MINIDUMP", "1");
  } else {
    _putenv_s("WENYI_CRASH_MINIDUMP", "");
  }
  const wy_status install = wy_diagnostics_install_crash_handler(directory.c_str(), 0);
  _putenv_s("WENYI_CRASH_MINIDUMP", "");
  if (install != WY_OK) {
    std::fprintf(stderr, "wenyi_debug: crash handler install failed: %d\n",
                 static_cast<int>(install));
    return kExitIo;
  }
  std::printf("wenyi_debug: crash child armed\n");
  std::fflush(stdout);
  RaiseException(0xC0000005u, EXCEPTION_NONCONTINUABLE, 0, nullptr);
  return kExitCommand;
}

bool ReadFilePrefix(const std::filesystem::path& path, char* out, size_t count,
                    uint64_t* size_out) {
  std::error_code size_error;
  const auto size = std::filesystem::file_size(path, size_error);
  if (size_error) {
    return false;
  }
  if (size_out != nullptr) {
    *size_out = static_cast<uint64_t>(size);
  }
  std::ifstream file(path, std::ios::binary);
  if (!file.good()) {
    return false;
  }
  file.read(out, static_cast<std::streamsize>(count));
  return file.gcount() == static_cast<std::streamsize>(count);
}
#endif

int RunCrashSelftest(const std::string& out_dir) {
#if defined(_WIN32)
  ScopedCrashChildAsanOptions crash_child_asan_options;
  const std::string root = CommandPath(out_dir.empty() ? TempRoot() : out_dir);
  const std::string crash_dir = root + "/crash";
  const std::string minidump_crash_dir = root + "/crash_minidump";
  const std::string bundle_dir = root + "/bundle";
  std::error_code error;
  std::filesystem::create_directories(crash_dir, error);
  std::filesystem::create_directories(minidump_crash_dir, error);
  if (error) {
    std::fprintf(stderr, "wenyi_debug: cannot create crash selftest dir\n");
    return kExitIo;
  }
  char exe_path[MAX_PATH] = {};
  if (GetModuleFileNameA(nullptr, exe_path, MAX_PATH) == 0) {
    std::fprintf(stderr, "wenyi_debug: cannot resolve executable path\n");
    return kExitIo;
  }
  const char* arguments[] = {exe_path, "--crash-child", crash_dir.c_str(), nullptr};
  const intptr_t child = _spawnv(_P_WAIT, exe_path, arguments);
  if (child == -1) {
    std::fprintf(stderr, "wenyi_debug: spawn crash child failed\n");
    return kExitIo;
  }
  const std::filesystem::path crash_file = std::filesystem::path(crash_dir) / "crash.json";
  std::error_code file_error;
  const auto crash_size = std::filesystem::file_size(crash_file, file_error);
  if (file_error || crash_size == 0 || crash_size > 256u * 1024u) {
    std::fprintf(stderr, "wenyi_debug: crash child did not write bounded crash.json\n");
    return kExitCommand;
  }
  const std::string crash_text = ReadTextFile(crash_file.generic_string());
  if (!Has(crash_text, "\"schema\":\"wenyi.crash\"") ||
      !Has(crash_text, "\"kind\":\"crash\"") ||
      !Has(crash_text, "\"name\":\"access_violation\"") ||
      !Has(crash_text, "\"raw_pointers\":false") ||
      !Has(crash_text, "\"module\":\"") ||
      !Has(crash_text, "\"minidump\":{") ||
      !Has(crash_text, "\"requested\":false") ||
      !Has(crash_text, "\"written\":false") ||
      !Has(crash_text, "\"bundled\":false") ||
      Has(crash_text, "C:\\\\Users\\\\") || Has(crash_text, "C:/Users/")) {
    std::fprintf(stderr, "wenyi_debug: crash.json validation failed\n");
    return kExitCommand;
  }
  if (std::filesystem::exists(std::filesystem::path(crash_dir) / "crash.dmp")) {
    std::fprintf(stderr, "wenyi_debug: minidump written without opt-in\n");
    return kExitCommand;
  }

  const char* minidump_arguments[] = {exe_path, "--crash-child-minidump",
                                      minidump_crash_dir.c_str(), nullptr};
  const intptr_t minidump_child =
      _spawnv(_P_WAIT, exe_path, minidump_arguments);
  if (minidump_child == -1) {
    std::fprintf(stderr, "wenyi_debug: spawn minidump crash child failed\n");
    return kExitIo;
  }
  const std::filesystem::path minidump_json_path =
      std::filesystem::path(minidump_crash_dir) / "crash.json";
  const std::filesystem::path minidump_path =
      std::filesystem::path(minidump_crash_dir) / "crash.dmp";
  if (!std::filesystem::exists(minidump_json_path) ||
      !std::filesystem::exists(minidump_path)) {
    const std::string detail = std::filesystem::exists(minidump_json_path)
                                   ? ReadTextFile(minidump_json_path.generic_string())
                                   : std::string("<missing crash.json>");
    std::fprintf(stderr, "wenyi_debug: opt-in minidump artifacts missing: %s\n",
                 detail.substr(0, 2048).c_str());
    return kExitCommand;
  }
  char minidump_header[4] = {};
  uint64_t minidump_size = 0;
  if (!ReadFilePrefix(minidump_path, minidump_header, sizeof(minidump_header),
                      &minidump_size) ||
      std::memcmp(minidump_header, "MDMP", 4) != 0 || minidump_size == 0 ||
      minidump_size > 16u * 1024u * 1024u) {
    std::fprintf(stderr, "wenyi_debug: minidump header/size validation failed\n");
    return kExitCommand;
  }
  const std::string minidump_text = ReadTextFile(minidump_json_path.generic_string());
  if (!Has(minidump_text, "\"minidump\":{") ||
      !Has(minidump_text, "\"requested\":true") ||
      !Has(minidump_text, "\"written\":true") ||
      !Has(minidump_text, "\"artifact\":\"crash.dmp\"") ||
      !Has(minidump_text, "\"bundled\":false") ||
      Has(minidump_text, "C:\\\\Users\\\\") || Has(minidump_text, "C:/Users/")) {
    std::fprintf(stderr, "wenyi_debug: minidump crash.json validation failed\n");
    return kExitCommand;
  }
  Fixture fixture;
  if (!InitFixture(&fixture)) {
    DestroyFixture(&fixture);
    return kExitIo;
  }
  if (wy_diagnostics_install_crash_handler(crash_dir.c_str(), 0) != WY_OK) {
    DestroyFixture(&fixture);
    return kExitCommand;
  }
  wy_buffer* buffer = nullptr;
  const wy_status bundle_status = wy_diagnostics_bundle_write(
      fixture.ctx, fixture.app, bundle_dir.c_str(), WY_DIAG_BUNDLE_NO_CAPTURE, &buffer);
  const std::string manifest = ReadBuffer(buffer);
  wy_diagnostics_uninstall_crash_handler();
  DestroyFixture(&fixture);
  if (bundle_status != WY_OK || !Has(manifest, "\"handler_installed\":true") ||
      !Has(manifest, "\"artifact_included\":true") ||
      !Has(manifest, "\"minidump_bundled\":false") ||
      !std::filesystem::exists(std::filesystem::path(bundle_dir) / "crash.json") ||
      std::filesystem::exists(std::filesystem::path(bundle_dir) / "crash.dmp")) {
    std::fprintf(stderr, "wenyi_debug: crash bundle linkage failed\n");
    return kExitCommand;
  }
  std::printf("wenyi_debug: crash selftest ok artifacts=%s\n", root.c_str());
  return kExitOk;
#else
  (void)out_dir;
  std::fprintf(stderr, "wenyi_debug: crash selftest is Windows-only\n");
  return kExitIo;
#endif
}

int RunSelftest(const std::string& out_dir) {
  Fixture fixture;
  if (!InitFixture(&fixture)) {
    std::fprintf(stderr, "wenyi_debug: fixture creation failed\n");
    DestroyFixture(&fixture);
    return kExitIo;
  }
  const std::string root = CommandPath(out_dir.empty() ? TempRoot() : out_dir);
  std::error_code error;
  std::filesystem::create_directories(root, error);
  int result = kExitOk;
  auto require = [&](const std::string& json, bool ok = true) {
    int command_result = kExitOk;
    const std::string response = Command(fixture.ctx, json, &command_result);
    std::printf("%s\n", response.c_str());
    if (ok && command_result != kExitOk) {
      result = command_result;
    }
    return response;
  };
  require("{\"schema\":\"wenyi.debug.command\",\"schema_version\":1,\"id\":1,\"command\":\"info\"}");
  require("{\"id\":2,\"command\":\"snapshot\",\"kind\":\"core\",\"category\":\"scene\"}");
  require("{\"id\":3,\"command\":\"snapshot\",\"kind\":\"runtime\",\"category\":\"stores\"}");
  require("{\"id\":4,\"command\":\"debug.state\"}");
  require("{\"id\":5,\"command\":\"input.pointer\",\"event\":\"down\",\"x\":10,\"y\":10,\"button\":1}");
  require("{\"id\":6,\"command\":\"input.pointer\",\"event\":\"up\",\"x\":10,\"y\":10,\"button\":1}");
  require("{\"id\":7,\"command\":\"debug.pause\"}");
  require("{\"id\":8,\"command\":\"debug.step\",\"kind\":\"frame\"}");
  require("{\"id\":9,\"command\":\"debug.breakpoint.add\",\"domain\":\"state\",\"target\":273,"
          "\"condition\":{\"source\":\"state\",\"id\":273,\"key\":1,\"op\":\"eq\",\"value\":9}}");
  require("{\"id\":10,\"command\":\"debug.watch.add\",\"label\":\"count\","
          "\"condition\":{\"source\":\"state\",\"id\":273,\"key\":1}}");
  require("{\"id\":11,\"command\":\"debug.resume\"}");
  const wy_value nine = wy_value_i64(9);
  wy_store_set(fixture.store, fixture.counter_slice, fixture.counter_key, &nine);
  const std::string stopped = require("{\"id\":12,\"command\":\"debug.state\"}");
  if (!Has(stopped, "\"paused\":true")) {
    std::fprintf(stderr, "wenyi_debug: state breakpoint did not pause\n");
    result = kExitCommand;
  }
  const std::string checkpoint = require("{\"id\":13,\"command\":\"debug.checkpoint\"}");
  const std::string checkpoint_path = root + "/checkpoint.json";
  const std::string checkpoint_document = ExtractResultObject(checkpoint);
  if (!checkpoint_document.empty()) {
    WriteText(checkpoint_path, checkpoint_document);
  }
  const wy_value five = wy_value_i64(5);
  wy_store_set(fixture.store, fixture.counter_slice, fixture.counter_key, &five);
  require("{\"id\":14,\"command\":\"debug.restore\",\"path\":\"" + checkpoint_path + "\"}");
  require("{\"id\":15,\"command\":\"diff\",\"before\":{\"a\":1,\"b\":{\"c\":2}},"
          "\"after\":{\"a\":2,\"b\":{\"c\":2}},\"ignore\":[\"/b/**\"]}");
  require("{\"id\":16,\"command\":\"stack\",\"max_frames\":8}");
  require("{\"id\":17,\"command\":\"error.context\"}");
  require("{\"id\":18,\"command\":\"capture\",\"path\":\"" + root + "/frame.bmp\"}");
  require("{\"id\":18,\"command\":\"capture\",\"path\":\"" + root + "/frame2.bmp\"}");
  require("{\"id\":18,\"command\":\"image.diff\",\"before_path\":\"" + root +
          "/frame.bmp\",\"after_path\":\"" + root + "/frame2.bmp\"}");
  require("{\"id\":19,\"command\":\"bundle.write\",\"path\":\"" + root + "/bundle\"}");
  const std::string replay_path = root + "/replay.jsonl";
  WriteText(replay_path,
            "{\"record\":\"meta\",\"schema_version\":1}\n"
            "{\"record\":\"frame\",\"dt\":0.016}\n"
            "{\"type\":0,\"x\":20,\"y\":20,\"button\":1}\n"
            "{\"type\":1,\"x\":20,\"y\":20,\"button\":1}\n"
            "{\"record\":\"frame\",\"dt\":0.016}\n");
  require("{\"id\":20,\"command\":\"debug.resume\"}");
  require("{\"id\":21,\"command\":\"replay.run\",\"path\":\"" + replay_path + "\"}");
  require("{\"id\":22,\"command\":\"debug.breakpoint.clear\"}");
  require("{\"id\":23,\"command\":\"debug.watch.clear\"}");
  require("{\"id\":24,\"command\":\"quit\"}");
  if (result == kExitOk) {
    std::printf("wenyi_debug: selftest ok artifacts=%s\n", root.c_str());
  } else {
    std::fprintf(stderr, "wenyi_debug: selftest failed\n");
  }
  DestroyFixture(&fixture);
  return result;
}

int RunReplay(const std::string& path) {
  Fixture fixture;
  if (!InitFixture(&fixture)) {
    DestroyFixture(&fixture);
    return kExitIo;
  }
  const std::string text = ReadTextFile(path);
  if (text.empty()) {
    DestroyFixture(&fixture);
    return kExitIo;
  }
  wy_buffer* buffer = nullptr;
  const wy_status status = wy_context_replay_jsonl(
      fixture.ctx, text.data(), static_cast<uint32_t>(text.size()), 0, &buffer);
  const std::string result = ReadBuffer(buffer);
  std::printf("%s\n", result.c_str());
  DestroyFixture(&fixture);
  return status == WY_OK ? kExitOk : kExitCommand;
}

void PrintUsage() {
  std::printf(
      "usage: wenyi_debug --selftest [--out DIR]\n"
      "       wenyi_debug --crash-selftest [--out DIR]\n"
      "       wenyi_debug --session --script FILE [--out responses.jsonl]\n"
      "       wenyi_debug --attach PIPE --script FILE\n"
      "       wenyi_debug --command JSON [--attach PIPE]\n"
      "       wenyi_debug --replay FILE\n"
      "The command language is versioned JSONL; see manual/diagnostics.md.\n");
}

bool ParseOptions(int argc, char** argv, Options* options) {
  for (int index = 1; index < argc; ++index) {
    const std::string arg = argv[index];
    const auto next = [&]() -> std::string {
      if (index + 1 >= argc) {
        return {};
      }
      return argv[++index];
    };
    if (arg == "--selftest") {
      options->selftest = true;
    } else if (arg == "--crash-selftest") {
      options->crash_selftest = true;
    } else if (arg == "--crash-child" || arg == "--crash-child-minidump") {
      options->crash_child = true;
      options->crash_child_minidump = arg == "--crash-child-minidump";
      options->crash_dir = next();
      if (options->crash_dir.empty()) return false;
    } else if (arg == "--session") {
      options->session = true;
    } else if (arg == "--attach") {
      options->attach = next();
      if (options->attach.empty()) return false;
    } else if (arg == "--script") {
      options->script = next();
      if (options->script.empty()) return false;
    } else if (arg == "--command") {
      options->command = next();
      if (options->command.empty()) return false;
    } else if (arg == "--replay") {
      options->replay = next();
      if (options->replay.empty()) return false;
    } else if (arg == "--out") {
      options->out = next();
      if (options->out.empty()) return false;
    } else if (arg == "--bundle") {
      options->bundle = next();
      if (options->bundle.empty()) return false;
    } else if (arg == "--help" || arg == "-h") {
      PrintUsage();
      std::exit(kExitOk);
    } else {
      return false;
    }
  }
  return true;
}

int RunAttach(const Options& options) {
  wenyi::inspector::PipeClient client;
  if (!client.Connect(options.attach, 5000)) {
    std::fprintf(stderr, "wenyi_debug: connect failed: %s\n", options.attach.c_str());
    return kExitIo;
  }
  int result = kExitOk;
  auto send = [&](const std::string& line) {
    std::string response;
    if (!client.Request(line, &response, 5000)) {
      result = kExitTimeout;
      return false;
    }
    std::printf("%s\n", response.c_str());
    const int status = PartialResponseStatus(response);
    if (status != kExitOk) {
      result = status;
    }
    return true;
  };
  if (!options.command.empty()) {
    send(options.command);
  } else if (!options.script.empty()) {
    std::ifstream file(options.script);
    if (!file.good()) {
      return kExitIo;
    }
    std::string line;
    while (std::getline(file, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line.empty() || line[0] == '#') continue;
      if (!send(line)) break;
    }
  } else {
    return kExitUsage;
  }
  client.Close();
  return result;
}

}  // namespace

int main(int argc, char** argv) {
  Options options;
  if (!ParseOptions(argc, argv, &options)) {
    PrintUsage();
    return kExitUsage;
  }
  if (options.crash_child) {
#if defined(_WIN32)
    return RunCrashChild(options.crash_dir, options.crash_child_minidump);
#else
    return kExitIo;
#endif
  }
  if (options.crash_selftest) {
    return RunCrashSelftest(options.out);
  }
  if (options.selftest) {
    return RunSelftest(options.out);
  }
  if (!options.replay.empty()) {
    return RunReplay(options.replay);
  }
  if (!options.attach.empty()) {
    return RunAttach(options);
  }
  if (options.session || !options.command.empty()) {
    Fixture fixture;
    if (!InitFixture(&fixture)) {
      DestroyFixture(&fixture);
      return kExitIo;
    }
    int result = kExitOk;
    if (!options.command.empty()) {
      const std::string response = Command(fixture.ctx, options.command, &result);
      std::printf("%s\n", response.c_str());
    } else {
      result = RunScript(fixture.ctx, options.script, options.out);
    }
    if (!options.bundle.empty()) {
      const std::string command = "{\"command\":\"bundle.write\",\"path\":\"" +
                                  CommandPath(options.bundle) + "\"}";
      int bundle_result = kExitOk;
      Command(fixture.ctx, command, &bundle_result);
      if (bundle_result != kExitOk) {
        result = bundle_result;
      }
    }
    DestroyFixture(&fixture);
    return result;
  }
  PrintUsage();
  return kExitUsage;
}
