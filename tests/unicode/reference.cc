// Independent oracle: a vector of hand-labelled atomic clusters. No platform
// headers, text segmentation routines, locale, normalization or editor input.
#include "unicode/editing.h"
#include "../editor_reference_model/replay.h"

#include <array>
#include <cstdio>
#include <iterator>

namespace {
using namespace epocanva::test::replay;
using namespace epocanva::unicode;

constexpr std::string_view kHeader = "epocanva-unicode-v1";
enum Kind : unsigned {
  Insert, Back, Forward, Select, Left, Right, Replace, Begin, Update, Commit,
  Cancel, BadOffset, BadEncoding, Stale, Caret, OmitWrite
};
struct Atom { std::u16string_view utf16; std::string_view utf8; };
// These clusters also stay separate when concatenated in any order. The
// context-sensitive joins (e.g. odd RI runs) have separate contract cases.
constexpr Atom kAtoms[] = {
    {u"a", "a"}, {u"e\u0301", u8"e\u0301"}, {u"\u1100\u1161\u11a8", u8"\u1100\u1161\u11a8"},
    {u"汉", u8"汉"}, {u"語", u8"語"}, {u"\U00020000", u8"\U00020000"}, {u"\r\n", "\r\n"},
    {u"\U0001f44d\U0001f3fb", u8"\U0001f44d\U0001f3fb"},
    {u"\U0001f469\u200d\U0001f4bb", u8"\U0001f469\u200d\U0001f4bb"},
    {u"\U0001f1e8\U0001f1f3", u8"\U0001f1e8\U0001f1f3"},
    {u"\u0915\u094d\u0937", u8"\u0915\u094d\u0937"}, {u"\u2764\ufe0f", u8"\u2764\ufe0f"}};

struct Oracle {
  std::vector<Atom> clusters;
  std::size_t first_cluster = 0, last_cluster = 0;
  bool composing = false;  // owns exactly the cluster preceding the caret

