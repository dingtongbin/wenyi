// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "adapters/sdl3/sdl3_platform_adapter.h"

namespace wenyi {
namespace {

struct Sdl3CState {
  std::unique_ptr<PlatformAdapter> adapter;
  std::string clipboard_cache;
  std::vector<std::string> dialog_paths;
  std::vector<const char*> dialog_path_ptrs;
  std::vector<std::string> font_paths;
  std::vector<const char*> font_path_ptrs;
};

Sdl3CState* State(void* handle) { return static_cast<Sdl3CState*>(handle); }

wy_platform_window* ToCWindow(void* window) { return static_cast<wy_platform_window*>(window); }

void* FromCWindow(wy_platform_window* window) { return static_cast<void*>(window); }

int32_t ToPlatformEventType(PlatformEventType type) {
  switch (type) {
    case PlatformEventType::kQuit:
      return WY_PLATFORM_EVENT_QUIT;
    case PlatformEventType::kWindowResized:
      return WY_PLATFORM_EVENT_WINDOW_RESIZED;
    case PlatformEventType::kWindowMinimized:
      return WY_PLATFORM_EVENT_WINDOW_MINIMIZED;
    case PlatformEventType::kWindowRestored:
      return WY_PLATFORM_EVENT_WINDOW_RESTORED;
    case PlatformEventType::kWindowMaximized:
      return WY_PLATFORM_EVENT_WINDOW_MAXIMIZED;
    case PlatformEventType::kWindowExposed:
      return WY_PLATFORM_EVENT_WINDOW_EXPOSED;
    case PlatformEventType::kWindowFocusGained:
      return WY_PLATFORM_EVENT_WINDOW_FOCUS_GAINED;
    case PlatformEventType::kWindowFocusLost:
      return WY_PLATFORM_EVENT_WINDOW_FOCUS_LOST;
    case PlatformEventType::kWindowCloseRequested:
      return WY_PLATFORM_EVENT_WINDOW_CLOSE_REQUESTED;
    case PlatformEventType::kKeyDown:
      return WY_PLATFORM_EVENT_KEY_DOWN;
    case PlatformEventType::kKeyUp:
      return WY_PLATFORM_EVENT_KEY_UP;
    case PlatformEventType::kTextInput:
      return WY_PLATFORM_EVENT_TEXT_INPUT;
    case PlatformEventType::kTextEditing:
      return WY_PLATFORM_EVENT_TEXT_EDITING;
    case PlatformEventType::kImeCandidates:
      return WY_PLATFORM_EVENT_TEXT_CANDIDATES;
    case PlatformEventType::kPointerMove:
      return WY_PLATFORM_EVENT_POINTER_MOVE;
    case PlatformEventType::kPointerDown:
      return WY_PLATFORM_EVENT_POINTER_DOWN;
    case PlatformEventType::kPointerUp:
      return WY_PLATFORM_EVENT_POINTER_UP;
    case PlatformEventType::kPointerWheel:
      return WY_PLATFORM_EVENT_POINTER_WHEEL;
    case PlatformEventType::kDpiChanged:
      return WY_PLATFORM_EVENT_DPI_CHANGED;
    case PlatformEventType::kWindowPixelSizeChanged:
      return WY_PLATFORM_EVENT_WINDOW_PIXEL_SIZE_CHANGED;
    case PlatformEventType::kPointerEnter:
      return WY_PLATFORM_EVENT_POINTER_ENTER;
    case PlatformEventType::kPointerLeave:
      return WY_PLATFORM_EVENT_POINTER_LEAVE;
    case PlatformEventType::kPointerCancel:
      return WY_PLATFORM_EVENT_POINTER_CANCEL;
    case PlatformEventType::kGesture:
      return WY_PLATFORM_EVENT_GESTURE;
    case PlatformEventType::kDropFile:
      return WY_PLATFORM_EVENT_DROP_FILE;
    case PlatformEventType::kDropText:
      return WY_PLATFORM_EVENT_DROP_TEXT;
    case PlatformEventType::kDragEnter:
      return WY_PLATFORM_EVENT_DRAG_ENTER;
    case PlatformEventType::kDragOver:
      return WY_PLATFORM_EVENT_DRAG_OVER;
    case PlatformEventType::kDragLeave:
      return WY_PLATFORM_EVENT_DRAG_LEAVE;
    case PlatformEventType::kSystemThemeChanged:
      return WY_PLATFORM_EVENT_SYSTEM_THEME_CHANGED;
    default:
      return WY_PLATFORM_EVENT_UNKNOWN;
  }
}

extern "C" {

void* Sdl3CCreate(const wy_platform_config* config) {
  (void)config;
  auto state = std::make_unique<Sdl3CState>();
  state->adapter = CreateSdl3PlatformAdapter();
  if (state->adapter == nullptr || !state->adapter->initialize()) {
    return nullptr;
  }
  return state.release();
}

void Sdl3CDestroy(void* handle) {
  Sdl3CState* state = State(handle);
  if (state == nullptr) {
    return;
  }
  state->adapter->shutdown();
  delete state;
}

int Sdl3CCreateWindow(void* handle, const wy_platform_window_desc* desc, wy_platform_window** out) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || desc == nullptr || out == nullptr) {
    return 1;
  }
  *out = nullptr;
  PlatformWindowDesc native;
  native.title = desc->title;
  native.width = desc->width;
  native.height = desc->height;
  native.resizable = desc->resizable != 0;
  native.high_dpi = desc->high_dpi != 0;
  native.hidden = desc->hidden != 0;
  native.fullscreen = desc->fullscreen != 0;
  native.present_mode = desc->present_mode;
  native.x = desc->x;
  native.y = desc->y;
  native.positioned = desc->positioned != 0;
  void* window = state->adapter->create_window(native);
  if (window == nullptr) {
    return 1;
  }
  *out = ToCWindow(window);
  return 0;
}

void Sdl3CDestroyWindow(void* handle, wy_platform_window* window) {
  Sdl3CState* state = State(handle);
  if (state != nullptr && window != nullptr) {
    state->adapter->destroy_window(FromCWindow(window));
  }
}

void Sdl3CSetWindowTitle(void* handle, wy_platform_window* window, const char* title) {
  Sdl3CState* state = State(handle);
  if (state != nullptr && window != nullptr) {
    state->adapter->set_window_title(FromCWindow(window), title);
  }
}

void Sdl3CShowWindow(void* handle, wy_platform_window* window, int show) {
  Sdl3CState* state = State(handle);
  if (state != nullptr && window != nullptr) {
    state->adapter->show_window(FromCWindow(window), show != 0);
  }
}

void Sdl3CMinimizeWindow(void* handle, wy_platform_window* window) {
  Sdl3CState* state = State(handle);
  if (state != nullptr && window != nullptr) {
    state->adapter->minimize_window(FromCWindow(window));
  }
}

void Sdl3CRestoreWindow(void* handle, wy_platform_window* window) {
  Sdl3CState* state = State(handle);
  if (state != nullptr && window != nullptr) {
    state->adapter->restore_window(FromCWindow(window));
  }
}

void Sdl3CMaximizeWindow(void* handle, wy_platform_window* window) {
  Sdl3CState* state = State(handle);
  if (state != nullptr && window != nullptr) {
    state->adapter->maximize_window(FromCWindow(window));
  }
}

int Sdl3CWindowMinimized(void* handle, wy_platform_window* window) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || window == nullptr) {
    return 0;
  }
  return state->adapter->window_minimized(FromCWindow(window)) ? 1 : 0;
}

