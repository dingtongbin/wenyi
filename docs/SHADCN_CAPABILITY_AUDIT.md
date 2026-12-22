# Shadcn-style capability audit: wenyi core mechanisms

Date: 2026-12-22.
Baseline commit: `f00a66c7b40a0e8ad4ab99180d44d54ffb93b890` (main, after PR #108).

This document is a static audit of the in-repository wenyi core sources. Every
claim carries a `path:line` reference at the baseline commit. It does not claim
runtime measurements; performance and visual evidence are recorded when the
follow-up implementation work lands.

Related decisions:

- [ADR 0014: headless core mechanisms](adr/0014-headless-core-mechanisms.md)
- [ADR 0015: source-owned base components](adr/0015-source-owned-base-components.md)
- [ADR 0016: Fluent component kit refactor](adr/0016-fluent-component-kit-refactor.md)
- [ADR 0017: demo lockdown and quality gates](adr/0017-demo-lockdown-and-quality-gates.md)

## 1. Existing reusable mechanisms

wenyi already exposes primitive scene/layout/paint/text APIs plus a substantial
generic component and runtime surface. The mechanisms below are reusable and
are extended additively rather than duplicated.

| Mechanism | Repository evidence | Current capability |
| --- | --- | --- |
| Public component type catalog | `include/wenyi/wenyi_components.h:375-414`, `src/core/component_runtime.h:141-147` | Live type IDs include `WY_TYPE_FOCUS_SCOPE=22`, `MODAL=20`, `NOTIFICATION=21`, `CONTEXT_MENU=28`, `TOOLTIP=19`, `LIST=12`, `SCROLL_AREA=10`, `SCROLLBAR=11`, and `POPUP=30`. The original 25 base types plus View3D, Term, ContextMenu, MediaView and Popup are live. |
| Generic component runtime | `include/wenyi/wenyi_components.h:1464-1519` | Create/destroy/info/set/get/set-many/get-many/reset/subscribe/unsubscribe/invoke/query/style/state-style/a11y/parent plus data-provider APIs. |
| Popup (type 30) properties and actions | `include/wenyi/wenyi_components.h:410-429`, `:566-611`, `:720-772` | Nine placements (`BOTTOM_START` through `CENTER`), anchor/placement/offset/modal/focus-trap/close-on-escape/close-on-backdrop properties, and open/close/dismiss/show/hide/open-at actions. |
| Popup lifecycle, focus and events | `src/core/component_abi.cpp:2434-2496` | `SetOpenState` captures the previous focus for a Popup, activates focus-trap/modal state, dispatches OPENED/CLOSED/SHOWN/HIDDEN, focuses the first focusable descendant, restores focus when valid, and notifies accessibility structure. |
| Popup placement | `src/core/component_runtime.cpp:4407-4508` | Transform-aware anchor rect, nine placements with a fixed 4 px gap (`:4424`), primary-axis flip (`:4470-4501`), and viewport clamp (`:4503-4506`). |
| Popup topmost lookup and dismissal | `src/core/component_runtime.cpp:2247-2262`, `:3209-3225`, `:2685-2695`, `:3524-3539` | Open popups are collected by DFS pre-order; Escape closes the top open popup when enabled; pointer-down outside triggers backdrop dismissal or blocks pointer input for modal popups. |
| FocusScope (type 22) | `include/wenyi/wenyi_components.h:397`, `:617-629`, `:755-763`; `src/core/component_abi.cpp:3977-4040`, `:7319-7373` | Explicit focusable add/remove/clear, `FocusableOrder`, focus-first/last/next/prev actions, activate/deactivate scope for focus trap and return-focus restore. |
| Modal (type 20) | `src/core/internal.h:668-692`; `src/core/component_runtime.cpp:2216-2245`, `:2272-2284`, `:2721-2727`; `src/core/component_abi.cpp:7090-7101` | Viewport centering for auto-positioned modals, top open modal lookup, backdrop cancellation, Escape close, confirm/cancel actions with events. |
| Notification (type 21) | `include/wenyi/wenyi_components.h:396`, `:527-545`, `:611`; `src/core/component_runtime.cpp:4510-4539`, `:4572-4584`; `src/core/component_abi.cpp:7168-7179` | Duration/queue/tick state, top-right auto-stack placement, dismissed event and timeout auto-close. |
| ContextMenu (type 28) | `include/wenyi/wenyi_components.h:406`, `:583-585`, `:942-982`; `src/core/component_runtime.h:134-138`; `src/core/component_runtime.cpp:2634-2683`, `:3544-3554`; `src/core/component_abi.cpp:6778-6802`, `:7064-7082`; `src/core/component_menu.cpp:390-450` | Native plain menu with items/disabled/separators, pointer attachment via `WY_PROP_CONTEXT_MENU`, open-at, keyboard navigation, focus restore and one active menu per shared runtime. |
| Tooltip (type 19) | `include/wenyi/wenyi_components.h:394`, `:479`; `src/core/component_runtime.cpp:4380-4405`, `:4566-4567`; `src/core/component_abi.cpp:7159-7166` | Text property, delay/tick open, anchor placement with vertical flip/clamp, open/close/dismiss actions. |
| ScrollArea, Scrollbar, List and data providers | `include/wenyi/wenyi_components.h:385-387`, `:535-552`, `:595-601`, `:844-850`, `:944-982`, `:1512-1519`; `src/core/component_runtime.h:228-287`; `src/core/component_runtime.cpp:3255-3379`, `:4288-4314`, `:4826-4866`; `src/core/component_abi.cpp:5280-5396`, `:5398-5545`, `:8369-8455` | List data provider/row builder, materialization and recycling, variable height/overscan, selection/visible-range/item queries, internal scrollbars, wheel/drag/touch fling, List keyboard selection and ScrollArea content transforms. |
| Slots | `include/wenyi/wenyi_components.h:1258-1266`, `:1283-1284`; `src/core/component_abi.cpp:6147-6196`, `:7560-7584` | Creation-time `wy_slot` records (`slot_id`, child, name), reparenting and slot query. No trigger-attach lifecycle yet. |
| Property animation and style transitions | `include/wenyi/wenyi_components.h:1368-1440`, `:1521-1534`; `src/core/component_runtime.h:41-62`, `:265-295`; `src/core/component_runtime.cpp:4801-4822`, `:4999-5050`; `src/core/component_abi.cpp:5574-5655`; `src/core/context.cpp:687-709`; `src/core/window.cpp:1336-1342` | Keyframe animations with play/pause/stop/seek/info and completion events, style-state transitions with reduced-motion completion, and frame requests driven by `HasActiveTimeBasedMotion`. Playing active animations now keep `wy_window_needs_frame` true (`src/core/component_runtime.cpp:4810-4814`, merged in `f00a66c`). |
| Application runtime tier | `include/wenyi/wenyi_app.h:57-81`, `:683-1082` | Store slices/transactions/selectors/subscriptions/bindings, tasks/timers/page scopes, component definitions/instances/slots/contexts/effects/keyed children/error boundaries, pages/router/window registry/message bus. |
| Diagnostics tier | `include/wenyi/wenyi_diagnostics.h:38-135`, `:137-249`, `:251-361`, `:367-420`; `src/core/snapshot.cpp:1842-2099` | Tree/display/a11y/font/event dumps, capture, deterministic replay/input injection, debug flags; schema-1 core/runtime snapshots, automation query/invoke, waits; debug control/step/replay/diff/bundle; redaction/sensitivity/crash context. Core categories cover scene/style/layout/display/focus/hover/scroll/hit/input/a11y/window/dpi/present/performance/memory/threads/errors/automation (`include/wenyi/wenyi_diagnostics.h:151-170`). |
| Accessibility primitives | `include/wenyi/wenyi.h:265-292`; `include/wenyi/wenyi_components.h:620-624`, `:906-916`, `:1505-1508`; `src/core/a11y.cpp:83-107`; `src/core/component_abi.cpp:686-695` | Roles (button through progress plus group/tooltip/status/alert/menu/menu-item metadata), flags (disabled/checked/selected/expanded/focusable/hidden/secure), role/name/description/flags/value-now properties, set/get a11y, expanded-flag auto-sync on some components. |
| Renderer and present observability | `include/wenyi/wenyi.h:155-160`, `:1179-1350`, `:1527-1536` | Negotiated present-mode enum, `wy_frame_stats` stage/cache/draw counters, `wy_present_stats` readback/download/tile/layer/pacing/GPU-memory counters, frame/present stats accessors. |

## 2. Gaps to close additively

All gaps below are targeted by extending existing types, properties, actions,
queries and runtime state. No shadcn/Radix visual component types, CSS parser,
Tailwind, React, browser DOM, WebView, YAML/XML/JSON UI schema, Theme
abstraction or second runtime enters wenyi.

| Gap | Repository evidence | Impact | Target decision |
| --- | --- | --- | --- |
| No scene-level overlay/layer stack ordered by explicit open or z-layer | `src/core/component_runtime.cpp:2247-2262` collects popups by DFS tree pre-order; `:3209-3225` picks the last in tree order; modals are collected separately at `:2216-2237`; the context menu is a single runtime slot at `src/core/component_runtime.h:134-138`; tooltip/notification/context-menu/popup placement has separate paths at `src/core/component_runtime.cpp:4564-4584` | Nested overlays opened in non-obvious tree order, mixed popup/modal/menu/tooltip stacks and z-order diagnostics are not unified. | ADR 0014 |
| Dismissal is boolean-only and lacks reasons/veto/pass-through | `include/wenyi/wenyi_components.h:607-608` exposes only `CLOSE_ON_ESCAPE`/`CLOSE_ON_BACKDROP`; Escape path `src/core/component_runtime.cpp:2685-2695`; backdrop path `:3524-3539`; `WY_ACTION_DISMISS` dispatch `src/core/component_abi.cpp:7102-7114` | Cannot distinguish escape/outside/trigger/focus-loss/ancestor/programmatic dismissal; no veto guard; outside-press consumption for non-modal overlays is ambiguous. | ADR 0014 |
| No general modal inert or reference-counted scroll lock | Modal blocks pointer backdrop and focus via `TopTrappingPopup` (`src/core/events.cpp:956-960`, `src/core/tree.cpp:655-676`); backdrop handling `src/core/component_runtime.cpp:2272-2284`; no inert/scroll-lock state in `ComponentData` (`src/core/internal.h:312-430`) | Background controls can still receive scroll/wheel or programmatic paths; scroll locking needs kit workarounds. | ADR 0014 |
| Focus restoration has no invalid-target fallback and is Popup-only by default | Popup captures prior focus only when `return_focus == 0` (`src/core/component_abi.cpp:2440-2444`) and restores only while `return_focus` is valid (`:2488-2491`); Modal `SetOpenState` does not capture prior focus (`:2434-2496` only branches on popup) | Destroyed trigger or prior control leaves focus lost; each kit reimplements restoration; no explicit fallback target. | ADR 0014 |
| Anchor positioning lacks configurable collision padding, arrow, match-anchor-width, RTL, cross-axis shift and caching | `src/core/component_runtime.cpp:4407-4508`: fixed 4 px gap at `:4424`, primary-axis flip at `:4470-4501`, viewport clamp at `:4503-4506`; properties limited to anchor/placement/offset/modal/close flags (`include/wenyi/wenyi_components.h:602-608`) | Kits hand-roll flip/clamp/arrow/gap logic and subscribe to ancestor layout/scroll events. | ADR 0014 |
| No trigger-attach (`asChild`-style) lifecycle or wrapper-free trigger semantics | Slots are creation-time records only (`include/wenyi/wenyi_components.h:1258-1266`; `src/core/component_abi.cpp:6147-6196`); no trigger property/action/attribute synchronization in `include/wenyi/wenyi_components.h:468-708` | Kits wrap triggers, manage expanded state themselves and risk stale trigger handles. | ADR 0014 |
| Composite/roving focus model incomplete | `FocusScopeAction` only supports first/last/next/prev (`src/core/component_abi.cpp:3995-4029`); focusable list add/remove/clear (`:7319-7373`); `FocusableOrder` has no orientation, roving tabindex, active index, loop, typeahead, selection/range or stable keys during virtualization (`:3977-3993`) | Menu/Dropdown/Combobox/Tabs/TreeView/DataGrid/Pickers each duplicate keyboard/typeahead/active-index state machines. | ADR 0014 |
| No presence (enter/exit) lifecycle in core | Animations advance only while active/playing (`src/core/component_abi.cpp:5574-5655`; playing-animation frame request landed in `f00a66c` at `src/core/component_runtime.cpp:4810-4814`); style transitions swap from/to with reduced-motion completion (`src/core/component_runtime.cpp:4999-5050`); no entering/exiting state, exit-complete hide/unmount, reopen-cancel, subtree cleanup or reduced-motion presence in `ComponentData` (`src/core/internal.h:312-430`) | Overlays/toasts/menus hide trees manually and defer destruction; exit motion cannot be modeled uniformly. | ADR 0014 |
| Frame scheduling and mechanism-level motion observability incomplete | `wy_context_frame` advances time-based behaviors/animations/transitions and commits (`src/core/context.cpp:687-709`); performance snapshot reports percentiles unavailable as `"no-frame-history"` (`src/core/snapshot.cpp:2025-2031`); no overlay/presence category in core diagnostics (`include/wenyi/wenyi_diagnostics.h:151-170`) | Idle spin and active-motion behavior plus overlay/presence state are not fully measurable or replay-visible. | ADR 0014 |
| General accessibility relation attributes missing | Flag bits stop at secure (`include/wenyi/wenyi.h:282-292`); properties cover role/name/description/flags/value-now only (`include/wenyi/wenyi_components.h:620-624`); auto-sync covers expanded only (`src/core/component_abi.cpp:686-695`); no `labelled_by`, `described_by`, `controls`, `owns`, `active_descendant`, `has_popup` or `modal` relation fields | Kits invent local accessibility flags or cannot express relations; automatic popup/trigger/menu semantics remain incomplete. | ADR 0014 |
| Controlled/uncontrolled and validation conventions not documented or implemented as helpers | Store field flags only cover read-only/required (`include/wenyi/wenyi_app.h:90`); field descriptor at `:139-146`; core has no invalid/required/description state beyond a11y description/flags | Risk of second state machines in clients; validation must remain application/kit owned. | ADR 0014, ADR 0015 |
| Diagnostics and performance memory gaps | `src/core/snapshot.cpp:2025-2031` percentiles unavailable; memory snapshot marks heap allocations/leak tracking unavailable (`:2085-2099`); GPU timestamp capability remains clear on paths whose backend exposes no timestamp query | Performance work needs bounded frame history or per-stage allocator instrumentation where feasible and explicit "not measured" reporting elsewhere. | ADR 0014, ADR 0017 |
| Hot-path cost risks in current overlay code | `TopOpenPopup`/`TopTrappingPopup` allocate a `std::vector` and walk the scene on key/pointer events (`src/core/component_runtime.cpp:3209-3225`); `SyncOverlayPlacements` walks the entire scene on every layout sync with `thread_local` stacks (`:4543-4585`) | Overlay redesign must keep bounded caches and avoid per-event/per-frame allocation regressions. | ADR 0014, ADR 0017 |

## 3. Downstream implications

- **go-wenyi** stays a thin C ABI binding and gains a source-owned plain base
  component/recipe layer plus thin controllers for core mechanisms (ADR 0015).
  It must not reimplement focus traps, overlay registries, presence or frame
  schedulers.
- **go-wenyi-fluent** becomes a Fluent 2 component kit over core mechanisms and
  the go-wenyi base layer; duplicated overlay/focus/keyboard/presence
  infrastructure is deleted rather than patched (ADR 0016).
- **Gallery and demo applications** remain thin public-API consumers with no
  driver overrides, manual tick loops, resize heuristics or local layout/style
  systems; framework defects are fixed in the owning core or kit layer
  (ADR 0017).
- **go-wenyi-shadcn** remains archived and is not restarted; useful
  source-owned plain component requirements move into go-wenyi.

## 4. Follow-up workstreams

Each workstream requires focused unit tests, input fuzz smoke where a parser or
input surface changes, benchmarks for hot paths, golden/visual evidence for
visual changes, intentional ABI lock/probe/C++ client updates for public
changes, documentation, applicable repository gates and full CI (all 14 jobs)
plus main-push CI before merge.

1. **Overlay, layer, positioning, dismissal and focus restoration.**
   Extend the existing Popup/Modal/FocusScope mechanisms additively: explicit
   layer order, topmost-only Escape/outside-pointer routing, nested modal/
   non-modal stacking, modal inert and reference-counted scroll lock, dismissal
   reasons and veto, outside-press pass-through, nested focus trap push/pop with
   restore fallback, trigger attachment without wrappers, anchor collision
   padding/flip/shift/clamp, arrow, match-anchor-width, RTL, placement cache
   invalidation, and automatic relation-attribute synchronization.
2. **Composite, roving focus and selection.**
   Extend FocusScope into a composite model with roving tabindex, active
   index/descendant, orientation, loop, disabled/hidden skipping, typeahead,
   Home/End/PageUp/PageDown, single/multiple/range selection, follow-focus and
   follow-selection, RTL key mapping, stable focus across virtualized/recycled
   item keys, and destroy cleanup; expose actions/events/queries consumed by
   menus, dropdowns, comboboxes, pickers, tabs, trees, grids and toolbars.
3. **Presence, animation lifecycle and frame clock.**
   Add general hidden/entering/visible/exiting presence phases with
   exit-complete hide/unmount, reopen-cancel, subtree-destroy cleanup and
   reduced-motion immediate completion; ensure active motion produces frames,
   idle windows do not spin, negotiated present modes are respected, paint-only
   animation does not force full layout, and diagnostics/replay expose active
   animations, transitions, presence and frame scheduling. The playing
   `ComponentAnimation` check in `HasActiveTimeBasedMotion` is already merged
   (`f00a66c`); this workstream extends it rather than reopening it.
4. **Slots, triggers and accessibility/state conventions.**
   Normalize slot and trigger-attach lifecycle and compound composition without
   mandatory wrappers; add general a11y relation attributes (`labelled_by`,
   `described_by`, `controls`, `owns`, `active_descendant`, `has_popup`,
   `modal`, etc.) with automatic sync; document controlled/uncontrolled
   conventions while keeping application state in `wenyi_app.h` and validation
   rules in applications/kits.
5. **Performance and visual quality.**
   Capture reproducible baselines before optimization; measure p50/p95/p99 and
   stage/cache/present/memory metrics on CPU, software and GPU paths; remove
   per-frame allocations and idle spin; add overlay/composite/presence/virtual
   list benchmarks; extend visual conformance matrices for DPI, explicit
   light/dark/high-contrast palettes, density, RTL, borders/shadows/text/icons
   and software/GPU consistency.
6. **Client and downstream synchronization.**
   Sync new core ABI properties/actions/queries into go-wenyi `pkg/wenyi` with
   drift tests; build the source-owned base layer and thin mechanism
   controllers; refactor Fluent and gallery onto the public stack; delete
   duplicated mechanisms and measure before/after regression evidence.

## 5. Audit conclusions

1. wenyi already has substantial reusable primitives (Popup 30, FocusScope 22,
   Modal, Notification, ContextMenu, Tooltip, List/Scroll/data provider,
   keyframe animation, style transitions, application runtime and diagnostics).
   Overlay/composite/presence/slot/a11y work should extend them additively
   rather than create parallel overlay, menu or runtime types.
2. The largest downstream fragility comes from duplicated overlay registries,
   focus-trap/keyboard/typeahead state machines, manual scene-root placement and
   presence/tick workarounds. Those are removed once core mechanisms and thin
   client controllers land; they are not incrementally patched.
3. Demos and clients are capability probes and public-API consumers, never
   optimization or workaround layers. Framework defects are fixed in the owning
   core or component/kit implementation and evidenced with tests, benchmarks,
   tree dumps, screenshots and frame/present statistics on the affected
   physical platform.
