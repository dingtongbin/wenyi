// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Text pipeline tests included by tests/unit/test_core.cpp. This file is not a
// standalone translation unit; it relies on the anonymous namespace and the
// includes of its includer.

wenyi::TextLayout LayoutForTest(const wenyi::Font& font, std::string_view text, float size,
                                float max_width, int32_t wrap, bool ellipsis) {
  wenyi::TextLayoutOptions options;
  options.size = size;
  options.max_width = max_width;
  options.wrap = wrap;
  options.ellipsis = ellipsis;
  return font.LayoutText(text, options);
}

std::string TrimTestLine(std::string text) {
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
    text.pop_back();
  }
  return text;
}

struct InkBounds {
  bool found = false;
  int min_x = 0;
  int min_y = 0;
  int max_x = 0;
  int max_y = 0;
};

InkBounds CaptureInk(wy_context* ctx, int threshold) {
  InkBounds bounds;
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    return bounds;
  }
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
  if (pixels != nullptr) {
    for (uint32_t y = 0; y < height; ++y) {
      for (uint32_t x = 0; x < width; ++x) {
        const uint8_t* pixel =
            pixels + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4;
        if (pixel[0] > threshold && pixel[1] > threshold && pixel[2] > threshold) {
          if (!bounds.found) {
            bounds.found = true;
            bounds.min_x = static_cast<int>(x);
            bounds.min_y = static_cast<int>(y);
            bounds.max_x = static_cast<int>(x);
            bounds.max_y = static_cast<int>(y);
          } else {
            bounds.min_x = std::min(bounds.min_x, static_cast<int>(x));
            bounds.min_y = std::min(bounds.min_y, static_cast<int>(y));
            bounds.max_x = std::max(bounds.max_x, static_cast<int>(x));
            bounds.max_y = std::max(bounds.max_y, static_cast<int>(y));
          }
        }
      }
    }
  }
  wy_image_release(image);
  return bounds;
}

wy_context* CreateTextTestContext(int width, int height) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = width;
  config.height = height;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  if (ctx != nullptr) {
    wy_style root_style = {};
    wy_style_init(&root_style, sizeof(root_style));
    root_style.background = wy_color{0, 0, 0, 255};
    wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  }
  return ctx;
}

