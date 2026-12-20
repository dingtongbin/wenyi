// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/component_extension.h"
#include "core/component_runtime.h"
#include "core/internal.h"
#include "vterm.h"
#include "wenyi/wenyi_components.h"

namespace wenyi {
namespace term {

inline constexpr int kDefaultCols = 80;
inline constexpr int kDefaultRows = 24;
inline constexpr int kMinCols = 1;
inline constexpr int kMaxCols = 1024;
inline constexpr int kMinRows = 1;
inline constexpr int kMaxRows = 1024;
inline constexpr int kMaxScrollbackLimit = 1000000;
inline constexpr int kDefaultScrollbackLimit = 1000;
inline constexpr size_t kMaxInputWriteBytes = 16u * 1024u * 1024u;
inline constexpr size_t kMaxStringBytes = 1024u * 1024u;
inline constexpr size_t kMaxTitleBytes = 4096u;
inline constexpr size_t kMaxOsc8Bytes = 4096u;
inline constexpr size_t kMaxOscGenericBytes = 4096u;
inline constexpr size_t kMaxPendingOutputBytes = 256u * 1024u;
inline constexpr size_t kMaxClipboardBytes = 1024u * 1024u;
inline constexpr int kMaxCsiSeparators = 15;
inline constexpr int kMaxCsiDigits = 9;
inline constexpr int kMaxSearchMatches = 4096;
inline constexpr int kMaxLinks = 1024;
inline constexpr double kBlinkPeriodSeconds = 0.53;
inline constexpr double kMultiClickSeconds = 0.45;

struct TermCell {
  uint32_t chars[VTERM_MAX_CHARS_PER_CELL] = {};
  VTermScreenCellAttrs attrs = {};
  VTermColor fg = {};
  VTermColor bg = {};
  uint8_t width = 1; /* 0 continuation, 1 narrow, 2 wide */
};

struct StoredRow {
  std::vector<TermCell> cells;
  std::vector<uint32_t> links; /* empty when the row has no links */
  bool continuation = false;
};

struct SearchMatch {
  int start_row = 0;
  int start_col = 0;
  int end_row = 0;
  int end_col = 0;
  int length = 0;
};

struct LinkSpan {
  int start_row = 0;
  int start_col = 0;
  int end_row = 0;
  int end_col = 0;
  std::string uri;
};

enum class FilterState {
  kGround,
  kEscape,
  kCsi,
  kCsiDrop,
  kString,
  kStringEscape,
  kStringDrop,
  kStringDropEscape,
};

struct TermState {
  wy_context* ctx = nullptr;
  wy_node host = 0;
  wy_node canvas_node = 0;

  VTerm* vt = nullptr;
  VTermScreen* screen = nullptr;
  VTermState* vstate = nullptr;

  int cols = kDefaultCols;
  int rows = kDefaultRows;
  int scrollback_limit = kDefaultScrollbackLimit;
  int scroll_offset = 0;
  bool auto_fit = true;
  bool reflow_enabled = true;

  wy_font font_handle = 0;
  float font_size = 15.0f;
  float cell_width_override = 0.0f;
  float cell_height_override = 0.0f;
  float cell_width = 9.0f;
  float cell_height = 18.0f;
  float baseline = 14.0f;

  wy_color background = wy_color{12, 12, 12, 255};
  wy_color foreground = wy_color{204, 204, 204, 255};
  wy_color cursor_color = wy_color{245, 245, 245, 255};
  wy_color cursor_text_color = wy_color{10, 10, 10, 255};
  wy_color selection_color = wy_color{58, 110, 180, 190};
  wy_color search_color = wy_color{220, 180, 40, 190};
  wy_color link_color = wy_color{90, 160, 255, 255};
  wy_color link_hover_color = wy_color{170, 215, 255, 255};
  wy_color link_hover_background = wy_color{58, 110, 180, 80};
  wy_color scrollbar_thumb_color = wy_color{148, 163, 184, 180};
  std::array<wy_color, 256> palette = {};

  std::vector<StoredRow> scrollback;
  std::vector<uint32_t> screen_links; /* rows * cols link ids, 0 = none */
  std::vector<std::string> link_pool; /* 1-based ids stored at index id-1 */

