// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <memory>

#include "render/render_backend.h"
#include "wenyi/wenyi.h"

namespace wenyi {

class RenderBackendRegistry;

// Result of resolving the WY_RENDERER_AUTO policy against a backend registry.
// `backend_id` is the stable registered ID of the selected backend. When
// `gpu_requested` is true the context requested acceleration, either selecting
// the GPU backend or a software fallback.
struct AutoRenderBackendSelection {
  std::unique_ptr<RenderBackend> backend;
  std::unique_ptr<RenderBackend> fallback_backend;
  const char* backend_id = nullptr;
  bool gpu = false;
  bool gpu_requested = false;
  wy_status status = WY_OK;
};

// Core-owned WY_RENDERER_AUTO selection policy. Headless contexts always select
// the deterministic software backend without probing the GPU backend.
// Non-headless contexts prefer the GPU backend when available_for(gpu_driver)
// succeeds and install the software backend as an explicit fallback. If the
// GPU backend is unavailable, software is selected when
// allow_software_fallback is true; otherwise WY_ERR_UNSUPPORTED is returned,
// matching explicit GPU mode. Returns WY_ERR_INVALID_STATE only when the active
// backend factory is missing from the registry.
AutoRenderBackendSelection SelectAutoRenderBackend(const RenderBackendRegistry& registry,
                                                   bool headless, const char* gpu_driver,
                                                   bool allow_software_fallback);

}  // namespace wenyi
