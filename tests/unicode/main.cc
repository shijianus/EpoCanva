// Conformance expectations are read from Unicode's file. The edit fixtures use
// hand-labelled clusters and literal UTF-8 bytes, independent of the core.
#include "unicode/editing.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace {
using namespace epocanva::unicode;
using Units = std::size_t;
constexpr auto kOutside = std::numeric_limits<Units>::max();

void Check(bool ok, int line) {
  if (!ok) throw std::runtime_error("check failed at source line " + std::to_string(line));
}
#define CHECK(...) Check((__VA_ARGS__), __LINE__)

// Build UTF-16 code units directly from the published scalar sequence.
void Append(std::u16string& text, unsigned scalar) {
  CHECK(scalar <= 0x10ffff && !(scalar >= 0xd800 && scalar <= 0xdfff));
  if (scalar < 0x10000) {
    text.push_back(static_cast<char16_t>(scalar));
  } else {
    text.push_back(static_cast<char16_t>(0xd800 + ((scalar - 0x10000) / 1024)));
    text.push_back(static_cast<char16_t>(0xdc00 + (scalar % 1024)));
  }
}

void CheckBreaks(const BoundaryMap& map, const std::vector<Units>& breaks_utf16) {
  CHECK(!breaks_utf16.empty() && breaks_utf16.front() == 0);
  for (Units utf16 = 0; utf16 <= breaks_utf16.back() + 1; ++utf16) {
    const auto it = std::find(breaks_utf16.begin(), breaks_utf16.end(), utf16);
    const bool valid = it != breaks_utf16.end();
    CHECK(map.IsGraphemeBoundary(utf16) == valid);
    CHECK(map.IsSelection({0, utf16}) == valid);
    CHECK(map.IsSelection({utf16, utf16}) == valid);
    std::optional<Units> previous, next;
    if (valid && it != breaks_utf16.begin()) previous = *(it - 1);
    if (valid && it + 1 != breaks_utf16.end()) next = *(it + 1);
    CHECK(map.Previous(utf16) == previous);
    CHECK(map.Next(utf16) == next);
  }
  CHECK(!map.IsSelection({1, 0}) && !map.IsSelection({0, kOutside}));
  CHECK(!map.Next(kOutside) && !map.Previous(kOutside));
}

void Conformance(const char* path) {
  std::ifstream input(path, std::ios::binary);
  std::string line;
  CHECK(std::getline(input, line) && line == "# GraphemeBreakTest-18.0.0.txt");
  unsigned cases = 0;
  while (std::getline(input, line)) {
    std::istringstream row(line.substr(0, line.find('#')));
    std::string token;
    if (!(row >> token)) continue;
    std::u16string text;
    std::vector<Units> breaks_utf16;
    for (;;) {
      if (token == u8"÷") breaks_utf16.push_back(text.size());
      else CHECK(token == u8"×");
      if (!(row >> token)) break;
      unsigned scalar = 0;
      const auto end = token.data() + token.size();
      const auto parsed = std::from_chars(token.data(), end, scalar, 16);
      CHECK(parsed.ec == std::errc{} && parsed.ptr == end);
      Append(text, scalar);
      CHECK(bool(row >> token));
    }
    CHECK(!text.empty() && !breaks_utf16.empty() && breaks_utf16.back() == text.size());
    const auto map = BoundaryMap::FromUtf16(text);
    CHECK(map.has_value());
    CheckBreaks(*map, breaks_utf16);
    const auto encoded = EncodeUtf8(text);
    CHECK(encoded && DecodeUtf8(*encoded) == text);
    const auto bytes_map = BoundaryMap::FromUtf8(*encoded);
    CHECK(bytes_map.has_value());
    CheckBreaks(*bytes_map, breaks_utf16);
    ++cases;
  }
  CHECK(input.eof() && !input.bad() && cases == 853);
  std::printf("Unicode 18.0.0 official extended grapheme cases=%u\n", cases);
}

