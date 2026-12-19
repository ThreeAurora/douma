#include "core/packed_table.h"

#include "common/unicode.h"
#include "common/utf8.h"

#include <algorithm>
#include <bitset>
#include <limits>
#include <stdexcept>

namespace douma::core {
namespace {
using Entry = PackedTable::Entry;
using Id = PackedTable::Id;

bool Before(const Entry& a, const Entry& b, std::size_t n) {
    if ((a.code.size() == n) != (b.code.size() == n)) return a.code.size() == n;
    return a.weight != b.weight ? a.weight > b.weight : a.order < b.order;
}

// Lexicographic order puts every extension immediately after its exact code.
bool FourKey(std::string_view code, Id& bucket, Id& bit) {
    if (code.size() < 4) return false;
    bucket = 0;
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned letter = code[i] - 'a';
        if (letter >= 26) return false;
        if (i == 3) bit = 1u << letter;
        else bucket = bucket * 26 + letter;
    }
    return true;
}

template<class T>
void Append(std::string& bytes, const T& item) {
    static_assert(std::is_trivially_copyable_v<T>);
    bytes.append(reinterpret_cast<const char*>(&item), sizeof(item));
}
}  // namespace

std::shared_ptr<PackedTable> PackedTable::Build(const std::vector<Entry>& sorted) {
    if (sorted.empty()) return {};
    constexpr auto max = std::numeric_limits<Id>::max();
    if (sorted.size() >= max) throw std::length_error("Too many dictionary rows");
    std::vector<Top> tops(2 * kSlots);
    std::vector<Bucket> buckets;
    std::vector<Range> groups;
    std::size_t pool = 0;
    for (Id i = 0; i < sorted.size(); ++i) {
        const auto& row = sorted[i];
        pool += row.code.size() + row.text.size();
        if (pool > max || row.order > max) throw std::length_error("Dictionary exceeds 32-bit offsets");
        const bool full = row.code.size() == 2 * common::Utf8CharLength(row.text);
        Id slot = 0;
        for (std::size_t n = 1; n <= 3 && n <= row.code.size(); ++n) {
            const unsigned letter = row.code[n - 1] - 'a';
            if (letter >= 26) break;
            slot = slot * 26 + letter + 1;
            auto insert = [&](Top& top) {
                if (top.back() && !Before(row, sorted[top.back() - 1], n)) return;
                auto end = top.end();
                for (auto it = top.begin(); it != top.end() && *it; ++it) {
                    const auto& old = sorted[*it - 1];
                    if (old.text != row.text) continue;
                    if (!Before(row, old, n)) return;
                    end = it + 1;
                    break;
                }
                auto pos = top.begin();
                while (pos != end - 1 && *pos && Before(sorted[*pos - 1], row, n)) ++pos;
                std::move_backward(pos, end - 1, end);
                *pos = i + 1;
            };
            insert(tops[slot - 1]);
            if (full) insert(tops[kSlots + slot - 1]);
        }
        Id key, bit;
        if (!FourKey(row.code, key, bit)) continue;
        if (buckets.empty()) buckets.resize(kTriples);
        auto& b = buckets[key];
        if (!b.mask) b.first = static_cast<Id>(groups.size());
        if (!(b.mask & bit)) {
            groups.push_back({i, i + 1});
            b.mask |= bit;
        } else {
            groups.back().end = i + 1;
        }
    }

    auto result = std::make_shared<PackedTable>();
    result->Layout(sorted.size(), groups.size());
    auto& bytes = result->bytes;
    bytes.reserve(result->pool_at + pool);
    Id offset = 0;
    for (const auto& e : sorted) {
        const Id text = offset + static_cast<Id>(e.code.size());
        Append(bytes, Row{offset, text, e.weight, static_cast<Id>(e.order)});
        offset = text + static_cast<Id>(e.text.size());
    }
    Append(bytes, Row{offset, offset, 0, 0});
    for (const auto& t : tops) Append(bytes, t);
    for (const auto& b : buckets) Append(bytes, b);
    for (const auto& r : groups) Append(bytes, r);
    for (const auto& e : sorted) {
        bytes.append(e.code);
        bytes.append(e.text);
    }
    return result;
}

PackedTable::Range PackedTable::Four(std::string_view code) const {
    Id key, bit;
    if (!FourKey(code, key, bit)) return {0, static_cast<Id>(count)};
    if (!ranges) return {};
    const auto bucket = Read<Bucket>(buckets_at + key * sizeof(Bucket));
    if (!(bucket.mask & bit)) return {};
    const auto rank = std::bitset<32>(bucket.mask & (bit - 1)).count();
    return Read<Range>(ranges_at + (bucket.first + rank) * sizeof(Range));
}

bool PackedTable::Validate() const {
    if (pool_at > bytes.size() || Record(0).code != 0 ||
        Record(count).code != bytes.size() - pool_at) return false;
    for (std::size_t i = 0; i < count; ++i) {
        const Row row = Record(i);
        const auto end = Record(i + 1).code;
        if (row.code >= row.text || row.text >= end || end > bytes.size() - pool_at ||
            !common::ValidUtf8(Code(i)) || !common::ValidUtf8(Text(i))) return false;
        if (i && (Code(i - 1) > Code(i) ||
                  (Code(i - 1) == Code(i) && Before(At(i), At(i - 1), Code(i).size())))) return false;
    }
    for (auto pos = short_at; pos < buckets_at; pos += sizeof(Id))
        if (Read<Id>(pos) > count) return false;
    std::size_t next = 0;
    for (auto pos = buckets_at; pos < ranges_at; pos += sizeof(Bucket)) {
        const auto b = Read<Bucket>(pos);
        if (!b.mask) continue;
        if (b.first != next || b.mask >> 26) return false;
        next += std::bitset<32>(b.mask).count();
    }
    if (next != ranges) return false;
    Id prev = 0;
    for (auto pos = ranges_at; pos < pool_at; pos += sizeof(Range)) {
        auto r = Read<Range>(pos);
        if (r.begin < prev || r.begin >= r.end || r.end > count) return false;
        prev = r.end;
    }
    return true;
}
}  // namespace douma::core
