// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "adapters/c_platform_adapter.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "adapters/platform_adapter.h"

namespace wenyi {
namespace {

PlatformEventType TranslateEventType(int32_t type) {
  switch (type) {
    case WY_PLATFORM_EVENT_QUIT:
      return PlatformEventType::kQuit;
    case WY_PLATFORM_EVENT_WINDOW_RESIZED:
      return PlatformEventType::kWindowResized;
    case WY_PLATFORM_EVENT_WINDOW_MINIMIZED:
      return PlatformEventType::kWindowMinimized;
    case WY_PLATFORM_EVENT_WINDOW_RESTORED:
      return PlatformEventType::kWindowRestored;
    case WY_PLATFORM_EVENT_WINDOW_MAXIMIZED:
      return PlatformEventType::kWindowMaximized;
    case WY_PLATFORM_EVENT_WINDOW_EXPOSED:
      return PlatformEventType::kWindowExposed;
    case WY_PLATFORM_EVENT_WINDOW_FOCUS_GAINED:
      return PlatformEventType::kWindowFocusGained;
    case WY_PLATFORM_EVENT_WINDOW_FOCUS_LOST:
      return PlatformEventType::kWindowFocusLost;
    case WY_PLATFORM_EVENT_WINDOW_CLOSE_REQUESTED:
      return PlatformEventType::kWindowCloseRequested;
    case WY_PLATFORM_EVENT_KEY_DOWN:
      return PlatformEventType::kKeyDown;
    case WY_PLATFORM_EVENT_KEY_UP:
      return PlatformEventType::kKeyUp;
    case WY_PLATFORM_EVENT_TEXT_INPUT:
      return PlatformEventType::kTextInput;
    case WY_PLATFORM_EVENT_TEXT_EDITING:
      return PlatformEventType::kTextEditing;
    case WY_PLATFORM_EVENT_TEXT_CANDIDATES:
      return PlatformEventType::kImeCandidates;
    case WY_PLATFORM_EVENT_POINTER_MOVE:
      return PlatformEventType::kPointerMove;
    case WY_PLATFORM_EVENT_POINTER_DOWN:
      return PlatformEventType::kPointerDown;
    case WY_PLATFORM_EVENT_POINTER_UP:
      return PlatformEventType::kPointerUp;
    case WY_PLATFORM_EVENT_POINTER_WHEEL:
      return PlatformEventType::kPointerWheel;
    case WY_PLATFORM_EVENT_DPI_CHANGED:
      return PlatformEventType::kDpiChanged;
    case WY_PLATFORM_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
      return PlatformEventType::kWindowPixelSizeChanged;
    case WY_PLATFORM_EVENT_POINTER_ENTER:
      return PlatformEventType::kPointerEnter;
    case WY_PLATFORM_EVENT_POINTER_LEAVE:
      return PlatformEventType::kPointerLeave;
    case WY_PLATFORM_EVENT_POINTER_CANCEL:
      return PlatformEventType::kPointerCancel;
    case WY_PLATFORM_EVENT_GESTURE:
      return PlatformEventType::kGesture;
    case WY_PLATFORM_EVENT_DROP_FILE:
      return PlatformEventType::kDropFile;
    case WY_PLATFORM_EVENT_DROP_TEXT:
      return PlatformEventType::kDropText;
    case WY_PLATFORM_EVENT_DRAG_ENTER:
      return PlatformEventType::kDragEnter;
    case WY_PLATFORM_EVENT_DRAG_OVER:
      return PlatformEventType::kDragOver;
    case WY_PLATFORM_EVENT_DRAG_LEAVE:
      return PlatformEventType::kDragLeave;
    case WY_PLATFORM_EVENT_SYSTEM_THEME_CHANGED:
      return PlatformEventType::kSystemThemeChanged;
    default:
      return PlatformEventType::kUnknown;
  }
}

wy_platform_window* ToCWindow(void* window) { return static_cast<wy_platform_window*>(window); }

void* FromCWindow(wy_platform_window* window) { return static_cast<void*>(window); }

size_t BoundedStringLength(const char* value, size_t limit) {
  if (value == nullptr) {
    return 0;
  }
  const void* end = std::memchr(value, '\0', limit + 1);
  if (end == nullptr) {
    return limit + 1;
  }
  return static_cast<size_t>(static_cast<const char*>(end) - value);
}

PlatformRect FromRect(const wy_rect& rect) { return PlatformRect{rect.x, rect.y, rect.w, rect.h}; }

class CPlatformAdapter final : public PlatformAdapter {
 public:
  explicit CPlatformAdapter(const wy_platform_adapter& adapter)
      : adapter_(adapter), id_(adapter.id != nullptr ? adapter.id : "") {}

