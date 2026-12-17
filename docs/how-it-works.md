# How Phoenix sRGB works

This document explains the mechanism in more depth than the README.

## Background: Discord's display-color transform

Discord's Phoenix client composites its UI on the GPU with Direct3D 11. Late in
its frame, a pixel shader applies a **global color-managed conversion** from sRGB
to the monitor's color space, derived from the monitor's ICC profile. The
conversion is implemented as a **3D lookup table (cLUT)**:

- The LUT is a **33×33×33** 3D texture, format **`R16G16B16A16_UNORM`**, usage
  `IMMUTABLE`, bound as a shader resource.
- The shader samples it with trilinear filtering using standard half-texel cLUT
  addressing. A LUT whose node `(x, y, z)` stores exactly `(x/32, y/32, z/32)` is
  an **identity** transform: the sampled output equals the input.

Replacing Discord's LUT contents with that identity table makes the shader a
no-op for color, so sRGB values reach the compositor unchanged — the same result
you would get if Discord applied no display conversion at all. Your monitor's
hardware calibration (VCGT) and everything else on the system are unaffected.

## The two components

### Launcher (`phoenix-srgb.exe`)

1. Discovers your installed Discord Phoenix build (newest valid versioned
   install; fails closed if ambiguous).
2. Creates the Discord process **suspended** (`CREATE_SUSPENDED`).
3. Allocates memory in the child, writes the DLL path, and queues
   `LoadLibraryW(dll)` as an **asynchronous procedure call (APC)** on the child's
   primary thread ("Early-Bird" injection).
4. Passes the enable flag through the child's environment.
5. Resumes the thread. The APC runs during the process loader's initialization,
   before Discord's own startup code — the intended window for the DLL to install
   its import hook after the loader has resolved the main image's imports and
   before Discord creates its Direct3D device. This ordering is a property of the
   Windows loader that the project relies on; in practice it is confirmed by the
   bypass taking effect.
6. Verifies the DLL mapped and reports status (see exit codes in the README).

The launcher injects **only** into the Discord process it starts; it never
injects into an already-running Discord.

### Injected DLL (`phoenix-srgb.dll`)

During `DLL_PROCESS_ATTACH` (kept minimal and loader-safe):

1. Pins itself in the process so its hooks can never be unmapped.
2. Reads the enable flag from the environment.
3. Patches Discord's **Import Address Table** entry for
   `d3d11.dll!D3D11CreateDevice` to point at its own function.
4. Publishes the patch result over a small shared-memory channel so the launcher
   can report whether the hook installed.

Then, at runtime:

5. When Discord calls `D3D11CreateDevice`, the DLL forwards to the real function,
   then patches **slot 6** (`CreateTexture3D`) of the returned device's vtable.
   The slot index is verified at build time against the SDK's interface layout.
6. When Discord calls `CreateTexture3D`, the DLL checks the descriptor. If the
   bypass is enabled **and** the descriptor exactly matches the display-color LUT
   (geometry, format, usage, bind flags, and initial-data pitches all match), it
   swaps **only the initial-data pointer** to a process-lifetime identity buffer
   and forwards everything else unchanged. Any other texture is passed straight
   through.

The DLL maintains a per-vtable record of the original `CreateTexture3D` (so
multiple devices, driver fallbacks, and device re-creation are each handled
correctly), and forwards the caller's original data on any error. The hooked
Direct3D entry points are written so that no C++ exception crosses the
Direct3D/COM boundary: the substitution-preparation step is wrapped in a handler,
the diagnostic logger allocates nothing and cannot throw, the lock around the
per-vtable record is released on every path (including an allocation failure),
and those entry points are declared `noexcept`. If any internal step fails, the
call falls back to Discord's original behavior.

## What it deliberately does not touch

- It never reads or copies Discord's own LUT contents; it only *provides
  replacement data* for the one matching texture.
- It patches Discord's in-memory import table and device vtable only; Discord's
  on-disk files are never modified.
- It changes no Windows, ICC, GPU, or monitor setting.

## Why injection (and not a config file or proxy DLL)

The transform lives entirely inside Discord's compiled renderer; there is no
setting, file, or API to disable it from outside. Intercepting the exact GPU call
that builds the LUT is the least invasive point that reliably neutralizes just
that one effect while leaving the rest of Discord — and the rest of the system —
untouched.