  bool cursor_visible = true;
  bool cursor_blink = true;
  bool cursor_blink_visible = true;
  double blink_elapsed = 0.0;
  int cursor_style = 0; /* 0 block, 1 underline, 2 bar */
  int mouse_mode = 0;   /* 0 none, 1 click, 2 drag, 3 move */
  bool focus_reporting = false;
  bool bracketed_paste = false;
  bool application_cursor = false;
  bool application_keypad = false;
  bool auto_wrap = true;
  bool reverse_video = false;
  bool origin_mode = false;
  bool alt_screen = false;
  bool focused = false;
  uint32_t bell_count = 0;

  bool osc52_clipboard = true;
  bool show_scrollbar = true;

  bool selection_active = false;
  bool selection_block = false;
  int sel_start_row = 0;
  int sel_start_col = 0;
  int sel_end_row = 0;
  int sel_end_col = 0;
  bool dragging = false;
  int drag_anchor_row = 0;
  int drag_anchor_col = 0;
  int last_click_count = 0;
  double last_click_time = 0.0;
  int last_click_row = -1;
  int last_click_col = -1;
  int mouse_button = 0;
  int pointer_x = 0;
  int pointer_y = 0;
  std::string hovered_link;
  uint32_t hovered_link_id = 0;

  std::string composition;
  std::string search_query;
  int search_flags = 0;
  std::string search_error;
  std::vector<SearchMatch> search_matches;
  int active_search_match = -1;
  bool blink_cells_present = false;

  std::string title;
  std::string icon_name;
  std::string pending_title;
  std::string pending_icon;
  bool title_fragment_active = false;
  bool icon_fragment_active = false;

  std::string osc8_buffer;
  std::string osc_generic_buffer;
  int osc_generic_command = 0;
  uint32_t active_link_id = 0;
  int push_row_index = 0;
  int pending_scroll_pushes = 0;
  int pending_scroll_trims = 0;

  std::vector<char> selection_decode_buffer;
  std::string osc52_text;
  uint32_t osc52_mask = 0;
  bool osc52_fragment_active = false;

  std::string pending_output;
  std::string output_queue;
  std::string taken_output;
  std::string pending_title_event;
  bool pending_title_event_valid = false;
  std::string pending_clipboard_text;
  uint32_t pending_clipboard_mask = 0;
  bool pending_clipboard_event = false;
  bool pending_bell_event = false;
  bool pending_resize_event = false;
  int pending_resize_cols = 0;
  int pending_resize_rows = 0;

  bool dirty = true;
  bool flushing = false;
  bool flush_again = false;
  bool has_error = false;
  wy_status error_status = WY_OK;
  std::string error_message;

  /* Bounded input sanitization/filtering state persisted across writes. */
  std::string pending_utf8;
  FilterState filter_state = FilterState::kGround;
  int csi_args = 0;
  int csi_digits = 0;
  std::string csi_buffer;
  size_t string_bytes = 0;

  /* Cached row cells for rendering/queries to avoid repeated allocation. */
  std::vector<TermCell> row_cells;
  std::vector<uint32_t> row_links;

  TermState();
  ~TermState();

  TermState(const TermState&) = delete;
  TermState& operator=(const TermState&) = delete;

  void ResetPalette();
  void MeasureCell();
  void FitToLayout();
  void ResizeGrid(int new_cols, int new_rows, bool emit_event);
  void ReflowScrollback(int new_cols);
  void TrimScrollback();
  void ClearLinks();
  uint32_t LinkId(std::string_view uri);
  const std::string* LinkUri(uint32_t id) const;
  void ApplyPrivateModes(std::string_view params, bool set);

  wy_status FeedBytes(const char* bytes, size_t len);
  wy_status FlushPending();
  void RequestDirty() { dirty = true; }
  void EmitOutput(const char* bytes, size_t len);
  void EmitEvent(uint32_t event_id, const wy_value* payload, const std::string* text,
                 int32_t index = 0, uint64_t modifiers = 0);
  void RenderCanvas();
  void UpdateA11y();
  void UpdateImeMetrics(ComponentData& data);
  void PublishImeMetrics(ComponentData& data);

