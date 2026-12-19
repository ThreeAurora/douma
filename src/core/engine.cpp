#include "core/engine.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace douma::core {

namespace {
bool IsPlain(const Snapshot& snapshot, std::size_t i) {
    return i >= snapshot.kinds.size() || snapshot.kinds[i] == NativeKind::Plain;
}
}  // namespace

std::vector<Choice> Engine::Compose(const Query& query) const {
    static const std::vector<std::string> kUnknown;
    const auto& current = query.current;
    const bool known = current.state == NativeState::Ready;
    const auto& native = known ? current.words : kUnknown;
    PipelineRequest request;
    request.expanded = true;
    request.code = current.code;
    request.page_size = query.page_size;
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
        for (std::size_t i = 0; i < base.words.size(); ++i)
            if (IsPlain(base, i)) request.cached_native_words.push_back(base.words[i]);
    }
    const CandidatePipeline pipeline(scheme_, table_, &aux_, &index_);
    const auto plan = pipeline.Evaluate(request);

    // Promote a matching plain native item without losing its original selection ID.
    // Native homographs may have distinct actions, so preserve all native slots.
    std::unordered_map<std::string_view, std::size_t> first;
    for (std::size_t i = 0; i < native.size(); ++i) {
        if (IsPlain(current, i)) first.emplace(native[i], i);
    }
    std::vector<Choice> result;
    result.reserve(native.size() + plan.items.size());
    std::unordered_set<std::size_t> promoted;
    for (std::size_t i = 0; i <= native.size(); ++i) {
        if (i == plan.insert_index) {
            for (const auto& item : plan.items) {
                if (plan.placeholder_deferred && &item == &plan.items.front()) {
                    result.push_back({item.text, std::nullopt, true});
                    continue;
                }
                const auto found = first.find(item.text);
                if (found == first.end()) {
                    result.push_back({item.text, std::nullopt});
                } else if (found->second >= i) {
                    promoted.insert(found->second);
                    result.push_back({item.text, found->second});
                }
            }
        }
        if (i < native.size() && !promoted.count(i)) {
            result.push_back({native[i], i});
        }
    }
    // Keep native #1 visible without dropping the overflow from later pages.
    const auto page = query.page_size && query.page_size <= 64 ? query.page_size : 9;
    if (!native.empty() && page > 1 && result.size() > page) {
        const auto top = std::find_if(result.begin(), result.end(),
                                      [](const Choice& item) { return item.native_index == 0; });
        if (top >= result.begin() + page && top != result.end())
            std::rotate(result.begin() + page - 1, top, top + 1);
    }
    return result;
}

}  // namespace douma::core
