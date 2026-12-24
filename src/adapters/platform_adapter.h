// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "wenyi/wenyi.h"

struct wy_context;

namespace wenyi {

// Upper bound for one candidate-list payload copied across an adapter boundary.
constexpr int32_t kMaxPlatformImeCandidates = 256;
// Upper bound for one dialog path list or clipboard string copied across the
// adapter boundary.
constexpr uint32_t kMaxPlatformDialogPaths = 256;
constexpr size_t kMaxPlatformStringBytes = 1u << 20;

// Platform identifiers for diagnostics and registry selection. They are
// internal only; the public C surface selects platforms by opaque adapter ID.
enum class PlatformKind : int32_t {
  kNone = 0,
  kSdl3 = 1,
  kWin32 = 2,
  kWayland = 3,
  kXlib = 4,
  kMetal = 5,
  kAndroid = 6,
};

// Normalized event types. Platform adapters translate their native events into
// this vocabulary so core never includes a window-system header.
enum class PlatformEventType : int32_t {
  kUnknown = 0,
  kQuit,
  kWindowResized,
  kWindowMinimized,
  kWindowRestored,
  kWindowMaximized,
  kWindowExposed,
  kWindowFocusGained,
  kWindowFocusLost,
  kWindowCloseRequested,
  kKeyDown,
  kKeyUp,
  kTextInput,
  kTextEditing,
  kImeCandidates,
  kPointerMove,
  kPointerDown,
  kPointerUp,
  kPointerWheel,
  kDpiChanged,
  kWindowPixelSizeChanged,
  kPointerEnter,
  kPointerLeave,
  kPointerCancel,
  kGesture,
  kDropFile,
  kDropText,
  kDragEnter,
  kDragOver,
  kDragLeave,
  kSystemThemeChanged,
  // Native client-area geometry changed without changing the surface size:
  // safe-area/cutout insets, or the on-screen keyboard became visible/hidden.
  kWindowSafeAreaChanged,
  kScreenKeyboardShown,
  kScreenKeyboardHidden,
};

// Device class for pointer events. Values match the public wy_pointer_type.
enum class PlatformPointerType : int32_t {
  kUnknown = -1,
  kMouse = 0,
  kTouch = 1,
  kPen = 2,
};

// Gesture kinds. Values match the public wy_gesture_kind.
enum class PlatformGesture : int32_t {
  kPinch = 0,
  kPan = 1,
};

struct PlatformEvent {
  PlatformEventType type = PlatformEventType::kUnknown;
  uint64_t timestamp_ns = 0;
  uint64_t window_id = 0;
  float x = 0.0f;
  float y = 0.0f;
  // Pointer motion deltas or wheel scroll deltas in logical pixels. Wheel
  // events use browser semantics: positive dx scrolls right, positive dy
  // scrolls down. Adapters normalize native signs and notches before filling.
  float dx = 0.0f;
  float dy = 0.0f;
  int32_t button = 0;
  int32_t key = 0;
  uint32_t modifiers = 0;
  int32_t window_width = 0;
  int32_t window_height = 0;
  int32_t selection_start = 0;
  int32_t selection_end = 0;
  int32_t candidate_count = 0;
  int32_t selected_candidate = -1;
  float scale = 1.0f;
  PlatformPointerType pointer_type = PlatformPointerType::kUnknown;
  int32_t pointer_id = 0;
  float pressure = 0.0f;
  PlatformGesture gesture = PlatformGesture::kPinch;
  float gesture_scale = 1.0f;
  bool repeat = false;
  std::string text;
  std::vector<std::string> candidates;
  std::vector<std::string> paths;
};

struct PlatformDialogFilter {
  std::string name;
  std::string pattern;
};

struct PlatformFileDialogDesc {
  std::string title;
  std::string default_location;
  std::vector<PlatformDialogFilter> filters;
  bool allow_multiple = false;
};

// Completion reported by a native file dialog. `request_id` is the id returned
// by open_file_dialog/save_file_dialog; status is WY_OK on user completion
// (including cancellation) and an error otherwise.
struct PlatformFileDialogResult {
  uint64_t request_id = 0;
  wy_status status = WY_OK;
  bool canceled = false;
  std::vector<std::string> paths;
};

struct PlatformMessageDialogDesc {
  std::string title;
  std::string message;
  std::vector<std::string> buttons;
  int32_t default_button = 0;
  int32_t cancel_button = 0;
  uint32_t flags = 0;  // WY_MESSAGE_DIALOG_* values
};

// Sizes and positions are in the adapter's window coordinate space. Adapters
// that report window_coordinates_are_pixels() (SDL3 on Windows) receive
// physical pixels; point-based adapters receive logical units.
struct PlatformWindowDesc {
  const char* title = nullptr;
  int32_t width = 0;
  int32_t height = 0;
  bool resizable = true;
  bool high_dpi = false;
  bool hidden = false;
  bool fullscreen = false;
  int32_t present_mode = WY_PRESENT_MODE_DEFAULT;
  int32_t x = 0;
  int32_t y = 0;
  bool positioned = false;
  bool custom_chrome = false;
  void* parent = nullptr;
  bool modal = false;
};

// Native surface description handed to a render backend. `window` and
// `display` stay opaque so the backend boundary sees no platform type.
struct PlatformSurface {
  void* window = nullptr;
  void* display = nullptr;
  int32_t width = 0;
  int32_t height = 0;
  float scale = 1.0f;
  int32_t present_mode = WY_PRESENT_MODE_DEFAULT;
};

struct PlatformDpi {
  float scale = 1.0f;
  int32_t pixel_width = 0;
  int32_t pixel_height = 0;
  int32_t logical_width = 0;
  int32_t logical_height = 0;
};

// Physical desktop rectangle for monitor bounds and work areas.
struct PlatformRect {
  float x = 0.0f;
  float y = 0.0f;
  float width = 0.0f;
  float height = 0.0f;
};

// Client-area insets in physical surface pixels: system/cutout safe area plus
// visible on-screen keyboard. Core converts them to layout units and applies
// them to the scene root's children so the full native surface still paints
// under system chrome.
struct PlatformInsets {
  float left = 0.0f;
  float top = 0.0f;
  float right = 0.0f;
  float bottom = 0.0f;
};

// Monitor description. `display` is an opaque adapter handle. Bounds and work
// area are in physical desktop pixels; scale is logical-to-physical content
// scale for that monitor.
struct PlatformDisplayInfo {
  void* display = nullptr;
  PlatformRect bounds;
  PlatformRect work_area;
  float scale = 1.0f;
  bool primary = false;
};

// Caret/selection rectangle in logical window coordinates, used by the native
// IME candidate window and composition placement. `font_size` is the focused
// text input's logical layout font size mapped into the same window coordinate
// space as `height`; zero or negative asks the adapter to restore its platform
// default (raw/custom input or explicit wy_context_set_ime_area ownership).
struct PlatformImeRect {
  float x = 0.0f;
  float y = 0.0f;
  float width = 0.0f;
  float height = 0.0f;
  float font_size = 0.0f;
};

// System light/dark/high-contrast/reduced-motion snapshot. Values use the
// public app enums/flags; no native OS type escapes the adapter.
struct PlatformSystemTheme {
  int32_t color_scheme = WY_COLOR_SCHEME_UNKNOWN;
  uint32_t flags = 0;  // WY_SYSTEM_THEME_* values
  wy_color accent{};
  wy_color background{};
  wy_color surface{};
  wy_color text{};
};

// Ordered system font candidates. The text provider filters missing files and
// appends these after application-provided `font_dir` entries.
struct PlatformFontDiscovery {
  std::vector<std::string> fallback_paths;
};

// The internal platform contract. It owns window, native surface, event
// polling, IME, DPI and lifecycle; it never owns scene, layout or widget policy.
// Platform-specific types must not leak past this interface.
class PlatformAdapter {
 public:
  PlatformAdapter() = default;
  PlatformAdapter(const PlatformAdapter&) = delete;
  PlatformAdapter& operator=(const PlatformAdapter&) = delete;
  virtual ~PlatformAdapter() = default;

