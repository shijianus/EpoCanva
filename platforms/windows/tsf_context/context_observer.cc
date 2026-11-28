// EpoCanva P3.10 -- implementation of the STA context observer. The contract (which
// notifications are used, where binding happens, own-vs-external classification) is in
// context_observer.h; this file follows it. Everything here runs on one STA thread.
#include "context_observer.h"

#include <atomic>
#include <cstdio>
#include <exception>
#include <utility>
#include <vector>

namespace epocanva {
namespace tsf {
namespace context {

namespace {

#ifdef EPOCANVA_PRODUCT_TRACE
void TraceStage(const char* stage, long long value) {
  char line[192];
  std::snprintf(line, sizeof(line), "EPOCANVA_TRACE|%s|%lld\n", stage, value);
  ::OutputDebugStringA(line);
}
#else
inline void TraceStage(const char*, long long) {}
#endif

}  // namespace

const char* DescribeContextDropReason(ContextDropReason reason) {
  switch (reason) {
    case ContextDropReason::kNone:
      return "None";
    case ContextDropReason::kNoFocusedDocument:
      return "NoFocusedDocument";
    case ContextDropReason::kNoTopContext:
      return "NoTopContext";
    case ContextDropReason::kDocumentManagerUninitialized:
      return "DocumentManagerUninitialized";
    case ContextDropReason::kFocusMoved:
      return "FocusMoved";
    case ContextDropReason::kTopContextChanged:
      return "TopContextChanged";
    case ContextDropReason::kExternalTextEdit:
      return "ExternalTextEdit";
    case ContextDropReason::kExternalSelectionEdit:
      return "ExternalSelectionEdit";
    case ContextDropReason::kSelectionNonCollapsed:
      return "SelectionNonCollapsed";
    case ContextDropReason::kSelectionUnsupported:
      return "SelectionUnsupported";
    case ContextDropReason::kSelectionUnavailable:
      return "SelectionUnavailable";
    case ContextDropReason::kEditSinkUnavailable:
      return "EditSinkUnavailable";
    case ContextDropReason::kRegistryCapacity:
      return "RegistryCapacity";
    case ContextDropReason::kUncertainBlocked:
      return "UncertainBlocked";
    case ContextDropReason::kThreadFocusLost:
      return "ThreadFocusLost";
    case ContextDropReason::kThreadFocusChanged:
      return "ThreadFocusChanged";
    case ContextDropReason::kClosed:
      return "Closed";
  }
  return "UnknownDropReason";
}

const char* DescribeTargetBindingEvidence(TargetBindingEvidence evidence) {
  switch (evidence) {
    case TargetBindingEvidence::kNone:
      return "none";
    case TargetBindingEvidence::kInitialAdoption:
      return "initial-adoption";
    case TargetBindingEvidence::kDocumentFocusNotification:
      return "notification";
    case TargetBindingEvidence::kTopContextNotification:
      return "top-context-notification";
    case TargetBindingEvidence::kThreadFocusNotification:
      return "thread-focus-notification";
    case TargetBindingEvidence::kRevalidation:
      return "revalidation";
  }
  return "unknown-bind-evidence";
}

namespace {

class ScopedDepth {
 public:
  explicit ScopedDepth(unsigned& depth) : depth_(depth) { ++depth_; }
  ~ScopedDepth() { --depth_; }
  ScopedDepth(const ScopedDepth&) = delete;
  ScopedDepth& operator=(const ScopedDepth&) = delete;
 private:
  unsigned& depth_;
};

std::string HrText(HRESULT hr) {
  char buffer[24] = {};
  std::snprintf(buffer, sizeof(buffer), "0x%08lX",
                static_cast<unsigned long>(hr));
  return buffer;
}

bool SameCanonicalContext(ITfContext* left, ITfContext* right) {
  if (left == nullptr || right == nullptr) {
    return false;
  }
  if (left == right) {
    return true;
  }
  IUnknown* left_unknown = nullptr;
  IUnknown* right_unknown = nullptr;
  const HRESULT left_hr =
      left->QueryInterface(IID_IUnknown, reinterpret_cast<void**>(&left_unknown));
  const HRESULT right_hr =
      right->QueryInterface(IID_IUnknown, reinterpret_cast<void**>(&right_unknown));
  const bool same = SUCCEEDED(left_hr) && SUCCEEDED(right_hr) &&
                    left_unknown != nullptr && left_unknown == right_unknown;
  if (left_unknown != nullptr) {
    left_unknown->Release();
  }
  if (right_unknown != nullptr) {
    right_unknown->Release();
  }
  return same;
}

bool SameDocumentManager(ITfDocumentMgr* left, ITfDocumentMgr* right) {
  if (left == nullptr || right == nullptr) {
    return false;
  }
  if (left == right) {
    return true;
  }
  IUnknown* left_unknown = nullptr;
  IUnknown* right_unknown = nullptr;
  const HRESULT left_hr =
      left->QueryInterface(IID_IUnknown, reinterpret_cast<void**>(&left_unknown));
  const HRESULT right_hr =
      right->QueryInterface(IID_IUnknown, reinterpret_cast<void**>(&right_unknown));
  const bool same = SUCCEEDED(left_hr) && SUCCEEDED(right_hr) &&
                    left_unknown != nullptr && left_unknown == right_unknown;
  if (left_unknown != nullptr) {
    left_unknown->Release();
  }
  if (right_unknown != nullptr) {
    right_unknown->Release();
  }
  return same;
}

bool RetryableSelection(SelectionReadStatus status) {
  // A WinUI input site can briefly refuse the TIP's read session or expose no default
  // selection while it processes a key. Keep the published target and retry; the writer
  // still revalidates the live selection before any text write.
  return status == SelectionReadStatus::kSessionUnavailable ||
         status == SelectionReadStatus::kNoSelection;
}

ContextDropReason ReasonForSelection(SelectionReadStatus status) {
  switch (status) {
    case SelectionReadStatus::kNonCollapsed:
      return ContextDropReason::kSelectionNonCollapsed;
    case SelectionReadStatus::kUnsupportedShape:
      return ContextDropReason::kSelectionUnsupported;
    case SelectionReadStatus::kNoSelection:
    case SelectionReadStatus::kSessionUnavailable:
    case SelectionReadStatus::kContextUnavailable:
    case SelectionReadStatus::kClosed:
    case SelectionReadStatus::kOk:
      break;
  }
  return ContextDropReason::kSelectionUnavailable;
}

}  // namespace

// --- shared state -------------------------------------------------------------------------

struct ContextObserver::State {
  State(ContextRegistry& registry, TfClientId own_client_id,
        ThreadFocusPolicy thread_focus_policy, TextOwnershipPolicy text_ownership)
      : registry(&registry),
        own_client_id(own_client_id),
        policy(thread_focus_policy),
        text_ownership(text_ownership),
        reader(new SelectionReader(own_client_id)) {
    counters.owner_thread_id = owner_thread_id;
    APTTYPEQUALIFIER qualifier = APTTYPEQUALIFIER_NONE;
    counters.apartment_query_hr = ::CoGetApartmentType(&counters.apartment_type, &qualifier);
  }

