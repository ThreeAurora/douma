// Read-only probe: what does the active IME expose to a TSF UI-less client?
// Types fixed test codes into its own temporary edit control and nowhere else:
// every key is sent only while this window is in the foreground.
// Usage: TsfProbe.exe [--show] [--commit] [codes...]  (default: aniw ofyu uiui uiuic)
// --apis queries the active provider and IMM without typing. --compare also
// runs the regular typing probe on the same spellings. Neither selects a word.
// --commit also selects native item 1 through the TSF behavior interface, then
// retypes the code, cancels it and writes a custom test word, checking the field.
#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <imm.h>
#include <msctf.h>
#include "../platforms/windows/tsf_candidates.h"

#include "tsf_query.h"
#include <cstddef>
#include <cwchar>
#include <cstdio>
#include <string>
#include <vector>

namespace {
using douma::windows::CandidateListElement;
using douma::windows::kIidCandidateList;

constexpr GUID kClsidThreadMgr = {0x529a9e6b, 0x6587, 0x4f23, {0xab, 0x9e, 0x9c, 0x7d, 0x68, 0x3e, 0x3c, 0x50}};
constexpr GUID kClsidProfiles = {0x33c53a50, 0xf456, 0x4884, {0xb0, 0x49, 0x85, 0xfd, 0x64, 0x3e, 0xcf, 0xed}};
constexpr GUID kIidThreadMgrEx = {0x3e90ade3, 0x7594, 0x4cb0, {0xbb, 0x58, 0x69, 0x62, 0x8f, 0x5f, 0x45, 0x8c}};
constexpr GUID kIidSource = {0x4ea48a35, 0x60ae, 0x446f, {0x8f, 0xd6, 0xe6, 0xa8, 0xd8, 0x24, 0x59, 0xf7}};
constexpr GUID kIidElementMgr = {0xea1ea135, 0x19df, 0x11d7, {0xa6, 0xd2, 0x00, 0x06, 0x5b, 0x84, 0x43, 0x5c}};
constexpr GUID kIidElementSink = {0xea1ea136, 0x19df, 0x11d7, {0xa6, 0xd2, 0x00, 0x06, 0x5b, 0x84, 0x43, 0x5c}};
constexpr GUID kIidBehavior = {0x85fad185, 0x58ce, 0x497a, {0x94, 0x60, 0x35, 0x53, 0x66, 0xb6, 0x4b, 0x9a}};
constexpr GUID kIidReading = {0xea1ea139, 0x19df, 0x11d7, {0xa6, 0xd2, 0x00, 0x06, 0x5b, 0x84, 0x43, 0x5c}};
constexpr GUID kIidProfileMgr = {0x71c6e74c, 0x0f28, 0x11d8, {0xa8, 0x2a, 0x00, 0x06, 0x5b, 0x84, 0x43, 0x5c}};
constexpr GUID kCatKeyboard = {0x34745c63, 0xb2f0, 0x4784, {0x8b, 0x67, 0x5e, 0x12, 0xc8, 0x70, 0x1a, 0x31}};

struct CandidateListBehavior : public CandidateListElement {
    virtual HRESULT STDMETHODCALLTYPE SetSelection(UINT index) = 0;
    virtual HRESULT STDMETHODCALLTYPE Finalize() = 0;
    virtual HRESULT STDMETHODCALLTYPE Abort() = 0;
};

constexpr DWORD kNoElement = DWORD(-1);  // TF_INVALID_UIELEMENTID
constexpr UINT kInspectElement = WM_APP + 1;
HWND window, editor;
ITfUIElementMgr* elements = nullptr;
bool show_native = false;

std::string Utf8(const wchar_t* text, int count = -1) {
    if (!text) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text, count, nullptr, 0, nullptr, nullptr);
    std::string out(n > 0 ? n : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, text, count, out.data(), n, nullptr, nullptr);
    if (count == -1 && !out.empty()) out.pop_back();
    return out;
}

std::string Guid(const GUID& g) {
    wchar_t buffer[64]{};
    StringFromGUID2(g, buffer, 64);
    return Utf8(buffer);
}

