// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Deterministic present-history and performance-snapshot fixture. Internal
// fake render/platform adapters exercise the real wy_surface/wy_present and
// wy_window/wy_window_present paths without a display, GPU, sleeps, or
// wall-clock-dependent stage scripts.
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "adapters/platform_adapter.h"
#include "core/internal.h"
#include "render/render_backend.h"
#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_diagnostics.h"

namespace {

bool Has(const std::string& text, const char* needle) {
  return text.find(needle) != std::string::npos;
}

struct StageConfig {
  uint32_t encode_us = 0;
  uint32_t submit_us = 0;
  uint32_t present_wait_us = 0;
  uint32_t command_acquire_us = 0;
  uint32_t gpu_wait_us = 0;
  uint32_t gpu_us = 0;
  uint32_t raster_us = 0;
  uint32_t timing_capabilities = 0;
  uint8_t gpu_timing_valid = 0;
};

class FakePlatform final : public wenyi::PlatformAdapter {
 public:
  bool software_available = false;
  bool fail_software_present = false;
  uint32_t software_present_calls = 0;
  int32_t last_width = 320;
  int32_t last_height = 200;
  int32_t last_present_mode = WY_PRESENT_MODE_VSYNC;
  uint32_t wait_calls = 0;
  uint32_t last_wait_ms = 0;
  std::atomic<uint32_t> wake_calls{0};

  const char* id() const override { return "fake-present-platform"; }
  wenyi::PlatformKind kind() const override { return wenyi::PlatformKind::kNone; }
  bool available() const override { return true; }
  bool initialize() override { return true; }
  void shutdown() override {}

  void* create_window(const wenyi::PlatformWindowDesc& desc) override {
    last_width = desc.width;
    last_height = desc.height;
    last_present_mode =
        desc.present_mode == WY_PRESENT_MODE_DEFAULT ? WY_PRESENT_MODE_VSYNC : desc.present_mode;
    return reinterpret_cast<void*>(static_cast<uintptr_t>(++next_window_));
  }
  void destroy_window(void*) override {}
  void set_window_title(void*, const char*) override {}
  void show_window(void*, bool) override {}
  void maximize_window(void*) override {}
  void set_fullscreen(void*, bool) override {}
  bool window_surface(void* window, wenyi::PlatformSurface* out) override {
    if (window == nullptr || out == nullptr) {
      return false;
    }
    out->window = window;
    out->display = nullptr;
    out->width = last_width;
    out->height = last_height;
    out->scale = 1.0f;
    out->present_mode = last_present_mode;
    return true;
  }
  bool window_dpi(void*, wenyi::PlatformDpi* out) override {
    if (out == nullptr) {
      return false;
    }
    out->scale = 1.0f;
    out->pixel_width = last_width;
    out->pixel_height = last_height;
    out->logical_width = last_width;
    out->logical_height = last_height;
    return true;
  }
  bool window_minimized(void*) override { return false; }
  void minimize_window(void*) override {}
  void restore_window(void*) override {}
  uint32_t window_count() const override { return 0; }
  void* window_at(uint32_t) const override { return nullptr; }
  uint32_t display_count() const override { return 0; }
  bool display_info(uint32_t, wenyi::PlatformDisplayInfo*) const override { return false; }
  bool window_display(void*, wenyi::PlatformDisplayInfo*) const override { return false; }
  bool poll_event(void*, wenyi::PlatformEvent*) override { return false; }
  bool wait_events(void*, uint32_t timeout_ms) override {
    ++wait_calls;
    last_wait_ms = timeout_ms;
    return true;
  }
  void wake_events() override { wake_calls.fetch_add(1, std::memory_order_relaxed); }
  bool start_text_input(void*, int32_t, bool) override { return false; }
  void stop_text_input(void*) override {}
  bool text_input_active(void*) override { return false; }
  bool set_text_input_area(void*, const wenyi::PlatformImeRect&, int32_t) override { return false; }

  bool software_present_available() const override { return software_available; }
  bool present_software_rects(void*, const uint8_t*, int32_t, int32_t, int32_t, const wy_rect*,
                              uint32_t) override {
    ++software_present_calls;
    return !fail_software_present;
  }
  bool present_mode_supported(void*, int32_t present_mode) const override {
    return present_mode == WY_PRESENT_MODE_DEFAULT || present_mode == WY_PRESENT_MODE_VSYNC;
  }