void TestTextIcuAndBidiOrder() {
#if defined(_WIN32)
  WY_TEST_CHECK(wenyi::IcuTextAvailable());
#endif
  if (wenyi::IcuTextAvailable()) {
    const std::string version = wenyi::IcuVersionString();
    const std::string library = wenyi::IcuLibraryName();
    std::printf("text: ICU %s from %s\n", version.c_str(), library.c_str());
    WY_TEST_CHECK(version.find('.') != std::string::npos);
    WY_TEST_CHECK(!library.empty());
  }
  const wenyi::Font& font = wenyi::Font::Embedded();
  WY_TEST_CHECK(font.valid());

  const wenyi::TextLayout latin = LayoutForTest(font, "abc", 20.0f, 0.0f, 0, false);
  WY_TEST_CHECK_EQ(latin.lines.size(), size_t{1});
  if (latin.lines.size() == 1) {
    const wenyi::TextLine& line = latin.lines[0];
    WY_TEST_CHECK_EQ(line.glyphs.size(), size_t{3});
    WY_TEST_CHECK(!line.rtl);
    if (line.glyphs.size() == 3) {
      WY_TEST_CHECK_EQ(line.glyphs[0].cluster, 0u);
      WY_TEST_CHECK_EQ(line.glyphs[1].cluster, 1u);
      WY_TEST_CHECK_EQ(line.glyphs[2].cluster, 2u);
    }
  }

  if (!wenyi::IcuTextAvailable()) {
    return;
  }

  // Hebrew in an auto-direction paragraph must be reordered to visual order:
  // the first drawn glyph is the logically last character.
  const wenyi::TextLayout hebrew =
      LayoutForTest(font, "\xd7\x90\xd7\x91\xd7\x92", 20.0f, 0.0f, 0, false);
  WY_TEST_CHECK_EQ(hebrew.lines.size(), size_t{1});
  if (hebrew.lines.size() == 1) {
    const wenyi::TextLine& line = hebrew.lines[0];
    WY_TEST_CHECK(line.rtl);
    WY_TEST_CHECK_EQ(line.glyphs.size(), size_t{3});
    if (line.glyphs.size() == 3) {
      WY_TEST_CHECK_EQ(line.glyphs[0].cluster, 4u);
      WY_TEST_CHECK_EQ(line.glyphs[1].cluster, 2u);
      WY_TEST_CHECK_EQ(line.glyphs[2].cluster, 0u);
    }
  }

  // Mixed LTR paragraph: Latin stays in logical order and the embedded Hebrew
  // run is reversed inside the line.
  const wenyi::TextLayout mixed =
      LayoutForTest(font, "abc \xd7\x90\xd7\x91\xd7\x92", 20.0f, 0.0f, 0, false);
  WY_TEST_CHECK_EQ(mixed.lines.size(), size_t{1});
  if (mixed.lines.size() == 1) {
    const wenyi::TextLine& line = mixed.lines[0];
    WY_TEST_CHECK(!line.rtl);
    WY_TEST_CHECK_EQ(line.glyphs.size(), size_t{7});
    if (line.glyphs.size() == 7) {
      WY_TEST_CHECK_EQ(line.glyphs[0].cluster, 0u);
      WY_TEST_CHECK_EQ(line.glyphs[1].cluster, 1u);
      WY_TEST_CHECK_EQ(line.glyphs[2].cluster, 2u);
      WY_TEST_CHECK_EQ(line.glyphs[3].cluster, 3u);
      WY_TEST_CHECK_EQ(line.glyphs[4].cluster, 8u);
      WY_TEST_CHECK_EQ(line.glyphs[5].cluster, 6u);
      WY_TEST_CHECK_EQ(line.glyphs[6].cluster, 4u);
    }
  }

  const wenyi::TextLayout arabic =
      LayoutForTest(font, "\xd9\x85\xd8\xb1\xd8\xad\xd8\xa8\xd8\xa7", 24.0f, 0.0f, 0, false);
  WY_TEST_CHECK_EQ(arabic.lines.size(), size_t{1});
  if (arabic.lines.size() == 1) {
    const wenyi::TextLine& line = arabic.lines[0];
    WY_TEST_CHECK(line.rtl);
    WY_TEST_CHECK_EQ(line.glyphs.size(), size_t{5});
    for (size_t index = 1; index < line.glyphs.size(); ++index) {
      WY_TEST_CHECK(line.glyphs[index - 1].cluster > line.glyphs[index].cluster);
    }
  }
}

void TestTextArabicJoining() {
#if defined(_WIN32)
  const wenyi::Font& font = wenyi::Font::Embedded();
  WY_TEST_CHECK(font.valid());
  // Lam + Alef has a mandatory ligature: correct Arabic joining must produce a
  // single glyph instead of two isolated forms.
  const wenyi::TextLayout ligature = LayoutForTest(font, "\xd9\x84\xd8\xa7", 32.0f, 0.0f, 0, false);
  WY_TEST_CHECK_EQ(ligature.lines.size(), size_t{1});
  if (ligature.lines.size() == 1) {
    // The embedded face has no Arabic coverage. A context default face with a
    // system fallback must shape the ligature; the bare embedded face reports
    // codepoint fallback instead of pretending a shaped glyph exists.
    if (ligature.harfbuzz && !ligature.lines[0].glyphs.empty() &&
        !ligature.lines[0].glyphs[0].by_codepoint) {
      WY_TEST_CHECK_EQ(ligature.lines[0].glyphs.size(), size_t{1});
      if (ligature.lines[0].glyphs.size() == 1) {
        WY_TEST_CHECK(ligature.lines[0].glyphs[0].glyph != 0u);
        WY_TEST_CHECK(ligature.lines[0].glyphs[0].face > 0);
      }
    }
    WY_TEST_CHECK(ligature.width > 0.0f);
  }
  const wenyi::TextLayout word =
      LayoutForTest(font, "\xd9\x85\xd8\xb1\xd8\xad\xd8\xa8\xd8\xa7", 32.0f, 0.0f, 0, false);
  WY_TEST_CHECK_EQ(word.lines.size(), size_t{1});
  if (word.lines.size() == 1) {
    if (word.harfbuzz) {
      WY_TEST_CHECK_EQ(word.lines[0].glyphs.size(), size_t{5});
      for (const wenyi::TextGlyph& glyph : word.lines[0].glyphs) {
        WY_TEST_CHECK(glyph.glyph != 0u);
        if (!glyph.by_codepoint) {
          WY_TEST_CHECK(glyph.face > 0);
        }
      }
    }
  }
#endif
}

