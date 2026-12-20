// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#include "core/internal.h"
#include "text/font.h"
#include "wenyi/wenyi.h"

namespace {

constexpr uint32_t kMaxTextMetricBytes = 1u << 24;

struct Boundary {
  size_t offset = 0;
  float x = 0.0f;
};

bool ValidTextStyle(const wenyi::TextLayoutOptions& options) {
  return std::isfinite(options.size) && options.size > 0.0f && std::isfinite(options.line_height) &&
         options.line_height >= 0.0f && std::isfinite(options.letter_spacing) &&
         std::isfinite(options.max_width) && options.max_width >= 0.0f && options.wrap >= 0 &&
         options.wrap <= 2;
}

const wenyi::Font* ResolveMetricFont(wy_context* ctx, wy_font handle) {
  return wenyi::ResolveContextFont(ctx, handle);
}

wenyi::TextLayoutOptions MakeOptions(const wy_text_style& style, float max_width, int32_t wrap) {
  wenyi::TextLayoutOptions options;
  options.size = style.size;
  options.line_height = style.line_height;
  options.letter_spacing = style.letter_spacing;
  options.max_width = max_width;
  options.pixel_scale = 1.0f;
  options.wrap = wrap;
  options.ellipsis = false;
  return options;
}

float LineHeight(const wenyi::TextLayoutOptions& options) {
  return options.line_height > 0.0f ? options.line_height : options.size * 1.2f;
}

size_t ClampUtf8Offset(wy_context* ctx, const std::string& text, int32_t requested) {
  size_t offset =
      static_cast<size_t>(std::clamp<int32_t>(requested, 0, static_cast<int32_t>(text.size())));
  while (offset > 0 && offset < text.size() &&
         (static_cast<unsigned char>(text[offset]) & 0xC0u) == 0x80u) {
    --offset;
  }
  (void)ctx;
  return offset;
}

size_t NextUtf8Offset(const std::string& text, size_t offset) {
  if (offset >= text.size()) {
    return text.size();
  }
  const unsigned char first = static_cast<unsigned char>(text[offset]);
  size_t width = 1;
  if ((first & 0xE0u) == 0xC0u) {
    width = 2;
  } else if ((first & 0xF0u) == 0xE0u) {
    width = 3;
  } else if ((first & 0xF8u) == 0xF0u) {
    width = 4;
  }
  if (offset + width > text.size()) {
    return offset + 1;
  }
  for (size_t index = 1; index < width; ++index) {
    if ((static_cast<unsigned char>(text[offset + index]) & 0xC0u) != 0x80u) {
      return offset + 1;
    }
  }
  return offset + width;
}

std::vector<Boundary> CaretBoundaries(const wenyi::TextLine& line) {
  std::vector<Boundary> boundaries;
  boundaries.reserve(line.glyphs.size() + 1);
  float pen = 0.0f;
  for (const wenyi::TextGlyph& glyph : line.glyphs) {
    const size_t offset = std::min<size_t>(glyph.cluster, line.text.size());
    const float start = pen;
    const float end = pen + std::max(0.0f, glyph.x_advance);
    // A logical caret at the start of an RTL glyph sits on its right edge;
    // an LTR glyph places it on its left edge.
    boundaries.push_back(Boundary{offset, glyph.rtl ? end : start});
    pen = end;
  }
  boundaries.push_back(Boundary{line.text.size(), line.rtl ? 0.0f : line.width});
  std::sort(boundaries.begin(), boundaries.end(), [](const Boundary& a, const Boundary& b) {
    if (a.offset != b.offset) {
      return a.offset < b.offset;
    }
    return a.x < b.x;
  });
  return boundaries;
}

float CaretXFromBoundaries(const std::vector<Boundary>& boundaries, size_t clamped) {
  if (boundaries.empty()) {
    return 0.0f;
  }
  const auto upper = std::upper_bound(
      boundaries.begin(), boundaries.end(), clamped,
      [](size_t value, const Boundary& boundary) { return value < boundary.offset; });
  if (upper == boundaries.begin()) {
    return boundaries.front().x;
  }
  return (upper - 1)->x;
}

float CaretXForLine(const wenyi::TextLine& line, size_t offset) {
  if (line.glyphs.empty()) {
    return 0.0f;
  }
  const std::vector<Boundary> boundaries = CaretBoundaries(line);
  return CaretXFromBoundaries(boundaries, std::min(offset, line.text.size()));
}

struct LineSpan {
  size_t start = 0;
  size_t end = 0;
  const wenyi::TextLine* line = nullptr;
};

std::vector<LineSpan> BuildLineSpans(const wenyi::TextLayout& layout) {
  std::vector<LineSpan> spans;
  spans.reserve(layout.lines.size());
  size_t start = 0;
  for (const wenyi::TextLine& line : layout.lines) {
    LineSpan span;
    span.start = start;
    span.end = start + line.text.size();
    span.line = &line;
    spans.push_back(span);
    start = span.end + 1;  // Logical newline separator.
  }
  return spans;
}

const LineSpan& LineForOffset(const std::vector<LineSpan>& spans, size_t offset) {
  for (const LineSpan& span : spans) {
    if (offset <= span.end) {
      return span;
    }
  }
  return spans.back();
}

}  // namespace

