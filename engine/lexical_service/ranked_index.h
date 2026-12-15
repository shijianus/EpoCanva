#ifndef EPOCANVA_LEXICAL_RANKED_INDEX_H_
#define EPOCANVA_LEXICAL_RANKED_INDEX_H_

#include <algorithm>
#include <limits>
#include <queue>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace epocanva::lexical::detail {
// The backing vector (rows with count and stable id) must outlive the index.
// A sorted UTF-8-key index plus a range-maximum tree. Prefix bounds use two
// binary searches. Extracting k base-frequency-ranked rows uses O(k log N)
// tree/heap operations, not a full dictionary scan on every key. The query
// budget counts actual dictionary rows extracted; no hidden model iteration.
template <class Word>
class RankedIndex {
  static constexpr std::size_t kNoRow = std::numeric_limits<std::size_t>::max();
 public:
  struct Entry { std::string key_utf8; std::size_t word_row = 0; };
  void Build(std::vector<Entry> entries, const std::vector<Word>* words) {
    words_ = words;
    entries_ = std::move(entries);
    std::sort(entries_.begin(), entries_.end(), [&](const Entry& left, const Entry& right) {
      if (left.key_utf8 != right.key_utf8) return left.key_utf8 < right.key_utf8;
      return Before(left.word_row, right.word_row);
    });
    leaf_count_ = 1;
    while (leaf_count_ < entries_.size()) leaf_count_ *= 2;
    tree_.assign(leaf_count_ * 2, kNoRow);
    for (std::size_t entry_row = 0; entry_row < entries_.size(); ++entry_row) {
      tree_[leaf_count_ + entry_row] = entry_row;
    }
    for (std::size_t tree_node = leaf_count_; tree_node > 1; --tree_node) {
      const auto parent = tree_node - 1;
      tree_[parent] = Better(tree_[parent * 2], tree_[parent * 2 + 1]);
    }
  }
  bool empty() const { return entries_.empty(); }
  template <typename Visit>
  void Query(std::string_view key_utf8, bool prefix, std::size_t budget,
             std::size_t* examined, bool* exhausted, Visit visit) const {
    const auto lower = std::lower_bound(entries_.begin(), entries_.end(), key_utf8,
        [](const Entry& entry, std::string_view key) { return entry.key_utf8 < key; });
    auto upper = lower;
    if (prefix) {
      // A valid UTF-8 key cannot contain byte 0xff. Appending it bounds every
      // extension while leaving the stored keys and original byte spans intact.
      std::string sentinel(key_utf8);
      sentinel.push_back(static_cast<char>(0xff));
      upper = std::lower_bound(lower, entries_.end(), std::string_view(sentinel),
          [](const Entry& entry, std::string_view key) { return entry.key_utf8 < key; });
    } else {
      upper = std::upper_bound(lower, entries_.end(), key_utf8,
          [](std::string_view key, const Entry& entry) { return key < entry.key_utf8; });
    }
    if (lower == upper) return;
    struct Range {
      std::size_t begin_row;
      std::size_t end_row;
      std::size_t best_row;
    };
    const auto less = [&](const Range& left, const Range& right) {
      return left.best_row != right.best_row &&
             Better(left.best_row, right.best_row) == right.best_row;
    };
    std::priority_queue<Range, std::vector<Range>, decltype(less)> pending(less);
    const auto push = [&](std::size_t begin_row, std::size_t end_row) {
      if (begin_row < end_row) pending.push({begin_row, end_row, Best(begin_row, end_row)});
    };
    push(static_cast<std::size_t>(lower - entries_.begin()),
         static_cast<std::size_t>(upper - entries_.begin()));
    while (!pending.empty() && *examined < budget) {
      const auto range = pending.top();
      pending.pop();
      ++*examined;
      visit(entries_[range.best_row].word_row);
      push(range.begin_row, range.best_row);
      push(range.best_row + 1, range.end_row);
    }
    *exhausted = !pending.empty();
  }
 private:
  bool Before(std::size_t left, std::size_t right) const {
    const auto& a = (*words_)[left];
    const auto& b = (*words_)[right];
    return a.count != b.count ? a.count > b.count : a.id < b.id;
  }
  std::size_t Better(std::size_t left, std::size_t right) const {
    if (left == kNoRow) return right;
    if (right == kNoRow) return left;
    return Before(entries_[left].word_row, entries_[right].word_row) ? left : right;
  }
  std::size_t Best(std::size_t begin_row, std::size_t end_row) const {
    begin_row += leaf_count_;
    end_row += leaf_count_;
    std::size_t best = kNoRow;
    while (begin_row < end_row) {
      if ((begin_row & 1u) != 0) best = Better(best, tree_[begin_row++]);
      if ((end_row & 1u) != 0) best = Better(best, tree_[--end_row]);
      begin_row /= 2;
      end_row /= 2;
    }
    return best;
  }
  const std::vector<Word>* words_ = nullptr;
  std::vector<Entry> entries_;
  std::size_t leaf_count_ = 1;  // tree leaf nodes, not text units
  std::vector<std::size_t> tree_;  // indexed row ordinals
};

}  // namespace epocanva::lexical::detail
#endif
