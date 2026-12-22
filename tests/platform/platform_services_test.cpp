// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <string>
#include <vector>

#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_platform.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <shlobj.h>

#include <atomic>
#include <chrono>
#include <thread>
#endif

namespace {

wy_component CreateEditor(wy_context* ctx, uint32_t type, wy_component parent,
                          const char* placeholder) {
  wy_component_desc desc = {};
  desc.struct_size = WY_COMPONENT_DESC_MIN_SIZE;
  desc.type_id = type;
  desc.parent = parent;
  wy_component editor = 0;
  if (wy_component_create(ctx, &desc, &editor) != WY_OK) {
    return 0;
  }
  wy_component_set_str(ctx, editor, WY_PROP_PLACEHOLDER, placeholder,
                       static_cast<uint32_t>(std::strlen(placeholder)));
  wy_a11y_info info = {};
  wy_a11y_info_init(&info);
  info.role = WY_A11Y_ROLE_TEXT_INPUT;
  info.name = placeholder;
  info.input_scope = WY_INPUT_SCOPE_TEXT;
  wy_component_set_a11y(ctx, editor, &info);
  return editor;
}

void SetEditorText(wy_context* ctx, wy_component editor, const std::string& text) {
  wy_component_set_str(ctx, editor, WY_PROP_TEXT, text.data(), static_cast<uint32_t>(text.size()));
}

void SetEditorSelection(wy_context* ctx, wy_component editor, int64_t start, int64_t end) {
  wy_value args[2] = {wy_value_i64(start), wy_value_i64(end)};
  wy_component_invoke(ctx, editor, WY_ACTION_SET_SELECTION, args, 2, nullptr);
}

void SetEditorCaret(wy_context* ctx, wy_component editor, int64_t caret) {
  wy_value args[1] = {wy_value_i64(caret)};
  wy_component_invoke(ctx, editor, WY_ACTION_SET_CARET, args, 1, nullptr);
}

std::string EditorText(wy_context* ctx, wy_component editor) {
  wy_str value = {};
  if (wy_component_get_str(ctx, editor, WY_PROP_TEXT, &value) != WY_OK) {
    return {};
  }
  return std::string(value.data != nullptr ? value.data : "", value.len);
}

void FocusEditor(wy_context* ctx, wy_component editor) { wy_node_set_focus(ctx, editor, 1); }

struct FakeWindow {
  int32_t width = 320;
  int32_t height = 200;
  bool created = false;
};

struct FakeEvent {
  int32_t type = 0;
  float x = 0.0f;
  float y = 0.0f;
  std::vector<std::string> paths;
  std::string text;
};

struct FakeDialogResult {
  uint64_t request_id = 0;
  wy_status status = WY_OK;
  bool canceled = false;
  bool ready = false;
  std::vector<std::string> paths;
};

struct FakeState {
  FakeWindow window;
  std::deque<FakeEvent> events;
  std::deque<FakeDialogResult> dialogs;
  std::string event_text;
  std::vector<std::string> event_paths;
  std::vector<const char*> event_path_ptrs;
  std::vector<std::string> dialog_paths;
  std::vector<const char*> dialog_path_ptrs;
  std::string clipboard;
  uint64_t next_dialog_id = 1;
  int open_calls = 0;
  int save_calls = 0;
  int message_calls = 0;
  int32_t message_result = 0;
  std::string last_dialog_title;
  std::string last_dialog_location;
  std::string last_filter_name;
  std::string last_filter_pattern;
  bool last_allow_multiple = false;
  uint32_t last_message_flags = 0;
  std::string last_message_title;
  std::vector<std::string> last_message_buttons;
};

FakeState g_fake;

alignas(8) unsigned char g_window_token[8] = {};
alignas(8) unsigned char g_display_token[8] = {};
alignas(8) unsigned char g_native_token[8] = {};

wy_platform_window* WindowToken() { return reinterpret_cast<wy_platform_window*>(g_window_token); }
wy_platform_display* DisplayToken() {
  return reinterpret_cast<wy_platform_display*>(g_display_token);
}

extern "C" {

void* FakeCreate(const wy_platform_config* config) {
  (void)config;
  return &g_fake;
}

void FakeDestroy(void* handle) { (void)handle; }

int FakeCreateWindow(void* handle, const wy_platform_window_desc* desc, wy_platform_window** out) {
  if (handle == nullptr || desc == nullptr || out == nullptr) {
    return 1;
  }
  g_fake.window.width = desc->width;
  g_fake.window.height = desc->height;
  g_fake.window.created = true;
  *out = WindowToken();
  return 0;
}

void FakeDestroyWindow(void* handle, wy_platform_window* window) {
  (void)handle;
  if (window == WindowToken()) {
    g_fake.window.created = false;
  }
}

void FakeSetTitle(void* handle, wy_platform_window* window, const char* title) {
  (void)handle;
  (void)window;
  (void)title;
}

void FakeShowWindow(void* handle, wy_platform_window* window, int show) {
  (void)handle;
  (void)window;
  (void)show;
}

void FakeMinimize(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
}

void FakeRestore(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
}

void FakeMaximize(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
}

int FakeWindowMinimized(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
  return 0;
}

void FakeFullscreen(void* handle, wy_platform_window* window, int fullscreen) {
  (void)handle;
  (void)window;
  (void)fullscreen;
}

void FakeResize(void* handle, wy_platform_window* window, int32_t width, int32_t height) {
  (void)handle;
  (void)window;
  (void)width;
  (void)height;
}

int FakeCreateSurface(void* handle, wy_platform_window* window, wy_native_surface* out) {
  if (handle == nullptr || window != WindowToken() || out == nullptr) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->window = g_native_token;
  out->display = g_display_token;
  out->width = g_fake.window.width;
  out->height = g_fake.window.height;
  out->scale = 1.0f;
  out->present_mode = WY_PRESENT_MODE_VSYNC;
  return 0;
}

void FakeDestroySurface(void* handle, wy_platform_window* window) {
  (void)handle;
  (void)window;
}

uint32_t FakeWindowCount(void* handle) {
  (void)handle;
  return g_fake.window.created ? 1u : 0u;
}

wy_platform_window* FakeWindowAt(void* handle, uint32_t index) {
  (void)handle;
  return index == 0 && g_fake.window.created ? WindowToken() : nullptr;
}

uint32_t FakeDisplayCount(void* handle) {
  (void)handle;
  return 1;
}

int FakeDisplayInfo(void* handle, uint32_t index, wy_platform_display_info* out) {
  if (handle == nullptr || index != 0 || out == nullptr) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->display = DisplayToken();
  out->bounds = wy_rect{0.0f, 0.0f, 1920.0f, 1080.0f};
  out->work_area = wy_rect{0.0f, 0.0f, 1920.0f, 1040.0f};
  out->scale = 1.0f;
  out->primary = 1;
  return 0;
}

int FakeWindowDisplay(void* handle, wy_platform_window* window, wy_platform_display_info* out) {
  if (window != WindowToken()) {
    return 1;
  }
  return FakeDisplayInfo(handle, 0, out);
}

int FakeWindowDpi(void* handle, wy_platform_window* window, wy_platform_dpi* out) {
  if (handle == nullptr || window != WindowToken() || out == nullptr) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->scale = 1.0f;
  out->pixel_width = g_fake.window.width;
  out->pixel_height = g_fake.window.height;
  out->logical_width = g_fake.window.width;
  out->logical_height = g_fake.window.height;
  return 0;
}

int FakePollEvent(void* handle, wy_platform_window* window, wy_platform_event* out) {
  (void)handle;
  if (window != WindowToken() || out == nullptr || g_fake.events.empty()) {
    return 0;
  }
  FakeEvent event = std::move(g_fake.events.front());
  g_fake.events.pop_front();
  *out = {};
  out->struct_size = sizeof(*out);
  out->type = event.type;
  out->x = event.x;
  out->y = event.y;
  g_fake.event_text = std::move(event.text);
  out->text = g_fake.event_text.empty() ? nullptr : g_fake.event_text.c_str();
  out->text_len = static_cast<uint32_t>(g_fake.event_text.size());
  g_fake.event_paths = std::move(event.paths);
  g_fake.event_path_ptrs.clear();
  for (const std::string& path : g_fake.event_paths) {
    g_fake.event_path_ptrs.push_back(path.c_str());
  }
  out->paths = g_fake.event_path_ptrs.empty() ? nullptr : g_fake.event_path_ptrs.data();
  out->path_count = static_cast<int32_t>(g_fake.event_path_ptrs.size());
  return 1;
}

int FakePresentSoftware(void* handle, wy_platform_window* window, const uint8_t* pixels,
                        int32_t width, int32_t height, int32_t stride) {
  (void)handle;
  (void)window;
  (void)pixels;
  return width > 0 && height > 0 && stride > 0;
}

int FakeClipboardRead(void* handle, const char** out_utf8, uint32_t* out_len) {
  (void)handle;
  if (out_utf8 == nullptr || out_len == nullptr) {
    return 0;
  }
  *out_utf8 = g_fake.clipboard.c_str();
  *out_len = static_cast<uint32_t>(g_fake.clipboard.size());
  return 1;
}

int FakeClipboardWrite(void* handle, const char* utf8, uint32_t len) {
  (void)handle;
  if (utf8 == nullptr && len != 0) {
    return 0;
  }
  g_fake.clipboard.assign(utf8 != nullptr ? utf8 : "", len);
  return 1;
}

uint64_t FakeOpenDialog(void* handle, wy_platform_window* window,
                        const wy_platform_file_dialog_desc* desc) {
  (void)handle;
  if (window != WindowToken() || desc == nullptr) {
    return 0;
  }
  ++g_fake.open_calls;
  g_fake.last_dialog_title = desc->title != nullptr ? desc->title : "";
  g_fake.last_dialog_location = desc->default_location != nullptr ? desc->default_location : "";
  g_fake.last_allow_multiple = desc->allow_multiple != 0;
  if (desc->filters != nullptr && desc->filter_count > 0) {
    g_fake.last_filter_name = desc->filters[0].name != nullptr ? desc->filters[0].name : "";
    g_fake.last_filter_pattern =
        desc->filters[0].pattern != nullptr ? desc->filters[0].pattern : "";
  }
  return g_fake.next_dialog_id++;
}

uint64_t FakeSaveDialog(void* handle, wy_platform_window* window,
                        const wy_platform_file_dialog_desc* desc) {
  (void)handle;
  if (window != WindowToken() || desc == nullptr) {
    return 0;
  }
  ++g_fake.save_calls;
  g_fake.last_dialog_title = desc->title != nullptr ? desc->title : "";
  return g_fake.next_dialog_id++;
}

int FakePollDialog(void* handle, wy_platform_file_dialog_result* out) {
  (void)handle;
  if (out == nullptr || g_fake.dialogs.empty() || !g_fake.dialogs.front().ready) {
    return 0;
  }
  FakeDialogResult result = std::move(g_fake.dialogs.front());
  g_fake.dialogs.pop_front();
  g_fake.dialog_paths = std::move(result.paths);
  g_fake.dialog_path_ptrs.clear();
  for (const std::string& path : g_fake.dialog_paths) {
    g_fake.dialog_path_ptrs.push_back(path.c_str());
  }
  out->struct_size = sizeof(*out);
  out->request_id = result.request_id;
  out->status = static_cast<int32_t>(result.status);
  out->canceled = result.canceled ? 1 : 0;
  out->paths = g_fake.dialog_path_ptrs.empty() ? nullptr : g_fake.dialog_path_ptrs.data();
  out->path_count = static_cast<uint32_t>(g_fake.dialog_path_ptrs.size());
  return 1;
}

int FakeShowMessage(void* handle, wy_platform_window* window,
                    const wy_platform_message_dialog_desc* desc, int32_t* out_button) {
  (void)handle;
  if (window != WindowToken() || desc == nullptr || out_button == nullptr) {
    return 0;
  }
  ++g_fake.message_calls;
  g_fake.last_message_title = desc->title != nullptr ? desc->title : "";
  g_fake.last_message_flags = desc->flags;
  g_fake.last_message_buttons.clear();
  for (uint32_t index = 0; index < desc->button_count; ++index) {
    g_fake.last_message_buttons.emplace_back(desc->buttons[index] != nullptr ? desc->buttons[index]
                                                                             : "");
  }
  *out_button = g_fake.message_result;
  return 1;
}

}  // extern "C"

wy_platform_adapter MakeFakeAdapter(const char* id, uint32_t extra_capabilities) {
  wy_platform_adapter adapter = {};
  adapter.struct_size = sizeof(adapter);
  adapter.abi_version = WY_VERSION_PACKED;
  adapter.id = id;
  adapter.capabilities = WY_PLATFORM_CAPABILITY_WINDOW | WY_PLATFORM_CAPABILITY_SURFACE |
                         WY_PLATFORM_CAPABILITY_DISPLAY | WY_PLATFORM_CAPABILITY_EVENTS |
                         WY_PLATFORM_CAPABILITY_SOFTWARE_PRESENT | extra_capabilities;
  adapter.create = &FakeCreate;
  adapter.destroy = &FakeDestroy;
  adapter.create_window = &FakeCreateWindow;
  adapter.destroy_window = &FakeDestroyWindow;
  adapter.set_window_title = &FakeSetTitle;
  adapter.show_window = &FakeShowWindow;
  adapter.minimize_window = &FakeMinimize;
  adapter.restore_window = &FakeRestore;
  adapter.maximize_window = &FakeMaximize;
  adapter.window_minimized = &FakeWindowMinimized;
  adapter.set_fullscreen = &FakeFullscreen;
  adapter.resize_window = &FakeResize;
  adapter.create_surface = &FakeCreateSurface;
  adapter.destroy_surface = &FakeDestroySurface;
  adapter.window_count = &FakeWindowCount;
  adapter.window_at = &FakeWindowAt;
  adapter.display_count = &FakeDisplayCount;
  adapter.display_info = &FakeDisplayInfo;
  adapter.window_display = &FakeWindowDisplay;
  adapter.window_dpi = &FakeWindowDpi;
  adapter.poll_event = &FakePollEvent;
  adapter.present_software = &FakePresentSoftware;
  if ((extra_capabilities & WY_PLATFORM_CAPABILITY_CLIPBOARD) != 0) {
    adapter.clipboard_read_text = &FakeClipboardRead;
    adapter.clipboard_write_text = &FakeClipboardWrite;
  }
  if ((extra_capabilities & WY_PLATFORM_CAPABILITY_FILE_DIALOG) != 0) {
    adapter.open_file_dialog = &FakeOpenDialog;
    adapter.save_file_dialog = &FakeSaveDialog;
    adapter.poll_file_dialog = &FakePollDialog;
  }
  if ((extra_capabilities & WY_PLATFORM_CAPABILITY_MESSAGE_DIALOG) != 0) {
    adapter.show_message_dialog = &FakeShowMessage;
  }
  return adapter;
}

constexpr uint32_t kServiceCaps =
    WY_PLATFORM_CAPABILITY_CLIPBOARD | WY_PLATFORM_CAPABILITY_DRAG_DROP |
    WY_PLATFORM_CAPABILITY_FILE_DIALOG | WY_PLATFORM_CAPABILITY_MESSAGE_DIALOG;

struct EventLog {
  int file_drops = 0;
  int drag_enters = 0;
  int drag_overs = 0;
  int drag_leaves = 0;
  wy_node last_target = 0;
  std::vector<std::string> last_paths;
  std::vector<std::string> dropped_paths;
  std::string last_text;
  float last_x = 0.0f;
  float last_y = 0.0f;
};

int RecordDropEvent(void* user, const wy_event* event) {
  auto* log = static_cast<EventLog*>(user);
  if (log == nullptr || event == nullptr) {
    return 0;
  }
  switch (event->type) {
    case WY_EVENT_FILE_DROP:
      ++log->file_drops;
      break;
    case WY_EVENT_DRAG_ENTER:
      ++log->drag_enters;
      break;
    case WY_EVENT_DRAG_OVER:
      ++log->drag_overs;
      break;
    case WY_EVENT_DRAG_LEAVE:
      ++log->drag_leaves;
      break;
    default:
      return 0;
  }
  log->last_target = event->target;
  log->last_x = event->x;
  log->last_y = event->y;
  log->last_paths.clear();
  for (int32_t index = 0; index < event->path_count; ++index) {
    log->last_paths.emplace_back(event->paths[index] != nullptr ? event->paths[index] : "");
  }
  if (event->type == WY_EVENT_FILE_DROP) {
    log->dropped_paths.insert(log->dropped_paths.end(), log->last_paths.begin(),
                              log->last_paths.end());
  }
  log->last_text.assign(event->text != nullptr ? event->text : "",
                        event->text != nullptr ? event->text_len : 0);
  return 0;
}

struct FileDialogLog {
  int calls = 0;
  wy_status status = WY_ERR_INVALID_STATE;
  std::vector<std::string> paths;
};

void OnFileDialog(void* user, wy_status status, const char* const* paths, uint32_t path_count) {
  auto* log = static_cast<FileDialogLog*>(user);
  if (log == nullptr) {
    return;
  }
  ++log->calls;
  log->status = status;
  log->paths.clear();
  for (uint32_t index = 0; index < path_count; ++index) {
    log->paths.emplace_back(paths[index] != nullptr ? paths[index] : "");
  }
}

struct FakeContext {
  wy_context* ctx = nullptr;
  wy_window* window = nullptr;
};

FakeContext CreateFakeContext(const char* platform_id) {
  FakeContext result;
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.platform_id = platform_id;
  config.backend_id = "software";
  if (wy_context_create_ex(&config, &result.ctx) != WY_OK || result.ctx == nullptr) {
    return result;
  }
  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = "service fake window";
  desc.width = 320;
  desc.height = 200;
  desc.hidden = 1;
  if (wy_window_create(result.ctx, &desc, &result.window) == WY_OK && result.window != nullptr) {
    wy_window_show(result.window, 1);
  }
  if (result.window == nullptr) {
    wy_context_destroy(result.ctx);
    result.ctx = nullptr;
  }
  return result;
}

void DestroyFakeContext(FakeContext* context) {
  if (context == nullptr) {
    return;
  }
  if (context->window != nullptr) {
    wy_window_destroy(context->window);
    context->window = nullptr;
  }
  if (context->ctx != nullptr) {
    wy_context_destroy(context->ctx);
    context->ctx = nullptr;
  }
}

std::string ReadClipboard(wy_context* ctx) {
  wy_buffer* buffer = nullptr;
  if (wy_context_clipboard_read_text(ctx, &buffer) != WY_OK || buffer == nullptr) {
    return {};
  }
  uint32_t size = 0;
  const char* data = wy_buffer_data(buffer, &size);
  std::string text(data != nullptr ? data : "", size);
  wy_buffer_release(buffer);
  return text;
}

void TestFakeServicesContract() {
  wy_platform_adapter adapter = MakeFakeAdapter("service-test-platform", kServiceCaps);
  WY_TEST_CHECK(wy_register_platform_adapter(&adapter) == WY_OK);
  FakeContext fake = CreateFakeContext("service-test-platform");
  WY_TEST_CHECK(fake.ctx != nullptr && fake.window != nullptr);
  if (fake.ctx == nullptr) {
    return;
  }

  wy_info info = {};
  WY_TEST_CHECK(wy_context_get_info(fake.ctx, &info, sizeof(info)) == WY_OK);
  WY_TEST_CHECK((info.service_capabilities & WY_SERVICE_CAP_CLIPBOARD_TEXT) != 0);
  WY_TEST_CHECK((info.service_capabilities & WY_SERVICE_CAP_DRAG_DROP) != 0);
  WY_TEST_CHECK((info.service_capabilities & WY_SERVICE_CAP_DIALOG_OPEN) != 0);
  WY_TEST_CHECK((info.service_capabilities & WY_SERVICE_CAP_DIALOG_SAVE) != 0);
  WY_TEST_CHECK((info.service_capabilities & WY_SERVICE_CAP_DIALOG_MESSAGE) != 0);

  // Clipboard round trip through the platform adapter.
  const std::string unicode = std::string("clip ") + "\xE4\xBD\xA0\xE5\xA5\xBD";
  WY_TEST_CHECK(wy_context_clipboard_write_text(fake.ctx, unicode.data(),
                                                static_cast<uint32_t>(unicode.size())) == WY_OK);
  WY_TEST_CHECK(g_fake.clipboard == unicode);
  WY_TEST_CHECK(ReadClipboard(fake.ctx) == unicode);
  WY_TEST_CHECK(wy_context_clipboard_write_text(fake.ctx, "", 0) == WY_OK);
  WY_TEST_CHECK(ReadClipboard(fake.ctx).empty());
  const char embedded_nul[] = {'a', '\0', 'b'};
  WY_TEST_CHECK(wy_context_clipboard_write_text(fake.ctx, embedded_nul, 3) ==
                WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(g_fake.clipboard.empty());

  // A node receives native drops at the mapped position. The root also sees
  // drag hover transitions.
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width = wy_length{WY_LENGTH_PX, 100.0f};
  style.height = wy_length{WY_LENGTH_PX, 60.0f};
  const wy_node drop_target = wy_box_create(fake.ctx, wy_context_root(fake.ctx), &style);
  WY_TEST_CHECK(drop_target != 0);
  WY_TEST_CHECK(wy_context_commit(fake.ctx, WY_COMMIT_FORCE) != 0);
  EventLog log;
  const uint32_t drop_mask = WY_EVENT_MASK(WY_EVENT_FILE_DROP) |
                             WY_EVENT_MASK(WY_EVENT_DRAG_ENTER) |
                             WY_EVENT_MASK(WY_EVENT_DRAG_OVER) | WY_EVENT_MASK(WY_EVENT_DRAG_LEAVE);
  WY_TEST_CHECK(wy_node_on_event(fake.ctx, wy_context_root(fake.ctx), drop_mask, &RecordDropEvent,
                                 &log) == WY_OK);

  FakeEvent drop;
  drop.type = WY_PLATFORM_EVENT_DROP_FILE;
  drop.x = 20.0f;
  drop.y = 30.0f;
  drop.paths.push_back("C:/tmp/alpha.txt");
  g_fake.events.push_back(drop);
  WY_TEST_CHECK(wy_window_pump_events(fake.window, nullptr, nullptr) == WY_OK);
  WY_TEST_CHECK(log.file_drops == 1);
  WY_TEST_CHECK(log.last_target == drop_target);
  WY_TEST_CHECK(log.last_paths.size() == 1 && log.last_paths[0] == "C:/tmp/alpha.txt");
  WY_TEST_CHECK(log.last_x == 20.0f && log.last_y == 30.0f);

  FakeEvent text_drop;
  text_drop.type = WY_PLATFORM_EVENT_DROP_TEXT;
  text_drop.x = 12.0f;
  text_drop.y = 14.0f;
  text_drop.text = "dropped text";
  g_fake.events.push_back(text_drop);
  WY_TEST_CHECK(wy_window_pump_events(fake.window, nullptr, nullptr) == WY_OK);
  WY_TEST_CHECK(log.file_drops == 2);
  WY_TEST_CHECK(log.last_text == "dropped text" && log.last_paths.empty());

  FakeEvent drag_enter;
  drag_enter.type = WY_PLATFORM_EVENT_DRAG_ENTER;
  g_fake.events.push_back(drag_enter);
  FakeEvent drag_over;
  drag_over.type = WY_PLATFORM_EVENT_DRAG_OVER;
  drag_over.x = 10.0f;
  drag_over.y = 12.0f;
  g_fake.events.push_back(drag_over);
  FakeEvent drag_leave;
  drag_leave.type = WY_PLATFORM_EVENT_DRAG_LEAVE;
  g_fake.events.push_back(drag_leave);
  WY_TEST_CHECK(wy_window_pump_events(fake.window, nullptr, nullptr) == WY_OK);
  WY_TEST_CHECK(log.drag_enters == 1 && log.drag_overs == 1 && log.drag_leaves == 1);
  WY_TEST_CHECK(log.last_target == drop_target);

  // Deterministic injection follows the same record/dispatch path.
  const char* inject_paths[] = {"C:/tmp/beta.txt", "C:/tmp/gamma.txt"};
  WY_TEST_CHECK(wy_context_inject_file_drop(fake.ctx, inject_paths, 2, nullptr, 0, 15.0f, 15.0f) ==
                WY_OK);
  WY_TEST_CHECK(log.file_drops == 3 && log.last_paths.size() == 2);
  WY_TEST_CHECK(wy_context_inject_file_drop(fake.ctx, nullptr, 0, "dropped", 7, 15.0f, 15.0f) ==
                WY_OK);
  WY_TEST_CHECK(log.file_drops == 4 && log.last_text == "dropped");

  // Drag/drop and file-drop payloads survive the JSON event dump.
  wy_buffer* dump = nullptr;
  WY_TEST_CHECK(wy_context_dump_events(fake.ctx, &dump) == WY_OK && dump != nullptr);
  uint32_t dump_size = 0;
  const char* dump_data = wy_buffer_data(dump, &dump_size);
  const std::string dump_text(dump_data != nullptr ? dump_data : "", dump_size);
  WY_TEST_CHECK(dump_text.find("\"paths\":[\"C:/tmp/alpha.txt\"]") != std::string::npos);
  WY_TEST_CHECK(dump_text.find("\"paths\":[\"C:/tmp/beta.txt\",\"C:/tmp/gamma.txt\"]") !=
                std::string::npos);
  wy_buffer_release(dump);

  // A replay file reproduces the drop and drag events through the public path.
  const char* replay_path = "wenyi_platform_services_replay.jsonl";
  {
    std::ofstream replay(replay_path);
    replay << "{\"type\":23,\"x\":21.0,\"y\":31.0}\n";
    replay << "{\"type\":15,\"x\":20.0,\"y\":30.0,\"paths\":[\"C:/tmp/replay.txt\"],"
              "\"text\":\"\"}\n";
  }
  log = EventLog{};
  WY_TEST_CHECK(wy_context_replay_events(fake.ctx, replay_path) == WY_OK);
  std::remove(replay_path);
  WY_TEST_CHECK(log.file_drops == 1 && log.drag_overs == 1);
  WY_TEST_CHECK(log.last_paths.size() == 1 && log.last_paths[0] == "C:/tmp/replay.txt");

  // Async file dialog: one pending request per window, completion via pump.
  wy_file_dialog_desc file_desc = {};
  wy_file_dialog_desc_init(&file_desc);
  file_desc.title = "fake open";
  file_desc.default_location = "C:/tmp";
  wy_dialog_filter filter = {};
  filter.struct_size = sizeof(filter);
  filter.name = "Text";
  filter.pattern = "*.txt";
  file_desc.filters = &filter;
  file_desc.filter_count = 1;
  file_desc.allow_multiple = 1;
  FileDialogLog file_log;
  WY_TEST_CHECK(wy_window_open_file_dialog(fake.window, &file_desc, &OnFileDialog, &file_log) ==
                WY_OK);
  WY_TEST_CHECK(g_fake.open_calls == 1);
  WY_TEST_CHECK(g_fake.last_dialog_title == "fake open");
  WY_TEST_CHECK(g_fake.last_dialog_location == "C:/tmp");
  WY_TEST_CHECK(g_fake.last_filter_name == "Text" && g_fake.last_filter_pattern == "*.txt");
  WY_TEST_CHECK(g_fake.last_allow_multiple);
  WY_TEST_CHECK(wy_window_open_file_dialog(fake.window, &file_desc, &OnFileDialog, &file_log) ==
                WY_ERR_INVALID_STATE);
  FakeDialogResult result;
  result.request_id = g_fake.dialogs.empty() ? 1 : g_fake.dialogs.front().request_id;
  // The adapter assigns the id; read it from the pending request indirectly by
  // publishing the only request id the fake has issued.
  result.request_id = 1;
  result.ready = true;
  result.paths = {"C:/tmp/a.txt", "C:/tmp/b.txt"};
  g_fake.dialogs.push_back(result);
  WY_TEST_CHECK(wy_window_pump_events(fake.window, nullptr, nullptr) == WY_OK);
  WY_TEST_CHECK(file_log.calls == 1 && file_log.status == WY_OK);
  WY_TEST_CHECK(file_log.paths.size() == 2 && file_log.paths[0] == "C:/tmp/a.txt");

  wy_dialog_filter truncated_filter = {};
  truncated_filter.struct_size = 2;
  truncated_filter.name = "Bad";
  truncated_filter.pattern = "*";
  wy_file_dialog_desc bad_desc = {};
  wy_file_dialog_desc_init(&bad_desc);
  bad_desc.filters = &truncated_filter;
  bad_desc.filter_count = 1;
  WY_TEST_CHECK(wy_window_open_file_dialog(fake.window, &bad_desc, &OnFileDialog, &file_log) ==
                WY_ERR_INVALID_ARGUMENT);
  wy_file_dialog_desc save_desc = {};
  wy_file_dialog_desc_init(&save_desc);
  save_desc.title = "fake save";
  save_desc.allow_multiple = 1;
  WY_TEST_CHECK(wy_window_save_file_dialog(fake.window, &save_desc, &OnFileDialog, &file_log) ==
                WY_ERR_INVALID_ARGUMENT);
  save_desc.allow_multiple = 0;
  file_log = FileDialogLog{};
  WY_TEST_CHECK(wy_window_save_file_dialog(fake.window, &save_desc, &OnFileDialog, &file_log) ==
                WY_OK);
  WY_TEST_CHECK(g_fake.save_calls == 1);
  FakeDialogResult cancel_result;
  cancel_result.request_id = 2;
  cancel_result.ready = true;
  cancel_result.canceled = true;
  g_fake.dialogs.push_back(cancel_result);
  WY_TEST_CHECK(wy_window_pump_events(fake.window, nullptr, nullptr) == WY_OK);
  WY_TEST_CHECK(file_log.calls == 1 && file_log.status == WY_OK && file_log.paths.empty());

  // Synchronous message dialog returns the adapter's selected index.
  wy_message_dialog_desc message = {};
  wy_message_dialog_desc_init(&message);
  message.title = "fake message";
  message.message = "continue?";
  const char* buttons[] = {"Yes", "No"};
  message.buttons = buttons;
  message.button_count = 2;
  message.default_button = 0;
  message.cancel_button = 1;
  message.flags = WY_MESSAGE_DIALOG_WARNING;
  g_fake.message_result = 1;
  int32_t selected = -1;
  WY_TEST_CHECK(wy_window_show_message_dialog(fake.window, &message, &selected) == WY_OK);
  WY_TEST_CHECK(selected == 1);
  WY_TEST_CHECK(g_fake.message_calls == 1);
  WY_TEST_CHECK(g_fake.last_message_title == "fake message");
  WY_TEST_CHECK(g_fake.last_message_buttons.size() == 2 && g_fake.last_message_buttons[0] == "Yes");
  WY_TEST_CHECK(g_fake.last_message_flags == WY_MESSAGE_DIALOG_WARNING);

  // Editor components use the same clipboard path. Ctrl+C/X/V/A are delivered
  // through the public normalized key event route.
  const wy_component input =
      CreateEditor(fake.ctx, WY_TYPE_INPUT, wy_context_root(fake.ctx), "input");
  WY_TEST_CHECK(input != 0);
  SetEditorText(fake.ctx, input, "hello world");
  SetEditorSelection(fake.ctx, input, 0, 5);
  FocusEditor(fake.ctx, input);
  WY_TEST_CHECK(wy_component_invoke(fake.ctx, input, WY_ACTION_COPY, nullptr, 0, nullptr) == WY_OK);
  WY_TEST_CHECK(g_fake.clipboard == "hello");
  WY_TEST_CHECK(wy_context_clipboard_write_text(fake.ctx, " brave", 6) == WY_OK);
  SetEditorCaret(fake.ctx, input, 5);
  WY_TEST_CHECK(wy_component_invoke(fake.ctx, input, WY_ACTION_PASTE, nullptr, 0, nullptr) ==
                WY_OK);
  WY_TEST_CHECK(EditorText(fake.ctx, input) == "hello brave world");
  SetEditorSelection(fake.ctx, input, 0, static_cast<int64_t>(EditorText(fake.ctx, input).size()));
  WY_TEST_CHECK(wy_component_invoke(fake.ctx, input, WY_ACTION_CUT, nullptr, 0, nullptr) == WY_OK);
  WY_TEST_CHECK(EditorText(fake.ctx, input).empty());
  WY_TEST_CHECK(g_fake.clipboard == "hello brave world");

  const wy_component secure_input =
      CreateEditor(fake.ctx, WY_TYPE_INPUT, wy_context_root(fake.ctx), "secret");
  WY_TEST_CHECK(secure_input != 0);
  wy_component_set_bool(fake.ctx, secure_input, WY_PROP_SECURE, 1);
  SetEditorText(fake.ctx, secure_input, "do not copy");
  SetEditorSelection(fake.ctx, secure_input, 0, 11);
  FocusEditor(fake.ctx, secure_input);
  g_fake.clipboard = "unchanged";
  wy_component_invoke(fake.ctx, secure_input, WY_ACTION_COPY, nullptr, 0, nullptr);
  WY_TEST_CHECK(g_fake.clipboard == "unchanged");

  const wy_component area =
      CreateEditor(fake.ctx, WY_TYPE_TEXT_AREA, wy_context_root(fake.ctx), "area");
  WY_TEST_CHECK(area != 0);
  SetEditorText(fake.ctx, area, "alpha beta");
  SetEditorSelection(fake.ctx, area, 0, 5);
  FocusEditor(fake.ctx, area);
  WY_TEST_CHECK(wy_component_invoke(fake.ctx, area, WY_ACTION_COPY, nullptr, 0, nullptr) == WY_OK);
  WY_TEST_CHECK(g_fake.clipboard == "alpha");
  SetEditorSelection(fake.ctx, area, 0, static_cast<int64_t>(EditorText(fake.ctx, area).size()));
  WY_TEST_CHECK(wy_component_invoke(fake.ctx, area, WY_ACTION_CUT, nullptr, 0, nullptr) == WY_OK);
  WY_TEST_CHECK(EditorText(fake.ctx, area).empty());
  WY_TEST_CHECK(g_fake.clipboard == "alpha beta");

  DestroyFakeContext(&fake);
}

void TestUnsupportedServices() {
  wy_platform_adapter adapter = MakeFakeAdapter("service-test-minimal", 0);
  WY_TEST_CHECK(wy_register_platform_adapter(&adapter) == WY_OK);
  FakeContext fake = CreateFakeContext("service-test-minimal");
  WY_TEST_CHECK(fake.ctx != nullptr && fake.window != nullptr);
  if (fake.ctx == nullptr) {
    return;
  }
  wy_info info = {};
  WY_TEST_CHECK(wy_context_get_info(fake.ctx, &info, sizeof(info)) == WY_OK);
  WY_TEST_CHECK(info.service_capabilities == 0);
  wy_buffer* buffer = nullptr;
  WY_TEST_CHECK(wy_context_clipboard_read_text(fake.ctx, &buffer) == WY_ERR_UNSUPPORTED);
  WY_TEST_CHECK(buffer == nullptr);
  WY_TEST_CHECK(wy_context_clipboard_write_text(fake.ctx, "x", 1) == WY_ERR_UNSUPPORTED);
  wy_file_dialog_desc file_desc = {};
  wy_file_dialog_desc_init(&file_desc);
  WY_TEST_CHECK(wy_window_open_file_dialog(fake.window, &file_desc, &OnFileDialog, nullptr) ==
                WY_ERR_UNSUPPORTED);
  wy_message_dialog_desc message = {};
  wy_message_dialog_desc_init(&message);
  message.message = "unsupported";
  int32_t selected = 0;
  WY_TEST_CHECK(wy_window_show_message_dialog(fake.window, &message, &selected) ==
                WY_ERR_UNSUPPORTED);
  DestroyFakeContext(&fake);
}

#if defined(_WIN32)

std::wstring ToWide(const std::string& text) {
  if (text.empty()) {
    return std::wstring();
  }
  const int size =
      MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
  std::wstring wide(static_cast<size_t>(size), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), wide.data(), size);
  return wide;
}

struct DialogSearch {
  const std::wstring* title = nullptr;
  HWND by_title = nullptr;
  HWND by_class = nullptr;
};

BOOL CALLBACK FindDialogProc(HWND hwnd, LPARAM param) {
  auto* search = reinterpret_cast<DialogSearch*>(param);
  DWORD process_id = 0;
  GetWindowThreadProcessId(hwnd, &process_id);
  if (process_id != GetCurrentProcessId() || !IsWindowVisible(hwnd)) {
    return TRUE;
  }
  wchar_t class_name[64] = {};
  GetClassNameW(hwnd, class_name, 64);
  if (wcscmp(class_name, L"#32770") != 0) {
    return TRUE;
  }
  wchar_t text[256] = {};
  GetWindowTextW(hwnd, text, 256);
  if (search->by_title == nullptr && search->title->compare(text) == 0) {
    search->by_title = hwnd;
    return FALSE;
  }
  if (search->by_class == nullptr) {
    search->by_class = hwnd;
  }
  return TRUE;
}

// Native file dialogs use the localized shell title even when SDL sets a
// custom one, so fall back to the process-owned dialog class.
HWND FindDialogWindow(const std::wstring& title) {
  DialogSearch search;
  search.title = &title;
  EnumWindows(&FindDialogProc, reinterpret_cast<LPARAM>(&search));
  return search.by_title != nullptr ? search.by_title : search.by_class;
}

bool ClickButtonByText(HWND dialog, const std::wstring& label) {
  struct Search {
    const std::wstring* label;
    bool clicked;
  } search{&label, false};
  EnumChildWindows(
      dialog,
      [](HWND child, LPARAM param) -> BOOL {
        auto* state = reinterpret_cast<Search*>(param);
        wchar_t text[128] = {};
        GetWindowTextW(child, text, 128);
        if (state->label->compare(text) == 0) {
          SendMessageW(child, BM_CLICK, 0, 0);
          state->clicked = true;
          return FALSE;
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&search));
  return search.clicked;
}

struct RealDialogLog {
  int calls = 0;
  wy_status status = WY_ERR_INVALID_STATE;
  std::vector<std::string> paths;
};

void OnRealDialog(void* user, wy_status status, const char* const* paths, uint32_t path_count) {
  auto* log = static_cast<RealDialogLog*>(user);
  if (log == nullptr) {
    return;
  }
  ++log->calls;
  log->status = status;
  log->paths.clear();
  for (uint32_t index = 0; index < path_count; ++index) {
    log->paths.emplace_back(paths[index] != nullptr ? paths[index] : "");
  }
}

bool PumpUntilDialogResult(wy_window* window, RealDialogLog* log, const std::wstring& title) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  while (std::chrono::steady_clock::now() < deadline) {
    wy_window_pump_events(window, nullptr, nullptr);
    if (log->calls != 0) {
      return true;
    }
    HWND dialog = FindDialogWindow(title);
    if (dialog != nullptr) {
      // IDCANCEL is the shell dialog's cancel path; WM_COMMAND is ignored by
      // dialogs that already closed, so repeating it is safe.
      PostMessageW(dialog, WM_COMMAND, static_cast<WPARAM>(IDCANCEL), 0);
    }
    Sleep(10);
  }
  return false;
}

bool ClickFirstMessageButton(HWND dialog, const std::wstring& label) {
  if (ClickButtonByText(dialog, label)) {
    return true;
  }
  // TaskDialog's first custom button uses the synthetic ID 100. Sending the
  // command directly works even when the button lives in a DirectUI child
  // window that does not expose its text through GetWindowTextW.
  return PostMessageW(dialog, WM_USER + 102, 100, 0) != FALSE;
}

// Builds a real Win32 HDROP for a WM_DROPFILES message. SDL's native window
// proc consumes it and reports an SDL drop event, so the test exercises the
// actual drop target rather than only the adapter event vocabulary.
HGLOBAL MakeDropFiles(const std::vector<std::wstring>& paths) {
  size_t bytes = sizeof(DROPFILES);
  for (const std::wstring& path : paths) {
    bytes += (path.size() + 1) * sizeof(wchar_t);
  }
  bytes += sizeof(wchar_t);
  HGLOBAL memory = GlobalAlloc(GHND, bytes);
  if (memory == nullptr) {
    return nullptr;
  }
  auto* drop = static_cast<DROPFILES*>(GlobalLock(memory));
  if (drop == nullptr) {
    GlobalFree(memory);
    return nullptr;
  }
  drop->pFiles = static_cast<DWORD>(sizeof(DROPFILES));
  drop->pt.x = 0;
  drop->pt.y = 0;
  drop->fNC = FALSE;
  drop->fWide = TRUE;
  auto* cursor =
      reinterpret_cast<wchar_t*>(reinterpret_cast<unsigned char*>(drop) + sizeof(DROPFILES));
  for (const std::wstring& path : paths) {
    memcpy(cursor, path.c_str(), (path.size() + 1) * sizeof(wchar_t));
    cursor += path.size() + 1;
  }
  *cursor = L'\0';
  GlobalUnlock(memory);
  return memory;
}

void TestRealWindowsServices() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 360;
  config.height = 240;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.headless = 0;
  config.allow_software_fallback = 1;
  config.platform_id = "sdl3";
  wy_context* ctx = nullptr;
  if (wy_context_create_ex(&config, &ctx) != WY_OK || ctx == nullptr) {
    std::printf("SKIP: interactive desktop unavailable\n");
    std::exit(77);
  }
  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = "wenyi platform services gate";
  desc.width = 360;
  desc.height = 240;
  desc.hidden = 0;
  desc.centered = 1;
  wy_window* window = nullptr;
  if (wy_window_create(ctx, &desc, &window) != WY_OK || window == nullptr) {
    std::printf("SKIP: interactive window unavailable\n");
    wy_context_destroy(ctx);
    std::exit(77);
  }