  /* Cell/buffer access. */
  int BufferRows() const;
  int MaxScrollOffset() const;
  int ViewportTopBufferRow() const;
  bool BufferRowIsContinuation(int buffer_row) const;
  void ReadBufferRow(int buffer_row, std::vector<TermCell>* cells,
                     std::vector<uint32_t>* links) const;
  bool CellText(const TermCell& cell, std::string* out) const;
  std::string RowText(int buffer_row, bool trim_trailing) const;
  bool CellAt(int buffer_row, int col, TermCell* out, uint32_t* out_link) const;
  int ScreenRowForBufferRow(int buffer_row) const;
  int BufferRowForScreenRow(int screen_row) const;
  bool LinkAtCell(int buffer_row, int col, std::string* out_uri) const;
  std::vector<LinkSpan> CollectLinks() const;

  /* Selection/copy/search. */
  void OrderedSelection(int* start_row, int* start_col, int* end_row, int* end_col) const;
  bool CellSelected(int buffer_row, int col) const;
  bool CellSearchMatch(int buffer_row, int col) const;
  std::string SelectedText() const;
  void ClearSelection(bool emit_event);
  void SetSelection(int start_row, int start_col, int end_row, int end_col, bool emit_event);
  void SelectWordAt(int buffer_row, int col);
  void SelectLineAt(int buffer_row);
  void ScrollToMatch(int index);
  void RecomputeSearch();
  void ClearSearch(bool emit_event);

  /* Output/input helpers. */
  void SendKey(int32_t key, uint32_t modifiers);
  void SendText(std::string_view text);
  void PasteText(std::string_view text);
  bool CopySelectionToClipboard();
  bool PasteClipboard();
  void SendMouse(int row, int col, int button, bool pressed, uint32_t modifiers);
  void SendMouseMove(int row, int col, uint32_t modifiers);
  void SendWheel(int row, int col, bool up, bool horizontal, uint32_t modifiers);
  void ClearComposition();

  void SetClipboardText(std::string_view text);
  bool ReadClipboardText(std::string* text);

  /* libvterm callbacks. */
  static int DamageThunk(VTermRect rect, void* user);
  static int MoveCursorThunk(VTermPos pos, VTermPos oldpos, int visible, void* user);
  static int SetTermPropThunk(VTermProp prop, VTermValue* value, void* user);
  static int BellThunk(void* user);
  static int ResizeThunk(int rows, int cols, void* user);
  static int PushLineThunk(int cols, const VTermScreenCell* cells, bool continuation, void* user);
  static int PopLineThunk(int cols, VTermScreenCell* cells, void* user);
  static int SbClearThunk(void* user);
  static void OutputThunk(const char* data, size_t size, void* user);
  static int OscFallbackThunk(int command, VTermStringFragment frag, void* user);
  static int SelectionSetThunk(VTermSelectionMask mask, VTermStringFragment frag, void* user);
  static int SelectionQueryThunk(VTermSelectionMask mask, void* user);

  int OnDamage(VTermRect rect);
  int OnMoveCursor(VTermPos pos, VTermPos oldpos, int visible);
  int OnSetTermProp(VTermProp prop, VTermValue* value);
  int OnBell();
  int OnResize(int new_rows, int new_cols);
  int OnPushLine(int cols, const VTermScreenCell* cells, bool continuation);
  int OnPopLine(int cols, VTermScreenCell* cells);
  int OnSbClear();
  void OnOutput(const char* data, size_t size);
  int OnOscFallback(int command, VTermStringFragment frag);
  int OnSelectionSet(VTermSelectionMask mask, VTermStringFragment frag);
  int OnSelectionQuery(VTermSelectionMask mask);

  /* Rendering helpers. */
  wy_color ResolveColor(const VTermColor& color, bool is_foreground, bool bold) const;
  void DrawCellText(wy_canvas* canvas, const TermCell& cell, float x, float baseline_y, float width,
                    wy_color color, bool bold, bool italic, int underline, int baseline_shift,
                    bool small);
};

/* Bounded UTF-8 sanitizer and VT input filter. */
void SanitizeUtf8(const std::string& input, std::string* pending, std::string* output);

/* Cell conversion helpers shared by state/render/query code. */
TermCell NormalizeCell(const VTermScreenCell& cell);
void ScreenCellFromTermCell(const TermCell& cell, VTermScreenCell* out);
wy_color DefaultTermColor(int index);

}  // namespace term
}  // namespace wenyi
