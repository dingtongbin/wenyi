# Changelog

All notable user-visible changes are documented here.

## Unreleased

### Framework

- Make `WY_RENDERER_AUTO` prefer the GPU backend for non-headless contexts
  using the same `gpu_driver` availability check as explicit GPU mode, with the
  software backend installed as frame fallback and reported through
  `wy_info.software_fallback`. When GPU is unavailable, non-headless AUTO falls
  back to software only when `allow_software_fallback` is enabled and otherwise
  returns `WY_ERR_UNSUPPORTED`; headless AUTO remains deterministic software.
  Explicit renderer and `backend_id` selections are unchanged, and the C++
  demo no longer needs its interactive AUTO-to-GPU override.
- Fix primary touch/pen pointer handling for View3D type 26 and MediaView type
  29: real Android touch/pen pointer-down events carry button 0, so both
  components rejected them as non-left-button input; they now accept touch/pen
  primary pointers in addition to the mouse left button. Unit regressions cover
  touch/pen pick, transport play/pause and progress drag.
- Fix external media-core default discovery on Android and non-Windows loaders:
  the loader tries the executable-directory library first and falls back to the
  bare soname (`libwenyi_media_core.so` / `.dylib`), so a core packaged in the
  APK native library directory is found even though `/proc/self/exe` points at
  the zygote `app_process`. Added the `wenyi_media_loader` default-discovery
  test.
- Add a local public-API E2E probe (`wenyi_e2e_probe`, plus headless ctest
  `wenyi_e2e_probe_headless`) covering context/window creation, commits,
  presents, captures, tree/stats dumps, View3D cube mesh/material/instance,
  camera, ray pick, touch pointer input and MediaView fixture external-core
  playback/seek/frame colors/transport controls/keyboard/stop plus unavailable
  core fallback. The Android probe APK packages the test-only fixture core as
  `libwenyi_media_core.so` (never linked into libwenyi) and runs the shared
  scene with real touch/back input. Local 2026-12-21 evidence (ignored
  `build/e2e_evidence/`): Windows real window SDL3 GPU Vulkan/SPIR-V and
  D3D12/DXIL plus software and headless; WSL Ubuntu 24.04 weston headless
  Wayland real window Vulkan/SPIR-V (lavapipe) plus software and targeted tests;
  Android 15 x86_64 emulator with `-no-audio` Vulkan/SPIR-V 125/125 checks,
  touch pick/play/pause/mute and back clean shutdown. This is local
  Windows/WSL/emulator evidence only; no system sound/audio device is used and
  no real-device, physical-Linux, cross-platform or real-codec/audio playback
  pass is claimed (`D3-001`, `MEDIA-001` and platform rows keep their partial/
  non-pass scope in `acceptance/enterprise.json`).
- Add live high-level MediaView component type 29 (`WY_TYPE_MEDIA_VIEW`,
  event class `WY_EVENT_CLASS_MEDIA`): a self-drawn unified audio/video view
  with video surface, progress/accent transport bar, play/pause/mute controls,
  deterministic 7-segment time display, keyboard shortcuts, click/drag seek,
  optional controls visibility, audio-only mode and explicit local color/height
  properties (no Theme). Media ID ranges are additive (`0x0E00..0x0EFF`
  properties, `0x0800..0x08FF` events, `0x0500..0x05FF` actions,
  `0x0900..0x09FF` queries) with source/state/position/duration/volume/mute/
  loop/autoplay/rate/controls/has-audio/video/video-size/title/error/buffering/
  audio-only/backend properties, play/pause/stop/toggle/seek/seek-relative/
  set-volume/mute/reload actions, state/position/duration/backend queries,
  throttled position events and state/metadata/ended/error/buffering/
  backend-unavailable events plus static-inline `wy_component_media_*`
  wrappers. Add the optional separately versioned external media-core plugin
  header `include/wenyi/wenyi_media_core.h` (`WY_MEDIA_CORE_ABI_VERSION` 1,
  `wy_media_core_get_api` function table) and lazy runtime loader honoring
  `WENYI_MEDIA_CORE` or safe executable-directory discovery; missing or
  ABI-mismatched cores report explicit error/backend-unavailable state without
  crashing. No codec/device/media library is linked into libwenyi and the
  201-symbol app ABI is unchanged (the plugin tier is separate and locked).
  Evidence is limited to Windows headless software with a test-only fixture
  media core (deterministic playback/seek/volume/mute/loop/rate, RGBA frame
  rendering pixel assertions, audio-only mode, controls input, golden
  `media_320x200.rgba`, frame-update benchmark and isolation checker); real
  codec decoding, audio devices, real media files and real-device GPU playback
  are not claimed and `MEDIA-001` remains partial.
