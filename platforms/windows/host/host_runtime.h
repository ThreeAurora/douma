#pragma once

#define UNICODE
#define _UNICODE
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "core/scheme.h"
#include "shared_state.h"

#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>

namespace douma::windows::host {

struct TableSelection;

inline constexpr UINT kWmFlushBridge = WM_APP + 21;

enum class AttachResult {
    Attached,
    AlreadyAttached,
    ImeNotRunning,
    VersionMismatch,
    DllMissing,
    InjectFailed,
    HookActivateFailed,
};

struct HostConfig {
    std::filesystem::path dll_path;
    std::filesystem::path table_path;
    std::filesystem::path aux_path;
    std::filesystem::path scheme_path;
    bool enabled = true;
    bool single_char = false;
    bool full_pinyin_bridge = false;
};

class HostRuntime {
public:
    HostRuntime() = default;
    ~HostRuntime();

    HostRuntime(const HostRuntime&) = delete;
    HostRuntime& operator=(const HostRuntime&) = delete;

    // Initialize shared memory and validate code table.
    bool Initialize(const HostConfig& config, std::size_t& loaded_entries_out);

    // Install low-level keyboard, mouse, and foreground hooks on current thread.
    // Pass notify_hwnd (optional) so async bridge keystrokes post to that HWND;
    // otherwise they post via PostThreadMessageW to the calling thread.
    void StartInputHooks(HWND notify_hwnd = nullptr);
    void StopInputHooks();

    // Execute queued async SendInput batches on the UI/message-loop thread.
    void FlushPendingInputs();

    // Find ImeService.exe, verify exact PE identity, and attach if needed.
    AttachResult EnsureAttached(DWORD& pid_out, DWORD& win32_err_out);

    // Runtime controls (safe to call from tray UI thread).
    void SetEnabled(bool enabled);
    bool Enabled() const;
    const std::wstring& AttachedVersion() const { return attached_version_; }
    void SetSingleCharMode(bool single_char);
    bool SingleCharMode() const;
    void SetFullPinyinBridge(bool enabled);
    bool FullPinyinBridge() const;
    bool TriggerReload();
    bool SelectTables(const TableSelection& selection);

    std::uint32_t HookStatusCode() const;
    std::uint64_t HookCalls() const;
    std::uint64_t InjectedCandidates() const;

    // Cleanly unhook ImeService.exe and release all resources.
    void Shutdown();

    static DWORD FindImeServicePid(std::wstring& exe_path_out);
    static bool VerifyPeFile(const std::wstring& exe_path, std::uint32_t& ts_out,
                             std::uint32_t& size_out);
    static bool SignalExistingUnload();

private:
    struct PendingOp {
        HWND field = nullptr;
        std::size_t backspaces = 0;
        std::string letters;
    };

    static LRESULT CALLBACK LowLevelKeyboardProc(int code, WPARAM wparam, LPARAM lparam);
    static LRESULT CALLBACK LowLevelMouseProc(int code, WPARAM wparam, LPARAM lparam);
    static void CALLBACK ForegroundChanged(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    static bool IsForegroundChineseIme();

    void PublishRaw(bool bump_epoch);
    void ResetRaw();
    bool IsDoubaoActivelyComposing() const;
    void EnqueueDiff(const std::string& target_host);
    void EnqueueSingleVk(WORD vk);
    std::string FullPinyinSpelling() const;
    void NotifyFlush();
    void ApplyScheme(core::Scheme scheme);
    bool CommitRaw(WORD key);
    bool HandleDeferredShift(const KBDLLHOOKSTRUCT& key, bool down);

    HostConfig config_;
    core::Scheme scheme_ = core::DefaultJdeScheme();
    HANDLE map_ = nullptr;
    HANDLE unload_ev_ = nullptr;
    SharedState* shared_ = nullptr;
    HHOOK kb_hook_ = nullptr;
    HHOOK mouse_hook_ = nullptr;
    HWINEVENTHOOK fg_hook_ = nullptr;
    HWND notify_hwnd_ = nullptr;
    DWORD owner_thread_id_ = 0;
    DWORD attached_pid_ = 0;
    std::wstring attached_version_;

    std::string raw_;
    std::string sent_host_;
    bool bridge_active_ = false;
    std::uint64_t epoch_ = 1;
    HWND composition_field_ = nullptr;
    WORD deferred_shift_ = 0;
    bool shift_down_ = false;
    bool shift_chord_ = false;
    bool semicolon_apostrophe_ = true;
    bool tab_page_down_ = true;

    std::mutex queue_mutex_;
    std::deque<PendingOp> pending_ops_;

    static HostRuntime* instance_;
};

}  // namespace douma::windows::host
