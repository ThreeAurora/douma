#include "core/code_table.h"

#include "common/utf8.h"

#include <algorithm>
#include <fstream>
#include <limits>
#include <unordered_set>
#include <system_error>

namespace douma::core {
namespace {

bool HasPrefix(std::string_view value, std::string_view prefix) {
    return value.size() >= prefix.size() && value.substr(0, prefix.size()) == prefix;
}

constexpr std::size_t kAlphabet = 26;
constexpr std::size_t kCacheDepth = 3;
constexpr std::size_t kSlots = kAlphabet + kAlphabet * kAlphabet +
                               kAlphabet * kAlphabet * kAlphabet;

// Bijective base 26 gives disjoint, contiguous ranges for a..z, aa..zz, aaa..zzz.
std::size_t ShortSlot(std::string_view code) {
    std::size_t id = 0;
    for (char c : code) {
        if (c < 'a' || c > 'z') return kSlots;
        id = id * kAlphabet + (c - 'a' + 1);
    }
    return id - 1;
}

bool FullSpelling(const TableEntry& entry) {
    return entry.code.size() == common::Utf8CharLength(entry.text) * 2;
}

// Both entries already match the prefix, so length alone identifies exact hits.
bool RanksBefore(const TableEntry& a, const TableEntry& b, std::size_t length) {
    const bool exact_a = a.code.size() == length;
    const bool exact_b = b.code.size() == length;
    if (exact_a != exact_b) return exact_a;
    if (a.weight != b.weight) return a.weight > b.weight;
    return a.order < b.order;
}

}  // namespace

CodeTable::ShortCache CodeTable::BuildShortCache(const std::vector<TableEntry>& entries) {
    if (entries.empty() || entries.size() > std::numeric_limits<std::uint32_t>::max()) return {};
    ShortCache cache(kSlots);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto& entry = entries[i];
        const bool full = FullSpelling(entry);
        for (std::size_t n = 1; n <= kCacheDepth && n <= entry.code.size(); ++n) {
            const auto slot = ShortSlot(std::string_view(entry.code).substr(0, n));
            if (slot == kSlots) break;
            auto insert = [&](TopThree& top) {
                if (top.back() && !RanksBefore(entry, entries[top.back() - 1], n)) return;
                // Remove any lower-ranked duplicate before inserting the new best.
                auto end = top.end();
                for (auto it = top.begin(); it != top.end() && *it; ++it) {
                    const auto& old = entries[*it - 1];
                    if (old.text != entry.text) continue;
                    if (!RanksBefore(entry, old, n)) return;
                    end = it + 1;
                    break;
                }
                auto pos = top.begin();
                while (pos != end - 1 && *pos && RanksBefore(entries[*pos - 1], entry, n)) ++pos;
                std::move_backward(pos, end - 1, end);
                *pos = static_cast<std::uint32_t>(i + 1);
            };
            insert(cache[slot][0]);
            if (full) insert(cache[slot][1]);
        }
    }
    return cache;
}

void CodeTable::Install(std::vector<TableEntry> loaded) {
    std::stable_sort(loaded.begin(), loaded.end(),
                     [](const TableEntry& left, const TableEntry& right) {
                         if (left.code != right.code) {
                             return left.code < right.code;
                         }
                         if (left.weight != right.weight) {
                             return left.weight > right.weight;
                         }
                         return left.order < right.order;
                     });

    short_cache_ = BuildShortCache(loaded);
    entries_ = std::move(loaded);
    loaded_ = true;
    last_write_time_ = {};
    last_file_size_ = 0;
}

bool CodeTable::Load(const std::filesystem::path& path) {
    std::error_code ec;
    const auto mtime = std::filesystem::last_write_time(path, ec);
    const auto fsize = std::filesystem::file_size(path, ec);

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return false;
    }
    if (!LoadFromStream(input)) {
        return false;
    }
    if (!ec) {
        last_write_time_ = mtime;
        last_file_size_ = fsize;
    }
    return true;
}

bool CodeTable::ReloadIfChanged(const std::filesystem::path& path) {
    return NeedsReload(path) ? Load(path) : loaded_;
}

