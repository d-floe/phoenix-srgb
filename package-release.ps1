<#
.SYNOPSIS
  Package already-built, runtime-validated Phoenix sRGB binaries into a release
  ZIP plus a SHA256SUMS.txt. Verification-only: never builds, compiles, or
  modifies binaries, and never touches GitHub.

.DESCRIPTION
  The caller supplies the EXPECTED SHA-256 of each binary. The script refuses to
  package anything whose hash does not match, verifies the finished ZIP by
  re-expanding it (structure + inner binary hashes), and only then replaces any
  existing outputs. The replacement is FAILURE-RECOVERABLE, not atomic: existing
  outputs are backed up first, the new files are moved into place, and if any
  handled error occurs during that sequence the output directory is returned to
  its pre-run state (previous outputs restored, or left with no outputs if there
  were none to begin with). It is NOT crash-safe: a forced process kill or power
  loss midway through the multi-file move sequence is not guaranteed to roll
  back and may leave a ".bak-<n>" copy of a previous output beside the outputs.
  On any handled rollback that could not complete, the script reports exactly
  which artifact could not be restored and where its recoverable backup remains.
  Fails closed at every step.

  Checksum usability: SHA256SUMS.txt lists the ZIP (verifiable directly from the
  output directory) and the two binaries at their IN-ZIP paths
  (phoenix-srgb-<version>/phoenix-srgb.exe|dll), which resolve after the ZIP is
  extracted in that directory. SHA256SUMS.txt is a sibling of the ZIP and is
  NEVER placed inside it (no circular checksum).

.NOTES
  Written to run under Windows PowerShell 5.1 AND in ConstrainedLanguage mode:
  it uses only cmdlets (Compress-Archive, Expand-Archive, Get-FileHash,
  Set-Content, Get-Content, Move-Item, ...) and no .NET static calls / Add-Type.
  The ZIP hash is per-run (zip embeds mtimes) and is NOT reproducible; the stable
  guarantee is the inner binary hashes.

  TEST SEAM (-InternalTestFailAt): an INTERNAL testing-only parameter, NOT a
  normal user option. When set to one of 'backup_zip', 'backup_sums',
  'promote_zip' or 'promote_sums', the promotion step fails at exactly that
  point; when set to 'restore_zip' or 'restore_sums', the script forces a
  controlled promotion failure (at the 'promote_zip' point, so both backups are
  taken and nothing is placed) and then makes that artifact's restore fail, so
  the offline suite can cover the ROLLBACK INCOMPLETE path deterministically
  (never by locking files or relying on filesystem accidents). It defaults to
  empty and is honored ONLY when explicitly passed: no environment variable or
  ambient state can ever activate failure injection during a normal run.

  Exit codes: 0 ok; 2 bad args; 3 missing input; 4 hash mismatch;
  5 output exists (no -Force); 6 zip verification failed;
  7 checksum-file verification failed; 8 promotion failed (rollback attempted;
  the message states exactly what was restored, or where a recoverable backup
  remains if a restore could not complete).
#>
[CmdletBinding()]
param(
  [Parameter(Mandatory=$true)] [string] $Version,
  [Parameter(Mandatory=$true)] [string] $ExePath,
  [Parameter(Mandatory=$true)] [string] $DllPath,
  [Parameter(Mandatory=$true)] [string] $ExeSha256,
  [Parameter(Mandatory=$true)] [string] $DllSha256,
  [string] $LicensePath = (Join-Path $PSScriptRoot 'LICENSE'),
  [string] $NoticesPath = (Join-Path $PSScriptRoot 'THIRD-PARTY-NOTICES.md'),
  [string] $OutDir      = (Join-Path $PSScriptRoot 'dist'),
  [string] $Arch        = 'win-x64',
  [switch] $Force,
  # INTERNAL, testing-only. Not a normal user option. See .NOTES "TEST SEAM".
  # Honored only when explicitly passed; empty (the default) disables injection.
  [ValidateSet('','backup_zip','backup_sums','promote_zip','promote_sums','restore_zip','restore_sums')]
  [string] $InternalTestFailAt = '',
  # INTERNAL, testing-only. Not a normal user option. When -InternalTestClassify
  # is passed, the script runs ONLY the archive-layout classifier against the
  # synthetic ';'-separated relative paths in -InternalTestRels, prints
  # "CLASSIFY:<decision>", and exits (0 for keep/recompress, 6 for a fail-closed
  # decision) WITHOUT reading inputs or producing an archive. This lets the three
  # routing branches be covered deterministically under ConstrainedLanguage on
  # any Microsoft.PowerShell.Archive version. Honored only when the switch is
  # passed; empty/absent -InternalTestRels classifies the empty set.
  [switch] $InternalTestClassify,
  [AllowEmptyString()] [string] $InternalTestRels = ''
)

