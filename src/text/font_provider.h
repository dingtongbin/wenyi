// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace wenyi {

// Deterministic fallback-font discovery for one context. Application-provided
// `font_dir` entries come first, sorted by normalized path, followed by the
// adapter's ordered system candidates. Missing/unreadable system candidates are
// recorded but never inserted into fallback_paths.
struct FontProvider {
  std::string font_dir;
  bool font_dir_configured = false;
  bool font_dir_available = false;
  std::string font_dir_error;
  std::vector<std::string> font_dir_paths;
  std::vector<std::string> system_candidates;
  std::vector<std::string> system_paths;
  std::vector<std::string> fallback_paths;
  // The current raster/text path has no FT_LOAD_COLOR / COLR end-to-end route.
  // Report the explicit capability instead of silently rendering tofu.
  bool color_emoji = false;
  std::string color_emoji_status = "not-wired";
};

FontProvider DiscoverFontProvider(std::string_view font_dir,
                                  const std::vector<std::string>& system_candidates);
std::string FontProviderJson(const FontProvider& provider);

}  // namespace wenyi