  ~CPlatformAdapter() override { shutdown(); }

  const char* id() const override { return id_.c_str(); }
  PlatformKind kind() const override { return PlatformKind::kNone; }
  bool available() const override { return true; }

  bool window_coordinates_are_pixels() const override {
    return (adapter_.capabilities & WY_PLATFORM_CAPABILITY_PIXEL_COORDINATES) != 0;
  }

  bool initialize() override {
    if (initialized_) {
      return true;
    }
    if (adapter_.create != nullptr) {
      wy_platform_config config = {};
      config.struct_size = sizeof(config);
      handle_ = adapter_.create(&config);
      if (handle_ == nullptr) {
        return false;
      }
    }
    initialized_ = true;
    return true;
  }

  void shutdown() override {
    if (!initialized_) {
      return;
    }
    if (handle_ != nullptr && adapter_.destroy_surface != nullptr) {
      for (const auto& surface : surface_windows_) {
        adapter_.destroy_surface(handle_, surface.second);
      }
    }
    surface_windows_.clear();
    if (handle_ != nullptr && adapter_.destroy_window != nullptr) {
      for (wy_platform_window* window : windows_) {
        adapter_.destroy_window(handle_, window);
      }
    }
    windows_.clear();
    if (handle_ != nullptr && adapter_.destroy != nullptr) {
      adapter_.destroy(handle_);
    }
    handle_ = nullptr;
    initialized_ = false;
  }

  void* create_window(const PlatformWindowDesc& desc) override {
    if (!initialized_ || adapter_.create_window == nullptr) {
      return nullptr;
    }
    wy_platform_window_desc native = {};
    native.struct_size = sizeof(native);
    native.title = desc.title;
    native.width = desc.width;
    native.height = desc.height;
    native.resizable = desc.resizable ? 1 : 0;
    native.high_dpi = desc.high_dpi ? 1 : 0;
    native.hidden = desc.hidden ? 1 : 0;
    native.fullscreen = desc.fullscreen ? 1 : 0;
    native.present_mode = desc.present_mode;
    native.x = desc.x;
    native.y = desc.y;
    native.positioned = desc.positioned ? 1 : 0;
    native.custom_chrome = desc.custom_chrome ? 1 : 0;
    native.parent = desc.parent == nullptr ? nullptr : ToCWindow(desc.parent);
    native.modal = desc.modal ? 1 : 0;
    wy_platform_window* window = nullptr;
    if (adapter_.create_window(handle_, &native, &window) != 0 || window == nullptr) {
      return nullptr;
    }
    windows_.push_back(window);
    return FromCWindow(window);
  }

  void destroy_window(void* window) override {
    if (!initialized_ || window == nullptr || adapter_.destroy_window == nullptr) {
      return;
    }
    wy_platform_window* native = ToCWindow(window);
    for (auto it = surface_windows_.begin(); it != surface_windows_.end();) {
      if (it->second == native) {
        if (adapter_.destroy_surface != nullptr) {
          adapter_.destroy_surface(handle_, native);
        }
        it = surface_windows_.erase(it);
      } else {
        ++it;
      }
    }
    for (auto it = windows_.begin(); it != windows_.end(); ++it) {
      if (*it == native) {
        windows_.erase(it);
        break;
      }
    }
    adapter_.destroy_window(handle_, native);
  }

  void set_window_title(void* window, const char* title) override {
    if (!initialized_ || window == nullptr || adapter_.set_window_title == nullptr) {
      return;
    }
    adapter_.set_window_title(handle_, ToCWindow(window), title);
  }

  void show_window(void* window, bool show) override {
    if (!initialized_ || window == nullptr || adapter_.show_window == nullptr) {
      return;
    }
    adapter_.show_window(handle_, ToCWindow(window), show ? 1 : 0);
  }

  void maximize_window(void* window) override {
    if (!initialized_ || window == nullptr || adapter_.maximize_window == nullptr) {
      return;
    }
    adapter_.maximize_window(handle_, ToCWindow(window));
  }

  void set_fullscreen(void* window, bool fullscreen) override {
    if (!initialized_ || window == nullptr || adapter_.set_fullscreen == nullptr) {
      return;
    }
    adapter_.set_fullscreen(handle_, ToCWindow(window), fullscreen ? 1 : 0);
  }

