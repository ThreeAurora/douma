#include "common/utf8.h"
#include "core/alias_rule.h"
#include "core/aux_table.h"
#include "core/code_table.h"
#include "core/engine.h"
#include "core/profile.h"
#include "core/scheme.h"
#include "core/shuangpin.h"

#include <cassert>
#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace douma::core;
using namespace douma::common;

int g_passed = 0;

void Expect(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "FAIL at line " << line << ": " << expr << "\n";
        std::exit(1);
    }
    ++g_passed;
}

#define EXPECT(expr) Expect((expr), #expr, __LINE__)

void TestUtf8Helpers() {
    EXPECT(Utf8CharLength("") == 0);
    EXPECT(Utf8CharLength("abc") == 3);
    EXPECT(Utf8CharLength("你好") == 2);
    EXPECT(Utf8CharLength("A站") == 2);
    EXPECT(Utf8CharLength("①") == 1);

    const auto cps = DecodeUtf8Codepoints("试试");
    EXPECT(cps.size() == 2);
    EXPECT(cps[0] == cps[1]);
}

void TestAliasRules() {
    const Scheme jde = DefaultJdeScheme();

    EXPECT(MapPairSecond(jde, 'x', 'o') == 'q');
    EXPECT(MapPairSecond(jde, 'q', 'o') == 'x');
    EXPECT(MapPairSecond(jde, 'c', 'l') == 's');
    EXPECT(MapPairSecond(jde, 'z', 'l') == 's');
    EXPECT(MapPairSecond(jde, 'a', 'b') == 'b');

    // Length 2: syllable-level pairs are remapped too (alias_min_len == 2)
    EXPECT(MapFullCode(jde, "xo") == "xq");
    EXPECT(MapFullCode(jde, "cl") == "cs");
    EXPECT(MapFullCode(jde, "qo") == "qx");
    EXPECT(MapFullCode(jde, "zl") == "zs");
    EXPECT(MapFullCode(jde, "xoa") == "xqa");
    EXPECT(MapFullCode(jde, "x") == "x");
    EXPECT(MapFullCode(GenericTableScheme(), "xo") == "xo");
    std::istringstream words("xo\t原\nxq\t修\nxq\t简词\t99\n");
    CodeTable table;
    EXPECT(table.LoadFromStream(words));
    const std::vector<std::string> expected{"原", "修"};
    EXPECT(table.Matches("xo", 3, &jde) == expected);
    // Length 4: pairs 0-1, 2-3
    EXPECT(MapFullCode(jde, "bkxo") == "bkxq");
    EXPECT(MapFullCode(jde, "cluh") == "csuh");
    // Length 5: pairs 0-1, 2-3; 5th char untouched
    EXPECT(MapFullCode(jde, "bkxoo") == "bkxqo");
    EXPECT(MapFullCode(jde, "abaxo") == "abaxo");
    // Length 6, 7, 8
    EXPECT(MapFullCode(jde, "xozlcl") == "xqzs cs" || MapFullCode(jde, "xozlcl") == "xqzscs");
    EXPECT(MapFullCode(jde, "xozlcl") == "xqzscs");
    EXPECT(MapFullCode(jde, "xozlcla") == "xqzscsa");
    EXPECT(MapFullCode(jde, "xozlclqo") == "xqzscsqx");
    // Length > 8: unchanged
    EXPECT(MapFullCode(jde, "xozlclqoa") == "xozlclqoa");

    // Variant expansion
    const auto variants = ExpandVariants(jde, "xocl");
    EXPECT(variants.size() == 4);
    EXPECT(variants[0] == "xocl");
    EXPECT(variants[1] == "xqcl");
    EXPECT(variants[2] == "xocs");
    EXPECT(variants[3] == "xqcs");
}

