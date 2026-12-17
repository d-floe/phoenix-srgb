#pragma once
//
// phoenix-srgb: cross-process DLL-initialization status channel.
//
// Problem it solves: if DllMain's IAT patch of Discord.exe fails (e.g. a future
// build delay-loads or dynamically resolves D3D11CreateDevice), g_origD3D11Create-
// Device stays null and Hooked_D3D11CreateDevice never runs -- so NO later callback
// is guaranteed to execute, and the absence of a log line is ambiguous with "patch
// fine, device not yet created." We therefore need a signal written DURING DllMain.
//
// Mechanism: a tiny, fixed-size, pagefile-backed named section (NOT file I/O). The
// launcher creates it before resuming the child; the DLL, during DllMain, OPENS it
// (never creates) and records the patch result with plain memory writes, publishing
// a `ready` sentinel last. The launcher reads it afterward. This is loader-safe:
//   - no file I/O, no wait, no thread creation, no LoadLibrary, no COM;
//   - OpenFileMappingW/MapViewOfFile on a data (pagefile) section do not invoke the
//     loader and only touch kernel32 (already initialized before our DLL loads);
//   - the name is formatted into a stack buffer (no heap).
// If the launcher did not create the section (any other injection path), the DLL's
// OpenFileMappingW simply fails and the publish is silently skipped -- no behavior
// change, the feature still works, only the diagnostic is unavailable.
//
// The pure pieces (name formatting, tri-state interpretation) are unit-tested; the
// Win32 publish/create glue is thin and exercised only at runtime (Phase 2B).

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cwchar>   // swprintf

namespace srgb {

inline constexpr uint32_t kInitStatusMagic = 0x53524742u;  // 'SRGB'
inline constexpr uint32_t kInitStatusVersion = 1u;

// Patch-result codes stored in SrgbInitStatus::status.
inline constexpr LONG kInitUnknown = 0;     // section created, DLL has not written yet
inline constexpr LONG kInitIatPatched = 1;  // PatchIatFunction succeeded
inline constexpr LONG kInitIatFailed = 2;   // PatchIatFunction returned false

// Sentinel stored in SrgbInitStatus::lastError when status == kInitIatPatched to
// record that the IAT patch installed correctly BUT restoring the thunk page's
// previous protection failed. This is advisory only: the patch is live and the
// hook is active (the state is NOT a failure), so InterpretInitStatus still maps
// it to Installed; it distinguishes "patch installed" from "protection restored"
// without changing the launcher's go/no-go decision. DllMain cannot write to the
// log file (loader-lock), so this channel is how that restore outcome is reported.
inline constexpr uint32_t kRestoreProtectFailed = 0xFFFFFFFFu;

// Fixed POD mapped into the shared section. Single writer (DLL), single reader
// (launcher). `ready` is written last (release) so a reader that observes ready==1
// sees a fully-populated payload.
struct SrgbInitStatus {
    uint32_t magic;
    uint32_t version;
    volatile LONG ready;   // 0 until the DLL has finished writing
    LONG status;           // kInit*
    uint32_t lastError;    // best-effort GetLastError() when status == kInitIatFailed
    uint32_t reserved;
};

// Tri-state the launcher reports. Inconclusive covers: section never created, DLL
// never wrote (ready==0), stale/garbage contents, or an unknown status code.
enum class InitState { Installed, Failed, Inconclusive };

// Pure: derive the tri-state from a (possibly zero/garbage) status view.
inline InitState InterpretInitStatus(const SrgbInitStatus& s) {
    if (s.magic != kInitStatusMagic) return InitState::Inconclusive;
    if (s.version != kInitStatusVersion) return InitState::Inconclusive;
    if (s.ready == 0) return InitState::Inconclusive;
    if (s.status == kInitIatPatched) return InitState::Installed;
    if (s.status == kInitIatFailed) return InitState::Failed;
    return InitState::Inconclusive;
}

// Pure: build the per-pid section name into a caller-provided buffer (no heap).
// Returns false if the buffer is too small. Both launcher and DLL derive the same
// name from the child's pid (the DLL uses GetCurrentProcessId()).
inline bool BuildInitStatusName(wchar_t* out, size_t cap, DWORD pid) {
    if (!out || cap == 0) return false;
    int n = swprintf(out, cap, L"Local\\phoenix-srgb-status-%lu", static_cast<unsigned long>(pid));
    return n > 0 && static_cast<size_t>(n) < cap;
}

// DLL side. Loader-safe: stack buffer, kernel32-only, no I/O/wait/thread/heap.
// Opens the launcher-created section and records the patch result, publishing
// `ready` last. All failures are swallowed (diagnostics are best-effort).
inline void PublishInitStatus(LONG status, DWORD lastError) noexcept {
    wchar_t name[64];
    if (!BuildInitStatusName(name, 64, GetCurrentProcessId())) return;
    HANDLE map = OpenFileMappingW(FILE_MAP_WRITE, FALSE, name);
    if (!map) return;  // launcher did not create it -> no diagnostic channel; skip.
    void* view = MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, sizeof(SrgbInitStatus));
    if (view) {
        auto* s = static_cast<SrgbInitStatus*>(view);
        s->magic = kInitStatusMagic;
        s->version = kInitStatusVersion;
        s->status = status;
        s->lastError = lastError;
        s->reserved = 0;
        MemoryBarrier();                  // payload before the ready flag
        InterlockedExchange(&s->ready, 1);
        UnmapViewOfFile(view);
    }
    CloseHandle(map);
}

}  // namespace srgb
