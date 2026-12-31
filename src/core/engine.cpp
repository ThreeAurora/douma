#include "core/engine.h"

#include "common/utf8.h"
#include "core/shuangpin.h"

#include <algorithm>
#include <array>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace douma::core {

namespace {
bool IsPlain(const Snapshot& snapshot, std::size_t i) {
    return i >= snapshot.kinds.size() || snapshot.kinds[i] == NativeKind::Plain;
}

std::size_t ComputeLimit(const Scheme& scheme, const PlanRequest& request) {
    if (scheme.max_candidates == 0) return 0;
    if (scheme.short_code_max_len > 0 && request.code.size() <= scheme.short_code_max_len) {
        return std::min(scheme.max_candidates, scheme.short_code_limit);
    }
    // Pagination and host-side clipping handle long codes.
    return std::numeric_limits<std::size_t>::max();
}

bool IsPlaceholderExempt(const Scheme& scheme, std::string_view code) {
    return std::find(scheme.placeholder_exempt_codes.begin(),
                     scheme.placeholder_exempt_codes.end(),
                     code) != scheme.placeholder_exempt_codes.end();
}

}  // namespace

InsertionPlan BuildInsertionPlan(const Scheme& scheme, const CodeTable& table,
                                 const AuxTable* aux_table, const PlanRequest& request) {
    InsertionPlan plan;
    if (request.code.empty()) {
        return plan;
    }

    const std::size_t limit = ComputeLimit(scheme, request);
    if (limit == 0) {
        return plan;
    }

    // In an explicit sentence the fifth key is another initial, not an auxiliary key.
    const bool bridge = request.full_pinyin_bridge.value_or(scheme.full_pinyin_bridge);
    const bool initials = bridge &&
                          HasInitialsPrefix(request.code, scheme.initials_prefix);
    const bool aux = IsAuxiliaryQuery(request.code, scheme, bridge);
    const bool single = request.single_char_mode &&
                        request.code.size() == scheme.single_char_code_len;
    // Borrow from the immutable table until each accepted item is copied into the plan.
    std::string_view base = request.code;
    if (aux) base.remove_suffix(1);
    const auto budget = aux || single ? table.size() : limit;
    const auto words = table.MatchViews(base, budget, initials ? nullptr : &scheme,
                                        scheme.alias_exclude_abbreviated);
    std::vector<CandidateItem> matches;
    matches.reserve(aux || single ? std::min<std::size_t>(words.size(), 16) : words.size());
    std::unordered_set<std::string> seen;
    auto add = [&](std::string_view text, std::uint8_t source, std::uint32_t rank) {
        const auto length = common::Utf8CharLength(text);
        if (text.empty() || (aux && length != scheme.aux_word_char_len) ||
            (single && source <= 1 && length > 1)) return;
        // Auxiliary matches can come from both the table and the native list.
        if (aux) {
            constexpr std::size_t small = 16;
            if (matches.size() < small) {
                for (const auto& item : matches) if (item.text == text) return;
            } else {
                if (seen.empty()) {
                    for (const auto& item : matches) seen.insert(item.text);
                }
                if (!seen.emplace(text).second) return;
            }
        }
        matches.push_back({std::string(text), source, static_cast<std::uint16_t>(length), rank});
    };
    if (!aux) {
        for (const auto& word : words) add(word, 0, 0);
    } else {
        const char key = request.code.back();
        if (aux_table && aux_table->loaded()) {
            for (const auto& word : words)
                if (aux_table->WordHasAux(word, key)) add(word, 0, 0);
            std::uint32_t rank = 1000;
            for (const auto& word : request.cached_native_words)
                if (aux_table->WordHasAux(word, key)) add(word, 2, rank++);
        }
        plan.aux_mode = !matches.empty();
    }
    if (matches.empty()) return plan;

    const bool placeholder_first =
        !scheme.placeholder_token.empty() &&
        matches.front().text == scheme.placeholder_token &&
        request.code.size() == scheme.placeholder_code_len &&
        !IsPlaceholderExempt(scheme, request.code);

    const bool single_char_yield =
        request.single_char_mode &&
        scheme.single_char_keep_native_first &&
        request.code.size() == scheme.single_char_code_len;

    // In sentence mode the IME has the surrounding text. A fixed dictionary
    // order must not displace its contextual choice. Keep explicit shortcuts,
    // auxiliary filtering and literal symbol groups usable as before.
    const bool sentence = bridge && !aux &&
                          !IsPlaceholderExempt(scheme, request.code) &&
                          (initials || request.code.size() >= 4);
    if (placeholder_first && !request.native_known) {
        plan.placeholder_deferred = true;
    } else if (request.native_count != 0 && !request.native_first_text.empty() &&
               (placeholder_first || single_char_yield || sentence)) {
        plan.insert_index = 1;
        if (placeholder_first) {
            matches.erase(matches.begin());
            plan.placeholder_replaced = true;
        }
    }

    if (matches.size() > limit) matches.resize(limit);
    plan.items = std::move(matches);
    return plan;
}

