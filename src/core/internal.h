// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "core/component_extension.h"
#include "core/debug_control.h"
#include "core/overlay_placement.h"
#include "core/resource_store.h"
#include "paint/frame_analysis.h"
#include "paint/frame_snapshot.h"
#include "render/render_backend.h"
#include "text/font.h"
#include "text/font_provider.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace wenyi {

class PlatformAdapter;
struct AppRuntime;

constexpr size_t kMaxPublicStringBytes = 1u << 20;
constexpr uint32_t kMaxImeCandidates = 256;
constexpr uint8_t kDefaultFramesInFlight = 2;
constexpr uint8_t kMaxFramesInFlight = 3;

inline bool ValidPresentMode(int32_t mode) {
  return mode >= WY_PRESENT_MODE_DEFAULT && mode <= WY_PRESENT_MODE_IMMEDIATE;
}

// Stage durations are persisted as saturating 32-bit microseconds. Saturating
// instead of wrapping keeps a stalled frame visible as a large stage value.
inline uint32_t TimingMicros(std::chrono::steady_clock::duration duration) {
  const auto micros = std::chrono::duration_cast<std::chrono::microseconds>(duration).count();
  return static_cast<uint32_t>(
      std::min<int64_t>(std::max<int64_t>(micros, 0), std::numeric_limits<uint32_t>::max()));
}

inline uint64_t TimingMicros64(std::chrono::steady_clock::duration duration) {
  const auto micros = std::chrono::duration_cast<std::chrono::microseconds>(duration).count();
  return static_cast<uint64_t>(std::max<int64_t>(micros, 0));
}

// Bounded C-string scan for public optional strings. The API contract requires
// NUL termination, but malformed pointers must not turn into unbounded reads.
inline size_t BoundedCStringLength(const char* value, size_t limit = kMaxPublicStringBytes) {
  if (value == nullptr) {
    return 0;
  }
  const void* end = std::memchr(value, '\0', limit + 1);
  if (end == nullptr) {
    return limit + 1;
  }
  return static_cast<size_t>(static_cast<const char*>(end) - value);
}

enum class CanvasCommandType : int32_t {
  kBeginPath = 0,
  kMoveTo,
  kLineTo,
  kQuadTo,
  kCubicTo,
  kClose,
  kRect,
  kCircle,
  kEllipse,
  kFill,
  kFillGradient,
  kStroke,
  kClip,
  kDrawImage,
  kDrawText,
  kSave,
  kRestore,
  kSetTransform,
  kConcatTransform,
  kSetOpacity,
  kSetBlend,
  kSetBlur,
  kSetShadow,
};

struct CanvasCommand {
  CanvasCommandType type = CanvasCommandType::kMoveTo;
  float x[6] = {};
  wy_rect rect = {};
  wy_rect dst = {};
  wy_rect src = {};
  float radius = 0.0f;
  float radius_y = 0.0f;
  wy_color color = {};
  wy_color tint = {};
  wy_color shadow_color = {};
  wy_fill_rule rule = WY_FILL_NONZERO;
  wy_stroke stroke = {};
  std::vector<float> dash;
  int32_t gradient_type = WY_GRADIENT_LINEAR;
  int32_t gradient_spread = WY_GRADIENT_PAD;
  wy_point gradient_start = {};
  wy_point gradient_end = {};
  float gradient_radius = 0.0f;
  float gradient_angle = 0.0f;
  std::vector<wy_gradient_stop> gradient_stops;
  wy_texture texture = 0;
  wy_image_filter image_filter = WY_IMAGE_NEAREST;
  std::string text;
  wy_text_style text_style = {};
  wy_point text_pos = {};
  Affine2D transform;
  std::vector<PathVerb> shape_verbs;
  uint32_t clip_depth = 0;
  float opacity = 1.0f;
  int32_t blend_mode = WY_BLEND_SRC_OVER;
  float blur = 0.0f;
  float shadow_offset_x = 0.0f;
  float shadow_offset_y = 0.0f;
  float shadow_blur = 0.0f;
};

struct CanvasState {
  Affine2D transform;
  float opacity = 1.0f;
  int32_t blend = WY_BLEND_SRC_OVER;
  float blur = 0.0f;
  wy_color shadow_color = {};
  float shadow_offset_x = 0.0f;
  float shadow_offset_y = 0.0f;
  float shadow_blur = 0.0f;
  uint32_t clip_depth = 0;
};

struct EventHook {
  uint32_t mask = 0;
  wy_event_fn fn = nullptr;
  void* user = nullptr;
};

struct DebugEvent {
  int32_t type = WY_EVENT_CUSTOM;
  wy_node target = 0;
  float x = 0.0f;
  float y = 0.0f;
  float dx = 0.0f;
  float dy = 0.0f;
  int32_t button = 0;
  int32_t pointer_id = 0;
  float pressure = 0.0f;
  int32_t key = 0;
  uint32_t modifiers = 0;
  int32_t selection_start = 0;
  int32_t selection_end = 0;
  int32_t composition_start = 0;
  int32_t composition_end = 0;
  int32_t a11y_action = 0;
  float a11y_value = 0.0f;
  int32_t candidate_count = 0;
  int32_t selected_candidate = -1;
  std::vector<std::string> candidate_items;
  std::vector<std::string> paths;
  bool repeat = false;
  int32_t pointer_type = WY_POINTER_TYPE_UNKNOWN;
  int32_t gesture = WY_GESTURE_PINCH;
  float gesture_scale = 1.0f;
  std::string text;
  double timestamp = 0.0;
};

struct ComponentSlotRecord {
  uint32_t slot_id = 0;
  std::string name;
  wy_node child = 0;
};

struct TextEditSnapshot {
  std::string text;
  int32_t caret = 0;
  int32_t selection_start = 0;
  int32_t selection_end = 0;
};

// One ContextMenu row. Public menus fill labels from append-item actions or a
// data provider; the framework default text menu stores an internal action id
// that executes against menu_target.
struct MenuItemRecord {
  std::string label;
  std::string a11y_name;
  uint32_t flags = 0;  /* WY_DATA_ITEM_FLAG_* */
  uint32_t action = 0; /* internal framework menu action */
};

enum {
  kMenuItemActionNone = 0,
  kMenuItemActionCut,
  kMenuItemActionCopy,
  kMenuItemActionPaste,
  kMenuItemActionSelectAll
};

// One in-flight component style-state transition. Snapshots are allocated only
// while a transition is active so idle components keep their compact state.
struct StyleTransitionState {
  wy_style from = {};
  wy_style to = {};
  uint32_t properties = 0;
  uint32_t duration_ms = 0;
  uint32_t delay_ms = 0;
  int32_t easing = 0;
  uint32_t flags = 0;
  double elapsed_ms = 0.0;
  bool active = false;
};

// Per-component state. It is allocated only for nodes created through the
// generic component runtime (and lazily for scene roots), so raw Canvas/Image
// nodes keep the empty-tree memory budget.
struct ComponentData {
  ~ComponentData();
  uint32_t type_id = 0;
  uint32_t flags = 0;
  uint64_t stable_id = 0;
  uint64_t style_scope = 0;
  int32_t cursor = 0;
  float opacity = 1.0f;
  std::string tooltip;
  bool has_explicit_style = false;
  std::optional<wy_style> explicit_style;
  std::optional<wy_style> state_styles[8]; /* index == WY_STYLE_STATE_* */
  uint32_t applied_style_state = 0;
  bool style_initialized = false;
  std::unique_ptr<StyleTransitionState> style_transition;
  wy_node text_node = 0; /* Button/Input/TextArea/Badge painted text child */
  wy_node icon_node = 0; /* IconButton internal texture image child */
  std::string text;      /* authoritative clear text for text-like types */
  std::string placeholder;
  std::string composition_text;
  std::vector<std::string> candidates;
  int32_t selected_candidate = -1;
  int32_t max_length = 0;
  int32_t caret = 0;
  int32_t selection_start = 0;
  int32_t selection_end = 0;
  int32_t composition_start = 0;
  int32_t composition_end = 0;
  bool read_only = false;
  bool secure = false;
  bool multiline = false;
  bool accept_tab = false;
  /* Opt-in read-only selection/copy mode for Text previews/logs/details. */
  bool selectable = false;
  bool ime_active = false;
  bool pressed = false;
  bool hovered = false;
  /* Focus ring visibility follows input modality: keyboard/programmatic
   * focus shows it, pointer focus keeps it hidden for non-text controls. */
  bool focus_visible = false;
  bool can_undo = false;
  bool can_redo = false;
  bool editing = false;
  /* Caret blink phase for focused editable inputs. Reset to visible by focus
   * and edit/caret metric refreshes; Advanced by core frame time. */
  bool caret_blink_visible = true;
  double caret_blink_elapsed = 0.0;
  wy_rect caret_rect = {};
  wy_rect ime_area = {};
  /* Logical layout font size of the resolved painted text box for IME
   * composition/candidate geometry; zero when unavailable. */
  float ime_font_size = 0.0f;
  /* Internal paint scroll of an Input/TextArea text child. The applied values
   * track the translation already present in the child layout so every edit
   * applies only the delta. */
  float text_scroll_x = 0.0f;
  float text_scroll_y = 0.0f;
  float text_scroll_applied_x = 0.0f;
  float text_scroll_applied_y = 0.0f;
  uint64_t text_scroll_layout_pass = UINT64_MAX;
  /* Pending caret-reveal request. Edits/focus set it; the editor scroll pass
   * clears it after the caret is brought into view. Wheel/scrollbar scrolling
   * clears it so a viewport scroll is not snapped back to a stationary caret. */
  bool text_reveal_caret = true;
  /* Core-owned internal vertical scrollbar paint nodes for multiline TextArea,
   * List and ScrollArea. They stay hidden until content overflows and are not
   * public components, so the host contract and hit area stay authoritative. */
  wy_node scrollbar_track_node = 0;
  wy_node scrollbar_thumb_node = 0;

