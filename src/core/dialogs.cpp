// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "adapters/platform_adapter.h"
#include "core/internal.h"
#include "core/window_internal.h"
#include "wenyi/wenyi.h"

namespace wenyi {
namespace {

wy_status ValidateText(wy_context* ctx, const char* text, const char* label) {
  if (text == nullptr) {
    return WY_OK;
  }
  if (BoundedCStringLength(text) > kMaxPublicStringBytes) {
    SetError(ctx, WY_ERR_INVALID_ARGUMENT, std::string(label) + " is too long");
    return WY_ERR_INVALID_ARGUMENT;
  }
  return WY_OK;
}

wy_status CopyText(wy_context* ctx, const char* text, const char* label, std::string* out) {
  const wy_status status = ValidateText(ctx, text, label);
  if (status != WY_OK) {
    return status;
  }
  try {
    out->assign(text != nullptr ? text : "");
  } catch (...) {
    SetError(ctx, WY_ERR_OUT_OF_MEMORY, std::string("failed to copy ") + label);
    return WY_ERR_OUT_OF_MEMORY;
  }
  return WY_OK;
}

wy_status BuildFileDialog(wy_context* ctx, const wy_file_dialog_desc& desc,
                          PlatformFileDialogDesc* out) {
  if (!ValidStruct(&desc, sizeof(desc))) {
    SetError(ctx, WY_ERR_INVALID_ARGUMENT, "file dialog descriptor is truncated");
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (desc.filter_count > kMaxPlatformDialogPaths ||
      (desc.filters == nullptr && desc.filter_count != 0)) {
    SetError(ctx, WY_ERR_INVALID_ARGUMENT, "file dialog filters are invalid");
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_status status = CopyText(ctx, desc.title, "file dialog title", &out->title);
  if (status != WY_OK) {
    return status;
  }
  status =
      CopyText(ctx, desc.default_location, "file dialog default location", &out->default_location);
  if (status != WY_OK) {
    return status;
  }
  out->allow_multiple = desc.allow_multiple != 0;
  try {
    out->filters.resize(desc.filter_count);
  } catch (...) {
    SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to allocate file dialog filters");
    return WY_ERR_OUT_OF_MEMORY;
  }
  size_t total = 0;
  for (uint32_t index = 0; index < desc.filter_count; ++index) {
    if (!ValidStruct(&desc.filters[index], sizeof(wy_dialog_filter))) {
      SetError(ctx, WY_ERR_INVALID_ARGUMENT, "file dialog filter is truncated");
      return WY_ERR_INVALID_ARGUMENT;
    }
    const char* name = desc.filters[index].name;
    const char* pattern = desc.filters[index].pattern;
    const size_t name_length = BoundedCStringLength(name);
    const size_t pattern_length = BoundedCStringLength(pattern);
    if (name_length > kMaxPublicStringBytes || pattern_length > kMaxPublicStringBytes ||
        total + name_length + pattern_length > kMaxPublicStringBytes) {
      SetError(ctx, WY_ERR_INVALID_ARGUMENT, "file dialog filter text is too large");
      return WY_ERR_INVALID_ARGUMENT;
    }
    total += name_length + pattern_length;
    try {
      out->filters[index].name = name != nullptr ? name : "";
      out->filters[index].pattern = pattern != nullptr ? pattern : "";
    } catch (...) {
      SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy file dialog filters");
      return WY_ERR_OUT_OF_MEMORY;
    }
  }
  return WY_OK;
}

wy_status RequestFileDialog(wy_window* window, const wy_file_dialog_desc* desc,
                            wy_file_dialog_fn fn, void* user, bool save) {
  if (window == nullptr || window->ctx == nullptr || window->ctx->platform == nullptr ||
      window->platform_window == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  wy_context* ctx = window->ctx;
  if (desc == nullptr || fn == nullptr) {
    SetError(ctx, WY_ERR_INVALID_ARGUMENT, "file dialog descriptor and callback are required");
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (window->pending_file_dialog.fn != nullptr) {
    SetError(ctx, WY_ERR_INVALID_STATE, "a file dialog is already pending for this window");
    return WY_ERR_INVALID_STATE;
  }
  const uint32_t required = save ? WY_SERVICE_CAP_DIALOG_SAVE : WY_SERVICE_CAP_DIALOG_OPEN;
  if ((ctx->platform->service_capabilities() & required) == 0) {
    SetError(ctx, WY_ERR_UNSUPPORTED, "platform adapter has no native file dialog route");
    return WY_ERR_UNSUPPORTED;
  }
  PlatformFileDialogDesc native;
  const wy_status status = BuildFileDialog(ctx, *desc, &native);
  if (status != WY_OK) {
    return status;
  }
  if (save && native.allow_multiple) {
    SetError(ctx, WY_ERR_INVALID_ARGUMENT, "a save dialog cannot allow multiple files");
    return WY_ERR_INVALID_ARGUMENT;
  }
  uint64_t request_id = 0;
  try {
    request_id = ctx->platform->open_file_dialog(window->platform_window, native, save);
  } catch (...) {
    SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to start the native file dialog");
    return WY_ERR_OUT_OF_MEMORY;
  }
  if (request_id == 0) {
    SetError(ctx, WY_ERR_IO, "failed to open the native file dialog");
    return WY_ERR_IO;
  }
  window->pending_file_dialog.request_id = request_id;
  window->pending_file_dialog.fn = fn;
  window->pending_file_dialog.user = user;
  return WY_OK;
}

wy_status BuildMessageDialog(wy_context* ctx, const wy_message_dialog_desc& desc,
                             PlatformMessageDialogDesc* out) {
  if (!ValidStruct(&desc, sizeof(desc))) {
    SetError(ctx, WY_ERR_INVALID_ARGUMENT, "message dialog descriptor is truncated");
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (desc.button_count > kMaxPlatformDialogPaths ||
      (desc.buttons == nullptr && desc.button_count != 0) ||
      (desc.flags & ~(WY_MESSAGE_DIALOG_ERROR | WY_MESSAGE_DIALOG_WARNING |
                      WY_MESSAGE_DIALOG_INFORMATION)) != 0) {
    SetError(ctx, WY_ERR_INVALID_ARGUMENT, "message dialog description is invalid");
    return WY_ERR_INVALID_ARGUMENT;
  }
  const int32_t max_button = static_cast<int32_t>(desc.button_count);
  if (desc.default_button < -1 || desc.default_button > max_button || desc.cancel_button < -1 ||
      desc.cancel_button > max_button) {
    SetError(ctx, WY_ERR_INVALID_ARGUMENT, "message dialog button selection is invalid");
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_status status = CopyText(ctx, desc.title, "message dialog title", &out->title);
  if (status != WY_OK) {
    return status;
  }
  status = CopyText(ctx, desc.message, "message dialog text", &out->message);
  if (status != WY_OK) {
    return status;
  }
  out->default_button = desc.default_button;
  out->cancel_button = desc.cancel_button;
  out->flags = desc.flags;
  size_t total = 0;
  try {
    out->buttons.reserve(desc.button_count);
    for (uint32_t index = 0; index < desc.button_count; ++index) {
      const char* button = desc.buttons[index];
      const size_t length = BoundedCStringLength(button);
      if (length > kMaxPublicStringBytes || total + length > kMaxPublicStringBytes) {
        SetError(ctx, WY_ERR_INVALID_ARGUMENT, "message dialog button text is too large");
        return WY_ERR_INVALID_ARGUMENT;
      }
      total += length;
      out->buttons.emplace_back(button != nullptr ? button : "");
    }
  } catch (...) {
    SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy message dialog buttons");
    return WY_ERR_OUT_OF_MEMORY;
  }
  return WY_OK;
}

}  // namespace

void PumpWindowDialogs(wy_window* window) {
  if (window == nullptr || window->ctx == nullptr || window->ctx->platform == nullptr ||
      window->pending_file_dialog.fn == nullptr) {
    return;
  }
  wy_context* ctx = window->ctx;
  PlatformFileDialogResult result;
  while (ctx->platform->poll_file_dialog(&result)) {
    if (result.request_id != window->pending_file_dialog.request_id) {
      continue;
    }
    const PendingFileDialog pending = window->pending_file_dialog;
    window->pending_file_dialog = PendingFileDialog{};
    std::vector<const char*> paths;
    wy_status result_status = result.status;
    try {
      if (result.status == WY_OK) {
        paths.reserve(result.paths.size());
        for (const std::string& path : result.paths) {
          paths.push_back(path.c_str());
        }
      }
    } catch (...) {
      paths.clear();
      result_status = WY_ERR_OUT_OF_MEMORY;
    }
    pending.fn(pending.user, result_status, paths.empty() ? nullptr : paths.data(),
               static_cast<uint32_t>(paths.size()));
    if (ctx->window != window) {
      // The callback destroyed the window; its pending state is gone.
      return;
    }
    return;
  }
}

}  // namespace wenyi

extern "C" {

wy_status wy_window_open_file_dialog(wy_window* window, const wy_file_dialog_desc* desc,
                                     wy_file_dialog_fn fn, void* user) {
  return wenyi::RequestFileDialog(window, desc, fn, user, false);
}

wy_status wy_window_save_file_dialog(wy_window* window, const wy_file_dialog_desc* desc,
                                     wy_file_dialog_fn fn, void* user) {
  return wenyi::RequestFileDialog(window, desc, fn, user, true);
}

wy_status wy_window_show_message_dialog(wy_window* window, const wy_message_dialog_desc* desc,
                                        int32_t* out_button) {
  if (window == nullptr || window->ctx == nullptr || window->ctx->platform == nullptr ||
      window->platform_window == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  wy_context* ctx = window->ctx;
  if (desc == nullptr || out_button == nullptr) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT,
                    "message dialog descriptor and output button are required");
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_button = -1;
  if ((ctx->platform->service_capabilities() & WY_SERVICE_CAP_DIALOG_MESSAGE) == 0) {
    wenyi::SetError(ctx, WY_ERR_UNSUPPORTED, "platform adapter has no native message dialog route");
    return WY_ERR_UNSUPPORTED;
  }
  wenyi::PlatformMessageDialogDesc native;
  const wy_status status = wenyi::BuildMessageDialog(ctx, *desc, &native);
  if (status != WY_OK) {
    return status;
  }
  try {
    return ctx->platform->show_message_dialog(window->platform_window, native, out_button);
  } catch (...) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy the native message dialog");
    return WY_ERR_OUT_OF_MEMORY;
  }
}

}  // extern "C"