  bool resize_window(void* window, int32_t width, int32_t height) override {
    if (!initialized_ || window == nullptr || adapter_.resize_window == nullptr || width <= 0 ||
        height <= 0) {
      return false;
    }
    adapter_.resize_window(handle_, ToCWindow(window), width, height);
    return true;
  }

  bool window_surface(void* window, PlatformSurface* out) override {
    if (out == nullptr || !initialized_ || window == nullptr ||
        adapter_.create_surface == nullptr) {
      return false;
    }
    wy_native_surface native = {};
    native.struct_size = sizeof(native);
    if (adapter_.create_surface(handle_, ToCWindow(window), &native) != 0 ||
        native.window == nullptr || native.width <= 0 || native.height <= 0) {
      return false;
    }
    out->window = native.window;
    out->display = native.display;
    out->width = native.width;
    out->height = native.height;
    out->scale = native.scale > 0.0f ? native.scale : 1.0f;
    out->present_mode = native.present_mode;
    surface_windows_.insert_or_assign(native.window, ToCWindow(window));
    return true;
  }

  void destroy_surface(void* native_window) override {
    if (!initialized_ || native_window == nullptr || adapter_.destroy_surface == nullptr) {
      return;
    }
    auto it = surface_windows_.find(native_window);
    if (it == surface_windows_.end()) {
      return;
    }
    adapter_.destroy_surface(handle_, it->second);
    surface_windows_.erase(it);
  }

  bool window_dpi(void* window, PlatformDpi* out) override {
    if (out == nullptr || !initialized_ || window == nullptr || adapter_.window_dpi == nullptr) {
      return false;
    }
    wy_platform_dpi dpi = {};
    dpi.struct_size = sizeof(dpi);
    if (adapter_.window_dpi(handle_, ToCWindow(window), &dpi) != 0 || !(dpi.scale > 0.0f) ||
        dpi.pixel_width <= 0 || dpi.pixel_height <= 0) {
      return false;
    }
    out->scale = dpi.scale;
    out->pixel_width = dpi.pixel_width;
    out->pixel_height = dpi.pixel_height;
    out->logical_width = dpi.logical_width > 0 ? dpi.logical_width : dpi.pixel_width;
    out->logical_height = dpi.logical_height > 0 ? dpi.logical_height : dpi.pixel_height;
    return true;
  }

  bool window_minimized(void* window) override {
    if (!initialized_ || window == nullptr || adapter_.window_minimized == nullptr) {
      return false;
    }
    return adapter_.window_minimized(handle_, ToCWindow(window)) != 0;
  }

  void minimize_window(void* window) override {
    if (!initialized_ || window == nullptr || adapter_.minimize_window == nullptr) {
      return;
    }
    adapter_.minimize_window(handle_, ToCWindow(window));
  }

  void restore_window(void* window) override {
    if (!initialized_ || window == nullptr || adapter_.restore_window == nullptr) {
      return;
    }
    adapter_.restore_window(handle_, ToCWindow(window));
  }

  bool window_focused(void* window) const override {
    if (!initialized_ || window == nullptr || adapter_.window_focused == nullptr) {
      return false;
    }
    return adapter_.window_focused(handle_, ToCWindow(window)) != 0;
  }

  bool focus_window(void* window) override {
    if (!initialized_ || window == nullptr || adapter_.focus_window == nullptr) {
      return false;
    }
    return adapter_.focus_window(handle_, ToCWindow(window)) != 0;
  }

  bool raise_window(void* window) override {
    if (!initialized_ || window == nullptr || adapter_.raise_window == nullptr) {
      return false;
    }
    return adapter_.raise_window(handle_, ToCWindow(window)) != 0;
  }

  bool window_parenting_available() const override {
    return (adapter_.capabilities & WY_PLATFORM_CAPABILITY_WINDOW_PARENTING) != 0 &&
           adapter_.set_window_parent != nullptr;
  }

  bool window_modal_available() const override {
    return (adapter_.capabilities & WY_PLATFORM_CAPABILITY_WINDOW_MODAL) != 0 &&
           adapter_.set_window_modal != nullptr;
  }

  bool set_window_parent(void* window, void* parent) override {
    if (!initialized_ || window == nullptr || adapter_.set_window_parent == nullptr) {
      return false;
    }
    return adapter_.set_window_parent(handle_, ToCWindow(window),
                                      parent == nullptr ? nullptr : ToCWindow(parent)) != 0;
  }