  /* Attached ContextMenu component opened on right-click (0 = none). */
  wy_node context_menu = 0;
  /* ContextMenu popup state and materialized rows. */
  bool menu_default_text = false;
  wy_node menu_target = 0;
  float menu_x = 0.0f;
  float menu_y = 0.0f;
  float menu_width = 0.0f;
  float menu_height = 0.0f;
  std::vector<MenuItemRecord> menu_items;
  std::vector<wy_node> menu_item_nodes;

  /* Boolean/choice state shared by the action and overlay families. */
  bool checked = false;
  bool indeterminate = false;
  bool selected = false;
  bool open = false;
  bool active = false;
  bool focus_trap = false;
  bool modal = false;
  bool close_on_escape = false;
  bool close_on_backdrop = false;
  bool last_accepted = false;
  bool dragging = false;
  bool expanded = false;
  bool editable = false;
  bool vertical = false;

  /* Numeric/scroll/list state. */
  double value = 0.0;
  double min_value = 0.0;
  double max_value = 1.0;
  double step = 1.0;
  double progress = 0.0;
  int64_t count = 0;
  int64_t max_count = 0;
  double size = 0.0;
  double thickness = 1.0;
  double offset = 0.0;
  double max_offset = 0.0;
  bool max_offset_set = false;
  /* ScrollArea post-layout transform bookkeeping. */
  double scroll_applied_offset = 0.0;
  uint64_t scroll_layout_pass = UINT64_MAX;
  double viewport_extent = 0.0;
  double content_extent = 0.0;
  double item_height = 0.0;
  int64_t item_count = 0;
  int64_t selected_index = -1;
  int64_t hovered_row = -1;
  int64_t pressed_row = -1;
  int64_t overscan = 0;
  bool variable_height = false;
  bool recycle = false;
  bool row_state_styles = false;
  int32_t orientation = 0;
  int64_t queue_count = 0;
  int64_t queue_max = 0;
  int64_t duration_ms = 0;
  int64_t delay_ms = 0;
  int64_t remaining_ms = 0;
  double tick_accum_ms = 0.0;
  /* Native ScrollArea/Scrollbar indicator colors, radius (-1 = auto pill)
   * and pointer state. Defaults preserve the neutral scrollbar look. */
  wy_color scrollbar_track_color = {};
  bool scrollbar_track_color_set = false;
  wy_color scrollbar_thumb_color = {0x9E, 0x9E, 0x9E, 0xFF};
  wy_color scrollbar_thumb_hover_color = {0x9E, 0x9E, 0x9E, 0xFF};
  wy_color scrollbar_thumb_pressed_color = {0x9E, 0x9E, 0x9E, 0xFF};
  double scrollbar_radius = -1.0;
  bool scrollbar_hovered = false;
  bool scrollbar_pressed = false;
  int64_t group_id = 0;
  int64_t radio_group = 0;

  /* Overlay/focus/layout state. */
  wy_component anchor = 0;
  /* Attached trigger component for Popup/Modal/Notification (0 = none). */
  wy_component trigger = 0;
  /* Reverse binding owned by a trigger component: the overlay it drives. */
  wy_component trigger_overlay = 0;
  wy_component return_focus = 0;
  wy_component return_focus_fallback = 0;
  wy_component captured_return_focus = 0;
  wy_component focus_scope = 0;
  /* Generic Popup placement: wy_popup_placement, anchor-relative offsets or a
   * screen point when anchor is 0. */
  int32_t placement = 0;
  /* True after WY_ACTION_OPEN_AT selected explicit point placement; cleared
   * when an explicit anchor or trigger binding takes over. */
  bool overlay_point_placement = false;
  double offset_x = 0.0;
  double offset_y = 0.0;
  double collision_padding = 0.0;
  double arrow_size = 0.0;
  bool match_anchor_width = false;
  bool match_width_applied = false;
  bool match_width_suspended = false;
  wy_length match_width_previous = {};
  wy_length match_width_applied_value = {};
  bool overlay_rtl = false;
  int64_t overlay_z = 0;
  bool close_on_focus_loss = false;
  bool scroll_lock = false;
  bool auto_dismiss_requested = false;
  uint32_t last_dismiss_reason = 0;
  struct OverlayPlacementCache {
    bool valid = false;
    uint32_t generation = 0;
    OverlayPlacementSpec spec = {};
    OverlayPlacementSolution solution = {};
  } placement_cache;
  std::string title;
  std::string message;
  std::string description;
  std::string confirm_label;
  std::string cancel_label;
  uint64_t icon_handle = 0;
  double gap = 0.0;
  /* Choice/range intrinsic indicator overrides; zero/transparent means the
   * component keeps its legacy neutral default for that part. */
  int32_t control_size = 0;
  double indicator_size = 0.0;
  double track_size = 0.0;
  double thumb_size = 0.0;
  wy_color indicator_color = {};
  wy_color indicator_border_color = {};
  wy_color indicator_background_color = {};
  wy_color mark_color = {};
  wy_color track_color = {};
  wy_color track_active_color = {};
  wy_color thumb_color = {};
  wy_insets padding = {};
  wy_insets margin = {};
  wy_color background = {};
  wy_color border_color = {};
  double border_width = 0.0;
  double border_radius = 0.0;
  int32_t align_items = 0;
  int32_t justify_content = 0;
  bool padding_set = false;
  bool margin_set = false;
  bool background_set = false;
  bool border_set = false;

  /* Composition slots keep slot identity for creation-time composition. */
  std::vector<ComponentSlotRecord> slots;
  /* FocusScope registered descendants; empty means discover from tree. */
  std::vector<wy_component> focusables;
  /* FocusScope composite/roving-focus/selection state. */
  int32_t composite_orientation = WY_COMPOSITE_ORIENTATION_BOTH;
  bool composite_loop = true;
  int32_t composite_selection_mode = WY_COMPOSITE_SELECTION_NONE;
  bool composite_follow_focus = false;
  bool composite_follow_selection = false;
  bool composite_rtl = false;
  bool composite_typeahead = true;
  int64_t composite_page_stride = 1;
  uint64_t composite_active_key = 0;
  uint64_t composite_anchor_key = 0;
  bool composite_has_anchor = false;
  uint64_t composite_item_key = 0;
  std::string composite_typeahead_text;
  double composite_typeahead_timestamp = 0.0;
  /* Sorted unique item keys for the live selection; active/selection are keyed
   * so stable retention survives destroy/recycle and slot rebinding. */
  std::vector<uint64_t> composite_selected_keys;
  /* Reusable live candidate item handles for the owning FocusScope. */
  std::vector<wy_node> composite_items;
  /* Deferred destroy cleanup events (scope survives while items are removed). */
  bool composite_pending_active = false;
  int32_t composite_pending_active_old = -1;
  int32_t composite_pending_active_new = -1;
  bool composite_pending_selection = false;
  int32_t composite_pending_selection_index = -1;

  /* Generic component presence lifecycle (phase machine + paint-only advance). */
  uint32_t presence_phase = WY_PRESENCE_PHASE_VISIBLE;
  bool presence_started = false;
  bool presence_hide_on_exit = true;
  uint64_t presence_generation = 0;
  /* Generic component validation state (no core validation rules). */
  bool invalid = false;
  bool required = false;
  uint32_t presence_enter_ms = 0;
  uint32_t presence_exit_ms = 0;
  double presence_elapsed_ms = 0.0;

  /* List data provider and bounded materialized rows. */
  bool has_provider = false;
  wy_data_provider provider = {};
  wy_data_text_fn text_provider = nullptr;
  std::vector<std::string> items;
  std::vector<wy_node> item_nodes;
  int64_t first_materialized = -1;
  int64_t last_materialized = -1;

  /* Input/TextArea bounded edit history. */
  std::vector<TextEditSnapshot> undo_stack;
  std::vector<TextEditSnapshot> redo_stack;
  /* Stable backing store for one computed borrowed output string. */
  std::string borrowed_string;

  /* Internal visual children for the feedback/overlay families. */
  wy_node fill_node = 0;
  wy_node thumb_node = 0;
  /* Internal control indicators: checkbox/radio box, its check/dot mark, and
   * the toggle/range track. They are plain nodes, not components, so the
   * native control keeps the whole hit area. */
  wy_node indicator_node = 0;
  wy_node mark_node = 0;
  wy_node mark_alt_node = 0;
  wy_node face_node = 0;
  wy_node track_node = 0;
  wy_node title_node = 0;
  wy_node message_node = 0;
  std::vector<wy_node> spinner_dots;

  /* Built-in extension state for types implemented outside src/core (Term). */
  const ComponentExtensionOps* extension_ops = nullptr;
  void* extension_state = nullptr;
};

// Last successful text measurement for one node. Reflows revisit the same text
// runs with unchanged style and width; remembering the result avoids hashing
// and probing the font layout cache for every wrapped run on every pass.
struct NodeTextMetricsCache {
  const Font* font = nullptr;
  float size = 0.0f;
  float line_height = 0.0f;
  float letter_spacing = 0.0f;
  float max_width = 0.0f;
  float pixel_scale = 1.0f;
  int32_t wrap = 0;
  bool ellipsis = false;
  bool valid = false;
  float width = 0.0f;
  float height = 0.0f;
};

// Cold node payloads are allocated only for nodes that use them. A 100k-node
// empty tree must stay under the 64 MB acceptance budget, so View3D, canvas,
// instance, component and event-hook state does not live in every Node.
struct NodeA11yRelations {
  wy_node labelled_by = 0;
  wy_node described_by = 0;
  wy_node controls = 0;
  wy_node owns = 0;
  wy_node active_descendant = 0;
  bool controls_explicit = false;
  bool controls_auto = false;
};

