// EpoCanva W2-B -- controlled direct-sink test seam implementation.
#include "product_test_seam.h"

#ifdef EPOCANVA_TSF_DIRECT_SINK_TEST

#include <algorithm>
#include <map>
#include <mutex>

#include "candidate_snapshot.h"
#include "module_lifetime.h"
#include "module_state.h"
#include "product_engine_bootstrap.h"
#include "text_service_controller.h"

namespace {

// One controller per STA thread. Two TIPs can be active in one process on different STA
// threads; a single global pointer would answer for the wrong session. Every seam call is
// made on the STA that owns that controller, so the thread id is an exact key.
std::mutex g_controller_mutex;
std::map<DWORD, epocanva::tsf::product::ProductTextController*> g_controllers;
void* g_entered_event = nullptr;
void* g_release_event = nullptr;

struct CandidateWorkPause {
  const epocanva::tsf::product::ProductTextController* controller = nullptr;
  LONG caret_utf16 = -1;
  unsigned long long token_utf16_code_units = 0;
  HANDLE reached_event = nullptr;
  HANDLE release_event = nullptr;
  EpoCanvaTestCandidateWorkPause state = {};
};
std::mutex g_work_pause_mutex;
std::map<DWORD, CandidateWorkPause> g_work_pauses;

 epocanva::tsf::product::ProductTextController* CurrentControllerLocked() {
  const auto found = g_controllers.find(::GetCurrentThreadId());
  return found == g_controllers.end() ? nullptr : found->second;
}

}  // namespace

namespace epocanva {
namespace tsf {
namespace product {

void SetTestController(ProductTextController* controller) {
  std::lock_guard<std::mutex> guard(g_controller_mutex);
  const DWORD thread = ::GetCurrentThreadId();
  if (controller == nullptr) {
    g_controllers.erase(thread);
    std::lock_guard<std::mutex> pause_guard(g_work_pause_mutex);
    g_work_pauses.erase(thread);
  } else {
    g_controllers[thread] = controller;
  }
}

void CaptureCandidateWorkPauseForTest(const ProductTextController* controller,
    const coordinator::CoordinatorSnapshot& state, unsigned long long host_revision,
    LONG caret_utf16, unsigned long long token_utf16_code_units) {
  std::lock_guard<std::mutex> guard(g_work_pause_mutex);
  const auto found = g_work_pauses.find(::GetCurrentThreadId());
  if (found == g_work_pauses.end()) return;
  auto& pause = found->second;
  if (pause.controller != controller || pause.state.reached ||
      pause.caret_utf16 != caret_utf16 || pause.token_utf16_code_units != token_utf16_code_units ||
      !state.bound || state.phase != coordinator::WorkPhase::kEnginePending ||
      state.work_kind != coordinator::WorkKind::kBackendWork || state.work_id == 0) return;
  pause.state.host_revision = host_revision;
  pause.state.context_id = state.identity.context_id;
  pause.state.generation = state.identity.generation;
  pause.state.work_id = state.work_id;
  pause.state.work_generation = state.work_generation;
  pause.state.candidate_snapshots = state.candidate_snapshots;
  pause.state.engine_results_taken = state.engine_results_taken;
  pause.state.reached = 1;
  ::SetEvent(pause.reached_event);
}

bool HoldCandidateWorkForTest(const ProductTextController* controller,
    const coordinator::CoordinatorSnapshot& state) {
  std::lock_guard<std::mutex> guard(g_work_pause_mutex);
  const auto found = g_work_pauses.find(::GetCurrentThreadId());
  if (found == g_work_pauses.end()) return false;
  const auto& pause = found->second;
  return pause.controller == controller && pause.state.reached && state.bound &&
      state.phase == coordinator::WorkPhase::kEnginePending &&
      state.work_id == pause.state.work_id && state.work_generation == pause.state.work_generation &&
      state.identity.context_id == pause.state.context_id &&
      state.identity.generation == pause.state.generation &&
      ::WaitForSingleObject(pause.release_event, 0) == WAIT_TIMEOUT;
}

}  // namespace product
}  // namespace tsf
}  // namespace epocanva