void Sdl3CSetFullscreen(void* handle, wy_platform_window* window, int fullscreen) {
  Sdl3CState* state = State(handle);
  if (state != nullptr && window != nullptr) {
    state->adapter->set_fullscreen(FromCWindow(window), fullscreen != 0);
  }
}

void Sdl3CResizeWindow(void* handle, wy_platform_window* window, int32_t width, int32_t height) {
  Sdl3CState* state = State(handle);
  if (state != nullptr && window != nullptr) {
    state->adapter->resize_window(FromCWindow(window), width, height);
  }
}

int Sdl3CCreateSurface(void* handle, wy_platform_window* window, wy_native_surface* out) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || window == nullptr || out == nullptr) {
    return 1;
  }
  PlatformSurface surface;
  if (!state->adapter->window_surface(FromCWindow(window), &surface)) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->window = surface.window;
  out->display = surface.display;
  out->width = surface.width;
  out->height = surface.height;
  out->scale = surface.scale;
  out->present_mode = surface.present_mode;
  return 0;
}

void Sdl3CDestroySurface(void* handle, wy_platform_window* window) {
  Sdl3CState* state = State(handle);
  if (state != nullptr && window != nullptr) {
    state->adapter->destroy_surface(FromCWindow(window));
  }
}

uint32_t Sdl3CWindowCount(void* handle) {
  Sdl3CState* state = State(handle);
  return state != nullptr ? state->adapter->window_count() : 0;
}