  const DWORD owner_thread_id = ::GetCurrentThreadId();
  bool OnOwnerThread() const { return ::GetCurrentThreadId() == owner_thread_id; }
  ContextRegistry* registry = nullptr;
  TfClientId own_client_id = 0;
  // Explicit construction-time policy. StrictTsf never probes or accepts a Win32 window.
  ThreadFocusPolicy policy = ThreadFocusPolicy::kStrictTsf;
  TextOwnershipPolicy text_ownership = TextOwnershipPolicy::kCompositionOwner;
  std::unique_ptr<SelectionReader> reader;

  ContextObserverSink* sink = nullptr;
  // Borrowed, owned by ContextObserver; cleared before the sink object is released.
  IUnknown* sink_unknown = nullptr;

  bool subscribed = false;
  bool closed = false;
  unsigned callback_depth = 0;
  unsigned pump_depth = 0;

  ITfThreadMgr* thread_mgr = nullptr;  // held while subscribed
  ITfSource* thread_source = nullptr;  // held while advised
  DWORD thread_cookie = TF_INVALID_COOKIE;
  // P3.13: the separate ITfThreadFocusSink advice on the same ITfSource. The two cookies
  // are unadvised independently and the source is released once.
  DWORD thread_focus_cookie = TF_INVALID_COOKIE;
  bool thread_focus_sink_advise_failed = false;
  enum class ThreadFocusNotice : std::uint8_t { kNone = 0, kSet, kKill };
  ThreadFocusNotice thread_focus_notice = ThreadFocusNotice::kNone;
  bool thread_focus_query_ok = false;
  bool thread_focus_query_value = false;
  HRESULT thread_focus_query_hr = S_OK;
  bool win32_thread_focus = false;
  // The evidence of the most recent publication; consumed by PublishTarget.
  TargetBindingEvidence bind_evidence = TargetBindingEvidence::kNone;
  TargetBindingEvidence last_bind_evidence = TargetBindingEvidence::kNone;

  ITfDocumentMgr* focused_dm = nullptr;  // held while it is the focused document
  ITfContext* top_context = nullptr;      // held while it is the top context
  std::uint64_t context_id = 0;
  std::uint64_t generation = 0;

  ITfSource* text_source = nullptr;  // held while the context's sink is advised
  DWORD text_cookie = TF_INVALID_COOKIE;

  bool target_published = false;
  LONG published_caret_utf16 = 0;
  bool need_bind = false;
  bool selection_read_active = false;
  // Retry transient failures promptly, then at most four times per second. Exhausting
  // the fast budget is not a terminal state: a busy host need not send another focus
  // notification when its selection becomes readable again.
  static constexpr int kMaxSelectionRetryAttempts = 20;
  int selection_retry_attempts = 0;
  ULONGLONG next_selection_retry_ms = 0;
  // Set when a Push/Pop notification may have arrived before the stack reflected it. Pump
  // re-reads GetTop once the notification has returned.
  bool top_recheck = false;

  ContextObserverSnapshot counters;

  // --- reference accounting --------------------------------------------------------------
  void AdoptFocusedDocumentManager(ITfDocumentMgr* borrowed) {
    if (SameDocumentManager(focused_dm, borrowed)) {
      return;
    }
    ReleaseFocusedDocumentManager();
    if (borrowed != nullptr) {
      borrowed->AddRef();
      focused_dm = borrowed;
      ++counters.document_mgr_addrefs;
    }
  }

  void ReleaseFocusedDocumentManager() {
    if (ITfDocumentMgr* retired = std::exchange(focused_dm, nullptr)) {
      ++counters.document_mgr_releases;
      retired->Release();
    }
  }

  void ReleaseTopContext() {
    ITfContext* retired = std::exchange(top_context, nullptr);
    context_id = 0;
    generation = 0;
    selection_retry_attempts = 0;
    next_selection_retry_ms = 0;
    if (retired != nullptr) {
      ++counters.context_releases;
      retired->Release();
    }
  }

  void ResetSelectionRead() {
    selection_read_active = false;
    reader->Abandon();
  }

  void Unadvise(ITfSource* source, DWORD& cookie, const char* trace_stage) {
    const DWORD retired_cookie = std::exchange(cookie, TF_INVALID_COOKIE);
    const HRESULT hr = source->UnadviseSink(retired_cookie);
    counters.last_sink_unadvise_hr = hr;
    TraceStage(trace_stage, hr);
    if (FAILED(hr)) {
      ++counters.sink_unadvise_failures;
    }
  }

  void ReleaseTextSink() {
    ITfSource* source = std::exchange(text_source, nullptr);
    if (source != nullptr) {
      if (text_cookie != TF_INVALID_COOKIE) {
        Unadvise(source, text_cookie, "observer_unadvise_text_hr");
        ++counters.sink_unadvises;
      }
      source->Release();
    }
  }

  bool AdviseTextSink(ITfContext* context) {
    if (context == nullptr || sink_unknown == nullptr) {
      ++counters.sink_advise_failures;
      return false;
    }
    ITfSource* source = nullptr;
    const HRESULT qi_hr =
        context->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&source));
    if (FAILED(qi_hr) || source == nullptr) {
      ++counters.sink_advise_failures;
      return false;
    }
    DWORD cookie = TF_INVALID_COOKIE;
    const HRESULT advise_hr =
        source->AdviseSink(IID_ITfTextEditSink, sink_unknown, &cookie);
    counters.text_sink_advise_hr = advise_hr;
    TraceStage("observer_advise_text_hr", advise_hr);
    TraceStage("observer_advise_text_cookie", cookie);
    if (FAILED(advise_hr) || cookie == TF_INVALID_COOKIE) {
      source->Release();
      ++counters.sink_advise_failures;
      return false;
    }
    text_source = source;
    text_cookie = cookie;
    ++counters.sink_advises;
    return true;
  }

  // --- P3.13 thread focus and target revalidation ---------------------------------------
  void SetBindEvidenceIfNone(TargetBindingEvidence evidence) {
    if (bind_evidence == TargetBindingEvidence::kNone) {
      bind_evidence = evidence;
    }
  }

