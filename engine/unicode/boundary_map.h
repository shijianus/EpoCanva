#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace epocanva::unicode {

// Strict Unicode scalar encodings. No normalization, substitution or NUL terminator.
std::optional<std::u16string> DecodeUtf8(std::string_view text_utf8);
std::optional<std::string> EncodeUtf8(std::u16string_view text_utf16);

struct RangeUtf8Bytes {
  std::size_t start_utf8_bytes = 0;
  std::size_t end_utf8_bytes = 0;  // exclusive
};

struct RangeUtf16 {
  std::size_t start_utf16 = 0;
  std::size_t end_utf16 = 0;  // exclusive
  bool collapsed() const { return start_utf16 == end_utf16; }
  bool operator==(RangeUtf16 other) const {
    return start_utf16 == other.start_utf16 && end_utf16 == other.end_utf16;
  }
};

// Unicode 18.0 default extended grapheme clusters. Supply a complete snapshot,
// including enough context to know the start-of-text state. No text is retained.
class BoundaryMap {
 public:
  static std::optional<BoundaryMap> FromUtf8(std::string_view text_utf8);
  static std::optional<BoundaryMap> FromUtf16(std::u16string_view text_utf16);

  // Exact scalar boundaries, including both document ends. Never round.
  std::optional<std::size_t> ToUtf16(std::size_t offset_utf8_bytes) const;
  std::optional<std::size_t> ToUtf8Bytes(std::size_t offset_utf16) const;

  bool IsGraphemeBoundary(std::size_t offset_utf16) const;
  bool IsSelection(RangeUtf16 selection) const;
  // These conversions additionally require ordered whole-grapheme endpoints.
  std::optional<RangeUtf16> SelectionFromUtf8Bytes(RangeUtf8Bytes bytes) const;
  std::optional<RangeUtf8Bytes> SelectionToUtf8Bytes(RangeUtf16 selection) const;
  // Require a grapheme boundary. Return nullopt at the respective document edge.
  std::optional<std::size_t> Previous(std::size_t offset_utf16) const;
  std::optional<std::size_t> Next(std::size_t offset_utf16) const;

 private:
  BoundaryMap() = default;
  struct Point { std::size_t utf8_bytes, utf16; };
  std::vector<Point> scalars_;
  std::vector<std::size_t> graphemes_utf16_;
};

}  // namespace epocanva::unicode
