# Platform status

Release version: **0.1.0**.

## Current implementation

| Platform | Status | Notes |
| --- | --- | --- |
| Windows x64 | Supported | Built with CMake/Ninja and MSYS2 UCRT64; SDL3 window/GPU path, software path, Win32 input/IME, UIA accessibility, multi-window and custom chrome |
| Linux | Not implemented | Planned support-plan row; no platform adapter or runtime verification yet |
| macOS | Not implemented | Planned support-plan row; no Cocoa adapter or Metal 2D backend yet |
| Android | Partial | SDL3 Android host and `PlatformKind::kAndroid` adapter build as `libwenyi.so` (arm64-v8a/x86_64); debug APK and emulator-only GPU/Vulkan + software fallback evidence for touch, back, focus/background/suspend/restore lifecycle and rotation. Not a pass: real-device, AccessibilityNodeInfo, IME composition/candidates, safe-area insets, Android font corpus, release signing/AAB, CI and performance evidence remain open. See `platform/android/README.md` |
| iOS | Not implemented | Planned support-plan row |
| HarmonyOS | Not implemented | Planned support-plan row |

The C ABI is designed to be platform-neutral, but source or ABI design does not
mean a platform adapter exists or has been verified. Do not claim that an
application is portable to another platform until its adapter, renderer,
packaging and tests are implemented and verified on real hardware.

## Platform architecture

wenyi separates the application ABI from platform and render backend adapters:

```text
application / language binding
        |
   public C ABI (wenyi.h, wenyi_components.h, wenyi_app.h)
        |
core GUI, application runtime and diagnostics
        |
platform adapter tier             render backend tier
(wenyi_platform.h)                (wenyi_backend.h)
```

Platform and render backend adapter headers are for implementers of embedding
or backend layers, not for application-language bindings.

Generic window backdrop support is reported per selected adapter through
`wy_info.window_backdrop_capabilities` and per window through
`wy_window_metrics.backdrop` (fields `WY_WINDOW_BACKDROP_BLUR`, `TINT`,
`NOISE`, `DESATURATE`). Adapters opt in with the
`WY_PLATFORM_CAPABILITY_WINDOW_BACKDROP` capability and its query/apply
callbacks. Unsupported fields, failed native application and OS high-contrast
mode use the deterministic opaque `fallback_color` composited under the scene
instead of native desktop-behind reading; entering high contrast disables an
already-applied native backdrop and leaving it reapplies the supported fields.
Zero-`struct_size` legacy 392-byte platform adapters are copied only through
the legacy layout and normalize the appended backdrop callbacks to null.
Kit-specific material names remain outside wenyi.

## Current Windows profile

The current Windows profile includes:

- software 2D rendering and Vulkan/D3D12 2D through SDL3 GPU;
- Win32 window lifecycle, input, IME, clipboard, drag and drop, native dialogs;
- per-monitor DPI, page zoom/pinch model, multi-window and custom titlebar
  chrome;
- UIA accessibility bridge for framework windows;
- Windows x64 install/consumer package verification.

Support depends on the host GPU/display capabilities. For example, explicit
HDR/P3 output requests fail with `WY_ERR_UNSUPPORTED` when the host/backend
cannot provide them.

## Android partial profile

The Android implementation lives in the SDL3 adapter plus the internal Android
profile under `src/adapters/android/` and the Gradle host under
`platform/android/`. It is compiled with the `android` (arm64-v8a) and
`android-x86_64` CMake presets against an external SDL3 source tree. The
adapter reports id `android` and `PlatformKind::kAndroid`, traps the system back
button as Escape, maps SDL's queued focus/minimized/restored/quit and
orientation-resize events, advertises touch/multi-pointer/pressure/pen/gesture
input plus clipboard/dialog/system-theme services, and exposes the Android
`/system/fonts` fallback candidates. Custom chrome, window parenting/modal,
live resize, cursor shapes, pointer capture and drag/drop are unavailable on
Android.

Accessibility is an explicit not-wired contract: `a11y_available()` is false and
attach returns unsupported until a Java `AccessibilityNodeProvider`/JNI bridge
exists. Safe-area insets are exposed by SDL3 but not yet represented in the
frozen public app C ABI. The emulator-only build/run evidence, exact commands
and remaining blockers are in `platform/android/README.md`; Android stays
`partial` until the full platform row is evidenced.

## Future platform work

Future platform adapters must implement the same public ABI semantics,
dependency policy, diagnostics behavior and test standards. Platform coverage
will be documented with real adapter, renderer, IME, accessibility, packaging and
device evidence before it is listed as supported.
