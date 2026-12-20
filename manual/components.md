# Components

Release version: **0.1.0**.

wenyi provides 27 live built-in 2D component types (the original 25 plus Term
type 27 and the additive `ContextMenu` type 28). The component runtime is
exposed through `wenyi/wenyi_components.h`; metadata and type IDs are available
through the public registry/introspection API and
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
| 27 | Term | Terminal |
| 28 | ContextMenu | Overlay |

Type 26 (`View3D`) is reserved for a future extension and is not a current
creatable 2D component.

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
overrides remain authoritative. `ProgressBar` indeterminate segments advance
along the active axis.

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
opacity, cursor and transforms. Style values are explicit data, not a global
theme singleton.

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
belong to the retained component/environment; no UI DSL is involved.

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