void TestCodeTableAndAliasExcludesAbbreviated() {
    std::istringstream ss(
        "\xEF\xBB\xBF# comment\n"
        "bkxo\t原码词\t10\n"
        "bkxq\t冰袖\t100\n"
        "bkxq\t不可小觑\t200\n"  // 4-char abbreviation on 4-key code -> excluded on alias branch
        "cluh\t从商\t50\n"
        "cluh\t匆\t10\n"
        "csuh\t从上\t80\n"
        "uiui\t试试\t50\n"
        "uiui\t实时\t40\n"
        "ofyu\t①\t100\n"
        "ofyu\t成语\t10\n"
        "abcd\t①\t100\n"
        "abcd\t次选\t50\n"
        "ab\t啊吧\t100\n"
        "ab\t阿爸\t50\n"
        "ab\t阿宝\t20\n"
    );
    CodeTable table;
    EXPECT(table.LoadFromStream(ss));
    EXPECT(table.size() == 15);

    const Scheme jde = DefaultJdeScheme();

    // bkxo -> original branch gets "原码词", alias branch gets "冰袖" but NOT "不可小觑"
    const auto bkxo = table.Matches("bkxo", 9, &jde, true);
    EXPECT(bkxo.size() == 2);
    EXPECT(bkxo[0] == "原码词");
    EXPECT(bkxo[1] == "冰袖");

    // Direct lookup of bkxq (not via alias) still includes 不可小觑 first
    const auto bkxq = table.Matches("bkxq", 9, &jde, true);
    EXPECT(bkxq.size() == 2);
    EXPECT(bkxq[0] == "不可小觑");
    EXPECT(bkxq[1] == "冰袖");

    // cluh -> interleaves cluh (从商, 匆) and csuh (从上)
    const auto cluh = table.Matches("cluh", 9, &jde, true);
    EXPECT(cluh.size() == 3);
    EXPECT(cluh[0] == "从商");
    EXPECT(cluh[1] == "从上");
    EXPECT(cluh[2] == "匆");

    std::istringstream short_codes(
        "a\t首\t1\n"
        "aa\t重\t3\n"
        "ab\t三\t7\n"
        "ad\t四\t5\n"
        "ae\t重\t99\n"
        "af\t序\t7\n");
    EXPECT(table.LoadFromStream(short_codes));
    const std::vector<std::string> top3{"首", "重", "三"};
    EXPECT(table.Lookup("a", 3) == top3);
    const std::vector<std::string> filtered_top3{"重", "三", "序"};
    EXPECT(table.Lookup("a", 3, true) == filtered_top3);
}

void TestShortCache() {
    CodeTable table;
    // Later prefixes can improve a duplicate, but never outrank an exact hit.
    std::istringstream words(
        "a\t甲\t-5\naa\t乙\t1\nab\t丙\t3\nac\t丁\t2\nad\t丁\t8\n"
        "aaa\t初\nabc\t精\na;c\t符号\nzzz\t末\n"
        "ae\t甲\t90\naf\t丁\t5\nabcd\t甲乙\t4\nabce\t甲乙\t9\n"
        "abcf\t乙丙\t6\nabcz\t𠮷丁\t6\nzZ\t混\nzz\t尾\n;\t符\n");
    EXPECT(table.LoadFromStream(words));
    for (const auto* code : {"a", "ab", "z", "zz", "zZ", ";", "x", "xy", "aaa", "abc", "zzz", "a;c", "xyz", "abcd"}) {
        for (bool filter : {false, true}) {
            // The full-sort path is independent of the cache.
            const auto sorted = table.Lookup(code, 9, filter);
            for (std::size_t k = 0; k <= 3; ++k) {
                auto expected = sorted;
                if (expected.size() > k) expected.resize(k);
                EXPECT(table.Lookup(code, k, filter) == expected);
            }
        }
    }
    const CodeTable copy = table;
    std::istringstream replacement("ab\t新\n");
    EXPECT(table.LoadFromStream(replacement));
    EXPECT(table.Lookup("a", 3) == std::vector<std::string>{"新"});
    EXPECT(table.Lookup("zz", 3).empty());
    EXPECT(table.Lookup("abc", 3).empty());
    EXPECT(copy.Lookup("a", 1) == std::vector<std::string>{"甲"});
    std::istringstream failed;
    failed.setstate(std::ios::badbit);
    EXPECT(!table.LoadFromStream(failed));
    EXPECT(table.Lookup("ab", 1) == std::vector<std::string>{"新"});
    std::istringstream empty;
    EXPECT(table.LoadFromStream(empty) && table.Lookup("a", 3).empty());
}

