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
| `goals` | the city goals' key (Tab on the keyboard; src/retail/goals_key.cpp) |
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
- `USM_AGENT_SIZE=2560x1440`: the hidden window's size (default 640x480), for `uishot`. Set `width` and `height` in
  dist-test/settings.toml to the same, or the game's picture stays 640x480.
- `USM_LOADTRACE=1`: `loadtrace:` lines when an NFL pack read starts and completes (src/retail/load_trace.cpp)
  and from which guest code an alertable wait runs APCs (kernel/threads.cpp).
- `USM_LOG_ALL=1`: no flood limit in the log (the same message over 100 times in 10 s is otherwise left out).
- `USM_TIMESCALE=x`: the guest clock runs x times as fast (app/main.cpp).

### knobs (`set KNOB VALUE`, default 0)
- `caminvert N`: sets the pause menu's camera invert options: 1 none, 2 left/right, 3 up/down, 4 both (it stays in the copy's save).
- `tale 1`: as if a story mission ran and had unlocked Peter's room (src/retail/basement.cpp).
- `camlog 1`: a `camlog:` line per lookaround camera frame (mouse turning flags, camera and target position);
  `camhold -1`: the mouse camera without its count spreading and 250 ms hold (src/retail/camera.cpp).
  `camreach -1`: the distance a wall took is not given back, as the game does by itself, to compare. The camlog line has `dist` (before the
  walls), `want` and `goal` (as far as there is room).
- `filmlog 1`: each upscaled film picture drawn and the game's own frame, 64x48 luma each after the number (int32), to agent/film.raw.
  Environment `USM_FILMS_HD=path`: another films_hd folder. A story film at boot: `skip_intro_movies = false`, `FILESWAP=Marvel_Logo=S01_FaPr_IGC1`
  and that film's MP4 there as Marvel_Logo.mp4. The log has `films_hd: NAME: N pictures shown, N late`. sdk/runtime/app/films_hd.cpp.
- `menu 1`: the F1 settings menu (F1 / Back+Start) stays open; `menutab N` shows page N
  (1 Display, 2 Graphics, 3 Audio, 4 Controls, 5 Language, 6 Game, 7 Video); `menurow N` picks its Nth line.
  sdk/runtime/app/menu.cpp. Look at it with `uishot`. `press` commands reach the open menu too (d-pad, a, b, lt, rt).
- `uilog 1`: a `ui_4k` line in out.txt for each newly uploaded texture of a size the 4K interface pack has: its hash
  and whether the pack has it (sdk/runtime/gpu/ui_pack.cpp, made by tools/ui_upscale.py).
- `pomoff 1`: no surface depth (parallax occlusion mapping), to compare in one run; `pomdepth X` and `pomlight X` times
  its depth and its relief light (-1 for none). sdk/runtime/gpu/shaders.cpp kPom, maps by tools/tex_height.py.
- `nofar 1`: the game's own boxes in the distance instead of the whole city (sdk/runtime/gpu/far_city.cpp), to compare
  in one run; `farover 1`: the whole city drawn over the game's own districts instead of behind them, to see whether the
  two are alike; `farlog 1`: its triangles, objects and CPU and GPU time in out.txt.
