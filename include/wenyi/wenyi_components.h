// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
/*
 * wenyi component C ABI - pre-freeze family slice.
 *
 * This header is the component-runtime family of the single app C ABI. Its
 * exported functions are counted inside the final 201-symbol app surface, not
 * as a separate permanent tier. It declares the implemented generic component
 * runtime and fixed value/string/registry records. It does not add a component
 * theme, theme tokens, an IR/VDOM, JSON/XML/YAML/QML/templates, a TypeScript/Vue
 * layer or Qt signal/slot semantics.
 *
 * The current public component set has 30 live types: the original 25 2D
 * types plus View3D as type 26, the Term terminal component as type 27,
 * the additive ContextMenu as type 28, MediaView as type 29 and the generic
 * anchor-positioned Popup overlay host as type 30. All have a
 * live generic runtime. The List data-provider, View3D (with its separately
 * versioned wenyi_3d.h resource tier), Term, context-menu items, MediaView
 * (with the optional external media-core plugin ABI in wenyi_media_core.h)
 * and 2D property animation APIs are additive sub-slices. View3D software/
 * headless rendering, resources, picking and integration are live; 3D
 * animation and cross-platform/GPU real-device 3D remain partial/not
 * claimed. MediaView external playback is verified with a deterministic
 * test core on Windows headless software only; no real codec/device
 * playback is claimed.
 *
 * Conventions follow the ABI rules: every record starts with uint32_t
 * struct_size, input records must be at least their minimum size, outputs write
 * only min(caller_size, sizeof(library_type)), and reserved fields stay zero.
 *
 * This is not a frozen ABI. The final app composition is exactly 201 functions
 * (153 core app exports plus 48 component-runtime exports); freeze evidence is
 * still open and is not claimed by this header.
 */
#pragma once

#include <stdint.h>
#include <string.h>

#include "wenyi/wenyi.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Component identity reports the unified wenyi version from wenyi.h. The
 * feature level is capability metadata, not an independent version. */
#define WY_ABI_FEATURE_LEVEL 1u

typedef wy_node wy_component;
typedef uint64_t wy_subscription;
typedef uint64_t wy_animation;

typedef struct wy_str {
  uint32_t len;     /* UTF-8 bytes, no NUL terminator required */
  uint32_t flags;   /* WY_STR_* */
  const char* data; /* NULL only when len == 0 */
} wy_str;

enum {
  WY_STR_BORROWED = 1u << 0,
  WY_STR_STATIC = 1u << 1,
  WY_STR_OWNED = 1u << 2,
  WY_STR_COPY = 1u << 3 /* input-only */
};

typedef struct wy_value {
  uint32_t struct_size;
  uint32_t kind;   /* WY_VALUE_* */
  uint32_t flags;  /* WY_VALUE_FLAG_* */
  uint32_t domain; /* WY_DOMAIN_* for enum-like values */
  int64_t i64;
  uint64_t u64;
  double f64;
  wy_str str;
  wy_color color;
  wy_rect rect;
  wy_insets insets;
  void* ptr; /* kind-specific pointer; opaque payload is borrowed unless OWNED */
  uint64_t handle;
  uint64_t reserved[2];
} wy_value;

enum {
  WY_VALUE_NONE = 0,
  WY_VALUE_I64,
  WY_VALUE_U64,
  WY_VALUE_F64,
  WY_VALUE_BOOL,
  WY_VALUE_STR,
  WY_VALUE_COLOR,
  WY_VALUE_RECT,
  WY_VALUE_INSETS,
  WY_VALUE_SIZE,
  WY_VALUE_CORNERS,
  WY_VALUE_HANDLE,
  WY_VALUE_POINTER,
  WY_VALUE_DURATION_MS,
  WY_VALUE_INDEX,
  WY_VALUE_UNKNOWN,
  /* Additive value kind for type-tagged immutable byte payloads. */
  WY_VALUE_OPAQUE
};

enum {
  /* Maximum byte length accepted for one WY_VALUE_OPAQUE payload. */
  WY_VALUE_OPAQUE_MAX_BYTES = 16 * 1024 * 1024
};

/* Stable opaque payload type identifiers used by View3D component values. */
enum {
  WY_VIEW3D_VALUE_TYPE_CAMERA = 0x33564341,   /* wy_camera */
  WY_VIEW3D_VALUE_TYPE_TRANSFORM = 0x33565452 /* float[16], column-major */
};

enum {
  WY_VALUE_FLAG_READ_ONLY = 1u << 0,
  WY_VALUE_FLAG_INHERITED = 1u << 1,
  WY_VALUE_FLAG_CLAMPED = 1u << 2,
  WY_VALUE_FLAG_OWNED = 1u << 3,
  WY_VALUE_FLAG_BORROWED = 1u << 4
};

#define WY_VALUE_MIN_SIZE ((uint32_t)sizeof(wy_value))

typedef struct wy_caps {
  uint64_t words[4]; /* 256 feature/capability bits */
} wy_caps;

typedef struct wy_abi_identity {
  uint32_t struct_size;
  uint32_t abi_major;
  uint32_t abi_minor;
  uint32_t abi_revision;
  uint32_t feature_level;
  uint32_t flags;
  wy_str build_id;  /* static borrowed */
  wy_str lock_hash; /* static borrowed */
  wy_caps capabilities;
  uint64_t reserved[4];
} wy_abi_identity;

typedef struct wy_abi_request {
  uint32_t struct_size;
  uint32_t abi_major;
  uint32_t abi_minor;
  uint32_t abi_revision;
  wy_caps required_features;
  uint64_t reserved[2];
} wy_abi_request;

typedef struct wy_abi_report {
  uint32_t struct_size;
  wy_status status;
  uint32_t library_major;
  uint32_t library_minor;
  uint32_t library_revision;
  uint32_t library_feature_level;
  wy_caps missing_features;
  uint64_t reserved[2];
} wy_abi_report;

#define WY_ABI_IDENTITY_MIN_SIZE ((uint32_t)sizeof(wy_abi_identity))
#define WY_ABI_REQUEST_MIN_SIZE ((uint32_t)sizeof(wy_abi_request))
#define WY_ABI_REPORT_MIN_SIZE ((uint32_t)sizeof(wy_abi_report))

typedef struct wy_error {
  uint32_t struct_size;
  wy_status status;
  int32_t domain;   /* WY_DOMAIN_* */
  int32_t code;     /* stable within domain */
  int32_t severity; /* 0 info, 1 warning, 2 error, 3 fatal */
  wy_str message;   /* borrowed until the next error/clear */
  wy_str operation; /* stable operation name, borrowed */
  uint64_t detail;
  uint64_t reserved[2];
} wy_error;

#define WY_ERROR_MIN_SIZE ((uint32_t)sizeof(wy_error))

enum {
  WY_DOMAIN_ABI = 1,
  WY_DOMAIN_ARGUMENT,
  WY_DOMAIN_STATE,
  WY_DOMAIN_MEMORY,
  WY_DOMAIN_IO,
  WY_DOMAIN_GPU,
  WY_DOMAIN_PLATFORM,
  WY_DOMAIN_COMPONENT,
  WY_DOMAIN_QUERY,
  WY_DOMAIN_RESOURCE,
  WY_DOMAIN_A11Y,
  WY_DOMAIN_STYLE,
  WY_DOMAIN_DATA,
  WY_DOMAIN_DIALOG,
  WY_DOMAIN_ANIMATION,
  WY_DOMAIN_DIAGNOSTICS,
  WY_DOMAIN_3D
};

enum {
  WY_META_FLAG_RESERVED = 1u << 0,
  WY_META_FLAG_READ_ONLY = 1u << 1,
  WY_META_FLAG_INHERITED = 1u << 2,
  WY_META_FLAG_REQUIRED = 1u << 3,
  WY_META_FLAG_CLAMPED = 1u << 4,
  WY_META_FLAG_TYPE_SPECIFIC = 1u << 5,
  /* Pre-freeze additive flag: the type/metadata entry has a live runtime
   * implementation, not registry-only placeholder metadata. */
  WY_META_FLAG_IMPLEMENTED = 1u << 6
};

enum {
  WY_REGISTRY_TYPE = 1,
  WY_REGISTRY_PROPERTY,
  WY_REGISTRY_EVENT,
  WY_REGISTRY_ACTION,
  WY_REGISTRY_QUERY,
  WY_REGISTRY_STYLE_PROPERTY,
  WY_REGISTRY_STYLE_STATE,
  WY_REGISTRY_A11Y_ROLE,
  WY_REGISTRY_CAPABILITY,
  WY_REGISTRY_FEATURE,
  WY_REGISTRY_ANIMATION_CAPABILITY,
  WY_REGISTRY_RESOURCE_3D,
  WY_REGISTRY_DOMAIN
};

typedef struct wy_metadata {
  uint32_t struct_size;
  uint32_t kind; /* WY_REGISTRY_* */
  uint32_t id;
  uint32_t owner;       /* type id for membership; 0 for global */
  uint32_t flags;       /* WY_META_FLAG_* */
  uint32_t value_kind;  /* WY_VALUE_* for properties/actions/queries */
  uint32_t event_class; /* bit index for events; UINT32_MAX otherwise */
  uint32_t base_type;   /* type inheritance; 0 otherwise */
  wy_str name;          /* static borrowed */
  wy_str description;   /* static borrowed */
  int64_t min_i64;
  int64_t max_i64;
  uint64_t reserved[4];
} wy_metadata;

#define WY_METADATA_MIN_SIZE ((uint32_t)sizeof(wy_metadata))

enum {
  WY_EVENT_CLASS_INPUT_POINTER = 0,
  WY_EVENT_CLASS_INPUT_KEY = 1,
  WY_EVENT_CLASS_INPUT_TEXT = 2,
  WY_EVENT_CLASS_INPUT_IME = 3,
  WY_EVENT_CLASS_FOCUS = 4,
  WY_EVENT_CLASS_ACTIVATION = 5,
  WY_EVENT_CLASS_VALUE = 6,
  WY_EVENT_CLASS_SELECTION = 7,
  WY_EVENT_CLASS_SCROLL = 8,
  WY_EVENT_CLASS_DRAG_DROP = 9,
  WY_EVENT_CLASS_GESTURE = 10,
  WY_EVENT_CLASS_A11Y = 11,
  WY_EVENT_CLASS_STYLE = 12,
  WY_EVENT_CLASS_LIFECYCLE = 13,
  WY_EVENT_CLASS_DATA = 14,
  WY_EVENT_CLASS_DIAGNOSTIC = 15,
  WY_EVENT_CLASS_3D = 16,
  WY_EVENT_CLASS_CUSTOM = 17,
  WY_EVENT_CLASS_TERM = 18,
  WY_EVENT_CLASS_MEDIA = 19
};

#define WY_EVENT_CLASS_MASK(class_index) (UINT64_C(1) << (class_index))
#define WY_EVENT_CLASS_ALL UINT64_MAX

enum { WY_EVENT_CONTINUE = 0, WY_EVENT_STOP = 1, WY_QUERY_STOP = 1 };

/* Raw input events are delivered to component subscriptions with their
 * registry event IDs. They target the hit node and bubble through the parent
 * chain; the event record carries target, current_target and phase. */
enum {
  WY_COMPONENT_EVENT_POINTER_DOWN = 0x0020,
  WY_COMPONENT_EVENT_POINTER_UP = 0x0021,
  WY_COMPONENT_EVENT_POINTER_MOVE = 0x0022,
  WY_COMPONENT_EVENT_POINTER_ENTER = 0x0023,
  WY_COMPONENT_EVENT_POINTER_LEAVE = 0x0024,
  WY_COMPONENT_EVENT_POINTER_CANCEL = 0x0025,
  WY_COMPONENT_EVENT_WHEEL = 0x0026,
  WY_COMPONENT_EVENT_GESTURE = 0x0027,
  WY_COMPONENT_EVENT_KEY_DOWN = 0x0030,
  WY_COMPONENT_EVENT_KEY_UP = 0x0031,
  WY_COMPONENT_EVENT_TEXT_INPUT = 0x0032,
  WY_COMPONENT_EVENT_TEXT_EDITING = 0x0033,
  WY_COMPONENT_EVENT_TEXT_CANDIDATES = 0x0034,
  WY_COMPONENT_EVENT_FILE_DROP = 0x0040,
  WY_COMPONENT_EVENT_DRAG_ENTER = 0x0041,
  WY_COMPONENT_EVENT_DRAG_OVER = 0x0042,
  WY_COMPONENT_EVENT_DRAG_LEAVE = 0x0043,
  WY_COMPONENT_EVENT_TERM_OUTPUT = 0x0701,
  WY_COMPONENT_EVENT_TERM_TITLE_CHANGED = 0x0702,
  WY_COMPONENT_EVENT_TERM_BELL = 0x0703,
  WY_COMPONENT_EVENT_TERM_CLIPBOARD = 0x0704,
  WY_COMPONENT_EVENT_TERM_RESIZE = 0x0705,
  WY_COMPONENT_EVENT_TERM_LINK_ACTIVATED = 0x0706,
  WY_COMPONENT_EVENT_TERM_SEARCH_CHANGED = 0x0707,
  /* MediaView events. Payloads: state_changed payload.i64 = new state;
   * metadata_changed event text = title; position_changed payload.i64 =
   * position_ms (throttled/low-frequency); ended no payload; error payload.i64
   * = negative wy_status and event text = message; buffering payload.i64 =
   * 0/1; backend_unavailable payload.i64 = negative wy_status and event text
   * = reason. Events use WY_EVENT_CLASS_MEDIA. */
  WY_COMPONENT_EVENT_MEDIA_STATE_CHANGED = 0x0801,
  WY_COMPONENT_EVENT_MEDIA_METADATA_CHANGED = 0x0802,
  WY_COMPONENT_EVENT_MEDIA_POSITION_CHANGED = 0x0803,
  WY_COMPONENT_EVENT_MEDIA_ENDED = 0x0804,
  WY_COMPONENT_EVENT_MEDIA_ERROR = 0x0805,
  WY_COMPONENT_EVENT_MEDIA_BUFFERING = 0x0806,
  WY_COMPONENT_EVENT_MEDIA_BACKEND_UNAVAILABLE = 0x0807,
  WY_COMPONENT_EVENT_CAMERA_CHANGED = 0x0601,
  WY_COMPONENT_EVENT_TRANSFORM_CHANGED = 0x0602,
  WY_COMPONENT_EVENT_PICKED = 0x0603
};

/* Explicit View3D-prefixed aliases for the generic 3D event IDs above. */
#define WY_COMPONENT_EVENT_VIEW3D_CAMERA_CHANGED WY_COMPONENT_EVENT_CAMERA_CHANGED
#define WY_COMPONENT_EVENT_VIEW3D_TRANSFORM_CHANGED WY_COMPONENT_EVENT_TRANSFORM_CHANGED
#define WY_COMPONENT_EVENT_VIEW3D_PICKED WY_COMPONENT_EVENT_PICKED

enum {
  WY_EVENT_ACTIVATED = 0x0101,
  WY_EVENT_TOGGLED = 0x0102,
  WY_EVENT_VALUE_CHANGED = 0x0103,
  WY_EVENT_SELECTION_CHANGED = 0x0104,
  WY_EVENT_CHECKED_CHANGED = 0x0105,
  WY_EVENT_OPENED = 0x0106,
  WY_EVENT_CLOSED = 0x0107,
  WY_EVENT_DISMISSED = 0x0108,
  WY_EVENT_SUBMITTED = 0x0109,
  WY_EVENT_HOVER_CHANGED = 0x010A,
  WY_EVENT_PRESSED_CHANGED = 0x010B,
  WY_EVENT_FOCUS_CHANGED = 0x010C,
  WY_EVENT_SCROLLED = 0x010D,
  WY_EVENT_ITEM_ACTIVATED = 0x010E,
  WY_EVENT_ITEM_SELECTED = 0x010F,
  WY_EVENT_DATA_CHANGED = 0x0110,
  WY_EVENT_VISIBILITY_CHANGED = 0x0111,
  WY_EVENT_ENABLED_CHANGED = 0x0112,
  WY_COMPONENT_EVENT_A11Y_ACTION = 0x0113,
  WY_EVENT_CONFIRMED = 0x0114,
  WY_EVENT_CANCELED = 0x0115,
  WY_EVENT_SHOWN = 0x0116,
  WY_EVENT_HIDDEN = 0x0117,
  WY_COMPONENT_EVENT_ANIMATION_COMPLETED = 0x0118,
  WY_EVENT_EXPANDED_CHANGED = 0x0119,
  /* Emitted when WY_PROP_INDETERMINATE actually changes. Payload is a bool
   * with the new state, and the component's accessibility value reports the
   * mixed state for Checkbox (0.5 when unchecked and indeterminate). */
  WY_EVENT_INDETERMINATE_CHANGED = 0x011A,
  /* Emitted after layout when a subscribed node's committed layout rect
   * changes. Payload is a WY_VALUE_RECT with the new layout rect. */
  WY_EVENT_LAYOUT_CHANGED = 0x011B,
  /* Dispatched before an overlay close; payload.i64 is the dismissal reason.
   * Returning WY_EVENT_STOP vetoes the close request. */
  WY_EVENT_DISMISS_REQUESTED = 0x011C,
  /* Emitted when an attached overlay trigger changes. Payload is an i64
   * trigger handle (0 when detached/destroyed). */
  WY_EVENT_TRIGGER_CHANGED = 0x011D,
  /* Emitted on a FocusScope when its composite active item changes.
   * payload.i64 is the new active index (-1 for none); event.index is the
   * previous active index. Uses the FOCUS event class. */
  WY_EVENT_COMPOSITE_ACTIVE_CHANGED = 0x011E,
  /* Emitted on a FocusScope when its composite selection changes.
   * payload.i64 is the selected item count; event.index is the changed item
   * index or -1 for bulk/clear changes. Uses the SELECTION event class. */
  WY_EVENT_COMPOSITE_SELECTION_CHANGED = 0x011F,
  /* Generic component presence lifecycle. payload.i64 is the phase value
   * (WY_PRESENCE_PHASE_*), including VISIBLE on enter completion and HIDDEN on
   * exit completion. Uses the LIFECYCLE event class. */
  WY_EVENT_PRESENCE_PHASE_CHANGED = 0x0120,
  WY_EVENT_PRESENCE_ENTER_COMPLETED = 0x0121,
  WY_EVENT_PRESENCE_EXIT_COMPLETED = 0x0122,
  /* Emitted on the slot host after a dynamic slot change. payload.i64 is the
   * slot_id (0 for clear-all); event.index is the resulting slot index or -1
   * if the record was removed. Uses the LIFECYCLE event class. */
  WY_EVENT_SLOT_CHANGED = 0x0123,
  /* Emitted when WY_PROP_INVALID changes. payload is bool new state. Uses the
   * VALUE event class. */
  WY_EVENT_INVALID_CHANGED = 0x0124
};

