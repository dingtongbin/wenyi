// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// RAII context, owner-thread dispatcher and ABI identity helpers.
//
// This is a thin wrapper over wenyi.h. It does not create a second event loop:
// posted tasks run only when the owner calls pump_posted() (the framework's
// window loop does this once per frame). A cross-thread post also wakes the
// context's idle native wait so the owner drains the task on its next loop
// turn instead of waiting for the client loop's idle deadline; it still never
// runs on the posting thread.

#include <chrono>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include "wenyi/client/status.hpp"
#include "wenyi/client/types.hpp"
#include "wenyi/wenyi.h"

namespace wenyi::client {

struct Config {
  int width = 1200;
  int height = 800;
  bool headless = false;
  /* AUTO prefers GPU with software fallback for windowed contexts and stays on
   * deterministic software for headless contexts. */
  wy_renderer renderer = WY_RENDERER_AUTO;
  int32_t present_mode = WY_PRESENT_MODE_DEFAULT;
  bool allow_software_fallback = true;
  float content_scale = 0.0f;
  uint32_t max_fps = 0;
  uint32_t raster_threads = 0;
  uint8_t max_frames_in_flight = 0;
  std::string gpu_driver;
  std::string font_dir;
  std::string platform_id;
  std::string backend_id;
  int32_t output_color_space = WY_OUTPUT_COLOR_SPACE_AUTO;
};

struct AbiInfo {
  uint32_t major = 0;
  uint32_t minor = 0;
  uint32_t revision = 0;
  uint32_t feature_level = 0;
  uint64_t capabilities[4] = {};
  std::string build_id;
  std::string lock_hash;
};

inline Result<AbiInfo> abi_info() {
  wy_abi_identity identity{};
  identity.struct_size = WY_ABI_IDENTITY_MIN_SIZE;
  const wy_status status = wy_abi_query(&identity);
  if (status != WY_OK) {
    return Result<AbiInfo>(Status(status));
  }
  AbiInfo info;
  info.major = identity.abi_major;
  info.minor = identity.abi_minor;
  info.revision = identity.abi_revision;
  info.feature_level = identity.feature_level;
  for (uint32_t index = 0; index < 4; ++index) {
    info.capabilities[index] = identity.capabilities.words[index];
  }
  info.build_id = to_string(identity.build_id);
  info.lock_hash = to_string(identity.lock_hash);
  return Result<AbiInfo>(std::move(info));
}

inline bool abi_supports(uint64_t feature_bit) { return wy_abi_supports(feature_bit) != 0; }

class Context {
 public:
  Context() = default;

  static Result<Context> create(const Config& config) {
    wy_config raw{};
    wy_config_init(&raw);
    raw.width = config.width;
    raw.height = config.height;
    raw.headless = config.headless ? 1 : 0;
    raw.renderer = config.renderer;
    raw.present_mode = config.present_mode;
    raw.allow_software_fallback = config.allow_software_fallback ? 1 : 0;
    raw.content_scale = config.content_scale;
    raw.max_fps = config.max_fps;
    raw.raster_threads = config.raster_threads;
    raw.max_frames_in_flight = config.max_frames_in_flight;
    raw.output_color_space = config.output_color_space;
    raw.gpu_driver = config.gpu_driver.empty() ? nullptr : config.gpu_driver.c_str();
    raw.font_dir = config.font_dir.empty() ? nullptr : config.font_dir.c_str();
    raw.platform_id = config.platform_id.empty() ? nullptr : config.platform_id.c_str();
    raw.backend_id = config.backend_id.empty() ? nullptr : config.backend_id.c_str();

    wy_context* context = nullptr;
    const wy_status status = wy_context_create_ex(&raw, &context);
    if (status != WY_OK || context == nullptr) {
      Error error;
      error.status = Status(status);
      error.status_text = status_name(status);
      error.domain = WY_DOMAIN_STATE;
      error.operation = "wy_context_create_ex";
      error.message = "failed to create wenyi context";
      return Result<Context>(Status(status), std::move(error));
    }
    Context result;
    result.context_ = context;
    result.owns_context_ = true;
    result.owner_thread_ = std::this_thread::get_id();
    result.post_queue_ = std::make_unique<PostQueue>();
    return Result<Context>(std::move(result));
  }

  // Borrows a context owned by a window. The returned object never destroys it.
  static Context borrow(wy_context* context) {
    Context result;
    result.context_ = context;
    result.owns_context_ = false;
    result.owner_thread_ = std::this_thread::get_id();
    result.post_queue_ = std::make_unique<PostQueue>();
    return result;
  }

