#pragma once
//
// phoenix-srgb: minimal environment-based enable flag.
//
// The launcher sets PHOENIX_SRGB in the child process environment; DllMain reads it
// with GetEnvironmentVariableW (loader-lock safe, no file I/O). The parse is a pure
// function so it can be unit-tested offline. No Phoenix config file is read.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cwctype>
#include <string>

namespace srgb {

inline constexpr const wchar_t* kEnableEnvVar = L"PHOENIX_SRGB";

// Pure, testable. Enabled for "1"/"true"/"on"/"yes"/"enabled" (case-insensitive,
// surrounding whitespace ignored); everything else (including empty) is disabled.
inline bool ParseEnableFlag(const std::wstring& raw) {
    size_t b = 0, e = raw.size();
    while (b < e && iswspace(raw[b])) ++b;
    while (e > b && iswspace(raw[e - 1])) --e;
    std::wstring s;
    s.reserve(e - b);
    for (size_t i = b; i < e; ++i) s.push_back(static_cast<wchar_t>(towlower(raw[i])));
    return s == L"1" || s == L"true" || s == L"on" || s == L"yes" || s == L"enabled";
}

inline bool IsBypassEnabledFromEnv() {
    wchar_t buf[64] = {};
    DWORD n = GetEnvironmentVariableW(kEnableEnvVar, buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
    if (n == 0 || n >= (sizeof(buf) / sizeof(buf[0]))) return false;  // unset or implausibly long
    return ParseEnableFlag(std::wstring(buf, n));
}

}  // namespace srgb
