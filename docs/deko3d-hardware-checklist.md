# deko3d renderer: status and hardware checklist

deko3d is the default renderer in v1.0.0. This checklist records the development
builds, experimental settings and earlier test results. The production build
uses the verified defaults and ignores `deko3d.ini`.

## Builds

| Build | CMake | Purpose |
|---|---|---|
| deko3d release | `-DBNX_RENDERER=deko3d` | the renderer as intended |
| deko3d validation | `-DBNX_RENDERER=deko3d -DBNX_DK_VALIDATE=ON` | links `libdeko3dd`, which reports API misuse through the device callback (logged as `[deko3d] error/warning`) |
| OpenGL | `-DBNX_RENDERER=gl` | reference for comparisons |
| deko3d development | `-DBNX_RENDERER=deko3d -DBNX_FINAL=OFF -DBNX_DEV_ROOT=sdmc:/switch/Barnyard-NX-dev` | the console benchmark build: reads the game's data from `sdmc:/switch/Barnyard-NX/Data`, writes its saves, log, `graphics.ini`, `deko3d.ini`, CSV and profiles only to `sdmc:/switch/Barnyard-NX-dev`, and shows as "Barnyard-NX (dev)". Checked under Ryujinx: a full run left the release folder's files and `Save/savedata.by` unchanged |
| deko3d LTO | `-DBNX_RENDERER=deko3d -DBNX_LTO=ON` | console A/B only; slower under Ryujinx |
| deko3d -O3 | `-DBNX_RENDERER=deko3d -DBNX_O3=ON` | console A/B only; within noise under Ryujinx, 4% larger |

## Runtime switches: `deko3d.ini`

`deko3d.ini` lives in the data root, next to `graphics.ini`. It holds `key=0/1`
lines. A missing file means the defaults. The chosen values are logged at boot
(`[deko3d] Options: ...`).

