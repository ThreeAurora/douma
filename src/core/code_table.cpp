#include "core/code_table.h"
#include "core/personal_table.h"

#include "common/utf8.h"

#include <algorithm>
#include <fstream>
#include <unordered_set>
#include <system_error>

namespace douma::core {
namespace {

constexpr std::size_t kAlphabet = 26;
constexpr std::size_t kSlots = PackedTable::kSlots;

// Bijective base 26 gives disjoint, contiguous ranges for a..z, aa..zz, aaa..zzz.
std::size_t ShortSlot(std::string_view code) {
    std::size_t id = 0;
    for (char c : code) {
        if (c < 'a' || c > 'z') return kSlots;
        id = id * kAlphabet + (c - 'a' + 1);
    }
    return id - 1;
}

}  // namespace

std::size_t CodeTable::size() const { return personal_ ? personal_->count : (data_ ? data_->count : 0); }
std::size_t CodeTable::packed_bytes() const { return data_ ? data_->bytes.size() : 0; }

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

    std::vector<PackedTable::Entry> views;
    views.reserve(loaded.size());
    for (const auto& e : loaded) views.push_back({e.code, e.text, e.weight, e.order});
    Publish(PackedTable::Build(views));
}

void CodeTable::Publish(std::shared_ptr<const PackedTable> data) {
    personal_.reset();
    data_ = std::move(data);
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
    return LookupImpl<std::string>(code, limit, exclude_abbreviated);
}

template<class Word>
std::vector<Word> CodeTable::LookupImpl(std::string_view code, std::size_t limit,
                                         bool exclude_abbreviated) const {
    if (code.empty() || !limit) return {};
    if (personal_) {
        if (limit <= 3 && code.size() <= 3) {
            const auto it = personal_->short_words.find(code);
            if (it != personal_->short_words.end()) {
                const auto& words = it->second[exclude_abbreviated];
                return {words.begin(), words.begin() + std::min(limit, words.size())};
            }
        } else {
            const auto it = personal_->groups.lower_bound(code);
            if (it != personal_->groups.end() && it->first.starts_with(code)) {
                auto words = personal_->Lookup(data_.get(), code, limit, exclude_abbreviated);
                return {words.begin(), words.end()};
            }
        }
    }
    if (!data_) return {};
    const auto& table = *data_;
    if (limit <= 3 && code.size() <= 3) {
        const auto slot = ShortSlot(code);
        if (slot < PackedTable::kSlots) {
            const auto top = table.Short(slot, exclude_abbreviated);
            if (!top[0]) return {};
            std::vector<Word> result;
            result.reserve(limit);
            for (std::size_t i = 0; i < limit && top[i]; ++i)
                result.emplace_back(table.Text(top[i] - 1));
            return result;
        }
    }

    using Id = PackedTable::Id;
    Id begin = 0, end = static_cast<Id>(table.count);
    if (code.size() >= 4) {
        auto range = table.Four(code);
        begin = range.begin;
        end = range.end;
        if (begin == end) return {};
        // Only exact matches: rows already have weight/order priority. Avoid
        // sorting and hash allocations for small groups, including aux lookups.
        if (code.size() == 4 && end - begin <= 32 &&
            table.Code(begin) == code && table.Code(end - 1) == code) {
            std::vector<Word> out;
            out.reserve(std::min<std::size_t>(limit, end - begin));
            for (auto i = begin; i < end; ++i) {
                const auto text = table.Text(i);
                if (exclude_abbreviated && common::Utf8CharLength(text) != 2) continue;
                if (std::find(out.begin(), out.end(), text) == out.end()) out.emplace_back(text);
                if (out.size() == limit) break;
            }
            return out;
        }
    }
    auto high = end;
    while (begin < high) {
        const auto mid = begin + (high - begin) / 2;
        if (table.Code(mid) < code) begin = mid + 1;
        else high = mid;
    }

    // Keep the scratch space proportional to 32-bit row ids even for a
    // generic scheme requesting all completions of a one-letter prefix.
    auto before = [&](Id left, Id right) {
        const auto a = table.Record(left), b = table.Record(right);
        const bool exact_a = a.text - a.code == code.size();
        const bool exact_b = b.text - b.code == code.size();
        if (exact_a != exact_b) return exact_a;
        return a.weight != b.weight ? a.weight > b.weight : a.order < b.order;
    };
    std::vector<Id> matches;
    for (auto i = begin; i < end; ++i) {
        const auto row = table.At(i);
        if (!row.code.starts_with(code)) break;
        if (exclude_abbreviated && row.code.size() != common::Utf8CharLength(row.text) * 2) continue;
        if (limit > 3) {
            matches.push_back(i);
            continue;
        }
        if (matches.size() == limit && !before(i, matches.back())) continue;
        auto duplicate = std::find_if(matches.begin(), matches.end(),
                                      [&](Id old) { return table.Text(old) == row.text; });
        if (duplicate != matches.end()) {
            if (!before(i, *duplicate)) continue;
            matches.erase(duplicate);
        } else if (matches.size() == limit) matches.pop_back();
        matches.insert(std::lower_bound(matches.begin(), matches.end(), i, before), i);
    }
    if (limit > 3) std::stable_sort(matches.begin(), matches.end(), before);
    std::vector<Word> output;
    output.reserve(std::min(limit, matches.size()));
    std::unordered_set<std::string_view> seen;
    for (auto i : matches) {
        const auto text = table.Text(i);
        if (limit <= 3 || seen.insert(text).second) output.emplace_back(text);
        if (output.size() == limit) break;
    }
    return output;
}

std::vector<std::string> CodeTable::Matches(std::string_view code, std::size_t limit,
                                            const AliasEngine& aliases,
                                            bool exclude_abbreviated_on_alias) const {
    auto words = MatchViews(code, limit, aliases, exclude_abbreviated_on_alias);
    return {words.begin(), words.end()};
}

std::vector<std::string_view> CodeTable::MatchViews(std::string_view code, std::size_t limit,
                                                    const AliasEngine& aliases,
                                                    bool exclude_abbreviated_on_alias) const {
    if (code.empty() || limit == 0) {
        return {};
    }
    const auto variants = aliases.ExpandVariants(code, true);
    if (variants.size() <= 1) {
        return LookupImpl<std::string_view>(code, limit, false);
    }

    std::vector<std::vector<std::string_view>> per_variant;
    per_variant.reserve(variants.size());
    for (std::size_t index = 0; index < variants.size(); ++index) {
        const bool exclude_abbrev = (index != 0) && exclude_abbreviated_on_alias;
        per_variant.push_back(LookupImpl<std::string_view>(variants[index], limit, exclude_abbrev));
    }

    std::vector<std::string_view> output;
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