void Encodings() {
  const std::u16string text{u'A', 0, 0x7f, 0x80, 0x7ff, 0x800, 0xd7ff, 0xe000, 0xffff,
                            0xd800, 0xdc00, 0xdbff, 0xdfff, u'e', 0x0301};
  const std::string bytes = std::string("A\0", 2) + "\x7f\xc2\x80\xdf\xbf\xe0\xa0\x80"
      "\xed\x9f\xbf\xee\x80\x80\xef\xbf\xbf\xf0\x90\x80\x80\xf4\x8f\xbf\xbf" "e\xcc\x81";
  const std::vector<Units> byte_offsets{0,1,2,3,5,7,10,13,16,19,23,27,28,30};
  const std::vector<Units> utf16_offsets{0,1,2,3,4,5,6,7,8,9,11,13,14,15};
  CHECK(EncodeUtf8(text) == bytes && DecodeUtf8(bytes) == text);
  for (const auto& map : {BoundaryMap::FromUtf8(bytes), BoundaryMap::FromUtf16(text)}) {
    CHECK(map.has_value());
    for (Units byte = 0; byte <= bytes.size() + 1; ++byte) {
      const auto at = std::find(byte_offsets.begin(), byte_offsets.end(), byte);
      std::optional<Units> expected;
      if (at != byte_offsets.end()) expected = utf16_offsets[at - byte_offsets.begin()];
      CHECK(map->ToUtf16(byte) == expected);
    }
    for (Units utf16 = 0; utf16 <= text.size() + 1; ++utf16) {
      const auto at = std::find(utf16_offsets.begin(), utf16_offsets.end(), utf16);
      std::optional<Units> expected;
      if (at != utf16_offsets.end()) expected = byte_offsets[at - utf16_offsets.begin()];
      CHECK(map->ToUtf8Bytes(utf16) == expected);
    }
    CHECK(!map->ToUtf8Bytes(kOutside) && !map->ToUtf16(kOutside));
    CHECK(map->ToUtf16(28) == 14 && !map->IsGraphemeBoundary(14));
    CHECK(map->SelectionFromUtf8Bytes({19, 30}) == RangeUtf16{9, 15});
    const auto range = map->SelectionToUtf8Bytes({9, 15});
    CHECK(range && range->start_utf8_bytes == 19 && range->end_utf8_bytes == 30);
    CHECK(!map->SelectionFromUtf8Bytes({0, 28}));  // scalar inside a cluster
    CHECK(!map->SelectionFromUtf8Bytes({20, 30}));  // continuation byte
    CHECK(!map->SelectionFromUtf8Bytes({30, 0}));
    CHECK(!map->SelectionFromUtf8Bytes({0, kOutside}));
    CHECK(!map->SelectionToUtf8Bytes({9, 14}) && !map->SelectionToUtf8Bytes({10, 15}));
  }
  for (auto invalid : {"\x80", "\xbf", "\xc0\x80", "\xc1\xbf", "\xc2", "\xc2!", "\xe0\x9f\xbf",
         "\xed\xa0\x80", "\xed\xbf\xbf", "\xe2\x82", "\xff", "\xf0\x8f\xbf\xbf", "\xf0\x90\x80",
         "a\xf0\x90\x80!", "\xf4\x90\x80\x80", "\xf5\x80\x80\x80"}) {
    CHECK(!DecodeUtf8(invalid) && !BoundaryMap::FromUtf8(invalid));
  }
  for (std::u16string invalid : std::vector<std::u16string>{{0xd800}, {0xdc00}, {0xdc00, 0xd800},
         {0xd800, 0xdfff, 0xdfff}, {0xdbff, 0xdbff}, {u'a', 0xd800, u'z'}}) {
    CHECK(!EncodeUtf8(invalid) && !BoundaryMap::FromUtf16(invalid));
  }
  const auto empty = BoundaryMap::FromUtf8({});
  CHECK(empty && empty->ToUtf8Bytes(0) == 0 && empty->ToUtf16(0) == 0);
  CheckBreaks(*empty, {0});
}

// Only the test host applies a proposal. A rejected request has no write path.
struct Host {
  std::u16string text;
  RangeUtf16 selection{};
  std::optional<RangeUtf16> composition{};
  unsigned writes = 0;
  std::uint64_t revision = 1;
  HostView view() const { return {text, selection, composition, 1, revision, true}; }
  bool Apply(Command command) {
    auto snapshot = Snapshot::Capture(view());
    if (!snapshot) return false;
    const auto proposal = snapshot->Propose(view(), command);
    if (!proposal) return false;
    if (proposal->splice) {
      const auto range = proposal->splice->removed;
      text.replace(range.start_utf16, range.end_utf16 - range.start_utf16,
                   proposal->splice->replacement_utf16);
      ++writes;
    }
    selection = proposal->selection_after;
    composition = proposal->composition_after;
    ++revision;
    CHECK(Snapshot::Capture(view()).has_value());
    return true;
  }
  void Reject(Command command) {
    const Host before = *this;
    CHECK(!Apply(command));
    CHECK(writes == before.writes && text == before.text && selection == before.selection &&
          composition == before.composition && revision == before.revision);
  }
};

