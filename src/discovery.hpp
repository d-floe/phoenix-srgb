#pragma once
//
// phoenix-srgb: independent Discord Phoenix executable discovery.
//
// Addition to the originally listed file set (justified): the Phase 1 validation
// requires "Discord version/path discovery using synthetic test cases," so the
// resolution logic is a PURE, injectable header shared by launcher.cpp and the
// tests. This is a fresh reimplementation of the policy established in the audits
// (it does NOT include or depend on Phoenix's phoenix_discovery.hpp):
//
//   1. Versioned discovery first, over %LOCALAPPDATA%\Discord\phoenix-* dirs whose
//      Discord.exe exists. Compare two signals:
//        - validated install-state\phoenix.toml `next` hint (only if its exe exists);
//        - numerically newest valid directory.
//      Same version -> Resolved; disagree (a newer valid dir than the hint) ->
//      Ambiguous (fail-closed); hint absent/invalid -> newest valid dir.
//   2. Legacy %LOCALAPPDATA%\DiscordPhoenix\app\Discord.exe only as a FALLBACK when
//      no valid versioned install exists. Ambiguity is never overridden by legacy.
//   3. Nothing valid -> NotFound.

#include <cwchar>   // _wcsnicmp
#include <string>
#include <vector>
#include <functional>

namespace srgb {

// Parse "phoenix-<a>.<b>.<c>..." into numeric components. False unless it starts
// with "phoenix-" and every dotted token is a non-empty digit run. Overflow-safe.
inline bool ParsePhoenixDirVersion(const std::wstring& basename, std::vector<int>& out) {
    out.clear();
    const std::wstring prefix = L"phoenix-";
    if (basename.size() <= prefix.size()) return false;
    if (_wcsnicmp(basename.c_str(), prefix.c_str(), prefix.size()) != 0) return false;
    std::wstring rest = basename.substr(prefix.size());
    size_t i = 0;
    while (i <= rest.size()) {
        size_t dot = rest.find(L'.', i);
        std::wstring tok = (dot == std::wstring::npos) ? rest.substr(i) : rest.substr(i, dot - i);
        if (tok.empty()) return false;
        long long v = 0;
        for (wchar_t c : tok) {
            if (c < L'0' || c > L'9') return false;
            v = v * 10 + (c - L'0');
            if (v > 1000000000LL) v = 1000000000LL;
        }
        out.push_back(static_cast<int>(v));
        if (dot == std::wstring::npos) break;
        i = dot + 1;
    }
    return !out.empty();
}

// Numeric component-wise compare; shorter zero-padded. <0,0,>0.
inline int CompareVersions(const std::vector<int>& a, const std::vector<int>& b) {
    size_t n = (a.size() > b.size()) ? a.size() : b.size();
    for (size_t i = 0; i < n; ++i) {
        int av = (i < a.size()) ? a[i] : 0;
        int bv = (i < b.size()) ? b[i] : 0;
        if (av != bv) return (av < bv) ? -1 : 1;
    }
    return 0;
}

// Highest numeric version among basenames (unparseable ignored); empty if none.
inline std::wstring SelectNewestPhoenixDir(const std::vector<std::wstring>& names) {
    std::wstring best;
    std::vector<int> bestVer;
    for (const std::wstring& name : names) {
        std::vector<int> ver;
        if (!ParsePhoenixDirVersion(name, ver)) continue;
        if (best.empty() || CompareVersions(ver, bestVer) > 0) { best = name; bestVer = ver; }
    }
    return best;
}

// Extract `next = "x.y.z"` from an install-state TOML body; empty on any failure.
inline std::wstring ParsePhoenixTomlNext(const std::string& toml) {
    size_t key = toml.find("next");
    if (key == std::string::npos) return L"";
    size_t eq = toml.find('=', key + 4);
    if (eq == std::string::npos) return L"";
    size_t q1 = toml.find('"', eq + 1);
    if (q1 == std::string::npos) return L"";
    size_t q2 = toml.find('"', q1 + 1);
    if (q2 == std::string::npos || q2 <= q1 + 1) return L"";
    std::wstring ver;
    for (size_t i = q1 + 1; i < q2; ++i) {
        char c = toml[i];
        if ((c < '0' || c > '9') && c != '.') return L"";
        ver.push_back(static_cast<wchar_t>(c));
    }
    return ver;
}

struct DiscoveryIO {
    std::wstring localAppData;
    std::function<bool(const std::wstring&)> fileExists;
    std::function<std::vector<std::wstring>(const std::wstring&)> listPhoenixDirs;  // basenames of phoenix-* under <root>
    std::function<std::string(const std::wstring&)> readFileUtf8;
};

struct Resolution {
    enum class Status { Resolved, NotFound, Ambiguous };
    Status status = Status::NotFound;
    std::wstring path;
    std::wstring hintVersion;
    std::wstring scanVersion;
};

inline Resolution ResolveVersioned(const DiscoveryIO& io, const std::wstring& root) {
    Resolution r;

    std::wstring hintVer = ParsePhoenixTomlNext(io.readFileUtf8(root + L"\\install-state\\phoenix.toml"));
    bool haveHint = false;
    if (!hintVer.empty() && io.fileExists(root + L"\\phoenix-" + hintVer + L"\\Discord.exe"))
        haveHint = true;
    else
        hintVer.clear();

    std::vector<std::wstring> valid;
    for (const std::wstring& d : io.listPhoenixDirs(root)) {
        if (io.fileExists(root + L"\\" + d + L"\\Discord.exe")) valid.push_back(d);
    }
    std::wstring bestDir = SelectNewestPhoenixDir(valid);
    std::wstring scanVer;
    if (!bestDir.empty()) {
        const std::wstring prefix = L"phoenix-";
        scanVer = bestDir.substr(prefix.size());
    }

    if (haveHint && !scanVer.empty()) {
        std::vector<int> hv, sv;
        ParsePhoenixDirVersion(L"phoenix-" + hintVer, hv);
        ParsePhoenixDirVersion(bestDir, sv);
        if (CompareVersions(hv, sv) == 0) {
            r.status = Resolution::Status::Resolved;
            r.path = root + L"\\phoenix-" + hintVer + L"\\Discord.exe";
            return r;
        }
        r.status = Resolution::Status::Ambiguous;
        r.hintVersion = hintVer;
        r.scanVersion = scanVer;
        return r;
    }
    if (!scanVer.empty()) {
        r.status = Resolution::Status::Resolved;
        r.path = root + L"\\" + bestDir + L"\\Discord.exe";
        return r;
    }
    if (haveHint) {
        r.status = Resolution::Status::Resolved;
        r.path = root + L"\\phoenix-" + hintVer + L"\\Discord.exe";
        return r;
    }
    return r;  // NotFound
}

inline Resolution ResolveDiscordExe(const DiscoveryIO& io) {
    Resolution r;
    if (io.localAppData.empty() || !io.fileExists || !io.listPhoenixDirs || !io.readFileUtf8)
        return r;  // NotFound

    std::wstring root = io.localAppData + L"\\Discord";
    r = ResolveVersioned(io, root);
    if (r.status != Resolution::Status::NotFound) return r;  // Resolved or Ambiguous; legacy never overrides

    std::wstring legacy = io.localAppData + L"\\DiscordPhoenix\\app\\Discord.exe";
    if (io.fileExists(legacy)) {
        r.status = Resolution::Status::Resolved;
        r.path = legacy;
    }
    return r;
}

}  // namespace srgb
