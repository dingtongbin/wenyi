// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace wenyi {

struct FontStyleInfo;

// Reads an SFNT/OTF file into memory for provider face selection. Inputs are
// bounded to the public 64 MiB font-load limit.
bool ReadFontFileBytes(const std::string& path, std::vector<uint8_t>* out);
// Parses OpenType weight/slant/family metadata from a font file without
// creating a Face. Returns false for unreadable or malformed files.
bool ReadFontFileStyleInfo(const std::string& path, FontStyleInfo* out);

struct GlyphBitmap {
  std::vector<uint8_t> pixels;
  int width = 0;
  int height = 0;
  int x_offset = 0;
  int y_offset = 0;
  int channels = 1;
  float advance = 0.0f;
};

// One verb of a glyph outline. Coordinates are physical pixels relative to the
// glyph origin (pen position on the baseline) with y pointing down. Quadratic
// and cubic verbs store their control points followed by the end point.
enum class GlyphOutlineKind : uint8_t {
  kMoveTo = 0,
  kLineTo,
  kQuadTo,
  kCubicTo,
  kClose,
};

// Coverage format used when rasterizing a glyph. `kAuto` keeps the legacy
// behavior (LCD on Windows for foreground-sized text, grayscale otherwise);
// `kGrayscale` requests a single-channel mask for renderers whose glyph atlas
// or compositing path cannot consume RGB subpixel coverage.
enum class GlyphRasterMode : uint8_t {
  kAuto = 0,
  kGrayscale,
};

struct GlyphOutlineVerb {
  GlyphOutlineKind kind = GlyphOutlineKind::kMoveTo;
  float values[6] = {};
};

// Vector outline of a glyph, used by the GPU large-text fallback so oversized
// text does not need a full-resolution glyph atlas entry. `advance` is in
// physical pixels.
struct GlyphOutline {
  std::vector<GlyphOutlineVerb> verbs;
  float advance = 0.0f;
};

struct ShapedGlyph {
  uint32_t glyph = 0;
  uint32_t cluster = 0;
  float x_advance = 0.0f;
  float x_offset = 0.0f;
  float y_offset = 0.0f;
};

// A glyph produced by the Unicode text pipeline. `face` is 0 for the primary
// face and 1..N for the lazily opened system fallback faces. When
// `by_codepoint` is true the glyph value is the Unicode codepoint and the
// rasterizer must map it through the face-coverage fallback chain.
struct TextGlyph {
  uint32_t glyph = 0;
  uint32_t cluster = 0;
  uint8_t face = 0;
  bool by_codepoint = false;
  bool rtl = false;
  float x_advance = 0.0f;
  float y_advance = 0.0f;
  float x_offset = 0.0f;
  float y_offset = 0.0f;
};

// One visual line produced by LayoutText. `text` is the exact logical text of
// the line (including any inserted ellipsis), and glyphs are already in visual
// order: advancing the pen by x_advance paints the line left to right.
struct TextLine {
  std::string text;
  float width = 0.0f;
  // Width used for horizontal alignment: unlike `width`, trailing whitespace
  // that is invisible at a line end does not shift centered/right-aligned text.
  float align_width = 0.0f;
  bool rtl = false;
  bool truncated = false;
  std::vector<TextGlyph> glyphs;
};

struct TextLayoutOptions {
  float size = 0.0f;
  float line_height = 0.0f;
  float letter_spacing = 0.0f;
  // <= 0 means no width constraint.
  float max_width = 0.0f;
  // Device pixels per logical unit. Glyph metrics are normalized back to
  // logical units so layout and rendering share one line-breaking result.
  float pixel_scale = 1.0f;
  // 0 = no wrap, 1 = word/ICU line breaking, 2 = character breaking.
  int32_t wrap = 0;
  bool ellipsis = false;
};

struct TextLayout {
  std::vector<TextLine> lines;
  float width = 0.0f;
  float height = 0.0f;
  bool icu = false;
  bool harfbuzz = false;
};

struct TextLayoutMetrics {
  float width = 0.0f;
  float height = 0.0f;
};

// True when ICU (bidi + line/character breaking) was loaded at runtime.
bool IcuTextAvailable();
// "major.minor.milli.micro" of the loaded ICU, or "" when unavailable.
const char* IcuVersionString();
// Name of the shared library ICU was loaded from, or "" when unavailable.
const char* IcuLibraryName();

