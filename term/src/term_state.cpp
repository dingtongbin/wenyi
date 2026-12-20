// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "term_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <regex>
#include <string>
#include <utility>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace wenyi {
namespace term {
namespace {

constexpr uint32_t kContinuationMarker = 0xFFFFFFFFu;

void AppendUtf8(uint32_t codepoint, std::string* out) {
  if (out == nullptr) {
    return;
  }
  if (codepoint == 0 || codepoint == kContinuationMarker) {
    return;
  }
  if (codepoint > 0x10FFFFu || (codepoint >= 0xD800u && codepoint <= 0xDFFFu)) {
    codepoint = 0xFFFDu;
  }
  if (codepoint < 0x80u) {
    out->push_back(static_cast<char>(codepoint));
  } else if (codepoint < 0x800u) {
    out->push_back(static_cast<char>(0xC0u | (codepoint >> 6u)));
    out->push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
  } else if (codepoint < 0x10000u) {
    out->push_back(static_cast<char>(0xE0u | (codepoint >> 12u)));
    out->push_back(static_cast<char>(0x80u | ((codepoint >> 6u) & 0x3Fu)));
    out->push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
  } else {
    out->push_back(static_cast<char>(0xF0u | (codepoint >> 18u)));
    out->push_back(static_cast<char>(0x80u | ((codepoint >> 12u) & 0x3Fu)));
    out->push_back(static_cast<char>(0x80u | ((codepoint >> 6u) & 0x3Fu)));
    out->push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
  }
}

bool IsContinuation(unsigned char value) { return (value & 0xC0u) == 0x80u; }

bool IsBlankCell(const TermCell& cell) {
  if (cell.width == 0) {
    return false;
  }
  return cell.chars[0] == 0 || cell.chars[0] == kContinuationMarker;
}

bool RowHasLineMode(const StoredRow& row) {
  for (const TermCell& cell : row.cells) {
    if (cell.attrs.dwl != 0 || cell.attrs.dhl != 0) {
      return true;
    }
  }
  return false;
}

bool HexValue(char ch, unsigned* out) {
  if (ch >= '0' && ch <= '9') {
    *out = static_cast<unsigned>(ch - '0');
    return true;
  }
  if (ch >= 'a' && ch <= 'f') {
    *out = static_cast<unsigned>(ch - 'a' + 10);
    return true;
  }
  if (ch >= 'A' && ch <= 'F') {
    *out = static_cast<unsigned>(ch - 'A' + 10);
    return true;
  }
  return false;
}

bool ParseHexComponent(std::string_view text, unsigned* out) {
  if (text.empty() || text.size() > 4) {
    return false;
  }
  unsigned value = 0;
  for (char ch : text) {
    unsigned digit = 0;
    if (!HexValue(ch, &digit)) {
      return false;
    }
    value = value * 16u + digit;
  }
  unsigned maximum = 15u;
  for (size_t index = 1; index < text.size(); ++index) {
    maximum = maximum * 16u + 15u;
  }
  if (maximum == 0) {
    return false;
  }
  *out = (value * 255u + maximum / 2u) / maximum;
  return true;
}

bool ParseOscColor(std::string_view spec, wy_color* out) {
  if (out == nullptr) {
    return false;
  }
  try {
    if (spec.size() == 7 && spec[0] == '#') {
      unsigned red = 0;
      unsigned green = 0;
      unsigned blue = 0;
      if (!ParseHexComponent(spec.substr(1, 2), &red) ||
          !ParseHexComponent(spec.substr(3, 2), &green) ||
          !ParseHexComponent(spec.substr(5, 2), &blue)) {
        return false;
      }
      *out = wy_color{static_cast<uint8_t>(red), static_cast<uint8_t>(green),
                      static_cast<uint8_t>(blue), 255};
      return true;
    }
    if (spec.size() == 4 && spec[0] == '#') {
      unsigned red = 0;
      unsigned green = 0;
      unsigned blue = 0;
      if (!ParseHexComponent(spec.substr(1, 1), &red) ||
          !ParseHexComponent(spec.substr(2, 1), &green) ||
          !ParseHexComponent(spec.substr(3, 1), &blue)) {
        return false;
      }
      *out = wy_color{static_cast<uint8_t>(red), static_cast<uint8_t>(green),
                      static_cast<uint8_t>(blue), 255};
      return true;
    }
    if (spec.rfind("rgb:", 0) == 0) {
      const std::string_view body = spec.substr(4);
      const size_t first = body.find('/');
      if (first == std::string_view::npos) {
        return false;
      }
      const size_t second = body.find('/', first + 1);
      if (second == std::string_view::npos) {
        return false;
      }
      unsigned red = 0;
      unsigned green = 0;
      unsigned blue = 0;
      if (!ParseHexComponent(body.substr(0, first), &red) ||
          !ParseHexComponent(body.substr(first + 1, second - first - 1), &green) ||
          !ParseHexComponent(body.substr(second + 1), &blue)) {
        return false;
      }
      *out = wy_color{static_cast<uint8_t>(red), static_cast<uint8_t>(green),
                      static_cast<uint8_t>(blue), 255};
      return true;
    }
  } catch (...) {
    return false;
  }
  return false;
}

std::vector<TermCell> BlankCells(int cols) {
  std::vector<TermCell> cells;
  cells.resize(static_cast<size_t>(std::max(0, cols)));
  for (TermCell& cell : cells) {
    cell.width = 1;
  }
  return cells;
}

}  // namespace

wy_color DefaultTermColor(int index) {
  static constexpr wy_color kAnsi[16] = {
      {0, 0, 0, 255},       {205, 0, 0, 255},   {0, 205, 0, 255},   {205, 205, 0, 255},
      {0, 0, 238, 255},     {205, 0, 205, 255}, {0, 205, 205, 255}, {229, 229, 229, 255},
      {127, 127, 127, 255}, {255, 0, 0, 255},   {0, 255, 0, 255},   {255, 255, 0, 255},
      {92, 92, 255, 255},   {255, 0, 255, 255}, {0, 255, 255, 255}, {255, 255, 255, 255}};
  if (index < 0) {
    return wy_color{0, 0, 0, 255};
  }
  if (index < 16) {
    return kAnsi[index];
  }
  if (index < 232) {
    static constexpr uint8_t kLevels[6] = {0, 95, 135, 175, 215, 255};
    const int value = index - 16;
    const int red = value / 36;
    const int green = (value / 6) % 6;
    const int blue = value % 6;
    return wy_color{kLevels[red], kLevels[green], kLevels[blue], 255};
  }
  if (index < 256) {
    const uint8_t gray = static_cast<uint8_t>(8 + (index - 232) * 10);
    return wy_color{gray, gray, gray, 255};
  }
  return wy_color{0, 0, 0, 255};
}

TermCell NormalizeCell(const VTermScreenCell& cell) {
  TermCell out;
  for (int index = 0; index < VTERM_MAX_CHARS_PER_CELL; ++index) {
    out.chars[index] = cell.chars[index];
  }
  out.attrs = cell.attrs;
  out.fg = cell.fg;
  out.bg = cell.bg;
  if (cell.chars[0] == kContinuationMarker) {
    out.width = 0;
  } else if (cell.width == 2) {
    out.width = 2;
  } else {
    out.width = 1;
  }
  return out;
}

void ScreenCellFromTermCell(const TermCell& cell, VTermScreenCell* out) {
  if (out == nullptr) {
    return;
  }
  std::memset(out, 0, sizeof(*out));
  for (int index = 0; index < VTERM_MAX_CHARS_PER_CELL; ++index) {
    out->chars[index] = cell.chars[index];
  }
  out->attrs = cell.attrs;
  out->fg = cell.fg;
  out->bg = cell.bg;
  if (cell.width == 2) {
    out->width = 2;
  } else {
    out->width = 1;
  }
}

void SanitizeUtf8(const std::string& input, std::string* pending, std::string* output) {
  if (output == nullptr) {
    return;
  }
  output->clear();
  std::string data;
  if (pending != nullptr && !pending->empty()) {
    data = *pending;
    pending->clear();
  }
  data.append(input);
  size_t index = 0;
  while (index < data.size()) {
    const unsigned char first = static_cast<unsigned char>(data[index]);
    if (first < 0x80u) {
      output->push_back(static_cast<char>(first));
      ++index;
      continue;
    }
    int needed = 0;
    uint32_t codepoint = 0;
    if ((first & 0xE0u) == 0xC0u) {
      needed = 2;
      codepoint = first & 0x1Fu;
      if (codepoint < 2u) {
        needed = 0;
      }
    } else if ((first & 0xF0u) == 0xE0u) {
      needed = 3;
      codepoint = first & 0x0Fu;
    } else if ((first & 0xF8u) == 0xF0u) {
      needed = 4;
      codepoint = first & 0x07u;
      if (codepoint > 4u) {
        needed = 0;
      }
    }
    if (needed == 0) {
      output->append("\xEF\xBF\xBD");
      ++index;
      continue;
    }
    const size_t available = data.size() - index;
    bool valid_prefix = true;
    const size_t check = std::min<size_t>(available, static_cast<size_t>(needed));
    for (size_t step = 1; step < check; ++step) {
      if (!IsContinuation(static_cast<unsigned char>(data[index + step]))) {
        valid_prefix = false;
        break;
      }
    }
    if (available < static_cast<size_t>(needed)) {
      if (valid_prefix && pending != nullptr) {
        pending->assign(data, index, available);
        return;
      }
      output->append("\xEF\xBF\xBD");
      ++index;
      continue;
    }
    if (!valid_prefix) {
      output->append("\xEF\xBF\xBD");
      ++index;
      continue;
    }
    for (int step = 1; step < needed; ++step) {
      codepoint = (codepoint << 6u) |
                  (static_cast<unsigned char>(data[index + static_cast<size_t>(step)]) & 0x3Fu);
    }
    bool valid = true;
    if (needed == 2 && codepoint < 0x80u) {
      valid = false;
    } else if (needed == 3 && codepoint < 0x800u) {
      valid = false;
    } else if (needed == 4 && codepoint < 0x10000u) {
      valid = false;
    }
    if ((codepoint >= 0xD800u && codepoint <= 0xDFFFu) || codepoint > 0x10FFFFu) {
      valid = false;
    }
    if (!valid) {
      output->append("\xEF\xBF\xBD");
      ++index;
      continue;
    }
    output->append(data, index, static_cast<size_t>(needed));
    index += static_cast<size_t>(needed);
  }
}

TermState::TermState() {
  ResetPalette();
  selection_decode_buffer.resize(4096);
}

TermState::~TermState() {
  if (vt != nullptr) {
    vterm_free(vt);
    vt = nullptr;
    screen = nullptr;
    vstate = nullptr;
  }
}

void TermState::ResetPalette() {
  for (int index = 0; index < 256; ++index) {
    palette[static_cast<size_t>(index)] = DefaultTermColor(index);
  }
}

void TermState::ClearLinks() {
  std::fill(screen_links.begin(), screen_links.end(), 0u);
  for (StoredRow& row : scrollback) {
    row.links.clear();
  }
  link_pool.clear();
  active_link_id = 0;
  hovered_link_id = 0;
  hovered_link.clear();
}

uint32_t TermState::LinkId(std::string_view uri) {
  if (uri.empty()) {
    return 0;
  }
  for (size_t index = 0; index < link_pool.size(); ++index) {
    if (link_pool[index] == uri) {
      return static_cast<uint32_t>(index + 1);
    }
  }
  if (link_pool.size() >= 65535u) {
    return 0;
  }
  try {
    link_pool.emplace_back(uri);
  } catch (...) {
    return 0;
  }
  return static_cast<uint32_t>(link_pool.size());
}

const std::string* TermState::LinkUri(uint32_t id) const {
  if (id == 0 || static_cast<size_t>(id) > link_pool.size()) {
    return nullptr;
  }
  return &link_pool[static_cast<size_t>(id - 1)];
}

void TermState::ApplyPrivateModes(std::string_view params, bool set) {
  size_t index = 0;
  while (index <= params.size()) {
    size_t end = params.find(';', index);
    if (end == std::string_view::npos) {
      end = params.size();
    }
    int value = 0;
    bool valid = end > index;
    for (size_t pos = index; pos < end; ++pos) {
      const char ch = params[pos];
      if (ch < '0' || ch > '9') {
        valid = false;
        break;
      }
      if (value > 100000000) {
        valid = false;
        break;
      }
      value = value * 10 + (ch - '0');
    }
    if (valid) {
      switch (value) {
        case 1:
          application_cursor = set;
          break;
        case 5:
          reverse_video = set;
          break;
        case 6:
          origin_mode = set;
          break;
        case 7:
          auto_wrap = set;
          break;
        case 12:
          cursor_blink = set;
          break;
        case 25:
          cursor_visible = set;
          break;
        case 1000:
          if (set) {
            mouse_mode = 1;
          } else if (mouse_mode == 1) {
            mouse_mode = 0;
          }
          break;
        case 1002:
          if (set) {
            mouse_mode = 2;
          } else if (mouse_mode == 2) {
            mouse_mode = 0;
          }
          break;
        case 1003:
          if (set) {
            mouse_mode = 3;
          } else if (mouse_mode == 3) {
            mouse_mode = 0;
          }
          break;
        case 1004:
          focus_reporting = set;
          break;
        case 2004:
          bracketed_paste = set;
          break;
        default:
          break;
      }
    }
    if (end == params.size()) {
      break;
    }
    index = end + 1;
  }
}

int TermState::DamageThunk(VTermRect rect, void* user) {
  try {
    return static_cast<TermState*>(user)->OnDamage(rect);
  } catch (...) {
    return 1;
  }
}

int TermState::MoveCursorThunk(VTermPos pos, VTermPos oldpos, int visible, void* user) {
  try {
    return static_cast<TermState*>(user)->OnMoveCursor(pos, oldpos, visible);
  } catch (...) {
    return 1;
  }
}

int TermState::SetTermPropThunk(VTermProp prop, VTermValue* value, void* user) {
  try {
    return static_cast<TermState*>(user)->OnSetTermProp(prop, value);
  } catch (...) {
    return 1;
  }
}

int TermState::BellThunk(void* user) {
  try {
    return static_cast<TermState*>(user)->OnBell();
  } catch (...) {
    return 1;
  }
}

int TermState::ResizeThunk(int rows, int cols, void* user) {
  try {
    return static_cast<TermState*>(user)->OnResize(rows, cols);
  } catch (...) {
    return 1;
  }
}

int TermState::PushLineThunk(int cols, const VTermScreenCell* cells, bool continuation,
                             void* user) {
  try {
    return static_cast<TermState*>(user)->OnPushLine(cols, cells, continuation);
  } catch (...) {
    return 1;
  }
}

int TermState::PopLineThunk(int cols, VTermScreenCell* cells, void* user) {
  try {
    return static_cast<TermState*>(user)->OnPopLine(cols, cells);
  } catch (...) {
    return 0;
  }
}

int TermState::SbClearThunk(void* user) {
  try {
    return static_cast<TermState*>(user)->OnSbClear();
  } catch (...) {
    return 1;
  }
}

void TermState::OutputThunk(const char* data, size_t size, void* user) {
  try {
    static_cast<TermState*>(user)->OnOutput(data, size);
  } catch (...) {
  }
}

int TermState::OscFallbackThunk(int command, VTermStringFragment frag, void* user) {
  try {
    TermState* state = static_cast<TermState*>(user);
    return state->OnOscFallback(frag.initial ? command : state->osc_generic_command, frag);
  } catch (...) {
    return 1;
  }
}

int TermState::SelectionSetThunk(VTermSelectionMask mask, VTermStringFragment frag, void* user) {
  try {
    return static_cast<TermState*>(user)->OnSelectionSet(mask, frag);
  } catch (...) {
    return 1;
  }
}

int TermState::SelectionQueryThunk(VTermSelectionMask mask, void* user) {
  try {
    return static_cast<TermState*>(user)->OnSelectionQuery(mask);
  } catch (...) {
    return 1;
  }
}

int TermState::OnDamage(VTermRect rect) {
  dirty = true;
  const int rows_count = rows;
  const int cols_count = cols;
  if (rows_count <= 0 || cols_count <= 0 ||
      screen_links.size() != static_cast<size_t>(rows_count) * static_cast<size_t>(cols_count)) {
    return 1;
  }
  const int start_row = std::clamp(rect.start_row, 0, rows_count);
  const int end_row = std::clamp(rect.end_row, 0, rows_count);
  const int start_col = std::clamp(rect.start_col, 0, cols_count);
  const int end_col = std::clamp(rect.end_col, 0, cols_count);
  for (int row = start_row; row < end_row; ++row) {
    const size_t base = static_cast<size_t>(row) * static_cast<size_t>(cols_count);
    for (int col = start_col; col < end_col; ++col) {
      screen_links[base + static_cast<size_t>(col)] = active_link_id;
    }
  }
  return 1;
}

int TermState::OnMoveCursor(VTermPos pos, VTermPos oldpos, int visible) {
  (void)pos;
  (void)oldpos;
  (void)visible;
  dirty = true;
  return 1;
}

int TermState::OnSetTermProp(VTermProp prop, VTermValue* value) {
  if (value == nullptr) {
    return 1;
  }
  switch (prop) {
    case VTERM_PROP_CURSORVISIBLE:
      cursor_visible = value->boolean != 0;
      break;
    case VTERM_PROP_CURSORBLINK:
      cursor_blink = value->boolean != 0;
      break;
    case VTERM_PROP_ALTSCREEN:
      if (alt_screen != (value->boolean != 0)) {
        alt_screen = value->boolean != 0;
        scroll_offset = 0;
        ClearSelection(false);
        ClearSearch(false);
      }
      break;
    case VTERM_PROP_TITLE: {
      const VTermStringFragment& fragment = value->string;
      if (fragment.initial) {
        pending_title.clear();
      }
      if (pending_title.size() < kMaxTitleBytes && fragment.str != nullptr && fragment.len != 0) {
        const size_t room = kMaxTitleBytes - pending_title.size();
        pending_title.append(fragment.str, std::min<size_t>(room, fragment.len));
      }
      if (fragment.final) {
        if (title != pending_title) {
          title = pending_title;
          pending_title_event = title;
          pending_title_event_valid = true;
        }
        pending_title.clear();
      }
      break;
    }
    case VTERM_PROP_ICONNAME: {
      const VTermStringFragment& fragment = value->string;
      if (fragment.initial) {
        pending_icon.clear();
      }
      if (pending_icon.size() < kMaxTitleBytes && fragment.str != nullptr && fragment.len != 0) {
        const size_t room = kMaxTitleBytes - pending_icon.size();
        pending_icon.append(fragment.str, std::min<size_t>(room, fragment.len));
      }
      if (fragment.final) {
        icon_name = pending_icon;
        pending_icon.clear();
      }
      break;
    }
    case VTERM_PROP_REVERSE:
      reverse_video = value->boolean != 0;
      break;
    case VTERM_PROP_CURSORSHAPE:
      if (value->number >= VTERM_PROP_CURSORSHAPE_BLOCK &&
          value->number <= VTERM_PROP_CURSORSHAPE_BAR_LEFT) {
        cursor_style = value->number - VTERM_PROP_CURSORSHAPE_BLOCK;
      }
      break;
    case VTERM_PROP_MOUSE:
      mouse_mode = std::clamp(value->number, 0, 3);
      break;
    case VTERM_PROP_FOCUSREPORT:
      focus_reporting = value->boolean != 0;
      break;
    default:
      break;
  }
  dirty = true;
  return 1;
}

int TermState::OnBell() {
  ++bell_count;
  pending_bell_event = true;
  return 1;
}

int TermState::OnResize(int new_rows, int new_cols) {
  (void)new_rows;
  (void)new_cols;
  dirty = true;
  return 1;
}

int TermState::OnPushLine(int cols_count, const VTermScreenCell* cells, bool continuation) {
  if (cells == nullptr || cols_count <= 0) {
    return 1;
  }
  StoredRow row;
  row.cells.resize(static_cast<size_t>(cols_count));
  for (int col = 0; col < cols_count; ++col) {
    row.cells[static_cast<size_t>(col)] = NormalizeCell(cells[col]);
  }
  row.continuation = continuation;
  if (!screen_links.empty() && rows > 0 && cols == cols_count) {
    const int source_row = std::clamp(push_row_index, 0, rows - 1);
    ++push_row_index;
    const size_t base = static_cast<size_t>(source_row) * static_cast<size_t>(cols_count);
    if (base + static_cast<size_t>(cols_count) <= screen_links.size()) {
      bool any = false;
      for (int col = 0; col < cols_count; ++col) {
        if (screen_links[base + static_cast<size_t>(col)] != 0) {
          any = true;
          break;
        }
      }
      if (any) {
        row.links.assign(screen_links.begin() + static_cast<ptrdiff_t>(base),
                         screen_links.begin() + static_cast<ptrdiff_t>(base + cols_count));
      }
    }
  }
  try {
    scrollback.push_back(std::move(row));
  } catch (...) {
    return 0;
  }
  ++pending_scroll_pushes;
  TrimScrollback();
  dirty = true;
  return 1;
}

int TermState::OnPopLine(int cols_count, VTermScreenCell* cells) {
  if (cells == nullptr || cols_count <= 0 || scrollback.empty()) {
    return 0;
  }
  StoredRow& row = scrollback.back();
  for (int col = 0; col < cols_count; ++col) {
    std::memset(&cells[col], 0, sizeof(cells[col]));
    cells[col].width = 1;
  }
  const int limit = std::min(cols_count, static_cast<int>(row.cells.size()));
  for (int col = 0; col < limit; ++col) {
    const TermCell& source = row.cells[static_cast<size_t>(col)];
    if (source.width == 0) {
      cells[col].chars[0] = kContinuationMarker;
      cells[col].width = 1;
      continue;
    }
    ScreenCellFromTermCell(source, &cells[col]);
    if (source.width == 2 && col + 1 < cols_count) {
      cells[col].width = 2;
    }
  }
  scrollback.pop_back();
  dirty = true;
  return 1;
}

int TermState::OnSbClear() {
  scrollback.clear();
  scroll_offset = 0;
  dirty = true;
  return 1;
}

void TermState::OnOutput(const char* data, size_t size) {
  if (data == nullptr || size == 0) {
    return;
  }
  EmitOutput(data, size);
}

int TermState::OnOscFallback(int command, VTermStringFragment frag) {
  if (frag.initial) {
    osc_generic_command = command;
    osc_generic_buffer.clear();
    osc8_buffer.clear();
  }
  const size_t limit = command == 8 ? kMaxOsc8Bytes : kMaxOscGenericBytes;
  std::string& target = command == 8 ? osc8_buffer : osc_generic_buffer;
  if (target.size() < limit && frag.str != nullptr && frag.len != 0) {
    const size_t room = limit - target.size();
    target.append(frag.str, std::min<size_t>(room, frag.len));
  }
  if (!frag.final) {
    return 1;
  }
  if (command == 8) {
    const size_t separator = osc8_buffer.find(';');
    std::string_view uri;
    if (separator != std::string::npos) {
      uri = std::string_view(osc8_buffer).substr(separator + 1);
    }
    active_link_id = uri.empty() ? 0 : LinkId(uri);
    osc8_buffer.clear();
    return 1;
  }
  if (command == 4) {
    size_t pos = 0;
    while (pos < osc_generic_buffer.size()) {
      size_t sep = osc_generic_buffer.find(';', pos);
      if (sep == std::string::npos) {
        break;
      }
      const std::string index_text = osc_generic_buffer.substr(pos, sep - pos);
      const size_t next = osc_generic_buffer.find(';', sep + 1);
      const std::string spec = osc_generic_buffer.substr(
          sep + 1, next == std::string::npos ? std::string::npos : next - sep - 1);
      int palette_index = -1;
      try {
        palette_index = std::stoi(index_text);
      } catch (...) {
        palette_index = -1;
      }
      if (palette_index >= 0 && palette_index < 256) {
        if (spec == "?") {
          const wy_color color = palette[static_cast<size_t>(palette_index)];
          char response[96] = {};
          const int length = std::snprintf(
              response, sizeof(response), "\x1b]4;%d;rgb:%04x/%04x/%04x\x07", palette_index,
              static_cast<unsigned>(color.r) * 257u, static_cast<unsigned>(color.g) * 257u,
              static_cast<unsigned>(color.b) * 257u);
          if (length > 0) {
            EmitOutput(response, static_cast<size_t>(length));
          }
        } else {
          wy_color color = {};
          if (ParseOscColor(spec, &color)) {
            palette[static_cast<size_t>(palette_index)] = color;
            dirty = true;
          }
        }
      }
      if (next == std::string::npos) {
        break;
      }
      pos = next + 1;
    }
    osc_generic_buffer.clear();
    return 1;
  }
  if (command == 10 || command == 11 || command == 12) {
    wy_color* target_color =
        command == 10 ? &foreground : (command == 11 ? &background : &cursor_color);
    if (osc_generic_buffer == "?") {
      char response[96] = {};
      const int length = std::snprintf(response, sizeof(response), "\x1b]%d;rgb:%04x/%04x/%04x\x07",
                                       command, static_cast<unsigned>(target_color->r) * 257u,
                                       static_cast<unsigned>(target_color->g) * 257u,
                                       static_cast<unsigned>(target_color->b) * 257u);
      if (length > 0) {
        EmitOutput(response, static_cast<size_t>(length));
      }
    } else {
      wy_color color = {};
      if (ParseOscColor(osc_generic_buffer, &color)) {
        *target_color = color;
        dirty = true;
      }
    }
    osc_generic_buffer.clear();
    return 1;
  }
  if (command == 104) {
    if (osc_generic_buffer.empty()) {
      ResetPalette();
    } else {
      size_t pos = 0;
      while (pos <= osc_generic_buffer.size()) {
        const size_t sep = osc_generic_buffer.find(';', pos);
        const std::string item = osc_generic_buffer.substr(
            pos, sep == std::string::npos ? std::string::npos : sep - pos);
        int palette_index = -1;
        try {
          palette_index = std::stoi(item);
        } catch (...) {
          palette_index = -1;
        }
        if (palette_index >= 0 && palette_index < 256) {
          palette[static_cast<size_t>(palette_index)] = DefaultTermColor(palette_index);
        }
        if (sep == std::string::npos) {
          break;
        }
        pos = sep + 1;
      }
    }
    dirty = true;
    osc_generic_buffer.clear();
    return 1;
  }
  if (command == 110 || command == 111 || command == 112) {
    if (command == 110) {
      foreground = wy_color{204, 204, 204, 255};
    } else if (command == 111) {
      background = wy_color{12, 12, 12, 255};
    } else {
      cursor_color = wy_color{245, 245, 245, 255};
    }
    dirty = true;
    osc_generic_buffer.clear();
    return 1;
  }
  osc_generic_buffer.clear();
  return 1;
}

int TermState::OnSelectionSet(VTermSelectionMask mask, VTermStringFragment frag) {
  if (frag.initial) {
    osc52_text.clear();
    osc52_mask = static_cast<uint32_t>(mask);
    osc52_fragment_active = true;
  }
  if (frag.str != nullptr && frag.len != 0 && osc52_text.size() < kMaxClipboardBytes) {
    const size_t room = kMaxClipboardBytes - osc52_text.size();
    osc52_text.append(frag.str, std::min<size_t>(room, frag.len));
  }
  if (frag.final) {
    pending_clipboard_text = osc52_text;
    pending_clipboard_mask = static_cast<uint32_t>(mask);
    pending_clipboard_event = true;
    osc52_text.clear();
    osc52_fragment_active = false;
  }
  return 1;
}

int TermState::OnSelectionQuery(VTermSelectionMask mask) {
  std::string text;
  if (!ReadClipboardText(&text)) {
    text.clear();
  }
  if (text.size() > kMaxClipboardBytes) {
    text.resize(kMaxClipboardBytes);
  }
  const size_t clamped = std::min<size_t>(text.size(), 0x3FFFFFFFu);
  VTermStringFragment fragment = {};
  fragment.str = text.empty() ? "" : text.data();
  fragment.len = static_cast<unsigned int>(clamped & 0x3FFFFFFFu);
  fragment.initial = true;
  fragment.final = true;
  vterm_state_send_selection(vstate, mask, fragment);
  return 1;
}

void TermState::EmitOutput(const char* bytes, size_t len) {
  if (bytes == nullptr || len == 0) {
    return;
  }
  try {
    pending_output.append(bytes, len);
  } catch (...) {
    return;
  }
}

void TermState::EmitEvent(uint32_t event_id, const wy_value* payload, const std::string* text,
                          int32_t index, uint64_t modifiers) {
  DispatchComponentEvent(ctx, host, event_id, payload, text, nullptr, index, modifiers);
}

wy_status TermState::FlushPending() {
  if (flushing) {
    flush_again = true;
    return WY_OK;
  }
  flushing = true;
  wy_status result = WY_OK;
  try {
    for (int pass = 0; pass < 128; ++pass) {
      flush_again = false;
      if (!pending_output.empty()) {
        std::string chunk;
        chunk.swap(pending_output);
        try {
          output_queue.append(chunk);
          if (output_queue.size() > kMaxPendingOutputBytes) {
            output_queue.erase(0, output_queue.size() - kMaxPendingOutputBytes);
          }
        } catch (...) {
          result = WY_ERR_OUT_OF_MEMORY;
        }
        EmitEvent(WY_COMPONENT_EVENT_TERM_OUTPUT, nullptr, &chunk, 0, 0);
      }
      if (pending_title_event_valid) {
        pending_title_event_valid = false;
        std::string title_text = pending_title_event;
        pending_title_event.clear();
        EmitEvent(WY_COMPONENT_EVENT_TERM_TITLE_CHANGED, nullptr, &title_text, 0, 0);
      }
      if (pending_clipboard_event) {
        pending_clipboard_event = false;
        std::string clipboard_text = pending_clipboard_text;
        pending_clipboard_text.clear();
        wy_value payload = wy_value_i64(static_cast<int64_t>(pending_clipboard_mask));
        EmitEvent(WY_COMPONENT_EVENT_TERM_CLIPBOARD, &payload, &clipboard_text, 0, 0);
        if (osc52_clipboard && ctx != nullptr) {
          (void)wy_context_clipboard_write_text(
              ctx, clipboard_text.empty() ? "" : clipboard_text.data(),
              static_cast<uint32_t>(std::min<size_t>(clipboard_text.size(), kMaxClipboardBytes)));
        }
      }
      if (pending_bell_event) {
        pending_bell_event = false;
        wy_value payload = wy_value_i64(static_cast<int64_t>(bell_count));
        EmitEvent(WY_COMPONENT_EVENT_TERM_BELL, &payload, nullptr, 0, 0);
      }
      if (pending_resize_event) {
        pending_resize_event = false;
        wy_value payload = wy_value_zero();
        payload.kind = WY_VALUE_RECT;
        payload.rect = wy_rect{0.0f, 0.0f, static_cast<float>(pending_resize_cols),
                               static_cast<float>(pending_resize_rows)};
        EmitEvent(WY_COMPONENT_EVENT_TERM_RESIZE, &payload, nullptr, 0, 0);
      }
      if (dirty) {
        dirty = false;
        RenderCanvas();
        UpdateA11y();
        ComponentData* data = DataFor(ctx, host);
        if (data != nullptr) {
          UpdateImeMetrics(*data);
          if (focused) {
            PublishImeMetrics(*data);
          }
        }
      }
      if (!flush_again && pending_output.empty() && !pending_title_event_valid &&
          !pending_clipboard_event && !pending_bell_event && !pending_resize_event && !dirty) {
        break;
      }
      if (pass == 127) {
        result = WY_ERR_LIMIT;
      }
    }
  } catch (...) {
    result = WY_ERR_OUT_OF_MEMORY;
  }
  flushing = false;
  return result;
}

wy_status TermState::FeedBytes(const char* bytes, size_t len) {
  if (bytes == nullptr && len != 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (len == 0) {
    return WY_OK;
  }
  if (len > kMaxInputWriteBytes) {
    return WY_ERR_LIMIT;
  }
  try {
    std::string decoded;
    SanitizeUtf8(std::string(bytes, len), &pending_utf8, &decoded);
    if (decoded.empty()) {
      return WY_OK;
    }
    std::string filtered;
    filtered.reserve(decoded.size());
    auto emit_can = [&filtered]() { filtered.push_back(static_cast<char>(0x18)); };
    for (char raw : decoded) {
      const unsigned char value = static_cast<unsigned char>(raw);
      switch (filter_state) {
        case FilterState::kGround:
          filtered.push_back(raw);
          if (value == 0x1b) {
            filter_state = FilterState::kEscape;
          }
          break;
        case FilterState::kEscape:
          filtered.push_back(raw);
          if (value == 0x1b) {
            filter_state = FilterState::kEscape;
          } else if (value == '[') {
            filter_state = FilterState::kCsi;
            csi_args = 0;
            csi_digits = 0;
            csi_buffer.clear();
          } else if (value == ']' || value == 'P' || value == '_' || value == '^' || value == 'X') {
            filter_state = FilterState::kString;
            string_bytes = 0;
          } else if (value >= 0x20 && value <= 0x2f) {
            /* Escape intermediate byte: keep collecting. */
          } else {
            if (value == '=') {
              application_keypad = true;
            } else if (value == '>') {
              application_keypad = false;
            } else if (value == 'c') {
              application_cursor = false;
              application_keypad = false;
              auto_wrap = true;
              reverse_video = false;
              origin_mode = false;
              bracketed_paste = false;
              focus_reporting = false;
              mouse_mode = 0;
              cursor_visible = true;
              cursor_blink = true;
            }
            filter_state = FilterState::kGround;
          }
          break;
        case FilterState::kCsi: {
          if (value >= 0x40 && value <= 0x7e) {
            filtered.push_back(raw);
            if ((value == 'h' || value == 'l') && !csi_buffer.empty() && csi_buffer[0] == '?') {
              ApplyPrivateModes(std::string_view(csi_buffer).substr(1), value == 'h');
            }
            filter_state = FilterState::kGround;
            csi_buffer.clear();
            break;
          }
          if (value == 0x1b) {
            filtered.push_back(raw);
            filter_state = FilterState::kEscape;
            csi_buffer.clear();
            break;
          }
          if (value == 0x18 || value == 0x1a) {
            filtered.push_back(raw);
            filter_state = FilterState::kGround;
            csi_buffer.clear();
            break;
          }
          bool overflow = false;
          if (value == ';' || value == ':') {
            if (csi_args >= kMaxCsiSeparators) {
              overflow = true;
            } else {
              ++csi_args;
            }
            csi_digits = 0;
          } else if (value >= '0' && value <= '9') {
            ++csi_digits;
            if (csi_digits > kMaxCsiDigits) {
              overflow = true;
            }
          } else {
            csi_digits = 0;
          }
          if (overflow) {
            emit_can();
            filter_state = FilterState::kCsiDrop;
            csi_buffer.clear();
          } else {
            filtered.push_back(raw);
            if (csi_buffer.size() < 64) {
              csi_buffer.push_back(raw);
            }
          }
          break;
        }
        case FilterState::kCsiDrop:
          if (value == 0x1b) {
            filtered.push_back(raw);
            filter_state = FilterState::kEscape;
          } else if (value == 0x18 || value == 0x1a) {
            filtered.push_back(raw);
            filter_state = FilterState::kGround;
          } else if (value >= 0x40 && value <= 0x7e) {
            filter_state = FilterState::kGround;
          }
          break;
        case FilterState::kString:
          filtered.push_back(raw);
          if (value == 0x07) {
            filter_state = FilterState::kGround;
          } else if (value == 0x1b) {
            filter_state = FilterState::kStringEscape;
          } else if (value == 0x18 || value == 0x1a) {
            filter_state = FilterState::kGround;
          } else {
            ++string_bytes;
            if (string_bytes > kMaxStringBytes) {
              emit_can();
              filter_state = FilterState::kStringDrop;
            }
          }
          break;
        case FilterState::kStringEscape:
          filtered.push_back(raw);
          if (value == '\\') {
            filter_state = FilterState::kGround;
          } else if (value != 0x1b) {
            filter_state = FilterState::kString;
          }
          break;
        case FilterState::kStringDrop:
          if (value == 0x07) {
            filter_state = FilterState::kGround;
          } else if (value == 0x1b) {
            filter_state = FilterState::kStringDropEscape;
          }
          break;
        case FilterState::kStringDropEscape:
          if (value == '\\') {
            filter_state = FilterState::kGround;
          } else if (value != 0x1b) {
            filter_state = FilterState::kStringDrop;
          }
          break;
      }
    }
    if (!filtered.empty() && vt != nullptr) {
      push_row_index = 0;
      pending_scroll_pushes = 0;
      pending_scroll_trims = 0;
      vterm_input_write(vt, filtered.data(), filtered.size());
      if (scroll_offset > 0 && pending_scroll_pushes > 0) {
        scroll_offset = std::min(MaxScrollOffset(), scroll_offset + pending_scroll_pushes);
      }
      scroll_offset = std::clamp(scroll_offset, 0, MaxScrollOffset());
      dirty = true;
    }
  } catch (...) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  return FlushPending();
}

void TermState::MeasureCell() {
  float measured_width = 0.0f;
  float ascent = font_size * 0.8f;
  float descent = font_size * 0.2f;
  float line_height = font_size * 1.2f;
  if (ctx != nullptr) {
    wy_text_style style = {};
    wy_text_style_init(&style);
    style.font = font_handle;
    style.size = font_size > 0.0f ? font_size : 15.0f;
    wy_text_metrics metrics = {};
    metrics.struct_size = sizeof(metrics);
    if (wy_text_measure(ctx, "M", 1, &style, 0.0f, 0, &metrics) == WY_OK) {
      if (std::isfinite(metrics.width) && metrics.width > 0.0f) {
        measured_width = metrics.width;
      }
      if (std::isfinite(metrics.ascent) && metrics.ascent > 0.0f) {
        ascent = metrics.ascent;
      }
      if (std::isfinite(metrics.descent) && metrics.descent > 0.0f) {
        descent = metrics.descent;
      }
      if (std::isfinite(metrics.line_height) && metrics.line_height > 0.0f) {
        line_height = metrics.line_height;
      }
    }
  }
  if (cell_width_override > 0.0f) {
    cell_width = cell_width_override;
  } else if (measured_width > 0.0f) {
    cell_width = measured_width;
  } else {
    cell_width = std::max(1.0f, font_size * 0.6f);
  }
  if (cell_height_override > 0.0f) {
    cell_height = cell_height_override;
  } else {
    cell_height = std::max(1.0f, std::max(line_height, ascent + descent));
  }
  const float box = std::max(cell_height, ascent + descent);
  baseline = (cell_height - box) * 0.5f + ascent;
  if (!std::isfinite(cell_width) || cell_width <= 0.0f) {
    cell_width = 9.0f;
  }
  if (!std::isfinite(cell_height) || cell_height <= 0.0f) {
    cell_height = 18.0f;
  }
  if (!std::isfinite(baseline)) {
    baseline = font_size * 0.8f;
  }
}

void TermState::FitToLayout() {
  if (!auto_fit || ctx == nullptr || host == 0) {
    return;
  }
  const Node* host_node = FindNode(ctx, host);
  if (host_node == nullptr) {
    return;
  }
  float width = 0.0f;
  float height = 0.0f;
  const Node* canvas = canvas_node != 0 ? FindNode(ctx, canvas_node) : nullptr;
  if (canvas != nullptr && canvas->layout.w > 0.0f && canvas->layout.h > 0.0f) {
    width = canvas->layout.w;
    height = canvas->layout.h;
  } else {
    width = host_node->layout.w - host_node->style.border_width[1] -
            host_node->style.border_width[3] - host_node->style.padding[1] -
            host_node->style.padding[3];
    height = host_node->layout.h - host_node->style.border_width[0] -
             host_node->style.border_width[2] - host_node->style.padding[0] -
             host_node->style.padding[2];
  }
  if (width <= 0.0f || height <= 0.0f || cell_width <= 0.0f || cell_height <= 0.0f) {
    return;
  }
  int desired_cols = static_cast<int>(std::floor(width / cell_width));
  int desired_rows = static_cast<int>(std::floor(height / cell_height));
  desired_cols = std::clamp(desired_cols, kMinCols, kMaxCols);
  desired_rows = std::clamp(desired_rows, kMinRows, kMaxRows);
  if (desired_cols != cols || desired_rows != rows) {
    ResizeGrid(desired_cols, desired_rows, false);
  }
}

void TermState::ReflowScrollback(int new_cols) {
  if (new_cols <= 0 || scrollback.empty()) {
    return;
  }
  try {
    std::vector<StoredRow> reflowed;
    size_t index = 0;
    while (index < scrollback.size()) {
      const StoredRow& first = scrollback[index];
      if (RowHasLineMode(first)) {
        StoredRow physical;
        physical.continuation = first.continuation;
        physical.cells.resize(static_cast<size_t>(new_cols));
        for (int col = 0; col < new_cols; ++col) {
          physical.cells[static_cast<size_t>(col)].width = 1;
          if (col < static_cast<int>(first.cells.size())) {
            TermCell cell = first.cells[static_cast<size_t>(col)];
            if (cell.width == 0 && col > 0) {
              cell = TermCell{};
              cell.width = 1;
            }
            if (cell.width == 2 && col + 1 >= new_cols) {
              cell.width = 1;
            }
            physical.cells[static_cast<size_t>(col)] = cell;
          }
        }
        reflowed.push_back(std::move(physical));
        ++index;
        continue;
      }
      size_t end = index + 1;
      while (end < scrollback.size() && scrollback[end].continuation &&
             !RowHasLineMode(scrollback[end])) {
        ++end;
      }
      std::vector<TermCell> logical;
      for (size_t row_index = index; row_index < end; ++row_index) {
        const StoredRow& row = scrollback[row_index];
        for (const TermCell& cell : row.cells) {
          if (cell.width == 0) {
            continue;
          }
          logical.push_back(cell);
        }
      }
      while (!logical.empty() && IsBlankCell(logical.back())) {
        logical.pop_back();
      }
      if (logical.empty()) {
        StoredRow blank;
        blank.cells = BlankCells(new_cols);
        reflowed.push_back(std::move(blank));
      } else {
        StoredRow current;
        current.cells.reserve(static_cast<size_t>(new_cols));
        auto flush_row = [&]() {
          while (static_cast<int>(current.cells.size()) < new_cols) {
            TermCell blank;
            blank.width = 1;
            current.cells.push_back(blank);
          }
          current.continuation =
              !reflowed.empty() && !current.cells.empty() && current.continuation;
          reflowed.push_back(std::move(current));
          current = StoredRow{};
          current.cells.reserve(static_cast<size_t>(new_cols));
        };
        bool first_row = true;
        for (const TermCell& original : logical) {
          TermCell cell = original;
          if (cell.width != 2) {
            cell.width = 1;
          }
          if (cell.width == 2 && new_cols == 1) {
            cell.width = 1;
          }
          if (cell.width == 2 && static_cast<int>(current.cells.size()) == new_cols - 1) {
            flush_row();
          }
          if (static_cast<int>(current.cells.size()) >= new_cols) {
            flush_row();
          }
          current.continuation = !first_row;
          current.cells.push_back(cell);
          if (cell.width == 2) {
            TermCell continuation;
            continuation.width = 0;
            continuation.chars[0] = kContinuationMarker;
            current.cells.push_back(continuation);
          }
          first_row = false;
          if (static_cast<int>(current.cells.size()) >= new_cols) {
            flush_row();
            first_row = false;
          }
        }
        if (!current.cells.empty()) {
          flush_row();
        }
        if (!reflowed.empty()) {
          /* First row of a logical line is not a continuation. */
          const size_t last_row = reflowed.size() - 1;
          size_t start = last_row;
          while (start > 0 && reflowed[start].continuation) {
            --start;
          }
          reflowed[start].continuation = false;
        }
      }
      index = end;
    }
    scrollback = std::move(reflowed);
  } catch (...) {
    if (ctx != nullptr) {
      SetError(ctx, WY_ERR_OUT_OF_MEMORY, "terminal reflow allocation failed");
    }
  }
}

void TermState::ResizeGrid(int new_cols, int new_rows, bool emit_event) {
  if (new_cols < kMinCols || new_cols > kMaxCols || new_rows < kMinRows || new_rows > kMaxRows) {
    return;
  }
  if (new_cols == cols && new_rows == rows) {
    return;
  }
  const int old_cols = cols;
  const int old_rows = rows;
  ClearLinks();
  ClearSelection(false);
  ClearSearch(false);
  ClearComposition();
  push_row_index = 0;
  pending_scroll_pushes = 0;
  pending_scroll_trims = 0;
  if (vt != nullptr) {
    vterm_set_size(vt, new_rows, new_cols);
    int actual_rows = new_rows;
    int actual_cols = new_cols;
    vterm_get_size(vt, &actual_rows, &actual_cols);
    rows = actual_rows;
    cols = actual_cols;
  } else {
    rows = new_rows;
    cols = new_cols;
  }
  try {
    screen_links.assign(static_cast<size_t>(rows) * static_cast<size_t>(cols), 0u);
  } catch (...) {
    screen_links.clear();
    if (ctx != nullptr) {
      SetError(ctx, WY_ERR_OUT_OF_MEMORY, "terminal link grid allocation failed");
    }
  }
  if (cols != old_cols) {
    if (reflow_enabled) {
      ReflowScrollback(cols);
    } else {
      try {
        for (StoredRow& row : scrollback) {
          std::vector<TermCell> resized(static_cast<size_t>(cols));
          for (int col = 0; col < cols; ++col) {
            resized[static_cast<size_t>(col)].width = 1;
            if (col < static_cast<int>(row.cells.size())) {
              resized[static_cast<size_t>(col)] = row.cells[static_cast<size_t>(col)];
            }
          }
          row.cells = std::move(resized);
          row.links.clear();
        }
      } catch (...) {
        if (ctx != nullptr) {
          SetError(ctx, WY_ERR_OUT_OF_MEMORY, "terminal scrollback resize failed");
        }
      }
    }
  }
  (void)old_rows;
  scroll_offset = std::clamp(scroll_offset, 0, MaxScrollOffset());
  dirty = true;
  if (emit_event) {
    pending_resize_event = true;
    pending_resize_cols = cols;
    pending_resize_rows = rows;
  }
}

void TermState::TrimScrollback() {
  if (scrollback_limit < 0) {
    scrollback_limit = 0;
  }
  while (static_cast<int>(scrollback.size()) > scrollback_limit) {
    scrollback.erase(scrollback.begin());
    ++pending_scroll_trims;
    if (selection_active) {
      --sel_start_row;
      --sel_end_row;
      if (sel_end_row < 0) {
        ClearSelection(false);
      }
    }
  }
  if (static_cast<int>(scrollback.size()) > scrollback_limit) {
    scrollback.resize(static_cast<size_t>(scrollback_limit));
  }
  scroll_offset = std::clamp(scroll_offset, 0, MaxScrollOffset());
}

int TermState::BufferRows() const {
  if (alt_screen) {
    return rows;
  }
  return static_cast<int>(scrollback.size()) + rows;
}

int TermState::MaxScrollOffset() const {
  if (alt_screen) {
    return 0;
  }
  return std::min(static_cast<int>(scrollback.size()), std::max(0, BufferRows() - rows));
}

int TermState::ViewportTopBufferRow() const {
  if (alt_screen) {
    return 0;
  }
  return std::max(0, static_cast<int>(scrollback.size()) - scroll_offset);
}

int TermState::ScreenRowForBufferRow(int buffer_row) const {
  if (alt_screen) {
    return buffer_row;
  }
  return buffer_row - static_cast<int>(scrollback.size());
}

int TermState::BufferRowForScreenRow(int screen_row) const {
  if (alt_screen) {
    return screen_row;
  }
  return static_cast<int>(scrollback.size()) + screen_row;
}

bool TermState::BufferRowIsContinuation(int buffer_row) const {
  if (buffer_row < 0 || buffer_row >= BufferRows()) {
    return false;
  }
  if (!alt_screen && buffer_row < static_cast<int>(scrollback.size())) {
    return scrollback[static_cast<size_t>(buffer_row)].continuation;
  }
  const int screen_row = ScreenRowForBufferRow(buffer_row);
  if (vstate != nullptr && screen_row >= 0 && screen_row < rows) {
    const VTermLineInfo* info = vterm_state_get_lineinfo(vstate, screen_row);
    if (info != nullptr) {
      return info->continuation != 0;
    }
  }
  return false;
}

void TermState::ReadBufferRow(int buffer_row, std::vector<TermCell>* cells,
                              std::vector<uint32_t>* links) const {
  if (cells == nullptr) {
    return;
  }
  cells->clear();
  if (links != nullptr) {
    links->clear();
  }
  if (buffer_row < 0 || buffer_row >= BufferRows() || cols <= 0) {
    return;
  }
  if (!alt_screen && buffer_row < static_cast<int>(scrollback.size())) {
    const StoredRow& row = scrollback[static_cast<size_t>(buffer_row)];
    *cells = row.cells;
    if (static_cast<int>(cells->size()) < cols) {
      cells->resize(static_cast<size_t>(cols));
      for (size_t index = 0; index < cells->size(); ++index) {
        (*cells)[index].width = 1;
      }
    } else if (static_cast<int>(cells->size()) > cols) {
      cells->resize(static_cast<size_t>(cols));
    }
    if (links != nullptr && row.links.size() == static_cast<size_t>(cols)) {
      *links = row.links;
    }
    return;
  }
  const int screen_row = ScreenRowForBufferRow(buffer_row);
  if (screen == nullptr || screen_row < 0 || screen_row >= rows) {
    return;
  }
  cells->resize(static_cast<size_t>(cols));
  for (int col = 0; col < cols; ++col) {
    VTermScreenCell cell = {};
    VTermPos pos = {};
    pos.row = screen_row;
    pos.col = col;
    (void)vterm_screen_get_cell(screen, pos, &cell);
    (*cells)[static_cast<size_t>(col)] = NormalizeCell(cell);
  }
  if (links != nullptr &&
      screen_links.size() == static_cast<size_t>(rows) * static_cast<size_t>(cols)) {
    const size_t base = static_cast<size_t>(screen_row) * static_cast<size_t>(cols);
    links->assign(screen_links.begin() + static_cast<ptrdiff_t>(base),
                  screen_links.begin() + static_cast<ptrdiff_t>(base + static_cast<size_t>(cols)));
  }
}

bool TermState::CellText(const TermCell& cell, std::string* out) const {
  if (out == nullptr) {
    return false;
  }
  out->clear();
  if (cell.width == 0 || cell.chars[0] == 0 || cell.chars[0] == kContinuationMarker) {
    return false;
  }
  for (int index = 0; index < VTERM_MAX_CHARS_PER_CELL; ++index) {
    const uint32_t codepoint = cell.chars[index];
    if (codepoint == 0) {
      break;
    }
    AppendUtf8(codepoint, out);
  }
  return !out->empty();
}

std::string TermState::RowText(int buffer_row, bool trim_trailing) const {
  std::string text;
  std::vector<TermCell> cells;
  ReadBufferRow(buffer_row, &cells, nullptr);
  std::string cell_text;
  for (const TermCell& cell : cells) {
    if (CellText(cell, &cell_text)) {
      text.append(cell_text);
    } else if (cell.width != 0) {
      text.push_back(' ');
    }
  }
  if (trim_trailing) {
    while (!text.empty() && text.back() == ' ') {
      text.pop_back();
    }
  }
  return text;
}

bool TermState::CellAt(int buffer_row, int col, TermCell* out, uint32_t* out_link) const {
  if (buffer_row < 0 || buffer_row >= BufferRows() || col < 0 || col >= cols) {
    return false;
  }
  if (!alt_screen && buffer_row < static_cast<int>(scrollback.size())) {
    const StoredRow& row = scrollback[static_cast<size_t>(buffer_row)];
    if (col >= static_cast<int>(row.cells.size())) {
      return false;
    }
    if (out != nullptr) {
      *out = row.cells[static_cast<size_t>(col)];
    }
    if (out_link != nullptr) {
      *out_link =
          col < static_cast<int>(row.links.size()) ? row.links[static_cast<size_t>(col)] : 0u;
    }
    return true;
  }
  const int screen_row = ScreenRowForBufferRow(buffer_row);
  if (screen == nullptr || screen_row < 0 || screen_row >= rows) {
    return false;
  }
  VTermScreenCell cell = {};
  VTermPos pos = {};
  pos.row = screen_row;
  pos.col = col;
  if (!vterm_screen_get_cell(screen, pos, &cell)) {
    return false;
  }
  if (out != nullptr) {
    *out = NormalizeCell(cell);
  }
  if (out_link != nullptr) {
    const size_t offset =
        static_cast<size_t>(screen_row) * static_cast<size_t>(cols) + static_cast<size_t>(col);
    *out_link = offset < screen_links.size() ? screen_links[offset] : 0u;
  }
  return true;
}

bool TermState::LinkAtCell(int buffer_row, int col, std::string* out_uri) const {
  if (out_uri == nullptr) {
    return false;
  }
  out_uri->clear();
  uint32_t link_id = 0;
  if (!CellAt(buffer_row, col, nullptr, &link_id) || link_id == 0) {
    return false;
  }
  const std::string* uri = LinkUri(link_id);
  if (uri == nullptr || uri->empty()) {
    return false;
  }
  *out_uri = *uri;
  return true;
}

std::vector<LinkSpan> TermState::CollectLinks() const {
  std::vector<LinkSpan> links;
  const int total_rows = BufferRows();
  const int total_cols = cols;
  if (total_rows <= 0 || total_cols <= 0) {
    return links;
  }
  for (int row = 0; row < total_rows && static_cast<int>(links.size()) < kMaxLinks; ++row) {
    int col = 0;
    while (col < total_cols && static_cast<int>(links.size()) < kMaxLinks) {
      uint32_t id = 0;
      (void)CellAt(row, col, nullptr, &id);
      if (id == 0) {
        ++col;
        continue;
      }
      const std::string* uri = LinkUri(id);
      if (uri == nullptr || uri->empty()) {
        ++col;
        continue;
      }
      const int start_col = col;
      while (col < total_cols) {
        uint32_t next_id = 0;
        (void)CellAt(row, col, nullptr, &next_id);
        if (next_id != id) {
          break;
        }
        ++col;
      }
      LinkSpan span;
      span.start_row = row;
      span.start_col = start_col;
      span.end_row = row;
      span.end_col = col;
      span.uri = *uri;
      if (!links.empty()) {
        LinkSpan& previous = links.back();
        if (previous.uri == span.uri && previous.end_row + 1 == span.start_row &&
            previous.end_col == total_cols && span.start_col == 0) {
          previous.end_row = span.end_row;
          previous.end_col = span.end_col;
          continue;
        }
      }
      links.push_back(std::move(span));
    }
  }
  return links;
}

void TermState::OrderedSelection(int* start_row, int* start_col, int* end_row, int* end_col) const {
  if (start_row != nullptr) {
    *start_row = sel_start_row;
  }
  if (start_col != nullptr) {
    *start_col = sel_start_col;
  }
  if (end_row != nullptr) {
    *end_row = sel_end_row;
  }
  if (end_col != nullptr) {
    *end_col = sel_end_col;
  }
  if (start_row == nullptr || start_col == nullptr || end_row == nullptr || end_col == nullptr) {
    return;
  }
  if (sel_end_row < sel_start_row ||
      (sel_end_row == sel_start_row && sel_end_col < sel_start_col)) {
    *start_row = sel_end_row;
    *start_col = sel_end_col;
    *end_row = sel_start_row;
    *end_col = sel_start_col;
  }
}

bool TermState::CellSelected(int buffer_row, int col) const {
  if (!selection_active) {
    return false;
  }
  if (selection_block) {
    const int first_row = std::min(sel_start_row, sel_end_row);
    const int last_row = std::max(sel_start_row, sel_end_row);
    const int first_col = std::min(sel_start_col, sel_end_col);
    const int last_col = std::max(sel_start_col, sel_end_col);
    return buffer_row >= first_row && buffer_row <= last_row && col >= first_col && col < last_col;
  }
  int start_row = 0;
  int start_col = 0;
  int end_row = 0;
  int end_col = 0;
  OrderedSelection(&start_row, &start_col, &end_row, &end_col);
  if (buffer_row < start_row || buffer_row > end_row) {
    return false;
  }
  if (start_row == end_row) {
    return col >= start_col && col < end_col;
  }
  if (buffer_row == start_row) {
    return col >= start_col;
  }
  if (buffer_row == end_row) {
    return col < end_col;
  }
  return true;
}

bool TermState::CellSearchMatch(int buffer_row, int col) const {
  for (const SearchMatch& match : search_matches) {
    if (buffer_row < match.start_row || buffer_row > match.end_row) {
      continue;
    }
    if (match.start_row == match.end_row) {
      if (buffer_row == match.start_row && col >= match.start_col && col < match.end_col) {
        return true;
      }
      continue;
    }
    if (buffer_row == match.start_row && col >= match.start_col) {
      return true;
    }
    if (buffer_row == match.end_row && col < match.end_col) {
      return true;
    }
    if (buffer_row > match.start_row && buffer_row < match.end_row) {
      return true;
    }
  }
  return false;
}

std::string TermState::SelectedText() const {
  if (!selection_active) {
    return std::string();
  }
  int start_row = 0;
  int start_col = 0;
  int end_row = 0;
  int end_col = 0;
  OrderedSelection(&start_row, &start_col, &end_row, &end_col);
  const int first_row = selection_block ? std::min(sel_start_row, sel_end_row) : start_row;
  const int last_row = selection_block ? std::max(sel_start_row, sel_end_row) : end_row;
  const int first_col = selection_block ? std::min(sel_start_col, sel_end_col) : start_col;
  const int last_col = selection_block ? std::max(sel_start_col, sel_end_col) : end_col;
  std::string result;
  try {
    for (int row = first_row; row <= last_row && row < BufferRows(); ++row) {
      if (row < 0) {
        continue;
      }
      const int row_start = selection_block ? first_col : (row == start_row ? start_col : 0);
      const int row_end = selection_block ? last_col : (row == end_row ? end_col : cols);
      std::string line;
      std::string cell_text;
      for (int col = std::max(0, row_start); col < std::min(cols, row_end); ++col) {
        TermCell cell = {};
        if (!CellAt(row, col, &cell, nullptr)) {
          continue;
        }
        if (CellText(cell, &cell_text)) {
          line.append(cell_text);
        } else if (cell.width != 0) {
          line.push_back(' ');
        }
      }
      while (!line.empty() && line.back() == ' ') {
        line.pop_back();
      }
      if (!result.empty()) {
        const bool continuation = !selection_block && BufferRowIsContinuation(row);
        if (!continuation) {
          result.push_back('\n');
        }
      }
      result.append(line);
    }
  } catch (...) {
    return std::string();
  }
  return result;
}

void TermState::ClearSelection(bool emit_event) {
  if (!selection_active) {
    return;
  }
  selection_active = false;
  dragging = false;
  if (emit_event) {
    wy_value payload = wy_value_i64(0);
    EmitEvent(WY_EVENT_SELECTION_CHANGED, &payload, nullptr);
  }
  dirty = true;
}

void TermState::SetSelection(int start_row, int start_col, int end_row, int end_col,
                             bool emit_event) {
  const int total_rows = BufferRows();
  if (total_rows <= 0 || cols <= 0) {
    selection_active = false;
    return;
  }
  auto clamp_row = [total_rows](int row) { return std::clamp(row, 0, total_rows - 1); };
  auto clamp_col = [this](int col) { return std::clamp(col, 0, cols); };
  sel_start_row = clamp_row(start_row);
  sel_end_row = clamp_row(end_row);
  sel_start_col = clamp_col(start_col);
  sel_end_col = clamp_col(end_col);
  selection_active = true;
  if (emit_event) {
    wy_value payload = wy_value_i64(1);
    EmitEvent(WY_EVENT_SELECTION_CHANGED, &payload, nullptr);
  }
  dirty = true;
}

void TermState::SelectWordAt(int buffer_row, int col) {
  if (buffer_row < 0 || buffer_row >= BufferRows() || cols <= 0) {
    return;
  }
  auto is_word = [](const std::string& text) {
    if (text.empty()) {
      return false;
    }
    const unsigned char ch = static_cast<unsigned char>(text[0]);
    return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
           ch == '_' || ch >= 0x80u;
  };
  auto cell_word = [&](int row, int column) {
    TermCell cell = {};
    std::string text;
    return CellAt(row, column, &cell, nullptr) && CellText(cell, &text) && is_word(text);
  };
  int first_col = std::clamp(col, 0, cols - 1);
  int last_col = first_col;
  if (cell_word(buffer_row, first_col)) {
    while (first_col > 0 && cell_word(buffer_row, first_col - 1)) {
      --first_col;
    }
    while (last_col + 1 < cols && cell_word(buffer_row, last_col + 1)) {
      ++last_col;
    }
  }
  sel_start_row = buffer_row;
  sel_start_col = first_col;
  sel_end_row = buffer_row;
  sel_end_col = last_col + 1;
  selection_active = true;
  wy_value payload = wy_value_i64(1);
  EmitEvent(WY_EVENT_SELECTION_CHANGED, &payload, nullptr);
  dirty = true;
}

void TermState::SelectLineAt(int buffer_row) {
  if (buffer_row < 0 || buffer_row >= BufferRows()) {
    return;
  }
  int start_row = buffer_row;
  while (start_row > 0 && BufferRowIsContinuation(start_row)) {
    --start_row;
  }
  int end_row = buffer_row;
  while (end_row + 1 < BufferRows() && BufferRowIsContinuation(end_row + 1)) {
    ++end_row;
  }
  sel_start_row = start_row;
  sel_start_col = 0;
  sel_end_row = end_row;
  sel_end_col = cols;
  selection_active = true;
  wy_value payload = wy_value_i64(1);
  EmitEvent(WY_EVENT_SELECTION_CHANGED, &payload, nullptr);
  dirty = true;
}

void TermState::ScrollToMatch(int index) {
  if (index < 0 || index >= static_cast<int>(search_matches.size())) {
    return;
  }
  const SearchMatch& match = search_matches[static_cast<size_t>(index)];
  if (alt_screen) {
    return;
  }
  const int max_offset = MaxScrollOffset();
  if (max_offset <= 0) {
    return;
  }
  const int desired_top = std::clamp(match.start_row - rows / 3, 0, max_offset);
  const int offset = std::clamp(static_cast<int>(scrollback.size()) - desired_top, 0, max_offset);
  if (offset != scroll_offset) {
    scroll_offset = offset;
    wy_value payload = wy_value_f64(static_cast<double>(scroll_offset));
    EmitEvent(WY_EVENT_SCROLLED, &payload, nullptr);
    dirty = true;
  }
}

void TermState::RecomputeSearch() {
  search_matches.clear();
  active_search_match = -1;
  search_error.clear();
  if (search_query.empty() || BufferRows() <= 0 || cols <= 0) {
    return;
  }
  const bool case_sensitive = (search_flags & 1) != 0;
  const bool whole_word = (search_flags & 2) != 0;
  const bool use_regex = (search_flags & 4) != 0;
  auto lower_ascii = [](std::string value) {
    for (char& ch : value) {
      if (ch >= 'A' && ch <= 'Z') {
        ch = static_cast<char>(ch - 'A' + 'a');
      }
    }
    return value;
  };
  std::string query = search_query;
  if (!case_sensitive) {
    query = lower_ascii(query);
  }
  auto is_word_byte = [](unsigned char value) {
    return (value >= '0' && value <= '9') || (value >= 'A' && value <= 'Z') ||
           (value >= 'a' && value <= 'z') || value == '_';
  };
  auto add_match = [&](int start_row, int start_col, int end_row, int end_col) {
    if (static_cast<int>(search_matches.size()) >= kMaxSearchMatches) {
      return;
    }
    int length = 0;
    if (start_row == end_row) {
      length = std::max(0, end_col - start_col);
    } else {
      length = std::max(0, cols - start_col);
      for (int row = start_row + 1; row < end_row; ++row) {
        length += cols;
      }
      length += std::max(0, end_col);
    }
    SearchMatch match;
    match.start_row = start_row;
    match.start_col = start_col;
    match.end_row = end_row;
    match.end_col = end_col;
    match.length = length;
    search_matches.push_back(match);
  };

  std::regex regex;
  bool regex_valid = false;
  if (use_regex) {
    try {
      std::regex_constants::syntax_option_type options = std::regex_constants::ECMAScript;
      if (!case_sensitive) {
        options |= std::regex_constants::icase;
      }
      regex = std::regex(search_query, options);
      regex_valid = true;
    } catch (const std::regex_error&) {
      search_error = "invalid regular expression; using literal search";
      regex_valid = false;
    } catch (...) {
      search_error = "regular expression failed; using literal search";
      regex_valid = false;
    }
  }

  const int total_rows = BufferRows();
  int row = 0;
  while (row < total_rows && static_cast<int>(search_matches.size()) < kMaxSearchMatches) {
    const int start_row = row;
    int end_row = row;
    while (end_row + 1 < total_rows && BufferRowIsContinuation(end_row + 1)) {
      ++end_row;
    }
    std::string text;
    struct CellRef {
      int row;
      int col;
      int width;
    };
    std::vector<CellRef> refs;
    try {
      for (int current_row = start_row; current_row <= end_row; ++current_row) {
        std::vector<TermCell> cells;
        ReadBufferRow(current_row, &cells, nullptr);
        std::string cell_text;
        for (int col = 0; col < static_cast<int>(cells.size()); ++col) {
          const TermCell& cell = cells[static_cast<size_t>(col)];
          if (cell.width == 0) {
            continue;
          }
          if (CellText(cell, &cell_text)) {
            for (char byte : cell_text) {
              text.push_back(byte);
              refs.push_back(CellRef{current_row, col, cell.width});
            }
          } else {
            text.push_back(' ');
            refs.push_back(CellRef{current_row, col, 1});
          }
        }
      }
      while (!text.empty() && text.back() == ' ') {
        text.pop_back();
        refs.pop_back();
      }
    } catch (...) {
      break;
    }
    if (!text.empty() && !refs.empty()) {
      const std::string haystack = case_sensitive ? text : lower_ascii(text);
      if (regex_valid) {
        auto begin = haystack.cbegin();
        const auto end = haystack.cend();
        std::smatch match;
        while (begin <= end && std::regex_search(begin, end, match, regex)) {
          const size_t position = static_cast<size_t>(match.position(0));
          const size_t length = static_cast<size_t>(match.length(0));
          if (length == 0) {
            if (begin == end) {
              break;
            }
            ++begin;
            continue;
          }
          const size_t start_index = static_cast<size_t>(begin - haystack.cbegin()) + position;
          const size_t end_index = start_index + length;
          if (end_index <= refs.size()) {
            const CellRef& first = refs[start_index];
            const CellRef& last = refs[end_index - 1];
            bool boundary_ok = true;
            if (whole_word) {
              if (start_index > 0 &&
                  is_word_byte(static_cast<unsigned char>(haystack[start_index - 1]))) {
                boundary_ok = false;
              }
              if (end_index < haystack.size() &&
                  is_word_byte(static_cast<unsigned char>(haystack[end_index]))) {
                boundary_ok = false;
              }
            }
            if (boundary_ok) {
              add_match(first.row, first.col, last.row, last.col + last.width);
            }
          }
          begin = haystack.cbegin() + static_cast<ptrdiff_t>(start_index + length);
        }
      } else {
        const size_t needle_size = query.size();
        size_t search_from = 0;
        while (needle_size > 0 && search_from + needle_size <= haystack.size()) {
          const size_t found = haystack.find(query, search_from);
          if (found == std::string::npos) {
            break;
          }
          const size_t end_index = found + needle_size;
          bool boundary_ok = true;
          if (whole_word) {
            if (found > 0 && is_word_byte(static_cast<unsigned char>(haystack[found - 1]))) {
              boundary_ok = false;
            }
            if (end_index < haystack.size() &&
                is_word_byte(static_cast<unsigned char>(haystack[end_index]))) {
              boundary_ok = false;
            }
          }
          if (boundary_ok && end_index <= refs.size()) {
            const CellRef& first = refs[found];
            const CellRef& last = refs[end_index - 1];
            add_match(first.row, first.col, last.row, last.col + last.width);
          }
          search_from = found + 1;
        }
      }
    }
    row = end_row + 1;
  }
  if (!search_matches.empty()) {
    active_search_match = 0;
  }
}

void TermState::ClearSearch(bool emit_event) {
  const bool had_search = !search_query.empty() || !search_matches.empty() ||
                          !search_error.empty() || active_search_match >= 0;
  search_query.clear();
  search_error.clear();
  search_matches.clear();
  active_search_match = -1;
  if (had_search) {
    if (emit_event) {
      wy_value payload = wy_value_i64(-1);
      EmitEvent(WY_COMPONENT_EVENT_TERM_SEARCH_CHANGED, &payload, nullptr);
    }
    dirty = true;
  }
}

bool TermState::ReadClipboardText(std::string* text) {
  if (ctx == nullptr || text == nullptr) {
    return false;
  }
  wy_buffer* buffer = nullptr;
  if (wy_context_clipboard_read_text(ctx, &buffer) != WY_OK || buffer == nullptr) {
    return false;
  }
  uint32_t size = 0;
  const char* data = wy_buffer_data(buffer, &size);
  if (data != nullptr && size != 0) {
    try {
      text->assign(data, size);
    } catch (...) {
      wy_buffer_release(buffer);
      return false;
    }
  } else {
    text->clear();
  }
  wy_buffer_release(buffer);
  return true;
}

void TermState::SetClipboardText(std::string_view text) {
  if (ctx == nullptr) {
    return;
  }
  (void)wy_context_clipboard_write_text(
      ctx, text.empty() ? "" : text.data(),
      static_cast<uint32_t>(std::min<size_t>(text.size(), kMaxClipboardBytes)));
}

}  // namespace term
}  // namespace wenyi
