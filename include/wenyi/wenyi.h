// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
/*
 * wenyi public C API.
 *
 * FROZEN SURFACE: this header is locked by abi/wenyi.api.lock.json and
 * tools/check_api_freeze.py. Any declaration change requires an intentional
 * semantic-version update, regenerated lock, ABI/Wrapper tests, and review.
 *
 * This header is the stable app-facing ABI consumed by applications and
 * language bindings. Platform embedders include wenyi/wenyi_platform.h and
 * render backends include wenyi/wenyi_backend.h; those versioned tiers are not
 * part of this app ABI.
 *
 * No YAML/XML/QML/DSL schema is part of the API.
 *
 * Conventions:
 * - Every descriptor/output struct starts with uint32_t struct_size. Call
 *   *_init() before use; readers accept 0 as "current layout" for zero-init.
 * - Handles are 64-bit generational IDs. 0 is invalid; a released handle is
 *   rejected with WY_ERR_INVALID_HANDLE and is never dereferenced.
 * - Strings are UTF-8. Lengths are explicit; retained inputs are copied.
 * - Functions returning wy_status use WY_OK on success and set
 *   wy_context_last_error(ctx) on failure. Handle-returning creators return 0
 *   on failure. void Canvas commands ignore invalid input and record the error.
 * - Ownership: wy_buffer/wy_image outputs are library-owned and must be
 *   released by the caller; wy_canvas is valid until wy_canvas_end().
 * - The current software backend implements the layout/Canvas/3D subset
 *   documented in README.md; unimplemented features are not implied by this
 *   header.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(_WIN32) || defined(__CYGWIN__)
#if defined(WY_SHARED)
#if defined(WY_BUILDING_LIBRARY)
#define WY_API __declspec(dllexport)
#else
#define WY_API __declspec(dllimport)
#endif
#else
#define WY_API
#endif
#elif defined(__GNUC__) || defined(__clang__)
#define WY_API __attribute__((visibility("default")))
#else
#define WY_API
#endif

/* Calling convention for exported functions and public callbacks. It is
 * __cdecl on 32-bit Windows and the platform default everywhere else. The
 * macro is also part of the component C ABI (wenyi_components.h). */
#if defined(_WIN32) && !defined(_WIN64)
#define WY_CALL __cdecl
#else
#define WY_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* One unified public version for wenyi and every installed C ABI tier. */
#define WY_VERSION_MAJOR 0
#define WY_VERSION_MINOR 1
#define WY_VERSION_PATCH 0
#define WY_VERSION_PACKED                                                              \
  ((uint32_t)(((uint32_t)WY_VERSION_MAJOR << 16) | ((uint32_t)WY_VERSION_MINOR << 8) | \
              (uint32_t)WY_VERSION_PATCH))

typedef struct wy_context wy_context;
typedef struct wy_canvas wy_canvas;
typedef struct wy_buffer wy_buffer;
typedef struct wy_image wy_image;
typedef struct wy_surface wy_surface;
typedef struct wy_window wy_window;

typedef uint64_t wy_node;
typedef uint64_t wy_texture;
/* Opaque 3D resource handles. Their create/destroy/validation lifecycle lives
 * in the separately versioned wenyi/wenyi_3d.h tier. */
typedef uint64_t wy_mesh;
typedef uint64_t wy_material;
typedef uint64_t wy_instance;
typedef uint64_t wy_font;
typedef uint64_t wy_frame_id;

/* Fixed-width status. WY_OK is 0; every error is negative; there are no
 * positive warning statuses. The numeric values are stable ABI. */
typedef int32_t wy_status;
enum {
  WY_OK = 0,
  WY_ERR_INVALID_ARGUMENT = -1,
  WY_ERR_INVALID_HANDLE = -2,
  WY_ERR_OUT_OF_MEMORY = -3,
  WY_ERR_GPU = -4,
  WY_ERR_IO = -5,
  WY_ERR_UNSUPPORTED = -6,
  WY_ERR_INVALID_STATE = -7,
  WY_ERR_WRONG_THREAD = -8,
  WY_ERR_REENTRANT = -9,
  WY_ERR_BUSY = -10,
  WY_ERR_TIMEOUT = -11,
  WY_ERR_CANCELED = -12,
  WY_ERR_ABI_TOO_OLD = -13,
  WY_ERR_ABI_STRUCT_TOO_SMALL = -14,
  WY_ERR_ABI_FEATURE_MISSING = -15,
  WY_ERR_DEVICE_LOST = -16,
  WY_ERR_SUSPENDED = -17,
  WY_ERR_NOT_FOUND = -18,
  WY_ERR_ALREADY_EXISTS = -19,
  WY_ERR_LIMIT = -20,
  WY_ERR_READ_ONLY = -21,
  WY_ERR_SECURE = -22,
  WY_ERR_DENIED = -23,
  WY_ERR_PLATFORM = -24,
  WY_ERR_QUERY = -25
};

/* Renderer selection. AUTO uses deterministic software for headless contexts.
 * For non-headless contexts AUTO prefers the GPU backend when it is available
 * for gpu_driver and installs software as the frame fallback backend; when GPU
 * is unavailable, AUTO selects software if allow_software_fallback is nonzero
 * and fails with WY_ERR_UNSUPPORTED otherwise, matching explicit GPU mode.
 * Explicit GPU/SOFTWARE/NULL requests are not silently replaced except for the
 * documented GPU software fallback. */
typedef enum wy_renderer {
  WY_RENDERER_AUTO = 0,
  WY_RENDERER_GPU = 1,
  WY_RENDERER_SOFTWARE = 2,
  WY_RENDERER_NULL = 3
} wy_renderer;

/* Requested output color space. AUTO keeps the current SDR sRGB behavior;
 * explicit HDR/P3 requests fail with WY_ERR_UNSUPPORTED when the swapchain
 * cannot provide them. */
typedef enum wy_output_color_space {
  WY_OUTPUT_COLOR_SPACE_AUTO = 0,
  WY_OUTPUT_COLOR_SPACE_SDR_SRGB = 1,
  WY_OUTPUT_COLOR_SPACE_DISPLAY_P3 = 2,
  WY_OUTPUT_COLOR_SPACE_HDR10_PQ = 3,
  WY_OUTPUT_COLOR_SPACE_HDR10_HLG = 4
} wy_output_color_space;

/* Requested swapchain presentation mode. DEFAULT leaves the choice to the
 * backend/display (normally VSYNC). MAILBOX replaces a pending image without
 * queueing another; IMMEDIATE presents without display synchronization.
 * Explicit modes are capability-checked; window/surface creation fails with
 * WY_ERR_UNSUPPORTED when the backend or display cannot provide the mode. No
 * mode silently falls back to a different mode. */
typedef enum wy_present_mode {
  WY_PRESENT_MODE_DEFAULT = 0,
  WY_PRESENT_MODE_VSYNC = 1,
  WY_PRESENT_MODE_MAILBOX = 2,
  WY_PRESENT_MODE_IMMEDIATE = 3
} wy_present_mode;

/* Per-feature backend capabilities. A component can query support before
 * submitting a frame instead of discovering a failure by rendering. */
typedef enum wy_render_capability {
  WY_RENDER_CAP_2D = 1u << 0,
  WY_RENDER_CAP_PATH_FILL = 1u << 1,
  WY_RENDER_CAP_PATH_STROKE = 1u << 2,
  WY_RENDER_CAP_GRADIENT = 1u << 3,
  WY_RENDER_CAP_CLIP = 1u << 4,
  WY_RENDER_CAP_LAYER = 1u << 5,
  WY_RENDER_CAP_BLUR = 1u << 6,
  WY_RENDER_CAP_SHADOW = 1u << 7,
  WY_RENDER_CAP_IMAGE = 1u << 8,
  WY_RENDER_CAP_TEXT = 1u << 9,
  WY_RENDER_CAP_VIEW3D = 1u << 10,
  WY_RENDER_CAP_PRESENT = 1u << 11,
  /* Surface-negotiated: reported only while an HDR10 surface is attached. A
   * backend or display without HDR10 composition never advertises this bit. */
  WY_RENDER_CAP_HDR10 = 1u << 12
} wy_render_capability;

/* Stage-timing capabilities reported by wy_frame_stats/wy_present_stats.
 * A clear bit means the stage was not measured on the active path; it is not a
 * zero-duration measurement. Consumers must check the matching bit before
 * treating a timing field as evidence. GPU timestamp queries are not wired in
 * the current SDL3 GPU backend, so WY_TIMING_CAP_GPU_TIMESTAMP stays clear. */
typedef enum wy_timing_capability {
  WY_TIMING_CAP_LAYOUT = 1u << 0,
  WY_TIMING_CAP_PAINT = 1u << 1,
  WY_TIMING_CAP_CPU_RASTER = 1u << 2,
  WY_TIMING_CAP_CPU_ENCODE = 1u << 3,
  WY_TIMING_CAP_CPU_SUBMIT = 1u << 4,
  WY_TIMING_CAP_PRESENT_WAIT = 1u << 5,
  WY_TIMING_CAP_GPU_WAIT = 1u << 6,
  WY_TIMING_CAP_GPU_TIMESTAMP = 1u << 7
} wy_timing_capability;

typedef enum wy_node_kind {
  WY_NODE_BOX = 0,
  WY_NODE_TEXT = 1,
  WY_NODE_CANVAS = 2,
  WY_NODE_IMAGE = 3,
  WY_NODE_VIEW3D = 4
} wy_node_kind;

typedef enum wy_display {
  WY_DISPLAY_BLOCK = 0,
  WY_DISPLAY_ROW = 1,
  WY_DISPLAY_COLUMN = 2,
  WY_DISPLAY_NONE = 3
} wy_display;

typedef enum wy_position { WY_POSITION_RELATIVE = 0, WY_POSITION_ABSOLUTE = 1 } wy_position;

typedef enum wy_box_sizing { WY_BOX_BORDER_BOX = 0, WY_BOX_CONTENT_BOX = 1 } wy_box_sizing;

typedef enum wy_align {
  WY_ALIGN_START = 0,
  WY_ALIGN_CENTER = 1,
  WY_ALIGN_END = 2,
  WY_ALIGN_STRETCH = 3,
  WY_ALIGN_AUTO = 4 /* align_self only: inherit parent align_items */
} wy_align;

typedef enum wy_justify {
  WY_JUSTIFY_START = 0,
  WY_JUSTIFY_CENTER = 1,
  WY_JUSTIFY_END = 2,
  WY_JUSTIFY_SPACE_BETWEEN = 3,
  WY_JUSTIFY_SPACE_AROUND = 4
} wy_justify;

typedef enum wy_overflow {
  WY_OVERFLOW_VISIBLE = 0,
  WY_OVERFLOW_HIDDEN = 1,
  WY_OVERFLOW_SCROLL = 2
} wy_overflow;

typedef enum wy_length_kind {
  WY_LENGTH_AUTO = 0,
  WY_LENGTH_PX = 1,
  WY_LENGTH_PERCENT = 2
} wy_length_kind;

typedef enum wy_fill_rule { WY_FILL_NONZERO = 0, WY_FILL_EVENODD = 1 } wy_fill_rule;

typedef enum wy_projection {
  WY_PROJECTION_PERSPECTIVE = 0,
  WY_PROJECTION_ORTHOGRAPHIC = 1
} wy_projection;

typedef enum wy_texture_format {
  WY_TEXTURE_RGBA8_UNORM = 0,
  WY_TEXTURE_RGBA8_SRGB = 1
} wy_texture_format;

typedef enum wy_material_model { WY_MATERIAL_UNLIT = 0, WY_MATERIAL_LAMBERT = 1 } wy_material_model;

typedef enum wy_lazy_policy {
  WY_LAZY_NORMAL = 0,
  WY_LAZY_CONTENT_VISIBILITY_AUTO = 1,
  WY_LAZY_VIRTUALIZED = 2
} wy_lazy_policy;

typedef enum wy_a11y_role {
  WY_A11Y_ROLE_NONE = 0,
  WY_A11Y_ROLE_GENERIC,
  WY_A11Y_ROLE_BUTTON,
  WY_A11Y_ROLE_CHECKBOX,
  WY_A11Y_ROLE_RADIO,
  WY_A11Y_ROLE_SWITCH,
  WY_A11Y_ROLE_SLIDER,
  WY_A11Y_ROLE_TEXT_INPUT,
  WY_A11Y_ROLE_LABEL,
  WY_A11Y_ROLE_IMAGE,
  WY_A11Y_ROLE_LIST,
  WY_A11Y_ROLE_LIST_ITEM,
  WY_A11Y_ROLE_DIALOG,
  WY_A11Y_ROLE_PROGRESS
} wy_a11y_role;

enum {
  WY_A11Y_DISABLED = 1u << 0,
  WY_A11Y_CHECKED = 1u << 1,
  WY_A11Y_SELECTED = 1u << 2,
  WY_A11Y_EXPANDED = 1u << 3,
  WY_A11Y_FOCUSABLE = 1u << 4,
  WY_A11Y_HIDDEN = 1u << 5,
  /* The focused text input must not expose composition or candidate payloads to
   * app event callbacks, event dumps or replay. Commit text still arrives as
   * WY_EVENT_TEXT_INPUT. */
  WY_A11Y_SECURE = 1u << 6
};

