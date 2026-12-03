# Security Policy

## Reporting a Vulnerability

If you discover a security vulnerability in **SSRCam**, please report it privately via GitHub Security Advisories (or contact the maintainers directly) rather than opening a public issue.

## Security Design Notes
- **ADB Authentication**: SSRCam generates/uses standard 2048-bit RSA keys at `~/.android/adbkey` and never bypasses Android's *"Allow USB debugging?"* consent dialog.
- **Upstream Binaries**: `scrcpy-server.jar` and external driver downloads are pinned and verified against SHA-256 checksums in `config/upstreams.json`.
- **Windows COM Registration**: `ssrcam_vcam.dll` registers under `HKCU\Software\Classes` by default without requiring Administrator privileges.
