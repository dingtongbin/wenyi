// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstddef>

namespace wenyi::platform {

void* OpenDynamicLibrary(const char* const* names, size_t count);
void* LoadSymbol(void* library, const char* name);
void CloseDynamicLibrary(void* library);

}  // namespace wenyi::platform