  std::size_t Utf16(std::size_t cluster_count) const {
    std::size_t utf16 = 0;
    for (std::size_t i_cluster = 0; i_cluster < cluster_count; ++i_cluster)
      utf16 += clusters[i_cluster].utf16.size();
    return utf16;
  }
  RangeUtf16 Range(std::size_t begin_cluster, std::size_t end_cluster) const {
    return {Utf16(begin_cluster), Utf16(end_cluster)};
  }
  std::optional<RangeUtf16> Owned() const {
    if (!composing) return std::nullopt;
    return Range(first_cluster - 1, first_cluster);
  }
  // Compute the expected effect in grapheme ordinals only. In particular,
  // the oracle never asks the implementation whether a deletion is possible.
  bool Step(unsigned kind, Atom atom, std::size_t a_cluster, std::size_t b_cluster) {
    if (kind == BadOffset || kind == BadEncoding || kind == Stale) return false;
    if (composing) {
      if (kind != Update && kind != Commit && kind != Cancel) return false;
      --first_cluster;
      composing = kind == Update;
    } else if (kind == Select || kind == Caret) {
      first_cluster = a_cluster;
      last_cluster = b_cluster;
      return true;
    } else if (kind == Replace) {
      if (first_cluster == last_cluster) return false;
    } else {
      if (first_cluster != last_cluster) return false;
      switch (kind) {
        case Left: case Back:
          if (!first_cluster) return false;
          --first_cluster;
          if (kind == Left) { last_cluster = first_cluster; return true; }
          break;
        case Right: case Forward:
          if (last_cluster == clusters.size()) return false;
          ++last_cluster;
          if (kind == Right) { first_cluster = last_cluster; return true; }
          break;
        case Begin: composing = true; break;
        case Insert: case OmitWrite: break;
        default: return false;
      }
    }
    const auto where = clusters.erase(clusters.begin() + first_cluster, clusters.begin() + last_cluster);
    if (kind != Back && kind != Forward && kind != Cancel) {
      clusters.insert(where, atom);
      ++first_cluster;
    }
    last_cluster = first_cluster;
    return true;
  }
};

struct Host {
  std::u16string text;
  RangeUtf16 selection;
  std::optional<RangeUtf16> owned;
  std::uint64_t revision = 1;
  HostView view() const { return {text, selection, owned, 1, revision, true}; }
};

std::string Compare(const Oracle& model, const Host& host) {
  std::u16string text;
  std::string bytes;
  for (const auto& atom : model.clusters) { text += atom.utf16; bytes += atom.utf8; }
  if (host.text != text) return "document";
  if (!(host.selection == model.Range(model.first_cluster, model.last_cluster))) return "selection";
  if (!(host.owned == model.Owned())) return "composition";
  if (EncodeUtf8(text) != bytes || DecodeUtf8(bytes) != text) return "encoding";
  const auto map = BoundaryMap::FromUtf8(bytes);
  if (!map) return "capture";
  std::size_t utf16 = 0, byte = 0;
  for (const auto& atom : model.clusters) {
    const auto end_utf16 = utf16 + atom.utf16.size();
    if (map->Next(utf16) != end_utf16 || map->Previous(end_utf16) != utf16) return "navigation";
    // Count independent scalar starts in the two compiler-encoded literals.
    while (utf16 < end_utf16) {
      if (map->ToUtf16(byte) != utf16 || map->ToUtf8Bytes(utf16) != byte) return "mapping";
      ++utf16;
      if (utf16 < end_utf16 && (text[utf16] & 0xfc00) == 0xdc00) {
        if (map->ToUtf8Bytes(utf16++)) return "low-surrogate";
      }
      ++byte;
      while (byte < bytes.size() && (bytes[byte] & 0xc0) == 0x80) {
        if (map->ToUtf16(byte++)) return "continuation";
      }
    }
  }
  if (map->ToUtf16(bytes.size()) != text.size() || map->ToUtf8Bytes(text.size()) != bytes.size())
    return "document-end";
  return {};
}

struct Result {
  std::string mismatch;
  std::size_t operations = 0, writes = 0, rejected = 0, peak_clusters = 0;
};

Result Run(const Sequence& operations, Deadline deadline = Clock::now() + kRunTimeout) {
  Result result;
  Oracle model;
  Host host;
  constexpr char16_t invalid[] = {0xdc00, 0};
  for (const auto& op : operations) {
    if (Clock::now() >= deadline) { result.mismatch = "time-limit"; break; }
    ++result.operations;
    const auto snapshot = Snapshot::Capture(host.view());
    if (!snapshot) { result.mismatch = "capture"; break; }
    auto live = host.view();
    const auto atom = kAtoms[op.value % std::size(kAtoms)];
    const auto choices = model.clusters.size() + 1;
    auto a_cluster = op.a % choices;
    auto b_cluster = op.kind == Caret ? a_cluster : op.b % choices;
    if (a_cluster > b_cluster) std::swap(a_cluster, b_cluster);
    Command command{Action::Insert, atom.utf16};
    switch (op.kind) {
      case Insert: case OmitWrite: break;
      case Back: command = {Action::DeletePrevious}; break;
      case Forward: command = {Action::DeleteNext}; break;
      case Select: case Caret:
        command = {Action::Select, {}, model.Range(a_cluster, b_cluster)}; break;
      case Left: command = {Action::MovePrevious}; break;
      case Right: command = {Action::MoveNext}; break;
      case Replace: command.action = Action::ReplaceSelection; break;
      case Begin: command.action = Action::BeginComposition; break;
      case Update: command.action = Action::UpdateComposition; break;
      case Commit: command.action = Action::CommitComposition; break;
      case Cancel: command = {Action::CancelComposition}; break;
      case BadOffset: command = {Action::Select, {}, {0, host.text.size() + 1}}; break;
      case BadEncoding: command.replacement_utf16 = invalid; break;
      case Stale: ++live.revision; break;
      default: throw std::runtime_error("unknown operation");
    }
    const bool expected = model.Step(op.kind, atom, a_cluster, b_cluster);
    const auto proposal = snapshot->Propose(live, command);
    if (expected != proposal.has_value()) { result.mismatch = "acceptance"; break; }
    if (!proposal) {
      ++result.rejected;
    } else {
      const bool writes = op.kind != Select && op.kind != Caret && op.kind != Left && op.kind != Right;
      if (writes != proposal->splice.has_value()) { result.mismatch = "write-intent"; break; }
      if (proposal->splice && op.kind != OmitWrite) {
        const auto cut = proposal->splice->removed;
        if (!snapshot->boundaries().IsSelection(cut)) { result.mismatch = "cut"; break; }
        host.text.replace(cut.start_utf16, cut.end_utf16 - cut.start_utf16,
                          proposal->splice->replacement_utf16);
        ++result.writes;
      }
      host.selection = proposal->selection_after;
      host.owned = proposal->composition_after;
      ++host.revision;
    }
    result.mismatch = Compare(model, host);
    if (!result.mismatch.empty()) break;
    result.peak_clusters = std::max(result.peak_clusters, model.clusters.size());
    Require(result.peak_clusters <= 256, "synthetic document limit exceeded");
  }
  return result;
}

void CheckReducer() {
  const Sequence probes{{1,0,0,0}, {2,0,0,0}, {3,0,0,0}, {4,0,0,0}};
  const auto predicate = [](const Sequence& candidate, Deadline) {
    bool a = false, b = false;
    for (const auto& op : candidate) { a |= op.kind == 1; b |= op.kind == 4; }
    return Result{a && b ? "target" : "unrelated"};
  };
  const auto reduced = Minimize(probes, "target", {}, predicate);
  Require(!reduced.exhausted && reduced.best.size() == 2 && reduced.best.front().kind == 1 &&
          reduced.best.back().kind == 4, "reducer changed failure");
  const auto expired = Minimize(probes, "target", {0, 10}, predicate);
  Require(expired.exhausted && expired.attempts == 0 && expired.best.size() == probes.size(),
          "expired budget was ignored");
  const auto timeout = Minimize(probes, "target", {}, [](const Sequence&, Deadline) {
    return Result{"time-limit"};
  });
  Require(timeout.exhausted && timeout.attempts == 1 && timeout.best.size() == probes.size(),
          "timeout was interpreted as a mismatch");
}

int Execute(const Options& options) {
  if (options.self_test) {
    Require(options.report.empty(), "reducer unit test takes no report");
    CheckReducer();
    return 0;
  }
  const bool replaying = !options.replay.empty();
  const char* mode = replaying ? "replay" : options.force_fail ? "negative-control" :
                     options.seed ? "custom" : "unicode-differential";
  std::ofstream report;
  if (!options.report.empty()) {
    report.open(options.report, std::ios::binary);
    Require(bool(report), "report open failed");
    report << "{\"mode\":\"" << mode << "\",\"runs\":[";
  }
  const auto runs = options.seed || replaying || options.force_fail ? 1 : std::size(kSeeds);
  std::size_t total = 0;
  bool failed = false;
  for (std::size_t ordinal = 0; ordinal < runs; ++ordinal) {
    const auto seed = options.seed ? options.seed : kSeeds[ordinal];
    auto operations = replaying ? ReadOperations(options.replay, OmitWrite, kHeader)
        : Generate(seed, options.force_fail ? 15 : static_cast<std::size_t>(options.operations), OmitWrite);
    if (options.force_fail) operations.push_back({OmitWrite, 0, 0, 0});
    if (report.is_open() && !replaying)
      WriteOperations(options.report + ".seed-" + std::to_string(ordinal + 1) + ".replay", operations, kHeader);
    const auto measured = Run(operations);
    total += measured.operations;
    failed = !measured.mismatch.empty();
    if (options.force_fail) Require(measured.mismatch == "document", "mutation not detected");
    std::printf("mode=%s operations=%zu writes=%zu rejected=%zu peak_clusters=%zu mismatch=%s\n",
                mode, measured.operations, measured.writes, measured.rejected, measured.peak_clusters,
                failed ? measured.mismatch.c_str() : "none");
    if (report.is_open()) {
      if (ordinal) report << ',';
      report << "{\"seed\":";
      if (replaying) report << "null";
      else report << "\"0x" << std::hex << seed << std::dec << '"';
      report << ",\"operations\":" << measured.operations << ",\"writes\":" << measured.writes
             << ",\"rejected\":" << measured.rejected << ",\"peak_clusters\":" << measured.peak_clusters
             << ",\"mismatch\":\"" << measured.mismatch << '"';
      if (failed && measured.mismatch != "time-limit") {
        operations.resize(measured.operations);
        const auto reduced = Minimize(std::move(operations), measured.mismatch, options.reduction, Run);
        WriteOperations(options.report + ".reduced.replay", reduced.best, kHeader);
        WriteReduction(report, reduced);
      }
      report << '}';
    }
    if (failed) break;
  }
  if (report.is_open()) {
    report << "],\"total_ops\":" << total << ",\"result\":\"" << (failed ? "failed" : "passed") << "\"}\n";
    report.close();
    Require(!report.fail(), "report write failed");
  }
  return failed ? 1 : 0;
}
}  // namespace

int main(int argc, char** argv) {
  try {
    const auto status = Execute(Parse(argc, argv));
    std::puts(status ? "RESULT FAIL" : "RESULT PASS");
    return status;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "UNICODE PROTOCOL BLOCKED: %s\n", error.what());
    return 2;
  }
}
