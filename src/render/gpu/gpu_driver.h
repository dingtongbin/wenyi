// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>

namespace wenyi::gpu {

enum class GpuDriver : uint8_t {
  kVulkan = 0,
  kD3D12,
};

// Empty/null selects Vulkan; unknown names are a hard failure.
GpuDriver NormalizeDriver(const char* requested, bool* known);

}  // namespace wenyi::gpu
