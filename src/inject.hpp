#pragma once
//
// phoenix-srgb: Early-Bird APC injection primitives + tri-state module probe.
//
// Mechanism (per the architecture audit): the launcher creates Discord suspended,
// queues LoadLibraryW(our DLL) as a user APC on the primary thread, then resumes.
// The APC fires during ntdll loader init (after the main image's imports are
// snapped, before the entry point), so our DllMain installs the IAT patch before
// Discord's first D3D11CreateDevice. Injecting into an ALREADY-RUNNING process is
// deliberately unsupported (the device/LUT may predate the hook).
//
// ProbeModule is tri-state so a transient toolhelp failure (common on a
// just-resumed process) is EnumError (inconclusive), distinct from Absent.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <string>

namespace srgb {

enum class ModuleProbe { Found, Absent, EnumError };

inline ModuleProbe ProbeModule(DWORD pid, const wchar_t* modName) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return ModuleProbe::EnumError;  // e.g. ERROR_BAD_LENGTH mid-init
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    ModuleProbe result = ModuleProbe::Absent;
    if (Module32FirstW(snap, &me)) {
        do {
            if (_wcsicmp(me.szModule, modName) == 0) { result = ModuleProbe::Found; break; }
        } while (Module32NextW(snap, &me));
    } else if (GetLastError() != ERROR_NO_MORE_FILES) {
        result = ModuleProbe::EnumError;  // enumeration failed -> inconclusive, not proof of absence
    }
    CloseHandle(snap);
    return result;
}

// Queue LoadLibraryW(dllPath) as an APC on the (suspended) primary thread. Returns
// true only if alloc+write+queue all succeeded (i.e. QUEUED, not yet loaded). The
// remote LoadLibraryW address is kernel32's, which is mapped at the same ASLR base
// in every process this session, so it is valid in the target.
inline bool QueueLoadDllApc(HANDLE hProcess, HANDLE hThread, const std::wstring& dllPath) {
    size_t bytes = (dllPath.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(hProcess, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) return false;
    if (!WriteProcessMemory(hProcess, remote, dllPath.c_str(), bytes, nullptr)) {
        VirtualFreeEx(hProcess, remote, 0, MEM_RELEASE);
        return false;
    }
    auto loadLib = reinterpret_cast<PAPCFUNC>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));
    if (!loadLib) {
        VirtualFreeEx(hProcess, remote, 0, MEM_RELEASE);
        return false;
    }
    if (QueueUserAPC(loadLib, hThread, reinterpret_cast<ULONG_PTR>(remote)) == 0) {
        VirtualFreeEx(hProcess, remote, 0, MEM_RELEASE);
        return false;
    }
    return true;  // queued only; caller verifies the load after resume
}

}  // namespace srgb
