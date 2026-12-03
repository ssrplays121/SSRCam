# ScrcpyCam — build notes

Implements PLAN.md: native C++ app that mirrors an Android camera/mic over
USB straight into a virtual webcam + virtual mic, with no `adb.exe` /
`adb` process dependency (ADB spoken directly over `libusb`) and no OBS
Studio / VB-Cable install required (bundled OBS virtualcam DLL /
v4l2loopback, bundled virtual-audio-cable driver / PulseAudio null-sink).

## What changed vs. the literal plan text

- **No local TCP forward proxy.** PLAN.md §2.1 has the client connect a
  TCP socket to `127.0.0.1:27183`, mirroring what `adb forward` would set
  up. Since we reimplement the ADB transport ourselves (§1), there's no
  reason to fake a loopback TCP hop just to immediately re-wrap it in an
  ADB stream — `AdbTransport::OpenStream("localabstract:scrcpy")` opens
  the same logical connection scrcpy-server is listening for
  (`tunnel_forward=true` makes the *server* the one that binds/listens;
  we're the client connecting to it), one hop shorter. See
  `src/stream/device_socket.h`.
- **`send_frame_meta=false` vs. §2.3's framing.** The launch command
  (§1.4) passes `send_frame_meta=false`, but §2.3 describes the
  8-byte-PTS + 4-byte-size per-packet framing that only exists when
  `send_frame_meta=true` — the two are mutually exclusive on the wire.
  This build follows the flag that's actually sent: video is treated as
  a raw Annex-B elementary stream with no per-packet framing, and NAL
  boundaries are found by FFmpeg's own bitstream parser
  (`av_parser_parse2`) instead of manual length-prefixed reads. See the
  comment in `src/stream/frame_parser.h` if you flip that flag back.
- **NV12 normalization via `swscale`.** Setting `codec_ctx->pix_fmt`
  before `avcodec_open2` (as sketched in §2.4) doesn't reliably force a
  decoder's actual output format. `video_decoder.cpp` instead runs
  whatever the decoder/HW-transfer produces (YUV420P, NV12, P010, ...)
  through one `sws_scale` pass into a tightly packed NV12 buffer, so
  every vcam sink only ever has to handle one format.

## Layout

```
CMakeLists.txt
cmake/bin2c.cmake        # embeds resources/scrcpy-server.jar into the binary
src/adb/                 # libusb ADB transport, RSA auth, sync push, shell exec
src/stream/              # device_socket (ADB-stream-backed "socket"), frame_parser
src/video/               # FFmpeg decode: parse -> decode -> HW transfer -> NV12
src/audio/               # Opus decode, lock-free ring buffer, WASAPI/Pulse sinks
src/vcam/                # OBS-virtualcam (Win) / v4l2loopback (Linux) sinks
src/app/                 # state machine + control loop (app_controller)
src/ui/                  # Dear ImGui panel matching PLAN.md's mockup
src/main.cpp             # GLFW/glad/ImGui bootstrap
```

## Before you can build

This container has no network access, so none of the below were fetched
or vendored here — you'll need them locally:

**Libraries (dev packages via your package manager / vcpkg):**
`libusb-1.0`, `ffmpeg` (`libavcodec`, `libavutil`, `libavformat`,
`libswscale`), `opus`, `glfw3`, `openssl`, and on Linux `libpulse` +
`libpulse-simple`.

**Vendored source (no CMake `find_package`, drop these under
`third_party/`):** Dear ImGui (`third_party/imgui/`, with
`backends/imgui_impl_glfw.cpp` + `backends/imgui_impl_opengl3.cpp`) and
glad (`third_party/glad/`, generated for GL 3.3 core or similar).

**`resources/scrcpy-server.jar`** — the Genymobile/scrcpy server
component (Apache-2.0, separate project/release from this code). The
`"2.4"` version string in `app_controller.cpp`'s launch command must
match whatever server jar you actually embed; if you use a different
scrcpy-server version, update that string and re-check the audio framing
assumption below against that version's source.

**Windows-only binaries to ship next to the .exe** (not included, see
`src/vcam/vcam_sink_win.cpp` / `src/audio/audio_sink_win.cpp`):
`obs-virtualcam-module64.dll` and a silent-installable virtual-audio-cable
driver (`driver_setup.exe /S /VERYSILENT`) whose WASAPI endpoint name
contains "Virtual Audio Cable" — or edit `kEndpointNameHint` to match
whichever driver you bundle.

**Linux runtime prerequisites:** `v4l2loopback` kernel module available
(`v4l2loopback-dkms` or distro equivalent — the app `modprobe`s it via
`sudo`, so either grant a passwordless policy for that specific command or
pre-load the module yourself), and a running PulseAudio or
`pipewire-pulse` session. You'll also want a udev rule granting your user
raw access to the phone's USB ADB interface (plugdev-group rule keyed on
the device's vendor ID), since libusb talks to it directly rather than
through the system `adbd` server.

## Build

```
mkdir build && cd build
cmake -S .. -B .
cmake --build . -j
```

## One-time device consent

First connect will pop Android's "Allow USB debugging?" dialog on the
phone — that's Android's own security prompt (same one `adb` itself
requires) and isn't bypassed anywhere in this code; the RSA key this app
generates/persists at `~/.android/adbkey` is exactly what gets
remembered so you only see the prompt once.

## Things to verify against your real device + server jar before relying on this

- **Audio packet framing** (`ReadOpusPacket` in `frame_parser.h`) assumes
  4-byte-length-prefixed Opus packets on the audio socket regardless of
  `send_frame_meta`. Confirm against the scrcpy-server version you embed;
  adjust the framing in that one function if it differs.
- **OBS virtualcam shared-memory layout** (`OBSVcamBuffer` in
  `vcam_sink_win.cpp`) is written to the commonly-documented v1 layout —
  reconfirm field order/size against the exact
  `obs-virtualcam-module64.dll` build you ship.
- **WASAPI exclusive-mode format** — some virtual-cable drivers reject an
  exclusive-mode `Initialize` unless the format matches their configured
  mix format exactly; the code falls back to shared mode automatically,
  but for the documented ~5ms latency target you'll want to confirm your
  driver's default format is 48kHz/16-bit/stereo.