/* Text-input domain carried by wy_a11y_info.input_scope for text-input roles.
 * Password and PIN scopes imply secure input and suppress composition and
 * candidate payloads even without WY_A11Y_SECURE. */
typedef enum wy_input_scope {
  WY_INPUT_SCOPE_TEXT = 0,
  WY_INPUT_SCOPE_NAME = 1,
  WY_INPUT_SCOPE_EMAIL = 2,
  WY_INPUT_SCOPE_USERNAME = 3,
  WY_INPUT_SCOPE_PASSWORD = 4,
  WY_INPUT_SCOPE_PASSWORD_VISIBLE = 5,
  WY_INPUT_SCOPE_NUMBER = 6,
  WY_INPUT_SCOPE_PIN = 7
} wy_input_scope;

typedef struct wy_a11y_info {
  uint32_t struct_size;
  int32_t role; /* wy_a11y_role */
  uint32_t flags;
  const char* name;
  const char* description;
  float value_min;
  float value_max;
  float value_now;
  int32_t input_scope; /* wy_input_scope; ignored for non-text roles */
} wy_a11y_info;

typedef enum wy_event_type {
  WY_EVENT_POINTER_DOWN = 0,
  WY_EVENT_POINTER_UP = 1,
  WY_EVENT_POINTER_MOVE = 2,
  WY_EVENT_POINTER_ENTER = 3,
  WY_EVENT_POINTER_LEAVE = 4,
  WY_EVENT_WHEEL = 5,
  WY_EVENT_KEY_DOWN = 6,
  WY_EVENT_KEY_UP = 7,
  WY_EVENT_TEXT_INPUT = 8,
  WY_EVENT_TEXT_EDITING = 9,
  WY_EVENT_FOCUS_IN = 10,
  WY_EVENT_FOCUS_OUT = 11,
  WY_EVENT_SCROLL = 12,
  WY_EVENT_RESIZE = 13,
  WY_EVENT_DPI_CHANGED = 14,
  WY_EVENT_FILE_DROP = 15,
  WY_EVENT_CLOSE = 16,
  WY_EVENT_CUSTOM = 17,
  WY_EVENT_A11Y_ACTION = 18,
  WY_EVENT_TEXT_CANDIDATES = 19,
  WY_EVENT_GESTURE = 20,
  WY_EVENT_POINTER_CANCEL = 21,
  /* Native drag/drop hover transitions. WY_EVENT_FILE_DROP carries the final
   * paths (or dropped text) when the user releases the payload. */
  WY_EVENT_DRAG_ENTER = 22,
  WY_EVENT_DRAG_OVER = 23,
  WY_EVENT_DRAG_LEAVE = 24,
  /* System light/dark/high-contrast/reduced-motion preference changed. The
   * event carries no payload; query wy_context_get_system_theme(). */
  WY_EVENT_THEME_CHANGED = 25
} wy_event_type;

/* Normalized key values delivered in wy_event.key. Printable keys use their
 * Unicode code point (lowercase for Latin letters) so text shortcuts such as
 * Ctrl+A stay layout independent; the named values cover editing, navigation
 * and function keys. Function-key values live above the Unicode range so they
 * cannot collide with printable code points. Platform adapters translate
 * native key codes into this space; an unmapped special key is reported as
 * WY_KEY_UNKNOWN and is not dispatched. */
enum {
  WY_KEY_UNKNOWN = 0,
  WY_KEY_BACKSPACE = 8,
  WY_KEY_TAB = 9,
  WY_KEY_ENTER = 13,
  WY_KEY_ESCAPE = 27,
  WY_KEY_SPACE = 32,
  WY_KEY_PAGE_UP = 33,
  WY_KEY_PAGE_DOWN = 34,
  WY_KEY_END = 35,
  WY_KEY_HOME = 36,
  WY_KEY_LEFT = 37,
  WY_KEY_UP = 38,
  WY_KEY_RIGHT = 39,
  WY_KEY_DOWN = 40,
  WY_KEY_INSERT = 45,
  WY_KEY_DELETE = 127,
  WY_KEY_F1 = 0x00200001,
  WY_KEY_F2 = 0x00200002,
  WY_KEY_F3 = 0x00200003,
  WY_KEY_F4 = 0x00200004,
  WY_KEY_F5 = 0x00200005,
  WY_KEY_F6 = 0x00200006,
  WY_KEY_F7 = 0x00200007,
  WY_KEY_F8 = 0x00200008,
  WY_KEY_F9 = 0x00200009,
  WY_KEY_F10 = 0x0020000A,
  WY_KEY_F11 = 0x0020000B,
  WY_KEY_F12 = 0x0020000C
};

/* Normalized modifier bits in wy_event.modifiers. Platform adapters collapse
 * left/right modifier variants onto these bits. */
enum {
  WY_MOD_SHIFT = 1u << 0,
  WY_MOD_CTRL = 1u << 1,
  WY_MOD_ALT = 1u << 2,
  WY_MOD_SUPER = 1u << 3,
  WY_MOD_CAPS_LOCK = 1u << 4,
  WY_MOD_NUM_LOCK = 1u << 5
};

/* Pointer device class carried by pointer events. */
typedef enum wy_pointer_type {
  WY_POINTER_TYPE_UNKNOWN = -1,
  WY_POINTER_TYPE_MOUSE = 0,
  WY_POINTER_TYPE_TOUCH = 1,
  WY_POINTER_TYPE_PEN = 2
} wy_pointer_type;

/* Pointer button values carried by wy_event.button and
 * wy_platform_event.button (SDL-compatible numbering). Adapters normalize
 * native buttons to this convention at the platform boundary. */
enum { WY_POINTER_BUTTON_LEFT = 1, WY_POINTER_BUTTON_MIDDLE = 2, WY_POINTER_BUTTON_RIGHT = 3 };

/* Gesture kinds carried by WY_EVENT_GESTURE. */
typedef enum wy_gesture_kind { WY_GESTURE_PINCH = 0, WY_GESTURE_PAN = 1 } wy_gesture_kind;

/* Opaque cursor shapes. WY_CURSOR_AUTO keeps the platform default and is also
 * the wy_style.cursor default. */
typedef enum wy_cursor_shape {
  WY_CURSOR_AUTO = 0,
  WY_CURSOR_ARROW = 1,
  WY_CURSOR_IBEAM = 2,
  WY_CURSOR_HAND = 3,
  WY_CURSOR_CROSSHAIR = 4,
  WY_CURSOR_RESIZE_HORIZONTAL = 5,
  WY_CURSOR_RESIZE_VERTICAL = 6,
  WY_CURSOR_MOVE = 7,
  WY_CURSOR_NOT_ALLOWED = 8,
  WY_CURSOR_HIDDEN = 9
} wy_cursor_shape;

/* System color scheme. High contrast is a separate flag because Windows can
 * enable it together with either the light or dark base scheme. UNKNOWN means
 * the selected adapter has no system-theme route. */
typedef enum wy_color_scheme {
  WY_COLOR_SCHEME_UNKNOWN = 0,
  WY_COLOR_SCHEME_LIGHT = 1,
  WY_COLOR_SCHEME_DARK = 2
} wy_color_scheme;

/* Bits in wy_system_theme.flags. */
enum {
  WY_SYSTEM_THEME_HIGH_CONTRAST = 1u << 0,
  WY_SYSTEM_THEME_REDUCED_MOTION = 1u << 1,
  /* accent/background/surface/text carry OS colors, not palette defaults. */
  WY_SYSTEM_THEME_SYSTEM_COLORS = 1u << 2
};

/* Capability bits in wy_info.input_capabilities. A set bit means the selected
 * platform adapter implements that event/request route; the attached hardware
 * still decides whether events actually arrive. */
enum {
  WY_INPUT_CAP_POINTER = 1u << 0,
  WY_INPUT_CAP_MULTI_POINTER = 1u << 1,
  WY_INPUT_CAP_PRESSURE = 1u << 2,
  WY_INPUT_CAP_TOUCH = 1u << 3,
  WY_INPUT_CAP_PEN = 1u << 4,
  WY_INPUT_CAP_GESTURE = 1u << 5,
  WY_INPUT_CAP_CURSOR = 1u << 6,
  WY_INPUT_CAP_POINTER_CAPTURE = 1u << 7
};

/* Capability bits in wy_info.service_capabilities. A set bit means the selected
 * platform adapter implements that OS service route. A missing bit makes the
 * matching explicit request return WY_ERR_UNSUPPORTED and means drag/drop
 * events are not delivered. */
enum {
  WY_SERVICE_CAP_CLIPBOARD_TEXT = 1u << 0,
  WY_SERVICE_CAP_DRAG_DROP = 1u << 1,
  WY_SERVICE_CAP_DIALOG_OPEN = 1u << 2,
  WY_SERVICE_CAP_DIALOG_SAVE = 1u << 3,
  WY_SERVICE_CAP_DIALOG_MESSAGE = 1u << 4,
  /* wy_context_get_system_theme and WY_EVENT_THEME_CHANGED are available. */
  WY_SERVICE_CAP_SYSTEM_THEME = 1u << 5
};

/* Capability bits in wy_info.font_capabilities. */
enum {
  /* The font provider discovered at least one system fallback face. */
  WY_FONT_CAP_SYSTEM_FALLBACK = 1u << 0,
  /* wy_config.font_dir was scanned successfully; files are used as fallbacks. */
  WY_FONT_CAP_FONT_DIR = 1u << 1,
  /* Color-bitmap/COLR emoji rasterization is wired end to end. */
  WY_FONT_CAP_COLOR_EMOJI = 1u << 2
};

typedef enum wy_a11y_action {
  WY_A11Y_ACTION_FOCUS = 0,
  WY_A11Y_ACTION_ACTIVATE = 1,
  WY_A11Y_ACTION_INCREMENT = 2,
  WY_A11Y_ACTION_DECREMENT = 3,
  WY_A11Y_ACTION_SET_VALUE = 4
} wy_a11y_action;

typedef int32_t wy_key;

typedef struct wy_event {
  uint32_t struct_size;
  int32_t type; /* wy_event_type */
  wy_node target;
  float x;
  float y;
  float dx;
  float dy;
  int32_t button;
  int32_t pointer_id;
  float pressure;
  wy_key key;
  uint32_t modifiers;
  const char* text; /* valid during the callback or event dump */
  uint32_t text_len;
  double timestamp;
  int32_t selection_start;   /* byte offset, for text/editing events */
  int32_t selection_end;     /* byte offset */
  int32_t composition_start; /* byte offset, for IME editing events */
  int32_t composition_end;   /* byte offset */
  int32_t a11y_action;       /* wy_a11y_action, for WY_EVENT_A11Y_ACTION */
  float a11y_value;
  /* IME candidate metadata, for WY_EVENT_TEXT_CANDIDATES. `text` carries the
   * selected candidate string. `candidates` points to candidate_count UTF-8
   * strings (each NUL terminated unless a future adapter supplies explicit
   * lengths) and is valid only during event dispatch or the synchronous event
   * dump. It is null when no full list is available. */
  int32_t candidate_count;
  int32_t selected_candidate;
  const char* const* candidates;
  /* Input metadata appended for the normalized input contract. */
  uint8_t repeat;       /* nonzero for an auto-repeated key-down */
  int32_t pointer_type; /* wy_pointer_type, for pointer events */
  int32_t gesture;      /* wy_gesture_kind, for WY_EVENT_GESTURE */
  float gesture_scale;  /* relative scale change for a pinch gesture */
  /* Dropped payload for WY_EVENT_FILE_DROP and drag events. For a file drop,
   * `paths` points to path_count UTF-8 file paths; for a text drop, `text`/
   * `text_len` carry the UTF-8 text and path_count is 0. The array and strings
   * are valid only during event dispatch or the synchronous event dump. */
  const char* const* paths;
  int32_t path_count;
} wy_event;

typedef int (*wy_event_fn)(void* user, const wy_event* event); /* 0=continue, 1=stop */

#define WY_EVENT_MASK(type) (1u << (type))

typedef enum wy_blend_mode {
  WY_BLEND_SRC_OVER = 0,
  WY_BLEND_PLUS = 1,
  WY_BLEND_MULTIPLY = 2,
  WY_BLEND_SCREEN = 3,
  WY_BLEND_OVERLAY = 4
} wy_blend_mode;

typedef enum wy_gradient_type {
  WY_GRADIENT_LINEAR = 0,
  WY_GRADIENT_RADIAL = 1,
  WY_GRADIENT_CONIC = 2
} wy_gradient_type;

typedef enum wy_gradient_spread {
  WY_GRADIENT_PAD = 0,
  WY_GRADIENT_REPEAT = 1,
  WY_GRADIENT_REFLECT = 2
} wy_gradient_spread;

typedef enum wy_stroke_cap { WY_CAP_BUTT = 0, WY_CAP_ROUND = 1, WY_CAP_SQUARE = 2 } wy_stroke_cap;

typedef enum wy_stroke_join {
  WY_JOIN_MITER = 0,
  WY_JOIN_ROUND = 1,
  WY_JOIN_BEVEL = 2
} wy_stroke_join;