std::vector<Choice> Engine::Compose(const Query& query) const {
    static const std::vector<std::string> kUnknown;
    const auto& current = query.current;
    const bool known = current.state == NativeState::Ready;
    const auto& native = known ? current.words : kUnknown;
    PlanRequest request;
    request.code = current.code;
    request.single_char_mode = query.single_char_mode;
    request.native_known = known;
    request.native_count = native.size();
    if (!native.empty()) {
        request.native_first_text = native.front();
    }
    const auto& base = query.aux_base;
    if (scheme_.aux_enabled && base.state == NativeState::Ready &&
        request.code.size() == scheme_.aux_base_len + 1 &&
        base.code.size() == scheme_.aux_base_len &&
        request.code.compare(0, scheme_.aux_base_len, base.code) == 0) {
        request.cached_native_words.reserve(base.words.size());
        for (std::size_t i = 0; i < base.words.size(); ++i)
            if (IsPlain(base, i)) request.cached_native_words.push_back(base.words[i]);
    }
    auto plan = BuildInsertionPlan(scheme_, table_, &aux_, request);
    return MergeCandidates(current, std::move(plan), query.page_size);
}

std::vector<Choice> MergeCandidates(const Snapshot& current, InsertionPlan plan,
                                    std::size_t page_size) {
    static const std::vector<std::string> empty;
    const auto& native = current.state == NativeState::Ready ? current.words : empty;

    // Promote a matching plain native item without losing its original selection ID.
    // Native homographs may have distinct actions, so preserve all native slots.
    std::vector<Choice> result;
    result.reserve(native.size() + plan.items.size());
    if (plan.items.empty()) {
        for (std::size_t i = 0; i < native.size(); ++i) result.push_back({native[i], i});
        return result;
    }
    constexpr std::size_t small = 16;
    const bool indexed = native.size() > small;
    std::unordered_map<std::string_view, std::size_t> first;
    if (indexed) {
        first.reserve(native.size());
        for (std::size_t i = 0; i < native.size(); ++i)
            if (IsPlain(current, i)) first.emplace(native[i], i);
    }
    auto find_native = [&](std::string_view text) {
        if (indexed) {
            const auto found = first.find(text);
            return found == first.end() ? native.size() : found->second;
        }
        for (std::size_t j = 0; j < native.size(); ++j)
            if (IsPlain(current, j) && native[j] == text) return j;
        return native.size();
    };
    std::array<unsigned char, small> local{};
    std::vector<unsigned char> overflow(indexed ? native.size() : 0);
    auto* promoted = indexed ? overflow.data() : local.data();
    for (std::size_t i = 0; i <= native.size(); ++i) {
        if (i == plan.insert_index) {
            for (auto& item : plan.items) {
                if (plan.placeholder_deferred && &item == &plan.items.front()) {
                    result.push_back({std::move(item.text), std::nullopt, true});
                    continue;
                }
                const auto pos = find_native(item.text);
                if (pos == native.size()) {
                    result.push_back({std::move(item.text), std::nullopt});
                } else if (pos >= i) {
                    promoted[pos] = 1;
                    result.push_back({std::move(item.text), pos});
                }
            }
        }
        if (i < native.size() && !promoted[i])
            result.push_back({native[i], i});
    }
    // Keep native #1 visible without dropping the overflow from later pages.
    const auto page = page_size && page_size <= 64 ? page_size : 9;
    if (!native.empty() && page > 1 && result.size() > page) {
        const auto top = std::find_if(result.begin(), result.end(),
                                      [](const Choice& item) { return item.native_index == 0; });
        if (top >= result.begin() + page && top != result.end())
            std::rotate(result.begin() + page - 1, top, top + 1);
    }
    return result;
}

}  // namespace douma::core