  // Reads the real thread-focus facts every time a decision needs them. IsThreadFocus is
  // the TSF statement. A Win32 focus window is probed only under the explicitly requested
  // lab fallback policy; strict mode neither reads nor accepts it. Neither source is
  // inferred from GetFocus.
  void ReadThreadFocusFacts() {
    thread_focus_query_ok = false;
    thread_focus_query_value = false;
    thread_focus_query_hr = E_UNEXPECTED;
    ++counters.thread_focus_queries;
    if (thread_mgr != nullptr) {
      BOOL value = FALSE;
      const HRESULT hr = thread_mgr->IsThreadFocus(&value);
      thread_focus_query_hr = hr;
      if (SUCCEEDED(hr)) {
        thread_focus_query_ok = true;
        thread_focus_query_value = value != FALSE;
      } else {
        ++counters.thread_focus_query_failures;
      }
    } else {
      ++counters.thread_focus_query_failures;
    }

    win32_thread_focus = false;
    if (policy == ThreadFocusPolicy::kLabWin32Fallback &&
        thread_focus_query_ok && !thread_focus_query_value) {
      ++counters.win32_thread_focus_checks;
      GUITHREADINFO info = {};
      info.cbSize = sizeof(info);
      if (::GetGUIThreadInfo(::GetCurrentThreadId(), &info) != FALSE &&
          info.hwndFocus != nullptr) {
        DWORD process_id = 0;
        const DWORD thread_id =
            ::GetWindowThreadProcessId(info.hwndFocus, &process_id);
        win32_thread_focus = thread_id == ::GetCurrentThreadId();
      }
    }

    if (thread_focus_query_ok && thread_focus_query_value) {
      counters.last_thread_focus_evidence = thread_focus_notice == ThreadFocusNotice::kSet
                                                ? ThreadFocusEvidence::kNotificationSet
                                                : ThreadFocusEvidence::kQuerySet;
    } else if (win32_thread_focus) {
      counters.last_thread_focus_evidence = ThreadFocusEvidence::kWin32ThreadFocus;
    } else if (thread_focus_notice == ThreadFocusNotice::kKill) {
      counters.last_thread_focus_evidence = ThreadFocusEvidence::kNotificationKill;
    } else {
      counters.last_thread_focus_evidence = ThreadFocusEvidence::kNone;
    }
  }

  // The full live target check. Callers: the coordinator before input/plan submission and
  // the P3.7 edit callback through a TargetWriteGuard. It never writes and never pumps.
  TargetRevalidation RevalidateTarget(ITfContext* expected,
                                      std::uint64_t expected_context_id,
                                      std::uint64_t expected_generation) {
    TargetRevalidation result;
    if (::GetCurrentThreadId() != owner_thread_id) {
      result.status = TargetRevalidationStatus::kQueryFailed;
      result.failure_stage = TargetFailureStage::kInvalidRequest;
      result.query_hr = RPC_E_WRONG_THREAD;
      return result;
    }
    if (closed || !subscribed || thread_mgr == nullptr || expected == nullptr ||
        expected_context_id == 0 || expected_generation == 0) {
      result.status = closed ? TargetRevalidationStatus::kClosed
                             : TargetRevalidationStatus::kQueryFailed;
      result.failure_stage = closed ? TargetFailureStage::kNone
                                    : TargetFailureStage::kInvalidRequest;
      result.query_hr = closed ? S_OK : E_INVALIDARG;
      return RecordRevalidation(result);
    }
    // Capture real focus even when a notification already revoked the publication.
    // The same moved document must report ContextMismatch regardless of notification
    // ordering. The publication-generation check below still prevents revoked writes.
    ReadThreadFocusFacts();
    TargetEvidence evidence;
    evidence.policy = policy;
    evidence.thread_focus_query_ok = thread_focus_query_ok;
    evidence.thread_focus = thread_focus_query_value;
    evidence.thread_focus_query_hr = thread_focus_query_hr;
    evidence.win32_thread_focus = win32_thread_focus;
    evidence.thread_focus_notification_set =
        thread_focus_notice == ThreadFocusNotice::kSet;
    evidence.thread_focus_notification_kill =
        thread_focus_notice == ThreadFocusNotice::kKill;

    ITfDocumentMgr* focus = nullptr;
    evidence.get_focus_hr = thread_mgr->GetFocus(&focus);
    counters.last_get_focus_hr = evidence.get_focus_hr;
    TraceStage("observer_guard_get_focus_hr", evidence.get_focus_hr);
    if (SUCCEEDED(evidence.get_focus_hr) && focus != nullptr) {
      evidence.has_document_manager = true;
      ITfContext* top = nullptr;
      evidence.get_top_hr = focus->GetTop(&top);
      if (SUCCEEDED(evidence.get_top_hr) && top != nullptr) {
        evidence.has_top_context = true;
        evidence.top_context_matches = TargetContextsEqual(top, expected);
      }
      if (top != nullptr) {
        top->Release();
      }
    }
    if (focus != nullptr) {
      focus->Release();
    }

    if (!closed && registry != nullptr && evidence.top_context_matches) {
      ContextIdRecord record;
      evidence.registry_status = registry->Observe(expected, &record);
      evidence.registry_query_ok =
          evidence.registry_status == ContextRegistryStatus::kOk;
      if (evidence.registry_query_ok) {
        evidence.observed_context_id = record.context_id;
        evidence.observed_generation = record.generation;
        evidence.registry_identity_matches =
            record.context_id == expected_context_id;
        evidence.registry_generation_matches =
            record.generation == expected_generation;
      }
    }

    result = EvaluateTargetEvidence(evidence);
    if (result.ok() && !HasPublishedGeneration(expected_context_id, expected_generation)) {
      result.status = closed ? TargetRevalidationStatus::kClosed
                             : TargetRevalidationStatus::kGenerationMismatch;
    }
    if (result.ok() &&
        result.thread_focus_evidence == ThreadFocusEvidence::kWin32ThreadFocus) {
      ++counters.win32_thread_focus_accepts;
    }
    counters.last_thread_focus_evidence = result.thread_focus_evidence;
    return RecordRevalidation(result);
  }

  TargetRevalidation RecordRevalidation(const TargetRevalidation& result) {
    ++counters.target_revalidations;
    if (!result.ok()) {
      ++counters.target_revalidation_failures;
    }
    counters.last_target_revalidation = result;
    TraceStage("observer_target_revalidation", static_cast<long long>(result.status));
    return result;
  }

  bool HasPublishedGeneration(std::uint64_t expected_id,
                              std::uint64_t expected_generation) const {
    return target_published && context_id == expected_id && generation == expected_generation;
  }

  // --- target publication ----------------------------------------------------------------
  void DropPublished(ContextDropReason reason) {
    TraceStage("observer_drop", static_cast<long long>(reason));
    if (!target_published) {
      counters.last_refusal_reason = reason;
      return;
    }
    target_published = false;
    TraceStage("observer_revoke_context", static_cast<long long>(context_id));
    TraceStage("observer_revoke_generation", static_cast<long long>(generation));
    ++counters.target_drops;
    counters.last_target_lost_reason = reason;
    if (sink != nullptr) {
      ScopedDepth callback(callback_depth);
      sink->OnTargetLost(reason);
    }
  }

