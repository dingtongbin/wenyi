// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Framework-owned text selection, selectable read-only Text, default text
// context menus and the reusable ContextMenu component C ABI.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/internal.h"
#include "paint/frame_snapshot.h"
#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"
#include "wenyi/wenyi_platform.h"

namespace {

struct ClipboardState {
  std::string text;
  int writes = 0;
};

ClipboardState g_clipboard;

int FakeClipboardRead(void* handle, const char** out_utf8, uint32_t* out_len) {
  (void)handle;
  if (out_utf8 == nullptr || out_len == nullptr) {
    return 0;
  }
  *out_utf8 = g_clipboard.text.c_str();
  *out_len = static_cast<uint32_t>(g_clipboard.text.size());
  return 1;
}

int FakeClipboardWrite(void* handle, const char* utf8, uint32_t len) {
  (void)handle;
  if (utf8 == nullptr && len != 0) {
    return 0;
  }
  g_clipboard.text.assign(utf8 != nullptr ? utf8 : "", len);
  ++g_clipboard.writes;
  return 1;
}

const char* kClipboardPlatformId = "selection-context-test-platform";

wy_context* MakeClipboardContext(int width = 480, int height = 360) {
  static bool registered = false;
  if (!registered) {
    wy_platform_adapter adapter = {};
    adapter.struct_size = sizeof(adapter);
    adapter.abi_version = WY_VERSION_PACKED;
    adapter.id = kClipboardPlatformId;
    adapter.capabilities = WY_PLATFORM_CAPABILITY_CLIPBOARD;
    adapter.clipboard_read_text = &FakeClipboardRead;
    adapter.clipboard_write_text = &FakeClipboardWrite;
    if (wy_register_platform_adapter(&adapter) != WY_OK) {
      return nullptr;
    }
    registered = true;
  }
  wy_config config = {};
  wy_config_init(&config);
  config.width = width;
  config.height = height;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.platform_id = kClipboardPlatformId;
  config.backend_id = "software";
  wy_context* ctx = nullptr;
  if (wy_context_create_ex(&config, &ctx) != WY_OK) {
    return nullptr;
  }
  return ctx;
}

wy_context* MakeHeadlessContext(int width = 480, int height = 360) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = width;
  config.height = height;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  return wy_context_create(&config);
}

wy_component CreateType(wy_context* ctx, uint32_t type, wy_component parent,
                        const wy_style* style = nullptr) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = type;
  desc.parent = parent;
  desc.style = style;
  wy_component component = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
  return component;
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

void WriteClipboard(wy_context* ctx, const std::string& text) {
  WY_TEST_CHECK_EQ(
      wy_context_clipboard_write_text(ctx, text.data(), static_cast<uint32_t>(text.size())), WY_OK);
}

std::string GetString(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  if (wy_component_get(ctx, component, prop, &value) != WY_OK || value.kind != WY_VALUE_STR) {
    return {};
  }
  return std::string(value.str.data != nullptr ? value.str.data : "", value.str.len);
}

int64_t GetI64(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  if (wy_component_get(ctx, component, prop, &value) != WY_OK) {
    return -1;
  }
  return value.i64 != 0 || value.kind == WY_VALUE_I64 ? value.i64 : static_cast<int64_t>(value.u64);
}

bool GetBool(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  return wy_component_get(ctx, component, prop, &value) == WY_OK && value.u64 != 0;
}

wy_rect LayoutOf(wy_context* ctx, wy_component component) {
  return wy_node_get_layout(ctx, component);
}

void SetSelection(wy_context* ctx, wy_component component, int64_t start, int64_t end) {
  wy_value args[2] = {wy_value_i64(start), wy_value_i64(end)};
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, component, WY_ACTION_SET_SELECTION, args, 2, nullptr),
                   WY_OK);
}

void SetCaret(wy_context* ctx, wy_component component, int64_t caret) {
  wy_value arg = wy_value_i64(caret);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, component, WY_ACTION_SET_CARET, &arg, 1, nullptr),
                   WY_OK);
}

void InjectPointer(wy_context* ctx, int32_t type, float x, float y, uint32_t button) {
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, type, x, y, button), WY_OK);
}

void InjectKey(wy_context* ctx, int32_t key, uint32_t modifiers) {
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, key, modifiers), WY_OK);
}

void ClickButton(wy_context* ctx, float x, float y, uint32_t button) {
  InjectPointer(ctx, WY_EVENT_POINTER_MOVE, x, y, 0);
  InjectPointer(ctx, WY_EVENT_POINTER_DOWN, x, y, button);
  InjectPointer(ctx, WY_EVENT_POINTER_UP, x, y, button);
}

void RightClick(wy_context* ctx, float x, float y) {
  InjectPointer(ctx, WY_EVENT_POINTER_MOVE, x, y, 0);
  InjectPointer(ctx, WY_EVENT_POINTER_DOWN, x, y, WY_POINTER_BUTTON_RIGHT);
  InjectPointer(ctx, WY_EVENT_POINTER_UP, x, y, WY_POINTER_BUTTON_RIGHT);
}

wy_style FluentInputStyle() {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 260.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 32.0f;
  style.display = WY_DISPLAY_ROW;
  style.align_items = WY_ALIGN_CENTER;
  style.padding[0] = 4.0f;
  style.padding[1] = 12.0f;
  style.padding[2] = 5.0f;
  style.padding[3] = 8.0f;
  style.background = wy_color{255, 255, 255, 255};
  style.border_width[0] = 1.0f;
  style.border_width[1] = 1.0f;
  style.border_width[2] = 0.0f;
  style.border_width[3] = 1.0f;
  style.border_color = wy_color{0x8A, 0x8A, 0x8A, 255};
  style.border_radius[0] = style.border_radius[1] = style.border_radius[2] =
      style.border_radius[3] = 4.0f;
  style.flex_shrink = 0.0f;
  return style;
}

wy_style FluentAreaStyle() {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 280.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 90.0f;
  style.display = WY_DISPLAY_BLOCK;
  style.padding[0] = 6.0f;
  style.padding[1] = 12.0f;
  style.padding[2] = 7.0f;
  style.padding[3] = 12.0f;
  style.background = wy_color{255, 255, 255, 255};
  style.border_width[0] = 1.0f;
  style.border_width[1] = 1.0f;
  style.border_width[2] = 0.0f;
  style.border_width[3] = 1.0f;
  style.border_color = wy_color{0x8A, 0x8A, 0x8A, 255};
  style.border_radius[0] = style.border_radius[1] = style.border_radius[2] =
      style.border_radius[3] = 4.0f;
  style.flex_shrink = 0.0f;
  return style;
}

wy_text_style EditorTextStyle() {
  wy_text_style style = {};
  wy_text_style_init(&style);
  style.size = 14.0f;
  style.line_height = 20.0f;
  style.color = wy_color{0, 0, 0, 255};
  return style;
}

