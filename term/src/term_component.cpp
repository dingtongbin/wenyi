// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "term_internal.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <string_view>
#include <vector>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace wenyi {
namespace term {
namespace {

constexpr size_t kMaxCompositionBytes = 4096u;
constexpr int kMaxQueryItems = 65536;

wy_status Fail(wy_context* ctx, wy_status status, const char* message, int32_t code,
               std::string_view operation) {
  SetStructuredError(ctx, status, message, WY_DOMAIN_COMPONENT, code, 2, operation);
  return status;
}

TermState* StateOf(ComponentData& data) { return static_cast<TermState*>(data.extension_state); }

wy_value MakeI64(int64_t value) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_I64;
  result.i64 = value;
  return result;
}

wy_value MakeF64(double value) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_F64;
  result.f64 = value;
  return result;
}

wy_value MakeBool(bool value) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_BOOL;
  result.u64 = value ? 1u : 0u;
  return result;
}

wy_value MakeColorValue(wy_color color) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_COLOR;
  result.color = color;
  return result;
}

wy_value MakeBorrowedStringValue(const std::string& value) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_STR;
  result.flags = WY_VALUE_FLAG_BORROWED;
  result.str.len = static_cast<uint32_t>(value.size());
  result.str.flags = WY_STR_BORROWED;
  result.str.data = value.empty() ? "" : value.data();
  return result;
}

bool ReadInteger(const wy_value& value, int64_t* out) {
  if (out == nullptr) {
    return false;
  }
  switch (value.kind) {
    case WY_VALUE_I64:
    case WY_VALUE_DURATION_MS:
    case WY_VALUE_INDEX:
      *out = value.i64;
      return true;
    case WY_VALUE_U64:
      if (value.u64 > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        return false;
      }
      *out = static_cast<int64_t>(value.u64);
      return true;
    case WY_VALUE_F64:
      if (!std::isfinite(value.f64) || value.f64 != std::floor(value.f64) ||
          value.f64 < static_cast<double>(std::numeric_limits<int64_t>::min()) ||
          value.f64 > static_cast<double>(std::numeric_limits<int64_t>::max())) {
        return false;
      }
      *out = static_cast<int64_t>(value.f64);
      return true;
    default:
      return false;
  }
}

bool ReadNumber(const wy_value& value, double* out) {
  if (out == nullptr) {
    return false;
  }
  switch (value.kind) {
    case WY_VALUE_I64:
    case WY_VALUE_DURATION_MS:
    case WY_VALUE_INDEX:
      *out = static_cast<double>(value.i64);
      return true;
    case WY_VALUE_U64:
      *out = static_cast<double>(value.u64);
      return true;
    case WY_VALUE_F64:
      *out = value.f64;
      return true;
    case WY_VALUE_BOOL:
      *out = value.u64 != 0 ? 1.0 : 0.0;
      return true;
    default:
      return false;
  }
}

bool ReadBool(const wy_value& value, bool* out) {
  if (out == nullptr) {
    return false;
  }
  if (value.kind == WY_VALUE_BOOL) {
    *out = value.u64 != 0;
    return true;
  }
  int64_t number = 0;
  if ((value.kind == WY_VALUE_I64 || value.kind == WY_VALUE_U64) && ReadInteger(value, &number) &&
      (number == 0 || number == 1)) {
    *out = number != 0;
    return true;
  }
  return false;
}

bool ReadString(const wy_value& value, std::string_view* out) {
  if (out == nullptr || value.kind != WY_VALUE_STR) {
    return false;
  }
  if (value.str.data == nullptr && value.str.len != 0) {
    return false;
  }
  if (value.str.len > kMaxInputWriteBytes) {
    return false;
  }
  *out = std::string_view(value.str.data == nullptr ? "" : value.str.data, value.str.len);
  return true;
}

wy_status ValidateUtf8Text(wy_context* ctx, const wy_value& value, std::string_view operation,
                           std::string_view* out) {
  std::string_view text;
  if (!ReadString(value, &text)) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "expected a UTF-8 string", 3, operation);
  }
  if (text.size() > kMaxStringBytes) {
    return Fail(ctx, WY_ERR_LIMIT, "string exceeds the terminal limit", 4, operation);
  }
  if (std::memchr(text.data(), '\0', text.size()) != nullptr) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "string contains an embedded NUL", 4, operation);
  }
  if (!ValidateUtf8(text.data(), static_cast<uint32_t>(text.size()))) {
    return Fail(ctx, WY_ERR_INVALID_ARGUMENT, "string is not valid UTF-8", 5, operation);
  }
  if (out != nullptr) {
    *out = text;
  }
  return WY_OK;
}

void ResetDefaultColors(TermState& state) {
  state.background = wy_color{12, 12, 12, 255};
  state.foreground = wy_color{204, 204, 204, 255};
  state.cursor_color = wy_color{245, 245, 245, 255};
  state.cursor_text_color = wy_color{10, 10, 10, 255};
  state.selection_color = wy_color{58, 110, 180, 190};
  state.search_color = wy_color{220, 180, 40, 190};
  state.link_color = wy_color{90, 160, 255, 255};
  state.link_hover_color = wy_color{170, 215, 255, 255};
  state.link_hover_background = wy_color{58, 110, 180, 80};
  state.scrollbar_thumb_color = wy_color{148, 163, 184, 180};
}

void UpdateHostBackground(wy_context* ctx, wy_node host, ComponentData& data, wy_color color,
                          bool reset) {
  if (reset) {
    data.background_set = false;
    data.background = wy_color{};
  } else {
    data.background = color;
    data.background_set = true;
  }
  ApplyStateStyle(ctx, host, data);
}

wy_rect ContentRect(const wy_context* ctx, const TermState& state) {
  const Node* canvas = state.canvas_node != 0 ? FindNode(ctx, state.canvas_node) : nullptr;
  if (canvas != nullptr && canvas->layout.w > 0.0f && canvas->layout.h > 0.0f) {
    return canvas->layout;
  }
  const Node* host = FindNode(ctx, state.host);
  if (host == nullptr) {
    return wy_rect{};
  }
  const float left = host->layout.x + host->style.border_width[3] + host->style.padding[3];
  const float top = host->layout.y + host->style.border_width[0] + host->style.padding[0];
  const float width = host->layout.w - host->style.border_width[1] - host->style.border_width[3] -
                      host->style.padding[1] - host->style.padding[3];
  const float height = host->layout.h - host->style.border_width[0] - host->style.border_width[2] -
                       host->style.padding[0] - host->style.padding[2];
  return wy_rect{left, top, std::max(0.0f, width), std::max(0.0f, height)};
}

bool MapPointerToCell(wy_context* ctx, const TermState& state, const DebugEvent& event, bool clamp,
                      int* out_viewport_row, int* out_col, float* out_local_x, float* out_local_y) {
  const Node* reference =
      state.canvas_node != 0 ? FindNode(ctx, state.canvas_node) : FindNode(ctx, state.host);
  if (reference == nullptr) {
    return false;
  }
  float layout_x = event.x;
  float layout_y = event.y;
  if (!MapScenePointToNodeLayout(ctx, *reference, event.x, event.y, &layout_x, &layout_y)) {
    return false;
  }
  const wy_rect rect = ContentRect(ctx, state);
  const float local_x = layout_x - rect.x;
  const float local_y = layout_y - rect.y;
  if (out_local_x != nullptr) {
    *out_local_x = local_x;
  }
  if (out_local_y != nullptr) {
    *out_local_y = local_y;
  }
  const float grid_width = static_cast<float>(state.cols) * state.cell_width;
  const float grid_height = static_cast<float>(state.rows) * state.cell_height;
  if (!clamp &&
      (local_x < 0.0f || local_y < 0.0f || local_x >= grid_width || local_y >= grid_height)) {
    return false;
  }
  int row = 0;
  int col = 0;
  if (state.cell_width > 0.0f) {
    col = static_cast<int>(std::floor(local_x / state.cell_width));
  }
  if (state.cell_height > 0.0f) {
    row = static_cast<int>(std::floor(local_y / state.cell_height));
  }
  row = std::clamp(row, 0, std::max(0, state.rows - 1));
  col = std::clamp(col, 0, std::max(0, state.cols - 1));
  if (out_viewport_row != nullptr) {
    *out_viewport_row = row;
  }
  if (out_col != nullptr) {
    *out_col = col;
  }
  return true;
}

void UpdateHoveredLink(TermState& state, int buffer_row, int col) {
  std::string uri;
  if (!state.LinkAtCell(buffer_row, col, &uri)) {
    uri.clear();
  }
  uint32_t link_id = 0;
  (void)state.CellAt(buffer_row, col, nullptr, &link_id);
  if (uri == state.hovered_link && link_id == state.hovered_link_id) {
    return;
  }
  state.hovered_link = uri;
  state.hovered_link_id = uri.empty() ? 0u : link_id;
  state.dirty = true;
}

