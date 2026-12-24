// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/component_registry_data.h"
#include "core/internal.h"
#include "wenyi/wenyi_components.h"

namespace wenyi {

// Shared plain default scrollbar style for native internal scrollbars and the
// standalone Scrollbar component. Track chrome is transparent; the thumb is a
// neutral pill spanning the full thickness.
inline constexpr float kScrollbarDefaultThickness = 4.0f;
inline constexpr float kScrollbarMinThumbExtent = 24.0f;
inline constexpr wy_color kScrollbarTrackColor = {0, 0, 0, 0};
inline constexpr wy_color kScrollbarThumbColor = {0x9E, 0x9E, 0x9E, 0xFF};

// Scrollbar thickness falls back to the default when no positive explicit
// WY_PROP_THICKNESS override is present.
inline double EffectiveScrollbarThickness(const ComponentData& data) {
  return data.thickness > 0.0 ? data.thickness : static_cast<double>(kScrollbarDefaultThickness);
}

struct ComponentSubscription {
  uint64_t id = 0;
  wy_component target = 0;
  uint64_t class_mask = 0;
  uint32_t event_id = 0;
  wy_component_event_fn fn = nullptr;
  void* user = nullptr;
  bool active = false;
};

struct ComponentOverlayLayer {
  wy_node id = 0;
  uint32_t type_id = 0;
  uint64_t order = 0;
  int64_t z_index = 0;
  bool scroll_locked = false;
};

struct ComponentAnimationKey {
  uint32_t prop = 0;
  uint32_t easing = 0;
  double time = 0.0; /* 0..1 normalized timeline position */
  wy_value value = {};
};

struct ComponentAnimation {
  uint64_t id = 0;
  wy_node target = 0;
  std::vector<ComponentAnimationKey> keys;
  uint32_t duration_ms = 0;
  uint32_t delay_ms = 0;
  uint32_t iteration_count = 1; /* 0 = infinite */
  uint32_t direction = 0;
  uint32_t fill_mode = 0;
  uint32_t state = 0; /* WY_ANIMATION_STATE_* */
  double elapsed_ms = 0.0;
  uint32_t iteration = 0;
  uint32_t current_time_ms = 0;
  bool active = false;
};

// Application-owned generic component state. It lives next to the shared node
// store so every window scene on one context uses the same subscription and
// owner-thread domain.
struct ComponentRuntime {
  std::vector<ComponentSubscription> subscriptions;
  std::vector<ComponentAnimation> animations;
  /* Nodes with an active style-state transition; pruned on completion or
   * subtree destruction. */
  std::vector<wy_node> style_transitions;
  /* Last rect reported to WY_EVENT_LAYOUT_CHANGED subscribers. Baseline entries
   * are recorded at subscription time so unchanged geometry stays silent. */
  std::vector<std::pair<wy_node, wy_rect>> layout_reported;
  uint64_t next_subscription = 1;
  uint64_t next_animation = 1;
  uint64_t next_stable_id = 1;
  // Latched once any node owns ComponentData. When false, the post-layout
  // component sync passes can skip walking the scene entirely.
  bool has_components = false;
  uint32_t dispatch_depth = 0;
  wy_node dispatching_target = 0;
  // Per-context, per-dispatch-depth event target snapshots. Stored in the
  // runtime rather than thread-local so nested dispatch on another context
  // cannot overwrite an active outer snapshot.
  std::vector<std::vector<uint64_t>> event_snapshot_levels;
  /* Nodes currently in ENTERING/EXITING with a positive duration. */
  std::vector<wy_node> presence_active;
  std::vector<wy_node> presence_scratch;
  /* Guards shared motion scratch vectors (presence/timed-2D) against nested
   * wy_context_frame calls across contexts sharing this app runtime. */
  uint32_t motion_frame_depth = 0;
  /* Tooltip/Notification components with time-based TICK work; avoids a
   * full-tree scan on idle frames and is pruned on subtree destruction. */
  std::vector<wy_node> timed_2d_nodes;
  std::vector<wy_node> timed_2d_scratch;
  bool has_view3d_motion_candidates = false;
  bool has_media_view_motion_candidates = false;
  /* Set once any node stores nonzero a11y relations; avoids tree scans for
   * cleanup when the feature is unused. */
  bool has_a11y_relations = false;
  /* Pointer interaction state owned by the core input path. */
  wy_node pressed_component = 0;
  wy_node pressed_node = 0;
  wy_node drag_component = 0;
  /* Text input that owns the current pointer caret drag and its anchor offset.
   * Kept separately from `pressed_component` because the press may land on the
   * internal text child while the component is the host input. */
  wy_node text_component = 0;
  int32_t text_anchor = -1;
  int32_t pressed_pointer_id = -1;
  float press_x = 0.0f;
  float press_y = 0.0f;
  /* Core-owned internal scrollbar pointer capture. Kept separate from the
   * pressed activation state so scrollbar clicks never activate list rows or
   * move a text caret. */
  wy_node scrollbar_component = 0;
  int32_t scrollbar_pointer_id = -1;
  bool scrollbar_drag_thumb = false;
  // Press-time thumb grab offset along the active axis (x when horizontal).
  float scrollbar_grab_axis = 0.0f;
  /* Core-owned touch/pointer drag scrolling for native ScrollArea/List
   * content. Press details live separately from button activation so a drag
   * can cancel the click and a stationary press still activates normally. */
  wy_node scroll_component = 0;
  int32_t scroll_pointer_id = -1;
  bool scroll_active = false;
  bool scroll_horizontal = false;
  float scroll_press_x = 0.0f;
  float scroll_press_y = 0.0f;
  double scroll_start_offset = 0.0;
  // Pointer-drag velocity sampling and post-release touch fling. Only one
  // scrollable flings at a time; a new press or wheel cancels it.
  double scroll_velocity = 0.0;
  double scroll_press_time = 0.0;
  double scroll_last_time = 0.0;
  wy_node scroll_fling_component = 0;
  double scroll_fling_velocity = 0.0;
  /* Scene-level overlay layer stack in open order. Entries are ordered by
   * (effective z, open order) when determining topmost routing; the stack also
   * owns the reference-counted background scroll lock. */
  std::vector<ComponentOverlayLayer> overlay_layers;
  uint64_t next_overlay_order = 1;
  uint32_t overlay_scroll_lock_depth = 0;
  uint32_t overlay_placement_generation = 0;
  bool overlay_relayout_requested = false;
  bool overlay_relayout_frozen = false;
  bool overlay_pointer_consumed = false;
  int32_t overlay_consumed_pointer_id = -1;
  /* Core-owned Range pointer drag state. Kept separate from the pressed
   * activation state so a press on the value-text child or a sibling child
   * outside the internal track never starts slider tracking. */
  wy_node range_component = 0;
  int32_t range_pointer_id = -1;
  float range_grab_x = 0.0f;
  /* Pointer capture owned by a component extension (Term selection drag or
   * mouse reporting). Kept separate from the core widget press state. */
  wy_node extension_pointer_component = 0;
  int32_t extension_pointer_id = -1;
  /* Set only while the core routes an input activation through the public
   * invoke path, so the resulting WY_EVENT_ACTIVATED reports the real source. */
  uint32_t activation_source = 0;
  /* Currently open ContextMenu component and the pointer press tracking an
   * item inside it. Only one menu is open at a time across a shared runtime. */
  wy_node context_menu = 0;
  int32_t context_menu_pressed_item = -1;
  int32_t context_menu_pointer_id = -1;
};

// True for the live public component type IDs (the original 25 plus View3D
// type 26, Term type 27, ContextMenu type 28, MediaView type 29 and Popup type
// 30; unknown IDs are rejected).
inline bool IsLiveComponentType(uint32_t type) {
  return (type >= 1 && type <= 25) || type == WY_TYPE_VIEW3D || type == WY_TYPE_TERM ||
         type == WY_TYPE_CONTEXT_MENU || type == WY_TYPE_MEDIA_VIEW || type == WY_TYPE_POPUP;
}

ComponentRuntime& Runtime(wy_context* ctx);
const ComponentRuntime& Runtime(const wy_context* ctx);

bool IsOwnerThread(const wy_context* ctx);
wy_status RequireOwnerThread(wy_context* ctx, std::string_view operation);

ComponentData* EnsureComponentData(wy_context* ctx, wy_node id);
ComponentData* DataFor(wy_context* ctx, wy_node id);
const ComponentData* DataFor(const wy_context* ctx, wy_node id);
uint32_t TypeFor(const wy_context* ctx, wy_node id);

// True when `node` is `root` or one of its descendants in the current tree.
// Allocation-free membership used by pre-removal subtree cleanup.
bool IsNodeInSubtree(wy_context* ctx, wy_node node, wy_node root);

void InvalidateSubtreeSubscriptions(wy_context* ctx, wy_node root);
void InvalidateSubtreeAnimations(wy_context* ctx, wy_node root);

// Looks up the registry event class for an event ID. Returns false when the ID
// is not in the current catalog.
bool EventClassFor(uint32_t event_id, uint32_t* out_class);
const char* EventNameFor(uint32_t event_id);

// Dispatches one target-phase event synchronously on the owner thread. The
// payload/text/string pointers are callback-scoped; subscriptions added during
// dispatch start with the next event. Returns true when a subscriber stopped
// propagation (used as veto for dismiss requests).
bool DispatchComponentEvent(wy_context* ctx, wy_node target, uint32_t event_id,
                            const wy_value* payload, const std::string* text,
                            const std::vector<std::string>* strings, int32_t index,
                            uint64_t modifiers, uint32_t flags = 0);
// Reserves the per-context dispatch snapshot capacity needed for the current
// subscription list so composite transactions can fail before mutating state.
wy_status PrepareComponentEventDispatch(wy_context* ctx);

// Maps a raw wy_event_type index (WY_EVENT_POINTER_DOWN, ...) to the matching
// component contract event ID (WY_COMPONENT_EVENT_POINTER_DOWN, ...). Returns
// false for raw event kinds that have no component contract event.
bool ComponentEventIdForRaw(int32_t raw_type, uint32_t* out_id);

// Delivers one raw input record to component subscriptions on current_target.
// Event IDs come from the component registry, so subscription filtering and
// registry metadata stay one source of truth. cpp_runtime owns capture/target/
// bubble ordering; this function performs one phase for one node.
bool DispatchComponentRawEvent(wy_context* ctx, wy_node target, wy_node current_target,
                               uint32_t phase, const wy_event& event);

// Recomputes the hover chain after a pointer transition and dispatches
// WY_EVENT_HOVER_CHANGED for every component whose state changed.
void UpdateComponentHoverChain(wy_context* ctx, wy_node target, bool hovered);

// Applies pointer/key/wheel/IME state to the generic component runtime. Called
// once by the raw event dispatcher for the event target.
void UpdateComponentInteractionState(wy_context* ctx, const DebugEvent& event, bool stopped);

// Routes pointer-down focus to the nearest focusable ancestor with pointer
// modality, or clears focus when the target is non-focusable scene content.
void FocusPointerTarget(wy_context* ctx, wy_node target);

// Recomputes the focused text input's caret rectangle and IME candidate area
// after layout, so caret queries/painting and the platform IME window agree.
void SyncInputCaretMetrics(wy_context* ctx);

// Applies the ScrollArea content transform after layout and clamps the offset
// to the real content extent. Called by commit/capture after LayoutTree.
void SyncScrollViewports(wy_context* ctx);

// Applies one ScrollArea's content transform/dimensions after an immediate
// offset change without walking the whole retained tree.
void SyncScrollViewportComponent(wy_context* ctx, wy_node component);

// Applies core-owned default placement after final layout and scroll shifts:
// open Tooltips follow their anchor inside the viewport; open Notifications
// stack in the viewport's top-right toast area. Explicit edge insets or
// non-identity transforms keep caller placement, and anchor-less tooltips are
// untouched. Called at the end of layout and after immediate scroll shifts.
void SyncOverlayPlacements(wy_context* ctx);

// Topmost open generic Popup (type 30), or 0. Trapping returns the topmost
// open Popup whose focus_trap or modal policy is active.
wy_node TopOpenPopup(wy_context* ctx);
wy_node TopTrappingPopup(wy_context* ctx);

// Generic overlay layer mechanism. These helpers are the single owner of the
// scene layer stack, open/z ordering, dismissal policy, focus trap/restore,
// modal inert barriers and reference-counted scroll locking.
enum OverlayCloseEvent : uint32_t {
  kOverlayCloseEventNone = 0,
  kOverlayCloseEventDismissed = 1,
  kOverlayCloseEventCanceled = 2
};
void OpenOverlayComponent(wy_context* ctx, wy_node id, uint32_t type_id);
bool OverlayRequestClose(wy_context* ctx, wy_node id, uint32_t reason, OverlayCloseEvent event,
                         bool allow_veto, bool restore_focus);
bool OverlayLayerOpened(wy_context* ctx, wy_node id, uint32_t type_id);
void OverlayLayerClosed(wy_context* ctx, wy_node id);
void SyncOverlayLayerState(wy_context* ctx, wy_node id);
// Handles open layers inside a subtree about to be destroyed or anchored to a
// destroyed node. Called before the node store removes the subtree.
void OverlayHandleSubtreeDestroyed(wy_context* ctx, wy_node root);
/* Trigger attachment lifecycle shared by Popup/Modal/Notification. */
void SyncTriggerA11y(wy_context* ctx, wy_node overlay, wy_node trigger);
wy_status SetOverlayTrigger(wy_context* ctx, wy_node overlay, wy_node trigger);
void ClearOverlayTrigger(wy_context* ctx, wy_node overlay, bool emit_event);
void ToggleTriggeredOverlay(wy_context* ctx, wy_node trigger);
bool OverlayTriggerActivationAllowed(wy_context* ctx, wy_node target);
wy_node TopInteractiveOverlayLayer(wy_context* ctx);
wy_node TopTrappingOverlayLayer(wy_context* ctx);
wy_node TopScrollLockOverlayLayer(wy_context* ctx);
bool OverlayLayerIsTrapping(const wy_context* ctx, wy_node id);
void OverlayEnsureTrapFocus(wy_context* ctx, wy_node id);
bool OverlayLayerIsModal(const wy_context* ctx, wy_node id);
uint32_t OverlayScrollLockDepth(const wy_context* ctx);
bool OverlayComponentIsInert(const wy_context* ctx, wy_node id);
void OverlayNotifyFocusChanged(wy_context* ctx, wy_node focus);
wy_node OverlayFilterHoverTarget(wy_context* ctx, wy_node hit);
bool OverlayConsumePointerEvent(wy_context* ctx, DebugEvent& event);
bool OverlayBlocksTarget(wy_context* ctx, wy_node target);
bool OverlayLayerInfo(wy_context* ctx, wy_node id, wy_overlay_layer* out);
bool OverlayPlacementForPopup(wy_context* ctx, wy_node id, wy_overlay_placement* out);

// FocusScope composite/roving-focus/selection mechanism.
wy_status CompositeSetItemSelectedProperty(wy_context* ctx, wy_node item, bool selected);
wy_status CompositeSetProperty(wy_context* ctx, wy_node scope, uint32_t prop,
                               const wy_value& value);
wy_status CompositeSetItemKeyProperty(wy_context* ctx, wy_node item, const wy_value& value);
int64_t CompositeActiveIndex(wy_context* ctx, wy_node scope);
int64_t CompositeFocusIndex(wy_context* ctx, wy_node scope);
wy_status CompositeActiveIndexChecked(wy_context* ctx, wy_node scope, int64_t* out);
wy_status CompositeFocusIndexChecked(wy_context* ctx, wy_node scope, int64_t* out);
wy_status CompositeFillState(wy_context* ctx, wy_node scope, wy_composite_state* out);
wy_status CompositeFillItem(wy_context* ctx, wy_node scope, int64_t index, wy_composite_item* out);
wy_status CompositeInvokeAction(wy_context* ctx, wy_node scope, uint32_t action,
                                const wy_value* args, uint32_t argc);
wy_status CompositePrepareCandidateChange(wy_context* ctx, wy_node scope);
wy_status CompositeReconcileCandidates(wy_context* ctx, wy_node scope);
wy_status CompositePrepareItemCandidateChange(wy_context* ctx, wy_node item);
wy_status CompositeReconcileItemCandidates(wy_context* ctx, wy_node item);
void CompositeHandleFocusChanged(wy_context* ctx, wy_node focus);
bool CompositeHandleKeyEvent(wy_context* ctx, const DebugEvent& event, wy_node focused);
void CompositeHandleSubtreeDestroyed(wy_context* ctx, wy_node root);
void CompositeDispatchPendingEvents(wy_context* ctx);

// Generic component presence lifecycle (hidden/entering/visible/exiting).
uint32_t PresencePhaseFor(const wy_context* ctx, wy_node id, const ComponentData* data);
bool PresenceStableVisibilityChanges(const ComponentData& data, bool visible);
wy_status PresencePrepareStableVisibility(wy_context* ctx, const ComponentData& data, bool visible);
void PresenceApplyStableVisibility(ComponentData& data, bool visible);
void PresenceDispatchStableVisibility(wy_context* ctx, wy_node id, uint64_t generation,
                                      uint32_t phase);
wy_status PresenceInvokeAction(wy_context* ctx, wy_node id, ComponentData& data, uint32_t action);
void PresenceFillState(wy_context* ctx, wy_node id, const ComponentData* data,
                       wy_presence_state* out);
wy_status AdvancePresence(wy_context* ctx, double dt);
void PresenceHandleSubtreeDestroyed(wy_context* ctx, wy_node root);
void PresenceResetState(wy_context* ctx, wy_node id, ComponentData& data);
bool PresenceNodeInteractive(const wy_context* ctx, wy_node id);
bool PresenceHasActiveMotion(const wy_context* ctx);

// Generic a11y relations, validation state, and auto-sync helpers.
wy_status SetA11yRelationProperty(wy_context* ctx, wy_node id, uint32_t prop, const wy_value& value,
                                  std::string_view operation);
wy_status SetInvalidProperty(wy_context* ctx, wy_node id, ComponentData& data,
                             const wy_value& value, std::string_view operation);
wy_status SetRequiredProperty(wy_context* ctx, wy_node id, ComponentData& data,
                              const wy_value& value, std::string_view operation);
void FillA11yRelations(const wy_context* ctx, wy_node id, const ComponentData* data,
                       wy_a11y_relations* out);
void A11yHandleSubtreeDestroyed(wy_context* ctx, wy_node root);
void A11yHandleReparent(wy_context* ctx, wy_node moved);
void SyncCompositeActiveDescendantHandle(wy_context* ctx, wy_node scope, wy_node active);
void SyncOverlayModalA11y(wy_context* ctx, wy_node id, const ComponentData& data);

// Materializes the rows of every List for the viewport produced by the last
// layout pass. Returns true when a list changed its retained row nodes and the
// caller must run LayoutTree once more before painting. This is what makes a
// freshly created, correctly sized List show its full visible range on the
// first committed frame instead of only the first row.
bool SyncListMaterializations(wy_context* ctx);

// Applies the retained internal scroll of every Input/TextArea text child after
// layout so long content and its caret stay clipped to the field viewport.
void SyncTextEditorViewports(wy_context* ctx);

// Emits WY_EVENT_LAYOUT_CHANGED once for each subscribed node whose committed
// layout rect differs from the last reported rect. Call after layout and all
// post-layout shifts settle.
void SyncComponentLayoutEvents(wy_context* ctx);

// Re-applies List row state styles (normal/hover/pressed/selected/disabled/
// focus) after pointer, focus, selection or scroll state changes.
void RefreshListRowStyles(wy_context* ctx, wy_node list);
bool ListItemIsDisabled(wy_context* ctx, wy_node list, int64_t index);

// Creates the hidden internal vertical scrollbar paint nodes for the native
// scrollable component types (multiline TextArea, List, ScrollArea).
bool CreateInternalScrollbar(wy_context* ctx, wy_node host, ComponentData& data);

// Keeps the internal scrollbar nodes after user/content children so they paint
// and hit-test above the scrolled content.
void BringScrollbarNodesToFront(wy_context* ctx, wy_node host, ComponentData& data);

// Synchronizes every native scrollable component's internal scrollbar thumb
// size, offset, and visibility with the retained layout and scroll offsets.
void SyncScrollIndicators(wy_context* ctx);

// Updates one native scrollable component's internal scrollbar after an
// immediate offset/drag change.
void SyncScrollIndicatorComponent(wy_context* ctx, wy_node component);

// Reasons a context/window needs another frame. Reasons are independent so
// diagnostics can expose them and the idle frame fast path can skip all motion
// work when every bit is false.
struct MotionFrameReasons {
  bool dirty = false;
  bool frame_requested = false;
  bool animations = false;
  bool style_transitions = false;
  bool presence = false;
  bool caret = false;
  bool scroll_fling = false;
  bool extension_motion = false;
  bool other = false;

