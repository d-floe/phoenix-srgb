# Contributing to Phoenix sRGB

Thanks for your interest. Phoenix sRGB is a small, focused utility; contributions
that keep it minimal, safe, and well-documented are very welcome.

## Building

Requirements: Windows 10+, Visual Studio 2022 Build Tools with the C++ x64
toolchain (MSVC + Windows SDK 10).

```powershell
$env:PATH = "C:\Program Files (x86)\Microsoft Visual Studio\Installer;$env:PATH"
powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1 -Test
```

- `build.ps1` builds `phoenix-srgb.dll`, `phoenix-srgb.exe`, and the object files.
- `-Test` additionally builds and runs the offline unit tests.
- All C++ targets must compile clean at `/W4 /WX`. The C build of
  `vtable_check.c` uses `/wd5105` to suppress a known Windows SDK header warning
  that appears only in C mode; our code does not introduce it.

## Testing

- `tests/test_bypass.cpp` is an **offline** test runner (no Discord, no
  injection): it covers the identity-LUT geometry/descriptor matching, the
  enable-flag parser, the Discord-discovery logic (via injected synthetic I/O),
  and the init-status channel logic. It must stay green.
- **Runtime behavior cannot be unit-tested.** Any change that affects injection,
  hooking, or LUT substitution must be **revalidated at runtime** — launch
  Discord through the launcher, confirm the `ACTIVE` log line, and repeat the
  screenshot A/B check in [docs/validation.md](docs/validation.md). State in your
  PR which Discord build you validated against.

## Code conventions

- Keep `DllMain` loader-safe: no file I/O, no `LoadLibrary`, no thread
  creation/wait, no COM init under the loader lock.
- Keep the shipped binaries dependency-free (they currently import only
  `KERNEL32.dll`). Do not add third-party runtime dependencies without
  discussion.
- Prefer small, auditable changes. This is an injector; reviewers and users need
  to be able to read it.

## Provenance / licensing

Significant parts of this project are derived from **Phoenix Themes** (MIT,
© 2026 sh-ayu); see [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). If you add
code adapted from another source, note its origin and license in that file. By
contributing you agree your contribution is licensed under the project's MIT
license.

## Reporting bugs / security

- Functional bugs: open a GitHub issue with your Discord build/version, the
  launcher's console output and exit code, and the log from
  `%LOCALAPPDATA%\phoenix-srgb\phoenix-srgb.log`. Don't paste screenshots with
  private content.
- Security issues: report privately to the maintainer first (see
  [docs/security.md](docs/security.md)).
