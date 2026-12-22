// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// RAII window and lifecycle event loop over the public window C ABI.

#include <cstdint>
#include <functional>
#include <string>
#include <utility>

#include "wenyi/client/component.hpp"
#include "wenyi/client/context.hpp"
#include "wenyi/client/status.hpp"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_diagnostics.h"

namespace wenyi::client {

struct WindowOptions {
  std::string title = "wenyi";
  int width = 0;
  int height = 0;
  bool resizable = true;
  bool high_dpi = true;
  bool hidden = false;
  bool fullscreen = false;
  bool centered = false;
  bool fit_to_work_area = false;
  bool maximized = false;
  bool custom_chrome = false;
  int32_t present_mode = WY_PRESENT_MODE_DEFAULT;
};

struct WindowEvent {
  int32_t type = WY_WINDOW_EVENT_NONE;
  int32_t width = 0;
  int32_t height = 0;
  float scale = 1.0f;
  double timestamp = 0.0;

  bool none() const { return type == WY_WINDOW_EVENT_NONE; }
  bool quit() const {
    return type == WY_WINDOW_EVENT_QUIT || type == WY_WINDOW_EVENT_CLOSE_REQUESTED;
  }
  bool resized() const {
    return type == WY_WINDOW_EVENT_RESIZED || type == WY_WINDOW_EVENT_DPI_CHANGED;
  }
};

class Window {
 public:
  Window() = default;

  static Result<Window> create(Context& context, const WindowOptions& options) {
    wy_window_desc desc{};
    wy_window_desc_init(&desc, sizeof(desc));
    desc.title = options.title.empty() ? nullptr : options.title.c_str();
    desc.width = options.width;
    desc.height = options.height;
    desc.resizable = options.resizable ? 1 : 0;
    desc.high_dpi = options.high_dpi ? 1 : 0;
    desc.hidden = options.hidden ? 1 : 0;
    desc.fullscreen = options.fullscreen ? 1 : 0;
    desc.centered = options.centered ? 1 : 0;
    desc.fit_to_work_area = options.fit_to_work_area ? 1 : 0;
    desc.maximized = options.maximized ? 1 : 0;
    desc.custom_chrome = options.custom_chrome ? 1 : 0;
    desc.present_mode = options.present_mode;

    wy_window* native = nullptr;
    const wy_status status = wy_window_create(context.native_handle(), &desc, &native);
    if (status != WY_OK || native == nullptr) {
      return Result<Window>(Status(status), context.error());
    }

    Window window;
    window.native_ = native;
    window.context_ = Context::borrow(wy_window_context(native));
    return Result<Window>(std::move(window));
  }

  Window(const Window&) = delete;
  Window& operator=(const Window&) = delete;

  Window(Window&& other) noexcept : native_(other.native_), context_(std::move(other.context_)) {
    other.native_ = nullptr;
  }

  Window& operator=(Window&& other) noexcept {
    if (this != &other) {
      destroy();
      native_ = other.native_;
      context_ = std::move(other.context_);
      other.native_ = nullptr;
    }
    return *this;
  }

  ~Window() { destroy(); }

  bool valid() const { return native_ != nullptr; }
  explicit operator bool() const { return valid(); }
  wy_window* native_handle() const { return native_; }
  Context& context() { return context_; }
  const Context& context() const { return context_; }

  Result<void> show(bool visible = true) {
    if (native_ == nullptr) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status = wy_window_show(native_, visible ? 1 : 0);
    return status == WY_OK ? success() : Result<void>(Status(status), context_.error());
  }

  Result<void> set_title(std::string_view title) {
    if (native_ == nullptr) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const std::string copy(title);
    const wy_status status = wy_window_set_title(native_, copy.c_str());
    return status == WY_OK ? success() : Result<void>(Status(status), context_.error());
  }

  Result<void> resize(int32_t width, int32_t height) {
    if (native_ == nullptr) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status = wy_window_resize(native_, width, height);
    return status == WY_OK ? success() : Result<void>(Status(status), context_.error());
  }

  Result<void> request_close() {
    if (native_ == nullptr) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status = wy_window_request_close(native_);
    return status == WY_OK ? success() : Result<void>(Status(status), context_.error());
  }