double EventSeconds(const DebugEvent& event) {
  if (std::isfinite(event.timestamp) && event.timestamp > 0.0) {
    return event.timestamp;
  }
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void AdvanceBlink(TermState& state, double dt) {
  if (!std::isfinite(dt) || dt <= 0.0) {
    return;
  }
  state.blink_elapsed += dt;
  bool toggled = false;
  while (state.blink_elapsed >= kBlinkPeriodSeconds) {
    state.blink_elapsed -= kBlinkPeriodSeconds;
    state.cursor_blink_visible = !state.cursor_blink_visible;
    toggled = true;
  }
  if (toggled) {
    state.dirty = true;
    state.RenderCanvas();
    if (state.ctx != nullptr) {
      MarkPaintDirty(state.ctx, state.host);
      state.ctx->dirty = true;
    }
  }
}

wy_status CreateTerm(wy_context* ctx, wy_node host, ComponentData& data,
                     std::string_view operation) {
  (void)operation;
  TermState* state = new (std::nothrow) TermState();
  if (state == nullptr) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  state->ctx = ctx;
  state->host = host;
  ResetDefaultColors(*state);
  state->palette = {};
  state->ResetPalette();
  state->vt = vterm_new(kDefaultRows, kDefaultCols);
  if (state->vt == nullptr) {
    delete state;
    return WY_ERR_OUT_OF_MEMORY;
  }
  vterm_set_utf8(state->vt, 1);
  vterm_output_set_callback(state->vt, TermState::OutputThunk, state);
  state->vstate = vterm_obtain_state(state->vt);
  state->screen = vterm_obtain_screen(state->vt);
  if (state->vstate == nullptr || state->screen == nullptr) {
    delete state;
    return WY_ERR_INVALID_STATE;
  }
  vterm_state_set_bold_highbright(state->vstate, 0);
  static VTermScreenCallbacks screen_callbacks = {};
  screen_callbacks.damage = &TermState::DamageThunk;
  screen_callbacks.movecursor = &TermState::MoveCursorThunk;
  screen_callbacks.settermprop = &TermState::SetTermPropThunk;
  screen_callbacks.bell = &TermState::BellThunk;
  screen_callbacks.resize = &TermState::ResizeThunk;
  screen_callbacks.sb_popline = &TermState::PopLineThunk;
  screen_callbacks.sb_clear = &TermState::SbClearThunk;
  screen_callbacks.sb_pushline4 = &TermState::PushLineThunk;
  vterm_screen_set_callbacks(state->screen, &screen_callbacks, state);
  vterm_screen_callbacks_has_pushline4(state->screen);
  vterm_screen_enable_altscreen(state->screen, 1);
  vterm_screen_enable_reflow(state->screen, 1);
  static VTermSelectionCallbacks selection_callbacks = {};
  selection_callbacks.set = &TermState::SelectionSetThunk;
  selection_callbacks.query = &TermState::SelectionQueryThunk;
  vterm_state_set_selection_callbacks(state->vstate, &selection_callbacks, state,
                                      state->selection_decode_buffer.data(),
                                      state->selection_decode_buffer.size());
  static VTermStateFallbacks fallbacks = {};
  fallbacks.osc = &TermState::OscFallbackThunk;
  vterm_screen_set_unrecognised_fallbacks(state->screen, &fallbacks, state);
  vterm_screen_reset(state->screen, 1);
  state->cols = kDefaultCols;
  state->rows = kDefaultRows;
  state->cursor_visible = true;
  state->cursor_blink = true;
  state->cursor_blink_visible = true;
  state->cursor_style = 0;
  state->mouse_mode = 0;
  state->focus_reporting = false;
  state->bracketed_paste = false;
  state->application_cursor = false;
  state->application_keypad = false;
  state->auto_wrap = true;
  state->reverse_video = false;
  state->origin_mode = false;
  state->alt_screen = false;
  state->MeasureCell();
  state->dirty = true;
  data.extension_state = state;

  wy_style canvas_style = {};
  wy_style_init(&canvas_style, sizeof(canvas_style));
  canvas_style.position = WY_POSITION_ABSOLUTE;
  canvas_style.display = WY_DISPLAY_BLOCK;
  canvas_style.left.kind = WY_LENGTH_PX;
  canvas_style.left.value = 0.0f;
  canvas_style.top.kind = WY_LENGTH_PX;
  canvas_style.top.value = 0.0f;
  canvas_style.width.kind = WY_LENGTH_PERCENT;
  canvas_style.width.value = 100.0f;
  canvas_style.height.kind = WY_LENGTH_PERCENT;
  canvas_style.height.value = 100.0f;
  canvas_style.flex_shrink = 0.0f;
  const wy_node canvas_id = CreateNode(ctx, host, WY_NODE_CANVAS, &canvas_style);
  if (canvas_id == 0) {
    data.extension_state = nullptr;
    delete state;
    return WY_ERR_OUT_OF_MEMORY;
  }
  Node* canvas_node = FindNode(ctx, canvas_id);
  if (canvas_node != nullptr) {
    canvas_node->a11y_flags = WY_A11Y_HIDDEN;
    canvas_node->a11y_role = WY_A11Y_ROLE_NONE;
  }
  state->canvas_node = canvas_id;
  state->RenderCanvas();
  state->UpdateA11y();
  state->UpdateImeMetrics(data);
  state->dirty = false;
  return WY_OK;
}

bool SetTermProperty(wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                     const wy_value& value, std::string_view operation, wy_status* out_status) {
  if (prop < WY_PROP_TERM_COLS || prop > WY_PROP_TERM_IME_ACTIVE) {
    return false;
  }
  TermState* state = StateOf(data);
  if (state == nullptr) {
    *out_status = WY_ERR_INVALID_STATE;
    return true;
  }
  wy_status status = WY_OK;
  switch (prop) {
    case WY_PROP_TERM_FONT: {
      if (value.kind != WY_VALUE_HANDLE) {
        status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "term_font expects a handle", 18, operation);
        break;
      }
      if (value.handle != 0 && ctx->fonts.Get(value.handle) == nullptr) {
        status = Fail(ctx, WY_ERR_INVALID_HANDLE, "font handle is invalid", 34, operation);
        break;
      }
      state->font_handle = value.handle;
      state->MeasureCell();
      state->FitToLayout();
      state->dirty = true;
      status = state->FlushPending();
      break;
    }
    case WY_PROP_TERM_FONT_SIZE: {
      double number = 0.0;
      if (!ReadNumber(value, &number) || !std::isfinite(number) || number < 1.0 || number > 512.0) {
        status =
            Fail(ctx, WY_ERR_INVALID_ARGUMENT, "term_font_size is out of range", 33, operation);
        break;
      }
      state->font_size = static_cast<float>(number);
      state->MeasureCell();
      state->FitToLayout();
      state->dirty = true;
      status = state->FlushPending();
      break;
    }
    case WY_PROP_TERM_CELL_WIDTH:
    case WY_PROP_TERM_CELL_HEIGHT: {
      double number = 0.0;
      if (!ReadNumber(value, &number) || !std::isfinite(number) || number < 0.0 ||
          number > 1024.0) {
        status =
            Fail(ctx, WY_ERR_INVALID_ARGUMENT, "term cell metric is out of range", 33, operation);
        break;
      }
      if (prop == WY_PROP_TERM_CELL_WIDTH) {
        state->cell_width_override = static_cast<float>(number);
      } else {
        state->cell_height_override = static_cast<float>(number);
      }
      state->MeasureCell();
      state->FitToLayout();
      state->dirty = true;
      status = state->FlushPending();
      break;
    }
    case WY_PROP_TERM_SCROLLBACK_LIMIT: {
      int64_t number = 0;
      if (!ReadInteger(value, &number) || number < 0 || number > kMaxScrollbackLimit) {
        status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "term_scrollback_limit is out of range", 35,
                      operation);
        break;
      }
      state->scrollback_limit = static_cast<int>(number);
      state->TrimScrollback();
      state->dirty = true;
      status = state->FlushPending();
      break;
    }
    case WY_PROP_TERM_SCROLL_OFFSET: {
      int64_t number = 0;
      if (!ReadInteger(value, &number) || number < 0) {
        status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "term_scroll_offset must be non-negative", 38,
                      operation);
        break;
      }
      const int next = std::clamp(static_cast<int>(std::min<int64_t>(number, 1000000000)), 0,
                                  state->MaxScrollOffset());
      if (next != state->scroll_offset) {
        state->scroll_offset = next;
        wy_value payload = wy_value_f64(static_cast<double>(state->scroll_offset));
        state->EmitEvent(WY_EVENT_SCROLLED, &payload, nullptr);
        state->dirty = true;
      }
      status = state->FlushPending();
      break;
    }
    case WY_PROP_TERM_AUTO_FIT: {
      bool parsed = false;
      if (!ReadBool(value, &parsed)) {
        status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "term_auto_fit expects bool", 10, operation);
        break;
      }
      state->auto_fit = parsed;
      if (parsed) {
        state->FitToLayout();
      }
      state->dirty = true;
      status = state->FlushPending();
      break;
    }
    case WY_PROP_TERM_REFLOW: {
      bool parsed = false;
      if (!ReadBool(value, &parsed)) {
        status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "term_reflow expects bool", 10, operation);
        break;
      }
      state->reflow_enabled = parsed;
      if (state->screen != nullptr) {
        vterm_screen_enable_reflow(state->screen, parsed);
      }
      break;
    }
    case WY_PROP_TERM_BACKGROUND:
    case WY_PROP_TERM_FOREGROUND:
    case WY_PROP_TERM_CURSOR_COLOR:
    case WY_PROP_TERM_CURSOR_TEXT_COLOR:
    case WY_PROP_TERM_SELECTION_COLOR:
    case WY_PROP_TERM_SEARCH_COLOR:
    case WY_PROP_TERM_LINK_COLOR:
    case WY_PROP_TERM_LINK_HOVER_COLOR:
    case WY_PROP_TERM_LINK_HOVER_BACKGROUND:
    case WY_PROP_TERM_SCROLLBAR_THUMB_COLOR: {
      if (value.kind != WY_VALUE_COLOR) {
        status =
            Fail(ctx, WY_ERR_INVALID_ARGUMENT, "terminal color expects a color", 14, operation);
        break;
      }
      if (prop == WY_PROP_TERM_BACKGROUND) {
        state->background = value.color;
        UpdateHostBackground(ctx, host, data, value.color, false);
      } else if (prop == WY_PROP_TERM_FOREGROUND) {
        state->foreground = value.color;
      } else if (prop == WY_PROP_TERM_CURSOR_COLOR) {
        state->cursor_color = value.color;
      } else if (prop == WY_PROP_TERM_CURSOR_TEXT_COLOR) {
        state->cursor_text_color = value.color;
      } else if (prop == WY_PROP_TERM_SELECTION_COLOR) {
        state->selection_color = value.color;
      } else if (prop == WY_PROP_TERM_SEARCH_COLOR) {
        state->search_color = value.color;
      } else if (prop == WY_PROP_TERM_LINK_COLOR) {
        state->link_color = value.color;
      } else if (prop == WY_PROP_TERM_LINK_HOVER_COLOR) {
        state->link_hover_color = value.color;
      } else if (prop == WY_PROP_TERM_LINK_HOVER_BACKGROUND) {
        state->link_hover_background = value.color;
      } else {
        state->scrollbar_thumb_color = value.color;
      }
      state->dirty = true;
      status = state->FlushPending();
      break;
    }
    case WY_PROP_TERM_OSC52_CLIPBOARD:
    case WY_PROP_TERM_SHOW_SCROLLBAR: {
      bool parsed = false;
      if (!ReadBool(value, &parsed)) {
        status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "terminal flag expects bool", 10, operation);
        break;
      }
      if (prop == WY_PROP_TERM_OSC52_CLIPBOARD) {
        state->osc52_clipboard = parsed;
      } else {
        state->show_scrollbar = parsed;
        state->dirty = true;
        status = state->FlushPending();
      }
      break;
    }
    case WY_PROP_TERM_SELECTION_MODE: {
      int64_t mode = 0;
      if (!ReadInteger(value, &mode) || mode < 0 || mode > 1) {
        status =
            Fail(ctx, WY_ERR_INVALID_ARGUMENT, "term_selection_mode must be 0 or 1", 39, operation);
        break;
      }
      state->selection_block = mode == 1;
      state->dirty = true;
      status = state->FlushPending();
      break;
    }
    default:
      *out_status = WY_ERR_READ_ONLY;
      return true;
  }
  *out_status = status;
  return true;
}