void TestTextLineBreaking() {
  const wenyi::Font& font = wenyi::Font::Embedded();
  WY_TEST_CHECK(font.valid());

  std::string cjk_text;
  for (int index = 0; index < 40; ++index) {
    cjk_text += (index % 2 == 0) ? "\xe4\xb8\xad" : "\xe6\x96\x87";
  }
  const wenyi::TextLayout cjk = LayoutForTest(font, cjk_text, 20.0f, 21.0f, 1, false);
  WY_TEST_CHECK(cjk.lines.size() >= 8);
  std::string joined;
  for (const wenyi::TextLine& line : cjk.lines) {
    WY_TEST_CHECK(!line.text.empty());
    WY_TEST_CHECK(line.width <= 21.5f);
    joined += line.text;
  }
  WY_TEST_CHECK_EQ(joined, cjk_text);

  const float three_chars = LayoutForTest(font, "abc", 20.0f, 0.0f, 0, false).width;
  const wenyi::TextLayout characters =
      LayoutForTest(font, "abcdefgh", 20.0f, three_chars + 0.5f, 2, false);
  WY_TEST_CHECK(characters.lines.size() >= 2);
  std::string character_join;
  for (const wenyi::TextLine& line : characters.lines) {
    WY_TEST_CHECK(line.width <= three_chars + 1.0f);
    character_join += line.text;
  }
  WY_TEST_CHECK_EQ(character_join, std::string("abcdefgh"));

  if (!wenyi::IcuTextAvailable()) {
    return;
  }
  const float two_words = LayoutForTest(font, "hello world ", 20.0f, 0.0f, 0, false).width;
  const wenyi::TextLayout words =
      LayoutForTest(font, "hello world example", 20.0f, two_words + 0.5f, 1, false);
  WY_TEST_CHECK_EQ(words.lines.size(), size_t{2});
  if (words.lines.size() == 2) {
    WY_TEST_CHECK_EQ(TrimTestLine(words.lines[0].text), std::string("hello world"));
    WY_TEST_CHECK_EQ(TrimTestLine(words.lines[1].text), std::string("example"));
  }

  const char arabic_text[] =
      "\xd9\x85\xd8\xb1\xd8\xad\xd8\xa8\xd8\xa7 \xd8\xa8\xd8\xa7\xd9\x84"
      "\xd8\xb9\xd8\xa7\xd9\x84\xd9\x85";
  const float arabic_word =
      LayoutForTest(font, "\xd9\x85\xd8\xb1\xd8\xad\xd8\xa8\xd8\xa7 ", 20.0f, 0.0f, 0, false).width;
  const wenyi::TextLayout rtl_wrap =
      LayoutForTest(font, arabic_text, 20.0f, arabic_word + 0.5f, 1, false);
  WY_TEST_CHECK(rtl_wrap.lines.size() >= 2);
  std::string rtl_join;
  for (const wenyi::TextLine& line : rtl_wrap.lines) {
    WY_TEST_CHECK(line.rtl);
    rtl_join += line.text;
  }
  WY_TEST_CHECK_EQ(rtl_join, std::string(arabic_text));
}

void TestTextEllipsis() {
  const wenyi::Font& font = wenyi::Font::Embedded();
  WY_TEST_CHECK(font.valid());
  const float hello_width = LayoutForTest(font, "Hello", 20.0f, 0.0f, 0, false).width;
  const float ellipsis_width = LayoutForTest(font, "\xe2\x80\xa6", 20.0f, 0.0f, 0, false).width;
  const float limit = hello_width + ellipsis_width + 0.5f;
  const wenyi::TextLayout layout = LayoutForTest(font, "Hello world", 20.0f, limit, 0, true);
  WY_TEST_CHECK_EQ(layout.lines.size(), size_t{1});
  if (layout.lines.size() == 1) {
    const wenyi::TextLine& line = layout.lines[0];
    WY_TEST_CHECK(line.truncated);
    WY_TEST_CHECK_EQ(line.text, std::string("Hello\xe2\x80\xa6"));
    WY_TEST_CHECK(line.width <= limit + 1.0f);
    WY_TEST_CHECK(line.width > 0.0f);
    WY_TEST_CHECK(!line.glyphs.empty());
  }

  if (!wenyi::IcuTextAvailable()) {
    return;
  }
  const char arabic[] =
      "\xd9\x85\xd8\xb1\xd8\xad\xd8\xa8\xd8\xa7 \xd8\xa8\xd8\xa7\xd9\x84\xd8\xb9"
      "\xd8\xa7\xd9\x84\xd9\x85";
  const float two_letters = LayoutForTest(font, "\xd9\x85\xd8\xb1", 20.0f, 0.0f, 0, false).width;
  const wenyi::TextLayout rtl =
      LayoutForTest(font, arabic, 20.0f, two_letters + ellipsis_width + 0.5f, 0, true);
  WY_TEST_CHECK_EQ(rtl.lines.size(), size_t{1});
  if (rtl.lines.size() == 1) {
    const wenyi::TextLine& line = rtl.lines[0];
    WY_TEST_CHECK(line.rtl);
    WY_TEST_CHECK(line.truncated);
    WY_TEST_CHECK(line.text.size() >= 3);
    if (line.text.size() >= 3) {
      WY_TEST_CHECK_EQ(line.text.substr(line.text.size() - 3), std::string("\xe2\x80\xa6"));
    }
  }
}

