// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/backend_selection.h"

#include <utility>

#include "render/render_backend_registry.h"

namespace wenyi {

AutoRenderBackendSelection SelectAutoRenderBackend(const RenderBackendRegistry& registry,
                                                   bool headless, const char* gpu_driver,
                                                   bool allow_software_fallback) {
  AutoRenderBackendSelection selection;
  if (headless) {
    selection.backend = registry.Create("software");
    selection.backend_id = "software";
    if (selection.backend == nullptr) {
      selection.status = WY_ERR_INVALID_STATE;
    }
    return selection;
  }

  std::unique_ptr<RenderBackend> gpu_backend = registry.Create("gpu");
  selection.gpu_requested = true;
  if (gpu_backend != nullptr && gpu_backend->available_for(gpu_driver)) {
    selection.backend = std::move(gpu_backend);
    selection.fallback_backend = registry.Create("software");
    selection.gpu = true;
    selection.backend_id = "gpu";
    return selection;
  }
  if (!allow_software_fallback) {
    selection.status = WY_ERR_UNSUPPORTED;
    return selection;
  }
  selection.backend = registry.Create("software");
  selection.fallback_backend = registry.Create("software");
  selection.backend_id = "software";
  if (selection.backend == nullptr) {
    selection.status = WY_ERR_INVALID_STATE;
  }
  return selection;
}

}  // namespace wenyi