  Context(const Context&) = delete;
  Context& operator=(const Context&) = delete;
  Context(Context&& other) noexcept
      : context_(other.context_),
        owns_context_(other.owns_context_),
        owner_thread_(other.owner_thread_),
        post_queue_(std::move(other.post_queue_)),
        post_error_(std::move(other.post_error_)) {
    other.context_ = nullptr;
    other.owns_context_ = false;
  }
  Context& operator=(Context&& other) noexcept {
    if (this != &other) {
      destroy();
      context_ = other.context_;
      owns_context_ = other.owns_context_;
      owner_thread_ = other.owner_thread_;
      post_queue_ = std::move(other.post_queue_);
      post_error_ = std::move(other.post_error_);
      other.context_ = nullptr;
      other.owns_context_ = false;
    }
    return *this;
  }

  ~Context() { destroy(); }

  bool valid() const { return context_ != nullptr; }
  explicit operator bool() const { return valid(); }
  wy_context* native_handle() const { return context_; }

  bool is_owner_thread() const {
    if (context_ == nullptr) {
      return false;
    }
    return wy_context_is_owner_thread(context_) != 0;
  }

  std::thread::id owner_thread_id() const { return owner_thread_; }

  // Queues a task. Safe from any thread; it runs only on the owner thread via
  // pump_posted(). Returns false for a moved-from/invalid context or an empty
  // task.
  bool post(std::function<void()> task) {
    if (context_ == nullptr || !post_queue_ || !task) {
      return false;
    }
    {
      std::lock_guard<std::mutex> lock(post_queue_->mutex);
      post_queue_->tasks.push_back(std::move(task));
    }
    if (std::this_thread::get_id() != owner_thread_) {
      // The public request-frame call is owner-thread confined for state
      // mutation; from a foreign thread core treats it as a wake-only hint for
      // the context idle wait. This keeps the header-only client wakeable
      // without adding a public ABI export or forcing an extra committed frame.
      // Owner-thread posts are re-sampled by the framework loop after callbacks
      // and before it enters the idle wait.
      wy_context_request_frame(context_);
    }
    return true;
  }

  // Runs immediately on the owner thread, otherwise queues.
  bool post_now(std::function<void()> task) {
    if (!is_owner_thread()) {
      return post(std::move(task));
    }
    if (!task) {
      return false;
    }
    run_task(task);
    return true;
  }

  // True when post() has queued work not yet drained by pump_posted(). Safe
  // from any thread; the framework loop uses it to avoid sleeping on an idle
  // wait while immediate owner-thread work is already queued.
  bool has_pending_posts() const {
    if (!post_queue_) {
      return false;
    }
    std::lock_guard<std::mutex> lock(post_queue_->mutex);
    return !post_queue_->tasks.empty();
  }

  // Runs queued tasks on the owner thread. Returns the number of completed
  // tasks; never safe to call from another thread.
  uint32_t pump_posted() {
    if (context_ == nullptr || !post_queue_ || !is_owner_thread()) {
      return 0;
    }
    std::deque<std::function<void()>> pending;
    {
      std::lock_guard<std::mutex> lock(post_queue_->mutex);
      pending.swap(post_queue_->tasks);
    }
    uint32_t count = 0;
    for (auto& task : pending) {
      if (task) {
        run_task(task);
        ++count;
      }
    }
    return count;
  }

  const std::string& post_error() const { return post_error_; }

  Error error() const {
    Error result;
    result.status = Status(WY_OK);
    if (context_ == nullptr) {
      result.status = Status(WY_ERR_INVALID_HANDLE);
      result.status_text = status_name(result.status);
      result.operation = "context.error";
      result.message = "context is not valid";
      return result;
    }
    wy_error raw{};
    raw.struct_size = WY_ERROR_MIN_SIZE;
    if (wy_context_get_error(context_, &raw) != WY_OK) {
      result.status = Status(WY_ERR_INVALID_STATE);
      result.status_text = status_name(result.status);
      result.operation = "wy_context_get_error";
      result.message = "failed to read the structured error";
      return result;
    }
    result.status = Status(raw.status);
    result.status_text = status_name(raw.status);
    result.domain = raw.domain;
    result.code = raw.code;
    result.severity = raw.severity;
    result.detail = raw.detail;
    result.message = to_string(raw.message);
    result.operation = to_string(raw.operation);
    return result;
  }

  Result<void> clear_error() {
    if (context_ == nullptr) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status = wy_context_clear_error(context_);
    return status == WY_OK ? success() : Result<void>(Status(status));
  }

  void request_quit() {
    if (context_ != nullptr) {
      wy_context_request_quit(context_);
    }
  }