extern "C" int EpoCanvaTestQueryRomajiBinding(EpoCanvaTestRomajiBinding* out) {
  if (out == nullptr) return 1;
  *out = EpoCanvaTestRomajiBinding{};
  std::lock_guard<std::mutex> guard(g_controller_mutex);
  auto* controller = CurrentControllerLocked();
  if (controller == nullptr) return 2;
  const auto snapshot = controller->Snapshot().coordinator;
  out->context_id = snapshot.identity.context_id;
  out->generation = snapshot.identity.generation;
  out->work_id = snapshot.work_id;
  out->work_generation = snapshot.work_generation;
  out->candidate_snapshots = snapshot.candidate_snapshots;
  out->engine_results_taken = snapshot.engine_results_taken;
  out->bound = snapshot.bound ? 1 : 0;
  return 0;
}

extern "C" int EpoCanvaTestArmCandidateWorkPause(
    long long caret_utf16, unsigned long long token_utf16_code_units,
    void* reached_event, void* release_event) {
  if (caret_utf16 < 0 || caret_utf16 > LONG_MAX || token_utf16_code_units == 0 ||
      reached_event == nullptr || release_event == nullptr ||
      ::WaitForSingleObject(static_cast<HANDLE>(reached_event), 0) != WAIT_TIMEOUT ||
      ::WaitForSingleObject(static_cast<HANDLE>(release_event), 0) != WAIT_TIMEOUT) return 1;
  std::lock_guard<std::mutex> controller_guard(g_controller_mutex);
  const auto* controller = CurrentControllerLocked();
  if (controller == nullptr) return 2;
  std::lock_guard<std::mutex> guard(g_work_pause_mutex);
  const DWORD thread = ::GetCurrentThreadId();
  if (g_work_pauses.find(thread) != g_work_pauses.end()) return 3;
  CandidateWorkPause pause;
  pause.controller = controller;
  pause.caret_utf16 = static_cast<LONG>(caret_utf16);
  pause.token_utf16_code_units = token_utf16_code_units;
  pause.reached_event = static_cast<HANDLE>(reached_event);
  pause.release_event = static_cast<HANDLE>(release_event);
  g_work_pauses.emplace(thread, pause);
  return 0;
}

extern "C" int EpoCanvaTestQueryCandidateWorkPause(EpoCanvaTestCandidateWorkPause* out) {
  if (out == nullptr) return 1;
  *out = {};
  std::lock_guard<std::mutex> guard(g_work_pause_mutex);
  const auto found = g_work_pauses.find(::GetCurrentThreadId());
  if (found == g_work_pauses.end()) return 2;
  *out = found->second.state;
  return 0;
}

extern "C" int EpoCanvaTestClearCandidateWorkPause() {
  std::lock_guard<std::mutex> guard(g_work_pause_mutex);
  g_work_pauses.erase(::GetCurrentThreadId());
  return 0;
}

