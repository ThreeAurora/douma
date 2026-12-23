#include "android_adapter.h"

#include <chrono>
#include <filesystem>
#include <cstdlib>
#include <iostream>

#define CHECK(expr) do { if (!(expr)) { std::cerr << __LINE__ << ": " #expr "\n"; std::exit(1); } } while (0)

int main() {
    using namespace douma::android;
    using namespace douma::core;

    // 1. Import Shouxin/Baidu phrase format preserving ranks & placeholder ①.
    const std::string table_text =
        "aniw=1,①\n"
        "aniw=2,案\n"
        "ofyu=1,①\n"
        "ofyu=2,②\n"
        "uiui=1,事实\n"
        "uiui=2,实施\n"
        "uiui=3,试试\n"
        "xq=1,修\n"
        "jixx=1,𠮷\n";
    const std::string aux_text = "试\tc\n";

    ImportSummary summary{};
    auto engine = AndroidAdapter::BuildEngineFromText(table_text, aux_text, "", &summary);
    CHECK(engine != nullptr);
    CHECK(summary.accepted == 9 && summary.skipped == 0);

    AndroidAdapter adapter(engine, 9, false);

    auto bridge = AndroidAdapter::BuildEngineFromText(table_text, aux_text, "full_pinyin_bridge=true");
    CHECK(bridge);
    AndroidAdapter pinyin(bridge);
    const auto sentence = pinyin.UpdateComposition("O'V U I");
    CHECK(sentence && pinyin.raw_code() == "ovui" && pinyin.host_code() == "zhshch");
    pinyin.UpdateComposition("o'v'u");
    CHECK(pinyin.raw_code() == "ovu" && pinyin.host_code() == "zhsh");
    CHECK(!pinyin.ApplyNativeSnapshot(sentence, {{"旧候选"}}));
    pinyin.Reset();
    CHECK(pinyin.raw_code().empty() && pinyin.host_code().empty());

    // 2. aniw: native #1 promoted over ①, module-injected duplicates filtered out,
    //    original unfiltered native index preserved.
    const auto r1 = adapter.UpdateComposition("ani'w");
    CHECK(r1 != 0 && adapter.raw_code() == "aniw");
    CHECK(adapter.ApplyNativeSnapshot(r1, {
        {"模块旧项", NativeKind::Plain, true},   // index 0 (module) -> stripped
        {"按我", NativeKind::Plain, false},      // index 1 (native #0)
        {"安慰", NativeKind::Plain, false},      // index 2 (native #1)
    }));
    const auto p1 = adapter.Page();
    CHECK(p1.items.size() == 3);
    CHECK(p1.items[0].text == "按我");
    CHECK(adapter.OriginalNativeIndex(p1.items[0]) == std::optional<std::size_t>(1));
    CHECK(p1.items[1].text == "案");
    CHECK(!adapter.OriginalNativeIndex(p1.items[1]).has_value());
    // Touch overlay key '2' selects "案".
    const auto c2 = adapter.SelectOverlayKey(p1.revision, 2);
    CHECK(c2 && c2->text == "案" && !c2->native_index.has_value());

    // 3. ofyu: placeholder ① exempt, stays at slot 0.
    const auto r2 = adapter.UpdateComposition("of'yu");
    CHECK(adapter.ApplyNativeSnapshot(r2, {{"佛语", NativeKind::Plain, false}}));
    CHECK(adapter.Page().items[0].text == "①");

    // 4. uiui -> uiuic -> Backspace: 5-key aux filtering + no stale index after backspace.
    const auto r3 = adapter.UpdateComposition("uiui");
    CHECK(adapter.ApplyNativeSnapshot(r3, {{"一会", NativeKind::Plain, false}}));
    const auto r4 = adapter.UpdateComposition("uiuic");
    CHECK(r4 != 0);
    CHECK(adapter.Page().items[0].text == "试试");
    const auto r5 = adapter.UpdateComposition("uiui");
    CHECK(r5 != 0 && adapter.Page().items[0].text == "事实");

    // 5. Alias xo -> xq and 4-byte UTF-8 extension character 𠮷.
    const auto r6 = adapter.UpdateComposition("xo");
    CHECK(adapter.host_code() == "xq");
    CHECK(adapter.ApplyNativeSnapshot(r6, {{"小", NativeKind::Plain, false}}));
    CHECK(adapter.Page().items[0].text == "修");

    const auto r7 = adapter.UpdateComposition("jixx");
    CHECK(adapter.ApplyNativeSnapshot(r7, {}));
    CHECK(adapter.Page().items[0].text == "𠮷");

    // 6. Rime dict.yaml hot reload preserves file order.
    const std::string rime_yaml =
        "---\nname: test\n...\n"
        "第一\tabcd\t10\n"
        "第二\tabcd\t5\n";
    auto engine2 = AndroidAdapter::BuildEngineFromText(rime_yaml, "", "", &summary);
    CHECK(engine2 != nullptr && summary.accepted == 2);
    CHECK(adapter.ReloadEngine(engine2));
    const auto r8 = adapter.UpdateComposition("abcd");
    CHECK(adapter.ApplyNativeSnapshot(r8, {}));
    CHECK(adapter.Page().items.size() == 2);
    CHECK(adapter.Page().items[0].text == "第一" && adapter.Page().items[1].text == "第二");

    auto custom = AndroidAdapter::BuildEngineFromText(
        "ab,1=旧\ncd,2=保留\n", "", "preset=generic", &summary, "ab 覆盖\n");
    CHECK(adapter.ReloadEngine(custom));
    CHECK(adapter.ApplyNativeSnapshot(adapter.UpdateComposition("ab"), {}));
    CHECK(adapter.Page().items.at(0).text == "覆盖");
    CHECK(!adapter.ReloadEngine(AndroidAdapter::BuildEngineFromText(
        table_text, "", "preset=jde", nullptr, "invalid")));
    CHECK(adapter.Page().items.at(0).text == "覆盖");
    CHECK(adapter.ReloadEngine(AndroidAdapter::BuildEngineFromText(
        table_text, "", "preset=empty", &summary)));
    CHECK(adapter.ApplyNativeSnapshot(adapter.UpdateComposition("xo"), {{"原生"}}));
    CHECK(adapter.host_code() == "xo");
    CHECK(adapter.Page().items.size() == 1 && adapter.Page().items[0].text == "原生");

    // A change to personal entries must take effect even on a base cache hit.
    namespace fs = std::filesystem;
    const auto dir = fs::temp_directory_path() /
        ("douma-android-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(dir));
    const auto cache = dir / "dictionary.bin";
    const auto reload = [&](const std::string& entries) {
        return adapter.ReloadEngine(AndroidAdapter::BuildEngineFromText(
            "ji\t𠮷 吉\n", "", "preset=generic", &summary, entries, cache));
    };
    CHECK(reload("ji 个人") && !summary.cache_hit && summary.accepted == 2);
    CHECK(reload("ji 新词") && summary.cache_hit);
    CHECK(adapter.ApplyNativeSnapshot(adapter.UpdateComposition("ji"), {}));
    CHECK(adapter.Page().items.at(0).text == "新词");
    CHECK(reload("") && summary.cache_hit);
    CHECK(adapter.ApplyNativeSnapshot(adapter.UpdateComposition("ji"), {}));
    CHECK(adapter.Page().items.at(0).text == "𠮷" && adapter.Page().items.at(1).text == "吉");
    CHECK(fs::remove(cache) && fs::remove(dir));

    AndroidAdapter bar(custom, 2);
    CHECK(bar.ApplyNativeSnapshot(bar.UpdateComposition("ab"), {{"甲"}, {"乙"}, {"丙"}}));
    const auto first = bar.Page();
    const auto all = bar.Page(256);
    CHECK(first.items.size() == 2 && all.items.size() == 4 && first.revision == all.revision);
    CHECK(bar.OriginalNativeIndex(all.items.back()) == 2);
    CHECK(bar.GoToPage(first.revision, 1) && bar.Page().items.front().text == "乙");
    return 0;
}