// Applies the shared small-text contrast curve to one 8-bit coverage sample.
// Both the software path and the GPU atlas use this so filtered text weight is
// identical across backends.
uint8_t ApplyTextContrast(uint8_t coverage);

// Immutable font face. The embedded face is Inter (SIL OFL 1.1); callers may
// load additional TTF/OTF faces through the public font API.
class Font {
 public:
  static const Font& Embedded();
  // `fallback_paths` are ordered system/application faces used only when the
  // primary face has no glyph. The caller owns discovery; Font never probes a
  // platform path itself.
  static std::shared_ptr<Font> FromMemory(const void* data, size_t size,
                                          const std::vector<std::string>& fallback_paths = {});
  ~Font();

  Font(const Font&) = delete;
  Font& operator=(const Font&) = delete;

  bool valid() const;
  // Parsed primary-face family/weight/slant metadata.
  const FontStyleInfo& style_info() const;
  // Raw TTF/OTF bytes retained by the face. Valid until the font is destroyed.
  const uint8_t* data() const;
  size_t size() const;
  GlyphBitmap Rasterize(uint32_t codepoint, float pixel_size, float shift_x = 0.0f,
                        float shift_y = 0.0f, GlyphRasterMode mode = GlyphRasterMode::kAuto) const;
  std::shared_ptr<const GlyphBitmap> RasterizeShared(uint32_t codepoint, float pixel_size,
                                                     float shift_x = 0.0f, float shift_y = 0.0f,
                                                     GlyphRasterMode mode = GlyphRasterMode::kAuto,
                                                     bool contrast = false) const;
  GlyphBitmap RasterizeGlyph(uint32_t glyph, float pixel_size, float shift_x = 0.0f,
                             float shift_y = 0.0f,
                             GlyphRasterMode mode = GlyphRasterMode::kAuto) const;
  // Rasterizes a HarfBuzz glyph id from a specific face of the coverage chain.
  // `shift_x`/`shift_y` move the outline by a fraction of a pixel for subpixel
  // positioning; the returned bitmap offsets already include the shift.
  GlyphBitmap RasterizeGlyphOnFace(uint32_t face, uint32_t glyph, float pixel_size,
                                   float shift_x = 0.0f, float shift_y = 0.0f,
                                   GlyphRasterMode mode = GlyphRasterMode::kAuto) const;
  std::shared_ptr<const GlyphBitmap> RasterizeGlyphOnFaceShared(
      uint32_t face, uint32_t glyph, float pixel_size, float shift_x = 0.0f, float shift_y = 0.0f,
      GlyphRasterMode mode = GlyphRasterMode::kAuto, bool contrast = false) const;
  // Returns the vector outline for a shaped glyph id or, when `by_codepoint` is
  // true, for a Unicode codepoint through the face-coverage fallback chain.
  // Coordinates are physical pixels relative to the pen/baseline origin.
  GlyphOutline OutlineGlyph(uint32_t face, uint32_t glyph, bool by_codepoint,
                            float pixel_size) const;
  float Advance(uint32_t codepoint, float pixel_size) const;
  float Kerning(uint32_t left, uint32_t right, float pixel_size) const;
  // Primary-face line-box metrics in layout units. `ascent` is the distance
  // above the baseline and `descent` the positive distance below it.
  float Ascent(float pixel_size) const;
  float Descent(float pixel_size) const;
  std::vector<ShapedGlyph> Shape(std::string_view utf8, float pixel_size) const;
  // Unicode bidi reordering, ICU line breaking, optional ellipsis, and
  // per-face HarfBuzz shaping. Safe to call when ICU or HarfBuzz are absent;
  // the result then degrades to logical order and codepoint metrics.
  TextLayout LayoutText(std::string_view utf8, const TextLayoutOptions& options) const;
  // Shared cached layout for hot render/measure callers that only read lines
  // and metrics; avoids copying every TextLine/TextGlyph vector per draw.
  std::shared_ptr<const TextLayout> LayoutTextShared(std::string_view utf8,
                                                     const TextLayoutOptions& options) const;
  TextLayoutMetrics MeasureText(std::string_view utf8, const TextLayoutOptions& options) const;

 private:
  Font(std::vector<uint8_t> data, const std::vector<std::string>& fallback_paths);
  TextLayout BuildTextLayout(std::string_view utf8, const TextLayoutOptions& options) const;
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace wenyi
