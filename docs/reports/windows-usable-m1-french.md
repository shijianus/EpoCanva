# Windows M1: first-prefix French latency

## Environment and scope

Windows x64, MSVC 2022, C++17, Release, Python 3.14.3. Repository `D:/EpoGO`,
branch `codex/windows-usable-m1`; fixed product build root `build/m1-product`
and its backend subtree. D: had 106,647,965,696 free bytes at resumption.
No installation, network runtime, dependency changes in place, or system changes.

## Implementation and source evidence

The measured bottleneck was native Hunspell suggestion, not the lexical engine,
mutex wait, validation or serialization. In the pinned source, `suggestmgr.cxx`
`mapchars` / `map_related` (lines 418 onward before this patch) recursively expand
case/accent MAP alternatives and call `checkword`; `ngsuggest` (lines 1183 onward)
then scans roots, repeatedly decoding/lowercasing and calculating ngram membership.
The French affix grammar has no suffix-to-suffix continuation transitions.

0002 builds a conservative root/suffix prefix index and native Unicode ngram
postings at dictionary load. Native validation and ordered traversal remain;
unsupported grammars or allocation caps fall back to native search as a whole.
No work budget was reduced. Dictionary mutation invalidates indexes. Increasing
the existing query-result cache was rejected: it cannot fix a new prefix.

The evaluator records the actual first query before warmup, distinct profile/prefix
samples, numeric phase timings, and an observed cache-hit flag. Existing schema-v3
and quality-policy-v2 keys remain compatible. Historic evidence without new fields
is unmeasured, not silently classified as cache hits.

## Measurements

134 distinct synthetic French prefixes, one warmup and two measured repeats each.
Resource loading is excluded from query latency and separately measured. The final
report uses the evaluator's existing nearest-rank percentiles, consistently on
before/after data. Earlier progress messages used interpolated percentiles.

| Measurement (ms) | P50 | P95 | P99 |
|---|---:|---:|---:|
| Original first prefix | 43.7013 | 11129.0594 | 19742.4180 |
| Prefix index only | 36.2454 | 96.9920 | 106.1580 |
| Prefix + ngram indexes, final | 26.0932 | 49.3876 | 62.9065 |
| Actual warm cache hit, final (268 samples) | 6.0096 | 10.6016 | 11.9724 |
| Final lexical phase | 0.0638 | 1.7182 | 2.6457 |
| Final mutex wait | 0.0004 | 0.0007 | 0.0009 |
| Final native suggest | 20.5228 | 40.2611 | 54.7789 |
| Final result copy | 0.0025 | 0.0090 | 0.0137 |

Final resource load 4037.7818 ms; peak working set 471,359,488 bytes (all 13
resource profiles loaded). Original load was about 2903 ms / 428 MB. Indexing
trades bounded startup memory/work for input latency. The P99 remains above 50 ms;
this corpus does not establish a worst-case latency guarantee.

No original candidate was removed in the 134 cases. Three long-prefix cases gain
candidates that the original deterministic budget cut off; the original top
expected candidate remains. All 134 final candidate rows exactly match the prior
prefix+ngram run. This is not claimed as byte equality with the original truncated
menus. Production native parity and fallback/mutation tests passed.

## Commands and observed results

Commands run from repository root; cmake/ctest resolved to the installed VS 2022
tools. Full output is retained under the single build root.

* `cmake -S tools/backend -B build/m1-product/backend -DEPOCANVA_BACKEND_WITH_FRENCH_DICTIONARY=ON`: exit 0.
* `cmake --build build/m1-product/backend --config Release --parallel 2`: exit 0.
* `ctest --test-dir build/m1-product/backend -C Release -R 'french.dictionary|candidate.evaluation' --output-on-failure --output-junit D:/EpoGO/build/m1-product/french-regression.xml`: exit 0, 17/17.
* `C:/Python314/python.exe -B tests/candidate_evaluation/test_evaluate_candidates.py`: initial exit 1 because the new test incorrectly assumed interpolation; corrected to the unchanged nearest-rank policy, then exit 0, 72/72.
* `build/m1-product/backend/candidate-evaluation-tests/Release/epocanva_candidate_eval_cli.exe --resources build/product-resources/product --cases build/m1-product/fr-unique-prefixes.jsonl --language fr --output build/m1-product/fr-final.jsonl --warmup-queries 1 --repeat 2`: exit 0, 134 cases.
* Earlier product evaluator runs with the same cases/options writing `fr-before.jsonl`, `fr-after.jsonl`, `fr-indexed.jsonl`: exit 0 each.
* `C:/Python314/python.exe -B build/m1-product/summarize-french.py`: exit 0; output `fr-metrics.json` includes phase percentiles and comparisons.
* Full `ctest --test-dir build/m1-product/backend -C Release --output-on-failure`: initially exit 8, 60/61; the existing CTest environment-restore issue dropped an empty `GIT_CONFIG_VALUE_0` and broke fixture Git commands. Running the same suite through existing `C:/Python314/python.exe -B tools/ci/preserve_git_environment.py -- ctest ... --output-junit D:/EpoGO/build/m1-product/backend-m3-final.xml` returned exit 0, **61/61**, 78.59 seconds. No assertion was changed for this issue.

## Files added or modified

* `data/manifests/backend-hunspell.sources.json`
* `docs/build/bootstrap.md`
* `docs/reports/windows-usable-m1-french.md`
* `engine/backend/backend_api.cc`
* `engine/backend/test_observation.h`
* `engine/french_dictionary/CMakeLists.txt`
* `engine/french_dictionary/dictionary.cc`
* `engine/french_dictionary/dictionary.h`
* `tests/candidate_evaluation/candidate_eval_cli.cc`
* `tests/candidate_evaluation/test_evaluate_candidates.py`
* `tests/french_dictionary/CMakeLists.txt` (header include only; no registration changes)
* `tests/french_dictionary/main.cc`
* `third_party/patches/0002-hunspell-map-prefix-index.patch`
* `tools/backend/evaluate_candidates.py`

Build-only measurements, logs and executables are not committed. The inventory's
product registration list is unchanged. Remaining milestones are learning lifecycle,
real foreground validation, current clean-SHA full regressions and installation.

The small five-language baseline evaluator was also executed (`--mode baseline
--runs 1 --repeat 2 --warmup-queries 1 --bootstrap-replicates 100`, current harness,
`data/eval/candidate-v1/cases`, product resource root). First attempt exited 1:
the supplied resource data directory lacked `default.yaml`. With the current
binding-stress staged data directory it exited 0 and wrote results. This exposed
an existing evaluator variable-shadowing bug: the per-language output dictionary
overwrote the set of available schemes after English, falsely excluding the other
13 cases. A one-variable fix keeps those two meanings separate. The actual rerun
measured all 15 cases with no case-level failures. Its **quality gate remains failed**
because this smoke corpus/run protocol does not meet qualification requirements.
This is diagnostic evidence only. No quality gate or policy was weakened.
