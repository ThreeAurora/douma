// Douma.exe — Single-file self-contained Windows system tray host for Doubao IME.
// Embeds douma_service_hook.dll, code_table.txt, aux1.tsv, and UAC manifest.
#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>

#include "host_runtime.h"
#include "app_icon.h"
#include "core/profile_library.h"

void ShowProfileDialog(const std::filesystem::path&, douma::windows::host::HostRuntime&);

#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

using namespace douma::windows::host;

constexpr UINT kResDll = 101;
constexpr UINT kResCodeTable = 102;
constexpr UINT kResAuxTable = 103;

constexpr UINT kWmTray = WM_APP + 10;
constexpr UINT_PTR kWatchdogTimer = 1;

constexpr UINT kCmdStatus = 1001;
constexpr UINT kCmdToggleEnabled = 1002;
constexpr UINT kCmdToggleSingleChar = 1003;
constexpr UINT kCmdToggleFullPinyin = 1004;
constexpr UINT kCmdToggleAutoStart = 1005;
constexpr UINT kCmdReloadTable = 1006;
constexpr UINT kCmdOpenDataDir = 1007;
constexpr UINT kCmdEditCustom = 1009;
constexpr UINT kCmdExit = 1008;

constexpr wchar_t kRegConfigKey[] = L"Software\\Douma";
constexpr wchar_t kRegRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRegRunValue[] = L"Douma";
constexpr wchar_t kTaskName[] = L"DoumaAutoStart";
constexpr wchar_t kMutexName[] = L"Local\\DoumaSingleInstance_v1";

HostRuntime g_runtime;
NOTIFYICONDATAW g_nid{};
std::filesystem::path g_runtime_dir;
std::filesystem::path g_data_dir;
std::wstring g_status_text = L"状态：正在连接豆包输入法…";

bool ExtractResourceToFile(UINT res_id, const std::filesystem::path& dest, bool overwrite) {
    if (!overwrite && std::filesystem::exists(dest)) return true;
    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(res_id), RT_RCDATA);
    if (!res) return false;
    const DWORD size = SizeofResource(nullptr, res);
    HGLOBAL loaded = LoadResource(nullptr, res);
    if (!loaded || !size) return false;
    const void* data = LockResource(loaded);
    if (!data) return false;

    std::error_code ec;
    std::filesystem::create_directories(dest.parent_path(), ec);
    std::ofstream out(dest, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    return out.good();
}

std::filesystem::path GetAppDataRoot() {
    wchar_t buf[MAX_PATH]{};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        return std::filesystem::path(std::wstring(buf, n)) / L"Douma";
    }
    const DWORD m = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::filesystem::path(std::wstring(buf, m)).parent_path() / L"DoumaRuntime";
}

DWORD ReadRegDword(const wchar_t* name, DWORD fallback) {
    DWORD val = fallback;
    DWORD sz = sizeof(val);
    RegGetValueW(HKEY_CURRENT_USER, kRegConfigKey, name, RRF_RT_REG_DWORD, nullptr, &val, &sz);
    return val;
}

void WriteRegDword(const wchar_t* name, DWORD val) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegConfigKey, 0, nullptr, 0, KEY_WRITE, nullptr, &key,
                        nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(val));
        RegCloseKey(key);
    }
}

bool RunSchtasks(const std::wstring& args) {
    wchar_t sysdir[MAX_PATH]{};
    const UINT n = GetSystemDirectoryW(sysdir, MAX_PATH);
    std::wstring exe = (n > 0 && n < MAX_PATH)
                           ? (std::wstring(sysdir, n) + L"\\schtasks.exe")
                           : L"schtasks.exe";
    std::wstring cmd = L"\"" + exe + L"\" " + args;

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &si, &pi)) {
        return false;
    }
    WaitForSingleObject(pi.hProcess, 5000);
    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return exit_code == 0;
}

void RemoveLegacyRunKey() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegRunKey, 0, KEY_SET_VALUE, &key) == ERROR_SUCCESS) {
        RegDeleteValueW(key, kRegRunValue);
        RegCloseKey(key);
    }
}

bool IsAutoStartEnabled() {
    return RunSchtasks(std::wstring(L"/Query /TN \"") + kTaskName + L"\"");
}

