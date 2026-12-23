#include "core/shuangpin.h"

#include "core/shuangpin_table.h"

#include <cstring>

namespace douma::core {
namespace {

bool LookupTable(const char* key, const char** syllable) {
    int low = 0;
    int high = static_cast<int>(kShuangpinTableSize) - 1;
    while (low <= high) {
        const int mid = low + (high - low) / 2;
        const int cmp = std::strcmp(kShuangpinTable[mid].key, key);
        if (cmp == 0) {
            *syllable = kShuangpinTable[mid].syllable;
            return true;
        }
        if (cmp < 0) {
            low = mid + 1;
        } else {
            high = mid - 1;
        }
    }
    return false;
}

void AppendSyllable(std::string& out, std::string_view piece) {
    if (!out.empty()) {
        out.push_back('\'');
    }
    out.append(piece.data(), piece.size());
}

std::string DecodeInitials(std::string_view keys, bool single_letter = false) {
    std::string initials;
    for (const char key : keys) {
        auto initial = InitialForLetter(key);
        if (initial.empty()) return {};
        if (single_letter) initial.resize(1);
        AppendSyllable(initials, initial);
    }
    return initials;
}

std::string StripSeparators(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        if (c != '\'') {
            out.push_back(c);
        }
    }
    return out;
}

}  // namespace

std::string SyllableForPair(std::string_view pair) {
    if (pair.size() != 2) {
        return {};
    }
    const char key[3] = {pair[0], pair[1], '\0'};
    const char* syllable = nullptr;
    if (!LookupTable(key, &syllable)) {
        return {};
    }
    return syllable;
}

std::string InitialForLetter(char key) {
    switch (key) {
        case 'u': return "sh";
        case 'i': return "ch";
        case 'v': return "zh";
        default: break;
    }
    if (key >= 'a' && key <= 'z') {
        return std::string(1, key);
    }
    return {};
}

ShuangpinDecoded DecodeShuangpin(std::string_view keys) {
    ShuangpinDecoded result;
    if (keys.empty()) {
        return result;
    }

    // 1. Full double-pinyin decoding (pairs + optional trailing initial).
    {
        std::string full;
        bool ok = true;
        std::size_t i = 0;
        for (; i + 1 < keys.size(); i += 2) {
            const std::string syllable = SyllableForPair(keys.substr(i, 2));
            if (syllable.empty()) {
                ok = false;
                break;
            }
            AppendSyllable(full, syllable);
        }
        if (ok && i < keys.size()) {
            const std::string initial = InitialForLetter(keys[i]);
            if (initial.empty()) {
                ok = false;
            } else {
                AppendSyllable(full, initial);
            }
        }
        if (ok && !full.empty()) {
            result.full = std::move(full);
            result.full_ok = true;
        }
    }

    result.initials = DecodeInitials(keys);
    result.initials_ok = !result.initials.empty();
    return result;
}

PinyinExpansion ExpandForFullPinyin(std::string_view raw_keys,
                                    const AliasEngine& aliases,
                                    bool aux_enabled,
                                    std::size_t aux_base_len,
                                    std::string_view initials_prefix,
                                    bool single_letter_initials) {
    if (raw_keys.empty()) return {};

    // Handle the prefix before pair aliases. In a sentence, xo is x followed by o.
    if (HasInitialsPrefix(raw_keys, initials_prefix)) {
        const auto syllables = DecodeInitials(raw_keys.substr(initials_prefix.size()),
                                              single_letter_initials);
        if (syllables.empty()) return {};
        return {ExpansionMode::InitialsSentence, syllables, StripSeparators(syllables)};
    }

    const auto decoded = DecodeShuangpin(aliases.MapFullCode(raw_keys));
    // Keep completed syllables while the next pair is being typed. Disabling
    // the prefix restores the previous odd-length abbreviation rule.
    const bool auxiliary = aux_enabled && raw_keys.size() - 1 == aux_base_len;
    const bool legacy_shortcut = initials_prefix.empty() && raw_keys.size() >= 5 &&
                                 raw_keys.size() % 2 != 0 && !auxiliary;
    if (decoded.full_ok && !legacy_shortcut)
        return {ExpansionMode::FullSyllables, decoded.full, StripSeparators(decoded.full)};
    // Once a complete pair fails, adding another key cannot repair that
    // pair. Recompute from raw keys on every edit so backspace can repair it.
    // Preserve short codes, auxiliary filters and the legacy prefix-off mode.
    if (!initials_prefix.empty() && raw_keys.size() >= 6 && !auxiliary) {
        const auto initials = DecodeInitials(raw_keys, single_letter_initials);
        if (initials.empty()) return {};
        return {ExpansionMode::InitialsSentence, initials, StripSeparators(initials)};
    }
    if (decoded.initials_ok)
        return {ExpansionMode::InitialsSentence, decoded.initials, StripSeparators(decoded.initials)};
    return {};
}

}  // namespace douma::core