  virtual const char* id() const = 0;
  virtual PlatformKind kind() const = 0;
  virtual bool available() const = 0;

  // True when window sizes, positions, pointer coordinates and IME areas are
  // native physical pixels rather than logical units. SDL3 on Windows reports
  // both window size and pixel size in pixels, so the framework creates the
  // native window at logical * display scale and normalizes event coordinates.
  virtual bool window_coordinates_are_pixels() const { return false; }

  // Lifecycle. Initialization is explicit and reference-counted where the
  // platform supports it; shutdown is idempotent. Selecting an adapter does not
  // start a window system, so headless contexts stay headless.
  virtual bool initialize() = 0;
  virtual void shutdown() = 0;

  // Window and native surface.
  virtual void* create_window(const PlatformWindowDesc& desc) = 0;
  virtual void destroy_window(void* window) = 0;
  virtual void set_window_title(void* window, const char* title) = 0;
  virtual void show_window(void* window, bool show) = 0;
  virtual void maximize_window(void* window) = 0;
  virtual void set_fullscreen(void* window, bool fullscreen) = 0;
  // Requests a new logical client size. Adapters without native resize support
  // return false; the app-level window reports WY_ERR_UNSUPPORTED.
  virtual bool resize_window(void* window, int32_t width, int32_t height) {
    (void)window;
    (void)width;
    (void)height;
    return false;
  }
  // Optional callback invoked on the UI thread when native window geometry
  // changes while an OS modal resize/move loop is active (for example Windows
  // WM_ENTERSIZEMOVE) or synchronously during another window-state change.
  // Core registers a handler after the window is fully constructed and clears
  // it before destruction. Adapters without a live-resize route keep the no-op.
  using PlatformLiveResizeFn = void (*)(void* user);
  virtual void set_live_resize_handler(void* window, PlatformLiveResizeFn handler, void* user) {
    (void)window;
    (void)handler;
    (void)user;
  }
  virtual bool supports_live_resize() const { return false; }
  virtual bool window_surface(void* window, PlatformSurface* out) = 0;
  virtual bool window_dpi(void* window, PlatformDpi* out) = 0;
  // Optional visible-content insets in physical surface pixels (safe area plus
  // on-screen keyboard). Adapters without the route leave the zero default.
  virtual bool window_content_insets(void* window, PlatformInsets* out) {
    (void)window;
    (void)out;
    return false;
  }
  virtual bool window_minimized(void* window) = 0;
  virtual void minimize_window(void* window) = 0;
  virtual void restore_window(void* window) = 0;
  // Releases a native surface previously returned by window_surface(). The
  // default is a no-op for adapters whose window is the surface.
  virtual void destroy_surface(void* native_window) { (void)native_window; }

