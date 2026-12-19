// Measure the whole core translation from a prepared Query to owned Choices.
// Host callbacks, dictionary loading and test data generation are outside timing.
#include "core/engine.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <iostream>
#include <random>
#include <set>

using namespace douma::core;

static void Measure(const Engine& engine, const std::vector<Query>& queries, const char* mode) {
    if (queries.empty()) return;
    using Clock = std::chrono::steady_clock;
    const auto repeats = 1 + 4096 / queries.size();
    std::size_t items = 0;
    auto batch = [&] {
        for (const auto& q : queries) items += engine.Compose(q).size();
    };
    batch();
    std::array<double, 11> samples{};
    for (auto& elapsed : samples) {
        auto start = Clock::now();
        for (std::size_t i = 0; i < repeats; ++i) batch();
        elapsed = std::chrono::duration<double, std::nano>(Clock::now() - start).count()
                  / (queries.size() * repeats);
    }
    std::sort(samples.begin(), samples.end());
    std::cout << mode << ',' << queries.size() << ',' << samples[5] << ',' << items << '\n';
}

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: compose_bench code_table.txt aux1.tsv\n";
        return 1;
    }
    CodeTable table;
    AuxTable aux;
    if (!table.Load(argv[1]) || !table.size() || !aux.Load(argv[2])) return 1;
    Engine engine(table, std::move(aux));
    std::ifstream input(argv[1]);
    std::array<std::set<std::string>, 4> prefixes;
    for (std::string line; std::getline(input, line);) {
        const auto sep = line.find_first_of(" \t");
        if (sep == line.npos || line.front() == '#') continue;
        for (std::size_t n = 1; n <= std::min(sep, prefixes.size()); ++n)
            prefixes[n-1].insert(line.substr(0, n));
    }
    if (!input.eof()) return 1;
    std::mt19937 rng(42);
    std::cout << "mode,queries,median_ns,items_with_warmup\n";
    for (const auto& group : prefixes) {
        std::vector<std::string> codes(group.begin(), group.end());
        std::shuffle(codes.begin(), codes.end(), rng);
        if (codes.size() > 16384) codes.resize(16384);
        if (codes.empty()) continue;
        std::vector<Query> queries;
        for (const auto& code : codes) {
            Query q;
            q.current.code = code;
            q.current.words = {"原生", "输入", "候选", "测试", "拼音", "输入法", "中文", "输入", "更多"};
            auto own = table.Lookup(code, 3);
            if (!own.empty()) q.current.words[2] = own.front();
            queries.push_back(std::move(q));
        }
        Measure(engine, queries, std::to_string(codes.front().size()).c_str());
        if (codes.front().size() != 4) continue;
        for (auto& q : queries) q.single_char_mode = true;
        Measure(engine, queries, "single");
        for (auto& q : queries) {
            q.single_char_mode = false;
            q.aux_base = q.current;
            q.current.code += static_cast<char>('a' + rng() % 26);
        }
        Measure(engine, queries, "aux");
    }
}
