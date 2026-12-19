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

// Ordered Android system font candidates under /system/fonts. Kept as a
// separate entry point so host tests can verify the Android ordering and the
// Android build can select it without depending on a Linux host filesystem.
std::vector<std::string> AndroidSystemFontFallbackCandidates();

}  // namespace wenyi::platform
