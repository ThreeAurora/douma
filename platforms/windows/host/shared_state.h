#pragma once

#include <atomic>
#include <cstdint>

namespace douma::windows::host {

inline constexpr wchar_t kSharedMemName[] = L"Local\\DoumaSharedState_v1";
inline constexpr wchar_t kUnloadEventName[] = L"Local\\DoumaUnloadEvent_v1";
inline constexpr std::uint32_t kSharedMagic = 0x444D4131u;  // "DMA1"
inline constexpr std::uint32_t kSharedVersion = 3u;

// Fixed-size POD shared between DoumaHost.exe (single session/key tracker) and
// douma_service_hook.dll (running inside ImeService.exe).
// Uses a seqlock-style counter (`raw_seq`, odd while writing) so the hook reads
// a consistent raw code snapshot without taking any cross-process lock.
struct alignas(64) SharedState {
    std::uint32_t magic;
    std::uint32_t version;

    // Written by DoumaHost.exe:
    std::atomic<std::uint32_t> enabled;           // 1 = active, 0 = paused / English mode
    std::atomic<std::uint32_t> single_char_mode;  // 1 = single-char mode
    std::atomic<std::uint32_t> reload_seq;        // bump to trigger table reload
    std::atomic<std::uint32_t> unload_requested;  // 1 = unhook and exit hook cleanly

    // Seqlock for raw code (ASCII lowercase a-z, null-terminated, <= 63 chars).
    std::atomic<std::uint64_t> raw_seq;
    std::uint64_t session_epoch;  // increments on focus change / cancel / commit
    std::uint32_t raw_len;
    std::uint32_t full_pinyin_bridge;  // Effective mode of this composition, including tray changes.
    char raw_code[64];

    // UTF-8 file paths (null-terminated) for table, aux1.tsv, and optional scheme.ini.
    char table_path[512];
    char aux_path[512];
    char scheme_path[512];

    // Written by douma_service_hook.dll (privacy-safe counters only, no text):
    std::atomic<std::uint32_t> hook_status;  // 0=init, 1=active, 2=version_mismatch, 3=patch_failed, 4=unloaded
    std::atomic<std::uint32_t> table_entries;
    std::atomic<std::uint64_t> hook_calls;
    std::atomic<std::uint64_t> injected_candidates;
    std::atomic<std::uint64_t> last_page_total;
    std::atomic<std::uint64_t> composing_epoch;  // Doubao returned candidates for this session.
};

enum HookStatus : std::uint32_t {
    kHookInit = 0,
    kHookActive = 1,
    kHookVersionMismatch = 2,
    kHookPatchFailed = 3,
    kHookUnloaded = 4,
};

}  // namespace douma::windows::host
