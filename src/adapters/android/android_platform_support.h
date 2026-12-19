// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>

#include "adapters/platform_adapter.h"

namespace wenyi::android {

// Internal identity of the built-in SDL3-backed platform adapter per target.
// On Android the adapter reports id "android" and PlatformKind::kAndroid so
// diagnostics and adapter selection distinguish the mobile host; desktop SDL3
// targets keep "sdl3"/PlatformKind::kSdl3.
struct SdlTargetIdentity {
  const char* id;
  PlatformKind kind;
};

SdlTargetIdentity SdlTargetIdentityFor(bool android_target);

// Capability/policy matrix for the Android SDL3 host. Values are compile-time
// facts about the routes implemented by this adapter and are verified by host
// tests so the Android contract does not drift silently.
struct AndroidPlatformPolicy {
  bool window_coordinates_are_pixels;
  bool custom_chrome;
  bool window_parenting;
  bool window_modal;
  bool live_resize;
  bool cursor;
  bool pointer_capture;
  bool software_present;
  bool a11y_available;
  bool trap_back_button;
  uint32_t input_capabilities;
  uint32_t service_capabilities;
};

const AndroidPlatformPolicy& AndroidPlatformPolicyForTarget();

// Explicit status of the Android AccessibilityNodeInfo bridge. This build does
// not link a Java AccessibilityNodeProvider/JNI bridge, so the adapter reports
// the route as unsupported instead of exposing a fake provider. The attach,
// detach and sync hooks are the contract boundary a future JNI bridge must
// satisfy.
enum class AccessibilityBridgeState : int32_t {
  kNotWired = 0,
};

struct AccessibilityBridgeStatus {
  AccessibilityBridgeState state = AccessibilityBridgeState::kNotWired;
  bool java_bridge_present = false;
  const char* reason = "";
};

const AccessibilityBridgeStatus& AndroidAccessibilityBridgeStatus();
bool AndroidAccessibilityBridgeAvailable();
bool AndroidAccessibilityBridgeAttach(void** bridge);
void AndroidAccessibilityBridgeDetach(void* bridge);
bool AndroidAccessibilityBridgeSync(void* bridge);

}  // namespace wenyi::android
