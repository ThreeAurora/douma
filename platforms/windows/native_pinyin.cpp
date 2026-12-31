// A user-invoked spelling bar. Only this window's own keys form a query.
// The original editor and its current IME own composition, selection and commit.
#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <imm.h>
#include <shellapi.h>

#include "app_icon.h"
#include "core/shuangpin.h"

#include <algorithm>
#include <string>
#include <vector>

namespace {
constexpr int kShortcut = 1;
constexpr UINT kTray = WM_APP + 1;
constexpr UINT_PTR kReturnTimer = 2;
constexpr int kWidth = 372, kHeight = 68;
constexpr wchar_t kTitle[] = L"豆码 · 豆包原生候选";
constexpr wchar_t kHint[] = L"双拼或 o 简句    空格交给豆包    Esc 取消";

struct Destination {
    HWND window{};
    HWND field{};
    DWORD thread{};
    DWORD process{};
    POINT anchor{};
};

Destination destination;
std::string raw;
std::string pending;
ULONGLONG deadline = 0;
UINT confirm_key = 0;
bool first_letters = true;
bool mixed_pinyin = false;
NOTIFYICONDATAW tray{};
HFONT code_font = nullptr;
const douma::core::AliasEngine aliases(douma::core::DefaultJdeScheme());

void Notice(const wchar_t* message) {
    tray.uFlags = NIF_INFO;
    tray.dwInfoFlags = NIIF_INFO;
    lstrcpynW(tray.szInfoTitle, kTitle, ARRAYSIZE(tray.szInfoTitle));
    lstrcpynW(tray.szInfo, message, ARRAYSIZE(tray.szInfo));
    Shell_NotifyIconW(NIM_MODIFY, &tray);
}

bool AddIcon(HWND bar) {
    tray.cbSize = sizeof(tray);
    tray.hWnd = bar;
    tray.uID = 1;
    tray.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    tray.hIcon = DoumaIcon(true);
    tray.uCallbackMessage = kTray;
    lstrcpynW(tray.szTip, L"豆码 · Ctrl + 分号  输入双拼，右键退出", ARRAYSIZE(tray.szTip));
    return Shell_NotifyIconW(NIM_ADD, &tray) != FALSE;
}

bool CurrentField(Destination& target) {
    target.window = GetForegroundWindow();
    if (!target.window) return false;
    target.thread = GetWindowThreadProcessId(target.window, &target.process);
    GUITHREADINFO info{sizeof(info)};
    if (!target.thread || !GetGUIThreadInfo(target.thread, &info) || !info.hwndFocus ||
        info.hwndActive != target.window || (info.flags & (GUI_INMENUMODE | GUI_INMOVESIZE))) return false;
    target.field = info.hwndFocus;
    wchar_t name[32]{};
    GetClassNameW(target.field, name, ARRAYSIZE(name));
    if ((!lstrcmpiW(name, L"Edit") || !_wcsnicmp(name, L"RichEdit", 8)) &&
        (GetWindowLongPtrW(target.field, GWL_STYLE) & (ES_PASSWORD | ES_READONLY))) return false;
    target.anchor = {info.rcCaret.left, info.rcCaret.bottom};
    if (!info.hwndCaret || !ClientToScreen(info.hwndCaret, &target.anchor)) GetCursorPos(&target.anchor);
    return true;
}

void ClearBar(HWND bar) {
    KillTimer(bar, kReturnTimer);
    pending.clear();
    raw.clear();
    destination = {};
    confirm_key = 0;
    ShowWindow(bar, SW_HIDE);
}

void Begin(HWND bar) {
    if (destination.window) return;
    Destination target{};
    if (!CurrentField(target) || target.process == GetCurrentProcessId()) {
        Notice(L"先点一下要输入文字的位置，再按 Ctrl + 分号。");
        return;
    }
    destination = target;
    const auto point = target.anchor;
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), &monitor);
    const auto area = monitor.rcWork;
    const auto x = std::clamp<LONG>(point.x, area.left, std::max<LONG>(area.left, area.right - kWidth));
    const auto y = point.y + kHeight + 6 <= area.bottom ? point.y + 6 : point.y - kHeight - 24;
    SetWindowPos(bar, HWND_TOPMOST, x, std::max<LONG>(y, area.top), kWidth, kHeight, SWP_SHOWWINDOW);
    SetForegroundWindow(bar);
    SetFocus(bar);
    InvalidateRect(bar, nullptr, TRUE);
    if (GetForegroundWindow() != bar || GetFocus() != bar) {
        ClearBar(bar);
        Notice(L"输入位置已切换，请回到原输入框再按 Ctrl + 分号。");
    }
}

