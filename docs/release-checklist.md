# Release checklist

Run through this before tagging and publishing any release.

## Build
- [ ] Clean checkout; `src/`, `tests/`, `build.ps1`, docs present; no stray local files.
- [ ] `build.ps1 -Test` completes with no errors; all C++ targets compile at `/W4 /WX`.
- [ ] `dist/phoenix-srgb.exe` and `dist/phoenix-srgb.dll` produced.

## Tests
- [ ] Offline unit suite passes (identity_lut, bypass_config, discovery, init_status).
- [ ] `dumpbin -dependents` on both binaries shows **only** `KERNEL32.dll`.

## Runtime validation (required before a non-prerelease)
- [ ] Discord fully closed; record the Discord build version and `Discord.exe` SHA-256.
- [ ] Launch via `phoenix-srgb.exe`; launcher exits **0** and reports `IAT hook installed`.
- [ ] Log shows `... enabled`, `Hooked ... (slot 6)`, and `... ACTIVE: ... 33x33x33 ...`.
- [ ] Screenshot A/B (bypass off vs on) against the 20-patch sRGB reference; bypass
      within a small tolerance of the reference (see [validation.md](validation.md)).
- [ ] Discord closed cleanly; `Discord.exe` SHA-256 unchanged.

## Compatibility
- [ ] [compatibility.md](compatibility.md) updated with the Discord build this
      release was validated against (and its hash).
- [ ] README/compatibility claims scoped to validated builds only — no universal
      compatibility claims.

## Hashes & artifacts
- [ ] Record SHA-256 + size of `phoenix-srgb.exe` and `phoenix-srgb.dll`.
- [ ] Put those hashes in the release notes.
- [ ] Do not commit `dist/` or `build/` (they are git-ignored); attach binaries to
      the GitHub Release instead.

## Licensing
- [ ] `LICENSE` present (MIT; © d-floe + © sh-ayu for derived portions).
- [ ] `THIRD-PARTY-NOTICES.md` present and included alongside any binary archive.
- [ ] Verify the Phoenix Themes MIT text still matches upstream.

## Tag & publish
- [ ] Update `CHANGELOG.md` for the version.
- [ ] Tag `vX.Y.Z`; title and notes per the template.
- [ ] Mark as **pre-release** until a release has passed runtime validation.
