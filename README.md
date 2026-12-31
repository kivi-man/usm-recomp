# Ultimate Spider-Man — Xbox Recompilation

> [!NOTE]
> **This is the `Usmremastered` branch**: the remaster built on top of the plain port, which lives on
> [`main`](https://github.com/kivi-man/usm-recomp/tree/main). It adds the new graphics, city, water, webs, video
> recording, suit painter and extra story moments. The source and [NOTES.md](NOTES.md) contain story spoilers.
> The pictures, sounds, texts and models it uses are made from your own copy of the game and are not included.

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
- Optional 4K interface pictures (Windows): `tools/ui_upscale.py` upscales menus, fonts, icons, covers and the mini-map
  8x from your own copy of the game with [Upscayl](https://upscayl.org). The result (about 5 GB) is not distributed.
- Optional 2K textures (Windows): `tools/tex_upscale.py` does the same for the city, interiors and characters, loaded
  in the background (about 5 GB on disk, about 700 MB more video memory).
- Optional whole city in the distance (Windows): real buildings, streets and trees to the horizon instead of plain boxes,
  so nothing pops in; `tools/city_far.py` collects them from your copy of the game. With it, cars and people fill the whole
  city and keep going in the distance instead of vanishing nearby, and there are more of them. Drivers obey the lights,
  keep their distance, change lanes and give way.
- Optional surface depth (Windows): parallax occlusion mapping for brick, paving, wood and roof tiles, with height maps
  that `tools/tex_height.py` makes from those textures. `tools/tex_grain.py` gives them back the roughness upscaling loses.
- Widescreen with a correctly placed interface: **Wide** (health bar and mini-map in the corners), **Centered**
  (4:3 in the middle) or **Stretched** (as on the console).
- Keyboard and mouse: a mouse camera, rebindable keys, and mouse clicks on the game's own menus.
- Xbox, PlayStation and Switch Pro controllers via SDL3.
- On-screen button prompts match the device in use: Xbox, PlayStation, or keyboard and mouse (with your key bindings).
- An in-game settings menu in the game's own look, in English or Turkish.
- Optional skipping of the intro logo movies.
- 30 (as on the console), 60, 120 or unlimited frames a second on PC, at the same game speed. Phones stay at 30, without busy waiting: little heat.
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

Every setting is in the game's own **OPTIONS** page in the pause menu, and under **SETTINGS** in the title screen's list. **F1**, or **Back + Start** on a controller, opens the same settings anywhere.

**Suit damage**: as Spider-Man loses health his suit tears, bleeds and his lenses crack; it mends as his health comes back. Can be turned off on the Graphics page. Windows only.

**Photo mode** is the last line of the pause menu. The game stands still, even in the middle of a swing, and the camera is yours: move, look, tilt, field of view. It has depth of field (on Spider-Man, on the middle or by hand), exposure, contrast, highlights, shadows, bloom, vignette, colours, sharpness, film grain, ten filters, picture shapes, borders, guide lines, four times of day, and Spider-Man or the people can be hidden. Photos are saved as PNG in `photos` beside the game, at the screen's size, 4K or 8K. Windows only.

**Peter's basement** can be visited. The cellar doors in the yard behind the Parkers' house open when you come near; walk down the steps into the room, and back up the same way, with no loading and no cut. They stay shut during story missions. In the room Peter can take off the classic suit's mask (**R**, RB on a controller); or change into his own clothes (hold the same button) and go up into the house as Peter Parker and out into the street. The house's front door opens to Peter only, never to Spider-Man in his suit; Venom gets into neither the house nor the cellar. Outdoors the mask and the clothes can be changed wherever nobody sees it: a roof, an empty alley. The mask goes back on by itself when somebody looks or he swings; a mission, an event or a load makes him Spider-Man again. This needs `assets/peter_head.bin`, which `python -I tools/peter_head.py` makes from your own game files.

**Three small moments** were added to the story, without a word being said: one as the game starts (any button skips it), one somewhere in the middle, and one after the end, when a quiet "Go home" appears. Each of the last two plays once per save slot, in free roam only; the game's own missions, scenes and dialogue are untouched. What has been seen is kept in `story_moments.txt` beside the program, not in your saves; delete that file to see them again. Windows only.

**Web ropes**: webs that stay where you put them. Tap **G** to stick one to the ground or wall under you; it pays out as you go, and a second tap ties its other end. Hold **G** to aim, and shoot from the left or right hand with the mouse buttons, up to 60 m; **Z** pulls in, **X** lets out. With a web in each hand, a tap joins them. You can walk on a tight rope, hang from it, and tie cars and enemies (one web slows a car and may snap, two hold it). Only as Spider-Man, not in cut scenes. Windows only.

| | Controller | Keyboard and mouse |
| --- | --- | --- |
| Move, look | Left stick, right stick | WASD, hold a mouse button and move |
| Down, up | LT, RT | C, Space |
| Pick, change a tool | D-pad | Arrows, or the mouse on the panel |
| Page | LB, RB | Tab |
| Take the photo | X | F |
| Hide the panel | Y | H |
| Tilt | on the panel | Q, E |
| Camera back | Left stick click | R |
| Leave | B | Esc |

**F2** steps the performance display: off, small, detailed. It shows the frame rate, what the game takes of each frame on the processor and the graphics card, the use of every core, the card, video memory and RAM, and names the bottleneck. Card use, clock, temperature and power are shown on NVIDIA cards only.

| Page | Settings |
|---|---|
| Display | Display mode (fullscreen, borderless, window), resolution, V-Sync, performance display |
| Graphics | Render resolution, anisotropic filtering, widescreen layout, 4K interface pictures, 2K textures, whole city in the distance, surface depth |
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
| Map | M | Back |
| City goals (again: back to the game) | Tab | - |
| Web rope (tap: stick, tie; hold: aim, shoot with the mouse buttons) | G | Left stick click (with LT, RT) |
| Pull the web rope in, let it out | Z, X | D-pad up, down |
| Mask off or on; hold: change clothes (in Peter's basement, or where nobody sees) | R | Black (RB) |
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