  bool StillTopOfFocusedDocument(ITfContext* context) const {
    if (focused_dm == nullptr || context == nullptr) {
      return false;
    }
    ITfContext* top = nullptr;
    if (FAILED(focused_dm->GetTop(&top)) || top == nullptr) {
      if (top != nullptr) {
        top->Release();
      }
      return false;
    }
    const bool same = SameCanonicalContext(top, context);
    top->Release();
    return same;
  }

  // Switches the held top context to `context` (borrowed; AddRef'd here), restarts the
  // selection read schedule and drops the old published target. Returns false when the
  // same context is already held.
  bool SwitchTopContext(ITfContext* context, const ContextIdRecord& record,
                        ContextDropReason reason) {
    if (context == nullptr) {
      return false;
    }
    if (top_context != nullptr && SameCanonicalContext(top_context, context)) {
      return false;
    }
    // Revoke the old capability before any COM release/advice can reenter us.
    DropPublished(reason);
    if (closed) {
      return true;
    }
    ResetSelectionRead();
    ReleaseTextSink();
    ReleaseTopContext();
    context->AddRef();
    top_context = context;
    ++counters.context_addrefs;
    context_id = record.context_id;
    generation = 0;
    if (!AdviseTextSink(top_context)) {
      DropPublished(ContextDropReason::kEditSinkUnavailable);
      need_bind = false;
      bind_evidence = TargetBindingEvidence::kNone;
      return true;
    }
    need_bind = true;
    return true;
  }

  // Re-reads the focused document's top context. A changed top context drops the published
  // target; no selection read and no bind happens here (Pump does that outside any
  // notification).
  void AdoptCurrentContext(ContextDropReason reason) {
    if (closed || !subscribed) {
      return;
    }
    if (focused_dm == nullptr) {
      DropPublished(ContextDropReason::kNoFocusedDocument);
      ResetSelectionRead();
      ReleaseTextSink();
      ReleaseTopContext();
      need_bind = false;
      bind_evidence = TargetBindingEvidence::kNone;
      return;
    }
    ITfContext* top = nullptr;
    const HRESULT top_hr = focused_dm->GetTop(&top);
    if (FAILED(top_hr) || top == nullptr) {
      if (top != nullptr) {
        top->Release();
      }
      DropPublished(ContextDropReason::kNoTopContext);
      ResetSelectionRead();
      ReleaseTextSink();
      ReleaseTopContext();
      need_bind = false;
      bind_evidence = TargetBindingEvidence::kNone;
      return;
    }
    ContextIdRecord record;
    const ContextRegistryStatus status = registry->Observe(top, &record);
    if (status != ContextRegistryStatus::kOk) {
      top->Release();
      DropPublished(ContextDropReason::kRegistryCapacity);
      ResetSelectionRead();
      ReleaseTextSink();
      ReleaseTopContext();
      need_bind = false;
      bind_evidence = TargetBindingEvidence::kNone;
      return;
    }
    // The GetTop reference is transferred only for the comparison call; SwitchTopContext
    // takes its own reference when it adopts the context.
    SwitchTopContext(top, record, reason);
    top->Release();
  }

  void PublishTarget(const SelectionSnapshot& selection) {
    const LONG caret_utf16 = selection.caret_utf16;
    selection_retry_attempts = 0;
    next_selection_retry_ms = 0;
    if (sink == nullptr || top_context == nullptr) {
      // No listener to publish to; nothing is bound. SetSink() does not replay the target.
      need_bind = false;
      bind_evidence = TargetBindingEvidence::kNone;
      return;
    }
    ContextIdRecord record;
    const ContextRegistryStatus status = registry->BeginBinding(top_context, &record);
    if (status != ContextRegistryStatus::kOk) {
      DropPublished(ContextDropReason::kRegistryCapacity);
      need_bind = false;
      bind_evidence = TargetBindingEvidence::kNone;
      return;
    }
    if (record.uncertain_blocked) {
      DropPublished(ContextDropReason::kUncertainBlocked);
      need_bind = false;
      bind_evidence = TargetBindingEvidence::kNone;
      return;
    }
    context_id = record.context_id;
    generation = record.generation;
    published_caret_utf16 = caret_utf16;
    target_published = true;
    TraceStage("observer_publish_context", static_cast<long long>(context_id));
    TraceStage("observer_publish_generation", static_cast<long long>(generation));
    ++counters.target_binds;
    if (bind_evidence == TargetBindingEvidence::kNone) {
      bind_evidence = TargetBindingEvidence::kRevalidation;
    }
    last_bind_evidence = bind_evidence;
    bind_evidence = TargetBindingEvidence::kNone;
    need_bind = false;
    ScopedDepth callback(callback_depth);
    sink->OnTargetBound(
        top_context, ObservedTarget{context_id, generation, caret_utf16, last_bind_evidence,
                                   selection.selection_start_utf16, selection.selection_end_utf16});
  }

  // --- notification handlers --------------------------------------------------------------
  void HandleSetFocus(ITfDocumentMgr* focus) {
    if (closed) {
      ++counters.late_notifications_after_close;
      return;
    }
    ++counters.focus_notifications;
    if (focus == nullptr) {
      ++counters.focus_loss_notifications;
      DropPublished(ContextDropReason::kNoFocusedDocument);
      ResetSelectionRead();
      ReleaseTextSink();
      ReleaseTopContext();
      ReleaseFocusedDocumentManager();
      need_bind = false;
      bind_evidence = TargetBindingEvidence::kNone;
      return;
    }
    if (!SameDocumentManager(focused_dm, focus)) {
      bind_evidence = TargetBindingEvidence::kDocumentFocusNotification;
    }
    AdoptFocusedDocumentManager(focus);
    AdoptCurrentContext(ContextDropReason::kFocusMoved);
  }

  void HandlePushPop(ITfContext* context, bool push) {
    if (closed) {
      ++counters.late_notifications_after_close;
      return;
    }
    if (push) {
      ++counters.push_notifications;
    } else {
      ++counters.pop_notifications;
    }
    if (context == nullptr) {
      return;
    }
    // A context belongs to exactly one document manager. Only events for the focused
    // document's stack may influence the current binding; background documents are
    // ignored wholesale.
    ITfDocumentMgr* owner = nullptr;
    const HRESULT owner_hr = context->GetDocumentMgr(&owner);
    if (FAILED(owner_hr) || owner == nullptr) {
      return;
    }
    const bool ours = focused_dm != nullptr &&
                      SameDocumentManager(owner, focused_dm);
    owner->Release();
    if (!ours) {
      ++counters.background_events_ignored;
      return;
    }
    if (push) {
      ContextIdRecord record;
      const ContextRegistryStatus status = registry->Observe(context, &record);
      if (status != ContextRegistryStatus::kOk) {
        DropPublished(ContextDropReason::kRegistryCapacity);
        need_bind = false;
        bind_evidence = TargetBindingEvidence::kNone;
        return;
      }
      SetBindEvidenceIfNone(TargetBindingEvidence::kTopContextNotification);
      SwitchTopContext(context, record, ContextDropReason::kTopContextChanged);
      return;
    }
    // A Pop removes the top context. msctf may deliver OnPopContext before the stack
    // reflects the removal, so the event itself is used for the immediate invalidation and
    // Pump re-reads GetTop once the notification has returned.
    if (top_context != nullptr && SameCanonicalContext(top_context, context)) {
      ResetSelectionRead();
      need_bind = true;
      DropPublished(ContextDropReason::kTopContextChanged);
    }
    if (closed) {
      return;
    }
    SetBindEvidenceIfNone(TargetBindingEvidence::kTopContextNotification);
    top_recheck = true;
  }

