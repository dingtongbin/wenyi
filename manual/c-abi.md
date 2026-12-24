# C ABI and language bindings

Release version: **0.1.0**.

The C ABI is the public application contract. It is designed for direct use
from C and for bindings in other languages. The C++ client is a convenience
layer over the same ABI, not a separate runtime.

## 1. ABI tiers

| Header | Surface | Intended consumers |
| --- | --- | --- |
| `wenyi/wenyi.h` | Core application ABI: context, window, scene, layout, style, input, web-like 2D nodes, canvas, images, animation, registry | Applications and language bindings |
| `wenyi/wenyi_components.h` | Component runtime ABI: 30 live built-in component types (25 base plus `View3D` type 26, `Term` type 27, additive `ContextMenu` type 28, `MediaView` type 29 and generic overlay `Popup` type 30), generic properties, events, actions, queries, registry metadata | Applications, language bindings and C++ client |
| `wenyi/wenyi_3d.h` | Separate 3D resource tier (`WY3D_VERSION_*`, `wy3d_` namespace): mesh/material/instance lifecycle, validation and descriptor initializers | 3D applications, bindings and the View3D component flow |
| `wenyi/wenyi_media_core.h` | Optional separately versioned external media-core plugin ABI (`WY_MEDIA_CORE_ABI_VERSION`, `wy_media_core_get_api`, MediaView players/source/playback/seek/frame polling); dynamically loaded, never linked into libwenyi and not an app export tier | External media-core implementers only |
| `wenyi/wenyi_app.h` | Application runtime ABI: state store, selectors, bindings, components, pages, router, window registry, message bus, tasks and timers | Applications and language bindings |
| `wenyi/wenyi_diagnostics.h` | Optional diagnostics ABI: snapshots, waits, automation, debug control, replay, bundles, crash context | Tools, tests, inspectors and AI tooling |
| `wenyi/wenyi_platform.h` | Platform adapter tier | Platform/embedder implementations only |
| `wenyi/wenyi_backend.h` | Render backend tier | Render backend implementations only |

Do not build a general application-language binding on the platform or backend
tiers. They are for embedding wenyi into a platform/window-system adapter or a
renderer backend.

wenyi is built and released as one unit, so all installed C ABI tiers share one
version: `WY_VERSION_MAJOR`, `WY_VERSION_MINOR`, `WY_VERSION_PATCH` and the
packed `WY_VERSION_PACKED` in `wenyi.h`. The public headers expose that version
and capability queries:

```c
wy_version();                  /* unified wenyi version */
wy_abi_query(...);             /* ABI identity and feature data */
wy_app_supports(bits);         /* runtime feature bits */
```

All ABI identity/version data reports the same wenyi version. JSON snapshot
schemas and the debug protocol are data formats and keep their own format
versions (`1`). A binding must check capabilities and must tolerate additive
fields in versioned structures.

## 2. C ABI conventions

### Structure sizes

Descriptors and outputs start with `uint32_t struct_size`.

- Call the matching `*_init()` function before filling a descriptor.
- Pass the actual size of your structure.
- Output functions write at most `min(caller_size, library_size)` bytes and
  update `struct_size`.
- Zero-initialized structures may be accepted as the current minimal layout
  where documented.
- Reserved fields must be zero unless a future version defines them.
- `wy_style` extensions are additive and size-tolerant: inputs with legacy
  268-byte (through `shadow_blur`), 284-byte (`border_colors`), 300-byte
  (ambient shadow) or current 320-byte layouts are normalized, missing fields
  read as zero, and style output getters write `min(caller_size, library_size)`
  bytes and update `struct_size`. A zero `struct_size` input is normalized as
  the minimal 268-byte legacy layout and never causes reads past byte 268.
- Source calls to the size-aware descriptors state the caller's layout size
  explicitly; the compiler cannot infer it reliably through heap allocations,
  pointer helpers or toolchains without object-size builtins:
  - `wy_style_init(style, bytes)` / `wy_canvas_desc_init(desc, bytes)` and
    their `_for_size` helpers initialize the requested historical layout
    (268/284/300 styles, 276/292/308 canvases) or current layout (320/328).
    Current layouts get zero transition/extension fields and the negative-zero
    gap sentinel; legacy calls never write past the requested bytes.
  - `wy3d_view3d_desc_init(desc, bytes)` / `wy3d_view3d_desc_init_for_size` and
    `wy_window_desc_init(desc, bytes)` / `wy_window_desc_init_for_size`
    initialize explicit 344/360/376/396-byte View3D and 72/96-byte window
    layouts at their historical offsets without touching trailing bytes.
  - `wy_context_get_info(ctx, out, bytes)` /
    `wy_context_get_info_for_size` and `wy_window_get_metrics(window, out,
    bytes)` / `wy_window_get_metrics_for_size` declare the output size (104/112
    info, 36/64 metrics), write only `min(caller_size, library_size)` bytes,
    and write appended backdrop fields only for current sizes.
