// phoenix-srgb: offline unit tests. Pure; no live D3D device, no process launch,
// no injection. Returns nonzero on the first failure.

#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "../src/identity_lut.hpp"
#include "../src/bypass_config.hpp"
#include "../src/discovery.hpp"
#include "../src/init_status.hpp"

// ---- Identity LUT -----------------------------------------------------------
static bool RunIdentityLutTests() {
    using namespace srgb;

    static_assert(kLutN == 33, "kLutN");
    static_assert(kLutBytesPerTexel == 8, "kLutBytesPerTexel");
    static_assert(kLutRowPitch == 264, "kLutRowPitch");
    static_assert(kLutSlicePitch == 8712, "kLutSlicePitch");
    static_assert(kLutTexels == 35937, "kLutTexels");
    static_assert(kLutTotalBytes == 287496, "kLutTotalBytes");
    static_assert((size_t)32 * kLutSlicePitch + (size_t)32 * kLutRowPitch +
                  (size_t)32 * kLutBytesPerTexel + kLutBytesPerTexel == kLutTotalBytes,
                  "last texel offset");

    if (IdentityNode16(0) != 0 || IdentityNode16(32) != 65535 || IdentityNode16(16) != 32768 ||
        IdentityNode16(8) != 16384 || IdentityNode16(24) != 49151) {
        printf("FAIL: identity-lut nodes\n"); return false;
    }

    std::vector<uint8_t> lut(kLutTotalBytes, 0);
    BuildIdentityLut(lut.data());
    // Endpoints and channel ordering at a few texels.
    auto texel = [&](unsigned x, unsigned y, unsigned z, uint16_t out[4]) {
        size_t off = (size_t)z * kLutSlicePitch + (size_t)y * kLutRowPitch + (size_t)x * kLutBytesPerTexel;
        memcpy(out, lut.data() + off, 8);
    };
    uint16_t t[4];
    texel(0, 0, 0, t);
    if (t[0] != 0 || t[1] != 0 || t[2] != 0 || t[3] != 0xFFFF) { printf("FAIL: lut origin\n"); return false; }
    texel(32, 32, 32, t);
    if (t[0] != 65535 || t[1] != 65535 || t[2] != 65535 || t[3] != 0xFFFF) { printf("FAIL: lut max\n"); return false; }
    texel(32, 0, 0, t);  // R axis = Width = x
    if (t[0] != 65535 || t[1] != 0 || t[2] != 0) { printf("FAIL: lut R axis\n"); return false; }
    texel(0, 0, 16, t);  // B axis = Depth = z
    if (t[2] != 32768 || t[0] != 0 || t[1] != 0) { printf("FAIL: lut B axis mid\n"); return false; }

    if (IdentityLutData() == nullptr) { printf("FAIL: IdentityLutData null\n"); return false; }

    // Descriptor matching.
    D3D11_TEXTURE3D_DESC d{};
    d.Width = d.Height = d.Depth = kLutN; d.MipLevels = 1;
    d.Format = DXGI_FORMAT_R16G16B16A16_UNORM;
    d.Usage = D3D11_USAGE_IMMUTABLE;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = lut.data();
    init.SysMemPitch = kLutRowPitch;
    init.SysMemSlicePitch = kLutSlicePitch;

    if (!IsDisplayColorLutDesc(d, &init)) { printf("FAIL: exact desc should match\n"); return false; }
    if (!IsLutLike(d)) { printf("FAIL: lut-like should match\n"); return false; }
    if (!ShouldSubstituteIdentityLut(true, &d, &init)) { printf("FAIL: should substitute when enabled\n"); return false; }
    if (ShouldSubstituteIdentityLut(false, &d, &init)) { printf("FAIL: must not substitute when disabled\n"); return false; }

    // Near-miss variations must NOT exact-match.
    { auto x = d; x.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
      if (IsDisplayColorLutDesc(x, &init)) { printf("FAIL: bindflags near-miss matched\n"); return false; } }
    { auto x = d; x.Usage = D3D11_USAGE_DEFAULT;
      if (IsDisplayColorLutDesc(x, &init)) { printf("FAIL: usage near-miss matched\n"); return false; } }
    { auto x = d; x.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      if (IsDisplayColorLutDesc(x, &init) || IsLutLike(x)) { printf("FAIL: format near-miss matched\n"); return false; } }
    { auto x = d; x.Width = 32;
      if (IsDisplayColorLutDesc(x, &init) || IsLutLike(x)) { printf("FAIL: geometry near-miss matched\n"); return false; } }
    { D3D11_SUBRESOURCE_DATA b = init; b.SysMemPitch = 256;
      if (IsDisplayColorLutDesc(d, &b)) { printf("FAIL: pitch near-miss matched\n"); return false; } }
    if (IsDisplayColorLutDesc(d, nullptr)) { printf("FAIL: null init matched\n"); return false; }

    printf("PASS: identity_lut unit tests\n");
    return true;
}

