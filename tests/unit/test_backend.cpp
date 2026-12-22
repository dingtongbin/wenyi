// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cstddef>
#include <cstring>
#include <memory>
#include <string_view>

#include "core/backend_selection.h"
#include "render/render_backend.h"
#include "render/render_backend_registry.h"
#include "test_harness.h"
#include "wenyi/wenyi.h"

namespace {

class FakeBackend final : public wenyi::RenderBackend {
 public:
  FakeBackend(wenyi::RenderBackendKind kind, bool available, const char* required_driver = nullptr)
      : kind_(kind), available_(available), required_driver_(required_driver) {}

  wenyi::RenderBackendKind kind() const override { return kind_; }
  bool available() const override { return available_; }
  bool available_for(const char* config) const override {
    if (!available_) {
      return false;
    }
    if (required_driver_ == nullptr) {
      return true;
    }
    return config != nullptr && std::strcmp(config, required_driver_) == 0;
  }
  const char* driver() const override { return "fake"; }
  const char* adapter() const override { return "fake"; }
  bool render(wy_context* /*ctx*/, const wenyi::FrameSnapshot& /*frame*/,
              wenyi::Image* /*out*/) override {
    return true;
  }

 private:
  wenyi::RenderBackendKind kind_;
  bool available_;
  const char* required_driver_;
};

std::unique_ptr<wenyi::RenderBackend> MakeAvailableGpu() {
  return std::make_unique<FakeBackend>(wenyi::RenderBackendKind::kGpu, true);
}

std::unique_ptr<wenyi::RenderBackend> MakeUnavailableGpu() {
  return std::make_unique<FakeBackend>(wenyi::RenderBackendKind::kGpu, false);
}

std::unique_ptr<wenyi::RenderBackend> MakeD3d12Gpu() {
  return std::make_unique<FakeBackend>(wenyi::RenderBackendKind::kGpu, true, "d3d12");
}

std::unique_ptr<wenyi::RenderBackend> MakeSoftware() {
  return std::make_unique<FakeBackend>(wenyi::RenderBackendKind::kSoftware, true);
}

bool IsSoftware(const std::unique_ptr<wenyi::RenderBackend>& backend) {
  return backend != nullptr && backend->kind() == wenyi::RenderBackendKind::kSoftware;
}

bool IsGpu(const std::unique_ptr<wenyi::RenderBackend>& backend) {
  return backend != nullptr && backend->kind() == wenyi::RenderBackendKind::kGpu;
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

  // Built-in registry: both stable IDs resolve explicitly. Generic CreateAuto()
  // registration order is covered above; renderer AUTO policy is tested below.
  {
    const wenyi::RenderBackendRegistry& builtin = wenyi::BuiltinRenderBackendRegistry();
    WY_TEST_CHECK(builtin.Contains("software"));
    WY_TEST_CHECK(builtin.Contains("gpu"));
    auto software = builtin.Create("software");
    WY_TEST_CHECK(IsSoftware(software));
    auto gpu = builtin.Create("gpu");
    WY_TEST_CHECK(IsGpu(gpu));
  }

  // Core WY_RENDERER_AUTO policy with fake backends: headless always selects
  // deterministic software even when an available GPU is registered first.
  {
    wenyi::RenderBackendRegistry registry;
    WY_TEST_CHECK(registry.Register("gpu", &MakeAvailableGpu));
    WY_TEST_CHECK(registry.Register("software", &MakeSoftware));
    auto selection = wenyi::SelectAutoRenderBackend(registry, true, nullptr, false);
    WY_TEST_CHECK(selection.status == WY_OK);
    WY_TEST_CHECK(IsSoftware(selection.backend));
    WY_TEST_CHECK(selection.fallback_backend == nullptr);
    WY_TEST_CHECK(selection.backend_id != nullptr &&
                  std::string_view(selection.backend_id) == "software");
    WY_TEST_CHECK(!selection.gpu);
    WY_TEST_CHECK(!selection.gpu_requested);
  }

  // Non-headless AUTO prefers the available GPU for the requested driver and
  // installs software as the explicit fallback backend.
  {
    wenyi::RenderBackendRegistry registry;
    WY_TEST_CHECK(registry.Register("gpu", &MakeD3d12Gpu));
    WY_TEST_CHECK(registry.Register("software", &MakeSoftware));
    auto selection = wenyi::SelectAutoRenderBackend(registry, false, "d3d12", true);
    WY_TEST_CHECK(selection.status == WY_OK);
    WY_TEST_CHECK(IsGpu(selection.backend));
    WY_TEST_CHECK(IsSoftware(selection.fallback_backend));
    WY_TEST_CHECK(selection.backend_id != nullptr &&
                  std::string_view(selection.backend_id) == "gpu");
    WY_TEST_CHECK(selection.gpu);
    WY_TEST_CHECK(selection.gpu_requested);
  }

  // Non-headless AUTO uses the same driver availability check as explicit GPU
  // mode: a mismatched driver falls back to software when allowed.
  {
    wenyi::RenderBackendRegistry registry;
    WY_TEST_CHECK(registry.Register("gpu", &MakeD3d12Gpu));
    WY_TEST_CHECK(registry.Register("software", &MakeSoftware));
    auto selection = wenyi::SelectAutoRenderBackend(registry, false, "vulkan", true);
    WY_TEST_CHECK(selection.status == WY_OK);
    WY_TEST_CHECK(IsSoftware(selection.backend));
    WY_TEST_CHECK(IsSoftware(selection.fallback_backend));
    WY_TEST_CHECK(selection.backend_id != nullptr &&
                  std::string_view(selection.backend_id) == "software");
    WY_TEST_CHECK(!selection.gpu);
    WY_TEST_CHECK(selection.gpu_requested);
  }

  // Non-headless AUTO falls back to software when no GPU backend is available.
  {
    wenyi::RenderBackendRegistry registry;
    WY_TEST_CHECK(registry.Register("gpu", &MakeUnavailableGpu));
    WY_TEST_CHECK(registry.Register("software", &MakeSoftware));
    auto selection = wenyi::SelectAutoRenderBackend(registry, false, nullptr, true);
    WY_TEST_CHECK(selection.status == WY_OK);
    WY_TEST_CHECK(IsSoftware(selection.backend));
    WY_TEST_CHECK(IsSoftware(selection.fallback_backend));
    WY_TEST_CHECK(selection.backend_id != nullptr &&
                  std::string_view(selection.backend_id) == "software");
    WY_TEST_CHECK(!selection.gpu);
    WY_TEST_CHECK(selection.gpu_requested);
  }

  // Non-headless AUTO rejects an unavailable GPU when fallback is disabled,
  // matching explicit GPU mode.
  {
    wenyi::RenderBackendRegistry registry;
    WY_TEST_CHECK(registry.Register("gpu", &MakeUnavailableGpu));
    WY_TEST_CHECK(registry.Register("software", &MakeSoftware));
    auto selection = wenyi::SelectAutoRenderBackend(registry, false, nullptr, false);
    WY_TEST_CHECK(selection.status == WY_ERR_UNSUPPORTED);
    WY_TEST_CHECK(selection.backend == nullptr);
    WY_TEST_CHECK(selection.fallback_backend == nullptr);
    WY_TEST_CHECK(selection.backend_id == nullptr);
    WY_TEST_CHECK(!selection.gpu);
    WY_TEST_CHECK(selection.gpu_requested);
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
    WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
    WY_TEST_CHECK_EQ(info.renderer, WY_RENDERER_SOFTWARE);
    WY_TEST_CHECK(std::string_view(info.driver) == "software");
    WY_TEST_CHECK(std::string_view(info.adapter) == "cpu");
    WY_TEST_CHECK((info.capabilities & WY_RENDER_CAP_2D) != 0);
    WY_TEST_CHECK((info.capabilities & WY_RENDER_CAP_TEXT) != 0);
    wy_context_destroy(ctx);
  }

  return wenyi_test::Failures() == 0 ? 0 : 1;
}
