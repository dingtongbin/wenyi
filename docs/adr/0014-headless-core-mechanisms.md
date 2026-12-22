# ADR 0014: Headless overlay, composite, presence, slot and accessibility mechanisms in core

Status: **Accepted architecture direction**, 2026-12-22. Implementation is
incremental; existing behavior remains until each additive mechanism lands.

This ADR is bounded by the permanent C ABI contract (ADR 0011), the no-theme
rule (ADR 0012: design systems are component kits, never themes), and the
application runtime boundary (ADR 0013). The current mechanism inventory and
gaps are recorded in [the capability audit](../SHADCN_CAPABILITY_AUDIT.md).

## Context

wenyi already exposes primitive scene/layout/paint/text APIs and generic
mechanisms: `WY_TYPE_POPUP` (30), `WY_TYPE_FOCUS_SCOPE` (22), `WY_TYPE_MODAL`
(20), `WY_TYPE_NOTIFICATION` (21), `WY_TYPE_CONTEXT_MENU` (28),
`WY_TYPE_TOOLTIP` (19), `WY_TYPE_LIST` (12), `WY_TYPE_SCROLL_AREA` (10),
`WY_TYPE_SCROLLBAR` (11), List data providers/row builders, property
animations, style transitions, per-component accessibility, the `wenyi_app.h`
runtime tier, and the diagnostics tier.

These primitives are useful but incomplete as a general overlay, composite,
presence, slot and accessibility mechanism model. Client kits consequently
reimplement overlay registries, focus traps, stale-popup cleanup, keyboard and
typeahead state machines, scene-root placement math and presence/exit
workarounds.

shadcn and Radix are useful behavior references for composition, source
ownership, explicit state and keyboard/focus semantics, but their visual
components, CSS variables, Tailwind, React and runtime are not part of wenyi.
wenyi core remains the self-drawn primitive plus mechanism layer; visual
recipes live in client component kits.

## Decision

1. **Extend existing wenyi mechanisms additively; do not add shadcn visual
   component types, variant enums or theme abstractions to the C ABI.**
   Core owns shared behavior and primitive transient state for:

   - **Overlay, layer, positioning and dismissal.** A scene-level layer stack
     with explicit open/z-layer order; topmost-only Escape and outside-pointer
     routing; nested modal and non-modal stacking; nested focus trap push/pop
     and restoration with a safe fallback target; configurable dismissal
     policies with reason and veto semantics (Escape, outside pointer, trigger
     toggle, focus loss, ancestor close, programmatic); outside-press
     pass-through protection; modal/inert semantics and reference-counted
     scroll locking without locking scrolling inside the layer; trigger
     attachment without mandatory wrappers (`asChild`-style semantics) with
     disabled/destroyed safe unbind; anchor placement with nine placement
     preferences, offset, collision padding, flip/shift/clamp, optional arrow,
     match-anchor-width and RTL.
   - **Composite, roving focus and selection.** Extend FocusScope into a
     composite model: roving tabindex, active index/descendant, orientation,
     loop, disabled/hidden skipping, typeahead, Home/End/PageUp/PageDown,
     single/multiple/range selection, follow-focus/follow-selection, RTL key
     mapping, stable focus across virtualized/recycled item keys and cleanup on
     destroy. Expose actions, events and queries for Menu, MenuBar, Dropdown,
     Combobox, Select, TagPicker, TreeView, DataGrid, Tabs, RadioGroup, Command
     and NavigationMenu.
   - **Presence, animation and frame clock.** Guarantee
     `wy_window_needs_frame` while any active motion requires frames. The
     playing-animation check in `HasActiveTimeBasedMotion` is already landed in
     `src/core/component_runtime.cpp:4810-4814` (merged in `f00a66c`): an active
     animation in `WY_ANIMATION_STATE_PLAYING` keeps frame requests alive
     alongside style transitions, caret blink, scroll fling and extension
     motion. Provide general presence phases (hidden, entering, visible,
     exiting) with hide/unmount after exit, cancel-exit on reopen,
     subtree-destroy cleanup, reduced-motion immediate completion, no idle
     60 Hz spin, and negotiated present mode (never a hardcoded VSYNC or refresh
     rate).
   - **Slot, trigger and composition.** Normalize content slots and
     trigger-attachment lifecycle; compound composition without mandatory
     wrappers; events and focus routed by core.
   - **State and accessibility conventions.** Document controlled/uncontrolled
     helper conventions for clients while application state remains in the
     `wenyi_app.h` store/selectors/bindings. Add general accessibility relation
     attributes (`labelled_by`, `described_by`, `controls`, `owns`,
     `active_descendant`, `has_popup`, `modal`, etc.) with automatic
     synchronization. Expose invalid/required/description semantics and state
     while leaving form validation rules to applications and kits.