  // Optional CPU presentation. `native_window` is the opaque surface handle
  // returned by window_surface(); pixels are RGBA8. Adapters that cannot
  // present software pixels leave this false, and core reports unsupported.
  virtual bool software_present_available() const { return false; }
  virtual bool present_software(void* native_window, const uint8_t* pixels, int32_t width,
                                int32_t height, int32_t stride) {
    (void)native_window;
    (void)pixels;
    (void)width;
    (void)height;
    (void)stride;
    return false;
  }
  // Optional damage-aware software present. The default keeps compatibility
  // with adapters that can only replace the whole window surface. Adapters
  // with a retained native window surface can update only the damaged rects.
  virtual bool present_software_rects(void* native_window, const uint8_t* pixels, int32_t width,
                                      int32_t height, int32_t stride, const wy_rect* rects,
                                      uint32_t count) {
    (void)rects;
    (void)count;
    return present_software(native_window, pixels, width, height, stride);
  }
  // Present-mode support for the non-GPU presentation path. `window` is the
  // adapter window handle when known. Adapters without a real mode route support
  // DEFAULT/VSYNC only; VSYNC is the native window-present baseline.
  virtual bool present_mode_supported(void* window, int32_t present_mode) const {
    (void)window;
    return present_mode == WY_PRESENT_MODE_DEFAULT || present_mode == WY_PRESENT_MODE_VSYNC;
  }

  // Adapter-owned window enumeration. The handles are the same opaque values
  // returned by create_window(); the adapter never exposes native types here.
  virtual uint32_t window_count() const = 0;
  virtual void* window_at(uint32_t index) const = 0;