void TestProfileImport() {
    CodeTable table;
    for (bool little : {false, true}) {
        std::string bytes;
        for (auto unit : std::u16string(u"\ufeffji=1,𠮷\r\nji=2,吉\n")) {
            bytes += static_cast<char>(little ? unit : unit >> 8);
            bytes += static_cast<char>(little ? unit >> 8 : unit);
        }
        std::istringstream input(bytes);
        auto report = table.Import(input);
        EXPECT(report.accepted == 2 && report.format == ImportFormat::Phrase);
        EXPECT(table.Lookup("ji", 3) == std::vector<std::string>({"𠮷", "吉"}));
    }
    for (const std::string bad : {"\xff\xfeX", "\xfe\xff\xd8\x01", "ab 甲\na \xc0\x80",
                                  "ab \xed\xa0\x80", "ab \xf4\x90\x80\x80"}) {
        std::istringstream input(bad);
        EXPECT(!table.Import(input).accepted);
        EXPECT(table.Lookup("ji", 1).at(0) == "𠮷");
    }
    std::istringstream base("\xef\xbb\xbf" "a 甲\nji 旧 99\nji 词\njia 家\nz 末\n");
    EXPECT(table.Import(base).accepted == 5);
    std::istringstream broken("ji 新\n1 错\n");
    EXPECT(!table.ApplyOverrides(broken));
    EXPECT(table.Lookup("ji", 1).at(0) == "旧");
    std::istringstream custom("ji 次 1\nji 首 2\nb 新增\n");
    EXPECT(table.ApplyOverrides(custom));
    EXPECT(table.Lookup("ji", 3) == std::vector<std::string>({"首", "次", "家"}));
    EXPECT(table.Lookup("ji", 10) == table.Lookup("ji", 3));
    EXPECT(table.Lookup("b", 1).at(0) == "新增");
    EXPECT(table.Lookup("a", 1).at(0) == "甲" && table.Lookup("z", 1).at(0) == "末");
}

void TestPersonalEntries() {
    CodeTable t;
    std::istringstream base("vgrf 中国 90\nvgrf 中果 30\nvgrf 众国 10\nvgrfx 长码\na 甲\nab 乙\n");
    EXPECT(t.Import(base).accepted == 6);
    const auto original = t;
    std::istringstream changes("vgrf=2,中国人\nvgrf=1,众国\n-vgrf 中果\na=1,乙\nxy=4,𠮷\n");
    EXPECT(t.ApplyOverrides(changes));
    EXPECT(t.Lookup("vgrf", 9) == std::vector<std::string>({"众国", "中国", "中国人", "长码"}));
    EXPECT(t.Lookup("a", 3) == std::vector<std::string>({"乙", "甲"}));
    EXPECT(t.Lookup("a", 3) == t.Lookup("a", 9));
    EXPECT(t.Lookup("xy", 3, true).at(0) == "𠮷");
    EXPECT(original.Lookup("vgrf", 1).at(0) == "中国");
    EXPECT(t.size() == 8);
    std::istringstream invalid("vgrf=1,错误\nxy=0,错误\n");
    EXPECT(!t.ApplyOverrides(invalid));
    EXPECT(t.Lookup("vgrf", 1).at(0) == "众国");
    std::istringstream more("ab 旧\nab 新 2\nab=2,插入\n-xy 𠮷\n");
    EXPECT(t.ApplyOverrides(more));
    EXPECT(t.Lookup("xy", 3).empty());
    EXPECT(t.Lookup("ab", 4) == std::vector<std::string>({"新", "插入", "旧"}));
    EXPECT(t.Lookup("vgrf", 1).at(0) == "众国");
}

void TestRawFormats() {
    CodeTable table;
    std::istringstream reversed("# 小鹤原表\ninvalid\n中国  Vgrf\n中国人 vgrfrf\n重国 vgrf\n");
    auto report = table.Import(reversed);
    EXPECT(report.format == ImportFormat::Rime && report.accepted == 3 && report.skipped == 1);
    EXPECT(table.Lookup("vgrf", 3) == std::vector<std::string>({"中国", "重国", "中国人"}));

    std::istringstream mixed("中国 vgrf\nEnglish\teng\nab\t甲 乙\n");
    EXPECT(table.Import(mixed).accepted == 4);
    EXPECT(table.Lookup("eng", 1).at(0) == "English");
    EXPECT(table.Lookup("ab", 2) == std::vector<std::string>({"甲", "乙"}));

    std::istringstream list("ab\t甲  乙 𠮷\nab\t高\t8\ncd\tHello world\n"
                            "ef\t保留 空格\t10\ngh 示例 文本\nij\t原词 -5\n");
    report = table.Import(list);
    EXPECT(report.accepted == 8 && report.skipped == 0);
    EXPECT(table.Lookup("ab", 9) == std::vector<std::string>({"高", "甲", "乙", "𠮷"}));
    EXPECT(table.Lookup("cd", 1).at(0) == "Hello world");
    EXPECT(table.Lookup("ef", 1).at(0) == "保留 空格");
    EXPECT(table.Lookup("gh", 1).at(0) == "示例 文本");
    EXPECT(table.Lookup("ij", 1).at(0) == "原词");
    std::istringstream literal("ab\t单个 词条\n");
    EXPECT(table.ApplyOverrides(literal));
    EXPECT(table.Lookup("ab", 3) == std::vector<std::string>({"单个 词条"}));
    std::istringstream rime("---\nname: test\n...\n中国\tv g rf\t10\n中华\tv g rf\t99\n");
    EXPECT(table.Import(rime).accepted == 2);
    EXPECT(table.Lookup("vgrf", 2) == std::vector<std::string>({"中国", "中华"}));
}