2. **State ownership.** Application state lives in `wenyi_app.h` (store,
   selectors, bindings, pages, router, windows, messages, tasks). Core mechanism
   state is limited to transient interaction state (open, layer order, focus,
   active index, presence phase) owned by the component/scene and observable
   through diagnostics and replay. No client implements a second runtime or
   state graph.

3. **ABI and documentation contract.** `include/wenyi/wenyi.h` is the
   app-facing public API source of truth; `include/wenyi/wenyi_components.h`
   exposes component mechanisms through the existing generic component runtime.
   Additions go through additive struct fields, properties, actions and
   queries. Descriptor/output C structs start with `uint32_t struct_size`;
   fields append only; small value types keep fixed layouts. Every public change
   updates the ABI lock (`abi/wenyi.api.lock.json`) intentionally, the layout
   probe, ABI tests, the thin C++ client and documentation. The product version
   stays `0.1.0` while unreleased. No SDL, GPU or platform types enter the app
   ABI.

4. **No Theme.** No `Theme`, theme tokens, theme scopes, theme switching,
   ambient/global theme or theme package in any layer. Base components remain
   plain and browser-like; explicit local style, palette or design values are
   styling, not a theme. Design systems are component kits (ADR 0012).

5. **No prohibited technologies.** No CSS parser, Tailwind, React/Radix
   runtime, browser DOM, WebView, Skia/Chromium/ThorVG, YAML/XML/QML/JSON UI
   schema, or second declaration of layout/widget semantics. Chromium is only
   an offline screenshot reference.

## Non-goals and prohibited

- Visual component libraries (shadcn styling, Button variants, Card, visual
  Dialog recipes) in core or the C ABI.
- Theme, theme tokens, theme scopes, ambient/global style mutation, CSS
  variables or `ThemeProvider` equivalents under another name.
- Immediate-mode APIs; retained mode and `commit` as the only render trigger
  remain binding.
- Per-frame allocation, `std::shared_ptr`, `std::function` or iostream in hot
  paths.
- Claiming a mechanism is complete from demo behavior or unit-only evidence.

## Implementation increments and verification

The work is split into focused additive increments; each lands only with its
own tests and evidence:

- Overlay/layer/positioning/dismissal/focus-scope/trigger-attach mechanisms.
- Composite/roving-focus/selection/typeahead mechanisms.
- Presence/animation lifecycle, frame scheduling idle behavior and
  diagnostics/replay coverage.
- Slot, accessibility relations and controlled-state conventions.
- CPU/software/GPU performance work and visual-fidelity regression coverage
  (ADR 0017).

Each increment requires unit tests, fuzz smoke where an input surface changes,
benchmarks for hot paths, ABI lock/probe/C++ client updates and documentation.
C ABI changes merge only after all 14 CI jobs and the main-push CI run are
green.

## Consequences

- Core gains one authoritative mechanism model across component kits and
  platforms; the C ABI grows additively and stays generic.
- Clients delete duplicated behavior and become thinner; breaking changes are
  avoided by appending fields/actions/properties and extending existing types.
- Implementation must bound overlay/focus lookup costs and keep diagnostics
  bounded and redacted.