  // Optional custom-chrome routes. A frameless native window with hit-testing
  // must preserve resize edges, drag/snap, the system menu and DWM decoration;
  // adapters without the route must leave custom_chrome_available false so core
  // reports WY_ERR_UNSUPPORTED instead of silently drawing a fake titlebar.
  virtual bool custom_chrome_available() const { return false; }
  virtual bool set_custom_chrome(void* window, bool enabled) {
    (void)window;
    (void)enabled;
    return false;
  }
  virtual bool set_chrome_metrics(void* window, const wy_window_chrome_metrics& metrics) {
    (void)window;
    (void)metrics;
    return false;
  }
  virtual bool begin_window_drag(void* window) {
    (void)window;
    return false;
  }
  virtual bool show_system_menu(void* window, int32_t x, int32_t y) {
    (void)window;
    (void)x;
    (void)y;
    return false;
  }
  virtual bool window_focused(void* window) const {
    (void)window;
    return false;
  }
  virtual bool focus_window(void* window) {
    (void)window;
    return false;
  }
  virtual bool raise_window(void* window) {
    (void)window;
    return false;
  }
  // Optional generic window backdrop routes. Adapters without native support
  // return false; core then uses deterministic opaque fallback colors.
  virtual bool window_backdrop_capabilities(void* window, uint32_t* out_flags) {
    (void)window;
    (void)out_flags;
    return false;
  }
  virtual bool set_window_backdrop(void* window, const wy_window_backdrop_desc& desc,
                                   uint32_t* out_active_flags) {
    (void)window;
    (void)desc;
    (void)out_active_flags;
    return false;
  }
  virtual bool window_parenting_available() const { return false; }
  virtual bool window_modal_available() const { return false; }
  virtual bool set_window_parent(void* window, void* parent) {
    (void)window;
    (void)parent;
    return false;
  }
  virtual bool set_window_modal(void* window, bool modal) {
    (void)window;
    (void)modal;
    return false;
  }

  // Optional cursor and pointer capture routes. `shape` is a wy_cursor_shape
  // value; adapters that cannot change the cursor return false and core reports
  // WY_ERR_UNSUPPORTED for an explicit request.
  virtual bool set_cursor(void* window, int32_t shape) {
    (void)window;
    (void)shape;
    return false;
  }
  virtual bool set_pointer_capture(void* window, bool capture) {
    (void)window;
    (void)capture;
    return false;
  }
  // Bitmask of public WY_INPUT_CAP_* routes implemented by this adapter.
  // Hardware still decides whether events arrive; the bits describe the
  // implemented event/request path.
  virtual uint32_t input_capabilities() const { return 0; }
  // Bitmask of public WY_SERVICE_CAP_* OS service routes implemented by this
  // adapter. Missing routes must make the explicit request unsupported.
  virtual uint32_t service_capabilities() const { return 0; }

  // System theme/contrast/motion detection. Adapters without an OS route leave
  // this false; the app-level query then returns WY_ERR_UNSUPPORTED.
  virtual bool system_theme(PlatformSystemTheme* out) const {
    (void)out;
    return false;
  }
  // Ordered system font fallbacks for the text provider. Empty is valid.
  virtual PlatformFontDiscovery discover_fonts() { return {}; }

  // System clipboard text. The adapter stores/copies UTF-8 bytes. Unsupported
  // adapters return WY_ERR_UNSUPPORTED; native failures return WY_ERR_IO.
  virtual wy_status clipboard_read_text(std::string* out) {
    (void)out;
    return WY_ERR_UNSUPPORTED;
  }
  virtual wy_status clipboard_write_text(std::string_view text) {
    (void)text;
    return WY_ERR_UNSUPPORTED;
  }

  // Native file dialogs. `open_file_dialog`/`save_file_dialog` return a nonzero
  // request id on success; the completion is reported later by
  // poll_file_dialog on the UI thread. Adapters without the routes return 0.
  virtual uint64_t open_file_dialog(void* window, const PlatformFileDialogDesc& desc, bool save) {
    (void)window;
    (void)desc;
    (void)save;
    return 0;
  }
  virtual bool poll_file_dialog(PlatformFileDialogResult* out) {
    (void)out;
    return false;
  }
  // Synchronous native message dialog. Returns WY_ERR_UNSUPPORTED when the
  // adapter has no route.
  virtual wy_status show_message_dialog(void* window, const PlatformMessageDialogDesc& desc,
                                        int32_t* out_button) {
    (void)window;
    (void)desc;
    (void)out_button;
    return WY_ERR_UNSUPPORTED;
  }