struct Observation {
    int begin = 0, update = 0, end = 0, candidate_lists = 0, readings = 0, shown = 0;
    std::vector<std::string> descriptions;
    std::vector<std::string> words;
    UINT selection = 0, page = 0;
    DWORD list_id = kNoElement;
};
Observation seen;

// Doubao 1.1.3.7 can still be constructing the list while it notifies the sink.
// Resolve the ID on the same STA after TSF has returned to the window loop.
void QueueInspection(DWORD id) {
    if (window && id != kNoElement) PostMessageW(window, kInspectElement, id, 0);
}

void Inspect(DWORD id) {
    ITfUIElement* element = nullptr;
    if (!elements || FAILED(elements->GetUIElement(id, &element)) || !element) return;
    BSTR description = nullptr;
    GUID guid{};
    BOOL shown = FALSE;
    element->GetDescription(&description);
    element->GetGUID(&guid);
    element->IsShown(&shown);
    seen.shown += shown ? 1 : 0;
    seen.descriptions.push_back(Utf8(description) + " " + Guid(guid));
    SysFreeString(description);
    CandidateListElement* list = nullptr;
    if (SUCCEEDED(element->QueryInterface(kIidCandidateList, reinterpret_cast<void**>(&list))) && list) {
        ++seen.candidate_lists;
        seen.list_id = id;
        seen.words.clear();
        seen.selection = seen.page = 0;
        UINT count = 0;
        if (SUCCEEDED(list->GetCount(&count)) && count) {
            list->GetSelection(&seen.selection);
            list->GetCurrentPage(&seen.page);
            for (UINT i = 0; i < count && i < 20; ++i) {
                BSTR word = nullptr;
                if (list->GetString(i, &word) != S_OK || !word) {
                    // A gap would shift later indices and invalidate the digit-2 check.
                    SysFreeString(word);
                    break;
                }
                seen.words.push_back(Utf8(word, static_cast<int>(SysStringLen(word))));
                SysFreeString(word);
            }
        }
        list->Release();
    }
    IUnknown* reading = nullptr;
    if (SUCCEEDED(element->QueryInterface(kIidReading, reinterpret_cast<void**>(&reading))) && reading) {
        ++seen.readings;
        reading->Release();
    }
    element->Release();
}

class Sink final : public ITfUIElementSink {
public:
    STDMETHODIMP QueryInterface(REFIID riid, void** out) override {
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, kIidElementSink)) {
            *out = static_cast<ITfUIElementSink*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&refs_); }
    STDMETHODIMP_(ULONG) Release() override {
        const auto left = InterlockedDecrement(&refs_);
        if (!left) delete this;
        return left;
    }
    STDMETHODIMP BeginUIElement(DWORD id, BOOL* show) override {
        if (show) *show = show_native ? TRUE : FALSE;
        ++seen.begin;
        QueueInspection(id);
        return S_OK;
    }
    STDMETHODIMP UpdateUIElement(DWORD id) override {
        ++seen.update;
        QueueInspection(id);
        return S_OK;
    }
    STDMETHODIMP EndUIElement(DWORD id) override {
        ++seen.end;
        if (seen.list_id == id) {
            seen.list_id = kNoElement;
            seen.words.clear();
        }
        return S_OK;
    }

private:
    LONG refs_ = 1;
};

void Pump(DWORD ms) {
    const auto stop = GetTickCount64() + ms;
    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        const auto now = GetTickCount64();
        if (now >= stop) return;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, DWORD(stop - now), QS_ALLINPUT);
    }
}

// Only ever type into this probe's own foreground window.
bool Key(WORD vk) {
    if (GetForegroundWindow() != window || GetFocus() != editor) return false;
    INPUT input[2]{};
    input[0].type = input[1].type = INPUT_KEYBOARD;
    input[0].ki.wVk = input[1].ki.wVk = vk;
    input[1].ki.dwFlags = KEYEVENTF_KEYUP;
    if (SendInput(2, input, sizeof(INPUT)) != 2) return false;
    Pump(120);
    return true;
}

