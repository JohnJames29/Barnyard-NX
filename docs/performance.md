# Performance

## Target

The official target (set 2026-12-07, replaces the earlier 720p/60 goal):

- **Stable 30 FPS at stock clocks, docked and handheld, at native resolution: 1080p docked, 720p handheld.**
- Original graphical quality (no reduced draw distance, effects, textures or resolution).
- Full-speed gameplay: game time and physics run at real-time speed.
- Consistent frame pacing: every frame shown for the same time (33.3 ms); no alternating 16/50 ms frames.
- Clean audio: no crackles, gaps or drift, including during loads and streaming.

No development time goes into reaching 60 FPS. No overclocking.

## Graphics options

Options > Graphics (`docs/graphics-options.md`) can raise or lower the load. The defaults (Original preset, 30 FPS) draw exactly as before: the 3D scene goes straight to the back buffer, no off-screen target. Only the defaults count toward the target above; the 60 FPS limit is offered as an option without any work toward reaching it.

## Renderer policy

- OpenGL (Mesa/nouveau through EGL, the upstream GL renderer) stays if it meets the target.
- deko3d is considered only if practical OpenGL optimizations (shader and pipeline caching, fewer state changes, buffer reuse, GPU memory use) cannot reach a stable 30 FPS on hardware.
- Roadmap (2026-12-12): a native deko3d renderer migration is planned for future development. Not started.

## Measuring

- Only the physical Switch counts. Emulator (Ryujinx) FPS is not a measurement of console performance.
- Hardware access only with the user's approval each time.
- To measure on hardware: frame time histogram (not only the average), worst frames during area loads, audio underrun count, docked and handheld separately, at stock clocks.

## Status

- Switch OLED, stock clocks (user test, 2026-12-12): v0.92.0 approved for release. Defaults and every other tested item work. The Enhanced preset runs mostly at 30 FPS with drops to 20-25 FPS in more demanding areas. Frame-time histograms are still to be recorded.
- Ryujinx runs the game at roughly 40-60 FPS on this laptop. This says nothing about the console.
- Render size is native: 1920x1080 docked, 1280x720 handheld. The docked size is lowered only if hardware testing shows 1080p cannot hold a stable 30 FPS.
- Docking and undocking: every frame, `AApplication::OnUpdate` processes the applet messages and compares `appletGetDefaultDisplayResolution()` with the display; on a change it calls `ARenderer::ChangeDisplay` (back buffer, viewports, GUI) before the frame is drawn. Verified in Ryujinx both ways during the attract demo (log: `Operation mode changed: display 1920x1080 -> 1280x720 (done)` and back).
- Swap interval 2 (`BNX_SWAP_INTERVAL`): Ryujinx shows a steady 30 FPS (33.3 ms) and the player covers the same distance in the same real time as at 60 FPS, so gameplay stays full speed. Pacing on hardware is still to be measured.
