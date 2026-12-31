#include "core/session.h"

#include <cstdlib>
#include <iostream>
#include <sstream>

using namespace douma::core;
#define CHECK(expr) do { if (!(expr)) { std::cerr << __LINE__ << ": " #expr "\n"; std::exit(1); } } while (0)

static std::shared_ptr<const Engine> Fixture(Scheme scheme = DefaultJdeScheme()) {
    std::ostringstream data;
    for (const char* symbol : {"①","②","③","④","⑤","⑥","⑦","⑧","⑨","⑩"})
        data << "ofyu\t" << symbol << '\n';
    for (int i = 0; i < 16; ++i)
        data << "uiui\t普通" << i << "\ntest\t多字" << i << '\n';
    data << "test\t𠮷\nuiui\t试\nuiui\t试试看\nuiui\t试试\n"
            "aniw\t①\naniw\t案\nxq\t修\nxq\t简词\n"
            "ou\t偶\novu\t短码\nouui\t欧式\novuim\t自定义\nobxq\t别名\n";
    CodeTable table;
    std::istringstream words(data.str());
    CHECK(table.LoadFromStream(words));
    AuxTable aux;
    std::istringstream letters("试\tc\n事\tc\n");
    CHECK(aux.LoadFromStream(letters));
    return std::make_shared<Engine>(std::move(table), std::move(aux), std::move(scheme));
}

static void TestPages() {
    InputSession s(Fixture(), 4);
    CHECK(s.ApplyNative(s.Begin("ofyu"), {"原生", "次选"}));
    auto p = s.Page();
    CHECK(p.total == 12 && p.items.size() == 4);
    CHECK(p.items[0].text == "①" && p.items[3].native_index == 0);
    CHECK(!s.GoTo(p.revision, 3));
    CHECK(s.GoTo(p.revision, 2));
    CHECK(!s.Select(p.revision, 0));
    p = s.Page();
    CHECK(p.number == 2 && p.items[1].text == "⑨" && p.items[2].text == "⑩");
    CHECK(!s.Select(p.revision, 4));
    auto chosen = s.Select(p.revision, SelectionKey::Third);
    CHECK(chosen && chosen->text == "⑩" && !chosen->native_index);
    CHECK(!s.Select(p.revision, 2) && s.raw().empty() && s.Page().total == 0);
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(s.ApplyNative(s.Begin("aniw"), {"按我", "安慰", "案"}));
        auto click = s.Select(s.Page().revision, i);
        CHECK(s.ApplyNative(s.Begin("aniw"), {"按我", "安慰", "案"}));
        auto key = s.Select(s.Page().revision, static_cast<SelectionKey>(i));
        CHECK(click && key && click->text == key->text && click->native_index == key->native_index);
    }
    const auto request = s.Begin("zzzz");
    CHECK(s.ApplyNative(request, {"重", "重"}));
    CHECK(!s.Select(s.Page().revision, SelectionKey::Third));
    CHECK(s.Select(s.Page().revision, SelectionKey::Second)->native_index == 1);
}

static void TestSessions() {
    auto engine = Fixture();
    InputSession s(engine, 2), other(engine);
    auto old = s.Begin("uiui");
    CHECK(!other.ApplyNative(old, {"串词"}));
    auto refresh = s.RequestNative();
    CHECK(!s.ApplyNative(old, {"过期"}));
    CHECK(s.ApplyNative(refresh, {"时事", "事", "事事事", "试试"}));
    CHECK(!s.ApplyNative(refresh, {"重复"}));
    auto five = s.Append('c');
    auto p = s.Page();
    CHECK(p.total == 2 && p.items[0].text == "试试" && p.items[1].text == "时事");
    CHECK(!p.items[1].native_index);
    auto back = s.Backspace();
    CHECK(s.raw() == "uiui" && !s.ApplyNative(five, {"旧"}));
    CHECK(!s.Select(p.revision, 0));
    CHECK(s.ApplyNative(back, {"新事"}));
    s.Append('c');
    CHECK(s.Page().items.at(1).text == "新事");
    s.Reset();
    CHECK(!s.ApplyNative(back, {"旧"}));
    s.Begin("uiuic");
    CHECK(s.Page().total == 1);
    auto previous = s.Begin("uiui");
    auto current = s.Begin("uiui");
    CHECK(!s.ApplyNative(previous, {"旧事"}));
    auto before = s.Page().revision;
    CHECK(s.ApplyNative(current, {"新事"}) && !s.Select(before, 0));
    s.Begin("xo");
    CHECK(s.raw() == "xo" && s.host() == "xq" && s.Page().items.at(0).text == "修");
    s.Backspace();
    CHECK(s.raw() == "x" && s.host() == "x");
    CHECK(!s.Backspace() && s.host().empty() && !s.Page().revision);
    InputSession single(engine, 2, true);
    CHECK(single.ApplyNative(single.Begin("test"), {"原生"}));
    CHECK(single.Page().total == 2 && single.Page().items.at(1).text == "𠮷");
    auto scheme = DefaultJdeScheme();
    scheme.full_pinyin_bridge = true;
    InputSession bridge(Fixture(scheme));
    bridge.Begin("uiui");
    CHECK(bridge.raw() == "uiui" && bridge.host() == "shishi");
}

