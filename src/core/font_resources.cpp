// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/internal.h"

#include "wenyi/wenyi_diagnostics.h"

#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

namespace {

constexpr uint64_t kMaxFontBytes = 64ull << 20;

uint64_t HashFontBytes(const uint8_t* bytes, size_t size) {
  uint64_t hash = 1469598103934665603ull;
  for (size_t index = 0; index < size; ++index) {
    hash ^= bytes[index];
    hash *= 1099511628211ull;
  }
  hash ^= static_cast<uint64_t>(size) * 0x9e3779b97f4a7c15ull;
  hash ^= hash >> 33;
  hash *= 0xff51afd7ed558ccdull;
  hash ^= hash >> 33;
  return hash;
}

std::shared_ptr<wenyi::Font> LoadSharedFont(wy_context* ctx, const void* data, size_t size) {
  if (ctx == nullptr || data == nullptr || size == 0) {
    return nullptr;
  }
  const auto* bytes = static_cast<const uint8_t*>(data);
  const uint64_t key = HashFontBytes(bytes, size);
  auto& cache = ctx->app.font_content_cache;
  for (auto it = cache.begin(); it != cache.end();) {
    if (it->font.expired()) {
      it = cache.erase(it);
      continue;
    }
    if (it->hash == key) {
      const std::shared_ptr<wenyi::Font> existing = it->font.lock();
      if (existing != nullptr && existing->valid() && existing->size() == size &&
          std::memcmp(existing->data(), bytes, size) == 0) {
        return existing;
      }
    }
    ++it;
  }
  std::shared_ptr<wenyi::Font> font =
      wenyi::Font::FromMemory(bytes, size, ctx->font_provider.fallback_paths);
  if (font != nullptr) {
    cache.push_back({key, font});
  }
  return font;
}

std::shared_ptr<wenyi::Font> NonOwningEmbeddedFont() {
  return std::shared_ptr<wenyi::Font>(const_cast<wenyi::Font*>(&wenyi::Font::Embedded()),
                                      [](wenyi::Font*) {});
}

std::shared_ptr<wenyi::Font> ProviderDefaultFont(wy_context* ctx) {
  const wenyi::Font& embedded = wenyi::Font::Embedded();
  if (ctx == nullptr || embedded.data() == nullptr || embedded.size() == 0) {
    return NonOwningEmbeddedFont();
  }
  auto font = LoadSharedFont(ctx, embedded.data(), embedded.size());
  return font != nullptr ? std::move(font) : NonOwningEmbeddedFont();
}

}  // namespace

namespace wenyi {

wy_font EnsureContextDefaultFont(wy_context* ctx) {
  if (ctx == nullptr) {
    return 0;
  }
  if (ctx->default_font != 0 && ctx->fonts.Get(ctx->default_font) != nullptr) {
    return ctx->default_font;
  }
  try {
    ctx->default_font = ctx->fonts.Create(ProviderDefaultFont(ctx));
  } catch (...) {
    SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to create default font resource");
    return 0;
  }
  return ctx->default_font;
}

const Font* ResolveContextFont(wy_context* ctx, wy_font handle) {
  if (ctx == nullptr) {
    return &Font::Embedded();
  }
  // The context default is created eagerly at context creation. Resolution is
  // called from software/GPU worker threads, so it must never mutate the
  // resource store or lazily create a font here.
  const wy_font resolved = handle != 0 ? handle : ctx->default_font;
  if (resolved != 0) {
    const auto* resource = ctx->fonts.Get(resolved);
    if (resource != nullptr && resource->get() != nullptr && (*resource)->valid()) {
      return resource->get();
    }
  }
  return &Font::Embedded();
}

}  // namespace wenyi

extern "C" {

wy_font wy_font_default(wy_context* ctx) { return wenyi::EnsureContextDefaultFont(ctx); }

wy_font wy_font_load(wy_context* ctx, const void* data, uint64_t size) {
  if (ctx == nullptr || data == nullptr || size == 0 || size > kMaxFontBytes ||
      size > static_cast<uint64_t>(SIZE_MAX)) {
    return 0;
  }
  try {
    auto font = LoadSharedFont(ctx, data, static_cast<size_t>(size));
    if (!font) {
      wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "font data is not a valid TTF/OTF face");
      return 0;
    }
    const wy_font handle = ctx->fonts.Create(std::move(font));
    ++ctx->content_generation;
    wenyi::InvalidateLayout(ctx);
    return handle;
  } catch (...) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to load font");
    return 0;
  }
}

void wy_font_release(wy_context* ctx, wy_font font) {
  if (ctx == nullptr || font == 0) {
    return;
  }
  ctx->fonts.Destroy(font);
  if (ctx->default_font == font) {
    ctx->default_font = 0;
  }
  ++ctx->content_generation;
  wenyi::InvalidateLayout(ctx);
}

wy_status wy_context_dump_font_provider(wy_context* ctx, wy_buffer** out) {
  if (ctx == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = nullptr;
  auto* buffer = new (std::nothrow) wy_buffer();
  if (buffer == nullptr) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  try {
    buffer->impl.data = wenyi::FontProviderJson(ctx->font_provider);
  } catch (...) {
    delete buffer;
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to build font provider report");
    return WY_ERR_OUT_OF_MEMORY;
  }
  *out = buffer;
  return WY_OK;
}

}  // extern "C"
