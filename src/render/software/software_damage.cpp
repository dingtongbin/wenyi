// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace wenyi::software {
namespace {

bool HasLayerOrView3D(const FrameSnapshot& frame) {
  for (const PaintCommand& command : frame.commands) {
    if (command.kind == PaintCommandKind::kPushLayer ||
        command.kind == PaintCommandKind::kPopLayer ||
        command.kind == PaintCommandKind::kView3D) {
      return true;
    }
  }
  return false;
}

}  // namespace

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
  std::vector<uint8_t> pixels(static_cast<size_t>(damage.width) * damage.height * 4, 0);
  Surface surface{pixels.data(), damage.width, damage.height, damage.width * 4};
  Clear(surface, FromWyColor(frame.clear_color));
  const wy_rect expanded{static_cast<float>(damage.x - margin),
                         static_cast<float>(damage.y - margin),
                         static_cast<float>(damage.width + margin * 2),
                         static_cast<float>(damage.height + margin * 2)};
  std::vector<PaintCommand> visible;
  visible.reserve(frame.commands.size());
  for (size_t index = 0; index < frame.commands.size(); ++index) {
    const CommandInfo& info = infos[index];
    if (!info.control && info.has_bounds && !BoundsIntersect(info.bounds, expanded)) {
      continue;
    }
    visible.push_back(frame.commands[index]);
    if (!info.control) {
      ++(*rasterized_draws);
      if (frame.commands[index].kind == PaintCommandKind::kText) {
        ++(*rasterized_texts);
      }
    }
  }
  std::vector<PaintCommand> translated;
  TranslateCommandsForTile(visible, damage.x, damage.y, &translated);
  RenderRange(ctx, translated, 0, translated.size(), surface, {});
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