wy_platform_window* Sdl3CWindowAt(void* handle, uint32_t index) {
  Sdl3CState* state = State(handle);
  return state != nullptr ? ToCWindow(state->adapter->window_at(index)) : nullptr;
}

uint32_t Sdl3CDisplayCount(void* handle) {
  Sdl3CState* state = State(handle);
  return state != nullptr ? state->adapter->display_count() : 0;
}

int Sdl3CFillDisplayInfo(const PlatformDisplayInfo& native, wy_platform_display_info* out) {
  if (out == nullptr) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->display = static_cast<wy_platform_display*>(native.display);
  out->bounds.x = native.bounds.x;
  out->bounds.y = native.bounds.y;
  out->bounds.w = native.bounds.width;
  out->bounds.h = native.bounds.height;
  out->work_area.x = native.work_area.x;
  out->work_area.y = native.work_area.y;
  out->work_area.w = native.work_area.width;
  out->work_area.h = native.work_area.height;
  out->scale = native.scale;
  out->primary = native.primary ? 1 : 0;
  return 0;
}

int Sdl3CDisplayInfo(void* handle, uint32_t index, wy_platform_display_info* out) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || out == nullptr) {
    return 1;
  }
  PlatformDisplayInfo native;
  if (!state->adapter->display_info(index, &native)) {
    return 1;
  }
  return Sdl3CFillDisplayInfo(native, out);
}

int Sdl3CWindowDisplay(void* handle, wy_platform_window* window, wy_platform_display_info* out) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || window == nullptr || out == nullptr) {
    return 1;
  }
  PlatformDisplayInfo native;
  if (!state->adapter->window_display(FromCWindow(window), &native)) {
    return 1;
  }
  return Sdl3CFillDisplayInfo(native, out);
}

int Sdl3CWindowDpi(void* handle, wy_platform_window* window, wy_platform_dpi* out) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || window == nullptr || out == nullptr) {
    return 1;
  }
  PlatformDpi native;
  if (!state->adapter->window_dpi(FromCWindow(window), &native)) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->scale = native.scale;
  out->pixel_width = native.pixel_width;
  out->pixel_height = native.pixel_height;
  out->logical_width = native.logical_width;
  out->logical_height = native.logical_height;
  return 0;
}

