#include "host_runtime.h"

#include <imm.h>
#include <tlhelp32.h>

#include "table_selection.h"
#include "win_utf8.h"
#include "doubao_profile.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <vector>

namespace douma::windows::host {

namespace {

using namespace douma::core;

constexpr WPARAM kImcGetConversionMode = 0x0001;
constexpr WPARAM kImcGetOpenStatus = 0x0005;

std::optional<Profile> LoadConfiguredProfile(const HostConfig& config) {
    if (!config.data_dir.empty()) return TableSelection::Read(config.data_dir).Load(config.data_dir);
    return LoadHostProfile(config.table_path, config.aux_path, config.scheme_path);
}

void CopyUtf8Field(char* dst, std::size_t cap, const std::string& src) {
    const std::size_t n = src.size() < cap - 1 ? src.size() : cap - 1;
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

HWND FocusedField() {
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    return GetGUIThreadInfo(0, &info) ? info.hwndFocus : nullptr;
}

INPUT KeyDown(WORD vk) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = vk;
    input.ki.dwExtraInfo = kDoumaSyntheticTag;
    return input;
}

void AppendVkPair(std::vector<INPUT>& inputs, WORD vk) {
    const INPUT down = KeyDown(vk);
    INPUT up = down;
    up.ki.dwFlags = KEYEVENTF_KEYUP;
    inputs.push_back(down);
    inputs.push_back(up);
}

bool InjectDll(DWORD pid, const std::wstring& dll_path, DWORD& last_err_out) {
    last_err_out = 0;
    HANDLE proc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                                  PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                              FALSE, pid);
    if (!proc) {
        last_err_out = GetLastError();
        return false;
    }

    const std::size_t bytes = (dll_path.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) {
        last_err_out = GetLastError();
        CloseHandle(proc);
        return false;
    }
    if (!WriteProcessMemory(proc, remote, dll_path.c_str(), bytes, nullptr)) {
        last_err_out = GetLastError();
        VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        CloseHandle(proc);
        return false;
    }

    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    auto load_lib = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(k32, "LoadLibraryW"));
    HANDLE th = CreateRemoteThread(proc, nullptr, 0, load_lib, remote, 0, nullptr);
    if (!th) {
        last_err_out = GetLastError();
        VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        CloseHandle(proc);
        return false;
    }

    WaitForSingleObject(th, 5000);
    CloseHandle(th);
    VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
    CloseHandle(proc);
    return true;
}

}  // namespace

HostRuntime* HostRuntime::instance_ = nullptr;

HostRuntime::~HostRuntime() {
    Shutdown();
}

bool HostRuntime::Initialize(const HostConfig& config, std::size_t& loaded_entries_out) {
    loaded_entries_out = 0;
    config_ = config;

    auto profile = LoadConfiguredProfile(config_);
    if (!profile) return false;
    loaded_entries_out = profile->table.size();
    scheme_ = std::move(profile->scheme);
    if (scheme_.full_pinyin_bridge) {
        config_.full_pinyin_bridge = true;
    }

    unload_ev_ = CreateEventW(nullptr, TRUE, FALSE, kUnloadEventName);
    if (unload_ev_) ResetEvent(unload_ev_);

    map_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                              sizeof(SharedState), kSharedMemName);
    if (!map_) return false;

    shared_ = static_cast<SharedState*>(
        MapViewOfFile(map_, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedState)));
    if (!shared_) {
        CloseHandle(map_);
        map_ = nullptr;
        return false;
    }

    std::memset(shared_, 0, sizeof(SharedState));
    shared_->magic = kSharedMagic;
    shared_->version = kSharedVersion;
    shared_->enabled.store(config_.enabled ? 1u : 0u, std::memory_order_release);
    shared_->single_char_mode.store(config_.single_char ? 1u : 0u, std::memory_order_release);
    shared_->reload_seq.store(1u, std::memory_order_release);
    shared_->unload_requested.store(0u, std::memory_order_release);
    shared_->hook_status.store(kHookInit, std::memory_order_release);

    // SharedState v3 identifies tray mode by its selection file path.
    const auto table_path = !config_.data_dir.empty() ? SelectionPath(config_.data_dir) : config_.table_path;
    CopyUtf8Field(shared_->table_path, sizeof(shared_->table_path),
                  WideToUtf8(std::filesystem::absolute(table_path).wstring()));
    if (!config_.aux_path.empty()) {
        CopyUtf8Field(shared_->aux_path, sizeof(shared_->aux_path),
                      WideToUtf8(std::filesystem::absolute(config_.aux_path).wstring()));
    }
    if (!config_.scheme_path.empty()) {
        CopyUtf8Field(shared_->scheme_path, sizeof(shared_->scheme_path),
                      WideToUtf8(std::filesystem::absolute(config_.scheme_path).wstring()));
    }
    return true;
}