- `tpx X`, `tpy Y`, `tpz Z`, then any new value of `tpgo`: the player put there (metres, y up; the start roof is -1280 17
  -788, midtown 0 120 0, Central Park's south end 100 150 -900). `tplog 1`: where the player is. `tod N`: time of day, 1 day, 2 night, 3 rain, 4 sunset. src/retail/far_city.cpp.
  Peter's basement: `-1293 2 -778` is on the lawn before its cellar doors, which open; walk towards -z: down the steps to
  -1293 -4.9 -790, through the doorway to -1293.4 -4.9 -792, then +x down to the room at -1287 -8 -792. `basement:` lines in
  the log say which zone the player is in. A message box over the game stops it: `press a`.
- Peter's house (src/retail/house.cpp): `tpgo` to -1273.6 1.6 -790.7 is in the hall, -1266 1 -791 before the door. `housedoor X`: the door that far open (0: by itself).
  `houselog N`, each new value: the collision boxes about the player; -1: the walls the game hides things behind. `voicelog N`: the voices that sound, with the house's damping.
- `foehealth X`: everybody's health but the hero's at most X of 1; `tpfoe N`, each new value: the hero put beside the nearest of
  them (`foe at` in out.txt), to win a fight by script. src/retail/suit_damage.cpp, far_city.cpp.
- `oldprotect 1`, set right after the start: the kernel's old answer about page protection, with which the game never gave
  its vertex memory back (NOTES.md, "Memory full in the cut scenes"), to compare.
- `crowdlog 1`: `crowd` lines each second: the cars and people near and how many of ours are drawn, plus each one taken from
  the game (`given`) or handed to it (`taken`). `nocrowd 1`: the game's own traffic and people only; `nopeople 1`: its own
  people only. `crowdtwin H`: each of the game's cars once more as our far model, H metres higher, to compare them.
  `crowdlook N`: all our people look like the game's Nth (1 on). `carlog N` (any new value): the parts of each of the game's
  cars and people; `crowddump N`: the roads and lanes to agent/roads.bin, and from then on what each car and person near is
  drawn with. Environment `USM_CITY_FAR=path`: another city_far.bin (its walks.bin is beside it). src/retail/crowd.cpp.
- `trafficlog 1`: a `traffic:` line each second (time a step takes, the lights, cars, standing ones, lane changes); `2`: each
  of the game's cars with its driver too, a `waits:` line for those that stand, and the city's own within 60 m.
  `nominds 1`: the game drives its cars alone, to compare. src/retail/crowd.cpp, far_traffic.cpp.
- `packlog 1`: a `pack` line for each upscaled picture read from its pack or a loose file: its folder's kind (interface, bc7: tex_2k,
  bc4: tex_pom), hash, KB, ms from asking to ready. sdk/runtime/gpu/ui_pack.cpp.
- `uilog 2`: writes every texture as it is uploaded from then on to agent/tex/<hash>_<size>_<format>_...bin (raw level 0;
  sdk/runtime/gpu/ui_pack.h Dump), to find a picture the pack misses.
- `padart N`: the button pictures of 1 Xbox, 2 PlayStation, 3 keyboard and mouse (0: by the setting and the device
  in use, Xbox in agent mode). In the game's text (src/retail/button_pictures.cpp, see it with `shot` in the pause
  menu) and the settings menu (`uishot`).
- `mmlog 1`: `mm:` lines in out.txt from the mouse in the game's menus: the line or icon walked to, each press and
  why, why a walk ended. `mmdump V` (any new value): the next frame's strings (position on the grid, size, scale,
  colour, text address, font, text) and quads (rect, a hash of what they show) to out.txt. src/retail/menu_mouse.cpp.
- The sea (src/retail/ocean.cpp, sdk/runtime/gpu/sea.cpp): `oldsea 1` the console's water whatever the setting says; `sealevel M` metres added to its
  height (-3), `seastrength S` added to the waves' strength (1), `seaflood 1` water over land too (all three as SeaSet() does it); `sealook 1|2` the two
  other pairs of blue; `seatime T` holds the waves at second T; `sealog 1` size, CPU and GPU time in out.txt (`sea:`), 2 also each scene's see-through part, after which a flood is drawn; `seashader N` each new value
  compiles the shader again, from the file in `USM_SEA_HLSL` where that is set. Environment `USM_SEA_SHORE=path`: another sea_shore.bin.
- `seaback N`: how far the console's water (not the new one) is pushed back, in steps of the depth buffer (default 100, -1: not at all).
- `lag 1`: each `press` and `cursor` that moves a menu's highlight writes `lag read A drawn B shown C` (ms from the
  command until the game reads it, draws the highlight elsewhere, and has presented that).
- `mminject 1`: the menu mouse presses through the controller, as before, a line at a time.
- `oldoptions 1`: the pause menu's OPTIONS shows the game's own seven lines instead of our pages, and the title screen's
  list has no SETTINGS (options_page.cpp).
