#include "core/pipeline.h"

#include "common/utf8.h"
#include "core/shuangpin.h"

#include <algorithm>
#include <limits>
#include <unordered_set>

namespace douma::core {
CandidatePipeline::CandidatePipeline(const Scheme& scheme, const CodeTable& table,
                                     const AuxTable* aux)
    : scheme_(scheme), table_(table), aux_(aux), aliases_(scheme) {}

std::size_t CandidatePipeline::ComputeLimit(const PipelineRequest& request) const {
    if (scheme_.max_candidates == 0) return 0;
    if (scheme_.short_code_max_len > 0 && request.code.size() <= scheme_.short_code_max_len) {
        return std::min(scheme_.max_candidates, scheme_.short_code_limit);
    }
    // Pagination and host-side clipping handle long codes.
    return std::numeric_limits<std::size_t>::max();
}

bool CandidatePipeline::IsPlaceholderExempt(std::string_view code) const {
    return std::find(scheme_.placeholder_exempt_codes.begin(),
                     scheme_.placeholder_exempt_codes.end(),
                     code) != scheme_.placeholder_exempt_codes.end();
}

InsertionPlan CandidatePipeline::Evaluate(const PipelineRequest& request) const {
    InsertionPlan plan;
    if (request.code.empty()) {
        return plan;
    }

    const std::size_t limit = ComputeLimit(request);
    if (limit == 0) {
        return plan;
    }

    // In an explicit sentence the fifth key is another initial, not an auxiliary key.
    const bool initials = scheme_.full_pinyin_bridge &&
                          HasInitialsPrefix(request.code, scheme_.initials_prefix);
    const bool aux = IsAuxiliaryQuery(request.code, scheme_);
    const bool single = request.single_char_mode &&
                        request.code.size() == scheme_.single_char_code_len;
    // Borrow from the immutable table until each accepted item is copied into the plan.
    std::string_view base = request.code;
    if (aux) base.remove_suffix(1);
    const auto budget = aux || single ? table_.size() : limit;
    static const AliasEngine no_aliases;
    const auto words = table_.MatchViews(base, budget, initials ? no_aliases : aliases_,
                                         scheme_.alias_exclude_abbreviated);
    std::vector<CandidateItem> matches;
    matches.reserve(aux || single ? std::min<std::size_t>(words.size(), 16) : words.size());
    std::unordered_set<std::string> seen;
    auto add = [&](std::string_view text, std::uint8_t source, std::uint32_t rank) {
        const auto length = common::Utf8CharLength(text);
        if (text.empty() || (aux && length != scheme_.aux_word_char_len) ||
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
        if (aux_ && aux_->loaded()) {
            for (const auto& word : words)
                if (aux_->WordHasAux(word, key)) add(word, 0, 0);
            std::uint32_t rank = 1000;
            for (const auto& word : request.cached_native_words)
                if (aux_->WordHasAux(word, key)) add(word, 2, rank++);
        }
        plan.aux_mode = !matches.empty();
    }
    if (matches.empty()) return plan;

    const bool placeholder_first =
        !scheme_.placeholder_token.empty() &&
        matches.front().text == scheme_.placeholder_token &&
        request.code.size() == scheme_.placeholder_code_len &&
        !IsPlaceholderExempt(request.code);

    const bool single_char_yield =
        request.single_char_mode &&
        scheme_.single_char_keep_native_first &&
        request.code.size() == scheme_.single_char_code_len;

    // In sentence mode the IME has the surrounding text. A fixed dictionary
    // order must not displace its contextual choice. Keep explicit shortcuts,
    // auxiliary filtering and literal symbol groups usable as before.
    const bool sentence = scheme_.full_pinyin_bridge && !aux &&
                          !IsPlaceholderExempt(request.code) &&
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

}  // namespace douma::core
