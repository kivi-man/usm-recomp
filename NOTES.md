# Ultimate Spider-Man (Xbox) static recompilation: bring-up notes

Built on the XboxXBE-Recomp SDK (`sdk/`, taken from the Spider-Man 2 recomp). Private: the xbe, the generated code
and dist/ come from your own disc and are never published.

## Status (2026-11-18)
- Windows exe builds (`tools/build-win.ps1`, add `-Configure` after adding source files) and reaches its first picture:
  the debug build's assert screen `Assertion failed [c:\usm\src\line_info.cpp:117]` over "LOADING", in
  `characterb_arena` (the level `data/game.ini` asks for).
- Update: that assert came from ceil(): its x87 control word at 0x5A0EFC had been rebuilt as 0; rebuild2.py now sets
  the C library's math block by hand. The game now runs in characterb_arena (Spider-Man, HUD, debug overlay, ~29 fps)
  and waits on "please reconnect the controller" when no pad is plugged in. A PS4 pad through SDL works (port 1).
- This disc holds only the character-viewer levels (packs/xbox/CHARACTERB_*.XBPACK, PK_CHARACTER_VIEWER/LINEUP):
  no CITY_ARENA pack, so game.ini's city_arena stops at "Couldn't find packfile for level 'CITY_ARENA'". The full
  game needs a retail disc's data with this build, or the retail xbe.
- Run folder: `dist/` (exe, `assets/default.xbe` = the repaired xbe, `assets/data/` = the disc's data folder).
- Logs: `dist/logs/usm_NNN.log` (full logs: the build uses `-UNDEBUG`). Crash dumps: `dist/CrashDumps/`;
  `tools/crashaddr.py <dmp> <host addr>` gives the exe RVA, then llvm-symbolizer with build/UltimateSpiderMan.pdb
  names the guest function (`sub_XXXXXXXX`).

## The disc's default_final.xbe is damaged
The disc ("Ultimate Spider-Man Xbox DEBUG.iso", an XISO) has default.xbe (game release build, XDK debug libraries),
default_debug.xbe and default_final.xbe (retail XDK libraries, the one the 5849 signatures match). In
default_final.xbe every byte from file offset 0x58C000 on is the start of default.xbe instead: the section digests
show .text/.rdata/libraries intact and .data (from VA 0x59CAA0), DOLBY and the title images lost.

`tools/rebuild2.py` rebuilds the lost tail into `assets/default_repaired.xbe` (original kept in `assets/original/`):
- DOLBY: Spider-Man 2's, which matches the header's SHA-1 exactly.
- .data tail: each word from Spider-Man 2 (same retail libraries, same engine) or from the disc's default.xbe (same
  game source), placed through code references matched in both (`tools/lost_sm2.txt`, `tools/lost_rel.txt` from
  lost.py); pointers in donor words are moved by finding the bytes they point to in USM.
- It is a reconstruction: the remaining assert may come from a wrong word. `logs/rebuild2.txt` lists what stayed
  unresolved (mostly small constants).

## Retail disc (second target, UltimateSpiderManRetail.exe)
- `assets/retail/default.xbe` from the US retail disc (a Redump image), linked
  2005-08-18, all section digests good. D3D8LTCG + XGRAPHCL: xbe_symbols finds 96 of 238 functions.
- `config/retail.toml`: [abi] maps proven from the LTCG bodies; D3D data globals found by code (comments);
  DSound/XAPI placed from the final xbe; D3DDevice_Reset = 0x404960. Hooks in `src/retail/hooks.cpp`.
- Run folder `dist-retail/` (retail exe, retail xbe, retail data/). State: boots, loads CITY_ARENA data and sound,
  but the screen stays black and it crashes after ~80 s. LTCG inlines most Direct3D calls into the game, which then
  writes raw NV2A push-buffer commands (`d3d: MakeRequestedSpace from 0040A05E` every frame); the SDK only parses
  push buffers in RunPushBuffer (draws), so these frames never reach the host renderer. Rendering needs a push-buffer
  interpreter for those commands (state methods, textures, vertex arrays, draws): a large job.
