// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

namespace wenyi::software {
namespace {

bool HasLayerOrView3D(const FrameSnapshot& frame) {
  for (const PaintCommand& command : frame.commands) {
    if (command.kind == PaintCommandKind::kPushLayer ||
        command.kind == PaintCommandKind::kPopLayer || command.kind == PaintCommandKind::kView3D) {
      return true;
    }
  }
  return false;
}

}  // namespace

void IncludeVerbControlBounds(const PathVerb& verb, Bounds* bounds) {
  switch (verb.kind) {
    case PathVerbKind::kMoveTo:
    case PathVerbKind::kLineTo:
      Include(bounds, verb.values[0], verb.values[1]);
      break;
    case PathVerbKind::kQuadTo:
      Include(bounds, verb.values[0], verb.values[1]);
      Include(bounds, verb.values[2], verb.values[3]);
      break;
    case PathVerbKind::kCubicTo:
      Include(bounds, verb.values[0], verb.values[1]);
      Include(bounds, verb.values[2], verb.values[3]);
      Include(bounds, verb.values[4], verb.values[5]);
      break;
    case PathVerbKind::kClose:
      break;
    case PathVerbKind::kRect:
      Include(bounds, verb.rect.x, verb.rect.y);
      Include(bounds, verb.rect.x + verb.rect.w, verb.rect.y + verb.rect.h);
      break;
    case PathVerbKind::kCircle: {
      const float radius = std::fabs(verb.values[2]);
      Include(bounds, verb.values[0] - radius, verb.values[1] - radius);
      Include(bounds, verb.values[0] + radius, verb.values[1] + radius);
      break;
    }
    case PathVerbKind::kEllipse: {
      const float rx = std::fabs(verb.values[2]);
      const float ry = std::fabs(verb.values[3]);
      Include(bounds, verb.values[0] - rx, verb.values[1] - ry);
      Include(bounds, verb.values[0] + rx, verb.values[1] + ry);
      break;
    }
  }
}

// Command hashes come from the shared paint analysis so tile invalidation and
// command-level damage use exactly one fingerprint definition.
bool ComputeCommandBounds(const PaintCommand& command, Bounds* bounds) {
  switch (command.kind) {
    case PaintCommandKind::kRect: {
      Bounds local{command.rect.rect.x, command.rect.rect.y,
                   command.rect.rect.x + command.rect.rect.w,
                   command.rect.rect.y + command.rect.rect.h};
      TransformBounds(command.rect.state.transform, local, bounds);
      return true;
    }
    case PaintCommandKind::kPath: {
      if (!command.path.verbs.empty() && command.path.shape != PaintShapeKind::kNone &&
          !command.path.stroke) {
        // Analytic shape paths render from shape_rect/shape_transform. Their
        // generated verbs lie inside shape_rect, so control-point extents are
        // a conservative bound without flattening every curve on every frame.
        Bounds local{command.path.shape_rect.x, command.path.shape_rect.y,
                     command.path.shape_rect.x + command.path.shape_rect.w,
                     command.path.shape_rect.y + command.path.shape_rect.h};
        for (const PathVerb& verb : command.path.verbs) {
          IncludeVerbControlBounds(verb, &local);
        }
        TransformBounds(command.path.state.transform, local, bounds);
        return true;
      }
      if (!command.path.verbs.empty()) {
        std::vector<Segment> segments;
        FlattenPath(command.path.verbs, segments, command.path.stroke);
        if (segments.empty()) {
          return false;
        }
        Bounds local = SegmentBounds(segments);
        if (command.path.stroke) {
          const float half = std::max(0.25f, command.path.stroke_width * 0.5f);
          // A miter join can extend up to miter_limit * half from the
          // centerline. Expanding by the half width alone would leave stale
          // pixels outside exact command damage for sharp corners.
          const float expand = command.path.join == WY_JOIN_MITER
                                   ? half * std::max(1.0f, command.path.miter_limit)
                                   : half;
          local.min_x -= expand;
          local.min_y -= expand;
          local.max_x += expand;
          local.max_y += expand;
        }
        TransformBounds(command.path.state.transform, local, bounds);
        return true;
      }
      if (command.path.shape != PaintShapeKind::kNone) {
        Bounds local{command.path.shape_rect.x, command.path.shape_rect.y,
                     command.path.shape_rect.x + command.path.shape_rect.w,
                     command.path.shape_rect.y + command.path.shape_rect.h};
        TransformBounds(AffineMultiply(command.path.state.transform, command.path.shape_transform),
                        local, bounds);
        return true;
      }
      return false;
    }
    case PaintCommandKind::kImage: {
      Bounds local{command.image.dst.x, command.image.dst.y,
                   command.image.dst.x + command.image.dst.w,
                   command.image.dst.y + command.image.dst.h};
      TransformBounds(command.image.state.transform, local, bounds);
      return true;
    }
    case PaintCommandKind::kText: {
      size_t lines = 1;
      for (char character : command.text.text) {
        if (character == '\n') {
          ++lines;
        }
      }
      const float size = command.text.style.size;
      const float line_height =
          command.text.style.line_height > 0.0f ? command.text.style.line_height : size * 1.2f;
      const float estimated_width = std::max(
          command.text.box_width, static_cast<float>(command.text.text.size()) * size * 1.1f);
      if (command.text.wrap_width > 0.0f && estimated_width > command.text.wrap_width) {
        // Automatic wrapping adds lines without a '\n'. The estimate is
        // deliberately conservative: an under-sized text bound would leave
        // stale glyph pixels outside command damage.
        const float wrapped = std::ceil(estimated_width / std::max(1.0f, command.text.wrap_width));
        lines += static_cast<size_t>(std::max(0.0f, wrapped - 1.0f));
      }
      Bounds local{command.text.position.x, command.text.position.y - size * 1.5f,
                   command.text.position.x + estimated_width,
                   command.text.position.y + static_cast<float>(lines) * line_height + size * 0.5f};
      TransformBounds(command.text.state.transform, local, bounds);
      return true;
    }
    case PaintCommandKind::kView3D: {
      Bounds local{command.view3d.rect.x, command.view3d.rect.y,
                   command.view3d.rect.x + command.view3d.rect.w,
                   command.view3d.rect.y + command.view3d.rect.h};
      TransformBounds(command.view3d.state.transform, local, bounds);
      return true;
    }
    default:
      return false;
  }
}

std::vector<CommandInfo> BuildCommandInfos(const FrameSnapshot& frame,
                                           const std::vector<CommandAnalysis>& analysis) {
  std::vector<CommandInfo> infos;
  infos.reserve(frame.commands.size());
  for (size_t index = 0; index < frame.commands.size(); ++index) {
    const PaintCommand& command = frame.commands[index];
    CommandInfo info;
    info.hash = analysis[index].hash;
    info.control = analysis[index].control;
    info.has_bounds = ComputeCommandBounds(command, &info.bounds);
    infos.push_back(info);
  }
  return infos;
}

void BuildVisibleCommandIndices(const FrameSnapshot& frame, const std::vector<CommandInfo>& infos,
                                const wy_rect& expanded, std::vector<uint32_t>* indices) {
  indices->clear();
  size_t visible_count = 0;
  for (size_t index = 0; index < frame.commands.size(); ++index) {
    const CommandInfo& info = infos[index];
    if (info.control || !info.has_bounds || BoundsIntersect(info.bounds, expanded)) {
      ++visible_count;
    }
  }
  indices->reserve(visible_count);
  for (size_t index = 0; index < frame.commands.size(); ++index) {
    const CommandInfo& info = infos[index];
    if (!info.control && info.has_bounds && !BoundsIntersect(info.bounds, expanded)) {
      continue;
    }
    indices->push_back(static_cast<uint32_t>(index));
  }
}

bool DamageTouchesText(const FrameSnapshot& frame, const std::vector<CommandInfo>& infos,
                       const std::vector<PixelRect>& damage_pixels, int margin) {
  for (size_t index = 0; index < frame.commands.size(); ++index) {
    const PaintCommand& command = frame.commands[index];
    if (command.kind != PaintCommandKind::kText || command.text.text.empty()) {
      continue;
    }
    const CommandInfo& info = infos[index];
    if (info.control || !info.has_bounds) {
      return true;
    }
    for (const PixelRect& rect : damage_pixels) {
      const wy_rect expanded{static_cast<float>(rect.x - margin),
                             static_cast<float>(rect.y - margin),
                             static_cast<float>(rect.width + margin * 2),
                             static_cast<float>(rect.height + margin * 2)};
      if (BoundsIntersect(info.bounds, expanded)) {
        return true;
      }
    }
  }
  return false;
}

bool BoundsIntersect(const Bounds& bounds, const wy_rect& rect) {
  if (bounds.max_x <= rect.x || bounds.min_x >= rect.x + rect.w || bounds.max_y <= rect.y ||
      bounds.min_y >= rect.y + rect.h) {
    return false;
  }
  return true;
}

PixelRect ToPixelRect(const wy_rect& rect, uint32_t width, uint32_t height) {
  const int x0 = std::clamp(static_cast<int>(std::floor(rect.x)), 0, static_cast<int>(width));
  const int y0 = std::clamp(static_cast<int>(std::floor(rect.y)), 0, static_cast<int>(height));
  const int x1 =
      std::clamp(static_cast<int>(std::ceil(rect.x + rect.w)), 0, static_cast<int>(width));
  const int y1 =
      std::clamp(static_cast<int>(std::ceil(rect.y + rect.h)), 0, static_cast<int>(height));
  return PixelRect{x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
}

bool ExactDamageSafe(const std::vector<CommandAnalysis>& previous,
                     const std::vector<CommandAnalysis>& current, const FrameSnapshot& frame) {
  if (HasLayerOrView3D(frame) || frame.clear_color.a != 255) {
    return false;
  }
  if (previous.size() != current.size()) {
    return false;
  }
  for (size_t index = 0; index < current.size(); ++index) {
    if (previous[index].hash == current[index].hash) {
      continue;
    }
    // Control commands carry group geometry that only the tile path has already
    // expanded for blur/shadow/clip margins. Text bounds are font-dependent and
    // can under-estimate ink. Both fall back instead of risking stale pixels.
    if (previous[index].control || current[index].control) {
      return false;
    }
    if (previous[index].kind == PaintCommandKind::kText ||
        current[index].kind == PaintCommandKind::kText ||
        previous[index].kind == PaintCommandKind::kView3D ||
        current[index].kind == PaintCommandKind::kView3D) {
      return false;
    }
    if (!previous[index].has_bounds || !current[index].has_bounds) {
      return false;
    }
  }
  return true;
}

void RenderDamageRect(wy_context* ctx, const FrameSnapshot& frame,
                      const std::vector<CommandInfo>& infos, const PixelRect& damage, int margin,
                      Image* out, uint32_t* rasterized_draws, uint32_t* rasterized_texts) {
  SoftwareScratch* scratch = CurrentSoftwareScratch();
  std::optional<SoftwareScratch> local_scratch;
  if (scratch == nullptr) {
    local_scratch.emplace();
    scratch = &*local_scratch;
  }
  const size_t pixel_bytes = static_cast<size_t>(damage.width) * damage.height * 4;
  std::vector<uint8_t>& pixels = scratch->damage_pixels;
  if (pixels.size() != pixel_bytes) {
    pixels.resize(pixel_bytes);
  }
  Surface surface{pixels.data(), damage.width, damage.height, damage.width * 4};
  Clear(surface, FromWyColor(frame.clear_color));
  const wy_rect expanded{static_cast<float>(damage.x - margin),
                         static_cast<float>(damage.y - margin),
                         static_cast<float>(damage.width + margin * 2),
                         static_cast<float>(damage.height + margin * 2)};
  for (size_t index = 0; index < frame.commands.size(); ++index) {
    const CommandInfo& info = infos[index];
    if (!info.control && info.has_bounds && !BoundsIntersect(info.bounds, expanded)) {
      continue;
    }
    if (!info.control) {
      ++(*rasterized_draws);
      if (frame.commands[index].kind == PaintCommandKind::kText) {
        ++(*rasterized_texts);
      }
    }
  }
  std::vector<uint32_t>& visible_commands = scratch->damage_commands;
  BuildVisibleCommandIndices(frame, infos, expanded, &visible_commands);
  RenderIndexedCommands(ctx, frame.commands, visible_commands, surface, {},
                        -static_cast<float>(damage.x), -static_cast<float>(damage.y));
  const size_t row_bytes = static_cast<size_t>(damage.width) * 4;
  for (int row = 0; row < damage.height; ++row) {
    std::memcpy(out->rgba.data() + static_cast<size_t>(damage.y + row) * out->stride +
                    static_cast<size_t>(damage.x) * 4,
                pixels.data() + static_cast<size_t>(row) * row_bytes, row_bytes);
  }
}

void RefreshTileCache(wy_context* ctx, const FrameSnapshot& frame,
                      const std::vector<CommandInfo>& infos, const std::vector<Tile>& tiles,
                      const std::vector<PixelRect>& damage, int margin, Image* out,
                      std::vector<bool>* touched) {
  touched->assign(tiles.size(), false);
  for (const PixelRect& rect : damage) {
    const int tile_x0 = rect.x / kSoftwareTileSize;
    const int tile_y0 = rect.y / kSoftwareTileSize;
    const int tile_x1 = (rect.x + rect.width - 1) / kSoftwareTileSize;
    const int tile_y1 = (rect.y + rect.height - 1) / kSoftwareTileSize;
    for (int tile_y = tile_y0; tile_y <= tile_y1; ++tile_y) {
      for (int tile_x = tile_x0; tile_x <= tile_x1; ++tile_x) {
        const int columns =
            (static_cast<int>(out->width) + kSoftwareTileSize - 1) / kSoftwareTileSize;
        const size_t index = static_cast<size_t>(tile_y) * static_cast<size_t>(columns) +
                             static_cast<size_t>(tile_x);
        if (index >= tiles.size() || (*touched)[index]) {
          continue;
        }
        (*touched)[index] = true;
        const Tile& tile = tiles[index];
        CachedTile& entry = ctx->tile_cache.entries[index];
        entry.hash = ComputeTileHash(ctx, frame, infos, tile, margin);
        entry.valid = true;
        entry.empty = false;
        const size_t row_bytes = static_cast<size_t>(tile.width) * 4;
        entry.rgba.resize(static_cast<size_t>(row_bytes) * tile.height);
        for (int row = 0; row < tile.height; ++row) {
          std::memcpy(entry.rgba.data() + static_cast<size_t>(row) * row_bytes,
                      out->rgba.data() + static_cast<size_t>(tile.y + row) * out->stride +
                          static_cast<size_t>(tile.x) * 4,
                      row_bytes);
        }
      }
    }
  }
}

void CoalesceDamage(const std::vector<Tile>& tiles, const std::vector<bool>& damaged,
                    uint32_t width, uint32_t height, std::vector<wy_rect>* out) {
  out->clear();
  if (tiles.empty()) {
    return;
  }
  const int tile_size = tiles.front().width > 0 ? tiles.front().width : kSoftwareTileSize;
  const int columns = (static_cast<int>(width) + tile_size - 1) / tile_size;
  if (columns <= 0) {
    return;
  }
  const int rows = (static_cast<int>(tiles.size()) + columns - 1) / columns;
  for (int row = 0; row < rows; ++row) {
    int run_start = -1;
    for (int column = 0; column <= columns; ++column) {
      const bool active = column < columns &&
                          damaged[static_cast<size_t>(row) * static_cast<size_t>(columns) + column];
      if (active && run_start < 0) {
        run_start = column;
      } else if (!active && run_start >= 0) {
        const int x = run_start * tile_size;
        const int y = row * tile_size;
        const int right = std::min(static_cast<int>(width), column * tile_size);
        const int bottom = std::min(static_cast<int>(height), (row + 1) * tile_size);
        out->push_back(wy_rect{static_cast<float>(x), static_cast<float>(y),
                               static_cast<float>(right - x), static_cast<float>(bottom - y)});
        run_start = -1;
      }
    }
  }
}

}  // namespace wenyi::software