void HostRuntime::StartInputHooks(HWND notify_hwnd) {
    instance_ = this;
    notify_hwnd_ = notify_hwnd;
    owner_thread_id_ = GetCurrentThreadId();
    if (!kb_hook_) {
        kb_hook_ = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, nullptr, 0);
    }
    if (!mouse_hook_) {
        mouse_hook_ = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, nullptr, 0);
    }
    if (!fg_hook_) {
        fg_hook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
                                   nullptr, ForegroundChanged, 0, 0, WINEVENT_OUTOFCONTEXT);
    }
}

void HostRuntime::StopInputHooks() {
    if (fg_hook_) {
        UnhookWinEvent(fg_hook_);
        fg_hook_ = nullptr;
    }
    if (mouse_hook_) {
        UnhookWindowsHookEx(mouse_hook_);
        mouse_hook_ = nullptr;
    }
    if (kb_hook_) {
        UnhookWindowsHookEx(kb_hook_);
        kb_hook_ = nullptr;
    }
    notify_hwnd_ = nullptr;
    if (instance_ == this) instance_ = nullptr;
}

void HostRuntime::FlushPendingInputs() {
    std::deque<PendingOp> ops;
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        ops.swap(pending_ops_);
    }
    if (ops.empty() || !Enabled() || HookStatusCode() != kHookActive) return;
    const auto field = FocusedField();
    if (!field) return;

    std::vector<INPUT> inputs;
    inputs.reserve(32);
    for (const auto& op : ops) {
        if (op.field != field) continue;
        for (std::size_t i = 0; i < op.backspaces; ++i) {
            AppendVkPair(inputs, VK_BACK);
        }
        for (char c : op.letters) {
            if (c >= 'a' && c <= 'z') {
                AppendVkPair(inputs, static_cast<WORD>('A' + (c - 'a')));
            } else if (c == '2' || c == '3') {
                AppendVkPair(inputs, static_cast<WORD>(c));
            } else if (c == '=') {
                AppendVkPair(inputs, VK_OEM_PLUS);
            }
        }
    }
    if (!inputs.empty() && field == FocusedField()) {
        SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
    }
}

AttachResult HostRuntime::EnsureAttached(DWORD& pid_out, DWORD& win32_err_out) {
    pid_out = 0;
    win32_err_out = 0;
    if (!shared_) return AttachResult::HookActivateFailed;

    std::wstring ime_exe_path;
    const DWORD pid = FindImeServicePid(ime_exe_path);
    pid_out = pid;
    if (pid != attached_pid_) {
        ResetRaw();
        shared_->hook_status.store(kHookInit, std::memory_order_release);
        attached_pid_ = 0;
        attached_version_.clear();
    }
    if (!pid) {
        return AttachResult::ImeNotRunning;
    }

    if (pid == attached_pid_ &&
        shared_->hook_status.load(std::memory_order_acquire) == kHookActive) {
        return AttachResult::AlreadyAttached;
    }

    std::uint32_t ts = 0, img_size = 0;
    if (ime_exe_path.empty() || !VerifyPeFile(ime_exe_path, ts, img_size)) {
        shared_->hook_status.store(kHookVersionMismatch, std::memory_order_release);
        return AttachResult::VersionMismatch;
    }

    if (config_.dll_path.empty() || !std::filesystem::exists(config_.dll_path)) {
        return AttachResult::DllMissing;
    }

    if (unload_ev_) ResetEvent(unload_ev_);
    shared_->unload_requested.store(0u, std::memory_order_release);
    shared_->hook_status.store(kHookInit, std::memory_order_release);

    if (!InjectDll(pid, std::filesystem::absolute(config_.dll_path).wstring(), win32_err_out)) {
        return AttachResult::InjectFailed;
    }

    std::uint32_t status = kHookInit;
    for (int i = 0; i < 30; ++i) {
        status = shared_->hook_status.load(std::memory_order_acquire);
        if (status != kHookInit) break;
        Sleep(100);
    }
    if (status != kHookActive) {
        return status == kHookVersionMismatch ? AttachResult::VersionMismatch
                                              : AttachResult::HookActivateFailed;
    }

    const std::string_view version = MatchExactDoubaoPe(ts, img_size)->version_name;
    attached_version_.assign(version.begin(), version.end());
    attached_pid_ = pid;
    return AttachResult::Attached;
}

