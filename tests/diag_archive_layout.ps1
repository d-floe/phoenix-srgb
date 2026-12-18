<#
  READ-ONLY CI DIAGNOSTIC — not part of the test suite, not the packager.

  Purpose: locate where the unexpected '00/' path segment seen on the
  windows-2022 runner originates — in the ZIP's raw central-directory entry
  names (written by Compress-Archive) or injected by Expand-Archive.

  It reproduces package-release.ps1's Step-5 compression in isolation on fresh
  fake files (layout is independent of file contents). It NEVER imports, calls,
  or modifies package-release.ps1 / its classifier / its verifier, never touches
  real binaries or releases, and ALWAYS exits 0 (observe-only): the real pass/
  fail signal stays with the packaging-test step. Every line is printed and also
  written under diag-archive/ so it survives even though the packaging step
  fails. The produced archives (inner.zip, parent.zip) and transcript (diag.txt)
  are preserved under diag-archive/; only the temp staging tree is cleaned up
  (in a finally).
#>
$ErrorActionPreference = 'Stop'
$diag = Join-Path (Get-Location) 'diag-archive'
New-Item -ItemType Directory -Force -Path $diag | Out-Null
$transcript = Join-Path $diag 'diag.txt'
function Log($m) { $m | Tee-Object -FilePath $transcript -Append }

function Inspect($zip, $label) {
  Log "`n################ $label ################"
  Log "archive: $zip  ($((Get-Item -LiteralPath $zip).Length) bytes)"

  # (1) RAW stored entry names WITHOUT extraction — preferred runner tool.
  Log "--- raw entry names: tar -tf ---"
  $tar = Get-Command tar -ErrorAction SilentlyContinue
  if ($tar) {
    Log "tar: $($tar.Source)"
    $o = & tar -tf $zip 2>&1
    Log "tar exit: $LASTEXITCODE"
    foreach ($e in $o) { Log "  [tar] $e" }
  } else { Log "  tar NOT on PATH" }

  # (1b) Authoritative central-directory read via .NET (CI runner is
  #      FullLanguage; this file is CI-only and is NOT package-release.ps1,
  #      which stays cmdlet-only/CLM-safe). Wrapped so the block degrades
  #      gracefully if unavailable.
  Log "--- raw entry names: .NET ZipFile.OpenRead (authoritative) ---"
  try {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zf = [System.IO.Compression.ZipFile]::OpenRead($zip)
    try { foreach ($en in $zf.Entries) { Log "  [net] '$($en.FullName)'" } }
    finally { $zf.Dispose() }
  } catch { Log "  ZipFile unavailable: $($_.Exception.Message)" }

  # (2) Independently record the Expand-Archive tree — this is EXACTLY what
  #     Step 6's verifier and Get-ZipRelPaths observe.
  Log "--- Expand-Archive tree (what Step 6 verifier / Get-ZipRelPaths sees) ---"
  $ex = Join-Path $diag ($label + '-expanded')
  if (Test-Path -LiteralPath $ex) { Remove-Item -LiteralPath $ex -Recurse -Force }
  Expand-Archive -LiteralPath $zip -DestinationPath $ex -Force
  foreach ($f in (Get-ChildItem -LiteralPath $ex -Recurse -File)) {
    Log ("  [exp] " + ($f.FullName.Substring($ex.Length + 1) -replace '\\','/'))
  }
}

Log "Host: PowerShell $($PSVersionTable.PSVersion) ($($ExecutionContext.SessionState.LanguageMode))"
Log "Archive module: $((Get-Module -ListAvailable Microsoft.PowerShell.Archive | Select-Object -First 1).Version)"

# Stage the SAME shape package-release.ps1 uses: <stageRoot>/<folder>/<4 files>.
$folder     = 'phoenix-srgb-v9.9.9'
$stageRoot  = Join-Path $env:TEMP ("psrgb-diag-" + (Get-Random))
$stageInner = Join-Path $stageRoot $folder
try {
  New-Item -ItemType Directory -Force -Path $stageInner | Out-Null
  foreach ($n in 'phoenix-srgb.exe','phoenix-srgb.dll','LICENSE','THIRD-PARTY-NOTICES.md') {
    Set-Content -LiteralPath (Join-Path $stageInner $n) -Value $n -NoNewline
  }
  Log "stageRoot  = $stageRoot"
  Log "stageInner = $stageInner"

  # A) The exact primary call from package-release.ps1 step 5.
  $zipInner = Join-Path $diag 'inner.zip'
  if (Test-Path -LiteralPath $zipInner) { Remove-Item -LiteralPath $zipInner -Force }
  Compress-Archive -LiteralPath $stageInner -DestinationPath $zipInner -Force
  Inspect $zipInner 'compress-stageInner'

  # B) The adaptive 'recompress' fallback call — what it WOULD produce on this
  #    module (informs the next fix; secondary to the '00/' question).
  $zipParent = Join-Path $diag 'parent.zip'
  if (Test-Path -LiteralPath $zipParent) { Remove-Item -LiteralPath $zipParent -Force }
  Compress-Archive -LiteralPath $stageRoot -DestinationPath $zipParent -Force
  Inspect $zipParent 'compress-stageRoot'

  Log "`n=== Interpretation ==="
  Log "For each archive, compare [net] (authoritative stored names) with [exp]:"
  Log " * [net] shows '$folder/<file>' but [exp] shows '00/...' => Expand-Archive"
  Log "   injects '00/' (so Step 6's extraction-based verifier is confounded too)."
  Log " * [net] already shows '00/...'                          => Compress-Archive"
  Log "   wrote '00/' into the central directory."
  Log " * [tar] is an independent cross-check of [net]."
}
finally {
  # Clean ONLY the temp staging tree; preserve inner.zip/parent.zip/diag.txt
  # (and the *-expanded trees) under diag-archive/ for artifact upload.
  if (Test-Path -LiteralPath $stageRoot) {
    Remove-Item -LiteralPath $stageRoot -Recurse -Force -ErrorAction SilentlyContinue
  }
}

Log "`nDiagnostic complete (observe-only). Artifacts under: $diag"
exit 0
