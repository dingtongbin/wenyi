// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "term_internal.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace wenyi {
namespace term {
namespace {

void FillRect(wy_canvas* canvas, const wy_rect& rect, wy_color color) {
  if (canvas == nullptr || rect.w <= 0.0f || rect.h <= 0.0f || color.a == 0) {
    return;
  }
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, rect, 0.0f, 0.0f);
  wy_canvas_fill(canvas, color, WY_FILL_NONZERO);
}

}  // namespace

wy_color TermState::ResolveColor(const VTermColor& color, bool is_foreground, bool bold) const {
  (void)bold;
  if (VTERM_COLOR_IS_DEFAULT_FG(&color)) {
    return this->foreground;
  }
  if (VTERM_COLOR_IS_DEFAULT_BG(&color)) {
    return background;
  }
  if (VTERM_COLOR_IS_INDEXED(&color)) {
    const int index = static_cast<int>(color.indexed.idx);
    if (index >= 0 && index < 256) {
      return palette[static_cast<size_t>(index)];
    }
    return is_foreground ? this->foreground : background;
  }
  if (VTERM_COLOR_IS_RGB(&color)) {
    return wy_color{color.rgb.red, color.rgb.green, color.rgb.blue, 255};
  }
  return is_foreground ? this->foreground : background;
}

