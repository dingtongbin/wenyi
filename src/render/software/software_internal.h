// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

#include "core/internal.h"
#include "paint/tile_scheduler.h"
#include "render/stroke_geometry.h"
#include "text/font.h"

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

struct TouchedPixel {
  int x = 0;
  int y = 0;
  size_t index = 0;
};

struct Span {
  float start = 0.0f;
  float end = 0.0f;
};

struct EdgeEntry {
  float ax = 0.0f;
  float ay = 0.0f;
  float dx = 0.0f;
  float dy = 0.0f;
  float min_x = 0.0f;
  float max_x = 0.0f;
  float min_y = 0.0f;
  float max_y = 0.0f;
  int direction = 1;
};

// Reusable per-render scratch storage. Each tile worker and the render thread
// own one instance on their stack and bind it through a trivial thread-local
// pointer, avoiding thread-local destructor registration on short-lived or
// pooled worker threads.
struct SoftwareScratch {
  std::vector<uint32_t> visible_commands;
  std::vector<Segment> flatten_segments;
  std::vector<Segment> world_segments;
  std::vector<Circle> stroke_circles;
  std::vector<Triangle> stroke_triangles;
  std::vector<EdgeEntry> edge_entries;
  std::vector<const EdgeEntry*> active_edges;
  std::vector<uint8_t> expanded;
  std::vector<uint8_t> effect_temp;
  std::vector<uint8_t> damage_pixels;
  std::vector<uint32_t> damage_commands;
  std::vector<uint64_t> stroke_bits;
  std::vector<TouchedPixel> stroke_touched;
  std::vector<std::pair<float, int>> crossings;
  std::vector<Span> spans;
  std::vector<Span> clip_spans;
  std::vector<float> partial;
  std::vector<int32_t> full_delta;
  std::vector<const EdgeEntry*> row_full;
  std::vector<const EdgeEntry*> row_partial;
  std::array<std::vector<std::pair<float, int>>, 16> sub_crossings;
  std::vector<std::shared_ptr<const GlyphBitmap>> glyph_keepalive;
  std::vector<std::shared_ptr<const TextLayout>> layout_keepalive;
  // Per-worker coverage blend table keyed by text color and opacity. Text
  // runs commonly share one style across many glyphs and tiles; reusing the
  // precomputed table avoids rebuilding five 256-entry float tables per draw.
  uint64_t text_table_key = 0;
  bool text_table_valid = false;
  std::array<float, 256> text_source_alpha;
  std::array<float, 256> text_inverse_alpha;
  std::array<float, 256> text_scale_r;
  std::array<float, 256> text_scale_g;
  std::array<float, 256> text_scale_b;
};

inline thread_local SoftwareScratch* g_current_software_scratch = nullptr;

inline SoftwareScratch* CurrentSoftwareScratch() { return g_current_software_scratch; }

class SoftwareScratchScope {
 public:
  explicit SoftwareScratchScope(SoftwareScratch* scratch) : previous_(g_current_software_scratch) {
    g_current_software_scratch = scratch;
  }
  ~SoftwareScratchScope() { g_current_software_scratch = previous_; }
  SoftwareScratchScope(const SoftwareScratchScope&) = delete;
  SoftwareScratchScope& operator=(const SoftwareScratchScope&) = delete;

 private:
  SoftwareScratch* previous_;
};

bool BoundsIntersect(const Bounds& bounds, const wy_rect& rect);
uint64_t ComputeTileHash(wy_context* ctx, const FrameSnapshot& frame,
                         const std::vector<CommandInfo>& infos, const Tile& tile, int margin);
std::vector<CommandInfo> BuildCommandInfos(const FrameSnapshot& frame,
                                           const std::vector<CommandAnalysis>& analysis);
void BuildVisibleCommandIndices(const FrameSnapshot& frame, const std::vector<CommandInfo>& infos,
                                const wy_rect& expanded, std::vector<uint32_t>* indices);
bool DamageTouchesText(const FrameSnapshot& frame, const std::vector<CommandInfo>& infos,
                       const std::vector<PixelRect>& damage_pixels, int margin);
PixelRect ToPixelRect(const wy_rect& rect, uint32_t width, uint32_t height);
bool ExactDamageSafe(const std::vector<CommandAnalysis>& previous,
                     const std::vector<CommandAnalysis>& current, const FrameSnapshot& frame);
void RenderDamageRect(wy_context* ctx, const FrameSnapshot& frame,
                      const std::vector<CommandInfo>& infos, const PixelRect& damage, int margin,
                      Image* out, uint32_t* rasterized_draws, uint32_t* rasterized_texts);
bool ComputeCommandBounds(const PaintCommand& command, Bounds* bounds);
void RefreshTileCache(wy_context* ctx, const FrameSnapshot& frame,
                      const std::vector<CommandInfo>& infos, const std::vector<Tile>& tiles,
                      const std::vector<PixelRect>& damage, int margin, Image* out,
                      std::vector<bool>* touched);

