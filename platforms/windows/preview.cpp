// Application-local preview. The system IME handles native selections.
#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <imm.h>
#include "input_adapter.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>

namespace {
using namespace douma;
HWND editor, status, results, label;
WNDPROC original;
std::unique_ptr<windows::InputAdapter> adapter;
std::string raw;
std::optional<std::vector<std::string>> native;  // empty optional: no readable list
bool composing = false;
constexpr UINT Refresh = WM_APP + 1;

std::string Utf8(const wchar_t* data, int count) {
    const auto n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, data, count, nullptr, 0, nullptr, nullptr);
    std::string out(n, 0);
    if (n) WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, data, count, out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring Wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0);
    std::wstring out(n, 0);
    if (n) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), out.data(), n);
    return out;
}

// No list, or a malformed one, is reported as unreadable rather than empty.
std::optional<std::vector<std::string>> ReadWords(HIMC context) {
    DWORD lists = 0;
    if (!ImmGetCandidateListCountW(context, &lists) || !lists) return std::nullopt;
    const DWORD size = ImmGetCandidateListW(context, 0, nullptr, 0);
    constexpr auto header = offsetof(CANDIDATELIST, dwOffset);
    if (size < sizeof(CANDIDATELIST) || size > (4u << 20)) return std::nullopt;
    std::vector<DWORD> data((size + 3) / 4);
    auto list = reinterpret_cast<CANDIDATELIST*>(data.data());
    if (ImmGetCandidateListW(context, 0, list, size) != size ||
        list->dwCount > (size - header) / sizeof(DWORD)) return std::nullopt;
    std::vector<std::string> words;
    for (DWORD i = 0; i < list->dwCount; ++i) {
        auto off = list->dwOffset[i];
        if (off < header + list->dwCount * sizeof(DWORD) || off >= size || off % 2)
            return std::nullopt;
        auto start = reinterpret_cast<const wchar_t*>(reinterpret_cast<const BYTE*>(data.data()) + off);
        auto end = start + (size - off) / sizeof(wchar_t);
        auto last = std::find(start, end, L'\0');
        if (last == end) return std::nullopt;
        words.push_back(Utf8(start, int(last - start)));
    }
    return words;
}

void DrawPage() {
    auto p = adapter->Page();
    std::wstring text;
    unsigned slot = 0;
    for (auto& item : p.items) {
        text += std::to_wstring(++slot) + L"    ";
        if (item.yield_native)
            text += L"让位  原生首选未知，请在系统候选窗选择\r\n";
        else
            text += (item.native_index ? L"原生  " : L"豆码  ") + Wide(item.text) + L"\r\n";
    }
    SetWindowTextW(results, text.c_str());
    std::wstring source = L"等待系统候选";
    if (p.native == core::NativeState::Unavailable) source = L"系统未提供候选列表";
    if (p.native == core::NativeState::Ready)
        source = L"系统返回 " + std::to_wstring(native ? native->size() : 0) + L" 项";
    auto summary = L"组码  " + Wide(raw) + L"     " + source + L"     合并后 "
                 + std::to_wstring(p.total) + L" 项     第 " + std::to_wstring(p.number + 1) + L" 页";
    SetWindowTextW(status, summary.c_str());
}

void Update() {
    auto context = ImmGetContext(editor);
    if (!context) return;
    auto bytes = ImmGetCompositionStringW(context, GCS_COMPSTR, nullptr, 0);
    std::wstring code;
    if (bytes > 0 && bytes <= 2048 && bytes % 2 == 0) {
        code.resize(bytes / 2);
        if (ImmGetCompositionStringW(context, GCS_COMPSTR, code.data(), bytes) != bytes) code.clear();
    }
    native = ReadWords(context);
    ImmReleaseContext(editor, context);
    raw.clear();
    for (auto c : code) {
        if (c == L' ' || c == L'\'') continue;
        if (c < L'a' || c > L'z') { raw.clear(); break; }
        raw += char(c);
    }
    if (raw.empty()) {
        adapter->Cancel();
        SetWindowTextW(status, L"未收到可用的字母组码，保留系统输入");
        SetWindowTextW(results, L"");
        return;
    }
    const auto request = adapter->Composition(raw);
    if (native) adapter->Candidates(request, *native);
    else adapter->Unavailable(request);
    DrawPage();
}

// An aux1.tsv beside the code table enables five-key filtering.
void Load(std::istream& input, const std::filesystem::path& aux_path = {}) {
    core::CodeTable table;
    const auto report = table.Import(input);
    if (!report.accepted) {
        MessageBoxW(editor, L"未读取到有效 UTF-8 词条，原码表已保留。", L"豆码", MB_OK);
        return;
    }
    core::AuxTable aux;
    std::error_code missing;
    if (!aux_path.empty() && std::filesystem::is_regular_file(aux_path, missing)) aux.Load(aux_path);
    const auto letters = aux.size();
    auto engine = std::make_shared<core::Engine>(std::move(table), std::move(aux));
    adapter = std::make_unique<windows::InputAdapter>(engine);
    adapter->Focus({GetCurrentProcessId(), reinterpret_cast<std::uintptr_t>(editor), 1});
    auto loaded = L"码表已载入  " + std::to_wstring(report.accepted) + L" 条";
    if (letters) loaded += L"，辅助码 " + std::to_wstring(letters) + L" 字";
    SetWindowTextW(label, loaded.c_str());
    SetWindowTextW(status, L"切换到豆包输入法，尝试输入 aniw 或 ofyu");
    SetWindowTextW(results, L"");
    SetFocus(editor);
}