- One-argument source macro calls are compile-time diagnostics requiring the
  explicit size; there is no object-size guessing that can silently truncate
  current objects or overrun legacy buffers. The exported symbols remain for
  old binaries and callers taking their address: `wy_style_init` /
  `wy_canvas_desc_init` write the legacy 268/276-byte layouts,
  `wy_window_desc_init` writes legacy 72 bytes, `wy3d_view3d_desc_init` writes
  legacy 376 bytes, and zero-sized `wy_context_get_info` / `wy_window_get_metrics`
  outputs default to legacy 104/36 bytes. `wy_window_create` treats zero-sized
  legacy descriptors as 72 bytes and never reads `backdrop`.
- State-style opacity uses an explicit presence marker: a state style preserves
  the base explicit style / `WY_PROP_OPACITY` opacity when opacity is unset;
  non-default opacity or `wy_style_set_opacity` (which also marks an explicit
  `1.0f`) overrides and participates in opacity transitions.

### Handles

- Handles are 64-bit values and are not pointers.
- `0` is invalid.
- Destroyed handles are rejected with `WY_ERR_INVALID_HANDLE`; they must not be
  reused.
- Handles are scoped to their owning object and must not be used after that
  owner is destroyed.
- Never manufacture a handle from a pointer or from a numeric ID.

### Strings and values

- All strings are UTF-8.
- `wy_str` carries an explicit byte length; it does not require a NUL
  terminator.
- Retained input strings are copied by the library.
- `wy_value` is the tagged value used by components, runtime stores,
  selectors, bindings and messages. Use the public value constructors and
  release APIs; do not assume a different layout.
- `WY_VALUE_OPAQUE` carries arbitrary type-tagged immutable bytes. Construct it
  with `wy_value_opaque(type_id, data, size)`: `type_id` is a stable nonzero
  64-bit schema identifier, `u64` is the byte length (up to
  `WY_VALUE_OPAQUE_MAX_BYTES`), and `ptr` references borrowed bytes on input.
  `wy_value_copy` deep-copies the payload into an owned allocation;
  `wy_value_release` frees it; `wy_value_equal` compares the type identifier and
  bytes; pairing languages must agree on one canonical byte encoding per type.
  Stores, selectors, transactions, messages and checkpoints preserve opaque
  values. Diagnostics expose `{"kind":"opaque","type_id":"<decimal>",
  "size":N,"data":"<hex>"}` in default mode and omit the payload when redacted.
- Values returned from APIs that transfer ownership must be released with
  `wy_value_release`.
- `wy_buffer` and `wy_image` outputs are library-owned and must be released by
  the caller with the matching release API.
- Respect `WY_VALUE_FLAG_READ_ONLY` and other flags on returned values.

### Status and errors

- `wy_status == WY_OK` means success.
- Every error is negative and has a stable numeric value.
- On failure, query the context error with `wy_context_last_error(ctx)`.
- Structured error information may include domain, code, operation and detail.
- Do not treat any positive status as a warning. There are no positive warning
  statuses.

### Threading

- The UI/context owner thread is the only thread that may call UI, scene,
  component, router, window and runtime mutation APIs.
- `wy_context_is_owner_thread(ctx)` reports whether the caller is on the owner
  thread.
- Callbacks run on the owner thread unless an API explicitly documents
  otherwise.
- Off-thread work must post to the owner thread (for example through the
  application runtime task/message APIs) and must not directly mutate UI state.
- A language binding must not run GC finalizers or async callbacks that call
  into wenyi on a worker thread.

### Callbacks

- Callback ABI includes an opaque `user` pointer and documented payload data.
- A binding must keep the callback trampoline and `user` object alive until the
  subscription is removed or the owning object is destroyed.
- Exceptions in a target language must be caught inside the trampoline and
  must never unwind across the C boundary.
- Callback payloads are borrowed for the duration of the callback unless an API
  says otherwise.
- Subscriptions are owner-thread objects; cancel them on the owner thread when
  possible. The library cleans up subscriptions when the owner/context is
  destroyed, but callers must not assume a callback can run after that point.

