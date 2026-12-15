// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>

#include "gpu_internal.h"
#include "paint/frame_snapshot.h"

struct wy_context;

namespace wenyi::gpu {

// Creates the View3D shaders and depth-tested pipelines. Called once during
// device initialization; both Vulkan/SPIR-V and D3D12/DXIL are supported.
bool InitializeView3D(GpuState& state);
void ReleaseView3D(GpuState& state);

// Allocates the offscreen color (plus a resolve target when multisampled),
// depth, and R32_UINT instance-id attachments for one View3D pass.
bool CreateView3DTargets(GpuState& state, const View3DSet& set, Target* target);

// Expands the indexed meshes of `view` into a streamed triangle list and
// creates the GPU vertex/transfer buffers. Material textures stay lazy: each
// draw exposes its wy_texture handle so the caller can resolve it through the
// frame texture cache.
bool BuildView3D(GpuState& state, wy_context* ctx, const PaintView3D& view, uint32_t width,
                 uint32_t height, uint32_t sample_count, View3DSet* out);
void DestroyView3D(GpuState& state, View3DSet* set);

// Records the vertex upload and the depth-tested offscreen pass for one
// kView3DPass op. The caller must have ended any active render pass.
bool ExecuteView3DPass(SDL_GPUCommandBuffer* command, GpuState& state, const Op& op);

// Diagnostic-only synchronous render/readback. Production frames never call
// this; the test uses it to compare depth and ids with the software reference.
bool RenderView3DDiagnosticGpu(wy_context* ctx, const PaintView3D& view, View3DTargets* out);

}  // namespace wenyi::gpu
