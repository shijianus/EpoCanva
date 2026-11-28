# Windows usable M1 — binding milestone

## Environment
Windows x64, MSVC 19.44, SDK 10.0.26100.0, C++17. Development branch
`codex/windows-usable-m1`, starting at `8939db57f21e7578bd6e821a074366ab8202d8b2`.
One reused build directory: `build/m1-product`; approximately 99 GiB free on D:.

## Changed files
- `platforms/windows/tsf_context/context_observer.cc`
- `platforms/windows/tsf_coordinator/coordinator.cc`
- `platforms/windows/tsf_coordinator/coordinator.h`
- `platforms/windows/tsf_product/text_service_controller.cc`
- `platforms/windows/tsf_product/product_test_seam.cc`
- `platforms/windows/tsf_product/product_test_seam.h`
- `tests/windows/tsf_context_observer/observer_tests.cc`
- `tests/windows/tsf_product/product_sink_tests.cc`
- `platforms/windows/product/CMakeLists.txt`
- `data/manifests/product-test-inventory.json`
- `docs/reports/windows-usable-m1-binding.md`

## Design and source evidence
`ContextObserver::State::Pump/ConsumeSelectionRetry` now retain recovery after
20 fast attempts, with a 250 ms retry interval. `RevalidateThreadFocus` adopts a
late top context even without another document notification. Permission Unknown
remains denied, but is rechecked. A recovered permission creates a new binding
generation and worker capability; revoked capabilities are never re-enabled.

Stress failures reproduced on cycles 36, 34 and 33. The final reproduction showed
GetFocus returning a different document and UnsupportedShape, not a slow engine.
The test host now associates its real HWND with its TSF document and restores the
previous association at teardown. See `BeginCase/EndCase` and the SDK's
`msctf.h` ITfThreadMgr::AssociateFocus/GetFocus declarations. UnsupportedShape
remains rejected. This explains the newly reproduced failure, without claiming
that every historical timeout had the same cause.

Live target validation gathers GetFocus/GetTop evidence before classifying a
revoked publication; the final generation check still rejects stale writes.
Alternatives rejected: accepting Unknown, resetting revoked worker flags,
forcing a foreign focused document, removing assertions, unlimited fast polling.

## Commands and observed exit codes
From the repository root, using the installed VS CMake tools:
- `./tools/product/build_product.ps1 -RepoRoot D:\EpoGO -BuildDir D:\EpoGO\build\m1-product -SkipTests`: 0 (build_only receipt).
- `cmake --build build/m1-product --config Release --parallel 4`: incremental builds completed with 0; see build-binding logs.
- `ctest --test-dir build/m1-product -C Release -R '^product.integration.sink_binding_stress$' --output-on-failure --output-junit binding-stress.xml`: 0, 200.32 seconds.
- `ctest --test-dir build/m1-product -C Release -R '^windows.tsf_context_observer.|windows.tsf_coordinator' -E 'real_focus' --output-on-failure --output-junit binding-regression.xml`: 0, 53.46 seconds.
- Earlier stress attempts: 14; earlier coordinator subset: 8 (75/76), isolated focus revalidation: 8. These failures are retained in build logs and superseded only by the actual corrected runs.

## Results
50/50 alternating English/Chinese host lifetimes, real candidate queries and
selections, including deferred locks and transient unavailable selection/metadata.
Each cycle ends bound=1, permission=0 (Allowed), failures=0. Raw full output:
`build/m1-product/binding-stress-passed.log`. Observer/coordinator regression:
91/91, zero failures. Registered product test contract: 268 tests, passed.

## Unfinished and risks
This is only milestone 1. Selection replacement, French cold latency, learning
lifecycle, real desktop focus, full three-suite regression and current-SHA
packaging are not yet accepted. No installed application test is claimed.

## Next milestone blockers
None for selection implementation. Foreground authorization must be measured in
milestone 5; no owner approval or desktop-focus evidence is invented.
