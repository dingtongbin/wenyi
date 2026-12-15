// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

#include "wenyi/wenyi.h"

namespace {

constexpr uint32_t kMaxTextureDimension = 8192;

}  // namespace

extern "C" {

wy_texture wy_texture_create(wy_context* ctx, const wy_texture_desc* desc) {
  if (ctx == nullptr || desc == nullptr || desc->pixels == nullptr || desc->width == 0 ||
      desc->height == 0) {
    return 0;
  }
  if (!wenyi::ValidStruct(desc, sizeof(*desc))) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "texture descriptor is invalid");
    return 0;
  }
  if (desc->width > kMaxTextureDimension || desc->height > kMaxTextureDimension ||
      desc->format < WY_TEXTURE_RGBA8_UNORM || desc->format > WY_TEXTURE_RGBA8_SRGB) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "texture size or format is invalid");
    return 0;
  }
  const uint32_t row_bytes = desc->width * 4;
  const uint32_t stride = desc->stride == 0 ? row_bytes : desc->stride;
  if (stride < row_bytes ||
      static_cast<size_t>(desc->height) > std::numeric_limits<size_t>::max() / stride) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "texture stride is invalid");
    return 0;
  }
  try {
    wenyi::TextureResource texture;
    texture.width = desc->width;
    texture.height = desc->height;
    texture.stride = row_bytes;
    texture.format = static_cast<wy_texture_format>(desc->format);
    texture.rgba.resize(static_cast<size_t>(texture.stride) * texture.height);
    const auto* source = static_cast<const uint8_t*>(desc->pixels);
    for (uint32_t y = 0; y < desc->height; ++y) {
      std::memcpy(texture.rgba.data() + static_cast<size_t>(y) * texture.stride,
                  source + static_cast<size_t>(y) * stride, texture.stride);
    }
    const wy_texture handle = ctx->textures.Create(std::move(texture));
    ++ctx->content_generation;
    ctx->dirty = true;
    return handle;
  } catch (...) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to create texture");
    return 0;
  }
}

void wy_texture_release(wy_context* ctx, wy_texture texture) {
  if (ctx == nullptr || texture == 0) {
    return;
  }
  ctx->textures.Destroy(texture);
  ++ctx->content_generation;
  ctx->dirty = true;
}

}  // extern "C"