- `menukey VK`: that key is down for a waiting key binding (`set menukey 75`, then `set menukey 0`: K).
- `rtdump N` (any new value): the small pictures the game drew into (512 or less, such as the player's shadow) ->
  `agent/rt_<data>_<w>x<h>.bin`, BGRA rows (sdk/runtime/gpu/d3d12.cpp Present).
- `hudshow N`: shows widgets in play without playing up to them: 1 the message box (with a text, animated in and out by
  the game's own calls), 2 the race meter, 4 the chase meter (both only where the mission loaded them), 8 the
  fe_track_and_field gauge, 16 the timer; add them up. src/retail/wide_ui.cpp.
- `perf N`: the performance display whatever the settings say: 1 small, 2 detailed, -1 off (0: the setting; F2 steps it in
  play). See it with `uishot`. `perflog 1`: its numbers and verdict as a `perf:` line in out.txt twice a second, while it
  is up. sdk/runtime/app/perf.cpp.
- Video recording (sdk/runtime/app/recorder.cpp, NOTES.md "Video recording"): `reckey N` / `mickey N` press F9 / F8 at each new value; `recq N`
  the quality (1 low system to 4 best quality) and `recbig 0|1|2` the size (1x, 1.5x, 2x) whatever the settings say; `recmic 1` the
  microphone on. In agent mode it is made up (short tones), the real one is never opened, and the files go to `<dir>/videos`.
  `rectest 1`: a white picture and a tone at each whole second, `python tools/video_sync.py FILE` tells how far apart they are.
  `recnoroom 1`: no graphics memory left; `recfull 1`: the disk is full. out.txt has `recorder:` (notices) and
  `recorded` lines (size, rate, pictures left out and repeated).
- `suitdmg X`: the suit torn by X (0 to 1, -1 whole) whatever the health, with `suitflow` (fresh blood) and `suitblood` (how
  much), in the pause too; `health X`: each new value sets the hero's health, of 1. src/retail/suit_damage.cpp.
- `allcostumes 1`: the costume page's six costumes unlocked, nothing stored. src/retail/costume_page.cpp.
- Web ropes (src/retail/web_ropes.cpp): `ropekey 1` holds the rope key (0 lets go; under 0.25 s is a tap), `ropeleft 1` and
  `roperight 1` shoot from that hand while it is held, `ropereel` -1 pulls in, 1 lets out. `ropeat` 1, 2, 3: a shot goes to the
  nearest moving car, enemy or passer-by wherever the camera looks. `ropetie N`, each new value: a rope from the hero's feet to
  `ropex` `ropey` `ropez`, `ropeslack` longer than straight (0.2 is 20%). `ropelog N` prints the hero's state (on 0 none, 1 walks,
  2 hangs, 3 by one hand) and every rope to out.txt; `ropeclear N` takes all away.
  `ropecam D`: the camera D metres from the hero, `ropecamyaw` degrees round them (0 behind, 90 their right), `ropecamup` metres
  higher, to see the poses close (0 off).
- Story moments (src/retail/story_moments.cpp): `momgo N`, each new value, by its last digit: 2 the red sky, 3 the way down the
  cellar and all after it, 4 the words, 5 the dark, 6 the grave, 7 the flood (from
  where the hero stands: over 28 m, or it ends at once; `momhold 1` keeps the water up), 8 the night at the house (put into the street if he is not there), 9 stops. `momat T` holds the grave scene at T seconds (0 lets go; its
  steps are the key tables above PoseGrave). `mombody N`, each new value: where hips, head, hands and knee are, about the grave.
  To see when they begin by themselves: `momstory N` the story's number instead of the save's, `momdone 1` the story is over,
  `momseen N+1` what was seen (N: 1 sky, 2 end, 4 flood, 8 night, added up; it also forgets the 10 minutes between two moments), `momwait S` seconds of calm instead of 45 (flood: 17).
  The night: `momnight 1` lets it begin by itself wherever the story is, `momhold T` keeps it at T seconds whatever the camera does (with `ropecam`, to look at
  it from all sides), `momalong X` how far the stick may go, `firelog 1` the fire's and the shaders' numbers.
  Roofs with a good view: 33 51 29.5 looking 0.73 -0.3 0.61 (a crossing), 97 51 125.5 looking 0 -0.24 0.97 (an avenue).
  `momlog 1` also says how much of the picture would be water (`moments water`), once the hero has stood still for 5 s. `momlog 1`: `moments part` lines
  (part, free, story, seen, slot, goal); 2 also the script that is loaded. `momwav N`, each new value: 30 s, or N if that is more, of all sound into
  agent/moments.raw (stereo floats, 48000). The tests write dist-test/story_moments.txt.
- Saves of the PC version (src/common/pc_saves.cpp), no knob: files in `<dir>/pc_saves/` come in at the start, `pc saves:` lines in the log say
  what became of each; delete `pc_saves/imported.txt` to have them again. `python tools/pc_save.py --info FILE ...` says what a save holds.
  A finished story to test with: convert a finished PC save into a copy of `hdd/` of your own.
- Peter without his mask (src/retail/unmasked.cpp): `maskkey N`, each new value: the key that takes it off or puts it on, as `press black`;
  in the basement (`tpgo` above: 1 to the doors, 2 to the steps, 3 into the room) or outdoors unseen (the roof -1280 17.8 -788 always is).
  `clothkey N`, each new value: the same key held, he changes clothes. `peterlog 1`: twice a second who he is, who sees him, where; `heroswitches N`: what the game lets him do;
  `herosuit N`, last digit 1 to 6 a costume, 7 Venom, by the mission manager; `peterkeep B`: bits of the switches Peter keeps (src/retail/peter.cpp). `momlog 3`: which script variable makes the city busy.
  `maskat T`: the hands stay at T
  seconds of their movement (0 lets go; it changes at 0.44, all is over at 1). `unmasklid X`: the eyes shut by X (0 to 1, -1 open,
  0 he blinks by himself), `blinklog 1` a line for each blink with its time, `masknojoint 1` the suit's own neck joints. out.txt has a `mask on, WHY` or `mask off, WHY` line for each change.
- `dlcline 1`: the title's DLC line before the story is over (src/retail/options_page.cpp). EXIT GAME starts a new process that `stop` does not know.
- Developer page (src/retail/developer.cpp): `devkey N`, each new value: F4, which opens and closes it in play; `developer 1` lets it work whatever the setting says. `devgo N`, each new value: story mission N of
  its list, 1 to 19; 99 back to the own story. Not while a cut scene or film runs: `press start` first until the pause menu comes.
- Miles (src/retail/echo.cpp): `echoask N`, each new value, by its last digit: 1 how much is kept (with `echolog 1` each piece), 2 the last piece is
  shown now (from `echofrom` s, `echoahead` m off, `echoup` higher), 3 he goes, 4 the piece being kept ends, 5 a sighting is due now. `echotime X`:
  every wait X times as long (0.01). `echofirst`, `echonew`, `echolong`, `echoshort`, `echoroom`: other first swings, new part, longest and
  shortest piece, bytes. `echokeep 1`: pieces are not used up. `echostay 1`: he does not go by the rules. `echopin M`: held M metres before the
  camera (`echoside`, `echoup`), with `echonear 12` or he wears the hero's costume. `echocheck 1`: each piece is replayed and compared, `echolog 2`
  says where he is.
- `queuetest N` (src/retail/traffic_queue.cpp), each new value, by its last digit: 1 a car is put into the first lane's queue at place -1 and taken
  out, 2 thirty times at its end. `noqueuefix 1`: as the game does it; it falls then.
- `photogo N`, each new value, in the photo mode: the camera `photodist` metres from the hero, `photoangle` degrees round from
  their front, `photohigh` above their middle, looking `photolook` above it. src/retail/photo_mode.cpp.
- The photo mode (pause menu, `press up` from its first line, `press a`): `photopage N` opens the panel's Nth page (1 camera,
  2 focus, 3 light, 4 colour, 5 filter, 6 frame, 7 scene), `photorow N` holds the choice on its Nth line (0: free). The
  pad's buttons and sticks, `mouse`, `cursor`, `click` and `wheel` work in it; `press x` takes a photo (photos/ beside the
  exe, `photo NAME WxH saved` in out.txt some seconds later), `press y` hides the panel. `photodepth 1`: the world's depth
  in place of the picture, a stripe each doubling of the distance. `photolog N`: each new value writes the camera and the
  renderer's targets. sdk/runtime/app/photo.cpp, src/retail/photo_mode.cpp.
