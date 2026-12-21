#include "core/code_table.h"

#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>

// Measure one edit against a shared, already loaded base. Include a lookup to
// verify the edit is visible. File I/O and the host reload are outside timing.
int main(int argc, char** argv) {
    if (argc != 2) return 1;
    douma::core::CodeTable base;
    std::ifstream in(argv[1], std::ios::binary);
    const auto report = base.Import(in);
    if (!report.accepted) return 1;
    constexpr int rounds = 30;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < rounds; ++i) {
        auto table = base;
        std::istringstream edit("vgrf 中国人\n");
        if (!table.ApplyOverrides(edit) || table.Lookup("vgrf", 1).at(0) != "中国人") return 1;
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    std::cout << report.accepted << " rows, "
              << std::chrono::duration<double, std::micro>(elapsed).count() / rounds << " us/edit\n";
}