| Key | Default | What it changes |
|---|---|---|
| `zcull` | 1 | ZCull on the queue (`DkQueueFlags_DisableZcull` when 0) |
| `colourcompression` | 1 | `HwCompression` on colour targets and swapchain images |
| `depthcompression` | 1 | `HwCompression` on depth targets |
| `tiledcache` | 1 | Maxwell binning (`dkCmdBufTiledCacheOp(Enable)`), flushed before every barrier; 0.85 ms less GPU time on the console |
| `lateacquire` | 1 | the swapchain image is acquired when first drawn into (the resolve), after the scene is submitted: the GPU starts the frame 1.3 ms after it is released instead of at the next refresh |
| `flushsubmits` | 1 | `dkQueueFlush` after every submit |
| `pacing` | 1 | 1: each frame starts at a display refresh (a thread on the vsync event); 0: the swapchain's acquire paces the game (frames queue ahead, 65 ms input to display) |
| `pacephase` | 12000 | µs after the refresh at which the frame starts (pacing=1); the image is shown at the refresh after the next and is not queued before the next one, so every frame is shown the same 33.3 ms - phase after its release (21.3 ms at 12000). 0: shown at the next refresh, 16.7 ms, but the GPU has only what is left of the refresh after the frame's logic |
| `pacedrain` | 1 | pacing=1: when the system's queue held an older image for 30 frames in a row, one release waits a refresh more |
| `benchhour` | -1 | with bench=1: the game's clock is set to this hour (0-23) once it runs, to measure evening and night scenes. Development only |
| `hitchms` | 25 | frames over this and 1.5x the median of the last 32 are logged as a `[hitch]` block with the frames around them (bench) |
| `pacingstats` | 0 | `deko3d-frames.csv` (per-frame stages, GPU times, queue, input to display) and the `[pacing]` lines without `bench` |
| `bench` | 0 | per-frame timings to `deko3d-bench.csv` in the data root, a `[taskbench]` line (CPU ms per scheduler task) every 600 frames and a `[renderbench]` line (CPU ms per phase of a world frame) every 600 world frames |
| `readback` | 0 | debug: every 600 frames, logs four back-buffer pixels (`readback`) and a trace of that frame's target binds, clears, fullscreen passes and per-draw textures |
| `profile` | 0 | samples the main thread's program counter about once a millisecond into `profile-NNN.txt` (15,000 samples per file); `python tools/profile_report.py Barnyard-NX.elf profile-*.txt` names the hot functions. On the console the samples are unbiased. Under Ryujinx they are not: a guest thread only pauses at the JIT's block and loop boundaries, so small loops (the sphere cull, matrix multiplies) collect far more samples than their real cost |
| `clocks` | 1 | logs the CPU, GPU and memory clocks (`[clocks]`, through clkrst) at start-up and after each `[dkbench]` line, so a benchmark shows it ran at stock clocks. Ryujinx has no clkrst: "not available" |
| `submitdraws` | 32 | draws recorded before the command list is submitted, so the GPU starts on the frame. 32 since the open-world runs: the GPU waits less for the scene (256 left it idle about 1.5 ms a frame behind the sky capture's submit) |
| `packedcull` | 1 | the static instances' and trees' visibility loops read a packed array built once (bounding sphere and locator section per object) instead of every object's locator, model and every visible section range each frame. Same tests, same order, same floats. 0 = original loops, 2 = run both every frame and log any difference (`[packedcull] verify`), 3 = alternate them every 300 frames and log both times (`[packedcull] A/B`) |
| `prefetch` | 1 | the engine's software prefetches (`Toshi/TPrefetch.h`): two packets ahead in each order-table list (the mesh and skeleton instance), the next material of a flush, the next bone's keys in skeleton animation. A prefetch only asks for a line and is never read as data, so it cannot change any result. 0 = none. Within the noise under Ryujinx, whose JIT runs on the host's caches: the console decides |
| `shaderresolve` | 0 | the full-size MSAA resolve is a fullscreen triangle that averages each pixel's samples (`texelFetch`) into the back buffer, instead of the 2D engine's `dkCmdBufResolveImage` (1.14 ms on the console) and the Full barrier after it; a scaled scene still uses the 2D engine. Same image under Ryujinx; off until the console confirms it with colour compression on and off (look for blocky corruption) and measures it against the 2D engine |
| `skydefer` | 1 | the sky's draws are recorded and replayed after the opaque scene, at the far plane (depth range 1..1, LEQUAL, no depth writes), so its blended fullscreen layers are shaded only where the sky shows; the replay comes before the first draw that isn't opaque and depth writing, or any clear, rebind, barrier, resolve or present. Same image under Ryujinx (0.39/255 against the original order). 0 = drawn first, as before; 2 = captured and replayed at once (debug) |
| `grassfronttoback` | 1 | the grass layers of a mesh are drawn top shell first and the base last, so the lower layers fail the depth test behind the blades above and write nothing (the grass is alpha tested, depth written and unblended: same image in either order; used only when `IsDrawOrderFree()`). Same image under Ryujinx in the instanced and the per-layer path (0.47 and 0.30/255 against the original order, two original-order runs differ by 1.28 from the wind) |
| `deferclear` | 1 | the scene target's start-of-frame clear waits: the world viewport's full colour and depth clear takes its place, so the 1080p 4x MSAA target is cleared once a frame, not twice (0: the earlier double clear). Same image under Ryujinx (mean difference 0.07/255) |
| `gputimers` | 0 | with `bench=1`, a GPU timestamp after each order-table flush that drew something and after each phase of a world frame; `[gpupass]` gives the GPU ms since the previous mark, so the passes add up to the GPU frame (a gap where the GPU waited for commands lands in the pass after it). Ryujinx writes no real timestamps: all 0 there |
| `earlyalpha` | 0 | the HD lighting skin shaders (trees, characters) test alpha straight after the base texture, so a discarded fragment skips the four lighting fetches. Off: after a discard in part of a 2x2 quad, the other pixels' lighting fetches take derivatives across lanes the GPU may treat differently, so equality is not proven. Under Ryujinx the image is within run-to-run noise (0.90/255 against 0.86) |
| `grassinstancing` | 0 | each grass mesh's base and shell layers (up to 6) in one instanced draw instead of a draw a layer: the layer is the instance, its offset and UV scale come from a table built with the original float steps, the shell textures sit on stages 1-5 with stage 0's sampling. 0 = a draw a layer (the previous shader binaries, byte for byte). Race start: 262 -> 173 draws a frame, but more GPU time than a draw a layer; off by default since the open-world runs |
| `autobench` | none | `autobench=<part of a minigame name>,<variant>` starts that minigame from the first main menu with morning, clear weather and the boy cow, for repeatable runs. `autobench=bike,5` is the Whole World Bike Race. Press A on the instructions card to start |

## Instrumentation

Every 600 frames the log gets a `[dkbench]` line with average, p99 and maximum
for each of these:

- frame time (present to present), plus the count of frames over budget
  (the swap interval's budget plus 10%);
- CPU time from BeginScene to submit;
- time spent waiting for the GPU fence;
- GPU time for the whole frame;
- GPU time for the 3D scene, measured up to the MSAA resolve.

The `[dkstats]` lines carry counts: draws, binds, uploads, barriers, ring peak
and heap use.

With `bench=1`, each frame becomes one CSV row:
`frame,frame_ms,cpu_record_ms,gpu_wait_ms,gpu_frame_ms,gpu_scene_ms,draws,barriers`.

Ryujinx does not emulate GPU timestamps (they read about 0), and its frame
times are host-bound. Only console numbers mean anything.

## Fixes from the audit (not visible in Ryujinx)

- **MSAA sample positions.** `dkMultisampleStateDefaults` puts every sample at
  the pixel centre, which would make 4x MSAA do nothing on the console. The
  standard positions are now loaded with `dkMultisampleStateSetLocations`.
  `alphaToCoverageDither` is off, matching Plume.
- **`Usage2DEngine`** is set on images the resolve reads or writes (scene
  colour, resolve image, swapchain). The debug library requires it.
- **Barriers.** A Fragments barrier now comes before the resolve, which reads
  render output through the 2D engine. A Full barrier comes after it, with an
  image-cache invalidate only when the result is sampled.
- **Barrier split.** Descriptor-only changes (new textures, anisotropy) now
  invalidate without waiting (`DkBarrier_None`). Copy-engine uploads still use
  a Full barrier.

## Viewport constants (the green screen): fixed

**Symptom:** with MSAA 4x at 100% resolution, minigame screens after the
first (Joy Ride, Cow Tipping, the Mud Jumpers results) showed only a flat
colour: the fog green, or the night blue at night. Only clears reached the
screen.

**Cause:** the vertex shader's `ViewportConstants` block (half-pixel size,
used by every draw) was allocated from the per-frame ring, but written again
only when the viewport size changed or after a fullscreen pass. At 100% with
MSAA there is no scaling pass, so later frames bound a ring address that other
data had since overwritten, and every vertex landed off screen.

**Fix:** the block is written once per frame, the first time a draw needs it
(commit `66b6cba9`). It costs one 256-byte ring allocation a frame.

**Found with** `readback=1`: the pixels and the op trace showed the clears
landing and every draw missing.

## Ryujinx results (deko3d branch)

| Check | Result |
|---|---|
| Validation build: boot, menus, gameplay, minigame, level unload | 0 validation errors or warnings |
| Enhanced: 60 FPS, 100%, 150% distance, AF16, MSAA4 | renders correctly; settings logged as applied; in-game menu reports the Enhanced preset |
| Live preset switch Enhanced → Performance (83%, no MSAA, AF off) | applied immediately, scaled path correct, 60 FPS |
| Docked ↔ handheld | swapchain 1920x1080 ↔ 1280x720 (earlier run) |
| Languages | all 7 menu languages switch live (EN-UK, EN-US, NL, DE, IT, ES, FR); accented glyphs correct |
| Campaign | new profile, chapter card, intro cutscene with subtitles, cow/skin/name choice, first gameplay |
| Saves | Load Game of an existing profile; quit to the menu and reload |
| Minigames | all of the Antics debug list, see below |
| Weather | heavy rain in the campaign (forced in a local test build): drops, splashes, grey sky, leaf storm; 0 validation errors |
| Options | Audio sliders and Cancel, Invert Camera Y, Language (German, including the Graphics menu), Graphics presets applied live and saved to `graphics.ini` |
| Save file | after loading a profile, playing and changing the language and back, `savedata.by` is byte-identical |
| Handheld | swapchain 1280x720, scene target 1066x600 at 83%; Enhanced at 60 FPS in Mud Jumpers; docking mid-game switches to 1920x1080 with 4x MSAA |
| OpenGL vs deko3d, farm spawn, Original preset | mean difference 2.17/255, 0.88% of pixels over 24 (foliage sway and JPEG) |
| OpenGL vs deko3d, farm spawn, Enhanced preset | mean difference 2.05/255, 0.92% of pixels over 24 |
| OpenGL vs deko3d, main menu | mean difference 0.71/255 |

Audio was not audible in this capture setup. The log shows no FMOD errors from
the renderer change.

## Terrain holes (v0.90.0 and v0.92.0): fixed in both renderers

The holes were blue gaps in the ground that appeared and vanished as the
camera turned.

**Cause:** an ARM64-only bug in the world visibility tree, not in either
renderer. `CellSphereTreeLeafNode::End()` aligned the address of the next tree
node to the size of a pointer:
- on the 32-bit PC game that is 4 bytes, which matches the TRB data;
- on ARM64 it is 8 bytes, so after about half of the leaves the next node was
  read 4 bytes off.

**Why it depended on the camera:** the misread only affected the walk of a
subtree that is entirely inside the view frustum. That walk read garbage and
skipped the remaining cell meshes. Whether a subtree is entirely visible
depends on the camera angle.

**Measured on the farm,** by simulating the old walk next to the fixed one in
the same frames: the old walk dropped meshes in 74% of fully visible sweeps.

**On deko3d,** forcing the old walk drew garbage meshes across the whole
screen, so the bug would also have been visible there.

**Fix:** align to the data's 4 bytes (commit `6c5e1569`). No other runtime
reads of TRB data use the pointer-size default.

**Draw calls:** about the same as before (about 300 to 390 at the farm). The
restored cells were always meant to be drawn.

**Verified in Ryujinx:**
- slow 360° camera sweeps at the spawn, the farmhouse corner, the yard between
  the barns and the clothes-line garden;
- Original (100% distance) and Enhanced (150%);
- no holes in the fixed build.

**Not reproduced:** I could not reproduce the holes in Ryujinx with the
unfixed build at those spots. Since the old walk read garbage, what it skipped
depends on memory contents, so behaviour can differ between the emulator and
the console.

**On the console:** run the same sweeps between the chicken coop and the
farmhouse (top-right of the compound) on the fixed build.

## Original PC game as reference

On the unmodified PC game (800x600, 4:3), the following match our port in
lighting, colours, shadows and HUD:
- the main menu;
- the first campaign cutscene frame;
- the farm spawn.

The PC install folder was unchanged after the run.

## Long session (Ryujinx, Enhanced, 60 FPS limit)

- The image and buffer heaps stay flat at 96/128 MiB and 10/32 MiB.
- The command ring peak stays at 7.2 MiB.
- 0 renames grow and 0 uploads repeat.
- The in-game clock passed into night, and the night lighting rendered.
- 30 minutes and 66,000 frames: no errors, no growth, about 360 draws a frame
  at the farm.
- Leaving the farm for Gopher Golf brought the image heap down from 96 to
  88 MiB, so level unloads free their textures.

## Minigames and debug menus (Ryujinx)

At Enhanced (60 FPS, 150%, AF16, MSAA 4x) after the viewport fix, each was
played past its instructions screen:
- Chicken Launch (launch meter, flight, reset);
- Gopher Golf, Nine Holes (tee shot, ball flight, the gopher's overhead
  camera);
- Joy Ride (Follow the Kids, Race track 1);
- Mud Jumpers (gameplay, results, high-score chart);
- Pool (break shot);
- Bike Race (Whole World Race);
- Chasing Chicks;
- Veggie Patch Defender (cutscene and gameplay);
- Cow Tipping;
- Milk Bar (serving, coins, glasses HUD);
- Barnyard Darts (aim bars, throws, scoring);
- Chicken Coop Defender;
- Sharp Squirter.

**Barnyard Darts crashed** as soon as the aim HUD was drawn: the HUD canvas
found its owner by subtracting the 32-bit offset `0x14` (commit `161360b2`).
This bug is also in v0.92.0, so Darts likely crashes there too.

- Preview Terrains in the debug menu is an empty stub, carried over from the
  PS2 version; it loads nothing.

## Console benchmark kit

`python tools/make_bench_kit.py build-switch-dk-dev OUT_DIR` writes the kit: the development build, the Enhanced
`graphics.ini` (60 FPS limit, 150% distance, high grass, 100% resolution, AF 16x, MSAA 4x), one `deko3d.ini` per
run (base twice, profile, prefetch off twice, early alpha, grass instancing off, packed cull off, ZCull off, each
compression off, tiled cache on, 512 and 1024 draws a submit) and `RUNBOOK.txt`. It refuses a build without
`BNX_DEV_ROOT`. `python tools/dk_bench_report.py RUN [RUN_B]` turns a run's log and CSV into average, median, p95,
p99 and worst frame, CPU recording, GPU frame, the share over 16.67 ms, the clocks (flagged when they are not the
stock docked ones), and the GPU pass, CPU phase and flush times, or the change between two runs.

## On the console (needs approval before any access)

1. Boot the deko3d release build at the Original preset, docked. Check the
   legal notice, intros, menu, Load Game and the farm.
2. **MSAA:** at Enhanced, compare the cow's silhouette and the fence edges
   against MSAA off. Edges must be smoother. If they are not, the sample
   positions are not taking effect.
3. **ZCull and decals:** look at depth-biased decals (shadows under
   characters, ground marks) at `zcull=1`, then at `zcull=0`. Missing decals in
   4x8 blocks means ZCull must stay off.
4. **Compression A/B:** run `colourcompression=0` and `depthcompression=0`,
   one at a time. There should be no visual change, and the GPU ms shows the
   gain.
5. **Tiled cache A/B:** `tiledcache=1`. Look for corruption, then compare GPU
   frame and scene ms.
6. **Benchmark:** with `bench=1`, play 10 minutes each of Original 30 FPS,
   Original 60 FPS and Enhanced 60 FPS, docked and handheld. Keep the
   `[dkbench]` lines and the CSV, and compare them with OpenGL's FPS counter at
   the same spots.
7. **Soak:** 30 minutes of Enhanced 60 FPS with the chosen ZCull setting. GPU
   loss is the failure seen in other ports.
8. **Validation build:** a short run; the log must show no `[deko3d] error`.
9. **Questions Ryujinx cannot answer** (its frame times are host-bound):
   - Bike Race, Whole World Race: about 36 FPS here, waiting on the host GPU.
   - Menus with the farm behind them (Load Game, Options, minigame variants):
     40 to 41 FPS here on deko3d and 37 to 38 on OpenGL, so not a deko3d
     regression; about 15 ms of CPU recording for about 366 draws.
   - Heavy rain: one small dynamic mesh per drop (about 60 extra draws and
     renames a frame), as in the original. Only measured in the validation
     build, which is slower.
   - The cost of MSAA 4x at 1080p, and whether Enhanced holds 16.67 ms.

10. **First benchmark session (the bottleneck question).** One build, the
    deko3d release with `bench=1`, `autobench=bike,5` (Whole World Bike Race,
    start line, Enhanced). Steps, each about two minutes after the race starts:
    1. Docked, Enhanced 60 FPS: keep two `[dkbench]`, `[taskbench]` and
       `[renderbench]` windows, and check that `[clocks]` shows CPU 1020 MHz
       and GPU 768 MHz. "GPU frame" against "CPU record" answers
       GPU-bound or CPU-bound for deko3d.
    2. The same with `profile=1` added: keep the `profile-NNN.txt` files of
       the race. On the console the samples are unbiased, so
       `tools/profile_report.py` names the real CPU hot spots.
    3. One at a time: `zcull=0`, `colourcompression=0`, `depthcompression=0`,
       `tiledcache=1`. The change in "GPU frame" is each feature's gain or cost.
       Then `submitdraws=512` and `submitdraws=1024` against the 256 default.
       Then `grassinstancing=0` and `packedcull=0` against the defaults
       (CPU record and GPU frame), and a look at the grass beside the track
       with each.
    4a. **GPU passes:** `gputimers=1` with step 1's settings. Keep two
        `[gpupass]` lines: they rank the GPU's work by pass (world, skin, grass,
        glow, resolve, GUI) and show gaps where the GPU waited for the CPU.
        Then the same with `earlyalpha=1`: the skin pass's time, and screenshots
        of tree foliage edges against `earlyalpha=0` (they must match).
    4b. **Prefetch:** `prefetch=0` against `prefetch=1`, two runs of each, the
        whole bench window ("CPU record" and `[flushbench]`, `anim` in
        `[renderbench]`). Keep it only if the difference is larger than the two
        runs of one build differ. `[memcensus]` gives the lines one frame's
        flushes read.
    4. Graphics options: MSAA off, then resolution 83%, then back to Enhanced.
       These are measurements only; the preset keeps MSAA 4x at 100%.
    5. Handheld: the same as step 1.
    6. OpenGL v0.92.0 at the same start line with its FPS counter, for the
       comparison.

    7. Compiler builds: the LTO and -O3 builds above, step 1 only, same spot.
All of this runs at stock clocks. No overclocking.
