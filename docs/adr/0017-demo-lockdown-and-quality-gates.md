# ADR 0017: Demo lockdown and performance/visual quality acceptance gates

Status: **Accepted architecture direction**, 2026-12-22. Existing demos and
gates remain until their owning migration workstreams land; this ADR defines
the binding acceptance standard.

This ADR is bounded by the permanent C ABI contract (ADR 0011), the no-theme
rule (ADR 0012: design systems are component kits, never themes), and the
application runtime boundary (ADR 0013). It complements the mechanism work in
[ADR 0014](0014-headless-core-mechanisms.md), the base layer in
[ADR 0015](0015-source-owned-base-components.md) and the kit refactor in
[ADR 0016](0016-fluent-component-kit-refactor.md).

## Context

Demos and examples are capability probes and public-API consumers, not product
UI or framework workaround layers. Current gallery code nevertheless contains
demo-only compensation such as a Windows D3D12 GPU driver default override, a
manual per-frame advance/tick loop, resize-frame debounce, raw layout/style
construction and a demo-specific responsive layout. These hide framework
defects instead of exposing them.

Performance and visual quality are product requirements, but only
artifact-backed measurements with documented environment, workload and budgets
are valid evidence. Demo behavior or visual polish is never evidence that a
framework optimization exists.

## Decision

1. **Demo lockdown (binding enforcement).**
   - Demos and examples compose only public APIs (the go-wenyi binding plus
     the kit under showcase) using ordinary, documented usage. They contain no
     framework fixes, workarounds, private renderer/internal access, local
     shortcuts or per-repository patches.
   - No demo beautification or design-system reimplementation: no custom
     palette/theme, cards, decorative borders/shadows, spacing system,
     typography system, animation system or visual polish beyond the kit's
     public components and recipes. Explicit public palette/design selection
     is allowed and is not theme switching.
   - No demo optimization: no dirty/damage tracking, frame pacing, custom
     commit/present loops, caches, render paths, sleeps, tick/advance helpers
     or manual timers that compensate for framework behavior.
   - For the Fluent gallery specifically, remove:
     - the Windows `--gpu-driver d3d12` default override; use the framework
       default Auto, with an explicit diagnostic override only when requested;
     - manual `advance`/tick loops, forced headless delta time, resize-frame
       debounce and shell page-timer workarounds;
     - raw column/row/scroll-area/style layout wrappers and demo custom style
       or layout systems; use go-wenyi base and Fluent public APIs;
     - raw numeric event subscriptions where a typed public controller or
       callback exists or should be added to the public layer.
   - When a demo needs a workaround to be correct or fast, the framework or kit
     is incomplete: add a regression test or benchmark, fix the owning core or
     component layer, then keep the demo minimal. Demo behavior is never
     evidence that a framework optimization exists.
   - Static gates (`tools/check_demo_isolation.py`,
     `tools/check_demo_api_coverage.py`, and checks for demo-only GPU, tick,
     raw-style and theme patterns) enforce the lockdown; reviewed exceptions
     require an ADR and explicit scope, preferably none.

