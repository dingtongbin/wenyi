// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <memory>

#include "paint/frame_snapshot.h"

struct wy_context;

namespace wenyi {

struct Image;
struct SurfaceNative {
  void* window = nullptr;
  void* display = nullptr;
  int32_t width = 0;
  int32_t height = 0;
  float scale = 1.0f;
  int32_t present_mode = WY_PRESENT_MODE_DEFAULT;
  uint32_t max_frames_in_flight = 2;
  // Opaque public wy_surface* for external C backends that present through the
  // public handle. Internal backends ignore it.
  void* public_surface = nullptr;
};

enum class RenderBackendKind : uint8_t {
  kSoftware = 0,
  kGpu = 1,
};

// Rendering is an internal strategy boundary. Core owns the scene and frame
// snapshot; a backend owns rasterization/presentation for one immutable frame.
// Backends must not expose SDL/GPU/platform types to core or public headers.
class RenderBackend {
 public:
  RenderBackend() = default;
  RenderBackend(const RenderBackend&) = delete;
  RenderBackend& operator=(const RenderBackend&) = delete;
  virtual ~RenderBackend() = default;

  virtual RenderBackendKind kind() const = 0;
  virtual bool available() const = 0;
  // Checks availability for an explicit backend configuration (for the GPU
  // backend, the requested driver). The default ignores the request.
  virtual bool available_for(const char* config) const {
    (void)config;
    return available();
  }
  virtual const char* driver() const = 0;
  virtual const char* adapter() const = 0;

  // Returns the wy_render_capability bitmask for this backend. Capabilities
  // describe semantic support; surface-negotiated output bits (HDR10) are
  // added by core only while a matching surface is attached.
  virtual uint32_t capabilities() const { return 0; }

  // Returns false when the frame contains a command this backend cannot draw.
  // The caller decides whether software fallback is allowed.
  virtual bool render(wy_context* ctx, const FrameSnapshot& frame, Image* out) = 0;

  // Optional presentation lifecycle. Software backends leave these defaults.
  // A backend that can present accepts DEFAULT plus the modes its device and
  // display expose; unsupported explicit modes must report false/UNSUPPORTED.
  virtual bool supports_present_mode(wy_context* ctx, const SurfaceNative& surface,
                                     int32_t present_mode) {
    (void)ctx;
    (void)surface;
    (void)present_mode;
    return false;
  }
  virtual bool attach_surface(wy_context* ctx, const SurfaceNative& surface) {
    (void)ctx;
    (void)surface;
    return false;
  }
  virtual void detach_surface(wy_context* ctx, void* window) {
    (void)ctx;
    (void)window;
  }
  virtual bool present(wy_context* ctx, const FrameSnapshot& frame, const SurfaceNative& surface) {
    (void)ctx;
    (void)frame;
    (void)surface;
    return false;
  }
};

std::unique_ptr<RenderBackend> CreateSoftwareBackend();
std::unique_ptr<RenderBackend> CreateGpuBackend();

}  // namespace wenyi
