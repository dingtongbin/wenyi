# Components

Release version: **0.1.0**.

wenyi provides 30 live built-in component types (the original 25 plus View3D
type 26, Term type 27, the additive `ContextMenu` type 28, MediaView type 29
and the generic `Popup` overlay host type 30). The component runtime is exposed through `wenyi/wenyi_components.h`; the
additive 3D resource lifecycle lives in the separately versioned
`wenyi/wenyi_3d.h` tier and the optional external media-core plugin ABI lives
in the separately versioned `wenyi/wenyi_media_core.h` header. Metadata and
type IDs are available through the public registry/introspection API and
`schemas/component.schema.json`.

## Component types

| ID | Type | Category |
| ---: | --- | --- |
| 1 | Component | Base retained component |
| 2 | Button | Control |
| 3 | IconButton | Control |
| 4 | Checkbox | Form |
| 5 | Radio | Form |
| 6 | Toggle | Form |
| 7 | Range | Form |
| 8 | Input | Text input |
| 9 | TextArea | Multiline text input |
| 10 | ScrollArea | Scrolling |
| 11 | Scrollbar | Scrolling |
| 12 | List | Data display |
| 13 | Text | Text display |
| 14 | ProgressBar | Feedback |
| 15 | Spinner | Feedback |
| 16 | Badge | Display |
| 17 | Divider | Layout/display |
| 18 | Spacer | Layout/display |
| 19 | Tooltip | Overlay |
| 20 | Modal | Overlay |
| 21 | Notification | Overlay |
| 22 | FocusScope | Focus management |
| 23 | Row | Layout |
| 24 | Column | Layout |
| 25 | Container | Layout/composition |
| 26 | View3D | 3D viewport |
| 27 | Term | Terminal |
| 28 | ContextMenu | Overlay |
| 29 | MediaView | Audio/video player |
| 30 | Popup | Generic overlay host |

`View3D` type 26 is live through the generic component runtime and the
additive `wy3d_` resource tier; its behavior and scope are documented below.
`MediaView` type 29 is live through the generic component runtime and an
optional dynamically loaded external media-core plugin ABI (see below).
Remaining reserved 3D metadata IDs in the schema stay additive and unused.

`Popup` type 30 is a generic engine-level anchor-positioned overlay host for
arbitrary child content (Dropdown, Combobox, Menu, Popover, Flyout kits compose
their own content and keyboard semantics on it; it is not a Menu/Dropdown
widget). It opens via `WY_PROP_OPEN` or `WY_ACTION_SHOW`/`OPEN`/`OPEN_AT`/
`CLOSE`/`HIDE`/`DISMISS`/`DISMISS_REASON`. `WY_PROP_ANCHOR` positions it
relative to a target node with `WY_PROP_PLACEMENT` (`WY_POPUP_PLACEMENT_BOTTOM_START`
default, end/top/right/left/center variants), `WY_PROP_OFFSET_X/Y` offsets and
`WY_PROP_COLLISION_PADDING`; when no anchor is set, `WY_PROP_OFFSET_X/Y` (or
`WY_ACTION_OPEN_AT`) place it at a screen point in scene layout coordinates.
Placement flips to the opposite side when the preferred side overflows the
padded viewport, shifts/clamps on both axes, supports `WY_PROP_OVERLAY_RTL`
mirroring, `WY_PROP_MATCH_ANCHOR_WIDTH` and optional `WY_PROP_ARROW_SIZE` arrow
geometry. `WY_QUERY_OVERLAY_PLACEMENT` returns a `wy_overlay_placement` record
with the requested/resolved placement, final rects, arrow rect, flags, cache
generation and viewport/anchor rects; unchanged inputs reuse the cached solve.

Popup, Modal (20), ContextMenu (28), Notification (21) and Tooltip (19)
participate in one scene-level layer stack ordered by effective z
(`WY_PROP_OVERLAY_Z` is available on every overlay type and overrides its type
z-index; ContextMenu defaults above Popup) and open order. Escape and
outside-pointer routing target the topmost interactive layer only; outside
presses that dismiss or hit a modal/trapping layer are consumed through the
matching pointer-up so clicks do not leak to the background. `WY_PROP_MODAL`
(Popup/Modal) marks a trapping modal layer; ContextMenu always handles Escape
and outside-pointer dismissal; Modal and Popup expose `WY_PROP_CLOSE_ON_ESCAPE`
and `WY_PROP_CLOSE_ON_BACKDROP`. Every overlay type exposes
`WY_PROP_CLOSE_ON_FOCUS_LOSS`, `WY_PROP_SCROLL_LOCK`,
`WY_PROP_RETURN_FOCUS_FALLBACK`, `WY_PROP_LAST_DISMISS_REASON` and read-only
`WY_PROP_OVERLAY_INERT` under its contract, plus the shared
`WY_EVENT_DISMISS_REQUESTED`, `WY_ACTION_DISMISS_REASON` and
`WY_QUERY_OVERLAY_LAYER` operations. Closing an ancestor layer closes nested
layers with the ancestor-close reason.

A close request routed through the vetoable path emits
`WY_EVENT_DISMISS_REQUESTED` with an `i64` `WY_OVERLAY_DISMISS_REASON_*`
payload; returning `WY_EVENT_STOP` vetoes it. Allowed closes store
`WY_PROP_LAST_DISMISS_REASON`. `WY_ACTION_DISMISS_REASON` accepts the public
reasons 1..5 (programmatic, escape, outside pointer, trigger toggle, focus loss);
internal lifecycle reasons (ancestor close, destroy, anchor destroyed, trigger
destroyed) are not accepted from the public action. The close event contract remains type-specific:
Popup/ContextMenu dismissals emit `WY_EVENT_DISMISSED` with the reason payload
then `closed`/`hidden`; Modal Escape/outside dismissal preserves the Modal
cancel contract by emitting `canceled` then `closed`/`hidden` (explicit Modal
dismiss/confirm/cancel actions emit their matching events); Notification and
Tooltip emit `dismissed` for explicit/timeout dismiss paths and `hidden` on
close, with `shown` on open. `WY_QUERY_OVERLAY_LAYER` returns a
`wy_overlay_layer` record for every overlay type with open/z/rank, flags,
dismissal policy, scroll-lock depth and effective focus-restore targets;
`WY_PROP_OVERLAY_INERT` reports whether a layer is inert under a higher modal
layer.

