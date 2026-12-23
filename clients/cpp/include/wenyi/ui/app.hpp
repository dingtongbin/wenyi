// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// App/Window composition and the client-owned frame loop.
//
// A normal window drives the native window scene. In headless mode the same
// Window API borrows the application context root, so tests and CI captures use
// exactly the same component tree without a native window.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "wenyi/client/client.hpp"
#include "wenyi/ui/element.hpp"
#include "wenyi/ui/ui_context.hpp"
#include "wenyi/ui/visual.hpp"
#include "wenyi/wenyi_diagnostics.h"

namespace wenyi::ui {

struct ApplicationOptions {
  int width = 1180;
  int height = 820;
  bool headless = false;
  float content_scale = 0.0f;
  /* AUTO prefers GPU with software fallback for windowed contexts and stays on
   * deterministic software for headless contexts. */
  wy_renderer renderer = WY_RENDERER_AUTO;
  uint32_t max_fps = 0;
  std::string gpu_driver;
  std::string platform_id;
  std::string backend_id;
  std::string font_dir;
};

struct WindowOptions {
  client::WindowOptions native;
  bool show = true;
  bool focus_root = true;
};

class Window;

class Application {
 public:
  Application() = default;

  static client::Result<Application> create(const ApplicationOptions& options) {
    client::Config config;
    config.width = options.width;
    config.height = options.height;
    config.headless = options.headless;
    config.content_scale = options.content_scale;
    config.renderer = options.renderer;
    config.max_fps = options.max_fps;
    config.gpu_driver = options.gpu_driver;
    config.platform_id = options.platform_id;
    config.backend_id = options.backend_id;
    config.font_dir = options.font_dir;
    client::Result<client::Context> context = client::Context::create(config);
    if (!context.ok()) {
      return client::Result<Application>(context.status(), context.error());
    }
    Application application;
    application.context_ = std::make_unique<client::Context>(std::move(context).value());
    client::Result<client::App> runtime = client::App::create(*application.context_);
    if (!runtime.ok()) {
      return client::Result<Application>(runtime.status(), runtime.error());
    }
    application.runtime_ = std::move(runtime).value();
    application.headless_ = options.headless;
    application.width_ = options.width;
    application.height_ = options.height;
    return client::Result<Application>(std::move(application));
  }

  Application(const Application&) = delete;
  Application& operator=(const Application&) = delete;
  Application(Application&& other) noexcept
      : context_(std::move(other.context_)),
        runtime_(std::move(other.runtime_)),
        headless_(other.headless_),
        width_(other.width_),
        height_(other.height_) {
    other.headless_ = false;
    other.width_ = 0;
    other.height_ = 0;
  }
  Application& operator=(Application&& other) noexcept {
    if (this != &other) {
      runtime_ = client::App();
      context_.reset();
      context_ = std::move(other.context_);
      runtime_ = std::move(other.runtime_);
      headless_ = other.headless_;
      width_ = other.width_;
      height_ = other.height_;
      other.headless_ = false;
      other.width_ = 0;
      other.height_ = 0;
    }
    return *this;
  }

  client::Context& context() { return *context_; }
  const client::Context& context() const { return *context_; }
  client::App& runtime() { return runtime_; }
  const client::App& runtime() const { return runtime_; }
  bool headless() const { return headless_; }
  int width() const { return width_; }
  int height() const { return height_; }

  client::Result<Window> create_window(const WindowOptions& options);

 private:
  friend class Window;

  std::unique_ptr<client::Context> context_;
  client::App runtime_;
  bool headless_ = false;
  int width_ = 0;
  int height_ = 0;
};

struct RunOptions {
  // 0 runs until the window asks to close. A positive value exits after that
  // many iterations, which is useful for headless screenshot/CI runs.
  int max_frames = 0;
  double max_seconds = 0.0;
  bool present = true;
  std::function<void(double dt)> on_frame;
  std::function<void(const client::WindowEvent&)> on_window_event;
};

class Window {
 public:
  Window() = default;

  static client::Result<Window> create(Application& application, const WindowOptions& options) {
    Window window;
    wy_component root_handle = 0;

    if (application.headless()) {
      window.headless_scene_ = application.context().native_handle();
      window.context_ =
          std::make_unique<client::Context>(client::Context::borrow(window.headless_scene_));
      root_handle = client::Scene::context_root(*window.context_).handle();
    } else {
      client::Result<client::Window> native =
          client::Window::create(application.context(), options.native);
      if (!native.ok()) {
        return client::Result<Window>(native.status(), native.error());
      }
      window.window_ = std::move(native).value();
      window.context_ = std::make_unique<client::Context>(
          client::Context::borrow(window.window_.context().native_handle()));
      root_handle = window.window_.root().handle();
    }

    window.runtime_ = &application.runtime();
    client::Component root = client::Component::view(*window.context_, root_handle);
    window.ui_ =
        std::make_unique<UiContext>(*window.context_, std::move(root), &application.runtime());
    if (!window.ui_->ok()) {
      return client::Result<Window>(window.ui_->failure_status());
    }
    if (!application.headless()) {
      window.ui_->set_native_window(window.window_.native_handle());
    }
    window.apply_root_style();
    if (options.focus_root) {
      window.ui_->focus_root();
    }
    if (!application.headless() && options.show) {
      const client::Result<void> shown = window.window_.show(true);
      if (!shown.ok()) {
        return client::Result<Window>(shown.status(), shown.error());
      }
    }
    return client::Result<Window>(std::move(window));
  }