// ---- Environment flag -------------------------------------------------------
static bool RunConfigTests() {
    using namespace srgb;
    const wchar_t* yes[] = {L"1", L"true", L"TRUE", L"On", L"yes", L"enabled", L"  1  ", L"\tON\t"};
    for (auto v : yes) if (!ParseEnableFlag(v)) { printf("FAIL: flag '%ls' should enable\n", v); return false; }
    const wchar_t* no[] = {L"", L"0", L"false", L"off", L"no", L"2", L"enable", L"truex", L" ", L"on1"};
    for (auto v : no) if (ParseEnableFlag(v)) { printf("FAIL: flag '%ls' should NOT enable\n", v); return false; }
    printf("PASS: bypass_config unit tests\n");
    return true;
}

// ---- Discovery (synthetic, injected IO) -------------------------------------
static bool RunDiscoveryTests() {
    using namespace srgb;
    using S = Resolution::Status;

    // Version parsing + numeric ordering.
    std::vector<int> v;
    if (!ParsePhoenixDirVersion(L"phoenix-2.0.101321", v) || v != std::vector<int>({2, 0, 101321})) {
        printf("FAIL: parse phoenix-2.0.101321\n"); return false;
    }
    if (ParsePhoenixDirVersion(L"phoenix-", v) || ParsePhoenixDirVersion(L"app-1.0.0", v) ||
        ParsePhoenixDirVersion(L"phoenix-2.0.x", v) || ParsePhoenixDirVersion(L"phoenix-2..0", v)) {
        printf("FAIL: accepted malformed version\n"); return false;
    }
    if (SelectNewestPhoenixDir({L"phoenix-2.0.9999", L"phoenix-2.0.101321"}) != L"phoenix-2.0.101321") {
        printf("FAIL: numeric ordering 101321>9999\n"); return false;
    }
    if (SelectNewestPhoenixDir({L"phoenix-9.9.9", L"phoenix-10.0.0"}) != L"phoenix-10.0.0") {
        printf("FAIL: numeric ordering major\n"); return false;
    }
    if (ParsePhoenixTomlNext("next = \"2.0.101321\"\n") != L"2.0.101321" ||
        ParsePhoenixTomlNext("  next = \"1.2.3\" ") != L"1.2.3") {
        printf("FAIL: toml next parse\n"); return false;
    }
    if (!ParsePhoenixTomlNext("next = \"bad\"").empty() || !ParsePhoenixTomlNext("other=\"1\"").empty()) {
        printf("FAIL: toml rejected bad input incorrectly\n"); return false;
    }

    const std::wstring LOCAL = L"C:\\LA";
    const std::wstring ROOT = LOCAL + L"\\Discord";
    const std::wstring LEGACY = LOCAL + L"\\DiscordPhoenix\\app\\Discord.exe";

    auto makeIO = [&](std::vector<std::wstring> existing, std::vector<std::wstring> dirs, std::string toml) {
        DiscoveryIO io;
        io.localAppData = LOCAL;
        auto ex = std::make_shared<std::vector<std::wstring>>(std::move(existing));
        io.fileExists = [ex](const std::wstring& p) {
            for (auto& e : *ex) if (_wcsicmp(e.c_str(), p.c_str()) == 0) return true;
            return false;
        };
        auto ds = std::make_shared<std::vector<std::wstring>>(std::move(dirs));
        io.listPhoenixDirs = [ds](const std::wstring&) { return *ds; };
        auto t = std::make_shared<std::string>(std::move(toml));
        io.readFileUtf8 = [t](const std::wstring&) { return *t; };
        return io;
    };
    auto expectResolved = [](const Resolution& r, const std::wstring& path, const char* label) {
        if (r.status != S::Resolved || r.path != path) {
            printf("FAIL: discovery %s (status=%d)\n", label, static_cast<int>(r.status));
            return false;
        }
        return true;
    };

    std::wstring exe = ROOT + L"\\phoenix-2.0.101321\\Discord.exe";

    // Agreement: hint == newest valid.
    if (!expectResolved(ResolveDiscordExe(makeIO({exe}, {L"phoenix-2.0.101321"}, "next=\"2.0.101321\"")),
                        exe, "agreement")) return false;

    // Disagreement -> Ambiguous.
    {
        auto r = ResolveDiscordExe(makeIO({exe, ROOT + L"\\phoenix-2.0.200000\\Discord.exe"},
                                          {L"phoenix-2.0.101321", L"phoenix-2.0.200000"},
                                          "next=\"2.0.101321\""));
        if (r.status != S::Ambiguous || r.hintVersion != L"2.0.101321" || r.scanVersion != L"2.0.200000") {
            printf("FAIL: disagreement should be Ambiguous\n"); return false;
        }
    }

    // Missing/invalid hint -> numeric scan fallback.
    if (!expectResolved(ResolveDiscordExe(makeIO({exe}, {L"phoenix-2.0.50", L"phoenix-2.0.101321"}, "")),
                        exe, "missing hint -> scan")) return false;
    if (!expectResolved(ResolveDiscordExe(makeIO({exe}, {L"phoenix-2.0.50", L"phoenix-2.0.101321"}, "next=\"2.0.999999\"")),
                        exe, "invalid hint -> scan")) return false;

    // Newest dir missing exe -> newest VALID chosen.
    if (!expectResolved(ResolveDiscordExe(makeIO({exe}, {L"phoenix-2.0.200", L"phoenix-2.0.101321"}, "")),
                        exe, "skip newest missing exe")) return false;

    // Legacy precedence: versioned wins over legacy.
    if (!expectResolved(ResolveDiscordExe(makeIO({LEGACY, exe}, {L"phoenix-2.0.101321"}, "next=\"2.0.101321\"")),
                        exe, "versioned wins over legacy")) return false;
    // Ambiguity preserved even with legacy present.
    {
        auto r = ResolveDiscordExe(makeIO({LEGACY, exe, ROOT + L"\\phoenix-2.0.200000\\Discord.exe"},
                                          {L"phoenix-2.0.101321", L"phoenix-2.0.200000"},
                                          "next=\"2.0.101321\""));
        if (r.status != S::Ambiguous) { printf("FAIL: legacy must not override ambiguity\n"); return false; }
    }
    // Legacy fallback when no valid versioned install.
    if (!expectResolved(ResolveDiscordExe(makeIO({LEGACY}, {L"phoenix-2.0.200"}, "")),
                        LEGACY, "legacy fallback")) return false;
    // Nothing valid -> NotFound.
    if (ResolveDiscordExe(makeIO({}, {L"phoenix-2.0.200"}, "")).status != S::NotFound) {
        printf("FAIL: NotFound when no exe exists\n"); return false;
    }

    printf("PASS: discovery unit tests\n");
    return true;
}

