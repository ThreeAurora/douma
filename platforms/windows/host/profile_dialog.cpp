#include "host_runtime.h"
#include "app_icon.h"
#include "table_selection.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>

namespace {
namespace fs = std::filesystem;
using namespace douma::windows::host;

constexpr int kTable = 301;
constexpr int kAux = 302;
constexpr int kRefresh = 303;

constexpr int kOpenFolder = 401;
constexpr int kSettings = 402;
constexpr COLORREF kInk = RGB(30, 41, 59);
constexpr COLORREF kBlue = RGB(27, 91, 197);
constexpr COLORREF kBorder = RGB(205, 214, 226);

// Keep native controls for keyboard navigation, screen readers and the popup list.
// Only the closed face, action buttons and key labels need a custom surface.
LRESULT CALLBACK Surface(HWND control, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(control, Surface, id);
    if (msg == WM_MOUSEMOVE) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, control, 0};
        TrackMouseEvent(&track);
    }
    if (msg == WM_MOUSEMOVE || msg == WM_MOUSELEAVE || msg == WM_SETFOCUS || msg == WM_KILLFOCUS ||
        msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == CB_SETCURSEL || msg == BM_SETSTATE) {
        InvalidateRect(control, nullptr, FALSE);
    }
    if (msg != WM_PAINT && msg != WM_PRINTCLIENT) return DefSubclassProc(control, msg, wp, lp);

    PAINTSTRUCT paint{};
    HDC dc = msg == WM_PAINT ? BeginPaint(control, &paint) : reinterpret_cast<HDC>(wp);
    const int saved = SaveDC(dc);
    RECT rect{};
    GetClientRect(control, &rect);
    const int unit = (rect.bottom + 5) / 10;
    const bool combo = id == kTable || id == kAux;
    const bool key = id >= 420;
    const bool primary = id == kRefresh || id == kSettings;
    const bool focused = GetFocus() == control;
    POINT mouse{};
    GetCursorPos(&mouse);
    ScreenToClient(control, &mouse);
    const bool hover = !key && PtInRect(&rect, mouse);
    const bool pressed = primary && (SendMessageW(control, BM_GETSTATE, 0, 0) & BST_PUSHED);
    COLORREF fill = RGB(255, 255, 255);
    if (key) fill = RGB(242, 246, 251);
    else if (hover) fill = RGB(244, 248, 255);
    if (primary) fill = pressed ? RGB(16, 61, 142) : hover ? RGB(17, 74, 173) : kBlue;
    const auto line = focused || hover ? kBlue : kBorder;
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, fill);
    SetDCPenColor(dc, primary || key ? fill : line);
    Rectangle(dc, 0, 0, rect.right, rect.bottom);
    if (focused && primary) {
        RECT focus = rect;
        InflateRect(&focus, -unit, -unit);
        DrawFocusRect(dc, &focus);
    }
    wchar_t label[512]{};
    GetWindowTextW(control, label, 512);
    SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(control, WM_GETFONT, 0, 0)));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, primary ? RGB(255, 255, 255) : kInk);
    if (combo) {
        const int x = rect.right - 5 * unit;
        const int y = rect.bottom / 2;
        SetDCPenColor(dc, focused ? kBlue : kInk);
        MoveToEx(dc, x - unit, y - unit / 2, nullptr);
        LineTo(dc, x, y + unit / 2);
        LineTo(dc, x + unit + 1, y - unit / 2 - 1);
        rect.left += 3 * unit;
        rect.right = x - 3 * unit;
    }
    DrawTextW(dc, label, -1, &rect, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS |
              (combo ? DT_LEFT : DT_CENTER));
    RestoreDC(dc, saved);
    if (msg == WM_PAINT) EndPaint(control, &paint);
    return 0;
}

void StyleWindow(HWND window, bool help) {
    // DWMWA_WINDOW_CORNER_PREFERENCE, DWMWCP_DONOTROUND on Windows 11.
    const DWORD square = 1;
    DwmSetWindowAttribute(window, 33, &square, sizeof(square));
    SendMessageW(window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(DoumaIcon(false)));
    SendMessageW(window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(DoumaIcon(true)));
    HIGHCONTRASTW contrast{sizeof(contrast)};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
        (contrast.dwFlags & HCF_HIGHCONTRASTON)) return;
    SetPropW(window, L"DoumaColors", reinterpret_cast<HANDLE>(1));
    if (help) {
        for (int id = 420; id <= 427; ++id) SetWindowSubclass(GetDlgItem(window, id), Surface, id, 0);
        for (int id : {kOpenFolder, kSettings}) SetWindowSubclass(GetDlgItem(window, id), Surface, id, 0);
    } else {
        RECT height{0, 0, 0, 10};
        MapDialogRect(window, &height);
        for (int id : {kTable, kAux}) {
            SendDlgItemMessageW(window, id, CB_SETITEMHEIGHT, -1, height.bottom);
            SendDlgItemMessageW(window, id, CB_SETITEMHEIGHT, 0, height.bottom);
            SendDlgItemMessageW(window, id, CB_SETDROPPEDWIDTH, height.bottom * 10, 0);
            SetWindowSubclass(GetDlgItem(window, id), Surface, id, 0);
        }
        SetWindowSubclass(GetDlgItem(window, kRefresh), Surface, kRefresh, 0);
    }
}

