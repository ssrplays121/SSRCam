# SSRCam

**SSRCam** turns your **Android 12+** phone's camera and microphone into a low-latency virtual webcam (**`SSRCam Camera`**) and virtual microphone (**`SSRCam Microphone`**) over USB—with no companion app installed on the phone.

**SSRCam** turns your Android phone's camera and microphone into a low-latency virtual webcam (**`SSRCam Camera`**) and virtual microphone (**`SSRCam Microphone`**) over USB.

---

## How It Works

You do **not** need to install any app on your phone. When you start a stream, SSRCam connects directly to your phone over USB, temporarily pushes and runs `scrcpy-server` on the device to capture camera video (H.264) and microphone audio (Opus), decodes both streams on your PC (using GPU hardware decoding when available), and outputs them as **`SSRCam Camera`** and **`SSRCam Microphone`** for your desktop apps.

---

## How It Works

When you start a stream, SSRCam connects directly to your phone over USB via `libusb-1.0` ADB transport, temporarily pushes and runs `scrcpy-server` on the device to capture camera video (H.264) and microphone audio (Opus), decodes both streams on your PC (using GPU hardware decoding when available), and exposes them as **`SSRCam Camera`** and **`SSRCam Microphone`** for desktop apps.

```mermaid
flowchart LR
    Phone["Android 12+ Camera + Mic (scrcpy-server)"] -->|"USB (libusb-1.0 / ADB)"| Core["SSRCam Core (H.264 + Opus)"]
    Core -->|"FFmpeg (D3D11VA/VAAPI -> NV12)"| VCam["SSRCam Camera (DirectShow / v4l2loopback)"]
    Core -->|"libopus -> RingBufferI16"| Mic["SSRCam Microphone (WASAPI / PulseAudio)"]
```

---

## Features

- **Zero Phone App Required**: Works directly over USB Debugging without installing an Android app.
- **Camera Controls**: Switch between **Back / Main Sensor** and **Front / Selfie**, choose `1280x720`, `1920x1080`, or `3840x2160`, and select `Auto (Camera Default)`, `24 FPS`, `30 FPS`, or `60 FPS`.
- **Phone Microphone Support**: Streams stereo audio (`48000 Hz`) to **`SSRCam Microphone`** (optional—automatically falls back to video-only if audio is disabled or no virtual audio driver is present).
- **Hardware-Accelerated Decoding**: Uses GPU decoding (`D3D11VA` on Windows, `VAAPI` on Linux) when available with automatic software fallback.
- **Broad App Compatibility**: Works with Zoom, Discord, OBS Studio, Microsoft Teams, Google Meet, and web browsers.

---

## Requirements

- **Android Phone**:
  - **Android 12 or newer** (required for camera streaming).
  - **USB Debugging** enabled.
  - A USB cable capable of data transfer.
- **PC**:
  - **Windows 10 / 11 (64-bit)**, or
  - **Linux (64-bit)** with OpenGL 3.0+, `v4l2loopback`, and PulseAudio or PipeWire (`pactl`).

---

## Download & Installation

### Windows