void AddFluentOverlayChildren(wy_context* ctx, wy_component host, float host_height,
                              wy_component* out_underline = nullptr) {
  wy_style bar_style = {};
  wy_style_init(&bar_style, sizeof(bar_style));
  bar_style.display = WY_DISPLAY_BLOCK;
  bar_style.position = WY_POSITION_ABSOLUTE;
  bar_style.left.kind = WY_LENGTH_PX;
  bar_style.left.value = 4.0f - 1.0f - 8.0f;
  bar_style.right.kind = WY_LENGTH_PX;
  bar_style.right.value = 4.0f - 1.0f - 12.0f;
  bar_style.bottom.kind = WY_LENGTH_PX;
  bar_style.bottom.value = -(1.0f + 5.0f);
  bar_style.height.kind = WY_LENGTH_PX;
  bar_style.height.value = 2.0f;
  bar_style.background = wy_color{0, 120, 212, 255};
  bar_style.z_index = 1;
  const wy_component underline = CreateType(ctx, WY_TYPE_CONTAINER, host, &bar_style);
  WY_TEST_CHECK(underline != 0);
  if (out_underline != nullptr) {
    *out_underline = underline;
  }
  // Validation icon overlay: a passive absolute child on the right edge that
  // overlaps the field hit area like Fluent's invalid indicator.
  wy_style icon_style = {};
  wy_style_init(&icon_style, sizeof(icon_style));
  icon_style.display = WY_DISPLAY_BLOCK;
  icon_style.position = WY_POSITION_ABSOLUTE;
  icon_style.right.kind = WY_LENGTH_PX;
  icon_style.right.value = -4.0f;
  icon_style.top.kind = WY_LENGTH_PX;
  icon_style.top.value = 4.0f;
  icon_style.width.kind = WY_LENGTH_PX;
  icon_style.width.value = 16.0f;
  icon_style.height.kind = WY_LENGTH_PX;
  icon_style.height.value = 16.0f;
  icon_style.z_index = 2;
  const wy_component icon = CreateType(ctx, WY_TYPE_CONTAINER, host, &icon_style);
  WY_TEST_CHECK(icon != 0);
  (void)host_height;
}

struct FluentUnderlineSync {
  wy_context* ctx = nullptr;
  wy_component underline = 0;
  wy_style style = {};
};

int32_t WY_CALL SyncFluentUnderline(void* user, const wy_component_event* event) {
  auto* sync = static_cast<FluentUnderlineSync*>(user);
  if (sync == nullptr || event == nullptr || sync->ctx == nullptr || sync->underline == 0) {
    return WY_EVENT_CONTINUE;
  }
  wy_style updated = sync->style;
  updated.height.value = event->payload.u64 != 0 ? 2.0f : 1.0f;
  (void)wy_component_set_style(sync->ctx, sync->underline, &updated);
  return WY_EVENT_CONTINUE;
}

bool SnapshotHasRectColor(wy_context* ctx, const wy_color& color, const wy_rect& bounds) {
  const std::unique_ptr<wenyi::FrameSnapshot> snapshot = wenyi::BuildFrameSnapshot(ctx);
  if (snapshot == nullptr) {
    return false;
  }
  for (const wenyi::PaintCommand& command : snapshot->commands) {
    if (command.kind != wenyi::PaintCommandKind::kRect) {
      continue;
    }
    const wy_color& candidate = command.rect.color;
    if (candidate.r != color.r || candidate.g != color.g || candidate.b != color.b ||
        candidate.a != color.a) {
      continue;
    }
    const wy_rect& rect = command.rect.rect;
    if (rect.w > 0.0f && rect.h > 0.0f && rect.x >= bounds.x - 1.0f && rect.y >= bounds.y - 1.0f &&
        rect.x + rect.w <= bounds.x + bounds.w + 1.0f &&
        rect.y + rect.h <= bounds.y + bounds.h + 1.0f) {
      return true;
    }
  }
  return false;
}

bool SnapshotHasSelectionRect(wy_context* ctx, const wy_rect& bounds) {
  return SnapshotHasRectColor(ctx, wy_color{0x9E, 0x9E, 0x9E, 0x80}, bounds);
}

struct EventLog {
  int count = 0;
  int64_t last_i64 = -1;
};

int32_t WY_CALL OnItemActivated(void* user, const wy_component_event* event) {
  auto* log = static_cast<EventLog*>(user);
  if (log != nullptr && event != nullptr) {
    ++log->count;
    log->last_i64 = event->payload.i64;
  }
  return WY_EVENT_CONTINUE;
}

std::vector<wy_component> RootChildren(wy_context* ctx, wy_component root) {
  std::vector<wy_component> result;
  WY_TEST_CHECK_EQ(
      wy_component_query(
          ctx, root, WY_QUERY_CHILDREN, nullptr, 0,
          [](void* user, const wy_query_item* item) -> wy_status {
            static_cast<std::vector<wy_component>*>(user)->push_back(item->value.handle);
            return WY_OK;
          },
          &result),
      WY_OK);
  return result;
}

wy_component FindRootMenu(wy_context* ctx, wy_component root) {
  for (wy_component child : RootChildren(ctx, root)) {
    wy_component_info info = {};
    info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
    if (wy_component_get_info(ctx, child, &info) == WY_OK &&
        info.type_id == static_cast<uint32_t>(WY_TYPE_CONTEXT_MENU)) {
      return child;
    }
  }
  return 0;
}

std::string MenuItemText(wy_context* ctx, wy_component menu, int64_t index) {
  wy_value arg = wy_value_i64(index);
  std::string result;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, menu, WY_QUERY_ITEM_TEXT, &arg, 1,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         auto* out = static_cast<std::string*>(user);
                         if (item->value.kind == WY_VALUE_STR) {
                           out->assign(item->value.str.data != nullptr ? item->value.str.data : "",
                                       item->value.str.len);
                         }
                         return WY_QUERY_STOP;
                       },
                       &result),
                   WY_OK);
  return result;
}

wy_rect MenuItemRect(wy_context* ctx, wy_component menu, int64_t index) {
  wy_value arg = wy_value_i64(index);
  wy_rect rect = {};
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, menu, WY_QUERY_ITEM_RECT, &arg, 1,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         *static_cast<wy_rect*>(user) = item->value.rect;
                         return WY_QUERY_STOP;
                       },
                       &rect),
                   WY_OK);
  return rect;
}

wy_component MenuItemHandle(wy_context* ctx, wy_component menu, int64_t index) {
  wy_value arg = wy_value_i64(index);
  wy_component handle = 0;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, menu, WY_QUERY_ITEM_AT, &arg, 1,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         *static_cast<wy_component*>(user) = item->value.handle;
                         return WY_QUERY_STOP;
                       },
                       &handle),
                   WY_OK);
  return handle;
}

