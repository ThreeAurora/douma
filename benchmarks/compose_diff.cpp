// Differential check of Engine::Compose for confirmed native snapshots. Build it
// against two source trees and compare the outputs with cmp. Synthetic native
// lists come from neighbouring codes of the same table.
// Usage: compose_diff code_table.txt aux1.tsv > out.txt
#include "core/engine.h"
#include <fstream>
#include <iostream>
#include <set>
using namespace douma::core;
int main(int argc, char** argv) {
    if (argc != 3) return 1;
    CodeTable table; AuxTable aux;
    std::ifstream in(argv[1]);
    if (!table.Import(in).accepted || !aux.Load(argv[2])) return 1;
    std::set<std::string> codes;
    { std::ifstream again(argv[1]); std::string line;
      while (std::getline(again, line)) {
        auto tab = line.find('\t'); if (tab == std::string::npos) continue;
        auto code = line.substr(0, tab);
        for (std::size_t n = 1; n <= code.size() && n <= 4; ++n) codes.insert(code.substr(0, n));
      } }
    const Engine engine(std::move(table), std::move(aux));
    CodeTable probe; std::ifstream in2(argv[1]); probe.Import(in2);
    std::size_t base_index = 0, calls = 0;
    auto print = [&](const Query& q, const std::vector<Choice>& out) {
        std::cout << q.current.code << '|' << q.single_char_mode;
        for (auto& c : out) std::cout << '\t' << c.text << '#' << (c.native_index ? long(*c.native_index) : -1L);
        std::cout << '\n'; ++calls;
    };
    for (const auto& code : codes) {
        std::string other = code; other.back() = other.back() == 'z' ? 'a' : other.back() + 1;
        auto native = probe.Lookup(other, 4);
        auto own = probe.Lookup(code, 3);
        if (own.size() > 1) native.push_back(own[1]);
        if (!native.empty()) native.push_back(native.front());
        for (bool single : {false, true}) {
            Query q; q.single_char_mode = single;
            q.current = {code, native}; print(q, engine.Compose(q));
            q.current = {code, {}}; print(q, engine.Compose(q));
        }
        if (code.size() == 4 && (base_index++ % 25) == 0) {
            for (char k = 'a'; k <= 'z'; ++k) {
                Query q; q.current = {code + k, {"原生"}}; q.aux_base = {code, probe.Lookup(other, 9)};
                print(q, engine.Compose(q));
            }
        }
    }
    std::cerr << "calls " << calls << '\n';
}