static void TestPinyinInput() {
    InputSession normal(Fixture());
    normal.Begin("ovui");
    CHECK(normal.raw() == "ovui" && normal.host() == "ovui");
    normal.Begin("obxo");
    CHECK(normal.Page().items.at(0).text == "别名");

    auto scheme = DefaultJdeScheme();
    scheme.full_pinyin_bridge = true;
    InputSession bridge(Fixture(scheme));
    bridge.Begin("bczi");
    CHECK(bridge.raw() == "bczi" && bridge.host() == "baozi");
    bridge.Begin("obz");
    CHECK(bridge.raw() == "obz" && bridge.host() == "obz");
    bridge.Begin("obxo");
    CHECK(bridge.host() == "bxo" && bridge.Page().items.empty());
    const auto one = bridge.Begin("ou");
    CHECK(bridge.host() == "ou");
    CHECK(bridge.ApplyNative(one, {"欧"}) && bridge.Page().items.at(0).text == "偶");
    const auto two = bridge.Begin("osh");
    CHECK(bridge.host() == "osh" && bridge.raw() == "osh");
    CHECK(!bridge.ApplyNative(one, {"旧"}) && bridge.ApplyNative(two, {"新"}));
    const auto singleO = bridge.Begin("o");
    CHECK(bridge.raw() == "o" && bridge.host() == "o");
    const auto doubleO = bridge.Append('o');
    CHECK(bridge.raw() == "oo" && bridge.host() == "oo");
    CHECK(!bridge.ApplyNative(singleO, {"旧"}) && bridge.ApplyNative(doubleO, {"喔"}));
    bridge.Backspace();
    CHECK(bridge.raw() == "o" && bridge.host() == "o");
    const auto stale = bridge.Append('v');
    CHECK(bridge.raw() == "ov" && bridge.host() == "ov");
    bridge.Append('u');
    const auto current = bridge.Append('i');
    CHECK(bridge.raw() == "ovui" && bridge.host() == "zhshch");
    CHECK(!bridge.ApplyNative(stale, {"旧结果"}));
    CHECK(bridge.ApplyNative(current, {"这是车"}));
    const auto five = bridge.Append('m');
    CHECK(bridge.raw() == "ovuim" && bridge.host() == "zhshchm");
    CHECK(bridge.Page().items.at(0).text == "自定义");
    CHECK(bridge.ApplyNative(five, {"整句首选", "自定义"}));
    CHECK(bridge.Page().items.at(0).native_index == 0);
    CHECK(bridge.Page().items.at(1).native_index == 1);
    bridge.Backspace();
    CHECK(!bridge.ApplyNative(five, {"过期"}) && bridge.host() == "zhshch");
    bridge.Backspace();
    CHECK(bridge.host() == "ovu" && bridge.Page().items.at(0).text == "短码");
    bridge.Backspace();
    bridge.Backspace();
    CHECK(bridge.raw() == "o" && bridge.host() == "o");
    CHECK(!bridge.Backspace() && bridge.raw().empty() && bridge.host().empty());

    bridge.Begin("ouui");
    CHECK(bridge.Page().items.at(0).text == "欧式" && bridge.host() == "shshch");
    bridge.Begin("ofyu");
    CHECK(bridge.Page().items.at(0).text == "①");
    const auto selected = bridge.Select(bridge.Page().revision, 0);
    CHECK(selected && selected->text == "①");
    CHECK(bridge.raw().empty() && bridge.host().empty());
    bridge.Begin("uiuic");
    CHECK(bridge.host() == "shishic" && bridge.Page().items.at(0).text == "试试");

    bridge.Begin("wjtilygbz");
    CHECK(bridge.host() == "wjtchlygbz");
    scheme.single_letter_initials = true;
    InputSession automatic(Fixture(scheme));
    automatic.Begin("wjtilyg");
    CHECK(automatic.host() == "wantilung");
    const auto old = automatic.Append('b');
    CHECK(automatic.host() == "wjtclygb");
    automatic.Append('z');
    CHECK(automatic.raw() == "wjtilygbz" && automatic.host() == "wjtclygbz");
    CHECK(!automatic.ApplyNative(old, {"迟到"}));
    automatic.Backspace();
    CHECK(automatic.host() == "wjtclygb");
    automatic.Backspace();
    CHECK(automatic.host() == "wantilung");
    automatic.Begin("wj");
    CHECK(automatic.host() == "wan");
    automatic.Begin("owj");
    CHECK(automatic.host() == "owj");
    automatic.Begin("uiuic");
    CHECK(automatic.host() == "shishic" && automatic.Page().items.at(0).text == "试试");
    scheme.single_letter_initials = false;

    std::istringstream alternate("initials_prefix=op\n");
    CHECK(LoadSchemeOverrides(alternate, scheme));
    InputSession twoKeys(Fixture(scheme));
    twoKeys.Begin("ouui");
    CHECK(twoKeys.host() == "oushi");
    twoKeys.Begin("opvui");
    CHECK(twoKeys.raw() == "opvui" && twoKeys.host() == "zhshch");
    twoKeys.Begin("opv");
    CHECK(twoKeys.host() == "zh");
    twoKeys.Backspace();
    CHECK(twoKeys.host() == "op");
    twoKeys.Backspace();
    CHECK(twoKeys.host() == "o");
}