extern "C" int EpoCanvaTestQueryCounters(EpoCanvaTestCounters* out) {
  using namespace epocanva::tsf::product;
  if (out == nullptr) {
    return 1;
  }
  *out = EpoCanvaTestCounters{};
  std::lock_guard<std::mutex> guard(g_controller_mutex);
  ProductTextController* controller = CurrentControllerLocked();
  if (controller == nullptr) {
    return 2;
  }
  const ControllerDiagnostics diagnostics = controller->Snapshot();
  const auto candidates = controller->CandidateSnapshotForTest();
  out->key_downs = diagnostics.key_downs;
  out->eaten = diagnostics.eaten;
  out->literal_key_downs = diagnostics.literal_key_downs;
  out->raw_dropped_keys = 0;
  out->raw_unrecoverable = 0;
  out->raw_applied_units = 0;
  out->raw_cancelled_units = 0;
  out->raw_commits = 0;
  out->raw_ignored_edits = 0;
  out->candidate_version = candidates.version;
  out->candidate_items = candidates.items.size();
  out->candidate_stale = diagnostics.candidate_stale_selections;
  out->candidate_menu_open = candidates.valid ? 1 : 0;
  out->candidate_selected = diagnostics.candidate_selected;
  out->candidate_caret = diagnostics.candidate_caret_utf16;
  out->candidate_input_units = diagnostics.candidate_input_units;
  out->target_revalidations = diagnostics.coordinator.target_revalidations;
  out->target_refusals = diagnostics.coordinator.target_refusals;
  out->last_target_revalidation =
      static_cast<unsigned long long>(diagnostics.coordinator.last_target_revalidation.status);
  out->last_edit_request_hr =
      static_cast<long long>(diagnostics.coordinator.last_edit_request_hr);
  out->last_edit_session_hr =
      static_cast<long long>(diagnostics.coordinator.last_edit_session_hr);
  out->last_edit_operation_hr =
      static_cast<long long>(diagnostics.coordinator.last_edit_operation_hr);
  out->target_callback_checks = diagnostics.coordinator.target_callback_checks;
  out->target_rejections = diagnostics.coordinator.target_rejections;
  out->permission_rechecks = diagnostics.coordinator.permission_rechecks;
  out->last_replacement_outcome = diagnostics.last_replacement_outcome;
  out->last_replacement_edit_status = diagnostics.last_replacement_edit_status;
  out->last_replacement_edit_reason = diagnostics.last_replacement_edit_reason;
  out->last_replacement_expected_units = diagnostics.last_replacement_expected_units;
  out->last_edit_observed_caret =
      diagnostics.coordinator.last_edit_observed_caret_utf16;
  out->last_suggestion_expected_caret =
      diagnostics.coordinator.last_suggestion_expected_caret_utf16;
  out->candidate_anchor_caret = diagnostics.candidate_anchor_caret_utf16;
  out->candidate_anchor_expected = diagnostics.candidate_anchor_expected_utf16;
  out->candidate_anchor_retries = diagnostics.candidate_anchor_retries;
  out->candidate_token_origin_valid =
      diagnostics.candidate_token_origin_valid ? 1 : 0;
  out->candidate_token_origin_caret =
      diagnostics.candidate_token_origin_caret_utf16;
  out->predicted_host_caret = diagnostics.predicted_host_caret_utf16;
  out->host_context_owed = diagnostics.host_context_read_owed ? 1 : 0;
  out->host_context_in_flight = diagnostics.host_context_work_in_flight ? 1 : 0;
  out->host_context_caret = diagnostics.host_context_caret_utf16;
  out->host_context_revision = diagnostics.host_context_read_revision;
  out->host_context_submitted_revision = diagnostics.host_context_submitted_revision;
  out->waker_wakes_posted = diagnostics.waker_wakes_posted;
  out->waker_wakes_received = diagnostics.waker_wakes_received;
  out->waker_stale_wakes = diagnostics.waker_stale_wakes;
  out->waker_post_failures = diagnostics.waker_post_failures;
  out->waker_stops = diagnostics.waker_stops;
  out->waker_loop_ticks = diagnostics.waker_loop_ticks;
  out->waker_window_thread = diagnostics.waker_window_thread;
  out->controller_thread = diagnostics.controller_thread;
  out->waker_window_messages = diagnostics.waker_window_messages;
  out->waker_started = diagnostics.waker_started ? 1 : 0;
  out->pacing = diagnostics.pacing ? 1 : 0;
  out->observer_selection_status = diagnostics.observer.selection_reader.last_status;
  out->coordinator_closed = diagnostics.coordinator.closed ? 1 : 0;
  out->page_no = candidates.page_no;
  out->page_size = candidates.page_size;
  out->is_last_page = candidates.is_last_page ? 1 : 0;
  out->engine_ready = diagnostics.engine_ready ? 1 : 0;
  out->engine_state =
      static_cast<int>(ProductEngineBootstrap::Instance().state());
  out->engine_attach_failures = diagnostics.engine_attach_failures;
  out->queue_pending = diagnostics.suggestion_queue_depth;
  out->queue_in_flight = diagnostics.suggestion_in_flight ? 1 : 0;
  out->coordinator_phase = static_cast<unsigned long long>(diagnostics.coordinator.phase);
  out->engine_requests = diagnostics.engine_client_requests;
  out->engine_results = diagnostics.engine_client_results;
  out->raw_active = 0;
  out->raw_submitted = 0;
  out->works_accepted = diagnostics.coordinator.works_accepted;
  out->target_binds = diagnostics.target_binds;
  out->rebind_requests = diagnostics.rebind_requests;
  out->raw_entered = 0;
  out->last_submit_status = static_cast<unsigned long long>(diagnostics.coordinator.last_submit_status);
  out->gate = static_cast<unsigned long long>(diagnostics.coordinator.gate);
  out->permission = static_cast<unsigned long long>(diagnostics.coordinator.permission);
  out->composition_length = static_cast<unsigned long long>(
      candidates.valid ? candidates.input_utf16_code_units.size()
                       : static_cast<std::size_t>(
                             diagnostics.coordinator.composition_length_utf16));
  out->composition_active =
      (candidates.valid || diagnostics.coordinator.composition_active) ? 1 : 0;
  out->raw_reason_unapplied = 0;
  out->raw_reason_not_candidate = 0;
  out->raw_reason_high_water = 0;
  out->raw_reason_admission = 0;
  out->last_raw_composition_start = 0;
  out->last_raw_composition_units = 0;
  out->last_raw_input_units = 0;
  out->last_raw_plan_units = 0;
  out->raw_unapplied_units = 0;
  out->raw_exits = 0;
  out->raw_failed_keys = 0;
  out->raw_failed_units = 0;
  out->raw_commits = 0;
  out->host_text_keys = diagnostics.host_text_keys;
  out->suggestion_queued = diagnostics.suggestion_queued;
  out->suggestion_submitted = diagnostics.suggestion_submitted;
  out->suggestion_completed = diagnostics.suggestion_completed;
  out->suggestion_dropped = diagnostics.suggestion_dropped;
  out->suggestion_stale = diagnostics.suggestion_stale;
  out->suggestion_resets = diagnostics.suggestion_resets;
  out->suggestion_pending = diagnostics.suggestion_queue_depth;
  out->replacement_attempts = diagnostics.replacement_attempts;
  out->replacement_applied = diagnostics.replacement_applied;
  out->replacement_refused = diagnostics.replacement_refused;
  out->internal_text_losses = diagnostics.internal_text_losses;
  out->host_token_units = diagnostics.host_token_units;
  out->suggestion_active = diagnostics.suggestion_active ? 1 : 0;
  out->suggestion_in_flight = diagnostics.suggestion_in_flight ? 1 : 0;
  out->replacement_pending = diagnostics.replacement_pending ? 1 : 0;
  out->coordinator_bound = diagnostics.coordinator_bound ? 1 : 0;
  out->last_edit_status = static_cast<unsigned long long>(diagnostics.coordinator.last_edit_status);
  out->last_edit_reason = static_cast<unsigned long long>(diagnostics.coordinator.last_edit_reason);
  out->pumps = diagnostics.pumps;
  out->session_pending = diagnostics.coordinator.session_pending ? 1 : 0;
  out->edit_completion_signaled =
      diagnostics.coordinator.edit_completion_signaled ? 1 : 0;
  out->plans_submitted = diagnostics.coordinator.plans_submitted;
  out->edits_applied = diagnostics.coordinator.edits_applied;
  out->edits_refused = diagnostics.coordinator.edits_refused;
  out->edits_stale = diagnostics.coordinator.edits_stale;
  out->work_kind = static_cast<unsigned long long>(diagnostics.coordinator.work_kind);
  out->work_outcome = static_cast<unsigned long long>(diagnostics.coordinator.outcome);
  out->edit_pump_checks = diagnostics.coordinator.edit_pump_checks;
  out->edit_pump_ready = diagnostics.coordinator.edit_pump_ready;
  out->coordinator_pumps = diagnostics.coordinator.pumps;
  out->host_edits_matched = diagnostics.host_edits_matched;
  out->host_edits_unexpected = diagnostics.host_edits_unexpected;
  out->reset_boundary = diagnostics.reset_boundary;
  out->reset_owed = diagnostics.reset_owed;
  out->reset_submit_refusal = diagnostics.reset_submit_refusal;
  out->reset_replacement = diagnostics.reset_replacement;
  out->target_losses = diagnostics.target_losses;
  out->observer_awaiting_bind = diagnostics.observer.awaiting_bind ? 1 : 0;
  out->observer_published = diagnostics.observer.has_published_target ? 1 : 0;
  out->observer_last_drop = static_cast<unsigned long long>(diagnostics.observer.last_target_lost_reason);
  out->rebind_pending = diagnostics.binding.rebind_pending ? 1 : 0;
  out->last_bind_status = static_cast<unsigned long long>(diagnostics.binding.last_bind_status);
  out->binds_refused = diagnostics.binding.binds_refused;
  out->binds_paused_retiring = diagnostics.binding.binds_paused_retiring;
  out->observer_selection_refusals = diagnostics.observer.selection_refusals;
  out->observer_selection_reads = diagnostics.observer.selection_reads_completed;
  out->observer_selection_pending = diagnostics.observer.selection_read_pending ? 1 : 0;
  out->observer_has_context =
      diagnostics.observer.has_top_context ? 1 : 0;
  out->observer_subscribed = diagnostics.observer.subscribed ? 1 : 0;
  out->retiring_bindings = diagnostics.coordinator.retirement.retiring_bindings;
  out->admission_paused = diagnostics.coordinator.retirement.admission_paused ? 1 : 0;
  out->retiring_compositions = diagnostics.coordinator.retirement.retiring_compositions;
  out->retired_settled = diagnostics.coordinator.retirement.settled;
  out->retired_already_ordinary =
      diagnostics.coordinator.retirement.already_ordinary;
  out->retired_blocked = diagnostics.coordinator.retirement.blocked;
  out->close_requests = diagnostics.coordinator.retirement.close_requests;
  out->close_results = diagnostics.coordinator.retirement.close_results_taken;
  out->close_failures = diagnostics.coordinator.retirement.close_failures;
  out->unresolved_close =
      diagnostics.coordinator.retirement.unresolved_close_requests;
  out->unresolved_engine =
      diagnostics.coordinator.retirement.unresolved_engine_results;
  out->pending_edit_event =
      diagnostics.coordinator.retirement.pending_edit_event != nullptr ? 1 : 0;
  out->token_abandoned = diagnostics.token_abandoned ? 1 : 0;
  out->suggestion_stale_now = diagnostics.suggestion_stale_now ? 1 : 0;
  out->binding_invalidations = diagnostics.binding.invalidations;
  out->binding_last_loss_reason =
      static_cast<unsigned long long>(diagnostics.binding.last_loss_reason);
  return 0;
}