### Reentrancy

- Do not destroy the currently executing context, component, window, page or
  runtime object from inside its own callback.
- `wy_context_frame` is not reentrant: a nested frame call from a callback
  returns `WY_ERR_REENTRANT` without advancing or committing the inner frame.
- Do not hold pointers to internal node data across any call that can mutate
  layout, the scene tree or runtime state.
- Use public queries and handles instead of caching private structures.

## 3. Core GUI access

A typical core flow is:

1. Initialize `wy_config` with `wy_config_init`.
2. Create a context with `wy_context_create_ex` (or `wy_context_create`).
3. Create or attach a window with `wy_window_create`.
4. Create components through the component API.
5. Set properties/styles/actions, subscribe to events and query state.
6. Commit layout/paint with `wy_context_commit` or `wy_window_commit`.
7. Present with `wy_window_present` when using a real window.
8. Poll platform events with the context/window event APIs and dispatch them
   through wenyi's normal input path.

For headless tests and tools, create a headless context/window and use the
diagnostics data plane rather than private renderer hooks. `wy_config.headless`
also makes `WY_RENDERER_AUTO` deterministically select the software backend.
Non-headless `WY_RENDERER_AUTO` contexts prefer the GPU backend when it is
available for `wy_config.gpu_driver`, install software as the frame fallback
backend, and report `wy_info.software_fallback` when that fallback is active.
When GPU is unavailable, AUTO selects software if `allow_software_fallback` is
nonzero and returns `WY_ERR_UNSUPPORTED` otherwise, matching explicit GPU mode.
Explicit `WY_RENDERER_SOFTWARE`, `WY_RENDERER_GPU`, `WY_RENDERER_NULL` and
`backend_id` selections keep their own semantics.

Generic window backdrop requests are expressed only through
`wy_window_backdrop_desc` fields (`flags` bits `WY_WINDOW_BACKDROP_BLUR`,
`TINT`, `NOISE`, `DESATURATE`, plus `blur_radius`, `tint`, `noise_opacity`,
`desaturate` and `fallback_color`). No kit or Fluent material name enters the
ABI. `wy_info.window_backdrop_capabilities` reports the native field mask the
selected platform can honor; `wy_window_metrics.backdrop` reports
`supported_flags`, `requested_flags`, native `active_flags`, `supported`,
`active`, `native_active`, `fallback_active`, `high_contrast_disabled` and
the resolved opaque `fallback_color`. Unsupported fields, adapter failures and
OS high-contrast mode suppress native application and composite the opaque
fallback color deterministically under the scene for window capture/present;
scene capture remains deterministic (the fallback color is the capture clear
color when `fallback_active` is set, otherwise the normal dark clear color).
Native desktop-behind pixels are never read back. `wy_window_desc_init`
initializes `backdrop.flags` to 0 (disabled) and `fallback_color` to opaque
black; alpha 0 in a requested fallback color is normalized to opaque with the
supplied RGB preserved. Changing the OS high-contrast theme re-evaluates live
windows during the theme-change event pump: entering high contrast explicitly
disables any previously applied native backdrop (`set_window_backdrop` with
flags 0) before reporting the fallback state, and leaving high contrast
reapplies the supported requested fields and restores native-active metrics.
Zero-`struct_size` legacy 392-byte platform adapters normalize to the current
layout with null backdrop callbacks; adapters advertising the window-backdrop
capability must provide the full current 408-byte descriptor and callbacks.

The core scene also exposes retained nodes, style/layout, text/images, canvas
and animation APIs. Most applications should use the component API instead of
raw nodes because components provide input behavior, accessibility metadata,
animation and event contracts.

Custom Canvas widgets and controls can measure UTF-8 text without creating a
hidden Text node by calling `wy_text_measure(ctx, utf8, len, style, max_width,
wrap, &metrics)`. It uses the same shaping, wrapping and line metrics as Text
nodes and `wy_text_caret_at`, returning layout `width`/`height`, resolved
`line_height`, primary-face `ascent`/`descent`, first-line `baseline` offset
and `line_count`. `max_width == 0` is unconstrained; `wrap` is 0 (none), 1
(word/ICU breaking) or 2 (character breaking). The C++ client exposes the same
call as `Context::text_measure` and `wy::text_measure`.

## 4. Component API

