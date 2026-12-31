#pragma once

#include "core/engine.h"

#include <array>

namespace douma::windows::host {

struct AuxCache {
    std::uint64_t epoch = 0;
    std::string code;
    std::vector<std::string> words;

    std::vector<std::string> Update(std::uint64_t session, const std::string& raw,
                                    const std::vector<std::string>& native,
                                    const core::Scheme& scheme);
};

// Returns the syllable template index, or no template for an empty snapshot.
std::optional<std::size_t> ClassifyNative(core::Snapshot& snapshot, bool aux_mode,
                                          std::size_t single_char_code_len);

inline constexpr std::size_t kMaxRanked = 512;
inline constexpr std::size_t kNativeWindow = 32;
using NativeOrder = std::array<std::size_t, kNativeWindow>;

std::optional<std::size_t> ReadCount(std::size_t total);
void LimitInsertions(core::InsertionPlan& plan, std::size_t total);
std::optional<NativeOrder> ReorderIndices(const std::vector<core::Choice>& choices,
                                          std::size_t read_count);

// For a short one-key prefix, detach promoted native matches so Doubao shows
// badged phrases first while rotating those host objects to the tail.
std::size_t DetachOneKeyPrefix(std::vector<core::Choice>& choices,
                               std::size_t raw_len,
                               std::size_t insert_index,
                               std::size_t plan_count,
                               std::size_t page_size);

}  // namespace douma::windows::host
