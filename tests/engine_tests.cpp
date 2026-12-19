#include "core/engine.h"

#include <cstdlib>
#include <iostream>
#include <sstream>

using namespace douma::core;

namespace {
void Check(bool ok, int line) {
    if (!ok) {
        std::cerr << "Failed at line " << line << '\n';
        std::exit(1);
    }
}
#define CHECK(expr) Check((expr), __LINE__)

Engine MakeEngine(Scheme scheme = DefaultJdeScheme()) {
    std::istringstream words("aniw\t①\naniw\t案\nofyu\t①\nofyu\t②\n"
                             "uiui\t试试\nuiui\t实时\ntest\t𠮷\ntest\t词组\n");
    CodeTable table;
    CHECK(table.LoadFromStream(words));
    std::istringstream letters("试\tc\n时\tr\n事\tc\n");
    AuxTable aux;
    CHECK(aux.LoadFromStream(letters));
    return Engine(std::move(table), std::move(aux), std::move(scheme));
}
}  // namespace

int main() {
    const auto engine = MakeEngine();
    Query q;
    q.current = {"aniw", {"按我", "安慰", "案"}};
    auto out = engine.Compose(q);
    CHECK(out.size() == 3);
    CHECK(out[0].native_index == 0 && out[0].text == "按我");
    CHECK(out[1].native_index == 2 && out[1].text == "案");
    CHECK(out[2].native_index == 1);
    q.current.words = {"案", "其他"};
    out = engine.Compose(q);
    CHECK(out.size() == 2 && out[0].native_index == 0);
    q.current.words.clear();
    out = engine.Compose(q);
    CHECK(out.size() == 2 && out[0].text == "①" && !out[1].native_index);
    q.current = {"ofyu", {"符号"}};
    out = engine.Compose(q);
    CHECK(out.size() == 3 && out[0].text == "①" && out[1].text == "②");
    q.current = {"uiuic", {"原生"}};
    q.aux_base = {"uiui", {"时事", "试试"}};
    out = engine.Compose(q);
    CHECK(out.size() == 3 && out[0].text == "试试" && out[1].text == "时事");
    CHECK(!out[1].native_index && out[2].native_index == 0);
    q.aux_base.code = "abcd";
    out = engine.Compose(q);
    CHECK(out.size() == 2 && out[1].native_index == 0);
    q.current = {"test", {"原生"}};
    q.single_char_mode = true;
    out = engine.Compose(q);
    CHECK(out.size() == 2 && out[0].native_index == 0 && out[1].text == "𠮷");
    q.current = {"", {"重", "重"}};
    out = engine.Compose(q);
    CHECK(out.size() == 2 && out[0].native_index == 0 && out[1].native_index == 1);
    q.single_char_mode = false;
    q.current = {"aniw", {"原生"}};
    out = MakeEngine(GenericTableScheme()).Compose(q);
    CHECK(out.size() == 3 && out[0].text == "①" && out[2].native_index == 0);

    // An unknown native list never turns the placeholder into committable text.
    q = Query{};
    for (const auto state : {NativeState::Pending, NativeState::Unavailable}) {
        q.current = {"aniw", {"不应使用"}, state};
        out = engine.Compose(q);
        CHECK(out.size() == 2 && out[0].text == "①" && out[0].yield_native);
        CHECK(!out[0].native_index && out[1].text == "案" && !out[1].yield_native);
    }
    q.current = {"ofyu", {}, NativeState::Unavailable};
    out = engine.Compose(q);
    CHECK(out.size() == 2 && !out[0].yield_native);

    // Only plain native items absorb an equal table word.
    q.current = {"aniw", {"按我", "案", "案"}, NativeState::Ready,
                 {NativeKind::Plain, NativeKind::Action}};
    out = engine.Compose(q);
    CHECK(out.size() == 3 && out[1].text == "案" && out[1].native_index == 2);
    CHECK(out[2].text == "案" && out[2].native_index == 1);
    q.current.words.pop_back();
    out = engine.Compose(q);
    CHECK(out.size() == 3 && out[1].text == "案" && !out[1].native_index);
    CHECK(out[2].native_index == 1);

    // The four-key pool is used only when confirmed, and only its plain items.
    q.current = {"uiuic", {"原生"}};
    q.aux_base = {"uiui", {"时事", "试试"}, NativeState::Pending};
    CHECK(engine.Compose(q).size() == 2);
    q.aux_base = {"uiui", {"时事", "试试"}, NativeState::Ready, {NativeKind::Partial}};
    CHECK(engine.Compose(q).size() == 2);
    q.aux_base.kinds.clear();
    CHECK(engine.Compose(q).size() == 3);
}
