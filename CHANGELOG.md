# Changelog

All notable changes to **SSRCam** will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [1.0.0](https://github.com/ssrplays121/SSRCam/compare/v0.1.0...v1.0.0) (2026-12-03)


### ⚠ BREAKING CHANGES

* rebrand application and virtual devices to SSRCam

### Features

* **audio:** integrate open-source virtual audio driver setup on Windows ([eefc807](https://github.com/ssrplays121/SSRCam/commit/eefc807427188ac3bfd83434020a76cf35cef7f8))
* rebrand application and virtual devices to SSRCam ([eb6febf](https://github.com/ssrplays121/SSRCam/commit/eb6febfe6d1aa57df4ad4965a03d89f2769fd37b))
* **vcam:** add standalone DirectShow virtual camera filter (SSRCam Camera) ([b223708](https://github.com/ssrplays121/SSRCam/commit/b223708d2809c26001846eb178a990afd3941daf))


### Documentation

* add README, changelog, templates, and release automation ([acd07fa](https://github.com/ssrplays121/SSRCam/commit/acd07fa180ba187d189bfc13918e8ae5739ff848))
* rewrite README for developers ([2d903b1](https://github.com/ssrplays121/SSRCam/commit/2d903b111dcee1b8c59f97b5f74d6fdfbddc89f6))


### Build System

* modularize CMake, add lint configs, and add CTest unit suite ([3148623](https://github.com/ssrplays121/SSRCam/commit/3148623237858b5f699545a7b1fc8c887146f602))


### CI/CD

* add upstream watchdog, URL checks, and Windows/Linux CI ([cd6aa13](https://github.com/ssrplays121/SSRCam/commit/cd6aa13da15a0ad2ab94ae3b564b7c4854f6c20d))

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
