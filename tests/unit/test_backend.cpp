// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cstddef>
#include <memory>
#include <string_view>

#include "render/render_backend.h"
#include "render/render_backend_registry.h"
#include "test_harness.h"
#include "wenyi/wenyi.h"

namespace {

class FakeBackend final : public wenyi::RenderBackend {
 public:
  FakeBackend(wenyi::RenderBackendKind kind, bool available) : kind_(kind), available_(available) {}

  wenyi::RenderBackendKind kind() const override { return kind_; }
  bool available() const override { return available_; }
  const char* driver() const override { return "fake"; }
  const char* adapter() const override { return "fake"; }
  bool render(wy_context* /*ctx*/, const wenyi::FrameSnapshot& /*frame*/,
              wenyi::Image* /*out*/) override {
    return true;
  }

 private:
  wenyi::RenderBackendKind kind_;
  bool available_;
};

std::unique_ptr<wenyi::RenderBackend> MakeAvailableGpu() {
  return std::make_unique<FakeBackend>(wenyi::RenderBackendKind::kGpu, true);
}

std::unique_ptr<wenyi::RenderBackend> MakeUnavailableGpu() {
  return std::make_unique<FakeBackend>(wenyi::RenderBackendKind::kGpu, false);
}

std::unique_ptr<wenyi::RenderBackend> MakeSoftware() {
  return std::make_unique<FakeBackend>(wenyi::RenderBackendKind::kSoftware, true);
}

}  // namespace

int main() {
  // The concrete factories stay available to the built-in registry.
  auto software = wenyi::CreateSoftwareBackend();
  WY_TEST_CHECK(software != nullptr);
  if (software != nullptr) {
    WY_TEST_CHECK(software->kind() == wenyi::RenderBackendKind::kSoftware);
    WY_TEST_CHECK(software->available());
    WY_TEST_CHECK(std::string_view(software->driver()) == "software");
    WY_TEST_CHECK(std::string_view(software->adapter()) == "cpu");
    WY_TEST_CHECK((software->capabilities() & WY_RENDER_CAP_2D) != 0);
    WY_TEST_CHECK((software->capabilities() & WY_RENDER_CAP_TEXT) != 0);
    WY_TEST_CHECK((software->capabilities() & WY_RENDER_CAP_VIEW3D) != 0);
    WY_TEST_CHECK((software->capabilities() & WY_RENDER_CAP_PRESENT) == 0);
  }

  auto gpu = wenyi::CreateGpuBackend();
  WY_TEST_CHECK(gpu != nullptr);
  if (gpu != nullptr) {
    WY_TEST_CHECK(gpu->kind() == wenyi::RenderBackendKind::kGpu);
    WY_TEST_CHECK(gpu->driver() != nullptr);
    WY_TEST_CHECK(gpu->adapter() != nullptr);
    WY_TEST_CHECK((gpu->capabilities() & WY_RENDER_CAP_2D) != 0);
    WY_TEST_CHECK((gpu->capabilities() & WY_RENDER_CAP_PRESENT) != 0);
  }

  // Registration: a new id resolves to the registered factory.
  {
    wenyi::RenderBackendRegistry registry;
    WY_TEST_CHECK(registry.Register("fake", &MakeSoftware));
    WY_TEST_CHECK(registry.Contains("fake"));
    WY_TEST_CHECK(registry.size() == std::size_t{1});
    auto backend = registry.Create("fake");
    WY_TEST_CHECK(backend != nullptr);
    WY_TEST_CHECK(backend->kind() == wenyi::RenderBackendKind::kSoftware);
  }

  // Duplicate id: the second registration is rejected and the first factory wins.
  {
    wenyi::RenderBackendRegistry registry;
    WY_TEST_CHECK(registry.Register("fake", &MakeSoftware));
    WY_TEST_CHECK(!registry.Register("fake", &MakeAvailableGpu));
    WY_TEST_CHECK(registry.size() == std::size_t{1});
    auto backend = registry.Create("fake");
    WY_TEST_CHECK(backend != nullptr);
    WY_TEST_CHECK(backend->kind() == wenyi::RenderBackendKind::kSoftware);
  }

  // Missing id: lookup, creation, and invalid registration all fail cleanly.
  {
    wenyi::RenderBackendRegistry registry;
    WY_TEST_CHECK(!registry.Contains("missing"));
    WY_TEST_CHECK(registry.Create("missing") == nullptr);
    WY_TEST_CHECK(!registry.Register("", &MakeSoftware));
    WY_TEST_CHECK(!registry.Register("nullfactory", nullptr));
    WY_TEST_CHECK(registry.Create("") == nullptr);
    WY_TEST_CHECK(registry.size() == std::size_t{0});
  }

  // AUTO selection: skip unavailable backends and take the first available one
  // in registration order.
  {
    wenyi::RenderBackendRegistry registry;
    WY_TEST_CHECK(registry.Register("gpu-unavailable", &MakeUnavailableGpu));
    WY_TEST_CHECK(registry.Register("software", &MakeSoftware));
    WY_TEST_CHECK(registry.Register("gpu", &MakeAvailableGpu));
    auto backend = registry.CreateAuto();
    WY_TEST_CHECK(backend != nullptr);
    WY_TEST_CHECK(backend->kind() == wenyi::RenderBackendKind::kSoftware);
  }

  // AUTO on an empty registry is a clean failure, not a crash.
  {
    wenyi::RenderBackendRegistry registry;
    WY_TEST_CHECK(registry.CreateAuto() == nullptr);
  }

  // Built-in registry: software then gpu in documented order, so AUTO preserves
  // the deterministic software default.
  {
    const wenyi::RenderBackendRegistry& builtin = wenyi::BuiltinRenderBackendRegistry();
    WY_TEST_CHECK(builtin.Contains("software"));
    WY_TEST_CHECK(builtin.Contains("gpu"));
    auto backend = builtin.CreateAuto();
    WY_TEST_CHECK(backend != nullptr);
    WY_TEST_CHECK(backend->kind() == wenyi::RenderBackendKind::kSoftware);
  }

  // Context creation still selects through the registry and preserves the
  // software info fields.
  wy_config config = {};
  wy_config_init(&config);
  config.renderer = WY_RENDERER_SOFTWARE;
  config.width = 64;
  config.height = 64;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx != nullptr) {
    wy_info info = {};
    WY_TEST_CHECK(wy_context_get_info(ctx, &info) == WY_OK);
    WY_TEST_CHECK_EQ(info.renderer, WY_RENDERER_SOFTWARE);
    WY_TEST_CHECK(std::string_view(info.driver) == "software");
    WY_TEST_CHECK(std::string_view(info.adapter) == "cpu");
    WY_TEST_CHECK((info.capabilities & WY_RENDER_CAP_2D) != 0);
    WY_TEST_CHECK((info.capabilities & WY_RENDER_CAP_TEXT) != 0);
    wy_context_destroy(ctx);
  }

  return wenyi_test::Failures() == 0 ? 0 : 1;
}