void TestFourLetterRanges() {
    CodeTable table;
    std::ostringstream source;
    source << "aaaa 首\nabc; 特殊\nabcde 长 99\nabcd 原 1\nabcd 次 1\n"
              "abcd 原 0\nabcde 同 1\nabcdf 续 10\nabczz 长尾\n"
              "abcx 甲乙\nabcx 甲乙\nabcx 一\nabcx 甲丙\n"
              "abcz! 符号\nzzzz 末\n";
    for (int i = 0; i < 50; ++i) source << "wide 词" << i << ' ' << i << '\n';
    std::istringstream input(source.str());
    EXPECT(table.LoadFromStream(input));
    EXPECT(table.Lookup("aaaa", 1).at(0) == "首");
    EXPECT(table.Lookup("zzzz", 9).at(0) == "末");
    EXPECT(table.Lookup("zzzy", 9).empty() && table.Lookup("abca", 3).empty());
    EXPECT(table.Lookup("abc;", 9).at(0) == "特殊");
    EXPECT(table.Lookup("abcd", 9) == std::vector<std::string>({"原", "次", "长", "续", "同"}));
    EXPECT(table.Lookup("abcd", 3) == std::vector<std::string>({"原", "次", "长"}));
    EXPECT(table.Lookup("abcde", 3) == std::vector<std::string>({"长", "同"}));
    EXPECT(table.Lookup("abcz", 3) == std::vector<std::string>({"长尾", "符号"}));
    EXPECT(table.Lookup("abcx", 9, true) == std::vector<std::string>({"甲乙", "甲丙"}));
    EXPECT(table.Lookup("abcx", 9) == std::vector<std::string>({"甲乙", "一", "甲丙"}));
    EXPECT(table.Lookup("wide", 100).size() == 50 && table.Lookup("wide", 1).at(0) == "词49");
    auto copy = table;
    std::istringstream changes("abcd 新词\nzzza 另\n");
    EXPECT(table.ApplyOverrides(changes));
    EXPECT(copy.Lookup("abcd", 1).at(0) == "原");
    EXPECT(table.Lookup("abcd", 3) == std::vector<std::string>({"新词", "长", "续"}));
    EXPECT(table.Lookup("zzza", 9).at(0) == "另");
}

void TestTableCache(const std::filesystem::path& dir) {
    namespace fs = std::filesystem;
    auto cache = dir / "dictionary.bin";
    std::string source = "invalid\nab\t甲 乙\naa 首 -2147483648\nab 高 2147483647\nac 尾 -1\n";
    CodeTable table;
    auto load = [&] {
        std::istringstream input(source);
        return table.ImportCached(input, cache);
    };
    const auto first = load();
    EXPECT(first.accepted == 5 && first.skipped == 1 && !first.cache_hit);
    EXPECT(fs::is_regular_file(cache));
    auto short_list = table.Lookup("a", 3);
    auto full_list = table.Lookup("a", 10);
    EXPECT(full_list == std::vector<std::string>({"高", "甲", "乙", "尾", "首"}));
    const auto second = load();
    EXPECT(second.cache_hit && second.format == first.format && second.skipped == first.skipped);
    EXPECT(table.Lookup("a", 3) == short_list && table.Lookup("a", 10) == full_list);

    source.replace(source.find("甲"), std::string("甲").size(), "新");
    EXPECT(!load().cache_hit && load().cache_hit);
    EXPECT(table.Lookup("ab", 3).at(1) == "新");
    std::fstream(cache, std::ios::in | std::ios::out | std::ios::binary).seekp(32).put('X');
    EXPECT(!load().cache_hit && load().cache_hit);
    std::fstream(cache, std::ios::in | std::ios::out | std::ios::binary).seekp(100).put('X');
    EXPECT(!load().cache_hit && load().cache_hit);
    fs::resize_file(cache, 10);
    EXPECT(!load().cache_hit && load().cache_hit);
    EXPECT(table.Lookup("ab", 3).at(1) == "新");

    std::istringstream invalid("broken");
    EXPECT(!table.ImportCached(invalid, cache).accepted);
    EXPECT(table.Lookup("ab", 3).at(1) == "新" && load().cache_hit);
    std::istringstream blocked(source);
    EXPECT(table.ImportCached(blocked, cache / "not-a-directory").accepted == first.accepted);
    EXPECT(fs::remove(cache));
}

