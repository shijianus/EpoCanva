#include <jni.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "backend.h"
#include "unicode/editing.h"

namespace {
namespace uni = epocanva::unicode;
template<class F> jint Guard(F fn) noexcept {
  try { return fn(); } catch (...) { return EA_INTERNAL; }
}

// Copy in UTF-16 code units. No Modified UTF-8 and no aliasing char16_t as jchar.
bool Read(JNIEnv* env, jstring value, std::u16string* text) {
  if (!value) return false;
  const jsize units = env->GetStringLength(value);
  if (units > EA_MAX_UTF8_BYTES) return false;
  std::vector<jchar> buffer(units);
  if (units) env->GetStringRegion(value, 0, units, buffer.data());
  if (env->ExceptionCheck()) return false;
  text->assign(buffer.begin(), buffer.end());
  return true;
}
bool Write(JNIEnv* env, jobjectArray texts, jsize row, const ea_text& text) {
  auto utf16 = uni::DecodeUtf8({text.text_utf8, text.size_utf8_bytes});
  if (!utf16) return false;
  std::vector<jchar> buffer(utf16->begin(), utf16->end());
  auto value = env->NewString(buffer.empty() ? nullptr : buffer.data(), static_cast<jsize>(buffer.size()));
  if (!value) return false;
  env->SetObjectArrayElement(texts, row, value);
  env->DeleteLocalRef(value);
  return !env->ExceptionCheck();
}
bool Room(JNIEnv* env, jarray array, jsize records) {
  return array && env->GetArrayLength(array) >= records;
}
std::string Bytes(JNIEnv* env, jbyteArray data, jsize limit) {
  if (!data) return {};
  const jsize bytes = env->GetArrayLength(data);
  if (!bytes || bytes > limit) return {};
  std::string result(bytes, '\0');
  env->GetByteArrayRegion(data, 0, bytes, reinterpret_cast<jbyte*>(result.data()));
  return result;
}
}  // namespace

#define BRIDGE(method) extern "C" JNIEXPORT jint JNICALL Java_org_epocanva_ime_NativeBridge_##method

BRIDGE(create)(JNIEnv* env, jclass, jbyteArray model, jbyteArray expansions, jlongArray out) {
  return Guard([&]() -> int {
    if (!Room(env, out, 1)) return EA_INVALID;
    const auto corpus = Bytes(env, model, 16 * 1024 * 1024);
    if (env->ExceptionCheck()) return EA_INTERNAL;
    const auto abbrev = Bytes(env, expansions, 65536);
    if (env->ExceptionCheck()) return EA_INTERNAL;
    uint64_t handle = 0;
    int status = ea_create(corpus.data(), corpus.size(), abbrev.data(), abbrev.size(), &handle);
    jlong result = static_cast<jlong>(handle);
    env->SetLongArrayRegion(out, 0, 1, &result);
    if (env->ExceptionCheck() && handle) ea_release(handle);
    return status;
  });
}
BRIDGE(release)(JNIEnv*, jclass, jlong handle) { return ea_release(handle); }
BRIDGE(open)(JNIEnv* env, jclass, jlong runtime, jboolean normal, jlongArray out) {
  if (!Room(env, out, 2)) return EA_INVALID;
  uint64_t session = 0, generation = 0;
  int status = ea_open(runtime, normal, &session, &generation);
  jlong result[] = {static_cast<jlong>(session), static_cast<jlong>(generation)};
  env->SetLongArrayRegion(out, 0, 2, result);
  if (env->ExceptionCheck() && session) ea_close(session);
  return status;
}
BRIDGE(close)(JNIEnv*, jclass, jlong session) { return ea_close(session); }
BRIDGE(input)(JNIEnv* env, jclass, jlong session, jlong generation, jstring raw,
              jlongArray ids, jobjectArray texts) {
  return Guard([&]() -> int {
    if (!Room(env, ids, EA_MENU_ROWS + 3) || !Room(env, texts, EA_MENU_ROWS + 1)) return EA_INVALID;
    std::u16string utf16;
    if (!Read(env, raw, &utf16)) return EA_INVALID;
    auto bytes = uni::EncodeUtf8(utf16);
    if (!bytes) return EA_INVALID;
    auto menu = std::make_unique<ea_menu>();
    int status = ea_input(session, generation, bytes->data(), bytes->size(), menu.get());
    if (status != EA_OK) return status;
    jlong result[EA_MENU_ROWS + 3] = {static_cast<jlong>(menu->generation),
        static_cast<jlong>(menu->version), static_cast<jlong>(menu->row_count)};
    if (!Write(env, texts, 0, menu->preedit)) return EA_INTERNAL;
    for (size_t row = 0; row < menu->row_count; ++row) {
      result[row + 3] = static_cast<jlong>(menu->rows[row].id);
      if (!Write(env, texts, static_cast<jsize>(row + 1), menu->rows[row])) return EA_INTERNAL;
    }
    env->SetLongArrayRegion(ids, 0, EA_MENU_ROWS + 3, result);
    return env->ExceptionCheck() ? EA_INTERNAL : EA_OK;
  });
}
BRIDGE(select)(JNIEnv* env, jclass, jlong session, jlong generation, jlong version,
               jlong id, jlongArray token, jobjectArray text) {
  return Guard([&]() -> int {
    if (!Room(env, token, 1) || !Room(env, text, 1)) return EA_INVALID;
    ea_text commit{};
    int status = ea_select(session, generation, version, id, &commit);
    if (status != EA_OK) return status;
    try {
      jlong result = static_cast<jlong>(commit.id);
      env->SetLongArrayRegion(token, 0, 1, &result);
      if (!env->ExceptionCheck() && Write(env, text, 0, commit)) return EA_OK;
    } catch (...) {
      ea_ack(session, generation, commit.id, 0);
      throw;
    }
    ea_ack(session, generation, commit.id, 0);
    return EA_INTERNAL;
  });
}
BRIDGE(ack)(JNIEnv*, jclass, jlong session, jlong generation, jlong token, jboolean accepted) {
  return ea_ack(session, generation, token, accepted);
}
// Only the IME-local buffer is complete and locked. Do not pass arbitrary host
// windows here. Return the UTF-16 end of the prefix after deleting one cluster.
BRIDGE(previous)(JNIEnv* env, jclass, jstring raw) {
  try {
    std::u16string text;
    if (!Read(env, raw, &text)) return -1;
    const uni::HostView view{text, {text.size(), text.size()}, std::nullopt, 1, 1, true};
    auto snapshot = uni::Snapshot::Capture(view);
    if (!snapshot) return -1;
    auto proposal = snapshot->Propose(view, {uni::Action::DeletePrevious});
    if (!proposal || !proposal->splice || proposal->splice->removed.end_utf16 != text.size() ||
        !proposal->splice->replacement_utf16.empty()) return -1;
    return static_cast<int>(proposal->splice->removed.start_utf16);
  } catch (...) { return -1; }
}