struct NodeExtras {
  wy_view3d_desc view3d = {};
  std::vector<wy_instance> view3d_instances;
  std::vector<CanvasCommand> canvas;
  std::vector<EventHook> event_hooks;
  std::unique_ptr<ComponentData> component;
  NodeTextMetricsCache text_metrics;
  NodeA11yRelations a11y_relations;
  std::string debug_name;
  std::string a11y_name;
  std::string a11y_description;
  std::string font_family;
  wy_rect image_src = {};
  wy_texture texture = 0;
  uint8_t image_fit = 0;
};

// Compact per-node text style. The public wy_text_style carries a fixed
// 64-byte family name; storing it directly on every node would exceed the
// 512-byte Node budget. The family string lives cold in NodeExtras and is
// assembled on demand for layout, paint, dump and component accessors.
struct NodeTextStyle {
  wy_font font = 0;
  float size = 16.0f;
  float line_height = 0.0f;
  wy_color color = {0, 0, 0, 255};
  int32_t align = 0;
  int32_t wrap = 1;
  float letter_spacing = 0.0f;
  int32_t font_weight = 400;
  int32_t font_style = WY_FONT_STYLE_NORMAL;
};

// Compact style summary cached on each node. The wy_style layout is public, so
// its paint-relevant fields span several cache lines; the snapshot walker uses
// this summary to reject plain or invisible nodes without touching wy_style.
inline constexpr uint32_t kNodePaintDisplayVisible = 1u << 0;
inline constexpr uint32_t kNodePaintLayer = 1u << 1;
inline constexpr uint32_t kNodePaintBackground = 1u << 2;
inline constexpr uint32_t kNodePaintBorder = 1u << 3;
inline constexpr uint32_t kNodePaintStateClean = 1u << 4;
inline constexpr uint32_t kNodePaintIdentityTransform = 1u << 5;
inline constexpr uint32_t kNodePaintClipChildren = 1u << 6;
inline constexpr uint32_t kNodePaintHasZIndex = 1u << 7;
inline constexpr uint32_t kNodePaintDisplayNotNone = 1u << 8;
inline constexpr uint32_t kNodePaintRelativeOffset = 1u << 9;
inline constexpr uint32_t kNodePaintWidthLimit = 1u << 10;
inline constexpr uint32_t kNodePaintHeightLimit = 1u << 11;

struct Node {
  // Hot traversal and paint-query fields are packed into the first cache line.
  // Per-node passes (dirty resets, layout and snapshot walking) then touch one
  // cache line instead of striding across the full node record.
  wy_node id = 0;
  wy_node parent = 0;
  std::vector<wy_node> children;
  std::unique_ptr<NodeExtras> extras;
  uint32_t generation = 1;
  uint32_t paint_flags = 0;
  wy_node_kind kind : 8 = WY_NODE_BOX;
  wy_lazy_policy lazy_policy : 8 = WY_LAZY_NORMAL;
  bool alive : 1 = false;
  bool dirty : 1 = false;
  bool visible : 1 = true;
  bool enabled : 1 = true;
  bool focused : 1 = false;
  bool antialias : 1 = true;

  wy_rect layout = {};
  wy_style style = {};
  NodeTextStyle text_style = {};
  std::string text;

  int32_t a11y_role = WY_A11Y_ROLE_NONE;
  uint32_t a11y_flags = 0;
  int32_t a11y_input_scope = WY_INPUT_SCOPE_TEXT;
  float a11y_value_min = 0.0f;
  float a11y_value_max = 0.0f;
  float a11y_value_now = 0.0f;
  float lazy_margin = 0.0f;
  float estimated_width = 0.0f;
  float estimated_height = 0.0f;

  NodeExtras& Extras() {
    if (!extras) {
      extras = std::make_unique<NodeExtras>();
    }
    return *extras;
  }

  const NodeExtras& Extras() const {
    static const NodeExtras kEmpty;
    return extras ? *extras : kEmpty;
  }

  const std::string& DebugName() const { return Extras().debug_name; }
  std::string& MutableDebugName() { return Extras().debug_name; }
  const std::string& A11yName() const { return Extras().a11y_name; }
  std::string& MutableA11yName() { return Extras().a11y_name; }
  const std::string& A11yDescription() const { return Extras().a11y_description; }
  std::string& MutableA11yDescription() { return Extras().a11y_description; }
  const NodeA11yRelations& A11yRelations() const { return Extras().a11y_relations; }
  NodeA11yRelations& MutableA11yRelations() { return Extras().a11y_relations; }
  void ClearA11yStrings() {
    if (extras != nullptr) {
      extras->a11y_name.clear();
      extras->a11y_description.clear();
    }
  }
  void ClearColdStrings() {
    if (extras != nullptr) {
      extras->debug_name.clear();
      extras->a11y_name.clear();
      extras->a11y_description.clear();
      extras->font_family.clear();
    }
  }
};

inline size_t BoundedFontFamilyLength(const char* family) {
  if (family == nullptr) {
    return 0;
  }
  size_t length = 0;
  while (length < WY_FONT_FAMILY_MAX && family[length] != '\0') {
    ++length;
  }
  return length;
}

inline wy_text_style ToPublicTextStyle(const Node& node) {
  wy_text_style style = {};
  style.struct_size = sizeof(style);
  style.font = node.text_style.font;
  style.size = node.text_style.size;
  style.line_height = node.text_style.line_height;
  style.color = node.text_style.color;
  style.align = node.text_style.align;
  style.wrap = node.text_style.wrap;
  style.letter_spacing = node.text_style.letter_spacing;
  style.font_weight = node.text_style.font_weight;
  style.font_style = node.text_style.font_style;
  const std::string& family = node.Extras().font_family;
  const size_t length = std::min(family.size(), static_cast<size_t>(WY_FONT_FAMILY_MAX - 1));
  if (length != 0) {
    std::memcpy(style.font_family, family.data(), length);
  }
  style.font_family[length] = '\0';
  return style;
}

inline void AssignNodeTextStyle(Node& node, const wy_text_style& style) {
  node.text_style.font = style.font;
  node.text_style.size = style.size;
  node.text_style.line_height = style.line_height;
  node.text_style.color = style.color;
  node.text_style.align = style.align;
  node.text_style.wrap = style.wrap;
  node.text_style.letter_spacing = style.letter_spacing;
  node.text_style.font_weight = style.font_weight;
  node.text_style.font_style = style.font_style;
  const size_t length = std::min(BoundedFontFamilyLength(style.font_family),
                                 static_cast<size_t>(WY_FONT_FAMILY_MAX - 1));
  if (length == 0) {
    if (node.extras != nullptr) {
      node.extras->font_family.clear();
    }
    return;
  }
  node.Extras().font_family.assign(style.font_family, length);
}

inline void CopyNodeTextStyle(Node& node, const Node& source) {
  node.text_style = source.text_style;
  const std::string& family = source.Extras().font_family;
  if (family.empty()) {
    if (node.extras != nullptr) {
      node.extras->font_family.clear();
    }
  } else {
    node.Extras().font_family = family;
  }
}

inline bool StyleHasIdentityTransform(const wy_style& style) {
  const float* t = style.transform;
  return t[0] == 1.0f && t[1] == 0.0f && t[2] == 0.0f && t[3] == 1.0f && t[4] == 0.0f &&
         t[5] == 0.0f;
}

inline bool StyleHasAnyShadow(const wy_style& style) {
  return style.shadow_color.a != 0 || style.shadow_ambient_color.a != 0;
}

// True when this node is a Modal whose default viewport centering is active on
// at least one axis: identity transform and that axis has no explicit edge
// inset. Explicit left/right/top/bottom or transform overrides disable
// automatic placement on the affected axis (or both for transforms).
inline bool ModalCentersInViewport(const Node& node) {
  if (node.extras == nullptr || !node.extras->component) {
    return false;
  }
  const ComponentData* data = node.extras->component.get();
  if (data->type_id != WY_TYPE_MODAL || !StyleHasIdentityTransform(node.style)) {
    return false;
  }
  const wy_style& style = node.style;
  const bool center_x = style.left.kind == WY_LENGTH_AUTO && style.right.kind == WY_LENGTH_AUTO;
  const bool center_y = style.top.kind == WY_LENGTH_AUTO && style.bottom.kind == WY_LENGTH_AUTO;
  return center_x || center_y;
}

inline bool ModalAxisAutoCentered(const Node& node, bool horizontal) {
  if (node.extras == nullptr || !node.extras->component) {
    return false;
  }
  const ComponentData* data = node.extras->component.get();
  if (data->type_id != WY_TYPE_MODAL || !StyleHasIdentityTransform(node.style)) {
    return false;
  }
  const wy_style& style = node.style;
  return horizontal ? (style.left.kind == WY_LENGTH_AUTO && style.right.kind == WY_LENGTH_AUTO)
                    : (style.top.kind == WY_LENGTH_AUTO && style.bottom.kind == WY_LENGTH_AUTO);
}

// Shared per-axis override rule for Tooltip and Notification default
// placement: identity transform and no explicit edge inset on that axis.
inline bool OverlayAxisAutoPlaced(const Node& node, uint32_t type_id, bool horizontal) {
  if (node.extras == nullptr || !node.extras->component) {
    return false;
  }
  const ComponentData* data = node.extras->component.get();
  if (data->type_id != type_id || !StyleHasIdentityTransform(node.style)) {
    return false;
  }
  const wy_style& style = node.style;
  return horizontal ? (style.left.kind == WY_LENGTH_AUTO && style.right.kind == WY_LENGTH_AUTO)
                    : (style.top.kind == WY_LENGTH_AUTO && style.bottom.kind == WY_LENGTH_AUTO);
}

inline bool TooltipAxisAutoPlaced(const Node& node, bool horizontal) {
  return OverlayAxisAutoPlaced(node, WY_TYPE_TOOLTIP, horizontal);
}

inline bool NotificationAxisAutoPlaced(const Node& node, bool horizontal) {
  return OverlayAxisAutoPlaced(node, WY_TYPE_NOTIFICATION, horizontal);
}

// Keep the empty-node footprint inside the 100k-node / 64 MB acceptance budget.
static_assert(sizeof(Node) <= 512, "Node grew past the 100k-node memory budget");