Popup, Modal and Notification accept a wrapper-free trigger attachment through
`WY_PROP_TRIGGER` (handle, `0` detaches), `WY_ACTION_ATTACH_TRIGGER` (one handle
argument) and `WY_ACTION_DETACH_TRIGGER`; other component types return
`WY_ERR_UNSUPPORTED`. Attaching an existing component (normally a Button,
IconButton or other focusable component) never reparents or wraps it. One
trigger drives one overlay at a time (last attach wins: reattaching a trigger
detaches it from its previous overlay without closing that overlay);
invalid or stale handles return `WY_ERR_INVALID_HANDLE`, and using the overlay
itself or one of its descendants as trigger returns `WY_ERR_INVALID_ARGUMENT`.
`WY_EVENT_TRIGGER_CHANGED` is dispatched on the overlay with the new trigger
handle in `payload.i64` (`0` when detached or when the trigger is destroyed).
Primary pointer activation, Enter/Space and accessibility activation toggle the
overlay through the normal dismissal request/veto path with
`WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE`; disabled triggers ignore activation.
When `WY_PROP_ANCHOR` is `0`, Popup placement uses the trigger as the effective
anchor (an explicit anchor always wins). An explicit `WY_ACTION_OPEN_AT`
selects scene-point placement that takes precedence over trigger anchor
fallback until `WY_PROP_ANCHOR` or the trigger binding changes. Opening through
a trigger uses it as fallback return focus when no explicit or captured target
exists, without persisting the explicit `WY_PROP_RETURN_FOCUS` property. The trigger's
`WY_A11Y_EXPANDED` flag mirrors overlay open state while its role, name and
description remain untouched. Destroying a trigger detaches it and, when the
overlay is open, requests close with
`WY_OVERLAY_DISMISS_REASON_TRIGGER_DESTROYED` (vetoable; the handle is cleared
even when vetoed). Destroying an overlay clears the trigger binding and
expanded flag.

`WY_PROP_MODAL` blocks background pointer, keyboard, focus and wheel
interaction; `WY_PROP_FOCUS_TRAP` cycles Tab/Shift+Tab within the topmost
trapping layer and focuses its first focusable child on open. Nested focus traps
push/pop through the layer order and restore `WY_PROP_RETURN_FOCUS` (defaulting
to the component focused before open), then `WY_PROP_RETURN_FOCUS_FALLBACK`, and
clear safely if both targets are disabled, hidden or destroyed. Modal Popups and
Modal type 20 acquire a reference-counted background scroll lock when open;
`WY_PROP_SCROLL_LOCK` opts any overlay type into the same lock while internal
scroll areas inside the topmost layer remain scrollable. Anchor or subtree
destruction closes affected overlays and releases their locks. Popup defaults
to the `WY_A11Y_ROLE_GROUP` role and is focusable, and the common
`WY_PROP_A11Y_ROLE`/a11y properties override its role and metadata.

Popup-specific generic placement controls (`WY_PROP_ANCHOR`,
`WY_PROP_PLACEMENT`, `WY_PROP_OFFSET_X/Y`, `WY_PROP_COLLISION_PADDING`,
`WY_PROP_ARROW_SIZE`, `WY_PROP_MATCH_ANCHOR_WIDTH`, `WY_PROP_OVERLAY_RTL` and
`WY_QUERY_OVERLAY_PLACEMENT`) are scoped to the Popup type contract. Modal keeps
its existing `WY_PROP_FOCUS_TRAP`/`WY_PROP_RETURN_FOCUS` properties alongside
the shared layer/dismissal surface; ContextMenu, Notification and Tooltip retain
their existing type-specific controls while sharing the layer, dismissal,
focus-loss, scroll-lock, fallback, reason, veto and layer-query surface above
(Popup also exposes `WY_PROP_FOCUS_TRAP`/`WY_PROP_RETURN_FOCUS`).

## FocusScope composite, roving focus and selection

`FocusScope` (type 22) is the core composite/roving-focus/selection mechanism for
menus, toolbars, tabs, list/grid/tree rows and pickers; it adds no
component-specific widgets. Its configuration properties are
`WY_PROP_COMPOSITE_ORIENTATION` (`0=BOTH`, `1=HORIZONTAL`, `2=VERTICAL`, default
`0`), `WY_PROP_COMPOSITE_LOOP` (default `true`), `WY_PROP_COMPOSITE_SELECTION_MODE`
(`0=NONE`, `1=SINGLE`, `2=MULTIPLE`, `3=RANGE`, default `0`),
`WY_PROP_COMPOSITE_FOLLOW_FOCUS`, `WY_PROP_COMPOSITE_FOLLOW_SELECTION`,
`WY_PROP_COMPOSITE_RTL`, `WY_PROP_COMPOSITE_TYPEAHEAD` (default `true`),
`WY_PROP_COMPOSITE_PAGE_STRIDE` (`>=1`, default `1`) and read/write
`WY_PROP_COMPOSITE_ACTIVE_INDEX` (`-1` none or a live item index). Invalid
values return `WY_ERR_INVALID_ARGUMENT`; `WY_PROP_COMPOSITE_ACTIVE_INDEX` for a
disabled or hidden item returns `WY_ERR_INVALID_STATE`.

Composite candidate items are the registered `focusables` when non-empty or the
focusable descendants otherwise. Disabled, invisible, `display:none`, a11y-hidden
and effectively hidden descendants remain queryable through
`WY_QUERY_COMPOSITE_ITEM` with `WY_COMPOSITE_ITEM_DISABLED`/`HIDDEN` flags, but
navigation, typeahead, active changes and selection skip them. Thus item indices
are stable relative to the candidate order and disabled items cannot be selected
(`WY_ERR_INVALID_STATE`). Every item has an explicit
`WY_PROP_COMPOSITE_ITEM_KEY` (`u64`, `0` falls back to
`ComponentData::stable_id`); active and selected state are stored by key, so a
rebound/recycled item with the same key inherits active/selection state.
Duplicate keys resolve to the first item in focusable order. When an active item
is destroyed and no live item shares its key, active moves to the next enabled
item at the same index or the previous enabled item, otherwise `-1`.

While focus is inside the scope, key-down handling consumes arrows along the
configured orientation (`BOTH` accepts all four; perpendicular arrows fall
through), `Home`/`End`, `PageUp`/`PageDown` and printable typeahead keys.
`RTL` swaps Left/Right for horizontal/`BOTH`; loop rotates and non-loop clamps.
Typeahead matches item text/a11y name/debug name with locale-independent
case-insensitive UTF-8 prefix matching from `active+1` wrapping; repeated
same-character presses cycle matches, and the buffer resets after 500 ms when
event timestamps are positive, on non-printable keys, external active changes
and explicit typeahead actions. Case folding covers Unicode simple mappings for
ASCII, Latin-1 Supplement, paired Latin Extended-A letters, Greek, Cyrillic,
Armenian, Georgian and Fullwidth Latin; other scalar values compare by value
(multi-codepoint expansions such as sharp-s to `ss` are not applied). Editable
text inputs retain standard text handling. Focus entering any item or its
descendant subtree maps to the nearest candidate item and updates active
index/key; moving focus outside keeps the last active item (roving focus).
`WY_PROP_FOCUS_INDEX` remains read-only and reports the live composite active
index, falling back to the focused descendant's index in the legacy focusable
order when no active item is set. `WY_ACTION_COMPOSITE_SET_ACTIVE(index[, focus])`,
`WY_ACTION_COMPOSITE_HOME`/`END`/`PAGE_UP`/`PAGE_DOWN` and
`WY_ACTION_COMPOSITE_TYPEAHEAD(text)` move active (and focus the item unless
`focus=false`), applying `follow_focus` when enabled.