  wy_info info = {};
  WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
  WY_TEST_CHECK((info.service_capabilities & WY_SERVICE_CAP_CLIPBOARD_TEXT) != 0);
  WY_TEST_CHECK((info.service_capabilities & WY_SERVICE_CAP_DIALOG_OPEN) != 0);
  WY_TEST_CHECK((info.service_capabilities & WY_SERVICE_CAP_DIALOG_SAVE) != 0);
  WY_TEST_CHECK((info.service_capabilities & WY_SERVICE_CAP_DIALOG_MESSAGE) != 0);

  std::string text = "wenyi clipboard ";
  text += "\xE4\xBD\xA0\xE5\xA5\xBD";
  WY_TEST_CHECK(wy_context_clipboard_write_text(ctx, text.data(),
                                                static_cast<uint32_t>(text.size())) == WY_OK);
  WY_TEST_CHECK(ReadClipboard(ctx) == text);

  // Real Windows clipboard through a real TextInput component and the public
  // key path.
  const wy_component input = CreateEditor(ctx, WY_TYPE_INPUT, wy_context_root(ctx), "clipboard");
  WY_TEST_CHECK(input != 0);
  SetEditorText(ctx, input, "copy me");
  SetEditorSelection(ctx, input, 0, 7);
  FocusEditor(ctx, input);
  WY_TEST_CHECK(wy_component_invoke(ctx, input, WY_ACTION_COPY, nullptr, 0, nullptr) == WY_OK);
  WY_TEST_CHECK(ReadClipboard(ctx) == "copy me");
  WY_TEST_CHECK(wy_context_clipboard_write_text(ctx, " pasted", 7) == WY_OK);
  SetEditorCaret(ctx, input, 7);
  WY_TEST_CHECK(wy_component_invoke(ctx, input, WY_ACTION_PASTE, nullptr, 0, nullptr) == WY_OK);
  WY_TEST_CHECK(EditorText(ctx, input) == "copy me pasted");