/* Flags carried by wy_component_event.flags. */
enum {
  WY_COMPONENT_EVENT_FLAG_NONE = 0,
  WY_COMPONENT_EVENT_FLAG_REPEAT = 1u << 0,
  WY_COMPONENT_EVENT_FLAG_SECURE = 1u << 1,
  /* Set on the raw input record that caused a semantic value/text event. The
   * derived semantic event follows with this flag clear. */
  WY_COMPONENT_EVENT_FLAG_RAW_INPUT = 1u << 2,
  /* Set on WY_EVENT_FOCUS_CHANGED when the focus payload describes a
   * focus-visible target (keyboard, Tab traversal, programmatic or text-input
   * focus). Pointer focus on non-text controls keeps this bit clear. */
  WY_COMPONENT_EVENT_FLAG_FOCUS_VISIBLE = 1u << 3
};

enum {
  WY_TYPE_COMPONENT = 1,
  WY_TYPE_BUTTON = 2,
  WY_TYPE_ICON_BUTTON = 3,
  WY_TYPE_CHECKBOX = 4,
  WY_TYPE_RADIO = 5,
  WY_TYPE_TOGGLE = 6,
  WY_TYPE_RANGE = 7,
  WY_TYPE_INPUT = 8,
  WY_TYPE_TEXT_AREA = 9,
  WY_TYPE_SCROLL_AREA = 10,
  WY_TYPE_SCROLLBAR = 11,
  WY_TYPE_LIST = 12,
  WY_TYPE_TEXT = 13,
  WY_TYPE_PROGRESS_BAR = 14,
  WY_TYPE_SPINNER = 15,
  WY_TYPE_BADGE = 16,
  WY_TYPE_DIVIDER = 17,
  WY_TYPE_SPACER = 18,
  WY_TYPE_TOOLTIP = 19,
  WY_TYPE_MODAL = 20,
  WY_TYPE_NOTIFICATION = 21,
  WY_TYPE_FOCUS_SCOPE = 22,
  WY_TYPE_ROW = 23,
  WY_TYPE_COLUMN = 24,
  WY_TYPE_CONTAINER = 25,
  /* View3D viewport component backed by the separate wenyi_3d.h tier. */
  WY_TYPE_VIEW3D = 26,
  WY_TYPE_TERM = 27,
  /* Additive plain popup menu used by the framework text context menu and by
   * applications that attach business menu items to a component. */
  WY_TYPE_CONTEXT_MENU = 28,
  /* High-level unified audio/video player view backed by an optional
   * dynamically loaded external media core (wenyi_media_core.h). */
  WY_TYPE_MEDIA_VIEW = 29,
  /* Generic engine-level anchor-positioned popup/overlay host with arbitrary
   * child content, placement flipping/clamping, dismissal policy, focus
   * trap/restore and configurable accessibility role. */
  WY_TYPE_POPUP = 30
};

/* Placement preference for WY_TYPE_POPUP relative to WY_PROP_ANCHOR. When no
 * anchor handle is set, WY_PROP_OFFSET_X/Y address a screen point (scene layout
 * coordinates) and placement is ignored. */
enum {
  WY_POPUP_PLACEMENT_BOTTOM_START = 0,
  WY_POPUP_PLACEMENT_BOTTOM_END = 1,
  WY_POPUP_PLACEMENT_TOP_START = 2,
  WY_POPUP_PLACEMENT_TOP_END = 3,
  WY_POPUP_PLACEMENT_RIGHT_START = 4,
  WY_POPUP_PLACEMENT_RIGHT_END = 5,
  WY_POPUP_PLACEMENT_LEFT_START = 6,
  WY_POPUP_PLACEMENT_LEFT_END = 7,
  WY_POPUP_PLACEMENT_CENTER = 8
};

/* Overlay dismissal reasons carried in WY_EVENT_DISMISS_REQUESTED /
 * WY_EVENT_DISMISSED payload.i64 and WY_PROP_LAST_DISMISS_REASON. */
enum {
  WY_OVERLAY_DISMISS_REASON_NONE = 0,
  WY_OVERLAY_DISMISS_REASON_PROGRAMMATIC = 1,
  WY_OVERLAY_DISMISS_REASON_ESCAPE = 2,
  WY_OVERLAY_DISMISS_REASON_OUTSIDE_POINTER = 3,
  WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE = 4,
  WY_OVERLAY_DISMISS_REASON_FOCUS_LOSS = 5,
  WY_OVERLAY_DISMISS_REASON_ANCESTOR_CLOSE = 6,
  WY_OVERLAY_DISMISS_REASON_DESTROY = 7,
  WY_OVERLAY_DISMISS_REASON_ANCHOR_DESTROYED = 8,
  /* An open overlay's attached trigger was destroyed; close is vetoable. */
  WY_OVERLAY_DISMISS_REASON_TRIGGER_DESTROYED = 9
};

/* Dismissal policy bitmask reported by WY_QUERY_OVERLAY_LAYER. */
enum {
  WY_OVERLAY_DISMISS_POLICY_ESCAPE = 1u << 0,
  WY_OVERLAY_DISMISS_POLICY_OUTSIDE_POINTER = 1u << 1,
  WY_OVERLAY_DISMISS_POLICY_FOCUS_LOSS = 1u << 2,
  WY_OVERLAY_DISMISS_POLICY_ANCESTOR_CLOSE = 1u << 3
};

/* Placement result flags reported by WY_QUERY_OVERLAY_PLACEMENT. */
enum {
  WY_OVERLAY_PLACEMENT_FLAG_FLIPPED_X = 1u << 0,
  WY_OVERLAY_PLACEMENT_FLAG_FLIPPED_Y = 1u << 1,
  WY_OVERLAY_PLACEMENT_FLAG_SHIFTED_X = 1u << 2,
  WY_OVERLAY_PLACEMENT_FLAG_SHIFTED_Y = 1u << 3,
  WY_OVERLAY_PLACEMENT_FLAG_RTL = 1u << 4,
  WY_OVERLAY_PLACEMENT_FLAG_MATCH_WIDTH = 1u << 5,
  WY_OVERLAY_PLACEMENT_FLAG_ARROW = 1u << 6,
  WY_OVERLAY_PLACEMENT_FLAG_CLAMPED = 1u << 7,
  WY_OVERLAY_PLACEMENT_FLAG_ANCHOR_POINT = 1u << 8
};

/* Layer state flags reported by WY_QUERY_OVERLAY_LAYER. */
enum {
  WY_OVERLAY_LAYER_FLAG_OPEN = 1u << 0,
  WY_OVERLAY_LAYER_FLAG_MODAL = 1u << 1,
  WY_OVERLAY_LAYER_FLAG_FOCUS_TRAP = 1u << 2,
  WY_OVERLAY_LAYER_FLAG_SCROLL_LOCK = 1u << 3,
  WY_OVERLAY_LAYER_FLAG_TOPMOST = 1u << 4,
  WY_OVERLAY_LAYER_FLAG_TOP_TRAPPING = 1u << 5,
  WY_OVERLAY_LAYER_FLAG_TOP_SCROLL_LOCK = 1u << 6,
  WY_OVERLAY_LAYER_FLAG_INERT = 1u << 7
};

typedef struct wy_overlay_placement {
  uint32_t struct_size;
  uint32_t flags;              /* WY_OVERLAY_PLACEMENT_FLAG_* */
  int32_t requested_placement; /* WY_POPUP_PLACEMENT_* */
  int32_t resolved_placement;  /* after RTL mirror and flip */
  wy_component anchor;
  uint32_t generation; /* placement cache generation, 0 before first solve */
  uint32_t reserved0;
  wy_rect viewport;
  wy_rect anchor_rect;
  wy_rect rect;
  wy_rect arrow_rect; /* zero size when no arrow is active */
  float collision_padding;
  float arrow_size;
  float gap;
  uint32_t reserved1;
  uint64_t reserved[4];
} wy_overlay_placement;

#define WY_OVERLAY_PLACEMENT_MIN_SIZE ((uint32_t)sizeof(wy_overlay_placement))

typedef struct wy_overlay_layer {
  uint32_t struct_size;
  uint32_t flags; /* WY_OVERLAY_LAYER_FLAG_* */
  uint32_t type_id;
  uint32_t last_dismiss_reason; /* WY_OVERLAY_DISMISS_REASON_* */
  uint32_t dismiss_policy;      /* WY_OVERLAY_DISMISS_POLICY_* */
  uint32_t scroll_lock_depth;   /* active reference-counted locks */
  wy_component component;
  wy_component anchor;
  wy_component return_focus;
  wy_component return_focus_fallback;
  uint64_t order;  /* monotonic open sequence for same-z ordering */
  int64_t z_index; /* effective layer z */
  int32_t rank;    /* 0 = bottom open layer, -1 when closed */
  int32_t reserved0;
  uint64_t reserved[4];
} wy_overlay_layer;

#define WY_OVERLAY_LAYER_MIN_SIZE ((uint32_t)sizeof(wy_overlay_layer))

/* FocusScope composite/roving-focus/selection configuration. */
enum {
  WY_COMPOSITE_ORIENTATION_BOTH = 0,
  WY_COMPOSITE_ORIENTATION_HORIZONTAL = 1,
  WY_COMPOSITE_ORIENTATION_VERTICAL = 2
};

enum {
  WY_COMPOSITE_SELECTION_NONE = 0,
  WY_COMPOSITE_SELECTION_SINGLE = 1,
  WY_COMPOSITE_SELECTION_MULTIPLE = 2,
  WY_COMPOSITE_SELECTION_RANGE = 3
};

enum {
  WY_COMPOSITE_ITEM_FOCUSED = 1u << 0,
  WY_COMPOSITE_ITEM_ACTIVE = 1u << 1,
  WY_COMPOSITE_ITEM_SELECTED = 1u << 2,
  WY_COMPOSITE_ITEM_DISABLED = 1u << 3,
  WY_COMPOSITE_ITEM_HIDDEN = 1u << 4,
  WY_COMPOSITE_ITEM_RANGE_ANCHOR = 1u << 5
};

/* Live composite state for WY_TYPE_FOCUS_SCOPE (WY_QUERY_COMPOSITE_STATE).
 * Indices address the ordered candidate focusable item list; disabled or
 * hidden candidates remain queryable with item flags but are skipped by
 * navigation, typeahead, active changes and selection. */
typedef struct wy_composite_state {
  uint32_t struct_size;
  uint32_t flags;
  int32_t orientation;
  int32_t selection_mode;
  int64_t active_index;
  int64_t focus_index;
  int64_t item_count;
  int64_t selected_count;
  int64_t anchor_index;
  wy_component active_component;
  uint64_t active_key;
  uint64_t reserved[4];
} wy_composite_state;

#define WY_COMPOSITE_STATE_MIN_SIZE ((uint32_t)sizeof(wy_composite_state))

/* One composite item record (WY_QUERY_COMPOSITE_ITEM). flags use
 * WY_COMPOSITE_ITEM_*; key is the explicit WY_PROP_COMPOSITE_ITEM_KEY or the
 * component stable_id fallback. */
typedef struct wy_composite_item {
  uint32_t struct_size;
  uint32_t flags;
  int32_t index;
  int32_t reserved0;
  wy_component component;
  uint64_t key;
  uint64_t reserved[4];
} wy_composite_item;

#define WY_COMPOSITE_ITEM_MIN_SIZE ((uint32_t)sizeof(wy_composite_item))

/* Generic component presence phase lifecycle. Initial phase is VISIBLE when
 * the node is visible and HIDDEN otherwise. */
enum {
  WY_PRESENCE_PHASE_HIDDEN = 0,
  WY_PRESENCE_PHASE_ENTERING = 1,
  WY_PRESENCE_PHASE_VISIBLE = 2,
  WY_PRESENCE_PHASE_EXITING = 3
};

/* Live generic presence state (WY_QUERY_PRESENCE). `reduced_motion` reports
 * the context's active reduced-motion appearance setting. */
typedef struct wy_presence_state {
  uint32_t struct_size;
  uint32_t flags;
  uint32_t phase;
  uint32_t reduced_motion;
  double elapsed_ms;
  uint32_t enter_ms;
  uint32_t exit_ms;
  uint32_t hide_on_exit;
  wy_component component;
  uint64_t reserved[4];
} wy_presence_state;

#define WY_PRESENCE_STATE_MIN_SIZE ((uint32_t)sizeof(wy_presence_state))

/* Live a11y relation and validation state (WY_QUERY_A11Y_RELATIONS). `flags`
 * carries the owner's WY_A11Y_* bits; `required`/`invalid` mirror the
 * WY_A11Y_REQUIRED / WY_A11Y_INVALID convenience bits. Reserved fields are
 * zero. */
typedef struct wy_a11y_relations {
  uint32_t struct_size;
  uint32_t flags;
  wy_component labelled_by;
  wy_component described_by;
  wy_component controls;
  wy_component owns;
  wy_component active_descendant;
  uint32_t required;
  uint32_t invalid;
  uint64_t reserved[4];
} wy_a11y_relations;

#define WY_A11Y_RELATIONS_MIN_SIZE ((uint32_t)sizeof(wy_a11y_relations))

/* MediaView playback state reported by WY_PROP_MEDIA_STATE and
 * WY_QUERY_MEDIA_STATE. */
enum {
  WY_MEDIA_STATE_IDLE = 0,
  WY_MEDIA_STATE_LOADING = 1,
  WY_MEDIA_STATE_PLAYING = 2,
  WY_MEDIA_STATE_PAUSED = 3,
  WY_MEDIA_STATE_STOPPED = 4,
  WY_MEDIA_STATE_ENDED = 5,
  WY_MEDIA_STATE_ERROR = 6
};

enum {
  WY_COMPONENT_STATE_ENABLED = 1u << 0,
  WY_COMPONENT_STATE_VISIBLE = 1u << 1,
  WY_COMPONENT_STATE_FOCUSED = 1u << 2,
  WY_COMPONENT_STATE_HOVERED = 1u << 3,
  WY_COMPONENT_STATE_PRESSED = 1u << 4,
  WY_COMPONENT_STATE_CHECKED = 1u << 5,
  WY_COMPONENT_STATE_SELECTED = 1u << 6,
  WY_COMPONENT_STATE_OPEN = 1u << 7,
  WY_COMPONENT_STATE_ACTIVE = 1u << 8,
  WY_COMPONENT_STATE_READ_ONLY = 1u << 9,
  WY_COMPONENT_STATE_SECURE = 1u << 10,
  /* Logical focus persists across pointer clicks; FOCUS_VISIBLE is set only
   * when focus visuals are justified (keyboard/programmatic focus, or a text
   * input that always shows its focus treatment). */
  WY_COMPONENT_STATE_FOCUS_VISIBLE = 1u << 11
};

enum {
  WY_ACTIVATION_POINTER = 1,
  WY_ACTIVATION_KEY,
  WY_ACTIVATION_A11Y,
  WY_ACTIVATION_PROGRAMMATIC
};