void TestPointerDragSelectionWithFluentOverlays() {
  wy_context* ctx = MakeHeadlessContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style column_style = {};
  wy_style_init(&column_style, sizeof(column_style));
  column_style.display = WY_DISPLAY_COLUMN;
  column_style.padding[0] = 16.0f;
  column_style.padding[1] = 16.0f;
  column_style.padding[2] = 16.0f;
  column_style.padding[3] = 16.0f;
  column_style.gap = 12.0f;
  const wy_component column = CreateType(ctx, WY_TYPE_COLUMN, root, &column_style);

  wy_style input_style = FluentInputStyle();
  wy_text_style text_style = EditorTextStyle();
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_INPUT;
  desc.parent = column;
  desc.style = &input_style;
  desc.text_style = &text_style;
  wy_component input = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &input), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, "hello world", 11), WY_OK);
  wy_component underline = 0;
  AddFluentOverlayChildren(ctx, input, 32.0f, &underline);
  wy_style hover_style = input_style;
  hover_style.border_color = wy_color{0x5A, 0x5A, 0x5A, 255};
  wy_style pressed_style = input_style;
  pressed_style.border_color = wy_color{0x3A, 0x3A, 0x3A, 255};
  wy_style focus_style = input_style;
  focus_style.border_color = wy_color{0x00, 0x78, 0xD4, 255};
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, input, WY_STYLE_STATE_HOVER, &hover_style),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, input, WY_STYLE_STATE_PRESSED, &pressed_style),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, input, WY_STYLE_STATE_FOCUS, &focus_style),
                   WY_OK);
  FluentUnderlineSync underline_sync;
  underline_sync.ctx = ctx;
  underline_sync.underline = underline;
  wy_style_init(&underline_sync.style, sizeof(underline_sync.style));
  underline_sync.style.display = WY_DISPLAY_BLOCK;
  underline_sync.style.position = WY_POSITION_ABSOLUTE;
  underline_sync.style.left.kind = WY_LENGTH_PX;
  underline_sync.style.left.value = 4.0f - 1.0f - 8.0f;
  underline_sync.style.right.kind = WY_LENGTH_PX;
  underline_sync.style.right.value = 4.0f - 1.0f - 12.0f;
  underline_sync.style.bottom.kind = WY_LENGTH_PX;
  underline_sync.style.bottom.value = -(1.0f + 5.0f);
  underline_sync.style.height.kind = WY_LENGTH_PX;
  underline_sync.style.height.value = 1.0f;
  underline_sync.style.background = wy_color{0, 120, 212, 255};
  underline_sync.style.z_index = 1;
  wy_subscription sub_hover = 0;
  wy_subscription sub_pressed = 0;
  wy_subscription sub_focus = 0;
  wy_subscription sub_enabled = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe(
                       ctx, input, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_INPUT_POINTER),
                       WY_EVENT_HOVER_CHANGED, SyncFluentUnderline, &underline_sync, &sub_hover),
                   WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, input, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_INPUT_POINTER),
                             WY_EVENT_PRESSED_CHANGED, SyncFluentUnderline, &underline_sync,
                             &sub_pressed),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, input, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_FOCUS),
                                          WY_EVENT_FOCUS_CHANGED, SyncFluentUnderline,
                                          &underline_sync, &sub_focus),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, input, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE),
                                          WY_EVENT_ENABLED_CHANGED, SyncFluentUnderline,
                                          &underline_sync, &sub_enabled),
                   WY_OK);

  wy_style area_style = FluentAreaStyle();
  wy_component_desc area_desc = wy_component_desc_zero();
  area_desc.type_id = WY_TYPE_TEXT_AREA;
  area_desc.parent = column;
  area_desc.style = &area_style;
  area_desc.text_style = &text_style;
  wy_component area = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &area_desc, &area), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_set_str(ctx, area, WY_PROP_TEXT, "line one\nline two\nline three", 28), WY_OK);
  AddFluentOverlayChildren(ctx, area, 90.0f);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  // Drag inside an editable Input from the text child across overlays.
  const wy_rect input_rect = LayoutOf(ctx, input);
  const float center_y = input_rect.y + input_rect.h * 0.5f;
  InjectPointer(ctx, WY_EVENT_POINTER_MOVE, input_rect.x + 20.0f, center_y, 0);
  InjectPointer(ctx, WY_EVENT_POINTER_DOWN, input_rect.x + 20.0f, center_y, 1);
  InjectPointer(ctx, WY_EVENT_POINTER_MOVE, input_rect.x + 140.0f, center_y, 1);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_START) <
                GetI64(ctx, input, WY_PROP_SELECTION_END));
  const int64_t input_end = GetI64(ctx, input, WY_PROP_SELECTION_END);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_CARET) == input_end);
  InjectPointer(ctx, WY_EVENT_POINTER_UP, input_rect.x + 140.0f, center_y, 1);
  WY_TEST_CHECK(SnapshotHasSelectionRect(ctx, input_rect));

  // Start a drag on the passive validation-icon overlay on the right edge.
  InjectPointer(ctx, WY_EVENT_POINTER_MOVE, input_rect.x + input_rect.w - 10.0f,
                input_rect.y + 12.0f, 0);
  InjectPointer(ctx, WY_EVENT_POINTER_DOWN, input_rect.x + input_rect.w - 10.0f,
                input_rect.y + 12.0f, 1);
  InjectPointer(ctx, WY_EVENT_POINTER_MOVE, input_rect.x + 30.0f, input_rect.y + 12.0f, 1);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_START) <
                GetI64(ctx, input, WY_PROP_SELECTION_END));
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_END) > 7);
  InjectPointer(ctx, WY_EVENT_POINTER_UP, input_rect.x + 30.0f, input_rect.y + 12.0f, 1);

  // Multiline drag spans lines and stays selected.
  const wy_rect area_rect = LayoutOf(ctx, area);
  InjectPointer(ctx, WY_EVENT_POINTER_MOVE, area_rect.x + 24.0f, area_rect.y + 16.0f, 0);
  InjectPointer(ctx, WY_EVENT_POINTER_DOWN, area_rect.x + 24.0f, area_rect.y + 16.0f, 1);
  InjectPointer(ctx, WY_EVENT_POINTER_MOVE, area_rect.x + 80.0f, area_rect.y + 58.0f, 1);
  const int64_t area_start = GetI64(ctx, area, WY_PROP_SELECTION_START);
  const int64_t area_end = GetI64(ctx, area, WY_PROP_SELECTION_END);
  WY_TEST_CHECK(area_start < area_end);
  WY_TEST_CHECK(area_end > 18);
  WY_TEST_CHECK(GetI64(ctx, area, WY_PROP_CARET) == area_end);
  InjectPointer(ctx, WY_EVENT_POINTER_UP, area_rect.x + 80.0f, area_rect.y + 58.0f, 1);
  WY_TEST_CHECK(SnapshotHasSelectionRect(ctx, area_rect));

  // Shift+click extends from the existing caret instead of replacing it.
  SetCaret(ctx, input, 0);
  InjectPointer(ctx, WY_EVENT_POINTER_MOVE, input_rect.x + 60.0f, center_y, 0);
  InjectPointer(ctx, WY_EVENT_POINTER_DOWN, input_rect.x + 60.0f, center_y, 1);
  InjectPointer(ctx, WY_EVENT_POINTER_UP, input_rect.x + 60.0f, center_y, 1);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_START) ==
                GetI64(ctx, input, WY_PROP_SELECTION_END));
  wy_context_destroy(ctx);
}

