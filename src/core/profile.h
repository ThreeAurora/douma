#pragma once

#include "core/aux_table.h"
#include "core/code_table.h"
#include "core/scheme.h"

namespace douma::core {

// Construct a complete replacement before publishing any part of a reload.
struct Profile {
    Scheme scheme = DefaultJdeScheme();
    CodeTable table;
    AuxTable aux;
};

std::optional<Profile> ReadProfile(std::istream& table, std::istream* aux,
                                   std::istream* scheme, std::istream* custom,
                                   ImportReport* report = nullptr,
                                   const std::filesystem::path& cache = {});
std::optional<Profile> LoadProfile(const std::filesystem::path& table,
                                   const std::filesystem::path& aux,
                                   const std::filesystem::path& scheme);
}  // namespace douma::core
