#pragma once

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

// Small helpers shared by the text-based loaders. Everything works on raw
// byte ranges and is locale independent: a thumbnail handler runs inside
// somebody else's process and must not depend on (or touch) the C locale.

namespace cadthumbs::text {

inline bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }

inline const char* skipSpace(const char* p, const char* end)
{
    while (p < end && isSpace(*p)) ++p;
    return p;
}

// Parses a float at `p`, skipping leading blanks. Advances `p` past the
// number and returns true on success.
inline bool parseFloat(const char*& p, const char* end, float& out)
{
    p = skipSpace(p, end);
    if (p < end && *p == '+') ++p; // from_chars does not accept a leading plus
    auto r = std::from_chars(p, end, out);
    if (r.ec != std::errc()) return false;
    p = r.ptr;
    return true;
}

inline bool parseDouble(const char*& p, const char* end, double& out)
{
    p = skipSpace(p, end);
    if (p < end && *p == '+') ++p;
    auto r = std::from_chars(p, end, out);
    if (r.ec != std::errc()) return false;
    p = r.ptr;
    return true;
}

inline bool parseInt(const char*& p, const char* end, long long& out)
{
    p = skipSpace(p, end);
    if (p < end && *p == '+') ++p;
    auto r = std::from_chars(p, end, out);
    if (r.ec != std::errc()) return false;
    p = r.ptr;
    return true;
}

// Reads the next whitespace-delimited token.
inline std::string_view nextToken(const char*& p, const char* end)
{
    p = skipSpace(p, end);
    const char* start = p;
    while (p < end && !isSpace(*p)) ++p;
    return { start, static_cast<std::size_t>(p - start) };
}

inline bool equalsNoCase(std::string_view a, std::string_view b)
{
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = static_cast<char>(x + 32);
        if (y >= 'A' && y <= 'Z') y = static_cast<char>(y + 32);
        if (x != y) return false;
    }
    return true;
}

} // namespace cadthumbs::text