typedef enum wy_image_fit { WY_FIT_STRETCH = 0, WY_FIT_CONTAIN = 1, WY_FIT_COVER = 2 } wy_image_fit;

typedef enum wy_image_filter { WY_IMAGE_NEAREST = 0, WY_IMAGE_LINEAR = 1 } wy_image_filter;

enum { WY_COMMIT_NONE = 0, WY_COMMIT_FORCE = 1u << 0 };

enum {
  WY_DEBUG_LAYOUT = 1u << 0,
  WY_DEBUG_PAINT = 1u << 1,
  WY_DEBUG_TILES = 1u << 2,
  WY_DEBUG_EVENTS = 1u << 3,
  WY_DEBUG_OVERDRAW = 1u << 4
};

typedef struct wy_color {
  uint8_t r, g, b, a;
} wy_color;

/* System theme snapshot reported by the platform adapter. This is a value
 * struct: no native window, registry or Win32 type crosses the app ABI. */
typedef struct wy_system_theme {
  uint32_t struct_size;
  int32_t color_scheme; /* wy_color_scheme */
  uint32_t flags;       /* WY_SYSTEM_THEME_* */
  wy_color accent;
  wy_color background;
  wy_color surface;
  wy_color text;
} wy_system_theme;

typedef struct wy_point {
  float x, y;
} wy_point;

typedef struct wy_rect {
  float x, y, w, h;
} wy_rect;

typedef struct wy_insets {
  float top, right, bottom, left;
} wy_insets;

typedef struct wy_length {
  int32_t kind;
  float value;
} wy_length;

typedef struct wy_gradient_stop {
  float offset;
  wy_color color;
} wy_gradient_stop;

typedef struct wy_gradient {
  uint32_t struct_size;
  int32_t type;                  /* wy_gradient_type */
  int32_t spread;                /* wy_gradient_spread */
  wy_point start;                /* linear start / radial center / conic center */
  wy_point end;                  /* linear end; unused for radial/conic */
  float radius;                  /* radial radius */
  float angle;                   /* conic start angle in radians */
  const wy_gradient_stop* stops; /* copied by wy_canvas_fill_gradient */
  uint32_t stop_count;
} wy_gradient;

/* Bits in wy_style.transition_properties. A nonempty mask with a nonzero
 * transition_duration_ms animates component style-state and style property
 * changes instead of switching instantly. Fields outside the mask still update
 * immediately. */
enum {
  WY_STYLE_TRANSITION_BACKGROUND = 1u << 0,
  WY_STYLE_TRANSITION_BORDER = 1u << 1,
  WY_STYLE_TRANSITION_OPACITY = 1u << 2,
  WY_STYLE_TRANSITION_TRANSFORM = 1u << 3,
  WY_STYLE_TRANSITION_GEOMETRY = 1u << 4,
  WY_STYLE_TRANSITION_ALL = (1u << 5) - 1u
};

/* Bits in wy_style.transition_flags. */
enum {
  /* Run declared transitions even when WY_SYSTEM_THEME_REDUCED_MOTION is set.
   * By default the reduced-motion preference snaps directly to the target. */
  WY_STYLE_TRANSITION_FLAG_IGNORE_REDUCED_MOTION = 1u << 0,
  /* Set by wy_style_set_opacity to distinguish an intentional opacity value
   * (including the default-looking 1.0) from an unset field in state styles. */
  WY_STYLE_FLAG_OPACITY_EXPLICIT = 1u << 16
};

typedef struct wy_style {
  uint32_t struct_size;
  int32_t display;
  int32_t position;
  int32_t box_sizing;
  wy_length width;
  wy_length height;
  wy_length left; /* absolute containing block: parent content box */
  wy_length top;
  wy_length right;
  wy_length bottom;
  wy_length min_width;
  wy_length min_height;
  wy_length max_width;
  wy_length max_height;
  float margin[4];       /* top, right, bottom, left */
  float padding[4];      /* top, right, bottom, left */
  float border_width[4]; /* top, right, bottom, left */
  wy_color background;
  wy_color border_color;
  float border_radius[4]; /* top-left, top-right, bottom-right, bottom-left */
  float gap;
  float flex_grow;
  float flex_shrink;
  wy_length flex_basis;
  int32_t align_items;
  int32_t align_self;
  int32_t justify_content;
  int32_t overflow_x;
  int32_t overflow_y;
  float opacity;
  int32_t z_index;
  float transform[6];
  int32_t cursor;
  int32_t blend_mode;    /* wy_blend_mode */
  float blur_radius;     /* 0 disables; applied to the node layer */
  wy_color shadow_color; /* alpha 0 disables */
  float shadow_offset_x;
  float shadow_offset_y;
  float shadow_blur;
  /* Optional per-side border colors in top/right/bottom/left order. A side
   * with alpha 0 falls back to border_color, preserving single-color callers. */
  wy_color border_colors[4];
  /* Optional secondary ambient outer shadow rendered beneath the primary
   * shadow. Alpha 0 disables it and preserves single-shadow rendering. */
  wy_color shadow_ambient_color;
  float shadow_ambient_offset_x;
  float shadow_ambient_offset_y;
  float shadow_ambient_blur;
  /* Optional style-state transition. Zero duration or an empty properties
   * mask keeps the default instant behavior. An interrupted transition starts
   * from the current interpolated style values. transition_easing uses
   * WY_EASING_* values (0 linear, 1 ease-in, 2 ease-out, 3 ease-in-out,
   * 4 step). */
  uint32_t transition_duration_ms;
  uint32_t transition_delay_ms;
  int32_t transition_easing;
  uint32_t transition_properties; /* WY_STYLE_TRANSITION_* */
  uint32_t transition_flags;      /* WY_STYLE_TRANSITION_FLAG_* */
} wy_style;

/* Maximum UTF-8 bytes including the terminating NUL for wy_text_style.font_family. */
#define WY_FONT_FAMILY_MAX 64

typedef enum wy_font_style {
  WY_FONT_STYLE_NORMAL = 0,
  WY_FONT_STYLE_ITALIC = 1,
  WY_FONT_STYLE_OBLIQUE = 2
} wy_font_style;

typedef struct wy_text_style {
  uint32_t struct_size;
  wy_font font;
  float size;
  float line_height;
  wy_color color;
  int32_t align;
  int32_t wrap;
  float letter_spacing;
  /* Optional face-selection metadata used when `font` is 0. `font_family` is a
   * NUL-terminated UTF-8 OpenType family name; empty uses the default face's
   * family. `font_weight` is OS/2 usWeightClass 1..1000 (0 means default 400)
   * and `font_style` is wy_font_style. The closest available face in the
   * family is selected deterministically; an explicit `font` handle is always
   * authoritative and ignores these fields. */
  char font_family[WY_FONT_FAMILY_MAX];
  int32_t font_weight;
  int32_t font_style;
} wy_text_style;

/* Caret geometry is relative to the text layout origin (the first line's
 * left/top edge), not to a node's border box. x/y are logical units. */
typedef struct wy_text_caret {
  uint32_t struct_size;
  float x;
  float y;
  float height;
  int32_t line_index;
  int32_t byte_offset;
} wy_text_caret;

/* Text layout and font metrics returned by wy_text_measure. width/height are
 * the layout extents in logical units; line_height is the resolved line box
 * height; ascent/descent are the primary face metrics at the style font size;
 * baseline is the first-line baseline offset from the top of the text layout
 * box (0 when line_count is 0); line_count is the number of laid-out lines. */
typedef struct wy_text_metrics {
  uint32_t struct_size;
  int32_t line_count;
  float width;
  float height;
  float line_height;
  float ascent;
  float descent;
  float baseline;
  uint32_t reserved;
} wy_text_metrics;

#define WY_TEXT_METRICS_MIN_SIZE ((uint32_t)sizeof(wy_text_metrics))

typedef struct wy_stroke {
  uint32_t struct_size;
  float width;
  wy_color color;
  int32_t cap;
  int32_t join;
  float miter_limit;
  const float* dash; /* copied by wy_canvas_stroke */
  uint32_t dash_count;
  float dash_offset;
} wy_stroke;

typedef struct wy_config {
  uint32_t struct_size;
  int32_t width;  /* initial logical layout viewport at page zoom 1; capped at 8192 */
  int32_t height; /* initial logical layout viewport at page zoom 1; capped at 8192 */
  wy_renderer renderer;
  /* Default present mode for framework windows and surfaces. An explicit
   * window/surface present_mode overrides this value. */
  int32_t present_mode; /* wy_present_mode */
  /* When nonzero, a requested or AUTO GPU path may use the software backend
   * when the GPU backend is unavailable or cannot draw a frame. */
  uint8_t allow_software_fallback;
  uint8_t headless;
  const char* gpu_driver;
  float content_scale; /* 0/1 = 1x; physical device/DPI scale per logical unit */
  /* Optional frame-rate cap. 0 disables application pacing and leaves the
   * display/swapchain as the only clock. When nonzero, present sleeps only
   * until the next frame deadline; a blocking present that already consumed
   * the budget adds no extra sleep. */
  uint32_t max_fps;
  uint32_t raster_threads;
  /* Bound on submitted-but-incomplete GPU frames. 0 selects the default of 2;
   * valid explicit values are 1..3. The bound is applied to the GPU device.
   * VSYNC/DEFAULT present is display-paced and uses one effective frame in
   * flight; MAILBOX/IMMEDIATE use this configured bound for throughput. */
  uint8_t max_frames_in_flight;
  const char* font_dir;
  /* Optional adapter selection. NULL or "auto" uses the normal AUTO selection
   * order for the tier. An explicit unknown ID fails with WY_ERR_UNSUPPORTED. */
  const char* platform_id;
  const char* backend_id;
  /* wy_output_color_space; AUTO keeps SDR sRGB. */
  int32_t output_color_space;
} wy_config;

/* Presentation target supplied by the embedder. `native_window` and
 * `native_display` are opaque handles interpreted by the platform adapter
 * selected at context creation; they are never dereferenced by the core. */
typedef struct wy_surface_desc {
  uint32_t struct_size;
  void* native_window;  /* opaque embedder window handle; required for present */
  void* native_display; /* opaque embedder display handle; optional */
  int32_t width;
  int32_t height;
  /* wy_present_mode. DEFAULT inherits wy_config.present_mode. */
  int32_t present_mode;
} wy_surface_desc;

/* Sentinel selecting the primary monitor in wy_window_desc.display_index. */
#define WY_WINDOW_DISPLAY_PRIMARY 0xffffffffu

/* Generic window-backdrop field bits used by wy_window_backdrop_desc.flags,
 * wy_window_backdrop_state.* and wy_info.window_backdrop_capabilities. The
 * bits describe generic capabilities only; kit-specific material names and
 * recipes stay outside wenyi. */
enum {
  WY_WINDOW_BACKDROP_BLUR = 1u << 0,
  WY_WINDOW_BACKDROP_TINT = 1u << 1,
  WY_WINDOW_BACKDROP_NOISE = 1u << 2,
  WY_WINDOW_BACKDROP_DESATURATE = 1u << 3
};

/* Generic window backdrop request. `flags` selects requested fields; fields
 * not selected are ignored. blur_radius is in logical pixels (0..64),
 * noise_opacity and desaturate are 0..1. fallback_color is used as an opaque
 * deterministic composited background when the selected fields are unsupported
 * or suppressed by OS high contrast; alpha 0 selects opaque black. */
typedef struct wy_window_backdrop_desc {
  uint32_t struct_size;
  uint32_t flags; /* WY_WINDOW_BACKDROP_* */
  float blur_radius;
  wy_color tint;
  float noise_opacity;
  float desaturate;
  wy_color fallback_color;
} wy_window_backdrop_desc;

/* Resolved per-window backdrop activation/capability state. supported_flags is
 * the platform's native honored-field mask for this window (0 when unsupported);
 * active_flags are native fields actually honored; fallback_active means the
 * core composited the opaque fallback_color instead of a native backdrop. */
typedef struct wy_window_backdrop_state {
  uint32_t struct_size;
  uint32_t supported_flags;
  uint32_t requested_flags;
  uint32_t active_flags;
  uint8_t supported;
  uint8_t active;
  uint8_t native_active;
  uint8_t fallback_active;
  uint8_t high_contrast_disabled;
  uint8_t reserved[3];
  wy_color fallback_color;
} wy_window_backdrop_state;

/* Framework-owned top-level window. Applications create any number of windows
 * on one application context with wy_window_create(); no SDL/Win32/X11 handle
 * crosses the app ABI. All windows share the context's GPU device/backend,
 * fonts, theme, resource cache, clipboard/dialog routes and owner thread, while
 * each window owns its scene root, layout viewport, DPI/scale state, IME,
 * accessibility bridge, focus and presentation surface. Width/height are
 * logical client units. Framework windows are responsive: create, resize,
 * maximize/restore, fullscreen and DPI changes feed the current logical client
 * size into the window scene layout viewport through wy_context_resize. Use
 * percent/auto scene sizing to fill it; an application that pins a fixed design
 * size would be letterboxed by its own resize call, not by the framework window
 * path.
 *
 * The first window created on a context binds to the context's default scene
 * so the original single-window API keeps working. Every additional window gets
 * its own scene; retrieve it with wy_window_context() and build that window's UI
 * with the returned scene context. The context returned by wy_window_context()
 * is non-owning and becomes invalid when the window is destroyed. */
