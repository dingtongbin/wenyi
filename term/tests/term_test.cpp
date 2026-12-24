// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Built-in Term component (type 27) functional, protocol, input, IME,
// accessibility and clipboard tests through the public C ABI only.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_platform.h"

namespace {

struct FakeClipboardState {
  std::string text;
  int reads = 0;
  int writes = 0;
};

FakeClipboardState g_clipboard;

void* WY_CALL FakeCreate(const wy_platform_config* config) {
  (void)config;
  static int token = 0;
  return &token;
}

void WY_CALL FakeDestroy(void* handle) { (void)handle; }

int WY_CALL FakeClipboardRead(void* handle, const char** out_utf8, uint32_t* out_len) {
  (void)handle;
  if (out_utf8 == nullptr || out_len == nullptr) {
    return 0;
  }
  ++g_clipboard.reads;
  *out_utf8 = g_clipboard.text.c_str();
  *out_len = static_cast<uint32_t>(g_clipboard.text.size());
  return 1;
}

int WY_CALL FakeClipboardWrite(void* handle, const char* utf8, uint32_t len) {
  (void)handle;
  if (utf8 == nullptr && len != 0) {
    return 0;
  }
  ++g_clipboard.writes;
  g_clipboard.text.assign(utf8 != nullptr ? utf8 : "", len);
  return 1;
}

bool RegisterFakeClipboardAdapter() {
  wy_platform_adapter adapter = {};
  adapter.struct_size = sizeof(adapter);
  adapter.abi_version = WY_VERSION_PACKED;
  adapter.id = "term-fake-clipboard";
  adapter.capabilities = WY_PLATFORM_CAPABILITY_CLIPBOARD;
  adapter.create = &FakeCreate;
  adapter.destroy = &FakeDestroy;
  adapter.clipboard_read_text = &FakeClipboardRead;
  adapter.clipboard_write_text = &FakeClipboardWrite;
  return wy_register_platform_adapter(&adapter) == WY_OK;
}

wy_context* MakeContext(const char* platform_id = nullptr, int width = 640, int height = 400) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = width;
  config.height = height;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  if (platform_id != nullptr) {
    config.platform_id = platform_id;
  }
  return wy_context_create(&config);
}

void Commit(wy_context* ctx) { (void)wy_context_commit(ctx, WY_COMMIT_FORCE); }

wy_component CreateTerm(wy_context* ctx, wy_component parent, int cols, int rows,
                        float cell_width = 8.0f, float cell_height = 16.0f) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = static_cast<float>(cols) * cell_width;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = static_cast<float>(rows) * cell_height;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_TERM;
  desc.parent = parent;
  desc.style = &style;
  wy_component term = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &term), WY_OK);
  WY_TEST_CHECK(term != 0);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, term, WY_PROP_TERM_CELL_WIDTH, cell_width), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, term, WY_PROP_TERM_CELL_HEIGHT, cell_height), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, term, WY_PROP_TERM_FONT_SIZE, 14.0), WY_OK);
  Commit(ctx);
  return term;
}

struct TermEvents {
  std::string output;
  std::vector<std::string> titles;
  std::vector<std::string> clipboards;
  std::vector<std::string> links;
  int bells = 0;
  int resizes = 0;
  int selections = 0;
  int scrolls = 0;
  int data_changes = 0;
  int search_changes = 0;
  uint64_t last_resize_packed = 0;
  int64_t last_search_index = -1;
};