  bool set_window_modal(void* window, bool modal) override {
    if (!initialized_ || window == nullptr || adapter_.set_window_modal == nullptr) {
      return false;
    }
    return adapter_.set_window_modal(handle_, ToCWindow(window), modal ? 1 : 0) != 0;
  }

  bool custom_chrome_available() const override {
    return (adapter_.capabilities & WY_PLATFORM_CAPABILITY_CUSTOM_CHROME) != 0 &&
           adapter_.set_custom_chrome != nullptr && adapter_.set_chrome_metrics != nullptr;
  }

  bool set_custom_chrome(void* window, bool enabled) override {
    if (!initialized_ || window == nullptr || adapter_.set_custom_chrome == nullptr) {
      return false;
    }
    return adapter_.set_custom_chrome(handle_, ToCWindow(window), enabled ? 1 : 0) != 0;
  }

  bool set_chrome_metrics(void* window, const wy_window_chrome_metrics& metrics) override {
    if (!initialized_ || window == nullptr || adapter_.set_chrome_metrics == nullptr) {
      return false;
    }
    return adapter_.set_chrome_metrics(handle_, ToCWindow(window), &metrics) != 0;
  }

  bool begin_window_drag(void* window) override {
    if (!initialized_ || window == nullptr || adapter_.begin_window_drag == nullptr) {
      return false;
    }
    return adapter_.begin_window_drag(handle_, ToCWindow(window)) != 0;
  }

  bool show_system_menu(void* window, int32_t x, int32_t y) override {
    if (!initialized_ || window == nullptr || adapter_.show_system_menu == nullptr) {
      return false;
    }
    return adapter_.show_system_menu(handle_, ToCWindow(window), x, y) != 0;
  }

  bool window_backdrop_capabilities(void* window, uint32_t* out_flags) override {
    if (out_flags == nullptr ||
        (adapter_.capabilities & WY_PLATFORM_CAPABILITY_WINDOW_BACKDROP) == 0 ||
        adapter_.window_backdrop_capabilities == nullptr) {
      return false;
    }
    if (!initialized_ && !initialize()) {
      return false;
    }
    uint32_t flags = 0;
    if (adapter_.window_backdrop_capabilities(
            handle_, window == nullptr ? nullptr : ToCWindow(window), &flags) == 0) {
      return false;
    }
    *out_flags = flags & (WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT |
                          WY_WINDOW_BACKDROP_NOISE | WY_WINDOW_BACKDROP_DESATURATE);
    return true;
  }

  bool set_window_backdrop(void* window, const wy_window_backdrop_desc& desc,
                           uint32_t* out_active_flags) override {
    if (window == nullptr || out_active_flags == nullptr ||
        (adapter_.capabilities & WY_PLATFORM_CAPABILITY_WINDOW_BACKDROP) == 0 ||
        adapter_.set_window_backdrop == nullptr || !initialized_) {
      return false;
    }
    wy_window_backdrop_desc native = desc;
    native.struct_size = sizeof(native);
    uint32_t active = 0;
    if (adapter_.set_window_backdrop(handle_, ToCWindow(window), &native, &active) == 0) {
      return false;
    }
    *out_active_flags = active & (WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT |
                                  WY_WINDOW_BACKDROP_NOISE | WY_WINDOW_BACKDROP_DESATURATE);
    return true;
  }

  uint32_t window_count() const override {
    if (!initialized_ || adapter_.window_count == nullptr) {
      return 0;
    }
    return adapter_.window_count(handle_);
  }

  void* window_at(uint32_t index) const override {
    if (!initialized_ || adapter_.window_at == nullptr) {
      return nullptr;
    }
    return FromCWindow(adapter_.window_at(handle_, index));
  }

  uint32_t display_count() const override {
    if (!initialized_ || adapter_.display_count == nullptr) {
      return 0;
    }
    return adapter_.display_count(handle_);
  }

  bool display_info(uint32_t index, PlatformDisplayInfo* out) const override {
    if (out == nullptr || !initialized_ || adapter_.display_info == nullptr) {
      return false;
    }
    wy_platform_display_info info = {};
    info.struct_size = sizeof(info);
    if (adapter_.display_info(handle_, index, &info) != 0) {
      return false;
    }
    out->display = info.display;
    out->bounds = FromRect(info.bounds);
    out->work_area = FromRect(info.work_area);
    out->scale = info.scale > 0.0f ? info.scale : 1.0f;
    out->primary = info.primary != 0;
    return true;
  }