void Fill(HWND window, int id, const std::vector<fs::path>& files, const fs::path& selected) {
    HWND box = GetDlgItem(window, id);
    SendMessageW(box, CB_RESETCONTENT, 0, 0);
    SendMessageW(box, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"无"));
    int active = 0;
    for (const auto& file : files) {
        auto label = file.stem().wstring();
        if (file.has_parent_path()) label = file.parent_path().filename().wstring().substr(2) + L"（旧方案）";
        else if (label == L"无") label = file.wstring();
        const auto index = SendMessageW(box, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        if (index < 0) break;
        if (_wcsicmp(file.c_str(), selected.c_str()) == 0) active = static_cast<int>(index);
    }
    SendMessageW(box, CB_SETCURSEL, active, 0);
}

struct Dialog {
    fs::path dir;
    HostRuntime& runtime;
    TableFiles files;
    TableSelection selected;

    void Refresh(HWND window) {
        files = ScanTables(dir);
        selected = TableSelection::Read(dir, files);
        Fill(window, kTable, files.tables, selected.table);
        Fill(window, kAux, files.auxiliary, selected.aux);
    }

    void Select(HWND window, int id) {
        const auto index = SendDlgItemMessageW(window, id, CB_GETCURSEL, 0, 0);
        const auto& options = id == kTable ? files.tables : files.auxiliary;
        if (index < 0 || static_cast<std::size_t>(index) > options.size()) return;
        auto next = selected;
        auto& path = id == kTable ? next.table : next.aux;
        path = index ? options[index - 1] : fs::path{};
        if (runtime.SelectTables(next)) {
            InvalidateRect(GetDlgItem(window, id), nullptr, FALSE);
            selected = std::move(next);
            return;
        }
        Refresh(window);
        MessageBoxW(window, L"无法使用所选文件。请检查文件内容和目录写入权限。", L"豆码", MB_ICONWARNING);
    }
};

INT_PTR CALLBACK OnDialog(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    auto* state = reinterpret_cast<Dialog*>(GetWindowLongPtrW(window, DWLP_USER));
    if (message == WM_INITDIALOG) {
        state = reinterpret_cast<Dialog*>(lp);
        SetWindowLongPtrW(window, DWLP_USER, lp);
        StyleWindow(window, !state);
        if (state) state->Refresh(window);
        return TRUE;
    }
    if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
        EndDialog(window, 0);
        return TRUE;
    }
    if (message == WM_NCDESTROY) RemovePropW(window, L"DoumaColors");
    if ((message == WM_CTLCOLORDLG || message == WM_CTLCOLORSTATIC) && GetPropW(window, L"DoumaColors")) {
        const int id = GetDlgCtrlID(reinterpret_cast<HWND>(lp));
        HDC dc = reinterpret_cast<HDC>(wp);
        SetTextColor(dc, id >= 410 && id <= 412 ? kBlue : kInk);
        SetBkMode(dc, TRANSPARENT);
        return reinterpret_cast<INT_PTR>(GetStockObject(WHITE_BRUSH));
    }
    if (message != WM_COMMAND) return FALSE;
    const int id = LOWORD(wp);
    if (!state) {
        if (id == kOpenFolder || id == kSettings) EndDialog(window, id);
        return TRUE;
    }
    if ((id == kTable || id == kAux) && HIWORD(wp) == CBN_SELCHANGE) {
        state->Select(window, id);
        return TRUE;
    }
    if (id == kRefresh && HIWORD(wp) == BN_CLICKED) {
        state->Refresh(window);
        if (!state->runtime.TriggerReload())
            MessageBoxW(window, L"加载失败，已保留上次加载的内容。请检查码表和辅助码文件。", L"豆码", MB_ICONWARNING);
        return TRUE;
    }
    return FALSE;
}
}  // namespace

void ShowProfileDialog(const fs::path& dir, HostRuntime& runtime) {
    Dialog state{dir, runtime, {}, {}};
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(201), nullptr, OnDialog,
                    reinterpret_cast<LPARAM>(&state));
}

void ShowHelpDialog(const fs::path& dir, HostRuntime& runtime) {
    const auto action = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(202), nullptr, OnDialog, 0);
    if (action == kSettings) ShowProfileDialog(dir, runtime);
    if (action == kOpenFolder) ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