  // P3.13. OnSetThreadFocus never fabricates a document target: it only notes that the
  // thread has input focus again and asks Pump to re-read the real GetFocus/GetTop. On
  // kill, the published target is dropped (the old input path must stop immediately) and
  // the new binding is impossible until focus returns; the coordinator's retirement path
  // may still finish a composition it owns, which is legal on an unfocused context.
  void HandleThreadFocus(bool set) {
    if (closed) {
      ++counters.late_notifications_after_close;
      return;
    }
    TraceStage(set ? "observer_thread_focus_set" : "observer_thread_focus_kill", 1);
    if (set) {
      ++counters.thread_focus_set_notifications;
      thread_focus_notice = ThreadFocusNotice::kSet;
      // Re-read the document focus; while the thread was unfocused the document stack may
      // have changed without a usable notification.
      top_recheck = true;
      ResetSelectionRead();
      need_bind = true;
      SetBindEvidenceIfNone(TargetBindingEvidence::kThreadFocusNotification);
      if (target_published) {
        // The previous binding's focus facts are no longer known to be current. Force a
        // fresh generation instead of reusing the old one.
        DropPublished(ContextDropReason::kThreadFocusChanged);
      }
      return;
    }

    ++counters.thread_focus_kill_notifications;
    thread_focus_notice = ThreadFocusNotice::kKill;
    top_recheck = false;
    DropPublished(ContextDropReason::kThreadFocusLost);
    ResetSelectionRead();
    ReleaseTextSink();
    ReleaseTopContext();
    ReleaseFocusedDocumentManager();
    need_bind = false;
    bind_evidence = TargetBindingEvidence::kNone;
  }

  void HandleUninitDocumentManager(ITfDocumentMgr* document_manager) {
    if (closed) {
      ++counters.late_notifications_after_close;
      return;
    }
    ++counters.uninit_notifications;
    if (document_manager == nullptr ||
        !SameDocumentManager(document_manager, focused_dm)) {
      return;
    }
    DropPublished(ContextDropReason::kDocumentManagerUninitialized);
    if (closed) {
      return;
    }
    ResetSelectionRead();
    ReleaseTextSink();
    if (top_context != nullptr) {
      // A non-uncertain entry is dropped; an uncertain one is deliberately kept.
      registry->Forget(top_context);
    }
    ReleaseTopContext();
    ReleaseFocusedDocumentManager();
    top_recheck = false;
    need_bind = false;
  }

  void HandleEndEdit(ITfContext* context, TfEditCookie read_only_cookie,
                     ITfEditRecord* record) {
    if (closed) {
      ++counters.late_notifications_after_close;
      return;
    }
    if (context == nullptr) {
      return;
    }
    if (top_context == nullptr || !SameCanonicalContext(context, top_context)) {
      ++counters.edits_ignored_not_current;
      return;
    }
    if (!StillTopOfFocusedDocument(context)) {
      // A focus change was missed; treat this as a target change, not as an edit of the
      // current binding.
      ++counters.edits_ignored_not_current;
      AdoptCurrentContext(ContextDropReason::kFocusMoved);
      return;
    }
    BOOL in_write = FALSE;
    const HRESULT in_write_hr = context->InWriteSession(own_client_id, &in_write);
    const bool own = SUCCEEDED(in_write_hr) && in_write != FALSE;

    bool text_changed = false;
    bool selection_changed = false;
    bool record_read_failed = (record == nullptr);
    if (record != nullptr) {
      BOOL changed = FALSE;
      if (FAILED(record->GetSelectionStatus(&changed))) {
        record_read_failed = true;
      } else {
        selection_changed = changed != FALSE;
      }
      IEnumTfRanges* ranges = nullptr;
      const HRESULT text_hr =
          record->GetTextAndPropertyUpdates(TF_GTP_INCL_TEXT, nullptr, 0, &ranges);
      if (FAILED(text_hr)) {
        record_read_failed = true;
      } else if (ranges != nullptr) {
        ITfRange* range = nullptr;
        ULONG fetched = 0;
        const HRESULT next_hr = ranges->Next(1, &range, &fetched);
        if (next_hr == S_OK && fetched == 1) {
          text_changed = true;
        }
        if (range != nullptr) {
          range->Release();
        }
        ranges->Release();
      }
    }
    if (text_changed) {
      ++counters.text_changes;
    }
    if (selection_changed) {
      ++counters.selection_changes;
    }
    if (!text_changed && !selection_changed && !record_read_failed) {
      ++counters.edits_without_changes;
      return;
    }
    const SelectionSnapshot selection =
        ReadSelectionWithCookie(context, read_only_cookie);

    if (own) {
      ++counters.own_edits;
      if (!target_published) {
        ++counters.own_edits_without_target;
        return;
      }
      if (selection.ok()) {
        if (sink != nullptr) {
          ScopedDepth callback(callback_depth);
          sink->OnOwnEditCompleted(
              context, ObservedTarget{context_id, generation, published_caret_utf16},
              selection);
        }
        return;
      }
      // Our own write completed but the resulting selection is not a reliable insertion
      // point. Admission closes; a fresh read decides whether it can reopen.
      ResetSelectionRead();
      need_bind = true;
      DropPublished(ReasonForSelection(selection.status));
      return;
    }

    ++counters.external_edits;
    if (text_ownership == TextOwnershipPolicy::kHostOwned && target_published &&
        selection.ok()) {
      // The host inserted/removed its own text. That is the expected original-text stream,
      // not a loss of the target: publish the new caret while keeping the identity and
      // generation, so the engine suggestion stream can continue. No TSF call is made here.
      ++counters.host_edits_observed;
      published_caret_utf16 = selection.caret_utf16;
      if (sink != nullptr) {
        ScopedDepth callback(callback_depth);
        sink->OnHostEditCompleted(
            context, ObservedTarget{context_id, generation, published_caret_utf16},
            selection);
      }
      return;
    }
    // An external change makes the old generation unusable immediately. No TSF session is
    // started here and nothing is written: the controller's OnTargetLost only releases.
    ResetSelectionRead();
    need_bind = true;
    DropPublished(text_changed || record_read_failed
                      ? ContextDropReason::kExternalTextEdit
                      : ContextDropReason::kExternalSelectionEdit);
  }