void HostRuntime::SetEnabled(bool enabled) {
    config_.enabled = enabled;
    if (shared_) {
        shared_->enabled.store(enabled ? 1u : 0u, std::memory_order_release);
    }
    if (!enabled) ResetRaw();
}

bool HostRuntime::Enabled() const {
    return shared_ ? shared_->enabled.load(std::memory_order_acquire) != 0 : config_.enabled;
}

void HostRuntime::SetSingleCharMode(bool single_char) {
    config_.single_char = single_char;
    if (shared_) {
        shared_->single_char_mode.store(single_char ? 1u : 0u, std::memory_order_release);
    }
}

bool HostRuntime::SingleCharMode() const {
    return shared_ ? shared_->single_char_mode.load(std::memory_order_acquire) != 0
                   : config_.single_char;
}

void HostRuntime::SetFullPinyinBridge(bool enabled) {
    config_.full_pinyin_bridge = enabled;
    ResetRaw();
}

bool HostRuntime::FullPinyinBridge() const {
    return config_.full_pinyin_bridge;
}

bool HostRuntime::TriggerReload() {
    auto profile = LoadConfiguredProfile(config_);
    if (!profile) return false;
    ApplyScheme(std::move(profile->scheme));
    return true;
}

bool HostRuntime::SelectTables(const TableSelection& selection) {
    if (config_.data_dir.empty()) return false;
    const auto& dir = config_.data_dir;
    auto profile = selection.Load(dir);
    if (!profile || !selection.Save(dir)) return false;
    ApplyScheme(std::move(profile->scheme));
    return true;
}

void HostRuntime::ApplyScheme(core::Scheme scheme) {
    if (scheme_.full_pinyin_bridge != scheme.full_pinyin_bridge)
        config_.full_pinyin_bridge = scheme.full_pinyin_bridge;
    scheme_ = std::move(scheme);
    ResetRaw();
    if (shared_) {
        shared_->reload_seq.fetch_add(1u, std::memory_order_acq_rel);
    }
}

std::uint32_t HostRuntime::HookStatusCode() const {
    return shared_ ? shared_->hook_status.load(std::memory_order_acquire) : kHookInit;
}

std::uint64_t HostRuntime::HookCalls() const {
    return shared_ ? shared_->hook_calls.load(std::memory_order_relaxed) : 0;
}

std::uint64_t HostRuntime::InjectedCandidates() const {
    return shared_ ? shared_->injected_candidates.load(std::memory_order_relaxed) : 0;
}

void HostRuntime::Shutdown() {
    StopInputHooks();
    if (shared_) {
        shared_->enabled.store(0u, std::memory_order_release);
        shared_->unload_requested.store(1u, std::memory_order_release);
    }
    if (unload_ev_) SetEvent(unload_ev_);

    if (shared_ && attached_pid_ != 0) {
        for (int i = 0; i < 30; ++i) {
            if (shared_->hook_status.load(std::memory_order_acquire) == kHookUnloaded) break;
            Sleep(100);
        }
    }
    attached_pid_ = 0;

    if (shared_) {
        UnmapViewOfFile(shared_);
        shared_ = nullptr;
    }
    if (map_) {
        CloseHandle(map_);
        map_ = nullptr;
    }
    if (unload_ev_) {
        CloseHandle(unload_ev_);
        unload_ev_ = nullptr;
    }
}

