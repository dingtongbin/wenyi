// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <vector>

namespace wenyi {

struct Tile {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

std::vector<Tile> BuildTiles(uint32_t width, uint32_t height, int tile_size = 256);

}  // namespace wenyi