// Send virtual letters, never Unicode text or a commit key. A focused IME can
// then build its own real candidate list using the editor's existing context.
bool TypeSpelling(std::string_view spelling) {
    std::vector<INPUT> keys;
    keys.reserve(spelling.size() * 2);
    for (const char c : spelling) {
        if (c < 'a' || c > 'z') return false;
        INPUT event{};
        event.type = INPUT_KEYBOARD;
        event.ki.wVk = WORD('A' + c - 'a');
        event.ki.wScan = WORD(MapVirtualKeyW(event.ki.wVk, MAPVK_VK_TO_VSC));
        keys.push_back(event);
        event.ki.dwFlags = KEYEVENTF_KEYUP;
        keys.push_back(event);
    }
    return !keys.empty() && SendInput(UINT(keys.size()), keys.data(), sizeof(INPUT)) == keys.size();
}

bool ModifiersDown() {
    for (int key : {VK_CONTROL, VK_MENU, VK_SHIFT, VK_LWIN, VK_RWIN})
        if (GetAsyncKeyState(key) & 0x8000) return true;
    return false;
}

void Deliver(HWND bar) {
    if (pending.empty()) return;
    const HWND front = GetForegroundWindow();
    if (GetTickCount64() < deadline && (!front || front == bar ||
        (front == destination.window && ModifiersDown()))) return;
    Destination now{};
    const bool same = CurrentField(now) && now.window == destination.window &&
                      now.field == destination.field && now.thread == destination.thread &&
                      now.process == destination.process;
    const bool ready = same && !ModifiersDown() && !(GetKeyState(VK_CAPITAL) & 1) &&
                       GetForegroundWindow() == now.window;
    const bool sent = ready && TypeSpelling(pending);
    ClearBar(bar);
    if (!ready) Notice(L"请关闭大写锁定，回到原输入位置再试。");
    else if (!sent) Notice(L"原窗口未接收全部拼音，请检查当前组码。");
}

void Finish(HWND bar, bool submit) {
    const HWND target = destination.window;
    if (submit && !raw.empty()) {
        pending = douma::core::ExpandForFullPinyin(raw, aliases, true, 4, "o", first_letters, mixed_pinyin).letters;
        if (pending.empty()) return;
    }
    // Cross-thread activation is asynchronous. Recheck the exact field after
    // Windows has returned focus. Never retry input after a partial send.
    deadline = GetTickCount64() + 400;
    if (!IsWindow(target) || !SetForegroundWindow(target)) {
        ClearBar(bar);
        if (submit) Notice(L"原窗口无法恢复，请回到输入位置再试。");
        return;
    }
    ShowWindow(bar, SW_HIDE);
    if (pending.empty()) { ClearBar(bar); return; }
    if (!SetTimer(bar, kReturnTimer, 15, nullptr)) ClearBar(bar);
}

