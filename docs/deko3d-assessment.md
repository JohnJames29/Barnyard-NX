# deko3d renderer: architecture and feasibility assessment

The deko3d branch started from v0.92.0. This document records the migration, comparisons with the OpenGL build
and hardware measurements. v1.0.0 defaults to deko3d. OpenGL remains available as a reference build.

## 1. Current renderer (audit)

**Layers**

- `Toshi/Source/Platform/GL/TRenderInterface_GL.cpp` (`TRenderGLInterface`, about 2,900 lines) is the only file that calls the GL API during gameplay. The other callers are window setup (`TWindow_Switch`, `TMSWindow`), screen capture (`TRenderCapture_GL`) and the legal-notice screen (`TLegalNotice_Switch`).
- `OpenBarnyard/Source/Platform/GL/*` holds the game's shader HALs: World, Skin, Grass, FX, Line, Sys, StaticInstance and the GUI renderer, about 4,500 lines.
  - They talk only to `TRenderGLInterface`, through roughly 60 methods in a Direct3D 8 style: `SetZWriteEnable`, `SetTexture`, `SetSrcBlend`, `SetAlphaRef`, `SetTransform`, `SetShaders`, `DrawIndexed` and so on.
  - They never call `gl*` directly.
  - GL types appear in them only as handles (`GLuint`) and enums (`GLenum`).

**State model**

- The game sets D3D8-style render states.
- `ApplyDesiredState` / `UpdateRenderStates` compare them with a state cache and issue the GL calls just before each draw (`PrepareDraw`).
- Samplers are cached by filter and address mode (`GetSamplerState`).

**Shaders**

- There are 7 GLSL programs: fixed-function, font, world, skin, grass, FX and line. They share one prelude, `s_szShaderCommon`.
- Skin has 4 variants: `HD_LIGHTING` and `INSTANCED`, alone and combined.
- Every program also has a `NO_ALPHA_TEST` twin.
- Constants:
  - The `Constants` uniform buffer, filled with `SetVec4InVSBuffer` and uploaded by `FlushConstantBuffers`.
  - The `ViewportConstants` buffer (the half-pixel offset).
  - Samplers `g_Texture0..N`.

**Geometry**

- Static vertex and index buffers: `CreateBuffer` / `UpdateBuffer`.
- An immediate ring: `CopyToImmediateBuffer`, `DrawImmediately`.
- A strip batcher: `AddStripToBatch` / `FlushStripBatch`.
- Skinned meshes upload bone matrices as constants. `SetSkeletonInstance` selects the skeleton.

**Textures**

- DDS DXT1/3/5 is uploaded compressed when `GL_EXT_texture_compression_s3tc` is present, and decoded to RGBA8 otherwise.
- Everything else is RGBA8, with mips from `glGenerateMipmap`.
- Anisotropy goes through `SetAnisotropy`.

**Frame**

- `BeginScene` → order tables (`FlushOrderTables`) → `EndScene`.
- Graphics options (Switch):
  - With a render scale below 1, or MSAA, `BeginSceneTarget` draws the 3D scene into an off-screen RGBA8 + D24S8 target, optionally multisampled.
  - `EndSceneTarget` then does a blit resolve and a blit scale to the back buffer, and the GUI draws on top.
  - The Original preset draws straight to the back buffer.

**Present**

- EGL on `nwindow`, swap interval 2 by default (`BNX_SWAP_INTERVAL`).
- Dock changes are seen in `AApplication::OnUpdate` → `ARenderer::ChangeDisplay`.

## 2. Performance evidence so far

From the user's Switch OLED test of v0.92.0, at stock CPU clocks:

| Preset | Limit | GPU clock | Result |
|---|---|---|---|
| Original | 30 | stock | stable 30 |
| Original | 60 | stock | 40–52, sometimes 60 |
| Original | 60 | 537 MHz (GPU-only overclock) | stable 60 |
| Enhanced | 30 | stock | mostly 30, drops to 20–25 |
| Enhanced | 30 | 614 MHz | stable 30 |

Raising only the GPU clock removes the drops. **The game is GPU-bound on the console**, and for Original at 60 the shortfall is roughly 15–30%.

No frame-time histograms or GPU timings exist yet. Without them, the split between GPU work and driver or CPU time is an inference.

The clocks of 537 and 614 MHz are above the handheld stock clock (at most 460 MHz) and below the docked one (768 MHz), so these runs were most likely handheld at 720p. This is an inference.

### CPU cost of a frame (deko3d build, Ryujinx, 2026-12-13)

With `bench=1` the log has a `[renderbench]` line: the main thread's time in each phase of a world frame, averaged over 600 frames. Ryujinx runs the game's ARM code through a JIT and its GPU timestamps are not real, so these are proportions, not console times.

Bike Race, Whole World Race, start line, Enhanced (1080p, MSAA 4x, AF 16x, distance 150%), steady state, about 270 draws per frame:

| Phase | ms | What it is |
|---|---|---|
| flare | 3.3 | `ASunFlareEffect::Render` calls `FlushOrderTables`, so the draws of everything queued before it (models, terrain, trees, instances) are recorded here |
| instances | 3.0 | `AInstanceManager::Render`: per-instance visibility and distance blending, then one model render per instance |
| trees | 1.6 | `ATreeManager::Render` |
| terrain | 0.9 | terrain sections and gates, queued |
| anim | 0.6 | model and attached object animation |
| gui | 0.6 | HUD |
| sky | 0.4 | sky dome |
| fx, particles, flush, glow, models, begin, overlay, resolve | 1.7 together | |
| **CPU record total** | **12.2** | |

Game logic outside the renderer (collision 1.3, sound 0.6, units 0.5, camera 0.4, game states 0.4 and smaller tasks) adds about 3.5 ms. The frame took 27.8 ms, of which about 10 ms was waiting for Ryujinx's host GPU.

So on the main thread the renderer is about 80% of the CPU time, and within it the cost is per object: instance culling and the recording of a few hundred draws. Physics and gameplay are small.

### What the emulator can and cannot rank (2026-12-13)