enum {
  WY_PROP_VISIBLE = 0x0001,
  WY_PROP_ENABLED = 0x0002,
  WY_PROP_FOCUSABLE = 0x0003,
  WY_PROP_FOCUSED = 0x0004,
  WY_PROP_DEBUG_NAME = 0x0005,
  WY_PROP_STYLE_SCOPE = 0x0006,
  WY_PROP_PARENT = 0x0007,
  WY_PROP_CHILD_COUNT = 0x0008,
  WY_PROP_TYPE_ID = 0x0009,
  WY_PROP_STABLE_ID = 0x000A,
  WY_PROP_TOOLTIP = 0x000B,
  WY_PROP_CURSOR = 0x000C,
  WY_PROP_OPACITY = 0x000D,
  WY_PROP_Z_INDEX = 0x000E,
  WY_PROP_STYLE = 0x000F,
  WY_PROP_LAYOUT_RECT = 0x0010,
  WY_PROP_BOUNDS = 0x0011,
  WY_PROP_LIFECYCLE_STATE = 0x0012,
  WY_PROP_TEXT = 0x0101,
  WY_PROP_TEXT_STYLE = 0x0102,
  WY_PROP_PLACEHOLDER = 0x0103,
  WY_PROP_TEXT_ALIGN = 0x0104,
  WY_PROP_TEXT_WRAP = 0x0105,
  WY_PROP_LINE_HEIGHT = 0x0106,
  WY_PROP_LETTER_SPACING = 0x0107,
  WY_PROP_TEXT_COLOR = 0x0108,
  WY_PROP_TEXT_SIZE = 0x0109,
  WY_PROP_FONT = 0x010A,
  WY_PROP_LABEL = 0x010B,
  WY_PROP_TITLE = 0x010C,
  WY_PROP_MESSAGE = 0x010D,
  WY_PROP_DESCRIPTION = 0x010E,
  /* IconButton icon resource handle. Only texture handles are accepted; font
   * handles are rejected with WY_ERR_INVALID_ARGUMENT. */
  WY_PROP_ICON = 0x010F,
  WY_PROP_VALUE_TEXT = 0x0110,
  WY_PROP_DISPLAY_TEXT = 0x0111,
  WY_PROP_MAX_LENGTH = 0x0112,
  WY_PROP_READ_ONLY = 0x0113,
  WY_PROP_SECURE = 0x0114,
  WY_PROP_INPUT_SCOPE = 0x0115,
  WY_PROP_CARET = 0x0116,
  WY_PROP_SELECTION_START = 0x0117,
  WY_PROP_SELECTION_END = 0x0118,
  WY_PROP_COMPOSITION_START = 0x0119,
  WY_PROP_COMPOSITION_END = 0x011A,
  WY_PROP_MULTILINE = 0x011B,
  WY_PROP_ACCEPT_TAB = 0x011C,
  /* Opt-in read-only selection/copy mode for Text previews, logs and details.
   * Plain Text keeps its historical non-selectable behavior when false. */
  WY_PROP_SELECTABLE = 0x011D,
  WY_PROP_VALUE = 0x0201,
  WY_PROP_MIN = 0x0202,
  WY_PROP_MAX = 0x0203,
  WY_PROP_STEP = 0x0204,
  WY_PROP_PROGRESS = 0x0205,
  WY_PROP_COUNT = 0x0206,
  WY_PROP_MAX_COUNT = 0x0207,
  WY_PROP_DURATION_MS = 0x0208,
  WY_PROP_DELAY_MS = 0x0209,
  WY_PROP_SIZE = 0x020A,
  WY_PROP_THICKNESS = 0x020B,
  WY_PROP_VERTICAL = 0x020C,
  WY_PROP_COLOR = 0x020D,
  WY_PROP_OFFSET = 0x020E,
  WY_PROP_MAX_OFFSET = 0x020F,
  WY_PROP_VIEWPORT_EXTENT = 0x0210,
  WY_PROP_CONTENT_EXTENT = 0x0211,
  WY_PROP_ITEM_HEIGHT = 0x0212,
  WY_PROP_SELECTED_INDEX = 0x0213,
  WY_PROP_ITEM_COUNT = 0x0214,
  WY_PROP_MATERIALIZED_COUNT = 0x0215,
  WY_PROP_FIRST_MATERIALIZED = 0x0216,
  WY_PROP_LAST_MATERIALIZED = 0x0217,
  WY_PROP_ORIENTATION = 0x0218,
  WY_PROP_REMAINING_MS = 0x0219,
  WY_PROP_QUEUE_COUNT = 0x021A,
  /* Native ScrollArea/Scrollbar indicator styling; colors default to the
   * neutral scrollbar palette and radius -1 selects the automatic pill. */
  WY_PROP_SCROLLBAR_TRACK_COLOR = 0x021B,
  WY_PROP_SCROLLBAR_THUMB_COLOR = 0x021C,
  WY_PROP_SCROLLBAR_THUMB_HOVER_COLOR = 0x021D,
  WY_PROP_SCROLLBAR_THUMB_PRESSED_COLOR = 0x021E,
  WY_PROP_SCROLLBAR_RADIUS = 0x021F,
  /* Choice/range intrinsic indicator theming. Size properties use 0 for the
   * legacy default; CONTROL_SIZE selects shared small/medium/large presets. */
  WY_PROP_CONTROL_SIZE = 0x0220,
  WY_PROP_INDICATOR_SIZE = 0x0221,
  WY_PROP_INDICATOR_COLOR = 0x0222,
  WY_PROP_INDICATOR_BORDER_COLOR = 0x0223,
  WY_PROP_INDICATOR_BACKGROUND_COLOR = 0x0224,
  WY_PROP_MARK_COLOR = 0x0225,
  WY_PROP_TRACK_COLOR = 0x0226,
  WY_PROP_TRACK_ACTIVE_COLOR = 0x0227,
  WY_PROP_THUMB_COLOR = 0x0228,
  WY_PROP_TRACK_SIZE = 0x0229,
  WY_PROP_THUMB_SIZE = 0x022A,
  WY_PROP_CHECKED = 0x0301,
  WY_PROP_SELECTED = 0x0302,
  WY_PROP_PRESSED = 0x0303,
  WY_PROP_HOVERED = 0x0304,
  WY_PROP_OPEN = 0x0305,
  WY_PROP_EXPANDED = 0x0306,
  WY_PROP_INDETERMINATE = 0x0307,
  WY_PROP_GROUP_ID = 0x0308,
  WY_PROP_RADIO_GROUP = 0x0309,
  WY_PROP_LAST_ACCEPTED = 0x030A,
  WY_PROP_ACTIVE = 0x030B,
  WY_PROP_FOCUS_TRAP = 0x030C,
  WY_PROP_RETURN_FOCUS = 0x030D,
  WY_PROP_CAN_UNDO = 0x030E,
  WY_PROP_CAN_REDO = 0x030F,
  WY_PROP_DRAGGING = 0x0310,
  WY_PROP_EDITABLE = 0x0311,
  /* ContextMenu component handle attached to any component: a right-click on
   * the component or its descendants opens that menu at the pointer. */
  WY_PROP_CONTEXT_MENU = 0x0312,
  WY_PROP_GAP = 0x0407,
  WY_PROP_PADDING = 0x0408,
  WY_PROP_MARGIN = 0x0409,
  WY_PROP_BACKGROUND = 0x040A,
  WY_PROP_BORDER_COLOR = 0x040B,
  WY_PROP_BORDER_WIDTH = 0x040C,
  WY_PROP_BORDER_RADIUS = 0x040D,
  WY_PROP_ALIGN_ITEMS = 0x0410,
  WY_PROP_JUSTIFY_CONTENT = 0x0411,
  WY_PROP_DATA_PROVIDER = 0x0501,
  WY_PROP_OVERSCAN = 0x0504,
  WY_PROP_RECYCLE = 0x0505,
  WY_PROP_VARIABLE_HEIGHT = 0x0506,
  /* Opt-in List row recipe mode. False (default) applies state styles to the
   * List host; true applies them as per-row recipes instead. */
  WY_PROP_ROW_STATE_STYLES = 0x0507,
  WY_PROP_ANCHOR = 0x0601,
  WY_PROP_PLACEMENT = 0x0602,
  WY_PROP_OFFSET_X = 0x0603,
  WY_PROP_OFFSET_Y = 0x0604,
  WY_PROP_MODAL = 0x0605,
  WY_PROP_CLOSE_ON_ESCAPE = 0x0606,
  WY_PROP_CLOSE_ON_BACKDROP = 0x0607,
  WY_PROP_CONFIRM_LABEL = 0x0608,
  WY_PROP_CANCEL_LABEL = 0x0609,
  WY_PROP_QUEUE_MAX = 0x060A,
  /* Overlay placement, layering and dismissal controls (WY_TYPE_POPUP). */
  WY_PROP_COLLISION_PADDING = 0x060C,
  WY_PROP_ARROW_SIZE = 0x060D,
  WY_PROP_MATCH_ANCHOR_WIDTH = 0x060E,
  WY_PROP_OVERLAY_RTL = 0x060F,
  WY_PROP_OVERLAY_Z = 0x0610,
  WY_PROP_CLOSE_ON_FOCUS_LOSS = 0x0611,
  WY_PROP_SCROLL_LOCK = 0x0612,
  WY_PROP_RETURN_FOCUS_FALLBACK = 0x0613,
  /* Read-only overlay observability properties. */
  WY_PROP_LAST_DISMISS_REASON = 0x0614,
  WY_PROP_OVERLAY_INERT = 0x0615,
  /* Attached trigger component handle on Popup/Modal/Notification; 0 detaches.
   * One trigger drives one overlay at a time (last attach wins). */
  WY_PROP_TRIGGER = 0x0616,
  WY_PROP_CARET_RECT = 0x0701,
  WY_PROP_IME_AREA = 0x0702,
  WY_PROP_COMPOSITION_TEXT = 0x0703,
  WY_PROP_CANDIDATE_COUNT = 0x0704,
  WY_PROP_IME_ACTIVE = 0x0706,
  WY_PROP_FOCUS_SCOPE = 0x0901,
  WY_PROP_FOCUSABLE_COUNT = 0x0902,
  /* For FocusScope, reports the live composite active index when an active
   * item is set; if no active item is set it falls back to the focused
   * descendant's index in the legacy focusable order (-1 when none). */
  WY_PROP_FOCUS_INDEX = 0x0903,
  /* FocusScope composite/roving-focus/selection controls. */
  WY_PROP_COMPOSITE_ORIENTATION = 0x0904,
  WY_PROP_COMPOSITE_LOOP = 0x0905,
  WY_PROP_COMPOSITE_SELECTION_MODE = 0x0906,
  WY_PROP_COMPOSITE_FOLLOW_FOCUS = 0x0907,
  WY_PROP_COMPOSITE_FOLLOW_SELECTION = 0x0908,
  WY_PROP_COMPOSITE_RTL = 0x0909,
  WY_PROP_COMPOSITE_TYPEAHEAD = 0x090A,
  WY_PROP_COMPOSITE_PAGE_STRIDE = 0x090B,
  WY_PROP_COMPOSITE_ACTIVE_INDEX = 0x090C,
  /* Explicit item key on any component inside a FocusScope (u64; 0 falls back
   * to ComponentData::stable_id). */
  WY_PROP_COMPOSITE_ITEM_KEY = 0x090D,
  WY_PROP_A11Y_ROLE = 0x0B01,
  WY_PROP_A11Y_NAME = 0x0B02,
  WY_PROP_A11Y_DESCRIPTION = 0x0B03,
  WY_PROP_A11Y_FLAGS = 0x0B04,
  WY_PROP_A11Y_VALUE_NOW = 0x0B05,
  /* Generic a11y relation handles (WY_VALUE_HANDLE; 0 clears; self is invalid;
   * active_descendant must be a live descendant of the owner). */
  WY_PROP_A11Y_LABELLED_BY = 0x0B06,
  WY_PROP_A11Y_DESCRIBED_BY = 0x0B07,
  WY_PROP_A11Y_CONTROLS = 0x0B08,
  WY_PROP_A11Y_OWNS = 0x0B09,
  WY_PROP_A11Y_ACTIVE_DESCENDANT = 0x0B0A,
  /* Generic invalid/required component state; no core validation rules. */
  WY_PROP_INVALID = 0x0B0B,
  WY_PROP_REQUIRED = 0x0B0C,
  WY_PROP_CAMERA = 0x0C01,
  WY_PROP_INSTANCE = 0x0C05,
  WY_PROP_PICKING = 0x0C08,
  WY_PROP_CLEAR_COLOR = 0x0C0B,
  WY_PROP_MSAA = 0x0C0C,
  WY_PROP_DEPTH = 0x0C0D,
  WY_PROP_RENDER_SCALE = 0x0C0E,
  WY_PROP_CONTINUOUS = 0x0C0F,
  WY_PROP_INSTANCE_COUNT = 0x0C10,
  WY_PROP_TERM_COLS = 0x0D01,
  WY_PROP_TERM_ROWS = 0x0D02,
  WY_PROP_TERM_FONT = 0x0D03,
  WY_PROP_TERM_FONT_SIZE = 0x0D04,
  WY_PROP_TERM_CELL_WIDTH = 0x0D05,
  WY_PROP_TERM_CELL_HEIGHT = 0x0D06,
  WY_PROP_TERM_SCROLLBACK_LIMIT = 0x0D07,
  WY_PROP_TERM_SCROLL_OFFSET = 0x0D08,
  WY_PROP_TERM_SCROLLBACK_ROWS = 0x0D09,
  WY_PROP_TERM_BUFFER_ROWS = 0x0D0A,
  WY_PROP_TERM_ALTERNATE_SCREEN = 0x0D0B,
  WY_PROP_TERM_CURSOR_VISIBLE = 0x0D0C,
  WY_PROP_TERM_CURSOR_ROW = 0x0D0D,
  WY_PROP_TERM_CURSOR_COL = 0x0D0E,
  WY_PROP_TERM_CURSOR_STYLE = 0x0D0F,
  WY_PROP_TERM_CURSOR_BLINK = 0x0D10,
  WY_PROP_TERM_TITLE = 0x0D11,
  WY_PROP_TERM_BELL_COUNT = 0x0D12,
  WY_PROP_TERM_MOUSE_MODE = 0x0D13,
  WY_PROP_TERM_FOCUS_REPORTING = 0x0D14,
  WY_PROP_TERM_BRACKETED_PASTE = 0x0D15,
  WY_PROP_TERM_APPLICATION_CURSOR = 0x0D16,
  WY_PROP_TERM_APPLICATION_KEYPAD = 0x0D17,
  WY_PROP_TERM_AUTO_WRAP = 0x0D18,
  WY_PROP_TERM_REVERSE_VIDEO = 0x0D19,
  WY_PROP_TERM_ORIGIN_MODE = 0x0D1A,
  WY_PROP_TERM_AUTO_FIT = 0x0D1B,
  WY_PROP_TERM_REFLOW = 0x0D1C,
  WY_PROP_TERM_BACKGROUND = 0x0D1D,
  WY_PROP_TERM_FOREGROUND = 0x0D1E,
  WY_PROP_TERM_CURSOR_COLOR = 0x0D1F,
  WY_PROP_TERM_CURSOR_TEXT_COLOR = 0x0D20,
  WY_PROP_TERM_SELECTION_COLOR = 0x0D21,
  WY_PROP_TERM_SEARCH_COLOR = 0x0D22,
  WY_PROP_TERM_LINK_COLOR = 0x0D23,
  WY_PROP_TERM_LINK_HOVER_COLOR = 0x0D24,
  WY_PROP_TERM_LINK_HOVER_BACKGROUND = 0x0D25,
  WY_PROP_TERM_SCROLLBAR_THUMB_COLOR = 0x0D26,
  WY_PROP_TERM_COMPOSITION_TEXT = 0x0D27,
  WY_PROP_TERM_SEARCH_ERROR = 0x0D28,
  WY_PROP_TERM_ACTIVE_SEARCH_MATCH = 0x0D29,
  WY_PROP_TERM_SEARCH_MATCH_COUNT = 0x0D2A,
  WY_PROP_TERM_HOVERED_LINK = 0x0D2B,
  WY_PROP_TERM_OSC52_CLIPBOARD = 0x0D2C,
  WY_PROP_TERM_SHOW_SCROLLBAR = 0x0D2D,
  WY_PROP_TERM_SELECTION_MODE = 0x0D2E,
  WY_PROP_TERM_IME_ACTIVE = 0x0D2F,
  /* MediaView component (type 29) properties, 0x0E00..0x0EFF. */
  WY_PROP_MEDIA_SOURCE = 0x0E01,
  WY_PROP_MEDIA_STATE = 0x0E02,
  WY_PROP_MEDIA_POSITION_MS = 0x0E03,
  WY_PROP_MEDIA_DURATION_MS = 0x0E04,
  WY_PROP_MEDIA_VOLUME = 0x0E05,
  WY_PROP_MEDIA_MUTED = 0x0E06,
  WY_PROP_MEDIA_LOOP = 0x0E07,
  WY_PROP_MEDIA_AUTOPLAY = 0x0E08,
  WY_PROP_MEDIA_PLAYBACK_RATE = 0x0E09,
  WY_PROP_MEDIA_CONTROLS_VISIBLE = 0x0E0A,
  WY_PROP_MEDIA_HAS_AUDIO = 0x0E0B,
  WY_PROP_MEDIA_HAS_VIDEO = 0x0E0C,
  WY_PROP_MEDIA_VIDEO_WIDTH = 0x0E0D,
  WY_PROP_MEDIA_VIDEO_HEIGHT = 0x0E0E,
  WY_PROP_MEDIA_TITLE = 0x0E0F,
  WY_PROP_MEDIA_ERROR = 0x0E10,
  WY_PROP_MEDIA_BUFFERING = 0x0E11,
  WY_PROP_MEDIA_AUDIO_ONLY = 0x0E12,
  WY_PROP_MEDIA_BACKEND_AVAILABLE = 0x0E13,
  WY_PROP_MEDIA_BACKEND_NAME = 0x0E14,
  /* Explicit local style/color options; no global theme is involved. */
  WY_PROP_MEDIA_BACKGROUND_COLOR = 0x0E15,
  WY_PROP_MEDIA_CONTROL_COLOR = 0x0E16,
  WY_PROP_MEDIA_TRACK_COLOR = 0x0E17,
  WY_PROP_MEDIA_ACCENT_COLOR = 0x0E18,
  WY_PROP_MEDIA_CONTROL_HEIGHT = 0x0E19,
  /* Generic component presence lifecycle properties, 0x0F00..0x0FFF, common to
   * all public component types (raw scene nodes are unsupported). Overlays and
   * component kits call PRESENCE_SHOW/HIDE around their own close flow; presence
   * does not replace overlay layer/dismissal mechanics. */
  WY_PROP_PRESENCE_PHASE = 0x0F01,       /* read-only i64: WY_PRESENCE_PHASE_* */
  WY_PROP_PRESENCE_ENTER_MS = 0x0F02,    /* i64 >= 0, default 0 (immediate) */
  WY_PROP_PRESENCE_EXIT_MS = 0x0F03,     /* i64 >= 0, default 0 (immediate) */
  WY_PROP_PRESENCE_HIDE_ON_EXIT = 0x0F04 /* bool, default true */
};

