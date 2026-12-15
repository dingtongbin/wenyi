// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string_view>

#include "wenyi/wenyi_backend.h"
#include "wenyi/wenyi_platform.h"

namespace wenyi {

// Process-wide registration for host-supplied C adapters. Each struct is copied
// and the ID is copied into stable storage; entries are never removed, so the
// returned pointers stay valid for the process lifetime.
wy_status RegisterCPlatformAdapter(const wy_platform_adapter* adapter);
wy_status RegisterCRenderBackendAdapter(const wy_render_backend_adapter* adapter);

const wy_platform_adapter* FindCPlatformAdapter(std::string_view id);
const wy_render_backend_adapter* FindCRenderBackendAdapter(std::string_view id);

}  // namespace wenyi