// Called after every write to Node::style. The cached flags mirror only the
// paint decisions made directly from style fields; visibility remains on Node.
inline void RefreshPaintFlags(Node& node) {
  const wy_style& style = node.style;
  uint32_t flags = 0;
  if (style.display != WY_DISPLAY_NONE) {
    flags |= kNodePaintDisplayNotNone;
    if (style.opacity > 0.0f) {
      flags |= kNodePaintDisplayVisible;
    }
  }
  if (style.z_index != 0) {
    flags |= kNodePaintHasZIndex;
  }
  if (style.opacity < 0.999f || style.blur_radius > 0.0f || StyleHasAnyShadow(style) ||
      style.blend_mode != WY_BLEND_SRC_OVER) {
    flags |= kNodePaintLayer;
  }
  if (style.background.a != 0) {
    flags |= kNodePaintBackground;
  }
  bool has_border_color = style.border_color.a != 0;
  for (const wy_color& side : style.border_colors) {
    has_border_color = has_border_color || side.a != 0;
  }
  if (has_border_color) {
    flags |= kNodePaintBorder;
  }
  if (style.opacity == 1.0f && style.blur_radius == 0.0f && style.shadow_color.r == 0 &&
      style.shadow_color.g == 0 && style.shadow_color.b == 0 && style.shadow_color.a == 0 &&
      style.shadow_offset_x == 0.0f && style.shadow_offset_y == 0.0f && style.shadow_blur == 0.0f &&
      style.shadow_ambient_color.r == 0 && style.shadow_ambient_color.g == 0 &&
      style.shadow_ambient_color.b == 0 && style.shadow_ambient_color.a == 0 &&
      style.shadow_ambient_offset_x == 0.0f && style.shadow_ambient_offset_y == 0.0f &&
      style.shadow_ambient_blur == 0.0f && style.blend_mode == WY_BLEND_SRC_OVER) {
    flags |= kNodePaintStateClean;
  }
  if (style.transform[0] == 1.0f && style.transform[1] == 0.0f && style.transform[2] == 0.0f &&
      style.transform[3] == 1.0f && style.transform[4] == 0.0f && style.transform[5] == 0.0f) {
    flags |= kNodePaintIdentityTransform;
  }
  if (style.min_width.kind != WY_LENGTH_AUTO || style.max_width.kind != WY_LENGTH_AUTO) {
    flags |= kNodePaintWidthLimit;
  }
  if (style.min_height.kind != WY_LENGTH_AUTO || style.max_height.kind != WY_LENGTH_AUTO) {
    flags |= kNodePaintHeightLimit;
  }
  if (style.position == WY_POSITION_RELATIVE &&
      (style.left.kind != WY_LENGTH_AUTO || style.right.kind != WY_LENGTH_AUTO ||
       style.top.kind != WY_LENGTH_AUTO || style.bottom.kind != WY_LENGTH_AUTO)) {
    flags |= kNodePaintRelativeOffset;
  }
  if (style.overflow_x != WY_OVERFLOW_VISIBLE || style.overflow_y != WY_OVERFLOW_VISIBLE) {
    flags |= kNodePaintClipChildren;
  }
  node.paint_flags = flags;
}

// Platform-neutral accessibility projection of the retained tree. Native
// bridges consume this snapshot on their own thread instead of walking
// wy_context, which is UI-thread confined. The definition is private to
// src/core/a11y.cpp; other modules use the accessors below so platform code
// never depends on core internals.
struct A11ySnapshot;
struct A11ySnapshotNode;

struct MeshResource {
  std::vector<wy_vertex> vertices;
  std::vector<uint32_t> indices;
};

struct TextureResource {
  std::vector<uint8_t> rgba;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  wy_texture_format format = WY_TEXTURE_RGBA8_UNORM;
};

struct MaterialResource {
  wy_material_model model = WY_MATERIAL_UNLIT;
  wy_color base_color = {255, 255, 255, 255};
  wy_texture base_texture = 0;
  bool cull_backfaces = true;
};

struct InstanceResource {
  wy_mesh mesh = 0;
  wy_material material = 0;
  float transform[16] = {};
};

struct Buffer {
  std::string data;
};

struct Image {
  std::vector<uint8_t> rgba;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  // Internal software-renderer hint: the recycled capture buffer already
  // contains the last frame represented by the retained tile cache, so
  // unchanged tile hits need not be copied back into it.
  bool tiles_reusable = false;
};

// Per-tile software raster cache. Entries are immutable once published and are
// keyed by the deterministic content hash of every command that can affect the
// tile. The renderer may replace an entry only after a new tile is complete.
struct CachedTile {
  uint64_t hash = 0;
  bool valid = false;
  bool empty = true;
  std::vector<uint8_t> rgba;
};

struct TileCache {
  int width = 0;
  int height = 0;
  int tile_size = 0;
  int margin = 0;
  // Combined device x page x pinch scale generation. A scale change makes every
  // retained tile stale even when the physical target size is unchanged.
  uint64_t scale_epoch = 0;
  std::vector<CachedTile> entries;
};

// Content tag for one captured frame buffer. A captured frame can be rendered
// again into the same buffer without copying cached tiles only when the frame
// snapshot content is proven identical to the frame that produced the pixels
// already stored in the buffer. The frame pointer plus frame id, content
// generation and render-affecting context state form that tag. The software
// serial binds recycled pixels to the exact retained tile-cache state and is
// advanced after every successful software render; a debug overlay makes the
// buffer non-reusable because overlays are drawn after tile rasterization.
struct CaptureBufferMeta {
  const void* frame = nullptr;
  uint64_t frame_id = 0;
  uint64_t content_generation = 0;
  uint64_t scale_epoch = 0;
  uint64_t software_serial = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t debug_flags = 0;
  float render_scale = 1.0f;
  float content_offset_x = 0.0f;
  float content_offset_y = 0.0f;
  wy_color clear_color = {};
  bool valid = false;
};

// Bounded recycle slot for capture image buffers. Repeated captures of the same
// size reuse the pixel allocation instead of allocating and zero-filling a full
// frame every time; ownership is transferred only when the caller releases the
// returned image. The metadata travels with the buffer, so the hot capture path
// never allocates or hashes a pointer-keyed map entry.
struct CaptureBufferPool {
  std::mutex mutex;
  std::vector<uint8_t> buffer;
  CaptureBufferMeta meta;
};

// Software-backend retained command analysis. `analysis` describes the frame
// currently stored in `wy_context::software_image`; the next present can then
// compute exact command damage and repaint only the changed rectangles instead
// of every 256x256 tile that happens to contain a changed command.
struct SoftwareFrameState {
  std::vector<CommandAnalysis> analysis;
  bool valid = false;
  uint64_t frame_id = 0;
  uint64_t serial = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  wy_color clear_color = {};
  uint64_t scale_epoch = 0;
  uint64_t content_generation = 0;
  float content_offset_x = 0.0f;
  float content_offset_y = 0.0f;
  uint32_t debug_flags = 0;
  // Diagnostics for deterministic tests: whether the last software frame used
  // command damage, how much area it covered, and how many draw commands (and
  // text commands) were actually replayed.
  bool last_exact_damage = false;
  // True when the software framebuffer is known to match this frame without a
  // raster pass. Only command-damage frames opt into skipping the platform
  // present; legacy tile-only frames keep their historical present behavior.
  bool skip_present = false;
  uint32_t last_damage_rects = 0;
  uint64_t last_damage_pixels = 0;
  uint32_t last_damage_draws = 0;
  uint32_t last_damage_texts = 0;
};

class NodeStore {
 public:
  static constexpr uint32_t kInvalidIndex = 0xffffffffu;

  NodeStore() = default;
  NodeStore(const NodeStore&) = delete;
  NodeStore& operator=(const NodeStore&) = delete;

  Node* Get(wy_node handle) {
    const uint32_t raw_index = static_cast<uint32_t>(handle);
    if (raw_index == 0) {
      return nullptr;
    }
    const uint32_t index = raw_index - 1;
    if (index >= next_index_) {
      return nullptr;
    }
    // Blocks are appended before next_index_ enters them and never cleared
    // individually, so index < next_index_ guarantees an allocated block.
    Node* node = &blocks_[index / kBlockSize][index % kBlockSize];
    if (!node->alive || node->generation != static_cast<uint32_t>(handle >> 32)) {
      return nullptr;
    }
    return node;
  }

  const Node* Get(wy_node handle) const { return const_cast<NodeStore*>(this)->Get(handle); }
  wy_node Create(wy_node parent, wy_node_kind kind, const wy_style* style);
  void Destroy(wy_node handle);
  void Clear();

  wy_node Root() const { return root_; }
  // True when `handle` is one of the scene roots. A shared store holds one root
  // per framework window plus the default context scene root.
  bool IsRoot(wy_node handle) const {
    return std::find(roots_.begin(), roots_.end(), handle) != roots_.end();
  }
  uint32_t AliveCount() const { return alive_; }

  template <typename Fn>
  void ForEach(Fn&& fn) {
    // Callbacks may create nodes/blocks reentrantly. Keep the initial block
    // count and re-index blocks_ on every outer iteration; the Node arrays
    // themselves stay put when the unique_ptr vector reallocates.
    uint32_t remaining = next_index_;
    const size_t initial_blocks = blocks_.size();
    for (size_t block_index = 0; block_index < initial_blocks && remaining > 0; ++block_index) {
      const std::unique_ptr<Node[]>& block = blocks_[block_index];
      if (block == nullptr) {
        if (remaining > kBlockSize) {
          remaining -= kBlockSize;
        } else {
          remaining = 0;
        }
        continue;
      }
      const uint32_t count = remaining < kBlockSize ? remaining : kBlockSize;
      remaining -= count;
      Node* base = block.get();
      for (uint32_t offset = 0; offset < count; ++offset) {
        Node& node = base[offset];
        if (node.alive) {
          fn(node);
        }
      }
    }
  }