#define WY_PROP_VIEW3D_CAMERA WY_PROP_CAMERA
#define WY_PROP_VIEW3D_INSTANCE WY_PROP_INSTANCE
#define WY_PROP_VIEW3D_PICKING WY_PROP_PICKING
#define WY_PROP_VIEW3D_CLEAR_COLOR WY_PROP_CLEAR_COLOR
#define WY_PROP_VIEW3D_MSAA WY_PROP_MSAA
#define WY_PROP_VIEW3D_DEPTH WY_PROP_DEPTH
#define WY_PROP_VIEW3D_RENDER_SCALE WY_PROP_RENDER_SCALE
#define WY_PROP_VIEW3D_CONTINUOUS WY_PROP_CONTINUOUS
#define WY_PROP_VIEW3D_INSTANCE_COUNT WY_PROP_INSTANCE_COUNT

enum {
  WY_ACTION_FOCUS = 0x0001,
  WY_ACTION_BLUR = 0x0002,
  WY_ACTION_ACTIVATE = 0x0003,
  WY_ACTION_TOGGLE = 0x0004,
  WY_ACTION_SET_VALUE = 0x0005,
  WY_ACTION_INCREMENT = 0x0006,
  WY_ACTION_DECREMENT = 0x0007,
  WY_ACTION_OPEN = 0x0008,
  WY_ACTION_CLOSE = 0x0009,
  WY_ACTION_DISMISS = 0x000A,
  WY_ACTION_SUBMIT = 0x000B,
  WY_ACTION_CANCEL = 0x000C,
  WY_ACTION_CONFIRM = 0x000D,
  WY_ACTION_SELECT = 0x000E,
  WY_ACTION_CLEAR_SELECTION = 0x000F,
  WY_ACTION_SCROLL_TO = 0x0010,
  WY_ACTION_SCROLL_BY = 0x0011,
  WY_ACTION_ENSURE_VISIBLE = 0x0012,
  WY_ACTION_SELECT_INDEX = 0x0013,
  WY_ACTION_COPY = 0x0014,
  WY_ACTION_CUT = 0x0015,
  WY_ACTION_PASTE = 0x0016,
  WY_ACTION_UNDO = 0x0017,
  WY_ACTION_REDO = 0x0018,
  WY_ACTION_CLEAR = 0x0019,
  WY_ACTION_REFRESH = 0x001B,
  WY_ACTION_SHOW = 0x001C,
  WY_ACTION_HIDE = 0x001D,
  WY_ACTION_TICK = 0x001E,
  WY_ACTION_BEGIN_EDIT = 0x001F,
  WY_ACTION_END_EDIT = 0x0020,
  WY_ACTION_COMMIT_TEXT = 0x0021,
  WY_ACTION_SET_SELECTION = 0x0022,
  WY_ACTION_SET_CARET = 0x0023,
  WY_ACTION_FOCUS_FIRST = 0x0024,
  WY_ACTION_FOCUS_LAST = 0x0025,
  WY_ACTION_FOCUS_NEXT = 0x0026,
  WY_ACTION_FOCUS_PREV = 0x0027,
  WY_ACTION_ADD_FOCUSABLE = 0x0028,
  WY_ACTION_REMOVE_FOCUSABLE = 0x0029,
  WY_ACTION_CLEAR_FOCUSABLES = 0x002A,
  WY_ACTION_ACTIVATE_SCOPE = 0x002B,
  WY_ACTION_DEACTIVATE_SCOPE = 0x002C,
  WY_ACTION_APPEND_ITEM = 0x002D,
  WY_ACTION_REMOVE_ITEM = 0x002E,
  WY_ACTION_CLEAR_ITEMS = 0x002F,
  WY_ACTION_SET_ITEM_COUNT = 0x0030,
  WY_ACTION_SET_ITEM_TEXT = 0x0031,
  WY_ACTION_SET_TEXT_PROVIDER = 0x0032,
  WY_ACTION_ADVANCE = 0x0037,
  /* Opens a ContextMenu at an explicit scene-space point (args: x, y). */
  WY_ACTION_OPEN_AT = 0x0038,
  /* Requests a Popup close with an explicit WY_OVERLAY_DISMISS_REASON_* arg. */
  WY_ACTION_DISMISS_REASON = 0x0039,
  /* Attaches/detaches a trigger on Popup/Modal/Notification. Attach takes one
   * WY_VALUE_HANDLE argument; detach takes none and is idempotent. */
  WY_ACTION_ATTACH_TRIGGER = 0x003A,
  WY_ACTION_DETACH_TRIGGER = 0x003B,
  /* FocusScope composite/roving-focus/selection actions. */
  WY_ACTION_COMPOSITE_SET_ACTIVE = 0x003C,
  WY_ACTION_COMPOSITE_HOME = 0x003D,
  WY_ACTION_COMPOSITE_END = 0x003E,
  WY_ACTION_COMPOSITE_PAGE_UP = 0x003F,
  WY_ACTION_COMPOSITE_PAGE_DOWN = 0x0040,
  WY_ACTION_COMPOSITE_TYPEAHEAD = 0x0041,
  WY_ACTION_COMPOSITE_SELECT = 0x0042,
  WY_ACTION_COMPOSITE_SELECT_ALL = 0x0043,
  /* Generic component presence actions: idempotent show/hide transitions. */
  WY_ACTION_PRESENCE_SHOW = 0x0044,
  WY_ACTION_PRESENCE_HIDE = 0x0045,
  /* Dynamic slot composition actions; args: slot_id i64 > 0, child handle
   * (0 empty), optional name str; detach takes slot_id; clear takes no args. */
  WY_ACTION_SLOT_ATTACH = 0x0046,
  WY_ACTION_SLOT_DETACH = 0x0047,
  WY_ACTION_SLOT_CLEAR = 0x0048,
  WY_ACTION_CAMERA_SET = 0x0301,
  WY_ACTION_TRANSFORM_SET = 0x0302,
  WY_ACTION_PICK_AT = 0x0305,
  WY_ACTION_INSTANCE_ADD = 0x0306,
  WY_ACTION_INSTANCE_REMOVE = 0x0307,
  WY_ACTION_INSTANCE_CLEAR = 0x0308,
  WY_ACTION_REPAINT = 0x0309,
  WY_ACTION_TERM_WRITE = 0x0401,
  WY_ACTION_TERM_RESIZE = 0x0402,
  WY_ACTION_TERM_FIT = 0x0403,
  WY_ACTION_TERM_SET_CELL_SIZE = 0x0404,
  WY_ACTION_TERM_SCROLL_LINES = 0x0405,
  WY_ACTION_TERM_SCROLL_TO = 0x0406,
  WY_ACTION_TERM_SCROLL_TO_BOTTOM = 0x0407,
  WY_ACTION_TERM_SET_SELECTION = 0x0408,
  WY_ACTION_TERM_SET_SELECTION_MODE = 0x0409,
  WY_ACTION_TERM_COPY_SELECTION = 0x040A,
  WY_ACTION_TERM_PASTE_CLIPBOARD = 0x040B,
  WY_ACTION_TERM_PASTE = 0x040C,
  WY_ACTION_TERM_SEND_KEY = 0x040D,
  WY_ACTION_TERM_SEND_TEXT = 0x040E,
  WY_ACTION_TERM_SEARCH = 0x040F,
  WY_ACTION_TERM_SEARCH_NEXT = 0x0410,
  WY_ACTION_TERM_SEARCH_PREVIOUS = 0x0411,
  WY_ACTION_TERM_CLEAR_SEARCH = 0x0412,
  WY_ACTION_TERM_SCROLL_TO_MATCH = 0x0413,
  WY_ACTION_TERM_ACTIVATE_LINK = 0x0414,
  WY_ACTION_TERM_SET_PALETTE_COLOR = 0x0415,
  WY_ACTION_TERM_RESET_PALETTE = 0x0416,
  WY_ACTION_TERM_CLEAR_SCROLLBACK = 0x0417,
  WY_ACTION_TERM_RESET = 0x0418,
  WY_ACTION_TERM_REFRESH_A11Y = 0x0419,
  WY_ACTION_TERM_TAKE_OUTPUT = 0x041A,
  /* MediaView actions, 0x0500..0x05FF. */
  WY_ACTION_MEDIA_PLAY = 0x0501,
  WY_ACTION_MEDIA_PAUSE = 0x0502,
  WY_ACTION_MEDIA_STOP = 0x0503,
  WY_ACTION_MEDIA_TOGGLE = 0x0504,
  WY_ACTION_MEDIA_SEEK = 0x0505,
  WY_ACTION_MEDIA_SEEK_RELATIVE = 0x0506,
  WY_ACTION_MEDIA_SET_VOLUME = 0x0507,
  WY_ACTION_MEDIA_MUTE = 0x0508,
  WY_ACTION_MEDIA_RELOAD = 0x0509
};

#define WY_ACTION_VIEW3D_CAMERA_SET WY_ACTION_CAMERA_SET
#define WY_ACTION_VIEW3D_TRANSFORM_SET WY_ACTION_TRANSFORM_SET
#define WY_ACTION_VIEW3D_PICK_AT WY_ACTION_PICK_AT
#define WY_ACTION_VIEW3D_INSTANCE_ADD WY_ACTION_INSTANCE_ADD
#define WY_ACTION_VIEW3D_INSTANCE_REMOVE WY_ACTION_INSTANCE_REMOVE
#define WY_ACTION_VIEW3D_INSTANCE_CLEAR WY_ACTION_INSTANCE_CLEAR
#define WY_ACTION_VIEW3D_REPAINT WY_ACTION_REPAINT

enum {
  WY_QUERY_INFO = 0x0001,
  WY_QUERY_LAYOUT = 0x0002,
  WY_QUERY_BOUNDS = 0x0003,
  WY_QUERY_A11Y = 0x0004,
  WY_QUERY_COMPUTED_STYLE = 0x0005,
  WY_QUERY_STYLE = 0x0006,
  WY_QUERY_CHILDREN = 0x0008,
  WY_QUERY_PARENT = 0x0009,
  WY_QUERY_STATE = 0x000A,
  WY_QUERY_SLOTS = 0x0010,
  WY_QUERY_TEXT_CARET_AT = 0x0101,
  WY_QUERY_TEXT_OFFSET_AT = 0x0102,
  WY_QUERY_CARET_RECT = 0x0103,
  WY_QUERY_SELECTION_RECTS = 0x0104,
  WY_QUERY_LINE_COUNT = 0x0105,
  WY_QUERY_LINE_METRICS = 0x0106,
  WY_QUERY_TEXT_METRICS = 0x0107,
  WY_QUERY_ITEM_COUNT = 0x0201,
  WY_QUERY_ITEM_AT = 0x0202,
  WY_QUERY_VISIBLE_RANGE = 0x0203,
  WY_QUERY_ITEM_TEXT = 0x0204,
  WY_QUERY_ITEM_RECT = 0x0205,
  WY_QUERY_SCROLL_METRICS = 0x0206,
  WY_QUERY_DATA_PROVIDER = 0x0207,
  WY_QUERY_COMPOSITION = 0x0301,
  WY_QUERY_CANDIDATES = 0x0302,
  WY_QUERY_IME_AREA = 0x0303,
  WY_QUERY_TEXT_INPUT_STATE = 0x0304,
  WY_QUERY_STYLE_STATE = 0x0503,
  WY_QUERY_RAY_PICK = 0x0701,
  WY_QUERY_CAMERA = 0x0702,
  WY_QUERY_VIEW_BOUNDS = 0x0703,
  WY_QUERY_3D_CAPS = 0x0705,
  WY_QUERY_TERM_CELL_AT = 0x0801,
  WY_QUERY_TERM_ROW_TEXT = 0x0802,
  WY_QUERY_TERM_METRICS = 0x0803,
  WY_QUERY_TERM_SELECTION = 0x0804,
  WY_QUERY_TERM_SELECTED_TEXT = 0x0805,
  WY_QUERY_TERM_SEARCH_MATCHES = 0x0806,
  WY_QUERY_TERM_LINKS = 0x0807,
  WY_QUERY_TERM_LINK_AT = 0x0808,
  WY_QUERY_TERM_ACCESSIBILITY_LINES = 0x0809,
  WY_QUERY_TERM_ACCESSIBILITY_CELLS = 0x080A,
  WY_QUERY_TERM_PALETTE_COLOR = 0x080B,
  /* MediaView queries, 0x0900..0x09FF. */
  WY_QUERY_MEDIA_STATE = 0x0901,
  WY_QUERY_MEDIA_POSITION = 0x0902,
  WY_QUERY_MEDIA_DURATION = 0x0903,
  WY_QUERY_MEDIA_BACKEND = 0x0904,
  /* Generic overlay layer and placement records. */
  WY_QUERY_OVERLAY_LAYER = 0x0A01,
  WY_QUERY_OVERLAY_PLACEMENT = 0x0A02,
  /* FocusScope composite records. */
  WY_QUERY_COMPOSITE_STATE = 0x0A03,
  WY_QUERY_COMPOSITE_ITEM = 0x0A04,
  /* Generic component presence record (wy_presence_state in item.data). */
  WY_QUERY_PRESENCE = 0x0A05,
  /* Generic a11y relations/validation record (wy_a11y_relations in item.data). */
  WY_QUERY_A11Y_RELATIONS = 0x0A06
};

#define WY_QUERY_VIEW3D_RAY_PICK WY_QUERY_RAY_PICK
#define WY_QUERY_VIEW3D_CAMERA WY_QUERY_CAMERA
#define WY_QUERY_VIEW3D_VIEW_BOUNDS WY_QUERY_VIEW_BOUNDS
#define WY_QUERY_VIEW3D_3D_CAPS WY_QUERY_3D_CAPS

enum {
  WY_STYLE_PROPERTY_COLOR = 1,
  WY_STYLE_PROPERTY_BACKGROUND,
  WY_STYLE_PROPERTY_BORDER,
  WY_STYLE_PROPERTY_RADIUS,
  WY_STYLE_PROPERTY_SHADOW,
  WY_STYLE_PROPERTY_OPACITY,
  WY_STYLE_PROPERTY_CURSOR,
  WY_STYLE_PROPERTY_TYPOGRAPHY,
  WY_STYLE_PROPERTY_SPACING,
  WY_STYLE_PROPERTY_LAYOUT
};

enum {
  WY_STYLE_STATE_NORMAL = 1,
  WY_STYLE_STATE_HOVER,
  WY_STYLE_STATE_PRESSED,
  WY_STYLE_STATE_DISABLED,
  WY_STYLE_STATE_FOCUS,
  WY_STYLE_STATE_SELECTED,
  WY_STYLE_STATE_ERROR
};

/* The live wenyi.h role enum ends at progress; the registry/contract also
 * defines role metadata 14..19. Values are plain constants, not a second enum
 * field type. */
enum {
  WY_A11Y_ROLE_GROUP = 14,
  WY_A11Y_ROLE_TOOLTIP = 15,
  WY_A11Y_ROLE_STATUS = 16,
  WY_A11Y_ROLE_ALERT = 17,
  WY_A11Y_ROLE_MENU = 18,
  WY_A11Y_ROLE_MENU_ITEM = 19
};

