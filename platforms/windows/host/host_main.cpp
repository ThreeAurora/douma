// DoumaHost.exe — CLI launcher & diagnostic tool for Doubao IME.
#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>

#include "host_runtime.h"
#include "doubao_profile.h"

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <string>

namespace {

using namespace douma::windows::host;

DWORD g_main_thread_id = 0;
std::atomic<bool> g_stopping{false};

std::filesystem::path ExeDir() {
    wchar_t buf[MAX_PATH]{};
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::filesystem::path(std::wstring(buf, n)).parent_path();
}

BOOL WINAPI ConsoleCtrlHandler(DWORD ctrl_type) {
    if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_CLOSE_EVENT ||
        ctrl_type == CTRL_BREAK_EVENT) {
        g_stopping.store(true, std::memory_order_release);
        if (g_main_thread_id) PostThreadMessageW(g_main_thread_id, WM_QUIT, 0, 0);
        return TRUE;
    }
    return FALSE;
}

void PrintUsage() {
    std::printf("Usage: DoumaHost.exe [--table <path>] [--aux <path>] [--scheme <path>] "
                "[--single-char] [--full-pinyin] [--dry-run] [--unload]\n");
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);

    HostConfig cfg;
    bool dry_run = false;
    bool unload_only = false;

    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        if (arg == L"--help" || arg == L"-h") {
            PrintUsage();
            return 0;
        } else if (arg == L"--table" && i + 1 < argc) {
            cfg.table_path = argv[++i];
        } else if (arg == L"--aux" && i + 1 < argc) {
            cfg.aux_path = argv[++i];
        } else if (arg == L"--scheme" && i + 1 < argc) {
            cfg.scheme_path = argv[++i];
        } else if (arg == L"--single-char") {
            cfg.single_char = true;
        } else if (arg == L"--full-pinyin") {
            cfg.full_pinyin_bridge = true;
        } else if (arg == L"--dry-run") {
            dry_run = true;
        } else if (arg == L"--unload") {
            unload_only = true;
        }
    }

    if (unload_only) {
        if (HostRuntime::SignalExistingUnload()) {
            std::printf("[DoumaHost] Unload signal sent.\n");
            return 0;
        }
        std::printf("[DoumaHost] No active Douma session found.\n");
        return 1;
    }

    const auto exe_dir = ExeDir();
    cfg.dll_path = exe_dir / L"douma_service_hook.dll";
    if (cfg.table_path.empty()) {
        if (std::filesystem::exists(exe_dir / L"data" / L"code_table.txt"))
            cfg.table_path = exe_dir / L"data" / L"code_table.txt";
        else if (std::filesystem::exists(exe_dir / L"code_table.txt"))
            cfg.table_path = exe_dir / L"code_table.txt";
        else if (std::filesystem::exists(L"data/code_table.txt"))
            cfg.table_path = L"data/code_table.txt";
    }
    if (cfg.aux_path.empty() && !cfg.table_path.empty()) {
        const auto sibling = cfg.table_path.parent_path() / L"aux1.tsv";
        if (std::filesystem::exists(sibling)) cfg.aux_path = sibling;
    }
    if (cfg.scheme_path.empty() && !cfg.table_path.empty()) {
        const auto sibling = cfg.table_path.parent_path() / L"scheme.ini";
        if (std::filesystem::exists(sibling)) cfg.scheme_path = sibling;
    }

    if (dry_run) {
        std::wstring ime_path;
        const DWORD pid = HostRuntime::FindImeServicePid(ime_path);
        if (!pid) {
            std::printf("[DoumaHost] ImeService.exe is not running in this session.\n");
            return 2;
        }
        std::uint32_t ts = 0, sz = 0;
        if (ime_path.empty() || !HostRuntime::VerifyPeFile(ime_path, ts, sz)) {
            std::printf("[DoumaHost] Unsupported Doubao version (ts=0x%08x, size=0x%08x).\n",
                        ts, sz);
            return 3;
        }
        std::printf("[DoumaHost] Verified Doubao %s ImeService.exe (PID=%lu). Dry run OK.\n",
                    MatchExactDoubaoPe(ts, sz)->version_name,
                    static_cast<unsigned long>(pid));
        return 0;
    }

    HostRuntime runtime;
    std::size_t entries = 0;
    if (!runtime.Initialize(cfg, entries)) {
        std::printf("[DoumaHost] Failed to initialize runtime or load code table.\n");
        return 1;
    }
    std::printf("[DoumaHost] Loaded code table: %zu entries.\n", entries);

    DWORD pid = 0, err = 0;
    const AttachResult res = runtime.EnsureAttached(pid, err);
    if (res != AttachResult::Attached && res != AttachResult::AlreadyAttached) {
        std::printf("[DoumaHost] Failed to attach (code=%d, win32=%lu). Try Administrator.\n",
                    static_cast<int>(res), static_cast<unsigned long>(err));
        return 6;
    }
    std::printf("[DoumaHost] Active on ImeService.exe (PID=%lu)! Press Ctrl+C to cleanly unhook.\n",
                static_cast<unsigned long>(pid));

    g_main_thread_id = GetCurrentThreadId();
    SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);
    runtime.StartInputHooks();

    MSG msg{};
    while (!g_stopping.load(std::memory_order_acquire) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == kWmFlushBridge) {
            runtime.FlushPendingInputs();
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    const auto calls = runtime.HookCalls();
    const auto injected = runtime.InjectedCandidates();
    runtime.Shutdown();
    std::printf("[DoumaHost] Unhooked cleanly (calls=%llu, injected=%llu).\n",
                static_cast<unsigned long long>(calls),
                static_cast<unsigned long long>(injected));
    return 0;
}