int32_t WY_CALL CaptureTermEvent(void* user, const wy_component_event* event) {
  auto* events = static_cast<TermEvents*>(user);
  if (events == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  switch (event->event_id) {
    case WY_COMPONENT_EVENT_TERM_OUTPUT:
      if (event->text.data != nullptr && event->text.len != 0) {
        events->output.append(event->text.data, event->text.len);
      }
      break;
    case WY_COMPONENT_EVENT_TERM_TITLE_CHANGED:
      if (event->text.data != nullptr) {
        events->titles.emplace_back(event->text.data, event->text.len);
      }
      break;
    case WY_COMPONENT_EVENT_TERM_BELL:
      ++events->bells;
      break;
    case WY_COMPONENT_EVENT_TERM_CLIPBOARD:
      if (event->text.data != nullptr) {
        events->clipboards.emplace_back(event->text.data, event->text.len);
      }
      break;
    case WY_COMPONENT_EVENT_TERM_RESIZE:
      ++events->resizes;
      events->last_resize_packed = (static_cast<uint64_t>(event->payload.rect.w) << 32u) |
                                   static_cast<uint64_t>(event->payload.rect.h);
      break;
    case WY_COMPONENT_EVENT_TERM_LINK_ACTIVATED:
      if (event->text.data != nullptr) {
        events->links.emplace_back(event->text.data, event->text.len);
      }
      break;
    case WY_COMPONENT_EVENT_TERM_SEARCH_CHANGED:
      ++events->search_changes;
      events->last_search_index = event->payload.i64;
      break;
    case WY_EVENT_SELECTION_CHANGED:
      ++events->selections;
      break;
    case WY_EVENT_SCROLLED:
      ++events->scrolls;
      break;
    case WY_EVENT_DATA_CHANGED:
      ++events->data_changes;
      break;
    default:
      break;
  }
  return WY_EVENT_CONTINUE;
}

wy_subscription SubscribeTerm(wy_context* ctx, wy_component term, TermEvents* events) {
  wy_subscription subscription = 0;
  const uint64_t mask =
      WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_TERM) | WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_SELECTION) |
      WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_SCROLL) | WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_DATA) |
      WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_FOCUS);
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, term, mask, 0, &CaptureTermEvent, events, &subscription), WY_OK);
  return subscription;
}

std::string QueryText(wy_context* ctx, wy_component term, uint32_t query) {
  std::string result;
  auto callback = [](void* user, const wy_query_item* item) -> int32_t {
    auto* out = static_cast<std::string*>(user);
    if (item->text.data != nullptr && item->text.len != 0) {
      out->assign(item->text.data, item->text.len);
    }
    return 0;
  };
  (void)wy_component_query(ctx, term, query, nullptr, 0, callback, &result);
  return result;
}

std::string QueryRowText(wy_context* ctx, wy_component term, int64_t row) {
  std::string result;
  wy_value arg = wy_value_i64(row);
  auto callback = [](void* user, const wy_query_item* item) -> int32_t {
    auto* out = static_cast<std::string*>(user);
    if (item->text.data != nullptr && item->text.len != 0) {
      out->assign(item->text.data, item->text.len);
    }
    return 0;
  };
  (void)wy_component_query(ctx, term, WY_QUERY_TERM_ROW_TEXT, &arg, 1, callback, &result);
  return result;
}

wy_component_term_metrics QueryMetrics(wy_context* ctx, wy_component term) {
  wy_component_term_metrics metrics = {};
  auto callback = [](void* user, const wy_query_item* item) -> int32_t {
    if (item->data != nullptr && item->data_size >= sizeof(wy_component_term_metrics)) {
      std::memcpy(user, item->data, sizeof(wy_component_term_metrics));
    }
    return 0;
  };
  (void)wy_component_query(ctx, term, WY_QUERY_TERM_METRICS, nullptr, 0, callback, &metrics);
  return metrics;
}

wy_component_term_cell QueryCell(wy_context* ctx, wy_component term, int64_t row, int64_t col,
                                 std::string* out_text = nullptr) {
  wy_component_term_cell info = {};
  wy_value args[2] = {wy_value_i64(row), wy_value_i64(col)};
  struct CellResult {
    wy_component_term_cell info = {};
    std::string text;
  } result;
  auto callback = [](void* user, const wy_query_item* item) -> int32_t {
    auto* out = static_cast<CellResult*>(user);
    if (item->data != nullptr && item->data_size >= sizeof(wy_component_term_cell)) {
      std::memcpy(&out->info, item->data, sizeof(wy_component_term_cell));
    }
    if (item->text.data != nullptr && item->text.len != 0) {
      out->text.assign(item->text.data, item->text.len);
    }
    return 0;
  };
  (void)wy_component_query(ctx, term, WY_QUERY_TERM_CELL_AT, args, 2, callback, &result);
  info = result.info;
  if (out_text != nullptr) {
    *out_text = result.text;
  }
  return info;
}

wy_component_term_selection QuerySelection(wy_context* ctx, wy_component term) {
  wy_component_term_selection selection = {};
  auto callback = [](void* user, const wy_query_item* item) -> int32_t {
    if (item->data != nullptr && item->data_size >= sizeof(wy_component_term_selection)) {
      std::memcpy(user, item->data, sizeof(wy_component_term_selection));
    }
    return 0;
  };
  (void)wy_component_query(ctx, term, WY_QUERY_TERM_SELECTION, nullptr, 0, callback, &selection);
  return selection;
}

