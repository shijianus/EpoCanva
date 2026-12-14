#include "backend.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "engine/backend_session/session.h"
#include "engine/lexical_service/lexical_service.h"
#include "engine/prediction/abbreviation.h"
#include "epocanva_backend.h"
#include "unicode/boundary_map.h"

namespace {
namespace flow = epocanva::backend_session;
namespace lex = epocanva::lexical;
namespace pred = epocanva::prediction;
namespace cand = epocanva::candidates;
namespace learning = epocanva::learning;

// data/manifests/product-package-files.inc, data/backend/en/*.tsv
constexpr char kModel[] = "51717a82412b7f82abd4bf81a77cd3dc39c0392e184f211c4cad2fe31021a2ad";
constexpr char kExpansions[] = "8d1295f2b337ba2c92b194a5e292bda60073abd4ae7c1d8f6327633c2d5e6b3f";
struct Runtime {
  std::shared_ptr<const pred::Model> model;
  std::shared_ptr<const pred::abbreviation::Decoder> decoder;
  std::unique_ptr<lex::LexicalService> dictionary;
  learning::Catalog catalog;
};
struct Session {
  std::shared_ptr<const Runtime> runtime;
  flow::Access access;
  std::unique_ptr<flow::Session> state;
};
std::mutex registry;
std::map<uint64_t, std::shared_ptr<const Runtime>> runtimes;
std::map<uint64_t, Session> sessions;
uint64_t serial = 0;

// Called only with registry held. Never recycle an identity, even after close.
uint64_t NewId() {
  if (serial == INT64_MAX) throw std::overflow_error("identity exhausted");
  return ++serial;
}
template<class F> int Guard(F action) noexcept {
  try { return action(); } catch (...) { return EA_INTERNAL; }
}
int Result(flow::Status s) {
  switch (s) {
    case flow::Status::kOk: return EA_OK;
    case flow::Status::kStale: return EA_STALE;
    case flow::Status::kDenied: return EA_DENIED;
    case flow::Status::kBusy: return EA_BUSY;
    case flow::Status::kWrongThread: return EA_WRONG_THREAD;
    case flow::Status::kInvalid: return EA_INVALID;
    default: return EA_INTERNAL;
  }
}
template<class F> int With(uint64_t id, uint64_t generation, F action) {
  return Guard([&]() -> int {
    std::lock_guard<std::mutex> lock(registry);
    auto it = sessions.find(id);
    if (it == sessions.end()) return EA_CLOSED;
    auto& session = it->second;
    auto access = session.access;
    access.generation = generation;
    const int status = Result(session.state->Check(access));
    if (status != EA_OK) return status;
    return action(session);
  });
}
void Copy(uint64_t token, const std::string& text, ea_text* out) {
  if (text.size() > sizeof(out->text_utf8)) throw std::length_error("UTF-8 bytes");
  out->id = token;
  out->size_utf8_bytes = text.size();
  std::memcpy(out->text_utf8, text.data(), text.size());
}
uint32_t Kind(lex::CandidateType type) {
  switch (type) {
    case lex::CandidateType::kSpelling: return EPOCANVA_BACKEND_SPELLING;
    case lex::CandidateType::kMorphology: return EPOCANVA_BACKEND_MORPHOLOGY;
    case lex::CandidateType::kAbbreviation:
    case lex::CandidateType::kContraction: return EPOCANVA_BACKEND_EXPANSION;
    default: return EPOCANVA_BACKEND_WORD;
  }
}

int Publish(Session& s, const std::string& raw, ea_menu* out) {
  const auto& r = *s.runtime;
  const auto context = s.state->Context(s.access);
  std::vector<flow::Candidate> rows;
  bool complete = true;
  auto append = [&](uint32_t kind, const std::string& text,
                    const std::vector<pred::LexemeId>& ids, double score, bool exact = false) {
    flow::Candidate row;
    row.kind = kind;
    row.text_utf8 = text;
    row.input_end_utf8_byte = raw.size();
    row.lexeme_ids = ids;
    row.score = score;
    row.exact_expansion = exact;
    rows.push_back(std::move(row));
  };
  if (raw.empty()) {
    pred::PredictOptions options;
    options.language_id = "en";
    options.max_index_entries = 512;
    const auto next = r.model->Predict(std::nullopt, context, options);
    complete = next.complete;
    for (const auto& item : next.suggestions) {
      if (item.tokens_utf8.size() == 1 && r.model->Find(item.lexeme_ids.front())->kind == pred::TokenKind::kWord)
        append(EPOCANVA_BACKEND_PREDICTION, item.tokens_utf8.front(), item.lexeme_ids, item.log_probability);
    }
  } else {
    // Raw is the user's explicit literal choice, never a fabricated prediction.
    append(EPOCANVA_BACKEND_RAW, raw, {}, 0);
    const auto result = r.dictionary->Suggest("en", raw);
    complete = !(result.prefix_budget_exhausted || result.spelling_budget_exhausted ||
                 result.morphology_budget_exhausted || result.segmentation_budget_exhausted);
    for (const auto& item : result.candidates) {
      if (item.type == lex::CandidateType::kOriginal || item.lexeme_ids.empty()) continue;
      auto history = context;
      double score = item.match_log_score;
      for (auto id : item.lexeme_ids) {
        score += r.model->Score(history, id).log_probability;
        history.push_back(id);
        if (history.size() > 2) history.erase(history.begin());
      }
      append(Kind(item.type), item.text_utf8, item.lexeme_ids, score);
    }
    if (result.status == lex::QueryStatus::kOk) {
      pred::abbreviation::Options options;
      options.enable_initialism = false;
      const auto expansions = r.decoder->Decode(raw, context, "en", options);
      for (const auto& item : expansions.suggestions) {
        if (item.exact_key) append(EPOCANVA_BACKEND_EXPANSION, item.text_utf8,
                                   item.lexeme_ids, item.log_probability, true);
      }
    }
    std::stable_sort(rows.begin() + 1, rows.end(), [](const auto& a, const auto& b) {
      if (a.exact_expansion != b.exact_expansion) return a.exact_expansion;
      return a.score > b.score;
    });
  }
  std::vector<flow::Candidate> menu;
  for (auto& row : rows) {
    if (std::any_of(menu.begin(), menu.end(), [&](const auto& prior) {
          return prior.text_utf8 == row.text_utf8;
        })) continue;
    if (!cand::Describe("en", "latin", EPOCANVA_BACKEND_EN, EPOCANVA_BACKEND_LATIN,
                        row.kind, row.text_utf8, row.lexeme_ids, row.score, &row.contract))
      return EA_INVALID;
    row.contract.input_end_utf8_byte = raw.size();
    std::string reason;
    if (!cand::Validate(row.contract, &reason)) return EA_INTERNAL;
    menu.push_back(std::move(row));
    if (menu.size() == EA_MENU_ROWS) break;
  }
  auto status = s.state->SetInput(raw, raw, s.access);
  if (status != flow::Status::kOk) return Result(status);
  status = s.state->Publish(std::move(menu), complete, s.access);
  if (status != flow::Status::kOk) return Result(status);
  flow::Snapshot snapshot;
  status = s.state->ReadSnapshot(s.access, &snapshot);
  if (status != flow::Status::kOk) return Result(status);
  out->generation = s.access.generation;
  out->version = snapshot.token;
  Copy(0, snapshot.preedit_utf8, &out->preedit);
  for (const auto& row : snapshot.candidates) Copy(row.token, row.text_utf8, &out->rows[out->row_count++]);
  return EA_OK;
}
}  // namespace

