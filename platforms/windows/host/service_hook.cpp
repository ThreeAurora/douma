// douma_service_hook.dll — In-process candidate injection for Doubao ImeService.exe.
// Strictly verifies exact PE timestamp + SizeOfImage + call-site bytes before patching.
#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>

#include "common/utf8.h"
#include "core/aux_table.h"
#include "core/code_table.h"
#include "core/engine.h"
#include "table_selection.h"
#include "doubao_profile.h"
#include "shared_state.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace {

using namespace douma::core;
using namespace douma::windows::host;

struct MsvcWstring {
    union {
        wchar_t buf[8];
        wchar_t* ptr;
    } storage{};
    std::uint64_t size = 0;
    std::uint64_t capacity = 7;
};
static_assert(sizeof(MsvcWstring) == 32, "MSVC std::wstring layout mismatch");

struct MsvcString {
    union {
        char buf[16];
        char* ptr;
    } storage{};
    std::uint64_t size = 0;
    std::uint64_t capacity = 15;
};
static_assert(sizeof(MsvcString) == 32, "MSVC std::string layout mismatch");

struct MsvcVectorU16 {
    std::uint16_t* begin = nullptr;
    std::uint16_t* end = nullptr;
    std::uint16_t* cap = nullptr;
};
static_assert(sizeof(MsvcVectorU16) == 24, "MSVC std::vector<uint16_t> layout mismatch");

using FnFinalizeRanked = std::uintptr_t(__fastcall*)(void* ranked_result, std::uint32_t arg2);
using FnInsertCandidate = void(__fastcall*)(void* ranked_result, std::uint32_t index, void* cand);
using FnCandidateCount = std::uint64_t(__fastcall*)(void* ranked_result);
using FnAssignWide = void*(__fastcall*)(MsvcWstring* dst, const wchar_t* src, std::uint64_t len);
using FnCloneSyllables = MsvcVectorU16*(__fastcall*)(void* native_cand, MsvcVectorU16* out_syl);
using FnMakePhrase = void*(__fastcall*)(MsvcWstring* text_consumed, MsvcVectorU16* syl_consumed,
                                        std::uint16_t flags, const MsvcString* extra);

HMODULE g_self = nullptr;
HANDLE g_map = nullptr;
SharedState* g_shared = nullptr;

std::uintptr_t g_base = 0;
const DoubaoProfile* g_profile = nullptr;
std::uint8_t* g_call_site = nullptr;
void* g_relay = nullptr;
std::atomic<bool> g_patched{false};
std::atomic<int> g_active_calls{0};

FnFinalizeRanked g_orig_finalize = nullptr;
FnInsertCandidate g_insert_candidate = nullptr;
FnCandidateCount g_candidate_count = nullptr;
FnAssignWide g_assign_wide = nullptr;
FnCloneSyllables g_clone_syllables = nullptr;
FnMakePhrase g_make_phrase = nullptr;

std::mutex g_data_mutex;
std::shared_ptr<const Profile> g_data;
std::uint32_t g_loaded_reload_seq = 0;

// 4-code native snapshot cache for 5-key aux filtering within the same session epoch.
std::mutex g_aux_cache_mutex;
std::uint64_t g_aux_cache_epoch = 0;
std::string g_aux_cache_code;
std::vector<std::string> g_aux_cache_words;

