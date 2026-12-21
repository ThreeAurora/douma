#pragma once

#include "core/profile.h"

#include <string_view>

namespace douma::core {

// Portable file order: base table, auxiliary codes, rules, personal entries.
// No device paths, cache files or per-device settings are exported.
struct ProfileFiles {
    std::string table, aux, rules, custom;

    std::optional<Profile> Build(ImportReport* report = nullptr,
                                 const std::filesystem::path& cache = {}) const;
    std::string Pack() const;
    static std::optional<ProfileFiles> Import(std::string data, bool jde = false);
};

std::optional<std::string> ReadFileBytes(const std::filesystem::path& path);
bool SaveFileBytes(const std::filesystem::path& path, std::string_view bytes);

std::optional<Profile> LoadActiveProfile(const std::filesystem::path& table,
                                         const std::filesystem::path& aux,
                                         const std::filesystem::path& scheme);

class ProfileLibrary {
public:
    explicit ProfileLibrary(std::filesystem::path root) : root_(std::move(root)) {}
    // Empty name means the original loose files. Never replace them on import.
    std::optional<std::string> Active() const;
    std::vector<std::string> Names() const;
    std::filesystem::path Directory(std::string_view name) const;
    bool Install(std::string_view name, const ProfileFiles& files) const;
    bool Select(std::string_view name) const;
    bool Archive(std::string_view name) const;
    static bool ValidName(std::string_view name);

private:
    std::filesystem::path root_;
};

}  // namespace douma::core