int Sdl3CPollEvent(void* handle, wy_platform_window* window, wy_platform_event* out) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || out == nullptr) {
    return 0;
  }
  PlatformEvent native;
  if (!state->adapter->poll_event(FromCWindow(window), &native)) {
    return 0;
  }
  out->struct_size = sizeof(*out);
  out->type = ToPlatformEventType(native.type);
  out->x = native.x;
  out->y = native.y;
  out->dx = native.dx;
  out->dy = native.dy;
  out->button = native.button;
  out->key = native.key;
  out->modifiers = native.modifiers;
  out->window_width = native.window_width;
  out->window_height = native.window_height;
  out->timestamp = static_cast<double>(native.timestamp_ns) / 1000000000.0;
  out->selection_start = native.selection_start;
  out->selection_end = native.selection_end;
  out->candidate_count = native.candidate_count;
  out->selected_candidate = native.selected_candidate;
  out->text = native.text.empty() ? nullptr : native.text.c_str();
  out->text_len = static_cast<uint32_t>(native.text.size());
  std::vector<const char*> candidate_ptrs;
  candidate_ptrs.reserve(native.candidates.size());
  for (const std::string& candidate : native.candidates) {
    candidate_ptrs.push_back(candidate.c_str());
  }
  out->candidates = candidate_ptrs.empty() ? nullptr : candidate_ptrs.data();
  std::vector<const char*> path_ptrs;
  path_ptrs.reserve(native.paths.size());
  for (const std::string& path : native.paths) {
    path_ptrs.push_back(path.c_str());
  }
  out->paths = path_ptrs.empty() ? nullptr : path_ptrs.data();
  out->path_count = static_cast<int32_t>(path_ptrs.size());
  out->scale = native.scale > 0.0f ? native.scale : 1.0f;
  out->pointer_type = static_cast<int32_t>(native.pointer_type);
  out->pointer_id = native.pointer_id;
  out->pressure = native.pressure;
  out->gesture = static_cast<int32_t>(native.gesture);
  out->gesture_scale = native.gesture_scale;
  out->repeat = native.repeat ? 1 : 0;
  return 1;
}

int Sdl3CStartTextInput(void* handle, wy_platform_window* window, int32_t input_scope,
                        uint32_t flags) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || window == nullptr) {
    return 0;
  }
  const bool secure = (flags & WY_PLATFORM_IME_FLAG_SECURE) != 0;
  return state->adapter->start_text_input(FromCWindow(window), input_scope, secure) ? 1 : 0;
}

void Sdl3CStopTextInput(void* handle, wy_platform_window* window) {
  Sdl3CState* state = State(handle);
  if (state != nullptr && window != nullptr) {
    state->adapter->stop_text_input(FromCWindow(window));
  }
}

int Sdl3CTextInputActive(void* handle, wy_platform_window* window) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || window == nullptr) {
    return 0;
  }
  return state->adapter->text_input_active(FromCWindow(window)) ? 1 : 0;
}

int Sdl3CSetTextInputArea(void* handle, wy_platform_window* window, const wy_rect* area,
                          int32_t cursor) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || window == nullptr || area == nullptr) {
    return 0;
  }
  PlatformImeRect rect;
  rect.x = area->x;
  rect.y = area->y;
  rect.width = area->w;
  rect.height = area->h;
  return state->adapter->set_text_input_area(FromCWindow(window), rect, cursor) ? 1 : 0;
}

int Sdl3CPresentSoftware(void* handle, wy_platform_window* window, const uint8_t* pixels,
                         int32_t width, int32_t height, int32_t stride) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || window == nullptr || pixels == nullptr) {
    return 0;
  }
  return state->adapter->present_software(FromCWindow(window), pixels, width, height, stride) ? 1
                                                                                              : 0;
}

int Sdl3CQueryPresentMode(void* handle, wy_platform_window* window, int32_t present_mode) {
  Sdl3CState* state = State(handle);
  if (state == nullptr) {
    return 0;
  }
  return state->adapter->present_mode_supported(FromCWindow(window), present_mode) ? 1 : 0;
}

int Sdl3CSetCursor(void* handle, wy_platform_window* window, int32_t shape) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || window == nullptr) {
    return 0;
  }
  return state->adapter->set_cursor(FromCWindow(window), shape) ? 1 : 0;
}

