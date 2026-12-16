#pragma once
//
// phoenix-srgb: identity display-color LUT (standalone).
//
// Provenance: this is the verified identity-LUT implementation extracted from the
// Phoenix Themes project's src/identity_lut.hpp (Phase N S0-S4, proven correct:
// baseline == display transform, enabled == sRGB passthrough within +/-1 code on
// 20 tested patches). The ONLY change from the original is the namespace
// (phoenix_d3d -> srgb). Geometry, format, node generation, descriptor matching,
// and substitution semantics are byte-for-byte preserved so the prior validation
// carries over.
//
// Discord Phoenix's `discord_display_color` pixel shader samples an immutable
// 33x33x33 R16G16B16A16_UNORM 3D texture (register t4) to apply a global
// sRGB->monitor ICC conversion to the whole composited frame. The shader feeds
// straight-alpha RGB through standard half-texel cLUT addressing and samples with
// linear filtering (MIN_MAG_MIP_LINEAR), doing no other color op. A LUT whose node
// (x,y,z) stores exactly (x/32, y/32, z/32) makes the sampled value equal the
// input: an identity pass-through that bypasses the ICC conversion.
//
// This header is PURE and header-only so it can be unit-tested directly,
// independent of any live D3D device. It builds the identity texels and decides,
// from the creation descriptor alone, whether a given CreateTexture3D call is the
// display-color LUT. It performs NO substitution by itself and holds NO opt-in
// state. The identity buffer is a fixed static BSS array filled once by a noexcept
// initializer. Nothing here reads or copies Discord's own LUT texels.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>

#include <cstdint>
#include <cstring>
#include <mutex>

namespace srgb {

// Verified display-color LUT geometry: 33 nodes per axis, endpoints inclusive
// (0 and 1), 8 bytes/texel (RGBA16), tightly packed (no row/slice padding):
// row pitch 264, slice pitch 8712.
inline constexpr unsigned kLutN = 33;
inline constexpr unsigned kLutBytesPerTexel = 8;                         // R16G16B16A16
inline constexpr unsigned kLutRowPitch = kLutN * kLutBytesPerTexel;      // 264
inline constexpr unsigned kLutSlicePitch = kLutRowPitch * kLutN;         // 8712
inline constexpr unsigned kLutTexels = kLutN * kLutN * kLutN;            // 35937
inline constexpr unsigned kLutTotalBytes = kLutSlicePitch * kLutN;       // 287496

// One channel's identity value for grid index idx in [0, kLutN-1], as a 16-bit
// UNORM code: round(idx/32 * 65535). Integer round-half-up: (idx*65535 + 16)/32.
// Endpoints exact: node 0 -> 0, node 32 -> 65535; midpoint node 16 -> 32768.
inline uint16_t IdentityNode16(unsigned idx) {
    return static_cast<uint16_t>((idx * 65535u + 16u) / 32u);
}

// Fill dst (>= kLutTotalBytes) with the identity LUT in the exact memory layout
// an immutable Texture3D expects for pitches (264, 8712): texel (x,y,z) at byte
// offset z*slice + y*row + x*8, storing R=node(x), G=node(y), B=node(z),
// A=0xFFFF. Axis->channel mapping matches the shader (texcoord.x==R indexes the
// Width axis, .y==G Height, .z==B Depth). The LUT alpha is never sampled by the
// shader; 0xFFFF mirrors the observed original. Pure integer writes - noexcept.
inline void BuildIdentityLut(uint8_t* dst) noexcept {
    for (unsigned z = 0; z < kLutN; ++z) {
        for (unsigned y = 0; y < kLutN; ++y) {
            uint8_t* row = dst + static_cast<size_t>(z) * kLutSlicePitch +
                           static_cast<size_t>(y) * kLutRowPitch;
            for (unsigned x = 0; x < kLutN; ++x) {
                uint16_t texel[4] = {IdentityNode16(x), IdentityNode16(y), IdentityNode16(z), 0xFFFFu};
                std::memcpy(row + static_cast<size_t>(x) * kLutBytesPerTexel, texel, sizeof(texel));
            }
        }
    }
}

// Process-lifetime pointer to the identity texels. Fixed static BSS storage (no
// heap, so no std::bad_alloc is possible), zero-initialised at load and filled
// exactly once via call_once by the noexcept builder. The outer try/catch guards
// the only remaining throw site (call_once's own pathological std::system_error):
// on failure it returns nullptr so the hook forwards the caller's original LUT
// data unchanged. Declared noexcept - no exception can escape across the COM hook.
inline const uint8_t* IdentityLutData() noexcept {
    static uint8_t buf[kLutTotalBytes];
    static std::once_flag once;
    try {
        std::call_once(once, [] { BuildIdentityLut(buf); });
    } catch (...) {
        return nullptr;
    }
    return buf;
}

// Exact validated descriptor tuple of the display-color LUT. All fields must
// match before any substitution is considered. Deliberately strict (exact
// BindFlags, exact pitches) so unrelated 3D textures are never matched.
inline bool IsDisplayColorLutDesc(const D3D11_TEXTURE3D_DESC& d, const D3D11_SUBRESOURCE_DATA* init) {
    return d.Width == kLutN && d.Height == kLutN && d.Depth == kLutN &&
           d.MipLevels == 1 &&
           d.Format == DXGI_FORMAT_R16G16B16A16_UNORM &&
           d.Usage == D3D11_USAGE_IMMUTABLE &&
           d.BindFlags == D3D11_BIND_SHADER_RESOURCE &&
           init != nullptr && init->pSysMem != nullptr &&
           init->SysMemPitch == kLutRowPitch &&
           init->SysMemSlicePitch == kLutSlicePitch;
}

// Conjunction of the three most distinctive display-color LUT traits: 33^3
// geometry AND R16G16B16A16_UNORM AND IMMUTABLE. A LUT-like texture that
// nonetheless fails the exact match above is a suspicious near-miss worth a
// one-shot diagnostic (never a substitution).
inline bool IsLutLike(const D3D11_TEXTURE3D_DESC& d) {
    return d.Width == kLutN && d.Height == kLutN && d.Depth == kLutN &&
           d.Format == DXGI_FORMAT_R16G16B16A16_UNORM &&
           d.Usage == D3D11_USAGE_IMMUTABLE;
}

// The hook's decision: substitute only when the feature is enabled AND the call
// is the display-color LUT. When this is false the hook forwards the caller's
// original pInitialData unchanged.
inline bool ShouldSubstituteIdentityLut(bool enabled, const D3D11_TEXTURE3D_DESC* d,
                                        const D3D11_SUBRESOURCE_DATA* init) {
    return enabled && d != nullptr && IsDisplayColorLutDesc(*d, init);
}

}  // namespace srgb
