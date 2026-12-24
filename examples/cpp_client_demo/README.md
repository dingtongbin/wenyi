# C++ client capability showcase

Official demo for the public wenyi API surface:

- `wenyi::client` — thin RAII C++ wrapper over the public C ABI, including the
  application runtime tier and optional diagnostics wrapper;
- `wenyi::ui` — composable retained UI plus runtime-backed `State<T>`/`bind_*`.

The demo is an interactive capability showcase built only from plain native base
components. A top navigation bar provides the project GitHub link and an
English/Chinese single-language switch (English by default). The slim left
sidebar groups the live component categories (App, Layout, Controls, Form,
Display, Data & Scroll, Overlays, Reactive, and C++ Client · Runtime for the
public Canvas drawing demo) and keeps the full API reference categories in an
expandable secondary section.

Selecting a component category opens a live demos page with real interactive
instances and short usage/status labels. Every demoable entry has a live native
demo: the real second native top-level window path, buttons and icon buttons
(all variants/sizes plus glyph and public texture icon paths), inputs and text
areas (sizes, keyboard/IME, editing actions, read-only/disabled/secure,
max length, multiline Enter and overflow scroll), the built-in Term component
(libvterm parsing, write/reset controls, row-text status), form controls (checked,
indeterminate, grouped, sizes, disabled, pointer/keyboard/button range), range,
virtualized and plain lists, vertical and horizontal ScrollView/ScrollArea
scroll overflow and vertical/horizontal ScrollBar (unified Chrome-like 4px
defaults), modal, notification, tooltip, text, badge, progress bar
(horizontal/vertical/indeterminate/tick), spinner, layout/composition
primitives, reactive state and
binding helpers (including `bind_value` on both Input and TextArea), the public
`wenyi::client::Canvas` custom-drawing demo, plus the two additive C ABI
capability probes (`wy_app_supports`, `wy_diagnostics_schema_version`).

Overlays expose open/close/confirm/cancel/dismiss paths and lifecycle state.
The Modal wrapper includes its own built-in top-right close button and footer
Confirm/Cancel buttons; users operate those modal-owned buttons. The
Notification wrapper includes its own in-overlay dismiss button. Tooltip,
Modal, Notification and the `ui::Overlay` helper are in-window scene-tree
overlays, not child windows. Overlay placement is core-owned: Modal centers in
the window viewport, Tooltip is anchor-relative, and Notification uses the
core top-right toast/stacking placement; explicit style edges override
placement where supported. The `ui::Overlay` helper centers its content in the
stage/window area and carries its own close button. The multi-window demo opens
a separate native top-level window through `Application::create_window` with
its own plain content and close button, and integrates its window events and
commit/present with the client frame loop.

Each component category has an `API reference` mode button that switches the
page to the full catalog entry list (summary, public signatures, and the live
demo where present). API-only categories open directly in API reference mode.
An expandable `Show API reference` control in the sidebar and Overview exposes
every catalog category. APIs that cannot be demonstrated as controls get an
honest API-only entry in the reference mode.

The catalog is static and generated from the public headers by
`tools/generate_demo_api_catalog.py`. It contains 546 entries across 33
category records (Overview plus 32 category pages): 378 C ABI exports (201 app
= 153 core + 48 component, 123 app runtime, 54 diagnostics), 142 public C++
client/UI types (122 classes/structs + 20 enums), 1148 public methods
(owner/name) and 25 public free functions. Forty-three entries have live demo
branches: 41 UI/client component or helper demos (including `wenyi::client::Canvas`)
plus the two additive C ABI probes. Generic overlay wrappers such as
`wenyi::ui::Popup` are documented as API-only entries unless a live branch is
provided.

`tools/check_demo_api_coverage.py` compares the catalog with every `WY_API`
export in `wenyi.h`, `wenyi_components.h`, `wenyi_app.h` and
`wenyi_diagnostics.h`, every public C++ client/UI type, every public method
(owner-page or verified on a documented base page), and every public free
function outside namespace detail. It also checks category metadata, bilingual
entry/category descriptions, category-only navigation, demo branches and
duplicate catalog/branch identifiers, and runs as CTest
`wenyi_demo_api_coverage`.

The demo uses only public `wenyi::ui` elements and `wenyi::client` value types.
It creates no raw nodes, performs custom drawing only through the public
`wenyi::client::Canvas` wrapper, imports no SDL/Win32, and adds no theme,
custom palette, card, shadow, animation, frame pacing or demo-local performance
shortcut. All components keep their plain browser-like native defaults.

