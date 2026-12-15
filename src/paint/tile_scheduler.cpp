// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "paint/tile_scheduler.h"

#include <algorithm>

namespace wenyi {

std::vector<Tile> BuildTiles(uint32_t width, uint32_t height, int tile_size) {
  std::vector<Tile> tiles;
  if (width == 0 || height == 0) {
    return tiles;
  }
  const int size = std::max(1, tile_size);
  const int columns = (static_cast<int>(width) + size - 1) / size;
  const int rows = (static_cast<int>(height) + size - 1) / size;
  tiles.reserve(static_cast<size_t>(columns) * rows);
  for (int row = 0; row < rows; ++row) {
    for (int column = 0; column < columns; ++column) {
      Tile tile;
      tile.x = column * size;
      tile.y = row * size;
      tile.width = std::min(size, static_cast<int>(width) - tile.x);
      tile.height = std::min(size, static_cast<int>(height) - tile.y);
      tiles.push_back(tile);
    }
  }
  return tiles;
}

}  // namespace wenyi
