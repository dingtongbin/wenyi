// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <vector>

#include "paint/frame_snapshot.h"

namespace wenyi {

struct CommandAnalysis {
  uint64_t hash = 0;
  wy_rect bounds = {};
  PaintCommandKind kind = PaintCommandKind::kRect;
  bool has_bounds = false;
  bool control = false;
  // True when the same index had the same content hash on the previous frame.
  // Backends may retain compiled geometry/encoding for such commands.
  bool cacheable = false;
};

struct FrameDamage {
  bool full = false;
  bool has_damage = false;
  // Disjoint conservative rectangles. Callers that need a single scissor may
  // use their bounding union; capture/present expose the list directly.
  std::vector<wy_rect> rects;
};

// Conservative per-command fingerprints used by damage-driven backends. Hash
// equality means the command is safe to keep from the previous frame.
std::vector<CommandAnalysis> AnalyzeFrame(const FrameSnapshot& frame);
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