  Window(const Window&) = delete;
  Window& operator=(const Window&) = delete;
  Window(Window&&) noexcept = default;
  Window& operator=(Window&&) noexcept = default;

  bool valid() const { return ui_ != nullptr && (window_.valid() || headless_scene_ != nullptr); }
  explicit operator bool() const { return valid(); }
  bool headless() const { return headless_scene_ != nullptr; }

  UiContext& ui() { return *ui_; }
  const UiContext& ui() const { return *ui_; }
  client::App* runtime() { return runtime_; }
  const client::App* runtime() const { return runtime_; }
  client::Window& native() { return window_; }
  const client::Window& native() const { return window_; }
  client::Context& context() { return *context_; }
  const client::Context& context() const { return *context_; }

  Element root() { return Element::root_view(*ui_); }

  client::Result<void> show(bool visible = true) {
    if (headless()) {
      return client::success();
    }
    return window_.show(visible);
  }
  client::Result<void> set_title(std::string_view title) {
    if (headless()) {
      return client::success();
    }
    return window_.set_title(title);
  }
  client::Result<void> request_close() {
    if (headless()) {
      context_->request_quit();
      return client::success();
    }
    return window_.request_close();
  }
  client::Result<void> capture_bmp(std::string_view path) {
    const std::string copy(path);
    if (headless()) {
      const wy_status status = wy_context_capture_bmp(headless_scene_, copy.c_str());
      return status == WY_OK ? client::success()
                             : client::Result<void>(client::Status(status), context_->error());
    }
    return window_.capture_bmp(copy);
  }
  client::Result<std::string> dump_tree() {
    if (headless()) {
      wy_buffer* buffer = nullptr;
      const wy_status status = wy_context_dump_tree(headless_scene_, &buffer);
      if (status != WY_OK || buffer == nullptr) {
        return client::Result<std::string>(client::Status(status), context_->error());
      }
      uint32_t size = 0;
      const char* data = wy_buffer_data(buffer, &size);
      std::string result = data == nullptr ? std::string() : std::string(data, size);
      wy_buffer_release(buffer);
      return client::Result<std::string>(std::move(result));
    }
    return window_.dump_tree();
  }

  client::Result<std::string> dump_tree_ex(const wy_tree_dump_desc& desc) {
    if (headless()) {
      wy_buffer* buffer = nullptr;
      const wy_status status = wy_context_dump_tree_ex(headless_scene_, &desc, &buffer);
      if (status != WY_OK || buffer == nullptr) {
        return client::Result<std::string>(client::Status(status), context_->error());
      }
      uint32_t size = 0;
      const char* data = wy_buffer_data(buffer, &size);
      std::string result = data == nullptr ? std::string() : std::string(data, size);
      wy_buffer_release(buffer);
      return client::Result<std::string>(std::move(result));
    }
    return window_.dump_tree_ex(desc);
  }

  client::Result<void> commit(uint32_t flags = WY_COMMIT_NONE) {
    const wy_frame_id frame = headless() ? wy_context_commit(headless_scene_, flags)
                                         : wy_window_commit(window_.native_handle(), flags);
    if (frame == 0 && (flags & WY_COMMIT_FORCE) != 0) {
      return client::failure(client::Status(WY_ERR_INVALID_STATE));
    }
    return client::success();
  }

  client::Result<void> present() {
    if (headless()) {
      const wy_status status = wy_context_present(headless_scene_);
      return status == WY_OK ? client::success()
                             : client::Result<void>(client::Status(status), context_->error());
    }
    return window_.present();
  }

  void request_frame() { context_->request_frame(); }

