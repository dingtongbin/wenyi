// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
/*
 * wenyi platform/embedder adapter C ABI.
 *
 * This adapter header is separate from the app ABI in wenyi/wenyi.h but shares
 * the unified wenyi version. Only platform embedders and window-system adapters
 * include this header; applications and language bindings use wenyi/wenyi.h.
 *
 * Adapter callbacks use opaque handles, struct_size, and abi_version. No C++,
 * STL, exception, or native OS type crosses this boundary. A handle is owned by
 * the adapter instance that created it and must not be dereferenced by the
 * core.
 */
#pragma once

#include <stdint.h>

#include "wenyi/wenyi.h"

#ifdef __cplusplus
extern "C" {
#endif

/* wy_platform_adapter.abi_version must equal WY_VERSION_PACKED from wenyi.h. */

/* Capability groups declared by wy_platform_adapter.capabilities. A set bit
 * means every callback in that group is implemented. */
enum {
  /* create/destroy window, title, show/hide, minimize/restore, maximize,
   * fullscreen. */
  WY_PLATFORM_CAPABILITY_WINDOW = 1u << 0,
  /* window_count/window_at. */
  WY_PLATFORM_CAPABILITY_WINDOW_ENUMERATION = 1u << 1,
  /* create_surface/destroy_surface. */
  WY_PLATFORM_CAPABILITY_SURFACE = 1u << 2,
  /* display_count/display_info/window_display/window_dpi: usable bounds, work
   * area and per-monitor scale. */
  WY_PLATFORM_CAPABILITY_DISPLAY = 1u << 3,
  /* start_text_input/stop_text_input/text_input_active/set_text_input_area. */
  WY_PLATFORM_CAPABILITY_IME = 1u << 4,
  /* poll_event. */
  WY_PLATFORM_CAPABILITY_EVENTS = 1u << 5,
  /* present_software: RGBA8 pixels presented through the platform window. */
  WY_PLATFORM_CAPABILITY_SOFTWARE_PRESENT = 1u << 6,
  /* set_cursor. */
  WY_PLATFORM_CAPABILITY_CURSOR = 1u << 7,
  /* set_pointer_capture. */
  WY_PLATFORM_CAPABILITY_POINTER_CAPTURE = 1u << 8,
  /* poll_event reports touch pointer events (WY_PLATFORM_EVENT_POINTER_* with
   * pointer_type == WY_POINTER_TYPE_TOUCH). No extra callback is required. */
  WY_PLATFORM_CAPABILITY_TOUCH = 1u << 9,
  /* poll_event reports stylus/pen pointer events. */
  WY_PLATFORM_CAPABILITY_STYLUS = 1u << 10,
  /* poll_event reports WY_PLATFORM_EVENT_GESTURE events. */
  WY_PLATFORM_CAPABILITY_GESTURES = 1u << 11,
  /* pointer events carry a normalized 0..1 pressure value. */
  WY_PLATFORM_CAPABILITY_PRESSURE = 1u << 12,
  /* pointer events carry a non-zero pointer_id that distinguishes devices or
   * fingers. */
  WY_PLATFORM_CAPABILITY_MULTI_POINTER = 1u << 13,
  /* clipboard_read_text/clipboard_write_text. */
  WY_PLATFORM_CAPABILITY_CLIPBOARD = 1u << 14,
  /* poll_event reports WY_PLATFORM_EVENT_DROP_FILE/DROP_TEXT and drag hover
   * events. The native drop target is owned by the adapter window. */
  WY_PLATFORM_CAPABILITY_DRAG_DROP = 1u << 15,
  /* open_file_dialog/save_file_dialog/poll_file_dialog. */
  WY_PLATFORM_CAPABILITY_FILE_DIALOG = 1u << 16,
  /* show_message_dialog. */
  WY_PLATFORM_CAPABILITY_MESSAGE_DIALOG = 1u << 17,
  /* get_system_theme and WY_PLATFORM_EVENT_SYSTEM_THEME_CHANGED. */
  WY_PLATFORM_CAPABILITY_SYSTEM_THEME = 1u << 18,
  /* get_fallback_fonts: ordered system font candidates for the text provider. */
  WY_PLATFORM_CAPABILITY_FONT_DISCOVERY = 1u << 19,
  /* query_present_mode: reports whether the adapter's non-GPU presentation path
   * can honor an explicit wy_present_mode on a window. */
  WY_PLATFORM_CAPABILITY_PRESENT_MODE = 1u << 20,
  /* Window sizes/positions, pointer coordinates and IME areas are native
   * physical pixels rather than logical units. The core scales high-DPI
   * windows by the display content scale before calling the adapter. */
  WY_PLATFORM_CAPABILITY_PIXEL_COORDINATES = 1u << 21,
  /* set_window_parent: native owner/child relationship. */
  WY_PLATFORM_CAPABILITY_WINDOW_PARENTING = 1u << 22,
  /* set_window_modal: native modal state for an owned child. */
  WY_PLATFORM_CAPABILITY_WINDOW_MODAL = 1u << 23,
  /* window_focused/focus_window/raise_window. */
  WY_PLATFORM_CAPABILITY_WINDOW_FOCUS = 1u << 24,
  /* set_custom_chrome/set_chrome_metrics/begin_window_drag/show_system_menu. */
  WY_PLATFORM_CAPABILITY_CUSTOM_CHROME = 1u << 25,
  /* window_backdrop_capabilities/set_window_backdrop: generic window backdrop
   * fields the adapter can honor natively. Unsupported fields fall back to a
   * deterministic opaque core color. */
  WY_PLATFORM_CAPABILITY_WINDOW_BACKDROP = 1u << 26
};

/* Versioned adapter initialization context. Window properties are supplied per
 * window through wy_platform_window_desc; this struct is reserved for future
 * adapter-level configuration and currently carries only struct_size. */
typedef struct wy_platform_config {
  uint32_t struct_size;
} wy_platform_config;

/* Adapter-owned opaque handles. The core only stores and forwards them. */
typedef struct wy_platform_window wy_platform_window;
typedef struct wy_platform_display wy_platform_display;

/* Window creation request. Sizes and x/y are logical units unless the adapter
 * declares WY_PLATFORM_CAPABILITY_PIXEL_COORDINATES, in which case the core
 * supplies native physical pixels. x/y are used only when positioned is
 * nonzero. */
typedef struct wy_platform_window_desc {
  uint32_t struct_size;
  const char* title;
  int32_t width;
  int32_t height;
  uint8_t resizable;
  uint8_t high_dpi;
  uint8_t hidden;
  uint8_t fullscreen;
  /* wy_present_mode. DEFAULT inherits the context configuration. */
  int32_t present_mode;
  int32_t x;
  int32_t y;
  uint8_t positioned;
  /* Opt into a frameless native window; the app draws custom chrome. */
  uint8_t custom_chrome;
  /* Native owner window for parent/modal relationships. */
  wy_platform_window* parent;
  uint8_t modal;
} wy_platform_window_desc;

/* Native surface produced by a platform adapter and consumed by a renderer.
 * window/display are opaque native handles; the adapter's wy_platform_window
 * handle is not part of this descriptor. */
typedef struct wy_native_surface {
  uint32_t struct_size;
  void* window;
  void* display;
  int32_t width;
  int32_t height;
  float scale;
  /* Resolved wy_present_mode for the adapter's presentation path. */
  int32_t present_mode;
} wy_native_surface;

/* Window pixel size and content scale. logical_* is the scene/client size in
 * the adapter's coordinate space: for pixel-coordinate adapters it is the
 * physical client size divided by scale. */
typedef struct wy_platform_dpi {
  uint32_t struct_size;
  float scale;
  int32_t pixel_width;
  int32_t pixel_height;
  int32_t logical_width;
  int32_t logical_height;
} wy_platform_dpi;

/* Display description. bounds/work_area are physical desktop pixels; scale maps
 * logical units to physical pixels. */
typedef struct wy_platform_display_info {
  uint32_t struct_size;
  wy_platform_display* display;
  wy_rect bounds;
  wy_rect work_area;
  float scale;
  uint8_t primary;
} wy_platform_display_info;

/* Normalized platform event vocabulary. This is the adapter tier, so it keeps
 * lifecycle events that the app event surface does not expose. */
typedef enum wy_platform_event_type {
  WY_PLATFORM_EVENT_UNKNOWN = 0,
  WY_PLATFORM_EVENT_QUIT = 1,
  WY_PLATFORM_EVENT_WINDOW_RESIZED = 2,
  WY_PLATFORM_EVENT_WINDOW_MINIMIZED = 3,
  WY_PLATFORM_EVENT_WINDOW_RESTORED = 4,
  WY_PLATFORM_EVENT_WINDOW_FOCUS_GAINED = 5,
  WY_PLATFORM_EVENT_WINDOW_FOCUS_LOST = 6,
  WY_PLATFORM_EVENT_WINDOW_CLOSE_REQUESTED = 7,
  WY_PLATFORM_EVENT_KEY_DOWN = 8,
  WY_PLATFORM_EVENT_KEY_UP = 9,
  WY_PLATFORM_EVENT_TEXT_INPUT = 10,
  WY_PLATFORM_EVENT_TEXT_EDITING = 11,
  WY_PLATFORM_EVENT_TEXT_CANDIDATES = 12,
  WY_PLATFORM_EVENT_POINTER_MOVE = 13,
  WY_PLATFORM_EVENT_POINTER_DOWN = 14,
  WY_PLATFORM_EVENT_POINTER_UP = 15,
  WY_PLATFORM_EVENT_POINTER_WHEEL = 16,
  WY_PLATFORM_EVENT_DPI_CHANGED = 17,
  WY_PLATFORM_EVENT_WINDOW_MAXIMIZED = 18,
  WY_PLATFORM_EVENT_WINDOW_EXPOSED = 19,
  WY_PLATFORM_EVENT_WINDOW_PIXEL_SIZE_CHANGED = 20,
  WY_PLATFORM_EVENT_POINTER_ENTER = 21,
  WY_PLATFORM_EVENT_POINTER_LEAVE = 22,
  WY_PLATFORM_EVENT_POINTER_CANCEL = 23,
  WY_PLATFORM_EVENT_GESTURE = 24,
  WY_PLATFORM_EVENT_DROP_FILE = 25,
  WY_PLATFORM_EVENT_DROP_TEXT = 26,
  WY_PLATFORM_EVENT_DRAG_ENTER = 27,
  WY_PLATFORM_EVENT_DRAG_OVER = 28,
  WY_PLATFORM_EVENT_DRAG_LEAVE = 29,
  /* System theme, high-contrast or reduced-motion preference changed. No event
   * payload; core re-queries get_system_theme. */
  WY_PLATFORM_EVENT_SYSTEM_THEME_CHANGED = 30
} wy_platform_event_type;

typedef struct wy_platform_event {
  uint32_t struct_size;
  int32_t type; /* wy_platform_event_type */
  double timestamp;
  float x;
  float y;
  /* Pointer motion deltas, or wheel scroll deltas in logical pixels.
   * Wheel convention: positive dx scrolls right, positive dy scrolls down
   * (browser WheelEvent semantics). Adapters normalize native signs and
   * notches before filling this struct. */
  float dx;
  float dy;
  int32_t button;
  int32_t key;
  uint32_t modifiers;
  int32_t window_width;
  int32_t window_height;
  int32_t selection_start;
  int32_t selection_end;
  int32_t candidate_count;
  int32_t selected_candidate;
  const char* text; /* valid during the callback */
  uint32_t text_len;
  /* Full IME candidate list. The array has candidate_count entries, each a
   * UTF-8 string valid during the callback; null when no list is available.
   * `text` still carries the selected candidate for single-string consumers. */
  const char* const* candidates;
  float scale; /* window display scale, meaningful for DPI-change events */
  /* Normalized input metadata. */
  int32_t pointer_type; /* wy_pointer_type */
  int32_t pointer_id;   /* device/finger identity; 0 when unknown */
  float pressure;       /* 0..1; 0 when the device has no pressure */
  int32_t gesture;      /* wy_gesture_kind */
  float gesture_scale;  /* relative scale change for a pinch update */
  uint8_t repeat;       /* nonzero for an auto-repeated key-down */
  /* Drop payload. paths has path_count UTF-8 entries valid during the callback.
   * For WY_PLATFORM_EVENT_DROP_TEXT, `text` carries the dropped text and
   * path_count is 0. */
  const char* const* paths;
  int32_t path_count;
} wy_platform_event;

/* Adapter lifetime. */
typedef void* (*wy_platform_create_fn)(const wy_platform_config* config);
typedef void (*wy_platform_destroy_fn)(void* handle);

/* Window lifecycle. show_window: 0 hides, nonzero shows. */
typedef int (*wy_platform_create_window_fn)(void* handle, const wy_platform_window_desc* desc,
                                            wy_platform_window** out);
typedef void (*wy_platform_destroy_window_fn)(void* handle, wy_platform_window* window);
typedef void (*wy_platform_set_window_title_fn)(void* handle, wy_platform_window* window,
                                                const char* title);
typedef void (*wy_platform_show_window_fn)(void* handle, wy_platform_window* window, int show);
typedef void (*wy_platform_minimize_window_fn)(void* handle, wy_platform_window* window);
typedef void (*wy_platform_restore_window_fn)(void* handle, wy_platform_window* window);
typedef void (*wy_platform_maximize_window_fn)(void* handle, wy_platform_window* window);
typedef int (*wy_platform_window_minimized_fn)(void* handle, wy_platform_window* window);
typedef void (*wy_platform_set_fullscreen_fn)(void* handle, wy_platform_window* window,
                                              int fullscreen);
/* Requests a logical client size in window units. */
typedef void (*wy_platform_resize_window_fn)(void* handle, wy_platform_window* window,
                                             int32_t width, int32_t height);
/* Multi-window owner/modal, focus/z-order and custom-chrome routes. Capability
 * bits declare which route is implemented. */
typedef int (*wy_platform_window_focused_fn)(void* handle, wy_platform_window* window);
typedef int (*wy_platform_focus_window_fn)(void* handle, wy_platform_window* window);
typedef int (*wy_platform_raise_window_fn)(void* handle, wy_platform_window* window);
typedef int (*wy_platform_set_window_parent_fn)(void* handle, wy_platform_window* window,
                                                wy_platform_window* parent);
typedef int (*wy_platform_set_window_modal_fn)(void* handle, wy_platform_window* window, int modal);
typedef int (*wy_platform_set_custom_chrome_fn)(void* handle, wy_platform_window* window,
                                                int enabled);
typedef int (*wy_platform_set_chrome_metrics_fn)(void* handle, wy_platform_window* window,
                                                 const wy_window_chrome_metrics* metrics);
typedef int (*wy_platform_begin_window_drag_fn)(void* handle, wy_platform_window* window);
typedef int (*wy_platform_show_system_menu_fn)(void* handle, wy_platform_window* window, int32_t x,
                                               int32_t y);

/* Generic window backdrop capability query and application. window may be null
 * for a platform-wide query. capabilities writes the bitmask of
 * WY_WINDOW_BACKDROP_* fields honored natively; set applies the supported
 * fields from desc and writes the native active field mask. Both return 0 on
 * success. */
typedef int (*wy_platform_window_backdrop_capabilities_fn)(void* handle, wy_platform_window* window,
                                                           uint32_t* out_flags);
typedef int (*wy_platform_set_window_backdrop_fn)(void* handle, wy_platform_window* window,
                                                  const wy_window_backdrop_desc* desc,
                                                  uint32_t* out_active_flags);

/* Surface creation. Returns 0 on success and fills out. */
typedef int (*wy_platform_create_surface_fn)(void* handle, wy_platform_window* window,
                                             wy_native_surface* out);
typedef void (*wy_platform_destroy_surface_fn)(void* handle, wy_platform_window* window);

/* Window enumeration. window_at returns null for an invalid index. */
typedef uint32_t (*wy_platform_window_count_fn)(void* handle);
typedef wy_platform_window* (*wy_platform_window_at_fn)(void* handle, uint32_t index);

/* Display enumeration. display_info/window_display/window_dpi return 0 on
 * success. */
typedef uint32_t (*wy_platform_display_count_fn)(void* handle);
typedef int (*wy_platform_display_info_fn)(void* handle, uint32_t index,
                                           wy_platform_display_info* out);
typedef int (*wy_platform_window_display_fn)(void* handle, wy_platform_window* window,
                                             wy_platform_display_info* out);
typedef int (*wy_platform_window_dpi_fn)(void* handle, wy_platform_window* window,
                                         wy_platform_dpi* out);

/* Event polling with the adapter window handle. Nonzero means an event was
 * written; window may be null for global events. */
typedef int (*wy_platform_poll_event_fn)(void* handle, wy_platform_window* window,
                                         wy_platform_event* out);

/* IME text input. The area is in logical window coordinates. input_scope is a
 * wy_input_scope value; flags carries WY_PLATFORM_IME_FLAG_SECURE. */
enum { WY_PLATFORM_IME_FLAG_SECURE = 1u << 0 };
typedef int (*wy_platform_start_text_input_fn)(void* handle, wy_platform_window* window,
                                               int32_t input_scope, uint32_t flags);
typedef void (*wy_platform_stop_text_input_fn)(void* handle, wy_platform_window* window);
typedef int (*wy_platform_text_input_active_fn)(void* handle, wy_platform_window* window);
typedef int (*wy_platform_set_text_input_area_fn)(void* handle, wy_platform_window* window,
                                                  const wy_rect* area, int32_t cursor);

/* Software presentation. Pixels are tightly or stride-padded RGBA8; the
 * platform converts/scales them into the window client area without a GPU. */
typedef int (*wy_platform_present_software_fn)(void* handle, wy_platform_window* window,
                                               const uint8_t* pixels, int32_t width, int32_t height,
                                               int32_t stride);

/* Optional present-mode capability query for the adapter's presentation path.
 * Returns nonzero when the window can honor `present_mode` (a wy_present_mode
 * value). Adapters without this route support DEFAULT and VSYNC only. */
typedef int (*wy_platform_query_present_mode_fn)(void* handle, wy_platform_window* window,
                                                 int32_t present_mode);

/* Cursor and pointer capture. shape is a wy_cursor_shape value. */
typedef int (*wy_platform_set_cursor_fn)(void* handle, wy_platform_window* window, int32_t shape);
typedef int (*wy_platform_set_pointer_capture_fn)(void* handle, wy_platform_window* window,
                                                  int capture);

/* Clipboard text. read returns a borrowed UTF-8 pointer and length valid until
 * the next clipboard call on the adapter; the core copies it immediately.
 * write copies the supplied text. Both return 0 on success. */
typedef int (*wy_platform_clipboard_read_text_fn)(void* handle, const char** out_utf8,
                                                  uint32_t* out_len);
typedef int (*wy_platform_clipboard_write_text_fn)(void* handle, const char* utf8, uint32_t len);

/* Native file dialogs. The request is asynchronous: open/save return a nonzero
 * request id, and poll_file_dialog reports completion later (canceled is nonzero
 * when the user dismissed the dialog). Result strings are borrowed for the
 * poll_file_dialog call only. */
typedef struct wy_platform_dialog_filter {
  const char* name;
  const char* pattern;
} wy_platform_dialog_filter;

typedef struct wy_platform_file_dialog_desc {
  uint32_t struct_size;
  const char* title;
  const char* default_location;
  const wy_platform_dialog_filter* filters;
  uint32_t filter_count;
  uint8_t allow_multiple;
} wy_platform_file_dialog_desc;

typedef struct wy_platform_file_dialog_result {
  uint32_t struct_size;
  uint64_t request_id;
  int32_t status; /* 0 on completion, wy_status failure otherwise */
  uint8_t canceled;
  const char* const* paths;
  uint32_t path_count;
} wy_platform_file_dialog_result;

typedef uint64_t (*wy_platform_open_file_dialog_fn)(void* handle, wy_platform_window* window,
                                                    const wy_platform_file_dialog_desc* desc);
typedef uint64_t (*wy_platform_save_file_dialog_fn)(void* handle, wy_platform_window* window,
                                                    const wy_platform_file_dialog_desc* desc);
typedef int (*wy_platform_poll_file_dialog_fn)(void* handle, wy_platform_file_dialog_result* out);

/* Native message dialog. Blocks until dismissed. out_button receives the
 * selected index into the supplied button list and returns 0 on success. */
enum {
  WY_PLATFORM_MESSAGE_FLAG_ERROR = 1u << 0,
  WY_PLATFORM_MESSAGE_FLAG_WARNING = 1u << 1,
  WY_PLATFORM_MESSAGE_FLAG_INFORMATION = 1u << 2
};

typedef struct wy_platform_message_dialog_desc {
  uint32_t struct_size;
  const char* title;
  const char* message;
  const char* const* buttons;
  uint32_t button_count;
  int32_t default_button;
  int32_t cancel_button;
  uint32_t flags; /* WY_PLATFORM_MESSAGE_FLAG_* */
} wy_platform_message_dialog_desc;

typedef int (*wy_platform_show_message_dialog_fn)(void* handle, wy_platform_window* window,
                                                  const wy_platform_message_dialog_desc* desc,
                                                  int32_t* out_button);

/* System theme route. The adapter fills an app-tier wy_system_theme value;
 * native color/registry types never cross the boundary. Returns 0 on success. */
typedef int (*wy_platform_get_system_theme_fn)(void* handle, wy_system_theme* out);

/* Ordered system font fallback candidates. Paths are borrowed UTF-8 strings
 * valid until the next call on the adapter; core copies them immediately and
 * filters non-existent files deterministically. */
typedef struct wy_platform_font_discovery {
  uint32_t struct_size;
  const char* const* paths;
  uint32_t path_count;
} wy_platform_font_discovery;

typedef int (*wy_platform_get_fallback_fonts_fn)(void* handle, wy_platform_font_discovery* out);

/* Platform adapter ABI. struct_size/abi_version are mandatory; abi_version
 * must equal WY_VERSION_PACKED from wenyi.h. A declared capability group
 * requires all of its callbacks. Callback returns:
 * poll_event nonzero means an event was written, 0 means empty; other int
 * callbacks return 0 on success and nonzero on failure. */
typedef struct wy_platform_adapter {
  uint32_t struct_size;
  uint32_t abi_version;
  const char* id;
  uint32_t capabilities;

  wy_platform_create_fn create;
  wy_platform_destroy_fn destroy;

  wy_platform_create_window_fn create_window;
  wy_platform_destroy_window_fn destroy_window;
  wy_platform_set_window_title_fn set_window_title;
  wy_platform_show_window_fn show_window;
  wy_platform_minimize_window_fn minimize_window;
  wy_platform_restore_window_fn restore_window;
  wy_platform_maximize_window_fn maximize_window;
  wy_platform_window_minimized_fn window_minimized;
  wy_platform_set_fullscreen_fn set_fullscreen;
  wy_platform_resize_window_fn resize_window;

  wy_platform_create_surface_fn create_surface;
  wy_platform_destroy_surface_fn destroy_surface;

  wy_platform_window_count_fn window_count;
  wy_platform_window_at_fn window_at;

  wy_platform_display_count_fn display_count;
  wy_platform_display_info_fn display_info;
  wy_platform_window_display_fn window_display;
  wy_platform_window_dpi_fn window_dpi;

  wy_platform_poll_event_fn poll_event;

  wy_platform_start_text_input_fn start_text_input;
  wy_platform_stop_text_input_fn stop_text_input;
  wy_platform_text_input_active_fn text_input_active;
  wy_platform_set_text_input_area_fn set_text_input_area;

  wy_platform_present_software_fn present_software;
  wy_platform_set_cursor_fn set_cursor;
  wy_platform_set_pointer_capture_fn set_pointer_capture;

  wy_platform_clipboard_read_text_fn clipboard_read_text;
  wy_platform_clipboard_write_text_fn clipboard_write_text;
  wy_platform_open_file_dialog_fn open_file_dialog;
  wy_platform_save_file_dialog_fn save_file_dialog;
  wy_platform_poll_file_dialog_fn poll_file_dialog;
  wy_platform_show_message_dialog_fn show_message_dialog;

  wy_platform_get_system_theme_fn get_system_theme;
  wy_platform_get_fallback_fonts_fn get_fallback_fonts;
  wy_platform_query_present_mode_fn query_present_mode;

  wy_platform_window_focused_fn window_focused;
  wy_platform_focus_window_fn focus_window;
  wy_platform_raise_window_fn raise_window;
  wy_platform_set_window_parent_fn set_window_parent;
  wy_platform_set_window_modal_fn set_window_modal;
  wy_platform_set_custom_chrome_fn set_custom_chrome;
  wy_platform_set_chrome_metrics_fn set_chrome_metrics;
  wy_platform_begin_window_drag_fn begin_window_drag;
  wy_platform_show_system_menu_fn show_system_menu;
  wy_platform_window_backdrop_capabilities_fn window_backdrop_capabilities;
  wy_platform_set_window_backdrop_fn set_window_backdrop;
} wy_platform_adapter;

/// Registers a process-wide C platform adapter before context creation. The
/// struct is copied; `id` is copied and may be freed after this call.
WY_API wy_status wy_register_platform_adapter(const wy_platform_adapter* adapter);

#ifdef __cplusplus
} /* extern "C" */
#endif
