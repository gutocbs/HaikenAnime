<#
.SYNOPSIS
    Tests and builds crunchyroll-bridge.exe, and copies it with its license notices to a folder.

.DESCRIPTION
    Requires Rust (https://rustup.rs) and cargo-about (cargo install cargo-about --locked --features cli).
    The application looks for the bridge next to HaikenAnime.exe.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts/build-crunchyroll-bridge.ps1 -OutputDir cmake-build-debug
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [string]$OutputDir
)

$ErrorActionPreference = 'Stop'

function Invoke-Checked([string]$File, [string[]]$Arguments) {
    & $File @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$File failed with exit code $LASTEXITCODE" }
}

# The package must carry the notices of the libraries inside the executable.
if (-not (Get-Command cargo-about -ErrorAction SilentlyContinue)) {
    throw 'cargo-about was not found. Install it with: cargo install cargo-about --locked --features cli'
}

$output = (New-Item -ItemType Directory -Force -Path $OutputDir).FullName
# Cargo reads tools/crunchyroll-bridge/.cargo/config.toml only when it runs inside that folder.
Push-Location (Join-Path (Split-Path -Parent $PSScriptRoot) 'tools/crunchyroll-bridge')
try {
    Invoke-Checked cargo @('test', '--locked', '--target-dir', 'target')
    Invoke-Checked cargo @('build', '--release', '--locked', '--target-dir', 'target')
    Copy-Item 'target/release/crunchyroll-bridge.exe' $output
    Invoke-Checked cargo @('about', 'generate', '--locked', '--fail', 'about.hbs', '--output-file',
        (Join-Path $output 'crunchyroll-bridge-licenses.html'))
} finally {
    Pop-Location
}

Write-Host "Crunchyroll bridge ready: $output"
