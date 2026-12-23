#pragma once

#include <windows.h>
#include <msctf.h>

namespace douma::windows {

inline constexpr GUID kIidCandidateList = {
    0xea1ea138, 0x19df, 0x11d7, {0xa6, 0xd2, 0x00, 0x06, 0x5b, 0x84, 0x43, 0x5c}};

#ifdef __ITfCandidateListUIElement_INTERFACE_DEFINED__
using CandidateListElement = ITfCandidateListUIElement;
#else
// Some MinGW headers omit ITfCandidateListUIElement. Keep the Windows SDK vtable order.
struct CandidateListElement : public ITfUIElement {
    virtual HRESULT STDMETHODCALLTYPE GetUpdatedFlags(DWORD* flags) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDocumentMgr(ITfDocumentMgr** manager) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCount(UINT* count) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetSelection(UINT* index) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetString(UINT index, BSTR* text) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPageIndex(UINT* index, UINT size, UINT* count) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPageIndex(UINT* index, UINT count) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCurrentPage(UINT* page) = 0;
};
#endif

}  // namespace douma::windows