  bool window_display(void* window, PlatformDisplayInfo* out) const override {
    if (out == nullptr || !initialized_ || window == nullptr ||
        adapter_.window_display == nullptr) {
      return false;
    }
    wy_platform_display_info info = {};
    info.struct_size = sizeof(info);
    if (adapter_.window_display(handle_, ToCWindow(window), &info) != 0) {
      return false;
    }
    out->display = info.display;
    out->bounds = FromRect(info.bounds);
    out->work_area = FromRect(info.work_area);
    out->scale = info.scale > 0.0f ? info.scale : 1.0f;
    out->primary = info.primary != 0;
    return true;
  }

  bool poll_event(void* window, PlatformEvent* out) override {
    if (out == nullptr || !initialized_ || adapter_.poll_event == nullptr) {
      return false;
    }
    wy_platform_event event = {};
    event.struct_size = sizeof(event);
    if (adapter_.poll_event(handle_, ToCWindow(window), &event) == 0) {
      return false;
    }
    *out = PlatformEvent{};
    out->type = TranslateEventType(event.type);
    out->timestamp_ns =
        event.timestamp > 0.0 ? static_cast<uint64_t>(event.timestamp * 1000000000.0) : 0;
    out->x = event.x;
    out->y = event.y;
    out->dx = event.dx;
    out->dy = event.dy;
    out->button = event.button;
    out->key = event.key;
    out->modifiers = event.modifiers;
    out->window_width = event.window_width;
    out->window_height = event.window_height;
    out->selection_start = event.selection_start;
    out->selection_end = event.selection_end;
    out->candidate_count = event.candidate_count;
    out->selected_candidate = event.selected_candidate;
    out->scale = event.scale > 0.0f ? event.scale : 1.0f;
    out->pointer_type = static_cast<PlatformPointerType>(event.pointer_type);
    out->pointer_id = event.pointer_id;
    out->pressure = event.pressure;
    out->gesture = static_cast<PlatformGesture>(event.gesture);
    out->gesture_scale = event.gesture_scale > 0.0f ? event.gesture_scale : 1.0f;
    out->repeat = event.repeat != 0;
    if (event.text != nullptr && event.text_len != 0) {
      out->text.assign(event.text, event.text_len);
    }
    if (event.candidates != nullptr && event.candidate_count > 0 &&
        event.candidate_count <= kMaxPlatformImeCandidates) {
      out->candidates.reserve(static_cast<size_t>(event.candidate_count));
      for (int32_t index = 0; index < event.candidate_count; ++index) {
        out->candidates.emplace_back(event.candidates[index] != nullptr ? event.candidates[index]
                                                                        : "");
      }
    }
    if (event.paths != nullptr && event.path_count > 0 &&
        event.path_count <= static_cast<int32_t>(kMaxPlatformDialogPaths)) {
      size_t total = 0;
      out->paths.reserve(static_cast<size_t>(event.path_count));
      for (int32_t index = 0; index < event.path_count; ++index) {
        const char* path = event.paths[index] != nullptr ? event.paths[index] : "";
        const size_t length = BoundedStringLength(path, kMaxPlatformStringBytes);
        if (length > kMaxPlatformStringBytes || total + length > kMaxPlatformStringBytes) {
          out->paths.clear();
          break;
        }
        total += length;
        out->paths.emplace_back(path, length);
      }
    }
    return true;
  }

  bool start_text_input(void* window, int32_t input_scope, bool secure) override {
    if (!initialized_ || window == nullptr || adapter_.start_text_input == nullptr) {
      return false;
    }
    const uint32_t flags = secure ? WY_PLATFORM_IME_FLAG_SECURE : 0;
    return adapter_.start_text_input(handle_, ToCWindow(window), input_scope, flags) != 0;
  }

  void stop_text_input(void* window) override {
    if (!initialized_ || window == nullptr || adapter_.stop_text_input == nullptr) {
      return;
    }
    adapter_.stop_text_input(handle_, ToCWindow(window));
  }

  bool text_input_active(void* window) override {
    if (!initialized_ || window == nullptr || adapter_.text_input_active == nullptr) {
      return false;
    }
    return adapter_.text_input_active(handle_, ToCWindow(window)) != 0;
  }

  bool set_text_input_area(void* window, const PlatformImeRect& rect, int32_t cursor) override {
    if (!initialized_ || window == nullptr || adapter_.set_text_input_area == nullptr) {
      return false;
    }
    wy_rect area = {};
    area.x = rect.x;
    area.y = rect.y;
    area.w = rect.width;
    area.h = rect.height;
    return adapter_.set_text_input_area(handle_, ToCWindow(window), &area, cursor) != 0;
  }

