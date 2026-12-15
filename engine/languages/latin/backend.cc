#include "backend.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <utility>

#include "../../keyboard/edit_cost.h"
#include "../../lexical_service/ranked_index.h"
#include "text.h"

namespace epocanva::latin {
namespace {
constexpr std::size_t kMaxWords = 160000;
constexpr std::size_t kMaxFileBytes = 16 * 1024 * 1024;
constexpr std::size_t kMaxKeyBytes = 32;  // fuzzy search only, folded ASCII UTF-8 bytes
constexpr std::size_t kMaxStates = 250000;
constexpr std::size_t kMaxPrefixRows = 128;
constexpr unsigned kRadius = 2;

struct Word {
  std::string lower_utf8;
  std::string key_ascii;
  prediction::LexemeId id = 0;  // corpus ID, never derived from the lossy search key
  std::uint64_t count = 0;
  bool title_entry = false;  // exact accented lower identity has a title-case dictionary entry
};
using Index = lexical::detail::RankedIndex<Word>;

bool Before(const Suggestion& a, const Suggestion& b) {
  return a.score != b.score ? a.score > b.score : a.text_utf8 < b.text_utf8;
}

void Insert(Result* result, Suggestion row, std::size_t cap) {
  auto& rows = result->rows;
  if (rows.size() == cap && !Before(row, rows.back())) return;
  const auto prior = std::find_if(rows.begin(), rows.end(), [&](const auto& other) {
    return other.text_utf8 == row.text_utf8;
  });
  if (prior != rows.end()) {
    if (!Before(row, *prior)) return;
    rows.erase(prior);
  }
  rows.insert(std::lower_bound(rows.begin(), rows.end(), row, Before), std::move(row));
  if (rows.size() > cap) rows.pop_back();
}

// Flat preorder trie over sorted folded keys. Each node owns a range of exact
// dictionary rows (including accent collisions) and a skip past all children.
// Traversal never scans the lexicon or allocates one DP row per visited edge.
struct Node {
  std::uint32_t skip_node, first_row, end_row;
  std::uint8_t depth_utf8_bytes;
  char letter;
};
void BuildTrie(const std::vector<Word>& words, std::uint32_t first, std::uint32_t end,
               std::size_t depth_utf8_bytes, std::vector<Node>* trie) {
  if (depth_utf8_bytes == kMaxKeyBytes + kRadius) return;
  while (first < end) {
    const char letter = words[first].key_ascii[depth_utf8_bytes];
    auto next = first + 1;
    while (next < end && words[next].key_ascii[depth_utf8_bytes] == letter) ++next;
    auto children = first;
    while (children < next && words[children].key_ascii.size() == depth_utf8_bytes + 1)
      ++children;
    const auto node = trie->size();
    trie->push_back({0, first, children, static_cast<std::uint8_t>(depth_utf8_bytes + 1), letter});
    BuildTrie(words, children, next, depth_utf8_bytes + 1, trie);
    (*trie)[node].skip_node = static_cast<std::uint32_t>(trie->size());
    first = next;
  }
}

// Share the English optimal-string-alignment cell and keyboard geometry. Only
// the band within two edits can contribute. One search state pays for one
// alignment cell or one terminal row inspected, including rejected forms.
template<class Visit>
bool Fuzzy(const std::vector<Node>& trie, std::string_view input, keyboard::Layout layout,
           std::size_t budget, std::size_t* used, Visit visit) {
  using Cell = keyboard::EditCost;
  using Row = std::array<Cell, kMaxKeyBytes + 1>;
  std::array<Row, kMaxKeyBytes + kRadius + 1> rows{};
  std::array<char, kMaxKeyBytes + kRadius + 1> letters{};
  const auto bytes = input.size();
  // A folded key contains lowercase letters and ASCII separators only. Compute
  // geometry once for each letter and input column, outside the trie traversal.
  std::array<std::array<unsigned, kMaxKeyBytes>, 26> substitutions{};
  for (std::size_t letter = 0; letter < substitutions.size(); ++letter) {
    for (std::size_t column_byte = 0; column_byte < bytes; ++column_byte)
      substitutions[letter][column_byte] = keyboard::SubstitutionCost(
          layout, static_cast<char>('a' + letter), input[column_byte]);
  }
  for (unsigned i = 0; i <= bytes; ++i) rows[0][i] = {i, i * 100};
  for (std::size_t ordinal = 0; ordinal < trie.size();) {
    const auto& node = trie[ordinal];
    const unsigned depth = node.depth_utf8_bytes;
    const auto begin_byte = depth > kRadius ? depth - kRadius : 1u;
    const auto end_byte = std::min<std::size_t>(bytes, depth + kRadius);
    const auto states = end_byte - begin_byte + 1;
    if (states > budget - *used) return false;
    *used += states;
    letters[depth] = node.letter;
    auto& row = rows[depth];
    row[begin_byte - 1] = {depth, depth * 100};
    if (end_byte < bytes) row[end_byte + 1] = {kRadius + 1, 0};
    unsigned minimum = depth;
    for (auto column_byte = begin_byte; column_byte <= end_byte; ++column_byte) {
      const auto cost = node.letter >= 'a' && node.letter <= 'z'
          ? substitutions[node.letter - 'a'][column_byte - 1]
          : keyboard::SubstitutionCost(layout, node.letter, input[column_byte - 1]);
      row[column_byte] = keyboard::AlignmentCell(cost, input, column_byte, node.letter,
          letters[depth - 1], row.data(), rows[depth - 1].data(),
          depth > 1 ? rows[depth - 2].data() : nullptr);
      minimum = std::min(minimum, row[column_byte].edits);
    }
    if (end_byte == bytes && row[bytes].edits > 0 && row[bytes].edits <= kRadius) {
      for (auto i = node.first_row; i < node.end_row; ++i) {
        if (*used == budget) return false;
        ++*used;
        visit(i, row[bytes]);
      }
    }
    ordinal = minimum > kRadius || depth == bytes + kRadius ? node.skip_node : ordinal + 1;
  }
  return true;
}

bool Plain(const Token& token) {
  return token.leading_utf8.empty() && token.trailing_utf8.empty() &&
         token.style != Case::kMixed;
}

bool PositiveInteger(std::string_view bytes, std::uint64_t* value) {
  if (bytes.empty()) return false;
  const auto end = bytes.data() + bytes.size();
  const auto result = std::from_chars(bytes.data(), end, *value);
  return result.ec == std::errc{} && result.ptr == end && *value != 0;
}

std::string_view TakeLine(std::string_view& bytes) {
  const auto lf_byte = bytes.find('\n');
  const auto line = bytes.substr(0, lf_byte);
  bytes.remove_prefix(lf_byte == bytes.npos ? bytes.size() : lf_byte + 1);
  return line;
}
}  // namespace

struct Backend::Impl {
  std::shared_ptr<const prediction::Model> model;
  std::vector<Word> words;
  Index prefixes;
  std::vector<Node> trie;
  Spell spell;
  bool german = false;
  double log_total = 0;
};

Backend::Backend(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Backend::~Backend() = default;

std::unique_ptr<Backend> Backend::Create(std::string_view language,
    std::string_view dictionary_utf8, std::string_view frequency_tsv_utf8,
    const std::string& frequency_sha256, Spell spell) {
  if ((language != "es" && language != "de") || !spell || frequency_sha256.size() != 64 ||
      !std::all_of(frequency_sha256.begin(), frequency_sha256.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
      })) return nullptr;
  for (const auto file : {dictionary_utf8, frequency_tsv_utf8}) {
    if (file.empty() || file.size() > kMaxFileBytes || file.find('\0') != file.npos ||
        file.find('\r') != file.npos || !prediction::IsValidUtf8(file)) return nullptr;
  }
  if (frequency_tsv_utf8.back() != '\n') return nullptr;
  try {
    auto impl = std::make_unique<Impl>();
    impl->spell = std::move(spell);
    impl->german = language == "de";
    prediction::ModelRecords records;
    records.metadata.source = prediction::SourceKind::kProductionCorpus;
    records.metadata.source_fingerprint = frequency_sha256;
    // Model v1 stores lowercase normalized tokens. The dictionary decides
    // whether each cased surface (including an inflection) may be displayed.
    std::unordered_map<std::string, std::size_t> known;
    std::uint64_t prior_count = std::numeric_limits<std::uint64_t>::max();
    while (!frequency_tsv_utf8.empty()) {
      const auto line = TakeLine(frequency_tsv_utf8);
      const auto tab_byte = line.find('\t');
      std::uint64_t count = 0;
      if (!tab_byte || tab_byte == line.npos || !PositiveInteger(line.substr(tab_byte + 1), &count) ||
          count > prior_count) return nullptr;
      prior_count = count;
      Token token;
      if (!Parse(line.substr(0, tab_byte), &token) || !Plain(token)) continue;
      const auto id = prediction::StableLexemeId(language, token.lower_utf8);
      if (!id || count > std::numeric_limits<std::uint64_t>::max() - records.metadata.unigram_total ||
          !known.emplace(token.lower_utf8, impl->words.size()).second || known.size() > kMaxWords)
        return nullptr;
      records.metadata.unigram_total += count;
      records.lexicon.push_back({id, std::string(language), token.lower_utf8, prediction::TokenKind::kWord});
      records.unigrams.push_back({id, count});
      impl->words.push_back({std::move(token.lower_utf8), std::move(token.key_ascii), id, count});
    }
    if (records.lexicon.empty()) return nullptr;
    records.metadata.lexeme_count = records.lexicon.size();
    impl->log_total = std::log(static_cast<double>(records.metadata.unigram_total) +
                               static_cast<double>(records.lexicon.size()) + 1.0);
    std::uint64_t entries = 0;
    if (!PositiveInteger(TakeLine(dictionary_utf8), &entries) || entries > kMaxWords) return nullptr;
    while (!dictionary_utf8.empty()) {
      const auto line = TakeLine(dictionary_utf8);
      // igerman98 includes an indented licence block before the first entry.
      if (line.empty() || line.front() == '\t') continue;
      if (entries == 0) return nullptr;
      --entries;
      Token token;
      if (!Parse(line.substr(0, line.find_first_of("/\t ")), &token) || !Plain(token)) continue;
      const auto entry = known.emplace(token.lower_utf8, impl->words.size());
      if (known.size() > kMaxWords) return nullptr;
      if (entry.second)
        impl->words.push_back({std::move(token.lower_utf8), std::move(token.key_ascii), 0, 0});
      if (token.style == Case::kInitial) impl->words[entry.first->second].title_entry = true;
    }
    if (entries) return nullptr;
    known.clear();
    impl->model = prediction::Model::FromRecords(records);
    if (!impl->model) return nullptr;
    auto& words = impl->words;
    std::sort(words.begin(), words.end(), [](const auto& a, const auto& b) {
      if (a.key_ascii != b.key_ascii) return a.key_ascii < b.key_ascii;
      return a.lower_utf8 < b.lower_utf8;
    });
    BuildTrie(words, 0, static_cast<std::uint32_t>(words.size()), 0, &impl->trie);
    std::vector<Index::Entry> prefix_entries;
    prefix_entries.reserve(words.size());
    for (std::size_t row = 0; row < words.size(); ++row)
      prefix_entries.push_back({words[row].key_ascii, row});
    impl->prefixes.Build(std::move(prefix_entries), &words);
    return std::unique_ptr<Backend>(new Backend(std::move(impl)));
  } catch (...) {
    return nullptr;
  }
}

std::shared_ptr<const prediction::Model> Backend::model() const { return impl_->model; }

bool Backend::Accepts(std::string_view raw_utf8) const {
  Token token;
  return Parse(raw_utf8, &token) && impl_->spell(token.word_utf8) == Verdict::kAccepted;
}

std::string Backend::Preedit(std::string_view raw_utf8) {
  if (!prediction::IsValidUtf8(raw_utf8)) return {};
  Token token;
  if (!Parse(raw_utf8, &token)) return std::string(raw_utf8);
  return token.leading_utf8 + token.word_utf8 + token.trailing_utf8;
}

Result Backend::Suggest(std::string_view raw_utf8, keyboard::Layout layout,
                        std::size_t max_records, std::size_t search_budget) const {
  Result result;
  Token token;
  if (!max_records || max_records > prediction::kMaxSuggestions ||
      !Parse(raw_utf8, &token) || token.style == Case::kMixed) return result;
  const auto budget = search_budget ? std::min(search_budget, kMaxStates) : kMaxStates;
  std::size_t used = 0;
  const auto publish = [&](const std::string& surface, candidates::Source source,
                           prediction::LexemeId id, double score) {
    auto text = token.leading_utf8 + surface + token.trailing_utf8;
    if (text != raw_utf8) Insert(&result, {std::move(text), source, id, score}, max_records);
  };
  // Exact dictionary lookups include generated forms and productive compounds
  // outside both indexes. Only offer a changed surface, keeping RAW literal.
  const bool accepted = impl_->spell(token.word_utf8) == Verdict::kAccepted;
  auto form = token.word_utf8;
  if (!accepted && impl_->german && token.style == Case::kLower)
    form = Display(token.lower_utf8, Case::kInitial);
  if (accepted || (form != token.word_utf8 && impl_->spell(form) == Verdict::kAccepted)) {
    const auto* lexeme = impl_->model->Find(impl_->german ? "de" : "es", token.lower_utf8);
    publish(form, candidates::Source::kMorphology, lexeme ? lexeme->id : 0, 0.0);
  }
  const auto add = [&](std::size_t row, keyboard::EditCost cost) {
    const auto& word = impl_->words[row];
    const bool same_key = word.key_ascii == token.key_ascii;
    // The native German compound search can recursively split every long
    // corpus-only extension. Limit speculative lookahead to four more folded
    // UTF-8 bytes for these words. Keep indexed nouns, exact forms (including
    // productive compounds), and the two-edit neighbourhood eligible.
    if (impl_->german && !word.title_entry && !cost.edits && word.key_ascii.size() > 12 &&
        word.key_ascii.size() > token.key_ascii.size() + 4) return;
    const auto source = same_key || cost.edits ? candidates::Source::kSpelling
                                               : candidates::Source::kWord;
    // Exact folded matches precede completions. Edits then pay the shared
    // keyboard penalty. A dictionary-only form gets one smoothing count.
    const double log_frequency = std::log1p(static_cast<double>(word.count)) - impl_->log_total;
    // Match the session ranker's exact tier. A case-only alternative keeps
    // the same normalized word, ahead of other words sharing the folded key.
    const double score = word.lower_utf8 == token.lower_utf8 ? 0.0 :
        (same_key ? 0.1 : 1.0) * log_frequency - 4.0 * cost.edits - 0.005 * cost.cost;
    if (result.rows.size() == max_records && score < result.rows.back().score) return;
    const bool lowercase = token.style == Case::kLower;
    auto surface = Display(word.lower_utf8, token.style);
    const auto verdict = impl_->spell(surface);
    if (verdict == Verdict::kBlocked) return;
    // The Spanish corpus also attests diacritics absent from the dictionary.
    // Limit this fallback to the same folded key and an actual accent change.
    const bool attested_accent = !impl_->german && word.count && same_key &&
        token.lower_utf8 == token.key_ascii && word.lower_utf8 != word.key_ascii;
    if (verdict == Verdict::kAccepted || attested_accent)
      publish(surface, source, word.id, score);
    // Some German nouns share a lowercase spelling with a verb or adjective.
    // Never replace the valid lowercase alternative with the noun.
    if (lowercase && ((impl_->german && word.title_entry) || verdict != Verdict::kAccepted)) {
      surface = Display(word.lower_utf8, Case::kInitial);
      // The lowercase corpus cannot distinguish an accepted verb from its
      // homographic noun. Use the contract's text identity for the alternate
      // noun so it neither collides with nor learns the verb's lexeme ID.
      if (impl_->spell(surface) == Verdict::kAccepted) {
        const bool ambiguous = verdict == Verdict::kAccepted;
        publish(surface, source, ambiguous ? 0 : word.id,
                score - (ambiguous && !same_key ? 1.0 : 0.0));
      }
    }
  };
  bool exhausted = false;
  const auto prefix = [&](std::size_t row) { add(row, {}); };
  impl_->prefixes.Query(token.key_ascii, false, budget, &used, &exhausted, prefix);
  if (exhausted) { result.complete = false; return result; }
  // A productive Spanish inflection may occur in neither index. Restore one
  // mark and let the real affix grammar decide. Probe from the suffix back,
  // paying the same row budget as index lookups. Never invent a corpus ID.
  if (!impl_->german && !accepted && result.rows.empty() &&
      token.key_ascii == token.lower_utf8 && token.key_ascii.size() <= kMaxKeyBytes) {
    constexpr std::string_view bases = "aeiouun";
    constexpr std::string_view marked[] = {u8"á", u8"é", u8"í", u8"ó", u8"ú", u8"ü", u8"ñ"};
    for (auto byte = token.key_ascii.size(); byte > 0; --byte) {
      for (std::size_t rule = 0; rule < bases.size(); ++rule) {
        if (token.key_ascii[byte - 1] != bases[rule]) continue;
        if (used == budget) { result.complete = false; return result; }
        ++used;
        auto lower = token.lower_utf8;
        lower.replace(byte - 1, 1, marked[rule]);
        auto surface = Display(lower, token.style);
        if (impl_->spell(surface) == Verdict::kAccepted)
          publish(surface, candidates::Source::kMorphology, 0, -0.1 * impl_->log_total);
      }
    }
  }
  impl_->prefixes.Query(token.key_ascii, true, std::min(budget, used + kMaxPrefixRows),
      &used, &exhausted, [&](std::size_t row) {
        if (impl_->words[row].key_ascii != token.key_ascii) prefix(row);
      });
  result.complete = !exhausted;
  // Truncating the menu must not change the winner. A fuzzy row pays at
  // least one edit and has a non-positive log probability. Skip the search
  // only when even that upper bound cannot reach the last retained row.
  if (token.key_ascii.size() >= 4 && token.key_ascii.size() <= kMaxKeyBytes &&
      !accepted && (result.rows.size() < max_records || result.rows.back().score <= -4.0)) {
    if (!Fuzzy(impl_->trie, token.key_ascii, layout, budget, &used, add)) result.complete = false;
  }
  return result;
}
}  // namespace epocanva::latin