extern "C" int EpoCanvaTestCandidateText(unsigned index, wchar_t* buffer,
                                         unsigned capacity) {
  using namespace epocanva::tsf::product;
  if (buffer == nullptr || capacity == 0) {
    return -1;
  }
  std::lock_guard<std::mutex> guard(g_controller_mutex);
  ProductTextController* controller = CurrentControllerLocked();
  if (controller == nullptr) {
    return -1;
  }
  const auto snapshot = controller->CandidateSnapshotForTest();
  if (!snapshot.valid || index >= snapshot.items.size()) {
    return -1;
  }
  const std::u16string& text = snapshot.items[index].text_utf16_code_units;
  const unsigned count = static_cast<unsigned>(text.size());
  const unsigned copied = count < capacity - 1 ? count : capacity - 1;
  for (unsigned i = 0; i < copied; ++i) {
    buffer[i] = static_cast<wchar_t>(text[i]);
  }
  buffer[copied] = L'\0';
  return static_cast<int>(copied);
}

extern "C" int EpoCanvaTestCandidateKind(unsigned index) {
  using namespace epocanva::tsf::product;
  std::lock_guard<std::mutex> guard(g_controller_mutex);
  ProductTextController* controller = CurrentControllerLocked();
  if (controller == nullptr) {
    return -1;
  }
  const auto snapshot = controller->CandidateSnapshotForTest();
  if (!snapshot.valid || index >= snapshot.items.size()) {
    return -1;
  }
  return static_cast<int>(snapshot.items[index].kind);
}