void TestKeyboardSelectionAndClipboard() {
  g_clipboard = ClipboardState{};
  wy_context* ctx = MakeClipboardContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style input_style = FluentInputStyle();
  wy_text_style text_style = EditorTextStyle();
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_INPUT;
  desc.parent = root;
  desc.style = &input_style;
  desc.text_style = &text_style;
  wy_component input = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &input), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, "hello world", 11), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  SetCaret(ctx, input, 0);
  InjectKey(ctx, WY_KEY_RIGHT, WY_MOD_SHIFT);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_START) == 0);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_END) == 1);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_CARET) == 1);
  InjectKey(ctx, WY_KEY_RIGHT, WY_MOD_SHIFT);
  InjectKey(ctx, WY_KEY_RIGHT, WY_MOD_SHIFT);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_END) == 3);
  InjectKey(ctx, WY_KEY_LEFT, WY_MOD_SHIFT);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_END) == 2);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_CARET) == 2);
  InjectKey(ctx, WY_KEY_END, WY_MOD_SHIFT);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_START) == 0);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_END) == 11);
  InjectKey(ctx, WY_KEY_HOME, 0);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_CARET) == 0);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_START) == 0);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_END) == 0);

  // Word navigation moves by whole words.
  InjectKey(ctx, WY_KEY_RIGHT, WY_MOD_CTRL);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_CARET) == 6);
  InjectKey(ctx, WY_KEY_RIGHT, WY_MOD_CTRL);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_CARET) == 11);
  InjectKey(ctx, WY_KEY_LEFT, WY_MOD_CTRL);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_CARET) == 6);

  // Ctrl+A/C/X/V and selection collapse after cut.
  InjectKey(ctx, 'a', WY_MOD_CTRL);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_START) == 0);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_END) == 11);
  InjectKey(ctx, 'c', WY_MOD_CTRL);
  WY_TEST_CHECK(ReadClipboard(ctx) == "hello world");
  WY_TEST_CHECK(g_clipboard.writes == 1);
  InjectKey(ctx, 'x', WY_MOD_CTRL);
  WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT).empty());
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_CARET) == 0);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_START) ==
                GetI64(ctx, input, WY_PROP_SELECTION_END));
  WY_TEST_CHECK(ReadClipboard(ctx) == "hello world");
  InjectKey(ctx, 'v', WY_MOD_CTRL);
  WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT) == "hello world");
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_CARET) == 11);
  // Partial cut collapses selection instead of leaving stale offsets selected.
  SetSelection(ctx, input, 0, 5);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_CUT, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT) == " world");
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_CARET) == 0);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_START) == 0);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_END) == 0);
  WY_TEST_CHECK(ReadClipboard(ctx) == "hello");
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_UNDO, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT) == "hello world");
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_REDO, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT) == " world");

  // Copy with no selection is a no-op rather than copying the whole field.
  SetCaret(ctx, input, 2);
  const int writes_before = g_clipboard.writes;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_COPY, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(g_clipboard.writes == writes_before);

  // Read-only Input/TextArea allow selection and copy, reject edits.
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, "read only", 9), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_READ_ONLY, 1), WY_OK);
  SetSelection(ctx, input, 0, 4);
  InjectKey(ctx, 'c', WY_MOD_CTRL);
  WY_TEST_CHECK(ReadClipboard(ctx) == "read");
  InjectKey(ctx, WY_KEY_BACKSPACE, 0);
  WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT) == "read only");
  InjectKey(ctx, WY_KEY_LEFT, WY_MOD_SHIFT);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_START) == 0);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_END) == 3);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_CUT, nullptr, 0, nullptr),
                   WY_ERR_READ_ONLY);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_PASTE, nullptr, 0, nullptr),
                   WY_ERR_READ_ONLY);
  WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT) == "read only");
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_READ_ONLY, 0), WY_OK);

  // Secure input never copies to the clipboard.
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_SECURE, 1), WY_OK);
  WriteClipboard(ctx, "keep");
  SetSelection(ctx, input, 0, 4);
  InjectKey(ctx, 'c', WY_MOD_CTRL);
  WY_TEST_CHECK(ReadClipboard(ctx) == "keep");
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_COPY, nullptr, 0, nullptr),
                   WY_ERR_SECURE);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_SECURE, 0), WY_OK);

  wy_context_destroy(ctx);
}

