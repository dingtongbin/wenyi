// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace wenyi::software {

void BlurImage(Image* image, float radius) {
  if (image == nullptr || radius <= 0.0f || image->width == 0 || image->height == 0) {
    return;
  }
  const int r = std::min(64, std::max(1, static_cast<int>(std::ceil(radius))));
  const int width = static_cast<int>(image->width);
  const int height = static_cast<int>(image->height);
  std::vector<uint8_t> temp(image->rgba.size());
  std::vector<float> sum(4, 0.0f);
  for (int y = 0; y < height; ++y) {
    const uint8_t* row = image->rgba.data() + static_cast<size_t>(y) * image->stride;
    uint8_t* out = temp.data() + static_cast<size_t>(y) * image->stride;
    for (int c = 0; c < 4; ++c) {
      sum[c] = 0.0f;
    }
    for (int x = -r; x <= r; ++x) {
      const int sx = std::clamp(x, 0, width - 1);
      for (int c = 0; c < 4; ++c) {
        sum[c] += row[sx * 4 + c];
      }
    }
    const float divisor = static_cast<float>(2 * r + 1);
    for (int x = 0; x < width; ++x) {
      for (int c = 0; c < 4; ++c) {
        out[x * 4 + c] = static_cast<uint8_t>(std::clamp(sum[c] / divisor, 0.0f, 255.0f));
      }
      const int remove = std::clamp(x - r, 0, width - 1);
      const int add = std::clamp(x + r + 1, 0, width - 1);
      for (int c = 0; c < 4; ++c) {
        sum[c] += static_cast<float>(row[add * 4 + c]) - static_cast<float>(row[remove * 4 + c]);
      }
    }
  }
  for (int x = 0; x < width; ++x) {
    for (int c = 0; c < 4; ++c) {
      sum[c] = 0.0f;
    }
    for (int y = -r; y <= r; ++y) {
      const int sy = std::clamp(y, 0, height - 1);
      const uint8_t* pixel = temp.data() + static_cast<size_t>(sy) * image->stride + x * 4;
      for (int c = 0; c < 4; ++c) {
        sum[c] += pixel[c];
      }
    }
    const float divisor = static_cast<float>(2 * r + 1);
    for (int y = 0; y < height; ++y) {
      uint8_t* out = image->rgba.data() + static_cast<size_t>(y) * image->stride + x * 4;
      for (int c = 0; c < 4; ++c) {
        out[c] = static_cast<uint8_t>(std::clamp(sum[c] / divisor, 0.0f, 255.0f));
      }
      const int remove = std::clamp(y - r, 0, height - 1);
      const int add = std::clamp(y + r + 1, 0, height - 1);
      const uint8_t* remove_row = temp.data() + static_cast<size_t>(remove) * image->stride + x * 4;
      const uint8_t* add_row = temp.data() + static_cast<size_t>(add) * image->stride + x * 4;
      for (int c = 0; c < 4; ++c) {
        sum[c] += static_cast<float>(add_row[c]) - static_cast<float>(remove_row[c]);
      }
    }
  }
}

void CompositeImage(Surface& target, const Image& source, int offset_x, int offset_y, float opacity,
                    int32_t blend, const std::vector<Clip>& clips) {
  for (uint32_t y = 0; y < source.height; ++y) {
    const uint8_t* row = source.rgba.data() + static_cast<size_t>(y) * source.stride;
    for (uint32_t x = 0; x < source.width; ++x) {
      const uint8_t* pixel = row + static_cast<size_t>(x) * 4;
      if (pixel[3] == 0) {
        continue;
      }
      const int tx = offset_x + static_cast<int>(x);
      const int ty = offset_y + static_cast<int>(y);
      if (!InsideClips(clips, static_cast<float>(tx) + 0.5f, static_cast<float>(ty) + 0.5f)) {
        continue;
      }
      const Color color{pixel[0] / 255.0f, pixel[1] / 255.0f, pixel[2] / 255.0f, pixel[3] / 255.0f};
      BlendPixel(target, tx, ty, color, opacity, blend);
    }
  }
}