The current component model has 30 live built-in component types (the
original 25 plus `View3D` type 26, `Term` type 27, additive `ContextMenu` type
28, `MediaView` type 29 and generic overlay `Popup` type 30). View3D resource lifecycle uses the separate
`wenyi_3d.h` tier and MediaView external playback uses the optional dynamically
loaded `wenyi_media_core.h` plugin tier described in
[components.md](components.md). All types are creatable through a small generic
surface:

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

Component communication uses four operations:

- **Property**: get/set a typed value from/to a component.
- **Event**: typed callbacks delivered to subscribers, with capture/target/bubble
  phase metadata for raw input events.
- **Action**: invoke a named semantic operation such as activate, toggle,
  increment, scroll, select, confirm or dismiss. The shared overlay contract
  (Popup 30, Modal 20, ContextMenu 28, Notification 21 and Tooltip 19) adds
  `WY_ACTION_DISMISS_REASON`, shared layer/dismissal properties
  (`WY_PROP_OVERLAY_Z`, `WY_PROP_CLOSE_ON_FOCUS_LOSS`, `WY_PROP_SCROLL_LOCK`,
  `WY_PROP_RETURN_FOCUS_FALLBACK`, read-only `WY_PROP_LAST_DISMISS_REASON`/
  `WY_PROP_OVERLAY_INERT`), `WY_EVENT_DISMISS_REQUESTED` and record query
  `WY_QUERY_OVERLAY_LAYER`; Popup additionally owns placement configuration and
  the `WY_QUERY_OVERLAY_PLACEMENT` record. Popup/Modal/Notification also expose
  the trigger contract: `WY_PROP_TRIGGER`, `WY_ACTION_ATTACH_TRIGGER`,
  `WY_ACTION_DETACH_TRIGGER` and `WY_EVENT_TRIGGER_CHANGED`. Both record structs
  (`wy_overlay_placement`, `wy_overlay_layer`) are appended with `struct_size`
  and frozen in the ABI lock. FocusScope composite/roving-focus/selection adds
  `WY_PROP_COMPOSITE_*` (`0x0904..0x090D`), `WY_ACTION_COMPOSITE_*`
  (`0x003C..0x0043`), `WY_EVENT_COMPOSITE_ACTIVE_CHANGED` (FOCUS),
  `WY_EVENT_COMPOSITE_SELECTION_CHANGED` (SELECTION),
  `WY_QUERY_COMPOSITE_STATE`/`WY_QUERY_COMPOSITE_ITEM` and the frozen
  `wy_composite_state`/`wy_composite_item` records; `WY_PROP_SELECTED` and
  `WY_PROP_COMPOSITE_ITEM_KEY` are generic item properties on all component
  types. The additive contract changes no exported C functions (201 app exports
  unchanged) and requires the matching lock/layout-probe update. Generic
  component presence adds `WY_PROP_PRESENCE_*` (`0x0F01..0x0F04`, common to all
  component types), `WY_ACTION_PRESENCE_SHOW`/`HIDE` (`0x0044..0x0045`),
  lifecycle events `WY_EVENT_PRESENCE_PHASE_CHANGED`/`ENTER_COMPLETED`/
  `EXIT_COMPLETED` (`0x0120..0x0122`), `WY_QUERY_PRESENCE` (`0x0A05`) and the
  frozen `wy_presence_state` record (`WY_PRESENCE_STATE_MIN_SIZE`); exported C
  functions remain unchanged and the matching lock/layout-probe update records
  the added struct and constants. Dynamic slots and a11y relations add
  `WY_ACTION_SLOT_ATTACH`/`DETACH`/`CLEAR` (`0x0046..0x0048`),
  `WY_EVENT_SLOT_CHANGED` (`0x0123`, LIFECYCLE) and `WY_EVENT_INVALID_CHANGED`
  (`0x0124`, VALUE), `WY_PROP_A11Y_LABELLED_BY`/`DESCRIBED_BY`/`CONTROLS`/`OWNS`/
  `ACTIVE_DESCENDANT`/`INVALID`/`REQUIRED` (`0x0B06..0x0B0C`), `WY_QUERY_A11Y_RELATIONS`
  (`0x0A06`) with `wy_a11y_relations` (`WY_A11Y_RELATIONS_MIN_SIZE`), and the
  appended `wy_a11y_flags` bits `WY_A11Y_HAS_POPUP`/`MODAL`/`REQUIRED`/`INVALID`
  (`1u<<7..1u<<10`). `wy_a11y_info` and `wy_slot` layouts are unchanged; the
  exported C function count remains 201 and the lock/layout probe record the
  additive struct/header updates. `WY_PROP_DESCRIPTION` is now common to all
  component types and mirrors to the a11y description until an explicit
  `WY_PROP_A11Y_DESCRIPTION` is set.