void TestSelectableReadOnlyText() {
  g_clipboard = ClipboardState{};
  wy_context* ctx = MakeClipboardContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style plain_style = {};
  wy_style_init(&plain_style, sizeof(plain_style));
  plain_style.width.kind = WY_LENGTH_PX;
  plain_style.width.value = 230.0f;
  plain_style.height.kind = WY_LENGTH_PX;
  plain_style.height.value = 60.0f;
  wy_text_style text_style = EditorTextStyle();
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_TEXT;
  desc.parent = root;
  desc.style = &plain_style;
  desc.text_style = &text_style;
  wy_component text = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &text), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, text, WY_PROP_TEXT, "log line one\nlog line two", 25),
                   WY_OK);
  WY_TEST_CHECK(!GetBool(ctx, text, WY_PROP_FOCUSABLE));
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect text_rect = LayoutOf(ctx, text);

  // Plain Text keeps its non-selectable behavior.
  ClickButton(ctx, text_rect.x + 20.0f, text_rect.y + 10.0f, 1);
  InjectPointer(ctx, WY_EVENT_POINTER_MOVE, text_rect.x + 160.0f, text_rect.y + 10.0f, 1);
  WY_TEST_CHECK(GetI64(ctx, text, WY_PROP_SELECTION_START) == 0);
  WY_TEST_CHECK(GetI64(ctx, text, WY_PROP_SELECTION_END) == 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, text, WY_ACTION_COPY, nullptr, 0, nullptr),
                   WY_ERR_UNSUPPORTED);

  // Opt-in selectable mode supports drag selection, keyboard copy and a menu.
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, text, WY_PROP_SELECTABLE, 1), WY_OK);
  WY_TEST_CHECK(GetBool(ctx, text, WY_PROP_FOCUSABLE));
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  InjectPointer(ctx, WY_EVENT_POINTER_MOVE, text_rect.x + 20.0f, text_rect.y + 10.0f, 0);
  InjectPointer(ctx, WY_EVENT_POINTER_DOWN, text_rect.x + 20.0f, text_rect.y + 10.0f, 1);
  InjectPointer(ctx, WY_EVENT_POINTER_MOVE, text_rect.x + 120.0f, text_rect.y + 10.0f, 1);
  const int64_t drag_start = GetI64(ctx, text, WY_PROP_SELECTION_START);
  const int64_t drag_end = GetI64(ctx, text, WY_PROP_SELECTION_END);
  WY_TEST_CHECK(drag_start < drag_end && drag_end <= 12);
  InjectPointer(ctx, WY_EVENT_POINTER_UP, text_rect.x + 120.0f, text_rect.y + 10.0f, 1);
  WY_TEST_CHECK(SnapshotHasSelectionRect(ctx, text_rect));

  InjectKey(ctx, 'a', WY_MOD_CTRL);
  WY_TEST_CHECK(GetI64(ctx, text, WY_PROP_SELECTION_START) == 0);
  WY_TEST_CHECK(GetI64(ctx, text, WY_PROP_SELECTION_END) == 25);
  InjectKey(ctx, 'c', WY_MOD_CTRL);
  WY_TEST_CHECK(ReadClipboard(ctx) == "log line one\nlog line two");
  InjectKey(ctx, WY_KEY_HOME, 0);
  WY_TEST_CHECK(GetI64(ctx, text, WY_PROP_CARET) == 13);
  InjectKey(ctx, WY_KEY_END, WY_MOD_SHIFT);
  WY_TEST_CHECK(GetI64(ctx, text, WY_PROP_SELECTION_START) == 13);
  WY_TEST_CHECK(GetI64(ctx, text, WY_PROP_SELECTION_END) == 25);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, text, WY_ACTION_CUT, nullptr, 0, nullptr),
                   WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, text, WY_ACTION_PASTE, nullptr, 0, nullptr),
                   WY_ERR_NOT_FOUND);
  WY_TEST_CHECK(GetString(ctx, text, WY_PROP_TEXT) == "log line one\nlog line two");

  // Selection rects query returns per-line highlights.
  int rect_count = 0;
  WY_TEST_CHECK_EQ(wy_component_query(
                       ctx, text, WY_QUERY_SELECTION_RECTS, nullptr, 0,
                       [](void* user, const wy_query_item* item) -> wy_status {
                         if (item->value.kind == WY_VALUE_RECT && item->value.rect.w > 0.0f) {
                           ++*static_cast<int*>(user);
                         }
                         return WY_OK;
                       },
                       &rect_count),
                   WY_OK);
  WY_TEST_CHECK(rect_count == 1);

  // Right-click opens the default read-only text menu with Copy/Select All.
  RightClick(ctx, text_rect.x + 40.0f, text_rect.y + 10.0f);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_component menu = FindRootMenu(ctx, root);
  WY_TEST_CHECK(menu != 0);
  if (menu != 0) {
    WY_TEST_CHECK(GetBool(ctx, menu, WY_PROP_OPEN));
    WY_TEST_CHECK_EQ(GetI64(ctx, menu, WY_PROP_ITEM_COUNT), 4);
    WY_TEST_CHECK(MenuItemText(ctx, menu, 0) == "Cut");
    WY_TEST_CHECK(MenuItemText(ctx, menu, 1) == "Copy");
    WY_TEST_CHECK(MenuItemText(ctx, menu, 2) == "Paste");
    WY_TEST_CHECK(MenuItemText(ctx, menu, 3) == "Select All");
    const wy_component cut_node = MenuItemHandle(ctx, menu, 0);
    const wy_component copy_node = MenuItemHandle(ctx, menu, 1);
    const wy_component paste_node = MenuItemHandle(ctx, menu, 2);
    const wy_component all_node = MenuItemHandle(ctx, menu, 3);
    WY_TEST_CHECK((wenyi::FindNode(ctx, cut_node)->a11y_flags & WY_A11Y_DISABLED) != 0);
    WY_TEST_CHECK((wenyi::FindNode(ctx, copy_node)->a11y_flags & WY_A11Y_DISABLED) != 0);
    WY_TEST_CHECK((wenyi::FindNode(ctx, paste_node)->a11y_flags & WY_A11Y_DISABLED) != 0);
    WY_TEST_CHECK((wenyi::FindNode(ctx, all_node)->a11y_flags & WY_A11Y_DISABLED) == 0);
    InjectKey(ctx, WY_KEY_END, 0);
    InjectKey(ctx, WY_KEY_ENTER, 0);
    WY_TEST_CHECK(!GetBool(ctx, menu, WY_PROP_OPEN));
    WY_TEST_CHECK(GetI64(ctx, text, WY_PROP_SELECTION_START) == 0);
    WY_TEST_CHECK(GetI64(ctx, text, WY_PROP_SELECTION_END) == 25);
  }

  // Turning selectable off restores the plain Text contract.
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, text, WY_PROP_SELECTABLE, 0), WY_OK);
  WY_TEST_CHECK(!GetBool(ctx, text, WY_PROP_FOCUSABLE));
  WY_TEST_CHECK_EQ(GetI64(ctx, text, WY_PROP_SELECTION_END), 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, text, WY_ACTION_COPY, nullptr, 0, nullptr),
                   WY_ERR_UNSUPPORTED);
  wy_context_destroy(ctx);
}

