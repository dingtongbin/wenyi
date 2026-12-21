// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "text/font.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <list>
#include <mutex>
#include <numeric>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#if defined(WY_HAVE_FREETYPE)
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_LCD_FILTER_H
#include FT_SFNT_NAMES_H
#include FT_TRUETYPE_TABLES_H
#endif

#if defined(WY_HAVE_HARFBUZZ)
#include <hb.h>
#endif

#include "platform/dynamic_library.h"
#include "text/font_data.h"
#include "text/font_style.h"

namespace wenyi {

bool ReadFontFileBytes(const std::string& path, std::vector<uint8_t>* out) {
  if (out == nullptr) {
    return false;
  }
  std::FILE* file = std::fopen(path.c_str(), "rb");
  if (file == nullptr) {
    return false;
  }
  if (std::fseek(file, 0, SEEK_END) != 0) {
    std::fclose(file);
    return false;
  }
  const long length = std::ftell(file);
  if (length <= 0 || static_cast<unsigned long>(length) > (64ul << 20)) {
    std::fclose(file);
    return false;
  }
  if (std::fseek(file, 0, SEEK_SET) != 0) {
    std::fclose(file);
    return false;
  }
  std::vector<uint8_t> data(static_cast<size_t>(length));
  const size_t read = std::fread(data.data(), 1, data.size(), file);
  std::fclose(file);
  if (read != data.size()) {
    return false;
  }
  *out = std::move(data);
  return true;
}

bool ReadFontFileStyleInfo(const std::string& path, FontStyleInfo* out) {
  if (out == nullptr) {
    return false;
  }
  std::vector<uint8_t> data;
  return ReadFontFileBytes(path, &data) && ReadSfntStyleInfo(data.data(), data.size(), out);
}

#if defined(WY_HAVE_FREETYPE)
struct FreeTypeApi {
  using Init = FT_Error (*)(FT_Library*);
  using NewMemoryFace = FT_Error (*)(FT_Library, const FT_Byte*, FT_Long, FT_Long, FT_Face*);
  using NewFace = FT_Error (*)(FT_Library, const char*, FT_Long, FT_Face*);
  using DoneFace = FT_Error (*)(FT_Face);
  using DoneFreeType = FT_Error (*)(FT_Library);
  using SetPixelSizes = FT_Error (*)(FT_Face, FT_UInt, FT_UInt);
  using GetCharIndex = FT_UInt (*)(FT_Face, FT_ULong);
  using LoadGlyph = FT_Error (*)(FT_Face, FT_UInt, FT_Int32);
  using RenderGlyph = FT_Error (*)(FT_GlyphSlot, FT_Render_Mode);
  using SetLcdFilter = FT_Error (*)(FT_Library, FT_LcdFilter);
  using GetKerning = FT_Error (*)(FT_Face, FT_UInt, FT_UInt, FT_UInt, FT_Vector*);
  using SetTransform = void (*)(FT_Face, const FT_Matrix*, const FT_Vector*);
  using OutlineDecompose = FT_Error (*)(FT_Outline*, const FT_Outline_Funcs*, void*);
  using GetSfntTable = void* (*)(FT_Face, FT_Sfnt_Tag);
  using GetSfntNameCount = FT_UInt (*)(FT_Face);
  using GetSfntName = FT_Error (*)(FT_Face, FT_UInt, FT_SfntName*);

  Init init = nullptr;
  NewMemoryFace new_memory_face = nullptr;
  NewFace new_face = nullptr;
  DoneFace done_face = nullptr;
  DoneFreeType done_free_type = nullptr;
  SetPixelSizes set_pixel_sizes = nullptr;
  GetCharIndex get_char_index = nullptr;
  LoadGlyph load_glyph = nullptr;
  RenderGlyph render_glyph = nullptr;
  SetLcdFilter set_lcd_filter = nullptr;
  GetKerning get_kerning = nullptr;
  SetTransform set_transform = nullptr;
  OutlineDecompose outline_decompose = nullptr;
  GetSfntTable get_sfnt_table = nullptr;
  GetSfntNameCount get_sfnt_name_count = nullptr;
  GetSfntName get_sfnt_name = nullptr;
};

const FreeTypeApi* LoadFreeType() {
  static FreeTypeApi api;
  static bool attempted = false;
  static bool available = false;
  if (attempted) {
    return available ? &api : nullptr;
  }
  attempted = true;
  const char* names[] = {"libfreetype-6.dll", "freetype.dll", "libfreetype.so.6", "libfreetype.so",
                         "libfreetype.6.dylib"};
  void* module = platform::OpenDynamicLibrary(names, 5);
  if (module != nullptr) {
    api.init =
        reinterpret_cast<FreeTypeApi::Init>(platform::LoadSymbol(module, "FT_Init_FreeType"));
    api.new_memory_face = reinterpret_cast<FreeTypeApi::NewMemoryFace>(
        platform::LoadSymbol(module, "FT_New_Memory_Face"));
    api.new_face =
        reinterpret_cast<FreeTypeApi::NewFace>(platform::LoadSymbol(module, "FT_New_Face"));
    api.done_face =
        reinterpret_cast<FreeTypeApi::DoneFace>(platform::LoadSymbol(module, "FT_Done_Face"));
    api.done_free_type = reinterpret_cast<FreeTypeApi::DoneFreeType>(
        platform::LoadSymbol(module, "FT_Done_FreeType"));
    api.set_pixel_sizes = reinterpret_cast<FreeTypeApi::SetPixelSizes>(
        platform::LoadSymbol(module, "FT_Set_Pixel_Sizes"));
    api.get_char_index = reinterpret_cast<FreeTypeApi::GetCharIndex>(
        platform::LoadSymbol(module, "FT_Get_Char_Index"));
    api.load_glyph =
        reinterpret_cast<FreeTypeApi::LoadGlyph>(platform::LoadSymbol(module, "FT_Load_Glyph"));
    api.render_glyph =
        reinterpret_cast<FreeTypeApi::RenderGlyph>(platform::LoadSymbol(module, "FT_Render_Glyph"));
    api.set_lcd_filter = reinterpret_cast<FreeTypeApi::SetLcdFilter>(
        platform::LoadSymbol(module, "FT_Library_SetLcdFilter"));
    api.get_kerning =
        reinterpret_cast<FreeTypeApi::GetKerning>(platform::LoadSymbol(module, "FT_Get_Kerning"));
    api.set_transform = reinterpret_cast<FreeTypeApi::SetTransform>(
        platform::LoadSymbol(module, "FT_Set_Transform"));
    api.outline_decompose = reinterpret_cast<FreeTypeApi::OutlineDecompose>(
        platform::LoadSymbol(module, "FT_Outline_Decompose"));
    api.get_sfnt_table = reinterpret_cast<FreeTypeApi::GetSfntTable>(
        platform::LoadSymbol(module, "FT_Get_Sfnt_Table"));
    api.get_sfnt_name_count = reinterpret_cast<FreeTypeApi::GetSfntNameCount>(
        platform::LoadSymbol(module, "FT_Get_Sfnt_Name_Count"));
    api.get_sfnt_name = reinterpret_cast<FreeTypeApi::GetSfntName>(
        platform::LoadSymbol(module, "FT_Get_Sfnt_Name"));
    available = api.init != nullptr && api.new_memory_face != nullptr && api.done_face != nullptr &&
                api.done_free_type != nullptr && api.set_pixel_sizes != nullptr &&
                api.get_char_index != nullptr && api.load_glyph != nullptr &&
                api.render_glyph != nullptr;
  }
  return available ? &api : nullptr;
}
#endif

#if defined(WY_HAVE_FREETYPE)
struct OutlineBuilder {
  GlyphOutline* outline = nullptr;
};

void AppendOutlineMove(const FT_Vector* to, OutlineBuilder* builder) {
  GlyphOutlineVerb verb;
  verb.kind = GlyphOutlineKind::kMoveTo;
  verb.values[0] = static_cast<float>(to->x) / 64.0f;
  verb.values[1] = -static_cast<float>(to->y) / 64.0f;
  builder->outline->verbs.push_back(verb);
}

void AppendOutlineLine(const FT_Vector* to, OutlineBuilder* builder) {
  GlyphOutlineVerb verb;
  verb.kind = GlyphOutlineKind::kLineTo;
  verb.values[0] = static_cast<float>(to->x) / 64.0f;
  verb.values[1] = -static_cast<float>(to->y) / 64.0f;
  builder->outline->verbs.push_back(verb);
}

void AppendOutlineQuad(const FT_Vector* control, const FT_Vector* to, OutlineBuilder* builder) {
  GlyphOutlineVerb verb;
  verb.kind = GlyphOutlineKind::kQuadTo;
  verb.values[0] = static_cast<float>(control->x) / 64.0f;
  verb.values[1] = -static_cast<float>(control->y) / 64.0f;
  verb.values[2] = static_cast<float>(to->x) / 64.0f;
  verb.values[3] = -static_cast<float>(to->y) / 64.0f;
  builder->outline->verbs.push_back(verb);
}

void AppendOutlineCubic(const FT_Vector* control1, const FT_Vector* control2, const FT_Vector* to,
                        OutlineBuilder* builder) {
  GlyphOutlineVerb verb;
  verb.kind = GlyphOutlineKind::kCubicTo;
  verb.values[0] = static_cast<float>(control1->x) / 64.0f;
  verb.values[1] = -static_cast<float>(control1->y) / 64.0f;
  verb.values[2] = static_cast<float>(control2->x) / 64.0f;
  verb.values[3] = -static_cast<float>(control2->y) / 64.0f;
  verb.values[4] = static_cast<float>(to->x) / 64.0f;
  verb.values[5] = -static_cast<float>(to->y) / 64.0f;
  builder->outline->verbs.push_back(verb);
}

int OutlineMoveTo(const FT_Vector* to, void* user) {
  AppendOutlineMove(to, static_cast<OutlineBuilder*>(user));
  return 0;
}

int OutlineLineTo(const FT_Vector* to, void* user) {
  AppendOutlineLine(to, static_cast<OutlineBuilder*>(user));
  return 0;
}

int OutlineConicTo(const FT_Vector* control, const FT_Vector* to, void* user) {
  AppendOutlineQuad(control, to, static_cast<OutlineBuilder*>(user));
  return 0;
}

int OutlineCubicTo(const FT_Vector* control1, const FT_Vector* control2, const FT_Vector* to,
                   void* user) {
  AppendOutlineCubic(control1, control2, to, static_cast<OutlineBuilder*>(user));
  return 0;
}

void ApplySubpixelTransform(FT_Face face, const FreeTypeApi* api, float shift_x, float shift_y) {
  if (api == nullptr || api->set_transform == nullptr) {
    return;
  }
  if (std::fabs(shift_x) < 0.001f && std::fabs(shift_y) < 0.001f) {
    api->set_transform(face, nullptr, nullptr);
    return;
  }
  FT_Vector delta = {};
  delta.x = static_cast<FT_Pos>(std::lround(shift_x * 64.0f));
  delta.y = static_cast<FT_Pos>(std::lround(shift_y * 64.0f));
  api->set_transform(face, nullptr, &delta);
}

bool UseLcdCoverage(float pixel_size, GlyphRasterMode mode) {
#if defined(_WIN32)
  // LCD coverage is only valid when the framebuffer is presented 1:1 on an
  // RGB-striped display. High-DPI and atlas/composited output use grayscale.
  return mode == GlyphRasterMode::kAuto && pixel_size <= 48.0f;
#else
  (void)pixel_size;
  (void)mode;
  return false;
#endif
}

FT_Int32 CoverageLoadFlags(bool lcd, bool small_text) {
  if (lcd) {
    return FT_LOAD_DEFAULT | FT_LOAD_TARGET_LCD | FT_LOAD_FORCE_AUTOHINT;
  }
  if (small_text) {
    // Full auto-hinting plus grayscale coverage. A fractional outline
    // transform is applied after hinting, so hinting and subpixel translation
    // coexist.
    return FT_LOAD_DEFAULT | FT_LOAD_TARGET_NORMAL | FT_LOAD_FORCE_AUTOHINT;
  }
  // Large text keeps the font's native hinting (often none) instead of being
  // reshaped by the auto-hinter.
  return FT_LOAD_DEFAULT | FT_LOAD_TARGET_NORMAL;
}

// Sets the active pixel size only when it differs from the face's current
// size. Raster loops and shaping repeatedly query the same size on one face;
// FreeType size requests recompute scaled metrics and are not free.
bool EnsurePixelSize(const FreeTypeApi* api, FT_Face face, int pixel_size) {
  if (api == nullptr || face == nullptr || api->set_pixel_sizes == nullptr) {
    return false;
  }
  if (FT_IS_SCALABLE(face) && face->size != nullptr && pixel_size >= 0 && pixel_size <= 65535 &&
      face->size->metrics.x_ppem == static_cast<FT_UShort>(pixel_size) &&
      face->size->metrics.y_ppem == static_cast<FT_UShort>(pixel_size)) {
    return true;
  }
  return api->set_pixel_sizes(face, 0, static_cast<FT_UInt>(pixel_size)) == 0;
}

void CopyFreeTypeBitmap(const FT_Bitmap& bitmap, GlyphBitmap* glyph) {
  const size_t row_bytes =
      static_cast<size_t>(glyph->width) * static_cast<size_t>(std::max(1, glyph->channels));
  glyph->pixels.resize(row_bytes * static_cast<size_t>(glyph->height));
  if (bitmap.pitch == static_cast<int>(row_bytes)) {
    std::memcpy(glyph->pixels.data(), bitmap.buffer, row_bytes * glyph->height);
    return;
  }
  for (int y = 0; y < glyph->height; ++y) {
    const unsigned char* row =
        bitmap.buffer + static_cast<ptrdiff_t>(y) * static_cast<ptrdiff_t>(bitmap.pitch);
    std::memcpy(glyph->pixels.data() + static_cast<size_t>(y) * row_bytes, row, row_bytes);
  }
}

// Reads the same OpenType style metadata as ReadSfntStyleInfo through
// FreeType's already-open face so opening fallback faces does not require
// reading whole font files into memory.
FontStyleInfo FreeTypeFaceStyleInfo(const FreeTypeApi* api, FT_Face face) {
  FontStyleInfo info;
  bool weight_known = false;
  bool fs_italic = false;
  bool fs_oblique = false;
  bool fs_bold = false;
  bool mac_italic = false;
  bool mac_bold = false;
  bool post_slanted = false;
  if (api != nullptr && face != nullptr && api->get_sfnt_name_count != nullptr &&
      api->get_sfnt_name != nullptr) {
    const FT_UInt name_count = api->get_sfnt_name_count(face);
    int best_rank = -1;
    for (FT_UInt index = 0; index < name_count; ++index) {
      FT_SfntName name = {};
      if (api->get_sfnt_name(face, index, &name) != 0 || name.string == nullptr) {
        continue;
      }
      const int rank = font_style_detail::FontNameRank(
          static_cast<uint16_t>(name.name_id), static_cast<uint16_t>(name.platform_id),
          static_cast<uint16_t>(name.encoding_id), static_cast<uint16_t>(name.language_id));
      if (rank <= best_rank) {
        continue;
      }
      std::string family;
      if (!font_style_detail::DecodeSfntNameString(
              name.string, name.string_len, static_cast<uint16_t>(name.platform_id),
              static_cast<uint16_t>(name.encoding_id), &family)) {
        continue;
      }
      font_style_detail::TrimFamilyName(&family);
      if (family.empty()) {
        continue;
      }
      info.family = std::move(family);
      best_rank = rank;
    }
  }
  if (info.family.empty() && face != nullptr && face->family_name != nullptr) {
    info.family = face->family_name;
    font_style_detail::TrimFamilyName(&info.family);
  }
  if (api != nullptr && face != nullptr && api->get_sfnt_table != nullptr) {
    if (const TT_OS2* os2 = static_cast<const TT_OS2*>(api->get_sfnt_table(face, FT_SFNT_OS2))) {
      const uint16_t weight = static_cast<uint16_t>(os2->usWeightClass);
      if (weight >= 1 && weight <= 1000) {
        info.weight = weight;
        weight_known = true;
      }
      const uint16_t selection = static_cast<uint16_t>(os2->fsSelection);
      fs_italic = (selection & 0x0001u) != 0;
      fs_bold = (selection & 0x0020u) != 0;
      fs_oblique = (selection & 0x0200u) != 0;
    }
    if (const TT_Header* head =
            static_cast<const TT_Header*>(api->get_sfnt_table(face, FT_SFNT_HEAD))) {
      mac_bold = (head->Mac_Style & 0x0001) != 0;
      mac_italic = (head->Mac_Style & 0x0002) != 0;
    }
    if (const TT_Postscript* post =
            static_cast<const TT_Postscript*>(api->get_sfnt_table(face, FT_SFNT_POST))) {
      post_slanted = post->italicAngle != 0;
    }
  }
  const bool face_bold =
      face != nullptr && (face->style_flags & static_cast<FT_Int32>(FT_STYLE_FLAG_BOLD)) != 0;
  const bool face_italic =
      face != nullptr && (face->style_flags & static_cast<FT_Int32>(FT_STYLE_FLAG_ITALIC)) != 0;
  if (!weight_known && (fs_bold || mac_bold || face_bold)) {
    info.weight = 700;
  }
  if (fs_oblique && !fs_italic) {
    info.oblique = true;
  } else if (fs_italic || mac_italic || post_slanted || face_italic) {
    info.italic = true;
  }
  return info;
}

#endif

// Quarter-pixel shifts are cached; arbitrary shifts fall back to a direct
// rasterization. Renderers quantize phases to 1/4 before calling this API.
// This helper is also needed by the stb-only MSVC path where FreeType is off.
bool CacheableShift(float shift_x, float shift_y, int* phase_x) {
  if (std::fabs(shift_y) >= 0.001f) {
    return false;
  }
  // Renderers pass a quarter-pixel phase in [0, 0.75]. Larger translations
  // change the bitmap origin, so they must not alias the phase-0 entry.
  if (shift_x < -0.001f || shift_x > 0.7501f) {
    return false;
  }
  const float quarter = shift_x * 4.0f;
  const float rounded = std::round(quarter);
  if (std::fabs(quarter - rounded) >= 0.01f) {
    return false;
  }
  *phase_x = static_cast<int>(rounded) & 3;
  return true;
}

template <typename T>
T HbSymbol(void* module, const char* name) {
  return reinterpret_cast<T>(platform::LoadSymbol(module, name));
}

#if defined(WY_HAVE_HARFBUZZ)
struct HarfBuzzApi {
  using BlobCreate = hb_blob_t* (*)(const char*, unsigned int, hb_memory_mode_t, void*,
                                    hb_destroy_func_t);
  using BlobDestroy = void (*)(hb_blob_t*);
  using FaceCreate = hb_face_t* (*)(hb_blob_t*, unsigned int);
  using FaceDestroy = void (*)(hb_face_t*);
  using FontCreate = hb_font_t* (*)(hb_face_t*);
  using FontDestroy = void (*)(hb_font_t*);
  using FontSetScale = void (*)(hb_font_t*, int, int);
  using FontSetPpem = void (*)(hb_font_t*, unsigned int, unsigned int);
  using BufferCreate = hb_buffer_t* (*)();
  using BufferDestroy = void (*)(hb_buffer_t*);
  using BufferAddUtf8 = void (*)(hb_buffer_t*, const char*, int, unsigned int, int);
  using BufferGuess = void (*)(hb_buffer_t*);
  using BufferSetDirection = void (*)(hb_buffer_t*, int);
  using Shape = void (*)(hb_font_t*, hb_buffer_t*, const hb_feature_t*, unsigned int);
  using BufferLength = unsigned int (*)(const hb_buffer_t*);
  using BufferInfos = hb_glyph_info_t* (*)(hb_buffer_t*, unsigned int*);
  using BufferPositions = hb_glyph_position_t* (*)(hb_buffer_t*, unsigned int*);

