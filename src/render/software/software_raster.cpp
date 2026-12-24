// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

namespace wenyi::software {

bool RasterizeStrokeMask(Surface& surface, const PaintPath& path, const PaintState& state,
                         const StrokeGeometry& geometry, const Affine2D& inverse,
                         const std::vector<Clip>& clips) {
  if (!state.antialias) {
    return false;
  }
  const Affine2D& transform = state.transform;
  const float scale_x = std::hypot(transform.m[0], transform.m[1]);
  const float scale_y = std::hypot(transform.m[2], transform.m[3]);
  const float axis_dot = transform.m[0] * transform.m[2] + transform.m[1] * transform.m[3];
  if (scale_x <= 0.0001f || std::fabs(scale_x - scale_y) > 0.001f || std::fabs(axis_dot) > 0.001f) {
    return false;
  }
  if (geometry.segments.empty() && geometry.circles.empty() && geometry.triangles.empty()) {
    return true;
  }
  SoftwareScratch* scratch = CurrentSoftwareScratch();
  std::optional<SoftwareScratch> local_scratch;
  if (scratch == nullptr) {
    local_scratch.emplace();
    scratch = &*local_scratch;
  }
  const float half = std::max(0.25f, path.stroke_width * 0.5f) * scale_x;
  std::vector<Segment>& segments = scratch->world_segments;
  segments.clear();
  segments.reserve(geometry.segments.size());
  Bounds bounds;
  auto include_world = [&](float x, float y, float padding) {
    Include(&bounds, x - padding, y - padding);
    Include(&bounds, x + padding, y + padding);
  };
  for (const Segment& segment : geometry.segments) {
    Segment world;
    AffineApply(transform, segment.ax, segment.ay, &world.ax, &world.ay);
    AffineApply(transform, segment.bx, segment.by, &world.bx, &world.by);
    segments.push_back(world);
    include_world(world.ax, world.ay, half);
    include_world(world.bx, world.by, half);
  }
  std::vector<Circle>& circles = scratch->stroke_circles;
  circles.clear();
  circles.reserve(geometry.circles.size());
  for (const Circle& circle : geometry.circles) {
    Circle world;
    AffineApply(transform, circle.x, circle.y, &world.x, &world.y);
    world.r = circle.r * scale_x;
    circles.push_back(world);
    include_world(world.x, world.y, world.r);
  }
  std::vector<Triangle>& triangles = scratch->stroke_triangles;
  triangles.clear();
  triangles.reserve(geometry.triangles.size());
  for (const Triangle& triangle : geometry.triangles) {
    Triangle world;
    AffineApply(transform, triangle.ax, triangle.ay, &world.ax, &world.ay);
    AffineApply(transform, triangle.bx, triangle.by, &world.bx, &world.by);
    AffineApply(transform, triangle.cx, triangle.cy, &world.cx, &world.cy);
    triangles.push_back(world);
    include_world(world.ax, world.ay, 0.0f);
    include_world(world.bx, world.by, 0.0f);
    include_world(world.cx, world.cy, 0.0f);
  }
  int clip_x0 = 0;
  int clip_y0 = 0;
  int clip_x1 = surface.width;
  int clip_y1 = surface.height;
  if (!clips.empty() &&
      !ComputeClipPixelScissor(clips, surface, &clip_x0, &clip_y0, &clip_x1, &clip_y1)) {
    return true;
  }
  const int x0 = std::max(clip_x0, static_cast<int>(std::floor(bounds.min_x)));
  const int y0 = std::max(clip_y0, static_cast<int>(std::floor(bounds.min_y)));
  const int x1 = std::min(clip_x1, static_cast<int>(std::ceil(bounds.max_x)));
  const int y1 = std::min(clip_y1, static_cast<int>(std::ceil(bounds.max_y)));
  if (x0 >= x1 || y0 >= y1) {
    return true;
  }
  const bool shape_clips = HasShapeClips(clips);
  ClipRowEvaluator clip_eval;
  if (shape_clips && !clip_eval.Initialize(clips, surface)) {
    return true;
  }
  constexpr int kSubSamples = 8;
  const float sample_offsets[kSubSamples] = {
      (0.5f) / kSubSamples, (1.5f) / kSubSamples, (2.5f) / kSubSamples, (3.5f) / kSubSamples,
      (4.5f) / kSubSamples, (5.5f) / kSubSamples, (6.5f) / kSubSamples, (7.5f) / kSubSamples};
  // Scratch bitsets persist on the bound worker scratch so clearing only
  // touched pixels avoids zeroing the whole bounding box on every stroke.
  std::vector<uint64_t>& bits = scratch->stroke_bits;
  std::vector<TouchedPixel>& touched = scratch->stroke_touched;
  const int columns = x1 - x0;
  const size_t pixel_count = static_cast<size_t>(columns) * static_cast<size_t>(y1 - y0);
  if (bits.size() < pixel_count) {
    bits.resize(pixel_count, 0);
  }
  touched.clear();
  auto mark = [&](int px, int py, int sx, int sy) {
    const size_t index =
        static_cast<size_t>(py - y0) * static_cast<size_t>(columns) + static_cast<size_t>(px - x0);
    if (bits[index] == 0) {
      touched.push_back(TouchedPixel{px, py, index});
    }
    bits[index] |= uint64_t{1} << (sy * kSubSamples + sx);
  };
  for (const Segment& segment : segments) {
    const float vx = segment.bx - segment.ax;
    const float vy = segment.by - segment.ay;
    const float length_sq = vx * vx + vy * vy;
    if (length_sq <= 0.000001f) {
      continue;
    }
    const float threshold = half * std::sqrt(length_sq) + 0.000001f;
    const int sx0 =
        std::max(x0, static_cast<int>(std::floor(std::min(segment.ax, segment.bx) - half)));
    const int sx1 =
        std::min(x1, static_cast<int>(std::ceil(std::max(segment.ax, segment.bx) + half)) + 1);
    const int sy_limit0 =
        std::max(y0, static_cast<int>(std::floor(std::min(segment.ay, segment.by) - half)));
    const int sy_limit1 =
        std::min(y1, static_cast<int>(std::ceil(std::max(segment.ay, segment.by) + half)) + 1);
    const float x_min = std::min(segment.ax, segment.bx);
    const float x_max = std::max(segment.ax, segment.bx);
    for (int px = sx0; px < sx1; ++px) {
      const float column_left = static_cast<float>(px);
      const float column_right = static_cast<float>(px + 1);
      int py0 = sy_limit0;
      int py1 = sy_limit1;
      if (vx == 0.0f) {
        if (segment.ax < column_left - half - 1.0f || segment.ax > column_right + half + 1.0f) {
          continue;
        }
      } else {
        const float slab_left = column_left - half - 1.0f;
        const float slab_right = column_right + half + 1.0f;
        if (slab_right < x_min || slab_left > x_max) {
          continue;
        }
        const float xa = std::max(x_min, slab_left);
        const float xb = std::min(x_max, slab_right);
        if (xb < xa) {
          continue;
        }
        const float ya = segment.ay + (xa - segment.ax) / vx * vy;
        const float yb = segment.ay + (xb - segment.ax) / vx * vy;
        const float low_y = std::min(ya, yb) - half - 1.5f;
        const float high_y = std::max(ya, yb) + half + 1.5f;
        py0 = std::max(py0, static_cast<int>(std::floor(low_y)));
        py1 = std::min(py1, static_cast<int>(std::ceil(high_y)) + 1);
      }
      for (int py = py0; py < py1; ++py) {
        for (int sy = 0; sy < kSubSamples; ++sy) {
          const float sample_y = static_cast<float>(py) + sample_offsets[sy];
          for (int sx = 0; sx < kSubSamples; ++sx) {
            const float sample_x = static_cast<float>(px) + sample_offsets[sx];
            const float dx = sample_x - segment.ax;
            const float dy = sample_y - segment.ay;
            const float cross = dx * vy - dy * vx;
            if (std::fabs(cross) > threshold) {
              continue;
            }
            const float t = (dx * vx + dy * vy) / length_sq;
            if (t < 0.0f || t > 1.0f) {
              continue;
            }
            mark(px, py, sx, sy);
          }
        }
      }
    }
  }
  for (const Circle& circle : circles) {
    const int sx0 = std::max(x0, static_cast<int>(std::floor(circle.x - circle.r)));
    const int sx1 = std::min(x1, static_cast<int>(std::ceil(circle.x + circle.r)) + 1);
    const int sy0 = std::max(y0, static_cast<int>(std::floor(circle.y - circle.r)));
    const int sy1 = std::min(y1, static_cast<int>(std::ceil(circle.y + circle.r)) + 1);
    for (int px = sx0; px < sx1; ++px) {
      float min_dx = 0.0f;
      if (circle.x < static_cast<float>(px)) {
        min_dx = static_cast<float>(px) - circle.x;
      } else if (circle.x > static_cast<float>(px + 1)) {
        min_dx = circle.x - static_cast<float>(px + 1);
      }
      if (min_dx > circle.r + 1.0f) {
        continue;
      }
      float remaining = circle.r * circle.r - min_dx * min_dx;
      if (remaining < 0.0f) {
        remaining = 0.0f;
      }
      const float extent_y = std::sqrt(remaining) + 1.0f;
      const int py0 = std::max(sy0, static_cast<int>(std::floor(circle.y - extent_y)));
      const int py1 = std::min(sy1, static_cast<int>(std::ceil(circle.y + extent_y)) + 1);
      for (int py = py0; py < py1; ++py) {
        for (int sy = 0; sy < kSubSamples; ++sy) {
          const float sample_y = static_cast<float>(py) + sample_offsets[sy];
          for (int sx = 0; sx < kSubSamples; ++sx) {
            const float sample_x = static_cast<float>(px) + sample_offsets[sx];
            if (std::hypot(sample_x - circle.x, sample_y - circle.y) <= circle.r) {
              mark(px, py, sx, sy);
            }
          }
        }
      }
    }
  }
  for (const Triangle& triangle : triangles) {
    const int sx0 = std::max(
        x0, static_cast<int>(std::floor(std::min({triangle.ax, triangle.bx, triangle.cx}))));
    const int sx1 = std::min(
        x1, static_cast<int>(std::ceil(std::max({triangle.ax, triangle.bx, triangle.cx}))) + 1);
    const int sy0 = std::max(
        y0, static_cast<int>(std::floor(std::min({triangle.ay, triangle.by, triangle.cy}))));
    const int sy1 = std::min(
        y1, static_cast<int>(std::ceil(std::max({triangle.ay, triangle.by, triangle.cy}))) + 1);
    for (int py = sy0; py < sy1; ++py) {
      for (int sy = 0; sy < kSubSamples; ++sy) {
        const float sample_y = static_cast<float>(py) + sample_offsets[sy];
        for (int px = sx0; px < sx1; ++px) {
          for (int sx = 0; sx < kSubSamples; ++sx) {
            const float sample_x = static_cast<float>(px) + sample_offsets[sx];
            if (PointInTriangle(sample_x, sample_y, triangle)) {
              mark(px, py, sx, sy);
            }
          }
        }
      }
    }
  }
  if (shape_clips) {
    std::sort(touched.begin(), touched.end(),
              [](const TouchedPixel& a, const TouchedPixel& b) { return a.index < b.index; });
  }
  int evaluated_row = -1;
  for (const TouchedPixel& pixel : touched) {
    const int covered = std::popcount(bits[pixel.index]);
    bits[pixel.index] = 0;
    if (covered == 0) {
      continue;
    }
    float clip_coverage = 1.0f;
    if (shape_clips) {
      if (pixel.y != evaluated_row) {
        clip_eval.BuildRowBands(pixel.y);
        evaluated_row = pixel.y;
      }
      clip_coverage = clip_eval.ColumnCoverage(pixel.x);
      if (clip_coverage <= 0.0f) {
        continue;
      }
    }
    float lx = 0.0f;
    float ly = 0.0f;
    AffineApply(inverse, static_cast<float>(pixel.x) + 0.5f, static_cast<float>(pixel.y) + 0.5f,
                &lx, &ly);
    Color color =
        path.use_gradient ? SampleGradient(path.gradient, lx, ly) : FromWyColor(path.color);
    color.a *= static_cast<float>(covered) / (kSubSamples * kSubSamples) * clip_coverage;
    BlendCoverage(surface, pixel.x, pixel.y, color, 1.0f, state.opacity, state.blend);
  }
  return true;
}

void DrawPathDirect(Surface& surface, const PaintPath& path, const PaintState& state,
                    const std::vector<Clip>& clips) {
  if (path.verbs.empty()) {
    return;
  }
  Affine2D inverse;
  if (!AffineInvert(state.transform, &inverse)) {
    return;
  }
  // Analytic shapes do not need flattened segments; try the SDF path before
  // paying for curve flattening. Axis-aligned rect clips run the same analytic
  // path with scissor bounds; shape clips fall back to the clipped scanline
  // fill unless every active clip provably covers the shape bounds.
  const std::vector<Clip> no_clips;
  if (!path.stroke && path.shape != PaintShapeKind::kNone) {
    bool shape_covered = false;
    if (!clips.empty()) {
      const Bounds shape_local{path.shape_rect.x, path.shape_rect.y,
                               path.shape_rect.x + path.shape_rect.w,
                               path.shape_rect.y + path.shape_rect.h};
      Bounds shape_world;
      TransformBounds(AffineMultiply(state.transform, path.shape_transform), shape_local,
                      &shape_world);
      shape_covered = ClipSetCoversBounds(clips, shape_world.min_x, shape_world.min_y,
                                          shape_world.max_x, shape_world.max_y);
    }
    const std::vector<Clip>& shape_clips = shape_covered ? no_clips : clips;
    if (RasterizeShapeSdf(surface, path, state, shape_clips)) {
      return;
    }
  }
  SoftwareScratch* scratch = CurrentSoftwareScratch();
  std::optional<SoftwareScratch> local_scratch;
  if (scratch == nullptr) {
    local_scratch.emplace();
    scratch = &*local_scratch;
  }
  std::vector<Segment>& flatten = scratch->flatten_segments;
  flatten.clear();
  FlattenPath(path.verbs, flatten, path.stroke);
  if (flatten.empty()) {
    return;
  }
  Bounds local = SegmentBounds(flatten);
  if (path.stroke) {
    const float expand = std::max(0.25f, path.stroke_width * 0.5f);
    local.min_x -= expand;
    local.min_y -= expand;
    local.max_x += expand;
    local.max_y += expand;
  }
  Bounds world;
  TransformBounds(state.transform, local, &world);
  const bool clips_cover_path =
      !path.stroke && !clips.empty() &&
      ClipSetCoversBounds(clips, world.min_x, world.min_y, world.max_x, world.max_y);
  const std::vector<Clip>& path_clips = clips_cover_path ? no_clips : clips;
  ClipRowEvaluator clip_eval(path_clips, surface);
  if (!clip_eval.valid()) {
    return;
  }
  const bool shape_clips = clip_eval.has_shape_clips();
  if (!path.stroke) {
    std::vector<Segment>& world_segments = scratch->world_segments;
    world_segments.clear();
    world_segments.reserve(flatten.size());
    for (const Segment& segment : flatten) {
      Segment transformed;
      AffineApply(state.transform, segment.ax, segment.ay, &transformed.ax, &transformed.ay);
      AffineApply(state.transform, segment.bx, segment.by, &transformed.bx, &transformed.by);
      world_segments.push_back(transformed);
    }
    if (RasterizeFillScanline(surface, path, state, world_segments, inverse, path_clips)) {
      return;
    }
  }
  const int x0 = std::max(clip_eval.scissor_x0(), static_cast<int>(std::floor(world.min_x)));
  const int y0 = std::max(clip_eval.scissor_y0(), static_cast<int>(std::floor(world.min_y)));
  const int x1 = std::min(clip_eval.scissor_x1(), static_cast<int>(std::ceil(world.max_x)));
  const int y1 = std::min(clip_eval.scissor_y1(), static_cast<int>(std::ceil(world.max_y)));
  if (x0 >= x1 || y0 >= y1) {
    return;
  }
  const StrokeGeometry stroke = path.stroke ? BuildStroke(path, flatten) : StrokeGeometry{};
  if (path.stroke && RasterizeStrokeMask(surface, path, state, stroke, inverse, path_clips)) {
    return;
  }
  const float half = std::max(0.25f, path.stroke_width * 0.5f);
  const int kSamples = state.antialias ? 8 : 1;
  const auto shape_coverage = [&](int x, int y) {
    int covered = 0;
    for (int sy = 0; sy < kSamples; ++sy) {
      const float sample_y =
          static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) / static_cast<float>(kSamples);
      for (int sx = 0; sx < kSamples; ++sx) {
        const float sample_x =
            static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) / static_cast<float>(kSamples);
        float lx = 0.0f;
        float ly = 0.0f;
        AffineApply(inverse, sample_x, sample_y, &lx, &ly);
        const bool inside = path.stroke ? PointInStroke(lx, ly, stroke, half)
                                        : PointInFill(lx, ly, flatten, path.fill_rule);
        if (inside) {
          ++covered;
        }
      }
    }
    return static_cast<float>(covered) / static_cast<float>(kSamples * kSamples);
  };
  const auto blend_shape = [&](int x, int y, float coverage) {
    if (coverage <= 0.0f) {
      return;
    }
    float lx = 0.0f;
    float ly = 0.0f;
    AffineApply(inverse, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, &lx, &ly);
    Color color =
        path.use_gradient ? SampleGradient(path.gradient, lx, ly) : FromWyColor(path.color);
    color.a *= coverage;
    BlendPixel(surface, x, y, color, state.opacity, state.blend);
  };
  for (int y = y0; y < y1; ++y) {
    if (!shape_clips) {
      for (int x = x0; x < x1; ++x) {
        blend_shape(x, y, shape_coverage(x, y));
      }
      continue;
    }
    if (!clip_eval.BuildRowBands(y)) {
      continue;
    }
    for (const auto& range : clip_eval.full_columns()) {
      const int begin = std::max(x0, range.first);
      const int end = std::min(x1, range.second);
      for (int x = begin; x < end; ++x) {
        blend_shape(x, y, shape_coverage(x, y));
      }
    }
    for (const auto& range : clip_eval.edge_columns()) {
      const int begin = std::max(x0, range.first);
      const int end = std::min(x1, range.second);
      for (int x = begin; x < end; ++x) {
        const float clip_coverage = clip_eval.EdgeCoverage(x);
        if (clip_coverage <= 0.0f) {
          continue;
        }
        blend_shape(x, y, shape_coverage(x, y) * clip_coverage);
      }
    }
  }
}

