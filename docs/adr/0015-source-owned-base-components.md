# ADR 0015: Source-owned plain base component and recipe layer for go-wenyi

Status: **Accepted architecture direction**, 2026-12-22. Implementation is
phased through the go-wenyi workstreams; this ADR defines the boundary.

This ADR sits under the permanent C ABI contract (ADR 0011), the no-theme rule
(ADR 0012: design systems are component kits, never themes), and the
application runtime boundary (ADR 0013). Core mechanism design is recorded in
[ADR 0014](0014-headless-core-mechanisms.md) and the baseline inventory is in
[the capability audit](../SHADCN_CAPABILITY_AUDIT.md).

## Context

`go-wenyi-shadcn` is archived and will not be restarted. Its useful
requirements — source-owned composition, explicit state, accessibility and a
broad plain base component set — belong in `go-wenyi`, alongside the thin
`pkg/wenyi` C ABI binding. `go-wenyi` currently has the binding, config/i18n
services and examples; it has no base component/recipe layer.
`go-wenyi-fluent` currently implements many behaviors itself because neither
core mechanisms nor a shared base layer exist.

## Decision

1. **Layered responsibility of go-wenyi:**
   - `pkg/wenyi` remains a thin pure C ABI binding (owner-thread wrappers for
     handles, values, events, queries, properties, styling, animation,
     diagnostics and runtime). It implements no behavior state machines.
   - A new **source-owned plain base component/recipe layer** (final package
     name to be reviewed, for example `components` or `recipes`) provides
     plain/browser-like base components and recipes built only on the public
     wenyi C ABI.
   - Thin **mechanism controllers** wrap core mechanism handles, state queries
     and errors (popup/overlay, focus/composite, presence/animation,
     trigger/slot) and keep no second copy of state. They are observable
     through diagnostics and replay.

2. **Source ownership and styling model.**
   - Components and recipes are ordinary Go source in the repository, directly
     copy-modifiable by consumers (shadcn-style source ownership, without
     copying shadcn, Radix or Tailwind code).
   - Appearance comes from explicit local `Style`, `Recipe`, `Palette` or
     `Design` parameters or intrinsic plain defaults; no ambient/global theme,
     theme tokens, theme scopes, theme switching or CSS variables. OS system
     appearance is platform information mapped explicitly by the application or
     kit (the ADR 0012 exception).
   - Base components are deliberately plain and browser-like; richer design
     systems such as Fluent are separate kits that compose this layer or the
     public API.

3. **Composition and behavior.**
   - Typed options and compound builders; slots and trigger attachment without
     mandatory wrappers; controlled/uncontrolled thin helpers; deterministic
     debug names and accessibility role/name/description/state/relations.
   - Behavior delegates to core mechanisms through thin controllers. Form
     validation and product rules stay in applications and kits; core only
     carries invalid/required/description semantics and state.
   - Component coverage absorbs the useful shadcn requirements: layout/text/
     icon primitives, Button, Input, Textarea, Label/Field, Choice
     (Checkbox/Radio/Switch), Slider, Popup/Overlay, Dialog, Sheet, Popover,
     Menu/Dropdown, Select, Combobox, Tooltip, Toast, Table/Data views and
     helpers, plus examples, tests, goldens and documentation.

4. **Explicit prohibitions.** No `Theme`/`ThemeProvider`/token registry/CSS
   variables; no Tailwind, React, Radix, TSX, Zod schema, browser DOM or
   WebView; no cgo, private framework headers or private renderer access; no
   third-party 2D renderer; no second state graph, router or scheduler; no
   shadcn visual types in the wenyi C ABI; no restarting or maintaining
   `go-wenyi-shadcn`.

5. **ABI synchronization.** Future wenyi core ABI additions (overlay/layer/
   positioning/dismissal, composite/selection, presence/animation,
   slot/trigger, accessibility relations and properties) are first synced into
   `pkg/wenyi` with ABI synchronization and drift tests before the base layer
   consumes them. Missing upstream APIs are filed and fixed upstream, never
   bypassed privately.

## Non-goals and prohibited

- A fourth component library or a standalone shadcn repository.
- A global design/theme registry or ambient palette/design.
- Reimplementing focus traps, overlay registries or presence state machines in
  Go controllers.
- Weakening tests or goldens, or faking skipped tests. Repositories without CI
  use full local gates and recorded evidence.

## Delivery and verification

- Sync new core ABI properties/actions/queries and binding tests into
  `pkg/wenyi`.
- Implement the source-owned base component/recipe layer with tests, goldens
  and documentation.
- Add thin mechanism controllers, examples and full test coverage.
- Gates use `CGO_ENABLED=0` with the rebuilt wenyi shared library and
  `WENYI_LIBRARY`/`PATH` configured: `gofmt -l .`, `go vet ./...`,
  `go test ./... -count=1`, golden/pixel and headless interaction tests, and
  benchmarks with `-benchmem` for component, overlay and list paths.
- Documentation states source ownership, explicit styling,
  controlled/uncontrolled conventions, and the no-theme/no-second-runtime
  boundary.

## Consequences

- `go-wenyi` becomes the single reusable plain component foundation for Fluent
  and other kits; `go-wenyi-fluent` shrinks to Fluent 2 visual recipes and
  composition.
- Users can copy and modify base components while core mechanisms remain the
  one place for behavior fixes, diagnostics and performance work.