  template <typename Fn>
  void ForEach(Fn&& fn) const {
    uint32_t remaining = next_index_;
    const size_t initial_blocks = blocks_.size();
    for (size_t block_index = 0; block_index < initial_blocks && remaining > 0; ++block_index) {
      const std::unique_ptr<Node[]>& block = blocks_[block_index];
      if (block == nullptr) {
        if (remaining > kBlockSize) {
          remaining -= kBlockSize;
        } else {
          remaining = 0;
        }
        continue;
      }
      const uint32_t count = remaining < kBlockSize ? remaining : kBlockSize;
      remaining -= count;
      const Node* base = block.get();
      for (uint32_t offset = 0; offset < count; ++offset) {
        const Node& node = base[offset];
        if (node.alive) {
          fn(node);
        }
      }
    }
  }

 private:
  static constexpr uint32_t kBlockSize = 256;

  Node* At(uint32_t index) {
    if (index >= next_index_) {
      return nullptr;
    }
    const uint32_t block = index / kBlockSize;
    const uint32_t offset = index % kBlockSize;
    if (block >= blocks_.size() || blocks_[block] == nullptr) {
      return nullptr;
    }
    return &blocks_[block][offset];
  }

  const Node* At(uint32_t index) const { return const_cast<NodeStore*>(this)->At(index); }
  wy_node MakeHandle(uint32_t index, uint32_t generation) const;

  std::vector<std::unique_ptr<Node[]>> blocks_;
  std::vector<uint32_t> free_;
  std::vector<wy_node> roots_;
  uint32_t next_index_ = 0;
  wy_node root_ = 0;
  uint32_t alive_ = 0;
};

// Bounded performance history stored directly in wy_context. Fixed-capacity
// rings avoid per-frame heap allocations and keep diagnostics snapshots
// reproducible over the retained window.
inline constexpr uint32_t kFrameHistoryCapacity = 256;
inline constexpr uint32_t kPresentHistoryCapacity = 256;

struct FrameHistorySample {
  uint64_t frame_index = 0;
  uint32_t frame_us = 0;
  uint32_t layout_us = 0;
  uint32_t paint_us = 0;
  uint32_t timing_capabilities = 0;
  uint32_t draw_calls = 0;
  uint32_t dirty_rects = 0;
  uint32_t tile_count = 0;
  uint32_t tile_rasterized = 0;
  uint32_t tile_cache_hits = 0;
  uint32_t tile_cache_misses = 0;
  uint32_t tile_draw_calls = 0;
  uint32_t layer_cache_hits = 0;
  uint32_t layer_cache_misses = 0;
  uint32_t layer_cache_entries = 0;
  uint64_t layer_cache_bytes = 0;
  uint8_t skipped = 0;
};

struct FrameHistory {
  FrameHistorySample samples[kFrameHistoryCapacity] = {};
  uint32_t count = 0;
  uint32_t write_index = 0;
  uint64_t total_samples = 0;
};

struct PresentHistorySample {
  uint64_t frame_index = 0;
  uint32_t present_us = 0;
  uint32_t present_cpu_us = 0;
  uint32_t raster_us = 0;
  uint32_t encode_us = 0;
  uint32_t submit_us = 0;
  uint32_t present_wait_us = 0;
  uint32_t gpu_wait_us = 0;
  uint32_t command_acquire_us = 0;
  uint32_t gpu_us = 0;
  uint32_t timing_capabilities = 0;
  uint32_t present_mode = 0;
  uint8_t gpu_timing_valid = 0;
};

struct PresentHistory {
  PresentHistorySample samples[kPresentHistoryCapacity] = {};
  uint32_t count = 0;
  uint32_t write_index = 0;
  uint64_t total_samples = 0;
};

}  // namespace wenyi

struct wy_context {
  // The immutable application runtime. The first (public) context owns it; a
  // window-scoped scene view references the same object. `owned_app` stays null
  // for a scene view.
  std::unique_ptr<wenyi::AppRuntime> owned_app;
  wenyi::AppRuntime& app;
  // Shared services exposed through references so the existing scene-oriented
  // implementation keeps one spelling for application-owned state.
  wenyi::NodeStore& nodes;
  wenyi::ResourceStore<wenyi::MeshResource>& meshes;
  wenyi::ResourceStore<wenyi::TextureResource>& textures;
  wenyi::ResourceStore<wenyi::MaterialResource>& materials;
  wenyi::ResourceStore<wenyi::InstanceResource>& instances;
  wenyi::ResourceStore<std::shared_ptr<wenyi::Font>>& fonts;
  wy_font& default_font;
  wenyi::FontProvider& font_provider;
  wy_system_theme& system_theme;
  bool& system_theme_valid;
  std::unique_ptr<wenyi::RenderBackend>& backend;
  std::unique_ptr<wenyi::RenderBackend>& fallback_backend;
  std::unique_ptr<wenyi::PlatformAdapter>& platform;
  std::string& gpu_driver;
  std::string& font_dir;
  std::string& requested_platform;
  std::string& requested_backend;
  std::string& platform_id;
  std::string& backend_id;
  bool& null_renderer;
  bool& gpu;
  bool& gpu_requested;
  bool& quit;
  bool owns_app = false;

  // Per-scene/window state. The root, layout viewport, scale model, focus,
  // hover, IME and a11y bridge belong to exactly one window. A context without
  // a window still owns an independent scene for legacy and embedder use.
  wy_config config = {};
  wy_node scene_root = 0;
  /* Deterministic opaque background composited under the scene when a window
   * backdrop request falls back to core rendering. */
  bool window_backdrop_fallback_active = false;
  wy_color window_backdrop_fallback_color = {0, 0, 0, 255};
  // Scale model. `layout_width/height` is the reflowed layout viewport in
  // layout units; `device_scale` maps layout units to physical pixels at page
  // zoom 1; `page_zoom` reflows (layout units shrink as zoom grows);
  // `pinch_zoom` is transform-only and never reflows. `render_scale` is the
  // combined device x page x pinch factor used by paint, input, IME and a11y.
  int32_t layout_width = 0;
  int32_t layout_height = 0;
  float device_scale = 1.0f;
  float page_zoom = 1.0f;
  float pinch_zoom = 1.0f;
  float render_scale = 1.0f;
  bool layout_valid = false;
  // Cumulative evidence counters exposed through wy_context_get_scale_info.
  uint64_t layout_passes = 0;
  uint64_t layout_skips = 0;
  uint64_t scale_epoch = 0;
  uint64_t tile_cache_resets = 0;
  // Persistent software frame buffer. Reusing it lets the tile cache update
  // only damaged tiles instead of allocating, clearing and copying the whole
  // frame on every present.
  wenyi::Image software_image;
  int32_t output_color_space = WY_OUTPUT_COLOR_SPACE_SDR_SRGB;
  bool hdr_active = false;
  int32_t pixel_width = 0;
  int32_t pixel_height = 0;
  int32_t window_logical_width = 0;
  int32_t window_logical_height = 0;
  // Window events arrive in physical pixels and the scene is converted through
  // render_scale (device x page x pinch); SDL3 on Windows reports high-DPI
  // window coordinates in physical pixels.
  bool window_pixel_coordinates = false;
  float content_offset_x = 0.0f;
  float content_offset_y = 0.0f;
  // Platform safe-area/cutout/keyboard insets in layout units. The scene root
  // still owns the full window border box for background painting; its
  // children are arranged inside this inset content viewport.
  wy_insets root_insets = {};
  // Set when focus moves to a text editor or the visible viewport shrinks
  // (keyboard/cutout). Consumed once by the next layout pass to reveal the
  // focused field inside its nearest ScrollArea/List without fighting manual
  // scrolling on unrelated layout passes.
  bool reveal_focused_editor = false;
  bool ime_area_valid = false;
  wy_rect ime_area = {};
  float ime_caret_x = 0.0f;
  // Component input that currently owns the automatic IME area, or 0 when the
  // cached area came from wy_context_set_ime_area or no component is managed.
  wy_node ime_area_component = 0;
  // Logical layout font size owned by the focused component input; 0 when an
  // explicit area owner, raw/custom input or no component owns the IME state.
  float ime_font_size = 0.0f;
  // Scale epoch applied by the latest platform set_text_input_area call.
  uint64_t ime_applied_scale_epoch = 0;
  bool text_input_running = false;
  std::unique_ptr<wenyi::FrameSnapshot> frame;
  // Recycled frame snapshot that preserves command-vector capacity across
  // commits. The previous immutable frame moves here after a new frame is built.
  std::unique_ptr<wenyi::FrameSnapshot> frame_spare;
  wy_window* window = nullptr;
  void* native_window = nullptr;
  // Per-window opt-in native accessibility bridge. Null when accessibility is
  // not enabled; the platform adapter owns the native provider.
  void* a11y_bridge = nullptr;
  // Last pointer position in scene coordinates and the node under the pointer.
  // Hover enter/leave is synthesized from this state so platform events and the
  // deterministic injectors share one pointer semantic.
  wy_node hover_node = 0;
  float pointer_x = 0.0f;
  float pointer_y = 0.0f;
  int32_t pointer_id = 0;
  int32_t pointer_type = WY_POINTER_TYPE_UNKNOWN;
  int32_t cursor_shape = WY_CURSOR_AUTO;
  bool pointer_capture = false;
  uint64_t frame_index = 0;
  // Reentrancy guard for wy_context_frame: nested frame calls return
  // WY_ERR_REENTRANT before advancing shared motion scratch state.
  uint32_t frame_depth = 0;
  // Frame delta supplied to wy_context_frame for deterministic animation and
  // replay recording. Commit-only callers report 0.
  double debug_frame_dt = 0.0;
  bool dirty = false;
  bool frame_requested = false;
  // Handles of nodes marked dirty since the last commit so commit clears only
  // touched nodes instead of striding the entire node store. Falls back to a
  // full scan if tracking allocation ever failed.
  std::vector<wy_node> dirty_nodes;
  bool dirty_tracking_fallback = false;
  bool gpu_frame = false;
  bool software_fallback_active = false;
  // Optional max_fps pacing deadline. Stored as steady-clock nanoseconds so the
  // core header does not depend on <chrono>.
  bool pacing_valid = false;
  uint64_t pacing_next_ns = 0;
  uint32_t debug_flags = 0;
  // Process-unique scene identity. The GPU device is shared by every window, so
  // a raw pointer is not enough: allocator reuse can make a new scene look like
  // the previous owner. The serial forces a full GPU rebase on every real scene
  // switch.
  uint64_t serial = 0;
  uint64_t content_generation = 0;
  wenyi::TileCache tile_cache;
  wenyi::SoftwareFrameState software_frame;
  std::shared_ptr<wenyi::CaptureBufferPool> capture_pool;
  std::vector<wy_rect> damage_rects;
  wy_node focused = 0;
  std::vector<wenyi::DebugEvent> events;
  std::string last_error;
  std::string last_error_operation;
  wy_status last_error_status = WY_OK;
  int32_t last_error_domain = 0;
  int32_t last_error_code = 0;
  int32_t last_error_severity = 2;
  uint64_t last_error_detail = 0;
  wy_frame_stats stats = {};
  wy_present_stats present_stats = {};
  wenyi::FrameHistory frame_history;
  wenyi::PresentHistory present_history;
  // Opt-in live inspector transport. `inspector_pipe` is a Windows pipe
  // handle; other platforms leave it null. Only the application context
  // initializes the transport.
  void* inspector_pipe = nullptr;
  std::string inspector_name;
  std::string inspector_pending;
  bool inspector_connected = false;
  bool inspector_servicing = false;
  // Public application runtime created on this context, if any. The inspector
  // and AI protocol need it to route runtime snapshots/control commands; it is
  // an opaque private link and never enters a public ABI.
  void* app_handle = nullptr;