 private:
  uintptr_t next_window_ = 0;
};

class FakeBackend final : public wenyi::RenderBackend {
 public:
  explicit FakeBackend(wenyi::RenderBackendKind kind) : kind_(kind) {}

  wenyi::RenderBackendKind kind() const override { return kind_; }
  bool available() const override { return true; }
  const char* driver() const override {
    return kind_ == wenyi::RenderBackendKind::kGpu ? "fake-gpu" : "fake-software";
  }
  const char* adapter() const override { return "fake-present-adapter"; }
  uint32_t capabilities() const override { return 0; }

  bool render(wy_context* ctx, const wenyi::FrameSnapshot&, wenyi::Image* out) override {
    if (kind_ != wenyi::RenderBackendKind::kSoftware) {
      return true;
    }
    if (out == nullptr) {
      return false;
    }
    out->rgba.assign(4, 0);
    out->width = 1;
    out->height = 1;
    out->stride = 4;
    if (ctx != nullptr) {
      ctx->software_frame.skip_present = skip_next;
      ctx->damage_rects.clear();
    }
    return true;
  }

  bool supports_present_mode(wy_context*, const wenyi::SurfaceNative&,
                             int32_t present_mode) override {
    return present_mode == WY_PRESENT_MODE_DEFAULT || present_mode == WY_PRESENT_MODE_VSYNC ||
           present_mode == WY_PRESENT_MODE_MAILBOX || present_mode == WY_PRESENT_MODE_IMMEDIATE;
  }
  bool attach_surface(wy_context*, const wenyi::SurfaceNative&) override { return true; }
  void detach_surface(wy_context*, void*) override {}

  bool present(wy_context* ctx, const wenyi::FrameSnapshot&, const wenyi::SurfaceNative&) override {
    if (fail_next) {
      fail_next = false;
      return false;
    }
    ++present_calls;
    if (ctx == nullptr) {
      return false;
    }
    const StageConfig cfg = next_script < script.size() ? script[next_script++] : default_config;
    ctx->stats.raster_us = cfg.raster_us;
    ctx->stats.encode_us = cfg.encode_us;
    ctx->stats.submit_us = cfg.submit_us;
    ctx->stats.present_wait_us = cfg.present_wait_us;
    ctx->stats.gpu_wait_us = cfg.gpu_wait_us;
    ctx->stats.command_acquire_us = cfg.command_acquire_us;
    ctx->stats.gpu_us = cfg.gpu_us;
    ctx->stats.gpu_timing_valid = cfg.gpu_timing_valid;
    ctx->stats.timing_capabilities = cfg.timing_capabilities;
    ++ctx->present_stats.present_frames;
    return true;
  }

  StageConfig default_config;
  std::vector<StageConfig> script;
  size_t next_script = 0;
  uint64_t present_calls = 0;
  bool fail_next = false;
  bool skip_next = false;

 private:
  wenyi::RenderBackendKind kind_;
};

struct Fixture {
  wy_context* ctx = nullptr;
  FakeBackend* backend = nullptr;
  FakePlatform* platform = nullptr;
};

Fixture MakeFixture(wenyi::RenderBackendKind kind) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return {};
  }
  auto backend = std::make_unique<FakeBackend>(kind);
  auto platform = std::make_unique<FakePlatform>();
  backend->default_config.timing_capabilities =
      (kind == wenyi::RenderBackendKind::kGpu)
          ? static_cast<uint32_t>(WY_TIMING_CAP_CPU_ENCODE | WY_TIMING_CAP_CPU_SUBMIT |
                                  WY_TIMING_CAP_PRESENT_WAIT | WY_TIMING_CAP_GPU_WAIT)
          : 0u;
  FakeBackend* backend_ptr = backend.get();
  FakePlatform* platform_ptr = platform.get();
  ctx->backend = std::move(backend);
  ctx->platform = std::move(platform);
  ctx->null_renderer = false;
  ctx->gpu = kind == wenyi::RenderBackendKind::kGpu;
  ctx->gpu_requested = ctx->gpu;
  ctx->backend_id = ctx->gpu ? "fake-gpu" : "fake-software";
  ctx->platform_id = "fake-present-platform";
  platform_ptr->software_available = kind == wenyi::RenderBackendKind::kSoftware;
  return {ctx, backend_ptr, platform_ptr};
}