2. **Performance quality gates (CPU, software and GPU paths).**
   - **Baseline first.** Before any optimization, capture a reproducible
     baseline on a documented environment: hardware (CPU/GPU/RAM/display/
     refresh), OS/driver/compiler/CMake preset/SDL3 version, renderer/backend,
     negotiated present mode, workload/resolution/DPI, and command/exit code/
     artifact. Re-measure after each change on the same environment; record
     before/after deltas and same-host regression.
   - **Required metrics.** Use `wy_frame_stats`/`wy_present_stats` and
     benchmarks: p50/p95/p99/max/mean frame and stage times with
     `timing_capabilities` honored; CPU stages `layout_us`, `paint_us`,
     `raster_us`, `encode_us`, `submit_us`, `gpu_wait_us` and separately
     `present_wait_us`; GPU time only when `gpu_timing_valid`; draw calls, tile
     counts, tile and layer cache hits/misses, dirty rects, glyph atlas, path
     cache, allocations, peak RSS, GPU memory and tile cache bytes; present
     attempts, frames, modes, configures and frames-in-flight; zero production
     `present_readbacks`, `present_downloads`, `gpu_readbacks`,
     `gpu_downloads` and `gpu_idle_waits`; device-loss recovery and resize/DPI
     behavior.
   - **Stage budgets and anti-regression.** Preserve the current performance
     budget set: 10k-node layout p50 <= 3 ms desktop; 1920x1080 software first
     frame <= 120 ms, cached p99 <= 20 ms, <= 300 draw calls and same-host
     regression <= 20%; GPU present p99 wall <= 50 ms and CPU present p99 <=
     8 ms in surface acceptance; 100k empty nodes RSS <= 64 MB; tile cache <=
     64 MB desktop and <= 32 MB mobile; no blocking readback or UI-thread GPU
     idle wait; bounded frames-in-flight; no artificial sleep over blocking
     present. Tightening is allowed; loosening requires an ADR and measured
     justification.
   - **Motion and frame clock.** Active motion (animations, transitions,
     presence, caret blink, scroll fling, timers and requested frames) must
     produce stable frames at the negotiated rate. Playing component animations
     already keep frame requests alive through `HasActiveTimeBasedMotion`
     (`src/core/component_runtime.cpp:4810-4814`, merged in `f00a66c`). Idle
     windows must not spin at 60 Hz or busy-loop; paint-only animations must
     not force full layout; reduced motion completes immediately; no
     steady-state per-frame allocation growth or per-frame ABI/Go
     synchronization.
   - **New performance workloads.** Add bench/test coverage for overlay/layer
     open/close/reposition/dismiss, composite/roving focus/typeahead, virtual
     list/tree/grid scroll and focus recycling, presence enter/exit
     interruption, animation frame scheduling, text-heavy pages and idle
     frames; emit JSON artifacts with p50/p95/p99/max/mean and allocation
     counts.

3. **Visual quality gates (core and kit responsibility, never demo).**
   - Deterministic software goldens are the reference, plus GPU outputs for the
     same scenes as additional evidence (not a replacement). No third-party
     renderer is an oracle; offline Chromium reference crops are allowed only
     offline.
   - Matrix: 1x/1.25x/1.5x/2x DPI, explicit light/dark/high-contrast palettes,
     comfortable/compact density, LTR/RTL (when the kit supports RTL), and
     normal/hover/pressed/focus-visible/invalid/disabled/selected states; 1 px
     borders, radii and strokes; shadows and ambient elevation; gradients,
     blur, clips and anti-aliased curves; text fallback, baselines, letter
     spacing, subpixel positioning, CJK/Latin/emoji mixing; icon optical
     alignment and contrast.
   - Required evidence for renderer or visual changes: deterministic scene,
     software output and GPU output where available, offline Chromium reference
     crop, max/mean channel error and mismatch/region metrics, diff artifact,
     tree dump, frame stats, benchmark, and real-window screenshot/input replay
     on the affected physical platform. Golden tolerances may not be weakened
     to pass; failures produce readable actual/diff artifacts and block the
     change.
   - Software and GPU visual consistency plus damage/tile composition must
     match full-frame output within documented tolerances; real-device testing
     is required, and emulators, headless software rendering or CI-only runs do
     not count as real-device evidence.

4. **Evidence and release discipline.**
   - Every gate run records the exact command, exit code, environment, run ID
     and artifact path. Skipped or unavailable evidence is reported explicitly,
     never as a pass. CI must not weaken or remove tests to go green.
   - wenyi changes require all 14 CI jobs green plus the main-push CI run
     green, with applicable ABI, performance and visual gates for the touched
     scope; the acceptance registry and `tools/check_acceptance.py` stay valid,
     and strict mode stays honest about release blockers.
   - go-wenyi and go-wenyi-fluent use full local gates with the rebuilt
     `libwenyi.dll`, golden and benchmark evidence, and downstream local
     regression; no merged PR with red or missing evidence.

## Non-goals and prohibited

- Using demo behavior or visual polish as framework performance or visual
  evidence.
- Adding sleeps, caches, frame pacing, custom present loops or dirty/damage
  shortcuts to demos or clients as a substitute for core fixes.
- Hardcoding VSYNC or refresh rate, or blocking GPU readback in production
  paths.
- Declaring a gate passed without command, exit-code and artifact evidence.

## Consequences

- Demos remain minimal, honest capability probes; framework and component
  defects surface and are fixed in the owning layer.
- Performance and visual quality become regression-gated, reproducible
  properties across software, Vulkan, D3D12 and future platforms, with explicit
  budgets and evidence bundles.
