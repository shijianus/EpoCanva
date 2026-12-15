#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "epocanva_backend.h"
#include "engine/french_dictionary/dictionary.h"
#include "engine/languages/latin/backend.h"
#include "engine/languages/latin/text.h"
#include "engine/locale/backend_manifest.h"
#include "latin_resource_pins.h"

namespace {
namespace fs = std::filesystem;
namespace latin = epocanva::latin;
namespace native = epocanva::french_dictionary;
namespace locale = epocanva::locale;
namespace pred = epocanva::prediction;
using Clock = std::chrono::steady_clock;
using Handle = epocanva_backend_session_handle;
using Binding = epocanva_backend_profile_resource;

void Require(bool ok, const char* reason) {
  if (!ok) throw std::runtime_error(reason);
}
void Ok(epocanva_status status, const char* action) {
  if (status != EPOCANVA_OK) {
    std::cerr << "ABI status=" << status << '\n';
    throw std::runtime_error(action);
  }
}
template <class T> T Init(std::uint32_t version = EPOCANVA_BACKEND_ABI_VERSION) {
  T value{};
  value.struct_size_bytes = sizeof(T);
  value.abi_version = version;
  return value;
}
epocanva_utf8_view View(std::string_view text) { return {text.data(), text.size()}; }
std::string Read(const fs::path& path) {
  std::ifstream stream(path, std::ios::binary);
  Require(stream.good(), "cannot read test resource");
  return {std::istreambuf_iterator<char>(stream), {}};
}
double Milliseconds(Clock::time_point start) {
  return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
PROCESS_MEMORY_COUNTERS Memory() {
  PROCESS_MEMORY_COUNTERS counters{};
  Require(GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) != 0,
          "working set unavailable");
  return counters;
}

struct Bundle {
  std::string tag, aff, dic, freq;
  const latin::Pin& pin;
  Binding binding{};
  Bundle(const fs::path& base, std::string name, const latin::Pin& identity,
         std::uint32_t language, std::uint32_t id, std::uint32_t layout)
      : tag(std::move(name)), aff((base / tag / "dictionary.aff").u8string()),
        dic((base / tag / "dictionary.dic").u8string()),
        freq((base / tag / "frequency.tsv").u8string()), pin(identity) {
    auto& profile = binding.profile;
    profile = Init<epocanva_backend_profile>(EPOCANVA_BACKEND_PROFILE_ABI_VERSION);
    profile.profile_id = id;
    profile.language = language;
    profile.variant_id = View(tag);
    profile.input_mode = EPOCANVA_BACKEND_LATIN;
    profile.output_mode = EPOCANVA_BACKEND_OUTPUT_LATIN;
    profile.keyboard_layout = layout;
    auto& resource = binding.resource;
    resource = Init<epocanva_backend_resource>();
    resource.language = language;
    resource.model_path = View(freq);
    resource.model_sha256 = View(pin.frequency_hash);
    resource.conversion_path = View(aff);
    resource.conversion_sha256 = View(pin.aff_hash);
    resource.auxiliary_path = View(dic);
    resource.auxiliary_sha256 = View(pin.dic_hash);
  }
};

epocanva_status Open(const std::vector<Binding>& bindings, epocanva_backend_handle* backend) {
  auto options = Init<epocanva_backend_profile_options>(EPOCANVA_BACKEND_PROFILE_ABI_VERSION);
  options.profiles = bindings.data();
  options.profile_count = static_cast<std::uint32_t>(bindings.size());
  return epocanva_backend_open_profiles(&options, backend);
}
struct Session {
  Handle handle = 0;
  epocanva_backend_request access = Init<epocanva_backend_request>();
  epocanva_backend_query query = Init<epocanva_backend_query>();
  const epocanva_backend_profile& profile;
  Session(epocanva_backend_handle backend, const Bundle& bundle) : profile(bundle.binding.profile) {
    auto options = Init<epocanva_backend_session_options>();
    options.language = profile.language;
    options.input_mode = profile.input_mode;
    options.context = {71, 1, EPOCANVA_PRIVACY_NORMAL, 0};
    access.context = options.context;
    query.context = access.context;
    query.query_kind = EPOCANVA_BACKEND_COMPLETION;
    query.max_continuation_words = 1;
    query.max_candidates = 10;
    Ok(epocanva_backend_profile_session_open(backend, &profile, &options, &handle), "open session");
    Require(handle != 0, "empty session");
  }
  void Set(std::string_view text) const {
    Ok(epocanva_backend_set_input(handle, &access, View(text)), "set input");
  }
  void Close() { Ok(epocanva_backend_session_close(handle), "close session"); }
};

struct Menu {
  epocanva_backend_snapshot snapshot{};
  std::string raw, preedit;
  std::vector<epocanva_backend_candidate> rows;
  std::vector<std::string> texts;
  std::size_t Rank(const std::string& target) const {
    const auto it = std::find(texts.begin(), texts.end(), target);
    return it == texts.end() ? 0 : static_cast<std::size_t>(it - texts.begin()) + 1;
  }
};
Menu Query(const Session& session) {
  Ok(epocanva_backend_query_candidates(session.handle, &session.query), "query candidates");
  auto profile = Init<epocanva_backend_profile_snapshot>(EPOCANVA_BACKEND_PROFILE_ABI_VERSION);
  profile.snapshot = Init<epocanva_backend_snapshot>();
  char bytes[8192];
  Ok(epocanva_backend_read_profile_snapshot(session.handle, &session.access, &profile,
      bytes, sizeof(bytes)), "profile snapshot");
  Menu result;
  const auto& snapshot = profile.snapshot;
  result.snapshot = snapshot;
  Require(profile.profile_id == session.profile.profile_id &&
          profile.keyboard_layout == session.profile.keyboard_layout &&
          profile.output_mode == session.profile.output_mode &&
          snapshot.language == session.profile.language && snapshot.input_mode == session.profile.input_mode &&
          snapshot.snapshot_token && snapshot.candidate_count <= session.query.max_candidates,
          "snapshot binding or bound");
  result.raw.assign(bytes + snapshot.raw_input.utf8_byte_offset, snapshot.raw_input.utf8_byte_count);
  result.preedit.assign(bytes + snapshot.preedit.utf8_byte_offset, snapshot.preedit.utf8_byte_count);
  Require(snapshot.caret_utf8_byte_offset == result.preedit.size(), "UTF-8 caret");
  std::set<std::uint64_t> tokens;
  for (std::uint32_t i = 0; i < snapshot.candidate_count; ++i) {
    auto candidate = Init<epocanva_backend_candidate>();
    Ok(epocanva_backend_read_candidate(session.handle, &session.access, snapshot.snapshot_token, i,
        &candidate, bytes, sizeof(bytes)), "read candidate");
    std::string text(bytes + candidate.text.utf8_byte_offset, candidate.text.utf8_byte_count);
    Require(candidate.candidate_token && tokens.insert(candidate.candidate_token).second &&
            candidate.snapshot_token == snapshot.snapshot_token && std::isfinite(candidate.score) &&
            candidate.input_begin_utf8_byte == 0 && candidate.input_end_utf8_byte == result.raw.size() &&
            candidate.lexeme_count <= 1 && pred::IsValidUtf8(text) && !text.empty() && !result.Rank(text),
            "candidate token, deduplication or UTF-8 span");
    if (!i) Require(text == result.raw && candidate.kind == EPOCANVA_BACKEND_RAW &&
                    candidate.lexeme_count == 0, "RAW not preserved first");
    else {
      Require(candidate.kind >= EPOCANVA_BACKEND_WORD && candidate.kind <= EPOCANVA_BACKEND_MORPHOLOGY,
              "unexpected source");
      if (i > 1 && result.rows.back().score < candidate.score) {
        std::cerr << "rank reversal at ordinal=" << i << " scores=" << result.rows.back().score
                  << "," << candidate.score << " kinds=" << result.rows.back().kind << "," << candidate.kind << '\n';
        throw std::runtime_error("unstable rank");
      }
    }
    result.rows.push_back(candidate);
    result.texts.push_back(std::move(text));
  }
  Require(result.raw.empty() || !result.rows.empty(), "empty menu");
  return result;
}

void Commit(const Session& session, const Menu& menu, std::size_t ordinal) {
  const auto handle = session.handle;
  const auto* access = &session.access;
  const auto token = menu.rows.at(ordinal).candidate_token;
  Ok(epocanva_backend_select(handle, access, menu.snapshot.snapshot_token, token), "select");
  auto commit = Init<epocanva_backend_commit>();
  Require(epocanva_backend_read_commit(handle, access, &commit, nullptr, 0) == EPOCANVA_BUFFER_TOO_SMALL,
          "commit sizing");
  auto ack = Init<epocanva_backend_ack_result>();
  Require(epocanva_backend_ack_commit(handle, access, commit.commit_token, 1, &ack) == EPOCANVA_BUSY,
          "premature ACK");
  std::string bytes(commit.required_utf8_bytes, '\0');
  Ok(epocanva_backend_read_commit(handle, access, &commit, bytes.data(), bytes.size()), "read commit");
  Require(bytes == menu.texts[ordinal] && commit.awaiting_ack && !commit.remaining_preedit.utf8_byte_count,
          "commit text or remainder");
  Ok(epocanva_backend_ack_commit(handle, access, commit.commit_token, 1, &ack), "acknowledge");
  Require(ack.consumed && !ack.learned, "unexpected default learning");
  Require(epocanva_backend_ack_commit(handle, access, commit.commit_token, 1, &ack) == EPOCANVA_STALE_SNAPSHOT &&
          epocanva_backend_select(handle, access, menu.snapshot.snapshot_token, token) == EPOCANVA_STALE_SNAPSHOT,
          "replay after ACK");
}

struct Example { std::string group, input, expected; };
std::vector<Example> Examples(const fs::path& path, const std::string& tag, std::size_t count) {
  std::vector<Example> examples;
  std::ifstream file(path, std::ios::binary);
  std::string line;
  while (std::getline(file, line)) {
    const auto a = line.find('\t'), b = line.find('\t', a + 1), c = line.find('\t', b + 1);
    Require(a < b && b < c && c < line.size() && c + 1 < line.size() &&
            line.find('\t', c + 1) == line.npos && pred::IsValidUtf8(line), "invalid test row");
    if (line.substr(0, a) != tag) continue;
    examples.push_back({line.substr(a + 1, b - a - 1), line.substr(b + 1, c - b - 1), line.substr(c + 1)});
  }
  Require(examples.size() == count, "case count mismatch");
  return examples;
}
struct Hits {
  std::size_t n = 0, top1 = 0, top3 = 0;
  void Add(std::size_t rank) { ++n; top1 += rank == 1; top3 += rank && rank <= 3; }
  void Print(const std::string& label) const {
    std::cout << label << " n=" << n << " top1=" << top1 << " top3=" << top3 << '\n';
  }
};

void Quality(Session& session, const std::vector<Example>& cases, std::string_view dataset) {
  Hits full, suggestions;
  std::map<std::string, Hits> groups;
  std::size_t ordinal = 0;
  for (const auto& example : cases) {
    ++ordinal;
    session.Set(example.input);
    session.query.max_candidates = 3;
    const auto small = Query(session);
    session.query.max_candidates = 10;
    const auto menu = Query(session);
    Require(small.texts.size() == std::min<std::size_t>(3, menu.texts.size()) &&
            std::equal(small.texts.begin(), small.texts.end(), menu.texts.begin()),
            "small menu changed the top suggestions");
    const auto rank = menu.Rank(example.expected);
    Require(menu.raw == example.input, "raw changed");
    if (example.group == "nfc") Require(menu.preedit == example.expected, "decomposed preedit");
    full.Add(rank);
    if (example.expected != example.input) {
      suggestions.Add(rank ? rank - 1 : 0);
      groups[example.group].Add(rank ? rank - 1 : 0);
      if (!rank || rank > 4) std::cerr << "outside first 3 suggestions case=" << ordinal << '\n';
    }
    if (rank) Commit(session, menu, rank - 1);
  }
  std::cout << dataset << '\n';
  full.Print("full_menu");
  suggestions.Print("non_raw");
  for (const auto& group : groups) {
    group.second.Print(group.first);
    Require(group.second.top3 != 0, "no hits in an entire category");
  }
  if (dataset == "contract")
    Require(suggestions.top3 == suggestions.n, "contract top-3 suggestion regression");
  else if (dataset == "regression")
    Require(suggestions.n == 40 && suggestions.top3 == 40 && suggestions.top1 >= 37,
            "unigram regression");
  else {
    const bool spanish = session.profile.language == EPOCANVA_BACKEND_ES;
    Require(suggestions.n == 40 && suggestions.top1 >= (spanish ? 35u : 37u) &&
            suggestions.top3 >= (spanish ? 38u : 40u), "independent suite regression");
  }
}

bool Measure(const Session& session, const std::vector<Example>& cases) {
  std::vector<double> times;
  std::vector<Menu> prior;
  for (std::size_t i = 0; i < 20; ++i) {
    session.Set(cases[i].input);
    Query(session);
  }
  for (int pass = 0; pass < 6; ++pass) {
    for (std::size_t i = 0; i < cases.size(); ++i) {
      const auto start = Clock::now();
      session.Set(cases[i].input);
      auto menu = Query(session);
      times.push_back(Milliseconds(start));
      if (times.back() > 8.0)
        std::cout << "slow_query case=" << i + 1 << " group=" << cases[i].group
                  << " elapsed_ms=" << times.back() << '\n';
      if (!pass) prior.push_back(std::move(menu));
      else {
        Require(menu.texts == prior[i].texts && menu.snapshot.search_complete == prior[i].snapshot.search_complete,
                "non-deterministic menu");
        for (std::size_t j = 0; j < menu.rows.size(); ++j) {
          const auto& a = prior[i].rows[j];
          const auto& b = menu.rows[j];
          Require(a.kind == b.kind && a.lexeme_count == b.lexeme_count && a.lexeme_ids[0] == b.lexeme_ids[0] &&
                  a.score == b.score, "non-deterministic identity");
        }
      }
    }
  }
  std::sort(times.begin(), times.end());
  const auto p = [&](std::size_t percentile) { return times[(times.size() * percentile + 99) / 100 - 1]; };
  std::cout << "warm_n=" << times.size() << " p50_ms=" << p(50) << " p95_ms=" << p(95)
            << " p99_ms=" << p(99) << " peak_working_set_bytes=" << Memory().PeakWorkingSetSize << '\n';
  return p(95) <= 8.0 && p(99) <= 16.0;
}

void Dictionary(const Bundle& bundle, const std::vector<Example>& cases) {
  const auto dictionary = native::Dictionary::Load(fs::u8path(bundle.aff), fs::u8path(bundle.dic),
      {bundle.pin.aff_hash, bundle.pin.dic_hash});
  Require(dictionary && dictionary->source().hashes_verified, "native dictionary verified");
  const auto spell = [dictionary](std::string_view text) {
    const auto result = dictionary->Spell(text);
    if (result.status != native::Status::kOk || result.forbidden) return latin::Verdict::kBlocked;
    return result.correct ? latin::Verdict::kAccepted : latin::Verdict::kUnknown;
  };
  const auto language = bundle.tag.substr(0, 2);
  const auto dic = Read(fs::u8path(bundle.dic)), freq = Read(fs::u8path(bundle.freq));
  const auto core = latin::Backend::Create(language, dic, freq, bundle.pin.frequency_hash, spell);
  Require(core && core->model()->metadata().source == pred::SourceKind::kProductionCorpus &&
          core->model()->metadata().lexeme_count > 40000, "production unigram model");
  Require(!core->Accepts("zxqzxqzxq") && !core->Accepts("a@b.com") && !core->Accepts("\xc0\xaf"),
          "invalid dictionary query");
  std::size_t checked = 0, compounds = 0;
  for (const auto& example : cases) {
    if (example.group == "exact" || example.group == "form" || example.group == "compound") {
      Require(core->Accepts(example.expected), "unrecognized exact word, inflection or compound");
      ++checked;
      if (example.group == "compound" && dictionary->Spell(example.expected).compound) ++compounds;
    }
  }
  std::cout << "dictionary_checks=" << checked << " native_compounds=" << compounds
            << " lexemes=" << core->model()->metadata().lexeme_count << '\n';
  Require(checked >= 8, "insufficient dictionary tests");
  if (language == "de") {
    Require(compounds >= 2, "native German compound rules were not exercised");
    const auto score = [&](epocanva::keyboard::Layout layout) {
      const auto result = core->Suggest("Zeiz", layout, 32, 0);
      for (const auto& row : result.rows)
        if (row.text_utf8 == "Zeit" && row.source == epocanva::candidates::Source::kSpelling)
          return row.score;
      throw std::runtime_error("missing keyboard test suggestion");
    };
    Require(score(epocanva::keyboard::Layout::kGermanQwertz) >
            score(epocanva::keyboard::Layout::kNeutral), "QWERTZ neighbours have no effect");
    auto alternatives = core->Suggest("ess", epocanva::keyboard::Layout::kGermanQwertz, 32, 0);
    std::set<pred::LexemeId> identities;
    for (const auto& row : alternatives.rows)
      if (row.text_utf8 == "essen" || row.text_utf8 == "Essen") identities.insert(row.id);
    Require(identities.size() == 2 && identities.count(0) &&
            identities.count(pred::StableLexemeId("de", "essen")), "noun and verb share a learning ID");
  }
  const auto short_query = core->Suggest(language == "de" ? "Sch" : "ca",
      epocanva::keyboard::Layout::kNeutral, 2, 1);
  Require(!short_query.complete && short_query.rows.size() <= 1, "prefix work budget");
  Require(!latin::Backend::Create(language, dic, "abc\t1\n\xc0\x80\t1\n", bundle.pin.frequency_hash, spell) &&
          !latin::Backend::Create(language, "2\na\n", freq, bundle.pin.frequency_hash, spell) &&
          !latin::Backend::Create(language, dic, "abc\t1\nabc\t1\n", bundle.pin.frequency_hash, spell),
          "malformed in-memory resources");
}

void Language(const Bundle& bundle, const fs::path& path) {
  auto cases = Examples(path, bundle.tag, 36);
  auto regression = Examples(path.parent_path() / "holdout.txt", bundle.tag, 48);
  auto independent = Examples(path.parent_path() / "independent.txt", bundle.tag, 40);
  const auto initial = Memory().WorkingSetSize;
  epocanva_backend_handle backend = 0;
  const auto load = Clock::now();
  Ok(Open({bundle.binding}, &backend), "open profile bundle");
  const auto loaded = Milliseconds(load);
  Session session(backend, bundle);
  const auto begin = Clock::now();
  session.Set(cases[10].input);
  Query(session);
  const auto first = Milliseconds(begin);
  std::cout << bundle.tag << " dictionary_bytes=" << bundle.pin.aff_bytes + bundle.pin.dic_bytes
            << " frequency_bytes=" << bundle.pin.frequency_bytes << " load_ms=" << loaded
            << " first_ms=" << first << " initial_working_set_bytes=" << initial
            << " loaded_working_set_bytes=" << Memory().WorkingSetSize << '\n';
  Quality(session, cases, "contract");
  Quality(session, regression, "regression");
  Quality(session, independent, "independent");
  auto all = cases;
  all.insert(all.end(), regression.begin(), regression.end());
  all.insert(all.end(), independent.begin(), independent.end());
  const bool latency_ok = Measure(session, all);
  session.Close();
  Ok(epocanva_backend_close(backend), "close profile");
  // Separate direct proof, after sampling process peak and releasing the ABI instance.
  Dictionary(bundle, all);
  Require(latency_ok, "synchronous latency target exceeded");
}

void Reject(Binding binding, epocanva_status reason) {
  epocanva_backend_handle handle = 123;
  Require(Open({binding}, &handle) == reason && !handle, "invalid bundle was not refused atomically");
}
void NegativeResources(const Bundle& a, const Bundle& b) {
  auto bad = a.binding;
  bad.resource = b.binding.resource;
  Reject(bad, EPOCANVA_BACKEND_INVALID_PROFILE);
  bad.resource.language = a.binding.profile.language;
  Reject(bad, EPOCANVA_BACKEND_INVALID_RESOURCE);  // all three other-language hashes are valid
  bad = a.binding;
  bad.profile.keyboard_layout = b.binding.profile.keyboard_layout;
  Reject(bad, EPOCANVA_BACKEND_UNAVAILABLE);
  bad = a.binding;
  bad.profile.variant_id = b.binding.profile.variant_id;
  Reject(bad, EPOCANVA_BACKEND_UNAVAILABLE);
  bad = a.binding;
  bad.profile.profile_id = b.binding.profile.profile_id;
  Reject(bad, EPOCANVA_BACKEND_UNAVAILABLE);
  bad = a.binding;
  bad.resource.auxiliary_path = {};
  Reject(bad, EPOCANVA_BACKEND_INVALID_RESOURCE);
  for (const auto member : {&epocanva_backend_resource::auxiliary_path,
                            &epocanva_backend_resource::conversion_path,
                            &epocanva_backend_resource::model_path}) {
    bad = a.binding;
    auto& path = bad.resource.*member;
    const auto real = fs::u8path(std::string(path.data, path.utf8_byte_count));
    const auto temp = fs::current_path() / ("latin-test-" + std::to_string(GetCurrentProcessId()) + real.extension().string());
    Require(!fs::exists(temp), "unexpected temp file");
    const auto local = temp.u8string();
    path = View(local);
    Reject(bad, EPOCANVA_BACKEND_INVALID_RESOURCE);
    auto bytes = Read(real);
    bytes.at(bytes.size() / 2) ^= 1;
    {
      std::ofstream output(temp, std::ios::binary);
      output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
      Require(output.good(), "negative control write");
    }
    Reject(bad, EPOCANVA_BACKEND_INVALID_RESOURCE);
    Require(fs::remove(temp), "remove temporary negative control");
  }
}
void Isolation(const Bundle& es, const Bundle& de) {
  locale::LocaleRegistry registry;
  const auto profiles = locale::BuiltinProfiles();
  const auto rows = locale::BackendManifestRows();
  Require(profiles.size() == 10 && rows.size() == 15 &&
          locale::ValidateBackendManifestRows(rows, profiles) == locale::BackendManifestError::kOk &&
          !locale::BackendManifestJson().empty(), "Latin manifest");
  for (const auto& profile : profiles) Require(registry.Register(profile).ok(), "locale registration");
  for (const auto* bundle : {&es, &de}) {
    locale::LanguageTag tag;
    Require(locale::ParseLanguageTag(bundle->tag, &tag) == locale::TagError::kOk &&
            registry.Resolve({tag, "latin"}).status == locale::ResolutionStatus::kResolved, "locale lookup");
  }
  NegativeResources(es, de);
  NegativeResources(de, es);
  epocanva_backend_handle backend = 0;
  Ok(Open({es.binding, de.binding}, &backend), "dual open");
  Session spanish(backend, es), german(backend, de);
  for (auto* s : {&spanish, &german}) {
    auto options = Init<epocanva_backend_session_options>();
    options.language = s->profile.language;
    options.input_mode = s->profile.input_mode;
    options.context = s->access.context;
    for (const auto privacy : {EPOCANVA_PRIVACY_UNKNOWN, EPOCANVA_PRIVACY_SENSITIVE}) {
      options.context.privacy_class = privacy;
      options.learning_enabled = 1;
      Handle denied = 123;
      Require(epocanva_backend_profile_session_open(backend, &s->profile, &options, &denied) ==
              EPOCANVA_PRIVACY_DENIED && !denied, "private session open");
      auto query = s->query;
      query.context = options.context;
      query.learning_enabled = 1;
      Require(epocanva_backend_query_candidates(s->handle, &query) == EPOCANVA_PRIVACY_DENIED,
              "private query");
      auto denied_access = s->access;
      denied_access.context = options.context;
      denied_access.learning_enabled = 1;
      auto snapshot = Init<epocanva_backend_snapshot>();
      Require(epocanva_backend_set_input(s->handle, &denied_access, View("word")) == EPOCANVA_PRIVACY_DENIED &&
              epocanva_backend_read_snapshot(s->handle, &denied_access, &snapshot, nullptr, 0) ==
                  EPOCANVA_PRIVACY_DENIED && !snapshot.required_utf8_bytes && !snapshot.snapshot_token,
              "private modification or snapshot disclosure");
    }
    s->Set("");
    auto next = s->query;
    next.query_kind = EPOCANVA_BACKEND_NEXT_WORD;
    Require(epocanva_backend_query_candidates(s->handle, &next) == EPOCANVA_BACKEND_UNAVAILABLE,
            "unexpected prediction on unigram model");
    for (const std::string_view bad : {"\xf0\x80\x80\x80", "\xed\xa0\x80", "\xff", "\xc3"}) {
      Require(epocanva_backend_set_input(s->handle, &s->access, View(bad)) == EPOCANVA_INVALID_ARGUMENT &&
              epocanva_backend_push_utf8(s->handle, &s->access, View(bad)) == EPOCANVA_INVALID_UTF8,
              "invalid UTF-8 accepted");
    }
    for (const auto text : {"https://example.org", "a@b.com", "uno dos", "Code99", u8"漢字"}) {
      s->Set(text);
      const auto menu = Query(*s);
      Require(menu.preedit == text && menu.texts.size() == 1, "protected token was rewritten");
    }
    s->Set("sch");
    s->query.max_candidates = 1;
    Require(Query(*s).texts.size() == 1, "candidate cap");
    s->query.max_candidates = 10;
    s->query.search_budget = 1;
    s->Set("zzzzzzzzz");
    Require(!Query(*s).snapshot.search_complete, "tiny edit budget not surfaced");
    s->query.search_budget = 0;
  }
  spanish.Set("viajabamos");
  const auto inflection = Query(spanish);
  Require(inflection.Rank(u8"viajábamos") == 2 &&
          inflection.rows[1].kind == EPOCANVA_BACKEND_MORPHOLOGY &&
          inflection.rows[1].lexeme_count == 0, "Spanish affix-only accent restoration");
  Commit(spanish, inflection, 1);
  spanish.Set("man");
  Ok(epocanva_backend_push_utf8(spanish.handle, &spanish.access, View(u8"̃ana")), "push combining input");
  const auto decomposed = Query(spanish);
  Require(decomposed.preedit == u8"mañana" && decomposed.Rank(u8"mañana") == 2, "normalized selection");
  Ok(epocanva_backend_backspace(spanish.handle, &spanish.access), "backspace");
  Require(epocanva_backend_select(spanish.handle, &spanish.access, decomposed.snapshot.snapshot_token,
          decomposed.rows[1].candidate_token) == EPOCANVA_STALE_SNAPSHOT, "stale after backspace");
  spanish.Set("manana");
  german.Set("haus");
  const auto previous = Query(spanish);
  const auto a = Query(spanish), b = Query(german);
  Require(previous.snapshot.snapshot_token != a.snapshot.snapshot_token &&
          epocanva_backend_select(spanish.handle, &spanish.access, previous.snapshot.snapshot_token,
              previous.rows.at(1).candidate_token) == EPOCANVA_STALE_SNAPSHOT &&
          epocanva_backend_select(spanish.handle, &spanish.access, a.snapshot.snapshot_token,
              previous.rows.at(1).candidate_token) == EPOCANVA_STALE_SNAPSHOT,
          "replayed tokens after same-input refresh");
  Require(a.Rank(u8"mañana") == 2 && b.Rank("Haus") == 2 &&
          a.rows[1].lexeme_ids[0] == pred::StableLexemeId("es", u8"mañana") &&
          b.rows[1].lexeme_ids[0] == pred::StableLexemeId("de", "haus"), "binding or lexeme identity");
  Require(epocanva_backend_select(german.handle, &german.access, a.snapshot.snapshot_token,
          a.rows[1].candidate_token) == EPOCANVA_STALE_SNAPSHOT &&
          epocanva_backend_select(german.handle, &german.access, b.snapshot.snapshot_token,
          a.rows[1].candidate_token) == EPOCANVA_STALE_SNAPSHOT, "cross-session selection");
  auto stale = spanish.access;
  ++stale.context.generation;
  Require(epocanva_backend_select(spanish.handle, &stale, a.snapshot.snapshot_token,
          a.rows[1].candidate_token) == EPOCANVA_STALE_SNAPSHOT, "wrong context generation");
  Commit(spanish, a, 1);
  Commit(german, b, 1);
  spanish.Set("haus");
  german.Set("manana");
  Require(!Query(spanish).Rank("Haus") && !Query(german).Rank(u8"mañana"), "foreign language leak");
  const auto old = Query(german);
  Ok(epocanva_backend_cancel(german.handle, &german.access), "cancel");
  Require(epocanva_backend_select(german.handle, &german.access, old.snapshot.snapshot_token,
          old.rows.front().candidate_token) == EPOCANVA_STALE_SNAPSHOT, "stale cancel");
  spanish.Close();
  german.Close();
  Ok(epocanva_backend_close(backend), "dual close");
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
  try {
    Require(argc == 4, "expected resource directory, corpus and mode");
    const Bundle es(argv[1], "es-ES", latin::kSpanish, EPOCANVA_BACKEND_ES, 14, EPOCANVA_BACKEND_KEYBOARD_NEUTRAL);
    const Bundle de(argv[1], "de-DE", latin::kGerman, EPOCANVA_BACKEND_DE, 15, EPOCANVA_BACKEND_KEYBOARD_GERMAN_QWERTZ);
    const auto mode = fs::path(argv[3]).u8string();
    if (mode == es.tag) Language(es, argv[2]);
    else if (mode == de.tag) Language(de, argv[2]);
    else if (mode == "isolation") Isolation(es, de);
    else throw std::runtime_error("unknown test");
  } catch (const std::exception& e) {
    std::cerr << "FAIL " << e.what() << '\n';
    return 1;
  }
  return 0;
}