extern "C" int EpoCanvaTestSelectCandidate(unsigned long long snapshot_version,
                                           int page_index) {
  using namespace epocanva::tsf::product;
  std::lock_guard<std::mutex> guard(g_controller_mutex);
  ProductTextController* controller = CurrentControllerLocked();
  if (controller == nullptr) {
    return 2;
  }
  const auto snapshot = controller->CandidateSnapshotForTest();
  CandidateUiSelection selection;
  selection.snapshot_version = snapshot_version;
  selection.context_id = snapshot.identity.context_id;
  selection.generation = snapshot.identity.generation;
  selection.page_index = page_index;
  selection.caret_utf16 = snapshot.caret_utf16;
  controller->OnUiFinalize(selection);
  return 0;
}

extern "C" int EpoCanvaTestCandidateIdentity(unsigned long long* context_id,
    unsigned long long* generation, long long* caret_utf16) {
  if (context_id == nullptr || generation == nullptr || caret_utf16 == nullptr) return 1;
  std::lock_guard<std::mutex> guard(g_controller_mutex);
  auto* controller = CurrentControllerLocked();
  if (controller == nullptr) return 2;
  const auto snapshot = controller->CandidateSnapshotForTest();
  if (!snapshot.valid) return 3;
  *context_id = snapshot.identity.context_id;
  *generation = snapshot.identity.generation;
  *caret_utf16 = snapshot.caret_utf16;
  return 0;
}