enum {
  WY_FEATURE_COMPONENT_RUNTIME = 0,
  WY_FEATURE_CONTENT_REGISTRY = 1,
  WY_FEATURE_STYLE_PRIMITIVES = 2,
  WY_FEATURE_TEXT_INPUT = 3,
  WY_FEATURE_COMPONENT_SUBSCRIPTIONS = 4,
  WY_FEATURE_2D_ANIMATION = 5,
  WY_FEATURE_DIAGNOSTICS = 6,
  WY_FEATURE_3D = 7,
  WY_FEATURE_CONTEXT_POST = 8,
  WY_FEATURE_APP_SUBSCRIPTIONS = 9,
  WY_FEATURE_APP_DEFINED_TYPES = 10
};

typedef struct wy_prop {
  uint32_t struct_size;
  uint32_t id;
  wy_value value;
} wy_prop;

#define WY_PROP_MIN_SIZE ((uint32_t)sizeof(wy_prop))

/* Item flags carried by wy_data_item.flags. List ignores unknown flags;
 * ContextMenu uses them to expose disabled and separator rows. */
enum { WY_DATA_ITEM_FLAG_DISABLED = 1u << 0, WY_DATA_ITEM_FLAG_SEPARATOR = 1u << 1 };

/* List/ContextMenu data-provider contract. Strings written by callbacks are
 * borrowed for the duration of the call and copied by the owner. */
typedef struct wy_data_item {
  uint32_t struct_size;
  uint32_t flags;
  float height;
  int32_t a11y_role;
  uint32_t reserved0;
  wy_str text;
  wy_str a11y_name;
  uint64_t reserved[2];
} wy_data_item;

#define WY_DATA_ITEM_MIN_SIZE ((uint32_t)sizeof(wy_data_item))

typedef wy_status(WY_CALL* wy_data_count_fn)(void* user, uint32_t* out_count);
typedef wy_status(WY_CALL* wy_data_item_fn)(void* user, uint32_t index, wy_data_item* out);
typedef wy_status(WY_CALL* wy_data_text_fn)(void* user, uint32_t index, wy_str* out);
/* Optional List row-template builder. It is called for each materialized or
 * recycled row with the row host Box node owned by the List (`host`), after the
 * host geometry and row index metadata are updated. The builder may create or
 * update child nodes/components under `host`; it must not destroy, reparent or
 * take ownership of `host`. Child nodes are cleared before a recycled host is
 * rebound to a new row index. */
typedef wy_status(WY_CALL* wy_data_row_fn)(void* user, wy_context* ctx, uint32_t index,
                                           wy_node host);

typedef struct wy_data_provider {
  uint32_t struct_size;
  uint32_t flags;
  void* user;
  wy_data_count_fn count;
  wy_data_item_fn item;
  wy_data_text_fn text;
  uint64_t reserved[2];
  wy_data_row_fn row_builder;
} wy_data_provider;

#define WY_DATA_PROVIDER_MIN_SIZE ((uint32_t)sizeof(wy_data_provider))

/* Borrowed records returned through wy_query_item.data. */
typedef struct wy_scroll_metrics {
  uint32_t struct_size;
  uint32_t flags;
  double offset;
  double max_offset;
  double viewport_extent;
  double content_extent;
  int64_t first_visible;
  int64_t last_visible;
  int64_t item_count;
  uint64_t reserved[2];
} wy_scroll_metrics;

#define WY_SCROLL_METRICS_MIN_SIZE ((uint32_t)sizeof(wy_scroll_metrics))

typedef struct wy_visible_range {
  uint32_t struct_size;
  uint32_t count;
  int64_t first;
  int64_t last;
  uint64_t reserved[2];
} wy_visible_range;

#define WY_VISIBLE_RANGE_MIN_SIZE ((uint32_t)sizeof(wy_visible_range))

typedef struct wy_text_input_state {
  uint32_t struct_size;
  uint32_t flags;
  int32_t caret;
  int32_t selection_start;
  int32_t selection_end;
  int32_t composition_start;
  int32_t composition_end;
  uint32_t candidate_count;
  uint32_t ime_active;
  uint32_t secure;
  uint32_t read_only;
  uint32_t multiline;
  uint64_t reserved[2];
} wy_text_input_state;

#define WY_TEXT_INPUT_STATE_MIN_SIZE ((uint32_t)sizeof(wy_text_input_state))

typedef struct wy_line_metrics {
  uint32_t struct_size;
  uint32_t line_index;
  int32_t byte_start;
  int32_t byte_end;
  float x;
  float y;
  float width;
  float height;
  uint64_t reserved[2];
} wy_line_metrics;

#define WY_LINE_METRICS_MIN_SIZE ((uint32_t)sizeof(wy_line_metrics))

/* Terminal cell/row/selection query records. Text is delivered separately
 * through wy_query_item.text and is borrowed for the callback only. */
enum {
  WY_COMPONENT_TERM_CELL_CONTINUATION = 1u << 0,
  WY_COMPONENT_TERM_CELL_DEFAULT_FG = 1u << 1,
  WY_COMPONENT_TERM_CELL_DEFAULT_BG = 1u << 2,
  WY_COMPONENT_TERM_CELL_BOLD = 1u << 3,
  WY_COMPONENT_TERM_CELL_ITALIC = 1u << 4,
  WY_COMPONENT_TERM_CELL_BLINK = 1u << 5,
  WY_COMPONENT_TERM_CELL_REVERSE = 1u << 6,
  WY_COMPONENT_TERM_CELL_CONCEAL = 1u << 7,
  WY_COMPONENT_TERM_CELL_STRIKE = 1u << 8,
  WY_COMPONENT_TERM_CELL_SMALL = 1u << 9,
  WY_COMPONENT_TERM_CELL_WIDE = 1u << 10,
  WY_COMPONENT_TERM_CELL_SELECTED = 1u << 11,
  WY_COMPONENT_TERM_CELL_CURSOR = 1u << 12,
  WY_COMPONENT_TERM_CELL_SEARCH_MATCH = 1u << 13,
  WY_COMPONENT_TERM_CELL_DOUBLE_WIDTH_LINE = 1u << 14,
  WY_COMPONENT_TERM_CELL_DOUBLE_HEIGHT_TOP = 1u << 15,
  WY_COMPONENT_TERM_CELL_DOUBLE_HEIGHT_BOTTOM = 1u << 16
};

enum {
  WY_COMPONENT_TERM_ROW_CONTINUATION = 1u << 0,
  WY_COMPONENT_TERM_ROW_CURSOR_ROW = 1u << 1,
  WY_COMPONENT_TERM_ROW_ALTERNATE_SCREEN = 1u << 2
};

enum {
  WY_COMPONENT_TERM_METRICS_ALTERNATE_SCREEN = 1u << 0,
  WY_COMPONENT_TERM_METRICS_CURSOR_VISIBLE = 1u << 1,
  WY_COMPONENT_TERM_METRICS_CURSOR_BLINK = 1u << 2,
  WY_COMPONENT_TERM_METRICS_MOUSE_TRACKING = 1u << 3,
  WY_COMPONENT_TERM_METRICS_FOCUS_REPORTING = 1u << 4,
  WY_COMPONENT_TERM_METRICS_BRACKETED_PASTE = 1u << 5,
  WY_COMPONENT_TERM_METRICS_APPLICATION_CURSOR = 1u << 6,
  WY_COMPONENT_TERM_METRICS_APPLICATION_KEYPAD = 1u << 7,
  WY_COMPONENT_TERM_METRICS_AUTO_WRAP = 1u << 8,
  WY_COMPONENT_TERM_METRICS_REVERSE_VIDEO = 1u << 9,
  WY_COMPONENT_TERM_METRICS_ORIGIN_MODE = 1u << 10,
  WY_COMPONENT_TERM_METRICS_SCROLLBAR_VISIBLE = 1u << 11,
  WY_COMPONENT_TERM_METRICS_IME_ACTIVE = 1u << 12
};

enum { WY_COMPONENT_TERM_SELECTION_ACTIVE = 1u << 0, WY_COMPONENT_TERM_SELECTION_BLOCK = 1u << 1 };

enum { WY_COMPONENT_TERM_LINK_EXPLICIT = 1u << 0 };

typedef struct wy_component_term_cell {
  uint32_t struct_size;
  uint32_t flags; /* WY_COMPONENT_TERM_CELL_* */
  int32_t buffer_row;
  int32_t col;
  int32_t width;          /* 0 continuation, 1 narrow, 2 wide */
  int32_t font;           /* SGR font slot 0..9 */
  int32_t underline;      /* 0 off, 1 single, 2 double, 3 curly */
  int32_t baseline;       /* 0 normal, 1 raised, 2 lowered */
  uint32_t double_height; /* 0, 1 top, 2 bottom */
  uint32_t double_width;
  uint32_t reserved0;
  wy_color fg;
  wy_color bg;
  wy_color resolved_fg;
  wy_color resolved_bg;
  uint64_t reserved[2];
} wy_component_term_cell;

#define WY_COMPONENT_TERM_CELL_MIN_SIZE ((uint32_t)sizeof(wy_component_term_cell))

typedef struct wy_component_term_row {
  uint32_t struct_size;
  uint32_t flags; /* WY_COMPONENT_TERM_ROW_* */
  int32_t buffer_row;
  int32_t cols;
  int32_t cursor_col;
  uint32_t reserved0;
  uint64_t reserved[2];
} wy_component_term_row;

#define WY_COMPONENT_TERM_ROW_MIN_SIZE ((uint32_t)sizeof(wy_component_term_row))

typedef struct wy_component_term_metrics {
  uint32_t struct_size;
  uint32_t flags; /* WY_COMPONENT_TERM_METRICS_* */
  int32_t cols;
  int32_t rows;
  int32_t scrollback_rows;
  int32_t scrollback_limit;
  int32_t buffer_rows;
  int32_t scroll_offset;
  int32_t cursor_row;
  int32_t cursor_col;
  int32_t cursor_style; /* 0 block, 1 underline, 2 bar */
  int32_t mouse_mode;   /* 0 none, 1 click, 2 drag, 3 move */
  int32_t selection_mode;
  int32_t search_match_count;
  int32_t active_search_match;
  float cell_width;
  float cell_height;
  float font_size;
  float baseline;
  float scrollbar_thumb_top;
  float scrollbar_thumb_height;
  float scrollbar_width;
  uint32_t reserved0;
  uint64_t reserved[4];
} wy_component_term_metrics;

#define WY_COMPONENT_TERM_METRICS_MIN_SIZE ((uint32_t)sizeof(wy_component_term_metrics))

typedef struct wy_component_term_selection {
  uint32_t struct_size;
  uint32_t flags; /* WY_COMPONENT_TERM_SELECTION_* */
  int32_t start_row;
  int32_t start_col;
  int32_t end_row;
  int32_t end_col;
  uint32_t reserved0;
  uint64_t reserved[2];
} wy_component_term_selection;

#define WY_COMPONENT_TERM_SELECTION_MIN_SIZE ((uint32_t)sizeof(wy_component_term_selection))

typedef struct wy_component_term_search_match {
  uint32_t struct_size;
  uint32_t flags;
  int32_t row;
  int32_t col;
  int32_t end_row;
  int32_t end_col;
  int32_t length; /* display columns spanned */
  uint32_t reserved0;
  uint64_t reserved[2];
} wy_component_term_search_match;

#define WY_COMPONENT_TERM_SEARCH_MATCH_MIN_SIZE ((uint32_t)sizeof(wy_component_term_search_match))

typedef struct wy_component_term_link {
  uint32_t struct_size;
  uint32_t flags; /* WY_COMPONENT_TERM_LINK_* */
  int32_t start_row;
  int32_t start_col;
  int32_t end_row;
  int32_t end_col;
  uint32_t reserved0;
  uint64_t reserved[2];
} wy_component_term_link;

#define WY_COMPONENT_TERM_LINK_MIN_SIZE ((uint32_t)sizeof(wy_component_term_link))

/* View3D capability bits returned by WY_QUERY_3D_CAPS. Bits follow the
 * schema 3d_capabilities ids (bit = id - 1). Only implemented capabilities
 * are advertised. */
enum {
  WY_VIEW3D_CAP_VIEW3D_COMPONENT = 1u << 0,
  WY_VIEW3D_CAP_SCENE_GRAPH = 1u << 1,
  WY_VIEW3D_CAP_PBR_MATERIAL = 1u << 2,
  WY_VIEW3D_CAP_TEXTURE_SAMPLING = 1u << 3,
  WY_VIEW3D_CAP_CAMERA = 1u << 4,
  WY_VIEW3D_CAP_TRANSFORM_ANIMATION = 1u << 5,
  WY_VIEW3D_CAP_MATERIAL_ANIMATION = 1u << 6,
  WY_VIEW3D_CAP_CAMERA_ANIMATION = 1u << 7,
  WY_VIEW3D_CAP_RAY_PICK = 1u << 8,
  WY_VIEW3D_CAP_DPI_RESIZE = 1u << 9,
  WY_VIEW3D_CAP_MULTI_WINDOW = 1u << 10
};

/* View3D ray-pick query record and WY_COMPONENT_EVENT_PICKED payload detail
 * delivered through WY_QUERY_RAY_PICK item.data. Coordinates are component
 * layout-local logical units with the origin at the View3D viewport top-left.
 * The event payload itself carries the hit instance handle (handle kind, 0
 * when missed) and event.index carries the zero-based instance index (-1 when
 * missed). */
enum { WY_COMPONENT_VIEW3D_PICK_HIT = 1u << 0 };

typedef struct wy_component_view3d_pick {
  uint32_t struct_size;
  uint32_t flags; /* WY_COMPONENT_VIEW3D_PICK_HIT when a triangle was hit */
  wy_instance instance;
  uint64_t instance_index; /* zero-based view instance slot */
  uint32_t instance_id;    /* 1-based renderer id, 0 on miss */
  uint32_t reserved0;
  float depth;    /* normalized device depth in [0, 1], 0 nearest */
  float distance; /* world-space eye distance to the hit point */
  float hit[3];   /* world-space hit point */
  uint64_t reserved[2];
} wy_component_view3d_pick;

#define WY_COMPONENT_VIEW3D_PICK_MIN_SIZE ((uint32_t)sizeof(wy_component_view3d_pick))

/* MediaView backend/state snapshot delivered through WY_QUERY_MEDIA_BACKEND
 * item.data (borrowed for the callback). backend_name and error point into
 * component-owned strings that remain valid until the next MediaView mutation
 * or component destruction. */
typedef struct wy_component_media_backend {
  uint32_t struct_size;
  uint32_t available;
  uint32_t state;     /* WY_MEDIA_STATE_* */
  uint32_t buffering; /* 0/1 */
  int64_t position_ms;
  int64_t duration_ms;
  uint32_t video_width;
  uint32_t video_height;
  uint32_t has_audio;
  uint32_t has_video;
  uint32_t muted;
  uint32_t loop;
  double volume;
  double playback_rate;
  wy_str backend_name;
  wy_str error;
  uint64_t reserved[4];
} wy_component_media_backend;

#define WY_COMPONENT_MEDIA_BACKEND_MIN_SIZE ((uint32_t)sizeof(wy_component_media_backend))

typedef struct wy_slot {
  uint32_t struct_size;
  uint32_t slot_id;
  uint32_t flags;
  uint32_t reserved0;
  wy_component child; /* 0 for an empty slot */
  wy_str name;
  uint64_t reserved[2];
} wy_slot;

#define WY_SLOT_MIN_SIZE ((uint32_t)sizeof(wy_slot))

typedef struct wy_component_desc {
  uint32_t struct_size;
  uint32_t type_id;
  uint32_t flags;
  uint32_t reserved0;
  wy_component parent;
  wy_str debug_name;
  wy_str a11y_name;
  int32_t a11y_role;
  uint32_t a11y_flags;
  const wy_prop* props;
  uint32_t prop_count;
  uint32_t reserved1;
  const wy_slot* slots;
  uint32_t slot_count;
  uint32_t reserved2;
  const wy_style* style;
  const wy_text_style* text_style;
  uint64_t reserved[4];
} wy_component_desc;

#define WY_COMPONENT_DESC_MIN_SIZE ((uint32_t)sizeof(wy_component_desc))

typedef struct wy_component_info {
  uint32_t struct_size;
  uint32_t type_id;   /* 0 for Canvas/Image/raw scene nodes */
  uint32_t node_kind; /* WY_NODE_* */
  uint32_t flags;
  uint32_t state; /* WY_COMPONENT_STATE_* */
  uint32_t reserved0;
  wy_component parent;
  wy_window* window;
  uint64_t stable_id;
  uint32_t child_count;
  uint32_t index;
  uint64_t reserved[2];
} wy_component_info;

#define WY_COMPONENT_INFO_MIN_SIZE ((uint32_t)sizeof(wy_component_info))

typedef struct wy_component_event {
  uint32_t struct_size;
  uint32_t event_id;
  uint32_t event_class; /* bit index 0..63 */
  uint32_t phase;       /* 0 capture, 1 target, 2 bubble */
  uint32_t flags;       /* WY_COMPONENT_EVENT_FLAG_* */
  uint32_t reserved0;
  wy_component target;
  wy_component current_target;
  uint64_t timestamp_us;
  uint64_t modifiers;
  wy_value payload;
  wy_str text; /* text_input/editing input, selected candidate, dropped text */
  const wy_str* strings;
  uint32_t string_count;
  int32_t index;
  /* Raw input record. The fields are zero for semantic events and for event
   * kinds that do not carry the corresponding input channel. */
  float pointer_x;
  float pointer_y;
  float delta_x;
  float delta_y;
  float pressure;
  float gesture_scale;
  int32_t pointer_id;
  int32_t pointer_type;
  int32_t button;
  int32_t key;
  uint32_t repeat;
  int32_t gesture;
  int32_t selection_start;
  int32_t selection_end;
  int32_t composition_start;
  int32_t composition_end;
  int32_t candidate_count;
  int32_t selected_candidate;
  uint64_t reserved[2];
} wy_component_event;

