// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/internal.h"

#include "wenyi/wenyi_diagnostics.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "text/font_style.h"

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

void InvalidateContextFontSelection(wy_context* ctx) {
  if (ctx == nullptr) {
    return;
  }
  ++ctx->app.font_selection_version;
  ctx->app.font_selections.clear();
}

wy_font ResolveTextStyleFontHandle(wy_context* ctx, const wy_text_style& style) {
  if (ctx == nullptr) {
    return 0;
  }
  if (style.font != 0) {
    return style.font;
  }
  size_t family_length = 0;
  while (family_length < WY_FONT_FAMILY_MAX && style.font_family[family_length] != '\0') {
    ++family_length;
  }
  std::string requested_family(style.font_family, family_length);
  font_style_detail::TrimFamilyName(&requested_family);
  const int32_t raw_weight = style.font_weight;
  const int32_t raw_style = style.font_style;
  const bool has_family = !requested_family.empty();
  const bool has_weight = raw_weight != 0 && raw_weight != 400;
  const bool has_style = raw_style != 0;
  if (!has_family && !has_weight && !has_style) {
    return 0;
  }
  const int32_t requested_weight = std::clamp(raw_weight == 0 ? 400 : raw_weight, 1, 1000);
  int32_t requested_style = raw_style;
  if (requested_style < WY_FONT_STYLE_NORMAL || requested_style > WY_FONT_STYLE_OBLIQUE) {
    requested_style = WY_FONT_STYLE_NORMAL;
  }
  if (!has_family) {
    const Font* default_face = ResolveContextFont(ctx, 0);
    if (default_face == nullptr) {
      return 0;
    }
    requested_family = default_face->style_info().family;
    font_style_detail::TrimFamilyName(&requested_family);
    if (requested_family.empty()) {
      return 0;
    }
  }
  AppRuntime& app = ctx->app;
  for (const AppRuntime::FontSelectionCacheEntry& entry : app.font_selections) {
    if (entry.version == app.font_selection_version && entry.weight == requested_weight &&
        entry.style == requested_style && SameFontFamily(entry.family, requested_family)) {
      if (entry.handle == 0 || ctx->fonts.Get(entry.handle) != nullptr) {
        return entry.handle;
      }
      break;
    }
  }

  FontStyleInfo requested;
  requested.weight = static_cast<uint16_t>(requested_weight);
  requested.italic = requested_style == WY_FONT_STYLE_ITALIC;
  requested.oblique = requested_style == WY_FONT_STYLE_OBLIQUE;
  requested.family = requested_family;
  bool found = false;
  int best_score = 0;
  wy_font best_loaded_handle = 0;
  const AppRuntime::FontPathFace* best_path = nullptr;
  const auto consider_loaded = [&](wy_font handle) {
    const auto* resource = ctx->fonts.Get(handle);
    if (resource == nullptr || resource->get() == nullptr || !(*resource)->valid()) {
      return;
    }
    const FontStyleInfo& info = (*resource)->style_info();
    if (!SameFontFamily(info.family, requested_family)) {
      return;
    }
    const int score = FontStyleMatchScore(requested, info);
    if (!found || score < best_score) {
      found = true;
      best_score = score;
      best_loaded_handle = handle;
      best_path = nullptr;
    }
  };
  for (wy_font handle : app.loaded_fonts) {
    consider_loaded(handle);
  }
  if (ctx->default_font != 0) {
    consider_loaded(ctx->default_font);
  }

  if (!app.font_path_faces_built) {
    app.font_path_faces_built = true;
    for (const std::string& path : ctx->font_provider.fallback_paths) {
      FontStyleInfo info;
      if (!ReadFontFileStyleInfo(path, &info) || info.family.empty()) {
        continue;
      }
      AppRuntime::FontPathFace face;
      face.path = path;
      face.family = std::move(info.family);
      face.weight = info.weight;
      face.italic = info.italic;
      face.oblique = info.oblique;
      app.font_path_faces.push_back(std::move(face));
    }
  }
  for (const AppRuntime::FontPathFace& face : app.font_path_faces) {
    if (!SameFontFamily(face.family, requested_family)) {
      continue;
    }
    FontStyleInfo candidate;
    candidate.family = face.family;
    candidate.weight = face.weight;
    candidate.italic = face.italic;
    candidate.oblique = face.oblique;
    const int score = FontStyleMatchScore(requested, candidate);
    if (!found || score < best_score) {
      found = true;
      best_score = score;
      best_loaded_handle = 0;
      best_path = &face;
    }
  }

  wy_font result = 0;
  if (found) {
    if (best_loaded_handle != 0) {
      result = best_loaded_handle;
    } else if (best_path != nullptr) {
      for (const AppRuntime::FontPathHandle& entry : app.font_path_handles) {
        if (entry.path == best_path->path && entry.handle != 0 &&
            ctx->fonts.Get(entry.handle) != nullptr) {
          result = entry.handle;
          break;
        }
      }
      if (result == 0) {
        std::vector<uint8_t> bytes;
        if (ReadFontFileBytes(best_path->path, &bytes)) {
          std::shared_ptr<Font> loaded = LoadSharedFont(ctx, bytes.data(), bytes.size());
          if (loaded != nullptr) {
            try {
              result = ctx->fonts.Create(std::move(loaded));
            } catch (...) {
              result = 0;
            }
          }
        }
        if (result != 0) {
          bool updated = false;
          for (AppRuntime::FontPathHandle& entry : app.font_path_handles) {
            if (entry.path == best_path->path) {
              entry.handle = result;
              updated = true;
              break;
            }
          }
          if (!updated) {
            try {
              app.font_path_handles.push_back({best_path->path, result});
            } catch (...) {
              ctx->fonts.Destroy(result);
              result = 0;
            }
          }
          if (result != 0) {
            try {
              app.selected_fonts.push_back(result);
            } catch (...) {
            }
          }
        }
      }
    }
  }
  try {
    app.font_selections.push_back(
        {requested_family, requested_weight, requested_style, app.font_selection_version, result});
  } catch (...) {
  }
  return result;
}

const Font* ResolveTextStyleFont(wy_context* ctx, const wy_text_style& style) {
  return ResolveContextFont(ctx, ResolveTextStyleFontHandle(ctx, style));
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
    try {
      ctx->app.loaded_fonts.push_back(handle);
    } catch (...) {
      ctx->fonts.Destroy(handle);
      throw;
    }
    wenyi::InvalidateContextFontSelection(ctx);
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
  auto& loaded = ctx->app.loaded_fonts;
  loaded.erase(std::remove(loaded.begin(), loaded.end(), font), loaded.end());
  wenyi::InvalidateContextFontSelection(ctx);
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