Selection follows the mode: `NONE` returns `WY_ERR_UNSUPPORTED` for select and
select-all while `WY_ACTION_CLEAR_SELECTION` is a no-op; `SINGLE` replaces the
selection; `MULTIPLE` supports `REPLACE`, `TOGGLE`, anchored contiguous
`EXTEND_RANGE` (adds the interval between the current anchor and target) plus
`SELECT_ALL`; `RANGE` keeps an anchored contiguous interval with `EXTEND_RANGE`
and resets on non-extend selection. `WY_ACTION_COMPOSITE_SELECT(index[, mode])`
uses `0=REPLACE`, `1=TOGGLE`, `2=EXTEND_RANGE`. Selection state mirrors on each
selected item's `WY_PROP_SELECTED`, `WY_COMPONENT_STATE_SELECTED` state bit and
`WY_A11Y_SELECTED` accessibility flag (no relation fields yet). Direct
`WY_PROP_SELECTED` writes on a composite candidate route through the owning
FocusScope's selection mode (`NONE` rejects true with `WY_ERR_UNSUPPORTED`;
`SINGLE`, `MULTIPLE` and `RANGE` update keys/anchor/mirrored flags/events and
apply `follow_selection`; setting `false` on an unselected candidate preserves
the live anchor. Standalone items retain plain selected state.
`ADD_FOCUSABLE`/`REMOVE_FOCUSABLE`/`CLEAR_FOCUSABLES` and candidate
`WY_PROP_FOCUSABLE` changes reconcile the candidate universe immediately
(clearing removed selection visuals, anchors and active state with fallback and
events); destroyed registered handles are pruned from `focusables`. Selection
mode transitions clear anchors for `NONE`/`SINGLE`, retain a live anchor in
`MULTIPLE` for anchored range extension, and normalize `RANGE` selection to one
anchored item. `follow_focus` selects as active moves (SINGLE replaces,
MULTIPLE adds and anchors the added item, RANGE uses `anchor=active` and extends
with Shift+navigation; Shift+Home/End/Page also extend in RANGE);
`follow_selection` moves and focuses the selected item for programmatic
select/range updates. `WY_EVENT_COMPOSITE_ACTIVE_CHANGED` (FOCUS
class) carries the new index in `payload.i64` and the previous index in
`event.index`; `WY_EVENT_COMPOSITE_SELECTION_CHANGED` (SELECTION class) carries
the selected count in `payload.i64` and the changed item index or `-1` for
bulk/clear changes. `WY_QUERY_COMPOSITE_STATE` returns a `wy_composite_state`
record and `WY_QUERY_COMPOSITE_ITEM(index)` returns a `wy_composite_item` record
(borrowed for callback lifetime; out of range returns `WY_ERR_NOT_FOUND`, invalid
argument shape returns `WY_ERR_INVALID_ARGUMENT`). Composite actions, properties
and queries on other component types return `WY_ERR_UNSUPPORTED`. Selecting
disabled/hidden items returns `WY_ERR_INVALID_STATE`; item removal cleans
selection, anchor, active fallback and pending events without dangling handles.

## Generic component presence lifecycle

Every public component owns a generic presence phase state machine:
`HIDDEN(0) -> ENTERING(1) -> VISIBLE(2) -> EXITING(3) -> HIDDEN(0)`. The initial
phase is `VISIBLE` when the node is visible and `HIDDEN` otherwise. Presence is
configured with `WY_PROP_PRESENCE_ENTER_MS` and `WY_PROP_PRESENCE_EXIT_MS`
(`i64 >= 0`, default `0`, immediate), `WY_PROP_PRESENCE_HIDE_ON_EXIT` (bool,
default `true`), and the read-only `WY_PROP_PRESENCE_PHASE`. Invalid, negative
or out-of-range durations and wrong value kinds return
`WY_ERR_INVALID_ARGUMENT`; setting the phase property returns `WY_ERR_READ_ONLY`.

`WY_ACTION_PRESENCE_SHOW` transitions `HIDDEN` or `EXITING` to `ENTERING`
(resetting `elapsed_ms` to `0`) when `enter_ms > 0`, otherwise directly to
`VISIBLE`; a node that was hidden becomes visible. `WY_ACTION_PRESENCE_HIDE`
transitions `VISIBLE` or `ENTERING` to `EXITING` (resetting `elapsed_ms`) when
`exit_ms > 0`, otherwise directly to `HIDDEN`; on direct or completed exit,
`WY_PROP_PRESENCE_HIDE_ON_EXIT=true` sets the node invisible. Repeated actions
in the same or target phase are no-ops with no events and no allocation. `SHOW`
during `EXITING` cancels the exit and removes any pending exit completion;
`HIDE` during `ENTERING` reverses to `EXITING` without firing enter completion.
After presence has been initialized in a stable phase (`VISIBLE`/`HIDDEN`), a
direct `WY_PROP_VISIBLE` write that changes the stable phase updates the stored
phase, emits `WY_EVENT_PRESENCE_PHASE_CHANGED` followed by the matching
`ENTER_COMPLETED`/`EXIT_COMPLETED` event after state commit, and also emits the
ordinary visibility event. Direct visibility writes while the phase is
`ENTERING` or `EXITING` change node visibility without overriding the active
phase; before any presence action, direct visibility determines only the
derived initial phase and emits no presence events.

Presence advances through `wy_context_frame(ctx, dt)`; zero, negative or
non-finite `dt` values are ignored, and a `dt` larger than the remaining
duration completes the phase. `wy_context_frame` is not reentrant: a nested
call from a presence/time-based callback returns `WY_ERR_REENTRANT` without
advancing or committing the inner frame. Action/advance event-snapshot and
active/scratch allocations are preflighted before state mutation; allocation
failure returns `WY_ERR_OUT_OF_MEMORY` with a structured memory error and leaves
the failing transition uncommitted. While `ENTERING` or `EXITING`, presence keeps
`wy_window_needs_frame` true; progress is paint-only and does not invalidate
layout. Only final hide visibility (`WY_PROP_PRESENCE_HIDE_ON_EXIT`) marks
layout dirty like an ordinary visibility change. When the context's
`WY_SYSTEM_THEME_REDUCED_MOTION` appearance flag is active, non-zero durations
complete immediately in the action call and leave no active frame motion.

