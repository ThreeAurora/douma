#pragma once

#include "core/alias_rule.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <istream>
#include <optional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace douma::core {

class AuxTable;
struct InsertionPlan;
struct PlanRequest;
struct PackedTable;
struct PersonalTable;

struct TableEntry {
    std::string code;
    std::string text;
    int weight = 0;
    std::size_t order = 0;
};

std::optional<std::string> DecodeDictionary(std::istream& input);

enum class ImportFormat { Auto, Table, Phrase, Rime };

struct ImportReport {
    ImportFormat format = ImportFormat::Auto;
    std::size_t accepted = 0;
    std::size_t skipped = 0;
    bool cache_hit = false;
};

// Pure table dictionary (Fcitx5 TableBasedDictionary-inspired):
// handles parsing and prefix/exact lookup.
class CodeTable {
public:
    bool Load(const std::filesystem::path& path);
    bool LoadFromStream(std::istream& input);
    // UTF-8 or BOM-marked UTF-16 input. Failed or empty imports leave the current table intact.
    ImportReport Import(std::istream& input, ImportFormat format = ImportFormat::Auto);
    ImportReport ImportCached(std::istream& input, const std::filesystem::path& cache);
    // Legacy rows replace a group. code=N,word inserts or moves a word;
    // -code word hides one. Invalid rows reject the entire edit.
    bool ApplyOverrides(std::istream& input);

    bool loaded() const { return loaded_; }
    std::size_t size() const;
    std::size_t packed_bytes() const;

    // Exact + prefix match for a single code.
    std::vector<std::string> Lookup(std::string_view code, std::size_t limit,
                                    bool exclude_abbreviated = false) const;

    // Lookup across original code + alias variants, interleaving rank-by-rank.
    // Pass nullptr for literal lookup without aliases.
    std::vector<std::string> Matches(std::string_view code, std::size_t limit,
                                     const Scheme* aliases,
                                     bool exclude_abbreviated_on_alias = true) const;

private:
    // Views are confined to synchronous plan construction. Public callers
    // own their strings even after a profile reload.
    friend InsertionPlan BuildInsertionPlan(const Scheme&, const CodeTable&, const AuxTable*,
                                            const PlanRequest&);
    template<class Word>
    std::vector<Word> LookupImpl(std::string_view code, std::size_t limit, bool filter) const;
    std::vector<std::string_view> MatchViews(std::string_view code, std::size_t limit,
                                             const Scheme* aliases, bool filter) const;
    std::optional<ImportReport> ReadRows(std::istream& input, ImportFormat format, bool allow_empty);
    void Install(std::vector<TableEntry> entries);
    void Publish(std::shared_ptr<const PackedTable> data);
    std::shared_ptr<const PackedTable> data_;
    std::shared_ptr<const PersonalTable> personal_;
    bool loaded_ = false;
};

}  // namespace douma::core
