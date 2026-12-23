# Diagnostics and tools

Release version: **0.1.0**.

Diagnostics is a separate optional tier in `include/wenyi/wenyi_diagnostics.h`.
It is intended for tests, developer tools, inspectors and external AI tooling.
It is not required for normal application UI composition and is not part of a
business-language binding's core surface unless that project wants tooling
support.

## 1. Diagnostics C ABI

The diagnostics tier uses the unified wenyi ABI version and exposes:

- ABI/schema version and capability queries;
- core snapshots: scene, style, layout, display list, focus, hover, scroll,
  hit-test, input, accessibility, window, DPI, present, performance, memory,
  threads, errors, automation, overlay and motion;
- application-runtime snapshots: stores, selectors, bindings, components,
  pages, router, windows, messages and tasks;
- semantic automation query/invoke over the normal component action path;
- deterministic condition-based waits and settle checks;
- owner-thread debug control: pause/resume, frame/event/message/task steps,
  breakpoints and watches;
- deterministic replay/recording helpers and JSONL commands;
- structured diffs and image comparisons;
- redacted diagnostic bundles and crash context helpers;
- debug-session lease/takeover support for tooling.

All queries are non-mutating and owner-thread serviced. Snapshot documents carry
schema and kind identifiers, bounded sizes, unavailable markers where data is
not measured, and redaction metadata. The `overlay` core category
(`WY_DIAG_CORE_OVERLAY = 18`) projects the live layer stack: `layer_count`,
`scroll_lock_depth`, `topmost`/`top_interactive`/`top_trapping`/`top_scroll_lock`
handles and a bounded `layers` array with component/type, flags, open order,
z-index, rank, dismissal policy/reason, focus-restore targets, strict-redacted
debug names and Popup placement records. Debug control accepts `"category":
"overlay"` through the same snapshot command path; there is no second debug
store.

The `a11y` core snapshot (`WY_DIAG_CORE_A11Y`) includes each node's relation
handles (`labelled_by`, `described_by`, `controls`, `owns`,
`active_descendant`) in addition to numeric `flags` (including the new
`HAS_POPUP`/`MODAL`/`REQUIRED`/`INVALID` bits), role, name, description,
value, bounds and focus state; `wy_context_dump_a11y` emits the same relation
fields. Relation handles are numeric component handles only (no pointers or
platform objects).

The `motion` core category (`WY_DIAG_CORE_MOTION = 19`) exposes frame-need and
active motion state: `needs_frame`, `frame_reasons` (`dirty`, `frame_requested`,
`animations`, `style_transitions`, `presence`, `caret`, `scroll_fling`,
`extension_motion`, `other` and aggregate `bits`), bounded `animations`
(`count` plus `id`, `target`, `state`, `current_time_ms`, `duration_ms`,
`iteration` items for live active animation handles whose target node still
exists; `frame_reasons.animations` is true only while such a handle is playing),
bounded `style_transitions` (`count` and live active `targets`), and bounded
`presence` (`count` plus component, phase, `elapsed_ms`, `enter_ms`, `exit_ms`,
`hide_on_exit`, `reduced_motion` items for active entering/exiting components).
Lists are capped at the shared snapshot item limit and set
`truncated` when more entries exist; motion records contain no text and remain
safe under strict redaction. Identical `wy_context_frame` delta sequences
produce identical presence state and motion data, enabling deterministic
replay. Debug control accepts `"category":"motion"` through the same snapshot
command path.

The `performance` core snapshot (`WY_DIAG_CORE_PERFORMANCE`) reports the last
frame's capability-gated stages/counters plus bounded retained-window
percentiles. Frame history has capacity 256 samples recorded once per committed
frame; present history has capacity 256 samples recorded on successful presents
(including window presents through the shared scene context). The `percentiles`
object reports `available`, `bounded`, `ordering: "oldest-to-newest"`,
`sample_count`, `capacity`, `dropped`, `truncated`, and nearest-rank
p50/p95/p99/max/mean values (`p50_us`, `p95_us`, `p99_us`, `max_us`,
`mean_us`) for frame commit time, with matching `frame`, `present`, and
`stages` summaries (`layout`, `paint`, `raster`, `encode`, `submit`,
`present_wait`, `gpu_wait`, `command_acquire`, `gpu`). Stage summaries are
available only when at least one retained sample carries the corresponding
`WY_TIMING_CAP_*` (or `gpu_timing_valid`) bit; otherwise they carry an explicit
unavailable reason (`capability-clear`, `no-present-history`, or
`no-frame-history` before the first commit). Idle frames do not record samples.
The snapshot is a read-only projection: querying it does not mutate history.
The `memory` category adds bounded `frame_history` sample counters
(`capacity`, `frame_samples`, `frame_dropped`, `present_samples`,
`present_dropped`) while retaining explicit `heap_allocations` and
`leak_tracking` unavailable markers. `wenyi_bench_idle` measures fixed-time
clean idle windows and reports per-window-average call latency
(`phases.window_avg_call`, `latency_metric: "window-average-call-latency"`:
each sample is `elapsed_us / calls` for one fixed window, not an individual
call latency), sample CPU percentiles, allocations, committed-frame delta and
an explicit wakeup unavailable marker for the headless fast-path loop.
`wy_context_wait_idle` blocks on native events or wake hints and bounds sleeps
to pending timed-task deadlines (and a 50 ms inspector polling bound only while
an inspector pipe is attached). A clean idle application with no timers or
inspector performs no periodic 60 Hz frame or wake loop; active motion frames
pace through the negotiated present mode/max_fps path instead. The `wait_path`
object in `idle.json` separately records a deterministic blocking-fake-adapter
wait (`context_frame_calls`, `wait_calls`, `wait_timeouts`, `wake_hints`,
`last_wait_timeout_ms`, committed-frame delta and allocations); it does not
claim an OS-native wakeup counter.

