#define NOMINMAX
#include "preview_tsf.h"
#include "tsf_candidates.h"

#include <algorithm>

namespace douma::windows {
namespace {
constexpr GUID kThreadMgr = {0x529a9e6b, 0x6587, 0x4f23, {0xab, 0x9e, 0x9c, 0x7d, 0x68, 0x3e, 0x3c, 0x50}};
}  // namespace

class PreviewTsf::Listener final : public ITfUIElementSink {
public:
    Listener(HWND window, UINT notify) : window_(window), notify_(notify) {}

    STDMETHODIMP QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(ITfUIElementSink)) return E_NOINTERFACE;
        *out = static_cast<ITfUIElementSink*>(this);
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&refs_); }
    STDMETHODIMP_(ULONG) Release() override {
        const auto remaining = InterlockedDecrement(&refs_);
        if (!remaining) delete this;
        return remaining;
    }
    STDMETHODIMP BeginUIElement(DWORD id, BOOL* show) override {
        if (show) *show = !active;
        return UpdateUIElement(id);
    }
    STDMETHODIMP UpdateUIElement(DWORD id) override {
        if (active) {
            list = id;
            // Wait until the IME returns from the callback before reading its list.
            PostMessageW(window_, notify_, 0, 0);
        }
        return S_OK;
    }
    STDMETHODIMP EndUIElement(DWORD id) override {
        if (list == id) {
            list = TF_INVALID_COOKIE;
            if (active) PostMessageW(window_, notify_, 0, 0);
        }
        return S_OK;
    }

    DWORD list = TF_INVALID_COOKIE;
    bool active = false;

private:
    LONG refs_ = 1;
    HWND window_;
    UINT notify_;
};

// TSF owns the lock even for our private document. A synchronous session keeps
// the selected text and the query on the same UI thread and edit boundary.
class PreviewTsf::ContextEdit final : public ITfEditSession {
public:
    explicit ContextEdit(ITfContext* context) : context_(context) {}

    STDMETHODIMP QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(ITfEditSession)) return E_NOINTERFACE;
        *out = static_cast<ITfEditSession*>(this);
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&refs_); }
    STDMETHODIMP_(ULONG) Release() override {
        const auto remaining = InterlockedDecrement(&refs_);
        if (!remaining) delete this;
        return remaining;
    }

    bool Run(TfClientId client, bool write) {
        write_ = write;
        HRESULT result = E_FAIL;
        const DWORD access = write ? TF_ES_READWRITE : TF_ES_READ;
        return context_->RequestEditSession(client, this, TF_ES_SYNC | access, &result) == S_OK &&
               result == S_OK;
    }

    STDMETHODIMP DoEditSession(TfEditCookie edit) override {
        Ptr<ITfRange> range, end;
        if (FAILED(context_->GetStart(edit, &range)) || FAILED(context_->GetEnd(edit, &end)) ||
            FAILED(range->ShiftEndToRange(edit, end.Get(), TF_ANCHOR_END))) return E_FAIL;
        if (write_) {
            if (FAILED(range->SetText(edit, 0, text.c_str(), static_cast<LONG>(text.size()))) ||
                FAILED(range->Collapse(edit, TF_ANCHOR_END))) return E_FAIL;
            TF_SELECTION caret{range.Get(), {TF_AE_END, FALSE}};
            return context_->SetSelection(edit, 1, &caret);
        }
        ULONG copied = 0;
        const auto hr = range->GetText(edit, 0, text.data(), static_cast<ULONG>(text.size()), &copied);
        if (FAILED(hr)) return hr;
        text.resize(copied);
        return S_OK;
    }

    std::wstring text;

private:
    LONG refs_ = 1;
    Ptr<ITfContext> context_;
    bool write_ = false;
};

PreviewTsf::PreviewTsf() = default;

bool PreviewTsf::Start(HWND window, UINT notify) {
    if (FAILED(CoCreateInstance(kThreadMgr, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(thread_.GetAddressOf()))) ||
        FAILED(thread_->ActivateEx(&client_, TF_TMAE_UIELEMENTENABLEDONLY))) return false;
    activated_ = true;
    if (FAILED(thread_.As(&messages_)) || FAILED(thread_.As(&keys_)) ||
        FAILED(thread_.As(&elements_)) || FAILED(thread_.As(&source_))) return false;
    listener_.Attach(new Listener(window, notify));
    return SUCCEEDED(source_->AdviseSink(__uuidof(ITfUIElementSink), listener_.Get(), &cookie_));
}

PreviewTsf::~PreviewTsf() {
    Blur();
    if (cookie_ != TF_INVALID_COOKIE) source_->UnadviseSink(cookie_);
    if (activated_) thread_->Deactivate();
}

bool PreviewTsf::OwnsFocus() const {
    Ptr<ITfDocumentMgr> focused;
    return document_ && SUCCEEDED(thread_->GetFocus(&focused)) && focused.Get() == document_.Get();
}

bool PreviewTsf::Focus() {
    if (OwnsFocus()) return true;
    Blur();
    Ptr<ITfDocumentMgr> doc;
    Ptr<ITfContext> context;
    TfEditCookie edit = 0;
    if (FAILED(thread_->CreateDocumentMgr(&doc)) ||
        FAILED(doc->CreateContext(client_, 0, nullptr, &context, &edit)) ||
        FAILED(doc->Push(context.Get()))) return false;
    thread_->GetFocus(&previous_);
    if (FAILED(thread_->SetFocus(doc.Get()))) {
        doc->Pop(TF_POPF_ALL);
        previous_.Reset();
        return false;
    }
    document_ = std::move(doc);
    context_ = std::move(context);
    listener_.Get()->active = true;
    return true;
}

