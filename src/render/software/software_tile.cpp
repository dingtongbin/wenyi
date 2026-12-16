// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include "paint/tile_scheduler.h"
#include "render/software/software_internal.h"
#include "render/software/software_renderer.h"
namespace wenyi::software {
class Hasher {
 public:
  explicit Hasher(uint64_t seed = 1469598103934665603ull) : value_(seed) {}
  void Bytes(const void* data, size_t size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (size_t index = 0; index < size; ++index) {
      value_ ^= bytes[index];
      value_ *= 1099511628211ull;
    }
  }
  template <typename T>
  void Pod(const T& value) {
    Bytes(&value, sizeof(value));
  }
  uint64_t value() const { return value_; }

 private:
  uint64_t value_ = 0;
};

wy_rect UnionRect(const wy_rect& a, const wy_rect& b) {
  const float x0 = std::min(a.x, b.x);
  const float y0 = std::min(a.y, b.y);
  const float x1 = std::max(a.x + a.w, b.x + b.w);
  const float y1 = std::max(a.y + a.h, b.y + b.h);
  return wy_rect{x0, y0, x1 - x0, y1 - y0};
}

// The software bounds flatten curves and compute conservative text extents, so
// they are at least as large as the shared paint bounds for every draw command.
// Unioning both keeps damage conservative without changing which command hash
// selects the tile/composited content.
void MergeAnalysisBounds(const std::vector<CommandInfo>& infos,
                         std::vector<CommandAnalysis>* analysis) {
  for (size_t index = 0; index < analysis->size(); ++index) {
    CommandAnalysis& entry = (*analysis)[index];
    const CommandInfo& info = infos[index];
    if (entry.control || !info.has_bounds) {
      continue;
    }
    const wy_rect software_bounds{info.bounds.min_x, info.bounds.min_y,
                                  info.bounds.max_x - info.bounds.min_x,
                                  info.bounds.max_y - info.bounds.min_y};
    if (entry.has_bounds) {
      entry.bounds = UnionRect(entry.bounds, software_bounds);
    } else {
      entry.bounds = software_bounds;
      entry.has_bounds = true;
    }
  }
}

int ComputeEffectMargin(const FrameSnapshot& frame) {
  float effect = 0.0f;
  auto include_state = [&](const PaintState& state) {
    effect = std::max(effect, std::fabs(state.shadow_offset_x) + state.shadow_blur);
    effect = std::max(effect, std::fabs(state.shadow_offset_y) + state.shadow_blur);
    effect = std::max(effect, state.blur);
  };
  for (const PaintCommand& command : frame.commands) {
    switch (command.kind) {
      case PaintCommandKind::kRect:
        include_state(command.rect.state);
        break;
      case PaintCommandKind::kPath:
        include_state(command.path.state);
        break;
      case PaintCommandKind::kImage:
        include_state(command.image.state);
        break;
      case PaintCommandKind::kText:
        include_state(command.text.state);
        break;
      case PaintCommandKind::kView3D:
        include_state(command.view3d.state);
        break;
      case PaintCommandKind::kPushLayer:
        effect = std::max(effect, std::fabs(command.layer.shadow_offset_x) +
                                      command.layer.shadow_blur + command.layer.blur);
        effect = std::max(effect, std::fabs(command.layer.shadow_offset_y) +
                                      command.layer.shadow_blur + command.layer.blur);
        break;
      default:
        break;
    }
  }
  // Only frames with spatially spreading effects need the expanded tile
  // overlap. Keeping plain frames on the exact tile bounds avoids an extra
  // expanded buffer and crop copy per tile without changing any pixel.
  if (effect <= 0.0f) {
    return 0;
  }
  return static_cast<int>(std::ceil(effect + 2.0f));
}

void TranslateState(PaintState* state, float dx, float dy) {
  state->transform = AffineMultiply(AffineTranslate(dx, dy), state->transform);
}

void TranslateCommand(PaintCommand* command, float dx, float dy) {
  switch (command->kind) {
    case PaintCommandKind::kRect:
      TranslateState(&command->rect.state, dx, dy);
      break;
    case PaintCommandKind::kPath:
      TranslateState(&command->path.state, dx, dy);
      break;
    case PaintCommandKind::kImage:
      TranslateState(&command->image.state, dx, dy);
      break;
    case PaintCommandKind::kText:
      TranslateState(&command->text.state, dx, dy);
      break;
    case PaintCommandKind::kView3D:
      TranslateState(&command->view3d.state, dx, dy);
      break;
    case PaintCommandKind::kPushClipRect:
    case PaintCommandKind::kPushClipPath:
      command->clip.transform = AffineMultiply(AffineTranslate(dx, dy), command->clip.transform);
      break;
    default:
      break;
  }
}

uint64_t ComputeTileHash(wy_context* ctx, const FrameSnapshot& frame,
                         const std::vector<CommandInfo>& infos, const Tile& tile, int margin) {
  Hasher hash;
  hash.Pod(ctx->content_generation);
  hash.Pod(frame.scale_epoch);
  hash.Pod(frame.render_scale);
  hash.Pod(ctx->content_offset_x);
  hash.Pod(ctx->content_offset_y);
  hash.Pod(frame.clear_color);
  hash.Pod(tile.x);
  hash.Pod(tile.y);
  hash.Pod(tile.width);
  hash.Pod(tile.height);
  hash.Pod(margin);
  const wy_rect expanded{static_cast<float>(tile.x - margin), static_cast<float>(tile.y - margin),
                         static_cast<float>(tile.width + margin * 2),
                         static_cast<float>(tile.height + margin * 2)};
  for (size_t index = 0; index < frame.commands.size(); ++index) {
    const CommandInfo& info = infos[index];
    if (info.control || !info.has_bounds || BoundsIntersect(info.bounds, expanded)) {
      hash.Pod(index);
      hash.Pod(info.hash);
    }
  }
  return hash.value();
}

bool TileHasPaint(const std::vector<CommandInfo>& infos, const Tile& tile, int margin) {
  const wy_rect expanded{static_cast<float>(tile.x - margin), static_cast<float>(tile.y - margin),
                         static_cast<float>(tile.width + margin * 2),
                         static_cast<float>(tile.height + margin * 2)};
  for (const CommandInfo& info : infos) {
    if (info.control) {
      continue;
    }
    if (!info.has_bounds || BoundsIntersect(info.bounds, expanded)) {
      return true;
    }
  }
  return false;
}

void BuildVisibleTranslatedCommands(const FrameSnapshot& frame,
                                    const std::vector<CommandInfo>& infos, const wy_rect& expanded,
                                    int origin_x, int origin_y,
                                    std::vector<PaintCommand>* translated) {
  translated->clear();
  size_t visible_count = 0;
  for (size_t index = 0; index < frame.commands.size(); ++index) {
    const CommandInfo& info = infos[index];
    if (info.control || !info.has_bounds || BoundsIntersect(info.bounds, expanded)) {
      ++visible_count;
    }
  }
  translated->reserve(visible_count);
  const float dx = -static_cast<float>(origin_x);
  const float dy = -static_cast<float>(origin_y);
  for (size_t index = 0; index < frame.commands.size(); ++index) {
    const CommandInfo& info = infos[index];
    if (!info.control && info.has_bounds && !BoundsIntersect(info.bounds, expanded)) {
      continue;
    }
    translated->push_back(frame.commands[index]);
    TranslateCommand(&translated->back(), dx, dy);
  }
}

constexpr size_t kMaxRasterWorkers = 32;

bool FrameStartsWithOpaqueCover(const FrameSnapshot& frame) {
  if (frame.commands.empty()) {
    return false;
  }
  const PaintCommand& command = frame.commands[0];
  if (command.kind != PaintCommandKind::kRect) {
    return false;
  }
  const PaintRect& rect = command.rect;
  if (rect.color.a != 255 || rect.state.opacity < 1.0f || rect.state.blend != WY_BLEND_SRC_OVER ||
      rect.state.blur > 0.0f || rect.state.shadow_color.a != 0 || rect.radius[0] > 0.0f ||
      rect.radius[1] > 0.0f || rect.radius[2] > 0.0f || rect.radius[3] > 0.0f) {
    return false;
  }
  const Affine2D& transform = rect.state.transform;
  if (transform.m[1] != 0.0f || transform.m[2] != 0.0f || transform.m[0] <= 0.0f ||
      transform.m[3] <= 0.0f) {
    return false;
  }
  Bounds local{rect.rect.x, rect.rect.y, rect.rect.x + rect.rect.w, rect.rect.y + rect.rect.h};
  Bounds world;
  TransformBounds(transform, local, &world);
  return world.min_x <= 0.0f && world.min_y <= 0.0f &&
         world.max_x >= static_cast<float>(frame.width) &&
         world.max_y >= static_cast<float>(frame.height);
}

void RenderTileJob(wy_context* ctx, const FrameSnapshot& frame, const Tile& tile, int margin,
                   const std::vector<CommandInfo>& infos, Image* out, std::vector<uint8_t>* pixels,
                   SoftwareTextCache* text_cache, bool first_command_opaque_cover) {
  SetSoftwareTextCache(text_cache);
  const int expanded_x = tile.x - margin;
  const int expanded_y = tile.y - margin;
  const int expanded_width = tile.width + margin * 2;
  const int expanded_height = tile.height + margin * 2;
  const size_t tile_bytes = static_cast<size_t>(tile.width) * static_cast<size_t>(tile.height) * 4;
  SoftwareScratch local_scratch;
  SoftwareScratch* bound_scratch = CurrentSoftwareScratch();
  SoftwareScratch* scratch = bound_scratch != nullptr ? bound_scratch : &local_scratch;
  std::vector<PaintCommand>& translated = scratch->translated;
  if (margin == 0) {
    // Without an effect margin the tile buffer is the final cache surface;
    // render directly into it instead of an extra expanded copy.
    pixels->resize(tile_bytes);
    Surface surface{pixels->data(), tile.width, tile.height, tile.width * 4};
    const wy_rect expanded_rect{static_cast<float>(tile.x), static_cast<float>(tile.y),
                                static_cast<float>(tile.width), static_cast<float>(tile.height)};
    BuildVisibleTranslatedCommands(frame, infos, expanded_rect, tile.x, tile.y, &translated);
    if (!first_command_opaque_cover) {
      Clear(surface, FromWyColor(frame.clear_color));
    }
    RenderRange(ctx, translated, 0, translated.size(), surface, {});
  } else {
    const size_t expanded_bytes =
        static_cast<size_t>(expanded_width) * static_cast<size_t>(expanded_height) * 4;
    std::vector<uint8_t>& expanded = scratch->expanded;
    expanded.resize(expanded_bytes);
    Surface surface{expanded.data(), expanded_width, expanded_height, expanded_width * 4};
    Clear(surface, FromWyColor(frame.clear_color));
    const wy_rect expanded_rect{static_cast<float>(expanded_x), static_cast<float>(expanded_y),
                                static_cast<float>(expanded_width),
                                static_cast<float>(expanded_height)};
    BuildVisibleTranslatedCommands(frame, infos, expanded_rect, expanded_x, expanded_y,
                                   &translated);
    RenderRange(ctx, translated, 0, translated.size(), surface, {});
    pixels->resize(tile_bytes);
    for (int row = 0; row < tile.height; ++row) {
      const uint8_t* source = expanded.data() +
                              static_cast<size_t>(row + margin) * expanded_width * 4 +
                              static_cast<size_t>(margin) * 4;
      std::memcpy(pixels->data() + static_cast<size_t>(row) * tile.width * 4, source,
                  static_cast<size_t>(tile.width) * 4);
    }
  }
  const size_t row_bytes = static_cast<size_t>(tile.width) * 4;
  for (int row = 0; row < tile.height; ++row) {
    std::memcpy(out->rgba.data() + static_cast<size_t>(tile.y + row) * out->stride +
                    static_cast<size_t>(tile.x) * 4,
                pixels->data() + static_cast<size_t>(row) * row_bytes, row_bytes);
  }
}

void DrawDebugOutline(Surface& surface, wy_rect rect, wy_color color) {
  if (rect.w <= 0.0f || rect.h <= 0.0f) {
    return;
  }
  PaintRect outline;
  outline.color = color;
  const float thickness = 1.0f;
  outline.rect = wy_rect{rect.x, rect.y, rect.w, thickness};
  DrawRectDirect(surface, outline, {});
  outline.rect = wy_rect{rect.x, rect.y + rect.h - thickness, rect.w, thickness};
  DrawRectDirect(surface, outline, {});
  outline.rect = wy_rect{rect.x, rect.y + thickness, thickness, rect.h - thickness * 2.0f};
  DrawRectDirect(surface, outline, {});
  outline.rect = wy_rect{rect.x + rect.w - thickness, rect.y + thickness, thickness,
                         rect.h - thickness * 2.0f};
  DrawRectDirect(surface, outline, {});
}

void DrawDebugOverlays(wy_context* ctx, const FrameSnapshot& frame, Surface& surface) {
  if (ctx == nullptr || ctx->debug_flags == 0) {
    return;
  }
  const Affine2D scale =
      AffineMultiply(AffineTranslate(ctx->content_offset_x, ctx->content_offset_y),
                     AffineScale(ctx->render_scale, ctx->render_scale));
  if ((ctx->debug_flags & WY_DEBUG_LAYOUT) != 0) {
    ctx->nodes.ForEach([&](const Node& node) {
      if (!node.visible || node.style.display == WY_DISPLAY_NONE) {
        return;
      }
      Bounds local{node.layout.x, node.layout.y, node.layout.x + node.layout.w,
                   node.layout.y + node.layout.h};
      Bounds world;
      TransformBounds(scale, local, &world);
      DrawDebugOutline(
          surface,
          wy_rect{world.min_x, world.min_y, world.max_x - world.min_x, world.max_y - world.min_y},
          wy_color{74, 222, 128, 190});
    });
  }
  if ((ctx->debug_flags & WY_DEBUG_PAINT) != 0) {
    for (const PaintCommand& command : frame.commands) {
      wy_rect bounds{};
      bool has_bounds = false;
      if (command.kind == PaintCommandKind::kRect) {
        Bounds local{command.rect.rect.x, command.rect.rect.y,
                     command.rect.rect.x + command.rect.rect.w,
                     command.rect.rect.y + command.rect.rect.h};
        Bounds world;
        TransformBounds(command.rect.state.transform, local, &world);
        bounds =
            wy_rect{world.min_x, world.min_y, world.max_x - world.min_x, world.max_y - world.min_y};
        has_bounds = true;
      } else if (command.kind == PaintCommandKind::kPath) {
        std::vector<Segment> segments;
        FlattenPath(command.path.verbs, segments, command.path.stroke);
        if (!segments.empty()) {
          Bounds local = SegmentBounds(segments);
          Bounds world;
          TransformBounds(command.path.state.transform, local, &world);
          bounds = wy_rect{world.min_x, world.min_y, world.max_x - world.min_x,
                           world.max_y - world.min_y};
          has_bounds = true;
        }
      } else if (command.kind == PaintCommandKind::kImage) {
        Bounds local{command.image.dst.x, command.image.dst.y,
                     command.image.dst.x + command.image.dst.w,
                     command.image.dst.y + command.image.dst.h};
        Bounds world;
        TransformBounds(command.image.state.transform, local, &world);
        bounds =
            wy_rect{world.min_x, world.min_y, world.max_x - world.min_x, world.max_y - world.min_y};
        has_bounds = true;
      } else if (command.kind == PaintCommandKind::kText) {
        const float size = command.text.style.size;
        Bounds local{
            command.text.position.x, command.text.position.y - size,
            command.text.position.x + static_cast<float>(command.text.text.size()) * size * 0.6f,
            command.text.position.y + size * 0.25f};
        Bounds world;
        TransformBounds(command.text.state.transform, local, &world);
        bounds =
            wy_rect{world.min_x, world.min_y, world.max_x - world.min_x, world.max_y - world.min_y};
        has_bounds = true;
      } else if (command.kind == PaintCommandKind::kView3D) {
        Bounds local{command.view3d.rect.x, command.view3d.rect.y,
                     command.view3d.rect.x + command.view3d.rect.w,
                     command.view3d.rect.y + command.view3d.rect.h};
        Bounds world;
        TransformBounds(command.view3d.state.transform, local, &world);
        bounds =
            wy_rect{world.min_x, world.min_y, world.max_x - world.min_x, world.max_y - world.min_y};
        has_bounds = true;
      }
      if (has_bounds) {
        DrawDebugOutline(surface, bounds, wy_color{244, 114, 182, 150});
      }
    }
  }
  if ((ctx->debug_flags & WY_DEBUG_TILES) != 0) {
    const int tile = kSoftwareTileSize;
    const int width = surface.width;
    const int height = surface.height;
    for (int x = 0; x < width; x += tile) {
      PaintRect line;
      line.color = wy_color{34, 211, 238, 90};
      line.rect = wy_rect{static_cast<float>(x), 0.0f, 1.0f, static_cast<float>(height)};
      DrawRectDirect(surface, line, {});
    }
    for (int y = 0; y < height; y += tile) {
      PaintRect line;
      line.color = wy_color{34, 211, 238, 90};
      line.rect = wy_rect{0.0f, static_cast<float>(y), static_cast<float>(width), 1.0f};
      DrawRectDirect(surface, line, {});
    }
  }
}

bool RenderSoftwareTiles(wy_context* ctx, const FrameSnapshot& frame, Image* out) {
  if (ctx == nullptr || out == nullptr || frame.width == 0 || frame.height == 0) {
    return false;
  }
  SoftwareScratch render_scratch;
  SoftwareScratchScope render_scratch_scope(&render_scratch);
  const uint32_t stride = frame.width * 4;
  const size_t required_bytes = static_cast<size_t>(stride) * frame.height;
  const bool size_known = out->width != 0 && out->height != 0 && out->stride != 0;
  const bool dimensions_changed =
      size_known &&
      (out->width != frame.width || out->height != frame.height || out->stride != stride);
  const bool buffer_missing = out->rgba.size() != required_bytes;
  out->width = frame.width;
  out->height = frame.height;
  out->stride = stride;
  if (buffer_missing) {
    out->rgba.assign(required_bytes, 0);
  }
  const bool reusable = size_known && !dimensions_changed && !buffer_missing;
  Surface surface{out->rgba.data(), static_cast<int>(out->width), static_cast<int>(out->height),
                  static_cast<int>(out->stride)};
  const uint32_t tiles_x = (out->width + kSoftwareTileSize - 1u) / kSoftwareTileSize;
  const uint32_t tiles_y = (out->height + kSoftwareTileSize - 1u) / kSoftwareTileSize;
  const uint32_t tile_count = tiles_x * tiles_y;
  bool full_frame = dimensions_changed || (ctx->debug_flags & WY_DEBUG_OVERDRAW) != 0;
  for (const PaintCommand& command : frame.commands) {
    if (command.kind == PaintCommandKind::kView3D) {
      full_frame = true;
      break;
    }
  }
  const int margin = ComputeEffectMargin(frame);
  if (margin > 128) {
    full_frame = true;
  }
  const bool persistent_target = out == &ctx->software_image;
  std::vector<Tile> tiles;
  std::vector<CommandInfo> infos;
  std::vector<CommandAnalysis> current;
  SoftwareTextCachePtr text_cache;
  TileCache* cache = nullptr;
  bool cache_was_configured = false;
  bool analysis_ready = false;
  bool fast_identical_hit = false;
  const SoftwareFrameState& previous = ctx->software_frame;
  // A committed frame snapshot is immutable and carries a unique frame id, so
  // matching retained metadata proves the command list is unchanged and its
  // analysis can be reused across present/capture calls.
  bool state_frame_matches = false;
  if (!full_frame) {
    const bool committed_frame = ctx->frame != nullptr && ctx->frame.get() == &frame &&
                                 !ctx->dirty && frame.frame_id != 0 && !frame.commands.empty();
    state_frame_matches =
        committed_frame && previous.frame_id == frame.frame_id && previous.width == frame.width &&
        previous.height == frame.height && previous.scale_epoch == frame.scale_epoch &&
        previous.content_generation == ctx->content_generation &&
        previous.content_offset_x == ctx->content_offset_x &&
        previous.content_offset_y == ctx->content_offset_y &&
        previous.debug_flags == ctx->debug_flags && previous.clear_color.r == frame.clear_color.r &&
        previous.clear_color.g == frame.clear_color.g &&
        previous.clear_color.b == frame.clear_color.b &&
        previous.clear_color.a == frame.clear_color.a &&
        previous.analysis.size() == frame.commands.size();
    tiles = BuildTiles(out->width, out->height, kSoftwareTileSize);
    cache = &ctx->tile_cache;
    cache_was_configured = cache->width == static_cast<int>(out->width) &&
                           cache->height == static_cast<int>(out->height) &&
                           cache->tile_size == kSoftwareTileSize && cache->margin == margin &&
                           cache->scale_epoch == frame.scale_epoch &&
                           cache->entries.size() == tiles.size();
    if (!cache_was_configured) {
      cache->width = static_cast<int>(out->width);
      cache->height = static_cast<int>(out->height);
      cache->tile_size = kSoftwareTileSize;
      cache->margin = margin;
      cache->scale_epoch = frame.scale_epoch;
      // Keep existing tile pixel allocations so resize/scale changes reuse
      // buffers instead of paging in a fresh tile cache every time.
      cache->entries.resize(tiles.size());
      for (CachedTile& entry : cache->entries) {
        entry.hash = 0;
        entry.valid = false;
        entry.empty = false;
      }
      ++ctx->tile_cache_resets;
    } else if (state_frame_matches && ctx->debug_flags == 0 && surface.overdraw == nullptr) {
      bool all_valid = true;
      for (const CachedTile& entry : cache->entries) {
        if (!entry.valid) {
          all_valid = false;
          break;
        }
      }
      fast_identical_hit = all_valid;
    }
    if (fast_identical_hit) {
      // Every tile already holds this exact frame. Keep the retained analysis
      // and skip command hashing and per-tile work entirely.
      analysis_ready = true;
    } else {
      if (state_frame_matches) {
        current = previous.analysis;
      } else {
        current = AnalyzeFrame(frame);
      }
      infos = BuildCommandInfos(frame, current);
      MergeAnalysisBounds(infos, &current);
      analysis_ready = true;
    }
  }
  const bool previous_valid =
      analysis_ready && persistent_target && previous.valid && previous.width == frame.width &&
      previous.height == frame.height && previous.scale_epoch == frame.scale_epoch &&
      previous.content_generation == ctx->content_generation &&
      previous.content_offset_x == frame.content_offset_x &&
      previous.content_offset_y == frame.content_offset_y &&
      previous.debug_flags == ctx->debug_flags && previous.clear_color.r == frame.clear_color.r &&
      previous.clear_color.g == frame.clear_color.g &&
      previous.clear_color.b == frame.clear_color.b &&
      previous.clear_color.a == frame.clear_color.a;
  FrameDamage frame_damage;
  if (previous_valid && !fast_identical_hit) {
    frame_damage = ComputeFrameDamage(previous.analysis, current, true, previous.width,
                                      previous.height, previous.clear_color, frame, margin);
  }
  std::vector<wy_rect> damage;
  uint32_t rasterized = 0;
  uint32_t hits = 0;
  uint32_t misses = 0;
  uint32_t damage_draws = 0;
  uint32_t damage_texts = 0;
  bool exact_damage = false;
  bool no_raster = false;
  bool skip_present = false;
  if (full_frame) {
    Clear(surface, FromWyColor(frame.clear_color));
    std::vector<uint16_t> overdraw;
    if ((ctx->debug_flags & WY_DEBUG_OVERDRAW) != 0) {
      overdraw.assign(static_cast<size_t>(surface.width) * surface.height, 0);
      surface.overdraw = overdraw.data();
    }
    text_cache = BuildSoftwareTextCache(ctx, frame, out->width, out->height, margin);
    SetSoftwareTextCache(text_cache.get());
    std::vector<Clip> clips;
    RenderRange(ctx, frame.commands, 0, frame.commands.size(), surface, clips);
    if (!overdraw.empty()) {
      surface.overdraw = nullptr;
      for (int y = 0; y < surface.height; ++y) {
        for (int x = 0; x < surface.width; ++x) {
          const uint16_t count = overdraw[static_cast<size_t>(y) * surface.width + x];
          if (count <= 1) {
            continue;
          }
          const float alpha = std::min(0.55f, 0.12f * static_cast<float>(count - 1));
          const Color color = count < 3   ? Color{0.2f, 0.7f, 1.0f, alpha}
                              : count < 6 ? Color{1.0f, 0.8f, 0.1f, alpha}
                                          : Color{1.0f, 0.15f, 0.1f, alpha};
          BlendPixel(surface, x, y, color, 1.0f, WY_BLEND_SRC_OVER);
        }
      }
    }
    damage.push_back(
        wy_rect{0.0f, 0.0f, static_cast<float>(out->width), static_cast<float>(out->height)});
    rasterized = tile_count;
    misses = tile_count;
  } else if (fast_identical_hit) {
    if (previous_valid && previous.skip_present && reusable && cache_was_configured &&
        ctx->debug_flags == 0 &&
        (previous.last_exact_damage || frame.frame_id != previous.frame_id)) {
      hits = tile_count;
      no_raster = true;
      skip_present = true;
    } else {
      hits = tile_count;
      if (!reusable) {
        for (const Tile& tile : tiles) {
          const CachedTile& entry = cache->entries[static_cast<size_t>(&tile - tiles.data())];
          Surface tile_surface{out->rgba.data() + static_cast<size_t>(tile.y) * out->stride +
                                   static_cast<size_t>(tile.x) * 4,
                               tile.width, tile.height, static_cast<int>(out->stride)};
          if (entry.empty || entry.rgba.empty()) {
            Clear(tile_surface, FromWyColor(frame.clear_color));
          } else {
            const size_t row_bytes = static_cast<size_t>(tile.width) * 4;
            for (int row = 0; row < tile.height; ++row) {
              std::memcpy(tile_surface.pixels + static_cast<size_t>(row) * out->stride,
                          entry.rgba.data() + static_cast<size_t>(row) * row_bytes, row_bytes);
            }
          }
        }
      }
      skip_present = false;
    }
  } else if (previous_valid && previous.skip_present && reusable && cache_was_configured &&
             ctx->debug_flags == 0 && !frame_damage.full && !frame_damage.has_damage &&
             (previous.last_exact_damage || frame.frame_id != previous.frame_id)) {
    // The persistent framebuffer already holds exactly this command list. Do
    // not touch a pixel, refresh a cache entry or present the window.
    hits = tile_count;
    no_raster = true;
    skip_present = true;
  } else {
    std::vector<PixelRect> damage_pixels;
    if (previous_valid && reusable && cache_was_configured && ctx->debug_flags == 0 &&
        !frame_damage.full && frame_damage.has_damage &&
        ExactDamageSafe(previous.analysis, current, frame)) {
      damage_pixels.reserve(frame_damage.rects.size());
      for (const wy_rect& rect : frame_damage.rects) {
        const PixelRect pixel = ToPixelRect(rect, out->width, out->height);
        if (pixel.width > 0 && pixel.height > 0) {
          damage_pixels.push_back(pixel);
          damage.push_back(wy_rect{static_cast<float>(pixel.x), static_cast<float>(pixel.y),
                                   static_cast<float>(pixel.width),
                                   static_cast<float>(pixel.height)});
        }
      }
      exact_damage = !damage_pixels.empty();
    }
    if (exact_damage) {
      text_cache = BuildSoftwareTextCache(ctx, frame, out->width, out->height, margin);
      SetSoftwareTextCache(text_cache.get());
      for (const PixelRect& rect : damage_pixels) {
        RenderDamageRect(ctx, frame, infos, rect, margin, out, &damage_draws, &damage_texts);
      }
      std::vector<bool> touched;
      RefreshTileCache(ctx, frame, infos, tiles, damage_pixels, margin, out, &touched);
      for (bool value : touched) {
        if (value) {
          ++misses;
        }
      }
      hits = tile_count - misses;
      // No whole tile was rasterized; the framebuffer changed only inside the
      // command damage rectangles.
      rasterized = 0;
      skip_present = true;
    } else {
      TileCache& tile_cache = *cache;
      std::vector<bool> damaged(tiles.size(), false);
      std::vector<TileJob> jobs;
      jobs.reserve(tiles.size());
      for (size_t index = 0; index < tiles.size(); ++index) {
        const Tile& tile = tiles[index];
        CachedTile& entry = tile_cache.entries[index];
        const uint64_t hash = ComputeTileHash(ctx, frame, infos, tile, margin);
        if (entry.valid && entry.hash == hash) {
          ++hits;
          if (!reusable) {
            Surface tile_surface{out->rgba.data() + static_cast<size_t>(tile.y) * out->stride +
                                     static_cast<size_t>(tile.x) * 4,
                                 tile.width, tile.height, static_cast<int>(out->stride)};
            if (entry.empty || entry.rgba.empty()) {
              Clear(tile_surface, FromWyColor(frame.clear_color));
            } else {
              const size_t row_bytes = static_cast<size_t>(tile.width) * 4;
              for (int row = 0; row < tile.height; ++row) {
                std::memcpy(tile_surface.pixels + static_cast<size_t>(row) * out->stride,
                            entry.rgba.data() + static_cast<size_t>(row) * row_bytes, row_bytes);
              }
            }
          }
          continue;
        }
        ++misses;
        damaged[index] = true;
        const bool has_paint = TileHasPaint(infos, tile, margin);
        entry.hash = hash;
        entry.valid = !has_paint;
        entry.empty = !has_paint;
        if (has_paint) {
          TileJob job;
          job.index = index;
          job.tile = &tiles[index];
          job.pixels = std::move(entry.rgba);
          entry.rgba.clear();
          jobs.push_back(std::move(job));
        } else {
          entry.rgba.clear();
          Surface tile_surface{out->rgba.data() + static_cast<size_t>(tile.y) * out->stride +
                                   static_cast<size_t>(tile.x) * 4,
                               tile.width, tile.height, static_cast<int>(out->stride)};
          Clear(tile_surface, FromWyColor(frame.clear_color));
        }
      }
      if (!jobs.empty()) {
        text_cache = BuildSoftwareTextCache(ctx, frame, out->width, out->height, margin);
      }
      unsigned int hardware = std::thread::hardware_concurrency();
      if (hardware == 0) {
        hardware = 1;
      }
      size_t workers = ctx->config.raster_threads > 0 ? ctx->config.raster_threads : hardware;
      workers = std::max<size_t>(1, std::min<size_t>(workers, kMaxRasterWorkers));
      workers = std::min(workers, jobs.size());
      if (!jobs.empty()) {
        RunSoftwareTileJobs(workers, ctx, frame, margin, infos, out, text_cache.get(),
                            FrameStartsWithOpaqueCover(frame), &jobs);
      }
      for (TileJob& job : jobs) {
        const Tile& tile = *job.tile;
        CachedTile& entry = tile_cache.entries[job.index];
        if (job.pixels.size() ==
            static_cast<size_t>(tile.width) * static_cast<size_t>(tile.height) * 4) {
          entry.rgba = std::move(job.pixels);
          entry.empty = false;
          entry.valid = true;
          ++rasterized;
        }
      }
      CoalesceDamage(tiles, damaged, out->width, out->height, &damage);
      // A newly committed frame with no command changes needs no platform
      // present. Re-presenting the exact same frame keeps the legacy explicit
      // present behavior for window hosts/tests.
      skip_present = damage.empty() && previous_valid && frame.frame_id != previous.frame_id;
    }
  }
  SoftwareFrameState& state = ctx->software_frame;
  if (analysis_ready) {
    if (!fast_identical_hit) {
      state.analysis = std::move(current);
      state.frame_id = frame.frame_id;
      state.width = frame.width;
      state.height = frame.height;
      state.clear_color = frame.clear_color;
      state.scale_epoch = frame.scale_epoch;
      state.content_generation = ctx->content_generation;
      state.content_offset_x = frame.content_offset_x;
      state.content_offset_y = frame.content_offset_y;
      state.debug_flags = ctx->debug_flags;
    }
    if (persistent_target) {
      state.valid = true;
      state.last_exact_damage = exact_damage;
      state.skip_present = skip_present;
      state.last_damage_rects = static_cast<uint32_t>(damage.size());
      state.last_damage_pixels = 0;
      for (const wy_rect& rect : damage) {
        state.last_damage_pixels += static_cast<uint64_t>(rect.w * rect.h);
      }
      state.last_damage_draws = damage_draws;
      state.last_damage_texts = damage_texts;
    } else {
      // A foreign target (capture image) is not the retained present
      // framebuffer, so damage tracking stays invalid; the command analysis
      // and its frame metadata remain valid for repeated captures.
      state.valid = false;
      state.last_exact_damage = false;
      state.skip_present = false;
      state.last_damage_rects = 0;
      state.last_damage_pixels = 0;
      state.last_damage_draws = 0;
      state.last_damage_texts = 0;
    }
  } else {
    // A full-frame render is not the retained present framebuffer; force a
    // conservative tile pass next time.
    state.valid = false;
    state.analysis.clear();
    state.frame_id = 0;
    state.last_exact_damage = false;
    state.skip_present = false;
    state.last_damage_rects = 0;
    state.last_damage_pixels = 0;
    state.last_damage_draws = 0;
    state.last_damage_texts = 0;
  }
  if (!no_raster) {
    DrawDebugOverlays(ctx, frame, surface);
  }
  ctx->damage_rects = damage;
  ctx->stats.draw_calls = static_cast<uint32_t>(frame.commands.size());
  ctx->stats.dirty_rects = static_cast<uint32_t>(damage.size());
  ctx->stats.tile_count = tile_count;
  ctx->stats.tile_rasterized = rasterized;
  ctx->stats.tile_cache_hits = hits;
  ctx->stats.tile_cache_misses = misses;
  SetSoftwareTextCache(nullptr);
  return true;
}

}  // namespace wenyi::software

namespace wenyi {

bool RenderSoftware(wy_context* ctx, const FrameSnapshot& frame, Image* out) {
  return software::RenderSoftwareTiles(ctx, frame, out);
}

}  // namespace wenyi
