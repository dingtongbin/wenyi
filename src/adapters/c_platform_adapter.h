// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <memory>

#include "wenyi/wenyi_platform.h"

namespace wenyi {

class PlatformAdapter;

// Wraps a registered C platform adapter in the internal platform contract. The
// adapter entry must stay alive for the process lifetime (the registry owns it).
std::unique_ptr<PlatformAdapter> CreateCPlatformAdapter(const wy_platform_adapter& adapter);

}  // namespace wenyi