int Sdl3CSetPointerCapture(void* handle, wy_platform_window* window, int capture) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || window == nullptr) {
    return 0;
  }
  return state->adapter->set_pointer_capture(FromCWindow(window), capture != 0) ? 1 : 0;
}

int Sdl3CClipboardReadText(void* handle, const char** out_utf8, uint32_t* out_len) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || out_utf8 == nullptr || out_len == nullptr) {
    return 0;
  }
  std::string text;
  if (state->adapter->clipboard_read_text(&text) != WY_OK) {
    return 0;
  }
  state->clipboard_cache = std::move(text);
  *out_utf8 = state->clipboard_cache.c_str();
  *out_len = static_cast<uint32_t>(state->clipboard_cache.size());
  return 1;
}

int Sdl3CClipboardWriteText(void* handle, const char* utf8, uint32_t len) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || (utf8 == nullptr && len != 0)) {
    return 0;
  }
  return state->adapter->clipboard_write_text(std::string_view(utf8 != nullptr ? utf8 : "", len)) ==
                 WY_OK
             ? 1
             : 0;
}

uint64_t Sdl3CFileDialog(void* handle, wy_platform_window* window,
                         const wy_platform_file_dialog_desc* desc, int save) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || window == nullptr || desc == nullptr) {
    return 0;
  }
  PlatformFileDialogDesc native;
  native.title = desc->title != nullptr ? desc->title : "";
  native.default_location = desc->default_location != nullptr ? desc->default_location : "";
  native.allow_multiple = desc->allow_multiple != 0;
  if (desc->filters != nullptr) {
    native.filters.resize(desc->filter_count);
    for (uint32_t index = 0; index < desc->filter_count; ++index) {
      native.filters[index].name =
          desc->filters[index].name != nullptr ? desc->filters[index].name : "";
      native.filters[index].pattern =
          desc->filters[index].pattern != nullptr ? desc->filters[index].pattern : "";
    }
  }
  return state->adapter->open_file_dialog(FromCWindow(window), native, save != 0);
}

uint64_t Sdl3COpenFileDialog(void* handle, wy_platform_window* window,
                             const wy_platform_file_dialog_desc* desc) {
  return Sdl3CFileDialog(handle, window, desc, 0);
}

uint64_t Sdl3CSaveFileDialog(void* handle, wy_platform_window* window,
                             const wy_platform_file_dialog_desc* desc) {
  return Sdl3CFileDialog(handle, window, desc, 1);
}

int Sdl3CPollFileDialog(void* handle, wy_platform_file_dialog_result* out) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || out == nullptr) {
    return 0;
  }
  PlatformFileDialogResult native;
  if (!state->adapter->poll_file_dialog(&native)) {
    return 0;
  }
  state->dialog_paths = std::move(native.paths);
  state->dialog_path_ptrs.clear();
  state->dialog_path_ptrs.reserve(state->dialog_paths.size());
  for (const std::string& path : state->dialog_paths) {
    state->dialog_path_ptrs.push_back(path.c_str());
  }
  out->struct_size = sizeof(*out);
  out->request_id = native.request_id;
  out->status = static_cast<int32_t>(native.status);
  out->canceled = native.canceled ? 1 : 0;
  out->paths = state->dialog_path_ptrs.empty() ? nullptr : state->dialog_path_ptrs.data();
  out->path_count = static_cast<uint32_t>(state->dialog_path_ptrs.size());
  return 1;
}

int Sdl3CGetSystemTheme(void* handle, wy_system_theme* out) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || out == nullptr) {
    return 0;
  }
  PlatformSystemTheme native;
  if (!state->adapter->system_theme(&native)) {
    return 0;
  }
  out->struct_size = sizeof(*out);
  out->color_scheme = native.color_scheme;
  out->flags = native.flags;
  out->accent = native.accent;
  out->background = native.background;
  out->surface = native.surface;
  out->text = native.text;
  return 1;
}

