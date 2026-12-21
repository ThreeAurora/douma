#include "core/personal_table.h"
#include "common/utf8.h"

#include <algorithm>
#include <unordered_set>

namespace douma::core {

void PersonalTable::Index(const PackedTable* base) {
    count = base ? base->count : 0;
    for (const auto& [code, group] : groups) {
        count += group.size();
        for (auto i = FirstRow(base, code); base && i < base->count && base->Code(i) == code; ++i)
            --count;
        for (std::size_t n = 1; n <= 3 && n <= code.size(); ++n)
            short_words.try_emplace(code.substr(0, n));
    }
    for (auto& [prefix, lists] : short_words)
        for (int full = 0; full <= 1; ++full)
            lists[full] = Lookup(base, prefix, 3, full);
}

PersonalTable::Words PersonalTable::Lookup(const PackedTable* base, std::string_view code,
                                           std::size_t limit, bool full) const {
    using Entry = PackedTable::Entry;
    auto before = [code](const Entry& a, const Entry& b) {
        if ((a.code == code) != (b.code == code)) return a.code == code;
        return a.weight != b.weight ? a.weight > b.weight : a.order < b.order;
    };
    std::vector<Entry> rows;
    auto add = [&](Entry row) {
        if (limit <= 3 && rows.size() == limit && !before(row, rows.back())) return;
        if (full && row.code.size() != 2 * common::Utf8CharLength(row.text)) return;
        if (limit > 3) {
            rows.push_back(row);
            return;
        }
        auto dup = std::find_if(rows.begin(), rows.end(), [&](auto r) { return r.text == row.text; });
        if (dup != rows.end()) {
            if (!before(row, *dup)) return;
            rows.erase(dup);
        }
        rows.insert(std::lower_bound(rows.begin(), rows.end(), row, before), row);
        if (rows.size() > limit) rows.pop_back();
    };
    // Exact personal rows already have their final positional order, independent
    // of the weights used when offering them as shorter-code completions.
    Words exact;
    auto first = groups.lower_bound(code);
    if (first != groups.end() && first->first == code) {
        std::unordered_set<std::string_view> used;
        for (const auto& row : first->second) {
            if (full && code.size() != 2 * common::Utf8CharLength(row.text)) continue;
            if (used.insert(row.text).second) exact.push_back(row.text);
            if (exact.size() == limit) return exact;
        }
    }
    for (auto it = first; it != groups.end() && it->first.starts_with(code); ++it) {
        if (it->first == code) continue;
        for (const auto& row : it->second) add({row.code, row.text, row.weight, row.order});
    }
    auto edit = first;
    for (auto i = FirstRow(base, code); base && i < base->count; ++i) {
        auto row = base->At(i);
        if (!row.code.starts_with(code)) break;
        while (edit != groups.end() && edit->first < row.code) ++edit;
        if (edit != groups.end() && edit->first == row.code) continue;
        row.order += orders;
        add(row);
    }
    Words result = std::move(exact);
    if (limit > 3) std::stable_sort(rows.begin(), rows.end(), before);
    std::unordered_set<std::string_view> seen;
    seen.insert(result.begin(), result.end());
    for (const auto& row : rows) {
        if (seen.insert(row.text).second) result.push_back(row.text);
        if (result.size() == limit) break;
    }
    return result;
}

}  // namespace douma::core