void TrayMenu(HWND bar) {
    if (destination.window) return;
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_GRAYED, 0, L"在豆包中文全拼下按 Ctrl + 分号");
    AppendMenuW(menu, MF_STRING | (first_letters ? MF_CHECKED : 0), 1, L"简句只取首字母（i / u / v → c / s / z）");
    AppendMenuW(menu, MF_STRING | (mixed_pinyin ? MF_CHECKED : 0), 3, L"双拼简拼混输（实验）");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 2, L"退出豆码");
    POINT p{};
    GetCursorPos(&p);
    SetForegroundWindow(bar);
    const auto cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, bar, nullptr);
    DestroyMenu(menu);
    PostMessageW(bar, WM_NULL, 0, 0);
    if (cmd == 1) first_letters = !first_letters;
    if (cmd == 3) mixed_pinyin = !mixed_pinyin;
    if (cmd == 2) DestroyWindow(bar);
}

LRESULT CALLBACK BarProc(HWND bar, UINT msg, WPARAM wp, LPARAM lp) {
    static const UINT restart = RegisterWindowMessageW(L"TaskbarCreated");
    if (msg == restart && restart) { AddIcon(bar); return 0; }
    switch (msg) {
    case WM_HOTKEY:
        if (wp == kShortcut) Begin(bar);
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && destination.window && pending.empty()) ClearBar(bar);
        break;
    case WM_KEYDOWN:
        if (!destination.window || !pending.empty() || confirm_key) return 0;
        if (wp == VK_ESCAPE) { Finish(bar, false); return 0; }
        if (wp == VK_RETURN || wp == VK_SPACE) { confirm_key = UINT(wp); return 0; }
        if (wp == VK_BACK && !raw.empty()) raw.pop_back();
        if (wp >= 'A' && wp <= 'Z' && raw.size() < 128 && GetKeyState(VK_CONTROL) >= 0)
            raw.push_back(char('a' + wp - 'A'));
        InvalidateRect(bar, nullptr, TRUE);
        return 0;
    case WM_KEYUP:
        if (wp == confirm_key && confirm_key) { confirm_key = 0; Finish(bar, true); }
        return 0;
    case WM_TIMER:
        if (wp == kReturnTimer) Deliver(bar);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        const auto dc = BeginPaint(bar, &ps);
        SetBkMode(dc, TRANSPARENT);
        const auto original = SelectObject(dc, code_font);
        const std::wstring typed(raw.begin(), raw.end());
        RECT line{12, 4, kWidth - 14, 34};
        SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
        DrawTextW(dc, typed.empty() ? L"豆码" : typed.c_str(), -1, &line,
                  DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
        RECT hint{12, 35, kWidth - 12, kHeight - 6};
        SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
        DrawTextW(dc, kHint, -1, &hint, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        SelectObject(dc, original);
        EndPaint(bar, &ps);
        return 0;
    }
    case kTray:
        if (lp == WM_RBUTTONUP || lp == WM_LBUTTONUP) TrayMenu(bar);
        return 0;
    case WM_DESTROY:
        UnregisterHotKey(bar, kShortcut);
        Shell_NotifyIconW(NIM_DELETE, &tray);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(bar, msg, wp, lp);
}
}  // namespace

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int) {
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = BarProc;
    wc.lpszClassName = L"DoumaNativePinyin";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    if (!RegisterClassW(&wc)) return 1;
    HWND bar = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, kTitle,
                               WS_POPUP | WS_BORDER, 0, 0, kWidth, kHeight, nullptr, nullptr, instance, nullptr);
    if (!bar) return 1;
    ImmAssociateContext(bar, nullptr);
    if (!RegisterHotKey(bar, kShortcut, MOD_CONTROL | MOD_NOREPEAT, VK_OEM_1) || !AddIcon(bar)) {
        MessageBoxW(nullptr, L"Ctrl + 分号或托盘图标不可用，请查看豆码是否已运行。", kTitle, MB_OK);
        DestroyWindow(bar);
        return 2;
    }
    code_font = CreateFontW(-22, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH, L"Microsoft YaHei UI");
    Notice(L"在输入框切到豆包全拼中文，按 Ctrl + 分号，输入双拼或 o 简句。空格交给豆包选词。");
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    DeleteObject(code_font);
    return 0;
}
