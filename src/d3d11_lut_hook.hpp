#pragma once
//
// phoenix-srgb: standalone slot-6-only D3D11 interception.
//
// Adapted from the verified Phoenix Themes d3d_theme_hook.hpp, reduced to ONLY the
// identity-LUT path. All theme/wallpaper/MinHook/DXGI-factory/context machinery is
// removed. The preserved, verified behaviors (per the architecture audits):
//   - per-vtable original-function bookkeeping (NOT a single global pointer);
//   - the original CreateTexture3D pointer is published BEFORE slot 6 is patched,
//     and the record is never removed, so an in-flight detour always resolves a
//     valid original;
//   - the substitution swaps ONLY pInitialData to a process-lifetime identity
//     buffer, forwards pDesc/HRESULT/*ppTexture3D verbatim, and forwards the
//     caller's original data on any failure (no exception crosses the COM boundary).
//
// Interception chain: Discord.exe's imported d3d11.dll!D3D11CreateDevice is
// IAT-patched (see iat_patch.hpp) to Hooked_D3D11CreateDevice, which patches the
// resulting device's vtable slot 6 (CreateTexture3D, asserted by vtable_check.c)
// to Hooked_CreateTexture3D. Slot 6 is patched via VirtualProtect - no MinHook.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>

#include "identity_lut.hpp"