LRESULT CALLBACK EditProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_KEYDOWN && composing && wp >= '1' && wp <= '9' &&
        (GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_MENU) & 0x8000)) {
        const auto seen = adapter->Page();
        const auto slot = wp - '1';
        if (slot < seen.items.size() && seen.items[slot].yield_native) {
            SetWindowTextW(status, L"该位让给原生首选，请在系统候选窗选择");
            return 0;
        }
        if (slot < seen.items.size() && !seen.items[slot].native_index) {
            // Re-read the system state. Any change to the list drawn on screen
            // retires its revision, so a stale page cannot write anything.
            Update();
            auto choice = adapter->Click(seen.revision, slot);
            if (!choice || choice->native_index || choice->yield_native) {
                SetWindowTextW(status, L"候选已变化，未写入，请按当前列表重选");
                return 0;
            }
            const auto text = Wide(choice->text);
            auto ctx = ImmGetContext(w);
            if (!ctx) return 0;
            const bool cancelled = ImmNotifyIME(ctx, NI_COMPOSITIONSTR, CPS_CANCEL, 0) != FALSE;
            const auto remaining = ImmGetCompositionStringW(ctx, GCS_COMPSTR, nullptr, 0);
            ImmReleaseContext(w, ctx);
            if (cancelled && (remaining == 0 || remaining == IMM_ERROR_NODATA) &&
                GetFocus() == w && !text.empty()) {
                SendMessageW(w, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(text.c_str()));
                SetWindowTextW(status, L"已写入本窗口");
            } else {
                SetWindowTextW(status, L"系统未确认组码已取消，未写入");
            }
            return 0;
        }
    }
    if (msg == WM_IME_STARTCOMPOSITION) {
        adapter->Cancel();
        composing = true;
    }
    if (msg == WM_IME_ENDCOMPOSITION || msg == WM_KILLFOCUS) {
        composing = false;
        adapter->Cancel();
        raw.clear();
        native.reset();
    }
    if (msg == WM_IME_COMPOSITION || msg == WM_IME_NOTIFY)
        PostMessageW(GetParent(w), Refresh, 0, 0);
    return CallWindowProcW(original, w, msg, wp, lp);
}

LRESULT CALLBACK Window(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CREATE) {
        auto child = [&](const wchar_t* cls, const wchar_t* text, DWORD style,
                         int x, int y, int width, int height, int id) {
            auto h = CreateWindowW(cls, text, WS_CHILD | WS_VISIBLE | style, x,y,width,height,
                                   w, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
            return h;
        };
        child(L"BUTTON", L"导入 UTF-8 码表", 0, 20, 16, 155, 30, 1);
        label = child(L"STATIC", L"", 0, 195, 23, 400, 23, 0);
        editor = child(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 20, 60, 540, 32, 2);
        status = child(L"STATIC", L"", 0, 20, 110, 540, 25, 0);
        results = child(L"EDIT", L"", WS_BORDER | ES_READONLY | ES_MULTILINE | WS_VSCROLL,
                        20, 142, 540, 236, 3);
        child(L"STATIC", L"Ctrl + 数字选豆码候选，仅写入本窗口。原生候选请在系统输入法中选择。", 0, 20, 396, 540, 26, 0);
        std::istringstream example("aniw\t①\naniw\t案\nofyu\t①\nofyu\t②\nofyu\t③\n");
        Load(example);
        original = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(editor,GWLP_WNDPROC,
                                                               reinterpret_cast<LONG_PTR>(EditProc)));
        return 0;
    }
    if (msg == Refresh && composing && GetFocus() == editor) { Update(); return 0; }
    if (msg == WM_COMMAND && LOWORD(wp) == 1 && HIWORD(wp) == BN_CLICKED) {
        wchar_t path[4096]{};
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = w;
        ofn.lpstrFile = path;
        ofn.nMaxFile = 4096;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&ofn)) {
            const std::filesystem::path file(path);
            std::ifstream input(file, std::ios::binary);
            Load(input, file.parent_path() / L"aux1.tsv");
        }
        return 0;
    }
    if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(w,msg,wp,lp);
}
} // namespace

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int show) {
    WNDCLASSW cls{};
    cls.hInstance = instance;
    cls.lpfnWndProc = Window;
    cls.lpszClassName = L"DoumaPreview";
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    if (!RegisterClassW(&cls)) return 1;
    auto w = CreateWindowW(cls.lpszClassName, L"豆码 · Windows 输入预览",
                           WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                           CW_USEDEFAULT,CW_USEDEFAULT,600,480,nullptr,nullptr,instance,nullptr);
    if (!w) return 1;
    ShowWindow(w,show);
    SetFocus(editor);
    MSG msg{};
    while (GetMessageW(&msg,nullptr,0,0)>0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