wy_surface* MakeSurface(Fixture& fixture, int32_t present_mode) {
  wy_surface_desc desc = {};
  desc.struct_size = sizeof(desc);
  desc.native_window = reinterpret_cast<void*>(static_cast<uintptr_t>(0x5001));
  desc.width = 64;
  desc.height = 64;
  desc.present_mode = present_mode;
  wy_surface* surface = nullptr;
  WY_TEST_CHECK_EQ(wy_surface_create_ex(fixture.ctx, &desc, &surface), WY_OK);
  WY_TEST_CHECK(surface != nullptr);
  return surface;
}

std::string ContextJson(wy_context* ctx, uint32_t category) {
  wy_buffer* buffer = nullptr;
  WY_TEST_CHECK_EQ(wy_context_snapshot_json(ctx, category, 0, &buffer), WY_OK);
  if (buffer == nullptr) {
    return {};
  }
  uint32_t size = 0;
  const char* data = wy_buffer_data(buffer, &size);
  std::string text(data == nullptr ? "" : data, size);
  wy_buffer_release(buffer);
  return text;
}

StageConfig GpuStage(uint32_t encode, uint32_t submit, uint32_t wait, uint32_t acquire,
                     uint32_t gpu_wait) {
  StageConfig cfg;
  cfg.encode_us = encode;
  cfg.submit_us = submit;
  cfg.present_wait_us = wait;
  cfg.command_acquire_us = acquire;
  cfg.gpu_wait_us = gpu_wait;
  cfg.timing_capabilities =
      static_cast<uint32_t>(WY_TIMING_CAP_CPU_ENCODE | WY_TIMING_CAP_CPU_SUBMIT |
                            WY_TIMING_CAP_PRESENT_WAIT | WY_TIMING_CAP_GPU_WAIT);
  return cfg;
}

