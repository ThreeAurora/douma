#include "core/profile_library.h"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <sstream>

using namespace douma::core;
namespace fs = std::filesystem;

#define CHECK(expr) do { if (!(expr)) { std::cerr << "Failed at " << __LINE__ << '\n'; std::exit(1); } } while (0)

int main() {
    const auto root = fs::temp_directory_path() /
        ("douma-library-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(root));
    ProfileLibrary library(root);
    auto load = [&] {
        return LoadActiveProfile(root / "code_table.txt", root / "aux1.tsv", root / "scheme.ini");
    };
    CHECK(SaveFileBytes(root / "code_table.txt", "ab 默认\n"));
    CHECK(library.Active() == "" && load()->table.Lookup("ab", 1).at(0) == "默认");
    ProfileFiles files{"ab 甲\nab 乙\n", "甲\ta\n", "preset=generic\n", "ab=2,𠮷\n"};
    auto bytes = files.Pack();
    auto copy = ProfileFiles::Import(bytes);
    CHECK(copy && copy->Pack() == bytes);
    CHECK(!ProfileFiles::Import(bytes + "x"));
    CHECK(!ProfileFiles::Import(bytes.substr(0, bytes.size() - 1)));
    CHECK(!ProfileFiles::Import("DOUMA/2\n"));
    CHECK(!ProfileFiles::Import("DOUMA/1\n\xff\xff\xff\xff"));
    CHECK(!library.Install("../outside", files));
    CHECK(!library.Install("a\\b", files));
    CHECK(!library.Install("", files));
    CHECK(!library.Install("broken", {"bad", {}, {}, {}}));
    CHECK(library.Install("新方案", *copy));
    CHECK(!library.Install("新方案", files));
    CHECK(library.Names() == std::vector<std::string>{"新方案"});
    CHECK(library.Select("新方案") && library.Active() == "新方案");
    CHECK(!library.Select("missing") && library.Active() == "新方案");
    CHECK(!library.Archive("新方案"));
    auto active = load();
    CHECK(active && active->scheme.name == "generic");
    CHECK(active->table.Lookup("ab", 3) == std::vector<std::string>({"甲", "𠮷", "乙"}));
    auto custom = library.Directory("新方案") / "custom_entries.txt";
    CHECK(SaveFileBytes(custom, "ab=1,乙\n-ab 甲\n"));
    CHECK(load()->table.Lookup("ab", 3) == std::vector<std::string>{"乙"});
    CHECK(library.Select("") && load()->table.Lookup("ab", 1).at(0) == "默认");
    CHECK(library.Archive("新方案") && library.Names().empty());
    CHECK(SaveFileBytes(root / "active.txt", "../bad"));
    CHECK(!library.Active() && !load());
    CHECK(library.Select(""));
    auto plain = ProfileFiles::Import("ab=1,原词\n");
    CHECK(plain && plain->Build()->scheme.name == "generic");
    CHECK(ProfileFiles::Import("ab 甲\n", true)->Build()->scheme.name == "jde");
    CHECK(fs::remove_all(root) > 0);
}
