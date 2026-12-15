// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string>
#include <vector>

namespace wenyi::platform {

// Ordered OS font fallback candidates for platform adapters. Core never calls
// this directly: the selected adapter reports the list through the platform
// contract and the text provider filters/dedupes it deterministically.
std::vector<std::string> SystemFontFallbackCandidates();

}  // namespace wenyi::platform
