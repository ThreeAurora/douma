#include "hook_logic.h"

#include "common/utf8.h"

#include <algorithm>

namespace douma::windows::host {

std::vector<std::string> AuxCache::Update(std::uint64_t session, const std::string& raw,
                                          const std::vector<std::string>& native,
                                          const core::Scheme& scheme) {
    if (epoch != session) {
        epoch = session;
        code.clear();
        words.clear();
    }
    if (!scheme.aux_enabled) return {};
    const auto len = scheme.aux_base_len;
    if (raw.size() == len) {
        code = raw;
        words = native;
    } else if (raw.size() == len + 1 && code.size() == len && raw.compare(0, len, code) == 0) {
        return words;
    }
    return {};
}

std::optional<std::size_t> ClassifyNative(core::Snapshot& snapshot, bool aux_mode,
                                          std::size_t single_char_code_len) {
    snapshot.kinds.clear();
    if (snapshot.words.empty()) return std::nullopt;
    if (aux_mode) {
        snapshot.kinds.assign(snapshot.words.size(), core::NativeKind::Partial);
    } else if (snapshot.code.size() == 3 || snapshot.code.size() == single_char_code_len) {
        // A one-character homograph can leave part of pkq or isih pending.
        std::optional<std::size_t> two;
        for (std::size_t i = 0; i < snapshot.words.size(); ++i) {
            const auto length = common::Utf8CharLength(snapshot.words[i]);
            snapshot.kinds.push_back(length == 1 ? core::NativeKind::Partial : core::NativeKind::Plain);
            if (!two && length == 2) two = i;
        }
        if (two && snapshot.kinds.front() == core::NativeKind::Partial) return two;
    }
    return 0;
}

std::optional<std::size_t> ReadCount(std::size_t total) {
    if (total > kMaxRanked) return std::nullopt;
    return std::min(total, kNativeWindow);
}

void LimitInsertions(core::InsertionPlan& plan, std::size_t total) {
    const auto room = kMaxRanked - std::min(total, kMaxRanked);
    if (plan.items.size() > room) plan.items.resize(room);
}

std::optional<NativeOrder> ReorderIndices(const std::vector<core::Choice>& choices,
                                          std::size_t read_count) {
    NativeOrder order{};
    std::size_t count = 0;
    for (const auto& item : choices) {
        if (!item.native_index) continue;
        if (count >= order.size() || *item.native_index >= read_count) return std::nullopt;
        order[count++] = *item.native_index;
    }
    if (count != read_count) return std::nullopt;
    return order;
}

std::size_t DetachOneKeyPrefix(std::vector<core::Choice>& choices,
                               std::size_t raw_len,
                               std::size_t insert_index,
                               std::size_t plan_count,
                               std::size_t page_size) {
    if (raw_len != 1 || insert_index != 0 || plan_count >= page_size) return 0;
    const auto limit = std::min(plan_count, choices.size());
    std::size_t promoted = 0;
    for (std::size_t i = 0; i < limit; ++i) {
        if (choices[i].native_index) {
            choices[i].native_index.reset();
            ++promoted;
        }
    }
    return promoted;
}

}  // namespace douma::windows::host
