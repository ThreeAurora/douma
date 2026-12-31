#pragma once

#include "core/alias_rule.h"

#include <cstddef>
#include <string>
#include <string_view>

namespace douma::core {

struct ShuangpinDecoded {
    // Full double-pinyin expansion, syllables joined by '\''.
    std::string full;
    // First-letter abbreviated-sentence expansion (u->sh, i->ch, v->zh), joined by '\''.
    std::string initials;
    bool full_ok = false;
    bool initials_ok = false;
};

enum class ExpansionMode {
    None,
    FullSyllables,     // Valid double-pinyin pairs -> full pinyin (e.g. uiui -> shishi, shui -> sangshi)
    MixedSentence,
    InitialsSentence,  // Abbreviated sentence initials (e.g. wjyglz -> wjyglz, vyuma -> zhyshma)
    Literal,           // Short o codes are passed through as typed.
};

struct PinyinExpansion {
    ExpansionMode mode = ExpansionMode::None;
    std::string syllables;  // Joined with '\'' for diagnostics/display
    std::string letters;    // Pure [a-z] letters sent to Doubao's full-pinyin engine
};

// Resolve a two-letter Xiaohe/JDE key to its full syllable (empty if invalid).
std::string SyllableForPair(std::string_view pair);

// Map a single Xiaohe key letter to its initial (u->sh, i->ch, v->zh).
std::string InitialForLetter(char key);

// Decode raw keys into both full-syllable and initials interpretations.
ShuangpinDecoded DecodeShuangpin(std::string_view keys);

// Reserve one- to three-key o codes for table shortcuts. The optional op
// prefix still accepts a single initial.
inline bool HasInitialsPrefix(std::string_view keys, std::string_view prefix) {
    const std::size_t min_initials = prefix == "o" ? 3 : 1;
    return !prefix.empty() && keys.starts_with(prefix) && keys.size() >= prefix.size() + min_initials;
}

// A fifth key can filter a four-key word or continue an explicit sentence.
// Lookup and selection must agree about which of those two actions it represents.
inline bool IsAuxiliaryQuery(std::string_view code, const Scheme& scheme, bool bridge) {
    return scheme.aux_enabled && !code.empty() && code.size() - 1 == scheme.aux_base_len &&
           !(bridge && HasInitialsPrefix(code, scheme.initials_prefix));
}

inline bool IsAuxiliaryQuery(std::string_view code, const Scheme& scheme) {
    return IsAuxiliaryQuery(code, scheme, scheme.full_pinyin_bridge);
}

// The returned spelling is for the query only. Keep raw_keys for display and lookup.
PinyinExpansion ExpandForFullPinyin(std::string_view raw_keys,
                                    const Scheme& scheme,
                                    bool aux_enabled = true,
                                    std::size_t aux_base_len = 4,
                                    std::string_view initials_prefix = "o",
                                    bool single_letter_initials = false,
                                    bool mixed_pinyin = false);

}  // namespace douma::core