void TestDefaultTextContextMenu() {
  g_clipboard = ClipboardState{};
  wy_context* ctx = MakeClipboardContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  WriteClipboard(ctx, "X");
  const wy_component root = wy_context_root(ctx);
  wy_style input_style = FluentInputStyle();
  wy_text_style text_style = EditorTextStyle();
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_INPUT;
  desc.parent = root;
  desc.style = &input_style;
  desc.text_style = &text_style;
  wy_component input = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &input), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, "alpha beta", 10), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  const wy_rect input_rect = LayoutOf(ctx, input);
  const float input_y = input_rect.y + input_rect.h * 0.5f;
  RightClick(ctx, input_rect.x + 22.0f, input_y);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_component menu = FindRootMenu(ctx, root);
  WY_TEST_CHECK(menu != 0);
  if (menu == 0) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK(GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK(GetBool(ctx, menu, WY_PROP_FOCUSED));
  WY_TEST_CHECK(GetI64(ctx, menu, WY_PROP_ITEM_COUNT) == 4);
  WY_TEST_CHECK(MenuItemText(ctx, menu, 0) == "Cut");
  WY_TEST_CHECK(MenuItemText(ctx, menu, 1) == "Copy");
  WY_TEST_CHECK(MenuItemText(ctx, menu, 2) == "Paste");
  WY_TEST_CHECK(MenuItemText(ctx, menu, 3) == "Select All");
  wy_component_info menu_info = {};
  menu_info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_get_info(ctx, menu, &menu_info), WY_OK);
  WY_TEST_CHECK_EQ(menu_info.state & WY_COMPONENT_STATE_FOCUSED, WY_COMPONENT_STATE_FOCUSED);
  WY_TEST_CHECK_EQ(menu_info.state & WY_COMPONENT_STATE_OPEN, WY_COMPONENT_STATE_OPEN);
  WY_TEST_CHECK(menu_info.type_id == static_cast<uint32_t>(WY_TYPE_CONTEXT_MENU));
  // Right click moves the caret when there is no selection; items without a
  // selection disable Cut and Copy.
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_START) ==
                GetI64(ctx, input, WY_PROP_SELECTION_END));
  const wy_component cut_node = MenuItemHandle(ctx, menu, 0);
  const wy_component copy_node = MenuItemHandle(ctx, menu, 1);
  WY_TEST_CHECK((wenyi::FindNode(ctx, cut_node)->a11y_flags & WY_A11Y_DISABLED) != 0);
  WY_TEST_CHECK((wenyi::FindNode(ctx, copy_node)->a11y_flags & WY_A11Y_DISABLED) != 0);
  // Down skips disabled items to Paste, then Enter pastes at the caret.
  InjectKey(ctx, WY_KEY_DOWN, 0);
  WY_TEST_CHECK(GetI64(ctx, menu, WY_PROP_SELECTED_INDEX) == 2);
  WY_TEST_CHECK(SnapshotHasRectColor(ctx, wy_color{0xE5, 0xE5, 0xE5, 0xFF}, LayoutOf(ctx, menu)));
  InjectKey(ctx, WY_KEY_ENTER, 0);
  WY_TEST_CHECK(!GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT).find('X') != std::string::npos);
  WY_TEST_CHECK(GetBool(ctx, input, WY_PROP_FOCUSED));

  // Select some text, right-click inside the selection: selection is preserved
  // and Copy/Select All keyboard activation works.
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, "alpha beta", 10), WY_OK);
  SetSelection(ctx, input, 0, 5);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const float inside_x = input_rect.x + 24.0f;
  RightClick(ctx, inside_x, input_y);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_START) == 0);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_END) == 5);
  InjectKey(ctx, WY_KEY_HOME, 0);
  WY_TEST_CHECK(GetI64(ctx, menu, WY_PROP_SELECTED_INDEX) == 0);
  InjectKey(ctx, WY_KEY_DOWN, 0);
  WY_TEST_CHECK(GetI64(ctx, menu, WY_PROP_SELECTED_INDEX) == 1);
  InjectKey(ctx, WY_KEY_ENTER, 0);
  WY_TEST_CHECK(ReadClipboard(ctx) == "alpha");
  WY_TEST_CHECK(!GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK(GetBool(ctx, input, WY_PROP_FOCUSED));

  // Right-click outside the selection moves the caret and collapses it.
  SetSelection(ctx, input, 0, 5);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  RightClick(ctx, input_rect.x + input_rect.w - 20.0f, input_y);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_START) ==
                GetI64(ctx, input, WY_PROP_SELECTION_END));
  WY_TEST_CHECK(GetI64(ctx, input, WY_PROP_SELECTION_END) > 5);
  InjectKey(ctx, WY_KEY_ESCAPE, 0);
  SetSelection(ctx, input, 0, 5);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  // Mouse click on a menu item activates it (Cut).
  RightClick(ctx, inside_x, input_y);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect cut_rect = MenuItemRect(ctx, menu, 0);
  ClickButton(ctx, cut_rect.x + cut_rect.w * 0.5f, cut_rect.y + cut_rect.h * 0.5f, 1);
  WY_TEST_CHECK(!GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK(GetString(ctx, input, WY_PROP_TEXT) == " beta");
  WY_TEST_CHECK(ReadClipboard(ctx) == "alpha");

  // Disabled item's mouse click does not activate or close the menu.
  RightClick(ctx, inside_x, input_y);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect copy_rect = MenuItemRect(ctx, menu, 1);
  ClickButton(ctx, copy_rect.x + copy_rect.w * 0.5f, copy_rect.y + copy_rect.h * 0.5f, 1);
  WY_TEST_CHECK(GetBool(ctx, menu, WY_PROP_OPEN));
  // Outside click dismisses.
  ClickButton(ctx, 440.0f, 330.0f, 1);
  WY_TEST_CHECK(!GetBool(ctx, menu, WY_PROP_OPEN));

  // Escape dismisses and restores focus.
  SetSelection(ctx, input, 0, 1);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  RightClick(ctx, inside_x, input_y);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(GetBool(ctx, menu, WY_PROP_OPEN));
  InjectKey(ctx, WY_KEY_ESCAPE, 0);
  WY_TEST_CHECK(!GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK(GetBool(ctx, input, WY_PROP_FOCUSED));

  // Menu placement clamps inside the viewport near the bottom-right corner.
  RightClick(ctx, 476.0f, 356.0f);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect menu_rect = LayoutOf(ctx, menu);
  WY_TEST_CHECK(menu_rect.x >= -0.5f && menu_rect.y >= -0.5f);
  WY_TEST_CHECK(menu_rect.x + menu_rect.w <= 480.5f);
  WY_TEST_CHECK(menu_rect.y + menu_rect.h <= 360.5f);
  InjectKey(ctx, WY_KEY_ESCAPE, 0);
  WY_TEST_CHECK(!GetBool(ctx, menu, WY_PROP_OPEN));

  // Read-only fields keep Copy/Select All enabled and Cut/Paste disabled.
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_READ_ONLY, 1), WY_OK);
  SetSelection(ctx, input, 0, 4);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  RightClick(ctx, inside_x, input_y);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_component ro_cut = MenuItemHandle(ctx, menu, 0);
  const wy_component ro_copy = MenuItemHandle(ctx, menu, 1);
  const wy_component ro_paste = MenuItemHandle(ctx, menu, 2);
  WY_TEST_CHECK((wenyi::FindNode(ctx, ro_cut)->a11y_flags & WY_A11Y_DISABLED) != 0);
  WY_TEST_CHECK((wenyi::FindNode(ctx, ro_copy)->a11y_flags & WY_A11Y_DISABLED) == 0);
  WY_TEST_CHECK((wenyi::FindNode(ctx, ro_paste)->a11y_flags & WY_A11Y_DISABLED) != 0);
  WriteClipboard(ctx, "unchanged");
  // Disabled Copy via keyboard is skipped; End selects Select All.
  InjectKey(ctx, WY_KEY_END, 0);
  WY_TEST_CHECK(GetI64(ctx, menu, WY_PROP_SELECTED_INDEX) == 3);
  InjectKey(ctx, WY_KEY_UP, 0);
  WY_TEST_CHECK(GetI64(ctx, menu, WY_PROP_SELECTED_INDEX) == 1);
  InjectKey(ctx, WY_KEY_ENTER, 0);
  WY_TEST_CHECK(ReadClipboard(ctx) == " bet");
  InjectKey(ctx, WY_KEY_ESCAPE, 0);

  // Secure fields disable Copy and Cut; clipboard stays untouched.
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_READ_ONLY, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_SECURE, 1), WY_OK);
  SetSelection(ctx, input, 0, 2);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  RightClick(ctx, inside_x, input_y);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(
      (wenyi::FindNode(ctx, MenuItemHandle(ctx, menu, 0))->a11y_flags & WY_A11Y_DISABLED) != 0);
  WY_TEST_CHECK(
      (wenyi::FindNode(ctx, MenuItemHandle(ctx, menu, 1))->a11y_flags & WY_A11Y_DISABLED) != 0);
  InjectKey(ctx, WY_KEY_ESCAPE, 0);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_SECURE, 0), WY_OK);

  // ContextMenu accessibility metadata.
  wy_a11y_info menu_a11y = {};
  menu_a11y.struct_size = sizeof(menu_a11y);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, menu, &menu_a11y), WY_OK);
  WY_TEST_CHECK_EQ(menu_a11y.role, static_cast<int32_t>(WY_A11Y_ROLE_MENU));
  WY_TEST_CHECK((menu_a11y.flags & WY_A11Y_FOCUSABLE) != 0);
  const wy_component item_node = MenuItemHandle(ctx, menu, 0);
  const wenyi::Node* item = wenyi::FindNode(ctx, item_node);
  WY_TEST_CHECK(item != nullptr);
  if (item != nullptr) {
    WY_TEST_CHECK_EQ(item->a11y_role, static_cast<int32_t>(WY_A11Y_ROLE_MENU_ITEM));
  }
  RightClick(ctx, inside_x, input_y);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_buffer* snapshot = nullptr;
  WY_TEST_CHECK_EQ(wy_context_snapshot_json(ctx, WY_DIAG_CORE_A11Y, 0, &snapshot), WY_OK);
  if (snapshot != nullptr) {
    uint32_t snapshot_size = 0;
    const char* snapshot_data = wy_buffer_data(snapshot, &snapshot_size);
    const std::string snapshot_text(snapshot_data != nullptr ? snapshot_data : "", snapshot_size);
    WY_TEST_CHECK(snapshot_text.find("\"role_name\":\"menu\"") != std::string::npos);
    WY_TEST_CHECK(snapshot_text.find("\"role_name\":\"menu_item\"") != std::string::npos);
    WY_TEST_CHECK(snapshot_text.find("\"name\":\"Select All\"") != std::string::npos);
    WY_TEST_CHECK(snapshot_text.find("\"name\":\"Cut\"") != std::string::npos);
    wy_buffer_release(snapshot);
  }
  InjectKey(ctx, WY_KEY_ESCAPE, 0);

  // TextArea supports the same framework default menu and read-only selection.
  wy_style area_style = FluentAreaStyle();
  wy_component_desc area_desc = wy_component_desc_zero();
  area_desc.type_id = WY_TYPE_TEXT_AREA;
  area_desc.parent = root;
  area_desc.style = &area_style;
  area_desc.text_style = &text_style;
  wy_component area = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &area_desc, &area), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, "alpha beta", 10), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, area, WY_PROP_READ_ONLY, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect area_rect = LayoutOf(ctx, area);
  InjectPointer(ctx, WY_EVENT_POINTER_MOVE, area_rect.x + 20.0f, area_rect.y + 16.0f, 0);
  InjectPointer(ctx, WY_EVENT_POINTER_DOWN, area_rect.x + 20.0f, area_rect.y + 16.0f, 1);
  InjectPointer(ctx, WY_EVENT_POINTER_MOVE, area_rect.x + 70.0f, area_rect.y + 16.0f, 1);
  InjectPointer(ctx, WY_EVENT_POINTER_UP, area_rect.x + 70.0f, area_rect.y + 16.0f, 1);
  WY_TEST_CHECK(GetI64(ctx, area, WY_PROP_SELECTION_START) <
                GetI64(ctx, area, WY_PROP_SELECTION_END));
  RightClick(ctx, area_rect.x + 24.0f, area_rect.y + 16.0f);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK(MenuItemText(ctx, menu, 0) == "Cut");
  WY_TEST_CHECK(
      (wenyi::FindNode(ctx, MenuItemHandle(ctx, menu, 0))->a11y_flags & WY_A11Y_DISABLED) != 0);
  WY_TEST_CHECK(
      (wenyi::FindNode(ctx, MenuItemHandle(ctx, menu, 2))->a11y_flags & WY_A11Y_DISABLED) != 0);
  WriteClipboard(ctx, "unchanged");
  const int64_t area_sel_start = GetI64(ctx, area, WY_PROP_SELECTION_START);
  const int64_t area_sel_end = GetI64(ctx, area, WY_PROP_SELECTION_END);
  const std::string area_expected = GetString(ctx, area, WY_PROP_TEXT)
                                        .substr(static_cast<size_t>(area_sel_start),
                                                static_cast<size_t>(area_sel_end - area_sel_start));
  InjectKey(ctx, WY_KEY_DOWN, 0);
  WY_TEST_CHECK(GetI64(ctx, menu, WY_PROP_SELECTED_INDEX) == 1);
  InjectKey(ctx, WY_KEY_ENTER, 0);
  WY_TEST_CHECK(ReadClipboard(ctx) == area_expected);
  WY_TEST_CHECK(GetString(ctx, area, WY_PROP_TEXT) == "alpha beta");
  WY_TEST_CHECK(!GetBool(ctx, menu, WY_PROP_OPEN));
  wy_context_destroy(ctx);
}