#define WY_COMPONENT_EVENT_MIN_SIZE ((uint32_t)sizeof(wy_component_event))

typedef struct wy_query_item {
  uint32_t struct_size;
  uint32_t query_id;
  uint32_t index;
  uint32_t count;
  uint32_t flags;
  uint32_t reserved0;
  wy_str key;
  wy_value value;
  wy_str text;
  const void* data; /* borrowed, callback-scoped */
  uint64_t data_size;
  uint64_t reserved[2];
} wy_query_item;

#define WY_QUERY_ITEM_MIN_SIZE ((uint32_t)sizeof(wy_query_item))

/* 2D property animation. Keys are copied by wy_animation_create. */
enum {
  WY_EASING_LINEAR = 0,
  WY_EASING_EASE_IN = 1,
  WY_EASING_EASE_OUT = 2,
  WY_EASING_EASE_IN_OUT = 3,
  WY_EASING_STEP = 4
};

enum {
  WY_ANIMATION_STATE_IDLE = 0,
  WY_ANIMATION_STATE_PLAYING = 1,
  WY_ANIMATION_STATE_PAUSED = 2,
  WY_ANIMATION_STATE_COMPLETED = 3,
  WY_ANIMATION_STATE_STOPPED = 4
};

enum {
  WY_ANIMATION_DIRECTION_NORMAL = 0,
  WY_ANIMATION_DIRECTION_REVERSE = 1,
  WY_ANIMATION_DIRECTION_ALTERNATE = 2,
  WY_ANIMATION_DIRECTION_ALTERNATE_REVERSE = 3
};

enum {
  WY_ANIMATION_FILL_NONE = 0,
  WY_ANIMATION_FILL_FORWARDS = 1,
  WY_ANIMATION_FILL_BACKWARDS = 2,
  WY_ANIMATION_FILL_BOTH = 3
};

typedef struct wy_animation_key {
  uint32_t struct_size;
  uint32_t flags;
  uint32_t prop;   /* component property ID */
  uint32_t easing; /* WY_EASING_* */
  double time;     /* 0..1 normalized timeline position */
  wy_value value;
  uint64_t reserved[2];
} wy_animation_key;

#define WY_ANIMATION_KEY_MIN_SIZE ((uint32_t)sizeof(wy_animation_key))

typedef struct wy_animation_desc {
  uint32_t struct_size;
  uint32_t flags;
  wy_component target;
  uint32_t key_count;
  uint32_t reserved0;
  const wy_animation_key* keys;
  uint32_t duration_ms;
  uint32_t delay_ms;
  uint32_t iteration_count; /* 0 = infinite */
  uint32_t direction;
  uint32_t fill_mode;
  uint32_t reserved1;
  uint64_t reserved[4];
} wy_animation_desc;

#define WY_ANIMATION_DESC_MIN_SIZE ((uint32_t)sizeof(wy_animation_desc))

typedef struct wy_animation_info {
  uint32_t struct_size;
  uint32_t state; /* WY_ANIMATION_STATE_* */
  uint32_t current_time_ms;
  uint32_t duration_ms;
  uint32_t iteration;
  uint32_t flags;
  uint64_t reserved[2];
} wy_animation_info;

#define WY_ANIMATION_INFO_MIN_SIZE ((uint32_t)sizeof(wy_animation_info))

typedef wy_status(WY_CALL* wy_task_fn)(void* user);
typedef wy_status(WY_CALL* wy_query_fn)(void* user, const wy_query_item* item);
typedef int32_t(WY_CALL* wy_component_event_fn)(void* user, const wy_component_event* event);

/* ABI identity and content registry. */
WY_API wy_status WY_CALL wy_abi_query(wy_abi_identity* out);
WY_API wy_status WY_CALL wy_abi_check(const wy_abi_request* request, wy_abi_report* out);
WY_API int32_t WY_CALL wy_abi_supports(uint64_t feature_bit);
WY_API wy_status WY_CALL wy_abi_build_id(wy_str* out);
WY_API wy_status WY_CALL wy_abi_lock_hash(wy_str* out);
WY_API wy_status WY_CALL wy_status_name(wy_status status, wy_str* out);
WY_API wy_status WY_CALL wy_error_domain_name(int32_t domain, wy_str* out);
WY_API wy_status WY_CALL wy_registry_count(uint32_t kind, uint32_t owner, uint32_t* out_count);
WY_API wy_status WY_CALL wy_registry_at(uint32_t kind, uint32_t owner, uint32_t index,
                                        wy_metadata* out);
WY_API wy_status WY_CALL wy_registry_get(uint32_t kind, uint32_t owner, uint32_t id,
                                         wy_metadata* out);

/* Owner thread, structured error. */
WY_API int32_t WY_CALL wy_context_is_owner_thread(wy_context* ctx);
WY_API wy_status WY_CALL wy_context_get_error(wy_context* ctx, wy_error* out);
WY_API wy_status WY_CALL wy_context_clear_error(wy_context* ctx);

/* Generic component runtime. */
WY_API wy_status WY_CALL wy_component_create(wy_context* ctx, const wy_component_desc* desc,
                                             wy_component* out);
WY_API wy_status WY_CALL wy_component_destroy(wy_context* ctx, wy_component component);
WY_API int32_t WY_CALL wy_component_is_valid(wy_context* ctx, wy_component component);
WY_API wy_status WY_CALL wy_component_get_info(wy_context* ctx, wy_component component,
                                               wy_component_info* out);
WY_API wy_status WY_CALL wy_component_set(wy_context* ctx, wy_component component, uint32_t prop,
                                          const wy_value* value);
WY_API wy_status WY_CALL wy_component_get(wy_context* ctx, wy_component component, uint32_t prop,
                                          wy_value* out);
WY_API wy_status WY_CALL wy_component_set_many(wy_context* ctx, wy_component component,
                                               const wy_prop* props, uint32_t count);
WY_API wy_status WY_CALL wy_component_get_many(wy_context* ctx, wy_component component,
                                               wy_prop* props, uint32_t count);
WY_API wy_status WY_CALL wy_component_reset(wy_context* ctx, wy_component component, uint32_t prop);
WY_API wy_status WY_CALL wy_component_subscribe(wy_context* ctx, wy_component component,
                                                uint64_t class_mask, uint32_t event_id,
                                                wy_component_event_fn fn, void* user,
                                                wy_subscription* out);
WY_API wy_status WY_CALL wy_component_unsubscribe(wy_context* ctx, wy_subscription subscription);
WY_API wy_status WY_CALL wy_component_invoke(wy_context* ctx, wy_component component,
                                             uint32_t action, const wy_value* args, uint32_t argc,
                                             wy_value* result);
WY_API wy_status WY_CALL wy_component_query(wy_context* ctx, wy_component component, uint32_t query,
                                            const wy_value* args, uint32_t argc, wy_query_fn fn,
                                            void* user);
WY_API wy_status WY_CALL wy_component_set_style(wy_context* ctx, wy_component component,
                                                const wy_style* style);
WY_API wy_status WY_CALL wy_component_get_style(wy_context* ctx, wy_component component,
                                                wy_style* out);
WY_API wy_status WY_CALL wy_component_set_state_style(wy_context* ctx, wy_component component,
                                                      uint32_t state, const wy_style* style);
WY_API wy_status WY_CALL wy_component_get_state_style(wy_context* ctx, wy_component component,
                                                      uint32_t state, wy_style* out);
WY_API wy_status WY_CALL wy_component_clear_state_style(wy_context* ctx, wy_component component,
                                                        uint32_t state);
WY_API wy_status WY_CALL wy_component_set_text_style(wy_context* ctx, wy_component component,
                                                     const wy_text_style* style);
WY_API wy_status WY_CALL wy_component_get_text_style(wy_context* ctx, wy_component component,
                                                     wy_text_style* out);
WY_API wy_status WY_CALL wy_component_set_a11y(wy_context* ctx, wy_component component,
                                               const wy_a11y_info* info);
WY_API wy_status WY_CALL wy_component_get_a11y(wy_context* ctx, wy_component component,
                                               wy_a11y_info* out);
WY_API wy_status WY_CALL wy_component_set_parent(wy_context* ctx, wy_component component,
                                                 wy_component parent, uint32_t index);

/* List data provider. The provider struct and user pointer are copied; the
 * user object must outlive the list or be replaced first. */
WY_API wy_status WY_CALL wy_component_set_data_provider(wy_context* ctx, wy_component component,
                                                        const wy_data_provider* provider);
WY_API wy_status WY_CALL wy_component_get_data_provider(wy_context* ctx, wy_component component,
                                                        wy_data_provider* out);
WY_API wy_status WY_CALL wy_component_notify_data(wy_context* ctx, wy_component component,
                                                  uint32_t start, uint32_t count);

/* 2D property animation. Advanced only by wy_context_frame /
 * wy_window_frame; completion is queryable through wy_animation_get_info and
 * is delivered to target-component subscriptions as
 * WY_COMPONENT_EVENT_ANIMATION_COMPLETED (payload = animation handle). */
WY_API wy_status WY_CALL wy_animation_create(wy_context* ctx, const wy_animation_desc* desc,
                                             wy_animation* out);
WY_API wy_status WY_CALL wy_animation_destroy(wy_context* ctx, wy_animation animation);
WY_API wy_status WY_CALL wy_animation_play(wy_context* ctx, wy_animation animation);
WY_API wy_status WY_CALL wy_animation_pause(wy_context* ctx, wy_animation animation);
WY_API wy_status WY_CALL wy_animation_stop(wy_context* ctx, wy_animation animation);
WY_API wy_status WY_CALL wy_animation_seek(wy_context* ctx, wy_animation animation,
                                           uint32_t time_ms);
WY_API wy_status WY_CALL wy_animation_get_info(wy_context* ctx, wy_animation animation,
                                               wy_animation_info* out);

/* Value ownership. */
WY_API wy_status WY_CALL wy_value_copy(wy_value* dst, const wy_value* src);
WY_API wy_status WY_CALL wy_value_release(wy_value* value);

/* ------------------------------------------------------------------------- */
/* Typed static-inline wrappers. Zero extra exports.                          */
/* ------------------------------------------------------------------------- */

static inline wy_value wy_value_zero(void) {
  wy_value value;
  memset(&value, 0, sizeof(value));
  value.struct_size = WY_VALUE_MIN_SIZE;
  return value;
}

static inline wy_prop wy_prop_zero(void) {
  wy_prop prop;
  memset(&prop, 0, sizeof(prop));
  prop.struct_size = WY_PROP_MIN_SIZE;
  prop.value.struct_size = WY_VALUE_MIN_SIZE;
  return prop;
}

static inline wy_component_desc wy_component_desc_zero(void) {
  wy_component_desc desc;
  memset(&desc, 0, sizeof(desc));
  desc.struct_size = WY_COMPONENT_DESC_MIN_SIZE;
  return desc;
}

static inline wy_value wy_value_none(void) {
  wy_value value = wy_value_zero();
  value.kind = WY_VALUE_NONE;
  return value;
}

static inline wy_value wy_value_i64(int64_t scalar) {
  wy_value value = wy_value_zero();
  value.kind = WY_VALUE_I64;
  value.i64 = scalar;
  return value;
}

static inline wy_value wy_value_bool(int32_t enabled) {
  wy_value value = wy_value_zero();
  value.kind = WY_VALUE_BOOL;
  value.u64 = enabled != 0 ? 1u : 0u;
  return value;
}

static inline wy_value wy_value_f64(double scalar) {
  wy_value value = wy_value_zero();
  value.kind = WY_VALUE_F64;
  value.f64 = scalar;
  return value;
}

static inline wy_value wy_value_u64(uint64_t scalar) {
  wy_value value = wy_value_zero();
  value.kind = WY_VALUE_U64;
  value.u64 = scalar;
  return value;
}

static inline wy_value wy_value_index(int64_t scalar) {
  wy_value value = wy_value_zero();
  value.kind = WY_VALUE_INDEX;
  value.i64 = scalar;
  return value;
}

static inline wy_value wy_value_color(wy_color color) {
  wy_value value = wy_value_zero();
  value.kind = WY_VALUE_COLOR;
  value.color = color;
  return value;
}

static inline wy_value wy_value_rect(wy_rect rect) {
  wy_value value = wy_value_zero();
  value.kind = WY_VALUE_RECT;
  value.rect = rect;
  return value;
}

static inline wy_value wy_value_insets(wy_insets insets) {
  wy_value value = wy_value_zero();
  value.kind = WY_VALUE_INSETS;
  value.insets = insets;
  return value;
}

static inline wy_value wy_value_handle(uint64_t handle) {
  wy_value value = wy_value_zero();
  value.kind = WY_VALUE_HANDLE;
  value.handle = handle;
  return value;
}

static inline wy_value wy_value_str(const char* utf8, uint32_t len) {
  wy_value value = wy_value_zero();
  value.kind = WY_VALUE_STR;
  value.str.len = len;
  value.str.flags = WY_STR_BORROWED;
  value.str.data = utf8;
  return value;
}

/* Opaque values carry arbitrary type-tagged immutable bytes:
 * - handle: stable nonzero 64-bit type/schema identifier shared by producers.
 * - u64: byte length (0..WY_VALUE_OPAQUE_MAX_BYTES).
 * - ptr: payload bytes; borrowed unless WY_VALUE_FLAG_OWNED is set.
 * wy_value_copy deep-copies the bytes into an owned allocation; wy_value_release
 * frees them; wy_value_equal compares type identifier and bytes. Encoders must
 * use one canonical byte representation per value so equality is deterministic.
 */
static inline wy_value wy_value_opaque(uint64_t type_id, const void* data, uint64_t size) {
  wy_value value = wy_value_zero();
  value.kind = WY_VALUE_OPAQUE;
  value.handle = type_id;
  value.u64 = size;
  value.ptr = (void*)data;
  return value;
}

static inline int32_t wy_value_is_kind(const wy_value* value, uint32_t kind) {
  return value != NULL && value->kind == kind;
}

static inline int32_t wy_value_equal(const wy_value* left, const wy_value* right) {
  uint32_t index;
  if (left == NULL || right == NULL || left->kind != right->kind) {
    return 0;
  }
  if (left->kind == WY_VALUE_STR) {
    if (left->str.len != right->str.len) {
      return 0;
    }
    if (left->str.len == 0) {
      return 1;
    }
    if (left->str.data == NULL || right->str.data == NULL) {
      return 0;
    }
    for (index = 0; index < left->str.len; ++index) {
      if (left->str.data[index] != right->str.data[index]) {
        return 0;
      }
    }
    return 1;
  }
  if (left->kind == WY_VALUE_OPAQUE) {
    uint64_t byte_index;
    const unsigned char* left_bytes = (const unsigned char*)left->ptr;
    const unsigned char* right_bytes = (const unsigned char*)right->ptr;
    if (left->handle != right->handle || left->u64 != right->u64 || left->handle == 0 ||
        left->u64 > WY_VALUE_OPAQUE_MAX_BYTES) {
      return 0;
    }
    if (left->u64 == 0) {
      return 1;
    }
    if (left_bytes == NULL || right_bytes == NULL) {
      return 0;
    }
    for (byte_index = 0; byte_index < left->u64; ++byte_index) {
      if (left_bytes[byte_index] != right_bytes[byte_index]) {
        return 0;
      }
    }
    return 1;
  }
  return left->i64 == right->i64 && left->u64 == right->u64 && left->f64 == right->f64 &&
         left->color.r == right->color.r && left->color.g == right->color.g &&
         left->color.b == right->color.b && left->color.a == right->color.a &&
         left->rect.x == right->rect.x && left->rect.y == right->rect.y &&
         left->rect.w == right->rect.w && left->rect.h == right->rect.h &&
         left->insets.top == right->insets.top && left->insets.right == right->insets.right &&
         left->insets.bottom == right->insets.bottom && left->insets.left == right->insets.left &&
         left->handle == right->handle;
}

static inline wy_status wy_button_create(wy_context* ctx, wy_component parent, const char* label,
                                         wy_component* out) {
  wy_value value = wy_value_str(label, 0);
  wy_prop prop = wy_prop_zero();
  wy_component_desc desc = wy_component_desc_zero();
  uint32_t len = 0;
  if (label != NULL) {
    while (label[len] != '\0') {
      ++len;
    }
  }
  value.str.len = len;
  prop.struct_size = WY_PROP_MIN_SIZE;
  prop.id = WY_PROP_LABEL;
  prop.value = value;
  desc.struct_size = WY_COMPONENT_DESC_MIN_SIZE;
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = parent;
  desc.props = &prop;
  desc.prop_count = 1;
  return wy_component_create(ctx, &desc, out);
}