Color FromWyColor(wy_color color);
float Clamp01(float value);
float BlendChannel(float dst, float src, int32_t mode);
inline const float* ByteToFloatTable() {
  static const std::array<float, 256> table = [] {
    std::array<float, 256> values{};
    for (int index = 0; index < 256; ++index) {
      values[static_cast<size_t>(index)] = static_cast<float>(index) / 255.0f;
    }
    return values;
  }();
  return table.data();
}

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
void RenderIndexedCommands(wy_context* ctx, const std::vector<PaintCommand>& commands,
                           const std::vector<uint32_t>& indices, Surface& surface,
                           std::vector<Clip> clips, float translate_x, float translate_y);
void RenderIndexedCommands(wy_context* ctx, const std::vector<PaintCommand>& commands,
                           const uint32_t* indices, size_t index_count, Surface& surface,
                           std::vector<Clip> clips, float translate_x, float translate_y);
int ComputeEffectMargin(const FrameSnapshot& frame);
void CoalesceDamage(const std::vector<Tile>& tiles, const std::vector<bool>& damaged,
                    uint32_t width, uint32_t height, std::vector<wy_rect>* out);
struct SoftwareTextCache;
struct SoftwareTextCacheDeleter {
  void operator()(SoftwareTextCache* cache) const;
};
using SoftwareTextCachePtr = std::unique_ptr<SoftwareTextCache, SoftwareTextCacheDeleter>;
struct TileJob {
  size_t index = 0;
  const Tile* tile = nullptr;
  const uint32_t* command_indices = nullptr;
  size_t command_count = 0;
  std::vector<uint8_t> pixels;
};

void RenderTileJob(wy_context* ctx, const FrameSnapshot& frame, const Tile& tile, int margin,
                   const std::vector<CommandInfo>& infos, Image* out, std::vector<uint8_t>* pixels,
                   SoftwareTextCache* text_cache, bool first_command_opaque_cover,
                   const uint32_t* command_indices, size_t command_count);
bool FrameStartsWithOpaqueCover(const FrameSnapshot& frame);
void RunSoftwareTileJobs(size_t workers, wy_context* ctx, const FrameSnapshot& frame, int margin,
                         const std::vector<CommandInfo>& infos, Image* out,
                         SoftwareTextCache* text_cache, bool first_command_opaque_cover,
                         std::vector<TileJob>* jobs);
void DrawDebugOverlays(wy_context* ctx, const FrameSnapshot& frame, Surface& surface);
bool RasterizeFillScanline(Surface& surface, const PaintPath& path, const PaintState& state,
                           const std::vector<Segment>& world_segments, const Affine2D& inverse,
                           const std::vector<Clip>& clips);

// Per-frame software text layout/glyph cache. BuildSoftwareTextCache prewarms
// one immutable table on the render thread before workers read it lock-free.
SoftwareTextCachePtr BuildSoftwareTextCache(wy_context* ctx, const FrameSnapshot& frame,
                                            uint32_t width, uint32_t height, int margin);
void SetSoftwareTextCache(const SoftwareTextCache* cache);

struct GlyphPlacement {
  float raster_origin_x = 0.0f;
  float raster_origin_y = 0.0f;
  float shift_x = 0.0f;
  float placement_x = 0.0f;
  float placement_y = 0.0f;
};
const GlyphBitmap* FetchGlyphBitmap(const Font& font, const TextGlyph& item, float physical_size,
                                    float shift_x, bool contrast);
const TextLayout* FetchTextLayout(const Font& font, std::string_view utf8,
                                  const TextLayoutOptions& options);
GlyphPlacement ComputeGlyphPlacement(const PaintText& text, const Affine2D& transform,
                                     bool axis_aligned_text, float pixel_scale, bool subpixel,
                                     float pen_x, float baseline, const TextGlyph& item);

void DrawRectDirect(Surface& surface, const PaintRect& rect, const std::vector<Clip>& clips);
void FlattenPath(const std::vector<PathVerb>& verbs, std::vector<Segment>& segments, bool stroke);
Bounds SegmentBounds(const std::vector<Segment>& segments);
void TransformBounds(const Affine2D& transform, const Bounds& local, Bounds* out);

void AddSegment(std::vector<Segment>& segments, float ax, float ay, float bx, float by);
void Include(Bounds* bounds, float x, float y);
bool InsideClips(const std::vector<Clip>& clips, float x, float y);
void DrawPathDirect(Surface& surface, const PaintPath& path, const PaintState& state,
                    const std::vector<Clip>& clips);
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
void DrawPath(Surface& surface, const PaintPath& path, const PaintState& state,
              const std::vector<Clip>& clips);
bool RasterizeShapeSdf(Surface& surface, const PaintPath& path, const PaintState& state);
void DrawRect(Surface& surface, const PaintRect& rect, const std::vector<Clip>& clips);
void DrawImage(wy_context* ctx, Surface& surface, const PaintImage& image,
               const std::vector<Clip>& clips);
void DrawCpuImage(Surface& surface, const Image& image, wy_rect dst, const PaintState& state,
                  const std::vector<Clip>& clips);
void DrawText(wy_context* ctx, Surface& surface, const PaintText& text, const PaintState& state,
              const std::vector<Clip>& clips);
void DrawTextDirect(wy_context* ctx, Surface& surface, const PaintText& text,
                    const PaintState& state, const std::vector<Clip>& clips);

}  // namespace wenyi::software
