#ifndef EPOCANVA_LATIN_TEXT_H_
#define EPOCANVA_LATIN_TEXT_H_

#include <string>
#include <string_view>

namespace epocanva::latin {
// Scoped NFC and casing for the ES/DE alphabets. Other text remains literal.
// Key is a lossy ASCII search projection. Never commit it or use it as an ID.
enum class Case { kLower, kInitial, kUpper, kMixed };
struct Token {
  std::string leading_utf8, trailing_utf8;
  std::string word_utf8, lower_utf8, key_ascii;
  Case style = Case::kLower;
};
bool Parse(std::string_view text_utf8, Token* token);
std::string Display(std::string_view word_utf8, Case style);
}  // namespace epocanva::latin
#endif
