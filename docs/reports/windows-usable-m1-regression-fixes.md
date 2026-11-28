# Windows M1 regression follow-up

Environment: Windows x64, ordinary user token, installed VS 2022 and Python,
fixed `build/m1-product` with root/backend subtrees. D: remained above 100 GB free.
Existing `build/librime-english` was reused for the required engine rebuild; no
dependency installation, upstream edits or system configuration changes occurred.

The product owner explicitly approved the four controlled-editor resource limits
in this task on 2026-11-28. `docs/approvals/m1-owner-decisions.json` retains that
decision and `tests/editor_reference_model/resource-policy.json` binds its digest.
This approval does not cover full-product memory, public release or real-host use.

Full regression exposed three integration omissions, all fixed without weakening
assertions or changing release validation scripts:

* Removed temporary mismatch printing from the editor oracle's strict process
  output. Negative mutation detection, replay minimization and exit codes remain.
* Updated the French language-readiness reference to the actual optimized Hunspell
  source-manifest hash and byte count.
* Restricted product permission recovery to an idle, open coordinator with no
  replacement awaiting accounting. An uncertain document write revokes backend
  access too; the previous recovery condition rebound before ResolveReplacement,
  discarding its terminal outcome. Recovery now preserves that outcome and the
  context's uncertainty latch. Existing fault tests still require one write, no
  rollback/replay, exactly three lost UTF-16 code units, blocked enhancements,
  uninterrupted host text and recovery in a fresh context. Diagnostics contain
  only statuses, HRESULTs and UTF-16 code-unit counts, never user text.

Commands below were actually run from the repository root. CTest/PowerShell
commands use the existing `python -B tools/ci/preserve_git_environment.py --`
launcher. Exact machine-local paths and raw output remain in the named logs.

| Command | Observed result |
| --- | --- |
| `python -B tests/editor_reference_model/test_stress_contract.py` | exit 0, 37 tests |
| `tools/build_librime_baseline.ps1 -RepoRoot D:/EpoGO -Mode english-completion` | first exit 1: Get-FileHash unavailable in the child shell; rerun after explicit import of the installed Microsoft.PowerShell.Utility module exited 0 |
| `tools/product/build_product.ps1 -RepoRoot D:/EpoGO -BuildDir D:/EpoGO/build/m1-product -SkipTests` | initial exit 1: stale engine source receipt; after actual engine rebuild exit 0, build_only |
| `ctest --test-dir build/m1-product/root -C Debug --no-tests=error --output-on-failure --output-junit D:/EpoGO/build/m1-product/root-ebf06c4.xml` | exit 0, 108/108 at ebf06c4 |
| `ctest --test-dir build/m1-product/backend -C Release --no-tests=error --output-on-failure --output-junit D:/EpoGO/build/m1-product/backend-ebf06c4.xml` | exit 0, 61/61; console log retained, requested XML absent on inspection, so not claimed as retained XML evidence |
| `ctest --test-dir build/m1-product -C Release -E '^windows.tsf_context_observer.real_focus$' --no-tests=error --output-on-failure --output-junit D:/EpoGO/build/m1-product/product-nonforeground-current.xml` | exit 8, 265/267; discovered stale French reference and uncertain-write recovery failure. This diagnostic run spanned source fixes and is not a current-SHA receipt |
| `ctest --test-dir build/m1-product -C Release -R '^product.policy.release_gate_normal$' --no-tests=error --output-on-failure` | corrected reference: exit 0, 1/1, 215.81 seconds |
| `ctest --test-dir build/m1-product -C Release -R '^product.integration.sink_replacement_faults$' --no-tests=error -V` | diagnostic exit 8; corrected recovery exit 0, 1/1, 9.69 seconds |
| `tools/product/run_stress_reference_model.ps1 -RepoRoot D:/EpoGO -BuildDir D:/EpoGO/build/m1-product -Development` | first exit 1: extra diagnostic output; corrected exit 0, 500000 operations, zero differences/live stores/live sinks, all four approved resource limits passed |
| `tools/installer/build_helper.ps1 -RepoRoot D:/EpoGO -BuildDir D:/EpoGO/build/m1-product` | exit 0; helper policy test passed, verified helper receipt |

The diagnostic product run repeated binding stress successfully: 50/50 in 234.29
seconds. Raw output is in `product-nonforeground-current.log` and the CTest log;
the earlier detailed 50-cycle trace is `binding-stress-passed.log`. The corrected
uncertain-write trace is `uncertain-fixed.log`: status=4, outcome=5, gate=1,
expected_utf16=3, losses_utf16=3. The editor resource assessment is in
`stress-reference-model/run-20261128T122125803Z-9abd2ece7a1140ccb209025e94700ecb/`:
peak working set 15552512 bytes, private peak 3620864 bytes, retained growth
155648/81920 bytes. Development evidence is not package-bound acceptance.

Files changed in this follow-up: `docs/approvals/m1-owner-decisions.json`,
`tests/editor_reference_model/resource-policy.json`,
`tests/editor_reference_model/main.cc`, `data/manifests/language-readiness.json`,
`platforms/windows/tsf_product/text_service_controller.cc`,
`tests/windows/tsf_product/product_sink_tests.cc`, and this report. No CMake test
registrations changed; the product inventory remains 268 tests.

Remaining: immutable final-SHA product verification, genuine foreground 10/10,
staging/MSI/EXE and package-bound acceptance. The desktop command in
`docs/reports/windows-usable-m1-foreground.md` is required because Windows denied
the background foreground request. No current MSI/EXE or installed Notepad,
browser or Word typing is claimed. The five-minute manual checklist is prepared
in `docs/testing/windows-m1-five-minute-smoke.md`.