static inline wy_status wy_text_component_create(wy_context* ctx, wy_component parent,
                                                 const char* text, wy_component* out) {
  wy_value value = wy_value_str(text, 0);
  wy_prop prop = wy_prop_zero();
  wy_component_desc desc = wy_component_desc_zero();
  uint32_t len = 0;
  if (text != NULL) {
    while (text[len] != '\0') {
      ++len;
    }
  }
  value.str.len = len;
  prop.struct_size = WY_PROP_MIN_SIZE;
  prop.id = WY_PROP_TEXT;
  prop.value = value;
  desc.struct_size = WY_COMPONENT_DESC_MIN_SIZE;
  desc.type_id = WY_TYPE_TEXT;
  desc.parent = parent;
  desc.props = &prop;
  desc.prop_count = 1;
  return wy_component_create(ctx, &desc, out);
}

static inline wy_status wy_input_create(wy_context* ctx, wy_component parent,
                                        const char* placeholder, wy_component* out) {
  wy_value value = wy_value_str(placeholder, 0);
  wy_prop prop = wy_prop_zero();
  wy_component_desc desc = wy_component_desc_zero();
  uint32_t len = 0;
  if (placeholder != NULL) {
    while (placeholder[len] != '\0') {
      ++len;
    }
  }
  value.str.len = len;
  prop.struct_size = WY_PROP_MIN_SIZE;
  prop.id = WY_PROP_PLACEHOLDER;
  prop.value = value;
  desc.struct_size = WY_COMPONENT_DESC_MIN_SIZE;
  desc.type_id = WY_TYPE_INPUT;
  desc.parent = parent;
  desc.props = &prop;
  desc.prop_count = 1;
  return wy_component_create(ctx, &desc, out);
}

static inline wy_status wy_component_set_str(wy_context* ctx, wy_component component, uint32_t prop,
                                             const char* utf8, uint32_t len) {
  wy_value value = wy_value_str(utf8, len);
  return wy_component_set(ctx, component, prop, &value);
}

static inline wy_status wy_component_get_str(wy_context* ctx, wy_component component, uint32_t prop,
                                             wy_str* out) {
  wy_value value = wy_value_zero();
  wy_status status;
  if (out == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  status = wy_component_get(ctx, component, prop, &value);
  if (status != WY_OK) {
    return status;
  }
  if (value.kind != WY_VALUE_STR) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = value.str;
  return WY_OK;
}

static inline wy_status wy_button_set_label(wy_context* ctx, wy_component button, const char* label,
                                            uint32_t len) {
  return wy_component_set_str(ctx, button, WY_PROP_LABEL, label, len);
}

static inline wy_status wy_button_get_label(wy_context* ctx, wy_component button, wy_str* out) {
  return wy_component_get_str(ctx, button, WY_PROP_LABEL, out);
}

static inline wy_status wy_text_set_text(wy_context* ctx, wy_component text, const char* utf8,
                                         uint32_t len) {
  return wy_component_set_str(ctx, text, WY_PROP_TEXT, utf8, len);
}

static inline wy_status wy_text_get_text(wy_context* ctx, wy_component text, wy_str* out) {
  return wy_component_get_str(ctx, text, WY_PROP_TEXT, out);
}

static inline wy_status wy_input_set_text(wy_context* ctx, wy_component input, const char* utf8,
                                          uint32_t len) {
  return wy_component_set_str(ctx, input, WY_PROP_TEXT, utf8, len);
}

static inline wy_status wy_input_get_text(wy_context* ctx, wy_component input, wy_str* out) {
  return wy_component_get_str(ctx, input, WY_PROP_TEXT, out);
}

static inline wy_status wy_input_set_placeholder(wy_context* ctx, wy_component input,
                                                 const char* utf8, uint32_t len) {
  return wy_component_set_str(ctx, input, WY_PROP_PLACEHOLDER, utf8, len);
}

static inline wy_status wy_input_get_placeholder(wy_context* ctx, wy_component input, wy_str* out) {
  return wy_component_get_str(ctx, input, WY_PROP_PLACEHOLDER, out);
}

static inline wy_status wy_button_on_activated(wy_context* ctx, wy_component button,
                                               wy_component_event_fn fn, void* user,
                                               wy_subscription* out) {
  return wy_component_subscribe(ctx, button, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_ACTIVATION),
                                WY_EVENT_ACTIVATED, fn, user, out);
}

static inline wy_status wy_input_on_text_input(wy_context* ctx, wy_component input,
                                               wy_component_event_fn fn, void* user,
                                               wy_subscription* out) {
  return wy_component_subscribe(ctx, input, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_INPUT_TEXT),
                                WY_COMPONENT_EVENT_TEXT_INPUT, fn, user, out);
}

static inline wy_status wy_component_invoke_activate(wy_context* ctx, wy_component component) {
  return wy_component_invoke(ctx, component, WY_ACTION_ACTIVATE, NULL, 0, NULL);
}

static inline wy_status wy_component_create_type(wy_context* ctx, wy_component parent,
                                                 uint32_t type_id, wy_component* out) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = type_id;
  desc.parent = parent;
  return wy_component_create(ctx, &desc, out);
}

static inline wy_status wy_component_set_bool(wy_context* ctx, wy_component component,
                                              uint32_t prop, int32_t enabled) {
  wy_value value = wy_value_bool(enabled);
  return wy_component_set(ctx, component, prop, &value);
}

static inline wy_status wy_component_set_i64(wy_context* ctx, wy_component component, uint32_t prop,
                                             int64_t scalar) {
  wy_value value = wy_value_i64(scalar);
  return wy_component_set(ctx, component, prop, &value);
}

static inline wy_status wy_component_set_f64(wy_context* ctx, wy_component component, uint32_t prop,
                                             double scalar) {
  wy_value value = wy_value_f64(scalar);
  return wy_component_set(ctx, component, prop, &value);
}

static inline wy_status wy_component_set_handle(wy_context* ctx, wy_component component,
                                                uint32_t prop, uint64_t handle) {
  wy_value value = wy_value_handle(handle);
  return wy_component_set(ctx, component, prop, &value);
}

static inline wy_status wy_component_set_color(wy_context* ctx, wy_component component,
                                               uint32_t prop, wy_color color) {
  wy_value value = wy_value_color(color);
  return wy_component_set(ctx, component, prop, &value);
}

static inline wy_status wy_component_set_insets(wy_context* ctx, wy_component component,
                                                uint32_t prop, wy_insets insets) {
  wy_value value = wy_value_insets(insets);
  return wy_component_set(ctx, component, prop, &value);
}

static inline wy_status wy_component_invoke_toggle(wy_context* ctx, wy_component component) {
  return wy_component_invoke(ctx, component, WY_ACTION_TOGGLE, NULL, 0, NULL);
}

static inline wy_status wy_component_invoke_str(wy_context* ctx, wy_component component,
                                                uint32_t action, const char* utf8, uint32_t len) {
  wy_value argument = wy_value_str(utf8, len);
  return wy_component_invoke(ctx, component, action, &argument, 1, NULL);
}

static inline wy_status wy_component_invoke_i64(wy_context* ctx, wy_component component,
                                                uint32_t action, int64_t value) {
  wy_value argument = wy_value_i64(value);
  return wy_component_invoke(ctx, component, action, &argument, 1, NULL);
}

/* Opens a ContextMenu component at a scene-space point. */
static inline wy_status wy_component_open_context_menu(wy_context* ctx, wy_component menu, float x,
                                                       float y) {
  wy_value args[2] = {wy_value_f64(x), wy_value_f64(y)};
  return wy_component_invoke(ctx, menu, WY_ACTION_OPEN_AT, args, 2, NULL);
}

static inline wy_status wy_component_invoke_set_value_f64(wy_context* ctx, wy_component component,
                                                          double value) {
  wy_value argument = wy_value_f64(value);
  return wy_component_invoke(ctx, component, WY_ACTION_SET_VALUE, &argument, 1, NULL);
}

static inline wy_status wy_component_subscribe_event(wy_context* ctx, wy_component component,
                                                     uint32_t event_id, wy_component_event_fn fn,
                                                     void* user, wy_subscription* out) {
  if (out == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  /* The registry maps an event ID to its class; callers that already know the
   * class use wy_component_subscribe directly. This wrapper intentionally uses
   * the all-class mask and lets the exact event ID filter. */
  return wy_component_subscribe(ctx, component, WY_EVENT_CLASS_ALL, event_id, fn, user, out);
}

/* Typed raw-input subscriptions. event_id == 0 selects every event in the
 * class. The subscription callback sees capture, target and bubble phases with
 * target/current_target set; pointer/key/wheel/IME payloads live in the raw
 * fields documented on wy_component_event. */
static inline wy_status wy_component_on_pointer(wy_context* ctx, wy_component component,
                                                wy_component_event_fn fn, void* user,
                                                wy_subscription* out) {
  return wy_component_subscribe(ctx, component, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_INPUT_POINTER),
                                0, fn, user, out);
}

static inline wy_status wy_component_on_key(wy_context* ctx, wy_component component,
                                            wy_component_event_fn fn, void* user,
                                            wy_subscription* out) {
  return wy_component_subscribe(ctx, component, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_INPUT_KEY), 0,
                                fn, user, out);
}

static inline wy_status wy_component_on_wheel(wy_context* ctx, wy_component component,
                                              wy_component_event_fn fn, void* user,
                                              wy_subscription* out) {
  return wy_component_subscribe(ctx, component, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_INPUT_POINTER),
                                WY_COMPONENT_EVENT_WHEEL, fn, user, out);
}

static inline wy_status wy_component_on_text(wy_context* ctx, wy_component component,
                                             wy_component_event_fn fn, void* user,
                                             wy_subscription* out) {
  return wy_component_subscribe(ctx, component, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_INPUT_TEXT), 0,
                                fn, user, out);
}

static inline wy_status wy_component_on_ime(wy_context* ctx, wy_component component,
                                            wy_component_event_fn fn, void* user,
                                            wy_subscription* out) {
  return wy_component_on_text(ctx, component, fn, user, out);
}

static inline wy_status wy_component_on_focus(wy_context* ctx, wy_component component,
                                              wy_component_event_fn fn, void* user,
                                              wy_subscription* out) {
  return wy_component_subscribe(ctx, component, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_FOCUS),
                                WY_EVENT_FOCUS_CHANGED, fn, user, out);
}

static inline wy_status wy_component_on_drag(wy_context* ctx, wy_component component,
                                             wy_component_event_fn fn, void* user,
                                             wy_subscription* out) {
  return wy_component_subscribe(ctx, component, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_DRAG_DROP), 0,
                                fn, user, out);
}

static inline wy_status wy_component_on_gesture(wy_context* ctx, wy_component component,
                                                wy_component_event_fn fn, void* user,
                                                wy_subscription* out) {
  return wy_component_subscribe(ctx, component, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_GESTURE), 0, fn,
                                user, out);
}

static inline wy_status wy_component_on_animation_completed(wy_context* ctx, wy_component component,
                                                            wy_component_event_fn fn, void* user,
                                                            wy_subscription* out) {
  return wy_component_subscribe(ctx, component, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE),
                                WY_COMPONENT_EVENT_ANIMATION_COMPLETED, fn, user, out);
}

static inline wy_animation_desc wy_animation_desc_zero(void) {
  wy_animation_desc desc;
  memset(&desc, 0, sizeof(desc));
  desc.struct_size = WY_ANIMATION_DESC_MIN_SIZE;
  desc.iteration_count = 1;
  desc.direction = WY_ANIMATION_DIRECTION_NORMAL;
  desc.fill_mode = WY_ANIMATION_FILL_NONE;
  return desc;
}

static inline wy_animation_key wy_animation_key_zero(void) {
  wy_animation_key key;
  memset(&key, 0, sizeof(key));
  key.struct_size = WY_ANIMATION_KEY_MIN_SIZE;
  key.easing = WY_EASING_LINEAR;
  key.value = wy_value_none();
  return key;
}

/* ------------------------------------------------------------------------- */
/* Term component (type 27) static-inline convenience wrappers.              */
/* ------------------------------------------------------------------------- */

static inline wy_status wy_component_term_create(wy_context* ctx, wy_component parent,
                                                 wy_component* out) {
  return wy_component_create_type(ctx, parent, WY_TYPE_TERM, out);
}

static inline wy_status wy_component_term_write(wy_context* ctx, wy_component term,
                                                const char* bytes, uint32_t len) {
  wy_value argument = wy_value_str(bytes, len);
  return wy_component_invoke(ctx, term, WY_ACTION_TERM_WRITE, &argument, 1, NULL);
}

static inline wy_status wy_component_term_send_text(wy_context* ctx, wy_component term,
                                                    const char* utf8, uint32_t len) {
  wy_value argument = wy_value_str(utf8, len);
  return wy_component_invoke(ctx, term, WY_ACTION_TERM_SEND_TEXT, &argument, 1, NULL);
}

static inline wy_status wy_component_term_paste(wy_context* ctx, wy_component term,
                                                const char* utf8, uint32_t len) {
  wy_value argument = wy_value_str(utf8, len);
  return wy_component_invoke(ctx, term, WY_ACTION_TERM_PASTE, &argument, 1, NULL);
}

static inline wy_status wy_component_term_set_cell_size(wy_context* ctx, wy_component term,
                                                        double width, double height) {
  wy_value arguments[2] = {wy_value_f64(width), wy_value_f64(height)};
  return wy_component_invoke(ctx, term, WY_ACTION_TERM_SET_CELL_SIZE, arguments, 2, NULL);
}

static inline wy_status wy_component_term_resize(wy_context* ctx, wy_component term, int64_t cols,
                                                 int64_t rows) {
  wy_value arguments[2] = {wy_value_i64(cols), wy_value_i64(rows)};
  return wy_component_invoke(ctx, term, WY_ACTION_TERM_RESIZE, arguments, 2, NULL);
}

static inline wy_status wy_component_term_set_selection(wy_context* ctx, wy_component term,
                                                        int64_t start_row, int64_t start_col,
                                                        int64_t end_row, int64_t end_col) {
  wy_value arguments[4] = {wy_value_i64(start_row), wy_value_i64(start_col), wy_value_i64(end_row),
                           wy_value_i64(end_col)};
  return wy_component_invoke(ctx, term, WY_ACTION_TERM_SET_SELECTION, arguments, 4, NULL);
}

static inline wy_status wy_component_term_scroll_lines(wy_context* ctx, wy_component term,
                                                       int64_t delta) {
  wy_value argument = wy_value_i64(delta);
  return wy_component_invoke(ctx, term, WY_ACTION_TERM_SCROLL_LINES, &argument, 1, NULL);
}

static inline wy_status wy_component_term_scroll_to(wy_context* ctx, wy_component term,
                                                    int64_t offset) {
  wy_value argument = wy_value_i64(offset);
  return wy_component_invoke(ctx, term, WY_ACTION_TERM_SCROLL_TO, &argument, 1, NULL);
}

static inline wy_status wy_component_term_search(wy_context* ctx, wy_component term,
                                                 const char* utf8, uint32_t len, int64_t flags,
                                                 int64_t* out_count) {
  wy_value arguments[2] = {wy_value_str(utf8, len), wy_value_i64(flags)};
  wy_value result = wy_value_none();
  wy_status status = wy_component_invoke(ctx, term, WY_ACTION_TERM_SEARCH, arguments, 2,
                                         out_count != NULL ? &result : NULL);
  if (status == WY_OK && out_count != NULL && result.kind == WY_VALUE_I64) {
    *out_count = result.i64;
  }
  return status;
}

static inline wy_status wy_component_term_set_palette_color(wy_context* ctx, wy_component term,
                                                            int64_t index, wy_color color) {
  wy_value arguments[2] = {wy_value_i64(index), wy_value_color(color)};
  return wy_component_invoke(ctx, term, WY_ACTION_TERM_SET_PALETTE_COLOR, arguments, 2, NULL);
}

static inline wy_status wy_component_term_on_output(wy_context* ctx, wy_component term,
                                                    wy_component_event_fn fn, void* user,
                                                    wy_subscription* out) {
  return wy_component_subscribe(ctx, term, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_TERM),
                                WY_COMPONENT_EVENT_TERM_OUTPUT, fn, user, out);
}

static inline wy_status wy_component_term_on_title_changed(wy_context* ctx, wy_component term,
                                                           wy_component_event_fn fn, void* user,
                                                           wy_subscription* out) {
  return wy_component_subscribe(ctx, term, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_TERM),
                                WY_COMPONENT_EVENT_TERM_TITLE_CHANGED, fn, user, out);
}

static inline wy_status wy_component_term_on_bell(wy_context* ctx, wy_component term,
                                                  wy_component_event_fn fn, void* user,
                                                  wy_subscription* out) {
  return wy_component_subscribe(ctx, term, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_TERM),
                                WY_COMPONENT_EVENT_TERM_BELL, fn, user, out);
}

static inline wy_status wy_component_term_on_clipboard(wy_context* ctx, wy_component term,
                                                       wy_component_event_fn fn, void* user,
                                                       wy_subscription* out) {
  return wy_component_subscribe(ctx, term, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_TERM),
                                WY_COMPONENT_EVENT_TERM_CLIPBOARD, fn, user, out);
}

