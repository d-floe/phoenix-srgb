param(
    [switch]$Test
)

# phoenix-srgb standalone build. Produces dist\phoenix-srgb.dll and
# dist\phoenix-srgb.exe. No MinHook, no third_party, no Phoenix dependency.
# -Test additionally builds and RUNS the offline unit tests (no Discord launch,
# no injection). The launcher is built but never executed here.

$ErrorActionPreference = 'Stop'
$Root = $PSScriptRoot
$Dist = Join-Path $Root 'dist'
$Obj  = Join-Path $Root 'build'
New-Item -ItemType Directory -Force -Path $Dist, $Obj | Out-Null

function Find-VcVars {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($vsPath) {
            $bat = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
            if (Test-Path $bat) { return $bat }
        }
    }
    $fallback = Get-ChildItem "${env:ProgramFiles(x86)}\Microsoft Visual Studio\*\*\VC\Auxiliary\Build\vcvars64.bat",
                              "${env:ProgramFiles}\Microsoft Visual Studio\*\*\VC\Auxiliary\Build\vcvars64.bat" -ErrorAction SilentlyContinue |
        Select-Object -First 1 -ExpandProperty FullName
    if ($fallback) { return $fallback }
    throw "vcvars64.bat not found. Install Visual Studio Build Tools (C++ x64)."
}

$vcvars = Find-VcVars
Write-Host "Using MSVC environment: $vcvars"

$steps = @(
    "call `"$vcvars`" >nul"
    # Build-time vtable slot assertion (compiled as C for ID3D11DeviceVtbl).
    # /wd5105 suppresses a known Windows SDK header defect (winbase.h C5105,
    # 'macro expansion producing defined') that only surfaces in C mode and is not
    # in our code; /W4 /WX is otherwise fully in force here and on every C++ target.
    "cl /nologo /c /std:c11 /O2 /MT /W4 /WX /wd5105 /Fo`"$Obj\vtable_check.obj`" `"$Root\src\vtable_check.c`""
    # Injection DLL (no external libs needed; the detour calls the original via a pointer).
    "cl /nologo /std:c++17 /utf-8 /O2 /MT /W4 /WX /LD /EHsc /Fo`"$Obj\dllmain.obj`" `"$Root\src\dllmain.cpp`" `"$Obj\vtable_check.obj`" /Fe:`"$Dist\phoenix-srgb.dll`""
    # Standalone launcher (console).
    "cl /nologo /std:c++17 /utf-8 /O2 /MT /W4 /WX /EHsc /Fo`"$Obj\launcher.obj`" `"$Root\src\launcher.cpp`" /Fe:`"$Dist\phoenix-srgb.exe`" /link /SUBSYSTEM:CONSOLE"
)
$cmd = $steps -join ' && '
cmd /c $cmd
if ($LASTEXITCODE -ne 0) { throw "Build failed with exit code $LASTEXITCODE" }

Remove-Item "$Dist\phoenix-srgb.lib", "$Dist\phoenix-srgb.exp" -ErrorAction SilentlyContinue

Write-Host "`nBuilt artifacts in $Dist`:"
Get-ChildItem $Dist | Select-Object Name, Length | Format-Table -AutoSize

if ($Test) {
    Write-Host "Building and running offline unit tests..."
    $testCmd = "call `"$vcvars`" >nul && cl /nologo /std:c++17 /utf-8 /O2 /MT /W4 /WX /EHsc /Fo`"$Obj\test_bypass.obj`" `"$Root\tests\test_bypass.cpp`" /Fe:`"$Obj\test_bypass.exe`""
    cmd /c $testCmd
    if ($LASTEXITCODE -ne 0) { throw "Test build failed" }
    & "$Obj\test_bypass.exe"
    if ($LASTEXITCODE -ne 0) { throw "Tests failed" }
    Write-Host "All tests passed!"
}