- Add the built-in Term component as public component type 27
  (`WY_TYPE_TERM`) backed privately by the vendored MIT-licensed libvterm
  parser. Term exposes primary/alternate screens, scrollback, reflow, cursor
  and DEC modes, SGR attributes with 16/256/truecolor cells, wide/combining/
  emoji cells, selection/copy/paste/clipboard/search, mouse reporting,
  bracketed paste/focus events, OSC title/hyperlinks/colors/clipboard,
  keyboard encoding modes, IME composition, accessibility metadata and
  deterministic cell/row/metrics queries through the generic component C ABI.
- Activate View3D as live component type 26 (`WY_TYPE_VIEW3D`) and add the
  separately versioned `wenyi_3d.h` standard-C resource tier (`wy3d_`
  namespace) with mesh/material/instance create/destroy/validate, stale-handle
  rejection, descriptor initializers and instance transform updates. View3D
  exposes camera, clear color, MSAA, depth, render scale, continuous/repaint,
  instance add/remove/clear/count, ray-pick query/actions and
  camera/transform/picked events through the reserved 3D ID ranges, backed by
  the existing `PaintView3D` software/GPU renderer paths. The app C ABI stays
  201 exports; the separate 3D tier is locked in its own ABI tier. Existing
  component behavior is unchanged; 3D animation, Metal 3D and cross-platform/
  real-device GPU 3D remain partial/deferred.
- Add framework-owned text selection and context menus: press-drag selection
  through the real pointer path (including Fluent-like child overlays), fixed
  Shift+Arrow/Home/End/Up/Down and word navigation, selection collapse after
  partial cut, Ctrl/Cmd+A/C/X/V, clipboard cut/copy/paste fixes, read-only and
  secure semantics, and selection painting for Input/TextArea.
- Add opt-in selectable read-only `Text` via `WY_PROP_SELECTABLE` with pointer
  and keyboard selection, copy, selection rects and a default Copy/Select All
  menu while preserving plain Text behavior.
- Add the reusable `ContextMenu` component type 28 with item actions/provider
  (disabled/separator flags), `WY_ACTION_OPEN_AT`, `WY_ACTION_OPEN`/close/
  dismiss, keyboard/pointer navigation, viewport clamping, focus restoration,
  `menu`/`menu_item` accessibility roles and `WY_PROP_CONTEXT_MENU` automatic
  right-click dispatch. The default edit context menu (Cut/Copy/Paste/Select
  All) opens on right-click for editable or selectable text with context-aware
  disabled states, pointer and keyboard activation, Escape/outside dismissal
  and focus return. Adds `WY_POINTER_BUTTON_LEFT/MIDDLE/RIGHT` normalization
  constants and static-inline component invoke helpers; the app C ABI remains
  201 exported functions.
- Speed up the software renderer with active clips: axis-aligned rect clips
  intersect scissor bounds, rounded overflow clips keep analytic rounded-rect
  metadata instead of flattening cubics, and path clips use per-row scanline
  spans. Analytic rect/rounded-rect fast paths, text, images, stroke masks,
  scanline fills and effect compositing now avoid per-pixel 8x8 clip
  point-in-polygon sampling. The issue #22 modal/ScrollArea regression scene
  drops from ~741ms to ~2.6ms raster p50 (rounded clip), ~116ms to ~1.3ms
  (rect clip) and ~109ms to ~1.4ms (ScrollArea clip), with new clipped-pixel
  regressions and a clipped-vs-unclipped raster benchmark.
- Add additive `wy_context_inject_pointer_ex` diagnostics entry point carrying
  `pointer_type` (mouse/touch/pen/unknown), non-negative multi-pointer
  `pointer_id` and normalized 0..1 `pressure`; legacy
  `wy_context_inject_pointer` remains the mouse/ID 0/pressure 0 shorthand.
  Recording and JSON/JSONL replay preserve the fields, and C++ wrappers expose
  `inject_pointer_ex`.
- Include `WY_QUERY_STYLE_STATE` (0x0503) in the generated common component
  query contract so `wy_component_query` returns the applied style state
  (`normal`/`hover`/`pressed`/`disabled`/`focus`/`selected`/`error`) instead of
  `WY_ERR_NOT_FOUND`.
- Blink the focused Input/TextArea caret (~0.53s phase), resetting visible on
  focus and edit/caret refreshes, with frame-loop motion and headless tests.
- Respect an explicit `Container` style `display` (for example row) instead of
  always forcing column; the intrinsic column layout still applies when
  `display` is unset.
- Add public text measurement: `wy_text_measure` returns layout width/height,
  resolved line height, primary-face ascent/descent, first-line baseline and
  line count using the same shaping/wrapping path as Text nodes and caret
  queries, with `Context::text_measure` / `wy::text_measure` C++ wrappers.
