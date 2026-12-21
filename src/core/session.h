#pragma once

#include "core/engine.h"

#include <memory>

namespace douma::core {

// Capture the request when asking for native words and the revision when drawing.
// Both are opaque, process-local IDs. Page/slot numbers are zero based.
// The revision changes only when the visible list or page changes.
struct CandidatePage {
    std::uint64_t revision = 0;
    std::size_t number = 0;
    std::size_t total = 0;
    std::vector<Choice> items;
    NativeState native = NativeState::Pending;  // Pending while any reply is awaited
};

enum class SelectionKey { Space, Second, Third };

// One serialized event stream per input context. Engines can be shared.
class InputSession {
public:
    explicit InputSession(std::shared_ptr<const Engine> engine, std::size_t page_size = 9,
                          bool single_char = false);
    InputSession(const InputSession&) = delete;
    InputSession& operator=(const InputSession&) = delete;

    // Start a new composition even when the new raw code equals the previous one.
    std::uint64_t Begin(std::string raw);
    std::uint64_t Append(char key);
    std::uint64_t Backspace();
    void Reset();

    const std::string& raw() const { return query_.current.code; }
    const std::string& host() const { return host_; }
    // Answer every request once, with ApplyNative or NativeUnavailable. While a
    // refresh is pending, choices from the previous native list cannot be selected.
    std::uint64_t RequestNative();
    bool ApplyNative(std::uint64_t request, std::vector<std::string> words,
                     std::vector<NativeKind> kinds = {});
    bool NativeUnavailable(std::uint64_t request);

    CandidatePage Page(std::size_t window = 0) const;
    bool GoTo(std::uint64_t revision, std::size_t page);
    std::optional<Choice> Select(std::uint64_t revision, std::size_t slot);
    std::optional<Choice> Select(std::uint64_t revision, SelectionKey key);

private:
    std::uint64_t Edit(std::string raw);
    void Render();

    std::shared_ptr<const Engine> engine_;
    Query query_;
    std::string host_;
    std::vector<Choice> choices_;
    std::uint64_t pending_ = 0;
    std::uint64_t revision_ = 0;
    std::size_t page_ = 0;
};

}  // namespace douma::core
