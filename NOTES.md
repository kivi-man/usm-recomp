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
- Map: WASD left stick, Space A, F B, Q X, E Y, right button RT, left button LT, M Back (map), Esc Start; extra for
  menus: Enter A, arrows d-pad. Venom uses the same buttons, so the same map covers him.
- Tab (kKeyGoals): the pause menu's CITY GOALS and back to play, src/retail/goals_key.cpp walks there with the controller's
  own presses. In a mission the game greys that line, so Tab only opens and closes the pause menu; not in cut scenes.
- The mouse is not a stick. Raw input (WM_INPUT) counts go to input::TakeMouseLook, which src/retail/camera.cpp
  reads in camera_mode_lookaround::frame_advance (0x000B2570): the counts rotate the camera po's position about the
  target (yaw about the po's up +0x18, pitch about normalize(facing +0x0C x up), as the stick's turn does it),
  0.0025 rad a count at 100%, pitch stopped about 20 degrees from straight up/down. Only the mouse's own
  invert settings count: the game's (+0x3D4, +0x3D5) come back with the save and are the stick's.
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
- Fix 3 (2026-12-27, "turned into a wall the camera comes closer, turned away it stays there"): camera_mode_precollide::frame_advance
  (0x000B1920, around the other modes) shortens the distance, the next turn starts from that place, and only the follow camera
  ever placed it farther out again. The console's stick has it too (measured), so the cure serves both. `Reach` in camera.cpp,
  before the original's frame: the wanted distance is what the follow camera last left before any wall (unknown after a jump, a
  new target or mode: the distance now, or that camera's least one, target +0x1C, never over +0x20). It goes out by a critically damped
  spring (95% in 0.4 s at every rate) and gives back the angle up or down the walls took. Each step is first asked of
  the original's own three checks (0x000AEC10 twice, 0x000AEDE0): without the last two it shook by 10 cm when turned on against a wall.
  Standing with the mouse still, the lookaround's axes count as moved until it is out, so the floor limit holds too.
  Measured (final camera to the player, m), wall at 32 1.2 64: before 3.55, wall 2.65, away 2.65; now 3.55, 2.54, 3.56. Corner at
  29 1.2 59.5: before 3.55, 1.25, 1.25; now 3.55, 1.23, 3.52. Same at 30 and 60 fps. Basement and photo mode as before.
  Not changed: turned hard against a wall, the camera can stop there until it is turned back (precollide's check from its last place).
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
  GameInfo::menu_skin (from the ui_4k pack where it is there, 2 or 4 times as fine: BitmapFont::fine);
  sdk/runtime/app/menu.cpp puts each letter in ImGui's atlas and colours the grey letters with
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
- The pause menu's OPTIONS is the game's own page with these settings in it: see "The game's options page".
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
- Presses go to the menu itself (2026-12-25): the hook of FEMenuSystem::UpdateButtonPresses (0x001C4540) calls its
  OnButtonPress (vtable +0x34: button, controller) and the release (+0x38; without it the pause menu goes on repeating),
  so the highlight is on the line pointed at in the next frame drawn (~28 ms) instead of 0.1 s and more a line. Its own
  handling, one event a frame, goes on past a release. Where no such system runs, presses go through the controller.
- Safety: each move waits for the highlight to move; one that moves nothing (a dialog over the menu) ends the walk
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

- One widget, one place (2026-12-25): the message box at the bottom left (fe_mission_text, panel text_box_small, 47..433)
  came apart in Wide: its frame is a mesh whose origin is its right end (440: right), its fill in the middle, its spider
  and text on the left. USM_WIDGET in wide_ui.cpp gives all pieces drawn by a widget's Draw one place: message left,
  race, chase, timer and dialog middle, fe_track_and_field right (beside the mini-map).
- The maps' points (2026-12-28): on 16:9 every point of both maps lay off its place, in Wide and Centered (not in Stretched
  or on 4:3): our placing, not the game's. Mini-map: fe_mini_map_dot::Update (0x001CC650) projects a point with
  nglProjectPoint (0x00302790) in the map's scene, whose viewport we had already placed, holds it inside the console's
  rectangle (458..568) and draws a quad, which was placed again. Now the projected x goes back to the console's grid there.
  Big map: zoom_map_ui::Draw (0x001E8770) and IGOZoomOutMap::Draw (0x001CB6B0) lay the icons where the city is in the
  stretched picture; they were drawn in to the middle by up to a quarter. Now an icon's middle stays and only its shape is
  narrowed, while the panel (PanelFile::Draw 0x001BE900) goes with the menus. The panel's slanted comic gutters stay as
  the console draws them: moved corner by corner they no longer met. Agent knob `mapsync -1`: the points as before.
  The marks over people in play had the same fault: threat_assessment_meters ("!", 0x001D09E0, their point from
  0x001CEFB0), targeting_reticle::draw (0x001E50E0) and thug_health::draw (0x001D4340). They keep the projected x and only
  their shape is narrowed, a mark of several pieces about its one point. Seen right in Wide and Centered: "!" and the
  reticle; not seen: thug_health's bars, the red cross over the injured. 0x001BE7F0 and 0x001C3520 (a panel's quad and
  text at a world point) were never called in a fight in the city and are left alone.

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

## More than 30 frames a second: what it takes (2026-12-25)

- The logic is not tied to 30: app::tick (0x0017D3C0) measures the last frame (GetTickCount, at most 0.067 s) and hands
  the seconds to game::frame_advance and on to every frame_advance(dt). The 30 is only the wait at 0x0017D5A8 (on while
  [[0x51812C]+0x1B4] is set) and our app::Pace. This corrects "the game's logic runs 30" above.
- Measured with knob `fps` at 30, 60 and 120: running 18.0-18.6 m in 2.4 s at each; falling, the same acceleration;
  a jump 5.02, 5.27, 5.39 m high (Euler steps). No exceptions. 120 held at 1080p.
- Done the same day: settings `frame_rate` 30 (default), 60, 120, 0 for as many as there can be (240 at most). The old
  key `fps_cap` did nothing and many files hold 60 there, so it is not read. Only pictures of the game's own loop go
  faster (app::g_game_frame): movies and loading screens count on 30. src/retail/frame_wait.cpp:
  - the step is worked out from the host's clock and evened out (sum of steps = real time, checked at 30/60/120/240);
  - the slowdown after a heavy blow counted five frames ([0x0050760C], set at 0x0023FF28): each is held 1/30 s;
  - spiderman_camera took 1/30 s for its target's last move (0x000B55C6): now the frame's own time.
- The mouse camera spreads its counts by time (camera.cpp); a walk is learnt only at 30 (crowd.cpp).
- Harmless: the other 1/30s are starting values, lengths given in frames (animations, lip sync), fixed ticks of their
  own (particles, aeps_pfx) or least steps. Pendulums and pushes take the time. A search for counters that go down a
  frame at a time found no other.
- Turns without a picture (fixed 2026-12-25): while a mission loads, mission_manager draws its panel 4 times a second
  (0x00188960) and app::tick goes round without a Swap in between. The hook took the game's 1/30 s wait away at other rates
  and left waiting to app::Pace, which only a Swap reaches: some 200 turns a second. The first mission then stayed in LOADING
  after its comic cut scene; about every 41 s the game loaded the whole level anew, for ever. Now a turn that has not been
  through Pace keeps the game's own wait (app::g_paced). What in the mission cannot bear the short turns was not found.
  Checked: 60 (twice), 120 and no limit go on to the ESCAPE box; knob `freeturns 1` brings the hang back.
- Checked at 60: the first mission up to its comic cut scene (Venom, the beacon), swinging (28-30 m/s at the
  bottom, as at 30), the mouse camera (same turn at 30, 60, 120), people 1.55 m/s at each. Not checked: races, driving,
  later bosses, lip sync by ear, Android (it stays at 30; not rebuilt).

## Menu language (2026-12-11)

- The settings menu is written in English; `menu_language = 1` in settings.toml (Language page, "Menu language")
  shows it in Turkish. `T()` in sdk/runtime/app/menu.cpp looks each English string up in its Turkish table and
  `Upper()` uses the Turkish i -> İ only then. A new menu string needs its Turkish entry in that table.

## The game in Turkish (2026-12-26)
- The game's words are one table of 812 lines (pak offset 0x107C60A4: {offsets at 0x10, 812, text at 0xCC0}); 0x001C7B80
  makes the offsets addresses, g_game_ptr +0x7C holds it. src/retail/game_texts.cpp points them at the lines of
  assets/texts_tr.tsv when `language = 100` (app::kTurkish; Language page, shown when the file is there). The console
  language stays English. Switching while playing works line by line as menus are made anew; a restart does it all.
- Line 425, "GAME PROGRESS", is the name of the save's folder: translated, the game finds no saves and offers a new
  profile. The code never changes it.