  bool should_quit() const { return context_ != nullptr && wy_context_should_quit(context_) != 0; }

  void request_frame() {
    if (context_ != nullptr) {
      wy_context_request_frame(context_);
    }
  }

  // Scene root as a component handle. The scene root is a valid generic
  // Component in the current core, so style/focus can use the component API.
  wy_component root_handle() const { return context_ == nullptr ? 0 : wy_context_root(context_); }

  Result<wy_scale_info> scale_info() const {
    if (context_ == nullptr) {
      return Result<wy_scale_info>(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_scale_info info{};
    info.struct_size = static_cast<uint32_t>(sizeof(info));
    const wy_status status = wy_context_get_scale_info(context_, &info);
    if (status != WY_OK) {
      return Result<wy_scale_info>(Status(status), error());
    }
    return Result<wy_scale_info>(info);
  }

  Result<std::string> clipboard_read_text() const {
    if (context_ == nullptr) {
      return Result<std::string>(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_clipboard_read_text(context_, &buffer);
    if (status != WY_OK || buffer == nullptr) {
      return Result<std::string>(Status(status), error());
    }
    uint32_t size = 0;
    const char* data = wy_buffer_data(buffer, &size);
    std::string result = data == nullptr ? std::string() : std::string(data, size);
    wy_buffer_release(buffer);
    return Result<std::string>(std::move(result));
  }

  Result<void> clipboard_write_text(std::string_view text) const {
    if (context_ == nullptr) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status =
        wy_context_clipboard_write_text(context_, text.data(), static_cast<uint32_t>(text.size()));
    return status == WY_OK ? success() : Result<void>(Status(status), error());
  }

  Result<void> set_ime_area(wy_rect area, float caret_x) const {
    if (context_ == nullptr) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status = wy_context_set_ime_area(context_, area, caret_x);
    return status == WY_OK ? success() : Result<void>(Status(status), error());
  }

  Result<wy_text_caret> text_caret_at(std::string_view text, const wy_text_style& style,
                                      float max_width, int32_t wrap, int32_t byte_offset) const {
    if (context_ == nullptr) {
      return Result<wy_text_caret>(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_text_caret caret{};
    caret.struct_size = static_cast<uint32_t>(sizeof(caret));
    const wy_status status =
        wy_text_caret_at(context_, text.data(), static_cast<uint32_t>(text.size()), &style,
                         max_width, wrap, byte_offset, &caret);
    if (status != WY_OK) {
      return Result<wy_text_caret>(Status(status), error());
    }
    return Result<wy_text_caret>(caret);
  }

  Result<int32_t> text_offset_at(std::string_view text, const wy_text_style& style, float max_width,
                                 int32_t wrap, float x, float y) const {
    if (context_ == nullptr) {
      return Result<int32_t>(Status(WY_ERR_INVALID_HANDLE));
    }
    int32_t offset = 0;
    const wy_status status =
        wy_text_offset_at(context_, text.data(), static_cast<uint32_t>(text.size()), &style,
                          max_width, wrap, x, y, &offset);
    if (status != WY_OK) {
      return Result<int32_t>(Status(status), error());
    }
    return Result<int32_t>(offset);
  }

  Result<wy_text_metrics> text_measure(std::string_view text, const wy_text_style& style,
                                       float max_width, int32_t wrap) const {
    if (context_ == nullptr) {
      return Result<wy_text_metrics>(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_text_metrics metrics{};
    metrics.struct_size = static_cast<uint32_t>(sizeof(metrics));
    const wy_status status =
        wy_text_measure(context_, text.data(), static_cast<uint32_t>(text.size()), &style,
                        max_width, wrap, &metrics);
    if (status != WY_OK) {
      return Result<wy_text_metrics>(Status(status), error());
    }
    return Result<wy_text_metrics>(metrics);
  }

 private:
  struct PostQueue {
    std::mutex mutex;
    std::deque<std::function<void()>> tasks;
  };

  void destroy() {
    if (context_ != nullptr && owns_context_) {
      wy_context_destroy(context_);
    }
    context_ = nullptr;
  }

  void run_task(std::function<void()>& task) {
    try {
      task();
    } catch (const std::exception& exception) {
      post_error_ = exception.what();
    } catch (...) {
      post_error_ = "posted task threw an unknown exception";
    }
  }

  wy_context* context_ = nullptr;
  bool owns_context_ = false;
  std::thread::id owner_thread_{};
  std::unique_ptr<PostQueue> post_queue_;
  std::string post_error_;
};

}  // namespace wenyi::client
