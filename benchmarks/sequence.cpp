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
    const auto repeats = 1 + 256 / queries.size();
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
                  / (queries.size() / 4 * repeats);
    }
    std::sort(samples.begin(), samples.end());
    std::cout << mode << ',' << queries.size() << ',' << samples[5] << ',' << items << '\n';
}

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: sequence_bench code_table.txt aux1.tsv\n";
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
    std::cout << "mode,queries,median_ns_per_sequence,items_with_warmup\n";
    const auto& group = prefixes[3];
    std::vector<std::string> codes(group.begin(), group.end());
    std::shuffle(codes.begin(), codes.end(), rng);
    if (codes.size() < 512) return 1;
    codes.resize(512);
    std::vector<Query> queries;
    for (const auto& full : codes) {
        for (int n = 1; n <= 4; ++n) {
            const auto code = full.substr(0, n);
            Query q;
            q.current.code = code;
            q.current.words = {"原生", "输入", "候选", "测试", "拼音", "输入法", "中文", "输入", "更多"};
            auto own = table.Lookup(code, 3);
            if (!own.empty()) q.current.words[2] = own.front();
            queries.push_back(std::move(q));
        }
    }
    Measure(engine, queries, "sequence");
}
