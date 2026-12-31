#include "keyboard_state.h"

#include "core/alias_rule.h"
#include "core/shuangpin.h"

#include <utility>

namespace douma::windows::host {

bool KeyboardState::Reset() {
    deferred_shift = 0;
    sent_host.clear();
    bridge = false;
    if (raw.empty()) return false;
    raw.clear();
    field = 0;
    ++epoch;
    return true;
}

KeyDiff KeyboardState::SpellingDiff(const core::Scheme& scheme) {
    std::string target;
    if (!raw.empty()) {
        auto expansion = core::ExpandForFullPinyin(raw, core::AliasEngine(scheme), scheme.aux_enabled,
                                                  scheme.aux_base_len, scheme.initials_prefix,
                                                  scheme.single_letter_initials, scheme.mixed_pinyin);
        target = expansion.letters.empty() ? raw : std::move(expansion.letters);
    }
    std::size_t prefix = 0;
    while (prefix < sent_host.size() && prefix < target.size() &&
           sent_host[prefix] == target[prefix]) ++prefix;
    KeyDiff diff{sent_host.size() - prefix, target.substr(prefix)};
    sent_host = std::move(target);
    return diff;
}

char KeyboardState::TrackAlias(const core::Scheme& scheme) {
    const bool remap = scheme.alias_remap_input_keys && raw.size() % 2 == 0;
    const char mapped = remap ? core::AliasEngine(scheme).MapFullCode(raw).back() : raw.back();
    sent_host.push_back(mapped);
    return mapped;
}

}  // namespace douma::windows::host
