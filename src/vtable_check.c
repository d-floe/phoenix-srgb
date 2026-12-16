/*
 * phoenix-srgb: build-time verification of the ID3D11Device vtable slot the DLL
 * patches (CreateTexture3D). Compiled as C so the SDK header exposes its C-style
 * vtable struct (ID3D11DeviceVtbl), which lists every method - inherited ones
 * included - in vtable order. offsetof(ID3D11DeviceVtbl, Method)/sizeof(void*) is
 * the method's absolute slot. Nothing here executes; a wrong index fails the build
 * instead of patching the wrong method at run time.
 *
 * Only CreateTexture3D (slot 6) is relevant to the identity-LUT bypass; the
 * theme-only slots from the Phoenix original are intentionally not asserted here.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stddef.h>
#include <d3d11.h>

#define SLOT(vtbl, member) (offsetof(vtbl, member) / sizeof(void*))
#define CHECK(vtbl, member, idx) \
    _Static_assert(SLOT(vtbl, member) == (idx), #vtbl "::" #member " vtable slot mismatch")

/* Must match kIdxDevCreateTexture3D in src/d3d11_lut_hook.hpp. */
CHECK(ID3D11DeviceVtbl, CreateTexture3D, 6);

/* Keeps the translation unit non-empty. */
int srgb_vtable_check_ok = 1;
