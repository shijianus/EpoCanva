// Shared weighted optimal-string-alignment recurrence for ASCII lookup keys.
// Input columns count UTF-8 bytes of the key, never bytes of the source token.
#ifndef EPOCANVA_KEYBOARD_EDIT_COST_H_
#define EPOCANVA_KEYBOARD_EDIT_COST_H_

#include <cstddef>
#include <string_view>
#include <tuple>

#include "keyboard_model.h"

namespace epocanva::keyboard {
struct EditCost {
  unsigned edits = 0;
  unsigned cost = 0;  // hundredths of an edit
};

inline EditCost AlignmentCell(unsigned substitution_cost, std::string_view key,
                              std::size_t end_utf8_byte, char letter, char previous_letter,
                              const EditCost* current, const EditCost* previous,
                              const EditCost* previous_previous) {
  const auto plus = [](EditCost a, unsigned edits, unsigned cost) {
    return EditCost{a.edits + edits, a.cost + cost};
  };
  const auto minimum = [](EditCost a, EditCost b) {
    return std::tie(a.edits, a.cost) < std::tie(b.edits, b.cost) ? a : b;
  };
  const char typed = key[end_utf8_byte - 1];
  auto best = plus(previous[end_utf8_byte - 1], letter == typed ? 0u : 1u, substitution_cost);
  best = minimum(best, plus(previous[end_utf8_byte], 1, 100));
  best = minimum(best, plus(current[end_utf8_byte - 1], 1, 100));
  if (previous_previous && end_utf8_byte >= 2 && letter == key[end_utf8_byte - 2] &&
      previous_letter == typed && letter != previous_letter) {
    best = minimum(best, plus(previous_previous[end_utf8_byte - 2], 1, 80));
  }
  return best;
}
}  // namespace epocanva::keyboard
#endif
