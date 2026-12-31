#pragma once

#include "core/scheme.h"

#include <string>
#include <string_view>
#include <vector>

namespace douma::core {

// Map the second key of a 2-key syllable pair; returns `second` if no rule matches.
char MapPairSecond(const Scheme& scheme, char first, char second);

// Map all complete 2-key pairs in `code` when code length is in [min_len, max_len].
// Trailing odd letter (e.g. 5th/7th key) is preserved unchanged.
std::string MapFullCode(const Scheme& scheme, std::string_view code);

// Generate original code followed by all derived alias combinations within [min_len, max_len].
// If only_if_mapped is true, skip allocating the singleton on an unchanged code.
std::vector<std::string> ExpandVariants(const Scheme& scheme, std::string_view code,
                                        bool only_if_mapped = false);

}  // namespace douma::core