bool GetTermProperty(wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                     wy_value* out, std::string_view operation, wy_status* out_status) {
  (void)ctx;
  (void)host;
  (void)operation;
  if (prop < WY_PROP_TERM_COLS || prop > WY_PROP_TERM_IME_ACTIVE) {
    return false;
  }
  const TermState* state = StateOf(data);
  if (state == nullptr || out == nullptr) {
    *out_status = WY_ERR_INVALID_STATE;
    return true;
  }
  VTermPos cursor_pos = {};
  if (state->vstate != nullptr) {
    vterm_state_get_cursorpos(state->vstate, &cursor_pos);
  }
  *out_status = WY_OK;
  switch (prop) {
    case WY_PROP_TERM_COLS:
      *out = MakeI64(state->cols);
      break;
    case WY_PROP_TERM_ROWS:
      *out = MakeI64(state->rows);
      break;
    case WY_PROP_TERM_FONT:
      *out = wy_value_zero();
      out->kind = WY_VALUE_HANDLE;
      out->handle = state->font_handle;
      break;
    case WY_PROP_TERM_FONT_SIZE:
      *out = MakeF64(static_cast<double>(state->font_size));
      break;
    case WY_PROP_TERM_CELL_WIDTH:
      *out = MakeF64(static_cast<double>(state->cell_width_override));
      break;
    case WY_PROP_TERM_CELL_HEIGHT:
      *out = MakeF64(static_cast<double>(state->cell_height_override));
      break;
    case WY_PROP_TERM_SCROLLBACK_LIMIT:
      *out = MakeI64(state->scrollback_limit);
      break;
    case WY_PROP_TERM_SCROLL_OFFSET:
      *out = MakeI64(state->scroll_offset);
      break;
    case WY_PROP_TERM_SCROLLBACK_ROWS:
      *out = MakeI64(static_cast<int64_t>(state->scrollback.size()));
      break;
    case WY_PROP_TERM_BUFFER_ROWS:
      *out = MakeI64(state->BufferRows());
      break;
    case WY_PROP_TERM_ALTERNATE_SCREEN:
      *out = MakeBool(state->alt_screen);
      break;
    case WY_PROP_TERM_CURSOR_VISIBLE:
      *out = MakeBool(state->cursor_visible);
      break;
    case WY_PROP_TERM_CURSOR_ROW:
      *out = MakeI64(cursor_pos.row);
      break;
    case WY_PROP_TERM_CURSOR_COL:
      *out = MakeI64(cursor_pos.col);
      break;
    case WY_PROP_TERM_CURSOR_STYLE:
      *out = MakeI64(state->cursor_style);
      break;
    case WY_PROP_TERM_CURSOR_BLINK:
      *out = MakeBool(state->cursor_blink);
      break;
    case WY_PROP_TERM_TITLE:
      *out = MakeBorrowedStringValue(state->title);
      break;
    case WY_PROP_TERM_BELL_COUNT:
      *out = MakeI64(state->bell_count);
      break;
    case WY_PROP_TERM_MOUSE_MODE:
      *out = MakeI64(state->mouse_mode);
      break;
    case WY_PROP_TERM_FOCUS_REPORTING:
      *out = MakeBool(state->focus_reporting);
      break;
    case WY_PROP_TERM_BRACKETED_PASTE:
      *out = MakeBool(state->bracketed_paste);
      break;
    case WY_PROP_TERM_APPLICATION_CURSOR:
      *out = MakeBool(state->application_cursor);
      break;
    case WY_PROP_TERM_APPLICATION_KEYPAD:
      *out = MakeBool(state->application_keypad);
      break;
    case WY_PROP_TERM_AUTO_WRAP:
      *out = MakeBool(state->auto_wrap);
      break;
    case WY_PROP_TERM_REVERSE_VIDEO:
      *out = MakeBool(state->reverse_video);
      break;
    case WY_PROP_TERM_ORIGIN_MODE:
      *out = MakeBool(state->origin_mode);
      break;
    case WY_PROP_TERM_AUTO_FIT:
      *out = MakeBool(state->auto_fit);
      break;
    case WY_PROP_TERM_REFLOW:
      *out = MakeBool(state->reflow_enabled);
      break;
    case WY_PROP_TERM_BACKGROUND:
      *out = MakeColorValue(state->background);
      break;
    case WY_PROP_TERM_FOREGROUND:
      *out = MakeColorValue(state->foreground);
      break;
    case WY_PROP_TERM_CURSOR_COLOR:
      *out = MakeColorValue(state->cursor_color);
      break;
    case WY_PROP_TERM_CURSOR_TEXT_COLOR:
      *out = MakeColorValue(state->cursor_text_color);
      break;
    case WY_PROP_TERM_SELECTION_COLOR:
      *out = MakeColorValue(state->selection_color);
      break;
    case WY_PROP_TERM_SEARCH_COLOR:
      *out = MakeColorValue(state->search_color);
      break;
    case WY_PROP_TERM_LINK_COLOR:
      *out = MakeColorValue(state->link_color);
      break;
    case WY_PROP_TERM_LINK_HOVER_COLOR:
      *out = MakeColorValue(state->link_hover_color);
      break;
    case WY_PROP_TERM_LINK_HOVER_BACKGROUND:
      *out = MakeColorValue(state->link_hover_background);
      break;
    case WY_PROP_TERM_SCROLLBAR_THUMB_COLOR:
      *out = MakeColorValue(state->scrollbar_thumb_color);
      break;
    case WY_PROP_TERM_COMPOSITION_TEXT:
      *out = MakeBorrowedStringValue(state->composition);
      break;
    case WY_PROP_TERM_SEARCH_ERROR:
      *out = MakeBorrowedStringValue(state->search_error);
      break;
    case WY_PROP_TERM_ACTIVE_SEARCH_MATCH:
      *out = MakeI64(state->active_search_match);
      break;
    case WY_PROP_TERM_SEARCH_MATCH_COUNT:
      *out = MakeI64(static_cast<int64_t>(state->search_matches.size()));
      break;
    case WY_PROP_TERM_HOVERED_LINK:
      *out = MakeBorrowedStringValue(state->hovered_link);
      break;
    case WY_PROP_TERM_OSC52_CLIPBOARD:
      *out = MakeBool(state->osc52_clipboard);
      break;
    case WY_PROP_TERM_SHOW_SCROLLBAR:
      *out = MakeBool(state->show_scrollbar);
      break;
    case WY_PROP_TERM_SELECTION_MODE:
      *out = MakeI64(state->selection_block ? 1 : 0);
      break;
    case WY_PROP_TERM_IME_ACTIVE:
      *out = MakeBool(!state->composition.empty());
      break;
    default:
      *out_status = WY_ERR_UNSUPPORTED;
      break;
  }
  return true;
}

bool ResetTermProperty(wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                       std::string_view operation, wy_status* out_status) {
  if (prop < WY_PROP_TERM_COLS || prop > WY_PROP_TERM_IME_ACTIVE) {
    return false;
  }
  TermState* state = StateOf(data);
  if (state == nullptr) {
    *out_status = WY_ERR_INVALID_STATE;
    return true;
  }
  switch (prop) {
    case WY_PROP_TERM_FONT:
      state->font_handle = 0;
      state->MeasureCell();
      state->FitToLayout();
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    case WY_PROP_TERM_FONT_SIZE:
      state->font_size = 15.0f;
      state->MeasureCell();
      state->FitToLayout();
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    case WY_PROP_TERM_CELL_WIDTH:
      state->cell_width_override = 0.0f;
      state->MeasureCell();
      state->FitToLayout();
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    case WY_PROP_TERM_CELL_HEIGHT:
      state->cell_height_override = 0.0f;
      state->MeasureCell();
      state->FitToLayout();
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    case WY_PROP_TERM_SCROLLBACK_LIMIT:
      state->scrollback_limit = kDefaultScrollbackLimit;
      state->TrimScrollback();
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    case WY_PROP_TERM_SCROLL_OFFSET:
      state->scroll_offset = 0;
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    case WY_PROP_TERM_AUTO_FIT:
      state->auto_fit = true;
      state->FitToLayout();
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    case WY_PROP_TERM_REFLOW:
      state->reflow_enabled = true;
      if (state->screen != nullptr) {
        vterm_screen_enable_reflow(state->screen, true);
      }
      *out_status = WY_OK;
      return true;
    case WY_PROP_TERM_BACKGROUND:
    case WY_PROP_TERM_FOREGROUND:
    case WY_PROP_TERM_CURSOR_COLOR:
    case WY_PROP_TERM_CURSOR_TEXT_COLOR:
    case WY_PROP_TERM_SELECTION_COLOR:
    case WY_PROP_TERM_SEARCH_COLOR:
    case WY_PROP_TERM_LINK_COLOR:
    case WY_PROP_TERM_LINK_HOVER_COLOR:
    case WY_PROP_TERM_LINK_HOVER_BACKGROUND:
    case WY_PROP_TERM_SCROLLBAR_THUMB_COLOR: {
      TermState defaults;
      ResetDefaultColors(defaults);
      if (prop == WY_PROP_TERM_BACKGROUND) {
        state->background = defaults.background;
        UpdateHostBackground(ctx, host, data, state->background, true);
      } else if (prop == WY_PROP_TERM_FOREGROUND) {
        state->foreground = defaults.foreground;
      } else if (prop == WY_PROP_TERM_CURSOR_COLOR) {
        state->cursor_color = defaults.cursor_color;
      } else if (prop == WY_PROP_TERM_CURSOR_TEXT_COLOR) {
        state->cursor_text_color = defaults.cursor_text_color;
      } else if (prop == WY_PROP_TERM_SELECTION_COLOR) {
        state->selection_color = defaults.selection_color;
      } else if (prop == WY_PROP_TERM_SEARCH_COLOR) {
        state->search_color = defaults.search_color;
      } else if (prop == WY_PROP_TERM_LINK_COLOR) {
        state->link_color = defaults.link_color;
      } else if (prop == WY_PROP_TERM_LINK_HOVER_COLOR) {
        state->link_hover_color = defaults.link_hover_color;
      } else if (prop == WY_PROP_TERM_LINK_HOVER_BACKGROUND) {
        state->link_hover_background = defaults.link_hover_background;
      } else {
        state->scrollbar_thumb_color = defaults.scrollbar_thumb_color;
      }
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    }
    case WY_PROP_TERM_OSC52_CLIPBOARD:
      state->osc52_clipboard = true;
      *out_status = WY_OK;
      return true;
    case WY_PROP_TERM_SHOW_SCROLLBAR:
      state->show_scrollbar = true;
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    case WY_PROP_TERM_SELECTION_MODE:
      state->selection_block = false;
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    default:
      (void)operation;
      *out_status = WY_ERR_READ_ONLY;
      return true;
  }
}

