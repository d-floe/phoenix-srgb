<p align="center">
<img width="500" height="109" alt="phoenix srgb" src="https://github.com/user-attachments/assets/ad21701f-7097-4666-b100-3ce5ffcf7990" />

</p>

# Phoenix sRGB

**A standalone Windows utility that makes Discord's "Phoenix" client render sRGB
colors without applying its ICC display-color transform — so colors pass through
unchanged instead of being converted for a calibrated wide-gamut monitor.**

> **Phoenix sRGB is not Phoenix Themes.** It is an independent, standalone
> utility. It does not require Phoenix Themes, is not a Phoenix Themes plugin,
> and shares no runtime with it. (It *does* reuse and adapt source code from
> Phoenix Themes under the MIT license — see [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).)
>
> The word "Phoenix" here refers to **Discord's own "Phoenix" desktop build**,
> which this tool targets. Phoenix sRGB is not affiliated with, endorsed by, or
> sponsored by Discord Inc. or the Phoenix Themes project. "Discord" is a
> trademark of Discord Inc.

> ⚠️ **Compatibility is validated against one specific Discord build in one test
> environment** (see [docs/compatibility.md](docs/compatibility.md) and
> [docs/validation.md](docs/validation.md)). It is **not** guaranteed to work on
> other builds. Discord updates frequently and can change internal interfaces at
> any time, which may require revalidation or break the tool. Use at your own
> risk.

---

## The problem it solves

Discord's Phoenix client applies a global **color-managed display transform**:
it reads your monitor's ICC profile and converts every composited frame from
sRGB to your monitor's color space inside its own renderer. On a calibrated
**wide-gamut** display this is technically *correct* color management, but many
users perceive the result as **desaturated / washed-out** compared to the
unmanaged, punchy sRGB look they expect — and there is no in-app setting to turn
it off.

Phoenix sRGB lets you opt out of that in-app conversion **without** changing your
Windows color settings, your monitor's ICC profile, your calibration, or your
GPU settings. Everything else on your system keeps its color management; only
Discord's internal conversion is neutralized.

| Original Image | Without Phoenix sRGB ❌ | With Phoenix sRGB ✔️|                  
| -------------- | -------------------- | ----------------- |
| <img width="1713" height="1129" alt="patches_srgb" src="https://github.com/user-attachments/assets/0401f843-d9f7-42a3-9cf3-0db71cd021b8" /> | <img width="1713" height="1129" alt="baseline" src="https://github.com/user-attachments/assets/dea83808-1b14-4024-a2e2-ed26ad589f2e" /> | <img width="1708" height="1127" alt="bypass" src="https://github.com/user-attachments/assets/4d16d157-8921-4e45-b228-291810e0bddd" />



## How it works (high level)

Discord's renderer applies the conversion by sampling a 3D color lookup table
(LUT) in a pixel shader. Phoenix sRGB replaces that LUT with an **identity LUT**
(output = input), so the shader runs but changes nothing.

It does this with two pieces:

- **`phoenix-srgb.exe` (launcher):** starts Discord in a suspended state,
  injects the DLL *before* Discord begins running, passes an enable flag through
  the environment, then resumes Discord. It verifies the DLL loaded and reports
  status. You must start Discord **through this launcher** for the bypass to
  apply.
- **`phoenix-srgb.dll` (injected library):** during load, hooks Discord's
  `D3D11CreateDevice` import; when Discord creates its Direct3D 11 device, it
  hooks that device's `CreateTexture3D`; when Discord creates its display-color
  LUT (a 33×33×33 `R16G16B16A16_UNORM` immutable 3D texture matching an exact
  descriptor), the DLL substitutes identity-LUT data instead of Discord's. Every
  other texture is passed through untouched.

The DLL only *substitutes the data* of that one specific texture. It never reads
or copies Discord's own LUT, modifies Discord's files, or changes any system
color setting. For details, see [docs/how-it-works.md](docs/how-it-works.md).

## What it does **not** do

- No network access, no telemetry, no data collection of any kind (verifiable in
  source — there are no socket/HTTP/WinINet/WinHTTP calls anywhere).
- No administrator rights required; no privilege escalation.
- Does not modify Discord's installed files (the on-disk executable is unchanged).
- Does not change Windows ICC profiles, display calibration, GPU, or monitor
  settings.
- Does not inject into an already-running Discord (by design — it must be present
  before the device and LUT are created).

## Requirements

- **Windows 10 or later (x64).**
- **An existing Discord "Phoenix" desktop installation** — the launcher
  auto-detects it; this tool does not install Discord. See
  [docs/compatibility.md](docs/compatibility.md) for which builds are validated.
- To **build from source**: Visual Studio 2022 Build Tools with the C++ x64
  toolchain and Windows SDK 10.

## Installation

