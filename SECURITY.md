# Security Policy

## Reporting a Vulnerability

If you discover a security vulnerability in **SSRCam**, please report it privately via GitHub Security Advisories (or contact the maintainers directly) rather than opening a public issue.

## Security Design Notes

- **ADB Authentication**: SSRCam generates/uses standard 2048-bit RSA keys at `~/.android/adbkey` and never bypasses Android's *"Allow USB debugging?"* consent dialog.
- **Upstream Binaries**: `scrcpy-server.jar` and `VirtualDrivers/Virtual-Audio-Driver` downloads are pinned by version and verified against SHA-256 checksums in [config/upstreams.json](config/upstreams.json) by `scripts/fetch_scrcpy_server.ps1` and `scripts/install_audio_driver.ps1`.
- **Windows COM Registration**: `ssrcam_vcam.dll` is loaded from the executable directory and registers under `HKCU\Software\Classes` when `HKLM` is not writable (no Administrator privileges required).
