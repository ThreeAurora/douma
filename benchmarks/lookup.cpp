#include "core/code_table.h"
#include "common/utf8.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <iostream>
#include <random>
#include <set>

using douma::core::CodeTable;
using Codes = std::vector<std::string>;

static void Measure(const CodeTable& table, const Codes& codes, std::size_t limit) {
    using Clock = std::chrono::steady_clock;
    std::array<double, 11> samples{};
    std::size_t count = 0;
    auto batch = [&] {
        for (const auto& code : codes) count += table.Lookup(code, limit).size();
    };
    batch();  // Warm up; exclude loading and input preparation.
    // Repeat tiny batches so timer resolution does not dominate cached hits.
    const auto repeats = 1 + 1024 / codes.size();
    for (auto& sample : samples) {
        const auto start = Clock::now();
        for (std::size_t i = 0; i < repeats; ++i) batch();
        sample = std::chrono::duration<double, std::nano>(Clock::now() - start).count()
                 / (codes.size() * repeats);
    }
    std::sort(samples.begin(), samples.end());
    std::cout << codes.front().size() << ',' << limit << ',' << codes.size() << ','
              << samples[samples.size() / 2] << ',' << count << '\n';
}

static int MeasureCache(const char* path) {
    namespace fs = std::filesystem;
    using Clock = std::chrono::steady_clock;
    const auto dir = fs::temp_directory_path() /
        ("douma-bench-" + std::to_string(Clock::now().time_since_epoch().count()));
    if (!fs::create_directory(dir)) return 1;
    const auto cache = dir / "dictionary.bin";
    std::cout << "iteration,cache_hit,load_ms,packed_bytes,entries\n";
    bool ok = true;
    for (int i = 0; i <= 11; ++i) {
        CodeTable table;
        const auto start = Clock::now();
        std::ifstream input(path, std::ios::binary);
        const auto report = table.ImportCached(input, cache);
        const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start);
        std::cout << i << ',' << report.cache_hit << ',' << elapsed.count() << ','
                  << table.packed_bytes() << ',' << table.size() << '\n';
        if (!report.accepted || report.cache_hit != (i != 0)) {
            ok = false;
            break;
        }
    }
    fs::remove(cache);
    fs::remove(dir);
    return ok ? 0 : 1;
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[2]) == "--cache") return MeasureCache(argv[1]);
    if (argc == 3 && std::string_view(argv[2]) == "--load") {
        using Clock = std::chrono::steady_clock;
        std::array<double, 11> samples{};
        for (auto& sample : samples) {
            CodeTable fresh;
            const auto start = Clock::now();
            if (!fresh.Load(argv[1]) || !fresh.size()) return 1;
            sample = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        }
        std::sort(samples.begin(), samples.end());
        std::cout << "median_load_ms,object_bytes\n" << samples[samples.size()/2]
                  << ',' << sizeof(CodeTable) << '\n';
        return 0;
    }
    CodeTable table;
    if ((argc != 2 && argc != 3) || !table.Load(argv[1]) || !table.size()) {
        std::cerr << "Usage: lookup_bench code_table.txt [candidate_dump|--load|--cache]\n";
        return 1;
    }
    std::ifstream file(argv[1]);
    std::array<std::set<std::string>, 4> prefixes;
    for (std::string line; std::getline(file, line);) {
        douma::common::StripUtf8Bom(line);
        line = douma::common::TrimAscii(line);
        const auto end = line.find_first_of(" \t");
        if (end == std::string::npos || line.front() == '#') continue;
        for (std::size_t n = 1; n <= std::min(end, prefixes.size()); ++n)
            prefixes[n - 1].insert(line.substr(0, n));
    }
    if (!file.eof()) return 1;
    std::ofstream dump;
    if (argc == 3) {
        dump.open(argv[2], std::ios::binary);
        if (!dump) return 1;
    }
    std::mt19937 rng(42);
    std::cout << "length,limit,prefixes,median_ns_per_lookup,items_including_warmup\n";
    for (const auto& group : prefixes) {
        if (group.empty()) continue;
        Codes codes(group.begin(), group.end());
        std::shuffle(codes.begin(), codes.end(), rng);
        const int limit = codes.front().size() == 4 ? 9 : 3;
        Measure(table, codes, limit);
        if (argc == 3) {
            for (const auto& code : codes) {
                for (bool filter : {false, true}) {
                    for (int k : {1, 2, 3, 9}) {
                        dump << code << '\t' << filter << '\t' << k;
                        for (const auto& text : table.Lookup(code, k, filter))
                            dump << '\t' << text.size() << ':' << text;
                        dump << '\n';
                    }
                }
            }
        }
    }
    if (argc == 3 && !dump.flush()) return 1;
}