void TestGpuPresentHistory() {
  Fixture fixture = MakeFixture(wenyi::RenderBackendKind::kGpu);
  WY_TEST_CHECK(fixture.ctx != nullptr);
  if (fixture.ctx == nullptr) {
    return;
  }
  WY_TEST_CHECK(wy_context_commit(fixture.ctx, WY_COMMIT_FORCE) != 0);
  wy_surface* surface = MakeSurface(fixture, WY_PRESENT_MODE_VSYNC);
  if (surface == nullptr) {
    wy_context_destroy(fixture.ctx);
    return;
  }

  fixture.backend->script = {
      GpuStage(10, 1, 100, 2, 3),  GpuStage(20, 2, 200, 4, 6),   GpuStage(30, 3, 300, 6, 9),
      GpuStage(40, 4, 400, 8, 12), GpuStage(50, 5, 500, 10, 15),
  };
  for (int index = 0; index < 5; ++index) {
    WY_TEST_CHECK_EQ(wy_present(fixture.ctx, surface), WY_OK);
  }
  const std::string perf = ContextJson(fixture.ctx, WY_DIAG_CORE_PERFORMANCE);
  const wenyi_test::JsonSummary summary = wenyi_test::ParseJsonSummary(perf);
  WY_TEST_CHECK(summary.valid && summary.root_object && summary.has_data_object &&
                summary.has_truncated && !summary.truncated);
  WY_TEST_CHECK(Has(perf,
                    "\"present\":{\"available\":true,\"sample_count\":5,\"capacity\":256,"
                    "\"dropped\":0,\"truncated\":false,\"p50_us\":"));
  WY_TEST_CHECK(Has(perf,
                    "\"encode\":{\"available\":true,\"sample_count\":5,\"p50_us\":30,"
                    "\"p95_us\":50,\"p99_us\":50,\"max_us\":50,\"mean_us\":30}"));
  WY_TEST_CHECK(Has(perf,
                    "\"submit\":{\"available\":true,\"sample_count\":5,\"p50_us\":3,"
                    "\"p95_us\":5,\"p99_us\":5,\"max_us\":5,\"mean_us\":3}"));
  WY_TEST_CHECK(Has(perf,
                    "\"present_wait\":{\"available\":true,\"sample_count\":5,\"p50_us\":300,"
                    "\"p95_us\":500,\"p99_us\":500,\"max_us\":500,\"mean_us\":300}"));
  WY_TEST_CHECK(Has(perf,
                    "\"gpu_wait\":{\"available\":true,\"sample_count\":5,\"p50_us\":9,"
                    "\"p95_us\":15,\"p99_us\":15,\"max_us\":15,\"mean_us\":9}"));
  WY_TEST_CHECK(Has(perf,
                    "\"command_acquire\":{\"available\":true,\"sample_count\":5,"
                    "\"p50_us\":6,\"p95_us\":10,\"p99_us\":10,\"max_us\":10,"
                    "\"mean_us\":6}"));
  WY_TEST_CHECK(Has(perf,
                    "\"cpu\":{\"available\":true,\"sample_count\":5,\"p50_us\":39,"
                    "\"p95_us\":65,\"p99_us\":65,\"max_us\":65,\"mean_us\":39}"));
  WY_TEST_CHECK(Has(perf,
                    "\"raster\":{\"available\":false,\"reason\":\"capability-clear\","
                    "\"sample_count\":0}"));
  WY_TEST_CHECK(Has(perf,
                    "\"gpu\":{\"available\":false,\"reason\":\"capability-clear\","
                    "\"sample_count\":0}"));
  WY_TEST_CHECK(Has(perf, "{\"field\":\"raster\",\"reason\":\"capability-clear\"}"));
  WY_TEST_CHECK(Has(perf, "{\"field\":\"gpu_timestamp\",\"reason\":\"capability-clear\"}"));

  fixture.backend->fail_next = true;
  WY_TEST_CHECK_EQ(wy_present(fixture.ctx, surface), WY_ERR_GPU);
  const std::string failed = ContextJson(fixture.ctx, WY_DIAG_CORE_PERFORMANCE);
  const wenyi_test::JsonSummary failed_summary = wenyi_test::ParseJsonSummary(failed);
  WY_TEST_CHECK(failed_summary.valid && failed_summary.root_object &&
                failed_summary.has_data_object && failed_summary.has_truncated &&
                !failed_summary.truncated);
  WY_TEST_CHECK(Has(failed, "\"present\":{\"available\":true,\"sample_count\":5,"));
  WY_TEST_CHECK(Has(failed, "\"encode\":{\"available\":true,\"sample_count\":5,\"p50_us\":30,"));

  fixture.backend->default_config = GpuStage(7, 3, 5, 1, 2);
  WY_TEST_CHECK_EQ(wy_present(fixture.ctx, surface), WY_OK);
  for (int index = 0; index < 299; ++index) {
    WY_TEST_CHECK_EQ(wy_present(fixture.ctx, surface), WY_OK);
  }
  const std::string bounded = ContextJson(fixture.ctx, WY_DIAG_CORE_PERFORMANCE);
  const wenyi_test::JsonSummary bounded_summary = wenyi_test::ParseJsonSummary(bounded);
  WY_TEST_CHECK(bounded_summary.valid && bounded_summary.root_object &&
                bounded_summary.has_data_object && bounded_summary.has_truncated &&
                !bounded_summary.truncated);
  WY_TEST_CHECK(Has(bounded,
                    "\"present\":{\"available\":true,\"sample_count\":256,"
                    "\"capacity\":256,\"dropped\":49,\"truncated\":true,"));
  WY_TEST_CHECK(Has(bounded,
                    "\"encode\":{\"available\":true,\"sample_count\":256,\"p50_us\":7,"
                    "\"p95_us\":7,\"p99_us\":7,\"max_us\":7,\"mean_us\":7}"));
  WY_TEST_CHECK(Has(bounded, "\"truncated\":true"));
  const std::string memory = ContextJson(fixture.ctx, WY_DIAG_CORE_MEMORY);
  WY_TEST_CHECK(wenyi_test::ParseJsonSummary(memory).valid);
  WY_TEST_CHECK(Has(memory, "\"present_samples\":256"));
  WY_TEST_CHECK(Has(memory, "\"present_dropped\":49"));

  wy_surface_destroy(surface);
  wy_context_destroy(fixture.ctx);
}

