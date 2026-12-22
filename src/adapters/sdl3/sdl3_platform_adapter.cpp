// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <SDL3/SDL.h>
#if defined(__ANDROID__)
#include <SDL3/SDL_system.h>
#include <jni.h>
#endif

#if defined(_WIN32)
// clang-format off
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <imm.h>
// clang-format on

#include "platform/win32/a11y_win32.h"
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <iterator>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "adapters/android/android_platform_support.h"
#include "adapters/chrome_hit_test.h"
#include "adapters/platform_adapter.h"
#include "adapters/sdl3/sdl3_dialog_filter.h"
#include "adapters/sdl3/sdl3_platform_events.h"
#include "platform/system_font.h"
#include "wenyi/wenyi.h"

namespace wenyi {
namespace {

// The framework owns process DPI awareness. Calling this before SDL initializes
// video makes per-monitor-v2 the process default on Windows and keeps demos from
// depending on Win32 headers. Failure is expected when the host manifest or an
// embedding process already selected an awareness mode.
void EnsureProcessDpiAwareness() {
#if defined(_WIN32)
  if (SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
    return;
  }
  SetProcessDPIAware();
#endif
}

#if defined(__ANDROID__)
// Queries WindowInsets.Type.systemBars() | displayCutout() and the IME bottom
// inset from the SDL host Activity. Values are physical pixels. SDL's safe-area
// callback includes side system-gesture exclusion zones, which must not shrink
// application content, and excludes the IME height; this bridge keeps both
// boundaries accurate. Returns false when the JNI route is unavailable so the
// adapter can fall back to SDL's safe area.
bool AndroidQueryContentInsets(int* out_left, int* out_top, int* out_right, int* out_bottom,
                               int* out_ime_bottom) {
  if (out_left == nullptr || out_top == nullptr || out_right == nullptr || out_bottom == nullptr ||
      out_ime_bottom == nullptr) {
    return false;
  }
  *out_left = 0;
  *out_top = 0;
  *out_right = 0;
  *out_bottom = 0;
  *out_ime_bottom = 0;
  JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  if (env == nullptr) {
    return false;
  }
  jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
  if (activity == nullptr) {
    if (env->ExceptionCheck()) {
      env->ExceptionClear();
    }
    return false;
  }
  bool ok = false;
  if (env->PushLocalFrame(64) == 0) {
    do {
      jclass activity_class = env->GetObjectClass(activity);
      jmethodID get_window =
          activity_class != nullptr
              ? env->GetMethodID(activity_class, "getWindow", "()Landroid/view/Window;")
              : nullptr;
      jobject window =
          get_window != nullptr ? env->CallObjectMethod(activity, get_window) : nullptr;
      if (env->ExceptionCheck()) {
        env->ExceptionClear();
        break;
      }
      if (window == nullptr) {
        break;
      }
      jclass window_class = env->GetObjectClass(window);
      jmethodID get_decor = window_class != nullptr ? env->GetMethodID(window_class, "getDecorView",
                                                                       "()Landroid/view/View;")
                                                    : nullptr;
      jobject decor = get_decor != nullptr ? env->CallObjectMethod(window, get_decor) : nullptr;
      if (env->ExceptionCheck()) {
        env->ExceptionClear();
        break;
      }
      if (decor == nullptr) {
        break;
      }
      jclass view_class = env->GetObjectClass(decor);
      jmethodID get_root_insets =
          view_class != nullptr
              ? env->GetMethodID(view_class, "getRootWindowInsets", "()Landroid/view/WindowInsets;")
              : nullptr;
      jobject insets =
          get_root_insets != nullptr ? env->CallObjectMethod(decor, get_root_insets) : nullptr;
      if (env->ExceptionCheck()) {
        env->ExceptionClear();
        break;
      }
      if (insets == nullptr) {
        break;
      }
      jclass window_insets_class = env->FindClass("android/view/WindowInsets");
      jclass type_class = env->FindClass("android/view/WindowInsets$Type");
      jclass graphics_insets_class = env->FindClass("android/graphics/Insets");
      if (env->ExceptionCheck()) {
        env->ExceptionClear();
        break;
      }
      if (window_insets_class == nullptr || type_class == nullptr ||
          graphics_insets_class == nullptr) {
        break;
      }
      jmethodID get_insets =
          env->GetMethodID(window_insets_class, "getInsets", "(I)Landroid/graphics/Insets;");
      jmethodID system_bars = env->GetStaticMethodID(type_class, "systemBars", "()I");
      jmethodID display_cutout = env->GetStaticMethodID(type_class, "displayCutout", "()I");
      jmethodID ime_type = env->GetStaticMethodID(type_class, "ime", "()I");
      jfieldID left_field = env->GetFieldID(graphics_insets_class, "left", "I");
      jfieldID top_field = env->GetFieldID(graphics_insets_class, "top", "I");
      jfieldID right_field = env->GetFieldID(graphics_insets_class, "right", "I");
      jfieldID bottom_field = env->GetFieldID(graphics_insets_class, "bottom", "I");
      if (env->ExceptionCheck()) {
        env->ExceptionClear();
        break;
      }
      if (get_insets == nullptr || system_bars == nullptr || display_cutout == nullptr ||
          ime_type == nullptr || left_field == nullptr || top_field == nullptr ||
          right_field == nullptr || bottom_field == nullptr) {
        break;
      }
      const jint safe_mask = env->CallStaticIntMethod(type_class, system_bars) |
                             env->CallStaticIntMethod(type_class, display_cutout);
      const jint ime_mask = env->CallStaticIntMethod(type_class, ime_type);
      jobject safe = env->CallObjectMethod(insets, get_insets, safe_mask);
      jobject ime = env->CallObjectMethod(insets, get_insets, ime_mask);
      if (env->ExceptionCheck()) {
        env->ExceptionClear();
        break;
      }
      if (safe != nullptr) {
        *out_left = std::max(0, static_cast<int>(env->GetIntField(safe, left_field)));
        *out_top = std::max(0, static_cast<int>(env->GetIntField(safe, top_field)));
        *out_right = std::max(0, static_cast<int>(env->GetIntField(safe, right_field)));
        *out_bottom = std::max(0, static_cast<int>(env->GetIntField(safe, bottom_field)));
      }
      if (ime != nullptr) {
        *out_ime_bottom = std::max(0, static_cast<int>(env->GetIntField(ime, bottom_field)));
      }
      ok = true;
    } while (false);
    env->PopLocalFrame(nullptr);
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(activity);
  if (env->ExceptionCheck()) {
    env->ExceptionClear();
  }
  return ok;
}
#endif

#if defined(_WIN32)
PlatformSystemTheme QuerySystemTheme();

HWND WindowHwnd(SDL_Window* window) {
  if (window == nullptr) {
    return nullptr;
  }
  const SDL_PropertiesID properties = SDL_GetWindowProperties(window);
  if (properties == 0) {
    return nullptr;
  }
  return static_cast<HWND>(
      SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
}

constexpr int kMinWindowsImeFontHeight = 1;
constexpr int kMaxWindowsImeFontHeight = 16384;

// Captures the current composition LOGFONT so its face, charset, weight and
// quality survive an lfHeight override. When the IME reports no font yet, fall
// back to the system message font and finally a plain GUI default.
bool QueryWindowsImeFont(HIMC himc, LOGFONTW* out) {
  if (himc == nullptr || out == nullptr) {
    return false;
  }
  *out = {};
  if (ImmGetCompositionFontW(himc, out)) {
    return true;
  }
  NONCLIENTMETRICSW metrics = {};
  metrics.cbSize = sizeof(metrics);
  if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0)) {
    *out = metrics.lfMessageFont;
    return true;
  }
  out->lfHeight = -16;
  out->lfWeight = FW_NORMAL;
  out->lfCharSet = DEFAULT_CHARSET;
  out->lfQuality = CLEARTYPE_QUALITY;
  return true;
}

// Measures the pixel cell height of a composition LOGFONTW for centered IMM
// composition/candidate placement. Signed lfHeight values are character
// heights; the returned text metric height is always positive.
int MeasureWindowsCompositionFontHeight(HWND hwnd, const LOGFONTW& font) {
  if (hwnd == nullptr) {
    return 0;
  }
  HFONT gdi_font = CreateFontIndirectW(&font);
  if (gdi_font == nullptr) {
    return 0;
  }
  int height = 0;
  HDC dc = GetDC(hwnd);
  if (dc != nullptr) {
    HGDIOBJ previous = SelectObject(dc, gdi_font);
    TEXTMETRICW metrics = {};
    if (GetTextMetricsW(dc, &metrics)) {
      height = static_cast<int>(metrics.tmHeight);
    }
    if (previous != nullptr) {
      SelectObject(dc, previous);
    }
    ReleaseDC(hwnd, dc);
  }
  DeleteObject(gdi_font);
  return height;
}

// Borderless SDL windows keep their client hit-testing, but Windows still needs
// a work-area clamp for maximize and DWM decoration for shadow/rounded corners.
LRESULT CALLBACK ChromeSubclassProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam,
                                    UINT_PTR subclass_id, DWORD_PTR ref_data) {
  (void)subclass_id;
  (void)ref_data;
  if (message == WM_GETMINMAXINFO) {
    auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    if (info != nullptr &&
        GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) {
      info->ptMaxPosition.x = monitor.rcWork.left - monitor.rcMonitor.left;
      info->ptMaxPosition.y = monitor.rcWork.top - monitor.rcMonitor.top;
      info->ptMaxSize.x = monitor.rcWork.right - monitor.rcWork.left;
      info->ptMaxSize.y = monitor.rcWork.bottom - monitor.rcWork.top;
    }
  }
  return DefSubclassProc(hwnd, message, wparam, lparam);
}

void ApplyWindowsCustomChrome(SDL_Window* window, bool enabled) {
  HWND hwnd = WindowHwnd(window);
  if (hwnd == nullptr) {
    return;
  }
  if (!enabled) {
    RemoveWindowSubclass(hwnd, &ChromeSubclassProc, 1);
    MARGINS margins = {};
    DwmExtendFrameIntoClientArea(hwnd, &margins);
    const DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_DEFAULT;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    return;
  }
  SetWindowSubclass(hwnd, &ChromeSubclassProc, 1, 0);
  const PlatformSystemTheme theme = QuerySystemTheme();
  const BOOL dark = theme.color_scheme == WY_COLOR_SCHEME_DARK ? TRUE : FALSE;
  DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
  const DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
  DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
  // A one-pixel frame extension keeps the DWM shadow on a borderless window
  // without adding visible non-client chrome.
  MARGINS margins = {1, 1, 1, 1};
  DwmExtendFrameIntoClientArea(hwnd, &margins);
  SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}
#else
void ApplyWindowsCustomChrome(SDL_Window* window, bool enabled) {
  (void)window;
  (void)enabled;
}
#endif

// Returns the window that produced an event, or 0 for process-global events.
SDL_WindowID EventWindowId(const SDL_Event& event) {
  switch (event.type) {
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_MINIMIZED:
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_MAXIMIZED:
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
    case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
    case SDL_EVENT_WINDOW_MOUSE_ENTER:
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
      return event.window.windowID;
    case SDL_EVENT_SCREEN_KEYBOARD_SHOWN:
    case SDL_EVENT_SCREEN_KEYBOARD_HIDDEN:
      return 0;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
      return event.key.windowID;
    case SDL_EVENT_TEXT_INPUT:
      return event.text.windowID;
    case SDL_EVENT_TEXT_EDITING:
      return event.edit.windowID;
    case SDL_EVENT_TEXT_EDITING_CANDIDATES:
      return event.edit_candidates.windowID;
    case SDL_EVENT_MOUSE_MOTION:
      return event.motion.windowID;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
      return event.button.windowID;
    case SDL_EVENT_MOUSE_WHEEL:
      return event.wheel.windowID;
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_CANCELED:
      return event.tfinger.windowID;
    case SDL_EVENT_PINCH_BEGIN:
    case SDL_EVENT_PINCH_UPDATE:
    case SDL_EVENT_PINCH_END:
      return event.pinch.windowID;
    case SDL_EVENT_PEN_PROXIMITY_IN:
    case SDL_EVENT_PEN_PROXIMITY_OUT:
      return event.pproximity.windowID;
    case SDL_EVENT_PEN_DOWN:
    case SDL_EVENT_PEN_UP:
      return event.ptouch.windowID;
    case SDL_EVENT_PEN_BUTTON_DOWN:
    case SDL_EVENT_PEN_BUTTON_UP:
      return event.pbutton.windowID;
    case SDL_EVENT_PEN_MOTION:
      return event.pmotion.windowID;
    case SDL_EVENT_PEN_AXIS:
      return event.paxis.windowID;
    case SDL_EVENT_DROP_FILE:
    case SDL_EVENT_DROP_TEXT:
    case SDL_EVENT_DROP_BEGIN:
    case SDL_EVENT_DROP_POSITION:
    case SDL_EVENT_DROP_COMPLETE:
      return event.drop.windowID;
    default:
      return 0;
  }
}

constexpr bool IsAndroidTarget() {
#if defined(__ANDROID__)
  return true;
#else
  return false;
#endif
}

uint32_t NormalizeModifiers(SDL_Keymod modifiers) {
  uint32_t result = 0;
  if ((modifiers & SDL_KMOD_SHIFT) != 0) {
    result |= WY_MOD_SHIFT;
  }
  if ((modifiers & SDL_KMOD_CTRL) != 0) {
    result |= WY_MOD_CTRL;
  }
  if ((modifiers & SDL_KMOD_ALT) != 0) {
    result |= WY_MOD_ALT;
  }
  if ((modifiers & SDL_KMOD_GUI) != 0) {
    result |= WY_MOD_SUPER;
  }
  if ((modifiers & SDL_KMOD_CAPS) != 0) {
    result |= WY_MOD_CAPS_LOCK;
  }
  if ((modifiers & SDL_KMOD_NUM) != 0) {
    result |= WY_MOD_NUM_LOCK;
  }
  return result;
}

// Last pointer position and pen pressure are process-wide because SDL owns one
// event queue. Pumping holds the shared queue mutex, so these maps need no
// separate lock. Pen pressure arrives as a separate PEN_AXIS event and is
// applied to later pen motion/down/up events.
std::unordered_map<uint64_t, std::pair<float, float>>& LastPointerPositions() {
  static std::unordered_map<uint64_t, std::pair<float, float>> positions;
  return positions;
}

std::unordered_map<int32_t, float>& PenPressures() {
  static std::unordered_map<int32_t, float> pressures;
  return pressures;
}

bool WindowLogicalSize(SDL_WindowID id, float* width, float* height) {
  if (id == 0 || width == nullptr || height == nullptr) {
    return false;
  }
  SDL_Window* window = SDL_GetWindowFromID(id);
  if (window == nullptr) {
    return false;
  }
  int logical_width = 0;
  int logical_height = 0;
  if (!SDL_GetWindowSize(window, &logical_width, &logical_height) || logical_width <= 0 ||
      logical_height <= 0) {
    return false;
  }
  *width = static_cast<float>(logical_width);
  *height = static_cast<float>(logical_height);
  return true;
}

SDL_TextInputType ToSdlTextInputType(int32_t input_scope, bool secure) {
  switch (input_scope) {
    case WY_INPUT_SCOPE_NAME:
      return SDL_TEXTINPUT_TYPE_TEXT_NAME;
    case WY_INPUT_SCOPE_EMAIL:
      return SDL_TEXTINPUT_TYPE_TEXT_EMAIL;
    case WY_INPUT_SCOPE_USERNAME:
      return SDL_TEXTINPUT_TYPE_TEXT_USERNAME;
    case WY_INPUT_SCOPE_PASSWORD:
      return SDL_TEXTINPUT_TYPE_TEXT_PASSWORD_HIDDEN;
    case WY_INPUT_SCOPE_PASSWORD_VISIBLE:
      return SDL_TEXTINPUT_TYPE_TEXT_PASSWORD_VISIBLE;
    case WY_INPUT_SCOPE_NUMBER:
      return SDL_TEXTINPUT_TYPE_NUMBER;
    case WY_INPUT_SCOPE_PIN:
      return SDL_TEXTINPUT_TYPE_NUMBER_PASSWORD_HIDDEN;
    case WY_INPUT_SCOPE_TEXT:
    default:
      return secure ? SDL_TEXTINPUT_TYPE_TEXT_PASSWORD_HIDDEN : SDL_TEXTINPUT_TYPE_TEXT;
  }
}

void RememberPointer(uint64_t window_id, float x, float y) {
  if (window_id != 0) {
    LastPointerPositions()[window_id] = {x, y};
  }
}

void FillLastPointer(uint64_t window_id, PlatformEvent* out) {
  const auto it = LastPointerPositions().find(window_id);
  if (it != LastPointerPositions().end()) {
    out->x = it->second.first;
    out->y = it->second.second;
  }
}

// SDL owns one process-wide event queue, while every context owns its own
// platform adapter instance. Consuming an event for another window would drop
// it, so all adapters normalize into this shared queue and each poll only
// removes events that belong to its window (global events go to the first
// caller). Text payloads are copied, so no SDL-owned pointer escapes the pump.
struct QueuedEvent {
  uint64_t window_id = 0;
  PlatformEvent event;
};

std::mutex& EventQueueMutex() {
  static std::mutex mutex;
  return mutex;
}

std::deque<QueuedEvent>& EventQueue() {
  static std::deque<QueuedEvent> queue;
  return queue;
}

// File-dialog completions may arrive on a native dialog thread. The adapter
// only enqueues immutable results there; the UI thread drains them from
// poll_file_dialog. The queue outlives the adapter through a shared_ptr held by
// each in-flight request, so a late callback never touches freed adapter state.
struct SdlDialogQueue {
  std::mutex mutex;
  bool shutdown = false;
  std::deque<PlatformFileDialogResult> results;
};

struct SdlDialogRequest {
  std::shared_ptr<SdlDialogQueue> queue;
  uint64_t request_id = 0;
  std::string default_location;
  std::vector<std::string> filter_names;
  std::vector<std::string> filter_patterns;
  std::vector<SDL_DialogFileFilter> filters;
};

size_t BoundedLength(const char* value, size_t limit) {
  if (value == nullptr) {
    return 0;
  }
  const void* end = std::memchr(value, '\0', limit + 1);
  if (end == nullptr) {
    return limit + 1;
  }
  return static_cast<size_t>(static_cast<const char*>(end) - value);
}

void SDLCALL SdlFileDialogCallback(void* userdata, const char* const* filelist, int filter) {
  (void)filter;
  std::unique_ptr<SdlDialogRequest> request(static_cast<SdlDialogRequest*>(userdata));
  if (!request || !request->queue) {
    return;
  }
  try {
    PlatformFileDialogResult result;
    result.request_id = request->request_id;
    if (filelist == nullptr) {
      result.status = WY_ERR_IO;
    } else if (filelist[0] == nullptr) {
      result.canceled = true;
    } else {
      size_t total = 0;
      for (size_t index = 0; filelist[index] != nullptr; ++index) {
        const size_t length = BoundedLength(filelist[index], kMaxPlatformStringBytes);
        if (length > kMaxPlatformStringBytes || total + length > kMaxPlatformStringBytes ||
            result.paths.size() >= kMaxPlatformDialogPaths) {
          result.paths.clear();
          result.status = WY_ERR_INVALID_ARGUMENT;
          break;
        }
        total += length;
        result.paths.emplace_back(filelist[index], length);
      }
    }
    std::lock_guard<std::mutex> lock(request->queue->mutex);
    if (!request->queue->shutdown) {
      request->queue->results.push_back(std::move(result));
    }
  } catch (...) {
    // A C callback must not let an allocation failure terminate the process.
    // Best effort: report the failure to the UI pump instead of hanging it.
    try {
      PlatformFileDialogResult failure;
      failure.request_id = request->request_id;
      failure.status = WY_ERR_OUT_OF_MEMORY;
      std::lock_guard<std::mutex> lock(request->queue->mutex);
      if (!request->queue->shutdown) {
        request->queue->results.push_back(std::move(failure));
      }
    } catch (...) {
    }
  }
}

// Reads the OS light/dark/high-contrast/reduced-motion preference. SDL3 only
// exposes light/dark/unknown; Win32 adds high contrast, animation policy and
// the high-contrast system colors. No Win32 type reaches the platform or app
// ABI because the result is a value-only PlatformSystemTheme.
PlatformSystemTheme QuerySystemTheme() {
  PlatformSystemTheme theme;
  switch (SDL_GetSystemTheme()) {
    case SDL_SYSTEM_THEME_DARK:
      theme.color_scheme = WY_COLOR_SCHEME_DARK;
      break;
    case SDL_SYSTEM_THEME_LIGHT:
    case SDL_SYSTEM_THEME_UNKNOWN:
    default:
      // SDL3 reports UNKNOWN when the desktop exposes no color-scheme
      // preference (for example WSLg or an X11 session without the settings
      // portal). This adapter still owns a theme route, and the public
      // contract reserves UNKNOWN for adapters without one; use the
      // browser-like light default until the OS reports a preference.
      theme.color_scheme = WY_COLOR_SCHEME_LIGHT;
      break;
  }
#if defined(_WIN32)
  HIGHCONTRASTW high_contrast = {};
  high_contrast.cbSize = sizeof(high_contrast);
  if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(high_contrast), &high_contrast, 0) &&
      (high_contrast.dwFlags & HCF_HIGHCONTRASTON) != 0) {
    theme.flags |= WY_SYSTEM_THEME_HIGH_CONTRAST;
  }
  BOOL animations_enabled = TRUE;
  if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations_enabled, 0) &&
      animations_enabled == FALSE) {
    theme.flags |= WY_SYSTEM_THEME_REDUCED_MOTION;
  }
  if ((theme.flags & WY_SYSTEM_THEME_HIGH_CONTRAST) != 0) {
    const COLORREF accent = GetSysColor(COLOR_HIGHLIGHT);
    const COLORREF background = GetSysColor(COLOR_WINDOW);
    const COLORREF surface = GetSysColor(COLOR_BTNFACE);
    const COLORREF text = GetSysColor(COLOR_WINDOWTEXT);
    theme.accent = wy_color{GetRValue(accent), GetGValue(accent), GetBValue(accent), 255};
    theme.background =
        wy_color{GetRValue(background), GetGValue(background), GetBValue(background), 255};
    theme.surface = wy_color{GetRValue(surface), GetGValue(surface), GetBValue(surface), 255};
    theme.text = wy_color{GetRValue(text), GetGValue(text), GetBValue(text), 255};
    theme.flags |= WY_SYSTEM_THEME_SYSTEM_COLORS;
  }
