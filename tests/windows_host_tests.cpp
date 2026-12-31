#include "host/hook_logic.h"
#include "host/keyboard_state.h"

#include <cstdlib>
#include <iostream>
#include <utility>

using namespace douma::core;
using namespace douma::windows::host;

namespace {
void Check(bool ok, int line) {
    if (!ok) {
        std::cerr << "Failed at line " << line << '\n';
        std::exit(1);
    }
}
#define CHECK(expr) Check((expr), __LINE__)

struct Host {
    KeyboardState state;
    Scheme scheme = DefaultJdeScheme();
    bool bridge = false;
    bool chinese = true;
    bool send_ok = true;
    std::uintptr_t focus = 7;
    std::uint64_t confirmed = 0;
    Modifiers mods;
    std::vector<KeyDiff> queue;
    std::vector<KeyboardState> published;
    std::string committed;
    std::uint16_t end_key = 0;
    std::uint16_t replay_shift = 0;
    KeyEvent replay{};

    std::uintptr_t Focus() const { return focus; }
    std::uint64_t ComposingEpoch() const { return confirmed; }
    bool IsForegroundChineseIme() const { return chinese; }
    Modifiers ReadModifiers() const { return mods; }
    void PublishRaw() { published.push_back(state); }
    void Enqueue(KeyDiff diff) { queue.push_back(std::move(diff)); }
    void ClearPending() { queue.clear(); }
    bool CommitRaw(std::uintptr_t field, const std::string& raw, std::uint16_t key) {
        CHECK(field == focus && queue.empty() && state.raw.empty());
        committed = raw;
        end_key = key;
        return send_ok;
    }
    bool ReplayShift(std::uint16_t shift, KeyEvent event) {
        replay_shift = shift;
        replay = event;
        return send_ok;
    }

