// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

namespace wenyi::software {

void BlurImage(Image* image, float radius) {
  if (image == nullptr || radius <= 0.0f || image->width == 0 || image->height == 0) {
    return;
  }
  const int r = std::min(64, std::max(1, static_cast<int>(std::ceil(radius))));
  const int width = static_cast<int>(image->width);
  const int height = static_cast<int>(image->height);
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
      out[0] = static_cast<uint8_t>(std::clamp(s0 / divisor, 0.0f, 255.0f));
      out[1] = static_cast<uint8_t>(std::clamp(s1 / divisor, 0.0f, 255.0f));
      out[2] = static_cast<uint8_t>(std::clamp(s2 / divisor, 0.0f, 255.0f));
      out[3] = static_cast<uint8_t>(std::clamp(s3 / divisor, 0.0f, 255.0f));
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
        out[index] = static_cast<uint8_t>(std::clamp(sums[index] / divisor, 0.0f, 255.0f));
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
}

bool PaintHasShadow(const PaintState& state) {
  return state.shadow_color.a != 0 || state.shadow_ambient_color.a != 0;
}

float PaintShadowPadding(const PaintState& state) {
  const float primary =
      std::ceil(std::max(state.blur, state.shadow_blur)) +
      std::max(std::fabs(state.shadow_offset_x), std::fabs(state.shadow_offset_y)) + 2.0f;
  if (state.shadow_ambient_color.a == 0) {
    return primary;
  }
  const float ambient =
      std::ceil(std::max(state.blur, state.shadow_ambient_blur)) +
      std::max(std::fabs(state.shadow_ambient_offset_x), std::fabs(state.shadow_ambient_offset_y)) +
      2.0f;
  return std::max(primary, ambient);
}

void CompositeShadowLayer(Surface& surface, const Image& layer, const wy_color& color,
                          float offset_x, float offset_y, float blur, float opacity, int32_t blend,
                          const std::vector<Clip>& clips, int origin_x, int origin_y) {
  if (color.a == 0) {
    return;
  }
  Image shadow = layer;
  for (size_t index = 0; index + 3 < shadow.rgba.size(); index += 4) {
    shadow.rgba[index] = color.r;
    shadow.rgba[index + 1] = color.g;
    shadow.rgba[index + 2] = color.b;
    shadow.rgba[index + 3] =
        static_cast<uint8_t>(static_cast<uint32_t>(shadow.rgba[index + 3]) * color.a / 255u);
  }
  BlurImage(&shadow, blur);
  CompositeImage(surface, shadow, origin_x + static_cast<int>(std::lround(offset_x)),
                 origin_y + static_cast<int>(std::lround(offset_y)), opacity, blend, clips);
}

void DrawPath(Surface& surface, const PaintPath& path, const PaintState& state,
              const std::vector<Clip>& clips) {
  const bool has_primary = state.shadow_color.a != 0;
  const bool has_ambient = state.shadow_ambient_color.a != 0;
  const bool has_shadow = has_primary || has_ambient;
  if (state.blur <= 0.0f && !has_shadow) {
    DrawPathDirect(surface, path, state, clips);
    return;
  }
  SoftwareScratch* scratch = CurrentSoftwareScratch();
  std::optional<SoftwareScratch> local_scratch;
  if (scratch == nullptr) {
    local_scratch.emplace();
    scratch = &*local_scratch;
  }
  std::vector<Segment>& flatten = scratch->flatten_segments;
  flatten.clear();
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
  TransformBounds(state.transform, local, &world);
  const float padding = PaintShadowPadding(state);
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
  PaintState clean_state = state;
  clean_state.transform = AffineMultiply(
      AffineTranslate(-static_cast<float>(x0), -static_cast<float>(y0)), state.transform);
  clean_state.shadow_color.a = 0;
  clean_state.shadow_ambient_color.a = 0;
  clean_state.blur = 0.0f;
  clean_state.opacity = 1.0f;
  clean_state.blend = WY_BLEND_SRC_OVER;
  DrawPathDirect(layer_surface, path, clean_state, {});
  if (has_ambient) {
    CompositeShadowLayer(surface, layer, state.shadow_ambient_color, state.shadow_ambient_offset_x,
                         state.shadow_ambient_offset_y, state.shadow_ambient_blur, state.opacity,
                         state.blend, clips, x0, y0);
  }
  if (has_primary) {
    CompositeShadowLayer(surface, layer, state.shadow_color, state.shadow_offset_x,
                         state.shadow_offset_y, state.shadow_blur, state.opacity, state.blend,
                         clips, x0, y0);
  }
  BlurImage(&layer, state.blur);
  CompositeImage(surface, layer, x0, y0, state.opacity, state.blend, clips);
}

void DrawRect(Surface& surface, const PaintRect& rect, const std::vector<Clip>& clips) {
  const bool has_primary = rect.state.shadow_color.a != 0;
  const bool has_ambient = rect.state.shadow_ambient_color.a != 0;
  const bool has_shadow = has_primary || has_ambient;
  if (rect.state.blur <= 0.0f && !has_shadow) {
    DrawRectDirect(surface, rect, clips);
    return;
  }
  Bounds local{rect.rect.x, rect.rect.y, rect.rect.x + rect.rect.w, rect.rect.y + rect.rect.h};
  Bounds world;
  TransformBounds(rect.state.transform, local, &world);
  const float padding = PaintShadowPadding(rect.state);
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
  clean.state.shadow_ambient_color.a = 0;
  clean.state.transform = AffineMultiply(
      AffineTranslate(-static_cast<float>(x0), -static_cast<float>(y0)), rect.state.transform);
  DrawRectDirect(layer_surface, clean, {});
  if (has_ambient) {
    CompositeShadowLayer(surface, layer, rect.state.shadow_ambient_color,
                         rect.state.shadow_ambient_offset_x, rect.state.shadow_ambient_offset_y,
                         rect.state.shadow_ambient_blur, rect.state.opacity, rect.state.blend,
                         clips, x0, y0);
  }
  if (has_primary) {
    CompositeShadowLayer(surface, layer, rect.state.shadow_color, rect.state.shadow_offset_x,
                         rect.state.shadow_offset_y, rect.state.shadow_blur, rect.state.opacity,
                         rect.state.blend, clips, x0, y0);
  }
  BlurImage(&layer, rect.state.blur);
  CompositeImage(surface, layer, x0, y0, rect.state.opacity, rect.state.blend, clips);
}

void DrawImage(wy_context* ctx, Surface& surface, const PaintImage& image,
               const std::vector<Clip>& clips) {
  const bool has_primary = image.state.shadow_color.a != 0;
  const bool has_ambient = image.state.shadow_ambient_color.a != 0;
  const bool has_shadow = has_primary || has_ambient;
  if (image.state.blur <= 0.0f && !has_shadow) {
    DrawImageDirect(ctx, surface, image, clips);
    return;
  }
  Bounds local{image.dst.x, image.dst.y, image.dst.x + image.dst.w, image.dst.y + image.dst.h};
  Bounds world;
  TransformBounds(image.state.transform, local, &world);
  const float padding = PaintShadowPadding(image.state);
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
  PaintImage clean = image;
  clean.state.opacity = 1.0f;
  clean.state.blend = WY_BLEND_SRC_OVER;
  clean.state.blur = 0.0f;
  clean.state.shadow_color.a = 0;
  clean.state.shadow_ambient_color.a = 0;
  clean.state.transform = AffineMultiply(
      AffineTranslate(-static_cast<float>(x0), -static_cast<float>(y0)), image.state.transform);
  DrawImageDirect(ctx, layer_surface, clean, {});
  if (has_ambient) {
    CompositeShadowLayer(surface, layer, image.state.shadow_ambient_color,
                         image.state.shadow_ambient_offset_x, image.state.shadow_ambient_offset_y,
                         image.state.shadow_ambient_blur, image.state.opacity, image.state.blend,
                         clips, x0, y0);
  }
  if (has_primary) {
    CompositeShadowLayer(surface, layer, image.state.shadow_color, image.state.shadow_offset_x,
                         image.state.shadow_offset_y, image.state.shadow_blur, image.state.opacity,
                         image.state.blend, clips, x0, y0);
  }
  BlurImage(&layer, image.state.blur);
  CompositeImage(surface, layer, x0, y0, image.state.opacity, image.state.blend, clips);
}

}  // namespace wenyi::software