  BlobCreate blob_create = nullptr;
  BlobDestroy blob_destroy = nullptr;
  FaceCreate face_create = nullptr;
  FaceDestroy face_destroy = nullptr;
  FontCreate font_create = nullptr;
  FontDestroy font_destroy = nullptr;
  FontSetScale font_set_scale = nullptr;
  FontSetPpem font_set_ppem = nullptr;
  BufferCreate buffer_create = nullptr;
  BufferDestroy buffer_destroy = nullptr;
  BufferAddUtf8 buffer_add_utf8 = nullptr;
  BufferGuess buffer_guess = nullptr;
  BufferSetDirection buffer_set_direction = nullptr;
  Shape shape = nullptr;
  BufferLength buffer_length = nullptr;
  BufferInfos buffer_infos = nullptr;
  BufferPositions buffer_positions = nullptr;
};

const HarfBuzzApi* LoadHarfBuzz() {
  static HarfBuzzApi api;
  static bool attempted = false;
  static bool available = false;
  if (attempted) {
    return available ? &api : nullptr;
  }
  attempted = true;
  const char* names[] = {"libharfbuzz-0.dll", "harfbuzz.dll", "libharfbuzz.so.0", "libharfbuzz.so",
                         "libharfbuzz.0.dylib"};
  void* module = platform::OpenDynamicLibrary(names, 5);
  if (module != nullptr) {
    api.blob_create = HbSymbol<HarfBuzzApi::BlobCreate>(module, "hb_blob_create");
    api.blob_destroy = HbSymbol<HarfBuzzApi::BlobDestroy>(module, "hb_blob_destroy");
    api.face_create = HbSymbol<HarfBuzzApi::FaceCreate>(module, "hb_face_create");
    api.face_destroy = HbSymbol<HarfBuzzApi::FaceDestroy>(module, "hb_face_destroy");
    api.font_create = HbSymbol<HarfBuzzApi::FontCreate>(module, "hb_font_create");
    api.font_destroy = HbSymbol<HarfBuzzApi::FontDestroy>(module, "hb_font_destroy");
    api.font_set_scale = HbSymbol<HarfBuzzApi::FontSetScale>(module, "hb_font_set_scale");
    api.font_set_ppem = HbSymbol<HarfBuzzApi::FontSetPpem>(module, "hb_font_set_ppem");
    api.buffer_create = HbSymbol<HarfBuzzApi::BufferCreate>(module, "hb_buffer_create");
    api.buffer_destroy = HbSymbol<HarfBuzzApi::BufferDestroy>(module, "hb_buffer_destroy");
    api.buffer_add_utf8 = HbSymbol<HarfBuzzApi::BufferAddUtf8>(module, "hb_buffer_add_utf8");
    api.buffer_guess =
        HbSymbol<HarfBuzzApi::BufferGuess>(module, "hb_buffer_guess_segment_properties");
    api.buffer_set_direction =
        HbSymbol<HarfBuzzApi::BufferSetDirection>(module, "hb_buffer_set_direction");
    api.shape = HbSymbol<HarfBuzzApi::Shape>(module, "hb_shape");
    api.buffer_length = HbSymbol<HarfBuzzApi::BufferLength>(module, "hb_buffer_get_length");
    api.buffer_infos = HbSymbol<HarfBuzzApi::BufferInfos>(module, "hb_buffer_get_glyph_infos");
    api.buffer_positions =
        HbSymbol<HarfBuzzApi::BufferPositions>(module, "hb_buffer_get_glyph_positions");
    available =
        api.blob_create != nullptr && api.blob_destroy != nullptr && api.face_create != nullptr &&
        api.face_destroy != nullptr && api.font_create != nullptr && api.font_destroy != nullptr &&
        api.font_set_scale != nullptr && api.buffer_create != nullptr &&
        api.buffer_destroy != nullptr && api.buffer_add_utf8 != nullptr &&
        api.buffer_guess != nullptr && api.shape != nullptr && api.buffer_length != nullptr &&
        api.buffer_infos != nullptr && api.buffer_positions != nullptr;
  }
  return available ? &api : nullptr;
}
#endif

// ICU is loaded dynamically so the CMake target and public headers stay free of
// an ICU dependency. Windows 10 1703+ ships an unrenamed ICU in icu.dll; other
// platforms usually ship libicuuc with the same plain C symbols when built
// without symbol renaming. Versioned builds with renamed symbols are not
// loaded, and the text layer then degrades to its no-ICU fallback.
struct IcuApi {
  using BidiOpen = void* (*)();
  using BidiClose = void (*)(void*);
  using BidiSetPara = void (*)(void*, const uint16_t*, int32_t, uint8_t, uint8_t*, int32_t*);
  using BidiGetLevels = const uint8_t* (*)(const void*, int32_t*);
  using BidiGetParaLevel = uint8_t (*)(const void*);
  using BreakOpen = void* (*)(int32_t, const char*, const uint16_t*, int32_t, int32_t*);
  using BreakSetText = void (*)(void*, const uint16_t*, int32_t, int32_t*);
  using BreakFirst = int32_t (*)(void*);
  using BreakNext = int32_t (*)(void*);
  using BreakClose = void (*)(void*);
  using GetVersion = void (*)(uint8_t*);

  BidiOpen bidi_open = nullptr;
  BidiClose bidi_close = nullptr;
  BidiSetPara bidi_set_para = nullptr;
  BidiGetLevels bidi_get_levels = nullptr;
  BidiGetParaLevel bidi_get_para_level = nullptr;
  BreakOpen break_open = nullptr;
  BreakSetText break_set_text = nullptr;
  BreakFirst break_first = nullptr;
  BreakNext break_next = nullptr;
  BreakClose break_close = nullptr;
  GetVersion get_version = nullptr;
};

constexpr int32_t kIcuSuccess = 0;
constexpr uint8_t kIcuDefaultLtr = 0xfe;
constexpr int32_t kIcuBreakCharacter = 0;
constexpr int32_t kIcuBreakLine = 2;

const char* g_icu_library_name = "";
char g_icu_version[16] = {};

// Distributions that build ICU with symbol renaming export every C entry point
// as `name_NN` rather than `name`; the plain symbol probe first preserves the
// existing binding and the version suffix probe enables the full bidi and line
// breaking pipeline on those builds.
template <typename T>
T IcuSymbol(void* module, const char* name) {
  void* symbol = platform::LoadSymbol(module, name);
  if (symbol == nullptr) {
    static constexpr const char* kSymbolVersions[] = {
        "80", "79", "78", "77", "76", "75", "74", "73", "72", "71", "70",
        "69", "68", "67", "66", "65", "64", "63", "62", "61", "60",
    };
    for (const char* version : kSymbolVersions) {
      std::string versioned(name);
      versioned.push_back('_');
      versioned += version;
      symbol = platform::LoadSymbol(module, versioned.c_str());
      if (symbol != nullptr) {
        break;
      }
    }
  }
  return reinterpret_cast<T>(symbol);
}

const IcuApi* LoadIcu() {
  static IcuApi api;
  static bool attempted = false;
  static bool available = false;
  if (attempted) {
    return available ? &api : nullptr;
  }
  attempted = true;
#if defined(_WIN32)
  const char* names[] = {"icu.dll",     "icuuc.dll",   "icuuc78.dll", "icuuc76.dll", "icuuc74.dll",
                         "icuuc72.dll", "icuuc70.dll", "icuuc68.dll", "icuuc66.dll"};
#else
  const char* names[] = {"libicuuc.so",      "libicuuc.so.78",    "libicuuc.so.76",
                         "libicuuc.so.74",   "libicuuc.so.72",    "libicuuc.so.70",
                         "libicuuc.dylib",   "libicuuc.78.dylib", "libicuuc.76.dylib",
                         "libicuuc.74.dylib"};
#endif
  void* module = nullptr;
  const char* loaded_name = "";
  for (const char* name : names) {
    module = platform::OpenDynamicLibrary(&name, 1);
    if (module != nullptr) {
      loaded_name = name;
      break;
    }
  }
  if (module != nullptr) {
    api.bidi_open = IcuSymbol<IcuApi::BidiOpen>(module, "ubidi_open");
    api.bidi_close = IcuSymbol<IcuApi::BidiClose>(module, "ubidi_close");
    api.bidi_set_para = IcuSymbol<IcuApi::BidiSetPara>(module, "ubidi_setPara");
    api.bidi_get_levels = IcuSymbol<IcuApi::BidiGetLevels>(module, "ubidi_getLevels");
    api.bidi_get_para_level = IcuSymbol<IcuApi::BidiGetParaLevel>(module, "ubidi_getParaLevel");
    api.break_open = IcuSymbol<IcuApi::BreakOpen>(module, "ubrk_open");
    api.break_set_text = IcuSymbol<IcuApi::BreakSetText>(module, "ubrk_setText");
    api.break_first = IcuSymbol<IcuApi::BreakFirst>(module, "ubrk_first");
    api.break_next = IcuSymbol<IcuApi::BreakNext>(module, "ubrk_next");
    api.break_close = IcuSymbol<IcuApi::BreakClose>(module, "ubrk_close");
    api.get_version = IcuSymbol<IcuApi::GetVersion>(module, "u_getVersion");
    available = api.bidi_open != nullptr && api.bidi_close != nullptr &&
                api.bidi_set_para != nullptr && api.bidi_get_levels != nullptr &&
                api.bidi_get_para_level != nullptr && api.break_open != nullptr &&
                api.break_first != nullptr && api.break_next != nullptr &&
                api.break_close != nullptr;
  }
  if (available) {
    g_icu_library_name = loaded_name;
    if (api.get_version != nullptr) {
      uint8_t version[4] = {};
      api.get_version(version);
      std::snprintf(g_icu_version, sizeof(g_icu_version), "%u.%u.%u.%u",
                    static_cast<unsigned>(version[0]), static_cast<unsigned>(version[1]),
                    static_cast<unsigned>(version[2]), static_cast<unsigned>(version[3]));
    }
  }
  return available ? &api : nullptr;
}

bool IcuTextAvailable() { return LoadIcu() != nullptr; }

const char* IcuVersionString() { return IcuTextAvailable() ? g_icu_version : ""; }

const char* IcuLibraryName() { return IcuTextAvailable() ? g_icu_library_name : ""; }

uint8_t ApplyTextContrast(uint8_t coverage) {
  static const std::array<uint8_t, 256> table = [] {
    std::array<uint8_t, 256> entries = {};
    for (size_t index = 0; index < entries.size(); ++index) {
      const float value = static_cast<float>(index) / 255.0f;
      entries[index] = static_cast<uint8_t>(std::lround(std::pow(value, 0.86f) * 255.0f));
    }
    return entries;
  }();
  return table[coverage];
}

namespace {

constexpr float kTextEpsilon = 0.0001f;

struct Utf8Codepoint {
  size_t begin = 0;
  size_t end = 0;
  uint32_t value = 0;
};

std::vector<Utf8Codepoint> DecodeUtf8Codepoints(std::string_view text) {
  std::vector<Utf8Codepoint> result;
  result.reserve(text.size());
  size_t index = 0;
  while (index < text.size()) {
    const size_t begin = index;
    const unsigned char first = static_cast<unsigned char>(text[index]);
    uint32_t value = 0xfffd;
    size_t length = 1;
    if (first < 0x80u) {
      value = first;
    } else if ((first & 0xe0u) == 0xc0u) {
      length = 2;
      value = first & 0x1fu;
    } else if ((first & 0xf0u) == 0xe0u) {
      length = 3;
      value = first & 0x0fu;
    } else if ((first & 0xf8u) == 0xf0u) {
      length = 4;
      value = first & 0x07u;
    }
    if (length > 1) {
      if (begin + length > text.size()) {
        length = 1;
        value = 0xfffd;
      } else {
        bool valid = true;
        for (size_t offset = 1; offset < length; ++offset) {
          const unsigned char next = static_cast<unsigned char>(text[begin + offset]);
          if ((next & 0xc0u) != 0x80u) {
            valid = false;
            break;
          }
          value = (value << 6) | (next & 0x3fu);
        }
        if (!valid) {
          length = 1;
          value = 0xfffd;
        }
      }
    }
    index += length;
    result.push_back(Utf8Codepoint{begin, index, value});
  }
  return result;
}

// Decodes one UTF-8 sequence starting at `index` using the same replacement
// rules as DecodeUtf8Codepoints. Used for rare per-glyph cluster checks without
// allocating a full codepoint vector for every shaped segment.
uint32_t DecodeUtf8CodepointAt(std::string_view text, size_t index) {
  if (index >= text.size()) {
    return 0xffffffffu;
  }
  const unsigned char first = static_cast<unsigned char>(text[index]);
  if (first < 0x80u) {
    return first;
  }
  size_t length = 0;
  uint32_t value = 0;
  if ((first & 0xe0u) == 0xc0u) {
    length = 2;
    value = first & 0x1fu;
  } else if ((first & 0xf0u) == 0xe0u) {
    length = 3;
    value = first & 0x0fu;
  } else if ((first & 0xf8u) == 0xf0u) {
    length = 4;
    value = first & 0x07u;
  } else {
    return 0xfffd;
  }
  if (index + length > text.size()) {
    return 0xfffd;
  }
  for (size_t offset = 1; offset < length; ++offset) {
    const unsigned char next = static_cast<unsigned char>(text[index + offset]);
    if ((next & 0xc0u) != 0x80u) {
      return 0xfffd;
    }
    value = (value << 6) | (next & 0x3fu);
  }
  return value;
}

bool IsAsciiText(std::string_view text) {
  for (const char ch : text) {
    if (static_cast<unsigned char>(ch) >= 0x80u) {
      return false;
    }
  }
  return true;
}

// UTF-16 view of UTF-8 text plus a byte-offset map for every code unit, so
// ICU indices can be translated back to the original UTF-8 byte offsets.
struct Utf16Text {
  std::vector<uint16_t> units;
  std::vector<size_t> byte_of_unit;
  std::vector<size_t> unit_of_codepoint;
  // When true, every UTF-16 unit maps to the byte at the same index.
  bool ascii = false;
};

Utf16Text BuildAsciiUtf16(std::string_view text) {
  Utf16Text utf16;
  utf16.ascii = true;
  utf16.units.resize(text.size());
  for (size_t index = 0; index < text.size(); ++index) {
    utf16.units[index] = static_cast<uint16_t>(static_cast<unsigned char>(text[index]));
  }
  return utf16;
}

Utf16Text BuildUtf16(const std::vector<Utf8Codepoint>& codepoints, size_t text_size) {
  Utf16Text text;
  text.units.reserve(codepoints.size() + 8);
  text.byte_of_unit.reserve(codepoints.size() + 8);
  text.unit_of_codepoint.reserve(codepoints.size() + 1);
  for (const Utf8Codepoint& codepoint : codepoints) {
    text.unit_of_codepoint.push_back(text.units.size());
    const uint32_t value = codepoint.value;
    if (value <= 0xffffu) {
      text.units.push_back(static_cast<uint16_t>(value));
      text.byte_of_unit.push_back(codepoint.begin);
    } else {
      const uint32_t adjusted = value - 0x10000u;
      text.units.push_back(static_cast<uint16_t>(0xd800u + (adjusted >> 10)));
      text.byte_of_unit.push_back(codepoint.begin);
      text.units.push_back(static_cast<uint16_t>(0xdc00u + (adjusted & 0x3ffu)));
      text.byte_of_unit.push_back(codepoint.begin);
    }
  }
  text.byte_of_unit.push_back(text_size);
  text.unit_of_codepoint.push_back(text.units.size());
  return text;
}

struct BidiResult {
  std::vector<uint8_t> levels;
  uint8_t para_level = 0;
};

BidiResult ComputeBidi(const IcuApi* icu, const Utf16Text& utf16, size_t codepoint_count,
                       bool explicit_level, uint8_t para_level) {
  BidiResult result;
  result.levels.assign(codepoint_count, 0);
  result.para_level = explicit_level ? para_level : 0;
  if (icu == nullptr || codepoint_count == 0 ||
      utf16.units.size() > static_cast<size_t>(std::numeric_limits<int32_t>::max())) {
    return result;
  }
  void* bidi = icu->bidi_open();
  if (bidi == nullptr) {
    return result;
  }
  int32_t status = kIcuSuccess;
  const uint8_t level = explicit_level ? para_level : kIcuDefaultLtr;
  icu->bidi_set_para(bidi, utf16.units.data(), static_cast<int32_t>(utf16.units.size()), level,
                     nullptr, &status);
  if (status <= kIcuSuccess) {
    int32_t levels_status = kIcuSuccess;
    const uint8_t* levels = icu->bidi_get_levels(bidi, &levels_status);
    if (levels != nullptr && levels_status <= kIcuSuccess) {
      for (size_t index = 0; index < codepoint_count; ++index) {
        result.levels[index] = levels[utf16.unit_of_codepoint[index]];
      }
      result.para_level = icu->bidi_get_para_level(bidi);
    }
  }
  icu->bidi_close(bidi);
  return result;
}

bool IsBidiWhitespace(uint32_t value) {
  return value == 0x0009u || value == 0x000bu || value == 0x000cu || value == 0x0020u ||
         value == 0x1680u || (value >= 0x2000u && value <= 0x200au) || value == 0x2028u ||
         value == 0x2029u || value == 0x205fu || value == 0x3000u;
}

bool IsTrimWhitespace(uint32_t value) {
  return value == 0x0009u || value == 0x000au || value == 0x000du || value == 0x0020u;
}

std::vector<size_t> CodepointBoundaries(const std::vector<Utf8Codepoint>& codepoints,
                                        size_t text_size) {
  std::vector<size_t> boundaries;
  boundaries.reserve(codepoints.size() + 1);
  boundaries.push_back(0);
  for (const Utf8Codepoint& codepoint : codepoints) {
    boundaries.push_back(codepoint.end);
  }
  if (boundaries.empty() || boundaries.back() != text_size) {
    boundaries.push_back(text_size);
  }
  return boundaries;
}

std::vector<size_t> CodepointBoundariesForText(const Utf16Text& utf16,
                                               const std::vector<Utf8Codepoint>& codepoints,
                                               size_t text_size) {
  if (utf16.ascii) {
    std::vector<size_t> boundaries;
    boundaries.reserve(text_size + 1);
    for (size_t index = 0; index <= text_size; ++index) {
      boundaries.push_back(index);
    }
    return boundaries;
  }
  return CodepointBoundaries(codepoints, text_size);
}

// An ICU break iterator keeps its rule data across `ubrk_setText` calls;
// reopening one per wrapped paragraph dominates line breaking for short runs.
// One pair is owned by the stack frame of BuildTextLayout so nested layout
// calls stay independent without per-thread destructor registration.
struct BreakIterators {
  const IcuApi* icu = nullptr;
  void* line = nullptr;
  void* character = nullptr;

