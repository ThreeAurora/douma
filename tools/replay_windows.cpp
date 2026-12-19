// Replay observed IMM composition strings. No fabricated native candidates: the
// native list is reported unreadable, so a yielded first slot prints as <原生首选>.
#include "input_adapter.h"
#include <algorithm>
#include <fstream>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: replay_windows code_table.txt aux1.tsv < compositions.txt\n";
        return 1;
    }
    douma::core::CodeTable table;
    douma::core::AuxTable aux;
    std::ifstream input(argv[1]);
    if (!table.Import(input).accepted || !aux.Load(argv[2])) return 1;
    auto engine = std::make_shared<douma::core::Engine>(std::move(table), std::move(aux));
    douma::windows::InputAdapter adapter(engine);
    adapter.Focus({1, 1, 1});
    for (std::string code; std::getline(std::cin, code);) {
        code.erase(std::remove_if(code.begin(), code.end(), [](char c) {
            return c == '\'' || c == ' ' || c == '\r';
        }), code.end());
        if (code.empty()) {
            adapter.Cancel();
            continue;
        }
        if (code.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != std::string::npos) return 1;
        const auto request = adapter.Composition(code);
        if (!adapter.Unavailable(request)) return 1;
        std::cout << code;
        for (const auto& item : adapter.Page().items)
            std::cout << '\t' << (item.yield_native ? "<原生首选>" : item.text);
        std::cout << '\n';
    }
}
