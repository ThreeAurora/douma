#pragma once

#include "core/scheme.h"

#include <cstdint>
#include <string>

namespace douma::windows::host {

inline constexpr std::uintptr_t kDoumaSyntheticTag = 0x444D4131;

// Windows virtual-key values, independent of the SDK.
namespace vk {
inline constexpr std::uint16_t Back = 0x08, Tab = 0x09, Enter = 0x0d, Shift = 0x10,
    Caps = 0x14, PageUp = 0x21, Down = 0x28, LeftShift = 0xa0,
    RightShift = 0xa1, Semicolon = 0xba, Plus = 0xbb, Minus = 0xbd, Quote = 0xde;
}

struct KeyEvent {
    std::uint16_t key;
    bool down;
    bool up;
    std::uintptr_t tag = 0;
    std::uint16_t scan = 0;
    bool extended = false;
};

struct Modifiers {
    bool shortcut = false;  // Ctrl, Alt or Win
    bool shift = false;
    bool caps = false;
};

struct KeyDiff {
    std::size_t backspaces = 0;
    std::string letters;
};

struct KeyboardState {
    std::string raw;
    std::string sent_host;
    bool bridge = false;
    std::uint64_t epoch = 1;
    std::uintptr_t field = 0;
    std::uint16_t deferred_shift = 0;
    bool shift_down = false;
    bool shift_chord = false;

    bool Reset();
    KeyDiff SpellingDiff(const core::Scheme& scheme);
    char TrackAlias(const core::Scheme& scheme);

    // Read focus and IME status lazily. In particular, do not query the IME on
    // every letter or sample modifiers before a failed replay falls through.
    template<class Host>
    bool Handle(KeyEvent event, const core::Scheme& scheme, bool full_pinyin, Host& host) {
        if (event.tag == kDoumaSyntheticTag) return false;
        const auto key = event.key;
        const bool side_shift = key == vk::LeftShift || key == vk::RightShift;
        auto active = [&] {
            return !raw.empty() && field && field == host.Focus() && host.ComposingEpoch() == epoch;
        };
        auto reset = [&] {
            if (Reset()) host.PublishRaw();
        };
        auto commit = [&](std::uint16_t end_key) {
            const auto target = field;
            const auto spelling = raw;
            host.ClearPending();
            reset();
            return host.CommitRaw(target, spelling, end_key);
        };

        if (!deferred_shift) {
            if (event.down && side_shift && !shift_down && raw != sent_host &&
                active() && host.IsForegroundChineseIme()) {
                deferred_shift = key;
                return true;
            }
        } else if (key == deferred_shift || event.down) {
            if (key == deferred_shift && event.down) return true;
            const auto shift = deferred_shift;
            deferred_shift = 0;
            if (!event.down) {
                if (!active() || !host.IsForegroundChineseIme()) {
                    reset();
                    return true;
                }
                if (commit(shift)) return true;
            } else {
                const auto target = field;
                reset();
                if (target == host.Focus() && host.ReplayShift(shift, event)) return true;
            }
        }

        if (side_shift || key == vk::Shift) {
            if (event.down && !shift_down) {
                shift_down = true;
                shift_chord = false;
            } else if (event.up) {
                if (shift_down && !shift_chord) reset();
                shift_down = shift_chord = false;
            }
            return false;
        }
        if (!event.down) return false;
        if (shift_down) shift_chord = true;
        const auto mods = host.ReadModifiers();
        if (!raw.empty() && !active()) reset();
        if (mods.shortcut || key == vk::Caps) {
            reset();
        } else if (key >= 'A' && key <= 'Z') {
            if (mods.shift || mods.caps || raw.size() >= 32) {
                reset();  // Never replace a longer composition with a truncated prefix.
                return false;
            }
            const char ch = static_cast<char>('a' + key - 'A');
            const bool first = raw.empty();
            if (first) {
                // Several IMEs share the same layout. Pass the first key verbatim.
                if (!host.IsForegroundChineseIme()) return false;
                field = host.Focus();
                bridge = full_pinyin;
                sent_host.assign(1, ch);
            }
            raw.push_back(ch);
            host.PublishRaw();
            if (first) return false;
            if (bridge) {
                host.Enqueue(SpellingDiff(scheme));
                return true;
            }
            const char mapped = TrackAlias(scheme);
            if (mapped != ch && mapped >= 'a' && mapped <= 'z') {
                host.Enqueue({0, std::string(1, mapped)});
                return true;
            }
        } else if (key == vk::Enter && !mods.shift && raw != sent_host &&
                   active() && host.IsForegroundChineseIme()) {
            return commit(key);
        } else if (key == vk::Back) {
            if (raw.empty()) return false;
            raw.pop_back();
            if (!bridge) sent_host.pop_back();
            if (raw.empty()) ++epoch;
            host.PublishRaw();
            if (bridge) {
                host.Enqueue(SpellingDiff(scheme));
                if (raw.empty()) bridge = false;
                return true;
            }
        } else if (scheme.enable_semicolon_apostrophe && !mods.shift &&
                   (key == vk::Semicolon || key == vk::Quote) && active()) {
            reset();
            host.Enqueue({0, key == vk::Semicolon ? "2" : "3"});
            return true;
        } else if (scheme.tab_page_down && !mods.shift && key == vk::Tab && active()) {
            host.Enqueue({0, "="});
            return true;
        } else if (key == vk::Plus || key == vk::Minus ||
                   (key >= vk::PageUp && key <= vk::Down)) {
            if (!active()) reset();
        } else {
            reset();
        }
        return false;
    }
};

}  // namespace douma::windows::host
