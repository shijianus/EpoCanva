# ACCELERATED-PRODUCT-02C — Android English IME

**PARTIAL · 2026-12-14** · `codex/accelerated-android-ime`

| Gate | Observed result |
| --- | --- |
| ANDROID_NATIVE_PASS | API 24 arm64-v8a and x86_64 cross-builds. C++ tests executed on Windows x64. |
| ANDROID_JNI_PASS | Checked JDK host VM, 1,118 checks including 1,024 repeated snapshots. Both packaged ELFs expose all eight methods. ART execution is outstanding. |
| ANDROID_APK_BUILD_PASS | Offline Debug IME and separate interactive editor fixture. Both verified. |
| ANDROID_INTERNAL_IME_PASS | **Not established.** Neither emulator attempt reached Android boot. No device run. |

The tested implementation is `db68be8cb8ecf6e06171dd8360cabbc9d7c38970`, including `d3c93907805a0ebac52b8ee6dfe7db7b8514ff87`. The evidence commit changes documentation only. The two parents of merge `6cec86d2d1d44f237591d468601bc675287d7a8e` are the requested Windows base `2a97a3dfef97dc72e11ecd988d0375cc5d658e49` and Unicode `627c452b181da4fae2d7bf35cc7f4ea1aaf07f08`, in that order. The root CMake conflict was resolved by keeping both test registrations. No M1 merge or release.

## 1. Environment and handoff

The initial `git worktree list`, Android branch checks, remote head query, build artifact search and process check found no Android task worktree, branch, earlier Android package, native checkpoint or active Android build to resume. The initial combined probe timed out and was repeated with a narrower status query. A separate C-drive worktree was created because the suggested drive initially had about 281 MiB free. Existing product assets were read and copied by digest. Other worktrees were left untouched.

| Component | Observed version or setting |
| --- | --- |
| Build host | Windows x64, VS 2022, MSVC 19.44, Windows SDK 10.0.26100.0 |
| Android NDK | 25.1.8937393, Clang 14.0.6, C++17 with extensions off, static libc++ |
| Targets | `aarch64-none-linux-android24`, `x86_64-none-linux-android24` in generated Ninja rules |
| Android SDK | min 24, compile/target 35, Build Tools 35.0.0 |
| Java | JDK 21.0.6, Android source/target 17 |
| Build tools | Gradle 8.14, AGP 8.11.1, CMake 3.31.6-msvc6, Ninja 1.12.1 |
| Emulator | 36.4.9, Android 36.1 Google Play x86_64 revision 4, Platform Tools 36.0.2 |

## 2. Files

Changes relative to the Windows base, including the pinned merge and this evidence commit, grouped by origin.

```text
.gitattributes
CMakeLists.txt
data/manifests/unicode-grapheme.sources.json
data/unicode/LICENSE.txt
docs/reports/ACCELERATED-PRODUCT-01B.md
engine/unicode/CMakeLists.txt
engine/unicode/boundary_map.cc
engine/unicode/boundary_map.h
engine/unicode/editing.cc
engine/unicode/editing.h
engine/unicode/grapheme_data.inc
tests/editor_reference_model/CMakeLists.txt
tests/editor_reference_model/main.cc
tests/editor_reference_model/replay.h
tests/unicode/CMakeLists.txt
tests/unicode/GraphemeBreakTest.txt
tests/unicode/main.cc
tests/unicode/omitted-write.replay
tests/unicode/reference.cc
tests/unicode/test_protocol.py
tests/unicode/tsf-omitted-write.replay
tests/unicode/verify_default.py
tools/generate_grapheme_data.py

engine/prediction/model.cc
engine/prediction/model.h
platforms/android/CMakeLists.txt
platforms/android/build.gradle
platforms/android/build.py
platforms/android/native/backend.cc
platforms/android/native/backend.h
platforms/android/native/jni.cc
platforms/android/settings.gradle
platforms/android/src/androidTest/AndroidManifest.xml
platforms/android/src/androidTest/java/org/epocanva/ime/test/EditorChecks.java
platforms/android/src/main/AndroidManifest.xml
platforms/android/src/main/java/org/epocanva/ime/EditorSession.java
platforms/android/src/main/java/org/epocanva/ime/EpoInputMethod.java
platforms/android/src/main/java/org/epocanva/ime/FieldPolicy.java
platforms/android/src/main/java/org/epocanva/ime/KeyboardView.java
platforms/android/src/main/java/org/epocanva/ime/NativeBridge.java
platforms/android/src/main/res/values/strings.xml
platforms/android/src/main/res/xml/method.xml
platforms/android/tests/Replay.java
platforms/android/tests/native_test.cc
platforms/android/tests/verify_apk.py

docs/reports/ACCELERATED-PRODUCT-02C.md
docs/reports/ACCELERATED-PRODUCT-02C/native-2.txt
docs/reports/ACCELERATED-PRODUCT-02C/regression.txt
docs/reports/ACCELERATED-PRODUCT-02C/final-build.txt
docs/reports/ACCELERATED-PRODUCT-02C/final-verify.txt
```

