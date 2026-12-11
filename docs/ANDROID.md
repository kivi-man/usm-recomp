# Ultimate Spider-Man (Xbox) on Android

**English** | [Türkçe](ANDROID.tr.md)

This guide covers building the Android version from your own retail `default.xbe`, installing it on a phone and
running the game.

> [!IMPORTANT]
> The APK contains code generated from your copy of the game. **Do not share it or upload it anywhere.** It holds no
> game files either: you copy your own game to the phone separately.

> [!NOTE]
> Experimental. It carries every fix of the Windows version (push-buffer interpreter, palettes, memory, shadows).
> Tested on a Snapdragon 8 Elite phone (Adreno 830): 30 fps in the city.

## Requirements

| | |
|---|---|
| **Phone** | Android 8.0 or later, 64-bit (ARM64), OpenGL ES 3.1+ (3.2 recommended), 4 GB RAM or more |
| **Storage** | About 1.3 GB for the extracted game files, plus about 200 MB |
| **Game** | Your own *Ultimate Spider-Man* **US retail Xbox** disc: `default.xbe` SHA-1 `b28f66da8784024be2b7d99b3ef8696592ea2861` |
| **APK** | Built as described in [Building the APK](#building-the-apk) |

## 1. Install the APK

Connect the phone over USB, choose **File transfer** (MTP), copy the APK to the **Download** folder, then open it from
the Files app and install it (allow "Install unknown apps"). With USB debugging on:

```bash
adb install -r UltimateSpiderMan-Android.apk
```

## 2. Open the app once

Tap **Ultimate Spider-Man**. The first start says *Game not found* and creates its folder. Tap OK.

## 3. Copy the game

Target folder: `Internal storage / Android / data / com.usm.xbox / files / game /`

Copy one of these from your computer over USB (MTP):

- **Extracted files (recommended, smaller):** `default.xbe` with the `data` folder next to it.
- **Disc image:** the `.iso` itself. A Redump image is 7.8 GB (video partition included); fine if the phone has room.

> **Do not use `adb push`:** the app cannot read files `adb` copies there. Use USB file transfer (MTP).

## 4. Play

Open the app again: intro movies, the title screen, **PRESS START**. Short stutters in the first minutes come from
shader compilation; they are saved to `cache/shaders.cache` and gone on later starts.

## Controls

| On screen | Xbox button |
|---|---|
| Stick at the bottom left (starts where your thumb lands) | Left stick (move) |
| Dragging on an empty spot of the right half | Right stick (camera) |
| **A / B / X / Y** | A / B / X / Y |
| **LT / RT**, **BLK / WHT** | Triggers, Black / White |
| **START / BACK** (top middle), the phone's back button | Start / Back; the back button is Start |

Bluetooth and USB Xbox, PlayStation and Switch Pro controllers work; pressing a controller button hides the touch
buttons.

**OPTIONS** in the pause menu opens the game's own options page (the PC settings menu is not on the phone). The
game's menus are driven with the touch buttons; tapping a menu item is not supported yet.

`files/controls.ini` (created on the first start): `camera_sensitivity` (camera speed, 1.0), `invert_y`, `size`,
`opacity`.

## Files (`Android/data/com.usm.xbox/files/`)

| Folder | Contents |
|---|---|
| `game/` | Your copy of the game |
| `save/progress/` | Saves. **Back them up before uninstalling**: Android deletes them with the app. |
| `save/data/`, `cache/` | The rest of the Xbox hard disk, the shader list (`cache` can be deleted) |
| `logs/` | `usm_NNN.log`: look at the newest one when something goes wrong |

To move a save from Windows: copy the folder in `hdd\E\UDATA\41560035\` (next to the Windows exe) to `save/progress/`
on the phone.

## Building the APK

1. Build the Windows version once (see the [README](../README.md#building)): `generated/retail` comes from it.
2. Android SDK, NDK 28.2.13676358, JDK 17 or 21; `sdk.dir=…` in `android/local.properties`.
3. In the `android` folder: `gradlew.bat assembleDebug -PABIS=arm64-v8a` (add `,x86_64` for an emulator).
4. Output: `android/app/build/outputs/apk/debug/app-debug.apk`.

`android/CMakeLists.txt` also adds the named files listed in `generated/retail/named_sources.txt`
(`generated/retail/src/`), as the Windows build does. A function added on the PC side (`core/input.h`, `app/app.h`)
needs its Android counterpart in `android/src/input.cpp` / `android/src/app.cpp`, or linking fails.

SDL3's source is taken from `build/_deps/sdl3-src` of the Windows build when it is there; otherwise CMake fetches it.

## Notes for developers

### Widescreen and shadows

- The interface is placed by `src/retail/wide_ui.cpp`, as on the PC (Wide layout). The GL renderer's `Squeeze` step,
  which narrows 2D to 4:3, runs only for movies on the phone (`Picture.flat_placed`, `android/src/backend.cpp`);
  otherwise the interface would be narrowed twice.

### Heat

Two threads kept a core at 100% even when idle:

- The game's frame limiter (`app::tick`, 0x0017D3C0) reads GetTickCount in a loop until the frame's time is up. Fine
  on the console; here a core spins between frames. `src/retail/frame_wait.cpp` sleeps half a millisecond on the
  reads from that loop. The game thread went from 100% to about 48% (PC: 99% to 18%) at the same frame rate (29.4 fps).
- The event loop in `android/src/main.cpp`: `SDL_WaitEventTimeout` never slept on Android (100% with no events).
  Events are now taken with `SDL_PollEvent`, with a 4 ms wait when there are none: 100% down to about 4%.
- Frames are paced to 30 a second (`app::Pace`, `android/src/app.cpp`): the game's logic runs at 30, more is only
  redrawing. The render thread went from about 44% to about 30%.

To measure: `adb shell top -H -p $(adb shell pidof com.usm.xbox)`.