Each actual phase change emits `WY_EVENT_PRESENCE_PHASE_CHANGED` (LIFECYCLE
class, `payload.i64` = new phase). Completion emits phase-changed followed by
`WY_EVENT_PRESENCE_ENTER_COMPLETED` (payload `VISIBLE`) or
`WY_EVENT_PRESENCE_EXIT_COMPLETED` (payload `HIDDEN`) after state is committed;
immediate and reduced-motion transitions emit both events in the action call.
`WY_QUERY_PRESENCE` returns a `wy_presence_state` record (component, phase,
elapsed/enter/exit milliseconds, hide-on-exit, reduced motion, flags and
`struct_size = WY_PRESENCE_STATE_MIN_SIZE`). While `EXITING`, the node remains
visible for its exit duration but is non-interactive: pointer hit tests, new
focus and pointer/key/a11y activation are rejected until completion hides it or
`SHOW` cancels the exit. Destroying a component or subtree removes its active
presence tracking and pending completion events without dangling handles.
Presence applies to generic component types; raw scene nodes do not add
presence state. Exiting subtrees are also non-interactive for programmatic
activation actions (`ACTIVATE`, `TOGGLE`, `ACTIVATE_SCOPE`) and report a
blocked action with a normalized `VALUE_NONE` result when a result pointer is
provided.

## Dynamic slots and a11y relations / validation state

Every public component supports dynamic slot records in addition to
creation-time `wy_component_desc.slots`:
`WY_ACTION_SLOT_ATTACH(slot_id, child[, name])`,
`WY_ACTION_SLOT_DETACH(slot_id)` and `WY_ACTION_SLOT_CLEAR`. `slot_id` must be a
positive 32-bit integer; `child` may be 0 for an empty slot or a live handle.
Attaching reparents the child under the host as its last child, removes any
mapping of that child from a previous parent/slot, replaces an existing record
for the same `slot_id` in place (old child remains a normal host child, not
destroyed), and prevents a child from occupying two slots of the host by
removing its old mapping. Invalid child kinds/cycles/self/ancestor return
`WY_ERR_INVALID_ARGUMENT`; stale handles return `WY_ERR_INVALID_HANDLE`;
missing detach slots return `WY_ERR_NOT_FOUND`. Re-attaching the same
slot/child/name is a no-op with no event. Each real change emits
`WY_EVENT_SLOT_CHANGED` (LIFECYCLE class) on the host with `payload.i64 =
slot_id` (0 for clear-all) and `event.index` = resulting slot index or `-1`
when removed; clear on an empty host is a no-op. Detach/clear never destroy
children; child/host destruction removes dangling records, and reentrant
destroy follows the existing dispatch rule (destroying the dispatching host
returns `WY_ERR_REENTRANT`, while descendant destruction is applied with slot
cleanup). `WY_QUERY_SLOTS` returns records in host vector order.

Generic component a11y relations are six common properties:
`WY_PROP_A11Y_LABELLED_BY`, `DESCRIBED_BY`, `CONTROLS`, `OWNS` and
`ACTIVE_DESCENDANT` take `WY_VALUE_HANDLE` (`0` clears; self is
`WY_ERR_INVALID_ARGUMENT`; stale or raw-scene-node targets are
`WY_ERR_INVALID_HANDLE`; live component targets include the scene root even
while its component state is lazy; `active_descendant` must be a live component
descendant). `WY_QUERY_A11Y_RELATIONS` returns a `wy_a11y_relations` record
with `flags` and mirrored `required`/`invalid` fields, and
`wy_context_dump_a11y` / `WY_DIAG_CORE_A11Y` include the relation handles.
Setting relations notifies structure. Reparenting a target (including slot
attach) revalidates `active_descendant` and clears it when the target leaves
the owner subtree. Destroying a relation target automatically clears all
surviving relations pointing to it and notifies the surviving owners, without
emitting relation events.

Auto-sync hooks: attaching a Popup/Modal/Notification trigger sets the trigger's
`WY_A11Y_HAS_POPUP` flag and an auto `controls` relation to the overlay unless
the application explicitly set `controls`; opening/closing syncs
`WY_A11Y_EXPANDED`; detach/destroy clears the auto relation and flags without
clobbering explicit `controls`. Modal overlays (`Modal` type or Popup with
`WY_PROP_MODAL=true`) set `WY_A11Y_MODAL`, including a `Modal` created with an
explicit a11y role; creating a component with `WY_A11Y_INVALID` /
`WY_A11Y_REQUIRED` in `wy_component_desc.a11y_flags` initializes the matching
validation state and error style selection. A FocusScope writes its live active
item handle to `WY_PROP_A11Y_ACTIVE_DESCENDANT` on active changes and clears it
when no active item exists; explicit `active_descendant` writes from the
application may be overwritten on the next composite active change.

`WY_PROP_INVALID` and `WY_PROP_REQUIRED` are generic boolean component state
(default `false`), not core form validation: they toggle `WY_A11Y_INVALID` /
`WY_A11Y_REQUIRED`, `WY_PROP_INVALID` applies/clears the
`WY_STYLE_STATE_ERROR` state style via the ordinary state-style pipeline and
emits `WY_EVENT_INVALID_CHANGED` (VALUE class, payload bool new state) only on
an actual change; `WY_PROP_REQUIRED` emits no event. No validation rules or
submit blocking exist in core. Generic component reset-all also clears
validation state, description, explicit a11y name/description ownership and
saved relation handles. `WY_PROP_DESCRIPTION` is also a common string
property mirrored into the a11y description until the application explicitly
sets `WY_PROP_A11Y_DESCRIPTION`; kits may use `WY_PROP_DESCRIPTION` for
validation help text while explicit `WY_PROP_A11Y_DESCRIPTION` remains
authoritative. Controlled/uncontrolled conventions: transient interaction state
may live in components, while application state lives in `wenyi_app.h`
slices/selectors/bindings; component events notify and the application updates
the store/property.

## Controlled and uncontrolled state conventions

Application state belongs in the `wenyi_app.h` runtime: store slices,
selectors, bindings, pages, effects and tasks. Core components own only
transient interaction state when used uncontrolled (`open`, `checked`,
`expanded`, composite active index, selection, presence phase). Events are
notifications about those transitions, not a second state store.

A controlled component observes an event or query and writes the authoritative
value back to the application store or component property. A binding may then
project the store value into the component property. Example shape:

```c
/* Controlled checked: application store is authoritative. */
wy_store_bind(store, &slice_to_checked_binding, &binding);
/* on WY_EVENT_CHECKED_CHANGED: wy_store_set(store, slice, key, &new_bool); */

/* Controlled open: observe OPENED/CLOSED (or query WY_PROP_OPEN), update the
 * store key, and bind that key to WY_PROP_OPEN. */

/* Controlled composite active index: observe COMPOSITE_ACTIVE_CHANGED, map
 * payload.i64 to a store key/target, and bind/apply WY_PROP_COMPOSITE_ACTIVE_INDEX. */
```

