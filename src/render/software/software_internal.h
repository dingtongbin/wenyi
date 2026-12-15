// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include "core/internal.h"
#include "paint/tile_scheduler.h"
#include "render/stroke_geometry.h"

namespace wenyi::software {

// Largest invalidation unit of the retained software path. Command damage
// updates the pixels inside a changed command instead of forcing this whole
// rectangle through the rasterizer when the command itself is much smaller.
constexpr int kSoftwareTileSize = 256;

struct Surface {
  uint8_t* pixels = nullptr;
  int width = 0;
  int height = 0;
  int stride = 0;
  uint16_t* overdraw = nullptr;
};

struct Color {
  float r = 0.0f;
  float g = 0.0f;
  float b = 0.0f;
  float a = 0.0f;
};

struct Clip {
  std::vector<Segment> segments;
  wy_fill_rule rule = WY_FILL_NONZERO;
};

struct Bounds {
  float min_x = std::numeric_limits<float>::infinity();
  float min_y = std::numeric_limits<float>::infinity();
  float max_x = -std::numeric_limits<float>::infinity();
  float max_y = -std::numeric_limits<float>::infinity();
};

struct CommandInfo {
  uint64_t hash = 0;
  Bounds bounds;
  bool control = false;
  bool has_bounds = false;
};

struct PixelRect {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

bool BoundsIntersect(const Bounds& bounds, const wy_rect& rect);
uint64_t ComputeTileHash(wy_context* ctx, const FrameSnapshot& frame,
                         const std::vector<CommandInfo>& infos, const Tile& tile, int margin);
std::vector<CommandInfo> BuildCommandInfos(const FrameSnapshot& frame,
                                           const std::vector<CommandAnalysis>& analysis);
void BuildVisibleTranslatedCommands(const FrameSnapshot& frame,
                                    const std::vector<CommandInfo>& infos, const wy_rect& expanded,
                                    int origin_x, int origin_y,
                                    std::vector<PaintCommand>* translated);
PixelRect ToPixelRect(const wy_rect& rect, uint32_t width, uint32_t height);
bool ExactDamageSafe(const std::vector<CommandAnalysis>& previous,
                     const std::vector<CommandAnalysis>& current, const FrameSnapshot& frame);
void RenderDamageRect(wy_context* ctx, const FrameSnapshot& frame,
                      const std::vector<CommandInfo>& infos, const PixelRect& damage, int margin,
                      Image* out, uint32_t* rasterized_draws, uint32_t* rasterized_texts);
void RefreshTileCache(wy_context* ctx, const FrameSnapshot& frame,
                      const std::vector<CommandInfo>& infos, const std::vector<Tile>& tiles,
                      const std::vector<PixelRect>& damage, int margin, Image* out,
                      std::vector<bool>* touched);

Color FromWyColor(wy_color color);
float Clamp01(float value);
float BlendChannel(float dst, float src, int32_t mode);

void BlendPixel(Surface& surface, int x, int y, Color src, float opacity, int32_t mode);
void BlendCoverage(Surface& surface, int x, int y, Color color, float coverage, float opacity,
                   int32_t mode);
void BlendCoverageRgb(Surface& surface, int x, int y, Color color, float coverage_r,
                      float coverage_g, float coverage_b, float opacity, int32_t mode);
void Clear(Surface& surface, Color color);

void RenderView3D(wy_context* ctx, const PaintView3D& view, Surface& target);
bool RenderView3DImage(wy_context* ctx, const PaintView3D& view, Image* out);

void RenderRange(wy_context* ctx, const std::vector<PaintCommand>& commands, size_t begin,
                 size_t end, Surface& surface, std::vector<Clip> clips);
int ComputeEffectMargin(const FrameSnapshot& frame);
void CoalesceDamage(const std::vector<Tile>& tiles, const std::vector<bool>& damaged,
                    uint32_t width, uint32_t height, std::vector<wy_rect>* out);
void RenderTileJob(wy_context* ctx, const FrameSnapshot& frame, const Tile& tile, int margin,
                   const std::vector<CommandInfo>& infos, Image* out, std::vector<uint8_t>* pixels);
void DrawDebugOverlays(wy_context* ctx, const FrameSnapshot& frame, Surface& surface);

void DrawRectDirect(Surface& surface, const PaintRect& rect, const std::vector<Clip>& clips);
void FlattenPath(const std::vector<PathVerb>& verbs, std::vector<Segment>& segments, bool stroke);
Bounds SegmentBounds(const std::vector<Segment>& segments);
void TransformBounds(const Affine2D& transform, const Bounds& local, Bounds* out);

void AddSegment(std::vector<Segment>& segments, float ax, float ay, float bx, float by);
void Include(Bounds* bounds, float x, float y);
bool InsideClips(const std::vector<Clip>& clips, float x, float y);
void DrawPathDirect(Surface& surface, const PaintPath& path, const std::vector<Clip>& clips);
void DrawImageDirect(wy_context* ctx, Surface& surface, const PaintImage& image,
                     const std::vector<Clip>& clips);

bool PointInFill(float x, float y, const std::vector<Segment>& segments, wy_fill_rule rule);
float PointSegmentDistance(float x, float y, const Segment& segment);
bool PointInSegmentRect(float x, float y, const Segment& segment, float half);
bool PointInTriangle(float x, float y, const Triangle& triangle);
inline StrokeGeometry BuildStroke(const PaintPath& path, const std::vector<Segment>& flatten) {
  return BuildStrokeGeometry(path, flatten);
}
bool PointInStroke(float x, float y, const StrokeGeometry& geometry, float half);
float Spread(float t, int32_t spread);
Color SampleGradient(const PaintGradient& gradient, float x, float y);
bool PointInRoundedRect(float x, float y, wy_rect rect, const float radius[4]);
float RoundedRectDistance(float x, float y, const wy_rect& rect, const float radius[4]);

void BlurImage(Image* image, float radius);
void CompositeImage(Surface& target, const Image& source, int offset_x, int offset_y, float opacity,
                    int32_t blend, const std::vector<Clip>& clips);
void DrawPath(Surface& surface, const PaintPath& path, const std::vector<Clip>& clips);
bool RasterizeShapeSdf(Surface& surface, const PaintPath& path);
void DrawRect(Surface& surface, const PaintRect& rect, const std::vector<Clip>& clips);
void DrawImage(wy_context* ctx, Surface& surface, const PaintImage& image,
               const std::vector<Clip>& clips);
void DrawCpuImage(Surface& surface, const Image& image, wy_rect dst, const PaintState& state,
                  const std::vector<Clip>& clips);
void DrawText(wy_context* ctx, Surface& surface, const PaintText& text,
              const std::vector<Clip>& clips);

}  // namespace wenyi::software