extern "C" int EpoCanvaTestReplayCandidateSelection(
    unsigned long long snapshot_version, unsigned long long context_id,
    unsigned long long generation, int page_index, long long caret_utf16) {
  using namespace epocanva::tsf::product;
  if (caret_utf16 < LONG_MIN || caret_utf16 > LONG_MAX) return 1;
  std::lock_guard<std::mutex> guard(g_controller_mutex);
  auto* controller = CurrentControllerLocked();
  if (controller == nullptr) return 2;
  CandidateUiSelection selection;
  selection.snapshot_version = snapshot_version;
  selection.context_id = context_id;
  selection.generation = generation;
  selection.page_index = page_index;
  selection.caret_utf16 = static_cast<LONG>(caret_utf16);
  controller->OnUiFinalize(selection);
  return 0;
}

extern "C" int EpoCanvaTestBeginBlockingStart(void* entered_event,
                                              void* release_event) {
  using namespace epocanva::tsf::product;
  g_entered_event = entered_event;
  g_release_event = release_event;
  ProductEngineBootstrap::Instance().SetStartFunctionForTest([]() {
    if (g_entered_event != nullptr) {
      ::SetEvent(static_cast<HANDLE>(g_entered_event));
    }
    if (g_release_event != nullptr) {
      ::WaitForSingleObject(static_cast<HANDLE>(g_release_event), INFINITE);
    }
    ProductEngineBootstrap::StartOutcome outcome;
    outcome.ok = false;
    outcome.why = L"controlled blocking start released";
    return outcome;
  });
  return 0;
}

