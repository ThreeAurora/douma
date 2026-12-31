#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace douma::windows::host {

struct DoubaoProfile {
    const char* version_name = "";
    std::uint32_t timestamp = 0;
    std::uint32_t image_size = 0;

    // 5-byte `call rel32` instruction inside Engine::UpdateResult
    // right after ApplyPinDeleteToResult and right before copying ranked_result
    // into the visible candidate page buffer.
    std::uint32_t hook_call_rva = 0;
    std::array<std::uint8_t, 5> expected_call_bytes{};
    std::uint32_t original_callee_rva = 0;

    // Native helper RVAs verified statically against ImeService.exe.
    std::uint32_t insert_candidate_rva = 0;
    std::uint32_t candidate_count_rva = 0;
    std::uint32_t assign_wide_rva = 0;
    std::uint32_t clone_syllables_rva = 0;
    std::uint32_t make_phrase_rva = 0;

    // Struct offsets verified statically:
    // Engine + ranked_result_offset == RankedResult*
    // RankedResult + 0x08 == Candidate** begin, + 0x10 == Candidate** end
    std::uint32_t ranked_result_offset = 0;

    // Candidate text layout:
    // if (*(uint32_t*)(cand + cand_long_len_offset) > 0):
    //   wchar_t* = *(wchar_t**)(cand + cand_long_ptr_offset), len = long_len
    // else:
    //   len = *(uint64_t*)(cand + cand_short_len_offset), wchar_t* = cand + cand_short_buf_offset
    std::uint32_t cand_short_len_offset = 0;
    std::uint32_t cand_short_buf_offset = 0;
    std::uint32_t cand_long_ptr_offset = 0;
    std::uint32_t cand_long_len_offset = 0;
};

inline constexpr DoubaoProfile ProfileV12015() {
    DoubaoProfile p;
    p.version_name = "1.2.0.15";
    p.timestamp = 0x6b24ed48u;
    p.image_size = 0x027b8000u;

    // Engine::UpdateResult @ 0x8c01a0 -> 0x8c14e7: e8 e4 53 45 00 (call 0xd168d0)
    p.hook_call_rva = 0x008c14e7u;
    p.expected_call_bytes = {0xe8u, 0xe4u, 0x53u, 0x45u, 0x00u};
    p.original_callee_rva = 0x00d168d0u;

    p.insert_candidate_rva = 0x00d15c70u;
    p.candidate_count_rva = 0x00d15bd0u;
    p.assign_wide_rva = 0x00750090u;
    p.clone_syllables_rva = 0x009d86b0u;
    p.make_phrase_rva = 0x009dde20u;

    p.ranked_result_offset = 0x3b8u;
    p.cand_short_len_offset = 0x90u;
    p.cand_short_buf_offset = 0x98u;
    p.cand_long_ptr_offset = 0x198u;
    p.cand_long_len_offset = 0x24cu;
    return p;
}

inline constexpr DoubaoProfile ProfileV12216() {
    // Same ranked list and candidate text layout, different 1.2.2.16 functions.
    auto p = ProfileV12015();
    p.version_name = "1.2.2.16";
    p.timestamp = 0x6b3495a5u;
    p.image_size = 0x02897000u;
    p.hook_call_rva = 0x00902037u;
    p.expected_call_bytes = {0xe8u, 0x44u, 0x0bu, 0x22u, 0x00u};
    p.original_callee_rva = 0x00b22b80u;
    p.insert_candidate_rva = 0x00b21f20u;
    p.candidate_count_rva = 0x00b21e80u;
    p.assign_wide_rva = 0x007504e0u;
    p.clone_syllables_rva = 0x00a31460u;
    p.make_phrase_rva = 0x00a36d50u;
    return p;
}

inline const DoubaoProfile* MatchExactDoubaoPe(std::uint32_t timestamp, std::uint32_t image_size) {
    static constexpr std::array profiles{ProfileV12015(), ProfileV12216()};
    for (const auto& profile : profiles) {
        if (timestamp == profile.timestamp && image_size == profile.image_size) return &profile;
    }
    return nullptr;
}

}  // namespace douma::windows::host