- Letters: Ç Ş Ğ İ sit at 0xC7 0xCA 0xD0 0xCF, empty in both fonts. nglParseFDF's hook copies the plain letter there; the
  mark (a piece of another letter's picture) is a second pass of the string with a glyph table empty but for the marks
  (called from button_pictures.cpp, which has the Render hook). The atlas is untouched, so ui_4k's is still used.
- The heading font (cell 34) is Damn Noisy Kids (Blambot), not Badaboom, which is only the big digits (compared by eye
  and by fit: em 28.77 px, no slant added, black to 2.1 px, white to 5.85, gradient by the line's row). With
  assets/fonts/title.ttf src/retail/title_font.cpp draws it from the file at 3 to 7 times the size, by the screen's; any
  TrueType font works, each letter squeezed into the game's cell. The file there is the version with Turkish letters
  from fonttr.com (25,440 bytes): free for personal use only, so never in the repository. No file, a broken one or a
  character it lacks: the disc's font and the marks above. Not on Android (no stb_truetype there), nor the F1 menu.
- extracted/texts/: game_texts.tsv (English), tr1.txt and tr2.txt (Turkish, "number|text"); tools/texts_tr.py checks them
  (buttons, values, breaks, letters) and writes the file. All of it is game content or made from it: never publish.
- Long texts: the message boxes scroll by themselves. Not in Turkish: speech, films, pictures (signs, CHAPTER cards), credits.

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

- Probable cause, found 2026-12-27: the next section. A write combined block handed to __builtin_delete has whatever lies before it for
  its "heap block word". Not replayed; the guard stays.

## Memory full in the cut scenes (2026-12-27)

- Twice the same crash after 6 to 8 minutes of story: the title's 64 MB of contiguous memory full, then a null read in morph_slider_anim::Render.
- **Cause**: ours, in the kernel. The game's free (0x001619F0) asks MmQueryAddressProtect: PAGE_WRITECOMBINE (0x400) goes to XPhysicalFree,
  the rest to operator delete. Ours always answered 4, so no block the game asked for with 0x404 ever came back: the vertex data of the
  mesh copies made for each talking or acting face (mesh_buffers::start_buffering), 2.4 MB for each film, 4 MB at the start.
- **Fix**: contiguous memory remembers its protection (kernel/memory.cpp, MmAllocateContiguousMemoryEx, MmSetAddressProtect) and the query
  gives it. Knob `oldprotect 1`: the old answer. `USM_MEMTRACE=1` shows the pairs.
- Since blocks now really come back, XPhysicalFree first waits until the render thread has read what was drawn (src/retail/gpu_idle.cpp). Not
  in BlockUntilIdle, where the console waits: the game calls that twice a frame.
- Measured, new game to after "Three Months Later", 60 fps: old 58,092 -> 62,764 KB (261 blocks taken, 1 given back); new 55,692 -> 56,396 in
  the scenes -> 55,692 (262 taken, 79 given back). The same with the scenes skipped.
- The test: `python tools/agent_scripts/cut_scene_memory.py DIR 125 USM_MEMTRACE=1`. Old exe: `backup_before_agent/UltimateSpiderManRetail_before_cutscene_leak.exe`.
- Not checked: the whole story, the Wolverine scene, Android (same kernel code, not rebuilt).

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

## 4K interface pictures (2026-12-24)
- amalga_xb.pak: the pack offsets in the table at 0x38 count from the header's dword at 0x18 (0xC000). (The font
  atlas places above count from the uncorrected offset, 0xC000 lower than the pack's data.)
- The 2D pictures: packs GAME (HUD, fonts, menus), SPIDERMANLOGO (title), TS_* (loading covers), UNLOCKABLES*, the
  car combat panels, one 64x64 mini-map tile in each city block's pack, and comic words, boss portraits and medals in
  the story packs (picked by eye: EXTRA in tools/ui_upscale.py).
- "DDSM" in a pack: one 8 bit picture with several palettes. The DDS-like header (128 bytes), count (u16), "DDSMP", 32
  bytes a name, then at the next 0x80 boundary the palettes (RGBA, 1 KB each) and the picture. GAME's is the ray panel
  behind the pause menus and message boxes: i_gradient_completed, _failed, _hints, _reward, _text.
- tools/ui_upscale.py extracts them (935), runs Upscayl's upscayl-bin (digital-art-4x) twice for 8 times the size and
  packs BC7 with mip levels (tools/bc7pack.cpp) into assets/ui_4k. Colour is spread under transparent pixels and alpha
  upscaled as a picture of its own; a 16 pixel replicated border keeps the pieces of a backdrop meeting.
- At run time sdk/runtime/gpu/ui_pack.cpp hashes level 0 of textures of the pack's sizes when their bytes change;
  d3d12.cpp draws the pack's picture in place of the game's (Tex::fine), with linear filtering over its mip levels.
  Setting `ui_4k` (Graphics page, shown when there is a pack). Windows only: the GL renderer does not read the pack.
- assets/ui_4k_tr: taken before ui_4k while the language is Turkish (ui_pack.cpp Turkish()). 75 comic covers of the
  unlockables page (Ultimate Spider-Man 1-75) from the player's own Turkish comics, made by tools/ui_covers.py; the
  four others (1 white, 1 DF, second 2, 54 special) stay the game's. The translators' logo is taken off each
  (extracted/covers_tr: logo.py finds it, wipe2.py fills from the game's own cover, retouch.py mends 25 by hand). Never share it. Not yet seen in play (knob `allcovers`).
- The pack is game content: never share or publish it.

## 2K textures (2026-12-24)
- tools/tex_upscale.py upscales every other texture of the pack (3497; 8x, those 512 wide 4x, so at most 2048) into
  assets/tex_2k (4.7 GB), in resumable batches. Tileable axes are padded by wrapping, the others by repeating the edge.
- extracted/tex/skip.txt: textures left as the game's (`index` leaves them out): tiny signs whose text garbled,
  soft gradients that got hard edges (water, tail lights, reflections), noise that washed out (ivy, carpet, soil).
  Also e2bde99bb8d5292b, the mask that cuts the sea out under the land: its shader reads the colour, and the upscaler
  fills the colour under clear pixels from their neighbours, so streams of sea ran through streets and over the horizon.
  A texture used as a mask by its colour must stay the game's.
- The game's lower mip levels are redrawn by hand, simpler (bricks without lines). Ours are plain reductions of the
  large picture, so far walls show more brick than on the console.
- ui_pack.cpp reads files on threads of its own; d3d12.cpp shows the game's texture until TakeWorldTexture has the large one
  (at most 12 MB a frame) and stops loading when video memory is nearly full (CheckVideoMemory).
  Setting `tex_2k` (Graphics page, shown when there is a pack). Windows only.
- Measured running through the city at 1080p, RTX 3070 Ti: same 28.4 fps and same worst second on and off, about
  700 MB more video memory.

## Texture packs (2026-12-29)
- Each folder of upscaled textures is one Zstandard pack beside it, lossless: assets/ui_4k.pack, ui_4k_tr.pack, tex_2k.pack,
  tex_pom.pack. `python tools/tex_pack.py pack|verify|list|unpack FOLDER`; the format is in its docstring.
  MB before and after: ui_4k 4871 -> 1798, ui_4k_tr 799 -> 326, tex_2k 4802 -> 2125, tex_pom 105 -> 4; together 10577 -> 4254.
- A picture is cut into 512 KB pieces, a Zstandard frame each (level 19, with a checksum), so several threads unpack one picture.
  The two halves of each BC7 block are kept apart (colours, then indices): 2 to 3 points smaller for next to no time.
- ui_pack.cpp Pack reads the index once; Workers: four threads, two for everything, two for interface pictures only. The renderer
  waits for an interface picture (as it always did, so the small one never shows first) but does not read or unpack.
- Loose files still work, with or without a pack: one that index.txt lists wins over the pack unless its modification time is
  that of the file the pack was made from. So the originals beside a pack are not read, and a new version of one is.
  A line `hash 0 0` in the loose index.txt leaves a packed picture out (the game's own shows).
- To add or change a texture: put <hash>.bc7 and its index.txt line into assets/<folder>/ and play. To take it into the pack:
  `tex_pack.py pack assets/<folder>`; what did not change, or is only in the old pack, is copied over. It writes FOLDER.pack.part
  and puts it in place at the end, so the game must be closed then. Stopped halfway it goes on where it was.
- A tool that makes a picture anew skips those already in the folder or its pack: write to an empty folder to make all again.
- Tools read pictures with tex_pack.load(folder, hash): loose file, else pack.
- Zstandard's decompressor is in sdk/third_party/zstd (v1.5.7, BSD, licence in sdk/THIRD_PARTY.txt). Android and the GL renderer
  do not read packs: ui_pack.cpp leaves that part out there.
- Knob `packlog 1`: a `pack` line in out.txt for each picture read: KB, and ms from asking to ready. Measured cold (i5-12400F, NVMe, 1080p, 60 fps):
  waits for interface pictures 57 ms in all from boot to the city (loose files 141), the longest 7 (loose 19); 2K textures as fast as
  loose files; same frame rates, game and render times; memory the same to 90 MB more, by what part of the city is loaded.
- The packs are game content, as the pictures: never share or publish them (.gitignore has *.pack).

## Surface depth (parallax occlusion mapping, 2026-12-24)
- tools/tex_height.py makes height maps (1024, BC4) into assets/tex_pom from the 2K textures, for the hashes listed in
  extracted/tex/pom/{tas_parke,tugla,tahta,kiremit}.txt (paving and stone, brick, wood, roof tiles; sorted by eye, 191 of 287:
  the rest have no real joints, or ones the tool does not find whole).
  Joints are dark lines narrower than the blocks they part (closing minus the picture); windows stay flat. Blocks are
  flat with upright sides: rounded ones and soft edges looked like cushions. Two lines with mortar between are one
  joint. Cracks, stains and wood grain stay flat. Depth follows the block size, at most the joint's width. Lap siding
  (LAPPED) leans out towards each board's lower edge. An axis that does not tile (list.txt's last column) is mirrored, else its border is a joint.
- shaders.cpp kPom: TexInfo flag kTexHeight, map at t4 (fifth descriptor of the texture table). No tangents: the frame
  comes from ddx/ddy of the view space position and the coordinates. View space comes back out of the vertex program's
  position rows (PositionRows, FillHeightConstants), as they hold the projection and the viewport.
- Only the picture moves: outlines stay straight, the depth buffer is untouched. Fades out below a pixel of depth.
  Four looks a pixel, since nothing else smooths edges inside a triangle; steps, then halving, for upright walls.
  The joints' shading is a fixed light from the picture's top left, not the scene's.
- Setting `surface_depth` (Graphics page, shown when there is a pack). Windows only.
- RTX 3070 Ti, 1080p: 28 fps on and off, about 30% of the GPU at its idle clock.
- tools/tex_grain.py: the upscaler smooths roughness away and surfaces look like plastic. It puts part of the lost
  detail back and adds grain as strong as what was lost (919 ground, building and material textures, streaks on wood).
  The smooth ones are kept in extracted/tex/2k_smooth; tex_height.py reads those. To run it again use them as IN.

## The whole city in the distance (2026-12-24)
- The game: districts within some 170 m of the camera, beyond 147 m one box per building (city_lod::render 0x00147D70,
  shader USLOD), objects (trees, poles, signs) to 10-150 m by their class. One depth buffer for both scenes.
- The districts around 0 0 hold both parts of the city and objects to be placed near the origin: a mesh there is the
  city's when it is not on the district's map and lies inside the district (before 2026-12-25 some 200 x 200 m were missing).
  Triangles wholly under the sea (y < -3.5, tunnels) are left out.
- src/retail/ocean.cpp draws the sea a little farther (knob `seaback`), so far piers and quays stay above it.
- tools/city_far.py puts every district's real meshes, the placed objects and their textures (256 at most, from tex_2k
  when there) into assets/city_far.bin (FAR5, ~140 MB, 17 s to make; run it again after changing the 2K textures).
  Formats: the docstrings there. sdk/runtime/gpu/far_city.cpp draws it, src/retail/far_city.cpp hooks it in.
- It is drawn in the boxes' scene, a little farther than it is, so the game's own copy covers it when it loads: no
  switch to hide. 200 districts; objects instanced, culled on the CPU, none under 0.8 of the console's pixels.
- To match the game's picture: tint x baked light; USBuildingSimple and USM_Building also x a light by height
  (us_<time>_light), windows from a second texture where the wall's alpha is 0; .ifl texture lists are by time of day;
  an object's four bytes at +0x1C swap its materials (by slot, material +0x18) for ones of the district's list.
- Districts the story replaces (GK GN HK HL HM IL JH KG, packs _V1 _V2): the region's number at +0xC4 says which.
- Cost at 1080p on an RTX 3070 Ti, 40 s of moving about the city: CPU 0.4 ms (0.8 at most), GPU 1.6 ms in the middle, 4.7 at the 95th
  percentile, 6.4 at most (the card idles at a low clock), up to 2.4 million triangles. The debug layer makes the CPU part 9 times slower.
- Not there: lit pictures of animated signs stand still.

### The far shores and the city beyond the edge (2026-12-28)
Data only (assets/city_far.bin, 175 MB, was 150; made by tools/city_far.py with tools/city_gen.py, some 40 s; `--own`: without the part
of our own). No code changed. The file before it: backup_before_agent/city_far_before_beyond.bin (the same in both places).
- 576 buildings of the far shores were missing: the game makes them itself (gen_building, type 9 in the districts' maps, 32 bytes: size,
  nine materials, flags, no mesh). city_gen.building() makes the triangles of 0x0001AD30; compared corner by corner with the game's function
  for 26 shapes with all the flags in use: the same (protos/city_gen/check.py). Bands of trim end at the corner stones instead of on them.
- The ground there was missing too: the game draws one picture-like plane 36 m under the streets without depth (mesh 0x75892d18). Now real
  land at y -0.2 with a quay wall. Where water is comes from the sea's own mask (texture 0xafc4d683: x 1600 to -1900, z -1900 to 2500).
- Beyond: city_gen.plan(), fixed seed, laid out from the real city's numbers. protos/city_gen/measure.py measures them (blocks from the street and
  pavement surfaces, buildings from the 5,253 old boxes, those standing in each other made one) into tools/city_blocks.json (game content).
  roads.bin was not needed: the street surfaces give width and block edges. Queens: streets 10 m, walls 5 m behind the rim, 87% of the buildings touch
  another, half of the neighbours differ by 5 m in height or less. Shores: some half touch (NW 26%), heights of each shore its own.
  The 576 recipes: 87% of neighbours have the same kind of roof, only a tenth the same front.
- The patterns are 45 whole blocks of Queens (433 buildings), turned and mirrored, the same one kept apart where another fits; heights are drawn anew from the
  region's real ones near the pattern's own; one roof kind per block. Bands of blocks as in Queens, whose edge streets go on. Lower with the distance, seven
  denser places, a few towers, 3.5% parks, 1200 trees. Buildings end some 1350 m beyond the old city, land some 2 km. No collision; the game
  turns the player back before the edge ("area unavailable").
- Made against real within 450 m (protos/city_gen/compare_plan.py): Queens' median height 25 m to 22, touching 83% to 87%, sides 15 and 25 m both. The
  shores' heights agree (south-west 20 m, both). Not alike: the shores' turned
  buildings (ours stand straight) and how many touch (59 to 66% to 26 to 56%).
- Haze: seven rings of see-through walls (city_gen.haze) in the colour of the sky at the horizon, by the time of day and at sunset by the
  direction as well; the last one hides the land's end. No shader work, a few hundred triangles.
- Installed 2026-12-28 in dist-retail and F:\Ultimate spider man remastered (sha1 47B84C48...). Backups: backup_before_agent/city_far_before_beyond.bin (without
  any of it), city_far_before_measured.bin (the first version, invented layout, without the castle).
- District UN is a castle with towers, a bridge and trees on two rocks (x -1350 to -1229, z 2102 to 2298, 151 m high), left by the makers and on none of the
  game's old boxes. Keep it: players spotted it and like it. It has its textures and tints; its light is in its vertices and is dark by itself: rocks and
  trees exactly 0, walls a dark blue (mean 50 of 255, district GG 140). So it is a near black silhouette by day too, and that is its own look. The file keeps
  one number of light per vertex, so for UN the light's colour goes into the tint. city_gen.CASTLE: no buildings within 170 m, a park to some 260 m, low houses to
  900 m. Seen from above the Queensboro bridge (-470 120 -330), day and night; not from 75 m beside it, nor from the low roofs of Queens (pictures/castle.png).
  What uses it was not found: no name in the packs points to it (short search only).
  Inside is a furnished throne room, some 13 x 15 m (x -1312 to -1299, y 21 to 30, z 2147 to 2162: throne, red carpet, curtains, a shield with an eagle), its 20 materials with the
  shader 0x0372147e: a short record, the texture's name at +0x1C, no tints. city_far.py draws that shader for UN only; other districts have some 6,200
  such triangles (TG 4,300) that the far city still leaves out.
- Cost, before -> after, at the same four places: triangles in sight 2.04 -> 2.28, 1.37 -> 1.55, 1.79 -> 2.06, 0.15 -> 0.27 million (+12 to 15%); CPU the same
  within the noise (1.6 -> 1.8, 1.6 -> 1.6, 2.5 -> 2.4, 0.2 -> 0.3 ms), GPU no measurable difference; some 13 MB of video memory by the file's size
  (measured before the castle was put back, which adds 2% to the file's triangles).
- Android does not draw the far city (far_city.cpp is for Windows), so nothing changes there. If it ever does: 25 MB more to ship, some 15% more triangles.
- Not checked: a long play at 60 fps, flicker while moving, the story's missions near the edge.

## The game's options page (2026-12-25)
- src/retail/options_page.cpp keeps pause_menu_options_display (its panel, title, highlight, volume bars, prompts,
  sounds) and puts our lines in it: a list of pages, then a page. The items come from menu.cpp (GamePageLines,
  GamePageStep), the same as F1's. The game's sound, music, vibration, camera and controller picture are lines of ours.
- Lines are drawn with nglListAddString in the game's two colours, so menu_mouse.cpp works on them unchanged.
- Ç Ş Ğ İ in the game's fonts: see "The game in Turkish".
- The "save the changes?" question is off (0x001DD190); settings.toml is written a second after the last change.
- A key binding holds the game's input (menu.cpp g_grab) until its key is up again.
- Android has no settings menu yet: app::GamePages() is false there and the game's page stays as it was.
- The title screen's list (main_menu_options) has a fifth line, SETTINGS, with the same pages in its own box. The game's
  highlight goes to a copy of its fourth text (0xA0 bytes); its words are ours. That menu has no left, right and back:
  they come from FEMenu::OnAnyButtonPress (0x001C4340). The game's own options (sound, music, vibration, camera) are not
  there: they belong to a loaded game. The box and highlight are wider than a backdrop's limit: g_wide_ui_piece.
- nglGetStringDimensions ends with the last letter's picture, not its step: a letter's place in a string is the width up
  to and with it, less its own.

## The player's shadow (2026-12-25)
- shadow.cpp: a silhouette from the light into a 256x256 picture, a 2D quad shrinks it to 128x128 (0x00173940), and the
  ground's draws sample that (texture stage 1, 1.1 m each way around the player).
- The 16:9 interface code narrowed that quad to 0.75 and moved it left, as if it were a panel, so the shadow was too thin
  and beside the feet. wide_ui.cpp Offscreen now leaves quads drawn into pictures of 256 or less alone.

## Cars and people of the whole city (2026-12-25)
- The game: 30 cars, taken away 99 m from the player (nearer behind the back), put back at 40-90 m; 10 people, taken away
  at 55 m (20 m behind). That was the popping. Now src/retail/far_traffic.cpp keeps up to 2600 cars and 6000 people on the
  city's own lanes (terrain +0x6C), and src/retail/crowd.cpp trades them with the game's: 50 cars and 24 people, the
  nearest of ours. One the game drops goes on as ours from the same place, with the same looks.
- Far cars are drawn with the far city: their real parts in three details (city_far.py NOSES, BACKS: mesh numbers and
  places checked against the game's own cars, `carlog`; a wrong number shows as holes in some cars only).
- Our people are the game's own drawn once more by conglomerate::render (0x000E0240) at another place with other bones: up
  to 56, to 190 m, the farthest growing in. Each of the 24 keeps one look for good, so a crowd has 24 looks. The walk is
  recorded from the game's people the first time (a few seconds in a street) and kept in walks.bin beside city_far.bin.
- What had to be right for that: the drawing is deferred and reads matrices by pointer (hence four pictures of memory);
  +0x14, +0xC, bones +0xC and +0x20 are all redirected; update_abs_po (0x000CF940) moves the bones of whoever is waiting for
  it during the draw, so it is called first and the bones are put back after (else slivers metres long, only when the
  game's own copy is drawn too); own matrices stay rigid, since some weights do not add up to one.
- The game's list of lights (0x00128DC0) has room for 24 and writes to address 0 after that: it gets another 24.
- The game's list of who thinks (0x00113A80: 0x005122B0, room for 32, the count right after it, no check) overflowed with
  24 people and a mission's own: a crash in 0x00113AD0 in a comic cut scene (2026-12-25, ebp 0x20 = entry 32 is the count).
  Now it gets the 32 nearest the hero. Looked through the other static lists filled through a counter: rings, hash tables
  or nothing to do with how many people there are (tables filled by pointer were not covered by that search).
- A person just handed over goes on being drawn as ours for 14-60 pictures: the game's stands and is 0.9 m low at first.
- When the story turns traffic or people off, ours stay away too (cars within 150 m).
- `XBE_D3D12_DEBUG=1` now logs the debug layer's messages and, if the card stops, what it was doing. It found `uishot`
  sending a closed command list twice, which sometimes stopped the card (agent mode only; fixed).

## Traffic that thinks (2026-12-25)
- One set of drivers (far_traffic.cpp Think) for all cars, in layers: the game's own up to 50 near the player (the game
  steers, the driver decides speed, lane and where a turn is wrong or blocked); ours to 300 m, every step, with people and
  lane changes; to 800 m 12 times a second; beyond that 3 times a second, moved every fourth step, no lane changes. In
  between each keeps its last acceleration. 2600 cars: about 0.25 ms a step.
- A driver: how much of a hurry (cabs more) gives speed, distance, braking and when it sets off. It follows the one ahead
  (intelligent driver model), changes lanes when that wins something and nobody behind has to brake (MOBIL), slows into
  bends, stops at red or yellow if it can, enters a crossing only if there is room behind it, gives way when turning and to
  people, and takes another way after standing long at green.
- The game's lights run on one clock for the city: group 0x00507588, state 0x004C06F4 (2 green 30 s, 1 yellow 4 s). A road's
  direction (+0x14) & 1 is its group. The city's cars used to ignore them: half crossed on red, now 0.4%.
- A car of the game: +0xD8 speed, +0x144 lane, +0x148 next, +0x160 state (2 onto a lane, 3 on it, 4 changing, 8/9 waiting at
  the end, 0xA/0xB turning), +0x180 turn, +0x1C8 not 0 in a chase (left alone). It moves by 0x0026D420 in sight, 0x0026DE70 out of it.
- Straight on, the game has a car on its next lane as soon as it leaves the line, some 27 m early: the driver counts that as
  metres before the lane (s < 0). Without that it stood on the crossing behind a car it was not near.
- The game's own flaws, mended: which_way_do_i_go (0x00274BF0) can find no way, and the car stood there for good with all
  behind it (13% of those near stood over 15 s, now none); is_clogged (0x00190E40) let one car at a time onto the next lane;
  a car behind another crawled at 2 m/s until that one was far off (0x00277660).

## Performance display (2026-12-25)

F2, or the Display page: off, small, detailed (sdk/runtime/app/perf.cpp, `performance_display` in settings.toml).

- Three workers run side by side, each on its own frame, so the slowest sets the rate: the game's thread (frame less
  app::Pace's sleep, the frame limiter's sleep and the waits for the render thread), the render thread (less its waits
  for work, for the card and in Present) and the card (timestamps around each command list, d3d12.cpp TimeBegin/TimeEnd).
- Verdict: limit or V-Sync if time is left over, else the slowest. With time over an NVIDIA card slows its clock (285 of
  2100 MHz at 30 fps) and its milliseconds grow; "fills up first" counts them at full clock.
- The machine's numbers come from a thread that runs only while the display is up (nvml.dll for NVIDIA, DXGI for memory).
- Measured (i5-12400F, RTX 3070 Ti, 1080p): the game's thread takes 8.8 ms at 60, so 112 fps at most; without a limit
  it ran at 107 to 115. At 600% render resolution the card took 26 to 29 ms, 100% use, 32 to 38 fps, and was named.
  The detailed display itself costs about 0.35 ms a frame (111 -> 106 fps with no limit), nothing when off.
- The bottleneck of this build is the game's own thread: one core. Not seen in play: the V-Sync and memory-full verdicts.

## Photo mode (2026-12-25)

A tenth line of the pause menu (options_page.cpp, pause_menu_root). Files: sdk/runtime/app/photo.cpp (panel, controls, PNG),
src/retail/photo_mode.cpp (camera, time of day, what is hidden), gpu/photo_hlsl.h with d3d12.cpp `Photo` (the picture).

- The game stays in its pause: game::advance_state_paused runs, its menus get no buttons (app::MenuOpen is true), and
  game::render_ui (0x0012C7B0) is not called, so the frame's surface holds the world alone.
- game::render_world (0x0012C480) draws from the camera entity's matrix [+0x14] and field of view [+0xC4] ([+0x74], when
  set, gives it instead). Ours is written in for the call and the game's put back after it: nothing else sees it. The camera
  goes at most 60 m from where it was, and through walls.
- The game clears the depth buffer after the world. The renderer keeps a copy at the clear with the most draws before it
  (Target::z_draws, z_kept). Near 0.1, far 10000, read from nglSetPerspectiveMatrix as the world is drawn.
- The hero, the people and the sky all go through conglomerate::render (0x000E0240). Those with bones ([+0xCC], 16 bits)
  are bodies; hiding the others too took the sky away.
- us_lighting_switch_time_of_day (0x00013D00) works while paused; the game's own time is put back on leaving. No rain
  falls in a paused game, "rainy night" is its light and sky.
- A photo raises the render scale for eight frames (app::photo::Scale), then the passes run at the photo's size into a
  picture that is read back. The game's 640 columns are stretched to 16:9, so the scale is by the width: 4K draws
  5760x4320, 8K 7680x5760.
- Every tool goes back to its start when the mode is opened again; only the photo's size is kept until the game closes.
- Not tested: the line's place under the ninth one (the Venom switch, once the story is finished).

## Subtitles (2026-12-26)

The game's files have no words for its speech: the wave banks hold only the hash of each name. The words are our own transcription, made offline, and the Turkish is translated from it.
- Drawing: src/retail/subtitles.cpp (the addresses are at its top), called from photo_mode.cpp `sub_0012C7B0`, in the game's
  own font by its own calls, so it follows `ui_layout` and any resolution. Two rows below the HUD's lower edge; two lines at
  once at most; a line said from a place is shown within 22 m only, Spider-Man's own always.
- Time: `StreamHeard` (sdk/runtime/xdk/dsound.cpp) is the samples really mixed, so a pause, a skip and any frame rate need
  nothing special. Waves are read from the sound library's table each frame; nothing is hooked at the many ways a line starts.
- Setting `subtitles` (on by default; Language page, both menus), shown only where assets/subtitles.tsv is. Turkish with
  `app::kTurkish`, English with every other language. Made from the English voices; not tried with others.
- The font has capitals only and no A, I, U with a circumflex, nor E with an accent: they are drawn without it.
- Text: extracted/subtitles/scenes.txt (cut scenes and films, by hand, with seconds) and lines.txt (the rest). Edit them, then
  `python -I tools/subtitles.py`: it checks letters, lengths and times and writes dist-retail/assets/subtitles.tsv. Game
  content, all of it: never publish.
- Covered: 6728 sounds, 7173 cues; 617 cues are marked as not surely heard (column 4 of the file). Without a line: 1290 grunts
  and shouts, 313 that could not be made out, 187 left out on purpose (single words that say nothing, nonsense).
- Transcription: faster-whisper large-v3 on the voices alone (demucs), compared with a second one. A line's words can still be
  wrong; the hash in `sublog 1` finds the line in lines.txt.

## Peter's basement (2026-12-26)

`src/retail/basement.cpp`. The rooms of the story's cut scenes are districts of their own (ids 999-1033, region flags
+0x50 0x100/0x40000) that stand where they belong in the city; the terrain keeps them locked (bit 0; lock 0x0013A410,
unlock 0x0013A470, terrain in edi). FM_INT_C (1008) is the basement under the Parkers' house, x -1294..-1281, floor
y -9.04, z -797..-787; FM_INT_A (1006) is Peter's room, over it.