std::string WideToUtf8(const wchar_t* data, std::size_t count) {
    if (!data || !count) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, data, static_cast<int>(count),
                                      nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, data, static_cast<int>(count), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::filesystem::path PathFromUtf8(const char* utf8) {
    if (!utf8 || !*utf8) return {};
    return std::filesystem::path(Utf8ToWide(utf8));
}

bool ReadCandidateTextUtf8(const void* cand, std::string& out) {
    out.clear();
    if (!cand || !g_profile) return false;
    const auto* base = static_cast<const std::uint8_t*>(cand);
    std::uint32_t long_len = 0;
    std::memcpy(&long_len, base + g_profile->cand_long_len_offset, sizeof(long_len));
    if (long_len > 0 && long_len <= 1024) {
        const wchar_t* ptr = nullptr;
        std::memcpy(&ptr, base + g_profile->cand_long_ptr_offset, sizeof(ptr));
        if (!ptr) return false;
        out = WideToUtf8(ptr, long_len);
        return !out.empty();
    }
    std::uint64_t short_len = 0;
    std::memcpy(&short_len, base + g_profile->cand_short_len_offset, sizeof(short_len));
    if (short_len == 0 || short_len > 64) return false;
    const auto* ptr = reinterpret_cast<const wchar_t*>(base + g_profile->cand_short_buf_offset);
    out = WideToUtf8(ptr, static_cast<std::size_t>(short_len));
    return !out.empty();
}

bool ReadRawSnapshot(std::string& raw_out, std::uint64_t& epoch_out, bool& enabled_out,
                     bool& single_char_out, bool& bridge_out) {
    if (!g_shared || g_shared->magic != kSharedMagic || g_shared->version != kSharedVersion) {
        return false;
    }
    enabled_out = g_shared->enabled.load(std::memory_order_acquire) != 0;
    single_char_out = g_shared->single_char_mode.load(std::memory_order_acquire) != 0;
    if (!enabled_out) return false;

    for (int tries = 0; tries < 8; ++tries) {
        const std::uint64_t s1 = g_shared->raw_seq.load(std::memory_order_acquire);
        if (s1 & 1u) continue;
        const std::uint32_t len = g_shared->raw_len;
        const std::uint64_t epoch = g_shared->session_epoch;
        const bool bridge = g_shared->full_pinyin_bridge != 0;
        char buf[64]{};
        if (len < sizeof(buf)) {
            std::memcpy(buf, g_shared->raw_code, len);
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        const std::uint64_t s2 = g_shared->raw_seq.load(std::memory_order_relaxed);
        if (s1 == s2) {
            if (len == 0 || len >= sizeof(buf)) return false;
            raw_out.assign(buf, len);
            epoch_out = epoch;
            bridge_out = bridge;
            return true;
        }
    }
    return false;
}

void ReloadDictionariesIfNeeded() {
    if (!g_shared) return;
    const std::uint32_t seq = g_shared->reload_seq.load(std::memory_order_acquire);
    {
        std::lock_guard<std::mutex> lock(g_data_mutex);
        if (g_data && seq == g_loaded_reload_seq) return;
    }

    auto next = LoadHostProfile(PathFromUtf8(g_shared->table_path),
                                  PathFromUtf8(g_shared->aux_path),
                                  PathFromUtf8(g_shared->scheme_path));
    std::lock_guard<std::mutex> lock(g_data_mutex);
    if (seq != g_shared->reload_seq.load(std::memory_order_acquire)) return;
    g_loaded_reload_seq = seq;
    if (!next) return;
    g_data = std::make_shared<Profile>(std::move(*next));
    g_shared->table_entries.store(static_cast<std::uint32_t>(g_data->table.size()),
                                  std::memory_order_release);
}

void InjectDoumaCandidates(void* ranked_result) {
    if (!ranked_result || !g_profile || !g_shared) return;

    std::shared_ptr<const Profile> data;
    {
        std::lock_guard<std::mutex> lock(g_data_mutex);
        data = g_data;
    }
    if (!data) return;

    std::string raw;
    std::uint64_t epoch = 0;
    bool enabled = false;
    bool single_char = false;
    bool bridge = false;
    if (!ReadRawSnapshot(raw, epoch, enabled, single_char, bridge) || raw.empty()) return;

    // Read current native candidate pointers directly from ranked_result (+0x08 / +0x10).
    const auto* rr = static_cast<const std::uint8_t*>(ranked_result);
    void** begin = nullptr;
    void* const* end = nullptr;
    std::memcpy(&begin, rr + 0x08, sizeof(begin));
    std::memcpy(&end, rr + 0x10, sizeof(end));
    if (!begin || end < begin) return;

    const std::size_t native_count = static_cast<std::size_t>(end - begin);
    constexpr std::size_t max_ranked = 512;
    if (native_count > max_ranked) return;
    if (native_count) g_shared->composing_epoch.store(epoch, std::memory_order_release);
    if (!data->table.size() && !data->scheme.aux_enabled) return;

    std::vector<std::string> native_words;
    native_words.reserve(native_count < 32 ? native_count : 32);

    void* template_cand = native_count > 0 ? begin[0] : nullptr;

    for (std::size_t i = 0; i < native_count && i < 32; ++i) {
        std::string w;
        // Never compact unreadable slots: every index must still refer to its original object.
        if (!ReadCandidateTextUtf8(begin[i], w) && i == 0) return;
        native_words.push_back(std::move(w));
    }

    // Update or consume 4-code native snapshot cache for 5-key aux filtering.
    std::vector<std::string> cached_native;
    {
        std::lock_guard<std::mutex> lock(g_aux_cache_mutex);
        const std::size_t base_len = data->scheme.aux_base_len;
        if (data->scheme.aux_enabled && raw.size() == base_len) {
            g_aux_cache_epoch = epoch;
            g_aux_cache_code = raw;
            g_aux_cache_words = native_words;
        } else if (data->scheme.aux_enabled && raw.size() == base_len + 1 &&
                   g_aux_cache_epoch == epoch && g_aux_cache_code.size() == base_len &&
                   raw.compare(0, base_len, g_aux_cache_code) == 0) {
            cached_native = g_aux_cache_words;
        } else if (g_aux_cache_epoch != epoch) {
            g_aux_cache_epoch = epoch;
            g_aux_cache_code.clear();
            g_aux_cache_words.clear();
        }
    }

    PipelineRequest req;
    req.code = raw;
    req.page_size = 9;
    req.single_char_mode = single_char;
    req.native_known = true;
    req.native_count = native_words.size();
    if (!native_words.empty()) {
        req.native_first_text = native_words.front();
    }
    req.cached_native_words = std::move(cached_native);
    // The native list can span several pages. Keep the short-code limit, but
    // let MergeCandidates move overflow (e.g. ⑨ and ⑩) past the native first word.
    req.expanded = true;

    auto scheme = data->scheme;
    scheme.full_pinyin_bridge = bridge;
    const CandidatePipeline pipeline(scheme, data->table, &data->aux, nullptr);
    auto plan = pipeline.Evaluate(req);
    // A personal table can have arbitrarily many words at one code. Respect
    // the same native list bound when adding entries as when reading them.
    if (plan.items.size() > max_ranked - native_count) plan.items.resize(max_ranked - native_count);
    if (plan.items.empty()) return;
    Snapshot snapshot{raw, std::move(native_words)};
    // A native homograph can commit only the phonetic part (ping'q, shi'shi'c).
    // Give the table entry the full spelling and keep the partial native choice.
    if (plan.aux_mode) {
        snapshot.kinds.assign(snapshot.words.size(), NativeKind::Partial);
    } else if (raw.size() == 3 || raw.size() == scheme.single_char_code_len) {
        // A one-character match can leave the rest of a three- or four-key
        // code pending (pkq -> ping'q, isih -> chong'chang). This also holds
        // when personalization puts that partial match first in the list.
        void* two_character = nullptr;
        for (std::size_t i = 0; i < snapshot.words.size(); ++i) {
            const auto length = douma::common::Utf8CharLength(snapshot.words[i]);
            snapshot.kinds.push_back(length == 1 ? NativeKind::Partial : NativeKind::Plain);
            if (!two_character && length == 2) two_character = begin[i];
        }
        if (two_character && snapshot.kinds.front() == NativeKind::Partial) {
            template_cand = two_character;
        }
    }
    // A short one-key group is a contiguous prefix: no native-first slot or
    // page overflow can interleave it. Doubao adds its badge only to phrases.
    const bool one_key_prefix = raw.size() == 1 && plan.insert_index == 0 &&
                                plan.items.size() < req.page_size;
    const auto prefix_size = one_key_prefix ? plan.items.size() : 0;
    auto choices = MergeCandidates(snapshot, std::move(plan), req.page_size);

    // Move matching native objects with their metadata intact, before any insert
    // can reallocate the host vector.
    std::array<void*, 32> ordered{};
    std::size_t count = 0;
    for (const auto& item : choices) {
        if (!item.native_index) continue;
        if (count >= ordered.size() || *item.native_index >= req.native_count) return;
        ordered[count++] = begin[*item.native_index];
    }
    if (count != req.native_count) return;
    if (count) std::copy_n(ordered.begin(), count, begin);

    // The promoted matches now occupy the first native slots. Keep those
    // host-owned objects at the end and insert marked phrases in their place.
    std::size_t promoted = 0;
    for (std::size_t i = 0; i < prefix_size; ++i) {
        if (choices[i].native_index) {
            choices[i].native_index.reset();
            ++promoted;
        }
    }
    if (promoted) std::rotate(begin, begin + promoted, begin + native_count);

    std::uint32_t insert_pos = 0;
    std::uint64_t inserted = 0;
    for (const auto& item : choices) {
        if (item.native_index) {
            ++insert_pos;
            continue;
        }
        if (item.text.empty() || item.yield_native) continue;
        const std::wstring wide = Utf8ToWide(item.text);
        if (wide.empty()) continue;

        MsvcWstring msvc_text{};
        msvc_text.size = 0;
        msvc_text.capacity = 7;
        g_assign_wide(&msvc_text, wide.data(), wide.size());

        MsvcVectorU16 syl{};
        if (template_cand) {
            g_clone_syllables(template_cand, &syl);
        }

        MsvcString empty_extra{};
        empty_extra.size = 0;
        empty_extra.capacity = 15;

        // make_phrase consumes and destroys both msvc_text and syl internally.
        void* cand = g_make_phrase(&msvc_text, &syl, 0, &empty_extra);
        if (!cand) continue;

        g_insert_candidate(ranked_result, insert_pos, cand);
        ++insert_pos;
        ++inserted;
    }

    if (inserted > 0) {
        g_shared->injected_candidates.fetch_add(inserted, std::memory_order_relaxed);
    }
    const std::uint64_t final_count = g_candidate_count(ranked_result);
    g_shared->last_page_total.store(final_count, std::memory_order_relaxed);
}

std::uintptr_t __fastcall OnFinalizeRankedResult(void* ranked_result, std::uint32_t arg2) {
    thread_local bool in_hook = false;
    g_active_calls.fetch_add(1, std::memory_order_acquire);

    const std::uintptr_t ret = g_orig_finalize(ranked_result, arg2);

    if (!in_hook && g_patched.load(std::memory_order_acquire)) {
        in_hook = true;
        if (g_shared) {
            g_shared->hook_calls.fetch_add(1, std::memory_order_relaxed);
        }
        InjectDoumaCandidates(ranked_result);
        in_hook = false;
    }

    g_active_calls.fetch_sub(1, std::memory_order_release);
    return ret;
}

bool MatchCurrentModulePe(std::uintptr_t& base_out, const DoubaoProfile*& profile_out) {
    HMODULE exe = GetModuleHandleW(nullptr);
    if (!exe) return false;
    const auto base = reinterpret_cast<std::uintptr_t>(exe);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    const auto* profile = MatchExactDoubaoPe(nt->FileHeader.TimeDateStamp,
                                             nt->OptionalHeader.SizeOfImage);
    if (!profile) return false;
    base_out = base;
    profile_out = profile;
    return true;
}

void* AllocNearRelay(std::uintptr_t call_site, void* target) {
    // Search within +/-1.5GB for a free 64KB-aligned page for the 14-byte jump stub.
    const std::uintptr_t gran = 0x10000;
    const std::uintptr_t start = (call_site & ~(gran - 1));
    for (std::int64_t delta = gran; delta < 0x60000000LL; delta += gran) {
        for (int sign : {1, -1}) {
            const std::int64_t cand = static_cast<std::int64_t>(start) + sign * delta;
            if (cand <= 0x10000) continue;
            void* mem = VirtualAlloc(reinterpret_cast<void*>(static_cast<std::uintptr_t>(cand)),
                                     0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            if (!mem) continue;
            const std::int64_t rel =
                static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(mem)) -
                static_cast<std::int64_t>(call_site + 5);
            if (rel >= INT32_MIN && rel <= INT32_MAX) {
                auto* stub = static_cast<std::uint8_t*>(mem);
                // ff 25 00 00 00 00 <8-byte target>  (jmp qword ptr [rip+0])
                stub[0] = 0xff;
                stub[1] = 0x25;
                stub[2] = 0x00;
                stub[3] = 0x00;
                stub[4] = 0x00;
                stub[5] = 0x00;
                const auto addr = reinterpret_cast<std::uint64_t>(target);
                std::memcpy(stub + 6, &addr, sizeof(addr));
                FlushInstructionCache(GetCurrentProcess(), stub, 14);
                return mem;
            }
            VirtualFree(mem, 0, MEM_RELEASE);
        }
    }
    return nullptr;
}

bool InstallHook() {
    if (!MatchCurrentModulePe(g_base, g_profile)) {
        if (g_shared) g_shared->hook_status.store(kHookVersionMismatch, std::memory_order_release);
        return false;
    }

    g_call_site = reinterpret_cast<std::uint8_t*>(g_base + g_profile->hook_call_rva);
    if (std::memcmp(g_call_site, g_profile->expected_call_bytes.data(), 5) != 0) {
        if (g_shared) g_shared->hook_status.store(kHookPatchFailed, std::memory_order_release);
        return false;
    }

    g_orig_finalize = reinterpret_cast<FnFinalizeRanked>(g_base + g_profile->original_callee_rva);
    g_insert_candidate = reinterpret_cast<FnInsertCandidate>(g_base + g_profile->insert_candidate_rva);
    g_candidate_count = reinterpret_cast<FnCandidateCount>(g_base + g_profile->candidate_count_rva);
    g_assign_wide = reinterpret_cast<FnAssignWide>(g_base + g_profile->assign_wide_rva);
    g_clone_syllables = reinterpret_cast<FnCloneSyllables>(g_base + g_profile->clone_syllables_rva);
    g_make_phrase = reinterpret_cast<FnMakePhrase>(g_base + g_profile->make_phrase_rva);

    g_relay = AllocNearRelay(reinterpret_cast<std::uintptr_t>(g_call_site),
                             reinterpret_cast<void*>(&OnFinalizeRankedResult));
    if (!g_relay) {
        if (g_shared) g_shared->hook_status.store(kHookPatchFailed, std::memory_order_release);
        return false;
    }

    const std::int32_t rel = static_cast<std::int32_t>(
        static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(g_relay)) -
        static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(g_call_site) + 5));

    DWORD old_prot = 0;
    if (!VirtualProtect(g_call_site, 5, PAGE_EXECUTE_READWRITE, &old_prot)) {
        VirtualFree(g_relay, 0, MEM_RELEASE);
        g_relay = nullptr;
        if (g_shared) g_shared->hook_status.store(kHookPatchFailed, std::memory_order_release);
        return false;
    }

    std::uint8_t patch[5]{};
    patch[0] = 0xe8;
    std::memcpy(patch + 1, &rel, sizeof(rel));
    std::memcpy(g_call_site, patch, 5);
    FlushInstructionCache(GetCurrentProcess(), g_call_site, 5);
    VirtualProtect(g_call_site, 5, old_prot, &old_prot);

    g_patched.store(true, std::memory_order_release);
    if (g_shared) g_shared->hook_status.store(kHookActive, std::memory_order_release);
    return true;
}

