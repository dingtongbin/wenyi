// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/internal.h"

#include "adapters/platform_adapter.h"
#include "wenyi/wenyi.h"

namespace wenyi {

bool RefreshSystemTheme(wy_context* ctx) {
  if (ctx == nullptr || ctx->platform == nullptr) {
    return false;
  }
  PlatformSystemTheme theme;
  if (!ctx->platform->system_theme(&theme)) {
    return false;
  }
  ctx->system_theme.struct_size = sizeof(ctx->system_theme);
  ctx->system_theme.color_scheme = theme.color_scheme;
  ctx->system_theme.flags = theme.flags;
  ctx->system_theme.accent = theme.accent;
  ctx->system_theme.background = theme.background;
  ctx->system_theme.surface = theme.surface;
  ctx->system_theme.text = theme.text;
  ctx->system_theme_valid = true;
  return true;
}

}  // namespace wenyi

extern "C" {

wy_status wy_context_get_system_theme(wy_context* ctx, wy_system_theme* out) {
  if (ctx == nullptr || out == nullptr || !wenyi::ValidStruct(out, sizeof(*out))) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (ctx->platform == nullptr) {
    return WY_ERR_UNSUPPORTED;
  }
  if (!ctx->platform->initialize()) {
    wenyi::SetError(ctx, WY_ERR_UNSUPPORTED, "platform initialization failed for theme query");
    return WY_ERR_UNSUPPORTED;
  }
  if (!wenyi::RefreshSystemTheme(ctx)) {
    wenyi::SetError(ctx, WY_ERR_UNSUPPORTED, "platform adapter has no system-theme route");
    return WY_ERR_UNSUPPORTED;
  }
  *out = ctx->system_theme;
  out->struct_size = sizeof(*out);
  return WY_OK;
}

}  // extern "C"
