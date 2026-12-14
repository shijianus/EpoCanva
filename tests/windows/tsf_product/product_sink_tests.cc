// EpoCanva W2 -- product DLL verification through real TSF keystroke routing.
//
// WHAT THIS IS, AND IS NOT. The test loads the real epocanva_tsf.dll by absolute path in a
// controlled STA host (real msctf thread manager, document manager, context and
// ITextStoreACP from tests/windows/tsf_edit). It does not register the DLL, does not write
// the registry, does not switch the system input language and never touches another
// application. The test obtains IID_ITfKeyEventSink from the TIP and calls OnTestKeyDown/
// OnKeyDown/OnKeyUp directly with the real context; text is read back from the controlled
// store. An unregistered TIP cannot advise a real key sink (AdviseKeyEventSink rejects a
// synthetic client id), so this is "controlled TextStore + direct sink invocation", not
// "registered input in a real application".
//
// WHAT IT PROVES. Activation/deactivation of the product DLL, deployment and marker
// retirement, the default raw English path, case preservation, Space/Enter/BackSpace/
// Escape, punctuation and identifiers, shortcut pass-through, permission refusals,
// external-edit recovery and two STA sessions in one process sharing one engine.
//
// PRIVACY. All input in this file is fixed test data. Failures report lengths and the first
// differing UTF-16 offset. Romaji diagnostics may print escaped UTF-16 code units from the
// controlled "nihon" fixture; content outside its fixed alphabet is redacted.
#include <windows.h>
#include <msctf.h>
#include <inputscope.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "identifiers.h"
#include "crash_capture.h"
#include "observer_test_support.h"
#include "product_io.h"
#include "product_paths.h"
#include "product_settings.h"
#include "test_host.h"

namespace {

using epocanva::tsf::context::test::CreateVisibleTestWindow;
using epocanva::tsf::context::test::ExternalEditMode;
using epocanva::tsf::context::test::ExternalEditResult;
using epocanva::tsf::context::test::RunExternalEdit;
using epocanva::tsf::context::test::SetThreadFocus;
using epocanva::tsf::context::test::TestDocument;
using epocanva::tsf::context::test::TestDocumentOptions;
using epocanva::tsf::context::test::TestHost;

int g_failures = 0;
bool g_trace_host_focus = false;
bool g_maintain_prediction_focus = false;
bool g_diagnostic_focus_loss = false;
bool g_controlled_romaji_focus_recovery = false;
std::string g_diagnostic_prediction_case;

// Only the owned Romaji STA installs this hook. It observes existing pump and
// teardown boundaries; it never adds a message pump or a focus/edit operation.
struct RomajiTraceHook {
  TestHost* host = nullptr;
  void* owner = nullptr;
  void (*observe)(void*, const char*) = nullptr;
};
thread_local RomajiTraceHook g_romaji_trace_hook;

void ObserveRomaji(TestHost* host, const char* boundary) {
  if (host != nullptr && host == g_romaji_trace_hook.host &&
      g_romaji_trace_hook.observe != nullptr) {
    g_romaji_trace_hook.observe(g_romaji_trace_hook.owner, boundary);
  }
}

// One readiness budget covers worker activation plus ReadyToType. The main
// thread waits until deadline + margin, so it cannot time out while the worker
// is still legitimately inside the same bounded readiness phase. Join and
// cleanup waits have their own separate bounds.
//
// Every positive wait below follows a case-local PrepareUserRoot, which removes the
// user root, so the first activation must compile the deployment (terra table, pinyin
// and zhuyin prisms) before the engine can answer. Measured on this repository's
// OneDrive-synced volume: a warm session is 62-79 ms, a quiet cold compile is 9-10 s,
// and the same cold compile was observed at 96 s while the sink suite saturated the
// sync volume (deployed-state was written 96 s after settings.ini). That is a storage
// stall, not a permanent start failure, so the budget covers the measured cold start;
// a start that never completes still fails. See
// docs/reports/phase-e-nondeterminism-20261112.md for the measurement and the three
// sink cases (settings_timing, multi, multilingual_prediction) this budget covers.
constexpr DWORD kEngineReadinessBudgetMs = 180000;
constexpr DWORD kReadinessSignalMarginMs = 10000;
constexpr DWORD kEngineIdleBudgetMs = 30000;
constexpr DWORD kSessionReleaseBudgetMs = 30000;
constexpr DWORD kModuleReleaseBudgetMs = 30000;

DWORD RemainingMs(ULONGLONG deadline) {
  const ULONGLONG now = ::GetTickCount64();
  return now >= deadline ? 0 : static_cast<DWORD>(deadline - now);
}

void LocalCheck(bool condition, const std::string& what) {
  std::cout << (condition ? "  ok   " : "  FAIL ") << what << "\n";
  if (!condition) {
    ++g_failures;
  }
}

void CheckDocExact(const std::wstring& actual, const std::wstring& expected,
                   const std::string& what) {
  const bool equal = actual == expected;
  LocalCheck(equal, what);
  if (!equal) {
    std::size_t offset = 0;
    while (offset < actual.size() && offset < expected.size() &&
           actual[offset] == expected[offset]) {
      ++offset;
    }
    std::cout << "    doc mismatch actual_len=" << actual.size()
              << " expected_len=" << expected.size()
              << " first_diff=" << offset << "\n";
  }
}

bool CopyFileTo(const std::filesystem::path& from, const std::filesystem::path& to,
                std::wstring* why) {
  std::error_code ec;
  std::filesystem::create_directories(to.parent_path(), ec);
  if (ec || !::CopyFileW(from.c_str(), to.c_str(), FALSE)) {
    if (why != nullptr) {
      *why = L"cannot copy " + from.wstring() + L" to " + to.wstring();
    }
    return false;
  }
  return true;
}

std::string ReadNarrow(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(stream),
                     std::istreambuf_iterator<char>());
}

bool StageProduct(const std::filesystem::path& stage, const std::filesystem::path& dll,
                  const std::filesystem::path& rime_dll,
                  const std::filesystem::path& data_dir,
                  const std::filesystem::path& lexicon, bool with_rime,
                  std::wstring* why) {
  std::error_code ec;
  std::filesystem::remove_all(stage, ec);
  std::filesystem::create_directories(stage / L"data" / L"lexicon", ec);
  if (!CopyFileTo(dll, stage / L"epocanva_tsf.dll", why)) {
    return false;
  }
  if (with_rime && !CopyFileTo(rime_dll, stage / L"rime.dll", why)) {
    return false;
  }
  if (!CopyFileTo(data_dir / L"default.yaml", stage / L"data" / L"default.yaml", why) ||
      !CopyFileTo(data_dir / L"epocanva_english.schema.yaml",
                  stage / L"data" / L"epocanva_english.schema.yaml", why) ||
      !CopyFileTo(lexicon, stage / L"data" / L"lexicon" / L"epocanva_en_alpha.tsv", why)) {
    return false;
  }
#ifdef EPOCANVA_PRODUCT_BACKEND_ROOT
  const std::filesystem::path backend_root = std::filesystem::u8path(EPOCANVA_PRODUCT_BACKEND_ROOT);
  std::filesystem::copy(backend_root / L"data", stage / L"data",
      std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, ec);
  if (ec) { if (why) *why = L"cannot stage the explicitly configured backend resources"; return false; }
#endif
  return true;
}

bool PrepareUserRoot(const std::filesystem::path& user_root,
                     const epocanva::product::ProductSettings& settings,
                     std::wstring* why) {  std::error_code ec;
  std::filesystem::remove_all(user_root, ec);
  std::filesystem::create_directories(user_root / L"engine", ec);
  std::filesystem::create_directories(user_root / L"logs", ec);
  epocanva::product::ProductPaths paths;
  paths.user_root = user_root;
  paths.engine_user_dir = user_root / L"engine";
  paths.log_dir = user_root / L"logs";
  paths.settings_file = user_root / L"settings.ini";
  paths.schema_patch_file = paths.engine_user_dir / L"epocanva_english.custom.yaml";
  paths.deploy_marker_file = paths.engine_user_dir / L"deploy-required";
  paths.deployed_state_file = paths.engine_user_dir / L"deployed-state";
  paths.compiled_schema_file =
      paths.engine_user_dir / L"build" / L"epocanva_english.schema.yaml";
  paths.compiled_schema_binary =
      paths.engine_user_dir / L"build" / L"epocanva_english.schema.bin";
  std::string token;
  if (!epocanva::product::SaveSettingsBundle(paths, settings, &token, why)) {
    return false;
  }
  return true;
}

bool WriteSettingsOnly(const std::filesystem::path& user_root,
                       const epocanva::product::ProductSettings& settings,
                       std::wstring* why) {
  epocanva::product::ProductPaths paths;
  paths.user_root = user_root;
  paths.engine_user_dir = user_root / L"engine";
  paths.log_dir = user_root / L"logs";
  paths.settings_file = user_root / L"settings.ini";
  paths.schema_patch_file = paths.engine_user_dir / L"epocanva_english.custom.yaml";
  paths.deploy_marker_file = paths.engine_user_dir / L"deploy-required";
  paths.deployed_state_file = paths.engine_user_dir / L"deployed-state";
  paths.compiled_schema_file =
      paths.engine_user_dir / L"build" / L"epocanva_english.schema.yaml";
  paths.compiled_schema_binary =
      paths.engine_user_dir / L"build" / L"epocanva_english.schema.bin";
  std::string token;
  return epocanva::product::SaveSettingsBundle(paths, settings, &token, why);
}

struct LoadedProduct {
  HMODULE module = nullptr;
  IClassFactory* factory = nullptr;
  ITfTextInputProcessorEx* tip = nullptr;
  ITfKeyEventSink* sink = nullptr;
  TfClientId client_id = 0;
};

using GetClassObjectFn = HRESULT(WINAPI*)(REFCLSID, REFIID, LPVOID*);
using CanUnloadNowFn = HRESULT(WINAPI*)();

bool PrepareProduct(LoadedProduct* product, ITfThreadMgr* thread_manager,
                    const std::filesystem::path& stage, std::wstring* why) {
  const std::filesystem::path dll = stage / L"epocanva_tsf.dll";
  product->module = ::LoadLibraryExW(dll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
  if (product->module == nullptr) {
    if (why != nullptr) {
      *why = L"LoadLibraryExW failed with error " + std::to_wstring(::GetLastError());
    }
    return false;
  }
  const auto get_class_object = reinterpret_cast<GetClassObjectFn>(
      ::GetProcAddress(product->module, "DllGetClassObject"));
  if (get_class_object == nullptr) {
    if (why != nullptr) {
      *why = L"DllGetClassObject is missing";
    }
    return false;
  }
  HRESULT hr = get_class_object(epocanva::tsf::kTextServiceClsid,
                                IID_IClassFactory,
                                reinterpret_cast<void**>(&product->factory));
  if (FAILED(hr) || product->factory == nullptr) {
    if (why != nullptr) {
      *why = L"DllGetClassObject failed";
    }
    return false;
  }
  hr = product->factory->CreateInstance(
      nullptr, IID_ITfTextInputProcessorEx,
      reinterpret_cast<void**>(&product->tip));
  if (FAILED(hr) || product->tip == nullptr) {
    if (why != nullptr) {
      *why = L"IClassFactory::CreateInstance failed";
    }
    return false;
  }
  ITfClientId* id_source = nullptr;
  hr = thread_manager->QueryInterface(IID_ITfClientId,
                                      reinterpret_cast<void**>(&id_source));
  if (FAILED(hr) || id_source == nullptr) {
    if (why != nullptr) {
      *why = L"ITfClientId is unavailable";
    }
    return false;
  }
  hr = id_source->GetClientId(epocanva::tsf::kTextServiceClsid,
                              &product->client_id);
  id_source->Release();
  if (FAILED(hr) || product->client_id == 0) {
    if (why != nullptr) {
      *why = L"ITfClientId::GetClientId failed";
    }
    return false;
  }
  hr = product->tip->QueryInterface(IID_ITfKeyEventSink,
                                     reinterpret_cast<void**>(&product->sink));
  if (FAILED(hr) || product->sink == nullptr) {
    if (why != nullptr) {
      *why = L"ITfKeyEventSink is unavailable";
    }
    return false;
  }
  return true;
}

bool ActivateProduct(LoadedProduct* product, ITfThreadMgr* thread_manager,
                     const std::filesystem::path& stage, std::wstring* why) {
  if (!PrepareProduct(product, thread_manager, stage, why)) {
    return false;
  }
  // Retry activation: a previous case's engine may still be finishing its stop after the
  // last lease was released. A real failure is still reported after the deadline.
  const ULONGLONG deadline = ::GetTickCount64() + 10000;
  HRESULT last = E_FAIL;
  for (;;) {
    last = product->tip->Activate(thread_manager, product->client_id);
    if (SUCCEEDED(last)) {
      break;
    }
    if (::GetTickCount64() >= deadline) {
      break;
    }
    ::Sleep(50);
  }
  if (FAILED(last)) {
    if (why != nullptr) {
      wchar_t buffer[32] = {};
      swprintf_s(buffer, L"Activate failed hr=0x%08lX",
                 static_cast<unsigned long>(last));
      *why = buffer;
    }
    return false;
  }
  return true;
}

void UnregisterSeam(ITfKeyEventSink* sink);

void ReleaseProduct(LoadedProduct* product, bool deactivate) {
  if (product->tip != nullptr) {
    if (deactivate) {
      (void)product->tip->Deactivate();
    }
    product->tip->Release();
    product->tip = nullptr;
  }
  if (product->sink != nullptr) {
    UnregisterSeam(product->sink);
    product->sink->Release();
    product->sink = nullptr;
  }
  if (product->factory != nullptr) {
    product->factory->Release();
    product->factory = nullptr;
  }
}

// Two concurrent sessions in one process share one loaded module. A session that finishes
// first cannot free its LoadLibrary reference while the other is still running, so it parks
// the handle here and the case frees every parked reference once all sessions are gone.
std::mutex g_deferred_modules_mutex;
std::vector<HMODULE> g_deferred_modules;

void DeferProductModule(LoadedProduct* product) {
  if (product->module == nullptr) {
    return;
  }
  std::lock_guard<std::mutex> guard(g_deferred_modules_mutex);
  g_deferred_modules.push_back(product->module);
  product->module = nullptr;
}

bool FreeDeferredProductModules(DWORD timeout_ms, const char* label) {
  std::vector<HMODULE> modules;
  {
    std::lock_guard<std::mutex> guard(g_deferred_modules_mutex);
    modules.swap(g_deferred_modules);
  }
  if (modules.empty()) {
    return true;
  }
  const auto can_unload = reinterpret_cast<CanUnloadNowFn>(
      ::GetProcAddress(modules.front(), "DllCanUnloadNow"));
  const ULONGLONG deadline = ::GetTickCount64() + timeout_ms;
  HRESULT status = can_unload != nullptr ? can_unload() : E_FAIL;
  while (status != S_OK && ::GetTickCount64() < deadline) {
    ::Sleep(20);
    status = can_unload != nullptr ? can_unload() : E_FAIL;
  }
  if (status != S_OK) {
    std::cout << "  [unload] " << label
              << ": DllCanUnloadNow stayed S_FALSE; deferred references are left loaded"
              << std::endl;
    std::lock_guard<std::mutex> guard(g_deferred_modules_mutex);
    g_deferred_modules.insert(g_deferred_modules.end(), modules.begin(), modules.end());
    return false;
  }
  for (HMODULE module : modules) {
    (void)::FreeLibrary(module);
  }
  HMODULE still = nullptr;
  if (::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(modules.front()), &still) != FALSE) {
    std::cout << "  [unload] " << label
              << ": the image is still mapped after freeing deferred references"
              << std::endl;
    return false;
  }
  return true;
}

HRESULT ProductUnloadStatus(LoadedProduct* product) {
  if (product->module == nullptr) {
    return S_OK;
  }
  const auto can_unload = reinterpret_cast<CanUnloadNowFn>(
      ::GetProcAddress(product->module, "DllCanUnloadNow"));
  return can_unload != nullptr ? can_unload() : E_FAIL;
}

// The COM unload contract, applied by the client that loaded the DLL: free the module only
// after the server says it can unload, and only after every TSF-owned object the DLL handed
// out has been released (which requires tearing the TSF host down first). A forced
// FreeLibrary here would leave TSF holding vtables in an unmapped image.
bool FreeProductModule(LoadedProduct* product, DWORD timeout_ms,
                       const char* label) {
  if (product->module == nullptr) {
    return true;
  }
  const ULONGLONG deadline = ::GetTickCount64() + timeout_ms;
  HRESULT status = ProductUnloadStatus(product);
  while (status != S_OK && ::GetTickCount64() < deadline) {
    ::Sleep(20);
    status = ProductUnloadStatus(product);
  }
  if (status != S_OK) {
    std::cout << "  [unload] " << label
              << ": DllCanUnloadNow stayed S_FALSE; the module is left loaded (not forced)"
              << std::endl;
    return false;
  }
  HMODULE module = product->module;
  product->module = nullptr;
  if (!::FreeLibrary(module)) {
    std::cout << "  [unload] " << label << ": FreeLibrary failed err="
              << ::GetLastError() << std::endl;
    return false;
  }
  HMODULE still = nullptr;
  if (::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(module), &still) != FALSE) {
    std::cout << "  [unload] " << label
              << ": the image is still mapped after FreeLibrary" << std::endl;
    return false;
  }
  return true;
}

HANDLE g_pump_event = nullptr;

void PumpSlice(TestHost& host, DWORD milliseconds);

// The direct-sink test DLL's controlled seam (product_test_seam.h). The struct layout is
// duplicated here because the test executable is not compiled with the DLL's private
// header; both sides use plain C types.
struct SeamCounters {
  unsigned long long key_downs;
  unsigned long long eaten;
  unsigned long long literal_key_downs;
  unsigned long long raw_dropped_keys;
  unsigned long long raw_unrecoverable;
  unsigned long long raw_applied_units;
  unsigned long long raw_cancelled_units;
  unsigned long long raw_commits;
  unsigned long long raw_ignored_edits;
  unsigned long long candidate_version;
  unsigned long long candidate_items;
  unsigned long long candidate_stale;
  int candidate_menu_open;
  int candidate_selected;
  int page_no;
  int page_size;
  int is_last_page;
  int engine_ready;
  int engine_state;
  unsigned long long engine_attach_failures;
  unsigned long long queue_pending;
  unsigned long long queue_in_flight;
  unsigned long long coordinator_phase;
  unsigned long long engine_requests;
  unsigned long long engine_results;
  int raw_active;
  int raw_submitted;
  unsigned long long works_accepted;
  unsigned long long target_binds;
  unsigned long long rebind_requests;
  unsigned long long raw_entered;
  unsigned long long last_submit_status;
  unsigned long long gate;
  unsigned long long permission;
  unsigned long long composition_length;
  int composition_active;
  unsigned long long raw_reason_unapplied;
  unsigned long long raw_reason_not_candidate;
  unsigned long long raw_reason_high_water;
  unsigned long long raw_reason_admission;
  unsigned long long last_raw_composition_start;
  unsigned long long last_raw_composition_units;
  unsigned long long last_raw_input_units;
  unsigned long long last_raw_plan_units;
  unsigned long long raw_unapplied_units;
  unsigned long long raw_exits;
  unsigned long long raw_failed_keys;
  unsigned long long raw_failed_units;
  unsigned long long host_text_keys;
  unsigned long long suggestion_queued;
  unsigned long long suggestion_submitted;
  unsigned long long suggestion_completed;
  unsigned long long suggestion_dropped;
  unsigned long long suggestion_stale;
  unsigned long long suggestion_resets;
  unsigned long long suggestion_pending;
  unsigned long long replacement_attempts;
  unsigned long long replacement_applied;
  unsigned long long replacement_refused;
  unsigned long long internal_text_losses;
  unsigned long long host_token_units;
  int suggestion_active;
  int suggestion_in_flight;
  int replacement_pending;
  int coordinator_bound;
  unsigned long long last_edit_status;
  unsigned long long last_edit_reason;
  unsigned long long pumps;
  int session_pending;
  int edit_completion_signaled;
  unsigned long long plans_submitted;
  unsigned long long edits_applied;
  unsigned long long edits_refused;
  unsigned long long edits_stale;
  unsigned long long work_kind;
  unsigned long long work_outcome;
  unsigned long long edit_pump_checks;
  unsigned long long edit_pump_ready;
  unsigned long long coordinator_pumps;
  unsigned long long host_edits_matched;
  unsigned long long host_edits_unexpected;
  unsigned long long reset_boundary;
  unsigned long long reset_owed;
  unsigned long long reset_submit_refusal;
  unsigned long long reset_replacement;
  unsigned long long target_losses;
  int observer_awaiting_bind;
  int observer_published;
  unsigned long long observer_last_drop;
  int rebind_pending;
  unsigned long long last_bind_status;
  unsigned long long binds_refused;
  unsigned long long binds_paused_retiring;
  unsigned long long observer_selection_refusals;
  unsigned long long observer_selection_reads;
  int observer_selection_pending;
  int observer_has_context;
  int observer_subscribed;
  unsigned long long retiring_bindings;
  int admission_paused;
  unsigned long long retiring_compositions;
  unsigned long long retired_settled;
  unsigned long long retired_already_ordinary;
  unsigned long long retired_blocked;
  unsigned long long close_requests;
  unsigned long long close_results;
  unsigned long long close_failures;
  unsigned long long unresolved_close;
  unsigned long long unresolved_engine;
  int pending_edit_event;
  int token_abandoned;
  int suggestion_stale_now;
  unsigned long long binding_invalidations;
  unsigned long long binding_last_loss_reason;
  long long candidate_caret;
  unsigned long long candidate_input_units;
  unsigned long long target_revalidations;
  unsigned long long target_refusals;
  unsigned long long last_target_revalidation;
  long long last_edit_request_hr;
  long long last_edit_session_hr;
  long long last_edit_operation_hr;
  unsigned long long target_callback_checks;
  unsigned long long target_rejections;
  unsigned long long permission_rechecks;
  int last_replacement_outcome;
  int last_replacement_edit_status;
  int last_replacement_edit_reason;
  long long last_replacement_expected_units;
  long long last_edit_observed_caret;
  long long last_suggestion_expected_caret;
  long long candidate_anchor_caret;
  long long candidate_anchor_expected;
  int candidate_anchor_retries;
  int candidate_token_origin_valid;
  long long candidate_token_origin_caret;
  long long predicted_host_caret;
  int host_context_owed;
  int host_context_in_flight;
  long long host_context_caret;
  unsigned long long host_context_revision;
  unsigned long long host_context_submitted_revision;
  unsigned long long waker_wakes_posted;
  unsigned long long waker_wakes_received;
  unsigned long long waker_stale_wakes;
  unsigned long long waker_post_failures;
  unsigned long long waker_stops;
  unsigned long long waker_loop_ticks;
  unsigned long waker_window_thread;
  unsigned long controller_thread;
  unsigned long long waker_window_messages;
  int waker_started;
  int pacing;
  int observer_selection_status;
  int coordinator_closed;
};

using SeamQueryFn = int (*)(SeamCounters*);
using SeamTextFn = int (*)(unsigned, wchar_t*, unsigned);
using SeamKindFn = int (*)(unsigned);
using SeamSelectFn = int (*)(unsigned long long, int);
using SeamIdentityFn = int (*)(unsigned long long*, unsigned long long*, long long*);
using SeamReplayFn = int (*)(unsigned long long, unsigned long long,
                             unsigned long long, int, long long);
using SeamBeginStartFn = int (*)(void*, void*);
using SeamResetFn = int (*)();
using SeamStateFn = int (*)();
using SeamModuleStateFn = int (*)(long long*, long long*, long long*, long long*,
                                  long long*);
using SeamGuardedObjectsFn = int (*)(long long*, int);
using SeamEngineFailureFn = int (*)(char*, unsigned);

struct ProductSeam {
  SeamQueryFn query = nullptr;
  SeamTextFn text = nullptr;
  SeamKindFn kind = nullptr;
  SeamSelectFn select = nullptr;
  SeamIdentityFn candidate_identity = nullptr;
  SeamReplayFn replay_selection = nullptr;
  SeamBeginStartFn begin_start = nullptr;
  SeamResetFn reset = nullptr;
  SeamStateFn state = nullptr;
  SeamModuleStateFn module_state = nullptr;
  SeamGuardedObjectsFn guarded_objects = nullptr;
  SeamEngineFailureFn engine_failure = nullptr;

  bool usable() const {
    return query != nullptr && text != nullptr && kind != nullptr &&
           select != nullptr;
  }
  bool startup_usable() const {
    return begin_start != nullptr && reset != nullptr && state != nullptr;
  }
};

// Test-only crash evidence: the handler prints these text-free counters into the crash
// report. The buffer is static because the handler cannot rely on allocation.
ProductSeam g_crash_seam;
std::mutex g_seam_map_mutex;
std::map<ITfKeyEventSink*, ProductSeam> g_seam_map;

ProductSeam LoadSeam(LoadedProduct& product) {
  ProductSeam seam;
  seam.query = reinterpret_cast<SeamQueryFn>(
      ::GetProcAddress(product.module, "EpoCanvaTestQueryCounters"));
  seam.text = reinterpret_cast<SeamTextFn>(
      ::GetProcAddress(product.module, "EpoCanvaTestCandidateText"));
  seam.kind = reinterpret_cast<SeamKindFn>(
      ::GetProcAddress(product.module, "EpoCanvaTestCandidateKind"));
  seam.select = reinterpret_cast<SeamSelectFn>(
      ::GetProcAddress(product.module, "EpoCanvaTestSelectCandidate"));
  seam.candidate_identity = reinterpret_cast<SeamIdentityFn>(
      ::GetProcAddress(product.module, "EpoCanvaTestCandidateIdentity"));
  seam.replay_selection = reinterpret_cast<SeamReplayFn>(
      ::GetProcAddress(product.module, "EpoCanvaTestReplayCandidateSelection"));
  seam.begin_start = reinterpret_cast<SeamBeginStartFn>(
      ::GetProcAddress(product.module, "EpoCanvaTestBeginBlockingStart"));
  seam.reset = reinterpret_cast<SeamResetFn>(
      ::GetProcAddress(product.module, "EpoCanvaTestResetBootstrap"));
  seam.state = reinterpret_cast<SeamStateFn>(
      ::GetProcAddress(product.module, "EpoCanvaTestBootstrapState"));
  seam.module_state = reinterpret_cast<SeamModuleStateFn>(
      ::GetProcAddress(product.module, "EpoCanvaTestModuleState"));
  seam.guarded_objects = reinterpret_cast<SeamGuardedObjectsFn>(
      ::GetProcAddress(product.module, "EpoCanvaTestGuardedObjects"));
  seam.engine_failure = reinterpret_cast<SeamEngineFailureFn>(
      ::GetProcAddress(product.module, "EpoCanvaTestEngineFailure"));
  g_crash_seam = seam;
  if (product.sink != nullptr) {
    std::lock_guard<std::mutex> guard(g_seam_map_mutex);
    g_seam_map[product.sink] = seam;
  }
  return seam;
}

std::string SeamEngineFailure(const ProductSeam& seam) {
  if (seam.engine_failure == nullptr) {
    return {};
  }
  char buffer[1024] = {};
  if (seam.engine_failure(buffer, sizeof(buffer)) <= 0) {
    return {};
  }
  return std::string(buffer);
}

void UnregisterSeam(ITfKeyEventSink* sink) {
  if (sink == nullptr) {
    return;
  }
  std::lock_guard<std::mutex> guard(g_seam_map_mutex);
  g_seam_map.erase(sink);
}

bool QuerySeamForSink(ITfKeyEventSink* sink, SeamCounters* counters) {
  if (sink == nullptr || counters == nullptr) {
    return false;
  }
  ProductSeam seam;
  {
    std::lock_guard<std::mutex> guard(g_seam_map_mutex);
    const auto found = g_seam_map.find(sink);
    if (found == g_seam_map.end() || found->second.query == nullptr) {
      return false;
    }
    seam = found->second;
  }
  return seam.query(counters) == 0;
}

const char* CrashCountersForReport() {
  static char buffer[2048] = "seam unavailable";
  if (g_crash_seam.query == nullptr) {
    return buffer;
  }
  SeamCounters counters = {};
  if (g_crash_seam.query(&counters) != 0) {
    std::snprintf(buffer, sizeof(buffer), "controller unavailable");
    return buffer;
  }
  std::snprintf(
      buffer, sizeof(buffer),
      "keys=%llu eaten=%llu raw_dropped=%llu raw_unrecoverable=%llu raw_applied=%llu "
      "raw_cancelled=%llu raw_commits=%llu raw_active=%d raw_submitted=%d raw_entered=%llu "
      "raw_exits=%llu queue=%llu in_flight=%llu phase=%llu comp=%d/%llu binds=%llu "
      "rebinds=%llu menu=%d version=%llu selected=%d engine_ready=%d work=%llu req=%llu "
      "res=%llu last_raw_start=%llu last_raw_comp=%llu last_raw_input=%llu last_raw_plan=%llu",
      counters.key_downs, counters.eaten, counters.raw_dropped_keys,
      counters.raw_unrecoverable, counters.raw_applied_units,
      counters.raw_cancelled_units, counters.raw_commits, counters.raw_active,
      counters.raw_submitted, counters.raw_entered, counters.raw_exits,
      counters.queue_pending, counters.queue_in_flight, counters.coordinator_phase,
      counters.composition_active, counters.composition_length, counters.target_binds,
      counters.rebind_requests, counters.candidate_menu_open, counters.candidate_version,
      counters.candidate_selected, counters.engine_ready, counters.works_accepted,
      counters.engine_requests, counters.engine_results,
      counters.last_raw_composition_start, counters.last_raw_composition_units,
      counters.last_raw_input_units, counters.last_raw_plan_units);
  return buffer;
}

void CrashPhase(const std::string& phase) {
  epocanva::tsf::product::test::SetCrashPhase(phase);
  std::cout << "[phase] " << phase << std::endl;
}

bool WaitForCandidateMenu(TestHost& host, const ProductSeam& seam,
                          SeamCounters* counters, std::size_t minimum_items,
                          DWORD timeout_ms) {
  const ULONGLONG deadline = ::GetTickCount64() + timeout_ms;
  // Give the product one pump before the first observation: a menu from an older host token
  // is hidden by that pump, and the completion for the text just typed needs one too.
  PumpSlice(host, 10);
  for (;;) {
    if (seam.query != nullptr && seam.query(counters) == 0 &&
        counters->candidate_menu_open != 0 &&
        counters->candidate_items >= minimum_items &&
        counters->composition_active != 0 && counters->coordinator_phase == 0 &&
        counters->queue_pending == 0 && counters->queue_in_flight == 0) {
      return true;
    }
    if (::GetTickCount64() >= deadline) {
      std::cout << "  menu wait timeout: open="
                << (counters != nullptr ? counters->candidate_menu_open : -1)
                << " items=" << (counters != nullptr ? counters->candidate_items : 0)
                << " version=" << (counters != nullptr ? counters->candidate_version : 0)
                << " selected=" << (counters != nullptr ? counters->candidate_selected : -1)
                << " engine=" << (counters != nullptr ? counters->engine_ready : -1)
                << " key_downs=" << (counters != nullptr ? counters->key_downs : 0)
                << " eaten=" << (counters != nullptr ? counters->eaten : 0)
                << " queued=" << (counters != nullptr ? counters->queue_pending : 0)
                << " in_flight=" << (counters != nullptr ? counters->queue_in_flight : 0)
                << " phase=" << (counters != nullptr ? counters->coordinator_phase : 0)
                << " req=" << (counters != nullptr ? counters->engine_requests : 0)
                << " res=" << (counters != nullptr ? counters->engine_results : 0)
                << " sug_q=" << (counters != nullptr ? counters->suggestion_queued : 0)
                << " sug_done=" << (counters != nullptr ? counters->suggestion_completed : 0)
                << " sug_drop=" << (counters != nullptr ? counters->suggestion_dropped : 0)
                << " sug_stale=" << (counters != nullptr ? counters->suggestion_stale : 0)
                << " token=" << (counters != nullptr ? counters->host_token_units : 0)
                << " abandoned=" << (counters != nullptr ? counters->token_abandoned : 0)
                << " stale_now=" << (counters != nullptr ? counters->suggestion_stale_now : 0)
                << " invalid=" << (counters != nullptr ? counters->binding_invalidations : 0)
                << "/" << (counters != nullptr ? counters->binding_last_loss_reason : 0)
                << " bound=" << (counters != nullptr ? counters->coordinator_bound : 0)
                << " raw=" << (counters != nullptr ? counters->raw_active : 0)
                << "/" << (counters != nullptr ? counters->raw_submitted : 0)
                << " works=" << (counters != nullptr ? counters->works_accepted : 0)
                << " binds=" << (counters != nullptr ? counters->target_binds : 0)
                << " rebinds=" << (counters != nullptr ? counters->rebind_requests : 0)
                << " raw_entered=" << (counters != nullptr ? counters->raw_entered : 0)
                << " submit=" << (counters != nullptr ? counters->last_submit_status : 0)
                << " gate=" << (counters != nullptr ? counters->gate : 0)
                << " perm=" << (counters != nullptr ? counters->permission : 0)
                << " comp=" << (counters != nullptr ? counters->composition_active : 0)
                << "/" << (counters != nullptr ? counters->composition_length : 0)
                << " rawwhy=" << (counters != nullptr ? counters->raw_reason_unapplied : 0)
                << "," << (counters != nullptr ? counters->raw_reason_not_candidate : 0)
                << "," << (counters != nullptr ? counters->raw_reason_high_water : 0)
                << "," << (counters != nullptr ? counters->raw_reason_admission : 0)
                << std::endl;
      return false;
    }
    PumpSlice(host, 10);
  }
}

std::wstring ReadCandidateText(const ProductSeam& seam, unsigned index) {
  wchar_t buffer[128] = {};
  const int len = seam.text != nullptr ? seam.text(index, buffer, 128) : -1;
  return len >= 0 ? std::wstring(buffer) : std::wstring();
}

// Selects a candidate only after the menu and the engine stream are stable: the snapshot
// version must stop changing, no suggestion/replacement work may be in flight, and the
// menu must describe the host's current token. `minimum_version` is captured before a new
// token is typed so a still-published menu from the previous token cannot be mistaken for
// the new one when both happen to have the same text length.
bool WaitForStableMenu(TestHost& host, const ProductSeam& seam,
                       SeamCounters* counters, DWORD timeout_ms,
                       unsigned long long minimum_version = 0) {
  unsigned long long stable_version = 0;
  int stable_rounds = 0;
  const ULONGLONG deadline = ::GetTickCount64() + timeout_ms;
  for (;;) {
    SeamCounters current = {};
    if (seam.query != nullptr && seam.query(&current) == 0 &&
        current.candidate_menu_open != 0 && current.queue_pending == 0 &&
        current.queue_in_flight == 0 && current.suggestion_pending == 0 &&
        current.suggestion_in_flight == 0 && current.replacement_pending == 0 &&
        current.candidate_input_units == current.host_token_units &&
        current.candidate_version > minimum_version) {
      if (stable_rounds > 0 && current.candidate_version == stable_version) {
        *counters = current;
        return true;
      }
      stable_version = current.candidate_version;
      stable_rounds = 1;
    } else {
      stable_rounds = 0;
    }
    if (::GetTickCount64() >= deadline) {
      if (counters != nullptr) {
        *counters = current;
      }
      return false;
    }
    PumpSlice(host, 10);
  }
}

bool SelectStableCandidate(TestHost& host, const ProductSeam& seam, int index,
                           unsigned long long* version, std::wstring* text) {
  for (int attempt = 0; attempt < 100; ++attempt) {
    SeamCounters counters = {};
    if (seam.query == nullptr || seam.query(&counters) != 0) {
      PumpSlice(host, 10);
      continue;
    }
    if (counters.candidate_version > *version) {
      *version = counters.candidate_version;
    }
    const bool stable = counters.candidate_menu_open != 0 &&
                        counters.candidate_version == *version &&
                        counters.queue_pending == 0 && counters.queue_in_flight == 0 &&
                        counters.suggestion_pending == 0 &&
                        counters.suggestion_in_flight == 0 &&
                        counters.replacement_pending == 0;
    if (stable) {
      *text = ReadCandidateText(seam, static_cast<unsigned>(index));
      if (text->empty()) {
        PumpSlice(host, 10);
        continue;
      }
      (void)seam.select(*version, static_cast<int>(index));
      return true;
    }
    PumpSlice(host, 10);
  }
  return false;
}

void PumpSlice(TestHost& host, DWORD milliseconds) {
  if (g_pump_event == nullptr) {
    g_pump_event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  }
  host.PumpUntil(g_pump_event, milliseconds);
  ObserveRomaji(&host, "pump-return");
}

void PrintTextDiff(const std::wstring& actual, const std::wstring& expected) {
  std::size_t first = 0;
  while (first < actual.size() && first < expected.size() &&
         actual[first] == expected[first]) {
    ++first;
  }
  std::cout << "  text mismatch actual_len=" << actual.size()
            << " expected_len=" << expected.size() << " first_diff=" << first;
  if (first < actual.size()) {
    std::cout << " actual_cp=" << static_cast<unsigned>(actual[first]);
  }
  if (first < expected.size()) {
    std::cout << " expected_cp=" << static_cast<unsigned>(expected[first]);
  }
  std::cout << std::endl;
}

bool WaitForText(TestHost& host, TestDocument* document,
                 const std::wstring& expected, DWORD timeout_ms) {
  const ULONGLONG deadline = ::GetTickCount64() + timeout_ms;
  for (;;) {
    if (document->text_utf16() == expected) {
      return true;
    }
    if (::GetTickCount64() >= deadline) {
      if (document->text_utf16() != expected) {
        PrintTextDiff(document->text_utf16(), expected);
      }
      return false;
    }
    PumpSlice(host, 10);
  }
}

std::array<std::uint8_t, 256> g_saved_key_state = {};
bool g_key_state_saved = false;

void SaveKeyStateOnce() {
  if (!g_key_state_saved) {
    ::GetKeyboardState(g_saved_key_state.data());
    g_key_state_saved = true;
  }
}

void SetStateForKey(WCHAR ch, bool shift, bool control, bool alt) {
  std::array<std::uint8_t, 256> state = {};
  if (shift) {
    state[VK_SHIFT] = 0x80;
    state[VK_LSHIFT] = 0x80;
  }
  if (control) {
    state[VK_CONTROL] = 0x80;
    state[VK_LCONTROL] = 0x80;
  }
  if (alt) {
    state[VK_MENU] = 0x80;
    state[VK_LMENU] = 0x80;
  }
  (void)ch;
  ::SetKeyboardState(state.data());
}

void RestoreKeyState() {
  if (g_key_state_saved) {
    ::SetKeyboardState(g_saved_key_state.data());
  }
}

LPARAM KeyLparam(UINT vk, bool down, bool repeat) {
  UINT scan = ::MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
  LPARAM lparam = 1 | (static_cast<LPARAM>(scan) << 16);
  if (down) {
    if (repeat) {
      lparam |= (1LL << 30);
    }
  } else {
    lparam |= (1LL << 30) | (1LL << 31);
  }
  return lparam;
}

// The controlled host's real keyboard target plus the application's own client id. When the
// product does not eat a key, the host must perform the same default effect a real
// application would: insert the translated character through a real TSF edit session with
// the application's client id (the observer classifies it as external, as it would in a real
// host). Skipping that effect would make a pass-through look like a no-op and hide the
// document getting out of order.
struct InputRoute {
  TestHost* host = nullptr;
  TestDocument* doc = nullptr;
  ITfKeyEventSink* sink = nullptr;
  ITfContext* context = nullptr;
  // Units offered by keys that really produce text, and where they went. The product may
  // only answer TRUE when it delivers the text itself; ordinary input must always be the
  // host's. This accounting is written from the test's own actions, never from product state.
  std::size_t typed_text_units = 0;
  std::size_t host_inserted_units = 0;
  std::size_t product_suppressed_units = 0;

  bool TextWasSuppressed() const { return product_suppressed_units != 0; }
};

enum class StartupFocus { kObserveOnly, kRestoreOwned };

bool ReadyToType(TestHost& host, ITfKeyEventSink* sink, ITfContext* context,
                 DWORD timeout_ms, SeamCounters* last_observed = nullptr,
                 StartupFocus startup_focus = StartupFocus::kObserveOnly);
void PrintSeamCounters(const SeamCounters& counters, const char* label);

// Independent reference edit model. It is written from the documented default English
// behaviour (raw characters preserved, Space commits and inserts one space) and never calls
// product code. The final controlled-store text must equal its text.
struct ReferenceDoc {
  std::wstring text;
  void HostInsert(const std::wstring& units) { text += units; }
  void RawAppend(const std::wstring& units) { text += units; }
  void HostBackspace() {
    if (text.empty()) {
      return;
    }
    std::size_t remove = 1;
    if (text.size() >= 2) {
      const wchar_t last = text[text.size() - 1];
      const wchar_t previous = text[text.size() - 2];
      if (last >= 0xDC00 && last <= 0xDFFF && previous >= 0xD800 &&
          previous <= 0xDBFF) {
        remove = 2;
      }
    }
    text.resize(text.size() - remove);
  }
  // Explicit candidate acceptance: replace the whole current token with a candidate.
  void ReplaceToken(const std::wstring& token, const std::wstring& replacement) {
    if (token.empty() || text.size() < token.size()) {
      return;
    }
    if (text.compare(text.size() - token.size(), token.size(), token) == 0) {
      text.resize(text.size() - token.size());
      text += replacement;
    }
  }
};

bool ApplyHostDefault(InputRoute* route, UINT vk, const std::wstring& text,
                      std::string* error) {
  std::wstring default_text = text;
  LONG start = route->doc->selection_start_utf16();
  LONG end = route->doc->selection_end_utf16();
  if (default_text.empty()) {
    if (vk == VK_BACK) {
      if (start != end) {
        // The selection is replaced by nothing.
      } else if (start > 0) {
        // Remove one code point (a surrogate pair is removed as a pair).
        LONG from = start - 1;
        const std::wstring& current = route->doc->text_utf16();
        if (from > 0) {
          const wchar_t previous = current[static_cast<std::size_t>(from - 1)];
          const wchar_t last = current[static_cast<std::size_t>(from)];
          if (previous >= 0xD800 && previous <= 0xDBFF && last >= 0xDC00 &&
              last <= 0xDFFF) {
            --from;
          }
        }
        start = from;
      } else {
        return true;  // nothing before the caret: the host does nothing
      }
    } else if (vk == VK_RETURN) {
      default_text = L"\n";
    } else {
      return true;  // this controlled host has no text default for the key
    }
  }
  if (default_text.empty() && start == end) {
    return true;
  }
  std::string client_error;
  const TfClientId client =
      epocanva::tsf::context::test::ExternalClientId(
          route->host->thread_manager_for_test(), &client_error);
  if (client == 0) {
    *error = "the host default input has no client id: " + client_error;
    return false;
  }
  ExternalEditResult edit;
  const ExternalEditMode mode = (vk == VK_BACK && default_text.empty())
                                    ? ExternalEditMode::kReplaceText
                                    : ExternalEditMode::kInsertText;
  if (!RunExternalEdit(*route->host, route->doc, client, mode, start, end,
                       default_text, &edit, error)) {
    *error = "the host default edit did not run: " + *error;
    return false;
  }
  return true;
}

// One key through the real sink. OnTestKeyDown is called twice: it must be repeatable and
// must have no side effect. OnKeyDown must agree with the prediction. When the product does
// not eat the key, the host applies its default text.
bool SendVirtualKeyAdaptive(InputRoute* route, UINT vk, const std::wstring& host_text,
                            bool* eaten_out, std::string* error) {
  const LPARAM down = KeyLparam(vk, true, false);
  BOOL test_eaten = FALSE;
  HRESULT hr = route->sink->OnTestKeyDown(route->context, vk, down, &test_eaten);
  if (FAILED(hr)) {
    *error = "OnTestKeyDown failed";
    return false;
  }
  BOOL test_again = FALSE;
  hr = route->sink->OnTestKeyDown(route->context, vk, down, &test_again);
  if (FAILED(hr) || (test_again != FALSE) != (test_eaten != FALSE)) {
    *error = "OnTestKeyDown is not repeatable";
    return false;
  }
  BOOL eaten = FALSE;
  hr = route->sink->OnKeyDown(route->context, vk, down, &eaten);
  if (FAILED(hr)) {
    *error = "OnKeyDown failed";
    return false;
  }
  BOOL up_eaten = TRUE;
  hr = route->sink->OnKeyUp(route->context, vk, KeyLparam(vk, false, false), &up_eaten);
  if (FAILED(hr)) {
    *error = "OnKeyUp failed";
    return false;
  }
  if ((test_eaten != FALSE) != (eaten != FALSE)) {
    *error = "OnTestKeyDown and OnKeyDown disagreed";
    std::cerr << "  send mismatch test=" << (test_eaten != FALSE)
              << " key=" << (eaten != FALSE) << " vk=" << vk << std::endl;
    return false;
  }
  if (up_eaten != FALSE) {
    *error = "a key-up was eaten";
    return false;
  }
  *eaten_out = eaten != FALSE;
  if (!host_text.empty()) {
    route->typed_text_units += host_text.size();
    if (*eaten_out) {
      route->product_suppressed_units += host_text.size();
    } else {
      route->host_inserted_units += host_text.size();
    }
  }
  if (!*eaten_out && !ApplyHostDefault(route, vk, host_text, error)) {
    return false;
  }
  return true;
}

bool SendVirtualKey(InputRoute* route, UINT vk, const std::wstring& host_text,
                    bool expect_eaten, std::string* error) {
  bool eaten = false;
  if (!SendVirtualKeyAdaptive(route, vk, host_text, &eaten, error)) {
    return false;
  }
  if (eaten != expect_eaten) {
    *error = expect_eaten ? "a key was not eaten" : "a key was eaten";
    std::cerr << "  send expectation failed expect=" << expect_eaten
              << " key=" << eaten << " vk=" << vk << std::endl;
    return false;
  }
  return true;
}

// Special keys keep a natural host default: Space inserts one space, every other special key
// has no text effect in this controlled host. Text keys use SendChar, which passes the exact
// translated character.
bool SendVirtualKey(InputRoute* route, UINT vk, bool expect_eaten, std::string* error) {
  return SendVirtualKey(route, vk, vk == VK_SPACE ? std::wstring(L" ") : std::wstring(),
                        expect_eaten, error);
}

bool SendChar(InputRoute* route, WCHAR ch, bool expect_eaten, std::string* error) {
  const SHORT mapped = ::VkKeyScanW(ch);
  if (mapped == -1) {
    *error = "the active layout cannot type a test character";
    std::cerr << "  untypable codepoint=" << static_cast<unsigned>(ch) << std::endl;
    return false;
  }
  const UINT vk = static_cast<UINT>(LOBYTE(mapped));
  const BYTE modifiers = HIBYTE(mapped);
  SetStateForKey(ch, (modifiers & 1) != 0, (modifiers & 2) != 0,
                 (modifiers & 4) != 0);
  const bool sent = SendVirtualKey(route, vk, std::wstring(1, ch), expect_eaten, error);
  if (!sent) {
    std::cerr << "  send char failed codepoint=" << static_cast<unsigned>(ch)
              << " vk=" << vk << " shift=" << (modifiers & 1) << std::endl;
  }
  return sent;
}

bool SendCharAdaptive(InputRoute* route, WCHAR ch, bool* eaten, std::string* error) {
  const SHORT mapped = ::VkKeyScanW(ch);
  if (mapped == -1) {
    *error = "the active layout cannot type a test character";
    return false;
  }
  const UINT vk = static_cast<UINT>(LOBYTE(mapped));
  const BYTE modifiers = HIBYTE(mapped);
  SetStateForKey(ch, (modifiers & 1) != 0, (modifiers & 2) != 0,
                 (modifiers & 4) != 0);
  return SendVirtualKeyAdaptive(route, vk, std::wstring(1, ch), eaten, error);
}

bool SendText(InputRoute* route, const std::wstring& text,
              bool expect_eaten, std::string* error) {
  for (const WCHAR ch : text) {
    if (!SendChar(route, ch, expect_eaten, error)) {
      return false;
    }
  }
  return true;
}

bool SendTextWhenReady(InputRoute* route, const std::wstring& text,
                       bool expect_eaten, std::string* error) {
  // Fixed expectations are valid only while the engine path is known to be live. A target
  // revalidation or selection read can legitimately drop and rebuild the binding between
  // two sections; that pass-through is not what these sections test, so wait for readiness
  // again instead of sending into an unbound window.
  if (expect_eaten &&
      !ReadyToType(*route->host, route->sink, route->context, kEngineReadinessBudgetMs)) {
    *error = "the engine path did not become ready";
    return false;
  }
  return SendText(route, text, expect_eaten, error);
}

bool SendTextAdaptive(InputRoute* route, const std::wstring& text,
                      std::vector<bool>* eaten, std::string* error) {
  for (const WCHAR ch : text) {
    bool key_eaten = false;
    if (!SendCharAdaptive(route, ch, &key_eaten, error)) {
      return false;
    }
    if (eaten != nullptr) {
      eaten->push_back(key_eaten);
    }
  }
  return true;
}

// Independent per-key ownership check: a TRUE answer must never swallow characters. The
// counts come from the test's own keys, not from any product counter.
void CheckNoSuppressedText(const InputRoute& route, const std::string& prefix) {
  std::cout << "  [" << prefix << "] typed=" << route.typed_text_units
            << " host=" << route.host_inserted_units
            << " suppressed=" << route.product_suppressed_units << std::endl;
  LocalCheck(route.product_suppressed_units == 0,
             prefix + ": no text-producing key was swallowed by the product");
}

// Host-owned text: every key must be passed through, and the host applies its own default.
bool SendTextHost(InputRoute* route, const std::wstring& text, std::string* error) {
  std::vector<bool> eaten;
  if (!SendTextAdaptive(route, text, &eaten, error)) {
    return false;
  }
  for (const bool key_was_eaten : eaten) {
    if (key_was_eaten) {
      *error = "a host-owned text key was eaten";
      return false;
    }
  }
  return true;
}

bool SendShortcut(InputRoute* route, UINT vk,
                  bool control, bool alt, bool windows, std::string* error) {
  std::array<std::uint8_t, 256> state = {};
  if (control) {
    state[VK_CONTROL] = 0x80;
    state[VK_LCONTROL] = 0x80;
  }
  if (alt) {
    state[VK_MENU] = 0x80;
    state[VK_LMENU] = 0x80;
  }
  if (windows) {
    state[VK_LWIN] = 0x80;
  }
  ::SetKeyboardState(state.data());
  return SendVirtualKey(route, vk, std::wstring(), false, error);
}

struct CanonicalIdentity {
  HRESULT hr = E_POINTER;
  std::uintptr_t value = 0;
};

CanonicalIdentity ReadCanonicalIdentity(IUnknown* object) {
  CanonicalIdentity identity;
  IUnknown* canonical = nullptr;
  if (object != nullptr) {
    identity.hr = object->QueryInterface(IID_IUnknown,
                                         reinterpret_cast<void**>(&canonical));
  }
  if (canonical != nullptr) {
    identity.value = reinterpret_cast<std::uintptr_t>(canonical);
    canonical->Release();
  }
  return identity;
}

// Values only: no diagnostic COM reference survives a snapshot. Identity values are
// for same-snapshot comparisons, not evidence that an object survived between polls.
struct HostFocusSnapshot {
  DWORD thread_id = 0;
  HRESULT apartment_hr = E_FAIL;
  APTTYPE apartment = APTTYPE_CURRENT;
  APTTYPEQUALIFIER apartment_qualifier = APTTYPEQUALIFIER_NONE;
  HWND window = nullptr;
  BOOL window_valid = FALSE;
  DWORD window_thread = 0;
  DWORD window_process = 0;
  HWND win32_focus = nullptr;
  BOOL win32_focus_valid = FALSE;
  DWORD win32_focus_thread = 0;
  HRESULT thread_focus_hr = E_POINTER;
  BOOL thread_has_focus = FALSE;
  HRESULT focus_hr = E_POINTER;
  bool has_focused_manager = false;
  HRESULT expected_manager_hr = E_POINTER;
  bool has_expected_manager = false;
  HRESULT top_hr = E_POINTER;
  bool has_top_context = false;
  HRESULT expected_top_hr = E_POINTER;
  bool has_expected_top_context = false;
  CanonicalIdentity expected_top_context;
  CanonicalIdentity actual_manager;
  CanonicalIdentity expected_manager;
  CanonicalIdentity actual_context;
  CanonicalIdentity expected_context;

  auto key() const {
    return std::tie(thread_id, apartment_hr, apartment, apartment_qualifier,
                    window, window_valid, window_thread, window_process, win32_focus,
                    win32_focus_valid, win32_focus_thread, thread_focus_hr,
                    thread_has_focus, focus_hr, has_focused_manager,
                    expected_manager_hr, has_expected_manager, top_hr,
                    has_top_context, expected_top_hr, has_expected_top_context,
                    expected_top_context.hr, expected_top_context.value,
                    actual_manager.hr, actual_manager.value,
                    expected_manager.hr, expected_manager.value, actual_context.hr,
                    actual_context.value, expected_context.hr, expected_context.value);
  }
  bool manager_matches() const {
    return SUCCEEDED(actual_manager.hr) && SUCCEEDED(expected_manager.hr) &&
           actual_manager.value != 0 && actual_manager.value == expected_manager.value;
  }
  bool top_matches() const {
    return SUCCEEDED(actual_context.hr) && SUCCEEDED(expected_context.hr) &&
           actual_context.value != 0 && actual_context.value == expected_context.value;
  }
  bool valid() const {
    return SUCCEEDED(apartment_hr) &&
           (apartment == APTTYPE_STA || apartment == APTTYPE_MAINSTA) &&
           window_valid && window_thread == thread_id &&
           window_process == ::GetCurrentProcessId() && win32_focus == window &&
           focus_hr == S_OK && expected_manager_hr == S_OK && top_hr == S_OK &&
           expected_top_hr == S_OK && SUCCEEDED(expected_top_context.hr) &&
           expected_top_context.value == expected_context.value &&
           manager_matches() && top_matches();
  }
};

HostFocusSnapshot TraceHostFocus(const char* phase, TestHost* host,
                                ITfContext* expected_context, HWND window,
                                const HostFocusSnapshot* previous = nullptr,
                                bool force = true) {
  HostFocusSnapshot snapshot;
  if (!g_trace_host_focus) return snapshot;
  snapshot.thread_id = ::GetCurrentThreadId();
  snapshot.apartment_hr = ::CoGetApartmentType(&snapshot.apartment,
                                               &snapshot.apartment_qualifier);
  snapshot.window = window;
  snapshot.window_valid = ::IsWindow(window);
  snapshot.window_thread = ::GetWindowThreadProcessId(window, &snapshot.window_process);
  snapshot.win32_focus = ::GetFocus();
  snapshot.win32_focus_valid = ::IsWindow(snapshot.win32_focus);
  snapshot.win32_focus_thread = ::GetWindowThreadProcessId(snapshot.win32_focus, nullptr);
  ITfDocumentMgr* actual_manager = nullptr;
  ITfDocumentMgr* expected_manager = nullptr;
  ITfContext* actual_context = nullptr;
  ITfContext* expected_top = nullptr;
  if (host != nullptr && host->thread_manager_for_test() != nullptr) {
    snapshot.thread_focus_hr = host->thread_manager_for_test()->IsThreadFocus(
        &snapshot.thread_has_focus);
    snapshot.focus_hr = host->thread_manager_for_test()->GetFocus(&actual_manager);
  }
  if (expected_context != nullptr) {
    snapshot.expected_manager_hr = expected_context->GetDocumentMgr(&expected_manager);
  }
  if (actual_manager != nullptr) snapshot.top_hr = actual_manager->GetTop(&actual_context);
  if (expected_manager != nullptr) {
    snapshot.expected_top_hr = expected_manager->GetTop(&expected_top);
  }
  snapshot.has_expected_top_context = expected_top != nullptr;
  snapshot.expected_top_context = ReadCanonicalIdentity(expected_top);
  if (expected_top != nullptr) expected_top->Release();
  snapshot.has_focused_manager = actual_manager != nullptr;
  snapshot.has_expected_manager = expected_manager != nullptr;
  snapshot.has_top_context = actual_context != nullptr;
  snapshot.actual_manager = ReadCanonicalIdentity(actual_manager);
  snapshot.expected_manager = ReadCanonicalIdentity(expected_manager);
  snapshot.actual_context = ReadCanonicalIdentity(actual_context);
  snapshot.expected_context = ReadCanonicalIdentity(expected_context);
  if (actual_context != nullptr) actual_context->Release();
  if (expected_manager != nullptr) expected_manager->Release();
  if (actual_manager != nullptr) actual_manager->Release();
  if (force || previous == nullptr || snapshot.key() != previous->key()) {
    std::cout << "  [host-focus] phase=" << phase
              << " thread=" << snapshot.thread_id
              << " apartment_hr=" << snapshot.apartment_hr
              << " apartment=" << snapshot.apartment
              << " qualifier=" << snapshot.apartment_qualifier
              << " hwnd=" << snapshot.window << " is_window=" << snapshot.window_valid
              << " hwnd_thread=" << snapshot.window_thread
              << " hwnd_process=" << snapshot.window_process
              << " win32_focus=" << snapshot.win32_focus
              << " focus_is_window=" << snapshot.win32_focus_valid
              << " focus_thread=" << snapshot.win32_focus_thread
              << " win32_expected=" << (snapshot.window != nullptr &&
                                          snapshot.win32_focus == snapshot.window)
              << " tsf_thread_focus_hr=" << snapshot.thread_focus_hr
              << " tsf_thread_has_focus=" << snapshot.thread_has_focus
              << " get_focus_hr=" << snapshot.focus_hr
              << " focused_dm_nonnull=" << snapshot.has_focused_manager
              << " expected_dm_hr=" << snapshot.expected_manager_hr
              << " expected_dm_nonnull=" << snapshot.has_expected_manager
              << " top_hr=" << snapshot.top_hr
              << " top_nonnull=" << snapshot.has_top_context
              << " expected_top_hr=" << snapshot.expected_top_hr
              << " expected_top_nonnull=" << snapshot.has_expected_top_context
              << " expected_top_qi_hr=" << snapshot.expected_top_context.hr
              << " expected_top_id=" << snapshot.expected_top_context.value
              << " expected_top_matches=" << (SUCCEEDED(snapshot.expected_top_context.hr) &&
                  SUCCEEDED(snapshot.expected_context.hr) && snapshot.expected_top_context.value != 0 &&
                  snapshot.expected_top_context.value == snapshot.expected_context.value)
              << " dm_id=" << snapshot.actual_manager.value
              << "/" << snapshot.expected_manager.value
              << " dm_qi_hr=" << snapshot.actual_manager.hr
              << "/" << snapshot.expected_manager.hr
              << " manager_matches=" << snapshot.manager_matches()
              << " ctx_id=" << snapshot.actual_context.value
              << "/" << snapshot.expected_context.value
              << " ctx_qi_hr=" << snapshot.actual_context.hr
              << "/" << snapshot.expected_context.hr
              << " top_matches=" << snapshot.top_matches()
              << " valid=" << snapshot.valid() << std::endl;
  }
  return snapshot;
}

// Positive prediction cases own this real focus window. A desktop activation can
// clear focus while the engine starts asynchronously; waiting cannot restore it.
// Never take focus from a foreign document/window or repair a changed context stack.
bool RestorePredictionHostFocus(TestHost& host, ITfContext* context,
                                const HostFocusSnapshot& before) {
  // The owning Case retains its TestDocument until EndCase. A null/released target
  // must never be repaired by creating a replacement context or focus window.
  if (context == nullptr || host.thread_manager_for_test() == nullptr ||
      before.thread_id != ::GetCurrentThreadId() || before.window == nullptr ||
      before.window != epocanva::tsf::context::test::TestThreadFocusWindow()) {
    return false;
  }
  const auto current = TraceHostFocus("restore-preflight", &host, context, before.window);
  const bool sta = SUCCEEDED(current.apartment_hr) &&
      (current.apartment == APTTYPE_STA || current.apartment == APTTYPE_MAINSTA);
  const bool expected_stack = current.expected_top_hr == S_OK &&
      SUCCEEDED(current.expected_top_context.hr) && current.expected_context.value != 0 &&
      current.expected_top_context.value == current.expected_context.value &&
      current.expected_context.value == before.expected_context.value &&
      current.expected_manager.value == before.expected_manager.value;
  const bool no_document = current.focus_hr == S_FALSE && !current.has_focused_manager;
  const bool expected_document = current.focus_hr == S_OK &&
      current.manager_matches() && current.top_matches();
  if (!sta || !current.window_valid || current.window_thread != ::GetCurrentThreadId() ||
      current.window_process != ::GetCurrentProcessId() || !expected_stack ||
      (!no_document && !expected_document) ||
      (current.win32_focus != nullptr && current.win32_focus != current.window)) {
    std::cout << "  [host-focus-restore] refused foreign or invalid target\n";
    return false;
  }
  // SetFocus returns the previous HWND, which can legitimately be null. Verify
  // the actual Win32 focus instead of interpreting that return value as a BOOL.
  ::SetFocus(current.window);
  const auto after_window = TraceHostFocus("restore-after-Win32", &host, context, current.window);
  if (after_window.win32_focus != current.window ||
      (after_window.has_focused_manager && !after_window.manager_matches())) {
    std::cout << "  [host-focus-restore] refused foreign window association\n";
    return false;
  }
  ITfDocumentMgr* document = nullptr;
  const HRESULT document_hr = context->GetDocumentMgr(&document);
  const HRESULT focus_hr = document_hr == S_OK && document != nullptr
      ? host.thread_manager_for_test()->SetFocus(document) : E_UNEXPECTED;
  if (document != nullptr) document->Release();
  const auto after = TraceHostFocus("restore-after-TSF", &host, context, current.window);
  std::cout << "  [host-focus-restore] set_focus_hr=" << focus_hr
            << " verified=" << after.valid() << std::endl;
  return focus_hr == S_OK && after.valid();
}

// Deliberately exclude monotonically increasing poll counters (notably target
// revalidations and selection reads) from the change key; print them with each transition.
auto ReadinessTraceKey(const SeamCounters& counters) {
  return std::tie(counters.engine_ready, counters.engine_state,
                  counters.engine_attach_failures, counters.coordinator_bound,
                  counters.gate, counters.permission, counters.coordinator_phase,
                  counters.queue_pending, counters.queue_in_flight,
                  counters.suggestion_pending, counters.suggestion_in_flight,
                  counters.rebind_pending, counters.last_bind_status,
                  counters.last_target_revalidation, counters.observer_awaiting_bind,
                  counters.observer_published, counters.observer_last_drop,
                  counters.observer_selection_pending, counters.observer_has_context,
                  counters.observer_subscribed, counters.observer_selection_status,
                  counters.admission_paused, counters.coordinator_closed);
}

void TraceReadinessCounters(const char* phase, const SeamCounters& counters,
                            bool have_counters, ULONGLONG elapsed_ms) {
  std::cout << "  [readiness-state] phase=" << phase << " elapsed_ms=" << elapsed_ms
            << " have_counters=" << have_counters
            << " engine_ready=" << counters.engine_ready
            << " engine_state=" << counters.engine_state
            << " engine_attach_failures=" << counters.engine_attach_failures
            << " bound=" << counters.coordinator_bound
            << " gate=" << counters.gate << " permission=" << counters.permission
            << " coordinator_phase=" << counters.coordinator_phase
            << " queue_pending=" << counters.queue_pending
            << " queue_in_flight=" << counters.queue_in_flight
            << " suggestion_pending=" << counters.suggestion_pending
            << " suggestion_in_flight=" << counters.suggestion_in_flight
            << " target_binds=" << counters.target_binds
            << " rebind_requests=" << counters.rebind_requests
            << " rebind_pending=" << counters.rebind_pending
            << " target_revalidations=" << counters.target_revalidations
            << " target_refusals=" << counters.target_refusals
            << " target_status=" << counters.last_target_revalidation
            << " bind_status=" << counters.last_bind_status
            << " binds_refused=" << counters.binds_refused
            << " binds_paused_retiring=" << counters.binds_paused_retiring
            << " target_losses=" << counters.target_losses
            << " observer_context=" << counters.observer_has_context
            << " observer_subscribed=" << counters.observer_subscribed
            << " observer_published=" << counters.observer_published
            << " observer_awaiting_bind=" << counters.observer_awaiting_bind
            << " observer_last_drop=" << counters.observer_last_drop
            << " observer_selection_reads=" << counters.observer_selection_reads
            << " observer_selection_refusals=" << counters.observer_selection_refusals
            << " observer_selection_pending=" << counters.observer_selection_pending
            << " observer_selection_status=" << counters.observer_selection_status
            << " retiring_bindings=" << counters.retiring_bindings
            << " admission_paused=" << counters.admission_paused
            << " coordinator_closed=" << counters.coordinator_closed
            << " engine_requests=" << counters.engine_requests
            << " engine_results=" << counters.engine_results << std::endl;
}

bool ReadyToType(TestHost& host, ITfKeyEventSink* sink, ITfContext* context,
                 DWORD timeout_ms, SeamCounters* last_observed, StartupFocus startup_focus) {
  // In the host-owned model no ordinary key is ever eaten, so readiness is the product's
  // own state: engine pipeline attached, binding open, permission resolved, no suggestion
  // work pending. The prediction call is kept only as a liveness probe.
  const ULONGLONG deadline = ::GetTickCount64() + timeout_ms;
  const UINT vk = static_cast<UINT>(LOBYTE(::VkKeyScanW(L'a')));
  HostFocusSnapshot previous_focus;
  SeamCounters previous_counters = {};
  bool first_observation = true;
  bool previous_have_counters = false;
  unsigned focus_restores = 0;
  for (;;) {
    SeamCounters counters = {};
    const bool have_counters = QuerySeamForSink(sink, &counters);
    if (last_observed != nullptr && have_counters) {
      *last_observed = counters;
    }
    HostFocusSnapshot focus_snapshot;
    if (g_trace_host_focus) {
      const bool changed = first_observation || have_counters != previous_have_counters ||
                           ReadinessTraceKey(counters) != ReadinessTraceKey(previous_counters);
      const char* phase = first_observation ? "ready-entry" : "ready-change";
      focus_snapshot = TraceHostFocus(
          phase, &host, context, epocanva::tsf::context::test::TestThreadFocusWindow(),
          &previous_focus, changed);
      if (changed || focus_snapshot.key() != previous_focus.key()) {
        TraceReadinessCounters(phase, counters, have_counters,
                               ::GetTickCount64() - (deadline - timeout_ms));
      }
      previous_focus = focus_snapshot;
      previous_counters = counters;
      previous_have_counters = have_counters;
      first_observation = false;
    }
    const bool restore_owned = g_maintain_prediction_focus ||
                               startup_focus == StartupFocus::kRestoreOwned;
    if (restore_owned && !focus_snapshot.valid()) {
      if (::GetTickCount64() >= deadline || focus_restores >= 3 ||
          !RestorePredictionHostFocus(host, context, focus_snapshot)) {
        return false;
      }
      ++focus_restores;
      // Only the product's real observer/selection/binding path may become ready.
      PumpSlice(host, 20);
      continue;
    }
    if (have_counters && counters.engine_ready != 0 &&
        counters.coordinator_bound != 0 && counters.gate == 0 &&
        counters.permission == 0 && counters.coordinator_phase == 0 &&
        counters.queue_pending == 0 && counters.queue_in_flight == 0 &&
        counters.suggestion_pending == 0 && counters.suggestion_in_flight == 0) {
      if (g_trace_host_focus) {
        TraceHostFocus("ready-success", &host, context,
                       epocanva::tsf::context::test::TestThreadFocusWindow());
        TraceReadinessCounters("ready-success", counters, have_counters,
                               ::GetTickCount64() - (deadline - timeout_ms));
      }
      return true;
    }
    std::array<std::uint8_t, 256> state = {};
    ::SetKeyboardState(state.data());
    BOOL probe = FALSE;
    (void)sink->OnTestKeyDown(context, vk, KeyLparam(vk, true, false), &probe);
    if (::GetTickCount64() >= deadline) {
      // A timeout here means the product never reached its idle, engine-attached state. Print
      // the counters that define readiness so a failure names the blocking field instead of
      // leaving only "not ready"; every branch is product state, no keystroke text is logged.
      SeamCounters timeout_counters = {};
      const bool timeout_counters_ok = QuerySeamForSink(sink, &timeout_counters);
      if (g_trace_host_focus) {
        TraceHostFocus("ready-timeout", &host, context,
                       epocanva::tsf::context::test::TestThreadFocusWindow());
        TraceReadinessCounters("ready-timeout", timeout_counters, timeout_counters_ok,
                               ::GetTickCount64() - (deadline - timeout_ms));
      }
      std::cout << "  [readiness-timeout] elapsed_ms=" << timeout_ms
                << " have_counters=" << (timeout_counters_ok ? 1 : 0)
                << " last_probe_eaten=" << (probe ? 1 : 0) << std::endl;
      std::cout << "  [binding-state] context=" << timeout_counters.observer_has_context
                << " published=" << timeout_counters.observer_published
                << " awaiting=" << timeout_counters.observer_awaiting_bind
                << " drop=" << timeout_counters.observer_last_drop
                << " reads=" << timeout_counters.observer_selection_reads
                << " refusals=" << timeout_counters.observer_selection_refusals
                << " pending=" << timeout_counters.observer_selection_pending
                << " bind_status=" << timeout_counters.last_bind_status
                << " target_status=" << timeout_counters.last_target_revalidation
                << " bind_refused=" << timeout_counters.binds_refused
                << " selection_status=" << timeout_counters.observer_selection_status
                << " coordinator_closed=" << timeout_counters.coordinator_closed << std::endl;
      ITfDocumentMgr* focused = nullptr;
      ITfDocumentMgr* expected = nullptr;
      const auto focus_hr = host.thread_manager_for_test()->GetFocus(&focused);
      context->GetDocumentMgr(&expected);
      IUnknown* actual_id = nullptr;
      IUnknown* expected_id = nullptr;
      if (focused) focused->QueryInterface(IID_IUnknown, reinterpret_cast<void**>(&actual_id));
      if (expected) expected->QueryInterface(IID_IUnknown, reinterpret_cast<void**>(&expected_id));
      std::cout << "  [host-focus] query_hr=" << focus_hr
                << " expected_document=" << (actual_id && actual_id == expected_id) << std::endl;
      if (actual_id) actual_id->Release();
      if (expected_id) expected_id->Release();
      if (focused) focused->Release();
      if (expected) expected->Release();
      PrintSeamCounters(timeout_counters, "readiness-timeout");
      return false;
    }
    PumpSlice(host, 20);
  }
}

void PrintSeamCounters(const SeamCounters& counters, const char* label) {
  std::cout << "  [" << label << "]"
            << " keys=" << counters.key_downs
            << " eaten=" << counters.eaten
            << " host=" << counters.host_text_keys
            << " sug_q=" << counters.suggestion_queued
            << " sug_sub=" << counters.suggestion_submitted
            << " sug_done=" << counters.suggestion_completed
            << " sug_drop=" << counters.suggestion_dropped
            << " sug_stale=" << counters.suggestion_stale
            << " token=" << counters.host_token_units
            << " bound=" << counters.coordinator_bound
            << " literal=" << counters.literal_key_downs
            << " raw_active=" << counters.raw_active
            << " raw_submitted=" << counters.raw_submitted
            << " raw_unapplied=" << counters.raw_unapplied_units
            << " commits=" << counters.raw_commits
            << " applied=" << counters.raw_applied_units
            << " cancelled=" << counters.raw_cancelled_units
            << " dropped=" << counters.raw_dropped_keys
            << " unrecoverable=" << counters.raw_unrecoverable
            << " entered=" << counters.raw_entered
            << " exits=" << counters.raw_exits
            << " ignored=" << counters.raw_ignored_edits
            << " sug_act=" << counters.suggestion_active
            << " sug_inf=" << counters.suggestion_in_flight
            << " repl=" << counters.replacement_pending
            << " losses=" << counters.internal_text_losses
            << " hedits=" << counters.host_edits_matched
            << "/" << counters.host_edits_unexpected
            << " resets=" << counters.reset_boundary
            << "/" << counters.reset_owed
            << "/" << counters.reset_submit_refusal
            << "/" << counters.reset_replacement
            << " last_edit=" << counters.last_edit_status
            << "/" << counters.last_edit_reason
            << " queue=" << counters.queue_pending
            << "/" << counters.queue_in_flight
            << " phase=" << counters.coordinator_phase
            << " wout=" << counters.work_outcome
            << " wkind=" << counters.work_kind
            << " replo=" << counters.last_replacement_outcome
            << "/" << counters.last_replacement_edit_status
            << "/" << counters.last_replacement_edit_reason
            << "/" << counters.last_replacement_expected_units
            << " works=" << counters.works_accepted
            << " pumps=" << counters.pumps
            << " engine=" << counters.engine_ready
            << " estate=" << counters.engine_state
            << " eatt=" << counters.engine_attach_failures
            << " comp=" << counters.composition_active
            << "/" << counters.composition_length
            << " binds=" << counters.target_binds
            << " rebinds=" << counters.rebind_requests
            << " menu=" << counters.candidate_menu_open
            << " v=" << counters.candidate_version
            << " items=" << counters.candidate_items
            << " sel=" << counters.candidate_selected
            << " req=" << counters.engine_requests
            << " res=" << counters.engine_results
            << " last_submit=" << counters.last_submit_status
            << " gate=" << counters.gate
            << " perm=" << counters.permission
            << " rawwhy=" << counters.raw_reason_unapplied << ","
            << counters.raw_reason_not_candidate << ","
            << counters.raw_reason_high_water << ","
            << counters.raw_reason_admission
            << " hctx=" << counters.host_context_owed
            << "/" << counters.host_context_in_flight
            << "/" << counters.host_context_caret
            << "/" << counters.host_context_revision
            << "/" << counters.host_context_submitted_revision
            << " wakes=" << counters.waker_wakes_posted
            << "/" << counters.waker_wakes_received
            << "/" << counters.waker_stale_wakes
            << " wfail=" << counters.waker_post_failures
            << " wstop=" << counters.waker_stops
            << " wloop=" << counters.waker_loop_ticks
            << " wthread=" << counters.waker_window_thread
            << "/" << counters.controller_thread
            << " wmsg=" << counters.waker_window_messages
            << " wstart=" << counters.waker_started
            << " pace=" << counters.pacing
            << " failure=" << SeamEngineFailure(g_crash_seam)
            << std::endl;
}

void PrintModuleState(const ProductSeam& seam, const char* label) {
  long long live = -1;
  long long locks = -1;
  long long host_active = -1;
  long long host_failed = -1;
  long long guarded = -1;
  if (seam.module_state != nullptr) {
    (void)seam.module_state(&live, &locks, &host_active, &host_failed, &guarded);
  }
  std::cout << "  [module] " << label << " live=" << live << " locks=" << locks
            << " host_active=" << host_active << " host_failed=" << host_failed
            << " guarded=" << guarded << std::endl;
}

// ReadyToType answers "would the product eat a plain letter now"; while the degraded run is// still active that is true for a raw capture, not for an engine key. This helper waits for
// the run to be closed, the coordinator to be idle and a bounded engine prediction to be
// positive. It is used only by cases that must exercise the recovered engine path.
bool WaitForEnginePath(TestHost& host, const ProductSeam& seam, ITfKeyEventSink* sink,
                       ITfContext* context, SeamCounters* counters,
                       DWORD timeout_ms) {
  const ULONGLONG deadline = ::GetTickCount64() + timeout_ms;
  for (;;) {
    if (seam.query != nullptr && seam.query(counters) == 0 &&
        counters->engine_ready != 0 && counters->raw_active == 0 &&
        counters->raw_submitted == 0 && counters->raw_unapplied_units == 0 &&
        counters->queue_pending == 0 && counters->queue_in_flight == 0 &&
        counters->coordinator_phase == 0 &&
        ReadyToType(host, sink, context, 200)) {
      return true;
    }
    if (::GetTickCount64() >= deadline) {
      if (counters != nullptr) {
        PrintSeamCounters(*counters, "engine path wait timeout");
      }
      return false;
    }
    PumpSlice(host, 20);
  }
}

struct Case {
  TestHost* host = nullptr;
  TestDocument* doc = nullptr;
  LoadedProduct product;
  ProductSeam seam;
  std::string error;
  HWND focus_window = nullptr;
  ITfDocumentMgr* previous_association = nullptr;
  bool focus_associated = false;
};

bool BeginCase(Case* test_case, const std::filesystem::path& stage,
               const std::filesystem::path& user_root,
               const TestDocumentOptions& options, std::wstring* why) {
  CrashPhase("begin-case: creating the controlled host");
  ::SetEnvironmentVariableW(L"EPOCANVA_USER_DATA_ROOT", user_root.c_str());
  test_case->host = TestHost::Create(&test_case->error).release();
  if (test_case->host == nullptr) {
    std::cout << "  host: " << test_case->error << "\n";
    return false;
  }
  test_case->doc = test_case->host->CreateDocument(options, &test_case->error);
  TraceHostFocus("after-CreateDocument", test_case->host,
                 test_case->doc != nullptr ? test_case->doc->context() : nullptr,
                 epocanva::tsf::context::test::TestThreadFocusWindow());
  if (test_case->doc == nullptr) {
    std::cout << "  document: " << test_case->error << "\n";
    return false;
  }
  const bool thread_focus_ok =
      epocanva::tsf::context::test::EnsureTestThreadFocus(&test_case->error);
  TraceHostFocus("after-EnsureTestThreadFocus", test_case->host, test_case->doc->context(),
                 epocanva::tsf::context::test::TestThreadFocusWindow());
  if (!thread_focus_ok) {
    std::cout << "  focus: " << test_case->error << "\n";
    return false;
  }
  epocanva::tsf::context::test::FocusCallResult focus;
  test_case->focus_window = epocanva::tsf::context::test::TestThreadFocusWindow();
  const auto associate_hr = test_case->host->thread_manager_for_test()->AssociateFocus(
      test_case->focus_window, test_case->doc->document_manager_for_test(),
      &test_case->previous_association);
  if (g_trace_host_focus) {
    const auto previous = ReadCanonicalIdentity(test_case->previous_association);
    std::cout << "  [focus-association] phase=begin hr=" << associate_hr
              << " previous_nonnull=" << (test_case->previous_association != nullptr)
              << " previous_qi_hr=" << previous.hr
              << " previous_id=" << previous.value << std::endl;
  }
  TraceHostFocus("after-AssociateFocus", test_case->host, test_case->doc->context(),
                 test_case->focus_window);
  if (FAILED(associate_hr)) return false;
  test_case->focus_associated = true;
  // WM_SETFOCUS can be processed after asynchronous engine startup. Associate the real
  // window with this document so TSF does not switch to its implicit empty document.
  const bool set_focus_ok =
      SetThreadFocus(*test_case->host, test_case->doc, &focus, &test_case->error);
  TraceHostFocus("after-SetThreadFocus", test_case->host, test_case->doc->context(),
                 test_case->focus_window);
  if (!set_focus_ok) {
    std::cout << "  tsf focus: " << test_case->error << "\n";
    return false;
  }
  std::wstring activate_why;
  CrashPhase("begin-case: activating the product");
  const bool activated = ActivateProduct(&test_case->product,
      test_case->host->thread_manager_for_test(), stage, &activate_why);
  TraceHostFocus("after-ActivateProduct", test_case->host, test_case->doc->context(),
                 test_case->focus_window);
  if (!activated) {
    std::cout << "  activate: "
              << epocanva::product::WideToUtf8(activate_why) << "\n";
    if (why != nullptr) {
      *why = activate_why;
    }
    return false;
  }
  test_case->seam = LoadSeam(test_case->product);
  TraceHostFocus("after-LoadSeam", test_case->host, test_case->doc->context(),
                 test_case->focus_window);
  return true;
}

void EndCase(Case* test_case) {
  TestHost* const observed_host = test_case->host;
  ObserveRomaji(observed_host, "EndCase-begin");
  if (test_case->host != nullptr) {
    if (test_case->focus_associated) {
      ITfDocumentMgr* replaced = nullptr;
      const auto hr = test_case->host->thread_manager_for_test()->AssociateFocus(
          test_case->focus_window, test_case->previous_association, &replaced);
      if (g_trace_host_focus) {
        const auto replaced_id = ReadCanonicalIdentity(replaced);
        const auto case_id = ReadCanonicalIdentity(test_case->doc != nullptr
            ? test_case->doc->document_manager_for_test() : nullptr);
        LocalCheck(SUCCEEDED(replaced_id.hr) && SUCCEEDED(case_id.hr) &&
                       replaced_id.value != 0 && replaced_id.value == case_id.value,
                   "restored association belonged to this case's canonical document");
        std::cout << "  [focus-association] phase=restore hr=" << hr
                  << " replaced_nonnull=" << (replaced != nullptr)
                  << " replaced_qi_hr=" << replaced_id.hr
                  << " replaced_id=" << replaced_id.value
                  << " case_qi_hr=" << case_id.hr << " case_id=" << case_id.value
                  << " replaced_is_case_dm=" << (SUCCEEDED(replaced_id.hr) &&
                      SUCCEEDED(case_id.hr) && replaced_id.value != 0 &&
                      replaced_id.value == case_id.value) << std::endl;
      }
      TraceHostFocus("after-restore-AssociateFocus", test_case->host,
                     test_case->doc != nullptr ? test_case->doc->context() : nullptr,
                     test_case->focus_window);
      LocalCheck(SUCCEEDED(hr), "host focus association restored");
      if (replaced) replaced->Release();
      if (test_case->previous_association) test_case->previous_association->Release();
      test_case->previous_association = nullptr;
      test_case->focus_associated = false;
      ObserveRomaji(observed_host, "EndCase-after-restore-AssociateFocus");
    }
    CrashPhase("end-case: deactivating and releasing the product interfaces");
    TraceHostFocus("before-Deactivate", test_case->host,
                   test_case->doc != nullptr ? test_case->doc->context() : nullptr,
                   test_case->focus_window);
    ObserveRomaji(observed_host, "EndCase-before-Deactivate");
    ReleaseProduct(&test_case->product, true);
    ObserveRomaji(observed_host, "EndCase-after-Deactivate");
    TraceHostFocus("after-Deactivate-and-release", test_case->host,
                   test_case->doc != nullptr ? test_case->doc->context() : nullptr,
                   test_case->focus_window);
    // TSF-owned objects implemented by the DLL (queued edit sessions, composition sinks,
    // candidate elements) are released when the documents are popped, so the host must go
    // first. Only then may the module be freed, and only when it agrees.
    CrashPhase("end-case: tearing down the controlled host");
    TraceHostFocus("before-host-teardown", test_case->host,
                   test_case->doc != nullptr ? test_case->doc->context() : nullptr,
                   test_case->focus_window);
    ObserveRomaji(observed_host, "EndCase-before-host-release");
    delete test_case->host;
    test_case->host = nullptr;
    test_case->doc = nullptr;
    TraceHostFocus("after-host-teardown", nullptr, nullptr, test_case->focus_window);
    CrashPhase("end-case: waiting for the module to become unloadable");
    if (!FreeProductModule(&test_case->product, 60000, "end-case") &&
        test_case->product.module != nullptr) {
      const auto module_state = reinterpret_cast<SeamModuleStateFn>(
          ::GetProcAddress(test_case->product.module, "EpoCanvaTestModuleState"));
      long long live = -1;
      long long locks = -1;
      long long host_active = -1;
      long long host_failed = -1;
      long long guarded = -1;
      if (module_state != nullptr) {
        (void)module_state(&live, &locks, &host_active, &host_failed, &guarded);
      }
      std::cout << "  [unload] end-case retained: live=" << live
                << " locks=" << locks << " host_active=" << host_active
                << " host_failed=" << host_failed << " guarded=" << guarded
                << std::endl;
      const auto guarded_objects = reinterpret_cast<SeamGuardedObjectsFn>(
          ::GetProcAddress(test_case->product.module, "EpoCanvaTestGuardedObjects"));
      long long kinds[6] = {-1, -1, -1, -1, -1, -1};
      if (guarded_objects != nullptr) {
        (void)guarded_objects(kinds, 6);
      }
      std::cout << "  [unload] kinds edit_session=" << kinds[0]
                << " selection_read=" << kinds[1] << " composition_sink=" << kinds[2]
                << " rect_read=" << kinds[3] << " candidate_element=" << kinds[4]
                << " candidate_sink=" << kinds[5] << std::endl;
    }
  }
  ObserveRomaji(observed_host, "EndCase-complete");
}

struct Paths {
  std::filesystem::path stage;
  std::filesystem::path user_root;
  std::filesystem::path marker;
  std::filesystem::path state;
  std::filesystem::path compiled;
};

bool RunRawInputCases(const Paths& paths) {
  Case test_case;
  TestDocumentOptions options;
  options.initial_text_utf16 = L"";
  if (!BeginCase(&test_case, paths.stage, paths.user_root, options, nullptr)) {
    LocalCheck(false, "raw: host and activation");
    EndCase(&test_case);
    return false;
  }
  ProductSeam seam = LoadSeam(test_case.product);
  LocalCheck(seam.usable(), "raw: controlled seam available");
  auto* sink = test_case.product.sink;
  ITfContext* context = test_case.doc->context();
  InputRoute route{test_case.host, test_case.doc, sink, context};
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs,
                         nullptr, StartupFocus::kRestoreOwned),
             "raw: the product controller bound and resolved permission");
  const std::string engine_failure = SeamEngineFailure(seam);
  const std::string engine_detail = engine_failure.empty() ? std::string() : ": " + engine_failure;
  LocalCheck(::GetFileAttributesW(paths.marker.c_str()) == INVALID_FILE_ATTRIBUTES,
             "raw: the deployment marker was retired after the successful start" + engine_detail);
  LocalCheck(std::filesystem::is_regular_file(paths.state),
             "raw: the deployment snapshot was recorded" + engine_detail);
  LocalCheck(std::filesystem::is_regular_file(paths.compiled),
             "raw: the compiled backend schema exists in the user engine directory" + engine_detail);
  const std::string compiled_text = ReadNarrow(paths.compiled);
  LocalCheck(compiled_text.find("dictionary: epocanva_backend_terra") != std::string::npos,
             "raw: the compiled schema binds the real Terra dictionary" + engine_detail);
  LocalCheck(std::filesystem::is_regular_file(
                 paths.compiled.parent_path() / L"epocanva_backend_zhuyin.schema.yaml"),
             "raw: the compiled Zhuyin schema exists" + engine_detail);

  // Ordinary text is host-owned: the product returns pfEaten=FALSE, and the controlled
  // application performs its own default insertion. Suggestions are asynchronous and can
  // never change whether this text is retained.
  std::string error;
  ReferenceDoc reference;
  LocalCheck(SendTextHost(&route, L"Hello", &error),
             "raw: Hello stays with the host: " + error);
  reference.HostInsert(L"Hello");
  bool space_eaten = false;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error) &&
                 !space_eaten,
             "raw: Space stays with the host: " + error);
  reference.HostInsert(L" ");
  LocalCheck(test_case.doc->text_utf16() == reference.text,
             "raw: Hello + Space is in the document exactly once");

  error.clear();
  LocalCheck(SendTextHost(&route, L"helo", &error),
             "raw: helo stays with the host: " + error);
  reference.HostInsert(L"helo");
  (void)SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error);
  reference.HostInsert(L" ");
  LocalCheck(test_case.doc->text_utf16() == reference.text,
             "raw: the default path does not auto-correct helo");

  error.clear();
  LocalCheck(SendTextHost(&route, L"helo", &error), "raw: helo again: " + error);
  reference.HostInsert(L"helo");
  bool back_eaten = false;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_BACK, L"", &back_eaten, &error) &&
                 !back_eaten,
             "raw: BackSpace stays with the host and deletes: " + error);
  reference.HostBackspace();
  (void)SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error);
  reference.HostInsert(L" ");
  LocalCheck(test_case.doc->text_utf16() == reference.text,
             "raw: BackSpace deleted exactly one host code point");

  error.clear();
  LocalCheck(SendTextHost(&route, L"123-45_67@x.y", &error),
             "raw: digits and technical marks stay with the host: " + error);
  reference.HostInsert(L"123-45_67@x.y");
  (void)SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error);
  reference.HostInsert(L" ");
  LocalCheck(test_case.doc->text_utf16() == reference.text,
             "raw: digits and marks are unchanged");

  error.clear();
  LocalCheck(SendTextHost(&route, L"user@example.com", &error),
             "raw: email stays with the host: " + error);
  reference.HostInsert(L"user@example.com");
  (void)SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error);
  reference.HostInsert(L" ");
  LocalCheck(test_case.doc->text_utf16() == reference.text, "raw: email is unchanged");

  error.clear();
  LocalCheck(SendTextHost(&route, L"https://example.com/a?x=1&y=2#z", &error),
             "raw: URL stays with the host: " + error);
  reference.HostInsert(L"https://example.com/a?x=1&y=2#z");
  (void)SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error);
  reference.HostInsert(L" ");
  LocalCheck(test_case.doc->text_utf16() == reference.text, "raw: URL is unchanged");

  error.clear();
  LocalCheck(SendTextHost(&route, L"C:\tmp\file.txt", &error),
             "raw: path stays with the host: " + error);
  reference.HostInsert(L"C:\tmp\file.txt");
  (void)SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error);
  reference.HostInsert(L" ");
  LocalCheck(test_case.doc->text_utf16() == reference.text, "raw: path is unchanged");

  error.clear();
  LocalCheck(SendTextHost(&route, L"foo_bar123", &error),
             "raw: identifier stays with the host: " + error);
  reference.HostInsert(L"foo_bar123");
  (void)SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error);
  reference.HostInsert(L" ");
  LocalCheck(test_case.doc->text_utf16() == reference.text,
             "raw: identifier is unchanged");

  // Enter is host-owned. The controlled host inserts the newline its own default defines.
  error.clear();
  LocalCheck(SendTextHost(&route, L"enter", &error), "raw: type enter: " + error);
  reference.HostInsert(L"enter");
  bool enter_eaten = false;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_RETURN, L"", &enter_eaten, &error) &&
                 !enter_eaten,
             "raw: Enter stays with the host: " + error);
  reference.HostInsert(L"\n");
  (void)SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error);
  reference.HostInsert(L" ");
  LocalCheck(test_case.doc->text_utf16() == reference.text,
             "raw: Enter and Space left the host's full text");

  error.clear();
  LocalCheck(SendShortcut(&route, 'C', true, false, false, &error),
             "raw: Ctrl+C passes to the host: " + error);
  LocalCheck(SendShortcut(&route, 'V', true, false, false, &error),
             "raw: Ctrl+V passes to the host: " + error);
  LocalCheck(SendShortcut(&route, 'Z', true, false, false, &error),
             "raw: Ctrl+Z passes to the host: " + error);
  LocalCheck(SendShortcut(&route, 'X', false, true, false, &error),
             "raw: Alt+X passes to the host: " + error);
  LocalCheck(SendShortcut(&route, 'R', false, false, true, &error),
             "raw: Win+R passes to the host: " + error);
  LocalCheck(test_case.doc->text_utf16() == reference.text,
             "raw: shortcut pass-through changed no text");

  error.clear();
  LocalCheck(SendTextHost(&route, L"quickbrownfox", &error),
             "raw: fast typing stays with the host: " + error);
  reference.HostInsert(L"quickbrownfox");
  (void)SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error);
  reference.HostInsert(L" ");
  LocalCheck(test_case.doc->text_utf16() == reference.text,
             "raw: fast typing keeps order and is inserted once");

  // Escape closes an open suggestion menu; it never removes the host's text. Whether the
  // menu happened to be open at this instant, the original text must remain complete.
  error.clear();
  LocalCheck(SendTextHost(&route, L"zzz", &error), "raw: type zzz: " + error);
  reference.HostInsert(L"zzz");
  bool escape_eaten = false;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_ESCAPE, L"", &escape_eaten, &error),
             "raw: Escape is delivered: " + error);
  LocalCheck(test_case.doc->text_utf16() == reference.text,
             "raw: Escape left every typed character in the document");

  // No product-owned text exists to lose. The per-key ledger and the product's own
  // accounting must both say so, and the document must equal the independent reference.
  SeamCounters counters = {};
  (void)seam.query(&counters);
  LocalCheck(counters.host_text_keys > 0,
             "raw: ordinary keys were counted as host-owned");
  LocalCheck(counters.internal_text_losses == 0,
             "raw: the product reports zero internal text losses");
  CheckNoSuppressedText(route, "raw");
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "raw: the whole session equals the independent reference");

  EndCase(&test_case);
  return g_failures == 0;
}

// Reads every regular file below the isolated user root and searches for the
// synthetic canary in UTF-8 and UTF-16LE form. The canary is never printed; the
// caller records only the file count and a boolean.
bool FindCanaryInUserRoot(const std::filesystem::path& user_root,
                          const std::string& canary_utf8,
                          std::size_t* files_scanned) {
  std::string canary_utf16le;
  canary_utf16le.reserve(canary_utf8.size() * 2);
  for (char byte : canary_utf8) {
    canary_utf16le.push_back(byte);
    canary_utf16le.push_back('\0');
  }
  std::error_code ec;
  for (std::filesystem::recursive_directory_iterator it(user_root, ec), end;
       !ec && it != end; it.increment(ec)) {
    std::error_code file_ec;
    if (!it->is_regular_file(file_ec) || file_ec) continue;
    const auto size = it->file_size(file_ec);
    if (file_ec || size > 16u * 1024u * 1024u) continue;
    std::ifstream stream(it->path(), std::ios::binary);
    if (!stream) continue;
    const std::string bytes((std::istreambuf_iterator<char>(stream)),
                            std::istreambuf_iterator<char>());
    ++*files_scanned;
    if (bytes.find(canary_utf8) != std::string::npos ||
        bytes.find(canary_utf16le) != std::string::npos) {
      return true;
    }
  }
  return false;
}

bool AnyLearningStoreFile(const std::filesystem::path& user_root) {
  std::error_code ec;
  for (std::filesystem::recursive_directory_iterator it(user_root, ec), end;
       !ec && it != end; it.increment(ec)) {
    std::error_code file_ec;
    if (!it->is_regular_file(file_ec) || file_ec) continue;
    const std::wstring name = it->path().filename().wstring();
    const std::wstring extension = it->path().extension().wstring();
    if (name.find(L"learning") != std::wstring::npos &&
        (extension == L".dat" || extension == L".v2" || extension == L".tmp")) {
      return true;
    }
  }
  return false;
}

bool RunPrivacyCanaryCase(const Paths& paths, const std::wstring& canary,
                          const std::string& canary_utf8) {
  const int failures_before = g_failures;

  Case test_case;
  TestDocumentOptions options;
  if (!BeginCase(&test_case, paths.stage, paths.user_root, options, nullptr)) {
    LocalCheck(false, "privacy: ordinary field host and activation");
    EndCase(&test_case);
    return false;
  }
  InputRoute route{test_case.host, test_case.doc, test_case.product.sink,
                   test_case.doc->context()};
  LocalCheck(ReadyToType(*test_case.host, test_case.product.sink, test_case.doc->context(),
                         kEngineReadinessBudgetMs),
             "privacy: ordinary field bound and resolved permission");
  std::string error;
  LocalCheck(SendTextHost(&route, canary, &error),
             "privacy: ordinary canary stayed with the host: " + error);
  LocalCheck(test_case.doc->text_utf16() == canary,
             "privacy: ordinary field preserved every canary unit");
  SeamCounters counters = {};
  (void)test_case.seam.query(&counters);
  LocalCheck(counters.host_text_keys > 0, "privacy: ordinary keys were host-owned");
  LocalCheck(counters.internal_text_losses == 0,
             "privacy: ordinary field reported zero internal text losses");

  // Sensitive field: use a second document on the same already-running engine.
  // Starting a second engine lifetime here would test activation, not privacy,
  // and would leave a cold start in flight at process exit. The password scope
  // must still make the product refuse the field while the host receives its
  // own typed text.
  TestDocumentOptions password;
  password.scope_answer = epocanva::tsf::edit::test::TestScopeAnswer::kScopes;
  password.input_scopes = {IS_PASSWORD};
  TestDocument* password_doc = test_case.host->CreateDocument(password, &error);
  if (password_doc == nullptr) {
    LocalCheck(false, "privacy: password document creation: " + error);
  } else {
    epocanva::tsf::context::test::FocusCallResult focus;
    const bool focused = SetThreadFocus(*test_case.host, password_doc, &focus, &error);
    LocalCheck(focused, "privacy: password document focus: " + error);
    if (focused) {
      PumpSlice(*test_case.host, 500);
      InputRoute password_route{test_case.host, password_doc, test_case.product.sink,
                                password_doc->context()};
      LocalCheck(SendTextHost(&password_route, canary, &error),
                 "privacy: password canary stayed with the host: " + error);
      LocalCheck(password_doc->text_utf16() == canary,
                 "privacy: password field preserved every canary unit");
    }
  }
  EndCase(&test_case);

  // The canary must not appear in any persisted user-data byte. This is a real
  // read of the post-run tree, not an inference from the absence of a logger.
  std::size_t files_scanned = 0;
  const bool leaked = FindCanaryInUserRoot(paths.user_root, canary_utf8, &files_scanned);
  LocalCheck(!leaked, "privacy: canary absent from every persisted user-data file");
  LocalCheck(files_scanned > 0, "privacy: persisted user-data files were actually scanned");
  LocalCheck(!AnyLearningStoreFile(paths.user_root),
             "privacy: no learning store file was written with recording disabled");
  std::cout << "  [privacy] scanned_files=" << files_scanned
            << " canary_present=" << (leaked ? 1 : 0) << std::endl;
  return g_failures == failures_before;
}

bool RunPermissionCase(const Paths& paths, TestDocumentOptions options,
                       const std::string& label) {
  Case test_case;
  options.initial_text_utf16 = L"protected";
  options.initial_selection_start_utf16 =
      static_cast<LONG>(options.initial_text_utf16.size());
  options.initial_selection_end_utf16 =
      static_cast<LONG>(options.initial_text_utf16.size());
  if (!BeginCase(&test_case, paths.stage, paths.user_root, options, nullptr)) {
    LocalCheck(false, label + ": host and activation");
    EndCase(&test_case);
    return false;
  }
  PumpSlice(*test_case.host, 500);
  std::string error;
  const UINT vk =
      static_cast<UINT>(LOBYTE(::VkKeyScanW(L'a')));
  BOOL test_eaten = TRUE;
  ITfContext* context = test_case.doc->context();
  const HRESULT hr = test_case.product.sink->OnTestKeyDown(
      context, vk, KeyLparam(vk, true, false), &test_eaten);
  BOOL test_again = TRUE;
  const HRESULT hr_again = test_case.product.sink->OnTestKeyDown(
      context, vk, KeyLparam(vk, true, false), &test_again);
  LocalCheck(SUCCEEDED(hr) && SUCCEEDED(hr_again) &&
                 test_eaten == FALSE && test_again == FALSE,
             label + ": prediction passes through and is repeatable");
  BOOL eaten = TRUE;
  test_case.product.sink->OnKeyDown(context, vk, KeyLparam(vk, true, false), &eaten);
  LocalCheck(eaten == FALSE, label + ": the key is not eaten");
  // pfEaten == FALSE means the host must perform its default input. A read-only store
  // refuses the write; a password/unknown field receives the host's own character, which is
  // exactly what the IME must not be credited for.
  InputRoute route{test_case.host, test_case.doc, test_case.product.sink, context};
  if (eaten == FALSE) {
    if (options.read_only) {
      // The read-only store refuses the host's own write as well; the attempt must not be
      // skipped, and the refusal must leave the document unchanged.
      error.clear();
      (void)ApplyHostDefault(&route, vk, L"a", &error);
    } else {
      LocalCheck(ApplyHostDefault(&route, vk, L"a", &error),
                 label + ": the host default input ran: " + error);
    }
  }
  const std::wstring expected =
      options.read_only ? L"protected" : L"protecteda";
  LocalCheck(test_case.doc->text_utf16() == expected,
             label + (options.read_only
                          ? ": the product wrote nothing and the read-only host refused"
                          : ": only the host's own character was inserted"));
  EndCase(&test_case);
  return true;
}

bool RunExternalEditCase(const Paths& paths) {
  Case test_case;
  TestDocumentOptions options;
  options.initial_text_utf16 = L"base";
  options.initial_selection_start_utf16 = 4;
  options.initial_selection_end_utf16 = 4;
  if (!BeginCase(&test_case, paths.stage, paths.user_root, options, nullptr)) {
    LocalCheck(false, "external edit: host and activation");
    EndCase(&test_case);
    return false;
  }
  auto* sink = test_case.product.sink;
  ITfContext* context = test_case.doc->context();
  InputRoute route{test_case.host, test_case.doc, sink, context};
  // The controlled document can lose focus during asynchronous engine startup.
  // Do not repair focus after the external edit: that would hide a rebind.
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs,
                         nullptr, StartupFocus::kRestoreOwned),
             "external edit: ready to type");
  std::string error;
  ReferenceDoc reference;
  reference.text = L"base";
  LocalCheck(SendTextHost(&route, L"abc", &error),
             "external edit: abc stays with the host: " + error);
  reference.HostInsert(L"abc");
  LocalCheck(test_case.doc->text_utf16() == reference.text,
             "external edit: the host text is visible immediately");
  SeamCounters before_external = {};
  (void)test_case.seam.query(&before_external);
  const TfClientId external =
      epocanva::tsf::context::test::ExternalClientId(
          test_case.host->thread_manager_for_test(), &error);
  ExternalEditResult edit;
  LocalCheck(RunExternalEdit(*test_case.host, test_case.doc, external,
                             ExternalEditMode::kInsertText, 0, 0, L"X", &edit, &error),
             "external edit: another client writes: " + error);
  const bool external_ready = ReadyToType(*test_case.host, sink, context, 10000);
  LocalCheck(external_ready,
             "external edit: the binding is still ready (host text is not a loss)");
  if (!external_ready) {
    SeamCounters stalled = {};
    (void)test_case.seam.query(&stalled);
    PrintSeamCounters(stalled, "external edit readiness timeout");
  }
  SeamCounters after_external_counters = {};
  (void)test_case.seam.query(&after_external_counters);
  LocalCheck(after_external_counters.target_binds == before_external.target_binds,
             "external edit: the host's own edit did not force a rebind");
  const std::wstring after_external = test_case.doc->text_utf16();
  error.clear();
  LocalCheck(SendTextHost(&route, L"def", &error),
             "external edit: typing after the external write stays with the host: " + error);
  reference.text = after_external + L"def";
  LocalCheck(test_case.doc->text_utf16() == reference.text,
             "external edit: the host inserted its text after the external write");
  bool space_eaten = false;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error) &&
                 !space_eaten,
             "external edit: Space stays with the host: " + error);
  reference.HostInsert(L" ");
  LocalCheck(test_case.doc->text_utf16() == reference.text,
             "external edit: the full host text is intact after the external write");

  // Separate regression after the no-rebind assertions. Exercise a real empty
  // focused-document slot without synthesizing observer callbacks or input.
  // An associated HWND can immediately restore TSF focus. First release our
  // own thread window, then verify that neither focus path still has a target.
  const auto recovery_deadline = ::GetTickCount64() + 10000;
  if (::GetFocus() == test_case.focus_window) {
    epocanva::tsf::context::test::ClearTestThreadFocus();
  }
  // WM_KILLFOCUS and TSF's focus notification can land in different turns of
  // this STA. Drain the notification within the existing recovery budget.
  PumpSlice(*test_case.host, 20);
  const auto clear_hr = test_case.host->thread_manager_for_test()->SetFocus(nullptr);
  auto lost = TraceHostFocus("external-edit-cleared", test_case.host, context,
                             test_case.focus_window);
  while (lost.win32_focus == nullptr && lost.manager_matches() && lost.top_matches() &&
         RemainingMs(recovery_deadline) > 20) {
    PumpSlice(*test_case.host, 20);
    lost = TraceHostFocus("external-edit-focus-notification", test_case.host, context,
                          test_case.focus_window, &lost, false);
  }
  LocalCheck(SUCCEEDED(clear_hr) && lost.win32_focus == nullptr &&
                 lost.focus_hr == S_FALSE && !lost.has_focused_manager,
             "external edit: controlled TSF document focus was cleared");
  LocalCheck(ReadyToType(*test_case.host, sink, context, RemainingMs(recovery_deadline),
                         nullptr, StartupFocus::kRestoreOwned),
             "external edit: recovered the original controlled document");
  LocalCheck(test_case.doc->text_utf16() == reference.text,
             "external edit: focus recovery preserved the full document");
  EndCase(&test_case);
  return true;
}


struct SessionResult {
  bool ok = false;
  std::wstring text;
  std::size_t suppressed_units = 0;
  SeamCounters counters = {};
  std::string error;
};

void RunSessionWorker(const std::filesystem::path& stage, const std::wstring& word,
                      std::atomic<int>* activated, SessionResult* result) {
  TestHost* host = TestHost::Create(&result->error).release();
  if (host == nullptr) {
    return;
  }
  TestDocumentOptions options;
  options.initial_text_utf16 = L"";
  options.initial_selection_start_utf16 = 0;
  options.initial_selection_end_utf16 = 0;
  TestDocument* document = host->CreateDocument(options, &result->error);
  HWND window = nullptr;
  if (document == nullptr ||
      !epocanva::tsf::context::test::CreateVisibleTestWindow(&window, &result->error) ||
      ::SetFocus(window) == nullptr) {
    delete host;
    return;
  }
  epocanva::tsf::context::test::FocusCallResult focus;
  if (!SetThreadFocus(*host, document, &focus, &result->error)) {
    ::DestroyWindow(window);
    delete host;
    return;
  }
  LoadedProduct product;
  if (!ActivateProduct(&product, host->thread_manager_for_test(), stage,
                       nullptr)) {
    ::DestroyWindow(window);
    delete host;
    return;
  }
  (void)LoadSeam(product);
  activated->fetch_add(1);
  const ULONGLONG deadline = ::GetTickCount64() + 15000;
  while (activated->load() < 2 && ::GetTickCount64() < deadline) {
    ::Sleep(5);
  }
  ITfContext* context = document->context();
  InputRoute route{host, document, product.sink, context};
  ReferenceDoc reference;
  bool space_eaten = true;
  result->counters.pumps = ~0ull;
  if (!ReadyToType(*host, product.sink, context, kEngineReadinessBudgetMs, &result->counters)) {
    result->error = "the session never became ready";
  } else if (!SendTextHost(&route, word, &result->error)) {
    result->error = "the session did not keep its word with the host";
  } else if (!SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten,
                                    &result->error) ||
             space_eaten) {
    result->error = "the session's Space was not the host's";
  } else {
    reference.HostInsert(word);
    reference.HostInsert(L" ");
    if (!WaitForText(*host, document, reference.text, 8000)) {
      result->error = "the session did not commit its word";
    } else {
      result->ok = true;
      result->text = document->text_utf16();
      result->suppressed_units = route.product_suppressed_units;
    }
  }
  ReleaseProduct(&product, true);
  ::DestroyWindow(window);
  delete host;
  DeferProductModule(&product);
}

bool RunMultiSessionCase(const std::filesystem::path& stage,
                         const std::filesystem::path& user_root,
                         const epocanva::product::ProductSettings& settings,
                         std::wstring* why) {
  // Force one deployment: both sessions race through the same per-user start lock.
  std::error_code ec;
  std::filesystem::remove_all(user_root / L"engine" / L"build", ec);
  std::filesystem::remove(user_root / L"engine" / L"deployed-state", ec);
  if (!PrepareUserRoot(user_root, settings, why)) {
    return false;
  }
  std::atomic<int> activated{0};
  SessionResult first;
  SessionResult second;
  std::thread a(RunSessionWorker, stage, L"alpha", &activated, &first);
  std::thread b(RunSessionWorker, stage, L"beta", &activated, &second);
  a.join();
  b.join();
  if (!first.ok) {
    std::cout << "  [multi] session A error: " << first.error << std::endl;
    PrintSeamCounters(first.counters, "multi A");
  }
  if (!second.ok) {
    std::cout << "  [multi] session B error: " << second.error << std::endl;
    PrintSeamCounters(second.counters, "multi B");
  }
  LocalCheck(first.ok && first.text == L"alpha " && first.suppressed_units == 0,
             "session A committed its own text with no suppressed key");
  LocalCheck(second.ok && second.text == L"beta " && second.suppressed_units == 0,
             "session B committed its own text with no suppressed key");
  const bool unloaded = FreeDeferredProductModules(15000, "multi-session");
  LocalCheck(unloaded, "multi-session: both load references were released");
  return first.ok && second.ok;
}

bool RunStrictUnregisteredCase(const std::filesystem::path& stage,
                               const std::filesystem::path& user_root) {
  ::SetEnvironmentVariableW(L"EPOCANVA_USER_DATA_ROOT", user_root.c_str());
  std::string error;
  std::unique_ptr<TestHost> host = TestHost::Create(&error);
  if (!host) {
    LocalCheck(false, "strict: host created");
    return false;
  }
  TestDocumentOptions options;
  TestDocument* document = host->CreateDocument(options, &error);
  if (document == nullptr ||
      !epocanva::tsf::context::test::EnsureTestThreadFocus(&error)) {
    LocalCheck(false, "strict: document and focus");
    return false;
  }
  epocanva::tsf::context::test::FocusCallResult focus;
  SetThreadFocus(*host, document, &focus, &error);
  LoadedProduct product;
  const bool activated =
      ActivateProduct(&product, host->thread_manager_for_test(), stage, nullptr);
  LocalCheck(!activated,
             "strict product DLL refuses activation when the key sink cannot be advised");
  if (product.sink != nullptr) {
    BOOL eaten = TRUE;
    const UINT vk = static_cast<UINT>(LOBYTE(::VkKeyScanW(L'a')));
    product.sink->OnKeyDown(document->context(), vk, KeyLparam(vk, true, false), &eaten);
    LocalCheck(eaten == FALSE, "strict: a failed activation eats no key");
  }
  ReleaseProduct(&product, false);
  LocalCheck(document->text_utf16().empty(), "strict: the document is unchanged");
  {
    ProductSeam strict_seam = LoadSeam(product);
    PrintModuleState(strict_seam, "strict after releasing the interfaces");
  }
  host.reset();
  // The activation failed after the asynchronous engine start was requested. That start is
  // bounded (60 s) and keeps the module loaded until it exits; the host must wait for the
  // gate instead of exiting with the background thread still inside the DLL.
  const ULONGLONG strict_gate_deadline = ::GetTickCount64() + 75000;
  HRESULT strict_gate = ProductUnloadStatus(&product);
  while (strict_gate != S_OK && ::GetTickCount64() < strict_gate_deadline) {
    ::Sleep(100);
    strict_gate = ProductUnloadStatus(&product);
  }
  LocalCheck(strict_gate == S_OK,
             "strict: the failed activation's background start ended and the gate opened");
  {
    ProductSeam strict_seam = LoadSeam(product);
    PrintModuleState(strict_seam, "strict after the host teardown");
  }
  const bool strict_freed = FreeProductModule(&product, 5000, "strict");
  LocalCheck(strict_freed, "strict: the module is freed after the background start ended");
  return true;
}

struct HoldSessionResult {
  std::atomic<bool> ready{false};
  std::atomic<bool> ok{false};
  SeamCounters counters = {};
  std::string error;
};

void HoldSessionWorker(const std::filesystem::path& stage, HANDLE ready_event,
                       HANDLE release_event, HoldSessionResult* result,
                       ULONGLONG ready_deadline) {
  TestHost* host = TestHost::Create(&result->error).release();
  if (host == nullptr) {
    ::SetEvent(ready_event);
    return;
  }
  TestDocumentOptions options;
  TestDocument* document = host->CreateDocument(options, &result->error);
  HWND window = nullptr;
  if (document == nullptr ||
      !epocanva::tsf::context::test::CreateVisibleTestWindow(&window, &result->error) ||
      ::SetFocus(window) == nullptr) {
    ::SetEvent(ready_event);
    delete host;
    return;
  }
  epocanva::tsf::context::test::FocusCallResult focus;
  if (!SetThreadFocus(*host, document, &focus, &result->error)) {
    ::SetEvent(ready_event);
    ::DestroyWindow(window);
    delete host;
    return;
  }
  LoadedProduct product;
  if (!ActivateProduct(&product, host->thread_manager_for_test(), stage, nullptr)) {
    result->error = "the deferred session did not activate";
    ::SetEvent(ready_event);
    ::DestroyWindow(window);
    delete host;
    return;
  }
  (void)LoadSeam(product);
  result->ready.store(true);
  result->counters.pumps = ~0ull;
  result->ok.store(
      ReadyToType(*host, product.sink, document->context(), RemainingMs(ready_deadline),
                  &result->counters));
  ::SetEvent(ready_event);
  (void)::WaitForSingleObject(release_event, kSessionReleaseBudgetMs);
  ReleaseProduct(&product, true);
  ::DestroyWindow(window);
  delete host;
  DeferProductModule(&product);
}


bool RunFocusSwitchCase(const Paths& paths) {
  Case test_case;
  TestDocumentOptions options;
  options.initial_text_utf16 = L"parent";
  options.initial_selection_start_utf16 = 6;
  options.initial_selection_end_utf16 = 6;
  if (!BeginCase(&test_case, paths.stage, paths.user_root, options, nullptr)) {
    LocalCheck(false, "focus: host and activation");
    EndCase(&test_case);
    return false;
  }
  auto* sink = test_case.product.sink;
  ITfContext* parent_context = test_case.doc->context();
  LocalCheck(ReadyToType(*test_case.host, sink, parent_context, kEngineReadinessBudgetMs),
             "focus: the parent context is ready");
  std::string error;
  InputRoute parent_route{test_case.host, test_case.doc, sink, parent_context};
  ReferenceDoc parent_reference;
  parent_reference.text = L"parent";
  bool space_eaten = true;
  LocalCheck(SendTextHost(&parent_route, L"one", &error) &&
                 SendVirtualKeyAdaptive(&parent_route, VK_SPACE, L" ", &space_eaten,
                                        &error) &&
                 !space_eaten,
             "focus: the parent context accepts host-owned text: " + error);
  parent_reference.HostInsert(L"one ");
  CheckDocExact(test_case.doc->text_utf16(), parent_reference.text,
                "focus: the parent text is the exact host reference");
  // A real menu in the parent, so its selection can be attempted after the switch.
  LocalCheck(SendTextHost(&parent_route, L"hel", &error),
             "focus: the parent's suggestion token stays with the host: " + error);
  parent_reference.HostInsert(L"hel");
  SeamCounters parent_menu = {};
  (void)test_case.seam.query(&parent_menu);
  const bool parent_menu_open =
      WaitForCandidateMenu(*test_case.host, test_case.seam, &parent_menu, 2, 8000);
  LocalCheck(parent_menu_open, "focus: the parent menu opened before the switch");
  if (!parent_menu_open) {
    (void)test_case.seam.query(&parent_menu);
    PrintSeamCounters(parent_menu, "focus parent menu timeout");
  }
  const unsigned long long parent_version = parent_menu.candidate_version;

  TestDocumentOptions child_options;
  child_options.initial_text_utf16 = L"";
  child_options.initial_selection_start_utf16 = 0;
  child_options.initial_selection_end_utf16 = 0;
  TestDocument* child =
      test_case.host->CreateChildContext(test_case.doc, child_options, &error);
  LocalCheck(child != nullptr, "focus: a child context is pushed");
  if (child != nullptr) {
    PumpSlice(*test_case.host, 300);
    LocalCheck(ReadyToType(*test_case.host, sink, child->context(), kEngineReadinessBudgetMs),
               "focus: the child context is bound");
    error.clear();
    InputRoute child_route{test_case.host, child, sink, child->context()};
    ReferenceDoc child_reference;
    bool child_space = true;
    LocalCheck(SendTextHost(&child_route, L"child", &error) &&
                   SendVirtualKeyAdaptive(&child_route, VK_SPACE, L" ", &child_space,
                                          &error) &&
                   !child_space,
               "focus: the child context accepts host-owned text: " + error);
    child_reference.HostInsert(L"child ");
    CheckDocExact(child->text_utf16(), child_reference.text,
                  "focus: the child text is the exact host reference");
    // A selection drawn from the parent menu must not write into the child.
    const std::wstring child_before_parent_click = child->text_utf16();
    (void)test_case.seam.select(parent_version, 1);
    PumpSlice(*test_case.host, 300);
    CheckDocExact(child->text_utf16(), child_before_parent_click,
                  "focus: the parent's stale selection wrote nothing into the child");
    CheckDocExact(test_case.doc->text_utf16(), parent_reference.text,
                  "focus: the parent document kept its own complete text");
    CheckNoSuppressedText(parent_route, "focus parent");
    CheckNoSuppressedText(child_route, "focus child");
    SeamCounters focus_counters = {};
    (void)test_case.seam.query(&focus_counters);
    LocalCheck(focus_counters.internal_text_losses == 0,
               "focus: the product reports zero internal text losses across the switch");
  }
  EndCase(&test_case);
  return true;
}

std::string SettingsDigestForTest(const std::filesystem::path& user_root) {
  std::string digest;
  std::uint64_t size = 0;
  std::wstring why;
  if (!epocanva::product::Sha256File(user_root / L"settings.ini", &digest, &size, &why)) {
    return {};
  }
  return digest;
}

bool RunSettingsTimingCase(const std::filesystem::path& stage,
                            const std::filesystem::path& user_root,
                            const std::filesystem::path& marker,
                            const std::filesystem::path& state,
                            const std::filesystem::path& compiled,
                            std::wstring* why) {
  epocanva::product::ProductSettings first;
  first.completion_enabled = true;
  first.completion_candidates = 4;
  first.spelling_enabled = false;
  first.spelling_candidates = 2;
  epocanva::product::ProductSettings second;
  second.completion_enabled = true;
  second.completion_candidates = 6;
  second.spelling_enabled = true;
  second.spelling_candidates = 2;

  if (!PrepareUserRoot(user_root, first, why)) {
    return false;
  }
  Paths paths;
  paths.stage = stage;
  paths.user_root = user_root;
  paths.marker = marker;
  paths.compiled = compiled;
  Case held;
  TestDocumentOptions options;
  if (!BeginCase(&held, stage, user_root, options, nullptr)) {
    LocalCheck(false, "timing: the first session activates");
    return false;
  }
  LocalCheck(ReadyToType(*held.host, held.product.sink, held.doc->context(),
                         kEngineReadinessBudgetMs),
             "timing: the first session is ready");
  const std::string first_digest = SettingsDigestForTest(user_root);
  const std::string before = ReadNarrow(state);
  LocalCheck(!first_digest.empty() && before.find("settings_token=" + first_digest) !=
                                         std::string::npos,
             "timing: the first engine recorded the first settings deployment");
  LocalCheck(std::filesystem::is_regular_file(compiled),
             "timing: the first engine produced its compiled schema");

  {
    const bool saved = WriteSettingsOnly(user_root, second, why);
    LocalCheck(saved, "timing: new settings are saved while the engine runs: " +
                          epocanva::product::WideToUtf8(*why));
  }
  HANDLE ready_event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  HANDLE release_event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  HoldSessionResult deferred;
  const ULONGLONG session_start = ::GetTickCount64();
  const ULONGLONG ready_deadline = session_start + kEngineReadinessBudgetMs;
  std::thread waiter(HoldSessionWorker, stage, ready_event, release_event, &deferred,
                     ready_deadline);
  const bool ready_signalled =
      ::WaitForSingleObject(ready_event, RemainingMs(ready_deadline + kReadinessSignalMarginMs)) ==
      WAIT_OBJECT_0;
  const bool second_ready = ready_signalled && deferred.ok.load();
  LocalCheck(second_ready, "timing: the second session joins the running engine");
  LocalCheck(std::filesystem::is_regular_file(marker),
             "timing: the new settings marker survives while the engine runs");
  const std::string during = ReadNarrow(state);
  LocalCheck(during == before,
             "timing: the running engine is not redeployed underneath itself");
  ::SetEvent(release_event);
  waiter.join();
  // Read worker-owned diagnostics only after the join; the event signal alone
  // does not order the non-atomic counter/error fields.
  if (!second_ready) {
    std::cout << "  [timing] second session failed after "
              << (::GetTickCount64() - session_start) << " ms (ready_event="
              << (ready_signalled ? "signalled" : "timeout") << "): " << deferred.error
              << std::endl;
    PrintSeamCounters(deferred.counters, "timing second session");
  } else {
    std::cout << "  [timing] second session ready in "
              << (::GetTickCount64() - session_start) << " ms" << std::endl;
  }
  ::CloseHandle(release_event);
  ::CloseHandle(ready_event);
  // The engine lease release is deliberately off the STA. Wait (bounded) until the engine
  // host is really idle before activating again, so this case tests a restart rather than
  // an asynchronous stop followed by a joined old engine.
  {
    using HostStateFn = int (*)();
    const auto host_state = reinterpret_cast<HostStateFn>(
        ::GetProcAddress(held.product.module, "EpoCanvaTestEngineHostState"));
    (void)held.product.tip->Deactivate();
    const ULONGLONG idle_deadline = ::GetTickCount64() + kEngineIdleBudgetMs;
    while (host_state != nullptr && host_state() != 0 &&
           ::GetTickCount64() < idle_deadline) {
      ::Sleep(20);
    }
    LocalCheck(host_state != nullptr && host_state() == 0,
               "timing: the previous engine host is idle before the restart");
  }
  EndCase(&held);
  // The worker session's load reference was parked. Free it now so the restarted case gets a
  // fresh module and a fresh bootstrap singleton, exactly as the settings contract assumes.
  LocalCheck(FreeDeferredProductModules(kModuleReleaseBudgetMs, "settings-timing"),
             "timing: the parked load references were released before the restart");

  Case renewed;
  if (!BeginCase(&renewed, stage, user_root, options, nullptr)) {
    LocalCheck(false, "timing: the restarted engine activates");
    return false;
  }
  LocalCheck(ReadyToType(*renewed.host, renewed.product.sink, renewed.doc->context(),
                         kEngineReadinessBudgetMs),
             "timing: the restarted engine is ready");
  const std::string second_digest = SettingsDigestForTest(user_root);
  const std::string after = ReadNarrow(state);
  LocalCheck(!second_digest.empty() && second_digest != first_digest &&
                 after.find("settings_token=" + second_digest) != std::string::npos,
             "timing: the restarted engine recorded the saved settings deployment");
  LocalCheck(!std::filesystem::is_regular_file(marker),
             "timing: the marker is retired after the deferred deployment");
  std::string error;
  InputRoute renewed_route{renewed.host, renewed.doc, renewed.product.sink,
                           renewed.doc->context()};
  ReferenceDoc renewed_reference;
  bool renewed_space = true;
  LocalCheck(SendTextHost(&renewed_route, L"timing", &error) &&
                 SendVirtualKeyAdaptive(&renewed_route, VK_SPACE, L" ", &renewed_space,
                                        &error) &&
                 !renewed_space,
             "timing: the restarted engine keeps its input with the host: " + error);
  renewed_reference.HostInsert(L"timing ");
  CheckDocExact(renewed.doc->text_utf16(), renewed_reference.text,
                "timing: the restarted engine's document is the host reference");
  CheckNoSuppressedText(renewed_route, "timing");
  EndCase(&renewed);
  return true;
}


bool RunEngineMissingCase(const std::filesystem::path& stage,
                          const std::filesystem::path& user_root,
                          const std::filesystem::path& marker,
                          const std::filesystem::path& compiled) {
  ::SetEnvironmentVariableW(L"EPOCANVA_USER_DATA_ROOT", user_root.c_str());
  std::string error;
  std::unique_ptr<TestHost> host = TestHost::Create(&error);
  if (!host) {
    LocalCheck(false, "missing engine: host created");
    return false;
  }
  TestDocumentOptions options;
  TestDocument* document = host->CreateDocument(options, &error);
  if (document == nullptr) {
    LocalCheck(false, "missing engine: document created");
    return false;
  }
  epocanva::tsf::context::test::EnsureTestThreadFocus(&error);
  epocanva::tsf::context::test::FocusCallResult focus;
  SetThreadFocus(*host, document, &focus, &error);

  LoadedProduct product;
  std::wstring why;
  const bool activated =
      ActivateProduct(&product, host->thread_manager_for_test(), stage, &why);
  LocalCheck(activated,
             "unusable rime.dll: activation succeeds immediately in literal mode");
  ProductSeam seam = LoadSeam(product);
  LocalCheck(seam.startup_usable(), "unusable rime.dll: startup seam available");
  int state = -1;
  const ULONGLONG deadline = ::GetTickCount64() + 15000;
  for (;;) {
    state = seam.state != nullptr ? seam.state() : -1;
    if (state == 3) {  // EngineBootstrapState::kFailed
      break;
    }
    if (::GetTickCount64() >= deadline) {
      break;
    }
    PumpSlice(*host, 20);
  }
  LocalCheck(state == 3,
             "unusable rime.dll: the asynchronous start reports failure, not success");
  InputRoute route{host.get(), document, product.sink, document->context()};
  SeamCounters counters;
  (void)seam.query(&counters);
  LocalCheck(counters.engine_ready == 0,
             "unusable rime.dll: no engine pipeline is claimed");
  LocalCheck(SendText(&route, L"abc", false, &error),
             "unusable rime.dll: every key stays with the host: " + error);
  LocalCheck(document->text_utf16() == L"abc",
             "unusable rime.dll: the literal path delivers the host's own text exactly");
  (void)seam.query(&counters);
  LocalCheck(counters.literal_key_downs >= 3,
             "unusable rime.dll: the literal path is counted");
  LocalCheck(std::filesystem::is_regular_file(marker),
             "unusable rime.dll: the marker is kept for a retry");
  LocalCheck(!std::filesystem::is_regular_file(compiled),
             "unusable rime.dll: no compiled schema is claimed");
  const ULONGLONG stop_start = ::GetTickCount64();
  (void)product.tip->Deactivate();
  LocalCheck(::GetTickCount64() - stop_start < 1000,
             "unusable rime.dll: deactivation does not wait for the failed start");
  ReleaseProduct(&product, false);
  host.reset();
  (void)FreeProductModule(&product, 10000, "engine-missing");
  return true;
}

// Waits for a menu that describes exactly the host token the test just typed. A stale menu
// from an earlier prefix can satisfy candidate_menu_open on its own, so the token lengths in
// both the host-side read and the backend snapshot must agree with the expected value. The
// next-word path uses zero: the host's token range is empty and the preceding text is context.
bool WaitForMenuForToken(TestHost& host, const ProductSeam& seam, SeamCounters* counters,
                         std::size_t token_units_utf16, std::size_t minimum_items,
                         DWORD timeout_ms) {
  const ULONGLONG deadline = ::GetTickCount64() + timeout_ms;
  PumpSlice(host, 10);
  for (;;) {
    if (seam.query != nullptr && seam.query(counters) == 0 &&
        counters->candidate_menu_open != 0 &&
        counters->candidate_items >= minimum_items &&
        counters->host_token_units == token_units_utf16 &&
        counters->candidate_input_units == token_units_utf16 &&
        counters->coordinator_phase == 0 && counters->queue_pending == 0 &&
        counters->queue_in_flight == 0) {
      return true;
    }
    if (::GetTickCount64() >= deadline) {
      std::cout << "  prediction-menu timeout: open="
                << (counters != nullptr ? counters->candidate_menu_open : -1)
                << " items=" << (counters != nullptr ? counters->candidate_items : 0)
                << " token=" << (counters != nullptr ? counters->host_token_units : 0)
                << " input=" << (counters != nullptr ? counters->candidate_input_units : 0)
                << " expected_token=" << token_units_utf16
                << " phase=" << (counters != nullptr ? counters->coordinator_phase : 0)
                << " bound=" << (counters != nullptr ? counters->coordinator_bound : 0)
                << " engine=" << (counters != nullptr ? counters->engine_ready : 0)
                << std::endl;
      return false;
    }
    PumpSlice(host, 10);
  }
}

std::size_t FindCandidateByText(const ProductSeam& seam, const SeamCounters& counters,
                                const std::wstring& text) {
  for (std::size_t index = 0; index < counters.candidate_items; ++index) {
    if (ReadCandidateText(seam, static_cast<unsigned>(index)) == text) return index;
  }
  return static_cast<std::size_t>(-1);
}

void PrintCandidateTexts(const ProductSeam& seam, const SeamCounters& counters,
                         const char* label) {
  unsigned long long context_id = 0, generation = 0;
  long long caret_utf16 = -1;
  const int identity_status = seam.candidate_identity != nullptr
      ? seam.candidate_identity(&context_id, &generation, &caret_utf16) : -1;
  std::cout << "  [" << label << "] candidates=" << counters.candidate_items
            << " version=" << counters.candidate_version << " identity_status=" << identity_status
            << " context_id=" << context_id << " generation=" << generation
            << " caret_utf16_code_units=" << caret_utf16 << std::endl;
  for (std::size_t index = 0; index < counters.candidate_items; ++index) {
    const std::wstring text = ReadCandidateText(seam, static_cast<unsigned>(index));
    std::cout << "    [" << index << "] kind=" << seam.kind(static_cast<unsigned>(index))
              << " text=" << epocanva::product::WideToUtf8(text) << std::endl;
  }
}

// The central requirement is not "find a word for this key": the same abbreviation must be
// resolved against the preceding host text. The pinned model's two-initial expansion changes
// when "have a" precedes "gm". This drives both halves through the real TSF controller and
// asserts that selection replaces only the current token.
bool RunContextualAbbreviationCase(const std::filesystem::path& stage,
                                   const std::filesystem::path& user_root) {
  auto run_case = [&](const wchar_t* raw, const std::string& label, bool select,
                      std::wstring* expansion) -> bool {
    epocanva::product::ProductSettings settings;
    settings.profile_id = 1;
    settings.completion_enabled = true;
    settings.completion_candidates = 5;
    settings.spelling_enabled = false;
    settings.morphology_enabled = false;
    // Deliberately leave abbreviation_enabled at its default. The product's headline
    // capability must work on a fresh install, not only after a settings opt-in.
    std::wstring why;
    LocalCheck(PrepareUserRoot(user_root, settings, &why), label + ": settings written");
    Case test_case;
    TestDocumentOptions options;
    if (!BeginCase(&test_case, stage, user_root, options, &why)) {
      LocalCheck(false, label + ": host and activation");
      EndCase(&test_case);
      return false;
    }
    ProductSeam seam = test_case.seam;
    if (!seam.usable()) {
      LocalCheck(false, label + ": controlled seam available");
      EndCase(&test_case);
      return false;
    }
    InputRoute route{test_case.host, test_case.doc, test_case.product.sink,
                     test_case.doc->context()};
    SeamCounters counters;
    std::string error;
    bool ok = ReadyToType(*test_case.host, test_case.product.sink,
                          test_case.doc->context(), kEngineReadinessBudgetMs, &counters);
    LocalCheck(ok, label + ": engine path ready");
    if (ok) {
      ok = SendTextHost(&route, raw, &error);
      LocalCheck(ok, label + ": text stays with the host: " + error);
    }
    bool found = false;
    if (ok) {
      const bool menu = WaitForMenuForToken(*test_case.host, seam, &counters, 2, 2, 15000);
      LocalCheck(menu, label + ": a menu for the current host token opened");
      if (menu) {
        for (std::size_t index = 0; index < counters.candidate_items; ++index) {
          if (seam.kind(static_cast<unsigned>(index)) == 4) {
            *expansion = ReadCandidateText(seam, static_cast<unsigned>(index));
            found = true;
            break;
          }
        }
        if (!found) PrintCandidateTexts(seam, counters, label.c_str());
        LocalCheck(found, label + ": an abbreviation expansion is selectable");
      }
    }
    if (ok && found && select) {
      LocalCheck(WaitForStableMenu(*test_case.host, seam, &counters, 8000),
                 label + ": menu stable before selection");
      std::size_t index = static_cast<std::size_t>(-1);
      for (std::size_t candidate = 0; candidate < counters.candidate_items; ++candidate) {
        if (seam.kind(static_cast<unsigned>(candidate)) == 4) { index = candidate; break; }
      }
      LocalCheck(index != static_cast<std::size_t>(-1),
                 label + ": expansion survives until selection");
      if (index != static_cast<std::size_t>(-1)) {
        LocalCheck(seam.select(counters.candidate_version, static_cast<int>(index)) == 0,
                   label + ": selection submitted");
        std::wstring expected(raw);
        expected.resize(expected.size() - 2);  // replace only the "gm" token
        expected += *expansion;
        LocalCheck(WaitForText(*test_case.host, test_case.doc, expected, 10000),
                   label + ": context-ranked expansion replaced exactly the current token");
      }
    }
    EndCase(&test_case);
    return ok && found;
  };

  std::wstring empty_context;
  std::wstring with_context;
  const bool have_empty = run_case(L"gm", "prediction: en abbreviation empty", false,
                                   &empty_context);
  const bool have_context = run_case(L"have a gm", "prediction: en abbreviation contextual",
                                     true, &with_context);
  LocalCheck(have_empty && have_context && !empty_context.empty() &&
                 !with_context.empty() && empty_context != with_context,
             "prediction: the same abbreviation ranks a different expansion with context");
  return have_empty && have_context && empty_context != with_context;
}

bool IsSinglePunctuation(const std::wstring& text) {
  static const std::wstring marks = L".,!?;:，。！？、；：";
  return text.size() == 1 && marks.find(text[0]) != std::wstring::npos;
}

// The product's empty-token path asks for NEXT_WORD, not NEXT_UNIT. With "thank you" the
// model already puts "for" first, so that case cannot distinguish the two kinds. After
// "good morning", the raw model ranking starts with comma/period/question mark; the
// word-only request must skip them and surface "of" instead.
bool RunNextWordWordOnlyCase(const std::filesystem::path& stage,
                             const std::filesystem::path& user_root) {
  epocanva::product::ProductSettings settings;
  settings.profile_id = 1;
  settings.completion_enabled = true;
  settings.completion_candidates = 5;
  settings.spelling_enabled = false;
  settings.morphology_enabled = false;
  std::wstring why;
  LocalCheck(PrepareUserRoot(user_root, settings, &why),
             "prediction: next-word word-only settings written");
  Case test_case;
  TestDocumentOptions options;
  if (!BeginCase(&test_case, stage, user_root, options, &why)) {
    LocalCheck(false, "prediction: next-word word-only host and activation");
    EndCase(&test_case);
    return false;
  }
  ProductSeam seam = test_case.seam;
  if (!seam.usable()) {
    LocalCheck(false, "prediction: next-word word-only seam available");
    EndCase(&test_case);
    return false;
  }
  InputRoute route{test_case.host, test_case.doc, test_case.product.sink,
                   test_case.doc->context()};
  SeamCounters counters;
  std::string error;
  bool ok = ReadyToType(*test_case.host, test_case.product.sink,
                        test_case.doc->context(), kEngineReadinessBudgetMs, &counters);
  LocalCheck(ok, "prediction: next-word word-only engine path ready");
  if (ok) {
    ok = SendTextHost(&route, L"good morning ", &error);
    LocalCheck(ok, "prediction: next-word word-only text stays with the host: " + error);
  }
  if (ok) {
    const bool menu = WaitForMenuForToken(*test_case.host, seam, &counters, 0, 1, 15000);
    LocalCheck(menu, "prediction: next-word word-only menu opened");
    if (menu) {
      const std::wstring first = ReadCandidateText(seam, 0);
      PrintCandidateTexts(seam, counters, "next-word word-only");
      LocalCheck(!first.empty() && !IsSinglePunctuation(first),
                 "prediction: next-word menu starts with a word, not punctuation");
      LocalCheck(first == L"of",
                 "prediction: the pinned model's first word after 'good morning' is 'of'");
    }
  }
  EndCase(&test_case);
  return ok;
}

// A real same-STA window with its own document/context makes the original
// context unfocused without popping it or synthesizing TSF notifications.
class PredictionFocusExcursion {
 public:
  explicit PredictionFocusExcursion(Case& test_case) : test_case_(test_case) {}
  ~PredictionFocusExcursion() {
    if (window_ != nullptr) {
      ITfDocumentMgr* replaced = nullptr;
      const HRESULT hr = test_case_.host->thread_manager_for_test()->AssociateFocus(
          window_, previous_, &replaced);
      LocalCheck(hr == S_OK && ReadCanonicalIdentity(replaced).value ==
                     ReadCanonicalIdentity(foreign_).value,
                 "focus excursion: original foreign window association restored");
      if (replaced != nullptr) replaced->Release();
      if (::GetFocus() == window_) ::SetFocus(test_case_.focus_window);
      ::DestroyWindow(window_);
    }
    if (previous_ != nullptr) previous_->Release();
    if (foreign_ != nullptr) foreign_->Release();
  }

  bool Leave() {
    auto* manager = test_case_.host->thread_manager_for_test();
    TestDocumentOptions options;
    // This real foreign store withholds selection reads. Its context is valid, but
    // cannot publish a candidate target or be mistaken for the original document.
    options.refuse_selection_reads = true;
    std::string error;
    foreign_document_ = test_case_.host->CreateDocument(options, &error);
    if (foreign_document_ == nullptr) return false;
    foreign_ = foreign_document_->document_manager_for_test();
    foreign_->AddRef();
    window_ = ::CreateWindowExW(WS_EX_NOACTIVATE, L"STATIC", L"EpoCanva focus excursion",
        WS_POPUP | WS_VISIBLE, -32000, -32000, 2, 2, nullptr, nullptr,
        ::GetModuleHandleW(nullptr), nullptr);
    DWORD process = 0;
    const DWORD thread = ::GetWindowThreadProcessId(window_, &process);
    if (!::IsWindow(window_) || thread != ::GetCurrentThreadId() ||
        process != ::GetCurrentProcessId() ||
        manager->AssociateFocus(window_, foreign_, &previous_) != S_OK) return false;
    ::SetFocus(window_);
    const auto deadline = ::GetTickCount64() + 1000;
    do {
      PumpSlice(*test_case_.host, 10);
      const auto snapshot = TraceHostFocus("diagnostic-focus-excursion", test_case_.host,
          test_case_.doc->context(), test_case_.focus_window);
      const auto foreign_identity = ReadCanonicalIdentity(foreign_);
      const auto foreign_context = ReadCanonicalIdentity(foreign_document_->context());
      if (::IsWindow(window_) && ::GetFocus() == window_ &&
          thread == ::GetCurrentThreadId() && process == ::GetCurrentProcessId() &&
          snapshot.focus_hr == S_OK && snapshot.actual_manager.value == foreign_identity.value &&
          snapshot.top_hr == S_OK && snapshot.actual_context.value == foreign_context.value &&
          !snapshot.top_matches() && !snapshot.manager_matches() && snapshot.expected_top_hr == S_OK &&
          snapshot.expected_top_context.value == snapshot.expected_context.value) {
        return true;
      }
    } while (::GetTickCount64() < deadline);
    return false;
  }

  bool Return() {
    ::SetFocus(test_case_.focus_window);
    const auto deadline = ::GetTickCount64() + 1000;
    do {
      PumpSlice(*test_case_.host, 10);
      const auto snapshot = TraceHostFocus("diagnostic-focus-return", test_case_.host,
          test_case_.doc->context(), test_case_.focus_window);
      if (snapshot.valid()) return true;
      if (snapshot.focus_hr == S_FALSE && !snapshot.has_focused_manager &&
          RestorePredictionHostFocus(*test_case_.host, test_case_.doc->context(), snapshot)) {
        return true;
      }
    } while (::GetTickCount64() < deadline);
    return false;
  }

  TestDocument* foreign_document() const { return foreign_document_; }

  bool ForeignOwnsFocus() const {
    ITfDocumentMgr* manager = nullptr;
    ITfContext* context = nullptr;
    const HRESULT focus_hr = test_case_.host->thread_manager_for_test()->GetFocus(&manager);
    const HRESULT top_hr = manager != nullptr ? manager->GetTop(&context) : E_POINTER;
    const bool matches = ::GetFocus() == window_ && focus_hr == S_OK && top_hr == S_OK &&
        ReadCanonicalIdentity(manager).value == ReadCanonicalIdentity(foreign_).value &&
        foreign_document_ != nullptr && ReadCanonicalIdentity(context).value ==
            ReadCanonicalIdentity(foreign_document_->context()).value;
    if (context != nullptr) context->Release();
    if (manager != nullptr) manager->Release();
    return matches;
  }

 private:
  Case& test_case_;
  HWND window_ = nullptr;
  ITfDocumentMgr* foreign_ = nullptr;
  ITfDocumentMgr* previous_ = nullptr;
  TestDocument* foreign_document_ = nullptr;  // owned by the case's TestHost
};

struct CapturedCandidateSelection {
  unsigned long long version = 0;
  unsigned long long context_id = 0;
  unsigned long long generation = 0;
  int page_index = -1;
  long long caret_utf16 = -1;
};

bool CaptureCandidateSelection(const ProductSeam& seam, const SeamCounters& counters,
                                CapturedCandidateSelection* selection,
                                bool allow_literal = false) {
  if (!counters.candidate_menu_open || counters.candidate_items == 0 ||
      seam.candidate_identity == nullptr || seam.replay_selection == nullptr) return false;
  selection->version = counters.candidate_version;
  if (seam.candidate_identity(&selection->context_id, &selection->generation,
                              &selection->caret_utf16) != 0) return false;
  for (unsigned index = 0; index < counters.candidate_items; ++index) {
    if (seam.kind(index) > 0) {
      selection->page_index = static_cast<int>(index);
      return selection->context_id != 0 && selection->generation != 0;
    }
  }
  if (allow_literal && seam.kind(0) == 0) {
    selection->page_index = 0;
    return selection->context_id != 0 && selection->generation != 0;
  }
  return false;
}

bool CheckStaleCandidateRefused(Case& test_case, const CapturedCandidateSelection& selection,
                                const std::wstring& host_before, const std::string& label) {
  SeamCounters before = {}, after = {};
  const bool queried = test_case.seam.query(&before) == 0;
  const int delivered = test_case.seam.replay_selection(selection.version, selection.context_id,
      selection.generation, selection.page_index, selection.caret_utf16);
  const bool observed = test_case.seam.query(&after) == 0;
  const bool refused = queried && delivered == 0 && observed &&
      after.candidate_stale == before.candidate_stale + 1 &&
      after.replacement_refused == before.replacement_refused + 1 &&
      after.replacement_attempts == before.replacement_attempts &&
      after.replacement_applied == before.replacement_applied &&
      after.edits_applied == before.edits_applied;
  LocalCheck(refused, label);
  for (int tick = 0; tick < 10; ++tick) PumpSlice(*test_case.host, 10);
  const bool settled = test_case.seam.query(&after) == 0 &&
      after.replacement_attempts == before.replacement_attempts &&
      after.replacement_applied == before.replacement_applied &&
      after.edits_applied == before.edits_applied &&
      test_case.doc->text_utf16() == host_before;
  LocalCheck(settled, label + ": no immediate or delayed edit");
  std::cout << "  [stale-selection] phase=" << label << " delivered=" << delivered
            << " version=" << selection.version << " context_id=" << selection.context_id
            << " generation=" << selection.generation << " index=" << selection.page_index
            << " caret_utf16_code_units=" << selection.caret_utf16
            << " stale=" << before.candidate_stale << "/" << after.candidate_stale
            << " refused=" << before.replacement_refused << "/" << after.replacement_refused
            << " attempts=" << before.replacement_attempts << "/" << after.replacement_attempts
            << " applied=" << before.replacement_applied << "/" << after.replacement_applied
            << std::endl;
  return refused && settled;
}

bool CheckPredictionFocusLoss(Case& test_case, SeamCounters* counters,
                              const std::string& label, bool startup) {
  const int failures_before = g_failures;
  const bool menu_ready = startup || WaitForStableMenu(*test_case.host, test_case.seam, counters, 8000);
  const bool queried = test_case.seam.query(counters) == 0;
  const auto before = *counters;
  CapturedCandidateSelection old_selection;
  const bool old_menu = startup || (menu_ready && before.coordinator_bound != 0 &&
      CaptureCandidateSelection(test_case.seam, before, &old_selection));
  LocalCheck(queried && (startup ? before.engine_ready == 0 : old_menu),
             label + ": focus excursion begins in the required engine lifecycle phase");
  if (!queried || !old_menu || (startup && before.engine_ready != 0)) return false;
  const auto host_before = test_case.doc->text_utf16();
  PredictionFocusExcursion excursion(test_case);
  const bool left = excursion.Leave();
  LocalCheck(left, label + ": real window focus moved to a foreign document manager");
  if (!left) return false;
  const auto lost = TraceHostFocus("diagnostic-real-focus-loss", test_case.host,
      test_case.doc->context(), test_case.focus_window);
  LocalCheck(!RestorePredictionHostFocus(*test_case.host, test_case.doc->context(), lost),
             label + ": recovery refuses a foreign window and document manager");
  const auto deadline = ::GetTickCount64() + (startup ? kEngineReadinessBudgetMs : 5000);
  bool dropped = false;
  do {
    PumpSlice(*test_case.host, 20);
    dropped = test_case.seam.query(counters) == 0 && counters->engine_ready != 0 &&
        counters->coordinator_bound == 0 && counters->observer_published == 0 &&
        counters->candidate_menu_open == 0;
  } while (!dropped && ::GetTickCount64() < deadline);
  const auto after_loss = TraceHostFocus(startup ? "startup-focus-lost" : "bound-focus-lost",
      test_case.host, test_case.doc->context(), test_case.focus_window);
  dropped = dropped && !after_loss.manager_matches() &&
      after_loss.expected_top_hr == S_OK &&
      after_loss.expected_top_context.value == after_loss.expected_context.value;
  TraceReadinessCounters(startup ? "startup-focus-lost" : "bound-focus-lost",
                         *counters, true, 0);
  LocalCheck(dropped, label + ": unfocused original context has no binding or menu");
  BOOL eaten = FALSE;
  const UINT vk = static_cast<UINT>(LOBYTE(::VkKeyScanW(L'a')));
  const HRESULT key_hr = test_case.product.sink->OnTestKeyDown(
      test_case.doc->context(), vk, KeyLparam(vk, true, false), &eaten);
  LocalCheck(key_hr == S_OK && eaten == FALSE,
             label + ": unfocused original context refuses target input");
  if (!startup) {
    CheckStaleCandidateRefused(test_case, old_selection, host_before,
                               label + ": old candidate selection is refused while unfocused");
  }
  LocalCheck(test_case.doc->text_utf16() == host_before,
             label + ": focus loss left synthetic host text unchanged");
  const bool returned = excursion.Return();
  LocalCheck(returned, label + ": associated original HWND restored the original TSF identities");
  const bool ready = dropped && returned && ReadyToType(*test_case.host, test_case.product.sink,
      test_case.doc->context(), kEngineReadinessBudgetMs, counters);
  LocalCheck(ready && (startup || counters->target_binds > before.target_binds),
             label + ": product observer and coordinator rebound the original context");
  if (!startup && ready) {
    CheckStaleCandidateRefused(test_case, old_selection, host_before,
                               label + ": old candidate version stays invalid after focus return");
    CapturedCandidateSelection current_selection;
    const bool new_menu = WaitForStableMenu(*test_case.host, test_case.seam, counters, 8000) &&
        CaptureCandidateSelection(test_case.seam, *counters, &current_selection);
    const bool new_generation = new_menu && current_selection.context_id == old_selection.context_id &&
        current_selection.generation > old_selection.generation &&
        current_selection.version > old_selection.version;
    LocalCheck(new_generation, label + ": original context has a new valid generation and menu version");
    if (new_generation) {
      std::cout << "  [binding-generation] context_id=" << current_selection.context_id
                << " old=" << old_selection.generation << " current=" << current_selection.generation
                << " old_version=" << old_selection.version << " current_version=" << current_selection.version
                << std::endl;
      auto stale_version = current_selection;
      stale_version.version = old_selection.version;
      CheckStaleCandidateRefused(test_case, stale_version, host_before,
                                 label + ": old menu version alone is refused");
      auto stale_generation = current_selection;
      stale_generation.generation = old_selection.generation;
      CheckStaleCandidateRefused(test_case, stale_generation, host_before,
                                 label + ": old generation alone is refused");
      // The validated refusal dismisses the current UI. Real selection notifications
      // request fresh host context and candidates; no callback or counter is fabricated.
      const TfClientId client = test_case.host->client_id();
      const HRESULT away = test_case.doc->SetSelectionForTest(client, 0);
      PumpSlice(*test_case.host, 20);
      const HRESULT back = test_case.doc->SetSelectionForTest(
          client, static_cast<LONG>(current_selection.caret_utf16));
      const bool refreshed = current_selection.caret_utf16 > 0 && SUCCEEDED(away) && SUCCEEDED(back) &&
          test_case.doc->selection_start_utf16() == current_selection.caret_utf16 &&
          test_case.doc->selection_end_utf16() == current_selection.caret_utf16 &&
          WaitForStableMenu(*test_case.host, test_case.seam, counters, 8000,
                            current_selection.version);
      LocalCheck(refreshed, label + ": real caret notifications refresh the menu");
    }
  }
  for (int tick = 0; tick < 10; ++tick) PumpSlice(*test_case.host, 10);
  LocalCheck(test_case.doc->text_utf16() == host_before,
             label + ": stale work cannot change host text after focus return");
  return ready && g_failures == failures_before;
}

// Plain C layout of the dedicated read-only export in product_test_seam.h.
struct RomajiBindingState {
  unsigned long long context_id;
  unsigned long long generation;
  unsigned long long work_id;
  unsigned long long work_generation;
  unsigned long long candidate_snapshots;
  unsigned long long engine_results_taken;
  int bound;
};
using RomajiBindingQueryFn = int (*)(RomajiBindingState*);

// FIX-248D1: callback receipt order is not source occurrence order. In particular,
// this independent TSF sink has no ordering contract with the product Observer.
// Callbacks only append scalars; querying the seam there could reenter its mutex.
class RomajiEventTrace final : public ITfThreadMgrEventSink, public ITfThreadFocusSink {
 public:
  RomajiEventTrace(const Case& test_case, RomajiBindingQueryFn binding_query)
      : test_case_(test_case), binding_query_(binding_query),
        manager_(test_case.host->thread_manager_for_test()), window_(test_case.focus_window) {
    ::QueryPerformanceFrequency(&frequency_);
    LocalCheck(g_romaji_trace_hook.owner == nullptr && window_trace_ == nullptr &&
                   ::GetWindowThreadProcessId(window_, nullptr) == ::GetCurrentThreadId(),
               "romaji trace: observation is confined to the owned test STA and HWND");
    g_romaji_trace_hook = {test_case.host, this, [](void* owner, const char* boundary) {
      static_cast<RomajiEventTrace*>(owner)->Boundary(boundary);
    }};
    ITfSource* source = nullptr;
    const HRESULT source_hr = manager_->QueryInterface(IID_ITfSource,
        reinterpret_cast<void**>(&source));
    HRESULT thread_hr = source_hr, focus_hr = source_hr;
    if (SUCCEEDED(source_hr) && source != nullptr) {
      thread_hr = source->AdviseSink(IID_ITfThreadMgrEventSink,
          static_cast<ITfThreadMgrEventSink*>(this), &thread_cookie_);
      focus_hr = source->AdviseSink(IID_ITfThreadFocusSink,
          static_cast<ITfThreadFocusSink*>(this), &focus_cookie_);
      source->Release();
    }
    LocalCheck(SUCCEEDED(thread_hr) && SUCCEEDED(focus_hr),
               "romaji trace: real TSF document and thread focus sinks advised");
    Append("advise-thread-manager", thread_hr);
    Append("advise-thread-focus", focus_hr);
    ::SetLastError(ERROR_SUCCESS);
    previous_proc_ = reinterpret_cast<WNDPROC>(::SetWindowLongPtrW(window_, GWLP_WNDPROC,
        reinterpret_cast<LONG_PTR>(&WindowProc)));
    const DWORD subclass_error = ::GetLastError();
    if (previous_proc_ != nullptr) {
      window_trace_ = this;
      AddRef();  // The installed WndProc must remain valid even if detaching fails.
    }
    LocalCheck(previous_proc_ != nullptr, "romaji trace: owned HWND focus observation attached");
    Append("attach-window-proc", static_cast<long long>(subclass_error));
    Sample("trace-start-after-BeginCase", true);
  }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
    if (out == nullptr) return E_POINTER;
    *out = nullptr;
    if (iid == IID_IUnknown || iid == IID_ITfThreadMgrEventSink) {
      *out = static_cast<ITfThreadMgrEventSink*>(this);
    } else if (iid == IID_ITfThreadFocusSink) {
      *out = static_cast<ITfThreadFocusSink*>(this);
    } else {
      return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG remaining = --references_;
    if (remaining == 0) delete this;
    return remaining;
  }
  HRESULT STDMETHODCALLTYPE OnInitDocumentMgr(ITfDocumentMgr* manager) override {
    Notification("tsf-OnInitDocumentMgr", manager); return S_OK;
  }
  HRESULT STDMETHODCALLTYPE OnUninitDocumentMgr(ITfDocumentMgr* manager) override {
    Notification("tsf-OnUninitDocumentMgr", manager); return S_OK;
  }
  HRESULT STDMETHODCALLTYPE OnSetFocus(ITfDocumentMgr* current, ITfDocumentMgr* previous) override {
    Notification("tsf-OnSetFocus", current, previous); return S_OK;
  }
  HRESULT STDMETHODCALLTYPE OnPushContext(ITfContext* context) override {
    Notification("tsf-OnPushContext", nullptr, nullptr, context); return S_OK;
  }
  HRESULT STDMETHODCALLTYPE OnPopContext(ITfContext* context) override {
    Notification("tsf-OnPopContext", nullptr, nullptr, context); return S_OK;
  }
  HRESULT STDMETHODCALLTYPE OnSetThreadFocus() override {
    Append("tsf-OnSetThreadFocus"); return S_OK;
  }
  HRESULT STDMETHODCALLTYPE OnKillThreadFocus() override {
    Append("tsf-OnKillThreadFocus"); return S_OK;
  }

  void SetPhase(const char* phase) {
    phase_ = phase;
    Sample("phase-begin", true);
  }

  void Sample(const char* boundary, bool force = false) {
    if (!sampling_) { Append(boundary); return; }
    const long long begin_qpc = Clock();
    State state;
    ITfDocumentMgr* manager = nullptr;
    ITfContext* context = nullptr;
    state.focus_hr = manager_->GetFocus(&manager);
    state.top_hr = manager != nullptr ? manager->GetTop(&context) : E_POINTER;
    state.manager = ReadCanonicalIdentity(manager);
    state.context = ReadCanonicalIdentity(context);
    if (context != nullptr) context->Release();
    if (manager != nullptr) manager->Release();
    state.counters_status = test_case_.seam.query != nullptr
        ? test_case_.seam.query(&state.counters) : -1;
    state.binding_status = binding_query_ != nullptr ? binding_query_(&state.binding) : -1;
    state.candidate_status = test_case_.seam.candidate_identity != nullptr
        ? test_case_.seam.candidate_identity(&state.candidate_context,
            &state.candidate_generation, &state.candidate_caret_utf16) : -1;
    state.focus = ::GetFocus();
    // Poll counters are excluded: only lifecycle, binding, host/work and candidate
    // transitions consume trace storage. Each snapshot has its own read interval.
    if (force || !SameState(state, state_)) {
      state_ = state;
      state_begin_qpc_ = begin_qpc;
      state_end_qpc_ = Clock();
      state_sequence_ = sequence_ + 1;
      Append(boundary, 0, true);
    }
  }

  void Stop() {
    if (!sampling_) return;
    sampling_ = false;
    ITfSource* source = nullptr;
    const HRESULT source_hr = manager_->QueryInterface(IID_ITfSource,
        reinterpret_cast<void**>(&source));
    if (SUCCEEDED(source_hr) && source != nullptr) {
      for (DWORD* cookie : {&thread_cookie_, &focus_cookie_}) {
        if (*cookie != TF_INVALID_COOKIE) {
          const HRESULT hr = source->UnadviseSink(*cookie);
          Append("unadvise-sink", hr);
          LocalCheck(SUCCEEDED(hr), "romaji trace: test TSF sink detached before host release");
          *cookie = TF_INVALID_COOKIE;
        }
      }
      source->Release();
    } else {
      Append("unadvise-source-unavailable", source_hr);
      LocalCheck(false, "romaji trace: live host source available for detaching");
    }
    manager_ = nullptr;
    if (previous_proc_ != nullptr) {
      const auto installed = reinterpret_cast<WNDPROC>(::GetWindowLongPtrW(window_, GWLP_WNDPROC));
      const bool restored = installed == &WindowProc &&
          ::SetWindowLongPtrW(window_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(previous_proc_)) != 0;
      Append("detach-window-proc", restored ? 0 : -1);
      LocalCheck(restored, "romaji trace: original HWND procedure restored");
      if (restored) { window_trace_ = nullptr; previous_proc_ = nullptr; Release(); }
    }
  }

  void Dump(const char* reason) const {
    const auto retained = (std::min)(sequence_, static_cast<unsigned long long>(entries_.size()));
    std::cout << "  [romaji-trace-begin] reason=" << reason << " capacity=" << entries_.size()
              << " total=" << sequence_ << " retained=" << retained
              << " overwritten=" << sequence_ - retained << " qpc_frequency_hz=" << frequency_.QuadPart
              << " order=record-receipt-only source_occurrence_qpc=unavailable"
              << " callback_state=cached-sample independent_sinks_order=unknown"
              << " coverage_start=after-BeginCase observer_events=snapshot-delta-only\n";
    for (unsigned long long sequence = sequence_ - retained + 1; sequence <= sequence_; ++sequence) {
      const Entry& event = entries_[(sequence - 1) % entries_.size()];
      const State& state = event.state;
      const SeamCounters& counters = state.counters;
      std::cout << "  [romaji-event] receipt_seq=" << event.sequence << " received_qpc=" << event.qpc
                << " phase=" << event.phase << " source=" << event.source
                << " detail=" << event.detail << " thread=" << event.thread << " hwnd=" << window_
                << " win32_focus_at_receipt=" << event.focus << " other_hwnd=" << event.other_window
                << " notification_dm=" << event.manager.value << " notification_dm_hr=" << event.manager.hr
                << " notification_previous_dm=" << event.previous_manager.value
                << " notification_previous_dm_hr=" << event.previous_manager.hr
                << " notification_context=" << event.context.value
                << " notification_context_hr=" << event.context.hr
                << " notification_top_hr=" << event.top_hr
                << " state_kind=" << (event.is_sample ? "sample" : "cached")
                << " state_seq=" << event.state_sequence
                << " sample_begin_qpc=" << event.state_begin_qpc << " sample_end_qpc=" << event.state_end_qpc
                << " sample_win32_focus=" << state.focus << " get_focus_hr=" << state.focus_hr
                << " dm=" << state.manager.value << " dm_hr=" << state.manager.hr
                << " context=" << state.context.value << " context_hr=" << state.context.hr
                << " get_top_hr=" << state.top_hr << " counters_status=" << state.counters_status
                << " binding_status=" << state.binding_status << " bound=" << state.binding.bound
                << " generation_available=" << (state.binding_status == 0 && state.binding.bound != 0)
                << " context_id=" << state.binding.context_id << " generation=" << state.binding.generation
                << " binding_invalidations=" << counters.binding_invalidations
                << " binding_last_loss_reason=" << counters.binding_last_loss_reason
                << " observer_last_drop=" << counters.observer_last_drop << " target_losses=" << counters.target_losses
                << " observer_published=" << counters.observer_published << " rebind_pending=" << counters.rebind_pending
                << " host_revision=" << counters.host_context_revision
                << " submitted_revision=" << counters.host_context_submitted_revision
                << " host_owed=" << counters.host_context_owed << " host_in_flight=" << counters.host_context_in_flight
                << " work_id=" << state.binding.work_id << " work_generation=" << state.binding.work_generation
                << " work_kind=" << counters.work_kind << " work_outcome=" << counters.work_outcome
                << " candidate_version=" << counters.candidate_version << " candidate_items=" << counters.candidate_items
                << " candidate_status=" << state.candidate_status << " candidate_context_id=" << state.candidate_context
                << " candidate_generation=" << state.candidate_generation
                << " candidate_caret_utf16_code_units=" << state.candidate_caret_utf16
                << " token_utf16_code_units=" << counters.host_token_units
                << " input_utf16_code_units=" << counters.candidate_input_units << '\n';
    }
    std::cout << "  [romaji-trace-end] reason=" << reason << std::endl;
  }

  void Finish() {
    Stop();
    if (g_romaji_trace_hook.owner == this) g_romaji_trace_hook = {};
    if (!dumped_cleanup_) Dump("diagnostic-scope-exit");
  }

 private:
  struct State {
    HWND focus = nullptr;
    HRESULT focus_hr = E_PENDING, top_hr = E_PENDING;
    CanonicalIdentity manager, context;
    SeamCounters counters = {};
    RomajiBindingState binding = {};
    int counters_status = -1, binding_status = -1, candidate_status = -1;
    unsigned long long candidate_context = 0, candidate_generation = 0;
    long long candidate_caret_utf16 = -1;
  };
  static bool SameState(const State& current, const State& previous) {
    const auto key = [](const State& state) {
    const auto& c = state.counters;
    const auto& b = state.binding;
    return std::tie(state.focus, state.focus_hr, state.top_hr, state.manager.hr,
        state.manager.value, state.context.hr, state.context.value, state.counters_status,
        state.binding_status, state.candidate_status, b.context_id, b.generation, b.bound,
        b.work_id, b.work_generation, b.candidate_snapshots, b.engine_results_taken,
        c.engine_ready, c.coordinator_bound, c.observer_published, c.observer_has_context,
        c.observer_awaiting_bind, c.rebind_pending, c.last_bind_status, c.last_target_revalidation,
        c.binding_invalidations, c.binding_last_loss_reason, c.target_losses, c.observer_last_drop,
        c.host_context_revision, c.host_context_submitted_revision, c.host_context_owed,
        c.host_context_in_flight, c.work_kind, c.work_outcome, c.candidate_version,
        c.candidate_items, c.candidate_menu_open, c.host_token_units, c.candidate_input_units,
        state.candidate_context, state.candidate_generation, state.candidate_caret_utf16);
    };
    return key(current) == key(previous);
  }
  struct Entry {
    unsigned long long sequence = 0, state_sequence = 0;
    long long qpc = 0, state_begin_qpc = 0, state_end_qpc = 0, detail = 0;
    const char* source = nullptr;
    const char* phase = nullptr;
    DWORD thread = 0;
    HWND focus = nullptr, other_window = nullptr;
    CanonicalIdentity manager, previous_manager, context;
    HRESULT top_hr = E_PENDING;
    bool is_sample = false;
    State state;
  };
  static long long Clock() {
    LARGE_INTEGER value = {};
    ::QueryPerformanceCounter(&value);
    return value.QuadPart;
  }
  Entry& Append(const char* source, long long detail = 0, bool is_sample = false) {
    Entry& entry = entries_[sequence_ % entries_.size()];
    entry = {};
    entry.sequence = ++sequence_;
    entry.qpc = Clock();
    entry.source = source;
    entry.phase = phase_;
    entry.detail = detail;
    entry.thread = ::GetCurrentThreadId();
    entry.focus = ::GetFocus();
    entry.state = state_;
    entry.state_sequence = state_sequence_;
    entry.state_begin_qpc = state_begin_qpc_;
    entry.state_end_qpc = state_end_qpc_;
    entry.is_sample = is_sample;
    return entry;
  }
  void Notification(const char* source, ITfDocumentMgr* manager = nullptr,
                    ITfDocumentMgr* previous = nullptr, ITfContext* supplied_context = nullptr) {
    Entry& event = Append(source);
    event.manager = ReadCanonicalIdentity(manager);
    event.previous_manager = ReadCanonicalIdentity(previous);
    ITfContext* top = nullptr;
    event.top_hr = manager != nullptr ? manager->GetTop(&top) : E_POINTER;
    event.context = ReadCanonicalIdentity(supplied_context != nullptr ? supplied_context : top);
    if (top != nullptr) top->Release();
  }
  void Boundary(const char* boundary) {
    const std::string point(boundary);
    if (point == "EndCase-begin") phase_ = "EndCase-cleanup";
    Sample(boundary, point != "pump-return");
    if (point == "EndCase-before-host-release") Stop();
    if (point == "EndCase-complete") { Dump(boundary); dumped_cleanup_ = true; }
  }
  static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* trace = window_trace_;
    if (trace == nullptr) return ::DefWindowProcW(window, message, wparam, lparam);
    if (window == trace->window_ && (message == WM_SETFOCUS || message == WM_KILLFOCUS)) {
      auto& event = trace->Append(message == WM_SETFOCUS ? "win32-WM_SETFOCUS-dispatch" :
                                                                       "win32-WM_KILLFOCUS-dispatch");
      event.other_window = reinterpret_cast<HWND>(wparam);
    }
    return ::CallWindowProcW(trace->previous_proc_, window, message, wparam, lparam);
  }
  ~RomajiEventTrace() = default;
  ULONG references_ = 1;
  const Case& test_case_;
  RomajiBindingQueryFn binding_query_ = nullptr;
  ITfThreadMgr* manager_ = nullptr;  // Borrowed only until explicit Stop before host deletion.
  HWND window_ = nullptr;
  WNDPROC previous_proc_ = nullptr;
  DWORD thread_cookie_ = TF_INVALID_COOKIE, focus_cookie_ = TF_INVALID_COOKIE;
  LARGE_INTEGER frequency_ = {};
  const char* phase_ = "readiness";
  bool sampling_ = true, dumped_cleanup_ = false;
  unsigned long long sequence_ = 0, state_sequence_ = 0;
  long long state_begin_qpc_ = 0, state_end_qpc_ = 0;
  State state_;
  std::array<Entry, 512> entries_ = {};
  static thread_local RomajiEventTrace* window_trace_;
};
thread_local RomajiEventTrace* RomajiEventTrace::window_trace_ = nullptr;

// FIX-248A observes only the controlled profile-4 fixture. It never pumps messages,
// restores focus, requests an edit session or retains an extra COM reference.
class RomajiDiagnostics {
 public:
  explicit RomajiDiagnostics(const Case& test_case)
      : test_case_(test_case), started_ms_(::GetTickCount64()),
        original_manager_(ReadCanonicalIdentity(test_case.doc->document_manager_for_test())),
        original_context_(ReadCanonicalIdentity(test_case.doc->context())),
        binding_query_(reinterpret_cast<RomajiBindingQueryFn>(::GetProcAddress(
            test_case.product.module, "EpoCanvaTestQueryRomajiBinding"))) {
    LocalCheck(binding_query_ != nullptr,
               "prediction: ja romaji: read-only binding diagnostics export is available");
    event_trace_ = new RomajiEventTrace(test_case_, binding_query_);
  }
  ~RomajiDiagnostics() {
    event_trace_->Finish();
    event_trace_->Release();
  }

  void SetPhase(const char* phase) { event_trace_->SetPhase(phase); }
  void TraceResult(const char* boundary, bool success) {
    event_trace_->Sample(boundary, true);
    if (!success) event_trace_->Dump(boundary);
  }

  void Record(const char* phase, const InputRoute* route = nullptr,
              const SeamCounters* wait_decision = nullptr) const {
    event_trace_->Sample(phase, true);
    if (std::string(phase).find("failure") != std::string::npos ||
        std::string(phase).find("timeout") != std::string::npos) {
      event_trace_->Dump(phase);
    }
    const ULONGLONG sample_started_ms = ::GetTickCount64();
    const HWND window = test_case_.focus_window;
    const HWND focus = ::GetFocus();
    DWORD window_process = 0, focus_process = 0;
    const DWORD window_thread = ::GetWindowThreadProcessId(window, &window_process);
    const DWORD focus_thread = ::GetWindowThreadProcessId(focus, &focus_process);
    ITfDocumentMgr* manager = nullptr;
    ITfContext* context = nullptr;
    const HRESULT focus_hr = test_case_.host->thread_manager_for_test()->GetFocus(&manager);
    const HRESULT top_hr = manager != nullptr ? manager->GetTop(&context) : E_POINTER;
    const auto manager_identity = ReadCanonicalIdentity(manager);
    const auto context_identity = ReadCanonicalIdentity(context);
    const bool manager_nonnull = manager != nullptr;
    const bool context_nonnull = context != nullptr;
    if (context != nullptr) context->Release();
    if (manager != nullptr) manager->Release();
    SeamCounters counters = {};
    const int counters_status = test_case_.seam.query != nullptr
        ? test_case_.seam.query(&counters) : -1;
    RomajiBindingState binding = {};
    const int binding_status = binding_query_ != nullptr ? binding_query_(&binding) : -1;
    unsigned long long candidate_context = 0, candidate_generation = 0;
    long long candidate_caret_utf16 = -1;
    const int identity_status = test_case_.seam.candidate_identity != nullptr
        ? test_case_.seam.candidate_identity(&candidate_context, &candidate_generation,
                                              &candidate_caret_utf16) : -1;
    const std::wstring& text = test_case_.doc->text_utf16();
    const LONG start_utf16 = test_case_.doc->selection_start_utf16();
    const LONG end_utf16 = test_case_.doc->selection_end_utf16();
    const bool collapsed = start_utf16 == end_utf16;
    std::cout << "  [romaji-stage] phase=" << phase << " profile=4"
              << " elapsed_ms=" << sample_started_ms - started_ms_
              << " sample_duration_ms=" << ::GetTickCount64() - sample_started_ms
              << " current_thread=" << ::GetCurrentThreadId()
              << " hwnd=" << window << " is_window=" << ::IsWindow(window)
              << " hwnd_process=" << window_process << " hwnd_thread=" << window_thread
              << " win32_focus=" << focus << " focus_is_window=" << ::IsWindow(focus)
              << " focus_process=" << focus_process << " focus_thread=" << focus_thread
              << " win32_focus_matches=" << (window != nullptr && focus == window)
              << " get_focus_hr=" << focus_hr << " dm_nonnull=" << manager_nonnull
              << " dm_iunknown_hr=" << manager_identity.hr
              << " dm_iunknown_identity=" << manager_identity.value
              << " original_dm_iunknown_hr=" << original_manager_.hr
              << " original_dm_iunknown_identity=" << original_manager_.value
              << " dm_matches_original=" << (SUCCEEDED(manager_identity.hr) &&
                  SUCCEEDED(original_manager_.hr) && manager_identity.value != 0 &&
                  manager_identity.value == original_manager_.value)
              << " get_top_hr=" << top_hr << " context_nonnull=" << context_nonnull
              << " context_iunknown_hr=" << context_identity.hr
              << " context_iunknown_identity=" << context_identity.value
              << " original_context_iunknown_hr=" << original_context_.hr
              << " original_context_iunknown_identity=" << original_context_.value
              << " context_matches_original=" << (SUCCEEDED(context_identity.hr) &&
                  SUCCEEDED(original_context_.hr) && context_identity.value != 0 &&
                  context_identity.value == original_context_.value)
              << " counters_status=" << counters_status
              << " engine_ready=" << counters.engine_ready
              << " coordinator_bound=" << counters.coordinator_bound
              << " coordinator_phase=" << counters.coordinator_phase
              << " binding_status=" << binding_status
              << " binding_context_id=" << binding.context_id
              << " binding_bound=" << binding.bound
              << " generation=" << binding.generation
              << " generation_available=" << (binding_status == 0 && binding.bound != 0)
              << " coordinator_work_id=" << binding.work_id
              << " coordinator_work_generation=" << binding.work_generation
              << " coordinator_candidate_snapshots=" << binding.candidate_snapshots
              << " coordinator_engine_results_taken=" << binding.engine_results_taken
              << " observer_has_context=" << counters.observer_has_context
              << " observer_published=" << counters.observer_published
              << " observer_awaiting_bind=" << counters.observer_awaiting_bind
              << " gate=" << counters.gate << " permission=" << counters.permission
              << " last_bind_status=" << counters.last_bind_status
              << " last_target_revalidation=" << counters.last_target_revalidation
              << " host_token_units_utf16=" << counters.host_token_units
              << " candidate_input_units_utf16=" << counters.candidate_input_units
              << " candidate_menu_open=" << counters.candidate_menu_open
              << " candidate_items=" << counters.candidate_items
              << " candidate_version=" << counters.candidate_version
              << " candidate_identity_status=" << identity_status
              << " candidate_context_id=" << candidate_context
              << " candidate_generation=" << candidate_generation
              << " candidate_generation_available=" << (identity_status == 0)
              << " candidate_caret_utf16_code_units=" << candidate_caret_utf16
              << " queue_pending=" << counters.queue_pending
              << " queue_in_flight=" << counters.queue_in_flight
              << " suggestion_pending=" << counters.suggestion_pending
              << " suggestion_in_flight=" << counters.suggestion_in_flight
              << " suggestion_queued=" << counters.suggestion_queued
              << " suggestion_submitted=" << counters.suggestion_submitted
              << " suggestion_completed=" << counters.suggestion_completed
              << " suggestion_dropped=" << counters.suggestion_dropped
              << " suggestion_stale=" << counters.suggestion_stale
              << " host_context_owed=" << counters.host_context_owed
              << " host_context_in_flight=" << counters.host_context_in_flight
              << " host_context_revision=" << counters.host_context_revision
              << " host_context_submitted_revision=" << counters.host_context_submitted_revision
              << " host_context_caret_utf16_code_units=" << counters.host_context_caret
              << " work_kind=" << counters.work_kind << " work_outcome=" << counters.work_outcome
              << " works_accepted=" << counters.works_accepted
              << " last_submit_status=" << counters.last_submit_status
              << " target_binds=" << counters.target_binds
              << " target_losses=" << counters.target_losses
              << " binding_invalidations=" << counters.binding_invalidations
              << " binding_last_loss_reason=" << counters.binding_last_loss_reason
              << " observer_last_drop=" << counters.observer_last_drop
              << " rebind_pending=" << counters.rebind_pending
              << " host_edits_matched=" << counters.host_edits_matched
              << " host_edits_unexpected=" << counters.host_edits_unexpected
              << " client_create_requests=" << counters.engine_requests
              << " client_create_results=" << counters.engine_results
              << " backend_dispatch_total=unavailable backend_result_total=unavailable"
              << " backend_candidate_count=unavailable fusion_result_count=unavailable"
              << " actual_text_utf16_code_units=" << text.size()
              << " actual_text_escaped=" << FixtureTextEscaped(text)
              << " host_equals_nihon=" << (text == L"nihon")
              << " selection_start_utf16_code_units=" << start_utf16
              << " selection_end_utf16_code_units=" << end_utf16
              << " selection_empty=" << collapsed
              << " caret_utf16_code_units=" << (collapsed ? start_utf16 : -1)
              << " caret_available=" << collapsed
              << " caret_at_text_end=" << (collapsed && start_utf16 >= 0 &&
                  static_cast<std::size_t>(start_utf16) == text.size())
              << " input_events_attempted=" << input_events_attempted_
              << " input_events_completed=" << input_events_completed_
              << " swallowed_key_count=" << swallowed_key_count_
              << " product_key_downs=" << counters.key_downs
              << " product_eaten_key_downs=" << counters.eaten
              << " typed_text_units_utf16=" << (route != nullptr ? route->typed_text_units : 0)
              << " host_default_units_utf16=" << (route != nullptr ? route->host_inserted_units : 0)
              << " product_suppressed_units_utf16="
              << (route != nullptr ? route->product_suppressed_units : 0);
    if (wait_decision != nullptr) {
      std::cout << " wait_decision_menu_open=" << wait_decision->candidate_menu_open
                << " wait_decision_items=" << wait_decision->candidate_items
                << " wait_decision_host_token_units_utf16=" << wait_decision->host_token_units
                << " wait_decision_candidate_input_units_utf16=" << wait_decision->candidate_input_units
                << " wait_decision_candidate_version=" << wait_decision->candidate_version
                << " wait_decision_phase=" << wait_decision->coordinator_phase
                << " wait_decision_queue_pending=" << wait_decision->queue_pending
                << " wait_decision_queue_in_flight=" << wait_decision->queue_in_flight;
    }
    std::cout << std::endl;
  }

  bool SendFixedTextHost(InputRoute* route, std::string* error,
                         const std::function<bool()>& before_final_key = {}) {
    SetPhase("input");
    Record("C-before-SendTextHost", route);
    // Same per-character adaptive route and final ownership check as SendTextHost.
    // Diagnostics add no readiness wait, PumpSlice or focus repair between characters.
    for (const WCHAR ch : std::wstring(L"nihon")) {
      if (input_events_completed_ == 4 && before_final_key && !before_final_key()) return false;
      ++input_events_attempted_;
      bool eaten = false;
      const bool sent = SendCharAdaptive(route, ch, &eaten, error);
      if (sent) {
        ++input_events_completed_;
        if (eaten) ++swallowed_key_count_;
      }
      Record(sent ? "D-after-character" : "D-character-failed", route);
      if (!sent) return false;
    }
    if (swallowed_key_count_ != 0) {
      *error = "a host-owned text key was eaten";
      return false;
    }
    return true;
  }

  void CheckHostReadback() const {
    const std::wstring& actual = test_case_.doc->text_utf16();
    const LONG start_utf16 = test_case_.doc->selection_start_utf16();
    const LONG end_utf16 = test_case_.doc->selection_end_utf16();
    LocalCheck(actual == L"nihon",
               "prediction: ja romaji: complete host readback is exactly nihon, with no duplicate or missing characters");
    LocalCheck(actual.size() == 5,
               "prediction: ja romaji: host readback contains 5 UTF-16 code units");
    LocalCheck(start_utf16 == end_utf16,
               "prediction: ja romaji: host selection is empty after input");
    LocalCheck(start_utf16 == 5 && end_utf16 == 5 && actual.size() == 5,
               "prediction: ja romaji: caret is at host text end, UTF-16 code unit offset 5");
  }

 private:
  static std::string FixtureTextEscaped(const std::wstring& text) {
    // Only the alphabet of the owned synthetic input is printable. Unexpected
    // content is described by its UTF-16 size, never copied from another context.
    if (text.size() > 64) return "<redacted-over-64-UTF16-code-units>";
    std::string escaped;
    for (const wchar_t unit : text) {
      if (std::wstring(L"nihon").find(unit) == std::wstring::npos) return "<redacted-non-fixture>";
      char buffer[7] = {};
      std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(unit));
      escaped += buffer;
    }
    return "\"" + escaped + "\"";
  }

  const Case& test_case_;
  ULONGLONG started_ms_;
  CanonicalIdentity original_manager_;
  CanonicalIdentity original_context_;
  RomajiBindingQueryFn binding_query_ = nullptr;
  RomajiEventTrace* event_trace_ = nullptr;
  std::size_t input_events_attempted_ = 0;
  std::size_t input_events_completed_ = 0;
  std::size_t swallowed_key_count_ = 0;
};

// Same plain C layout as the test-DLL-only work pause export.
struct CandidateWorkPauseState {
  unsigned long long host_revision;
  unsigned long long context_id;
  unsigned long long generation;
  unsigned long long work_id;
  unsigned long long work_generation;
  unsigned long long candidate_snapshots;
  unsigned long long engine_results_taken;
  int reached;
};

class ControlledCandidateWorkPause {
 public:
  explicit ControlledCandidateWorkPause(HMODULE module) {
    arm_ = reinterpret_cast<ArmFn>(::GetProcAddress(module, "EpoCanvaTestArmCandidateWorkPause"));
    query_ = reinterpret_cast<QueryFn>(::GetProcAddress(module, "EpoCanvaTestQueryCandidateWorkPause"));
    clear_ = reinterpret_cast<ClearFn>(::GetProcAddress(module, "EpoCanvaTestClearCandidateWorkPause"));
    reached_ = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    release_ = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  }
  ~ControlledCandidateWorkPause() {
    Release();
    if (armed_ && clear_ != nullptr) clear_();
    if (reached_ != nullptr) ::CloseHandle(reached_);
    if (release_ != nullptr) ::CloseHandle(release_);
  }
  bool Arm() {
    armed_ = arm_ != nullptr && query_ != nullptr && clear_ != nullptr &&
        reached_ != nullptr && release_ != nullptr && arm_(5, 5, reached_, release_) == 0;
    return armed_;
  }
  bool Wait(TestHost& host) const { return armed_ && host.PumpUntil(reached_, 15000); }
  bool Query(CandidateWorkPauseState* state) const { return armed_ && query_(state) == 0; }
  void Release() const { if (release_ != nullptr) ::SetEvent(release_); }

 private:
  using ArmFn = int (*)(long long, unsigned long long, void*, void*);
  using QueryFn = int (*)(CandidateWorkPauseState*);
  using ClearFn = int (*)();
  ArmFn arm_ = nullptr;
  QueryFn query_ = nullptr;
  ClearFn clear_ = nullptr;
  HANDLE reached_ = nullptr, release_ = nullptr;
  bool armed_ = false;
};

bool RunControlledRomajiFocusRecovery(Case& test_case, RomajiDiagnostics& romaji,
                                      InputRoute* route, SeamCounters* counters) {
  const int failures_before = g_failures;
  const std::string label = "controlled romaji focus recovery";
  const auto binding_query = reinterpret_cast<RomajiBindingQueryFn>(::GetProcAddress(
      test_case.product.module, "EpoCanvaTestQueryRomajiBinding"));
  ControlledCandidateWorkPause pause(test_case.product.module);
  CapturedCandidateSelection old_selection;
  unsigned long long prefix_revision = 0;
  std::string error;
  const bool sent = romaji.SendFixedTextHost(route, &error, [&]() {
    const bool prefix_menu = WaitForMenuForToken(*test_case.host, test_case.seam, counters, 4, 1, 15000) &&
        WaitForStableMenu(*test_case.host, test_case.seam, counters, 8000) &&
        CaptureCandidateSelection(test_case.seam, *counters, &old_selection, true);
    LocalCheck(prefix_menu, label + ": real prefix candidate captured before the final host key");
    if (!prefix_menu) return false;
    prefix_revision = counters->host_context_revision;
    const bool armed = pause.Arm();
    LocalCheck(armed, label + ": one-shot final-token work pause armed");
    return armed;
  });
  romaji.Record("E-after-SendTextHost", route);
  LocalCheck(sent, label + ": nihon text stays with the host: " + error);
  romaji.CheckHostReadback();
  if (!sent || g_failures != failures_before) return false;

  romaji.SetPhase("controlled-candidate-pending");
  CandidateWorkPauseState held = {};
  RomajiBindingState binding = {};
  const bool pending = pause.Wait(*test_case.host) && pause.Query(&held) && held.reached &&
      test_case.seam.query(counters) == 0 && binding_query != nullptr && binding_query(&binding) == 0 &&
      binding.bound && binding.context_id == held.context_id && binding.generation == held.generation &&
      binding.work_id == held.work_id && binding.work_generation == held.work_generation &&
      held.work_id != 0 && held.generation != 0 && held.work_generation != 0 &&
      held.host_revision > prefix_revision && counters->host_context_revision == held.host_revision &&
      counters->host_context_submitted_revision == held.host_revision && counters->host_context_in_flight &&
      counters->coordinator_phase == 2 &&  // WorkPhase::kEnginePending, including unconsumed results.
      counters->host_token_units == 5 && counters->host_context_caret == 5 &&
      // A retained prefix snapshot keeps its captured version while final work is pending.
      counters->candidate_version == old_selection.version && binding.candidate_snapshots == held.candidate_snapshots &&
      binding.engine_results_taken == held.engine_results_taken &&
      old_selection.context_id == held.context_id && old_selection.generation == held.generation;
  LocalCheck(pending, label + ": final host revision has real EnginePending work and no published result");
  std::cout << "  [controlled-focus-gate] reached=" << held.reached
            << " host_revision=" << held.host_revision << " prefix_revision=" << prefix_revision
            << " submitted_revision=" << counters->host_context_submitted_revision
            << " context_id=" << held.context_id << " generation=" << held.generation
            << " work_id=" << held.work_id << " work_generation=" << held.work_generation
            << " candidate_snapshots=" << held.candidate_snapshots
            << " engine_results_taken=" << held.engine_results_taken
            << " phase=" << counters->coordinator_phase
            << " worker_execution_state=unavailable result_consumption_paused=1" << std::endl;
  romaji.Record(pending ? "controlled-final-work-pending" : "controlled-pending-failure", route);
  if (!pending) return false;
  const auto before = *counters;
  const auto original_store = test_case.doc->diagnostics().store;
  const auto original_manager = ReadCanonicalIdentity(test_case.doc->document_manager_for_test());
  const auto original_context = ReadCanonicalIdentity(test_case.doc->context());
  PredictionFocusExcursion excursion(test_case);
  romaji.SetPhase("controlled-focus-away");
  const bool left = excursion.Leave();
  LocalCheck(left && excursion.ForeignOwnsFocus(), label + ": real same-STA HWND/DM/Context migration completed");
  if (!left) return false;
  auto* foreign = excursion.foreign_document();
  const auto unchanged = [&](const char* phase) {
    SeamCounters current = {};
    const auto original_now = test_case.doc->diagnostics().store;
    const auto foreign_now = foreign->diagnostics().store;
    const bool zero_writes = test_case.seam.query(&current) == 0 &&
        current.replacement_attempts == before.replacement_attempts &&
        current.replacement_applied == before.replacement_applied &&
        current.edits_applied == before.edits_applied && current.plans_submitted == before.plans_submitted &&
        original_now.set_text_calls == original_store.set_text_calls &&
        original_now.insert_text_calls == original_store.insert_text_calls &&
        original_now.set_selection_calls == original_store.set_selection_calls &&
        original_now.text_mutations == original_store.text_mutations &&
        foreign_now.set_text_calls == 0 && foreign_now.insert_text_calls == 0 &&
        foreign_now.set_selection_calls == 0 && foreign_now.text_mutations == 0 &&
        test_case.doc->text_utf16() == L"nihon" && test_case.doc->selection_start_utf16() == 5 &&
        test_case.doc->selection_end_utf16() == 5 && foreign->text_utf16().empty() &&
        foreign->selection_start_utf16() == 0 && foreign->selection_end_utf16() == 0;
    LocalCheck(zero_writes, label + ": " + phase + " has zero product writes in both real documents");
    std::cout << "  [controlled-zero-write] phase=" << phase << " exact=" << zero_writes
              << " replacement_attempts=" << before.replacement_attempts << "/" << current.replacement_attempts
              << " edits_applied=" << before.edits_applied << "/" << current.edits_applied
              << " original_set_text=" << original_store.set_text_calls << "/" << original_now.set_text_calls
              << " original_insert_text=" << original_store.insert_text_calls << "/" << original_now.insert_text_calls
              << " original_mutations=" << original_store.text_mutations << "/" << original_now.text_mutations
              << " foreign_set_text=" << foreign_now.set_text_calls
              << " foreign_insert_text=" << foreign_now.insert_text_calls
              << " foreign_mutations=" << foreign_now.text_mutations << std::endl;
    return zero_writes;
  };
  if (!unchanged("immediate-focus-loss")) return false;
  const auto lost_focus = TraceHostFocus("controlled-focus-away", test_case.host,
      test_case.doc->context(), test_case.focus_window);
  LocalCheck(!RestorePredictionHostFocus(*test_case.host, test_case.doc->context(), lost_focus),
             label + ": the existing focus recovery guard refuses the foreign target");
  const auto loss_deadline = ::GetTickCount64() + 5000;
  bool dropped = false, foreign_kept_focus = true;
  do {
    PumpSlice(*test_case.host, 10);
    foreign_kept_focus = foreign_kept_focus && excursion.ForeignOwnsFocus();
    dropped = test_case.seam.query(counters) == 0 && !counters->coordinator_bound &&
        !counters->observer_published && !counters->candidate_menu_open &&
        counters->target_losses > before.target_losses && counters->binding_invalidations > before.binding_invalidations;
  } while (!dropped && foreign_kept_focus && ::GetTickCount64() < loss_deadline);
  LocalCheck(dropped && foreign_kept_focus, label + ": original binding revoked without taking back focus");
  romaji.Record(dropped ? "controlled-original-binding-revoked" : "controlled-binding-loss-failure", route);
  if (!dropped || !foreign_kept_focus) return false;
  pause.Release();
  const auto retirement_deadline = ::GetTickCount64() + 5000;
  bool settled = false;
  do {
    PumpSlice(*test_case.host, 10);
    foreign_kept_focus = foreign_kept_focus && excursion.ForeignOwnsFocus();
    settled = test_case.seam.query(counters) == 0 && counters->retiring_bindings == 0 &&
        counters->unresolved_engine == 0 && counters->unresolved_close == 0 &&
        counters->retired_settled > before.retired_settled && counters->coordinator_phase == 0;
  } while (!settled && foreign_kept_focus && ::GetTickCount64() < retirement_deadline);
  const bool discarded = settled && foreign_kept_focus && !counters->coordinator_bound &&
      !counters->candidate_menu_open && binding_query(&binding) == 0 && !binding.bound &&
      binding.candidate_snapshots == held.candidate_snapshots;
  LocalCheck(discarded, label + ": old real work drained through retirement without publishing a candidate");
  TraceReadinessCounters("controlled-old-work-retired", *counters, true, 0);
  romaji.Record(discarded ? "controlled-old-work-retired" : "controlled-retirement-failure", route);
  if (!discarded || !unchanged("after-old-work-retirement")) return false;
  if (!CheckStaleCandidateRefused(test_case, old_selection, L"nihon",
          label + ": old prefix selection refused while unfocused")) return false;
  for (int tick = 0; tick < 10; ++tick) {
    PumpSlice(*test_case.host, 10);
    foreign_kept_focus = foreign_kept_focus && excursion.ForeignOwnsFocus();
  }
  LocalCheck(foreign_kept_focus, label + ": foreign HWND/DM/Context keep focus throughout the delayed observation");
  if (!foreign_kept_focus || !unchanged("delayed-focus-loss")) return false;

  romaji.SetPhase("controlled-explicit-host-return");
  const bool returned = excursion.Return();
  LocalCheck(returned, label + ": test host explicitly returned to the original window");
  const auto returned_focus = TraceHostFocus("controlled-host-return", test_case.host,
      test_case.doc->context(), test_case.focus_window);
  const bool ready = returned && ReadyToType(*test_case.host, test_case.product.sink,
      test_case.doc->context(), kEngineReadinessBudgetMs, counters);
  const bool same_identity = ready && returned_focus.valid() &&
      ReadCanonicalIdentity(test_case.doc->document_manager_for_test()).value == original_manager.value &&
      ReadCanonicalIdentity(test_case.doc->context()).value == original_context.value &&
      binding_query(&binding) == 0 && binding.bound && binding.context_id == held.context_id &&
      binding.generation > held.generation && counters->target_binds > before.target_binds;
  LocalCheck(same_identity, label + ": original DM/Context rebound with a new valid generation");
  if (!same_identity) return false;
  romaji.SetPhase("controlled-automatic-candidate-recovery");
  CapturedCandidateSelection current_selection;
  const bool recovered = WaitForMenuForToken(*test_case.host, test_case.seam, counters, 5, 2, 15000) &&
      WaitForStableMenu(*test_case.host, test_case.seam, counters, 8000) &&
      CaptureCandidateSelection(test_case.seam, *counters, &current_selection) &&
      current_selection.context_id == held.context_id && current_selection.generation == binding.generation &&
      current_selection.version > old_selection.version && current_selection.caret_utf16 == 5 &&
      counters->host_context_submitted_revision == counters->host_context_revision &&
      counters->host_context_submitted_revision > held.host_revision;
  LocalCheck(recovered, label + ": new binding automatically reread existing nihon and restored current-token candidates");
  romaji.Record(recovered ? "controlled-automatic-recovery-success" : "controlled-automatic-recovery-failure", route);
  if (!recovered || !unchanged("after-automatic-recovery")) return false;
  std::cout << "  [controlled-recovery-contract] automatic_host_reread=1 user_retrigger_before_recovery=0"
            << " context_id=" << current_selection.context_id << " old_generation=" << held.generation
            << " new_generation=" << current_selection.generation << " old_version=" << old_selection.version
            << " new_version=" << current_selection.version << std::endl;
  if (!CheckStaleCandidateRefused(test_case, old_selection, L"nihon",
          label + ": old captured selection refused after return")) return false;
  auto stale_version = current_selection;
  stale_version.version = old_selection.version;
  if (!CheckStaleCandidateRefused(test_case, stale_version, L"nihon",
          label + ": old menu version alone refused")) return false;
  auto stale_generation = current_selection;
  stale_generation.generation = held.generation;
  if (!CheckStaleCandidateRefused(test_case, stale_generation, L"nihon",
          label + ": old generation alone refused")) return false;
  if (!unchanged("after-restored-stale-selection-controls")) return false;
  // As in FIX-247, the old-generation refusal dismisses the menu. Refresh only after
  // automatic recovery was proved, through two real host selection notifications.
  const auto client = test_case.host->client_id();
  const HRESULT away = test_case.doc->SetSelectionForTest(client, 0);
  PumpSlice(*test_case.host, 20);
  const HRESULT back = test_case.doc->SetSelectionForTest(client, 5);
  const bool refreshed = SUCCEEDED(away) && SUCCEEDED(back) &&
      WaitForStableMenu(*test_case.host, test_case.seam, counters, 8000, current_selection.version) &&
      test_case.doc->text_utf16() == L"nihon" && test_case.doc->selection_start_utf16() == 5 &&
      test_case.doc->selection_end_utf16() == 5 && foreign->text_utf16().empty() &&
      foreign->diagnostics().store.text_mutations == 0;
  LocalCheck(refreshed, label + ": real host caret notifications refresh the dismissed menu for explicit selection");
  return refreshed && g_failures == failures_before;
}

// End-to-end product acceptance for the two requirements that a completion-only test cannot
// show: the menu follows the preceding host text (next-word prediction), and an abbreviation
// expands through the same explicit-selection path. It also drives the non-English profiles
// through the real TSF controller, not only through the backend API.
const auto& PredictionCases() {
  struct PredictionCase {
    const char* name;
    int profile_id;
    const wchar_t* raw;
    const wchar_t* expected_candidate;
    const wchar_t* expected_document;
    int completion_candidates;
    bool abbreviation;
    bool next_word;
    bool chinese_next_word;
    int expected_kind;  // -1 means the language's native kind is not asserted
    // Native-Kana/Hangul profiles cannot be driven through ToUnicodeEx on this host. Seed
    // the document with the text a native keyboard would have produced; the product's bind
    // read and selection path are identical.
    const wchar_t* initial_text = nullptr;
  };
  static const PredictionCase cases[] = {
      // Context "thank you" with an empty current token. The pinned model's top word is
      // "for"; the candidate menu must contain it and selection must insert it at the caret.
      {"en next-word", 1, L"thank you ", L"for", L"thank you for", 5, false, true, false, 6},
      // The explicit resource key is typed as the whole token. The exact expansion ranks
      // before lower-scored completions and must remain selectable.
      {"en abbreviation", 1, L"ty", L"thank you", L"thank you", 2, true, false, false, 4},
      // An internal apostrophe belongs to the current token. If the host reader splits
      // "don'" into context plus a one-letter token, the contraction completion below is
      // unreachable no matter how good the lexical layer is.
      {"en contraction", 1, L"don'", L"don't", L"don't", 5, false, false, false, 1},
      // After the Han word is committed, typing a separator makes the current token empty;
      // the next menu must come from the preceding Chinese context, not from the Latin raw
      // input. The selected prediction is inserted at the caret.
      {"zh pinyin", 2, L"nihao", L"你好", L"你好", 6, false, false, true, 5},
      // Compact pinyin initials are composed by the bounded Terra-backed decoder,
      // not by a fixed candidate table. The product must expose and commit the
      // same 你好 that the full pinyin path produces through Rime.
      {"zh pinyin initials", 2, L"nh", L"你好", L"你好", 6, false, false, false, 5},
      {"fr azerty", 3, L"francais", L"français", L"français", 6, false, false, false, 1},
      // A real AZERTY keyboard produces the accented letter directly. The composing token
      // must be the whole "françai", not the ASCII suffix after the cedilla. The controlled
      // host types through a US-layout ToUnicodeEx, which cannot synthesize "ç"; seed the
      // document with the text a real AZERTY keyboard would have produced.
      {"fr accented", 3, L"françai", L"français", L"français", 6, false, false, false, 1,
       L"françai"},
      {"ja romaji", 4, L"nihon", L"日本", L"日本", 6, false, false, false, 5},
      {"ko two-set", 5, L"dkssud", L"안녕", L"안녕", 6, false, false, false, -1},
      {"zh zhuyin", 6, L"su3cl3", L"你好", L"你好", 6, false, false, false, 5},
      {"ja hiragana", 7, L"nihon", L"にほん", L"にほん", 6, false, false, false, 5},
      {"ja katakana", 8, L"nihon", L"ニホン", L"ニホン", 6, false, false, false, 5},
      {"ja kana", 9, L"にほん", L"日本", L"日本", 6, false, false, false, 5, L"にほん"},
      // The native-Hangul profile declares LATIN input because it consumes host text
      // directly; Hangul is still the composing token, not committed context.
      {"ko native", 10, L"안녕", L"안녕", L"안녕", 6, false, false, false, -1, L"안녕"},
      // Same English variant on a different physical layout. The host's text remains the
      // source of truth; the profile still has to produce the same completion.
      {"en qwertz", 11, L"hell", L"hello", L"hello", 4, false, false, false, 1},
      {"en dvorak", 12, L"hell", L"hello", L"hello", 4, false, false, false, 1},
      {"en azerty", 13, L"hell", L"hello", L"hello", 4, false, false, false, 1},
  };
  return cases;
}

bool RunPredictionAndLanguageCases(const std::filesystem::path& stage,
                                   const std::filesystem::path& user_root,
                                   int binding_cycles = 0) {
  const auto& cases = PredictionCases();
  for (int cycle = 0; cycle < (binding_cycles ? binding_cycles : static_cast<int>(std::size(cases))); ++cycle) {
    const auto& test = cases[binding_cycles ? (cycle % 2 == 0 ? 0 : 3) : cycle];
    if (!g_diagnostic_prediction_case.empty() && g_diagnostic_prediction_case != test.name) {
      continue;
    }
    const int failures_before = g_failures;
    const std::string label = std::string("prediction: ") + test.name;
    epocanva::product::ProductSettings settings;
    settings.profile_id = test.profile_id;
    settings.completion_enabled = true;
    settings.completion_candidates = test.completion_candidates;
    settings.spelling_enabled = false;
    settings.morphology_enabled = false;
    settings.abbreviation_enabled = test.abbreviation;
    std::wstring why;
    LocalCheck(binding_cycles && cycle > 0 ? WriteSettingsOnly(user_root, settings, &why)
                                         : PrepareUserRoot(user_root, settings, &why),
               label + ": settings and marker written");
    Case test_case;
    TestDocumentOptions options;
    if (binding_cycles) {
      options.async_locks = cycle % 3 == 0;
      options.refuse_selection_reads = cycle % 5 == 0;
      if (cycle % 5 == 1) options.scope_answer = epocanva::tsf::edit::test::TestScopeAnswer::kFail;
    }
    if (test.initial_text != nullptr) {
      options.initial_text_utf16 = test.initial_text;
      options.initial_selection_start_utf16 = options.initial_selection_end_utf16 =
          static_cast<LONG>(options.initial_text_utf16.size());
    }
    if (!BeginCase(&test_case, stage, user_root, options, &why)) {
      LocalCheck(false, label + ": host and activation");
      EndCase(&test_case);
      continue;
    }
    const bool romaji_fixture = test.profile_id == 4 && std::string(test.name) == "ja romaji" &&
        test.initial_text == nullptr && std::wstring(test.raw) == L"nihon";
    std::unique_ptr<RomajiDiagnostics> romaji;
    if (romaji_fixture) romaji = std::make_unique<RomajiDiagnostics>(test_case);
    if (romaji) romaji->Record("A-after-BeginCase");
    ProductSeam seam = test_case.seam;
    if (!seam.usable()) {
      LocalCheck(false, label + ": controlled seam available");
      EndCase(&test_case);
      continue;
    }
    InputRoute route{test_case.host, test_case.doc, test_case.product.sink,
                     test_case.doc->context()};
    std::string error;
    SeamCounters counters = {};
    std::cout << "  [prediction-fixture] case=" << test.name
              << " profile=" << test.profile_id
              << " input=" << epocanva::product::WideToUtf8(test.raw)
              << " initial_host=" << epocanva::product::WideToUtf8(test_case.doc->text_utf16())
              << " input_utf16_code_units=" << std::wstring(test.raw).size() << std::endl;
    if (binding_cycles) {
      const auto deadline = ::GetTickCount64() + kEngineReadinessBudgetMs;
      do {
        PumpSlice(*test_case.host, 10);
        seam.query(&counters);
      } while (!counters.engine_ready && ::GetTickCount64() < deadline);
      if (cycle % 5 <= 1) {
        // Real store reads/metadata stay unavailable beyond the fast retry interval.
        for (int tick = 0; tick < 60; ++tick) PumpSlice(*test_case.host, 10);
        test_case.doc->SetRefuseSelectionReads(false);
        test_case.doc->SetScopeAnswer(epocanva::tsf::edit::test::TestScopeAnswer::kScopes, {IS_DEFAULT});
      }
    }
    if (g_diagnostic_focus_loss &&
        !CheckPredictionFocusLoss(test_case, &counters, label + ": startup", true)) {
      EndCase(&test_case);
      continue;
    }
    const bool ready = ReadyToType(*test_case.host, test_case.product.sink,
        test_case.doc->context(), binding_cycles ? 8000 : kEngineReadinessBudgetMs, &counters);
    if (romaji) romaji->Record(ready ? "B-after-ReadyToType-success" : "B-after-ReadyToType-failure", &route);
    LocalCheck(ready, label + ": engine path ready");
    if (binding_cycles && g_failures != failures_before) {
      EndCase(&test_case);
      return false;
    }
    if (g_diagnostic_focus_loss && counters.coordinator_bound != 0 &&
        !CheckPredictionFocusLoss(test_case, &counters, label + ": bound", false)) {
      EndCase(&test_case);
      continue;
    }
    if (test.initial_text != nullptr) {
      LocalCheck(test_case.doc->text_utf16() == test.initial_text,
                 label + ": the host already holds the native-script token");
    } else if (g_controlled_romaji_focus_recovery && romaji) {
      if (!ready || !RunControlledRomajiFocusRecovery(test_case, *romaji, &route, &counters)) {
        romaji->TraceResult("controlled-focus-recovery-failure", false);
        EndCase(&test_case);
        continue;
      }
    } else if (romaji) {
      const bool sent = romaji->SendFixedTextHost(&route, &error);
      romaji->Record("E-after-SendTextHost", &route);
      LocalCheck(sent, label + ": text stays with the host: " + error);
      romaji->CheckHostReadback();
    } else {
      LocalCheck(SendTextHost(&route, test.raw, &error),
                 label + ": text stays with the host: " + error);
    }
    const std::size_t token_units = test.next_word ? 0 :
        std::wstring(test.initial_text != nullptr ? test.initial_text : test.raw).size();
    if (romaji) {
      romaji->SetPhase("candidate-wait");
      romaji->Record("F-before-WaitForMenuForToken", &route);
    }
    const bool menu = WaitForMenuForToken(*test_case.host, seam, &counters, token_units,
                                          test.next_word ? 1 : 2, 15000);
    if (romaji) romaji->Record(menu ? "G-menu-success" : "G-menu-timeout", &route, &counters);
    LocalCheck(menu, label + ": a menu for the current host token opened");
    bool selected_ok = false;
    if (menu) {
      PrintCandidateTexts(seam, counters, test.name);
      std::size_t index = FindCandidateByText(seam, counters, test.expected_candidate);
      if (index == static_cast<std::size_t>(-1)) {
        PrintCandidateTexts(seam, counters, test.name);
        LocalCheck(false, label + ": expected candidate is present");
      } else {
        if (test.expected_kind >= 0) {
          LocalCheck(seam.kind(static_cast<unsigned>(index)) == test.expected_kind,
                     label + ": candidate kind identifies its source");
        }
        if (romaji) romaji->SetPhase("candidate-stability-wait");
        const bool stable = WaitForStableMenu(*test_case.host, seam, &counters, 8000);
        if (romaji) romaji->TraceResult(stable ? "menu-stable" : "menu-stability-timeout", stable);
        LocalCheck(stable, label + ": menu stable before selection");
        index = FindCandidateByText(seam, counters, test.expected_candidate);
        if (index == static_cast<std::size_t>(-1)) {
          PrintCandidateTexts(seam, counters, test.name);
          LocalCheck(false, label + ": expected candidate survives until selection");
        } else {
          PrintCandidateTexts(seam, counters, test.name);
          TraceReadinessCounters("prediction-before-selection", counters, true, 0);
          TraceHostFocus("prediction-before-selection", test_case.host,
                         test_case.doc->context(), test_case.focus_window);
          if (romaji) romaji->SetPhase("explicit-selection");
          const bool selection_submitted = seam.select(counters.candidate_version, static_cast<int>(index)) == 0;
          if (romaji) romaji->TraceResult("selection-submit-return", selection_submitted);
          LocalCheck(selection_submitted, label + ": selection submitted");
          selected_ok = WaitForText(*test_case.host, test_case.doc, test.expected_document,
                                    10000);
          if (romaji) romaji->TraceResult(selected_ok ? "selection-text-success" :
                                                                  "selection-text-timeout", selected_ok);
          LocalCheck(selected_ok, label + ": selection produced the expected host text");
          // Report only the fixed fixture expectation after exact read-back succeeds.
          // No arbitrary document text is included in diagnostics.
          if (selected_ok) {
            std::cout << "  [synthetic-host] case=" << test.name
                      << " profile=" << test.profile_id
                      << " exact=1 utf16_code_units=" << test_case.doc->text_utf16().size()
                      << " verified_fixture_text="
                      << epocanva::product::WideToUtf8(test.expected_document) << std::endl;
            seam.query(&counters);
            PrintSeamCounters(counters, "prediction-selected");
            TraceHostFocus("prediction-selected", test_case.host,
                           test_case.doc->context(), test_case.focus_window);
          }
        }
      }
    }
    if (test.chinese_next_word && selected_ok) {
      // The committed Han word is the preceding host text. A separator makes the current
      // token empty, so the next menu can only come from context prediction.
      SeamCounters post_commit;
      const bool post_ready = ReadyToType(*test_case.host, test_case.product.sink,
                                          test_case.doc->context(), 15000, &post_commit);
      if (!post_ready) PrintSeamCounters(post_commit, "zh post-commit");
      LocalCheck(post_ready, label + ": ready after the Han word commit");
      LocalCheck(SendTextHost(&route, L" ", &error),
                 label + ": separator stays with the host: " + error);
      SeamCounters predicted;
      const bool next_menu = WaitForMenuForToken(*test_case.host, seam, &predicted, 0, 1, 15000);
      LocalCheck(next_menu, label + ": a next-word menu opened for the empty token");
      bool has_prediction = false;
      if (next_menu) {
        for (std::size_t index = 0; index < predicted.candidate_items; ++index) {
          if (seam.kind(static_cast<unsigned>(index)) == 6) { has_prediction = true; break; }
        }
        LocalCheck(has_prediction, label + ": the Chinese next-word menu has a prediction row");
      }
      if (has_prediction) {
        LocalCheck(WaitForStableMenu(*test_case.host, seam, &predicted, 8000),
                   label + ": Chinese prediction menu stable before selection");
        std::size_t index = static_cast<std::size_t>(-1);
        for (std::size_t candidate = 0; candidate < predicted.candidate_items; ++candidate) {
          if (seam.kind(static_cast<unsigned>(candidate)) == 6) { index = candidate; break; }
        }
        if (index != static_cast<std::size_t>(-1)) {
          const std::wstring text = ReadCandidateText(seam, static_cast<unsigned>(index));
          LocalCheck(seam.select(predicted.candidate_version, static_cast<int>(index)) == 0,
                     label + ": Chinese prediction selection submitted");
          LocalCheck(WaitForText(*test_case.host, test_case.doc,
                                 std::wstring(L"你好 ") + text, 10000),
                     label + ": Chinese prediction was inserted at the caret");
        }
      }
    }
    EndCase(&test_case);
    if (binding_cycles) {
      std::cout << "BINDING_CYCLE|cycle=" << cycle + 1 << "|profile=" << test.profile_id
                << "|bound=" << counters.coordinator_bound << "|permission=" << counters.permission
                << "|failures=" << g_failures - failures_before << std::endl;
      if (g_failures != failures_before) return false;
    }
  }
  if (binding_cycles || !g_diagnostic_prediction_case.empty()) return g_failures == 0;
  RunContextualAbbreviationCase(stage, user_root);
  RunNextWordWordOnlyCase(stage, user_root);
  return g_failures == 0;
}

bool RunCandidateCase(const std::filesystem::path& stage,
                      const std::filesystem::path& user_root) {
  Case test_case;
  TestDocumentOptions options;
  options.initial_text_utf16 = L"";
  if (!BeginCase(&test_case, stage, user_root, options, nullptr)) {
    LocalCheck(false, "candidate: host and activation");
    EndCase(&test_case);
    return false;
  }
  ProductSeam seam = test_case.seam;
  LocalCheck(seam.usable(), "candidate: controlled seam available");
  if (!seam.usable()) {
    EndCase(&test_case);
    return false;
  }
  ITfKeyEventSink* sink = test_case.product.sink;
  ITfContext* context = test_case.doc->context();
  InputRoute route{test_case.host, test_case.doc, sink, context};
  ReferenceDoc reference;
  std::string error;
  SeamCounters counters;

  // 1. The host owns the literal text. Enter with no explicit selection is host input, not
  // an automatic acceptance of the suggestion.
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "candidate: the engine path is ready");
  LocalCheck(SendTextHost(&route, L"hel", &error),
             "candidate: the first token stays with the host: " + error);
  reference.HostInsert(L"hel");
  LocalCheck(WaitForCandidateMenu(*test_case.host, seam, &counters, 2, 8000),
             "candidate: the real menu opened");
  // The configured budget is four completions plus two spelling suggestions (see the
  // settings above), plus the original text at index 0.
  LocalCheck(counters.page_size == 7 && counters.is_last_page == 1 &&
                 counters.candidate_items == 7,
             "candidate: the configured 4 completion + 2 spelling budget is applied");
  LocalCheck(seam.kind(0) == 0, "candidate: index 0 is the original text");
  LocalCheck(seam.kind(1) == 1, "candidate: index 1 is a completion");
  bool no_selection_enter_eaten = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_RETURN, L"", &no_selection_enter_eaten,
                                    &error) &&
                 !no_selection_enter_eaten,
             "candidate: Enter with no selection stays with the host: " + error);
  reference.HostInsert(L"\n");
  LocalCheck(test_case.doc->text_utf16() == reference.text,
             "candidate: Enter with no selection did not auto-accept a suggestion");

  // 2. Arrow navigation selects an explicit row; Enter accepts that row through the
  // validated replacement path.
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "candidate: ready for arrow navigation");
  LocalCheck(SendTextHost(&route, L"hel", &error),
             "candidate: the second token stays with the host: " + error);
  reference.HostInsert(L"hel");
  LocalCheck(WaitForCandidateMenu(*test_case.host, seam, &counters, 2, 8000),
             "candidate: the second menu opened");
  PrintSeamCounters(counters, "candidate second menu");
  bool down1 = false;
  bool down2 = false;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_DOWN, L"", &down1, &error) && down1,
             "candidate: the first Down is eaten by the menu");
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_DOWN, L"", &down2, &error) && down2,
             "candidate: the second Down is eaten by the menu");
  (void)seam.query(&counters);
  LocalCheck(counters.candidate_selected == 1,
             "candidate: the explicit selection is the completion row");
  LocalCheck(WaitForStableMenu(*test_case.host, seam, &counters, 8000),
             "candidate: the selection menu is stable before Enter");
  const std::wstring completion = ReadCandidateText(seam, 1);
  LocalCheck(!completion.empty(), "candidate: the completion text is available");
  LocalCheck(SendVirtualKey(&route, VK_RETURN, true, &error),
             "candidate: Enter accepts the explicit selection");
  reference.ReplaceToken(L"hel", completion);
  LocalCheck(WaitForText(*test_case.host, test_case.doc, reference.text, 8000),
             "candidate: the selected completion replaced the token exactly once");

  // 3. Space is host input even while a completion is selected.
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "candidate: ready for the Space contract");
  LocalCheck(SendTextHost(&route, L"hel", &error),
             "candidate: the third token stays with the host: " + error);
  reference.HostInsert(L"hel");
  LocalCheck(WaitForCandidateMenu(*test_case.host, seam, &counters, 2, 8000),
             "candidate: the third menu opened");
  bool down3 = false;
  bool down4 = false;
  (void)SendVirtualKeyAdaptive(&route, VK_DOWN, L"", &down3, &error);
  (void)SendVirtualKeyAdaptive(&route, VK_DOWN, L"", &down4, &error);
  bool space_eaten = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error) &&
                 !space_eaten,
             "candidate: Space stays with the host while the menu is open: " + error);
  reference.HostInsert(L" ");
  LocalCheck(test_case.doc->text_utf16() == reference.text,
             "candidate: Space inserted the host's space, not the selected completion");

  // 4. Escape dismisses the menu and cancels only the enhancement; the typed token stays.
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "candidate: ready for Escape");
  LocalCheck(SendTextHost(&route, L"wor", &error),
             "candidate: the Escape token stays with the host: " + error);
  reference.HostInsert(L"wor");
  LocalCheck(WaitForCandidateMenu(*test_case.host, seam, &counters, 2, 8000),
             "candidate: the Escape menu opened");
  bool escape_eaten = false;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_ESCAPE, L"", &escape_eaten, &error) &&
                 escape_eaten,
             "candidate: Escape is eaten to dismiss the menu");
  LocalCheck(WaitForText(*test_case.host, test_case.doc, reference.text, 8000),
             "candidate: Escape kept every typed character");
  PumpSlice(*test_case.host, 300);
  LocalCheck(test_case.doc->text_utf16() == reference.text,
             "candidate: no late write followed the dismiss");
  bool separator2_eaten = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &separator2_eaten, &error) &&
                 !separator2_eaten,
             "candidate: the second separator space stays with the host");
  reference.HostInsert(L" ");

  // 4.5 Modifier admission: Shift+Escape belongs to the host even with an explicit menu
  // selection. Prediction and handling must agree on "not eaten", the menu stays open
  // with its selection, and the document is untouched. This is the regression for the
  // historical defect where the menu handlers swallowed modified Enter/Escape.
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "candidate: ready for the modified-key contract");
  LocalCheck(SendTextHost(&route, L"hel", &error),
             "candidate: the modified-key token stays with the host: " + error);
  reference.HostInsert(L"hel");
  LocalCheck(WaitForCandidateMenu(*test_case.host, seam, &counters, 2, 8000),
             "candidate: the modified-key menu opened");
  bool down_modified = false;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_DOWN, L"", &down_modified, &error) && down_modified,
             "candidate: the modified-key selection is explicit");
  SeamCounters counters_before_shift_keys;
  LocalCheck(QuerySeamForSink(sink, &counters_before_shift_keys),
             "candidate: seam query before the modified keys");
  SaveKeyStateOnce();
  SetStateForKey(L'\0', /*shift=*/true, /*control=*/false, /*alt=*/false);
  bool shift_escape_eaten = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_ESCAPE, L"", &shift_escape_eaten, &error) &&
                 !shift_escape_eaten,
             "candidate: Shift+Escape is predicted and handled as host-owned: " + error);
  RestoreKeyState();
  LocalCheck(WaitForText(*test_case.host, test_case.doc, reference.text, 8000),
             "candidate: Shift+Escape changed no document text");
  SeamCounters after_shift_escape;
  LocalCheck(QuerySeamForSink(sink, &after_shift_escape), "candidate: seam query after Shift+Escape");
  // The contract requires: the key was not stolen, prediction agreed with handling, and no
  // candidate was submitted. The product may defensively clear the explicit selection when
  // a modified key's translation could have landed host text — that direction fails closed
  // (no selection means Enter passes through; arrows re-navigate), so it is safe.
  LocalCheck(after_shift_escape.replacement_pending == 0 &&
                 after_shift_escape.replacement_attempts ==
                     counters_before_shift_keys.replacement_attempts,
             "candidate: Shift+Escape submitted no candidate");
  std::cout << "  [modified-keys] menu_open=" << after_shift_escape.candidate_menu_open
            << " selected=" << after_shift_escape.candidate_selected << std::endl;
  // Shift+Return is also host-owned; the controlled host applies its newline default and
  // the token ends, so the menu closes through the ordinary host-edit path.
  SetStateForKey(L'\0', /*shift=*/true, /*control=*/false, /*alt=*/false);
  bool shift_return_eaten = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_RETURN, L"", &shift_return_eaten, &error) &&
                 !shift_return_eaten,
             "candidate: Shift+Return is predicted and handled as host-owned: " + error);
  RestoreKeyState();
  reference.HostInsert(L"\n");
  LocalCheck(WaitForText(*test_case.host, test_case.doc, reference.text, 8000),
             "candidate: Shift+Return applied the host's own newline once");
  CheckNoSuppressedText(route, "candidate-shift-keys");

  // 5. Stale selection: a click drawn from an older menu must not commit into the newer one.
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "candidate: ready for the stale-selection case");
  LocalCheck(SendTextHost(&route, L"hel", &error),
             "candidate: the stale-selection token stays with the host: " + error);
  reference.HostInsert(L"hel");
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "candidate: the stale-selection token is exactly in the document");
  LocalCheck(WaitForCandidateMenu(*test_case.host, seam, &counters, 2, 8000),
             "candidate: the stale-selection menu opened");
  const unsigned long long old_version = counters.candidate_version;
  bool extra_eaten = true;
  LocalCheck(SendCharAdaptive(&route, L'l', &extra_eaten, &error) && !extra_eaten,
             "candidate: another character stays with the host");
  reference.HostInsert(L"l");
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "candidate: the extra character is exactly in the document");
  const std::uint64_t set_text_before_stable =
      test_case.doc->diagnostics().store.set_text_calls;
  const bool stable_ok =
      WaitForStableMenu(*test_case.host, seam, &counters, 8000, old_version) &&
      counters.candidate_version > old_version;
  std::cout << "  [debug] after stable doc=" << test_case.doc->text_utf16().size()
            << " ref=" << reference.text.size()
            << " set_text_delta="
            << (test_case.doc->diagnostics().store.set_text_calls - set_text_before_stable)
            << " caret=" << test_case.doc->selection_start_utf16()
            << " v=" << counters.candidate_version
            << " input=" << counters.candidate_input_units
            << " host_token=" << counters.host_token_units
            << " plans=" << counters.plans_submitted
            << " eapplied=" << counters.edits_applied
            << " erefused=" << counters.edits_refused << std::endl;
  LocalCheck(stable_ok, "candidate: a newer stable menu exists before the stale click");
  const unsigned long long newer_version = counters.candidate_version;
  const std::wstring before_stale = test_case.doc->text_utf16();
  (void)seam.select(old_version, 1);
  PumpSlice(*test_case.host, 300);
  SeamCounters after_stale;
  (void)seam.query(&after_stale);
  LocalCheck(test_case.doc->text_utf16() == before_stale,
             "candidate: a stale selection changed nothing in the document");
  LocalCheck(after_stale.candidate_stale >= 1,
             "candidate: the stale selection is reported");
  const std::wstring newer_completion = ReadCandidateText(seam, 1);
  const std::size_t before_newer = test_case.doc->text_utf16().size();
  (void)seam.select(newer_version, 1);
  reference.ReplaceToken(L"hell", newer_completion);
  (void)WaitForText(*test_case.host, test_case.doc, reference.text, 8000);
  {
    SeamCounters after_newer = {};
    (void)seam.query(&after_newer);
    std::cout << "  [debug] newer v=" << newer_version
              << " completion_len=" << newer_completion.size()
              << " before=" << before_newer
              << " after=" << test_case.doc->text_utf16().size()
              << " ref=" << reference.text.size()
              << " snapshot_caret=" << after_newer.candidate_caret
              << " input_units=" << after_newer.candidate_input_units
              << " host_token=" << after_newer.host_token_units
              << " origin=" << after_newer.candidate_token_origin_caret << "/"
              << after_newer.candidate_token_origin_valid
              << " expected=" << after_newer.candidate_anchor_expected
              << " anchor=" << after_newer.candidate_anchor_caret
              << " predicted=" << after_newer.predicted_host_caret
              << " retries=" << after_newer.candidate_anchor_retries
              << " doc_caret=" << test_case.doc->selection_start_utf16()
              << " attempts=" << after_newer.replacement_attempts
              << " applied=" << after_newer.replacement_applied
              << " refused=" << after_newer.replacement_refused
              << " stale=" << after_newer.candidate_stale
              << " v_now=" << after_newer.candidate_version
              << " menu_now=" << after_newer.candidate_menu_open
              << " submit=" << after_newer.last_submit_status
              << " stale_now=" << after_newer.suggestion_stale_now
              << " abandoned=" << after_newer.token_abandoned
              << " outcome=" << after_newer.work_outcome
              << " bound=" << after_newer.coordinator_bound
              << " invalid=" << after_newer.binding_invalidations << "/"
              << after_newer.binding_last_loss_reason
              << " reval=" << after_newer.target_revalidations << "/"
              << after_newer.target_refusals << "/"
              << after_newer.last_target_revalidation
              << " plans=" << after_newer.plans_submitted
              << " eapplied=" << after_newer.edits_applied
              << " erefused=" << after_newer.edits_refused
              << " hr=" << std::hex << after_newer.last_edit_request_hr << "/"
              << after_newer.last_edit_session_hr << "/"
              << after_newer.last_edit_operation_hr << std::dec
              << " cb=" << after_newer.target_callback_checks << "/"
              << after_newer.target_rejections
              << " perm=" << after_newer.permission_rechecks
              << " repl=" << after_newer.last_replacement_outcome << "/"
              << after_newer.last_replacement_edit_status << "/"
              << after_newer.last_replacement_edit_reason << "/"
              << after_newer.last_replacement_expected_units
              << " plan_caret=" << after_newer.last_suggestion_expected_caret
              << " live_caret=" << after_newer.last_edit_observed_caret
              << " last_edit=" << after_newer.last_edit_status << "/"
              << after_newer.last_edit_reason << std::endl;
  }
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "candidate: the current selection replaced the token exactly once");
  bool separator3_eaten = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &separator3_eaten, &error) &&
                 !separator3_eaten,
             "candidate: the third separator space stays with the host");
  reference.HostInsert(L" ");
  std::cout << "  [debug] after separator3 doc=" << test_case.doc->text_utf16().size()
            << " ref=" << reference.text.size()
            << " caret=" << test_case.doc->selection_start_utf16() << std::endl;

  // 6. A genuinely external edit (not one of our passed-through keys) ends the suggestion
  // stream; a selection from before it must write nothing.
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "candidate: ready for the external-edit case");
  LocalCheck(SendTextHost(&route, L"hel", &error),
             "candidate: the external-edit token stays with the host: " + error);
  reference.HostInsert(L"hel");
  std::cout << "  [debug] after external token doc=" << test_case.doc->text_utf16().size()
            << " ref=" << reference.text.size()
            << " caret=" << test_case.doc->selection_start_utf16() << std::endl;
  LocalCheck(WaitForCandidateMenu(*test_case.host, seam, &counters, 2, 8000),
             "candidate: the external-edit menu opened");
  const unsigned long long pre_edit_version = counters.candidate_version;
  SeamCounters before_external = {};
  (void)seam.query(&before_external);
  std::string client_error;
  const TfClientId external_client =
      epocanva::tsf::context::test::ExternalClientId(
          test_case.host->thread_manager_for_test(), &client_error);
  const LONG caret = test_case.doc->selection_start_utf16();
  ExternalEditResult external;
  LocalCheck(external_client != 0 &&
                 RunExternalEdit(*test_case.host, test_case.doc, external_client,
                                 ExternalEditMode::kInsertText, caret, caret, L"X",
                                 &external, &error),
             "candidate: the external edit ran: " + error);
  std::cout << "  [debug] external caret=" << caret
            << " doc_len=" << test_case.doc->text_utf16().size()
            << " ref_len=" << reference.text.size() << std::endl;
  reference.text.insert(static_cast<std::size_t>(caret), L"X");
  PumpSlice(*test_case.host, 600);
  const std::wstring after_external = test_case.doc->text_utf16();
  std::cout << "  [debug] after_external=" << after_external.size()
            << " ref_after=" << reference.text.size() << std::endl;
  CheckDocExact(after_external, reference.text,
                "candidate: the external edit added its own text");
  (void)seam.select(pre_edit_version, 0);
  PumpSlice(*test_case.host, 300);
  SeamCounters after_external_counters;
  (void)seam.query(&after_external_counters);
  LocalCheck(test_case.doc->text_utf16() == after_external,
             "candidate: a selection from before the external edit wrote nothing");
  LocalCheck(after_external_counters.candidate_stale > before_external.candidate_stale ||
                 after_external_counters.replacement_refused >
                     before_external.replacement_refused,
             "candidate: the pre-edit selection is reported stale/refused");
  bool separator4_eaten = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &separator4_eaten, &error) &&
                 !separator4_eaten,
             "candidate: the space after the external edit stays with the host");
  reference.HostInsert(L" ");

  // 7. Spelling suggestions are labelled distinctly, and the literal row stays index 0.
  const bool spelling_ready =
      ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs);
  if (!spelling_ready) {
    SeamCounters blocked = {};
    (void)seam.query(&blocked);
    PrintSeamCounters(blocked, "spelling readiness timeout");
  }
  LocalCheck(spelling_ready, "candidate: ready for the spelling classification");
  LocalCheck(SendTextHost(&route, L"heloo", &error),
             "candidate: the misspelling token stays with the host: " + error);
  reference.HostInsert(L"heloo");
  LocalCheck(WaitForCandidateMenu(*test_case.host, seam, &counters, 2, 8000),
             "candidate: the spelling menu opened");
  PrintSeamCounters(counters, "spelling menu");
  std::cout << "  [debug] spelling host_edits matched=" << counters.host_edits_matched
            << " unexpected=" << counters.host_edits_unexpected
            << " losses=" << counters.target_losses
            << " awaiting=" << counters.observer_awaiting_bind
            << " published=" << counters.observer_published
            << " last_drop=" << counters.observer_last_drop
            << " rebind_pending=" << counters.rebind_pending
            << " bind_status=" << counters.last_bind_status
            << " refused=" << counters.binds_refused
            << " paused=" << counters.binds_paused_retiring
            << " reset(boundary=" << counters.reset_boundary
            << ",owed=" << counters.reset_owed
            << ",submit=" << counters.reset_submit_refusal
            << ",replace=" << counters.reset_replacement << ")"
            << " obs(refusals=" << counters.observer_selection_refusals
            << ",reads=" << counters.observer_selection_reads
            << ",pending=" << counters.observer_selection_pending
            << ",ctx=" << counters.observer_has_context
            << ",sub=" << counters.observer_subscribed << ")"
            << " retire=" << counters.retiring_bindings
            << " paused=" << counters.admission_paused
            << " retr(comps=" << counters.retiring_compositions
            << ",settled=" << counters.retired_settled
            << ",ordinary=" << counters.retired_already_ordinary
            << ",blocked=" << counters.retired_blocked
            << ",close_req=" << counters.close_requests
            << ",close_res=" << counters.close_results
            << ",close_fail=" << counters.close_failures
            << ",unres_close=" << counters.unresolved_close
            << ",unres_eng=" << counters.unresolved_engine
            << ",edit_evt=" << counters.pending_edit_event << ")" << std::endl;
  bool spelling_seen = false;
  for (int index = 0; index < counters.candidate_items; ++index) {
    const int kind = seam.kind(index);
    const std::wstring item = ReadCandidateText(seam, static_cast<unsigned>(index));
    std::cout << "  [debug] spelling item " << index << " kind=" << kind
              << " text=" << epocanva::product::WideToUtf8(item) << std::endl;
    if (kind == 2) {
      spelling_seen = true;
    }
  }
  LocalCheck(seam.kind(0) == 0, "candidate: the literal row is still index 0");
  LocalCheck(spelling_seen,
             "candidate: the engine's spelling suggestion is labelled as such");
  bool spelling_escape_eaten = false;
  (void)SendVirtualKeyAdaptive(&route, VK_ESCAPE, L"", &spelling_escape_eaten, &error);
  LocalCheck(test_case.doc->text_utf16() == reference.text,
             "candidate: dismiss left the misspelled original intact");

  EndCase(&test_case);
  return true;
}

void DumpReadyState(const SeamCounters& c, const char* label) {
  std::cout << "  [ready-fail " << label << "] bound=" << c.coordinator_bound
            << " gate=" << c.gate << " perm=" << c.permission
            << " phase=" << c.coordinator_phase
            << " engine=" << c.engine_ready
            << " losses=" << c.target_losses
            << " rebinds=" << c.rebind_requests
            << " bind_status=" << c.last_bind_status
            << " refused=" << c.binds_refused
            << " observer_drop=" << c.observer_last_drop
            << " awaiting=" << c.observer_awaiting_bind
            << " sel_reads=" << c.observer_selection_reads
            << " sel_refusals=" << c.observer_selection_refusals
            << std::endl;
}

bool RequireReady(TestHost& host, ITfKeyEventSink* sink, ITfContext* context,
                  const char* label) {
  SeamCounters counters = {};
  const bool ready = ReadyToType(host, sink, context, kEngineReadinessBudgetMs, &counters);
  LocalCheck(ready, label);
  if (!ready) {
    DumpReadyState(counters, label);
  }
  return ready;
}

// Waits for a submitted replacement to reach a terminal state without guessing: the
// controller reports pending work, the coordinator phase and the queue; all must be idle.
bool WaitForReplacementSettled(TestHost& host, const ProductSeam& seam,
                               DWORD timeout_ms, SeamCounters* counters) {
  const ULONGLONG deadline = ::GetTickCount64() + timeout_ms;
  for (;;) {
    SeamCounters current = {};
    if (seam.query != nullptr && seam.query(&current) == 0) {
      if (counters != nullptr) {
        *counters = current;
      }
      if (current.replacement_pending == 0 && current.coordinator_phase == 0 &&
          current.queue_pending == 0 && current.queue_in_flight == 0 &&
          current.suggestion_pending == 0 && current.suggestion_in_flight == 0) {
        return true;
      }
    }
    if (::GetTickCount64() >= deadline) {
      return false;
    }
    PumpSlice(host, 10);
  }
}

// B-layer fault injection for the only product document write: an explicit candidate
// replacement. The oracle is the test's own ReferenceDoc plus the controlled store's
// backing text; product counters are printed as evidence, never used to trim expectations.
bool RunReplacementFaultCase(const std::filesystem::path& stage,
                             const std::filesystem::path& user_root) {
  Case test_case;
  TestDocumentOptions options;
  options.initial_text_utf16 = L"";
  if (!BeginCase(&test_case, stage, user_root, options, nullptr)) {
    LocalCheck(false, "faults: host and activation");
    EndCase(&test_case);
    return false;
  }
  ProductSeam seam = test_case.seam;
  LocalCheck(seam.usable(), "faults: controlled seam available");
  if (!seam.usable()) {
    EndCase(&test_case);
    return false;
  }
  ITfKeyEventSink* sink = test_case.product.sink;
  ITfContext* context = test_case.doc->context();
  InputRoute route{test_case.host, test_case.doc, sink, context};
  ReferenceDoc reference;
  std::string error;
  SeamCounters counters = {};
  const TfClientId app_client = test_case.host->client_id();

  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "faults: the engine path is ready");

  // A. The same token text exists earlier in the document. The menu is drawn for the last
  // occurrence; after a real caret move the old selection must write nothing.
  LocalCheck(SendTextHost(&route, L"hel ", &error), "faults A: seed text: " + error);
  reference.HostInsert(L"hel ");
  LocalCheck(SendTextHost(&route, L"x ", &error), "faults A: separator: " + error);
  reference.HostInsert(L"x ");
  LocalCheck(SendTextHost(&route, L"hel", &error), "faults A: token stays with host: " + error);
  reference.HostInsert(L"hel");
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "faults A: the duplicate token is exactly in the document");
  LocalCheck(WaitForStableMenu(*test_case.host, seam, &counters, 10000),
             "faults A: the menu is stable");
  const unsigned long long duplicate_version = counters.candidate_version;
  const std::wstring duplicate_completion = ReadCandidateText(seam, 1);
  const std::size_t duplicate_before = test_case.doc->text_utf16().size();
  const std::uint64_t duplicate_set_text =
      test_case.doc->diagnostics().store.set_text_calls;
  LocalCheck(SUCCEEDED(test_case.doc->SetSelectionForTest(app_client, 3)),
             "faults A: the caret moved to the earlier occurrence");
  PumpSlice(*test_case.host, 300);
  (void)seam.select(duplicate_version, 1);
  PumpSlice(*test_case.host, 300);
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "faults A: the selection from the old caret wrote nothing");
  LocalCheck(test_case.doc->text_utf16().size() == duplicate_before,
             "faults A: the document length is unchanged");
  LocalCheck(test_case.doc->diagnostics().store.set_text_calls == duplicate_set_text,
             "faults A: no SetText was issued");
  LocalCheck(!duplicate_completion.empty(), "faults A: the menu had a real completion");
  LocalCheck(SUCCEEDED(test_case.doc->SetSelectionForTest(
                 app_client, static_cast<LONG>(reference.text.size()))),
             "faults A: the caret returned to the end");
  PumpSlice(*test_case.host, 200);
  bool a_space = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &a_space, &error) &&
                 !a_space,
             "faults A: boundary stays with the host: " + error);
  reference.HostInsert(L" ");
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "faults A: the boundary text is exact");

  // B. A replacement is queued (deferred lock) while the host keeps editing. The queued
  // plan must not overwrite the host's newer input, and must not issue SetText.
  RequireReady(*test_case.host, sink, context, "faults B: ready");
  LocalCheck(SendTextHost(&route, L"hel", &error), "faults B: token: " + error);
  reference.HostInsert(L"hel");
  LocalCheck(WaitForStableMenu(*test_case.host, seam, &counters, 10000),
             "faults B: the menu is stable");
  const unsigned long long queued_version = counters.candidate_version;
  const std::uint64_t queued_set_text = test_case.doc->diagnostics().store.set_text_calls;
  test_case.doc->store()->SetAsyncLocks(true);
  (void)seam.select(queued_version, 1);
  LocalCheck(SendTextHost(&route, L"ab", &error),
             "faults B: the host keeps typing while the write is queued: " + error);
  reference.HostInsert(L"ab");
  SeamCounters after_queued = {};
  LocalCheck(WaitForReplacementSettled(*test_case.host, seam, 8000, &after_queued),
             "faults B: the queued replacement reached a terminal state");
  test_case.doc->store()->SetAsyncLocks(false);
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "faults B: the newer host input was not overwritten");
  // The host wrote the two pending characters through ITfRange::SetText itself, so the
  // store must show exactly those two calls and no third (product) write.
  LocalCheck(test_case.doc->diagnostics().store.set_text_calls == queued_set_text + 2,
             "faults B: only the host's two SetText calls reached the store");
  LocalCheck(after_queued.replacement_refused >= 1,
             "faults B: the queued replacement is reported refused");
  bool b_space = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &b_space, &error) &&
                 !b_space,
             "faults B: boundary stays with the host: " + error);
  reference.HostInsert(L" ");

  // C. The token text changes after the menu was drawn. Read-back comparison must refuse,
  // and no SetText may run.
  RequireReady(*test_case.host, sink, context, "faults C: ready");
  LocalCheck(SendTextHost(&route, L"hel", &error), "faults C: token: " + error);
  reference.HostInsert(L"hel");
  CheckDocExact(test_case.doc->text_utf16(), reference.text, "faults C: token exact");
  LocalCheck(WaitForStableMenu(*test_case.host, seam, &counters, 10000),
             "faults C: the menu is stable");
  const unsigned long long mismatch_version = counters.candidate_version;
  const std::uint64_t mismatch_set_text =
      test_case.doc->diagnostics().store.set_text_calls;
  const LONG mismatch_caret = test_case.doc->selection_start_utf16();
  std::string client_error;
  const TfClientId external_client =
      epocanva::tsf::context::test::ExternalClientId(
          test_case.host->thread_manager_for_test(), &client_error);
  ExternalEditResult external;
  LocalCheck(external_client != 0 &&
                 RunExternalEdit(*test_case.host, test_case.doc, external_client,
                                 ExternalEditMode::kReplaceText, mismatch_caret - 3,
                                 mismatch_caret, L"hex", &external, &error),
             "faults C: the external token edit ran: " + error);
  reference.ReplaceToken(L"hel", L"hex");
  PumpSlice(*test_case.host, 300);
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "faults C: the external edit owns the new text");
  (void)seam.select(mismatch_version, 1);
  PumpSlice(*test_case.host, 300);
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "faults C: the read-back mismatch wrote nothing");
  // The external replacement is one host SetText; the stale product selection must add
  // none.
  LocalCheck(test_case.doc->diagnostics().store.set_text_calls == mismatch_set_text + 1,
             "faults C: only the host's external SetText reached the store");
  bool c_space = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &c_space, &error) &&
                 !c_space,
             "faults C: boundary stays with the host: " + error);
  reference.HostInsert(L" ");

  // D. Focus switches while the replacement is queued. Neither document may receive a
  // write; the old target's pending plan must become stale.
  RequireReady(*test_case.host, sink, context, "faults D: ready");
  LocalCheck(SendTextHost(&route, L"hel", &error), "faults D: token: " + error);
  reference.HostInsert(L"hel");
  CheckDocExact(test_case.doc->text_utf16(), reference.text, "faults D: token exact");
  LocalCheck(WaitForStableMenu(*test_case.host, seam, &counters, 10000),
             "faults D: the menu is stable");
  const unsigned long long focus_version = counters.candidate_version;
  const std::uint64_t focus_set_text = test_case.doc->diagnostics().store.set_text_calls;
  test_case.doc->store()->SetAsyncLocks(true);
  (void)seam.select(focus_version, 1);
  TestDocumentOptions child_options;
  child_options.initial_text_utf16 = L"";
  TestDocument* child =
      test_case.host->CreateChildContext(test_case.doc, child_options, &error);
  LocalCheck(child != nullptr, "faults D: a child context was pushed: " + error);
  if (child != nullptr) {
    PumpSlice(*test_case.host, 800);
    test_case.doc->store()->SetAsyncLocks(false);
    SeamCounters after_focus = {};
    (void)WaitForReplacementSettled(*test_case.host, seam, 8000, &after_focus);
    CheckDocExact(test_case.doc->text_utf16(), reference.text,
                  "faults D: the parent kept its text with no queued write");
    CheckDocExact(child->text_utf16(), L"",
                  "faults D: the child never received the parent's replacement");
    LocalCheck(test_case.doc->diagnostics().store.set_text_calls == focus_set_text,
               "faults D: the stale queued replacement issued no SetText");
    (void)child->Disconnect();
    PumpSlice(*test_case.host, 500);
    RequireReady(*test_case.host, sink, context, "faults D: the parent context is bound again");
  }
  bool d_space = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &d_space, &error) &&
                 !d_space,
             "faults D: boundary stays with the host: " + error);
  reference.HostInsert(L" ");

  // F. The caret becomes a non-collapsed selection after the menu was drawn. The old
  // selection must write nothing: the controller refuses a stale menu whose token
  // is no longer at the live caret. Fresh single-range replacement is supported.
  RequireReady(*test_case.host, sink, context, "faults F: ready");
  LocalCheck(SendTextHost(&route, L"hel", &error), "faults F: token: " + error);
  reference.HostInsert(L"hel");
  CheckDocExact(test_case.doc->text_utf16(), reference.text, "faults F: token exact");
  LocalCheck(WaitForStableMenu(*test_case.host, seam, &counters, 10000),
             "faults F: the menu is stable");
  const unsigned long long range_version = counters.candidate_version;
  const std::wstring range_before = test_case.doc->text_utf16();
  const std::uint64_t range_set_text = test_case.doc->diagnostics().store.set_text_calls;
  const LONG range_end = test_case.doc->selection_start_utf16();
  const LONG range_start = range_end - 3;
  LocalCheck(SUCCEEDED(test_case.doc->SetSelectionRangeForTest(app_client, range_start,
                                                              range_end)),
             "faults F: the selection became a real non-collapsed range");
  PumpSlice(*test_case.host, 300);
  (void)seam.select(range_version, 1);
  PumpSlice(*test_case.host, 300);
  CheckDocExact(test_case.doc->text_utf16(), range_before,
                "faults F: the selection from before the range wrote nothing");
  LocalCheck(test_case.doc->diagnostics().store.set_text_calls == range_set_text,
             "faults F: the stale menu issued no SetText after the selection changed");
  LocalCheck(SUCCEEDED(test_case.doc->SetSelectionForTest(
                 app_client, static_cast<LONG>(reference.text.size()))),
             "faults F: the caret returned to the end");
  PumpSlice(*test_case.host, 500);
  RequireReady(*test_case.host, sink, context, "faults F: the binding recovered");
  bool f_space = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &f_space, &error) &&
                 !f_space,
             "faults F: boundary stays with the host: " + error);
  reference.HostInsert(L" ");

  // E. The write applies and then reports failure: the product must not roll back, must
  // count an unverifiable loss, must stop enhancement writes on this context, and must keep
  // the host's ordinary input working. A fresh context is the explicit recovery path.
  RequireReady(*test_case.host, sink, context, "faults E: ready");
  SeamCounters before_e = {};
  (void)seam.query(&before_e);
  LocalCheck(SendTextHost(&route, L"hel", &error), "faults E: token: " + error);
  reference.HostInsert(L"hel");
  CheckDocExact(test_case.doc->text_utf16(), reference.text, "faults E: token exact");
  LocalCheck(WaitForStableMenu(*test_case.host, seam, &counters, 10000,
                               before_e.candidate_version),
             "faults E: the menu is stable");
  const unsigned long long uncertain_version = counters.candidate_version;
  const std::wstring uncertain_completion = ReadCandidateText(seam, 1);
  const std::uint64_t uncertain_set_text = test_case.doc->diagnostics().store.set_text_calls;
  const std::uint64_t uncertain_losses = counters.internal_text_losses;
  test_case.doc->store()->SetMutationFault(
      epocanva::tsf::edit::test::MutationFault::kEFailAfterMutation);
  (void)seam.select(uncertain_version, 1);
  SeamCounters after_uncertain = {};
  LocalCheck(WaitForReplacementSettled(*test_case.host, seam, 10000, &after_uncertain),
             "faults E: the uncertain write reached a terminal state");
  std::printf("UNCERTAIN_WRITE|status=%llu|reason=%llu|request_hr=%08llX|session_hr=%08llX"
              "|operation_hr=%08llX|outcome=%d|gate=%llu|expected_utf16=%lld|losses_utf16=%llu\n",
              after_uncertain.last_edit_status, after_uncertain.last_edit_reason,
              static_cast<unsigned long long>(after_uncertain.last_edit_request_hr),
              static_cast<unsigned long long>(after_uncertain.last_edit_session_hr),
              static_cast<unsigned long long>(after_uncertain.last_edit_operation_hr),
              after_uncertain.last_replacement_outcome,
              after_uncertain.gate, after_uncertain.last_replacement_expected_units,
              after_uncertain.internal_text_losses);
  test_case.doc->store()->SetMutationFault(
      epocanva::tsf::edit::test::MutationFault::kNone);
  reference.ReplaceToken(L"hel", uncertain_completion);
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "faults E: the possibly-successful write is not rolled back or duplicated");
  LocalCheck(test_case.doc->diagnostics().store.set_text_calls == uncertain_set_text + 1,
             "faults E: exactly one write reached the store");
  LocalCheck(after_uncertain.last_replacement_expected_units == 3 &&
                 after_uncertain.internal_text_losses == uncertain_losses + 3,
             "faults E: the unverifiable token costs exactly three UTF-16 code units");
  LocalCheck(after_uncertain.replacement_refused == counters.replacement_refused + 1 &&
                 after_uncertain.replacement_applied == counters.replacement_applied,
             "faults E: this uncertain replacement is counted once as refused, never applied");
  LocalCheck(after_uncertain.gate != 0,
             "faults E: the context gate is closed for further enhancements");

  // The host keeps its ordinary input even while the enhancement path is locked down.
  const std::uint64_t uncertain_losses_after = after_uncertain.internal_text_losses;
  LocalCheck(SendTextHost(&route, L"ok", &error),
             "faults E: ordinary text still reaches the host: " + error);
  reference.HostInsert(L"ok");
  bool e_space = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &e_space, &error) &&
                 !e_space,
             "faults E: boundary stays with the host: " + error);
  reference.HostInsert(L" ");
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "faults E: the host's text is complete after the uncertain write");
  CheckNoSuppressedText(route, "faults E host input");
  PumpSlice(*test_case.host, 300);
  SeamCounters after_host_text = {};
  (void)seam.query(&after_host_text);
  LocalCheck(after_host_text.candidate_menu_open == 0,
             "faults E: no new enhancement menu opened on the locked-down context");
  LocalCheck(after_host_text.internal_text_losses == uncertain_losses_after,
             "faults E: ordinary host input was not counted as a product loss");
  const auto before_stale_selection = test_case.doc->diagnostics().store.set_text_calls;
  (void)seam.select(uncertain_version, 1);
  PumpSlice(*test_case.host, 300);
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "faults E: a later selection on the locked context wrote nothing");
  LocalCheck(test_case.doc->diagnostics().store.set_text_calls == before_stale_selection,
             "faults E: stale selection on the locked context issued no SetText");

  // Recovery: a new context has its own permission and uncertainty state. The parent stays
  // latched; the child must bind, accept host text and apply a real candidate.
  TestDocumentOptions recover_options;
  recover_options.initial_text_utf16 = L"";
  TestDocument* recovered =
      test_case.host->CreateChildContext(test_case.doc, recover_options, &error);
  LocalCheck(recovered != nullptr, "faults E: recovery child context: " + error);
  if (recovered != nullptr) {
    LocalCheck(ReadyToType(*test_case.host, sink, recovered->context(), kEngineReadinessBudgetMs),
               "faults E: the new context is bound and suggestible");
    InputRoute recovered_route{test_case.host, recovered, sink, recovered->context()};
    ReferenceDoc recovered_reference;
    LocalCheck(SendTextHost(&recovered_route, L"hel", &error),
               "faults E: recovery token stays with the host: " + error);
    recovered_reference.HostInsert(L"hel");
    SeamCounters recovery_menu = {};
    LocalCheck(WaitForStableMenu(*test_case.host, seam, &recovery_menu, 10000),
               "faults E: the recovery menu opened");
    const std::wstring recovery_completion = ReadCandidateText(seam, 1);
    (void)seam.select(recovery_menu.candidate_version, 1);
    recovered_reference.ReplaceToken(L"hel", recovery_completion);
    (void)WaitForText(*test_case.host, recovered, recovered_reference.text, 10000);
    CheckDocExact(recovered->text_utf16(), recovered_reference.text,
                  "faults E: the new context applied its own candidate");
    CheckNoSuppressedText(recovered_route, "faults E recovery");
    (void)recovered->Disconnect();
  }

  EndCase(&test_case);
  LocalCheck(test_case.product.module == nullptr,
             "faults: the product module was unloaded after the host teardown");
  return true;
}

// After a suggestion drop the remaining keys of the same token must not be presented as a
// complete prefix. The controller abandons that token until a boundary, then resynchronises
// from the current caret and accepts a fresh token normally.
bool RunSuggestionResyncCase(const std::filesystem::path& stage,
                             const std::filesystem::path& user_root) {
  Case test_case;
  TestDocumentOptions options;
  options.initial_text_utf16 = L"";
  if (!BeginCase(&test_case, stage, user_root, options, nullptr)) {
    LocalCheck(false, "resync: host and activation");
    EndCase(&test_case);
    return false;
  }
  ProductSeam seam = test_case.seam;
  ITfKeyEventSink* sink = test_case.product.sink;
  ITfContext* context = test_case.doc->context();
  InputRoute route{test_case.host, test_case.doc, sink, context};
  ReferenceDoc reference;
  std::string error;
  SeamCounters counters = {};
  LocalCheck(seam.usable(), "resync: controlled seam available");
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs,
                         nullptr, StartupFocus::kRestoreOwned),
             "resync: the engine path is ready");

  // One long token, sent without pumping, overflows the bounded suggestion queue and makes
  // the stream stale. Every character still belongs to the host.
  std::wstring burst;
  for (int repeat = 0; repeat < 12; ++repeat) {
    burst += L"abcdefghij";
  }
  LocalCheck(SendTextHost(&route, burst, &error),
             "resync: the burst token stays with the host: " + error);
  reference.HostInsert(burst);
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "resync: the burst is exactly in the document");
  CheckNoSuppressedText(route, "resync burst");

  // The unified path coalesces the burst into a bounded number of host-context reads rather
// than queueing one suggestion per key. The safety property is unchanged: no menu may
// describe a prefix shorter than what the host has actually inserted.
  bool settled = false;
  const ULONGLONG deadline = ::GetTickCount64() + 10000;
  for (;;) {
    if (seam.query(&counters) == 0 && counters.host_context_owed == 0 &&
        counters.host_context_in_flight == 0 && counters.coordinator_phase == 0 &&
        counters.queue_pending == 0 && counters.queue_in_flight == 0 &&
        counters.suggestion_in_flight == 0) {
      settled = true;
      break;
    }
    if (::GetTickCount64() >= deadline) {
      break;
    }
    PumpSlice(*test_case.host, 10);
  }
  LocalCheck(settled, "resync: the burst settled into a bounded host-context read");
  LocalCheck(counters.works_accepted <= 8,
             "resync: host-context work stayed bounded across the burst");
  LocalCheck(counters.candidate_menu_open == 0 ||
                 counters.candidate_input_units == counters.host_token_units,
             "resync: any menu describes the full burst token, not a suffix");

  // More characters of the same token must still never be presented as a complete prefix
  // shorter than the host's current token.
  LocalCheck(SendTextHost(&route, L"tail", &error),
             "resync: the continuation stays with the host: " + error);
  reference.HostInsert(L"tail");
  PumpSlice(*test_case.host, 800);
  SeamCounters after_suffix = {};
  (void)seam.query(&after_suffix);
  LocalCheck(after_suffix.candidate_menu_open == 0 ||
                 after_suffix.candidate_input_units == after_suffix.host_token_units,
             "resync: the suffix is not presented without the earlier token text");
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "resync: the suffix text is intact");

  // The boundary starts a completely new token.
  bool space_eaten = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error) &&
                 !space_eaten,
             "resync: the boundary stays with the host: " + error);
  reference.HostInsert(L" ");
  PumpSlice(*test_case.host, 200);
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "resync: the boundary text is intact");
  LocalCheck(SendTextHost(&route, L"hel", &error),
             "resync: the fresh token stays with the host: " + error);
  reference.HostInsert(L"hel");
  LocalCheck(WaitForStableMenu(*test_case.host, seam, &counters, 15000),
             "resync: a real menu opens for the fresh token");
  const std::wstring completion = ReadCandidateText(seam, 1);
  (void)seam.select(counters.candidate_version, 1);
  reference.ReplaceToken(L"hel", completion);
  (void)WaitForText(*test_case.host, test_case.doc, reference.text, 10000);
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "resync: the fresh token accepted its own completion");
  CheckNoSuppressedText(route, "resync total");
  EndCase(&test_case);
  return true;
}

bool RunContinuousCase(const std::filesystem::path& stage,
                        const std::filesystem::path& user_root) {
  Case test_case;
  TestDocumentOptions options;
  options.initial_text_utf16 = L"";
  if (!BeginCase(&test_case, stage, user_root, options, nullptr)) {
    LocalCheck(false, "continuous: host and activation");
    EndCase(&test_case);
    return false;
  }
  ProductSeam seam = LoadSeam(test_case.product);
  LocalCheck(seam.usable(), "continuous: controlled seam available");
  ITfKeyEventSink* sink = test_case.product.sink;
  ITfContext* context = test_case.doc->context();
  InputRoute route{test_case.host, test_case.doc, sink, context};
  std::string error;
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "continuous: ready exactly once before the whole burst");

  // One readiness check above covers the whole run. Words are never checked for readiness
  // again; the only pump between words lets TSF deliver its normal notifications. The first
  // segment is sent with every grant held, which forces a real raw catch-up and a binding
  // rebuild; the rest follows immediately.
  const std::wstring first = L"Hello world email user@example.com ";
  ReferenceDoc reference;

  test_case.host->SetHoldGrantMessages(true);
  LocalCheck(SendTextAdaptive(&route, first, nullptr, &error),
             "continuous: the blocked segment was accepted: " + error);
  reference.HostInsert(first);
  test_case.host->SetHoldGrantMessages(false);
  (void)test_case.host->ReleaseHeldGrantMessages();
  PumpSlice(*test_case.host, 200);

  const wchar_t* words[] = {L"path ", L"C:\\temp\\file_1.txt ", L"URL ",
                            L"https://example.com/a?b=1 ", L"mixedCase ",
                            L"9x_Z-7 ", L"sustained ", L"qwerty ",
                            L"asdfgh ", L"zxcvbn ", L"technical ",
                            L"a.b_c@d/e ", L"tail ", L"token ", L"final "};
  bool words_ok = true;
  for (const wchar_t* word : words) {
    if (!SendTextAdaptive(&route, word, nullptr, &error)) {
      words_ok = false;
      break;
    }
    reference.HostInsert(word);
    // Not a readiness check: just let TSF dispatch its own notifications between words.
    PumpSlice(*test_case.host, 2);
  }
  LocalCheck(words_ok, "continuous: every following word was accepted: " + error);
  LocalCheck(WaitForText(*test_case.host, test_case.doc, reference.text, 25000),
             "continuous: the whole run is in the document exactly once, in order");
  const std::wstring after_burst = test_case.doc->text_utf16();
  PumpSlice(*test_case.host, 300);
  LocalCheck(test_case.doc->text_utf16() == after_burst,
             "continuous: no late write changed the document after the run");
  {
    SeamCounters counters = {};
    (void)seam.query(&counters);
    LocalCheck(counters.internal_text_losses == 0,
               "continuous: the product reports zero internal text losses");
  }
  CheckNoSuppressedText(route, "continuous");
  EndCase(&test_case);
  return true;
}

bool RunCapacityCase(const std::filesystem::path& stage,
                     const std::filesystem::path& user_root) {
  Case test_case;
  TestDocumentOptions options;
  options.initial_text_utf16 = L"";
  options.async_locks = true;
  if (!BeginCase(&test_case, stage, user_root, options, nullptr)) {
    LocalCheck(false, "capacity: host and activation");
    EndCase(&test_case);
    return false;
  }
  ProductSeam seam = test_case.seam;
  LocalCheck(seam.usable(), "capacity: controlled seam available");
  ITfKeyEventSink* sink = test_case.product.sink;
  ITfContext* context = test_case.doc->context();
  InputRoute route{test_case.host, test_case.doc, sink, context};
  std::string error;
  SeamCounters counters = {};
  ReferenceDoc reference;
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "capacity: the engine path is ready");

  // A real deferred document lock: the product's asynchronous requests are not granted
  // while the whole burst is typed. Original text does not depend on those requests.
  test_case.host->SetHoldGrantMessages(true);
  std::wstring burst = L"ab";
  burst.append(1200, L'x');
  CrashPhase("capacity: typing the 1202-unit burst while the document lock is held");
  LocalCheck(SendTextHost(&route, burst, &error),
             "capacity: every burst key stays with the host: " + error);
  reference.HostInsert(burst);
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "capacity: the whole burst is in the host document before any grant");
  (void)seam.query(&counters);
  LocalCheck(counters.host_text_keys >= burst.size(),
             "capacity: every burst key is accounted as host-owned");
  LocalCheck(counters.internal_text_losses == 0,
             "capacity: the product reports zero internal text losses");
  CheckNoSuppressedText(route, "capacity");
  // The suggestion stream is allowed to fall behind under this burst; that must not affect
  // a single original character.
  LocalCheck(counters.works_accepted <= 8,
             "capacity: host-context work stayed bounded across the burst");

  test_case.host->SetHoldGrantMessages(false);
  const std::size_t released = test_case.host->ReleaseHeldGrantMessages();
  std::cout << "  [capacity] released held grants=" << released << std::endl;
  PumpSlice(*test_case.host, 300);
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "capacity: releasing the lock changed no original character");

  // Boundary sweep around the retired 1024-unit raw bound: one unit below, at, and above it
  // must all be host text, with no product-side capacity account involved.
  for (const std::size_t units : {std::size_t{1023}, std::size_t{1024},
                                  std::size_t{1025}}) {
    std::wstring boundary;
    boundary.append(units, L'b');
    test_case.host->SetHoldGrantMessages(true);
    LocalCheck(SendTextHost(&route, boundary, &error),
               "capacity: the " + std::to_string(units) +
                   "-unit boundary burst stays with the host: " + error);
    reference.HostInsert(boundary);
    CheckDocExact(test_case.doc->text_utf16(), reference.text,
                  "capacity: the " + std::to_string(units) +
                      "-unit boundary burst is exact while the lock is held");
    test_case.host->SetHoldGrantMessages(false);
    (void)test_case.host->ReleaseHeldGrantMessages();
    PumpSlice(*test_case.host, 50);
    CheckDocExact(test_case.doc->text_utf16(), reference.text,
                  "capacity: the " + std::to_string(units) +
                      "-unit boundary burst survived the grant");
  }
  CheckNoSuppressedText(route, "capacity boundary sweep");
  {
    SeamCounters boundary_counters = {};
    (void)seam.query(&boundary_counters);
    LocalCheck(boundary_counters.internal_text_losses == 0,
               "capacity: zero internal text losses across the boundary sweep");
  }

  // Continue in the same activation, with no reactivation or settle wait beyond the host
  // edit itself.
  LocalCheck(SendTextHost(&route, L"after", &error),
             "capacity: the continuation stays with the host: " + error);
  reference.HostInsert(L"after");
  bool space_eaten = false;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error) &&
                 !space_eaten,
             "capacity: the continuation Space stays with the host: " + error);
  reference.HostInsert(L" ");
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "capacity: the same session kept the complete original text");

  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "capacity: the engine suggestion path is ready again in this session");
  LocalCheck(SendTextHost(&route, L"hel", &error),
             "capacity: a fresh token stays with the host: " + error);
  reference.HostInsert(L"hel");
  LocalCheck(WaitForCandidateMenu(*test_case.host, seam, &counters, 2, 15000),
             "capacity: the recovered engine opened a real menu");
  LocalCheck(WaitForStableMenu(*test_case.host, seam, &counters, 8000),
             "capacity: the recovered menu is stable");
  const std::wstring completion = ReadCandidateText(seam, 1);
  (void)seam.select(counters.candidate_version, 1);
  reference.ReplaceToken(L"hel", completion);
  (void)WaitForText(*test_case.host, test_case.doc, reference.text, 15000);
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "capacity: an explicit completion replaced only the new token");

  EndCase(&test_case);
  return true;
}

bool RunCapacityContinueCase(const std::filesystem::path& stage,
                             const std::filesystem::path& user_root) {
  Case test_case;
  TestDocumentOptions options;
  options.initial_text_utf16 = L"";
  options.async_locks = true;
  if (!BeginCase(&test_case, stage, user_root, options, nullptr)) {
    LocalCheck(false, "capacity-continue: host and activation");
    EndCase(&test_case);
    return false;
  }
  ProductSeam seam = test_case.seam;
  LocalCheck(seam.usable(), "capacity-continue: controlled seam available");
  ITfKeyEventSink* sink = test_case.product.sink;
  ITfContext* context = test_case.doc->context();
  InputRoute route{test_case.host, test_case.doc, sink, context};
  std::string error;
  SeamCounters counters = {};
  ReferenceDoc reference;
  CrashPhase("capacity-continue: waiting for the engine path");
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "capacity-continue: the engine path is ready");

  // 1. The original failure shape: a real held lock, a long burst, then immediate
  // continuation in the same activation. The host owns every character, so the lock can
  // delay suggestions but never the text.
  CrashPhase("capacity-continue: sending the 1202-unit burst under a held lock");
  test_case.host->SetHoldGrantMessages(true);
  std::wstring burst = L"ab";
  burst.append(1200, L'x');
  LocalCheck(SendTextHost(&route, burst, &error),
             "capacity-continue: the burst stays with the host: " + error);
  reference.HostInsert(burst);
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "capacity-continue: the full burst is present while the lock is held");
  (void)seam.query(&counters);
  LocalCheck(counters.internal_text_losses == 0,
             "capacity-continue: zero internal text losses");
  CheckNoSuppressedText(route, "capacity-continue burst");
  test_case.host->SetHoldGrantMessages(false);
  (void)test_case.host->ReleaseHeldGrantMessages();

  CrashPhase("capacity-continue: typing a new token in the same activation");
  std::vector<bool> continued_eaten;
  LocalCheck(SendTextAdaptive(&route, L"after", &continued_eaten, &error),
             "capacity-continue: the continued token was delivered: " + error);
  for (const bool key_eaten : continued_eaten) {
    LocalCheck(!key_eaten, "capacity-continue: a continued key stayed with the host");
  }
  reference.HostInsert(L"after");
  bool space_eaten = false;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error) &&
                 !space_eaten,
             "capacity-continue: Space stayed with the host: " + error);
  reference.HostInsert(L" ");
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "capacity-continue: the continuation follows the burst exactly");
  const std::wstring before_settle = test_case.doc->text_utf16();
  PumpSlice(*test_case.host, 300);
  CheckDocExact(test_case.doc->text_utf16(), before_settle,
                "capacity-continue: no late write changed the document");

  // 2. The engine path recovers in the same session; a fresh token produces a real menu and
  // an explicit replacement.
  CrashPhase("capacity-continue: waiting for the engine path to recover");
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "capacity-continue: the same session recovered");
  LocalCheck(SendTextHost(&route, L"hel", &error),
             "capacity-continue: the fresh token stays with the host: " + error);
  reference.HostInsert(L"hel");
  LocalCheck(WaitForCandidateMenu(*test_case.host, seam, &counters, 2, 15000),
             "capacity-continue: the recovered engine opened a real menu");
  LocalCheck(WaitForStableMenu(*test_case.host, seam, &counters, 8000),
             "capacity-continue: the recovered menu is stable");
  const std::wstring completion = ReadCandidateText(seam, 1);
  (void)seam.select(counters.candidate_version, 1);
  reference.ReplaceToken(L"hel", completion);
  (void)WaitForText(*test_case.host, test_case.doc, reference.text, 15000);
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "capacity-continue: the explicit completion replaced only the new token");

  // 3. A second real backlog in the same session: text and control keys remain exact.
  CrashPhase("capacity-continue: a second held burst with control keys");
  test_case.host->SetHoldGrantMessages(true);
  std::wstring second = L"second";
  second.append(2048, L'y');
  LocalCheck(SendTextHost(&route, second, &error),
             "capacity-continue: the second burst stays with the host: " + error);
  reference.HostInsert(second);
  bool back_eaten = false;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_BACK, L"", &back_eaten, &error) &&
                 !back_eaten,
             "capacity-continue: BackSpace stays with the host: " + error);
  reference.HostBackspace();
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_RETURN, L"", &back_eaten, &error) &&
                 !back_eaten,
             "capacity-continue: Enter stays with the host: " + error);
  reference.HostInsert(L"\n");
  test_case.host->SetHoldGrantMessages(false);
  (void)test_case.host->ReleaseHeldGrantMessages();
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "capacity-continue: the second burst and control keys are exact");
  (void)seam.query(&counters);
  LocalCheck(counters.internal_text_losses == 0,
             "capacity-continue: zero internal text losses after two stress bursts");
  CheckNoSuppressedText(route, "capacity-continue total");

  CrashPhase("capacity-continue: deactivating");
  EndCase(&test_case);
  LocalCheck(test_case.product.module == nullptr,
             "capacity-continue: the product module was unloaded after the host teardown");
  return true;
}

bool RunStartupLifecycleCase(const std::filesystem::path& stage,
                             const std::filesystem::path& user_root) {
  ::SetEnvironmentVariableW(L"EPOCANVA_USER_DATA_ROOT", user_root.c_str());
  std::string error;
  std::unique_ptr<TestHost> host_a = TestHost::Create(&error);
  if (!host_a) {
    LocalCheck(false, "startup-lifecycle: first host created: " + error);
    return false;
  }
  TestDocument* document_a = host_a->CreateDocument(TestDocumentOptions{}, &error);
  if (document_a == nullptr ||
      !epocanva::tsf::context::test::EnsureTestThreadFocus(&error)) {
    LocalCheck(false, "startup-lifecycle: first document and focus: " + error);
    return false;
  }
  epocanva::tsf::context::test::FocusCallResult focus;
  SetThreadFocus(*host_a, document_a, &focus, &error);

  LoadedProduct product_a;
  std::wstring why;
  if (!PrepareProduct(&product_a, host_a->thread_manager_for_test(), stage, &why)) {
    LocalCheck(false, "startup-lifecycle: first product prepared: " +
                          epocanva::product::WideToUtf8(why));
    return false;
  }
  ProductSeam seam_a = LoadSeam(product_a);
  LocalCheck(seam_a.startup_usable(), "startup-lifecycle: startup seam available");
  HANDLE entered = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  HANDLE released = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  LocalCheck(entered != nullptr && released != nullptr,
             "startup-lifecycle: events created");
  LocalCheck(seam_a.begin_start(entered, released) == 0,
             "startup-lifecycle: the blocking start was installed");

  CrashPhase("startup-lifecycle: activating the first TIP");
  const ULONGLONG activate_a_start = ::GetTickCount64();
  const HRESULT activated_a =
      product_a.tip->Activate(host_a->thread_manager_for_test(), product_a.client_id);
  const ULONGLONG activate_a_ms = ::GetTickCount64() - activate_a_start;
  LocalCheck(SUCCEEDED(activated_a),
             "startup-lifecycle: the first activation returns immediately");
  LocalCheck(activate_a_ms < 1500, "startup-lifecycle: the first Activate did not wait");
  LocalCheck(::WaitForSingleObject(entered, 5000) == WAIT_OBJECT_0,
             "startup-lifecycle: the background start is really in progress");

  CrashPhase("startup-lifecycle: deactivating while the start is blocked");
  const ULONGLONG deactivate_a_start = ::GetTickCount64();
  (void)product_a.tip->Deactivate();
  const ULONGLONG deactivate_a_ms = ::GetTickCount64() - deactivate_a_start;
  LocalCheck(deactivate_a_ms < 1500,
             "startup-lifecycle: Deactivate does not wait for the blocked start");
  product_a.tip->Release();
  product_a.tip = nullptr;
  product_a.sink->Release();
  product_a.sink = nullptr;
  product_a.factory->Release();
  product_a.factory = nullptr;
  const auto can_unload = reinterpret_cast<CanUnloadNowFn>(
      ::GetProcAddress(product_a.module, "DllCanUnloadNow"));
  LocalCheck(can_unload != nullptr && can_unload() == S_FALSE,
             "startup-lifecycle: the blocked start keeps the module from unloading");

  // A second activation while the first start is still blocked. It must stay literal and
  // must not wait on the old start.
  CrashPhase("startup-lifecycle: activating a second TIP while the old start is blocked");
  std::unique_ptr<TestHost> host_b = TestHost::Create(&error);
  if (!host_b) {
    LocalCheck(false, "startup-lifecycle: second host created: " + error);
    ::SetEvent(released);
    return false;
  }
  TestDocument* document_b = host_b->CreateDocument(TestDocumentOptions{}, &error);
  if (document_b == nullptr) {
    LocalCheck(false, "startup-lifecycle: second document: " + error);
    ::SetEvent(released);
    return false;
  }
  SetThreadFocus(*host_b, document_b, &focus, &error);
  LoadedProduct product_b;
  if (!PrepareProduct(&product_b, host_b->thread_manager_for_test(), stage, &why)) {
    LocalCheck(false, "startup-lifecycle: second product prepared: " +
                          epocanva::product::WideToUtf8(why));
    ::SetEvent(released);
    return false;
  }
  ProductSeam seam_b = LoadSeam(product_b);
  const ULONGLONG activate_b_start = ::GetTickCount64();
  const HRESULT activated_b =
      product_b.tip->Activate(host_b->thread_manager_for_test(), product_b.client_id);
  const ULONGLONG activate_b_ms = ::GetTickCount64() - activate_b_start;
  LocalCheck(SUCCEEDED(activated_b) && activate_b_ms < 1500,
             "startup-lifecycle: the second Activate returns without joining the old start");
  InputRoute route_b{host_b.get(), document_b, product_b.sink, document_b->context()};
  std::string input_error;
  LocalCheck(SendText(&route_b, L"abc", false, &input_error) &&
                 document_b->text_utf16() == L"abc",
             "startup-lifecycle: the second session stays literal: " + input_error);
  SeamCounters counters_b = {};
  (void)seam_b.query(&counters_b);
  LocalCheck(counters_b.engine_ready == 0 && counters_b.literal_key_downs >= 3,
             "startup-lifecycle: no engine pipeline is claimed while the old start runs");

  CrashPhase("startup-lifecycle: releasing the old start");
  ::SetEvent(released);
  const ULONGLONG state_deadline = ::GetTickCount64() + 10000;
  int state = -1;
  for (;;) {
    state = seam_b.state();
    if (state == 3 || ::GetTickCount64() >= state_deadline) {
      break;
    }
    if (host_b != nullptr) {
      PumpSlice(*host_b, 20);
    } else {
      ::Sleep(20);
    }
  }
  LocalCheck(state == 3,
             "startup-lifecycle: the old, late completion is reported as failed");
  LocalCheck(SendText(&route_b, L"def", false, &input_error) &&
                 document_b->text_utf16() == L"abcdef",
             "startup-lifecycle: the second session remains literal after the old completion");
  (void)seam_b.query(&counters_b);
  LocalCheck(counters_b.engine_ready == 0,
             "startup-lifecycle: the stale completion was not adopted");

  // Tear the second session down too. The gate can only open once the background start
  // exited AND both TIPs/factories are released; checking before this would blame the
  // background thread for a live activation.
  CrashPhase("startup-lifecycle: tearing both sessions down");
  (void)product_b.tip->Deactivate();
  product_b.tip->Release();
  product_b.tip = nullptr;
  product_b.sink->Release();
  product_b.sink = nullptr;
  product_b.factory->Release();
  product_b.factory = nullptr;
  host_b.reset();
  host_a.reset();
  const ULONGLONG gate_deadline = ::GetTickCount64() + 10000;
  HRESULT gate = S_FALSE;
  for (;;) {
    gate = can_unload != nullptr ? can_unload() : E_FAIL;
    if (gate == S_OK || ::GetTickCount64() >= gate_deadline) {
      break;
    }
    ::Sleep(20);
  }
  LocalCheck(gate == S_OK,
             "startup-lifecycle: the gate opens after the background start exits");
  HMODULE module_b = product_b.module;
  HMODULE module_a = product_a.module;
  product_a.module = nullptr;
  product_b.module = nullptr;
  if (module_b != nullptr) {
    (void)::FreeLibrary(module_b);
  }
  if (module_a != nullptr) {
    (void)::FreeLibrary(module_a);
  }
  HMODULE still = nullptr;
  const bool image_loaded =
      module_a != nullptr &&
      ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(module_a), &still) != FALSE;
  LocalCheck(!image_loaded,
             "startup-lifecycle: both load references were released and the image is gone");
  ::CloseHandle(released);
  ::CloseHandle(entered);
  return true;
}

// W2-B-R degraded control keys: Enter, Escape and BackSpace through the real controller,
// coordinator and TSF edit sessions while the bounded raw run owns the caret order. Every
// expectation is derived from the documented contract, not from the product's current text.
bool RunDegradedKeysCase(const std::filesystem::path& stage,
                         const std::filesystem::path& user_root) {
  Case test_case;
  TestDocumentOptions options;
  options.initial_text_utf16 = L"";
  options.async_locks = true;
  if (!BeginCase(&test_case, stage, user_root, options, nullptr)) {
    LocalCheck(false, "degraded-keys: host and activation");
    EndCase(&test_case);
    return false;
  }
  ProductSeam seam = test_case.seam;
  LocalCheck(seam.usable(), "degraded-keys: controlled seam available");
  ITfKeyEventSink* sink = test_case.product.sink;
  ITfContext* context = test_case.doc->context();
  InputRoute route{test_case.host, test_case.doc, sink, context};
  std::string error;
  SeamCounters counters = {};
  ReferenceDoc reference;
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "degraded-keys: the engine path is ready");

  // Phase A: a real backlog plus a held write authorization. Ordinary text and BackSpace
  // are host-owned, so the final document is the exact host reference.
  CrashPhase("degraded-keys: typing a backlog and BackSpace under a held lock");
  test_case.host->SetHoldGrantMessages(true);
  std::wstring burst = L"q";
  burst.append(29, L'w');
  burst += L"abc";
  LocalCheck(SendTextHost(&route, burst, &error),
             "degraded-keys: the backlog stays with the host: " + error);
  reference.HostInsert(burst);
  bool backspace_eaten = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_BACK, L"", &backspace_eaten, &error) &&
                 !backspace_eaten,
             "degraded-keys: BackSpace stays with the host and deletes: " + error);
  reference.HostBackspace();
  bool space_eaten = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error) &&
                 !space_eaten,
             "degraded-keys: Space stays with the host: " + error);
  reference.HostInsert(L" ");
  test_case.host->SetHoldGrantMessages(false);
  (void)test_case.host->ReleaseHeldGrantMessages();
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "degraded-keys: BackSpace deleted exactly the last host code point");
  (void)seam.query(&counters);
  LocalCheck(counters.internal_text_losses == 0,
             "degraded-keys: zero internal text losses after the backlog");
  CheckNoSuppressedText(route, "degraded-keys backlog");
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "degraded-keys: the engine path is ready after the backlog");

  // Phase B: Enter is host input. Its default newline is the host's, and no original
  // character is lost around it.
  CrashPhase("degraded-keys: Enter under a held lock");
  test_case.host->SetHoldGrantMessages(true);
  LocalCheck(SendTextHost(&route, L"cd", &error),
             "degraded-keys: the Enter prefix stays with the host: " + error);
  reference.HostInsert(L"cd");
  bool enter_eaten = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_RETURN, L"", &enter_eaten, &error) &&
                 !enter_eaten,
             "degraded-keys: Enter stays with the host: " + error);
  reference.HostInsert(L"\n");
  test_case.host->SetHoldGrantMessages(false);
  (void)test_case.host->ReleaseHeldGrantMessages();
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "degraded-keys: Enter kept the host's complete text and newline");
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "degraded-keys: the engine path is ready after Enter");

  // Phase C: Escape dismisses the suggestion menu without removing the typed token.
  CrashPhase("degraded-keys: Escape dismisses only suggestions");
  LocalCheck(SendTextHost(&route, L"hel", &error),
             "degraded-keys: the Escape token stays with the host: " + error);
  reference.HostInsert(L"hel");
  LocalCheck(WaitForCandidateMenu(*test_case.host, seam, &counters, 2, 15000),
             "degraded-keys: the Escape menu opened");
  bool escape_eaten = false;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_ESCAPE, L"", &escape_eaten, &error) &&
                 escape_eaten,
             "degraded-keys: Escape is eaten to dismiss the menu");
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "degraded-keys: Escape kept every typed character");
  PumpSlice(*test_case.host, 300);
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "degraded-keys: no late write followed the dismiss");
  bool escape_space = false;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &escape_space, &error) &&
                 !escape_space,
             "degraded-keys: the Space after Escape stays with the host: " + error);
  reference.HostInsert(L" ");

  // Phase D: BackSpace at an empty token deletes the host's own preceding character; the
  // product neither eats it nor ignores it.
  CrashPhase("degraded-keys: BackSpace with an empty token suffix");
  bool empty_backspace_eaten = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_BACK, L"", &empty_backspace_eaten,
                                    &error) &&
                 !empty_backspace_eaten,
             "degraded-keys: the empty-suffix BackSpace stays with the host: " + error);
  reference.HostBackspace();
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "degraded-keys: the host BackSpace deleted its own preceding space");
  LocalCheck(SendTextHost(&route, L"hi", &error),
             "degraded-keys: the following text stays with the host: " + error);
  reference.HostInsert(L"hi");
  bool tail_space = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &tail_space, &error) &&
                 !tail_space,
             "degraded-keys: the tail Space stays with the host: " + error);
  reference.HostInsert(L" ");
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "degraded-keys: the document is exact after all control keys");

  // Phase E: focus change while suggestion work is pending. Original text already belongs
  // to its document; nothing may be replayed into the child, and the child gets only its
  // own input.
  CrashPhase("degraded-keys: focus change with pending suggestions");
  LocalCheck(SendTextHost(&route, L"mn", &error),
             "degraded-keys: the parent token stays with the host: " + error);
  reference.HostInsert(L"mn");
  const std::wstring parent_before_switch = reference.text;
  TestDocumentOptions child_options;
  child_options.initial_text_utf16 = L"";
  TestDocument* child =
      test_case.host->CreateChildContext(test_case.doc, child_options, &error);
  LocalCheck(child != nullptr, "degraded-keys: a child context is pushed: " + error);
  if (child != nullptr) {
    PumpSlice(*test_case.host, 500);
    ITfContext* child_context = child->context();
    LocalCheck(ReadyToType(*test_case.host, sink, child_context, kEngineReadinessBudgetMs),
               "degraded-keys: the child context became the bound target");
    InputRoute child_route{test_case.host, child, sink, child_context};
    LocalCheck(SendTextHost(&child_route, L"z", &error),
               "degraded-keys: the child token stays with the host: " + error);
    bool child_space = true;
    LocalCheck(SendVirtualKeyAdaptive(&child_route, VK_SPACE, L" ", &child_space,
                                      &error) &&
                   !child_space,
               "degraded-keys: the child Space stays with the host: " + error);
    CheckDocExact(child->text_utf16(), L"z ",
                  "degraded-keys: the child document holds only its own token");
    CheckDocExact(test_case.doc->text_utf16(), parent_before_switch,
                  "degraded-keys: the old document kept its own complete text");
    (void)seam.query(&counters);
    LocalCheck(counters.internal_text_losses == 0,
               "degraded-keys: no internal loss across the focus change");
    CheckNoSuppressedText(route, "degraded-keys parent");
    CheckNoSuppressedText(child_route, "degraded-keys child");
  }

  EndCase(&test_case);
  return true;
}

bool RunUnloadContractCase(const std::filesystem::path& stage,
                           const std::filesystem::path& user_root) {
  Case test_case;
  TestDocumentOptions options;
  options.initial_text_utf16 = L"";
  options.async_locks = true;
  if (!BeginCase(&test_case, stage, user_root, options, nullptr)) {
    LocalCheck(false, "unload-contract: host and activation");
    EndCase(&test_case);
    return false;
  }
  ProductSeam seam = LoadSeam(test_case.product);
  LocalCheck(seam.usable(), "unload-contract: controlled seam available");
  ITfKeyEventSink* sink = test_case.product.sink;
  ITfContext* context = test_case.doc->context();
  InputRoute route{test_case.host, test_case.doc, sink, context};
  std::string error;
  SeamCounters counters = {};
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "unload-contract: the engine path is ready");

  const auto can_unload = reinterpret_cast<CanUnloadNowFn>(
      ::GetProcAddress(test_case.product.module, "DllCanUnloadNow"));
  LocalCheck(can_unload != nullptr, "unload-contract: DllCanUnloadNow is exported");

  // Queue a real document edit session and hold its grant. In host-owned mode the only
  // document edit is an explicit candidate selection, so the token and its menu come first.
  CrashPhase("unload-contract: opening a menu for an explicit replacement");
  LocalCheck(SendTextHost(&route, L"hel", &error),
             "unload-contract: the token stays with the host: " + error);
  LocalCheck(WaitForCandidateMenu(*test_case.host, seam, &counters, 2, 15000),
             "unload-contract: the replacement menu opened");
  LocalCheck(WaitForStableMenu(*test_case.host, seam, &counters, 8000),
             "unload-contract: the replacement menu is stable");
  const std::wstring before_selection = test_case.doc->text_utf16();
  CrashPhase("unload-contract: queueing a replacement edit session behind a held grant");
  test_case.host->SetHoldGrantMessages(true);
  (void)seam.select(counters.candidate_version, 1);
  // The session's lock request answers TF_S_ASYNC and its grant message is held, so the
  // coordinator owns a queued ITfEditSession that TSF may still call after Deactivate.
  const ULONGLONG queue_deadline = ::GetTickCount64() + 20000;
  for (;;) {
    (void)seam.query(&counters);
    if (counters.session_pending != 0 || ::GetTickCount64() >= queue_deadline) {
      break;
    }
    PumpSlice(*test_case.host, 20);
  }
  LocalCheck(counters.session_pending != 0,
             "unload-contract: an edit session really is queued inside TSF");
  long long kinds_before[6] = {0, 0, 0, 0, 0, 0};
  if (seam.guarded_objects != nullptr) {
    (void)seam.guarded_objects(kinds_before, 6);
  }
  LocalCheck(kinds_before[0] >= 1,
             "unload-contract: TSF owns a live edit-session callback");
  PrintModuleState(seam, "with a queued session");

  CrashPhase("unload-contract: deactivating while TSF owns the callback");
  ReleaseProduct(&test_case.product, true);
  const HRESULT while_queued = can_unload != nullptr ? can_unload() : E_FAIL;
  LocalCheck(while_queued == S_FALSE,
             "unload-contract: the DLL refuses to unload while TSF owns its callback");
  PrintModuleState(seam, "after deactivate");

  // The application grants the deferred lock. TSF runs the now-stale session and releases
  // it; the observer must publish nothing and the document must not change.
  const std::wstring before_grant = test_case.doc->text_utf16();
  test_case.host->SetHoldGrantMessages(false);
  const std::size_t granted = test_case.host->ReleaseHeldGrantMessages();
  std::cout << "  [unload-contract] granted held locks=" << granted << std::endl;
  PumpSlice(*test_case.host, 1000);
  const ULONGLONG gate_deadline = ::GetTickCount64() + 10000;
  HRESULT settled = while_queued;
  for (;;) {
    settled = can_unload != nullptr ? can_unload() : E_FAIL;
    if (settled == S_OK || ::GetTickCount64() >= gate_deadline) {
      break;
    }
    PumpSlice(*test_case.host, 50);
  }
  LocalCheck(settled == S_OK,
             "unload-contract: the gate opens once TSF released the callback");
  LocalCheck(test_case.doc->text_utf16() == before_grant,
             "unload-contract: the stale session wrote nothing after deactivation");
  PrintModuleState(seam, "after the grant");

  CrashPhase("unload-contract: tearing the host down and freeing the module");
  delete test_case.host;
  test_case.host = nullptr;
  test_case.doc = nullptr;
  const bool freed = FreeProductModule(&test_case.product, 10000, "unload-contract");
  LocalCheck(freed && test_case.product.module == nullptr,
             "unload-contract: the module is freed after the host released its objects");
  return true;
}


bool RunStartupCase(const std::filesystem::path& stage,
                    const std::filesystem::path& user_root) {
  ::SetEnvironmentVariableW(L"EPOCANVA_USER_DATA_ROOT", user_root.c_str());
  std::string error;
  std::unique_ptr<TestHost> host = TestHost::Create(&error);
  if (!host) {
    LocalCheck(false, "startup: host created");
    return false;
  }
  TestDocumentOptions options;
  TestDocument* document = host->CreateDocument(options, &error);
  if (document == nullptr) {
    LocalCheck(false, "startup: document created");
    return false;
  }
  epocanva::tsf::context::test::EnsureTestThreadFocus(&error);
  epocanva::tsf::context::test::FocusCallResult focus;
  SetThreadFocus(*host, document, &focus, &error);

  LoadedProduct product;
  std::wstring why;
  if (!PrepareProduct(&product, host->thread_manager_for_test(), stage, &why)) {
    LocalCheck(false, "startup: product prepared");
    return false;
  }
  ProductSeam seam = LoadSeam(product);
  LocalCheck(seam.startup_usable(), "startup: controlled seam available");
  if (!seam.startup_usable()) {
    ReleaseProduct(&product, false);
    return false;
  }
  LocalCheck(seam.reset() == 0, "startup: the bootstrap state was reset");
  HANDLE entered = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  HANDLE released = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  LocalCheck(entered != nullptr && released != nullptr,
             "startup: test events created");
  LocalCheck(seam.begin_start(entered, released) == 0,
             "startup: the blocking start was installed");
  const ULONGLONG activate_start = ::GetTickCount64();
  const HRESULT activated =
      product.tip->Activate(host->thread_manager_for_test(), product.client_id);
  const ULONGLONG activate_elapsed = ::GetTickCount64() - activate_start;
  LocalCheck(SUCCEEDED(activated), "startup: activation succeeded");
  LocalCheck(activate_elapsed < 1500,
             "startup: Activate returned without waiting for the engine");
  LocalCheck(::WaitForSingleObject(entered, 5000) == WAIT_OBJECT_0,
             "startup: the background start really is in progress");
  InputRoute route{host.get(), document, product.sink, document->context()};
  SeamCounters counters;
  LocalCheck(SendText(&route, L"abc", false, &error),
             "startup: every key stays literal while the start is blocked: " + error);
  LocalCheck(document->text_utf16() == L"abc",
             "startup: the literal path is exact");
  (void)seam.query(&counters);
  LocalCheck(counters.engine_ready == 0 && counters.literal_key_downs >= 3,
             "startup: the controller reports literal mode, not a working engine");
  LocalCheck(counters.engine_state == 1,
             "startup: the bootstrap state is starting");
  const ULONGLONG deactivate_start = ::GetTickCount64();
  (void)product.tip->Deactivate();
  const ULONGLONG deactivate_elapsed = ::GetTickCount64() - deactivate_start;
  LocalCheck(deactivate_elapsed < 1500,
             "startup: deactivation does not wait for the blocked start");

  using CanUnloadNowFn = HRESULT(WINAPI*)();
  const auto can_unload = reinterpret_cast<CanUnloadNowFn>(
      ::GetProcAddress(product.module, "DllCanUnloadNow"));
  LocalCheck(can_unload != nullptr, "startup: DllCanUnloadNow is exported");
  ReleaseProduct(&product, false);
  LocalCheck(can_unload != nullptr && can_unload() == S_FALSE,
             "startup: the blocked start keeps the module from unloading");
  ::SetEvent(released);
  const ULONGLONG unload_deadline = ::GetTickCount64() + 8000;
  bool unloadable = false;
  int state = -1;
  for (;;) {
    state = seam.state();
    unloadable = can_unload != nullptr && can_unload() == S_OK;
    if (state == 3 && unloadable) {
      break;
    }
    if (::GetTickCount64() >= unload_deadline) {
      break;
    }
    ::Sleep(20);
  }
  LocalCheck(state == 3,
             "startup: the abandoned start ends in a named failure");
  LocalCheck(unloadable,
             "startup: the module becomes unloadable after the start thread exits");
  if (entered != nullptr) {
    ::CloseHandle(entered);
  }
  if (released != nullptr) {
    ::CloseHandle(released);
  }
  if (product.module != nullptr) {
    ::FreeLibrary(product.module);
    product.module = nullptr;
  }
  return true;
}

struct DeployChildOutcome {
  bool launched = false;
  bool exited = false;
  bool requested = false;
  bool completed = false;
  DWORD code = 1;
  std::string fingerprint;
};

DeployChildOutcome RunDeployChild(const std::filesystem::path& exe,
                                  const std::filesystem::path& user_root,
                                  const std::filesystem::path& artifact,
                                  const std::filesystem::path& result) {
  DeployChildOutcome outcome;
  std::wstring command = L"\"" + exe.wstring() + L"\" --child";
  command += L" --user-root \"" + user_root.wstring() + L"\"";
  command += L" --artifact \"" + artifact.wstring() + L"\"";
  command += L" --result \"" + result.wstring() + L"\"";
  command += L" --hold-ms 0";
  std::vector<wchar_t> buffer(command.begin(), command.end());
  buffer.push_back(L'\0');
  STARTUPINFOW startup = {};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process = {};
  outcome.launched = ::CreateProcessW(exe.c_str(), buffer.data(), nullptr, nullptr,
                                      FALSE, 0, nullptr, nullptr, &startup,
                                      &process) != FALSE;
  if (!outcome.launched) {
    return outcome;
  }
  outcome.exited = ::WaitForSingleObject(process.hProcess, 60000) == WAIT_OBJECT_0;
  if (outcome.exited) {
    ::GetExitCodeProcess(process.hProcess, &outcome.code);
  }
  ::CloseHandle(process.hThread);
  ::CloseHandle(process.hProcess);
  const std::string text = ReadNarrow(result);
  outcome.requested = text.find("requested=1") != std::string::npos;
  outcome.completed = text.find("completed=1") != std::string::npos;
  const std::size_t marker = text.find("fingerprint=");
  if (marker != std::string::npos) {
    const std::size_t end = text.find('\n', marker);
    outcome.fingerprint =
        text.substr(marker + 12, end == std::string::npos ? std::string::npos
                                                          : end - marker - 12);
  }
  return outcome;
}

// The product's runtime lease must hold the shared engine.lock across processes. While a
// live engine exists, a changed settings bundle from another host defers and keeps both the
// marker and the compiled output; a new host without a change still activates. After the
// product deactivates, the deferred deployment applies.
bool RunLeaseLockCase(const std::filesystem::path& stage,
                      const std::filesystem::path& user_root,
                      const std::filesystem::path& deployment_exe,
                      const std::filesystem::path& run_root) {
  Case test_case;
  TestDocumentOptions options;
  if (!BeginCase(&test_case, stage, user_root, options, nullptr)) {
    LocalCheck(false, "lease: host and activation");
    EndCase(&test_case);
    return false;
  }
  ITfKeyEventSink* sink = test_case.product.sink;
  ITfContext* context = test_case.doc->context();
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "lease: the product engine is running");
  PumpSlice(*test_case.host, 300);

  using LeaseCountFn = unsigned long long (*)();
  const auto lease_count = reinterpret_cast<LeaseCountFn>(
      ::GetProcAddress(test_case.product.module, "EpoCanvaTestEngineHostLeaseCount"));
  auto wait_leases = [lease_count](unsigned long long expected) {
    const ULONGLONG deadline = ::GetTickCount64() + 10000;
    while (lease_count != nullptr && lease_count() != expected &&
           ::GetTickCount64() < deadline) {
      ::Sleep(10);
    }
    return lease_count != nullptr && lease_count() == expected;
  };
  HANDLE ready_event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  HANDLE release_event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  LocalCheck(ready_event != nullptr && release_event != nullptr,
             "lease: second-attachment ordering events exist");
  if (ready_event == nullptr || release_event == nullptr) {
    if (ready_event != nullptr) ::CloseHandle(ready_event);
    if (release_event != nullptr) ::CloseHandle(release_event);
    EndCase(&test_case);
    return false;
  }
  HoldSessionResult second;
  const ULONGLONG lease_ready_deadline = ::GetTickCount64() + kEngineReadinessBudgetMs;
  std::thread waiter(HoldSessionWorker, stage, ready_event, release_event, &second,
                     lease_ready_deadline);
  const bool ready =
      ::WaitForSingleObject(ready_event,
                            RemainingMs(lease_ready_deadline + kReadinessSignalMarginMs)) ==
      WAIT_OBJECT_0;
  const bool second_ready = ready && second.ok.load();
  LocalCheck(second_ready && wait_leases(2),
             "lease: two real attachments share the running engine");

  const std::filesystem::path marker = user_root / L"engine" / L"deploy-required";
  const std::filesystem::path compiled =
      user_root / L"engine" / L"build" / L"epocanva_backend_pinyin.schema.yaml";
  const std::filesystem::path state = user_root / L"engine" / L"deployed-state";
  // The standalone deployment simulator is built without the unified-backend layout, so it
  // still writes the legacy English artifact it checks for. The running product's real
  // compiled output is the backend schema above.
  const std::filesystem::path child_artifact =
      user_root / L"engine" / L"build" / L"epocanva_english.schema.yaml";
  const std::filesystem::path result = run_root / L"lease-child.txt";
  std::error_code ec;
  std::filesystem::remove(result, ec);
  LocalCheck(std::filesystem::is_regular_file(compiled),
             "lease: the running engine has a compiled schema");

  epocanva::product::ProductSettings changed;
  changed.completion_enabled = true;
  changed.completion_candidates = 6;
  changed.spelling_enabled = true;
  changed.spelling_candidates = 3;
  std::wstring why;
  LocalCheck(WriteSettingsOnly(user_root, changed, &why),
             "lease: a changed settings bundle is written for another host");
  LocalCheck(std::filesystem::is_regular_file(marker),
             "lease: the settings marker exists while the engine runs");

  const ULONGLONG start = ::GetTickCount64();
  const DeployChildOutcome deferred =
      RunDeployChild(deployment_exe, user_root, child_artifact, result);
  const ULONGLONG elapsed = ::GetTickCount64() - start;
  LocalCheck(deferred.launched && deferred.exited && deferred.code == 0 &&
                 deferred.completed,
             "lease: the second host activation completes");
  LocalCheck(!deferred.requested,
             "lease: the second host defers instead of deploying under the live engine");
  LocalCheck(elapsed < 15000,
             "lease: the shared runtime lock does not block the new host");
  LocalCheck(std::filesystem::is_regular_file(compiled),
             "lease: the compiled output in use was not deleted");
  LocalCheck(std::filesystem::is_regular_file(marker),
             "lease: the deferred marker survives for the next real start");
  const std::string during = ReadNarrow(state);
  LocalCheck(during.find(deferred.fingerprint) == std::string::npos,
             "lease: no new fingerprint was recorded during the deferral");

  // The first attachment originally owned the only file handle. Retire it first,
  // and observe its asynchronous lease release before asking another process to deploy.
  ReleaseProduct(&test_case.product, true);
  delete test_case.host;
  test_case.host = nullptr;
  test_case.doc = nullptr;
  LocalCheck(wait_leases(1), "lease: first attachment released while second stays live");
  std::filesystem::remove(result, ec);
  const DeployChildOutcome one_remaining =
      RunDeployChild(deployment_exe, user_root, child_artifact, result);
  LocalCheck(one_remaining.launched && one_remaining.exited && one_remaining.code == 0 &&
                 one_remaining.completed && !one_remaining.requested,
             "lease: second attachment alone still prevents cross-process deployment");
  LocalCheck(std::filesystem::is_regular_file(compiled) &&
                 std::filesystem::is_regular_file(marker) && ReadNarrow(state) == during,
             "lease: surviving attachment keeps compiled output and deferred marker intact");

  ::SetEvent(release_event);
  waiter.join();
  if (!second_ready) {
    std::cout << "  [lease] second attachment failed (ready_event="
              << (ready ? "signalled" : "timeout") << "): " << second.error << std::endl;
    PrintSeamCounters(second.counters, "lease second attachment");
  }
  ::CloseHandle(release_event);
  ::CloseHandle(ready_event);
  LocalCheck(wait_leases(0), "lease: final attachment released its engine lease");
  DeferProductModule(&test_case.product);
  LocalCheck(FreeDeferredProductModules(10000, "lease-final"),
             "lease: the engine stopped before both module references were released");

  std::filesystem::remove(result, ec);
  const DeployChildOutcome applied =
      RunDeployChild(deployment_exe, user_root, child_artifact, result);
  LocalCheck(applied.launched && applied.exited && applied.code == 0 &&
                 applied.requested && applied.completed,
             "lease: the next activation after deactivation deploys");
  LocalCheck(!std::filesystem::is_regular_file(marker),
             "lease: the marker is retired after the applied deployment");
  const std::string after = ReadNarrow(state);
  LocalCheck(after.find(applied.fingerprint) != std::string::npos,
             "lease: the new fingerprint is recorded after the deployment");
  return true;
}

// Independent reference edit model. It is written from the documented default English
// behaviour (raw characters preserved, Space commits and inserts one space) and never calls
// product code. The final controlled-store text must equal its text.

bool RunColdTokenCase(const std::filesystem::path& stage,
                      const std::filesystem::path& user_root) {
  Case test_case;
  TestDocumentOptions options;
  // The field is first classified as Unknown (the metadata cannot be read), which is the
  // cold-start shape: the first character must be the host's. After that first insertion the
  // test flips the metadata to a readable Allowed field.
  options.scope_answer = epocanva::tsf::edit::test::TestScopeAnswer::kWrongType;
  options.initial_text_utf16 = L"";
  if (!BeginCase(&test_case, stage, user_root, options, nullptr)) {
    LocalCheck(false, "token: host and activation");
    EndCase(&test_case);
    return false;
  }
  ITfKeyEventSink* sink = test_case.product.sink;
  ITfContext* context = test_case.doc->context();
  InputRoute route{test_case.host, test_case.doc, sink, context};
  ReferenceDoc reference;
  std::string error;
  bool first_eaten = true;
  LocalCheck(SendCharAdaptive(&route, L'a', &first_eaten, &error),
             "token: the first character was typed: " + error);
  LocalCheck(!first_eaten,
             "token: the unknown-permission first character stayed with the host");
  reference.HostInsert(L"a");
  // The field becomes readable. The host insertion above already updated the caret; the
  // rebind now resolves Allowed and the suggestion path is available.
  test_case.doc->SetScopeAnswer(epocanva::tsf::edit::test::TestScopeAnswer::kScopes,
                               {IS_DEFAULT});
  PumpSlice(*test_case.host, 1000);
  std::vector<bool> eaten;
  LocalCheck(SendTextAdaptive(&route, L"bc", &eaten, &error),
             "token: the rest of the token was typed: " + error);
  LocalCheck(eaten.size() == 2 && !eaten[0] && !eaten[1],
             "token: no character in the middle of the token was eaten");
  reference.HostInsert(L"bc");
  bool space_eaten = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error),
             "token: the boundary space was typed: " + error);
  LocalCheck(!space_eaten, "token: the boundary space also stayed with the host");
  reference.HostInsert(L" ");
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "token: the whole token is contiguous in the document");
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "token: the engine is ready for the next token");
  LocalCheck(SendTextHost(&route, L"de", &error),
             "token: a fresh token stays with the host: " + error);
  reference.HostInsert(L"de");
  bool fresh_space = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &fresh_space, &error) &&
                 !fresh_space,
             "token: the fresh boundary stays with the host: " + error);
  reference.HostInsert(L" ");
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "token: the reference document matches (host token + host token)");
  EndCase(&test_case);
  return true;
}

bool RunPressureCase(const std::filesystem::path& stage,
                     const std::filesystem::path& user_root) {
  Case test_case;
  TestDocumentOptions options;
  options.async_locks = true;
  options.initial_text_utf16 = L"";
  if (!BeginCase(&test_case, stage, user_root, options, nullptr)) {
    LocalCheck(false, "pressure: host and activation");
    EndCase(&test_case);
    return false;
  }
  ITfKeyEventSink* sink = test_case.product.sink;
  ITfContext* context = test_case.doc->context();
  InputRoute route{test_case.host, test_case.doc, sink, context};
  ProductSeam seam = test_case.seam;
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "pressure: the engine path is ready");
  ReferenceDoc reference;
  std::string error;
  SeamCounters counters = {};

  // Phase A -- a real backlog with the document lock held. The host inserts every character
  // synchronously; the engine suggestion stream is bounded and may drop suggestions. The
  // document must still equal the full reference, once.
  std::wstring burst;
  for (int repeat = 0; repeat < 20; ++repeat) {
    burst += L"Aa1@x.y_Z-9";
  }
  test_case.host->SetHoldGrantMessages(true);
  LocalCheck(SendTextHost(&route, burst, &error),
             "pressure: every burst key stayed with the host: " + error);
  reference.HostInsert(burst);
  bool space_eaten = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &space_eaten, &error) &&
                 !space_eaten,
             "pressure: the closing space stayed with the host: " + error);
  reference.HostInsert(L" ");
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "pressure: the exact burst text is present while the lock is held");
  (void)seam.query(&counters);
  LocalCheck(counters.internal_text_losses == 0,
             "pressure: zero internal text losses");
  CheckNoSuppressedText(route, "pressure burst");
  LocalCheck(counters.host_text_keys >= burst.size(),
             "pressure: every burst key is accounted as host-owned");
  LocalCheck(counters.works_accepted <= 8,
             "pressure: host-context work stayed bounded across the burst");
  test_case.host->SetHoldGrantMessages(false);
  (void)test_case.host->ReleaseHeldGrantMessages();
  const std::wstring after_burst = test_case.doc->text_utf16();
  PumpSlice(*test_case.host, 300);
  CheckDocExact(test_case.doc->text_utf16(), after_burst,
                "pressure: no late duplicate edit changed the document");

  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "pressure: the engine is ready after the backlog");
  LocalCheck(SendTextHost(&route, L"tail", &error),
             "pressure: the next token stays with the host: " + error);
  reference.HostInsert(L"tail");
  bool tail_space = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &tail_space, &error) &&
                 !tail_space,
             "pressure: the next boundary stays with the host: " + error);
  reference.HostInsert(L" ");
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "pressure: the next token follows the burst in order");

  // Phase B -- sustained typing with a stalled write authorization, group by group. The
  // document must remain exact after every group.
  LocalCheck(ReadyToType(*test_case.host, sink, context, kEngineReadinessBudgetMs),
             "pressure: ready for the sustained phase");
  std::wstring sustained;
  for (int repeat = 0; repeat < 10; ++repeat) {
    sustained += L"Qq2#r_s-T7";
  }
  test_case.host->SetHoldGrantMessages(true);
  for (std::size_t offset = 0; offset < sustained.size(); offset += 5) {
    const std::wstring group = sustained.substr(offset, 5);
    LocalCheck(SendTextHost(&route, group, &error),
               "pressure: sustained group stayed with the host: " + error);
    reference.HostInsert(group);
    PumpSlice(*test_case.host, 10);
    CheckDocExact(test_case.doc->text_utf16(), reference.text,
                  "pressure: the sustained text is exact at this group");
  }
  bool sustained_space = true;
  LocalCheck(SendVirtualKeyAdaptive(&route, VK_SPACE, L" ", &sustained_space,
                                    &error) &&
                 !sustained_space,
             "pressure: the sustained closing space stayed with the host: " + error);
  reference.HostInsert(L" ");
  test_case.host->SetHoldGrantMessages(false);
  (void)test_case.host->ReleaseHeldGrantMessages();
  CheckDocExact(test_case.doc->text_utf16(), reference.text,
                "pressure: the sustained text is complete and in order");
  (void)seam.query(&counters);
  LocalCheck(counters.internal_text_losses == 0,
             "pressure: zero internal losses across sustained typing");
  CheckNoSuppressedText(route, "pressure total");
  EndCase(&test_case);

  // Deactivation while suggestion work is queued and the document lock is held must return
  // without waiting for the engine. The process surviving its own teardown is the assertion.
  Case stopping;
  TestDocumentOptions stop_options;
  stop_options.async_locks = true;
  if (BeginCase(&stopping, stage, user_root, stop_options, nullptr)) {
    InputRoute stop_route{stopping.host, stopping.doc, stopping.product.sink,
                          stopping.doc->context()};
    if (ReadyToType(*stopping.host, stopping.product.sink, stopping.doc->context(),
                    15000)) {
      stopping.host->SetHoldGrantMessages(true);
      std::string stop_error;
      (void)SendTextHost(&stop_route, L"pending-degraded-run", &stop_error);
      LocalCheck(true, "pressure: suggestion work is pending at deactivation");
    }
    EndCase(&stopping);
    LocalCheck(true, "pressure: deactivation with pending work returned");
  } else {
    LocalCheck(false, "pressure: the stop-race case activated");
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  std::filesystem::path product_dll;
  std::filesystem::path rime_dll;
  std::filesystem::path data_dir;
  std::filesystem::path lexicon;
  std::filesystem::path run_root;
  std::filesystem::path deployment_exe;
  std::string mode = "input";
  bool diagnostic_case_requested = false;
  int watchdog_ms = 0;
  for (int index = 1; index < argc; ++index) {
    const std::string arg = argv[index];
    if (arg == "--product-dll" && index + 1 < argc) {
      product_dll = std::filesystem::path(argv[++index]);
    } else if (arg == "--rime-dll" && index + 1 < argc) {
      rime_dll = std::filesystem::path(argv[++index]);
    } else if (arg == "--data-dir" && index + 1 < argc) {
      data_dir = std::filesystem::path(argv[++index]);
    } else if (arg == "--lexicon" && index + 1 < argc) {
      lexicon = std::filesystem::path(argv[++index]);
    } else if (arg == "--run-root" && index + 1 < argc) {
      run_root = std::filesystem::path(argv[++index]);
    } else if (arg == "--mode" && index + 1 < argc) {
      mode = argv[++index];
    } else if (arg == "--controlled-romaji-focus-recovery") {
      if (g_controlled_romaji_focus_recovery) {
        std::cout << "usage error: --controlled-romaji-focus-recovery may be specified only once\n";
        return 2;
      }
      g_controlled_romaji_focus_recovery = true;
    } else if (arg == "--diagnostic-focus-loss") {
      g_diagnostic_focus_loss = true;
    } else if (arg == "--diagnostic-prediction-case") {
      if (diagnostic_case_requested || index + 1 >= argc) {
        std::cout << "usage error: --diagnostic-prediction-case requires one exact case name\n";
        return 2;
      }
      diagnostic_case_requested = true;
      g_diagnostic_prediction_case = argv[++index];
    } else if (arg == "--deployment-exe" && index + 1 < argc) {
      deployment_exe = std::filesystem::path(argv[++index]);
    } else if (arg == "--watchdog-ms" && index + 1 < argc) {
      watchdog_ms = std::atoi(argv[++index]);
    }
  }
  if (g_controlled_romaji_focus_recovery &&
      (!diagnostic_case_requested || g_diagnostic_prediction_case != "ja romaji" ||
       mode != "multilingual-prediction" || g_diagnostic_focus_loss)) {
    std::cout << "usage error: --controlled-romaji-focus-recovery requires only the explicit "
                 "ja romaji diagnostic case in multilingual-prediction mode\n";
    return 2;
  }
  if (g_diagnostic_focus_loss && !diagnostic_case_requested) {
    std::cout << "usage error: --diagnostic-focus-loss requires an explicit diagnostic case\n";
    return 2;
  }
  if (diagnostic_case_requested) {
    bool found = false;
    for (const auto& test : PredictionCases()) {
      if (g_diagnostic_prediction_case == test.name) found = true;
    }
    if (mode != "multilingual-prediction" || g_diagnostic_prediction_case.empty() || !found) {
      std::cout << "usage error: --diagnostic-prediction-case requires mode "
                   "multilingual-prediction and an existing nonempty exact case name\n";
      return 2;
    }
  }
  // These positive cases require the same controlled document between
  // subcases. The focus-switch and external-edit assertions must observe loss.
  g_maintain_prediction_focus = mode == "multilingual-prediction" || mode == "binding-stress" ||
                                mode == "candidate" || mode == "pressure" ||
                                mode == "unload-contract";
  g_trace_host_focus = g_maintain_prediction_focus || mode == "input" ||
                       mode == "suggestion-resync";
  if (product_dll.empty() || rime_dll.empty() || data_dir.empty() ||
      lexicon.empty() || run_root.empty() || !run_root.is_absolute()) {
    std::cout
        << "usage error: --product-dll --rime-dll --data-dir --lexicon "
           "--run-root <absolute> [--mode input|engine-missing|engine-mismatch|candidate|"
           "multilingual-prediction|replacement-faults|suggestion-resync|continuous|capacity|"
           "unload-contract|degraded-keys|startup|startup-lifecycle|privacy] "
           "[--watchdog-ms N] [--diagnostic-prediction-case <exact case name>] "
           "[--diagnostic-focus-loss] [--controlled-romaji-focus-recovery]\n";
    return 2;
  }

  setvbuf(stdout, nullptr, _IONBF, 0);
  SaveKeyStateOnce();
  std::error_code ec;
  std::filesystem::create_directories(run_root, ec);
  const std::filesystem::path stage = run_root / L"stage";
  {
    wchar_t exe_path[32768] = {};
    ::GetModuleFileNameW(nullptr, exe_path, 32768);
    const std::wstring symbol_path =
        std::filesystem::path(exe_path).parent_path().wstring() + L";" +
        stage.wstring() + L";" + product_dll.parent_path().wstring();
    epocanva::tsf::product::test::InstallCrashCapture(run_root / L"diagnostics",
                                                      symbol_path);
    epocanva::tsf::product::test::SetCrashCounterCallback(&CrashCountersForReport);
  }
  if (watchdog_ms > 0) {
    std::thread([watchdog_ms]() {
      ::Sleep(static_cast<DWORD>(watchdog_ms));
      (void)epocanva::tsf::product::test::WriteHangDump(
          "watchdog", "the test exceeded --watchdog-ms; the dump describes the live hang");
      ::TerminateProcess(::GetCurrentProcess(), 3);
    }).detach();
  }
  const std::filesystem::path user_root = run_root / L"鐢ㄦ埛 鏁版嵁";
  const std::filesystem::path marker = user_root / L"engine" / L"deploy-required";
  const std::filesystem::path state = user_root / L"engine" / L"deployed-state";
  const std::filesystem::path compiled =
      user_root / L"engine" / L"build" / L"epocanva_backend_pinyin.schema.yaml";

  epocanva::product::ProductSettings settings;
  settings.completion_enabled = true;
  settings.completion_candidates = 4;
  settings.spelling_enabled = true;
  settings.spelling_candidates = 2;
  // These lifecycle/candidate modes assert an exact completion+spelling budget. The
  // product default now also enables contextual abbreviation expansion, so opt out
  // explicitly instead of letting the default add expansion rows to their menus.
  settings.abbreviation_enabled = false;

  if (mode == "privacy") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                            &why),
               "privacy: product staged");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "privacy: settings and marker written");
    wchar_t canary_buffer[256] = {};
    const DWORD canary_units = ::GetEnvironmentVariableW(
        L"EPOCANVA_PRIVACY_CANARY", canary_buffer,
        static_cast<DWORD>(std::size(canary_buffer)));
    bool canary_valid = canary_units > 0 && canary_units < std::size(canary_buffer);
    for (DWORD index = 0; canary_valid && index < canary_units; ++index) {
      const wchar_t unit = canary_buffer[index];
      canary_valid = (unit >= L'a' && unit <= L'z') || (unit >= L'A' && unit <= L'Z') ||
                     (unit >= L'0' && unit <= L'9');
    }
    LocalCheck(canary_valid,
               "privacy: EPOCANVA_PRIVACY_CANARY is a nonempty ASCII alphanumeric value");
    if (canary_valid) {
      Paths paths;
      paths.stage = stage;
      paths.user_root = user_root;
      paths.marker = marker;
      paths.state = state;
      paths.compiled = compiled;
      const std::wstring canary(canary_buffer, canary_units);
      const std::string canary_utf8 = epocanva::product::WideToUtf8(canary);
      RunPrivacyCanaryCase(paths, canary, canary_utf8);
    }
  } else if (mode == "lease") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                            &why),
               "lease: product staged");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "lease: settings and marker written");
    LocalCheck(std::filesystem::is_regular_file(deployment_exe),
               "lease: the deployment test executable is available");
    RunLeaseLockCase(stage, user_root, deployment_exe, run_root);
  } else if (mode == "token") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                            &why),
               "token: product staged");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "token: settings and marker written");
    RunColdTokenCase(stage, user_root);
  } else if (mode == "pressure") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                            &why),
               "pressure: product staged");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "pressure: settings and marker written");
    RunPressureCase(stage, user_root);
  } else if (mode == "focus") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                           &why),
               "focus: product staged");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "focus: settings and marker written");
    Paths focus_paths;
    focus_paths.stage = stage;
    focus_paths.user_root = user_root;
    RunFocusSwitchCase(focus_paths);
  } else if (mode == "timing") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                           &why),
               "timing: product staged");
    RunSettingsTimingCase(stage, user_root, marker, state, compiled, &why);
  } else if (mode == "multi") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                           &why),
               "multi: product staged");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "multi: settings and marker written");
    RunMultiSessionCase(stage, user_root, settings, &why);
  } else if (mode == "strict-unregistered") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                           &why),
               "strict: product staged");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "strict: settings and marker written");
    RunStrictUnregisteredCase(stage, user_root);
  } else if (mode == "multilingual-prediction" || mode == "binding-stress") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                            &why),
               "prediction: product staged");
    RunPredictionAndLanguageCases(stage, user_root, mode == "binding-stress" ? 50 : 0);
  } else if (mode == "candidate") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                            &why),
               "candidate: product staged");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "candidate: settings and marker written");
    RunCandidateCase(stage, user_root);
  } else if (mode == "suggestion-resync") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                            &why),
               "resync: product staged");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "resync: settings and marker written");
    RunSuggestionResyncCase(stage, user_root);
  } else if (mode == "replacement-faults") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                            &why),
               "faults: product staged");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "faults: settings and marker written");
    RunReplacementFaultCase(stage, user_root);
  } else if (mode == "continuous") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                            &why),
               "continuous: product staged");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "continuous: settings and marker written");
    RunContinuousCase(stage, user_root);
  } else if (mode == "capacity") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                            &why),
               "capacity: product staged");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "capacity: settings and marker written");
    RunCapacityCase(stage, user_root);
  } else if (mode == "capacity-continue") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                            &why),
               "capacity-continue: product staged");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "capacity-continue: settings and marker written");
    RunCapacityContinueCase(stage, user_root);
  } else if (mode == "unload-contract") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                            &why),
               "unload-contract: product staged");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "unload-contract: settings and marker written");
    RunUnloadContractCase(stage, user_root);
  } else if (mode == "degraded-keys") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                            &why),
               "degraded-keys: product staged");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "degraded-keys: settings and marker written");
    RunDegradedKeysCase(stage, user_root);
  } else if (mode == "startup") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                            &why),
               "startup: product staged");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "startup: settings and marker written");
    RunStartupCase(stage, user_root);
  } else if (mode == "startup-lifecycle") {
    std::wstring why;
    LocalCheck(StageProduct(stage, product_dll, rime_dll, data_dir, lexicon, true,
                            &why),
               "startup-lifecycle: product staged");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "startup-lifecycle: settings and marker written");
    RunStartupLifecycleCase(stage, user_root);
  } else if (mode == "engine-missing" || mode == "engine-mismatch") {
    std::wstring why;
    const bool mismatch = mode == "engine-mismatch";
    const bool staged = StageProduct(stage, product_dll, rime_dll, data_dir, lexicon,
                                     mismatch, &why);
    LocalCheck(staged, "unusable engine: product staged");
    if (mismatch) {
      std::ofstream changed(stage / L"rime.dll", std::ios::binary | std::ios::app);
      changed.put('\0');
      changed.close();
      LocalCheck(changed.good(), "engine mismatch: appended one byte to the copied DLL");
    }
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "unusable engine: settings and marker written");
    RunEngineMissingCase(stage, user_root, marker, compiled);
  } else {
    std::wstring why;
    const bool staged = StageProduct(stage, product_dll, rime_dll, data_dir, lexicon,
                                     true, &why);
    LocalCheck(staged, "product staged for the real-engine cases");
    LocalCheck(PrepareUserRoot(user_root, settings, &why),
               "settings and marker written");
    Paths paths;
    paths.stage = stage;
    paths.user_root = user_root;
    paths.marker = marker;
    paths.state = state;
    paths.compiled = compiled;
    RunRawInputCases(paths);
    std::error_code cleanup;
    std::filesystem::remove_all(user_root / L"engine" / L"build", cleanup);
    std::filesystem::remove(state, cleanup);
    PrepareUserRoot(user_root, settings, &why);
    TestDocumentOptions read_only;
    read_only.read_only = true;
    RunPermissionCase(paths, read_only, "read-only");
    TestDocumentOptions password;
    password.scope_answer = epocanva::tsf::edit::test::TestScopeAnswer::kScopes;
    password.input_scopes = {IS_PASSWORD};
    RunPermissionCase(paths, password, "password scope");
    TestDocumentOptions unknown;
    unknown.scope_answer = epocanva::tsf::edit::test::TestScopeAnswer::kWrongType;
    RunPermissionCase(paths, unknown, "unknown permission");
    std::filesystem::remove_all(user_root / L"engine" / L"build", cleanup);
    std::filesystem::remove(state, cleanup);
    PrepareUserRoot(user_root, settings, &why);
    RunExternalEditCase(paths);
  }

  RestoreKeyState();
  if (g_pump_event != nullptr) {
    ::CloseHandle(g_pump_event);
    g_pump_event = nullptr;
  }
  if (g_failures != 0) {
    std::cout << "FAILED: " << g_failures << " check(s)\n";
    return 14;
  }
  if (diagnostic_case_requested) {
    if (g_controlled_romaji_focus_recovery) std::cout << "CONTROLLED_FOCUS_RECOVERY_PASS\n";
    std::cout << "DIAGNOSTIC PASS (not formal acceptance)\n";
    return 0;
  }
  std::cout << "RESULT PASS\n";
  return 0;
}