void SetAutoStart(bool enable) {
    RemoveLegacyRunKey();
    if (enable) {
        wchar_t exe[MAX_PATH]{};
        const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring tr = L"\\\"" + std::wstring(exe, n) + L"\\\"";
        std::wstring args = std::wstring(L"/Create /F /SC ONLOGON /RL HIGHEST /TN \"") +
                            kTaskName + L"\" /TR \"" + tr + L"\"";
        RunSchtasks(args);
    } else {
        RunSchtasks(std::wstring(L"/Delete /F /TN \"") + kTaskName + L"\"");
    }
}

void UpdateTrayTooltip() {
    std::wstring tip = L"豆码 Douma — ";
    tip += g_runtime.Enabled() ? g_status_text : L"已暂停";
    if (tip.size() >= 128) tip.resize(127);
    std::wcsncpy(g_nid.szTip, tip.c_str(), 127);
    g_nid.szTip[127] = L'\0';
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

void PollAttach() {
    if (!g_runtime.Enabled()) {
        g_status_text = L"状态：已暂停";
        UpdateTrayTooltip();
        return;
    }
    DWORD pid = 0, err = 0;
    const AttachResult res = g_runtime.EnsureAttached(pid, err);
    switch (res) {
        case AttachResult::Attached:
        case AttachResult::AlreadyAttached:
            g_status_text = L"状态：已挂接豆包 " + g_runtime.AttachedVersion();
            break;
        case AttachResult::ImeNotRunning:
            g_status_text = L"状态：等待豆包输入法启动…";
            break;
        case AttachResult::VersionMismatch:
            g_status_text = L"状态：豆包版本不匹配（已安全跳过）";
            break;
        case AttachResult::InjectFailed:
            g_status_text = L"状态：注入失败（请以管理员身份运行）";
            break;
        default:
            g_status_text = L"状态：挂接未激活";
            break;
    }
    UpdateTrayTooltip();
}

void ShowTrayMenu(HWND hwnd) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING | MF_DISABLED | MF_GRAYED, kCmdStatus, g_status_text.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (g_runtime.Enabled() ? MF_CHECKED : 0),
                kCmdToggleEnabled, L"启用豆码挂接");
    AppendMenuW(menu, MF_STRING | (g_runtime.SingleCharMode() ? MF_CHECKED : 0),
                kCmdToggleSingleChar, L"仅挂接单字");
    AppendMenuW(menu, MF_STRING | (g_runtime.FullPinyinBridge() ? MF_CHECKED : 0),
                kCmdToggleFullPinyin, L"全拼简句模式（豆包需切全拼）");
    AppendMenuW(menu, MF_STRING | (IsAutoStartEnabled() ? MF_CHECKED : 0),
                kCmdToggleAutoStart, L"开机自启动");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdEditCustom, L"方案与个人词库…");
    AppendMenuW(menu, MF_STRING, kCmdReloadTable, L"重新加载码表");
    AppendMenuW(menu, MF_STRING, kCmdOpenDataDir, L"打开码表目录");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdExit, L"退出（安全卸载）");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

