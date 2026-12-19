#include "android_adapter.h"

#include <sstream>
#include <stdexcept>
#include <utility>

namespace douma::android {

AndroidAdapter::AndroidAdapter(std::shared_ptr<const core::Engine> engine,
                               std::size_t page_size, bool single_char)
    : engine_(std::move(engine)),
      page_size_(page_size),
      single_char_(single_char) {
    if (!engine_) throw std::invalid_argument("AndroidAdapter requires an engine");
    session_ = std::make_unique<core::InputSession>(engine_, page_size_, single_char_);
}

std::shared_ptr<const core::Engine> AndroidAdapter::BuildEngineFromText(
    const std::string& table_utf8,
    const std::string& aux_utf8,
    const std::string& scheme_ini_utf8,
    ImportSummary* report_out) {
    core::CodeTable table;
    std::istringstream table_stream(table_utf8);
    const auto rep = table.Import(table_stream);
    if (report_out) {
        report_out->format = rep.format;
        report_out->accepted = rep.accepted;
        report_out->skipped = rep.skipped;
    }
    if (!rep.accepted) return nullptr;

    core::AuxTable aux;
    if (!aux_utf8.empty()) {
        std::istringstream aux_stream(aux_utf8);
        aux.LoadFromStream(aux_stream);
    }

    core::Scheme scheme = core::DefaultJdeScheme();
    if (!scheme_ini_utf8.empty()) {
        std::istringstream scheme_stream(scheme_ini_utf8);
        core::LoadSchemeOverrides(scheme_stream, scheme);
    }
    return std::make_shared<core::Engine>(std::move(table), std::move(aux), std::move(scheme));
}

bool AndroidAdapter::ReloadEngine(std::shared_ptr<const core::Engine> engine) {
    if (!engine) return false;
    engine_ = std::move(engine);
    filtered_to_original_index_.clear();
    session_ = std::make_unique<core::InputSession>(engine_, page_size_, single_char_);
    return true;
}

void AndroidAdapter::SetSingleCharMode(bool single_char) {
    if (single_char_ == single_char) return;
    single_char_ = single_char;
    filtered_to_original_index_.clear();
    session_ = std::make_unique<core::InputSession>(engine_, page_size_, single_char_);
}

std::string AndroidAdapter::NormalizeCode(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    for (unsigned char c : input) {
        if (c == ' ' || c == '\'') continue;
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else if (c >= 'a' && c <= 'z') {
            out.push_back(static_cast<char>(c));
        } else {
            return {};
        }
    }
    return out;
}

std::uint64_t AndroidAdapter::UpdateComposition(const std::string& raw_or_comp) {
    std::string raw = NormalizeCode(raw_or_comp);
    if (raw.empty()) {
        Reset();
        return 0;
    }
    const auto& prev = session_->raw();
    if (raw == prev) return session_->RequestNative();
    if (raw.size() == prev.size() + 1 && raw.compare(0, prev.size(), prev) == 0) {
        return session_->Append(raw.back());
    }
    if (prev.size() == raw.size() + 1 && prev.compare(0, raw.size(), raw) == 0) {
        return session_->Backspace();
    }
    return session_->Begin(std::move(raw));
}

void AndroidAdapter::Reset() {
    filtered_to_original_index_.clear();
    session_->Reset();
}

bool AndroidAdapter::ApplyNativeSnapshot(std::uint64_t request_id,
                                         const std::vector<NativeCandidateInput>& snapshot) {
    std::vector<std::string> words;
    std::vector<core::NativeKind> kinds;
    std::vector<std::size_t> orig_indices;
    words.reserve(snapshot.size());
    kinds.reserve(snapshot.size());
    orig_indices.reserve(snapshot.size());

    for (std::size_t i = 0; i < snapshot.size(); ++i) {
        if (snapshot[i].from_module) continue;
        words.push_back(snapshot[i].text);
        kinds.push_back(snapshot[i].kind);
        orig_indices.push_back(i);
    }

    if (!session_->ApplyNative(request_id, std::move(words), std::move(kinds))) {
        return false;
    }
    filtered_to_original_index_ = std::move(orig_indices);
    return true;
}

bool AndroidAdapter::NativeUnavailable(std::uint64_t request_id) {
    if (!session_->NativeUnavailable(request_id)) return false;
    filtered_to_original_index_.clear();
    return true;
}

core::CandidatePage AndroidAdapter::Page() const {
    return session_->Page();
}

bool AndroidAdapter::GoToPage(std::uint64_t revision, std::size_t page) {
    return session_->GoTo(revision, page);
}

std::optional<core::Choice> AndroidAdapter::SelectSlot(std::uint64_t revision, std::size_t slot) {
    return session_->Select(revision, slot);
}

std::optional<core::Choice> AndroidAdapter::SelectOverlayKey(std::uint64_t revision,
                                                             std::size_t key_1based) {
    if (key_1based == 1) return session_->Select(revision, core::SelectionKey::Space);
    if (key_1based == 2) return session_->Select(revision, core::SelectionKey::Second);
    if (key_1based == 3) return session_->Select(revision, core::SelectionKey::Third);
    return std::nullopt;
}

std::optional<std::size_t> AndroidAdapter::OriginalNativeIndex(const core::Choice& choice) const {
    if (!choice.native_index) return std::nullopt;
    const std::size_t idx = *choice.native_index;
    if (idx >= filtered_to_original_index_.size()) return std::nullopt;
    return filtered_to_original_index_[idx];
}

}  // namespace douma::android