typedef struct wy_window_desc {
  uint32_t struct_size;
  const char* title; /* UTF-8; copied by wy_window_create */
  int32_t width;
  int32_t height;
  uint8_t resizable;
  uint8_t high_dpi;
  uint8_t hidden;
  uint8_t fullscreen;
  /* wy_present_mode. DEFAULT inherits wy_config.present_mode. */
  int32_t present_mode;
  /* Optional startup placement. display_index selects a monitor reported by
   * wy_context_get_display_info(), or WY_WINDOW_DISPLAY_PRIMARY. When
   * positioned is nonzero, x/y are the requested logical client origin.
   * centered ignores x/y and centers inside the target monitor work area.
   * fit_to_work_area scales width/height down so the client area fits the work
   * area (minus a small decoration margin). maximized starts the window
   * maximized after it is shown. */
  uint32_t display_index;
  int32_t x;
  int32_t y;
  uint8_t positioned;
  uint8_t centered;
  uint8_t fit_to_work_area;
  uint8_t maximized;
  /* Opt into a frameless native window with framework-drawn chrome. The app
   * draws a TitleBar in the client area; native hit-testing keeps resize edges,
   * drag/snap and the system menu working. 0 keeps the native titlebar. */
  uint8_t custom_chrome;
  /* Optional native owner window. The parent and child must belong to the same
   * application context and the parent must already be live. Closing the parent
   * detaches the child; it never destroys another independent window. */
  wy_window* parent;
  /* 1 marks the child as modal for the platform (requires parent). The
   * framework does not trap input itself; the native adapter owns modality. */
  uint8_t modal;
  /* Optional generic window backdrop request. flags == 0 disables it. */
  wy_window_backdrop_desc backdrop;
} wy_window_desc;

/* Custom-chrome hit-test region. Use wy_window_hit_test_chrome() with logical
 * client coordinates to distinguish client content, the draggable titlebar,
 * caption buttons and resize edges. */
typedef enum wy_window_chrome_region {
  WY_WINDOW_CHROME_CLIENT = 0,
  WY_WINDOW_CHROME_DRAG = 1,
  WY_WINDOW_CHROME_MINIMIZE = 2,
  WY_WINDOW_CHROME_MAXIMIZE = 3,
  WY_WINDOW_CHROME_CLOSE = 4,
  WY_WINDOW_CHROME_RESIZE_LEFT = 10,
  WY_WINDOW_CHROME_RESIZE_TOP = 11,
  WY_WINDOW_CHROME_RESIZE_RIGHT = 12,
  WY_WINDOW_CHROME_RESIZE_BOTTOM = 13,
  WY_WINDOW_CHROME_RESIZE_TOPLEFT = 14,
  WY_WINDOW_CHROME_RESIZE_TOPRIGHT = 15,
  WY_WINDOW_CHROME_RESIZE_BOTTOMLEFT = 16,
  WY_WINDOW_CHROME_RESIZE_BOTTOMRIGHT = 17
} wy_window_chrome_region;

/* Caption buttons included by a custom titlebar, in left-to-right order. */
enum {
  WY_TITLEBAR_BUTTON_MINIMIZE = 1u << 0,
  WY_TITLEBAR_BUTTON_MAXIMIZE = 1u << 1,
  WY_TITLEBAR_BUTTON_CLOSE = 1u << 2
};

/* Titlebar geometry shared by the framework TitleBar and native hit-testing.
 * All values are logical client units; the platform adapter scales them by the
 * window display scale. The top `titlebar_height` strip is draggable except for
 * the rightmost caption buttons (count derived from `caption_buttons`). */
typedef struct wy_window_chrome_metrics {
  uint32_t struct_size;
  float titlebar_height;
  float caption_button_width;
  uint32_t caption_buttons; /* WY_TITLEBAR_BUTTON_* mask, visual order. */
  float resize_border;
} wy_window_chrome_metrics;

/* One monitor reported by the selected platform adapter. bounds/work_area are
 * physical desktop pixels; scale maps logical window units to physical pixels. */
typedef struct wy_display_info {
  uint32_t struct_size;
  uint32_t index; /* stable index for this query, not a native display ID */
  uint8_t primary;
  wy_rect bounds;
  wy_rect work_area;
  float scale;
} wy_display_info;

/* Window lifecycle events returned by wy_window_poll_event(). Pointer, key,
 * text and IME events are still dispatched to the scene by that call. */
typedef enum wy_window_event_type {
  WY_WINDOW_EVENT_NONE = 0,
  WY_WINDOW_EVENT_QUIT = 1,
  WY_WINDOW_EVENT_CLOSE_REQUESTED = 2,
  WY_WINDOW_EVENT_MINIMIZED = 3,
  WY_WINDOW_EVENT_RESTORED = 4,
  WY_WINDOW_EVENT_MAXIMIZED = 5,
  WY_WINDOW_EVENT_FOCUS_GAINED = 6,
  WY_WINDOW_EVENT_FOCUS_LOST = 7,
  WY_WINDOW_EVENT_RESIZED = 8,
  WY_WINDOW_EVENT_DPI_CHANGED = 9,
  WY_WINDOW_EVENT_EXPOSED = 10,
  /* System theme/contrast/motion preference changed; query the theme route. */
  WY_WINDOW_EVENT_THEME_CHANGED = 11
} wy_window_event_type;

typedef struct wy_window_event {
  uint32_t struct_size;
  int32_t type; /* wy_window_event_type */
  int32_t width;
  int32_t height;
  float scale; /* monitor logical-to-physical content scale */
  double timestamp;
} wy_window_event;

/* Current window state. pixel_* is the native client size; logical_* is the
 * client size in logical window units and the source of the context layout
 * viewport before page zoom. scale is the combined device x page x pinch render
 * scale used to map layout coordinates to pixels; display_scale is the monitor
 * device/DPI scale (physical pixels per logical unit at page zoom 1). Page and
 * pinch zoom are queried through wy_context_get_scale_info. */
typedef struct wy_window_metrics {
  uint32_t struct_size;
  int32_t logical_width;
  int32_t logical_height;
  int32_t pixel_width;
  int32_t pixel_height;
  float scale;
  float display_scale;
  uint8_t minimized;
  uint8_t fullscreen;
  uint8_t focused;
  uint8_t visible;
  uint8_t maximized;
  /* Resolved generic window backdrop request/activation/capability state. */
  wy_window_backdrop_state backdrop;
} wy_window_metrics;

/* Scale model snapshot. `layout_*` is the reflowed layout viewport in layout
 * units; `physical_*` is the render target size in pixels. `device_scale` maps
 * layout units to physical pixels at page zoom 1, `page_zoom` reflows the
 * layout viewport, and `pinch_zoom` is transform-only. `render_scale` is the
 * product device_scale * page_zoom * pinch_zoom used by paint, hit testing, IME
 * and accessibility bounds. `layout_passes`/`layout_skips` count commits that
 * did or did not run LayoutTree. `scale_epoch` advances whenever the combined
 * scale or letterbox offset changes, so raster/tile caches can detect a new
 * scale key. `tile_cache_resets` counts structural tile-cache rebuilds. */
typedef struct wy_scale_info {
  uint32_t struct_size;
  int32_t layout_width;
  int32_t layout_height;
  int32_t physical_width;
  int32_t physical_height;
  float device_scale;
  float page_zoom;
  float pinch_zoom;
  float render_scale;
  float content_offset_x;
  float content_offset_y;
  uint64_t layout_passes;
  uint64_t layout_skips;
  uint64_t scale_epoch;
  uint64_t tile_cache_resets;
} wy_scale_info;

/* Receives every lifecycle event drained by wy_window_pump_events(). Return
 * nonzero to stop the pump after the current event. Input/IME events are still
 * dispatched to the scene before the callback runs. */
typedef int (*wy_window_event_fn)(void* user, const wy_window_event* event);

/* File-dialog filter. Patterns use the platform wildcard syntax, for example
 * "*.txt" or "*.png;*.jpg". Both strings are UTF-8 and are copied when the
 * dialog is requested. */
typedef struct wy_dialog_filter {
  uint32_t struct_size;
  const char* name;
  const char* pattern;
} wy_dialog_filter;

/* File open/save dialog description. `default_location` is a UTF-8 directory
 * for open dialogs or a full suggested file path for save dialogs. The dialog
 * is owned by the window and is presented natively. `allow_multiple` is valid
 * only for open dialogs. */
typedef struct wy_file_dialog_desc {
  uint32_t struct_size;
  const char* title;
  const char* default_location;
  const wy_dialog_filter* filters;
  uint32_t filter_count;
  uint8_t allow_multiple;
} wy_file_dialog_desc;

/* Async file-dialog completion. Runs on the UI thread from the event pump
 * (wy_window_poll_event / wy_window_pump_events / wy_context_poll_events).
 * `status` is WY_OK on completion, including user cancellation; a canceled
 * dialog reports path_count 0 and paths NULL. On an adapter/native error the
 * status is the failure status. Paths are UTF-8 and valid only during the
 * callback. The callback must not destroy the window synchronously. */
typedef void (*wy_file_dialog_fn)(void* user, wy_status status, const char* const* paths,
                                  uint32_t path_count);

/* Message-dialog severity flags. */
enum {
  WY_MESSAGE_DIALOG_ERROR = 1u << 0,
  WY_MESSAGE_DIALOG_WARNING = 1u << 1,
  WY_MESSAGE_DIALOG_INFORMATION = 1u << 2
};

/* Native message-dialog description. `buttons` holds button_count UTF-8
 * labels; when button_count is 0 a single "OK" button is used. The selected
 * button index is returned by wy_window_show_message_dialog. default_button and
 * cancel_button are indices into the supplied list, or -1 for none. */
typedef struct wy_message_dialog_desc {
  uint32_t struct_size;
  const char* title;
  const char* message;
  const char* const* buttons;
  uint32_t button_count;
  int32_t default_button;
  int32_t cancel_button;
  uint32_t flags; /* WY_MESSAGE_DIALOG_* */
} wy_message_dialog_desc;

typedef struct wy_info {
  uint32_t struct_size;
  wy_renderer renderer;
  const char* driver;
  const char* adapter;
  int32_t pixel_width;
  int32_t pixel_height;
  float display_scale;
  uint8_t hdr;
  /* Nonzero when acceleration was requested but software is serving frames
   * (GPU unavailable or a frame fell back to software). */
  uint8_t software_fallback;
  /* Selected adapter identifiers. Never NULL; "auto" is resolved before this
   * struct is filled. */
  const char* platform_id;
  const char* backend_id;
  /* Bitmask of wy_render_capability values supported by the selected backend
   * plus surface-negotiated bits (WY_RENDER_CAP_HDR10) for the attached
   * surface. Query after surface creation to see negotiated output support. */
  uint32_t capabilities;
  /* Resolved output color space (wy_output_color_space). */
  int32_t output_color_space;
  /* Bitmask of WY_INPUT_CAP_* input routes implemented by the selected
   * platform adapter. */
  uint32_t input_capabilities;
  /* Bitmask of WY_SERVICE_CAP_* OS service routes implemented by the selected
   * platform adapter (clipboard, drag/drop, native dialogs, system theme). */
  uint32_t service_capabilities;
  /* Last observed system theme. color_scheme is WY_COLOR_SCHEME_UNKNOWN until
   * wy_context_get_system_theme or a theme-change event refreshes it. */
  wy_system_theme system_theme;
  /* Bitmask of WY_FONT_CAP_* capabilities of the context font provider. */
  uint32_t font_capabilities;
  /* Bitmask of WY_WINDOW_BACKDROP_* fields the selected platform can honor
   * natively for its windows; 0 means core fallback colors only. */
  uint32_t window_backdrop_capabilities;
} wy_info;

/*
 * Per-frame stage evidence. `layout_us` and `paint_us` are always CPU commit
 * time. `raster_us` is CPU rasterization time for the software backend; it is
 * 0 on the GPU path because GPU execution is not a CPU stage. `encode_us`,
 * `submit_us` and `gpu_wait_us` are CPU time in those stages. `present_wait_us`
 * is blocking display/acquire wait and is never included in the other stages,
 * so `raster_us + encode_us + submit_us + gpu_wait_us` is CPU work and
 * `present_wait_us` is the display wait. `gpu_us` is a GPU timestamp duration
 * only when `gpu_timing_valid` is 1; GPU time may overlap the CPU stages and
 * must not be added to them. `timing_capabilities` is the wy_timing_capability
 * mask for this frame.
 */