  // Real native drop target: post a Win32 WM_DROPFILES message to the framework
  // window. SDL's window proc turns it into an SDL drop event, and the adapter
  // normalizes it into WY_EVENT_FILE_DROP at the node under the drop point.
  HWND app_window = FindWindowW(L"SDL_app", L"wenyi platform services gate");
  if (app_window == nullptr) {
    app_window = FindWindowW(nullptr, L"wenyi platform services gate");
  }
  DWORD app_process = 0;
  if (app_window != nullptr) {
    GetWindowThreadProcessId(app_window, &app_process);
  }
  if (app_window == nullptr || app_process != GetCurrentProcessId()) {
    std::printf("SKIP: native window handle unavailable\n");
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    std::exit(77);
  }
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  EventLog drop_log;
  WY_TEST_CHECK(wy_node_on_event(ctx, wy_context_root(ctx),
                                 WY_EVENT_MASK(WY_EVENT_FILE_DROP) |
                                     WY_EVENT_MASK(WY_EVENT_DRAG_ENTER) |
                                     WY_EVENT_MASK(WY_EVENT_DRAG_LEAVE),
                                 &RecordDropEvent, &drop_log) == WY_OK);
  HGLOBAL drop_files =
      MakeDropFiles({L"C:\\tmp\\wenyi-drop-alpha.txt", L"C:\\tmp\\wenyi-drop-beta.txt"});
  WY_TEST_CHECK(drop_files != nullptr);
  if (drop_files != nullptr) {
    // SendMessage runs the real SDL window proc synchronously; it queues the
    // native drop events that the next framework pump normalizes.
    SendMessageW(app_window, WM_DROPFILES, reinterpret_cast<WPARAM>(drop_files), 0);
    const auto drop_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (std::chrono::steady_clock::now() < drop_deadline &&
           (drop_log.file_drops < 2 || drop_log.drag_leaves == 0)) {
      wy_context_poll_events(ctx);
      Sleep(10);
    }
    WY_TEST_CHECK(drop_log.file_drops == 2);
    WY_TEST_CHECK(drop_log.dropped_paths.size() == 2 &&
                  drop_log.dropped_paths[0] == "C:\\tmp\\wenyi-drop-alpha.txt" &&
                  drop_log.dropped_paths[1] == "C:\\tmp\\wenyi-drop-beta.txt");
    WY_TEST_CHECK(drop_log.drag_enters >= 1 && drop_log.drag_leaves >= 1);
  }