static inline wy_status wy_component_term_on_link_activated(wy_context* ctx, wy_component term,
                                                            wy_component_event_fn fn, void* user,
                                                            wy_subscription* out) {
  return wy_component_subscribe(ctx, term, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_TERM),
                                WY_COMPONENT_EVENT_TERM_LINK_ACTIVATED, fn, user, out);
}

/* ------------------------------------------------------------------------- */
/* View3D component (type 26) static-inline convenience wrappers.            */
/* ------------------------------------------------------------------------- */

static inline wy_status wy_component_view3d_create(wy_context* ctx, wy_component parent,
                                                   wy_component* out) {
  return wy_component_create_type(ctx, parent, WY_TYPE_VIEW3D, out);
}

static inline wy_status wy_component_view3d_set_camera(wy_context* ctx, wy_component view,
                                                       const wy_camera* camera) {
  wy_value argument;
  if (camera == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  argument = wy_value_opaque(WY_VIEW3D_VALUE_TYPE_CAMERA, camera, sizeof(*camera));
  return wy_component_invoke(ctx, view, WY_ACTION_CAMERA_SET, &argument, 1, NULL);
}

static inline wy_status wy_component_view3d_get_camera(wy_context* ctx, wy_component view,
                                                       wy_camera* out) {
  wy_value value = wy_value_zero();
  wy_status status;
  if (out == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  status = wy_component_get(ctx, view, WY_PROP_CAMERA, &value);
  if (status != WY_OK) {
    return status;
  }
  if (value.kind != WY_VALUE_OPAQUE || value.handle != WY_VIEW3D_VALUE_TYPE_CAMERA ||
      value.u64 != sizeof(*out) || value.ptr == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  memcpy(out, value.ptr, sizeof(*out));
  return WY_OK;
}

static inline wy_status wy_component_view3d_set_transform(wy_context* ctx, wy_component view,
                                                          wy_instance instance,
                                                          const float transform[16]) {
  wy_value arguments[2];
  if (transform == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  arguments[0] = wy_value_handle(instance);
  arguments[1] = wy_value_opaque(WY_VIEW3D_VALUE_TYPE_TRANSFORM, transform, 16u * sizeof(float));
  return wy_component_invoke(ctx, view, WY_ACTION_TRANSFORM_SET, arguments, 2, NULL);
}

static inline wy_status wy_component_view3d_add_instance(wy_context* ctx, wy_component view,
                                                         wy_instance instance) {
  wy_value argument = wy_value_handle(instance);
  return wy_component_invoke(ctx, view, WY_ACTION_INSTANCE_ADD, &argument, 1, NULL);
}

static inline wy_status wy_component_view3d_remove_instance(wy_context* ctx, wy_component view,
                                                            wy_instance instance) {
  wy_value argument = wy_value_handle(instance);
  return wy_component_invoke(ctx, view, WY_ACTION_INSTANCE_REMOVE, &argument, 1, NULL);
}

static inline wy_status wy_component_view3d_clear_instances(wy_context* ctx, wy_component view) {
  return wy_component_invoke(ctx, view, WY_ACTION_INSTANCE_CLEAR, NULL, 0, NULL);
}

static inline wy_status wy_component_view3d_repaint(wy_context* ctx, wy_component view) {
  return wy_component_invoke(ctx, view, WY_ACTION_REPAINT, NULL, 0, NULL);
}

static inline wy_status WY_CALL wy_component_view3d_pick_callback(void* user,
                                                                  const wy_query_item* item) {
  wy_component_view3d_pick* out = (wy_component_view3d_pick*)user;
  if (out == NULL || item == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (item->data != NULL && item->data_size >= sizeof(wy_component_view3d_pick)) {
    memcpy(out, item->data, sizeof(*out));
    out->struct_size = WY_COMPONENT_VIEW3D_PICK_MIN_SIZE;
  }
  return WY_QUERY_STOP;
}

static inline wy_status wy_component_view3d_pick_at(wy_context* ctx, wy_component view, float x,
                                                    float y, wy_component_view3d_pick* out) {
  wy_value arguments[2];
  if (out == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  memset(out, 0, sizeof(*out));
  out->struct_size = WY_COMPONENT_VIEW3D_PICK_MIN_SIZE;
  arguments[0] = wy_value_f64((double)x);
  arguments[1] = wy_value_f64((double)y);
  return wy_component_query(ctx, view, WY_QUERY_RAY_PICK, arguments, 2,
                            wy_component_view3d_pick_callback, out);
}

static inline wy_status WY_CALL wy_component_view3d_u64_callback(void* user,
                                                                 const wy_query_item* item) {
  uint64_t* out = (uint64_t*)user;
  if (out == NULL || item == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (item->value.kind == WY_VALUE_U64) {
    *out = item->value.u64;
  }
  return WY_QUERY_STOP;
}

static inline wy_status wy_component_view3d_get_caps(wy_context* ctx, wy_component view,
                                                     uint64_t* out_caps) {
  if (out_caps == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_caps = 0;
  return wy_component_query(ctx, view, WY_QUERY_3D_CAPS, NULL, 0, wy_component_view3d_u64_callback,
                            out_caps);
}

static inline wy_status WY_CALL wy_component_view3d_rect_callback(void* user,
                                                                  const wy_query_item* item) {
  wy_rect* out = (wy_rect*)user;
  if (out == NULL || item == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (item->value.kind == WY_VALUE_RECT) {
    *out = item->value.rect;
  }
  return WY_QUERY_STOP;
}

static inline wy_status wy_component_view3d_get_view_bounds(wy_context* ctx, wy_component view,
                                                            wy_rect* out_bounds) {
  if (out_bounds == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  memset(out_bounds, 0, sizeof(*out_bounds));
  return wy_component_query(ctx, view, WY_QUERY_VIEW_BOUNDS, NULL, 0,
                            wy_component_view3d_rect_callback, out_bounds);
}

static inline wy_status wy_component_view3d_on_camera_changed(wy_context* ctx, wy_component view,
                                                              wy_component_event_fn fn, void* user,
                                                              wy_subscription* out) {
  return wy_component_subscribe(ctx, view, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_3D),
                                WY_COMPONENT_EVENT_CAMERA_CHANGED, fn, user, out);
}

static inline wy_status wy_component_view3d_on_transform_changed(wy_context* ctx, wy_component view,
                                                                 wy_component_event_fn fn,
                                                                 void* user, wy_subscription* out) {
  return wy_component_subscribe(ctx, view, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_3D),
                                WY_COMPONENT_EVENT_TRANSFORM_CHANGED, fn, user, out);
}

static inline wy_status wy_component_view3d_on_picked(wy_context* ctx, wy_component view,
                                                      wy_component_event_fn fn, void* user,
                                                      wy_subscription* out) {
  return wy_component_subscribe(ctx, view, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_3D),
                                WY_COMPONENT_EVENT_PICKED, fn, user, out);
}

/* ------------------------------------------------------------------------- */
/* MediaView component (type 29) static-inline convenience wrappers.         */
/* ------------------------------------------------------------------------- */

static inline wy_status wy_component_media_create(wy_context* ctx, wy_component parent,
                                                  wy_component* out) {
  return wy_component_create_type(ctx, parent, WY_TYPE_MEDIA_VIEW, out);
}

static inline wy_status wy_component_media_set_source(wy_context* ctx, wy_component media,
                                                      const char* source, uint32_t len) {
  wy_value argument = wy_value_str(source, len);
  return wy_component_set(ctx, media, WY_PROP_MEDIA_SOURCE, &argument);
}

static inline wy_status wy_component_media_play(wy_context* ctx, wy_component media) {
  return wy_component_invoke(ctx, media, WY_ACTION_MEDIA_PLAY, NULL, 0, NULL);
}

static inline wy_status wy_component_media_pause(wy_context* ctx, wy_component media) {
  return wy_component_invoke(ctx, media, WY_ACTION_MEDIA_PAUSE, NULL, 0, NULL);
}

static inline wy_status wy_component_media_stop(wy_context* ctx, wy_component media) {
  return wy_component_invoke(ctx, media, WY_ACTION_MEDIA_STOP, NULL, 0, NULL);
}

static inline wy_status wy_component_media_toggle(wy_context* ctx, wy_component media) {
  return wy_component_invoke(ctx, media, WY_ACTION_MEDIA_TOGGLE, NULL, 0, NULL);
}

static inline wy_status wy_component_media_reload(wy_context* ctx, wy_component media) {
  return wy_component_invoke(ctx, media, WY_ACTION_MEDIA_RELOAD, NULL, 0, NULL);
}

static inline wy_status wy_component_media_seek(wy_context* ctx, wy_component media,
                                                int64_t position_ms) {
  wy_value argument = wy_value_i64(position_ms);
  return wy_component_invoke(ctx, media, WY_ACTION_MEDIA_SEEK, &argument, 1, NULL);
}

static inline wy_status wy_component_media_seek_relative(wy_context* ctx, wy_component media,
                                                         int64_t delta_ms) {
  wy_value argument = wy_value_i64(delta_ms);
  return wy_component_invoke(ctx, media, WY_ACTION_MEDIA_SEEK_RELATIVE, &argument, 1, NULL);
}

static inline wy_status wy_component_media_set_volume(wy_context* ctx, wy_component media,
                                                      double volume) {
  wy_value argument = wy_value_f64(volume);
  return wy_component_invoke(ctx, media, WY_ACTION_MEDIA_SET_VOLUME, &argument, 1, NULL);
}

static inline wy_status wy_component_media_mute(wy_context* ctx, wy_component media,
                                                int32_t muted) {
  wy_value argument = wy_value_bool(muted);
  return wy_component_invoke(ctx, media, WY_ACTION_MEDIA_MUTE, &argument, 1, NULL);
}

static inline wy_status wy_component_media_toggle_mute(wy_context* ctx, wy_component media) {
  return wy_component_invoke(ctx, media, WY_ACTION_MEDIA_MUTE, NULL, 0, NULL);
}

static inline wy_status WY_CALL wy_component_media_i64_query_callback(void* user,
                                                                      const wy_query_item* item) {
  int64_t* out = (int64_t*)user;
  if (out == NULL || item == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (item->value.kind == WY_VALUE_I64) {
    *out = item->value.i64;
  } else if (item->value.kind == WY_VALUE_U64 && item->value.u64 <= (uint64_t)INT64_MAX) {
    *out = (int64_t)item->value.u64;
  }
  return WY_QUERY_STOP;
}

static inline wy_status wy_component_media_get_state(wy_context* ctx, wy_component media,
                                                     int64_t* out_state) {
  if (out_state == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_state = WY_MEDIA_STATE_IDLE;
  return wy_component_query(ctx, media, WY_QUERY_MEDIA_STATE, NULL, 0,
                            wy_component_media_i64_query_callback, out_state);
}

static inline wy_status wy_component_media_get_position(wy_context* ctx, wy_component media,
                                                        int64_t* out_position_ms) {
  if (out_position_ms == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_position_ms = 0;
  return wy_component_query(ctx, media, WY_QUERY_MEDIA_POSITION, NULL, 0,
                            wy_component_media_i64_query_callback, out_position_ms);
}

static inline wy_status wy_component_media_get_duration(wy_context* ctx, wy_component media,
                                                        int64_t* out_duration_ms) {
  if (out_duration_ms == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_duration_ms = 0;
  return wy_component_query(ctx, media, WY_QUERY_MEDIA_DURATION, NULL, 0,
                            wy_component_media_i64_query_callback, out_duration_ms);
}

static inline wy_status WY_CALL wy_component_media_backend_callback(void* user,
                                                                    const wy_query_item* item) {
  wy_component_media_backend* out = (wy_component_media_backend*)user;
  if (out == NULL || item == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (item->data != NULL && item->data_size >= sizeof(wy_component_media_backend)) {
    memcpy(out, item->data, sizeof(*out));
    out->struct_size = WY_COMPONENT_MEDIA_BACKEND_MIN_SIZE;
  }
  return WY_QUERY_STOP;
}

static inline wy_status wy_component_media_get_backend(wy_context* ctx, wy_component media,
                                                       wy_component_media_backend* out) {
  if (out == NULL) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  memset(out, 0, sizeof(*out));
  out->struct_size = WY_COMPONENT_MEDIA_BACKEND_MIN_SIZE;
  return wy_component_query(ctx, media, WY_QUERY_MEDIA_BACKEND, NULL, 0,
                            wy_component_media_backend_callback, out);
}

static inline wy_status wy_component_media_on_state_changed(wy_context* ctx, wy_component media,
                                                            wy_component_event_fn fn, void* user,
                                                            wy_subscription* out) {
  return wy_component_subscribe(ctx, media, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_MEDIA),
                                WY_COMPONENT_EVENT_MEDIA_STATE_CHANGED, fn, user, out);
}

static inline wy_status wy_component_media_on_metadata_changed(wy_context* ctx, wy_component media,
                                                               wy_component_event_fn fn, void* user,
                                                               wy_subscription* out) {
  return wy_component_subscribe(ctx, media, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_MEDIA),
                                WY_COMPONENT_EVENT_MEDIA_METADATA_CHANGED, fn, user, out);
}

static inline wy_status wy_component_media_on_position_changed(wy_context* ctx, wy_component media,
                                                               wy_component_event_fn fn, void* user,
                                                               wy_subscription* out) {
  return wy_component_subscribe(ctx, media, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_MEDIA),
                                WY_COMPONENT_EVENT_MEDIA_POSITION_CHANGED, fn, user, out);
}

static inline wy_status wy_component_media_on_ended(wy_context* ctx, wy_component media,
                                                    wy_component_event_fn fn, void* user,
                                                    wy_subscription* out) {
  return wy_component_subscribe(ctx, media, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_MEDIA),
                                WY_COMPONENT_EVENT_MEDIA_ENDED, fn, user, out);
}

static inline wy_status wy_component_media_on_error(wy_context* ctx, wy_component media,
                                                    wy_component_event_fn fn, void* user,
                                                    wy_subscription* out) {
  return wy_component_subscribe(ctx, media, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_MEDIA),
                                WY_COMPONENT_EVENT_MEDIA_ERROR, fn, user, out);
}

static inline wy_status wy_component_media_on_buffering(wy_context* ctx, wy_component media,
                                                        wy_component_event_fn fn, void* user,
                                                        wy_subscription* out) {
  return wy_component_subscribe(ctx, media, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_MEDIA),
                                WY_COMPONENT_EVENT_MEDIA_BUFFERING, fn, user, out);
}

static inline wy_status wy_component_media_on_backend_unavailable(wy_context* ctx,
                                                                  wy_component media,
                                                                  wy_component_event_fn fn,
                                                                  void* user,
                                                                  wy_subscription* out) {
  return wy_component_subscribe(ctx, media, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_MEDIA),
                                WY_COMPONENT_EVENT_MEDIA_BACKEND_UNAVAILABLE, fn, user, out);
}

/* ------------------------------------------------------------------------- */
/* Popup generic overlay host (type 30) static-inline convenience wrappers.  */
/* ------------------------------------------------------------------------- */

static inline wy_status wy_component_popup_create(wy_context* ctx, wy_component parent,
                                                  wy_component* out) {
  return wy_component_create_type(ctx, parent, WY_TYPE_POPUP, out);
}

static inline wy_status wy_component_popup_open(wy_context* ctx, wy_component popup) {
  return wy_component_invoke(ctx, popup, WY_ACTION_SHOW, NULL, 0, NULL);
}

static inline wy_status wy_component_popup_open_at(wy_context* ctx, wy_component popup, double x,
                                                   double y) {
  wy_value args[2] = {wy_value_f64(x), wy_value_f64(y)};
  return wy_component_invoke(ctx, popup, WY_ACTION_OPEN_AT, args, 2, NULL);
}

static inline wy_status wy_component_popup_close(wy_context* ctx, wy_component popup) {
  return wy_component_invoke(ctx, popup, WY_ACTION_HIDE, NULL, 0, NULL);
}

static inline wy_status wy_component_popup_dismiss(wy_context* ctx, wy_component popup) {
  return wy_component_invoke(ctx, popup, WY_ACTION_DISMISS, NULL, 0, NULL);
}

static inline wy_status wy_component_popup_dismiss_reason(wy_context* ctx, wy_component popup,
                                                          int32_t reason) {
  wy_value argument = wy_value_i64(reason);
  return wy_component_invoke(ctx, popup, WY_ACTION_DISMISS_REASON, &argument, 1, NULL);
}

/* Shared trigger-attachment convenience wrappers over the generic component
 * API; these add no exported symbols. */
static inline wy_status wy_component_attach_trigger(wy_context* ctx, wy_component overlay,
                                                    wy_component trigger) {
  wy_value argument = wy_value_handle(trigger);
  return wy_component_invoke(ctx, overlay, WY_ACTION_ATTACH_TRIGGER, &argument, 1, NULL);
}

static inline wy_status wy_component_detach_trigger(wy_context* ctx, wy_component overlay) {
  return wy_component_invoke(ctx, overlay, WY_ACTION_DETACH_TRIGGER, NULL, 0, NULL);
}

#ifdef __cplusplus
} /* extern "C" */
#endif
