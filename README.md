# SSRCam

> **Branch Notice (`dev` — Developer & Build-from-Source Guide):** This branch documents building SSRCam from source, its architecture, and development workflows. Looking to download and run prebuilt releases? Switch to the [`main` branch](https://github.com/ssrplays121/SSRCam/tree/main) or visit [GitHub Releases](https://github.com/ssrplays121/SSRCam/releases).

**SSRCam** is a native C++20 desktop application (`SSRCam.exe` on Windows, `ssrcam` on Linux) that streams an **Android 12 or newer** phone's camera (H.264) and microphone (Opus) directly over USB via `libusb-1.0` ADB transport—requiring no app installed on the phone—into a virtual webcam (**`SSRCam Camera`**) and virtual microphone (**`SSRCam Microphone`**).

Licensed under **GNU GPLv3** (`GPL-3.0-or-later`).

---

## Architecture & Source Layout

```mermaid
flowchart LR
    Phone["Android 12+ Camera + Mic (scrcpy-server)"] -->|"USB (libusb-1.0 / ADB)"| Core["SSRCam Core (H.264 + Opus)"]
    Core -->|"FFmpeg (D3D11VA/VAAPI -> NV12)"| VCam["SSRCam Camera (DirectShow / v4l2loopback)"]
    Core -->|"libopus -> RingBufferI16"| Mic["SSRCam Microphone (WASAPI / PulseAudio)"]
```

- `src/adb/` — Direct `libusb-1.0` ADB USB transport and RSA-2048 key auth (`~/.android/adbkey`).
- `src/stream/` — `scrcpy-server` socket framing and header parsing.
- `src/video/` — FFmpeg H.264 decoding (`D3D11VA` / `VAAPI` hardware decode with automatic software fallback) and NV12 conversion.
- `src/audio/` — `libopus` decoding, lock-free `RingBufferI16`, and platform audio sinks (WASAPI on Windows, PulseAudio/PipeWire on Linux).
- `src/vcam/` — Windows DirectShow Capture Source Filter (`ssrcam_vcam.dll` → **`SSRCam Camera`**, NV12/YUY2/RGB24 negotiation, `HKLM`/`HKCU` registration) and Linux `v4l2loopback` output.
- `src/app/` & `src/ui/` — Application controller state machine and Dear ImGui + GLFW + OpenGL 3.3 Core interface.
- `tests/` — Offline `doctest` + `CTest` unit test suite (`ssrcam_tests`).

---

## Building from Source

### Prerequisites

- **Windows (MSYS2 MinGW64)**:
  `mingw-w64-x86_64-gcc`, `mingw-w64-x86_64-cmake`, `mingw-w64-x86_64-ninja`, `mingw-w64-x86_64-pkgconf`, `mingw-w64-x86_64-libusb`, `mingw-w64-x86_64-ffmpeg`, `mingw-w64-x86_64-opus`, `mingw-w64-x86_64-glfw`, `mingw-w64-x86_64-openssl`
- **Linux (Ubuntu/Debian)**:
  `cmake`, `ninja-build`, `pkg-config`, `libusb-1.0-0-dev`, `libavcodec-dev`, `libavutil-dev`, `libavformat-dev`, `libswscale-dev`, `libopus-dev`, `libglfw3-dev`, `libssl-dev`, `libpulse-dev`, `libgl-dev`
- **Device Server JAR**:
  Download the pinned `scrcpy-server` JAR defined in [config/upstreams.json](config/upstreams.json) and place it at `resources/scrcpy-server.jar` (or pass `-DSSRCAM_SERVER_JAR=<path>` at configure time; `cmake/bin2c.cmake` embeds it into the binary at build time).

### Configure, Build & Test

Using [CMakePresets.json](CMakePresets.json) (`mingw-debug`, `mingw-release`, `linux-debug`, or `linux-release`):

```bash
cmake --preset mingw-release   # or linux-release
cmake --build --preset mingw-release
ctest --preset mingw-release
```

For strict CI-matching builds:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSSRCAM_WARNINGS_AS_ERRORS=ON -DSSRCAM_BUILD_TESTS=ON
cmake --build build -j
ctest --test-dir build --output-on-failure -V
```

### Lint & Static Analysis

```powershell
pwsh -File scripts/lint.ps1    # Windows (clang-format + cppcheck)
```

```bash
bash scripts/lint.sh           # Linux (clang-format + cppcheck)
npx --yes markdownlint-cli2 "**/*.md"
```

---

## Local Runtime Notes

- **Windows Virtual Camera (`SSRCam Camera`)**: Keep `ssrcam_vcam.dll` alongside `SSRCam.exe`. The filter auto-registers under `HKCU` if `HKLM` is not writable (no admin required).
- **Windows Virtual Microphone (`SSRCam Microphone`)**: Click **Install Audio Driver (UAC)** in the app or run:

  ```powershell
  pwsh -ExecutionPolicy Bypass -File scripts\install_audio_driver.ps1
  ```

  This installs the MIT-licensed `VirtualDrivers/Virtual-Audio-Driver` via `pnputil` (prompts for UAC elevation).
- **Linux Virtual Camera & Mic**: Ensure `v4l2loopback` (`v4l2loopback-dkms`), PulseAudio/PipeWire (`pactl`), and a `udev` rule granting your user raw USB access to your Android device's vendor ID are configured.
- **Android USB Debugging**: Requires **Android 12 or newer** for `scrcpy-server` camera capture. On first connect, accept the *"Allow USB debugging?"* prompt on the phone; close any competing `adb.exe` or `scrcpy` instances holding the USB interface.

---

## Open-Source Components

SSRCam builds on the following open-source projects (see [NOTICE](NOTICE) and [config/upstreams.json](config/upstreams.json)):

| Project | License | Role in SSRCam |
| :--- | :--- | :--- |
| [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy) (`scrcpy-server-v4.1`) | Apache-2.0 | Android device-side camera/mic capture server |
| [VirtualDrivers/Virtual-Audio-Driver](https://github.com/VirtualDrivers/Virtual-Audio-Driver) | MIT | Windows virtual microphone kernel driver |
| [ocornut/imgui](https://github.com/ocornut/imgui) | MIT | Immediate-mode graphical user interface |
| [Dav1dde/glad](https://github.com/Dav1dde/glad) | MIT | OpenGL 3.3 Core loader |
| [doctest/doctest](https://github.com/doctest/doctest) | MIT | C++ unit testing framework |
| [libusb/libusb](https://github.com/libusb/libusb) | LGPL-2.1 | Direct USB ADB transport |
| [FFmpeg](https://ffmpeg.org/) | LGPL-2.1+ / GPL | H.264 decoding and pixel format conversion |
| [Opus](https://opus-codec.org/) | BSD-3-Clause | Low-latency audio decoding |
| [GLFW](https://www.glfw.org/) | Zlib | Window & OpenGL context |
| [OpenSSL](https://www.openssl.org/) | Apache-2.0 | RSA-2048 ADB key generation and signing |
| [v4l2loopback](https://github.com/umlaeute/v4l2loopback) | GPL-2.0 | Linux kernel virtual camera device |

---

## Contributing & Releases

See [CONTRIBUTING.md](CONTRIBUTING.md) for the branching workflow (`dev` → `main`), Conventional Commits rules, and PR checks. Release history is tracked in [CHANGELOG.md](CHANGELOG.md), and vulnerability reporting is covered in [SECURITY.md](SECURITY.md).