## 2. Schemas

Public machine-readable schemas are in `schemas/`:

```text
schemas/component.schema.json
schemas/wenyi.core.snapshot.v1.schema.json
schemas/wenyi.runtime.snapshot.v1.schema.json
schemas/wenyi.automation.v1.schema.json
schemas/wenyi.debug.v1.schema.json
schemas/wenyi.diff.v1.schema.json
schemas/wenyi.bundle.v1.schema.json
schemas/wenyi.mcp.v1.schema.json
```

The JSON schema and debug protocol versions are independent format versions;
they are not the wenyi release/ABI version. Consumers should read the
schema/version fields from each document instead of assuming an undocumented
field set.

## 3. Headless snapshots and capture

Tools and tests can use a headless `wy_context` with a deterministic window size,
renderer selection and event injection. The diagnostics tools produce JSON
snapshots, BMP/PNG captures, logical tree dumps, display lists, event logs,
frame statistics and bundles.

`wy_context_dump_tree` and `wy_window_dump_tree` keep the compact one-line
tree JSON default. `wy_context_dump_tree_ex` / `wy_window_dump_tree_ex` accept
an optional `wy_tree_dump_desc` (initialized with `wy_tree_dump_desc_init`):

- `WY_TREE_DUMP_PRETTY` indents and wraps the same JSON document; `indent`
  selects 1..16 spaces per level (0 means 2).
- `WY_TREE_DUMP_SUMMARY` emits a concise `"mode":"summary"` document whose
  nodes carry path, kind, debug name, layout, key styles, text and children
  instead of the full style/paint records.
- `node` dumps one subtree by handle; `debug_name` matches exact debug names;
  `debug_name_prefix` matches category prefixes such as `modal.`; `kind_mask`
  restricts matches to `WY_NODE_*` kinds. Matching nodes include their
  descendants. Invalid descriptors, handles, flags, masks or indentation return
  explicit `wy_status` errors.

Public debug CLI:

```sh
./build/dev/wenyi_debug --help
./build/dev/wenyi_debug --selftest --out build/debug/selftest
```

The command language is versioned JSONL. Responses have a schema, request ID,
status and result structure. Use the schemas in `schemas/` for machine parsing.

## 4. Replay, control and waits

The diagnostics protocol supports deterministic input/replay, pause/resume and
step commands, breakpoints/watches on stable IDs, state/message/task controls,
condition-based waits and explicit timeout handling. Pointer injection supports
mouse, touch and pen pointer types, non-negative multi-pointer IDs and 0..1
pressure through `wy_context_inject_pointer_ex`; the legacy
`wy_context_inject_pointer` call remains mouse-only with pointer ID 0 and
pressure 0. Replay/recording JSON preserves those pointer fields. Use condition
waits rather than fixed sleeps when driving UI tests or automation.

Stable IDs in snapshots refer to core and runtime objects. A tool should treat
IDs as scoped to the lifetime of their owning context/app and should not assume
an ID is valid after the object is destroyed or the app is recreated.

## 5. Redaction and bundles

Diagnostic output supports secure-text redaction and explicit sensitivity
annotations on runtime values. Strict redaction mode and annotated secrets are
honored by snapshots, bundles and MCP responses. Arbitrary unannotated data
cannot be inferred to be secret; applications should mark sensitive values and
use strict mode where required.

Bundles contain a manifest, JSON snapshots/commands, environment metadata and
optional captures/artifacts with hashes. Native minidumps are never bundled; an
opt-in local crash minidump may be written beside crash context according to
the platform policy.

## 6. External MCP bridge

`tools/wenyi-mcp` is an optional local stdio MCP bridge over the same
diagnostics/automation protocol. It supports observe, control and admin modes,
resources/tools, redaction, audit logging, artifact-root containment and
human-takeover/session gating.

MCP is external tooling. No MCP symbols, state or transport are part of any
wenyi C ABI. It has no network listener; it uses local stdio and explicit
opt-in configuration.

Run `./build/dev/wenyi-mcp --help` for the supported modes, resources, tools and
options. The bridge is not required by applications or language bindings.

## 7. Inspector tools

The source tree includes an inspector console and a real-window GUI frontend
that consume the same diagnostics protocol as the CLI. They are optional tools,
not framework widgets or a separate data source. The human inspector, AI CLI
and MCP bridge must observe the same snapshot/state data.

## 8. Current platform scope

Diagnostics tools are implemented and tested on the current Windows x64
profile. Cross-platform tooling evidence follows the platform support policy;
do not assume diagnostics behavior on an unimplemented platform.