Uncontrolled examples simply call the documented action (`WY_ACTION_TOGGLE`,
`WY_ACTION_SHOW`/`HIDE`, composite actions) and query the component state. Kits
may wrap these patterns with helpers but must not introduce a second runtime or
hidden state store; keep formal validation and application workflows in
application code/`wenyi_app.h`. The controlled/uncontrolled conventions in brief:
application state lives in `wenyi_app.h` slices/selectors/bindings, core
components own transient interaction state when uncontrolled, and events are
notifications rather than a second store. See `manual/cpp-client.md` for typed
wrappers.

## Generic component contract

Applications and language bindings use the generic component surface:

```c
wy_component_create(ctx, &desc, &component);
wy_component_destroy(ctx, component);
wy_component_get_info(ctx, component, &info);
wy_component_get(ctx, component, property_id, &value);
wy_component_set(ctx, component, property_id, &value);
wy_component_invoke(ctx, component, action_id, args, argc, &result);
wy_component_query(ctx, component, query_id, args, argc, callback, user);
wy_component_subscribe(ctx, component, event_class, event_id, callback, user, &subscription);
wy_component_unsubscribe(ctx, component, subscription);
```

The FOUR operations are:

### Property

Typed values stored on a component or its style. Property IDs, value kinds and
read-only/state flags are part of the public component contract. Use the value
set/get helpers and respect returned flags.

### Event

Callbacks registered through `wy_component_subscribe`. Typed events carry
component/event IDs and payloads. Raw pointer, key, wheel, text, IME, focus,
drag, gesture and accessibility events include phase metadata where
applicable (capture, target, bubble). Subscriptions are owner-thread handles;
cancel with `wy_component_unsubscribe` or when the component/context is
destroyed.

### Action

Semantic operations such as activate, toggle, select, increment/decrement,
scroll, confirm, cancel, dismiss or open/close. Prefer actions over simulating
pointer coordinates.

### Query

Structured read-only requests such as layout, slots, scroll metrics, item
queries, accessibility data or visible ranges. Query callbacks receive borrowed
items; do not retain pointers after the callback returns.

## Scrolling components

`ScrollArea` and `Scrollbar` support vertical and horizontal orientation.
`ScrollArea` defaults to vertical and accepts `WY_PROP_VERTICAL` to switch to
horizontal overflow with clipping, wheel scrolling and scrollbar dragging.
Native scrollbars (including internal `TextArea`, `List`, `ScrollArea` and
standalone `Scrollbar` indicators) share the plain default 4px thickness,
transparent track and neutral pill thumb; explicit thickness and style
overrides remain authoritative. `ScrollArea` and standalone `Scrollbar`
expose additive indicator properties:
`WY_PROP_SCROLLBAR_TRACK_COLOR`, `WY_PROP_SCROLLBAR_THUMB_COLOR`,
`WY_PROP_SCROLLBAR_THUMB_HOVER_COLOR`, `WY_PROP_SCROLLBAR_THUMB_PRESSED_COLOR`
and `WY_PROP_SCROLLBAR_RADIUS` (`-1` selects the automatic pill radius). Track
transparent and neutral thumb defaults stay unchanged when unset; hover and
pressed thumb colors apply to the thumb under the pointer while enabled.
Resetting `WY_PROP_SCROLLBAR_TRACK_COLOR` (individually or through reset-all)
clears the track-color override so explicit backgrounds and intrinsic defaults
show through again in both vertical and horizontal modes.
`ProgressBar` indeterminate segments advance along the active axis.

By default `List` state-style slots apply to the List host exactly as before
the per-row recipe feature (`NORMAL`, `HOVER`, `PRESSED`, `DISABLED`, `FOCUS`,
`SELECTED` and `ERROR` selected with the normal state precedence). Setting
`WY_PROP_ROW_STATE_STYLES` to true opts the List into per-row recipes; the host
then keeps its base explicit style and the state-style slots are applied to
materialized rows instead. Toggling the property back restores host state
styles and resets row visuals.

Per-row recipes support visual paint fields: `background`, `border_color`,
`border_colors[4]`, `border_width[4]`, `border_radius[4]`, primary and ambient
shadows, `opacity`, `transform[6]`, `blend_mode` and `blur_radius`. Layout
fields owned by the list (row position, width, height and padding) are
preserved. Base recipe precedence is disabled, selected, pressed, hover,
normal, skipping a state slot when it is not set. A focused List overlays the
`FOCUS` recipe on the selected row without clearing the selected fill: the
selected background stays visible and focus borders/shadows/transforms layer
over it; a focus recipe with only a fill color draws a 1px focus ring around
the selected fill, and when no selected recipe is set the focus recipe styles
the row directly. Provider-disabled rows (and all rows while the list is
disabled) prefer the disabled recipe and ignore pointer selection. Scrolling
clears stale hover/press state before rows rematerialize.

A focused `List` handles Up/Down/Home/End/PageUp/PageDown as selection
navigation and skips provider-disabled rows in the direction of travel: Down
from no selection selects the first enabled row, Up selects the last enabled
row, Home/End land on the first/last enabled row, and PageUp/PageDown move by a
viewport page computed from the effective row heights (including
variable-height data providers) and land on the nearest enabled row. Arrow
navigation clamps at enabled boundaries; when no selectable row exists,
selection remains unchanged and no selection event is emitted. Selection
changes emit `WY_EVENT_SELECTION_CHANGED` and `WY_EVENT_ITEM_SELECTED` with the
new index, and the selected row is scrolled into view. Empty or disabled lists
leave selection unchanged and retain the generic scroll-key behavior.

`wy_data_provider.row_builder` is an optional List row-template builder. When
set, each materialized row is a public Box host node instead of a text-only
row; the builder receives `(user, ctx, row_index, host)` and may create child
nodes or components under that host (icons, text rows, badges, trailing
controls). The host stays owned by the List and keeps its absolute row
position, width and row height. With `WY_PROP_RECYCLE` enabled, scrolling reuses
the materialized row host pool, clears previous children and rebinds each host
to its new row index; providers with `WY_PROP_VARIABLE_HEIGHT` keep cumulative
row heights and selection/activation still target the row index even when the
pointer lands on a custom child. Existing text providers and append-item list
APIs continue to create plain text rows when `row_builder` is null.

## View3D component and 3D resource tier

`View3D` (type 26) is a retained component backed by an internal
`WY_NODE_VIEW3D` child node and the existing `PaintView3D` software/GPU
renderer paths. Applications create app-shared resources through the separate
`wenyi/wenyi_3d.h` C ABI tier and attach instances to the view:

```c
wy_mesh mesh = 0;
wy_material material = 0;
wy_instance instance = 0;
wy_mesh_desc mesh_desc;
wy_material_desc material_desc;
wy_instance_desc instance_desc;
wy3d_mesh_desc_init(&mesh_desc);
/* fill vertices/indices */
wy3d_mesh_create(ctx, &mesh_desc, &mesh);
wy3d_material_desc_init(&material_desc);
wy3d_material_create(ctx, &material_desc, &material);
wy3d_instance_desc_init(&instance_desc);
instance_desc.mesh = mesh;
instance_desc.material = material;
wy3d_instance_create(ctx, &instance_desc, &instance);
wy_component desc = 0;
wy_component_view3d_create(ctx, parent, &desc);
wy_component_view3d_add_instance(ctx, desc, instance);
```

`wenyi_3d.h` (ABI tier version `WY3D_VERSION_*`, `wy3d_` namespace) exposes
mesh, material and instance create/destroy/validate functions plus
`wy3d_instance_set_transform`/`wy3d_instance_get_transform` and descriptor
initializers. Handles are 64-bit generational IDs; destroyed/stale handles
return `WY_ERR_INVALID_HANDLE`. Descriptors validate struct sizes, finite
transforms/vertices, vertex/index bounds, material models, live texture
references and mesh/material references. There are no raw GPU commands, shader
bytecode or asset DSLs.

View3D exposes these generic component operations within the reserved 3D ID
ranges (`0x0C00..0x0CFF` properties, `0x0600..0x06FF` events,
`0x0300..0x03FF` actions, `0x0700..0x07FF` queries):

- Properties: `WY_PROP_CAMERA` (opaque `wy_camera`, type id
  `WY_VIEW3D_VALUE_TYPE_CAMERA`), `WY_PROP_INSTANCE` (handle add/last),
  `WY_PROP_PICKING`, `WY_PROP_CLEAR_COLOR`, `WY_PROP_MSAA` (1 or 4),
  `WY_PROP_DEPTH`, `WY_PROP_RENDER_SCALE` (`0.1..4.0`),
  `WY_PROP_CONTINUOUS` and read-only `WY_PROP_INSTANCE_COUNT`.
- Actions: `WY_ACTION_CAMERA_SET` (opaque camera),
  `WY_ACTION_TRANSFORM_SET` (instance handle + opaque 16-float transform),
  `WY_ACTION_PICK_AT` (viewport-local x/y, returns hit instance handle),
  `WY_ACTION_INSTANCE_ADD`, `WY_ACTION_INSTANCE_REMOVE`,
  `WY_ACTION_INSTANCE_CLEAR` and `WY_ACTION_REPAINT`.
- Queries: `WY_QUERY_RAY_PICK` (borrowed `wy_component_view3d_pick` record),
  `WY_QUERY_CAMERA` (borrowed `wy_camera`), `WY_QUERY_VIEW_BOUNDS` (rect) and
  `WY_QUERY_3D_CAPS` (u64 capability mask).
- Events: `WY_COMPONENT_EVENT_CAMERA_CHANGED`,
  `WY_COMPONENT_EVENT_TRANSFORM_CHANGED` and `WY_COMPONENT_EVENT_PICKED`
  (payload is the hit instance handle; `event.index` is the zero-based view
  instance slot, or -1 on a miss).

The static-inline helpers in `wenyi_components.h` (`wy_component_view3d_*`)
call only the generic component API and add no exported symbols. View3D
participates in layout, focus, pointer input/hit-testing, accessibility,
resize/DPI mapping, per-window scenes and diagnostics tree/snapshot dumps. A
continuous view requests frames through the normal context/window frame loop;
`WY_ACTION_REPAINT` marks the view dirty for the next commit.

Current evidence is deterministic Windows headless software rendering with a
committed golden and pixel assertions, resource lifecycle/stale-handle tests,
picking and integration tests. 3D animation, cross-platform adapters, GPU
real-device 3D and remaining enterprise 3D resources are not claimed and stay
partial/deferred in the acceptance registry.

## MediaView component and external media-core plugin

`MediaView` (type 29) is a retained unified audio/video player view with a
self-drawn video surface and built-in transport controls (play/pause, progress
bar with click/drag seeking, mute, and a deterministic 7-segment time display).
Its implementation is isolated under `media/` and integrates through the
additive `ComponentExtensionOps` hook; core contains no codec, demuxer, audio
device or third-party media dependency.

Properties/actions/queries/events use the additive media ID ranges
(`0x0E00..0x0EFF` properties, `0x0800..0x08FF` events in event class
`WY_EVENT_CLASS_MEDIA`, `0x0500..0x05FF` actions, `0x0900..0x09FF` queries):

- Properties: `WY_PROP_MEDIA_SOURCE`, state (`WY_MEDIA_STATE_IDLE/LOADING/
  PLAYING/PAUSED/STOPPED/ENDED/ERROR`), position/duration ms, volume `0..1`,
  muted, loop, autoplay, playback rate `0.25..4.0`, controls visibility,
  has-audio/has-video, video width/height, title, error, buffering, audio-only
  mode, backend availability/name, plus explicit local colors and control
  height. There is no Theme or global state.
- Actions: `WY_ACTION_MEDIA_PLAY`, pause, stop, toggle, seek, seek-relative,
  set-volume, mute (toggle or optional bool), and reload.
- Queries: `WY_QUERY_MEDIA_STATE`, position, duration, and backend record
  (`wy_component_media_backend`).
- Events: state changed, metadata changed, throttled position changed
  (default <= 1 per 500 ms of playback), ended, error, buffering, and
  backend unavailable. Static-inline `wy_component_media_*` helpers call only
  the generic component API and add no exported symbols.

Playback is delegated to an optional external shared library implementing the
separately versioned `include/wenyi/wenyi_media_core.h` plugin ABI
(`WY_MEDIA_CORE_ABI_VERSION` 1, one exported `wy_media_core_get_api` function
table). The loader is lazy and process-cached: it honors the
`WENYI_MEDIA_CORE` environment override and otherwise probes safe
executable-directory default names via `LoadLibrary`/`dlopen`, validating the
table size, ABI version and required function pointers. A missing or
ABI-mismatched core leaves the component in explicit `ERROR` state with a
structured error and `MEDIA_BACKEND_UNAVAILABLE` event rather than crashing;
no library is downloaded and no media threads exist in libwenyi. The external
core owns codecs, audio output and decoding threads; RGBA8 frame buffers
returned by `poll_frame` are borrowed only until the next poll/tick/destroy and
are uploaded into an internal texture that is drawn through retained Canvas
commands without blocking GPU readback.

Current evidence is deterministic Windows headless software testing with a
test-only media-core fixture shared library (never linked into libwenyi),
covering loader failure/ABI mismatch fallback, playback/seek/volume/mute/loop/
rate, video frame pixel assertions, audio-only mode, transport control pointer
and keyboard input, events/queries/reset/lifecycle, a committed `320x200`
golden and a frame-update benchmark. Real codec decoding, audio devices, real
media files, real-device GPU playback and cross-platform device evidence are
not implemented or claimed; acceptance gate `MEDIA-001` remains partial.