void Edits() {
  for (std::u16string cluster : {u"A", u"e\u0301", u"\u1100\u1161\u11a8", u"漢", u"\U00020000",
         u"\U0001f44d\U0001f3fd", u"\U0001f1e8\U0001f1f3", u"\U0001f469\U0001f3ff\u200d\U0001f4bb",
         u"\r\n", u"\u0915\u094d\u0937", u"\u0915\u094d\u0308\u0937", u"\u0600a", u"\u2764\ufe0f"}) {
    Host host{u"ab", {1, 1}};
    const Units end_utf16 = 1 + cluster.size();
    CHECK(host.Apply({Action::Insert, cluster}));
    CHECK(host.text == u"a" + cluster + u"b" && host.selection == RangeUtf16{end_utf16, end_utf16});
    CheckBreaks(Snapshot::Capture(host.view())->boundaries(), {0, 1, end_utf16, end_utf16 + 1});
    for (Units inside_utf16 = 2; inside_utf16 < end_utf16; ++inside_utf16) {
      host.Reject({Action::Select, {}, {1, inside_utf16}});
      host.Reject({Action::Select, {}, {inside_utf16, end_utf16}});
      auto invalid = host.view();
      invalid.selection = {inside_utf16, inside_utf16};
      CHECK(!Snapshot::Capture(invalid));
    }
    Host backward = host;
    CHECK(backward.Apply({Action::DeletePrevious}));
    CHECK(backward.text == u"ab" && backward.selection == RangeUtf16{1, 1});
    CHECK(host.Apply({Action::MovePrevious}) && host.selection == RangeUtf16{1, 1});
    Host forward = host;
    CHECK(forward.Apply({Action::DeleteNext}) && forward.text == u"ab");
    CHECK(host.Apply({Action::MoveNext}) && host.selection == RangeUtf16{end_utf16, end_utf16});
    CHECK(host.Apply({Action::Select, {}, {1, end_utf16}}) && host.writes == 1);
    host.Reject({Action::DeletePrevious});
    host.Reject({Action::Insert, u"x"});
    CHECK(host.Apply({Action::ReplaceSelection, u"界"}) && host.text == u"a界b");
  }
  Host flags{u"\U0001f1e6\U0001f1e7\U0001f1e8\U0001f1e9\U0001f1ea"};
  CheckBreaks(Snapshot::Capture(flags.view())->boundaries(), {0, 4, 8, 10});
  // GB9c (rev. 49) even at start of text. After a letter GB9 also applies.
  Host linker{u"\u094d\u0308\u0937"};
  CheckBreaks(Snapshot::Capture(linker.view())->boundaries(), {0, 3});
  Host attached{u"a\u094d\u0308\u0937"};
  CheckBreaks(Snapshot::Capture(attached.view())->boundaries(), {0, 4});
  Host empty{u""};
  for (auto action : {Action::DeletePrevious, Action::DeleteNext, Action::MoveNext,
       Action::MovePrevious, Action::Insert, Action::ReplaceSelection, Action::CancelComposition,
       static_cast<Action>(99)}) empty.Reject({action});
  empty.Reject({Action::Select, {}, {0, kOutside}});
  empty.Reject({Action::Insert, u"x", {1, 1}});
  const std::u16string bad{0xd800};
  empty.Reject({Action::Insert, bad});
  Host corrupt{bad};
  corrupt.Reject({Action::Insert, u"x"});
  // A valid cut can still join the two surviving clusters across the splice.
  Host join{u"\U0001f1e6x\U0001f1e7", {2, 2}};
  join.Reject({Action::DeleteNext});
  join.selection = {2, 3};
  join.Reject({Action::ReplaceSelection});
  Host marks{u"\u0301"};
  marks.Reject({Action::Insert, u"e"});
}