  // The application context constructor owns a fresh AppRuntime. A window scene
  // view borrows an existing runtime and a shared NodeStore.
  wy_context();
  wy_context(wenyi::AppRuntime& shared, wy_node root);
  // Defined in context.cpp so the platform adapter type stays complete at the
  // point where the owned adapter is destroyed.
  ~wy_context();
};

namespace wenyi {

// True when a runtime binding whose source value is explicitly annotated
// secret targets this native node, so core snapshots redact derived text.
bool NodePropertySecretBound(const wy_context* ctx, wy_node node);

// The retained scene root for this context/window. A window-scoped scene always
// has its own root; the fallback keeps a freshly created context valid before
// its first root is published.
inline wy_node SceneRoot(const wy_context* ctx) {
  if (ctx == nullptr) {
    return 0;
  }
  return ctx->scene_root != 0 ? ctx->scene_root : ctx->nodes.Root();
}

}  // namespace wenyi

struct wy_canvas {
  wy_context* ctx = nullptr;
  wy_node node = 0;
  bool active = false;
  wenyi::CanvasState state;
  std::vector<wenyi::CanvasState> stack;
};

struct wy_buffer {
  wenyi::Buffer impl;
};

struct wy_image {
  wenyi::Image impl;
  std::weak_ptr<wenyi::CaptureBufferPool> capture_pool;
  wenyi::CaptureBufferMeta capture_meta;
};

