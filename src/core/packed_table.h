#pragma once

#include "core/code_table.h"

#include <cstring>
#include <type_traits>

namespace douma::core {

// Immutable once published. Owned bytes and cache bytes use the same layout.
// Read by value: byte buffers need neither alignment nor typed object lifetimes.
struct PackedTable {
    using Id = std::uint32_t;
    using Top = std::array<Id, 3>;
    struct Row { Id code, text; std::int32_t weight; Id order; };
    struct Bucket { Id mask, first; };
    struct Range { Id begin, end; };
    struct Entry {
        std::string_view code, text;
        int weight;
        std::size_t order;
    };
    static_assert(sizeof(Row) == 16 && sizeof(Bucket) == 8 && sizeof(Range) == 8 &&
                  sizeof(Top) == 12);
    static constexpr Id kTriples = 26 * 26 * 26;
    static constexpr Id kSlots = 26 + 26 * 26 + kTriples;

    // [rows + end sentinel][ordinary top 3][full spelling top 3]
    // [optional 3-letter buckets][4-letter ranges][UTF-8 code/text pool]
    std::string bytes;
    std::size_t count = 0, ranges = 0;
    std::size_t short_at = 0, buckets_at = 0, ranges_at = 0, pool_at = 0;

    void Layout(std::size_t n, std::size_t groups) {
        count = n;
        ranges = groups;
        short_at = (n + 1) * sizeof(Row);
        buckets_at = short_at + 2 * kSlots * sizeof(Top);
        ranges_at = buckets_at + (groups ? kTriples * sizeof(Bucket) : 0);
        pool_at = ranges_at + groups * sizeof(Range);
    }

    template<class T> T Read(std::size_t pos) const {
        static_assert(std::is_trivially_copyable_v<T>);
        T value;
        std::memcpy(&value, bytes.data() + pos, sizeof(T));
        return value;
    }
    Row Record(std::size_t i) const { return Read<Row>(i * sizeof(Row)); }
    std::string_view Code(std::size_t i) const {
        const Row r = Record(i);
        return {bytes.data() + pool_at + r.code, r.text - r.code};
    }
    std::string_view Text(std::size_t i) const {
        const auto start = Record(i).text;
        return {bytes.data() + pool_at + start, Record(i + 1).code - start};
    }
    Entry At(std::size_t i) const {
        const Row r = Record(i);
        return {Code(i), Text(i), r.weight, r.order};
    }
    Top Short(std::size_t slot, bool full) const {
        return Read<Top>(short_at + (slot + full * kSlots) * sizeof(Top));
    }
    Range Four(std::string_view code) const;
    bool Validate() const;
    static std::shared_ptr<PackedTable> Build(const std::vector<Entry>& sorted);
};

}  // namespace douma::core