  // Real native open/save dialogs: cancel through the actual dialog window and
  // observe the async completion on the UI pump.
  wy_file_dialog_desc file_desc = {};
  wy_file_dialog_desc_init(&file_desc);
  const std::string open_title = "wenyi open gate";
  file_desc.title = open_title.c_str();
  RealDialogLog open_log;
  WY_TEST_CHECK(wy_window_open_file_dialog(window, &file_desc, &OnRealDialog, &open_log) == WY_OK);
  WY_TEST_CHECK(PumpUntilDialogResult(window, &open_log, ToWide(open_title)));
  WY_TEST_CHECK(open_log.calls == 1 && open_log.status == WY_OK && open_log.paths.empty());

  wy_file_dialog_desc save_desc = {};
  wy_file_dialog_desc_init(&save_desc);
  const std::string save_title = "wenyi save gate";
  save_desc.title = save_title.c_str();
  RealDialogLog save_log;
  WY_TEST_CHECK(wy_window_save_file_dialog(window, &save_desc, &OnRealDialog, &save_log) == WY_OK);
  WY_TEST_CHECK(PumpUntilDialogResult(window, &save_log, ToWide(save_title)));
  WY_TEST_CHECK(save_log.calls == 1 && save_log.status == WY_OK && save_log.paths.empty());