- Push-buffer work (2026-11-18): the retail build pushes mostly INLINE_ARRAY draws (0x1818, ~2.4M dwords in 30 s)
  between BEGIN_END, with VERTEX_DATA_ARRAY_FORMAT (0x1760..) per draw, program loads (0x0B00..) and combiner
  registers. `sdk/runtime/xdk/d3d8.cpp` (this project's SDK copy; the original is d3d8.cpp.orig) gained
  `WalkMethod` under `XBE_PUSH_INTERPRET` (retail target only): Walk hands it every pushed method; arrays, indices,
  inline vertices, program slots, constants and texture registers are drawn/kept as RunPushBuffer does, the rest goes
  to the simple states. Swap/Clear/draw counters log at warn level (info lines only reach the file on a flush).
  State: ~57 frames a second presented, 20000 pushed draws in 32 s (r0 FLOAT3, r1 D3DCOLOR, r2 FLOAT2 through the
  bound 4-instruction vertex program).
- Pictures (2026-11-18, second pass): legal screen, the three logo movies (XMV, YUY2 textures drawn as a screen
  space quad) and the title screen with LOADING and PRESS START now show. The fixes, all in this project's SDK copy:
  - Ordering: pushed draws were read only at Swap/MakeRequestedSpace, after the frame's SetPixelShader(0) /
    SetVertexShader(0) (0x309A0F), so they drew with the wrong state (movies white or off screen, flicker).
    `PendingWalk()` now reads the pending pushes first in every HLE state setter (XBE_PUSH_INTERPRET only).
  - A pushed draw with no pushed execution mode takes the device's own vertex shader (handle +0x798, object +0x794
    in this LTCG library), which inlined SetVertexShader calls change without the HLE.
  - LTCG folded D3D_InitDefaultState away: ApplyDefaultStates' fallback now sets the XDK 5849 defaults (table copied
    from the test xbe's 0x435BC8, same bytes in the retail one at 0x412C08) instead of leaving them zero.
  - gpu/d3d12.cpp (original kept as d3d12.cpp.orig): linear textures are hashed whole for the change check; the 64
    samples missed movie frames whose sampled bytes stayed black, so frames repeated.
  - Debug aid: `USM_SHOTS=first,step,count` saves the back buffer as logs/shot_N.bmp (only reliable once the frame's
    draws were read; PrintWindow on the window is what the player sees).
  - Pushed combiner registers are NOT used as a pixel shader: with the HLE the library thinks no pixel shader is set
    (device +0x784 stays 0), so what it pushes is a stale fixed function combiner.
- Gameplay (2026-11-18, third pass): Start, profile creation, loading, Chapter 1 "Powerless" and the Venom fight
  in the 3D world draw (logs/retail_gameplay.png). Fixes:
  - SetViewport(NULL) (the whole render target) crashed the HLE reading address 0.
  - The game pushes its vertex arrays (0x1720/0x1760) itself and then calls the library's DrawIndexedVertices /
    DrawVertices with no stream set (D3D_Streams stays empty): `PushedArrayDraw` draws those calls from the pushed
    arrays and the device's vertex shader.
- Textures (2026-11-18): P8 textures (leaves, the field, the text box) showed as noise: their palette comes only
  from SET_TEXTURE_PALETTE (0x1B20) pushes, which WalkMethod now turns into a stand in palette for the stage, as
  RunPushBuffer does. A palette push alone must not mark the stage's texture dirty: that rebuilt the stand in from
  stale pushed offset/format over the texture the game bound with SetTexture (most textures went black). The stand in texture header also no longer keeps a linear texture's size word for a swizzled one.