  // Monitor enumeration and per-window display/DPI reporting.
  virtual uint32_t display_count() const = 0;
  virtual bool display_info(uint32_t index, PlatformDisplayInfo* out) const = 0;
  virtual bool window_display(void* window, PlatformDisplayInfo* out) const = 0;

  // Internal observability for adapter batch/drain regression tests. Native
  // event-backed adapters report how often they pumped their native queue and
  // how often they ran a periodic fallback theme poll; direct-poll adapters
  // report zero. Values are monotonic and never cross the public C ABI.
  struct EventMetrics {
    uint64_t native_pumps = 0;
    uint64_t theme_refreshes = 0;
    uint64_t periodic_theme_polls = 0;
  };
  virtual EventMetrics event_metrics() const { return {}; }

  // Event polling and input normalization. Returns false when the queue is
  // empty. `window` filters window-scoped events; global events are always
  // reported. Adapters backed by a native queue return already normalized
  // queued events before pumping native state again (queue-first), so draining
  // a burst does not re-pump or re-query platform state per queued event.
  virtual bool poll_event(void* window, PlatformEvent* out) = 0;

  // Blocks the owner thread until a native event for `window` (or any window
  // when window is null) may be available, or timeout_ms expires. Returns true
  // when an event is queued or false on timeout/unsupported. Adapters without
  // a native wakeable wait route use a bounded timeout slice so callers do not
  // busy-spin or sleep for an unbounded caller timeout.
  virtual bool wait_events(void* window, uint32_t timeout_ms) {
    (void)window;
    if (timeout_ms == 0) {
      return false;
    }
    constexpr uint32_t kFallbackWaitSliceMs = 50;
    const uint32_t slice = timeout_ms < kFallbackWaitSliceMs ? timeout_ms : kFallbackWaitSliceMs;
    std::this_thread::sleep_for(std::chrono::milliseconds(slice));
    return false;
  }

  // Thread-safe hint that an adapter-level event wait should return promptly.
  // Adapters backed by a waitable native queue wake their wait (for example by
  // pushing an internal user event); the default is a no-op. Callers must keep
  // the adapter and its context alive while invoking this.
  virtual void wake_events() {}

  // IME preedit/commit/candidate integration. input_scope is a
  // wy_input_scope value; secure suppresses platform candidate payloads while
  // keeping committed text input active.
  virtual bool start_text_input(void* window, int32_t input_scope, bool secure) = 0;
  virtual void stop_text_input(void* window) = 0;
  virtual bool text_input_active(void* window) = 0;
  virtual bool set_text_input_area(void* window, const PlatformImeRect& rect, int32_t cursor) = 0;

  // Opt-in native accessibility bridge. The adapter owns the native provider
  // and receives an opaque core context; it must only touch that context
  // through the public C API or the accessibility snapshot accessors. The
  // bridge handle is per window, so multiple framework windows never share a
  // native provider. Adapters without a native bridge leave this false and the
  // app-level enable request returns WY_ERR_UNSUPPORTED.
  virtual bool a11y_available() const { return false; }
  virtual bool a11y_attach(void* window, ::wy_context* context, void** bridge) {
    (void)window;
    (void)context;
    (void)bridge;
    return false;
  }
  virtual void a11y_detach(void* bridge) { (void)bridge; }
  virtual bool a11y_sync(void* bridge) {
    (void)bridge;
    return false;
  }
  // `node` is a wy_node value. Adapters that do not expose native focus or
  // structure events ignore these calls.
  virtual void a11y_notify_focus(void* bridge, uint64_t node) {
    (void)bridge;
    (void)node;
  }
  virtual void a11y_notify_structure(void* bridge, uint64_t node) {
    (void)bridge;
    (void)node;
  }
};

using PlatformAdapterFactory = std::unique_ptr<PlatformAdapter> (*)();

}  // namespace wenyi