    bool Key(std::uint16_t key, bool down = true) {
        return state.Handle({key, down, !down}, scheme, bridge, *this);
    }
    void First(char key) {
        CHECK(!Key(key));
        CHECK(state.field == focus && state.raw.size() == 1 && state.sent_host == state.raw);
        confirmed = state.epoch;
    }
    void Alias() {
        First('X');
        CHECK(Key('O'));
        CHECK(state.raw == "xo" && state.sent_host == "xq");
        CHECK(queue.size() == 1 && queue.back().letters == "q");
    }
};

void ShiftAndEnter() {
    Host plain;
    plain.First('X');
    CHECK(!plain.Key(vk::LeftShift) && !plain.Key(vk::LeftShift));
    CHECK(!plain.Key(vk::LeftShift, false));
    CHECK(plain.state.raw.empty() && plain.committed.empty() && !plain.state.shift_down);

    Host tap;
    tap.Alias();
    CHECK(!tap.Key(vk::Back));
    CHECK(tap.state.raw == "x" && tap.state.sent_host == "x");
    CHECK(tap.Key('O'));
    CHECK(tap.Key(vk::RightShift) && tap.Key(vk::RightShift));
    CHECK(!tap.Key('O', false) && tap.committed.empty());
    CHECK(!tap.state.Handle({'Q', true, false, kDoumaSyntheticTag}, tap.scheme, false, tap));
    CHECK(tap.state.deferred_shift == vk::RightShift && !tap.replay_shift);
    CHECK(tap.Key(vk::RightShift, false));
    CHECK(tap.end_key == vk::RightShift && tap.committed == "xo" && tap.state.epoch == 2);
    CHECK(!tap.Key(vk::RightShift, false));

    Host enter;
    enter.Alias();
    CHECK(!enter.state.Handle({vk::Enter, true, false, kDoumaSyntheticTag}, enter.scheme, false, enter));
    CHECK(enter.state.raw == "xo" && enter.committed.empty());
    CHECK(enter.Key(vk::Enter));
    CHECK(enter.committed == "xo" && enter.end_key == vk::Enter);

    Host stale;
    stale.Alias();
    ++stale.confirmed;
    CHECK(!stale.Key(vk::Enter) && stale.state.raw.empty() && stale.committed.empty());

    Host chord;
    chord.Alias();
    CHECK(chord.Key(vk::LeftShift));
    CHECK(chord.state.Handle({'A', true, false, 0, 30, true}, chord.scheme, false, chord));
    CHECK(chord.replay_shift == vk::LeftShift && chord.replay.key == 'A');
    CHECK(chord.replay.scan == 30 && chord.replay.extended);
    CHECK(chord.state.raw.empty() && !chord.Key('A', false) && !chord.Key(vk::LeftShift, false));

    Host failed;
    failed.Alias();
    failed.send_ok = false;
    CHECK(failed.Key(vk::LeftShift));
    failed.mods.shift = true;
    CHECK(!failed.Key('A') && failed.state.raw.empty() && failed.replay_shift);

    Host lost;
    lost.Alias();
    CHECK(lost.Key(vk::LeftShift));
    ++lost.focus;
    CHECK(lost.Key(vk::LeftShift, false));
    CHECK(lost.committed.empty() && lost.state.raw.empty() && !lost.state.deferred_shift);
    lost.queue.clear();
    lost.Alias();
    CHECK(lost.Key(vk::LeftShift));
    CHECK(lost.state.Reset());  // foreground hook before physical release
    CHECK(!lost.Key(vk::LeftShift, false) && lost.committed.empty());
}

void BridgeAndConfirmation() {
    Host h;
    h.bridge = true;
    h.chinese = false;
    CHECK(!h.Key('U') && h.published.empty());
    h.chinese = true;
    CHECK(!h.Key('U') && !h.Key('I'));  // no Doubao acknowledgement
    CHECK(h.state.raw == "i" && h.state.epoch == 2 && h.queue.empty());
    CHECK(h.published.size() == 3 && h.published[1].raw.empty());
    h.confirmed = h.state.epoch;
    ++h.focus;
    h.First('U');
    CHECK(h.state.epoch == 3 && h.Key('I'));
    CHECK(h.state.sent_host == "shi");
    CHECK(h.queue.back().backspaces == 1 && h.queue.back().letters == "shi");
    CHECK(h.Key(vk::Back));
    CHECK(h.state.sent_host == "sh" && h.queue.back().backspaces == 1 && h.queue.back().letters.empty());
    CHECK(h.Key(vk::Back));
    CHECK(h.queue.back().backspaces == 2 && h.queue.back().letters.empty());
    CHECK(h.published.back().bridge && !h.state.bridge && h.state.epoch == 4);
    CHECK(!h.Key(vk::Back));
    h.First('U');
    CHECK(h.Key('I') && h.Key(vk::Enter));
    CHECK(h.committed == "ui" && h.end_key == vk::Enter);

    Host limit;
    limit.First('A');
    for (int i = 1; i < 32; ++i) CHECK(!limit.Key('A'));
    CHECK(limit.state.raw.size() == 32);
    CHECK(!limit.Key('B') && limit.state.raw.empty() && limit.state.sent_host.empty());
    CHECK(limit.state.epoch == 2 && !limit.state.field);
}

void Shortcuts() {
    Host h;
    h.First('A');
    CHECK(h.Key(vk::Tab) && h.queue.back().letters == "=" && h.state.raw == "a");
    CHECK(!h.Key(vk::Minus) && h.state.raw == "a");
    CHECK(h.Key(vk::Semicolon) && h.queue.back().letters == "2" && h.state.raw.empty());
    h.First('B');
    CHECK(h.Key(vk::Quote) && h.queue.back().letters == "3" && h.state.raw.empty());
    h.scheme.tab_page_down = h.scheme.enable_semicolon_apostrophe = false;
    h.First('A');
    CHECK(!h.Key(vk::Tab) && h.state.raw.empty());
    h.First('B');
    CHECK(!h.Key(vk::Quote) && h.queue.size() == 3);
}

void NativeClassification() {
    for (auto code : {"pkq", "isih"}) {
        Snapshot s{code, {"平", "", "时事", "试试", "是"}};
        CHECK(ClassifyNative(s, false, 4) == 2);
        CHECK(s.kinds[0] == NativeKind::Partial && s.kinds[4] == NativeKind::Partial);
        CHECK(s.kinds[1] == NativeKind::Plain && s.kinds[2] == NativeKind::Plain);
        s.words.front() = "三个字";
        CHECK(ClassifyNative(s, false, 4) == 0);
    }
    Snapshot s{"uiuis", {"时事", "时", "试试"}};
    CHECK(ClassifyNative(s, true, 4) == 0);
    CHECK(s.kinds == std::vector<NativeKind>(3, NativeKind::Partial));
    CHECK(ClassifyNative(s, false, 4) == 0 && s.kinds.empty());
    CHECK(ClassifyNative(s, false, 5) == 0 && s.kinds[1] == NativeKind::Partial);
    s.words.clear();
    CHECK(!ClassifyNative(s, false, 4));

    AuxCache cache;
    auto scheme = DefaultJdeScheme();
    const std::vector<std::string> words{"时事", "试试"};
    CHECK(cache.Update(1, "uiui", words, scheme).empty());
    CHECK(cache.Update(1, "isiha", {}, scheme).empty());
    CHECK(cache.Update(1, "uiuis", {}, scheme) == words);
    CHECK(cache.Update(1, "uiui", {"实时"}, scheme).empty());
    CHECK(cache.Update(1, "uiuis", {}, scheme).at(0) == "实时");
    CHECK(cache.Update(2, "uiuis", {}, scheme).empty());
    CHECK(cache.code.empty() && cache.words.empty());
    CHECK(cache.Update(1, "uiuis", {}, scheme).empty());
}

void Capacity() {
    CHECK(!ReadCount(513) && ReadCount(512) == 32);
    CHECK(ReadCount(31) == 31 && ReadCount(32) == 32 && ReadCount(33) == 32);
    InsertionPlan plan;
    plan.items.resize(513);
    LimitInsertions(plan, 0);
    CHECK(plan.items.size() == 512);
    LimitInsertions(plan, 511);
    CHECK(plan.items.size() == 1);
    LimitInsertions(plan, 512);
    CHECK(plan.items.empty());
    std::vector<Choice> choices{{"插入", std::nullopt}};
    for (int i = 31; i >= 0; --i) choices.push_back({"原生", i});
    auto order = ReorderIndices(choices, 32);
    CHECK(order && order->front() == 31 && order->back() == 0);
    choices.push_back({"多余", 0});
    CHECK(!ReorderIndices(choices, 32));
    choices.pop_back();
    choices.back().native_index = 32;
    CHECK(!ReorderIndices(choices, 32));
    choices.pop_back();
    CHECK(!ReorderIndices(choices, 32));
}

void OneKeyBadgePrefix() {
    // v1.2.0: one-key short prefix detaches promoted native items for badged phrase insertion.
    std::vector<Choice> choices{{"三", 2}, {"时", std::nullopt}, {"送", 0}, {"四", 1}};
    CHECK(DetachOneKeyPrefix(choices, 1, 0, 3, 9) == 2);
    CHECK(!choices[0].native_index && !choices[1].native_index && !choices[2].native_index);
    CHECK(choices[3].native_index == 1);

    // Non-one-key, yielded native #1, or full-page prefix must not detach.
    std::vector<Choice> keep{{"三", 0}, {"时", 1}};
    CHECK(DetachOneKeyPrefix(keep, 2, 0, 2, 9) == 0 && keep[0].native_index == 0);
    CHECK(DetachOneKeyPrefix(keep, 1, 1, 2, 9) == 0 && keep[0].native_index == 0);
    CHECK(DetachOneKeyPrefix(keep, 1, 0, 9, 9) == 0 && keep[0].native_index == 0);
}
}  // namespace

int main() {
    ShiftAndEnter();
    BridgeAndConfirmation();
    Shortcuts();
    NativeClassification();
    Capacity();
    OneKeyBadgePrefix();
    return 0;
}
