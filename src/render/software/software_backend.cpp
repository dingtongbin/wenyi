// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/render_backend.h"

#include "render/software/software_renderer.h"

namespace wenyi {
namespace {

class SoftwareRenderBackend final : public RenderBackend {
 public:
  RenderBackendKind kind() const override { return RenderBackendKind::kSoftware; }
  bool available() const override { return true; }
  const char* driver() const override { return "software"; }
  const char* adapter() const override { return "cpu"; }
  uint32_t capabilities() const override {
    return WY_RENDER_CAP_2D | WY_RENDER_CAP_PATH_FILL | WY_RENDER_CAP_PATH_STROKE |
           WY_RENDER_CAP_GRADIENT | WY_RENDER_CAP_CLIP | WY_RENDER_CAP_LAYER | WY_RENDER_CAP_BLUR |
           WY_RENDER_CAP_SHADOW | WY_RENDER_CAP_IMAGE | WY_RENDER_CAP_TEXT | WY_RENDER_CAP_VIEW3D;
  }
  bool render(wy_context* ctx, const FrameSnapshot& frame, Image* out) override {
    return RenderSoftware(ctx, frame, out);
  }
};

}  // namespace

std::unique_ptr<RenderBackend> CreateSoftwareBackend() {
  return std::make_unique<SoftwareRenderBackend>();
}

}  // namespace wenyi
