// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Cooperative owner-thread debug control state. It is shared by every window
// scene of one application runtime so pause/step/breakpoints apply to the whole
// app. Control takes effect at completed-unit boundaries: frames, events,
// message deliveries, task completions, state commits, route/page/window
// transitions. No callback is interrupted and no snapshot path mutates state.
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include "wenyi/wenyi.h"

struct wy_app;
struct wy_context;

namespace wenyi {

constexpr size_t kDebugMaxBreakpoints = 32;
constexpr size_t kDebugMaxWatches = 32;
constexpr size_t kDebugMaxPendingInputs = 4096;
constexpr size_t kDebugMaxStops = 128;
constexpr size_t kDebugMaxTrace = 256;
constexpr size_t kDebugRecordLimitBytes = 16u * 1024u * 1024u;
constexpr size_t kDebugMaxCommandLog = 256;
constexpr size_t kDebugMaxCommandBytes = 8192;
constexpr size_t kDebugMaxSessions = 16;
constexpr uint32_t kDebugDefaultLeaseMs = 30000;
constexpr uint32_t kDebugMaxLeaseMs = 3600000;
constexpr size_t kDebugMaxSessionIdBytes = 128;

struct DebugSessionLease {
  std::string id;
  uint32_t mode = 0; /* 0 observe, 1 control, 2 admin */
  uint32_t lease_ms = kDebugDefaultLeaseMs;
  std::chrono::steady_clock::time_point expires;
  bool takeover_holder = false;
};

enum class DebugDomain : uint32_t {
  kComponent = 0,
  kPage = 1,
  kRoute = 2,
  kWindow = 3,
  kState = 4,
  kMessage = 5,
  kTask = 6
};

enum class DebugStopReason : uint32_t { kPause = 0, kBreakpoint = 1, kStep = 2 };

enum class DebugConditionSource : uint32_t {
  kFrame = 0,
  kState = 1,
  kSelector = 2,
  kBinding = 3,
  kMessageCount = 4,
  kTaskCount = 5,
  kNodeCount = 6,
  kComponentCount = 7,
  kPageCount = 8,
  kQueuedMessages = 9,
  kQueuedTasks = 10
};

enum class DebugConditionOp : uint32_t {
  kEqual = 0,
  kNotEqual = 1,
  kLess = 2,
  kLessEqual = 3,
  kGreater = 4,
  kGreaterEqual = 5,
  kTruthy = 6,
  kFalsy = 7
};

enum class DebugConditionValueKind : uint32_t { kNumber = 0, kBoolean = 1, kString = 2 };

struct DebugCondition {
  uint32_t source = 0;
  uint64_t id = 0;
  uint64_t key = 0;
  uint32_t op = 0;
  uint32_t value_kind = 0;
  double number = 0.0;
  bool boolean = false;
  std::string text;
};

struct DebugBreakpoint {
  uint64_t id = 0;
  uint32_t domain = 0;
  uint64_t target = 0;
  uint64_t key = 0;
  bool enabled = true;
  uint64_t hits = 0;
  bool has_condition = false;
  DebugCondition condition;
};

struct DebugWatch {
  uint64_t id = 0;
  std::string label;
  bool enabled = true;
  DebugCondition condition;
  uint64_t samples = 0;
  uint64_t hits = 0;
  bool last_valid = false;
  uint32_t last_kind = 3; /* 0 number, 1 boolean, 2 string, 3 missing */
  bool last_boolean = false;
  double last_number = 0.0;
  std::string last_text;
  uint64_t last_frame = 0;
};

struct DebugStop {
  uint64_t sequence = 0;
  uint32_t reason = 0;
  uint32_t domain = 0;
  uint64_t id = 0;
  uint64_t key = 0;
  uint64_t frame = 0;
  uint64_t messages = 0;
  uint64_t tasks = 0;
};

struct DebugTrace {
  uint32_t kind = 0; /* 0 event, 1 message, 2 task, 3 state, 4 route, 5 window */
  uint64_t id = 0;
  uint64_t target = 0;
  uint64_t value = 0;
  uint64_t frame = 0;
};

enum class DebugInputKind : uint32_t {
  kPointer = 0,
  kKey = 1,
  kText = 2,
  kTextEditing = 3,
  kTextCandidates = 4,
  kFileDrop = 5,
  kWheel = 6,
  kDrag = 7
};

struct DebugInput {
  DebugInputKind kind = DebugInputKind::kPointer;
  int32_t event_type = 0;
  float x = 0.0f;
  float y = 0.0f;
  float dx = 0.0f;
  float dy = 0.0f;
  uint32_t button = 0;
  int32_t pointer_type = WY_POINTER_TYPE_MOUSE;
  int32_t pointer_id = 0;
  float pressure = 0.0f;
  uint32_t modifiers = 0;
  int32_t key = 0;
  std::string text;
  int32_t selection_start = 0;
  int32_t selection_end = 0;
  int32_t composition_start = 0;
  int32_t composition_end = 0;
  int32_t selected_candidate = -1;
  std::vector<std::string> candidates;
  std::vector<std::string> paths;
};

struct DebugControl {
  bool enabled = true;
  // Instrumentation is disabled by default. The first owner-thread debug
  // command activates bounded trace/watch/pause bookkeeping; while false the
  // hot-path hooks return before any allocation, callback or counter update.
  bool tracking = false;
  bool paused = false;
  uint32_t pause_reason = 0;
  uint32_t pause_domain = 0;
  uint64_t pause_id = 0;
  uint64_t pause_key = 0;

