// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
/*
 * wenyi diagnostics C ABI tier.
 *
 * These entry points produce diagnostic artifacts or deterministic test input.
 * They are intentionally outside the final 201-symbol application ABI:
 * dumps, capture, replay and input injection are tooling/test routes, not the
 * business application contract. Include this header explicitly (or define
 * WY_ENABLE_DIAGNOSTICS before including wenyi.h) when a diagnostic or test
 * consumer needs them.
 *
 * The app tier keeps errors, basic stats, system theme snapshots, clipboard and
 * native dialogs. This header adds no component runtime, term, component theme,
 * IR/QML/TypeScript/Qt-signal or 3D surface.
 */
#pragma once

#include <stdint.h>

#include "wenyi/wenyi.h"

/* The diagnostics ABI uses the unified wenyi version from wenyi.h. The snapshot
 * schema version is shared by core snapshots, runtime snapshots and automation
 * documents; schema and protocol versions are independent format versions. */
#define WY_DIAGNOSTICS_SCHEMA_VERSION 1u

/* Forward declarations only: the core diagnostics tier must stay includable
 * without pulling in the application runtime headers. Including
 * wenyi/wenyi_app.h or wenyi/wenyi_components.h provides the complete types. */
struct wy_app;
struct wy_value;

#ifdef __cplusplus
extern "C" {
#endif

/* Tree/a11y/display-list/font-provider/event dumps. */
WY_API wy_status wy_context_dump_tree(wy_context* ctx, wy_buffer** out);
WY_API wy_status wy_context_dump_font_provider(wy_context* ctx, wy_buffer** out);
WY_API wy_status wy_context_dump_display_list(wy_context* ctx, wy_buffer** out);
WY_API wy_status wy_context_dump_a11y(wy_context* ctx, wy_buffer** out);
WY_API wy_status wy_context_dump_events(wy_context* ctx, wy_buffer** out);
WY_API wy_status wy_window_dump_tree(wy_window* window, wy_buffer** out);
WY_API wy_status wy_window_dump_display_list(wy_window* window, wy_buffer** out);
WY_API wy_status wy_window_dump_a11y(wy_window* window, wy_buffer** out);

/* Optional tree dump formatting and filtering. Zero flags keep the compact
 * one-line JSON format produced by wy_context_dump_tree / wy_window_dump_tree. */
#define WY_TREE_DUMP_PRETTY (1u << 0)
#define WY_TREE_DUMP_SUMMARY (1u << 1)

/* Tree dump descriptor. Pass NULL or a descriptor initialized with
 * wy_tree_dump_desc_init for the default compact full-tree dump; struct_size
 * must be at least WY_TREE_DUMP_DESC_MIN_SIZE. `node` selects one subtree root
 * (0 = scene root). Exact
 * `debug_name` and `debug_name_prefix` filters match UTF-8 debug names and
 * emit each matching node with its descendants; NULL or empty strings mean no
 * filter. When `kind_mask` is nonzero only nodes whose WY_NODE_* kind bit is
 * set match (1u << WY_NODE_BOX, etc.); 0 means all kinds. `indent` is the
 * pretty-print spaces per level; 0 selects 2 and the valid range is 1..16.
 * `flags` accepts only WY_TREE_DUMP_PRETTY and WY_TREE_DUMP_SUMMARY; `reserved`
 * must be zero. Pretty mode preserves the compact document structure. Summary
 * mode emits a "mode":"summary" document with concise node records carrying
 * path, kind, debug_name, layout, key style fields, text and children. */
typedef struct wy_tree_dump_desc {
  uint32_t struct_size;
  uint32_t flags;
  wy_node node;
  const char* debug_name;
  const char* debug_name_prefix;
  uint32_t kind_mask;
  uint32_t indent;
  uint32_t reserved;
} wy_tree_dump_desc;

#define WY_TREE_DUMP_DESC_MIN_SIZE ((uint32_t)sizeof(wy_tree_dump_desc))

static inline void wy_tree_dump_desc_init(wy_tree_dump_desc* desc) {
  if (desc == NULL) {
    return;
  }
  memset(desc, 0, sizeof(*desc));
  desc->struct_size = (uint32_t)sizeof(*desc);
  desc->indent = 2;
}

WY_API wy_status wy_context_dump_tree_ex(wy_context* ctx, const wy_tree_dump_desc* desc,
                                         wy_buffer** out);
WY_API wy_status wy_window_dump_tree_ex(wy_window* window, const wy_tree_dump_desc* desc,
                                        wy_buffer** out);

/* Synchronous capture and image access. */
WY_API wy_status wy_context_capture(wy_context* ctx, wy_image** out);
WY_API wy_status wy_context_capture_bmp(wy_context* ctx, const char* path);
WY_API wy_status wy_window_capture(wy_window* window, wy_image** out);
WY_API wy_status wy_window_capture_bmp(wy_window* window, const char* path);
WY_API const uint8_t* wy_image_data(wy_image* image, uint32_t* width, uint32_t* height,
                                    uint32_t* stride);
WY_API wy_status wy_image_save_bmp(const wy_image* image, const char* path);
WY_API void wy_image_release(wy_image* image);

/* Deterministic event replay and input injection for tests/AI. */
WY_API wy_status wy_context_replay_events(wy_context* ctx, const char* path);
WY_API wy_status wy_context_inject_pointer(wy_context* ctx, int32_t event_type, float x, float y,
                                           uint32_t button);
/* Full pointer injection: pointer_type is a wy_pointer_type value (UNKNOWN, MOUSE,
 * TOUCH or PEN), pointer_id must be non-negative for multi-pointer tests, and
 * pressure is normalized 0..1. The legacy wy_context_inject_pointer call is
 * equivalent to mouse pointer_type, pointer_id 0, pressure 0. */
WY_API wy_status wy_context_inject_pointer_ex(wy_context* ctx, int32_t event_type, float x, float y,
                                              uint32_t button, int32_t pointer_type,
                                              int32_t pointer_id, float pressure);
WY_API wy_status wy_context_inject_key(wy_context* ctx, int32_t event_type, int32_t key,
                                       uint32_t modifiers);
WY_API wy_status wy_context_inject_text(wy_context* ctx, const char* utf8, uint32_t len);
WY_API wy_status wy_context_inject_text_editing(wy_context* ctx, const char* utf8, uint32_t len,
                                                int32_t selection_start, int32_t selection_end,
                                                int32_t composition_start, int32_t composition_end);
WY_API wy_status wy_context_inject_text_candidates(wy_context* ctx, const char* const* candidates,
                                                   uint32_t candidate_count,
                                                   int32_t selected_candidate);
WY_API wy_status wy_context_inject_file_drop(wy_context* ctx, const char* const* paths,
                                             uint32_t path_count, const char* utf8,
                                             uint32_t utf8_len, float x, float y);
/* Deterministic wheel injection. dx/dy use the same browser-compatible
 * convention as platform events: logical-pixel deltas with positive dx to the
 * right and positive dy down. */
WY_API wy_status wy_context_inject_wheel(wy_context* ctx, float x, float y, float dx, float dy,
                                         uint32_t modifiers);
WY_API void wy_context_clear_events(wy_context* ctx);

/* Debug overlay switches. */
WY_API void wy_context_set_debug_flags(wy_context* ctx, uint32_t flags);
WY_API uint32_t wy_context_get_debug_flags(wy_context* ctx);

/* -------------------------------------------------------------------------
 * Versioned diagnostic data plane (schema 1)
 *
 * Snapshot queries are owner-thread, read-only queries over the live core or
 * application runtime. They do not commit frames, run layout/paint, evaluate
 * selectors, mutate routing/store state or create a debug-only shadow tree.
 * Every document is a JSON object with "schema", "schema_version", "kind",
 * "category", "available", "truncated" and "data". Unavailable data is an
 * explicit marker, never a fabricated zero.
 *
 * Output is bounded (see wy_diagnostics_info_json) and UTF-8/JSON-safe.
 * Secure text is redacted. No pointer or OS/GPU handle is emitted.
 * ------------------------------------------------------------------------- */

typedef enum wy_diag_core_category {
  WY_DIAG_CORE_SCENE = 0,
  WY_DIAG_CORE_STYLE = 1,
  WY_DIAG_CORE_LAYOUT = 2,
  WY_DIAG_CORE_DISPLAY = 3,
  WY_DIAG_CORE_FOCUS = 4,
  WY_DIAG_CORE_HOVER = 5,
  WY_DIAG_CORE_SCROLL = 6,
  WY_DIAG_CORE_HIT_TEST = 7,
  WY_DIAG_CORE_INPUT = 8,
  WY_DIAG_CORE_A11Y = 9,
  WY_DIAG_CORE_WINDOW = 10,
  WY_DIAG_CORE_DPI = 11,
  WY_DIAG_CORE_PRESENT = 12,
  WY_DIAG_CORE_PERFORMANCE = 13,
  WY_DIAG_CORE_MEMORY = 14,
  WY_DIAG_CORE_THREADS = 15,
  WY_DIAG_CORE_ERRORS = 16,
  WY_DIAG_CORE_AUTOMATION = 17,
  /* Overlay layer stack, open/z order, placement, focus restore and dismissal. */
  WY_DIAG_CORE_OVERLAY = 18,
  /* Frame-need reasons, active animation/transition/presence motion. */
  WY_DIAG_CORE_MOTION = 19
} wy_diag_core_category;

typedef enum wy_diag_runtime_category {
  WY_DIAG_RUNTIME_STORES = 0,
  WY_DIAG_RUNTIME_SELECTORS = 1,
  WY_DIAG_RUNTIME_BINDINGS = 2,
  WY_DIAG_RUNTIME_COMPONENTS = 3,
  WY_DIAG_RUNTIME_PAGES = 4,
  WY_DIAG_RUNTIME_ROUTER = 5,
  WY_DIAG_RUNTIME_WINDOWS = 6,
  WY_DIAG_RUNTIME_MESSAGES = 7,
  WY_DIAG_RUNTIME_TASKS = 8
} wy_diag_runtime_category;

typedef enum wy_diag_wait_condition {
  /* Everything the runtime can settle synchronously: layout, retained frame,
   * transaction notification, route transition, message queue and task
   * queue. */
  WY_DIAG_WAIT_SETTLED = 0,
  WY_DIAG_WAIT_LAYOUT = 1,
  WY_DIAG_WAIT_PAINT = 2,
  WY_DIAG_WAIT_TRANSACTION = 3,
  WY_DIAG_WAIT_ROUTE = 4,
  WY_DIAG_WAIT_MESSAGES = 5,
  WY_DIAG_WAIT_TASKS = 6,
  WY_DIAG_WAIT_PREDICATE = 7
} wy_diag_wait_condition;

/* Semantic automation lookup. Zero/NULL fields are wildcards. `role` is matched
 * case-insensitively against the normalized role (for example "button",
 * "text_input", "list_item") or the component type name. `name` is an exact
 * UTF-8 match. `limit` 0 uses the diagnostics item limit. Results are ordered by
 * node ID. */
typedef struct wy_automation_query_desc {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  const char* automation_id;
  const char* role;
  const char* name;
  uint32_t limit;
  uint32_t reserved;
} wy_automation_query_desc;

#define WY_AUTOMATION_QUERY_DESC_MIN_SIZE ((uint32_t)sizeof(wy_automation_query_desc))

/* Predicate for wy_app_wait_for. Nonzero means the condition is satisfied.
 * Called on the owner thread between bounded pump iterations. */
typedef int32_t(WY_CALL* wy_diag_wait_predicate)(void* user);

WY_API uint32_t wy_diagnostics_schema_version(void);
/* Capabilities, category names, wait conditions, limits and redaction policy. */
WY_API wy_status wy_diagnostics_info_json(wy_buffer** out);

/* One core snapshot category. `flags` is reserved and must be zero. */
WY_API wy_status wy_context_snapshot_json(wy_context* ctx, uint32_t category, uint32_t flags,
                                          wy_buffer** out);
/* Explicit hit-test query. Uses the core hit-test path and the committed layout;
 * it does not change hover, focus, input recording or paint state. */
WY_API wy_status wy_context_hit_test_json(wy_context* ctx, float x, float y, wy_buffer** out);

/* One application-runtime snapshot category. Requires an owner-thread app. */
WY_API wy_status wy_app_snapshot_json(struct wy_app* app, uint32_t category, wy_buffer** out);

/* Semantic automation lookup and control. `action` uses WY_ACTION_* and is
 * delivered through wy_component_invoke, the same action/query/event path used
 * by human input. There is no coordinate-click or raw-handle invocation. */
WY_API wy_status wy_context_automation_query_json(wy_context* ctx,
                                                  const wy_automation_query_desc* query,
                                                  wy_buffer** out);
WY_API wy_status wy_context_automation_invoke_json(wy_context* ctx, const char* automation_id,
                                                   uint32_t action, const struct wy_value* value,
                                                   wy_buffer** out);

/* Condition-based waits. No sleeps are used for synchronization: the call
 * drives commit/pump work until the condition is satisfied or the timeout
 * expires. timeout_ms 0 checks once. WY_ERR_TIMEOUT is returned on timeout;
 * runtime-only conditions on a core context are WY_ERR_UNSUPPORTED. */
WY_API wy_status wy_context_wait_for(wy_context* ctx, uint32_t condition, uint32_t timeout_ms);
WY_API wy_status wy_app_wait_for(struct wy_app* app, uint32_t condition,
                                 wy_diag_wait_predicate predicate, void* user, uint32_t timeout_ms);

/* -------------------------------------------------------------------------
 * Versioned debug control and AI protocol (W5B, protocol schema 1)
 *
 * Control commands are owner-thread JSON documents:
 *
 *   {"schema":"wenyi.debug.command","schema_version":1,"id":1,
 *    "command":"snapshot","kind":"core","category":"scene"}
 *
 * Each call returns exactly one response line/document:
 *
 *   {"schema":"wenyi.debug.response","schema_version":1,"id":1,
 *    "ok":true,"command":"snapshot","status":0,"status_name":"ok",
 *    "result":{...}}
 *
 * Commands never create a second data source: snapshots, automation, waits,
 * input injection, replay, diff and bundle all use the same diagnostics data
 * plane. Control is cooperative and owner-thread serviced. Pausing stops
 * frames, injected input and message/task pumps at a completed-unit boundary;
 * it never interrupts a callback or mutates state from another thread.
 * ------------------------------------------------------------------------- */

#define WY_DEBUG_PROTOCOL_VERSION 1u
#define WY_DEBUG_COMMAND_SCHEMA "wenyi.debug.command"
#define WY_DEBUG_RESPONSE_SCHEMA "wenyi.debug.response"

/* Step kinds accepted by the debug.step command. */
typedef enum wy_debug_step_kind {
  WY_DEBUG_STEP_FRAME = 0,
  WY_DEBUG_STEP_EVENT = 1,
  WY_DEBUG_STEP_MESSAGE = 2,
  WY_DEBUG_STEP_TASK = 3,
  WY_DEBUG_STEP_TASK_COMPLETION = 4
} wy_debug_step_kind;

/* Bundle flags. The zero default is the safe policy: store/component string
 * values are redacted, input text in the command log is redacted, a frame
 * capture is included when a retained frame exists, and a replay recording is
 * omitted. Include flags are explicit opt-ins for local troubleshooting. */
#define WY_DIAG_BUNDLE_INCLUDE_STORE_VALUES (1u << 0)
#define WY_DIAG_BUNDLE_NO_CAPTURE (1u << 1)
#define WY_DIAG_BUNDLE_INCLUDE_INPUT_TEXT (1u << 2)
#define WY_DIAG_BUNDLE_INCLUDE_RECORDING (1u << 3)

/* Structured JSON diff descriptor. `before_json`/`after_json` are complete
 * JSON documents (for example schema-1 snapshots). `ignore_paths` is an
 * optional array of JSON-pointer paths; a path ending in a double-star suffix
 * ignores that subtree. Output order is deterministic: object keys sorted,
 * array indices ascending. */
typedef struct wy_diff_desc {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  const char* before_json;
  uint32_t before_size; /* 0 = NUL-terminated */
  const char* after_json;
  uint32_t after_size; /* 0 = NUL-terminated */
  const char* const* ignore_paths;
  uint32_t ignore_count;
  uint32_t reserved;
} wy_diff_desc;

#define WY_DIFF_DESC_MIN_SIZE ((uint32_t)sizeof(wy_diff_desc))

/* Debug control command. Returns one JSON response document (not a line
 * terminator). `size` 0 means NUL-terminated. A NULL context or wrong owner
 * thread is rejected. Runtime commands require an app created on this context;
 * otherwise the response is an explicit ok:false "no-app" error. */
WY_API wy_status wy_context_debug_command_json(wy_context* ctx, const char* command_json,
                                               uint32_t size, wy_buffer** out);
/* Same protocol rooted at a public application runtime. Core snapshots use the
 * runtime context when one exists. */
WY_API wy_status wy_app_debug_command_json(struct wy_app* app, const char* command_json,
                                           uint32_t size, wy_buffer** out);

/* Deterministic replay of a JSONL command stream. Legacy input records use the
 * existing {"type":N,...} event format; control records use
 * {"record":"frame","dt":...}, {"record":"commit","flags":...} and the
 * observed boundary markers {"record":"message",...}/{"record":"task",...}.
 * `size` 0 means NUL-terminated. `flags` is reserved and must be zero. The
 * result document reports counts and errors. */
WY_API wy_status wy_context_replay_jsonl(wy_context* ctx, const char* jsonl, uint32_t size,
                                         uint32_t flags, wy_buffer** out);

/* Generic bounded JSON diff (schema 1). */
WY_API wy_status wy_diagnostics_diff_json(const wy_diff_desc* desc, wy_buffer** out);
/* Pixel diff of two RGBA captures. `tolerance` is the maximum per-channel
 * absolute error counted as equal (0..255). */
WY_API wy_status wy_image_diff_json(wy_image* before, wy_image* after, uint32_t tolerance,
                                    wy_buffer** out);
/* File-based capture compare for the AI CLI and CI. Supports uncompressed
 * 24/32-bit Windows BMP files (the capture format). */
WY_API wy_status wy_diagnostics_bmp_diff_json(const char* before_path, const char* after_path,
                                              uint32_t tolerance, wy_buffer** out);

/* Native stack context for the calling thread. Stack frames contain
 * module-relative addresses and module base names only; no symbol names are
 * fabricated and no pointer, full module path or OS/GPU handle is emitted.
 * Implementations without a supported native unwind return an explicit
 * available:false document. */
WY_API wy_status wy_diagnostics_stack_json(uint32_t max_frames, wy_buffer** out);

/* Structured error context linking the last core/runtime error to stable IDs,
 * environment and a native stack. `app` may be NULL. */
WY_API wy_status wy_diagnostics_error_context_json(wy_context* ctx, struct wy_app* app,
                                                   wy_buffer** out);

/* Writes a bounded, redacted diagnostic bundle to `directory` and returns a
 * manifest document. Artifact names are generated (never caller-controlled).
 * The directory must be writable; files are overwritten. */
WY_API wy_status wy_diagnostics_bundle_write(wy_context* ctx, struct wy_app* app,
                                             const char* directory, uint32_t flags,
                                             wy_buffer** out);

/* -------------------------------------------------------------------------
 * Additional diagnostics controls
 * ------------------------------------------------------------------------- */

/* Snapshot flags for wy_context_snapshot_json / wy_app_snapshot_json_ex.
 * Strict redaction redacts all application-authored runtime value payloads
 * (stores/selectors/bindings/components/pages/messages) in addition to secure
 * text and explicitly annotated secret values. Structural IDs, kinds, counts
 * and control/inspect IDs remain available so tooling parity is preserved. */
#define WY_DIAG_SNAPSHOT_STRICT_REDACTION (1u << 0)

/* Runtime/application snapshot with explicit flags. The legacy
 * wy_app_snapshot_json function is equivalent to flags == 0. */
WY_API wy_status wy_app_snapshot_json_ex(struct wy_app* app, uint32_t category, uint32_t flags,
                                         wy_buffer** out);
#define WY_DIAG_BUNDLE_STRICT_REDACTION (1u << 4)

/* Context-wide live redaction mode. Accepted when attaching an app or when
 * serializing runtime snapshots through the debug command protocol. */
#define WY_DIAG_REDACTION_DEFAULT 0u
#define WY_DIAG_REDACTION_STRICT 1u
WY_API wy_status wy_diagnostics_set_redaction_mode(wy_context* ctx, uint32_t mode);
WY_API wy_status wy_diagnostics_get_redaction_mode(wy_context* ctx, uint32_t* out_mode);

/* Explicit value sensitivity annotation. Annotated values are redacted
 * automatically in live snapshots, checkpoints, debug watches, bundles and
 * external tooling responses, and are refused by checkpoint restore.
 * Unannotated arbitrary application data cannot be inferred or classified
 * heuristically. */
#define WY_DIAG_SENSITIVE_STORE_FIELD 0u
#define WY_DIAG_SENSITIVE_SELECTOR 1u
#define WY_DIAG_SENSITIVE_BINDING 2u
#define WY_DIAG_SENSITIVE_COMPONENT_PROP 3u
#define WY_DIAG_SENSITIVE_COMPONENT_STATE 4u
#define WY_DIAG_SENSITIVE_COMPONENT_CONTEXT 5u
WY_API wy_status wy_diagnostics_set_value_sensitivity(struct wy_app* app, uint32_t target,
                                                      uint64_t id, uint64_t key, uint32_t secret);

/* Native crash context and optional installed Windows unhandled-exception
 * handler. The handler writes a bounded, redacted JSON document named
 * crash.json into `directory` without raw pointers, full user/module paths or
 * OS/GPU handles. Directory must be non-empty and writable; installation is
 * process-wide and opt-in. Non-Windows builds return WY_ERR_UNSUPPORTED. */
typedef struct wy_diag_crash_info {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  int32_t code;
  uint32_t thread_id;
  uint64_t address; /* formatted as module basename + offset only */
  uint32_t max_frames;
  uint32_t reserved;
} wy_diag_crash_info;

#define WY_DIAG_CRASH_INFO_MIN_SIZE ((uint32_t)sizeof(wy_diag_crash_info))

WY_API wy_status wy_diagnostics_install_crash_handler(const char* directory, uint32_t flags);
WY_API wy_status wy_diagnostics_uninstall_crash_handler(void);
WY_API wy_status wy_diagnostics_crash_context_json(const wy_diag_crash_info* info, wy_buffer** out);

#ifdef __cplusplus
} /* extern "C" */
#endif