typedef struct wy_frame_stats {
  uint32_t struct_size;
  uint64_t frame_index;
  uint32_t layout_us;
  uint32_t paint_us;
  uint32_t raster_us;
  uint32_t upload_us;
  uint32_t composite_us;
  uint32_t dirty_rects;
  uint32_t draw_calls;
  uint32_t instances;
  uint32_t triangles;
  uint8_t skipped;
  uint32_t tile_count;
  uint32_t tile_rasterized;
  uint32_t tile_cache_hits;
  uint32_t tile_cache_misses;
  /* Command x dirty-tile draw work: the number of tile-local draw operations a
   * tile compositor would issue for this frame. */
  uint32_t tile_draw_calls;
  /* CPU backend command encoding (damage analysis, frame compile, command
   * recording and uploads). 0 when the active path does not measure it. */
  uint32_t encode_us;
  /* CPU time inside backend submit calls. A blocking present wait is not part of
   * this stage. */
  uint32_t submit_us;
  /* CPU time blocked acquiring/presenting to the display or compositor. */
  uint32_t present_wait_us;
  /* CPU time blocked waiting for GPU completion on the capture/readback path.
   * Production present keeps this at 0. */
  uint32_t gpu_wait_us;
  /* GPU execution duration from backend timestamp queries; valid only when
   * gpu_timing_valid is 1. Overlaps CPU stages and is not additive with them. */
  uint32_t gpu_us;
  uint32_t timing_capabilities;
  uint8_t gpu_timing_valid;
  /* CPU time blocked inside backend command-buffer acquisition. This is device
   * or present-queue backpressure: it is not part of encode_us, submit_us or
   * present_wait_us, and a large value means the backend could not hand out a
   * recording slot within the frame budget. */
  uint32_t command_acquire_us;
  /* Tile blits issued to the swapchain by this present. Zero means the retained
   * full-frame target was presented with one blit. */
  uint32_t present_tile_blits;
  /* 1 when this frame reused the retained full-frame target, 0 when the target
   * was allocated or resized for this frame. */
  uint8_t frame_target_reused;
  /* GPU draw operations actually recorded by the frame compiler. Unlike
   * draw_calls (scene command count), this counts the path/glyph/layer draws
   * the backend submits, so text batching is directly observable. */
  uint32_t gpu_draw_calls;
  /* Text draws that sampled a glyph atlas page, glyphs emitted from atlas
   * entries during this frame, and large glyphs emitted through the path
   * pipeline instead of the atlas. */
  uint32_t glyph_atlas_draws;
  uint32_t glyph_atlas_glyphs;
  uint32_t glyph_path_draws;
  /* Retained per-layer/display-list raster cache activity for this frame.
   * `layer_cache_hits` counts layers re-composited from a retained texture
   * instead of rebuilding their subtree; `layer_cache_bytes`/`entries` describe
   * the bounded persistent cache after the frame. */
  uint32_t layer_cache_hits;
  uint32_t layer_cache_misses;
  uint32_t layer_cache_entries;
  uint64_t layer_cache_bytes;
} wy_frame_stats;

/*
 * Presentation and GPU-execution observability.
 *
 * The counters are cumulative for the context lifetime. A production present
 * path must keep present_readbacks and present_downloads at zero; those fields
 * make the no-readback contract machine-verifiable instead of an assumption.
 * capture/readback counters cover the explicit diagnostic path.
 */
typedef struct wy_present_stats {
  uint32_t struct_size;
  uint32_t present_attempts;
  uint32_t present_frames;
  uint32_t present_acquires;
  uint32_t present_waits;
  uint32_t present_submits;
  uint32_t present_readbacks;
  uint32_t present_downloads;
  uint32_t gpu_submits;
  uint32_t gpu_readbacks;
  uint32_t gpu_downloads;
  uint32_t frame_cache_hits;
  uint32_t frame_cache_misses;
  uint32_t device_lost_count;
  uint64_t damage_pixels;
  uint64_t rendered_pixels;
  /* Persistent GPU memory estimate: retained frame target, pooled effect
   * targets (layer/shadow/blur) and tile cache. */
  uint64_t gpu_memory_bytes;
  /* Persistent tile-cache bytes and the hard platform cap. */
  uint64_t tile_cache_bytes;
  uint64_t tile_cache_capacity_bytes;
  /* Number of UI-thread SDL_WaitForGPUIdle calls; production present keeps 0. */
  uint32_t gpu_idle_waits;
  /* Diagnostic tile-composition presents. Production SDR present uses one
   * retained full-frame blit and keeps this at zero. */
  uint32_t tile_presents;
  /* CPU presents through the platform software presentation path. Zero for a
   * GPU-presented context. */
  uint32_t software_presents;
  /* Negotiated wy_present_mode of the last successful present. */
  uint32_t present_mode;
  /* Active GPU frames-in-flight bound; 0 before the first GPU present. */
  uint32_t frames_in_flight_limit;
  /* Swapchain parameter changes (composition/present mode). A steady present
   * loop keeps this at the number of actual configuration changes, not one per
   * frame. */
  uint32_t present_configures;
  /* Present calls that slept for the max_fps deadline and the cumulative sleep
   * duration. VSYNC blocking is not counted as a pacing sleep. */
  uint32_t pacing_sleeps;
  uint64_t pacing_sleep_us;
  /* Cumulative CPU stage totals for successful presents. These stages are
   * measured independently: present_wait_us is display/acquire wait and is not
   * included in present_encode_us or present_submit_us. present_gpu_wait_us is
   * CPU wait for GPU completion and stays 0 on the production present path. */
  uint64_t present_encode_us;
  uint64_t present_submit_us;
  uint64_t present_wait_us;
  uint64_t present_gpu_wait_us;
  /* wy_timing_capability mask of the last successful present path. */
  uint32_t timing_capabilities;
  /* Cumulative CPU time blocked acquiring backend command buffers. This is
   * device/present-queue backpressure and is not included in
   * present_encode_us or present_submit_us. */
  uint64_t present_command_acquire_us;
  /* Cumulative tile blits issued by tile-composed presents and the number of
   * presents that used one retained full-frame blit instead. */
  uint64_t present_tile_blits;
  uint32_t present_fullframe_presents;
  /* Retained full-frame target allocations and reuses. A steady present loop
   * must keep allocations at the resize count and grow reuses instead. */
  uint32_t frame_target_allocations;
  uint32_t frame_target_reuses;
  /* Largest single-present stage values observed, so a tail spike is visible
   * without recomputing percentiles from per-frame samples. */
  uint32_t present_encode_max_us;
  uint32_t present_submit_max_us;
  uint32_t present_wait_max_us;
  uint32_t present_command_acquire_max_us;
  /* Persistent vertex/segment stream-buffer allocations and slot reuses. A
   * steady present loop must stop allocating after warmup. */
  uint32_t stream_buffer_allocations;
  uint64_t stream_buffer_reuses;
  /* Bounded effect-target texture allocations and pool reuses. A steady scene
   * must reuse pooled targets instead of recreating them per damage size. */
  uint32_t transient_target_allocations;
  uint64_t transient_target_reuses;
  /* Retained path-geometry cache hits and misses for unchanged commands. */
  uint64_t path_geometry_cache_hits;
  uint64_t path_geometry_cache_misses;
  /* Cumulative R8 glyph-atlas uploads and per-glyph texture fallbacks, plus the
   * current persistent atlas size and packed entry/page counts. */
  uint64_t glyph_atlas_uploads;
  uint64_t glyph_atlas_fallbacks;
  uint64_t glyph_atlas_bytes;
  uint32_t glyph_atlas_pages;
  uint32_t glyph_atlas_entries;
  /* Cumulative retained layer/display-list raster cache hits, misses and
   * evictions, plus the current persistent cache size and entry count. */
  uint64_t layer_cache_hits;
  uint64_t layer_cache_misses;
  uint64_t layer_cache_evictions;
  uint64_t layer_cache_bytes;
  uint32_t layer_cache_entries;
} wy_present_stats;

typedef struct wy_canvas_desc {
  uint32_t struct_size;
  wy_style style;
  uint8_t antialias; /* 0=auto, 1=on; AA is enabled by default for all 2D primitives */
} wy_canvas_desc;

typedef struct wy_camera {
  uint32_t struct_size;
  int32_t projection;
  float position[3];
  float target[3];
  float up[3];
  float fov_y_degrees;
  float ortho_height;
  float near_z;
  float far_z;
} wy_camera;

typedef struct wy_vertex {
  float position[3];
  float normal[3];
  float uv[2];
} wy_vertex;

typedef struct wy_mesh_desc {
  uint32_t struct_size;
  const wy_vertex* vertices;
  uint32_t vertex_count;
  const uint32_t* indices;
  uint32_t index_count;
} wy_mesh_desc;

typedef struct wy_texture_desc {
  uint32_t struct_size;
  const void* pixels;
  uint32_t width;  /* current limit: 8192 */
  uint32_t height; /* current limit: 8192 */
  uint32_t stride;
  int32_t format;
} wy_texture_desc;

typedef struct wy_material_desc {
  uint32_t struct_size;
  int32_t model;
  wy_color base_color;
  wy_texture base_texture;
  uint8_t cull_backfaces;
} wy_material_desc;

typedef struct wy_instance_desc {
  uint32_t struct_size;
  wy_mesh mesh;
  wy_material material;
  float transform[16]; /* column-major */
} wy_instance_desc;

typedef struct wy_view3d_desc {
  uint32_t struct_size;
  wy_style style;
  wy_camera camera;
  wy_color clear_color;
  uint8_t msaa;
  uint8_t depth;
  uint8_t continuous;
  float render_scale;
} wy_view3d_desc;

/// Returns major<<16 | minor<<8 | patch.
WY_API uint32_t wy_version(void);

/// Initializes defaults; title points to a static "wenyi" string.
WY_API void wy_config_init(wy_config* config);
/// Initializes a surface descriptor with the backend default present mode and
/// no native handle.
WY_API void wy_surface_desc_init(wy_surface_desc* desc);
/// Creates a GPU presentation surface from a platform-native window handle.
WY_API wy_surface* wy_surface_create(wy_context* ctx, const wy_surface_desc* desc);
/// Creates a GPU presentation surface and reports the exact failure status.
/// An unavailable explicit output color space returns WY_ERR_UNSUPPORTED.
WY_API wy_status wy_surface_create_ex(wy_context* ctx, const wy_surface_desc* desc,
                                      wy_surface** out);
/// Updates the logical presentation size and commits a resize.
WY_API wy_status wy_surface_resize(wy_surface* surface, int32_t width, int32_t height);
/// Presents the last committed frame without synchronous readback.
WY_API wy_status wy_present(wy_context* ctx, wy_surface* surface);
/// Queries whether the attached surface can use `mode` (wy_present_mode)
/// without changing the active mode. Explicit unsupported modes report
/// supported=0 with WY_OK; an invalid mode is WY_ERR_INVALID_ARGUMENT.
WY_API wy_status wy_surface_query_present_mode(wy_surface* surface, int32_t mode,
                                               uint8_t* out_supported);
/// Reports the negotiated wy_present_mode of an attached surface.
WY_API wy_status wy_surface_get_present_mode(wy_surface* surface, int32_t* out_mode);
/// Detaches and destroys a presentation surface. Must precede context destroy.
WY_API void wy_surface_destroy(wy_surface* surface);
/// Initializes a window descriptor with a 800x600 resizable window, the backend
/// default present mode, centered on the primary monitor.
WY_API void wy_window_desc_init(wy_window_desc* desc);
/// Returns the monitor count from the selected platform adapter, or 0 when the
/// context has no display support. May initialize the platform adapter.
WY_API uint32_t wy_context_get_display_count(wy_context* ctx);
/// Fills one monitor's bounds/work area/scale. Returns WY_ERR_INVALID_ARGUMENT
/// for an out-of-range index.
WY_API wy_status wy_context_get_display_info(wy_context* ctx, uint32_t index, wy_display_info* out);
/// Creates the framework-owned top-level window and its presentation surface.
/// A context can own one window; create another context for a second window.
/// The window owns responsive layout: its logical client size is applied to the
/// context on creation and every resize/maximize/restore/fullscreen/DPI event.
/// Returns WY_ERR_UNSUPPORTED when the selected platform cannot create windows.
WY_API wy_status wy_window_create(wy_context* ctx, const wy_window_desc* desc, wy_window** out);
/// Destroys a framework window and detaches its surface. Safe on NULL. A
/// window must not outlive its context; wy_context_destroy also closes the
/// context's remaining window.
WY_API void wy_window_destroy(wy_window* window);
/// Shows or hides the window without destroying its surface.
WY_API wy_status wy_window_show(wy_window* window, uint8_t show);
/// Replaces the native window title. The title is copied.
WY_API wy_status wy_window_set_title(wy_window* window, const char* title);
/// Requests a new logical client size. The platform may round the native size;
/// a WY_WINDOW_EVENT_RESIZED event reports the final pixel size.
WY_API wy_status wy_window_resize(wy_window* window, int32_t width, int32_t height);
/// Minimizes, restores, maximizes, or toggles fullscreen for the window.
WY_API wy_status wy_window_minimize(wy_window* window);
WY_API wy_status wy_window_restore(wy_window* window);
WY_API wy_status wy_window_maximize(wy_window* window);
WY_API wy_status wy_window_set_fullscreen(wy_window* window, uint8_t fullscreen);
/* Window-scoped page/pinch zoom. Page zoom reflows the layout viewport inside
 * the unchanged physical client area; pinch zoom is transform-only. Both must be
 * finite values in [0.1, 8.0]; equal values are idempotent. */