  void RevalidateThreadFocus() {
    if (thread_mgr == nullptr) {
      return;
    }
    ++counters.focus_revalidations;
    ITfDocumentMgr* focus = nullptr;
    const HRESULT focus_hr = thread_mgr->GetFocus(&focus);
    counters.last_get_focus_hr = focus_hr;
    TraceStage("observer_poll_get_focus_hr", focus_hr);
    if (FAILED(focus_hr) || focus == nullptr) {
      if (focus != nullptr) {
        focus->Release();
      }
      TraceStage("observer_focus_none", 1);
      if (focused_dm != nullptr) {
        ++counters.focus_revalidation_changes;
        DropPublished(ContextDropReason::kNoFocusedDocument);
        ResetSelectionRead();
        ReleaseTextSink();
        ReleaseTopContext();
        ReleaseFocusedDocumentManager();
        need_bind = false;
        bind_evidence = TargetBindingEvidence::kNone;
      }
      return;
    }
    if (focused_dm == nullptr || !SameDocumentManager(focus, focused_dm)) {
      ++counters.focus_revalidation_changes;
      AdoptFocusedDocumentManager(focus);
      focus->Release();
      bind_evidence = TargetBindingEvidence::kRevalidation;
      AdoptCurrentContext(ContextDropReason::kFocusMoved);
      return;
    }
    focus->Release();
    // GetFocus may already name the document before GetTop is populated. A later
    // pump must adopt that top even if no second document-focus notification arrives.
    if (top_context == nullptr) {
      SetBindEvidenceIfNone(TargetBindingEvidence::kRevalidation);
      AdoptCurrentContext(ContextDropReason::kTopContextChanged);
    }
  }

  bool ConsumeSelectionRetry() {
    if (selection_retry_attempts >= kMaxSelectionRetryAttempts) {
      if (selection_retry_attempts == kMaxSelectionRetryAttempts) {
        ++counters.selection_retry_budget_exhausted;
        ++selection_retry_attempts;
      }
      next_selection_retry_ms = ::GetTickCount64() + 250;
      // A previously published capability must not survive an unreadable selection.
      DropPublished(ContextDropReason::kSelectionUnavailable);
    } else {
      ++selection_retry_attempts;
    }
    ++counters.selection_retries;
    return true;
  }

  void Pump() {
    if (!OnOwnerThread()) {
      return;
    }
    if (callback_depth != 0 || pump_depth != 0) {
      ++counters.reentrant_pumps_refused;
      return;
    }
    ScopedDepth pumping(pump_depth);
    ++counters.pumps;
    TraceStage("observer_pump", need_bind ? 1 : 0);
    if (closed || !subscribed) {
      return;
    }
    // Keep the recorded thread-focus facts current for diagnostics and for the next guard
    // decision. The real GetFocus revalidation below remains the authority for a target
    // change; this query is the TSF thread-focus statement and never substitutes for it.
    ReadThreadFocusFacts();
    // Defensive revalidation: if a focus notification was not delivered, the real
    // GetFocus is still the authority. This is not claimed as notification coverage.
    RevalidateThreadFocus();
    if (top_recheck) {
      top_recheck = false;
      // The Push/Pop/thread-focus notification has returned; the stack now reflects the
      // change. A notification-provided evidence value is kept when one was set.
      SetBindEvidenceIfNone(TargetBindingEvidence::kRevalidation);
      AdoptCurrentContext(ContextDropReason::kTopContextChanged);
    }
    if (!need_bind || top_context == nullptr) {
      return;
    }
    if (!selection_read_active && ::GetTickCount64() < next_selection_retry_ms) {
      return;
    }
    if (selection_read_active) {
      if (reader->Pending()) {
        return;
      }
      const SelectionSnapshot snapshot = reader->Take();
      selection_read_active = false;
      ++counters.selection_reads_completed;
      if (!snapshot.ok()) {
        ++counters.selection_refusals;
        if (RetryableSelection(snapshot.status) && ConsumeSelectionRetry()) {
          TraceStage("observer_selection_retry", static_cast<long long>(snapshot.status));
          need_bind = true;
          return;
        }
        DropPublished(ReasonForSelection(snapshot.status));
        need_bind = false;
        bind_evidence = TargetBindingEvidence::kNone;
        return;
      }
      PublishTarget(snapshot);
      return;
    }
    if (!reader->Begin(top_context)) {
      ++counters.selection_refusals;
      if (ConsumeSelectionRetry()) {
        TraceStage("observer_selection_retry_begin", 1);
        need_bind = true;
        return;
      }
      TraceStage("observer_selection_retry_exhausted", 1);
      DropPublished(ContextDropReason::kSelectionUnavailable);
      need_bind = false;
      bind_evidence = TargetBindingEvidence::kNone;
      return;
    }
    ++counters.selection_reads_begun;
    selection_read_active = true;
    if (reader->Pending()) {
      return;
    }
    const SelectionSnapshot snapshot = reader->Take();
    selection_read_active = false;
    ++counters.selection_reads_completed;
    if (!snapshot.ok()) {
      ++counters.selection_refusals;
      if (RetryableSelection(snapshot.status) && ConsumeSelectionRetry()) {
        TraceStage("observer_selection_retry", static_cast<long long>(snapshot.status));
        need_bind = true;
        return;
      }
      DropPublished(ReasonForSelection(snapshot.status));
      need_bind = false;
      return;
    }
    PublishTarget(snapshot);
  }

  void Shutdown() {
    if (closed) {
      return;
    }
    closed = true;
    counters.closed = true;
    need_bind = false;
    top_recheck = false;
    bind_evidence = TargetBindingEvidence::kNone;
    DropPublished(ContextDropReason::kClosed);
    ResetSelectionRead();
    ReleaseTextSink();
    if (thread_source != nullptr) {
      if (thread_focus_cookie != TF_INVALID_COOKIE) {
        Unadvise(thread_source, thread_focus_cookie, "observer_unadvise_thread_focus_hr");
        ++counters.thread_focus_sink_unadvises;
      }
      if (thread_cookie != TF_INVALID_COOKIE) {
        Unadvise(thread_source, thread_cookie, "observer_unadvise_thread_events_hr");
        ++counters.sink_unadvises;
      }
      thread_source->Release();
      thread_source = nullptr;
    }
    if (thread_mgr != nullptr) {
      thread_mgr->Release();
      thread_mgr = nullptr;
      ++counters.thread_mgr_releases;
    }
    ReleaseTopContext();
    ReleaseFocusedDocumentManager();
    sink = nullptr;
    sink_unknown = nullptr;
    subscribed = false;
  }

