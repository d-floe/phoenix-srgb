#pragma once
//
// phoenix-srgb: narrowly targeted IAT patch.
//
// Adapted verbatim (logic unchanged) from Phoenix Themes' PatchIatFunction. Walks
// the import directory of a GIVEN module and overwrites the single thunk for
// <targetDll>!<targetFunc>, returning the original pointer. The caller passes
// Discord.exe (GetModuleHandleW(nullptr)) and "d3d11.dll"/"D3D11CreateDevice" -
// the exact import verified present in the current Discord build. No other module
// or function is touched (no broad, process-wide patching).

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstring>

namespace srgb {

inline bool PatchIatFunction(HMODULE module, const char* targetDll, const char* targetFunc,
                             void* hookFn, void** origOut) {
    if (!module) return false;
    auto* base = reinterpret_cast<BYTE*>(module);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;

    auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
    for (; desc->Name != 0; ++desc) {
        const char* dllName = reinterpret_cast<const char*>(base + desc->Name);
        if (_stricmp(dllName, targetDll) != 0) continue;

        auto* origThunk = reinterpret_cast<IMAGE_THUNK_DATA*>(
            base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
        auto* thunk = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->FirstThunk);

        for (; origThunk->u1.AddressOfData != 0; ++origThunk, ++thunk) {
            if (IMAGE_SNAP_BY_ORDINAL(origThunk->u1.Ordinal)) continue;
            auto* imp = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + origThunk->u1.AddressOfData);
            if (strcmp(reinterpret_cast<const char*>(imp->Name), targetFunc) == 0) {
                DWORD oldProt = 0;
                if (VirtualProtect(&thunk->u1.Function, sizeof(void*), PAGE_READWRITE, &oldProt)) {
                    if (origOut) *origOut = reinterpret_cast<void*>(thunk->u1.Function);
                    thunk->u1.Function = reinterpret_cast<ULONG_PTR>(hookFn);
                    DWORD tmp = 0;
                    VirtualProtect(&thunk->u1.Function, sizeof(void*), oldProt, &tmp);
                    return true;
                }
            }
        }
    }
    return false;
}

}  // namespace srgb