WY_API wy_status wy_window_set_page_zoom(wy_window* window, float zoom);
WY_API wy_status wy_window_set_pinch_zoom(wy_window* window, float zoom);
/// Sets the window cursor shape (wy_cursor_shape). Returns WY_ERR_UNSUPPORTED
/// when the selected platform adapter has no cursor route.
WY_API wy_status wy_window_set_cursor(wy_window* window, int32_t shape);
/// Enables or disables pointer capture for the window, so drags outside the
/// client area keep reporting to this window. Returns WY_ERR_UNSUPPORTED when
/// the selected platform adapter has no capture route.
WY_API wy_status wy_window_set_pointer_capture(wy_window* window, uint8_t enabled);
/// Opts this window into the platform native accessibility bridge (Windows UIA
/// in the current implementation). The bridge is per window and lives until
/// disabled or the window/context is destroyed; every semantic-tree, focus,
/// action, resize, DPI and lifecycle update is forwarded. Returns
/// WY_ERR_UNSUPPORTED when the selected adapter has no native bridge. Must be
/// called on the UI thread.
WY_API wy_status wy_window_set_a11y_enabled(wy_window* window, uint8_t enabled);
/// Fills logical/pixel size, fit scale, visibility and maximized state.
WY_API wy_status wy_window_get_metrics(wy_window* window, wy_window_metrics* out);
/// Queries present-mode support for the framework window's surface without
/// changing the active mode.
WY_API wy_status wy_window_query_present_mode(wy_window* window, int32_t mode,
                                              uint8_t* out_supported);
/// Reports the negotiated wy_present_mode of the framework window's surface.
WY_API wy_status wy_window_get_present_mode(wy_window* window, int32_t* out_mode);
/// Reports the monitor currently containing the window.
WY_API wy_status wy_window_get_display(wy_window* window, wy_display_info* out);
/// Returns the window-scoped scene context for node creation, mutation,
/// commit, capture and debug dumps. The first window returns the application
/// context itself; later windows return a non-owning scene view that shares the
/// application runtime. The pointer is valid until the window is destroyed.
WY_API wy_context* wy_window_context(wy_window* window);
/// Returns the root of this window's retained scene. Use it with the window's
/// scene context (wy_window_context).
WY_API wy_node wy_window_root(wy_window* window);
/// Commits the window's own scene. Equivalent to
/// wy_context_commit(wy_window_context(window), flags).
WY_API wy_frame_id wy_window_commit(wy_window* window, uint32_t flags);
/// Runs one commit opportunity for this window (the window-scoped form of
/// wy_context_frame).
WY_API wy_status wy_window_frame(wy_window* window, double dt);
/// Requests a frame for this window only. Other windows keep their own state.
WY_API void wy_window_request_frame(wy_window* window);
/// Returns 1 when the window has dirty content or a pending frame request.
WY_API uint8_t wy_window_needs_frame(wy_window* window);
/// Presents this window's last committed frame to its own surface. Commits
/// first when the scene is dirty or a frame was requested.
WY_API wy_status wy_window_present(wy_window* window);
/// Returns this window's scale model (layout, physical size, DPI, zooms).
WY_API wy_status wy_window_get_scale_info(wy_window* window, wy_scale_info* out);
/// Returns the last frame's stage/paint statistics for this window.
WY_API wy_status wy_window_get_frame_stats(wy_window* window, wy_frame_stats* out);
/// Returns cumulative present statistics for this window.
WY_API wy_status wy_window_get_present_stats(wy_window* window, wy_present_stats* out);
/// Returns the window's damage rectangles; writes up to capacity and returns
/// the total count.
WY_API uint32_t wy_window_get_damage_rects(wy_window* window, wy_rect* out, uint32_t capacity);
/// Enables or disables frameless native chrome at runtime. Opting in requires a
/// platform adapter with custom-chrome support; otherwise the call reports
/// WY_ERR_UNSUPPORTED and leaves the native titlebar in place.
WY_API wy_status wy_window_set_custom_chrome(wy_window* window, uint8_t enabled);
/// Reports 1 when this window currently uses custom chrome.
WY_API uint8_t wy_window_get_custom_chrome(wy_window* window);
/// Initializes custom-chrome metrics to a 36 px bar, three 46 px caption
/// buttons (minimize/maximize/close) and a 6 px resize border.
WY_API void wy_window_chrome_metrics_init(wy_window_chrome_metrics* metrics);
/// Publishes titlebar geometry to the native hit-test route. The metrics are
/// also kept for wy_window_hit_test_chrome even when the platform has no native
/// custom-chrome route. Returns WY_ERR_UNSUPPORTED when the native hit-test
/// route is unavailable.
WY_API wy_status wy_window_set_chrome_metrics(wy_window* window,
                                              const wy_window_chrome_metrics* metrics);
/// Classifies a logical client point for custom chrome. `out_region` receives a
/// wy_window_chrome_region value. Returns WY_ERR_INVALID_STATE when custom
/// chrome is not enabled.
WY_API wy_status wy_window_hit_test_chrome(wy_window* window, float x, float y,
                                           int32_t* out_region);
/// Starts a native window move from the current pointer position. Used by a
/// fallback titlebar on platforms without native hit-test dragging; returns
/// WY_ERR_UNSUPPORTED when the adapter has no drag route.
WY_API wy_status wy_window_begin_drag(wy_window* window);
/// Shows the native system menu at a logical client point.
WY_API wy_status wy_window_show_system_menu(wy_window* window, int32_t x, int32_t y);
/// Requests close-requested delivery through the next poll/pump. The app may
/// ignore it; wy_window_destroy closes immediately.
WY_API wy_status wy_window_request_close(wy_window* window);
/// Raises and focuses this window. Returns WY_ERR_UNSUPPORTED when the adapter
/// has no focus/raise route.
WY_API wy_status wy_window_focus(wy_window* window);
/// Raises this window in the native z-order without changing focus.
WY_API wy_status wy_window_raise(wy_window* window);
/// Sets or clears the native owner window. The parent must be a live window of
/// the same application context. Returns WY_ERR_UNSUPPORTED when the adapter
/// has no parent route.
WY_API wy_status wy_window_set_parent(wy_window* window, wy_window* parent);
/// Sets native modal state; requires a parent. Returns WY_ERR_UNSUPPORTED when
/// the adapter has no modal route.
WY_API wy_status wy_window_set_modal(wy_window* window, uint8_t modal);
/// Requests a native open-file dialog owned by the window. Returns immediately;
/// the callback runs on the UI thread from the event pump. Only one file dialog
/// may be pending per window. Returns WY_ERR_UNSUPPORTED when the adapter has no
/// native dialog route. `desc` and its strings are copied.
WY_API wy_status wy_window_open_file_dialog(wy_window* window, const wy_file_dialog_desc* desc,
                                            wy_file_dialog_fn fn, void* user);
/// Requests a native save-file dialog; same async contract as the open dialog.
WY_API wy_status wy_window_save_file_dialog(wy_window* window, const wy_file_dialog_desc* desc,
                                            wy_file_dialog_fn fn, void* user);
/// Shows a native message dialog synchronously. Blocks the calling UI thread
/// until the user dismisses it, then returns the selected button index. The
/// window is the native owner. Returns WY_ERR_UNSUPPORTED when the adapter has
/// no native dialog route.
WY_API wy_status wy_window_show_message_dialog(wy_window* window,
                                               const wy_message_dialog_desc* desc,
                                               int32_t* out_button);
/// Drains pending platform events for this window. Input events are dispatched
/// to the scene; the first lifecycle event is returned. An empty queue returns
/// WY_OK with type WY_WINDOW_EVENT_NONE.
WY_API wy_status wy_window_poll_event(wy_window* window, wy_window_event* out);
/// Drains every pending lifecycle event, invoking fn for each one. This is the
/// preferred framework-window loop: it uses the same input/IME dispatch path as
/// wy_window_poll_event. Returns WY_OK; fn may be NULL to discard events.
WY_API wy_status wy_window_pump_events(wy_window* window, wy_window_event_fn fn, void* user);
/// Presents the last committed frame to the window bound by wy_window_create.
/// Uses GPU present when available and the platform software present path
/// otherwise. Returns WY_ERR_INVALID_STATE when the context has no window.
WY_API wy_status wy_context_present(wy_context* ctx);
/// Returns the number of live framework windows owned by the application.
WY_API uint32_t wy_context_get_window_count(wy_context* ctx);
/// Returns a borrowed window handle by index in creation order, or NULL when
/// the index is out of range. The handle is owned by the context.
WY_API wy_window* wy_context_get_window(wy_context* ctx, uint32_t index);
/// Requests application shutdown. The flag is reported by
/// wy_context_should_quit(); window event pumps still deliver their queued
/// lifecycle events.
WY_API void wy_context_request_quit(wy_context* ctx);
/// Returns 1 after an explicit quit request, a platform quit event, or when the
/// last live window is destroyed. Creating a new window clears the flag.
WY_API uint8_t wy_context_should_quit(wy_context* ctx);
/// Initializes a default border-box style. The exported symbol writes only the
/// minimum legacy 268-byte layout so old binaries never overrun old objects;
/// current source calls expand to a size-aware inline initializer.
WY_API void wy_style_init(wy_style* style);
/// Initializes a default 16px text style.
WY_API void wy_text_style_init(wy_text_style* style);
/// Initializes a canvas descriptor with a default style.
WY_API void wy_canvas_desc_init(wy_canvas_desc* desc);

/* Explicitly-sized style/canvas initializers. Callers with legacy buffers may
 * pass their declared historical size; fields outside the requested size are
 * never written. */
static inline void wy_style_init_for_size(wy_style* style, uint32_t bytes) {
  if (style == NULL || bytes < 268u) {
    return;
  }
  if (bytes > (uint32_t)sizeof(wy_style)) {
    bytes = (uint32_t)sizeof(wy_style);
  }
  memset(style, 0, bytes);
  style->struct_size = bytes;
  style->display = WY_DISPLAY_BLOCK;
  style->position = WY_POSITION_RELATIVE;
  style->box_sizing = WY_BOX_BORDER_BOX;
  style->width.kind = WY_LENGTH_AUTO;
  style->width.value = 0.0f;
  style->height.kind = WY_LENGTH_AUTO;
  style->height.value = 0.0f;
  style->left.kind = WY_LENGTH_AUTO;
  style->left.value = 0.0f;
  style->top.kind = WY_LENGTH_AUTO;
  style->top.value = 0.0f;
  style->right.kind = WY_LENGTH_AUTO;
  style->right.value = 0.0f;
  style->bottom.kind = WY_LENGTH_AUTO;
  style->bottom.value = 0.0f;
  style->min_width.kind = WY_LENGTH_AUTO;
  style->min_width.value = 0.0f;
  style->min_height.kind = WY_LENGTH_AUTO;
  style->min_height.value = 0.0f;
  style->max_width.kind = WY_LENGTH_AUTO;
  style->max_width.value = 0.0f;
  style->max_height.kind = WY_LENGTH_AUTO;
  style->max_height.value = 0.0f;
  style->flex_basis.kind = WY_LENGTH_AUTO;
  style->flex_basis.value = 0.0f;
  style->flex_shrink = 1.0f;
  style->align_items = WY_ALIGN_STRETCH;
  style->align_self = WY_ALIGN_AUTO;
  style->justify_content = WY_JUSTIFY_START;
  style->gap = -0.0f;
  style->overflow_x = WY_OVERFLOW_VISIBLE;
  style->overflow_y = WY_OVERFLOW_VISIBLE;
  style->opacity = 1.0f;
  style->transform[0] = 1.0f;
  style->transform[3] = 1.0f;
  style->blend_mode = WY_BLEND_SRC_OVER;
  style->blur_radius = 0.0f;
  style->shadow_color.r = 0;
  style->shadow_color.g = 0;
  style->shadow_color.b = 0;
  style->shadow_color.a = 0;
  style->shadow_offset_x = 0.0f;
  style->shadow_offset_y = 0.0f;
  style->shadow_blur = 0.0f;
}

static inline void wy_canvas_desc_init_for_size(wy_canvas_desc* desc, uint32_t bytes) {
  if (desc == NULL || bytes < 276u) {
    return;
  }
  if (bytes > (uint32_t)sizeof(wy_canvas_desc)) {
    bytes = (uint32_t)sizeof(wy_canvas_desc);
  }
  memset(desc, 0, bytes);
  desc->struct_size = bytes;
  const uint32_t style_bytes =
      (uint32_t)sizeof(wy_style) - ((uint32_t)sizeof(wy_canvas_desc) - bytes);
  wy_style* embedded_style = (wy_style*)(void*)((uint8_t*)desc + offsetof(wy_canvas_desc, style));
  wy_style_init_for_size(embedded_style, style_bytes);
  const uint32_t antialias_offset =
      bytes - ((uint32_t)sizeof(wy_canvas_desc) - (uint32_t)offsetof(wy_canvas_desc, antialias));
  if (antialias_offset < bytes) {
    ((uint8_t*)desc)[antialias_offset] = 1;
  }
}

static inline void wy_style_set_opacity(wy_style* style, float opacity) {
  if (style == NULL) {
    return;
  }
  style->opacity = opacity;
  style->transition_flags |= WY_STYLE_FLAG_OPACITY_EXPLICIT;
}

