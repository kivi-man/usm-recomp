# Ultimate Spider-Man — Xbox Recompilation

**English** | [Türkçe](README.tr.md)

An unofficial native port of the original Xbox version of *Ultimate Spider-Man* (2005) to Windows and Android.
The game's x86 code is statically recompiled to C++ ahead of time; the Xbox kernel and the XDK libraries
(Direct3D 8, DirectSound, XAPI) are implemented on the host. It runs on Direct3D 12 and XAudio2 on Windows and on
OpenGL ES on Android.

> [!IMPORTANT]
> **This repository contains no game files.** You need your own legally acquired copy of the game. Code generated from
> the game, builds and game data must never be committed or shared.

> [!NOTE]
> This is a fan project. It is not affiliated with or endorsed by Marvel, Activision or Treyarch. All trademarks
> belong to their owners.

## Contents

- [Features](#features)
- [Requirements](#requirements)
- [Building](#building)
- [Running](#running)
- [Settings](#settings)
- [Controls](#controls)
- [Android](#android)
- [Repository layout](#repository-layout)
- [Documentation](#documentation)
- [Credits](#credits)
- [License](#license)

## Features

- Native 64-bit Windows executable, no emulator.
- Any resolution, with a render scale from 50% to 200%, and anisotropic filtering.
- Widescreen with a correctly placed interface: **Wide** (health bar and mini-map in the corners), **Centered**
  (4:3 in the middle) or **Stretched** (as on the console).
- Keyboard and mouse: a mouse camera, rebindable keys, and mouse clicks on the game's own menus.
- Xbox, PlayStation and Switch Pro controllers via SDL3.
- On-screen button prompts match the device in use: Xbox, PlayStation, or keyboard and mouse (with your key bindings).
- An in-game settings menu in the game's own look, in English or Turkish.
- Optional skipping of the intro logo movies.
- Paced to the game's own 30 frames a second, without busy waiting: low CPU use and little heat on phones.
- Android version with touch controls.

## Requirements

**Game:** the **US retail** Xbox disc of *Ultimate Spider-Man*. Its `default.xbe` must have the SHA-1
`b28f66da8784024be2b7d99b3ef8696592ea2861`; other versions are not supported.

**To build on Windows:**

| Tool | Version |
|---|---|
| Visual Studio 2022 or its Build Tools | Windows SDK and the developer shell |
| LLVM (Clang and LLD) | in `C:\Program Files\LLVM` |
| CMake | 3.20 or later |
| Ninja | any recent version |
| Python | 3.10 or later (helper tools only) |

Zydis, toml++, Dear ImGui and SDL3 are fetched by CMake on the first configure.

**To play:** Windows 10 or 11 (64-bit), a GPU with Direct3D 12 and a CPU with SSE4.2.

## Building

1. Copy `default.xbe` from your retail disc to `assets/retail/default.xbe`.
2. Build in PowerShell:

   ```powershell
   .\tools\build-win.ps1
   ```

   The first build recompiles the XBE into `generated/retail/` and then compiles it; this takes a while. To use a
   local copy of the dependencies instead of downloading them, set `USM_DEPS` to a folder holding `zydis-src`,
   `tomlplusplus-src`, `imgui-src` and `sdl3-src`.

   Without the script, from a Visual Studio developer shell:

   ```powershell
   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
   cmake --build build --target UltimateSpiderManRetail
   ```

3. The executable is `build/UltimateSpiderManRetail.exe`.

## Running

Make a folder for the game and put in it:

```
UltimateSpiderManRetail.exe
assets/
    default.xbe        your retail disc's default.xbe
    data/              the disc's data folder
```

Start `UltimateSpiderManRetail.exe`. These are created next to it:

| Path | Contents |
|---|---|
| `settings.toml` | The settings (also changed from the settings menu) |
| `hdd/` | The Xbox hard disk: saves are in `hdd/E/UDATA/41560035/` |
| `logs/` | Log files; look at the newest one when something goes wrong |

## Settings

Open the settings menu with **F1**, **Back + Start** on a controller, or **OPTIONS** in the pause menu.

| Page | Settings |
|---|---|
| Display | Display mode (fullscreen, borderless, window), resolution, V-Sync |
| Graphics | Render resolution, anisotropic filtering, widescreen layout |
| Audio | Master volume, mute in background; the game's own sound, music and vibration page |
| Controls | Keyboard and mouse, mouse sensitivity, axis inversion, key bindings |
| Language | Game language (English, German, French, Spanish, Italian, if on the disc), menu language (English, Turkish) |
| Game | Skip intro movies, reset all settings |

## Controls

Default keyboard and mouse bindings (all can be changed in the settings menu):

| Action | Key | Xbox |
|---|---|---|
| Move | W A S D | Left stick |
| Camera | Mouse | Right stick |
| Jump / Confirm | Space | A |
| Grab, catch / Back | F | B |
| Punch, swing speed | Q | X |
| Kick, climb web | E | Y |
| Web attack | Left mouse button | LT |
| Swing | Right mouse button | RT |
| Camera lock | Middle mouse button | Right stick click |
| Pause | Esc | Start |
| Map | B | Back |
| Menu navigation | Arrow keys | D-pad |

## Android

See [docs/ANDROID.md](docs/ANDROID.md) for building the APK, installing it and copying your game to the phone.

## Repository layout

| Path | Contents |
|---|---|
| `sdk/` | The XBE recompiler and its runtime (kernel, Direct3D 8, audio, input) |
| `src/common/`, `src/retail/` | Game-specific code: hooks, widescreen interface, mouse, fixes |
| `config/` | Recompiler configuration and function names for the retail XBE |
| `gl/` | The OpenGL ES renderer used on Android |
| `android/` | The Android app (Gradle project) |
| `tools/` | Build script, test automation and analysis tools |
| `docs/` | Guides |
| `assets/`, `generated/`, `build/` | Your game files, generated code and build output; never committed |

## Documentation

- [docs/ANDROID.md](docs/ANDROID.md): the Android version.
- [NOTES.md](NOTES.md): technical notes on how the port works and how problems were solved.
- [AGENT.md](AGENT.md): the automated test harness and its in-game debugging tools.

## Credits

- [XBE Recomp](https://github.com/TGP482) SDK by TGP482 (MIT), in `sdk/`.
- [SDL3](https://github.com/libsdl-org/SDL), [Dear ImGui](https://github.com/ocornut/imgui),
  [Zydis](https://github.com/zyantific/zydis) and [toml++](https://github.com/marzer/tomlplusplus).
- *Ultimate Spider-Man* was developed by Treyarch and published by Activision.

## License

This project is released under the [MIT license](LICENSE). The SDK in `sdk/` is also under the MIT license, by its
own authors ([sdk/LICENSE](sdk/LICENSE)); its third-party notices are in [sdk/THIRD_PARTY.txt](sdk/THIRD_PARTY.txt).

The license covers the source code only. It grants no rights to *Ultimate Spider-Man*, its code or its data.
