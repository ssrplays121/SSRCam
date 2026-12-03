# SSRCam

**SSRCam** turns your Android phone's camera and microphone into an ultra-low-latency **virtual webcam (`SSRCam Camera`)** and **virtual microphone (`SSRCam Microphone`)** over USB — with **no external `adb` binary**, **no OBS Studio**, and **no proprietary VB-Cable** required.

Licensed under **GNU GPLv3** (`GPL-3.0-or-later`).

---

## Features

- **Unified SSRCam Interface**: Single native desktop app (`SSRCam.exe` on Windows, `ssrcam` on Linux).
- **Direct USB ADB Transport**: Speaks the ADB USB protocol directly via `libusb-1.0` with RSA-2048 authentication (`~/.android/adbkey`).
- **Standalone Virtual Camera**:
  - **Windows**: First-party DirectShow Capture Source Filter (`ssrcam_vcam.dll` → **`SSRCam Camera`**) with NV12/YUY2/RGB24 negotiation and non-admin per-user `HKCU` registration.
  - **Linux**: Native `v4l2loopback` device (`card_label='SSRCam'`).
- **Virtual Microphone**:
  - **Windows**: Guided UAC setup for the open-source MIT-licensed `VirtualDrivers/Virtual-Audio-Driver` (with fallback support for existing virtual audio cables).
  - **Linux**: Native PulseAudio / PipeWire virtual sink & remapped source (`SSRCam Microphone`).
- **Hardware-Accelerated Decoding**: D3D11VA (Windows) and VAAPI (Linux) with automatic software fallback.

---

## Architecture

```mermaid
flowchart LR
    Phone["Android Camera + Mic"] -->|"USB (libusb-1.0 / ADB)"| Core["SSRCam Core (H.264 + Opus)"]
    Core -->|"FFmpeg (D3D11VA/VAAPI -> NV12)"| VCam["SSRCam Camera (DirectShow / v4l2loopback)"]
    Core -->|"libopus -> RingBufferI16"| Mic["SSRCam Microphone (WASAPI / PulseAudio)"]
```

---

## Open-Source Projects Used

SSRCam is built on top of the following open-source projects (see [NOTICE](NOTICE) and [config/upstreams.json](config/upstreams.json)):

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

## Runtime Setup

### Windows
1. **Virtual Camera (`SSRCam Camera`)**: Automatically registered by `SSRCam.exe` from `ssrcam_vcam.dll` (no admin required).
2. **Virtual Microphone (`SSRCam Microphone`)**: Windows requires a kernel-mode audio driver for system-wide recording endpoints. Click **Install Audio Driver (UAC)** inside `SSRCam.exe` or run:
   ```powershell
   pwsh -ExecutionPolicy Bypass -File scripts\install_audio_driver.ps1
   ```
   > **Note:** Installing a Windows kernel driver via `pnputil` prompts for **UAC Administrator approval**.
3. **Android USB Debugging**: On first connect, tap **Allow** on Android's *"Allow USB debugging?"* prompt.

### Linux
- Install `v4l2loopback-dkms`, PulseAudio/PipeWire (`pactl`), and a `udev` rule granting your user raw USB access to your Android device's vendor ID.

---

## Building from Source

### Prerequisites
- **Windows (MSYS2 MinGW64)**: `gcc`, `cmake`, `ninja`, `pkgconf`, `libusb`, `ffmpeg`, `opus`, `glfw`, `openssl`
- **Linux (Ubuntu/Debian)**: `cmake`, `ninja-build`, `pkg-config`, `libusb-1.0-0-dev`, `libavcodec-dev`, `libavutil-dev`, `libavformat-dev`, `libswscale-dev`, `libopus-dev`, `libglfw3-dev`, `libssl-dev`, `libpulse-dev`, `libgl-dev`
- Place `scrcpy-server-v4.1` at `resources/scrcpy-server.jar` (or pass `-DSSRCAM_SERVER_JAR=<path>`).

### Configure, Build & Test
```bash
cmake --preset mingw-release   # or linux-release
cmake --build --preset mingw-release
ctest --preset mingw-release
```

### Lint
```powershell
pwsh -File scripts/lint.ps1    # Windows
bash scripts/lint.sh           # Linux
```

---

## Branching & Releases

- **`dev`**: Active integration, lint, and CTest verification branch.
- **`main`**: Protected release branch. Releases, `CHANGELOG.md`, and cross-platform binaries (`SSRCam-vX.Y.Z-windows-x64.zip`, `SSRCam-vX.Y.Z-linux-x64.tar.gz`, `SHA256SUMS.txt`) are automated via **Release Please**.