- Add additive diagnostics tree dump options: `wy_tree_dump_desc`,
  `wy_context_dump_tree_ex` and `wy_window_dump_tree_ex` support pretty-printed
  JSON, a concise summary mode, subtree selection by node handle, exact/prefix
  debug-name filters and node-kind masks while keeping the compact default
  output unchanged.
- Fix Windows IME composition/candidate vertical placement with SDL 3.4.x by
  applying centered IMM geometry from the measured positive composition font
  height instead of SDL's signed `lfHeight`, with a real Windows placement test.
- Single-line Input IME area now spans the full field height so candidate
  windows open below the input instead of covering it.
- Snap axis-aligned rect fills, borders, clip rectangles and Canvas rounded
  rect fills to device pixels at fractional display scales while preserving
  subpixel antialiasing for transformed and curved paths.
- Clip overflow-hidden children of rounded nodes to the inner padding-box
  contour so opaque child layers cannot overwrite corner borders or leak
  outside the rounded shape.
- Keep focus-visible style precedence above hover so keyboard-focused controls
  and text inputs do not lose focus feedback while hovered.
- Accept paint-only Canvas/overlay children over Range tracks for slider drag
  and preserve thumb grab offset.
- Select system font fallback faces by weight/style so bold and semibold text
  keeps matching CJK/fallback weight.
- Align GPU curved fill/stroke antialiasing and flattening with the software
  reference (exact conformal coverage, capsule strokes, shared subdivision).

### C++ client

- Add `wenyi::ui::MediaView` thin wrapper and API catalog entry over native
  MediaView type 29 (source/play/pause/stop/toggle/reload/seek/seek_relative/
  volume/mute/toggle_mute/loop/autoplay/playback_rate/controls_visible/
  audio_only/state/position/duration/title/backend_available), with no second
  runtime or media code in the client.
- Add `wenyi::ui::ContextMenu` and `Text::selectable()`/`copy()`/selection
  getters; Input/TextArea editing keys now use the framework core instead of a
  duplicated client-side key handler, keeping read-only selection and menus
  consistent for C++ applications.

## [0.1.0] - 2026-12-15

Initial release.

### Framework

- Retained-mode, self-drawn 2D scene tree with style, box layout, paint,
  display list, input dispatch and typed events.
- 25 built-in 2D component types with a generic Property / Event / Action /
  Query C ABI and versioned content registry; later releases add Term type 27.
- Software 2D renderer and Windows Vulkan/D3D12 GPU 2D rendering through SDL3.
- Windows x64 window lifecycle, high-DPI scaling, multi-window support, custom
  chrome, native input/IME, clipboard/drag/drop/dialogs and UIA accessibility.
- 2D property animation with playback controls, reduced-motion handling and
  completion events.

### C++ client

- Header-only C++17 `wenyi::client` RAII wrappers over the core and component C
  ABI, including optional diagnostics wrappers.
- Composable `wenyi::ui` element wrappers for all 27 built-in 2D components and
  reusable layout, form, display, scroll, terminal and overlay helpers.
- Runtime-backed `State<T>` and `bind_*` helpers using AppStore slices and store
  bindings, with app/window/page/component scopes.
- C++ wrappers for the application runtime: store, selectors, bindings,
  components, pages, router, window registry, message bus, request/reply, tasks
  and timers.

### Application runtime

- Additive `wenyi_app.h` C ABI tier with application lifecycle, scoped AppStore
  slices, transactions/rollback, selectors and subscriptions.
- Application component definitions/instances, props, state, slots, context,
  effects, error boundaries, keyed children and scene contexts.
- Pages with async loaders, retry/cancellation, view-state restoration and error
  boundaries; app-level and per-window route stacks, modals and restore.
- Window registry with parent/modal metadata and native association/forwarding.
- Typed in-process message bus with send/broadcast/subscribe, request/reply and
  cancellation; owner-thread tasks, timers, page/window scopes and deterministic
  clock injection.

### Tooling and diagnostics

- Optional diagnostics C ABI tier with versioned core/runtime snapshots, stable
  IDs, secure redaction, non-mutating queries and JSON schemas.
- Deterministic replay, semantic automation, condition-based waits, debug
  pause/step/breakpoints/watches, structured diffs, diagnostic bundles and
  crash context helpers.
- Public `wenyi_debug` CLI, inspector console/GUI frontends and optional local
  stdio `wenyi-mcp` bridge. MCP remains external to all wenyi C ABIs.

### Documentation and examples

- Integration manual covering build, C ABI/language bindings, C++ client,
  components, runtime, diagnostics and platform scope.
- Plain capability-probe C++ API browser and minimal Hello example.
