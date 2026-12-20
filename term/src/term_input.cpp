// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "term_internal.h"

#include <algorithm>
#include <string>
#include <string_view>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace wenyi {
namespace term {
namespace {

VTermModifier ToVTermModifier(uint32_t modifiers) {
  VTermModifier result = VTERM_MOD_NONE;
  if ((modifiers & WY_MOD_SHIFT) != 0) {
    result = static_cast<VTermModifier>(result | VTERM_MOD_SHIFT);
  }
  if ((modifiers & WY_MOD_ALT) != 0) {
    result = static_cast<VTermModifier>(result | VTERM_MOD_ALT);
  }
  if ((modifiers & WY_MOD_CTRL) != 0) {
    result = static_cast<VTermModifier>(result | VTERM_MOD_CTRL);
  }
  return result;
}

void DecodeUtf8(std::string_view text, std::vector<uint32_t>* out) {
  if (out == nullptr) {
    return;
  }
  out->clear();
  size_t index = 0;
  while (index < text.size()) {
    const unsigned char first = static_cast<unsigned char>(text[index]);
    uint32_t codepoint = 0;
    size_t needed = 0;
    if (first < 0x80u) {
      codepoint = first;
      needed = 1;
    } else if ((first & 0xE0u) == 0xC0u) {
      codepoint = first & 0x1Fu;
      needed = 2;
    } else if ((first & 0xF0u) == 0xE0u) {
      codepoint = first & 0x0Fu;
      needed = 3;
    } else if ((first & 0xF8u) == 0xF0u) {
      codepoint = first & 0x07u;
      needed = 4;
    } else {
      out->push_back(0xFFFDu);
      ++index;
      continue;
    }
    if (index + needed > text.size()) {
      out->push_back(0xFFFDu);
      break;
    }
    bool valid = true;
    for (size_t step = 1; step < needed; ++step) {
      const unsigned char byte = static_cast<unsigned char>(text[index + step]);
      if ((byte & 0xC0u) != 0x80u) {
        valid = false;
        break;
      }
      codepoint = (codepoint << 6u) | (byte & 0x3Fu);
    }
    if (!valid || (needed == 2 && codepoint < 0x80u) || (needed == 3 && codepoint < 0x800u) ||
        (needed == 4 && codepoint < 0x10000u) || (codepoint >= 0xD800u && codepoint <= 0xDFFFu) ||
        codepoint > 0x10FFFFu) {
      out->push_back(0xFFFDu);
      ++index;
      continue;
    }
    out->push_back(codepoint);
    index += needed;
  }
}

}  // namespace

void TermState::SendKey(int32_t key, uint32_t modifiers) {
  if (vt == nullptr || key == 0) {
    return;
  }
  const VTermModifier mod = ToVTermModifier(modifiers);
  VTermKey special = VTERM_KEY_NONE;
  switch (key) {
    case WY_KEY_ENTER:
      special = VTERM_KEY_ENTER;
      break;
    case WY_KEY_TAB:
      special = VTERM_KEY_TAB;
      break;
    case WY_KEY_BACKSPACE:
      special = VTERM_KEY_BACKSPACE;
      break;
    case WY_KEY_ESCAPE:
      special = VTERM_KEY_ESCAPE;
      break;
    case WY_KEY_UP:
      special = VTERM_KEY_UP;
      break;
    case WY_KEY_DOWN:
      special = VTERM_KEY_DOWN;
      break;
    case WY_KEY_LEFT:
      special = VTERM_KEY_LEFT;
      break;
    case WY_KEY_RIGHT:
      special = VTERM_KEY_RIGHT;
      break;
    case WY_KEY_INSERT:
      special = VTERM_KEY_INS;
      break;
    case WY_KEY_DELETE:
      special = VTERM_KEY_DEL;
      break;
    case WY_KEY_HOME:
      special = VTERM_KEY_HOME;
      break;
    case WY_KEY_END:
      special = VTERM_KEY_END;
      break;
    case WY_KEY_PAGE_UP:
      special = VTERM_KEY_PAGEUP;
      break;
    case WY_KEY_PAGE_DOWN:
      special = VTERM_KEY_PAGEDOWN;
      break;
    case WY_KEY_F1:
    case WY_KEY_F2:
    case WY_KEY_F3:
    case WY_KEY_F4:
    case WY_KEY_F5:
    case WY_KEY_F6:
    case WY_KEY_F7:
    case WY_KEY_F8:
    case WY_KEY_F9:
    case WY_KEY_F10:
    case WY_KEY_F11:
    case WY_KEY_F12:
      special = static_cast<VTermKey>(VTERM_KEY_FUNCTION_0 + (key - WY_KEY_F1 + 1));
      break;
    default:
      break;
  }
  if (special != VTERM_KEY_NONE) {
    vterm_keyboard_key(vt, special, mod);
  } else if (key > 0 && key <= 0x10FFFF) {
    vterm_keyboard_unichar(vt, static_cast<uint32_t>(key), mod);
  }
}

void TermState::SendText(std::string_view text) {
  if (vt == nullptr || text.empty()) {
    return;
  }
  std::vector<uint32_t> codepoints;
  DecodeUtf8(text, &codepoints);
  for (uint32_t codepoint : codepoints) {
    vterm_keyboard_unichar(vt, codepoint, VTERM_MOD_NONE);
  }
}

void TermState::PasteText(std::string_view text) {
  if (vt == nullptr) {
    return;
  }
  std::string normalized;
  try {
    normalized.reserve(text.size());
    for (size_t index = 0; index < text.size(); ++index) {
      const char value = text[index];
      if (value == '\r') {
        normalized.push_back('\r');
        if (index + 1 < text.size() && text[index + 1] == '\n') {
          ++index;
        }
      } else if (value == '\n') {
        normalized.push_back('\r');
      } else {
        normalized.push_back(value);
      }
    }
  } catch (...) {
    return;
  }
  vterm_keyboard_start_paste(vt);
  EmitOutput(normalized.data(), normalized.size());
  vterm_keyboard_end_paste(vt);
}

bool TermState::CopySelectionToClipboard() {
  if (!selection_active || ctx == nullptr) {
    return false;
  }
  const std::string text = SelectedText();
  if (text.empty()) {
    return false;
  }
  return wy_context_clipboard_write_text(ctx, text.data(), static_cast<uint32_t>(text.size())) ==
         WY_OK;
}

bool TermState::PasteClipboard() {
  std::string text;
  if (!ReadClipboardText(&text)) {
    return false;
  }
  PasteText(text);
  return true;
}

void TermState::SendMouse(int row, int col, int button, bool pressed, uint32_t modifiers) {
  if (vt == nullptr) {
    return;
  }
  const VTermModifier mod = ToVTermModifier(modifiers);
  const int vterm_button = std::clamp(button, 1, 3);
  vterm_mouse_move(vt, std::clamp(row, 0, std::max(0, rows - 1)),
                   std::clamp(col, 0, std::max(0, cols - 1)), mod);
  vterm_mouse_button(vt, vterm_button, pressed, mod);
}

void TermState::SendMouseMove(int row, int col, uint32_t modifiers) {
  if (vt == nullptr) {
    return;
  }
  const VTermModifier mod = ToVTermModifier(modifiers);
  vterm_mouse_move(vt, std::clamp(row, 0, std::max(0, rows - 1)),
                   std::clamp(col, 0, std::max(0, cols - 1)), mod);
}

void TermState::SendWheel(int row, int col, bool up, bool horizontal, uint32_t modifiers) {
  if (vt == nullptr) {
    return;
  }
  const VTermModifier mod = ToVTermModifier(modifiers);
  vterm_mouse_move(vt, std::clamp(row, 0, std::max(0, rows - 1)),
                   std::clamp(col, 0, std::max(0, cols - 1)), mod);
  const int button = horizontal ? (up ? 6 : 7) : (up ? 4 : 5);
  vterm_mouse_button(vt, button, true, mod);
}

}  // namespace term
}  // namespace wenyi
