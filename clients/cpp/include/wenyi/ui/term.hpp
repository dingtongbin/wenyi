// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Terminal wrapper over native Term (type 27). The core component owns the
// libvterm parser, screen buffer, selection, search, input encoding and
// accessibility metadata; this wrapper only maps the public component API.

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "wenyi/client/client.hpp"
#include "wenyi/ui/element.hpp"
#include "wenyi/wenyi_components.h"

namespace wenyi::ui {

class Term : public Element {
 public:
  explicit Term(Element& parent, const client::Style& style = {})
      : Element(parent.ui(), parent.handle(), WY_TYPE_TERM, style) {
    a11y(client::A11yRole::kTextInput, "Terminal");
  }

  Term& write(std::string_view bytes) {
    if (valid()) {
      report_status(wy_component_term_write(context().native_handle(), handle(),
                                            bytes.empty() ? "" : bytes.data(),
                                            static_cast<uint32_t>(bytes.size())),
                    "term.write");
    }
    return *this;
  }

  Term& send_text(std::string_view text) {
    if (valid()) {
      report_status(wy_component_term_send_text(context().native_handle(), handle(),
                                                text.empty() ? "" : text.data(),
                                                static_cast<uint32_t>(text.size())),
                    "term.send_text");
    }
    return *this;
  }

  Term& paste(std::string_view text) {
    if (valid()) {
      report_status(wy_component_term_paste(context().native_handle(), handle(),
                                            text.empty() ? "" : text.data(),
                                            static_cast<uint32_t>(text.size())),
                    "term.paste");
    }
    return *this;
  }

  Term& resize(int64_t cols, int64_t rows) {
    if (valid()) {
      report_status(wy_component_term_resize(context().native_handle(), handle(), cols, rows),
                    "term.resize");
    }
    return *this;
  }

  Term& cell_size(double width, double height) {
    if (valid()) {
      report_status(
          wy_component_term_set_cell_size(context().native_handle(), handle(), width, height),
          "term.cell_size");
    }
    return *this;
  }

  Term& scroll_to(int64_t offset) {
    if (valid()) {
      report_status(wy_component_term_scroll_to(context().native_handle(), handle(), offset),
                    "term.scroll_to");
    }
    return *this;
  }

  Term& scroll_lines(int64_t delta) {
    if (valid()) {
      report_status(wy_component_term_scroll_lines(context().native_handle(), handle(), delta),
                    "term.scroll_lines");
    }
    return *this;
  }

  Term& set_selection(int64_t start_row, int64_t start_col, int64_t end_row, int64_t end_col) {
    if (valid()) {
      report_status(wy_component_term_set_selection(context().native_handle(), handle(), start_row,
                                                    start_col, end_row, end_col),
                    "term.set_selection");
    }
    return *this;
  }

  Term& clear_selection() {
    if (valid()) {
      ui().report(component().as_void(component().invoke(WY_ACTION_CLEAR_SELECTION)),
                  "term.clear_selection");
    }
    return *this;
  }

  Term& clear_scrollback() {
    if (valid()) {
      ui().report(component().as_void(component().invoke(WY_ACTION_TERM_CLEAR_SCROLLBACK)),
                  "term.clear_scrollback");
    }
    return *this;
  }

  Term& reset() {
    if (valid()) {
      ui().report(component().as_void(component().invoke(WY_ACTION_TERM_RESET)), "term.reset");
    }
    return *this;
  }

  Term& set_palette_color(int64_t index, client::Color color) {
    if (valid()) {
      report_status(wy_component_term_set_palette_color(context().native_handle(), handle(), index,
                                                        color.to_wy()),
                    "term.set_palette_color");
    }
    return *this;
  }

  Term& search(std::string_view query, int64_t flags = 0, int64_t* out_count = nullptr) {
    if (valid()) {
      const wy_status status = wy_component_term_search(
          context().native_handle(), handle(), query.empty() ? "" : query.data(),
          static_cast<uint32_t>(query.size()), flags, out_count);
      report_status(status, "term.search");
    }
    return *this;
  }

  client::Result<std::string> title() const {
    return const_cast<Term*>(this)->component().get_str(WY_PROP_TERM_TITLE);
  }

  client::Result<std::string> selected_text() const {
    std::string text;
    const client::Result<void> queried = const_cast<Term*>(this)->component().query(
        WY_QUERY_TERM_SELECTED_TEXT, nullptr, 0,
        [](void* user, const wy_query_item* item) -> wy_status {
          auto* output = static_cast<std::string*>(user);
          if (item != nullptr && item->text.data != nullptr && item->text.len != 0) {
            output->assign(item->text.data, item->text.len);
          }
          return WY_QUERY_STOP;
        },
        &text);
    if (!queried.ok()) {
      return client::Result<std::string>(queried.status(), queried.error());
    }
    return client::Result<std::string>(std::move(text));
  }

  client::Result<std::string> row_text(int64_t row) const {
    std::string text;
    const wy_value argument = wy_value_i64(row);
    const client::Result<void> queried = const_cast<Term*>(this)->component().query(
        WY_QUERY_TERM_ROW_TEXT, &argument, 1,
        [](void* user, const wy_query_item* item) -> wy_status {
          auto* output = static_cast<std::string*>(user);
          if (item != nullptr && item->text.data != nullptr && item->text.len != 0) {
            output->assign(item->text.data, item->text.len);
          }
          return WY_QUERY_STOP;
        },
        &text);
    if (!queried.ok()) {
      return client::Result<std::string>(queried.status(), queried.error());
    }
    return client::Result<std::string>(std::move(text));
  }

  int64_t columns() const {
    return const_cast<Term*>(this)->component().get_i64(WY_PROP_TERM_COLS).value_or(0);
  }

  int64_t rows() const {
    return const_cast<Term*>(this)->component().get_i64(WY_PROP_TERM_ROWS).value_or(0);
  }

  int64_t cursor_row() const {
    return const_cast<Term*>(this)->component().get_i64(WY_PROP_TERM_CURSOR_ROW).value_or(0);
  }

  int64_t cursor_column() const {
    return const_cast<Term*>(this)->component().get_i64(WY_PROP_TERM_CURSOR_COL).value_or(0);
  }

  int64_t scroll_offset() const {
    return const_cast<Term*>(this)->component().get_i64(WY_PROP_TERM_SCROLL_OFFSET).value_or(0);
  }

  int64_t scrollback_rows() const {
    return const_cast<Term*>(this)->component().get_i64(WY_PROP_TERM_SCROLLBACK_ROWS).value_or(0);
  }

  bool alternate_screen() const {
    return const_cast<Term*>(this)
        ->component()
        .get_bool(WY_PROP_TERM_ALTERNATE_SCREEN)
        .value_or(false);
  }

 private:
  void report_status(wy_status status, const char* operation) {
    if (status != WY_OK) {
      ui().report(client::Status(status), operation);
    }
  }
};

}  // namespace wenyi::ui
