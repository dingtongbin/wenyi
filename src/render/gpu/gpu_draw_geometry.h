// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "gpu_internal.h"
#include "paint/frame_snapshot.h"

namespace wenyi::gpu {

struct Bounds {
  float min_x = std::numeric_limits<float>::infinity();
  float min_y = std::numeric_limits<float>::infinity();
  float max_x = -std::numeric_limits<float>::infinity();
  float max_y = -std::numeric_limits<float>::infinity();

  bool valid() const { return std::isfinite(min_x) && min_x <= max_x && min_y <= max_y; }

  void Include(float x, float y) {
    min_x = std::min(min_x, x);
    min_y = std::min(min_y, y);
    max_x = std::max(max_x, x);
    max_y = std::max(max_y, y);
  }
};

void IncludePrimitiveBounds(Bounds* bounds, float x, float y, float margin);

// Maximum physical-pixel error allowed when the software reference's fixed
// curve subdivision is too coarse for a large high-DPI curve. Ordinary UI
// curves stay on the reference vertices; only intervals that can exceed this
// tolerance are adaptively refined using `device_scale`.
constexpr float kMaxCurveDeviationPixels = 0.25f;

// Largest singular value of a 2D affine transform. It is the worst-case
// physical-pixel scale of a local unit in any direction and is used by callers
// for culling and cache keys.
float MaxTransformScale(const Affine2D& transform);

// True when a stroke's centerline segments define the exact stroke region as
// their capsule dilation (round joins/caps) or within negligible join-cut
// error (miter/bevel joins whose turns are nearly collinear and whose open
// contours are round-capped). Such strokes filter to kind-0 centerline
// primitives and use one true signed distance in the path shader.
bool StrokeUsesCapsuleCoverage(const PaintPath& path, const std::vector<GpuSegment>& segments);

// Flattens a paint path and encodes it as the GPU primitive stream consumed by
// the path fragment shader. Curves start from the same fixed subdivision as
// the software reference (16 quadratic, 24 cubic chords, 8 per rounded-rect
// arc, 64 per full ellipse) so normal geometry matches the reference backend,
// and refine only intervals whose physical error can exceed
// `kMaxCurveDeviationPixels`. Fills emit contour edges; strokes emit
// butt-ended segment rectangles plus cap/join primitives from the shared exact
// geometry (or centerline-only primitives when capsule coverage applies).
bool BuildPathGeometry(const std::vector<PathVerb>& verbs, const PaintPath& path,
                       float device_scale, std::vector<GpuSegment>* segments, Bounds* bounds);

// Same build step using caller-owned flattening scratch so repeated builds do
// not allocate contour storage. Both scratch vectors may be reused across calls.
bool BuildPathGeometryWithScratch(const std::vector<PathVerb>& verbs, const PaintPath& path,
                                  float device_scale, std::vector<GpuSegment>* segments,
                                  Bounds* bounds, std::vector<PathPoint>* points,
                                  std::vector<PathContourRange>* contours);

// Hash-keyed retained geometry. `cacheable` is true only for a command whose
// content hash matched the previous frame, so animated paths are never inserted.
// The cached entry also records `device_scale`; a transform/scale change
// invalidates it even when the content hash collides.
bool BuildPathGeometryCached(GpuState& state, uint64_t key, bool cacheable,
                             const std::vector<PathVerb>& verbs, const PaintPath& path,
                             float device_scale, std::vector<GpuSegment>* segments, Bounds* bounds);
// Same cache lookup, but leaves `*segments` pointing at the retained cache entry
// on a hit and uses `scratch` for a rebuild instead of copying the segment stream
// into the caller's vector. Internal draw emitters use this to avoid one full
// geometry copy per static path or clip mask per frame.
bool ResolvePathGeometryCached(GpuState& state, uint64_t key, bool cacheable,
                               const std::vector<PathVerb>& verbs, const PaintPath& path,
                               float device_scale, std::vector<GpuSegment>* scratch,
                               const std::vector<GpuSegment>** segments, Bounds* bounds);

// Maps a world-space position into the active target's clip space. `su/sv`
// always stay in full-frame normalized coordinates because the composite
// snapshot samples those textures with screen UVs; `screen_uv_rect` overrides
// them only for bounded destination snapshots. `clip_target` supplies the
// per-vertex coordinates for the bound clip texture: a bounded R8 mask maps
// world positions into that mask's content rectangle, while null means the
// white unclipped binding.
void AppendVertex(std::vector<Vertex>* vertices, const Target* target, float world_x, float world_y,
                  float u, float v, const Color& color, float local_x, float local_y, int width,
                  int height, const wy_rect* screen_uv_rect, const Target* clip_target);

void AppendQuadVertices(std::vector<Vertex>* vertices, const Target* target,
                        const Affine2D& transform, float x0, float y0, float x1, float y1, float u0,
                        float v0, float u1, float v1, const Color& color, int width, int height,
                        const wy_rect* screen_uv_rect = nullptr,
                        const Target* clip_target = nullptr);

// Packs one rounded-rectangle draw for the uniform-buffer rect batch pipeline.
// Computes the same padded-quad corner values AppendQuadVertices would emit and
// returns them together with the target-space op bounds AppendOpScissors used.
RectBatchInstance BuildRectBatchInstance(const Target* target, const Affine2D& transform, float x0,
                                         float y0, float x1, float y1, const Color& color,
                                         float opacity, float aa, const Target* clip_target,
                                         const wy_rect& rect, const float radii[4],
                                         float* bounds_min_x, float* bounds_min_y,
                                         float* bounds_max_x, float* bounds_max_y);

void AppendWorldQuad(std::vector<Vertex>* vertices, const Target* target, float x0, float y0,
                     float x1, float y1, const Color& color, int width, int height,
                     const wy_rect* screen_uv_rect = nullptr, const Target* clip_target = nullptr);

}  // namespace wenyi::gpu
