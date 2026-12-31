#include "host_runtime.h"

#include <imm.h>
#include <tlhelp32.h>

#include "core/alias_rule.h"
#include "table_selection.h"
#include "core/shuangpin.h"
#include "doubao_profile.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <vector>

namespace douma::windows::host {

namespace {

using namespace douma::core;

constexpr ULONG_PTR kDoumaSyntheticTag = 0x444D4131ULL;
constexpr WPARAM kImcGetConversionMode = 0x0001;
constexpr WPARAM kImcGetOpenStatus = 0x0005;

std::string WideToUtf8(const std::wstring& s) {
    if (s.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                      nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}

void CopyUtf8Field(char* dst, std::size_t cap, const std::string& src) {
    const std::size_t n = src.size() < cap - 1 ? src.size() : cap - 1;
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

HWND FocusedField() {
    GUITHREADINFO info{sizeof(info)};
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

    auto profile = LoadHostProfile(config_.table_path, config_.aux_path, config_.scheme_path);
    if (!profile) return false;
    loaded_entries_out = profile->table.size();
    scheme_ = std::move(profile->scheme);
    if (scheme_.full_pinyin_bridge) {
        config_.full_pinyin_bridge = true;
    }
    semicolon_apostrophe_ = scheme_.enable_semicolon_apostrophe;
    tab_page_down_ = scheme_.tab_page_down;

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

    CopyUtf8Field(shared_->table_path, sizeof(shared_->table_path),
                  WideToUtf8(std::filesystem::absolute(config_.table_path).wstring()));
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
    auto profile = LoadHostProfile(config_.table_path, config_.aux_path, config_.scheme_path);
    if (!profile) return false;
    ApplyScheme(std::move(profile->scheme));
    return true;
}

bool HostRuntime::SelectTables(const TableSelection& selection) {
    const auto dir = config_.table_path.parent_path().parent_path();
    auto profile = selection.Load(dir);
    if (!profile || !selection.Save(dir)) return false;
    ApplyScheme(std::move(profile->scheme));
    return true;
}

void HostRuntime::ApplyScheme(core::Scheme scheme) {
    if (scheme_.full_pinyin_bridge != scheme.full_pinyin_bridge)
        config_.full_pinyin_bridge = scheme.full_pinyin_bridge;
    scheme_ = std::move(scheme);
    semicolon_apostrophe_ = scheme_.enable_semicolon_apostrophe;
    tab_page_down_ = scheme_.tab_page_down;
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

void HostRuntime::PublishRaw(bool bump_epoch) {
    if (!shared_) return;
    if (bump_epoch) ++epoch_;
    const std::uint64_t seq = shared_->raw_seq.load(std::memory_order_relaxed);
    shared_->raw_seq.store(seq + 1, std::memory_order_release);
    shared_->session_epoch = epoch_;
    const std::size_t len = raw_.size() < 63 ? raw_.size() : 63;
    shared_->raw_len = static_cast<std::uint32_t>(len);
    shared_->full_pinyin_bridge = bridge_active_ ? 1u : 0u;
    if (len > 0) std::memcpy(shared_->raw_code, raw_.data(), len);
    shared_->raw_code[len] = '\0';
    shared_->raw_seq.store(seq + 2, std::memory_order_release);
}

void HostRuntime::ResetRaw() {
    deferred_shift_ = 0;
    sent_host_.clear();
    bridge_active_ = false;
    if (!raw_.empty()) {
        raw_.clear();
        composition_field_ = nullptr;
        PublishRaw(true);
    }
}

bool HostRuntime::IsDoubaoActivelyComposing() const {
    return shared_ && !raw_.empty() && composition_field_ && composition_field_ == FocusedField() &&
           shared_->composing_epoch.load(std::memory_order_acquire) == epoch_;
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

    DWORD_PTR open_status = 1;
    if (SendMessageTimeoutW(ime_wnd, WM_IME_CONTROL, kImcGetOpenStatus, 0,
                            SMTO_ABORTIFHUNG | SMTO_BLOCK, 25, &open_status) &&
        open_status == 0) {
        return false;
    }
    DWORD_PTR conv_mode = IME_CMODE_NATIVE;
    if (SendMessageTimeoutW(ime_wnd, WM_IME_CONTROL, kImcGetConversionMode, 0,
                            SMTO_ABORTIFHUNG | SMTO_BLOCK, 25, &conv_mode) &&
        (conv_mode & IME_CMODE_NATIVE) == 0) {
        return false;
    }
    return true;
}

void HostRuntime::NotifyFlush() {
    if (notify_hwnd_) {
        PostMessageW(notify_hwnd_, kWmFlushBridge, 0, 0);
    } else if (owner_thread_id_) {
        PostThreadMessageW(owner_thread_id_, kWmFlushBridge, 0, 0);
    }
}

void HostRuntime::EnqueueDiff(const std::string& target_host) {
    std::size_t lcp = 0;
    const std::size_t min_len = std::min(sent_host_.size(), target_host.size());
    while (lcp < min_len && sent_host_[lcp] == target_host[lcp]) ++lcp;

    PendingOp op;
    op.field = FocusedField();
    op.backspaces = sent_host_.size() - lcp;
    op.letters = target_host.substr(lcp);
    sent_host_ = target_host;

    if (op.backspaces == 0 && op.letters.empty()) return;
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        pending_ops_.push_back(std::move(op));
    }
    NotifyFlush();
}

void HostRuntime::EnqueueSingleVk(WORD vk) {
    PendingOp op;
    op.field = FocusedField();
    if (vk >= 'A' && vk <= 'Z') op.letters.push_back(static_cast<char>('a' + vk - 'A'));
    else if (vk == '2' || vk == '3') op.letters.push_back(static_cast<char>(vk));
    else if (vk == VK_OEM_PLUS) op.letters = "=";
    else return;
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        pending_ops_.push_back(std::move(op));
    }
    NotifyFlush();
}

std::string HostRuntime::FullPinyinSpelling() const {
    auto expansion = ExpandForFullPinyin(raw_, AliasEngine(scheme_), scheme_.aux_enabled,
                                         scheme_.aux_base_len, scheme_.initials_prefix,
                                         scheme_.single_letter_initials, scheme_.mixed_pinyin);
    return expansion.letters.empty() ? raw_ : std::move(expansion.letters);
}

// Cancel the transformed composition and let Doubao commit the actual keys.
// Enter keeps Chinese mode, while Shift follows the user's toggle setting.
bool HostRuntime::CommitRaw(WORD key) {
    const HWND field = composition_field_;
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        pending_ops_.clear();
    }
    std::vector<INPUT> inputs;
    AppendVkPair(inputs, VK_ESCAPE);
    for (const char ch : raw_) AppendVkPair(inputs, static_cast<WORD>('A' + ch - 'a'));
    AppendVkPair(inputs, key);
    ResetRaw();
    if (field != FocusedField()) return true;
    return SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT)) != 0;
}