- `fps N`: another frame rate than the settings' `frame_rate` (0: the setting), app::Pace. Movies and loading stay at 30.
  `tplog 3`: ten times a second in agent/out.txt, for scripts that steer: `at` the player, `ahead` and `from` the camera.
  `tplog 2`: each frame, in the log with its time: where the player is, `step` (the seconds the logic got and those that
  passed) and `hitstop` (the slowed frames after a heavy blow). Run with USM_LOG_ALL=1. `hitstop N`: each new value is
  such a blow. src/retail/frame_wait.cpp, far_city.cpp.
- `freeturns 1`: turns of the game's loop that show no picture do not wait at another frame rate than 30, as before the fix:
  the first mission stays in LOADING after its comic cut scene. src/retail/frame_wait.cpp. The test:
  `python tools/agent_scripts/first_mission.py dist-test build/UltimateSpiderManRetail.exe 60 [freeturns=1]`.
- `allcovers 1`: every comic cover of the unlockables page shows as found (src/retail/covers.cpp); the save is not touched.
- `textas N*1000+M`: line N of the game's texts reads as line M, to see any line in a box at hand (`textas 783794` with the
  save hint of the message log open anew; numbers: extracted/texts/game_texts.tsv). src/retail/game_texts.cpp.
- `skipsound 1`: a skipped cut scene leaves its script's lines sounding, as the game does by itself, to compare
  (src/retail/cut_scene_skip.cpp; with `sublog 1` it says `cut scene skipped`). `skipearly 1`: story films can be skipped in their first 3 s too.