void LongRuns() {
  // GB11 and GB9c need unbounded left context. Exercise the suffix state,
  // including an interruption that must clear it before the next pictograph.
  const std::u16string marks(100000, u'\u0308');
  const auto joined = u"\U0001f469" + marks + u"\u200d\U0001f4bb";
  const auto map = BoundaryMap::FromUtf16(joined);
  CHECK(map && map->Next(0) == joined.size() && map->Previous(joined.size()) == 0);
  CHECK(map->ToUtf8Bytes(joined.size()) == 200011);
  Host host{joined, {joined.size(), joined.size()}};
  CHECK(host.Apply({Action::DeletePrevious}) && host.text.empty() && host.writes == 1);
  const auto interrupted = BoundaryMap::FromUtf16(u"\U0001f469" + marks + u"a\u200d\U0001f4bb");
  CHECK(interrupted && interrupted->Next(0) == 100002 && interrupted->Next(100002) == 100004);
  const auto linked = BoundaryMap::FromUtf16(u"\u094d" + marks + u"\u0915");
  CHECK(linked && linked->Next(0) == 100002);
  std::u16string indicators;
  for (unsigned scalar_count = 0; scalar_count < 50001; ++scalar_count) indicators += u"\U0001f1e6";
  const auto flags = BoundaryMap::FromUtf16(indicators);
  CHECK(flags && flags->Previous(indicators.size()) == 100000);
  for (Units utf16 = 0; utf16 < 100000; utf16 += 4) {
    CHECK(flags->Next(utf16) == utf16 + 4 && !flags->IsGraphemeBoundary(utf16 + 2));
  }
}

void Ownership() {
  Host host{u"ab", {1, 1}};
  host.Reject({Action::BeginComposition, u"\u0301"});
  CHECK(host.Apply({Action::BeginComposition, u"に"}));
  CHECK(host.composition == RangeUtf16{1, 2});
  CHECK(host.Apply({Action::UpdateComposition, u"e\u0301"}));
  CHECK(host.composition == RangeUtf16{1, 3} && host.text == u"ae\u0301b");
  host.Reject({Action::Select, {}, {0, 0}});
  host.Reject({Action::Insert, u"x"});
  host.Reject({Action::UpdateComposition, u"\u0301"});
  host.Reject({Action::CommitComposition});
  host.Reject({Action::CancelComposition, u"x"});
  auto bad = host.view();
  for (auto range : {RangeUtf16{2, 3}, RangeUtf16{1, 2}, RangeUtf16{3, 3}, RangeUtf16{0, 1}}) {
    bad.composition = range;
    CHECK(!Snapshot::Capture(bad));
  }
  auto snapshot = Snapshot::Capture(host.view());
  CHECK(snapshot.has_value());
  const Command command{Action::CommitComposition, u"文"};
  for (int field = 0; field < 9; ++field) {
    auto changed = host.view();
    switch (field) {
      case 0: changed.editable = false; break;
      case 1: changed.generation = 0; break;
      case 2: changed.revision = 0; break;
      case 3: ++changed.generation; break;
      case 4: ++changed.revision; break;
      case 5: changed.selection = {1, 1}; break;
      case 6: changed.composition.reset(); break;
      case 7: changed.text_utf16 = u"xe\u0301b"; break;
      case 8: changed.composition = RangeUtf16{0, 3}; break;
    }
    if (field < 3) CHECK(!Snapshot::Capture(changed));
    CHECK(!snapshot->Propose(changed, command));
  }
  Host committed = host;
  CHECK(committed.Apply(command) && committed.text == u"a文b" && !committed.composition);
  CHECK(host.Apply({Action::CancelComposition}) && host.text == u"ab" && !host.composition);
  host.Reject(command);
  CHECK(!snapshot->Propose(host.view(), command));
  CHECK(host.Apply({Action::BeginComposition, u"e\u0301"}));
  CHECK(!snapshot->Propose(host.view(), command));  // identical text after re-entry
}
}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc == 2) Conformance(argv[1]);
    else if (argc == 1) { Encodings(); Edits(); Ownership(); LongRuns(); }
    else return 2;
    std::puts("RESULT PASS");
    return 0;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "RESULT FAIL %s\n", error.what());
    return 1;
  }
}
