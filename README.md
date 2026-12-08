<div align="center">

<img src="launcher/icon.jpg" alt="Gangstar: West Coast Hustle" width="160">

# gangstarwch_nx

**Gangstar: West Coast Hustle for Nintendo Switch**

An unofficial Nintendo Switch native wrapper for the 32-bit Android release of  
**Gangstar: West Coast Hustle HD** (Gameloft, 2009).

[![Nintendo Switch](https://img.shields.io/badge/Nintendo_Switch-Homebrew-E60012?style=for-the-badge&logo=nintendoswitch&logoColor=white)](#)
[![Version](https://img.shields.io/badge/Version-0.1.0-4C8BF5?style=for-the-badge)](#)
[![Architecture](https://img.shields.io/badge/AArch32-32--bit_Native-6A1B9A?style=for-the-badge)](#)
[![License: MIT](https://img.shields.io/badge/License-MIT-green.svg?style=for-the-badge)](LICENSE)

</div>

---

## About

`gangstarwch_nx` is a native wrapper that runs the 32-bit ARM Android build of **Gangstar: West Coast Hustle HD 3.5.0** (`com.gameloft.android.GAND.GloftGANG`) on Nintendo Switch.

It loads the game's original `libsanangeles.so` (Irrlicht with gameswf menus) and recreates what the game's Java side did: the OpenGL ES 1 context, the activity lifecycle, touch input, the sound player, the intro movie, the data folder, and the answers the game asks of a phone.

Because the Tegra X1 CPU in the Nintendo Switch natively supports 32-bit ARM (AArch32) execution, the game code runs **directly on the hardware at full native speed**, with no CPU emulation.

> [!NOTE]
> **No game code or assets are included in this repository or in the release.**  
> Users must supply their own legitimate copy of the game's APK and data folder.

---

## Features

- **Full Native Performance:** Runs natively on the Switch ARM Cortex-A57 CPU in AArch32 mode, at **60 fps**. The Android version held the game at 20 fps; the game moves by the time that passed, so at 60 fps it plays at the same speed, only smoother (`frame_ms = 50` in `config.ini` brings back the original 20 fps).
- **Hardware-Accelerated Graphics:** OpenGL ES 1 (the game's fixed-function renderer) via `mesa32` (Nouveau). The game's textures are ATC-compressed (a format of Adreno phones that the Switch's GPU does not have): the port decodes them when they load. The game is told its display is 800x480 and lays out its menus and HUD for it; the Switch scales the picture to the screen.
- **Touchscreen & Controller Support:** The game is made for touch. Touch works as on mobile; on a controller the left stick is the on-screen stick (walking) or the steering slider (driving), the right stick moves a **virtual cursor**, and `buttons.txt` puts the controller's buttons on the game's on-screen controls, with a separate layout for on foot and in a car (the port switches between them when the game switches its HUD).
- **Sound:** The game's music, radio and effects (Ogg Vorbis) played through the Switch's audio output.
- **Intro movie:** The intro (MP4) plays at the start (decoded by FFmpeg, LGPL). Any button or a touch skips it, and `movies = false` in `config.ini` turns it off.
- **Saves & HOME menu:** Progress and settings are saved in the game's own folder on the SD card; HOME and sleep pause and resume the game. The game's own exit button (the X on the title screen) closes it back to the HOME menu.
- **Atmosphère & Sphaira Integration:** A dedicated launcher NRO registers a HOME menu forwarder icon.

---

## Requirements

### For Players
- A Nintendo Switch running **Atmosphère** custom firmware.
- The [Sphaira](https://github.com/ITotalJustice/sphaira) homebrew menu (Important: you need to install Sphaira's forwarder, otherwise the port won't work — the system would start it as a 64-bit program instead of 32-bit).
- A copy of **Gangstar: West Coast Hustle HD 3.5.0** for Android (`com.gameloft.android.GAND.GloftGANG`), the APK with `lib/armeabi/libsanangeles.so` inside. The name of the APK does not matter.
- The game's data folder from an Android device: `gameloft/games/gangstar` (the APK does not contain the city, graphics and sounds).

---

## Installation Guide

1. Download the latest release from the [Releases](../../releases) tab:
   - `gangstarwch_nx_0.1.0.zip`
2. Copy the `switch/gangstarwch_nx/` folder from the ZIP to the root of your SD card, so you get:
   ```text
   sdmc:/switch/gangstarwch_nx/
   ```
3. Place your APK and your game data inside that folder:
   - `gangstarwch_nx.nro` is already there (from the ZIP).
   - Copy your APK into `sdmc:/switch/gangstarwch_nx/` (the name of the apk does not matter).
   - Copy your phone's `gameloft` folder into `sdmc:/switch/gangstarwch_nx/` (it holds `games/gangstar/`).
4. The final folder structure on your SD card must look like:
   ```text
   sdmc:/switch/gangstarwch_nx/
   ├── gangstarwch_nx.nro
   ├── your-game.apk
   └── gameloft/
       └── games/
           └── gangstar/
               ├── menu.swf
               ├── newmenu.swf
               ├── Missions.gmap
               ├── a_condo_00.bdae
               ├── ...
               ├── raw_000.ogg
               ├── ...
               └── intro.mp4
   ```
5. Launch **Sphaira** on your Switch:
   - Navigate to **Homebrew** › **Gangstar: West Coast Hustle**.
   - Choose **Install Forwarder**.
   - Return to the Switch HOME Menu and launch the game directly from its icon!

The first start unpacks the game's library from the APK (a few seconds, with a progress bar; again only when the APK changes).

---

## Controls

The right stick has two modes. In **camera mode** it turns the camera (on a phone, a finger dragged on an empty part of the screen). In **cursor mode** it moves an arrow, and **A** taps where the arrow points: the menus, the map, the dialogue and anything on the screen that has no button below. The game starts in cursor mode; pushing the left stick switches to camera mode, **−** back to cursor mode, and **R3** switches either way.

| Input | On foot | In a car |
| :--- | :--- | :--- |
| **Touchscreen** | Direct touch controls (identical to the mobile version) | Same |
| **Left Stick** | Walk / run (the on-screen stick) | Steer (the steering slider, left and right) |
| **Right Stick** | Camera mode: turn the camera. Cursor mode: move the cursor | Same |
| **A** | Cursor mode: tap with the cursor | Same |
| **B** | Fire / punch (the crosshair button) | Shoot from the car |
| **Y** | Get into a car (the car button, near a parked car) | Get out of the car |
| **R** | Change weapon (the weapon icon, top right) | Change weapon |
| **ZR** | — | Accelerate (the throttle slider up) |
| **ZL** | — | Brake / reverse (the throttle slider down) |
| **R3** | Switch between camera mode and cursor mode | Same |
| **− (Minus)** | The phone's Back key (pause and the map), and cursor mode | Same |
| **+ (Plus)** | The phone's Menu key | Same |

**L** and **X** are free; `buttons.txt` can give them a place.

### Changing the button places

`buttons.txt` is written to `sdmc:/switch/gangstarwch_nx/` on the first start, every line commented out: they are the defaults above. Remove the `#` to use a line.

- `NAME x y` holds a finger at `x,y` (in the game's 800x480 picture, 0,0 top left) while the button is held, on foot. `CAR NAME x y` is the same in a car.
- `NAME x y x2 y2` is a drag: the finger goes down at `x,y` and moves to `x2,y2` (the car's throttle slider uses it).
- `NAME key N` sends the Android key code `N` instead (4 Back, 82 Menu).
- `NAME` is `A B X Y L R ZL ZR UP DOWN LEFT RIGHT MINUS PLUS`. `JOY x y r` is the left stick: a finger put down at `x,y` and pushed up to `r` pixels (`CAR JOY` moves along `x` only: the steering slider).
- A negative `x` turns a button off.

An old `buttons.txt` from a test build is replaced only if you delete it.

---

## Configuration

`config.ini` is written to `sdmc:/switch/gangstarwch_nx/` on the first start. Changes apply the next time the game starts.

<details>
<summary>All options</summary>

| Section | Option | Values |
| :--- | :--- | :--- |
| `[game]` | `language` | `en` `fr` `de` `es` `it` `ja`: the phone language the game is told |
| | `movies` | `true` (default): play the intro. `false`: skip it |
| | `frame_ms` | `0` (default): every screen refresh, 60 fps. `50`: the Android version's 20 fps. The game's speed is the same at any value |
| `[sound]` | `volume` | 0 to 100 |
| `[graphics]` | `render_size` | `800x480` (default), `854x480`, `1024x600`, `1280x720`: the display size the game is given (only 800x480 has been played) |
| `[controls]` | `touch_screen` | `true` / `false` |
| `[display]` | `resolution` | `auto`, `720`, `1080`: the output the picture is scaled to |
| `[performance]` | `boost_cpu_when_loading` | CPU at 1785 MHz until the first picture |
| `[debug]` | `log_input`, `log_sound`, `log_file_access`, `gl_trace`, `log_java_calls`, `gl_selftest`, `boot_log_on_screen` | for bug reports |

</details>

If something goes wrong, `debug.log` and `crash.log` are written next to `config.ini`. For a bug report, turn on `log_input`, `log_sound` or `log_file_access` and send the log.

---

## Known Limitations

- Tested on hardware: the title screen and menus, Continue into the story, walking, fighting, stealing and driving a car (steering, gas, brake, getting in and out), changing weapons, the intro movie and exiting from the title screen. Long drives, big firefights and long cutscenes at 60 fps have not been played through yet; if one feels too fast or stutters, `frame_ms = 50` gives the original 20 fps.
- The sound plays (the logs show every sound and music track opening and playing), but it has not been listened to on hardware for this release.
- The game's text asks you to tilt the phone to steer; on a controller the left stick moves the on-screen steering slider instead.

---

## Not in This Port

The "more games" screen and the web links are switched off: the game's Java side answers as the full game on a phone with no network.

The frame rate does not show in SaltyNX's overlays (Status Monitor): this release leaves SaltyNX out.

---

## Building from Source

### Prerequisites
- Linux (Ubuntu / Debian / Linux Mint recommended), or Windows with PowerShell
- **Docker**
- Git

> [!IMPORTANT]
> **On Windows, run `git config --global core.autocrlf false` before cloning.** With `autocrlf=true` the runtime's scripts and Makefiles are checked out with CRLF line endings and do not run in the Linux container.

### Build Instructions

1. **Clone the repository with submodules:**
   ```bash
   git clone --recursive https://github.com/iqbalriz/gangstarwch_nx.git
   cd gangstarwch_nx
   ```

2. **Pull the required Docker toolchains:**
   ```bash
   docker pull ghcr.io/vita2hos/devcontainer/vita2hos
   docker pull devkitpro/devkita64
   ```

3. **Set up `libnx32`, `mesa32` and `ffmpeg32`:**
   - Compile `libnx32` next to this folder (the build looks for `../libnx32/prefix`):
     ```bash
     git clone https://github.com/aks796/libnx32.git ../libnx32
     ../libnx32/build.sh
     ```
   - Download the prebuilt `mesa32` release into `portlibs32/`:
     ```bash
     tools/get_portlibs.sh
     ```
     (On Windows: `tools\get_portlibs.ps1`.)
   - Build `ffmpeg32` (the intro; FFmpeg 7.1.1, LGPL, downloaded and checked by its script) and copy its `lib/` and `include/` into `portlibs32/` (all three libraries: `libavformat`, `libavcodec`, `libavutil`):
     ```bash
     git clone https://github.com/aks796/ffmpeg32.git ../ffmpeg32
     ../ffmpeg32/build.sh
     cp -rf ../ffmpeg32/prefix/lib ../ffmpeg32/prefix/include portlibs32/
     ```
     Without it the port builds and runs, but the intro is skipped.

4. **Compile the 32-bit program:**
   ```bash
   ./build.sh
   ```
   (On Windows: `.\build.ps1`.) This makes `gangstarwch_nx.nsp`.

5. **Compile the 64-bit launcher NRO:**
   ```bash
   launcher/build.sh
   ```
   The compiled launcher will be located at `launcher/gangstarwch_nx.nro`.

---

## Credits & Acknowledgments

- **Gameloft**: Original creators of the game. Gangstar is a trademark of Gameloft.
- **[aks796](https://github.com/aks796)**: For the [`android32`](https://github.com/aks796/android32) runtime, [`libnx32`](https://github.com/aks796/libnx32), [`mesa32`](https://github.com/aks796/mesa32), and the [`flappybirdsfamily_nx`](https://github.com/aks796/flappybirdsfamily_nx) reference port this family of ports started from.
- **[aks796](https://github.com/aks796)** again, for [`ffmpeg32`](https://github.com/aks796/ffmpeg32) and the movie player of [`pvz_touch_nx`](https://github.com/aks796/pvz_touch_nx) (`pvz_video.c`, MIT), which `gw_video.c` is adapted from.
- **FFmpeg**: The MP4 demuxer and the MPEG-4 and AAC decoders that play the intro (LGPL v2.1+, linked statically; source at ffmpeg.org).
- **[muhilhammau](https://github.com/muhilhammau)**: For the Gameloft ports (`shadow-guardian-nx`, `tintin-nx`, `9mm-nx`, `Backstab-NX`) whose findings helped this one.
- **Andy Nguyen (TheOfficialFloW) & fgsfds**: Dynamic `.so` loader implementations.
- **xerpi**: For `vita2hos`, pioneer of AArch32 native execution on Switch.
- **Switchbrew**: For `libnx` and tools.
- **ITotalJustice**: For Sphaira.
- **Sean Barrett**: For `stb_vorbis` (public domain / MIT).
- **Rich Geldreich**: For `miniz` (MIT), which reads the APK.

---

## License

This project is licensed under the [MIT License](LICENSE).
The game is by Gameloft. This project is not affiliated with or endorsed by Gameloft or Nintendo.