#if defined(__GNUC__) || defined(__clang__)
#define WY_WENYI_HAS_OBJECT_SIZE 1
#define WY_WENYI_OBJECT_SIZE_SIZE(expr) __builtin_object_size((expr), 1)
#else
#define WY_WENYI_HAS_OBJECT_SIZE 0
#define WY_WENYI_OBJECT_SIZE_SIZE(expr) ((size_t)-1)
#endif

static inline uint32_t wy_effective_size_for_known(size_t known, uint32_t current,
                                                   uint32_t legacy) {
  if (known != (size_t)-1 && known != 0) {
    if (known == (size_t)current || known >= (size_t)current + 32u) {
      return current;
    }
    return legacy;
  }
#if WY_WENYI_HAS_OBJECT_SIZE
  return legacy;
#else
  return current;
#endif
}

static inline uint32_t wy_effective_size_current_default(size_t known, uint32_t current,
                                                         uint32_t legacy) {
  if (known != (size_t)-1 && known != 0) {
    if (known == (size_t)current || known >= (size_t)current + 32u) {
      return current;
    }
    return legacy;
  }
  return current;
}

/* Source-compatible size-aware initialization macros. Taking the address (for
 * example resolving the exported symbol from an old binary) does not expand.
 * When the object size is unknown, style/canvas default to the legacy minimal
 * layout on object-size-capable toolchains and current layout without
 * object-size support; window/output/view3d macros default to current layout.
 * Explicit historical layouts use the exported legacy-safe symbols or the
 * matching *_for_size helpers. */
#define wy_style_init(style)                                                                    \
  wy_style_init_for_size((style), wy_effective_size_for_known(WY_WENYI_OBJECT_SIZE_SIZE(style), \
                                                              (uint32_t)sizeof(wy_style), 268u))
#define wy_canvas_desc_init(desc)                                          \
  wy_canvas_desc_init_for_size(                                            \
      (desc), wy_effective_size_for_known(WY_WENYI_OBJECT_SIZE_SIZE(desc), \
                                          (uint32_t)sizeof(wy_canvas_desc), 276u))
/// Initializes a texture descriptor with RGBA8_UNORM.
WY_API void wy_texture_desc_init(wy_texture_desc* desc);

/// Creates a context. Copies title/gpu_driver/font_dir/platform_id/backend_id;
/// returns NULL on invalid config or a missing explicit adapter.
WY_API wy_context* wy_context_create(const wy_config* config);
/// Creates a context and reports the exact failure status. On failure *out is
/// NULL. Missing explicit platform/backend IDs return WY_ERR_UNSUPPORTED.
WY_API wy_status wy_context_create_ex(const wy_config* config, wy_context** out);
/// Destroys the context and all resources it owns.
WY_API void wy_context_destroy(wy_context* ctx);
/// Runs one commit opportunity; it does not pump platform events. Use
/// wy_window_pump_events for the framework window event loop.
WY_API wy_status wy_context_run(wy_context* ctx);
/// Convenience commit wrapper; dt is currently ignored.
WY_API wy_status wy_context_frame(wy_context* ctx, double dt);
/// Builds and enqueues a frame snapshot; returns 0 when no frame was produced.
WY_API wy_frame_id wy_context_commit(wy_context* ctx, uint32_t flags);
/// Updates the logical layout viewport (at page zoom 1), physical output size,
/// and device scale without recreating the scene tree. `content_scale` is the
/// physical device/DPI scale; page and pinch zoom are separate state. Content is
/// centered and letterboxed by the core. A DPI-only change with the same
/// reflowed layout viewport keeps the retained layout.
WY_API wy_status wy_context_resize(wy_context* ctx, int32_t logical_width, int32_t logical_height,
                                   int32_t pixel_width, int32_t pixel_height, float content_scale);
/* Page zoom reflows: the effective layout viewport is
 * wy_context_resize/config logical size divided by page_zoom. Text rewrap,
 * scroll ranges and node geometry therefore update, while the physical render
 * target and DPI device scale do not. 1.0 is neutral. */
WY_API wy_status wy_context_set_page_zoom(wy_context* ctx, float zoom);
WY_API float wy_context_get_page_zoom(wy_context* ctx);
/* Pinch zoom is transform-only: layout, text wrapping, scroll ranges and
 * hit-test geometry are unchanged. Paint, pointer mapping, IME geometry and
 * accessibility bounds multiply by the extra scale about the layout origin. */
WY_API wy_status wy_context_set_pinch_zoom(wy_context* ctx, float zoom);
WY_API float wy_context_get_pinch_zoom(wy_context* ctx);
/// Fills the independent layout/device/page/pinch scale snapshot plus cumulative
/// layout-pass and tile-cache-reset evidence counters.
WY_API wy_status wy_context_get_scale_info(wy_context* ctx, wy_scale_info* out);
/// Requests a future commit opportunity; does not render by itself. An
/// owner-thread call sets the pending frame request. A call from another thread
/// only wakes an owner blocked in wy_context_wait_idle and never mutates scene
/// state or requests a commit.
WY_API void wy_context_request_frame(wy_context* ctx);
/// Waits up to timeout_ms for native owner-thread events or other pending work.
/// Returns WY_OK when an event arrives, the wait times out, or the context has
/// no native window wait route.
WY_API wy_status wy_context_wait_idle(wy_context* ctx, uint32_t timeout_ms);
/// Returns the last error text owned by the context (valid until the next error).
WY_API const char* wy_context_last_error(wy_context* ctx);
/// Returns the root node handle.
WY_API wy_node wy_context_root(wy_context* ctx);
/// Fills wy_info, including the selected platform_id/backend_id. The returned
/// string pointers are owned by the context and remain valid until destroy.
WY_API wy_status wy_context_get_info(wy_context* ctx, wy_info* out);
/// Queries the selected adapter for light/dark/high-contrast/reduced-motion.
/// Explicitly initializes the platform route; returns WY_ERR_UNSUPPORTED when
/// the adapter declares no system-theme capability.
WY_API wy_status wy_context_get_system_theme(wy_context* ctx, wy_system_theme* out);
/// Fills frame statistics for the last committed frame.
WY_API wy_status wy_context_get_frame_stats(wy_context* ctx, wy_frame_stats* out);
/// Copies cumulative presentation/GPU counters. Call wy_present_stats_init first.
WY_API wy_status wy_context_get_present_stats(wy_context* ctx, wy_present_stats* out);
/// Copies the damage rectangles produced by the last software rasterization.
/// Returns the total number of rectangles; when capacity is smaller than the
/// total, only the first `capacity` rectangles are written. Pass null/0 to query.
WY_API uint32_t wy_context_get_damage_rects(wy_context* ctx, wy_rect* out, uint32_t capacity);
/// Returns UTF-8 bytes and size; valid until wy_buffer_release.
WY_API const char* wy_buffer_data(wy_buffer* buffer, uint32_t* size);
/// Releases a buffer returned by a diagnostics dump or clipboard read.
WY_API void wy_buffer_release(wy_buffer* buffer);
/// Returns the topmost enabled/visible node under the point, or 0.
WY_API wy_node wy_context_hit_test(wy_context* ctx, float x, float y);
/// Registers a typed event callback on a node; callbacks run on the UI thread.
WY_API wy_status wy_node_on_event(wy_context* ctx, wy_node node, uint32_t event_mask,
                                  wy_event_fn fn, void* user);
/// Requests IME candidate/composition placement for the focused text input.
/// `rect` is the caret/text rectangle in scene logical coordinates and
/// `caret_x` is the caret X offset from `rect.x`, also in scene logical units.
/// The framework maps both through the letterbox offset, scene scale and
/// monitor/window scale before calling the platform adapter. A context without
/// a native surface is a no-op. Returns WY_ERR_INVALID_ARGUMENT for
/// non-finite/negative rectangles or a non-finite caret offset.
WY_API wy_status wy_context_set_ime_area(wy_context* ctx, wy_rect rect, float caret_x);
/// Copies the UTF-8 system clipboard text into a caller-released buffer. An
/// empty clipboard succeeds with an empty buffer. Returns WY_ERR_UNSUPPORTED
/// when the selected platform adapter has no clipboard route.
WY_API wy_status wy_context_clipboard_read_text(wy_context* ctx, wy_buffer** out);
/// Replaces the system clipboard with UTF-8 text. The input is copied. Returns
/// WY_ERR_UNSUPPORTED when the selected platform adapter has no clipboard route.
WY_API wy_status wy_context_clipboard_write_text(wy_context* ctx, const char* utf8, uint32_t len);
/// Drains pending platform events and dispatches them to the focused/hit node.
/// A framework window should use wy_window_poll_event instead, which uses the
/// same native queue and also reports lifecycle events. Returns
/// WY_ERR_INVALID_HANDLE for a null context.
WY_API wy_status wy_context_poll_events(wy_context* ctx);

/// Creates a Box node; style may be NULL for defaults. Returns 0 on failure.
WY_API wy_node wy_box_create(wy_context* ctx, wy_node parent, const wy_style* style);
/// Creates a Text node; text is copied. Returns 0 on failure.
WY_API wy_node wy_text_create(wy_context* ctx, wy_node parent, const char* utf8, uint32_t len,
                              const wy_text_style* text_style);

/// Returns the caret geometry for a byte offset in the same text-layout
/// coordinate space used by Text nodes. `style` may be NULL for the default
/// style. `max_width == 0` means no wrapping. The byte offset is clamped to
/// [0, len]. Out is cleared on failure.
WY_API wy_status wy_text_caret_at(wy_context* ctx, const char* utf8, uint32_t len,
                                  const wy_text_style* style, float max_width, int32_t wrap,
                                  int32_t byte_offset, wy_text_caret* out);
/// Returns the byte offset nearest to a layout-space point. This is the
/// inverse of wy_text_caret_at and is intended for pointer caret hit-testing.
WY_API wy_status wy_text_offset_at(wy_context* ctx, const char* utf8, uint32_t len,
                                   const wy_text_style* style, float max_width, int32_t wrap,
                                   float x, float y, int32_t* out_byte_offset);
/// Measures UTF-8 text with the same deterministic layout used by Text nodes
/// and wy_text_caret_at. `style` may be NULL for the default 16px style; its
/// wrap field is ignored in favor of the explicit `wrap` argument (0 = no
/// wrap, 1 = word/ICU line breaking, 2 = character breaking). `max_width == 0`
/// means unconstrained; max_width > 0 constrains wrapped lines. On success out
/// receives layout width/height, resolved line_height, primary-face
/// ascent/descent, first-line baseline offset and line_count (0 for empty
/// text). out->struct_size may be 0 for the current layout or at least
/// WY_TEXT_METRICS_MIN_SIZE; out is cleared on failure.
WY_API wy_status wy_text_measure(wy_context* ctx, const char* utf8, uint32_t len,
                                 const wy_text_style* style, float max_width, int32_t wrap,
                                 wy_text_metrics* out);
/// Creates a Canvas node; desc may be NULL for defaults. Returns 0 on failure.
WY_API wy_node wy_canvas_create(wy_context* ctx, wy_node parent, const wy_canvas_desc* desc);
/// Creates an Image node referencing an existing texture. Returns 0 on failure.
WY_API wy_node wy_image_node_create(wy_context* ctx, wy_node parent, wy_texture texture,
                                    wy_rect src, uint8_t fit);

/// Text styles may request a family, weight and slant when `font` is 0. The
/// runtime resolves the closest loaded or provider-discovered face by OpenType
/// family name (case-insensitive), weight (1..1000) and wy_font_style, then
/// uses that face as the primary face of the existing fallback chain. Missing
/// families fall back to the context default face.
/// Returns a handle for the embedded default font (0 is also accepted as "default").
WY_API wy_font wy_font_default(wy_context* ctx);
/// Loads a copied TTF/OTF face. Returns 0 on invalid data or load failure.
WY_API wy_font wy_font_load(wy_context* ctx, const void* data, uint64_t size);
/// Releases a font handle; text using it falls back to the embedded/default face.
WY_API void wy_font_release(wy_context* ctx, wy_font font);
/// Copies texture pixels; returns 0 on invalid size/format/stride or allocation failure.
WY_API wy_texture wy_texture_create(wy_context* ctx, const wy_texture_desc* desc);
/// Releases a texture handle.
WY_API void wy_texture_release(wy_context* ctx, wy_texture texture);

