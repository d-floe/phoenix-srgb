// phoenix-srgb: minimal, loader-safe DLL initialization.
//
// DLL_PROCESS_ATTACH does ONLY loader-safe, must-be-early work:
//   - pin self so the hooks can never be unmapped while installed;
//   - set the log callback (pointer store);
//   - read the enable flag from the environment (GetEnvironmentVariableW, no I/O);
//   - install the Discord.exe!d3d11.dll!D3D11CreateDevice IAT patch synchronously.
// No file I/O, no LoadLibrary, no thread creation/wait, no COM init -> no loader-
// lock hazard. The IAT patch is installed in-sequence (under Early-Bird APC it runs
// before Discord's entry point), so interception precedes the first device creation.

#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "d3d11_lut_hook.hpp"
#include "iat_patch.hpp"
#include "bypass_config.hpp"
#include "bypass_log.hpp"
#include "init_status.hpp"

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);

        // Pin in-process: the vtable slot and IAT thunk point into this module for
        // the process lifetime, so it must never be unmapped by a FreeLibrary.
        HMODULE pinned = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&DllMain), &pinned);

        srgb::SetLogCallback(&srgb::WriteLog);                 // pointer store only
        srgb::SetIdentityLutEnabled(srgb::IsBypassEnabledFromEnv());  // env read; atomic store

        // Patch ONLY Discord.exe's imported d3d11.dll!D3D11CreateDevice. No file I/O
        // here (log file is deferred to first device creation, outside the lock).
        bool restoreOk = true;
        bool patched = srgb::PatchIatFunction(
            GetModuleHandleW(nullptr), "d3d11.dll", "D3D11CreateDevice",
            srgb::GetCreateDeviceHookPtr(), srgb::GetCreateDeviceOrigSlot(), &restoreOk);
        // Capture the error immediately (best-effort: meaningful when the failure was
        // a VirtualProtect denial; may be stale when the target import is simply not
        // present in this build). Publish the result over the loader-safe shared
        // section so the launcher can tell "patch installed" from "patch failed" even
        // though no hooked callback will run when the patch itself fails. When the
        // patch installed but restoring the thunk page protection failed, that is NOT
        // a failure (the hook is live) -- it is recorded advisorily via lastError, as
        // DllMain cannot write to the log file.
        DWORD gle;
        if (!patched)        gle = GetLastError();
        else if (!restoreOk) gle = srgb::kRestoreProtectFailed;
        else                 gle = 0u;
        srgb::PublishInitStatus(patched ? srgb::kInitIatPatched : srgb::kInitIatFailed, gle);
    }
    return TRUE;
}