Color SampleTexture(const TextureResource& texture, float u, float v, bool linear) {
  if (texture.width == 0 || texture.height == 0 || texture.rgba.empty()) {
    return Color{1.0f, 1.0f, 1.0f, 1.0f};
  }
  if (!linear) {
    const int x = std::clamp(static_cast<int>(u * static_cast<float>(texture.width)), 0,
                             static_cast<int>(texture.width) - 1);
    const int y = std::clamp(static_cast<int>(v * static_cast<float>(texture.height)), 0,
                             static_cast<int>(texture.height) - 1);
    const uint8_t* pixel = texture.rgba.data() + static_cast<size_t>(y) * texture.stride + x * 4;
    const float* byte_to_float = ByteToFloatTable();
    return Color{byte_to_float[pixel[0]], byte_to_float[pixel[1]], byte_to_float[pixel[2]],
                 byte_to_float[pixel[3]]};
  }
  const float fx = std::clamp(u * static_cast<float>(texture.width) - 0.5f, 0.0f,
                              static_cast<float>(texture.width) - 1.0f);
  const float fy = std::clamp(v * static_cast<float>(texture.height) - 0.5f, 0.0f,
                              static_cast<float>(texture.height) - 1.0f);
  const int x0 = static_cast<int>(std::floor(fx));
  const int y0 = static_cast<int>(std::floor(fy));
  const int x1 = std::min(x0 + 1, static_cast<int>(texture.width) - 1);
  const int y1 = std::min(y0 + 1, static_cast<int>(texture.height) - 1);
  const float tx = fx - static_cast<float>(x0);
  const float ty = fy - static_cast<float>(y0);
  auto sample = [&](int x, int y) {
    const uint8_t* pixel = texture.rgba.data() + static_cast<size_t>(y) * texture.stride + x * 4;
    const float* byte_to_float = ByteToFloatTable();
    return Color{byte_to_float[pixel[0]], byte_to_float[pixel[1]], byte_to_float[pixel[2]],
                 byte_to_float[pixel[3]]};
  };
  const Color a = sample(x0, y0);
  const Color b = sample(x1, y0);
  const Color c = sample(x0, y1);
  const Color d = sample(x1, y1);
  auto lerp = [](float p, float q, float t) { return p + (q - p) * t; };
  Color top{lerp(a.r, b.r, tx), lerp(a.g, b.g, tx), lerp(a.b, b.b, tx), lerp(a.a, b.a, tx)};
  Color bottom{lerp(c.r, d.r, tx), lerp(c.g, d.g, tx), lerp(c.b, d.b, tx), lerp(c.a, d.a, tx)};
  return Color{lerp(top.r, bottom.r, ty), lerp(top.g, bottom.g, ty), lerp(top.b, bottom.b, ty),
               lerp(top.a, bottom.a, ty)};
}

