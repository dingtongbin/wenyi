# Platform status

Release version: **0.1.0**.

## Current implementation

| Platform | Status | Notes |
| --- | --- | --- |
| Windows x64 | Supported | Built with CMake/Ninja and MSYS2 UCRT64; SDL3 window/GPU path, software path, Win32 input/IME, UIA accessibility, multi-window and custom chrome |
| Linux | Not implemented | Planned support-plan row; no platform adapter or runtime verification yet |
| macOS | Not implemented | Planned support-plan row; no Cocoa adapter or Metal 2D backend yet |
| Android | Not implemented | Planned support-plan row |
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

## Future platform work

Future platform adapters must implement the same public ABI semantics,
dependency policy, diagnostics behavior and test standards. Platform coverage
will be documented with real adapter, renderer, IME, accessibility, packaging and
device evidence before it is listed as supported.
