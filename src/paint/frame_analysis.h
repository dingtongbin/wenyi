// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <vector>

#include "paint/frame_snapshot.h"

namespace wenyi {

// CommandAnalysis and FrameDamage are declared with FrameSnapshot so the
// immutable snapshot can cache its own analysis across repeated renders.

// Conservative per-command fingerprints used by damage-driven backends. Hash
// equality means the command is safe to keep from the previous frame. The
// result is cached inside the immutable snapshot, so callers borrow it without
// copying the analysis vector on every render.
const std::vector<CommandAnalysis>& AnalyzeFrame(const FrameSnapshot& frame);
// Mutable handle for renderer-owned per-frame annotations (cacheable flags or
// conservative merged bounds). Callers that hand ownership of the vector to a
// retained state must invalidate the snapshot cache afterward so the swapped
// stale storage is repopulated on a future render.
std::vector<CommandAnalysis>& AnalyzeFrameMutable(const FrameSnapshot& frame);
void InvalidateFrameAnalysisCache(const FrameSnapshot& frame);
// Content hash with an explicit whole-device-pixel translation shift applied to
// command geometry (rectangles, path verbs, text/image/view3d placement, clip
// geometry). The retained layer cache uses this to build a translation-
// invariant key for layout-scrolled content: moving a layer by whole device
// pixels shifts every enclosed device-space point by the same integer, so the
// shifted hashes stay equal and the cached texture can be re-composited at the
// new integer origin.
uint64_t CommandContentHash(const PaintCommand& command, float translate_dx, float translate_dy);
int FrameEffectMargin(const FrameSnapshot& frame);
bool HasEffectMargin(const FrameSnapshot& frame);
FrameDamage ComputeFrameDamage(const std::vector<CommandAnalysis>& previous,
                               const std::vector<CommandAnalysis>& current, bool previous_valid,
                               uint32_t previous_width, uint32_t previous_height,
                               wy_color previous_clear, const FrameSnapshot& frame, int margin);

}  // namespace wenyi
