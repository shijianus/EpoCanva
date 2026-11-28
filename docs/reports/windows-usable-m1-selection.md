# Windows usable M1 — selection milestone

## Environment
Same Windows x64/MSVC environment and fixed build root as the binding milestone.
The standalone edit-layer tests require their own CMake source root; their one
reused subtree is `build/m1-product/edit-layer`. No dependency installation.

## Changed files
- `platforms/windows/tsf_context/context_observer.cc`
- `platforms/windows/tsf_context/context_observer.h`
- `platforms/windows/tsf_context/selection_reader.cc`
- `platforms/windows/tsf_context/selection_reader.h`
- `platforms/windows/tsf_coordinator/coordinator.cc`
- `platforms/windows/tsf_coordinator/coordinator.h`
- `platforms/windows/tsf_coordinator/observed_binding.cc`
- `platforms/windows/tsf_edit/composition_writer.cc`
- `platforms/windows/tsf_edit/composition_writer.h`
- `platforms/windows/tsf_edit/edit_plan.cc`
- `platforms/windows/tsf_edit/edit_plan.h`
- `platforms/windows/tsf_edit/edit_result.cc`
- `platforms/windows/tsf_edit/edit_result.h`
- `tests/editor_reference_model/main.cc`
- `tests/editor_reference_model/test_stress_contract.py`
- `tests/windows/tsf_context_observer/observer_tests.cc`
- `tests/windows/tsf_coordinator/observer_binding_tests.cc`
- `tests/windows/tsf_edit/composition_tests.cc`
- `tests/windows/tsf_edit/test_text_store.cc`
- `tests/windows/tsf_edit/test_text_store.h`
- `tools/product/verify_stress_reference_model.py`
- `docs/reports/windows-usable-m1-selection.md`

## Design and verified sources
`selection_reader.cc` reads up to two selections via real ITfContext::GetSelection;
only one ordered ACP range with a defined active end is accepted. The snapshot
retains both UTF-16 endpoints and active caret. Observer and observed coordinator
binding propagate them into immutable Begin/Commit plans. Multiple/interim ranges
remain UnsupportedShape. Live write sessions compare both endpoints to the plan;
stale plans cannot replace a newly selected range.

`composition_writer.cc` validates scalar boundaries at BOTH ends, starts a real
TSF composition over a selection or uses InsertTextAtSelection for direct commit,
and explicitly collapses the caret to the replacement's end. A successful text
write followed by a failed SetSelection is FailedAfterMutation, never Applied or
silently replayed. Cancel deletes only the new owned composition; it does not
retain private selected text for rollback. Host Undo restores prior text/selection;
composition ownership is ended. Relevant SDK contracts: msctf.h GetSelection,
ITfRange::Collapse, ITfContextComposition::StartComposition, InsertTextAtSelection.
Actual store behavior is checked through test_text_store.cc and real msctf.dll.

Rejected alternatives: silently collapse the original range; accept split surrogate
endpoints; reuse a stale caret; restore unknown text after a failed write; call
selection refusal a passing replacement test. ReplaceToken suggestion replacement
continues to require its exact collapsed caret and matching expected token.

## Commands and observed exit codes
Using the VS-bundled cmake/ctest, from repository root:
- `cmake --build build/m1-product --config Release --parallel 4`: 0 after fixes.
- `ctest --test-dir build/m1-product -C Release -R '^editor.reference_model.' --output-on-failure --output-junit selection-model.xml`: 0, 5/5, 25.39 seconds.
- `ctest --test-dir build/m1-product -C Release -R '^windows.tsf_context_observer.|windows.tsf_coordinator' -E 'real_focus' --output-on-failure --output-junit selection-final-regression.xml`: 0, 91/91, 55.86 seconds.
- `cmake -S platforms/windows/tsf_edit -B build/m1-product/edit-layer -G "Visual Studio 17 2022" -A x64`: 0.
- `cmake --build build/m1-product/edit-layer --config Release --parallel 4`: 0.
- `ctest --test-dir build/m1-product/edit-layer -C Release --output-on-failure --output-junit edit-layer.xml`: 0, 30/30, 10.87 seconds.
- Initial selection regression: 8, 78/79; independent oracle detected retained noncollapsed selection at operation 89. This led to the explicit caret update. The focused executable returned 2, not a claimed pass.
- One intermediate build returned 1 for an incorrectly named test enum; corrected before the successful builds.

## Results
Independent scalar oracle: 500,000 generated operations across five seeds, zero
text/selection/composition mismatches, zero live stores and advised store sinks on
all five teardowns. Emoji and supplementary Han are in the corpus. Real write tests
cover replacement composition, cancellation, direct commit and either endpoint
splitting a surrogate pair. Real observer tests retain interim/multiple-selection
refusal. Coordinator integration replaces an emoji plus supplementary Han selection
with a typed composition through the observer binding. Failure/replay negative
controls passed. Raw measurement: `build/m1-product/editor_reference_model_tests/editor-report.json`.

## Unfinished and risks
Native application Undo grouping is host-owned; the independent oracle verifies
controlled application Undo, not installed Word/Notepad behavior. That remains in
the final desktop acceptance. French latency, learning lifecycle, foreground test,
full three-suite current-SHA receipt and packages remain to be completed.

## Next milestone blockers
None for profiling the French backend. No CMake test registration changed in this
milestone; the product inventory registration remains 268 tests.

## Full-root follow-up

The later full Root Debug run returned exit 8, 107/108: the older composition
plan oracle in `tests/reference_model/main.cc` still expected
SelectionNotCollapsed for every noncollapsed range. Its independent expectation
now rejects reversed UTF-16 endpoints and accepts ordered single ranges, matching
the new selection contract. No assertion was removed. After rebuilding Root Debug
(exit 0), `ctest --test-dir build/m1-product/root -C Debug -R
'^composition.core.reference_model' --output-on-failure` returned exit 0, 3/3,
including five seeds / 500000 operations. Full-suite rerun remains required.
