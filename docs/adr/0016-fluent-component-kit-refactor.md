# ADR 0016: Fluent 2 component kit refactor on wenyi core mechanisms

Status: **Accepted architecture direction**, 2026-12-22. Implementation is
phased across the kit and gallery workstreams; this ADR defines the target
boundary.

This ADR is bounded by the permanent C ABI contract (ADR 0011), the no-theme
rule (ADR 0012: design systems are component kits, never themes), and the
application runtime boundary (ADR 0013). It builds on core mechanisms in
[ADR 0014](0014-headless-core-mechanisms.md), the base layer in
[ADR 0015](0015-source-owned-base-components.md) and the quality gates in
[ADR 0017](0017-demo-lockdown-and-quality-gates.md).

## Context

`go-wenyi-fluent` currently reimplements overlay registries, focus traps,
scene-wide focus watchers, manual hit testing, scene-root absolute popup
placement, per-component stale-popup cleanup, duplicated keyboard/typeahead
state machines, manual focus restoration and tick/timeout/presence workarounds.
This duplicates core responsibilities and produced repeated regression fixes.
Fluent 2 should be a visual design kit, not a behavior framework.

## Decision

1. **Fluent 2 is a component kit layered on wenyi core mechanisms plus the
   go-wenyi base component/recipe layer.**
   - Fluent owns explicit `Design`/`Palette`/metrics, typography roles, icon
     handling, visual recipes/variants/states and business-neutral composition
     only.
   - All behavior (overlay stack/positioning/dismissal, focus trap/restore,
     composite/roving focus/selection/typeahead, presence/exit lifecycle,
     animation clock, slots/triggers, accessibility relations) comes from wenyi
     core through thin go-wenyi controllers.
   - Explicit light, dark and high-contrast palettes and compact density are
     explicit values; there is no `Theme` abstraction or ambient style mutation.

2. **Delete duplicate and fragile mechanisms rather than patching them.**
   - Remove the kit-local overlay registry and focus-trap registry, including
     whole-scene focusability mutation, full-scene focus/layout subscriptions,
     manual hit testing and scene focus watchers.
   - Remove per-component stale-popup, stale-card and stale-editor lists and
     deferred hide/destroy workarounds after replacing them with core presence
     and safe teardown.
   - Remove scene-root absolute layout fallbacks and hand-rolled flip/clamp/
     arrow/submenu math from popovers, flyouts, drawers, teaching tips and
     coachmarks, menus, dropdowns, comboboxes, pickers and dialog scrims;
     migrate to core anchor positioning, layer and modal semantics.
   - Remove duplicated keyboard/focus/typeahead state machines and manual focus
     restoration from menus, pickers, tabs, trees, grids, dialogs and overlays;
     migrate to core composite, focus, trap and restore mechanisms with
     accessibility synchronization.
   - Remove presence/animation/timer workarounds: manual spinner/progress tick
     callbacks, hidden timer-driven progress bars and manual opacity/timeout
     fallbacks; use core presence, transitions and reduced-motion handling.
   - Dialog and content-dialog components use core modal/overlay lifecycle; no
     manual scrim show/hide or separate focus-restore bookkeeping in the kit.

3. **Target module structure:** `design/` (explicit palette/design/metrics),
   `recipes/`, `base/`, `controls/`, `overlays/`, `collections/` and
   `runtime/`. `base/` composes the go-wenyi base layer; Fluent-specific visual
   recipes and controls live in the owning directories.

4. **API and compatibility.** Audit public constructors, controllers, options
   and events first; preserve high-frequency public APIs where practical.
   Necessary breaking changes are recorded in a migration ADR/list with
   before/after usage, tests updated and downstream consumers synchronized.
   Stable debug-name contracts are preserved or explicitly documented and
   updated with tests.

5. **Visual refinement.** Calibrate Fluent 2 typography, metrics, borders,
   focus visuals, hover/pressed/selected/disabled/invalid states, elevation/
   shadows, icon optical alignment and compact density; add multi-DPI, RTL and
   high-contrast coverage. Styling is local to Fluent recipes; no `Theme`.

6. **Performance ownership.** No per-frame Go synchronization loops or
   steady-state allocations in kit components; overlay positioning caching and
   invalidation are owned by core; collections (DataGrid, TreeView, ListView,
   Tabs, NavigationView) use core virtualization, scroll and roving focus with
   stable-key focus retention; animation and presence are driven by the core
   frame clock. Add benchmarks and before/after evidence; remove kit-level
   layout and measurement workarounds in favor of shared base/core
   capabilities.

7. **Gallery lockdown.** `examples/fluent-gallery` becomes a thin showcase
   using only public go-wenyi and Fluent APIs: remove the Windows
   `--gpu-driver d3d12` default override, manual `advance`/tick loops,
   resize-frame debounce, page-timer hacks, raw `wenyi.NewColumn`/`NewRow`/
   `NewScrollArea`/`NewStyle` layout wrappers, custom demo style systems and raw
   event-ID subscriptions. When the gallery exposes a defect, fix core or the
   kit and keep the demo minimal (ADR 0017).

## Non-goals and prohibited

- Fluent owning overlay/focus/presence registries, scene-root popup fallbacks
  or its own frame loop.
- Framework fixes or private renderer access inside the gallery or demo.
- Theme, theme tokens, theme scopes, theme switching or CSS variables.
- Weakening goldens or tolerances, or skipping unavailable evidence.

## Delivery and verification

- Base/design/recipes and the API compatibility list; controls with visual,
  golden, high-contrast, compact and RTL coverage; overlay/feedback migration
  after deleting registry/focus/stale-popup code, with tests, goldens and
  benchmarks; collections/data/navigation; visual refinement, benchmarks, API
  migration documentation and downstream regression.
- Gates: `gofmt -l .`, `go vet ./...`, `go test ./... -count=1` (with
  `CGO_ENABLED=0` and the rebuilt wenyi shared library), exported golden
  screenshot suites across the extended matrices, gallery headless and
  real-window evidence, `-bench . -benchmem` before/after tables, tree
  dumps/frame stats/input replay for overlay, scroll and animation paths, and
  downstream local regression.
- No duplicate implementation remains when its migration workstream closes;
  static checks reject reintroduction of the legacy registries, stale lists,
  scene-root absolute fallbacks and tick hacks.

## Consequences

- Fluent shrinks in behavior code, gains consistency with core accessibility,
  diagnostics and performance fixes, and removes recurring nested-overlay and
  focus regressions.
- Some public API changes may be unavoidable; they are explicit, documented and
  validated downstream.
