#include "core/code_table.h"
#include "common/utf8.h"

#include "common/unicode.h"

#include <sstream>
#include <charconv>
#include <algorithm>
#include <cctype>

namespace douma::core {
namespace {
using common::TrimAscii;

std::string Normalize(std::string_view code) {
    std::string out;
    for (char c : code) {
        if (c == ' ' || c == '\'') continue;
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        out += c;
    }
    return out;
}

bool ParseTable(const std::string& line, TableEntry& entry) {
    const auto separator = std::find_if(line.begin(), line.end(), [](unsigned char c) {
        return std::isspace(c) != 0;
    });
    if (separator == line.begin() || separator == line.end()) {
        return false;
    }

    entry.code.assign(line.begin(), separator);
    const auto text_begin = std::find_if_not(separator, line.end(), [](unsigned char c) {
        return std::isspace(c) != 0;
    });
    if (text_begin == line.end()) {
        return false;
    }
    entry.text.assign(text_begin, line.end());

    const auto last_space =
        std::find_if(entry.text.rbegin(), entry.text.rend(), [](unsigned char c) {
            return std::isspace(c) != 0;
        }).base();
    if (last_space != entry.text.begin() && last_space != entry.text.end()) {
        const std::string possible_weight(last_space, entry.text.end());
        int weight = 0;
        const auto result = std::from_chars(
            possible_weight.data(), possible_weight.data() + possible_weight.size(), weight);
        if (result.ec == std::errc{} &&
            result.ptr == possible_weight.data() + possible_weight.size()) {
            entry.weight = weight;
            entry.text = common::TrimAscii(
                std::string_view(entry.text.data(),
                                 static_cast<std::size_t>(last_space - entry.text.begin())));
        }
    }
    return !entry.text.empty();
}

bool ParsePhrase(std::string_view line, TableEntry& row) {
    // Shouxin/Baidu: code=rank,text. Sogou: code,rank=text.
    const auto first = line.find_first_of(",=");
    if (first == line.npos) return false;
    const auto last = line.find(line[first] == ',' ? '=' : ',', first + 1);
    if (last == line.npos) return false;
    const auto rank = TrimAscii(line.substr(first + 1, last - first - 1));
    int n = 0;
    const auto end = rank.data() + rank.size();
    const auto parsed = std::from_chars(rank.data(), end, n);
    if (parsed.ec != std::errc{} || parsed.ptr != end || n < 0) return false;
    row.weight = -n;
    row.code = Normalize(line.substr(0, first));
    row.text = TrimAscii(line.substr(last + 1));
    return true;
}

bool ParseRime(std::string_view line, TableEntry& row) {
    const auto tab = line.find('\t');
    if (tab == line.npos) return false;
    row.text = TrimAscii(line.substr(0, tab));
    line.remove_prefix(tab + 1);
    row.code = Normalize(line.substr(0, line.find('\t')));
    return true;  // Preserve source order even when a third weight field exists.
}
}  // namespace

bool CodeTable::LoadFromStream(std::istream& input) {
    return ReadRows(input, ImportFormat::Table, true).has_value();
}

ImportReport CodeTable::Import(std::istream& input, ImportFormat format) {
    return ReadRows(input, format, false).value_or(ImportReport{format});
}

std::optional<ImportReport> CodeTable::ReadRows(std::istream& input, ImportFormat format,
                                                bool allow_empty) {
    if (input.peek() == 0xff || input.peek() == 0xfe) {
        const bool little = input.get() == 0xff;
        if (input.get() != (little ? 0xfe : 0xff)) return std::nullopt;
        std::ostringstream buffer;
        buffer << input.rdbuf();
        const auto bytes = buffer.str();
        if (input.bad() || bytes.size() % 2) return std::nullopt;
        auto unit = [&](std::size_t i) {
            const auto* data = reinterpret_cast<const unsigned char*>(bytes.data()) + 2 * i;
            return data[little ? 0 : 1] | (data[little ? 1 : 0] << 8);
        };
        std::string utf8;
        if (!common::FromUtf16(bytes.size() / 2, unit, utf8)) return std::nullopt;
        std::istringstream decoded(utf8);
        return ReadRows(decoded, format, allow_empty);
    }
    ImportReport report{format};
    std::vector<TableEntry> rows;
    bool header = false;
    std::string line;
    while (std::getline(input, line)) {
        if (!common::ValidUtf8(line)) return std::nullopt;
        common::StripUtf8Bom(line);
        line = TrimAscii(line);
        if (line.empty() || line[0] == '#' || (format != ImportFormat::Table &&
            line.rfind("//", 0) == 0)) continue;
        if (header) {
            if (line == "...") header = false;
            continue;
        }
        if (line == "---" && (report.format == ImportFormat::Auto ||
                             report.format == ImportFormat::Rime)) {
            header = true;
            report.format = ImportFormat::Rime;
            continue;
        }
        if (format != ImportFormat::Table && line.front() == '[' && line.back() == ']') continue;
        if (report.format == ImportFormat::Auto) {
            if (line.find('\t') != line.npos && static_cast<unsigned char>(line[0]) >= 128)
                report.format = ImportFormat::Rime;
            else if (line.find('\t') == line.npos && line.find('=') != line.npos &&
                     line.find(',') != line.npos)
                report.format = ImportFormat::Phrase;
            else
                report.format = ImportFormat::Table;
        }
        TableEntry row;
        bool parsed = false;
        switch (report.format) {
            case ImportFormat::Table: parsed = ParseTable(line, row); break;
            case ImportFormat::Phrase: parsed = ParsePhrase(line, row); break;
            case ImportFormat::Rime: parsed = ParseRime(line, row); break;
            case ImportFormat::Auto: break;
        }
        if (!parsed || row.code.empty() || row.text.empty() ||
            (report.format != ImportFormat::Table && (row.text[0] == '$' ||
             (row.text.rfind("{{", 0) == 0 && row.text.size() >= 4 &&
              row.text.compare(row.text.size() - 2, 2, "}}") == 0)))) {
            ++report.skipped;
            continue;
        }
        row.order = rows.size();
        rows.push_back(std::move(row));
    }
    if (input.bad() || !input.eof() || header) return std::nullopt;
    if (allow_empty || !rows.empty()) {
        report.accepted = rows.size();
        Install(std::move(rows));
    }
    return report;
}

bool CodeTable::ApplyOverrides(std::istream& input) {
    CodeTable edits;
    const auto report = edits.ReadRows(input, ImportFormat::Table, true);
    if (!report || report->skipped) return false;
    if (edits.entries_.empty()) return true;

    for (const auto& row : edits.entries_) {
        if (row.code.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != std::string::npos)
            return false;
    }

    // Both inputs are sorted. Replace whole code groups in a single pass, keeping
    // the weight/order sort inside each group and avoiding a second full sort.
    std::vector<TableEntry> merged;
    merged.reserve(entries_.size() + edits.entries_.size());
    auto base = entries_.begin();
    for (auto& edit : edits.entries_) {
        while (base != entries_.end() && base->code < edit.code) {
            base->order += report->accepted;
            merged.push_back(std::move(*base++));
        }
        while (base != entries_.end() && base->code == edit.code) ++base;
        merged.push_back(std::move(edit));
    }
    while (base != entries_.end()) {
        base->order += report->accepted;
        merged.push_back(std::move(*base++));
    }
    short_cache_ = BuildShortCache(merged);
    entries_ = std::move(merged);
    loaded_ = true;
    return true;
}
}  // namespace douma::core
