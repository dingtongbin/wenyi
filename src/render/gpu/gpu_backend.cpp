// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/render_backend.h"

#include <cstring>
#include <mutex>

#include "render/gpu/gpu_driver.h"
#include "render/gpu/gpu_renderer.h"

#if defined(WY_HAVE_SDL_GPU)
#include "render/gpu/gpu_internal.h"
#endif

namespace wenyi::gpu {

GpuDriver NormalizeDriver(const char* requested, bool* known) {
  if (requested == nullptr || requested[0] == '\0' || std::strcmp(requested, "vulkan") == 0) {
    *known = true;
    return GpuDriver::kVulkan;
  }
  if (std::strcmp(requested, "d3d12") == 0 || std::strcmp(requested, "direct3d12") == 0) {
#if defined(_WIN32)
    *known = true;
    return GpuDriver::kD3D12;
#else
    *known = false;
    return GpuDriver::kVulkan;
#endif
  }
  *known = false;
  return GpuDriver::kVulkan;
}

}  // namespace wenyi::gpu

namespace wenyi {

bool GpuBackendAvailableFor(const char* requested_driver) {
#if defined(WY_HAVE_SDL_GPU)
  gpu::GpuState& state = gpu::State();
  std::lock_guard<std::mutex> lock(state.mutex);
  return gpu::PrepareDevice(state, requested_driver);
#else
  (void)requested_driver;
  return false;
#endif
}

namespace {

std::mutex g_gpu_backend_lifecycle_mutex;
int g_active_gpu_backends = 0;

class GpuRenderBackend final : public RenderBackend {
 public:
  GpuRenderBackend() {
    std::lock_guard<std::mutex> lock(g_gpu_backend_lifecycle_mutex);
    ++g_active_gpu_backends;
  }
  ~GpuRenderBackend() override {
    // The GPU device, its pipelines and static resources are process-wide and
    // stay warm for a later context. Closing the last context only releases
    // rebuildable per-context/cache/surface resources so repeated window or
    // context creation does not pay device creation and pipeline compilation
    // again. Serializing this transition under one lifecycle lock prevents a
    // new context from racing the cleanup.
    std::lock_guard<std::mutex> lock(g_gpu_backend_lifecycle_mutex);
    --g_active_gpu_backends;
    if (g_active_gpu_backends == 0) {
      ReleaseGpuContextResources();
    }
  }

  RenderBackendKind kind() const override { return RenderBackendKind::kGpu; }
  bool available() const override { return GpuAvailable(); }
  bool available_for(const char* config) const override { return GpuBackendAvailableFor(config); }
  const char* driver() const override { return GpuDriverLabel(); }
  const char* adapter() const override { return "wenyi 2D GPU pipeline"; }
  uint32_t capabilities() const override {
    return WY_RENDER_CAP_2D | WY_RENDER_CAP_PATH_FILL | WY_RENDER_CAP_PATH_STROKE |
           WY_RENDER_CAP_GRADIENT | WY_RENDER_CAP_CLIP | WY_RENDER_CAP_LAYER | WY_RENDER_CAP_BLUR |
           WY_RENDER_CAP_SHADOW | WY_RENDER_CAP_IMAGE | WY_RENDER_CAP_TEXT | WY_RENDER_CAP_VIEW3D |
           WY_RENDER_CAP_PRESENT;
  }
  bool render(wy_context* ctx, const FrameSnapshot& frame, Image* out) override {
    return RenderGpu(ctx, frame, out);
  }
  bool supports_present_mode(wy_context* ctx, const SurfaceNative& surface,
                             int32_t present_mode) override {
    return GpuSupportsPresentMode(ctx, surface.window, present_mode);
  }
  bool attach_surface(wy_context* ctx, const SurfaceNative& surface) override {
    return GpuAttachSurface(ctx, surface.window, surface.present_mode);
  }
  void detach_surface(wy_context* ctx, void* window) override { GpuDetachSurface(ctx, window); }
  bool present(wy_context* ctx, const FrameSnapshot& frame, const SurfaceNative& surface) override {
    return GpuPresent(ctx, frame, surface.window, surface.present_mode,
                      surface.max_frames_in_flight);
  }
};

}  // namespace

std::unique_ptr<RenderBackend> CreateGpuBackend() { return std::make_unique<GpuRenderBackend>(); }

}  // namespace wenyi