- `sublog 1`: `sub start` and `sub stop` lines for every sound, with its hash, its length, how far it is and `words 1` when it
  has a subtitle; `2`: each change of a source's state too. `subtest 1`: a long subtitle stays on. Environment
  `USM_SUBTITLES=path`: another subtitles.tsv. src/retail/subtitles.cpp.
- `ailist N`: everybody who thinks N times over in the game's list of 32 (0x005122B0), to see that it holds; `ailist -6` in a
  street writes it without a limit, as the game does: the crash of 2026-12-25. `ailist: N think` in out.txt is each new
  highest number. src/retail/crowd.cpp.
- `skinlog 1`: every matrix the hero is drawn with, picture by picture, to agent/skin.bin (one file a run): a pose of the game's for tools/papers_models.py.
- `poselog 1`: the joints of everybody drawn, with every picture, to agent/bones.bin (0 stops; one file a run); `python tools/pose_rate.py FILE [v]` says by
  kind and distance in how many pictures they changed and how evenly. `nopedblend 1`: passers-by without the blend between two poses, as the game does
  it, to compare in one run (src/retail/ped_blend.cpp). A street with people: `tools/agent_scripts/crowd_street.txt` after city.txt.
- `crowdspeed 1`: every two seconds, how fast the game's own cars and people went (src/retail/crowd.cpp).
- `quadraw 1`: every frame while set, the raw 25 dwords of each 2D quad 20-60 wide and 25-70 high (icons) as
  `quadraw` lines in out.txt (src/retail/wide_ui.cpp).
- `meshlog 1`: `wideui:` lines for the 2D panels' meshes (the health bar's and mini-map's frames) and the mini-map's
  viewport, where they are and where they go (src/retail/wide_ui.cpp).
- `mapsync -1`: the points of the mini-map and the big map, and the marks over enemies ("!", reticle), placed as before 2026-12-28, off their places on 16:9, to compare in
  one run (src/retail/wide_ui.cpp).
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
