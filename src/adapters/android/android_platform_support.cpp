// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "adapters/android/android_platform_support.h"

namespace wenyi::android {

SdlTargetIdentity SdlTargetIdentityFor(bool android_target) {
  if (android_target) {
    return SdlTargetIdentity{"android", PlatformKind::kAndroid};
  }
  return SdlTargetIdentity{"sdl3", PlatformKind::kSdl3};
}

const AndroidPlatformPolicy& AndroidPlatformPolicyForTarget() {
  static constexpr AndroidPlatformPolicy policy{
      .window_coordinates_are_pixels = true,
      .custom_chrome = false,
      .window_parenting = false,
      .window_modal = false,
      .live_resize = false,
      .cursor = false,
      .pointer_capture = false,
      // SDL3 Android exposes a window framebuffer through its 2D renderer
      // texture path (GLES/Vulkan/GPU), so CPU frames present through the same
      // adapter path as desktop software-present.
      .software_present = true,
      // AccessibilityNodeInfo requires a Java provider plus JNI handshake; it
      // is intentionally reported unavailable until that bridge exists.
      .a11y_available = false,
      // Trap the system back button so SDL delivers AKEYCODE_BACK as a key
      // event instead of finishing the Activity without app navigation.
      .trap_back_button = true,
      .input_capabilities = WY_INPUT_CAP_POINTER | WY_INPUT_CAP_MULTI_POINTER |
                            WY_INPUT_CAP_PRESSURE | WY_INPUT_CAP_TOUCH | WY_INPUT_CAP_PEN |
                            WY_INPUT_CAP_GESTURE,
      .service_capabilities = WY_SERVICE_CAP_CLIPBOARD_TEXT | WY_SERVICE_CAP_DIALOG_OPEN |
                              WY_SERVICE_CAP_DIALOG_SAVE | WY_SERVICE_CAP_DIALOG_MESSAGE |
                              WY_SERVICE_CAP_SYSTEM_THEME,
  };
  return policy;
}

const AccessibilityBridgeStatus& AndroidAccessibilityBridgeStatus() {
  static constexpr AccessibilityBridgeStatus status{
      .state = AccessibilityBridgeState::kNotWired,
      .java_bridge_present = false,
      .reason =
          "Android AccessibilityNodeInfo bridge is not wired: no Java AccessibilityNodeProvider "
          "or JNI provider is linked in this build; a11y attach returns unsupported.",
  };
  return status;
}

bool AndroidAccessibilityBridgeAvailable() {
  return AndroidAccessibilityBridgeStatus().state != AccessibilityBridgeState::kNotWired &&
         AndroidAccessibilityBridgeStatus().java_bridge_present;
}

bool AndroidAccessibilityBridgeAttach(void** bridge) {
  if (bridge != nullptr) {
    *bridge = nullptr;
  }
  return AndroidAccessibilityBridgeAvailable();
}

void AndroidAccessibilityBridgeDetach(void* bridge) { (void)bridge; }

bool AndroidAccessibilityBridgeSync(void* bridge) {
  (void)bridge;
  return false;
}

}  // namespace wenyi::android
