#pragma once

#include "core/packed_table.h"

#include <map>

namespace douma::core {

// An empty group hides all exact base rows. Only changed groups and affected
// short prefixes are stored. Views point into immutable base or personal rows.
struct PersonalTable {
    using Group = std::vector<TableEntry>;
    using Words = std::vector<std::string_view>;
    std::map<std::string, Group, std::less<>> groups;
    std::map<std::string, std::array<Words, 2>, std::less<>> short_words;
    std::size_t count = 0, orders = 0;

    void Index(const PackedTable* base);
    Words Lookup(const PackedTable* base, std::string_view code, std::size_t limit,
                 bool full) const;
};

inline std::size_t FirstRow(const PackedTable* base, std::string_view code) {
    std::size_t lo = 0, hi = base ? base->count : 0;
    while (lo < hi) {
        auto mid = lo + (hi - lo) / 2;
        if (base->Code(mid) < code) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

}  // namespace douma::core
