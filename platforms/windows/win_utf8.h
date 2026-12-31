#pragma once

#include <windows.h>

#include <string>
#include <string_view>

namespace douma::windows {

inline std::string WideToUtf8(std::wstring_view s, bool strict = false) {
    if (s.empty()) return {};
    const DWORD flags = strict ? WC_ERR_INVALID_CHARS : 0;
    const int len = static_cast<int>(s.size());
    const int n = WideCharToMultiByte(CP_UTF8, flags, s.data(), len, nullptr, 0, nullptr, nullptr);
    if (!n) return {};
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, flags, s.data(), len, out.data(), n, nullptr, nullptr);
    return out;
}

inline std::wstring Utf8ToWide(std::string_view s, bool strict = false) {
    if (s.empty()) return {};
    const DWORD flags = strict ? MB_ERR_INVALID_CHARS : 0;
    const int len = static_cast<int>(s.size());
    const int n = MultiByteToWideChar(CP_UTF8, flags, s.data(), len, nullptr, 0);
    if (!n) return {};
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, flags, s.data(), len, out.data(), n);
    return out;
}

}  // namespace douma::windows