$ErrorActionPreference = 'Stop'
$script:ExitCode = 0

function Fail([int]$code, [string]$msg) { $script:ExitCode = $code; throw $msg }
function Get-Sha256Hex([string]$path) { return (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant() }

# Canonical full path of an EXISTING filesystem item. Resolves 8.3 short names
# (e.g. $env:TEMP = C:\Users\RUNNER~1\... on GitHub-hosted runners) to the same
# long form Get-ChildItem returns in .FullName. Relative paths are then computed
# as child.FullName minus this canonical base, which is correct no matter how the
# base was spelled -- NOT a fixed-width compensation for one observed mismatch.
# Cmdlet-only (CLM-safe).
function Get-CanonicalPath([string]$path) { return (Get-Item -LiteralPath $path).FullName }

# Expand $zip into a throwaway temp dir and return the forward-slash relative
# paths of every file it contains. Cmdlet-only (CLM-safe: only [string] instance
# methods). Removes its extraction dir on success AND failure. The comma operator
# keeps a 0/1-element result an array.
function Get-ZipRelPaths([string]$zip) {
  $ex = Join-Path $env:TEMP ("psrgb-zipls-" + (Get-Random))
  try {
    if (Test-Path -LiteralPath $ex) { Remove-Item -LiteralPath $ex -Recurse -Force }
    Expand-Archive -LiteralPath $zip -DestinationPath $ex -Force
    # Canonicalize the extraction root so its string form matches the prefix of
    # the enumerated children's .FullName (see Get-CanonicalPath). Without this,
    # an 8.3-short $env:TEMP makes Substring($ex.Length+1) miscount and leak a
    # path fragment as a bogus leading entry segment.
    $base = Get-CanonicalPath $ex
    $rels = @()
    foreach ($f in (Get-ChildItem -LiteralPath $base -Recurse -File)) {
      $rels += $f.FullName.Substring($base.Length + 1).Replace('\','/')
    }
    return ,$rels
  } finally {
    if (Test-Path -LiteralPath $ex) { Remove-Item -LiteralPath $ex -Recurse -Force -ErrorAction SilentlyContinue }
  }
}

# Classify a freshly produced archive's entry list WITHOUT predicting Compress-
# Archive's directory semantics: decide purely from the real relative paths.
#   'keep'       every entry is exactly <folderName>/<file> (one level) -> correct
#   'recompress' every entry is a bare file at the root (no '/')        -> the
#                newer "contents-only" module stripped the top folder; rebuild
#                from the parent so the version folder is restored
#   'bad:empty'  no entries
#   'bad:nested' all prefixed but something sits deeper than one level
#   'bad:mixed'  any other combination (some prefixed/some not; stray dirs)
# Pure string logic only ([string].StartsWith/.Substring/.Contains) -> CLM-safe
# and independent of which Microsoft.PowerShell.Archive version is installed.
function Get-ArchiveLayoutDecision([string[]]$rels, [string]$folderName) {
  $rels = @($rels | Where-Object { $null -ne $_ -and $_ -ne '' })
  if ($rels.Count -eq 0) { return 'bad:empty' }
  $pfx = "$folderName/"
  $allPrefixed = $true; $allFlat = $true; $nested = $false
  foreach ($r in $rels) {
    if ($r.StartsWith($pfx)) {
      $allFlat = $false
      $rest = $r.Substring($pfx.Length)
      if ($rest -eq '' -or $rest.Contains('/')) { $nested = $true }
    } else {
      $allPrefixed = $false
      if ($r.Contains('/')) { $allFlat = $false }
    }
  }
  if ($allPrefixed) { if ($nested) { return 'bad:nested' } else { return 'keep' } }
  if ($allFlat)     { return 'recompress' }
  return 'bad:mixed'
}

# TEST SEAM (inert unless -InternalTestFailAt is passed); see .NOTES. Lets the
# offline suite force a failure at a precise point in the promotion sequence.
# Reads only the script parameter -- never an environment variable or any other
# ambient state -- so a normal run can never trigger injection.
function Test-FailSeam([string]$point) {
  if ($script:InternalTestFailAt -eq $point) {
    throw "TEST-SEAM forced failure at '$point'."
  }
}

$tmpZip = $null; $tmpSums = $null; $stageRoot = $null; $extractRoot = $null

try {
  # --- 1. Validate arguments -------------------------------------------------
  $v = $Version.Trim()
  if ($v -notmatch '^v?\d+\.\d+\.\d+([-.][0-9A-Za-z.-]+)?$') { Fail 2 "Invalid -Version '$Version' (expected e.g. 0.1.0 or v0.1.0)." }
  if ($v.StartsWith('v')) { $vtag = $v } else { $vtag = "v$v" }
  $folderName = "phoenix-srgb-$vtag"

  # INTERNAL classify seam (see .NOTES / param help): exercise ONLY the archive-
  # layout classifier against a synthetic entry list, then exit. Honored solely
  # when -InternalTestClassify is passed; it reads no inputs and writes nothing.
  if ($InternalTestClassify) {
    $testRels = @()
    if ($InternalTestRels -ne '') { $testRels = $InternalTestRels -split ';' }
    $decision = Get-ArchiveLayoutDecision $testRels $folderName
    Write-Host "CLASSIFY:$decision"
    if ($decision -eq 'keep' -or $decision -eq 'recompress') { $script:ExitCode = 0 } else { $script:ExitCode = 6 }
    exit $script:ExitCode
  }

  if ($ExeSha256 -notmatch '^[0-9a-fA-F]{64}$') { Fail 2 "-ExeSha256 is not a 64-hex SHA-256." }
  if ($DllSha256 -notmatch '^[0-9a-fA-F]{64}$') { Fail 2 "-DllSha256 is not a 64-hex SHA-256." }
  $expExe = $ExeSha256.ToLowerInvariant()
  $expDll = $DllSha256.ToLowerInvariant()

  foreach ($p in @($ExePath, $DllPath, $LicensePath, $NoticesPath)) {
    if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { Fail 3 "Required input not found: $p" }
  }

  $zipName    = "phoenix-srgb-$vtag-$Arch.zip"
  if (-not (Test-Path -LiteralPath $OutDir)) { New-Item -ItemType Directory -Force -Path $OutDir | Out-Null }
  # Canonical long form (8.3-safe; see Get-CanonicalPath). Resolve-Path PRESERVES
  # an 8.3 short spelling (e.g. C:\Users\RUNNER~1\... passed as -OutDir on a
  # GitHub runner), so paths derived from it -- including the recoverable
  # '<name>.bak-<n>' path reported on ROLLBACK INCOMPLETE -- would not match the
  # long-form path Get-ChildItem/Explorer show. Canonicalizing here makes every
  # derived path (final slots, backups, the reported recoverable path) match the
  # filesystem regardless of how -OutDir was spelled.
  $OutDirFull = Get-CanonicalPath $OutDir
  $zipFinal   = Join-Path $OutDirFull $zipName
  $sumsFinal  = Join-Path $OutDirFull 'SHA256SUMS.txt'

  # --- 2. Output guard (do not clobber unless -Force) ------------------------
  if (-not $Force) {
    foreach ($o in @($zipFinal, $sumsFinal)) {
      if (Test-Path -LiteralPath $o) { Fail 5 "Output already exists (use -Force to overwrite): $o" }
    }
  }

  # --- 3. Pre-package hash check (fail before producing anything) ------------
  $gotExe = Get-Sha256Hex $ExePath
  $gotDll = Get-Sha256Hex $DllPath
  if ($gotExe -ne $expExe) { Fail 4 "EXE hash mismatch.`n  expected $expExe`n  actual   $gotExe`n  file     $ExePath" }
  if ($gotDll -ne $expDll) { Fail 4 "DLL hash mismatch.`n  expected $expDll`n  actual   $gotDll`n  file     $DllPath" }

  # --- 4. Stage payload (exe, dll, LICENSE, THIRD-PARTY-NOTICES only) --------
  $sfx         = Get-Random
  $stageRoot   = Join-Path $env:TEMP "psrgb-pkg-$sfx"
  $stageInner  = Join-Path $stageRoot $folderName
  New-Item -ItemType Directory -Force -Path $stageInner | Out-Null
  Copy-Item -LiteralPath $ExePath     -Destination (Join-Path $stageInner 'phoenix-srgb.exe')
  Copy-Item -LiteralPath $DllPath     -Destination (Join-Path $stageInner 'phoenix-srgb.dll')
  Copy-Item -LiteralPath $LicensePath -Destination (Join-Path $stageInner 'LICENSE')
  Copy-Item -LiteralPath $NoticesPath -Destination (Join-Path $stageInner 'THIRD-PARTY-NOTICES.md')

  # --- 5. Create the ZIP into a TEMP file in OutDir (same volume) ------------
  $tmpZip = Join-Path $OutDirFull "_pkgtmp-$sfx.zip"
  if (Test-Path -LiteralPath $tmpZip) { Remove-Item -LiteralPath $tmpZip -Force }

  # Compress-Archive's treatment of a DIRECTORY argument differs by
  # Microsoft.PowerShell.Archive version: 1.0.1.0 (Windows 10) keeps the version
  # folder NAME as an entry prefix (phoenix-srgb-<ver>/<file>), while the newer
  # in-box module on windows-2022 archives only the folder's CONTENTS (bare files
  # at the archive root). Rather than PREDICT which is in effect (a separate
  # synthetic probe mispredicted on the runner), compress once and INSPECT THE
  # ACTUAL ARCHIVE, then self-correct. Keying off the exact bytes we are about to
  # ship makes a probe-vs-real divergence impossible. Cmdlet-only (CLM-safe),
  # both calls use -LiteralPath (never a wildcard, so path metacharacters [ ] *
  # stay safe), and any unexpected/ambiguous layout FAILS CLOSED. Step 6
  # re-expands and remains the final exact-four-entry gate regardless.
  Compress-Archive -LiteralPath $stageInner -DestinationPath $tmpZip -Force
  $relsSeen = Get-ZipRelPaths $tmpZip
  switch (Get-ArchiveLayoutDecision $relsSeen $folderName) {
    'keep' {
      # Old-style module already produced phoenix-srgb-<ver>/<file>. Keep it.
    }
    'recompress' {
      # Newer "contents-only" module stripped the top folder. Recreate from the
      # PARENT, whose only child is the version folder, so its subtree is
      # preserved as phoenix-srgb-<ver>/<file>. Re-inspect the replacement: do
      # NOT assume the fallback produced the correct layout.
      Remove-Item -LiteralPath $tmpZip -Force
      Compress-Archive -LiteralPath $stageRoot -DestinationPath $tmpZip -Force
      $relsAfter = Get-ZipRelPaths $tmpZip
      if ((Get-ArchiveLayoutDecision $relsAfter $folderName) -ne 'keep') {
        Fail 6 ("Fallback recompression did not yield the expected " +
                "phoenix-srgb-<ver>/<file> layout (entries: $($relsAfter -join ', ')).")
      }
    }
    default {
      Fail 6 ("Unexpected archive layout from Compress-Archive; refusing to " +
              "produce a possibly-malformed archive (entries: $($relsSeen -join ', ')).")
    }
  }

  # --- 6. Verify the finished ZIP by re-expanding it (fail closed) ----------
  $extractRoot = Join-Path $env:TEMP "psrgb-vfy-$sfx"
  if (Test-Path -LiteralPath $extractRoot) { Remove-Item -LiteralPath $extractRoot -Recurse -Force }
  Expand-Archive -LiteralPath $tmpZip -DestinationPath $extractRoot -Force
  # Canonicalize (8.3-safe; see Get-CanonicalPath) so the rel-path Substring
  # below -- and the inner-file Join-Paths -- use the same long form that
  # Get-ChildItem returns in .FullName.
  $extractRoot = Get-CanonicalPath $extractRoot

  $found = @()
  foreach ($f in (Get-ChildItem -LiteralPath $extractRoot -Recurse -File)) {
    $rel = $f.FullName.Substring($extractRoot.Length + 1).Replace('\','/')
    $found += $rel
    if ($rel -match '(?i)SHA256SUMS') { Fail 6 "ZIP must not contain a checksum file: $rel" }
  }
  $expectedEntries = @(
    "$folderName/phoenix-srgb.exe",
    "$folderName/phoenix-srgb.dll",
    "$folderName/LICENSE",
    "$folderName/THIRD-PARTY-NOTICES.md"
  )
  $missing = @($expectedEntries | Where-Object { $found -notcontains $_ })
  $extra   = @($found          | Where-Object { $expectedEntries -notcontains $_ })
  if ($missing.Count -gt 0) { Fail 6 "ZIP missing expected entries: $($missing -join ', ')" }
  if ($extra.Count   -gt 0) { Fail 6 "ZIP has unexpected entries: $($extra -join ', ')" }

  $inExe = Join-Path $extractRoot (Join-Path $folderName 'phoenix-srgb.exe')
  $inDll = Join-Path $extractRoot (Join-Path $folderName 'phoenix-srgb.dll')
  if ((Get-Sha256Hex $inExe) -ne $expExe) { Fail 6 "Inner EXE hash differs from expected after zip round-trip." }
  if ((Get-Sha256Hex $inDll) -ne $expDll) { Fail 6 "Inner DLL hash differs from expected after zip round-trip." }

  # --- 7. Hash the ZIP, then write SHA256SUMS to a TEMP file -----------------
  $zipHash = Get-Sha256Hex $tmpZip
  $lines = @(
    "$zipHash  $zipName",
    "$expExe  $folderName/phoenix-srgb.exe",
    "$expDll  $folderName/phoenix-srgb.dll"
  )
  # ASCII content (all hex/paths are ASCII) => no BOM; embedded LF kept verbatim.
  $content = ($lines -join "`n") + "`n"
  $tmpSums = Join-Path $OutDirFull "_pkgtmp-$sfx.sha256"
  Set-Content -LiteralPath $tmpSums -Value $content -NoNewline -Encoding Ascii

  $readBack = Get-Content -LiteralPath $tmpSums -Raw
  if ($readBack -match '(?im)^\S+\s+SHA256SUMS\.txt\s*$') { Fail 7 "SHA256SUMS.txt must not reference itself." }
  $readLines = @($readBack -split "`n" | Where-Object { $_.Trim() -ne '' })
  if ($readLines.Count -ne 3) { Fail 7 "SHA256SUMS.txt should have exactly 3 lines." }

  # --- 8. Promote outputs: FAILURE-RECOVERABLE, NOT atomic ------------------
  # Back up any existing outputs, then move the verified temp files into place.
  # $zipBak/$sumsBak are the chosen backup PATHS; a backup only EXISTS once its
  # Move-Item succeeds (so the catch keys on Test-Path, never on assignment).
  # $zipPlaced/$sumsPlaced record that a NEW file was actually moved into the
  # final slot (so the catch removes a new file only when one is really there).
  # Restore-failure injection ('restore_zip'/'restore_sums') forces a controlled
  # promotion failure at the 'promote_zip' point (both backups taken, nothing
  # placed) and then makes the named artifact's restore fail -- covering the
  # ROLLBACK INCOMPLETE path without locked files or filesystem accidents.
  $restoreFail = ($InternalTestFailAt -eq 'restore_zip' -or $InternalTestFailAt -eq 'restore_sums')
  $zipBak = "$zipFinal.bak-$sfx"; $sumsBak = "$sumsFinal.bak-$sfx"
  $zipPlaced = $false; $sumsPlaced = $false
  try {
    if (Test-Path -LiteralPath $zipFinal)  { Test-FailSeam 'backup_zip';  Move-Item -LiteralPath $zipFinal  -Destination $zipBak }
    if (Test-Path -LiteralPath $sumsFinal) { Test-FailSeam 'backup_sums'; Move-Item -LiteralPath $sumsFinal -Destination $sumsBak }
    if ($InternalTestFailAt -eq 'promote_zip' -or $restoreFail) { throw "TEST-SEAM forced failure at 'promote_zip'." }
    Move-Item -LiteralPath $tmpZip  -Destination $zipFinal
    $zipPlaced = $true
    Test-FailSeam 'promote_sums'
    Move-Item -LiteralPath $tmpSums -Destination $sumsFinal
    $sumsPlaced = $true
  }
  catch {
    $promoteErr = "$_"
    $restoreProblems = @()
    foreach ($it in @(
        @{ Final = $zipFinal;  Bak = $zipBak;  Placed = $zipPlaced;  Name = 'ZIP';            Restore = 'restore_zip'  },
        @{ Final = $sumsFinal; Bak = $sumsBak; Placed = $sumsPlaced; Name = 'SHA256SUMS.txt'; Restore = 'restore_sums' }
      )) {
      $final = $it.Final; $bak = $it.Bak; $placed = $it.Placed; $name = $it.Name; $restorePt = $it.Restore
      if (Test-Path -LiteralPath $bak) {
        # A previous output was backed up -> it MUST be restored. First clear
        # whatever occupies the slot (a newly placed file, if any); never delete
        # the backup.
        if (Test-Path -LiteralPath $final) { Remove-Item -LiteralPath $final -Force -ErrorAction SilentlyContinue }
        if (Test-Path -LiteralPath $final) {
          $restoreProblems += "$name : could not clear the new file at '$final'; the previous version is preserved at backup '$bak'."
        } else {
          # Restore backup -> final (skipped only when a test seam forces THIS
          # restore to fail; the backup is left untouched either way).
          if ($InternalTestFailAt -ne $restorePt) {
            Move-Item -LiteralPath $bak -Destination $final -Force -ErrorAction SilentlyContinue
          }
          if (-not (Test-Path -LiteralPath $final)) {
            $restoreProblems += "$name : RESTORE FAILED; the previous version is preserved at backup '$bak' (move it back to '$final' by hand)."
          }
        }
      }
      elseif ($placed -and (Test-Path -LiteralPath $final)) {
        # No previous output existed, but we placed a new (now-orphaned) file.
        # Return to the pre-run no-output state so no unverified half-set of
        # outputs is presented as valid.
        Remove-Item -LiteralPath $final -Force -ErrorAction SilentlyContinue
        if (Test-Path -LiteralPath $final) {
          $restoreProblems += "$name : could not remove the orphaned new file at '$final' (no previous version existed to restore)."
        }
      }
      # else: no backup exists AND nothing was placed -> the original (if any)
      # was never touched; nothing to do.
    }
    if ($restoreProblems.Count -gt 0) {
      Fail 8 "Promotion failed ($promoteErr). ROLLBACK INCOMPLETE:`n  - $($restoreProblems -join "`n  - ")"
    } else {
      Fail 8 "Promotion failed ($promoteErr). Previous outputs were restored (the output directory was returned to its pre-run state)."
    }
  }
  # Success: both new files are in place. Discard the (now-stale) backups.
  if (Test-Path -LiteralPath $zipBak)  { Remove-Item -LiteralPath $zipBak  -Force -ErrorAction SilentlyContinue }
  if (Test-Path -LiteralPath $sumsBak) { Remove-Item -LiteralPath $sumsBak -Force -ErrorAction SilentlyContinue }

  Write-Host "Packaged OK:"
  Write-Host "  $zipFinal"
  Write-Host "  $sumsFinal"
  Write-Host "ZIP sha256 : $zipHash"
  Write-Host "EXE sha256 : $expExe"
  Write-Host "DLL sha256 : $expDll"
  Write-Host ""
  Write-Host "Verify (from the output directory):"
  Write-Host "  Get-FileHash .\$zipName -Algorithm SHA256   # compare to the ZIP line"
  Write-Host "  Expand-Archive .\$zipName -DestinationPath .  # creates $folderName\"
  Write-Host "  # with sha256sum present:  sha256sum -c SHA256SUMS.txt"
}
catch {
  if ($script:ExitCode -eq 0) { $script:ExitCode = 1 }
  # -ErrorAction Continue: $ErrorActionPreference is 'Stop', which would make
  # Write-Error itself terminating -- that would skip the 'exit' below and let
  # the process fall back to exit code 1, masking the real Fail code. Writing
  # non-terminating keeps the diagnostic on the error stream AND lets the
  # intended exit code be delivered.
  Write-Error ($_ | Out-String) -ErrorAction Continue
}
finally {
  foreach ($t in @($tmpZip, $tmpSums)) {
    if ($t -and (Test-Path -LiteralPath $t)) { Remove-Item -LiteralPath $t -Force -ErrorAction SilentlyContinue }
  }
  foreach ($d in @($stageRoot, $extractRoot)) {
    if ($d -and (Test-Path -LiteralPath $d)) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }
  }
}

exit $script:ExitCode
