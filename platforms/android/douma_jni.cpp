#include "core/profile_library.h"
#include <sstream>
// JNI bridge for libdouma_android.so (Android NDK / ARM64).
// Exposes douma::android::AndroidAdapter to Java (com.douma.android.DoumaCore).
#include "android_adapter.h"
#include "common/unicode.h"
#include "common/utf8.h"

#include <jni.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace douma::android;
using namespace douma::core;

std::string FromBytes(JNIEnv* env, jbyteArray data) {
    if (!data) return {};
    const auto n = env->GetArrayLength(data);
    std::string out(n, '\0');
    if (n) env->GetByteArrayRegion(data, 0, n, reinterpret_cast<jbyte*>(out.data()));
    return out;
}

// JNI's modified UTF-8 encodes supplementary characters as two surrogate halves.
// Keep native snapshots and imported dictionary words in standard UTF-8.
std::string FromJString(JNIEnv* env, jstring js) {
    if (!js) return {};
    const auto* chars = env->GetStringChars(js, nullptr);
    if (!chars) return {};
    std::string out;
    if (!douma::common::FromUtf16(env->GetStringLength(js),
                                  [&](std::size_t i) { return chars[i]; }, out)) out.clear();
    env->ReleaseStringChars(js, chars);
    return out;
}

jstring ToJString(JNIEnv* env, const std::string& s) {
    std::vector<jchar> units;
    for (auto cp : douma::common::DecodeUtf8Codepoints(s)) {
        if (cp < 0x10000) units.push_back(static_cast<jchar>(cp));
        else {
            cp -= 0x10000;
            units.push_back(static_cast<jchar>(0xd800 + (cp >> 10)));
            units.push_back(static_cast<jchar>(0xdc00 + (cp & 1023)));
        }
    }
    return env->NewString(units.data(), static_cast<jsize>(units.size()));
}

void WriteReport(JNIEnv* env, jlongArray out, const ImportSummary& report) {
    if (!out) return;
    const auto length = env->GetArrayLength(out);
    const jlong values[] = {static_cast<jlong>(report.accepted), static_cast<jlong>(report.skipped),
                            report.cache_hit ? 1 : 0};
    if (length >= 2) env->SetLongArrayRegion(out, 0, length >= 3 ? 3 : 2, values);
}

AndroidAdapter* FromHandle(jlong handle) {
    return reinterpret_cast<AndroidAdapter*>(static_cast<std::uintptr_t>(handle));
}

}  // namespace

