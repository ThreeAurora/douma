// Douma.exe — Single-file self-contained Windows system tray host for Doubao IME.
// Embeds douma_service_hook.dll, code_table.txt, aux1.tsv, and UAC manifest.
#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>

#include "auto_start.h"
#include "host_runtime.h"
#include "app_icon.h"
#include "table_selection.h"

void ShowHelpDialog(const std::filesystem::path&, douma::windows::host::HostRuntime&);
void ShowProfileDialog(const std::filesystem::path&, douma::windows::host::HostRuntime&);

#include <atomic>
#include <cstring>
#include <filesystem>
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
constexpr UINT kCmdHelp = 1010;
constexpr UINT kCmdOpenDataDir = 1007;
constexpr UINT kCmdSettings = 1009;
constexpr UINT kCmdExit = 1008;

constexpr wchar_t kRegConfigKey[] = L"Software\\Douma";
constexpr wchar_t kRegRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRegRunValue[] = L"Douma";
constexpr wchar_t kTaskName[] = L"DoumaAutoStart";
constexpr wchar_t kMutexName[] = L"Local\\DoumaSingleInstance_v1";

HostRuntime g_runtime;
std::atomic<bool> g_checking_auto_start{false};
NOTIFYICONDATAW g_nid{};
std::filesystem::path g_runtime_dir;
std::filesystem::path g_data_dir;
std::wstring g_status_text = L"状态：正在连接豆包输入法…";

bool ExtractResourceToFile(UINT res_id, const std::filesystem::path& dest, bool overwrite) {
    std::error_code ec;
    if (!overwrite && std::filesystem::exists(dest, ec)) return true;
    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(res_id), RT_RCDATA);
    if (!res) return false;
    const DWORD size = SizeofResource(nullptr, res);
    HGLOBAL loaded = LoadResource(nullptr, res);
    if (!loaded || !size) return false;
    const void* data = LockResource(loaded);
    if (!data) return false;

    std::filesystem::create_directories(dest.parent_path(), ec);
    if (ec) return false;
    // CREATE_NEW also protects a table copied in after the existence check.
    HANDLE file = CreateFileW(dest.c_str(), GENERIC_WRITE, 0, nullptr,
                              overwrite ? CREATE_ALWAYS : CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return !overwrite && GetLastError() == ERROR_FILE_EXISTS;
    DWORD written = 0;
    const bool ok = WriteFile(file, data, size, &written, nullptr) && written == size;
    CloseHandle(file);
    return ok;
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

void CALLBACK RepairAutoStart(PTP_CALLBACK_INSTANCE, void*) {
    CheckAutoStart(kTaskName, true);
    g_checking_auto_start = false;
}

bool SetAutoStart(bool enable) {
    std::wstring args;
    if (enable) {
        wchar_t exe[MAX_PATH]{};
        const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
        if (!n || n >= MAX_PATH) return false;
        std::wstring tr = L"\\\"" + std::wstring(exe, n) + L"\\\"";
        args = std::wstring(L"/Create /F /SC ONLOGON /RL HIGHEST /TN \"") +
               kTaskName + L"\" /TR \"" + tr + L"\"";
    } else {
        args = std::wstring(L"/Delete /F /TN \"") + kTaskName + L"\"";
    }
    const bool ok = RunSchtasks(args);
    if (ok || !enable) RemoveLegacyRunKey();
    return ok;
}

void UpdateTrayTooltip() {
    std::wstring tip = L"豆码 Douma — ";
    tip += g_runtime.Enabled() ? g_status_text : L"已暂停";
    if (tip.size() >= 128) tip.resize(127);
    std::wcsncpy(g_nid.szTip, tip.c_str(), 127);
    g_nid.szTip[127] = L'\0';
    // Explorer loses its notification icons on restart. The next status poll
    // retries registration if the taskbar is still being rebuilt.
    if (!Shell_NotifyIconW(NIM_MODIFY, &g_nid)) {
        Shell_NotifyIconW(NIM_ADD, &g_nid);
    }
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
    const auto auto_start = g_checking_auto_start ? AutoStartState::Unavailable
                                                  : CheckAutoStart(kTaskName, false);
    UINT flags = MF_STRING;
    if (auto_start == AutoStartState::Current) flags |= MF_CHECKED;
    if (auto_start == AutoStartState::Unavailable) flags |= MF_GRAYED;
    AppendMenuW(menu, flags, kCmdToggleAutoStart,
                auto_start == AutoStartState::Other ? L"开机自启动（其他版本）" : L"开机自启动");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdSettings, L"方案设置…");
    AppendMenuW(menu, MF_STRING, kCmdOpenDataDir, L"打开码表目录");
    AppendMenuW(menu, MF_STRING, kCmdHelp, L"使用帮助…");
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
                case kCmdToggleAutoStart: {
                    const auto state = CheckAutoStart(kTaskName, false);
                    if (state == AutoStartState::Unavailable || !SetAutoStart(state != AutoStartState::Current)) {
                        MessageBoxW(hwnd, L"无法更改开机自启动，请检查 Windows 任务计划程序。",
                                    L"豆码", MB_OK | MB_ICONWARNING);
                    }
                    break;
                }
                case kCmdHelp:
                    ShowHelpDialog(g_data_dir, g_runtime);
                    break;
                case kCmdSettings:
                    ShowProfileDialog(g_data_dir, g_runtime);
                    break;
                case kCmdOpenDataDir:
                    ShellExecuteW(nullptr, L"open", g_data_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    break;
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
    // A locked older DLL may implement a different host protocol.
    if (!ExtractResourceToFile(kResDll, dll_path, true)) {
        MessageBoxW(nullptr, L"无法更新豆码组件，请退出旧版豆码后重试。", L"豆码", MB_OK | MB_ICONERROR);
        CloseHandle(mutex);
        return 1;
    }
    if (!ExtractResourceToFile(kResCodeTable, g_data_dir / kDefaultTable, false) ||
        !ExtractResourceToFile(kResAuxTable, g_data_dir / kDefaultAux, false)) {
        MessageBoxW(nullptr, L"无法创建默认码表，请检查码表目录的写入权限。", L"豆码", MB_ICONERROR);
        CloseHandle(mutex);
        return 1;
    }

    HostConfig cfg;
    cfg.dll_path = dll_path;
    cfg.data_dir = g_data_dir;
    cfg.enabled = ReadRegDword(L"Enabled", 1u) != 0;
    cfg.single_char = ReadRegDword(L"SingleCharMode", 0u) != 0;
    cfg.full_pinyin_bridge = ReadRegDword(L"FullPinyinBridge", 0u) != 0;

    std::size_t entries = 0;
    if (!g_runtime.Initialize(cfg, entries)) {
        MessageBoxW(nullptr, L"无法加载设置。请检查文件，或在方案设置中更换码表和辅助码。",
                    L"豆码", MB_OK | MB_ICONWARNING);
        ShowProfileDialog(g_data_dir, g_runtime);
        if (!g_runtime.Initialize(cfg, entries)) {
            MessageBoxW(nullptr, L"初始化失败，请检查码表和运行权限。", L"豆码", MB_OK | MB_ICONERROR);
            CloseHandle(mutex);
            return 1;
        }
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

    // Run once after input is ready. The watchdog and keyboard callbacks never query tasks.
    if (!arg_autostart) {
        g_checking_auto_start = true;
        if (!TrySubmitThreadpoolCallback(RepairAutoStart, nullptr, nullptr)) {
            g_checking_auto_start = false;
        }
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    CloseHandle(mutex);
    return 0;
}
