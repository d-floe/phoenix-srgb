#pragma once
//
// phoenix-srgb: independent logging. Own path under %LOCALAPPDATA%\phoenix-srgb,
// entirely separate from Phoenix's %APPDATA%\phoenix-themes log. Per-call open/
// append/close so there is no logging state to initialize; this keeps logging out
// of DllMain (the hook defers its first log to first device creation anyway).

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstring>  // strlen

namespace srgb {

// Build "<%LOCALAPPDATA%>\phoenix-srgb" into a caller-provided fixed buffer. No
// heap, so nothing here can throw. Returns false if the buffer is too small.
inline bool BuildLogDir(wchar_t* out, size_t cap) noexcept {
    wchar_t base[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    const wchar_t* root = (n > 0 && n < MAX_PATH) ? base : L".";
    int w = _snwprintf_s(out, cap, _TRUNCATE, L"%s\\phoenix-srgb", root);
    return w > 0;
}

// Append one line to the log. noexcept and heap-free: the message is written via
// strlen/WriteFile (no std::string), and the directory/path are formatted into
// fixed stack buffers. This runs inside the D3D11/COM hooks, so it must never let
// an exception escape; a fixed-buffer, cmdlet-free implementation guarantees that
// (the only failure mode is a dropped log line, never a throw). Declared noexcept
// because the body performs no throwing operation.
inline void WriteLog(const char* msg) noexcept {
    if (!msg) return;
    wchar_t dir[MAX_PATH] = {};
    if (!BuildLogDir(dir, MAX_PATH)) return;
    CreateDirectoryW(dir, nullptr);  // best-effort; ERROR_ALREADY_EXISTS is fine
    wchar_t path[MAX_PATH] = {};
    if (_snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\phoenix-srgb.log", dir) <= 0) return;
    HANDLE h = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(h, msg, static_cast<DWORD>(strlen(msg)), &written, nullptr);
    WriteFile(h, "\r\n", 2, &written, nullptr);
    CloseHandle(h);
}

}  // namespace srgb