  void Close() {
    if (icu == nullptr || icu->break_close == nullptr) {
      line = nullptr;
      character = nullptr;
      icu = nullptr;
      return;
    }
    if (line != nullptr) {
      icu->break_close(line);
    }
    if (character != nullptr) {
      icu->break_close(character);
    }
    line = nullptr;
    character = nullptr;
    icu = nullptr;
  }

  ~BreakIterators() { Close(); }
};

std::vector<size_t> BreakOpportunities(const IcuApi* icu, const Utf16Text& utf16,
                                       const std::vector<Utf8Codepoint>& codepoints,
                                       size_t text_size, bool characters, BreakIterators* reuse) {
  if (icu == nullptr || utf16.units.empty()) {
    return CodepointBoundariesForText(utf16, codepoints, text_size);
  }
  const int32_t unit_count = static_cast<int32_t>(utf16.units.size());
  const int32_t break_type = characters ? kIcuBreakCharacter : kIcuBreakLine;
  auto collect = [&](void* iterator) {
    std::vector<size_t> boundaries;
    boundaries.push_back(0);
    for (int32_t position = icu->break_first(iterator); position >= 0;
         position = icu->break_next(iterator)) {
      size_t byte = text_size;
      if (position >= 0) {
        const size_t unit = static_cast<size_t>(position);
        if (utf16.ascii) {
          byte = unit < text_size ? unit : text_size;
        } else {
          byte = unit < utf16.byte_of_unit.size() ? utf16.byte_of_unit[unit] : text_size;
        }
      }
      if (byte > text_size) {
        byte = text_size;
      }
      if (byte > boundaries.back()) {
        boundaries.push_back(byte);
      }
    }
    if (boundaries.empty() || boundaries.back() != text_size) {
      boundaries.push_back(text_size);
    }
    return boundaries;
  };
  if (icu->break_set_text == nullptr) {
    int32_t status = kIcuSuccess;
    void* iterator = icu->break_open(break_type, nullptr, utf16.units.data(), unit_count, &status);
    if (iterator == nullptr || status > kIcuSuccess) {
      if (iterator != nullptr) {
        icu->break_close(iterator);
      }
      return CodepointBoundariesForText(utf16, codepoints, text_size);
    }
    std::vector<size_t> boundaries = collect(iterator);
    icu->break_close(iterator);
    return boundaries;
  }
  if (reuse == nullptr) {
    int32_t status = kIcuSuccess;
    void* iterator = icu->break_open(break_type, nullptr, utf16.units.data(), unit_count, &status);
    if (iterator == nullptr || status > kIcuSuccess) {
      if (iterator != nullptr) {
        icu->break_close(iterator);
      }
      return CodepointBoundariesForText(utf16, codepoints, text_size);
    }
    std::vector<size_t> boundaries = collect(iterator);
    icu->break_close(iterator);
    return boundaries;
  }
  if (reuse->icu != nullptr && reuse->icu != icu) {
    reuse->Close();
  }
  reuse->icu = icu;
  void*& slot = characters ? reuse->character : reuse->line;
  if (slot == nullptr) {
    int32_t status = kIcuSuccess;
    void* iterator = icu->break_open(break_type, nullptr, utf16.units.data(), unit_count, &status);
    if (iterator == nullptr || status > kIcuSuccess) {
      if (iterator != nullptr) {
        icu->break_close(iterator);
      }
      return CodepointBoundariesForText(utf16, codepoints, text_size);
    }
    slot = iterator;
    return collect(slot);
  }
  int32_t status = kIcuSuccess;
  icu->break_set_text(slot, utf16.units.data(), unit_count, &status);
  if (status > kIcuSuccess) {
    icu->break_close(slot);
    slot = nullptr;
    return CodepointBoundariesForText(utf16, codepoints, text_size);
  }
  return collect(slot);
}

std::string_view TrimTrailingSpaces(std::string_view text) {
  size_t end = text.size();
  while (end > 0) {
    size_t begin = end - 1;
    if (static_cast<unsigned char>(text[begin]) >= 0x80u) {
      while (begin > 0 && (static_cast<unsigned char>(text[begin]) & 0xc0u) == 0x80u) {
        --begin;
      }
    }
    const std::vector<Utf8Codepoint> tail = DecodeUtf8Codepoints(text.substr(begin, end - begin));
    if (tail.empty() || !IsTrimWhitespace(tail.back().value)) {
      break;
    }
    end = begin;
  }
  return text.substr(0, end);
}

struct ShapedPiece {
  std::vector<TextGlyph> glyphs;
  // One flag per glyph when requested: nonzero when a HarfBuzz glyph starts a
  // cluster that is unsafe to break before (HB_GLYPH_FLAG_UNSAFE_TO_BREAK).
  std::vector<uint8_t> break_unsafe;
  uint8_t para_level = 0;
  bool rtl = false;
};

bool IsDefaultIgnorable(uint32_t value) {
  return value == 0x00adu || value == 0x061cu || value == 0x180eu || value == 0x200bu ||
         value == 0x200cu || value == 0x200du || value == 0x200eu || value == 0x200fu ||
         (value >= 0x202au && value <= 0x202eu) || value == 0x2060u || value == 0x2061u ||
         value == 0x2062u || value == 0x2063u || value == 0x2064u || value == 0xfeffu;
}

uint16_t ReadBigEndian16(const uint8_t* data) {
  return static_cast<uint16_t>((static_cast<uint16_t>(data[0]) << 8) | data[1]);
}

uint32_t ReadBigEndian32(const uint8_t* data) {
  return (static_cast<uint32_t>(data[0]) << 24) | (static_cast<uint32_t>(data[1]) << 16) |
         (static_cast<uint32_t>(data[2]) << 8) | static_cast<uint32_t>(data[3]);
}

// stb_truetype takes no buffer length and assumes the SFNT table directory and
// tables it reads are structurally valid. Validate the directory, required
// table extents, cmap encodings, and TrueType loca/glyf ranges before handing
// untrusted bytes to it.
bool ValidateSfntForStbtt(const std::vector<uint8_t>& font_data, int* out_offset) {
  if (out_offset == nullptr || font_data.empty()) {
    return false;
  }
  const uint8_t* data = font_data.data();
  const size_t size = font_data.size();
  const auto in_range = [size](uint64_t offset, uint64_t length) {
    return offset <= size && length <= size - offset;
  };
  if (!in_range(0, 12)) {
    return false;
  }
  uint32_t tag = ReadBigEndian32(data);
  uint64_t font_offset = 0;
  if (tag == 0x74746366u) {  // ttcf
    if (!in_range(0, 16)) {
      return false;
    }
    const uint32_t version = ReadBigEndian32(data + 4);
    if (version != 0x00010000u && version != 0x00020000u) {
      return false;
    }
    const uint32_t count = ReadBigEndian32(data + 8);
    if (count == 0 || uint64_t(count) * 4 > size - 12) {
      return false;
    }
    font_offset = ReadBigEndian32(data + 12);
    if (!in_range(font_offset, 12)) {
      return false;
    }
    tag = ReadBigEndian32(data + font_offset);
  }
  if (tag != 0x00010000u && tag != 0x31000000u && tag != 0x74727565u && tag != 0x4F54544Fu &&
      tag != 0x74797031u) {
    return false;
  }
  if (!in_range(font_offset, 12)) {
    return false;
  }
  const uint16_t num_tables = ReadBigEndian16(data + font_offset + 4);
  if (num_tables == 0) {
    return false;
  }
  const uint64_t directory_end = font_offset + 12 + uint64_t(num_tables) * 16;
  if (directory_end > size) {
    return false;
  }
  struct TableRef {
    bool found = false;
    uint32_t offset = 0;
    uint32_t length = 0;
  };
  TableRef cmap;
  TableRef head;
  TableRef hhea;
  TableRef hmtx;
  TableRef loca;
  TableRef glyf;
  TableRef maxp;
  TableRef cff;
  for (uint16_t index = 0; index < num_tables; ++index) {
    const uint8_t* record = data + font_offset + 12 + static_cast<size_t>(index) * 16;
    const uint32_t table_tag = ReadBigEndian32(record);
    const uint32_t table_offset = ReadBigEndian32(record + 8);
    const uint32_t table_length = ReadBigEndian32(record + 12);
    if (!in_range(table_offset, table_length)) {
      return false;
    }
    TableRef* target = nullptr;
    switch (table_tag) {
      case 0x636D6170u:
        target = &cmap;
        break;
      case 0x68656164u:
        target = &head;
        break;
      case 0x68686561u:
        target = &hhea;
        break;
      case 0x686D7478u:
        target = &hmtx;
        break;
      case 0x6C6F6361u:
        target = &loca;
        break;
      case 0x676C7966u:
        target = &glyf;
        break;
      case 0x6D617870u:
        target = &maxp;
        break;
      case 0x43464620u:
        target = &cff;
        break;
      default:
        break;
    }
    if (target != nullptr && !target->found) {
      target->found = true;
      target->offset = table_offset;
      target->length = table_length;
    }
  }
  if (!cmap.found || !head.found || !hhea.found || !hmtx.found) {
    return false;
  }
  if (head.length < 54 || hhea.length < 36 || cmap.length < 4) {
    return false;
  }
  const uint16_t cmap_records = ReadBigEndian16(data + cmap.offset + 2);
  if (uint64_t(4) + uint64_t(cmap_records) * 8 > cmap.length) {
    return false;
  }
  bool supported_cmap = false;
  for (uint32_t index = 0; index < cmap_records; ++index) {
    const uint8_t* record = data + cmap.offset + 4 + static_cast<size_t>(index) * 8;
    const uint16_t platform = ReadBigEndian16(record);
    const uint16_t encoding = ReadBigEndian16(record + 2);
    const bool supported =
        platform == 0 || (platform == 3 && (encoding == 0 || encoding == 1 || encoding == 10));
    if (!supported) {
      continue;
    }
    const uint32_t sub_offset = ReadBigEndian32(record + 4);
    if (sub_offset >= cmap.length || cmap.length - sub_offset < 2) {
      return false;
    }
    const uint8_t* subtable = data + cmap.offset + sub_offset;
    const uint16_t format = ReadBigEndian16(subtable);
    uint32_t sub_length = 0;
    switch (format) {
      case 0:
        if (cmap.length - sub_offset < 6) {
          return false;
        }
        sub_length = ReadBigEndian16(subtable + 2);
        if (sub_length < 6) {
          return false;
        }
        break;
      case 4: {
        if (cmap.length - sub_offset < 14) {
          return false;
        }
        sub_length = ReadBigEndian16(subtable + 2);
        const uint16_t seg_count_x2 = ReadBigEndian16(subtable + 6);
        if (sub_length < 14 || seg_count_x2 == 0 || (seg_count_x2 & 1u) != 0) {
          return false;
        }
        const uint32_t seg_count = seg_count_x2 / 2;
        if (uint64_t(16) + uint64_t(seg_count) * 8 > sub_length) {
          return false;
        }
        break;
      }
      case 6: {
        if (cmap.length - sub_offset < 10) {
          return false;
        }
        sub_length = ReadBigEndian16(subtable + 2);
        const uint32_t entry_count = ReadBigEndian16(subtable + 8);
        if (sub_length < 10 || uint64_t(10) + uint64_t(entry_count) * 2 > sub_length) {
          return false;
        }
        break;
      }
      case 12: {
        if (cmap.length - sub_offset < 16) {
          return false;
        }
        sub_length = ReadBigEndian32(subtable + 4);
        const uint32_t group_count = ReadBigEndian32(subtable + 12);
        if (sub_length < 16 || uint64_t(16) + uint64_t(group_count) * 12 > sub_length) {
          return false;
        }
        break;
      }
      case 2:
        return false;
      default:
        continue;
    }
    if (sub_length > cmap.length - sub_offset) {
      return false;
    }
    supported_cmap = true;
  }
  if (!supported_cmap) {
    return false;
  }
  if (!maxp.found || maxp.length < 6) {
    return false;
  }
  const uint16_t glyph_count = ReadBigEndian16(data + maxp.offset + 4);
  if (glyph_count == 0) {
    return false;
  }
  const uint16_t metric_count = ReadBigEndian16(data + hhea.offset + 34);
  if (metric_count == 0 || metric_count > glyph_count) {
    return false;
  }
  const uint64_t hmtx_required =
      uint64_t(metric_count) * 4 + uint64_t(glyph_count - metric_count) * 2;
  if (hmtx_required > hmtx.length) {
    return false;
  }
  if (glyf.found) {
    if (!loca.found) {
      return false;
    }
    const uint16_t loca_format = ReadBigEndian16(data + head.offset + 50);
    if (loca_format > 1) {
      return false;
    }
    const uint64_t entry_size = loca_format == 0 ? 2 : 4;
    if (uint64_t(glyph_count + 1) * entry_size > loca.length) {
      return false;
    }
    uint32_t previous = 0;
    for (uint32_t index = 0; index <= glyph_count; ++index) {
      const uint32_t value =
          loca_format == 0 ? static_cast<uint32_t>(ReadBigEndian16(
                                 data + loca.offset + static_cast<size_t>(index) * 2)) *
                                 2
                           : ReadBigEndian32(data + loca.offset + static_cast<size_t>(index) * 4);
      if (value < previous || value > glyf.length) {
        return false;
      }
      previous = value;
    }
  } else if (cff.found) {
    if (cff.length < 4) {
      return false;
    }
    const uint8_t* cff_header = data + cff.offset;
    if (cff_header[0] != 1 || cff_header[2] < 4 || cff_header[2] > cff.length) {
      return false;
    }
  } else {
    return false;
  }
  *out_offset = static_cast<int>(font_offset);
  return true;
}

bool ReadSfntVerticalMetrics(const std::vector<uint8_t>& font_data, float* ascent_ratio,
                             float* descent_ratio) {
  if (ascent_ratio == nullptr || descent_ratio == nullptr || font_data.empty()) {
    return false;
  }
  const uint8_t* data = font_data.data();
  const size_t size = font_data.size();
  const auto in_range = [size](uint64_t offset, uint64_t length) {
    return offset <= size && length <= size - offset;
  };
  if (!in_range(0, 12)) {
    return false;
  }
  uint32_t tag = ReadBigEndian32(data);
  uint64_t font_offset = 0;
  if (tag == 0x74746366u) {  // ttcf
    if (!in_range(0, 16)) {
      return false;
    }
    font_offset = ReadBigEndian32(data + 12);
    if (!in_range(font_offset, 12)) {
      return false;
    }
    tag = ReadBigEndian32(data + font_offset);
  }
  if (tag != 0x00010000u && tag != 0x31000000u && tag != 0x74727565u && tag != 0x4F54544Fu &&
      tag != 0x74797031u) {
    return false;
  }
  const uint16_t num_tables = ReadBigEndian16(data + font_offset + 4);
  const uint64_t directory_end = font_offset + 12 + uint64_t(num_tables) * 16;
  if (num_tables == 0 || directory_end > size) {
    return false;
  }
  uint32_t head = 0;
  uint32_t head_length = 0;
  uint32_t hhea = 0;
  uint32_t hhea_length = 0;
  for (uint16_t index = 0; index < num_tables; ++index) {
    const uint8_t* record = data + font_offset + 12 + static_cast<size_t>(index) * 16;
    const uint32_t table_tag = ReadBigEndian32(record);
    const uint32_t table_offset = ReadBigEndian32(record + 8);
    const uint32_t table_length = ReadBigEndian32(record + 12);
    if (!in_range(table_offset, table_length)) {
      return false;
    }
    if (table_tag == 0x68656164u && head_length == 0) {  // head
      head = table_offset;
      head_length = table_length;
    } else if (table_tag == 0x68686561u && hhea_length == 0) {  // hhea
      hhea = table_offset;
      hhea_length = table_length;
    }
  }
  if (head_length < 20 || hhea_length < 8) {
    return false;
  }
  const uint16_t units_per_em = ReadBigEndian16(data + head + 18);
  if (units_per_em == 0) {
    return false;
  }
  const int16_t ascent = static_cast<int16_t>(ReadBigEndian16(data + hhea + 4));
  const int16_t descent = static_cast<int16_t>(ReadBigEndian16(data + hhea + 6));
  const float scale = 1.0f / static_cast<float>(units_per_em);
  const float ascent_value = static_cast<float>(ascent) * scale;
  const float descent_value = static_cast<float>(-descent) * scale;
  if (!std::isfinite(ascent_value) || !std::isfinite(descent_value) || ascent_value <= 0.0f ||
      descent_value < 0.0f) {
    return false;
  }
  *ascent_ratio = ascent_value;
  *descent_ratio = descent_value;
  return true;
}

}  // namespace

constexpr size_t kMaxLayoutCacheEntries = 1024;
constexpr size_t kLayoutOptionBytes = sizeof(float) * 5 + sizeof(int32_t) + sizeof(bool);

struct LayoutCacheKey {
  std::string text;
  std::array<uint8_t, kLayoutOptionBytes> options{};
};

struct LayoutCacheKeyView {
  std::string_view text;
  const uint8_t* options = nullptr;
};

uint64_t MixLayoutWord(uint64_t hash, uint64_t word) {
  const uint64_t mixed = (word ^ (word >> 29)) * 0x9e3779b97f4a7c15ull;
  hash ^= mixed;
  hash = (hash << 27) | (hash >> 37);
  return hash * 5 + 0x52dce729ull;
}

uint64_t HashLayoutBytes(uint64_t hash, const uint8_t* data, size_t size) {
  hash ^= static_cast<uint64_t>(size) * 0x9e3779b97f4a7c15ull;
  uint64_t lane = hash ^ 0xbf58476d1ce4e5b9ull;
  while (size >= 16) {
    uint64_t first = 0;
    uint64_t second = 0;
    std::memcpy(&first, data, sizeof(first));
    std::memcpy(&second, data + sizeof(first), sizeof(second));
    hash = MixLayoutWord(hash, first);
    lane = MixLayoutWord(lane, second);
    data += 16;
    size -= 16;
  }
  if (size >= 8) {
    uint64_t word = 0;
    std::memcpy(&word, data, sizeof(word));
    hash = MixLayoutWord(hash, word);
    data += sizeof(word);
    size -= sizeof(word);
  }
  if (size > 0) {
    uint64_t tail = 0;
    std::memcpy(&tail, data, size);
    lane = MixLayoutWord(lane, tail);
  }
  return hash ^ ((lane << 29) | (lane >> 35));
}

size_t HashLayoutKey(std::string_view text, const uint8_t* options) {
  uint64_t hash = HashLayoutBytes(0xcbf29ce484222325ull,
                                  reinterpret_cast<const uint8_t*>(text.data()), text.size());
  hash = HashLayoutBytes(hash, options, kLayoutOptionBytes);
  return static_cast<size_t>(hash);
}

struct LayoutCacheKeyHash {
  using is_transparent = void;
  size_t operator()(const LayoutCacheKey& key) const {
    return HashLayoutKey(key.text, key.options.data());
  }
  size_t operator()(const LayoutCacheKeyView& key) const {
    return HashLayoutKey(key.text, key.options);
  }
};

struct LayoutCacheKeyEqual {
  using is_transparent = void;
  bool operator()(const LayoutCacheKey& a, const LayoutCacheKey& b) const {
    return a.options == b.options && a.text == b.text;
  }
  bool operator()(const LayoutCacheKey& a, const LayoutCacheKeyView& b) const {
    return std::memcmp(a.options.data(), b.options, kLayoutOptionBytes) == 0 &&
           std::string_view(a.text) == b.text;
  }
  bool operator()(const LayoutCacheKeyView& a, const LayoutCacheKey& b) const {
    return (*this)(b, a);
  }
};

std::array<uint8_t, kLayoutOptionBytes> MakeLayoutOptionBytes(const TextLayoutOptions& options) {
  std::array<uint8_t, kLayoutOptionBytes> bytes{};
  size_t offset = 0;
  const auto append = [&](const auto& value) {
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
    offset += sizeof(value);
  };
  append(options.size);
  append(options.line_height);
  append(options.letter_spacing);
  append(options.max_width);
  append(options.pixel_scale);
  append(options.wrap);
  append(options.ellipsis);
  return bytes;
}

struct ThreadMeasureSlot {
  std::string text;
  std::array<uint8_t, kLayoutOptionBytes> options{};
  uint64_t hash = 0;
  uint64_t font_serial = 0;
  float width = 0.0f;
  float height = 0.0f;
  bool used = false;
};

// Small per-thread metrics cache in front of the shared mutex-protected layout
// cache. Layout reflows call MeasureText for the same runs on every pass, so a
// flat open-addressed lookup avoids the shared lock, node-based hash map and
// LRU list splice on the hot path. Entries remain valid for the lifetime of one
// immutable Font instance, identified by its unique serial.
struct ThreadMeasureCache {
  static constexpr size_t kSlots = 1024;
  std::array<ThreadMeasureSlot, kSlots> slots;
  size_t count = 0;
};

ThreadMeasureCache* ThreadMeasureCacheForThread() {
  thread_local std::unique_ptr<ThreadMeasureCache> cache;
  if (cache == nullptr) {
    try {
      cache = std::make_unique<ThreadMeasureCache>();
    } catch (...) {
      return nullptr;
    }
  }
  return cache.get();
}

bool FindThreadMeasure(ThreadMeasureCache* cache, uint64_t hash, uint64_t font_serial,
                       std::string_view utf8,
                       const std::array<uint8_t, kLayoutOptionBytes>& options,
                       TextLayoutMetrics* out) {
  size_t index = static_cast<size_t>(hash) & (ThreadMeasureCache::kSlots - 1);
  for (size_t probe = 0; probe < ThreadMeasureCache::kSlots; ++probe) {
    const ThreadMeasureSlot& slot = cache->slots[index];
    if (!slot.used) {
      return false;
    }
    if (slot.hash == hash && slot.font_serial == font_serial && slot.options == options &&
        slot.text.size() == utf8.size() &&
        std::memcmp(slot.text.data(), utf8.data(), utf8.size()) == 0) {
      *out = TextLayoutMetrics{slot.width, slot.height};
      return true;
    }
    index = (index + 1) & (ThreadMeasureCache::kSlots - 1);
  }
  return false;
}

void StoreThreadMeasure(ThreadMeasureCache* cache, uint64_t hash, uint64_t font_serial,
                        std::string_view utf8,
                        const std::array<uint8_t, kLayoutOptionBytes>& options,
                        const TextLayoutMetrics& metrics) {
  if (cache->count >= (ThreadMeasureCache::kSlots * 3) / 4) {
    for (ThreadMeasureSlot& slot : cache->slots) {
      slot.used = false;
      slot.text.clear();
    }
    cache->count = 0;
  }
  size_t index = static_cast<size_t>(hash) & (ThreadMeasureCache::kSlots - 1);
  for (size_t probe = 0; probe < ThreadMeasureCache::kSlots; ++probe) {
    ThreadMeasureSlot& slot = cache->slots[index];
    if (!slot.used) {
      try {
        slot.text.assign(utf8.data(), utf8.size());
      } catch (...) {
        return;
      }
      slot.options = options;
      slot.hash = hash;
      slot.font_serial = font_serial;
      slot.width = metrics.width;
      slot.height = metrics.height;
      slot.used = true;
      ++cache->count;
      return;
    }
    if (slot.hash == hash && slot.font_serial == font_serial && slot.options == options &&
        slot.text.size() == utf8.size() &&
        std::memcmp(slot.text.data(), utf8.data(), utf8.size()) == 0) {
      slot.width = metrics.width;
      slot.height = metrics.height;
      return;
    }
    index = (index + 1) & (ThreadMeasureCache::kSlots - 1);
  }
}

struct StbFallbackFace {
  std::vector<uint8_t> data;
  stbtt_fontinfo info{};
  FontStyleInfo style;
};

struct Font::Impl {
  uint64_t serial = 0;
  std::vector<uint8_t> data;
  stbtt_fontinfo info{};
  FontStyleInfo primary_style;
  std::vector<StbFallbackFace> stb_fallback_faces;
  bool valid = false;
  bool stb_valid = false;
  float ascent_ratio = 0.8f;
  float descent_ratio = 0.2f;
  struct GlyphCacheValue {
    std::shared_ptr<const GlyphBitmap> plain;
    std::shared_ptr<const GlyphBitmap> contrasted;
  };
  mutable std::mutex cache_mutex;
  mutable std::unordered_map<uint64_t, GlyphCacheValue> glyph_cache;
  mutable std::unordered_map<std::string, std::vector<ShapedGlyph>> shape_cache;
  struct LayoutCacheEntry {
    std::shared_ptr<const TextLayout> layout;
    std::list<LayoutCacheKey>::iterator order;
  };
  mutable std::unordered_map<LayoutCacheKey, LayoutCacheEntry, LayoutCacheKeyHash,
                             LayoutCacheKeyEqual>
      layout_cache;
  // Recency order for the bounded layout cache. Documentation pages contain
  // hundreds of distinct text/width pairs, so clearing the whole cache on
  // overflow would re-shape the entire page on every layout pass.
  mutable std::list<LayoutCacheKey> layout_cache_order;

