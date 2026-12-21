<#
.SYNOPSIS
    Installs the pinned, SHA-256 verified open-source Virtual Audio Driver
    (MIT, VirtualDrivers/Virtual-Audio-Driver) for SSRCam's virtual microphone
    on Windows. Requires UAC elevation for pnputil.
#>
param(
    [switch]$DryRun,
    [string]$DriverDir = ""
)

$ErrorActionPreference = "Stop"

$scriptRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$repoRoot = Split-Path -Parent $scriptRoot

# Pinned fallback matching config/upstreams.json for standalone release zips.
$defaultUrl = "https://github.com/VirtualDrivers/Virtual-Audio-Driver/releases/download/25.7.14/Virtual.Audio.Driver.Signed.-.25.7.14.zip"
$defaultSha256 = "DD10560994DE65A7E587FB8B93C0D7E9838292D9C3566A0976C2786D727292BD"
$defaultVersion = "25.7.14"

$driverUrl = $defaultUrl
$driverSha256 = $defaultSha256
$driverVersion = $defaultVersion

$manifestPath = Join-Path $repoRoot "config\upstreams.json"
if (Test-Path $manifestPath) {
    $config = Get-Content -Path $manifestPath -Raw | ConvertFrom-Json
    $entry = $config.components | Where-Object { $_.name -eq "Virtual-Audio-Driver" } | Select-Object -First 1
    if ($entry -and -not [string]::IsNullOrWhiteSpace($entry.url) -and -not [string]::IsNullOrWhiteSpace($entry.sha256)) {
        $driverUrl = [string]$entry.url
        $driverSha256 = ([string]$entry.sha256).ToUpperInvariant()
        $driverVersion = [string]$entry.pinned_version
    }
}

if ([string]::IsNullOrWhiteSpace($DriverDir)) {
    $candidates = @(
        (Join-Path $repoRoot "drivers\virtual-audio"),
        (Join-Path (Get-Location) "drivers\virtual-audio")
    )
    foreach ($c in $candidates) {
        if (Test-Path $c) {
            $DriverDir = $c
            break
        }
    }
    if ([string]::IsNullOrWhiteSpace($DriverDir)) {
        $DriverDir = Join-Path $repoRoot "drivers\virtual-audio"
    }
}

$inf = Get-ChildItem -Path $DriverDir -Filter "*.inf" -Recurse -ErrorAction SilentlyContinue | Select-Object -First 1

if (-not $inf) {
    Write-Host "No local driver package found in '$DriverDir'." -ForegroundColor Yellow
    if ($DryRun) {
        Write-Host "[DryRun] Would download Virtual-Audio-Driver $driverVersion from $driverUrl" -ForegroundColor Cyan
        Write-Host "[DryRun] Would verify SHA-256: $driverSha256" -ForegroundColor Cyan
        Write-Host "[DryRun] Would extract and run pnputil /add-driver <inf> /install." -ForegroundColor Cyan
        exit 0
    }

    New-Item -ItemType Directory -Path $DriverDir -Force | Out-Null
    Write-Host "Downloading VirtualDrivers/Virtual-Audio-Driver $driverVersion..." -ForegroundColor Cyan
    $zipPath = Join-Path $env:TEMP "ssrcam-vad-$driverVersion.zip"
    Invoke-WebRequest -Uri $driverUrl -OutFile $zipPath -UseBasicParsing -TimeoutSec 60

    $actual = (Get-FileHash -Path $zipPath -Algorithm SHA256).Hash.ToUpperInvariant()
    if ($actual -ne $driverSha256) {
        Remove-Item -Path $zipPath -Force -ErrorAction SilentlyContinue
        throw "Virtual-Audio-Driver SHA-256 mismatch: expected $driverSha256, got $actual"
    }
    Write-Host "Verified SHA-256 ($actual)." -ForegroundColor Green

    Expand-Archive -Path $zipPath -DestinationPath $DriverDir -Force
    Remove-Item -Path $zipPath -Force -ErrorAction SilentlyContinue

    $inf = Get-ChildItem -Path $DriverDir -Filter "*.inf" -Recurse | Select-Object -First 1
    if (-not $inf) {
        throw "Extracted archive in '$DriverDir' does not contain an .inf driver file."
    }
}

Write-Host "Found driver INF: $($inf.FullName)" -ForegroundColor Green
if ($DryRun) {
    Write-Host "[DryRun] Would execute: pnputil /add-driver `"$($inf.FullName)`" /install" -ForegroundColor Cyan
    exit 0
}

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)

if (-not $isAdmin) {
    Write-Host "Requesting UAC elevation to install virtual audio driver..." -ForegroundColor Yellow
    $proc = Start-Process -FilePath "pnputil.exe" -ArgumentList "/add-driver `"$($inf.FullName)`" /install" -Verb RunAs -Wait -PassThru
    exit $proc.ExitCode
}

& pnputil.exe /add-driver "$($inf.FullName)" /install
exit $LASTEXITCODE
