# Compatibility

## Validated environment

Phoenix sRGB was validated end-to-end against **one** Discord Phoenix build in
**one** test environment. It is known to work there; it is **not** known to work
anywhere else.

- **Discord:** Phoenix desktop build `2.0.101652` (x64) — **runtime-validated on
  2026-12-16** (clean injection, confirmed ACTIVE identity-LUT substitution, and
  a reproduced 20-patch screenshot-based A/B result; see
  [validation.md](validation.md)). The measurement is screenshot-based
  composed-output sampling, not a direct framebuffer or physical/colorimeter
  measurement. All other Discord builds remain **unverified**. The build's import
  table was confirmed to import `d3d11.dll!D3D11CreateDevice` as an ordinary
  (non-delay) import, which is what the launcher's hook relies on.
- **OS:** Windows 10 (x64), SDR desktop.
- **Display:** a calibrated wide-gamut monitor with an ICC profile and hardware
  calibration (VCGT) loaded.
- **Toolchain:** MSVC 14.4x (Visual Studio 2022 Build Tools), Windows SDK 10.

> The exact build hash used during validation is recorded in the project's
> internal release notes. If you are verifying a release, check the hash of your
> Discord executable against the one stated for that release.

## Why other builds are not guaranteed

The bypass depends on several concrete facts about Discord's current renderer:

1. Discord imports `D3D11CreateDevice` as a normal import (so the launcher's IAT
   hook can intercept it). A build that delay-loads or dynamically resolves it
   would not be hooked.
2. The display-color LUT is a 33×33×33 `R16G16B16A16_UNORM` immutable 3D texture
   matching the exact descriptor the DLL looks for. A change to the LUT's size,
   format, or creation path would stop it from matching.
3. The renderer uses Direct3D 11 and SDR composition.

Any Discord update can change these. The design is **intended to fail safe**: if
the hook cannot be installed or the LUT no longer matches, the bypass is meant to
do nothing (and the launcher reports a non-zero exit code / the `ACTIVE` log line
is absent) rather than crash or corrupt Discord. This safety property is a design
goal, verified against the one tested build (see
[docs/validation.md](validation.md)); it is not a guarantee for untested builds,
hardware, or failure conditions. The hook forwards every non-matching texture and
every error path to Discord's original Direct3D calls unchanged, and its hooked
entry points are written not to let exceptions escape across the Direct3D/COM
boundary.

## After a Discord update

Treat every Discord update as potentially breaking:

1. Launch through `phoenix-srgb.exe` and check the exit code and log.
2. If exit code is **8** (IAT hook failed) or the `ACTIVE` line is missing, the
   import layout or LUT path likely changed — the bypass is inactive and needs
   revalidation.
3. Re-run the screenshot A/B check (see [validation.md](validation.md)) before
   trusting it again.

If you confirm a new working (or broken) build, please report it via a GitHub
issue so compatibility can be tracked.

## Not supported / untested

- HDR desktop composition.
- Non-Phoenix Discord clients, or Discord in a browser.
- Operating systems other than Windows; GPUs/paths other than Direct3D 11.