  // Caller must hold cache_mutex.
  void InsertLayout(LayoutCacheKey&& key, const std::shared_ptr<const TextLayout>& layout) const {
    while (layout_cache.size() >= kMaxLayoutCacheEntries && !layout_cache_order.empty()) {
      layout_cache.erase(layout_cache_order.back());
      layout_cache_order.pop_back();
    }
    layout_cache_order.push_front(key);
    layout_cache.emplace(std::move(key), LayoutCacheEntry{layout, layout_cache_order.begin()});
  }
#if defined(WY_HAVE_FREETYPE)
  const FreeTypeApi* api = nullptr;
  FT_Library library = nullptr;
  FT_Face face = nullptr;
  std::vector<FT_Face> fallback_faces;
  std::vector<std::string> fallback_paths;
  std::vector<FontStyleInfo> fallback_styles;
  bool freetype = false;
  bool fallback_freetype = false;

  // Picks the covering fallback face whose weight and slant best match the
  // primary face. The first covering family in fallback order is kept so a
  // missing bold face degrades to that family's regular face instead of
  // jumping to a lower-priority family. Equal scores keep provider order.
  // When `pixel_size` is positive, faces that cannot be sized are skipped as
  // in the legacy linear scan.
  size_t FindFallbackFace(FT_ULong codepoint, int pixel_size, FT_UInt* glyph_out) const {
    size_t best_index = fallback_faces.size();
    int best_score = 0;
    const FontStyleInfo empty_style;
    const std::string* first_family = nullptr;
    for (size_t index = 0; index < fallback_faces.size(); ++index) {
      FT_Face candidate = fallback_faces[index];
      if (candidate == nullptr) {
        continue;
      }
      const FontStyleInfo& face_style =
          index < fallback_styles.size() ? fallback_styles[index] : empty_style;
      if (first_family != nullptr && !first_family->empty() &&
          !SameFontFamily(*first_family, face_style.family)) {
        continue;
      }
      const FT_UInt glyph = api->get_char_index(candidate, codepoint);
      if (glyph == 0) {
        continue;
      }
      if (pixel_size > 0 && !EnsurePixelSize(api, candidate, pixel_size)) {
        continue;
      }
      if (first_family == nullptr) {
        first_family = &face_style.family;
      }
      const int score = FontStyleMatchScore(primary_style, face_style);
      if (best_index == fallback_faces.size() || score < best_score) {
        best_index = index;
        best_score = score;
        if (glyph_out != nullptr) {
          *glyph_out = glyph;
        }
      }
    }
    return best_index;
  }
#endif
  // stb_truetype fallback selection uses the same metadata score so Android
  // and no-FreeType builds prefer matching weights when such faces exist.
  size_t FindStbFallbackFace(int codepoint) const {
    size_t best_index = stb_fallback_faces.size();
    int best_score = 0;
    const std::string* first_family = nullptr;
    for (size_t index = 0; index < stb_fallback_faces.size(); ++index) {
      const StbFallbackFace& candidate = stb_fallback_faces[index];
      if (first_family != nullptr && !first_family->empty() &&
          !SameFontFamily(*first_family, candidate.style.family)) {
        continue;
      }
      if (stbtt_FindGlyphIndex(&candidate.info, codepoint) == 0) {
        continue;
      }
      if (first_family == nullptr) {
        first_family = &candidate.style.family;
      }
      const int score = FontStyleMatchScore(primary_style, candidate.style);
      if (best_index == stb_fallback_faces.size() || score < best_score) {
        best_index = index;
        best_score = score;
      }
    }
    return best_index;
  }
#if defined(WY_HAVE_HARFBUZZ)
  const HarfBuzzApi* hb = nullptr;
  hb_blob_t* hb_blob = nullptr;
  hb_face_t* hb_face = nullptr;
  hb_font_t* hb_font = nullptr;
  // Fallback HarfBuzz faces are created lazily from the same files as the
  // FreeType fallback chain; most text never touches them.
  std::vector<std::vector<uint8_t>> fallback_hb_data;
  std::vector<hb_blob_t*> fallback_hb_blobs;
  std::vector<hb_face_t*> fallback_hb_faces;
  std::vector<hb_font_t*> fallback_hb_fonts;
  std::vector<bool> fallback_hb_attempted;
#endif
};

Font::Font(std::vector<uint8_t> data, const std::vector<std::string>& fallback_paths)
    : impl_(std::make_unique<Impl>()) {
  static std::atomic<uint64_t> next_font_serial{1};
  impl_->serial = next_font_serial.fetch_add(1, std::memory_order_relaxed);
  impl_->data = std::move(data);
  if (!impl_->data.empty()) {
    (void)ReadSfntStyleInfo(impl_->data.data(), impl_->data.size(), &impl_->primary_style);
  }
#if defined(WY_HAVE_FREETYPE)
  impl_->api = LoadFreeType();
  if (impl_->api != nullptr && !impl_->data.empty() && impl_->api->init(&impl_->library) == 0 &&
      impl_->api->new_memory_face(impl_->library, impl_->data.data(),
                                  static_cast<FT_Long>(impl_->data.size()), 0, &impl_->face) == 0) {
    impl_->freetype = true;
    impl_->valid = true;
    if (impl_->api->set_lcd_filter != nullptr) {
      impl_->api->set_lcd_filter(impl_->library, FT_LCD_FILTER_LIGHT);
    }
    if (impl_->api->new_face != nullptr) {
      for (const std::string& path : fallback_paths) {
        FT_Face fallback = nullptr;
        if (impl_->api->new_face(impl_->library, path.c_str(), 0, &fallback) == 0) {
          impl_->fallback_faces.push_back(fallback);
          impl_->fallback_paths.push_back(path);
          impl_->fallback_styles.push_back(FreeTypeFaceStyleInfo(impl_->api, fallback));
        }
      }
      impl_->fallback_freetype = !impl_->fallback_faces.empty();
    }
  }
#endif
  if (!impl_->valid && !impl_->data.empty()) {
    int stb_offset = 0;
    impl_->stb_valid = ValidateSfntForStbtt(impl_->data, &stb_offset) &&
                       stbtt_InitFont(&impl_->info, impl_->data.data(), stb_offset) != 0;
    impl_->valid = impl_->stb_valid;
  }
  // Builds without a runtime FreeType (Android's libwenyi.so and the MSVC
  // fallback build) shape through the embedded TrueType font and stb_truetype.
  // Load TrueType system fallback faces here as well so CJK/RTL/system text is
  // actually covered instead of drawing U+003F for every unsupported glyph.
  if (impl_->stb_valid && !fallback_paths.empty()) {
    for (const std::string& path : fallback_paths) {
      std::vector<uint8_t> fallback_data;
      if (!ReadFontFileBytes(path, &fallback_data)) {
        continue;
      }
      int stb_offset = 0;
      if (!ValidateSfntForStbtt(fallback_data, &stb_offset)) {
        continue;
      }
      StbFallbackFace fallback;
      fallback.data = std::move(fallback_data);
      if (stbtt_InitFont(&fallback.info, fallback.data.data(), stb_offset) == 0) {
        continue;
      }
      (void)ReadSfntStyleInfo(fallback.data.data(), fallback.data.size(), &fallback.style);
      impl_->stb_fallback_faces.push_back(std::move(fallback));
    }
  }
#if defined(WY_HAVE_HARFBUZZ)
  impl_->hb = LoadHarfBuzz();
  if (impl_->valid && impl_->hb != nullptr && !impl_->data.empty()) {
    impl_->hb_blob = impl_->hb->blob_create(reinterpret_cast<const char*>(impl_->data.data()),
                                            static_cast<unsigned int>(impl_->data.size()),
                                            HB_MEMORY_MODE_READONLY, nullptr, nullptr);
    if (impl_->hb_blob != nullptr) {
      impl_->hb_face = impl_->hb->face_create(impl_->hb_blob, 0);
      if (impl_->hb_face != nullptr) {
        impl_->hb_font = impl_->hb->font_create(impl_->hb_face);
      }
    }
  }
#endif
  if (impl_->valid) {
    float ascent_ratio = impl_->ascent_ratio;
    float descent_ratio = impl_->descent_ratio;
    if (ReadSfntVerticalMetrics(impl_->data, &ascent_ratio, &descent_ratio)) {
      impl_->ascent_ratio = ascent_ratio;
      impl_->descent_ratio = descent_ratio;
    }
  }
  // Initialize the optional ICU/bidi loader at font creation so the first text
  // layout does not take a different lazy-initialization path than later runs.
  (void)LoadIcu();
}

Font::~Font() {
#if defined(WY_HAVE_HARFBUZZ)
  if (impl_->hb != nullptr) {
    for (hb_font_t* font : impl_->fallback_hb_fonts) {
      if (font != nullptr) {
        impl_->hb->font_destroy(font);
      }
    }
    for (hb_face_t* face : impl_->fallback_hb_faces) {
      if (face != nullptr) {
        impl_->hb->face_destroy(face);
      }
    }
    for (hb_blob_t* blob : impl_->fallback_hb_blobs) {
      if (blob != nullptr) {
        impl_->hb->blob_destroy(blob);
      }
    }
    if (impl_->hb_font != nullptr) {
      impl_->hb->font_destroy(impl_->hb_font);
    }
    if (impl_->hb_face != nullptr) {
      impl_->hb->face_destroy(impl_->hb_face);
    }
    if (impl_->hb_blob != nullptr) {
      impl_->hb->blob_destroy(impl_->hb_blob);
    }
  }
#endif
#if defined(WY_HAVE_FREETYPE)
  if (impl_->api != nullptr) {
    for (FT_Face fallback : impl_->fallback_faces) {
      if (fallback != nullptr) {
        impl_->api->done_face(fallback);
      }
    }
    if (impl_->face != nullptr) {
      impl_->api->done_face(impl_->face);
    }
    if (impl_->library != nullptr) {
      impl_->api->done_free_type(impl_->library);
    }
  }
#endif
}

std::shared_ptr<Font> Font::FromMemory(const void* data, size_t size,
                                       const std::vector<std::string>& fallback_paths) {
  if (data == nullptr || size == 0 || size > (64u << 20)) {
    return nullptr;
  }
  try {
    std::vector<uint8_t> copy(static_cast<const uint8_t*>(data),
                              static_cast<const uint8_t*>(data) + size);
    auto font = std::shared_ptr<Font>(new Font(std::move(copy), fallback_paths));
    if (!font->valid()) {
      return nullptr;
    }
    return font;
  } catch (...) {
    return nullptr;
  }
}

const Font& Font::Embedded() {
  static const Font font(
      std::vector<uint8_t>(font_data::kFallbackTtf,
                           font_data::kFallbackTtf + font_data::kFallbackTtfSize),
      {});
  return font;
}

bool Font::valid() const { return impl_ != nullptr && impl_->valid; }

const FontStyleInfo& Font::style_info() const {
  static const FontStyleInfo kEmpty;
  return impl_ != nullptr ? impl_->primary_style : kEmpty;
}

const uint8_t* Font::data() const { return impl_ != nullptr ? impl_->data.data() : nullptr; }

size_t Font::size() const { return impl_ != nullptr ? impl_->data.size() : 0; }

namespace {
std::shared_ptr<const GlyphBitmap> ContrastedGlyph(const GlyphBitmap& source) {
  auto copy = std::make_shared<GlyphBitmap>(source);
  for (uint8_t& value : copy->pixels) {
    value = ApplyTextContrast(value);
  }
  return std::shared_ptr<const GlyphBitmap>(std::move(copy));
}
}  // namespace

GlyphBitmap Font::Rasterize(uint32_t codepoint, float pixel_size, float shift_x, float shift_y,
                            GlyphRasterMode mode) const {
  const std::shared_ptr<const GlyphBitmap> glyph =
      RasterizeShared(codepoint, pixel_size, shift_x, shift_y, mode, false);
  return glyph != nullptr ? *glyph : GlyphBitmap{};
}

std::shared_ptr<const GlyphBitmap> Font::RasterizeShared(uint32_t codepoint, float pixel_size,
                                                         float shift_x, float shift_y,
                                                         GlyphRasterMode mode,
                                                         bool contrast) const {
  static const std::shared_ptr<const GlyphBitmap> kEmpty = std::make_shared<const GlyphBitmap>();
  if (!valid() || pixel_size <= 0.0f) {
    return kEmpty;
  }
  GlyphBitmap glyph;
  static_cast<void>(mode);
  const int pixel_size_int = std::max(1, static_cast<int>(std::lround(pixel_size)));
  int phase_x = 0;
  const bool cacheable = CacheableShift(shift_x, shift_y, &phase_x);
  uint64_t cache_key = static_cast<uint64_t>(codepoint) |
                       (static_cast<uint64_t>(static_cast<uint32_t>(pixel_size_int)) << 32) |
                       (static_cast<uint64_t>(phase_x) << 60);
  if (mode == GlyphRasterMode::kGrayscale) {
    cache_key |= uint64_t{1} << 62;
  }
  std::unique_lock<std::mutex> cache_lock(impl_->cache_mutex, std::defer_lock);
  if (cacheable) {
    cache_lock.lock();
    const auto found = impl_->glyph_cache.find(cache_key);
    if (found != impl_->glyph_cache.end()) {
      if (!contrast) {
        return found->second.plain;
      }
      if (found->second.contrasted == nullptr) {
        found->second.contrasted = ContrastedGlyph(*found->second.plain);
      }
      return found->second.contrasted;
    }
  }
  auto finish = [&](GlyphBitmap result) -> std::shared_ptr<const GlyphBitmap> {
    auto plain = std::make_shared<GlyphBitmap>(std::move(result));
    std::shared_ptr<const GlyphBitmap> stored = plain;
    std::shared_ptr<const GlyphBitmap> contrasted;
    if (contrast) {
      contrasted = ContrastedGlyph(*plain);
    }
    const std::shared_ptr<const GlyphBitmap>& selected = contrast ? contrasted : stored;
    if (cacheable) {
      if (impl_->glyph_cache.size() > 4096) {
        impl_->glyph_cache.clear();
      }
      impl_->glyph_cache.emplace(cache_key, Impl::GlyphCacheValue{stored, contrasted});
    }
    return selected;
  };
  uint32_t actual = codepoint;
#if defined(WY_HAVE_FREETYPE)
  if (impl_->freetype) {
    if (!EnsurePixelSize(impl_->api, impl_->face, pixel_size_int)) {
      return finish(std::move(glyph));
    }
    FT_Face raster_face = impl_->face;
    FT_UInt glyph_index = impl_->api->get_char_index(impl_->face, actual);
    if (glyph_index == 0 && impl_->fallback_freetype) {
      FT_UInt fallback_glyph = 0;
      const size_t fallback_index =
          impl_->FindFallbackFace(static_cast<FT_ULong>(actual), pixel_size_int, &fallback_glyph);
      if (fallback_index < impl_->fallback_faces.size() && fallback_glyph != 0) {
        raster_face = impl_->fallback_faces[fallback_index];
        glyph_index = fallback_glyph;
      }
    }
    if (glyph_index == 0) {
      actual = static_cast<uint32_t>('?');
      raster_face = impl_->face;
      glyph_index = impl_->api->get_char_index(raster_face, actual);
    }
#if defined(_WIN32)
    const bool lcd = UseLcdCoverage(pixel_size, mode);
#else
    const bool lcd = false;
#endif
    const FT_Int32 load_flags = CoverageLoadFlags(lcd, pixel_size <= 48.0f);
    const FT_Render_Mode render_mode = lcd ? FT_RENDER_MODE_LCD : FT_RENDER_MODE_NORMAL;
    if (glyph_index == 0) {
      return finish(std::move(glyph));
    }
    ApplySubpixelTransform(raster_face, impl_->api, shift_x, shift_y);
    const FT_Error load_status = impl_->api->load_glyph(raster_face, glyph_index, load_flags);
    const FT_Error render_status =
        load_status == 0 ? impl_->api->render_glyph(raster_face->glyph, render_mode) : load_status;
    if (impl_->api->set_transform != nullptr) {
      impl_->api->set_transform(raster_face, nullptr, nullptr);
    }
    if (load_status != 0 || render_status != 0) {
      return finish(std::move(glyph));
    }
    const FT_GlyphSlot slot = raster_face->glyph;
    const FT_Bitmap& bitmap = slot->bitmap;
    glyph.channels = lcd ? 3 : 1;
    glyph.width = static_cast<int>(bitmap.width) / glyph.channels;
    glyph.height = static_cast<int>(bitmap.rows);
    glyph.x_offset = slot->bitmap_left;
    glyph.y_offset = -slot->bitmap_top;
    glyph.advance = static_cast<float>(slot->advance.x) / 64.0f;
    if (glyph.width == 0 || glyph.height == 0 || bitmap.buffer == nullptr) {
      return finish(std::move(glyph));
    }
    CopyFreeTypeBitmap(bitmap, &glyph);
    return finish(std::move(glyph));
  }
#endif
  const stbtt_fontinfo* stb_info = &impl_->info;
  if (stbtt_FindGlyphIndex(stb_info, static_cast<int>(actual)) == 0) {
    const size_t fallback_index = impl_->FindStbFallbackFace(static_cast<int>(actual));
    if (fallback_index < impl_->stb_fallback_faces.size()) {
      stb_info = &impl_->stb_fallback_faces[fallback_index].info;
    } else {
      actual = static_cast<uint32_t>('?');
      stb_info = &impl_->info;
    }
  }
  if (stbtt_FindGlyphIndex(stb_info, static_cast<int>(actual)) == 0) {
    return finish(std::move(glyph));
  }
  constexpr int kOversample = 1;
  const float render_size = pixel_size * static_cast<float>(kOversample);
  const float scale = stbtt_ScaleForPixelHeight(stb_info, render_size);
  int advance = 0;
  int left_side_bearing = 0;
  stbtt_GetCodepointHMetrics(stb_info, static_cast<int>(actual), &advance, &left_side_bearing);
  (void)left_side_bearing;
  int x0 = 0;
  int y0 = 0;
  int x1 = 0;
  int y1 = 0;
  stbtt_GetCodepointBitmapBoxSubpixel(stb_info, static_cast<int>(actual), scale, scale,
                                      shift_x * kOversample, shift_y * kOversample, &x0, &y0, &x1,
                                      &y1);
  const int high_width = std::max(0, x1 - x0);
  const int high_height = std::max(0, y1 - y0);
  glyph.width = (high_width + kOversample - 1) / kOversample;
  glyph.height = (high_height + kOversample - 1) / kOversample;
  glyph.x_offset = x0 / kOversample;
  glyph.y_offset = y0 / kOversample;
  glyph.advance = static_cast<float>(advance) * scale / static_cast<float>(kOversample);
  if (glyph.width == 0 || glyph.height == 0) {
    return finish(std::move(glyph));
  }
  std::vector<uint8_t> high_pixels(static_cast<size_t>(high_width) * high_height);
  stbtt_MakeCodepointBitmapSubpixel(stb_info, high_pixels.data(), high_width, high_height,
                                    high_width, scale, scale, shift_x * kOversample,
                                    shift_y * kOversample, static_cast<int>(actual));
  glyph.pixels.assign(static_cast<size_t>(glyph.width) * glyph.height, 0);
  for (int gy = 0; gy < glyph.height; ++gy) {
    for (int gx = 0; gx < glyph.width; ++gx) {
      int sum = 0;
      int count = 0;
      for (int sy = 0; sy < kOversample; ++sy) {
        for (int sx = 0; sx < kOversample; ++sx) {
          const int hx = gx * kOversample + sx;
          const int hy = gy * kOversample + sy;
          if (hx >= high_width || hy >= high_height) {
            continue;
          }
          sum += high_pixels[static_cast<size_t>(hy) * high_width + hx];
          ++count;
        }
      }
      if (count != 0) {
        glyph.pixels[static_cast<size_t>(gy) * glyph.width + gx] =
            static_cast<uint8_t>(sum / count);
      }
    }
  }
  return finish(std::move(glyph));
}

float Font::Kerning(uint32_t left, uint32_t right, float pixel_size) const {
  if (!valid() || pixel_size <= 0.0f) {
    return 0.0f;
  }
  std::lock_guard<std::mutex> lock(impl_->cache_mutex);
#if defined(WY_HAVE_FREETYPE)
  if (impl_->freetype && impl_->api->get_kerning != nullptr) {
    const int pixel_size_int = std::max(1, static_cast<int>(std::lround(pixel_size)));
    if (!EnsurePixelSize(impl_->api, impl_->face, pixel_size_int)) {
      return 0.0f;
    }
    const FT_UInt left_index = impl_->api->get_char_index(impl_->face, left);
    const FT_UInt right_index = impl_->api->get_char_index(impl_->face, right);
    if (left_index == 0 || right_index == 0) {
      return 0.0f;
    }
    FT_Vector kerning = {};
    if (impl_->api->get_kerning(impl_->face, left_index, right_index, FT_KERNING_DEFAULT,
                                &kerning) != 0) {
      return 0.0f;
    }
    return static_cast<float>(kerning.x) / 64.0f;
  }
#else
  (void)left;
  (void)right;
#endif
  return 0.0f;
}

GlyphBitmap Font::RasterizeGlyph(uint32_t glyph_index, float pixel_size, float shift_x,
                                 float shift_y, GlyphRasterMode mode) const {
  return RasterizeGlyphOnFace(0, glyph_index, pixel_size, shift_x, shift_y, mode);
}

GlyphBitmap Font::RasterizeGlyphOnFace(uint32_t face, uint32_t glyph_index, float pixel_size,
                                       float shift_x, float shift_y, GlyphRasterMode mode) const {
  const std::shared_ptr<const GlyphBitmap> glyph =
      RasterizeGlyphOnFaceShared(face, glyph_index, pixel_size, shift_x, shift_y, mode, false);
  return glyph != nullptr ? *glyph : GlyphBitmap{};
}

std::shared_ptr<const GlyphBitmap> Font::RasterizeGlyphOnFaceShared(
    uint32_t face, uint32_t glyph_index, float pixel_size, float shift_x, float shift_y,
    GlyphRasterMode mode, bool contrast) const {
  static const std::shared_ptr<const GlyphBitmap> kEmpty = std::make_shared<const GlyphBitmap>();
  GlyphBitmap glyph;
  if (!valid() || pixel_size <= 0.0f) {
    return kEmpty;
  }
  static_cast<void>(mode);
  static_cast<void>(contrast);
#if defined(WY_HAVE_FREETYPE)
  if (!impl_->freetype || glyph_index == 0) {
    return kEmpty;
  }
  FT_Face raster_face = impl_->face;
  if (face > 0) {
    const size_t fallback_index = static_cast<size_t>(face - 1);
    if (fallback_index >= impl_->fallback_faces.size() ||
        impl_->fallback_faces[fallback_index] == nullptr) {
      return kEmpty;
    }
    raster_face = impl_->fallback_faces[fallback_index];
  }
  const int pixel_size_int = std::max(1, static_cast<int>(std::lround(pixel_size)));
  int phase_x = 0;
  const bool cacheable = CacheableShift(shift_x, shift_y, &phase_x);
  uint64_t cache_key = (uint64_t{1} << 63) | (static_cast<uint64_t>(face & 0xffu) << 48) |
                       static_cast<uint64_t>(glyph_index) |
                       (static_cast<uint64_t>(static_cast<uint32_t>(pixel_size_int)) << 32) |
                       (static_cast<uint64_t>(phase_x) << 60);
  if (mode == GlyphRasterMode::kGrayscale) {
    cache_key |= uint64_t{1} << 62;
  }
  std::unique_lock<std::mutex> cache_lock(impl_->cache_mutex, std::defer_lock);
  if (cacheable) {
    cache_lock.lock();
    const auto found = impl_->glyph_cache.find(cache_key);
    if (found != impl_->glyph_cache.end()) {
      if (!contrast) {
        return found->second.plain;
      }
      if (found->second.contrasted == nullptr) {
        found->second.contrasted = ContrastedGlyph(*found->second.plain);
      }
      return found->second.contrasted;
    }
  }
  auto finish = [&](GlyphBitmap result) -> std::shared_ptr<const GlyphBitmap> {
    auto plain = std::make_shared<GlyphBitmap>(std::move(result));
    std::shared_ptr<const GlyphBitmap> stored = plain;
    std::shared_ptr<const GlyphBitmap> contrasted;
    if (contrast) {
      contrasted = ContrastedGlyph(*plain);
    }
    const std::shared_ptr<const GlyphBitmap>& selected = contrast ? contrasted : stored;
    if (cacheable) {
      if (impl_->glyph_cache.size() > 4096) {
        impl_->glyph_cache.clear();
      }
      impl_->glyph_cache.emplace(cache_key, Impl::GlyphCacheValue{stored, contrasted});
    }
    return selected;
  };
  if (!EnsurePixelSize(impl_->api, raster_face, pixel_size_int)) {
    return finish(std::move(glyph));
  }
#if defined(_WIN32)
  const bool lcd = UseLcdCoverage(pixel_size, mode);
#else
  const bool lcd = false;
#endif
  const FT_Int32 load_flags = CoverageLoadFlags(lcd, pixel_size <= 48.0f);
  const FT_Render_Mode render_mode = lcd ? FT_RENDER_MODE_LCD : FT_RENDER_MODE_NORMAL;
  ApplySubpixelTransform(raster_face, impl_->api, shift_x, shift_y);
  const FT_Error load_status = impl_->api->load_glyph(raster_face, glyph_index, load_flags);
  const FT_Error render_status =
      load_status == 0 ? impl_->api->render_glyph(raster_face->glyph, render_mode) : load_status;
  if (impl_->api->set_transform != nullptr) {
    impl_->api->set_transform(raster_face, nullptr, nullptr);
  }
  if (load_status != 0 || render_status != 0) {
    return finish(std::move(glyph));
  }
  const FT_GlyphSlot slot = raster_face->glyph;
  const FT_Bitmap& bitmap = slot->bitmap;
  glyph.channels = lcd ? 3 : 1;
  glyph.width = static_cast<int>(bitmap.width) / glyph.channels;
  glyph.height = static_cast<int>(bitmap.rows);
  glyph.x_offset = slot->bitmap_left;
  glyph.y_offset = -slot->bitmap_top;
  glyph.advance = static_cast<float>(slot->advance.x) / 64.0f;
  if (glyph.width == 0 || glyph.height == 0 || bitmap.buffer == nullptr) {
    return finish(std::move(glyph));
  }
  CopyFreeTypeBitmap(bitmap, &glyph);
  return finish(std::move(glyph));
#else
  (void)face;
  (void)glyph_index;
  (void)shift_x;
  (void)shift_y;
  return kEmpty;
#endif
}

GlyphOutline Font::OutlineGlyph(uint32_t face, uint32_t glyph, bool by_codepoint,
                                float pixel_size) const {
  GlyphOutline outline;
  if (!valid() || pixel_size <= 0.0f) {
    return outline;
  }
  const int pixel_size_int = std::max(1, static_cast<int>(std::lround(pixel_size)));
#if defined(WY_HAVE_FREETYPE)
  if (impl_->freetype && impl_->api->outline_decompose != nullptr) {
    FT_Face raster_face = impl_->face;
    FT_UInt glyph_index = 0;
    if (by_codepoint) {
      glyph_index = impl_->api->get_char_index(impl_->face, glyph);
      if (glyph_index == 0 && impl_->fallback_freetype) {
        FT_UInt fallback_glyph = 0;
        const size_t fallback_index =
            impl_->FindFallbackFace(static_cast<FT_ULong>(glyph), pixel_size_int, &fallback_glyph);
        if (fallback_index < impl_->fallback_faces.size() && fallback_glyph != 0) {
          raster_face = impl_->fallback_faces[fallback_index];
          glyph_index = fallback_glyph;
        }
      }
      if (glyph_index == 0) {
        raster_face = impl_->face;
        glyph_index = impl_->api->get_char_index(raster_face, static_cast<FT_ULong>('?'));
      }
    } else {
      if (face > 0) {
        const size_t fallback_index = static_cast<size_t>(face - 1);
        if (fallback_index >= impl_->fallback_faces.size() ||
            impl_->fallback_faces[fallback_index] == nullptr) {
          return outline;
        }
        raster_face = impl_->fallback_faces[fallback_index];
      }
      glyph_index = static_cast<FT_UInt>(glyph);
    }
    if (glyph_index == 0 || !EnsurePixelSize(impl_->api, raster_face, pixel_size_int) ||
        impl_->api->load_glyph(raster_face, glyph_index, FT_LOAD_NO_BITMAP | FT_LOAD_NO_HINTING) !=
            0) {
      return outline;
    }
    const FT_GlyphSlot slot = raster_face->glyph;
    if (slot->format != FT_GLYPH_FORMAT_OUTLINE) {
      return outline;
    }
    OutlineBuilder builder;
    builder.outline = &outline;
    FT_Outline_Funcs functions = {};
    functions.move_to = OutlineMoveTo;
    functions.line_to = OutlineLineTo;
    functions.conic_to = OutlineConicTo;
    functions.cubic_to = OutlineCubicTo;
    if (impl_->api->outline_decompose(&slot->outline, &functions, &builder) != 0) {
      outline.verbs.clear();
      return outline;
    }
    outline.advance = static_cast<float>(slot->advance.x) / 64.0f;
    if (outline.advance <= 0.0f) {
      outline.advance = static_cast<float>(slot->metrics.horiAdvance) / 64.0f;
    }
    return outline;
  }
#endif
  if (!impl_->stb_valid) {
    return outline;
  }
  const stbtt_fontinfo* stb_info = &impl_->info;
  int glyph_index = static_cast<int>(glyph);
  if (by_codepoint) {
    glyph_index = stbtt_FindGlyphIndex(stb_info, static_cast<int>(glyph));
    if (glyph_index == 0) {
      const size_t fallback_index = impl_->FindStbFallbackFace(static_cast<int>(glyph));
      if (fallback_index < impl_->stb_fallback_faces.size()) {
        stb_info = &impl_->stb_fallback_faces[fallback_index].info;
        glyph_index = stbtt_FindGlyphIndex(stb_info, static_cast<int>(glyph));
      }
    }
    if (glyph_index == 0) {
      stb_info = &impl_->info;
      glyph_index = stbtt_FindGlyphIndex(stb_info, static_cast<int>('?'));
    }
  } else if (face > 0) {
    const size_t fallback_index = static_cast<size_t>(face - 1);
    if (fallback_index >= impl_->stb_fallback_faces.size()) {
      return outline;
    }
    stb_info = &impl_->stb_fallback_faces[fallback_index].info;
  }
  if (glyph_index == 0) {
    return outline;
  }
  stbtt_vertex* vertices = nullptr;
  const int count = stbtt_GetGlyphShape(stb_info, glyph_index, &vertices);
  if (count <= 0 || vertices == nullptr) {
    return outline;
  }
  const float scale = stbtt_ScaleForPixelHeight(stb_info, pixel_size);
  outline.verbs.reserve(static_cast<size_t>(count));
  for (int index = 0; index < count; ++index) {
    const stbtt_vertex& vertex = vertices[index];
    GlyphOutlineVerb verb;
    switch (vertex.type) {
      case STBTT_vmove:
        verb.kind = GlyphOutlineKind::kMoveTo;
        verb.values[0] = static_cast<float>(vertex.x) * scale;
        verb.values[1] = -static_cast<float>(vertex.y) * scale;
        break;
      case STBTT_vline:
        verb.kind = GlyphOutlineKind::kLineTo;
        verb.values[0] = static_cast<float>(vertex.x) * scale;
        verb.values[1] = -static_cast<float>(vertex.y) * scale;
        break;
      case STBTT_vcurve:
        verb.kind = GlyphOutlineKind::kQuadTo;
        verb.values[0] = static_cast<float>(vertex.cx) * scale;
        verb.values[1] = -static_cast<float>(vertex.cy) * scale;
        verb.values[2] = static_cast<float>(vertex.x) * scale;
        verb.values[3] = -static_cast<float>(vertex.y) * scale;
        break;
      case STBTT_vcubic:
        verb.kind = GlyphOutlineKind::kCubicTo;
        verb.values[0] = static_cast<float>(vertex.cx) * scale;
        verb.values[1] = -static_cast<float>(vertex.cy) * scale;
        verb.values[2] = static_cast<float>(vertex.cx1) * scale;
        verb.values[3] = -static_cast<float>(vertex.cy1) * scale;
        verb.values[4] = static_cast<float>(vertex.x) * scale;
        verb.values[5] = -static_cast<float>(vertex.y) * scale;
        break;
      default:
        continue;
    }
    outline.verbs.push_back(verb);
  }
  stbtt_FreeShape(&impl_->info, vertices);
  return outline;
}

std::vector<ShapedGlyph> Font::Shape(std::string_view utf8, float pixel_size) const {
  std::vector<ShapedGlyph> result;
#if defined(WY_HAVE_HARFBUZZ)
  if (utf8.empty() || pixel_size <= 0.0f || impl_->hb == nullptr || impl_->hb_font == nullptr) {
    return result;
  }
  const int shape_scale = std::max(1, static_cast<int>(std::lround(pixel_size * 64.0f)));
  const unsigned int shape_ppem =
      static_cast<unsigned int>(std::max(1, static_cast<int>(std::lround(pixel_size))));
  std::string cache_key(utf8.data(), utf8.size());
  cache_key.append(reinterpret_cast<const char*>(&shape_scale), sizeof(shape_scale));
  cache_key.append(reinterpret_cast<const char*>(&shape_ppem), sizeof(shape_ppem));
  std::lock_guard<std::mutex> lock(impl_->cache_mutex);
  const auto cached = impl_->shape_cache.find(cache_key);
  if (cached != impl_->shape_cache.end()) {
    return cached->second;
  }
  hb_buffer_t* buffer = impl_->hb->buffer_create();
  if (buffer == nullptr) {
    return result;
  }
  const int length = static_cast<int>(
      std::min<size_t>(utf8.size(), static_cast<size_t>(std::numeric_limits<int>::max())));
  impl_->hb->buffer_add_utf8(buffer, utf8.data(), length, 0, length);
  impl_->hb->buffer_guess(buffer);
  impl_->hb->font_set_scale(impl_->hb_font, shape_scale, shape_scale);
  if (impl_->hb->font_set_ppem != nullptr) {
    impl_->hb->font_set_ppem(impl_->hb_font, shape_ppem, shape_ppem);
  }
  impl_->hb->shape(impl_->hb_font, buffer, nullptr, 0);
  unsigned int count = 0;
  const hb_glyph_info_t* infos = impl_->hb->buffer_infos(buffer, &count);
  const hb_glyph_position_t* positions = impl_->hb->buffer_positions(buffer, &count);
  if (infos != nullptr && positions != nullptr) {
    result.reserve(count);
    for (unsigned int index = 0; index < count; ++index) {
      ShapedGlyph glyph;
      glyph.glyph = infos[index].codepoint;
      glyph.cluster = infos[index].cluster;
      glyph.x_advance = static_cast<float>(positions[index].x_advance) / 64.0f;
      glyph.x_offset = static_cast<float>(positions[index].x_offset) / 64.0f;
      glyph.y_offset = static_cast<float>(positions[index].y_offset) / 64.0f;
      result.push_back(glyph);
    }
  }
  impl_->hb->buffer_destroy(buffer);
  if (impl_->shape_cache.size() > 4096) {
    impl_->shape_cache.clear();
  }
  impl_->shape_cache.emplace(std::move(cache_key), result);
#else
  (void)utf8;
  (void)pixel_size;
#endif
  return result;
}

float Font::Advance(uint32_t codepoint, float pixel_size) const {
  if (!valid() || pixel_size <= 0.0f) {
    return 0.0f;
  }
  std::lock_guard<std::mutex> lock(impl_->cache_mutex);
  uint32_t actual = codepoint;
#if defined(WY_HAVE_FREETYPE)
  if (impl_->freetype) {
    const int pixel_size_int = std::max(1, static_cast<int>(std::lround(pixel_size)));
    if (!EnsurePixelSize(impl_->api, impl_->face, pixel_size_int)) {
      return 0.0f;
    }
    FT_Face raster_face = impl_->face;
    FT_UInt glyph_index = impl_->api->get_char_index(raster_face, actual);
    if (glyph_index == 0 && impl_->fallback_freetype) {
      FT_UInt fallback_glyph = 0;
      const size_t fallback_index =
          impl_->FindFallbackFace(static_cast<FT_ULong>(actual), pixel_size_int, &fallback_glyph);
      if (fallback_index < impl_->fallback_faces.size() && fallback_glyph != 0) {
        raster_face = impl_->fallback_faces[fallback_index];
        glyph_index = fallback_glyph;
      }
    }
    if (glyph_index == 0) {
      actual = static_cast<uint32_t>('?');
      raster_face = impl_->face;
      glyph_index = impl_->api->get_char_index(raster_face, actual);
    }
    if (glyph_index == 0) {
      return 0.0f;
    }
#if defined(_WIN32)
    const bool lcd = pixel_size <= 48.0f;
#else
    const bool lcd = false;
#endif
    const FT_Int32 load_flags =
        lcd ? (FT_LOAD_DEFAULT | FT_LOAD_TARGET_LCD | FT_LOAD_FORCE_AUTOHINT)
            : (FT_LOAD_DEFAULT | FT_LOAD_TARGET_NORMAL);
    if (impl_->api->load_glyph(raster_face, glyph_index, load_flags) != 0) {
      return 0.0f;
    }
    return static_cast<float>(raster_face->glyph->advance.x) / 64.0f;
  }
#endif
  const stbtt_fontinfo* stb_info = &impl_->info;
  if (stbtt_FindGlyphIndex(stb_info, static_cast<int>(actual)) == 0) {
    const size_t fallback_index = impl_->FindStbFallbackFace(static_cast<int>(actual));
    if (fallback_index < impl_->stb_fallback_faces.size()) {
      stb_info = &impl_->stb_fallback_faces[fallback_index].info;
    } else {
      actual = static_cast<uint32_t>('?');
      stb_info = &impl_->info;
    }
  }
  int advance = 0;
  int left_side_bearing = 0;
  stbtt_GetCodepointHMetrics(stb_info, static_cast<int>(actual), &advance, &left_side_bearing);
  (void)left_side_bearing;
  return static_cast<float>(advance) * stbtt_ScaleForPixelHeight(stb_info, pixel_size);
}

float Font::Ascent(float pixel_size) const {
  if (!valid() || !std::isfinite(pixel_size) || pixel_size <= 0.0f) {
    return 0.0f;
  }
  return impl_->ascent_ratio * pixel_size;
}

float Font::Descent(float pixel_size) const {
  if (!valid() || !std::isfinite(pixel_size) || pixel_size <= 0.0f) {
    return 0.0f;
  }
  return impl_->descent_ratio * pixel_size;
}

std::shared_ptr<const TextLayout> Font::LayoutTextShared(std::string_view utf8,
                                                         const TextLayoutOptions& options) const {
  if (impl_ == nullptr || utf8.empty() || options.size <= 0.0f) {
    return nullptr;
  }
  // Long paragraphs are not cached: a layout retains one glyph record per
  // character, so caching multi-kilobyte text would grow without bound.
  constexpr size_t kMaxCachedTextBytes = 2048;
  // A documentation page easily exceeds a few hundred unique text runs. Keep a
  // bounded LRU instead of clearing the whole cache: clearing on overflow makes
  // every later lookup miss and turns one layout pass into full re-shaping.
  const bool cacheable = utf8.size() <= kMaxCachedTextBytes;
  std::array<uint8_t, kLayoutOptionBytes> option_bytes{};
  if (cacheable) {
    option_bytes = MakeLayoutOptionBytes(options);
  }
  std::lock_guard<std::mutex> lock(impl_->cache_mutex);
  if (cacheable) {
    const LayoutCacheKeyView view{utf8, option_bytes.data()};
    const auto found = impl_->layout_cache.find(view);
    if (found != impl_->layout_cache.end()) {
      impl_->layout_cache_order.splice(impl_->layout_cache_order.begin(), impl_->layout_cache_order,
                                       found->second.order);
      return found->second.layout;
    }
  }
  std::shared_ptr<const TextLayout> layout =
      std::make_shared<TextLayout>(BuildTextLayout(utf8, options));
  if (cacheable) {
    LayoutCacheKey key;
    key.text.assign(utf8.data(), utf8.size());
    key.options = option_bytes;
    impl_->InsertLayout(std::move(key), layout);
  }
  return layout;
}

TextLayout Font::LayoutText(std::string_view utf8, const TextLayoutOptions& options) const {
  const std::shared_ptr<const TextLayout> layout = LayoutTextShared(utf8, options);
  return layout == nullptr ? TextLayout{} : *layout;
}

TextLayoutMetrics Font::MeasureText(std::string_view utf8, const TextLayoutOptions& options) const {
  if (impl_ == nullptr || utf8.empty() || options.size <= 0.0f) {
    return {};
  }
  constexpr size_t kMaxCachedTextBytes = 2048;
  const bool cacheable = utf8.size() <= kMaxCachedTextBytes;
  std::array<uint8_t, kLayoutOptionBytes> option_bytes{};
  uint64_t hash = 0;
  ThreadMeasureCache* thread_cache = nullptr;
  if (cacheable) {
    option_bytes = MakeLayoutOptionBytes(options);
    hash = HashLayoutKey(utf8, option_bytes.data());
    thread_cache = ThreadMeasureCacheForThread();
    if (thread_cache != nullptr) {
      TextLayoutMetrics cached;
      if (FindThreadMeasure(thread_cache, hash, impl_->serial, utf8, option_bytes, &cached)) {
        return cached;
      }
    }
  }
  TextLayoutMetrics metrics;
  {
    std::lock_guard<std::mutex> lock(impl_->cache_mutex);
    if (cacheable) {
      const LayoutCacheKeyView view{utf8, option_bytes.data()};
      const auto found = impl_->layout_cache.find(view);
      if (found != impl_->layout_cache.end()) {
        impl_->layout_cache_order.splice(impl_->layout_cache_order.begin(),
                                         impl_->layout_cache_order, found->second.order);
        const TextLayout& layout = *found->second.layout;
        metrics = TextLayoutMetrics{layout.width, layout.height};
        if (thread_cache != nullptr) {
          StoreThreadMeasure(thread_cache, hash, impl_->serial, utf8, option_bytes, metrics);
        }
        return metrics;
      }
    }
    std::shared_ptr<const TextLayout> layout =
        std::make_shared<TextLayout>(BuildTextLayout(utf8, options));
    metrics = TextLayoutMetrics{layout->width, layout->height};
    if (cacheable) {
      LayoutCacheKey key;
      key.text.assign(utf8.data(), utf8.size());
      key.options = option_bytes;
      impl_->InsertLayout(std::move(key), layout);
    }
  }
  if (thread_cache != nullptr) {
    StoreThreadMeasure(thread_cache, hash, impl_->serial, utf8, option_bytes, metrics);
  }
  return metrics;
}

TextLayout Font::BuildTextLayout(std::string_view utf8, const TextLayoutOptions& options) const {
  TextLayout result;
  const IcuApi* icu = LoadIcu();
  result.icu = icu != nullptr;
#if defined(WY_HAVE_HARFBUZZ)
  result.harfbuzz = impl_->hb != nullptr && impl_->hb_font != nullptr;
#endif
  if (utf8.empty() || options.size <= 0.0f || !valid()) {
    return result;
  }

  const float scale = options.pixel_scale > 0.0f ? options.pixel_scale : 1.0f;
  const float shape_size = std::max(1.0f, options.size * scale);
  const float line_height = options.line_height > 0.0f ? options.line_height : options.size * 1.2f;
  const int shape_pixel_size = std::max(1, static_cast<int>(std::lround(shape_size)));
  const int shape_scale = std::max(1, static_cast<int>(std::lround(shape_size * 64.0f)));
  const unsigned shape_ppem = static_cast<unsigned>(std::max(1, shape_pixel_size));
  const int wrap_mode = options.wrap <= 0 ? 0 : (options.wrap >= 2 ? 2 : 1);
  const bool constrained = options.max_width > 0.0f;
  BreakIterators break_iterators;

  std::unordered_map<uint32_t, int32_t> coverage_cache;
  // ASCII coverage is looked up for every byte while shaping and grouping.
  // A stack array avoids allocating map nodes for the common case; -2 marks
  // an unknown entry and -1 means no face covers the codepoint.
  std::array<int32_t, 128> ascii_face{};
  ascii_face.fill(-2);
  auto face_for = [&](uint32_t codepoint) -> int32_t {
    int32_t* ascii_entry = nullptr;
    if (codepoint < static_cast<uint32_t>(ascii_face.size())) {
      ascii_entry = &ascii_face[codepoint];
      if (*ascii_entry != -2) {
        return *ascii_entry;
      }
    } else {
      const auto cached = coverage_cache.find(codepoint);
      if (cached != coverage_cache.end()) {
        return cached->second;
      }
    }
    int32_t face = -1;
#if defined(WY_HAVE_FREETYPE)
    if (impl_->freetype) {
      if (impl_->api->get_char_index(impl_->face, codepoint) != 0) {
        face = 0;
      } else if (impl_->fallback_freetype) {
        const size_t fallback_index =
            impl_->FindFallbackFace(static_cast<FT_ULong>(codepoint), -1, nullptr);
        if (fallback_index < impl_->fallback_faces.size()) {
          face = static_cast<int32_t>(fallback_index + 1);
        }
      }
    } else
#endif
    {
      if (stbtt_FindGlyphIndex(&impl_->info, static_cast<int>(codepoint)) != 0) {
        face = 0;
      } else {
        const size_t fallback_index = impl_->FindStbFallbackFace(static_cast<int>(codepoint));
        if (fallback_index < impl_->stb_fallback_faces.size()) {
          face = static_cast<int32_t>(fallback_index + 1);
        }
      }
    }
    if (ascii_entry != nullptr) {
      *ascii_entry = face;
    } else {
      coverage_cache.emplace(codepoint, face);
    }
    return face;
  };

  auto advance_for = [&](uint32_t codepoint, int32_t face) -> float {
#if defined(WY_HAVE_FREETYPE)
    if (impl_->freetype) {
      FT_Face raster_face = impl_->face;
      if (face > 0 && static_cast<size_t>(face - 1) < impl_->fallback_faces.size() &&
          impl_->fallback_faces[static_cast<size_t>(face - 1)] != nullptr) {
        raster_face = impl_->fallback_faces[static_cast<size_t>(face - 1)];
      }
      if (!EnsurePixelSize(impl_->api, raster_face, shape_pixel_size)) {
        raster_face = impl_->face;
        if (!EnsurePixelSize(impl_->api, raster_face, shape_pixel_size)) {
          return 0.0f;
        }
      }
      FT_UInt glyph = impl_->api->get_char_index(raster_face, codepoint);
      if (glyph == 0) {
        raster_face = impl_->face;
        glyph = impl_->api->get_char_index(raster_face, static_cast<uint32_t>('?'));
      }
      if (glyph == 0) {
        return 0.0f;
      }
#if defined(_WIN32)
      const bool lcd = shape_size <= 48.0f;
#else
      const bool lcd = false;
#endif
      const FT_Int32 flags = lcd ? (FT_LOAD_DEFAULT | FT_LOAD_TARGET_LCD | FT_LOAD_FORCE_AUTOHINT)
                                 : (FT_LOAD_DEFAULT | FT_LOAD_TARGET_NORMAL);
      if (impl_->api->load_glyph(raster_face, glyph, flags) != 0) {
        return 0.0f;
      }
      return static_cast<float>(raster_face->glyph->advance.x) / 64.0f / scale;
    }
#endif
    const stbtt_fontinfo* stb_info = &impl_->info;
    if (face > 0 && static_cast<size_t>(face - 1) < impl_->stb_fallback_faces.size()) {
      stb_info = &impl_->stb_fallback_faces[static_cast<size_t>(face - 1)].info;
    }
    uint32_t actual = codepoint;
    if (stbtt_FindGlyphIndex(stb_info, static_cast<int>(actual)) == 0) {
      actual = static_cast<uint32_t>('?');
      stb_info = &impl_->info;
    }
    int advance = 0;
    int left_side_bearing = 0;
    stbtt_GetCodepointHMetrics(stb_info, static_cast<int>(actual), &advance, &left_side_bearing);
    (void)left_side_bearing;
    return static_cast<float>(advance) * stbtt_ScaleForPixelHeight(stb_info, shape_size) / scale;
  };

  auto hb_font_for = [&](int32_t face) -> void* {
#if defined(WY_HAVE_HARFBUZZ)
    if (impl_->hb == nullptr) {
      return nullptr;
    }
    if (face <= 0) {
      return impl_->hb_font;
    }
#if defined(WY_HAVE_FREETYPE)
    const size_t index = static_cast<size_t>(face - 1);
    if (index >= impl_->fallback_paths.size()) {
      return nullptr;
    }
    if (impl_->fallback_hb_fonts.size() <= index) {
      impl_->fallback_hb_fonts.resize(index + 1, nullptr);
      impl_->fallback_hb_faces.resize(index + 1, nullptr);
      impl_->fallback_hb_blobs.resize(index + 1, nullptr);
      impl_->fallback_hb_data.resize(index + 1);
      impl_->fallback_hb_attempted.resize(index + 1, false);
    }
    if (!impl_->fallback_hb_attempted[index]) {
      impl_->fallback_hb_attempted[index] = true;
      std::vector<uint8_t> data;
      if (ReadFontFileBytes(impl_->fallback_paths[index], &data)) {
        impl_->fallback_hb_data[index] = std::move(data);
        hb_blob_t* blob = impl_->hb->blob_create(
            reinterpret_cast<const char*>(impl_->fallback_hb_data[index].data()),
            static_cast<unsigned int>(impl_->fallback_hb_data[index].size()),
            HB_MEMORY_MODE_READONLY, nullptr, nullptr);
        if (blob != nullptr) {
          hb_face_t* hb_face = impl_->hb->face_create(blob, 0);
          if (hb_face != nullptr) {
            hb_font_t* hb_font = impl_->hb->font_create(hb_face);
            impl_->fallback_hb_blobs[index] = blob;
            impl_->fallback_hb_faces[index] = hb_face;
            impl_->fallback_hb_fonts[index] = hb_font;
          } else {
            impl_->hb->blob_destroy(blob);
          }
        }
      }
    }
    return impl_->fallback_hb_fonts[index];
#else
    (void)face;
    return nullptr;
#endif  // WY_HAVE_FREETYPE
#else
    (void)face;
    return nullptr;
#endif  // WY_HAVE_HARFBUZZ
  };

  auto shape_segment = [&](std::string_view segment, size_t byte_base, uint8_t level, int32_t face,
                           std::vector<TextGlyph>* out, bool collect_break_flags,
                           std::vector<uint8_t>* break_unsafe) {
#if defined(WY_HAVE_HARFBUZZ)
    void* raw_font = face >= 0 ? hb_font_for(face) : nullptr;
    hb_font_t* shaped_font = static_cast<hb_font_t*>(raw_font);
    if (shaped_font != nullptr) {
      hb_buffer_t* buffer = impl_->hb->buffer_create();
      if (buffer != nullptr) {
        const int length = static_cast<int>(
            std::min<size_t>(segment.size(), static_cast<size_t>(std::numeric_limits<int>::max())));
        impl_->hb->buffer_add_utf8(buffer, segment.data(), length, 0, length);
        if (impl_->hb->buffer_guess != nullptr) {
          impl_->hb->buffer_guess(buffer);
        }
        if (impl_->hb->buffer_set_direction != nullptr) {
          // hb_direction_t: LTR = 4, RTL = 5.
          impl_->hb->buffer_set_direction(buffer, (level & 1) != 0 ? 5 : 4);
        }
        impl_->hb->font_set_scale(shaped_font, shape_scale, shape_scale);
        if (impl_->hb->font_set_ppem != nullptr) {
          impl_->hb->font_set_ppem(shaped_font, shape_ppem, shape_ppem);
        }
        impl_->hb->shape(shaped_font, buffer, nullptr, 0);
        unsigned int count = 0;
        const hb_glyph_info_t* infos = impl_->hb->buffer_infos(buffer, &count);
        const hb_glyph_position_t* positions = impl_->hb->buffer_positions(buffer, &count);
        if (infos != nullptr && positions != nullptr && count > 0) {
          out->reserve(out->size() + count);
          if (collect_break_flags) {
            break_unsafe->reserve(out->size() + count);
          }
          for (unsigned int index = 0; index < count; ++index) {
            if (infos[index].codepoint == 0 &&
                IsDefaultIgnorable(DecodeUtf8CodepointAt(segment, infos[index].cluster))) {
              continue;
            }
            TextGlyph glyph;
            glyph.glyph = infos[index].codepoint;
            glyph.cluster = static_cast<uint32_t>(byte_base + infos[index].cluster);
            glyph.face = static_cast<uint8_t>(std::max<int32_t>(0, std::min<int32_t>(face, 255)));
            glyph.by_codepoint = false;
            glyph.rtl = (level & 1) != 0;
            glyph.x_advance = static_cast<float>(positions[index].x_advance) / 64.0f / scale;
            glyph.y_advance = static_cast<float>(positions[index].y_advance) / 64.0f / scale;
            glyph.x_offset = static_cast<float>(positions[index].x_offset) / 64.0f / scale;
            glyph.y_offset = static_cast<float>(positions[index].y_offset) / 64.0f / scale;
            out->push_back(glyph);
            if (collect_break_flags) {
              const bool unsafe = (hb_glyph_info_get_glyph_flags(&infos[index]) &
                                   HB_GLYPH_FLAG_UNSAFE_TO_BREAK) != 0;
              break_unsafe->push_back(unsafe ? uint8_t{1} : uint8_t{0});
            }
          }
        }
        impl_->hb->buffer_destroy(buffer);
        return;
      }
    }
#else
    (void)face;
#endif
    const std::vector<Utf8Codepoint> codepoints = DecodeUtf8Codepoints(segment);
    const bool rtl = (level & 1) != 0;
    out->reserve(out->size() + codepoints.size());
    for (size_t step = 0; step < codepoints.size(); ++step) {
      const Utf8Codepoint& codepoint = codepoints[rtl ? codepoints.size() - 1 - step : step];
      if (IsDefaultIgnorable(codepoint.value)) {
        continue;
      }
      int32_t selected = face_for(codepoint.value);
      if (selected < 0) {
        selected = 0;
      }
      TextGlyph glyph;
      glyph.glyph = codepoint.value;
      glyph.cluster = static_cast<uint32_t>(byte_base + codepoint.begin);
      glyph.face = static_cast<uint8_t>(std::min<int32_t>(selected, 255));
      glyph.by_codepoint = true;
      glyph.rtl = rtl;
      glyph.x_advance = advance_for(codepoint.value, selected);
      out->push_back(glyph);
      if (collect_break_flags) {
        // Fallback shaping has no HarfBuzz break-safety information.
        break_unsafe->push_back(1);
      }
    }
  };

  auto shape_piece = [&](std::string_view piece, bool explicit_level, uint8_t para_level,
                         bool collect_break_flags) -> ShapedPiece {
    ShapedPiece shaped;
    // ASCII in an LTR paragraph has no explicit bidi controls or RTL/AL
    // characters; ICU assigns paragraph and character level 0. Shape face runs
    // directly and skip UTF-16 conversion, bidi analysis, and run allocation.
    if ((!explicit_level || para_level == 0) && IsAsciiText(piece)) {
      size_t group_begin = 0;
      while (group_begin < piece.size()) {
        const int32_t face = face_for(static_cast<unsigned char>(piece[group_begin]));
        size_t group_end = group_begin + 1;
        while (group_end < piece.size() &&
               face_for(static_cast<unsigned char>(piece[group_end])) == face) {
          ++group_end;
        }
        shape_segment(piece.substr(group_begin, group_end - group_begin), group_begin, 0, face,
                      &shaped.glyphs, collect_break_flags, &shaped.break_unsafe);
        group_begin = group_end;
      }
      return shaped;
    }
    const std::vector<Utf8Codepoint> codepoints = DecodeUtf8Codepoints(piece);
    if (codepoints.empty()) {
      return shaped;
    }
    const Utf16Text utf16 = BuildUtf16(codepoints, piece.size());
    const BidiResult bidi = ComputeBidi(icu, utf16, codepoints.size(), explicit_level, para_level);
    shaped.para_level = bidi.para_level;
    shaped.rtl = (bidi.para_level & 1) != 0;
    std::vector<uint8_t> levels = bidi.levels;
    // UAX#9 L1: trailing whitespace takes the paragraph direction so it does
    // not create a spurious reversal at the visual edge of the line.
    for (size_t index = codepoints.size(); index-- > 0;) {
      if (!IsBidiWhitespace(codepoints[index].value)) {
        break;
      }
      levels[index] = bidi.para_level;
    }
    struct Run {
      size_t begin = 0;
      size_t end = 0;
      uint8_t level = 0;
    };
    std::vector<Run> runs;
    for (size_t index = 0; index < codepoints.size();) {
      size_t end = index + 1;
      while (end < codepoints.size() && levels[end] == levels[index]) {
        ++end;
      }
      runs.push_back(Run{index, end, levels[index]});
      index = end;
    }
    std::vector<size_t> order(runs.size());
    std::iota(order.begin(), order.end(), size_t{0});
    int max_level = 0;
    for (const Run& run : runs) {
      max_level = std::max(max_level, static_cast<int>(run.level));
    }
    // UAX#9 L2: reverse contiguous level runs from the highest level down.
    for (int level = max_level; level >= 1; --level) {
      size_t index = 0;
      while (index < order.size()) {
        if (static_cast<int>(runs[order[index]].level) >= level) {
          size_t end = index;
          while (end < order.size() && static_cast<int>(runs[order[end]].level) >= level) {
            ++end;
          }
          std::reverse(order.begin() + static_cast<ptrdiff_t>(index),
                       order.begin() + static_cast<ptrdiff_t>(end));
          index = end;
        } else {
          ++index;
        }
      }
    }
    for (size_t run_index : order) {
      const Run& run = runs[run_index];
      struct Group {
        size_t begin = 0;
        size_t end = 0;
        int32_t face = -1;
      };
      std::vector<Group> groups;
      for (size_t index = run.begin; index < run.end;) {
        const int32_t face = face_for(codepoints[index].value);
        size_t end = index + 1;
        while (end < run.end && face_for(codepoints[end].value) == face) {
          ++end;
        }
        groups.push_back(Group{index, end, face});
        index = end;
      }
      const bool rtl = (run.level & 1) != 0;
      for (size_t step = 0; step < groups.size(); ++step) {
        const Group& group = groups[rtl ? groups.size() - 1 - step : step];
        const size_t byte_begin = codepoints[group.begin].begin;
        const size_t byte_end = codepoints[group.end - 1].end;
        shape_segment(piece.substr(byte_begin, byte_end - byte_begin), byte_begin, run.level,
                      group.face, &shaped.glyphs, collect_break_flags, &shaped.break_unsafe);
      }
    }
    return shaped;
  };

  auto measure_glyphs = [&](const std::vector<TextGlyph>& glyphs) {
    float width = 0.0f;
    for (const TextGlyph& glyph : glyphs) {
      width += glyph.x_advance + options.letter_spacing;
    }
    return width;
  };

  auto set_line_metrics = [&](TextLine& line) {
    line.width = measure_glyphs(line.glyphs);
    const size_t trimmed = TrimTrailingSpaces(line.text).size();
    if (trimmed == line.text.size()) {
      line.align_width = line.width;
      return;
    }
    float width = 0.0f;
    for (const TextGlyph& glyph : line.glyphs) {
      if (glyph.cluster < trimmed) {
        width += glyph.x_advance + options.letter_spacing;
      }
    }
    line.align_width = width;
  };

  auto ellipsize = [&](std::string_view piece, uint8_t para_level,
                       const std::vector<TextGlyph>& metrics, float max_width) -> TextLine {
    TextLine line;
    line.rtl = (para_level & 1) != 0;
    line.truncated = true;
    constexpr std::string_view kEllipsis = "\xe2\x80\xa6";
    const ShapedPiece ellipsis = shape_piece(kEllipsis, true, para_level, false);
    const float ellipsis_width = measure_glyphs(ellipsis.glyphs);
    if (ellipsis_width > max_width + kTextEpsilon) {
      return line;
    }
    std::vector<std::pair<size_t, float>> clusters;
    clusters.reserve(metrics.size());
    for (const TextGlyph& glyph : metrics) {
      clusters.emplace_back(glyph.cluster, glyph.x_advance + options.letter_spacing);
    }
    std::sort(clusters.begin(), clusters.end(),
              [](const std::pair<size_t, float>& a, const std::pair<size_t, float>& b) {
                return a.first < b.first;
              });
    std::vector<float> prefix(clusters.size() + 1, 0.0f);
    for (size_t index = 0; index < clusters.size(); ++index) {
      prefix[index + 1] = prefix[index] + clusters[index].second;
    }
    auto width_range = [&](size_t begin, size_t end) {
      if (end <= begin) {
        return 0.0f;
      }
      const auto low = std::lower_bound(
          clusters.begin(), clusters.end(), begin,
          [](const std::pair<size_t, float>& entry, size_t value) { return entry.first < value; });
      const auto high = std::lower_bound(
          clusters.begin(), clusters.end(), end,
          [](const std::pair<size_t, float>& entry, size_t value) { return entry.first < value; });
      return prefix[static_cast<size_t>(high - clusters.begin())] -
             prefix[static_cast<size_t>(low - clusters.begin())];
    };
    const std::vector<Utf8Codepoint> codepoints = DecodeUtf8Codepoints(piece);
    const Utf16Text utf16 = BuildUtf16(codepoints, piece.size());
    const std::vector<size_t> boundaries =
        BreakOpportunities(icu, utf16, codepoints, piece.size(), true, &break_iterators);
    size_t best = 0;
    for (size_t boundary : boundaries) {
      if (boundary == 0) {
        continue;
      }
      if (width_range(0, boundary) + ellipsis_width <= max_width + kTextEpsilon) {
        best = boundary;
      } else {
        break;
      }
    }
    std::string text(TrimTrailingSpaces(piece.substr(0, best)));
    text.append(kEllipsis);
    ShapedPiece shaped = shape_piece(text, true, para_level, false);
    line.text = std::move(text);
    line.glyphs = std::move(shaped.glyphs);
    set_line_metrics(line);
    return line;
  };

  size_t paragraph_start = 0;
  while (true) {
    const size_t newline = utf8.find('\n', paragraph_start);
    const size_t paragraph_end = newline == std::string_view::npos ? utf8.size() : newline;
    const std::string_view paragraph =
        utf8.substr(paragraph_start, paragraph_end - paragraph_start);
    if (paragraph.empty()) {
      result.lines.push_back(TextLine{});
    } else {
      const bool wrapping = constrained && wrap_mode != 0;
      const ShapedPiece metrics = shape_piece(paragraph, false, 0, wrapping);
      const float natural_width = measure_glyphs(metrics.glyphs);
      if (!constrained || wrap_mode == 0) {
        TextLine line;
        line.text.assign(paragraph);
        line.rtl = metrics.rtl;
        line.glyphs = metrics.glyphs;
        set_line_metrics(line);
        if (options.ellipsis && constrained && natural_width > options.max_width + kTextEpsilon) {
          line = ellipsize(paragraph, metrics.para_level, metrics.glyphs, options.max_width);
        }
        result.lines.push_back(std::move(line));
      } else {
        // A one-glyph-per-byte HarfBuzz paragraph with no unsafe break flag at
        // the chosen line boundaries can be sliced directly instead of shaping
        // every line again. HarfBuzz's unsafe-to-break flag guarantees that
        // shaping the pieces separately produces the exact same glyphs.
        bool reusable_paragraph = metrics.para_level == 0 && !metrics.rtl &&
                                  metrics.break_unsafe.size() == metrics.glyphs.size() &&
                                  metrics.glyphs.size() == paragraph.size();
        if (reusable_paragraph) {
          for (size_t index = 0; index < metrics.glyphs.size(); ++index) {
            const TextGlyph& glyph = metrics.glyphs[index];
            if (glyph.cluster != index || glyph.by_codepoint || glyph.face != 0 || glyph.rtl) {
              reusable_paragraph = false;
              break;
            }
          }
        }
        std::vector<std::pair<size_t, float>> clusters;
        std::vector<float> prefix;
        if (reusable_paragraph) {
          prefix.resize(metrics.glyphs.size() + 1, 0.0f);
          for (size_t index = 0; index < metrics.glyphs.size(); ++index) {
            prefix[index + 1] =
                prefix[index] + metrics.glyphs[index].x_advance + options.letter_spacing;
          }
        } else {
          clusters.reserve(metrics.glyphs.size());
          for (const TextGlyph& glyph : metrics.glyphs) {
            clusters.emplace_back(glyph.cluster, glyph.x_advance + options.letter_spacing);
          }
          std::sort(clusters.begin(), clusters.end(),
                    [](const std::pair<size_t, float>& a, const std::pair<size_t, float>& b) {
                      return a.first < b.first;
                    });
          prefix.assign(clusters.size() + 1, 0.0f);
          for (size_t index = 0; index < clusters.size(); ++index) {
            prefix[index + 1] = prefix[index] + clusters[index].second;
          }
        }
        auto width_range = [&](size_t begin, size_t end) {
          if (end <= begin) {
            return 0.0f;
          }
          if (reusable_paragraph) {
            const size_t last = prefix.size() - 1;
            return prefix[std::min(end, last)] - prefix[std::min(begin, last)];
          }
          const auto low = std::lower_bound(clusters.begin(), clusters.end(), begin,
                                            [](const std::pair<size_t, float>& entry,
                                               size_t value) { return entry.first < value; });
          const auto high = std::lower_bound(clusters.begin(), clusters.end(), end,
                                             [](const std::pair<size_t, float>& entry,
                                                size_t value) { return entry.first < value; });
          return prefix[static_cast<size_t>(high - clusters.begin())] -
                 prefix[static_cast<size_t>(low - clusters.begin())];
        };
        Utf16Text utf16;
        std::vector<Utf8Codepoint> codepoints;
        if (IsAsciiText(paragraph)) {
          utf16 = BuildAsciiUtf16(paragraph);
        } else {
          codepoints = DecodeUtf8Codepoints(paragraph);
          utf16 = BuildUtf16(codepoints, paragraph.size());
        }
        const std::vector<size_t> opportunities = BreakOpportunities(
            icu, utf16, codepoints, paragraph.size(), wrap_mode >= 2, &break_iterators);
        std::vector<size_t> character_boundaries;
        bool character_boundaries_loaded = false;
        const auto character_boundary_list = [&]() -> const std::vector<size_t>& {
          if (wrap_mode >= 2) {
            return opportunities;
          }
          if (!character_boundaries_loaded) {
            character_boundaries = BreakOpportunities(icu, utf16, codepoints, paragraph.size(),
                                                      true, &break_iterators);
            character_boundaries_loaded = true;
          }
          return character_boundaries;
        };
        size_t line_start = 0;
        size_t opportunity_index = 0;
        while (line_start < paragraph.size()) {
          while (opportunity_index < opportunities.size() &&
                 opportunities[opportunity_index] <= line_start) {
            ++opportunity_index;
          }
          size_t best = line_start;
          for (size_t index = opportunity_index; index < opportunities.size(); ++index) {
            const size_t opportunity = opportunities[index];
            if (opportunity > paragraph.size()) {
              break;
            }
            if (width_range(line_start, opportunity) <= options.max_width + kTextEpsilon) {
              best = opportunity;
            } else {
              break;
            }
          }
          if (best == line_start) {
            const std::vector<size_t>& boundaries = character_boundary_list();
            auto boundary = std::upper_bound(boundaries.begin(), boundaries.end(), line_start);
            // Fill the line greedily with grapheme clusters that fit instead of
            // falling back to one character per line for unbroken words.
            size_t chosen = line_start;
            for (; boundary != boundaries.end(); ++boundary) {
              const size_t candidate = *boundary;
              if (candidate <= line_start) {
                continue;
              }
              if (width_range(line_start, candidate) <= options.max_width + kTextEpsilon) {
                chosen = candidate;
              } else {
                break;
              }
            }
            if (chosen > line_start) {
              best = chosen;
            } else {
              boundary = std::upper_bound(boundaries.begin(), boundaries.end(), line_start);
              if (boundary != boundaries.end()) {
                best = *boundary;
              }
              if (best <= line_start) {
                best = paragraph.size();
              }
            }
          }
          const std::string_view segment = paragraph.substr(line_start, best - line_start);
          TextLine line;
          line.text.assign(segment);
          const bool safe_left =
              line_start == 0 || (reusable_paragraph && metrics.break_unsafe[line_start] == 0);
          const bool safe_right =
              best >= paragraph.size() || (reusable_paragraph && metrics.break_unsafe[best] == 0);
          if (reusable_paragraph && safe_left && safe_right) {
            line.rtl = false;
            line.glyphs.assign(metrics.glyphs.begin() + static_cast<ptrdiff_t>(line_start),
                               metrics.glyphs.begin() + static_cast<ptrdiff_t>(best));
            for (TextGlyph& glyph : line.glyphs) {
              glyph.cluster -= static_cast<uint32_t>(line_start);
            }
          } else {
            ShapedPiece shaped = shape_piece(segment, true, metrics.para_level, false);
            line.rtl = shaped.rtl;
            line.glyphs = std::move(shaped.glyphs);
          }
          set_line_metrics(line);
          result.lines.push_back(std::move(line));
          line_start = best;
        }
      }
    }
    if (newline == std::string_view::npos) {
      break;
    }
    paragraph_start = newline + 1;
  }

  result.width = 0.0f;
  for (const TextLine& line : result.lines) {
    result.width = std::max(result.width, line.width);
  }
  result.height = static_cast<float>(result.lines.size()) * line_height;
  return result;
}

}  // namespace wenyi
