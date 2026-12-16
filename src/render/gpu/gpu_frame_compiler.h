// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "gpu_internal.h"
#include "paint/frame_analysis.h"
#include "paint/frame_snapshot.h"

namespace wenyi::gpu {

class FrameCompiler {
 public:
  // `analysis` describes the current frame and is used to skip commands (and
  // whole retained layers) that fall outside the damaged region. Passing null
  // keeps the conservative full-frame behavior.
  FrameCompiler(wy_context* ctx, const FrameSnapshot& frame, GpuState& state,
                Target* main_target = nullptr, const std::vector<wy_rect>* damage = nullptr,
                bool full_clear = true,
                const std::vector<wenyi::CommandAnalysis>* analysis = nullptr);
  ~FrameCompiler();

  bool Compile();
  const std::vector<Vertex>& vertices() const;
  const std::vector<GpuSegment>& segments() const;
  const std::vector<Op>& ops() const;
  const std::vector<SDL_Rect>& scissors() const;
  const std::vector<UploadTexture>& uploads() const;
  Target* main_target() const;
  uint32_t width() const;
  uint32_t height() const;
  uint32_t draw_ops() const;
  uint32_t atlas_draws() const;
  uint32_t atlas_glyphs() const;
  uint32_t path_glyphs() const;
  bool has_rect_batches() const;
  void ReleaseUploads();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace wenyi::gpu
