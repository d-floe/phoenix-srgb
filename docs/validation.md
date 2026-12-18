# Validation

This documents what has been measured about Phoenix sRGB's color output, and —
just as importantly — what has **not** been proven. The evidence is deliberately
labeled so the claims are not overstated.

Evidence labels: **[D]** directly verified · **[I]** strong inference · **[U]**
unresolved / not independently verified.

## Method

A 20-patch test image (grayscale ramp + primaries/secondaries + two skin tones,
each a large solid block) was displayed inside Discord at 1:1 and captured as a
lossless screenshot under two conditions:

- **Baseline** — Discord launched with the bypass **off** (native display-color
  transform active).
- **Bypass** — Discord launched with the bypass **on** (identity LUT substituted;
  confirmed by the `ACTIVE ... 33x33x33 R16G16B16A16_UNORM` log line).

Each patch center was sampled as a 21×21-pixel region average and compared,
per channel, against the reference RGB values **decoded from the source image**
(not assumed). No normalization or color correction was applied to either
capture. Per-region standard deviation was 0 across every patch in both captures,
confirming the sampling was valid.

## Results

| Condition | Max absolute per-channel deviation from the sRGB reference |
|---|---|
| Baseline (bypass off) | **122** (saturated primaries move a lot; neutrals ≤ 5) |
| Bypass (bypass on) | **1** |

**[D]** With the bypass enabled, every one of the 20 patches matched the decoded
sRGB reference to within **±1 least-significant bit** per channel — i.e. clean
sRGB passthrough in the captured output.

**[D]** The baseline (bypass off) showed the expected native sRGB→monitor
conversion (e.g. pure red measured ≈ 230, 58, 35; pure green ≈ 122, 250, 68).
These independently matched an offline prediction of Discord's transform computed
earlier in development, cross-validating the capture.

## Runtime revalidation — 2026-12-16

The renamed `phoenix-srgb` binaries were runtime-tested on **2026-12-16** against
Discord Phoenix build **`2.0.101652`** (executable SHA-256
`5936e95f13aa4112b1115afc9c2bd158b7d802681145f73d2f823dd202ce93b0`). The exact
binaries exercised were:

- `phoenix-srgb.exe` — SHA-256 `6f4f4d88e1b090e0287209c72dab7581fccfe7193ca971843cc2f96e679a97e7`
- `phoenix-srgb.dll` — SHA-256 `79ef9ca1ae1dbacf0b3bdf090ec073ccea96f14200c8a556c9eca55b29cf7f36`

**[D]** Discord was launched only through `phoenix-srgb.exe`; the launcher
returned exit code 0 (DLL loaded, IAT hook installed), and the DLL reached its
**ACTIVE** state (identity LUT substituted for the `33×33×33 R16G16B16A16_UNORM`
immutable texture), logged to `%LOCALAPPDATA%\phoenix-srgb\phoenix-srgb.log`.

**[D]** The 20-patch screenshot-based A/B comparison was repeated with the same
method and reference as above:

| Condition | Max absolute per-channel deviation from the sRGB reference |
|---|---|
| Baseline (`--no-bypass`) | **122** (e.g. green 0,255,0 → 122,250,68; red → 230,58,35) |
| Bypass (default) | **1** (all 20 patches ≤ 1 LSB) |

Per-region standard deviation was 0 across every patch. This reproduces the
earlier result on the renamed build.

**[D]** Discord's executable SHA-256 was unchanged before and after injection
(the hook is in-memory only), no Discord or launcher processes were left running,
and no Windows / ICC / GPU / monitor settings were modified.

Validation context: the first capture attempt was interrupted; Discord had
relaunched outside the launcher (a new process with a stale `ACTIVE` line left in
the log from the prior injected process). That instance was **not** trusted — it
was closed, the log archived, and a clean re-injection performed, confirming a
new LUT resource tied to the new process before any capture. The numbers above
come from that clean run, not from the interrupted attempt.

Scope: this is a **screenshot-based composed-output** measurement only. It is
**not** a direct framebuffer readback and **not** a physical/colorimeter
measurement (see the next section). The result applies to Discord build
`2.0.101652`; other builds are unverified. The preserved screenshots have not
been independently inspected by any third party.

## Runtime revalidation (remediated binaries) — 2026-12-17

The exception-safety / IAT-bounds / packaging remediation (source commit
`63267170be77b6df1670d5e8ac518fb1d31d38f3`) was runtime-revalidated on
**2026-12-17** to confirm it preserves the behavior recorded above. This is a
**separate** test from the 2026-12-16 run: it exercised **different binaries**,
freshly built from that commit, against the same Discord build.

Tested build identity:

- Source commit — `63267170be77b6df1670d5e8ac518fb1d31d38f3`
- Discord Phoenix — build **`2.0.101652`**, `Discord.exe` SHA-256
  `5936e95f13aa4112b1115afc9c2bd158b7d802681145f73d2f823dd202ce93b0`
