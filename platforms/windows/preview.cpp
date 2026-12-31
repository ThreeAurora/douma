// Application-local editor. Ordinary IME input uses IMM. In the optional
// full-pinyin mode a separate TSF document serves only as a candidate source.
#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <imm.h>
#include "app_icon.h"
#include "input_adapter.h"
#include "preview_tsf.h"
#include "core/profile.h"
#include "core/shuangpin.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>

namespace {
using namespace douma;
HWND editor, status, results, label, bridge_box, initials_box, hint;
WNDPROC original;
std::unique_ptr<windows::InputAdapter> adapter;
std::unique_ptr<windows::PreviewTsf> input_service;
windows::PreviewTsf* tsf = nullptr;
core::Profile profile;
std::string raw;
std::optional<std::vector<std::string>> native;  // empty optional: no readable list
bool composing = false;
bool shift_alone = false;
std::wstring_view shifted_punctuation;
constexpr UINT Refresh = WM_APP + 1;
constexpr UINT RefreshPinyin = WM_APP + 2;
constexpr int BridgeId = 4;
constexpr int InitialsId = 5;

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
            text += tsf ? L"等候豆包首选\r\n" : L"请在系统候选窗选择首选词\r\n";
        else
            text += (item.native_index ? L"原生  " : L"豆码  ") + Wide(item.text) + L"\r\n";
    }
    SetWindowTextW(results, text.c_str());
    std::wstring source = L"等待系统候选";
    if (p.native == core::NativeState::Unavailable) source = L"系统未提供候选列表";
    if (p.native == core::NativeState::Ready)
        source = L"系统返回 " + std::to_wstring(native ? native->size() : 0) + L" 项";
    auto summary = L"编码  " + Wide(adapter->raw_code()) + L"     " + source;
    if (p.total > 9) summary += L"     第 " + std::to_wstring(p.number + 1) + L" 页";
    SetWindowTextW(status, summary.c_str());
}

void ClearComposition() {
    if (tsf) tsf->Cancel();
    composing = false;
    shift_alone = false;
    shifted_punctuation = {};
    if (adapter) adapter->Cancel();
    raw.clear();
    native.reset();
    SetWindowTextW(results, L"");
    SetWindowTextW(status, L"");
}

