// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "gpu_internal.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>

namespace wenyi::gpu {
namespace {

// Non-mask effect targets are pooled by a coarse allocation extent. The content
// rectangle still stays exact; only the backing texture is rounded up so a
// 1-pixel damage change does not force a new texture (and a Vulkan allocator
// defrag) on every frame.
uint32_t PoolExtent(uint32_t value, bool mask) {
  if (mask) {
    return value;
  }
  constexpr uint32_t kPoolBucket = 64;
  const uint32_t rounded = ((value + kPoolBucket - 1) / kPoolBucket) * kPoolBucket;
  return std::max<uint32_t>(rounded, kPoolBucket);
}

// Bound the total pooled transient target bytes across every ring slot, not per
// slot. Three rotating slots must share one budget so the pool cannot grow to
// three times the limit.
constexpr uint64_t kTransientPoolBudgetBytes = 96ull * 1024ull * 1024ull;

uint64_t PoolBytes(const std::vector<TransientTexture>& pool) {
  uint64_t bytes = 0;
  for (const TransientTexture& entry : pool) {
    if (entry.texture != nullptr) {
      bytes += static_cast<uint64_t>(entry.width) * entry.height * (entry.mask ? 1ull : 4ull);
    }
  }
  return bytes;
}

uint64_t TotalTransientPoolBytes(const GpuState& state) {
  uint64_t bytes = 0;
  for (const auto& pool : state.transient_pools) {
    bytes += PoolBytes(pool);
  }
  return bytes;
}

}  // namespace

void ReleaseTransientPools(GpuState& state) {
  for (auto& pool : state.transient_pools) {
    for (TransientTexture& entry : pool) {
      if (entry.texture != nullptr) {
        SDL_ReleaseGPUTexture(state.device, entry.texture);
        entry.texture = nullptr;
      }
    }
    pool.clear();
  }
}

bool CreateEffectTarget(GpuState& state, uint32_t frame_width, uint32_t frame_height, bool mask,
                        SDL_FColor clear_color, const wy_rect* bounds, Target* target,
                        std::vector<SDL_GPUTexture*>* owned_textures) {
  if (target == nullptr) {
    return false;
  }
  *target = Target{};
  int32_t x = 0;
  int32_t y = 0;
  uint32_t target_width = frame_width;
  uint32_t target_height = frame_height;
  if (bounds != nullptr && bounds->w > 0.0f && bounds->h > 0.0f) {
    const int32_t x0 = std::max(0, static_cast<int32_t>(std::floor(bounds->x)));
    const int32_t y0 = std::max(0, static_cast<int32_t>(std::floor(bounds->y)));
    const int32_t x1 = std::min(static_cast<int32_t>(frame_width),
                                static_cast<int32_t>(std::ceil(bounds->x + bounds->w)));
    const int32_t y1 = std::min(static_cast<int32_t>(frame_height),
                                static_cast<int32_t>(std::ceil(bounds->y + bounds->h)));
    if (x1 > x0 && y1 > y0) {
      x = x0;
      y = y0;
      target_width = static_cast<uint32_t>(x1 - x0);
      target_height = static_cast<uint32_t>(y1 - y0);
    }
  }
  if (!FullFrameTransientFits(target_width, target_height, mask ? 1 : 4)) {
    return false;
  }
  const SDL_GPUTextureFormat format = mask ? SDL_GPU_TEXTUREFORMAT_R8_UNORM : state.target_format;
  const uint32_t texture_width = PoolExtent(target_width, mask);
  const uint32_t texture_height = PoolExtent(target_height, mask);
  SDL_GPUTexture* texture = nullptr;
  bool pooled = false;
  bool created = false;
  if (state.transient_pool_enabled) {
    auto& pool = state.transient_pools[state.transient_slot];
    TransientTexture* slot = nullptr;
    TransientTexture* best_fit = nullptr;
    for (TransientTexture& entry : pool) {
      if (entry.used || entry.format != format || entry.mask != mask || entry.texture == nullptr) {
        continue;
      }
      if (entry.width == texture_width && entry.height == texture_height) {
        slot = &entry;
        break;
      }
      if (entry.width >= texture_width && entry.height >= texture_height &&
          (best_fit == nullptr ||
           entry.width * entry.height < best_fit->width * best_fit->height)) {
        best_fit = &entry;
      }
    }
    if (slot == nullptr) {
      slot = best_fit;
    }
    if (slot == nullptr) {
      const size_t pool_limit = state.frames_in_flight <= 1 ? 48u : 16u;
      const uint64_t texture_bytes =
          static_cast<uint64_t>(texture_width) * texture_height * (mask ? 1ull : 4ull);
      if (pool.size() < pool_limit &&
          TotalTransientPoolBytes(state) + texture_bytes <= kTransientPoolBudgetBytes) {
        pool.emplace_back();
        slot = &pool.back();
      }
    }
    if (slot != nullptr) {
      if (slot->texture == nullptr || slot->width != texture_width ||
          slot->height != texture_height || slot->format != format || slot->mask != mask) {
        if (slot->texture != nullptr) {
          SDL_ReleaseGPUTexture(state.device, slot->texture);
          slot->texture = nullptr;
        }
        slot->texture =
            CreateTexture(state, texture_width, texture_height, format,
                          SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
        created = slot->texture != nullptr;
        if (slot->texture != nullptr) {
          slot->width = texture_width;
          slot->height = texture_height;
          slot->format = format;
          slot->mask = mask;
        } else {
          slot->width = 0;
          slot->height = 0;
          slot->format = SDL_GPU_TEXTUREFORMAT_INVALID;
          slot->mask = false;
        }
      }
      if (slot->texture != nullptr) {
        slot->used = true;
        texture = slot->texture;
        pooled = true;
      }
    }
  }
  if (texture == nullptr) {
    texture = CreateTexture(state, texture_width, texture_height, format,
                            SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
    created = texture != nullptr;
  }
  if (texture == nullptr) {
    return false;
  }
  if (created) {
    ++state.transient_target_allocations;
  } else {
    ++state.transient_target_reuses;
  }
  target->x = x;
  target->y = y;
  target->width = target_width;
  target->height = target_height;
  target->texture_width = texture_width;
  target->texture_height = texture_height;
  target->mask = mask;
  target->needs_clear = true;
  target->clear_color = clear_color;
  target->texture = texture;
  if (!pooled && owned_textures != nullptr) {
    owned_textures->push_back(texture);
  }
  return true;
}

}  // namespace wenyi::gpu