std::string CompositionString() {
    std::string out = "-";
    if (auto context = ImmGetContext(editor)) {
        const LONG bytes = ImmGetCompositionStringW(context, GCS_COMPSTR, nullptr, 0);
        if (bytes > 0 && bytes < 4096 && bytes % sizeof(wchar_t) == 0) {
            std::wstring text(bytes / sizeof(wchar_t), L'\0');
            if (ImmGetCompositionStringW(context, GCS_COMPSTR, text.data(), bytes) == bytes)
                out = Utf8(text.c_str(), int(text.size()));
        }
        ImmReleaseContext(editor, context);
    }
    return out;
}

DWORD ImmLists() {
    DWORD lists = 0;
    if (auto context = ImmGetContext(editor)) {
        ImmGetCandidateListCountW(context, &lists);
        ImmReleaseContext(editor, context);
    }
    return lists;
}

std::string FieldText() {
    wchar_t buffer[256]{};
    GetWindowTextW(editor, buffer, 255);
    return Utf8(buffer);
}

// Returns the HRESULT of the behavior call, or E_NOINTERFACE without a list.
HRESULT Behave(DWORD id, int index) {
    ITfUIElement* element = nullptr;
    if (id == kNoElement || FAILED(elements->GetUIElement(id, &element)) || !element)
        return E_NOINTERFACE;
    CandidateListBehavior* behavior = nullptr;
    HRESULT hr = element->QueryInterface(kIidBehavior, reinterpret_cast<void**>(&behavior));
    if (SUCCEEDED(hr) && behavior) {
        hr = index < 0 ? behavior->Abort() : behavior->SetSelection(UINT(index));
        if (SUCCEEDED(hr) && index >= 0) hr = behavior->Finalize();
        behavior->Release();
    }
    element->Release();
    return hr;
}

bool Type(const std::string& code) {
    for (char c : code)
        if (!Key(WORD('A' + (c - 'a')))) return false;
    return true;
}

std::string ActiveProfile(ITfInputProcessorProfileMgr* profiles) {
    TF_INPUTPROCESSORPROFILE active{};
    if (!profiles || FAILED(profiles->GetActiveProfile(kCatKeyboard, &active))) return "unknown";
    if (active.dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT) {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "HKL %p", static_cast<void*>(active.hkl));
        return buffer;
    }
    std::string label = "TIP " + Guid(active.clsid) + " " + Guid(active.guidProfile);
    probe::ComPtr<ITfInputProcessorProfiles> names;
    if (SUCCEEDED(profiles->QueryInterface(IID_PPV_ARGS(&names))) && names) {
        BSTR name = nullptr;
        if (names->GetLanguageProfileDescription(active.clsid, active.langid, active.guidProfile,
                                                 &name) == S_OK && name)
            label += " " + Utf8(name);
        SysFreeString(name);
    }
    return label;
}

using probe::ComPtr;

template<class T>
ComPtr<T> Function(ITfFunctionProvider* provider, const GUID& iid, const char* name) {
    ComPtr<T> fn;
    if (!provider) return fn;
    IUnknown* raw = nullptr;
    const HRESULT hr = provider->GetFunction(GUID_NULL, iid, &raw);
    std::printf("%s GetFunction hr=%08lx available=%d\n", name,
                static_cast<unsigned long>(hr), hr == S_OK && raw != nullptr);
    if (hr == S_OK && raw) fn.Attach(static_cast<T*>(raw));
    else if (raw) raw->Release();
    return fn;
}

void PrintList(const char* api, HRESULT hr, ITfCandidateList* list, ULONGLONG start) {
    std::printf("  %s hr=%08lx ms=%llu", api, static_cast<unsigned long>(hr),
                GetTickCount64() - start);
    if (hr != S_OK || !list) {
        std::puts(hr == S_FALSE ? " empty" : hr == S_OK ? " null-list" : " failed");
        return;
    }
    ULONG count = 0;
    hr = list->GetCandidateNum(&count);
    if (hr != S_OK) {
        std::printf(" GetCandidateNum hr=%08lx\n", static_cast<unsigned long>(hr));
        return;
    }
    std::printf(" count=%lu", count);
    for (ULONG i = 0; i < count && i < 10; ++i) {
        ComPtr<ITfCandidateString> item;
        BSTR word = nullptr;
        hr = list->GetCandidate(i, &item);
        if (hr == S_OK && item) hr = item->GetString(&word);
        if (hr == S_OK && word) std::printf(" [%lu]%s", i + 1, Utf8(word).c_str());
        else std::printf(" [%lu]unreadable(%08lx)", i + 1, static_cast<unsigned long>(hr));
        SysFreeString(word);
    }
    std::puts("");
}

