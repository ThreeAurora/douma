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

// A pair like wj can mean either wan or w+j. Before the first broken
// pair, only join a vowel that cannot be a consonant initial. After the
// break, use two consecutive syllables as evidence that typing resumed
// in double pinyin. Never apply a pair alias to two separate initials.
PinyinExpansion DecodeMixed(std::string_view keys, const AliasEngine& aliases,
                            bool single_letter) {
    const bool map_pairs = keys.size() >= aliases.min_len() && keys.size() <= aliases.max_len();
    const auto pair_at = [&](std::size_t pos) -> std::string {
        if (pos + 1 >= keys.size()) return {};
        const char first = keys[pos], second = keys[pos + 1];
        const char pair[] = {first, map_pairs ? aliases.MapPairSecond(first, second) : second};
        return SyllableForPair(std::string_view(pair, 2));
    };
    std::size_t broken = 0;
    while (broken + 1 < keys.size() && !pair_at(broken).empty()) broken += 2;

    std::string spelling;
    bool joined = false;
    bool in_run = false;
    for (std::size_t pos = 0; pos < keys.size();) {
        const auto syllable = pair_at(pos);
        if (!syllable.empty()) {
            const bool vowel = std::string_view("aeo").find(keys[pos + 1]) != std::string_view::npos;
            in_run = pos > broken && (in_run || !pair_at(pos + 2).empty());
            if (vowel || in_run) {
                AppendSyllable(spelling, syllable);
                joined = true;
                pos += 2;
                continue;
            }
        }
        in_run = false;
        auto initial = InitialForLetter(keys[pos++]);
        if (initial.empty()) return {};
        if (single_letter) initial.resize(1);
        AppendSyllable(spelling, initial);
    }
    if (!joined) return {};
    return {ExpansionMode::MixedSentence, spelling, StripSeparators(spelling)};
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
                                    bool single_letter_initials,
                                    bool mixed_pinyin) {
    if (raw_keys.empty()) return {};

    // Handle the prefix before pair aliases. In a sentence, xo is x followed by o.
    if (HasInitialsPrefix(raw_keys, initials_prefix)) {
        const auto syllables = DecodeInitials(raw_keys.substr(initials_prefix.size()),
                                              single_letter_initials);
        if (syllables.empty()) return {};
        return {ExpansionMode::InitialsSentence, syllables, StripSeparators(syllables)};
    }

    // Each short code needs a distinct host query, including o -> oo.
    if (initials_prefix == "o" && raw_keys.front() == 'o') {
        if (raw_keys.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != std::string_view::npos) return {};
        return {ExpansionMode::Literal, std::string(raw_keys), std::string(raw_keys)};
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
        if (mixed_pinyin) {
            auto mixed = DecodeMixed(raw_keys, aliases, single_letter_initials);
            if (mixed.mode == ExpansionMode::MixedSentence) return mixed;
        }
        const auto initials = DecodeInitials(raw_keys, single_letter_initials);
        if (initials.empty()) return {};
        return {ExpansionMode::InitialsSentence, initials, StripSeparators(initials)};
    }
    if (decoded.initials_ok)
        return {ExpansionMode::InitialsSentence, decoded.initials, StripSeparators(decoded.initials)};
    return {};
}

}  // namespace douma::core