int Sdl3CGetFallbackFonts(void* handle, wy_platform_font_discovery* out) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || out == nullptr) {
    return 0;
  }
  const PlatformFontDiscovery native = state->adapter->discover_fonts();
  state->font_paths = native.fallback_paths;
  state->font_path_ptrs.clear();
  state->font_path_ptrs.reserve(state->font_paths.size());
  for (const std::string& path : state->font_paths) {
    state->font_path_ptrs.push_back(path.c_str());
  }
  out->struct_size = sizeof(*out);
  out->paths = state->font_path_ptrs.empty() ? nullptr : state->font_path_ptrs.data();
  out->path_count = static_cast<uint32_t>(state->font_path_ptrs.size());
  return 1;
}

int Sdl3CWindowBackdropCapabilities(void* handle, wy_platform_window* window, uint32_t* out_flags) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || out_flags == nullptr) {
    return 0;
  }
  uint32_t flags = 0;
  if (!state->adapter->window_backdrop_capabilities(FromCWindow(window), &flags)) {
    return 0;
  }
  *out_flags = flags;
  return 1;
}

int Sdl3CSetWindowBackdrop(void* handle, wy_platform_window* window,
                           const wy_window_backdrop_desc* desc, uint32_t* out_active_flags) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || window == nullptr || desc == nullptr || out_active_flags == nullptr) {
    return 0;
  }
  uint32_t active = 0;
  if (!state->adapter->set_window_backdrop(FromCWindow(window), *desc, &active)) {
    return 0;
  }
  *out_active_flags = active;
  return 1;
}

int Sdl3CShowMessageDialog(void* handle, wy_platform_window* window,
                           const wy_platform_message_dialog_desc* desc, int32_t* out_button) {
  Sdl3CState* state = State(handle);
  if (state == nullptr || window == nullptr || desc == nullptr || out_button == nullptr) {
    return 0;
  }
  PlatformMessageDialogDesc native;
  native.title = desc->title != nullptr ? desc->title : "";
  native.message = desc->message != nullptr ? desc->message : "";
  native.default_button = desc->default_button;
  native.cancel_button = desc->cancel_button;
  native.flags = desc->flags;
  if (desc->buttons != nullptr) {
    native.buttons.reserve(desc->button_count);
    for (uint32_t index = 0; index < desc->button_count; ++index) {
      native.buttons.emplace_back(desc->buttons[index] != nullptr ? desc->buttons[index] : "");
    }
  }
  return state->adapter->show_message_dialog(FromCWindow(window), native, out_button) == WY_OK ? 1
                                                                                               : 0;
}

}  // extern "C"

}  // namespace