void ImmQuery(const std::wstring& code) {
    const auto layout = GetKeyboardLayout(0);
    const auto context = ImmGetContext(editor);
    if (!context) { std::puts("  IMM no context"); return; }
    const auto start = GetTickCount64();
    DWORD size = ImmGetConversionListW(layout, context, code.c_str(), nullptr, 0, GCL_CONVERSION);
    if (!size || size > 1024 * 1024) {
        std::printf("  IMM bytes=%lu empty-or-unavailable\n", size);
        ImmReleaseContext(editor, context);
        return;
    }
    std::vector<DWORD> buffer((size + 3) / 4);
    auto* list = reinterpret_cast<CANDIDATELIST*>(buffer.data());
    const DWORD got = ImmGetConversionListW(layout, context, code.c_str(), list, size, GCL_CONVERSION);
    ImmReleaseContext(editor, context);
    std::printf("  IMM bytes=%lu ms=%llu", got, GetTickCount64() - start);
    constexpr auto header = offsetof(CANDIDATELIST, dwOffset);
    if (got > size || got < header || list->dwSize > got || list->dwSize < header ||
        list->dwCount > (list->dwSize - header) / sizeof(DWORD)) {
        std::puts(" invalid or changed size");
        return;
    }
    std::printf(" count=%lu", list->dwCount);
    for (DWORD i = 0; i < list->dwCount && i < 10; ++i) {
        const DWORD offset = buffer[header / sizeof(DWORD) + i];
        if (offset < header + list->dwCount * sizeof(DWORD) ||
            offset >= list->dwSize || offset % sizeof(wchar_t)) break;
        const auto* word = reinterpret_cast<const wchar_t*>(reinterpret_cast<const BYTE*>(list) + offset);
        const auto* end = std::wmemchr(word, 0, (list->dwSize - offset) / sizeof(wchar_t));
        if (!end) break;
        std::printf(" [%lu]%s", i + 1, Utf8(word, static_cast<int>(end - word)).c_str());
    }
    std::puts("");
}

void QueryApis(ITfThreadMgr* threads, TfClientId client, ITfInputProcessorProfileMgr* profiles,
               const std::vector<std::string>& codes) {
    TF_INPUTPROCESSORPROFILE active{};
    ComPtr<ITfFunctionProvider> provider;
    if (profiles && profiles->GetActiveProfile(kCatKeyboard, &active) == S_OK &&
        active.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR) {
        const auto hr = threads->GetFunctionProvider(active.clsid, &provider);
        std::printf("GetFunctionProvider hr=%08lx\n", static_cast<unsigned long>(hr));
    }
    if (!provider) std::puts("TSF provider unavailable for active profile; testing IMM only");
    auto search = Function<ITfFnSearchCandidateProvider>(provider.Get(), probe::searchId, "Search");
    auto alt = Function<ITfFnGetLinguisticAlternates>(provider.Get(), probe::alternateId, "Alternates");
    std::printf("IMM layout=%p\n", static_cast<void*>(GetKeyboardLayout(0)));
    for (const auto& code : codes) {
        const std::wstring text(code.begin(), code.end());
        std::printf("query %s\n", code.c_str());
        if (search) {
            ComPtr<ITfCandidateList> list;
            BSTR query = SysAllocString(text.c_str()), app = SysAllocString(L"");
            const auto start = GetTickCount64();
            const auto hr = query && app ? search->GetSearchCandidates(query, app, &list) : E_OUTOFMEMORY;
            SysFreeString(query);
            SysFreeString(app);
            PrintList("Search", hr, list.Get(), start);
        }
        if (alt) {
            ComPtr<ITfCandidateList> list;
            const auto start = GetTickCount64();
            const auto hr = probe::Alternates(threads, client, alt.Get(), text, &list);
            PrintList("Alternates", hr, list.Get(), start);
        }
        ImmQuery(text);
        std::fflush(stdout);
    }
}