void DrawPath(Surface& surface, const PaintPath& path, const std::vector<Clip>& clips) {
  const bool has_shadow = path.state.shadow_color.a != 0;
  if (path.state.blur <= 0.0f && !has_shadow) {
    DrawPathDirect(surface, path, clips);
    return;
  }
  std::vector<Segment> flatten;
  FlattenPath(path.verbs, flatten, path.stroke);
  if (flatten.empty()) {
    return;
  }
  Bounds local = SegmentBounds(flatten);
  if (path.stroke) {
    const float half = std::max(0.25f, path.stroke_width * 0.5f);
    local.min_x -= half;
    local.min_y -= half;
    local.max_x += half;
    local.max_y += half;
  }
  Bounds world;
  TransformBounds(path.state.transform, local, &world);
  const float padding =
      std::ceil(std::max(path.state.blur, path.state.shadow_blur)) +
      std::max(std::fabs(path.state.shadow_offset_x), std::fabs(path.state.shadow_offset_y)) + 2.0f;
  const int x0 = std::max(0, static_cast<int>(std::floor(world.min_x - padding)));
  const int y0 = std::max(0, static_cast<int>(std::floor(world.min_y - padding)));
  const int x1 = std::min(surface.width, static_cast<int>(std::ceil(world.max_x + padding)));
  const int y1 = std::min(surface.height, static_cast<int>(std::ceil(world.max_y + padding)));
  if (x1 <= x0 || y1 <= y0) {
    return;
  }
  Image layer;
  layer.width = static_cast<uint32_t>(x1 - x0);
  layer.height = static_cast<uint32_t>(y1 - y0);
  layer.stride = layer.width * 4;
  layer.rgba.assign(static_cast<size_t>(layer.stride) * layer.height, 0);
  Surface layer_surface{layer.rgba.data(), static_cast<int>(layer.width),
                        static_cast<int>(layer.height), static_cast<int>(layer.stride)};
  PaintPath clean = path;
  clean.state.transform = AffineMultiply(
      AffineTranslate(-static_cast<float>(x0), -static_cast<float>(y0)), path.state.transform);
  clean.state.shadow_color.a = 0;
  clean.state.blur = 0.0f;
  clean.state.opacity = 1.0f;
  clean.state.blend = WY_BLEND_SRC_OVER;
  DrawPathDirect(layer_surface, clean, {});
  if (has_shadow) {
    Image shadow = layer;
    for (size_t index = 0; index + 3 < shadow.rgba.size(); index += 4) {
      shadow.rgba[index] = path.state.shadow_color.r;
      shadow.rgba[index + 1] = path.state.shadow_color.g;
      shadow.rgba[index + 2] = path.state.shadow_color.b;
      shadow.rgba[index + 3] = static_cast<uint8_t>(static_cast<uint32_t>(shadow.rgba[index + 3]) *
                                                    path.state.shadow_color.a / 255u);
    }
    BlurImage(&shadow, path.state.shadow_blur);
    CompositeImage(surface, shadow, x0 + static_cast<int>(std::lround(path.state.shadow_offset_x)),
                   y0 + static_cast<int>(std::lround(path.state.shadow_offset_y)),
                   path.state.opacity, path.state.blend, clips);
  }
  BlurImage(&layer, path.state.blur);
  CompositeImage(surface, layer, x0, y0, path.state.opacity, path.state.blend, clips);
}

