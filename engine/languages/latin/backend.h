#ifndef EPOCANVA_LANGUAGES_LATIN_BACKEND_H_
#define EPOCANVA_LANGUAGES_LATIN_BACKEND_H_

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "../../candidates/candidate_contract.h"
#include "../../keyboard/keyboard_model.h"
#include "../../prediction/model.h"

namespace epocanva::latin {
// The embedding adapter pins and verifies the three files before Create.
// Spell executes the matching Hunspell rules including forbidden-word checks.
// No platform objects, paths, user text caches or learning store in the index.
enum class Verdict { kAccepted, kUnknown, kBlocked };
using Spell = std::function<Verdict(std::string_view)>;
struct Suggestion {
  std::string text_utf8;
  candidates::Source source = candidates::Source::kWord;
  prediction::LexemeId id = 0;  // zero for dictionary-only forms
  double score = 0;
};
struct Result {
  bool complete = true;
  std::vector<Suggestion> rows;  // ranked lexical rows, excludes the raw tier
};
class Backend {
 public:
  static std::unique_ptr<Backend> Create(std::string_view language,
      std::string_view dictionary_utf8, std::string_view frequency_tsv_utf8,
      const std::string& frequency_sha256, Spell spell);
  ~Backend();
  Backend(const Backend&) = delete;
  Backend& operator=(const Backend&) = delete;
  std::shared_ptr<const prediction::Model> model() const;
  // Accepts one word with optional punctuation. Applies the loaded affix and
  // compound rules too, even when the surface has no corpus counts.
  bool Accepts(std::string_view raw_utf8) const;
  // Strict UTF-8 at the session boundary. Unhandled tokens stay literal.
  static std::string Preedit(std::string_view raw_utf8);
  Result Suggest(std::string_view raw_utf8, keyboard::Layout layout,
                 std::size_t max_records, std::size_t search_budget) const;
 private:
  struct Impl;
  explicit Backend(std::unique_ptr<Impl> impl);
  std::unique_ptr<const Impl> impl_;
};
}  // namespace epocanva::latin
#endif