void TestTextMissingFontFallback() {
  const wenyi::Font& font = wenyi::Font::Embedded();
  WY_TEST_CHECK(font.valid());
  // U+10FFFD is plane-16 private use; no system font maps it. The pipeline must
  // mark the glyph as a codepoint fallback instead of emitting a .notdef id.
  const char private_use[] = "\xf4\x8f\xbf\xbd";
  const wenyi::TextLayout layout = LayoutForTest(font, private_use, 20.0f, 0.0f, 0, false);
  WY_TEST_CHECK_EQ(layout.lines.size(), size_t{1});
  if (layout.lines.size() == 1) {
    WY_TEST_CHECK_EQ(layout.lines[0].glyphs.size(), size_t{1});
    if (layout.lines[0].glyphs.size() == 1) {
      WY_TEST_CHECK(layout.lines[0].glyphs[0].by_codepoint);
      WY_TEST_CHECK_EQ(layout.lines[0].glyphs[0].glyph, 0x10fffdu);
    }
    WY_TEST_CHECK(layout.width > 0.0f);
  }

  wy_context* ctx = CreateTextTestContext(80, 60);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 32.0f;
  text_style.color = wy_color{255, 255, 255, 255};
  const wy_node text =
      wy_text_create(ctx, wy_context_root(ctx), private_use, sizeof(private_use) - 1, &text_style);
  WY_TEST_CHECK(text != 0);
  const InkBounds ink = CaptureInk(ctx, 100);
  WY_TEST_CHECK(ink.found);
  wy_context_destroy(ctx);
}

void TestTextNodeBidiAndWrapRendering() {
  wy_context* ctx = CreateTextTestContext(200, 120);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 28.0f;
  text_style.color = wy_color{255, 255, 255, 255};
  const char arabic[] = "\xd9\x85\xd8\xb1\xd8\xad\xd8\xa8\xd8\xa7";
  const wy_node arabic_node =
      wy_text_create(ctx, wy_context_root(ctx), arabic, sizeof(arabic) - 1, &text_style);
  WY_TEST_CHECK(arabic_node != 0);
  const InkBounds ink = CaptureInk(ctx, 100);
  WY_TEST_CHECK(ink.found);
  WY_TEST_CHECK(ink.max_x - ink.min_x >= 8);
  wy_context_destroy(ctx);
}