  bool software_present_available() const override {
    return (adapter_.capabilities & WY_PLATFORM_CAPABILITY_SOFTWARE_PRESENT) != 0 &&
           adapter_.present_software != nullptr;
  }

  bool present_mode_supported(void* window, int32_t present_mode) const override {
    if (!initialized_) {
      return false;
    }
    wy_platform_window* native = ToCWindow(window);
    const auto surface = surface_windows_.find(window);
    if (surface != surface_windows_.end()) {
      native = surface->second;
    }
    if ((adapter_.capabilities & WY_PLATFORM_CAPABILITY_PRESENT_MODE) == 0 ||
        adapter_.query_present_mode == nullptr) {
      return present_mode == WY_PRESENT_MODE_DEFAULT || present_mode == WY_PRESENT_MODE_VSYNC;
    }
    return adapter_.query_present_mode(handle_, native, present_mode) != 0;
  }

  bool present_software(void* native_window, const uint8_t* pixels, int32_t width, int32_t height,
                        int32_t stride) override {
    if (!initialized_ || native_window == nullptr || pixels == nullptr ||
        adapter_.present_software == nullptr) {
      return false;
    }
    auto it = surface_windows_.find(native_window);
    if (it == surface_windows_.end()) {
      return false;
    }
    return adapter_.present_software(handle_, it->second, pixels, width, height, stride) != 0;
  }

  bool set_cursor(void* window, int32_t shape) override {
    if (!initialized_ || window == nullptr || adapter_.set_cursor == nullptr ||
        (adapter_.capabilities & WY_PLATFORM_CAPABILITY_CURSOR) == 0) {
      return false;
    }
    return adapter_.set_cursor(handle_, ToCWindow(window), shape) != 0;
  }

  bool set_pointer_capture(void* window, bool capture) override {
    if (!initialized_ || window == nullptr || adapter_.set_pointer_capture == nullptr ||
        (adapter_.capabilities & WY_PLATFORM_CAPABILITY_POINTER_CAPTURE) == 0) {
      return false;
    }
    return adapter_.set_pointer_capture(handle_, ToCWindow(window), capture ? 1 : 0) != 0;
  }

  uint32_t service_capabilities() const override {
    uint32_t caps = 0;
    if ((adapter_.capabilities & WY_PLATFORM_CAPABILITY_CLIPBOARD) != 0) {
      caps |= WY_SERVICE_CAP_CLIPBOARD_TEXT;
    }
    if ((adapter_.capabilities & WY_PLATFORM_CAPABILITY_DRAG_DROP) != 0 &&
        adapter_.poll_event != nullptr) {
      caps |= WY_SERVICE_CAP_DRAG_DROP;
    }
    if ((adapter_.capabilities & WY_PLATFORM_CAPABILITY_FILE_DIALOG) != 0) {
      caps |= WY_SERVICE_CAP_DIALOG_OPEN | WY_SERVICE_CAP_DIALOG_SAVE;
    }
    if ((adapter_.capabilities & WY_PLATFORM_CAPABILITY_MESSAGE_DIALOG) != 0) {
      caps |= WY_SERVICE_CAP_DIALOG_MESSAGE;
    }
    if ((adapter_.capabilities & WY_PLATFORM_CAPABILITY_SYSTEM_THEME) != 0 &&
        adapter_.get_system_theme != nullptr && adapter_.poll_event != nullptr) {
      caps |= WY_SERVICE_CAP_SYSTEM_THEME;
    }
    return caps;
  }

  bool system_theme(PlatformSystemTheme* out) const override {
    if (out == nullptr || !initialized_ || adapter_.get_system_theme == nullptr ||
        (adapter_.capabilities & WY_PLATFORM_CAPABILITY_SYSTEM_THEME) == 0) {
      return false;
    }
    wy_system_theme theme = {};
    theme.struct_size = sizeof(theme);
    if (adapter_.get_system_theme(handle_, &theme) == 0) {
      return false;
    }
    if (theme.color_scheme < WY_COLOR_SCHEME_UNKNOWN || theme.color_scheme > WY_COLOR_SCHEME_DARK) {
      return false;
    }
    out->color_scheme = theme.color_scheme;
    out->flags = theme.flags;
    out->accent = theme.accent;
    out->background = theme.background;
    out->surface = theme.surface;
    out->text = theme.text;
    return true;
  }

