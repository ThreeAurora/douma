#include "core/code_table.h"
#include "core/packed_table.h"

#include <chrono>
#include <fstream>
#include <streambuf>

namespace douma::core {
namespace {
namespace fs = std::filesystem;

// Sorted base entries only. Bump this version on parser or ranking changes.
// Little-endian header, native-endian packed payload. Reject foreign layouts.
constexpr std::string_view kMagic = "DMCT0002";
constexpr std::size_t kMaxBytes = 128 * 1024 * 1024;
constexpr std::size_t kMaxRows = 2000000;

// Parse the exact bytes we hashed without copying the entire source again.
class SourceBuffer : public std::streambuf {
public:
    explicit SourceBuffer(std::string& source) {
        setg(source.data(), source.data(), source.data() + source.size());
    }
};

std::uint64_t Checksum(std::string_view bytes, std::uint64_t h = 14695981039346656037ull) {
    for (unsigned char c : bytes) h = (h ^ c) * 1099511628211ull;
    return h;
}

void Put(std::string& bytes, std::uint64_t value, unsigned width = 4) {
    for (unsigned i = 0; i < width; ++i) {
        bytes.push_back(static_cast<char>(value & 255));
        value >>= 8;
    }
}

// Callers check the size of each fixed-width block before decoding it.
std::uint64_t Take(std::string_view& bytes, unsigned width = 4) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < width; ++i)
        value |= std::uint64_t(static_cast<unsigned char>(bytes[i])) << (i * 8);
    bytes.remove_prefix(width);
    return value;
}

constexpr std::size_t kHeaderSize = 40;
constexpr std::uint32_t kEndian = 0x12345678;

bool ReadCache(const fs::path& path, std::uint64_t key, std::size_t source_size,
               PackedTable& table, ImportReport& report) {
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec || size < kHeaderSize + 8 || size > kMaxBytes) return false;
    std::ifstream file(path, std::ios::binary);
    char header[kHeaderSize];
    if (!file.read(header, sizeof(header))) return false;
    std::string_view bytes(header, sizeof(header));
    if (bytes.substr(0, kMagic.size()) != kMagic) return false;
    bytes.remove_prefix(kMagic.size());
    if (Take(bytes, 8) != key || Take(bytes) != source_size) return false;
    const auto format = Take(bytes);
    const auto count = Take(bytes);
    const auto skipped = Take(bytes);
    const auto groups = Take(bytes);
    if (std::memcmp(bytes.data(), &kEndian, sizeof(kEndian)) != 0 ||
        !format || format > static_cast<unsigned>(ImportFormat::Rime) ||
        !count || count > kMaxRows || count > source_size || skipped > source_size ||
        groups > count || groups > 26 * PackedTable::kTriples) return false;
    table.Layout(count, groups);
    const auto length = size - kHeaderSize - 8;
    if (length < table.pool_at + count * 2) return false;
    table.bytes.resize(length);
    char trailer[8];
    if (!file.read(table.bytes.data(), length) || !file.read(trailer, sizeof(trailer))) return false;
    std::string_view tail(trailer, sizeof(trailer));
    if (Take(tail, 8) != Checksum(table.bytes, Checksum({header, sizeof(header)})) ||
        !table.Validate()) return false;
    report = {static_cast<ImportFormat>(format), table.count, static_cast<std::size_t>(skipped), true};
    return true;
}

void SaveCache(const fs::path& path, std::uint64_t key, std::size_t source_size,
               const PackedTable& table, const ImportReport& report) {
    if (table.count > kMaxRows || table.bytes.size() + kHeaderSize + 8 > kMaxBytes) return;
    std::string header(kMagic);
    Put(header, key, 8);
    Put(header, source_size);
    Put(header, static_cast<unsigned>(report.format));
    Put(header, table.count);
    Put(header, report.skipped);
    Put(header, table.ranges);
    header.append(reinterpret_cast<const char*>(&kEndian), sizeof(kEndian));
    std::string trailer;
    Put(trailer, Checksum(table.bytes, Checksum(header)), 8);

    // Reserve a unique staging directory even when two host processes start together.
    std::error_code ec;
    const auto parent = path.parent_path();
    if (!parent.empty()) fs::create_directories(parent, ec);
    if (ec) return;
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto stage = parent / ("douma-tmp-" + std::to_string(nonce));
    if (!fs::create_directory(stage, ec)) return;
    const auto temp = stage / "dictionary.bin";
    std::ofstream file(temp, std::ios::binary);
    file.write(header.data(), header.size());
    file.write(table.bytes.data(), table.bytes.size());
    file.write(trailer.data(), trailer.size());
    file.close();
    if (file) fs::rename(temp, path, ec);
    if (!file || ec) fs::remove(temp, ec);
    fs::remove(stage, ec);
}
}  // namespace

ImportReport CodeTable::ImportCached(std::istream& input, const fs::path& cache) {
    if (cache.empty()) return Import(input);
    // Profiles use seekable files or memory streams. Keep large files on the
    // streaming parser so bypassing the cache does not require a full copy.
    const auto start = input.tellg();
    if (start == std::streampos(-1)) return Import(input);
    input.seekg(0, std::ios::end);
    const auto length = input.tellg() - start;
    input.seekg(start);
    if (!input || length <= 0) return {};
    if (length > static_cast<std::streamoff>(kMaxBytes)) return Import(input);
    // Hash the exact bytes used on a miss, including the BOM. Same-size edits
    // and switches between built-in, external and private files must invalidate.
    std::string source(static_cast<std::size_t>(length), '\0');
    if (!input.read(source.data(), length) || input.peek() != std::istream::traits_type::eof() ||
        input.bad()) return {};
    const auto key = Checksum(source);
    {
        auto packed = std::make_shared<PackedTable>();
        ImportReport report;
        if (ReadCache(cache, key, source.size(), *packed, report)) {
            Publish(std::move(packed));
            return report;
        }
    }
    SourceBuffer buffer_view(source);
    std::istream text(&buffer_view);
    const auto report = Import(text);
    if (report.accepted)
        SaveCache(cache, key, source.size(), *data_, report);
    return report;
}
}  // namespace douma::core
