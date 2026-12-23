#pragma once

#include <windows.h>
#include <msctf.h>
#include <wrl/client.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace douma::windows {

// The editor displays the user's keys. Only this thread's private TSF document
// contains the spelling sent to the IME. No editing keys go to the visible text.
class PreviewTsf {
public:
    PreviewTsf();
    ~PreviewTsf();
    PreviewTsf(const PreviewTsf&) = delete;
    PreviewTsf& operator=(const PreviewTsf&) = delete;

    bool Start(HWND window, UINT notify);
    bool Focus();
    void Blur();
    bool GetMessageForEditor(MSG& message);
    bool Query(std::string_view spelling, HWND editor);
    bool ConfirmFirst(std::wstring_view expected);
    void Cancel();
    std::optional<std::vector<std::wstring>> Candidates() const;

private:
    template<typename T> using Ptr = Microsoft::WRL::ComPtr<T>;
    class Listener;
    class ContextEdit;
    bool SyncPrecedingText(HWND editor);
    bool Key(UINT vk);
    bool OwnsFocus() const;

    Ptr<ITfThreadMgrEx> thread_;
    Ptr<ITfMessagePump> messages_;
    Ptr<ITfKeystrokeMgr> keys_;
    Ptr<ITfUIElementMgr> elements_;
    Ptr<ITfSource> source_;
    Ptr<Listener> listener_;
    Ptr<ITfDocumentMgr> previous_;
    Ptr<ITfDocumentMgr> document_;
    Ptr<ITfContext> context_;
    std::size_t preceding_length_ = 0;
    TfClientId client_ = 0;
    bool activated_ = false;
    DWORD cookie_ = TF_INVALID_COOKIE;
    std::string spelling_;
};

}  // namespace douma::windows
