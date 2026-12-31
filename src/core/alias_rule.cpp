#include "core/alias_rule.h"

#include <algorithm>
#include <utility>

namespace douma::core {

char MapPairSecond(const Scheme& scheme, char first, char second) {
    for (const auto& rule : scheme.pair_aliases) {
        if (rule.first == first && rule.from == second) {
            return rule.to;
        }
    }
    return second;
}

std::string MapFullCode(const Scheme& scheme, std::string_view code) {
    std::string mapped(code);
    if (scheme.pair_aliases.empty() || code.size() < scheme.alias_min_len ||
        code.size() > scheme.alias_max_len) {
        return mapped;
    }
    const std::size_t paired_length = code.size() - (code.size() % 2);
    for (std::size_t offset = 0; offset + 1 < paired_length; offset += 2) {
        mapped[offset + 1] = MapPairSecond(scheme, mapped[offset], mapped[offset + 1]);
    }
    return mapped;
}

std::vector<std::string> ExpandVariants(const Scheme& scheme, std::string_view code,
                                        bool only_if_mapped) {
    if (code.empty()) {
        return {};
    }
    std::vector<std::string> variants;
    if (!only_if_mapped) variants.emplace_back(code);
    if (scheme.pair_aliases.empty() || code.size() < scheme.alias_min_len ||
        code.size() > scheme.alias_max_len) {
        return variants;
    }
    const std::size_t paired_length = code.size() - (code.size() % 2);
    for (std::size_t offset = 0; offset + 1 < paired_length; offset += 2) {
        const char mapped = MapPairSecond(scheme, code[offset], code[offset + 1]);
        if (mapped == code[offset + 1]) {
            continue;
        }
        if (variants.empty()) variants.emplace_back(code);
        const std::size_t count = variants.size();
        for (std::size_t index = 0; index < count; ++index) {
            std::string variant = variants[index];
            variant[offset + 1] = mapped;
            if (std::find(variants.begin(), variants.end(), variant) == variants.end()) {
                variants.push_back(std::move(variant));
            }
        }
    }
    return variants;
}

}  // namespace douma::core