void DrawRect(Surface& surface, const PaintRect& rect, const std::vector<Clip>& clips) {
  const bool has_shadow = rect.state.shadow_color.a != 0;
  if (rect.state.blur <= 0.0f && !has_shadow) {
    DrawRectDirect(surface, rect, clips);
    return;
  }
  Bounds local{rect.rect.x, rect.rect.y, rect.rect.x + rect.rect.w, rect.rect.y + rect.rect.h};
  Bounds world;
  TransformBounds(rect.state.transform, local, &world);
  const float padding =
      std::ceil(std::max(rect.state.blur, rect.state.shadow_blur)) +
      std::max(std::fabs(rect.state.shadow_offset_x), std::fabs(rect.state.shadow_offset_y)) + 2.0f;
  const int x0 = std::max(0, static_cast<int>(std::floor(world.min_x - padding)));
  const int y0 = std::max(0, static_cast<int>(std::floor(world.min_y - padding)));
  const int x1 = std::min(surface.width, static_cast<int>(std::ceil(world.max_x + padding)));
  const int y1 = std::min(surface.height, static_cast<int>(std::ceil(world.max_y + padding)));
  if (x1 <= x0 || y1 <= y0) {
    return;
  }
  Image layer;
  layer.width = static_cast<uint32_t>(x1 - x0);
  layer.height = static_cast<uint32_t>(y1 - y0);
  layer.stride = layer.width * 4;
  layer.rgba.assign(static_cast<size_t>(layer.stride) * layer.height, 0);
  Surface layer_surface{layer.rgba.data(), static_cast<int>(layer.width),
                        static_cast<int>(layer.height), static_cast<int>(layer.stride)};
  PaintRect clean = rect;
  clean.state.opacity = 1.0f;
  clean.state.blend = WY_BLEND_SRC_OVER;
  clean.state.blur = 0.0f;
  clean.state.shadow_color.a = 0;
  clean.state.transform = AffineMultiply(
      AffineTranslate(-static_cast<float>(x0), -static_cast<float>(y0)), rect.state.transform);
  DrawRectDirect(layer_surface, clean, {});
  if (has_shadow) {
    Image shadow = layer;
    for (size_t index = 0; index + 3 < shadow.rgba.size(); index += 4) {
      shadow.rgba[index] = rect.state.shadow_color.r;
      shadow.rgba[index + 1] = rect.state.shadow_color.g;
      shadow.rgba[index + 2] = rect.state.shadow_color.b;
      shadow.rgba[index + 3] = static_cast<uint8_t>(static_cast<uint32_t>(shadow.rgba[index + 3]) *
                                                    rect.state.shadow_color.a / 255u);
    }
    BlurImage(&shadow, rect.state.shadow_blur);
    CompositeImage(surface, shadow, x0 + static_cast<int>(std::lround(rect.state.shadow_offset_x)),
                   y0 + static_cast<int>(std::lround(rect.state.shadow_offset_y)),
                   rect.state.opacity, rect.state.blend, clips);
  }
  BlurImage(&layer, rect.state.blur);
  CompositeImage(surface, layer, x0, y0, rect.state.opacity, rect.state.blend, clips);
}

void DrawImage(wy_context* ctx, Surface& surface, const PaintImage& image,
               const std::vector<Clip>& clips) {
  const bool has_shadow = image.state.shadow_color.a != 0;
  if (image.state.blur <= 0.0f && !has_shadow) {
    DrawImageDirect(ctx, surface, image, clips);
    return;
  }
  Image layer;
  layer.width = static_cast<uint32_t>(surface.width);
  layer.height = static_cast<uint32_t>(surface.height);
  layer.stride = layer.width * 4;
  layer.rgba.assign(static_cast<size_t>(layer.stride) * layer.height, 0);
  Surface layer_surface{layer.rgba.data(), surface.width, surface.height, surface.stride};
  PaintImage clean = image;
  clean.state.opacity = 1.0f;
  clean.state.blend = WY_BLEND_SRC_OVER;
  clean.state.blur = 0.0f;
  clean.state.shadow_color.a = 0;
  DrawImageDirect(ctx, layer_surface, clean, {});
  if (has_shadow) {
    Image shadow = layer;
    for (size_t index = 0; index + 3 < shadow.rgba.size(); index += 4) {
      shadow.rgba[index] = image.state.shadow_color.r;
      shadow.rgba[index + 1] = image.state.shadow_color.g;
      shadow.rgba[index + 2] = image.state.shadow_color.b;
      shadow.rgba[index + 3] = static_cast<uint8_t>(static_cast<uint32_t>(shadow.rgba[index + 3]) *
                                                    image.state.shadow_color.a / 255u);
    }
    BlurImage(&shadow, image.state.shadow_blur);
    CompositeImage(surface, shadow, static_cast<int>(std::lround(image.state.shadow_offset_x)),
                   static_cast<int>(std::lround(image.state.shadow_offset_y)), image.state.opacity,
                   image.state.blend, clips);
  }
  BlurImage(&layer, image.state.blur);
  CompositeImage(surface, layer, 0, 0, image.state.opacity, image.state.blend, clips);
}

}  // namespace wenyi::software