void FillCellInfo(const TermState& state, int buffer_row, int col, const TermCell& cell,
                  uint32_t link_id, wy_component_term_cell* info, std::string* text) {
  if (info == nullptr) {
    return;
  }
  std::memset(info, 0, sizeof(*info));
  info->struct_size = WY_COMPONENT_TERM_CELL_MIN_SIZE;
  info->buffer_row = buffer_row;
  info->col = col;
  info->width = cell.width == 0 ? 0 : (cell.width == 2 ? 2 : 1);
  info->font = cell.attrs.font;
  info->underline = cell.attrs.underline;
  info->baseline = cell.attrs.baseline;
  info->double_height = cell.attrs.dhl;
  info->double_width = cell.attrs.dwl;
  uint32_t flags = 0;
  if (cell.width == 0) {
    flags |= WY_COMPONENT_TERM_CELL_CONTINUATION;
  }
  if (VTERM_COLOR_IS_DEFAULT_FG(&cell.fg)) {
    flags |= WY_COMPONENT_TERM_CELL_DEFAULT_FG;
  }
  if (VTERM_COLOR_IS_DEFAULT_BG(&cell.bg)) {
    flags |= WY_COMPONENT_TERM_CELL_DEFAULT_BG;
  }
  if (cell.attrs.bold != 0) {
    flags |= WY_COMPONENT_TERM_CELL_BOLD;
  }
  if (cell.attrs.italic != 0) {
    flags |= WY_COMPONENT_TERM_CELL_ITALIC;
  }
  if (cell.attrs.blink != 0) {
    flags |= WY_COMPONENT_TERM_CELL_BLINK;
  }
  if (cell.attrs.reverse != 0) {
    flags |= WY_COMPONENT_TERM_CELL_REVERSE;
  }
  if (cell.attrs.conceal != 0) {
    flags |= WY_COMPONENT_TERM_CELL_CONCEAL;
  }
  if (cell.attrs.strike != 0) {
    flags |= WY_COMPONENT_TERM_CELL_STRIKE;
  }
  if (cell.attrs.small != 0) {
    flags |= WY_COMPONENT_TERM_CELL_SMALL;
  }
  if (cell.width == 2) {
    flags |= WY_COMPONENT_TERM_CELL_WIDE;
  }
  if (state.CellSelected(buffer_row, col)) {
    flags |= WY_COMPONENT_TERM_CELL_SELECTED;
  }
  if (state.CellSearchMatch(buffer_row, col)) {
    flags |= WY_COMPONENT_TERM_CELL_SEARCH_MATCH;
  }
  if (cell.attrs.dwl != 0) {
    flags |= WY_COMPONENT_TERM_CELL_DOUBLE_WIDTH_LINE;
  }
  if (cell.attrs.dhl == 1) {
    flags |= WY_COMPONENT_TERM_CELL_DOUBLE_HEIGHT_TOP;
  } else if (cell.attrs.dhl == 2) {
    flags |= WY_COMPONENT_TERM_CELL_DOUBLE_HEIGHT_BOTTOM;
  }
  VTermPos cursor_pos = {};
  if (state.vstate != nullptr) {
    vterm_state_get_cursorpos(state.vstate, &cursor_pos);
  }
  const bool show_cursor = state.cursor_visible && state.scroll_offset == 0;
  if (show_cursor && cursor_pos.row >= 0 && cursor_pos.row < state.rows && cursor_pos.col == col) {
    const int cursor_buffer_row = state.BufferRowForScreenRow(cursor_pos.row);
    if (cursor_buffer_row == buffer_row) {
      flags |= WY_COMPONENT_TERM_CELL_CURSOR;
    }
  }
  info->flags = flags;
  const wy_color fg = state.ResolveColor(cell.fg, true, cell.attrs.bold != 0);
  const wy_color bg = state.ResolveColor(cell.bg, false, cell.attrs.bold != 0);
  info->fg = fg;
  info->bg = bg;
  if (cell.attrs.reverse != 0) {
    info->resolved_fg = bg;
    info->resolved_bg = fg;
  } else {
    info->resolved_fg = fg;
    info->resolved_bg = bg;
  }
  if (text != nullptr) {
    state.CellText(cell, text);
  }
  (void)link_id;
}

void FillRowInfo(const TermState& state, int buffer_row, wy_component_term_row* info,
                 std::string* text) {
  if (info == nullptr) {
    return;
  }
  std::memset(info, 0, sizeof(*info));
  info->struct_size = WY_COMPONENT_TERM_ROW_MIN_SIZE;
  info->buffer_row = buffer_row;
  info->cols = state.cols;
  info->cursor_col = -1;
  uint32_t flags = 0;
  if (state.BufferRowIsContinuation(buffer_row)) {
    flags |= WY_COMPONENT_TERM_ROW_CONTINUATION;
  }
  if (state.alt_screen) {
    flags |= WY_COMPONENT_TERM_ROW_ALTERNATE_SCREEN;
  }
  VTermPos cursor_pos = {};
  if (state.vstate != nullptr) {
    vterm_state_get_cursorpos(state.vstate, &cursor_pos);
  }
  const bool show_cursor = state.cursor_visible && state.scroll_offset == 0;
  if (show_cursor && cursor_pos.row >= 0 && cursor_pos.row < state.rows) {
    const int cursor_buffer_row = state.BufferRowForScreenRow(cursor_pos.row);
    if (cursor_buffer_row == buffer_row) {
      flags |= WY_COMPONENT_TERM_ROW_CURSOR_ROW;
      info->cursor_col = cursor_pos.col;
    }
  }
  info->flags = flags;
  if (text != nullptr) {
    *text = state.RowText(buffer_row, true);
  }
}

void FillMetrics(const TermState& state, wy_component_term_metrics* info) {
  if (info == nullptr) {
    return;
  }
  std::memset(info, 0, sizeof(*info));
  info->struct_size = WY_COMPONENT_TERM_METRICS_MIN_SIZE;
  info->cols = state.cols;
  info->rows = state.rows;
  info->scrollback_rows = static_cast<int32_t>(state.scrollback.size());
  info->scrollback_limit = state.scrollback_limit;
  info->buffer_rows = state.BufferRows();
  info->scroll_offset = state.scroll_offset;
  VTermPos cursor_pos = {};
  if (state.vstate != nullptr) {
    vterm_state_get_cursorpos(state.vstate, &cursor_pos);
  }
  info->cursor_row = cursor_pos.row;
  info->cursor_col = cursor_pos.col;
  info->cursor_style = state.cursor_style;
  info->mouse_mode = state.mouse_mode;
  info->selection_mode = state.selection_block ? 1 : 0;
  info->search_match_count = static_cast<int32_t>(state.search_matches.size());
  info->active_search_match = state.active_search_match;
  info->cell_width = state.cell_width;
  info->cell_height = state.cell_height;
  info->font_size = state.font_size;
  info->baseline = state.baseline;
  info->scrollbar_width = 6.0f;
  uint32_t flags = 0;
  if (state.alt_screen) {
    flags |= WY_COMPONENT_TERM_METRICS_ALTERNATE_SCREEN;
  }
  if (state.cursor_visible) {
    flags |= WY_COMPONENT_TERM_METRICS_CURSOR_VISIBLE;
  }
  if (state.cursor_blink) {
    flags |= WY_COMPONENT_TERM_METRICS_CURSOR_BLINK;
  }
  if (state.mouse_mode != 0) {
    flags |= WY_COMPONENT_TERM_METRICS_MOUSE_TRACKING;
  }
  if (state.focus_reporting) {
    flags |= WY_COMPONENT_TERM_METRICS_FOCUS_REPORTING;
  }
  if (state.bracketed_paste) {
    flags |= WY_COMPONENT_TERM_METRICS_BRACKETED_PASTE;
  }
  if (state.application_cursor) {
    flags |= WY_COMPONENT_TERM_METRICS_APPLICATION_CURSOR;
  }
  if (state.application_keypad) {
    flags |= WY_COMPONENT_TERM_METRICS_APPLICATION_KEYPAD;
  }
  if (state.auto_wrap) {
    flags |= WY_COMPONENT_TERM_METRICS_AUTO_WRAP;
  }
  if (state.reverse_video) {
    flags |= WY_COMPONENT_TERM_METRICS_REVERSE_VIDEO;
  }
  if (state.origin_mode) {
    flags |= WY_COMPONENT_TERM_METRICS_ORIGIN_MODE;
  }
  if (!state.composition.empty()) {
    flags |= WY_COMPONENT_TERM_METRICS_IME_ACTIVE;
  }
  const bool scrollbar_visible = state.show_scrollbar && !state.alt_screen && state.rows > 0 &&
                                 static_cast<int>(state.scrollback.size()) > 0;
  if (scrollbar_visible) {
    flags |= WY_COMPONENT_TERM_METRICS_SCROLLBAR_VISIBLE;
    const float track_height =
        std::max(state.cell_height, state.cell_height * static_cast<float>(state.rows));
    const float thumb_height = std::clamp(track_height * static_cast<float>(state.rows) /
                                              static_cast<float>(std::max(1, state.BufferRows())),
                                          8.0f, track_height);
    const float max_offset = static_cast<float>(std::max(1, state.MaxScrollOffset()));
    const float fraction =
        static_cast<float>(state.MaxScrollOffset() - state.scroll_offset) / max_offset;
    info->scrollbar_thumb_top = (track_height - thumb_height) * std::clamp(fraction, 0.0f, 1.0f);
    info->scrollbar_thumb_height = thumb_height;
  }
  info->flags = flags;
}

wy_status EmitQueryItem(wy_query_fn fn, void* user, const wy_query_item& item,
                        bool* out_stopped = nullptr) {
  if (out_stopped != nullptr) {
    *out_stopped = false;
  }
  const int32_t decision = fn(user, &item);
  if (decision == WY_QUERY_STOP) {
    if (out_stopped != nullptr) {
      *out_stopped = true;
    }
    return WY_OK;
  }
  if (decision < 0) {
    return static_cast<wy_status>(decision);
  }
  return WY_OK;
}

wy_query_item MakeQueryItem(uint32_t query_id) {
  wy_query_item item = {};
  item.struct_size = WY_QUERY_ITEM_MIN_SIZE;
  item.query_id = query_id;
  item.value.struct_size = WY_VALUE_MIN_SIZE;
  item.value.kind = WY_VALUE_NONE;
  return item;
}

