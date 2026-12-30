#pragma once
#include <cstdio>
#include <string>
#include <msctf.h>
#include <wrl/client.h>
#if __has_include(<ctffunc.h>)
#include <ctffunc.h>
#else
// MinGW omits ctffunc.h. Only the Windows SDK vtable prefixes used here.
struct ITfCandidateString : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetString(BSTR*) = 0;
};
struct ITfCandidateList : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE EnumCandidates(void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCandidate(ULONG, ITfCandidateString**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCandidateNum(ULONG*) = 0;
};
struct ProbeFunction : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetDisplayName(BSTR*) = 0;
};
struct ITfFnSearchCandidateProvider : ProbeFunction {
    virtual HRESULT STDMETHODCALLTYPE GetSearchCandidates(BSTR, BSTR, ITfCandidateList**) = 0;
};
struct ITfFnGetLinguisticAlternates : ProbeFunction {
    virtual HRESULT STDMETHODCALLTYPE GetAlternates(ITfRange*, ITfCandidateList**) = 0;
};
#endif

namespace probe {
using Microsoft::WRL::ComPtr;
constexpr GUID searchId = {0x87a2ad8f,0xf27b,0x4920,{0x85,0x01,0x67,0x60,0x22,0x80,0x17,0x5d}};
constexpr GUID alternateId = {0xea163ce2,0x7a65,0x4506,{0x82,0xa3,0xc5,0x28,0x21,0x5d,0xa6,0x4e}};

// Only put the supplied test spelling into a new private TSF document.
// Release the write lock before asking the text service to read the range.
class FillRange final : public ITfEditSession {
    LONG refs_ = 1;
    ComPtr<ITfContext> context_;
    std::wstring text_;
public:
    ComPtr<ITfRange> range;
    FillRange(ITfContext* context, const std::wstring& text) : context_(context), text_(text) {}
    STDMETHODIMP QueryInterface(REFIID id, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id != __uuidof(IUnknown) && id != __uuidof(ITfEditSession)) return E_NOINTERFACE;
        *out = static_cast<ITfEditSession*>(this);
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&refs_); }
    STDMETHODIMP_(ULONG) Release() override {
        const auto left = InterlockedDecrement(&refs_);
        if (!left) delete this;
        return left;
    }
    STDMETHODIMP DoEditSession(TfEditCookie cookie) override {
        HRESULT hr = context_->GetStart(cookie, &range);
        if (hr != S_OK) return hr;
        return range->SetText(cookie, 0, text_.data(), static_cast<LONG>(text_.size()));
    }
};

inline HRESULT Alternates(ITfThreadMgr* mgr, TfClientId client, ITfFnGetLinguisticAlternates* fn,
                          const std::wstring& text, ITfCandidateList** list) {
    ComPtr<ITfDocumentMgr> doc;
    ComPtr<ITfContext> context;
    TfEditCookie cookie{};
    HRESULT hr = mgr->CreateDocumentMgr(&doc);
    if (hr != S_OK) return hr;
    hr = doc->CreateContext(client, 0, nullptr, &context, &cookie);
    if (hr != S_OK) return hr;
    hr = doc->Push(context.Get());
    if (hr != S_OK) return hr;
    ComPtr<FillRange> edit;
    edit.Attach(new FillRange(context.Get(), text));
    HRESULT result = E_FAIL;
    hr = context->RequestEditSession(client, edit.Get(), TF_ES_SYNC | TF_ES_READWRITE, &result);
    if (hr == S_OK) hr = result;
    if (hr == S_OK && edit.Get()->range) hr = fn->GetAlternates(edit.Get()->range.Get(), list);
    else std::printf("  range setup failed hr=%08lx\n", static_cast<unsigned long>(hr));
    doc->Pop(TF_POPF_ALL);
    return hr;
}
} // namespace probe