  // Runs the client loop. Returns 0 on normal exit.
  int run(const RunOptions& options = RunOptions{}) {
    if (!valid()) {
      return 1;
    }
    using Clock = std::chrono::steady_clock;
    bool running = true;
    int frames = 0;
    const auto start = Clock::now();
    auto last = start;

    while (running) {
      const client::Result<void> pumped = pump_events([&](const client::WindowEvent& event) {
        if (event.quit()) {
          running = false;
          return true;
        }
        if (event.resized()) {
          request_frame();
        }
        if (options.on_window_event) {
          options.on_window_event(event);
        }
        return false;
      });
      if (!pumped.ok()) {
        return 1;
      }
      if (!running) {
        break;
      }

      ui_->pump_posted();
      bool pending_work = context_->has_pending_posts();
      if (runtime_ != nullptr) {
        const client::Result<uint32_t> tasks_ran = runtime_->tasks().pump(64);
        if (tasks_ran.ok() && tasks_ran.value() >= 64) {
          pending_work = true;
        }
        const client::Result<uint32_t> messages_delivered = runtime_->messages().pump(64);
        if (messages_delivered.ok() && messages_delivered.value() >= 64) {
          pending_work = true;
        }
      }

      const auto now = Clock::now();
      const double dt = std::chrono::duration<double>(now - last).count();
      last = now;

      if (options.on_frame) {
        try {
          options.on_frame(dt);
        } catch (...) {
          return 1;
        }
      }

      auto frame_index_now = [&]() -> uint64_t {
        wy_frame_stats stats{};
        stats.struct_size = sizeof(stats);
        const wy_status status = headless()
                                     ? wy_context_get_frame_stats(headless_scene_, &stats)
                                     : wy_window_get_frame_stats(window_.native_handle(), &stats);
        return status == WY_OK ? stats.frame_index : 0;
      };
      const uint64_t frame_before = frame_index_now();
      const wy_status frame_status = headless() ? wy_context_frame(headless_scene_, dt)
                                                : wy_window_frame(window_.native_handle(), dt);
      if (frame_status != WY_OK) {
        return 1;
      }
      const uint64_t frame_after = frame_index_now();
      const wy_frame_id frame =
          frame_after > frame_before ? static_cast<wy_frame_id>(frame_after) : 0;
      if (options.present && frame != 0 && !headless()) {
        window_.present();
      }

      // Re-sample owner-thread posts queued during on_frame/frame callbacks
      // before deciding to block. Foreign posts already issue the native wake
      // hint; application-runtime queued tasks/messages are independently
      // surfaced by wy_context_wait_idle's runtime wake check.
      pending_work = pending_work || context_->has_pending_posts();

      ++frames;
      if (options.max_frames > 0 && frames >= options.max_frames) {
        break;
      }
      const auto after_work = Clock::now();
      if (options.max_seconds > 0.0 &&
          std::chrono::duration<double>(after_work - start).count() >= options.max_seconds) {
        break;
      }
      if (!headless() && frame == 0 && !pending_work) {
        // Event/deadline-driven idle wait: block on native events, foreign-thread
        // wake hints, inspector polling bounds, or the earliest application-runtime
        // task deadline. There is no periodic frame-interval spin while idle; the
        // core computes the effective timeout from pending deadlines.
        uint32_t timeout_ms = UINT32_MAX;
        if (options.max_seconds > 0.0) {
          const auto end = start + std::chrono::duration_cast<Clock::duration>(
                                       std::chrono::duration<double>(options.max_seconds));
          if (after_work >= end) {
            break;
          }
          const uint64_t remaining_ns = static_cast<uint64_t>(
              std::chrono::duration_cast<std::chrono::nanoseconds>(end - after_work).count());
          if (remaining_ns > 0) {
            const uint64_t wait_ms =
                remaining_ns / UINT64_C(1000000) + (remaining_ns % UINT64_C(1000000) != 0 ? 1 : 0);
            timeout_ms = wait_ms > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(wait_ms);
          }
        }
        (void)wy_context_wait_idle(context_->native_handle(), timeout_ms);
        // Do not feed the idle wait duration into the next frame's dt.
        last = Clock::now();
      }
    }
    return 0;
  }

 private:
  client::Result<void> pump_events(
      const std::function<bool(const client::WindowEvent&)>& callback) {
    if (headless()) {
      const wy_status status = wy_context_poll_events(headless_scene_);
      return status == WY_OK ? client::success()
                             : client::Result<void>(client::Status(status), context_->error());
    }
    return window_.pump_events(callback);
  }

  void apply_root_style() {
    client::Style root_style;
    root_style.display(client::Display::kColumn)
        .width_percent(100.0f)
        .height_percent(100.0f)
        .align_items(client::Align::kStretch)
        .background(detail::kSurface);
    ui_->set_root_style(root_style);
  }

  client::Window window_;
  std::unique_ptr<client::Context> context_;
  wy_context* headless_scene_ = nullptr;
  client::App* runtime_ = nullptr;
  std::unique_ptr<UiContext> ui_;
};

inline client::Result<Window> Application::create_window(const WindowOptions& options) {
  return Window::create(*this, options);
}

}  // namespace wenyi::ui