void TestTextNodeWrappedLayoutAndEllipsis() {
  wy_context* ctx = CreateTextTestContext(200, 200);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 20.0f;
  text_style.line_height = 20.0f;
  text_style.color = wy_color{255, 255, 255, 255};
  text_style.wrap = 1;
  const char cjk_text[] =
      "\xe4\xb8\xad\xe6\x96\x87\xe4\xb8\xad\xe6\x96\x87\xe4\xb8\xad\xe6\x96\x87\xe4\xb8\xad"
      "\xe6\x96\x87\xe4\xb8\xad\xe6\x96\x87\xe4\xb8\xad\xe6\x96\x87";
  const wy_node wrapped =
      wy_text_create(ctx, wy_context_root(ctx), cjk_text, sizeof(cjk_text) - 1, &text_style);
  WY_TEST_CHECK(wrapped != 0);
  wy_style node_style = {};
  wy_style_init(&node_style, sizeof(node_style));
  node_style.width.kind = WY_LENGTH_PX;
  node_style.width.value = 60.0f;
  WY_TEST_CHECK(wy_node_set_style(ctx, wrapped, &node_style) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) > 0);
  const wy_rect wrapped_layout = wy_node_get_layout(ctx, wrapped);
  WY_TEST_CHECK(wrapped_layout.h >= 40.0f);
  WY_TEST_CHECK(wrapped_layout.w <= 61.0f);

  wy_text_style ellipsis_style = text_style;
  ellipsis_style.wrap = 0;
  const char* hello = "Hello world";
  const wy_node ellipsis_node =
      wy_text_create(ctx, wy_context_root(ctx), hello, 11, &ellipsis_style);
  WY_TEST_CHECK(ellipsis_node != 0);
  wy_style ellipsis_layout_style = {};
  wy_style_init(&ellipsis_layout_style, sizeof(ellipsis_layout_style));
  ellipsis_layout_style.position = WY_POSITION_ABSOLUTE;
  ellipsis_layout_style.left.kind = WY_LENGTH_PX;
  ellipsis_layout_style.left.value = 0.0f;
  ellipsis_layout_style.top.kind = WY_LENGTH_PX;
  ellipsis_layout_style.top.value = 0.0f;
  ellipsis_layout_style.width.kind = WY_LENGTH_PX;
  ellipsis_layout_style.width.value = 60.0f;
  WY_TEST_CHECK(wy_node_set_style(ctx, ellipsis_node, &ellipsis_layout_style) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) > 0);
  const wy_rect ellipsis_layout = wy_node_get_layout(ctx, ellipsis_node);
  WY_TEST_CHECK(ellipsis_layout.w <= 61.0f);
  // Hide the wrapped node so only the ellipsized line contributes ink.
  WY_TEST_CHECK(wy_node_set_visible(ctx, wrapped, 0) == WY_OK);
  const InkBounds ink = CaptureInk(ctx, 100);
  WY_TEST_CHECK(ink.found);
  WY_TEST_CHECK(ink.max_x <= static_cast<int>(ellipsis_layout.x + ellipsis_layout.w) + 2);
  wy_context_destroy(ctx);
}

void TestTextCaretMetrics() {
  wy_context* ctx = CreateTextTestContext(400, 120);
  WY_TEST_CHECK(ctx != nullptr);
  wy_text_style style = {};
  wy_text_style_init(&style);
  style.size = 20.0f;
  const char text[] =
      "A\xE4\xB8\xAD"
      "B";  // A, CJK, B: UTF-8 boundaries 0,1,4,5.
  wy_text_caret first = {};
  wy_text_caret cjk = {};
  wy_text_caret after_cjk = {};
  wy_text_caret end = {};
  WY_TEST_CHECK(wy_text_caret_at(ctx, text, sizeof(text) - 1, &style, 0.0f, 0, 0, &first) == WY_OK);
  WY_TEST_CHECK(wy_text_caret_at(ctx, text, sizeof(text) - 1, &style, 0.0f, 0, 1, &cjk) == WY_OK);
  WY_TEST_CHECK(wy_text_caret_at(ctx, text, sizeof(text) - 1, &style, 0.0f, 0, 4, &after_cjk) ==
                WY_OK);
  WY_TEST_CHECK(wy_text_caret_at(ctx, text, sizeof(text) - 1, &style, 0.0f, 0, 5, &end) == WY_OK);
  WY_TEST_CHECK(first.x == 0.0f);
  WY_TEST_CHECK(cjk.x > first.x);
  WY_TEST_CHECK(after_cjk.x > cjk.x);
  WY_TEST_CHECK(end.x > after_cjk.x);
  WY_TEST_CHECK(first.height > 0.0f);
  int32_t hit = -1;
  WY_TEST_CHECK(
      wy_text_offset_at(ctx, text, sizeof(text) - 1, &style, 0.0f, 0, cjk.x, cjk.y, &hit) == WY_OK);
  WY_TEST_CHECK(hit == 1);
  WY_TEST_CHECK(
      wy_text_offset_at(ctx, text, sizeof(text) - 1, &style, 0.0f, 0, end.x, end.y, &hit) == WY_OK);
  WY_TEST_CHECK(hit == 5);
  wy_text_caret empty = {};
  WY_TEST_CHECK(wy_text_caret_at(ctx, "", 0, &style, 0.0f, 0, 0, &empty) == WY_OK);
  WY_TEST_CHECK(empty.x == 0.0f);
  wy_context_destroy(ctx);
}