void TermState::DrawCellText(wy_canvas* canvas, const TermCell& cell, float x, float baseline_y,
                             float width, wy_color color, bool bold, bool italic, int underline,
                             int baseline_shift, bool small) {
  if (canvas == nullptr || cell.width == 0) {
    return;
  }
  std::string text;
  if (!CellText(cell, &text)) {
    return;
  }
  float size = small ? std::max(1.0f, font_size * 0.75f) : font_size;
  float text_baseline = baseline_y;
  if (baseline_shift == 1) {
    text_baseline -= size * 0.18f;
  } else if (baseline_shift == 2) {
    text_baseline += size * 0.18f;
  }
  const bool double_width = cell.attrs.dwl != 0;
  float transform[6] = {double_width ? 2.0f : 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
  if (italic) {
    transform[2] = -0.2f;
    transform[4] = 0.2f * text_baseline;
  }
  wy_text_style style = {};
  wy_text_style_init(&style);
  style.font = font_handle;
  style.size = size;
  style.line_height = cell_height;
  style.color = color;
  style.align = 0;
  style.wrap = 0;
  style.letter_spacing = 0.0f;
  wy_canvas_set_transform(canvas, transform);
  wy_canvas_draw_text(canvas, text.data(), static_cast<uint32_t>(text.size()),
                      wy_point{x, text_baseline}, &style);
  if (bold) {
    wy_canvas_draw_text(canvas, text.data(), static_cast<uint32_t>(text.size()),
                        wy_point{x + 0.5f, text_baseline}, &style);
  }
  const float identity[6] = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
  wy_canvas_set_transform(canvas, identity);
  (void)width;
  (void)underline;
}

void TermState::RenderCanvas() {
  if (ctx == nullptr || canvas_node == 0) {
    return;
  }
  Node* canvas_node_ptr = FindNode(ctx, canvas_node);
  if (canvas_node_ptr == nullptr || canvas_node_ptr->kind != WY_NODE_CANVAS) {
    return;
  }
  const Node* host_node = FindNode(ctx, host);
  const float grid_width = static_cast<float>(cols) * cell_width;
  const float grid_height = static_cast<float>(rows) * cell_height;
  float width = canvas_node_ptr->layout.w;
  float height = canvas_node_ptr->layout.h;
  if (width <= 0.0f || height <= 0.0f) {
    if (host_node != nullptr) {
      width = host_node->layout.w - host_node->style.border_width[1] -
              host_node->style.border_width[3] - host_node->style.padding[1] -
              host_node->style.padding[3];
      height = host_node->layout.h - host_node->style.border_width[0] -
               host_node->style.border_width[2] - host_node->style.padding[0] -
               host_node->style.padding[2];
    }
  }
  if (width <= 0.0f || height <= 0.0f) {
    width = grid_width;
    height = grid_height;
  }
  if (width <= 0.0f || height <= 0.0f) {
    width = 1.0f;
    height = 1.0f;
  }
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  if (canvas == nullptr) {
    return;
  }
  FillRect(canvas, wy_rect{0.0f, 0.0f, width, height}, background);
  blink_cells_present = false;
  if (cols <= 0 || rows <= 0 || cell_width <= 0.0f || cell_height <= 0.0f) {
    wy_canvas_end(canvas);
    return;
  }

  VTermPos cursor_pos = {};
  if (vstate != nullptr) {
    vterm_state_get_cursorpos(vstate, &cursor_pos);
  }
  const bool show_cursor = cursor_visible && cursor_blink_visible && scroll_offset == 0 &&
                           cursor_pos.row >= 0 && cursor_pos.row < rows && cursor_pos.col >= 0 &&
                           cursor_pos.col < cols;
  const int viewport_top = ViewportTopBufferRow();
  const int total_buffer_rows = BufferRows();
  const float scrollbar_width = 6.0f;

  for (int screen_row = 0; screen_row < rows; ++screen_row) {
    const int buffer_row = alt_screen ? screen_row : viewport_top + screen_row;
    if (buffer_row < 0 || buffer_row >= total_buffer_rows) {
      continue;
    }
    ReadBufferRow(buffer_row, &row_cells, &row_links);
    if (static_cast<int>(row_cells.size()) < cols) {
      row_cells.resize(static_cast<size_t>(cols));
      for (size_t index = 0; index < row_cells.size(); ++index) {
        row_cells[index].width = 1;
      }
    } else if (static_cast<int>(row_cells.size()) > cols) {
      row_cells.resize(static_cast<size_t>(cols));
    }
    const float row_y = static_cast<float>(screen_row) * cell_height;

    /* Backgrounds, selection/search highlights and the block cursor. */
    for (int col = 0; col < cols; ++col) {
      const TermCell& cell = row_cells[static_cast<size_t>(col)];
      if (cell.width == 0) {
        continue;
      }
      const int span = std::clamp(static_cast<int>(cell.width), 1, cols - col);
      const float x = static_cast<float>(col) * cell_width;
      const float cell_pixel_width = static_cast<float>(span) * cell_width;
      const bool selected = CellSelected(buffer_row, col);
      const bool match = CellSearchMatch(buffer_row, col);
      const bool cursor_cell = show_cursor && cursor_pos.row == screen_row && cursor_pos.col == col;
      if (cell.attrs.blink != 0) {
        blink_cells_present = true;
      }
      wy_color fg = ResolveColor(cell.fg, true, cell.attrs.bold != 0);
      wy_color bg = ResolveColor(cell.bg, false, cell.attrs.bold != 0);
      if (cell.attrs.reverse != 0) {
        std::swap(fg, bg);
      }
      if (bg.r != background.r || bg.g != background.g || bg.b != background.b ||
          bg.a != background.a) {
        FillRect(canvas, wy_rect{x, row_y, cell_pixel_width, cell_height}, bg);
      }
      if (match) {
        FillRect(canvas, wy_rect{x, row_y, cell_pixel_width, cell_height}, search_color);
      }
      if (selected) {
        FillRect(canvas, wy_rect{x, row_y, cell_pixel_width, cell_height}, selection_color);
      }
      const uint32_t link_id =
          col < static_cast<int>(row_links.size()) ? row_links[static_cast<size_t>(col)] : 0u;
      if (hovered_link_id != 0 && link_id == hovered_link_id) {
        FillRect(canvas, wy_rect{x, row_y, cell_pixel_width, cell_height}, link_hover_background);
      }
      if (cursor_cell && cursor_style == 0) {
        FillRect(canvas, wy_rect{x, row_y, cell_pixel_width, cell_height}, cursor_color);
      }
    }

    /* Foreground text and decorations. */
    for (int col = 0; col < cols; ++col) {
      const TermCell& cell = row_cells[static_cast<size_t>(col)];
      if (cell.width == 0) {
        continue;
      }
      const int span = std::clamp(static_cast<int>(cell.width), 1, cols - col);
      const float x = static_cast<float>(col) * cell_width;
      const float cell_pixel_width = static_cast<float>(span) * cell_width;
      const bool cursor_cell = show_cursor && cursor_pos.row == screen_row && cursor_pos.col == col;
      wy_color fg = ResolveColor(cell.fg, true, cell.attrs.bold != 0);
      wy_color bg = ResolveColor(cell.bg, false, cell.attrs.bold != 0);
      if (cell.attrs.reverse != 0) {
        std::swap(fg, bg);
      }
      if (cell.attrs.conceal != 0) {
        fg = bg;
      }
      if (cursor_cell && cursor_style == 0) {
        fg = cursor_text_color;
      }
      const bool blink_visible = cell.attrs.blink == 0 || cursor_blink_visible;
      const bool has_text = cell.chars[0] != 0 && cell.chars[0] != 0xFFFFFFFFu;
      if (has_text && blink_visible && cell.attrs.conceal == 0) {
        DrawCellText(canvas, cell, x, row_y + baseline, cell_pixel_width, fg, cell.attrs.bold != 0,
                     cell.attrs.italic != 0, cell.attrs.underline, cell.attrs.baseline,
                     cell.attrs.small != 0);
      }
      const float line_thickness = std::max(1.0f, font_size * 0.07f);
      if (cell.attrs.underline != 0 && blink_visible) {
        const int lines = cell.attrs.underline == 2 ? 2 : 1;
        for (int line = 0; line < lines; ++line) {
          const float y = row_y + cell_height - line_thickness - static_cast<float>(line) * 2.0f;
          FillRect(canvas, wy_rect{x, y, cell_pixel_width, line_thickness}, fg);
        }
      }
      if (cell.attrs.strike != 0 && blink_visible) {
        const float y = row_y + baseline - font_size * 0.3f;
        FillRect(canvas, wy_rect{x, y, cell_pixel_width, line_thickness}, fg);
      }
      const uint32_t link_id =
          col < static_cast<int>(row_links.size()) ? row_links[static_cast<size_t>(col)] : 0u;
      if (link_id != 0) {
        const bool hovered = hovered_link_id != 0 && link_id == hovered_link_id;
        const wy_color link_color_value = hovered ? link_hover_color : link_color;
        const float y = row_y + cell_height - std::max(1.0f, line_thickness);
        FillRect(canvas, wy_rect{x, y, cell_pixel_width, std::max(1.0f, line_thickness)},
                 link_color_value);
      }
      if (cursor_cell && cursor_style == 1) {
        FillRect(canvas,
                 wy_rect{x, row_y + cell_height - std::max(2.0f, cell_height * 0.12f),
                         cell_pixel_width, std::max(2.0f, cell_height * 0.12f)},
                 cursor_color);
      } else if (cursor_cell && cursor_style == 2) {
        FillRect(canvas, wy_rect{x, row_y, std::max(2.0f, cell_width * 0.12f), cell_height},
                 cursor_color);
      }
    }
  }

  if (!composition.empty() && show_cursor) {
    const float x = static_cast<float>(cursor_pos.col) * cell_width;
    const float baseline_y = static_cast<float>(cursor_pos.row) * cell_height + baseline;
    wy_text_style style = {};
    wy_text_style_init(&style);
    style.font = font_handle;
    style.size = font_size;
    style.line_height = cell_height;
    style.color = foreground;
    style.align = 0;
    style.wrap = 0;
    style.letter_spacing = 0.0f;
    wy_canvas_draw_text(canvas, composition.data(), static_cast<uint32_t>(composition.size()),
                        wy_point{x, baseline_y}, &style);
    const float underline_y = static_cast<float>(cursor_pos.row) * cell_height + cell_height - 1.0f;
    FillRect(canvas,
             wy_rect{x, underline_y, cell_width * static_cast<float>(composition.size()), 1.0f},
             foreground);
  }

  if (show_scrollbar && !alt_screen && rows > 0 && static_cast<int>(scrollback.size()) > 0 &&
      width > scrollbar_width * 2.0f) {
    const int total_rows = BufferRows();
    const float track_height = std::max(cell_height, height);
    const float thumb_height =
        std::clamp(track_height * static_cast<float>(rows) / static_cast<float>(total_rows), 8.0f,
                   track_height);
    const float max_offset = static_cast<float>(std::max(1, MaxScrollOffset()));
    const float top_fraction = static_cast<float>(MaxScrollOffset() - scroll_offset) / max_offset;
    const float thumb_top = (track_height - thumb_height) * std::clamp(top_fraction, 0.0f, 1.0f);
    wy_canvas_begin_path(canvas);
    wy_canvas_rect(canvas,
                   wy_rect{width - scrollbar_width, thumb_top, scrollbar_width, thumb_height},
                   scrollbar_width * 0.5f, scrollbar_width * 0.5f);
    wy_canvas_fill(canvas, scrollbar_thumb_color, WY_FILL_NONZERO);
  }

  wy_canvas_end(canvas);
  MarkPaintDirty(ctx, canvas_node);
  MarkPaintDirty(ctx, host);
}

void TermState::UpdateA11y() {
  if (ctx == nullptr || host == 0) {
    return;
  }
  Node* node = FindNode(ctx, host);
  if (node == nullptr) {
    return;
  }
  if (node->A11yName().empty()) {
    node->MutableA11yName() = "Terminal";
  }
  VTermPos cursor_pos = {};
  if (vstate != nullptr) {
    vterm_state_get_cursorpos(vstate, &cursor_pos);
  }
  std::string description = "Terminal ";
  description += std::to_string(cols);
  description += "x";
  description += std::to_string(rows);
  description += ", cursor ";
  description += std::to_string(cursor_pos.row + 1);
  description += ",";
  description += std::to_string(cursor_pos.col + 1);
  description += ", scroll offset ";
  description += std::to_string(scroll_offset);
  if (selection_active) {
    description += ", selection active";
  }
  if (alt_screen) {
    description += ", alternate screen";
  }
  std::string summary;
  const int viewport_top = ViewportTopBufferRow();
  for (int row = 0; row < rows && summary.size() < 512; ++row) {
    const int buffer_row = alt_screen ? row : viewport_top + row;
    if (buffer_row < 0 || buffer_row >= BufferRows()) {
      break;
    }
    const std::string text = RowText(buffer_row, true);
    if (text.empty()) {
      continue;
    }
    if (!summary.empty()) {
      summary += " | ";
    }
    const size_t room = 512 - summary.size();
    summary.append(text.substr(0, std::min(room, text.size())));
  }
  if (!summary.empty()) {
    description += ", text: ";
    description += summary;
  }
  if (node->A11yDescription() != description) {
    node->MutableA11yDescription() = description;
    A11yNotifyStructure(ctx, host);
  }
}

void TermState::UpdateImeMetrics(ComponentData& data) {
  if (ctx == nullptr || host == 0) {
    return;
  }
  const Node* canvas = canvas_node != 0 ? FindNode(ctx, canvas_node) : nullptr;
  const Node* host_node = FindNode(ctx, host);
  float origin_x = 0.0f;
  float origin_y = 0.0f;
  if (canvas != nullptr) {
    origin_x = canvas->layout.x;
    origin_y = canvas->layout.y;
  } else if (host_node != nullptr) {
    origin_x = host_node->layout.x + host_node->style.border_width[3] + host_node->style.padding[3];
    origin_y = host_node->layout.y + host_node->style.border_width[0] + host_node->style.padding[0];
  }
  VTermPos cursor_pos = {};
  if (vstate != nullptr) {
    vterm_state_get_cursorpos(vstate, &cursor_pos);
  }
  const float x = origin_x + static_cast<float>(cursor_pos.col) * cell_width;
  const float y = origin_y + static_cast<float>(cursor_pos.row) * cell_height;
  wy_rect local{x, y, cell_width, cell_height};
  if (canvas != nullptr) {
    const Affine2D transform = AccumulatedSceneTransform(ctx, *canvas);
    local = TransformSceneRect(transform, local);
  }
  data.caret_rect = local;
  data.ime_area = local;
  data.ime_font_size = font_size;
  data.composition_text = composition;
  data.ime_active = !composition.empty();
}

void TermState::PublishImeMetrics(ComponentData& data) {
  if (ctx == nullptr || host == 0) {
    return;
  }
  PublishComponentImeMetrics(ctx, host, data);
}

void TermState::ClearComposition() {
  if (composition.empty()) {
    return;
  }
  composition.clear();
  dirty = true;
}

}  // namespace term
}  // namespace wenyi