bool CodeTable::NeedsReload(const std::filesystem::path& path) const {
    std::error_code ec;
    const auto mtime = std::filesystem::last_write_time(path, ec);
    if (ec) {
        return false;
    }
    const auto fsize = std::filesystem::file_size(path, ec);
    return !ec && (!loaded_ || mtime != last_write_time_ || fsize != last_file_size_);
}

std::vector<std::string> CodeTable::Lookup(std::string_view code, std::size_t limit,
                                           bool exclude_abbreviated) const {
    if (code.empty() || limit == 0 || entries_.empty()) {
        return {};
    }

    if (limit <= 3 && code.size() <= kCacheDepth) {
        const auto slot = ShortSlot(code);
        if (slot < short_cache_.size()) {
            const auto& top = short_cache_[slot][exclude_abbreviated];
            std::vector<std::string> result;
            if (!top[0]) return result;
            result.reserve(limit);
            for (std::size_t i = 0; i < limit && top[i]; ++i)
                result.push_back(entries_[top[i] - 1].text);
            return result;
        }
    }

    const auto begin = std::lower_bound(
        entries_.begin(), entries_.end(), code,
        [](const TableEntry& entry, std::string_view value) { return entry.code < value; });
    const auto eligible = [&](const TableEntry& entry) {
        return !exclude_abbreviated || FullSpelling(entry);
    };
    const auto ranks_before = [&](const TableEntry* a, const TableEntry* b) {
        return RanksBefore(*a, *b, code.size());
    };

    std::vector<const TableEntry*> matches;
    if (limit <= 3) {
        // The keyboard hook only needs the first three distinct texts. Keep
        // that ranked set while scanning, even for a large one-letter prefix.
        matches.reserve(limit);
        for (auto it = begin; it != entries_.end() && HasPrefix(it->code, code); ++it) {
            if (!eligible(*it) ||
                (matches.size() == limit && !ranks_before(&*it, matches.back()))) {
                continue;
            }
            const auto duplicate =
                std::find_if(matches.begin(), matches.end(),
                             [&](const TableEntry* entry) { return entry->text == it->text; });
            if (duplicate != matches.end()) {
                if (!ranks_before(&*it, *duplicate)) {
                    continue;
                }
                matches.erase(duplicate);
            } else if (matches.size() == limit) {
                matches.pop_back();
            }
            matches.insert(std::lower_bound(matches.begin(), matches.end(), &*it, ranks_before),
                           &*it);
        }
    } else {
        for (auto it = begin; it != entries_.end() && HasPrefix(it->code, code); ++it) {
            if (eligible(*it)) {
                matches.push_back(&*it);
            }
        }
        std::stable_sort(matches.begin(), matches.end(), ranks_before);
    }

    std::vector<std::string> output;
    output.reserve(std::min(limit, matches.size()));
    std::unordered_set<std::string_view> seen;
    for (const auto* entry : matches) {
        const auto& text = entry->text;
        if (limit <= 3 || seen.insert(text).second) {
            output.push_back(text);
            if (output.size() == limit) {
                break;
            }
        }
    }
    return output;
}

std::vector<std::string> CodeTable::Matches(std::string_view code, std::size_t limit,
                                            const AliasEngine& aliases,
                                            bool exclude_abbreviated_on_alias) const {
    if (code.empty() || limit == 0) {
        return {};
    }
    const auto variants = aliases.ExpandVariants(code);
    if (variants.size() <= 1) {
        return Lookup(code, limit, false);
    }

    std::vector<std::vector<std::string>> per_variant;
    per_variant.reserve(variants.size());
    for (std::size_t index = 0; index < variants.size(); ++index) {
        const bool exclude_abbrev = (index != 0) && exclude_abbreviated_on_alias;
        per_variant.push_back(Lookup(variants[index], limit, exclude_abbrev));
    }

    std::vector<std::string> output;
    output.reserve(std::min<std::size_t>(limit, 32));
    std::unordered_set<std::string_view> seen;
    for (std::size_t rank = 0; output.size() < limit; ++rank) {
        bool exhausted = true;
        for (const auto& candidates : per_variant) {
            if (rank >= candidates.size()) {
                continue;
            }
            exhausted = false;
            const auto& text = candidates[rank];
            if (seen.insert(text).second) {
                output.push_back(text);
                if (output.size() == limit) {
                    break;
                }
            }
        }
        if (exhausted) {
            break;
        }
    }
    return output;
}

}  // namespace douma::core
