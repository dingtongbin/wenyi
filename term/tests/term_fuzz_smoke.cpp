// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Deterministic fuzz smoke for the built-in Term component (type 27).
// Feeds pseudo-random parser/protocol bytes and valid component actions into a
// Term through the public C ABI and verifies the runtime stays bounded.
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>
#include <string_view>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace {

wy_context* MakeContext() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 160;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  return wy_context_create(&config);
}

wy_component MakeTerm(wy_context* ctx) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.top.kind = WY_LENGTH_PX;
  style.width.kind = WY_LENGTH_PX;
  style.height.kind = WY_LENGTH_PX;
  style.width.value = 160.0f;
  style.height.value = 64.0f;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_TERM;
  desc.parent = wy_context_root(ctx);
  desc.style = &style;
  wy_component term = 0;
  if (wy_component_create(ctx, &desc, &term) != WY_OK) {
    return 0;
  }
  (void)wy_component_set_f64(ctx, term, WY_PROP_TERM_CELL_WIDTH, 8.0);
  (void)wy_component_set_f64(ctx, term, WY_PROP_TERM_CELL_HEIGHT, 16.0);
  (void)wy_component_set_f64(ctx, term, WY_PROP_TERM_FONT_SIZE, 14.0);
  return term;
}

std::string RandomPayload(std::mt19937& rng, int length) {
  static const char* kTokens[] = {
      "\x1b[",
      "\x1b]",
      "\x1b\\",
      "\x07",
      "\x1b[?1049h",
      "\x1b[?1049l",
      "\x1b[?1000h",
      "\x1b[?1006h",
      "\x1b[?2004h",
      "\x1b[?1004h",
      "\x1b[38;2;1;2;3m",
      "\x1b[48;5;236m",
      "\x1b[0m",
      "\x1b[2J",
      "\x1b[H",
      "\r\n",
      "\t",
      "abc",
      "\xe4\xbd\xa0",
      "\xf0\x9f\x98\x80",
      "\xff\xfe",
      "\x1b]8;;https://example.com\x1b\\",
      "\x1b]52;c;YQ==\x07",
      "\x1b]4;1;rgb:01/02/03\x07",
      "\x1b]2;title\x07",
      "\x1b[10;20H",
      "\x1b[1;31m",
  };
  std::string payload;
  payload.reserve(static_cast<size_t>(length) * 4);
  for (int index = 0; index < length; ++index) {
    if ((rng() % 3) == 0) {
      payload.push_back(static_cast<char>(rng() & 0xFFu));
    } else {
      payload += kTokens[rng() % (sizeof(kTokens) / sizeof(kTokens[0]))];
    }
  }
  return payload;
}

}  // namespace

int main() {
  std::mt19937 rng(0x27c0ffeeu);
  for (int iteration = 0; iteration < 64; ++iteration) {
    wy_context* ctx = MakeContext();
    if (ctx == nullptr) {
      std::fprintf(stderr, "term fuzz smoke: context creation failed\n");
      return 1;
    }
    wy_component term = MakeTerm(ctx);
    if (term == 0) {
      wy_context_destroy(ctx);
      std::fprintf(stderr, "term fuzz smoke: term creation failed\n");
      return 1;
    }
    (void)wy_context_commit(ctx, WY_COMMIT_FORCE);
    const std::string payload = RandomPayload(rng, 4 + static_cast<int>(rng() % 24));
    if (wy_component_term_write(ctx, term, payload.data(), static_cast<uint32_t>(payload.size())) !=
        WY_OK) {
      wy_context_destroy(ctx);
      std::fprintf(stderr, "term fuzz smoke: write rejected\n");
      return 1;
    }
    if ((rng() % 2) == 0) {
      const int64_t cols = 8 + static_cast<int64_t>(rng() % 40);
      const int64_t rows = 2 + static_cast<int64_t>(rng() % 12);
      (void)wy_component_term_resize(ctx, term, cols, rows);
    }
    if ((rng() % 3) == 0) {
      (void)wy_component_term_scroll_lines(ctx, term, static_cast<int64_t>(rng() % 20) - 10);
    }
    if ((rng() % 4) == 0) {
      int64_t count = 0;
      (void)wy_component_term_search(ctx, term, "a", 1, static_cast<int64_t>(rng() % 8), &count);
    }
    if ((rng() % 4) == 0) {
      (void)wy_component_term_set_selection(ctx, term, 0, 0, 0, 4);
      (void)wy_component_invoke(ctx, term, WY_ACTION_CLEAR_SELECTION, nullptr, 0, nullptr);
    }
    if ((rng() % 5) == 0) {
      (void)wy_component_invoke(ctx, term, WY_ACTION_FOCUS, nullptr, 0, nullptr);
      (void)wy_context_inject_text(ctx, payload.data(), static_cast<uint32_t>(payload.size()));
      (void)wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0);
      (void)wy_context_inject_text_editing(ctx, "ni", 2, 2, 2, 0, 2);
    }
    (void)wy_context_commit(ctx, WY_COMMIT_FORCE);
    int64_t cols = 0;
    int64_t rows = 0;
    wy_value value = wy_value_zero();
    if (wy_component_get(ctx, term, WY_PROP_TERM_COLS, &value) == WY_OK) {
      cols = value.i64;
    }
    value = wy_value_zero();
    if (wy_component_get(ctx, term, WY_PROP_TERM_ROWS, &value) == WY_OK) {
      rows = value.i64;
    }
    if (cols <= 0 || cols > 512 || rows <= 0 || rows > 256) {
      wy_context_destroy(ctx);
      std::fprintf(stderr, "term fuzz smoke: grid out of bounds\n");
      return 1;
    }
    wy_image* image = nullptr;
    if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
      wy_image_release(image);
    }
    wy_context_destroy(ctx);
  }
  std::printf("term fuzz smoke: 64 iterations ok\n");
  return 0;
}