  Result<wy_window_metrics> metrics() const {
    if (native_ == nullptr) {
      return Result<wy_window_metrics>(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_window_metrics value{};
    value.struct_size = static_cast<uint32_t>(sizeof(value));
    const wy_status status = wy_window_get_metrics(native_, &value, sizeof(value));
    if (status != WY_OK) {
      return Result<wy_window_metrics>(Status(status), context_.error());
    }
    return Result<wy_window_metrics>(value);
  }

  bool poll(WindowEvent& out) {
    if (native_ == nullptr) {
      return false;
    }
    wy_window_event event{};
    wy_window_event_init(&event);
    const wy_status status = wy_window_poll_event(native_, &event);
    if (status != WY_OK || event.type == WY_WINDOW_EVENT_NONE) {
      return false;
    }
    out.type = event.type;
    out.width = event.width;
    out.height = event.height;
    out.scale = event.scale;
    out.timestamp = event.timestamp;
    return true;
  }

  // Drains lifecycle events. Return true from the callback to stop early.
  Result<void> pump_events(const std::function<bool(const WindowEvent&)>& callback) {
    if (native_ == nullptr) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    PumpState state{&callback};
    const wy_status status = wy_window_pump_events(native_, &Window::PumpThunk, &state);
    return status == WY_OK ? success() : Result<void>(Status(status), context_.error());
  }

  wy_frame_id commit(uint32_t flags = WY_COMMIT_NONE) {
    return native_ == nullptr ? 0 : wy_window_commit(native_, flags);
  }

  wy_frame_id frame(double dt = 0.0) {
    return native_ == nullptr || wy_window_frame(native_, dt) != WY_OK
               ? 0
               : wy_window_commit(native_, WY_COMMIT_NONE);
  }

  bool needs_frame() const { return native_ != nullptr && wy_window_needs_frame(native_) != 0; }

  void request_frame() {
    if (native_ != nullptr) {
      wy_window_request_frame(native_);
    }
  }

  Result<void> present() {
    if (native_ == nullptr) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const wy_status status = wy_window_present(native_);
    return status == WY_OK ? success() : Result<void>(Status(status), context_.error());
  }

  Result<void> capture_bmp(std::string_view path) {
    if (native_ == nullptr) {
      return failure(Status(WY_ERR_INVALID_HANDLE));
    }
    const std::string copy(path);
    const wy_status status = wy_window_capture_bmp(native_, copy.c_str());
    return status == WY_OK ? success() : Result<void>(Status(status), context_.error());
  }

  Result<std::string> dump_tree() {
    if (native_ == nullptr) {
      return Result<std::string>(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_window_dump_tree(native_, &buffer);
    if (status != WY_OK || buffer == nullptr) {
      return Result<std::string>(Status(status), context_.error());
    }
    uint32_t size = 0;
    const char* data = wy_buffer_data(buffer, &size);
    std::string result = data == nullptr ? std::string() : std::string(data, size);
    wy_buffer_release(buffer);
    return Result<std::string>(std::move(result));
  }

  Result<std::string> dump_tree_ex(const wy_tree_dump_desc& desc) {
    if (native_ == nullptr) {
      return Result<std::string>(Status(WY_ERR_INVALID_HANDLE));
    }
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_window_dump_tree_ex(native_, &desc, &buffer);
    if (status != WY_OK || buffer == nullptr) {
      return Result<std::string>(Status(status), context_.error());
    }
    uint32_t size = 0;
    const char* data = wy_buffer_data(buffer, &size);
    std::string result = data == nullptr ? std::string() : std::string(data, size);
    wy_buffer_release(buffer);
    return Result<std::string>(std::move(result));
  }

  Component root() {
    return native_ == nullptr ? Component{} : Component::view(context_, wy_window_root(native_));
  }

 private:
  struct PumpState {
    const std::function<bool(const WindowEvent&)>* callback = nullptr;
  };

  static int PumpThunk(void* user, const wy_window_event* event) {
    auto* state = static_cast<PumpState*>(user);
    if (state == nullptr || state->callback == nullptr || event == nullptr) {
      return 1;
    }
    WindowEvent value;
    value.type = event->type;
    value.width = event->width;
    value.height = event->height;
    value.scale = event->scale;
    value.timestamp = event->timestamp;
    try {
      return (*state->callback)(value) ? 1 : 0;
    } catch (...) {
      return 1;
    }
  }

  void destroy() {
    if (native_ != nullptr) {
      wy_window_destroy(native_);
      native_ = nullptr;
    }
  }

  wy_window* native_ = nullptr;
  Context context_;
};

}  // namespace wenyi::client