  // Real native message dialog. The dialog is synchronous on the UI thread, so
  // a test-only automation thread clicks the Confirm button.
  const std::string message_title = "wenyi message gate";
  std::atomic<bool> clicked{false};
  std::thread automator([&]() {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (std::chrono::steady_clock::now() < deadline) {
      HWND dialog = FindDialogWindow(ToWide(message_title));
      if (dialog != nullptr && ClickFirstMessageButton(dialog, L"Confirm")) {
        clicked.store(true);
        return;
      }
      Sleep(10);
    }
  });
  wy_message_dialog_desc message = {};
  wy_message_dialog_desc_init(&message);
  message.title = message_title.c_str();
  message.message = "Platform services gate";
  const char* buttons[] = {"Confirm", "Dismiss"};
  message.buttons = buttons;
  message.button_count = 2;
  message.default_button = 0;
  message.cancel_button = 1;
  message.flags = WY_MESSAGE_DIALOG_INFORMATION;
  int32_t selected = -1;
  WY_TEST_CHECK(wy_window_show_message_dialog(window, &message, &selected) == WY_OK);
  automator.join();
  WY_TEST_CHECK(clicked.load());
  WY_TEST_CHECK(selected == 0);

  wy_window_destroy(window);
  wy_context_destroy(ctx);
}

#endif

}  // namespace

int main(int argc, char** argv) {
  const bool fake_only = argc > 1 && std::strcmp(argv[1], "--fake-only") == 0;
  TestFakeServicesContract();
  TestUnsupportedServices();
  if (wenyi_test::Failures() != 0) {
    return 1;
  }
  if (fake_only) {
    return 0;
  }
#if defined(_WIN32)
  TestRealWindowsServices();
  if (wenyi_test::Failures() != 0) {
    return 1;
  }
#endif
  return 0;
}