## 3. What runs and why

- The standalone Android CMake entry links the existing English core through `epocanva_lexical_service`, prediction, abbreviation decoding, candidate validation, `epocanva_backend_session` and `epocanva_unicode`. Windows-only core, Rime, local handle loading, learning repository, TSF and public Windows ABI headers remain unchanged. Removing their platform checks would have exposed unavailable dependencies. The Android C interface is internal to the JNI library.
- The Android service reads two bounded APK assets on a worker. `engine/prediction/model.cc:789-810` shares the file parser with a new memory entry point. The adapter verifies both SHA-256 pins before constructing the immutable indexes. The model contains 23,455 lexemes, including non-word records. The production source fingerprint is `f33237b76c97254584369d9d71c603e203f5858fec246d09942abd9f5d852c4f`. Product pins are in `data/manifests/product-package-files.inc:34-35`. The APK also carries the root license and decision, Unicode license and Tatoeba attribution and terms. Missing or corrupt assets fail closed for prediction and allow direct keyboard input.
- `platforms/android/native/backend.cc:179-271` separates runtime and session ownership. The immutable runtime may be created off-thread. A session is bound to its opening thread. Menu version, generation and candidate token are checked before selection. `engine/backend_session/session.cc:112-166,197-246` supplies publication, single pending commit and acknowledgment. Only accepted known candidate IDs advance transient prediction context. A successful `commitText` return is an editor API acknowledgment. It cannot prove the editor's final document contents. Personal learning and disk persistence are disabled for every field.
- JNI uses `GetStringLength`, `GetStringRegion` and `NewString` with UTF-16 code-unit counts, strict shared conversions and scoped Java references (`platforms/android/native/jni.cc:17-37,125-137`, NDK `jni.h:827-837,990-991`). The internal C interface uses UTF-8 byte counts. No Modified UTF-8 conversion or implicit NUL termination.
- `EpoInputMethod` registers one `en-US` keyboard. A literal preedit appears in the keyboard strip with real alternatives. The model supplies frequency and contextual scores. The lexical service includes English completion, spelling, morphology, segmentation and contractions. Explicit abbreviation expansions use the pinned resource. Selecting a candidate commits it once. Space accepts a literal preedit and inserts a space. Enter uses an editor action or newline. Shift is one-shot. New field, restart, unbind or finish retires the session and clears the local strip. An external composing span suspends input. No host text is read to infer a replacement. Uncommitted local text is discarded when the binding ends.
- Backspace uses `Snapshot::Capture` and `DeletePrevious` on the complete local preedit. Committed text belongs to the host. With no atomic full-document view the service sends a platform Delete key pair and leaves deletion semantics to the editor. The expected caret in UTF-16 code units only invalidates stale menus. It never addresses a host edit. Checked SDK sources were `android-36.1/android/inputmethodservice/InputMethodService.java:2047-2053,2570-2576,3362-3409` and `android-36.1/android/view/inputmethod/InputConnection.java:705-738,942-958`. The APK compiles against SDK 35.
- Only positively classified ordinary text with a known collapsed selection is eligible. Password including visible/web, numeric/PIN, other variations, opt-out and unknown fields bypass native suggestions. The service does not inspect surrounding text, log content or persist keystrokes. A field mislabeled by its editor can defeat type classification. Android enforces the network restriction by omission of `android.permission.INTERNET`. Windows TSF relies on project architecture and dependency review because a DLL in an arbitrary host has no equivalent OS sandbox.