/// Replaces a node style; validates enum ranges, lengths, and finite floats.
WY_API wy_status wy_node_set_style(wy_context* ctx, wy_node node, const wy_style* style);
/// Replaces text; copied. len may be 0; utf8 may be NULL only when len is 0.
WY_API wy_status wy_node_set_text(wy_context* ctx, wy_node node, const char* utf8, uint32_t len);
/// Replaces text style; validates size, line-height and letter spacing.
WY_API wy_status wy_node_set_text_style(wy_context* ctx, wy_node node, const wy_text_style* style);
/// Sets node visibility; enabled and display:none are separate states.
WY_API wy_status wy_node_set_visible(wy_context* ctx, wy_node node, uint8_t visible);
/// Sets node enabled state; hit testing skips disabled nodes.
WY_API wy_status wy_node_set_enabled(wy_context* ctx, wy_node node, uint8_t enabled);
/// Sets focus state; pointer/key/text/editing dispatch targets the focused node.
WY_API wy_status wy_node_set_focus(wy_context* ctx, wy_node node, uint8_t focused);
/// Moves focus to the next (direction > 0) or previous focusable a11y node.
/// Focusable nodes are enabled, visible, and carry WY_A11Y_FOCUSABLE.
WY_API wy_status wy_context_focus_next(wy_context* ctx, int32_t direction);
/// Sets copied accessibility metadata for a node; name/description are optional.
WY_API wy_status wy_node_set_a11y(wy_context* ctx, wy_node node, const wy_a11y_info* info);
/// Dispatches a platform accessibility action to a node; native bridges use this
/// instead of calling widget internals.
WY_API wy_status wy_context_a11y_action(wy_context* ctx, wy_node node, int32_t action, float value);
/// Sets a human-readable debug name used by dump_tree.
WY_API wy_status wy_node_set_debug_name(wy_context* ctx, wy_node node, const char* utf8);
/// Stores a lazy policy and prefetch margin. WY_LAZY_CONTENT_VISIBILITY_AUTO
/// culls the subtree when its transformed bounds miss the nearest clip expanded
/// by prefetch_margin; WY_LAZY_VIRTUALIZED culls against the exact clip and is
/// used by recycled virtual-list rows. WY_LAZY_NORMAL paints normally.
WY_API wy_status wy_node_set_lazy(wy_context* ctx, wy_node node, wy_lazy_policy policy,
                                  float prefetch_margin);
/// Stores explicit/estimated intrinsic size; must be finite and non-negative.
WY_API wy_status wy_node_set_estimated_size(wy_context* ctx, wy_node node, float width,
                                            float height);
/// Returns the absolute border-box layout rect, or {0,0,0,0} for a stale handle.
WY_API wy_rect wy_node_get_layout(wy_context* ctx, wy_node node);
/// Returns 1 when visible and display != none; enabled does not affect this value.
WY_API uint8_t wy_node_is_visible(wy_context* ctx, wy_node node);
/// Destroys a node and its subtree. The root cannot be destroyed.
WY_API void wy_node_destroy(wy_context* ctx, wy_node node);

/// Starts recording a Canvas; resets previous commands and returns NULL on failure.
WY_API wy_canvas* wy_canvas_begin(wy_context* ctx, wy_node node);
/// Ends recording and releases the builder; returns WY_ERR_INVALID_STATE if inactive.
WY_API wy_status wy_canvas_end(wy_canvas* canvas);
/// Pushes the Canvas state (transform, opacity, blend, blur, shadow, clip depth).
WY_API wy_status wy_canvas_save(wy_canvas* canvas);
/// Pops the Canvas state; restores clips created since the matching save.
WY_API wy_status wy_canvas_restore(wy_canvas* canvas);
/// Replaces the Canvas transform; the matrix is column-major [a,b,c,d,e,f].
WY_API void wy_canvas_set_transform(wy_canvas* canvas, const float transform[6]);
/// Concatenates a column-major 2D affine transform.
WY_API void wy_canvas_concat_transform(wy_canvas* canvas, const float transform[6]);
/// Concatenates a translation.
WY_API void wy_canvas_translate(wy_canvas* canvas, float x, float y);
/// Concatenates a scale.
WY_API void wy_canvas_scale(wy_canvas* canvas, float sx, float sy);
/// Concatenates a rotation in radians.
WY_API void wy_canvas_rotate(wy_canvas* canvas, float radians);
/// Sets global opacity for subsequent Canvas commands (0..1).
WY_API void wy_canvas_set_opacity(wy_canvas* canvas, float opacity);
/// Sets the blend mode for subsequent Canvas commands.
WY_API void wy_canvas_set_blend(wy_canvas* canvas, int32_t mode);
/// Sets a blur radius for subsequent Canvas commands; 0 disables.
WY_API void wy_canvas_set_blur(wy_canvas* canvas, float radius);
/// Sets a drop shadow for subsequent Canvas commands; alpha 0 disables.
WY_API void wy_canvas_set_shadow(wy_canvas* canvas, float offset_x, float offset_y, float blur,
                                 wy_color color);
/// Starts a new empty path (Canvas beginPath).
WY_API void wy_canvas_begin_path(wy_canvas* canvas);
/// Appends a move-to command; invalid/non-finite input is ignored and recorded as an error.
WY_API void wy_canvas_move_to(wy_canvas* canvas, float x, float y);
/// Appends a line-to command; invalid/non-finite input is ignored and recorded as an error.
WY_API void wy_canvas_line_to(wy_canvas* canvas, float x, float y);
/// Appends a quadratic curve; invalid/non-finite input is ignored and recorded as an error.
WY_API void wy_canvas_quad_to(wy_canvas* canvas, float cx, float cy, float x, float y);
/// Appends a cubic curve; invalid/non-finite input is ignored and recorded as an error.
WY_API void wy_canvas_cubic_to(wy_canvas* canvas, float c1x, float c1y, float c2x, float c2y,
                               float x, float y);
/// Closes the current contour.
WY_API void wy_canvas_close(wy_canvas* canvas);
/// Appends a rounded rectangle; rx/ry are retained as the two corner radii.
WY_API void wy_canvas_rect(wy_canvas* canvas, wy_rect rect, float rx, float ry);
/// Appends a circle.
WY_API void wy_canvas_circle(wy_canvas* canvas, float cx, float cy, float r);
/// Appends an ellipse.
WY_API void wy_canvas_ellipse(wy_canvas* canvas, float cx, float cy, float rx, float ry);
/// Fills the recorded path with a solid color; the path is retained.
WY_API void wy_canvas_fill(wy_canvas* canvas, wy_color color, wy_fill_rule rule);
/// Fills the recorded path with a gradient; the path is retained.
WY_API void wy_canvas_fill_gradient(wy_canvas* canvas, const wy_gradient* gradient,
                                    wy_fill_rule rule);
/// Strokes the recorded path; cap/join/dash are copied and honored by the software backend.
WY_API void wy_canvas_stroke(wy_canvas* canvas, const wy_stroke* stroke);
/// Draws a texture into dst using src (src.w/h == 0 means the full texture).
WY_API void wy_canvas_draw_image(wy_canvas* canvas, wy_texture texture, wy_rect dst, wy_rect src,
                                 wy_color tint, int32_t filter);
/// Draws a nine-patch texture; insets are source-relative corners.
WY_API void wy_canvas_draw_image_nine(wy_canvas* canvas, wy_texture texture, wy_rect dst,
                                      wy_rect src, wy_insets insets, wy_color tint, int32_t filter);
/// Draws UTF-8 text at pos using the built-in fallback font.
WY_API void wy_canvas_draw_text(wy_canvas* canvas, const char* utf8, uint32_t len, wy_point pos,
                                const wy_text_style* style);
/// Intersects the current clip with the recorded path; the clip persists until restore/end.
WY_API void wy_canvas_clip(wy_canvas* canvas, wy_fill_rule rule);

/* Compatibility initializers retained as source-level helpers. Zero
 * initialization plus struct_size is the base contract; these functions add no
 * exported symbols to the final app ABI. */
static inline void wy_present_stats_init(wy_present_stats* stats) {
  if (stats == NULL) {
    return;
  }
  memset(stats, 0, sizeof(*stats));
  stats->struct_size = (uint32_t)sizeof(*stats);
}

static inline void wy_display_info_init(wy_display_info* info) {
  if (info == NULL) {
    return;
  }
  memset(info, 0, sizeof(*info));
  info->struct_size = (uint32_t)sizeof(*info);
  info->scale = 1.0f;
}

static inline void wy_window_event_init(wy_window_event* event) {
  if (event == NULL) {
    return;
  }
  memset(event, 0, sizeof(*event));
  event->struct_size = (uint32_t)sizeof(*event);
  event->type = WY_WINDOW_EVENT_NONE;
}

static inline void wy_window_backdrop_desc_init(wy_window_backdrop_desc* desc) {
  if (desc == NULL) {
    return;
  }
  desc->struct_size = (uint32_t)sizeof(*desc);
  desc->flags = 0;
  desc->blur_radius = 0.0f;
  desc->tint.r = 0;
  desc->tint.g = 0;
  desc->tint.b = 0;
  desc->tint.a = 0;
  desc->noise_opacity = 0.0f;
  desc->desaturate = 0.0f;
  desc->fallback_color.r = 0;
  desc->fallback_color.g = 0;
  desc->fallback_color.b = 0;
  desc->fallback_color.a = 255;
}

static inline void wy_system_theme_init(wy_system_theme* theme) {
  if (theme == NULL) {
    return;
  }
  memset(theme, 0, sizeof(*theme));
  theme->struct_size = (uint32_t)sizeof(*theme);
  theme->color_scheme = WY_COLOR_SCHEME_UNKNOWN;
}

static inline void wy_file_dialog_desc_init(wy_file_dialog_desc* desc) {
  if (desc == NULL) {
    return;
  }
  memset(desc, 0, sizeof(*desc));
  desc->struct_size = (uint32_t)sizeof(*desc);
  desc->title = "wenyi";
}

static inline void wy_message_dialog_desc_init(wy_message_dialog_desc* desc) {
  if (desc == NULL) {
    return;
  }
  memset(desc, 0, sizeof(*desc));
  desc->struct_size = (uint32_t)sizeof(*desc);
  desc->title = "wenyi";
}

static inline void wy_a11y_info_init(wy_a11y_info* info) {
  if (info == NULL) {
    return;
  }
  memset(info, 0, sizeof(*info));
  info->struct_size = (uint32_t)sizeof(*info);
  info->role = WY_A11Y_ROLE_NONE;
  info->input_scope = WY_INPUT_SCOPE_TEXT;
}

static inline void wy_window_desc_init_for_size(wy_window_desc* desc, uint32_t bytes) {
  if (desc == NULL || bytes < 72u) {
    return;
  }
  if (bytes > (uint32_t)sizeof(wy_window_desc)) {
    bytes = (uint32_t)sizeof(wy_window_desc);
  }
  memset(desc, 0, bytes);
  desc->struct_size = bytes;
  desc->title = "wenyi";
  desc->width = 800;
  desc->height = 600;
  desc->resizable = 1;
  desc->high_dpi = 1;
  desc->present_mode = WY_PRESENT_MODE_DEFAULT;
  desc->display_index = WY_WINDOW_DISPLAY_PRIMARY;
  desc->centered = 1;
  if (bytes >= (uint32_t)sizeof(wy_window_desc)) {
    desc->backdrop.struct_size = (uint32_t)sizeof(wy_window_backdrop_desc);
    desc->backdrop.flags = 0;
    desc->backdrop.blur_radius = 0.0f;
    desc->backdrop.tint.r = 0;
    desc->backdrop.tint.g = 0;
    desc->backdrop.tint.b = 0;
    desc->backdrop.tint.a = 0;
    desc->backdrop.noise_opacity = 0.0f;
    desc->backdrop.desaturate = 0.0f;
    desc->backdrop.fallback_color.r = 0;
    desc->backdrop.fallback_color.g = 0;
    desc->backdrop.fallback_color.b = 0;
    desc->backdrop.fallback_color.a = 255;
  }
}

static inline void wy_prepare_legacy_output_size(void* out, size_t known, uint32_t current,
                                                 uint32_t legacy) {
  if (out == NULL) {
    return;
  }
  uint32_t* size = (uint32_t*)out;
  if (*size == 0) {
    *size = wy_effective_size_current_default(known, current, legacy);
  }
}

static inline wy_status wy_context_get_info_prepare(wy_context* ctx, wy_info* out, size_t known) {
  wy_prepare_legacy_output_size(out, known, (uint32_t)sizeof(wy_info),
                                (uint32_t)offsetof(wy_info, window_backdrop_capabilities));
  return wy_context_get_info(ctx, out);
}

static inline wy_status wy_window_get_metrics_prepare(wy_window* window, wy_window_metrics* out,
                                                      size_t known) {
  wy_prepare_legacy_output_size(out, known, (uint32_t)sizeof(wy_window_metrics),
                                (uint32_t)offsetof(wy_window_metrics, backdrop));
  return wy_window_get_metrics(window, out);
}

#define wy_window_desc_init(desc)                                                \
  wy_window_desc_init_for_size(                                                  \
      (desc), wy_effective_size_current_default(WY_WENYI_OBJECT_SIZE_SIZE(desc), \
                                                (uint32_t)sizeof(wy_window_desc), 72u))
#define wy_context_get_info(ctx, out) \
  wy_context_get_info_prepare((ctx), (out), WY_WENYI_OBJECT_SIZE_SIZE(out))
#define wy_window_get_metrics(window, out) \
  wy_window_get_metrics_prepare((window), (out), WY_WENYI_OBJECT_SIZE_SIZE(out))

#ifdef __cplusplus
} /* extern "C" */
#endif

/* Diagnostics are a separate opt-in tier. Define WY_ENABLE_DIAGNOSTICS before
 * including this header (or include wenyi/wenyi_diagnostics.h directly) when a
 * test or tool needs dump/capture/replay/injection routes. */
#ifdef WY_ENABLE_DIAGNOSTICS
#include "wenyi/wenyi_diagnostics.h"
#endif
