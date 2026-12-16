# Security

Phoenix sRGB works by **DLL injection**. That technique is also used by malware,
so antivirus and EDR products may flag the launcher or DLL. This document
explains exactly what the program does and does not do, so you can make an
informed decision. **No security guarantees are made — review the source.**

## What it actually does

- Starts the Discord process it was told to start, in a suspended state, and
  loads `phoenix-srgb.dll` into **that** process before Discord runs.
- Inside Discord, patches one import-table entry (`D3D11CreateDevice`) and one
  device-vtable slot (`CreateTexture3D`) **in memory**, to substitute identity
  data for one specific GPU texture.
- Writes a diagnostic log to `%LOCALAPPDATA%\phoenix-srgb\`.
- Uses a small, local, pagefile-backed shared-memory section
  (`Local\phoenix-srgb-status-<pid>`) so the launcher can read whether the hook
  installed. This is local to your machine and your session.

## Why security software may flag it

The same primitives are used by both legitimate tools and malware:

- `CreateProcess` with `CREATE_SUSPENDED`, `VirtualAllocEx` + `WriteProcessMemory`
  + `QueueUserAPC` (process injection).
- Patching another module's import table and a COM object's vtable (API hooking).

Heuristic scanners cannot tell *intent* from these calls, so they may warn. That
is expected for any injector.

## What it does **not** do (verify in source)

- **No network, no telemetry, no data collection.** There are no sockets, no
  HTTP/WinINet/WinHTTP, no outbound calls anywhere in the source. It transmits
  nothing.
- **No persistence / autostart.** It installs no service, scheduled task,
  registry Run key, or startup entry. It runs only when you run the launcher.
- **No elevation.** It requests no administrator rights and no special
  privileges.
- **No modification of Discord's files.** Only Discord's in-memory image is
  patched; the on-disk executable is unchanged.
- **No modification of system settings.** It changes no ICC profile, calibration,
  GPU, or monitor setting.
- **Only the process it launches.** It does not enumerate or inject into other
  processes, and it does not touch an already-running Discord.

## Residual considerations

- Injecting into Discord may be against Discord's Terms of Service. You are
  responsible for your own use.
- Running any injector means trusting its code. The sources are small and
  readable for exactly this reason — read them, and build from source if you
  prefer not to trust prebuilt binaries.
- Because the DLL is pinned for the process lifetime, it unloads only when Discord
  exits.

If you find a security issue, please report it privately to the maintainer rather
than opening a public issue, and allow time for a fix before disclosure.