extern "C" {

wy_status wy_text_caret_at(wy_context* ctx, const char* utf8, uint32_t len,
                           const wy_text_style* style, float max_width, int32_t wrap,
                           int32_t byte_offset, wy_text_caret* out) {
  if (ctx == nullptr || out == nullptr || (utf8 == nullptr && len != 0) ||
      len > kMaxTextMetricBytes || !std::isfinite(max_width) || max_width < 0.0f || wrap < 0 ||
      wrap > 2) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_text_style defaults = {};
  if (style == nullptr) {
    wy_text_style_init(&defaults);
    style = &defaults;
  }
  std::string text = utf8 == nullptr ? std::string() : std::string(utf8, len);
  const wenyi::Font* font = ResolveMetricFont(ctx, style->font);
  if (font == nullptr || !font->valid()) {
    return WY_ERR_INVALID_STATE;
  }
  const wenyi::TextLayoutOptions options = MakeOptions(*style, max_width, wrap);
  if (!ValidTextStyle(options)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const std::shared_ptr<const wenyi::TextLayout> layout = font->LayoutTextShared(text, options);
  *out = {};
  out->struct_size = sizeof(*out);
  out->byte_offset = static_cast<int32_t>(ClampUtf8Offset(ctx, text, byte_offset));
  out->height = LineHeight(options);
  if (layout == nullptr || layout->lines.empty()) {
    out->x = 0.0f;
    out->y = 0.0f;
    out->line_index = 0;
    return WY_OK;
  }
  const std::vector<LineSpan> spans = BuildLineSpans(*layout);
  const LineSpan& span = LineForOffset(spans, static_cast<size_t>(out->byte_offset));
  const int32_t line_index = static_cast<int32_t>(span.line - layout->lines.data());
  out->line_index = line_index;
  out->x = CaretXForLine(*span.line, static_cast<size_t>(out->byte_offset) - span.start);
  out->y = static_cast<float>(line_index) * out->height;
  return WY_OK;
}

wy_status wy_text_offset_at(wy_context* ctx, const char* utf8, uint32_t len,
                            const wy_text_style* style, float max_width, int32_t wrap, float x,
                            float y, int32_t* out_byte_offset) {
  if (ctx == nullptr || out_byte_offset == nullptr || (utf8 == nullptr && len != 0) ||
      len > kMaxTextMetricBytes || !std::isfinite(max_width) || max_width < 0.0f ||
      !std::isfinite(x) || !std::isfinite(y) || wrap < 0 || wrap > 2) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_text_style defaults = {};
  if (style == nullptr) {
    wy_text_style_init(&defaults);
    style = &defaults;
  }
  std::string text = utf8 == nullptr ? std::string() : std::string(utf8, len);
  const wenyi::Font* font = ResolveMetricFont(ctx, style->font);
  if (font == nullptr || !font->valid()) {
    return WY_ERR_INVALID_STATE;
  }
  const wenyi::TextLayoutOptions options = MakeOptions(*style, max_width, wrap);
  if (!ValidTextStyle(options)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const std::shared_ptr<const wenyi::TextLayout> layout = font->LayoutTextShared(text, options);
  if (layout == nullptr || layout->lines.empty()) {
    *out_byte_offset = 0;
    return WY_OK;
  }
  const std::vector<LineSpan> spans = BuildLineSpans(*layout);
  const float line_height = LineHeight(options);
  const int32_t requested_line =
      std::clamp(static_cast<int32_t>(std::floor(y / std::max(line_height, 0.001f))), 0,
                 static_cast<int32_t>(spans.size() - 1));
  const LineSpan& span = spans[static_cast<size_t>(requested_line)];

  // Caret boundaries do not change while scanning candidate UTF-8 offsets in
  // the line; build them once instead of sorting per candidate.
  const std::vector<Boundary> boundaries =
      span.line->glyphs.empty() ? std::vector<Boundary>{} : CaretBoundaries(*span.line);
  size_t best_offset = 0;
  float best_distance = std::numeric_limits<float>::infinity();
  size_t offset = 0;
  while (true) {
    const float caret_x =
        CaretXFromBoundaries(boundaries, std::min(offset, span.line->text.size()));
    const float distance = std::fabs(caret_x - x);
    if (distance < best_distance) {
      best_distance = distance;
      best_offset = offset;
    }
    if (offset >= span.line->text.size()) {
      break;
    }
    offset = NextUtf8Offset(span.line->text, offset);
  }
  *out_byte_offset = static_cast<int32_t>(span.start + best_offset);
  return WY_OK;
}

wy_status wy_text_measure(wy_context* ctx, const char* utf8, uint32_t len,
                          const wy_text_style* style, float max_width, int32_t wrap,
                          wy_text_metrics* out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const uint32_t requested_size = out->struct_size;
  *out = {};
  if (requested_size != 0 && requested_size < WY_TEXT_METRICS_MIN_SIZE) {
    return WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  if (ctx == nullptr || (utf8 == nullptr && len != 0) || len > kMaxTextMetricBytes ||
      !std::isfinite(max_width) || max_width < 0.0f || wrap < 0 || wrap > 2) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_text_style defaults = {};
  if (style == nullptr) {
    wy_text_style_init(&defaults);
    style = &defaults;
  }
  const std::string text = utf8 == nullptr ? std::string() : std::string(utf8, len);
  const wenyi::Font* font = ResolveMetricFont(ctx, style->font);
  if (font == nullptr || !font->valid()) {
    return WY_ERR_INVALID_STATE;
  }
  const wenyi::TextLayoutOptions options = MakeOptions(*style, max_width, wrap);
  if (!ValidTextStyle(options)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const float line_height = LineHeight(options);
  const float ascent = font->Ascent(style->size);
  const float descent = font->Descent(style->size);
  wy_text_metrics metrics = {};
  metrics.struct_size = WY_TEXT_METRICS_MIN_SIZE;
  metrics.line_height = line_height;
  metrics.ascent = ascent;
  metrics.descent = descent;
  if (!text.empty()) {
    const std::shared_ptr<const wenyi::TextLayout> layout = font->LayoutTextShared(text, options);
    if (layout != nullptr) {
      metrics.width = layout->width;
      metrics.height = layout->height;
      metrics.line_count = static_cast<int32_t>(layout->lines.size());
    }
  }
  if (metrics.line_count > 0) {
    metrics.baseline = (line_height - (ascent + descent)) * 0.5f + ascent;
  }
  const uint32_t written =
      requested_size == 0
          ? static_cast<uint32_t>(sizeof(metrics))
          : std::min<uint32_t>(requested_size, static_cast<uint32_t>(sizeof(metrics)));
  std::memcpy(out, &metrics, written);
  out->struct_size = written;
  return WY_OK;
}

}  // extern "C"