void Update() {
    auto context = ImmGetContext(editor);
    if (!context) { ClearComposition(); return; }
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

void Configure(bool enable) {
    ClearComposition();
    if (tsf) tsf->Blur();
    tsf = enable ? input_service.get() : nullptr;
    SendMessageW(bridge_box, BM_SETCHECK, tsf ? BST_CHECKED : BST_UNCHECKED, 0);
    profile.scheme.full_pinyin_bridge = bool(tsf);
    EnableWindow(initials_box, tsf && !profile.scheme.initials_prefix.empty());
    SendMessageW(initials_box, BM_SETCHECK,
                 profile.scheme.single_letter_initials ? BST_CHECKED : BST_UNCHECKED, 0);
    auto engine = std::make_shared<core::Engine>(profile.table, profile.aux, profile.scheme);
    adapter = std::make_unique<windows::InputAdapter>(engine);
    adapter->Focus({GetCurrentProcessId(), reinterpret_cast<std::uintptr_t>(editor), 1});
    auto loaded = L"已载入 " + std::to_wstring(profile.table.size()) + L" 条";
    const auto letters = profile.aux.size();
    if (letters) loaded += L"，辅助码 " + std::to_wstring(letters) + L" 字";
    SetWindowTextW(label, loaded.c_str());
    SetWindowTextW(hint, tsf ? L"空格选首项，数字选词，翻页键换页，回车输入原码。"
                             : L"Ctrl + 数字输入列表中的文字。空格与数字键照常在豆包选词。");
    if (tsf) {
        SetWindowTextW(status, L"请在豆包里选择全拼，切到中文后输入小鹤双拼。");
    } else {
        SetWindowTextW(status, enable ? L"全拼查询暂不可用，已回到普通输入。"
                                      : L"切换到豆包输入法，尝试输入 aniw 或 ofyu");
    }
    SetFocus(editor);
    if (tsf && GetFocus() == editor) tsf->Focus();
}

bool LoadTable(const std::filesystem::path& file) {
    const auto dir = file.parent_path();
    auto next = core::LoadProfile(file, dir / L"aux1.tsv", dir / L"scheme.ini");
    if (!next) return false;
    profile = std::move(*next);
    Configure(profile.scheme.full_pinyin_bridge);
    return true;
}

void LoadInitialTable() {
    wchar_t path[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, path, DWORD(std::size(path)));
    std::error_code ec;
    bool invalid = false;
    if (length && length < std::size(path)) {
        auto file = std::filesystem::path(path).parent_path() / L"data" / L"code_table.txt";
        if (std::filesystem::exists(file, ec)) {
            if (LoadTable(file)) return;
            invalid = true;
        }
    }
    std::istringstream example("aniw\t①\naniw\t案\nofyu\t①\nofyu\t②\nofyu\t③\nmsd\t马上到\n");
    profile.table.LoadFromStream(example);
    Configure(false);
    if (invalid) SetWindowTextW(status, L"方案读取失败，正在使用示例码表。");
}

void RefreshQuery() {
    if (!tsf || raw.empty() || GetFocus() != editor) return;
    const auto requested = raw;
    const auto list = tsf->Candidates();
    if (!tsf || requested != raw || GetFocus() != editor) return;
    if (!list || list->empty()) {
        if (native) {
            native.reset();
            adapter->Unavailable(adapter->Composition(raw));
            DrawPage();
        }
        return;
    }
    std::vector<std::string> words;
    for (const auto& word : *list) words.push_back(Utf8(word.data(), int(word.size())));
    if (native && *native == words) return;
    native = std::move(words);
    adapter->Candidates(adapter->Composition(raw), *native);
    DrawPage();
}

void CommitText(const std::wstring& text) {
    ClearComposition();
    if (GetFocus() == editor && !text.empty())
        SendMessageW(editor, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(text.c_str()));
}

void SelectPinyin(std::size_t slot, std::wstring_view suffix = {}) {
    const auto seen = adapter->Page();
    RefreshQuery();
    const auto current = adapter->Page();
    // A fast space can arrive before the first list notification. Once a
    // slot was visible, never silently substitute a different choice for it.
    if (slot >= current.items.size() || current.items[slot].yield_native ||
        (slot < seen.items.size() && !seen.items[slot].yield_native &&
         seen.items[slot].text != current.items[slot].text)) {
        SetWindowTextW(status, (L"编码  " + Wide(raw) + L"     请按当前候选重新选择").c_str());
        return;
    }
    const auto& target = current.items[slot];
    // A filtered word consumes the auxiliary key as well. The native IME can
    // treat that last letter as the start of a new syllable even on a text match.
    if (target.native_index == 0 && !core::IsAuxiliaryQuery(raw, profile.scheme) &&
        !tsf->ConfirmFirst(Wide(target.text))) {
        tsf->Query(adapter->host_code(), editor);
        RefreshQuery();
        SetWindowTextW(status, (L"编码  " + Wide(raw) + L"     首选已变化，请重新选择").c_str());
        return;
    }
    auto choice = adapter->Click(current.revision, slot);
    if (choice) CommitText(Wide(choice->text).append(suffix));
}

bool HandlePinyinKey(UINT key) {
    shift_alone = key == VK_SHIFT;
    if (shift_alone) return false;
    shifted_punctuation = {};
    if (GetKeyState(VK_MENU) < 0 || GetKeyState(VK_CONTROL) < 0 || (GetKeyState(VK_CAPITAL) & 1)) {
        if (!raw.empty()) ClearComposition();
        return false;
    }
    const bool shifted = GetKeyState(VK_SHIFT) < 0;
    if (shifted && !raw.empty()) {
        // Defer confirmation to Shift-up so the IME receives Space, not Shift+Space.
        switch (key) {
            case VK_OEM_COMMA: shifted_punctuation = L"《"; break;
            case VK_OEM_PERIOD: shifted_punctuation = L"》"; break;
            case VK_OEM_2: shifted_punctuation = L"？"; break;
            case '1': shifted_punctuation = L"！"; break;
        }
        return !shifted_punctuation.empty();
    }
    if (shifted) return false;
    if (key >= 'A' && key <= 'Z') {
        raw.push_back(char('a' + key - 'A'));
    } else if (raw.empty()) {
        return false;
    } else if (key == VK_BACK) {
        raw.pop_back();
        if (raw.empty()) { ClearComposition(); return true; }
    } else if (key == VK_ESCAPE) {
        ClearComposition();
        return true;
    } else if (key == VK_RETURN) {
        CommitText(Wide(raw));
        return true;
    } else if (key == VK_OEM_COMMA || key == VK_OEM_PERIOD) {
        SelectPinyin(0, key == VK_OEM_COMMA ? L"，" : L"。");
        return true;
    } else if (key == VK_PRIOR || key == VK_NEXT || key == VK_TAB) {
        const auto revision = adapter->Page().revision;
        if (key == VK_PRIOR) adapter->PageUp(revision);
        else adapter->PageDown(revision);
        DrawPage();
        return true;
    } else if (key == VK_SPACE || (key >= '1' && key <= '9')) {
        SelectPinyin(key == VK_SPACE ? 0u : key - '1');
        return true;
    } else {
        ClearComposition();
        return false;
    }

    // The IME need not send a new notification when o and oo both query o.
    // Request a fresh snapshot for this raw edit even when the spelling is identical.
    const std::string previous = adapter->host_code();
    const auto request = adapter->Composition(raw);
    composing = true;
    native.reset();
    if (!tsf->Query(adapter->host_code(), editor)) {
        if (raw.size() == 1) { ClearComposition(); return false; }
        adapter->Unavailable(request);
    } else if (previous == adapter->host_code()) {
        RefreshQuery();
    }
    DrawPage();
    return true;
}

// The ordinary IMM path can report Ctrl+digit as VK_PROCESSKEY. Its virtual
// key is available only until TranslateMessage processes that message.
bool HandleEditorKey(const MSG& message) {
    if (message.hwnd != editor || GetFocus() != editor) return false;
    if (tsf && message.message == WM_KEYUP && message.wParam == VK_SHIFT) {
        if (!shifted_punctuation.empty()) {
            const auto suffix = shifted_punctuation;
            shifted_punctuation = {};
            SelectPinyin(0, suffix);
        } else if (shift_alone) {
            ClearComposition();
        }
    }
    if (message.message != WM_KEYDOWN) return false;
    const UINT key = message.wParam == VK_PROCESSKEY ? ImmGetVirtualKey(editor) : UINT(message.wParam);
    if (tsf) return HandlePinyinKey(key);
    if (composing && message.wParam == VK_PROCESSKEY && key >= '1' && key <= '9' &&
        GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0) {
        SendMessageW(editor, WM_KEYDOWN, key, message.lParam);
        return true;
    }
    return false;
}

LRESULT CALLBACK EditProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_KILLFOCUS || msg == WM_INPUTLANGCHANGE || msg == WM_LBUTTONDOWN) {
        if (tsf) tsf->Blur();
        if (tsf || msg != WM_LBUTTONDOWN) ClearComposition();
    }
    if (tsf) {
        const auto result = CallWindowProcW(original, w, msg, wp, lp);
        if (msg == WM_SETFOCUS) tsf->Focus();
        return result;
    }
    if (msg == WM_KEYDOWN && composing && wp >= '1' && wp <= '9' &&
        (GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_MENU) & 0x8000)) {
        const auto seen = adapter->Page();
        const auto slot = wp - '1';
        if (slot < seen.items.size() && seen.items[slot].yield_native) {
            SetWindowTextW(status, L"该位让给原生首选，请在系统候选窗选择");
            return 0;
        }
        if (slot < seen.items.size()) {
            // Re-read the system state. Any change to the list drawn on screen
            // retires its revision, so a stale page cannot write anything.
            Update();
            auto choice = adapter->Click(seen.revision, slot);
            if (!choice || choice->yield_native) {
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
                // 1.1.3.7 can keep the cancelled spelling until the active field changes.
                // End this edit in our own window before accepting the next composition.
                const HWND parent = GetParent(w);
                SetFocus(parent);
                if (GetFocus() != parent) return 0;
                SetFocus(w);
                if (GetFocus() != w) return 0;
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
    if (msg == WM_IME_ENDCOMPOSITION) ClearComposition();
    if (msg == WM_IME_COMPOSITION || msg == WM_IME_NOTIFY)
        PostMessageW(GetParent(w), Refresh, 0, 0);
    return CallWindowProcW(original, w, msg, wp, lp);
}

LRESULT CALLBACK Window(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CREATE) {
        // Doubao decides which candidate interface to expose at first editor focus.
        input_service = std::make_unique<windows::PreviewTsf>();
        if (!input_service->Start(w, RefreshPinyin)) input_service.reset();
        auto child = [&](const wchar_t* cls, const wchar_t* text, DWORD style,
                         int x, int y, int width, int height, int id) {
            auto h = CreateWindowW(cls, text, WS_CHILD | WS_VISIBLE | style, x,y,width,height,
                                   w, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
            return h;
        };
        child(L"BUTTON", L"导入码表", 0, 20, 16, 100, 30, 1);
        label = child(L"STATIC", L"", 0, 132, 23, 232, 23, 0);
        bridge_box = child(L"BUTTON", L"双拼转全拼（豆包选全拼）", BS_AUTOCHECKBOX,
                           370, 16, 205, 30, BridgeId);
        editor = child(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 20, 60, 540, 32, 2);
        status = child(L"STATIC", L"", 0, 20, 110, 540, 25, 0);
        results = child(L"EDIT", L"", WS_BORDER | ES_READONLY | ES_MULTILINE | WS_VSCROLL,
                        20, 142, 540, 236, 3);
        initials_box = child(L"BUTTON", L"简句只取首字母（i → c，u → s，v → z）",
                             BS_AUTOCHECKBOX, 20, 388, 540, 28, InitialsId);
        hint = child(L"STATIC", L"", 0, 20, 426, 540, 26, 0);
        LoadInitialTable();
        original = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(editor,GWLP_WNDPROC,
                                                               reinterpret_cast<LONG_PTR>(EditProc)));
        return 0;
    }
    if (msg == Refresh && !tsf && composing && GetFocus() == editor) { Update(); return 0; }
    if (msg == RefreshPinyin) { RefreshQuery(); return 0; }
    if (msg == WM_COMMAND && LOWORD(wp) == BridgeId && HIWORD(wp) == BN_CLICKED) {
        Configure(SendMessageW(bridge_box, BM_GETCHECK, 0, 0) == BST_CHECKED);
        return 0;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == InitialsId && HIWORD(wp) == BN_CLICKED) {
        profile.scheme.single_letter_initials = SendMessageW(initials_box, BM_GETCHECK, 0, 0) == BST_CHECKED;
        Configure(profile.scheme.full_pinyin_bridge);
        return 0;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == 1 && HIWORD(wp) == BN_CLICKED) {
        wchar_t path[4096]{};
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = w;
        ofn.lpstrFile = path;
        ofn.nMaxFile = 4096;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&ofn) && !LoadTable(path))
            MessageBoxW(w, L"请检查码表和同目录的方案文件，原码表已保留。", L"豆码", MB_OK);
        SetFocus(editor);
        return 0;
    }
    if (msg == WM_DESTROY) {
        tsf = nullptr;
        input_service.reset();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w,msg,wp,lp);
}
} // namespace

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int show) {
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    WNDCLASSW cls{};
    cls.hInstance = instance;
    cls.hIcon = DoumaIcon(false);
    cls.lpfnWndProc = Window;
    cls.lpszClassName = L"DoumaPreview";
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    if (!RegisterClassW(&cls)) {
        CoUninitialize();
        return 1;
    }
    auto w = CreateWindowW(cls.lpszClassName, L"豆码 · Windows 全拼简句试用",
                           WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                           CW_USEDEFAULT,CW_USEDEFAULT,600,512,nullptr,nullptr,instance,nullptr);
    if (!w) {
        input_service.reset();
        CoUninitialize();
        return 1;
    }
    ShowWindow(w,show);
    SetFocus(editor);
    MSG msg{};
    while (tsf ? tsf->GetMessageForEditor(msg) : GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (HandleEditorKey(msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    tsf = nullptr;
    input_service.reset();
    CoUninitialize();
    return 0;
}