Text selection/copy uses the existing `WY_ACTION_COPY`/`CUT`/`PASTE`/
`SET_SELECTION` actions and `WY_PROP_CARET`/`SELECTION_START`/`SELECTION_END`
state; `WY_PROP_SELECTABLE` enables read-only selection on `Text`. The
framework-owned text context menu and the reusable `ContextMenu` component
(type 28, `WY_PROP_CONTEXT_MENU` attachment, `WY_ACTION_OPEN_AT`,
`WY_EVENT_ITEM_ACTIVATED`, `WY_QUERY_ITEM_*`) use the same generic component
operations and add no new exported C functions.

- **Query**: request a structured result from a component, such as layout,
  slots, metrics or accessibility data.

Component type IDs, property IDs, event IDs, action IDs, query IDs and their
schemas are exposed through the public registry/introspection APIs and
`schemas/component.schema.json`. Use the registry instead of hardcoding a
private layout table.

A language binding should:

- generate typed constants and wrappers from the public headers/schema;
- represent property/action/query IDs as stable integers, not localized names;
- convert language values to/from `wy_value` with explicit ownership;
- keep all component operations on the owner thread;
- preserve component handles rather than wrapping raw pointers;
- avoid creating a second event loop or second state graph.

## 5. Application runtime tier

`wenyi_app.h` adds application-level mechanisms over the core GUI ABI. It
provides:

- App lifecycle, context borrowing, errors and info;
- `wy_store` state slices with schemas, scopes, transactions, subscriptions,
  selectors and component bindings;
- application component definitions/instances, props, local state, slots,
  contexts, effects, error boundaries, keyed children and scene contexts;
- pages, async loaders, lifecycle callbacks, view-state capture/restore and
  error boundaries;
- app-level and per-window route stacks, navigation, modals and route restore;
- runtime window registry, parent/modal metadata and optional application-owned
  native window association;
- typed in-process message bus with send/broadcast/subscribe/request/reply and
  cancellation;
- owner-thread tasks, per-window/per-page tasks, delayed tasks, timers and a
  deterministic clock hook.

The runtime tier does not create native windows or replace the core GUI ABI.
The application or platform code still creates native windows through the core
API; the runtime records and coordinates their identity and relationships.

See [runtime.md](runtime.md) for the full functional map.

## 6. Diagnostics tier

`wenyi_diagnostics.h` is a separate optional tier. It provides snapshots,
automation metadata/actions, waits, debug control, replay, structured diffs,
bundles, redaction and crash context. Tree dumps keep the compact one-line JSON
default and offer optional pretty-printing, concise summary mode and
node/debug-name/kind filters through `wy_tree_dump_desc` and the
`wy_context_dump_tree_ex` / `wy_window_dump_tree_ex` entry points.
Deterministic pointer injection accepts pointer type (mouse/touch/pen),
multi-pointer IDs and normalized pressure through
`wy_context_inject_pointer_ex`; the legacy `wy_context_inject_pointer` remains
the mouse/ID 0/pressure 0 shorthand. It is intended for tools, tests,
inspectors, AI clients and the external MCP bridge.

MCP is **not** part of any wenyi C ABI. The MCP bridge is an external stdio
program that consumes the diagnostics protocol.

See [diagnostics.md](diagnostics.md).

## 7. Binding checklist

Before publishing a language binding:

- [ ] Bind only public headers under `include/wenyi/`.
- [ ] Check `wy_version()` and the relevant feature/capability queries.
- [ ] Keep all handles opaque and detect invalid/destroyed handles.
- [ ] Implement exact ownership for `wy_value`, `wy_str`, `wy_buffer` and
      `wy_image`.
- [ ] Catch all target-language exceptions in C callbacks.
- [ ] Run callbacks and mutations on the owner thread only.
- [ ] Do not hold borrowed pointers after the callback returns.
- [ ] Use registry/schema data for component IDs and metadata.
- [ ] Do not implement a second store/router/component runtime.
- [ ] Use the generic component API and typed generated helpers, not private
      node structures.
- [ ] Treat diagnostics as optional tooling, not a mandatory business UI
      dependency.
- [ ] Expose a minimal conformance test covering create/destroy, properties,
      events, actions, queries, error handling, callbacks and memory release.
- [ ] Document the supported wenyi version and platform; state unsupported
      features explicitly.