## 4. Commands, results and reproduction

Run from the independent checkout. The checked-in transcripts retain tool arguments, output and observed exit codes, with local paths replaced and line endings/trailing whitespace normalized. `<worktree>`, `<home>`, `<program-files>`, `<python>` and `<jdk>` identify machine-local roots. Original logs remain in `build/android/logs/`. No crash dumps, local keys, user content, dependencies, packages or caches are tracked.

| Invocation | Observed result |
| --- | --- |
| `git worktree add -b codex/accelerated-android-ime C:/EpoGO-android 2a97a3dfef97dc72e11ecd988d0375cc5d658e49` | 0 |
| `git merge --no-ff 627c452b181da4fae2d7bf35cc7f4ea1aaf07f08 -m 'merge(unicode): integrate pinned PRODUCT-01B into Android on 2a97a3d'` | 1, root test registration conflict. `git add CMakeLists.txt` and `git commit --no-edit` returned 0 after retaining both entries. |
| `python -I platforms/android/build.py native` | First 1, then 0. NDK `android-legacy.toolchain.cmake:37,302,607` sets system version 1 and separately supplies the native API level. The gate now checks the actual API. [Dual build](ACCELERATED-PRODUCT-02C/native-2.txt). |
| `python -I platforms/android/build.py host` | 0, real C++ test executable and JNI DLL. |
| `python -I platforms/android/build.py replay` | First 1, access violation in the JDK's `msvcp140.dll` 14.36 during runtime creation. Switching the MSVC replay project to its matching static CRT resolved the crash. Subsequent runs returned 0. |
| `python -I platforms/android/build.py apk` | First 1, AAPT2 had no project dependency repository. After declaring the repositories, offline runs returned 0. |
| CMake configure, build and CTest for `tests/prediction_core` and the selected root targets | All six commands returned 0. [Full commands and output](ACCELERATED-PRODUCT-02C/regression.txt). |
| `python -I platforms/android/build.py all > build/android/logs/final-build.log 2>&1` | 0. [Host, checked VM, both incremental NDK builds, Gradle](ACCELERATED-PRODUCT-02C/final-build.txt). |
| `python -I platforms/android/tests/verify_apk.py > build/android/logs/final-verify.log 2>&1` | 0. [Packaged ELF, assets, permissions, fixture, signatures and alignment](ACCELERATED-PRODUCT-02C/final-verify.txt). |
| `git diff --check 2a97a3dfef97dc72e11ecd988d0375cc5d658e49 HEAD` at the implementation commit | 0 |

The build uses `ANDROID_HOME` or the installed Windows SDK, `JAVA_HOME`, `GRADLE_BIN` or Gradle 8.14 on PATH/in the wrapper distribution cache, and CMake/Ninja on PATH or the VS 2022 installation. The build is offline. Provision `build/android/gradle/caches/modules-2/{files-2.1,metadata-2.107}` from a compatible local Gradle cache, excluding locks and GC metadata. This run reused the machine's reviewed cache. Under `build/product-resources/product/data/backend/` supply `en/{model.tsv,abbreviations.tsv}` and the four `notices/tatoeba/` files named in `platforms/android/build.gradle`. This run copied those six existing product artifacts only after matching their manifest digests. The upstream staging process is described in `docs/testing/backend-resource-staging.md`. A bare clone lacks these assets and the Gradle cache. Run `python -I platforms/android/build.py all` before `python -I platforms/android/tests/verify_apk.py`. The `apk` subcommand alone consumes previously built native libraries. Debug signing is local, so the checksums below identify this run only.

## 5. Test results and deliverables

