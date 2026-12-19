#pragma once

#include "core/alias_rule.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <istream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace douma::core {

struct TableEntry {
    std::string code;
    std::string text;
    int weight = 0;
    std::size_t order = 0;
};

enum class ImportFormat { Auto, Table, Phrase, Rime };

struct ImportReport {
    ImportFormat format = ImportFormat::Auto;
    std::size_t accepted = 0;
    std::size_t skipped = 0;
};

// Pure table dictionary (Fcitx5 TableBasedDictionary-inspired):
// handles parsing, prefix/exact lookup, and file modification hot-reload.
class CodeTable {
public:
    bool Load(const std::filesystem::path& path);
    bool LoadFromStream(std::istream& input);
    // UTF-8 or BOM-marked UTF-16 input. Failed or empty imports leave the current table intact.
    ImportReport Import(std::istream& input, ImportFormat format = ImportFormat::Auto);
    // Replace all exact matches for each supplied code. Invalid rows reject the entire edit.
    bool ApplyOverrides(std::istream& input);
    bool ReloadIfChanged(const std::filesystem::path& path);
    bool NeedsReload(const std::filesystem::path& path) const;

    bool loaded() const { return loaded_; }
    std::size_t size() const { return entries_.size(); }

    // Exact + prefix match for a single code.
    std::vector<std::string> Lookup(std::string_view code, std::size_t limit,
                                    bool exclude_abbreviated = false) const;

    // Lookup across original code + alias variants, interleaving rank-by-rank.
    std::vector<std::string> Matches(std::string_view code, std::size_t limit,
                                     const AliasEngine& aliases,
                                     bool exclude_abbreviated_on_alias = true) const;

private:
    std::optional<ImportReport> ReadRows(std::istream& input, ImportFormat format, bool allow_empty);
    void Install(std::vector<TableEntry> entries);
    // One-based indices survive copies and moves. Zero marks an unused slot.
    using TopThree = std::array<std::uint32_t, 3>;
    using ShortCache = std::vector<std::array<TopThree, 2>>;
    static ShortCache BuildShortCache(const std::vector<TableEntry>& entries);

    std::vector<TableEntry> entries_;
    ShortCache short_cache_;
    bool loaded_ = false;
    std::filesystem::file_time_type last_write_time_{};
    std::uintmax_t last_file_size_ = 0;
};

}  // namespace douma::core