- `phoenix-srgb.exe` — SHA-256 `1a6f835c2cbe3bc423dcdf42aa004d1409047669d5ddb6ebf7856ab1e0296fd5`
- `phoenix-srgb.dll` — SHA-256 `c0acef8509dccbe1b80cb52e4708068163cd881ddd3464baaf162e0894ff53ea`

These binary hashes differ from the 2026-12-16 build above **by design**: the
source changed (remediation commit) and MSVC builds are not bit-reproducible, so
the hashes identify *these* tested binaries and are not expected to reproduce
across independent builds.

**[D]** Discord was launched only through `phoenix-srgb.exe`. Both runs returned
launcher **exit code 0**, which confirms DLL loading and successful IAT hook
installation reported through the shared init-status channel (not the device-hook
or activation stages, which occur later at device creation and are confirmed
separately by the log below). Two further, distinct stages were then observed in
`%LOCALAPPDATA%\phoenix-srgb\phoenix-srgb.log`: the
`Hooked ID3D11Device CreateTexture3D (slot 6)` entry confirms device-vtable hook
installation, and the `ACTIVE: substituted identity LUT` entry confirms actual
identity-LUT activation. Per run:

- **Baseline (`--no-bypass`)** — `Hooked ID3D11Device CreateTexture3D (slot 6)`
  only; no `enabled` line and no `ACTIVE` line (vtable slot-6 hooked, but no LUT
  substitution — the correct off state).
- **Bypass (default on)** — the full sequence
  `phoenix-srgb enabled; awaiting display-color LUT creation` →
  `Hooked ID3D11Device CreateTexture3D (slot 6)` →
  `phoenix-srgb ACTIVE: substituted identity LUT (resource=…, 33x33x33 R16G16B16A16_UNORM)`,
  with no "did not match the expected display-color descriptor" warning.

This confirms, on the remediated binaries: DLL loading, IAT hook installation,
D3D11 device-vtable **slot-6** hook installation, and identity-LUT activation for
the `33×33×33 R16G16B16A16_UNORM` immutable resource. Discord rendered the
stimulus image normally throughout (interactive, no crash or corruption).

**[D]** The 20-patch screenshot-based A/B comparison was repeated with the **same
method and reference** as the sections above (21×21 center average per patch,
reference decoded from the source image, patch grid auto-located per image):

| Condition | Max absolute per-channel deviation from the sRGB reference |
|---|---|
| Baseline (`--no-bypass`) | **122** (e.g. green 0,255,0 → 122,250,68; red → 230,58,35) |
| Bypass (default) | **1** (all 20 patches ≤ 1 LSB/channel) |

Per-region standard deviation was 0 across every patch in both captures,
confirming valid sampling. This reproduces the result above on the remediated
build.

**[D]** `Discord.exe`'s SHA-256 was unchanged before and after injection (the
hook is in-memory only), no Discord or launcher processes were left running, and
no Windows / ICC / GPU / monitor settings were modified.

Limitations (unchanged in kind from the prior runs):

- This validates the **remediated binaries** (commit `63267170…`) on Discord
  **`2.0.101652`** only. It does **not** establish compatibility with every
  Discord build or hardware configuration.
- It is a **screenshot-based composed-output** measurement. **No** direct
  framebuffer readback and **no** colorimeter/physical-panel measurement were
  performed (see the next section for what that does and does not establish).
- The binary hashes above identify the specific tested binaries; they are **not**
  necessarily reproducible across independent MSVC builds of the same commit.

## What this does and does not establish

Three distinct kinds of measurement exist here; only the first was performed:

- **Screenshot-based measurement of composed output — PERFORMED. [D]** The
  pixel values Discord's composed output produces, as captured by a lossless
  screenshot and sampled over controlled center regions, equal the sRGB
  reference to ≤1 LSB per channel with the bypass on, and deviate by up to 122
  LSB with it off.
- **Direct framebuffer measurement — NOT performed.** Discord's own render-target
  (framebuffer) contents were not read back or inspected directly. The screenshot
  is an *indirect* proxy for the framebuffer; the inference that the two are equal
  relies on the assumption that the Windows desktop compositor (DWM) applies no
  additional transform on this SDR configuration. That assumption is reasonable
  for the tested setup but was not separately proven. **[I]/[U]**
- **Physical panel-emitted color measurement — NOT performed. [U]** No colorimeter
  or spectrophotometer was used. All claims are about pixel values in the captured
  output, not about light actually leaving the display.

In short: Phoenix sRGB demonstrably makes Discord's *output pixel values* sRGB
passthrough on the tested build. It does not, and this project does not claim to,
prove anything about absolute physical color.

## Reproducing

The test is screenshot-based and manual: display an sRGB 20-patch image in
Discord at 1:1 under each condition, capture lossless PNGs, and compare patch
centers to the decoded reference. Results depend on the specific Discord build,
monitor profile, and desktop composition settings; see
[compatibility.md](compatibility.md).
