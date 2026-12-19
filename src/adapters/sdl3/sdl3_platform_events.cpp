// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "adapters/sdl3/sdl3_platform_events.h"

#include "wenyi/wenyi.h"

namespace wenyi::sdl3 {

int32_t NormalizeSdlKeycode(SDL_Keycode key, bool android_target) {
  switch (key) {
    case SDLK_AC_BACK:
      return android_target ? WY_KEY_ESCAPE : WY_KEY_UNKNOWN;
    case SDLK_BACKSPACE:
      return WY_KEY_BACKSPACE;
    case SDLK_TAB:
      return WY_KEY_TAB;
    case SDLK_RETURN:
    case SDLK_RETURN2:
    case SDLK_KP_ENTER:
      return WY_KEY_ENTER;
    case SDLK_ESCAPE:
      return WY_KEY_ESCAPE;
    case SDLK_SPACE:
      return WY_KEY_SPACE;
    case SDLK_PAGEUP:
      return WY_KEY_PAGE_UP;
    case SDLK_PAGEDOWN:
      return WY_KEY_PAGE_DOWN;
    case SDLK_END:
      return WY_KEY_END;
    case SDLK_HOME:
      return WY_KEY_HOME;
    case SDLK_LEFT:
      return WY_KEY_LEFT;
    case SDLK_UP:
      return WY_KEY_UP;
    case SDLK_RIGHT:
      return WY_KEY_RIGHT;
    case SDLK_DOWN:
      return WY_KEY_DOWN;
    case SDLK_INSERT:
      return WY_KEY_INSERT;
    case SDLK_DELETE:
      return WY_KEY_DELETE;
    case SDLK_F1:
      return WY_KEY_F1;
    case SDLK_F2:
      return WY_KEY_F2;
    case SDLK_F3:
      return WY_KEY_F3;
    case SDLK_F4:
      return WY_KEY_F4;
    case SDLK_F5:
      return WY_KEY_F5;
    case SDLK_F6:
      return WY_KEY_F6;
    case SDLK_F7:
      return WY_KEY_F7;
    case SDLK_F8:
      return WY_KEY_F8;
    case SDLK_F9:
      return WY_KEY_F9;
    case SDLK_F10:
      return WY_KEY_F10;
    case SDLK_F11:
      return WY_KEY_F11;
    case SDLK_F12:
      return WY_KEY_F12;
    case SDLK_UNKNOWN:
      return WY_KEY_UNKNOWN;
    default:
      break;
  }
  const uint32_t value = static_cast<uint32_t>(key);
  if (value >= 0x20u && value < 0x40000000u) {
    return static_cast<int32_t>(value);
  }
  return WY_KEY_UNKNOWN;
}

}  // namespace wenyi::sdl3
