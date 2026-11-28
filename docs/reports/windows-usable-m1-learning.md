# Windows M1 learning lifecycle

## Environment

Windows x64, MSVC 2022, Release/C++17; fixed `build/m1-product` and backend subtree.
D: free space remained over 106 GB. No installation, elevation, network dependency
fetch or real-user learning writes. All learning fixtures remain below build/.

## Design

Product learning defaults OFF. Startup reads consent but never grants it from a
settings flag. Explicit Settings opt-in creates a private, atomic consent record;
the runtime retains its generation. Every queued worker acknowledgement carries
that original generation. The repository checks it before opening a namespace
and again under a cross-process directory lock held through atomic publication.
Regrant increments the generation, so old queued work cannot acquire new consent.

Opt-out and Clear publish a durable deny before deleting all records, backups,
quarantines and staged records. A crash during cleanup leaves consent disabled;
a subsequent grant first finishes cleanup. A successful revoke is a linearization
barrier. A contending operation returns Busy and the UI reports failure/retry; it
never reports an incomplete revoke as success. Empty locks and consent metadata
remain for safe coordination; learning content is removed, not claimed securely
erased from filesystem journals/backups.

The existing executor is the asynchronous queue: no second persistence thread or
unbounded queue was added. Confirmed explicit selections are still the only product
learning event. Worker callbacks recheck the live observed-field capability at
every persistence step. Field revocation first clears the capability then joins the
acknowledgement publication barrier. No COM object crosses threads; no raw input,
ordinary commit, deletion/backspace, password/OTP/Unknown field is a learning signal.

This is an architectural/application capability, not an OS-enforced field lock or
network sandbox. A normal Windows TSF DLL is not OS-sandboxed away from networking;
the runtime/dependencies must remain free of network calls. Android, deferred here,
can enforce its separate network prohibition by omitting INTERNET permission.

Existing secure DACL, pinned directory handles, temp-file write + FlushFileBuffers
+ handle-based atomic rename are reused (`windows_learning_repository.cc`,
Transaction::Open/Publish). The public C ABI version stays 1; the scoped worker
policy is internal C++. Direct trusted backend API tests retain their existing
explicit learning contract. Default product configuration and quality-policy-v2
`product_learning_writes=false` remain unchanged. Capability availability in Settings
is now distinct from default write permission.

Rejected: enabling the old boolean alone, asynchronous callbacks with copied Normal
permission, deleting files without revoking generations, silently retrying events
after an uncertain commit, or claiming a Windows OS field lock.

## Executed validation

Commands from repository root. cmake/ctest are installed VS 2022 tools. CTest runs
use `C:/Python314/python.exe -B tools/ci/preserve_git_environment.py --` to preserve
the inherited Git environment for fixture tests.

* `cmake --build build/m1-product --config Release --parallel 2`: initial compile exits 1 (MSVC Concurrency namespace collision from future header, missing include roots); corrected, final exit 0.
* `ctest --test-dir build/m1-product -C Release -R 'learning.repository|product.*settings|product.*deployment|product.*unified|windows.tsf_coordinator' --output-on-failure --output-junit D:/EpoGO/build/m1-product/learning-final.xml`: exit 0, **95/95**.
* `cmake --build build/m1-product/backend --config Release --parallel 2`: exit 0.
* `ctest --test-dir build/m1-product/backend -C Release -R '^backend.learning.' --output-on-failure`: initial exit 8 because the new test incorrectly expected success after live privacy revocation; corrected to require PRIVACY_DENIED plus consumed acknowledgement. Final exit 0, **2/2**.
* `cmake --build build/m1-product --config Release --target epocanva_learning_repository_tests epocanva_product_extended_settings_tests --parallel 2`: exit 1, first target built but second name was wrong. Correct target `epocanva_extended_settings_tests` built with exit 0.
* After the corrupt-consent clear fix, `ctest --test-dir build/m1-product -C Release -R '^learning.repository.' --output-on-failure`: exit 0, **14/14**, 3.75 seconds.

Lifecycle coverage is in the existing revocation case: zero default filesystem
objects, explicit grant, restart generation/count restoration, isolated roots,
parked async work invalidated across revoke+regrant, an actual staged transaction
with concurrent revoke, live privacy cancellation, incomplete-cleanup recovery,
and corrupt-consent fail-closed clearing. Existing ACL, concurrent-process,
kill-mid-transaction and fault tests also execute. The real backend integration
selects/copies/acknowledges a candidate with default, granted, restarted, field-revoked
and consent-revoked policies; counts cannot reappear under an old generation.

## Files

* `engine/backend/backend_api.cc`
* `engine/backend/learning_access.h`
* `engine/data_store/windows_learning_repository.cc`
* `engine/data_store/windows_learning_repository.h`
* `platforms/windows/engine_executor/backend_config.h`
* `platforms/windows/engine_executor/unified_engine_backend.cc`
* `platforms/windows/product/product_engine_config.cc`
* `platforms/windows/product/product_learning.cc`
* `platforms/windows/product/product_learning.h`
* `platforms/windows/product/product_settings.cc`
* `platforms/windows/product/product_settings.h`
* `platforms/windows/product/settings_window.cc`
* `platforms/windows/product/tests/extended_settings_tests.cc`
* `platforms/windows/tsf_coordinator/backend_integration.cc`
* `tests/backend/learning_integration.cc`
* `tests/learning_repository/main.cc`
* `docs/reports/windows-usable-m1-learning.md`

No CMake registrations changed. Remaining limits: opting in requires restarting
typing apps; opt-out/clear are immediate after successful completion. Field revoke
may wait for a bounded in-flight persistence operation to abort/finish, while
candidate searches never take that mutex. No real second Windows account or
installed desktop app was exercised here; user isolation is checked through root
separation and secure ACL refusal tests. Malformed consent stays denied after Clear
instead of automatically authorizing a new generation. Foreground/full clean-SHA
verification and MSI/EXE installation remain separate milestones.
