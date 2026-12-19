#include "input_adapter.h"

namespace douma::windows {

InputAdapter::InputAdapter(std::shared_ptr<const core::Engine> engine, std::size_t page_size,
                           bool single_char)
    : session_(engine, page_size, single_char),
      shortcuts_(engine->scheme().enable_semicolon_apostrophe),
      tab_(engine->scheme().tab_page_down) {}

void InputAdapter::Cancel() {
    session_.Reset();
}

void InputAdapter::Focus(InputContext context) {
    if (active_.pid != context.pid || active_.window != context.window ||
        active_.field != context.field) {
        Cancel();
        active_ = context;
    }
}

std::uint64_t InputAdapter::Composition(std::string raw) {
    if (!active_.window || raw.empty()) {
        Cancel();
        return 0;
    }
    const auto& previous = session_.raw();
    if (raw == previous) return session_.RequestNative();
    if (raw.size() == previous.size() + 1 && raw.compare(0, previous.size(), previous) == 0)
        return session_.Append(raw.back());
    if (previous.size() == raw.size() + 1 && previous.compare(0, raw.size(), raw) == 0)
        return session_.Backspace();
    return session_.Begin(std::move(raw));
}

bool InputAdapter::Candidates(std::uint64_t request, std::vector<std::string> words,
                              std::vector<core::NativeKind> kinds) {
    return session_.ApplyNative(request, std::move(words), std::move(kinds));
}

bool InputAdapter::Unavailable(std::uint64_t request) {
    return session_.NativeUnavailable(request);
}

bool InputAdapter::PageDown(std::uint64_t revision) {
    return tab_ && session_.GoTo(revision, session_.Page().number + 1);
}

bool InputAdapter::PageUp(std::uint64_t revision) {
    const auto page = session_.Page().number;
    return page && session_.GoTo(revision, page - 1);
}

std::optional<core::Choice> InputAdapter::Click(std::uint64_t revision, std::size_t slot) {
    return session_.Select(revision, slot);
}

std::optional<core::Choice> InputAdapter::Shortcut(std::uint64_t revision, char key) {
    using core::SelectionKey;
    if (key == ' ') return session_.Select(revision, SelectionKey::Space);
    if (shortcuts_ && key == ';') return session_.Select(revision, SelectionKey::Second);
    if (shortcuts_ && key == '\'') return session_.Select(revision, SelectionKey::Third);
    return std::nullopt;
}

}  // namespace douma::windows
