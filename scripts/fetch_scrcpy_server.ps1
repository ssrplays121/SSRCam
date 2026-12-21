<#
.SYNOPSIS
    Downloads the pinned scrcpy-server.jar declared in config/upstreams.json
    and verifies its SHA-256 checksum.
#>
param(
    [string]$OutFile = "resources/scrcpy-server.jar",
    [string]$ConfigPath = "config/upstreams.json"
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path $ConfigPath)) {
    throw "Missing upstream manifest: $ConfigPath"
}

$config = Get-Content -Path $ConfigPath -Raw | ConvertFrom-Json
$srv = $config.components | Where-Object { $_.name -eq "scrcpy-server" } | Select-Object -First 1
if (-not $srv -or [string]::IsNullOrWhiteSpace($srv.url) -or [string]::IsNullOrWhiteSpace($srv.sha256)) {
    throw "scrcpy-server entry in $ConfigPath is missing url or sha256."
}

$outDir = Split-Path -Parent $OutFile
if (-not [string]::IsNullOrWhiteSpace($outDir)) {
    New-Item -ItemType Directory -Path $outDir -Force | Out-Null
}

Write-Host "Downloading scrcpy-server ($($srv.pinned_version))..." -ForegroundColor Cyan
Invoke-WebRequest -Uri $srv.url -OutFile $OutFile -UseBasicParsing -TimeoutSec 60

$actual = (Get-FileHash -Path $OutFile -Algorithm SHA256).Hash.ToUpperInvariant()
$expected = $srv.sha256.ToUpperInvariant()
if ($actual -ne $expected) {
    Remove-Item -Path $OutFile -Force -ErrorAction SilentlyContinue
    throw "scrcpy-server.jar SHA-256 mismatch: expected $expected, got $actual"
}

Write-Host "Verified scrcpy-server.jar ($actual)." -ForegroundColor Green
