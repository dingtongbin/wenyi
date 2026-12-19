// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

namespace wenyi {

// Coarse OpenType face style used to choose a fallback face whose weight and
// slant best match the primary face of a Font. `weight` follows OS/2
// usWeightClass (1..1000, 400 when absent). `family` is the typographic
// family name (name ID 16) or legacy family name (name ID 1), used to keep
// fallback chain priority within the first covering family.
struct FontStyleInfo {
  uint16_t weight = 400;
  bool italic = false;
  bool oblique = false;
  std::string family;
};

namespace font_style_detail {

inline uint16_t ReadU16(const uint8_t* data) {
  return static_cast<uint16_t>((static_cast<uint16_t>(data[0]) << 8) | data[1]);
}

inline uint32_t ReadU32(const uint8_t* data) {
  return (static_cast<uint32_t>(data[0]) << 24) | (static_cast<uint32_t>(data[1]) << 16) |
         (static_cast<uint32_t>(data[2]) << 8) | static_cast<uint32_t>(data[3]);
}

inline void AppendUtf8(uint32_t codepoint, std::string* out) {
  if (codepoint <= 0x7Fu) {
    out->push_back(static_cast<char>(codepoint));
  } else if (codepoint <= 0x7FFu) {
    out->push_back(static_cast<char>(0xC0u | (codepoint >> 6)));
    out->push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
  } else if (codepoint <= 0xFFFFu) {
    out->push_back(static_cast<char>(0xE0u | (codepoint >> 12)));
    out->push_back(static_cast<char>(0x80u | ((codepoint >> 6) & 0x3Fu)));
    out->push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
  } else {
    out->push_back(static_cast<char>(0xF0u | (codepoint >> 18)));
    out->push_back(static_cast<char>(0x80u | ((codepoint >> 12) & 0x3Fu)));
    out->push_back(static_cast<char>(0x80u | ((codepoint >> 6) & 0x3Fu)));
    out->push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
  }
}

// Decodes a name-table string from the Windows Unicode or Mac Roman
// encodings used by system fonts. Returns false for unsupported encodings.
inline bool DecodeSfntNameString(const uint8_t* data, size_t length, uint16_t platform_id,
                                 uint16_t encoding_id, std::string* out) {
  if (data == nullptr || out == nullptr) {
    return false;
  }
  out->clear();
  if (platform_id == 0 || platform_id == 3) {
    size_t index = 0;
    while (index + 1 < length) {
      uint32_t value = ReadU16(data + index);
      index += 2;
      if (value == 0) {
        break;
      }
      if (value >= 0xD800u && value <= 0xDBFFu && index + 1 < length) {
        const uint32_t low = ReadU16(data + index);
        if (low >= 0xDC00u && low <= 0xDFFFu) {
          index += 2;
          value = 0x10000u + ((value - 0xD800u) << 10) + (low - 0xDC00u);
        }
      }
      AppendUtf8(value, out);
    }
    return true;
  }
  if (platform_id == 1 && encoding_id == 0) {
    for (size_t index = 0; index < length; ++index) {
      if (data[index] == 0) {
        break;
      }
      out->push_back(data[index] < 0x80u ? static_cast<char>(data[index]) : '?');
    }
    return true;
  }
  return false;
}

inline int FontNameRank(uint16_t name_id, uint16_t platform_id, uint16_t encoding_id,
                        uint16_t language_id) {
  int rank = name_id == 16 ? 100 : (name_id == 1 ? 50 : -1);
  if (rank < 0) {
    return -1;
  }
  if (platform_id == 3) {
    rank += (language_id == 0x0409u ? 20 : 10);
    if (encoding_id == 1 || encoding_id == 10) {
      rank += 2;
    }
  } else if (platform_id == 0) {
    rank += 5;
  } else if (platform_id == 1 && encoding_id == 0 && language_id == 0) {
    rank += 1;
  } else {
    return -1;
  }
  return rank;
}

inline void TrimFamilyName(std::string* family) {
  size_t begin = 0;
  while (begin < family->size() && (static_cast<unsigned char>((*family)[begin]) <= 0x20u)) {
    ++begin;
  }
  size_t end = family->size();
  while (end > begin && (static_cast<unsigned char>((*family)[end - 1]) <= 0x20u)) {
    --end;
  }
  if (begin != 0 || end != family->size()) {
    *family = family->substr(begin, end - begin);
  }
}

}  // namespace font_style_detail

inline bool SameFontFamily(const std::string& lhs, const std::string& rhs) {
  if (lhs.empty() || rhs.empty() || lhs.size() != rhs.size()) {
    return false;
  }
  for (size_t index = 0; index < lhs.size(); ++index) {
    unsigned char left = static_cast<unsigned char>(lhs[index]);
    unsigned char right = static_cast<unsigned char>(rhs[index]);
    if (left >= 'A' && left <= 'Z') {
      left = static_cast<unsigned char>(left - 'A' + 'a');
    }
    if (right >= 'A' && right <= 'Z') {
      right = static_cast<unsigned char>(right - 'A' + 'a');
    }
    if (left != right) {
      return false;
    }
  }
  return true;
}

// Reads OS/2 weight/fsSelection, head macStyle, post italicAngle and the
// family name from the first face of an SFNT or TTC buffer. Returns false for
// a malformed header; `out` is reset to 400 upright first so callers always
// have a safe default.
inline bool ReadSfntStyleInfo(const uint8_t* data, size_t size, FontStyleInfo* out) {
  if (out == nullptr) {
    return false;
  }
  *out = FontStyleInfo{};
  if (data == nullptr || size < 12) {
    return false;
  }
  const auto in_range = [size](uint64_t offset, uint64_t length) {
    return offset <= size && length <= size - offset;
  };
  uint32_t tag = font_style_detail::ReadU32(data);
  uint64_t font_offset = 0;
  if (tag == 0x74746366u) {  // ttcf
    if (size < 16) {
      return false;
    }
    const uint32_t version = font_style_detail::ReadU32(data + 4);
    if (version != 0x00010000u && version != 0x00020000u) {
      return false;
    }
    const uint32_t count = font_style_detail::ReadU32(data + 8);
    if (count == 0 || uint64_t(count) * 4 > size - 12) {
      return false;
    }
    font_offset = font_style_detail::ReadU32(data + 12);
    if (!in_range(font_offset, 12)) {
      return false;
    }
    tag = font_style_detail::ReadU32(data + font_offset);
  }
  if (tag != 0x00010000u && tag != 0x31000000u && tag != 0x74727565u && tag != 0x4F54544Fu &&
      tag != 0x74797031u) {
    return false;
  }
  const uint16_t num_tables = font_style_detail::ReadU16(data + font_offset + 4);
  const uint64_t directory_end = font_offset + 12 + uint64_t(num_tables) * 16;
  if (num_tables == 0 || directory_end > size) {
    return false;
  }
  uint32_t os2_offset = 0;
  uint32_t os2_length = 0;
  uint32_t head_offset = 0;
  uint32_t head_length = 0;
  uint32_t post_offset = 0;
  uint32_t post_length = 0;
  uint32_t name_offset = 0;
  uint32_t name_length = 0;
  for (uint16_t index = 0; index < num_tables; ++index) {
    const uint8_t* record = data + font_offset + 12 + static_cast<size_t>(index) * 16;
    const uint32_t table_tag = font_style_detail::ReadU32(record);
    const uint32_t table_offset = font_style_detail::ReadU32(record + 8);
    const uint32_t table_length = font_style_detail::ReadU32(record + 12);
    if (!in_range(table_offset, table_length)) {
      return false;
    }
    if (table_tag == 0x4F532F32u && os2_length == 0) {  // OS/2
      os2_offset = table_offset;
      os2_length = table_length;
    } else if (table_tag == 0x68656164u && head_length == 0) {  // head
      head_offset = table_offset;
      head_length = table_length;
    } else if (table_tag == 0x706F7374u && post_length == 0) {  // post
      post_offset = table_offset;
      post_length = table_length;
    } else if (table_tag == 0x6E616D65u && name_length == 0) {  // name
      name_offset = table_offset;
      name_length = table_length;
    }
  }
  if (name_length >= 6) {
    const uint16_t record_count = font_style_detail::ReadU16(data + name_offset + 2);
    const uint16_t storage_offset = font_style_detail::ReadU16(data + name_offset + 4);
    const uint64_t records_end = 6 + uint64_t(record_count) * 12;
    if (records_end <= name_length) {
      int best_rank = -1;
      uint32_t best_offset = 0;
      uint32_t best_length = 0;
      uint16_t best_platform = 0;
      uint16_t best_encoding = 0;
      for (uint16_t index = 0; index < record_count; ++index) {
        const uint8_t* record = data + name_offset + 6 + static_cast<size_t>(index) * 12;
        const uint16_t platform = font_style_detail::ReadU16(record);
        const uint16_t encoding = font_style_detail::ReadU16(record + 2);
        const uint16_t language = font_style_detail::ReadU16(record + 4);
        const uint16_t name_id = font_style_detail::ReadU16(record + 6);
        const uint16_t string_length = font_style_detail::ReadU16(record + 8);
        const uint16_t string_offset = font_style_detail::ReadU16(record + 10);
        const int rank = font_style_detail::FontNameRank(name_id, platform, encoding, language);
        if (rank <= best_rank) {
          continue;
        }
        const uint64_t absolute = uint64_t(storage_offset) + string_offset;
        if (absolute > name_length || string_length > name_length - absolute) {
          continue;
        }
        best_rank = rank;
        best_offset = static_cast<uint32_t>(name_offset + absolute);
        best_length = string_length;
        best_platform = platform;
        best_encoding = encoding;
      }
      if (best_rank >= 0) {
        std::string family;
        if (font_style_detail::DecodeSfntNameString(data + best_offset, best_length, best_platform,
                                                    best_encoding, &family)) {
          font_style_detail::TrimFamilyName(&family);
          out->family = std::move(family);
        }
      }
    }
  }
  bool weight_known = false;
  bool fs_italic = false;
  bool fs_oblique = false;
  bool fs_bold = false;
  if (os2_length >= 6) {
    const uint16_t weight = font_style_detail::ReadU16(data + os2_offset + 4);
    if (weight >= 1 && weight <= 1000) {
      out->weight = weight;
      weight_known = true;
    }
  }
  if (os2_length >= 64) {
    const uint16_t selection = font_style_detail::ReadU16(data + os2_offset + 62);
    fs_italic = (selection & 0x0001u) != 0;
    fs_bold = (selection & 0x0020u) != 0;
    fs_oblique = (selection & 0x0200u) != 0;
  }
  bool mac_italic = false;
  bool mac_bold = false;
  if (head_length >= 46) {
    const uint16_t mac_style = font_style_detail::ReadU16(data + head_offset + 44);
    mac_bold = (mac_style & 0x0001u) != 0;
    mac_italic = (mac_style & 0x0002u) != 0;
  }
  bool post_slanted = false;
  if (post_length >= 8) {
    post_slanted = font_style_detail::ReadU32(data + post_offset + 4) != 0;
  }
  if (!weight_known && (fs_bold || mac_bold)) {
    out->weight = 700;
  }
  if (fs_oblique && !fs_italic) {
    out->oblique = true;
  } else if (fs_italic || mac_italic || post_slanted) {
    out->italic = true;
  }
  return true;
}

// Lower is better. A slanted/upright mismatch outranks weight distance so an
// italic heading keeps italic fallback faces when any covering face provides
// them; italic and oblique faces are preferred over upright faces but remain
// interchangeable when no exact slant match exists. Equal scores preserve the
// provider's deterministic fallback order.
inline int FontStyleMatchScore(const FontStyleInfo& requested, const FontStyleInfo& candidate) {
  const bool requested_slanted = requested.italic || requested.oblique;
  const bool candidate_slanted = candidate.italic || candidate.oblique;
  int score = 0;
  if (requested_slanted != candidate_slanted) {
    score += 1 << 20;
  } else if (requested_slanted &&
             (requested.italic != candidate.italic || requested.oblique != candidate.oblique)) {
    score += 64;
  }
  const int delta = static_cast<int>(requested.weight) - static_cast<int>(candidate.weight);
  score += delta < 0 ? -delta : delta;
  return score;
}

}  // namespace wenyi
