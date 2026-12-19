#pragma once

#include "input_adapter.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace douma::windows {

enum class DiagnosticEventKind : std::uint8_t {
    FocusChanged,
    ModeChanged,
    CompositionUpdated,
    NativeApplied,
    NativeRejectedStale,
    NativeUnavailable,
    PageChanged,
    ChoiceSelected,
    SelectionRejected,
    Cancelled,
    EngineReloaded,
    EngineReloadRejected,
};

// Privacy-safe diagnostic record: intentionally omits input text, candidate
// text, and window titles so default logs never capture user content.
struct DiagnosticEvent {
    DiagnosticEventKind kind = DiagnosticEventKind::Cancelled;
    std::uint64_t request_id = 0;
    std::uint64_t revision = 0;
    std::size_t code_len = 0;
    std::size_t native_count = 0;
    std::size_t page_total = 0;
    bool accepted = false;
    bool chinese_mode = true;
};

using DiagnosticSink = std::function<void(const DiagnosticEvent&)>;

struct CompositionUpdate {
    std::uint64_t request_id = 0;
    std::string host_code;
    core::CandidatePage page;
};

// Single-owner, thread-safe coordinator for cross-process Windows hosts.
// Client processes (key/focus hooks) and the IME service process (native
// candidate snapshots) must both talk to one SessionCoordinator instance so
// request IDs, page revisions, and selection indices never diverge.
class SessionCoordinator {
public:
    explicit SessionCoordinator(std::shared_ptr<const core::Engine> engine,
                                std::size_t page_size = 9,
                                bool single_char = false);

    void SetDiagnosticSink(DiagnosticSink sink);

    // Hot-swap the read-only engine. Rejects null engines and keeps the old one.
    bool ReloadEngine(std::shared_ptr<const core::Engine> engine);

    // Chinese/English mode switch. Switching to English cancels any active
    // composition and ignores further compositions until Chinese mode resumes.
    void SetChineseMode(bool enabled);
    bool ChineseMode() const;

    void Focus(InputContext context);
    void Blur();
    void Cancel();

    // Update raw composition from the active client. Returns request_id == 0
    // when unfocused, in English mode, or when raw is empty.
    CompositionUpdate Composition(std::string raw);

    bool ApplyNative(std::uint64_t request_id, std::vector<std::string> words,
                     std::vector<core::NativeKind> kinds = {});
    bool NativeUnavailable(std::uint64_t request_id);

    core::CandidatePage Page() const;

    bool PageDown(std::uint64_t revision);
    bool PageUp(std::uint64_t revision);
    std::optional<core::Choice> Click(std::uint64_t revision, std::size_t slot);
    std::optional<core::Choice> Shortcut(std::uint64_t revision, char key);

private:
    void Emit(DiagnosticEvent event);

    mutable std::mutex mutex_;
    std::shared_ptr<const core::Engine> engine_;
    std::size_t page_size_;
    bool single_char_;
    std::unique_ptr<InputAdapter> adapter_;
    InputContext active_{};
    bool chinese_mode_ = true;
    DiagnosticSink sink_;
};

}  // namespace douma::windows