int QuerySearchMatches(wy_context* ctx, wy_component term,
                       std::vector<wy_component_term_search_match>* out) {
  struct Collector {
    std::vector<wy_component_term_search_match>* out = nullptr;
  } collector{out};
  auto callback = [](void* user, const wy_query_item* item) -> int32_t {
    auto* c = static_cast<Collector*>(user);
    if (item->data != nullptr && item->data_size >= sizeof(wy_component_term_search_match)) {
      wy_component_term_search_match match = {};
      std::memcpy(&match, item->data, sizeof(match));
      c->out->push_back(match);
    }
    return 0;
  };
  (void)wy_component_query(ctx, term, WY_QUERY_TERM_SEARCH_MATCHES, nullptr, 0, callback,
                           &collector);
  return static_cast<int>(out->size());
}

int QueryLinks(wy_context* ctx, wy_component term, std::vector<wy_component_term_link>* out,
               std::vector<std::string>* uris) {
  struct Collector {
    std::vector<wy_component_term_link>* out = nullptr;
    std::vector<std::string>* uris = nullptr;
  } collector{out, uris};
  auto callback = [](void* user, const wy_query_item* item) -> int32_t {
    auto* c = static_cast<Collector*>(user);
    if (item->data != nullptr && item->data_size >= sizeof(wy_component_term_link)) {
      wy_component_term_link link = {};
      std::memcpy(&link, item->data, sizeof(link));
      c->out->push_back(link);
      if (item->text.data != nullptr) {
        c->uris->emplace_back(item->text.data, item->text.len);
      }
    }
    return 0;
  };
  (void)wy_component_query(ctx, term, WY_QUERY_TERM_LINKS, nullptr, 0, callback, &collector);
  return static_cast<int>(out->size());
}

int QueryA11yLines(wy_context* ctx, wy_component term, std::vector<std::string>* lines,
                   std::vector<wy_component_term_row>* rows) {
  struct Collector {
    std::vector<std::string>* lines = nullptr;
    std::vector<wy_component_term_row>* rows = nullptr;
  } collector{lines, rows};
  auto callback = [](void* user, const wy_query_item* item) -> int32_t {
    auto* c = static_cast<Collector*>(user);
    if (item->data != nullptr && item->data_size >= sizeof(wy_component_term_row)) {
      wy_component_term_row row = {};
      std::memcpy(&row, item->data, sizeof(row));
      c->rows->push_back(row);
      c->lines->emplace_back(item->text.data != nullptr ? item->text.data : "", item->text.len);
    }
    return 0;
  };
  (void)wy_component_query(ctx, term, WY_QUERY_TERM_ACCESSIBILITY_LINES, nullptr, 0, callback,
                           &collector);
  return static_cast<int>(lines->size());
}

int QueryA11yCells(wy_context* ctx, wy_component term, std::vector<wy_component_term_cell>* cells,
                   std::vector<std::string>* texts) {
  struct Collector {
    std::vector<wy_component_term_cell>* cells = nullptr;
    std::vector<std::string>* texts = nullptr;
  } collector{cells, texts};
  auto callback = [](void* user, const wy_query_item* item) -> int32_t {
    auto* c = static_cast<Collector*>(user);
    if (item->data != nullptr && item->data_size >= sizeof(wy_component_term_cell)) {
      wy_component_term_cell cell = {};
      std::memcpy(&cell, item->data, sizeof(cell));
      c->cells->push_back(cell);
      c->texts->emplace_back(item->text.data != nullptr ? item->text.data : "", item->text.len);
    }
    return 0;
  };
  (void)wy_component_query(ctx, term, WY_QUERY_TERM_ACCESSIBILITY_CELLS, nullptr, 0, callback,
                           &collector);
  return static_cast<int>(cells->size());
}

int64_t GetI64(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
  return value.i64;
}

bool GetBool(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
  return value.u64 != 0;
}

std::string GetString(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
  if (value.kind == WY_VALUE_STR && value.str.data != nullptr) {
    return std::string(value.str.data, value.str.len);
  }
  return std::string();
}

wy_color GetColor(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
  return value.color;
}

void Write(wy_context* ctx, wy_component term, std::string_view bytes) {
  WY_TEST_CHECK_EQ(
      wy_component_term_write(ctx, term, bytes.data(), static_cast<uint32_t>(bytes.size())), WY_OK);
}

