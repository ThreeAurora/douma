#pragma once

#include "core/session.h"

namespace douma::windows {

// Identifies the field inside a window, including focus changes within one HWND.
struct InputContext {
    std::uint32_t pid;
    std::uintptr_t window;
    std::uint64_t field;
};

// Called by the host's event loop. Native indices refer to the exact list passed
// to Candidates. Host code should apply a returned Choice synchronously.
class InputAdapter {
public:
    explicit InputAdapter(std::shared_ptr<const core::Engine> engine,
                          std::size_t page_size = 9, bool single_char = false);
    void Focus(InputContext context);
    void Cancel();

    // Raw composition before aliasing. Send host_code() to the native engine.
    // Answer each returned request once: Candidates, or Unavailable when the host
    // cannot read the native list. Never report an unreadable list as empty.
    std::uint64_t Composition(std::string raw);
    const std::string& raw_code() const { return session_.raw(); }
    const std::string& host_code() const { return session_.host(); }
    bool Candidates(std::uint64_t request, std::vector<std::string> words,
                    std::vector<core::NativeKind> kinds = {});
    bool Unavailable(std::uint64_t request);
    core::CandidatePage Page() const { return session_.Page(); }

    bool PageDown(std::uint64_t revision);
    bool PageUp(std::uint64_t revision);
    // A Choice with yield_native set has no text to commit: let the native IME
    // commit its own first candidate.
    std::optional<core::Choice> Click(std::uint64_t revision, std::size_t slot);
    // Space, VK_OEM_1 and VK_OEM_7, after layout translation. Pass other keys through.
    std::optional<core::Choice> Shortcut(std::uint64_t revision, char key);

private:
    core::InputSession session_;
    bool shortcuts_;
    bool tab_;
    InputContext active_{};
};
}  // namespace douma::windows