#endif
  return theme;
}

bool SameSystemTheme(const PlatformSystemTheme& left, const PlatformSystemTheme& right) {
  return left.color_scheme == right.color_scheme && left.flags == right.flags &&
         left.accent.r == right.accent.r && left.accent.g == right.accent.g &&
         left.accent.b == right.accent.b && left.background.r == right.background.r &&
         left.background.g == right.background.g && left.background.b == right.background.b &&
         left.surface.r == right.surface.r && left.surface.g == right.surface.g &&
         left.surface.b == right.surface.b && left.text.r == right.text.r &&
         left.text.g == right.text.g && left.text.b == right.text.b;
}

bool NormalizeEvent(const SDL_Event& native, PlatformEvent* out);

bool PopQueuedEventLocked(SDL_WindowID filter_id, PlatformEvent* out) {
  for (auto it = EventQueue().begin(); it != EventQueue().end(); ++it) {
    if (filter_id != 0 && it->window_id != 0 && it->window_id != filter_id) {
      continue;
    }
    *out = std::move(it->event);
    EventQueue().erase(it);
    return true;
  }
  return false;
}

bool HasQueuedEventLocked(SDL_WindowID filter_id) {
  for (const QueuedEvent& queued : EventQueue()) {
    if (filter_id == 0 || queued.window_id == 0 || queued.window_id == filter_id) {
      return true;
    }
  }
  return false;
}

// Reserved custom event type used to wake SDL_WaitEventTimeout when a native
// platform notification (for example WM_SETTINGCHANGE) needs owner-thread
// servicing. Allocated once per process from SDL's user event range.
Uint32 PlatformWakeEventType() {
  static const Uint32 type = SDL_RegisterEvents(1);
  return type;
}

#if defined(_WIN32)
constexpr UINT_PTR kThemeSubclassId = 2;
#endif

struct WindowChromeState {
  bool custom = false;
  bool resizable = true;
  wy_window_chrome_metrics metrics = {};
};

wy_window_chrome_metrics DefaultChromeMetrics() {
  wy_window_chrome_metrics metrics = {};
  wy_window_chrome_metrics_init(&metrics);
  return metrics;
}

class Sdl3PlatformAdapter final : public PlatformAdapter {
 public:
  const char* id() const override { return android::SdlTargetIdentityFor(IsAndroidTarget()).id; }
  PlatformKind kind() const override {
    return android::SdlTargetIdentityFor(IsAndroidTarget()).kind;
  }
  bool available() const override { return true; }

  bool window_coordinates_are_pixels() const override {
#if defined(__ANDROID__)
    // SDL3's Android backend reports SDL_GetWindowSize/SDL_GetWindowSizeInPixels
    // in the same native surface-pixel space and exposes density separately as
    // display content scale. Core therefore maps event pixels through display
    // scale exactly like the Windows pixel-coordinate contract.
    return android::AndroidPlatformPolicyForTarget().window_coordinates_are_pixels;
#elif defined(_WIN32)
    // SDL3's Windows backend keeps SDL_GetWindowSize and
    // SDL_GetWindowSizeInPixels in the same physical-pixel space; it does not
    // expose a separate logical coordinate space. The core therefore creates
    // the native window at logical * display scale and maps events back.
    return true;
#else
    // macOS and X11/Wayland SDL backends expose logical window coordinates and
    // a separate high-density pixel size.
    return false;
#endif
  }

