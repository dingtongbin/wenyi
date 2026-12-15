// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "core/internal.h"
#include "paint/frame_snapshot.h"

namespace wenyi {

// Renders an immutable frame snapshot into an RGBA8 image. This is the
// deterministic software backend used for CI/headless capture and fallback.
bool RenderSoftware(wy_context* ctx, const FrameSnapshot& frame, Image* out);

}  // namespace wenyi
