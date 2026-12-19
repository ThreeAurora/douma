#include "core/profile.h"

#include <fstream>

namespace douma::core {
std::optional<Profile> ReadProfile(std::istream& table, std::istream* aux,
                                   std::istream* scheme, std::istream* custom,
                                   ImportReport* report, const std::filesystem::path& cache) {
    Profile next;
    if (report) *report = {};
    if (scheme && !LoadSchemeOverrides(*scheme, next.scheme)) return std::nullopt;
    if (!next.scheme.ignore_base_table) {
        auto result = next.table.ImportCached(table, cache);
        if (report) *report = result;
        if (!result.accepted) return std::nullopt;
    }
    if (custom && !next.table.ApplyOverrides(*custom)) return std::nullopt;
    if (aux && !next.aux.LoadFromStream(*aux)) return std::nullopt;
    return next;
}

std::optional<Profile> LoadProfile(const std::filesystem::path& table,
                                   const std::filesystem::path& aux,
                                   const std::filesystem::path& scheme) {
    if (table.empty()) return std::nullopt;
    std::ifstream base(table, std::ios::binary), rules, auxiliary, custom;
    auto open_optional = [](std::ifstream& file, const std::filesystem::path& path) {
        if (path.empty()) return true;
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) return !ec;
        file.open(path, std::ios::binary);
        return file.good();
    };
    if (!open_optional(rules, scheme) || !open_optional(auxiliary, aux) ||
        !open_optional(custom, table.parent_path() / "custom_entries.txt")) return std::nullopt;
    return ReadProfile(base, auxiliary.is_open() ? &auxiliary : nullptr,
                       rules.is_open() ? &rules : nullptr, custom.is_open() ? &custom : nullptr,
                       nullptr, table.parent_path() / "cache" / "dictionary.bin");
}
}  // namespace douma::core
