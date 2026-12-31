#pragma once

#include "core/aux_table.h"
#include "core/code_table.h"
#include "core/scheme.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace douma::core {

constexpr std::size_t NormalizePageSize(std::size_t size) {
    return size && size <= 64 ? size : 9;
}

struct CandidateItem {
    std::string text;
    std::uint8_t source = 0;  // 0=table, 1=both, 2=native_aux
    std::uint16_t char_len = 0;
    std::uint32_t rank = 0;
};

struct PlanRequest {
    std::string code;
    std::optional<bool> full_pinyin_bridge;  // Defaults to the scheme setting.
    bool single_char_mode = false;
    std::size_t native_count = 0;
    std::string native_first_text;
    std::vector<std::string> cached_native_words;
    // False while the native list is pending or unreadable. An empty known list
    // differs from an unknown one: only the former keeps the placeholder as text.
    bool native_known = true;
};

struct InsertionPlan {
    std::size_t insert_index = 0;  // 0=prepend before native, 1=keep native #1
    std::vector<CandidateItem> items;
    bool aux_mode = false;
    bool placeholder_replaced = false;
    // items[0] is the placeholder, kept only to mark the slot yielded to a native
    // first candidate that is not known yet. It must never be committed as text.
    bool placeholder_deferred = false;
};

InsertionPlan BuildInsertionPlan(const Scheme& scheme, const CodeTable& table,
                                 const AuxTable* aux, const PlanRequest& request);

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
    explicit Engine(CodeTable table, AuxTable aux = {}, Scheme scheme = DefaultJdeScheme())
        : table_(std::move(table)), aux_(std::move(aux)),
          scheme_(std::move(scheme)) {}

    const Scheme& scheme() const { return scheme_; }
    std::vector<Choice> Compose(const Query& query) const;

private:
    CodeTable table_;
    AuxTable aux_;
    Scheme scheme_;
};

}  // namespace douma::core