void TestSoftwarePresentHistory() {
  Fixture fixture = MakeFixture(wenyi::RenderBackendKind::kSoftware);
  WY_TEST_CHECK(fixture.ctx != nullptr);
  if (fixture.ctx == nullptr) {
    return;
  }
  WY_TEST_CHECK(wy_context_commit(fixture.ctx, WY_COMMIT_FORCE) != 0);
  wy_surface* surface = MakeSurface(fixture, WY_PRESENT_MODE_VSYNC);
  if (surface == nullptr) {
    wy_context_destroy(fixture.ctx);
    return;
  }

  WY_TEST_CHECK_EQ(wy_present(fixture.ctx, surface), WY_OK);
  WY_TEST_CHECK_EQ(fixture.platform->software_present_calls, 1u);
  const std::string perf1 = ContextJson(fixture.ctx, WY_DIAG_CORE_PERFORMANCE);
  const wenyi_test::JsonSummary summary1 = wenyi_test::ParseJsonSummary(perf1);
  WY_TEST_CHECK(summary1.valid && summary1.root_object && summary1.has_data_object &&
                summary1.has_truncated && !summary1.truncated);
  WY_TEST_CHECK(Has(perf1, "\"present\":{\"available\":true,\"sample_count\":1,"));
  WY_TEST_CHECK(Has(perf1, "\"raster\":{\"available\":true,\"sample_count\":1,\"p50_us\":"));
  WY_TEST_CHECK(Has(perf1,
                    "\"encode\":{\"available\":false,\"reason\":\"capability-clear\","
                    "\"sample_count\":0}"));
  WY_TEST_CHECK(Has(perf1,
                    "\"submit\":{\"available\":false,\"reason\":\"capability-clear\","
                    "\"sample_count\":0}"));
  WY_TEST_CHECK(Has(perf1,
                    "\"present_wait\":{\"available\":false,\"reason\":\"capability-clear\","
                    "\"sample_count\":0}"));
  WY_TEST_CHECK(Has(perf1,
                    "\"gpu_wait\":{\"available\":false,\"reason\":\"capability-clear\","
                    "\"sample_count\":0}"));
  WY_TEST_CHECK(Has(perf1,
                    "\"command_acquire\":{\"available\":false,"
                    "\"reason\":\"capability-clear\",\"sample_count\":0}"));
  WY_TEST_CHECK(Has(perf1, "\"cpu\":{\"available\":true,\"sample_count\":1,\"p50_us\":"));
  WY_TEST_CHECK(Has(ContextJson(fixture.ctx, WY_DIAG_CORE_MEMORY), "\"present_samples\":1"));

  fixture.backend->skip_next = true;
  WY_TEST_CHECK_EQ(wy_present(fixture.ctx, surface), WY_OK);
  WY_TEST_CHECK_EQ(fixture.platform->software_present_calls, 1u);
  wy_present_stats present_stats = {};
  wy_present_stats_init(&present_stats);
  WY_TEST_CHECK_EQ(wy_context_get_present_stats(fixture.ctx, &present_stats), WY_OK);
  WY_TEST_CHECK_EQ(present_stats.present_frames, 1u);
  WY_TEST_CHECK(Has(ContextJson(fixture.ctx, WY_DIAG_CORE_PERFORMANCE),
                    "\"present\":{\"available\":true,\"sample_count\":1,"));

  fixture.backend->skip_next = false;
  fixture.platform->fail_software_present = true;
  WY_TEST_CHECK_EQ(wy_present(fixture.ctx, surface), WY_ERR_UNSUPPORTED);
  WY_TEST_CHECK_EQ(fixture.platform->software_present_calls, 2u);
  present_stats = {};
  wy_present_stats_init(&present_stats);
  WY_TEST_CHECK_EQ(wy_context_get_present_stats(fixture.ctx, &present_stats), WY_OK);
  WY_TEST_CHECK_EQ(present_stats.present_frames, 1u);
  WY_TEST_CHECK(Has(ContextJson(fixture.ctx, WY_DIAG_CORE_PERFORMANCE),
                    "\"present\":{\"available\":true,\"sample_count\":1,"));

  fixture.platform->fail_software_present = false;
  WY_TEST_CHECK_EQ(wy_present(fixture.ctx, surface), WY_OK);
  WY_TEST_CHECK_EQ(fixture.platform->software_present_calls, 3u);
  const std::string perf2 = ContextJson(fixture.ctx, WY_DIAG_CORE_PERFORMANCE);
  WY_TEST_CHECK(wenyi_test::ParseJsonSummary(perf2).valid);
  WY_TEST_CHECK(Has(perf2, "\"present\":{\"available\":true,\"sample_count\":2,"));
  WY_TEST_CHECK(Has(ContextJson(fixture.ctx, WY_DIAG_CORE_MEMORY), "\"present_samples\":2"));

  wy_surface_destroy(surface);
  wy_context_destroy(fixture.ctx);
}