LRESULT CALLBACK Proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == kInspectElement) {
        Inspect(static_cast<DWORD>(wp));
        return 0;
    }
    if (msg == WM_DESTROY) PostQuitMessage(0);
    return DefWindowProcW(w, msg, wp, lp);
}
}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> codes;
    bool commit = false, apis = false, compare = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--apis") apis = true;
        else if (arg == "--compare") compare = true;
        else if (arg == "--show") show_native = true;
        else if (arg == "--commit") commit = true;
        else if (arg.find_first_not_of("abcdefghijklmnopqrstuvwxyz") == std::string::npos && !arg.empty())
            codes.push_back(arg);
        else { std::fprintf(stderr, "Invalid option or spelling: %s\n", arg.c_str()); return 1; }
    }
    if ((apis && compare) || ((apis || compare) && commit)) {
        std::puts("Choose one of --apis, --compare or --commit");
        return 1;
    }
    if ((apis || compare) && codes.empty())
        codes = {"nihao", "baozi", "wjtclygbz", "wojtclygbaozi", "wojintianchileyigebaozi"};
    if (codes.empty()) codes = {"aniw", "ofyu", "uiui", "uiuic"};
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 2;

    ITfThreadMgrEx* threads = nullptr;
    TfClientId client = 0;
    DWORD cookie = TF_INVALID_COOKIE;
    ITfSource* source = nullptr;
    auto* sink = new Sink;
    if (FAILED(CoCreateInstance(kClsidThreadMgr, nullptr, CLSCTX_INPROC_SERVER, kIidThreadMgrEx,
                                reinterpret_cast<void**>(&threads))) ||
        FAILED(threads->ActivateEx(&client, (show_native || apis) ? 0 : TF_TMAE_UIELEMENTENABLEDONLY)) ||
        (!apis && (FAILED(threads->QueryInterface(kIidElementMgr, reinterpret_cast<void**>(&elements))) ||
                   FAILED(threads->QueryInterface(kIidSource, reinterpret_cast<void**>(&source))) ||
                   FAILED(source->AdviseSink(kIidElementSink, sink, &cookie))))) {
        std::puts("tsf: thread manager or UI element sink unavailable");
        return 3;
    }
    ITfInputProcessorProfileMgr* profiles = nullptr;
    CoCreateInstance(kClsidProfiles, nullptr, CLSCTX_INPROC_SERVER, kIidProfileMgr,
                     reinterpret_cast<void**>(&profiles));

    WNDCLASSW cls{};
    cls.lpfnWndProc = Proc;
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpszClassName = L"DoumaTsfProbe";
    cls.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    RegisterClassW(&cls);
    window = CreateWindowW(cls.lpszClassName, L"豆码 TSF 探针 · 临时窗口", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                           200, 200, 520, 140, nullptr, nullptr, cls.hInstance, nullptr);
    editor = CreateWindowW(L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                           16, 24, 470, 32, window, nullptr, cls.hInstance, nullptr);
    ShowWindow(window, SW_SHOWNORMAL);
    // A process started from a console cannot take the foreground by itself. Share
    // input state with the current foreground thread only long enough to switch.
    const HWND previous = GetForegroundWindow();
    const DWORD owner = previous ? GetWindowThreadProcessId(previous, nullptr) : 0;
    const bool attached = owner && owner != GetCurrentThreadId() &&
                          AttachThreadInput(GetCurrentThreadId(), owner, TRUE);
    SetForegroundWindow(window);
    BringWindowToTop(window);
    SetFocus(editor);
    if (attached) AttachThreadInput(GetCurrentThreadId(), owner, FALSE);
    Pump((apis || compare) ? 3000 : 600);

    std::printf("mode %s\nprofile %s\n", apis ? "apis" : (show_native ? "show" : "uiless"), ActiveProfile(profiles).c_str());
    const bool foreground = GetForegroundWindow() == window && GetFocus() == editor;
    std::printf("foreground %d\n", foreground ? 1 : 0);
    int status = foreground ? 0 : 4;
    if (apis || compare) std::printf("probe %s\n", apis ? "apis" : "compare");
    if (!status && (apis || compare)) QueryApis(threads, client, profiles, codes);
    if (apis) codes.clear();  // Never enter the keyboard simulation loop.
    for (const auto& code : codes) {
        if (status) break;
        seen = {};
        bool typed = Type(code);
        Pump(900);
        const auto composition = CompositionString();
        const auto lists = ImmLists();
        const auto snapshot = seen;
        const bool escaped = Key(VK_ESCAPE);
        Pump(300);
        const auto after = CompositionString();
        SetWindowTextW(editor, L"");
        if (!typed || !escaped) status = 5;
        std::printf("code %s typed %d comp %s imm_lists %lu ui begin/update/end %d/%d/%d shown %d "
                    "candidate_list %d reading %d sel %u page %u after_escape %s\n",
                    code.c_str(), typed ? 1 : 0, composition.c_str(), lists, snapshot.begin,
                    snapshot.update, snapshot.end, snapshot.shown, snapshot.candidate_lists,
                    snapshot.readings, snapshot.selection, snapshot.page, after.c_str());
        for (const auto& d : snapshot.descriptions) std::printf("  element %s\n", d.c_str());
        std::printf("  words");
        for (const auto& w : snapshot.words) std::printf(" | %s", w.c_str());
        std::printf("\n");
        if (!commit || status || snapshot.words.size() < 2) continue;

        auto clear = [&] {
            if (CompositionString() != "-") {
                Key(VK_ESCAPE);
                Pump(300);
            }
            SetWindowTextW(editor, L"");
        };
        // Native, standard interface: select item 1 through the behavior interface.
        seen = {};
        typed = Type(code);
        Pump(900);
        const auto behavior_hr = Behave(seen.list_id, 1);
        Pump(400);
        const auto behavior_text = FieldText();
        clear();
        // Native, by key: item 1 is the digit 2 on the first page.
        typed = typed && Type(code);
        Pump(900);
        typed = typed && Key('2');
        Pump(500);
        const auto key_text = FieldText();
        const auto key_left = CompositionString();
        clear();
        // Custom: cancel through IMM, then write a test word into this field only.
        typed = typed && Type(code);
        Pump(900);
        bool cancelled = false;
        if (auto context = ImmGetContext(editor)) {
            cancelled = ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0) != FALSE;
            ImmReleaseContext(editor, context);
        }
        Pump(300);
        const auto custom_left = CompositionString();
        if (custom_left == "-") {
            SendMessageW(editor, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L"豆码临测"));
            Pump(200);
        }
        const auto custom_text = FieldText();
        clear();
        if (!typed) status = 5;
        std::printf("  behavior hr %08lx field %s\n", static_cast<unsigned long>(behavior_hr),
                    behavior_text.c_str());
        std::printf("  key_2 field %s expected %s comp_left %s\n", key_text.c_str(),
                    snapshot.words[1].c_str(), key_left.c_str());
        std::printf("  imm_cancel %d comp_left %s field %s\n", cancelled ? 1 : 0,
                    custom_left.c_str(), custom_text.c_str());
    }
    std::printf("profile_after %s\nstatus %d\n", ActiveProfile(profiles).c_str(), status);
    std::fflush(stdout);

    if (source) {
        source->UnadviseSink(cookie);
        source->Release();
    }
    if (elements) elements->Release();
    elements = nullptr;
    threads->Deactivate();
    threads->Release();
    if (profiles) profiles->Release();
    sink->Release();
    if (previous && IsWindow(previous) && GetForegroundWindow() == window) SetForegroundWindow(previous);
    DestroyWindow(window);
    CoUninitialize();
    return status;
}
