// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <memory>

#include "adapters/platform_adapter.h"
#include "wenyi/wenyi_platform.h"

namespace wenyi {

// Built-in SDL3 platform adapter used by the internal registry.
std::unique_ptr<PlatformAdapter> CreateSdl3PlatformAdapter();

// Process-lifetime C adapter descriptor backed by the same SDL3 implementation.
// It is registered by hosts that select the C adapter path explicitly.
const wy_platform_adapter& BuiltinSdl3CPlatformAdapter();

}  // namespace wenyi