void TestWindowPresentHistory() {
  Fixture fixture = MakeFixture(wenyi::RenderBackendKind::kGpu);
  WY_TEST_CHECK(fixture.ctx != nullptr);
  if (fixture.ctx == nullptr) {
    return;
  }
  fixture.backend->default_config = GpuStage(12, 4, 8, 2, 3);
  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = "fake performance window";
  desc.width = 320;
  desc.height = 200;
  desc.present_mode = WY_PRESENT_MODE_VSYNC;
  wy_window* window = nullptr;
  WY_TEST_CHECK_EQ(wy_window_create(fixture.ctx, &desc, &window), WY_OK);
  WY_TEST_CHECK(window != nullptr);
  if (window != nullptr) {
    wy_context* scene = wy_window_context(window);
    WY_TEST_CHECK(scene != nullptr);
    WY_TEST_CHECK(wy_context_commit(scene, WY_COMMIT_FORCE) != 0);
    WY_TEST_CHECK_EQ(wy_window_present(window), WY_OK);
    const std::string perf = ContextJson(scene, WY_DIAG_CORE_PERFORMANCE);
    const wenyi_test::JsonSummary summary = wenyi_test::ParseJsonSummary(perf);
    WY_TEST_CHECK(summary.valid && summary.root_object && summary.has_data_object &&
                  summary.has_truncated && !summary.truncated);
    WY_TEST_CHECK(Has(perf, "\"present\":{\"available\":true,\"sample_count\":1,"));
    WY_TEST_CHECK(Has(perf,
                      "\"encode\":{\"available\":true,\"sample_count\":1,\"p50_us\":12,"
                      "\"p95_us\":12,\"p99_us\":12,\"max_us\":12,\"mean_us\":12}"));
    WY_TEST_CHECK(Has(perf, "\"cpu\":{\"available\":true,\"sample_count\":1,\"p50_us\":"));
    wy_window_destroy(window);
  }
  wy_context_destroy(fixture.ctx);
}

void DummyTask(void*) {}

void TestIdleWaitDeadlines() {
  Fixture fixture = MakeFixture(wenyi::RenderBackendKind::kGpu);
  WY_TEST_CHECK(fixture.ctx != nullptr);
  if (fixture.ctx == nullptr) {
    return;
  }
  fixture.ctx->native_window = reinterpret_cast<void*>(static_cast<uintptr_t>(0x6001));
  wy_app_config app_config = {};
  app_config.struct_size = sizeof(app_config);
  app_config.context = fixture.ctx;
  wy_app* app = nullptr;
  WY_TEST_CHECK_EQ(wy_app_create(&app_config, &app), WY_OK);
  if (app == nullptr) {
    wy_context_destroy(fixture.ctx);
    return;
  }

  WY_TEST_CHECK_EQ(wy_context_wait_idle(fixture.ctx, 1000), WY_OK);
  WY_TEST_CHECK_EQ(fixture.platform->wait_calls, 1u);
  WY_TEST_CHECK_EQ(fixture.platform->last_wait_ms, 1000u);

  wy_app_task timed = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task_after(app, 0, UINT64_C(30000000), DummyTask, nullptr, &timed),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_wait_idle(fixture.ctx, 1000), WY_OK);
  WY_TEST_CHECK(fixture.platform->last_wait_ms > 0u);
  WY_TEST_CHECK(fixture.platform->last_wait_ms <= 30u);
  WY_TEST_CHECK_EQ(wy_app_cancel_task(app, timed), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_wait_idle(fixture.ctx, 1000), WY_OK);
  WY_TEST_CHECK_EQ(fixture.platform->last_wait_ms, 1000u);

  wy_app_task immediate = 0;
  WY_TEST_CHECK_EQ(wy_app_post_task(app, DummyTask, nullptr, &immediate), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_wait_idle(fixture.ctx, 1000), WY_OK);
  WY_TEST_CHECK_EQ(fixture.platform->last_wait_ms, 0u);

  fixture.platform->wake_calls.store(0, std::memory_order_relaxed);
  std::thread foreign([&]() {
    wy_app_task task = 0;
    (void)wy_app_post_task(app, DummyTask, nullptr, &task);
  });
  foreign.join();
  WY_TEST_CHECK(fixture.platform->wake_calls.load(std::memory_order_relaxed) >= 1u);

  wy_app_destroy(app);
  wy_context_destroy(fixture.ctx);
}

}  // namespace

int main() {
  WY_TEST_CHECK(!wenyi_test::ParseJsonSummary("{\"data\":{},\"truncated\":false").valid);
  TestGpuPresentHistory();
  TestSoftwarePresentHistory();
  TestWindowPresentHistory();
  TestIdleWaitDeadlines();
  if (wenyi_test::Failures() != 0) {
    return 1;
  }
  std::printf("performance history checks passed\n");
  return 0;
}