Work per world frame at the same start line (`[renderbench]` counters): 1082 instances tested, 653 within range, 100 drawn; 372 trees tested, 312 within range, 33 drawn; about 270 draws.

- **Sampling under Ryujinx is biased.** The profiler (`profile=1`) put 12.8% of all samples in `TRenderContext::CullSphereToFrustumSimple` and 7.6% in `TMatrix44::Multiply`. The cull is about 60 instructions (six plane tests); 965 calls a frame are roughly 0.05 ms on a 1 GHz Cortex-A57, not 3.6 ms. A guest thread only pauses at the JIT's block and loop boundaries, so small FP loops collect samples far beyond their cost. Phase timers and work counts are the usable emulator signals; the same profiler gives unbiased samples on the console.
- **Already in place, so not open items:** colour and depth compression, ZCull (no Zcull invalidate anywhere, so the copy bug other ports hit does not apply), tiled cache as a switch, MSAA resolved by `dkCmdBufResolveImage` straight into the back buffer at 100%, state caching for program, vertex layout, buffers, textures, blend, depth and rasterizer, constants in a ring, consecutive world strips merged into one draw.
- **LTO (`BNX_LTO`):** slower under Ryujinx with the same work (instances 4.4-4.7 ms against 3.2-3.5). Off; a console A/B candidate.

### CPU pass on the emulator (2026-12-14)

Same start line and preset as above. Each change was measured on its own against the build before it, with the same work counts, and every change keeps the image.

**Where the draws come from.** Counters in the shaders (`bench=1`, `[renderbench]` meshes/packets lines) show that the static instances and trees are drawn by the skin shader, not the world shader: 121 instance meshes, 35 trunks and 53 foliage meshes are skin packets. Of 215 skin packets, 212 are opaque single-bone meshes and already go through the instanced skin shader (one draw for up to 20 consecutive packets of the same mesh), giving 63 draws. 34 of those draws ended because the next packet was another mesh and only one mesh came back later in the same flush, so the 63 draws are about one per distinct mesh: instancing by mesh is as far as it goes without drawing different meshes in one draw. The world shader's 141 packets (terrain) already merge consecutive strips with the same transform into one draw (104 of 141 merged).

**Changes kept:**

| Change | Measured (emulator, proportions) |
|---|---|
| Packed visibility data for static instances and trees (`packedcull`, verified identical output over 9000 frames with `packedcull=2`) | instance culling 1.83 → 0.38 ms, tree culling 0.62 → 0.20 ms (A/B in the same run, `packedcull=3`) |
| Grass layers as instances of one draw (`grassinstancing`): each grass mesh was a base draw plus up to five shell draws | draws 262 → 173 a frame, texture binds 162 → 86, constant uploads 221 → 122 (80 → 62 KiB), grass recording 0.83 → 0.33 ms, time in the backend's draw calls 1.53 → 1.15 ms |

The grass shader's per-layer binaries are byte-identical to before (`grassinstancing=0` gives the old path). Screenshots of the two paths differ by 0.63/255 on average with no pixel over 24/255, spread as much over untouched tree foliage as over grass: that is the wind animation's time between runs, not the drawing.

**Main-thread render time now** (sum of `[renderbench]` phases before the GPU wait): about 7.4 ms, against 12.2 ms on 2026-12-13. The order-table flush (`flare` phase, 2.5 ms) splits as `[flushbench]`: world 1.1 ms for 141 packets, skin 1.2 ms for 215, grass 0.3 ms for 27, sys 0.3 ms for 5.

**Measured and not kept:**

- **`-O3`** (`BNX_O3`): CPU record 7.20–7.42 ms against 7.41–7.70 with `-O2`, inside the run-to-run spread, for a 4% larger executable (14.86 against 14.28 MB), which costs instruction cache on the A57. Off; a console A/B candidate with LTO.
- **LTO** (`BNX_LTO`): see above, off.
- **Texture formats:** the game's DXT1/3/5 textures already stay BC1/2/3 on the GPU. The remaining RGBA8 ones would only shrink by a lossy re-encode, which is out.

- **Vertex-cache reordering and front-to-back sorting:** both change the order in which triangles reach the depth test. With depth test on, equal-depth fragments (coplanar decals, overlapping terrain strips, the grass shells' base layer) then resolve the other way, so the image is not guaranteed identical. ZCull already rejects hidden blocks early. Not done, as the brief requires the original rendered result.

**GPU memory and uniform traffic** (`[dkstats]`, race start): images 91 of 128 MiB, buffers 10 of 32 MiB, constant ring peak about 9 MiB, 62 KiB of constants uploaded a frame.

### Render thread: feasibility

The main thread records every draw. Two ways to move work to an idle core:

1. **Defer the order-table flush.** `FlushOrderTables` (2.5 ms of the 7.4) turns packets into draws. The packets point at data the next frame's update changes: skeleton bones, the model-view matrices held by the packets, material state and the shaders' static colours. A render thread would need a copy of everything a packet reads, taken at the end of the frame, or a one-frame delay with double-buffered game objects. Large change, and every shader's `Render` would have to stop reading globals.
2. **Replay a command list.** The backend's calls (state, constants, draws) go into a small list that a second thread turns into deko3d commands. This only moves the backend's own cost (about 1.2 ms of draw calls plus state and constant handling), which is the cheap part of the work.

On the emulator neither is justified: the render thread would take at most about 2.5 ms off the main thread, and the frame is set by the GPU wait. It becomes the next CPU step only if the console's `profile=1` run shows the main thread, not the GPU, setting the frame time.

### Memory and GPU pass (2026-12-14)

Reviewed against Chansey's memory predictor (renut_nx_ultimate_base, `docs/memory-predictor.md`), renut-nx's
`docs/deko3d-renderer.md`, LM-NX's `docs/HowToDeko3d.md` and devlog, and Thorhax's deko3d case study. renut_nx_ultimate_base
and renut-nx are GPLv3, so only their measured ideas are used here, written anew; LM-NX is MIT and Thorhax's
reference is CC BY 4.0. No code was copied.

**Memory prefetching.** The predictor's lessons that carry over to a native engine: ask only at fixed distances
along walks whose pointers are already live, ask for loads and never for stores, the first lines into L1 and the
rest into L2, and never read through a guessed pointer. Its learned logs and tables lost on the console, and a
second search at stock clocks gained nothing, so nothing of that kind is used. Barnyard's walks differ from an
Xbox 360 recompilation's: the hot loops are a few hundred packets and bones a frame, not a large object graph.

- `[memcensus]` (bench=1) counts what one frame's order-table flushes read through the packets: 1778 distinct
  64-byte lines (111 KiB) at the race start: 911 of packets, 647 of meshes, 122 of materials, 105 of skeleton
  instances. That is 3.5 times the A57's 32 KiB L1 and 5% of its 2 MiB L2, so most of these reads are L1 misses that
  can hit L2 if the frame's other work has not pushed them out. Whether they reach the memory is the console's to show.
- Prefetches written (`Toshi/TPrefetch.h`, switch `prefetch`): two packets ahead in each material's packet list (mesh
  and skeleton instance), the next material of a flush, and in `TSkeletonInstance::UpdateState` the next bone's
  keys at the key the animation used last. Every address comes from an object the loop is about to use.