void TestDictionaryFiles() {
    namespace fs = std::filesystem;
    const auto dir = fs::temp_directory_path() /
        ("douma-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    EXPECT(fs::create_directory(dir));
    TestTableCache(dir);
    const auto path = dir / "table.txt";
    const auto rules = dir / "scheme.ini";
    const auto edits = dir / "custom_entries.txt";
    std::ofstream(rules) << "scheme_preset = empty\n";
    auto empty = LoadProfile(path, {}, rules);
    EXPECT(empty && !empty->table.size() && !empty->scheme.aux_enabled);
    std::ofstream(edits) << "ab 覆盖\n";
    auto personal = LoadProfile(path, {}, rules);
    EXPECT(personal && personal->table.size() == 1);
    std::ofstream(rules) << "preset=generic\n";
    EXPECT(!LoadProfile(path, {}, rules));
    std::ofstream(path) << "ab,1=旧\ncd,2=保留\n";
    auto profile = LoadProfile(path, {}, rules);
    EXPECT(profile && profile->scheme.name == "generic" && profile->table.size() == 2);
    EXPECT(profile->table.Lookup("ab", 1).at(0) == "覆盖");
    std::ofstream(edits) << "invalid\n";
    EXPECT(!LoadProfile(path, {}, rules));
    EXPECT(fs::remove(edits));
    std::ofstream(rules) << "preset=unknown\n";
    EXPECT(!LoadProfile(path, {}, rules));
    EXPECT(fs::remove(rules) && fs::remove(path));
    EXPECT(fs::remove(dir / "cache" / "dictionary.bin"));
    EXPECT(fs::remove(dir / "cache"));
    EXPECT(fs::remove(dir));
}

void TestBridgeOverride() {
    CodeTable table;
    std::istringstream rows("obxo\t试试\t30\nobxoc\t原码\t20\nobxqc\t别名\t10\n");
    EXPECT(table.LoadFromStream(rows));
    AuxTable aux;
    std::istringstream keys("char\taux\n试\tc\n");
    EXPECT(aux.LoadFromStream(keys));

    Scheme scheme = DefaultJdeScheme();
    PlanRequest req;
    req.code = "obxoc";
    req.native_count = 1;
    req.native_first_text = "原生";
    req.full_pinyin_bridge = true;
    const auto sentence = BuildInsertionPlan(scheme, table, &aux, req);
    EXPECT(!sentence.aux_mode && sentence.insert_index == 1);
    EXPECT(sentence.items.size() == 1 && sentence.items.front().text == "原码");

    scheme.full_pinyin_bridge = true;
    req.full_pinyin_bridge = false;
    const auto filtered = BuildInsertionPlan(scheme, table, &aux, req);
    EXPECT(filtered.aux_mode && filtered.insert_index == 0);
    EXPECT(filtered.items.size() == 1 && filtered.items.front().text == "试试");
}

void TestInsertionPlan() {
    std::istringstream table_ss(
        "cluh\t从商\t50\n"
        "cluh\t匆\t10\n"
        "csuh\t从上\t80\n"
        "uiui\t试试\t50\n"
        "uiui\t实时\t40\n"
        "ofyu\t①\t100\n"
        "ofyu\t成语\t10\n"
        "abcd\t①\t100\n"
        "abcd\t次选\t50\n"
        "ab\t①\t100\n"
        "ab\t次选\t50\n"
        "ab\t三选\t40\n"
        "ab\t四选\t30\n"
    );
    CodeTable table;
    EXPECT(table.LoadFromStream(table_ss));

    std::istringstream aux_ss(
        "char\taux\n"
        "试\tcg\n"
        "时\trc\n"
        "事\ta\n"
        "实\tb\n"
        "市\td\n"
    );
    AuxTable aux;
    EXPECT(aux.LoadFromStream(aux_ss));

    const Scheme jde = DefaultJdeScheme();

    // A positive cap limits short codes only, regardless of native page space.
    {
        Scheme scheme = jde;
        scheme.max_candidates = 1;
        PlanRequest req;
        req.native_count = 1;
        req.code = "ab";
        EXPECT(BuildInsertionPlan(scheme, table, &aux, req).items.size() == 1);
        req.code = "ofyu";
        EXPECT(BuildInsertionPlan(scheme, table, &aux, req).items.size() == 2);
        scheme.max_candidates = 0;
        EXPECT(BuildInsertionPlan(scheme, table, &aux, req).items.empty());
    }

    // 1. Placeholder rule on 4-code non-exempt with native candidate
    {
        PlanRequest req;
        req.code = "abcd";
        req.native_count = 5;
        req.native_first_text = "原生首选";
        const auto plan = BuildInsertionPlan(jde, table, &aux, req);
        EXPECT(plan.insert_index == 1);
        EXPECT(plan.placeholder_replaced);
        EXPECT(plan.items.size() == 1);
        EXPECT(plan.items[0].text == "次选");
    }

    // 2. Placeholder rule on 4-code non-exempt WITHOUT native candidate -> keep ①
    {
        PlanRequest req;
        req.code = "abcd";
        req.native_count = 0;
        const auto plan = BuildInsertionPlan(jde, table, &aux, req);
        EXPECT(plan.insert_index == 0);
        EXPECT(!plan.placeholder_replaced);
        EXPECT(plan.items.size() == 2);
        EXPECT(plan.items[0].text == "①");
    }

    // 3. Placeholder exempt code "ofyu" -> keep ① even with native candidate
    {
        PlanRequest req;
        req.code = "ofyu";
        req.native_count = 5;
        req.native_first_text = "原生";
        const auto plan = BuildInsertionPlan(jde, table, &aux, req);
        EXPECT(plan.insert_index == 0);
        EXPECT(!plan.placeholder_replaced);
        EXPECT(plan.items[0].text == "①");
    }

    // 4. Placeholder on 2-code (<4) -> keep ①, and short code limit = 3
    {
        PlanRequest req;
        req.code = "ab";
        req.native_count = 5;
        req.native_first_text = "原生";
        const auto plan = BuildInsertionPlan(jde, table, &aux, req);
        EXPECT(plan.insert_index == 0);
        EXPECT(!plan.placeholder_replaced);
        EXPECT(plan.items.size() == 3);
        EXPECT(plan.items[0].text == "①");
    }

    // 5. Single-char mode on 4-code: filter multi-char words, keep native #1 at slot 0
    {
        PlanRequest req;
        req.code = "cluh";
        req.single_char_mode = true;
        req.native_count = 5;
        req.native_first_text = "从上";
        const auto plan = BuildInsertionPlan(jde, table, &aux, req);
        EXPECT(plan.insert_index == 1);
        EXPECT(plan.items.size() == 1);
        EXPECT(plan.items[0].text == "匆");
    }

    // 6. 5-code aux filtering: filters both simple table and cached 4-code native pool
    {
        PlanRequest req;
        req.code = "uiuic";
        req.native_count = 3;
        req.native_first_text = "实时";
        req.cached_native_words = {"实事", "时事", "市市"};
        const auto plan = BuildInsertionPlan(jde, table, &aux, req);
        EXPECT(plan.aux_mode);
        EXPECT(plan.insert_index == 0);
        // "试试" (试->cg) and "实时" (时->rc) from code table + "时事" (时->rc) from native pool
        EXPECT(plan.items.size() == 3);
        EXPECT(plan.items[0].text == "试试");
        EXPECT(plan.items[1].text == "实时");
        EXPECT(plan.items[2].text == "时事");
    }
}

void TestShuangpinAbbreviatedSentenceBridge() {
    const Scheme jde = DefaultJdeScheme();

    const auto mixed = [&](std::string_view code) {
        return ExpandForFullPinyin(code, jde, true, 4, "o", true, true);
    };
    const auto example = mixed("wojtilygbczi");
    EXPECT(example.mode == ExpansionMode::MixedSentence);
    EXPECT(example.syllables == "wo'j't'c'l'y'g'bao'zi");
    EXPECT(example.letters == "wojtclygbaozi");
    EXPECT(ExpandForFullPinyin("wojtilygbczi", jde, true, 4, "o", false, true).letters
           == "wojtchlygbaozi");
    EXPECT(ExpandForFullPinyin("wojtilygbczi", jde).mode == ExpansionMode::InitialsSentence);
    EXPECT(mixed("wjtilygbz").letters == "wjtclygbz");
    EXPECT(mixed("wjtilygbczi").syllables == "w'j't'c'l'y'g'bao'zi");
    EXPECT(mixed("bzbczi").syllables == "b'z'bao'zi");
    EXPECT(mixed("bzbcziui").syllables == "b'z'bao'zi'shi");
    EXPECT(mixed("owojtilygbczi").letters == "wojtclygbczc");
    EXPECT(mixed("ksgeyihz").letters == "konggeyihou");
    EXPECT(mixed("uiuic").letters == "shishic");
    EXPECT(mixed("bz!bcz").mode == ExpansionMode::None);
    EXPECT(ExpandForFullPinyin("bzbczi", jde, true, 4, "", true, true).mode
           == ExpansionMode::InitialsSentence);

    // The third initial after o switches the entire query, including earlier keys.
    EXPECT(!HasInitialsPrefix("owj", "o") && HasInitialsPrefix("owjt", "o"));
    EXPECT(ExpandForFullPinyin("o!", jde).mode == ExpansionMode::None);
    EXPECT(ExpandForFullPinyin("ovu", jde).letters == "ovu");
    const auto initials = ExpandForFullPinyin("ovui", jde);
    EXPECT(initials.mode == ExpansionMode::InitialsSentence);
    EXPECT(initials.syllables == "zh'sh'ch" && initials.letters == "zhshch");
    EXPECT(ExpandForFullPinyin("owm", jde).letters == "owm");
    EXPECT(ExpandForFullPinyin("owjyglz", jde).letters == "wjyglz");
    EXPECT(ExpandForFullPinyin("ovyuma", jde).letters == "zhyshma");
    EXPECT(ExpandForFullPinyin("obxo", jde).letters == "bxo");
    EXPECT(ExpandForFullPinyin("ouiui", jde).letters == "shchshch");
    EXPECT(ExpandForFullPinyin("ou", jde).letters == "ou");
    EXPECT(ExpandForFullPinyin("o", jde).letters == "o");
    EXPECT(ExpandForFullPinyin("oo", jde).letters == "oo");
    EXPECT(ExpandForFullPinyin("wo", jde).letters == "wo");
    EXPECT(ExpandForFullPinyin("o!a", jde).mode == ExpansionMode::None);
    EXPECT(ExpandForFullPinyin("ksgeyih", jde).letters == "konggeyih");
    EXPECT(ExpandForFullPinyin("ouui", jde, true, 4, "").letters == "oushi");
    EXPECT(ExpandForFullPinyin("ksgeyih", jde, true, 4, "").syllables == "k's'g'e'y'ch'h");
    Scheme automatic = jde;
    std::istringstream legacy("initials_prefix=off\n");
    EXPECT(LoadSchemeOverrides(legacy, automatic) && automatic.initials_prefix.empty());
    std::istringstream badPrefix("initials_prefix=oops\n");
    EXPECT(!LoadSchemeOverrides(badPrefix, automatic));

    // Complete double-pinyin sequences -> FullSyllables
    {
        const auto exp = ExpandForFullPinyin("uiui", jde, true, 4);
        EXPECT(exp.mode == ExpansionMode::FullSyllables);
        EXPECT(exp.letters == "shishi");
    }
    {
        const auto exp = ExpandForFullPinyin("bkxo", jde, true, 4);
        EXPECT(exp.mode == ExpansionMode::FullSyllables);
        EXPECT(exp.letters == "bingxiu");
    }
    {
        const auto exp = ExpandForFullPinyin("cluh", jde, true, 4);
        EXPECT(exp.mode == ExpansionMode::FullSyllables);
        EXPECT(exp.letters == "congshang");
    }
    {
        const auto exp = ExpandForFullPinyin("ksgeyihz", jde, true, 4);
        EXPECT(exp.mode == ExpansionMode::FullSyllables);
        EXPECT(exp.letters == "konggeyihou");
    }

    // 5-code aux query (uiui + c) -> stays FullSyllables so aux mode works
    {
        const auto exp = ExpandForFullPinyin("uiuic", jde, true, 4);
        EXPECT(exp.mode == ExpansionMode::FullSyllables);
        EXPECT(exp.letters == "shishic");
    }

    // R1 regression: sh/ch/zh are valid Xiaohe syllables (sang/cang/zang) and must
    // follow deterministic raw-shuangpin grammar instead of heuristic passthrough.
    {
        const auto exp = ExpandForFullPinyin("shui", jde, true, 4);
        EXPECT(exp.mode == ExpansionMode::FullSyllables);
        EXPECT(exp.letters == "sangshi");
    }
    {
        const auto exp = ExpandForFullPinyin("chui", jde, true, 4);
        EXPECT(exp.mode == ExpansionMode::FullSyllables);
        EXPECT(exp.letters == "cangshi");
    }
    {
        const auto exp = ExpandForFullPinyin("zhui", jde, true, 4);
        EXPECT(exp.mode == ExpansionMode::FullSyllables);
        EXPECT(exp.letters == "zangshi");
    }
    {
        const auto exp = ExpandForFullPinyin("shjq", jde, true, 4);
        EXPECT(exp.mode == ExpansionMode::FullSyllables);
        EXPECT(exp.letters == "sangjiu");
    }
    {
        // sh/ch/zh-prefixed 5-code aux queries
        const auto exp_s = ExpandForFullPinyin("shuic", jde, true, 4);
        EXPECT(exp_s.mode == ExpansionMode::FullSyllables);
        EXPECT(exp_s.letters == "sangshic");

        const auto exp_c = ExpandForFullPinyin("chuic", jde, true, 4);
        EXPECT(exp_c.mode == ExpansionMode::FullSyllables);
        EXPECT(exp_c.letters == "cangshic");

        const auto exp_z = ExpandForFullPinyin("zhuic", jde, true, 4);
        EXPECT(exp_z.mode == ExpansionMode::FullSyllables);
        EXPECT(exp_z.letters == "zangshic");
    }
    {
        // 3-key valid prefix "shi" (sh=sang + trailing initial i=ch) stays monotonic
        const auto exp = ExpandForFullPinyin("shi", jde, true, 4);
        EXPECT(exp.mode == ExpansionMode::FullSyllables);
        EXPECT(exp.letters == "sangch");
    }

    // Full-pinyin abbreviated sentences (简句)!
    {
        // "wjyglz" (我举一个例子): "yg" is not a valid Xiaohe pair -> InitialsSentence
        const auto exp = ExpandForFullPinyin("wjyglz", jde, true, 4);
        EXPECT(exp.mode == ExpansionMode::InitialsSentence);
        EXPECT(exp.letters == "wjyglz");
    }
    {
        // "vyuma" (这有什么啊): odd 5-key with invalid pair "um" -> zh'y'sh'm'a
        const auto exp = ExpandForFullPinyin("vyuma", jde, true, 4);
        EXPECT(exp.mode == ExpansionMode::InitialsSentence);
        EXPECT(exp.letters == "zhyshma");
    }
    {
        // "nvuzmla" (你这什么啦): odd 7-key -> n'zh'sh'z'm'l'a
        const auto exp = ExpandForFullPinyin("nvuzmla", jde, true, 4);
        EXPECT(exp.mode == ExpansionMode::InitialsSentence);
        EXPECT(exp.letters == "nzhshzmla");
    }
    {
        // "bzd" (不知道): invalid pair "bz" -> b'z'd
        const auto exp = ExpandForFullPinyin("bzd", jde, true, 4);
        EXPECT(exp.mode == ExpansionMode::InitialsSentence);
        EXPECT(exp.letters == "bzd");
    }
}

void TestSchemeOverrides() {
    Scheme s = DefaultJdeScheme();
    std::istringstream ini(
        "# Custom Wubi-like override\n"
        "preset = generic\n"
        "name = wubi86\n"
        "max_candidates = 5\n"
        "pair_aliases = ab->ac, de=df\n"
        "aux_enabled = false\n"
    );
    EXPECT(LoadSchemeOverrides(ini, s));
    EXPECT(s.name == "wubi86");
    EXPECT(s.max_candidates == 5);
    EXPECT(!s.aux_enabled);
    EXPECT(s.placeholder_token.empty());
    EXPECT(s.pair_aliases.size() == 2);
    EXPECT(s.pair_aliases[0].first == 'a' && s.pair_aliases[0].from == 'b' &&
           s.pair_aliases[0].to == 'c');
    EXPECT(s.pair_aliases[1].first == 'd' && s.pair_aliases[1].from == 'e' &&
           s.pair_aliases[1].to == 'f');
}

}  // namespace

int main() {
    TestUtf8Helpers();
    TestAliasRules();
    TestCodeTableAndAliasExcludesAbbreviated();
    TestShortCache();
    TestProfileImport();
    TestPersonalEntries();
    TestRawFormats();
    TestFourLetterRanges();
    TestDictionaryFiles();
    TestBridgeOverride();
    TestInsertionPlan();
    TestShuangpinAbbreviatedSentenceBridge();
    TestSchemeOverrides();
    std::cout << "All core tests passed (" << g_passed << " assertions).\n";
    return 0;
}