extern "C" int EpoCanvaTestResetBootstrap() {
  using namespace epocanva::product;
  if (ProductEngineBootstrap::Instance().state() ==
      EngineBootstrapState::kStarting) {
    return 1;
  }
  ProductEngineBootstrap::Instance().ResetForTest();
  return 0;
}

extern "C" int EpoCanvaTestBootstrapState() {
  return static_cast<int>(
      epocanva::tsf::product::ProductEngineBootstrap::Instance().state());
}

extern "C" int EpoCanvaTestEngineHostState() {
  epocanva::tsf::EngineHostDiagnostics diagnostics;
  epocanva::tsf::EngineHostBroker::Instance().Snapshot(&diagnostics);
  return static_cast<int>(diagnostics.state);
}

extern "C" int EpoCanvaTestEngineFailure(char* buffer, unsigned capacity) {
  using namespace epocanva::tsf::product;
  std::lock_guard<std::mutex> guard(g_controller_mutex);
  ProductTextController* controller = CurrentControllerLocked();
  if (controller == nullptr) {
    return 0;
  }
  const auto diagnostics = controller->Snapshot();
  std::string text = diagnostics.engine_failure;
  // A failed broker start explains itself through the executor's text-free diagnostic.
  epocanva::tsf::EngineHostDiagnostics host;
  epocanva::tsf::EngineHostBroker::Instance().Snapshot(&host);
  if (!host.start_diagnostic.empty()) {
    if (!text.empty()) text += " | ";
    text += "host[" + std::to_string(host.runtime_start_status) + "]: " +
            host.start_diagnostic;
  }
  if (buffer != nullptr && capacity > 0) {
    const std::size_t count = std::min<std::size_t>(text.size(), capacity - 1);
    std::copy_n(text.data(), count, buffer);
    buffer[count] = '\0';
  }
  return static_cast<int>(text.size());
}

extern "C" unsigned long long EpoCanvaTestEngineHostLeaseCount() {
  epocanva::tsf::EngineHostDiagnostics diagnostics;
  epocanva::tsf::EngineHostBroker::Instance().Snapshot(&diagnostics);
  return diagnostics.lease_count;
}


extern "C" int EpoCanvaTestModuleState(long long* live_objects, long long* server_locks,
                                       long long* host_active, long long* host_failed,
                                       long long* guarded_objects) {
  if (live_objects != nullptr) {
    *live_objects = epocanva::tsf::ModuleLiveObjectCount();
  }
  if (server_locks != nullptr) {
    *server_locks = epocanva::tsf::ModuleServerLockCount();
  }
  if (host_active != nullptr) {
    *host_active = epocanva::tsf::ModuleHostActiveFlag();
  }
  if (host_failed != nullptr) {
    *host_failed = epocanva::tsf::ModuleHostFailedFlag();
  }
  if (guarded_objects != nullptr) {
    *guarded_objects = epocanva::tsf::edit::LiveGuardedObjects();
  }
  return 0;
}

extern "C" int EpoCanvaTestGuardedObjects(long long* out, int capacity) {
  if (out == nullptr || capacity <= 0) {
    return 0;
  }
  using epocanva::tsf::edit::LiveGuardedObjects;
  using epocanva::tsf::edit::ModuleObjectKind;
  const int count =
      std::min<int>(capacity, static_cast<int>(ModuleObjectKind::kKindCount));
  const ModuleObjectKind kinds[] = {
      ModuleObjectKind::kEditSession,      ModuleObjectKind::kSelectionRead,
      ModuleObjectKind::kCompositionSink,  ModuleObjectKind::kRectRead,
      ModuleObjectKind::kCandidateElement, ModuleObjectKind::kCandidateSink,
  };
  for (int index = 0; index < count; ++index) {
    out[index] = LiveGuardedObjects(kinds[index]);
  }
  return count;
}

#endif  // EPOCANVA_TSF_DIRECT_SINK_TEST
