#include "text.h"

#include <utility>

#include "../../prediction/model.h"

namespace epocanva::latin {
namespace {
// Each mapping consumes one letter, optionally a single combining mark. This
// covers the decompositions below without depending on a process locale.
struct Mapping {
  std::string_view lower, upper, base, mark;
};
constexpr Mapping kMappings[] = {
    {u8"á", u8"Á", "a", "\xcc\x81"}, {u8"é", u8"É", "e", "\xcc\x81"},
    {u8"í", u8"Í", "i", "\xcc\x81"}, {u8"ó", u8"Ó", "o", "\xcc\x81"},
    {u8"ú", u8"Ú", "u", "\xcc\x81"}, {u8"ñ", u8"Ñ", "n", "\xcc\x83"},
    {u8"ä", u8"Ä", "a", "\xcc\x88"}, {u8"ö", u8"Ö", "o", "\xcc\x88"},
    {u8"ü", u8"Ü", "u", "\xcc\x88"}, {u8"ß", u8"ẞ", "ss", ""},
};
bool Starts(std::string_view text, std::string_view prefix) {
  return text.substr(0, prefix.size()) == prefix;
}
}  // namespace

bool Parse(std::string_view text, Token* token) {
  *token = {};
  if (text.empty() || text.size() > prediction::kMaxLexemeUtf8Bytes ||
      !prediction::IsValidUtf8(text)) return false;
  Token result;
  if (Starts(text, u8"¿") || Starts(text, u8"¡")) {
    result.leading_utf8 = text.substr(0, 2);
    text.remove_prefix(2);  // UTF-8 bytes
  }
  if (!text.empty() && std::string_view(".,!?;:").find(text.back()) != text.npos) {
    result.trailing_utf8.assign(1, text.back());
    text.remove_suffix(1);
  }
  if (text.empty()) return false;
  bool first_upper = false, other_upper = false, any_lower = false;
  bool separator_pending = false;
  while (!text.empty()) {
    if (text.front() == '-' || text.front() == '\'') {
      if (result.word_utf8.empty() || separator_pending || text.size() == 1) return false;
      result.word_utf8.push_back(text.front());
      result.lower_utf8.push_back(text.front());
      result.key_ascii.push_back(text.front());
      separator_pending = true;
      text.remove_prefix(1);
      continue;
    }
    bool upper = text.front() >= 'A' && text.front() <= 'Z';
    const auto ascii = static_cast<char>(upper ? text.front() + ('a' - 'A') : text.front());
    const Mapping* mapping = nullptr;
    if (ascii >= 'a' && ascii <= 'z') {
      text.remove_prefix(1);
      if (Starts(text, "\xcc")) {
        for (const auto& pair : kMappings) {
          if (pair.base.front() == ascii && !pair.mark.empty() && Starts(text, pair.mark)) {
            mapping = &pair;
            text.remove_prefix(pair.mark.size());
            break;
          }
        }
        if (!mapping) return false;
      }
    } else {
      for (const auto& pair : kMappings) {
        upper = Starts(text, pair.upper);
        if (upper || Starts(text, pair.lower)) {
          mapping = &pair;
          text.remove_prefix(upper ? pair.upper.size() : pair.lower.size());
          break;
        }
      }
      if (!mapping) return false;
    }
    separator_pending = false;
    if (result.word_utf8.empty()) first_upper = upper;
    else other_upper |= upper;
    any_lower |= !upper;
    if (mapping) {
      result.word_utf8 += upper ? mapping->upper : mapping->lower;
      result.lower_utf8 += mapping->lower;
      result.key_ascii += mapping->base;
    } else {
      result.word_utf8 += static_cast<char>(upper ? ascii - ('a' - 'A') : ascii);
      result.lower_utf8 += ascii;
      result.key_ascii += ascii;
    }
  }
  if (separator_pending) return false;
  if (other_upper) result.style = first_upper && !any_lower ? Case::kUpper : Case::kMixed;
  else if (first_upper) result.style = Case::kInitial;
  *token = std::move(result);
  return true;
}

std::string Display(std::string_view word, Case style) {
  if (style != Case::kUpper && style != Case::kInitial) return std::string(word);
  std::string text;
  while (!word.empty()) {
    if (word.front() >= 'a' && word.front() <= 'z') {
      text += static_cast<char>(word.front() - ('a' - 'A'));
      word.remove_prefix(1);
    } else {
      bool matched = false;
      for (const auto& pair : kMappings) {
        if (!Starts(word, pair.lower)) continue;
        text += pair.lower == u8"ß" ? "SS" : pair.upper;
        word.remove_prefix(pair.lower.size());
        matched = true;
        break;
      }
      if (!matched) {
        text += word.front();
        word.remove_prefix(1);
      }
    }
    if (style == Case::kInitial) break;
  }
  text += word;
  return text;
}
}  // namespace epocanva::latin