LRESULT CALLBACK TrayWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case kWmTray:
            if (lparam == WM_RBUTTONUP || lparam == WM_CONTEXTMENU) {
                ShowTrayMenu(hwnd);
            }
            return 0;
        case kWmFlushBridge:
            g_runtime.FlushPendingInputs();
            return 0;
        case WM_TIMER:
            if (wparam == kWatchdogTimer) {
                PollAttach();
            }
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wparam)) {
                case kCmdToggleEnabled: {
                    const bool next = !g_runtime.Enabled();
                    g_runtime.SetEnabled(next);
                    WriteRegDword(L"Enabled", next ? 1u : 0u);
                    PollAttach();
                    break;
                }
                case kCmdToggleSingleChar: {
                    const bool next = !g_runtime.SingleCharMode();
                    g_runtime.SetSingleCharMode(next);
                    WriteRegDword(L"SingleCharMode", next ? 1u : 0u);
                    break;
                }
                case kCmdToggleFullPinyin: {
                    const bool next = !g_runtime.FullPinyinBridge();
                    g_runtime.SetFullPinyinBridge(next);
                    WriteRegDword(L"FullPinyinBridge", next ? 1u : 0u);
                    break;
                }
                case kCmdToggleAutoStart:
                    SetAutoStart(!IsAutoStartEnabled());
                    break;
                case kCmdReloadTable:
                    if (!g_runtime.TriggerReload())
                        MessageBoxW(nullptr, L"加载失败，已保留原方案。请检查码表、方案和自定义词条。",
                                    L"豆码 Douma", MB_OK | MB_ICONWARNING);
                    break;
                case kCmdEditCustom:
                    ShowProfileDialog(g_data_dir, g_runtime);
                    break;
                case kCmdOpenDataDir: {
                    douma::core::ProfileLibrary library(g_data_dir);
                    auto dir = library.Directory(library.Active().value_or(""));
                    ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    break;
                }
                case kCmdExit:
                    DestroyWindow(hwnd);
                    break;
            }
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, kWatchdogTimer);
            Shell_NotifyIconW(NIM_DELETE, &g_nid);
            g_runtime.Shutdown();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmdline, int) {
    const std::wstring args = cmdline ? cmdline : L"";
    const bool arg_autostart = args.find(L"--autostart") != std::wstring::npos;
    const bool arg_uninstall = args.find(L"--uninstall") != std::wstring::npos;

    if (arg_uninstall) {
        SetAutoStart(false);
        HostRuntime::SignalExistingUnload();
        if (HWND prev = FindWindowW(L"DoumaTrayWindow", nullptr)) {
            PostMessageW(prev, WM_CLOSE, 0, 0);
            for (int i = 0; i < 30 && IsWindow(prev); ++i) Sleep(100);
        }
        std::error_code ec;
        std::filesystem::remove_all(GetAppDataRoot() / L"runtime", ec);
        return 0;
    }

    if (arg_autostart) {
        SetAutoStart(true);
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, kMutexName);
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex) CloseHandle(mutex);
        if (!arg_autostart) {
            MessageBoxW(nullptr, L"豆码（Douma）已在右下角系统托盘运行中。", L"豆码 Douma",
                        MB_OK | MB_ICONINFORMATION);
        }
        return 0;
    }

    const auto root = GetAppDataRoot();
    g_runtime_dir = root / L"runtime";
    g_data_dir = root / L"data";

    const auto dll_path = g_runtime_dir / L"douma_service_hook.dll";
    const auto table_path = g_data_dir / L"code_table.txt";
    const auto aux_path = g_data_dir / L"aux1.tsv";
    const auto scheme_path = g_data_dir / L"scheme.ini";

    // A locked older DLL may implement a different host protocol.
    if (!ExtractResourceToFile(kResDll, dll_path, true)) {
        MessageBoxW(nullptr, L"无法更新豆码组件，请退出旧版豆码后重试。", L"豆码", MB_OK | MB_ICONERROR);
        CloseHandle(mutex);
        return 1;
    }
    // Preserve user edits to code_table.txt / aux1.tsv if already present.
    ExtractResourceToFile(kResCodeTable, table_path, false);
    ExtractResourceToFile(kResAuxTable, aux_path, false);

    HostConfig cfg;
    cfg.dll_path = dll_path;
    cfg.table_path = table_path;
    cfg.aux_path = aux_path;
    cfg.scheme_path = scheme_path;
    cfg.enabled = ReadRegDword(L"Enabled", 1u) != 0;
    cfg.single_char = ReadRegDword(L"SingleCharMode", 0u) != 0;
    cfg.full_pinyin_bridge = ReadRegDword(L"FullPinyinBridge", 0u) != 0;

    std::size_t entries = 0;
    douma::core::ProfileLibrary library(g_data_dir);
    if (library.Active() != "" && !douma::core::LoadActiveProfile(table_path, aux_path, scheme_path)) {
        if (MessageBoxW(nullptr, L"当前方案不可用，是否切回默认目录？原方案文件将保留。",
                        L"豆码", MB_YESNO | MB_ICONWARNING) == IDYES &&
            douma::core::LoadProfile(table_path, aux_path, scheme_path)) {
            library.Select("");
        }
    }
    if (!g_runtime.Initialize(cfg, entries)) {
        MessageBoxW(nullptr, L"初始化豆码失败：无法加载码表或创建共享内存。", L"豆码 Douma",
                    MB_OK | MB_ICONERROR);
        CloseHandle(mutex);
        return 1;
    }

    WNDCLASSW wc{};
    wc.lpfnWndProc = TrayWndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"DoumaTrayWindow";
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"豆码 Douma", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                nullptr, inst, nullptr);
    if (!hwnd) {
        g_runtime.Shutdown();
        CloseHandle(mutex);
        return 1;
    }

    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = kWmTray;
    g_nid.hIcon = DoumaIcon(true);
    std::wcsncpy(g_nid.szTip, L"豆码 Douma", 127);
    Shell_NotifyIconW(NIM_ADD, &g_nid);

    g_runtime.StartInputHooks(hwnd);
    PollAttach();
    SetTimer(hwnd, kWatchdogTimer, 1500, nullptr);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    CloseHandle(mutex);
    return 0;
}