## Terminal component

`Term` (type 27) is a retained terminal component whose parser and screen state
are provided by a privately vendored libvterm implementation under `term/`.
libvterm headers and types never appear in public headers or the app C ABI.
Applications create a Term through the generic component API or
`wy_component_term_create` and use the static-inline convenience wrappers in
`wenyi/wenyi_components.h` (there is no separate public terminal header).

Term supports primary and alternate screens, scrollback with configurable
limits, resize/reflow, cursor and DEC modes, SGR attributes with 16/256/true
color cells, wide/combining/emoji cells, selection, copy/paste/clipboard,
literal and regular-expression search, mouse reporting (X10/SGR/urxvt),
bracketed paste, focus reporting, OSC title/hyperlinks/colors/clipboard, keyboard
encoding modes, IME composition and accessibility metadata. Rendering is done by
a private Canvas child through public Canvas APIs; all component state is
queried through generic properties, actions and queries such as
`WY_PROP_TERM_COLS`, `WY_PROP_TERM_TITLE`, `WY_ACTION_TERM_WRITE`,
`WY_ACTION_TERM_RESIZE`, `WY_QUERY_TERM_CELL_AT`, `WY_QUERY_TERM_ROW_TEXT` and
`WY_QUERY_TERM_METRICS`.

Term palette and colors are explicit local properties (default palette,
`WY_PROP_TERM_BACKGROUND`, `WY_PROP_TERM_FOREGROUND`, cursor/selection/search/
link colors and `WY_ACTION_TERM_SET_PALETTE_COLOR`), never a Theme type, token
scope or switch.

Current Term evidence is deterministic Windows headless software rendering and
C ABI tests. Real-device GPU/window/IME validation on physical platforms is
still pending and is not claimed by the unit, golden, fuzz or benchmark suites.

## Text selection, read-only text and context menus

`Input` and `TextArea` support framework-owned press-drag selection (including
over passive child overlays such as Fluent underlines and validation icons),
Shift+Arrow/Home/End/Up/Down selection, Ctrl/Cmd+A/C/X/V, word navigation and
selection painting. Read-only `Input`/`TextArea` keep selection and copy
available while blocking edits and paste/cut. Secure inputs disable copy/cut
and never leak text to the clipboard.

Plain `Text` keeps its historical non-selectable rendering and accessibility
behavior. Set `WY_PROP_SELECTABLE` to `true` for a read-only selectable log,
preview or detail view: pointer drag, keyboard selection, `WY_ACTION_COPY`,
selection rects and the default context menu (Copy/Select All) work without
allowing edits. Turning `WY_PROP_SELECTABLE` off clears the selection and
restores the plain Text contract.

Right-clicking an editable or selectable text component opens the
framework-owned default edit menu (Cut/Copy/Paste/Select All) at the pointer.
Items are disabled according to selection, read-only and secure state; the menu
is self-drawn, clamps inside the viewport, supports pointer hover/click,
Up/Down/Home/End/Enter/Escape/Tab keyboard navigation, outside-click dismissal,
focus restoration and `menu`/`menu_item` accessibility roles and states.

The native `ContextMenu` component (type 28) is the reusable public mechanism
for application and component-kit menus:

- create it under the scene root or any parent and add items with
  `WY_ACTION_APPEND_ITEM`, `WY_ACTION_REMOVE_ITEM`, `WY_ACTION_CLEAR_ITEMS`,
  `WY_ACTION_SET_ITEM_COUNT`, `WY_ACTION_SET_ITEM_TEXT`, or a
  `wy_data_provider` (item `flags` support `WY_DATA_ITEM_FLAG_DISABLED` and
  `WY_DATA_ITEM_FLAG_SEPARATOR`);
- subscribe to `WY_EVENT_ITEM_ACTIVATED`/`WY_EVENT_ITEM_SELECTED` (payload is
  the item index) and lifecycle events (`opened`/`closed`/`dismissed`);
- open it at a point with `WY_ACTION_OPEN_AT` (or
  `wy_component_open_context_menu`) or `WY_ACTION_OPEN`/`WY_ACTION_SHOW`;
- attach it to any component with `WY_PROP_CONTEXT_MENU`: right-clicking that
  component or a descendant automatically opens the attached menu at the
  pointer (attached business menus take precedence over the default text
  menu);
- query items with `WY_QUERY_ITEM_COUNT`/`ITEM_TEXT`/`ITEM_RECT`/`ITEM_AT` and
  the data provider query; invoke `WY_ACTION_SELECT_INDEX`/`ACTIVATE` for
  programmatic or accessibility activation.

Application menus only supply business items and handle the item-activated
index; the framework owns layout, painting, viewport clamping, input, focus and
accessibility.

## Events and input

Interactive components use the normal input dispatch path:

- pointer down/up/move/enter/leave/cancel;
- key down/up;
- text input, IME composition and candidate updates;
- wheel;
- focus changes;
- drag and gesture input;
- file/text drops where supported;
- accessibility activation/value actions.

Widgets with an internal action model should expose semantic activation where
possible. Pointer handling remains available for applications that need custom
behavior.

`Checkbox`, `Radio`, `Toggle` and `Range` expose additive theming properties for
their intrinsic indicators: `WY_PROP_CONTROL_SIZE` selects shared presets
(`0` legacy default, `1` small, `2` medium, `3` large), and explicit sizes use
`WY_PROP_INDICATOR_SIZE` (Checkbox/Radio), `WY_PROP_TRACK_SIZE` (Toggle track
height / Range track thickness) and `WY_PROP_THUMB_SIZE` (Toggle/Range thumb);
zero keeps the legacy geometry. Colors use `WY_PROP_INDICATOR_COLOR` (active
fill/ring/dot, also an accent fallback for Toggle/Range),
`WY_PROP_INDICATOR_BORDER_COLOR`, `WY_PROP_INDICATOR_BACKGROUND_COLOR`,
`WY_PROP_MARK_COLOR`, `WY_PROP_TRACK_COLOR`, `WY_PROP_TRACK_ACTIVE_COLOR` and
`WY_PROP_THUMB_COLOR`; a transparent/unset color keeps the neutral default.
Legacy default geometry and colors remain unchanged when these properties are
unset, and hit testing, focus and keyboard behavior stay on the component host.

`WY_EVENT_LAYOUT_CHANGED` (class `LIFECYCLE`, available on every component)
fires on the owner thread after layout when a subscribed node's committed
layout rect differs from the last reported rect. Its `payload` is a
`WY_VALUE_RECT` with the new layout rect; forced commits, sibling-only layout
passes, unchanged scroll offsets and detached/destroyed nodes emit nothing.
Window resize, style-driven layout changes, transform-driven overlay placement
and scrolling ancestors all report the updated rect before the committing
frame is painted.

