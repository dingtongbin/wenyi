// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <algorithm>

namespace wenyi::software {

Color FromWyColor(wy_color color) {
  const float* byte_to_float = ByteToFloatTable();
  return Color{byte_to_float[color.r], byte_to_float[color.g], byte_to_float[color.b],
               byte_to_float[color.a]};
}

float Clamp01(float value) { return std::clamp(value, 0.0f, 1.0f); }

float BlendChannel(float dst, float src, int32_t mode) {
  switch (mode) {
    case WY_BLEND_PLUS:
      return Clamp01(dst + src);
    case WY_BLEND_MULTIPLY:
      return dst * src;
    case WY_BLEND_SCREEN:
      return 1.0f - (1.0f - dst) * (1.0f - src);
    case WY_BLEND_OVERLAY:
      return dst < 0.5f ? 2.0f * dst * src : 1.0f - 2.0f * (1.0f - dst) * (1.0f - src);
    case WY_BLEND_SRC_OVER:
    default:
      return src;
  }
}

void BlendPixel(Surface& surface, int x, int y, Color src, float opacity, int32_t mode) {
  if (x < 0 || y < 0 || x >= surface.width || y >= surface.height) {
    return;
  }
  src.a = Clamp01(src.a * opacity);
  if (src.a <= 0.0f) {
    return;
  }
  if (mode == WY_BLEND_SRC_OVER && src.a >= 1.0f) {
    if (surface.overdraw != nullptr) {
      uint16_t& count = surface.overdraw[static_cast<size_t>(y) * surface.width + x];
      count = static_cast<uint16_t>(std::min<uint32_t>(count + 1, 65535));
    }
    uint8_t* pixel = surface.pixels + static_cast<size_t>(y) * surface.stride + x * 4;
    pixel[0] = static_cast<uint8_t>(Clamp01(src.r) * 255.0f);
    pixel[1] = static_cast<uint8_t>(Clamp01(src.g) * 255.0f);
    pixel[2] = static_cast<uint8_t>(Clamp01(src.b) * 255.0f);
    pixel[3] = 255;
    return;
  }
  if (surface.overdraw != nullptr) {
    uint16_t& count = surface.overdraw[static_cast<size_t>(y) * surface.width + x];
    count = static_cast<uint16_t>(std::min<uint32_t>(count + 1, 65535));
  }
  uint8_t* pixel = surface.pixels + static_cast<size_t>(y) * surface.stride + x * 4;
  const float* byte_to_float = ByteToFloatTable();
  const float dst_a = byte_to_float[pixel[3]];
  const float out_a = src.a + dst_a * (1.0f - src.a);
  if (out_a <= 0.000001f) {
    pixel[0] = pixel[1] = pixel[2] = pixel[3] = 0;
    return;
  }
  const float dst_r = byte_to_float[pixel[0]];
  const float dst_g = byte_to_float[pixel[1]];
  const float dst_b = byte_to_float[pixel[2]];
  float out_r = 0.0f;
  float out_g = 0.0f;
  float out_b = 0.0f;
  if (mode == WY_BLEND_SRC_OVER) {
    out_r = (src.r * src.a + dst_r * dst_a * (1.0f - src.a)) / out_a;
    out_g = (src.g * src.a + dst_g * dst_a * (1.0f - src.a)) / out_a;
    out_b = (src.b * src.a + dst_b * dst_a * (1.0f - src.a)) / out_a;
  } else {
    const float br = BlendChannel(dst_r, src.r, mode);
    const float bg = BlendChannel(dst_g, src.g, mode);
    const float bb = BlendChannel(dst_b, src.b, mode);
    out_r = ((1.0f - dst_a) * src.r * src.a + dst_a * br * src.a + dst_r * dst_a * (1.0f - src.a)) /
            out_a;
    out_g = ((1.0f - dst_a) * src.g * src.a + dst_a * bg * src.a + dst_g * dst_a * (1.0f - src.a)) /
            out_a;
    out_b = ((1.0f - dst_a) * src.b * src.a + dst_a * bb * src.a + dst_b * dst_a * (1.0f - src.a)) /
            out_a;
  }
  pixel[0] = static_cast<uint8_t>(Clamp01(out_r) * 255.0f);
  pixel[1] = static_cast<uint8_t>(Clamp01(out_g) * 255.0f);
  pixel[2] = static_cast<uint8_t>(Clamp01(out_b) * 255.0f);
  pixel[3] = static_cast<uint8_t>(Clamp01(out_a) * 255.0f);
}

void BlendCoverage(Surface& surface, int x, int y, Color color, float coverage, float opacity,
                   int32_t mode) {
  if (x < 0 || y < 0 || x >= surface.width || y >= surface.height) {
    return;
  }
  const float source_alpha = Clamp01(color.a * coverage * opacity);
  if (source_alpha <= 0.0f) {
    return;
  }
  uint8_t* pixel = surface.pixels + static_cast<size_t>(y) * surface.stride + x * 4;
  if (mode == WY_BLEND_SRC_OVER && source_alpha >= 1.0f) {
    if (surface.overdraw != nullptr) {
      uint16_t& count = surface.overdraw[static_cast<size_t>(y) * surface.width + x];
      count = static_cast<uint16_t>(std::min<uint32_t>(count + 1, 65535));
    }
    pixel[0] = static_cast<uint8_t>(Clamp01(color.r) * 255.0f);
    pixel[1] = static_cast<uint8_t>(Clamp01(color.g) * 255.0f);
    pixel[2] = static_cast<uint8_t>(Clamp01(color.b) * 255.0f);
    pixel[3] = 255;
    return;
  }
  if (mode == WY_BLEND_SRC_OVER && pixel[3] == 255) {
    if (surface.overdraw != nullptr) {
      uint16_t& count = surface.overdraw[static_cast<size_t>(y) * surface.width + x];
      count = static_cast<uint16_t>(std::min<uint32_t>(count + 1, 65535));
    }
    const float inverse = 1.0f - source_alpha;
    const float* byte_to_float = ByteToFloatTable();
    pixel[0] = static_cast<uint8_t>(
        Clamp01(color.r * source_alpha + byte_to_float[pixel[0]] * inverse) * 255.0f);
    pixel[1] = static_cast<uint8_t>(
        Clamp01(color.g * source_alpha + byte_to_float[pixel[1]] * inverse) * 255.0f);
    pixel[2] = static_cast<uint8_t>(
        Clamp01(color.b * source_alpha + byte_to_float[pixel[2]] * inverse) * 255.0f);
    return;
  }
  BlendPixel(surface, x, y, Color{color.r, color.g, color.b, source_alpha}, 1.0f, mode);
}

void BlendCoverageRgb(Surface& surface, int x, int y, Color color, float coverage_r,
                      float coverage_g, float coverage_b, float opacity, int32_t mode) {
  if (x < 0 || y < 0 || x >= surface.width || y >= surface.height) {
    return;
  }
  const float average = (coverage_r + coverage_g + coverage_b) / 3.0f;
  if (average <= 0.0f) {
    return;
  }
  uint8_t* pixel = surface.pixels + static_cast<size_t>(y) * surface.stride + x * 4;
  if (mode != WY_BLEND_SRC_OVER || pixel[3] != 255) {
    BlendCoverage(surface, x, y, color, average, opacity, mode);
    return;
  }
  if (surface.overdraw != nullptr) {
    uint16_t& count = surface.overdraw[static_cast<size_t>(y) * surface.width + x];
    count = static_cast<uint16_t>(std::min<uint32_t>(count + 1, 65535));
  }
  const float alpha_r = Clamp01(color.a * coverage_r * opacity);
  const float alpha_g = Clamp01(color.a * coverage_g * opacity);
  const float alpha_b = Clamp01(color.a * coverage_b * opacity);
  const float* byte_to_float = ByteToFloatTable();
  pixel[0] = static_cast<uint8_t>(
      Clamp01(color.r * alpha_r + byte_to_float[pixel[0]] * (1.0f - alpha_r)) * 255.0f);
  pixel[1] = static_cast<uint8_t>(
      Clamp01(color.g * alpha_g + byte_to_float[pixel[1]] * (1.0f - alpha_g)) * 255.0f);
  pixel[2] = static_cast<uint8_t>(
      Clamp01(color.b * alpha_b + byte_to_float[pixel[2]] * (1.0f - alpha_b)) * 255.0f);
}

void Clear(Surface& surface, Color color) {
  if (surface.pixels == nullptr || surface.width <= 0 || surface.height <= 0) {
    return;
  }
  if (color.a >= 0.999f) {
    const uint32_t pixel = static_cast<uint32_t>(Clamp01(color.r) * 255.0f + 0.5f) |
                           (static_cast<uint32_t>(Clamp01(color.g) * 255.0f + 0.5f) << 8) |
                           (static_cast<uint32_t>(Clamp01(color.b) * 255.0f + 0.5f) << 16) |
                           (255u << 24);
    if (surface.stride == surface.width * 4) {
      std::fill_n(reinterpret_cast<uint32_t*>(surface.pixels),
                  static_cast<size_t>(surface.width) * static_cast<size_t>(surface.height), pixel);
      return;
    }
    for (int y = 0; y < surface.height; ++y) {
      uint8_t* row = surface.pixels + static_cast<size_t>(y) * surface.stride;
      for (int x = 0; x < surface.width; ++x) {
        std::memcpy(row + static_cast<size_t>(x) * 4, &pixel, sizeof(pixel));
      }
    }
    return;
  }
  for (int y = 0; y < surface.height; ++y) {
    for (int x = 0; x < surface.width; ++x) {
      BlendPixel(surface, x, y, color, 1.0f, WY_BLEND_SRC_OVER);
    }
  }
}

}  // namespace wenyi::software
