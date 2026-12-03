# Changelog

All notable changes to **SSRCam** will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [0.1.0] - 2026-12-03

### Features

- Unified **SSRCam** desktop application (`SSRCam.exe` on Windows, `ssrcam` on Linux) with direct `libusb-1.0` ADB transport (no external `adb` binary required)
- Standalone Windows DirectShow Virtual Camera COM filter (`ssrcam_vcam.dll` → **SSRCam Camera**) with non-admin `HKCU` registration and NV12/YUY2/RGB24 negotiation
- Self-sufficient Windows virtual microphone onboarding (`VirtualDrivers/Virtual-Audio-Driver` via UAC `pnputil` helper) and native Linux PulseAudio/PipeWire `SSRCam Microphone`
- Hardware-accelerated H.264 decoding (D3D11VA / VAAPI with automatic software fallback) and low-latency Opus audio decoding

### Build & CI

- Modular CMake (`ssrcam_core`, `ssrcam_warnings`, `ssrcam_vcam`, `ssrcam`, `ssrcam_tests`) with `CMakePresets.json`
- Offline `doctest` + `CTest` unit test suite
- Cross-platform CI (`ubuntu-24.04` & `windows-latest`), formatting/static analysis, upstream version watchdog (Thursday), and URL reachability check (Tuesday)