void TestRegistryAndCreate() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  uint32_t count = 0;
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_TYPE, 0, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 30u);
  wy_metadata meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_TYPE, 0, WY_TYPE_TERM, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.id, 27u);
  WY_TEST_CHECK(std::string(meta.name.data, meta.name.len) == "Term");
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_IMPLEMENTED) != 0);
  WY_TEST_CHECK_EQ(meta.base_type, 1u);
  meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_TYPE, 0, 26, &meta), WY_OK);
  WY_TEST_CHECK(std::string(meta.name.data, meta.name.len) == "View3D");
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_IMPLEMENTED) != 0);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_RESERVED) == 0);

  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = 31;
  desc.parent = wy_context_root(ctx);
  wy_component reserved = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &reserved), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(reserved, 0u);
  desc.type_id = WY_TYPE_TERM;
  wy_component term = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &term), WY_OK);
  WY_TEST_CHECK(term != 0);
  wy_component_info info = {};
  info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_get_info(ctx, term, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.type_id, WY_TYPE_TERM);
  wy_a11y_info a11y = {};
  a11y.struct_size = sizeof(a11y);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, term, &a11y), WY_OK);
  WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_TEXT_INPUT);
  WY_TEST_CHECK((a11y.flags & WY_A11Y_FOCUSABLE) != 0);
  WY_TEST_CHECK(GetBool(ctx, term, WY_PROP_FOCUSABLE));
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_COLS), 80);
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_ROWS), 24);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, term), WY_OK);
  wy_context_destroy(ctx);
}

void TestParserAttributesAndCells() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_component term = CreateTerm(ctx, wy_context_root(ctx), 20, 4);
  TermEvents events;
  wy_subscription subscription = SubscribeTerm(ctx, term, &events);
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_COLS), 20);
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_ROWS), 4);
  Write(ctx, term, "hello\r\nworld");
  WY_TEST_CHECK(QueryRowText(ctx, term, 0) == "hello");
  WY_TEST_CHECK(QueryRowText(ctx, term, 1) == "world");
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_CURSOR_ROW), 1);
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_CURSOR_COL), 5);
  WY_TEST_CHECK(events.data_changes >= 1);

  Write(ctx, term, "\x1b[2J\x1b[H\x1b[1;31;48;5;236mX\x1b[0m");
  std::string text;
  wy_component_term_cell cell = QueryCell(ctx, term, 0, 0, &text);
  WY_TEST_CHECK(text == "X");
  WY_TEST_CHECK((cell.flags & WY_COMPONENT_TERM_CELL_BOLD) != 0);
  WY_TEST_CHECK_EQ(cell.fg.r, 205);
  WY_TEST_CHECK_EQ(cell.fg.g, 0);
  WY_TEST_CHECK_EQ(cell.fg.b, 0);
  WY_TEST_CHECK_EQ(cell.bg.r, 48);
  WY_TEST_CHECK_EQ(cell.bg.g, 48);
  WY_TEST_CHECK_EQ(cell.bg.b, 48);

  Write(ctx, term, "\x1b[0m\x1b[38;2;1;2;3m\x1b[48;2;4;5;6mT");
  cell = QueryCell(ctx, term, 0, 1, &text);
  WY_TEST_CHECK(text == "T");
  WY_TEST_CHECK_EQ(cell.fg.r, 1);
  WY_TEST_CHECK_EQ(cell.fg.g, 2);
  WY_TEST_CHECK_EQ(cell.fg.b, 3);
  WY_TEST_CHECK_EQ(cell.bg.r, 4);
  WY_TEST_CHECK_EQ(cell.bg.g, 5);
  WY_TEST_CHECK_EQ(cell.bg.b, 6);

  Write(ctx, term, "\x1b[0m\x1b[3;4;7;9mQ\x1b[0m");
  cell = QueryCell(ctx, term, 0, 2, &text);
  WY_TEST_CHECK((cell.flags & WY_COMPONENT_TERM_CELL_ITALIC) != 0);
  WY_TEST_CHECK((cell.flags & WY_COMPONENT_TERM_CELL_REVERSE) != 0);
  WY_TEST_CHECK((cell.flags & WY_COMPONENT_TERM_CELL_STRIKE) != 0);
  WY_TEST_CHECK_EQ(cell.underline, 1);

  Write(ctx, term,
        "\x1b[2J\x1b[H\xe4\xbd\xa0"
        "e\xcc\x81\xf0\x9f\x98\x80");
  cell = QueryCell(ctx, term, 0, 0, &text);
  WY_TEST_CHECK(text == "\xe4\xbd\xa0");
  WY_TEST_CHECK_EQ(cell.width, 2);
  WY_TEST_CHECK((cell.flags & WY_COMPONENT_TERM_CELL_WIDE) != 0);
  wy_component_term_cell continuation = QueryCell(ctx, term, 0, 1, &text);
  WY_TEST_CHECK_EQ(continuation.width, 0);
  WY_TEST_CHECK((continuation.flags & WY_COMPONENT_TERM_CELL_CONTINUATION) != 0);
  cell = QueryCell(ctx, term, 0, 2, &text);
  WY_TEST_CHECK(text == "e\xcc\x81");
  cell = QueryCell(ctx, term, 0, 3, &text);
  WY_TEST_CHECK(text == "\xf0\x9f\x98\x80");
  WY_TEST_CHECK_EQ(cell.width, 2);

  Write(ctx, term, "\x1b[2J\x1b[H\x1b[4;20HZ");
  WY_TEST_CHECK(QueryRowText(ctx, term, 3) == "                   Z");
  Write(ctx, term, "\x1b[1;1H\x1b[2K");
  WY_TEST_CHECK(QueryRowText(ctx, term, 0).empty());
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, subscription), WY_OK);
  wy_context_destroy(ctx);
}