  bool initialize() override {
    if (initialized_) {
      return true;
    }
    if (!dialog_queue_ || dialog_queue_->shutdown) {
      dialog_queue_ = std::make_shared<SdlDialogQueue>();
    }
    EnsureProcessDpiAwareness();
#if defined(__ANDROID__)
    if (android::AndroidPlatformPolicyForTarget().trap_back_button) {
      // Keep the system back gesture/button in the SDL key stream so it reaches
      // the app as Escape instead of finishing the Activity unsolicited.
      SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    }
#endif
    initialized_ = SDL_InitSubSystem(SDL_INIT_VIDEO);
    if (initialized_) {
      system_theme_cache_ = QuerySystemTheme();
      system_theme_valid_ = true;
      last_theme_poll_ms_ = SDL_GetTicks();
      theme_refresh_pending_.store(false, std::memory_order_relaxed);
      wake_pending_.store(false, std::memory_order_relaxed);
      theme_hooked_windows_ = 0;
      wake_event_type_.store(PlatformWakeEventType(), std::memory_order_release);
      owner_thread_ = std::this_thread::get_id();
      event_watch_registered_ = SDL_AddEventWatch(&Sdl3PlatformAdapter::SdlEventWatch, this);
      if (!event_watch_registered_) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        initialized_ = false;
        return false;
      }
    }
    return initialized_;
  }

  void shutdown() override {
    if (!initialized_) {
      return;
    }
    if (event_watch_registered_) {
      SDL_RemoveEventWatch(&Sdl3PlatformAdapter::SdlEventWatch, this);
      event_watch_registered_ = false;
    }
#if defined(_WIN32)
    for (SDL_Window* window : windows_) {
      RemoveThemeSubclass(window);
    }
    theme_hooked_windows_ = 0;
#endif
    live_resize_.clear();
    if (dialog_queue_) {
      std::lock_guard<std::mutex> lock(dialog_queue_->mutex);
      dialog_queue_->shutdown = true;
      dialog_queue_->results.clear();
    }
    for (auto& entry : software_present_) {
      ReleaseSoftwareSource(entry.second);
    }
    software_present_.clear();
    high_dpi_windows_.clear();
    minimized_states_.clear();
#if defined(_WIN32)
    windows_ime_fonts_.clear();
#endif
    for (auto& entry : cursors_) {
      if (entry.second != nullptr) {
        SDL_DestroyCursor(entry.second);
      }
    }
    cursors_.clear();
    system_theme_valid_ = false;
    theme_refresh_pending_.store(false, std::memory_order_relaxed);
    wake_pending_.store(false, std::memory_order_relaxed);
    wake_event_type_.store(0, std::memory_order_release);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    initialized_ = false;
  }

  void* create_window(const PlatformWindowDesc& desc) override {
    if (!initialized_) {
      return nullptr;
    }
    SDL_WindowFlags flags = 0;
    if (desc.resizable) {
      flags |= SDL_WINDOW_RESIZABLE;
    }
    if (desc.high_dpi) {
      flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
    }
    if (desc.hidden) {
      flags |= SDL_WINDOW_HIDDEN;
    }
    if (desc.fullscreen) {
      flags |= SDL_WINDOW_FULLSCREEN;
    }
    if (desc.custom_chrome) {
      flags |= SDL_WINDOW_BORDERLESS;
    }
    const int width = desc.width > 0 ? desc.width : 800;
    const int height = desc.height > 0 ? desc.height : 600;
    SDL_Window* window =
        SDL_CreateWindow(desc.title != nullptr ? desc.title : "wenyi", width, height, flags);
    if (window == nullptr) {
      return nullptr;
    }
    if (desc.parent != nullptr) {
      SDL_SetWindowParent(window, static_cast<SDL_Window*>(desc.parent));
      if (desc.modal) {
        SDL_SetWindowModal(window, true);
      }
    }
    if (desc.positioned) {
      SDL_SetWindowPosition(window, desc.x, desc.y);
    } else {
      SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
    WindowChromeState chrome;
    chrome.custom = desc.custom_chrome;
    chrome.resizable = desc.resizable;
    chrome.metrics = DefaultChromeMetrics();
    chrome_.insert_or_assign(window, chrome);
    if (desc.custom_chrome) {
      ApplyWindowsCustomChrome(window, true);
      SDL_SetWindowHitTest(window, &Sdl3PlatformAdapter::ChromeHitTestCallback, this);
    }
    auto [software_state, inserted] = software_present_.try_emplace(window);
    if (!inserted) {
      ReleaseSoftwareSource(software_state->second);
      software_state->second = SoftwarePresentState{};
    }
    software_state->second.present_mode = desc.present_mode;
    high_dpi_windows_.insert_or_assign(window, desc.high_dpi);
    minimized_states_.insert_or_assign(window, WindowMinimizedState{});
#if defined(_WIN32)
    InstallThemeSubclass(window);
#endif
    windows_.push_back(window);
    return window;
  }

  void destroy_window(void* window) override {
    if (window == nullptr) {
      return;
    }
    auto* sdl_window = static_cast<SDL_Window*>(window);
    live_resize_.erase(SDL_GetWindowID(sdl_window));
    auto chrome = chrome_.find(sdl_window);
    if (chrome != chrome_.end() && chrome->second.custom) {
      ApplyWindowsCustomChrome(sdl_window, false);
      SDL_SetWindowHitTest(sdl_window, nullptr, nullptr);
    }
    chrome_.erase(sdl_window);
    auto software_state = software_present_.find(sdl_window);
    if (software_state != software_present_.end()) {
      ReleaseSoftwareSource(software_state->second);
      software_present_.erase(software_state);
    }
    high_dpi_windows_.erase(sdl_window);
    minimized_states_.erase(sdl_window);
    for (auto it = windows_.begin(); it != windows_.end(); ++it) {
      if (*it == sdl_window) {
        windows_.erase(it);
        break;
      }
    }
    {
      const SDL_WindowID id = SDL_GetWindowID(sdl_window);
      std::lock_guard<std::mutex> lock(EventQueueMutex());
      LastPointerPositions().erase(static_cast<uint64_t>(id));
      std::deque<QueuedEvent>& queue = EventQueue();
      for (auto it = queue.begin(); it != queue.end();) {
        if (it->window_id == static_cast<uint64_t>(id)) {
          it = queue.erase(it);
        } else {
          ++it;
        }
      }
    }
#if defined(_WIN32)
    RemoveThemeSubclass(sdl_window);
    windows_ime_fonts_.erase(sdl_window);
#endif
    SDL_DestroyWindow(sdl_window);
  }

  void set_window_title(void* window, const char* title) override {
    if (window != nullptr) {
      SDL_SetWindowTitle(static_cast<SDL_Window*>(window), title != nullptr ? title : "");
    }
  }

  bool custom_chrome_available() const override {
#if defined(__ANDROID__)
    return android::AndroidPlatformPolicyForTarget().custom_chrome;
#else
    return true;
#endif
  }
  bool window_parenting_available() const override {
#if defined(__ANDROID__)
    return android::AndroidPlatformPolicyForTarget().window_parenting;
#else
    return true;
#endif
  }
  bool window_modal_available() const override {
#if defined(__ANDROID__)
    return android::AndroidPlatformPolicyForTarget().window_modal;
#else
    return true;
#endif
  }

  static SDL_HitTestResult SDLCALL ChromeHitTestCallback(SDL_Window* window, const SDL_Point* area,
                                                         void* data) {
    auto* self = static_cast<Sdl3PlatformAdapter*>(data);
    return self != nullptr ? self->HitTestChrome(window, area) : SDL_HITTEST_NORMAL;
  }

  SDL_HitTestResult HitTestChrome(SDL_Window* window, const SDL_Point* area) {
    auto chrome = chrome_.find(window);
    if (chrome == chrome_.end() || !chrome->second.custom || area == nullptr) {
      return SDL_HITTEST_NORMAL;
    }
    int width = 0;
    int height = 0;
    if (!SDL_GetWindowSize(window, &width, &height) || width <= 0 || height <= 0) {
      return SDL_HITTEST_NORMAL;
    }
    float scale = window_coordinates_are_pixels() ? SDL_GetWindowDisplayScale(window) : 1.0f;
    if (!(scale > 0.0f)) {
      scale = 1.0f;
    }
    wy_window_chrome_metrics metrics = chrome->second.metrics;
    metrics.titlebar_height *= scale;
    metrics.caption_button_width *= scale;
    metrics.resize_border *= scale;
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    const bool maximized = (flags & SDL_WINDOW_MAXIMIZED) != 0;
    const bool fullscreen = (flags & SDL_WINDOW_FULLSCREEN) != 0;
    const wy_window_chrome_region region = wenyi::HitTestChrome(
        metrics, static_cast<float>(width), static_cast<float>(height), static_cast<float>(area->x),
        static_cast<float>(area->y), maximized, fullscreen, chrome->second.resizable);
    switch (region) {
      case WY_WINDOW_CHROME_DRAG:
        return SDL_HITTEST_DRAGGABLE;
      case WY_WINDOW_CHROME_RESIZE_LEFT:
        return SDL_HITTEST_RESIZE_LEFT;
      case WY_WINDOW_CHROME_RESIZE_TOP:
        return SDL_HITTEST_RESIZE_TOP;
      case WY_WINDOW_CHROME_RESIZE_RIGHT:
        return SDL_HITTEST_RESIZE_RIGHT;
      case WY_WINDOW_CHROME_RESIZE_BOTTOM:
        return SDL_HITTEST_RESIZE_BOTTOM;
      case WY_WINDOW_CHROME_RESIZE_TOPLEFT:
        return SDL_HITTEST_RESIZE_TOPLEFT;
      case WY_WINDOW_CHROME_RESIZE_TOPRIGHT:
        return SDL_HITTEST_RESIZE_TOPRIGHT;
      case WY_WINDOW_CHROME_RESIZE_BOTTOMLEFT:
        return SDL_HITTEST_RESIZE_BOTTOMLEFT;
      case WY_WINDOW_CHROME_RESIZE_BOTTOMRIGHT:
        return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
      default:
        return SDL_HITTEST_NORMAL;
    }
  }

  bool set_custom_chrome(void* window, bool enabled) override {
    if (!initialized_ || window == nullptr) {
      return false;
    }
    auto* sdl_window = static_cast<SDL_Window*>(window);
    WindowChromeState& state = chrome_[sdl_window];
    state.custom = enabled;
    if (!SDL_SetWindowBordered(sdl_window, enabled ? false : true)) {
      return false;
    }
    ApplyWindowsCustomChrome(sdl_window, enabled);
    if (enabled) {
      SDL_SetWindowHitTest(sdl_window, &Sdl3PlatformAdapter::ChromeHitTestCallback, this);
    } else {
      SDL_SetWindowHitTest(sdl_window, nullptr, nullptr);
    }
    SDL_SyncWindow(sdl_window);
    return true;
  }

  bool set_chrome_metrics(void* window, const wy_window_chrome_metrics& metrics) override {
    if (!initialized_ || window == nullptr) {
      return false;
    }
    WindowChromeState& state = chrome_[static_cast<SDL_Window*>(window)];
    state.metrics = metrics;
    return state.custom;
  }

  bool begin_window_drag(void* window) override {
#if defined(_WIN32)
    HWND hwnd = WindowHwnd(static_cast<SDL_Window*>(window));
    if (hwnd == nullptr) {
      return false;
    }
    ReleaseCapture();
    SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
    return true;
#else
    (void)window;
    return false;
#endif
  }

  bool show_system_menu(void* window, int32_t x, int32_t y) override {
    return window != nullptr && SDL_ShowWindowSystemMenu(static_cast<SDL_Window*>(window), x, y);
  }

  bool window_backdrop_capabilities(void* window, uint32_t* out_flags) override {
    (void)window;
    if (out_flags == nullptr) {
      return false;
    }
#if defined(_WIN32)
    *out_flags = WY_WINDOW_BACKDROP_BLUR;
    return true;
#else
    *out_flags = 0;
    return false;
#endif
  }

  bool set_window_backdrop(void* window, const wy_window_backdrop_desc& desc,
                           uint32_t* out_active_flags) override {
    if (window == nullptr || out_active_flags == nullptr) {
      return false;
    }
#if defined(_WIN32)
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif
    HWND hwnd = WindowHwnd(static_cast<SDL_Window*>(window));
    if (hwnd == nullptr) {
      return false;
    }
    const int type = (desc.flags & WY_WINDOW_BACKDROP_BLUR) != 0 ? 3 : 1; /* acrylic / none */
    if (FAILED(DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &type, sizeof(type)))) {
      return false;
    }
    *out_active_flags = type == 1 ? 0u : static_cast<uint32_t>(WY_WINDOW_BACKDROP_BLUR);
    return true;
#else
    (void)desc;
    *out_active_flags = 0;
    return false;
#endif
  }

  bool window_focused(void* window) const override {
    return window != nullptr &&
           (SDL_GetWindowFlags(static_cast<SDL_Window*>(window)) & SDL_WINDOW_INPUT_FOCUS) != 0;
  }

  bool focus_window(void* window) override {
    if (window == nullptr) {
      return false;
    }
    return SDL_RaiseWindow(static_cast<SDL_Window*>(window));
  }

  bool raise_window(void* window) override {
    if (window == nullptr) {
      return false;
    }
    return SDL_RaiseWindow(static_cast<SDL_Window*>(window));
  }

  bool set_window_parent(void* window, void* parent) override {
    if (window == nullptr) {
      return false;
    }
    return SDL_SetWindowParent(static_cast<SDL_Window*>(window), static_cast<SDL_Window*>(parent));
  }

  bool set_window_modal(void* window, bool modal) override {
    if (window == nullptr) {
      return false;
    }
    return SDL_SetWindowModal(static_cast<SDL_Window*>(window), modal);
  }

  bool window_surface(void* window, PlatformSurface* out) override {
    if (window == nullptr || out == nullptr) {
      return false;
    }
    PlatformDpi dpi;
    if (!window_dpi(window, &dpi)) {
      return false;
    }
    out->window = window;
    out->display = nullptr;
    out->width = dpi.pixel_width;
    out->height = dpi.pixel_height;
    out->scale = dpi.scale;
    auto it = software_present_.find(static_cast<SDL_Window*>(window));
    out->present_mode =
        it == software_present_.end() ? WY_PRESENT_MODE_DEFAULT : it->second.present_mode;
    return true;
  }

  bool window_dpi(void* window, PlatformDpi* out) override {
    if (window == nullptr || out == nullptr) {
      return false;
    }
    int width = 0;
    int height = 0;
    if (!SDL_GetWindowSizeInPixels(static_cast<SDL_Window*>(window), &width, &height)) {
      return false;
    }
    int logical_width = 0;
    int logical_height = 0;
    if (!SDL_GetWindowSize(static_cast<SDL_Window*>(window), &logical_width, &logical_height)) {
      return false;
    }
    float scale = SDL_GetWindowDisplayScale(static_cast<SDL_Window*>(window));
    if (!(scale > 0.0f)) {
      scale = 1.0f;
    }
    auto high_dpi = high_dpi_windows_.find(static_cast<SDL_Window*>(window));
    if (high_dpi != high_dpi_windows_.end() && high_dpi->second && scale > 0.0f) {
      // SDL3's Windows backend reports window size in physical pixels. Report
      // the logical client size to the platform ABI while preserving the
      // independent native pixel size.
      logical_width = std::max(1, static_cast<int>(std::lround(static_cast<float>(width) / scale)));
      logical_height =
          std::max(1, static_cast<int>(std::lround(static_cast<float>(height) / scale)));
    }
    out->scale = scale;
    out->pixel_width = width;
    out->pixel_height = height;
    out->logical_width = logical_width;
    out->logical_height = logical_height;
    return true;
  }

  bool window_content_insets(void* window, PlatformInsets* out) override {
    if (!initialized_ || window == nullptr || out == nullptr) {
      return false;
    }
    *out = {};
#if defined(__ANDROID__)
    auto* sdl_window = static_cast<SDL_Window*>(window);
    int width = 0;
    int height = 0;
    if (!SDL_GetWindowSizeInPixels(sdl_window, &width, &height) || width <= 0 || height <= 0) {
      return false;
    }
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
    int ime_bottom = 0;
    if (AndroidQueryContentInsets(&left, &top, &right, &bottom, &ime_bottom)) {
      out->left = std::clamp(static_cast<float>(left), 0.0f, static_cast<float>(width));
      out->top = std::clamp(static_cast<float>(top), 0.0f, static_cast<float>(height));
      out->right = std::clamp(static_cast<float>(right), 0.0f, static_cast<float>(width));
      out->bottom = std::clamp(static_cast<float>(std::max(bottom, ime_bottom)), 0.0f,
                               static_cast<float>(height));
      return true;
    }
    SDL_Rect safe = {};
    if (SDL_GetWindowSafeArea(sdl_window, &safe) && safe.w > 0 && safe.h > 0) {
      const float right_margin = static_cast<float>(width - (safe.x + safe.w));
      const float bottom_margin = static_cast<float>(height - (safe.y + safe.h));
      out->left = std::clamp(static_cast<float>(safe.x), 0.0f, static_cast<float>(width));
      out->top = std::clamp(static_cast<float>(safe.y), 0.0f, static_cast<float>(height));
      out->right = std::clamp(right_margin, 0.0f, static_cast<float>(width));
      out->bottom = std::clamp(bottom_margin, 0.0f, static_cast<float>(height));
      return true;
    }
    return false;
#else
    (void)window;
    return false;
#endif
  }

  bool window_minimized(void* window) override {
    if (window == nullptr) {
      return false;
    }
    auto* sdl_window = static_cast<SDL_Window*>(window);
    const auto state = minimized_states_.find(sdl_window);
    if (state != minimized_states_.end() && state->second.overridden) {
      return state->second.minimized;
    }
    return (SDL_GetWindowFlags(sdl_window) & SDL_WINDOW_MINIMIZED) != 0;
  }

  void minimize_window(void* window) override {
    if (window == nullptr) {
      return;
    }
    auto* sdl_window = static_cast<SDL_Window*>(window);
    SDL_MinimizeWindow(sdl_window);
    RecordMinimizeRequest(sdl_window, true);
  }

  void restore_window(void* window) override {
    if (window == nullptr) {
      return;
    }
    auto* sdl_window = static_cast<SDL_Window*>(window);
    SDL_RestoreWindow(sdl_window);
    RecordMinimizeRequest(sdl_window, false);
  }

  void show_window(void* window, bool show) override {
    if (window == nullptr) {
      return;
    }
    if (show) {
      SDL_ShowWindow(static_cast<SDL_Window*>(window));
    } else {
      SDL_HideWindow(static_cast<SDL_Window*>(window));
    }
  }

  void maximize_window(void* window) override {
    if (window == nullptr) {
      return;
    }
    auto* sdl_window = static_cast<SDL_Window*>(window);
    SDL_MaximizeWindow(sdl_window);
    // Maximizing a minimized window restores it on the native platforms;
    // keep the adapter snapshot coherent even when SDL's asynchronous flag
    // update has not arrived yet.
    RecordMinimizeRequest(sdl_window, false);
  }

  void set_fullscreen(void* window, bool fullscreen) override {
    if (window != nullptr) {
      SDL_SetWindowFullscreen(static_cast<SDL_Window*>(window), fullscreen);
    }
  }

  bool resize_window(void* window, int32_t width, int32_t height) override {
    if (window == nullptr || width <= 0 || height <= 0) {
      return false;
    }
    return SDL_SetWindowSize(static_cast<SDL_Window*>(window), width, height);
  }

  bool supports_live_resize() const override {
#if defined(__ANDROID__)
    return android::AndroidPlatformPolicyForTarget().live_resize;
#else
    return true;
#endif
  }

  void set_live_resize_handler(void* window, PlatformLiveResizeFn handler, void* user) override {
    if (!initialized_ || window == nullptr) {
      return;
    }
    const SDL_WindowID id = SDL_GetWindowID(static_cast<SDL_Window*>(window));
    if (id == 0) {
      return;
    }
    if (handler == nullptr) {
      live_resize_.erase(id);
      return;
    }
    try {
      live_resize_[id] = LiveResizeTarget{handler, user};
    } catch (...) {
      // A missing live handler falls back to normal event polling.
    }
  }

  // SDL invokes event watches from SDL_PushEvent, which on Windows happens
  // synchronously from the OS window procedure even while SDL_PumpEvents is
  // blocked inside the modal move/resize loop. Triggering the core handler
  // here keeps layout/commit/present live during an interactive drag instead
  // of waiting for the modal loop to exit.
  static bool SDLCALL SdlEventWatch(void* userdata, SDL_Event* event) {
    auto* self = static_cast<Sdl3PlatformAdapter*>(userdata);
    if (self != nullptr) {
      self->OnSdlEvent(event);
    }
    return true;
  }

  bool software_present_available() const override { return true; }

  bool present_mode_supported(void* window, int32_t present_mode) const override {
    if (present_mode == WY_PRESENT_MODE_DEFAULT) {
      return true;
    }
    if (present_mode != WY_PRESENT_MODE_VSYNC && present_mode != WY_PRESENT_MODE_IMMEDIATE) {
      // The SDL window-surface blit path has no replace-pending-image
      // behavior; claiming MAILBOX would be a silent behavior change.
      return false;
    }
    if (window == nullptr) {
      return false;
    }
    SDL_Window* sdl_window = static_cast<SDL_Window*>(window);
    if (SDL_GetWindowSurface(sdl_window) == nullptr) {
      return false;
    }
    int current = 0;
    return SDL_GetWindowSurfaceVSync(sdl_window, &current);
  }

  bool present_software(void* native_window, const uint8_t* pixels, int32_t width, int32_t height,
                        int32_t stride) override {
    if (!initialized_ || native_window == nullptr || pixels == nullptr || width <= 0 ||
        height <= 0 || stride < width * 4) {
      return false;
    }
    auto* window = static_cast<SDL_Window*>(native_window);
    SDL_Surface* target = AcquireWindowSurface(window);
    if (target == nullptr) {
      return false;
    }
    return PresentSoftwareSurface(window, target, FindSoftwarePresentState(window), pixels, width,
                                  height, stride);
  }

  bool present_software_rects(void* native_window, const uint8_t* pixels, int32_t width,
                              int32_t height, int32_t stride, const wy_rect* rects,
                              uint32_t count) override {
    if (rects == nullptr || count == 0) {
      return true;
    }
    if (!initialized_ || native_window == nullptr || pixels == nullptr || width <= 0 ||
        height <= 0 || stride < width * 4) {
      return false;
    }
    auto* window = static_cast<SDL_Window*>(native_window);
    SDL_Surface* target = AcquireWindowSurface(window);
    if (target == nullptr) {
      return false;
    }
    SoftwarePresentState* state = FindSoftwarePresentState(window);
    // Scaled output still needs the full surface path; partial source rects do
    // not map linearly to the scaled destination without extra clipping work.
    if (target->w != width || target->h != height) {
      return PresentSoftwareSurface(window, target, state, pixels, width, height, stride);
    }
    SDL_Surface* source = AcquireSoftwareSource(state, pixels, width, height, stride);
    if (source == nullptr) {
      return false;
    }
    std::vector<SDL_Rect> local_dirty;
    std::vector<SDL_Rect>& dirty = state != nullptr ? state->dirty_rects : local_dirty;
    dirty.clear();
    if (dirty.capacity() < count) {
      dirty.reserve(count);
    }
    for (uint32_t index = 0; index < count; ++index) {
      const wy_rect& rect = rects[index];
      if (!(rect.w > 0.0f) || !(rect.h > 0.0f)) {
        continue;
      }
      const int left = std::max(0, static_cast<int>(std::floor(rect.x)));
      const int top = std::max(0, static_cast<int>(std::floor(rect.y)));
      const int right = std::min(width, static_cast<int>(std::ceil(rect.x + rect.w)));
      const int bottom = std::min(height, static_cast<int>(std::ceil(rect.y + rect.h)));
      if (left >= right || top >= bottom) {
        continue;
      }
      SDL_Rect dirty_rect{left, top, right - left, bottom - top};
      if (SDL_BlitSurface(source, &dirty_rect, target, &dirty_rect)) {
        dirty.push_back(dirty_rect);
      }
    }
    if (state == nullptr) {
      SDL_DestroySurface(source);
    }
    if (dirty.empty()) {
      return true;
    }
    return SDL_UpdateWindowSurfaceRects(window, dirty.data(), static_cast<int>(dirty.size()));
  }

  uint32_t window_count() const override { return static_cast<uint32_t>(windows_.size()); }

  void* window_at(uint32_t index) const override {
    return index < windows_.size() ? windows_[index] : nullptr;
  }

  bool set_cursor(void* window, int32_t shape) override {
    if (!initialized_ || window == nullptr) {
      return false;
    }
#if defined(__ANDROID__)
    (void)shape;
    return android::AndroidPlatformPolicyForTarget().cursor;
#else
    if (shape == WY_CURSOR_HIDDEN) {
      SDL_HideCursor();
      return true;
    }
    SDL_ShowCursor();
    SDL_SystemCursor system_cursor = SDL_SYSTEM_CURSOR_DEFAULT;
    switch (shape) {
      case WY_CURSOR_AUTO:
      case WY_CURSOR_ARROW:
        system_cursor = SDL_SYSTEM_CURSOR_DEFAULT;
        break;
      case WY_CURSOR_IBEAM:
        system_cursor = SDL_SYSTEM_CURSOR_TEXT;
        break;
      case WY_CURSOR_HAND:
        system_cursor = SDL_SYSTEM_CURSOR_POINTER;
        break;
      case WY_CURSOR_CROSSHAIR:
        system_cursor = SDL_SYSTEM_CURSOR_CROSSHAIR;
        break;
      case WY_CURSOR_RESIZE_HORIZONTAL:
        system_cursor = SDL_SYSTEM_CURSOR_EW_RESIZE;
        break;
      case WY_CURSOR_RESIZE_VERTICAL:
        system_cursor = SDL_SYSTEM_CURSOR_NS_RESIZE;
        break;
      case WY_CURSOR_MOVE:
        system_cursor = SDL_SYSTEM_CURSOR_MOVE;
        break;
      case WY_CURSOR_NOT_ALLOWED:
        system_cursor = SDL_SYSTEM_CURSOR_NOT_ALLOWED;
        break;
      default:
        return false;
    }
    SDL_Cursor*& cursor = cursors_[system_cursor];
    if (cursor == nullptr) {
      cursor = SDL_CreateSystemCursor(system_cursor);
    }
    if (cursor == nullptr) {
      return false;
    }
    return SDL_SetCursor(cursor);
#endif
  }

  bool set_pointer_capture(void* window, bool capture) override {
    if (!initialized_ || window == nullptr) {
      return false;
    }
#if defined(__ANDROID__)
    (void)capture;
    return android::AndroidPlatformPolicyForTarget().pointer_capture;
#else
    return SDL_SetWindowMouseGrab(static_cast<SDL_Window*>(window), capture);
#endif
  }

  uint32_t input_capabilities() const override {
#if defined(__ANDROID__)
    return android::AndroidPlatformPolicyForTarget().input_capabilities;
#else
    return WY_INPUT_CAP_POINTER | WY_INPUT_CAP_MULTI_POINTER | WY_INPUT_CAP_PRESSURE |
           WY_INPUT_CAP_TOUCH | WY_INPUT_CAP_PEN | WY_INPUT_CAP_GESTURE | WY_INPUT_CAP_CURSOR |
           WY_INPUT_CAP_POINTER_CAPTURE;
#endif
  }

  uint32_t service_capabilities() const override {
#if defined(__ANDROID__)
    return android::AndroidPlatformPolicyForTarget().service_capabilities;
#else
    return WY_SERVICE_CAP_CLIPBOARD_TEXT | WY_SERVICE_CAP_DRAG_DROP | WY_SERVICE_CAP_DIALOG_OPEN |
           WY_SERVICE_CAP_DIALOG_SAVE | WY_SERVICE_CAP_DIALOG_MESSAGE | WY_SERVICE_CAP_SYSTEM_THEME;
#endif
  }

  bool system_theme(PlatformSystemTheme* out) const override {
    if (out == nullptr) {
      return false;
    }
    *out = QuerySystemTheme();
    return out->color_scheme != WY_COLOR_SCHEME_UNKNOWN ||
           (out->flags & WY_SYSTEM_THEME_HIGH_CONTRAST) != 0;
  }

  PlatformFontDiscovery discover_fonts() override {
    PlatformFontDiscovery result;
    result.fallback_paths = platform::SystemFontFallbackCandidates();
    return result;
  }

  wy_status clipboard_read_text(std::string* out) override {
    if (out == nullptr) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    char* text = SDL_GetClipboardText();
    if (text == nullptr) {
      return WY_ERR_IO;
    }
    const size_t length = BoundedLength(text, kMaxPlatformStringBytes);
    if (length > kMaxPlatformStringBytes) {
      SDL_free(text);
      return WY_ERR_INVALID_ARGUMENT;
    }
    try {
      out->assign(text, length);
    } catch (...) {
      SDL_free(text);
      return WY_ERR_OUT_OF_MEMORY;
    }
    SDL_free(text);
    return WY_OK;
  }

  wy_status clipboard_write_text(std::string_view text) override {
    if (text.size() > kMaxPlatformStringBytes) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    std::string copy;
    try {
      copy.assign(text);
    } catch (...) {
      return WY_ERR_OUT_OF_MEMORY;
    }
    return SDL_SetClipboardText(copy.c_str()) ? WY_OK : WY_ERR_IO;
  }

  uint64_t open_file_dialog(void* window, const PlatformFileDialogDesc& desc, bool save) override {
    if (!initialized_ || window == nullptr || !dialog_queue_ ||
        desc.filters.size() > kMaxPlatformDialogPaths) {
      return 0;
    }
    auto request = std::unique_ptr<SdlDialogRequest>(new (std::nothrow) SdlDialogRequest());
    if (!request) {
      return 0;
    }
    request->queue = dialog_queue_;
    request->request_id = dialog_request_id_++;
    if (request->request_id == 0) {
      request->request_id = dialog_request_id_++;
    }
    try {
      request->default_location = desc.default_location;
      request->filter_names.resize(desc.filters.size());
      request->filter_patterns.resize(desc.filters.size());
      request->filters.resize(desc.filters.size());
      for (size_t index = 0; index < desc.filters.size(); ++index) {
        request->filter_names[index] = desc.filters[index].name;
        request->filter_patterns[index] = Sdl3DialogFilterPattern(desc.filters[index].pattern);
        request->filters[index].name = request->filter_names[index].c_str();
        request->filters[index].pattern = request->filter_patterns[index].c_str();
      }
    } catch (...) {
      return 0;
    }
    auto* sdl_window = static_cast<SDL_Window*>(window);
    const char* location =
        request->default_location.empty() ? nullptr : request->default_location.c_str();
    const uint64_t request_id = request->request_id;
    if (save) {
      SDL_ShowSaveFileDialog(&SdlFileDialogCallback, request.get(), sdl_window,
                             request->filters.empty() ? nullptr : request->filters.data(),
                             static_cast<int>(request->filters.size()), location);
    } else {
      SDL_ShowOpenFileDialog(&SdlFileDialogCallback, request.get(), sdl_window,
                             request->filters.empty() ? nullptr : request->filters.data(),
                             static_cast<int>(request->filters.size()), location,
                             desc.allow_multiple);
    }
    request.release();
    return request_id;
  }

  bool poll_file_dialog(PlatformFileDialogResult* out) override {
    if (out == nullptr || !dialog_queue_) {
      return false;
    }
    std::lock_guard<std::mutex> lock(dialog_queue_->mutex);
    if (dialog_queue_->results.empty()) {
      return false;
    }
    *out = std::move(dialog_queue_->results.front());
    dialog_queue_->results.pop_front();
    return true;
  }

  wy_status show_message_dialog(void* window, const PlatformMessageDialogDesc& desc,
                                int32_t* out_button) override {
    if (!initialized_ || window == nullptr || out_button == nullptr) {
      return WY_ERR_UNSUPPORTED;
    }
    std::vector<std::string> labels;
    std::vector<SDL_MessageBoxButtonData> buttons;
    try {
      labels = desc.buttons;
      if (labels.empty()) {
        labels.emplace_back("OK");
      }
      if (labels.size() > kMaxPlatformDialogPaths) {
        return WY_ERR_INVALID_ARGUMENT;
      }
      buttons.resize(labels.size());
      for (size_t index = 0; index < labels.size(); ++index) {
        SDL_MessageBoxButtonData& button = buttons[index];
        button.flags = 0;
        const int32_t index32 = static_cast<int32_t>(index);
        if (index32 == desc.default_button) {
          button.flags |= SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT;
        }
        if (index32 == desc.cancel_button) {
          button.flags |= SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT;
        }
        button.buttonID = index32;
        button.text = labels[index].c_str();
      }
    } catch (...) {
      return WY_ERR_OUT_OF_MEMORY;
    }
    SDL_MessageBoxData data = {};
    data.flags = SDL_MESSAGEBOX_BUTTONS_LEFT_TO_RIGHT;
    if ((desc.flags & WY_MESSAGE_DIALOG_ERROR) != 0) {
      data.flags |= SDL_MESSAGEBOX_ERROR;
    } else if ((desc.flags & WY_MESSAGE_DIALOG_WARNING) != 0) {
      data.flags |= SDL_MESSAGEBOX_WARNING;
    } else if ((desc.flags & WY_MESSAGE_DIALOG_INFORMATION) != 0) {
      data.flags |= SDL_MESSAGEBOX_INFORMATION;
    }
    data.window = static_cast<SDL_Window*>(window);
    data.title = desc.title.c_str();
    data.message = desc.message.c_str();
    data.numbuttons = static_cast<int>(buttons.size());
    data.buttons = buttons.data();
    data.colorScheme = nullptr;
    int selected = -1;
    if (!SDL_ShowMessageBox(&data, &selected) || selected < 0 ||
        selected >= static_cast<int>(buttons.size())) {
      return WY_ERR_IO;
    }
    *out_button = selected;
    return WY_OK;
  }

  uint32_t display_count() const override {
    int count = 0;
    SDL_DisplayID* displays = SDL_GetDisplays(&count);
    if (displays != nullptr) {
      SDL_free(displays);
    }
    return count > 0 ? static_cast<uint32_t>(count) : 0;
  }

  bool display_info(uint32_t index, PlatformDisplayInfo* out) const override {
    if (out == nullptr) {
      return false;
    }
    int count = 0;
    SDL_DisplayID* displays = SDL_GetDisplays(&count);
    if (displays == nullptr || index >= static_cast<uint32_t>(count)) {
      if (displays != nullptr) {
        SDL_free(displays);
      }
      return false;
    }
    const SDL_DisplayID display = displays[index];
    SDL_free(displays);
    return FillDisplayInfo(display, out);
  }

  bool window_display(void* window, PlatformDisplayInfo* out) const override {
    if (window == nullptr || out == nullptr) {
      return false;
    }
    const SDL_DisplayID display = SDL_GetDisplayForWindow(static_cast<SDL_Window*>(window));
    return display != 0 && FillDisplayInfo(display, out);
  }

  PlatformAdapter::EventMetrics event_metrics() const override {
    EventMetrics metrics;
    metrics.native_pumps = native_event_pump_count_.load(std::memory_order_relaxed);
    metrics.theme_refreshes = theme_refresh_count_.load(std::memory_order_relaxed);
    metrics.periodic_theme_polls = periodic_theme_poll_count_.load(std::memory_order_relaxed);
    return metrics;
  }

  bool poll_event(void* window, PlatformEvent* out) override {
    if (out == nullptr) {
      return false;
    }
    SDL_Window* filter = static_cast<SDL_Window*>(window);
    const SDL_WindowID filter_id = filter != nullptr ? SDL_GetWindowID(filter) : 0;
    std::lock_guard<std::mutex> lock(EventQueueMutex());
    // Queue-first: normalized events already in the queue are older than any
    // native event that has not been drained yet. Returning one before touching
    // SDL_PumpEvents keeps exact ordering while making a burst drain pump the
    // native queue once instead of once per event.
    if (PopQueuedEventLocked(filter_id, out)) {
      ObserveMinimizeEvent(*out);
      return true;
    }
    if (PumpNativeEventsLocked()) {
      (void)wake_pending_.exchange(false, std::memory_order_acq_rel);
    }
    RefreshSystemThemeLocked();
    if (PopQueuedEventLocked(filter_id, out)) {
      ObserveMinimizeEvent(*out);
      return true;
    }
    return false;
  }

  bool wait_events(void* window, uint32_t timeout_ms) override {
    if (!initialized_ || std::this_thread::get_id() != owner_thread_) {
      return false;
    }
    SDL_Window* filter = static_cast<SDL_Window*>(window);
    const SDL_WindowID filter_id = filter != nullptr ? SDL_GetWindowID(filter) : 0;
    const uint64_t deadline = SDL_GetTicks() + timeout_ms;
    {
      std::lock_guard<std::mutex> lock(EventQueueMutex());
      const bool pumped_wake = PumpNativeEventsLocked();
      if (pumped_wake) {
        (void)wake_pending_.exchange(false, std::memory_order_acq_rel);
      }
      RefreshSystemThemeLocked();
      if (HasQueuedEventLocked(filter_id)) {
        return true;
      }
      if (timeout_ms != 0 && pumped_wake) {
        return true;
      }
      if (timeout_ms != 0 && wake_pending_.exchange(false, std::memory_order_acq_rel)) {
        return true;
      }
    }
    if (timeout_ms == 0) {
      return false;
    }
    for (;;) {
      const uint64_t now = SDL_GetTicks();
      if (now >= deadline) {
        std::lock_guard<std::mutex> lock(EventQueueMutex());
        RefreshSystemThemeLocked();
        if (HasQueuedEventLocked(filter_id)) {
          return true;
        }
        return wake_pending_.exchange(false, std::memory_order_acq_rel) != false;
      }
      const uint64_t remaining = deadline - now;
      const int wait_ms = remaining > 0x7FFFFFFFull ? 0x7FFFFFFF : static_cast<int>(remaining);
      SDL_Event native;
      if (!SDL_WaitEventTimeout(&native, wait_ms)) {
        std::lock_guard<std::mutex> lock(EventQueueMutex());
        RefreshSystemThemeLocked();
        if (HasQueuedEventLocked(filter_id)) {
          return true;
        }
        return wake_pending_.exchange(false, std::memory_order_acq_rel) != false;
      }
      const Uint32 wake_type = wake_event_type_.load(std::memory_order_acquire);
      if (wake_type != 0 && native.type == wake_type) {
        std::lock_guard<std::mutex> lock(EventQueueMutex());
        RefreshSystemThemeLocked();
        (void)wake_pending_.exchange(false, std::memory_order_acq_rel);
        return true;
      }
      std::lock_guard<std::mutex> lock(EventQueueMutex());
      EnqueueNativeEventLocked(native);
      RefreshSystemThemeLocked();
      if (HasQueuedEventLocked(filter_id)) {
        return true;
      }
      if (wake_pending_.exchange(false, std::memory_order_acq_rel)) {
        return true;
      }
    }
  }

  void wake_events() override { SignalWake(); }

  bool start_text_input(void* window, int32_t input_scope, bool secure) override {
    if (!initialized_ || window == nullptr) {
      return false;
    }
    SDL_PropertiesID properties = SDL_CreateProperties();
    if (properties == 0) {
      return false;
    }
    SDL_SetNumberProperty(properties, SDL_PROP_TEXTINPUT_TYPE_NUMBER,
                          static_cast<int32_t>(ToSdlTextInputType(input_scope, secure)));
    const bool ok = SDL_StartTextInputWithProperties(static_cast<SDL_Window*>(window), properties);
    SDL_DestroyProperties(properties);
    return ok;
  }

  void stop_text_input(void* window) override {
    if (window != nullptr) {
      auto* sdl_window = static_cast<SDL_Window*>(window);
#if defined(_WIN32)
      // Restore the platform composition font before SDL disassociates the IME
      // context; stopping input must never leak a component-matched font.
      ApplyWindowsImeFont(sdl_window, 0.0f);
#endif
      SDL_StopTextInput(sdl_window);
    }
  }

  bool text_input_active(void* window) override {
    return window != nullptr && SDL_TextInputActive(static_cast<SDL_Window*>(window));
  }

  bool set_text_input_area(void* window, const PlatformImeRect& rect, int32_t cursor) override {
    if (window == nullptr) {
      return false;
    }
    auto* sdl_window = static_cast<SDL_Window*>(window);
#if defined(_WIN32)
    // Apply the focused input's font before SDL positions the composition and
    // candidate windows so SDL's own font-height query sees the new metrics.
    ApplyWindowsImeFont(sdl_window, rect.font_size);
#endif
    SDL_Rect area{};
    area.x = static_cast<int>(std::lround(rect.x));
    area.y = static_cast<int>(std::lround(rect.y));
    area.w = static_cast<int>(std::lround(rect.width));
    area.h = static_cast<int>(std::lround(rect.height));
    const bool ok = SDL_SetTextInputArea(sdl_window, &area, cursor);
#if defined(_WIN32)
    // SDL 3.4.x Windows uses signed LOGFONTW.lfHeight as font_height when
    // centering ptCurrentPos, which pushes native composition below the input.
    // Re-apply centered IMM geometry using the measured unsigned font height.
    if (ok) {
      (void)ApplyWindowsImeArea(sdl_window, area, cursor);
    }
#endif
    return ok;
  }

  bool a11y_available() const override {
#if defined(__ANDROID__)
    return android::AndroidPlatformPolicyForTarget().a11y_available &&
           android::AndroidAccessibilityBridgeAvailable();
#elif defined(_WIN32)
    return true;
#else
    return false;
#endif
  }

  bool a11y_attach(void* window, ::wy_context* context, void** bridge) override {
#if defined(__ANDROID__)
    (void)window;
    (void)context;
    return android::AndroidAccessibilityBridgeAttach(bridge);
#elif defined(_WIN32)
    if (window == nullptr || context == nullptr || bridge == nullptr) {
      return false;
    }
    SDL_PropertiesID properties = SDL_GetWindowProperties(static_cast<SDL_Window*>(window));
    if (properties == 0) {
      return false;
    }
    auto* hwnd = static_cast<HWND>(
        SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (hwnd == nullptr) {
      return false;
    }
    *bridge = win32::A11yBridgeCreate(hwnd, context);
    return *bridge != nullptr;
#else
    (void)window;
    (void)context;
    (void)bridge;
    return false;
#endif
  }

  void a11y_detach(void* bridge) override {
#if defined(__ANDROID__)
    android::AndroidAccessibilityBridgeDetach(bridge);
#elif defined(_WIN32)
    win32::A11yBridgeDestroy(static_cast<win32::A11yBridge*>(bridge));
#else
    (void)bridge;
#endif
  }

  bool a11y_sync(void* bridge) override {
#if defined(__ANDROID__)
    return android::AndroidAccessibilityBridgeSync(bridge);
#elif defined(_WIN32)
    return win32::A11yBridgeSync(static_cast<win32::A11yBridge*>(bridge));
#else
    (void)bridge;
    return false;
#endif
  }

  void a11y_notify_focus(void* bridge, uint64_t node) override {
#if defined(_WIN32)
    win32::A11yBridgeNotifyFocus(static_cast<win32::A11yBridge*>(bridge),
                                 static_cast<wy_node>(node));
#else
    (void)bridge;
    (void)node;
#endif
  }

  void a11y_notify_structure(void* bridge, uint64_t node) override {
#if defined(_WIN32)
    win32::A11yBridgeNotifyStructure(static_cast<win32::A11yBridge*>(bridge),
                                     static_cast<wy_node>(node),
                                     StructureChangeType_ChildrenInvalidated);
#else
    (void)bridge;
    (void)node;
#endif
  }

  static bool FillDisplayInfo(SDL_DisplayID display, PlatformDisplayInfo* out) {
    if (display == 0 || out == nullptr) {
      return false;
    }
    SDL_Rect bounds = {};
    SDL_Rect work_area = {};
    if (!SDL_GetDisplayBounds(display, &bounds) ||
        !SDL_GetDisplayUsableBounds(display, &work_area)) {
      return false;
    }
    float scale = SDL_GetDisplayContentScale(display);
    if (!(scale > 0.0f)) {
      scale = 1.0f;
    }
    out->display = reinterpret_cast<void*>(static_cast<uintptr_t>(display));
    out->bounds.x = static_cast<float>(bounds.x);
    out->bounds.y = static_cast<float>(bounds.y);
    out->bounds.width = static_cast<float>(bounds.w);
    out->bounds.height = static_cast<float>(bounds.h);
    out->work_area.x = static_cast<float>(work_area.x);
    out->work_area.y = static_cast<float>(work_area.y);
    out->work_area.width = static_cast<float>(work_area.w);
    out->work_area.height = static_cast<float>(work_area.h);
    out->scale = scale;
    out->primary = display == SDL_GetPrimaryDisplay();
    return true;
  }

 private:
  struct WindowMinimizedState {
    // Some SDL backends (X11 without an EWMH window manager, or Wayland)
    // cannot reflect minimize/restore synchronously in SDL_WINDOW_MINIMIZED.
    // Keep the adapter-level result when it diverges from the native flag.
    bool overridden = false;
    bool minimized = false;
    uint64_t state_changed_ns = 0;
  };

  struct SoftwarePresentState {
    int32_t present_mode = WY_PRESENT_MODE_DEFAULT;
    bool vsync_applied = false;
    int applied_vsync = 0;
    const uint8_t* source_pixels = nullptr;
    int32_t source_width = 0;
    int32_t source_height = 0;
    int32_t source_stride = 0;
    SDL_Surface* source_surface = nullptr;
    std::vector<SDL_Rect> dirty_rects;
  };

  struct LiveResizeTarget {
    PlatformLiveResizeFn handler = nullptr;
    void* user = nullptr;
  };

  void EnqueueNativeEventLocked(const SDL_Event& native) {
    QueuedEvent queued;
    queued.window_id = static_cast<uint64_t>(EventWindowId(native));
    queued.event.window_id = queued.window_id;
    queued.event.timestamp_ns = native.common.timestamp;
    if (!NormalizeEvent(native, &queued.event)) {
      return;
    }
    if (queued.event.type == PlatformEventType::kDpiChanged && queued.window_id != 0) {
      SDL_Window* window = SDL_GetWindowFromID(static_cast<SDL_WindowID>(queued.window_id));
      const float scale = window != nullptr ? SDL_GetWindowDisplayScale(window) : 1.0f;
      queued.event.scale = scale > 0.0f ? scale : 1.0f;
    }
    if (queued.event.type == PlatformEventType::kSystemThemeChanged) {
      // Keep the cached snapshot coherent with native theme events so the
      // dedupe scan below does not queue a duplicate when a fallback poll runs.
      theme_refresh_pending_.store(true, std::memory_order_release);
    }
    EventQueue().push_back(std::move(queued));
  }

  bool PumpNativeEventsLocked() {
    native_event_pump_count_.fetch_add(1, std::memory_order_relaxed);
    SDL_PumpEvents();
    const Uint32 wake_type = wake_event_type_.load(std::memory_order_acquire);
    bool saw_wake = false;
    SDL_Event native;
    while (SDL_PeepEvents(&native, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST) == 1) {
      if (wake_type != 0 && native.type == wake_type) {
        saw_wake = true;
        continue;
      }
      EnqueueNativeEventLocked(native);
    }
    return saw_wake;
  }

  // Must be called with EventQueueMutex held. Native WM_SETTINGCHANGE /
  // WM_SYSCOLORCHANGE / WM_THEMECHANGED notifications set theme_refresh_pending_
  // and wake a blocked wait; when the subclasses are installed on Windows the
  // periodic fallback poll is skipped entirely.
  void RefreshSystemThemeLocked() {
    if (!system_theme_valid_) {
      return;
    }
    constexpr uint64_t kThemePollIntervalMs = 250;
    const bool notified = theme_refresh_pending_.exchange(false, std::memory_order_acq_rel);
    const uint64_t now = SDL_GetTicks();
#if defined(_WIN32)
    const bool native_notifications = theme_hooked_windows_ > 0;
#else
    const bool native_notifications = false;
#endif
    if (!notified) {
      if (native_notifications) {
        return;
      }
      if (now - last_theme_poll_ms_ < kThemePollIntervalMs) {
        return;
      }
      last_theme_poll_ms_ = now;
      periodic_theme_poll_count_.fetch_add(1, std::memory_order_relaxed);
    } else {
      last_theme_poll_ms_ = now;
    }
    theme_refresh_count_.fetch_add(1, std::memory_order_relaxed);
    const PlatformSystemTheme observed = QuerySystemTheme();
    if (SameSystemTheme(observed, system_theme_cache_)) {
      return;
    }
    system_theme_cache_ = observed;
    for (const QueuedEvent& queued : EventQueue()) {
      if (queued.event.type == PlatformEventType::kSystemThemeChanged) {
        return;
      }
    }
    QueuedEvent queued;
    queued.event.type = PlatformEventType::kSystemThemeChanged;
    queued.event.timestamp_ns = now * 1000000ull;
    EventQueue().push_back(std::move(queued));
  }

  void SignalWake() {
    const Uint32 type = wake_event_type_.load(std::memory_order_acquire);
    if (type == 0) {
      return;
    }
    if (wake_pending_.exchange(true, std::memory_order_acq_rel)) {
      return;
    }
    SDL_Event event = {};
    event.user.type = type;
    event.user.timestamp = SDL_GetTicksNS();
    event.user.windowID = 0;
    event.user.code = 0;
    // A failed push leaves wake_pending_ set; the next wait observes the flag
    // directly and returns without sleeping.
    (void)SDL_PushEvent(&event);
  }

  void NotifySystemThemeMayHaveChanged() {
    theme_refresh_pending_.store(true, std::memory_order_release);
    SignalWake();
  }

#if defined(_WIN32)
  void InstallThemeSubclass(SDL_Window* window) {
    HWND hwnd = WindowHwnd(window);
    if (hwnd == nullptr) {
      return;
    }
    if (SetWindowSubclass(hwnd, &Sdl3PlatformAdapter::ThemeSubclassProc, kThemeSubclassId,
                          reinterpret_cast<DWORD_PTR>(this))) {
      ++theme_hooked_windows_;
    }
  }

  void RemoveThemeSubclass(SDL_Window* window) {
    HWND hwnd = WindowHwnd(window);
    if (hwnd == nullptr) {
      return;
    }
    if (RemoveWindowSubclass(hwnd, &Sdl3PlatformAdapter::ThemeSubclassProc, kThemeSubclassId)) {
      if (theme_hooked_windows_ > 0) {
        --theme_hooked_windows_;
      }
    }
  }

  // Windows broadcasts WM_SETTINGCHANGE for dark mode, high-contrast and
  // client-area-animation changes, and WM_SYSCOLORCHANGE/WM_THEMECHANGED for
  // system color updates. The window procedure must not query the theme or
  // take the event queue lock because SDL_PumpEvents runs under that lock; the
  // notification only sets an atomic flag and pushes a wake event.
  static LRESULT CALLBACK ThemeSubclassProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam,
                                            UINT_PTR subclass_id, DWORD_PTR ref_data) {
    (void)subclass_id;
    auto* self = reinterpret_cast<Sdl3PlatformAdapter*>(ref_data);
    if (self != nullptr && (message == WM_SETTINGCHANGE || message == WM_SYSCOLORCHANGE ||
                            message == WM_THEMECHANGED)) {
      self->NotifySystemThemeMayHaveChanged();
    }
    return DefSubclassProc(hwnd, message, wparam, lparam);
  }
