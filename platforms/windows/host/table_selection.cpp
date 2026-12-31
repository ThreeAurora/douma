#include "table_selection.h"
#include "core/profile_library.h"

#include <algorithm>
#include <cctype>

namespace douma::windows::host {
namespace fs = std::filesystem;
namespace {
constexpr std::string_view header = "Douma/1\n";

std::string Utf8(const fs::path& file) {
    const auto bytes = file.generic_u8string();
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

bool Regular(const fs::path& file) {
    std::error_code ec;
    return fs::is_regular_file(fs::symlink_status(file, ec));
}

// Resolve persisted names only against files offered by the picker.
fs::path Resolve(const std::vector<fs::path>& files, std::string_view name) {
    for (const auto& file : files) {
        if (Utf8(file) == name) return file;
    }
    return {};
}

void AppendLegacyProfiles(const fs::path& dir, TableFiles& files) {
    std::error_code ec;
    // Keep previously imported profiles available without moving their files.
    const core::ProfileLibrary legacy(dir);
    for (const auto& name : legacy.Names()) {
        const auto folder = legacy.Directory(name).lexically_relative(dir);
        if (Regular(dir / folder / "code_table.txt")) files.tables.push_back(folder / "code_table.txt");
        const auto aux = folder / "aux1.tsv";
        if (Regular(dir / aux) && fs::file_size(dir / aux, ec) > 0 && !ec) files.auxiliary.push_back(aux);
    }
}

TableSelection ReadSelection(const fs::path& dir, const TableFiles* files) {
    const auto saved = core::ReadFileBytes(SelectionPath(dir));
    if (!saved || !saved->starts_with(header)) return {};
    std::string_view names(*saved);
    names.remove_prefix(header.size());
    const auto split = names.find('\n');
    if (split == names.npos) return {};
    TableFiles scanned;
    if (!files) {
        scanned = ScanTables(dir);
        files = &scanned;
    }
    return {Resolve(files->tables, names.substr(0, split)),
            Resolve(files->auxiliary, names.substr(split + 1))};
}
}  // namespace

TableFiles ScanTables(const fs::path& dir) {
    TableFiles files;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!Regular(it->path())) continue;
        const auto file = it->path().filename();
        auto name = Utf8(file);
        std::transform(name.begin(), name.end(), name.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        if (name == "active.txt" || name == "custom_entries.txt") continue;
        if (name.ends_with(".txt")) files.tables.push_back(file);
        if (name.ends_with(".tsv")) files.auxiliary.push_back(file);
    }
    std::sort(files.tables.begin(), files.tables.end());
    std::sort(files.auxiliary.begin(), files.auxiliary.end());

    AppendLegacyProfiles(dir, files);
    return files;
}

TableSelection TableSelection::Read(const fs::path& dir) {
    return ReadSelection(dir, nullptr);
}

TableSelection TableSelection::Read(const fs::path& dir, const TableFiles& files) {
    return ReadSelection(dir, &files);
}

bool TableSelection::Save(const fs::path& dir) const {
    const auto marker = SelectionPath(dir);
    std::error_code ec;
    if (fs::exists(marker, ec)) {
        const auto old = core::ReadFileBytes(marker);
        if (!old || !old->starts_with(header)) return false;
    }
    return !ec && core::SaveFileBytes(marker, std::string(header) + Utf8(table) + "\n" + Utf8(aux));
}

std::optional<core::Profile> TableSelection::Load(const fs::path& dir) const {
    core::Profile profile;
    if (!table.empty()) {
        const auto base = dir / table;
        if (!Regular(base)) return std::nullopt;
        auto next = core::LoadProfile(base, {}, base.parent_path() / "scheme.ini");
        if (!next) return std::nullopt;
        profile = std::move(*next);
    } else {
        profile.scheme = core::GenericTableScheme();
    }
    if (!aux.empty()) {
        if (!Regular(dir / aux) || !profile.aux.Load(dir / aux) || !profile.aux.size())
            return std::nullopt;
    }
    profile.scheme.aux_enabled = !aux.empty();
    return profile;
}

std::optional<core::Profile> LoadHostProfile(const fs::path& table, const fs::path& aux,
                                             const fs::path& scheme) {
    // The tray and the candidate service share one immutable settings path.
    // The command-line host can still specify individual dictionary paths.
    if (table.filename() != kSelectionFile) return core::LoadActiveProfile(table, aux, scheme);
    const auto dir = table.parent_path().parent_path();
    return TableSelection::Read(dir).Load(dir);
}
}  // namespace douma::windows::host