void TestScrollbackAlternateAndReflow() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_component term = CreateTerm(ctx, wy_context_root(ctx), 12, 3);
  TermEvents events;
  wy_subscription subscription = SubscribeTerm(ctx, term, &events);
  Write(ctx, term, "one\r\ntwo\r\nthree\r\nfour");
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_SCROLLBACK_ROWS), 1);
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_BUFFER_ROWS), 4);
  WY_TEST_CHECK(QueryRowText(ctx, term, 0) == "one");
  WY_TEST_CHECK(QueryRowText(ctx, term, 1) == "two");
  WY_TEST_CHECK(QueryRowText(ctx, term, 3) == "four");
  WY_TEST_CHECK_EQ(wy_component_term_scroll_to(ctx, term, 1), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_SCROLL_OFFSET), 1);
  WY_TEST_CHECK(events.scrolls >= 1);
  WY_TEST_CHECK_EQ(wy_component_term_scroll_to(ctx, term, 0), WY_OK);

  Write(ctx, term, "\x1b[?1049h");
  WY_TEST_CHECK(GetBool(ctx, term, WY_PROP_TERM_ALTERNATE_SCREEN));
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_BUFFER_ROWS), 3);
  Write(ctx, term, "\x1b[2J\x1b[HALT");
  WY_TEST_CHECK(QueryRowText(ctx, term, 0) == "ALT");
  Write(ctx, term, "\x1b[?1049l");
  WY_TEST_CHECK(!GetBool(ctx, term, WY_PROP_TERM_ALTERNATE_SCREEN));
  WY_TEST_CHECK(QueryRowText(ctx, term, 3) == "four");

  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, term, WY_PROP_TERM_SCROLLBACK_LIMIT, 2), WY_OK);
  Write(ctx, term, "\r\nfive\r\nsix\r\nseven\r\neight");
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_SCROLLBACK_ROWS), 2);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, term, WY_ACTION_TERM_CLEAR_SCROLLBACK, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_SCROLLBACK_ROWS), 0);

  /* Resize/reflow through the explicit action path. */
  Write(ctx, term, "\x1b[2J\x1b[H0123456789abcdefghijklmnopqrstuvwxyz");
  wy_value resize_args[2] = {wy_value_i64(20), wy_value_i64(4)};
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, term, WY_ACTION_TERM_RESIZE, resize_args, 2, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_COLS), 20);
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_ROWS), 4);
  WY_TEST_CHECK(events.resizes >= 1);
  WY_TEST_CHECK_EQ(events.last_resize_packed, (uint64_t{20} << 32u) | 4u);
  WY_TEST_CHECK(QueryRowText(ctx, term, 0).rfind("0123456789abcdefghij", 0) == 0);

  /* Shrinking a wrapped line below its needed rows keeps the cursor valid. */
  Write(ctx, term, "\x1b[2J\x1b[H0123456789abcdefghijkl");
  wy_value shrink_args[2] = {wy_value_i64(8), wy_value_i64(2)};
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, term, WY_ACTION_TERM_RESIZE, shrink_args, 2, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_COLS), 8);
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_ROWS), 2);

  wy_value fit_result = wy_value_none();
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, term, WY_ACTION_TERM_FIT, nullptr, 0, &fit_result),
                   WY_OK);
  Commit(ctx);
  wy_component_term_metrics metrics = QueryMetrics(ctx, term);
  WY_TEST_CHECK(metrics.cols >= 1 && metrics.rows >= 1);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, subscription), WY_OK);
  wy_context_destroy(ctx);
}

