#include "core/session.h"
#include "core/shuangpin.h"

#include <algorithm>
#include <atomic>
#include <stdexcept>

namespace douma::core {
namespace {
std::uint64_t NextId() {
    static std::atomic<std::uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}
}  // namespace

InputSession::InputSession(std::shared_ptr<const Engine> engine, std::size_t page_size,
                           bool single_char)
    : engine_(std::move(engine)) {
    if (!engine_) throw std::invalid_argument("InputSession requires an engine");
    query_.page_size = page_size && page_size <= 64 ? page_size : 9;
    query_.single_char_mode = single_char;
}

void InputSession::Reset() {
    query_.current = {};
    query_.aux_base = {};
    host_.clear();
    choices_.clear();
    pending_ = revision_ = page_ = 0;
}

std::uint64_t InputSession::Begin(std::string code) {
    Reset();
    return Edit(std::move(code));
}

std::uint64_t InputSession::Append(char key) {
    return Edit(raw() + key);
}

std::uint64_t InputSession::Backspace() {
    if (raw().empty()) return 0;
    auto pos = raw().size() - 1;
    while (pos && (static_cast<unsigned char>(raw()[pos]) & 0xc0) == 0x80) --pos;
    return Edit(raw().substr(0, pos));
}

std::uint64_t InputSession::Edit(std::string code) {
    if (code.empty()) {
        Reset();
        return 0;
    }
    const auto& scheme = engine_->scheme();
    const auto base = scheme.aux_base_len;
    Snapshot next{std::move(code), {}, NativeState::Pending, {}};
    if (scheme.aux_enabled && raw().size() == base && next.code.size() > base) {
        query_.aux_base = std::move(query_.current);
    } else if (next.code.size() <= base) {
        // A previous snapshot cannot supply valid native selection indices after an edit.
        query_.aux_base = {};
    }
    query_.current = std::move(next);
    const AliasEngine aliases(scheme);
    if (scheme.full_pinyin_bridge) {
        host_ = ExpandForFullPinyin(raw(), aliases, scheme.aux_enabled, base,
                                    scheme.initials_prefix, scheme.single_letter_initials,
                                    scheme.mixed_pinyin).letters;
        if (host_.empty()) host_ = raw();
    } else {
        host_ = scheme.alias_remap_input_keys ? aliases.MapFullCode(raw()) : raw();
    }
    Render();
    return RequestNative();
}

std::uint64_t InputSession::RequestNative() {
    pending_ = raw().empty() ? 0 : NextId();
    return pending_;
}

bool InputSession::ApplyNative(std::uint64_t request, std::vector<std::string> words,
                               std::vector<NativeKind> kinds) {
    if (!request || request != pending_) return false;
    pending_ = 0;
    if (kinds.size() > words.size()) kinds.resize(words.size());
    query_.current.words = std::move(words);
    query_.current.kinds = std::move(kinds);
    query_.current.state = NativeState::Ready;
    Render();
    return true;
}

bool InputSession::NativeUnavailable(std::uint64_t request) {
    if (!request || request != pending_) return false;
    pending_ = 0;
    query_.current.words.clear();
    query_.current.kinds.clear();
    query_.current.state = NativeState::Unavailable;
    Render();
    return true;
}

void InputSession::Render() {
    auto next = engine_->Compose(query_);
    // An identical list keeps the page the user is looking at and its revision.
    if (revision_ && next == choices_) return;
    choices_ = std::move(next);
    page_ = 0;
    revision_ = NextId();
}

CandidatePage InputSession::Page(std::size_t window) const {
    const auto start = page_ * query_.page_size;
    const auto end = std::min(choices_.size(), start + (window ? std::min<std::size_t>(window, 256) : query_.page_size));
    return {revision_, page_, choices_.size(), {choices_.begin() + start, choices_.begin() + end},
            pending_ ? NativeState::Pending : query_.current.state};
}

bool InputSession::GoTo(std::uint64_t revision, std::size_t page) {
    if (!revision || revision != revision_ || choices_.empty() ||
        page > (choices_.size() - 1) / query_.page_size) return false;
    page_ = page;
    revision_ = NextId();
    return true;
}

std::optional<Choice> InputSession::Select(std::uint64_t revision, std::size_t slot) {
    if (!revision || revision != revision_ || slot >= query_.page_size) return std::nullopt;
    const auto index = page_ * query_.page_size + slot;
    // A pending refresh may have replaced the native list the index refers to.
    if (index >= choices_.size() || (pending_ && choices_[index].native_index)) return std::nullopt;
    auto choice = std::move(choices_[index]);
    Reset();
    return choice;
}

std::optional<Choice> InputSession::Select(std::uint64_t revision, SelectionKey key) {
    return Select(revision, static_cast<std::size_t>(key));
}

}  // namespace douma::core
