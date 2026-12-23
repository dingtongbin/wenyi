// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace wenyi::software {

// Box-blurs only the alpha channel while preserving the caller's constant RGB
// shadow color. This matches the previous shadow path byte-for-byte and avoids
// blurring straight-alpha color into transparent pixels.
void BlurShadowAlpha(Image* image, float radius) {
  if (image == nullptr || radius <= 0.0f || image->width == 0 || image->height == 0) {
    return;
  }
  const int r = std::min(64, std::max(1, static_cast<int>(std::ceil(radius))));
  const int width = static_cast<int>(image->width);
  const int height = static_cast<int>(image->height);
  const size_t temp_bytes = static_cast<size_t>(width) * static_cast<size_t>(height);
  std::vector<uint8_t> local_temp;
  SoftwareScratch* scratch = CurrentSoftwareScratch();
  std::vector<uint8_t>& temp = scratch != nullptr ? scratch->effect_temp : local_temp;
  temp.resize(temp_bytes);
  const float divisor = static_cast<float>(2 * r + 1);
  for (int y = 0; y < height; ++y) {
    const uint8_t* row = image->rgba.data() + static_cast<size_t>(y) * image->stride;
    uint8_t* out = temp.data() + static_cast<size_t>(y) * width;
    float sum = 0.0f;
    for (int x = -r; x <= r; ++x) {
      sum += row[static_cast<size_t>(std::clamp(x, 0, width - 1)) * 4 + 3];
    }
    for (int x = 0; x < width; ++x) {
      out[x] = static_cast<uint8_t>(std::clamp(sum / divisor, 0.0f, 255.0f));
      const int remove = std::clamp(x - r, 0, width - 1);
      const int add = std::clamp(x + r + 1, 0, width - 1);
      sum += static_cast<float>(row[static_cast<size_t>(add) * 4 + 3]) -
             static_cast<float>(row[static_cast<size_t>(remove) * 4 + 3]);
    }
  }
  constexpr int kColumnBlock = 16;
  float sums[kColumnBlock] = {};
  for (int base_x = 0; base_x < width; base_x += kColumnBlock) {
    const int columns = std::min(kColumnBlock, width - base_x);
    for (int column = 0; column < columns; ++column) {
      sums[column] = 0.0f;
    }
    for (int y = -r; y <= r; ++y) {
      const int sy = std::clamp(y, 0, height - 1);
      const uint8_t* row = temp.data() + static_cast<size_t>(sy) * width + base_x;
      for (int column = 0; column < columns; ++column) {
        sums[column] += row[column];
      }
    }
    for (int y = 0; y < height; ++y) {
      uint8_t* out = image->rgba.data() + static_cast<size_t>(y) * image->stride +
                     static_cast<size_t>(base_x) * 4 + 3;
      for (int column = 0; column < columns; ++column) {
        out[static_cast<size_t>(column) * 4] =
            static_cast<uint8_t>(std::clamp(sums[column] / divisor, 0.0f, 255.0f));
      }
      const int remove = std::clamp(y - r, 0, height - 1);
      const int add = std::clamp(y + r + 1, 0, height - 1);
      const uint8_t* remove_row = temp.data() + static_cast<size_t>(remove) * width + base_x;
      const uint8_t* add_row = temp.data() + static_cast<size_t>(add) * width + base_x;
      for (int column = 0; column < columns; ++column) {
        sums[column] +=
            static_cast<float>(add_row[column]) - static_cast<float>(remove_row[column]);
      }
    }
  }
}