- Not done: the instance and tree culls already read packed arrays in order (the hardware prefetcher's case); the
  terrain's visibility tree is small; prefetching the bone matrices a skin packet uses needs the mesh's bone list,
  one more dependent load, for 105 skeletons a frame.
- Under Ryujinx `prefetch=0` and `1` are within the noise (CPU record 7.47-8.32 against 7.52-7.92 ms): the JIT runs
  on the host's caches. Kept on (a few instructions a packet, no effect on results); the console A/B decides.

**Shader census** (`nx/tools/dk_shader_census.py`: GPRs from each DKSH header, instructions from uam's raw output):
every stage uses 23 registers or fewer, so register count never limits occupancy (64 warps). The fragment stages
are 36-125 instructions. The generic alpha test cost about 26 of them; rewritten as a mask test (the GL function
less GL_NEVER is a 3-bit mask of below/equal/above), it is 3-4 instructions shorter in every alpha-tested shader
(world 81 -> 77, grass 66 -> 62, HD skin 77 -> 73). The result is the same for every function, reference and alpha,
NaN included (checked over 2535 cases); screenshots against the previous shaders differ by 0.77/255, below the
0.86 two runs of one build differ by.

**Early alpha.** renut's largest single GPU gain was running the alpha test before the rest of a fur shader. Here
the grass, world and plain skin shaders already test alpha before fog, their only later work. The HD lighting skin
shader (trees, characters) fetches four lighting textures before its test; `earlyalpha=1` moves the test before
them. Off by default: lanes discarded in part of a 2x2 quad may change the derivatives of the other lanes' fetches
on the console's GPU, so equality is not proven. A console A/B with screenshots of foliage edges.

**What the references found that is already in place or does not apply:**

- ZCull on, with no copy into a depth target (renut's invalidate-after-copy case does not arise).
- Colour and depth compression on; tiled caching a switch (`tiledcache`) for the console.
- MSAA resolved by `dkCmdBufResolveImage` straight into the back buffer: no copy.
- 2 barriers a frame (`[dkstats]`), so barrier merging has nothing to merge.
- No depth-only pass: the game draws each opaque mesh once, so LM-NX's merge of split early-depth draws has no
  counterpart.
- Forced early depth tests (`early_fragment_tests`) are only exact for draws that discard but write neither depth nor
  stencil; the grass, world and skin draws that discard mostly write depth, where early tests would store the depth of
  discarded fragments. Not applied.
- Vertex-cache reordering: not applied (see the CPU pass above). The instanced grass shells re-run the vertex shader
  per layer, as the per-layer draws did.

**GPU timing for the console.** `gputimers=1` writes a timestamp after each order-table flush that drew something and
after each phase of a world frame, logged as `[gpupass]`. Ryujinx writes no real timestamps, so it only checks that
the marks are taken (22 a frame at the race start, none dropped).

### CPU work that waits for the console profile

The console's first `profile=1` run decides the order. The candidates, each exact (same image):

1. **Instanced drawing across meshes** (done for same-mesh runs, see above). Drawing different meshes in one draw would need indirect draws and a per-draw constant index; worthwhile only if the console shows the 63 skin draws' recording as a cost.
2. **Render thread:** the main thread records every draw; the other two application cores are idle. Recording on a second core (as in the Thorhax and SwitchWakerHD ports) is the largest possible CPU gain and the largest change. Only worth it if the console shows the CPU, not the GPU, setting the frame time.
3. **Per-instance work in `AInstanceManager::FillRenderList_Visible` and `ATreeManager::Render`:** the static part of each transform (instance transform times locator matrix times scale) could be cached per instance; small on the console unless the profile says otherwise.

## 3. Where a native deko3d renderer gains, and where it cannot

uam (deko3d's shader compiler) is built from Mesa's nouveau code generator, the same one that compiles our GLSL today. **Translating the shaders gives no speed by itself.** The gains have to come from things Mesa/nouveau on the Switch does not do or does expensively:

1. **Hardware colour and depth compression** (`DkImageFlags_HwCompression`).
   - nouveau does not enable Maxwell framebuffer compression.
   - Compression cuts memory bandwidth for the scene target, depth, and above all 4x MSAA.
   - This is the largest expected gain for a GPU-bound, bandwidth-limited game at 1080p.
2. **ZCull** (`dkCmdBufBindZcull` style setup, as in plume's deko3d back end).
   - Coarse hierarchical depth rejection before shading, which nouveau does not use.
   - Barnyard's farm scenes have heavy overdraw: terrain, buildings, foliage and grass.
3. **MSAA resolve and scaling**: `dkCmdBufResolveImage` on compressed targets instead of two framebuffer blits. Present by drawing the resolved scene into the swapchain image, with no extra copy.
4. **Explicit synchronisation**: per-frame fences and two or three frames in flight. This removes the implicit stalls Mesa adds on buffer updates and texture uploads, and makes frame pacing deterministic.
5. **CPU-side draw cost**:
   - Prebuilt state objects bound only on change.
   - Constants written into a per-frame ring and bound by address (`dkCmdBufBindUniformBuffer`) instead of a buffer update per draw.
   - One descriptor table for all textures and samplers.
   - Command lists recorded straight into GPU memory.
   - This matters less while the GPU is the bottleneck, but it frees CPU time and reduces frame-time variance.
6. **Texture memory**: native BC1/2/3. If the Switch log shows S3TC was unavailable under Mesa, deko3d removes a 4–8x texture bandwidth cost. This is to be confirmed from the `OpenGL limits` / extension log on hardware.

**Realistic expectations (to be confirmed on hardware)**

- **Original, stable 60 at stock: plausible.** The gap is about 15–30% of GPU time, and compression plus ZCull plus resolve/present savings typically recover that order on bandwidth-bound scenes.
- **Enhanced, stable 30 at stock: likely.** The 614 MHz result shows the gap is moderate.
- **Enhanced, stable 60 at stock: unlikely without reducing its settings.** That preset is 1080p with 4x MSAA and 16x anisotropic filtering. We will measure and report, not promise. No setting is lowered automatically.

## 4. Reference projects

| Project | License | Reusable here? | What we take |
|---|---|---|---|
| **WOTW-NX** (JohnJames29; v0.94.1 source zip) `source/runtime/gfx/dk_backend.cpp` | No license file; the user's own project | Yes, the user's own code | First-fit image memory pool; per-frame command and upload ring with chunk growth (`CmdAddMem`); swapchain creation and dock/handheld output switching (`DkPollOutputMode`); present path; self-test and stats counters; texture tiling fix (`dk_tiles.h`) |
| **plume deko3d back end** (banjo-nx/renderbag, in sa2-nx, katamari-nx, ilomilo-nx `app/thirdparty/plume`) | MIT | Yes, with the MIT notice kept | Patterns and small pieces: ZCull setup, `HwCompression` targets, MSAA (`DkMsMode_4x`) and `dkCmdBufResolveImage`, anisotropic sampler setup, barrier/invalidate placement, DKSH cache, timestamp queries (`dkCmdBufReportCounter`). Not the whole RHI: its Vulkan-style pipeline/descriptor abstraction adds a layer our fixed set of 7 programs does not need |
| **uam** (devkitPro) | zlib (Mesa parts MIT) | Yes, as the installed build tool (`C:\devkitPro\tools\bin\uam.exe`) | Offline GLSL → DKSH compilation; no runtime compiler needed |
| **deko3d** (devkitPro) | zlib | Yes | The API (`portlibs/switch`, already installed) |
| **Chansey's ports**: sa2-nx, katamari-nx, ilomilo-nx and others (ReXGlue + reNut + plume on deko3d) | App/tools GPL-3.0; reNut has no license (permission is personal to its author's ports) | **No code.** GPL-3.0 cannot be combined with OpenBarnyard's non-commercial license, and reNut grants no license | Ideas only: OpenGL-vs-deko3d A/B method, async shader variants, profiling and PGO workflow, `docs/hand-and-machine-optimising-guide.md` |
| **ghostship-deko3d** (Parm-1; libultraship + Shipwright-NX deko3d donor) | MIT (project); donor backend license to check before copying | Methods only (Fast3D renderer, different model) | Keeping OpenGL as the pinned reference build; A/B one optimization at a time against a deko3d control; startup shader cache |
| **SwitchWakerHD** (centollOS, GX2 → deko3d) | MPL-2.0 | File-level reuse is allowed but not needed: our GLSL compiles with stock uam | `docs/deko3d-plan.md` for structure |
| **dkgl** (sms-switch: GL implemented on deko3d) | — | Rejected: a GL translation layer is what this phase replaces | — |

**Lighting, shadows and skeletal animation** need no outside code. They live in our seven shaders and the HALs that feed them: bone matrices in `Constants`, `HD_LIGHTING`, shadow and ambient colours, fog and alpha test. The deko3d build compiles **the same GLSL text**, so the results are the same by construction.

## 5. Shader conversion: proved

`nx/tools/dk_shaders.py` reads the GLSL straight from the GL sources and changes only what deko3d requires:

- `#version 460`.
- Explicit bindings: `Constants` = uniform buffer 0, `ViewportConstants` = 1, `g_TextureN` = N.
- Varying locations numbered by name, so the separately compiled stages agree.

It then runs uam for every program, variant and stage. Result on 2026-12-12: **40 modules, 0 failures**. That is all 7 programs, the 4 skin variants and their `NO_ALPHA_TEST` twins, vertex and fragment. Shaders are compiled at build time. There is no runtime compilation, so no hitching.

### First console run (2026-12-14)

The development build on a docked Switch OLED at the stock docked clocks (CPU 1020 MHz, GPU 768 MHz, memory
1600 MHz, as every `[clocks]` line confirmed), the full Enhanced preset (1920x1080, MSAA 4x, AF 16x, 150% render
distance, high grass, 60 FPS limit), `bench=1 gputimers=1`, the Bike Race start and then play, 47,323 frames after
the first 600:

| | average | median | p95 | p99 |
| --- | --- | --- | --- | --- |
| frame (ms) | 18.01 | 16.82 | 22.35 | 36.81 |
| CPU recording | 6.19 | 5.24 | 12.35 | 14.64 |
| GPU frame | 14.57 | 14.93 | 20.73 | 22.73 |
| GPU scene | 13.29 | 13.63 | 19.23 | 21.20 |

25.9% of frames were later than 18.3 ms. The GPU frame was over 16.67 ms in 35.6% of all frames and in 82% of the
frames later than 20 ms; the CPU recording was never over 12 ms in them. **The renderer is GPU-bound on the console;
CPU work (prefetching, -O3, LTO) cannot reach 60 FPS here.**

GPU time per pass, averaged over the run (ms a frame): grass 5.53, skinned characters 2.84, sys (sky and 2D) 2.02,
world 1.84, MSAA resolve (2D engine) 1.14, scene start 0.99, GUI 0.16. Grass is 38% of the GPU frame: six layers
(base and five shells) of alpha-tested, depth-writing geometry at 4x MSAA with AF 16x; the discard keeps the depth
test late. The scene start was two full clears of the MSAA target (`BeginSceneTarget`, then the world viewport):
`deferclear` now makes it one.

Next on the console: the GPU-side A/B runs of the kit (`deferclear`, `grassinstancing`, `tiledcache`, `earlyalpha`,
`zcull`, the two compressions). The instanced grass fragment shader samples one of six textures through a switch on
the layer (122 instructions, 6 texture operations in the binary, against 62 and 1 per layer without instancing);
`grassinstancing=0` measures what that costs on the GPU. `tiledcache` now flushes before every barrier, so the
resolve (2D engine, after a Fragments barrier) no longer reads tiles still in the cache.

### GPU fixes from the first console run (2026-12-15)

Vertex counts per pass (`[gpupass]` now gives them; counted on the CPU, so Ryujinx measures them): grass 31k,
skinned characters 80k, world 9k, sky 1k a frame. The passes are bound by pixels, not vertices: at 4x MSAA each
covered pixel writes four samples of colour and depth, and the sky is two blended fullscreen layers (2 ms for 1k
vertices). Changes, each a `deko3d.ini` switch, all giving the same image under Ryujinx:

- `deferclear=1`: one clear of the MSAA scene target a frame instead of two (about half the 0.99 ms scene start).
- `shaderresolve=1`: the full-size resolve as a draw instead of the 2D engine (1.14 ms), without the Full barrier.
- `grassfronttoback=1`: grass layers top first; blades hide the layers below them from the depth test, which saves
  their colour and depth writes (and their shading where the GPU can test depth early).

Left as they were: the sky (moving it after the opaque tables would need its depth forced to the far plane and the
-7000 and -6005 world tables, drawn before it, checked first), the skinned characters (80k vertices, not the cost;
their 2.84 ms needs the console to split), and the grass instancing (instances rarely share a warp, so the switch in
the shader seldom diverges; `grassinstancing=0` checks it).

### Sky, fog and alpha test (2026-12-15)

- Finer GPU marks: each order table's mark is named after its shader and priority (`ASkinShaderHAL-390`,
  `AWorldShaderHAL+500`, `ASysShaderHAL-6000`), so `[gpupass]` splits the characters' 2.84 ms into the skin tables
  (-400 blend 7, -390 opaque, +1000 blended) and the sky into its untextured (-6000) and textured (-5990) layers.
- `skydefer=1`: the sky's draws (`m_pSkyDome->Render1/2` and the flush after them) are recorded with
  `dkCmdBufBeginCaptureCmds` and replayed just before the first later draw that is not opaque, depth writing and
  writing all of colour and alpha (`IsDrawOrderFree()`), or before anything else that touches the target (a clear, a
  rebind, a barrier, the resolve, present). Each captured draw that is depth tested with LEQUAL and writes no depth
  or stencil (every sky layer: `ASysMaterial` sky blend modes write no depth) is drawn at the far plane (viewport
  depth range 1..1), so it passes only where the opaque scene left the cleared depth. Drawn first, the sky never hid
  anything and the opaque draws replaced it wherever they covered it, so the image is the same; its four blended
  1080p 4x MSAA layers are now shaded only where the sky shows, and ZCull rejects covered tiles. A captured draw that
  is not sky-like makes the capture replay at once, where it was recorded. Audit: the sky's flush also flushes world
  tables 7 (-7000) and 6 (-6005) if they hold anything (they are in the capture and keep their depth rule); sys tables
  2 and 3 hold the sky layers. `beginCapture` clears the command buffer in deko3d, so the frame so far is submitted
  first (without that, the frame's earlier commands were lost: no HUD, black minimap). Same image under Ryujinx (0.39
  over the frame against the original order; two runs of the original differ by 1.28). `skydefer=2` replays the
  capture at once (debug).
  On the console (2026-12-15) the first version hung the GPU while the frontend loaded (`dkQueueAcquireImage`
  failed: no swapchain image came back). In deko3d, `dkCmdBufBarrier( DkBarrier_Full )` signs off a GPFIFO entry;
  inside a capture that entry points at stale command memory. Uploads ask for a Full barrier, and the frontend
  uploads textures during the sky's draws. A Full barrier now ends the capture first and draws what was captured in
  place (that frame's sky as without skydefer); `[dkstats]` counts the frames deferred and the captures ended early.
  Ryujinx ignored the stale entry. Indirect draws also sign off an entry; this renderer has none.
- Vertex fog (`VERTEX_FOG`, the deko3d shader prelude only): the world, skin and grass shaders computed the linear
  fog factor `( end - w ) / ( end - start )` at each pixel from `1 / gl_FragCoord.w`. It is affine in the clip w, so
  computing it at each vertex and letting the perspective-correct interpolation carry it gives the same value
  without a reciprocal and a divide a pixel: 6 fewer fragment instructions in each (grass 59 -> 53, world 74 -> 68,
  skin 62 -> 56), 8 more in the vertex shaders, which are not the bottleneck. The GL renderer keeps the per-pixel
  form. Same image under Ryujinx.
- Alpha test: `GetAlphaTestParams` packs the pass mask with the enable and the range check folded in (7 with the
  test off, 0 for a function that isn't one), so the shader's `AlphaTest` is one mask test (3 fewer instructions;
  the same pass/fail for every function, alpha and NaN). The deko3d shaders now take the common prelude from
  `TRenderInterface_DK.cpp` (`nx/tools/dk_shaders.py`); the GL renderer keeps its own.
- `shaderresolve` is off again until the console compares it with the 2D engine's resolve, with colour compression
  on and off (kit variants `04-shaderresolve1` and `12-shaderresolve1-colourcompression0`).

Grass, still: it is alpha tested with depth writes, so the GPU must test depth after the shader (a discard could
leave a sample unwritten); only ZCull rejects early, by tile, and the blades are too thin to cover many tiles. Its
cost is the shading, 4x MSAA depth and colour, and texture fetches of up to six layers with 16x AF at grazing
angles. Kept as it is: the density, layers, wind, distance, AF and alpha test (alpha to coverage or fewer layers
would change the image).

Reference ports checked (ideas only): SwitchWakerHD lost ZCull to invalidations on every depth bind and after
copies (its G5, `WWHD_DK_ZCULL_KEEP`); this renderer never passes `DkInvalidateFlags_Zcull` and deko3d drops ZCull only
when the depth direction changes, so ZCull survives the frame here. SwitchWakerHD and Renut also moved resolves from
the copy engine to draws to avoid Full barriers (`shaderresolve` here, pending the console). SwitchWakerHD's
dual-issue problem came from its patched uam (patch 7); this port uses devkitPro's stock uam.

### Console benchmark kit (2026-12-15)

Docked, stock clocks (CPU 1020, GPU 768, memory 1600 MHz, read back each run), Enhanced preset (1080p, 150% render
distance, high grass, 16x AF, 4x MSAA). Each run: the Bike Race by autobench, A held for 180 s, which rides into the
fence at the first turn and stays in heavy grass; the last 9000 frames. Three base runs differ by 0.07 ms of GPU time.
GPU frame time, average (base 12.24 ms; grass 7.71, skinned characters 1.69, resolve 1.09, scene start 0.84):

| Variant | GPU frame | Kept |
| --- | --- | --- |
| `skydefer=0` | 13.45 (+1.21) | skydefer=1 |
| `deferclear=0` | 12.29 (+0.05) | deferclear=1 |
| `shaderresolve=1` | 12.90 (+0.66; resolve 1.09 -> 1.80) | 2D engine resolve |
| `grassfronttoback=0` | 13.00 (+0.76) | front to back |
| `grassinstancing=0` | 10.06 (-2.18), but 1.5% late frames and p99 22.7 ms | instancing, with the fix below |
| `tiledcache=1` | 11.38 / 11.39 (-0.85) in two runs, pacing as base | **tiledcache=1 is now the default** |
| `earlyalpha=1` | 12.23 (0) | off |
| `zcull=0` | 17.15 (+4.91), 12% late frames | ZCull on |
| `colourcompression=0` | 16.44 (+4.20) | on |
| `depthcompression=0` | 17.43 (+5.19), 36% late frames | on |
| `shaderresolve=1 colourcompression=0` | 17.11 (+4.87) | defaults |

No run crashed or logged a render error; screenshots match. `cpu_record_ms` plus `gpu_wait_ms` stays about 14.85 ms
in every run, so the recording time absorbs the GPU's slack and is not the CPU's own cost.

The instanced grass shader chose its layer's texture with a switch over six samplers (113 fragment instructions,
6 texture operations); the GPU ran it 2.2 ms slower than the separate layer draws. Under `SAMPLER_ARRAY` (deko3d
prelude) the six stages are one sampler array indexed by the layer: one bindless fetch, 61 instructions. On the
console with tiledcache: GPU frame 11.39 -> 9.40 ms (grass 7.05 -> 5.03), the same image. `grassinstancing=0` is
still 0.6 ms less GPU time (8.80, grass 4.41) but costs the recording time and frame pacing seen above.

### Frame pacing, latency and stalls on the console (2026-12-16)

Instrumented with a per-frame history (`TFramePacing_Switch.cpp`: stage marks, the main thread's own CPU time from
`InfoType_ThreadTickCount`, GPU begin and end timestamps, a vsync-event thread, the system queue's
`consumer_running_behind` after every queue) and a stage-tagged profile, the late frames had four causes, none of
them the GPU or the main thread's own work (2.5-2.7 ms of CPU a frame):

1. **Log writes on the main thread.** `Switch_Log` opened, appended and closed the file per line; the periodic stats
   lines made 47-69 ms frames every 600 frames. The log is now a 1 MiB ring written by a thread of its own in 100 ms
   batches (`Switch_LogFlush` before a fatal error). No bytes dropped in any run.
2. **`appletGetDefaultDisplayResolution` every frame.** `TWindow_Switch::GetScreenSize` asked the system each frame;
   about every seventh request blocked 5-28 ms (`svcSendSyncRequest` in the frame's first stage). It is now asked
   at the first call, when the system signals its resolution change event and when the operation mode changes.
   Race late frames (over 18.3 ms) 1.42% -> 0.07%.
3. **Stream reads under the audio lock.** The mixer read the race music (`bikeraceM.fsb`) a 2 KiB block at a time
   from the card while holding the lock the game's sound calls take; now and then a read took 44-60 ms and the game
   thread waited for it (45-165 ms frames at fixed points of the race). A read-ahead thread now reads each file
   stream in 32 KiB chunks, up to four chunks ahead plus the chunk its loop starts in, and the mixer only copies from
   them (sequence-tagged slots). The slowest read-ahead read was 24.6 ms with no wait in the mixer; no stream starved.
4. **The swapchain queue (latency).** With the acquire pacing the game, two images were always queued ahead
   (`consumer_running_behind` in 8954 of 9000 frames): 65 ms from input to display. With frames released at a
   refresh (`pacing=1`) the acquire at the start of the frame still put a wait for the display ahead of the frame's
   commands, so the GPU began only at the next refresh; the image is now acquired when it is first drawn into
   (`lateacquire`), after the scene is submitted.

Race, docked, stock clocks, the last 9000 frames (runs 21c, 23 and 24):

| | frame avg | p99 | p99.9 | max | over 18.3 ms | GPU begin / end after release | input to display |
|---|---|---|---|---|---|---|---|
| pacing=0 (before) | 16.83 | 16.82 | 78.0 | 153.2 | 0.43% | - | 65.4 ms |
| pacing=1, read-ahead | 16.67 | 17.39 | 17.77 | 18.06 | 0 | 1.28 / 11.12 ms | 16.6 ms |
| pacing=1, read-ahead (repeat) | 16.67 | 17.44 | 17.83 | 18.25 | 0 | 1.29 / 11.11 ms | 16.6 ms |

Every image was shown for exactly one refresh (0 repeated refreshes, 0 missed vsync wake-ups, refresh gaps
16.54-16.80 ms). Input to display is measured from the frame's pad read to the refresh that shows its image (the
compositor's own time is not included). At 30 FPS (`framerate=30`, run 25) every image was shown for two
refreshes, frame times 32.6-34.0 ms (p1-p99). `pacing=1` is the default.

#### Other scenes (scripted play: stick moves, camera turns, A presses; world frames only)

`autobench` now builds the player set as Antics > Debug Minigames does (one human player on the main controller,
then the AI players); without the human player golf spawned no ball and crashed, and the car chase crashed while
loading. Stream opens read only the FSB's headers (they read the first MiB of the file on the game thread), and the
read-ahead keeps the chunk before the mixer's (the mixer interpolates across a chunk's end; the race music starved
twice every 8 s without it).

| Scene | frames | p99 | p99.9 | over 18.3 ms | main thread CPU | GPU avg / p99 | draws |
|---|---|---|---|---|---|---|---|
| Bike race (run 27) | 10000 | 17.49 | 17.89 | 3 | 2.69 | 9.69 / 10.01 | 90 |
| Golf | 10000 | 16.98 | 17.90 | 7 | 1.65 | 11.29 / 15.20 | 76 |
| Car chase | 10000 | 17.39 | 19.34 | 19 | 4.89 | 11.12 / 12.71 | 539 |
| Chasing chicks | 10000 | 17.41 | 23.50 | 32 | 4.26 | 11.34 / 16.83 | 200 |
| Cow tipping | 10000 | 17.27 | 18.42 | 14 | 3.62 | 10.06 / 11.73 | 172 |
| Tapper | 10000 | 16.99 | 17.97 | 8 | 1.70 | 5.48 / 12.88 | 95 |
| Whack-a-raccoon | 10000 | 16.95 | 17.97 | 5 | 0.85 | 4.58 / 5.95 | 50 |

Input to display stays one refresh (16.6-16.9 ms avg) in every scene. What is left over 18.3 ms:

- **The system compositor.** About once every two or three minutes, in pairs 0.9 s apart, `dkQueueAcquireImage`
  waits 100-233 ms for an image while the game's CPU and GPU times are normal: the system holds the swapchain's
  images (a notification sliding in and out fits). It happened with and without screenshots being taken.
- **Loads.** 0.4-1.8 s frames with 3.5-13 MB of texture uploads at a minigame's start, between rounds and for a
  results screen's background: transitions, not play.
- **File opens on the game thread** (6-11 ms each when a minigame loads a model mid-round): 40 ms frames in tapper.

#### The open world (chapter one, 2026-12-15)

A new game in the development save slot, then seven minutes scripted: two standing, two turning the camera, three
walking in random directions (the menus driven by hand or by timed presses, checked with a screenshot before the
measurement). The minigames above had GPU to spare; the farm did not: 200-400 draws, GPU 12-17 ms a frame.

The late frames came in pairs (one image held for two refreshes, the next never shown), and not from the GPU alone:
the GPU began each frame about 3 ms after its release (the game's logic, then the first submit) and so had 13.7 ms
before the refresh. Every frame whose GPU work ended later than one refresh after its release missed it.

| Missed refreshes (standing / turning / walking) | |
|---|---|
| pacing as before | 255 / 137 / 336 |
| `pacephase=14000` | 0 / 134 / 445 |
| + `grassinstancing=0` | 0 / 34 / 249 |
| + `submitdraws=32` | 0 / 0 / 226 |
| `pacephase=12000`, `grassinstancing=0`, `submitdraws=32` | 0 / 0 / 3 |

These are now the defaults. A frame starts 12 ms after a refresh and is shown at the refresh after the next one, 21.3
ms after its release; the image is not queued before the next refresh, so a light frame (a menu, whack-a-raccoon,
whose GPU work ends 1.6-5.4 ms after the release) is never shown a refresh early. Input to display is 21.3 ms in every
scene (p99 21.4; 16.7 ms with the previous pacing, 65 ms with the system's queue pacing). The instanced grass costs more
GPU time than a draw a layer; with the pacing and logging fixes the extra draws no longer reach the frame times.
Smaller submits leave the GPU less time waiting for the scene's commands (the "sky" pass, which is mostly that wait:
1.55 -> 0.92 ms). Bike race with the defaults: p99 16.77 ms, no frame over 18.3 ms, GPU 9.28 ms.

At night the sky's capture held the star field, an opaque draw that writes depth, so the whole capture was drawn first
(1.9 ms against 0.2 by day). An opaque draw now ends the capture before it: the dome waits for the far plane, the stars
are drawn in place and keep their depth. At 23:00 (`benchhour=23`): GPU standing 12.50 -> 11.24 ms, missed refreshes
4/4/21 -> 0/0/17, the sky's pixels unchanged.

Soak, 35 minutes from morning to night with the defaults (before the night fix): 126000 frames, 99.8% of images held
one refresh, p99 17.3-18.7 ms in 5-minute blocks, input to display 21.3 ms throughout. Heap flat at 568642 KiB after
the world loaded (within 4 KiB), the process at 3185 of 3189 MiB, no errors (the `.tga` misses are the game probing
for loose textures). Screenshots every two minutes: HUD and minimap drawn, no terrain holes, the chicken coop and the
farmhouse and barn by day and night. Ten pairs of system stalls (`dkQueueAcquireImage` waiting 130 then 220 ms, 1.1 s
apart, the game's CPU and GPU times normal) are the compositor holding the swapchain's three images; their times do
not follow the screenshots.

Second soak with every fix, 35 minutes from 17:00 (`benchhour=17`) through the night to the next morning: 126000
frames, 99.92% of images held one refresh (62 held two, 37 never shown), p99 17.3-18.0 ms and p99.9 18.2-19.0 ms in
5-minute blocks, longest frame 29.4 ms, input to display 21.3 ms in every block. No compositor stall this time. Heap
flat at 568642 KiB, every night frame's sky waited behind the scene (no capture drawn early), screenshots as above.

The minigames again with the new defaults (play only: from the end of the load to the next transition; the A presses
that keep the scripted play going reach the frontend once a minigame ends, those frames are left out):

| Scene | play | missed refreshes | p99 | p99.9 | longest | main thread CPU | GPU avg / p99 | input to display |
|---|---|---|---|---|---|---|---|---|
| Car chase | 153 s | 1 | 17.81 | 18.65 | 80.8 | 4.54 | 9.80 / 11.88 | 21.3 / 21.5 |
| Chasing chicks | 211 s | 7 | 17.30 | 19.28 | 78.7 | 4.54 | 8.87 / 14.50 | 21.3 / 21.5 |
| Cow tipping | 279 s | 4 | 16.80 | 18.47 | 82.7 | 3.60 | 8.66 / 10.68 | 21.3 / 21.4 |
| Golf | 263 s | 5 | 16.80 | 18.31 | 34.1 | 1.70 | 11.12 / 15.37 | 21.3 / 21.4 |
| Tapper | 119 s | 3 | 16.75 | 17.93 | 84.9 | 1.21 | 4.12 / 7.47 | 21.3 / 21.4 |

The longest frame of each is the end of the round: the results screen's background (`bkg_End_wood.ttl`, opened in
7.5 ms and read in 15.3 ms on the game thread, 1.7 MB uploaded) loads in that frame.

What is left in the open world: walking frames of 15-17 ms GPU time (characters 3, world 2.5-3.7, grass 2.5-4.2,
resolve 1.1, the scene clear 0.75 ms) still miss now and then, 17 in three minutes at night.

## 6. Design

**Selection**

- CMake option `BNX_RENDERER=gl|deko3d`; the default is `deko3d` for v1.0.0. The two NROs build from the same tree.
- The deko3d build defines `BNX_DEKO3D`.

**Seam**

- `TRenderGLInterface`'s method set. The deko3d implementation provides the same methods: `Platform/DK/TRenderInterface_DK.cpp` with the same class, chosen at compile time.
- The ~4,500 lines of game HALs stay as they are. `GLuint` handles become opaque handles of the same width. The GL enums the HALs pass (blend factors, compare functions, topologies, index formats) are translated by small tables.

**Memory**

- One code memblock for DKSH.
- One GPU-cached image pool: first-fit, from WOTW-NX.
- Static buffer pools for the vertex and index buffers.
- A per-frame CPU-uncached upload ring with fences, from WOTW-NX, for constants, immediate geometry, strip batches and texture staging.

**Command recording**

- One command buffer per frame slot, with 2–3 frame slots.
- State objects (rasterizer, colour, colour-write, blend, depth/stencil) are rebuilt and bound only when the game's state cache reports a change.
- Constants: the `Constants` block is written to the ring and bound by GPU address for each draw that changed it. Bone palettes take the same path.

**Textures**

- Native BC1/2/3 and RGBA8.
- Mips uploaded through staging and `dkCmdBufCopyBufferToImage`. Mips are generated on the CPU once at load, where GL used `glGenerateMipmap`, giving the same box filter.
- One image descriptor set and one sampler descriptor set. Samplers are cached by filter, address mode and anisotropy.

**Targets**

- The scene uses compressed colour plus compressed D24S8 with ZCull, 1x or 4x MSAA, at the render-scale size.
- Resolve, then a scaled draw into the swapchain image. The GUI draws on top, as now.
- Original (no scale, no MSAA) draws straight to the swapchain image with compressed depth.

**Present**

- `dkQueuePresentImage`, with swap interval 1 or 2 as now.
- Dock transitions recreate the swapchain at 1920x1080 or 1280x720, following WOTW-NX's `DkPollOutputMode` and the existing `ChangeDisplay` hook.

**Settings**

- Internal resolution, 4x MSAA, anisotropic filtering, the FPS limit and the presets keep their meaning and `graphics.ini` keys.

## 7. Profiling and benchmark plan

- Identical instrumentation in both renderers:
  - CPU frame time.
  - GPU time per frame: deko3d timestamps; in the GL build, `GL_TIME_ELAPSED` queries if Mesa provides them, otherwise CPU fence timing.
  - Draw count, state binds, constant bytes and texture binds.
  - Histograms (not averages) dumped to the log on exit.
- Fixed scenes with the same save and camera:
  - Attract demo (deterministic).
  - Farm in daytime.
  - Night.
  - Barn interior.
  - The heavy area where Enhanced dropped to 20–25.
- Both presets, docked and handheld, stock clocks.
- Ryujinx is for correctness only: screenshot comparison of GL and deko3d frames. Every performance figure comes from the console, and **each hardware session needs the user's approval**.

## 8. Milestones

1. **Scaffolding**: shader tool (done), `BNX_RENDERER` option, deko3d device/queue/swapchain, clear + present, dock switching.
2. Fixed-function + font + GUI: menus render.
3. Buffers, textures (BC + RGBA8), world and skin shaders: gameplay renders.
4. Grass, FX, line, static instances; scene target with scale, 4x MSAA and anisotropy: feature parity.
5. Parity check against GL in Ryujinx (screenshot diffs, every language, saves untouched).
6. Optimization pass, one change at a time against the deko3d control: compression, ZCull, ring sizing, state minimisation, present path.
7. Hardware benchmarks against GL (needs the user's approval).

## 9. Risks

- Ryujinx's deko3d support is good but not perfect. A rendering difference seen only in the emulator must be checked on hardware before it is "fixed".
- Exact D3D8 behaviours must match, including:
  - Half-pixel offset.
  - Depth range 0–1. deko3d supports `DkDepthMode_ZeroToOne`, so the `z*2-w` remap in `ToClipSpace` must be dropped or kept consistently.
  - Stencil.
  - Alpha test in the shader.
- The 60 FPS goals depend on hardware measurements that do not exist yet. The estimates above are estimates.
