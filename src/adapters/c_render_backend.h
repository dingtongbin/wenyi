// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <memory>

#include "wenyi/wenyi_backend.h"

namespace wenyi {

class RenderBackend;

// Wraps a registered C render backend in the internal render contract. The
// adapter entry must stay alive for the process lifetime (the registry owns it).
std::unique_ptr<RenderBackend> CreateCRenderBackend(const wy_render_backend_adapter& adapter);

}  // namespace wenyi