// ---- DLL-init status channel (pure logic) -----------------------------------
static bool RunInitStatusTests() {
    using namespace srgb;

    // Name formatting: deterministic, per-pid, well-formed.
    wchar_t a[64], b[64], c[64];
    if (!BuildInitStatusName(a, 64, 1234u) || std::wstring(a) != L"Local\\phoenix-srgb-status-1234") {
        printf("FAIL: init status name format\n"); return false;
    }
    if (!BuildInitStatusName(b, 64, 1234u) || std::wstring(a) != std::wstring(b)) {
        printf("FAIL: init status name not stable for same pid\n"); return false;
    }
    if (!BuildInitStatusName(c, 64, 5678u) || std::wstring(a) == std::wstring(c)) {
        printf("FAIL: init status name not distinct across pids\n"); return false;
    }
    { wchar_t tiny[8];
      if (BuildInitStatusName(tiny, 8, 4294967295u)) { printf("FAIL: tiny buffer should fail\n"); return false; }
      if (BuildInitStatusName(nullptr, 64, 1u)) { printf("FAIL: null buffer should fail\n"); return false; }
      if (BuildInitStatusName(a, 0, 1u)) { printf("FAIL: zero cap should fail\n"); return false; } }

    auto mk = [](uint32_t magic, uint32_t ver, LONG ready, LONG status, uint32_t err) {
        SrgbInitStatus s{}; s.magic = magic; s.version = ver; s.ready = ready; s.status = status; s.lastError = err;
        return s;
    };
    const uint32_t M = kInitStatusMagic, V = kInitStatusVersion;

    // Zeroed / not-yet-written -> Inconclusive.
    if (InterpretInitStatus(SrgbInitStatus{}) != InitState::Inconclusive) {
        printf("FAIL: zeroed status should be Inconclusive\n"); return false; }
    if (InterpretInitStatus(mk(M, V, 0, kInitIatPatched, 0)) != InitState::Inconclusive) {
        printf("FAIL: ready==0 should be Inconclusive\n"); return false; }
    // Ready + valid codes.
    if (InterpretInitStatus(mk(M, V, 1, kInitIatPatched, 0)) != InitState::Installed) {
        printf("FAIL: patched should be Installed\n"); return false; }
    if (InterpretInitStatus(mk(M, V, 1, kInitIatFailed, 5)) != InitState::Failed) {
        printf("FAIL: failed should be Failed\n"); return false; }
    if (InterpretInitStatus(mk(M, V, 1, kInitUnknown, 0)) != InitState::Inconclusive) {
        printf("FAIL: unknown code should be Inconclusive\n"); return false; }
    if (InterpretInitStatus(mk(M, V, 1, 999, 0)) != InitState::Inconclusive) {
        printf("FAIL: out-of-range code should be Inconclusive\n"); return false; }
    // Guards against stale/garbage sections.
    if (InterpretInitStatus(mk(0xDEADBEEFu, V, 1, kInitIatPatched, 0)) != InitState::Inconclusive) {
        printf("FAIL: bad magic should be Inconclusive\n"); return false; }
    if (InterpretInitStatus(mk(M, V + 1, 1, kInitIatPatched, 0)) != InitState::Inconclusive) {
        printf("FAIL: wrong version should be Inconclusive\n"); return false; }

    printf("PASS: init_status unit tests\n");
    return true;
}

int main() {
    if (!RunIdentityLutTests()) return 1;
    if (!RunConfigTests()) return 1;
    if (!RunDiscoveryTests()) return 1;
    if (!RunInitStatusTests()) return 1;
    printf("All phoenix-srgb tests passed.\n");
    return 0;
}