  bool Motion() const {
    return animations || style_transitions || presence || caret || scroll_fling ||
           extension_motion || other;
  }
  bool NeedsFrame() const { return dirty || frame_requested || Motion(); }
};

MotionFrameReasons ComputeMotionFrameReasons(wy_context* ctx);

// True while a touch fling, focused input caret blink, playing component
// animation, active style transition, presence, timed 2D work or extension
// motion needs frame ticks.
bool HasActiveTimeBasedMotion(wy_context* ctx);

// Routes a wheel event to the nearest native scrollable component under the
// target that can consume it (multiline TextArea, List, ScrollArea). Returns
// true when consumed so outer/ancestor scrolling stays untouched.
bool HandleWheelDefault(wy_context* ctx, wy_node target, const DebugEvent& event);

// Moves a focused List's selection for Up/Down/Home/End/PageUp/PageDown,
// reveals the selected row in the viewport and emits the selection events.
// Returns false when selection is not applicable (empty/disabled List or
// another key) so generic scroll handling remains authoritative.
bool HandleListKeyboardSelection(wy_context* ctx, wy_node list, int32_t key);

// Scrolls a multiline TextArea by a wheel/key delta without moving the caret.
// Returns true when the target belongs to a TextArea that can scroll.
bool ScrollTextAreaBy(wy_context* ctx, wy_node target, double delta);

// Advances the time-based pre-freeze 2D behaviors that have no animation handle
// (Tooltip hover delay, Term cursor/blink). Called by wy_context_frame before
// animations.
void AdvanceTimeBased2D(wy_context* ctx, double dt);

// Re-applies the standalone Scrollbar thumb color/radius after hover or press
// state transitions.
void SyncScrollbarComponent(wy_context* ctx, wy_node component);

// Runs post-layout extension hooks (Term auto-fit/repaint). Called once per
// layout pass before caret/IME and overlay synchronization.
void SyncComponentExtensions(wy_context* ctx);

// Default/reset helpers for slice properties.
void ResetComponentCommon(wy_context* ctx, wy_node id, ComponentData& data);
void ApplyStateStyle(wy_context* ctx, wy_node id, ComponentData& data);
// Re-applies the type's intrinsic layout/visual primitives after a style or
// state-style selection. Declared here so component_abi.cpp and the generic
// runtime share one implementation.
void ApplyIntrinsicStyle(wy_context* ctx, wy_node id, ComponentData& data);

// ContextMenu component helpers. The public popup, the framework-owned default
// text menu and business menus attached through WY_PROP_CONTEXT_MENU share one
// implementation and one accessibility/paint path.
bool IsContextMenuNode(wy_context* ctx, wy_node id);
void RefreshContextMenu(wy_context* ctx, wy_node menu);
void SyncContextMenuStyle(wy_context* ctx, wy_node menu);
void SyncContextMenuSelectionVisuals(wy_context* ctx, wy_node menu);
int32_t ContextMenuItemAtPoint(wy_context* ctx, wy_node menu, float x, float y);
void SetContextMenuSelection(wy_context* ctx, wy_node menu, int32_t index);
bool OpenContextMenuAt(wy_context* ctx, wy_node menu, float x, float y, wy_node return_focus);
void CloseContextMenu(wy_context* ctx, wy_node menu, bool restore_focus, bool dismissed,
                      uint32_t reason = WY_OVERLAY_DISMISS_REASON_PROGRAMMATIC);
bool ActivateContextMenuItem(wy_context* ctx, wy_node menu, uint32_t index);
bool ActivateContextMenuSelection(wy_context* ctx, wy_node menu);
void PlaceContextMenu(wy_context* ctx, Node& node, const ComponentData& data,
                      const wy_rect& viewport);
wy_node FrameworkTextContextMenu(wy_context* ctx, wy_node scene_root);
bool OpenDefaultTextContextMenu(wy_context* ctx, wy_node target, float x, float y);
wy_node ActiveContextMenu(wy_context* ctx);

std::string_view StatusName(wy_status status);
std::string_view DomainName(int32_t domain);

const component_registry::TypeDef* FindType(uint32_t type_id);
const component_registry::PropertyDef* FindProperty(uint32_t prop);
// owner == 0 is the global catalog; otherwise membership is common + extras.
const component_registry::PropertyDef* FindTypeProperty(uint32_t owner, uint32_t prop,
                                                        uint32_t* out_flags);
const component_registry::EventDef* FindEvent(uint32_t event_id);
const component_registry::ActionDef* FindAction(uint32_t action);
const component_registry::QueryDef* FindQuery(uint32_t query);

bool ValidateUtf8(const char* data, uint32_t len);
wy_status CopyInputString(const wy_str& input, std::string* out, std::string_view operation,
                          wy_context* ctx);

}  // namespace wenyi