void BlurImage(Image* image, float radius) {
  if (image == nullptr || radius <= 0.0f || image->width == 0 || image->height == 0) {
    return;
  }
  const int r = std::min(64, std::max(1, static_cast<int>(std::ceil(radius))));
  const int width = static_cast<int>(image->width);
  const int height = static_cast<int>(image->height);
  // Blur premultiplied color and alpha together. Straight-alpha pixels outside a
  // shape are transparent black; blurring RGB and alpha independently bleeds
  // that black into semi-transparent edges and creates dark halos. The GPU
  // layer shader already samples premultiplied layer textures.
  for (int y = 0; y < height; ++y) {
    uint8_t* row = image->rgba.data() + static_cast<size_t>(y) * image->stride;
    for (int x = 0; x < width; ++x) {
      uint8_t* src = row + static_cast<size_t>(x) * 4;
      const uint32_t alpha = src[3];
      src[0] = static_cast<uint8_t>((static_cast<uint32_t>(src[0]) * alpha + 127u) / 255u);
      src[1] = static_cast<uint8_t>((static_cast<uint32_t>(src[1]) * alpha + 127u) / 255u);
      src[2] = static_cast<uint8_t>((static_cast<uint32_t>(src[2]) * alpha + 127u) / 255u);
    }
  }
  const size_t temp_bytes = static_cast<size_t>(image->stride) * static_cast<size_t>(height);
  std::vector<uint8_t> local_temp;
  SoftwareScratch* scratch = CurrentSoftwareScratch();
  std::vector<uint8_t>& temp = scratch != nullptr ? scratch->effect_temp : local_temp;
  temp.resize(temp_bytes);
  const float divisor = static_cast<float>(2 * r + 1);
  for (int y = 0; y < height; ++y) {
    const uint8_t* row = image->rgba.data() + static_cast<size_t>(y) * image->stride;
    uint8_t* out = temp.data() + static_cast<size_t>(y) * image->stride;
    float s0 = 0.0f;
    float s1 = 0.0f;
    float s2 = 0.0f;
    float s3 = 0.0f;
    for (int x = -r; x <= r; ++x) {
      const int sx = std::clamp(x, 0, width - 1);
      const uint8_t* pixel = row + sx * 4;
      s0 += pixel[0];
      s1 += pixel[1];
      s2 += pixel[2];
      s3 += pixel[3];
    }
    for (int x = 0; x < width; ++x) {
      out[0] = static_cast<uint8_t>(std::clamp(s0 / divisor + 0.5f, 0.0f, 255.0f));
      out[1] = static_cast<uint8_t>(std::clamp(s1 / divisor + 0.5f, 0.0f, 255.0f));
      out[2] = static_cast<uint8_t>(std::clamp(s2 / divisor + 0.5f, 0.0f, 255.0f));
      out[3] = static_cast<uint8_t>(std::clamp(s3 / divisor + 0.5f, 0.0f, 255.0f));
      const int remove = std::clamp(x - r, 0, width - 1);
      const int add = std::clamp(x + r + 1, 0, width - 1);
      const uint8_t* add_pixel = row + add * 4;
      const uint8_t* remove_pixel = row + remove * 4;
      s0 += static_cast<float>(add_pixel[0]) - static_cast<float>(remove_pixel[0]);
      s1 += static_cast<float>(add_pixel[1]) - static_cast<float>(remove_pixel[1]);
      s2 += static_cast<float>(add_pixel[2]) - static_cast<float>(remove_pixel[2]);
      s3 += static_cast<float>(add_pixel[3]) - static_cast<float>(remove_pixel[3]);
      out += 4;
    }
  }
  constexpr int kColumnBlock = 16;
  float sums[kColumnBlock * 4];
  for (int base_x = 0; base_x < width; base_x += kColumnBlock) {
    const int columns = std::min(kColumnBlock, width - base_x);
    const size_t values = static_cast<size_t>(columns) * 4;
    for (size_t index = 0; index < values; ++index) {
      sums[index] = 0.0f;
    }
    for (int y = -r; y <= r; ++y) {
      const int sy = std::clamp(y, 0, height - 1);
      const uint8_t* pixel = temp.data() + static_cast<size_t>(sy) * image->stride + base_x * 4;
      for (size_t index = 0; index < values; ++index) {
        sums[index] += pixel[index];
      }
    }
    for (int y = 0; y < height; ++y) {
      uint8_t* out = image->rgba.data() + static_cast<size_t>(y) * image->stride + base_x * 4;
      for (size_t index = 0; index < values; ++index) {
        out[index] = static_cast<uint8_t>(std::clamp(sums[index] / divisor + 0.5f, 0.0f, 255.0f));
      }
      const int remove = std::clamp(y - r, 0, height - 1);
      const int add = std::clamp(y + r + 1, 0, height - 1);
      const uint8_t* remove_row =
          temp.data() + static_cast<size_t>(remove) * image->stride + base_x * 4;
      const uint8_t* add_row = temp.data() + static_cast<size_t>(add) * image->stride + base_x * 4;
      for (size_t index = 0; index < values; ++index) {
        sums[index] += static_cast<float>(add_row[index]) - static_cast<float>(remove_row[index]);
      }
    }
  }
  for (int y = 0; y < height; ++y) {
    uint8_t* row = image->rgba.data() + static_cast<size_t>(y) * image->stride;
    for (int x = 0; x < width; ++x) {
      uint8_t* dst = row + static_cast<size_t>(x) * 4;
      const uint8_t alpha = dst[3];
      if (alpha == 0) {
        dst[0] = dst[1] = dst[2] = 0;
        continue;
      }
      for (int channel = 0; channel < 3; ++channel) {
        dst[channel] = static_cast<uint8_t>(std::min<uint32_t>(
            255u, (static_cast<uint32_t>(dst[channel]) * 255u + alpha / 2u) / alpha));
      }
    }
  }
}

}  // namespace wenyi::software