  uint32_t step_kind = WY_DEBUG_STEP_FRAME;
  uint32_t step_budget = 0;

  uint64_t frame_counter = 0;
  uint64_t event_counter = 0;
  uint64_t message_counter = 0;
  uint64_t task_counter = 0;
  uint64_t state_counter = 0;
  uint64_t route_counter = 0;
  uint64_t window_counter = 0;
  uint64_t total_pause_count = 0;
  uint64_t virtual_time_us = 0;

  uint64_t next_breakpoint = 1;
  uint64_t next_watch = 1;
  uint64_t next_stop = 1;
  std::vector<DebugBreakpoint> breakpoints;
  std::vector<DebugWatch> watches;
  std::deque<DebugInput> pending_inputs;
  std::vector<DebugStop> stops;
  std::vector<DebugTrace> trace;
  bool stops_truncated = false;
  bool trace_truncated = false;

  bool recording = false;
  bool record_truncated = false;
  uint64_t record_lines = 0;
  std::string record_path;
  std::string record_buffer;

  std::vector<std::string> command_log;
  bool command_log_truncated = false;

  /* Framework-level debug-session leases. Observe sessions are shared;
   * control/admin sessions are exclusive. Human takeover revokes control/admin
   * leases and denies non-holder control/admin commands until released or
   * expired. */
  std::vector<DebugSessionLease> sessions;
  bool human_takeover = false;
  std::string takeover_holder;
  uint32_t takeover_lease_ms = 0;
  std::chrono::steady_clock::time_point takeover_expires;
};

DebugControl* DebugControlFor(wy_context* ctx);
const DebugControl* DebugControlFor(const wy_context* ctx);

bool DebugIsPaused(const wy_context* ctx);
bool DebugStepAllowed(const wy_context* ctx, uint32_t kind);
bool DebugConsumeStep(wy_context* ctx, uint32_t kind);
void DebugPause(wy_context* ctx, DebugStopReason reason, DebugDomain domain, uint64_t id,
                uint64_t key);

void DebugAfterEvent(wy_context* ctx, int32_t event_type, wy_node target);
void DebugAfterFrame(wy_context* ctx, double dt);
void DebugAfterMessage(wy_app* app, uint64_t message, uint64_t target, uint64_t sender,
                       uint64_t request);
void DebugAfterTask(wy_app* app, uint64_t task, uint64_t owner);
void DebugAfterState(wy_app* app, uint64_t slice, uint64_t key);
void DebugAfterRoute(wy_app* app, uint64_t route, uint64_t page, uint64_t window);
void DebugAfterPage(wy_app* app, uint64_t page, uint64_t route, uint64_t window, bool active);
void DebugAfterWindow(wy_app* app, uint64_t window, uint32_t action);

// Records the normalized injection command. Secure text is recorded as a
// length-only marker so replay cannot leak it.
void DebugRecordInput(wy_context* ctx, const DebugInput& input);
// Records then either applies the input now or queues it while paused. Returns
// WY_ERR_LIMIT when the bounded pending queue is full.
wy_status DebugSubmitInput(wy_context* ctx, DebugInput&& input);
// Applies exactly one queued input (used by step event).
wy_status DebugApplyQueuedInput(wy_context* ctx, bool* applied);
// The actual injection body; implemented in events.cpp. It never re-checks the
// pause gate and never records replay input again.
wy_status DebugApplyInput(wy_context* ctx, const DebugInput& input);

// One JSON response document for the debug command protocol.
std::string DebugCommandJson(wy_context* ctx, std::string_view command);

// Build/environment/ABI metadata shared by diagnostics info, error contexts and
// bundles. Contains no user path, pointer or process identifier.
std::string DiagnosticsEnvironmentJson();

// Private link between the public application runtime and the context that
// hosts it. The inspector/AI protocol uses it to route runtime snapshots.
void SetContextAppHandle(wy_context* ctx, void* app);

}  // namespace wenyi