// A Shift tap commits Doubao's current spelling on key-up. When the spelling
// changed, defer Shift until we know whether this is a tap or a shortcut.
bool HostRuntime::HandleDeferredShift(const KBDLLHOOKSTRUCT& key, bool down) {
    const WORD vk = static_cast<WORD>(key.vkCode);
    if (!deferred_shift_) {
        if (!down || (vk != VK_LSHIFT && vk != VK_RSHIFT) || shift_down_ ||
            raw_ == sent_host_ || !IsDoubaoActivelyComposing() || !IsForegroundChineseIme()) {
            return false;
        }
        deferred_shift_ = vk;
        return true;
    }
    if (vk == deferred_shift_ && down) return true;
    if (vk != deferred_shift_ && !down) return false;

    const WORD shift = deferred_shift_;
    deferred_shift_ = 0;
    if (!down) {
        if (IsDoubaoActivelyComposing() && IsForegroundChineseIme()) return CommitRaw(shift);
        ResetRaw();
        return true;
    }
    // Replay both downs together. Physical releases still pass through.
    INPUT inputs[] = {KeyDown(shift), KeyDown(vk)};
    inputs[1].ki.wScan = static_cast<WORD>(key.scanCode);
    if (key.flags & LLKHF_EXTENDED) inputs[1].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
    const HWND field = composition_field_;
    ResetRaw();
    if (field != FocusedField()) return false;
    return SendInput(2, inputs, sizeof(INPUT)) == 2;
}

