#pragma once

#include "core/pipeline.h"

#include <optional>
#include <utility>

namespace douma::core {

// Pending: a native reply is awaited. Unavailable: the host cannot read the
// native list. Ready: words is the native list, possibly confirmed empty.
enum class NativeState : std::uint8_t { Pending, Unavailable, Ready };

// Plain: commits its text for the whole code. Partial: consumes only part of the
// code. Action: an entry such as an emoji panel or a prediction command.
enum class NativeKind : std::uint8_t { Plain, Partial, Action };

// All strings are standard UTF-8. Snapshots belong to one composition.
struct Snapshot {
    std::string code;  // raw normalized code, before alias mapping
    std::vector<std::string> words;  // native only, in original order
    NativeState state = NativeState::Ready;  // words are ignored unless Ready
    std::vector<NativeKind> kinds = {};  // parallel to words, missing entries are Plain
};

struct Query {
    Snapshot current;
    Snapshot aux_base;
    std::size_t page_size = 9;
    bool single_char_mode = false;
};

struct Choice {
    std::string text;
    // Only an index in current.words can be used for native selection.
    std::optional<std::size_t> native_index;
    // The scheme gives this slot to the native first candidate, which is not known
    // yet. text is the placeholder for display. Let the native IME commit instead.
    bool yield_native = false;
};

inline bool operator==(const Choice& a, const Choice& b) {
    return a.text == b.text && a.native_index == b.native_index &&
           a.yield_native == b.yield_native;
}
inline bool operator!=(const Choice& a, const Choice& b) { return !(a == b); }

// Shared by full composition and hosts with a bounded insertion window.
std::vector<Choice> MergeCandidates(const Snapshot& current, InsertionPlan plan,
                                    std::size_t page_size);

// Own the dictionaries by value. Publish a fresh engine when reloading.
class Engine {
public:
    explicit Engine(CodeTable table, AuxTable aux = {}, Scheme scheme = DefaultJdeScheme(),
                    UnifiedIndex index = {})
        : table_(std::move(table)), aux_(std::move(aux)),
          scheme_(std::move(scheme)), index_(std::move(index)) {}

    const Scheme& scheme() const { return scheme_; }
    std::vector<Choice> Compose(const Query& query) const;

private:
    CodeTable table_;
    AuxTable aux_;
    Scheme scheme_;
    UnifiedIndex index_;
};

}  // namespace douma::core