`WY_EVENT_FOCUS_CHANGED` keeps its boolean `payload` (true on focus gain, false
on focus loss) and carries `WY_COMPONENT_EVENT_FLAG_FOCUS_VISIBLE` in
`event.flags` when the target has focus-visible state (keyboard, Tab traversal,
programmatic or text-input focus). Pointer focus on non-text controls leaves
that flag clear. When pointer focus on an already focused control is replaced
by programmatic focus, a focus-changed event with the true payload and updated
focus-visible flag is emitted so subscribers never need a separate state query.

`WY_PROP_INDETERMINATE` changes on `Checkbox` and `ProgressBar` emit
`WY_EVENT_INDETERMINATE_CHANGED` (class `VALUE`) with a boolean `payload`
holding the new state and `event.index` holding the previous state (0 or 1);
setting the same value emits no event. A checkbox that is unchecked and
indeterminate reports `0.5` as its accessibility `value_now` (mixed state),
`0` when unchecked and clear, and `1` when checked.

While a `ProgressBar` is indeterminate, `WY_ACTION_TICK` advances its
deterministic 1200ms travel cycle by the argument in milliseconds (default
16ms) and emits `WY_EVENT_VALUE_CHANGED` with an `f64` phase in `[0, 1)`
whenever the normalized phase changes. Zero-delta ticks, whole-cycle wraps
that leave the phase unchanged and determinate ticks emit no value event.
Entering indeterminate mode resets the phase to zero before emitting the
indeterminate-state event.

## Layout and style

Components inherit a box layout model (size, display, flow, align, padding,
margin, flex behavior, overflow and positioning). `Container` defaults to a
column layout and honors an explicit non-default `display` style such as row.
Custom controls and Canvas widgets can measure text layout and font metrics
through `wy_text_measure` without creating a Text node. Styling is expressed
through the public style primitives and per-state style slots:

```text
normal / hover / pressed / disabled / focus / selected / error
```

State style selection uses selected, then pressed, then focus-visible, then
hover, then normal; focus-visible feedback therefore stays visible while the
pointer is over a keyboard-focused control. Axis-aligned rect fills, borders,
clip rectangles and Canvas rounded-rect fills snap to device pixels when the
paint transform is scale/translation-only; transformed and curved paths keep
subpixel antialiasing. Layout and hit testing remain in unscaled layout units.
Overflow-hidden nodes clip children to the padding box; rounded nodes use the
inner corner contour so child layers never cover the border ring or spill past
the rounded shape.

Style fields include colors, typography, spacing, border, radius, shadow,
opacity, cursor and transforms. `wy_style.border_colors[4]` sets top, right,
bottom and left border colors independently; a side whose alpha is 0 falls back
to `border_color`, so single-color callers keep their existing behavior.
Rounded per-side borders preserve the snapped outer/inner contour. `wy_style`
keeps the original single outer shadow and adds an optional secondary ambient
shadow (`shadow_ambient_color`, `shadow_ambient_offset_x`,
`shadow_ambient_offset_y`, `shadow_ambient_blur`). When the ambient layer has
alpha 0 the original single-shadow path is unchanged; when active it is
composited beneath the primary shadow and expands the effect/damage margin.
Style-state changes can animate instead of switching instantly by setting
`transition_duration_ms` (nonzero), `transition_properties`
(`WY_STYLE_TRANSITION_BACKGROUND`, `BORDER`, `OPACITY`, `TRANSFORM`,
`GEOMETRY` or `ALL`), optional `transition_delay_ms` and `transition_easing`
(`WY_EASING_*` values). An empty mask or zero duration preserves the default
instant behavior. Interrupted transitions restart from the current
interpolated style values, reduced-motion snaps directly to the target unless
`WY_STYLE_TRANSITION_FLAG_IGNORE_REDUCED_MOTION` is set, and transitions
advance deterministically through `wy_context_frame` / `wy_window_frame` like
property animations, converging exactly on the target style.
Style values are explicit data, not a global theme singleton. `TextStyle` / `wy_text_style`
can request a face without a hard-coded font file: `font_family` (UTF-8,
NUL-terminated, up to `WY_FONT_FAMILY_MAX` bytes), `font_weight` (OS/2
`usWeightClass` 1..1000, with 0/400 default) and `font_style` (`normal`,
`italic` or `oblique`) select the closest loaded or provider-discovered face
using OpenType family/weight/slant metadata, preserving deterministic provider
order on ties. An explicit non-zero `font` handle remains authoritative and
ignores the metadata; a missing family falls back to the context default face
without changing layout validity. `Button` and `IconButton` default to a 6px
content gap when no gap is declared (including an explicit style that omits
gap); declaring `gap` in the explicit base style is authoritative, including
an explicit zero. A state style may leave gap unset to inherit the base gap or
declare its own gap (including zero) to override it. `Divider` fills its
main axis and uses `WY_PROP_THICKNESS` only for axes left `AUTO`; explicit
width/height and flex shrink/grow values remain authoritative. `IconButton`
accepts only texture resource handles in `WY_PROP_ICON`; passing a font handle
fails with `WY_ERR_INVALID_ARGUMENT` and leaves the current icon unchanged.

Native `Tooltip` labels wrap by default with character breaking
(`WY_PROP_TEXT_WRAP` defaults to `2`) inside a viewport-derived maximum width
and height; explicit `wy_style.width`/`max_width`/`max_height` and
`WY_PROP_TEXT_WRAP` remain configurable. Long labels grow the tooltip height to
fit wrapped lines, narrow viewports clamp both axes inside the viewport, and
placement still flips/clamps around the anchor. Short labels keep their
intrinsic single-line layout.

There is no built-in global theme system. A design system should be a separate
component kit with its own components and local style values.

## Accessibility

Accessible roles, names, descriptions, values, bounds, flags, focus order and
supported actions are exposed through the component/context accessibility APIs.
On Windows, the platform adapter can attach UIA to framework windows.

## Animation

2D property animation is part of the component/core surface. Animation
descriptors support create/destroy, play/pause/stop/seek/info, deterministic
frame advancement, reduced-motion behavior and completion events. Animations
belong to the retained component/environment; no UI DSL is involved. Style
state transitions declared on `wy_style` share the same frame timeline and
reduced-motion policy without creating public animation handles.

## Registry and schemas

The public content registry and introspection API report:

- ABI identity and capabilities;
- component type metadata and ranges;
- property, event, action and query definitions;
- schema version;
- style property/state IDs;
- slot and capability metadata.

The machine-readable component schema is at `schemas/component.schema.json`.
Generated bindings should consume public headers and schema/registry data, not
private tables in `src/`.

## C++ wrappers

The C++ client wraps each current component in `wenyi::ui` and provides typed
event subscriptions and value helpers. See [cpp-client.md](cpp-client.md) for
the wrapper list and composition model.
