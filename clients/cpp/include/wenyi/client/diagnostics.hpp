// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Optional thin C++17 wrapper over the separate 53-function diagnostics tier.
//
// Include this header explicitly from tools, tests, diagnostics helpers or
// debugging frontends. Business UI composition must not depend on it. The
// wrapper adds no semantics: every method forwards to one public diagnostics
// export and copies returned buffers into std::string vectors.

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "wenyi/client/app_runtime.hpp"
#include "wenyi/client/context.hpp"
#include "wenyi/client/status.hpp"
#include "wenyi/client/types.hpp"
#include "wenyi/client/window.hpp"
#include "wenyi/wenyi_diagnostics.h"

namespace wenyi::client {

namespace detail {

inline Result<std::string> TakeBuffer(wy_status status, wy_buffer* buffer, const char* operation) {
  if (status != WY_OK) {
    return Result<std::string>(Status(status), MakeError(status, operation));
  }
  if (buffer == nullptr) {
    return Result<std::string>(Status(WY_ERR_INVALID_STATE),
                               MakeError(WY_ERR_INVALID_STATE, operation));
  }
  uint32_t size = 0;
  const char* data = wy_buffer_data(buffer, &size);
  std::string result;
  if (data != nullptr && size != 0) {
    result.assign(data, size);
  }
  wy_buffer_release(buffer);
  return Result<std::string>(std::move(result));
}

inline int32_t WY_CALL WaitPredicateThunk(void* user) {
  auto* predicate = static_cast<std::function<bool()>*>(user);
  if (predicate == nullptr || !*predicate) {
    return 0;
  }
  try {
    return (*predicate)() ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

}  // namespace detail

class CapturedImage {
 public:
  CapturedImage() = default;
  CapturedImage(const CapturedImage&) = delete;
  CapturedImage& operator=(const CapturedImage&) = delete;

  CapturedImage(CapturedImage&& other) noexcept : image_(other.image_) { other.image_ = nullptr; }

  CapturedImage& operator=(CapturedImage&& other) noexcept {
    if (this != &other) {
      reset();
      image_ = other.image_;
      other.image_ = nullptr;
    }
    return *this;
  }

  ~CapturedImage() { reset(); }

  bool valid() const { return image_ != nullptr; }
  explicit operator bool() const { return valid(); }

  void reset() {
    if (image_ != nullptr) {
      wy_image_release(image_);
      image_ = nullptr;
    }
  }

  uint32_t width() const {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    (void)wy_image_data(image_, &width, &height, &stride);
    return width;
  }

  uint32_t height() const {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    (void)wy_image_data(image_, &width, &height, &stride);
    return height;
  }

  uint32_t stride() const {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    (void)wy_image_data(image_, &width, &height, &stride);
    return stride;
  }

  const uint8_t* data() const {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    return wy_image_data(image_, &width, &height, &stride);
  }

  Result<void> save_bmp(std::string_view path) const {
    if (image_ == nullptr) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const std::string copy(path);
    const wy_status status = wy_image_save_bmp(image_, copy.c_str());
    return status == WY_OK ? success() : failure(Status(status));
  }

  wy_image* native_handle() const { return image_; }

 private:
  friend class Diagnostics;
  explicit CapturedImage(wy_image* image) : image_(image) {}

  wy_image* image_ = nullptr;
};

class Diagnostics {
 public:
  static uint32_t schema_version() { return wy_diagnostics_schema_version(); }

  static Result<std::string> info_json() {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_diagnostics_info_json(&buffer);
    return detail::TakeBuffer(status, buffer, "wy_diagnostics_info_json");
  }

  static Result<std::string> dump_tree(Context& context) {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_dump_tree(context.native_handle(), &buffer);
    return detail::TakeBuffer(status, buffer, "wy_context_dump_tree");
  }

  static Result<std::string> dump_tree(Window& window) {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_window_dump_tree(window.native_handle(), &buffer);
    return detail::TakeBuffer(status, buffer, "wy_window_dump_tree");
  }

  static Result<std::string> dump_tree_ex(Context& context, const wy_tree_dump_desc& desc) {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_dump_tree_ex(context.native_handle(), &desc, &buffer);
    return detail::TakeBuffer(status, buffer, "wy_context_dump_tree_ex");
  }

  static Result<std::string> dump_tree_ex(Window& window, const wy_tree_dump_desc& desc) {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_window_dump_tree_ex(window.native_handle(), &desc, &buffer);
    return detail::TakeBuffer(status, buffer, "wy_window_dump_tree_ex");
  }

  static Result<std::string> dump_font_provider(Context& context) {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_dump_font_provider(context.native_handle(), &buffer);
    return detail::TakeBuffer(status, buffer, "wy_context_dump_font_provider");
  }

  static Result<std::string> dump_display_list(Context& context) {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_dump_display_list(context.native_handle(), &buffer);
    return detail::TakeBuffer(status, buffer, "wy_context_dump_display_list");
  }

  static Result<std::string> dump_display_list(Window& window) {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_window_dump_display_list(window.native_handle(), &buffer);
    return detail::TakeBuffer(status, buffer, "wy_window_dump_display_list");
  }

  static Result<std::string> dump_a11y(Context& context) {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_dump_a11y(context.native_handle(), &buffer);
    return detail::TakeBuffer(status, buffer, "wy_context_dump_a11y");
  }

  static Result<std::string> dump_a11y(Window& window) {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_window_dump_a11y(window.native_handle(), &buffer);
    return detail::TakeBuffer(status, buffer, "wy_window_dump_a11y");
  }

  static Result<std::string> dump_events(Context& context) {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_dump_events(context.native_handle(), &buffer);
    return detail::TakeBuffer(status, buffer, "wy_context_dump_events");
  }

  static Result<CapturedImage> capture(Context& context) {
    wy_image* image = nullptr;
    const wy_status status = wy_context_capture(context.native_handle(), &image);
    if (status != WY_OK || image == nullptr) {
      return Result<CapturedImage>(Status(status), detail::MakeError(status, "wy_context_capture"));
    }
    return Result<CapturedImage>(CapturedImage(image));
  }

  static Result<CapturedImage> capture(Window& window) {
    wy_image* image = nullptr;
    const wy_status status = wy_window_capture(window.native_handle(), &image);
    if (status != WY_OK || image == nullptr) {
      return Result<CapturedImage>(Status(status), detail::MakeError(status, "wy_window_capture"));
    }
    return Result<CapturedImage>(CapturedImage(image));
  }

  static Result<void> capture_bmp(Context& context, std::string_view path) {
    const std::string copy(path);
    const wy_status status = wy_context_capture_bmp(context.native_handle(), copy.c_str());
    return status == WY_OK ? success() : failure(Status(status));
  }

  static Result<void> capture_bmp(Window& window, std::string_view path) {
    const std::string copy(path);
    const wy_status status = wy_window_capture_bmp(window.native_handle(), copy.c_str());
    return status == WY_OK ? success() : failure(Status(status));
  }

  static Result<void> replay_events(Context& context, std::string_view path) {
    const std::string copy(path);
    const wy_status status = wy_context_replay_events(context.native_handle(), copy.c_str());
    return status == WY_OK ? success() : failure(Status(status));
  }

  static Result<void> inject_pointer(Context& context, int32_t event_type, float x, float y,
                                     uint32_t button = 0) {
    const wy_status status =
        wy_context_inject_pointer(context.native_handle(), event_type, x, y, button);
    return status == WY_OK ? success() : failure(Status(status));
  }

  static Result<void> inject_pointer_ex(Context& context, int32_t event_type, float x, float y,
                                        uint32_t button, int32_t pointer_type, int32_t pointer_id,
                                        float pressure = 0.0f) {
    const wy_status status = wy_context_inject_pointer_ex(
        context.native_handle(), event_type, x, y, button, pointer_type, pointer_id, pressure);
    return status == WY_OK ? success() : failure(Status(status));
  }

  static Result<void> inject_key(Context& context, int32_t event_type, int32_t key,
                                 uint32_t modifiers = 0) {
    const wy_status status =
        wy_context_inject_key(context.native_handle(), event_type, key, modifiers);
    return status == WY_OK ? success() : failure(Status(status));
  }

  static Result<void> inject_text(Context& context, std::string_view text) {
    const wy_status status = wy_context_inject_text(context.native_handle(), text.data(),
                                                    static_cast<uint32_t>(text.size()));
    return status == WY_OK ? success() : failure(Status(status));
  }

  static Result<void> inject_text_editing(Context& context, std::string_view text,
                                          int32_t selection_start, int32_t selection_end,
                                          int32_t composition_start, int32_t composition_end) {
    const wy_status status = wy_context_inject_text_editing(
        context.native_handle(), text.data(), static_cast<uint32_t>(text.size()), selection_start,
        selection_end, composition_start, composition_end);
    return status == WY_OK ? success() : failure(Status(status));
  }

  static Result<void> inject_text_candidates(Context& context,
                                             const std::vector<std::string>& candidates,
                                             int32_t selected_candidate) {
    std::vector<const char*> pointers;
    pointers.reserve(candidates.size());
    for (const std::string& candidate : candidates) {
      pointers.push_back(candidate.c_str());
    }
    const wy_status status = wy_context_inject_text_candidates(
        context.native_handle(), pointers.empty() ? nullptr : pointers.data(),
        static_cast<uint32_t>(pointers.size()), selected_candidate);
    return status == WY_OK ? success() : failure(Status(status));
  }

  static Result<void> inject_file_drop(Context& context, const std::vector<std::string>& paths,
                                       std::string_view text, float x, float y) {
    std::vector<const char*> pointers;
    pointers.reserve(paths.size());
    for (const std::string& path : paths) {
      pointers.push_back(path.c_str());
    }
    const wy_status status = wy_context_inject_file_drop(
        context.native_handle(), pointers.empty() ? nullptr : pointers.data(),
        static_cast<uint32_t>(pointers.size()), text.data(), static_cast<uint32_t>(text.size()), x,
        y);
    return status == WY_OK ? success() : failure(Status(status));
  }

  static Result<void> inject_wheel(Context& context, float x, float y, float dx, float dy,
                                   uint32_t modifiers = 0) {
    const wy_status status =
        wy_context_inject_wheel(context.native_handle(), x, y, dx, dy, modifiers);
    return status == WY_OK ? success() : failure(Status(status));
  }

  static void clear_events(Context& context) { wy_context_clear_events(context.native_handle()); }

  static void set_debug_flags(Context& context, uint32_t flags) {
    wy_context_set_debug_flags(context.native_handle(), flags);
  }

  static uint32_t get_debug_flags(Context& context) {
    return wy_context_get_debug_flags(context.native_handle());
  }

  static Result<std::string> context_snapshot_json(Context& context, uint32_t category,
                                                   uint32_t flags = 0) {
    wy_buffer* buffer = nullptr;
    const wy_status status =
        wy_context_snapshot_json(context.native_handle(), category, flags, &buffer);
    return detail::TakeBuffer(status, buffer, "wy_context_snapshot_json");
  }

  static Result<std::string> context_hit_test_json(Context& context, float x, float y) {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_hit_test_json(context.native_handle(), x, y, &buffer);
    return detail::TakeBuffer(status, buffer, "wy_context_hit_test_json");
  }

  static Result<std::string> app_snapshot_json(App& app, uint32_t category) {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_app_snapshot_json(app.native_handle(), category, &buffer);
    return detail::TakeBuffer(status, buffer, "wy_app_snapshot_json");
  }

  static Result<std::string> app_snapshot_json_ex(App& app, uint32_t category, uint32_t flags) {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_app_snapshot_json_ex(app.native_handle(), category, flags, &buffer);
    return detail::TakeBuffer(status, buffer, "wy_app_snapshot_json_ex");
  }

  static Result<std::string> context_automation_query_json(Context& context,
                                                           std::string_view automation_id,
                                                           std::string_view role,
                                                           std::string_view name,
                                                           uint32_t limit = 0) {
    const std::string id_copy(automation_id);
    const std::string role_copy(role);
    const std::string name_copy(name);
    wy_automation_query_desc desc{};
    desc.struct_size = WY_AUTOMATION_QUERY_DESC_MIN_SIZE;
    desc.automation_id = automation_id.empty() ? nullptr : id_copy.c_str();
    desc.role = role.empty() ? nullptr : role_copy.c_str();
    desc.name = name.empty() ? nullptr : name_copy.c_str();
    desc.limit = limit;
    wy_buffer* buffer = nullptr;
    const wy_status status =
        wy_context_automation_query_json(context.native_handle(), &desc, &buffer);
    return detail::TakeBuffer(status, buffer, "wy_context_automation_query_json");
  }

  static Result<std::string> context_automation_invoke_json(Context& context,
                                                            std::string_view automation_id,
                                                            uint32_t action,
                                                            const Value* value = nullptr) {
    const std::string id_copy(automation_id);
    wy_buffer* buffer = nullptr;
    const wy_status status =
        wy_context_automation_invoke_json(context.native_handle(), id_copy.c_str(), action,
                                          value == nullptr ? nullptr : &value->raw(), &buffer);
    return detail::TakeBuffer(status, buffer, "wy_context_automation_invoke_json");
  }

  static Result<void> context_wait_for(Context& context, uint32_t condition, uint32_t timeout_ms) {
    const wy_status status = wy_context_wait_for(context.native_handle(), condition, timeout_ms);
    return status == WY_OK ? success() : failure(Status(status));
  }

  static Result<void> app_wait_for(App& app, uint32_t condition, std::function<bool()> predicate,
                                   uint32_t timeout_ms) {
    std::function<bool()> holder = std::move(predicate);
    wy_diag_wait_predicate callback = nullptr;
    void* user = nullptr;
    if (holder) {
      callback = &detail::WaitPredicateThunk;
      user = &holder;
    }
    const wy_status status =
        wy_app_wait_for(app.native_handle(), condition, callback, user, timeout_ms);
    return status == WY_OK ? success() : failure(Status(status));
  }

  static Result<std::string> context_debug_command_json(Context& context,
                                                        std::string_view command) {
    const std::string copy(command);
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_debug_command_json(
        context.native_handle(), copy.c_str(), static_cast<uint32_t>(copy.size()), &buffer);
    return detail::TakeBuffer(status, buffer, "wy_context_debug_command_json");
  }

  static Result<std::string> app_debug_command_json(App& app, std::string_view command) {
    const std::string copy(command);
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_app_debug_command_json(app.native_handle(), copy.c_str(),
                                                       static_cast<uint32_t>(copy.size()), &buffer);
    return detail::TakeBuffer(status, buffer, "wy_app_debug_command_json");
  }

  static Result<std::string> context_replay_jsonl(Context& context, std::string_view jsonl,
                                                  uint32_t flags = 0) {
    const std::string copy(jsonl);
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_replay_jsonl(
        context.native_handle(), copy.c_str(), static_cast<uint32_t>(copy.size()), flags, &buffer);
    return detail::TakeBuffer(status, buffer, "wy_context_replay_jsonl");
  }

  static Result<std::string> diagnostics_diff_json(
      std::string_view before, std::string_view after,
      const std::vector<std::string>& ignore_paths = std::vector<std::string>()) {
    const std::string before_copy(before);
    const std::string after_copy(after);
    std::vector<const char*> ignore_pointers;
    ignore_pointers.reserve(ignore_paths.size());
    for (const std::string& path : ignore_paths) {
      ignore_pointers.push_back(path.c_str());
    }
    wy_diff_desc desc{};
    desc.struct_size = WY_DIFF_DESC_MIN_SIZE;
    desc.before_json = before_copy.c_str();
    desc.after_json = after_copy.c_str();
    desc.ignore_paths = ignore_pointers.empty() ? nullptr : ignore_pointers.data();
    desc.ignore_count = static_cast<uint32_t>(ignore_pointers.size());
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_diagnostics_diff_json(&desc, &buffer);
    return detail::TakeBuffer(status, buffer, "wy_diagnostics_diff_json");
  }

  static Result<std::string> image_diff_json(CapturedImage& before, CapturedImage& after,
                                             uint32_t tolerance = 0) {
    if (!before.valid() || !after.valid()) {
      return Result<std::string>(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_buffer* buffer = nullptr;
    const wy_status status =
        wy_image_diff_json(before.native_handle(), after.native_handle(), tolerance, &buffer);
    return detail::TakeBuffer(status, buffer, "wy_image_diff_json");
  }

  static Result<std::string> diagnostics_bmp_diff_json(std::string_view before_path,
                                                       std::string_view after_path,
                                                       uint32_t tolerance = 0) {
    const std::string before_copy(before_path);
    const std::string after_copy(after_path);
    wy_buffer* buffer = nullptr;
    const wy_status status =
        wy_diagnostics_bmp_diff_json(before_copy.c_str(), after_copy.c_str(), tolerance, &buffer);
    return detail::TakeBuffer(status, buffer, "wy_diagnostics_bmp_diff_json");
  }

  static Result<std::string> stack_json(uint32_t max_frames = 64) {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_diagnostics_stack_json(max_frames, &buffer);
    return detail::TakeBuffer(status, buffer, "wy_diagnostics_stack_json");
  }

  static Result<std::string> error_context_json(Context& context, App* app = nullptr) {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_diagnostics_error_context_json(
        context.native_handle(), app == nullptr ? nullptr : app->native_handle(), &buffer);
    return detail::TakeBuffer(status, buffer, "wy_diagnostics_error_context_json");
  }

  static Result<std::string> bundle_write(Context& context, App* app, std::string_view directory,
                                          uint32_t flags = 0) {
    const std::string copy(directory);
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_diagnostics_bundle_write(
        context.native_handle(), app == nullptr ? nullptr : app->native_handle(), copy.c_str(),
        flags, &buffer);
    return detail::TakeBuffer(status, buffer, "wy_diagnostics_bundle_write");
  }

  static Result<void> set_redaction_mode(Context& context, uint32_t mode) {
    const wy_status status = wy_diagnostics_set_redaction_mode(context.native_handle(), mode);
    return status == WY_OK ? success() : failure(Status(status));
  }

  static Result<uint32_t> get_redaction_mode(Context& context) {
    uint32_t mode = 0;
    const wy_status status = wy_diagnostics_get_redaction_mode(context.native_handle(), &mode);
    if (status != WY_OK) {
      return Result<uint32_t>(Status(status));
    }
    return Result<uint32_t>(mode);
  }

  static Result<void> set_value_sensitivity(App& app, uint32_t target, uint64_t id, uint64_t key,
                                            bool secret) {
    const wy_status status = wy_diagnostics_set_value_sensitivity(app.native_handle(), target, id,
                                                                  key, secret ? 1u : 0u);
    return status == WY_OK ? success() : failure(Status(status));
  }

  static Result<void> install_crash_handler(std::string_view directory, uint32_t flags = 0) {
    const std::string copy(directory);
    const wy_status status = wy_diagnostics_install_crash_handler(copy.c_str(), flags);
    return status == WY_OK ? success() : failure(Status(status));
  }

  static Result<void> uninstall_crash_handler() {
    const wy_status status = wy_diagnostics_uninstall_crash_handler();
    return status == WY_OK ? success() : failure(Status(status));
  }

  static Result<std::string> crash_context_json(int32_t code, uint32_t thread_id, uint64_t address,
                                                uint32_t max_frames) {
    wy_diag_crash_info info{};
    info.struct_size = WY_DIAG_CRASH_INFO_MIN_SIZE;
    info.code = code;
    info.thread_id = thread_id;
    info.address = address;
    info.max_frames = max_frames;
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_diagnostics_crash_context_json(&info, &buffer);
    return detail::TakeBuffer(status, buffer, "wy_diagnostics_crash_context_json");
  }
};

}  // namespace wenyi::client
