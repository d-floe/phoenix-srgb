<#
  Offline test suite for package-release.ps1.

  Uses FAKE binaries/legal files in a temp sandbox — never the real release
  binaries, never creates a real release package, never touches GitHub. Runs the
  packager as a child process under the SAME PowerShell host that runs this
  script, so running this under Windows PowerShell 5.1 tests the packager on 5.1.

  CLM-safe: cmdlets only (no .NET static calls / Add-Type), so it runs in
  ConstrainedLanguage mode as well.

  Usage:
    powershell -NoProfile -ExecutionPolicy Bypass -File tests\test_package_release.ps1   # 5.1
    pwsh       -NoProfile -File tests\test_package_release.ps1                            # 7.x
#>
$ErrorActionPreference = 'Stop'

$script:Pass = 0
$script:Fail = 0
function Check([bool]$cond, [string]$name) {
  if ($cond) { $script:Pass++; Write-Host "  PASS: $name" }
  else       { $script:Fail++; Write-Host "  FAIL: $name" }
}

$ScriptUnderTest = Join-Path (Split-Path -Parent $PSScriptRoot) 'package-release.ps1'
if (-not (Test-Path -LiteralPath $ScriptUnderTest)) { throw "package-release.ps1 not found at $ScriptUnderTest" }

$HostExe = (Get-Process -Id $PID).Path
Write-Host "PowerShell $($PSVersionTable.PSVersion) ($($ExecutionContext.SessionState.LanguageMode)) via $HostExe"

