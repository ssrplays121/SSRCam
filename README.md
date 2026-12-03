# SSRCam

> **Branch Notice (`main` — End-User Guide):** This branch contains the guide for downloading and using prebuilt SSRCam releases. Looking to build from source, explore the architecture, or contribute? Switch to the [`dev` branch](https://github.com/ssrplays121/SSRCam/tree/dev).

**SSRCam** turns your Android phone's camera and microphone into a low-latency virtual webcam (**`SSRCam Camera`**) and virtual microphone (**`SSRCam Microphone`**) over USB.

---

## How It Works

You do **not** need to install any app on your phone. When you start a stream, SSRCam connects directly to your phone over USB, temporarily pushes and runs `scrcpy-server` on the device to capture camera video (H.264) and microphone audio (Opus), decodes both streams on your PC (using GPU hardware decoding when available), and outputs them as **`SSRCam Camera`** and **`SSRCam Microphone`** for your desktop apps.

---

## Features

- **Zero Phone App Required**: Works directly over USB Debugging without installing an Android companion app.
- **Camera Controls**: Switch between **Back / Main Sensor** and **Front / Selfie**, choose `1280x720`, `1920x1080`, or `3840x2160`, and select `Auto (Camera Default)`, `24 FPS`, `30 FPS`, or `60 FPS`.
- **Phone Microphone Support**: Streams stereo audio (`48000 Hz`) to **`SSRCam Microphone`** (optional—video still streams if microphone audio is disabled or no virtual audio driver is installed).
- **Hardware-Accelerated Decoding**: Uses GPU decoding (`D3D11VA` on Windows, `VAAPI` on Linux) when available and falls back to software decoding automatically.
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
2. Extract the entire archive into a folder (keep `SSRCam.exe`, `ssrcam_vcam.dll`, the bundled `.dll` files, and the `scripts` folder together).
3. Double-click `SSRCam.exe` to launch. **`SSRCam Camera`** registers automatically for your user account without requiring Administrator rights.
4. *(Optional, for Virtual Microphone)* Click **Install Audio Driver (UAC)** inside SSRCam (or run `scripts\install_audio_driver.ps1`) and approve the Windows Administrator (UAC) prompt to install the open-source Virtual Audio Driver. Existing virtual audio cables (such as VB-Audio Virtual Cable or VoiceMeeter) are also detected automatically.

### Linux

1. Download `SSRCam-vX.Y.Z-linux-x64.tar.gz` from [GitHub Releases](https://github.com/ssrplays121/SSRCam/releases) and extract it.
2. Install `v4l2loopback` (for example, `v4l2loopback-dkms` on Debian/Ubuntu) and ensure PulseAudio or PipeWire (`pactl`) is running.
3. Make sure your user has `udev` USB access permissions for your Android device's vendor ID.
4. Make the binary executable and launch it:

   ```bash
   chmod +x ssrcam
   ./ssrcam
   ```

---

## Quick Start

1. **Enable USB Debugging on your phone**:
   - Open **Settings → About phone** and tap **Build number** 7 times to unlock Developer options (skip if already unlocked).
   - Open **Settings → System → Developer options** (location varies slightly by device) and turn on **USB debugging**.
2. **Connect and authorize your phone**:
   - Plug your phone into your PC with a USB data cable and unlock the phone screen.
   - Launch SSRCam and select your phone in the **Target Device** dropdown (click **Refresh** if it does not appear immediately).
   - When your phone displays *"Allow USB debugging?"*, check *"Always allow from this computer"* and tap **Allow**.
3. **Configure and start streaming**:
   - Pick **Back / Main Sensor** or **Front / Selfie**, set **Resolution** and **Frame Rate**, and toggle **Enable Device Microphone** as needed.
   - Click **START VIRTUAL CAM**.
   - To change camera settings while streaming, adjust them and click **APPLY & RESTART SERVER**. Click **STOP** when finished.
4. **Select SSRCam in your apps**:
   - In Zoom, Discord, Microsoft Teams, OBS Studio, or your browser, choose **`SSRCam Camera`** as your camera and **`SSRCam Microphone`** as your microphone.

---

## Troubleshooting

- **Phone does not appear or says `busy/no access`**:
  - Close any other tools holding the USB connection (`adb.exe`, `adb kill-server`, or `scrcpy`) and click **Refresh**.
  - Confirm you are using a data-capable USB cable (not a charge-only cable) and that **USB debugging** is enabled.
  - On Windows, if `libusb_open failed` appears, ensure your device's USB / WinUSB ADB driver is installed. On Linux, verify your `udev` rule grants read/write access to the phone's USB device.
- **No virtual microphone detected / audio disabled**:
  - On Windows, click **Install Audio Driver (UAC)** inside SSRCam and accept the UAC prompt. SSRCam automatically falls back to video-only mode if no virtual audio driver is present.
  - On Linux, verify `pactl` is installed and PulseAudio/PipeWire is active.
- **`SSRCam Camera` does not show up in an app or browser**:
  - On Windows, confirm `ssrcam_vcam.dll` is in the same folder as `SSRCam.exe`, start SSRCam at least once, and restart the video-calling app or browser so it rescans cameras.
  - On Linux, verify the `v4l2loopback` kernel module is loaded (`sudo modprobe v4l2loopback devices=1 card_label='ssrcam' exclusive_caps=1`).
- **Stuttering or high CPU usage**:
  - Keep **Prefer Hardware H.264 Decode** enabled, try a USB 3.0 port/cable, or lower **Resolution** / **Frame Rate** (e.g., `1920x1080` at `30 FPS`).

---

## Building from Source & Contributing

Want to compile SSRCam yourself or contribute changes? Head over to the [`dev` branch](https://github.com/ssrplays121/SSRCam/tree/dev) for build prerequisites, CMake presets, architecture notes, and [CONTRIBUTING.md](CONTRIBUTING.md).

---

## License & Attributions

SSRCam is licensed under the **GNU General Public License v3.0 or later** ([LICENSE](LICENSE)).

Third-party open-source components used by SSRCam (including [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy) and [VirtualDrivers/Virtual-Audio-Driver](https://github.com/VirtualDrivers/Virtual-Audio-Driver)) are listed in [NOTICE](NOTICE).