void HostRuntime::PublishRaw() {
    if (!shared_) return;
    const std::uint64_t seq = shared_->raw_seq.load(std::memory_order_relaxed);
    shared_->raw_seq.store(seq + 1, std::memory_order_release);
    shared_->session_epoch = keyboard_.epoch;
    const std::size_t len = keyboard_.raw.size() < 63 ? keyboard_.raw.size() : 63;
    shared_->raw_len = static_cast<std::uint32_t>(len);
    shared_->full_pinyin_bridge = keyboard_.bridge ? 1u : 0u;
    if (len > 0) std::memcpy(shared_->raw_code, keyboard_.raw.data(), len);
    shared_->raw_code[len] = '\0';
    shared_->raw_seq.store(seq + 2, std::memory_order_release);
}

void HostRuntime::ResetRaw() {
    if (keyboard_.Reset()) PublishRaw();
}

std::uintptr_t HostRuntime::Focus() {
    return reinterpret_cast<std::uintptr_t>(FocusedField());
}

std::uint64_t HostRuntime::ComposingEpoch() const {
    return shared_->composing_epoch.load(std::memory_order_acquire);
}

Modifiers HostRuntime::ReadModifiers() {
    const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    const bool win = ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) != 0;
    const bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool caps = (GetKeyState(VK_CAPITAL) & 1) != 0;
    return {ctrl || alt || win, shift, caps};
}

bool HostRuntime::IsForegroundChineseIme() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    const DWORD tid = GetWindowThreadProcessId(fg, nullptr);
    if (!tid) return false;

    const HKL hkl = GetKeyboardLayout(tid);
    const LANGID lang = LOWORD(reinterpret_cast<std::uintptr_t>(hkl));
    if (lang != 0x0804) return false;  // Not zh-CN keyboard layout

    GUITHREADINFO gti{};
    gti.cbSize = sizeof(gti);
    HWND target = fg;
    if (GetGUIThreadInfo(tid, &gti) && gti.hwndFocus) {
        target = gti.hwndFocus;
    }
    HWND ime_wnd = ImmGetDefaultIMEWnd(target);
    if (!ime_wnd) return true;  // Uncertain (e.g. sandboxed TSF) -> don't force English

    // TSF clients can report open without native conversion (Doubao popup)
    // or native conversion while closed (game chat). Either lets us track the
    // first letter. Remapping still requires Doubao to confirm this composition.
    DWORD_PTR open_status = 0;
    if (!SendMessageTimeoutW(ime_wnd, WM_IME_CONTROL, kImcGetOpenStatus, 0,
                             SMTO_ABORTIFHUNG | SMTO_BLOCK, 25, &open_status) || open_status) {
        return true;
    }
    DWORD_PTR conv_mode = 0;
    return SendMessageTimeoutW(ime_wnd, WM_IME_CONTROL, kImcGetConversionMode, 0,
                               SMTO_ABORTIFHUNG | SMTO_BLOCK, 25, &conv_mode) &&
           (conv_mode & IME_CMODE_NATIVE) != 0;
}

void HostRuntime::NotifyFlush() {
    if (notify_hwnd_) {
        PostMessageW(notify_hwnd_, kWmFlushBridge, 0, 0);
    } else if (owner_thread_id_) {
        PostThreadMessageW(owner_thread_id_, kWmFlushBridge, 0, 0);
    }
}

void HostRuntime::Enqueue(KeyDiff diff) {
    PendingOp op{FocusedField(), diff.backspaces, std::move(diff.letters)};
    if (op.backspaces == 0 && op.letters.empty()) return;
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        pending_ops_.push_back(std::move(op));
    }
    NotifyFlush();
}

void HostRuntime::ClearPending() {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    pending_ops_.clear();
}