function Invoke-Packager([string[]]$pkgArgs) {
  # Use the call operator with array splatting so each argument (including the
  # script path, which contains spaces) is passed/quoted correctly. Start-Process
  # -ArgumentList does NOT quote array elements and breaks on spaces.
  $full = @('-NoProfile','-ExecutionPolicy','Bypass','-File', $ScriptUnderTest) + $pkgArgs
  & $HostExe @full | Out-Null
  return $LASTEXITCODE
}
function Invoke-PackagerCapture([string[]]$pkgArgs) {
  # Same child invocation, but merge stdout+stderr and return the text so a test
  # can inspect the packager's rollback diagnostics. Relax ErrorActionPreference
  # locally: with 2>&1 the child's stderr becomes NativeCommandError records that
  # would otherwise terminate under the script-wide 'Stop'.
  $full = @('-NoProfile','-ExecutionPolicy','Bypass','-File', $ScriptUnderTest) + $pkgArgs
  $old = $ErrorActionPreference
  $ErrorActionPreference = 'Continue'
  try   { $out = (& $HostExe @full 2>&1 | Out-String); $code = $LASTEXITCODE }
  finally { $ErrorActionPreference = $old }
  return @{ Code = $code; Out = $out }
}
function Sha256Hex([string]$path) { return (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant() }

$Sandbox = Join-Path $env:TEMP ("psrgb-test-" + (Get-Random))
New-Item -ItemType Directory -Force -Path $Sandbox | Out-Null
try {
  $srcExe = Join-Path $Sandbox 'phoenix-srgb.exe'
  $srcDll = Join-Path $Sandbox 'phoenix-srgb.dll'
  $lic    = Join-Path $Sandbox 'LICENSE'
  $notes  = Join-Path $Sandbox 'THIRD-PARTY-NOTICES.md'
  Set-Content -LiteralPath $srcExe -Value ([byte[]](1..200))          -Encoding Byte
  Set-Content -LiteralPath $srcDll -Value ([byte[]]((201..255)+(0..144))) -Encoding Byte
  Set-Content -LiteralPath $lic    -Value 'FAKE LICENSE' -NoNewline
  Set-Content -LiteralPath $notes  -Value 'FAKE NOTICES' -NoNewline
  $hExe = Sha256Hex $srcExe
  $hDll = Sha256Hex $srcDll
  $ver  = '9.9.9'
  $folder  = "phoenix-srgb-v$ver"
  $zipName = "phoenix-srgb-v$ver-win-x64.zip"
  $bad = ('0' * 64)

  function New-OutDir { $d = Join-Path $Sandbox ("out-" + (Get-Random)); New-Item -ItemType Directory -Force -Path $d | Out-Null; return $d }
  function Get-ZipRelPaths([string]$zip) {
    $ex = Join-Path $Sandbox ("x-" + (Get-Random))
    Expand-Archive -LiteralPath $zip -DestinationPath $ex -Force
    # Canonicalize the extraction root (8.3-safe): on a runner whose $env:TEMP is
    # an 8.3 short path, $Sandbox is short too, and Get-ChildItem returns long-form
    # .FullName -- so Substring against the short $ex would leak a path fragment.
    # Matches package-release.ps1's Get-CanonicalPath strategy.
    $ex = (Get-Item -LiteralPath $ex).FullName
    $rels = @()
    foreach ($f in (Get-ChildItem -LiteralPath $ex -Recurse -File)) { $rels += $f.FullName.Substring($ex.Length+1).Replace('\','/') }
    return @{ Dir = $ex; Rels = $rels }
  }

  # ---- T1 happy path ----
  Write-Host "`n[T1] happy path"
  $o1 = New-OutDir
  $c = Invoke-Packager @('-Version',$ver,'-ExePath',$srcExe,'-DllPath',$srcDll,'-ExeSha256',$hExe,'-DllSha256',$hDll,'-LicensePath',$lic,'-NoticesPath',$notes,'-OutDir',$o1)
  Check ($c -eq 0) "exit 0"
  $zip1  = Join-Path $o1 $zipName
  $sums1 = Join-Path $o1 'SHA256SUMS.txt'
  Check (Test-Path $zip1)  "zip created"
  Check (Test-Path $sums1) "SHA256SUMS created"
  if (Test-Path $zip1) {
    $z = Get-ZipRelPaths $zip1
    $expect = @("$folder/phoenix-srgb.exe","$folder/phoenix-srgb.dll","$folder/LICENSE","$folder/THIRD-PARTY-NOTICES.md")
    $lhs = (($z.Rels | Sort-Object) -join '|')
    $rhs = (($expect | Sort-Object) -join '|')
    Check ($lhs -eq $rhs) "zip has exactly the 4 expected entries"
    # Prefix invariant: every entry lives under the version folder (guards the
    # newer-module 'contents only, no prefix' layout that broke CI run 50240020091).
    Check (@($z.Rels | Where-Object { $_ -notlike "$folder/*" }).Count -eq 0) "every entry is version-folder-prefixed"
    # No stray parent / no extra directory levels: each entry is exactly
    # <folder>/<file> (one '/'), rejecting a leaked temp wrapper like 'stage/<folder>/...'
    # or any nested subdirectory.
    Check (@($z.Rels | Where-Object { $_ -notmatch "^$([regex]::Escape($folder))/[^/]+$" }).Count -eq 0) "no stray parent or extra directory levels"
    Check (-not ($z.Rels | Where-Object { $_ -match '(?i)SHA256SUMS' })) "zip contains no SHA256SUMS entry"
    Check ((Sha256Hex (Join-Path $z.Dir "$folder/phoenix-srgb.exe")) -eq $hExe) "extracted EXE hash matches"
    Check ((Sha256Hex (Join-Path $z.Dir "$folder/phoenix-srgb.dll")) -eq $hDll) "extracted DLL hash matches"
  }
  if (Test-Path $sums1) {
    $txt = Get-Content -LiteralPath $sums1 -Raw
    $b3 = Get-Content -LiteralPath $sums1 -Encoding Byte -TotalCount 3
    $hasBom = ($b3.Count -ge 3 -and $b3[0] -eq 0xEF -and $b3[1] -eq 0xBB -and $b3[2] -eq 0xBF)
    Check (-not $hasBom) "SHA256SUMS is BOM-free"
    $allBytes = Get-Content -LiteralPath $sums1 -Encoding Byte
    Check (-not ($allBytes -contains 0x0D)) "SHA256SUMS uses LF (no CR)"
    Check ($txt -match [regex]::Escape("  $zipName")) "SHA256SUMS lists the zip"
    Check ($txt -match [regex]::Escape("  $folder/phoenix-srgb.exe")) "SHA256SUMS lists exe at in-zip path"
    Check ($txt -match [regex]::Escape("  $folder/phoenix-srgb.dll")) "SHA256SUMS lists dll at in-zip path"
    Check (-not ($txt -match '(?im)SHA256SUMS\.txt')) "SHA256SUMS does not reference itself"
    $zipLineHash = ((Select-String -Path $sums1 -Pattern ([regex]::Escape($zipName))).Line -split ' ')[0]
    Check ($zipLineHash -eq (Sha256Hex $zip1)) "zip hash in SHA256SUMS matches actual zip"
  }

  # ---- T2 exe hash mismatch ----
  Write-Host "`n[T2] exe hash mismatch -> fail, no output"
  $o2 = New-OutDir
  $c = Invoke-Packager @('-Version',$ver,'-ExePath',$srcExe,'-DllPath',$srcDll,'-ExeSha256',$bad,'-DllSha256',$hDll,'-LicensePath',$lic,'-NoticesPath',$notes,'-OutDir',$o2)
  Check ($c -ne 0) "non-zero exit"
  Check (-not (Test-Path (Join-Path $o2 $zipName))) "no zip produced"
  Check (-not (Test-Path (Join-Path $o2 'SHA256SUMS.txt'))) "no checksum produced"

  # ---- T3 dll hash mismatch ----
  Write-Host "`n[T3] dll hash mismatch -> fail"
  $o3 = New-OutDir
  $c = Invoke-Packager @('-Version',$ver,'-ExePath',$srcExe,'-DllPath',$srcDll,'-ExeSha256',$hExe,'-DllSha256',$bad,'-OutDir',$o3,'-LicensePath',$lic,'-NoticesPath',$notes)
  Check ($c -ne 0) "non-zero exit"
  Check (-not (Test-Path (Join-Path $o3 $zipName))) "no zip produced"

  # ---- T4 missing input ----
  Write-Host "`n[T4] missing exe input -> fail"
  $o4 = New-OutDir
  $c = Invoke-Packager @('-Version',$ver,'-ExePath',(Join-Path $Sandbox 'nope.exe'),'-DllPath',$srcDll,'-ExeSha256',$hExe,'-DllSha256',$hDll,'-OutDir',$o4,'-LicensePath',$lic,'-NoticesPath',$notes)
  Check ($c -ne 0) "non-zero exit"

  # ---- T5 malformed hash + bad version ----
  Write-Host "`n[T5] malformed hash / bad version -> fail"
  $o5 = New-OutDir
  $c = Invoke-Packager @('-Version',$ver,'-ExePath',$srcExe,'-DllPath',$srcDll,'-ExeSha256','xyz','-DllSha256',$hDll,'-OutDir',$o5,'-LicensePath',$lic,'-NoticesPath',$notes)
  Check ($c -ne 0) "non-zero exit (bad hash)"
  $c = Invoke-Packager @('-Version','not.a.version','-ExePath',$srcExe,'-DllPath',$srcDll,'-ExeSha256',$hExe,'-DllSha256',$hDll,'-OutDir',$o5,'-LicensePath',$lic,'-NoticesPath',$notes)
  Check ($c -ne 0) "non-zero exit (bad version)"

  # ---- T6 output exists, no -Force ----
  Write-Host "`n[T6] output exists, no -Force -> refuse, leave existing untouched"
  $o6 = New-OutDir
  $c = Invoke-Packager @('-Version',$ver,'-ExePath',$srcExe,'-DllPath',$srcDll,'-ExeSha256',$hExe,'-DllSha256',$hDll,'-OutDir',$o6,'-LicensePath',$lic,'-NoticesPath',$notes)
  Check ($c -eq 0) "first run ok"
  $zip6 = Join-Path $o6 $zipName
  $firstHash = Sha256Hex $zip6
  $c = Invoke-Packager @('-Version',$ver,'-ExePath',$srcExe,'-DllPath',$srcDll,'-ExeSha256',$hExe,'-DllSha256',$hDll,'-OutDir',$o6,'-LicensePath',$lic,'-NoticesPath',$notes)
  Check ($c -ne 0) "second run refused (no -Force)"
  Check ((Sha256Hex $zip6) -eq $firstHash) "existing zip left untouched"

  # ---- T7 -Force replaces ----
  Write-Host "`n[T7] -Force replaces existing outputs"
  $c = Invoke-Packager @('-Version',$ver,'-ExePath',$srcExe,'-DllPath',$srcDll,'-ExeSha256',$hExe,'-DllSha256',$hDll,'-OutDir',$o6,'-LicensePath',$lic,'-NoticesPath',$notes,'-Force')
  Check ($c -eq 0) "forced run ok"
  Check (Test-Path $zip6) "zip still present after -Force"
  Check (@(Get-ChildItem -LiteralPath $o6 -Filter '*.bak-*').Count -eq 0) "no .bak residue after success"

  # ---- T8 failure-safety: existing valid outputs preserved when new run fails ----
  Write-Host "`n[T8] -Force + bad hash -> fail, previous valid outputs preserved"
  $preHash = Sha256Hex $zip6
  $c = Invoke-Packager @('-Version',$ver,'-ExePath',$srcExe,'-DllPath',$srcDll,'-ExeSha256',$bad,'-DllSha256',$hDll,'-OutDir',$o6,'-LicensePath',$lic,'-NoticesPath',$notes,'-Force')
  Check ($c -ne 0) "failed run exits non-zero"
  Check ((Test-Path $zip6) -and ((Sha256Hex $zip6) -eq $preHash)) "previous zip preserved intact"
  Check (Test-Path (Join-Path $o6 'SHA256SUMS.txt')) "previous checksum preserved"

  # ---- T9 no temp residue in OutDir ----
  Write-Host "`n[T9] no temp/bak residue in OutDir"
  Check (@(Get-ChildItem -LiteralPath $o6 -Filter '_pkgtmp-*').Count -eq 0) "no _pkgtmp-* residue"
  Check (@(Get-ChildItem -LiteralPath $o6 -Filter '*.bak-*').Count -eq 0) "no .bak-* residue"

  # ---- T10 deterministic rollback: failure injected at each promotion step ----
  # Uses the explicit -InternalTestFailAt seam (not an env var, not locked files
  # / FS accidents). Each case runs with -Force against an OutDir that already
  # holds VALID outputs, and must leave those outputs byte-for-byte intact with
  # no residue.
  Write-Host "`n[T10] injected promotion failures preserve/restore previous outputs"
  $base = @('-Version',$ver,'-ExePath',$srcExe,'-DllPath',$srcDll,'-ExeSha256',$hExe,'-DllSha256',$hDll,'-LicensePath',$lic,'-NoticesPath',$notes)

  $oInj = New-OutDir
  $c = Invoke-Packager ($base + @('-OutDir',$oInj))
  Check ($c -eq 0) "[setup] clean run produced valid outputs"
  $zipInj  = Join-Path $oInj $zipName
  $sumsInj = Join-Path $oInj 'SHA256SUMS.txt'
  $preZipHash  = Sha256Hex $zipInj
  $preSumsText = Get-Content -LiteralPath $sumsInj -Raw

  function Test-Injection([string]$point) {
    $rc = Invoke-Packager ($base + @('-OutDir',$oInj,'-Force','-InternalTestFailAt',$point))
    Check ($rc -eq 8) "[$point] exits 8 (promotion failed)"
    Check ((Test-Path $zipInj) -and ((Sha256Hex $zipInj) -eq $preZipHash)) "[$point] previous zip intact"
    Check ((Test-Path $sumsInj) -and ((Get-Content -LiteralPath $sumsInj -Raw) -eq $preSumsText)) "[$point] previous checksum intact"
    Check (@(Get-ChildItem -LiteralPath $oInj -Filter '*.bak-*').Count -eq 0) "[$point] no .bak residue"
    Check (@(Get-ChildItem -LiteralPath $oInj -Filter '_pkgtmp-*').Count -eq 0) "[$point] no temp residue"
  }
  Test-Injection 'backup_zip'    # fails before any backup move
  Test-Injection 'backup_sums'   # fails after zip backed up, before sums backup
  Test-Injection 'promote_zip'   # fails after both backups, before placing new zip
  Test-Injection 'promote_sums'  # fails after new zip placed, before new sums

  # ---- T11 injected failure with NO prior output -> no half-set left behind ----
  # promote_sums fails after the new ZIP is placed but before the checksum; since
  # there was nothing to restore, the orphaned new ZIP must be removed so no
  # unverified half-set of outputs is presented as valid.
  Write-Host "`n[T11] injected promote_sums with empty OutDir leaves no orphaned output"
  $oOrph = New-OutDir
  $c = Invoke-Packager ($base + @('-OutDir',$oOrph,'-InternalTestFailAt','promote_sums'))
  Check ($c -eq 8) "exits 8 (promotion failed)"
  Check (-not (Test-Path (Join-Path $oOrph $zipName)))        "orphaned new zip removed"
  Check (-not (Test-Path (Join-Path $oOrph 'SHA256SUMS.txt'))) "no checksum left behind"
  Check (@(Get-ChildItem -LiteralPath $oOrph -Filter '*.bak-*').Count -eq 0)   "no .bak residue"
  Check (@(Get-ChildItem -LiteralPath $oOrph -Filter '_pkgtmp-*').Count -eq 0) "no temp residue"

  # ---- T12/T13 deterministic RESTORE failure -> ROLLBACK INCOMPLETE ----------
  # 'restore_zip'/'restore_sums' force a controlled promotion failure (both
  # backups taken) and then make the named artifact's restore fail. Verifies:
  # exit 8; ROLLBACK INCOMPLETE naming the artifact; the recoverable .bak- path
  # reported; the backup still present (not deleted); the OTHER artifact restored
  # byte-for-byte; and NO false "previous outputs were restored" claim.
  function Test-RestoreFailure([string]$point, [string]$failTok, [bool]$zipIsFailed) {
    Write-Host "`n[restore] $point"
    $o = New-OutDir
    $rc0 = Invoke-Packager ($base + @('-OutDir',$o))
    Check ($rc0 -eq 0) "[$point] setup clean run"
    $zp = Join-Path $o $zipName
    $sp = Join-Path $o 'SHA256SUMS.txt'
    $preZ = Sha256Hex $zp
    $preS = Get-Content -LiteralPath $sp -Raw

    $res = Invoke-PackagerCapture ($base + @('-OutDir',$o,'-Force','-InternalTestFailAt',$point))
    # Strip ALL whitespace so console line-wrapping cannot split tokens/paths
    # (sandbox paths contain no spaces, so a path rejoins exactly).
    $nows = ($res.Out -replace '\s','')

    Check ($res.Code -eq 8) "[$point] exit code 8"
    Check ($nows -match 'ROLLBACKINCOMPLETE') "[$point] output reports ROLLBACK INCOMPLETE"
    Check ($nows -match 'RESTOREFAILED')       "[$point] output reports RESTORE FAILED"
    Check ($nows -match ($failTok + ':RESTOREFAILED')) "[$point] identifies the affected artifact ($failTok)"
    Check (-not ($nows -match 'Previousoutputswererestored')) "[$point] does NOT claim all outputs restored"

    $baks = @(Get-ChildItem -LiteralPath $o -Filter '*.bak-*')
    Check ($baks.Count -eq 1) "[$point] exactly one recoverable backup remains on disk"
    if ($baks.Count -eq 1) {
      $bakNoWs = ($baks[0].FullName -replace '\s','')
      Check ($nows.Contains($bakNoWs)) "[$point] exact recoverable .bak- path is reported"
    }
    if ($zipIsFailed) {
      Check (-not (Test-Path $zp)) "[$point] failed artifact (ZIP) final slot is empty"
      Check (($baks.Count -eq 1) -and ((Sha256Hex $baks[0].FullName) -eq $preZ)) "[$point] backup is the intact previous ZIP"
      Check ((Test-Path $sp) -and ((Get-Content -LiteralPath $sp -Raw) -eq $preS)) "[$point] other artifact (SHA256SUMS) restored byte-for-byte"
    } else {
      Check (-not (Test-Path $sp)) "[$point] failed artifact (SHA256SUMS) final slot is empty"
      Check (($baks.Count -eq 1) -and ((Get-Content -LiteralPath $baks[0].FullName -Raw) -eq $preS)) "[$point] backup is the intact previous checksum"
      Check ((Test-Path $zp) -and ((Sha256Hex $zp) -eq $preZ)) "[$point] other artifact (ZIP) restored byte-for-byte"
    }
    Check (@(Get-ChildItem -LiteralPath $o -Filter '_pkgtmp-*').Count -eq 0) "[$point] no temp residue"
  }
  Test-RestoreFailure 'restore_zip'  'ZIP'            $true
  Test-RestoreFailure 'restore_sums' 'SHA256SUMS.txt' $false

  # ---- T14 archive-layout routing decision (module-independent) --------------
  # Exercises package-release.ps1's REAL classifier via the -InternalTestClassify
  # seam, so all three routing branches are covered deterministically under CLM
  # regardless of which Microsoft.PowerShell.Archive module the host has. The
  # seam prints "CLASSIFY:<decision>" and exits 0 (keep/recompress) or 6
  # (fail-closed). NOTE: the newer windows-2022 module's actual parent-
  # recompression layout cannot be reproduced locally (module 1.0.1.0 only); this
  # test proves the DECISION logic, while CI on windows-2022 proves the real
  # 'recompress' branch end-to-end.
  # The seam exits before reading inputs, so file/hash args are placeholders --
  # but ALL path params must be supplied: $PSScriptRoot is empty during param-
  # default binding under -File, so omitting -OutDir/-LicensePath/-NoticesPath
  # would fault on the Join-Path default before the seam runs.
  Write-Host "`n[T14] archive-layout routing decision"
  $clsArgs = @('-Version',$ver,'-ExePath','x','-DllPath','x','-ExeSha256','x','-DllSha256','x','-OutDir','x','-LicensePath','x','-NoticesPath','x')
  function Test-Classify([string]$rels, [string]$expectDecision, [int]$expectCode) {
    $res = Invoke-PackagerCapture ($clsArgs + @('-InternalTestClassify','-InternalTestRels',$rels))
    Check ($res.Out -match ("CLASSIFY:" + [regex]::Escape($expectDecision))) "[$expectDecision] decision for '$rels'"
    Check ($res.Code -eq $expectCode) "[$expectDecision] exit code $expectCode"
  }
  # correctly prefixed -> keep (exit 0)
  Test-Classify "$folder/LICENSE;$folder/phoenix-srgb.exe;$folder/phoenix-srgb.dll;$folder/THIRD-PARTY-NOTICES.md" 'keep' 0
  # all flat at root -> recompress from parent (exit 0)
  Test-Classify "LICENSE;phoenix-srgb.exe;phoenix-srgb.dll;THIRD-PARTY-NOTICES.md" 'recompress' 0
  # mixed (some prefixed, some flat) -> fail closed (exit 6)
  Test-Classify "$folder/LICENSE;phoenix-srgb.exe" 'bad:mixed' 6
  # nested deeper than one level -> fail closed (exit 6)
  Test-Classify "$folder/sub/LICENSE" 'bad:nested' 6
  # stray sibling directory -> fail closed (exit 6)
  Test-Classify "$folder/LICENSE;other/x" 'bad:mixed' 6
  # empty entry set (omit -InternalTestRels, which defaults to '') -> fail closed
  $resEmpty = Invoke-PackagerCapture ($clsArgs + @('-InternalTestClassify'))
  Check ($resEmpty.Out -match 'CLASSIFY:bad:empty') "[bad:empty] decision for empty set"
  Check ($resEmpty.Code -eq 6) "[bad:empty] exit code 6"

  # ---- T15 short-path (8.3 TEMP) regression ----------------------------------
  # Reproduces the GitHub-runner condition: $env:TEMP is an 8.3 SHORT path
  # (C:\Users\RUNNER~1\...). The packager stages+extracts under $env:TEMP, then
  # computes archive entry rel-paths; if the extraction root is not canonicalized,
  # Get-ChildItem's LONG-form .FullName minus the SHORT root leaks a path fragment
  # as a bogus leading '<NN>/' segment -> the verifier fail-closes (the CI red).
  # This drives the REAL filesystem short/long mismatch end-to-end (not a mocked
  # prefix): it must FAIL on the unfixed packager and PASS once both the extract
  # root and enumerated paths are canonicalized consistently. Skips only where the
  # volume has 8.3 disabled (then CI, which has it, provides the coverage).
  Write-Host "`n[T15] short-path (8.3 TEMP) regression"
  $longTmp = Join-Path $Sandbox 'TempWithLongNameForcing8dot3'
  New-Item -ItemType Directory -Force -Path $longTmp | Out-Null
  $shortTmp = (& cmd /c "for %I in (`"$longTmp`") do @echo %~sI").Trim()
  if (($shortTmp -ne $longTmp) -and ($shortTmp -match '~')) {
    Write-Host "  (8.3 available) short TEMP = $shortTmp"
    $o15 = New-OutDir
    $origTmp = $env:TEMP; $origTmp2 = $env:TMP
    try {
      $env:TEMP = $shortTmp; $env:TMP = $shortTmp
      $c = Invoke-Packager @('-Version',$ver,'-ExePath',$srcExe,'-DllPath',$srcDll,'-ExeSha256',$hExe,'-DllSha256',$hDll,'-LicensePath',$lic,'-NoticesPath',$notes,'-OutDir',$o15)
    } finally { $env:TEMP = $origTmp; $env:TMP = $origTmp2 }
    Check ($c -eq 0) "packager succeeds with 8.3 short TEMP"
    $zip15 = Join-Path $o15 $zipName
    Check (Test-Path $zip15) "zip produced under short TEMP"
    if (Test-Path $zip15) {
      $z = Get-ZipRelPaths $zip15
      $expect = @("$folder/phoenix-srgb.exe","$folder/phoenix-srgb.dll","$folder/LICENSE","$folder/THIRD-PARTY-NOTICES.md")
      Check ((($z.Rels | Sort-Object) -join '|') -eq (($expect | Sort-Object) -join '|')) "entries exactly the 4 expected under 8.3 TEMP"
      Check (@($z.Rels | Where-Object { $_ -notmatch "^$([regex]::Escape($folder))/[^/]+$" }).Count -eq 0) "no bogus leading path-fragment segment"
      Check ((Sha256Hex (Join-Path $z.Dir "$folder/phoenix-srgb.exe")) -eq $hExe) "inner EXE hash intact under 8.3 TEMP"
    }
  } else {
    Write-Host "  SKIP: volume has no 8.3 short names here; CI runner (which does) exercises this."
  }

  # ---- T16 rollback path reporting under an 8.3-short OutDir ------------------
  # The ROLLBACK INCOMPLETE message reports the recoverable '<name>.bak-<n>'
  # path built from $OutDirFull. If that is Resolve-Path (which PRESERVES an 8.3
  # short spelling) rather than a canonical long path, the reported string will
  # not match the backup file's Get-ChildItem .FullName (long) -- the exact T13
  # failure that appeared only on the 8.3 CI runner. This drives the real
  # restore-failure seam against a genuinely 8.3-short -OutDir (not a mocked
  # path): it must FAIL on the unfixed packager and PASS once $OutDirFull is
  # canonicalized. Skips only where the volume has 8.3 disabled (CI covers it).
  Write-Host "`n[T16] rollback path reporting under 8.3 short OutDir"
  $longOut = Join-Path $Sandbox 'OutDirWithALongNameForcing8dot3ForReport'
  New-Item -ItemType Directory -Force -Path $longOut | Out-Null
  $shortOut = (& cmd /c "for %I in (`"$longOut`") do @echo %~sI").Trim()
  if (($shortOut -ne $longOut) -and ($shortOut -match '~')) {
    Write-Host "  (8.3 available) short OutDir = $shortOut"
    $rc0 = Invoke-Packager ($base + @('-OutDir',$shortOut))
    Check ($rc0 -eq 0) "[T16] setup clean run into short OutDir"
    $res = Invoke-PackagerCapture ($base + @('-OutDir',$shortOut,'-Force','-InternalTestFailAt','restore_zip'))
    $nows = ($res.Out -replace '\s','')
    Check ($res.Code -eq 8) "[T16] exit code 8 (ROLLBACK INCOMPLETE)"
    $baks = @(Get-ChildItem -LiteralPath $shortOut -Filter '*.bak-*')
    Check ($baks.Count -eq 1) "[T16] exactly one recoverable backup remains on disk"
    if ($baks.Count -eq 1) {
      $bakNoWs = ($baks[0].FullName -replace '\s','')
      Check ($nows.Contains($bakNoWs)) "[T16] reported .bak- path matches canonical .FullName under 8.3 OutDir"
    }
  } else {
    Write-Host "  SKIP: volume has no 8.3 short names here; CI runner (which does) exercises this."
  }
}
finally {
  if (Test-Path -LiteralPath $Sandbox) { Remove-Item -LiteralPath $Sandbox -Recurse -Force -ErrorAction SilentlyContinue }
}

Write-Host "`n==================================="
Write-Host "package-release tests: PASS=$script:Pass FAIL=$script:Fail"
if ($script:Fail -gt 0) { exit 1 } else { Write-Host "All package-release tests passed."; exit 0 }