bool InvokeTerm(wy_context* ctx, wy_node host, ComponentData& data, uint32_t action,
                const wy_value* args, uint32_t argc, wy_value* result, wy_status* out_status) {
  (void)host;
  const bool term_action = action >= WY_ACTION_TERM_WRITE && action <= WY_ACTION_TERM_TAKE_OUTPUT;
  if (!term_action && action != WY_ACTION_COPY && action != WY_ACTION_PASTE &&
      action != WY_ACTION_CLEAR_SELECTION && action != WY_ACTION_TICK) {
    return false;
  }
  TermState* state = StateOf(data);
  if (state == nullptr) {
    *out_status = WY_ERR_INVALID_STATE;
    return true;
  }
  auto require_args = [&](uint32_t minimum, uint32_t maximum) {
    if (argc < minimum || argc > maximum || (args == nullptr && argc != 0)) {
      *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "action argument count is invalid", 62,
                         "component.invoke");
      return false;
    }
    return true;
  };
  switch (action) {
    case WY_ACTION_TERM_WRITE: {
      if (!require_args(1, 1)) {
        return true;
      }
      std::string_view bytes;
      if (!ReadString(args[0], &bytes)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "term_write expects a byte string", 3,
                           "component.invoke");
        return true;
      }
      if (bytes.size() > kMaxInputWriteBytes) {
        *out_status =
            Fail(ctx, WY_ERR_LIMIT, "term_write exceeds the input limit", 4, "component.invoke");
        return true;
      }
      *out_status = state->FeedBytes(bytes.data(), bytes.size());
      if (*out_status == WY_OK) {
        wy_value payload = MakeI64(static_cast<int64_t>(bytes.size()));
        state->EmitEvent(WY_EVENT_DATA_CHANGED, &payload, nullptr);
      }
      return true;
    }
    case WY_ACTION_TERM_RESIZE: {
      if (!require_args(2, 2)) {
        return true;
      }
      int64_t cols = 0;
      int64_t rows = 0;
      if (!ReadInteger(args[0], &cols) || !ReadInteger(args[1], &rows) || cols < kMinCols ||
          cols > kMaxCols || rows < kMinRows || rows > kMaxRows) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "term_resize grid is out of range", 39,
                           "component.invoke");
        return true;
      }
      state->auto_fit = false;
      state->ResizeGrid(static_cast<int>(cols), static_cast<int>(rows), true);
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_FIT: {
      if (!require_args(0, 0)) {
        return true;
      }
      state->auto_fit = true;
      state->FitToLayout();
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_SET_CELL_SIZE: {
      if (!require_args(2, 2)) {
        return true;
      }
      double width = 0.0;
      double height = 0.0;
      if (!ReadNumber(args[0], &width) || !ReadNumber(args[1], &height) || !std::isfinite(width) ||
          !std::isfinite(height) || width < 0.0 || height < 0.0 || width > 1024.0 ||
          height > 1024.0) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "term cell size is out of range", 39,
                           "component.invoke");
        return true;
      }
      state->cell_width_override = static_cast<float>(width);
      state->cell_height_override = static_cast<float>(height);
      state->MeasureCell();
      state->FitToLayout();
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_SCROLL_LINES: {
      if (!require_args(1, 1)) {
        return true;
      }
      int64_t delta = 0;
      if (!ReadInteger(args[0], &delta)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "term_scroll_lines expects an integer", 3,
                           "component.invoke");
        return true;
      }
      const int max_offset = state->MaxScrollOffset();
      const int next = std::clamp(
          static_cast<int>(std::clamp<int64_t>(delta, -1000000, 1000000)) + state->scroll_offset, 0,
          max_offset);
      if (next != state->scroll_offset) {
        state->scroll_offset = next;
        wy_value payload = wy_value_f64(static_cast<double>(next));
        state->EmitEvent(WY_EVENT_SCROLLED, &payload, nullptr);
        state->dirty = true;
      }
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_SCROLL_TO: {
      if (!require_args(1, 1)) {
        return true;
      }
      int64_t offset = 0;
      if (!ReadInteger(args[0], &offset) || offset < 0) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT,
                           "term_scroll_to expects a non-negative offset", 39, "component.invoke");
        return true;
      }
      const int next = std::clamp(static_cast<int>(std::min<int64_t>(offset, 1000000000)), 0,
                                  state->MaxScrollOffset());
      if (next != state->scroll_offset) {
        state->scroll_offset = next;
        wy_value payload = wy_value_f64(static_cast<double>(next));
        state->EmitEvent(WY_EVENT_SCROLLED, &payload, nullptr);
        state->dirty = true;
      }
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_SCROLL_TO_BOTTOM: {
      if (!require_args(0, 0)) {
        return true;
      }
      if (state->scroll_offset != 0) {
        state->scroll_offset = 0;
        wy_value payload = wy_value_f64(0.0);
        state->EmitEvent(WY_EVENT_SCROLLED, &payload, nullptr);
        state->dirty = true;
      }
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_SET_SELECTION: {
      if (!require_args(4, 4)) {
        return true;
      }
      int64_t values[4] = {};
      for (int index = 0; index < 4; ++index) {
        if (!ReadInteger(args[index], &values[index])) {
          *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT,
                             "term_set_selection expects four integers", 3, "component.invoke");
          return true;
        }
      }
      state->SetSelection(static_cast<int>(values[0]), static_cast<int>(values[1]),
                          static_cast<int>(values[2]), static_cast<int>(values[3]), true);
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_SET_SELECTION_MODE: {
      if (!require_args(1, 1)) {
        return true;
      }
      int64_t mode = 0;
      if (!ReadInteger(args[0], &mode) || (mode != 0 && mode != 1)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "selection mode must be 0 or 1", 39,
                           "component.invoke");
        return true;
      }
      state->selection_block = mode == 1;
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_COPY_SELECTION:
    case WY_ACTION_COPY: {
      if (!require_args(0, 0)) {
        return true;
      }
      if (!state->selection_active) {
        *out_status = Fail(ctx, WY_ERR_INVALID_STATE, "terminal has no active selection", 64,
                           "component.invoke");
        return true;
      }
      const std::string selected = state->SelectedText();
      if (selected.empty()) {
        *out_status =
            Fail(ctx, WY_ERR_INVALID_STATE, "terminal selection is empty", 64, "component.invoke");
        return true;
      }
      *out_status = wy_context_clipboard_write_text(ctx, selected.data(),
                                                    static_cast<uint32_t>(selected.size()));
      return true;
    }
    case WY_ACTION_TERM_PASTE_CLIPBOARD:
    case WY_ACTION_PASTE: {
      if (!require_args(0, 0)) {
        return true;
      }
      wy_buffer* buffer = nullptr;
      wy_status status = wy_context_clipboard_read_text(ctx, &buffer);
      if (status != WY_OK || buffer == nullptr) {
        *out_status = status == WY_OK ? WY_ERR_UNSUPPORTED : status;
        return true;
      }
      uint32_t size = 0;
      const char* text = wy_buffer_data(buffer, &size);
      if (text != nullptr && size != 0) {
        state->PasteText(std::string_view(text, size));
      }
      wy_buffer_release(buffer);
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_PASTE: {
      if (!require_args(1, 1)) {
        return true;
      }
      std::string_view text;
      *out_status = ValidateUtf8Text(ctx, args[0], "component.invoke", &text);
      if (*out_status != WY_OK) {
        return true;
      }
      state->PasteText(text);
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_SEND_KEY: {
      if (!require_args(1, 2)) {
        return true;
      }
      int64_t key = 0;
      int64_t modifiers = 0;
      if (!ReadInteger(args[0], &key) || (argc >= 2 && !ReadInteger(args[1], &modifiers))) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "term_send_key expects integers", 3,
                           "component.invoke");
        return true;
      }
      state->SendKey(static_cast<int32_t>(key), static_cast<uint32_t>(modifiers));
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_SEND_TEXT: {
      if (!require_args(1, 1)) {
        return true;
      }
      std::string_view text;
      *out_status = ValidateUtf8Text(ctx, args[0], "component.invoke", &text);
      if (*out_status != WY_OK) {
        return true;
      }
      state->SendText(text);
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_SEARCH: {
      if (!require_args(2, 2)) {
        return true;
      }
      std::string_view query;
      int64_t flags = 0;
      *out_status = ValidateUtf8Text(ctx, args[0], "component.invoke", &query);
      if (*out_status != WY_OK) {
        return true;
      }
      if (!ReadInteger(args[1], &flags) || flags < 0 || flags > 7) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "term_search flags are out of range", 39,
                           "component.invoke");
        return true;
      }
      state->search_query.assign(query.data(), query.size());
      state->search_flags = static_cast<int>(flags);
      state->RecomputeSearch();
      if (state->active_search_match >= 0) {
        state->ScrollToMatch(state->active_search_match);
      }
      wy_value payload = MakeI64(state->active_search_match);
      state->EmitEvent(WY_COMPONENT_EVENT_TERM_SEARCH_CHANGED, &payload, nullptr);
      if (result != nullptr) {
        *result = MakeI64(static_cast<int64_t>(state->search_matches.size()));
      }
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_SEARCH_NEXT:
    case WY_ACTION_TERM_SEARCH_PREVIOUS: {
      if (!require_args(0, 0)) {
        return true;
      }
      if (state->search_matches.empty()) {
        *out_status =
            Fail(ctx, WY_ERR_NOT_FOUND, "terminal search has no matches", 83, "component.invoke");
        return true;
      }
      const int count = static_cast<int>(state->search_matches.size());
      int next = state->active_search_match;
      if (action == WY_ACTION_TERM_SEARCH_NEXT) {
        next = (next + 1) % count;
      } else {
        next = (next <= 0 ? count : next) - 1;
      }
      state->active_search_match = next;
      state->ScrollToMatch(next);
      wy_value payload = MakeI64(next);
      state->EmitEvent(WY_COMPONENT_EVENT_TERM_SEARCH_CHANGED, &payload, nullptr);
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_CLEAR_SEARCH: {
      if (!require_args(0, 0)) {
        return true;
      }
      state->ClearSearch(true);
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_SCROLL_TO_MATCH: {
      if (!require_args(1, 1)) {
        return true;
      }
      int64_t index = 0;
      if (!ReadInteger(args[0], &index) || index < 0 ||
          index >= static_cast<int64_t>(state->search_matches.size())) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "search match index is invalid", 83,
                           "component.invoke");
        return true;
      }
      state->active_search_match = static_cast<int>(index);
      state->ScrollToMatch(static_cast<int>(index));
      wy_value payload = MakeI64(index);
      state->EmitEvent(WY_COMPONENT_EVENT_TERM_SEARCH_CHANGED, &payload, nullptr);
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_ACTIVATE_LINK: {
      if (!require_args(2, 2)) {
        return true;
      }
      int64_t row = 0;
      int64_t col = 0;
      if (!ReadInteger(args[0], &row) || !ReadInteger(args[1], &col)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "link coordinates are invalid", 3,
                           "component.invoke");
        return true;
      }
      std::string uri;
      if (!state->LinkAtCell(static_cast<int>(row), static_cast<int>(col), &uri)) {
        *out_status =
            Fail(ctx, WY_ERR_NOT_FOUND, "no link at the requested cell", 83, "component.invoke");
        return true;
      }
      state->EmitEvent(WY_COMPONENT_EVENT_TERM_LINK_ACTIVATED, nullptr, &uri, 0, 0);
      *out_status = WY_OK;
      return true;
    }
    case WY_ACTION_TERM_SET_PALETTE_COLOR: {
      if (!require_args(2, 2)) {
        return true;
      }
      int64_t index = 0;
      if (!ReadInteger(args[0], &index) || index < 0 || index >= 256 ||
          args[1].kind != WY_VALUE_COLOR) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "palette color arguments are invalid", 3,
                           "component.invoke");
        return true;
      }
      state->palette[static_cast<size_t>(index)] = args[1].color;
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_RESET_PALETTE: {
      if (!require_args(0, 0)) {
        return true;
      }
      state->ResetPalette();
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_CLEAR_SCROLLBACK: {
      if (!require_args(0, 0)) {
        return true;
      }
      state->scrollback.clear();
      state->scroll_offset = 0;
      state->dirty = true;
      wy_value payload = wy_value_f64(0.0);
      state->EmitEvent(WY_EVENT_SCROLLED, &payload, nullptr);
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_RESET: {
      if (!require_args(0, 0)) {
        return true;
      }
      if (state->screen != nullptr) {
        vterm_screen_reset(state->screen, 1);
      }
      state->scrollback.clear();
      state->scroll_offset = 0;
      state->ClearLinks();
      state->ClearSelection(false);
      state->ClearSearch(false);
      state->ClearComposition();
      state->title.clear();
      state->cursor_visible = true;
      state->cursor_blink = true;
      state->cursor_blink_visible = true;
      state->cursor_style = 0;
      state->mouse_mode = 0;
      state->focus_reporting = false;
      state->bracketed_paste = false;
      state->application_cursor = false;
      state->application_keypad = false;
      state->auto_wrap = true;
      state->reverse_video = false;
      state->origin_mode = false;
      state->alt_screen = false;
      state->dirty = true;
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TERM_REFRESH_A11Y: {
      if (!require_args(0, 0)) {
        return true;
      }
      state->UpdateA11y();
      *out_status = WY_OK;
      return true;
    }
    case WY_ACTION_TERM_TAKE_OUTPUT: {
      if (!require_args(0, 0)) {
        return true;
      }
      state->taken_output = state->output_queue;
      state->output_queue.clear();
      if (result != nullptr) {
        *result = MakeBorrowedStringValue(state->taken_output);
      }
      *out_status = WY_OK;
      return true;
    }
    case WY_ACTION_CLEAR_SELECTION: {
      if (!require_args(0, 0)) {
        return true;
      }
      state->ClearSelection(true);
      *out_status = state->FlushPending();
      return true;
    }
    case WY_ACTION_TICK: {
      double delta_ms = 16.0;
      if (argc != 0 &&
          (!ReadNumber(args[0], &delta_ms) || !std::isfinite(delta_ms) || delta_ms < 0.0)) {
        *out_status =
            Fail(ctx, WY_ERR_INVALID_ARGUMENT, "tick duration is invalid", 39, "component.invoke");
        return true;
      }
      AdvanceBlink(*state, delta_ms / 1000.0);
      *out_status = WY_OK;
      return true;
    }
    default:
      return false;
  }
}

bool QueryTerm(wy_context* ctx, wy_node host, ComponentData& data, uint32_t query,
               const wy_value* args, uint32_t argc, wy_query_fn fn, void* user,
               wy_status* out_status) {
  (void)host;
  if (query < WY_QUERY_TERM_CELL_AT || query > WY_QUERY_TERM_PALETTE_COLOR) {
    return false;
  }
  const TermState* state = StateOf(data);
  if (state == nullptr) {
    *out_status = WY_ERR_INVALID_STATE;
    return true;
  }
  auto require_args = [&](uint32_t minimum, uint32_t maximum) {
    if (argc < minimum || argc > maximum || (args == nullptr && argc != 0)) {
      *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "query argument count is invalid", 67,
                         "component.query");
      return false;
    }
    return true;
  };
  *out_status = WY_OK;
  switch (query) {
    case WY_QUERY_TERM_CELL_AT: {
      if (!require_args(2, 2)) {
        return true;
      }
      int64_t row = 0;
      int64_t col = 0;
      if (!ReadInteger(args[0], &row) || !ReadInteger(args[1], &col) || row < 0 || col < 0 ||
          row >= state->BufferRows() || col >= state->cols) {
        *out_status =
            Fail(ctx, WY_ERR_NOT_FOUND, "cell coordinates are out of range", 83, "component.query");
        return true;
      }
      TermCell cell = {};
      uint32_t link_id = 0;
      if (!state->CellAt(static_cast<int>(row), static_cast<int>(col), &cell, &link_id)) {
        *out_status = Fail(ctx, WY_ERR_NOT_FOUND, "cell is unavailable", 83, "component.query");
        return true;
      }
      wy_component_term_cell info = {};
      std::string text;
      FillCellInfo(*state, static_cast<int>(row), static_cast<int>(col), cell, link_id, &info,
                   &text);
      wy_query_item item = MakeQueryItem(query);
      item.text.len = static_cast<uint32_t>(text.size());
      item.text.flags = WY_STR_BORROWED;
      item.text.data = text.data();
      item.data = &info;
      item.data_size = sizeof(info);
      *out_status = EmitQueryItem(fn, user, item);
      return true;
    }
    case WY_QUERY_TERM_ROW_TEXT: {
      if (!require_args(1, 1)) {
        return true;
      }
      int64_t row = 0;
      if (!ReadInteger(args[0], &row) || row < 0 || row >= state->BufferRows()) {
        *out_status =
            Fail(ctx, WY_ERR_NOT_FOUND, "row index is out of range", 83, "component.query");
        return true;
      }
      wy_component_term_row info = {};
      std::string text;
      FillRowInfo(*state, static_cast<int>(row), &info, &text);
      wy_query_item item = MakeQueryItem(query);
      item.text.len = static_cast<uint32_t>(text.size());
      item.text.flags = WY_STR_BORROWED;
      item.text.data = text.data();
      item.data = &info;
      item.data_size = sizeof(info);
      *out_status = EmitQueryItem(fn, user, item);
      return true;
    }
    case WY_QUERY_TERM_METRICS: {
      if (!require_args(0, 0)) {
        return true;
      }
      wy_component_term_metrics info = {};
      FillMetrics(*state, &info);
      wy_query_item item = MakeQueryItem(query);
      item.data = &info;
      item.data_size = sizeof(info);
      *out_status = EmitQueryItem(fn, user, item);
      return true;
    }
    case WY_QUERY_TERM_SELECTION: {
      if (!require_args(0, 0)) {
        return true;
      }
      wy_component_term_selection info = {};
      info.struct_size = WY_COMPONENT_TERM_SELECTION_MIN_SIZE;
      info.flags =
          (state->selection_active ? static_cast<uint32_t>(WY_COMPONENT_TERM_SELECTION_ACTIVE)
                                   : 0u) |
          (state->selection_block ? static_cast<uint32_t>(WY_COMPONENT_TERM_SELECTION_BLOCK) : 0u);
      info.start_row = state->sel_start_row;
      info.start_col = state->sel_start_col;
      info.end_row = state->sel_end_row;
      info.end_col = state->sel_end_col;
      wy_query_item item = MakeQueryItem(query);
      item.data = &info;
      item.data_size = sizeof(info);
      *out_status = EmitQueryItem(fn, user, item);
      return true;
    }
    case WY_QUERY_TERM_SELECTED_TEXT: {
      if (!require_args(0, 0)) {
        return true;
      }
      const std::string text = state->SelectedText();
      wy_query_item item = MakeQueryItem(query);
      item.text.len = static_cast<uint32_t>(text.size());
      item.text.flags = WY_STR_BORROWED;
      item.text.data = text.data();
      item.value = MakeBorrowedStringValue(text);
      *out_status = EmitQueryItem(fn, user, item);
      return true;
    }
    case WY_QUERY_TERM_SEARCH_MATCHES: {
      if (!require_args(0, 0)) {
        return true;
      }
      const uint32_t count = static_cast<uint32_t>(state->search_matches.size());
      for (uint32_t index = 0; index < count; ++index) {
        const SearchMatch& match = state->search_matches[index];
        wy_component_term_search_match info = {};
        info.struct_size = WY_COMPONENT_TERM_SEARCH_MATCH_MIN_SIZE;
        info.row = match.start_row;
        info.col = match.start_col;
        info.end_row = match.end_row;
        info.end_col = match.end_col;
        info.length = match.length;
        wy_query_item item = MakeQueryItem(query);
        item.index = index;
        item.count = count;
        item.data = &info;
        item.data_size = sizeof(info);
        bool stopped = false;
        *out_status = EmitQueryItem(fn, user, item, &stopped);
        if (stopped || *out_status != WY_OK) {
          return true;
        }
      }
      return true;
    }
    case WY_QUERY_TERM_LINKS: {
      if (!require_args(0, 0)) {
        return true;
      }
      const std::vector<LinkSpan> links = state->CollectLinks();
      const uint32_t count = static_cast<uint32_t>(links.size());
      for (uint32_t index = 0; index < count; ++index) {
        const LinkSpan& link = links[index];
        wy_component_term_link info = {};
        info.struct_size = WY_COMPONENT_TERM_LINK_MIN_SIZE;
        info.flags = WY_COMPONENT_TERM_LINK_EXPLICIT;
        info.start_row = link.start_row;
        info.start_col = link.start_col;
        info.end_row = link.end_row;
        info.end_col = link.end_col;
        wy_query_item item = MakeQueryItem(query);
        item.index = index;
        item.count = count;
        item.data = &info;
        item.data_size = sizeof(info);
        item.text.len = static_cast<uint32_t>(link.uri.size());
        item.text.flags = WY_STR_BORROWED;
        item.text.data = link.uri.data();
        bool stopped = false;
        *out_status = EmitQueryItem(fn, user, item, &stopped);
        if (stopped || *out_status != WY_OK) {
          return true;
        }
      }
      return true;
    }
    case WY_QUERY_TERM_LINK_AT: {
      if (!require_args(2, 2)) {
        return true;
      }
      int64_t row = 0;
      int64_t col = 0;
      if (!ReadInteger(args[0], &row) || !ReadInteger(args[1], &col)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "link coordinates are invalid", 3,
                           "component.query");
        return true;
      }
      std::string uri;
      (void)state->LinkAtCell(static_cast<int>(row), static_cast<int>(col), &uri);
      wy_query_item item = MakeQueryItem(query);
      item.text.len = static_cast<uint32_t>(uri.size());
      item.text.flags = WY_STR_BORROWED;
      item.text.data = uri.data();
      item.value = MakeBool(!uri.empty());
      *out_status = EmitQueryItem(fn, user, item);
      return true;
    }
    case WY_QUERY_TERM_ACCESSIBILITY_LINES: {
      if (!require_args(0, 0)) {
        return true;
      }
      const int top = state->ViewportTopBufferRow();
      const int total = state->rows;
      for (int row = 0; row < total; ++row) {
        const int buffer_row = state->alt_screen ? row : top + row;
        if (buffer_row < 0 || buffer_row >= state->BufferRows()) {
          continue;
        }
        wy_component_term_row info = {};
        std::string text;
        FillRowInfo(*state, buffer_row, &info, &text);
        wy_query_item item = MakeQueryItem(query);
        item.index = static_cast<uint32_t>(row);
        item.count = static_cast<uint32_t>(total);
        item.data = &info;
        item.data_size = sizeof(info);
        item.text.len = static_cast<uint32_t>(text.size());
        item.text.flags = WY_STR_BORROWED;
        item.text.data = text.data();
        bool stopped = false;
        *out_status = EmitQueryItem(fn, user, item, &stopped);
        if (stopped || *out_status != WY_OK) {
          return true;
        }
      }
      return true;
    }
    case WY_QUERY_TERM_ACCESSIBILITY_CELLS: {
      if (!require_args(0, 0)) {
        return true;
      }
      const int top = state->ViewportTopBufferRow();
      const uint32_t total = static_cast<uint32_t>(std::max(0, state->rows * state->cols));
      uint32_t index = 0;
      for (int screen_row = 0; screen_row < state->rows; ++screen_row) {
        const int buffer_row = state->alt_screen ? screen_row : top + screen_row;
        if (buffer_row < 0 || buffer_row >= state->BufferRows()) {
          index += static_cast<uint32_t>(std::max(0, state->cols));
          continue;
        }
        for (int col = 0; col < state->cols && index < static_cast<uint32_t>(kMaxQueryItems);
             ++col, ++index) {
          TermCell cell = {};
          uint32_t link_id = 0;
          (void)state->CellAt(buffer_row, col, &cell, &link_id);
          wy_component_term_cell info = {};
          std::string text;
          FillCellInfo(*state, buffer_row, col, cell, link_id, &info, &text);
          wy_query_item item = MakeQueryItem(query);
          item.index = index;
          item.count = total;
          item.data = &info;
          item.data_size = sizeof(info);
          item.text.len = static_cast<uint32_t>(text.size());
          item.text.flags = WY_STR_BORROWED;
          item.text.data = text.data();
          bool stopped = false;
          *out_status = EmitQueryItem(fn, user, item, &stopped);
          if (stopped || *out_status != WY_OK) {
            return true;
          }
        }
      }
      return true;
    }
    case WY_QUERY_TERM_PALETTE_COLOR: {
      if (!require_args(1, 1)) {
        return true;
      }
      int64_t index = 0;
      if (!ReadInteger(args[0], &index) || index < 0 || index >= 256) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "palette index is out of range", 39,
                           "component.query");
        return true;
      }
      wy_query_item item = MakeQueryItem(query);
      item.value = MakeColorValue(state->palette[static_cast<size_t>(index)]);
      *out_status = EmitQueryItem(fn, user, item);
      return true;
    }
    default:
      *out_status = WY_ERR_UNSUPPORTED;
      return true;
  }
}