1. Download `SSRCam-vX.Y.Z-windows-x64.zip` from [GitHub Releases](https://github.com/ssrplays121/SSRCam/releases).
2. Extract the entire archive into a folder (keep `SSRCam.exe`, `ssrcam_vcam.dll`, the bundled `.dll` files, `scripts/`, and `config/` together).
3. Double-click `SSRCam.exe` to launch. **`SSRCam Camera`** registers automatically for your user account (`HKCU`) without requiring Administrator rights.
4. *(Optional, for Virtual Microphone)* Click **Install Audio Driver (UAC)** inside SSRCam (or run `powershell -ExecutionPolicy Bypass -File scripts\install_audio_driver.ps1`) and approve the UAC prompt to install the pinned, SHA-256 verified MIT-licensed `VirtualDrivers/Virtual-Audio-Driver`. Existing virtual audio cables (such as VB-Audio Virtual Cable or VoiceMeeter) are also detected automatically.

### Linux

1. Download `SSRCam-vX.Y.Z-linux-x64.tar.gz` from [GitHub Releases](https://github.com/ssrplays121/SSRCam/releases) and extract it.
2. Install `v4l2loopback` (for example, `v4l2loopback-dkms` on Debian/Ubuntu) and ensure PulseAudio or PipeWire (`pactl`) is running.
3. Load the virtual camera device:

   ```bash
   sudo modprobe v4l2loopback devices=1 video_nr=2 card_label='SSRCam' exclusive_caps=1
   ```

4. Ensure your user has `udev` USB access permissions for your Android device's vendor ID.
5. Make the binary executable and launch it:

   ```bash
   chmod +x ssrcam
   ./ssrcam
   ```

---

## Quick Start

1. **Enable USB Debugging**: Open **Settings → About phone** and tap **Build number** 7 times, then enable **USB debugging** under **Developer options**.
2. **Connect & authorize**: Plug in your phone via a USB data cable, unlock the screen, launch SSRCam, pick your phone in **Target Device** (click **Refresh** if needed), and accept *"Allow USB debugging?"*.
3. **Configure & start**: Pick **Back / Main Sensor** or **Front / Selfie**, set **Resolution** and **Frame Rate**, toggle **Enable Device Microphone**, and click **START VIRTUAL CAM**. Use **APPLY & RESTART SERVER** to change settings while streaming, and **STOP** when done.
4. **Select in your apps**: Choose **`SSRCam Camera`** and **`SSRCam Microphone`** in Zoom, Discord, Teams, OBS Studio, or your browser.

---

## Troubleshooting

- **Phone missing or `busy/no access`**: Close competing tools (`adb.exe`, `adb kill-server`, `scrcpy`), click **Refresh**, verify a data-capable USB cable and USB Debugging, and check WinUSB (Windows) or `udev` permissions (Linux).
- **No virtual microphone detected**: Click **Install Audio Driver (UAC)** on Windows (then **Re-check** if needed), or verify `pactl` is active on Linux.
- **`SSRCam Camera` missing in an app**: Confirm `ssrcam_vcam.dll` is next to `SSRCam.exe`, start SSRCam once, and restart the app/browser. On Linux, confirm `/dev/video2` exists (`sudo modprobe v4l2loopback devices=1 video_nr=2 card_label='SSRCam' exclusive_caps=1`).
- **Stuttering or high CPU**: Keep **Prefer Hardware H.264 Decode** enabled, use a USB 3.0 port/cable, or lower resolution/frame rate (e.g., `1920x1080` at `30 FPS`).

---

## Building from Source

### Prerequisites

- **Windows (MSYS2 MinGW64)**: `mingw-w64-x86_64-gcc`, `mingw-w64-x86_64-cmake`, `mingw-w64-x86_64-ninja`, `mingw-w64-x86_64-pkgconf`, `mingw-w64-x86_64-libusb`, `mingw-w64-x86_64-ffmpeg`, `mingw-w64-x86_64-opus`, `mingw-w64-x86_64-glfw`, `mingw-w64-x86_64-openssl`
- **Linux (Ubuntu/Debian)**: `cmake`, `ninja-build`, `pkg-config`, `libusb-1.0-0-dev`, `libavcodec-dev`, `libavutil-dev`, `libavformat-dev`, `libswscale-dev`, `libopus-dev`, `libglfw3-dev`, `libssl-dev`, `libpulse-dev`, `libgl-dev`
- **Embedded `scrcpy-server.jar`**: Download and SHA-256 verify the pinned JAR defined in [config/upstreams.json](config/upstreams.json):

  ```powershell
  pwsh -File scripts/fetch_scrcpy_server.ps1
  ```

### Configure, Build & Test

Using [CMakePresets.json](CMakePresets.json) (`mingw-debug`, `mingw-release`, `linux-debug`, or `linux-release`):

```bash
cmake --preset mingw-release   # or linux-release
cmake --build --preset mingw-release
ctest --preset mingw-release
```

CI-matching strict build:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSSRCAM_WARNINGS_AS_ERRORS=ON -DSSRCAM_BUILD_TESTS=ON
cmake --build build -j
ctest --test-dir build --output-on-failure -V
```

### Lint & Static Analysis

```powershell
pwsh -File scripts/lint.ps1
```

```bash
bash scripts/lint.sh
npx --yes markdownlint-cli2 "**/*.md"
```

### Source Layout

- `src/adb/` — Direct `libusb-1.0` ADB USB transport and RSA-2048 key authentication (`~/.android/adbkey`).
- `src/stream/` — `scrcpy-server` socket framing and stateful `ScrcpyStreamReader`.
- `src/video/` — FFmpeg H.264 decoding (`D3D11VA` / `VAAPI` with automatic software fallback) and zero-copy NV12 output.
- `src/audio/` — `libopus` decoding, lock-free `RingBufferI16`, and event-driven WASAPI / PulseAudio sinks.
- `src/vcam/` — Windows DirectShow Capture Source Filter (`ssrcam_vcam.dll` → `SSRCam Camera`, NV12/YUY2/RGB24) and Linux `v4l2loopback` output.
- `src/app/` & `src/ui/` — Application controller state machine and Dear ImGui + GLFW + OpenGL 3.0 interface.
- `tests/` — Offline `doctest` + `CTest` unit test suite (`ssrcam_tests`).

---

## Open-Source Components

SSRCam builds on the following open-source projects (see [NOTICE](NOTICE) and [config/upstreams.json](config/upstreams.json)):

| Project | License | Role in SSRCam |
| :--- | :--- | :--- |
| [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy) (`scrcpy-server-v4.1`) | Apache-2.0 | Android device-side camera/mic capture server |
| [VirtualDrivers/Virtual-Audio-Driver](https://github.com/VirtualDrivers/Virtual-Audio-Driver) (`25.7.14`) | MIT | Windows virtual microphone kernel driver |
| [ocornut/imgui](https://github.com/ocornut/imgui) | MIT | Immediate-mode graphical user interface |
| [Dav1dde/glad](https://github.com/Dav1dde/glad) (`0.1.36`) | MIT | OpenGL 4.0 Core loader (context requested: OpenGL 3.0) |
| [doctest/doctest](https://github.com/doctest/doctest) | MIT | C++ unit testing framework |
| [libusb/libusb](https://github.com/libusb/libusb) | LGPL-2.1 | Direct USB ADB transport |
| [FFmpeg](https://ffmpeg.org/) | LGPL-2.1+ / GPL | H.264 decoding and pixel format conversion |
| [Opus](https://opus-codec.org/) | BSD-3-Clause | Low-latency audio decoding |
| [GLFW](https://www.glfw.org/) | Zlib | Window & OpenGL context |
| [OpenSSL](https://www.openssl.org/) | Apache-2.0 | RSA-2048 ADB key generation and signing |
| [v4l2loopback](https://github.com/umlaeute/v4l2loopback) | GPL-2.0 | Linux kernel virtual camera device |

---

## Contributing, Security & License

See [CONTRIBUTING.md](CONTRIBUTING.md) for the branching workflow (`dev` → `main`), Conventional Commits rules, and PR checks. Release history is in [CHANGELOG.md](CHANGELOG.md), security policy in [SECURITY.md](SECURITY.md), and license terms in [LICENSE](LICENSE).