void PreviewTsf::Blur() {
    if (!document_) return;
    Cancel();
    listener_.Get()->active = false;
    if (OwnsFocus()) thread_->SetFocus(previous_.Get());
    document_->Pop(TF_POPF_ALL);
    context_.Reset();
    preceding_length_ = 0;
    document_.Reset();
    previous_.Reset();
}

bool PreviewTsf::GetMessageForEditor(MSG& message) {
    BOOL more = FALSE;
    return SUCCEEDED(messages_->GetMessageW(&message, nullptr, 0, 0, &more)) && more > 0;
}

bool PreviewTsf::Key(UINT vk) {
    const LPARAM down = (MapVirtualKeyW(vk, MAPVK_VK_TO_VSC) << 16) | 1;
    const LPARAM up = down | 0xc0000000u;
    BOOL eaten = FALSE;
    if (FAILED(keys_->TestKeyDown(vk, down, &eaten)) || !eaten ||
        FAILED(keys_->KeyDown(vk, down, &eaten)) || !eaten) return false;
    if (SUCCEEDED(keys_->TestKeyUp(vk, up, &eaten)) && eaten) keys_->KeyUp(vk, up, &eaten);
    return true;
}

void PreviewTsf::Cancel() {
    if (!spelling_.empty() && OwnsFocus()) Key(VK_ESCAPE);
    spelling_.clear();
    listener_.Get()->list = TF_INVALID_COOKIE;
}

bool PreviewTsf::SyncPrecedingText(HWND editor) {
    DWORD start = 0;
    SendMessageW(editor, EM_GETSEL, reinterpret_cast<WPARAM>(&start), 0);
    Ptr<ContextEdit> update;
    update.Attach(new ContextEdit(context_.Get()));
    auto& before = update.Get()->text;
    before.resize(static_cast<std::size_t>(start) + 1);
    // Only the text before the selection belongs to the new composition.
    const int copied = GetWindowTextW(editor, before.data(), static_cast<int>(before.size()));
    if (copied < 0 || static_cast<DWORD>(copied) != start) return false;
    before.resize(start);
    if (!update.Get()->Run(client_, true)) return false;
    preceding_length_ = start;
    return true;
}

bool PreviewTsf::ConfirmFirst(std::wstring_view expected) {
    if (spelling_.empty() || !OwnsFocus() || !Key(VK_SPACE)) return false;
    // Give the IME a real selection. Only mirror a complete, matching result
    // into the visible editor; a partial or changed conversion must not leak.
    Ptr<ContextEdit> read;
    read.Attach(new ContextEdit(context_.Get()));
    auto& text = read.Get()->text;
    text.resize(preceding_length_ + expected.size() + 1);
    if (!read.Get()->Run(client_, false) || text.size() != preceding_length_ + expected.size() ||
        !text.ends_with(expected)) {
        Cancel();
        return false;
    }
    spelling_.clear();
    listener_.Get()->list = TF_INVALID_COOKIE;
    return true;
}

bool PreviewTsf::Query(std::string_view spelling, HWND editor) {
    if (GetFocus() != editor || !Focus() || spelling.empty()) return false;
    if (spelling_.empty() && !SyncPrecedingText(editor)) return false;
    if (spelling_ == spelling) return true;
    // Until TSF reports this edit, the previous list still belongs to the old spelling.
    listener_.Get()->list = TF_INVALID_COOKIE;
    const auto common = std::mismatch(spelling_.begin(), spelling_.end(),
                                      spelling.begin(), spelling.end()).first - spelling_.begin();
    while (spelling_.size() > static_cast<std::size_t>(common)) {
        if (!Key(VK_BACK)) { Cancel(); return false; }
        spelling_.pop_back();
    }
    for (char letter : spelling.substr(spelling_.size())) {
        if (letter < 'a' || letter > 'z' || !Key('A' + letter - 'a')) {
            Cancel();
            return false;
        }
        spelling_.push_back(letter);
    }
    return true;
}

std::optional<std::vector<std::wstring>> PreviewTsf::Candidates() const {
    const DWORD id = listener_.Get()->list;
    if (spelling_.empty() || !OwnsFocus() || id == TF_INVALID_COOKIE) return {};
    Ptr<ITfUIElement> element;
    Ptr<CandidateListElement> list;
    Ptr<ITfDocumentMgr> owner;
    UINT count = 0;
    if (FAILED(elements_->GetUIElement(id, &element)) || !element ||
        FAILED(element->QueryInterface(kIidCandidateList, reinterpret_cast<void**>(list.GetAddressOf()))) ||
        !list || FAILED(list->GetDocumentMgr(&owner)) || owner.Get() != document_.Get() ||
        FAILED(list->GetCount(&count))) return {};
    std::vector<std::wstring> words;
    for (UINT i = 0; i < count && i < 64; ++i) {
        BSTR text = nullptr;
        const HRESULT hr = list->GetString(i, &text);
        if (hr == S_OK && text) words.emplace_back(text, SysStringLen(text));
        SysFreeString(text);
        if (words.size() != i + 1) return {};
    }
    if (id != listener_.Get()->list || !OwnsFocus()) return {};
    return words;
}

}  // namespace douma::windows