1. Download a release (or build from source — see below).
2. Place `phoenix-srgb.exe` and `phoenix-srgb.dll` **in the same folder**.
   (The launcher loads the DLL from next to itself and will refuse to run if it
   is missing.)
3. That's it — there is nothing to install into Discord and nothing to register.

### Verifying a download

Every GitHub Release publishes the SHA-256 hash of each binary. After
downloading, check it before running:

```powershell
Get-FileHash .\phoenix-srgb.exe -Algorithm SHA256
Get-FileHash .\phoenix-srgb.dll -Algorithm SHA256
```

(or `certutil -hashfile phoenix-srgb.exe SHA256`). Compare each result to the
hash listed in that release's notes. If a hash does not match, do not run the
file. Prefer building from source if you would rather not trust a prebuilt
binary at all.

## Usage

Run the launcher instead of Discord:

```
phoenix-srgb.exe            # launches Discord with the bypass ENABLED
phoenix-srgb.exe --no-bypass  # launches Discord normally (bypass OFF), for comparison
```

Any additional arguments are forwarded to Discord. The launcher auto-detects your
installed Discord Phoenix build.

### How to verify it is active

- The launcher prints, on success:
  `phoenix-srgb: launched Discord (pid ...), DLL loaded, IAT hook installed, bypass=on.`
  and exits with code **0**.
- A log is written to `%LOCALAPPDATA%\phoenix-srgb\phoenix-srgb.log`. With the
  bypass on you should see, in order:
  - `... enabled; awaiting display-color LUT creation`
  - `Hooked ID3D11Device CreateTexture3D (slot 6)`
  - `... ACTIVE: substituted identity LUT (... 33x33x33 R16G16B16A16_UNORM)`
- Visually: saturated colors (reds, greens) look fuller than the `--no-bypass`
  baseline.

### Launcher exit codes

| Code | Meaning |
|---|---|
| 0 | Discord launched, DLL loaded, IAT hook installed |
| 2 | Discord Phoenix install not found, or ambiguous (refuses to guess) |
| 3 | `phoenix-srgb.dll` not found next to the launcher |
| 4 | `CreateProcess` failed |
| 5 | Could not queue DLL injection (child terminated) |
| 6 | Abnormal thread resume (child terminated) |
| 7 | DLL load could not be confirmed |
| 8 | DLL loaded but the IAT hook **failed** — bypass inactive this run |
| 9 | DLL loaded but hook status was inconclusive |

## Building from source

Requirements: Windows 10+, Visual Studio 2022 Build Tools with the C++ x64
toolchain. From the project directory:

```powershell
# Prepend the VS Installer dir so build.ps1 can resolve vswhere.exe
$env:PATH = "C:\Program Files (x86)\Microsoft Visual Studio\Installer;$env:PATH"
powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1 -Test
```

This builds `phoenix-srgb.dll`, `phoenix-srgb.exe`, and (with `-Test`) builds and
runs the offline unit tests. All C++ targets build clean at `/W4 /WX`. See
[CONTRIBUTING.md](CONTRIBUTING.md) for details.

## Known limitations & compatibility

- **Validated against a single Discord build** (documented in
  [docs/compatibility.md](docs/compatibility.md)); other builds are unverified.
- Windows / Direct3D 11 / SDR desktop only. Not tested under HDR.
- Validation is **screenshot-based measurement of Discord's composed output**,
  not a colorimeter measurement of physical panel-emitted light. See
  [docs/validation.md](docs/validation.md) for exactly what was and was not
  proven.
- Discord updates may change the renderer, the import layout, or the LUT
  descriptor and silently disable the bypass (the launcher reports this as a
  non-zero exit / a missing `ACTIVE` log line). Treat each Discord update as
  requiring revalidation.

## Security

Phoenix sRGB works by **DLL injection**, which antivirus/EDR software legitimately
treats as suspicious. [docs/security.md](docs/security.md) explains precisely what
the program does, why it trips those heuristics, and what it does not do. No
security guarantees are made; review the source and decide for yourself.

## Reporting bugs

Please open a GitHub issue. Include: your Discord build/version, the launcher's
exact console output and exit code, and the contents of
`%LOCALAPPDATA%\phoenix-srgb\phoenix-srgb.log`. Do not include screenshots that
contain private conversation content.

## Acknowledgments

Phoenix sRGB is created and maintained by **d-floe**. Development was assisted
throughout by two AI systems — **Claude** (Anthropic) and **ChatGPT** (OpenAI) —
under the maintainer's direction, covering reverse-engineering investigation,
source analysis, implementation guidance, debugging, test and validation
planning, and documentation. These systems are development assistants, not
authors or copyright holders. The project also derives code from **Phoenix
Themes** (MIT, © 2026 sh-ayu). See [CONTRIBUTORS.md](CONTRIBUTORS.md) for the
full breakdown.

## License

MIT — see [LICENSE](LICENSE). Contains code derived from Phoenix Themes (MIT,
© 2026 sh-ayu); see [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
