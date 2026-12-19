#include "session_coordinator.h"

#include <stdexcept>
#include <utility>

namespace douma::windows {

SessionCoordinator::SessionCoordinator(std::shared_ptr<const core::Engine> engine,
                                       std::size_t page_size, bool single_char)
    : engine_(std::move(engine)),
      page_size_(page_size),
      single_char_(single_char) {
    if (!engine_) throw std::invalid_argument("SessionCoordinator requires an engine");
    adapter_ = std::make_unique<InputAdapter>(engine_, page_size_, single_char_);
}

void SessionCoordinator::SetDiagnosticSink(DiagnosticSink sink) {
    std::lock_guard<std::mutex> lock(mutex_);
    sink_ = std::move(sink);
}

void SessionCoordinator::Emit(DiagnosticEvent event) {
    if (sink_) {
        event.chinese_mode = chinese_mode_;
        sink_(event);
    }
}

bool SessionCoordinator::ReloadEngine(std::shared_ptr<const core::Engine> engine) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!engine) {
        Emit({DiagnosticEventKind::EngineReloadRejected, 0, 0, 0, 0, 0, false, chinese_mode_});
        return false;
    }
    engine_ = std::move(engine);
    adapter_ = std::make_unique<InputAdapter>(engine_, page_size_, single_char_);
    if (active_.window) adapter_->Focus(active_);
    Emit({DiagnosticEventKind::EngineReloaded, 0, 0, 0, 0, 0, true, chinese_mode_});
    return true;
}

void SessionCoordinator::SetChineseMode(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (chinese_mode_ == enabled) return;
    chinese_mode_ = enabled;
    if (!chinese_mode_) adapter_->Cancel();
    Emit({DiagnosticEventKind::ModeChanged, 0, 0, 0, 0, 0, true, chinese_mode_});
}

bool SessionCoordinator::ChineseMode() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return chinese_mode_;
}

void SessionCoordinator::Focus(InputContext context) {
    std::lock_guard<std::mutex> lock(mutex_);
    const bool changed = active_.pid != context.pid || active_.window != context.window ||
                         active_.field != context.field;
    active_ = context;
    adapter_->Focus(context);
    if (changed) {
        Emit({DiagnosticEventKind::FocusChanged, 0, 0, 0, 0, 0, true, chinese_mode_});
    }
}

void SessionCoordinator::Blur() {
    Focus({});
}

void SessionCoordinator::Cancel() {
    std::lock_guard<std::mutex> lock(mutex_);
    adapter_->Cancel();
    Emit({DiagnosticEventKind::Cancelled, 0, 0, 0, 0, 0, true, chinese_mode_});
}

CompositionUpdate SessionCoordinator::Composition(std::string raw) {
    std::lock_guard<std::mutex> lock(mutex_);
    const std::size_t code_len = raw.size();
    if (!chinese_mode_) {
        adapter_->Cancel();
        Emit({DiagnosticEventKind::CompositionUpdated, 0, 0, code_len, 0, 0, false, chinese_mode_});
        return {};
    }
    const auto request_id = adapter_->Composition(std::move(raw));
    auto page = adapter_->Page();
    CompositionUpdate update{request_id, request_id ? adapter_->host_code() : std::string{}, page};
    Emit({DiagnosticEventKind::CompositionUpdated, request_id, page.revision, code_len, 0,
          page.total, request_id != 0, chinese_mode_});
    return update;
}

bool SessionCoordinator::ApplyNative(std::uint64_t request_id, std::vector<std::string> words,
                                     std::vector<core::NativeKind> kinds) {
    std::lock_guard<std::mutex> lock(mutex_);
    const std::size_t count = words.size();
    if (!chinese_mode_) {
        Emit({DiagnosticEventKind::NativeRejectedStale, request_id, 0, 0, count, 0, false,
              chinese_mode_});
        return false;
    }
    const bool ok = adapter_->Candidates(request_id, std::move(words), std::move(kinds));
    const auto page = adapter_->Page();
    Emit({ok ? DiagnosticEventKind::NativeApplied : DiagnosticEventKind::NativeRejectedStale,
          request_id, page.revision, 0, count, page.total, ok, chinese_mode_});
    return ok;
}

bool SessionCoordinator::NativeUnavailable(std::uint64_t request_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!chinese_mode_) return false;
    const bool ok = adapter_->Unavailable(request_id);
    const auto page = adapter_->Page();
    Emit({ok ? DiagnosticEventKind::NativeUnavailable : DiagnosticEventKind::NativeRejectedStale,
          request_id, page.revision, 0, 0, page.total, ok, chinese_mode_});
    return ok;
}

core::CandidatePage SessionCoordinator::Page() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return adapter_->Page();
}

bool SessionCoordinator::PageDown(std::uint64_t revision) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!chinese_mode_) return false;
    const bool ok = adapter_->PageDown(revision);
    const auto page = adapter_->Page();
    Emit({DiagnosticEventKind::PageChanged, 0, page.revision, 0, 0, page.total, ok, chinese_mode_});
    return ok;
}

bool SessionCoordinator::PageUp(std::uint64_t revision) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!chinese_mode_) return false;
    const bool ok = adapter_->PageUp(revision);
    const auto page = adapter_->Page();
    Emit({DiagnosticEventKind::PageChanged, 0, page.revision, 0, 0, page.total, ok, chinese_mode_});
    return ok;
}

std::optional<core::Choice> SessionCoordinator::Click(std::uint64_t revision, std::size_t slot) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!chinese_mode_) return std::nullopt;
    auto choice = adapter_->Click(revision, slot);
    Emit({choice ? DiagnosticEventKind::ChoiceSelected : DiagnosticEventKind::SelectionRejected, 0,
          revision, 0, 0, 0, choice.has_value(), chinese_mode_});
    return choice;
}

std::optional<core::Choice> SessionCoordinator::Shortcut(std::uint64_t revision, char key) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!chinese_mode_) return std::nullopt;
    auto choice = adapter_->Shortcut(revision, key);
    Emit({choice ? DiagnosticEventKind::ChoiceSelected : DiagnosticEventKind::SelectionRejected, 0,
          revision, 0, 0, 0, choice.has_value(), chinese_mode_});
    return choice;
}

}  // namespace douma::windows