void SyncTermLayout(wy_context* ctx, wy_node host, ComponentData& data) {
  (void)ctx;
  (void)host;
  TermState* state = StateOf(data);
  if (state == nullptr) {
    return;
  }
  state->FitToLayout();
  if (state->dirty) {
    state->RenderCanvas();
    state->UpdateA11y();
    state->UpdateImeMetrics(data);
    state->dirty = false;
  }
}

bool TermPointerEvent(wy_context* ctx, wy_node host, ComponentData& data, const DebugEvent& event,
                      bool* out_capture) {
  TermState* state = StateOf(data);
  if (out_capture != nullptr) {
    *out_capture = false;
  }
  if (state == nullptr) {
    return false;
  }
  const Node* host_node = FindNode(ctx, host);
  if (host_node == nullptr) {
    return false;
  }
  const uint32_t modifiers = event.modifiers;
  const bool shift = (modifiers & WY_MOD_SHIFT) != 0;
  const bool mouse_owned = state->mouse_mode != 0 && !shift;
  switch (event.type) {
    case WY_EVENT_POINTER_DOWN: {
      if (!host_node->enabled) {
        return true;
      }
      int viewport_row = 0;
      int col = 0;
      if (!MapPointerToCell(ctx, *state, event, false, &viewport_row, &col, nullptr, nullptr)) {
        return true;
      }
      if (mouse_owned) {
        state->SendMouse(viewport_row, col, event.button <= 1 ? 1 : event.button, true, modifiers);
        state->mouse_button = event.button <= 1 ? 1 : event.button;
        state->pointer_x = col;
        state->pointer_y = viewport_row;
        if (out_capture != nullptr) {
          *out_capture = true;
        }
        (void)state->FlushPending();
        return true;
      }
      if (event.button == 3) {
        state->ClearSelection(true);
        (void)state->FlushPending();
        return true;
      }
      if (event.button == 2) {
        if (state->PasteClipboard()) {
          (void)state->FlushPending();
        }
        return true;
      }
      const int buffer_row =
          state->alt_screen ? viewport_row : state->ViewportTopBufferRow() + viewport_row;
      UpdateHoveredLink(*state, buffer_row, col);
      if ((modifiers & WY_MOD_CTRL) != 0) {
        std::string uri;
        if (state->LinkAtCell(buffer_row, col, &uri)) {
          wy_value payload = wy_value_zero();
          payload.kind = WY_VALUE_RECT;
          payload.rect =
              wy_rect{static_cast<float>(col), static_cast<float>(viewport_row), 0.0f, 0.0f};
          state->EmitEvent(WY_COMPONENT_EVENT_TERM_LINK_ACTIVATED, &payload, &uri, 0, 0);
          return true;
        }
      }
      const double now = EventSeconds(event);
      const bool same_cell = buffer_row == state->last_click_row && col == state->last_click_col;
      const double delta = now - state->last_click_time;
      if (same_cell && delta >= 0.0 && delta <= kMultiClickSeconds) {
        ++state->last_click_count;
      } else {
        state->last_click_count = 1;
      }
      if (state->last_click_count > 3) {
        state->last_click_count = 1;
      }
      state->last_click_time = now;
      state->last_click_row = buffer_row;
      state->last_click_col = col;
      if (state->last_click_count == 2) {
        state->SelectWordAt(buffer_row, col);
        state->dragging = false;
        (void)state->FlushPending();
        return true;
      }
      if (state->last_click_count == 3) {
        state->SelectLineAt(buffer_row);
        state->dragging = false;
        (void)state->FlushPending();
        return true;
      }
      if (shift && state->selection_active) {
        const int anchor_row = state->sel_start_row;
        const int anchor_col = state->sel_start_col;
        state->sel_start_row = anchor_row;
        state->sel_start_col = anchor_col;
        state->sel_end_row = buffer_row;
        state->sel_end_col = col + 1;
        state->selection_active = true;
        wy_value payload = wy_value_i64(1);
        state->EmitEvent(WY_EVENT_SELECTION_CHANGED, &payload, nullptr);
        state->dirty = true;
        (void)state->FlushPending();
        return true;
      }
      state->dragging = true;
      state->drag_anchor_row = buffer_row;
      state->drag_anchor_col = col;
      state->SetSelection(buffer_row, col, buffer_row, col + 1, true);
      if (out_capture != nullptr) {
        *out_capture = true;
      }
      (void)state->FlushPending();
      return true;
    }
    case WY_EVENT_POINTER_MOVE: {
      if (state->dragging) {
        int viewport_row = 0;
        int col = 0;
        if (!MapPointerToCell(ctx, *state, event, true, &viewport_row, &col, nullptr, nullptr)) {
          return true;
        }
        const int buffer_row =
            state->alt_screen ? viewport_row : state->ViewportTopBufferRow() + viewport_row;
        state->sel_start_row = state->drag_anchor_row;
        state->sel_start_col = state->drag_anchor_col;
        state->sel_end_row = buffer_row;
        state->sel_end_col = col + 1;
        state->selection_active = true;
        wy_value payload = wy_value_i64(1);
        state->EmitEvent(WY_EVENT_SELECTION_CHANGED, &payload, nullptr);
        state->dirty = true;
        if (out_capture != nullptr) {
          *out_capture = true;
        }
        (void)state->FlushPending();
        return true;
      }
      if (mouse_owned) {
        int viewport_row = 0;
        int col = 0;
        if (!MapPointerToCell(ctx, *state, event, true, &viewport_row, &col, nullptr, nullptr)) {
          return true;
        }
        state->SendMouseMove(viewport_row, col, modifiers);
        if (out_capture != nullptr) {
          *out_capture = true;
        }
        (void)state->FlushPending();
        return true;
      }
      int viewport_row = 0;
      int col = 0;
      if (MapPointerToCell(ctx, *state, event, false, &viewport_row, &col, nullptr, nullptr)) {
        const int buffer_row =
            state->alt_screen ? viewport_row : state->ViewportTopBufferRow() + viewport_row;
        UpdateHoveredLink(*state, buffer_row, col);
        (void)state->FlushPending();
      } else if (!state->hovered_link.empty()) {
        state->hovered_link.clear();
        state->hovered_link_id = 0;
        state->dirty = true;
        (void)state->FlushPending();
      }
      return true;
    }
    case WY_EVENT_POINTER_UP: {
      if (state->mouse_button != 0 && state->mouse_mode != 0) {
        int viewport_row = 0;
        int col = 0;
        (void)MapPointerToCell(ctx, *state, event, true, &viewport_row, &col, nullptr, nullptr);
        state->SendMouse(viewport_row, col, state->mouse_button, false, modifiers);
        state->mouse_button = 0;
        (void)state->FlushPending();
        return true;
      }
      if (state->dragging) {
        state->dragging = false;
        (void)state->FlushPending();
        return true;
      }
      return true;
    }
    case WY_EVENT_POINTER_CANCEL: {
      state->dragging = false;
      state->mouse_button = 0;
      state->hovered_link.clear();
      state->hovered_link_id = 0;
      state->dirty = true;
      (void)state->FlushPending();
      return true;
    }
    case WY_EVENT_POINTER_LEAVE: {
      if (state->dragging || state->mouse_button != 0) {
        return false;
      }
      if (!state->hovered_link.empty()) {
        state->hovered_link.clear();
        state->hovered_link_id = 0;
        state->dirty = true;
        (void)state->FlushPending();
      }
      return false;
    }
    default:
      return false;
  }
}

