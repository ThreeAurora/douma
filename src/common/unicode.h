#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace douma::common {

// Reject truncated pairs and lone surrogates instead of installing damaged words.
template<class ReadUnit>
bool FromUtf16(std::size_t length, ReadUnit unit, std::string& out) {
    out.clear();
    auto tail = [&](unsigned value) { out += static_cast<char>(0x80 | (value & 63)); };
    for (std::size_t i = 0; i < length; ++i) {
        unsigned cp = unit(i);
        if (cp >= 0xd800 && cp <= 0xdbff) {
            if (++i == length) return false;
            unsigned low = unit(i);
            if (low < 0xdc00 || low > 0xdfff) return false;
            cp = 0x10000 + ((cp - 0xd800) << 10) + low - 0xdc00;
        } else if (cp >= 0xdc00 && cp <= 0xdfff) return false;
        if (cp < 0x80) out += static_cast<char>(cp);
        else {
            if (cp < 0x800) out += static_cast<char>(0xc0 | (cp >> 6));
            else {
                if (cp < 0x10000) out += static_cast<char>(0xe0 | (cp >> 12));
                else {
                    out += static_cast<char>(0xf0 | (cp >> 18));
                    tail(cp >> 12);
                }
                tail(cp >> 6);
            }
            tail(cp);
        }
    }
    return true;
}

inline bool ValidUtf8(std::string_view bytes) {
    for (std::size_t i = 0; i < bytes.size();) {
        unsigned char lead = bytes[i++];
        if (!lead) return false;
        if (lead < 0x80) continue;
        if (lead < 0xc2 || lead > 0xf4) return false;
        unsigned count = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
        unsigned cp = lead & (0x3f >> count);
        for (unsigned j = 0; j < count; ++j) {
            if (i == bytes.size()) return false;
            unsigned char c = bytes[i++];
            if ((c & 0xc0) != 0x80) return false;
            cp = (cp << 6) | (c & 63);
        }
        if ((count == 2 && cp < 0x800) || (count == 3 && cp < 0x10000) ||
            (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff) return false;
    }
    return true;
}
}  // namespace douma::common
