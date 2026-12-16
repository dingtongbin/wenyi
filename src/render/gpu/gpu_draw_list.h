// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "gpu_draw_geometry.h"
#include "gpu_glyph_atlas.h"
#include "gpu_internal.h"
#include "paint/frame_snapshot.h"

struct wy_context;

namespace wenyi::gpu {

// Owns the per-frame vertex/segment/op streams and the draw emitters that do
// not depend on frame-compiler control flow. Keeping the path and text
// emitters here lets the frame compiler stay a command walker while the
// geometry-heavy draw encoding lives in one place.
class DrawList {
 public:
  DrawList(GpuState& state, uint32_t width, uint32_t height);

  uint32_t width() const { return width_; }
  uint32_t height() const { return height_; }

  void SetDamageRects(const std::vector<wy_rect>* damage) { damage_ = damage; }
  void ReleaseUploads();

  const std::vector<Vertex>& vertices() const { return vertices_; }
  std::vector<Vertex>& vertices() { return vertices_; }
  const std::vector<GpuSegment>& segments() const { return segments_; }
  std::vector<GpuSegment>& segments() { return segments_; }
  const std::vector<Op>& ops() const { return ops_; }
  std::vector<Op>& ops() { return ops_; }
  const std::vector<SDL_Rect>& scissors() const { return op_scissors_; }
  const std::vector<UploadTexture>& uploads() const { return uploads_; }

  uint32_t draw_ops() const { return draw_ops_; }
  uint32_t atlas_draws() const { return atlas_draws_; }
  uint32_t atlas_glyphs() const { return atlas_glyphs_; }
  uint32_t path_glyphs() const { return path_glyphs_; }

  Op& EmitDraw(Target* target, PipelineKind pipeline, SDL_GPUTexture* texture0,
               SDL_GPUTexture* texture1, SDL_GPUTexture* texture2, SDL_GPUTexture* texture3,
               uint32_t first, uint32_t count, const std::array<uint8_t, 96>& uniform,
               uint32_t uniform_size, SDL_GPUSampler* sampler0);
  // Emits one rect-batch draw referencing `rect_index` and bounds in target
  // pixel coordinates. The rect batch pipeline expands the quad from a vertex
  // uniform block, so no vertices are appended to the shared stream.
  void EmitRectBatch(Target* target, SDL_GPUTexture* clip_texture, uint32_t rect_index, float min_x,
                     float min_y, float max_x, float max_y);

  bool HasRectBatches() const { return !rect_instances_.empty(); }

  void AppendPathQuad(const Bounds& bounds, const Affine2D& transform, const Color& color,
                      Target* target, const Target* clip);

  // True when the first paint command deterministically overwrites every
  // damaged pixel with an opaque axis-aligned fill, making the damage clear
  // draw redundant.
  static bool FirstPaintCoversDamage(const FrameSnapshot& frame, const std::vector<wy_rect>& damage,
                                     const std::vector<const Target*>& clip_masks, uint32_t width,
                                     uint32_t height);

  bool EmitPathPrimitives(const PaintPath& path, const std::vector<GpuSegment>& source_segments,
                          const Bounds& source_bounds, SDL_GPUTexture* gradient_texture,
                          Target* target, const Target* clip, float opacity);

  // Analytic fill encoded into an R8 clip-mask target. It shares the fill tile
  // binning with colour path fills; `parent_clip` is the enclosing mask (null
  // for the unclipped root) and is sampled through the same target-local UVs.
  bool EmitPathMaskPrimitives(const std::vector<GpuSegment>& source_segments,
                              const Bounds& source_bounds, const Affine2D& transform, bool even_odd,
                              Target* mask, const Target* parent_clip);

  bool QueueTextureUpload(SDL_GPUTexture* texture, uint32_t width, uint32_t height,
                          const std::vector<uint8_t>& rgba);

  bool EmitText(wy_context* ctx, const PaintText& text, Target* target, const Target* clip,
                float opacity);

 private:
  static void WriteFloat(std::array<uint8_t, 96>* uniform, size_t index, float value);
  bool EmitPathStream(const std::vector<GpuSegment>& segments, const Bounds& source_bounds,
                      const Affine2D& transform, float stroke_half,
                      const std::array<uint8_t, 96>& base_uniform, float path_flags,
                      PipelineKind pipeline, SDL_GPUTexture* gradient_texture, const Color& color,
                      Target* target, const Target* clip);
  void AppendOpScissors(Op* op, bool has_bounds, float min_x, float min_y, float max_x,
                        float max_y);
  bool QueueGlyphAtlasUpload(const GlyphAtlasUpload& upload);
  SDL_GPUTexture* GlyphFallbackTexture(wy_font font_handle, uint32_t face, uint32_t glyph,
                                       bool by_codepoint, int phase_x, int phase_y,
                                       const GlyphBitmap& bitmap, float pixel_size,
                                       bool apply_contrast);

  GpuState& state_;
  uint32_t width_ = 0;
  uint32_t height_ = 0;
  const std::vector<wy_rect>* damage_ = nullptr;
  std::vector<Vertex>& vertices_;
  std::vector<RectBatchInstance>& rect_instances_;
  std::vector<GpuSegment>& segments_;
  std::vector<Op>& ops_;
  std::vector<UploadTexture>& uploads_;
  std::vector<SDL_Rect>& op_scissors_;
  uint32_t draw_ops_ = 0;
  uint32_t atlas_draws_ = 0;
  uint32_t atlas_glyphs_ = 0;
  uint32_t path_glyphs_ = 0;
};

}  // namespace wenyi::gpu