  PlatformFontDiscovery discover_fonts() override {
    PlatformFontDiscovery result;
    if (!initialize() || adapter_.get_fallback_fonts == nullptr ||
        (adapter_.capabilities & WY_PLATFORM_CAPABILITY_FONT_DISCOVERY) == 0) {
      return result;
    }
    wy_platform_font_discovery discovery = {};
    discovery.struct_size = sizeof(discovery);
    if (adapter_.get_fallback_fonts(handle_, &discovery) == 0 || discovery.paths == nullptr) {
      return result;
    }
    if (discovery.path_count > kMaxPlatformDialogPaths) {
      return result;
    }
    try {
      result.fallback_paths.reserve(discovery.path_count);
      for (uint32_t index = 0; index < discovery.path_count; ++index) {
        const char* path = discovery.paths[index] != nullptr ? discovery.paths[index] : "";
        const size_t length = BoundedStringLength(path, kMaxPlatformStringBytes);
        if (length > kMaxPlatformStringBytes) {
          result.fallback_paths.clear();
          return result;
        }
        result.fallback_paths.emplace_back(path, length);
      }
    } catch (...) {
      result.fallback_paths.clear();
    }
    return result;
  }

  wy_status clipboard_read_text(std::string* out) override {
    if (out == nullptr) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    if (!initialized_ || adapter_.clipboard_read_text == nullptr ||
        (adapter_.capabilities & WY_PLATFORM_CAPABILITY_CLIPBOARD) == 0) {
      return WY_ERR_UNSUPPORTED;
    }
    const char* text = nullptr;
    uint32_t length = 0;
    if (adapter_.clipboard_read_text(handle_, &text, &length) == 0) {
      return WY_ERR_IO;
    }
    if (text == nullptr) {
      length = 0;
    }
    if (length > kMaxPlatformStringBytes) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    try {
      out->assign(text != nullptr ? text : "", length);
    } catch (...) {
      return WY_ERR_OUT_OF_MEMORY;
    }
    return WY_OK;
  }

  wy_status clipboard_write_text(std::string_view text) override {
    if (!initialized_ || adapter_.clipboard_write_text == nullptr ||
        (adapter_.capabilities & WY_PLATFORM_CAPABILITY_CLIPBOARD) == 0) {
      return WY_ERR_UNSUPPORTED;
    }
    if (text.size() > kMaxPlatformStringBytes) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    return adapter_.clipboard_write_text(handle_, text.data(),
                                         static_cast<uint32_t>(text.size())) != 0
               ? WY_OK
               : WY_ERR_IO;
  }

  uint64_t open_file_dialog(void* window, const PlatformFileDialogDesc& desc, bool save) override {
    if (!initialized_ || window == nullptr ||
        (adapter_.capabilities & WY_PLATFORM_CAPABILITY_FILE_DIALOG) == 0) {
      return 0;
    }
    const wy_platform_open_file_dialog_fn callback =
        save ? adapter_.save_file_dialog : adapter_.open_file_dialog;
    if (callback == nullptr || adapter_.poll_file_dialog == nullptr ||
        desc.filters.size() > kMaxPlatformDialogPaths) {
      return 0;
    }
    std::vector<wy_platform_dialog_filter> filters;
    try {
      filters.resize(desc.filters.size());
      for (size_t index = 0; index < desc.filters.size(); ++index) {
        filters[index].name = desc.filters[index].name.c_str();
        filters[index].pattern = desc.filters[index].pattern.c_str();
      }
    } catch (...) {
      return 0;
    }
    wy_platform_file_dialog_desc native = {};
    native.struct_size = sizeof(native);
    native.title = desc.title.c_str();
    native.default_location = desc.default_location.c_str();
    native.filters = filters.empty() ? nullptr : filters.data();
    native.filter_count = static_cast<uint32_t>(filters.size());
    native.allow_multiple = desc.allow_multiple ? 1 : 0;
    return callback(handle_, ToCWindow(window), &native);
  }

