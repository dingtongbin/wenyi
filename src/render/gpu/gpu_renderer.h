// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "core/internal.h"
#include "paint/frame_snapshot.h"

namespace wenyi::gpu {
struct GpuState;
}

namespace wenyi {
bool GpuPreparePresentLocked(wy_context* ctx, gpu::GpuState& state, void* native_window,
                             int32_t present_mode, uint32_t max_frames_in_flight);

bool GpuAvailable();
// Checks whether the requested driver can be used by the process-wide GPU
// device. A second context that asks for a different driver fails instead of
// destroying the device owned by an existing context.
bool GpuBackendAvailableFor(const char* requested_driver);
const char* GpuDriverLabel();
bool RenderGpu(wy_context* ctx, const FrameSnapshot& frame, Image* out);
bool GpuSupportsPresentMode(wy_context* ctx, void* native_window, int32_t present_mode);
bool GpuEnsureFramesInFlight(wy_context* ctx, uint32_t max_frames_in_flight);
bool GpuAttachSurface(wy_context* ctx, void* native_window, int32_t present_mode);
void GpuDetachSurface(wy_context* ctx, void* native_window);
bool GpuPresent(wy_context* ctx, const FrameSnapshot& frame, void* native_window,
                int32_t present_mode, uint32_t max_frames_in_flight);
// Releases rebuildable per-context/cache/surface resources when the last GPU
// context closes while keeping the process-wide device and static/pipeline
// resources warm for a later context.
void ReleaseGpuContextResources();
void ShutdownGpu();

}  // namespace wenyi
