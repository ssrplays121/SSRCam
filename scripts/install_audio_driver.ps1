<#
.SYNOPSIS
    Installs the open-source Virtual Audio Driver (MIT, VirtualDrivers/Virtual-Audio-Driver)
    for SSRCam's virtual microphone on Windows. Requires UAC elevation for pnputil.
#>
param(
    [switch]$DryRun,
    [string]$DriverDir = ""
)

$ErrorActionPreference = "Stop"

$scriptRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$repoRoot = Split-Path -Parent $scriptRoot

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
        Write-Host "[DryRun] Would download VirtualDrivers/Virtual-Audio-Driver latest release and run pnputil." -ForegroundColor Cyan
        exit 0
    }

    New-Item -ItemType Directory -Path $DriverDir -Force | Out-Null
    Write-Host "Fetching latest VirtualDrivers/Virtual-Audio-Driver release..." -ForegroundColor Cyan
    $rel = Invoke-RestMethod -Uri "https://api.github.com/repos/VirtualDrivers/Virtual-Audio-Driver/releases/latest" -TimeoutSec 20
    $asset = $rel.assets | Where-Object { $_.name -match '\.zip$' } | Select-Object -First 1
    if (-not $asset) {
        throw "No .zip asset found in VirtualDrivers/Virtual-Audio-Driver latest release."
    }
    $zipPath = Join-Path $env:TEMP "ssrcam-vad-$($rel.tag_name).zip"
    Invoke-WebRequest -Uri $asset.browser_download_url -OutFile $zipPath -UseBasicParsing -TimeoutSec 60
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