- Unlocked within 60 m of the cellar doors, locked again beyond 90 m. Not in cut scenes nor while a story mission runs
  (mission manager [0x00507A78] +0x40, the script's name at +8: `s` and a number; city events and races do not count).
- The cellar doors are a conglomerate (0x58E093BA) with two members, never moved by the game: turned about their hinges
  (+0x14 matrix, rows 1 and 2) before it is drawn (crowd.cpp's hook of 0x000E0240).
- No cut and no fade: under the doors the house model (0xC2473F6B) has a pit with five steps and a black end wall (z -786),
  the ground mesh a hole. The room's stairs end at a landing (y -5.79, z -793..-791). Between them is a mesh of our own
  (Shape(): 15 steps, a hall at y -5.76, a doorway), in the house's materials, added once a scene after the districts'
  meshes (0x000B6C00). Trim() changes three of the game's meshes in memory whenever they are loaded: the pit's floor and end
  wall are drawn to a point, the landing's side wall (0xDAEC79ED) starts at the doorway, the grass strip along the house
  (0xF5E1F980 corners 68 and 71) no longer runs over the hole. A mesh is found when the game draws it: nglGetMesh does not
  know them at that point. The far city leaves the pit out by itself (`texel` in gpu/far_city.cpp).
- Collision: the ground is one box of 200 m. The three queries of local_collision (0x0012BB40 lines, 0x0012BF40 capsules,
  0x0012B820 spheres) take a linked list of candidates; on the way down they get our eight slabs instead (ListFor, Below).
  The walls are kWay, limits on the player's place. g_zone: 0 city, 1 way down, 2 room; a jump of over 3 m looks it up anew.
- The game asks 0x000D53B0 whether the camera is in a room and then draws neither city nor sky: answered no on the way down.
  The districts drawn are those in the view's outline on the ground (0x00111BC0), of which there is none from below: it gets
  a view from high over the doors.
- Only the room's floor has collision. The walls and furniture are the boxes in kSolid, measured from its meshes.
- The game's camera keeps above the city's ground; RoomCamera replaces it after its mode ran (camera.cpp), coming in from
  it and handing back over half a second, within Clear(). RoomView writes it once more just before the world is drawn
  (photo_mode.cpp's hook of 0x0012C480).
- Log lines start with `basement:`.

## The torn suit (2026-12-26)
- Ported from the player's own browser game (its src/damage.js): its Spider-Man is this game's, vertex for vertex.
- src/retail/suit_damage.cpp: how torn, from the hero's health ([hero +0x68] is his damage_interface: health +0x200, least +0x204,
  most +0x208), in its frame_advance (0x000BF420). Only while the hero's type is 1 (Spider-Man).
- sdk/runtime/gpu/suit_damage.cpp: his draws are known by their vertex and index counts and first vertex (body 1900, 2170 and 257,
  lenses 64). 88 places are picked on that mesh; the pixel shader works out holes, skin, blood and cracks from the bind pose
  position (one more output of the game's vertex program) and puts them in place of the texture's colour, so the game's comic
  shading stays. Cloth, hair and Peter's eye are triangles of ours drawn after the part they belong to, with its bones.
- Tears are 1.6 times the browser game's (kSize, SD_SIZE): it is darker here. None on the hips, hands and soles.
- Peter's eye: assets/suit_face.bin by tools/suit_face.py (game content, never publish). Without it the lens only cracks.
- Setting `suit_damage` (Graphics page, on by default). Windows only. The other costumes do not tear: other meshes.
- Not tried: a real death and restart, story missions and cut scenes, what it costs the GPU.

## Web ropes (2026-12-26)
- Ported from the player's own browser game (its G key only). src/retail/web_ropes.cpp: ropes of 32 pieces (Verlet), what holds
  their ends, walking and hanging, the poses. sdk/runtime/core/rope_hud.h and app/rope_hud.cpp: the crosshair and hints.
  Keys: core/input.cpp ReadRope. Drawn from a copy of the game's own web tube (0x0050EA30), so with the game's web texture.
- Poses (src/retail/rope_pose.inl, part of web_ropes.cpp): on a rope the whole body is ours, none of the game's animation and
  none of the browser game's poses. Rig holds the skeleton (3ds Max Biped, axes described at the top of the file) as local
  rotations; PoseWalk (steps on the rope by speed, balance, landing spring, a crouch after 2.6 s of standing), PoseHang (hands
  that let go, reach and hold by themselves; body and legs are two pendulums driven by what they hang on; one hand turns too).
  PoseShot, PoseHeld (with reeling), PoseTie, PoseJoin are laid over that or over the game's animation, by weight. A change
  (rope or none, how they hold, which way they face) keeps the difference to the last picture and lets it run out in 0.2-0.4 s.
  Jumping, hitting and swinging from a rope show the game's animation (g_acted). A body without the bones needed keeps the game's.
- Showing them: the game works its bones out again when it draws, so changing the bones' matrices does not show. RopePose hands
  the skeleton ([hero +0x118], matrices +0xC, count +0x10) a copy of ours for the drawing and RopeUnpose puts its own back.
  Worked out once a picture (g_since), in RopeDraw already when a hand holds a rope, so that the rope ends in the drawn palm.
- The game leaves the web tube out when its place (+0x30 of its matrix) is not in view, though the rope is: its place is now the
  rope's point under the player or nearest to what the camera looks at, no more its middle.
- Unlike the browser game: enemies are pulled along on their feet, they do not go limp.
- Windows only so far: android/src/input.cpp has stubs.
- Not tried: a real keyboard, mouse and controller (only the agent's), real enemies (a passer-by was pulled instead), going
  from a rope onto a wall or roof, tying while crawling on a wall, story missions.

## The suit painter and painted suits (2026-12-26)
- tools/suit_painter: started by "Kostüm Boyama.bat"; server.py (Python, numpy, Pillow; 127.0.0.1:47811 alone) and a WebGL2 page
  (web/: app.js the interface, engine.js layers and strokes, shaders.js patterns and the game's look, texts.js Turkish and English).
  extract.py (Blender, unwrap.py) takes the six hero models out of amalga_xb.pak into extracted/suit_painter (never publish).
- Most of a suit is one texel of the game's texture and the rest is mirrored, so the models are laid out anew. Every texel of the
  2048 picture knows its bind pose position: strokes, patterns and the mirror are worked out in space and cross seams by themselves.
- assets/suits/<id>.suit (suitfile.py has the format): the game's vertices with our coordinates and BC7 pictures, near and far model.
  sdk/runtime/gpu/painted_suit.cpp knows the model's draws by vertex and index counts and first vertex, d3d12.cpp draws the file's
  vertices with the same bones: colour in stage 0, finish in stage 2 (shine, glow, how much the round shading is not the game's,
  how much of that is ink), the soft and ink shadings in stage 3; stage 1 stays the game's, so unpainted cloth shades as ever.
  The outline pass is the game's own.
- Setting `painted_suit` (the file's name), Graphics page, only there with a suit in the folder. It is read anew when the file changes.
- With the torn suit: the damage is found on the game's draw first, holes are drawn on the painted picture; the loose cloth is not.

## Skipped cut scenes go quiet (2026-12-26)

- Report: at the start of the game, at "our fathers", the picture is skipped, the sound goes on and the game starts over it.
  Reproduced with one press of A in the first film (S01_FaPr_IGC1, 3243 frames, 108 s). Untouched, the film plays to its end.
- The line is not the film's. After it comes a comic cut scene with "Our fathers died making me..." (wave A2E7D155, 9.9 s). A press
  in a film sets [g_cut_scene_player+0x154] to 3 s (load_and_play_movie, 0x001C56FA) and a scene that begins within them is
  skipped too: the game's own way, kept. The film's own sound stops at once (movie_done), as it did before.
- Cause: a skipped scene stops only its own sound (cut_scene_player+0xB8). The line is started beside it, by the mission's
  script it seems, and nothing stopped it. Its wave's group is CINEMATIC, and sound_manager::kill_all_cinematic_sounds (0x00124920)
  exists for such, but only a script function (0x0021DE9A) calls it. From the code the console would do the same; not checked on one.
- The user's own words later: the film's sound started, no picture, then play began over a sound. In the five logs with a new game
  (usm_089, 090, 093, 094, 100) all the city's shaders are first used in the very frame after the film, and the mouse camera runs
  4 to 5.5 s later: the comic scene (8 s) was skipped each time, which only A or start in the film does (or a scene's own skip).
  A run without a press draws the comic first. The logs do not say who pressed; a controller was plugged in beside the keyboard.
  The film is black for a second and fades in over the next, so one that ends 1 or 2 s after it opens never showed a picture.
- So a story film takes no skip in its first 3 s (hook of force_exit; knob `skipearly 1` as before); the menus' films do. The log now
  has `film NAME: a press at N s (keyboard|controller)` and `film NAME: skipped|over at N s`: look there first next time.
- src/retail/cut_scene_skip.cpp hooks cut_scene_player::frame_advance (0x002E4F30) and calls it when a scene was skipped.
- force_exit (0x001C5E20) counts from 0.5 s on. Checked that these do not skip the film: B X Y LT RT back up black, A held since
  the menu, three quick clicks on the menu's accept. A and start do.
- Checked at 60 and 30: film and scene untouched to their ends; film skipped; at 60 also the scene alone skipped (the line stopped
  at 5.6 s). FILESWAP with V09_IGC1_03and4 in the first film's place plays through. Not checked: the other films in their missions.

## Story moments (2026-12-26)

Four additions of our own; nothing of the game's story is changed. Windows only (Android's callers are left out).

- **Where**: `src/retail/story_moments.cpp` decides and moves (hero, camera, cellar), `sdk/runtime/app/story_moments.cpp` draws
  the cards and makes every sound by formula, `sdk/runtime/gpu/story_stage.cpp` draws the red sky, the second Earth and the
  graveyard. No picture or sound file is added.
- **Opening text**: every start, over the title's loading, so it costs no waiting (3.9 s). Any button skips it.
- **The flood** (2026-12-28): once per slot (flag 4), story numbers 5 to 22, Spider-Man standing within 12 cm of one spot above 28 m for
  17 s and a view worth it, for it comes only once: 18 x 10 points of the picture are followed from the camera to the water's height
  (`Measure`, `SeaLine`; 9 points a frame) and at least 15 % must arrive there and meet a street, park or low roof below; the river
  does not count. The hero's own roof fills a third of the picture, so an avenue gives 0.16, a crossing 0.35, a street seen far below
  0.10. Turning the camera measures anew but keeps the seconds waited. After 60 s without such a view the red sky may come instead.
  The city falls silent (1.9 s), stands under water from one frame to the next (15 to 38 m, 0.55 of the hero's height), 2.4 s later it
  never did. Moving, jumping, falling, pause, loading, photo mode and a call for help close by stop it at once; it counts as seen from
  0.8 s of water on. It and the red sky keep 10 minutes of play between them. Only the sea, a cold tint and the sound change.
- **The flood comes after all that is see-through** (hook of 0x0030BE90, which sorts and draws a scene's see-through nodes; 0x0030BE00
  does the solid ones): the signs' coloured light hangs in the streets as see-through shapes and made the water green at Times Square.
  The height is moved by up to 3 m, in half metres, to where the fewest measured lines end (`g_lift`): a flat roof just at the water
  line was one white slab of foam. Sound, measured in the test copy's mix: the city above 1 kHz falls by some 30 dB within 2 s and is
  back half a second after the cut.
- **How the flood is drawn** (`layers()` in `sea.cpp`): foam where the water meets walls, without reading the depth buffer. The
  same sheet is drawn five times with its depth shifted along the view: nearer (wet wall, foam on the wall), farther (it leaves a pale
  strip before the wall open), then its true depth. The shaders are made on a thread of their own once somebody has stood still
  for 5 s; until they are there it does not start. With the sea set to "original" ours is used for these seconds only (`WantFlood`).
- **Red sky**: story numbers 11 to 22, Spider-Man, 45 s of calm up high or 3 minutes anywhere, camera not looking down.
- **How the red sky is drawn** (`sky()` in `story_stage.cpp`): things as the game draws them, with hard edges and ink, before a
  backdrop without any step: one glow from the horizon and from the Earth's rim into dark red (bands were tried and looked too
  hard). A grain of about one step of 8 bits, by the screen's own points, keeps rings out of the glow. Clouds are rows of
  flat-bottomed heaps of discs, laid by angle round the viewer, their light and shade a little soft; the Earth has flat colours,
  ink on its rim, coasts and clouds, halftone dots where the light ends and ink strokes in the shade. Dots and strokes belong
  to the light, not to the ground, so they stand still while it turns. Widths are counted in points of a picture 720 high
  (`unit`) and edges softened by a point's angle (`px`), so 720p and 4K look alike. `rnd()` counts in whole numbers: `hash()`
  differs a little on the two sides of a cell's wall and showed as straight cuts in the clouds.
- **The end**: "Go home" once the story is over; saves that were finished before get it when they are next loaded.
  It is noted as seen only when the scene is over: leaving the game in the middle plays it again.
- **What counts as busy**: `mission_manager +0x40` is not "a mission runs": the script of anything close by is loaded there,
  and a call for help (`pn12_...`) stands somewhere in the city nearly always. Story scripts are `s07_...` / `v09_...`; the rest
  goes by the scripts' variables (`g_story_active`, `g_thugs_active`, `g_trick_race_running`, ...) and by the dots of a call on
  the map: none within 60 m for the red sky, 30 m for the cellar. `g_mission_status` stays 1 during a far call for help.
- **Seen**: `story_moments.txt` beside the exe, a line for each slot, written with save (sub_00156EC0), read with load
  (sub_00157490, after the original: it calls start_new_game), cleared by a new game (sub_00157850). Never in the saves.
- **Depth**: the game's sky writes depth, so our sky is drawn with ALWAYS; the graveyard needs LESS_EQUAL.
- **Camera**: the camera's own field of view (+0xC4) has no effect here; the shots are framed by distance.
- **The grave scene** (71 s) is played from tables of keys (`kHigh`, `kLean`, `kRz`...: second, value) above `PoseGrave`: three
  tries with a slip back after each, `kEffort` shakes the muscles, breathing in the rests. Hands are held within the arm's
  reach. The ground opens by `Ground()`, which hands and feet use too; `kBursts` throws the clods; `kStrikes` is the lightning
  (light on the ground, the stone and the suit, thunder later). Mud and lightning on the suit: `suit_damage::Stage`, seen with
  the torn suit switched off too.
- **The legs** stay in the earth all through; `Params::waist` is the earth heaped before the belly in the last pose.
- **The grave scene's sounds** (`sdk/runtime/app/story_moments.cpp`) are recordings out of `assets/grave_sounds.bin`, made by `tools/grave_sounds.py`; without the file the sounds by formula play. The user picked them: heart A of `tools/heartbeat.py` (designed, nobody's rights), no breath at all. CC0: "Squeaking parquet 1" by Joseph Sardin (bigsoundbank.com/squeaking-parquet-1-s3051.html), "35 wooden cracks/hits/destructions" by Independent.nu (opengameart.org/content/35-wooden-crackshitsdestructions), "Wheelbarrow of limestone reversed" by Joseph Sardin (bigsoundbank.com/wheelbarrow-of-limestone-reversed-s1634.html), the pouring alone, for the earth. The thunder is the game's own `sfx_lightning_1-3`, so the .bin is never public. `tools/wavebank.py` reads the game's banks. Inside the coffin they go through `Coffin` (dull, close echoes); each plays with another speed and level. Hear the scene: `momwav 95`, `momgo 15`.
- **The newspapers** (`sdk/runtime/gpu/newspapers.cpp`; the texts are approved by the user: Kraven and Miles are never named, the
  Daily Bugle is gone) are set as real front pages, 1536 x 2048 a page, a byte a point, with Windows' own fonts (Impact, Georgia,
  Times): 0.1 s on a thread begun with the grave scene's first frame, 50 s before they are seen, then a buffer on the card
  (`Drawer::Pages`). Text sizes are the largest that fit; the photograph takes the height the text leaves.
  Yellowed paper, folds, damp, mud and the burnt edge (cut away with `clip`) are in `solid()`, so the text stays sharp.
  The photographs are `assets/papers.bin` (1.5 MB; **derived from the game, never publish**), made by `tools/papers.py` out of
  the player's own files: `papers_models.py` takes the hero and the Green Goblin out of the pack, poses them (`Body.pose`) and makes the
  false one's body bigger (`Body.grow`), `papers_scene.py` photographs them in Blender (3 to 5 minutes). Without the file simple
  silhouettes are drawn (`Drawn`). The camera stays over each page `kEach` - `kOver` = 4.8 s; three pages end at `kNight`.
- **Skipping**: from the cellar on, A or start shows "Press again to skip" for 3.5 s; only a second press skips. Seen counts.
- **Boxes** of the game (first city event, "a red dot...") would stop the scene: `MomentsPaused` keeps them unseen and presses A.
- **No fall**: for the game the hero falls all through the grave scene and would land dead before the house, so
  `ai::hero_inode::rumble_and_damage` (sub_0024D3E0) gets a fall of 0 while the scene runs.

The painter's daylight is the game's: the lit characters' vertex shader (vs_A4B208936528E35A) has c12 = the light's
direction, 3 long, c13 = .3248 and c14 = .3529 in the city, so the colour is c13 * sat(dot(n, c12)) + c14 (web/shaders.js
VIEW_V, SUN in web/engine.js). An unpainted export and the game's own suit differ by more than 8 in 0.3 % of a frame's pixels.

### Painted suits in the game's costume page (2026-12-27)

- src/retail/costume_page.cpp: UNLOCKABLES > COSTUMES (alternate_costumes) is a wheel of six slots; the slots become places on a
  longer wheel, so the painted suits follow the six costumes. Its header has the addresses. Names of models shown 0x004C1B44,
  costumes 0x004C1B5C, texts 0x16E + slot; add_player 0x001106E0 puts the painted suit's costume in for the asked one.
- Settings::painted_suit keeps the choice; the F1 row is gone. The saves hold nothing of it. Agent knob `allcostumes 1`.
- A .suit ends with "ICON" and the page's picture (128 x 128 BGRA).
- The painter showed the model as its mirror picture until this day (the game's x goes the other way): engine.js loadModel.
- Peter in the suit without the mask (`hazir.maskesiz.suit`, tool model `maskesiz`): only the October 2005 debug build has the
  mesh (CH_USM_PETERHEAD, 65 bones). Its bones are the classic suit's at the same places, less one in the head, so extract.py
  (`stand_in`) hands its triangles to the classic suit's four sections and he is a painted suit like any other. The outline
  pass takes the suit's shape as well. `gpu::painted_suit::Stage(kMaskless)` puts him on for a scene, `Stage(nullptr)` gives the
  player's choice back; it shows while the hero wears the classic costume. The face is still: no blinking, no speaking.

## Peter without his mask (2026-12-27)

`src/retail/unmasked.cpp` (when, the hands, the words on the screen), `sdk/runtime/gpu/unmasked.cpp` (the drawing),
`tools/peter_head.py` (makes `assets/peter_head.bin` out of the player's own files; without it the mask stays on, no prompt).

- For other code: `MaskIsOff()`, `MaskOff(bool)` at once, `MaskHold(bool)` off wherever he is until let go, for a scene.
- The head is that of the retail pack PETER_PARKER: triangle for triangle the hair and eyes of the debug build's unmasked
  Spider-Man, 2 mm off at the skin. No new model is loaded: the hero stays ULTIMATE_SPIDERMAN with his bones, animations,
  shadow and outline. Of the suit's draws the renderer leaves out the lenses and all above a line round the neck (Above(),
  the same as collar() in the tool), then draws the head with the red cloth's bones, constants and state. The skin is cut in two at
  that line and goes 8 mm in under the cloth.
- The cut is made from the vertices that are drawn, so it holds for painted suits and the torn suit too (their loose cloth: CutLoose).
  A painted suit that has no mask of its own (three indices in a lens section) is left alone: Bare().
- Comic shading per material: picture, sphere, tint and which halves of the sphere count, Pixel().
- Blinking is the game's own shape. The cut scenes' packs (S10_P3, S02_IGC1_PACK and others) have a morph file for this very mesh
  (0xBDAC9C74): an XBXM entry of type 3, `mesh, count, table`; a table row is `kind, parts, offset`, a part 0x88 bytes `vertices, 1,
  data`. Shape 0 is the mesh itself (positions), the other 39 are runs `u16 how many, u16 how many to leave out after them, moves`.
  Shape 20 shuts both eyes; the others are looks, brows and mouth shapes, not used yet. In the game's time, every 2 to 6
  seconds, at times twice, 0.08 s shut and 0.15 s open (Blink()); still in the pause and the photo mode.
- The masked model's neck leans 57 degrees forwards, Peter's 27, so his face is 5.5 cm further back. The skeleton stays the suit's:
  Joints() puts its neck and head bone where Peter's head, bent at his own joints, comes out right, and lets the mask go
  back that far under the hands, so that nothing jumps when the heads change.
- Rules (UnmaskedFrame): only in the room (g_zone 2) and in the classic suit, painted or not. The other costumes get no prompt. On the
  way up (zone 1) the hands put it on; at the doorway to the hall it is on at the latest. At once: a cut scene, a story moment, a
  story mission, death, another hero or costume, a load. Nothing is stored.
- The hands (Hands()) lie over the game's animation only while he is drawn; the head changes while they are over the face.
- Black button (the right shoulder button), kKeyMask on the keyboard (R). The button's picture is glyph 40, by device.

## Saves of the PC version (2026-12-27)

A save of the PC version (2005, `save1`, 16384 bytes) holds the same as one of ours (`AV05301W-AVUltimate Spider-Man0..2`, 32768 bytes),
at other places. `src/common/pc_saves.cpp` takes them in by itself, `tools/pc_save.py` by hand (`--info` lists any save of either).

- **For the player**: put the file into `pc_saves/` beside the exe. At the next start it goes into the first empty slot; a line at the
  bottom says so (Turkish or English). Taken in once each (`pc_saves/imported.txt`, by contents). A slot in use is never written, the PC file
  only read, anything else refused. No slot empty, or no profile made yet: it says so and waits. It keeps its own date, so CONTINUE still loads the newest; LOAD SAVED GAME
  has it. An old line of that slot in `story_moments.txt` goes.
- **The save** (ours / PC): date as 6 u16, 0; playing time in seconds, 0xC; size of the variables 0x17C0, 0x10; the build's time "21:34:50" /
  "02:29:05", 0x14; profile name 0x2E; "AV05301W-AV" 0x3A / nothing; `game_settings` 0x48 (0x158 bytes) / 0x3C (0x154); the scripts' variables
  0x1A0 / 0x190, twice (as they are, then as a new game has them); signature 0x7FE0 / none.
- **Signature**: XCalculateSignature: HMAC-SHA1 over the first 0x7FE0 bytes with XboxSignatureKey, which is 16 zeros in our kernel. So saves of
  a real console carry another one. What the game does with a wrong one was not tried.
- **game_settings** has the same members in both, named one by one in `set_num` (0x0015A440); ours has 4 bytes more at +0x114, which no
  name belongs to and which are 0 in every save seen. Settings among them, taken from the newest save here (else a new game's, 0x001566D0):
  +0x30 to +0x43 (score display, rumble, audio mode, levels, controller), +0x58 to +0x5E (run sensitivity, what the stick is relative to), +0x6C, +0x6D (camera inverted).
- **The variables agree**: the second copy, a new game's 1520 values, is the same byte for byte in the PC save and in ours.
- An empty slot is a file of zeros with its signature.
- Checked with the user's `save1` (41:21:41 played, tokens 164/190, all else done): city, city goals, unlockables, saving to another slot and loading
  that, "Go home", the cellar and the start of the grave scene. Not checked: a PC save from the middle of the story, Venom, PC saves in other languages.
- **Played apart** (the user's choice, 2026-12-27): `dist-retail/PC Kaydini Oyna.bat` starts the exe with `--instance 2`: saves in `hdd2/` (the converted
  `save1` in slot 1), logs `usm-2_...`, `story_moments-2.txt`. The three saves in `hdd/` are untouched. Same settings.toml.
  Backups: `backup_before_agent/UltimateSpiderManRetail_before_pc_saves.exe` and `UDATA_before_pc_saves/`.

## The Developer page (2026-12-28)

The developers' debug menu as a page of ours: `src/retail/developer.cpp`, shown by `options_page.cpp`. F4 in play opens it, F4, Esc or B go back
to play. Only with Options > Game > Developer menu (F4) (`developer_menu` in settings.toml, off by default); no line of the pause menu leads to it. PC only.
What the original had and what retail kept of it: protos/FINDINGS.md.

- **F4**: noted by the window's message (GameMessage, game_info.cpp: WM_KEYDOWN, so not Alt+F4; no key of the game's, cannot be bound).
  The page hangs on the pause menu, so KeyFrame walks there: start, then options and A on it (ToOptions); about a third of a second, the
  pause menu passes by. Ignored in cut scenes, our own scenes, films, loads and the title (a press older than 0.25 s lapses), in the pause
  menu, with F1's menu or the photo mode up. The free camera comes back to the page.
- **Rows**: go to six places (four are the scripts' own RESPAWN_ points), free camera (the photo mode with 600 m of reach) and "go to the
  free camera", invulnerable / strongest blows, full health, time of day, speed (normal to a tenth; it scales the step in frame_wait.cpp),
  the 19 story missions, Spider-Man / Venom, our own scenes, all extras open, no HUD, position.
- **How**: what needs the game to run is asked for, the page's OnStart (vtable +0x38) closes the menu, DeveloperFrame does it before the
  game's next step. The world is not drawn behind the options page, so the free camera goes back to the pause menu first (`g_fly`).
- **Missions**: the running script is sent away (mm +0x50), the hero changed if it is the other's mission (+0xD0 is a plain name of 32 characters,
  +0xF0 = 0), then mm +0x80 with the name at +0x88. The game's own condition check then writes the story variables it wants.
- **The save is safe**: before the first such row the scripts' variables, the settings block (game_settings +0x368) and the g_enable_ switches are
  kept. Until a load, a new game or "Back to your own story", game_settings::save writes the kept ones (DeveloperSave). Options changed
  meanwhile that live in the save (stick inversion) are therefore not saved either. "Back to your own story" puts them back into the game.
  They go back before the old mission is unloaded, or the city begins it again at once.
- `terrain::lock_district_pack_slot` (0x0013A570) read the hero while a mission was changing him (s10, to Peter) and the game fell: it now
  says "no slot yet" and the script asks again.
- Not begun under a cut scene (+0xE1, +0xE2): a mission sent away there took down the game.
- Our own scenes begun here do not count as seen (`g_shown`), and are offered only as Spider-Man outside a mission.
- Left out: see the table; nothing on the page is without effect.
- Installed 2026-12-28 in both folders (exe sha1 3088869e, with the foot placement and the maps' points, without the echo), `developer_menu`
  on there. Backups: `backup_before_agent/*_before_developer_menu*`.
- Checked in the background: every row, all 19 missions begin, Venom and back, a save made in a forced mission (story number unchanged, only clocks,
  message log and the tutorial flag differ), Turkish and English, a mouse click on a line. Not checked: playing a mission through to its end,
  a costume chosen while "all extras" is on and then saved, "strongest blows" in a fight, a real keyboard and controller, long play after many jumps.

## The feet on the ground (2026-12-28)

- The game has nothing of its own for it: standing, walking and running play as if the ground were level (its names show no foot placement; the "IK"
  strings are names of animation formats). So on kerbs, stairs and slopes one foot was in the ground and the other in the air.
- `src/retail/foot_place.inl`, part of web_ropes.cpp, worked out in RopePose with the same copy of the bones: only the drawing changes. Two rays
  down a foot (heel, toes; one in the air looks 0.07 s ahead), the foot goes by the ground's difference from the level the animation takes (0.782 m
  under the body's middle), the hips down to 0.36 m for the lower foot, thigh and calf bent as the knee pointed, the sole turned to the slope.
  A kerb the body goes up at once is taken out of the shown pose and runs out. About 15 us a picture.
- On only in `ai::run_state` (its frame_advance 0x00059210 is hooked), upright, on the ground, no cut scene, not on a rope, Spider-Man's leg length
  (not Venom). Everything else fades it out in 0.12 s. Nothing within 0.6 m under a foot: that foot stays as the animation has it.
- unmasked.cpp's UnmaskedLay puts Peter's neck and the hands at the mask over this pose, and now over the rope poses too.
- Off for a comparison: `USM_NOFEET=1`; agent knobs `nofeet 1`, and `feetlog N` a line every N pictures.
- The game's collision for stairs is a smooth ramp, so the feet are turned to the ramp there and not flat on each step.
- Checked by pictures and per-picture logs: kerb, slope, stairs, roof edge, walking and running over a kerb and up stairs, 30 and 60 fps, a jump, a held
  rope, the mask in the basement. Not checked: other costumes, fights, carrying, story missions, moving ground, Venom, Android (not compiled).

## The user's own logo (2026-12-28)

The title's sheet (0bb337d971a3b15b, SPIDERMANLOGO) and the pause menu's figure (d6d790413c649a3a, GAME) in `ui_4k` are the
user's drawing, recoloured to the game's tones: protos/logo (PNG, paket/ the packed files). `ui_upscale.py pack` keeps files
that exist; after a pack into an empty folder copy the two over again. The game's: backup_before_agent/ui_logo_before.

## Miles, far off (2026-12-28)

- Now and then in free roam somebody in the user's own Miles suit (`Kostumum_3`) swings by between the buildings: the player's own way of long
  ago, at the place where it was. Nothing tells the player: no text, no dot, no settings row, nothing in the log. `src/retail/echo.cpp` (its
  constants stand together at the top), `echo_track.inl` (the packing).
- **Kept**, `moves-<slot>.dat` beside the exe, one a save slot, never in the save: the way as keys of a curve (0.12 m), turns, which animations the
  game starts and how fast they run, the numbers its swing blends by, webs. Only added to, each record with a check sum; a broken end is cut
  off and the rest written anew. 600 KB a slot, then the dullest go. Not kept: missions, races, calls for help, scenes, rooms, Venom, our ropes, first
  swings, the first moments in a part of the city, long falls, water, hits, standing about.
- **Shown**: a piece at least 30 min of play and 300 swings old, older ones sooner, each once; first after 40-45 min of play, then 14-50 min apart.
  It must begin out of sight 62-145 m away. He goes when hidden, or when the player is within 42 m, if need be in plain sight between two pictures.
- **How**: a second `usm_anim_player` of the game's own (0x000AA2A0) gets the same plays (0x00094320, 0x000926F0) and the hero's body is drawn once
  more with its bones. The matrices at conglomerate +0xE0 are about the hero himself, not about the bone above.
- **Which model**: 0x002F9640 picks a mesh's model by distance, and the hero's from 30 m on is empty. It is passed over for him, or his web flew
  about with nobody on it.
- **His suit**: painted_suit.h `Other`: draws of the classic model farther than 24 m from the camera are his. So he needs the hero in a costume on
  the classic model; in others he does not come. No shadow: the game gives nobody one from 50 m on.
- Measured: replay against the original 0.04 m off on average, 0.17 m at most over all bones, the same at 30, 60 and 150 steps a second; 180-195 KB an
  hour of swinging without a pause by a jerky test pilot (aim: 100-150); keeping 2-30 us a picture, showing 16-90 us, packing up to 5 ms once a minute.
- Checked: pictures at 14 to 100 m, webs, day and night; the waits a hundredth as long; gone at 33 m; a file broken in the middle or its first line. Not checked: the
  real 40 min wait, a person's long play, photo mode with him in sight, other costumes, rain, Android (left out).
- Installed 2026-12-28 in both folders (exe sha1 a18e1376, with the drawn red sky). Backups: `backup_before_agent/*_before_echo*`.

## Video recording (2026-12-28)

F9 starts and stops, F8 is the microphone (both on the Controls page). Settings page "Video", also from the game's options page.
Files: sdk/runtime/app/recorder.cpp (the recording: threads, times, notices, page numbers), video_encoder.cpp (Windows'
hardware encoders), mp4.cpp (the file), mf.h, audio/microphone.cpp, gpu/record_hlsl.h, and d3d12.cpp `Record`.

- The picture: at the start of DrawFrame the frame is drawn once more into one of six textures shared with a small Direct3D 11
  device, through the same scaling and gamma as on the screen. The game's own 2D, the rope display and the words of the story moments are in
  it; the menu, the performance display, the notices and the red dot are drawn after it and are not.
- The encoder: Media Foundation's asynchronous hardware one (NVIDIA, AMD and Intel all bring theirs), constant quality, with our own
  ceiling on the rate that raises the quantiser. 8 bit 4:2:0, BT.709, limited range, tagged so. 10 bit was left out: the game's picture has 8, and
  fewer programs open it. No AV1 on a 30 series card. H.264 up to "High system", HEVC for "Best quality" and the bigger pictures; an old card
  without HEVC gets H.264 where that is large enough. No encoder: a notice, no recording.
- "Bigger picture": app::RenderScale takes recorder::Scale, by the width (the game's 640 columns are stretched to 16:9), so the game
  really draws it. Not enough graphics memory, or an encoder that refuses: 1x with a notice. More than a quarter of five seconds'
  pictures late: the game goes back to its size, the video keeps its own.
- The game is held to 60 (30 for "Low system" when the player's limit is 30) while recording, app::g_rate_held, which frame_wait.cpp
  honours too: each of its pictures is one of the video. One missing is the last repeated; "left out" are those the encoder
  or the disk had no time for. Both are counted in the log's `Recording:` line.
- Sound: the game's mix before the player's volume (so the volume does not change the video), the microphone as a second track, each through
  Windows' AAC encoder at 192 kbit/s. Each block has its time; what a sound card's clock drifts from the computer's is taken up by
  playing it up to 0.09% faster or slower (`Line`). A microphone never turned on leaves no track. Most players play one track
  at a time and YouTube takes the first only: the microphone has to be mixed in with an editor.
- The file is a fragmented mp4 while recording (a second at a time, flushed to the disk every third), so after a crash it plays up to there.
  On stopping an ordinary index is written at the end and the fragments become one mdat: an ordinary file.
- 2 GB of the disk stay free: it stops there, with a notice. Closing the game finishes the file first (kernel::g_before_exit).
- Measured on an RTX 3070 Ti and i5-12400F, 2560x1440 (the table recorder.cpp kMeasured; MB a minute, about; a wide open
  swing takes up to twice as much): Low 78, Middle 136, High 350 (1.5x 460, 2x 690), Best 375 (1.5x 535, 2x 815). Frame time 16.67 ms with
  and without, at 60 pictures a second in all of them; the card 6.3 ms a frame at 2x (2.1 to 3.5 without), graphics memory
  1.7 GB. One minute of swinging each: no picture left out, 0 to 9 repeated (a hitch of the game or the computer; other builds ran at times).
- Checked: sound within a picture of the image and no drift over a minute against a clock 300 ppm off; the video's colours
  are the screen's to 0.2 of 255; a killed process left all but the last second, which Windows' own reader and ffmpeg play;
  Windows' AAC encoder takes its own run-up off, so mp4::Track::skip stays 0.
- Not tested: a real microphone, AMD and Intel cards, video editors, YouTube, a visible window (alt-tab, resizing), the keys themselves,
  the folder window.

## The chapter covers from the artist's drawings (2026-12-28)
- The 19 loading covers (TS_*, 256x256) in assets/ui_4k no longer come from the 256 pixel pictures: 16 are frames of the concept
  artist's own videos (1080x1920 or 720x1280), upscaled with Upscayl's remacri, laid over the game's framing, brought to the game's
  tones by a colour fit for each cover. S13, V10 and V12 have no such picture: the game's own with upscayl-standard.
- The lettering is one clean logo, the median of all 16, toned on its own (the cover's fit greyed it).
- The outermost strips left and right (not in the videos) are the game's own, upscaled.
- Everything is in protos/covers_hosfeld (scripts in araclar/, results in son/, packed in paket/). The former files:
  backup_before_agent/ui_covers_before/{0,1}. For the player's own copy only: never publish or share, the artist sells prints.

## Two crashes: the traffic's queues and the swings' lines (2026-12-28)

- **A car taken away** (usm_108.log of 2026-12-26, again on the 28th: read FFFFFFF6 in the C library's _msize, under traffic::un_spawn). The game's
  lane queues (0x00518908, 20 places) take a car in unchecked: an overtaking one goes to the place of the one ahead (+0x170), and when that is
  -1 its handle goes over the count. The next one taken out then moves tens of thousands of words up by one, through the game's variables:
  0x00520AC0 becomes 0, 0x00522E10 the 1 after it. `src/retail/traffic_queue.cpp`: behind all that are there instead, and no 21st. The
  same crash, register for register, comes with `noqueuefix 1` and `queuetest 1`; that -1 is how it began in play is inferred, not seen.
  The log says `traffic: ...` whenever it helps.
- **At the city's edge** (echo.cpp Sample): falling into the water destroys the lines of the hero's swings and the game leaves their addresses at
  0x0050EA30. `src/retail/web_tube.cpp` SwingTube asks for them by their handle, as the game does for any entity; echo.cpp and web_ropes.cpp
  (it had the same) use it. echo.cpp also no longer reads the hero's animation player before knowing that it is still his.
- Checked in the background, some 5 minutes: three falls into the water with new lines after two of them, traffic (8 in a queue at most), an F9
  recording, the red sky. Not checked: long play, Venom and back.
- Installed 2026-12-28 in both folders (exe sha1 356ea2e1, with the video recording and the red sky). Backups: `backup_before_agent/*_before_queue_fix*`.

## Upscaled films (2026-12-28)

- The user's upscaled films (Bink .dat, 1440x1072, "upscaled videolar") in the place of the game's XMVs. `tools/films_hd.py FROM TO` makes
  assets/films_hd/<XMV name>.mp4 (H.264, no sound, 367 MB). Never published. Without a file the game's own picture shows.
- The game still plays its XMV: sound, length and skipping are its. src/retail/films_hd.cpp hooks XMVDecoder_GetNextFrame (0x003BD2ED) and
  takes the frame's time (decoder+0xE4, ms); sdk/runtime/app/films_hd.cpp decodes the MP4 (Media Foundation, on the processor, a thread and 6
  pictures ahead); D3D12Backend::FilmPicture draws picture round(time * rate) for the YUY2 texture. Setting `films_hd`, Graphics page, on.
- Picture i of an MP4 is the XMV's frame i. The shifts, found by comparing all frames: S01 and V08_IGC3 and Marvel 1 left out, Treyarch 3 held at
  the start, the others 0. The XMVs leave out repeated frames, so count by time. The .dat has black columns at the sides: 1428 of 1440 are kept.
- Activision is another cut: its logo comes at the same moment as in the old one (shift -4), the letters before it fly differently.
- No upscaled one: S13_FnBt_IGC1, attract, company, x_men_trailer. beenox_short has no counterpart. Not on Android (syntax checked only).
- Checked in the game: S01 to its end (3240 pictures, 1 late, in step in all its parts), the three logos, a missing MP4, a skip with the MP4
  missing; memory falls back afterwards (586 to 471 MB); 30 fps kept. After that build one change: when the MP4 ends or fails, the last picture
  stays for 15 frames at most. That build (installed) played the first 16 to 19 s of S13_IGC2, V08_IGC1 and V08_IGC3 in step, then the user
  stopped the tests. Not checked: S08 and V09 in the game, a skip while an MP4 plays, a broken MP4, subtitles above it, F9's file, the
  settings line, the films in their missions.

## The people in the city move with every picture (2026-12-28)

- Seen at 60: passers-by looked like a slideshow. Measured (knob `poselog`, tools/pose_rate.py): the body went on with every picture, the joints changed in
  only 58-86% of them at 60 and 36-84% at 120, in jumps. At 30 in every one. Not a budget, distance or number: the same near and far.
- Why: passers-by ("Ped" skeleton, animation vtable 0x00477550) have animations of ready poses, 48 bytes each, 30 a second. 0x001A90D0 works out between
  which two the moment lies and how far; 0x001A9220 then unpacks only the later one (0x001A9650). On the console, at 30, that did not show.
- `src/retail/ped_blend.cpp` hooks 0x001A9650 (one caller): unpacks both and blends, places and angles straight, the three whole turns (hips, +0x50, +0x60) as
  quaternions. The way the body goes (+0xA0 on) was right already and is not touched. At the very end of one that does not repeat: the last pose alone.
- After: new joints with every picture at 30, 60 and 120, step to step 7-9% uneven instead of 195-200%; the standing foot slides 0.44 m/s instead of 1.41
  (60, the stillest of four low joints). Game thread 9.0-9.9 ms with it and without: no difference to be seen.
- The city's own far people (crowd.cpp) blended already. The hero, Venom and Silver Sable have another kind of animation that the game blends itself.
- Left as the game has it: from one animation to another (standing to walking) passers-by change at once, without a transition (their skeleton's blend, 0x001A8EB0, copies).
- Checked in the background: Queens and midtown, 30/60/120, people walking, standing, fleeing from Venom, 11 minutes without an error; both files compile for
  Android (syntax only, no APK). Not checked: a person hit, falling, carried or eaten, thugs and drivers in particular, no limit of pictures, the first story missions.
- Mission 20 (`devgo 17`, At Silver Sable's side) fails as soon as it is loaded when begun from the Developer page, with this change and without (`nopedblend 1`).
- Backups: `backup_before_agent/UltimateSpiderManRetail_before_ped_blend*.exe`.

## The new sea (2026-12-28)

- The console's sea is one flat sheet at y -3 with a sliding, repeating picture (USOcean2, 0x00018850), the last opaque draw of the frame. Setting `new_water`
  (Graphics page, "Water": New / Original, on) draws ours at that very moment instead: d3d::Sea, Backend::Sea, render thread, sdk/runtime/gpu/sea.cpp.
- A round grid about the camera, 256 x 200, made in the vertex shader without buffers; 12 waves of lengths and directions that do not fit into each other,
  so nothing repeats. The pixel shader picks the waves by their size on the screen: flat steps of blue, lines between them of even width, thinner far away.
- Colours by the game's time of day (0x004BED70: 0 day, 1 night, 2 rain, 3 sunset): steps, line, glint; rings in the rain. Three pairs of blue were tried,
  the first is used (`sealook`). The glint lies towards the sun; where the moon is was not found, so at night it is on the sunset's side.
- `assets/sea_shore.bin` (15.5 MB, a metre a step): how far the nearest shore is. tools/sea_shore.py makes it from city_far.bin and the game's own mask
  (0xafc4d683) in a second; run it again after city_far.bin. Foam and rings at quays and pillars come from it, and it keeps water off the land.
  Without the file: the console's water, and no line in the menu.
- The clock goes on in the running game only (SeaFrame(), by seconds, not pictures): the pause and the photo mode hold the water still.
- For a flood: src/retail/ocean.h, SeaSet(level, strength, over_land) each frame or once, SeaCalm() back. Over land the foam at the buildings comes
  from the shifted layers ("How the flood is drawn", Story moments), not from the map, and the game's own height for falling into water stays as it was.
- Left out: true reflections of the city. Left as the game has it: its drifting wisps of foam and the cloudy foam at the feet of quays (particles).
- Android keeps the console's water (sea.cpp is D3D12); all five files compile for it (syntax only, no APK).
- Cost at 1440p (the scene 1920x1440): GPU 0.11 ms at full clock, up to 0.7 from high up while the card idles at a low clock, render thread 0.005-0.01 ms;
  while the shader is new, single peaks of 1 to 1.4 ms. Whole pictures: no difference to be measured.
- Checked in the background: day, sunset, night, rain; quay, bay, high up, 16 places along the shore, no water in the streets there; falling in; pause and photo
  mode (two pictures, no pixel different); the menu line both ways; a clip at 60; it runs at 120; the people's blend still at 100% new joints. Not checked: the
  line in the game's own options, the setting after a restart, evenness at 120, tunnels and basements, long play, the story missions at the shore, Android on a device.
- Installed 2026-12-28 in both folders (exe sha1 7e3d0fa2, sea_shore.bin beside city_far.bin). Backups: `backup_before_agent/*_before_sea*`, sources in `before_sea/`.

## The program's icon (2026-12-29)
- assets/icon/usm.ico (the user's spider logo, cleaned by extracted/logo/logo.py; game art, never share) goes into the exe as resource 1
  whenever the file is there (CMakeLists.txt); without it the exe has no icon. Up to 48 pixels the spider is thicker and taller.
- Never run cmake without LLVM in PATH (tools/agent_scripts/build.ps1 sets it): it wipes build/CMakeFiles, and the next configure
  leaves CMAKE_C(XX)_FLAGS_RELEASE empty. Check that build.ninja has "-O3 -DNDEBUG", else pass both by hand.

## The night of his death (2026-12-29)
- A fifth story moment (`Act::Night`, story_moments.cpp): once per save slot (flag 8), from story step 17 on (after the great escape) or after the end, on foot in the
  street before Peter's house (x -1270.6 to -1247, z -803 to -767), 1.3 s of walking, no mission, event or call near, no car within 9 m, 10 minutes after any other
  moment, only in the classic suit (painted or not). Another costume: it waits. Developer page: "The night at the house", works in any costume and place.
- 0 s all sound off; 0.5 night, fire, mask off, torn suit; 1.0 fifteen people; lines at 1.75, 2.25, 3.02; 3.5 the game's spider-sense effect, all heads go to a point
  behind him; 3.72 "WATCH OUT!"; cut at 4.65, or when the camera is over 100 degrees round, or at pause, death, moving away. Nothing is ever there behind him.
- night.cpp: the people. The game's own 24 looks through CrowdDraw (crowd.cpp) with bones made here: `rig.inl`, lengths from a frame of their own walk, 21 bones, no
  fingers. Seven poses; one person has let the phone sink. Places are tried with rays, twice: at the start and at 0.5 s from where he has come to. They stop him at 1.9 m.
  The game's people and its cars within 34 m are hidden, all traffic stands still meanwhile.
- sdk/runtime/gpu/night_fire.cpp: flames, smoke, sparks, wreckage and phones, made of nothing; their light falls on the finished picture by its depth. Op::Fire, drawn
  after the see-through nodes of the scene the hero is in (nglCurScene when he is listed; the city's scene is another one).
- The first time it stood still for 1.8 s: the torn suit's shader takes 1.3 s to compile. D3D12Backend::Rehearse makes it and Peter's head's on other threads once he
  is in that street; by night the game uses another material, so the day's combiner words are changed to the night's (0xC4C80000 to 0xC1C80000, 0x100C0 to 0xC0).
- assets/night_sounds.bin (tools/night_sounds.py, made on the player's PC from the game's voices: never publish). Without it the night is silent. The fire and the
  spider-sense are synthesized: the game's effect asks for a sound group "spidey_sense" that the hero's list does not have. tools/night_voices.py: all candidates as WAV.
- Checked: begins by walking; pause, photo mode, death, camera round, teleport, into the cellar room, a story mission started (devgo) in the middle; ten times in a row
  (memory the same); painted suit and mask come back; the black suit waits, by the developer page it plays in it, mask on; no picture left out in a 60 fps recording.
  Not checked: Miles, a city call that starts in the middle, the cellar on foot, the real story step (tests let it begin with a knob), Android.
- When it does not begin, a city event is within 60 m of the street, as with the other moments (seen on the map as a red dot), or a car within 9 m.
- The black suit shares a small model of the classic one, so unmasked::SuitSeen() is true in it; the night asks SuitNear(). The basement's "take off mask" still asks SuitSeen().
- The user heard the clip and took the voices as they are. Installed 2026-12-29 in both folders (exe sha1 6d59aba11f99dfac33f1fb82d2b122a78644f22e, assets/night_sounds.bin). Backup:
  backup_before_agent/UltimateSpiderManRetail_before_night.exe.
- Sources before it: backup_before_agent/before_night/. No README line: it must not be spoiled.

## Peter's house, the empty ground floor (2026-12-29)
Step 1 of the plan (extracted/ev/ev_plani4.json): the rooms are walked into by the front door, no cut. src/retail/house.cpp. NOT installed yet.
- Plan axes: u from the front wall back, v from the north wall south, y up; x = -1271.10 - u, z = v - 793.64. Floor 0.79, ceiling 3.89, 17 x 10 m inside.
- Rooms are data: tools/house_plan.py writes src/retail/house_plan.inl (kOpen: air, doors, windows; kSolid: stairs, fireplace; trims, tints). The surfaces are cut from it
  at start in a thread, some 28700 corners. Changing the plan: change the script, run it, build. Slabs() (collision) and the stair ramp are beside it in house.cpp.
- Materials: of the district's own meshes (kFrom), found in the region's list (region + 0x28), so nothing is added to the data. Light: tints per time of day (kTimes), brighter by windows.
- The shell (mesh 0xC2473F6B) is not drawn while the camera is inside; its copy in the far city goes too (View::within). Its steps and rails are copied out of it (Steps; strips: every
  other triangle turned). Its front door is a picture: taken off while our leaf is open.
- Collision: our boxes are put before the player's questions (HouseList), the shell's own are left out (OfShell). A player outside the walls is put back (last good place).
- The game leaves out what stands behind big walls (occluder squares, list at 0x512358, sub_0012D1A0): this house's stand across the rooms and hid the player: taken out while HouseWithin().
- Camera: the basement's RoomCamera with HouseClear; HouseFunnel leads it through the doorway; before a doorway's edge it draws in ahead of it (steps halved); the aim stays below the ceiling.
- No swinging and no web zips inside (is_eligible of both says no). Web shots, ropes, fights and crawling stay.
- City shadows: a stencil pass of its own takes them off the rooms (sdk/runtime/gpu/rooms.cpp). Falling rain is only in the last mission; the free city's rain is light and sky: nothing to keep out.
- Sound: voices outside go through a low pass (900 Hz) and 0.55 while the hero is inside, by how shut the door is (SoundRoom, dsound.cpp).
- Shut: while a mission has the city, cut scenes, the night scene. A mission begun from inside takes the hero away itself; if the district goes, he is put before the door. Red sky, flood, Miles and
  the night do not begin inside.
- Developer page: "The Parkers' house, Queens" in "Go to".
- Cost, uncapped, ms a picture: living room 7.9, before the door 8.1, a street 100 m off 7.8. The build before the house was not measured side by side.
- Checked: some fifteen times in and out; along every wall; stairs; camera round at 12 narrow places (never in a wall; biggest step in 1/20 s 0.9 m); jumps (camera to 3.67); wall and ceiling
  crawl; day, night, rain, sunset; cellar and mask; the night scene and a story mission begun in the street; a mission begun from inside.
- Not checked: "Go home" and the grave ending, a fight or a city event chased indoors, the black suit, Venom, the photo mode inside since the last changes, long play, Android; how the quieter
  city sounds (seen working in the voices' list only, a loudness measurement was no use).
- Pictures and film: extracted/ev/kat1/ (work files in araclar/). Sources before it: backup_before_agent/before_house/ (sdk far_city.cpp is not there: only `within` was added).

## Peter's cellar under the house (step 2 of the house, 2026-12-29)

This replaces the long way down of "Peter's basement": where that section speaks of 15 steps, a landing and g_zone 2, this one counts.
- tools/cellar_plan.py -> src/retail/cellar_plan.inl: which parts of FM_INT_C are moved, copied, cut. src/retail/cellar.cpp reads that
  district's meshes once and draws a raised copy (u -4.35, v +2.69, y +6.37; floor -2.63); the deep room is not changed.
  extracted/ev/bodrum/araclar/cover.py says whether floor, ceiling and walls of the copy have holes (run it after a change of the plan).
- tools/house_plan.py has the low tables (kLow...); house.cpp: g_low cells, stair, cellar door, collision, HouseCellar(). basement.cpp: only the garden steps.
- LowEnd(): the room goes to v 9.4, the hall before the garden steps to 7.84. With one limit for both the player fell through at the south wall.
- A player left free in the deep room for over 1 s is put at the same place of the copy.
- The mask prompt asks SuitNear(): not in the black suit. The walk of the story moment ends in the new hall.
- Frame, uncapped: cellar 4.4 to 7.6 ms, living room 6.1 to 8.7 in the same run.
- Decisions: the game's filing cabinet stands at the plan's place; blackboard at its real 2.53 m; cork board 0.37 lower (pipes);
  boxes and clothes line moved out of the way out. The chest closes the north side of the work desk, as planned: one walks round the south.
- Checked: floor on 97 points, camera at 14 places, stair and garden both ways, mask, black suit, mission 2 begun inside, its cut scene in the deep room, back after it.
- Open: once mission 10 begun from the Developer page in the middle of 11 stayed in LOADING (after 2); the same row 2, 11, 10 then went through, in this
  build and the one before. A change of costume inside puts the player in the yard. Street talk still has subtitles inside. Android: garden doors stay shut.

### The camera on the garden way (2026-12-30)
RoomCamera (basement.cpp) handed over to the game's camera in a straight line, through the house's wall, and WayClear() began the yard 0.2 m inside that wall. Now it goes round the player and stays in sight of them; the open leaves are where they are drawn; soon() draws it in before a corner is reached, come() over some pictures. The snap at the bench was a jump of the test walk: the camera's eye went up to the ceiling with it, now it stays 0.6 m under (g_top). While a box or the menu stops the game our view stays (it was the game's, inside a wall). Slab 6: a jump against the house over the doors went into the wall.
Measured with the agent knob "eyelog 1" (a line for every picture) and extracted/ev/bodrum/araclar/gtour.py, rtour.py, eye.py (12 garden ways, 14 in the house): no picture inside a wall, leaf or the ground. Largest step of a picture beyond the player's own: walking and running mostly under 0.5 m, up to about 1 m when one runs or falls in under the doors' lintel. The scripts' tpgo from outside straight into the cellar falls into the deep room; go to the ground floor first.

## Peter's house, the upper floor (step 3 of the house, 2026-12-30)
Stair head, hall, Peter's room, bathroom, guest room, Aunt May's room. No furniture but Peter's (that is step 4). NOT installed; build/house_upper_ready.exe.
Where an older section speaks of a shut door at the stair's top, this one counts.
- tools/house_plan.py: kUpOpen, kUpSolid, kSwings (five doors: opening, hinge, way, the two rooms), kMid (4.04, parts the floors), windows J to N. Floor 4.19, ceiling 7.19.
- Peter's room is a raised copy of the game's FM_INT_A (district 1006, one mesh 0xDAC8487F), moved by u -0.5, v -0.45, y +1.03: tools/bedroom_plan.py -> cellar_plan.inl
  (python cellar_plan.py > ../src/retail/cellar_plan.inl, in tools/), cellar.cpp (struct Room serves both rooms). The game's own stands across our two floors: it is
  not drawn while the player is free or in the house, and is untouched for the story. A player left in it, free, for over 1 s is put into the copy.
- The game's colours of that room are painted on its corners for no time of day: kPeterTimes tints them for day, night, rain, sunset.
- Doors: open to who walks to them, away from the camera's way, 0.32 s; an open leaf is solid. The camera glides through a leaf that swings into its way, and that
  leaf is not drawn while it is within 0.2 m of the eye (AtEye); the cellar's door the same.
- **District memory.** The city has eight places for districts. Three faults came up when missions were begun from upstairs:
  1. What we keep of district 91 (the house's shell, the door's picture, the lawn) was forgotten only when 1008 went. Written back after 91 had gone, it spoilt the
     district loaded there next, and the game fell. region::set_loaded (0x00144FB0) is hooked: forgotten at once (HouseShellGone, LawnGone).
  2. loaded_regions_cache::add (0x00144A80) collects the unloaded neighbours of all loaded districts in 32 places on its stack, unchecked: a fault of the original.
     Rewritten: the nearest 32 stay.
  3. After a change of hero 1006 and 1008 stayed unlocked for good. Now they are locked again beyond 90 m, in missions too, unless the game itself unlocked them.
- Agent: knob "tale" 1 = as if a story mission ran and had Peter's room for a scene. eyelog has the five doors and the cellar's at its end.
- Decisions: no door at the stair's top (the plan shows an open way); doors 2.25 m high like the game's; bathroom door and Peter's walls at the game's own places (centimetres
  off the plan); window J as large as the game's own; our leaves instead of the game's painted ones; no lamp added in Peter's room; hatch to the attic drawn, shut.
- Checked: 20 walks upstairs, cellar stairs, garden ways, front door: every picture's eye against walls and doors, none inside (extracted/ev/kat2/araclar: utour, rtour,
  gtour, eye); pushed and jumped along all walls, nobody out; all 19 missions begun from upstairs, none fell (17 is lost at once when begun from the Developer page, from the street too: he is not near Sable); day, night, rain, sunset; no swing or zip; uncapped 4.6 to 10.7 ms upstairs, 8.5 to 10.5 below.
- Not checked: a real cut scene in Peter's room (no mission begins in one; which has it was not found): only the state, with the knob. Venom, black suit, fights and city events chased
  upstairs, photo mode, long play, Android.
- Known: at tight corners the camera comes near his back and looks down; steps of up to 0.65 m at a doorway's edge now and then. Jumping down the garden steps: 1.7 m once (outdoors).
- When a test script is stopped by `timeout`, python lives on under Windows and goes on pushing the stick: araclar/kill.sh.
- Pictures and film: extracted/ev/kat2/. Sources before it: backup_before_agent/before_upper_floor/.

### Up and down in the rooms (2026-12-30)
The user: in the house and the cellar the view went up when pushed down. Two faults in RoomCamera's input, both older than the upper floor:
- The mouse's up and down were turned round (basement.cpp, sign of mouse_y). Left and right were right.
- The pause menu's invert options (game +0xC0, +0x3D4 left/right, +0x3D5 up/down) did nothing inside: the axes at self+0x20 and +0x50 hold the stick as it is pushed, the
  original applies the options after reading them (0x000B293A). camera.cpp now does so before it calls RoomCamera.
- By a wall the search for a height with room could stand still, swing 55 degrees or go a little the wrong way: it tried heights at steps from the one asked for, and its fallback forgot
  that one. Now room behind (up to 1.6 m) less 0.6 m for each radian off, over fixed heights: what is chosen moves only the way the player turns.
- A low angle eases back while walking, as a steep one does: it had kept the camera near him.
- Measured in street, living room, upper hall, Peter's room, cellar, yard; mouse and stick, four ways; the menu's options off and both on; the mouse's own off, left/right on, both on: the rooms go
  as the street in each. Change-over at the front and garden doors, both ways: up and down as in the street. Tools: kat2/araclar/turn.py, sweep.py, over.py. Knob "caminvert" 1 to 4; "mouse" now obeys the invert settings.
- Not a fault of this: a camera teleported out of a tight corner to the yard swings the wrong way until it is out (the build before too); on foot it does not.
- Open, in the build before too (each some 7 times): hopping in the cellar's corner before the garden steps (u 21.6, v 7.8) the camera steps up to 0.85 m; coming up the garden steps
  it is for up to 5 pictures in the house's upper wall (u 22, v 10, y 6; seen in 3 of 12 walks), as it goes over to the game's camera. The test walker gets stuck in that corner now and then.
- Sources before it: backup_before_agent/before_room_camera/. Exe: build/house_camera_ready.exe, the same as house_upper_ready.exe.

## Peter's house, furniture and light (step 4 of the house, 2026-12-31)
Every room of the plan's lists furnished, the cellar's south side lit. NOT installed; build/house_furnished_ready.exe (sha1 6577671290c3f6a166f4d95f622732bb0a0d1a78).
- **Where it comes from**: tools/furniture_plan.py writes src/retail/furniture_plan.inl (what is drawn) and furniture_things.inl (what holds the player and the camera, small lamps). Change a
  place or a size there, run it, build. TAKES: objects of the game's own rooms, read at run time out of the player's data/packs/amalga_xb.pak (sofa FG_INT_A, chairs and table DG_INT_A,
  bath's basin and toilet HG_INT_A, bed, lamps, purple curtains of Mary Jane's room LF_INT_A, Peter's bed, chests, blue curtains FM_INT_A, fridge, cabinet, bookcase, TV FM_INT_C). QUADS: what
  the game has not got (kitchen, bathtub, low tables, mantel, frames, rugs' places, tiles), flat pieces with the game's own pictures.
- **furniture.cpp**: reads and lights it on house.cpp's thread (0.3 s, 16,700 triangles, 77 parts, 55 pictures), one mesh a floor. The game's own 2K pictures apply by themselves (matched by content).
  Two layouts that cost a crash each: a section has the material's name at +0 and its address at +4; a material the picture's name at +0x1C and its address at +0x20 (+0x10: 7 solid, 0xB seen through).
  256-colour pictures have red first in the file, and several may share one ("DDSM").
- house.cpp: Lighten() knows the small lamps (kGlows); kTimes brighter by day, darker with warmer lamps by night. Walls and light still use the empty rooms' cells: things are boxes besides (InThing for the camera).
- cellar.cpp: three more of the game's own fluorescent lamps at v 8.1 (COPIES and LAMPS of cellar_plan.py), their light added to the painted corners (Shine). The game's own cellar is untouched.
- **Doors upstairs**: the open leaf no longer holds who is in the doorway: it left some 10 cm to pass. The bathroom's door goes shut when somebody is behind it: with the tub there they were shut in.
- From the street through the open front door the stair's top showed sky; the upper floor is drawn then too.
- Agent: knob "eyego" 1 with eyex/y/z and looku/v/w (city x, y, z): drawn from there.
- Checked: 12 walks in furnished rooms on all floors (20,000 pictures, no eye in a wall or a thing; the bath's corner found there was then mended); every upper door both ways, 29 of 30 passed, the
  30th could not be repeated; floor space worked out with a body 0.3 to 0.4 m wide in radius: nothing cut off; missions 3, 5, 8, 10, 12 begun from Peter's room; garden way; street by day and night as before.
  Frame time in eight places, mean 8.3 ms, empty build 8.6 ms: no difference beyond the scatter (single readings 5 to 10 ms).
- Not checked: other missions with this build, a cut scene in Peter's room, photo mode inside, fights indoors, Venom, black suit, jumping on every thing, long play, Android, other resolutions, playing from a disc image.
- Known: walking straight at the camera in narrow places it passes through his head for a picture or two (black); at the front door the camera once stepped 1.36 m; the garden steps' two camera steps
  above are still there. The hall's mirror is a picture, not a mirror. Fire and TV do not move.
- Pictures (hepsi.jpg), film (ev_gezisi.mp4; 3 s of the test walker standing at a wall cut out), test scripts: extracted/ev/esya/. Sources before it: backup_before_agent/before_furniture/.
- A test's cp to an exe still in use fails without a word: boot.py now compares the two files (one round of pictures had shown the old build).
- Which build was checked: the last change (upstairs door leaves) came after the pictures, most walks, missions 3, 8, 12, the frame times, rain/sunset and the street comparison. On the final exe: every upper door, bath
  corner, May's room, garden way, film, missions 5 and 10. In the film's walk 3 of 5,026 pictures had the eye in or at the front wall while entering by the front door.

### The camera at the front door and in narrow places; the kitchen (2026-12-31)
build/house_final_ready.exe (sha1 622ab2c9bd7be61f8f971d567f343f3241aa4caa). NOT installed. Sources before it: backup_before_agent/before_final/.
- **Front door**: the game's camera is stopped by the house's front, and ours took over only once he was in. RoomCamera (basement.cpp) now begins before the open door (up to 2.2 m, sooner at a run),
  goes round him from the one place to the other as at the garden doors (HouseFunnel only for what is left), and stays ours in a jump there. The door opens from 3 m (was 2.3). HouseClear took the
  street for wall while the door was less than half open. The eye goes over the rails of the front steps.
- The game moves its camera once more after its mode placed it: ours began up to 0.9 m from what was seen. g_seen/g_lag: it sets out from the drawn place (garden way too).
- **Near him**: RoomHides (basement.cpp, asked in crowd.cpp): he is not drawn while the eye is within 0.36 m of one of his bones, again from 0.46 m. The game's own "how solid" number does nothing
  to a body, so no fading. Before that the camera goes up over him quicker, and with no room, the player not turning it, a little to the side. Agent knob "nohide" 1 = as before.
- soon(): on a doorway's edge the way ahead is looked for beside it.
- **Kitchen**: cooker and hood .35 m further from the window (its boards and valance hung over by 4 to 20 cm), the hood's shaft ends in a collar at the ceiling. The fridge is right: the line on its side is
  the game's picture, broken up only at the tests' 640x480; the cellar's own fridge shows the same, at 1280x720 it is whole (mutfak_bar_buyuk.jpg).
- Checked: front door in and out, walk, run, slanting, camera behind and before him: straight and running no picture in a wall, no step over .2 m but in a hop. Slanting into the living room's opening .5 to .8 m
  once or twice (1.9 before). Six walks in the house, upper doors 29 of 30, bath corner, garden way. Directions by turn.py, options off and both on: as the street. These ran one small change (the rails) before
  the final exe; on the final exe: film (3,640 pictures, none in a wall, no black one), kitchen pictures, missions 3, 5, 8, 12 begun from Peter's room.
- Open: the garden steps. Eye in the upper wall: not seen in some 20 walks, not aimed at. Hopping down them the camera still steps up to 1.3 m, .5 to .65 m at a run.
- Not checked: cut scenes in the house, photo mode inside, unmasked Peter, Venom, black suit, fights indoors, Android, long play, frame time, night at the front door.
- Pictures, film, scripts: extracted/ev/son/.

## The house is Peter's, the cellar Spider-Man's (2026-12-31)
build/peter_home_ready.exe (sha1 ec0166637a9501aa76fd38188ce5193230510db5). NOT installed, not committed. Sources before it: backup_before_agent/before_peter_home/. All in src/retail/peter.cpp, its head tells the rules.
- **Change of hero in place works**: the mission manager's own switch ([0x507A78] +0xD0 name, +0xF0 0) to the pack `peter_parker` (hero kind 3). add_player takes the place from whoever stands in world+0x230:
  a thing of ours with his matrix stands there meanwhile (PeterPlace). The game puts the new one 1 m higher: put back. Under .5 s of black; health goes with him.
- **Peter**: the game's own data give him no swing, zip or web; crawl, wallrun, dodge, kick, punch and grab are off by the same switches (loco_allow_...). He runs and jumps as the game has it. His idle is Spider-Man's crouch,
  so he waits upright by our own pose (Upright in unmasked.cpp), only where he is ours; a mission's Peter is the game's.
- **Doors**: front door from outside and stair door from below open to kind 3 only, garden doors to 1 and 3, from inside everything to everybody. Lines on the screen say why (Turkish, English).
- **Key**: black button / R short = mask, held .45 s = clothes. In the cellar, or outdoors on his feet, unseen, nothing of the game's within 25 m. Not in the rooms, not before the doors.
- **Unseen**: eyes of the street's people (the game's, ours, drivers) and all who can be hurt, 26 m, 75 degrees to either side, 3.5 m all round, a free line to head or middle. Asked 10 times a second only while it matters; .3 s to be
  seen, .7 s to be unseen. With the mask off and seen, in the rooms, or near an event the hands put it on; swinging and climbing at once (rules since changed, next heading).
- **Back to Spider-Man by force**: mission, running event, death (after the game's return), one of our story scenes asked for (it waits for the suit), a load. In the house he is then put outside. The costume he had comes back, painted too.
- **Saves**: the costume's name in game_settings (+0x480) is swapped for the suit's while the game writes. A load in the middle of play runs no loading state: PeterGone in game_settings::load_game. The game itself starts a loaded
  black suit as the classic one when it has to bring a new hero; not ours.
- **A mission begun as Peter** left his name in the settings afterwards: PeterFrame gives it back.
- **Pause menu, unlockables**: those pages take the city's districts out of memory, and he was put into the yard. Now he comes back to where he was, in the dark (PeterLost). A costume chosen there as Peter is kept for the next change.
- **Cellar stair**: its ramp ended flush with the floor's edge; at 120 pictures a second a walking Spider-Man (Peter too) stuck there. Both stairs' ramps now end 4 cm over it (house.cpp kOver).
- Tried: cellar, up, front door out and in, down (Peter); Spider-Man stopped at stair and front door, out by the garden; Venom stopped at the front door, line at garden doors, let out from inside; street (seen), roof, alley; mask off then
  seen, jump; missions 1 and 2 as Peter from yard, living room, 3 (Venom's); death as Peter and Spider-Man; save as Peter (black suit in the file) and load; black suit, Peter costume, painted suit; costume from the pause menu as both; cellar
  and night scenes, the night against the old exe; 3 min as Peter on a roof; film.
- NOT tried: a mission the city begins by itself near Peter, a city event or race that begins while he is Peter (the rule is there), a real cut scene as Peter, Venom walking at the garden doors, fights with the mask off, the black button on a real
  controller, photo mode as Peter, long play, Android (compiles without Peter; not built), frame time.
- Known, older: walking (not running) up the garden steps towards the camera he slides back at the second step, the same in house_final_ready.exe; turning the camera or running helps. The world's picture is grey while
  the camera is against the house's back wall in the yard (z about -783.4), the same there. Peter, walking while the camera was turned, stuck at the cellar stair's door (u 11.2) in two film takes, one of them with the new ramps; 21 such walks after that (13 with the camera turning, 7 of those recording) went through. Not explained.
- Film and pictures: extracted/ev/peter/.

### The mask's hands and the jump (2026-12-31)
First in build/peter_home_ready.exe sha1 a9a2f0c4aa389b1ce93aaf92fc176f0de1a95372 (a newer one: next heading), replaces ec016663..., NOT installed, not committed. Sources and the exe before it: backup_before_agent/before_mask_jump/. src/retail/unmasked.cpp, a little of peter.cpp.
- **Fault**: with the mask off, .6 s in the air ("high up") or being seen began the hands' movement in the middle of a jump. Being seen was also taken for true while it was not known yet.
- **Now**: the hands move only for one who stands or walks quietly (g_quiet in Body()): on the ground, no jump, web or blow for .6 s, not hit for .8 s, under 3.5 m/s. A plain jump does nothing to the mask. Seen in the air: he puts it on after
  landing if he is still seen. A swing, a wall or a rope: it is on at once without hands. On the ground with no quiet moment for 1.5 s, or hit while seen: on without hands.
- **Cut short** (Quit()): jump, blow, web, hit or run during the movement: arms go back to the game's within .09 s, the mask whole: putting on ends on; taking off ends as it was if the hands had not reached the face yet, else off.
- **Keys**: a short press waits up to .8 s for a quiet moment; in the air neither key is read and no words are shown. Changing clothes also waits for free hands.
- The player's controller (hero+0x8C) has 0x34 bytes for each button as the game has it mapped, how far down at +0x30 jump, +0x64 web, +0x98, +0xCC, +0x100 the others; +0xC the mode (1 ground, 2 crawl, 3 swing, 5 fall, 6 and 7 jump).
- Tried: jump short, held and running, unseen and seen; off a roof into the street; jump early and late while putting on and taking off; blow, hit (health taken by a knob) and web during it; swing from a fall; key and clothes in the air; cellar.
- NOT tried: a real fight with the mask off, a real key or controller, black and painted suit, 30 and 120 pictures a second, web ropes, missions again with this exe.
- The test knobs maskkey/clothkey wait until they are asked for: given in the air they act after landing; the real key is dropped.
- Film: extracted/ev/peter/maske_ziplama.mp4 (22 s; the change of place before the swing is the test's), scripts in testler/maske/.

### DLC: KRAVEN'S LAST HUNT on the title (2026-12-31)
build/peter_home_ready.exe (sha1 4314fb681d028c44fef003f60160dbdad1ce408e): this and the mask's hands. NOT installed, not committed. Before it: backup_before_agent/before_dlc_line/.
- options_page.cpp: a line between GAME CREDITS and SETTINGS, there only once the last scene was seen in any slot. The box had room for a sixth line: nothing was made bigger. Asked each time the list comes (OnActivate).
- **StartKravensLastHunt()** is where that game would begin. Now it shows COMING SOON / ÇOK YAKINDA in the list's own box; any button, a click anywhere goes back. A button comes to the menu twice in one picture (its own handler and
  OnAnyButtonPress): g_soon_at lets only the first count.
- **Remembered** as a line `ended 1` in story_moments.txt, written when the scene is over or when the title finds flag 2 in an old file; a new game or an overwritten slot does not take it away. Older files lack it and read as before; an
  older exe ignores it and drops it at its next writing. A scene shown from the Developer page does not count.
- Developer page: "DLC line on the title", not saved. EXIT GAME starts the program anew for the title, so the switch goes along as the environment variable USM_DLC_LINE. Agent knob `dlcline 1`.
- For tests: after EXIT GAME the new process is not the one in pid.txt: `agent.py stop` does not end it, and two games then share cmd.txt.
- Tried: no file, flags without 2, old file with 2 in slot 2, only `ended 1`; the scene's last part played through, EXIT GAME, the line there; slot 1 saved over with no flags, the file keeps `ended 1`; Turkish, English; 16:9, 4:3; the
  controller's buttons (by the agent) and mouse; CONTINUE, NEW PROFILE, LOAD, CREDITS, SETTINGS open what they did; the switch.
- NOT tried: a new profile played to its first save (its overwriting was imitated), a skipped scene, a real controller, Android.
- Pictures: extracted/ev/peter/8_ana_menu_dlc.png, 9_cok_yakinda.png; scripts testler/dlc/.