extern "C" {
JNIEXPORT jstring JNICALL Java_com_douma_android_DoumaCore_activeProfile(
    JNIEnv* env, jclass, jstring root) {
    auto name = ProfileLibrary(FromJString(env, root)).Active();
    return name ? ToJString(env, *name) : nullptr;
}

JNIEXPORT jobjectArray JNICALL Java_com_douma_android_DoumaCore_profiles(
    JNIEnv* env, jclass, jstring root) {
    auto names = ProfileLibrary(FromJString(env, root)).Names();
    auto result = env->NewObjectArray(names.size(), env->FindClass("java/lang/String"), nullptr);
    for (std::size_t i = 0; i < names.size(); ++i) {
        auto name = ToJString(env, names[i]);
        env->SetObjectArrayElement(result, i, name);
        env->DeleteLocalRef(name);
    }
    return result;
}

JNIEXPORT jboolean JNICALL Java_com_douma_android_DoumaCore_selectProfile(
    JNIEnv* env, jclass, jstring root, jstring name, jboolean archive) {
    ProfileLibrary library(FromJString(env, root));
    auto key = FromJString(env, name);
    return archive ? library.Archive(key) : library.Select(key);
}

JNIEXPORT jboolean JNICALL Java_com_douma_android_DoumaCore_importProfile(
    JNIEnv* env, jclass, jstring root, jstring name, jbyteArray bytes, jboolean jde,
    jbyteArray default_aux, jlongArray report) {
    auto source = FromBytes(env, bytes);
    const bool plain_jde = jde && !source.starts_with("DOUMA/");
    auto files = ProfileFiles::Import(std::move(source), jde);
    if (files && plain_jde) files->aux = FromBytes(env, default_aux);
    if (!files) return false;
    if (name) return ProfileLibrary(FromJString(env, root)).Install(FromJString(env, name), *files);
    ImportReport summary{};
    if (!files->Build(&summary)) return false;
    WriteReport(env, report, summary);
    return true;
}

JNIEXPORT jbyteArray JNICALL Java_com_douma_android_DoumaCore_exportProfile(
    JNIEnv* env, jclass, jbyteArray table, jbyteArray aux, jbyteArray rules, jbyteArray custom) {
    ProfileFiles files{FromBytes(env, table), FromBytes(env, aux), FromBytes(env, rules),
                       FromBytes(env, custom)};
    if (!files.Build()) return nullptr;
    auto bytes = files.Pack();
    if (bytes.empty()) return nullptr;
    auto result = env->NewByteArray(bytes.size());
    if (result) env->SetByteArrayRegion(result, 0, bytes.size(), reinterpret_cast<const jbyte*>(bytes.data()));
    return result;
}

JNIEXPORT jstring JNICALL Java_com_douma_android_DoumaCore_readEntries(
    JNIEnv* env, jclass, jstring path) {
    auto file = FromJString(env, path);
    std::error_code ec;
    if (!std::filesystem::exists(file, ec) && !ec) return ToJString(env, "");
    auto bytes = ReadFileBytes(file);
    if (!bytes || bytes->size() > 4 * 1024 * 1024) return nullptr;
    std::istringstream input(std::move(*bytes));
    auto text = DecodeDictionary(input);
    return text ? ToJString(env, *text) : nullptr;
}

JNIEXPORT jboolean JNICALL Java_com_douma_android_DoumaCore_saveEntries(
    JNIEnv* env, jclass, jstring path, jstring text) {
    auto bytes = FromJString(env, text);
    if (bytes.empty() && (!text || env->GetStringLength(text))) return false;
    std::istringstream input(bytes);
    return CodeTable{}.ApplyOverrides(input) && SaveFileBytes(FromJString(env, path), bytes);
}


JNIEXPORT jlong JNICALL Java_com_douma_android_DoumaCore_nativeCreate(
    JNIEnv* env, jclass, jbyteArray table, jbyteArray aux, jbyteArray rules, jbyteArray custom,
    jint page_size, jboolean single_char, jlongArray out_report, jstring cache_path) {
    ImportSummary summary{};
    auto engine = AndroidAdapter::BuildEngineFromText(
        FromBytes(env, table), FromBytes(env, aux), FromBytes(env, rules),
        &summary, FromBytes(env, custom), FromJString(env, cache_path));

    WriteReport(env, out_report, summary);
    if (!engine) return 0;

    auto* adapter = new AndroidAdapter(std::move(engine),
                                       page_size > 0 ? static_cast<std::size_t>(page_size) : 9u,
                                       single_char != JNI_FALSE);
    return static_cast<jlong>(reinterpret_cast<std::uintptr_t>(adapter));
}

JNIEXPORT void JNICALL Java_com_douma_android_DoumaCore_nativeDestroy(
    JNIEnv*, jclass, jlong handle) {
    delete FromHandle(handle);
}

JNIEXPORT jboolean JNICALL Java_com_douma_android_DoumaCore_nativeReload(
    JNIEnv* env, jclass, jlong handle, jbyteArray table, jbyteArray aux,
    jbyteArray rules, jbyteArray custom, jlongArray out_report, jstring cache_path) {
    auto* adapter = FromHandle(handle);
    if (!adapter) return JNI_FALSE;
    ImportSummary summary{};
    auto engine = AndroidAdapter::BuildEngineFromText(
        FromBytes(env, table), FromBytes(env, aux), FromBytes(env, rules),
        &summary, FromBytes(env, custom), FromJString(env, cache_path));
    WriteReport(env, out_report, summary);
    return (engine && adapter->ReloadEngine(std::move(engine))) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_com_douma_android_DoumaCore_nativeSetSingleChar(
    JNIEnv*, jclass, jlong handle, jboolean single_char) {
    if (auto* adapter = FromHandle(handle)) {
        adapter->SetSingleCharMode(single_char != JNI_FALSE);
    }
}

JNIEXPORT jlong JNICALL Java_com_douma_android_DoumaCore_nativeUpdateComposition(
    JNIEnv* env, jclass, jlong handle, jstring raw_or_comp) {
    auto* adapter = FromHandle(handle);
    if (!adapter) return 0;
    return static_cast<jlong>(adapter->UpdateComposition(FromJString(env, raw_or_comp)));
}

JNIEXPORT jstring JNICALL Java_com_douma_android_DoumaCore_nativeRawCode(
    JNIEnv* env, jclass, jlong handle) {
    const auto* adapter = FromHandle(handle);
    return adapter ? ToJString(env, adapter->raw_code()) : nullptr;
}

JNIEXPORT jstring JNICALL Java_com_douma_android_DoumaCore_nativeHostCode(
    JNIEnv* env, jclass, jlong handle) {
    const auto* adapter = FromHandle(handle);
    return adapter ? ToJString(env, adapter->host_code()) : nullptr;
}

JNIEXPORT void JNICALL Java_com_douma_android_DoumaCore_nativeReset(
    JNIEnv*, jclass, jlong handle) {
    if (auto* adapter = FromHandle(handle)) adapter->Reset();
}

JNIEXPORT jboolean JNICALL Java_com_douma_android_DoumaCore_nativeApplyNative(
    JNIEnv* env, jclass, jlong handle, jlong request_id, jobjectArray words_arr,
    jbooleanArray from_module_arr) {
    auto* adapter = FromHandle(handle);
    if (!adapter) return JNI_FALSE;

    std::vector<NativeCandidateInput> snapshot;
    const jsize n = words_arr ? env->GetArrayLength(words_arr) : 0;
    jboolean* flags = (from_module_arr && env->GetArrayLength(from_module_arr) >= n)
                          ? env->GetBooleanArrayElements(from_module_arr, nullptr)
                          : nullptr;
    snapshot.reserve(static_cast<std::size_t>(n));
    for (jsize i = 0; i < n; ++i) {
        auto* js = static_cast<jstring>(env->GetObjectArrayElement(words_arr, i));
        NativeCandidateInput item;
        item.text = FromJString(env, js);
        item.from_module = flags ? (flags[i] != JNI_FALSE) : false;
        snapshot.push_back(std::move(item));
        if (js) env->DeleteLocalRef(js);
    }
    if (flags) env->ReleaseBooleanArrayElements(from_module_arr, flags, JNI_ABORT);

    return adapter->ApplyNativeSnapshot(static_cast<std::uint64_t>(request_id), snapshot)
               ? JNI_TRUE
               : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_com_douma_android_DoumaCore_nativeUnavailable(
    JNIEnv*, jclass, jlong handle, jlong request_id) {
    auto* adapter = FromHandle(handle);
    if (!adapter) return JNI_FALSE;
    return adapter->NativeUnavailable(static_cast<std::uint64_t>(request_id)) ? JNI_TRUE
                                                                             : JNI_FALSE;
}

JNIEXPORT jobjectArray JNICALL Java_com_douma_android_DoumaCore_nativeGetPageTexts(
    JNIEnv* env, jclass, jlong handle, jlongArray out_meta, jintArray out_native_indices,
    jbooleanArray out_yield_flags) {
    auto* adapter = FromHandle(handle);
    jclass str_cls = env->FindClass("java/lang/String");
    if (!adapter || !str_cls) return env->NewObjectArray(0, str_cls, nullptr);

    const jsize capacity = out_native_indices ? env->GetArrayLength(out_native_indices) : 0;
    const auto page = adapter->Page(capacity);
    if (out_meta && env->GetArrayLength(out_meta) >= 3) {
        jlong meta[3] = {static_cast<jlong>(page.revision), static_cast<jlong>(page.number),
                         static_cast<jlong>(page.total)};
        env->SetLongArrayRegion(out_meta, 0, 3, meta);
    }

    const jsize count = static_cast<jsize>(page.items.size());
    jobjectArray texts = env->NewObjectArray(count, str_cls, nullptr);
    std::array<jint, 256> indices{};
    std::array<jboolean, 256> yields{};
    for (jsize i = 0; i < count; ++i) {
        const auto& item = page.items[i];
        jstring s = ToJString(env, item.text);
        if (!s) return nullptr;
        env->SetObjectArrayElement(texts, i, s);
        env->DeleteLocalRef(s);
        const auto orig = adapter->OriginalNativeIndex(item);
        indices[i] = orig ? static_cast<jint>(*orig) : -1;
        yields[i] = item.yield_native ? JNI_TRUE : JNI_FALSE;
    }
    if (capacity >= count && count)
        env->SetIntArrayRegion(out_native_indices, 0, count, indices.data());
    if (out_yield_flags && env->GetArrayLength(out_yield_flags) >= count && count)
        env->SetBooleanArrayRegion(out_yield_flags, 0, count, yields.data());
    return texts;
}

JNIEXPORT jstring JNICALL Java_com_douma_android_DoumaCore_nativeSelectOverlay(
    JNIEnv* env, jclass, jlong handle, jlong revision, jint key_1based,
    jintArray out_native_index_and_yield) {
    auto* adapter = FromHandle(handle);
    if (!adapter) return nullptr;
    const auto choice = adapter->SelectOverlayKey(static_cast<std::uint64_t>(revision),
                                                  static_cast<std::size_t>(key_1based));
    if (!choice) return nullptr;
    if (out_native_index_and_yield && env->GetArrayLength(out_native_index_and_yield) >= 2) {
        const auto orig = adapter->OriginalNativeIndex(*choice);
        jint vals[2] = {orig ? static_cast<jint>(*orig) : -1, choice->yield_native ? 1 : 0};
        env->SetIntArrayRegion(out_native_index_and_yield, 0, 2, vals);
    }
    return ToJString(env, choice->text);
}

}  // extern "C"
