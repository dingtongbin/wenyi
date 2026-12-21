// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "gpu_draw_list.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <utility>

#include "text/font.h"

namespace wenyi::gpu {
namespace {

constexpr size_t kMaxGpuPathSegments = 1u << 16;
constexpr size_t kMaxGlyphTextures = 1u << 16;
constexpr float kTilePad = 2.0f;
constexpr float kTileSize = 128.0f;
// Fills use the same coarse bin as strokes. Per-segment bounding boxes are
// precomputed once per path, so the tile sweep stays cheap even though a
// chart-sized polygon emits a handful of draws.
constexpr float kFillTileSize = 128.0f;
constexpr float kGlyphPathFallbackSize = 96.0f;
// Filled paths above this segment count are binned into local tiles. A
// four-segment large rectangle stays one draw (the fragment loop is already
// trivial); dense chart/polygon fills stop scanning the whole path per pixel.
constexpr size_t kMinFillTileSegments = 24;
// A tile's backdrop is the winding contribution of every contour segment to
// the right of the tile. It is encoded as synthetic vertical crossings at the
// tile's right edge; the cap keeps a pathological self-intersecting path from
// exploding the per-frame segment stream. Crossing the cap falls back to the
// untiled draw for the whole path, which is still correct.
constexpr size_t kMaxBackdropCrossingsPerTile = 512;

void IncludeSegmentBounds(const GpuSegment& segment, Bounds* bounds);

float AAWorldPad(float scale) { return std::max(kTilePad, kTilePad / std::max(scale, 1.0e-4f)); }

bool RectIntersects(const wy_rect& a, const wy_rect& b) {
  return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

bool SegmentBounds(const GpuSegment& segment, Bounds* bounds) {
  *bounds = Bounds{};
  IncludeSegmentBounds(segment, bounds);
  return bounds->valid();
}

void BuildSegmentBoxes(const std::vector<GpuSegment>& segments,
                       std::vector<PathSegmentBox>* boxes) {
  boxes->resize(segments.size());
  for (size_t index = 0; index < segments.size(); ++index) {
    Bounds bounds;
    PathSegmentBox box;
    if (SegmentBounds(segments[index], &bounds)) {
      box = PathSegmentBox{bounds.min_x, bounds.min_y, bounds.max_x, bounds.max_y, true};
    }
    (*boxes)[index] = box;
  }
}

void AppendBackdropCrossings(const std::vector<BackdropEvent>& events, float top, float bottom,
                             float right_edge, std::vector<GpuSegment>* segments) {
  if (segments == nullptr || bottom <= top) {
    return;
  }
  int winding = 0;
  size_t index = 0;
  while (index < events.size() && events[index].y <= top) {
    winding += events[index].delta;
    ++index;
  }
  float cursor = top;
  while (index < events.size() && events[index].y < bottom) {
    const float y = events[index].y;
    if (y > cursor) {
      if (winding != 0) {
        const int copies = winding > 0 ? winding : -winding;
        for (int copy = 0; copy < copies; ++copy) {
          GpuSegment segment = {};
          segment.a[0] = right_edge;
          segment.a[2] = 1.0f;  // Backdrop crossing: winding/parity only.
          segment.b[0] = right_edge;
          if (winding > 0) {
            segment.a[1] = cursor;
            segment.b[1] = y;
          } else {
            segment.a[1] = y;
            segment.b[1] = cursor;
          }
          segments->push_back(segment);
        }
      }
      cursor = y;
    }
    while (index < events.size() && events[index].y <= y) {
      winding += events[index].delta;
      ++index;
    }
  }
  if (bottom > cursor && winding != 0) {
    const int copies = winding > 0 ? winding : -winding;
    for (int copy = 0; copy < copies; ++copy) {
      GpuSegment segment = {};
      segment.a[0] = right_edge;
      segment.a[2] = 1.0f;
      segment.b[0] = right_edge;
      if (winding > 0) {
        segment.a[1] = cursor;
        segment.b[1] = bottom;
      } else {
        segment.a[1] = bottom;
        segment.b[1] = cursor;
      }
      segments->push_back(segment);
    }
  }
}

// Bins a filled path into tile-local contour segments plus an exact per-tile
// backdrop winding function. For every tile:
//   * real segments whose bounds intersect the tile (plus AA padding) are
//     copied locally and keep contributing edge distance and winding;
//   * segments entirely to the right of the tile contribute a piecewise
//     constant winding as a function of y. The sweep below turns that function
//     into synthetic vertical crossings at the tile's right edge, so the
//     fragment loop sees the exact total winding/crossing count for nonzero
//     and even-odd rules without scanning segments outside the tile.
// Holes, self-intersections, reversed contours and transformed paths work
// because the encoded value is the same signed/parity sum the untiled shader
// computes over the full path.
bool BuildFillTiles(const std::vector<GpuSegment>& segments, const Bounds& padded, float search_pad,
                    std::vector<PathSegmentBox>* boxes_scratch, std::vector<FillTileJob>* jobs,
                    std::vector<BackdropEvent>* events, size_t* job_count, uint64_t* tile_segments,
                    uint64_t* backdrop_segments) {
  if (jobs == nullptr || boxes_scratch == nullptr || events == nullptr || job_count == nullptr ||
      !padded.valid()) {
    return false;
  }
  *job_count = 0;
  *tile_segments = 0;
  *backdrop_segments = 0;
  const int column_begin = static_cast<int>(std::floor(padded.min_x / kFillTileSize));
  const int column_end = static_cast<int>(std::floor(padded.max_x / kFillTileSize));
  const int row_begin = static_cast<int>(std::floor(padded.min_y / kFillTileSize));
  const int row_end = static_cast<int>(std::floor(padded.max_y / kFillTileSize));
  BuildSegmentBoxes(segments, boxes_scratch);
  const std::vector<PathSegmentBox>& boxes = *boxes_scratch;
  size_t used = 0;
  for (int row = row_begin; row <= row_end; ++row) {
    for (int column = column_begin; column <= column_end; ++column) {
      const float tile_x0 = static_cast<float>(column) * kFillTileSize;
      const float tile_y0 = static_cast<float>(row) * kFillTileSize;
      const wy_rect tile{
          std::max(tile_x0, padded.min_x), std::max(tile_y0, padded.min_y),
          std::min(tile_x0 + kFillTileSize, padded.max_x) - std::max(tile_x0, padded.min_x),
          std::min(tile_y0 + kFillTileSize, padded.max_y) - std::max(tile_y0, padded.min_y)};
      if (tile.w <= 0.0f || tile.h <= 0.0f) {
        continue;
      }
      // The fragment shader's fwidth() reads the neighbouring fragment in the
      // 2x2 quad. The tile quad therefore covers an AA guard band around its
      // ownership rectangle, and the local segment/backdrop set must be exact
      // over that expanded rectangle, not just the owned pixels.
      const float guard_x0 = std::max(tile.x - search_pad, padded.min_x);
      const float guard_y0 = std::max(tile.y - search_pad, padded.min_y);
      const float guard_x1 = std::min(tile.x + tile.w + search_pad, padded.max_x);
      const float guard_y1 = std::min(tile.y + tile.h + search_pad, padded.max_y);
      if (guard_x1 <= guard_x0 || guard_y1 <= guard_y0) {
        continue;
      }
      const wy_rect search{guard_x0 - search_pad, guard_y0 - search_pad,
                           guard_x1 - guard_x0 + search_pad * 2.0f,
                           guard_y1 - guard_y0 + search_pad * 2.0f};
      const float right_edge = guard_x1;
      const float tile_bottom = guard_y1;
      if (used >= jobs->size()) {
        jobs->emplace_back();
      }
      FillTileJob& job = (*jobs)[used];
      job.quad = tile;
      job.has_backdrop = false;
      job.segments.clear();
      events->clear();
      for (size_t segment_index = 0; segment_index < segments.size(); ++segment_index) {
        const PathSegmentBox& primitive = boxes[segment_index];
        if (!primitive.valid) {
          continue;
        }
        const wy_rect bounds{primitive.min_x, primitive.min_y, primitive.max_x - primitive.min_x,
                             primitive.max_y - primitive.min_y};
        if (RectIntersects(bounds, search)) {
          job.segments.push_back(segments[segment_index]);
          continue;
        }
        // Only segments strictly to the right can change the horizontal-ray
        // crossing count of pixels inside this tile; right-of-tile x means
        // every crossing is to the right of every in-tile sample.
        const GpuSegment& segment = segments[segment_index];
        if (primitive.min_x > right_edge && primitive.max_y > guard_y0 &&
            primitive.min_y < tile_bottom) {
          if (segment.a[1] == segment.b[1]) {
            continue;
          }
          const float lo = std::min(segment.a[1], segment.b[1]);
          const float hi = std::max(segment.a[1], segment.b[1]);
          const int delta = segment.b[1] > segment.a[1] ? 1 : -1;
          events->push_back(BackdropEvent{lo, delta});
          events->push_back(BackdropEvent{hi, -delta});
          job.has_backdrop = true;
        }
      }
      if (job.has_backdrop) {
        std::sort(events->begin(), events->end(),
                  [](const BackdropEvent& a, const BackdropEvent& b) { return a.y < b.y; });
        const size_t before = job.segments.size();
        AppendBackdropCrossings(*events, guard_y0, tile_bottom, right_edge, &job.segments);
        const size_t backdrop = job.segments.size() - before;
        if (backdrop > kMaxBackdropCrossingsPerTile) {
          // Roll back the partial job output; the caller falls back to the
          // untiled path when this returns false.
          job.segments.clear();
          return false;
        }
        *backdrop_segments += backdrop;
      }
      if (job.segments.empty()) {
        continue;
      }
      *tile_segments += job.segments.size();
      ++used;
    }
  }
  *job_count = used;
  return true;
}

Color ColorFromWy(wy_color color) {
  return Color{color.r / 255.0f, color.g / 255.0f, color.b / 255.0f, color.a / 255.0f};
}

uint64_t MixKey(uint64_t value) {
  value += 0x9e3779b97f4a7c15ull;
  value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ull;
  value = (value ^ (value >> 27)) * 0x94d049bb133111ebull;
  return value ^ (value >> 31);
}

}  // namespace

// A glyph atlas entry is unique per font resource, fallback face, glyph id or
// codepoint, quantized pixel size and subpixel phase. The face index is part of
// the key because the same numeric glyph id means different outlines in
// different faces of the coverage chain.
uint64_t GlyphAtlasKey(wy_font font, uint32_t face, uint32_t glyph, bool by_codepoint,
                       int pixel_size, int phase_x, int phase_y) {
  // Fold each field through a distinct odd multiplier and an avalanche step.
  // Combining independent hash outputs with XOR let symmetric fields cancel
  // (for example glyph 42 at size 21 collided with glyph 21 at size 42, and
  // glyph == size reduced to the same key for every value).
  const uint64_t flags =
      static_cast<uint64_t>(face & 0xffu) | (static_cast<uint64_t>(by_codepoint ? 1u : 0u) << 8) |
      (static_cast<uint64_t>(phase_x & 3) << 9) | (static_cast<uint64_t>(phase_y & 3) << 11);
  uint64_t key = MixKey(static_cast<uint64_t>(font) ^ 0x243f6a8885a308d3ull);
  key = MixKey(key ^ (static_cast<uint64_t>(glyph) * 0x9e3779b97f4a7c15ull));
  key = MixKey(key ^ (flags * 0xbf58476d1ce4e5b9ull));
  return MixKey(key ^
                (static_cast<uint64_t>(static_cast<uint32_t>(pixel_size)) * 0x94d049bb133111ebull));
}

namespace {

void IncludeSegmentBounds(const GpuSegment& segment, Bounds* bounds) {
  if (bounds == nullptr) {
    return;
  }
  const int kind = static_cast<int>(segment.a[2]);
  if (kind == 1) {
    IncludePrimitiveBounds(bounds, segment.a[0], segment.a[1], segment.a[3]);
    return;
  }
  if (kind == 2) {
    bounds->Include(segment.a[0], segment.a[1]);
    bounds->Include(segment.b[0], segment.b[1]);
    bounds->Include(segment.b[2], segment.b[3]);
    return;
  }
  IncludePrimitiveBounds(bounds, segment.a[0], segment.a[1], segment.a[3]);
  IncludePrimitiveBounds(bounds, segment.b[0], segment.b[1], segment.a[3]);
}

}  // namespace

DrawList::DrawList(GpuState& state, uint32_t width, uint32_t height)
    : state_(state),
      width_(width),
      height_(height),
      vertices_(state.frame_scratch.vertices),
      rect_instances_(state.frame_scratch.rect_instances),
      segments_(state.frame_scratch.segments),
      ops_(state.frame_scratch.ops),
      uploads_(state.frame_scratch.uploads),
      op_scissors_(state.frame_scratch.scissors) {
  vertices_.clear();
  rect_instances_.clear();
  segments_.clear();
  ops_.clear();
  uploads_.clear();
  op_scissors_.clear();
}

void DrawList::ReleaseUploads() {
  for (UploadTexture& upload : uploads_) {
    if (upload.transfer != nullptr) {
      SDL_ReleaseGPUTransferBuffer(state_.device, upload.transfer);
    }
  }
  uploads_.clear();
}

bool DrawList::QueueTextureUpload(SDL_GPUTexture* texture, uint32_t width, uint32_t height,
                                  const std::vector<uint8_t>& rgba) {
  if (texture == nullptr || rgba.size() < static_cast<size_t>(width) * height * 4) {
    return false;
  }
  SDL_GPUTransferBufferCreateInfo info = {};
  info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  info.size = static_cast<Uint32>(static_cast<uint64_t>(width) * height * 4);
  SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(state_.device, &info);
  if (transfer == nullptr) {
    return false;
  }
  void* mapped = SDL_MapGPUTransferBuffer(state_.device, transfer, false);
  if (mapped == nullptr) {
    SDL_ReleaseGPUTransferBuffer(state_.device, transfer);
    return false;
  }
  std::memcpy(mapped, rgba.data(), static_cast<size_t>(width) * height * 4);
  SDL_UnmapGPUTransferBuffer(state_.device, transfer);
  uploads_.push_back(UploadTexture{texture, transfer, width, height});
  return true;
}

void DrawList::WriteFloat(std::array<uint8_t, 96>* uniform, size_t index, float value) {
  if (uniform != nullptr && index * sizeof(float) < uniform->size()) {
    std::memcpy(uniform->data() + index * sizeof(float), &value, sizeof(float));
  }
}

void DrawList::AppendOpScissors(Op* op, bool has_bounds, float min_x, float min_y, float max_x,
                                float max_y) {
  if (op == nullptr || op->target == nullptr || damage_ == nullptr || damage_->empty() ||
      !has_bounds) {
    return;
  }
  const Target* target = op->target;
  const float target_x1 = static_cast<float>(target->x + static_cast<int32_t>(target->width));
  const float target_y1 = static_cast<float>(target->y + static_cast<int32_t>(target->height));
  op->scissor_offset = static_cast<uint32_t>(op_scissors_.size());
  for (const wy_rect& rect : *damage_) {
    // Skip the damage rectangle when this draw cannot cover any of it. Once it
    // does, bound the scissor by the damage rectangle itself rather than the
    // draw bounds: fragment generation is already limited to the primitive, so
    // pixels are identical while every op overlapping the same damage rect gets
    // the same scissor list (fewer scissor state changes and compatible batches).
    const float ix0 = std::max({rect.x, min_x, static_cast<float>(target->x)});
    const float iy0 = std::max({rect.y, min_y, static_cast<float>(target->y)});
    const float ix1 = std::min({rect.x + rect.w, max_x, target_x1});
    const float iy1 = std::min({rect.y + rect.h, max_y, target_y1});
    if (ix1 <= ix0 || iy1 <= iy0) {
      continue;
    }
    const float x0 = std::max(rect.x, static_cast<float>(target->x));
    const float y0 = std::max(rect.y, static_cast<float>(target->y));
    const float x1 = std::min(rect.x + rect.w, target_x1);
    const float y1 = std::min(rect.y + rect.h, target_y1);
    if (x1 <= x0 || y1 <= y0) {
      continue;
    }
    const int32_t sx0 = std::clamp(static_cast<int32_t>(std::floor(x0)) - target->x, 0,
                                   static_cast<int32_t>(target->width));
    const int32_t sy0 = std::clamp(static_cast<int32_t>(std::floor(y0)) - target->y, 0,
                                   static_cast<int32_t>(target->height));
    const int32_t sx1 = std::clamp(static_cast<int32_t>(std::ceil(x1)) - target->x, 0,
                                   static_cast<int32_t>(target->width));
    const int32_t sy1 = std::clamp(static_cast<int32_t>(std::ceil(y1)) - target->y, 0,
                                   static_cast<int32_t>(target->height));
    if (sx1 <= sx0 || sy1 <= sy0) {
      continue;
    }
    op_scissors_.push_back(SDL_Rect{sx0, sy0, sx1 - sx0, sy1 - sy0});
    ++op->scissor_count;
  }
  if (op->scissor_count == 0) {
    // The op covers only pixels outside the damaged region; emitting it with
    // the full target scissor would repaint them.
    op->scissor_offset = 0;
    op->vertex_count = 0;
  }
}

Op& DrawList::EmitDraw(Target* target, PipelineKind pipeline, SDL_GPUTexture* texture0,
                       SDL_GPUTexture* texture1, SDL_GPUTexture* texture2, SDL_GPUTexture* texture3,
                       uint32_t first, uint32_t count, const std::array<uint8_t, 96>& uniform,
                       uint32_t uniform_size, SDL_GPUSampler* sampler0) {
  Op& op = ops_.emplace_back();
  op.kind = OpKind::kDraw;
  op.target = target;
  op.pipeline = pipeline;
  op.texture0 = texture0 != nullptr ? texture0 : state_.white;
  op.texture1 = texture1 != nullptr ? texture1 : state_.white;
  op.texture2 = texture2 != nullptr ? texture2 : state_.white;
  op.texture3 = texture3 != nullptr ? texture3 : state_.white;
  op.sampler0 = sampler0 != nullptr ? sampler0 : state_.sampler_linear;
  op.first_vertex = first;
  op.vertex_count = count;
  op.uniform = uniform;
  op.uniform_size = uniform_size;
  bool has_bounds = false;
  float min_x = 0.0f;
  float min_y = 0.0f;
  float max_x = 0.0f;
  float max_y = 0.0f;
  if (damage_ != nullptr && !damage_->empty() && count > 0 && target != nullptr) {
    min_x = std::numeric_limits<float>::infinity();
    min_y = std::numeric_limits<float>::infinity();
    max_x = -std::numeric_limits<float>::infinity();
    max_y = -std::numeric_limits<float>::infinity();
    for (uint32_t index = 0; index < count; ++index) {
      const Vertex& vertex = vertices_[first + index];
      const float x = static_cast<float>(target->x) +
                      (vertex.x * 0.5f + 0.5f) * static_cast<float>(target->width);
      const float y = static_cast<float>(target->y) +
                      (0.5f - vertex.y * 0.5f) * static_cast<float>(target->height);
      min_x = std::min(min_x, x);
      min_y = std::min(min_y, y);
      max_x = std::max(max_x, x);
      max_y = std::max(max_y, y);
    }
    has_bounds = true;
  }
  AppendOpScissors(&op, has_bounds, min_x, min_y, max_x, max_y);
  if (count > 0) {
    ++draw_ops_;
  }
  return op;
}

void DrawList::EmitRectBatch(Target* target, SDL_GPUTexture* clip_texture, uint32_t rect_index,
                             float min_x, float min_y, float max_x, float max_y) {
  if (target == nullptr) {
    return;
  }
  Op& op = ops_.emplace_back();
  op.kind = OpKind::kDraw;
  op.target = target;
  const bool unclipped = clip_texture == nullptr || clip_texture == state_.white;
  op.pipeline = unclipped ? PipelineKind::kRectUnclipped : PipelineKind::kRect;
  op.texture0 = state_.white;
  op.texture1 = state_.white;
  op.texture2 = unclipped ? state_.white : clip_texture;
  op.texture3 = state_.white;
  op.sampler0 = state_.sampler_linear;
  op.rect_index = rect_index;
  op.vertex_count = 6;
  op.uniform_size = 0;
  AppendOpScissors(&op, true, min_x, min_y, max_x, max_y);
  ++draw_ops_;
}

bool DrawList::FirstPaintCoversDamage(const FrameSnapshot& frame,
                                      const std::vector<wy_rect>& damage,
                                      const std::vector<const Target*>& clip_masks, uint32_t width,
                                      uint32_t height) {
  if (damage.empty() || frame.commands.empty()) {
    return false;
  }
  const PaintCommand& command = frame.commands.front();
  if (command.kind != PaintCommandKind::kRect) {
    return false;
  }
  const PaintState& state = command.rect.state;
  if (command.rect.color.a != 255 || state.opacity < 1.0f || state.blend != WY_BLEND_SRC_OVER ||
      state.blur > 0.0f || state.shadow_color.a != 0 || state.shadow_ambient_color.a != 0 ||
      std::fabs(state.transform.m[1]) > 1.0e-6f || std::fabs(state.transform.m[2]) > 1.0e-6f ||
      state.transform.m[0] <= 0.0f || state.transform.m[3] <= 0.0f) {
    return false;
  }
  for (float radius : command.rect.radius) {
    if (radius > 0.0f) {
      return false;
    }
  }
  if (clip_masks.empty() || clip_masks.front() != nullptr) {
    return false;
  }
  const wy_rect& rect = command.rect.rect;
  if (rect.w <= 0.0f || rect.h <= 0.0f) {
    return false;
  }
  const float world_x0 = state.transform.m[0] * rect.x + state.transform.m[4];
  const float world_y0 = state.transform.m[3] * rect.y + state.transform.m[5];
  const float world_x1 = state.transform.m[0] * (rect.x + rect.w) + state.transform.m[4];
  const float world_y1 = state.transform.m[3] * (rect.y + rect.h) + state.transform.m[5];
  // An antialiased edge can blend with the previous contents when fwidth()
  // reaches two pixels at a corner. Requiring one extra pixel of coverage on
  // every side guarantees full fragment coverage for the damaged pixels.
  const float aa_margin = state.antialias ? 1.0f : 0.0f;
  for (const wy_rect& area : damage) {
    const float x0 = std::max(0.0f, std::floor(area.x)) - aa_margin;
    const float y0 = std::max(0.0f, std::floor(area.y)) - aa_margin;
    const float x1 = std::min(static_cast<float>(width), std::ceil(area.x + area.w)) + aa_margin;
    const float y1 = std::min(static_cast<float>(height), std::ceil(area.y + area.h)) + aa_margin;
    if (x1 <= x0 || y1 <= y0) {
      continue;
    }
    if (world_x0 > x0 || world_y0 > y0 || world_x1 < x1 || world_y1 < y1) {
      return false;
    }
  }
  return true;
}

void DrawList::AppendPathQuad(const Bounds& bounds, const Affine2D& transform, const Color& color,
                              Target* target, const Target* clip) {
  if (!bounds.valid()) {
    return;
  }
  const wy_rect rect{bounds.min_x - kTilePad, bounds.min_y - kTilePad,
                     bounds.max_x - bounds.min_x + kTilePad * 2.0f,
                     bounds.max_y - bounds.min_y + kTilePad * 2.0f};
  AppendQuadVertices(&vertices_, target, transform, rect.x, rect.y, rect.x + rect.w,
                     rect.y + rect.h, 0.0f, 0.0f, 0.0f, 0.0f, color, static_cast<int>(width_),
                     static_cast<int>(height_), nullptr, clip);
}

bool DrawList::QueueGlyphAtlasUpload(const GlyphAtlasUpload& upload) {
  if (upload.texture == nullptr || upload.width == 0 || upload.height == 0 ||
      upload.pixels.size() < static_cast<size_t>(upload.width) * upload.height) {
    return false;
  }
  SDL_GPUTransferBufferCreateInfo info = {};
  info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  info.size = static_cast<Uint32>(upload.pixels.size());
  SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(state_.device, &info);
  if (transfer == nullptr) {
    return false;
  }
  void* mapped = SDL_MapGPUTransferBuffer(state_.device, transfer, false);
  if (mapped == nullptr) {
    SDL_ReleaseGPUTransferBuffer(state_.device, transfer);
    return false;
  }
  std::memcpy(mapped, upload.pixels.data(), upload.pixels.size());
  SDL_UnmapGPUTransferBuffer(state_.device, transfer);
  uploads_.push_back(
      UploadTexture{upload.texture, transfer, upload.width, upload.height, upload.x, upload.y});
  return true;
}

SDL_GPUTexture* DrawList::GlyphFallbackTexture(wy_font font_handle, uint32_t face, uint32_t glyph,
                                               bool by_codepoint, int phase_x, int phase_y,
                                               const GlyphBitmap& bitmap, float pixel_size,
                                               bool apply_contrast) {
  const int pixel_size_int = std::max(1, static_cast<int>(std::lround(pixel_size)));
  const uint64_t key =
      GlyphAtlasKey(font_handle, face, glyph, by_codepoint, pixel_size_int, phase_x, phase_y);
  const auto found = state_.glyph_textures.find(key);
  if (found != state_.glyph_textures.end()) {
    return found->second;
  }
  if (bitmap.width == 0 || bitmap.height == 0 || bitmap.pixels.empty()) {
    return state_.white;
  }
  std::vector<uint8_t> rgba(static_cast<size_t>(bitmap.width) * bitmap.height * 4, 255);
  const int channels = std::max(1, bitmap.channels);
  for (size_t pixel = 0; pixel < static_cast<size_t>(bitmap.width) * bitmap.height; ++pixel) {
    const uint8_t coverage =
        channels == 3
            ? static_cast<uint8_t>((bitmap.pixels[pixel * 3] + bitmap.pixels[pixel * 3 + 1] +
                                    bitmap.pixels[pixel * 3 + 2]) /
                                   3)
            : bitmap.pixels[pixel];
    rgba[pixel * 4 + 3] = GlyphCoverageByte(coverage, apply_contrast);
  }
  SDL_GPUTexture* texture =
      CreateTexture(state_, bitmap.width, bitmap.height, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                    SDL_GPU_TEXTUREUSAGE_SAMPLER);
  if (texture == nullptr) {
    return state_.white;
  }
  SDL_GPUTransferBufferCreateInfo info = {};
  info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  info.size = static_cast<Uint32>(rgba.size());
  SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(state_.device, &info);
  if (transfer == nullptr) {
    SDL_ReleaseGPUTexture(state_.device, texture);
    return state_.white;
  }
  void* mapped = SDL_MapGPUTransferBuffer(state_.device, transfer, false);
  if (mapped == nullptr) {
    SDL_ReleaseGPUTransferBuffer(state_.device, transfer);
    SDL_ReleaseGPUTexture(state_.device, texture);
    return state_.white;
  }
  std::memcpy(mapped, rgba.data(), rgba.size());
  SDL_UnmapGPUTransferBuffer(state_.device, transfer);
  uploads_.push_back(UploadTexture{texture, transfer, static_cast<uint32_t>(bitmap.width),
                                   static_cast<uint32_t>(bitmap.height), 0, 0});
  if (state_.glyph_textures.size() > kMaxGlyphTextures) {
    for (auto& entry : state_.glyph_textures) {
      SDL_ReleaseGPUTexture(state_.device, entry.second);
    }
    state_.glyph_textures.clear();
  }
  state_.glyph_textures[key] = texture;
  ++state_.glyph_atlas_fallbacks;
  return texture;
}

bool DrawList::EmitPathPrimitives(const PaintPath& path,
                                  const std::vector<GpuSegment>& source_segments,
                                  const Bounds& source_bounds, SDL_GPUTexture* gradient_texture,
                                  Target* target, const Target* clip, float opacity) {
  if (source_segments.empty()) {
    return true;
  }
  const float half_width = path.stroke ? std::max(0.25f, path.stroke_width * 0.5f) : 0.0f;
  std::array<uint8_t, 96> uniform = {};
  WriteFloat(&uniform, 0, path.gradient.start.x);
  WriteFloat(&uniform, 1, path.gradient.start.y);
  WriteFloat(&uniform, 2, path.gradient.end.x);
  WriteFloat(&uniform, 3, path.gradient.end.y);
  WriteFloat(&uniform, 4, path.stroke ? half_width : path.gradient.radius);
  WriteFloat(&uniform, 5, path.gradient.angle);
  WriteFloat(&uniform, 6, path.use_gradient ? static_cast<float>(path.gradient.type) : -1.0f);
  WriteFloat(&uniform, 7, static_cast<float>(path.gradient.spread));
  float flags = path.state.antialias ? 8.0f : 0.0f;
  if (path.fill_rule == WY_FILL_EVENODD) {
    flags += 1.0f;
  }
  if (path.stroke) {
    flags += 2.0f;
    if (StrokeUsesCapsuleCoverage(path, source_segments)) {
      flags += 128.0f;
    }
  }
  WriteFloat(&uniform, 10, flags);
  WriteFloat(&uniform, 11, opacity);
  if (!path.stroke) {
    ++state_.frame_fill_tiling.fill_commands;
    state_.frame_fill_tiling.fill_source_segments += source_segments.size();
  }
  return EmitPathStream(source_segments, source_bounds, path.state.transform, half_width, uniform,
                        flags, PipelineKind::kPath, gradient_texture, ColorFromWy(path.color),
                        target, clip);
}

bool DrawList::EmitPathMaskPrimitives(const std::vector<GpuSegment>& source_segments,
                                      const Bounds& source_bounds, const Affine2D& transform,
                                      bool even_odd, Target* mask, const Target* parent_clip) {
  if (source_segments.empty() || mask == nullptr) {
    return true;
  }
  ++state_.frame_fill_tiling.mask_commands;
  state_.frame_fill_tiling.mask_source_segments += source_segments.size();
  std::array<uint8_t, 96> uniform = {};
  // flags: 4 = mask output, 8 = analytic AA, 1 = even-odd.
  const float flags = 12.0f + (even_odd ? 1.0f : 0.0f);
  WriteFloat(&uniform, 10, flags);
  WriteFloat(&uniform, 11, 1.0f);
  return EmitPathStream(source_segments, source_bounds, transform, 0.0f, uniform, flags,
                        PipelineKind::kPathMask, state_.white, Color{1.0f, 1.0f, 1.0f, 1.0f}, mask,
                        parent_clip);
}

bool DrawList::EmitPathStream(const std::vector<GpuSegment>& segments, const Bounds& source_bounds,
                              const Affine2D& transform, float stroke_half,
                              const std::array<uint8_t, 96>& base_uniform, float path_flags,
                              PipelineKind pipeline, SDL_GPUTexture* gradient_texture,
                              const Color& color, Target* target, const Target* clip) {
  if (segments.empty() || target == nullptr) {
    return true;
  }
  Bounds bounds = source_bounds;
  const bool stroke = stroke_half > 0.0f;
  if (stroke) {
    bounds.min_x -= stroke_half;
    bounds.min_y -= stroke_half;
    bounds.max_x += stroke_half;
    bounds.max_y += stroke_half;
  }
  const Bounds padded{bounds.min_x - kTilePad, bounds.min_y - kTilePad, bounds.max_x + kTilePad,
                      bounds.max_y + kTilePad};
  if (!padded.valid()) {
    return true;
  }
  SDL_GPUTexture* gradient = gradient_texture != nullptr ? gradient_texture : state_.white;
  SDL_GPUTexture* clip_texture = clip != nullptr ? clip->texture : state_.white;
  std::array<uint8_t, 96> uniform = base_uniform;
  float flags = path_flags;
  // The analytic shader derives local coordinates from gl_FragCoord through the
  // inverse affine transform. Interpolating v_local from different tile quads
  // would otherwise round a few 8-bit coverage values differently from the
  // untiled draw even though the math is identical.
  const float det = transform.m[0] * transform.m[3] - transform.m[2] * transform.m[1];
  if (std::fabs(det) > 1.0e-9f) {
    const float inv0 = transform.m[3] / det;
    const float inv1 = -transform.m[2] / det;
    const float inv2 = -transform.m[1] / det;
    const float inv3 = transform.m[0] / det;
    const float origin_x = static_cast<float>(target->x);
    const float origin_y = static_cast<float>(target->y);
    const float offset_x = origin_x - transform.m[4];
    const float offset_y = origin_y - transform.m[5];
    WriteFloat(&uniform, 16, inv0);
    WriteFloat(&uniform, 17, inv1);
    WriteFloat(&uniform, 18, inv2);
    WriteFloat(&uniform, 19, inv3);
    WriteFloat(&uniform, 20, inv0 * offset_x + inv1 * offset_y);
    WriteFloat(&uniform, 21, inv2 * offset_x + inv3 * offset_y);
    flags += 32.0f;
    // A conformal (uniform scale plus rotation) local-to-device transform maps
    // every Euclidean local SDF distance to physical pixels by one constant
    // factor. Passing that factor avoids screen-space derivatives, whose quad
    // footprint breaks down on thin rings and over-blurs diagonal edges.
    const float sx = std::hypot(transform.m[0], transform.m[1]);
    const float sy = std::hypot(transform.m[2], transform.m[3]);
    const float axis_dot = transform.m[0] * transform.m[2] + transform.m[1] * transform.m[3];
    const float max_scale = std::max(sx, sy);
    if (sx > 1.0e-4f && sy > 1.0e-4f && max_scale > 0.0f &&
        std::fabs(sx - sy) <= 1.0e-4f * max_scale &&
        std::fabs(axis_dot) <= 1.0e-4f * max_scale * max_scale) {
      WriteFloat(&uniform, 22, sx);
      flags += 64.0f;
    }
  }
  WriteFloat(&uniform, 10, flags);
  // Tiled quads overlap by the AA guard band so derivatives stay continuous
  // across tile edges; the fragment shader keeps only fragments inside the
  // owning tile rectangle (flags bit 16). Adjacent tiles therefore share the
  // same analytic coverage as the untiled draw without double blending.
  const auto emit = [&](const std::vector<GpuSegment>& source, size_t begin, size_t count,
                        const wy_rect& quad, const wy_rect& ownership, bool use_ownership) -> bool {
    if (segments_.size() + count > kMaxGpuPathSegments) {
      return false;
    }
    const uint32_t first_segment = static_cast<uint32_t>(segments_.size());
    segments_.insert(segments_.end(), source.begin() + static_cast<std::ptrdiff_t>(begin),
                     source.begin() + static_cast<std::ptrdiff_t>(begin + count));
    std::array<uint8_t, 96> tile_uniform = uniform;
    WriteFloat(&tile_uniform, 8, static_cast<float>(first_segment));
    WriteFloat(&tile_uniform, 9, static_cast<float>(count));
    float tile_flags = flags;
    if (use_ownership) {
      tile_flags += 16.0f;
      WriteFloat(&tile_uniform, 12, ownership.x);
      WriteFloat(&tile_uniform, 13, ownership.y);
      WriteFloat(&tile_uniform, 14, ownership.x + ownership.w);
      WriteFloat(&tile_uniform, 15, ownership.y + ownership.h);
    }
    WriteFloat(&tile_uniform, 10, tile_flags);
    const uint32_t first = static_cast<uint32_t>(vertices_.size());
    AppendQuadVertices(&vertices_, target, transform, quad.x, quad.y, quad.x + quad.w,
                       quad.y + quad.h, 0.0f, 0.0f, 0.0f, 0.0f, color, static_cast<int>(width_),
                       static_cast<int>(height_), nullptr, clip);
    EmitDraw(target, pipeline, state_.white, gradient, clip_texture, state_.white, first, 6,
             tile_uniform, 96, state_.sampler_linear);
    return true;
  };
  const auto expand_tile = [&](const wy_rect& tile, float pad) {
    const float x0 = std::max(tile.x - pad, padded.min_x);
    const float y0 = std::max(tile.y - pad, padded.min_y);
    const float x1 = std::min(tile.x + tile.w + pad, padded.max_x);
    const float y1 = std::min(tile.y + tile.h + pad, padded.max_y);
    return wy_rect{x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
  };
  const bool stroke_spans_tiles =
      padded.max_x - padded.min_x > kTileSize || padded.max_y - padded.min_y > kTileSize;
  const bool fill_spans_tiles =
      padded.max_x - padded.min_x > kFillTileSize || padded.max_y - padded.min_y > kFillTileSize;
  const float aa_pad = AAWorldPad(MaxTransformScale(transform));
  // A long stroke has a large bounding quad but only a thin band of covered
  // pixels. Partitioning the primitive list into local tiles keeps the path
  // fragment loop proportional to the nearby geometry instead of the whole
  // path, which otherwise scales with the render surface and dominates the
  // native present budget.
  if (stroke && state_.path_stroke_tiling_enabled && segments.size() > 96u && stroke_spans_tiles) {
    const int column_begin = static_cast<int>(std::floor(padded.min_x / kTileSize));
    const int column_end = static_cast<int>(std::floor(padded.max_x / kTileSize));
    const int row_begin = static_cast<int>(std::floor(padded.min_y / kTileSize));
    const int row_end = static_cast<int>(std::floor(padded.max_y / kTileSize));
    std::vector<PathSegmentBox>& stroke_boxes = state_.frame_scratch.path_segment_boxes;
    BuildSegmentBoxes(segments, &stroke_boxes);
    std::vector<GpuSegment>& tile_segments = state_.frame_scratch.path_tile_segments;
    for (int row = row_begin; row <= row_end; ++row) {
      for (int column = column_begin; column <= column_end; ++column) {
        const float tile_x0 = static_cast<float>(column) * kTileSize;
        const float tile_y0 = static_cast<float>(row) * kTileSize;
        const wy_rect tile{
            std::max(tile_x0, padded.min_x), std::max(tile_y0, padded.min_y),
            std::min(tile_x0 + kTileSize, padded.max_x) - std::max(tile_x0, padded.min_x),
            std::min(tile_y0 + kTileSize, padded.max_y) - std::max(tile_y0, padded.min_y)};
        if (tile.w <= 0.0f || tile.h <= 0.0f) {
          continue;
        }
        const wy_rect guard = expand_tile(tile, aa_pad);
        const wy_rect search{guard.x - aa_pad, guard.y - aa_pad, guard.w + aa_pad * 2.0f,
                             guard.h + aa_pad * 2.0f};
        tile_segments.clear();
        for (size_t segment_index = 0; segment_index < segments.size(); ++segment_index) {
          const PathSegmentBox& primitive = stroke_boxes[segment_index];
          if (!primitive.valid) {
            continue;
          }
          const wy_rect primitive_rect{primitive.min_x, primitive.min_y,
                                       primitive.max_x - primitive.min_x,
                                       primitive.max_y - primitive.min_y};
          if (!RectIntersects(primitive_rect, search)) {
            continue;
          }
          tile_segments.push_back(segments[segment_index]);
        }
        if (tile_segments.empty()) {
          continue;
        }
        if (!emit(tile_segments, 0, tile_segments.size(), expand_tile(tile, aa_pad), tile, true)) {
          return false;
        }
      }
    }
    return true;
  }
  // A filled chart/polygon has a wide covered area and a long contour. Binning
  // it into tile-local segments plus an exact backdrop step function keeps the
  // per-fragment loop proportional to nearby edges instead of the whole path.
  const bool tiled_fill_kind =
      pipeline == PipelineKind::kPath || pipeline == PipelineKind::kPathMask;
  if (!stroke && state_.path_fill_tiling_enabled && tiled_fill_kind &&
      segments.size() >= kMinFillTileSegments && fill_spans_tiles) {
    std::vector<FillTileJob>& jobs = state_.frame_scratch.fill_tile_jobs;
    size_t job_count = 0;
    uint64_t tile_segments = 0;
    uint64_t backdrop_segments = 0;
    if (BuildFillTiles(segments, padded, aa_pad, &state_.frame_scratch.path_segment_boxes, &jobs,
                       &state_.frame_scratch.backdrop_events, &job_count, &tile_segments,
                       &backdrop_segments) &&
        job_count > 0 && segments_.size() + tile_segments <= kMaxGpuPathSegments) {
      FillTilingStats& stats = state_.frame_fill_tiling;
      const uint32_t tile_draws = static_cast<uint32_t>(job_count);
      if (pipeline == PipelineKind::kPathMask) {
        stats.mask_commands_tiled += 1;
        stats.mask_tile_draws += tile_draws;
        stats.mask_tile_segments += tile_segments;
        stats.mask_backdrop_segments += backdrop_segments;
      } else {
        stats.fill_commands_tiled += 1;
        stats.fill_tile_draws += tile_draws;
        stats.fill_tile_segments += tile_segments;
        stats.fill_backdrop_segments += backdrop_segments;
      }
      for (size_t job_index = 0; job_index < job_count; ++job_index) {
        const FillTileJob& job = jobs[job_index];
        if (!emit(job.segments, 0, job.segments.size(), expand_tile(job.quad, aa_pad), job.quad,
                  true)) {
          return false;
        }
      }
      return true;
    }
    state_.frame_fill_tiling.fill_tiling_fallbacks += 1;
  }
  const wy_rect full{padded.min_x, padded.min_y, padded.max_x - padded.min_x,
                     padded.max_y - padded.min_y};
  return emit(segments, 0, segments.size(), full, full, false);
}

bool DrawList::EmitText(wy_context* ctx, const PaintText& text, Target* target, const Target* clip,
                        float opacity) {
  if (ctx == nullptr || text.text.empty()) {
    return true;
  }
  const Font* font = ResolveContextFont(ctx, text.style.font);
  if (font == nullptr || !font->valid()) {
    return true;
  }
  const Affine2D& transform = text.state.transform;
  const float det = std::fabs(transform.m[0] * transform.m[3] - transform.m[1] * transform.m[2]);
  // An axis-aligned uniform transform maps a glyph bitmap 1:1 onto physical
  // pixels after the glyph is rasterized at `pixel_scale`, so the atlas can be
  // sampled nearest and the final quad can be placed on integer device pixels.
  // Rotation, skew, and anisotropic scale keep the filtered local-quad path.
  const bool axis_aligned_text = std::fabs(transform.m[1]) <= 1.0e-6f &&
                                 std::fabs(transform.m[2]) <= 1.0e-6f && transform.m[0] > 1.0e-6f &&
                                 std::fabs(transform.m[0] - transform.m[3]) <= 1.0e-6f;
  const float pixel_scale = axis_aligned_text ? transform.m[0] : std::max(0.01f, std::sqrt(det));
  const float physical_size = text.style.size * pixel_scale;
  const float line_height =
      text.style.line_height > 0.0f ? text.style.line_height : text.style.size * 1.2f;
  Color color = ColorFromWy(text.style.color);
  color.a *= opacity;
  TextLayoutOptions options;
  options.size = text.style.size;
  options.line_height = line_height;
  options.letter_spacing = text.style.letter_spacing;
  options.max_width = text.wrap_width;
  options.pixel_scale = pixel_scale;
  options.wrap = text.wrap_width > 0.0f ? text.style.wrap : 0;
  options.ellipsis = text.style.wrap == 0 && text.wrap_width > 0.0f;
  const std::shared_ptr<const TextLayout> layout = font->LayoutTextShared(text.text, options);
  if (layout == nullptr) {
    return true;
  }

  // Atlas phases: 4x4 for body text, 2x2 for medium text. Explicit Canvas text
  // keeps horizontal subpixel positioning above 1x; retained layout text snaps
  // each glyph origin and uses phase zero. Vertical origins are always snapped
  // to the physical pixel grid: fractional baselines add vertical blur to
  // horizontal stems without improving glyph advances. Glyphs larger than the
  // path-fallback threshold bypass the atlas entirely and are tessellated into
  // the analytic path pipeline.
  const int phase_steps = physical_size <= 64.0f ? 4 : 2;
  const bool use_subpixel = pixel_scale > 1.0001f;
  const bool apply_contrast = physical_size < 48.0f;
  SDL_GPUTexture* batch_texture = nullptr;
  bool batch_nearest = false;
  uint32_t batch_first = 0;
  const auto flush_atlas = [&]() {
    if (batch_texture == nullptr) {
      return;
    }
    const uint32_t count = static_cast<uint32_t>(vertices_.size()) - batch_first;
    if (count > 0) {
      std::array<uint8_t, 96> uniform = {};
      EmitDraw(target, PipelineKind::kGlyph, batch_texture, state_.white,
               clip != nullptr ? clip->texture : state_.white, state_.white, batch_first, count,
               uniform, 0, batch_nearest ? state_.sampler_nearest : state_.sampler_linear);
      ++atlas_draws_;
    }
    batch_texture = nullptr;
  };
  const auto append_atlas_quad = [&](SDL_GPUTexture* texture, float left, float top, float right,
                                     float bottom, float u0, float v0, float u1, float v1) {
    if (texture != batch_texture || batch_nearest) {
      flush_atlas();
      batch_texture = texture;
      batch_nearest = false;
      batch_first = static_cast<uint32_t>(vertices_.size());
    }
    AppendQuadVertices(&vertices_, target, transform, left, top, right, bottom, u0, v0, u1, v1,
                       color, static_cast<int>(width_), static_cast<int>(height_), nullptr, clip);
  };
  // Appends an axis-aligned glyph quad already expressed in physical frame
  // pixels. `left`/`top`/`width`/`height` are integers after the glyph origin
  // has been snapped, so one atlas texel maps to exactly one target pixel and
  // nearest sampling reproduces the rasterized coverage without resampling.
  const auto append_device_quad = [&](SDL_GPUTexture* texture, float left, float top, float width,
                                      float height, float u0, float v0, float u1, float v1) {
    if (texture != batch_texture || !batch_nearest) {
      flush_atlas();
      batch_texture = texture;
      batch_nearest = true;
      batch_first = static_cast<uint32_t>(vertices_.size());
    }
    const float right = left + width;
    const float bottom = top + height;
    const auto vertex = [&](float x, float y, float u, float v) {
      AppendVertex(&vertices_, target, x, y, u, v, color, 0.0f, 0.0f, static_cast<int>(width_),
                   static_cast<int>(height_), nullptr, clip);
    };
    vertex(left, top, u0, v0);
    vertex(right, top, u1, v0);
    vertex(right, bottom, u1, v1);
    vertex(left, top, u0, v0);
    vertex(right, bottom, u1, v1);
    vertex(left, bottom, u0, v1);
  };
  // Places one resolved atlas cell at the raster origin. Both the early lookup
  // and the pack-after-raster path share this placement so their vertices stay
  // identical.
  const auto append_atlas_entry = [&](const GlyphAtlasEntry& entry, float origin_x,
                                      float origin_y) {
    ++atlas_glyphs_;
    if (axis_aligned_text) {
      append_device_quad(entry.texture, origin_x + static_cast<float>(entry.x_offset),
                         origin_y + static_cast<float>(entry.y_offset),
                         static_cast<float>(entry.width), static_cast<float>(entry.height),
                         entry.u0, entry.v0, entry.u1, entry.v1);
    } else {
      const float left = (origin_x + static_cast<float>(entry.x_offset)) / pixel_scale;
      const float top = (origin_y + static_cast<float>(entry.y_offset)) / pixel_scale;
      append_atlas_quad(entry.texture, left, top,
                        left + static_cast<float>(entry.width) / pixel_scale,
                        top + static_cast<float>(entry.height) / pixel_scale, entry.u0, entry.v0,
                        entry.u1, entry.v1);
    }
  };
  const auto emit_outline = [&](const TextGlyph& glyph, float pen, float baseline) -> bool {
    GlyphOutline outline =
        font->OutlineGlyph(glyph.face, glyph.glyph, glyph.by_codepoint, physical_size);
    if (outline.verbs.empty()) {
      return false;
    }
    PaintPath glyph_path;
    glyph_path.color = text.style.color;
    glyph_path.fill_rule = WY_FILL_NONZERO;
    glyph_path.stroke = false;
    glyph_path.state = text.state;
    const auto to_local = [&](float outline_x, float outline_y, float* local_x, float* local_y) {
      *local_x = pen + glyph.x_offset + outline_x / pixel_scale;
      *local_y = baseline - glyph.y_offset + outline_y / pixel_scale;
    };
    for (const GlyphOutlineVerb& source : outline.verbs) {
      PathVerb verb;
      switch (source.kind) {
        case GlyphOutlineKind::kMoveTo:
          verb.kind = PathVerbKind::kMoveTo;
          to_local(source.values[0], source.values[1], &verb.values[0], &verb.values[1]);
          break;
        case GlyphOutlineKind::kLineTo:
          verb.kind = PathVerbKind::kLineTo;
          to_local(source.values[0], source.values[1], &verb.values[0], &verb.values[1]);
          break;
        case GlyphOutlineKind::kQuadTo:
          verb.kind = PathVerbKind::kQuadTo;
          to_local(source.values[0], source.values[1], &verb.values[0], &verb.values[1]);
          to_local(source.values[2], source.values[3], &verb.values[2], &verb.values[3]);
          break;
        case GlyphOutlineKind::kCubicTo:
          verb.kind = PathVerbKind::kCubicTo;
          to_local(source.values[0], source.values[1], &verb.values[0], &verb.values[1]);
          to_local(source.values[2], source.values[3], &verb.values[2], &verb.values[3]);
          to_local(source.values[4], source.values[5], &verb.values[4], &verb.values[5]);
          break;
        case GlyphOutlineKind::kClose:
          verb.kind = PathVerbKind::kClose;
          break;
      }
      glyph_path.verbs.push_back(verb);
    }
    std::vector<GpuSegment>& segments = state_.frame_scratch.path_segments;
    segments.clear();
    Bounds bounds;
    if (!BuildPathGeometryWithScratch(glyph_path.verbs, glyph_path, MaxTransformScale(transform),
                                      &segments, &bounds, &state_.frame_scratch.path_flatten_points,
                                      &state_.frame_scratch.path_flatten_contours)) {
      return false;
    }
    flush_atlas();
    if (!EmitPathPrimitives(glyph_path, segments, bounds, state_.white, target, clip, opacity)) {
      return false;
    }
    ++path_glyphs_;
    return true;
  };

  float baseline = text.position.y;
  bool ok = true;
  std::vector<GlyphAtlasUpload>& atlas_uploads = state_.frame_scratch.glyph_uploads;
  for (const TextLine& line : layout->lines) {
    // LayoutText emits glyphs in visual order, so advancing the pen by
    // x_advance paints the line left to right. text.position is the local
    // text origin; the node transform is applied by AppendQuadVertices and
    // must not be folded into the pen here.
    float pen = text.position.x;
    if (text.box_width > 0.0f && text.style.align == 1) {
      pen += (text.box_width - line.align_width) * 0.5f;
    } else if (text.box_width > 0.0f && text.style.align == 2) {
      pen += text.box_width - line.align_width;
    }
    for (const TextGlyph& glyph : line.glyphs) {
      bool emitted = false;
      if (physical_size > kGlyphPathFallbackSize) {
        if (emit_outline(glyph, pen, baseline)) {
          emitted = true;
        }
      }
      if (!emitted) {
        // Axis-aligned text is placed in physical pixels. Folding the transform
        // translation into the raster origin keeps a fractional layout or scroll
        // offset from resampling an already rasterized bitmap: layout text also
        // rounds each glyph origin so half-pixel logical positions do not split
        // hinted stems across two columns. Canvas text keeps its explicit
        // subpixel phase. Rotated and anisotropic text keeps the local path.
        float raster_origin_x = 0.0f;
        float raster_origin_y = 0.0f;
        int phase_x = 0;
        float shift_x = 0.0f;
        if (axis_aligned_text) {
          const float pen_device = pen * pixel_scale + transform.m[4];
          const float baseline_device = baseline * pixel_scale + transform.m[5];
          const float pen_origin =
              text.snap_origin ? std::floor(pen_device + 0.5f)
                               : (use_subpixel ? pen_device : std::floor(pen_device + 0.5f));
          const float baseline_origin = std::floor(baseline_device + 0.5f);
          const float origin_x = pen_origin + glyph.x_offset * pixel_scale;
          const float origin_y = baseline_origin - glyph.y_offset * pixel_scale;
          raster_origin_y = std::floor(origin_y + 0.5f);
          if (text.snap_origin) {
            raster_origin_x = std::floor(origin_x + 0.5f);
          } else if (use_subpixel) {
            raster_origin_x = std::floor(origin_x);
            const float fraction_x = origin_x - raster_origin_x;
            const float phase_scale = static_cast<float>(phase_steps);
            phase_x = std::clamp(static_cast<int>(std::floor(fraction_x * phase_scale + 0.5f)), 0,
                                 phase_steps - 1);
            shift_x = static_cast<float>(phase_x) / phase_scale;
          } else {
            raster_origin_x = std::floor(origin_x + 0.5f);
          }
        } else {
          const float pen_origin =
              use_subpixel ? pen * pixel_scale : std::floor(pen * pixel_scale + 0.5f);
          const float baseline_origin = std::floor(baseline * pixel_scale + 0.5f);
          const float origin_x = pen_origin + glyph.x_offset * pixel_scale;
          const float origin_y = baseline_origin - glyph.y_offset * pixel_scale;
          raster_origin_x = use_subpixel ? std::floor(origin_x) : origin_x;
          raster_origin_y = std::floor(origin_y + 0.5f);
          const float fraction_x = origin_x - raster_origin_x;
          const float phase_scale = static_cast<float>(phase_steps);
          phase_x =
              use_subpixel ? static_cast<int>(std::floor(fraction_x * phase_scale + 0.5f)) : 0;
          phase_x = std::clamp(phase_x, 0, phase_steps - 1);
          shift_x = static_cast<float>(phase_x) / phase_scale;
        }
        const int phase_y = 0;
        const int physical_size_int = std::max(1, static_cast<int>(std::lround(physical_size)));
        const uint64_t key = GlyphAtlasKey(text.style.font, glyph.face, glyph.glyph,
                                           glyph.by_codepoint, physical_size_int, phase_x, phase_y);
        GlyphAtlasEntry entry;
        if (LookupGlyphAtlasEntry(state_, key, &entry)) {
          append_atlas_entry(entry, raster_origin_x, raster_origin_y);
        } else {
          const GlyphBitmap bitmap =
              glyph.by_codepoint
                  ? font->Rasterize(glyph.glyph, physical_size, shift_x, 0.0f,
                                    GlyphRasterMode::kGrayscale)
                  : font->RasterizeGlyphOnFace(glyph.face, glyph.glyph, physical_size, shift_x,
                                               0.0f, GlyphRasterMode::kGrayscale);
          if (bitmap.width != 0 && bitmap.height != 0) {
            atlas_uploads.clear();
            if (AcquireGlyphAtlasEntry(state_, key, bitmap, apply_contrast, &entry,
                                       &atlas_uploads)) {
              for (const GlyphAtlasUpload& upload : atlas_uploads) {
                if (!QueueGlyphAtlasUpload(upload)) {
                  ok = false;
                  break;
                }
              }
              atlas_uploads.clear();
              if (!ok) {
                break;
              }
              append_atlas_entry(entry, raster_origin_x, raster_origin_y);
            } else {
              // All atlas pages are full. Keep the glyph visible through the
              // bounded per-glyph texture path; a steady atlas-backed frame keeps
              // glyph_atlas_fallbacks at zero.
              SDL_GPUTexture* texture =
                  GlyphFallbackTexture(text.style.font, glyph.face, glyph.glyph, glyph.by_codepoint,
                                       phase_x, phase_y, bitmap, physical_size, apply_contrast);
              if (texture != state_.white) {
                flush_atlas();
                const uint32_t first = static_cast<uint32_t>(vertices_.size());
                if (axis_aligned_text) {
                  const float left = raster_origin_x + static_cast<float>(bitmap.x_offset);
                  const float top = raster_origin_y + static_cast<float>(bitmap.y_offset);
                  const float right = left + static_cast<float>(bitmap.width);
                  const float bottom = top + static_cast<float>(bitmap.height);
                  const auto vertex = [&](float x, float y, float u, float v) {
                    AppendVertex(&vertices_, target, x, y, u, v, color, 0.0f, 0.0f,
                                 static_cast<int>(width_), static_cast<int>(height_), nullptr,
                                 clip);
                  };
                  vertex(left, top, 0.0f, 0.0f);
                  vertex(right, top, 1.0f, 0.0f);
                  vertex(right, bottom, 1.0f, 1.0f);
                  vertex(left, top, 0.0f, 0.0f);
                  vertex(right, bottom, 1.0f, 1.0f);
                  vertex(left, bottom, 0.0f, 1.0f);
                } else {
                  const float left =
                      (raster_origin_x + static_cast<float>(bitmap.x_offset)) / pixel_scale;
                  const float top =
                      (raster_origin_y + static_cast<float>(bitmap.y_offset)) / pixel_scale;
                  AppendQuadVertices(&vertices_, target, transform, left, top,
                                     left + static_cast<float>(bitmap.width) / pixel_scale,
                                     top + static_cast<float>(bitmap.height) / pixel_scale, 0.0f,
                                     0.0f, 1.0f, 1.0f, color, static_cast<int>(width_),
                                     static_cast<int>(height_), nullptr, clip);
                }
                std::array<uint8_t, 96> uniform = {};
                EmitDraw(target, PipelineKind::kQuad, texture, state_.white,
                         clip != nullptr ? clip->texture : state_.white, state_.white, first, 6,
                         uniform, 0,
                         axis_aligned_text ? state_.sampler_nearest : state_.sampler_linear);
              }
            }
          }
        }
      }
      pen += glyph.x_advance + text.style.letter_spacing;
    }
    if (!ok) {
      break;
    }
    baseline += line_height;
  }
  flush_atlas();
  return ok;
}

}  // namespace wenyi::gpu
