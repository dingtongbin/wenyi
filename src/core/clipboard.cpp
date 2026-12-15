// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cstring>
#include <new>
#include <string>
#include <string_view>
#include <utility>

#include "adapters/platform_adapter.h"
#include "core/internal.h"
#include "wenyi/wenyi.h"

extern "C" {

wy_status wy_context_clipboard_read_text(wy_context* ctx, wy_buffer** out) {
  if (ctx == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = nullptr;
  if (ctx->platform == nullptr) {
    wenyi::SetError(ctx, WY_ERR_UNSUPPORTED, "context has no platform adapter");
    return WY_ERR_UNSUPPORTED;
  }
  std::string text;
  wy_status status = WY_OK;
  try {
    status = ctx->platform->clipboard_read_text(&text);
  } catch (...) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy the system clipboard text");
    return WY_ERR_OUT_OF_MEMORY;
  }
  if (status != WY_OK) {
    wenyi::SetError(ctx, status,
                    status == WY_ERR_UNSUPPORTED ? "platform adapter has no clipboard route"
                                                 : "failed to read the system clipboard");
    return status;
  }
  if (text.size() > wenyi::kMaxPublicStringBytes) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "clipboard text is too large");
    return WY_ERR_INVALID_ARGUMENT;
  }
  auto* buffer = new (std::nothrow) wy_buffer();
  if (buffer == nullptr) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to allocate the clipboard buffer");
    return WY_ERR_OUT_OF_MEMORY;
  }
  try {
    buffer->impl.data = std::move(text);
  } catch (...) {
    delete buffer;
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy clipboard text");
    return WY_ERR_OUT_OF_MEMORY;
  }
  *out = buffer;
  return WY_OK;
}

wy_status wy_context_clipboard_write_text(wy_context* ctx, const char* utf8, uint32_t len) {
  if (ctx == nullptr || (utf8 == nullptr && len != 0)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (len > wenyi::kMaxPublicStringBytes) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "clipboard text is too large");
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (len != 0 && std::memchr(utf8, '\0', len) != nullptr) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "clipboard text contains a NUL byte");
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (ctx->platform == nullptr) {
    wenyi::SetError(ctx, WY_ERR_UNSUPPORTED, "context has no platform adapter");
    return WY_ERR_UNSUPPORTED;
  }
  wy_status status = WY_OK;
  try {
    status =
        ctx->platform->clipboard_write_text(std::string_view(utf8 != nullptr ? utf8 : "", len));
  } catch (...) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy the clipboard text");
    return WY_ERR_OUT_OF_MEMORY;
  }
  if (status != WY_OK) {
    wenyi::SetError(ctx, status,
                    status == WY_ERR_UNSUPPORTED ? "platform adapter has no clipboard route"
                                                 : "failed to write the system clipboard");
  }
  return status;
}

}  // extern "C"
