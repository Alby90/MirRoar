# MirRoar

Your PC desktop inside **Meta Quest 3**: giant virtual screens in a virtual environment or in passthrough, controlled with the Touch controllers or your hands, with the Quest system keyboard typing on the PC.

- **PC server**: one small self-contained Windows executable (~3 MB, no installer, no runtime) with a control panel.
- **Quest app**: native OpenXR app (~0.8 MB).
- **Connection**: Wi-Fi, Ethernet (same LAN) or USB cable. The headset finds the PC automatically; the link is encrypted and a new headset must be approved on the PC once.

## Features

- Hardware **HEVC (H.265)**, H.264 or AV1 streaming of one or **all your monitors** (side by side, in Windows' layout), switchable from the headset or from the PC. HEVC is used automatically when the PC can encode it: sharper text at the same bitrate.
- **Virtual monitors**: extra screens that exist only in the headset (also on a laptop with the lid closed), through the free [Virtual Display Driver](https://github.com/VirtualDrivers/Virtual-Display-Driver).
- **Paired and encrypted**: the first time a headset connects over the network, the PC shows a 6-digit code to compare with the one in the headset and asks to *Allow* it. Everything after the key exchange is encrypted and authenticated (X25519 + XChaCha20-Poly1305); nothing from an unknown headset reaches the PC's mouse or keyboard.
- Screens are native compositor layers (flat or **curved**) with super-sampling and sharpening for crisp text.
- **Controllers or hand tracking** as mouse: click, right click, drag, scroll; grab handles to move/resize screens.
- **Hands like the Quest's**: a translucent hand model with a glowing edge, or your **real hands**: the hand model painted with the image of the headset's color cameras, also in virtual environments; optionally drawn over the screens. Hands are never drawn over the passthrough desk window, where the real ones are already visible.
- **Quest system keyboard** typing on the PC (accents and emoji included), a toolbar with Esc, Tab and sticky **Ctrl / Alt / Shift / Win** (Ctrl then `c` = Ctrl+C), and support for Bluetooth keyboards paired to the Quest.
- Environments: Studio, Space, Dark, or **passthrough**. In virtual environments a **passthrough desk window** lets you see your real keyboard and hands.
- PC audio streamed to the headset (WASAPI loopback, low-latency playback).
- **Latency measured end to end** (from the desktop grab on the PC to the moment the image is shown in the headset), split by stage and plotted live in the server control panel.

## Download

Ready-to-use builds are on the [Releases page](https://github.com/Alby90/MirRoar/releases): `MirRoarServer.exe` (Windows 10/11, 64-bit) and `MirRoar-Quest.apk` (Meta Quest 3 / 3S / Pro / 2).

## Usage

1. **PC**: run `MirRoarServer.exe`. The first time, Windows asks for firewall access: choose **Allow**, otherwise Wi-Fi will not work.
2. **Quest**: enable developer mode, install the APK once (`adb install -r MirRoar-Quest.apk`) and open **MirRoar** from *Library → Unknown sources*.
3. The headset finds the PC by itself (see *Pairing* below for the first connection):
   - **Wi-Fi / Ethernet**: PC and headset must be on the same local network. The PC announces itself with a UDP broadcast.
   - **USB cable**: if `adb.exe` is in the PATH or next to the server, the server sets up `adb reverse` automatically. The cable has priority over the network.

### Controls

| Controller | Hands | Action |
|---|---|---|
| Trigger | thumb + index pinch | left click (hold to drag) |
| A / X | thumb + middle pinch | right click |
| Thumbstick | thumb + ring pinch, move the hand up/down | scroll |
| Grip (hold) | pinch the **handle** under a screen (with the pointer, or directly with your fingers when it is within reach) | grab and move the screen; it stays where you grabbed it and follows your hand. Push your hand away or pull it in to send the screen far away or bring it close (quick gestures go further, and a quick release keeps it gliding); thumbstick: distance / size |
| B / Y | *Keyboard* button | Quest keyboard (text is typed on the PC) |
| Right thumbstick click | *Flat/Curved* button | flat or curved screens |
| Left thumbstick click | *Recenter* button | bring the screens back in front of you |
| Menu (left) | *Environment* button | Studio → Space → Dark → Passthrough |

The trigger (or pinch) of the other hand makes it the active pointer.

**Toolbar** (under the main screen). By default it hides itself and appears when you point at the area under the screen, bring a fingertip close to it, or open the keyboard; it can also be always shown or always hidden (*Options → Hands & toolbar*).

- **Esc**, **Tab**.
- **Ctrl / Alt / Shift / Win**: stay pressed until the next key or click. Pressing Win twice opens the Start menu.
- **Screen**: cycles Screen 1 → Screen 2 → … → all screens. The choice is remembered.
- **Environment**, **Flat/Curved**, **Recenter**.
- **Desk**: a passthrough window over your real keyboard, visible in virtual environments. Press *Desk*, then rest both hands flat on the keyboard, one at each end: the distance between them sets the width, and the hands set the position and tilt. Hold them still for 2 seconds (the green bar fills up) to confirm. With a controller instead: hold it over the center of the keyboard and pull the trigger; the thumbstick changes width and depth. Press *Desk* during placement to cancel, or afterwards to remove the window. It stays fixed in the room even when you recenter.
- **Typing with tracked hands**: while a hand rests inside the desk window, its pointer is switched off, so typing doesn't move the PC cursor or click.

- **Options**: one page per group, with -/+ buttons:
  - *Desk window*: width, depth, height, left/right, forward/back, rotation and tilt of the placed window (placing it again clears the adjustments);
  - *Desk placement*: how the two-hand placement measures the keyboard;
  - *Typing with hands*: when the pointer switches off;
  - *Screens*: grow with distance (same apparent size, like Quest windows), push/pull sensitivity, momentum, maximum distance;
  - *Hands & toolbar*: toolbar auto-hide / always shown / hidden; hand style (model, real hands from the color cameras, skeleton, hidden); hands and pointers drawn over the screens or behind them.

  The same options appear in the server control panel (*Headset options*) while the headset is connected, so you can also tune them from the PC; changes on either side apply immediately.

Within reach, toolbar and Options buttons can also be pressed with your index fingertip.

If the toolbar is set to *Hidden*, change the setting back from the server control panel.

Real hands use Meta's Passthrough Camera API (Quest 3 / 3S, Horizon OS v74 or later): the first time they are chosen the headset asks for the camera permission. Where the cameras cannot see (they cover a little less than the display, e.g. hands very low), the hand fades into the model look.

Position, size, environment, desk window and options are saved in the headset between sessions.

### Pairing

The first time a headset connects over Wi-Fi/LAN, it shows a code such as `482 913` and the PC window pops up with the same code: if they match, click **Allow**. Both sides remember each other, so later connections need nothing. A headset connected by **USB cable** is allowed automatically (adb already requires approving the PC on the headset) and is then remembered for Wi-Fi too. Paired headsets are listed in the server window, where *Forget* removes them.

### Server control panel

Running `MirRoarServer.exe` opens the control panel. Closing the window keeps the server running in the system tray (right-click the icon: *Open MirRoar* / *Quit*).

- **Headset**: connection state (USB or Wi-Fi/LAN), ping, *Disconnect*, IP addresses of the PC.
- **Screens**: which monitors are shown in the headset (live), and which one at startup.
- **Video**: bitrate, frames per second, maximum resolution, encoder, codec (Automatic = HEVC when possible, H.264, HEVC, AV1). Changes apply immediately. If the chosen codec is not available on the PC or the headset, H.264 is used.
- **Virtual monitors**: with the [Virtual Display Driver](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases) installed, choose how many (1-4), their resolution and refresh rate and click *Apply*: they appear as normal Windows monitors and in the headset's screen list. *Turn off* disables the driver (asks for administrator rights).
- **Paired headsets**, with *Forget*.
- **Audio and USB cable**, PC name, port, *Start with Windows*, *Start hidden*.
- **Latency** split into capture, encode, queue, network, decode and display, with a 60-second chart, plus frames per second, bandwidth and dropped frames per screen.
- **Log** of events.
- **Headset files & adb** tab (needs `adb.exe` and developer mode on the headset, over the USB cable or adb over Wi-Fi):
  - browse the headset storage, create folders, delete, save files and folders to the PC;
  - send files with *Send files...* or by dropping them on the window; APKs are installed (optional);
  - *Switch to Wi-Fi* turns on adb over Wi-Fi while the cable is plugged in, so the cable can then be removed; *Connect over Wi-Fi* connects by IP address;
  - an adb command line (with history and *Stop*), plus Battery, Storage, Installed apps, Screenshot (saved on the PC) and Reboot.

Settings are stored in `%APPDATA%\MirRoar\server.ini`.

### Command line

```
MirRoarServer --headless             console only, no window
MirRoarServer --minimized            start hidden in the system tray
MirRoarServer --list-monitors        list the monitors
MirRoarServer --monitor 2            start with the second monitor (--monitor all: every monitor)
MirRoarServer --bitrate 50 --fps 72  quality and smoothness
MirRoarServer --max-width 2560       limit the stream resolution
MirRoarServer --encoder intel        choose the encoder (nvidia, intel, amd, software)
MirRoarServer --codec hevc           auto | h264 | hevc | av1
MirRoarServer --list-encoders        list the encoders of each codec
MirRoarServer --test-encoder hevc    encode a few test frames and report
MirRoarServer --no-audio / --no-adb
```

## Architecture

```
PC (MirRoarServer.exe, C++ / MinGW, static)             Quest 3 (C++ OpenXR + a small Java layer)
  DXGI Desktop Duplication (GPU), one per monitor          AMediaCodec HEVC / H.264 / AV1 (hardware)
  -> D3D11 Video Processor BGRA -> NV12                     -> AImageReader -> EGLImage (zero copy)
  -> Media Foundation HEVC/H.264/AV1 (NVENC/QSV/AMF)        -> quad / cylinder compositor layers
  WASAPI loopback (PCM 48 kHz)             ---TCP--->       AAudio (low latency)
  SendInput (mouse, keys, Unicode text)    <--TCP----       controllers, hands, system keyboard (IME)
  UDP beacon 47801, TCP 47800, adb reverse                  XR_FB_passthrough (+ projected desk window)
  TCP: X25519 handshake, XChaCha20-Poly1305 records (Monocypher), pairing code
```

- Shared wire protocol: [common/protocol.h](common/protocol.h); handshake and encryption: [common/secure_channel.h](common/secure_channel.h)
- Headset options (one table shared by the app and the server): [common/options.h](common/options.h)
- Server: [server/src/core](server/src/core) (portable: sessions, network, statistics), [server/src/platform](server/src/platform) (OS interfaces; Windows implementation in `platform/win`, Linux planned), [server/src/gui](server/src/gui) (Dear ImGui + ImPlot on SDL3)
- Quest app: [quest/src](quest/src), [MainActivity.java](quest/java/com/mirroar/app/MainActivity.java)

## Building

Requirements: MSYS2 MinGW-w64 (g++, cmake), JDK 17, Android SDK (platform 34, build-tools 34.0.0, NDK 27.2; set `ANDROID_SDK_ROOT`, default `D:/Android/sdk`), Python 3, curl.

```bash
bash server/build.sh          # -> dist/MirRoarServer.exe (first run downloads and builds SDL3, Dear ImGui, ImPlot)
bash quest/build.sh install   # -> dist/MirRoar-Quest.apk (first run downloads the OpenXR loader; "install" pushes it to the headset)
# desktop test client (handshake, pairing, encryption, video): build commands at the top of tools/test_client.cpp
```

The Quest build signs the APK with a local debug key (`quest/keystore/debug.keystore`, generated on first build and not part of the repository).

App log: `adb logcat -s MirRoar`.

## Known limitations

- Meta's *surface keyboard* (keyboard and touchpad on the desk) currently exists only in the Quest home: there is no API for apps.
- Automatic tracking of physical keyboards is not available in native OpenXR on the current runtime (`XR_FB_keyboard_tracking` is deprecated), so the desk window is placed by hand.
- The secure desktop (UAC prompts, login screen) cannot be captured, and input does not reach "run as administrator" windows unless the server runs as administrator.
- Video goes over TCP: great on LAN/USB; on a congested Wi-Fi, frames are dropped and the stream restarts from a keyframe.
- AV1 needs a GPU that encodes it (NVIDIA RTX 40, AMD RX 7000, Intel Arc); otherwise H.264/HEVC is used.
- Virtual monitors need the Virtual Display Driver, installed separately (MirRoar does not bundle it).

## License

MirRoar is released under the [MIT License](LICENSE): you can use, modify and redistribute it, also in other and commercial projects, as long as you keep the copyright notice crediting this project. Third-party components are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