namespace wenyi {

struct ComponentRuntime;

// Application-owned runtime shared by every framework window. The public
// wy_context created by wy_context_create owns one AppRuntime; a window created
// on that context receives a window-scoped scene view that references this
// runtime. GPU device/backend, fonts and font resources, the resource cache,
// platform services (clipboard/dialogs/theme), and the window list therefore
// live exactly once per application.
//
// Scene state is intentionally not part of AppRuntime: roots, layout, scale,
// focus, hover, IME and accessibility bridges are per window.
struct AppRuntime {
  std::string gpu_driver;
  std::string font_dir;
  std::string requested_platform;
  std::string requested_backend;
  std::string platform_id;
  std::string backend_id;
  NodeStore nodes;
  ResourceStore<MeshResource> meshes{1};
  ResourceStore<TextureResource> textures{2};
  ResourceStore<MaterialResource> materials{3};
  ResourceStore<InstanceResource> instances{4};
  ResourceStore<std::shared_ptr<Font>> fonts{5};
  // Weak content cache keyed by the loaded face bytes. Repeated loads of the
  // same font data in one application (for example two component kits loading
  // the same system font files) share one immutable Font and its raster/layout
  // caches while keeping independent resource handles and lifetimes.
  struct FontContentCacheEntry {
    uint64_t hash = 0;
    std::weak_ptr<Font> font;
  };
  std::vector<FontContentCacheEntry> font_content_cache;
  // User-loaded font handles in load order. Family/weight selection prefers
  // these before provider-discovered faces when match scores tie.
  std::vector<wy_font> loaded_fonts;
  // Internal provider-face handles created by family/weight selection. They
  // are cached for the application lifetime and never treated as user loads.
  std::vector<wy_font> selected_fonts;
  struct FontPathFace {
    std::string path;
    std::string family;
    uint16_t weight = 400;
    bool italic = false;
    bool oblique = false;
  };
  struct FontPathHandle {
    std::string path;
    wy_font handle = 0;
  };
  struct FontSelectionCacheEntry {
    std::string family;
    int32_t weight = 400;
    int32_t style = 0;
    uint64_t version = 0;
    wy_font handle = 0;
  };
  std::vector<FontPathFace> font_path_faces;
  std::vector<FontPathHandle> font_path_handles;
  std::vector<FontSelectionCacheEntry> font_selections;
  bool font_path_faces_built = false;
  uint64_t font_selection_version = 0;
  wy_font default_font = 0;
  FontProvider font_provider;
  wy_system_theme system_theme = {};
  bool system_theme_valid = false;
  std::unique_ptr<RenderBackend> backend;
  std::unique_ptr<RenderBackend> fallback_backend;
  std::unique_ptr<PlatformAdapter> platform;
  std::vector<wy_window*> windows;
  // Shared private link to the owning wy_app (application-runtime tier).
  // Window scene views read it for task-deadline idle waits; cleared by
  // wy_app_destroy so no scene retains a dangling pointer.
  void* application_handle = nullptr;
  // True while the owning application context has a live inspector pipe, so
  // window scene idle waits keep the same bounded diagnostics poll cadence.
  bool inspector_active = false;
  bool gpu = false;
  bool gpu_requested = false;
  bool null_renderer = false;
  bool quit = false;
  uint64_t next_serial = 1;
  // Owner thread for the generic component runtime. The context constructor
  // records it; window scene views share the same application runtime.
  std::thread::id owner_thread;
  std::unique_ptr<ComponentRuntime> components;
  // Shared cooperative debug control. Window scenes borrow the application
  // runtime, so pause/step/breakpoints are application-wide. Debug code is a
  // compact state object allocated once with the runtime; snapshots stay
  // zero-work when no command or breakpoint is active.
  std::unique_ptr<DebugControl> debug;
  // Diagnostics live redaction mode (default or strict), owned by the context
  // application runtime and mirrored into an attached application runtime.
  uint32_t redaction_mode = 0;
  // Defined in context.cpp so the owned adapter/backend complete types are
  // visible at the point of destruction.
  ~AppRuntime();
};

// Per-node paint transform in scene layout coordinates (matches
// NodeTransform in frame_snapshot.cpp): the public 2x3 matrix is applied about
// the node's layout center. Keeps caret/IME/pointer geometry aligned with the
// same paint transform used by hit-testing.
inline Affine2D NodeSceneTransform(const Node& node) {
  if ((node.paint_flags & kNodePaintIdentityTransform) != 0) {
    return AffineIdentity();
  }
  Affine2D transform;
  std::memcpy(transform.m, node.style.transform, sizeof(transform.m));
  const float cx = node.layout.x + node.layout.w * 0.5f;
  const float cy = node.layout.y + node.layout.h * 0.5f;
  return AffineMultiply(AffineTranslate(cx, cy),
                        AffineMultiply(transform, AffineTranslate(-cx, -cy)));
}

inline Affine2D AccumulatedSceneTransform(const wy_context* ctx, const Node& node) {
  Affine2D result = AffineIdentity();
  const Node* current = &node;
  for (uint32_t depth = 0; current != nullptr && depth < 4096; ++depth) {
    if ((current->paint_flags & kNodePaintIdentityTransform) == 0) {
      result = AffineMultiply(NodeSceneTransform(*current), result);
    }
    if (ctx == nullptr || current->parent == 0) {
      break;
    }
    current = ctx->nodes.Get(current->parent);
  }
  return result;
}

inline wy_rect TransformSceneRect(const Affine2D& transform, const wy_rect& rect) {
  const float xs[4] = {rect.x, rect.x + rect.w, rect.x, rect.x + rect.w};
  const float ys[4] = {rect.y, rect.y, rect.y + rect.h, rect.y + rect.h};
  float min_x = 0.0f;
  float min_y = 0.0f;
  float max_x = 0.0f;
  float max_y = 0.0f;
  for (int index = 0; index < 4; ++index) {
    float x = 0.0f;
    float y = 0.0f;
    AffineApply(transform, xs[index], ys[index], &x, &y);
    if (index == 0) {
      min_x = max_x = x;
      min_y = max_y = y;
    } else {
      min_x = std::min(min_x, x);
      min_y = std::min(min_y, y);
      max_x = std::max(max_x, x);
      max_y = std::max(max_y, y);
    }
  }
  return wy_rect{min_x, min_y, max_x - min_x, max_y - min_y};
}

// Maps a scene-space pointer coordinate back into the node's retained layout
// coordinate space, undoing every ancestor and own paint transform. Callers
// use this before comparing pointer positions with node/track/thumb layouts.
inline bool MapScenePointToNodeLayout(const wy_context* ctx, const Node& node, float x, float y,
                                      float* out_x, float* out_y) {
  if (out_x == nullptr || out_y == nullptr) {
    return false;
  }
  const Affine2D transform = AccumulatedSceneTransform(ctx, node);
  Affine2D inverse;
  if (!AffineInvert(transform, &inverse)) {
    return false;
  }
  AffineApply(inverse, x, y, out_x, out_y);
  return std::isfinite(*out_x) && std::isfinite(*out_y);
}

Node* FindNode(wy_context* ctx, wy_node id);
const Node* FindNode(const wy_context* ctx, wy_node id);
// Hit-tests the scene while undoing per-node paint transforms, so translated
// ScrollView content and other transformed subtrees target the visible node.
wy_node HitTestSceneNode(wy_context* ctx, wy_node id, float x, float y);
// Marks one live node dirty and records it for the next commit reset.
void MarkNodeDirty(wy_context* ctx, Node* node);
void MarkDirty(wy_context* ctx, wy_node id);
// Marks the retained paint as stale without invalidating layout. Style changes
// that only affect painting (color, radius, opacity, transform, shadow, clip,
// z-order) must not force a full text-layout pass.
void MarkPaintDirty(wy_context* ctx, wy_node id);
// Marks the retained layout as stale. Layout-affecting mutations (style, text,
// tree shape, font resources, layout viewport) call this; DPI-only scale
// changes deliberately do not.
void InvalidateLayout(wy_context* ctx);

// Painted text box of a native text input. The internal text child owns the real
// text origin (inside the host border and padding) and the wrap width, so caret,
// selection and IME painting must use those values instead of the host box.
struct InputTextBox {
  const Node* text_node = nullptr;
  wy_text_style style = {};
  wy_rect origin = {};
  float width = 0.0f;
  bool valid = false;
};

inline InputTextBox ResolveInputTextBox(const wy_context* ctx, const Node& node,
                                        const ComponentData& data) {
  InputTextBox box;
  if (ctx == nullptr || data.text_node == 0) {
    return box;
  }
  const Node* text_node = FindNode(ctx, data.text_node);
  if (text_node == nullptr) {
    return box;
  }
  box.text_node = text_node;
  box.style = ToPublicTextStyle(*text_node);
  if (box.style.size <= 0.0f) {
    box.style = ToPublicTextStyle(node);
  }
  if (box.style.size <= 0.0f) {
    box.style.size = 14.0f; /* mirrors the internal text-child fallback */
  }
  box.origin =
      wy_rect{text_node->layout.x, text_node->layout.y, text_node->layout.w, text_node->layout.h};
  if (text_node->layout.h <= 0.0f) {
    // An empty field has a zero-height text child. Derive the first line box
    // from the host content box so the caret still sits where text will appear:
    // single-line inputs center the line, text areas start at the top.
    const float line_height =
        box.style.line_height > 0.0f ? box.style.line_height : box.style.size * 1.2f;
    const float inner_top = node.layout.y + node.style.border_width[0] + node.style.padding[0];
    const float inner_height = node.layout.h - node.style.border_width[0] -
                               node.style.border_width[2] - node.style.padding[0] -
                               node.style.padding[2];
    float origin_y = inner_top;
    if (node.style.display == WY_DISPLAY_ROW && inner_height > 0.0f) {
      origin_y += std::max(0.0f, (inner_height - line_height) * 0.5f);
    }
    box.origin.y = origin_y;
  }
  box.width = text_node->layout.w > 0.0f ? text_node->layout.w : node.layout.w;
  box.valid = true;
  return box;
}

// Field content box: selection and IME geometry clip here so they never paint
// over the host border or padding, and scrolled content has one viewport.
inline wy_rect InputContentViewport(const Node& node) {
  const float left = node.style.border_width[3] + node.style.padding[3];
  const float top = node.style.border_width[0] + node.style.padding[0];
  const float right = node.style.border_width[1] + node.style.padding[1];
  const float bottom = node.style.border_width[2] + node.style.padding[2];
  return wy_rect{node.layout.x + left, node.layout.y + top,
                 std::max(0.0f, node.layout.w - left - right),
                 std::max(0.0f, node.layout.h - top - bottom)};
}

// Text content box for Read-only selectable Text. Mirrors the painter's
// padding/border inset so pointer hit-testing, selection and queries agree.
inline wy_rect TextContentViewport(const Node& node) {
  const float left = node.style.border_width[3] + node.style.padding[3];
  const float top = node.style.border_width[0] + node.style.padding[0];
  const float right = node.style.border_width[1] + node.style.padding[1];
  const float bottom = node.style.border_width[2] + node.style.padding[2];
  return wy_rect{node.layout.x + left, node.layout.y + top,
                 std::max(0.0f, node.layout.w - left - right),
                 std::max(0.0f, node.layout.h - top - bottom)};
}

inline float InputLineHeight(const wy_text_style& style) {
  return style.line_height > 0.0f ? style.line_height : style.size * 1.2f;
}

// Caret bar geometry inside one text line. The painted glyphs sit on a baseline
// `size` below the line top, so the bar is a glyph-height bar aligned to that
// baseline instead of the full (possibly very tall) line box.
inline float InputCaretTopOffset(const wy_text_style& style) {
  return std::min(InputLineHeight(style) * 0.5f, style.size * 0.2f);
}

inline float InputCaretBarHeight(const wy_text_style& style) {
  return std::min(InputLineHeight(style), style.size * 1.2f);
}

// Display string for a text input: typed text plus the live IME composition
// inserted at the caret, or the placeholder when nothing is typed. Secure input
// is masked by the caller after this step.
inline std::string ComposeInputDisplayText(const ComponentData& data) {
  std::string shown;
  try {
    shown = data.text;
    if (!data.composition_text.empty()) {
      size_t offset = static_cast<size_t>(
          std::clamp<int32_t>(data.caret, 0, static_cast<int32_t>(shown.size())));
      while (offset > 0 && offset < shown.size() &&
             (static_cast<unsigned char>(shown[offset]) & 0xC0u) == 0x80u) {
        --offset;
      }
      shown.insert(offset, data.composition_text);
    }
    if (shown.empty()) {
      shown = data.placeholder;
    }
  } catch (...) {
    shown.clear();
  }
  return shown;
}

// Applies the internal horizontal/vertical scroll of a text editor. The text
// child is translated as a post-layout paint offset; `reveal_caret` scrolls the
// minimum amount needed to keep the caret inside the field viewport. Defined in
// component_runtime.cpp.
void SyncTextEditorScroll(wy_context* ctx, wy_node id, ComponentData& data, bool reveal_caret);

// Recomputes the reported caret rectangle and IME candidate area from the live
// text layout without touching the scroll offset. Used by both the normal
// refresh path and wheel scrolling.
inline void MeasureInputCaretMetrics(wy_context* ctx, Node& node, ComponentData& data) {
  if (data.extension_ops != nullptr && data.extension_ops->measure_ime != nullptr) {
    data.extension_ops->measure_ime(ctx, node.id, data);
    return;
  }
  const InputTextBox box = ResolveInputTextBox(ctx, node, data);
  if (!box.valid) {
    return;
  }
  data.ime_font_size =
      std::isfinite(box.style.size) && box.style.size > 0.0f ? box.style.size : 0.0f;
  wy_text_caret caret = {};
  caret.struct_size = sizeof(caret);
  if (wy_text_caret_at(ctx, data.text.data(), static_cast<uint32_t>(data.text.size()), &box.style,
                       box.width, box.style.wrap, data.caret, &caret) != WY_OK) {
    return;
  }
  const float height = InputCaretBarHeight(box.style);
  const float top = InputCaretTopOffset(box.style);
  // Local metrics live in retained layout coordinates; map them through the
  // same ancestor/text transforms used for painting so a client ScrollView or
  // any transformed subtree reports scene-space caret and IME geometry.
  const wy_rect local_caret{box.origin.x + caret.x, box.origin.y + caret.y + top, 1.0f, height};
  // The IME candidate window must stay anchored to the visible field. With
  // horizontal scrolling the text origin can sit left of the content box, so
  // clamp the reported line area to the inner viewport.
  const float inner_left = node.layout.x + node.style.border_width[3] + node.style.padding[3];
  const float inner_right =
      node.layout.x + node.layout.w - node.style.border_width[1] - node.style.padding[1];
  const float area_width = std::max(0.0f, std::min(box.width, inner_right - inner_left));
  const float area_x =
      std::clamp(box.origin.x, inner_left, std::max(inner_left, inner_right - area_width));
  wy_rect local_ime{area_x, box.origin.y + caret.y, area_width, height};
  if (data.type_id == WY_TYPE_INPUT && !data.multiline) {
    // Single-line fields report the whole host height so native composition
    // centers inside the field and the candidate window opens below its bottom
    // edge instead of covering the input.
    local_ime.y = node.layout.y;
    local_ime.h = node.layout.h;
  }
  const Affine2D transform =
      box.text_node != nullptr ? AccumulatedSceneTransform(ctx, *box.text_node) : AffineIdentity();
  data.caret_rect = TransformSceneRect(transform, local_caret);
  data.ime_area = TransformSceneRect(transform, local_ime);
}

// Refreshes the computed caret rectangle and IME candidate area from the live
// text layout without publishing the result. The scroll is updated first when
// layout is current so the metrics follow the painted text origin.
inline void UpdateInputCaretMetrics(wy_context* ctx, Node& node, ComponentData& data) {
  if (ctx != nullptr && ctx->layout_valid) {
    const bool reveal = data.text_reveal_caret;
    SyncTextEditorScroll(ctx, node.id, data, reveal);
    if (reveal) {
      data.text_reveal_caret = false;
    }
  }
  MeasureInputCaretMetrics(ctx, node, data);
}

// Publishes a focused component input's IME area/caret into the context and
// platform adapter. No-op for non-focused or non-component nodes. Defined in
// events.cpp so the automatic path shares the public IME state machine.
void PublishComponentImeMetrics(wy_context* ctx, wy_node id, const ComponentData& data);

// Recomputes the reported caret rectangle and IME candidate area from the live
// text layout. Called after caret/selection edits and when a text input is
// focused so platform IME windows and caret queries agree with painting.
inline void RefreshInputCaretMetrics(wy_context* ctx, Node& node, ComponentData& data) {
  UpdateInputCaretMetrics(ctx, node, data);
  data.caret_blink_visible = true;
  data.caret_blink_elapsed = 0.0;
  PublishComponentImeMetrics(ctx, node.id, data);
}
void FocusNode(wy_context* ctx, wy_node id);
void FocusNodeFromPointer(wy_context* ctx, wy_node id);
void SetError(wy_context* ctx, wy_status status, std::string_view message) noexcept;
void SetStructuredError(wy_context* ctx, wy_status status, std::string_view message, int32_t domain,
                        int32_t code, int32_t severity, std::string_view operation) noexcept;
wy_node CreateNode(wy_context* ctx, wy_node parent, wy_node_kind kind, const wy_style* style);
void DestroyNode(wy_context* ctx, wy_node id);
// Invalidates component subscriptions whose target is in the subtree being
// destroyed through the legacy node API as well as the component API.
void InvalidateComponentSubtree(wy_context* ctx, wy_node id);
// Advances every playing 2D component animation by `dt` seconds. Called by
// wy_context_frame/wy_window_frame before commit; owner-thread only.
void AdvanceAnimations(wy_context* ctx, double dt);

// Advances active component style-state transitions by `dt` seconds. Called
// by wy_context_frame/wy_window_frame before commit; owner-thread only.
void AdvanceStyleTransitions(wy_context* ctx, double dt);
bool IsDescendant(const wy_context* ctx, wy_node ancestor, wy_node node);
std::string DumpTree(const wy_context* ctx);

struct TreeDumpOptions {
  uint32_t flags = 0;
  wy_node node = 0;
  std::string debug_name;
  std::string debug_name_prefix;
  uint32_t kind_mask = 0;
  uint32_t indent = 2;
};

std::string DumpTree(const wy_context* ctx, const TreeDumpOptions& options);
std::string DumpDisplayList(wy_context* ctx);
std::string DumpEvents(const wy_context* ctx);
std::string DumpA11y(const wy_context* ctx);

// Allocates a public wy_buffer for a diagnostic document. Shared by the core
// and application-runtime diagnostics tiers; caller owns the returned buffer.
wy_status MakeDiagnosticBuffer(std::string&& text, wy_buffer** out);

// Refreshes the cached system theme from the selected adapter. Returns true
// when the platform route was available and the snapshot was written.
bool RefreshSystemTheme(wy_context* ctx);
// Creates (or returns) the provider-backed default font resource.
wy_font EnsureContextDefaultFont(wy_context* ctx);
// Resolves an explicit font handle, or the context's provider-backed default
// when handle is 0. Never returns null; falls back to the embedded face.
const Font* ResolveContextFont(wy_context* ctx, wy_font handle);
// Resolves the effective handle for a text style on the owner thread. An
// explicit style.font handle is authoritative; otherwise family/weight/slant
// metadata selects the closest loaded or provider-discovered face. A missing
// family or unset metadata resolves to 0 (the context default face).
wy_font ResolveTextStyleFontHandle(wy_context* ctx, const wy_text_style& style);
const Font* ResolveTextStyleFont(wy_context* ctx, const wy_text_style& style);
void InvalidateContextFontSelection(wy_context* ctx);

// Opt-in live JSON-lines inspector. Initialization is best-effort and controlled
// by WENYI_INSPECTOR_PIPE; Tick must run on the UI thread.
void InspectorInitialize(wy_context* ctx);
void InspectorTick(wy_context* ctx);
void InspectorShutdown(wy_context* ctx);

// Creates a window-scoped scene view over the application runtime. The caller
// owns the returned context and must destroy it with DestroyWindowScene after
// detaching its window. `app` must be the public application context.
wy_context* CreateWindowScene(wy_context* app, int32_t logical_width, int32_t logical_height,
                              int32_t pixel_width, int32_t pixel_height, float device_scale);
// Destroys a window scene and its retained node subtree. The application
// runtime, shared resources and other windows are untouched.
void DestroyWindowScene(wy_context* scene);

// Creates a public presentation surface bound to a platform-native surface.
// `platform_window` is the adapter's window handle used for IME/events; it may
// differ from the backend native surface handle. The caller owns the returned
// surface and must destroy it before the context.
wy_status CreateSurfaceForWindow(wy_context* ctx, void* native_window, void* native_display,
                                 void* platform_window, int32_t width, int32_t height,
                                 int32_t present_mode, wy_surface** out);
// Resolves the effective present mode: an explicit request wins, otherwise the
// context default applies. A GPU DEFAULT request resolves to VSYNC; the
// platform software path keeps DEFAULT so the adapter can use its own policy.
int32_t ResolvePresentMode(const wy_context* ctx, int32_t requested, bool gpu);
uint32_t ResolveMaxFramesInFlight(const wy_context* ctx);
// VSYNC/DEFAULT present is display-paced, so the effective queue is one frame;
// MAILBOX/IMMEDIATE use the configured bound for throughput.
uint32_t ResolveEffectiveFramesInFlight(const wy_context* ctx, int32_t present_mode);
// Updates presentation size after a framework-window resize/DPI change without
// reinterpreting the logical scene size.
void ResizeSurfaceSize(wy_surface* surface, int32_t width, int32_t height);
// Records bounded frame/present timing samples from committed frames and
// successful presents. Diagnostics read the rings without mutating them.
void RecordFrameHistory(wy_context* ctx, uint32_t frame_us);
void RecordPresentHistory(wy_context* ctx, uint32_t present_us);
// Destroys the framework-owned window of a context, if any. Used by the context
// destructor so an app that forgets wy_window_destroy does not leak a window.
void DestroyContextWindow(wy_context* ctx);

// Builds the deterministic accessibility projection used by native bridges.
// Must be called on the UI thread. `origin_x`/`origin_y` is the screen-space
// origin of the content surface in physical pixels; layout is scaled by the
// context display scale. Nodes excluded from the accessibility tree (hidden,
// invisible, display:none) and their subtrees are omitted.
std::shared_ptr<const A11ySnapshot> BuildA11ySnapshot(const wy_context* ctx, float origin_x,
                                                      float origin_y);

// Opt-in native accessibility bridge lifecycle. Attach returns false when the
// selected platform has no native bridge; detach is idempotent. Sync rebuilds
// the platform snapshot; notify functions also sync before raising focus or
// structure events. All functions are UI-thread only.
bool A11yAttach(wy_context* ctx, void* native_window);
void A11yDetach(wy_context* ctx);
void A11ySync(wy_context* ctx);
void A11yNotifyFocus(wy_context* ctx, wy_node node);
void A11yNotifyStructure(wy_context* ctx, wy_node node);
// Read-only context values needed by native bridges. wy_context is opaque
// outside core; these accessors keep platform code from including core state.
float A11yContextContentOffsetX(const wy_context* ctx);
float A11yContextContentOffsetY(const wy_context* ctx);
wy_node A11yContextFocused(const wy_context* ctx);

wy_node A11ySnapshotRoot(const A11ySnapshot& snapshot);
size_t A11ySnapshotSize(const A11ySnapshot& snapshot);
const A11ySnapshotNode* A11ySnapshotAt(const A11ySnapshot& snapshot, size_t index);
const A11ySnapshotNode* FindA11ySnapshotNode(const A11ySnapshot& snapshot, wy_node node);

wy_node A11yNodeHandle(const A11ySnapshotNode& node);
wy_node A11yNodeParent(const A11ySnapshotNode& node);
wy_node_kind A11yNodeKind(const A11ySnapshotNode& node);
int32_t A11yNodeRole(const A11ySnapshotNode& node);
uint32_t A11yNodeFlags(const A11ySnapshotNode& node);
std::string_view A11yNodeName(const A11ySnapshotNode& node);
std::string_view A11yNodeDescription(const A11ySnapshotNode& node);
wy_rect A11yNodeBounds(const A11ySnapshotNode& node);
float A11yNodeValue(const A11ySnapshotNode& node);
float A11yNodeMinimum(const A11ySnapshotNode& node);
float A11yNodeMaximum(const A11ySnapshotNode& node);
bool A11yNodeEnabled(const A11ySnapshotNode& node);
bool A11yNodeFocused(const A11ySnapshotNode& node);
bool A11yNodeFocusable(const A11ySnapshotNode& node);
bool A11yNodeVisible(const A11ySnapshotNode& node);
size_t A11yNodeChildCount(const A11ySnapshotNode& node);
const A11ySnapshotNode* A11yNodeChild(const A11ySnapshot& snapshot, const A11ySnapshotNode& node,
                                      size_t index);

// C ABI helpers shared by the thin entry points.
bool ValidStruct(const void* data, size_t size);
bool Finite(float value);
// Historical public wy_style ABI sizes: 268 (through shadow_blur), 284
// (border_colors), 300 (ambient shadow) and 320 (transitions). Public inputs
// accept any struct_size >= the legacy 268-byte layout and normalize into the
// current internal layout; outputs write only min(caller_size, library_size).
inline constexpr uint32_t kWyStyleLegacySize = 268;
inline constexpr uint32_t kWyStyleBorderColorsSize = 284;
inline constexpr uint32_t kWyStyleAmbientShadowSize = 300;
bool CopyPublicStyle(const wy_style& input, wy_style* out);
bool CopyPublicStyleFromBuffer(const void* data, uint32_t available_bytes, wy_style* out);
bool WritePublicStyle(const wy_style& style, wy_style* out);
bool ValidateStyle(const wy_style& style);
bool ValidateTextStyle(const wy_text_style& style);
bool ValidateCamera(const wy_camera& camera);
bool ValidateTransform(const float transform[16]);

}  // namespace wenyi