bool HostRuntime::CommitRaw(std::uintptr_t field, const std::string& spelling, WORD key) {
    std::vector<INPUT> inputs;
    AppendVkPair(inputs, VK_ESCAPE);
    for (const char ch : spelling) AppendVkPair(inputs, static_cast<WORD>('A' + ch - 'a'));
    AppendVkPair(inputs, key);
    if (field != Focus()) return true;
    return SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT)) != 0;
}

bool HostRuntime::ReplayShift(WORD shift, KeyEvent event) {
    // Replay both downs together. Physical releases still pass through.
    INPUT inputs[] = {KeyDown(shift), KeyDown(event.key)};
    inputs[1].ki.wScan = event.scan;
    if (event.extended) inputs[1].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
    return SendInput(2, inputs, sizeof(INPUT)) == 2;
}

LRESULT CALLBACK HostRuntime::LowLevelKeyboardProc(int code, WPARAM wparam, LPARAM lparam) {
    auto* self = instance_;
    if (code == HC_ACTION && self && self->shared_ &&
        self->shared_->enabled.load(std::memory_order_relaxed) &&
        self->shared_->hook_status.load(std::memory_order_acquire) == kHookActive) {
        const auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lparam);
        const KeyEvent event{static_cast<WORD>(kb->vkCode),
                             wparam == WM_KEYDOWN || wparam == WM_SYSKEYDOWN,
                             wparam == WM_KEYUP || wparam == WM_SYSKEYUP,
                             kb->dwExtraInfo, static_cast<WORD>(kb->scanCode),
                             (kb->flags & LLKHF_EXTENDED) != 0};
        if (self->keyboard_.Handle(event, self->scheme_, self->config_.full_pinyin_bridge, *self))
            return 1;
    }
    return CallNextHookEx(self ? self->kb_hook_ : nullptr, code, wparam, lparam);
}

LRESULT CALLBACK HostRuntime::LowLevelMouseProc(int code, WPARAM wparam, LPARAM lparam) {
    auto* self = instance_;
    if (code == HC_ACTION && self &&
        (wparam == WM_LBUTTONDOWN || wparam == WM_RBUTTONDOWN)) {
        self->ResetRaw();
    }
    return CallNextHookEx(self ? self->mouse_hook_ : nullptr, code, wparam, lparam);
}

void CALLBACK HostRuntime::ForegroundChanged(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (instance_) instance_->ResetRaw();
}

DWORD HostRuntime::FindImeServicePid(std::wstring& exe_path_out) {
    DWORD my_session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &my_session);

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    DWORD found_pid = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"ImeService.exe") == 0) {
                DWORD sess = 0;
                if (ProcessIdToSessionId(pe.th32ProcessID, &sess) && sess == my_session) {
                    found_pid = pe.th32ProcessID;
                    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, found_pid);
                    if (proc) {
                        wchar_t path_buf[MAX_PATH]{};
                        DWORD sz = MAX_PATH;
                        if (QueryFullProcessImageNameW(proc, 0, path_buf, &sz)) {
                            exe_path_out.assign(path_buf, sz);
                        }
                        CloseHandle(proc);
                    }
                    break;
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found_pid;
}

bool HostRuntime::VerifyPeFile(const std::wstring& exe_path, std::uint32_t& ts_out,
                               std::uint32_t& size_out) {
    std::ifstream in(std::filesystem::path(exe_path), std::ios::binary);
    if (!in) return false;
    IMAGE_DOS_HEADER dos{};
    in.read(reinterpret_cast<char*>(&dos), sizeof(dos));
    if (!in || dos.e_magic != IMAGE_DOS_SIGNATURE) return false;
    in.seekg(dos.e_lfanew, std::ios::beg);
    IMAGE_NT_HEADERS64 nt{};
    in.read(reinterpret_cast<char*>(&nt), sizeof(nt));
    if (!in || nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;
    ts_out = nt.FileHeader.TimeDateStamp;
    size_out = nt.OptionalHeader.SizeOfImage;
    return MatchExactDoubaoPe(ts_out, size_out) != nullptr;
}

bool HostRuntime::SignalExistingUnload() {
    HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, kUnloadEventName);
    if (!ev) return false;
    SetEvent(ev);
    CloseHandle(ev);
    return true;
}

}  // namespace douma::windows::host
