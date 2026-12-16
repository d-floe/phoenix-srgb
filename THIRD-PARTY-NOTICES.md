# Third-Party Notices

Phoenix sRGB includes and derives from third-party software. The notices below
are required to be retained in all copies or substantial portions of the
software, including binary distributions.

---

## Phoenix Themes

Significant portions of Phoenix sRGB are copied verbatim from, or adapted from,
the **Phoenix Themes** project. Phoenix sRGB is an independent, standalone
utility; it is **not** a Phoenix Themes plugin and does not require Phoenix
Themes to be installed. Phoenix Themes is credited here as the upstream source
of the derived code.

**License:** MIT
**Copyright (c) 2026 sh-ayu**

Derived components (verified by source comparison during this project's
provenance audit):

| File in Phoenix sRGB | Relationship to Phoenix Themes | Nature |
|---|---|---|
| `src/identity_lut.hpp` | from `identity_lut.hpp` | code verbatim (namespace renamed); comments rewritten |
| `src/iat_patch.hpp` | from `PatchIatFunction` (in `phoenix_themes.cpp`) | near-verbatim (added a null-check; reformatted) |
| `src/discovery.hpp` | from `phoenix_discovery.hpp` | adapted (same algorithm, structures, and names; renamed symbols/namespace) |
| `src/inject.hpp` | from the injector in `launcher.cpp` | adapted (ModuleProbe + Early-Bird APC load) |
| `src/d3d11_lut_hook.hpp` | adapted subset of `d3d_theme_hook.hpp` | reduced to the slot-6 / identity-LUT path only |
| `src/vtable_check.c` | from `vtable_check.c` | adapted (reduced to the single CreateTexture3D slot) |
| `src/launcher.cpp` | shares helpers + the suspended-launch/APC flow from `launcher.cpp` | adapted; standalone integration is new |
| `src/dllmain.cpp` | follows the Phoenix DllMain pattern | rewritten; small |

Entirely original to Phoenix sRGB (no Phoenix Themes counterpart): `src/init_status.hpp`,
`src/bypass_config.hpp`, `src/bypass_log.hpp`, the test harness additions in
`tests/test_bypass.cpp`, `build.ps1`, and all documentation.

### MIT License (Phoenix Themes)

```
MIT License

Copyright (c) 2026 sh-ayu

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

> The text above was verified verbatim against the upstream Phoenix Themes
> `LICENSE` file (MIT; `Copyright (c) 2026 sh-ayu`).

---

## Microsoft Visual C++ Runtime (binary distributions only)

The compiled `.exe` and `.dll` are built with the MSVC toolchain using the
static runtime (`/MT`), which links portions of the Microsoft Visual C++
runtime into the binaries. Redistribution of those portions is governed by the
Microsoft Visual Studio license terms. This affects **binary** distributions
only; it does not apply to the source code.

---

## Windows SDK headers

The source uses Microsoft Windows SDK system headers (`windows.h`, `d3d11.h`,
`dxgi.h`, `tlhelp32.h`). These are part of the developer's Windows SDK
installation and are **not** redistributed in this repository.

---

## Not used

For the avoidance of doubt, Phoenix sRGB does **not** bundle or link MinHook,
Detours, or any other third-party hooking library, and vendors no external
dependencies. The shipped binaries import only `KERNEL32.dll`.