void DrawImageDirect(wy_context* ctx, Surface& surface, const PaintImage& image,
                     const std::vector<Clip>& clips) {
  const TextureResource* texture = ctx->textures.Get(image.texture);
  if (texture == nullptr || image.dst.w <= 0.0f || image.dst.h <= 0.0f) {
    return;
  }
  Affine2D inverse;
  if (!AffineInvert(image.state.transform, &inverse)) {
    return;
  }
  Bounds local{image.dst.x, image.dst.y, image.dst.x + image.dst.w, image.dst.y + image.dst.h};
  Bounds world;
  TransformBounds(image.state.transform, local, &world);
  int clip_x0 = 0;
  int clip_y0 = 0;
  int clip_x1 = surface.width;
  int clip_y1 = surface.height;
  if (!clips.empty() &&
      !ComputeClipPixelScissor(clips, surface, &clip_x0, &clip_y0, &clip_x1, &clip_y1)) {
    return;
  }
  const int x0 = std::max(clip_x0, static_cast<int>(std::floor(world.min_x)));
  const int y0 = std::max(clip_y0, static_cast<int>(std::floor(world.min_y)));
  const int x1 = std::min(clip_x1, static_cast<int>(std::ceil(world.max_x)));
  const int y1 = std::min(clip_y1, static_cast<int>(std::ceil(world.max_y)));
  if (x0 >= x1 || y0 >= y1) {
    return;
  }
  const bool shape_clips = HasShapeClips(clips);
  ClipRowEvaluator clip_eval;
  if (shape_clips && !clip_eval.Initialize(clips, surface)) {
    return;
  }
  wy_rect src = image.src;
  if (src.w <= 0.0f || src.h <= 0.0f) {
    src = wy_rect{0.0f, 0.0f, static_cast<float>(texture->width),
                  static_cast<float>(texture->height)};
  }
  const Color tint = FromWyColor(image.tint);
  const int sample_count = image.state.antialias ? 8 : 1;
  auto sample_image = [&](float local_x, float local_y) {
    const float u = (local_x - image.dst.x) / image.dst.w;
    const float v = (local_y - image.dst.y) / image.dst.h;
    const float su = (src.x + u * src.w) / static_cast<float>(texture->width);
    const float sv = (src.y + v * src.h) / static_cast<float>(texture->height);
    return SampleTexture(*texture, su, sv, image.filter == WY_IMAGE_LINEAR);
  };
  const Affine2D& transform = image.state.transform;
  const bool axis_aligned = transform.m[1] == 0.0f && transform.m[2] == 0.0f &&
                            transform.m[0] > 0.0f && transform.m[3] > 0.0f;
  int full_x0 = x1;
  int full_x1 = x1;
  int full_y0 = y1;
  int full_y1 = y1;
  if (axis_aligned) {
    full_x0 = std::max(x0, static_cast<int>(std::ceil(world.min_x)) + 2);
    full_x1 = std::min(x1, static_cast<int>(std::floor(world.max_x)) - 2);
    full_y0 = std::max(y0, static_cast<int>(std::ceil(world.min_y)) + 2);
    full_y1 = std::min(y1, static_cast<int>(std::floor(world.max_y)) - 2);
    if (full_x0 >= full_x1 || full_y0 >= full_y1) {
      full_x0 = x1;
      full_x1 = x1;
      full_y0 = y1;
      full_y1 = y1;
    }
  }
  const float full_tint_alpha = tint.a * static_cast<float>(sample_count * sample_count) /
                                static_cast<float>(sample_count * sample_count);
  auto draw_shape_slow = [&](int x, int y, float clip_coverage, bool center_clip_inside) {
    Color first_color{};
    bool has_color = false;
    int covered = 0;
    for (int sy = 0; sy < sample_count; ++sy) {
      const float sample_y = static_cast<float>(y) +
                             (static_cast<float>(sy) + 0.5f) / static_cast<float>(sample_count);
      for (int sx = 0; sx < sample_count; ++sx) {
        const float sample_x = static_cast<float>(x) +
                               (static_cast<float>(sx) + 0.5f) / static_cast<float>(sample_count);
        float lx = 0.0f;
        float ly = 0.0f;
        AffineApply(inverse, sample_x, sample_y, &lx, &ly);
        if (lx < image.dst.x || lx >= image.dst.x + image.dst.w || ly < image.dst.y ||
            ly >= image.dst.y + image.dst.h) {
          continue;
        }
        ++covered;
        if (!has_color) {
          first_color = sample_image(lx, ly);
          has_color = true;
        }
      }
    }
    if (covered == 0 || clip_coverage <= 0.0f) {
      return;
    }
    float local_x = 0.0f;
    float local_y = 0.0f;
    AffineApply(inverse, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, &local_x,
                &local_y);
    const bool center_inside = center_clip_inside && local_x >= image.dst.x &&
                               local_x < image.dst.x + image.dst.w && local_y >= image.dst.y &&
                               local_y < image.dst.y + image.dst.h;
    Color color = center_inside ? sample_image(local_x, local_y) : first_color;
    color.r *= tint.r;
    color.g *= tint.g;
    color.b *= tint.b;
    color.a *= tint.a * static_cast<float>(covered) /
               static_cast<float>(sample_count * sample_count) * clip_coverage;
    BlendPixel(surface, x, y, color, image.state.opacity, image.state.blend);
  };
  auto draw_full = [&](int x, int y) {
    float local_x = 0.0f;
    float local_y = 0.0f;
    AffineApply(inverse, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, &local_x,
                &local_y);
    Color color = sample_image(local_x, local_y);
    color.r *= tint.r;
    color.g *= tint.g;
    color.b *= tint.b;
    color.a *= full_tint_alpha;
    BlendPixel(surface, x, y, color, image.state.opacity, image.state.blend);
  };
  if (!shape_clips) {
    for (int y = y0; y < y1; ++y) {
      if (y >= full_y0 && y < full_y1) {
        for (int x = x0; x < full_x0; ++x) {
          draw_shape_slow(x, y, 1.0f, true);
        }
        for (int x = full_x0; x < full_x1; ++x) {
          draw_full(x, y);
        }
        for (int x = full_x1; x < x1; ++x) {
          draw_shape_slow(x, y, 1.0f, true);
        }
      } else {
        for (int x = x0; x < x1; ++x) {
          draw_shape_slow(x, y, 1.0f, true);
        }
      }
    }
    return;
  }
  std::vector<Span> spans;
  for (int y = y0; y < y1; ++y) {
    if (!clip_eval.BuildRowBands(y)) {
      continue;
    }
    clip_eval.SpansAt(static_cast<float>(y) + 0.5f, &spans);
    const bool row_full = y >= full_y0 && y < full_y1;
    const auto center_in_clip = [&](int x) {
      const float center_x = static_cast<float>(x) + 0.5f;
      for (const Span& span : spans) {
        if (center_x < span.start) {
          break;
        }
        if (center_x < span.end) {
          return true;
        }
      }
      return false;
    };
    const auto draw_range = [&](int begin, int end, bool full_clip) {
      if (begin >= end) {
        return;
      }
      if (!row_full || !full_clip) {
        for (int x = begin; x < end; ++x) {
          const float clip_coverage = full_clip ? 1.0f : clip_eval.EdgeCoverage(x);
          if (clip_coverage <= 0.0f) {
            continue;
          }
          draw_shape_slow(x, y, clip_coverage, full_clip || center_in_clip(x));
        }
        return;
      }
      const int slow_left_end = std::min(end, full_x0);
      for (int x = begin; x < slow_left_end; ++x) {
        draw_shape_slow(x, y, 1.0f, true);
      }
      const int fast_begin = std::max(begin, full_x0);
      const int fast_end = std::min(end, full_x1);
      for (int x = fast_begin; x < fast_end; ++x) {
        draw_full(x, y);
      }
      const int slow_right_begin = std::max(begin, full_x1);
      for (int x = slow_right_begin; x < end; ++x) {
        draw_shape_slow(x, y, 1.0f, true);
      }
    };
    for (const auto& range : clip_eval.full_columns()) {
      draw_range(std::max(x0, range.first), std::min(x1, range.second), true);
    }
    for (const auto& range : clip_eval.edge_columns()) {
      draw_range(std::max(x0, range.first), std::min(x1, range.second), false);
    }
  }
}

}  // namespace wenyi::software
