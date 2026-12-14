#include "unicode/boundary_map.h"

#include <algorithm>
#include <iterator>
#include <limits>

namespace epocanva::unicode {
namespace {

bool ReadScalar(std::u16string_view text, std::size_t& offset_utf16, char32_t& scalar) {
  scalar = text[offset_utf16++];
  if (scalar < 0xd800 || scalar > 0xdfff) return true;
  if (scalar >= 0xdc00 || offset_utf16 == text.size()) return false;
  const char32_t low = text[offset_utf16++];
  if (low < 0xdc00 || low > 0xdfff) return false;
  scalar = 0x10000 + ((scalar - 0xd800) << 10) + (low - 0xdc00);
  return true;
}

std::size_t WidthUtf8Bytes(char32_t scalar) {
  return scalar < 0x80 ? 1 : scalar < 0x800 ? 2 : scalar < 0x10000 ? 3 : 4;
}

enum class G { Other, CR, LF, Control, L, V, T, LV, LVT, Extend, ZWJ,
               SpacingMark, Prepend, Regional_Indicator };
enum class I { None, Consonant, Extend, Linker };
struct Properties {
  char32_t first, last;
  G gcb;
  I incb;
  bool pictographic;
};
constexpr Properties kRanges[] = {
#include "grapheme_data.inc"
};

Properties Lookup(char32_t scalar) {
  const auto it = std::lower_bound(std::begin(kRanges), std::end(kRanges), scalar,
      [](const Properties& range, char32_t value) { return range.last < value; });
  if (it != std::end(kRanges) && it->first <= scalar) return *it;
  return {scalar, scalar, G::Other, I::None, false};
}

bool Control(G value) { return value == G::Control || value == G::CR || value == G::LF; }

// UAX #29 rev. 49, section 3.1.1. Suffix state avoids rescanning long runs of
// extending marks, Indic linkers and regional indicators for each scalar.
struct Segmenter {
  G previous = G::Other;
  bool odd_ri = false;
  bool pictographic_extend = false, pictographic_zwj = false;
  bool linked = false;

  bool BreakBefore(Properties p) const {
    const G next = p.gcb;
    if (previous == G::CR && next == G::LF) return false;                       // GB3
    if (Control(previous) || Control(next)) return true;                         // GB4-5
    if (previous == G::L && (next == G::L || next == G::V ||
                             next == G::LV || next == G::LVT)) return false;    // GB6
    if ((previous == G::LV || previous == G::V) &&
        (next == G::V || next == G::T)) return false;                           // GB7
    if ((previous == G::LVT || previous == G::T) && next == G::T) return false; // GB8
    if (next == G::Extend || next == G::ZWJ) return false;                      // GB9
    if (next == G::SpacingMark || previous == G::Prepend) return false;         // GB9a/b
    if (linked && p.incb == I::Consonant) return false;                         // GB9c
    if (pictographic_zwj && p.pictographic) return false;                        // GB11
    if (odd_ri && next == G::Regional_Indicator) return false;                   // GB12-13
    return true;                                                               // GB999
  }

