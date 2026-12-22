# Agent mode: testing the game in the background

Claude (or anyone) drives the retail build here without taking the screen: no visible window, no focus, no sound,
no real controller. Every tool below is debug only; a normal run (no `USM_AGENT`) behaves as before.

## Running

```
python tools/agent.py start [--dir dist-test] [--exe UltimateSpiderManRetail.exe] [--env K=V ...]
python tools/agent.py run tools/agent_scripts/city.txt      # boot -> free roam on a rooftop (test save)
python tools/agent.py do "press a" "wait 2" "stick l 0 1 2.5" # commands, "wait N" waits on the Python side
python tools/agent.py shot NAME                             # -> <dir>/agent/NAME.png (and .bmp)
python tools/agent.py trace NAME                            # -> <dir>/agent/NAME.txt, one frame's draws
python tools/agent.py status | log [N] | stop
```

- Always use `dist-test/` (its own copy of the save in `hdd/`, `assets` a junction to dist-retail's). Never run
  tests in `dist-retail/` (the user's saves).
- `USM_AGENT=1` (set by `start`): window at -20000,-20000 with WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, never
  activated, no splash or message boxes, below normal priority, audio mixed in real time and dropped, real pads
  ignored (port 0 is driven by commands). sdk/runtime/core/agent.{h,cpp}, app/main.cpp, core/input.cpp,
  audio/xaudio2.cpp.
- Files in `<dir>/agent/`: `cmd.txt` (commands, appended), `out.txt` (answers), `status.txt` (frame, fps),
  `pid.txt`. Commands written before the game started are skipped; `ready frame N` marks the first frame.
- `tools/agent_scripts/build.ps1`: incremental build in the VS dev shell, errors in `logs/build_last.txt`.
  After a build copy `build/UltimateSpiderManRetail.exe` to `dist-test/` (stop the game first).
- `tools/agent_scripts/city.txt`: boot to free roam (title, profile, Continue, the mini-map tutorial boxes).
- `tools/agent_scripts/bisect_clamp.py N`: example of bisecting the frame's draws with knobs (finds the draws
  whose depth clamp changes a picture region).

## Commands (cmd.txt)

| command | effect |
|---|---|
| `press BUTTON [secs]`, `hold BUTTON [secs]` | up down left right start back lthumb rthumb a b x y black white lt rt |
| `stick l\|r X Y SECS` | analog stick, -1..1 (y 1 = up) |
| `release` | drops every held input |
| `shot NAME` | the next presented frame -> agent/NAME.bmp (the game's picture only, no overlays) |
| `uishot NAME` | the window's back buffer after the overlays (settings menu) -> agent/NAME.bmp, at the window's size |
| `trace NAME` | the next frame's targets, clears and draws -> agent/NAME.txt |
| `skip MODE` / `skip off` | leaves out draws, see below |
| `set KNOB VALUE` | debug knobs, see below |
| `peek ADDR LEN NAME` | guest memory (virtual address, hex) -> agent/NAME.bin |
| `mouse DX DY SECS` | mouse counts a second (x right, y down) for SECS: the mouse camera (src/retail/camera.cpp) |
| `cursor X Y` | the menu pointer at X Y on the game's 640x480 2D grid (src/retail/menu_mouse.cpp); a move, as the real mouse's |
| `click [left\|right] [SECS]` | a mouse button press at the pointer, the left one held SECS (default 0.1; a hold repeats on a value) |
| `wheel N` | mouse wheel notches, away from the user positive (up in the game's menus) |
| `mark TEXT` | a line in the log |
| `quit` | exits |

### skip modes (also `USM_SKIP=` without agent mode)
- `zw0`: draws that write no depth; `alpha`: SRC_ALPHA/INV_SRC_ALPHA ones; `add`: additive ones.
- `f0B`: depth-less draws whose stage 0 texture has that format byte (0B = P8, 0C = DXT1...).
  Careful: stencil passes keep whatever texture was bound last, so they match too.
- `t01E7E800`: draws whose stage 0 texture data (physical, as the trace prints it) is that; `o01E7E800`:
  of the depth-less draws only those.
- `r120-180`: the frame's pushed draws 120 to 180 (numbers from a trace, `#N`).

### loading test aids (environment, with `--env`)
- `USM_LOADTRACE=1`: `loadtrace:` lines when an NFL pack read starts and completes (src/retail/load_trace.cpp)
  and from which guest code an alertable wait runs APCs (kernel/threads.cpp).
- `USM_LOG_ALL=1`: no flood limit in the log (the same message over 100 times in 10 s is otherwise left out).
- `USM_TIMESCALE=x`: the guest clock runs x times as fast (app/main.cpp).

### knobs (`set KNOB VALUE`, default 0)
- `camlog 1`: a `camlog:` line per lookaround camera frame (mouse turning flags, camera and target position);
  `camhold -1`: the mouse camera without its count spreading and 250 ms hold (src/retail/camera.cpp).
- `menu 1`: the settings menu (F1 / Back+Start / the pause menu's OPTIONS) stays open; `menutab N` shows page N
  (1 Display, 2 Graphics, 3 Audio, 4 Controls, 5 Language, 6 Game); `menurow N` picks its Nth line.
  sdk/runtime/app/menu.cpp. Look at it with `uishot`. `press` commands reach the open menu too (d-pad, a, b, lt, rt).
- `padart N`: the button pictures of 1 Xbox, 2 PlayStation, 3 keyboard and mouse (0: by the setting and the device
  in use, Xbox in agent mode). In the game's text (src/retail/button_pictures.cpp, see it with `shot` in the pause
  menu) and the settings menu (`uishot`).
- `mmlog 1`: `mm:` lines in out.txt from the mouse in the game's menus: the line or icon walked to, each press and
  why, why a walk ended. `mmdump V` (any new value): the next frame's strings (position on the grid, size, scale,
  colour, text address, font, text) and quads (rect, a hash of what they show) to out.txt. src/retail/menu_mouse.cpp.
- `quadraw 1`: every frame while set, the raw 25 dwords of each 2D quad 20-60 wide and 25-70 high (icons) as
  `quadraw` lines in out.txt (src/retail/wide_ui.cpp).
- `meshlog 1`: `wideui:` lines for the 2D panels' meshes (the health bar's and mini-map's frames) and the mini-map's
  viewport, where they are and where they go (src/retail/wide_ui.cpp).
- `widelog 1`: logs `wideui:` lines, the 2D quads and strings moved for the 16:9 layout (one frame in 30).
  src/retail/wide_ui.cpp. Layout from settings.toml `ui_layout` (wide, centered, stretched).
- `nflsleep N`: the NFL file thread's sleep between polls while a read is busy, in ms (default 1; -1 = the
  original 30, the old 4 MB/s pack loading). `mupace -1`: the save is read 512 bytes a frame again, as the original
  (default: the read step runs again in the same frame, at most 8 ms). Both src/retail/io_pacing.cpp.
- `dumptex N`: the next N distinct P8 texture + palette pairs bound -> `agent/tex_<data>_<palette>.bmp`, `_a.bmp`
  (alpha), `.raw` (256 colours then the level 0 indices, swizzled), a line on the palette in out.txt.
- `pushpal 1`: P8 palette from the last pushed 0x1B20 only (default: the device's palette slots first).
- `keeppal 1`: palettes pushed inside RunPushBuffer stay after it.
- `rspush -1`: pushed depth/stencil enables no longer update the render states (the old behaviour).
- `zclamp`: -1 never clamp depth, 1 clamp every draw, 2 also the shadow volume draws; default: only where the
  console's SET_ZMIN_MAX_CONTROL asks for it. `zclamplo`/`zclamphi`: clamp a range of the frame's draws.
- `volbias N`: depth bias (24 bit units) on the shadow volume draws.
- `showvol 1`: the shadow volumes (stencil-only draws) also write colour, to see them.
- `aapush -1`: pushed SET_SURFACE_FORMAT (0x208) no longer sets the 2x/2x2 sample grid (the old, wrong shadows).
- `volc1y V`: the shadow volume draws get vertex constant c1.y = V (their program scales screen x y by it).
- `dumpvslo N` / `dumpvshi M`: the vertex shaders of the frame's draws N..M -> `agent/vs_<key>.hlsl` and
  `vs_<key>_c.txt` (the 192 constants, hardware order), one file per shader, at most 64 a run.
- `dumpvtx N`: pushed array draw N's stream formats and first 24 vertices (float streams) -> out.txt `vtx` lines.

## Trace lines (`trace NAME`)

One frame. Per pushed draw: `#N` + kind (`a` library draw from pushed arrays, `p` begin/end the title pushed,
`i` immediate mode), `{zc ze zw zfn se sfn ref msk ops(fail/zfail/pass) cull(enable/face/rs) ff cw be src/dst eq
at po(offset enable/slope/units)}`, stage textures `sN=data/format`, `cc` combiner count, `[rgb_in>rgb_out|a_in>a_out]`
per combiner stage. `D[...]` and `{...}<tex ...>` come from the library's DrawIndexedVertices; `CLEAR(flags rt)`,
`SRT(...)`, and `METHOD=VALUE` for watched pushed methods (surface, 0x17FC begin/end, 0x30C, 0x32C, 0x370...).

## Names in logs

- Guest addresses in stack logs, traps and memtrace lines carry the matched function name and source file
  (`x86_describe`, sdk/runtime/cpu/dispatch.cpp, from `X86FuncNames` that xbe_recomp emits with `names = ...`).
- `python tools/annotate_log.py <log> [generated/retail]` adds names to any 8-hex guest address in a log.
- `generated/retail/usm_names.h`: `SYM_<Class__method>` addresses for host overrides; `generated/retail/src/`
  holds the named functions in their original source files (NOTES.md, "Readable layout").

## What the city shadows are (2026-12-09)

Daytime building shadows are z-fail stencil shadow volumes from the sun, which moves with the game clock (so
two runs show different shadows): stencil cleared (Clear flag 2), a stencil-only pass that marks bit 0x80,
volumes drawn twice (cull CW with zfail INCR_WRAP, cull CCW with zfail DECR_WRAP, colour writes off), then a
begin/end quad pushed by the title (stencil >= 1, diffuse colour, alpha blend) darkens the marked pixels.
Then Clear(z|stencil). The P8 decals are grass, leaves, fences and grime, not shadows.

Around the volume draws the title pushes SET_SURFACE_FORMAT 0x2000 (anti-aliasing 2x2) and 0 after: the volume
program (vs_A954...) projects with the scene's 640x480 matrix, then halves screen x y (c1.y = 0.5); the hardware's
2x2 sample grid doubles them back. The interpreter ignored that field until 2026-12-09, so the volumes were drawn
half size toward the top-left corner and the shadows fell in the wrong places and at wrong angles
(PushedRenderState in d3d8.cpp now sets aa_x/aa_y from it; `aapush -1` shows the old picture).