int ea_create(const char* model, size_t model_bytes, const char* expansions,
              size_t expansion_bytes, uint64_t* runtime) {
  if (!runtime) return EA_INVALID;
  *runtime = 0;
  if (!model || !expansions || !model_bytes || !expansion_bytes ||
      model_bytes > 16 * 1024 * 1024 || expansion_bytes > 65536) return EA_RESOURCE;
  return Guard([&]() -> int {
    std::string_view corpus(model, model_bytes), abbreviations(expansions, expansion_bytes);
    if (pred::Model::ResourceSha256(corpus) != kModel ||
        pred::Model::ResourceSha256(abbreviations) != kExpansions) return EA_RESOURCE;
    auto r = std::make_shared<Runtime>();
    r->model = pred::Model::LoadUtf8(corpus);
    if (!r->model) return EA_RESOURCE;
    r->dictionary = lex::LexicalService::Create(*r->model);
    r->decoder = pred::abbreviation::Decoder::Build(r->model, abbreviations);
    if (!r->dictionary || !r->decoder) return EA_RESOURCE;
    r->catalog.name_space = "android.en";
    r->catalog.sha256 = kModel;
    for (const auto& word : r->model->lexemes()) r->catalog.admitted_ids.push_back(word.id);
    std::lock_guard<std::mutex> lock(registry);
    auto id = NewId();
    runtimes.emplace(id, std::move(r));
    *runtime = id;
    return EA_OK;
  });
}
int ea_release(uint64_t runtime) {
  return Guard([&] {
    std::lock_guard<std::mutex> lock(registry);
    auto it = runtimes.find(runtime);
    if (it == runtimes.end()) return EA_CLOSED;
    if (!it->second.unique()) return EA_BUSY;
    runtimes.erase(it);
    return EA_OK;
  });
}
int ea_open(uint64_t runtime, int normal, uint64_t* session, uint64_t* generation) {
  if (!session || !generation || session == generation) return EA_INVALID;
  *session = *generation = 0;
  if (normal != 1) return EA_DENIED;
  return Guard([&] {
    std::lock_guard<std::mutex> lock(registry);
    auto it = runtimes.find(runtime);
    if (it == runtimes.end()) return EA_CLOSED;
    const auto id = NewId();
    flow::Access access{learning::PrivacyClass::kNormal, false, id, NewId()};
    auto state = flow::Session::Create(it->second->catalog, kModel, access);
    if (!state) return EA_INTERNAL;
    sessions.emplace(id, Session{it->second, access, std::move(state)});
    *session = id;
    *generation = access.generation;
    return EA_OK;
  });
}
int ea_close(uint64_t id) {
  return Guard([&]() -> int {
    std::lock_guard<std::mutex> lock(registry);
    auto it = sessions.find(id);
    if (it == sessions.end()) return EA_CLOSED;
    int status = Result(it->second.state->Check(it->second.access));
    if (status == EA_OK) sessions.erase(it);
    return status;
  });
}
int ea_input(uint64_t id, uint64_t generation, const char* utf8, size_t size_utf8_bytes, ea_menu* out) {
  if (!out) return EA_INVALID;
  *out = {};
  if (!utf8 || size_utf8_bytes > EA_MAX_PREEDIT_BYTES) return EA_INVALID;
  return With(id, generation, [&](Session& s) -> int {
    std::string raw(utf8, size_utf8_bytes);
    if (raw.find('\0') != std::string::npos || !epocanva::unicode::DecodeUtf8(raw)) return EA_INVALID;
    return Publish(s, raw, out);
  });
}
int ea_select(uint64_t id, uint64_t generation, uint64_t version, uint64_t candidate_id, ea_text* commit) {
  if (!commit) return EA_INVALID;
  *commit = {};
  return With(id, generation, [&](Session& s) -> int {
    auto status = s.state->Select(version, candidate_id, {}, s.access);
    if (status != flow::Status::kOk) return Result(status);
    flow::Commit pending;
    status = s.state->ReadCommit(s.access, &pending);
    if (status != flow::Status::kOk) return Result(status);
    Copy(pending.token, pending.text_utf8, commit);
    return Result(s.state->MarkCommitCopied(pending.token, s.access));
  });
}
int ea_ack(uint64_t id, uint64_t generation, uint64_t token, int accepted) {
  if (accepted != 0 && accepted != 1) return EA_INVALID;
  return With(id, generation, [&](Session& s) {
    return Result(s.state->Acknowledge(token, accepted != 0, [&] { return s.access; }).status);
  });
}
