# Changelog

All notable changes to Phoenix sRGB are documented here. This project adheres to
[Semantic Versioning](https://semver.org/).

## [Unreleased]

- Prepared for public release: documentation, license, third-party notices.
- Renamed the public-facing binaries, environment flag, log directory/file,
  shared-section identifier, console prefix, and log verification token from
  `srgb-bypass` to `phoenix-srgb`. Internal identifiers (the `srgb` namespace,
  `srgb_vtable_check_ok`, object/source filenames) are unchanged.
- Runtime-revalidated the renamed binaries on 2026-12-16 against Discord Phoenix
  build `2.0.101652`: clean injection via `phoenix-srgb.exe` (exit 0), confirmed
  ACTIVE identity-LUT substitution, and reproduced the 20-patch screenshot-based
  A/B result (bypass within 1 LSB of the sRGB reference; native baseline up to
  122 LSB). Discord's executable hash was unchanged and no processes were left
  running. This is a **screenshot-based composed-output** measurement, not a
  direct framebuffer readback or a physical/colorimeter measurement, and applies
  only to build `2.0.101652`. See [docs/validation.md](docs/validation.md).

## [0.1.0] — initial validated implementation

- Standalone launcher + injected DLL that substitute an identity LUT for
  Discord Phoenix's display-color LUT, yielding sRGB passthrough.
- Early-Bird APC injection; IAT hook of `D3D11CreateDevice`; per-vtable
  `CreateTexture3D` hook; strict descriptor matching of the 33×33×33
  `R16G16B16A16_UNORM` immutable LUT.
- Cross-process init-status channel so the launcher reports whether the hook
  installed (exit codes 0 / 8 / 9).
- Offline unit tests for LUT geometry, descriptor matching, enable-flag parsing,
  discovery, and status logic.
- Validated against Discord Phoenix build `2.0.101652`: bypass output within
  ±1 LSB of the sRGB reference across 20 patches (screenshot-based; see
  `docs/validation.md`).

> Note: version `0.1.0` was developed under the working name `srgb-bypass`. The
> public release is named **Phoenix sRGB**.