namespace srgb {

using LogFn = void (*)(const std::string&);

// ID3D11Device vtable slot for CreateTexture3D. vtable_check.c static-asserts this
// by offsetof against the SDK's ID3D11DeviceVtbl, so a wrong index fails the build.
constexpr size_t kIdxDevCreateTexture3D = 6;

using PFN_CreateTexture3D = HRESULT(STDMETHODCALLTYPE*)(
    ID3D11Device*, const D3D11_TEXTURE3D_DESC*, const D3D11_SUBRESOURCE_DATA*, ID3D11Texture3D**);
using PFN_D3D11CreateDevice = HRESULT(WINAPI*)(
    IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT,
    ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);

namespace detail {

inline SRWLOCK g_lock = SRWLOCK_INIT;
inline LogFn g_log = nullptr;

inline PFN_D3D11CreateDevice g_origD3D11CreateDevice = nullptr;

// Per-vtable original CreateTexture3D. Keyed by the device's vtable pointer so
// multiple device instances (which share a vtable) map to one entry, while
// genuinely distinct vtables (hardware + WARP fallback, device-lost recreation)
// each get their own. Never collapsed to a single global pointer.
inline std::unordered_map<void**, PFN_CreateTexture3D> g_devOrigs;

inline std::atomic<bool> g_identityLutEnabled{false};
inline std::atomic<uint64_t> g_identitySubstitutions{0};
inline volatile LONG g_loggedArmed = 0;
inline volatile LONG g_loggedActiveFail = 0;
inline volatile LONG g_loggedMismatch = 0;
inline volatile LONG g_loggedSlotFail = 0;
inline volatile LONG g_loggedInitFail = 0;

inline void Log(const std::string& msg) { if (g_log) g_log(msg); }

inline PFN_CreateTexture3D GetDevOrig(ID3D11Device* self) {
    void** vtbl = *reinterpret_cast<void***>(self);
    AcquireSRWLockShared(&g_lock);
    auto it = g_devOrigs.find(vtbl);
    PFN_CreateTexture3D out = (it != g_devOrigs.end()) ? it->second : nullptr;
    ReleaseSRWLockShared(&g_lock);
    return out;
}

inline bool PatchSlot(void** vtable, size_t idx, void* hookFn, void*& prevOut) {
    prevOut = vtable[idx];
    if (prevOut == hookFn) return true;
    DWORD oldProt = 0;
    if (!VirtualProtect(&vtable[idx], sizeof(void*), PAGE_READWRITE, &oldProt)) return false;
    vtable[idx] = hookFn;
    DWORD tmp = 0;
    VirtualProtect(&vtable[idx], sizeof(void*), oldProt, &tmp);
    return true;
}

// Best-effort rollback: restore the genuine original ONLY while the slot still
// points at our detour (so a component that patched over us is never clobbered).
inline void RestoreSlotIfOurs(void** vtable, size_t idx, void* ourHook, void* genuineOrig) {
    if (vtable[idx] != ourHook) return;
    DWORD oldProt = 0;
    if (!VirtualProtect(&vtable[idx], sizeof(void*), PAGE_READWRITE, &oldProt)) return;
    vtable[idx] = genuineOrig;
    DWORD tmp = 0;
    VirtualProtect(&vtable[idx], sizeof(void*), oldProt, &tmp);
}

// The identity-LUT substitution point. Swaps ONLY the initial-data pointer to the
// process-lifetime identity buffer when enabled AND the exact display-color
// descriptor matches, leaving pDesc and every other argument untouched, then calls
// the genuine CreateTexture3D and forwards its HRESULT/*ppTexture3D verbatim.
// Accounting is post-hoc and read-only. No exception crosses this COM boundary.
inline HRESULT STDMETHODCALLTYPE Hooked_CreateTexture3D(
    ID3D11Device* self, const D3D11_TEXTURE3D_DESC* pDesc,
    const D3D11_SUBRESOURCE_DATA* pInitialData, ID3D11Texture3D** ppTexture3D) {
    PFN_CreateTexture3D orig = GetDevOrig(self);
    if (!orig) return E_FAIL;  // unreachable: record is published before this slot is patched

    const D3D11_SUBRESOURCE_DATA* passInit = pInitialData;
    D3D11_SUBRESOURCE_DATA identitySub{};
    bool willSubstitute = false;
    bool lutLikeNonMatch = false;

    if (g_identityLutEnabled.load(std::memory_order_acquire) && pDesc) {
        try {
            if (IsDisplayColorLutDesc(*pDesc, pInitialData)) {
                const uint8_t* data = IdentityLutData();  // fixed static BSS, noexcept
                if (data) {
                    identitySub.pSysMem = data;
                    identitySub.SysMemPitch = kLutRowPitch;
                    identitySub.SysMemSlicePitch = kLutSlicePitch;
                    passInit = &identitySub;
                    willSubstitute = true;
                } else if (InterlockedCompareExchange(&g_loggedInitFail, 1, 0) == 0) {
                    Log("phoenix-srgb: identity buffer init failed; forwarding original LUT data");
                }
            } else if (IsLutLike(*pDesc)) {
                lutLikeNonMatch = true;
            }
        } catch (...) {
            passInit = pInitialData;  // forward original on any failure
            willSubstitute = false;
            if (InterlockedCompareExchange(&g_loggedInitFail, 1, 0) == 0) {
                Log("phoenix-srgb: substitution preparation failed; forwarding original LUT data");
            }
        }
    }

    HRESULT hr = orig(self, pDesc, passInit, ppTexture3D);

    if (willSubstitute) {
        if (SUCCEEDED(hr) && ppTexture3D && *ppTexture3D) {
            if (g_identitySubstitutions.fetch_add(1, std::memory_order_acq_rel) == 0) {
                char buf[192] = {};
                snprintf(buf, sizeof(buf),
                         "phoenix-srgb ACTIVE: substituted identity LUT (resource=%p, 33x33x33 R16G16B16A16_UNORM)",
                         static_cast<void*>(*ppTexture3D));
                Log(buf);
            }
        } else if (InterlockedCompareExchange(&g_loggedActiveFail, 1, 0) == 0) {
            char buf[160] = {};
            snprintf(buf, sizeof(buf),
                     "phoenix-srgb: identity substitution attempted but CreateTexture3D failed (hr=0x%08lX)",
                     static_cast<unsigned long>(hr));
            Log(buf);
        }
    } else if (lutLikeNonMatch && g_identitySubstitutions.load(std::memory_order_acquire) == 0) {
        if (InterlockedCompareExchange(&g_loggedMismatch, 1, 0) == 0) {
            Log("phoenix-srgb: a LUT-like Texture3D (33x33x33 R16G16B16A16_UNORM, immutable) was created "
                "but did not match the expected display-color descriptor; it was not substituted");
        }
    }
    return hr;
}

// Patch ONLY slot 6 of the device vtable. Publishes the genuine original into
// g_devOrigs BEFORE patching, under the exclusive lock; the record is never
// removed, so any detour that becomes reachable always resolves its original.
inline void HookDeviceVtable(ID3D11Device* dev) {
    if (!dev) return;
    void** vtbl = *reinterpret_cast<void***>(dev);
    AcquireSRWLockExclusive(&g_lock);
    if (g_devOrigs.find(vtbl) == g_devOrigs.end()) {
        void* o6 = vtbl[kIdxDevCreateTexture3D];
        // Guard against re-reading our own detour as the "original" (idempotent re-entry).
        if (o6 != reinterpret_cast<void*>(&Hooked_CreateTexture3D)) {
            g_devOrigs[vtbl] = reinterpret_cast<PFN_CreateTexture3D>(o6);  // publish BEFORE patch
            void* prev = nullptr;
            if (PatchSlot(vtbl, kIdxDevCreateTexture3D, reinterpret_cast<void*>(&Hooked_CreateTexture3D), prev)) {
                Log("Hooked ID3D11Device CreateTexture3D (slot 6)");
            } else {
                // Record retained on purpose; feature simply stays inactive for this vtable.
                if (InterlockedCompareExchange(&g_loggedSlotFail, 1, 0) == 0) {
                    Log("phoenix-srgb: CreateTexture3D slot patch failed; feature inactive");
                }
            }
        }
    }
    ReleaseSRWLockExclusive(&g_lock);
}

inline HRESULT WINAPI Hooked_D3D11CreateDevice(
    IDXGIAdapter* pAdapter, D3D_DRIVER_TYPE driverType, HMODULE software, UINT flags,
    const D3D_FEATURE_LEVEL* pFeatureLevels, UINT featureLevels, UINT sdkVersion,
    ID3D11Device** ppDevice, D3D_FEATURE_LEVEL* pFeatureLevel, ID3D11DeviceContext** ppImmediateContext) {
    if (!g_origD3D11CreateDevice) return E_FAIL;
    HRESULT hr = g_origD3D11CreateDevice(
        pAdapter, driverType, software, flags, pFeatureLevels, featureLevels,
        sdkVersion, ppDevice, pFeatureLevel, ppImmediateContext);
    if (SUCCEEDED(hr) && ppDevice && *ppDevice) {
        // First-device log kept out of the loader lock (this runs when Discord
        // creates its device, well after DllMain).
        if (g_identityLutEnabled.load(std::memory_order_acquire) &&
            InterlockedCompareExchange(&g_loggedArmed, 1, 0) == 0) {
            Log("phoenix-srgb enabled; awaiting display-color LUT creation");
        }
        HookDeviceVtable(*ppDevice);
    }
    return hr;
}

}  // namespace detail

// ---- Public API -------------------------------------------------------------

inline void SetLogCallback(LogFn fn) { detail::g_log = fn; }

// Arm/disarm the bypass. Pure atomic store (loader-lock safe). Default OFF.
inline void SetIdentityLutEnabled(bool on) {
    detail::g_identityLutEnabled.store(on, std::memory_order_release);
}

inline void* GetCreateDeviceHookPtr() { return reinterpret_cast<void*>(&detail::Hooked_D3D11CreateDevice); }
inline void** GetCreateDeviceOrigSlot() { return reinterpret_cast<void**>(&detail::g_origD3D11CreateDevice); }

inline uint64_t IdentitySubstitutionCount() {
    return detail::g_identitySubstitutions.load(std::memory_order_acquire);
}

}  // namespace srgb