  bool Subscribe(ITfThreadMgr* thread_manager, ContextObserverSink* new_sink,
                 std::string* error) {
    if (!OnOwnerThread()) {
      if (error != nullptr) {
        *error = "observer subscription requires its owning STA";
      }
      return false;
    }
    APTTYPEQUALIFIER qualifier = APTTYPEQUALIFIER_NONE;
    counters.apartment_query_hr = ::CoGetApartmentType(&counters.apartment_type, &qualifier);
    if (FAILED(counters.apartment_query_hr) ||
        (counters.apartment_type != APTTYPE_STA && counters.apartment_type != APTTYPE_MAINSTA)) {
      if (error != nullptr) {
        *error = "observer subscription requires an initialized STA";
      }
      return false;
    }
    if (closed) {
      if (error != nullptr) {
        *error = "observer is closed";
      }
      return false;
    }
    if (subscribed) {
      if (error != nullptr) {
        *error = "observer is already subscribed";
      }
      return false;
    }
    if (thread_manager == nullptr || new_sink == nullptr) {
      if (error != nullptr) {
        *error = "null thread manager or sink";
      }
      return false;
    }
    sink = new_sink;
    thread_manager->AddRef();
    thread_mgr = thread_manager;
    ++counters.thread_mgr_addrefs;
    ITfSource* source = nullptr;
    HRESULT hr =
        thread_mgr->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&source));
    if (FAILED(hr) || source == nullptr) {
      if (error != nullptr) {
        *error = "ITfThreadMgr::QueryInterface(IID_ITfSource) failed " + HrText(hr);
      }
      Shutdown();
      return false;
    }
    DWORD cookie = TF_INVALID_COOKIE;
    hr = source->AdviseSink(IID_ITfThreadMgrEventSink, sink_unknown, &cookie);
    counters.thread_sink_advise_hr = hr;
    TraceStage("observer_advise_thread_events_hr", hr);
    TraceStage("observer_advise_thread_events_cookie", cookie);
    if (FAILED(hr) || cookie == TF_INVALID_COOKIE) {
      if (error != nullptr) {
        *error = "AdviseSink(IID_ITfThreadMgrEventSink) failed " + HrText(hr);
      }
      source->Release();
      Shutdown();
      return false;
    }
    thread_source = source;
    thread_cookie = cookie;
    ++counters.sink_advises;
    // P3.13: the thread input-focus sink is advised on the same ITfSource. A failure is
    // recorded, not hidden; the real IsThreadFocus/GetFocus revalidation below still works,
    // and its evidence is labelled as a revalidation, never as a notification.
    DWORD focus_cookie = TF_INVALID_COOKIE;
    const HRESULT focus_hr =
        source->AdviseSink(IID_ITfThreadFocusSink, sink_unknown, &focus_cookie);
    counters.thread_focus_sink_advise_hr = focus_hr;
    TraceStage("observer_advise_thread_focus_hr", focus_hr);
    TraceStage("observer_advise_thread_focus_cookie", focus_cookie);
    if (SUCCEEDED(focus_hr) && focus_cookie != TF_INVALID_COOKIE) {
      thread_focus_cookie = focus_cookie;
      ++counters.thread_focus_sink_advises;
    } else {
      thread_focus_sink_advise_failed = true;
      ++counters.thread_focus_sink_advise_failures;
    }
    subscribed = true;
    counters.subscribed = true;
    TraceStage("observer_subscribe", 1);

    // Adopt the current focus without assuming a notification will arrive for it. The
    // initial selection read and bind happen in Pump.
    bind_evidence = TargetBindingEvidence::kInitialAdoption;
    ITfDocumentMgr* focus = nullptr;
    const HRESULT focus_get_hr = thread_mgr->GetFocus(&focus);
    counters.last_get_focus_hr = focus_get_hr;
    if (SUCCEEDED(focus_get_hr) && focus != nullptr) {
      AdoptFocusedDocumentManager(focus);
      focus->Release();
      AdoptCurrentContext(ContextDropReason::kNone);
    } else {
      if (focus != nullptr) {
        focus->Release();
      }
      AdoptCurrentContext(ContextDropReason::kNone);
    }
    if (top_context == nullptr) {
      bind_evidence = TargetBindingEvidence::kNone;
    }
    TraceStage("observer_top_context", top_context != nullptr ? 1 : 0);
    return true;
  }
};

// --- the COM sinks ------------------------------------------------------------------------

class ObserverComSink final : public ITfThreadMgrEventSink,
                              public ITfTextEditSink,
                              public ITfThreadFocusSink {
 public:
  explicit ObserverComSink(std::shared_ptr<ContextObserver::State> state)
      : state_(std::move(state)) {}
  ~ObserverComSink() = default;

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
    if (object == nullptr) {
      return E_INVALIDARG;
    }
    *object = nullptr;
    if (riid == IID_IUnknown || riid == IID_ITfThreadMgrEventSink) {
      *object = static_cast<ITfThreadMgrEventSink*>(this);
    } else if (riid == IID_ITfTextEditSink) {
      *object = static_cast<ITfTextEditSink*>(this);
    } else if (riid == IID_ITfThreadFocusSink) {
      *object = static_cast<ITfThreadFocusSink*>(this);
    } else {
      return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
  }

  ULONG STDMETHODCALLTYPE AddRef() override {
    return static_cast<ULONG>(reference_count_.fetch_add(1) + 1);
  }

  ULONG STDMETHODCALLTYPE Release() override {
    const LONG remaining = reference_count_.fetch_sub(1) - 1;
    if (remaining == 0) {
      delete this;
    }
    return static_cast<ULONG>(remaining);
  }

  HRESULT STDMETHODCALLTYPE OnInitDocumentMgr(ITfDocumentMgr*) override {
    return state_->OnOwnerThread() ? S_OK : RPC_E_WRONG_THREAD;
  }

  HRESULT STDMETHODCALLTYPE OnUninitDocumentMgr(ITfDocumentMgr* document_manager)
      override {
    return Notify([&] { state_->HandleUninitDocumentManager(document_manager); });
  }

  HRESULT STDMETHODCALLTYPE OnSetFocus(ITfDocumentMgr* focus,
                                       ITfDocumentMgr*) override {
    return Notify([&] {
      TraceStage("observer_document_focus_enter", focus != nullptr);
      state_->HandleSetFocus(focus);
      ++state_->counters.focus_notification_exits;
      TraceStage("observer_document_focus_exit", focus != nullptr);
    });
  }

  HRESULT STDMETHODCALLTYPE OnPushContext(ITfContext* context) override {
    return Notify([&] { state_->HandlePushPop(context, true); });
  }

  HRESULT STDMETHODCALLTYPE OnPopContext(ITfContext* context) override {
    return Notify([&] { state_->HandlePushPop(context, false); });
  }

  HRESULT STDMETHODCALLTYPE OnEndEdit(ITfContext* context, TfEditCookie read_only,
                                      ITfEditRecord* record) override {
    return Notify([&] { state_->HandleEndEdit(context, read_only, record); });
  }

  HRESULT STDMETHODCALLTYPE OnSetThreadFocus() override {
    return Notify([&] { state_->HandleThreadFocus(true); });
  }

  HRESULT STDMETHODCALLTYPE OnKillThreadFocus() override {
    return Notify([&] { state_->HandleThreadFocus(false); });
  }

 private:
  template <typename Callback>
  HRESULT Notify(Callback callback) {
    if (!state_->OnOwnerThread()) {
      return RPC_E_WRONG_THREAD;
    }
    // Shutdown inside a listener can return both advice and observer references.
    // Keep this callback adapter alive until its stack has fully unwound.
    AddRef();
    const auto release = [](ObserverComSink* self) { self->Release(); };
    const std::unique_ptr<ObserverComSink, decltype(release)> lifetime(this, release);
    ScopedDepth notifying(state_->callback_depth);
    callback();
    return S_OK;
  }

  std::atomic<LONG> reference_count_{1};
  std::shared_ptr<ContextObserver::State> state_;
};