- Crash after a few minutes (2026-11-18): contiguous memory ran out (`contiguous allocation ... failed, 64512 KB in
  use`, then a null read). The game allocates through XPhysicalAlloc (0x340E79/0x340EBC, a fixed 26.5 MB heap plus
  textures) and frees through 0x2F5990 -> XPhysicalFree (0x340EF9), never called in the tutorial. The host's own
  buffers took 8.8 MB of the same 64 MB (a console's library takes ~4 MB). Now (kernel/memory.h, .orig kept):
  128 MB physical, the title's MmAllocateContiguousMemory(Ex) limited to the first 64 MB (kTitlePhysical), host
  buffers (frame buffers, scratch push, UP ring, GPU instance memory, DirectSound) via AllocContiguousHost above it.
  A 5 minute scripted session ran without the crash (title part ~55.7 MB, still growing slowly at each load:
  watch it in free roam). `USM_MEMTRACE=1` logs contiguous allocations/frees with callers; Swap logs the memory
  use every 300 frames.
- Daytime city shadows (2026-11-18): the palette fix below was for the P8 decals (grass, leaves, fences, grime):
  they used the last pushed palette (0x1B20), which the hardware gets only when it changes; the stage's palette now
  comes from the device's own palette slots (+0xF98, kept by the inlined SetPalette), the push only where the device
  has none. The building shadows themselves are not P8 decals (corrected 2026-12-09, see below).
- City shadows (2026-12-09): z-fail stencil shadow volumes from the sun, which moves with the game clock. The retail
  exe's inlined SetRenderState pushes DEPTH_TEST_ENABLE (0x30C), STENCIL_TEST_ENABLE (0x32C) and STENCIL_OP_FAIL
  (0x370) straight to the hardware; the interpreters kept them only as simple states while the backend keys on
  rs[ZEnable/StencilEnable/StencilFail], which only the HLE set: the volumes and the quad that darkens what they
  mark ran with stale enables. Both push walkers now update those render states (PushedRenderState, d3d8.cpp).
  The backend also honours SET_ZMIN_MAX_CONTROL's ZCLAMP_EN (DepthClipEnable off; the volumes push 1, no clamp).
  The real cause of the wrong shapes and angles: the title pushes SET_SURFACE_FORMAT 0x2000 (2x2 anti-aliasing)
  around the volume draws, and the volume program halves screen x y (c1.y 0.5) for that grid. The interpreter
  ignored the field, so the volumes were half size toward the top-left corner. PushedRenderState now sets
  aa_x/aa_y from pushed 0x208 (fixed 2026-12-09; shadows now hang off their casters). Debug state that the render
  thread must see goes before `textures` in gpu::State (render_thread.cpp StateRanges skips the rest of that
  block). Agent tools: AGENT.md (showvol, aapush, volc1y, dumpvs, dumpvtx, per-draw trace).
- Agent mode (2026-12-09): USM_AGENT=1 runs off-screen without focus or sound, driven by tools/agent.py; see
  AGENT.md. All later tests run that way so the user's screen and audio are left alone.
- `dist-test/` is my test run folder (exe copy, `assets` a junction to dist-retail's, a copy of the user's save in
  hdd/) so tests never touch the user's saves. USM_SKIP=zw0|add|alpha|f0B... leaves out groups of depth-less draws.
- Open: rain drops that stop short of the ground (the user said to leave it). The user also sees rain falling at a
  wrong angle; not checked yet whether rain uses the same 2x2 surface trick (needs a rainy run).
- Test aids (env, retail and test builds): `USM_PRESS="30:start,34:a"` presses pad buttons at seconds after the
  first poll (port 0 counts as connected); `USM_TRACE=N` logs frame N's target changes, clears and draws.
- Next: play further (free roam in the city), sound banks, keyboard/mouse.
- `logs/hang.dmp` (~830 MB) was written by comsvcs with an administrators-only ACL; delete it as administrator.
  `tools/minidump.py` + `tools/dump_threads.py` take and read a small stack dump instead.
- Tried (2026-11-18): the final (test disc) exe with the retail data (`dist-city/`). src/game/hooks.cpp accepts the
  older amalga/pack versions (0x11AC10, 0x11ADD0), the amalga directory reads fine, but the first packs' objects are
  laid out differently (src/game/debug_hooks.cpp logs "no class for key" with garbage keys at an unaligned object,
  then 0x39D1E0 reads through a null class). The pack format changed between v589 and v590: the city needs either a
  pack converter (format not yet understood) or the retail exe with a push-buffer interpreter.

## Readable layout from the symbol matching (2026-12-09)
Names come from the analysis project one folder up (`../tools`, `../decoded/retail`): PS2 STABS -> debug xbe ->
retail xbe matching (its README, "Faz 3"). `config/retail_names.tsv` is written by `../tools/recomp_names.py`.
- xbe_recomp `[xbe] names = "retail_names.tsv"` (sdk/tools/recomp/codegen_names.cpp, a usm-recomp addition; the
  recompiler's previous files are in backup_before_names/recomp). The generated code is the same, checked function
  by function (all 29,984 bodies identical apart from comments); only layout and comments change:
  - functions with a known source file go to `generated/retail/src/<original file>.cpp` (510 files, 5,439
    functions); the rest stay in `x86_recomp.N.cpp`. `named_sources.txt` lists the files for CMake
    (sdk/cmake/XbeRecomp.cmake): when the list changes, run xbe_recomp once and reconfigure.
  - each function starts with `// Class::method    debug build: 0x...`; instruction comments name the functions,
    globals, vtables and strings they refer to (`call 0x000C80F0    ; physical_interface::get_velocity()`).
  - `generated/retail/usm_names.h`: `#define SYM_<Class__method> <address>` for 3,148 high/medium confidence names,
    so host code can use GUEST(damage_morphs__select_which_morph) / GUEST_ORIG(...) (xdk/hle.h). The C++ rewrites
    start here: a host function named sub_XXXXXXXX replaces the recompiled one (weak symbol).
- Names are matches, not symbols: about 5-10% may be wrong; "(uncertain)" marks low confidence ones.
- The old build folder had been configured in an earlier copy of this tree (identical on 2026-11-18): kept as
  `build.oldpath`; `build` is a fresh configure of this folder. Tested in dist-test (its assets junction to
  dist-retail/assets remade): title, menu, Continue into the city, swinging, 160 s without errors, same frame rate.
  dist-retail still has the previous exe (same code).

## Config (config/game.toml) beyond xbe_symbols' output
D3D_Streams, D3D_FvfShader, XPP_GamepadType, XPP_MemoryUnitType, D3DDevice_Reset, XGetFilePhysicalSortKey and
several DirectSound/D3D wrappers, each placed by matching Spider-Man 2's code (comments say how).
Hooks: src/game/hooks.cpp (D3DDevice_Reset, XGetFilePhysicalSortKey, XInputGetCapabilities, OutputDebugStringA),
src/game/debug_hooks.cpp (logging only).

## Next
- The assert at line_info.cpp:117; game.ini's SCENE_NAME (a test level) and the sound banks it asks for
  (STREAMS_MUSIC.WBK etc. are not on this disc).
- Input (keyboard/mouse from SM2's kbm.cpp needs USM's addresses), then the Android layer.

## Android (2026-11-18)
- `android/` (Gradle, SDL3 template, package `com.usm.xbox`) and `gl/` (OpenGL ES 3.1/3.2 renderer) copied from the
  Spider-Man 2 tree, adapted: generated/retail, assets/retail/default.xbe's SHA-1, src/common + src/retail hooks,
  XBE_PUSH_INTERPRET=1, SDL3 source from the SM2 tree (no download), the SM2 camera_assist removed (a drag is the
  right stick directly). gl/gl_backend.cpp (.orig kept) has the same whole hash of linear textures as gpu/d3d12.cpp.
- APK: `dist-android/UltimateSpiderMan-Android.apk` (arm64-v8a + x86_64). Guide: docs/ANDROID.md (English) and docs/ANDROID.tr.md (Turkish).
  Build: `android\gradlew.bat assembleDebug -PABIS=arm64-v8a,x86_64` with JAVA_HOME pointing at a JDK 17 or 21.
- Tested on the x86_64 emulator (sdk_gphone64): movies, title, Chapter 1 and the tutorial fight draw right (frames
  dumped with USM_SHOTS). The emulator's screencap shows stale frames: use the dumps. `files/env.txt` (KEY=VALUE)
  sets the test env vars (USM_PRESS, USM_SHOTS) on the phone. In game the emulator runs ~3.4 fps (GL submit and
  per-draw buffer maps through the emulator's pipe); a real phone is untested.

## Game fonts (2026-12-09)
- Fonts are ngl bitmap fonts: a text table ("; font file", .FDF: per char atlas rect x/y/gw/gh, advance w, offset gx/gy) plus a DXT atlas (DDS), both in the GAME pack of amalga_xb.pak (pack table at 0x38, 80-byte entries: id, type, offset, size, name at +0x30).
- Four fonts, atlas offsets inside GAME: Digits 0x12DE00 (cell 51, 0-9 : .), Comic 0xA1680 (cell 24, 215 chars, main UI text), Buttons 0xCB000 (cell 29, pad icons on ASCII 32..62), Title 0xF0780 (cell 34, orange headline font). Char codes are cp1252.
- `tools/font_extract.py` writes extracted/fonts/: per-font atlas.png + font.fdf + glyph PNGs, and a traced colour TTF (COLR/CPAL). Game content: never share.
- Original typefaces: the xbe's font name list (near 0x46E59E) reads damnnoisykids, i_button_icons, badaboom, i_upupandaway, nglSysFont. The array at file 0x4B107C (font_index order): nglSysFont, i_upupandaway, badaboom, i_button_icons, damnnoisykids. Only Digits = Badaboom BB (Blambot) is confirmed by eye; today's Up Up And Away (Comicraft) does not look like the Comic UI atlas, and which name loads which FDF is not yet checked. nglSysFont is a debug font built into the xbe (FDF at xbe 0x49D872, cellheight 19): use it for a debug menu.

## Centre-screen box text flicker (2026-12-09)
- Tutorial/hint boxes (e.g. MINI-MAP!) showed the title but the body text and the button "OK" only in ~1 of 10 frames.
- The text quads are begin/end draws the title pushes after Clear(z|stencil). The COMPLEX_STATE setters
  (SetRenderState_StencilEnable and others, d3d8.cpp) changed g_state without PendingWalk() first, unlike every other
  state call, so a StencilEnable(TRUE) for later draws reached the text still waiting in the push buffer: stencil
  test on with ref 1 LEQUAL against a cleared stencil failed the text. Where the walk happened varied, hence flicker.
- Fix: PendingWalk() in COMPLEX_STATE. Verified in dist-test: OK and body text in 20 of 20 frames.

## Keyboard and mouse (2026-12-09, mouse camera 2026-12-10)
- core/input.cpp reads the keyboard into controller 1 (port 0) while a window of this process is in front
  (GetAsyncKeyState). Off in agent mode. Settings: keyboard_mouse (default true), mouse_sensitivity (percent).
- Map: WASD left stick, Space A, F B, Q X, E Y, right button RT, left button LT, B Back, Esc Start; extra for
  menus: Enter A, arrows d-pad. Venom uses the same buttons, so the same map covers him.
- The mouse is not a stick. Raw input (WM_INPUT) counts go to input::TakeMouseLook, which src/retail/camera.cpp
  reads in camera_mode_lookaround::frame_advance (0x000B2570): the counts rotate the camera po's position about the
  target (yaw about the po's up +0x18, pitch about normalize(facing +0x0C x up), as the stick's turn does it),
  0.0025 rad a count at 100%, pitch stopped about 20 degrees from straight up/down, invert options honoured.
  Mouse up looks up. Counts not taken for 250 ms are dropped (no jump when the camera mode comes back).
- Lookaround, with both stick axes idle and its owner's +0x1DC clear, calls the follow camera ([this+8]->vtbl+0x10),
  which placed the camera again and undid the turn. So while the mouse turns, game_axis::update (0x001031B0, this in
  esi) reports the lookaround's axes (+0x10, +0x40) as not idle (+0x2D = 0): the original then runs its own turn
  path (stick turn zero), collides, aims at the target and sets +0x1DC, as after a stick turn.
- Cursor: input::WindowMessage now runs before ImGui's handler (ImGui answered WM_SETCURSOR with the arrow, so the
  cursor never hid; NoMouseCursorChange set too). ClipCursor runs on the window thread (a 200 ms WM_TIMER, plus
  WM_ACTIVATE/SIZE/MOVE/DISPLAYCHANGE); from the game's thread it did not hold. Released when not in front.
- Fix (2026-12-10, "left/right turns go wild"): a real mouse's counts arrive in uneven lumps and some frames get
  none mid-turn; on those idle frames lookaround handed the camera to the follow camera, so it jumped back and forth
  (logged: the camera's distance pumped 3.2 <-> 4.0 and the yaw slid back between turns). Now a frame turns 60% of the
  pending counts (the rest follows), and the axis the mouse moves stays active for 250 ms after its last count; only
  that axis, as a stick pushed one way leaves the other idle. Compared with a right-stick turn on the same walk
  (agent knob camlog): the same smooth yaw and the same distance changes (the game's own collision pull-in).
- Fix 2 (2026-12-10, "the camera sways about Spider-Man"): the original turns about a centre between the target
  and the point the camera looks at, c = aim + (pos + facing*|aim-pos| - aim) * w (w at 0x00501728, 0.8 in free
  roam), and turns the facing (po+0x0C) with the position. The mouse turned only the position, about the target:
  the view slid up to 16 degrees off Spider-Man and the camera spiralled out (3.2 -> 4.9) while turning. Now the
  same centre and the facing turns too: aim off < 0.3 degrees standing, < 1.1 walking, distance steady (the stick:
  about 1-4 degrees).
- Agent mode: `mouse DX DY SECS` feeds TakeMouseLook; knobs `camlog 1` (camera and target position per
  lookaround frame) and `camhold -1` (the first version: no spreading, no hold). Tested in dist-test: turns right/left and up, stays after
  the mouse stops, walking afterwards follows as usual. Real mouse/keys need a run by the user.

## UI survey (2026-12-10)
- The comic UI font is VCJustinSays (identified by the user): a Virtual Calligraphy (Marvel's lettering studio) font
  modelled on Chris Eliopoulos's hand lettering, used in-house, not sold anywhere found. The game's comic atlas
  (GAME pack 0xA1680) is that font rendered at a 24 px cell for 640x480.
- Spacing bug in the disc's own FDF: every letter's ink overhangs its advance by 2-4 px except M (0): "GAM E",
  "CAM ERA", "RESUM E" on the console too. Fix: M's advance 13 -> about 15-16 (or kern from measured ink).
- Old-looking details seen in agent shots (title, load, pause, options, HUD): bitmap text and menu art made for 480p
  and scaled up; 4:3 layout; Xbox wording and pad icons only ("don't turn off your Xbox console", A/B/start
  prompts); a "LOAD SUCCESSFUL" box to confirm; options only two audio sliders, vibration, invert, a controller
  picture; a thin red vertical line on the Treyarch logo screen (x about 222, unchecked whether it is a bug).
- Full pass (2026-12-10, agent shots of every screen reachable from boot and the pause menu): boot "LOADING..." in
  a tiny system font; legal page; title with LOADING bar and PRESS START; profile menu (Continue / Create New
  Profile / Load Saved Game / Game Credits); LOAD SUCCESSFUL box; pause (City Goals, Save Game, Load Game, Options,
  Message Log, Unlockables, Game Credits, Exit Game); City Goals; Save Game (3 slots, date as "00 000 0000"
  when empty); Message Log; Options; Controller - Spider-Man (an Xbox pad drawing with labels); Unlockables
  (characters, "?" boxes); exit confirm (OKAY! / NO WAY!); overhead map; HUD (health bar, mini-map); tutorial
  boxes (MINI-MAP!).
  Old-looking, roughly by how much it shows:
  1. Everything is 640x480 art and bitmap text scaled up: soft, jagged edges on the comic font, blurry menu
     panels, logo and HUD; the font atlas is 24 px cells.
  2. 4:3 layout: menus, pause portrait panels and HUD stay in a 4:3 box (sides empty on 16:9).
  3. Console-only wording and icons: A/B/X/Y and Xbox pad glyphs in every prompt bar, "please don't turn off
     your Xbox console", a pad drawing as the only controls screen, no keyboard/mouse keys shown anywhere.
  4. Options are one small page: two audio sliders, vibration, two inverts, controller "view". No video,
     display, language, subtitles, key binding, mouse or accessibility settings.
  5. Save system of its time: 3 fixed slots, "EMPTY NAME 00 000 0000 - 00:00:00", LOAD SUCCESSFUL / OK boxes
     to confirm, no autosave indicator.
  6. Typography: all caps comic font everywhere (lists and long text included), M spacing bug ("GAM E",
     "RESUM E"), uneven kerning, tiny text in the controller screen and message log; the boot "LOADING..." is a
     plain debug-like system font.
  7. Static, framed panels: speed-line backgrounds, thick red bars, drop shadows, no transitions or hover
     states; selection is a red slanted bar only.
  8. Mini-map and overhead map: low-res green blocks, large frame, map legend behind a button; distance in
     a red arrow tag.
  9. Tutorial boxes (MINI-MAP!) stop the game and need A; text hard-wrapped.
  10. Exit confirm "OKAY! / NO WAY!" and other jokey two-choice boxes without saying what is lost exactly.

## Why loading is slow (2026-12-10)
- Measured with an agent boot pressing start/a every 0.5 s and a shot a second: legal text 0-3 s, logos 4-5 s,
  front-end "LOADING..." 6-13 s, PRESS START 14 s, "Loading game progress" 15-24 s, Continue/"Load successful"
  25-30 s, city load 31-32 s (only ~2 s), playable ~33 s.
- File reads are not throttled (kernel/files.cpp reads straight from the SSD). The game paces its loading by frames:
  FILETRACE=UDATA shows the save read 512 bytes a frame (98 reads, one per 34 ms, 3.3 s for 3 x 32 KB). One guest
  thread sits at 100% of a core the whole time (menus too), so it waits by spinning; not the cause.
- Test: USM_TIMESCALE=4 (new test aid in app/main.cpp, sets kernel::g_time_scale) with fps_cap 60, so frames ran
  about 2x: front-end loading ~5-6 s, save load ~4 s, playable at ~17 s instead of ~33 s. Loading follows the guest
  clock and frame rate, not disk or CPU. Fix idea: run the clock fast and the frame rate uncapped only while a
  loading screen is up (needs a reliable "loading" signal from the game).
- Root cause (found the same day; the clock idea is dropped): two console-era waits that cost nothing on an Xbox.
  1. Packs: NFL's thread (retail 0x0032D950) does Sleep(30) after each poll while a driver is busy, and a read's
     completion routine only runs at the next poll (SleepEx(0, TRUE) in 0x0032EE20). One 128 KB read per 30 ms =
     ~4 MB/s, about the DVD drive's speed. Seen with USM_LOADTRACE: start, done 31 ms later, next start.
  2. Save: the memory unit's update (0x00340B50, once a frame) runs its step [0x004FD168] once; the read step
     0x00340640 takes the last 512-byte overlapped read and starts the next: one 512 bytes a frame.
  Fix (src/retail/io_pacing.cpp): that Sleep(30) sleeps 1 ms; the read step runs again in the same frame while it
  says "again" (8 ms budget). Writes keep the original pace. Measured: the pack reads at start take ~1-2 s instead
  of ~10 s, the save 40 ms instead of 3.3 s; front-end LOADING ~3 s instead of ~8 s, "Loading game progress" ~1 s
  instead of ~10 s, in the city at ~24 s instead of ~33 s (agent boot with presses every 0.5 s).
- Boot after that (src/retail/intro.cpp, setting `skip_intro_movies`, default true):
  - The legal text screen (~2 s) is the first real load (the "legalscreen" partition); left as is.
  - The Marvel, Activision and Treyarch logo movies (~11 s unskipped; on the console A/start skips all three
    after 0.5 s) are not played: FrontEndMenuSystem's boot calls of load_and_play_movie (0x001C54E0, from
    0x001CAD62/7A/92) return "skipped" at once. Attract, cut scene and unlockable movies are untouched.
  - The title's LOADING bar (main_menu_start::Update 0x001EA960) waits for g_game+0x4D, set by
    terrain::start_streaming's callback (0x0013B860) when the city behind the menu is ready, then grows 0.02 a
    frame to 0.99 (up to ~1.7 s of animation). With the setting on it is full the frame the game is loaded.
  - The ~3 s before the flag is the game's own work: no file reads then, and the guest clock x3 (USM_TIMESCALE)
    ends it at the same moment, so it is CPU, not time or frames. Not shortened.
  - Measured: PRESS START at ~8 s (was ~14 s), in the city at ~22 s (was ~33 s before any loading fix).

## Settings menu and widescreen UI (2026-12-10)

- Settings menu: F1 on the keyboard, Back+Start on a pad (sdk/runtime/app/menu.cpp, ImGui). Pages: Display (mode,
  resolution, V-Sync, frame cap), Graphics (render scale 50-200 %, anisotropic, UI layout), Audio (volume,
  mute in background), Controls (keyboard and mouse, sensitivity, invert X/Y, key bindings), Language (the game's
  language, at the next start), Game (kGame.options with labels). Saved to settings.toml when it closes; the game
  gets no input while it is open. New settings.toml keys: `invert_mouse_x`, `invert_mouse_y`, `volume`,
  `mute_in_background`, `language`, `ui_layout`, and a `[keys]` table (action = key name, "" unbound).
- Volume: a gain on the mixed output in sdk/runtime/audio/xaudio2.cpp, eased per buffer.
- Widescreen UI (src/retail/wide_ui.cpp): the game lays its 2D on a 640x480 grid whatever the TV, so on 16:9 it was
  a third too wide. nglListAddQuad (0x00307AE0) and nglListAddString (0x00307070) get x narrowed by 3/4. In play
  (advance_state_running 0x00102220 this frame) a piece whose middle is in the left third keeps its distance from
  the left edge, right third from the right edge, else from the middle; in menus (paused, load_level, legal)
  everything about the middle. Pieces 600 wide or more (backdrops, fades, the big map) stay stretched. String
  widths come from nglGetStringDimensions (0x00306CF0) called from the hook. The mini-map's map is a 3D scene with
  its own viewport (fe_mini_map_widget, 0x001CDF30) and still lands inside its moved frame.
- PanelAnimObject::SetWidescreenAlign (0x001BBE10) sets flags 0x40/0x80 at +0x10 that no retail code reads: the
  console's own left/right anchoring was never finished.

## Settings menu in the game's look (2026-12-11)

- The menu draws with the game's own fonts, read at start from the player's amalga_xb.pak (GAME pack, see "Game
  fonts"): src/common/menu_skin.cpp decodes the FDF tables and DXT3 atlases and hands them to the runtime through
  GameInfo::menu_skin; sdk/runtime/app/menu.cpp puts each letter in ImGui's atlas and colours the grey letters with
  the game's orange (yellow when chosen) top-to-bottom gradient. Without the pak it falls back to Segoe UI.
- The game's comic font has no Turkish letters and its Ç and Ü entries are blank or missing: İ Ç Ş Ğ Ü (and the
  lower-case ones) are composed when the menu starts from I C S G U plus the dot of '.', the tail of ',' or a small
  'u' as the breve. Menu text is upper case the Turkish way (i -> İ), as the game writes its menus.
- M's advance in the disc's table is 3 px too wide for its ink ("GAM E" on the console); the menu takes 3 off.
- Look: slanted red bars, a white-framed speed-line panel, the heading on a red banner, the prompt bar with the
  game's button pictures (A 34, B 37, X 35, Y 36, start 45, back 49, d-pad left-right 46, up-down 47, L 38, R 33 in
  the button font), key caps instead while the keyboard or mouse was used last.
- Navigation: d-pad/stick, A, B/Start, LT/RT pages; arrows, Enter, Tab, Esc; mouse. Controller presses reach it
  through input::MenuButtons (the polled pads before the game's are cleared for the menu).
- The pause menu's OPTIONS (pause_menu_root::OnCross 0x001D52F0, chosen line [this+0xB0] == 3) opens this menu
  (src/retail/pause_settings.cpp); its "game sound, music and vibration" line closes it, lets the next OPTIONS
  through to the game's own page and presses A for the player (input::PressConfirm).

## The mouse in the game's own menus (2026-12-11)

- src/retail/menu_mouse.cpp; the pointer, clicks and injected presses in sdk/runtime/core/input.cpp
  (input::TakePointer, SetPointerMode, InjectPress). The game has no pointer, so the mouse drives the controller:
  pointing at a line walks the highlight there with d-pad presses, a click presses A once it is there, a prompt
  (A SELECT, B BACK, start RESUME...) presses its button, right click B, the wheel up/down.
- What is on screen: the strings and quads of the frame out of play, from the nglListAddString/nglListAddQuad hooks in
  wide_ui.cpp (after the 16:9 placing). Every menu colours its lines the same: 0xE6D03F (and 1.2x-1.25x) the
  highlighted one, 0xC87238 the others, 0x808080 the ones that cannot be picked; titles and help 0xC8C8C8.
  Rows by height: one colour is one line (label + value, save name + date), yellow and orange together a row of
  choices (OKAY!/NO WAY!). Prompts: a one-character string in the button font ('"' A, '%' B, '#' X, '$' Y, '-'
  start, '1' back, '&' L, '!' R, '.' and '/' the d-pad pictures) and the word next to it.
- Safety: each press waits for the highlight to move; one that moves nothing (a dialog over the menu) ends the walk
  with no A, so a click never confirms a line other than the one clicked.
- Options pages with ADJUST (the game's audio levels, vibration, camera inversion): a click right of a label presses
  left or right of the value's middle, held repeats (0.45 s, then 0.12 s).
- CREATE NEW PROFILE: the name's letters are 0xC8C8C8 with the chosen one at scale 2.0 against 1.5: a row of choices
  where a click only moves (A would accept the name), the wheel changes the letter.
- Unlockables pages: a column of icons turning like a wheel, the chosen one always second from the top
  (unlockables_menu index [this+0xF4]; the costume, cover, landmark pages redraw in place instead of moving their
  quads). Found as five or more same-size quads at one left edge; a click on place N presses N-2 times, each once
  the column shows other pictures (a hash of the quads' texture coordinates and +0x50..+0x60, where +0x60 tells the
  icons apart), then A.
- The quad passed to nglListAddQuad: 4 corners of 0x14 bytes (x, y, u, v, colour), texture and material at +0x50
  to +0x60 (0x64 bytes, debug 0x00FDF5B0).
- nglGetStringDimensions (0x00306CF0) writes whole pixels (FEText::GetWidth reads them with fild); wide_ui read them
  as floats before, so string widths were always 0 (the in-play anchoring went by x alone).
- Title: main_menu_start::Update (0x001EA960, hooked in intro.cpp) this frame and no lines: a click is start.
- Out of play the arrow shows once the mouse moves (hidden again by a key or a controller) and the mouse buttons are
  no controller buttons; after the menu they stay off for the game until let go (no web attack from the click that
  resumed). The grid point comes from the window's client point through BlitFrame's picture rectangle (16:9 or 4:3).
- EXIT GAME (pause menu) reboots into D:\default.xbe. ImageExe mapped it to GameInfo::images' "UltimateSpiderMan",
  the debug build's executable, so the retail build closed (dist-test) or started an old build (dist-retail has a
  UltimateSpiderMan.exe of 18 Nov). sdk/runtime/kernel/boot.cpp: the running image's own name relaunches this
  executable.
- The settings menu takes the mouse's clicks only once it has been open 0.35 s and every mouse button is up
  (sdk/runtime/app/menu.cpp, g_clicks_off): a second click on the pause menu's OPTIONS once turned "Klavye ve fare"
  off in the menu that opened under the pointer, and the keyboard and mouse were gone.

## Widescreen UI: backdrops, meshes, the mini-map (2026-12-11)

- In the Wide and Centered layouts the menus' backdrops came apart: a backdrop is several quads, those 600 wide or
  more stayed stretched and the rest were narrowed about the middle, so seams and gaps showed (the pause menu's
  white side panels left the city showing at the sides). Out of play, a quad 40 or wider reaching a side of the grid
  now keeps that side on the screen's side (src/retail/wide_ui.cpp).
- The health bar's frame and the mini-map's frame are no quads: PanelMeshSection::Draw (0x001BC7B0) draws them with
  nglListAddMesh (0x002F9950), the matrix a move on the 640x480 grid (bar 49.5,81.5 and 92.5,81.5; mini-map
  511.5,379.5). They stayed where the console puts them, so in Centered the bar's fill and head left the frame and
  in Wide the fill was short of it. Their x column is narrowed and the position placed as the quads'.
- The mini-map's map: fe_mini_map_widget (0x001CDF30) sets nglSetViewport (0x00301550, floats x0 y0 x1 y1:
  458 336 568 426) for its own scene; the viewport is placed the same so the map stays in its frame.

## Busy waits: why phones got hot (2026-12-11)

- The game paces its frames by spinning: app::tick (0x0017D3C0) calls GetTickCount (0x00341008, reads KeTickCount)
  in two loops, 0x0017D442..0x0017D4B2 (the least time a frame, [0x0050784C]) and 0x0017D5A8..0x0017D5D3, until the
  time is up. Sampling the PC game thread in the city: 41 of 60 samples sat in app::tick itself. The hook in
  src/retail/frame_wait.cpp sleeps 0.5 ms on a read from those return addresses that follows another within 4 ms
  (the loop going round). Game thread: PC 99% -> 18%, phone 100% -> ~48%, frame rate unchanged (~29.4 fps).
- Android main loop: SDL_WaitEventTimeout(…, 100) never blocked on Android (0 voluntary context switches, 100% CPU
  with no events). It now polls and sleeps 4 ms when there was nothing: ~4%.
- Phone measurements: `top -H`, and voluntary_ctxt_switches from /proc/<pid>/task/*/status via run-as.
- Frames are paced to 30 a second on both hosts (app::Pace in sdk/runtime/app/main.cpp and android/src/app.cpp):
  the game's logic runs 30, so more was only redrawing. The "Kare hızı sınırı" menu choice is gone; fps_cap stays
  in settings.toml, unused. Phone render thread ~44% -> ~30%.

## Menu language (2026-12-11)

- The settings menu is written in English; `menu_language = 1` in settings.toml (Language page, "Menu language")
  shows it in Turkish. `T()` in sdk/runtime/app/menu.cpp looks each English string up in its Turkish table and
  `Upper()` uses the Turkish i -> İ only then. A new menu string needs its Turkish entry in that table.

## Crash after the Wolverine cut scene (2026-12-12)

- The same crash three times (2026-12-10, 11, 12; identical registers): Venom chapter, when the V02_WOLVERINE cut
  scene ends and its actors are destroyed. actor::common_destruct -> mesh_buffers::end_buffering -> nglDestroyMesh
  (0x002FB130) -> the mesh section destructor 0x003547A0 -> tlMemFree([section+0x44]) with 0x000000FF ->
  RtlFreeHeap (0x00347A2D) reads guest 0xF4.
- section+0x44..0x4C is the section's vertex data {data, size, resource}: tlMemAlloc'd by 0x002F0A20, or copied
  from the shared pool at 0x0051FDC0 when the mesh has flag 0x40000. The crash dumps hold no guest memory, so what
  wrote 0xFF is not known yet.
- The first guard (in the section destructor) never fired: the pointer at +0x44 is fine. __builtin_delete
  (0x00349B89) frees vec_delete([(p & ~3) - 4]), the heap block its operator new left in the word before the object,
  and that word is 0x000000FF: something writes just before the section's vertex data.
- src/retail/mesh_free_guard.cpp now hooks __builtin_delete: a nonzero word below 64 KB there is not freed (the object
  leaks) and "delete ... not freed" logs the 16 words around it. A zero word is left to vec_delete, a no-op as on
  the console (one comes at boot, 0x83C00000).

## Button pictures by device (2026-12-22)
- The game writes buttons as characters of its font i_button_icons (cell 29, characters 32..62). A string's node
  renders at 0x00311400 (nglStringNode vtable 0x004427B8) with the font's nglTexture (+0x24) and texture coordinates
  (+0x4C). src/retail/button_pictures.cpp points both at an atlas made here (1024x512 A8R8G8B8, three times as fine)
  for the call and puts them back: no text moves, nothing of the game's is changed.
- The pictures are drawn from shapes in sdk/runtime/core/button_art.cpp: PlayStation and keyboard/mouse (from the key
  bindings, redrawn when one changes). The Xbox set is the game's own. White is L1, black R1, as input.cpp maps them.
- input::ActiveDevice: the device used last (SDL_GetRealGamepadType tells PlayStation pads); before any press, a
  controller plugged in counts. Setting `button_pictures` (0 automatic, 1 Xbox, 2 PlayStation, 3 keyboard and mouse)
  is for pads that Steam Input or DS4Windows presents as Xbox ones. Android: the touch controls count as Xbox.
- Not covered: pictures of a controller that are images, not text (the game's controller page).