void TestTextMeasureMetrics() {
  wy_context* ctx = CreateTextTestContext(400, 160);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_text_style style = {};
  wy_text_style_init(&style);
  style.size = 20.0f;

  // Zero-initialized out uses the current layout; width/height/baseline match
  // the text layout and caret coordinate space.
  const char* hello = "Hello";
  wy_text_metrics metrics = {};
  WY_TEST_CHECK(wy_text_measure(ctx, hello, 5, &style, 0.0f, 0, &metrics) == WY_OK);
  WY_TEST_CHECK_EQ(metrics.struct_size, WY_TEXT_METRICS_MIN_SIZE);
  WY_TEST_CHECK_EQ(metrics.reserved, 0u);
  WY_TEST_CHECK_EQ(metrics.line_count, 1);
  WY_TEST_CHECK(metrics.width > 0.0f);
  WY_TEST_CHECK(std::fabs(metrics.line_height - 24.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(metrics.height - 24.0f) < 1e-4f);
  WY_TEST_CHECK(metrics.ascent > 0.0f);
  WY_TEST_CHECK(metrics.descent >= 0.0f);
  WY_TEST_CHECK(std::fabs(metrics.baseline -
                          ((metrics.line_height - (metrics.ascent + metrics.descent)) * 0.5f +
                           metrics.ascent)) < 1e-4f);
  wy_text_caret end = {};
  WY_TEST_CHECK(wy_text_caret_at(ctx, hello, 5, &style, 0.0f, 0, 5, &end) == WY_OK);
  WY_TEST_CHECK(std::fabs(end.x - metrics.width) < 1e-4f);
  WY_TEST_CHECK(std::fabs(end.height - metrics.line_height) < 1e-4f);
  WY_TEST_CHECK(end.line_index == 0);

  // Explicit line height changes line boxes and first-line baseline.
  style.line_height = 30.0f;
  WY_TEST_CHECK(wy_text_measure(ctx, hello, 5, &style, 0.0f, 0, &metrics) == WY_OK);
  WY_TEST_CHECK(std::fabs(metrics.line_height - 30.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(metrics.height - 30.0f) < 1e-4f);
  WY_TEST_CHECK(std::fabs(metrics.baseline - ((30.0f - (metrics.ascent + metrics.descent)) * 0.5f +
                                              metrics.ascent)) < 1e-4f);

  // Wrapping constrains lines; wrap=0 keeps one natural-width line.
  style.line_height = 20.0f;
  const char long_text[] = "Hello world example text";
  const uint32_t long_len = sizeof(long_text) - 1;
  wy_text_metrics wrapped = {};
  WY_TEST_CHECK(wy_text_measure(ctx, long_text, long_len, &style, 80.0f, 1, &wrapped) == WY_OK);
  WY_TEST_CHECK(wrapped.line_count >= 2);
  WY_TEST_CHECK(wrapped.width <= 80.5f);
  WY_TEST_CHECK(std::fabs(wrapped.height - static_cast<float>(wrapped.line_count) * 20.0f) < 1e-4f);
  wy_text_metrics unwrapped = {};
  WY_TEST_CHECK(wy_text_measure(ctx, long_text, long_len, &style, 80.0f, 0, &unwrapped) == WY_OK);
  WY_TEST_CHECK_EQ(unwrapped.line_count, 1);
  WY_TEST_CHECK(unwrapped.width > 80.0f);
  WY_TEST_CHECK(std::fabs(unwrapped.height - 20.0f) < 1e-4f);
  wy_text_metrics chars = {};
  WY_TEST_CHECK(wy_text_measure(ctx, "abcdefgh", 8, &style, 25.0f, 2, &chars) == WY_OK);
  WY_TEST_CHECK(chars.line_count >= 2);
  WY_TEST_CHECK(chars.width <= 25.5f);

  // Text node layout height uses the same shaping/line metrics.
  wy_text_style node_text_style = style;
  node_text_style.wrap = 1;
  const wy_node node =
      wy_text_create(ctx, wy_context_root(ctx), long_text, long_len, &node_text_style);
  WY_TEST_CHECK(node != 0);
  wy_style node_style = {};
  wy_style_init(&node_style, sizeof(node_style));
  node_style.width.kind = WY_LENGTH_PX;
  node_style.width.value = 80.0f;
  WY_TEST_CHECK(wy_node_set_style(ctx, node, &node_style) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect node_layout = wy_node_get_layout(ctx, node);
  WY_TEST_CHECK(std::fabs(node_layout.h - wrapped.height) < 0.01f);
  wy_node_destroy(ctx, node);

  // Empty and multiline text report line counts and extents consistently.
  wy_text_metrics empty = {};
  WY_TEST_CHECK(wy_text_measure(ctx, nullptr, 0, &style, 0.0f, 0, &empty) == WY_OK);
  WY_TEST_CHECK_EQ(empty.line_count, 0);
  WY_TEST_CHECK(empty.width == 0.0f && empty.height == 0.0f && empty.baseline == 0.0f);
  WY_TEST_CHECK(std::fabs(empty.line_height - 20.0f) < 1e-4f);
  WY_TEST_CHECK(empty.ascent > 0.0f);
  wy_text_metrics lines = {};
  WY_TEST_CHECK(wy_text_measure(ctx, "a\nb", 3, &style, 0.0f, 0, &lines) == WY_OK);
  WY_TEST_CHECK_EQ(lines.line_count, 2);
  WY_TEST_CHECK(std::fabs(lines.height - 40.0f) < 1e-4f);
  WY_TEST_CHECK(lines.width > 0.0f);

  // NULL style uses the default 16px style; a larger caller struct_size writes
  // only the current library layout; the default font handle matches handle 0.
  wy_text_metrics defaulted = {};
  WY_TEST_CHECK(wy_text_measure(ctx, hello, 5, nullptr, 0.0f, 0, &defaulted) == WY_OK);
  WY_TEST_CHECK(std::fabs(defaulted.line_height - 19.2f) < 1e-3f);
  WY_TEST_CHECK_EQ(defaulted.line_count, 1);
  wy_text_style default_font_style = style;
  default_font_style.font = wy_font_default(ctx);
  wy_text_metrics with_default_font = {};
  WY_TEST_CHECK(wy_text_measure(ctx, hello, 5, &default_font_style, 0.0f, 0, &with_default_font) ==
                WY_OK);
  WY_TEST_CHECK(std::fabs(with_default_font.width - metrics.width) < 1e-4f);
  struct ExtendedMetrics {
    wy_text_metrics metrics;
    uint32_t extra;
  };
  ExtendedMetrics extended = {};
  extended.metrics.struct_size = static_cast<uint32_t>(sizeof(ExtendedMetrics));
  WY_TEST_CHECK(wy_text_measure(ctx, hello, 5, &style, 0.0f, 0, &extended.metrics) == WY_OK);
  WY_TEST_CHECK_EQ(extended.metrics.struct_size, WY_TEXT_METRICS_MIN_SIZE);
  WY_TEST_CHECK_EQ(extended.metrics.line_count, 1);
  WY_TEST_CHECK(extended.metrics.width > 0.0f);

  // Error paths clear out and reject invalid input/struct sizes.
  wy_text_metrics error_out = {};
  error_out.struct_size = 4;
  WY_TEST_CHECK(wy_text_measure(ctx, hello, 5, &style, 0.0f, 0, &error_out) ==
                WY_ERR_ABI_STRUCT_TOO_SMALL);
  WY_TEST_CHECK_EQ(error_out.struct_size, 0u);
  WY_TEST_CHECK(wy_text_measure(nullptr, hello, 5, &style, 0.0f, 0, &error_out) ==
                WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(wy_text_measure(ctx, hello, 5, &style, 0.0f, 0, nullptr) ==
                WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(wy_text_measure(ctx, nullptr, 5, &style, 0.0f, 0, &error_out) ==
                WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(wy_text_measure(ctx, hello, (1u << 24) + 1u, &style, 0.0f, 0, &error_out) ==
                WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(wy_text_measure(ctx, hello, 5, &style, -1.0f, 0, &error_out) ==
                WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(wy_text_measure(ctx, hello, 5, &style, std::numeric_limits<float>::quiet_NaN(), 0,
                                &error_out) == WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(wy_text_measure(ctx, hello, 5, &style, 0.0f, 3, &error_out) ==
                WY_ERR_INVALID_ARGUMENT);
  wy_text_style invalid_style = style;
  invalid_style.size = 0.0f;
  WY_TEST_CHECK(wy_text_measure(ctx, hello, 5, &invalid_style, 0.0f, 0, &error_out) ==
                WY_ERR_INVALID_ARGUMENT);
  wy_context_destroy(ctx);
}

void TestTextWrappedLineGlyphParity() {
  const wenyi::Font& font = wenyi::Font::Embedded();
  WY_TEST_CHECK(font.valid());
  // Wrapping may reuse paragraph-shaped glyphs only across line breaks that
  // HarfBuzz marks safe. Every resulting line must still match shaping that
  // line in isolation, including kerning pairs at unsafe break boundaries.
  const char word_text[] = "AVATAR Toffee waffle AV To Va Wa off issue ffi";
  const char character_text[] = "AVAVToToVaVa";
  const float limits[] = {60.0f, 90.0f, 130.0f};
  for (int wrap_mode = 1; wrap_mode <= 2; ++wrap_mode) {
    for (float limit : limits) {
      for (const char* source : {word_text, character_text}) {
        wenyi::TextLayoutOptions options;
        options.size = 22.0f;
        options.max_width = limit;
        options.wrap = wrap_mode;
        const wenyi::TextLayout wrapped = font.LayoutText(source, options);
        WY_TEST_CHECK(wrapped.lines.size() >= 2);
        for (const wenyi::TextLine& line : wrapped.lines) {
          wenyi::TextLayoutOptions single_options;
          single_options.size = options.size;
          const wenyi::TextLayout single = font.LayoutText(line.text, single_options);
          WY_TEST_CHECK_EQ(single.lines.size(), size_t{1});
          if (single.lines.size() != 1) {
            continue;
          }
          const wenyi::TextLine& expected = single.lines[0];
          WY_TEST_CHECK_EQ(line.glyphs.size(), expected.glyphs.size());
          if (line.glyphs.size() != expected.glyphs.size()) {
            continue;
          }
          WY_TEST_CHECK(std::fabs(line.width - expected.width) < 1e-4f);
          for (size_t index = 0; index < line.glyphs.size(); ++index) {
            const wenyi::TextGlyph& got = line.glyphs[index];
            const wenyi::TextGlyph& want = expected.glyphs[index];
            WY_TEST_CHECK_EQ(got.glyph, want.glyph);
            WY_TEST_CHECK_EQ(got.cluster, want.cluster);
            WY_TEST_CHECK_EQ(got.face, want.face);
            WY_TEST_CHECK(got.by_codepoint == want.by_codepoint);
            WY_TEST_CHECK(got.rtl == want.rtl);
            WY_TEST_CHECK(std::fabs(got.x_advance - want.x_advance) < 1e-4f);
            WY_TEST_CHECK(std::fabs(got.y_advance - want.y_advance) < 1e-4f);
            WY_TEST_CHECK(std::fabs(got.x_offset - want.x_offset) < 1e-4f);
            WY_TEST_CHECK(std::fabs(got.y_offset - want.y_offset) < 1e-4f);
          }
        }
      }
    }
  }

  // Soft-wrapped lines frequently end in a space; alignment must ignore that
  // invisible trailing advance while keeping the logical line width intact.
  wenyi::TextLayoutOptions align_options;
  align_options.size = 22.0f;
  align_options.max_width = 90.0f;
  align_options.wrap = 1;
  const wenyi::TextLayout aligned = font.LayoutText("center me please today", align_options);
  bool saw_trailing_space = false;
  for (const wenyi::TextLine& line : aligned.lines) {
    if (!line.text.empty() && line.text.back() == ' ') {
      saw_trailing_space = true;
      wenyi::TextLayoutOptions trimmed_options;
      trimmed_options.size = align_options.size;
      const wenyi::TextLayout trimmed = font.LayoutText(TrimTestLine(line.text), trimmed_options);
      WY_TEST_CHECK_EQ(trimmed.lines.size(), size_t{1});
      if (!trimmed.lines.empty()) {
        WY_TEST_CHECK(std::fabs(line.align_width - trimmed.lines[0].width) < 1e-4f);
      }
      WY_TEST_CHECK(line.align_width < line.width);
    } else {
      WY_TEST_CHECK(std::fabs(line.align_width - line.width) < 1e-4f);
    }
  }
  WY_TEST_CHECK(saw_trailing_space);
}

void RunTextLayoutTests() {
  TestTextCaretMetrics();
  TestTextMeasureMetrics();
  TestTextIcuAndBidiOrder();
  TestTextArabicJoining();
  TestTextLineBreaking();
  TestTextEllipsis();
  TestTextMissingFontFallback();
  TestTextNodeBidiAndWrapRendering();
  TestTextNodeWrappedLayoutAndEllipsis();
  TestTextWrappedLineGlyphParity();
}