  bool poll_file_dialog(PlatformFileDialogResult* out) override {
    if (out == nullptr || !initialized_ || adapter_.poll_file_dialog == nullptr) {
      return false;
    }
    wy_platform_file_dialog_result native = {};
    native.struct_size = sizeof(native);
    if (adapter_.poll_file_dialog(handle_, &native) == 0) {
      return false;
    }
    *out = PlatformFileDialogResult{};
    out->request_id = native.request_id;
    out->status = static_cast<wy_status>(native.status);
    out->canceled = native.canceled != 0;
    if (native.paths != nullptr && native.path_count > 0 &&
        native.path_count <= kMaxPlatformDialogPaths) {
      try {
        size_t total = 0;
        out->paths.reserve(static_cast<size_t>(native.path_count));
        for (uint32_t index = 0; index < native.path_count; ++index) {
          const char* path = native.paths[index] != nullptr ? native.paths[index] : "";
          const size_t length = BoundedStringLength(path, kMaxPlatformStringBytes);
          if (length > kMaxPlatformStringBytes || total + length > kMaxPlatformStringBytes) {
            out->paths.clear();
            out->status = WY_ERR_INVALID_ARGUMENT;
            break;
          }
          total += length;
          out->paths.emplace_back(path, length);
        }
      } catch (...) {
        out->paths.clear();
        out->status = WY_ERR_OUT_OF_MEMORY;
      }
    }
    return true;
  }

  wy_status show_message_dialog(void* window, const PlatformMessageDialogDesc& desc,
                                int32_t* out_button) override {
    if (!initialized_ || window == nullptr || out_button == nullptr ||
        adapter_.show_message_dialog == nullptr ||
        (adapter_.capabilities & WY_PLATFORM_CAPABILITY_MESSAGE_DIALOG) == 0) {
      return WY_ERR_UNSUPPORTED;
    }
    if (desc.buttons.size() > kMaxPlatformDialogPaths) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    std::vector<const char*> buttons;
    try {
      buttons.reserve(desc.buttons.size());
      for (const std::string& button : desc.buttons) {
        buttons.push_back(button.c_str());
      }
    } catch (...) {
      return WY_ERR_OUT_OF_MEMORY;
    }
    wy_platform_message_dialog_desc native = {};
    native.struct_size = sizeof(native);
    native.title = desc.title.c_str();
    native.message = desc.message.c_str();
    native.buttons = buttons.empty() ? nullptr : buttons.data();
    native.button_count = static_cast<uint32_t>(buttons.size());
    native.default_button = desc.default_button;
    native.cancel_button = desc.cancel_button;
    native.flags = desc.flags;
    int32_t selected = -1;
    if (adapter_.show_message_dialog(handle_, ToCWindow(window), &native, &selected) == 0) {
      return WY_ERR_IO;
    }
    *out_button = selected;
    return WY_OK;
  }

  uint32_t input_capabilities() const override {
    uint32_t caps = 0;
    if ((adapter_.capabilities & WY_PLATFORM_CAPABILITY_EVENTS) != 0) {
      caps |= WY_INPUT_CAP_POINTER;
    }
    if ((adapter_.capabilities & WY_PLATFORM_CAPABILITY_MULTI_POINTER) != 0) {
      caps |= WY_INPUT_CAP_MULTI_POINTER;
    }
    if ((adapter_.capabilities & WY_PLATFORM_CAPABILITY_PRESSURE) != 0) {
      caps |= WY_INPUT_CAP_PRESSURE;
    }
    if ((adapter_.capabilities & WY_PLATFORM_CAPABILITY_TOUCH) != 0) {
      caps |= WY_INPUT_CAP_TOUCH;
    }
    if ((adapter_.capabilities & WY_PLATFORM_CAPABILITY_STYLUS) != 0) {
      caps |= WY_INPUT_CAP_PEN;
    }
    if ((adapter_.capabilities & WY_PLATFORM_CAPABILITY_GESTURES) != 0) {
      caps |= WY_INPUT_CAP_GESTURE;
    }
    if ((adapter_.capabilities & WY_PLATFORM_CAPABILITY_CURSOR) != 0) {
      caps |= WY_INPUT_CAP_CURSOR;
    }
    if ((adapter_.capabilities & WY_PLATFORM_CAPABILITY_POINTER_CAPTURE) != 0) {
      caps |= WY_INPUT_CAP_POINTER_CAPTURE;
    }
    return caps;
  }

 private:
  const wy_platform_adapter& adapter_;
  std::string id_;
  void* handle_ = nullptr;
  bool initialized_ = false;
  std::vector<wy_platform_window*> windows_;
  std::unordered_map<void*, wy_platform_window*> surface_windows_;
};

}  // namespace

std::unique_ptr<PlatformAdapter> CreateCPlatformAdapter(const wy_platform_adapter& adapter) {
  return std::make_unique<CPlatformAdapter>(adapter);
}

}  // namespace wenyi