## Run

Built by the top-level `CMakeLists.txt`:

```sh
build/dev/wenyi_cpp_client_demo
build/dev/wenyi_cpp_client_demo --headless --frames 3 \
  --capture showcase.bmp --tree showcase.json
build/dev/wenyi_cpp_client_demo --headless --frames 3 --scroll-probe
build/dev/wenyi_cpp_client_demo --headless --interaction-probe
build/dev/wenyi_cpp_client_demo --headless --frames 3 --scroll 600
build/dev/wenyi_cpp_client_demo --multi-window-probe --renderer software
```

`--scale` sets physical pixels per logical unit (`0` keeps the default;
headless captures use `1.0`/`1.5`). `--renderer auto|gpu|software` selects the
renderer; `auto` stays on deterministic software for headless runs and prefers
the GPU with software fallback for interactive runs.
`--gpu-driver <name>` selects the GPU backend (for example `d3d12` or
`vulkan`); the default follows the framework's Vulkan/SPIR-V GPU path,
`--gpu-driver d3d12` uses the lower-memory native D3D12 path, and
`--renderer software` uses the CPU backend. `--category <name-or-entry-id>`
opens a category page; an ASCII entry id is the portable key when the Windows
command-line code page cannot carry the category name's middle dot.
`--language en|zh` selects the initial page language (default `en`).
`--api-reference` opens the selected category directly in API reference mode.
`--interaction-probe` runs a headless public-API verification that injects
real pointer, key, text and wheel input across the live controls, drives every
live demo's registered real control (including Modal built-in Confirm/Cancel/Close,
Notification built-in dismiss, Overlay close/show, Tooltip hover/delay, IconButton
texture path, TextArea multiline/overflow scroll, Range pointer drag, vertical
and horizontal ScrollView thumb drag/wheel/buttons, horizontal ScrollArea
wheel/buttons/ensure_visible, horizontal ScrollBar drag, reactive bindings and
public Canvas redraw), and walks every category in both page modes and both
languages.
`--multi-window-probe` runs a visible client
loop that opens a real second native window, checks its native window count and
metrics, closes it through its own close button, reopens it and closes it
through the window close-request event, then exits cleanly.

The catalog is validated by `wenyi_demo_api_coverage`; headless capture, scroll
and interaction probes are available as CTest targets.

## Interactions

- Use the top navigation bar's language button to switch the whole page
  between English and Chinese (all visible strings follow the selection).
- Activate the top navigation bar's GitHub icon to open the project page.
- Activate a sidebar component category or an Overview category button to open
  its live demos page.
- Toggle `API reference` on a component category page to inspect every public
  entry, signature list and inline live demo; toggle `Live demos` to return.
- Toggle `Show API reference` in the sidebar or Overview to reveal all API-only
  catalog categories.
- Every live demo owns independent state, so interacting with one does not
  change another. Visible labels and status lines update from real component
  properties and events; switching language or category rebuilds the page in
  the selected language.
- Overview and the App category expose the real multi-window capability: open a
  second native top-level window with its own title, status text and close
  button, close it from either window, and observe main-window status updates.
- Open the Modal from the page, then operate its own built-in footer
  Confirm/Cancel buttons and top-right close button. Confirm/Cancel/Close
  dispatch the native modal actions, update the status/lifecycle state
  (`confirmed`/`canceled`/`dismissed`, opened/closed), and restore focus to the
  Open button; Escape and backdrop dismissal remain active, and the
  close-on-Escape, close-on-backdrop, modal and focus-trap checkboxes toggle
  the corresponding native properties. The page no longer exposes external
  Confirm/Cancel/Close buttons.
- Show the Notification, watch the host tick advance `remaining_ms`/`queue_count`,
  cycle duration/delay/queue-max, and dismiss it from its own in-overlay
  dismiss button or the page controls.
- Hover or click the Tooltip anchor to test the host-tick delay path; show,
  hide, dismiss and cycle the configured delay from the page controls.
- The Overlay helper fills its stage as a centered scene-tree overlay with an
  internal close button; close it and re-enable it from the base-layer checkbox.
- Edit the Input and TextArea with real focus, typing, Enter newlines,
  overflow scrolling, IME composition and undo/redo/clipboard actions; toggle
  read-only, disabled, secure and max-length controls and observe status.
- Draw on the public Canvas demo (shapes, paths, text, transform, clip, texture
  and redraw) from the `C++ Client · Runtime` category.
- The catalog summary reports `clicks`, `name` and `progress` state.