static void TestNativeState() {
    InputSession s(Fixture(), 4);
    const auto request = s.Begin("aniw");
    auto p = s.Page();
    CHECK(p.native == NativeState::Pending && p.items.at(0).yield_native);
    CHECK(s.NativeUnavailable(request) && !s.ApplyNative(request, {"迟到"}));
    CHECK(s.Page().native == NativeState::Unavailable && s.Page().revision == p.revision);
    const auto yielded = s.Select(p.revision, 0);
    CHECK(yielded && yielded->yield_native && !yielded->native_index && s.raw().empty());

    CHECK(s.ApplyNative(s.Begin("aniw"), {}));
    CHECK(s.Page().native == NativeState::Ready && !s.Page().items.at(0).yield_native);

    CHECK(s.ApplyNative(s.Begin("aniw"), {"按我", "安慰"}));
    p = s.Page();
    const auto refresh = s.RequestNative();
    CHECK(s.Page().native == NativeState::Pending && s.Page().revision == p.revision);
    CHECK(!s.Select(p.revision, 0));
    CHECK(s.ApplyNative(refresh, {"按我", "安慰"}) && s.Page().revision == p.revision);
    CHECK(s.Select(p.revision, 0)->native_index == 0);

    CHECK(s.ApplyNative(s.Begin("ofyu"), {"原生"}));
    CHECK(s.GoTo(s.Page().revision, 1));
    p = s.Page();
    CHECK(s.ApplyNative(s.RequestNative(), {"原生"}));
    CHECK(s.Page().revision == p.revision && s.Page().number == 1);
    CHECK(s.ApplyNative(s.RequestNative(), {"新原生"}));
    CHECK(s.Page().revision != p.revision && s.Page().number == 0 && !s.Select(p.revision, 0));

    CHECK(s.ApplyNative(s.Begin("aniw"), {"按我", "案"},
                        {NativeKind::Plain, NativeKind::Action, NativeKind::Action}));
    p = s.Page();
    CHECK(p.items.size() == 3 && p.items[1].text == "案" && !p.items[1].native_index);
    CHECK(p.items[2].native_index == 1);
}

static void TestImport() {
    CodeTable table;
    std::istringstream phrases("[分组]\nANIW=2,案\naniw=0,①\naniw,1=安,好\naniw=x,坏\na=1,$date\n");
    auto report = table.Import(phrases);
    CHECK(report.accepted == 3 && report.skipped == 2);
    CHECK(table.Lookup("aniw", 3) == (std::vector<std::string>{"①","安,好","案"}));
    std::istringstream bad("a,not-a-rank=0\n");
    CHECK(!table.Import(bad).accepted && table.size() == 3);
    std::istringstream rime("---\nname: test\n...\n𠮷\tJi ' A\t1\n吉\tjia\t100\n");
    CHECK(table.Import(rime).accepted == 2);
    CHECK(table.Lookup("jia", 2).at(0) == "𠮷");
    std::istringstream plain("a\t甲\t2\na\t乙\t3\n");
    CHECK(table.Import(plain).accepted == 2 && table.Lookup("a", 1).at(0) == "乙");
}

int main() {
    TestPages();
    TestSessions();
    TestPinyinInput();
    TestNativeState();
    TestImport();
}
