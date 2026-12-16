#pragma once
//
// phoenix-srgb: independent logging. Own path under %LOCALAPPDATA%\phoenix-srgb,
// entirely separate from Phoenix's %APPDATA%\phoenix-themes log. Per-call open/
// append/close so there is no logging state to initialize; this keeps logging out
// of DllMain (the hook defers its first log to first device creation anyway).

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>

namespace srgb {

inline std::wstring GetLogDir() {
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    std::wstring base = (n > 0 && n < MAX_PATH) ? std::wstring(buf, n) : std::wstring(L".");
    return base + L"\\phoenix-srgb";
}

inline std::wstring GetLogPath() { return GetLogDir() + L"\\phoenix-srgb.log"; }

inline void WriteLog(const std::string& msg) {
    std::wstring dir = GetLogDir();
    CreateDirectoryW(dir.c_str(), nullptr);  // best-effort; ERROR_ALREADY_EXISTS is fine
    HANDLE h = CreateFileW(GetLogPath().c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(h, msg.data(), static_cast<DWORD>(msg.size()), &written, nullptr);
    WriteFile(h, "\r\n", 2, &written, nullptr);
    CloseHandle(h);
}

}  // namespace srgb
