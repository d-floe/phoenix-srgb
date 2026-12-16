// phoenix-srgb: standalone launcher (console).
//
// Independent of Phoenix. Discovers the active Discord Phoenix install, launches it
// suspended, injects phoenix-srgb.dll via Early-Bird APC, communicates the enable
// flag through the child's environment, resumes with the Phase P/Q/R safeguards
// (checked ResumeThread, bounded tri-state module verification, confirmed cleanup),
// and never injects into an already-running Discord.
//
// NOTE: Phase 1 is build/test only. This launcher is NOT to be executed yet.

#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <string>
#include <vector>

#include "discovery.hpp"
#include "inject.hpp"
#include "bypass_config.hpp"
#include "init_status.hpp"

namespace {

bool FileExists(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring ExeDir() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) return L".";
        if (n < buf.size() - 1) { buf.resize(n); break; }
        buf.resize(buf.size() * 2);
    }
    size_t slash = buf.find_last_of(L"\\/");
    return (slash != std::wstring::npos) ? buf.substr(0, slash) : std::wstring(L".");
}

std::wstring ParentDir(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return (slash != std::wstring::npos) ? path.substr(0, slash) : std::wstring();
}

std::vector<std::wstring> ListPhoenixDirs(const std::wstring& root) {
    std::vector<std::wstring> dirs;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((root + L"\\phoenix-*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return dirs;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            std::wstring name = fd.cFileName;
            if (name != L"." && name != L"..") dirs.push_back(name);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return dirs;
}

std::string ReadFileUtf8(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return std::string();
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 1024 * 1024) {
        CloseHandle(h);
        return std::string();
    }
    std::string out(static_cast<size_t>(sz.QuadPart), '\0');
    DWORD read = 0;
    BOOL ok = ReadFile(h, out.data(), static_cast<DWORD>(out.size()), &read, nullptr);
    CloseHandle(h);
    if (!ok) return std::string();
    out.resize(read);
    return out;
}

// Standard CreateProcessW / CommandLineToArgvW quoting for forwarded arguments.
std::wstring QuoteArg(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) return arg;
    std::wstring out = L"\"";
    for (size_t i = 0; i < arg.size(); ++i) {
        size_t bs = 0;
        while (i < arg.size() && arg[i] == L'\\') { ++i; ++bs; }
        if (i == arg.size()) { out.append(bs * 2, L'\\'); break; }
        if (arg[i] == L'"') { out.append(bs * 2 + 1, L'\\'); out.push_back(L'"'); }
        else { out.append(bs, L'\\'); out.push_back(arg[i]); }
    }
    out.push_back(L'"');
    return out;
}

