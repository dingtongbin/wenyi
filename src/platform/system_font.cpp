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

std::vector<std::string> AndroidSystemFontFallbackCandidates() {
  // Android font files live under /system/fonts. The provider filters missing
  // files deterministically, so this ordered list covers AOSP and vendor
  // images without assuming one exact font revision.
  const char* candidates[] = {
      "/system/fonts/NotoSansCJK-Regular.ttc",         // Simplified Chinese/Japanese/Korean
      "/system/fonts/NotoSansCJK-Bold.ttc",            // Simplified Chinese/Japanese/Korean bold
      "/system/fonts/DroidSansFallbackBBK.ttf",        // vivo TrueType CJK fallback
      "/system/fonts/DroidSansFallbackMonster.ttf",    // vivo TrueType CJK fallback
      "/system/fonts/NotoSansSC-Regular.otf",          // Simplified Chinese vendor fallback
      "/system/fonts/DroidSansFallbackFull.ttf",       // legacy CJK fallback
      "/system/fonts/DroidSansFallback.ttf",           // legacy CJK fallback
      "/system/fonts/NotoSansArabic-Regular.ttf",      // Arabic
      "/system/fonts/NotoSansArabic-Bold.ttf",         // Arabic bold
      "/system/fonts/NotoSansHebrew-Regular.ttf",      // Hebrew
      "/system/fonts/NotoSansDevanagari-Regular.ttf",  // Devanagari
      "/system/fonts/Roboto-Regular.ttf",              // Latin/Cyrillic/Greek UI
      "/system/fonts/Roboto-Bold.ttf",                 // Latin/Cyrillic/Greek UI bold
      "/system/fonts/DroidSans.ttf",                   // legacy Latin fallback
      "/system/fonts/NotoSansSymbols-Regular.ttf",     // symbols
      "/system/fonts/NotoSansSymbols2-Regular.ttf",    // additional symbols
      "/system/fonts/NotoColorEmoji.ttf"               // emoji fallback (color raster is not wired)
  };
  std::vector<std::string> paths;
  paths.reserve(sizeof(candidates) / sizeof(candidates[0]));
  for (const char* candidate : candidates) {
    paths.emplace_back(candidate);
  }
  return paths;
}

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
      "\\Fonts\\malgunbd.ttf",  // Korean bold
      "\\Fonts\\meiryo.ttc",    // Japanese
      "\\Fonts\\meiryob.ttc",   // Japanese bold
      "\\Fonts\\arial.ttf",     // Arabic/Hebrew/Cyrillic/Latin
      "\\Fonts\\arialbd.ttf",   // Arabic/Hebrew/Cyrillic/Latin bold
      "\\Fonts\\ariali.ttf",    // Arabic/Hebrew/Cyrillic/Latin italic
      "\\Fonts\\arialbi.ttf",   // Arabic/Hebrew/Cyrillic/Latin bold italic
      "\\Fonts\\segoeui.ttf",   // Windows UI scripts
      "\\Fonts\\segoeuib.ttf",  // Windows UI scripts bold
      "\\Fonts\\segoeuii.ttf",  // Windows UI scripts italic
      "\\Fonts\\segoeuiz.ttf",  // Windows UI scripts bold italic
      "\\Fonts\\tahoma.ttf",    // additional Arabic/Hebrew coverage
      "\\Fonts\\tahomabd.ttf",  // additional Arabic/Hebrew bold coverage
      "\\Fonts\\seguisym.ttf",  // symbols
      "\\Fonts\\seguiemj.ttf"   // emoji fallback (color raster is not wired)
  };
  paths.reserve(sizeof(candidates) / sizeof(candidates[0]));
  for (const char* candidate : candidates) {
    paths.push_back(std::string(windows_dir) + candidate);
  }
#elif defined(__ANDROID__)
  // Android also defines __linux__, so the Android branch must precede it.
  return AndroidSystemFontFallbackCandidates();
#elif defined(__linux__)
  // Standard distro paths for full-script fallback coverage. The text
  // provider filters missing files and keeps the surviving candidates in order.
  const char* candidates[] = {
      "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",  // Simplified Chinese
      "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc",     // Simplified Chinese bold
      "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",       // Simplified Chinese
      "/usr/share/fonts/noto-cjk/NotoSansCJK-Bold.ttc",          // Simplified Chinese bold
      "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",  // Simplified Chinese
      "/usr/share/fonts/truetype/noto/NotoSansCJK-Bold.ttc",     // Simplified Chinese bold
      "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",            // Chinese fallback
      "/usr/share/fonts/truetype/nanum/NanumGothic.ttf",         // Korean
      "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",         // Arabic/Hebrew/Cyrillic/Latin
      "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",  // Arabic/Hebrew/Cyrillic/Latin bold
      "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",  // Latin UI fallback
      "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",     // Latin UI bold fallback
      "/usr/share/fonts/truetype/noto/NotoSansSymbols2-Regular.ttf",      // symbols
      "/usr/share/fonts/truetype/noto/NotoColorEmoji.ttf"  // emoji fallback (color not wired)
  };
  paths.reserve(sizeof(candidates) / sizeof(candidates[0]));
  for (const char* candidate : candidates) {
    paths.emplace_back(candidate);
  }
#endif
  return paths;
}

}  // namespace wenyi::platform