#endif

  void OnSdlEvent(const SDL_Event* event) {
    if (!initialized_ || !event_watch_registered_ || event == nullptr ||
        std::this_thread::get_id() != owner_thread_ || live_resize_dispatching_) {
      return;
    }
    switch (event->type) {
      case SDL_EVENT_WINDOW_RESIZED:
      case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
      case SDL_EVENT_WINDOW_EXPOSED:
        break;
      default:
        return;
    }
    const auto it = live_resize_.find(event->window.windowID);
    if (it == live_resize_.end() || it->second.handler == nullptr) {
      return;
    }
    const PlatformLiveResizeFn handler = it->second.handler;
    void* user = it->second.user;
    live_resize_dispatching_ = true;
    struct DispatchGuard {
      bool& flag;
      ~DispatchGuard() { flag = false; }
    } guard{live_resize_dispatching_};
    handler(user);
  }

  // Keeps the SDL window surface in step with the live client pixel size.
  // A resize event watch can run before SDL invalidates its cached surface,
  // so verify the target dimensions before presenting into it.
  static SDL_Surface* AcquireWindowSurface(SDL_Window* window) {
    if (window == nullptr) {
      return nullptr;
    }
    int pixel_width = 0;
    int pixel_height = 0;
    if (!SDL_GetWindowSizeInPixels(window, &pixel_width, &pixel_height) || pixel_width <= 0 ||
        pixel_height <= 0) {
      return nullptr;
    }
    SDL_Surface* target = SDL_GetWindowSurface(window);
    if (target != nullptr && (target->w != pixel_width || target->h != pixel_height)) {
      SDL_DestroyWindowSurface(window);
      target = SDL_GetWindowSurface(window);
    }
    return target;
  }

  SoftwarePresentState* FindSoftwarePresentState(SDL_Window* window) {
    auto it = software_present_.find(window);
    return it == software_present_.end() ? nullptr : &it->second;
  }

  static void ReleaseSoftwareSource(SoftwarePresentState& state) {
    if (state.source_surface != nullptr) {
      SDL_DestroySurface(state.source_surface);
      state.source_surface = nullptr;
    }
    state.source_pixels = nullptr;
    state.source_width = 0;
    state.source_height = 0;
    state.source_stride = 0;
  }

  // Wraps the retained RGBA8 frame without copying it. The wrapper only stores
  // the caller's pointer, dimensions and pitch, so it can be reused while those
  // match and is recreated before use whenever the buffer moves or changes
  // shape (resize, scale or context change). Adapter teardown releases it.
  static SDL_Surface* AcquireSoftwareSource(SoftwarePresentState* state, const uint8_t* pixels,
                                            int32_t width, int32_t height, int32_t stride) {
    if (state == nullptr) {
      return SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32,
                                   const_cast<uint8_t*>(pixels), stride);
    }
    if (state->source_surface != nullptr && state->source_pixels == pixels &&
        state->source_width == width && state->source_height == height &&
        state->source_stride == stride) {
      return state->source_surface;
    }
    ReleaseSoftwareSource(*state);
    SDL_Surface* source = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32,
                                                const_cast<uint8_t*>(pixels), stride);
    if (source == nullptr) {
      return nullptr;
    }
    state->source_surface = source;
    state->source_pixels = pixels;
    state->source_width = width;
    state->source_height = height;
    state->source_stride = stride;
    return source;
  }

  bool PresentSoftwareSurface(SDL_Window* window, SDL_Surface* target, SoftwarePresentState* state,
                              const uint8_t* pixels, int32_t width, int32_t height,
                              int32_t stride) {
    const int32_t present_mode = state != nullptr ? state->present_mode : WY_PRESENT_MODE_DEFAULT;
    if (present_mode == WY_PRESENT_MODE_VSYNC || present_mode == WY_PRESENT_MODE_IMMEDIATE) {
      const int desired_vsync = present_mode == WY_PRESENT_MODE_VSYNC ? 1 : 0;
      if (state != nullptr) {
        if (!state->vsync_applied || state->applied_vsync != desired_vsync) {
          if (!SDL_SetWindowSurfaceVSync(window, desired_vsync)) {
            return false;
          }
          state->vsync_applied = true;
          state->applied_vsync = desired_vsync;
        }
      } else if (!SDL_SetWindowSurfaceVSync(window, desired_vsync)) {
        return false;
      }
    }
    // Wrap the retained frame directly. Copying it into a second surface and
    // then scaling it costs a full-frame memcpy plus a blit on every present.
    // At 1:1 use the non-scaling blit; only a DPI/content-scale change needs the
    // scaled path.
    SDL_Surface* source = AcquireSoftwareSource(state, pixels, width, height, stride);
    if (source == nullptr) {
      return false;
    }
    const bool blitted =
        target->w == width && target->h == height
            ? SDL_BlitSurface(source, nullptr, target, nullptr)
            : SDL_BlitSurfaceScaled(source, nullptr, target, nullptr, SDL_SCALEMODE_LINEAR);
    if (state == nullptr) {
      SDL_DestroySurface(source);
    }
    if (!blitted) {
      return false;
    }
    return SDL_UpdateWindowSurface(window);
  }

  void RecordMinimizeRequest(SDL_Window* window, bool minimized) {
    auto& state = minimized_states_[window];
    state.state_changed_ns = SDL_GetTicksNS();
    const bool native = (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0;
    state.minimized = minimized;
    state.overridden = native != minimized;
  }

  void ObserveMinimizeEvent(const PlatformEvent& event) {
    bool minimized = false;
    switch (event.type) {
      case PlatformEventType::kWindowMinimized:
        minimized = true;
        break;
      case PlatformEventType::kWindowRestored:
      case PlatformEventType::kWindowMaximized:
        minimized = false;
        break;
      default:
        return;
    }
    if (event.window_id == 0) {
      return;
    }
    SDL_Window* window = SDL_GetWindowFromID(static_cast<SDL_WindowID>(event.window_id));
    if (window == nullptr) {
      return;
    }
    auto state = minimized_states_.find(window);
    if (state == minimized_states_.end()) {
      return;
    }
    if (event.timestamp_ns != 0 && state->second.state_changed_ns != 0 &&
        event.timestamp_ns <= state->second.state_changed_ns) {
      // Events queued before a programmatic request describe the old state.
      return;
    }
    const bool native = (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0;
    state->second.minimized = minimized;
    state->second.overridden = native != minimized;
  }

  bool initialized_ = false;
  bool event_watch_registered_ = false;
  bool live_resize_dispatching_ = false;
  std::thread::id owner_thread_;
  std::unordered_map<SDL_WindowID, LiveResizeTarget> live_resize_;
  std::unordered_map<SDL_Window*, bool> high_dpi_windows_;
  std::unordered_map<SDL_Window*, SoftwarePresentState> software_present_;
  std::unordered_map<SDL_Window*, WindowChromeState> chrome_;
  std::unordered_map<SDL_Window*, WindowMinimizedState> minimized_states_;
#if defined(_WIN32)
  struct WindowsImeFontState {
    bool has_default_font = false;
    LOGFONTW default_font = {};
    bool override_active = false;
    int applied_height = 0;
  };

  // Positions the native IMM composition and candidate windows inside the
  // requested text input area. SDL 3.4.x passes the signed LOGFONTW.lfHeight
  // directly into its centering math, shifting composition down by roughly a
  // line; this applies the measured unsigned height and centered origin.
  static bool ApplyWindowsImeArea(SDL_Window* window, const SDL_Rect& area, int cursor) {
    HWND hwnd = WindowHwnd(window);
    if (hwnd == nullptr) {
      return false;
    }
    HIMC himc = ImmGetContext(hwnd);
    if (himc == nullptr) {
      return false;
    }
    int font_height = area.h;
    LOGFONTW font = {};
    if (ImmGetCompositionFontW(himc, &font)) {
      const int measured = MeasureWindowsCompositionFontHeight(hwnd, font);
      if (measured > 0) {
        font_height = measured;
      } else if (font.lfHeight != 0) {
        font_height = static_cast<int>(std::abs(font.lfHeight));
      }
    }
    int top = area.y;
    int height = area.h;
    if (font_height > height) {
      top -= (font_height - height) / 2;
      height = font_height;
    }
    const int baseline_y = top + (height - font_height) / 2;
    const LONG right = static_cast<LONG>(area.x) + area.w;
    const LONG bottom = static_cast<LONG>(top) + height;

    COMPOSITIONFORM composition = {};
    composition.dwStyle = CFS_RECT;
    composition.ptCurrentPos.x = area.x + cursor;
    composition.ptCurrentPos.y = baseline_y;
    composition.rcArea.left = area.x;
    composition.rcArea.right = right;
    composition.rcArea.top = top;
    composition.rcArea.bottom = bottom;
    (void)ImmSetCompositionWindow(himc, &composition);

    CANDIDATEFORM candidate = {};
    candidate.dwIndex = 0;
    candidate.dwStyle = CFS_EXCLUDE;
    candidate.ptCurrentPos.x = area.x + cursor;
    candidate.ptCurrentPos.y = top;
    candidate.rcArea.left = area.x;
    candidate.rcArea.right = right;
    candidate.rcArea.top = top;
    candidate.rcArea.bottom = bottom;
    (void)ImmSetCandidateWindow(himc, &candidate);

    ImmReleaseContext(hwnd, himc);
    return true;
  }

  // Maps the mapped window-unit font size to the negative GDI character height
  // used by LOGFONT. Zero means restore the platform default.
  static int RequestedWindowsImeFontHeight(float font_size) {
    if (!std::isfinite(font_size) || !(font_size > 0.0f)) {
      return 0;
    }
    const long long rounded = std::llround(static_cast<double>(font_size));
    return static_cast<int>(
        std::clamp<long long>(rounded, kMinWindowsImeFontHeight, kMaxWindowsImeFontHeight));
  }

  bool ApplyWindowsImeFont(SDL_Window* window, float font_size) {
    if (window == nullptr) {
      return false;
    }
    const int height = RequestedWindowsImeFontHeight(font_size);
    auto it = windows_ime_fonts_.find(window);
    if (height == 0) {
      if (it == windows_ime_fonts_.end()) {
        return true;
      }
      const bool restore = it->second.override_active && it->second.has_default_font;
      LOGFONTW default_font = it->second.default_font;
      windows_ime_fonts_.erase(it);
      if (!restore) {
        return true;
      }
      HWND hwnd = WindowHwnd(window);
      HIMC himc = hwnd != nullptr ? ImmGetContext(hwnd) : nullptr;
      if (himc != nullptr) {
        (void)ImmSetCompositionFontW(himc, &default_font);
        ImmReleaseContext(hwnd, himc);
      }
      return true;
    }
    if (it != windows_ime_fonts_.end() && it->second.override_active &&
        it->second.applied_height == height) {
      return true;
    }
    HWND hwnd = WindowHwnd(window);
    if (hwnd == nullptr) {
      return false;
    }
    HIMC himc = ImmGetContext(hwnd);
    if (himc == nullptr) {
      return false;
    }
    LOGFONTW current = {};
    QueryWindowsImeFont(himc, &current);
    if (it == windows_ime_fonts_.end()) {
      it = windows_ime_fonts_.try_emplace(window).first;
    }
    if (!it->second.has_default_font) {
      it->second.default_font = current;
      it->second.has_default_font = true;
    }
    LOGFONTW desired = it->second.default_font;
    desired.lfHeight = -height;
    // Mark the override before the synchronous IMN_SETCOMPOSITIONFONT
    // notification so a reentrant placement request with the same height is a
    // no-op instead of reissuing the font change.
    const bool was_active = it->second.override_active;
    const int previous_height = it->second.applied_height;
    it->second.override_active = true;
    it->second.applied_height = height;
    const BOOL applied = ImmSetCompositionFontW(himc, &desired);
    ImmReleaseContext(hwnd, himc);
    if (!applied) {
      it->second.override_active = was_active;
      it->second.applied_height = previous_height;
      return false;
    }
    return true;
  }

  std::unordered_map<SDL_Window*, WindowsImeFontState> windows_ime_fonts_;
#endif
  std::vector<SDL_Window*> windows_;
  std::unordered_map<int32_t, SDL_Cursor*> cursors_;
  std::shared_ptr<SdlDialogQueue> dialog_queue_ = std::make_shared<SdlDialogQueue>();
  uint64_t dialog_request_id_ = 1;
  PlatformSystemTheme system_theme_cache_;
  bool system_theme_valid_ = false;
  uint64_t last_theme_poll_ms_ = 0;
  int theme_hooked_windows_ = 0;
  std::atomic<bool> theme_refresh_pending_{false};
  std::atomic<bool> wake_pending_{false};
  std::atomic<Uint32> wake_event_type_{0};
  std::atomic<uint64_t> native_event_pump_count_{0};
  std::atomic<uint64_t> theme_refresh_count_{0};
  std::atomic<uint64_t> periodic_theme_poll_count_{0};
};

// Browser-compatible wheel convention used by the public platform event tier:
// dx/dy are logical-pixel deltas, positive x scrolls right and positive y
// scrolls down. SDL reports positive wheel.y away from the user (up), so the
// adapter flips y exactly once here. FLIPPED events carry inverted SDL axes and
// are restored before the browser mapping is applied.
constexpr float kWheelPixelsPerTick = 48.0f;

float WheelTicks(float value, SDL_MouseWheelDirection direction) {
  return direction == SDL_MOUSEWHEEL_FLIPPED ? -value : value;
}

bool NormalizeEvent(const SDL_Event& event, PlatformEvent* out) {
  switch (event.type) {
    case SDL_EVENT_QUIT:
      out->type = PlatformEventType::kQuit;
      return true;
    case SDL_EVENT_SYSTEM_THEME_CHANGED:
      out->type = PlatformEventType::kSystemThemeChanged;
      return true;
    case SDL_EVENT_WINDOW_RESIZED:
      out->type = PlatformEventType::kWindowResized;
      out->window_width = event.window.data1;
      out->window_height = event.window.data2;
      return true;
    case SDL_EVENT_WINDOW_MINIMIZED:
      out->type = PlatformEventType::kWindowMinimized;
      return true;
    case SDL_EVENT_WINDOW_RESTORED:
      out->type = PlatformEventType::kWindowRestored;
      return true;
    case SDL_EVENT_WINDOW_MAXIMIZED:
      out->type = PlatformEventType::kWindowMaximized;
      return true;
    case SDL_EVENT_WINDOW_EXPOSED:
      out->type = PlatformEventType::kWindowExposed;
      return true;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
      out->type = PlatformEventType::kWindowFocusGained;
      return true;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
      out->type = PlatformEventType::kWindowFocusLost;
      return true;
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      out->type = PlatformEventType::kWindowCloseRequested;
      return true;
    case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
      out->type = PlatformEventType::kWindowSafeAreaChanged;
      return true;
    case SDL_EVENT_SCREEN_KEYBOARD_SHOWN:
      out->type = PlatformEventType::kScreenKeyboardShown;
      return true;
    case SDL_EVENT_SCREEN_KEYBOARD_HIDDEN:
      out->type = PlatformEventType::kScreenKeyboardHidden;
      return true;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
      out->type = PlatformEventType::kWindowPixelSizeChanged;
      out->window_width = event.window.data1;
      out->window_height = event.window.data2;
      return true;
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
      out->type = PlatformEventType::kDpiChanged;
      out->window_width = 0;
      out->window_height = 0;
      return true;
    case SDL_EVENT_WINDOW_MOUSE_ENTER:
      out->type = PlatformEventType::kPointerEnter;
      out->pointer_type = PlatformPointerType::kMouse;
      FillLastPointer(static_cast<uint64_t>(event.window.windowID), out);
      return true;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
      out->type = PlatformEventType::kPointerLeave;
      out->pointer_type = PlatformPointerType::kMouse;
      FillLastPointer(static_cast<uint64_t>(event.window.windowID), out);
      return true;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
      const int32_t key = sdl3::NormalizeSdlKeycode(event.key.key, IsAndroidTarget());
      if (key == WY_KEY_UNKNOWN) {
        // Dead keys and unmapped special keys have no widget semantic key.
        // Composed text arrives later as a text-input event.
        return false;
      }
      out->type = event.type == SDL_EVENT_KEY_DOWN ? PlatformEventType::kKeyDown
                                                   : PlatformEventType::kKeyUp;
      out->key = key;
      out->modifiers = NormalizeModifiers(event.key.mod);
      out->repeat = event.key.repeat;
      return true;
    }
    case SDL_EVENT_TEXT_INPUT:
      out->type = PlatformEventType::kTextInput;
      out->text.assign(event.text.text != nullptr ? event.text.text : "");
      return true;
    case SDL_EVENT_TEXT_EDITING:
      out->type = PlatformEventType::kTextEditing;
      out->text.assign(event.edit.text != nullptr ? event.edit.text : "");
      out->selection_start = event.edit.start;
      out->selection_end =
          event.edit.length >= 0 ? event.edit.start + event.edit.length : event.edit.start;
      return true;
    case SDL_EVENT_TEXT_EDITING_CANDIDATES: {
      out->type = PlatformEventType::kImeCandidates;
      const int count = event.edit_candidates.num_candidates > 0
                            ? std::min(event.edit_candidates.num_candidates,
                                       static_cast<int>(kMaxPlatformImeCandidates))
                            : 0;
      out->candidate_count = count;
      out->selected_candidate =
          count == 0 ? -1 : std::clamp(event.edit_candidates.selected_candidate, -1, count - 1);
      out->candidates.clear();
      if (event.edit_candidates.candidates != nullptr && count > 0) {
        out->candidates.reserve(static_cast<size_t>(count));
        for (int index = 0; index < count; ++index) {
          out->candidates.emplace_back(event.edit_candidates.candidates[index] != nullptr
                                           ? event.edit_candidates.candidates[index]
                                           : "");
        }
      }
      if (out->selected_candidate >= 0 &&
          out->selected_candidate < static_cast<int32_t>(out->candidates.size())) {
        out->text = out->candidates[static_cast<size_t>(out->selected_candidate)];
      }
      return true;
    }
    case SDL_EVENT_MOUSE_MOTION:
      if (event.motion.which == SDL_TOUCH_MOUSEID || event.motion.which == SDL_PEN_MOUSEID) {
        // Touch and pen already have dedicated events; SDL mirrors them as
        // synthetic mouse input, which must not be dispatched twice.
        return false;
      }
      out->type = PlatformEventType::kPointerMove;
      out->x = event.motion.x;
      out->y = event.motion.y;
      out->dx = event.motion.xrel;
      out->dy = event.motion.yrel;
      out->pointer_type = PlatformPointerType::kMouse;
      out->pointer_id = static_cast<int32_t>(event.motion.which);
      RememberPointer(static_cast<uint64_t>(event.motion.windowID), out->x, out->y);
      return true;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
      if (event.button.which == SDL_TOUCH_MOUSEID || event.button.which == SDL_PEN_MOUSEID) {
        return false;
      }
      out->type = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? PlatformEventType::kPointerDown
                                                            : PlatformEventType::kPointerUp;
      out->x = event.button.x;
      out->y = event.button.y;
      out->button = event.button.button;
      out->pointer_type = PlatformPointerType::kMouse;
      out->pointer_id = static_cast<int32_t>(event.button.which);
      RememberPointer(static_cast<uint64_t>(event.button.windowID), out->x, out->y);
      return true;
    case SDL_EVENT_MOUSE_WHEEL:
      out->type = PlatformEventType::kPointerWheel;
      out->x = event.wheel.mouse_x;
      out->y = event.wheel.mouse_y;
      out->dx = WheelTicks(event.wheel.x, event.wheel.direction) * kWheelPixelsPerTick;
      // SDL y is positive away from the user; the platform tier is positive
      // down, so invert the axis before scaling it to logical pixels.
      out->dy = -WheelTicks(event.wheel.y, event.wheel.direction) * kWheelPixelsPerTick;
      out->pointer_type = PlatformPointerType::kMouse;
      out->pointer_id = static_cast<int32_t>(event.wheel.which);
      return true;
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_CANCELED: {
      float width = 0.0f;
      float height = 0.0f;
      if (!WindowLogicalSize(event.tfinger.windowID, &width, &height)) {
        return false;
      }
      if (event.type == SDL_EVENT_FINGER_CANCELED) {
        out->type = PlatformEventType::kPointerCancel;
      } else if (event.type == SDL_EVENT_FINGER_DOWN) {
        out->type = PlatformEventType::kPointerDown;
      } else if (event.type == SDL_EVENT_FINGER_UP) {
        out->type = PlatformEventType::kPointerUp;
      } else {
        out->type = PlatformEventType::kPointerMove;
      }
      out->x = event.tfinger.x * width;
      out->y = event.tfinger.y * height;
      out->dx = event.tfinger.dx * width;
      out->dy = event.tfinger.dy * height;
      out->button = 0;
      out->pointer_type = PlatformPointerType::kTouch;
      out->pointer_id = static_cast<int32_t>(event.tfinger.fingerID & 0x7fffffffu) + 1;
      out->pressure = event.tfinger.pressure;
      RememberPointer(static_cast<uint64_t>(event.tfinger.windowID), out->x, out->y);
      return true;
    }
    case SDL_EVENT_PINCH_BEGIN:
    case SDL_EVENT_PINCH_UPDATE:
    case SDL_EVENT_PINCH_END:
      out->type = PlatformEventType::kGesture;
      out->gesture = PlatformGesture::kPinch;
      out->gesture_scale = event.pinch.scale > 0.0f ? event.pinch.scale : 1.0f;
      return true;
    case SDL_EVENT_PEN_MOTION:
      out->type = PlatformEventType::kPointerMove;
      out->x = event.pmotion.x;
      out->y = event.pmotion.y;
      out->pointer_type = PlatformPointerType::kPen;
      out->pointer_id = static_cast<int32_t>(event.pmotion.which);
      out->pressure = PenPressures()[out->pointer_id];
      RememberPointer(static_cast<uint64_t>(event.pmotion.windowID), out->x, out->y);
      return true;
    case SDL_EVENT_PEN_DOWN:
    case SDL_EVENT_PEN_UP:
      out->type = event.type == SDL_EVENT_PEN_DOWN ? PlatformEventType::kPointerDown
                                                   : PlatformEventType::kPointerUp;
      out->x = event.ptouch.x;
      out->y = event.ptouch.y;
      out->button = 0;
      out->pointer_type = PlatformPointerType::kPen;
      out->pointer_id = static_cast<int32_t>(event.ptouch.which);
      out->pressure = PenPressures()[out->pointer_id];
      RememberPointer(static_cast<uint64_t>(event.ptouch.windowID), out->x, out->y);
      return true;
    case SDL_EVENT_PEN_AXIS:
      if (event.paxis.axis == SDL_PEN_AXIS_PRESSURE) {
        PenPressures()[static_cast<int32_t>(event.paxis.which)] = event.paxis.value;
      }
      return false;
    case SDL_EVENT_DROP_FILE:
      out->type = PlatformEventType::kDropFile;
      out->x = event.drop.x;
      out->y = event.drop.y;
      out->paths.clear();
      if (event.drop.data != nullptr && event.drop.data[0] != '\0') {
        const size_t length = BoundedLength(event.drop.data, kMaxPlatformStringBytes);
        if (length > kMaxPlatformStringBytes) {
          return false;
        }
        out->paths.emplace_back(event.drop.data, length);
      }
      return true;
    case SDL_EVENT_DROP_TEXT:
      out->type = PlatformEventType::kDropText;
      out->x = event.drop.x;
      out->y = event.drop.y;
      out->text.assign(event.drop.data != nullptr ? event.drop.data : "");
      return true;
    case SDL_EVENT_DROP_BEGIN:
      out->type = PlatformEventType::kDragEnter;
      out->x = 0.0f;
      out->y = 0.0f;
      return true;
    case SDL_EVENT_DROP_POSITION:
      out->type = PlatformEventType::kDragOver;
      out->x = event.drop.x;
      out->y = event.drop.y;
      return true;
    case SDL_EVENT_DROP_COMPLETE:
      out->type = PlatformEventType::kDragLeave;
      out->x = event.drop.x;
      out->y = event.drop.y;
      return true;
    default:
      return false;
  }
}

}  // namespace

std::unique_ptr<PlatformAdapter> CreateSdl3PlatformAdapter() {
  return std::make_unique<Sdl3PlatformAdapter>();
}

}  // namespace wenyi
