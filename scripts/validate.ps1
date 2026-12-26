<#
.SYNOPSIS
    Validation build of HaikenAnime: Qt MinGW Debug build with tests, followed by the full CTest run.
    Optionally also checks that Qt is found through PATH and produces the release package.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts/validate.ps1
.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts/validate.ps1 -Clean -MinGW -Release
.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts/validate.ps1 -Tests 'Sqlite'
#>
[CmdletBinding()]
param(
    [string]$QtDir = 'C:/Qt/6.8.3/mingw_64',
    [string]$Ninja = 'C:/Qt/Tools/Ninja/ninja.exe',
    [string]$BuildDir = 'cmake-build-validation',
    # Deletes the build directory first.
    [switch]$Clean,
    # Runs only the CTest suites whose names match this regular expression.
    [string]$Tests = '',
    # Configures a MinGW build without CMAKE_PREFIX_PATH to check that Qt is found through PATH.
    [switch]$MinGW,
    [string]$MinGWDir = 'C:/Qt/Tools/mingw1310_64',
    # Runs scripts/build-release.ps1 after the tests pass.
    [switch]$Release
)

$ErrorActionPreference = 'Stop'
Set-Location (Split-Path -Parent $PSScriptRoot)
$started = Get-Date
$summary = [System.Collections.Generic.List[string]]::new()

function Invoke-Checked([string]$File, [string[]]$Arguments) {
    & $File @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$File failed with exit code $LASTEXITCODE" }
}

# Before the Qt kit enters PATH below: this check depends on the caller's PATH.
if ($MinGW) {
    $mingwBuildDir = 'cmake-build-mingw-check'
    if (Test-Path $mingwBuildDir) { Remove-Item -Recurse -Force $mingwBuildDir }
    Invoke-Checked cmake @('-S', '.', '-B', $mingwBuildDir, '-G', 'Ninja', "-DCMAKE_MAKE_PROGRAM=$Ninja",
        "-DCMAKE_C_COMPILER=$MinGWDir/bin/gcc.exe", "-DCMAKE_CXX_COMPILER=$MinGWDir/bin/g++.exe",
        '-DCMAKE_BUILD_TYPE=Debug', '-DBUILD_TESTING=ON')
    $qtDirLine = Select-String -Path (Join-Path $mingwBuildDir 'CMakeCache.txt') -Pattern '^Qt6_DIR:' | Select-Object -First 1
    if (-not $qtDirLine -or $qtDirLine.Line -notmatch 'mingw') {
        throw "MinGW configure did not pick a MinGW Qt kit: $($qtDirLine.Line)"
    }
    $summary.Add("MinGW configure: OK ($($qtDirLine.Line))")
}

$compiler = "$MinGWDir/bin/g++.exe"
foreach ($path in @($compiler, "$QtDir/bin")) {
    if (-not (Test-Path $path)) { throw "Qt MinGW kit not found: $path" }
}
$env:PATH = "$QtDir/bin;$MinGWDir/bin;$env:PATH"

# CMake cannot change the compiler of a configured directory, so one from another toolchain starts over.
$cache = Join-Path $BuildDir 'CMakeCache.txt'
$otherCompiler = (Test-Path $cache) -and
    -not (Select-String -Path $cache -Pattern '^CMAKE_CXX_COMPILER:' | Where-Object { $_.Line.EndsWith("=$compiler") })
if (($Clean -or $otherCompiler) -and (Test-Path $BuildDir)) { Remove-Item -Recurse -Force $BuildDir }
Invoke-Checked cmake @('-S', '.', '-B', $BuildDir, '-G', 'Ninja', "-DCMAKE_MAKE_PROGRAM=$Ninja",
    "-DCMAKE_CXX_COMPILER=$compiler", '-DCMAKE_BUILD_TYPE=Debug', "-DCMAKE_PREFIX_PATH=$QtDir", '-DBUILD_TESTING=ON')
Invoke-Checked cmake @('--build', $BuildDir, '--parallel')
$summary.Add('MinGW Debug build: OK')

$ctestArguments = @('--test-dir', $BuildDir, '--output-on-failure', '-j', '8')
if ($Tests) { $ctestArguments += @('-R', $Tests) }
& ctest @ctestArguments
$testsFailed = $LASTEXITCODE -ne 0
$summary.Add($(if ($testsFailed) { 'CTest: FAILED' } else { 'CTest: OK' }))

if ($Release -and -not $testsFailed) {
    Invoke-Checked powershell @('-ExecutionPolicy', 'Bypass', '-File', 'scripts/build-release.ps1', '-Ninja', $Ninja)
    $summary.Add('Release package: OK (dist/)')
}

Write-Host "Executado em: $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')"
Write-Host ''
Write-Host '=== Validation summary ==='
cd scripts
$summary | ForEach-Object { Write-Host $_ }
Write-Host ("Elapsed: {0:mm\:ss}" -f ((Get-Date) - $started))
if ($testsFailed) { exit 1 }