void TestSelectionSearchAndClipboard() {
  WY_TEST_CHECK(RegisterFakeClipboardAdapter());
  wy_context* ctx = MakeContext("term-fake-clipboard");
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  g_clipboard.text.clear();
  wy_component term = CreateTerm(ctx, wy_context_root(ctx), 20, 4);
  TermEvents events;
  wy_subscription subscription = SubscribeTerm(ctx, term, &events);
  Write(ctx, term, "alpha beta\r\nsecond line\r\nthird");
  WY_TEST_CHECK_EQ(wy_component_term_set_selection(ctx, term, 0, 0, 0, 5), WY_OK);
  wy_component_term_selection selection = QuerySelection(ctx, term);
  WY_TEST_CHECK((selection.flags & WY_COMPONENT_TERM_SELECTION_ACTIVE) != 0);
  WY_TEST_CHECK_EQ(selection.start_row, 0);
  WY_TEST_CHECK_EQ(selection.start_col, 0);
  WY_TEST_CHECK_EQ(selection.end_row, 0);
  WY_TEST_CHECK_EQ(selection.end_col, 5);
  WY_TEST_CHECK(QueryText(ctx, term, WY_QUERY_TERM_SELECTED_TEXT) == "alpha");
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, term, WY_ACTION_TERM_COPY_SELECTION, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(g_clipboard.text == "alpha");
  WY_TEST_CHECK(g_clipboard.writes >= 1);
  g_clipboard.text = "pasted";
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, term, WY_ACTION_TERM_PASTE_CLIPBOARD, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(events.output.find("pasted") != std::string::npos);

  Write(ctx, term, "\x1b[?2004h");
  WY_TEST_CHECK(GetBool(ctx, term, WY_PROP_TERM_BRACKETED_PASTE));
  events.output.clear();
  WY_TEST_CHECK_EQ(wy_component_term_paste(ctx, term, "line1\r\nline2\nline3", 18), WY_OK);
  WY_TEST_CHECK(events.output.find("\x1b[200~line1\rline2\rline3\x1b[201~") != std::string::npos);
  Write(ctx, term, "\x1b[?2004l");

  int64_t count = 0;
  WY_TEST_CHECK_EQ(wy_component_term_search(ctx, term, "line", 4, 0, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 1);
  std::vector<wy_component_term_search_match> matches;
  WY_TEST_CHECK_EQ(QuerySearchMatches(ctx, term, &matches), 1);
  WY_TEST_CHECK_EQ(matches[0].row, 1);
  WY_TEST_CHECK_EQ(matches[0].col, 7);
  WY_TEST_CHECK_EQ(matches[0].length, 4);
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_ACTIVE_SEARCH_MATCH), 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, term, WY_ACTION_TERM_SEARCH_NEXT, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_ACTIVE_SEARCH_MATCH), 0);
  WY_TEST_CHECK_EQ(wy_component_term_search(ctx, term, "ALPHA", 5, 0, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 1);
  WY_TEST_CHECK_EQ(wy_component_term_search(ctx, term, "ALPHA", 5, 1, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 0);
  WY_TEST_CHECK_EQ(wy_component_term_search(ctx, term, "second|third", 12, 4, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 2);
  WY_TEST_CHECK_EQ(wy_component_term_search(ctx, term, "alpha", 5, 2, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 1);
  WY_TEST_CHECK_EQ(wy_component_term_search(ctx, term, "(", 1, 4, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 0);
  WY_TEST_CHECK(!GetString(ctx, term, WY_PROP_TERM_SEARCH_ERROR).empty());
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, term, WY_ACTION_TERM_CLEAR_SEARCH, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(events.search_changes >= 1);

  /* OSC 52 clipboard set through the libvterm selection callback. */
  Write(ctx, term, "\x1b]52;c;aGVsbG8=\x07");
  WY_TEST_CHECK(!events.clipboards.empty());
  WY_TEST_CHECK(events.clipboards.back() == "hello");
  WY_TEST_CHECK(g_clipboard.text == "hello");
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, subscription), WY_OK);
  wy_context_destroy(ctx);
}

void TestInputFocusImeMouseOscLinksAndA11y() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_component term = CreateTerm(ctx, wy_context_root(ctx), 20, 4);
  TermEvents events;
  wy_subscription subscription = SubscribeTerm(ctx, term, &events);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, term, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(GetBool(ctx, term, WY_PROP_FOCUSED));

  Write(ctx, term, "\x1b[?1004h");
  WY_TEST_CHECK(GetBool(ctx, term, WY_PROP_TERM_FOCUS_REPORTING));
  events.output.clear();
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, term, WY_ACTION_BLUR, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, term, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(events.output.find("\x1b[O") != std::string::npos);
  WY_TEST_CHECK(events.output.find("\x1b[I") != std::string::npos);
  Write(ctx, term, "\x1b[?1004l");

  events.output.clear();
  WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, "hi", 2), WY_OK);
  WY_TEST_CHECK(events.output == "hi");
  events.output.clear();
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
  WY_TEST_CHECK(events.output == "\r");
  events.output.clear();
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_UP, 0), WY_OK);
  WY_TEST_CHECK(events.output == "\x1b[A");
  events.output.clear();
  Write(ctx, term, "\x1b[?1h");
  WY_TEST_CHECK(GetBool(ctx, term, WY_PROP_TERM_APPLICATION_CURSOR));
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_UP, 0), WY_OK);
  WY_TEST_CHECK(events.output == "\x1bOA");
  events.output.clear();
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_TAB, 0), WY_OK);
  WY_TEST_CHECK(events.output == "\t");
  WY_TEST_CHECK(GetBool(ctx, term, WY_PROP_FOCUSED));
  Write(ctx, term, "\x1b[?1l");

  Write(ctx, term, "\x1b[?1000h\x1b[?1006h");
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_MOUSE_MODE), 1);
  events.output.clear();
  const wy_rect layout = wy_node_get_layout(ctx, term);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, layout.x + 8.0f * 2.5f,
                                             layout.y + 16.0f * 1.5f, 1),
                   WY_OK);
  WY_TEST_CHECK(events.output.find("\x1b[<0;3;2M") != std::string::npos);
  events.output.clear();
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, layout.x + 8.0f * 2.5f,
                                             layout.y + 16.0f * 1.5f, 1),
                   WY_OK);
  WY_TEST_CHECK(events.output.find("\x1b[<0;3;2m") != std::string::npos);
  events.output.clear();
  WY_TEST_CHECK_EQ(wy_context_inject_wheel(ctx, layout.x + 8.0f, layout.y + 16.0f, 0.0f, -24.0f, 0),
                   WY_OK);
  WY_TEST_CHECK(events.output.find("\x1b[<64;") != std::string::npos);
  Write(ctx, term, "\x1b[?1000l\x1b[?1006l");

  events.output.clear();
  WY_TEST_CHECK_EQ(wy_context_inject_text_editing(ctx, "ni", 2, 2, 2, 0, 2), WY_OK);
  WY_TEST_CHECK(GetString(ctx, term, WY_PROP_TERM_COMPOSITION_TEXT) == "ni");
  WY_TEST_CHECK(GetBool(ctx, term, WY_PROP_TERM_IME_ACTIVE));
  WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, "\xe4\xbd\xa0", 3), WY_OK);
  WY_TEST_CHECK(events.output.find("\xe4\xbd\xa0") != std::string::npos);
  WY_TEST_CHECK(GetString(ctx, term, WY_PROP_TERM_COMPOSITION_TEXT).empty());

  Write(ctx, term, "\x1b]2;My Title\x07");
  WY_TEST_CHECK(GetString(ctx, term, WY_PROP_TERM_TITLE) == "My Title");
  WY_TEST_CHECK(!events.titles.empty());
  WY_TEST_CHECK(events.titles.back() == "My Title");
  Write(ctx, term, "\x07");
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_BELL_COUNT), 1);
  WY_TEST_CHECK(events.bells >= 1);

  Write(ctx, term, "\x1b[2J\x1b[H\x1b]8;;https://example.com\x1b\\link\x1b]8;;\x1b\\");
  std::vector<wy_component_term_link> links;
  std::vector<std::string> uris;
  WY_TEST_CHECK_EQ(QueryLinks(ctx, term, &links, &uris), 1);
  WY_TEST_CHECK(uris[0] == "https://example.com");
  WY_TEST_CHECK_EQ(links[0].start_row, 0);
  WY_TEST_CHECK_EQ(links[0].start_col, 0);
  WY_TEST_CHECK_EQ(links[0].end_col, 4);
  events.links.clear();
  wy_value link_args[2] = {wy_value_i64(0), wy_value_i64(0)};
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, term, WY_ACTION_TERM_ACTIVATE_LINK, link_args, 2, nullptr), WY_OK);
  WY_TEST_CHECK(!events.links.empty());
  WY_TEST_CHECK(events.links.back() == "https://example.com");

  Write(ctx, term, "\x1b]11;rgb:10/20/30\x07");
  wy_color background = GetColor(ctx, term, WY_PROP_TERM_BACKGROUND);
  WY_TEST_CHECK_EQ(background.r, 0x10);
  WY_TEST_CHECK_EQ(background.g, 0x20);
  WY_TEST_CHECK_EQ(background.b, 0x30);
  Write(ctx, term, "\x1b]4;1;rgb:01/02/03\x07");
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, term, WY_ACTION_TERM_RESET_PALETTE, nullptr, 0, nullptr), WY_OK);
  wy_value palette_value = wy_value_none();
  wy_value palette_arg = wy_value_i64(1);
  struct PaletteResult {
    wy_color color = {};
  } palette_result;
  auto palette_cb = [](void* user, const wy_query_item* item) -> int32_t {
    if (item->value.kind == WY_VALUE_COLOR) {
      static_cast<PaletteResult*>(user)->color = item->value.color;
    }
    return 0;
  };
  WY_TEST_CHECK_EQ(wy_component_query(ctx, term, WY_QUERY_TERM_PALETTE_COLOR, &palette_arg, 1,
                                      palette_cb, &palette_result),
                   WY_OK);
  WY_TEST_CHECK_EQ(palette_result.color.r, 205);
  WY_TEST_CHECK_EQ(wy_component_term_set_palette_color(ctx, term, 1, wy_color{1, 2, 3, 255}),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_query(ctx, term, WY_QUERY_TERM_PALETTE_COLOR, &palette_arg, 1,
                                      palette_cb, &palette_result),
                   WY_OK);
  WY_TEST_CHECK_EQ(palette_result.color.r, 1);
  WY_TEST_CHECK_EQ(palette_result.color.g, 2);
  WY_TEST_CHECK_EQ(palette_result.color.b, 3);
  (void)palette_value;

  std::vector<std::string> lines;
  std::vector<wy_component_term_row> rows;
  WY_TEST_CHECK_EQ(QueryA11yLines(ctx, term, &lines, &rows), 4);
  WY_TEST_CHECK(rows[0].buffer_row == 0);
  std::vector<wy_component_term_cell> cells;
  std::vector<std::string> texts;
  WY_TEST_CHECK_EQ(QueryA11yCells(ctx, term, &cells, &texts), 80);
  WY_TEST_CHECK_EQ(cells[0].col, 0);
  WY_TEST_CHECK_EQ(cells[1].col, 1);
  wy_a11y_info a11y = {};
  a11y.struct_size = sizeof(a11y);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, term, &a11y), WY_OK);
  WY_TEST_CHECK(a11y.role == WY_A11Y_ROLE_TEXT_INPUT);
  std::string description(a11y.description != nullptr ? a11y.description : "");
  WY_TEST_CHECK(description.find("Terminal 20x4") != std::string::npos);
  WY_TEST_CHECK(description.find("text:") != std::string::npos);

  /* Malformed and oversized input stays bounded and does not corrupt state. */
  std::string flood = "\x1b[";
  for (int index = 0; index < 100; ++index) {
    flood += "1;";
  }
  flood += "H";
  Write(ctx, term, flood);
  Write(ctx, term, "\xff\xfe\xc3");
  Write(ctx, term, "\xa9");
  std::string long_osc = "\x1b]2;";
  long_osc.append(2u * 1024u * 1024u, 'A');
  long_osc += "\x07";
  Write(ctx, term, long_osc);
  WY_TEST_CHECK_EQ(GetI64(ctx, term, WY_PROP_TERM_COLS), 20);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, subscription), WY_OK);
  wy_context_destroy(ctx);
}

}  // namespace

int main() {
  TestRegistryAndCreate();
  TestParserAttributesAndCells();
  TestScrollbackAlternateAndReflow();
  TestSelectionSearchAndClipboard();
  TestInputFocusImeMouseOscLinksAndA11y();
  if (wenyi_test::Failures() != 0) {
    std::fprintf(stderr, "term tests failed: %d\n", wenyi_test::Failures());
    return 1;
  }
  std::printf("term tests ok\n");
  return 0;
}
