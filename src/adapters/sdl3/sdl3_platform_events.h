// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>

#include <cstdint>

namespace wenyi::sdl3 {

// Normalizes an SDL key code into the public WY_KEY_* contract. Printable keys
// keep their Unicode code point; unmapped special keys become WY_KEY_UNKNOWN.
// On Android the system back key maps to Escape so apps receive a navigation
// key instead of SDL silently dropping AKEYCODE_BACK.
int32_t NormalizeSdlKeycode(SDL_Keycode key, bool android_target);

}  // namespace wenyi::sdl3
