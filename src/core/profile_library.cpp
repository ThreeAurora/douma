#include "core/profile_library.h"
#include "common/unicode.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <sstream>

namespace douma::core {
namespace fs = std::filesystem;
namespace {
constexpr std::string_view magic = "DOUMA/1\n";
constexpr std::size_t max_bytes = 128u << 20;

fs::path Stage(const fs::path& parent) {
    return parent / ("stage-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
}
}  // namespace

std::optional<Profile> ProfileFiles::Build(ImportReport* report, const fs::path& cache) const {
    std::istringstream base(table), letters(aux), scheme(rules), entries(custom);
    return ReadProfile(base, &letters, &scheme, &entries, report, cache);
}

std::string ProfileFiles::Pack() const {
    std::string data(magic);
    for (auto* field : {&table, &aux, &rules, &custom}) {
        if (data.size() + field->size() + 4 > max_bytes) return {};
        for (int shift = 0; shift < 32; shift += 8)
            data.push_back(static_cast<char>(field->size() >> shift));
        data += *field;
    }
    return data;
}

std::optional<ProfileFiles> ProfileFiles::Import(std::string data, bool jde) {
    if (data.empty() || data.size() > max_bytes) return std::nullopt;
    if (!data.starts_with("DOUMA/"))
        return ProfileFiles{std::move(data), {}, jde ? "preset=jde\n" : "preset=generic\n", {}};
    if (!data.starts_with(magic)) return std::nullopt;
    std::size_t pos = magic.size();
    ProfileFiles files;
    for (auto* field : {&files.table, &files.aux, &files.rules, &files.custom}) {
        if (data.size() - pos < 4) return std::nullopt;
        std::size_t length = 0;
        for (int shift = 0; shift < 32; shift += 8)
            length |= std::size_t(static_cast<unsigned char>(data[pos++])) << shift;
        if (length > data.size() - pos) return std::nullopt;
        field->assign(data, pos, length);
        pos += length;
    }
    if (pos != data.size()) return std::nullopt;
    return files;
}

std::optional<std::string> ReadFileBytes(const fs::path& path) {
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec || size > max_bytes) return std::nullopt;
    std::string bytes(size, '\0');
    std::ifstream input(path, std::ios::binary);
    if (!input.read(bytes.data(), size) || input.peek() != EOF || input.bad()) return std::nullopt;
    return bytes;
}

bool SaveFileBytes(const fs::path& path, std::string_view bytes) {
    if (bytes.size() > max_bytes) return false;
    std::error_code ec;
    if (!path.parent_path().empty()) fs::create_directories(path.parent_path(), ec);
    if (ec) return false;
    const auto stage = Stage(path.parent_path());
    if (!fs::create_directory(stage, ec)) return false;
    const auto temp = stage / "data";
    std::ofstream out(temp, std::ios::binary);
    out.write(bytes.data(), bytes.size());
    out.close();
    if (out) fs::rename(temp, path, ec);
    const bool ok = out && !ec;
    if (!ok) fs::remove(temp, ec);
    fs::remove(stage, ec);
    return ok;
}

std::optional<Profile> LoadActiveProfile(const fs::path& table, const fs::path& aux,
                                         const fs::path& scheme) {
    if (table.filename() != "code_table.txt") return LoadProfile(table, aux, scheme);
    ProfileLibrary library(table.parent_path());
    auto name = library.Active();
    if (!name) return std::nullopt;
    if (name->empty()) return LoadProfile(table, aux, scheme);
    auto dir = library.Directory(*name);
    return LoadProfile(dir / "code_table.txt", dir / "aux1.tsv", dir / "scheme.ini");
}

bool ProfileLibrary::ValidName(std::string_view name) {
    return !name.empty() && name.size() <= 96 && common::ValidUtf8(name) &&
           name.front() != ' ' && name.back() != ' ' &&
           name.find_first_of("./\\:*?\"<>|") == name.npos &&
           std::none_of(name.begin(), name.end(), [](unsigned char c) { return c < 32; });
}

fs::path ProfileLibrary::Directory(std::string_view name) const {
    if (name.empty()) return root_;
    if (!ValidName(name)) return {};
    std::u8string leaf = u8"p-";
    for (unsigned char byte : name) leaf.push_back(static_cast<char8_t>(byte));
    return root_ / "profiles" / leaf;
}

std::optional<std::string> ProfileLibrary::Active() const {
    const auto marker = root_ / "active.txt";
    std::error_code ec;
    if (!fs::exists(marker, ec) && !ec) return std::string{};
    if (fs::file_size(marker, ec) > 96 || ec) return std::nullopt;
    auto name = ReadFileBytes(marker);
    if (!name || (!name->empty() && !ValidName(*name))) return std::nullopt;
    return name;
}

std::vector<std::string> ProfileLibrary::Names() const {
    std::vector<std::string> result;
    std::error_code ec;
    for (fs::directory_iterator it(root_ / "profiles", ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_directory(ec) || it->is_symlink(ec)) continue;
        const auto utf8 = it->path().filename().u8string();
        std::string name(reinterpret_cast<const char*>(utf8.data()), utf8.size());
        if (name.starts_with("p-") && ValidName(name.substr(2))) result.push_back(name.substr(2));
    }
    std::sort(result.begin(), result.end());
    return result;
}

bool ProfileLibrary::Install(std::string_view name, const ProfileFiles& files) const {
    if (!ValidName(name) || !files.Build()) return false;
    const auto dir = Directory(name);
    std::error_code ec;
    fs::create_directories(dir.parent_path(), ec);
    if (ec || fs::exists(dir, ec) || ec) return false;
    const auto stage = Stage(dir.parent_path());
    if (!fs::create_directory(stage, ec)) return false;
    if (SaveFileBytes(stage / "code_table.txt", files.table) &&
        SaveFileBytes(stage / "aux1.tsv", files.aux) &&
        SaveFileBytes(stage / "scheme.ini", files.rules) &&
        SaveFileBytes(stage / "custom_entries.txt", files.custom)) {
        fs::rename(stage, dir, ec);
        if (!ec) return true;
    }
    fs::remove_all(stage, ec);
    return false;
}

bool ProfileLibrary::Select(std::string_view name) const {
    if (!name.empty()) {
        if (!ValidName(name)) return false;
        const auto dir = Directory(name);
        std::error_code ec;
        if (fs::is_symlink(dir, ec) || ec ||
            !LoadProfile(dir / "code_table.txt", dir / "aux1.tsv", dir / "scheme.ini"))
            return false;
    }
    return SaveFileBytes(root_ / "active.txt", name);
}

bool ProfileLibrary::Archive(std::string_view name) const {
    auto current = Active();
    if (!current || !ValidName(name) || *current == name) return false;
    std::error_code ec;
    const auto dir = Directory(name);
    if (!current->empty() && fs::equivalent(Directory(*current), dir, ec)) return false;
    if (fs::is_symlink(dir, ec) || ec) return false;
    auto archive = root_ / "archive";
    fs::create_directories(archive, ec);
    if (ec) return false;
    auto target = archive / dir.filename();
    if (fs::exists(target, ec)) {
        target += "-";
        target += Stage({}).filename();
    }
    fs::rename(dir, target, ec);
    return !ec;
}
}  // namespace douma::core
