# Barnyard-NX progress log

Native AArch64 Nintendo Switch port of Barnyard (2006), built on the OpenBarnyard decompilation.

## Upstream

| Item | Value |
|---|---|
| Upstream repo | https://github.com/InfiniteC0re/OpenBarnyard |
| Base commit | `4026cbb7e929a3f762eec1a7a3b2456cc889bee8` (2026-11-30, "[Patch] Restore cut dynamic car light feature") |
| Verified latest | `git ls-remote` HEAD == base commit on 2026-12-06 |
| Upstream checkout | `D:\Switch Ports\Barnyard\OpenBarnyard` (read-only, never modified) |
| Port repo | `D:\Switch Ports\Barnyard\Barnyard-NX` (local clone, branch `switch`; remote `upstream` = GitHub, `upstream-local` = checkout) |

## Target

Stable 30 FPS at stock clocks at native resolution (1080p docked, 720p handheld; docked lowered only if hardware shows 1080p can't hold 30), seamless docking and undocking, with original graphical quality, full-speed gameplay, even frame pacing and clean audio (set 2026-12-07; 60 FPS is not a goal). Details: `docs/performance.md`. Builds: development (`build-switch`, dev menu and logs) and release (`build-switch-final`, `-DBNX_FINAL=ON`), see `docs/building.md`.

## Current phase

Phase 4: runtime testing in Ryujinx (temporary, approved 2026-12-07; the physical Switch is in use by another port). The OpenGL NRO reaches controllable gameplay. Emulator FPS is not used to judge console performance.

## Done

- [x] Workspace + tools verified (VS 2026 Community 18, MSBuild, devkitA64 GCC 16.1.0, libnx, deko3d, CMake 4.0.2, Python 3.15, Node 26, Git 2.49).
- [x] Installed devkitPro portlibs: `switch-sdl2 2.28.5`, `switch-mesa 20.1.0`, `switch-libdrm_nouveau`, `switch-glad`.
- [x] Toolchain smoke test: SDL2 + EGL/GL NRO built with `/opt/devkitpro/cmake/Switch.cmake` (paths with spaces OK).
- [x] PC x86 DX8 Release built and run with original assets: title, main menu, new game slot, chapter card, intro cutscene + subtitles, cow/skin creation, gameplay, movement, camera, NPC chat prompt.
- [x] PC x86 GL Release built; boots (GL 3.3 core context, sound banks load). Visual check pending.
- [x] Switch: game compiles and links to a native AArch64 NRO (`build-switch/Barnyard-NX.nro`).
- [x] Diagnostic builds clean: no LP64 pointer truncations, TRB layout asserts hold (commit `d4ccf460`).
- [x] `TPtr32` base = Toshi heap arena; RELC writes 32-bit offsets; TRB-mapped structs of Toshi, OPCODE and the game converted (list in `docs/arm64-notes.md`); still links.

- [x] Ryujinx 1.4.0 portable in `D:\Switch Ports\Barnyard\tools\ryujinx-1.4.0` (no prod.keys; `memory_manager_mode = SoftwarePageTable` so guest faults are logged).
- [x] Switch NRO in Ryujinx (2026-12-07): boot, movies, title, main menu, attract demos, New Game, Chapter One card, intro cutscene with subtitles, cow/skin/name creation, main game with HUD, walking, jumping, camera, first quest (Miles chat, Archie scene), sleeping day -> night -> day, pause menu. Commits `8cf3e34d`, `1b71218c`, `d46e2754`, `9eb4288c`, `71c1dcee`.

- [x] Ryujinx (2026-12-07, later): save and load, audio output (fixed), NaN lighting and sqrt assertions (fixed), button prompts that match the Switch labels, act 1 tier 1 complete (Miles Welcome) and tier 2 started. Commits `a5dd4926`, `949b7604`, `f3437875`.

- [x] Hardware test package (2026-12-07): `D:\Switch Ports\Barnyard\release\Barnyard-NX-hwtest-2026-12-07` (development build 0.90.0 of commit `3a4361d5`: 1920x1080 docked, 1280x720 handheld, seamless docking, swap interval 2, logging on; SD folder, matching source export, symbols, README-TESTING.txt). Ryujinx: 30 FPS, full-speed movement. 

- [x] First hardware run (2026-12-07, handheld): boots and runs the menus, then stops after the first loading screen of a new game (terrain file open failed, then a null collision header in `TModel::LoadTRB`; the Music.fsb stream had failed too). Not reproducible in Ryujinx and the data files match. Commit `f21e6cc2` makes reads fill the whole request, retries transient open and read errors, logs errno and heap state, fixes a mutex owner race, and adds the user's ByNX icon (git-ignored `nx/icon-local.jpg`). Re-staged as run 2 (NRO SHA-256 `7c7378b2...27c7f1`); the run 1 logs are in `hw-run1\`. Waiting for run 2 results.

- [x] v0.90.0 public release prepared (2026-12-07), not published: `release\Barnyard-NX-v0.90.0` (release NRO without log or dev menu, 25 Kenney glyphs (CC0), licenses, README, source export without game-format data or DirectX redistributables). Debug files (dev NRO, dev and release ELF) in `release\Barnyard-NX-v0.90.0-debug-private`. Hardware: no graphical issues seen on a Switch OLED (the dark attract-demo models were Ryujinx only).

- [x] v0.90.1 prompt polish (2026-12-12, commit `1ccf37f1`, on top of Codex's `9fa919a3`): loading-card glyphs are placed next to their detected captions (centred in "Press [A] to..." sentence rows), French Veggie/Sharp Squirter R/ZL no longer cover text, VeggieI RS on the camera row, slightly larger glyphs. All 166 prompt loading cards checked in Ryujinx in six locales with a gallery QA build (`tools\build-prompt-qa.ps1 -WithGallery`, `tools\run-prompt-gallery.ps1`, `tools\make-contact-sheets.ps1`). Package: `release\Barnyard-NX-v0.90.1-prompt-polish-private` (NRO SHA-256 `bd3280ff...a1d3eeab`, build ID `b0d4f0a0...807959`), not published.
- [x] v0.90.1 black loading-card tile fixed (2026-12-12, `4d7e975d`): `AGUISystem::SetPicture` loads the new card before releasing the old one; Ryujinx reused the freed texture memory and sampled tiles black. Happens in normal play, not only in the QA gallery. A/B on the real path: 20/24 black without, 0/48 with. Button mappings audited against the runtime bindings; live menus, HUD, dialogue, phone, map and instruction footer verified in Ryujinx.
- [x] Options > Language (2026-12-12, `765d183e`): the frontend Options menu opens `AFrontEndLanguageState`, listing the installed locales (English UK/US, Dutch, German, Italian, Spanish, French). The choice is saved with the options and restored at boot. Hidden in the in-game pause menu (minigames unload `gui_loc_<lang>` by the current language). Missing localised voices and attract movie fall back to English; without that, German/Spanish/French hung at the first cutscene on PC data. Verified in Ryujinx: German menus, logo, subtitles, HUD prompt with the A glyph, persistence across restart, switching back to English.
- [x] Options > Graphics (2026-12-12): frame rate limit (30/60), FPS counter, render distance (75/100/125/150%), grass detail (high/low), internal resolution (100/83/67%: 1080p/900p/720p docked, 720p/600p/480p handheld), texture filtering (off/2x/4x/8x/16x anisotropic), anti-aliasing (off/4x MSAA), presets (Performance, Original, Enhanced, Custom) and Restore Defaults, in the original menu style and in all seven languages. Defaults are unchanged (Original, 30 FPS, native resolution, no scene target). Saved in `sdmc:/switch/Barnyard-NX/graphics.ini`, not in the save. Verified in Ryujinx; details and limits in `docs/graphics-options.md`.
- [x] v0.92.0 private test package (2026-12-12): version metadata 0.92.0, changelog `docs/CHANGELOG.md`, hardware checklist `docs/hardware-checklist-v0.92.0.md`. Staged in `release/Barnyard-NX-v0.92.0-private`, not published.
- [x] v0.92.0 tested on Switch OLED by the user (2026-12-12) and approved for release. Defaults and every other tested item work. The Enhanced preset runs mostly at 30 FPS with drops to 20-25 FPS in more demanding areas.
- [x] Web installer (`web/`, GitHub Pages): builds the SD package from the player's own PC files in the browser, nothing uploaded. Verified: the generated ZIP passes CRC checks, a fresh SD made from it boots to gameplay in Ryujinx, the update ZIP keeps `Save` and `graphics.ini`. See `web/README.md`.
- [ ] Russian («Рога и копыта») deferred (2026-12-12): no Russian PC files available and no public file manifest; the shipped fonts (Rekord18/26) have no Cyrillic glyphs. Requirements and planned design: `docs/russian-localization.md`.

## Key findings

- **TRB assets are 32-bit memory images.** `.trb/.ttl/.tkl` (1.06 GB, 5273 files) are relocated in place; every pointer slot is 4 bytes. `TTRB::ProcessForm` has `TSTATICASSERT(sizeof(void*)==4)`; upstream commit `734c7115` says x64 "needs some workaround". This is the central ARM64 blocker. See `docs/arm64-notes.md`.
- Upstream WASM target (wasm32) already provides: FMOD3 API reimplementation playing FSB3 banks (`AFMOD_WASM.cpp`), Bink 1 decoder (`ABink*_WASM`), POSIX file/thread/string layers, GL ES 3.0-subset renderer. Reused for Switch.
- No Switch emulator installed on this laptop.

## Next steps

1. PC x86 regression run with the current code (DX8 rebuilt 2026-12-07; the Switch save is copied into `runtime\pc-dx8\Save`): check Duke's missing chat prompt there.
2. Keep playing act 1 tier 2 in Ryujinx (Ben Welcome, Pig Apple, Duke Farmer); test the natural save after a quest victory.
3. `BNX_FINAL` CMake option (defines `TOSHI_FINAL`, no dev menu) for shipping builds.
4. Check the attract-demo cows that looked dark against PC.
5. Roadmap (future, not started): native deko3d renderer migration (approved for the roadmap 2026-12-12). Until then OpenGL stays, with the current settings and performance unchanged.
5b. Renderer: evaluate the shader cache / pipeline / GPU memory items from the Chansey guides, write `docs/renderer.md`. Keep OpenGL if it reaches the target; deko3d only if practical OpenGL optimizations cannot reach a stable 30 FPS on hardware.
6. Frame pacing for 30 FPS (swap interval 2 or an even 33.3 ms limiter), docked and handheld.
7. Full campaign, every minigame, normal saving and loading, every gameplay feature (one minigame is not enough).
6. Reproducible `APooledStrings.cpp` generator.

## Needs user

- Permission to test on the physical Switch once it is free (performance at stock clocks can only be judged there).
- Computer-use access to `runtime\pc-dx8\OpenBarnyard.exe` (window "Barnyard") for the PC regression run; the last request timed out.
