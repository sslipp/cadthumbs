#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>

namespace cadthumbs {

// Class id of the thumbnail provider. Never change it: Explorer finds us by
// this value, and an update that used a new one would leave the old
// registration dangling.
inline constexpr wchar_t kClsidString[] = L"{F54BF277-362D-413B-ACA0-67F6F7C1D806}";
inline constexpr CLSID kClsid = { 0xF54BF277, 0x362D, 0x413B, { 0xAC, 0xA0, 0x67, 0xF6, 0xF7, 0xC1, 0xD8, 0x06 } };

inline constexpr wchar_t kProductName[] = L"CadThumbs";
inline constexpr wchar_t kSettingsKey[] = L"Software\\CadThumbs";

extern HINSTANCE g_module;

std::wstring modulePath();
std::wstring widen(const std::string& utf8);

} // namespace cadthumbs
