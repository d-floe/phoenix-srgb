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

// Returns true iff the thunk was overwritten (the patch is installed). The patch's
// success is reported SEPARATELY from the page-protection restore: when `restoreOk`
// is provided, *restoreOk is set to whether the protection was restored to its
// previous value. A restore failure does NOT fail the patch (the patch is already
// live and must not be rolled back), but it is no longer silently ignored.
inline bool PatchIatFunction(HMODULE module, const char* targetDll, const char* targetFunc,
                             void* hookFn, void** origOut, bool* restoreOk = nullptr) {
    if (restoreOk) *restoreOk = true;  // vacuously true until a restore is attempted
    if (!module || !targetDll || !targetFunc) return false;
    auto* base = reinterpret_cast<BYTE*>(module);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    // Bound every subsequent read to the loaded image [base, base+SizeOfImage).
    // rvaOk(rva, need) is true only when [rva, rva+need) lies fully inside the
    // image, computed without pointer/integer overflow (need <= SizeOfImage - rva).
    const DWORD sizeOfImage = nt->OptionalHeader.SizeOfImage;
    auto rvaOk = [sizeOfImage](DWORD rva, size_t need) -> bool {
        return rva != 0 && rva <= sizeOfImage && need <= static_cast<size_t>(sizeOfImage - rva);
    };

    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!rvaOk(dir.VirtualAddress, sizeof(IMAGE_IMPORT_DESCRIPTOR))) return false;

    const size_t targetDllLen = strlen(targetDll);
    const size_t targetFuncLen = strlen(targetFunc);
    DWORD descRva = dir.VirtualAddress;
    for (;; descRva += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
        if (!rvaOk(descRva, sizeof(IMAGE_IMPORT_DESCRIPTOR))) break;  // ran off the table
        auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + descRva);
        if (desc->Name == 0) break;  // end of import descriptors
        // Bound the whole _stricmp read extent: it compares at most
        // strlen(targetDll)+1 bytes of dllName (stopping at targetDll's null), so
        // require that many bytes in-image (mirrors the function-name bound below).
        if (!rvaOk(desc->Name, targetDllLen + 1)) continue;
        const char* dllName = reinterpret_cast<const char*>(base + desc->Name);
        if (_stricmp(dllName, targetDll) != 0) continue;

        // Fail closed when the Import Name Table is unavailable: in a LOADED image
        // FirstThunk already holds RESOLVED function addresses, so it must NEVER be
        // walked as an import-name table. Without a valid OriginalFirstThunk we
        // cannot match by name safely, so we refuse (the caller reports hook-failed,
        // and the bypass stays inactive -- the safe default).
        if (desc->OriginalFirstThunk == 0) return false;

        DWORD oftRva = desc->OriginalFirstThunk;
        DWORD ftRva  = desc->FirstThunk;
        for (;; oftRva += sizeof(IMAGE_THUNK_DATA), ftRva += sizeof(IMAGE_THUNK_DATA)) {
            if (!rvaOk(oftRva, sizeof(IMAGE_THUNK_DATA)) ||
                !rvaOk(ftRva,  sizeof(IMAGE_THUNK_DATA))) break;
            auto* origThunk = reinterpret_cast<IMAGE_THUNK_DATA*>(base + oftRva);
            auto* thunk     = reinterpret_cast<IMAGE_THUNK_DATA*>(base + ftRva);
            if (origThunk->u1.AddressOfData == 0) break;  // end of thunk array
            if (IMAGE_SNAP_BY_ORDINAL(origThunk->u1.Ordinal)) continue;
            DWORD nameRva = static_cast<DWORD>(origThunk->u1.AddressOfData);
            // IMAGE_IMPORT_BY_NAME = WORD Hint; char Name[]. Require the hint plus
            // at least strlen(targetFunc)+1 bytes so the strcmp below stays in-image.
            DWORD impNameRva = nameRva + static_cast<DWORD>(offsetof(IMAGE_IMPORT_BY_NAME, Name));
            if (!rvaOk(nameRva, offsetof(IMAGE_IMPORT_BY_NAME, Name)) ||
                !rvaOk(impNameRva, targetFuncLen + 1)) continue;
            const char* impName = reinterpret_cast<const char*>(base + impNameRva);
            if (strcmp(impName, targetFunc) == 0) {
                DWORD oldProt = 0;
                if (VirtualProtect(&thunk->u1.Function, sizeof(void*), PAGE_READWRITE, &oldProt)) {
                    if (origOut) *origOut = reinterpret_cast<void*>(thunk->u1.Function);
                    thunk->u1.Function = reinterpret_cast<ULONG_PTR>(hookFn);
                    DWORD tmp = 0;
                    // Restore the previous page protection. The patch is ALREADY
                    // installed at this point; a restore failure does not undo it
                    // (and we must not "roll back" a live, in-use thunk), so we do
                    // not fail the patch -- but we also do not silently claim full
                    // success: report the restore outcome via *restoreOk if asked.
                    BOOL restored = VirtualProtect(&thunk->u1.Function, sizeof(void*), oldProt, &tmp);
                    if (restoreOk) *restoreOk = (restored != FALSE);
                    return true;
                }
            }
        }
        return false;  // target DLL found but function not present -> fail closed
    }
    return false;
}

}  // namespace srgb