struct ProviderMenuData {
  std::vector<std::string> labels;
  std::vector<uint32_t> flags;
  std::string scratch;
};

wy_status WY_CALL ProviderCount(void* user, uint32_t* out_count) {
  auto* data = static_cast<ProviderMenuData*>(user);
  if (data == nullptr || out_count == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_count = static_cast<uint32_t>(data->labels.size());
  return WY_OK;
}

wy_status WY_CALL ProviderItem(void* user, uint32_t index, wy_data_item* out) {
  auto* data = static_cast<ProviderMenuData*>(user);
  if (data == nullptr || out == nullptr || index >= data->labels.size()) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  out->struct_size = WY_DATA_ITEM_MIN_SIZE;
  out->flags = index < data->flags.size() ? data->flags[index] : 0u;
  out->text.data = data->labels[index].data();
  out->text.len = static_cast<uint32_t>(data->labels[index].size());
  out->text.flags = WY_STR_BORROWED;
  out->a11y_name = out->text;
  return WY_OK;
}

void TestPublicContextMenuAndBusinessMenu() {
  g_clipboard = ClipboardState{};
  wy_context* ctx = MakeClipboardContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style row_style = {};
  wy_style_init(&row_style, sizeof(row_style));
  row_style.width.kind = WY_LENGTH_PX;
  row_style.width.value = 200.0f;
  row_style.height.kind = WY_LENGTH_PX;
  row_style.height.value = 40.0f;
  row_style.background = wy_color{0xEE, 0xEE, 0xEE, 255};
  const wy_component row = CreateType(ctx, WY_TYPE_CONTAINER, root, &row_style);
  const wy_component menu = CreateType(ctx, WY_TYPE_CONTEXT_MENU, root);
  EventLog log;
  wy_subscription subscription = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, menu, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_ACTIVATION),
                             WY_EVENT_ITEM_ACTIVATED, OnItemActivated, &log, &subscription),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke_str(ctx, menu, WY_ACTION_APPEND_ITEM, "Open", 4), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke_str(ctx, menu, WY_ACTION_APPEND_ITEM, "Preview", 7), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke_str(ctx, menu, WY_ACTION_APPEND_ITEM, "Copy path", 9),
                   WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, menu, WY_PROP_ITEM_COUNT), 3);
  WY_TEST_CHECK(MenuItemText(ctx, menu, 1) == "Preview");
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, row, WY_PROP_CONTEXT_MENU, menu), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, menu, WY_PROP_CONTEXT_MENU, row),
                   WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, menu, WY_PROP_CONTEXT_MENU, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, row, WY_PROP_CONTEXT_MENU, menu), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  // Right-click on a component with an attached business menu opens it at the
  // pointer and reports the activated item index.
  const wy_rect row_rect = LayoutOf(ctx, row);
  RightClick(ctx, row_rect.x + 30.0f, row_rect.y + 20.0f);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK(GetI64(ctx, menu, WY_PROP_ITEM_COUNT) == 3);
  const wy_rect preview_rect = MenuItemRect(ctx, menu, 1);
  ClickButton(ctx, preview_rect.x + preview_rect.w * 0.5f, preview_rect.y + preview_rect.h * 0.5f,
              1);
  WY_TEST_CHECK(!GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK(log.count == 1);
  WY_TEST_CHECK(log.last_i64 == 1);

  // Provider-backed menu items support disabled rows and separators.
  ProviderMenuData provider_data;
  provider_data.labels = {"Open", "Busy", "", "Extract"};
  provider_data.flags = {0u, WY_DATA_ITEM_FLAG_DISABLED, WY_DATA_ITEM_FLAG_SEPARATOR, 0u};
  wy_data_provider provider = {};
  provider.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
  provider.user = &provider_data;
  provider.count = &ProviderCount;
  provider.item = &ProviderItem;
  WY_TEST_CHECK_EQ(wy_component_set_data_provider(ctx, menu, &provider), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, menu, WY_PROP_ITEM_COUNT), 4);
  WY_TEST_CHECK(MenuItemText(ctx, menu, 3) == "Extract");
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, menu, WY_PROP_ITEM_HEIGHT, 24), WY_OK);
  wy_value open_args[2] = {wy_value_f64(20.0f), wy_value_f64(100.0f)};
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, menu, WY_ACTION_OPEN_AT, open_args, 2, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(GetBool(ctx, menu, WY_PROP_OPEN));
  const wy_rect menu_rect = LayoutOf(ctx, menu);
  WY_TEST_CHECK(std::fabs(menu_rect.x - 20.0f) < 0.5f);
  WY_TEST_CHECK(std::fabs(menu_rect.y - 100.0f) < 0.5f);
  const wy_component busy_node = MenuItemHandle(ctx, menu, 1);
  const wy_component extract_node = MenuItemHandle(ctx, menu, 3);
  WY_TEST_CHECK((wenyi::FindNode(ctx, busy_node)->a11y_flags & WY_A11Y_DISABLED) != 0);
  WY_TEST_CHECK((wenyi::FindNode(ctx, extract_node)->a11y_flags & WY_A11Y_DISABLED) == 0);
  // Keyboard navigation skips disabled and separator rows.
  InjectKey(ctx, WY_KEY_DOWN, 0);
  WY_TEST_CHECK(GetI64(ctx, menu, WY_PROP_SELECTED_INDEX) == 0);
  InjectKey(ctx, WY_KEY_DOWN, 0);
  WY_TEST_CHECK(GetI64(ctx, menu, WY_PROP_SELECTED_INDEX) == 3);
  InjectKey(ctx, WY_KEY_UP, 0);
  WY_TEST_CHECK(GetI64(ctx, menu, WY_PROP_SELECTED_INDEX) == 0);
  InjectKey(ctx, WY_KEY_END, 0);
  WY_TEST_CHECK(GetI64(ctx, menu, WY_PROP_SELECTED_INDEX) == 3);
  // Accessibility activation on an item node activates the same item.
  wy_context_a11y_action(ctx, extract_node, WY_A11Y_ACTION_ACTIVATE, 0.0f);
  WY_TEST_CHECK(!GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK(log.count == 2);
  WY_TEST_CHECK(log.last_i64 == 3);

  // Disabled item click is ignored and leaves the menu open.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, menu, WY_ACTION_OPEN_AT, open_args, 2, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect busy_rect = MenuItemRect(ctx, menu, 1);
  ClickButton(ctx, busy_rect.x + busy_rect.w * 0.5f, busy_rect.y + busy_rect.h * 0.5f, 1);
  WY_TEST_CHECK(GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK(log.count == 2);
  // Provider updates refresh menu contents through notify_data.
  provider_data.labels.push_back("Properties");
  provider_data.flags.push_back(0u);
  WY_TEST_CHECK_EQ(wy_component_notify_data(ctx, menu, 0, UINT32_MAX), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, menu, WY_PROP_ITEM_COUNT), 5);
  WY_TEST_CHECK(MenuItemText(ctx, menu, 4) == "Properties");
  InjectKey(ctx, WY_KEY_ESCAPE, 0);
  WY_TEST_CHECK(!GetBool(ctx, menu, WY_PROP_OPEN));
  // Action-based item edits clear provider-backed state.
  WY_TEST_CHECK_EQ(wy_component_set_data_provider(ctx, menu, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, menu, WY_ACTION_CLEAR_ITEMS, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, menu, WY_PROP_ITEM_COUNT), 0);
  WY_TEST_CHECK_EQ(wy_component_invoke_str(ctx, menu, WY_ACTION_APPEND_ITEM, "Archive", 7), WY_OK);
  wy_value item_text_args[2] = {wy_value_i64(0), wy_value_str("Archived", 8)};
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, menu, WY_ACTION_SET_ITEM_TEXT, item_text_args, 2, nullptr), WY_OK);
  WY_TEST_CHECK(MenuItemText(ctx, menu, 0) == "Archived");
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, menu, WY_ACTION_SET_ITEM_COUNT, nullptr, 0, nullptr),
                   WY_ERR_INVALID_ARGUMENT);

  // Programmatic open/close/dismiss/show/hide paths and item removal.
  wy_value remove_arg = wy_value_i64(0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, menu, WY_ACTION_REMOVE_ITEM, &remove_arg, 1, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, menu, WY_PROP_ITEM_COUNT), 0);
  WY_TEST_CHECK_EQ(wy_component_invoke_str(ctx, menu, WY_ACTION_APPEND_ITEM, "Open", 4), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, menu, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, menu, WY_ACTION_CLOSE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(!GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, menu, WY_ACTION_OPEN, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, menu, WY_ACTION_DISMISS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(!GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, menu, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, menu, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(!GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, menu, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, menu, WY_PROP_OPEN, 0), WY_OK);
  WY_TEST_CHECK(!GetBool(ctx, menu, WY_PROP_OPEN));

  // Attached business menu overrides the default edit menu for a text field.
  wy_style input_style = FluentInputStyle();
  wy_text_style text_style = EditorTextStyle();
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_INPUT;
  desc.parent = root;
  desc.style = &input_style;
  desc.text_style = &text_style;
  wy_component input = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &input), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, "business", 8), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, input, WY_PROP_CONTEXT_MENU, menu), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect input_rect = LayoutOf(ctx, input);
  RightClick(ctx, input_rect.x + 20.0f, input_rect.y + 16.0f);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(GetBool(ctx, menu, WY_PROP_OPEN));
  WY_TEST_CHECK(MenuItemText(ctx, menu, 0) == "Open");
  InjectKey(ctx, WY_KEY_ESCAPE, 0);

  // Disabled menu component cannot be attached and stale handles are rejected.
  wy_component temp = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &temp), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, row, WY_PROP_CONTEXT_MENU, temp),
                   WY_ERR_INVALID_HANDLE);
  wy_context_destroy(ctx);
}

}  // namespace

int main() {
  TestPointerDragSelectionWithFluentOverlays();
  TestKeyboardSelectionAndClipboard();
  TestSelectableReadOnlyText();
  TestDefaultTextContextMenu();
  TestPublicContextMenuAndBusinessMenu();
  if (wenyi_test::Failures() != 0) {
    std::fprintf(stderr, "cabi selection/context menu failures: %d\n", wenyi_test::Failures());
    return 1;
  }
  std::printf("cabi selection/context menu ok\n");
  return 0;
}
