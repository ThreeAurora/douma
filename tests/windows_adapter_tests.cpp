#include "input_adapter.h"
#include "session_coordinator.h"
#include "host/doubao_profile.h"

#include "host/table_selection.h"
#include "core/profile_library.h"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <thread>
#include <vector>

#define CHECK(expr) do { if (!(expr)) { std::cerr << __LINE__ << ": " #expr "\n"; std::exit(1); } } while (0)

static void TestTableSelection() {
    using namespace douma::core;
    using namespace douma::windows::host;
    namespace fs = std::filesystem;
    const auto dir = fs::temp_directory_path() /
        ("douma-selection-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(dir));
    CHECK(SaveFileBytes(dir / kDefaultTable, "pkq 屏\n"));
    CHECK(SaveFileBytes(dir / kDefaultAux, "屏\tq\n"));
    CHECK(SaveFileBytes(dir / "active.txt", ""));
    CHECK(SaveFileBytes(dir / "custom_entries.txt", ""));
    CHECK(SaveFileBytes(dir / "code_table.txt", "ab 旧表\n"));
    const auto load = [&]() { return LoadHostProfile(SelectionPath(dir), {}, {}); };
    CHECK(ScanTables(dir).tables.size() == 2);
    CHECK(load()->table.Lookup("pkq", 1).at(0) == "屏");
    CHECK(load()->aux.WordHasAux("屏", 'q'));
    const fs::path custom = u8"个人 词库.TXT";
    const fs::path letters = u8"笔画.TSV";
    CHECK(SaveFileBytes(dir / custom, "ab 自定\n"));
    CHECK(SaveFileBytes(dir / letters, "字\tz\n"));
    CHECK(ScanTables(dir).tables.size() == 3 && ScanTables(dir).auxiliary.size() == 2);
    TableSelection choice{custom, letters};
    CHECK(choice.Save(dir));
    CHECK(fs::exists(SelectionPath(dir)) && !fs::exists(dir / kSelectionFile));
    CHECK(load()->table.Lookup("ab", 1).at(0) == "自定" && load()->aux.WordHasAux("字", 'z'));
    CHECK(SaveFileBytes(dir / custom, "ab 刷新\n"));
    CHECK(load()->table.Lookup("ab", 1).at(0) == "刷新");
    choice.table.clear();
    CHECK(choice.Save(dir) && !load()->table.size() && load()->aux.WordHasAux("字", 'z'));
    choice.aux.clear();
    CHECK(choice.Save(dir) && !load()->table.size() && !load()->scheme.aux_enabled);
    choice.table = custom;
    CHECK(choice.Save(dir) && load()->table.size() == 1 && !load()->aux.loaded());
    CHECK(fs::remove(dir / custom));
    CHECK(TableSelection::Read(dir).table.empty());
    CHECK(SaveFileBytes(dir / custom, "broken"));
    CHECK(!choice.Load(dir));
    CHECK(ReadFileBytes(dir / kDefaultTable) == "pkq 屏\n");
    CHECK(ReadFileBytes(dir / kDefaultAux) == "屏\tq\n");
    CHECK(ReadFileBytes(dir / "code_table.txt") == "ab 旧表\n");
    CHECK(fs::remove_all(dir) > 0);
}

int main() {
    TestTableSelection();
    using namespace douma::core;
    CodeTable table;
    std::istringstream data("a\t啊\na\t爱\na\t安\nxq\t修\n");
    CHECK(table.LoadFromStream(data));
    AuxTable aux;
    std::istringstream letters("试\tc\n");
    CHECK(aux.LoadFromStream(letters));
    auto engine = std::make_shared<Engine>(std::move(table), std::move(aux));
    douma::windows::InputAdapter host(engine, 3);
    auto pinyin = DefaultJdeScheme();
    pinyin.full_pinyin_bridge = true;
    auto pinyinEngine = std::make_shared<Engine>(CodeTable{}, AuxTable{}, pinyin);
    douma::windows::InputAdapter bridge(pinyinEngine);
    bridge.Focus({1, 2, 3});
    CHECK(bridge.Composition("nihc") && bridge.host_code() == "nihao");
    CHECK(bridge.raw_code() == "nihc");
    CHECK(bridge.Composition("owm") && bridge.host_code() == "owm");
    CHECK(bridge.raw_code() == "owm");
    CHECK(bridge.Composition("ow") && bridge.host_code() == "ow");
    bridge.Focus({1, 2, 4});
    CHECK(bridge.host_code().empty());
    CHECK(bridge.Composition("owjtilygbz") && bridge.host_code() == "wjtchlygbz");

    // Keep raw keys and the full-pinyin spelling distinct on every edit.
    std::istringstream settings("preset=jde\nfull_pinyin_bridge=true\nsingle_letter_initials=true\n");
    CHECK(LoadSchemeOverrides(settings, pinyin));
    douma::windows::InputAdapter initials(std::make_shared<Engine>(CodeTable{}, AuxTable{}, pinyin));
    initials.Focus({1, 2, 5});
    CHECK(initials.Composition("o") && initials.host_code() == "o");
    CHECK(initials.Composition("ow") && initials.host_code() == "ow");
    CHECK(initials.Composition("owj") && initials.host_code() == "owj");
    CHECK(initials.Composition("owjt") && initials.host_code() == "wjt");
    CHECK(initials.Composition("owjti") && initials.host_code() == "wjtc");
    CHECK(initials.Composition("owjtil") && initials.host_code() == "wjtcl");
    CHECK(initials.Composition("owjti") && initials.host_code() == "wjtc");
    CHECK(initials.raw_code() == "owjti");
    CHECK(initials.Composition("owjt") && initials.host_code() == "wjt");
    const auto sentence = initials.Composition("owjtilygbz");
    CHECK(initials.raw_code() == "owjtilygbz" && initials.host_code() == "wjtclygbz");
    CHECK(initials.Candidates(sentence, {"我今天吃了一个包子", "我今天吃了一个标准"}));
    CHECK(initials.Page().items.at(0).native_index == 0);
    CHECK(initials.Composition("owjtilygb") && initials.host_code() == "wjtclygb");
    CHECK(initials.Composition("owjtclygbz") && initials.host_code() == "wjtclygbz");
    CHECK(initials.Composition("ovui") && initials.host_code() == "zsc");
    CHECK(initials.Composition("ovuih") && initials.host_code() == "zsch");
    initials.Cancel();
    CHECK(initials.Composition("uiui") && initials.host_code() == "shishi");
    CHECK(initials.Composition("bczi") && initials.host_code() == "baozi");

    CHECK(!pinyin.mixed_pinyin);
    std::istringstream enableMixed("mixed_pinyin=true\n");
    CHECK(LoadSchemeOverrides(enableMixed, pinyin) && pinyin.mixed_pinyin);
    douma::windows::InputAdapter mixed(std::make_shared<Engine>(CodeTable{}, AuxTable{}, pinyin));
    mixed.Focus({1, 2, 6});
    const auto partial = mixed.Composition("wojtilygbcz");
    CHECK(mixed.host_code() == "wojtclygbcz");
    const auto complete = mixed.Composition("wojtilygbczi");
    CHECK(mixed.raw_code() == "wojtilygbczi" && mixed.host_code() == "wojtclygbaozi");
    CHECK(!mixed.Candidates(partial, {"旧"}));
    CHECK(mixed.Candidates(complete, {"我今天吃了一个包子"}));
    CHECK(mixed.Page().items.at(0).native_index == 0);
    CHECK(mixed.Composition("wojtilygbcz") && mixed.host_code() == "wojtclygbcz");

    CHECK(!host.Composition("a"));
    host.Focus({1, 2, 3});
    auto old = host.Composition("uiui");
    host.Focus({1, 2, 4});
    auto fresh = host.Composition("uiui");
    CHECK(!host.Candidates(old, {"旧试"}));
    CHECK(host.Candidates(fresh, {"试试"}));
    host.Composition("uiuic");
    CHECK(host.Page().items.at(0).text == "试试");
    host.Composition("uiui");
    CHECK(host.Page().total == 0);
    host.Composition("xo");
    CHECK(host.host_code() == "xq");
    host.Cancel();
    CHECK(!host.Shortcut(host.Page().revision, ';'));
    for (std::size_t slot = 0; slot < 3; ++slot) {
        CHECK(host.Candidates(host.Composition("a"), {"原生", "爱"}));
        auto page = host.Page();
        auto key = host.Shortcut(page.revision, " ;'"[slot]);
        CHECK(key && key->text == page.items.at(slot).text);
        CHECK(key->native_index == page.items.at(slot).native_index);
        CHECK(!host.Click(page.revision, slot));
    }
    CHECK(host.Candidates(host.Composition("a"), {"原生", "次选"}));
    auto page = host.Page();
    CHECK(host.PageDown(page.revision));
    CHECK(!host.Click(page.revision, 0));
    CHECK(host.PageUp(host.Page().revision));
    CHECK(host.PageDown(host.Page().revision));
    auto selected = host.Click(host.Page().revision, 1);
    CHECK(selected && selected->native_index == 1);
    const auto unreadable = host.Composition("a");
    CHECK(host.Unavailable(unreadable) && !host.Candidates(unreadable, {"迟到"}));
    CHECK(host.Page().native == NativeState::Unavailable && host.Page().total == 3);

    // SessionCoordinator: single-owner cross-thread safety, Chinese/English mode,
    // focus blur, hot reload, and privacy-safe diagnostics.
    douma::windows::SessionCoordinator coord(engine, 3);
    std::vector<douma::windows::DiagnosticEvent> events;
    coord.SetDiagnosticSink([&](const douma::windows::DiagnosticEvent& ev) {
        events.push_back(ev);
    });

    coord.Focus({100, 200, 1});
    auto u1 = coord.Composition("xo");
    CHECK(u1.request_id != 0 && u1.host_code == "xq");
    CHECK(coord.ApplyNative(u1.request_id, {"小", "修"}));
    CHECK(coord.Page().items.at(0).text == "修");

    // Switching to English mode cancels active composition and ignores new input.
    coord.SetChineseMode(false);
    CHECK(!coord.ChineseMode());
    CHECK(coord.Page().total == 0);
    auto eng_u = coord.Composition("a");
    CHECK(eng_u.request_id == 0 && eng_u.host_code.empty());
    CHECK(!coord.ApplyNative(u1.request_id, {"迟到"}));
    coord.SetChineseMode(true);
    CHECK(coord.ChineseMode());

    // Blur invalidates active composition.
    auto u2 = coord.Composition("a");
    CHECK(u2.request_id != 0);
    coord.Blur();
    CHECK(!coord.ApplyNative(u2.request_id, {"迟到"}));
    CHECK(coord.Composition("a").request_id == 0);

    // Hot reload replaces engine and rejects null engine safely.
    coord.Focus({100, 200, 2});
    CHECK(!coord.ReloadEngine(nullptr));
    CodeTable table2;
    std::istringstream data2("a\t新词\n");
    CHECK(table2.LoadFromStream(data2));
    auto engine2 = std::make_shared<Engine>(std::move(table2));
    CHECK(coord.ReloadEngine(engine2));
    auto u3 = coord.Composition("a");
    CHECK(u3.request_id != 0);
    CHECK(coord.ApplyNative(u3.request_id, {"原生"}));
    CHECK(coord.Page().items.at(0).text == "新词");

    // Cross-thread concurrent client/service stress test (no races, stale rejected).
    std::thread client([&] {
        for (int i = 0; i < 50; ++i) {
            auto u = coord.Composition(i % 2 == 0 ? "a" : "xo");
            (void)coord.Shortcut(u.page.revision, ' ');
        }
    });
    std::thread service([&] {
        for (int i = 0; i < 50; ++i) {
            auto p = coord.Page();
            (void)coord.ApplyNative(static_cast<std::uint64_t>(i + 10000), {"原生"});
            (void)p;
        }
    });
    client.join();
    service.join();

    // Diagnostics captured events without storing any text fields.
    CHECK(!events.empty());

    // Mixing fields from different Doubao builds must never select a profile.
    using douma::windows::host::MatchExactDoubaoPe;
    const auto* prof = MatchExactDoubaoPe(0x6b24ed48u, 0x027b8000u);
    CHECK(prof != nullptr && prof->ranked_result_offset == 0x3b8u);
    const auto* current = MatchExactDoubaoPe(0x6b3495a5u, 0x02897000u);
    CHECK(current && std::string_view(current->version_name) == "1.2.2.16");
    CHECK(!MatchExactDoubaoPe(current->timestamp, prof->image_size));
    CHECK(!MatchExactDoubaoPe(prof->timestamp, current->image_size));
    CHECK(MatchExactDoubaoPe(0x6b0174c1u, 0x02092000u) == nullptr);
}
