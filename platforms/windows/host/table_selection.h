#pragma once

#include "core/profile.h"

#include <filesystem>
#include <vector>

namespace douma::windows::host {

inline constexpr auto kDefaultTable = u8"简单鹤.txt";
inline constexpr auto kDefaultAux = u8"简单鹤辅助码.tsv";
inline constexpr auto kSelectionFile = "douma-selection.ini";

inline std::filesystem::path SelectionPath(const std::filesystem::path& dir) {
    return dir / "settings" / kSelectionFile;
}

struct TableFiles;

// Paths are relative to the data folder. An empty path is an explicit “无”.
struct TableSelection {
    std::filesystem::path table = kDefaultTable;
    std::filesystem::path aux = kDefaultAux;

    static TableSelection Read(const std::filesystem::path& dir);
    static TableSelection Read(const std::filesystem::path& dir, const TableFiles& files);
    bool Save(const std::filesystem::path& dir) const;
    std::optional<core::Profile> Load(const std::filesystem::path& dir) const;
};

struct TableFiles {
    std::vector<std::filesystem::path> tables;
    std::vector<std::filesystem::path> auxiliary;
};

TableFiles ScanTables(const std::filesystem::path& dir);
std::optional<core::Profile> LoadHostProfile(const std::filesystem::path& table,
                                             const std::filesystem::path& aux,
                                             const std::filesystem::path& scheme);

}  // namespace douma::windows::host