const wy_platform_adapter& BuiltinSdl3CPlatformAdapter() {
  static const wy_platform_adapter adapter = [] {
    wy_platform_adapter value = {};
    value.struct_size = sizeof(value);
    value.abi_version = WY_VERSION_PACKED;
    value.id = "sdl3-c";
    uint32_t capabilities =
        WY_PLATFORM_CAPABILITY_WINDOW | WY_PLATFORM_CAPABILITY_WINDOW_ENUMERATION |
        WY_PLATFORM_CAPABILITY_SURFACE | WY_PLATFORM_CAPABILITY_DISPLAY |
        WY_PLATFORM_CAPABILITY_IME | WY_PLATFORM_CAPABILITY_EVENTS |
        WY_PLATFORM_CAPABILITY_SOFTWARE_PRESENT | WY_PLATFORM_CAPABILITY_CURSOR |
        WY_PLATFORM_CAPABILITY_POINTER_CAPTURE | WY_PLATFORM_CAPABILITY_TOUCH |
        WY_PLATFORM_CAPABILITY_STYLUS | WY_PLATFORM_CAPABILITY_GESTURES |
        WY_PLATFORM_CAPABILITY_PRESSURE | WY_PLATFORM_CAPABILITY_MULTI_POINTER |
        WY_PLATFORM_CAPABILITY_CLIPBOARD | WY_PLATFORM_CAPABILITY_DRAG_DROP |
        WY_PLATFORM_CAPABILITY_FILE_DIALOG | WY_PLATFORM_CAPABILITY_MESSAGE_DIALOG |
        WY_PLATFORM_CAPABILITY_SYSTEM_THEME | WY_PLATFORM_CAPABILITY_FONT_DISCOVERY |
        WY_PLATFORM_CAPABILITY_PRESENT_MODE | WY_PLATFORM_CAPABILITY_WINDOW_BACKDROP;
#if defined(__ANDROID__)
    // The Android host has no desktop cursor/drag-drop route; touch, pen,
    // pressure, multi-pointer, gestures and SDL dialog/clipboard/theme routes
    // are exposed through the same adapter.
    capabilities &= ~(WY_PLATFORM_CAPABILITY_CURSOR | WY_PLATFORM_CAPABILITY_POINTER_CAPTURE |
                      WY_PLATFORM_CAPABILITY_DRAG_DROP);
    capabilities |= WY_PLATFORM_CAPABILITY_PIXEL_COORDINATES;
#elif defined(_WIN32)
    // The SDL3 Windows backend reports window and pointer coordinates in
    // physical pixels; the core pre-scales high-DPI window sizes.
    capabilities |= WY_PLATFORM_CAPABILITY_PIXEL_COORDINATES;
#endif
    value.capabilities = capabilities;
    value.create = &Sdl3CCreate;
    value.destroy = &Sdl3CDestroy;
    value.create_window = &Sdl3CCreateWindow;
    value.destroy_window = &Sdl3CDestroyWindow;
    value.set_window_title = &Sdl3CSetWindowTitle;
    value.show_window = &Sdl3CShowWindow;
    value.minimize_window = &Sdl3CMinimizeWindow;
    value.restore_window = &Sdl3CRestoreWindow;
    value.maximize_window = &Sdl3CMaximizeWindow;
    value.window_minimized = &Sdl3CWindowMinimized;
    value.set_fullscreen = &Sdl3CSetFullscreen;
    value.resize_window = &Sdl3CResizeWindow;
    value.create_surface = &Sdl3CCreateSurface;
    value.destroy_surface = &Sdl3CDestroySurface;
    value.window_count = &Sdl3CWindowCount;
    value.window_at = &Sdl3CWindowAt;
    value.display_count = &Sdl3CDisplayCount;
    value.display_info = &Sdl3CDisplayInfo;
    value.window_display = &Sdl3CWindowDisplay;
    value.window_dpi = &Sdl3CWindowDpi;
    value.poll_event = &Sdl3CPollEvent;
    value.start_text_input = &Sdl3CStartTextInput;
    value.stop_text_input = &Sdl3CStopTextInput;
    value.text_input_active = &Sdl3CTextInputActive;
    value.set_text_input_area = &Sdl3CSetTextInputArea;
    value.present_software = &Sdl3CPresentSoftware;
    value.query_present_mode = &Sdl3CQueryPresentMode;
    value.set_cursor = &Sdl3CSetCursor;
    value.set_pointer_capture = &Sdl3CSetPointerCapture;
    value.clipboard_read_text = &Sdl3CClipboardReadText;
    value.clipboard_write_text = &Sdl3CClipboardWriteText;
    value.open_file_dialog = &Sdl3COpenFileDialog;
    value.save_file_dialog = &Sdl3CSaveFileDialog;
    value.poll_file_dialog = &Sdl3CPollFileDialog;
    value.show_message_dialog = &Sdl3CShowMessageDialog;
    value.get_system_theme = &Sdl3CGetSystemTheme;
    value.get_fallback_fonts = &Sdl3CGetFallbackFonts;
    value.window_backdrop_capabilities = &Sdl3CWindowBackdropCapabilities;
    value.set_window_backdrop = &Sdl3CSetWindowBackdrop;
    return value;
  }();
  return adapter;
}

}  // namespace wenyi
