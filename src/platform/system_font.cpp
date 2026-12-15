// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "platform/system_font.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace wenyi::platform {

std::vector<std::string> SystemFontFallbackCandidates() {
  std::vector<std::string> paths;
#if defined(_WIN32)
  char windows_dir[MAX_PATH] = {};
  const UINT length = GetWindowsDirectoryA(windows_dir, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) {
    return paths;
  }
  const char* candidates[] = {
      "\\Fonts\\msyh.ttc",      // Simplified Chinese
      "\\Fonts\\msyhbd.ttc",    // Simplified Chinese bold
      "\\Fonts\\simhei.ttf",    // Simplified Chinese fallback
      "\\Fonts\\malgun.ttf",    // Korean
      "\\Fonts\\meiryo.ttc",    // Japanese
      "\\Fonts\\arial.ttf",     // Arabic/Hebrew/Cyrillic/Latin
      "\\Fonts\\segoeui.ttf",   // Windows UI scripts
      "\\Fonts\\tahoma.ttf",    // additional Arabic/Hebrew coverage
      "\\Fonts\\seguisym.ttf",  // symbols
      "\\Fonts\\seguiemj.ttf"   // emoji fallback (color raster is not wired)
  };
  paths.reserve(sizeof(candidates) / sizeof(candidates[0]));
  for (const char* candidate : candidates) {
    paths.push_back(std::string(windows_dir) + candidate);
  }
#endif
  return paths;
}

}  // namespace wenyi::platform
