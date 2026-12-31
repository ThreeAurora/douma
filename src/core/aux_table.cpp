#include "core/aux_table.h"

#include "common/utf8.h"
#include "common/unicode.h"

#include <fstream>

namespace douma::core {

bool AuxTable::LoadFromStream(std::istream& input) {
    std::unordered_map<char32_t, std::string> loaded;
    std::string line;
    bool first = true;
    while (std::getline(input, line)) {
        if (!common::ValidUtf8(line)) return false;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (first) {
            first = false;
            common::StripUtf8Bom(line);
            if (line.starts_with("char\t")) {
                continue;
            }
        }
        const auto tab = line.find('\t');
        if (tab == std::string::npos || tab == 0) {
            continue;
        }
        const auto cps = common::DecodeUtf8Codepoints(std::string_view(line).substr(0, tab));
        if (!cps.empty()) {
            loaded[cps[0]] = line.substr(tab + 1);
        }
    }
    if (input.bad()) {
        return false;
    }
    map_ = std::move(loaded);
    loaded_ = true;
    return true;
}

bool AuxTable::Load(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return input && LoadFromStream(input);
}

bool AuxTable::WordHasAux(std::string_view utf8_word, char aux) const {
    if (!loaded_ || utf8_word.empty()) {
        return false;
    }
    bool found = false;
    common::VisitUtf8(utf8_word, [&](char32_t cp) {
        const auto it = map_.find(cp);
        found = it != map_.end() && it->second.find(aux) != std::string::npos;
        return !found;
    });
    return found;
}

}  // namespace douma::core
