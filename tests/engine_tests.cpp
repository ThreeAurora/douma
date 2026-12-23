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
    // Both sides of the linear/indexed boundary keep the first plain native id.
    for (const auto count : {16u, 17u, 64u}) {
        q = Query{};
        q.current.code = "ofyu";
        q.current.words.assign(count, "原生");
        q.current.words[0] = q.current.words[count - 1] = "②";
        q.current.kinds = {NativeKind::Action};
        auto merged = engine.Compose(q);
        CHECK(merged.size() == count + 1);
        CHECK(merged[1].native_index == count - 1 && merged[2].native_index == 0);
        q.current.code.clear();
        CHECK(engine.Compose(q).size() == count);
    }

    // The full-pinyin engine's contextual #1 must survive personal table merging,
    // including the case where the same item occurs later in the table.
    auto pinyin = DefaultJdeScheme();
    pinyin.full_pinyin_bridge = true;
    const auto sentences = MakeEngine(pinyin);
    Query sentence;
    sentence.current = {"uiui", {"时事", "试试", "其他"}};
    auto ranked = sentences.Compose(sentence);
    CHECK(ranked.size() == 4 && ranked[0].native_index == 0 && ranked[0].text == "时事");
    CHECK(ranked[1].native_index == 1 && ranked[1].text == "试试");
    sentence.current.words = {"实时", "时事"};
    ranked = sentences.Compose(sentence);
    CHECK(ranked.size() == 3 && ranked[0].native_index == 0 && ranked[0].text == "实时");
    CHECK(ranked[1].text == "试试" && !ranked[1].native_index);
    sentence.current = {"ofyu", {"原生"}};
    CHECK(sentences.Compose(sentence).at(0).text == "①");
    sentence.current = {"uiuic", {"原生"}};
    CHECK(sentences.Compose(sentence).at(0).text == "试试");
    sentence.current = {"uiui", {}, NativeState::Unavailable};
    CHECK(sentences.Compose(sentence).at(0).text == "试试");

    // Auxiliary de-duplication switches to hashing without forgetting the first 16.
    q = Query{};
    q.current.code = "uiuic";
    q.aux_base.code = "uiui";
    for (char c = 'a'; c <= 'z'; ++c) q.aux_base.words.push_back(std::string("试") + c);
    q.aux_base.words.push_back("试a");
    q.aux_base.words.push_back("试z");
    auto many = engine.Compose(q);
    CHECK(many.size() == 27 && many.back().text == "试z");

    // Long non-SSO text must survive destruction of the table, aliases and request.
    const std::string phrase = "这一段文字在词库卸载以后仍然可用";
    {
        std::istringstream source("long " + phrase + "\n");
        CodeTable table;
        CHECK(table.LoadFromStream(source));
        Query request;
        request.current.code = "long";
        out = Engine(std::move(table)).Compose(request);
    }
    CHECK(out.size() == 1 && out[0].text == phrase);
}