LRESULT CALLBACK HostRuntime::LowLevelKeyboardProc(int code, WPARAM wparam, LPARAM lparam) {
    auto* self = instance_;
    if (code == HC_ACTION && self && self->shared_ &&
        self->shared_->enabled.load(std::memory_order_relaxed) &&
        self->shared_->hook_status.load(std::memory_order_acquire) == kHookActive) {
        const auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lparam);
        const bool is_our_synthetic = (kb->dwExtraInfo == kDoumaSyntheticTag);
        const bool is_down = (wparam == WM_KEYDOWN || wparam == WM_SYSKEYDOWN);
        const bool is_up = (wparam == WM_KEYUP || wparam == WM_SYSKEYUP);

        if (!is_our_synthetic) {
            if (self->HandleDeferredShift(*kb, is_down)) return 1;
            const DWORD vk = kb->vkCode;
            const bool is_shift_key = (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT);

            // Detect pure Shift-tap (Doubao CN/EN toggle) -> clear any stale composition.
            if (is_shift_key) {
                if (is_down) {
                    if (!self->shift_down_) {
                        self->shift_down_ = true;
                        self->shift_chord_ = false;
                    }
                } else if (is_up) {
                    if (self->shift_down_ && !self->shift_chord_) {
                        self->ResetRaw();
                    }
                    self->shift_down_ = false;
                    self->shift_chord_ = false;
                }
            } else if (is_down) {
                if (self->shift_down_) self->shift_chord_ = true;

                const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                const bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
                const bool win = ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) != 0;
                const bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
                const bool caps_lock = (GetKeyState(VK_CAPITAL) & 1) != 0;

                if (!self->raw_.empty() && !self->IsDoubaoActivelyComposing()) {
                    self->ResetRaw();
                }
                if (ctrl || alt || win || vk == VK_CAPITAL) {
                    self->ResetRaw();
                } else if (vk >= 'A' && vk <= 'Z') {
                    if (shift || caps_lock) {
                        self->ResetRaw();
                    } else if (self->raw_.size() < 32) {
                        const char ch = static_cast<char>('a' + (vk - 'A'));
                        const bool first_key = self->raw_.empty();
                        if (first_key) {
                            // Several Chinese IMEs share the same HKL. Let the first key
                            // through verbatim until Doubao confirms this composition.
                            if (!IsForegroundChineseIme()) {
                                return CallNextHookEx(self->kb_hook_, code, wparam, lparam);
                            }
                            self->composition_field_ = FocusedField();
                            self->bridge_active_ = self->config_.full_pinyin_bridge;
                            self->sent_host_.assign(1, ch);
                        }

                        self->raw_.push_back(ch);
                        self->PublishRaw(false);

                        if (self->bridge_active_ && !first_key) {
                            self->EnqueueDiff(self->FullPinyinSpelling());
                            return 1;
                        } else if (!first_key) {
                            // Track aliases as well, so Shift can restore xo after xq.
                            const bool remap = self->scheme_.alias_remap_input_keys && self->raw_.size() % 2 == 0;
                            const char mapped = remap ? AliasEngine(self->scheme_).MapFullCode(self->raw_).back() : ch;
                            self->sent_host_.push_back(mapped);
                            if (mapped != ch && mapped >= 'a' && mapped <= 'z') {
                                self->EnqueueSingleVk(static_cast<WORD>('A' + mapped - 'a'));
                                return 1;
                            }
                        }
                    } else {
                        // A truncated prefix must never replace a longer composition.
                        self->ResetRaw();
                    }
                } else if (vk == VK_RETURN && !shift && self->raw_ != self->sent_host_ &&
                           self->IsDoubaoActivelyComposing() && IsForegroundChineseIme()) {
                    if (self->CommitRaw(VK_RETURN)) return 1;
                } else if (vk == VK_BACK) {
                    if (!self->raw_.empty()) {
                        self->raw_.pop_back();
                        if (self->bridge_active_) {
                            if (self->raw_.empty()) {
                                self->PublishRaw(true);
                                self->EnqueueDiff("");
                                self->bridge_active_ = false;
                                return 1;
                            }
                            self->PublishRaw(false);
                            const auto target = self->FullPinyinSpelling();
                            self->EnqueueDiff(target);
                            return 1;
                        }
                        self->sent_host_.pop_back();
                        self->PublishRaw(self->raw_.empty());
                    }
                } else if (self->semicolon_apostrophe_ && !shift &&
                           (vk == VK_OEM_1 || vk == VK_OEM_7) &&
                           self->IsDoubaoActivelyComposing()) {
                    const WORD num_vk = (vk == VK_OEM_1) ? '2' : '3';
                    self->ResetRaw();
                    self->EnqueueSingleVk(num_vk);
                    return 1;
                } else if (self->tab_page_down_ && !shift && vk == VK_TAB &&
                           self->IsDoubaoActivelyComposing()) {
                    self->EnqueueSingleVk(VK_OEM_PLUS);
                    return 1;
                } else if (vk == VK_OEM_PLUS || vk == VK_OEM_MINUS ||
                           vk == VK_PRIOR || vk == VK_NEXT ||
                           vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP ||
                           vk == VK_DOWN || vk == VK_HOME || vk == VK_END) {
                    if (!self->IsDoubaoActivelyComposing()) self->ResetRaw();
                } else {
                    self->ResetRaw();
                }
            }
        }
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