bool TermWheelEvent(wy_context* ctx, wy_node host, ComponentData& data, const DebugEvent& event) {
  (void)host;
  TermState* state = StateOf(data);
  if (state == nullptr) {
    return false;
  }
  const uint32_t modifiers = event.modifiers;
  const bool shift = (modifiers & WY_MOD_SHIFT) != 0;
  if (state->mouse_mode != 0 && !shift) {
    int viewport_row = 0;
    int col = 0;
    (void)MapPointerToCell(ctx, *state, event, true, &viewport_row, &col, nullptr, nullptr);
    const bool horizontal = std::fabs(event.dx) > std::fabs(event.dy);
    const bool up = horizontal ? event.dx < 0.0 : event.dy < 0.0;
    state->SendWheel(viewport_row, col, up, horizontal, modifiers);
    (void)state->FlushPending();
    return true;
  }
  if (state->alt_screen || state->MaxScrollOffset() <= 0) {
    return false;
  }
  const double primary = std::fabs(event.dy) >= std::fabs(event.dx) ? event.dy : event.dx;
  if (primary == 0.0 || !std::isfinite(primary)) {
    return false;
  }
  const int lines = std::max(1, static_cast<int>(std::lround(std::fabs(primary) / 24.0)));
  const int delta = primary > 0.0 ? -lines : lines;
  const int next = std::clamp(state->scroll_offset + delta, 0, state->MaxScrollOffset());
  if (next != state->scroll_offset) {
    state->scroll_offset = next;
    wy_value payload = wy_value_f64(static_cast<double>(next));
    state->EmitEvent(WY_EVENT_SCROLLED, &payload, nullptr);
    state->dirty = true;
    (void)state->FlushPending();
  }
  return true;
}