srgb::Resolution ResolveDiscord() {
    srgb::DiscoveryIO io;
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    io.localAppData = (n > 0 && n < MAX_PATH) ? std::wstring(buf, n) : std::wstring();
    io.fileExists = [](const std::wstring& p) { return FileExists(p); };
    io.listPhoenixDirs = [](const std::wstring& root) { return ListPhoenixDirs(root); };
    io.readFileUtf8 = [](const std::wstring& p) { return ReadFileUtf8(p); };
    return srgb::ResolveDiscordExe(io);
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    bool enabled = true;
    std::wstring forwardArgs;
    for (int i = 1; i < argc; ++i) {
        std::wstring a(argv[i]);
        if (a == L"--no-bypass") {
            enabled = false;
        } else {
            if (!forwardArgs.empty()) forwardArgs += L" ";
            forwardArgs += QuoteArg(a);
        }
    }

    auto res = ResolveDiscord();
    using RStatus = srgb::Resolution::Status;
    if (res.status == RStatus::Ambiguous) {
        fwprintf(stderr,
                 L"phoenix-srgb: Discord Phoenix install is ambiguous (hint %ls vs newer %ls). "
                 L"Refusing to guess. Complete/repair the update and retry.\n",
                 res.hintVersion.c_str(), res.scanVersion.c_str());
        return 2;
    }
    if (res.status != RStatus::Resolved) {
        fwprintf(stderr, L"phoenix-srgb: Discord Phoenix could not be found.\n");
        return 2;
    }
    const std::wstring discordExe = res.path;
    const std::wstring appDir = ParentDir(discordExe);

    const std::wstring dllPath = ExeDir() + L"\\phoenix-srgb.dll";
    if (!FileExists(dllPath)) {
        fwprintf(stderr, L"phoenix-srgb: injection DLL not found next to launcher:\n  %ls\n", dllPath.c_str());
        return 3;
    }

    // Communicate the enable flag to the DLL via the child's inherited environment.
    SetEnvironmentVariableW(srgb::kEnableEnvVar, enabled ? L"1" : L"0");

    std::wstring cmd = QuoteArg(discordExe);
    if (!forwardArgs.empty()) cmd += L" " + forwardArgs;

    STARTUPINFOW si{}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(discordExe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_SUSPENDED, nullptr, appDir.c_str(), &si, &pi)) {
        fwprintf(stderr, L"phoenix-srgb: CreateProcess failed (gle=%lu).\n", GetLastError());
        return 4;
    }

    // Create the DLL-init status channel BEFORE resuming, so the DLL (which opens it
    // during loader init after ResumeThread) finds it. Pagefile-backed named section,
    // not a file. Best-effort: if it cannot be created we still launch; the init
    // result is then simply reported as inconclusive.
    wchar_t statusName[64];
    HANDLE statusMap = nullptr;
    srgb::SrgbInitStatus* statusView = nullptr;
    if (srgb::BuildInitStatusName(statusName, 64, pi.dwProcessId)) {
        statusMap = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                       sizeof(srgb::SrgbInitStatus), statusName);
        if (statusMap) {
            statusView = static_cast<srgb::SrgbInitStatus*>(
                MapViewOfFile(statusMap, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0,
                              sizeof(srgb::SrgbInitStatus)));
            if (statusView) ZeroMemory(statusView, sizeof(srgb::SrgbInitStatus));
            else { CloseHandle(statusMap); statusMap = nullptr; }
        }
    }
    auto closeStatus = [&] {
        if (statusView) { UnmapViewOfFile(statusView); statusView = nullptr; }
        if (statusMap) { CloseHandle(statusMap); statusMap = nullptr; }
    };

    if (!srgb::QueueLoadDllApc(pi.hProcess, pi.hThread, dllPath)) {
        // Could not even queue injection: tear down the suspended child, confirmed.
        BOOL killed = TerminateProcess(pi.hProcess, 1);
        DWORD w = killed ? WaitForSingleObject(pi.hProcess, 5000) : WAIT_FAILED;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        closeStatus();
        fwprintf(stderr, L"phoenix-srgb: failed to queue APC injection; child %ls.\n",
                 (killed && w == WAIT_OBJECT_0) ? L"terminated" : L"termination UNCONFIRMED");
        return 5;
    }

    // Resume. Expected previous suspend count is exactly 1 (CREATE_SUSPENDED, never
    // re-suspended). Anything else is abnormal: tear down without verification and
    // report only confirmed termination.
    DWORD prevSuspend = ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    if (prevSuspend != 1u) {
        BOOL killed = TerminateProcess(pi.hProcess, 1);
        DWORD w = killed ? WaitForSingleObject(pi.hProcess, 5000) : WAIT_FAILED;
        CloseHandle(pi.hProcess);
        closeStatus();
        fwprintf(stderr,
                 L"phoenix-srgb: abnormal ResumeThread (prev=%ld); child %ls.\n",
                 static_cast<long>(prevSuspend),
                 (killed && w == WAIT_OBJECT_0) ? L"terminated" : L"termination UNCONFIRMED");
        return 6;
    }

    // Bounded, observe-only verification that the DLL mapped. Never indefinite.
    const DWORD kTimeoutMs = 7000;
    const DWORD start = GetTickCount();
    srgb::ModuleProbe last = srgb::ModuleProbe::EnumError;
    bool loaded = false;
    for (;;) {
        last = srgb::ProbeModule(pi.dwProcessId, L"phoenix-srgb.dll");
        if (last == srgb::ModuleProbe::Found) { loaded = true; break; }
        if (GetTickCount() - start >= kTimeoutMs) break;
        Sleep(150);
    }
    // If the DLL mapped, additionally confirm whether its IAT patch was installed,
    // by reading the shared status it wrote during DllMain. Bounded poll for the
    // `ready` sentinel: module-in-the-list does not guarantee DllMain has finished.
    srgb::InitState initState = srgb::InitState::Inconclusive;
    if (loaded && statusView) {
        const DWORD sStart = GetTickCount();
        for (;;) {
            srgb::SrgbInitStatus snap = *statusView;  // copy; ready read sees payload (x64 + barrier)
            initState = srgb::InterpretInitStatus(snap);
            if (initState != srgb::InitState::Inconclusive) break;
            if (GetTickCount() - sStart >= 2000) break;
            Sleep(100);
        }
    }

    CloseHandle(pi.hProcess);
    closeStatus();

    if (loaded) {
        if (initState == srgb::InitState::Installed) {
            wprintf(L"phoenix-srgb: launched Discord (pid %lu), DLL loaded, IAT hook installed, "
                    L"bypass=%ls.\n", pi.dwProcessId, enabled ? L"on" : L"off");
            return 0;
        }
        if (initState == srgb::InitState::Failed) {
            fwprintf(stderr,
                     L"phoenix-srgb: launched Discord (pid %lu), DLL loaded, but the IAT hook FAILED "
                     L"to install; the bypass is INACTIVE this run.\n", pi.dwProcessId);
            return 8;
        }
        fwprintf(stderr,
                 L"phoenix-srgb: launched Discord (pid %lu), DLL loaded, but the IAT hook status "
                 L"could not be confirmed (init status inconclusive).\n", pi.dwProcessId);
        return 9;
    }
    if (last == srgb::ModuleProbe::EnumError) {
        fwprintf(stderr,
                 L"phoenix-srgb: launched Discord (pid %lu), but DLL load could not be verified "
                 L"(module enumeration inconclusive).\n", pi.dwProcessId);
    } else {
        fwprintf(stderr,
                 L"phoenix-srgb: launched Discord (pid %lu), but phoenix-srgb.dll did not appear "
                 L"within the verification window.\n", pi.dwProcessId);
    }
    return 7;
}