| Check | Result |
| --- | --- |
| Host native | 1/1 CTest passed, including bad/missing assets, strict UTF-8, bad arguments, thread affinity, denial, stale selection, explicit expansion, acknowledgment and release. |
| Windows regressions | 3/3 prediction, 9/9 session, 6/6 Unicode. Full TSF/Rime product and ABI acceptance were not run. |
| Checked VM | 1,118 checks passed. Includes repeated JNI publication, malformed UTF-16, supplementary scalar round trip, grapheme deletion, generation and candidate invalidation, release, field classification, direct fallback, rejected writes and zero extra writes to retired mock editors. Test counts include repeated checks. |
| APK | Both v2 signatures and 16 KiB ZIP alignment checks passed. No requested permissions. IME registration and separate fixture verified. Both packaged ELFs export the eight expected JNI methods and depend on `libc.so`, `libdl.so`, `libm.so`. All nine packaged asset hashes matched. |
| Android execution | No installation, ART execution, real editor results, latency or memory measurement. |

| Worktree-relative Debug artifact | Bytes | SHA-256 |
| --- | ---: | --- |
| `build/android/app/outputs/apk/debug/EpoCanva-debug.apk` | 4,100,317 | `3410c3262e1eed61f0526dbe899042a79e4a421a7df03306df9c2831a36aab4f` |
| `build/android/app/outputs/apk/androidTest/debug/EpoCanva-debug-androidTest.apk` | 9,830 | `bbde97dec4b48299df8ec56f1a16db3cc217f0f1fc0af737e94e864110fdcf63` |

The unstripped binaries are `build/android/libs/arm64-v8a/libepocanva_ime.so` and `build/android/libs/x86_64/libepocanva_ime.so`. Debug packages stay local. No official distribution was made.

## 6. Limits and risks

English US QWERTY is the only registered language. Android Rime and Chinese input are absent. French, Spanish, Japanese, Korean and German have no enabled input method here. No parallel Latin work was copied. Non-Windows lexical NFC and non-ASCII case support remain limited (`engine/lexical_service/text.cc:205-220,281-295`, `lexical_service.cc:507-511`). Shared grapheme handling does not add these lexical capabilities. The IME has no durable personalization, neural model or cross-app learning. Full English quality and cross-app behavior remain unmeasured. Preedit is local to the keyboard and bounded to 256 UTF-8 bytes. Per-key prediction runs on the IME thread after asynchronous asset loading, so device latency needs measurement. Editor behavior on committed-text Backspace, misreported selection, delayed callbacks and view recreation needs device coverage.

## 7. Device blocker and acceptance

`emulator.exe -accel-check` returned 6 with `Android Emulator hypervisor driver is not installed on this machine`. `-list-avds` recognized the isolated `Epo_361_5580`. Both invocations used the installed emulator with the following common arguments, recorded locally in `build/android/emulator/{emulator.args,retry.args}` along with `emulator.out`, `emulator.err`, `retry.out` and `retry.err`.

```text
-avd Epo_361_5580 -port 5580 -accel off -cores 2 -memory 2048 -gpu swiftshader -feature -Vulkan,-BluetoothEmulation,-NetsimWebUi,-NetsimCliUi,-ModemSimulator -no-window -no-audio -no-snapshot -no-snapstorage -no-boot-anim -no-sim -no-metrics -no-location-ui -no-passive-gps -camera-front none -camera-back none -network-user-mode-options restrict=on -wifi-user-mode-options restrict=on -dns-server 127.0.0.1 -show-kernel -verbose
```

The second run changed to `-cores 1 -gpu off` and appended `-qemu -cpu max`. Both QEMU processes crashed before boot with Windows event exception `0xC0000005`. Only the second process exit code was captured directly, `-1073741819`. The cause is unresolved. No driver or system change was made. ADB home isolation could not be confirmed and the dedicated server was not started. No physical device or default keyboard was changed.

A bootable authorized test target is needed for internal IME acceptance. The separate `org.epocanva.ime.test.EditorChecks` activity provides interactive instructions and checks actual editor contents and rejected stale writes. On a dedicated authorized test target, install both Debug APKs, select the IME manually, and use only the synthetic samples on that screen. Check the candidate strip, expansion, field change with live preedit, Shift and Space, editor-side flag deletion, and PIN direct input. Additionally exercise Enter, rotation, hide/show, restart and editor switching. Record actual observed outcomes before promoting the device gate.