// --- ContextObserver ----------------------------------------------------------------------

ContextObserver::ContextObserver(ContextRegistry& registry, TfClientId own_client_id,
                                 ThreadFocusPolicy thread_focus_policy,
                                 TextOwnershipPolicy text_ownership)
    : state_(std::make_shared<State>(registry, own_client_id, thread_focus_policy,
                                     text_ownership)) {
  auto* com_sink = new ObserverComSink(state_);
  state_->sink_unknown =
      static_cast<IUnknown*>(static_cast<ITfThreadMgrEventSink*>(com_sink));
  // One owning reference is kept by the observer; TSF's own reference (if it takes one)
  // is released by UnadviseSink.
  sink_object_ = com_sink;
}

ContextObserver::~ContextObserver() {
  // Destruction cannot be silently ignored: member destruction would release STA COM
  // resources on the wrong thread. The owning host must schedule destruction on its STA.
  if (!state_->OnOwnerThread()) {
    std::terminate();
  }
  Shutdown();
}

bool ContextObserver::Subscribe(ITfThreadMgr* thread_manager, ContextObserverSink* sink,
                                std::string* error) {
  return state_->Subscribe(thread_manager, sink, error);
}

void ContextObserver::SetSink(ContextObserverSink* sink) {
  if (state_->OnOwnerThread() && !state_->closed) {
    state_->sink = sink;
  }
}

void ContextObserver::Shutdown() {
  if (state_ == nullptr || !state_->OnOwnerThread()) {
    return;
  }
  state_->Shutdown();
  if (sink_object_ != nullptr) {
    sink_object_->Release();
    sink_object_ = nullptr;
  }
}

bool ContextObserver::closed() const { return !state_->OnOwnerThread() || state_->closed; }

void ContextObserver::Pump() { state_->Pump(); }

HANDLE ContextObserver::PendingSelectionEvent() const {
  if (!state_->OnOwnerThread() || state_->closed || !state_->selection_read_active) {
    return nullptr;
  }
  return state_->reader->CompletionEvent();
}

void ContextObserver::RequestRebind() {
  if (!state_->OnOwnerThread() || state_->closed || !state_->subscribed || state_->top_context == nullptr) {
    return;
  }
  state_->need_bind = true;
  state_->SetBindEvidenceIfNone(TargetBindingEvidence::kRevalidation);
}

bool ContextObserver::has_current_context() const {
  return state_->OnOwnerThread() && !state_->closed && state_->subscribed && state_->top_context != nullptr;
}

TargetRevalidation ContextObserver::Revalidate(ITfContext* context,
                                               std::uint64_t context_id,
                                               std::uint64_t generation) {
  return state_->RevalidateTarget(context, context_id, generation);
}

std::shared_ptr<TargetWriteGuard> ContextObserver::CreateWriteGuard() {
  // The callback runs later (possibly after Shutdown). A weak reference makes a destroyed
  // observer state answer "not current" instead of dereferencing a stale pointer.
  const std::weak_ptr<State> weak = state_;
  const DWORD owner_thread_id = state_->owner_thread_id;
  return MakeTargetWriteGuard(
      [weak, owner_thread_id](ITfContext* context, std::uint64_t context_id,
                              std::uint64_t generation) {
        if (::GetCurrentThreadId() != owner_thread_id) {
          return false;
        }
        const std::shared_ptr<State> state = weak.lock();
        if (!state) {
          return false;
        }
        return state->RevalidateTarget(context, context_id, generation).ok();
      });
}

ContextObserverSnapshot ContextObserver::Snapshot() const {
  if (!state_->OnOwnerThread()) {
    ContextObserverSnapshot refused;
    refused.access_hr = RPC_E_WRONG_THREAD;
    refused.closed = true;
    refused.owner_thread_id = state_->owner_thread_id;
    return refused;
  }
  ContextObserverSnapshot snapshot = state_->counters;
  snapshot.subscribed = state_->subscribed;
  snapshot.closed = state_->closed;
  snapshot.has_published_target = state_->target_published;
  if (state_->target_published) {
    snapshot.target = ObservedTarget{state_->context_id, state_->generation,
                                     state_->published_caret_utf16,
                                     state_->last_bind_evidence};
  }
  snapshot.thread_sink_cookie = state_->thread_cookie;
  snapshot.thread_focus_sink_cookie = state_->thread_focus_cookie;
  snapshot.text_sink_cookie = state_->text_cookie;
  snapshot.text_sink_advised = state_->text_source != nullptr &&
                               state_->text_cookie != TF_INVALID_COOKIE;
  snapshot.thread_sink_advised =
      state_->thread_source != nullptr && state_->thread_cookie != TF_INVALID_COOKIE;
  snapshot.thread_focus_sink_advised =
      state_->thread_source != nullptr &&
      state_->thread_focus_cookie != TF_INVALID_COOKIE;
  snapshot.thread_focus_sink_advise_failed =
      state_->thread_focus_sink_advise_failed;
  snapshot.has_top_context = state_->top_context != nullptr;
  snapshot.last_bind_evidence = state_->last_bind_evidence;
  snapshot.thread_focus_policy = state_->policy;
  snapshot.thread_focus_query_ok = state_->thread_focus_query_ok;
  snapshot.thread_focus_query_value = state_->thread_focus_query_value;
  snapshot.thread_focus_query_hr = state_->thread_focus_query_hr;
  snapshot.win32_thread_focus = state_->win32_thread_focus;
  snapshot.awaiting_bind = state_->need_bind;
  snapshot.selection_read_pending =
      state_->selection_read_active && state_->reader->Pending();
  snapshot.registry = state_->registry->Diagnostics();
  snapshot.selection_reader = state_->reader->Diagnostics();
  return snapshot;
}

}  // namespace context
}  // namespace tsf
}  // namespace epocanva