void UninstallHook() {
    if (g_patched.exchange(false, std::memory_order_acq_rel) && g_call_site && g_profile) {
        DWORD old_prot = 0;
        if (VirtualProtect(g_call_site, 5, PAGE_EXECUTE_READWRITE, &old_prot)) {
            std::memcpy(g_call_site, g_profile->expected_call_bytes.data(), 5);
            FlushInstructionCache(GetCurrentProcess(), g_call_site, 5);
            VirtualProtect(g_call_site, 5, old_prot, &old_prot);
        }
    }
    for (int i = 0; i < 100 && g_active_calls.load(std::memory_order_acquire) > 0; ++i) {
        Sleep(10);
    }
    if (g_relay) {
        VirtualFree(g_relay, 0, MEM_RELEASE);
        g_relay = nullptr;
    }
    if (g_shared) {
        g_shared->hook_status.store(kHookUnloaded, std::memory_order_release);
        UnmapViewOfFile(g_shared);
        g_shared = nullptr;
    }
    if (g_map) {
        CloseHandle(g_map);
        g_map = nullptr;
    }
}

DWORD WINAPI InitAndWatchThread(LPVOID) {
    g_map = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, kSharedMemName);
    if (g_map) {
        g_shared = static_cast<SharedState*>(
            MapViewOfFile(g_map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedState)));
    }
    if (!g_shared || g_shared->magic != kSharedMagic || g_shared->version != kSharedVersion) {
        UninstallHook();
        FreeLibraryAndExitThread(g_self, 1);
        return 1;
    }

    ReloadDictionariesIfNeeded();
    if (!InstallHook()) {
        UninstallHook();
        FreeLibraryAndExitThread(g_self, 2);
        return 2;
    }

    HANDLE unload_ev = OpenEventW(SYNCHRONIZE, FALSE, kUnloadEventName);
    while (g_patched.load(std::memory_order_acquire)) {
        if (g_shared->unload_requested.load(std::memory_order_acquire) != 0) break;
        if (unload_ev && WaitForSingleObject(unload_ev, 100) == WAIT_OBJECT_0) break;
        if (!unload_ev) Sleep(100);
        // The watcher owns disk I/O. Input callbacks only take an immutable snapshot.
        ReloadDictionariesIfNeeded();
    }
    if (unload_ev) CloseHandle(unload_ev);

    UninstallHook();
    FreeLibraryAndExitThread(g_self, 0);
    return 0;
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = module;
        DisableThreadLibraryCalls(module);
        HANDLE th = CreateThread(nullptr, 0, InitAndWatchThread, nullptr, 0, nullptr);
        if (th) CloseHandle(th);
    } else if (reason == DLL_PROCESS_DETACH) {
        UninstallHook();
    }
    return TRUE;
}