bool TermKeyEvent(wy_context* ctx, wy_node host, ComponentData& data, const DebugEvent& event) {
  (void)ctx;
  (void)host;
  TermState* state = StateOf(data);
  if (state == nullptr || event.type != WY_EVENT_KEY_DOWN) {
    return false;
  }
  const uint32_t modifiers = event.modifiers;
  const bool ctrl = (modifiers & WY_MOD_CTRL) != 0;
  const bool alt = (modifiers & WY_MOD_ALT) != 0;
  const bool shift = (modifiers & WY_MOD_SHIFT) != 0;
  if (ctrl && shift && (event.key == 'c' || event.key == 'C')) {
    if (state->CopySelectionToClipboard()) {
      (void)state->FlushPending();
    }
    return true;
  }
  if (ctrl && shift && (event.key == 'v' || event.key == 'V')) {
    if (state->PasteClipboard()) {
      (void)state->FlushPending();
    }
    return true;
  }
  if (event.key == WY_KEY_ESCAPE && !state->composition.empty()) {
    state->ClearComposition();
    state->dirty = true;
    (void)state->FlushPending();
    return true;
  }
  bool special = false;
  switch (event.key) {
    case WY_KEY_ENTER:
    case WY_KEY_TAB:
    case WY_KEY_BACKSPACE:
    case WY_KEY_ESCAPE:
    case WY_KEY_UP:
    case WY_KEY_DOWN:
    case WY_KEY_LEFT:
    case WY_KEY_RIGHT:
    case WY_KEY_INSERT:
    case WY_KEY_DELETE:
    case WY_KEY_HOME:
    case WY_KEY_END:
    case WY_KEY_PAGE_UP:
    case WY_KEY_PAGE_DOWN:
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
      special = true;
      break;
    default:
      break;
  }
  if (special || ctrl || alt) {
    state->SendKey(event.key, modifiers);
    (void)state->FlushPending();
    return true;
  }
  return false;
}

bool TermTextInput(wy_context* ctx, wy_node host, ComponentData& data, std::string_view text) {
  (void)ctx;
  (void)host;
  TermState* state = StateOf(data);
  if (state == nullptr || text.empty()) {
    return false;
  }
  state->ClearComposition();
  state->SendText(text);
  (void)state->FlushPending();
  return true;
}

bool TermTextEditing(wy_context* ctx, wy_node host, ComponentData& data, std::string_view text) {
  (void)ctx;
  (void)host;
  TermState* state = StateOf(data);
  if (state == nullptr) {
    return false;
  }
  try {
    state->composition.assign(text.data(), std::min<size_t>(text.size(), kMaxCompositionBytes));
  } catch (...) {
    state->composition.clear();
  }
  data.composition_text = state->composition;
  data.ime_active = !state->composition.empty();
  state->UpdateImeMetrics(data);
  state->dirty = true;
  (void)state->FlushPending();
  return true;
}

bool TermTextCandidates(wy_context* ctx, wy_node host, ComponentData& data, int32_t candidate_count,
                        int32_t selected_candidate) {
  (void)ctx;
  (void)host;
  (void)data;
  (void)candidate_count;
  (void)selected_candidate;
  return true;
}

void TermFocusEvent(wy_context* ctx, wy_node host, ComponentData& data, bool focused) {
  (void)host;
  TermState* state = StateOf(data);
  if (state == nullptr) {
    return;
  }
  state->focused = focused;
  state->cursor_blink_visible = true;
  state->blink_elapsed = 0.0;
  if (!focused) {
    state->ClearComposition();
    data.composition_text.clear();
    data.ime_active = false;
    state->dragging = false;
    state->mouse_button = 0;
  }
  if (state->vstate != nullptr) {
    if (focused) {
      vterm_state_focus_in(state->vstate);
    } else {
      vterm_state_focus_out(state->vstate);
    }
  }
  state->UpdateImeMetrics(data);
  if (focused) {
    state->PublishImeMetrics(data);
  }
  state->dirty = true;
  (void)state->FlushPending();
  (void)ctx;
}

void TermA11yAction(wy_context* ctx, wy_node host, ComponentData& data, int32_t action,
                    float value) {
  (void)ctx;
  (void)host;
  (void)data;
  (void)action;
  (void)value;
}

bool TermHasMotion(wy_context* ctx, wy_node host, ComponentData& data) {
  (void)ctx;
  (void)host;
  const TermState* state = StateOf(data);
  if (state == nullptr || !state->focused) {
    return false;
  }
  return (state->cursor_visible && state->cursor_blink) || state->blink_cells_present;
}

void TermAdvance(wy_context* ctx, wy_node host, ComponentData& data, double dt) {
  (void)ctx;
  (void)host;
  TermState* state = StateOf(data);
  if (state == nullptr || !state->focused) {
    return;
  }
  if (!((state->cursor_visible && state->cursor_blink) || state->blink_cells_present)) {
    return;
  }
  AdvanceBlink(*state, dt);
}

void TermMeasureIme(wy_context* ctx, wy_node host, ComponentData& data) {
  (void)ctx;
  (void)host;
  TermState* state = StateOf(data);
  if (state != nullptr) {
    state->UpdateImeMetrics(data);
  }
}

void DestroyTermState(void* state) { delete static_cast<TermState*>(state); }

ComponentExtensionOps MakeOps() {
  ComponentExtensionOps ops = {};
  ops.create = [](wy_context* ctx, wy_node host, ComponentData& data,
                  std::string_view operation) -> wy_status {
    try {
      return CreateTerm(ctx, host, data, operation);
    } catch (...) {
      return WY_ERR_OUT_OF_MEMORY;
    }
  };
  ops.destroy = [](void* state) {
    try {
      DestroyTermState(state);
    } catch (...) {
    }
  };
  ops.set_property = [](wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                        const wy_value& value, std::string_view operation,
                        wy_status* out_status) -> bool {
    try {
      return SetTermProperty(ctx, host, data, prop, value, operation, out_status);
    } catch (...) {
      if (out_status != nullptr) {
        *out_status = WY_ERR_OUT_OF_MEMORY;
      }
      return true;
    }
  };
  ops.get_property = [](wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                        wy_value* out, std::string_view operation, wy_status* out_status) -> bool {
    try {
      return GetTermProperty(ctx, host, data, prop, out, operation, out_status);
    } catch (...) {
      if (out_status != nullptr) {
        *out_status = WY_ERR_OUT_OF_MEMORY;
      }
      return true;
    }
  };
  ops.reset_property = [](wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                          std::string_view operation, wy_status* out_status) -> bool {
    try {
      return ResetTermProperty(ctx, host, data, prop, operation, out_status);
    } catch (...) {
      if (out_status != nullptr) {
        *out_status = WY_ERR_OUT_OF_MEMORY;
      }
      return true;
    }
  };
  ops.invoke = [](wy_context* ctx, wy_node host, ComponentData& data, uint32_t action,
                  const wy_value* args, uint32_t argc, wy_value* result,
                  wy_status* out_status) -> bool {
    try {
      return InvokeTerm(ctx, host, data, action, args, argc, result, out_status);
    } catch (...) {
      if (out_status != nullptr) {
        *out_status = WY_ERR_OUT_OF_MEMORY;
      }
      return true;
    }
  };
  ops.query = [](wy_context* ctx, wy_node host, ComponentData& data, uint32_t query,
                 const wy_value* args, uint32_t argc, wy_query_fn fn, void* user,
                 wy_status* out_status) -> bool {
    try {
      return QueryTerm(ctx, host, data, query, args, argc, fn, user, out_status);
    } catch (...) {
      if (out_status != nullptr) {
        *out_status = WY_ERR_OUT_OF_MEMORY;
      }
      return true;
    }
  };
  ops.sync_layout = [](wy_context* ctx, wy_node host, ComponentData& data) {
    try {
      SyncTermLayout(ctx, host, data);
    } catch (...) {
    }
  };
  ops.pointer_event = [](wy_context* ctx, wy_node host, ComponentData& data,
                         const DebugEvent& event, bool* out_capture) -> bool {
    try {
      return TermPointerEvent(ctx, host, data, event, out_capture);
    } catch (...) {
      if (out_capture != nullptr) {
        *out_capture = false;
      }
      return false;
    }
  };
  ops.wheel_event = [](wy_context* ctx, wy_node host, ComponentData& data,
                       const DebugEvent& event) -> bool {
    try {
      return TermWheelEvent(ctx, host, data, event);
    } catch (...) {
      return false;
    }
  };
  ops.key_event = [](wy_context* ctx, wy_node host, ComponentData& data,
                     const DebugEvent& event) -> bool {
    try {
      return TermKeyEvent(ctx, host, data, event);
    } catch (...) {
      return false;
    }
  };
  ops.text_input = [](wy_context* ctx, wy_node host, ComponentData& data,
                      std::string_view text) -> bool {
    try {
      return TermTextInput(ctx, host, data, text);
    } catch (...) {
      return false;
    }
  };
  ops.text_editing = [](wy_context* ctx, wy_node host, ComponentData& data,
                        std::string_view text) -> bool {
    try {
      return TermTextEditing(ctx, host, data, text);
    } catch (...) {
      return false;
    }
  };
  ops.text_candidates = [](wy_context* ctx, wy_node host, ComponentData& data,
                           int32_t candidate_count, int32_t selected_candidate) -> bool {
    try {
      return TermTextCandidates(ctx, host, data, candidate_count, selected_candidate);
    } catch (...) {
      return false;
    }
  };
  ops.focus_event = [](wy_context* ctx, wy_node host, ComponentData& data, bool focused) {
    try {
      TermFocusEvent(ctx, host, data, focused);
    } catch (...) {
    }
  };
  ops.a11y_action = [](wy_context* ctx, wy_node host, ComponentData& data, int32_t action,
                       float value) {
    try {
      TermA11yAction(ctx, host, data, action, value);
    } catch (...) {
    }
  };
  ops.has_motion = [](wy_context* ctx, wy_node host, ComponentData& data) -> bool {
    try {
      return TermHasMotion(ctx, host, data);
    } catch (...) {
      return false;
    }
  };
  ops.advance = [](wy_context* ctx, wy_node host, ComponentData& data, double dt) {
    try {
      TermAdvance(ctx, host, data, dt);
    } catch (...) {
    }
  };
  ops.measure_ime = [](wy_context* ctx, wy_node host, ComponentData& data) {
    try {
      TermMeasureIme(ctx, host, data);
    } catch (...) {
    }
  };
  return ops;
}

}  // namespace
}  // namespace term

const ComponentExtensionOps* TermComponentExtensionOps() {
  static const ComponentExtensionOps ops = term::MakeOps();
  return &ops;
}

}  // namespace wenyi
