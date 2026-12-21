#pragma once

#include "core/code_table.h"
#include "core/engine.h"
#include "core/scheme.h"
#include "core/session.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace douma::android {

struct NativeCandidateInput {
    std::string text;
    core::NativeKind kind = core::NativeKind::Plain;
    // True if this entry was already injected by Douma/module rather than native Doubao.
    bool from_module = false;
};

using ImportSummary = core::ImportReport;

// Android host adapter wrapping douma::core::Engine and InputSession.
// Strips module-injected entries before feeding native snapshots to core,
// preserves original native slot indices, and supports live table import.
class AndroidAdapter {
public:
    explicit AndroidAdapter(std::shared_ptr<const core::Engine> engine,
                            std::size_t page_size = 9,
                            bool single_char = false);

    // Build a new Engine from UTF-8 or BOM-marked UTF-16 table data (auto-detects Rime/Shouxin/Baidu/Sogou/TSV),
    // optional aux1.tsv text, and optional scheme.ini overrides.
    static std::shared_ptr<const core::Engine> BuildEngineFromText(
        const std::string& table_utf8,
        const std::string& aux_utf8,
        const std::string& scheme_ini_utf8,
        ImportSummary* report_out = nullptr,
        const std::string& custom = {},
        const std::filesystem::path& cache = {});

    // Replace active engine atomically and reset current composition.
    bool ReloadEngine(std::shared_ptr<const core::Engine> engine);

    void SetSingleCharMode(bool single_char);
    bool SingleCharMode() const { return single_char_; }

    // Normalize Android composition text (lowercase, strip spaces/apostrophes) and begin/update.
    std::uint64_t UpdateComposition(const std::string& raw_or_comp);
    void Reset();

    const std::string& raw_code() const { return session_->raw(); }
    const std::string& host_code() const { return session_->host(); }

    // Apply native candidate snapshot from Doubao Android, filtering out any
    // entries marked from_module while preserving original native list indices.
    bool ApplyNativeSnapshot(std::uint64_t request_id,
                             const std::vector<NativeCandidateInput>& snapshot);
    bool NativeUnavailable(std::uint64_t request_id);

    core::CandidatePage Page(std::size_t window = 0) const;
    bool GoToPage(std::uint64_t revision, std::size_t page);
    std::optional<core::Choice> SelectSlot(std::uint64_t revision, std::size_t slot);
    // Touch 2/3 overlay key selection (index 0=1st/Space, 1=2nd, 2=3rd).
    std::optional<core::Choice> SelectOverlayKey(std::uint64_t revision, std::size_t key_1based);

    // Map a returned Choice's native_index back to the original unfiltered Android list index.
    std::optional<std::size_t> OriginalNativeIndex(const core::Choice& choice) const;

private:
    static std::string NormalizeCode(const std::string& input);

    std::shared_ptr<const core::Engine> engine_;
    std::size_t page_size_;
    bool single_char_;
    std::unique_ptr<core::InputSession> session_;
    std::vector<std::size_t> filtered_to_original_index_;
};

}  // namespace douma::android
