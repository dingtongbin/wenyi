// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Shared public-API end-to-end probe scene for view3d type 26 and MediaView
// type 29. Used by the desktop CLI probe and the Android SDLActivity probe.
#pragma once

#include <cstdint>
#include <string>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace wenyi_e2e {

using LogFn = void (*)(void* user, const char* line);

struct ProbeState {
  wy_context* ctx = nullptr;
  wy_window* window = nullptr;
  wy_component view3d = 0;
  wy_component media = 0;
  wy_component status_text = 0;
  wy_mesh mesh = 0;
  wy_material material = 0;
  wy_instance instance = 0;
  wy_subscription media_subscription = 0;
  wy_subscription picked_subscription = 0;
  wy_rect view3d_rect = {};
  wy_rect media_rect = {};
  wy_rect status_rect = {};
  int passed = 0;
  int failed = 0;
  int picked_events = 0;
  int media_state_events = 0;
  int media_metadata_events = 0;
  int media_backend_unavailable_events = 0;
  int64_t media_last_backend_unavailable = 0;
  uint64_t last_picked_instance = 0;
  int64_t media_last_state = -1;
  std::string media_banner;
  uint32_t present_requests = 0;
  uint32_t present_frames_before = 0;
  uint32_t present_readbacks_before = 0;
  uint32_t software_presents_before = 0;
  LogFn log = nullptr;
  void* log_user = nullptr;
};

void ProbeSetLog(ProbeState* probe, LogFn fn, void* user);
void ProbeLog(ProbeState* probe, const char* fmt, ...);
bool ProbeCheck(ProbeState* probe, bool condition, const char* name);
bool ProbeCheckDetail(ProbeState* probe, bool condition, const char* name, const char* detail);

bool ProbeSetEnv(const char* name, const char* value);
bool ProbeUnsetEnv(const char* name);

// Exercises a missing external media core first (loader failure is not cached)
// and leaves WENYI_MEDIA_CORE unset so default library discovery is verified.
bool ProbeRunUnavailableCoreChecks(ProbeState* probe);

// Creates the View3D + MediaView scene on the context root using the current
// window/context logical size. reserve_status_strip leaves a bottom status text
// node for the Android interactive probe.
bool ProbeBuildScene(ProbeState* probe, bool reserve_status_strip);

// Runs the deterministic scripted checks: initial render, View3D pick/input,
// MediaView playback/frame/seek/controls/keyboard/stop, final frame, tree and
// stats. When present is true calls wy_context_present after every commit.
bool ProbeRunSceneChecks(ProbeState* probe, bool present, const char* out_dir,
                         bool log_full_tree);

// Writes one BMP capture into out_dir (when non-null) and logs a deterministic
// capture summary line.
bool ProbeCaptureBmp(ProbeState* probe, const char* tag, const char* out_dir);

// Logs physical input hints for touch automation using current window metrics.
void ProbeLogInputHints(ProbeState* probe);

void ProbeDestroyScene(ProbeState* probe);

}  // namespace wenyi_e2e