  void Consume(Properties p) {
    odd_ri = p.gcb == G::Regional_Indicator && !odd_ri;
    pictographic_zwj = pictographic_extend && p.gcb == G::ZWJ;
    pictographic_extend = p.pictographic || (pictographic_extend && p.gcb == G::Extend);
    if (p.incb != I::Extend) linked = p.incb == I::Linker;
    previous = p.gcb;
  }
};

}  // namespace

std::optional<std::u16string> DecodeUtf8(std::string_view text_utf8) {
  std::u16string result;
  std::size_t offset_bytes = 0;
  while (offset_bytes < text_utf8.size()) {
    const auto lead = static_cast<unsigned char>(text_utf8[offset_bytes++]);
    if (lead < 0x80) {
      result.push_back(lead);
      continue;
    }
    if (lead < 0xc2 || lead > 0xf4) return std::nullopt;
    const unsigned trailing_bytes = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
    char32_t scalar = lead & (0x3f >> trailing_bytes);
    for (unsigned byte = 0; byte < trailing_bytes; ++byte) {
      if (offset_bytes == text_utf8.size()) return std::nullopt;
      const auto continuation = static_cast<unsigned char>(text_utf8[offset_bytes++]);
      if ((continuation & 0xc0) != 0x80) return std::nullopt;
      scalar = (scalar << 6) | (continuation & 0x3f);
    }
    if (scalar > 0x10ffff || (scalar >= 0xd800 && scalar <= 0xdfff) ||
        WidthUtf8Bytes(scalar) != trailing_bytes + 1) return std::nullopt;
    if (scalar < 0x10000) {
      result.push_back(static_cast<char16_t>(scalar));
    } else {
      scalar -= 0x10000;
      result.push_back(static_cast<char16_t>(0xd800 + (scalar >> 10)));
      result.push_back(static_cast<char16_t>(0xdc00 + (scalar & 1023)));
    }
  }
  return result;
}

std::optional<std::string> EncodeUtf8(std::u16string_view text_utf16) {
  std::string result;
  for (std::size_t offset_utf16 = 0; offset_utf16 < text_utf16.size();) {
    char32_t scalar;
    if (!ReadScalar(text_utf16, offset_utf16, scalar)) return std::nullopt;
    if (scalar < 0x80) {
      result.push_back(static_cast<char>(scalar));
      continue;
    }
    const auto trailing_bytes = WidthUtf8Bytes(scalar) - 1;
    const auto prefix = trailing_bytes == 1 ? 0xc0 : trailing_bytes == 2 ? 0xe0 : 0xf0;
    result.push_back(static_cast<char>(prefix | (scalar >> (6 * trailing_bytes))));
    for (auto remaining_bytes = trailing_bytes; remaining_bytes > 0; --remaining_bytes) {
      result.push_back(static_cast<char>(0x80 | ((scalar >> (6 * (remaining_bytes - 1))) & 63)));
    }
  }
  return result;
}

std::optional<BoundaryMap> BoundaryMap::FromUtf8(std::string_view text_utf8) {
  auto decoded = DecodeUtf8(text_utf8);
  return decoded ? FromUtf16(*decoded) : std::nullopt;
}

std::optional<BoundaryMap> BoundaryMap::FromUtf16(std::u16string_view text_utf16) {
  BoundaryMap map;
  Segmenter segmenter;
  std::size_t utf8_bytes = 0, utf16 = 0;
  while (utf16 < text_utf16.size()) {
    const auto start_utf16 = utf16;
    char32_t scalar;
    if (!ReadScalar(text_utf16, utf16, scalar)) return std::nullopt;
    const auto properties = Lookup(scalar);
    map.scalars_.push_back({utf8_bytes, start_utf16});
    if (start_utf16 == 0 || segmenter.BreakBefore(properties))
      map.graphemes_utf16_.push_back(start_utf16);
    segmenter.Consume(properties);
    const auto width_bytes = WidthUtf8Bytes(scalar);
    if (width_bytes > std::numeric_limits<std::size_t>::max() - utf8_bytes) return std::nullopt;
    utf8_bytes += width_bytes;
  }
  map.scalars_.push_back({utf8_bytes, utf16});
  map.graphemes_utf16_.push_back(utf16);
  return map;
}

std::optional<std::size_t> BoundaryMap::ToUtf16(std::size_t offset_utf8_bytes) const {
  const auto it = std::lower_bound(scalars_.begin(), scalars_.end(), offset_utf8_bytes,
      [](Point p, std::size_t bytes) { return p.utf8_bytes < bytes; });
  if (it == scalars_.end() || it->utf8_bytes != offset_utf8_bytes) return std::nullopt;
  return it->utf16;
}

std::optional<std::size_t> BoundaryMap::ToUtf8Bytes(std::size_t offset_utf16) const {
  const auto it = std::lower_bound(scalars_.begin(), scalars_.end(), offset_utf16,
      [](Point p, std::size_t utf16) { return p.utf16 < utf16; });
  if (it == scalars_.end() || it->utf16 != offset_utf16) return std::nullopt;
  return it->utf8_bytes;
}

bool BoundaryMap::IsGraphemeBoundary(std::size_t offset_utf16) const {
  return std::binary_search(graphemes_utf16_.begin(), graphemes_utf16_.end(), offset_utf16);
}

bool BoundaryMap::IsSelection(RangeUtf16 selection) const {
  return selection.start_utf16 <= selection.end_utf16 &&
         IsGraphemeBoundary(selection.start_utf16) && IsGraphemeBoundary(selection.end_utf16);
}

std::optional<RangeUtf16> BoundaryMap::SelectionFromUtf8Bytes(RangeUtf8Bytes bytes) const {
  const auto start = ToUtf16(bytes.start_utf8_bytes);
  const auto end = ToUtf16(bytes.end_utf8_bytes);
  if (!start || !end || !IsSelection({*start, *end})) return std::nullopt;
  return RangeUtf16{*start, *end};
}

std::optional<RangeUtf8Bytes> BoundaryMap::SelectionToUtf8Bytes(RangeUtf16 selection) const {
  if (!IsSelection(selection)) return std::nullopt;
  // Every grapheme boundary is also a recorded scalar boundary.
  return RangeUtf8Bytes{*ToUtf8Bytes(selection.start_utf16), *ToUtf8Bytes(selection.end_utf16)};
}

std::optional<std::size_t> BoundaryMap::Previous(std::size_t offset_utf16) const {
  const auto it = std::lower_bound(graphemes_utf16_.begin(), graphemes_utf16_.end(), offset_utf16);
  if (it == graphemes_utf16_.begin() || it == graphemes_utf16_.end() || *it != offset_utf16)
    return std::nullopt;
  return *std::prev(it);
}

std::optional<std::size_t> BoundaryMap::Next(std::size_t offset_utf16) const {
  const auto it = std::lower_bound(graphemes_utf16_.begin(), graphemes_utf16_.end(), offset_utf16);
  if (it == graphemes_utf16_.end() || *it != offset_utf16 || std::next(it) == graphemes_utf16_.end())
    return std::nullopt;
  return *std::next(it);
}

}  // namespace epocanva::unicode
